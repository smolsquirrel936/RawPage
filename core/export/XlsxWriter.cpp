#include "core/export/XlsxWriter.h"

#include "core/export/DocxWriter.h"

#include <QRegularExpression>

#include <algorithm>
#include <map>
#include <set>
#include <tuple>
#include <vector>

namespace rawpage::core {
namespace {

constexpr const char* kXml = "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\r\n";
constexpr const char* kMain = "http://schemas.openxmlformats.org/spreadsheetml/2006/main";
constexpr const char* kR = "http://schemas.openxmlformats.org/officeDocument/2006/relationships";
constexpr const char* kRelTypes = "http://schemas.openxmlformats.org/officeDocument/2006/relationships/";
constexpr int kMaxCellText = 32767;   // Excel's limit on a cell's characters
constexpr int kFirstCustomFormat = 164;

std::string xml(const QString& text)
{
    return DocxWriter::escaped(text);
}

std::string number(long long value)
{
    return std::to_string(value);
}

// A cell's text cut to what a cell holds, never through a surrogate pair.
QString cellText(QString text)
{
    if (text.size() <= kMaxCellText) return text;
    qsizetype end = kMaxCellText;
    if (text.at(end - 1).isHighSurrogate()) --end;
    text.truncate(end);
    return text;
}

bool startsLikeAFormula(const QString& text)
{
    if (text.isEmpty()) return false;
    const QChar first = text.at(0);
    return first == QLatin1Char('=') || first == QLatin1Char('+') || first == QLatin1Char('-') || first == QLatin1Char('@');
}

// numFmtId, bold, bordered, quotePrefix
using StyleKey = std::tuple<int, bool, bool, bool>;

struct Cell {
    int string = -1;          // into the shared strings; -1 with `value` empty: an empty cell (a border alone)
    std::string value;        // a number, as written less its commas
    int style = 0;
};

struct Sheet {
    QString name;
    std::map<std::pair<int, int>, Cell> cells;   // (row, column), 0-based
    std::vector<std::string> merges;
    std::map<int, int> widths;                   // a column's widest text, in characters
};

class Book {
public:
    Book(const FlowDocument& flow, XlsxWriter::Sheets sheets, const XlsxWriter::Names& names) : flow_(flow), names_(names)
    {
        styles_.push_back(StyleKey{0, false, false, false});
        styleIds_[styles_.front()] = 0;
        bool tables = false;
        for (const FlowBlock& block : flow.blocks) tables = tables || block.kind == FlowKind::Table;
        tablesFound_ = sheets == XlsxWriter::Sheets::PerPage || tables;
        if (sheets == XlsxWriter::Sheets::PerTable && tables) perTable();
        else perPage();
    }

    OpcPackage run(XlsxWriter::Written* said) const
    {
        OpcPackage package;
        package.add(QStringLiteral("[Content_Types].xml"), contentTypes());
        package.add(QStringLiteral("_rels/.rels"), packageRelationships());
        package.add(QStringLiteral("docProps/core.xml"), coreProperties());
        package.add(QStringLiteral("docProps/app.xml"),
                    std::string(kXml) + "<Properties xmlns=\"http://schemas.openxmlformats.org/officeDocument/2006/extended-properties\">"
                                        "<Application>RawPage</Application></Properties>");
        package.add(QStringLiteral("xl/workbook.xml"), workbook());
        package.add(QStringLiteral("xl/_rels/workbook.xml.rels"), workbookRelationships());
        package.add(QStringLiteral("xl/styles.xml"), stylesheet());
        package.add(QStringLiteral("xl/sharedStrings.xml"), sharedStrings());
        for (std::size_t s = 0; s < sheets_.size(); ++s)
            package.add(QStringLiteral("xl/worksheets/sheet%1.xml").arg(s + 1), worksheet(sheets_[s]));
        if (said != nullptr) {
            said->sheets = static_cast<int>(sheets_.size());
            said->tablesFound = tablesFound_;
        }
        return package;
    }

private:
    // --- the sheets ----------------------------------------------------------------------------------------------------

