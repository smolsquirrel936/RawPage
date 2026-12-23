// Stage 8 T14 -- `core/export/FlowDocument` and its three writers, decision D8-26 (`Stage8-SaveExport-Plan.md` §3.7).
// The headless half of guide cases A-83 ... A-86 (`Stage8-SaveExport-Testing-Guide.md` §5.16), over synthetic pages:
// what a page becomes in the flow, and what each writer may never write.
//
// WHAT IT DOES NOT COVER (convention 19): a REAL page's reading -- the engine's text, its rules, its pictures -- is
// `tests/render/tst_flowexport`'s, and the grade against the corpus labels is `tools/export-fidelity/score.py`'s over
// that suite's files (`render.flowexport.score`). Here every page is made by hand, so a rule is proved where it fires
// and where it must not, never that a real document meets it.

#include <catch2/catch_test_macros.hpp>

#include "core/export/FlowDocument.h"
#include "core/export/FlowExport.h"
#include "core/export/HtmlWriter.h"
#include "core/export/RtfWriter.h"
#include "core/export/TextWriter.h"
#include "core/text/PageTextModel.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QStringList>

#include <cmath>
#include <memory>
#include <string>
#include <vector>

using namespace rawpage::core;
using rawpage::core::text::FontIdentity;
using rawpage::core::text::PageTextModel;
using rawpage::core::text::TextChar;

namespace {

constexpr double kAdvance = 0.55;
const PdfRect kA4{PdfPoint{0, 0}, PdfSize{595, 842}};

double run(PageTextModel& model, const std::u32string& text, double x, double baseline, double size = 10.0, int font = -1,
           std::uint8_t flags = 0)
{
    for (const char32_t cp : text) {
        TextChar c;
        c.codepoint = cp;
        c.fontSize = size;
        c.font = font;
        c.flags = flags;
        c.origin = PdfPoint{x, baseline};
        c.box = PdfRect{PdfPoint{x, baseline - 0.21 * size}, PdfSize{kAdvance * size, 1.11 * size}};
        model.append(c);
        x += kAdvance * size;
    }
    return x;
}

int font(PageTextModel& model, const char* name)
{
    FontIdentity identity;
    identity.name = QString::fromLatin1(name);
    return model.addFont(identity);
}

FlowPage page(PageTextModel model, int index = 0)
{
    FlowPage out;
    out.page = index;
    out.box = kA4;
    out.model = std::make_shared<const PageTextModel>(std::move(model));
    return out;
}

// Three body paragraphs of ten-point text: enough characters that the body is ten points.
void body(PageTextModel& model, double top, int lines = 3)
{
    for (int i = 0; i < lines; ++i)
        run(model, U"ordinary body text set in a paragraph of words for the page", 50, top - 12.0 * i);
}

std::vector<const FlowBlock*> blocksOf(const FlowDocument& flow, FlowKind kind)
{
    std::vector<const FlowBlock*> out;
    for (const FlowBlock& block : flow.blocks)
        if (block.kind == kind) out.push_back(&block);
    return out;
}

// Every element opened is closed, in order: the void elements aside.
bool balancedHtml(const QString& html)
{
    static const QRegularExpression tag(QStringLiteral("<(/?)([a-zA-Z][a-zA-Z0-9]*)[^>]*>"));
    static const QStringList voids{QStringLiteral("meta"), QStringLiteral("img"), QStringLiteral("br"), QStringLiteral("hr")};
    QStringList stack;
    auto it = tag.globalMatch(html);
    while (it.hasNext()) {
        const QRegularExpressionMatch m = it.next();
        const QString name = m.captured(2).toLower();
        if (voids.contains(name)) continue;
        if (m.captured(1).isEmpty()) {
            stack.push_back(name);
        } else {
            if (stack.isEmpty() || stack.back() != name) return false;
            stack.pop_back();
        }
    }
    return stack.isEmpty();
}

bool balancedRtf(const std::string& rtf)
{
    int depth = 0;
    for (std::size_t i = 0; i < rtf.size(); ++i) {
        if (rtf[i] == '\\') {
            ++i;
            continue;
        }
        if (rtf[i] == '{') ++depth;
        if (rtf[i] == '}' && --depth < 0) return false;
    }
    return depth == 0;
}

} // namespace

