// tst_summaryreport -- Stage 8 T17, decision D8-29 (`Stage8-SaveExport-Plan.md` §3.8): the comments summary as PDFium READS
// it -- guide cases A-94's read-back and A-95's raster (`Stage8-SaveExport-Testing-Guide.md` §5.19).
//
// THE ORACLE IS THE ENGINE (D7-18), never the drawing code: a corpus file is opened by the SHIPPED backend, its model
// hydrated as the window's is, summarized through its snapshot (`IDocumentBackend::assemblySource`, `AssemblySource::report`)
// as the window summarizes, and the result opened by PDFium as any file is. Then:
//   * A-94: every comment's every line -- heading and text, as `drawableText` writes it -- is in the text PDFium EXTRACTS
//     from the sheet its row is on (or the next, where a thread runs on), whitespace aside; in PAGES NUMBERED, each
//     comment's NUMBER is extracted inside its rectangle as placed; every placed page's own text is extracted on its sheet.
//   * A-95: at 144 dpi, each connector's ink -- the line's colour -- within 2 px of where it ends, of its middle and of its
//     start, and the rectangle's outline there; on comments-many's crowded page, on `annots-rotated.pdf`'s pages turned 90,
//     180 and 270, and on a page turned by an UNSAVED rotation (the summary takes the document as it stands).
//
// Stage 8c T8 (`Stage8c-Scripts-Plan.md` D8c-8) adds 8c-A-30 and 8c-A-32 at the end, this machine's faces lent: the
// Cyrillic comment drawn as written in every layout, a character no face covers still shown as its code point and
// counted, and the CSV the same bytes with faces lent or not. The cases above lend none, so A-96 still reads Stage 8's
// code points.
//
// WHAT IT DOES NOT COVER (convention 19): what is in a summary -- the pane's query, the threads' order -- which
// `tst_commentsummary` holds against the labels; what the sheets look like (`render.golden.decoration` `summary-*`); whether
// the lines cross the page's own text (they may: A-95 asks only that none crosses another comment's).

#include <catch2/catch_test_macros.hpp>

#include "TextOracle.h"
#include "WindowsFaces.h"
#include "core/backend.h"
#include "core/cmd/CommandJournal.h"
#include "core/cmd/commands/PageCommands.h"
#include "core/doc/Assembly.h"
#include "core/doc/CommentSummary.h"
#include "core/doc/Document.h"
#include "core/doc/Page.h"
#include "core/doc/PageTree.h"
#include "core/render/RenderRequest.h"
#include "core/text/PageTextModel.h"
#include "pdf/DocumentBackendImpl.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QTemporaryDir>

#include <algorithm>
#include <cmath>
#include <functional>
#include <iostream>
#include <memory>
#include <set>
#include <string>
#include <vector>

using namespace rawpage;
using core::SummaryLayout;
using rawpage::test_oracle::corpusPath;

