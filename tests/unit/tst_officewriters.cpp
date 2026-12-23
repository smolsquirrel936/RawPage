// Stage 8 T16 -- `core/export/XlsxWriter` and `core/export/PptxWriter`, decisions D8-27 and D8-28
// (`Stage8-SaveExport-Plan.md` §3.7). The headless half of guide cases A-91, A-92 and A-93
// (`Stage8-SaveExport-Testing-Guide.md` §5.17, §5.18): a flow's tables as sheets, its pages as slides.
//
// WHAT IT DOES NOT COVER (convention 19): no Office reads anything here. The parts are read BEFORE they are zipped
// (`package`) and checked as XML by QtCore's `QXmlStreamReader` and as text; `OpcPackage`'s ZIP is `tst_docxwriter`'s.
// Where a box's baseline lands is the WRITER'S arithmetic here -- that PowerPoint puts it there is measured in the real
// PowerPoint (A-93); that Excel shows `=1+1` and computes nothing is read from the real Excel (A-92). Python's `zipfile`
// and `xml.etree` unpack and judge the real packages of the labelled files (`tools/export-fidelity/package.py`, run by
// `render.flowexport.score`).

#include <catch2/catch_test_macros.hpp>

#include "core/export/FlowDocument.h"
#include "core/export/FlowExport.h"
#include "core/export/OpcPackage.h"
#include "core/export/PptxWriter.h"
#include "core/export/XlsxWriter.h"
#include "core/settings/Settings.h"
#include "core/settings/SettingsSchema.h"

#include <QByteArray>
#include <QDir>
#include <QRegularExpression>
#include <QString>
#include <QStringList>
#include <QTemporaryDir>
#include <QXmlStreamReader>

#include <cmath>
#include <iterator>
#include <string>
#include <vector>

using namespace rawpage::core;

namespace {

QString xmlError(const std::string& part)
{
    QXmlStreamReader reader(QByteArray::fromRawData(part.data(), static_cast<qsizetype>(part.size())));
    while (!reader.atEnd()) reader.readNext();
    return reader.hasError() ? reader.errorString() : QString();
}

QString partText(const OpcPackage& package, const QString& name)
{
    const std::string* part = package.part(name);
    return part != nullptr ? QString::fromUtf8(part->data(), static_cast<qsizetype>(part->size())) : QString();
}

FlowRun textRun(const QString& text, bool bold = false)
{
    FlowRun run;
    run.text = text;
    run.face = QStringLiteral("Helvetica");
    run.size = 11.0;
    run.bold = bold;
    return run;
}

FlowCell cell(int row, int column, const QString& text, int rowSpan = 1, int columnSpan = 1, bool bold = false)
{
    FlowCell out;
    out.row = row;
    out.column = column;
    out.rowSpan = rowSpan;
    out.columnSpan = columnSpan;
    out.runs = {textRun(text, bold)};
    return out;
}

FlowBlock paragraph(int page, const QString& text, FlowKind kind = FlowKind::Paragraph)
{
    FlowBlock block;
    block.kind = kind;
    block.page = page;
    block.runs = {textRun(text)};
    return block;
}

// An invoice's table: a header across two columns, numbers as a person writes them, and a formula that is text.
FlowBlock invoiceTable(int page, bool ruled)
{
    FlowBlock table;
    table.kind = FlowKind::Table;
    table.page = page;
    table.rows = 4;
    table.columns = 3;
    table.ruled = ruled;
    table.cells = {cell(0, 0, QStringLiteral("Item"), 1, 1, true), cell(0, 1, QStringLiteral("Price"), 1, 2, true),
                   cell(1, 0, QStringLiteral("=1+1")),         cell(1, 1, QStringLiteral("64.50")),
                   cell(1, 2, QStringLiteral("1,402.5")),      cell(2, 0, QStringLiteral("P-100")),
                   cell(2, 1, QStringLiteral("-12")),          cell(2, 2, QStringLiteral("007")),
                   cell(3, 0, QStringLiteral("@total")),       cell(3, 1, QStringLiteral("1,200"))};
    return table;
}

FlowLayoutPage layoutPage(int page, double width, double height, int quarters = 0)
{
    FlowLayoutPage out;
    out.page = page;
    out.box = PdfRect{PdfPoint{0, 0}, PdfSize{width, height}};
    out.quarters = quarters;
    return out;
}

// The cell `ref`'s element in a sheet, or empty.
QString cellXml(const QString& sheet, const QString& ref)
{
    const QRegularExpression one(QStringLiteral("<c r=\"%1\"[^>/]*(/>|>.*?</c>)").arg(ref));
    const QRegularExpressionMatch match = one.match(sheet);
    return match.hasMatch() ? match.captured(0) : QString();
}

// The `xf` a cell's `s` names, from the styles part.
QString styleOf(const QString& styles, const QString& cellElement)
{
    const QRegularExpressionMatch s = QRegularExpression(QStringLiteral(" s=\"(\\d+)\"")).match(cellElement);
    const int index = s.hasMatch() ? s.captured(1).toInt() : 0;
    const int from = static_cast<int>(styles.indexOf(QStringLiteral("<cellXfs")));
    const QStringList xfs = styles.mid(from, styles.indexOf(QStringLiteral("</cellXfs>"), from) - from).split(QStringLiteral("<xf ")).mid(1);
    return index < xfs.size() ? xfs[index] : QString();
}

QString sharedString(const QString& strings, const QString& cellElement)
{
    const QRegularExpressionMatch v = QRegularExpression(QStringLiteral("<v>(\\d+)</v>")).match(cellElement);
    const QStringList all = strings.split(QStringLiteral("<si>")).mid(1);
    const int at = v.hasMatch() ? v.captured(1).toInt() : -1;
    if (at < 0 || at >= all.size()) return QString();
    QString text = all[at];
    text = text.mid(text.indexOf(QLatin1Char('>')) + 1);
    return text.left(text.indexOf(QStringLiteral("</t>")));
}

long long attribute(const QString& element, const QString& name)
{
    const QRegularExpressionMatch m = QRegularExpression(QStringLiteral("%1=\"(-?\\d+)\"").arg(name)).match(element);
    return m.hasMatch() ? m.captured(1).toLongLong() : -1;
}

FlowLine lineAt(const QString& text, double left, double right, double baseline, double size)
{
    FlowLine out;
    out.text = text;
    out.left = left;
    out.right = right;
    out.baseline = baseline;
    out.size = size;
    return out;
}

long long emu(double points)
{
    return std::llround(points * 12700.0);
}

} // namespace

