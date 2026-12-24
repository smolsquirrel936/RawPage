#include "core/export/HtmlWriter.h"

#include <QUrl>

#include <algorithm>
#include <cmath>
#include <map>

namespace rawpage::core {
namespace {

QString points(double size)
{
    return QString::number(size, 'g', 6) + QStringLiteral("pt");
}

// The size most of a block's characters are set in: its own, written once on the block.
double baseSize(const std::vector<FlowRun>& runs)
{
    std::map<double, long long> count;
    for (const FlowRun& run : runs) count[run.size] += run.text.size();
    double best = 0.0;
    long long most = -1;
    for (const auto& [size, n] : count)
        if (n > most) {
            most = n;
            best = size;
        }
    return best;
}

QString runsHtml(const std::vector<FlowRun>& runs, double base)
{
    QString out;
    std::size_t i = 0;
    while (i < runs.size()) {
        // A link holds every run that carries it, one after another.
        const QString link = runs[i].link;
        const QString anchor = link.isEmpty() ? runs[i].anchor : QString();   // Stage 8 guide I-58: a jump in the document
        std::size_t end = i + 1;
        if (!link.isEmpty())
            while (end < runs.size() && runs[end].link == link) ++end;
        else if (!anchor.isEmpty())
            while (end < runs.size() && runs[end].link.isEmpty() && runs[end].anchor == anchor) ++end;
        QString inner;
        for (std::size_t r = i; r < end; ++r) {
            const FlowRun& run = runs[r];
            QString text = HtmlWriter::escaped(run.text);
            if (run.size > 0.0 && std::abs(run.size - base) > 0.01)
                text = QStringLiteral("<span style=\"font-size:%1\">%2</span>").arg(points(run.size), text);
            if (run.italic) text = QStringLiteral("<i>") + text + QStringLiteral("</i>");
            if (run.bold) text = QStringLiteral("<b>") + text + QStringLiteral("</b>");
            inner += text;
        }
        if (!link.isEmpty() && FlowBuilder::isKeptAddress(link))
            inner = QStringLiteral("<a href=\"%1\">%2</a>").arg(HtmlWriter::escaped(link.trimmed()), inner);
        else if (!anchor.isEmpty())
            inner = QStringLiteral("<a href=\"#%1\">%2</a>").arg(HtmlWriter::escaped(anchor), inner);
        out += inner;
        i = end;
    }
    return out;
}

QString attributes(const FlowBlock& block, double base)
{
    QString out;
    if (base > 0.0) out += QStringLiteral(" style=\"font-size:%1\"").arg(points(base));
    if (block.rightToLeft) out += QStringLiteral(" dir=\"rtl\"");
    if (!block.anchor.isEmpty()) out += QStringLiteral(" id=\"%1\"").arg(HtmlWriter::escaped(block.anchor));   // Stage 8 guide I-58
    return out;
}

// Where an ordered list starts counting: its first marker's number, or 1.
int startOf(const QString& marker)
{
    QString digits;
    for (const QChar c : marker)
        if (c.isDigit()) digits += c;
        else break;
    bool ok = false;
    const int value = digits.toInt(&ok);
    return ok && value > 0 ? value : 1;
}

QString suffixOf(const QString& mime)
{
    return mime == QLatin1String("image/jpeg") ? QStringLiteral(".jpg") : QStringLiteral(".png");
}

} // namespace

QString HtmlWriter::escaped(const QString& text)
{
    QString out;
    out.reserve(text.size() + text.size() / 8);
    for (const QChar c : text) {
        switch (c.unicode()) {
        case '&': out += QStringLiteral("&amp;"); break;
        case '<': out += QStringLiteral("&lt;"); break;
        case '>': out += QStringLiteral("&gt;"); break;
        case '"': out += QStringLiteral("&quot;"); break;
        case '\'': out += QStringLiteral("&#39;"); break;
        default:
            if ((c.unicode() < 0x20 && c != QLatin1Char('\t') && c != QLatin1Char('\n')) || c.unicode() == 0x7F) break;
            out += c;
        }
    }
    return out;
}

FlowFiles HtmlWriter::write(const FlowDocument& flow, Pictures pictures, const QString& folder)
{
    FlowFiles files;
    if (pictures == Pictures::Beside) files.folder = folder;
    QString body;
    QString openList;   // "ul" or "ol" while a list runs
    const auto closeList = [&] {
        if (openList.isEmpty()) return;
        body += QStringLiteral("</%1>\n").arg(openList);
        openList.clear();
    };
    int pictureNumber = 0;
    for (const FlowBlock& block : flow.blocks) {
        if (block.kind != FlowKind::ListItem) closeList();
        // A table or a picture a jump lands on: the place named before it (Stage 8 guide I-58).
        if (!block.anchor.isEmpty() && (block.kind == FlowKind::Table || block.kind == FlowKind::Picture))
            body += QStringLiteral("<a id=\"%1\"></a>\n").arg(HtmlWriter::escaped(block.anchor));
        switch (block.kind) {
        case FlowKind::Heading: {
            const double base = baseSize(block.runs);
            const int level = std::clamp(block.level, 1, 6);
            body += QStringLiteral("<h%1%2>%3</h%1>\n").arg(level).arg(attributes(block, base), runsHtml(block.runs, base));
            break;
        }
        case FlowKind::Paragraph: {
            const double base = baseSize(block.runs);
            body += QStringLiteral("<p%1>%2</p>\n").arg(attributes(block, base), runsHtml(block.runs, base));
            break;
        }
        case FlowKind::ListItem: {
            const QString kind = block.ordered ? QStringLiteral("ol") : QStringLiteral("ul");
            if (openList != kind) {
                closeList();
                openList = kind;
                const int start = startOf(block.marker);
                body += block.ordered && start != 1 ? QStringLiteral("<ol start=\"%1\">\n").arg(start) : QStringLiteral("<%1>\n").arg(kind);
            }
            const double base = baseSize(block.runs);
            body += QStringLiteral("<li%1>%2</li>\n").arg(attributes(block, base), runsHtml(block.runs, base));
            break;
        }
        case FlowKind::Table: {
            body += block.ruled ? QStringLiteral("<table class=\"ruled\">\n") : QStringLiteral("<table>\n");
            for (int row = 0; row < block.rows; ++row) {
                body += QStringLiteral("<tr>");
                for (const FlowCell& cell : block.cells) {
                    if (cell.row != row) continue;
                    const double base = baseSize(cell.runs);
                    QString spans;
                    if (cell.columnSpan > 1) spans += QStringLiteral(" colspan=\"%1\"").arg(cell.columnSpan);
                    if (cell.rowSpan > 1) spans += QStringLiteral(" rowspan=\"%1\"").arg(cell.rowSpan);
                    if (base > 0.0) spans += QStringLiteral(" style=\"font-size:%1\"").arg(points(base));
                    body += QStringLiteral("<td%1>%2</td>").arg(spans, runsHtml(cell.runs, base));
                }
                body += QStringLiteral("</tr>\n");
            }
            body += QStringLiteral("</table>\n");
            break;
        }
        case FlowKind::Picture: {
            const FlowPicture& picture = flow.pictures[static_cast<std::size_t>(block.picture)];
            QString source;
            if (pictures == Pictures::Inside) {
                source = QStringLiteral("data:") + picture.mime + QStringLiteral(";base64,")
                         + QString::fromLatin1(QByteArray::fromRawData(picture.bytes.data(), static_cast<qsizetype>(picture.bytes.size())).toBase64());
            } else {
                const QString name = QStringLiteral("picture-%1%2").arg(++pictureNumber, 3, 10, QLatin1Char('0')).arg(suffixOf(picture.mime));
                files.beside.emplace_back(name, picture.bytes);
                source = QString::fromLatin1(QUrl::toPercentEncoding(folder)) + QLatin1Char('/') + name;
            }
            // The size it was drawn, in CSS pixels; its own pixels inside.
            const int width = std::max(1, static_cast<int>(std::lround(picture.box.size.width * 96.0 / 72.0)));
            const int height = std::max(1, static_cast<int>(std::lround(picture.box.size.height * 96.0 / 72.0)));
            // One pass of `arg`: a percent-encoded name holds `%2C`, which a second pass would read as a place to fill.
            body += QStringLiteral("<figure><img src=\"%1\" width=\"%2\" height=\"%3\" alt=\"\"></figure>\n")
                        .arg(escaped(source), QString::number(width), QString::number(height));
            break;
        }
        case FlowKind::PageBreak: break;
        }
    }
    closeList();

    QString html;
    html += QStringLiteral("<!DOCTYPE html>\n<html>\n<head>\n<meta charset=\"utf-8\">\n<meta name=\"generator\" content=\"RawPage\">\n");
    html += QStringLiteral("<title>%1</title>\n").arg(escaped(flow.title));
    html += QStringLiteral("<style>\nbody{font-family:sans-serif;max-width:50em;margin:2em auto;padding:0 1em;line-height:1.4}\n"
                           "table{border-collapse:collapse;margin:1em 0}td{padding:2px 6px;vertical-align:top}\n"
                           "table.ruled td{border:1px solid #888}figure{margin:1em 0}img{max-width:100%;height:auto}\n</style>\n");
    html += QStringLiteral("</head>\n<body>\n");
    html += body;
    html += QStringLiteral("</body>\n</html>\n");
    files.main = html.toStdString();
    return files;
}

} // namespace rawpage::core