namespace {

constexpr double kDpi = 144.0;
constexpr double kScale = kDpi / 72.0;

core::SummaryWords words()
{
    core::SummaryWords w;
    w.title = QStringLiteral("Summary of comments");
    w.page = QStringLiteral("Page %1");
    w.pageContinued = QStringLiteral("Page %1 continued");
    w.counts = QStringLiteral("%1 comments on %2 pages");
    w.undrawable = QStringLiteral("%1 characters shown as code points");
    w.item = QStringLiteral("%1. %2 - %3, %4");
    w.reply = QStringLiteral("Reply - %1, %2");
    w.status = QStringLiteral("Status: %1");
    w.statusChange = QStringLiteral("%1 set %2, %3");
    w.noAuthor = QStringLiteral("(no author)");
    w.noDate = QStringLiteral("(no date)");
    return w;
}

QString bare(const QString& text)
{
    static const QRegularExpression space(QStringLiteral("\\s+"));
    return QString(text).remove(space);
}

// A document open in the shipped backend with its model, as the window holds it.
struct Session {
    explicit Session(std::string_view relative)
    {
        REQUIRE(scratch.isValid());
        path = QDir(scratch.path()).filePath(QStringLiteral("source.pdf"));
        REQUIRE(QFile::copy(corpusPath(relative), path));
        QFile::setPermissions(path, QFileDevice::ReadOwner | QFileDevice::WriteOwner);
        auto source = backend.open(path, nullptr);
        REQUIRE(source);
        handle = source.value();
        core::Document document;
        REQUIRE(document.hydrate(backend, handle));
        journal = std::make_unique<core::CommandJournal>(std::move(document), backend.mutationSink(handle));
        const core::DocumentHandle h = handle;
        journal->setShowHandler([this, h](const core::Scope&) { return backend.showEdits(h, {}); }, [this, h] { return backend.settleEdits(h); });
    }
    ~Session()
    {
        for (const core::DocumentHandle made : opened) (void)backend.close(made);
        journal.reset();
        (void)backend.close(handle);
    }
    // The pages as the model shows them, and their turns.
    std::vector<core::SummaryPage> pages() const
    {
        std::vector<core::SummaryPage> out;
        const core::PageTree& tree = journal->document().pages();
        for (int at = 0; at < tree.count(); ++at)
            out.push_back(core::SummaryPage{tree.at(at)->cropBox(), static_cast<int>(tree.rotation(at))});
        return out;
    }
    std::vector<int> rotations() const
    {
        std::vector<int> out;
        for (const core::SummaryPage& page : pages()) out.push_back(page.rotate);
        return out;
    }
    struct Made {
        core::SummaryContent content;
        core::SummaryPlan plan;
        core::DocumentHandle report;
    };
    Made summarize(SummaryLayout layout, const std::function<void(core::SummaryContent&)>& edit = {})
    {
        Made made;
        made.content = core::summaryContent(journal->document().annotations(), {}, core::AnnotationStore::SortKey::Page, rotations(), words());
        if (edit) edit(made.content);   // Stage 8c T8: a comment's text as a case needs it, before the plan
        core::SummaryOptions options;
        options.layout = layout;
        auto plan = core::planSummary(made.content, pages(), options, words());
        REQUIRE(plan);
        made.plan = std::move(plan).value();
        auto snapshot = backend.assemblySource(handle);
        REQUIRE(snapshot);
        auto report = snapshot.value()->report(made.plan.report);
        INFO((report ? std::string() : std::string(report.error().messageKey.data()) + " " + report.error().context.toStdString()));
        REQUIRE(report);
        CHECK(report.value().appearancesMissing == 0);
        auto bytes = backend.openBytes(report.value().bytes, QStringLiteral("Untitled"), nullptr, core::BytesOrigin::Assembly);
        REQUIRE(bytes);
        made.report = bytes.value();
        opened.push_back(made.report);
        REQUIRE(backend.pages(made.report)->count() == static_cast<int>(made.plan.report.sheets.size()));
        return made;
    }
    // What PDFium extracts from a sheet: its characters, whitespace aside, and each one's box.
    core::text::PageTextModel extract(core::DocumentHandle document, int sheet)
    {
        core::ITextExtractor* extractor = backend.textExtractor(document);
        REQUIRE(extractor != nullptr);
        core::text::PageTextModel model;
        REQUIRE(extractor->extractPage(document, sheet, model));
        return model;
    }
    QString textOf(core::DocumentHandle document, int sheet)
    {
        QString out;
        const core::text::PageTextModel model = extract(document, sheet);   // held: a range over a temporary's member dangles
        for (const core::text::TextChar& c : model.chars()) out += QString::fromUcs4(&c.codepoint, 1);
        return bare(out);
    }
    core::RasterImage raster(core::DocumentHandle document, int sheet)
    {
        const core::Page* page = backend.pages(document)->at(sheet);
        REQUIRE(page != nullptr);
        const core::PdfSize size = page->displaySize();
        core::render::RenderRequest request;
        request.document = document;
        request.pageIndex = sheet;
        request.deviceScale = kScale;
        request.revision = core::Revision::initial();
        request.flags = core::render::RenderFlags::Annotations;
        request.tile = core::render::TileRect{0, 0, static_cast<int>(std::ceil(size.width * kScale)), static_cast<int>(std::ceil(size.height * kScale))};
        auto image = backend.rasterizer(document)->raster(request);
        REQUIRE(image);
        return image.value();
    }