    void perTable()
    {
        int n = 0;
        for (const FlowBlock& block : flow_.blocks) {
            if (block.kind != FlowKind::Table) continue;
            Sheet& sheet = addSheet(names_.table, ++n);
            putTable(sheet, block, 0);
        }
    }

    void perPage()
    {
        // Every page the flow read, in its order -- a page with no block still a sheet, so sheet N is page N.
        std::vector<int> pages;
        for (const FlowLayoutPage& page : flow_.layout) pages.push_back(page.page);
        for (const FlowBlock& block : flow_.blocks)
            if (block.kind != FlowKind::PageBreak && std::find(pages.begin(), pages.end(), block.page) == pages.end())
                pages.push_back(block.page);
        if (pages.empty()) pages.push_back(0);   // a workbook holds a sheet
        int n = 0;
        for (const int page : pages) {
            Sheet& sheet = addSheet(names_.page, ++n);
            int row = 0;
            for (const FlowBlock& block : flow_.blocks) {
                if (block.page != page) continue;
                switch (block.kind) {
                case FlowKind::Table:
                    row += putTable(sheet, block, row) + 1;
                    break;
                case FlowKind::Heading:
                case FlowKind::Paragraph:
                case FlowKind::ListItem: {
                    QString text = block.text();
                    if (block.kind == FlowKind::ListItem && !block.marker.isEmpty()) text = block.marker + QLatin1Char(' ') + text;
                    if (text.trimmed().isEmpty()) break;
                    put(sheet, row, 0, text, block.kind == FlowKind::Heading || boldRuns(block.runs), false, false);
                    ++row;
                    break;
                }
                case FlowKind::Picture:
                case FlowKind::PageBreak: break;
                }
            }
        }
    }

    Sheet& addSheet(const QString& pattern, int n)
    {
        QString wanted = pattern.contains(QLatin1String("%1")) ? QString(pattern).arg(n) : QString::number(n);
        QString name = XlsxWriter::sheetName(wanted);
        // No two alike, as Excel compares them: without regard to case.
        for (int again = 2; usedNames_.count(name.toLower()) != 0; ++again) {
            const QString tail = QStringLiteral(" (%1)").arg(again);
            name = XlsxWriter::sheetName(wanted.left(31 - tail.size()) + tail);
        }
        usedNames_.insert(name.toLower());
        sheets_.push_back(Sheet{name, {}, {}, {}});
        return sheets_.back();
    }

    static bool boldRuns(const std::vector<FlowRun>& runs)
    {
        bool any = false;
        for (const FlowRun& run : runs) {
            if (run.text.trimmed().isEmpty()) continue;
            if (!run.bold) return false;
            any = true;
        }
        return any;
    }

    // A table at `row0`, column A; answers the rows it takes.
    int putTable(Sheet& sheet, const FlowBlock& table, int row0)
    {
        const int rows = std::max(0, table.rows);
        const int columns = std::max(1, table.columns);
        std::vector<std::vector<bool>> owned(static_cast<std::size_t>(rows), std::vector<bool>(static_cast<std::size_t>(columns), false));
        for (const FlowCell& cell : table.cells) {
            if (cell.row < 0 || cell.row >= rows || cell.column < 0 || cell.column >= columns) continue;
            const int down = std::clamp(cell.rowSpan, 1, rows - cell.row);
            const int across = std::clamp(cell.columnSpan, 1, columns - cell.column);
            const QString text = cell.text().trimmed();
            put(sheet, row0 + cell.row, cell.column, text, boldRuns(cell.runs), table.ruled, true);
            if (across == 1) sheet.widths[cell.column] = std::max(sheet.widths[cell.column], static_cast<int>(text.size()));
            for (int r = cell.row; r < cell.row + down; ++r)
                for (int c = cell.column; c < cell.column + across; ++c) {
                    owned[static_cast<std::size_t>(r)][static_cast<std::size_t>(c)] = true;
                    if ((r != cell.row || c != cell.column) && table.ruled) put(sheet, row0 + r, c, QString(), false, true, false);
                }
            if (down > 1 || across > 1)
                sheet.merges.push_back((XlsxWriter::columnName(cell.column) + QString::number(row0 + cell.row + 1) + QLatin1Char(':')
                                        + XlsxWriter::columnName(cell.column + across - 1) + QString::number(row0 + cell.row + down))
                                           .toStdString());
        }
        // A place no cell owns, in a ruled table: an empty cell with the rule round it.
        if (table.ruled)
            for (int r = 0; r < rows; ++r)
                for (int c = 0; c < columns; ++c)
                    if (!owned[static_cast<std::size_t>(r)][static_cast<std::size_t>(c)]) put(sheet, row0 + r, c, QString(), false, true, false);
        return rows;
    }