TEST_CASE("flowdocument reads headings paragraphs and lists and leaves the furniture out counted", "[core][export][flowdocument][A-83]")
{
    PageTextModel model(0);
    const int bold = font(model, "Helvetica-Bold");
    run(model, U"Running head of the report", 50, 815, 7.0);   // furniture: small, in the top margin
    run(model, U"A Large Title", 50, 760, 20.0, bold);
    body(model, 730);
    run(model, U"A Smaller Heading", 50, 680, 14.0, bold);
    body(model, 655);
    run(model, U"- the first item", 50, 610);
    run(model, U"- the second item", 50, 596);
    run(model, U"1. counted item", 50, 570);
    run(model, U"7", 290, 30, 7.0);                             // furniture: the page number
    std::vector<FlowPage> pages;
    pages.push_back(page(std::move(model)));
    const FlowDocument flow = FlowBuilder::build(pages, QStringLiteral("t"));

    CHECK(flow.bodySize == 10.0);
    CHECK(flow.furnitureLeftOut == 2);
    const auto headings = blocksOf(flow, FlowKind::Heading);
    REQUIRE(headings.size() == 2);
    CHECK(headings[0]->text() == QStringLiteral("A Large Title"));
    CHECK(headings[0]->level == 1);
    CHECK(headings[1]->text() == QStringLiteral("A Smaller Heading"));
    CHECK(headings[1]->level == 2);
    REQUIRE_FALSE(headings[0]->runs.empty());
    CHECK(headings[0]->runs.front().bold);
    CHECK(headings[0]->runs.front().face == QStringLiteral("Helvetica-Bold"));
    const auto items = blocksOf(flow, FlowKind::ListItem);
    REQUIRE(items.size() == 3);
    CHECK(items[0]->text() == QStringLiteral("the first item"));
    CHECK(items[0]->marker == QStringLiteral("-"));
    CHECK_FALSE(items[0]->ordered);
    CHECK(items[2]->text() == QStringLiteral("counted item"));
    CHECK(items[2]->ordered);
    // THE CONTROL: the furniture's text is in no block.
    for (const FlowBlock& block : flow.blocks) CHECK_FALSE(block.text().contains(QStringLiteral("Running head")));
    // And it IS in the layout mode's page, which keeps the page as it stands.
    CHECK(QString::fromStdString(TextWriter::write(flow, TextWriter::Mode::Layout)).contains(QStringLiteral("Running head")));
}

// Characters stacked top to bottom down one centre line: a vertical column, as `cjk-vertical.pdf` sets them.
static void column(PageTextModel& model, const std::u32string& text, double x, double top, double size)
{
    double baseline = top;
    for (const char32_t cp : text) {
        TextChar c;
        c.codepoint = cp;
        c.fontSize = size;
        c.origin = PdfPoint{x, baseline};
        c.box = PdfRect{PdfPoint{x, baseline - 0.12 * size}, PdfSize{size, size}};
        model.append(c);
        baseline -= size;
    }
}

TEST_CASE("flowdocument reads large writing set top to bottom as the body and never as a heading", "[core][export][flowdocument][A-83]")
{
    const auto build = [](bool vertical) {
        PageTextModel model(0);
        run(model, U"a caption of the page set across in its ordinary size of text", 54, 780, 11.0);
        if (vertical) {
            column(model, U"\u4e00\u4e8c\u4e09\u5341\u53e3\u65e5\u7530\u4e2d\u76ee", 406, 720, 28.0);
            column(model, U"\u4e2d\u65e5\u7530\u53e3\u5341\u4e09\u4e8c\u4e00\u76ee", 346, 720, 28.0);
        } else {
            run(model, U"\u4e00\u4e8c\u4e09\u5341\u53e3\u65e5\u7530\u4e2d\u76ee", 54, 720, 28.0);
        }
        run(model, U"\u65e5\u4e2d\u7530\u53e3", 54, 200, 24.0);
        std::vector<FlowPage> pages;
        pages.push_back(page(std::move(model)));
        return FlowBuilder::build(pages, {});
    };
    const FlowDocument down = build(true);
    for (const FlowBlock* heading : blocksOf(down, FlowKind::Heading))
        CHECK_FALSE(heading->text().contains(QChar(0x4e00)));
    // THE CONTROL: the same characters set across, at the same size over smaller text, are a heading.
    const FlowDocument across = build(false);
    bool found = false;
    for (const FlowBlock* heading : blocksOf(across, FlowKind::Heading)) found = found || heading->text().contains(QChar(0x4e00));
    CHECK(found);
}