    QTemporaryDir scratch;
    QString path;
    pdf::DocumentBackendImpl backend;
    core::DocumentHandle handle;
    std::unique_ptr<core::CommandJournal> journal;
    std::vector<core::DocumentHandle> opened;
};

// The connector's blue (`kSummaryInk`, 0.12 0.38 0.78), anti-aliased onto white or onto the page: blue clearly above red.
bool inky(const core::RasterImage& image, int x, int y)
{
    if (x < 0 || y < 0 || x >= image.width || y >= image.height) return false;
    const auto* p = reinterpret_cast<const unsigned char*>(image.pixels.constData()) + static_cast<qsizetype>(y) * image.bytesPerLine + x * 4;
    const int b = p[0], r = p[2];
    return b - r >= 40;
}

// Ink within `radius` pixels of the sheet point `at` (PDF space, y up).
bool inkNear(const core::RasterImage& image, double sheetHeight, core::PdfPoint at, int radius = 2)
{
    const int cx = static_cast<int>(std::lround(at.x * kScale));
    const int cy = static_cast<int>(std::lround((sheetHeight - at.y) * kScale));
    for (int dy = -radius; dy <= radius; ++dy)
        for (int dx = -radius; dx <= radius; ++dx)
            if (inky(image, cx + dx, cy + dy)) return true;
    return false;
}

// The ANNOTATION'S OWN ink at `target`: a warm colour -- the highlights' and notes' yellow, the squares' red, a free
// text's pale yellow -- which neither the connector's blue nor the page's black and grey is. So a line is graded against
// where PDFium drew the comment, not only against where the plan says it is (T17: grading the line's own ink alone would
// stay green with the page and its appearances drawn somewhere else). Searched out from the rectangle by its own size,
// because a NoRotate note on a turned page is drawn UPRIGHT, pivoted on its rectangle's corner (ISO 32000-1 §12.5.3) --
// touching the rectangle as mapped, not inside it; a page or appearance out of place is out by tens of points.
bool warmInside(const core::RasterImage& image, double sheetHeight, const core::PdfRect& target)
{
    const double grow = std::max(target.size.width, target.size.height) > 30.0 ? 0.0 : std::max(target.size.width, target.size.height);
    const int x0 = static_cast<int>(std::floor((target.left() - grow) * kScale)), x1 = static_cast<int>(std::ceil((target.right() + grow) * kScale));
    const int y0 = static_cast<int>(std::floor((sheetHeight - target.top() - grow) * kScale));
    const int y1 = static_cast<int>(std::ceil((sheetHeight - target.bottom() + grow) * kScale));
    for (int y = std::max(0, y0); y <= std::min(image.height - 1, y1); ++y)
        for (int x = std::max(0, x0); x <= std::min(image.width - 1, x1); ++x) {
            const auto* p = reinterpret_cast<const unsigned char*>(image.pixels.constData()) + static_cast<qsizetype>(y) * image.bytesPerLine + x * 4;
            if (static_cast<int>(p[2]) - static_cast<int>(p[0]) >= 12) return true;
        }
    return false;
}

// Every connector of `made` graded on the raster; answers how many.
int gradeConnectors(Session& session, const Session::Made& made)
{
    int graded = 0;
    std::vector<core::RasterImage> rasters(made.plan.report.sheets.size());
    for (const core::SummaryPlan::Connector& line : made.plan.connectors) {
        const std::size_t sheet = static_cast<std::size_t>(line.sheet);
        if (!rasters[sheet].isValid()) rasters[sheet] = session.raster(made.report, line.sheet);
        const double height = made.plan.report.sheets[sheet].size.height;
        INFO("comment " << made.content.items[line.item].number << " on sheet " << line.sheet);
        CHECK(inkNear(rasters[sheet], height, line.to));
        // Where the line must END, worked out here and not taken from the plan: the rectangle's point nearest the line's
        // start. Ink 3 pt out from it toward the start -- clear of the outline's 2 px -- is the line reaching it.
        const core::PdfPoint end{std::clamp(line.from.x, line.target.left(), line.target.right()),
                                 std::clamp(line.from.y, line.target.bottom(), line.target.top())};
        const double length = std::hypot(line.from.x - end.x, line.from.y - end.y);
        REQUIRE(length > 6.0);
        CHECK(inkNear(rasters[sheet], height,
                      core::PdfPoint{end.x + 3.0 * (line.from.x - end.x) / length, end.y + 3.0 * (line.from.y - end.y) / length}));
        CHECK(inkNear(rasters[sheet], height, line.from));
        CHECK(inkNear(rasters[sheet], height, core::PdfPoint{(line.from.x + line.to.x) / 2.0, (line.from.y + line.to.y) / 2.0}));
        // The rectangle's outline: its corner nearest the line's end is ink too.
        CHECK(inkNear(rasters[sheet], height, core::PdfPoint{line.target.left(), line.target.top()}));
        // And the comment itself is drawn there.
        CHECK(warmInside(rasters[sheet], height, line.target));
        ++graded;
    }
    return graded;
}

} // namespace