    // One cell. `numbers`: a table's cell, whose text may be a number; a paragraph's never is.
    void put(Sheet& sheet, int row, int column, const QString& given, bool bold, bool bordered, bool numbers)
    {
        Cell cell;
        const QString text = cellText(given);
        const std::optional<XlsxWriter::Number> asNumber = numbers ? XlsxWriter::numberOf(text) : std::nullopt;
        if (asNumber) {
            cell.value = text.trimmed().remove(QLatin1Char(',')).toStdString();
            cell.style = style(StyleKey{formatOf(*asNumber), bold, bordered, false});
        } else if (!text.isEmpty()) {
            cell.string = stringOf(text);
            cell.style = style(StyleKey{0, bold, bordered, startsLikeAFormula(text)});
        } else {
            if (!bordered && !bold) return;
            cell.style = style(StyleKey{0, bold, bordered, false});
        }
        sheet.cells[{row, column}] = std::move(cell);
    }

    int stringOf(const QString& text)
    {
        ++stringUses_;
        const auto at = stringIds_.find(text);
        if (at != stringIds_.end()) return at->second;
        const int id = static_cast<int>(strings_.size());
        strings_.push_back(text);
        stringIds_[text] = id;
        return id;
    }

    int style(const StyleKey& key)
    {
        const auto at = styleIds_.find(key);
        if (at != styleIds_.end()) return at->second;
        const int id = static_cast<int>(styles_.size());
        styles_.push_back(key);
        styleIds_[key] = id;
        return id;
    }

    // The number format that shows the number as it was written: its places, and its thousands where they were marked.
    int formatOf(const XlsxWriter::Number& n)
    {
        if (n.decimals == 0) return n.grouped ? 3 : 0;          // `#,##0`, or General
        if (n.decimals == 2) return n.grouped ? 4 : 2;          // `#,##0.00`, `0.00`
        const QString code = (n.grouped ? QStringLiteral("#,##0.") : QStringLiteral("0.")) + QString(n.decimals, QLatin1Char('0'));
        const auto at = formats_.find(code);
        if (at != formats_.end()) return at->second;
        const int id = kFirstCustomFormat + static_cast<int>(formats_.size());
        formats_[code] = id;
        return id;
    }

    // --- the parts -----------------------------------------------------------------------------------------------------

