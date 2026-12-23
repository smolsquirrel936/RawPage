// core/doc/Report -- implementation: the text a report can draw, and where a placed page puts a rectangle of it. The header
// says why.

#include "core/doc/Report.h"

#include <algorithm>

namespace rawpage::core {

QString drawableText(QStringView text, int* replaced)
{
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
        if (!firstRefusedCharacter(one)) {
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