TEST_CASE("flowdocument pairs a column of bullets with the text beside it", "[core][export][flowdocument][A-83]")
{
    PageTextModel model(0);
    body(model, 760);
    // Bullets 20 points left of their text: a column of their own to the layout.
    for (int i = 0; i < 3; ++i) {
        run(model, U"\u2022", 50, 700.0 - 14.0 * i);
        run(model, i == 1 ? std::u32string(U"the middle item") : std::u32string(U"an item of the list"), 70, 700.0 - 14.0 * i);
    }
    std::vector<FlowPage> pages;
    pages.push_back(page(std::move(model)));
    const FlowDocument flow = FlowBuilder::build(pages, {});
    const auto items = blocksOf(flow, FlowKind::ListItem);
    REQUIRE(items.size() == 3);
    CHECK(items[1]->text() == QStringLiteral("the middle item"));
    CHECK(items[1]->marker == QString(QChar(0x2022)));
    // THE CONTROL: no bullet stands alone as a paragraph.
    for (const FlowBlock* block : blocksOf(flow, FlowKind::Paragraph)) CHECK(block->text() != QString(QChar(0x2022)));
}

TEST_CASE("flowdocument reads a ruled table with its spans from the rules", "[core][export][flowdocument][A-83]")
{
    PageTextModel model(0);
    body(model, 780);
    // A grid of three columns and three rows, [50 350] x [600 660]; the top row's two right cells one, spanning.
    const double xs[] = {50, 150, 250, 350};
    const double ys[] = {660, 640, 620, 600};
    for (const double y : ys) model.addRule(PdfRect{PdfPoint{50, y}, PdfSize{300, 0.5}});
    model.addRule(PdfRect{PdfPoint{50, 600}, PdfSize{0.5, 60}});
    model.addRule(PdfRect{PdfPoint{150, 600}, PdfSize{0.5, 60}});
    model.addRule(PdfRect{PdfPoint{250, 600}, PdfSize{0.5, 40}});   // stops under the top row: the span
    model.addRule(PdfRect{PdfPoint{350, 600}, PdfSize{0.5, 60}});
    run(model, U"Name", xs[0] + 5, 646);
    run(model, U"Both", xs[1] + 5, 646);
    run(model, U"alpha", xs[0] + 5, 626);
    run(model, U"12", xs[1] + 5, 626);
    run(model, U"34", xs[2] + 5, 626);
    run(model, U"beta", xs[0] + 5, 606);
    run(model, U"56", xs[1] + 5, 606);
    std::vector<FlowPage> pages;
    pages.push_back(page(std::move(model)));
    const FlowDocument flow = FlowBuilder::build(pages, {});
    const auto tables = blocksOf(flow, FlowKind::Table);
    REQUIRE(tables.size() == 1);
    const FlowBlock& table = *tables.front();
    CHECK(table.ruled);
    CHECK(table.rows == 3);
    CHECK(table.columns == 3);
    const auto cell = [&](int row, int column) -> const FlowCell* {
        for (const FlowCell& c : table.cells)
            if (c.row == row && c.column == column) return &c;
        return nullptr;
    };
    REQUIRE(cell(0, 1) != nullptr);
    CHECK(cell(0, 1)->text() == QStringLiteral("Both"));
    CHECK(cell(0, 1)->columnSpan == 2);
    CHECK(cell(0, 2) == nullptr);   // covered by the span
    REQUIRE(cell(2, 2) != nullptr); // an empty place is a cell all the same
    CHECK(cell(2, 2)->text().isEmpty());
    CHECK(table.cells.size() == 8);

    // EACH WRITER says the span: HTML's colspan, RTF's merge, plain text's empty place.
    const QString html = QString::fromStdString(HtmlWriter::write(flow, HtmlWriter::Pictures::Inside).main);
    CHECK(html.contains(QStringLiteral("<td colspan=\"2\"")));
    const std::string rtf = RtfWriter::write(flow);
    CHECK(rtf.find("\\clmgf") != std::string::npos);
    CHECK(rtf.find("\\clmrg") != std::string::npos);
    const QString text = QString::fromStdString(TextWriter::write(flow, TextWriter::Mode::ReadingOrder));
    CHECK(text.contains(QStringLiteral("alpha\t12\t34\r\n")));
    CHECK(text.contains(QStringLiteral("beta\t56\r\n")));
}