    std::string worksheet(const Sheet& sheet) const
    {
        int lastRow = 0;
        int lastColumn = 0;
        for (const auto& [at, cell] : sheet.cells) {
            lastRow = std::max(lastRow, at.first);
            lastColumn = std::max(lastColumn, at.second);
        }
        std::string out = std::string(kXml) + "<worksheet xmlns=\"" + kMain + "\" xmlns:r=\"" + kR + "\"><dimension ref=\"A1";
        if (!sheet.cells.empty() && (lastRow > 0 || lastColumn > 0))
            out += ":" + XlsxWriter::columnName(lastColumn).toStdString() + number(lastRow + 1);
        out += "\"/><sheetViews><sheetView workbookViewId=\"0\"/></sheetViews><sheetFormatPr defaultRowHeight=\"15\"/>";
        if (!sheet.widths.empty()) {
            out += "<cols>";
            for (const auto& [column, chars] : sheet.widths) {
                const int width = std::clamp(chars + 2, 8, 60);
                out += "<col min=\"" + number(column + 1) + "\" max=\"" + number(column + 1) + "\" width=\"" + number(width)
                       + "\" customWidth=\"1\"/>";
            }
            out += "</cols>";
        }
        out += "<sheetData>";
        int open = -1;
        for (const auto& [at, cell] : sheet.cells) {
            if (at.first != open) {
                if (open >= 0) out += "</row>";
                open = at.first;
                out += "<row r=\"" + number(open + 1) + "\">";
            }
            out += "<c r=\"" + XlsxWriter::columnName(at.second).toStdString() + number(at.first + 1) + "\"";
            if (cell.style != 0) out += " s=\"" + number(cell.style) + "\"";
            if (cell.string >= 0) out += " t=\"s\"><v>" + number(cell.string) + "</v></c>";
            else if (!cell.value.empty()) out += "><v>" + cell.value + "</v></c>";
            else out += "/>";
        }
        if (open >= 0) out += "</row>";
        out += "</sheetData>";
        if (!sheet.merges.empty()) {
            out += "<mergeCells count=\"" + number(static_cast<long long>(sheet.merges.size())) + "\">";
            for (const std::string& merge : sheet.merges) out += "<mergeCell ref=\"" + merge + "\"/>";
            out += "</mergeCells>";
        }
        return out + "<pageMargins left=\"0.7\" right=\"0.7\" top=\"0.75\" bottom=\"0.75\" header=\"0.3\" footer=\"0.3\"/></worksheet>";
    }

    std::string workbook() const
    {
        std::string out = std::string(kXml) + "<workbook xmlns=\"" + kMain + "\" xmlns:r=\"" + kR
                          + "\"><bookViews><workbookView/></bookViews><sheets>";
        for (std::size_t s = 0; s < sheets_.size(); ++s)
            out += "<sheet name=\"" + xml(sheets_[s].name) + "\" sheetId=\"" + number(static_cast<long long>(s + 1)) + "\" r:id=\"rId"
                   + number(static_cast<long long>(s + 1)) + "\"/>";
        return out + "</sheets></workbook>";
    }

    std::string workbookRelationships() const
    {
        std::string out = std::string(kXml) + "<Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\">";
        for (std::size_t s = 0; s < sheets_.size(); ++s)
            out += "<Relationship Id=\"rId" + number(static_cast<long long>(s + 1)) + "\" Type=\"" + kRelTypes
                   + "worksheet\" Target=\"worksheets/sheet" + number(static_cast<long long>(s + 1)) + ".xml\"/>";
        const long long next = static_cast<long long>(sheets_.size()) + 1;
        out += "<Relationship Id=\"rId" + number(next) + "\" Type=\"" + kRelTypes + "styles\" Target=\"styles.xml\"/>";
        out += "<Relationship Id=\"rId" + number(next + 1) + "\" Type=\"" + kRelTypes + "sharedStrings\" Target=\"sharedStrings.xml\"/>";
        return out + "</Relationships>";
    }

    std::string sharedStrings() const
    {
        std::string out = std::string(kXml) + "<sst xmlns=\"" + kMain + "\" count=\"" + number(stringUses_)
                          + "\" uniqueCount=\"" + number(static_cast<long long>(strings_.size())) + "\">";
        for (const QString& text : strings_) out += "<si><t xml:space=\"preserve\">" + xml(text) + "</t></si>";
        return out + "</sst>";
    }