// =============================================================================================
// A-94 -- every comment, read back by PDFium
// =============================================================================================

TEST_CASE("summary every comment is extracted by PDFium in every layout", "[summaryreport][A-94]")
{
    for (const char* file : {"export/comments-many.pdf", "ordinary/annots-threads.pdf"}) {
        Session session(file);
        for (const SummaryLayout layout : {SummaryLayout::Connectors, SummaryLayout::Separate, SummaryLayout::CommentsOnly,
                                           SummaryLayout::PagesNumbered}) {
            INFO(file << " " << core::summaryLayoutName(layout));
            const Session::Made made = session.summarize(layout);
            std::vector<QString> texts;
            for (int s = 0; s < static_cast<int>(made.plan.report.sheets.size()); ++s) texts.push_back(session.textOf(made.report, s));
            CHECK(texts.front().contains(bare(QStringLiteral("%1 comments on %2 pages").arg(made.content.items.size()).arg(made.content.pages))));
            int found = 0;
            if (layout == SummaryLayout::PagesNumbered) {
                // Each number extracted INSIDE its tag, on its page's sheet.
                for (const core::SummaryPlan::Tag& tag : made.plan.tags) {
                    const core::text::PageTextModel model = session.extract(made.report, tag.sheet);
                    QString inside;
                    for (const core::text::TextChar& c : model.chars()) {
                        const double cx = (c.box.left() + c.box.right()) / 2.0, cy = (c.box.bottom() + c.box.top()) / 2.0;
                        if (cx >= tag.box.left() && cx <= tag.box.right() && cy >= tag.box.bottom() && cy <= tag.box.top())
                            inside += QString::fromUcs4(&c.codepoint, 1);
                    }
                    CHECK(inside.trimmed() == QString::number(made.content.items[tag.item].number));
                    ++found;
                }
                CHECK(found == static_cast<int>(made.content.items.size()));
            } else {
                for (const core::SummaryPlan::Row& row : made.plan.rows) {
                    const core::SummaryItem& item = made.content.items[row.item];
                    QString drawn;
                    for (std::size_t s = static_cast<std::size_t>(row.sheet); s < std::min(texts.size(), static_cast<std::size_t>(row.sheet) + 3); ++s)
                        drawn += texts[s];
                    for (const core::SummaryEntry& entry : item.entries) {
                        INFO("comment " << item.number << ": " << entry.text.toStdString());
                        CHECK(drawn.contains(bare(core::drawableText(entry.heading))));
                        if (!entry.text.isEmpty()) CHECK(drawn.contains(bare(core::drawableText(entry.text))));
                    }
                    ++found;
                }
                CHECK(found == static_cast<int>(made.content.items.size()));
                // ... and EVERY REPLY THE FILE HOLDS, read from the store and not from the content -- the content above
                // is the plan's own list, and a reply it lost would be lost from the expectation with it (T17's planted
                // P2 stayed green here until this was written). The filter is none, so every reply is listed.
                QString all;
                for (const QString& t : texts) all += t;
                int replies = 0;
                for (const core::Annotation& a : session.journal->document().annotations().all()) {
                    if (!a.inReplyTo || a.replyType != core::ReplyType::Reply || !a.state.isEmpty() || a.contents.isEmpty()) continue;
                    INFO("reply: " << a.contents.toStdString());
                    CHECK(all.contains(bare(core::drawableText(a.contents))));
                    ++replies;
                }
                if (QString::fromLatin1(file).contains(QStringLiteral("threads"))) CHECK(replies >= 5);
            }
            // Pages placed by identity: each placed page's own title line extracted on its sheet, INSIDE its placed box.
            for (std::size_t s = 0; s < made.plan.report.sheets.size(); ++s)
                for (const core::ReportPlacedPage& placed : made.plan.report.sheets[s].pages) {
                    const QString own = session.textOf(session.handle, placed.page).left(26);   // the file and "page N of M"
                    REQUIRE(own.size() == 26);
                    INFO("page " << placed.page + 1 << " on sheet " << s);
                    const core::text::PageTextModel model = session.extract(made.report, static_cast<int>(s));
                    QString chars;
                    std::vector<core::PdfRect> boxes;
                    for (const core::text::TextChar& c : model.chars()) {
                        const QString one = QString::fromUcs4(&c.codepoint, 1);
                        if (bare(one).isEmpty()) continue;
                        chars += one;
                        boxes.push_back(c.box);
                    }
                    const qsizetype at = chars.indexOf(own);
                    REQUIRE(at >= 0);
                    const core::PdfRect& first = boxes[static_cast<std::size_t>(at)];
                    const double cx = (first.left() + first.right()) / 2.0, cy = (first.bottom() + first.top()) / 2.0;
                    CHECK(cx >= placed.placed.left());
                    CHECK(cx <= placed.placed.right());
                    CHECK(cy >= placed.placed.bottom());
                    CHECK(cy <= placed.placed.top());
                }
        }
    }
}