TEST_CASE("flowdocument writes an unmapped glyph as a counted placeholder in every format", "[core][export][flowdocument][A-83]")
{
    PageTextModel model(0);
    body(model, 760);
    const double x = run(model, U"before ", 50, 700);
    run(model, U"\uFFFD", x, 700, 10.0, -1, static_cast<std::uint8_t>(text::CharFlag::Unmapped));
    run(model, U" after", x + 5.5, 700);
    std::vector<FlowPage> pages;
    pages.push_back(page(std::move(model)));
    const FlowDocument flow = FlowBuilder::build(pages, {});
    CHECK(flow.unmapped == 1);
    const QString placeholder(QChar(0xFFFD));
    CHECK(QString::fromStdString(TextWriter::write(flow, TextWriter::Mode::ReadingOrder)).contains(placeholder));
    CHECK(QString::fromStdString(TextWriter::write(flow, TextWriter::Mode::Layout)).contains(placeholder));
    CHECK(QString::fromStdString(HtmlWriter::write(flow, HtmlWriter::Pictures::Inside).main).contains(placeholder));
    CHECK(RtfWriter::write(flow).find("\\u-3?") != std::string::npos);   // U+FFFD as a signed 16-bit unit
    CHECK(QJsonDocument::fromJson(flowJson(flow)).object().value(QStringLiteral("unmapped")).toInt() == 1);
}

TEST_CASE("flowdocument HTML shows a document's script as text and writes no script of its own", "[core][export][flowdocument][A-85]")
{
    PageTextModel model(0);
    body(model, 760);
    run(model, U"<script>alert('x')</script> & \"quoted\"", 50, 700);
    run(model, U"a link that runs a script", 50, 680);
    run(model, U"a link to the web", 50, 660);
    FlowPage one = page(std::move(model));
    one.links.push_back(FlowLink{PdfRect{PdfPoint{48, 677}, PdfSize{200, 10}}, QStringLiteral("javascript:alert(1)")});
    one.links.push_back(FlowLink{PdfRect{PdfPoint{48, 657}, PdfSize{200, 10}}, QStringLiteral("https://example.org/a?b=1&c=2")});
    std::vector<FlowPage> pages{one};
    const FlowDocument flow = FlowBuilder::build(pages, QStringLiteral("<title> & co"));
    const QString html = QString::fromStdString(HtmlWriter::write(flow, HtmlWriter::Pictures::Inside).main);
    CHECK(html.startsWith(QStringLiteral("<!DOCTYPE html>")));
    CHECK(html.contains(QStringLiteral("<meta charset=\"utf-8\">")));
    CHECK(html.contains(QStringLiteral("&lt;script&gt;alert(&#39;x&#39;)&lt;/script&gt; &amp; &quot;quoted&quot;")));
    CHECK(html.contains(QStringLiteral("<title>&lt;title&gt; &amp; co</title>")));
    CHECK_FALSE(html.contains(QStringLiteral("<script"), Qt::CaseInsensitive));
    CHECK_FALSE(html.contains(QStringLiteral("javascript:"), Qt::CaseInsensitive));
    CHECK(html.contains(QStringLiteral("<a href=\"https://example.org/a?b=1&amp;c=2\">")));
    CHECK(balancedHtml(html));
    // THE CONTROL of the balance check: one element left open is found.
    CHECK_FALSE(balancedHtml(html + QStringLiteral("<p>")));
}