TEST_CASE("xlsxwriter reads a number as a person writes one and nothing else", "[core][export][xlsx][A-92]")
{
    struct Yes {
        const char* text;
        double value;
        int decimals;
        bool grouped;
    };
    for (const Yes& yes : {Yes{"500", 500, 0, false}, Yes{"0.02", 0.02, 2, false}, Yes{"64.50", 64.5, 2, false},
                           Yes{"1,402.5", 1402.5, 1, true}, Yes{"-12", -12, 0, false}, Yes{"1,200", 1200, 0, true}, Yes{"0", 0, 0, false},
                           Yes{" 55.5 ", 55.5, 1, false}, Yes{"123456789012345", 123456789012345.0, 0, false}}) {
        INFO(yes.text);
        const auto n = XlsxWriter::numberOf(QString::fromLatin1(yes.text));
        REQUIRE(n.has_value());
        CHECK(n->value == yes.value);
        CHECK(n->decimals == yes.decimals);
        CHECK(n->grouped == yes.grouped);
    }
    // An identifier, a date, a formula, a code, a sign or a unit, a mis-grouped thousand, past fifteen digits, minus zero.
    for (const char* no : {"007", "=1+1", "P-100", "31 August 2026", "1,2", "12,34", "1,2345", "1.2.3", "1e5", "$5", "5%", ".5", "5.",
                           "1234567890123456", "-0", "-0.00", "", " ", "+5", "--5", "1 000"}) {
        INFO(no);
        CHECK_FALSE(XlsxWriter::numberOf(QString::fromLatin1(no)).has_value());
    }
}

