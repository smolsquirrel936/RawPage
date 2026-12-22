#include "core/export/RtfWriter.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <map>
#include <vector>

namespace rawpage::core {
namespace {

int twips(double points)
{
    return static_cast<int>(std::lround(points * 20.0));
}

// What a list counts in: RTF's `\levelnfc` -- 0 decimal, 2 lower roman, 3 upper letter, 4 lower letter, 23 bullet.
struct ListStyle {
    int numbering = 23;
    int start = 1;
    QString suffix;      // `.` or `)` after the number
    QString bullet;      // the bullet as written
};

int romanValue(const QString& text)
{
    static const std::map<QChar, int> values{{QLatin1Char('i'), 1}, {QLatin1Char('v'), 5}, {QLatin1Char('x'), 10},
                                             {QLatin1Char('l'), 50}, {QLatin1Char('c'), 100}};
    int total = 0;
    for (int i = 0; i < text.size(); ++i) {
        const auto at = values.find(text.at(i));
        if (at == values.end()) return 0;
        const auto next = i + 1 < text.size() ? values.find(text.at(i + 1)) : values.end();
        total += next != values.end() && next->second > at->second ? -at->second : at->second;
    }
    return total;
}

ListStyle styleOf(const FlowBlock& item)
{
    ListStyle style;
    QString marker = item.marker.trimmed();
    if (!item.ordered || marker.isEmpty()) {
        style.bullet = marker.isEmpty() ? QString(QChar(0x2022)) : marker;
        return style;
    }
    style.suffix = marker.right(1);
    marker.chop(1);
    bool number = false;
    const int value = marker.toInt(&number);
    if (number) {
        style.numbering = 0;
        style.start = std::max(1, value);
    } else if (marker.size() == 1 && marker.at(0).isUpper()) {
        style.numbering = 3;
        style.start = marker.at(0).unicode() - 'A' + 1;
    } else if (romanValue(marker) > 0 && (marker.size() > 1 || marker == QLatin1String("i"))) {
        style.numbering = 2;
        style.start = romanValue(marker);
    } else {
        style.numbering = 4;
        style.start = marker.isEmpty() ? 1 : marker.at(0).unicode() - 'a' + 1;
    }
    return style;
}

class Writer {
public:
    explicit Writer(const FlowDocument& flow) : flow_(flow) {}

    std::string run()
    {
        collectFonts();
        collectLists();
        double width = 595.276, height = 841.89;   // A4, when the flow says no page
        if (!flow_.layout.empty() && flow_.layout.front().box.size.width > 0.0) {
            width = flow_.layout.front().box.size.width;
            height = flow_.layout.front().box.size.height;
        }
        pageWidth_ = width;
        std::string body;
        std::size_t list = 0;
        bool inList = false;
        bool pendingPage = false;
        for (std::size_t b = 0; b < flow_.blocks.size(); ++b) {
            const FlowBlock& block = flow_.blocks[b];
            if (block.kind == FlowKind::PageBreak) {
                pendingPage = true;
                continue;
            }
            if (pendingPage) {
                body += "\\page\n";
                pendingPage = false;
            }
            if (block.kind != FlowKind::ListItem) inList = false;
            switch (block.kind) {
            case FlowKind::Heading:
                body += "\\pard\\plain" + direction(block) + "\\outlinelevel" + std::to_string(std::clamp(block.level, 1, 9) - 1)
                        + "\\keepn\\sb240\\sa120 " + runs(block.runs) + "\\par\n";
                break;
            case FlowKind::Paragraph: body += "\\pard\\plain" + direction(block) + "\\sa120 " + runs(block.runs) + "\\par\n"; break;
            case FlowKind::ListItem: {
                if (!inList) {
                    ++list;
                    inList = true;
                }
                const std::string ls = std::to_string(list);
                body += "\\pard\\plain" + direction(block) + "\\ls" + ls + "\\ilvl0\\fi-360\\li360\\sa60{\\listtext\\pard\\plain "
                        + RtfWriter::escaped(block.marker) + "\\tab}" + runs(block.runs) + "\\par\n";
                break;
            }
            case FlowKind::Table: body += table(block); break;
            case FlowKind::Picture: body += picture(flow_.pictures[static_cast<std::size_t>(block.picture)]); break;
            case FlowKind::PageBreak: break;
            }
        }

        std::string out = "{\\rtf1\\ansi\\ansicpg1252\\deff0\\uc1\n{\\fonttbl";
        for (std::size_t f = 0; f < fonts_.size(); ++f)
            out += "{\\f" + std::to_string(f) + "\\fnil\\fcharset0 " + fonts_[f] + ";}";
        out += "}\n{\\colortbl;\\red0\\green0\\blue0;}\n";
        if (!lists_.empty()) {
            out += "{\\*\\listtable\n";
            for (std::size_t l = 0; l < lists_.size(); ++l) out += listDefinition(lists_[l], static_cast<int>(l + 1));
            out += "}\n{\\*\\listoverridetable\n";
            for (std::size_t l = 0; l < lists_.size(); ++l) {
                const std::string id = std::to_string(l + 1);
                out += "{\\listoverride\\listid" + id + "\\listoverridecount0\\ls" + id + "}\n";
            }
            out += "}\n";
        }
        out += "{\\*\\generator RawPage;}\n";
        out += "\\paperw" + std::to_string(twips(width)) + "\\paperh" + std::to_string(twips(height))
               + "\\margl1134\\margr1134\\margt1134\\margb1134\\viewkind4\n";
        out += body;
        out += "}\n";
        return out;
    }

private:
    static std::string direction(const FlowBlock& block) { return block.rightToLeft ? "\\rtlpar\\qr" : "\\ltrpar\\ql"; }