TEST_CASE("summary the Cyrillic comment is extracted as its code points", "[summaryreport][A-96]")
{
    Session session("export/comments-many.pdf");
    const Session::Made made = session.summarize(SummaryLayout::CommentsOnly);
    QString all;
    for (int s = 0; s < static_cast<int>(made.plan.report.sheets.size()); ++s) all += session.textOf(made.report, s);
    CHECK(all.contains(bare(QString::fromUtf8("‹U+041F›‹U+0440›‹U+043E›‹U+0432›‹U+0435›‹U+0440›‹U+0435›‹U+043D›‹U+043E›:"))));
    CHECK(all.contains(bare(QString::fromUtf8("‹U+0440›‹U+0430›‹U+0437›‹U+0434›‹U+0435›‹U+043B›4"))));
    CHECK(session.textOf(made.report, 0).contains(QStringLiteral("17charactersshownascodepoints")));
}

// =============================================================================================
// A-95 -- a connector ends on its comment, at 144 dpi
// =============================================================================================

TEST_CASE("summary connectors are drawn to their rectangles at 144 dpi", "[summaryreport][A-95]")
{
    Session session("export/comments-many.pdf");
    const Session::Made made = session.summarize(SummaryLayout::Connectors);
    CHECK(gradeConnectors(session, made) == static_cast<int>(made.content.items.size()));
    // The control: a point well away from every line on a sheet is not ink -- the grader can say no.
    const core::RasterImage first = session.raster(made.report, 0);
    CHECK_FALSE(inkNear(first, made.plan.report.sheets[0].size.height, core::PdfPoint{made.plan.report.sheets[0].size.width - 20.0, 20.0}));
    // The crowded page (the label's pages[7]): eight lines, each graded above.
    const int crowded = static_cast<int>(std::count_if(made.plan.connectors.begin(), made.plan.connectors.end(),
                                                       [&](const core::SummaryPlan::Connector& c) { return made.content.items[c.item].page == 7; }));
    CHECK(crowded == 8);
}

TEST_CASE("summary connectors end on rectangles of pages turned by their Rotate", "[summaryreport][A-95]")
{
    Session session("ordinary/annots-rotated.pdf");
    const Session::Made made = session.summarize(SummaryLayout::Connectors);
    CHECK(gradeConnectors(session, made) == static_cast<int>(made.content.items.size()));
    std::set<int> turns;
    for (const core::SummaryPlan::Connector& c : made.plan.connectors) turns.insert(session.pages()[static_cast<std::size_t>(made.content.items[c.item].page)].rotate);
    CHECK(turns == std::set<int>{0, 90, 180, 270});
}