    std::string stylesheet() const
    {
        std::string out = std::string(kXml) + "<styleSheet xmlns=\"" + kMain + "\">";
        if (!formats_.empty()) {
            std::vector<std::pair<int, QString>> byId;
            for (const auto& [code, id] : formats_) byId.emplace_back(id, code);
            std::sort(byId.begin(), byId.end());
            out += "<numFmts count=\"" + number(static_cast<long long>(byId.size())) + "\">";
            for (const auto& [id, code] : byId) out += "<numFmt numFmtId=\"" + number(id) + "\" formatCode=\"" + xml(code) + "\"/>";
            out += "</numFmts>";
        }
        out += "<fonts count=\"2\"><font><sz val=\"11\"/><name val=\"Calibri\"/><family val=\"2\"/></font>"
               "<font><b/><sz val=\"11\"/><name val=\"Calibri\"/><family val=\"2\"/></font></fonts>"
               "<fills count=\"2\"><fill><patternFill patternType=\"none\"/></fill><fill><patternFill patternType=\"gray125\"/></fill></fills>"
               "<borders count=\"2\"><border><left/><right/><top/><bottom/><diagonal/></border>"
               "<border><left style=\"thin\"><color auto=\"1\"/></left><right style=\"thin\"><color auto=\"1\"/></right>"
               "<top style=\"thin\"><color auto=\"1\"/></top><bottom style=\"thin\"><color auto=\"1\"/></bottom><diagonal/></border></borders>"
               "<cellStyleXfs count=\"1\"><xf numFmtId=\"0\" fontId=\"0\" fillId=\"0\" borderId=\"0\"/></cellStyleXfs>";
        out += "<cellXfs count=\"" + number(static_cast<long long>(styles_.size())) + "\">";
        for (const StyleKey& key : styles_) {
            const auto& [format, bold, bordered, quote] = key;
            out += "<xf numFmtId=\"" + number(format) + "\" fontId=\"" + (bold ? "1" : "0") + "\" fillId=\"0\" borderId=\""
                   + (bordered ? "1" : "0") + "\" xfId=\"0\"";
            if (format != 0) out += " applyNumberFormat=\"1\"";
            if (bold) out += " applyFont=\"1\"";
            if (bordered) out += " applyBorder=\"1\"";
            if (quote) out += " quotePrefix=\"1\"";
            out += "/>";
        }
        out += "</cellXfs><cellStyles count=\"1\"><cellStyle name=\"Normal\" xfId=\"0\" builtinId=\"0\"/></cellStyles></styleSheet>";
        return out;
    }

    std::string contentTypes() const
    {
        std::string out = std::string(kXml) + "<Types xmlns=\"http://schemas.openxmlformats.org/package/2006/content-types\">"
                          "<Default Extension=\"rels\" ContentType=\"application/vnd.openxmlformats-package.relationships+xml\"/>"
                          "<Default Extension=\"xml\" ContentType=\"application/xml\"/>";
        const auto overridden = [&out](const std::string& name, const char* type) {
            out += "<Override PartName=\"" + name + "\" ContentType=\"" + type + "\"/>";
        };
        overridden("/docProps/app.xml", "application/vnd.openxmlformats-officedocument.extended-properties+xml");
        overridden("/docProps/core.xml", "application/vnd.openxmlformats-package.core-properties+xml");
        overridden("/xl/sharedStrings.xml", "application/vnd.openxmlformats-officedocument.spreadsheetml.sharedStrings+xml");
        overridden("/xl/styles.xml", "application/vnd.openxmlformats-officedocument.spreadsheetml.styles+xml");
        overridden("/xl/workbook.xml", "application/vnd.openxmlformats-officedocument.spreadsheetml.sheet.main+xml");
        for (std::size_t s = 0; s < sheets_.size(); ++s)
            overridden("/xl/worksheets/sheet" + number(static_cast<long long>(s + 1)) + ".xml",
                       "application/vnd.openxmlformats-officedocument.spreadsheetml.worksheet+xml");
        return out + "</Types>";
    }

    static std::string packageRelationships()
    {
        return std::string(kXml) + "<Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\">"
               "<Relationship Id=\"rId1\" Type=\"" + kRelTypes + "officeDocument\" Target=\"xl/workbook.xml\"/>"
               "<Relationship Id=\"rId2\" Type=\"http://schemas.openxmlformats.org/package/2006/relationships/metadata/core-properties\" Target=\"docProps/core.xml\"/>"
               "<Relationship Id=\"rId3\" Type=\"" + kRelTypes + "extended-properties\" Target=\"docProps/app.xml\"/></Relationships>";
    }