TEST_CASE("xlsxwriter writes a sheet per table with numbers as numbers and text never a formula", "[core][export][xlsx][A-92]")
{
    FlowDocument flow;
    flow.title = QStringLiteral("invoice");
    flow.layout = {layoutPage(0, 595, 842)};
    flow.blocks = {paragraph(0, QStringLiteral("Before")), invoiceTable(0, true), paragraph(0, QStringLiteral("Between")),
                   invoiceTable(0, false)};
    XlsxWriter::Written said;
    const OpcPackage package = XlsxWriter::package(flow, XlsxWriter::Sheets::PerTable,
                                                   {QStringLiteral("Table %1"), QStringLiteral("Page %1")}, &said);
    CHECK(said.sheets == 2);
    CHECK(said.tablesFound);
    const QString workbook = partText(package, QStringLiteral("xl/workbook.xml"));
    CHECK(workbook.contains(QStringLiteral("<sheet name=\"Table 1\" sheetId=\"1\" r:id=\"rId1\"/>")));
    CHECK(workbook.contains(QStringLiteral("<sheet name=\"Table 2\" sheetId=\"2\" r:id=\"rId2\"/>")));

    const QString sheet = partText(package, QStringLiteral("xl/worksheets/sheet1.xml"));
    const QString styles = partText(package, QStringLiteral("xl/styles.xml"));
    const QString strings = partText(package, QStringLiteral("xl/sharedStrings.xml"));
    // THE TABLE AT A1, NOTHING ELSE ON ITS SHEET.
    CHECK(sheet.contains(QStringLiteral("<dimension ref=\"A1:C4\"/>")));
    CHECK_FALSE(strings.contains(QStringLiteral("Before")));
    // NO FORMULA ANYWHERE: `=1+1` a shared string, quote-prefixed as Excel stores a typed `'=1+1`.
    CHECK_FALSE(sheet.contains(QStringLiteral("<f")));
    const QString formula = cellXml(sheet, QStringLiteral("A2"));
    CHECK(formula.contains(QStringLiteral("t=\"s\"")));
    CHECK(sharedString(strings, formula) == QStringLiteral("=1+1"));
    CHECK(styleOf(styles, formula).contains(QStringLiteral("quotePrefix=\"1\"")));
    const QString at = cellXml(sheet, QStringLiteral("A4"));
    CHECK(sharedString(strings, at) == QStringLiteral("@total"));
    CHECK(styleOf(styles, at).contains(QStringLiteral("quotePrefix=\"1\"")));
    const QString code = cellXml(sheet, QStringLiteral("A3"));
    CHECK(sharedString(strings, code) == QStringLiteral("P-100"));
    CHECK_FALSE(styleOf(styles, code).contains(QStringLiteral("quotePrefix")));
    // NUMBERS AS NUMBERS, shown as written: two places kept, the thousands kept, the sign a number's.
    const QString price = cellXml(sheet, QStringLiteral("B2"));
    CHECK(price.contains(QStringLiteral("<v>64.50</v>")));
    CHECK_FALSE(price.contains(QStringLiteral("t=\"")));
    CHECK(styleOf(styles, price).contains(QStringLiteral("numFmtId=\"2\"")));
    const QString grouped = cellXml(sheet, QStringLiteral("C2"));
    CHECK(grouped.contains(QStringLiteral("<v>1402.5</v>")));
    const QRegularExpressionMatch custom = QRegularExpression(QStringLiteral("numFmtId=\"(\\d+)\"")).match(styleOf(styles, grouped));
    REQUIRE(custom.hasMatch());
    CHECK(styles.contains(QStringLiteral("<numFmt numFmtId=\"%1\" formatCode=\"#,##0.0\"/>").arg(custom.captured(1))));
    const QString minus = cellXml(sheet, QStringLiteral("B3"));
    CHECK(minus.contains(QStringLiteral("<v>-12</v>")));
    CHECK_FALSE(styleOf(styles, minus).contains(QStringLiteral("quotePrefix")));
    CHECK(styleOf(styles, minus).contains(QStringLiteral("numFmtId=\"0\"")));
    CHECK(cellXml(sheet, QStringLiteral("B4")).contains(QStringLiteral("<v>1200</v>")));
    CHECK(styleOf(styles, cellXml(sheet, QStringLiteral("B4"))).contains(QStringLiteral("numFmtId=\"3\"")));
    CHECK(sharedString(strings, cellXml(sheet, QStringLiteral("C3"))) == QStringLiteral("007"));   // an identifier
    // THE SPAN MERGED, its text at the left; ruled, so the place it covers carries the rule too.
    CHECK(sheet.contains(QStringLiteral("<mergeCells count=\"1\"><mergeCell ref=\"B1:C1\"/></mergeCells>")));
    CHECK(sharedString(strings, cellXml(sheet, QStringLiteral("B1"))) == QStringLiteral("Price"));
    const QString covered = cellXml(sheet, QStringLiteral("C1"));
    REQUIRE_FALSE(covered.isEmpty());
    CHECK(covered.endsWith(QStringLiteral("/>")));
    CHECK(styleOf(styles, covered).contains(QStringLiteral("borderId=\"1\"")));
    // Bold where the page was bold.
    CHECK(styleOf(styles, cellXml(sheet, QStringLiteral("A1"))).contains(QStringLiteral("fontId=\"1\"")));
    // The unruled table carries no rule.
    const QString second = partText(package, QStringLiteral("xl/worksheets/sheet2.xml"));
    CHECK(styleOf(styles, cellXml(second, QStringLiteral("B2"))).contains(QStringLiteral("borderId=\"0\"")));
    CHECK(cellXml(second, QStringLiteral("C1")).isEmpty());
}