TEST_CASE("flowdocument HTML puts pictures inside or in a folder beside it", "[core][export][flowdocument][A-85]")
{
    PageTextModel model(0);
    body(model, 760);
    run(model, U"below the drawing", 50, 400);
    FlowPage one = page(std::move(model));
    FlowPicture picture;
    picture.page = 0;
    picture.box = PdfRect{PdfPoint{50, 450}, PdfSize{150, 100}};
    picture.width = 30;
    picture.height = 20;
    picture.bytes = std::string("\xff\xd8\xff\xd9", 4);
    picture.mime = QStringLiteral("image/jpeg");
    one.pictures.push_back(picture);
    std::vector<FlowPage> pages{one};
    const FlowDocument flow = FlowBuilder::build(pages, {});
    REQUIRE(flow.pictures.size() == 1);
    // In order: before the first block that starts below its top.
    std::vector<FlowKind> kinds;
    for (const FlowBlock& block : flow.blocks) kinds.push_back(block.kind);
    REQUIRE(kinds.size() == 3);
    CHECK(kinds[1] == FlowKind::Picture);

    const FlowFiles inside = HtmlWriter::write(flow, HtmlWriter::Pictures::Inside);
    CHECK(inside.beside.empty());
    CHECK(QString::fromStdString(inside.main).contains(QStringLiteral("src=\"data:image/jpeg;base64,/9j/2Q==\"")));
    const FlowFiles beside = HtmlWriter::write(flow, HtmlWriter::Pictures::Beside, HtmlWriter::folderFor(QStringLiteral("My report")));
    REQUIRE(beside.beside.size() == 1);
    CHECK(beside.folder == QStringLiteral("My report_files"));
    CHECK(beside.beside.front().first == QStringLiteral("picture-001.jpg"));
    CHECK(beside.beside.front().second == picture.bytes);
    CHECK(QString::fromStdString(beside.main).contains(QStringLiteral("src=\"My%20report_files/picture-001.jpg\"")));
    // Drawn at 150 x 100 points: 200 x 133 CSS pixels.
    CHECK(QString::fromStdString(beside.main).contains(QStringLiteral("width=\"200\" height=\"133\"")));
    // Plain text carries no picture.
    const QString plain = QString::fromStdString(TextWriter::write(flow, TextWriter::Mode::ReadingOrder));
    CHECK(plain.contains(QStringLiteral("below the drawing")));
    CHECK_FALSE(plain.contains(QStringLiteral("picture")));
    CHECK_FALSE(plain.contains(QStringLiteral("/9j/")));
}

TEST_CASE("flowdocument RTF is seven-bit with balanced groups and every character escaped", "[core][export][flowdocument][A-86]")
{
    PageTextModel model(0);
    body(model, 760);
    run(model, U"caf\u00e9 \u4e2d\u6587 \U0001F600 {braces} back\\slash", 50, 700);
    std::vector<FlowPage> pages;
    pages.push_back(page(std::move(model)));
    const FlowDocument flow = FlowBuilder::build(pages, {});
    const std::string rtf = RtfWriter::write(flow);
    for (const char c : rtf) {
        INFO(static_cast<int>(static_cast<unsigned char>(c)));
        CHECK(static_cast<unsigned char>(c) < 0x80);
    }
    CHECK(balancedRtf(rtf));
    CHECK_FALSE(balancedRtf(rtf + "{"));   // the control
    CHECK(rtf.rfind("{\\rtf1\\ansi", 0) == 0);
    CHECK(rtf.find("caf\\u233?") != std::string::npos);
    CHECK(rtf.find("\\u20013?\\u25991?") != std::string::npos);
    CHECK(rtf.find("\\u-10179?\\u-8704?") != std::string::npos);   // U+1F600 as its two UTF-16 halves
    CHECK(rtf.find("\\{braces\\}") != std::string::npos);
    CHECK(rtf.find("back\\\\slash") != std::string::npos);
    CHECK(RtfWriter::escaped(QStringLiteral("a\tb")) == "a\\tab b");
}