    void collectFonts()
    {
        fonts_.push_back("Arial");
        const auto add = [this](const std::vector<FlowRun>& runs) {
            for (const FlowRun& run : runs) {
                std::string name;
                for (const QChar c : run.face)
                    if (c.unicode() > 0x20 && c.unicode() < 0x7F && c != QLatin1Char(';') && c != QLatin1Char('{') && c != QLatin1Char('}')
                        && c != QLatin1Char('\\'))
                        name += static_cast<char>(c.unicode());
                if (name.empty() || fontIndex_.count(run.face) != 0U) continue;
                fontIndex_[run.face] = static_cast<int>(fonts_.size());
                fonts_.push_back(name);
            }
        };
        for (const FlowBlock& block : flow_.blocks) {
            add(block.runs);
            for (const FlowCell& cell : block.cells) add(cell.runs);
        }
    }

    void collectLists()
    {
        bool inList = false;
        for (const FlowBlock& block : flow_.blocks) {
            if (block.kind == FlowKind::PageBreak) continue;
            if (block.kind != FlowKind::ListItem) {
                inList = false;
                continue;
            }
            if (!inList) lists_.push_back(styleOf(block));
            inList = true;
        }
    }

    static std::string listDefinition(const ListStyle& style, int id)
    {
        const std::string n = std::to_string(style.numbering);
        std::string text;
        std::string numbers;
        if (style.numbering == 23) {
            text = "{\\leveltext\\'01" + RtfWriter::escaped(style.bullet.left(1)) + ";}";
            numbers = "{\\levelnumbers;}";
        } else {
            text = "{\\leveltext\\'02\\'00" + RtfWriter::escaped(style.suffix) + ";}";
            numbers = "{\\levelnumbers\\'01;}";
        }
        return "{\\list\\listtemplateid" + std::to_string(id) + "\\listsimple{\\listlevel\\levelnfc" + n + "\\levelnfcn" + n
               + "\\leveljc0\\leveljcn0\\levelfollow0\\levelstartat" + std::to_string(style.start) + text + numbers
               + "\\fi-360\\li360}{\\listname ;}\\listid" + std::to_string(id) + "}\n";
    }

    std::string runGroup(const FlowRun& run) const
    {
        const auto font = fontIndex_.find(run.face);
        std::string out = "{\\f" + std::to_string(font != fontIndex_.end() ? font->second : 0);
        if (run.size > 0.0) out += "\\fs" + std::to_string(std::max(1, static_cast<int>(std::lround(run.size * 2.0))));
        if (run.bold) out += "\\b";
        if (run.italic) out += "\\i";
        return out + " " + RtfWriter::escaped(run.text) + "}";
    }

    std::string runs(const std::vector<FlowRun>& runs) const
    {
        std::string out;
        std::size_t i = 0;
        while (i < runs.size()) {
            const QString link = runs[i].link;
            std::size_t end = i + 1;
            if (!link.isEmpty())
                while (end < runs.size() && runs[end].link == link) ++end;
            std::string inner;
            for (std::size_t r = i; r < end; ++r) inner += runGroup(runs[r]);
            if (!link.isEmpty() && FlowBuilder::isKeptAddress(link)) {
                QString address = link.trimmed();
                address.remove(QLatin1Char('"'));
                out += "{\\field{\\*\\fldinst{HYPERLINK \"" + RtfWriter::escaped(address) + "\"}}{\\fldrslt{" + inner + "}}}";
            } else {
                out += inner;
            }
            i = end;
        }
        return out;
    }