TEST_CASE("xlsxwriter writes a sheet per page and falls back to one when no table is found", "[core][export][xlsx][A-92]")
{
    FlowDocument flow;
    flow.layout = {layoutPage(0, 595, 842), layoutPage(1, 595, 842), layoutPage(2, 595, 842)};
    FlowBlock list = paragraph(0, QStringLiteral("first item"), FlowKind::ListItem);
    list.marker = QStringLiteral("1.");
    FlowBlock pageBreak;
    pageBreak.kind = FlowKind::PageBreak;
    flow.blocks = {paragraph(0, QStringLiteral("A heading"), FlowKind::Heading), list, invoiceTable(0, false), paragraph(0, QStringLiteral("After")),
                   pageBreak, paragraph(1, QStringLiteral("Page two"))};
    XlsxWriter::Written said;
    const OpcPackage package = XlsxWriter::package(flow, XlsxWriter::Sheets::PerPage, {QStringLiteral("Table %1"), QStringLiteral("Page %1")}, &said);
    CHECK(said.sheets == 3);   // the third page, with nothing on it, still its sheet
    const QString strings = partText(package, QStringLiteral("xl/sharedStrings.xml"));
    const QString styles = partText(package, QStringLiteral("xl/styles.xml"));
    const QString one = partText(package, QStringLiteral("xl/worksheets/sheet1.xml"));
    CHECK(partText(package, QStringLiteral("xl/workbook.xml")).contains(QStringLiteral("<sheet name=\"Page 3\" sheetId=\"3\"")));
    CHECK(sharedString(strings, cellXml(one, QStringLiteral("A1"))) == QStringLiteral("A heading"));
    CHECK(styleOf(styles, cellXml(one, QStringLiteral("A1"))).contains(QStringLiteral("fontId=\"1\"")));
    CHECK(sharedString(strings, cellXml(one, QStringLiteral("A2"))) == QStringLiteral("1. first item"));
    // The table from row 3, an empty row after it, then the paragraph.
    CHECK(sharedString(strings, cellXml(one, QStringLiteral("A3"))) == QStringLiteral("Item"));
    CHECK(cellXml(one, QStringLiteral("B4")).contains(QStringLiteral("<v>64.50</v>")));
    CHECK(one.contains(QStringLiteral("<mergeCell ref=\"B3:C3\"/>")));
    CHECK(sharedString(strings, cellXml(one, QStringLiteral("A8"))) == QStringLiteral("After"));
    CHECK(sharedString(strings, cellXml(partText(package, QStringLiteral("xl/worksheets/sheet2.xml")), QStringLiteral("A1")))
          == QStringLiteral("Page two"));
    // A paragraph that reads as a number stays text: only a table's cell is a number.
    FlowDocument numeric;
    numeric.layout = {layoutPage(0, 595, 842)};
    numeric.blocks = {paragraph(0, QStringLiteral("2026"))};
    const OpcPackage plain = XlsxWriter::package(numeric, XlsxWriter::Sheets::PerPage, {});
    CHECK(cellXml(partText(plain, QStringLiteral("xl/worksheets/sheet1.xml")), QStringLiteral("A1")).contains(QStringLiteral("t=\"s\"")));

    // PER TABLE ASKED, NONE FOUND: a sheet per page, and said.
    flow.blocks = {paragraph(0, QStringLiteral("No table")), pageBreak, paragraph(1, QStringLiteral("Still none"))};
    XlsxWriter::Written fallback;
    const OpcPackage pages = XlsxWriter::package(flow, XlsxWriter::Sheets::PerTable, {QStringLiteral("Table %1"), QStringLiteral("Page %1")}, &fallback);
    CHECK_FALSE(fallback.tablesFound);
    CHECK(fallback.sheets == 3);
    CHECK(partText(pages, QStringLiteral("xl/workbook.xml")).contains(QStringLiteral("<sheet name=\"Page 1\"")));
}