TEST_CASE("flowdocument plain text is UTF-8 with Windows line ends in reading order and keeps columns in layout mode",
          "[core][export][flowdocument][A-84]")
{
    // Left lines of four lengths: a right column placed after them, not where it stands, starts at four places.
    // Prose: two columns of long lines -- short ones on shared baselines are a table to the layout (Stage 5).
    const std::u32string left[] = {U"the left column opens with this line", U"and goes on in a shorter one", U"then with a line that runs to the end",
                                   U"and closes at this one"};
    std::vector<FlowPage> pages;
    for (int index = 0; index < 2; ++index) {
        PageTextModel model(index);
        for (int i = 0; i < 4; ++i) {
            run(model, left[i], 50, 700.0 - 12.0 * i);
            run(model, i == 2 ? std::u32string(U"\u05e9\u05dc\u05d5\u05dd in the right column of the page") : std::u32string(U"the right column is set beside it here"),
                300, 700.0 - 12.0 * i);
        }
        pages.push_back(page(std::move(model), index));
    }
    const FlowDocument flow = FlowBuilder::build(pages, {});
    const std::string reading = TextWriter::write(flow, TextWriter::Mode::ReadingOrder);
    CHECK(reading.rfind("\xef\xbb\xbf", 0) != 0);   // no byte-order mark
    CHECK(reading.find("\r\n") != std::string::npos);
    CHECK(reading.find('\n') == reading.find("\r\n") + 1);
    const QString text = QString::fromUtf8(reading.data(), static_cast<qsizetype>(reading.size()));
    CHECK(text.contains(QStringLiteral("\u05e9\u05dc\u05d5\u05dd")));
    // READING ORDER: the left column whole before the right.
    CHECK(text.indexOf(QStringLiteral("the left column opens with this line and goes on in a shorter one then with a line that runs to the end "
                                      "and closes at this one")) >= 0);
    CHECK(text.indexOf(QStringLiteral("left column")) < text.indexOf(QStringLiteral("right column")));
    CHECK_FALSE(text.contains(QLatin1Char('\t')));   // columns, not a table

    const std::string layout = TextWriter::write(flow, TextWriter::Mode::Layout);
    const QString kept = QString::fromUtf8(layout.data(), static_cast<qsizetype>(layout.size()));
    const QStringList pagesOut = kept.split(QChar(0x0C));
    REQUIRE(pagesOut.size() == 2);
    // LAYOUT KEPT: every row holds both columns, and the right column starts at ONE character column on every row -- the
    // one its left edge falls on: (300 - 50) / 5.5, the page's character pitch, rounded.
    std::vector<qsizetype> starts;
    int at = 0;
    for (const QString& row : pagesOut.front().split(QStringLiteral("\r\n"), Qt::SkipEmptyParts)) {
        REQUIRE(at < 4);
        const QString leftText = QString::fromStdU32String(left[at++]);
        CHECK(row.startsWith(leftText));
        starts.push_back(row.indexOf(QRegularExpression(QStringLiteral("\\S")), leftText.size()));
    }
    REQUIRE(starts.size() == 4);
    for (const qsizetype start : starts) CHECK(start == 45);
}

TEST_CASE("flowdocument joins a line-end hyphen before a lowercase letter and keeps a compound", "[core][export][flowdocument][A-83]")
{
    PageTextModel model(0);
    body(model, 760);
    run(model, U"the exam", 50, 700);
    run(model, U"-", 50 + 8 * 5.5, 700, 10.0, -1, static_cast<std::uint8_t>(text::CharFlag::Hyphen));
    run(model, U"ple of a North", 50, 688);
    run(model, U"-", 50 + 14 * 5.5, 688, 10.0, -1, static_cast<std::uint8_t>(text::CharFlag::Hyphen));
    run(model, U"West edge", 50, 676);
    std::vector<FlowPage> pages;
    pages.push_back(page(std::move(model)));
    const FlowDocument flow = FlowBuilder::build(pages, {});
    QString all;
    for (const FlowBlock& block : flow.blocks) all += block.text() + QLatin1Char('\n');
    CHECK(all.contains(QStringLiteral("the example of a North-West edge")));
}

TEST_CASE("flowdocument keeps only web mail and FTP addresses and takes a subset tag off a face", "[core][export][flowdocument][A-85]")
{
    CHECK(FlowBuilder::isKeptAddress(QStringLiteral("https://example.org/")));
    CHECK(FlowBuilder::isKeptAddress(QStringLiteral("HTTP://EXAMPLE.ORG")));
    CHECK(FlowBuilder::isKeptAddress(QStringLiteral("mailto:a@example.org")));
    CHECK(FlowBuilder::isKeptAddress(QStringLiteral("ftp://example.org/f")));
    CHECK_FALSE(FlowBuilder::isKeptAddress(QStringLiteral("javascript:alert(1)")));
    CHECK_FALSE(FlowBuilder::isKeptAddress(QStringLiteral(" JavaScript:alert(1)")));
    CHECK_FALSE(FlowBuilder::isKeptAddress(QStringLiteral("file:///C:/x")));
    CHECK_FALSE(FlowBuilder::isKeptAddress(QStringLiteral("data:text/html,x")));
    CHECK_FALSE(FlowBuilder::isKeptAddress(QStringLiteral("https://a.org/\nb")));
    CHECK(FlowBuilder::faceOf(QStringLiteral("ABCDEF+Helvetica-Bold")) == QStringLiteral("Helvetica-Bold"));
    CHECK(FlowBuilder::faceOf(QStringLiteral("Abcdef+Helvetica")) == QStringLiteral("Abcdef+Helvetica"));
}