TEST_CASE("summary takes the document as it stands with a page turned and not saved", "[summaryreport][A-95]")
{
    Session session("export/comments-many.pdf");
    REQUIRE(session.journal->run(std::make_unique<core::RotatePageCommand>(7, 90)));
    REQUIRE(session.journal->settle());
    REQUIRE(session.pages()[7].rotate == 90);
    const Session::Made made = session.summarize(SummaryLayout::Connectors);
    CHECK(gradeConnectors(session, made) == static_cast<int>(made.content.items.size()));
    // The turned page is placed landscape: its first placement wider than tall.
    for (const core::ReportSheet& sheet : made.plan.report.sheets)
        for (const core::ReportPlacedPage& placed : sheet.pages)
            if (placed.page == 7) CHECK(placed.placed.size.width > placed.placed.size.height);
    // And the file on disk is untouched: a summary writes nothing of its source.
    CHECK(QFileInfo(session.path).size() == QFileInfo(corpusPath("export/comments-many.pdf")).size());
}

// =============================================================================================
// Stage 8c T8 -- the summary in every script (guide `Stage8c-Scripts-Testing-Guide.md` §5.8)
// =============================================================================================

TEST_CASE("summary drawn as written in every layout with faces lent, a character no face covers still a code point", "[summaryreport][8c-A-30]")
{
    tests::LentWindowsFaces lent;
    Session session("export/comments-many.pdf");
    const QString cyrillic = QString::fromUtf8("Проверено: см. раздел 4");   // the label's text
    for (const SummaryLayout layout : {SummaryLayout::Connectors, SummaryLayout::Separate, SummaryLayout::CommentsOnly,
                                       SummaryLayout::PagesNumbered}) {
        INFO(core::summaryLayoutName(layout));
        const Session::Made made = session.summarize(layout);
        CHECK(made.plan.undrawable == 0);
        QString all;
        for (int s = 0; s < static_cast<int>(made.plan.report.sheets.size()); ++s) all += session.textOf(made.report, s);
        CHECK_FALSE(all.contains(QString::fromUtf8("‹U+")));
        CHECK_FALSE(session.textOf(made.report, 0).contains(QStringLiteral("shownascodepoints")));
        // PAGES NUMBERED draws no comment's text, only the numbers (`CommentSummary.h`) -- measured: the three others hold
        // the comment, it does not.
        if (layout != SummaryLayout::PagesNumbered) CHECK(all.contains(bare(cyrillic)));
    }
    // THE CONTROL: U+1F970 is in no face on this machine (measured at T2) -- replaced and counted; U+1F600 is drawn (Segoe
    // UI Symbol has it).
    const QString smile = QString::fromUcs4(U"Smile \U0001F600 and \U0001F970 end");
    const Session::Made made = session.summarize(SummaryLayout::CommentsOnly, [&](core::SummaryContent& content) {
        content.items.front().entries.front().text = smile;
    });
    CHECK(made.plan.undrawable == 1);
    QString all;
    for (int s = 0; s < static_cast<int>(made.plan.report.sheets.size()); ++s) all += session.textOf(made.report, s);
    CHECK(all.contains(bare(QString::fromUcs4(U"Smile \U0001F600 and \u2039U+1F970\u203A end"))));
    CHECK(session.textOf(made.report, 0).contains(QStringLiteral("1charactersshownascodepoints")));
    std::cout << "8c-A-30: comments-many in four layouts, nothing replaced; the control replaced 1\n";
}

TEST_CASE("summary csv the same bytes with faces lent as without", "[summaryreport][8c-A-32]")
{
    const QStringList headings{QStringLiteral("Number"), QStringLiteral("Page"), QStringLiteral("Row"), QStringLiteral("Type"),
                               QStringLiteral("Author"), QStringLiteral("Date"), QStringLiteral("Status"), QStringLiteral("Text")};
    Session session("export/comments-many.pdf");
    const auto csv = [&] {
        const core::SummaryContent content = core::summaryContent(session.journal->document().annotations(), {},
                                                                  core::AnnotationStore::SortKey::Page, session.rotations(), words());
        return core::summaryCsv(content, headings);
    };
    const QByteArray without = csv();
    QByteArray with;
    {
        tests::LentWindowsFaces lent;
        with = csv();
        // ... and the faces are lent: the summary's sheets draw the Cyrillic comment (convention 7).
        CHECK(session.summarize(SummaryLayout::CommentsOnly).plan.undrawable == 0);
    }
    CHECK(with == without);
    CHECK(QString::fromUtf8(with).contains(QString::fromUtf8("Проверено")));
}