    std::string coreProperties() const
    {
        std::string out = std::string(kXml) + "<cp:coreProperties xmlns:cp=\"http://schemas.openxmlformats.org/package/2006/metadata/core-properties\""
                          " xmlns:dc=\"http://purl.org/dc/elements/1.1/\">";
        if (!flow_.title.trimmed().isEmpty()) out += "<dc:title>" + xml(flow_.title.trimmed()) + "</dc:title>";
        return out + "</cp:coreProperties>";
    }

    const FlowDocument& flow_;
    XlsxWriter::Names names_;
    bool tablesFound_ = true;
    std::vector<Sheet> sheets_;
    std::set<QString> usedNames_;
    std::vector<QString> strings_;
    std::map<QString, int> stringIds_;
    int stringUses_ = 0;
    std::vector<StyleKey> styles_;
    std::map<StyleKey, int> styleIds_;
    std::map<QString, int> formats_;   // a custom format's code, and its id
};

} // namespace

std::optional<XlsxWriter::Number> XlsxWriter::numberOf(const QString& given)
{
    static const QRegularExpression shape(QStringLiteral("^-?(?:[0-9]{1,3}(?:,[0-9]{3})+|[0-9]+)(?:\\.([0-9]+))?$"));
    const QString text = given.trimmed();
    const QRegularExpressionMatch match = shape.match(text);
    if (!match.hasMatch()) return std::nullopt;
    const bool negative = text.startsWith(QLatin1Char('-'));
    QString digits = negative ? text.mid(1) : text;
    digits.remove(QLatin1Char(','));
    const qsizetype point = digits.indexOf(QLatin1Char('.'));
    const QString whole = point < 0 ? digits : digits.left(point);
    // `007` is an identifier, not seven; `0` and `0.5` are numbers.
    if (whole.size() > 1 && whole.startsWith(QLatin1Char('0'))) return std::nullopt;
    // Fifteen significant digits is what a double holds exactly as a decimal.
    QString significant = digits;
    significant.remove(QLatin1Char('.'));
    while (significant.startsWith(QLatin1Char('0'))) significant.remove(0, 1);
    if (significant.size() > 15) return std::nullopt;
    Number out;
    out.value = digits.toDouble() * (negative ? -1.0 : 1.0);
    if (negative && out.value == 0.0) return std::nullopt;   // `-0` shows as `0`: kept as written
    out.decimals = point < 0 ? 0 : static_cast<int>(digits.size() - point - 1);
    out.grouped = text.contains(QLatin1Char(','));
    return out;
}

QString XlsxWriter::columnName(int column)
{
    QString out;
    int n = std::max(0, column) + 1;
    while (n > 0) {
        const int rest = (n - 1) % 26;
        out.prepend(QChar(u'A' + rest));
        n = (n - 1) / 26;
    }
    return out;
}

QString XlsxWriter::sheetName(const QString& wanted)
{
    QString out;
    for (const QChar c : wanted) {
        const char16_t u = c.unicode();
        if (u == u'[' || u == u']' || u == u':' || u == u'*' || u == u'?' || u == u'/' || u == u'\\' || u < 0x20) out += QLatin1Char('_');
        else out += c;
    }
    out = out.trimmed();
    // Excel will not take a name that begins or ends with an apostrophe.
    while (out.startsWith(QLatin1Char('\''))) out.remove(0, 1);
    while (out.endsWith(QLatin1Char('\''))) out.chop(1);
    if (out.size() > 31) {
        qsizetype end = 31;
        if (out.at(end - 1).isHighSurrogate()) --end;
        out.truncate(end);
    }
    if (out.isEmpty()) out = QStringLiteral("1");
    return out;
}

OpcPackage XlsxWriter::package(const FlowDocument& flow, Sheets sheets, const Names& names, Written* said)
{
    const Book book(flow, sheets, names);
    return book.run(said);
}

Result<XlsxWriter::Written> XlsxWriter::write(const FlowDocument& flow, Sheets sheets, const Names& names)
{
    Written out;
    Result<std::string> bytes = package(flow, sheets, names, &out).bytes();
    if (!bytes) return bytes.error();
    out.bytes = std::move(bytes.value());
    return out;
}

} // namespace rawpage::core