TEST_CASE("flowdocument export without a snapshot writes the text and says why its pictures are not there", "[core][export][flowdocument][A-83]")
{
    PageTextModel model(0);
    body(model, 760);
    FlowExportRequest request;
    request.format = FlowFormat::Html;
    request.path = QStringLiteral("C:/nowhere/out.html");
    request.pages.push_back(page(std::move(model)));
    FlowFiles written;
    const auto report = FlowExport::run(request, nullptr, QStringLiteral("error.pdf.encrypted"),
                                        [&written](const FlowFiles& files, const QString&, bool) -> Result<qint64> {
                                            written = files;
                                            return static_cast<qint64>(files.main.size());
                                        });
    REQUIRE(report);
    CHECK(report.value().picturesRefused == QStringLiteral("error.pdf.encrypted"));
    CHECK(report.value().blocks == 1);
    CHECK(report.value().bytes == static_cast<qint64>(written.main.size()));
    CHECK(QString::fromStdString(written.main).contains(QStringLiteral("ordinary body text")));
    // Plain text asks for no pictures, so says nothing of them.
    request.format = FlowFormat::Text;
    const auto text = FlowExport::run(request, nullptr, QString(), [](const FlowFiles& files, const QString&, bool) -> Result<qint64> {
        return static_cast<qint64>(files.main.size());
    });
    REQUIRE(text);
    CHECK(text.value().picturesRefused.isEmpty());
    // A refusal to write is the run's answer.
    const auto refused = FlowExport::run(request, nullptr, QString(), [](const FlowFiles&, const QString& path, bool) -> Result<qint64> {
        return Error{ErrorCode::Unavailable, QLatin1String("error.export.exists"), path};
    });
    REQUIRE_FALSE(refused);
    CHECK(QString(refused.error().messageKey) == QStringLiteral("error.export.exists"));
}

// Stage 8 T16 (`FlowLine::pieces`, a slide's boxes): a line is cut where two drawn characters stand more than half its
// size apart -- a bullet two-thirds of an em before its item, as `slides.pdf` sets them -- and nowhere else: a space the
// page drew, or a word gap the reading put in, keeps the words one piece.
TEST_CASE("flowdocument cuts a layout line into pieces at a wide gap and only there", "[core][export][flowdocument][pptx][A-93]")
{
    PageTextModel model(0);
    body(model, 760);
    const double dash = run(model, U"-", 40, 600, 18);
    REQUIRE(dash < 62.0 - 0.5 * 18);                       // the gap passes half the size
    run(model, U"Facade tiles", 62, 600, 18);
    run(model, U"near", 40, 560, 18);
    run(model, U"words", 40 + 4 * kAdvance * 18 + 0.25 * 18, 560, 18);   // a word gap a quarter of the size
    std::vector<FlowPage> pages;
    pages.push_back(page(std::move(model)));
    const FlowDocument flow = FlowBuilder::build(pages, {});
    REQUIRE(flow.layout.size() == 1);
    const FlowLine* bullet = nullptr;
    const FlowLine* near = nullptr;
    const FlowLine* prose = nullptr;
    for (const FlowLine& line : flow.layout[0].lines) {
        if (line.text.contains(QStringLiteral("Facade"))) bullet = &line;
        if (line.text.contains(QStringLiteral("near"))) near = &line;
        if (line.text.startsWith(QStringLiteral("ordinary"))) prose = &line;
    }
    REQUIRE(bullet != nullptr);
    REQUIRE(bullet->pieces.size() == 2);
    CHECK(bullet->pieces[0].text == QStringLiteral("-"));
    CHECK(bullet->pieces[0].left == 40.0);
    CHECK(bullet->pieces[1].text == QStringLiteral("Facade tiles"));
    CHECK(bullet->pieces[1].left == 62.0);
    CHECK(std::abs(bullet->pieces[1].right - (62.0 + 12 * kAdvance * 18)) < 1e-9);
    // The controls: words a quarter of an em apart, and a drawn space, are one piece each.
    REQUIRE(near != nullptr);
    REQUIRE(near->pieces.size() == 1);
    CHECK(near->pieces[0].text == near->text);
    REQUIRE(prose != nullptr);
    REQUIRE(prose->pieces.size() == 1);
    CHECK(prose->pieces[0].text == prose->text);
}