    std::string table(const FlowBlock& table) const
    {
        const int rows = std::max(0, table.rows);
        const int columns = std::max(1, table.columns);
        // Which cell owns each place.
        std::vector<std::vector<const FlowCell*>> owner(static_cast<std::size_t>(rows), std::vector<const FlowCell*>(static_cast<std::size_t>(columns)));
        for (const FlowCell& cell : table.cells)
            for (int r = cell.row; r < std::min(rows, cell.row + cell.rowSpan); ++r)
                for (int c = cell.column; c < std::min(columns, cell.column + cell.columnSpan); ++c)
                    if (r >= 0 && c >= 0) owner[static_cast<std::size_t>(r)][static_cast<std::size_t>(c)] = &cell;
        double width = table.box.size.width > 0.0 ? table.box.size.width : pageWidth_ - 113.4;
        const int columnWidth = std::max(360, twips(width) / columns);
        const std::string border = table.ruled ? "\\clbrdrt\\brdrs\\brdrw10\\clbrdrl\\brdrs\\brdrw10\\clbrdrb\\brdrs\\brdrw10\\clbrdrr\\brdrs\\brdrw10" : "";
        std::string out;
        for (int r = 0; r < rows; ++r) {
            out += "\\trowd\\trgaph108\\trleft0";
            for (int c = 0; c < columns; ++c) {
                const FlowCell* cell = owner[static_cast<std::size_t>(r)][static_cast<std::size_t>(c)];
                if (cell != nullptr && cell->rowSpan > 1) out += r == cell->row ? "\\clvmgf" : "\\clvmrg";
                if (cell != nullptr && cell->columnSpan > 1) out += c == cell->column ? "\\clmgf" : "\\clmrg";
                out += border + "\\cellx" + std::to_string((c + 1) * columnWidth);
            }
            out += "\n";
            for (int c = 0; c < columns; ++c) {
                const FlowCell* cell = owner[static_cast<std::size_t>(r)][static_cast<std::size_t>(c)];
                out += "\\pard\\plain\\intbl ";
                if (cell != nullptr && cell->row == r && cell->column == c) out += runs(cell->runs);
                out += "\\cell\n";
            }
            out += "\\row\n";
        }
        out += "\\pard\\plain\n";
        return out;
    }

    std::string picture(const FlowPicture& picture) const
    {
        static const char* const hex = "0123456789abcdef";
        std::string out = "\\pard\\plain{\\pict";
        out += picture.mime == QLatin1String("image/jpeg") ? "\\jpegblip" : "\\pngblip";
        out += "\\picw" + std::to_string(picture.width) + "\\pich" + std::to_string(picture.height) + "\\picwgoal"
               + std::to_string(twips(picture.box.size.width)) + "\\pichgoal" + std::to_string(twips(picture.box.size.height)) + "\n";
        for (std::size_t i = 0; i < picture.bytes.size(); ++i) {
            const auto byte = static_cast<unsigned char>(picture.bytes[i]);
            out += hex[byte >> 4];
            out += hex[byte & 0x0F];
            if (i % 64 == 63) out += "\n";
        }
        out += "}\\par\n";
        return out;
    }

    const FlowDocument& flow_;
    std::vector<std::string> fonts_;
    std::map<QString, int> fontIndex_;
    std::vector<ListStyle> lists_;
    double pageWidth_ = 595.276;
};

} // namespace

std::string RtfWriter::escaped(const QString& text)
{
    std::string out;
    out.reserve(static_cast<std::size_t>(text.size()));
    for (const QChar c : text) {
        const char16_t unit = c.unicode();
        if (unit == u'\\' || unit == u'{' || unit == u'}') {
            out += '\\';
            out += static_cast<char>(unit);
        } else if (unit == u'\t') {
            out += "\\tab ";
        } else if (unit == u'\n' || unit == u'\r') {
            out += "\\line ";
        } else if (unit < 0x20 || unit == 0x7F) {
            // A control character has no place in a document's text.
        } else if (unit < 0x80) {
            out += static_cast<char>(unit);
        } else {
            out += "\\u" + std::to_string(static_cast<int>(static_cast<std::int16_t>(unit))) + "?";
        }
    }
    return out;
}

std::string RtfWriter::write(const FlowDocument& flow)
{
    Writer writer(flow);
    return writer.run();
}

} // namespace rawpage::core
