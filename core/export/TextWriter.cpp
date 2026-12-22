#include "core/export/TextWriter.h"

#include <QStringList>

#include <algorithm>
#include <cmath>
#include <map>

namespace rawpage::core {
namespace {

const char* const kLineEnd = "\r\n";

// Characters, not UTF-16 units: a character past U+FFFF takes one place on the grid.
int lengthOf(const QString& text)
{
    int count = 0;
    for (qsizetype i = 0; i < text.size(); ++i)
        if (!text.at(i).isLowSurrogate()) ++count;
    return count;
}

// A table's rows, each its columns' texts; a span's places empty.
std::vector<std::vector<QString>> rowsOf(const FlowBlock& table)
{
    std::vector<std::vector<QString>> rows(static_cast<std::size_t>(std::max(0, table.rows)),
                                           std::vector<QString>(static_cast<std::size_t>(std::max(0, table.columns))));
    for (const FlowCell& cell : table.cells)
        if (cell.row >= 0 && cell.row < table.rows && cell.column >= 0 && cell.column < table.columns)
            rows[static_cast<std::size_t>(cell.row)][static_cast<std::size_t>(cell.column)] = cell.text().simplified();
    return rows;
}

QString blockText(const FlowBlock& block)
{
    switch (block.kind) {
    case FlowKind::Heading:
    case FlowKind::Paragraph: return block.text();
    case FlowKind::ListItem: return block.marker + QLatin1Char(' ') + block.text();
    case FlowKind::Table: {
        QStringList lines;
        for (std::vector<QString>& row : rowsOf(block)) {
            while (!row.empty() && row.back().isEmpty()) row.pop_back();
            lines.push_back(QStringList(row.begin(), row.end()).join(QLatin1Char('\t')));
        }
        return lines.join(QLatin1String(kLineEnd));
    }
    case FlowKind::Picture:
    case FlowKind::PageBreak: return {};
    }
    return {};
}

std::string readingOrder(const FlowDocument& flow)
{
    QString out;
    for (const FlowBlock& block : flow.blocks) {
        const QString text = blockText(block);
        if (text.isEmpty()) continue;
        if (!out.isEmpty()) out += QLatin1String(kLineEnd);
        out += text;
        out += QLatin1String(kLineEnd);
    }
    return out.toStdString();
}

std::string layout(const FlowDocument& flow)
{
    QString out;
    bool firstPage = true;
    for (const FlowLayoutPage& page : flow.layout) {
        if (!firstPage) out += QChar(0x0C);
        firstPage = false;
        if (page.lines.empty()) continue;
        // The narrowest character: the line whose characters are narrowest, among those long enough to say.
        double cell = 0.0;
        double left = page.lines.front().left;
        for (const FlowLine& line : page.lines) {
            left = std::min(left, line.left);
            const int count = lengthOf(line.text);
            if (count >= 4 && line.right > line.left) {
                const double width = (line.right - line.left) / static_cast<double>(count);
                if (cell <= 0.0 || width < cell) cell = width;
            }
        }
        if (cell <= 0.0) cell = flow.bodySize > 0.0 ? flow.bodySize * 0.5 : 5.0;
        cell = std::max(cell, 1.0);

        // Rows by baseline, top to bottom (the lines are in that order already).
        std::vector<std::vector<const FlowLine*>> rows;
        std::vector<double> baselines;
        for (const FlowLine& line : page.lines) {
            const double near = std::max(1.0, line.size * 0.5);
            if (rows.empty() || std::abs(baselines.back() - line.baseline) > near) {
                rows.emplace_back();
                baselines.push_back(line.baseline);
            }
            rows.back().push_back(&line);
        }
        const double pitch = flow.bodySize > 0.0 ? flow.bodySize * 1.2 : 12.0;
        for (std::size_t r = 0; r < rows.size(); ++r) {
            if (r > 0) {
                const double gap = baselines[r - 1] - baselines[r];
                if (gap > pitch * 3.0) out += QLatin1String(kLineEnd) + QLatin1String(kLineEnd);
                else if (gap > pitch * 1.5) out += QLatin1String(kLineEnd);
            }
            std::vector<const FlowLine*> row = rows[r];
            std::sort(row.begin(), row.end(), [](const FlowLine* a, const FlowLine* b) { return a->left < b->left; });
            QString text;
            int cursor = 0;   // characters written on this row
            for (const FlowLine* line : row) {
                int column = static_cast<int>(std::lround((line->left - left) / cell));
                if (cursor > 0 && column <= cursor) column = cursor + 1;
                text += QString(column - cursor, QLatin1Char(' '));
                text += line->text;
                cursor = column + lengthOf(line->text);
            }
            out += text;
            out += QLatin1String(kLineEnd);
        }
    }
    return out.toStdString();
}

} // namespace

std::string TextWriter::write(const FlowDocument& flow, Mode mode)
{
    return mode == Mode::Layout ? layout(flow) : readingOrder(flow);
}

} // namespace rawpage::core