TEST_CASE("xlsxwriter names sheets as Excel takes them and writes every part well formed", "[core][export][xlsx][A-91]")
{
    CHECK(XlsxWriter::columnName(0) == QStringLiteral("A"));
    CHECK(XlsxWriter::columnName(25) == QStringLiteral("Z"));
    CHECK(XlsxWriter::columnName(26) == QStringLiteral("AA"));
    CHECK(XlsxWriter::columnName(701) == QStringLiteral("ZZ"));
    CHECK(XlsxWriter::columnName(702) == QStringLiteral("AAA"));
    CHECK(XlsxWriter::sheetName(QStringLiteral("a/b:c*?[x]\\y")) == QStringLiteral("a_b_c___x__y"));
    CHECK(XlsxWriter::sheetName(QStringLiteral("'quoted'")) == QStringLiteral("quoted"));
    CHECK(XlsxWriter::sheetName(QString(40, QLatin1Char('n'))).size() == 31);
    CHECK(XlsxWriter::sheetName(QString()) == QStringLiteral("1"));

    FlowDocument flow;
    flow.title = QStringLiteral("A <book> & \"more\"");
    flow.layout = {layoutPage(0, 595, 842)};
    flow.blocks = {invoiceTable(0, true), invoiceTable(0, true)};
    // A pattern without its number: the number alone; two names alike are told apart, without regard to case.
    const XlsxWriter::Names same{QStringLiteral("Same"), QString()};
    const OpcPackage package = XlsxWriter::package(flow, XlsxWriter::Sheets::PerTable, same);
    const QString workbook = partText(package, QStringLiteral("xl/workbook.xml"));
    CHECK(workbook.contains(QStringLiteral("<sheet name=\"1\"")));
    CHECK(workbook.contains(QStringLiteral("<sheet name=\"2\"")));
    const OpcPackage twice = XlsxWriter::package(flow, XlsxWriter::Sheets::PerTable, {QStringLiteral("x"), QString()});
    CHECK(partText(twice, QStringLiteral("xl/workbook.xml")).contains(QStringLiteral("<sheet name=\"1\"")));

    const char* const names[] = {"[Content_Types].xml", "_rels/.rels", "docProps/core.xml", "docProps/app.xml", "xl/workbook.xml",
                                 "xl/_rels/workbook.xml.rels", "xl/styles.xml", "xl/sharedStrings.xml", "xl/worksheets/sheet1.xml",
                                 "xl/worksheets/sheet2.xml"};
    for (const char* name : names) {
        INFO(name);
        const std::string* part = package.part(QString::fromLatin1(name));
        REQUIRE(part != nullptr);
        CHECK(xmlError(*part).isEmpty());
    }
    CHECK(package.parts() == 10);
    const QString types = partText(package, QStringLiteral("[Content_Types].xml"));
    for (const char* part : {"/xl/workbook.xml", "/xl/styles.xml", "/xl/sharedStrings.xml", "/xl/worksheets/sheet1.xml",
                             "/xl/worksheets/sheet2.xml", "/docProps/core.xml", "/docProps/app.xml"})
        CHECK(types.contains(QStringLiteral("PartName=\"%1\"").arg(QString::fromLatin1(part))));
    CHECK_FALSE(types.contains(QStringLiteral("macroEnabled")));
    CHECK_FALSE(partText(package, QStringLiteral("xl/_rels/workbook.xml.rels")).contains(QStringLiteral("External")));
    CHECK(partText(package, QStringLiteral("docProps/core.xml")).contains(QStringLiteral("<dc:title>A &lt;book&gt; &amp; &quot;more&quot;</dc:title>")));
    CHECK_FALSE(partText(package, QStringLiteral("docProps/core.xml")).contains(QStringLiteral("dcterms")));
    // The shared strings' count is every use, the unique count each string once.
    const QString strings = partText(package, QStringLiteral("xl/sharedStrings.xml"));
    CHECK(attribute(strings, QStringLiteral("uniqueCount")) == strings.count(QStringLiteral("<si>")));
    CHECK(attribute(strings, QStringLiteral("count")) == 2 * attribute(strings, QStringLiteral("uniqueCount")));

    const auto first = XlsxWriter::write(flow, XlsxWriter::Sheets::PerTable, same);
    const auto second = XlsxWriter::write(flow, XlsxWriter::Sheets::PerTable, same);
    REQUIRE(first);
    REQUIRE(second);
    CHECK(first.value().bytes == second.value().bytes);
    CHECK(first.value().bytes.substr(0, 2) == "PK");
    // An empty flow is still a workbook: one sheet.
    XlsxWriter::Written empty;
    const OpcPackage nothing = XlsxWriter::package(FlowDocument{}, XlsxWriter::Sheets::PerTable, {}, &empty);
    CHECK(empty.sheets == 1);
    CHECK(xmlError(*nothing.part(QStringLiteral("xl/worksheets/sheet1.xml"))).isEmpty());
}

