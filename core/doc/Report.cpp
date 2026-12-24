// core/doc/Report -- implementation: the text a report can draw, and where a placed page puts a rectangle of it. The header
// says why.

#include "core/doc/Report.h"

#include "core/text/TextShaper.h"

#include <algorithm>

namespace rawpage::core {

QString drawableText(QStringView text, int* replaced)
{
    // Stage 8c T8 (D8c-8): what a face this machine LENDS can show is drawn as written -- the whole text asked first, as
    // nearly every comment needs no replacement and asking per character shapes each alone.
    if (!firstRefusedCharacter(text, TypedFaces::Embedded)) {
        QString out = text.toString();
        out.replace(QLatin1Char('\t'), QLatin1Char(' '));
        return out;
    }
    QString out;
    out.reserve(text.size());
    int count = 0;
    for (qsizetype i = 0; i < text.size(); ++i) {
        const QChar c = text[i];
        char32_t code = c.unicode();
        qsizetype length = 1;
        if (c.isHighSurrogate() && i + 1 < text.size() && text[i + 1].isLowSurrogate()) {
            code = QChar::surrogateToUcs4(c, text[i + 1]);
            length = 2;
        }
        const QStringView one = text.mid(i, length);
        i += length - 1;
        if (code == U'\t') {
            out += QLatin1Char(' ');
            continue;
        }
        // One code point at a time, through the very test `layoutTypedText` refuses by -- so what passes here lays out.
        if (!firstRefusedCharacter(one, TypedFaces::Embedded)) {
            out += one;
            continue;
        }
        out += QChar(0x2039);   // ‹ -- WinAnsi 0x8B, drawn by Helvetica
        out += QStringLiteral("U+%1").arg(static_cast<qulonglong>(code), code > 0xFFFF ? 5 : 4, 16, QLatin1Char('0')).toUpper();
        out += QChar(0x203A);   // ›
        ++count;
    }
    if (replaced != nullptr) *replaced += count;
    return out;
}

// A WORD WIDER THAN THE LINE that holds code points (`‹U+0416›‹U+0430›`, which has no break opportunity) cut BETWEEN WHOLE
// TOKENS onto lines of its own -- left to the layout's emergency break it was cut anywhere, `‹U+` on one line and `0416›`
// on the next, and a code point split in two is not "shown as what it is" (T17, seen on the summary's golden sheet).
namespace {

QString tokensKeptWhole(const QString& text, double size, double width, TypedFont han)
{
    if (!text.contains(QChar(0x2039))) return text;
    QString out;
    const QStringList paragraphs = text.split(QLatin1Char('\n'));
    for (qsizetype p = 0; p < paragraphs.size(); ++p) {
        if (p > 0) out += QLatin1Char('\n');
        const QStringList words = paragraphs[p].split(QLatin1Char(' '));
        for (qsizetype w = 0; w < words.size(); ++w) {
            if (w > 0) out += QLatin1Char(' ');
            const QString& word = words[w];
            if (!word.contains(QChar(0x203A)) || reportTextWidth(word, size, han) <= width) {
                out += word;
                continue;
            }
            // Pieces that end after a `›`, greedily as many as fit; a piece wider than the line alone is left to the layout.
            QString line;
            qsizetype start = 0;
            for (qsizetype at = 0; at <= word.size(); ++at) {
                const bool cut = at == word.size() || (at > 0 && word.at(at - 1) == QChar(0x203A));
                if (!cut || at == start) continue;
                const QString piece = word.mid(start, at - start);
                if (!line.isEmpty() && reportTextWidth(line + piece, size, han) > width) {
                    out += line + QLatin1Char('\n');
                    line.clear();
                }
                line += piece;
                start = at;
            }
            out += line;
        }
    }
    return out;
}

} // namespace

// `text` (drawable) broken into lines at most `width` points wide at `size` -- `layoutTypedText`'s breaks, each line's runs
// joined. A paragraph break is a line of its own; nothing is ever dropped.
std::vector<QString> reportLines(const QString& source, double size, double width, TypedFont han)
{
    const QString text = tokensKeptWhole(source, size, std::max(width, size * 2.0), han);
    auto laid = layoutTypedText(text, size, std::max(width, size * 2.0), han, TypedFaces::Embedded);
    std::vector<QString> out;
    if (!laid) {
        out.push_back(text);
        return out;
    }
    for (const TypedLine& line : laid.value().lines) {
        // Stage 8c T8: a SHAPED line is its paragraph's text from its start to its end, in LOGICAL order -- its runs are
        // in display order, and joined they would read a right-to-left line backwards when laid out again.
        if (line.paragraph && line.shapedLine >= 0) {
            const text::ShapedLine& shaped = line.paragraph->lines[static_cast<std::size_t>(line.shapedLine)];
            out.push_back(line.paragraph->text.mid(shaped.start, shaped.end - shaped.start));
            continue;
        }
        QString joined;
        for (const TypedRun& run : line.runs) joined += run.text;
        out.push_back(joined);
    }
    return out;
}

double reportTextWidth(const QString& text, double size, TypedFont han)
{
    auto laid = layoutTypedText(text, size, std::nullopt, han, TypedFaces::Embedded);
    return laid ? laid.value().width : size * 0.6 * static_cast<double>(text.size());
}

std::array<double, 6> placedPageMatrix(const PdfRect& cropBox, int rotate, const PdfRect& placed) noexcept
{
    // `pdf/ops/PageStamp::showMatrix`'s arithmetic, moved onto `placed`'s corner.
    const double x0 = cropBox.left();
    const double y0 = cropBox.bottom();
    const double x1 = cropBox.right();
    const double y1 = cropBox.top();
    const bool turned = rotate == 90 || rotate == 270;
    const double shownWidth = turned ? cropBox.size.height : cropBox.size.width;
    const double shownHeight = turned ? cropBox.size.width : cropBox.size.height;
    std::array<double, 6> m{1.0, 0.0, 0.0, 1.0, -x0, -y0};
    switch (rotate) {
    case 90: m = {0.0, -1.0, 1.0, 0.0, -y0, x1}; break;
    case 180: m = {-1.0, 0.0, 0.0, -1.0, x1, y1}; break;
    case 270: m = {0.0, 1.0, -1.0, 0.0, y1, -x0}; break;
    default: break;
    }
    const double sx = shownWidth > 0.0 ? placed.size.width / shownWidth : 1.0;
    const double sy = shownHeight > 0.0 ? placed.size.height / shownHeight : 1.0;
    return {m[0] * sx, m[1] * sy, m[2] * sx, m[3] * sy, m[4] * sx + placed.left(), m[5] * sy + placed.bottom()};
}

PdfRect mapRect(const std::array<double, 6>& m, const PdfRect& rect) noexcept
{
    const PdfPoint corners[4] = {{rect.left(), rect.bottom()}, {rect.right(), rect.bottom()}, {rect.left(), rect.top()}, {rect.right(), rect.top()}};
    double left = 0.0, right = 0.0, bottom = 0.0, top = 0.0;
    for (int k = 0; k < 4; ++k) {
        const double x = m[0] * corners[k].x + m[2] * corners[k].y + m[4];
        const double y = m[1] * corners[k].x + m[3] * corners[k].y + m[5];
        if (k == 0) {
            left = right = x;
            bottom = top = y;
        } else {
            left = std::min(left, x);
            right = std::max(right, x);
            bottom = std::min(bottom, y);
            top = std::max(top, y);
        }
    }
    return PdfRect{PdfPoint{left, bottom}, PdfSize{right - left, top - bottom}};
}

} // namespace rawpage::core