TEST_CASE("pptxwriter lays a slide per page with the picture behind and each line a box on its baseline", "[core][export][pptx][A-93]")
{
    FlowDocument flow;
    flow.title = QStringLiteral("slides");
    FlowLayoutPage page = layoutPage(0, 720, 405);
    FlowLine title = lineAt(QStringLiteral("A <title> & more"), 50, 300, 350, 30);
    title.face = QStringLiteral("Arial");
    title.bold = true;
    FlowLine body = lineAt(QStringLiteral("body\ttext"), 60, 200, 100, 12);
    body.italic = true;
    page.lines = {title, body, lineAt(QStringLiteral("   "), 0, 10, 10, 10)};
    FlowPicture picture;
    picture.page = 0;
    picture.box = page.box;
    picture.width = 1500;
    picture.height = 844;
    picture.bytes = std::string("\xFF\xD8\xFF\xE0", 4) + std::string(40, 'J') + std::string("\xFF\xD9", 2);
    picture.mime = QStringLiteral("image/jpeg");
    page.backdrop = picture;
    flow.layout = {page, layoutPage(1, 720, 405)};

    PptxWriter::Written said;
    const OpcPackage package = PptxWriter::package(flow, &said);
    CHECK(said.slides == 2);
    CHECK(said.boxes == 2);   // the blank line is no box
    CHECK(said.backdrops == 1);
    const QString presentation = partText(package, QStringLiteral("ppt/presentation.xml"));
    CHECK(presentation.contains(QStringLiteral("<p:sldSz cx=\"9144000\" cy=\"5143500\"/>")));   // 720 x 405 points
    CHECK(presentation.contains(QStringLiteral("<p:sldId id=\"256\" r:id=\"rId6\"/><p:sldId id=\"257\" r:id=\"rId7\"/>")));
    REQUIRE(package.part(QStringLiteral("ppt/media/image1.jpeg")) != nullptr);
    CHECK(*package.part(QStringLiteral("ppt/media/image1.jpeg")) == picture.bytes);
    CHECK(package.part(QStringLiteral("ppt/media/image2.jpeg")) == nullptr);

    const QString slide = partText(package, QStringLiteral("ppt/slides/slide1.xml"));
    // THE PICTURE FIRST -- behind -- over the whole slide.
    const int pic = static_cast<int>(slide.indexOf(QStringLiteral("<p:pic>")));
    REQUIRE(pic >= 0);
    CHECK(pic < slide.indexOf(QStringLiteral("<p:sp>")));
    CHECK(slide.contains(QStringLiteral("<a:blip r:embed=\"rId2\"/>")));
    CHECK(slide.contains(QStringLiteral("<a:off x=\"0\" y=\"0\"/><a:ext cx=\"9144000\" cy=\"5143500\"/>")));
    CHECK(partText(package, QStringLiteral("ppt/slides/_rels/slide1.xml.rels")).contains(QStringLiteral("Target=\"../media/image1.jpeg\"")));
    // EACH LINE A BOX: left at the line's, top kBaselineDrop of its size above the baseline, the size and style its own.
    const QStringList boxes = slide.split(QStringLiteral("<p:sp>")).mid(1);
    REQUIRE(boxes.size() == 2);
    const double top = (405.0 - 350.0) - PptxWriter::kBaselineDrop * 30.0;
    CHECK(boxes[0].contains(QStringLiteral("<a:off x=\"%1\" y=\"%2\"/>").arg(emu(50)).arg(emu(top))));
    CHECK(boxes[0].contains(QStringLiteral("<a:ext cx=\"%1\" cy=\"%2\"/>").arg(emu(250)).arg(emu(30))));
    CHECK(boxes[0].contains(QStringLiteral("sz=\"3000\" b=\"1\"")));
    CHECK(boxes[0].contains(QStringLiteral("<a:spcPts val=\"3000\"/>")));
    CHECK(boxes[0].contains(QStringLiteral("<a:latin typeface=\"Arial\"/>")));
    CHECK(boxes[0].contains(QStringLiteral("<a:t>A &lt;title&gt; &amp; more</a:t>")));
    CHECK(boxes[0].contains(QStringLiteral("lIns=\"0\" tIns=\"0\" rIns=\"0\" bIns=\"0\"")));
    CHECK_FALSE(boxes[0].contains(QStringLiteral("rot=")));
    CHECK(boxes[1].contains(QStringLiteral("i=\"1\"")));
    CHECK(boxes[1].contains(QStringLiteral("<a:t>body text</a:t>")));   // a control character a space
    // The second page, with no picture and no line, still its slide.
    const QString empty = partText(package, QStringLiteral("ppt/slides/slide2.xml"));
    CHECK_FALSE(empty.contains(QStringLiteral("<p:pic>")));
    CHECK_FALSE(empty.contains(QStringLiteral("<p:sp>")));
    CHECK_FALSE(partText(package, QStringLiteral("ppt/slides/_rels/slide2.xml.rels")).contains(QStringLiteral("image")));
}

// A LINE IN PIECES (`FlowLine::pieces`, cut by the flow where the page leaves a wide gap): a box for each, at the piece's
// own left edge -- a bullet and its item, a table row's cells. A RIGHT-TO-LEFT piece narrower than its type is set from
// its RIGHT edge, the edge its text is aligned to, so a box never narrower than its size still ends where the text does.
TEST_CASE("pptxwriter sets a box for each piece and a right-to-left piece from its right edge", "[core][export][pptx][A-93]")
{
    FlowDocument flow;
    FlowLayoutPage page = layoutPage(0, 720, 405);
    FlowLine bullet = lineAt(QStringLiteral("- Facade tiles"), 40, 160, 300, 18);
    bullet.pieces = {FlowPiece{QStringLiteral("-"), 40, 46}, FlowPiece{QStringLiteral("Facade tiles"), 58, 160}};
    const QString shin = QString(QChar(0x05E9));
    FlowLine hebrew = lineAt(shin, 500, 511, 200, 20);   // one letter, 11 points wide, set in 20
    page.lines = {bullet, hebrew};
    flow.layout = {page};
    PptxWriter::Written said;
    const OpcPackage package = PptxWriter::package(flow, &said);
    CHECK(said.boxes == 3);
    const QStringList boxes = partText(package, QStringLiteral("ppt/slides/slide1.xml")).split(QStringLiteral("<p:sp>")).mid(1);
    REQUIRE(boxes.size() == 3);
    const double top = (405.0 - 300.0) - PptxWriter::kBaselineDrop * 18.0;
    CHECK(boxes[0].contains(QStringLiteral("<a:off x=\"%1\" y=\"%2\"/>").arg(emu(40)).arg(emu(top))));
    CHECK(boxes[0].contains(QStringLiteral("<a:t>-</a:t>")));
    CHECK(boxes[1].contains(QStringLiteral("<a:off x=\"%1\" y=\"%2\"/>").arg(emu(58)).arg(emu(top))));
    CHECK(boxes[1].contains(QStringLiteral("<a:ext cx=\"%1\"").arg(emu(102))));
    CHECK(boxes[1].contains(QStringLiteral("<a:t>Facade tiles</a:t>")));
    // The letter: its box the size wide, 20 points, ending at 511 -- so it starts at 491, not at the letter's 500.
    CHECK(boxes[2].contains(QStringLiteral("<a:off x=\"%1\"").arg(emu(491))));
    CHECK(boxes[2].contains(QStringLiteral("<a:ext cx=\"%1\"").arg(emu(20))));
    CHECK(boxes[2].contains(QStringLiteral("algn=\"r\" rtl=\"1\"")));
}

TEST_CASE("pptxwriter turns a turned page's boxes with it and fits a page of another size", "[core][export][pptx][A-93]")
{
    FlowDocument flow;
    // The slide is the first page's size; the second page is the same paper turned a quarter, shown 400 x 600.
    FlowLayoutPage turned = layoutPage(1, 600, 400, 1);
    turned.lines = {lineAt(QStringLiteral("turned"), 100, 200, 300, 10)};
    flow.layout = {layoutPage(0, 600, 400), turned};
    CHECK(PptxWriter::shownSize(turned).width == 400);
    CHECK(PptxWriter::shownSize(turned).height == 600);
    const OpcPackage package = PptxWriter::package(flow);
    CHECK(partText(package, QStringLiteral("ppt/presentation.xml")).contains(QStringLiteral("<p:sldSz cx=\"%1\" cy=\"%2\"/>").arg(emu(600)).arg(emu(400))));
    const QString slide = partText(package, QStringLiteral("ppt/slides/slide2.xml"));
    // Fitted: two thirds, centred across. The box before the turn: u 100 ... 200, t from (400 - 300) - drop. Its centre
    // turned a quarter clockwise lands at (400 - t, u) on the page as shown.
    const double scale = 400.0 / 600.0;
    const double x = (600.0 - 400.0 * scale) / 2.0;
    const double t = (400.0 - 300.0) - PptxWriter::kBaselineDrop * 10.0 + 5.0;   // the box's centre, down
    const double cx = x + (400.0 - t) * scale;
    const double cy = 150.0 * scale;
    CHECK(slide.contains(QStringLiteral("<a:xfrm rot=\"5400000\"><a:off x=\"%1\" y=\"%2\"/><a:ext cx=\"%3\" cy=\"%4\"/>")
                             .arg(emu(cx - 50.0 * scale))
                             .arg(emu(cy - 5.0 * scale))
                             .arg(emu(100.0 * scale))
                             .arg(emu(10.0 * scale))));
    CHECK(slide.contains(QStringLiteral("sz=\"667\"")));   // its type scaled with it

    // Half a turn and three quarters: the centre where the page as shown puts it.
    for (const int quarters : {2, 3}) {
        FlowDocument again;
        FlowLayoutPage one = layoutPage(0, 600, 400, quarters);
        one.lines = {lineAt(QStringLiteral("t"), 100, 200, 300, 10)};
        again.layout = {one};
        const QString xml = partText(PptxWriter::package(again), QStringLiteral("ppt/slides/slide1.xml"));
        const double u = 150.0;
        const double down = (400.0 - 300.0) - PptxWriter::kBaselineDrop * 10.0 + 5.0;
        const double sx = quarters == 2 ? 600.0 - u : down;
        const double sy = quarters == 2 ? 400.0 - down : 600.0 - u;
        INFO(quarters);
        CHECK(xml.contains(QStringLiteral("<a:xfrm rot=\"%1\"><a:off x=\"%2\" y=\"%3\"/>")
                               .arg(quarters * 5400000LL)
                               .arg(emu(sx - 50.0))
                               .arg(emu(sy - 5.0))));
    }
}

TEST_CASE("pptxwriter writes every part well formed and typed and an empty flow a presentation", "[core][export][pptx][A-91]")
{
    FlowDocument flow;
    FlowLayoutPage page = layoutPage(0, 720, 405);
    page.lines = {lineAt(QString::fromUtf8("\xd7\xa9\xd7\x9c\xd7\x95\xd7\x9d"), 100, 200, 300, 12)};
    FlowLine vertical = lineAt(QStringLiteral("down"), 600, 612, 606, 12);
    vertical.vertical = true;
    vertical.bottom = 100;
    vertical.top = 300;
    page.lines.push_back(vertical);
    flow.layout = {page};
    const OpcPackage package = PptxWriter::package(flow);
    const char* const names[] = {"[Content_Types].xml", "_rels/.rels", "docProps/core.xml", "docProps/app.xml", "ppt/presentation.xml",
                                 "ppt/_rels/presentation.xml.rels", "ppt/presProps.xml", "ppt/viewProps.xml", "ppt/tableStyles.xml",
                                 "ppt/slideMasters/slideMaster1.xml", "ppt/slideMasters/_rels/slideMaster1.xml.rels",
                                 "ppt/slideLayouts/slideLayout1.xml", "ppt/slideLayouts/_rels/slideLayout1.xml.rels", "ppt/theme/theme1.xml",
                                 "ppt/slides/slide1.xml", "ppt/slides/_rels/slide1.xml.rels"};
    for (const char* name : names) {
        INFO(name);
        const std::string* part = package.part(QString::fromLatin1(name));
        REQUIRE(part != nullptr);
        CHECK(xmlError(*part).isEmpty());
    }
    CHECK(package.parts() == 16);
    const QString types = partText(package, QStringLiteral("[Content_Types].xml"));
    for (const char* part : {"/ppt/presentation.xml", "/ppt/presProps.xml", "/ppt/viewProps.xml", "/ppt/tableStyles.xml",
                             "/ppt/slideMasters/slideMaster1.xml", "/ppt/slideLayouts/slideLayout1.xml", "/ppt/theme/theme1.xml",
                             "/ppt/slides/slide1.xml", "/docProps/core.xml", "/docProps/app.xml"})
        CHECK(types.contains(QStringLiteral("PartName=\"%1\"").arg(QString::fromLatin1(part))));
    CHECK_FALSE(types.contains(QStringLiteral("image/jpeg")));   // no picture, so no type for one
    CHECK_FALSE(types.contains(QStringLiteral("macroEnabled")));
    for (std::size_t i = 0; i < std::size(names); ++i)
        if (QString::fromLatin1(names[i]).endsWith(QStringLiteral(".rels")))
            CHECK_FALSE(partText(package, QString::fromLatin1(names[i])).contains(QStringLiteral("External")));
    const QString slide = partText(package, QStringLiteral("ppt/slides/slide1.xml"));
    CHECK(slide.contains(QStringLiteral("algn=\"r\" rtl=\"1\"")));   // right to left, at its right
    CHECK(slide.contains(QStringLiteral("vert=\"eaVert\"")));        // top to bottom

    const auto first = PptxWriter::write(flow);
    const auto second = PptxWriter::write(flow);
    REQUIRE(first);
    REQUIRE(second);
    CHECK(first.value().bytes == second.value().bytes);

    PptxWriter::Written none;
    const OpcPackage nothing = PptxWriter::package(FlowDocument{}, &none);
    CHECK(none.slides == 0);
    CHECK_FALSE(partText(nothing, QStringLiteral("ppt/presentation.xml")).contains(QStringLiteral("sldIdLst")));
    CHECK(xmlError(*nothing.part(QStringLiteral("ppt/presentation.xml"))).isEmpty());
    // A slide PowerPoint takes: a page past 56 inches shrunk, one under an inch raised.
    FlowDocument huge;
    huge.layout = {layoutPage(0, 10000, 5000)};
    CHECK(PptxWriter::slideSize(huge).width == PptxWriter::kMaxSide);
    CHECK(PptxWriter::slideSize(huge).height == 2016);
    FlowDocument tiny;
    tiny.layout = {layoutPage(0, 30, 300)};
    CHECK(PptxWriter::slideSize(tiny).width == PptxWriter::kMinSide);
}

TEST_CASE("flowexport renders the xlsx and pptx formats", "[core][export][xlsx][pptx][A-92][A-93]")
{
    FlowDocument flow;
    flow.layout = {layoutPage(0, 595, 842)};
    flow.blocks = {invoiceTable(0, true)};
    FlowExportRequest request;
    request.format = FlowFormat::Xlsx;
    const auto book = FlowExport::render(flow, request);
    REQUIRE(book);
    CHECK(book.value().main.substr(0, 2) == "PK");
    CHECK(book.value().beside.empty());
    request.format = FlowFormat::Pptx;
    const auto deck = FlowExport::render(flow, request);
    REQUIRE(deck);
    CHECK(deck.value().main.substr(0, 2) == "PK");
    CHECK(deck.value().main != book.value().main);
}

TEST_CASE("convertFrom/excelSheetPerPage defaults to a sheet per table and is kept", "[settings][xlsx][A-92]")
{
    QTemporaryDir directory;
    const QString ini = QDir(directory.path()).filePath(QStringLiteral("settings.ini"));
    {
        Settings settings(ini);
        CHECK_FALSE(settings.get(keys::convertFrom::excelSheetPerPage));
        settings.set(keys::convertFrom::excelSheetPerPage, true);
        REQUIRE(settings.sync());
    }
    CHECK(Settings(ini).get(keys::convertFrom::excelSheetPerPage));
    const SettingsKeyInfo* info = SettingsSchema::findKey(QStringLiteral("convertFrom/excelSheetPerPage"));
    REQUIRE(info != nullptr);
    CHECK(info->group == SettingsGroup::ConvertFromPdf);
}
