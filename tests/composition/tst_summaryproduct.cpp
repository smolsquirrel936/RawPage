// tst_summaryproduct -- Stage 8 T17 (`Stage8-SaveExport-Plan.md` D8-29): the comments summary through the product --
// `comment.summarize` and printing with the summary after -- on the composition's engine. Guide cases A-94's window half,
// A-97's file and A-98 (`Stage8-SaveExport-Testing-Guide.md` §5.19).
//
// What the window adds to `core::planSummary` and `AssemblySource::report`, each graded here: the Comments pane's filter
// is the summary's; the new document opens as an untitled tab and the source is unchanged; the layout is written back;
// the CSV goes through `pdf/` and a file there is replaced only when someone says so; a print with
// `commenting/printComments` = `summary` places the summary's sheets after the document's, in the layout
// `commenting/summaryLayout` names, opening no tab.
//
// WHAT IT DOES NOT COVER (convention 19): the dialog a person sees -- offscreen nobody is asked, so every case answers with
// `setSummaryAnswerForTesting` (the dialog's own half is `tests/ui/tst_commentsummarydialog`); whether the summary's
// comments are all there and where -- `tst_commentsummary` and `tst_summaryreport`; a printer (M-07).

#include <catch2/catch_test_macros.hpp>

#include "AnnotProduct.h"
#include "core/cmd/ActionRegistry.h"
#include "core/cmd/CommandJournal.h"
#include "core/doc/CommentSummary.h"
#include "core/doc/Document.h"
#include "core/doc/PageTree.h"
#include "core/render/DpiPolicy.h"
#include "core/render/TileGrid.h"
#include "core/settings/Settings.h"
#include "pdf/DocumentBackendImpl.h"
#include "ui/dialogs/CommentSummaryDialog.h"
#include "ui/dialogs/PrintDialog.h"
#include "ui/panes/CommentsPane.h"
#include "ui/shell/Catalog.h"
#include "ui/shell/DocumentWindow.h"
#include "ui/shell/MainWindow.h"
#include "ui/shell/StatusBar.h"

#include <QCryptographicHash>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QLabel>

using namespace rawpage;
using annot_product::Product;
using core::ActionId;

namespace {

struct Answers {
    ~Answers()
    {
        ui::MainWindow::setSummaryAnswerForTesting(std::nullopt, std::nullopt);
        ui::MainWindow::setPrintAnswerForTesting(std::nullopt);
    }
};

void waitUntil(const std::function<bool()>& done, int milliseconds = 180000)
{
    QElapsedTimer timer;
    timer.start();
    while (!done() && timer.elapsed() < milliseconds) QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    REQUIRE(done());
}

std::string digestOf(const QString& path)
{
    QFile file(path);
    REQUIRE(file.open(QIODevice::ReadOnly));
    return QCryptographicHash::hash(file.readAll(), QCryptographicHash::Sha256).toHex().toStdString();
}

ui::CommentSummaryDialog::Choice asDocument(core::SummaryLayout layout, bool allPages = false)
{
    ui::CommentSummaryDialog::Choice out;
    out.layout = layout;
    out.allPages = allPages;
    return out;
}

// The printed file's pages, each drawn by a FRESH engine at `dpi`, as images.
std::vector<QImage> sheetsOf(const QString& path, int dpi)
{
    pdf::DocumentBackendImpl fresh;
    auto opened = fresh.open(path, nullptr);
    REQUIRE(opened);
    const core::PageTree& pages = *fresh.pages(opened.value());
    std::vector<QImage> out;
    for (int index = 0; index < pages.count(); ++index) {
        core::render::Resolution resolution;
        resolution.dpi = dpi;
        core::render::RenderRequest request;
        request.document = opened.value();
        request.pageIndex = index;
        request.deviceScale = resolution.rasterScale();
        request.revision = core::Revision::initial();
        request.flags = core::render::RenderFlags::NoSmoothImage;
        request.tile = core::render::TileGrid::pageBounds(*pages.at(index), resolution);
        auto raster = fresh.rasterizer(opened.value())->raster(request);
        REQUIRE(raster);
        const core::RasterImage& r = raster.value();
        out.push_back(QImage(reinterpret_cast<const uchar*>(r.pixels.constData()), r.width, r.height, r.bytesPerLine, QImage::Format_RGB32).copy());
    }
    (void)fresh.close(opened.value());
    return out;
}

// Pixels darker than near-white: a sheet with something on it.
int inkOf(const QImage& image)
{
    int ink = 0;
    for (int y = 0; y < image.height(); y += 2)
        for (int x = 0; x < image.width(); x += 2)
            if (qGray(image.pixel(x, y)) < 200) ++ink;
    return ink;
}

} // namespace

TEST_CASE("summary through the window: a new untitled document, the source unchanged, the layout written back",
          "[summaryproduct][A-94]")
{
    Answers reset;
    Product product;
    core::ActionRegistry& actions = product.root->services().actions;
    ui::MainWindow::setSummaryAnswerForTesting(std::nullopt, std::nullopt);
    product.open("export/comments-many.pdf");
    ui::DocumentWindow* source = product.document();
    const std::string before = digestOf(product.openedPath);
    // Offscreen and unanswered: nobody to ask, and the action says so by being disabled (convention 16).
    CHECK_FALSE(actions.isEnabled(ActionId::CommentSummarize));
    ui::MainWindow::setSummaryAnswerForTesting(asDocument(core::SummaryLayout::Separate));
    REQUIRE(actions.isEnabled(ActionId::CommentSummarize));

    const int tabs = product.window->documentCount();
    actions.dispatch(ActionId::CommentSummarize, core::KeyContext::Viewer);
    product.settle();
    REQUIRE(product.window->lastSummary().has_value());
    CHECK(product.window->lastSummary()->comments == 64);
    // Stage 8c T8 (D8c-8, `Stage8c-Scripts-Plan.md` §3): the product lends this machine's faces, so the one Cyrillic
    // comment is drawn as written -- 17 code points replaced until then. A character no face covers is still replaced
    // and counted: Stage 8c guide A-30's control.
    CHECK(product.window->lastSummary()->undrawable == 0);
    CHECK(product.window->lastSummary()->csv.isEmpty());
    CHECK(product.window->documentCount() == tabs + 1);
    ui::DocumentWindow* made = product.window->currentDocument();
    REQUIRE(made != nullptr);
    CHECK(made != source);
    // UNTITLED as an extract is (D7-5): no file behind it, dirty from the start, its Save As proposing `<name> - comments.pdf`
    // beside the source.
    CHECK(made->path().isEmpty());
    CHECK(made->isDirty());
    CHECK(QFileInfo(made->suggestedSavePath()).absolutePath() == QFileInfo(product.openedPath).absolutePath());
    CHECK(QFileInfo(made->suggestedSavePath()).fileName()
          == ui::catalog::translate(ui::catalog::key::SummarySuggestedName).arg(QStringLiteral("comments-many")) + QStringLiteral(".pdf"));
    CHECK(made->pageCount() == product.window->lastSummary()->sheets);
    // As the plan made it: the same content and layout, planned again here.
    core::Result<ui::MainWindow::SummaryMade> again = product.window->summaryOf(source, core::SummaryLayout::Separate, false);
    REQUIRE(again);
    CHECK(static_cast<int>(again.value().plan.report.sheets.size()) == made->pageCount());
    // The layout written back; the source unchanged in its file, its undo and its dirty state.
    CHECK(product.root->services().settings.get(core::keys::commenting::summaryLayout) == core::SummaryLayout::Separate);
    CHECK(digestOf(product.openedPath) == before);
    CHECK_FALSE(source->journal()->canUndo());
    CHECK_FALSE(source->isDirty());
    CHECK_FALSE(product.window->statusBar()->message()->text().contains(
        ui::catalog::translate(ui::catalog::key::SummaryUndrawnTold).arg(QString())));   // nothing replaced, nothing told, whatever count
}

TEST_CASE("summary through the window: the Comments pane's filter is the summary's", "[summaryproduct][A-94]")
{
    Answers reset;
    Product product;
    product.open("export/comments-many.pdf");
    ui::DocumentWindow* source = product.document();
    ui::CommentsPane* pane = product.window->commentsPane();
    REQUIRE(pane != nullptr);
    REQUIRE(pane->store() == &source->journal()->document().annotations());
    pane->setAuthorFilter({QStringLiteral("Ana Lima")});
    const std::size_t listed = source->journal()->document().annotations().query(pane->filter(), pane->sortKey()).size();
    REQUIRE(listed > 0);
    REQUIRE(listed < 64);
    ui::MainWindow::setSummaryAnswerForTesting(asDocument(core::SummaryLayout::CommentsOnly));
    product.root->services().actions.dispatch(ActionId::CommentSummarize, core::KeyContext::Viewer);
    product.settle();
    REQUIRE(product.window->lastSummary().has_value());
    CHECK(product.window->lastSummary()->comments == static_cast<int>(listed));
    // And the control: the filter cleared, every comment.
    product.window->activateDocument(0);
    product.settle();
    REQUIRE(product.window->currentDocument() == source);
    pane->clearFilter();
    product.root->services().actions.dispatch(ActionId::CommentSummarize, core::KeyContext::Viewer);
    product.settle();
    CHECK(product.window->lastSummary()->comments == 64);
}

TEST_CASE("summary through the window: the CSV written through pdf, a file there replaced only when asked", "[summaryproduct][A-97]")
{
    Answers reset;
    Product product;
    product.open("export/comments-many.pdf");
    const int tabs = product.window->documentCount();
    const QString csv = QDir(product.scratch.path()).filePath(QStringLiteral("comments.csv"));
    ui::CommentSummaryDialog::Choice choice;
    choice.csv = true;
    choice.path = csv;
    ui::MainWindow::setSummaryAnswerForTesting(choice);
    REQUIRE(product.window->summarizeComments(product.document(), choice));
    CHECK(product.window->documentCount() == tabs);   // a CSV opens nothing
    QFile file(csv);
    REQUIRE(file.open(QIODevice::ReadOnly));
    const QByteArray bytes = file.readAll();
    file.close();
    CHECK(bytes.startsWith("\xEF\xBB\xBF"));
    CHECK(bytes.count("\r\n") == 124);   // the heading, 120 comments and three statuses
    CHECK(QString::fromUtf8(bytes).contains(QStringLiteral("Проверено: см. раздел 4")));
    // The heading in the person's language -- the catalog's words.
    CHECK(QString::fromUtf8(bytes.mid(3)).startsWith(ui::catalog::translate(ui::catalog::key::SummaryCsvNumber)));
    CHECK(product.window->lastSummary()->csv == QFileInfo(csv).absoluteFilePath());

    // A file there: NOT replaced when the answer is no -- the bytes kept, the status bar says it was not.
    REQUIRE(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
    file.write("kept");
    file.close();
    ui::MainWindow::setSummaryAnswerForTesting(choice, false);
    CHECK_FALSE(product.window->summarizeComments(product.document(), choice));
    REQUIRE(file.open(QIODevice::ReadOnly));
    CHECK(file.readAll() == QByteArray("kept"));
    file.close();
    // Replaced when it is yes.
    ui::MainWindow::setSummaryAnswerForTesting(choice, true);
    REQUIRE(product.window->summarizeComments(product.document(), choice));
    REQUIRE(file.open(QIODevice::ReadOnly));
    CHECK(file.readAll() == bytes);
}

TEST_CASE("summary through the window: printed with its comments, without, or with the summary after", "[summaryproduct][A-98]")
{
    Answers reset;
    Product product;
    product.open("export/comments-many.pdf");
    ui::DocumentWindow* document = product.document();
    const int pages = document->pageCount();
    constexpr int kDpi = 72;
    const auto printed = [&](core::PrintComments comments, const QString& name, ui::DocumentWindow* what = nullptr) {
        if (what == nullptr) what = document;
        ui::PrintDialog::Choice choice;
        choice.outputFile = QDir(product.scratch.path()).filePath(name);
        choice.outputDpi = kDpi;
        choice.comments = comments;
        ui::MainWindow::setPrintAnswerForTesting(choice);
        core::Result<ui::PrintDialog::Offer> offer = product.window->printOffer(what);
        REQUIRE(offer);
        core::Result<core::PrintPlan> plan = ui::PrintDialog::planFor(choice, offer.value());
        REQUIRE(plan);
        const core::Status started = product.window->printDocument(what);
        INFO((started ? std::string() : std::string(started.error().messageKey.data())));
        REQUIRE(started);
        waitUntil([&] { return !product.window->isPrinting(); });
        REQUIRE(product.window->lastPrintOutcome().has_value());
        CHECK_FALSE(product.window->lastPrintOutcome()->failed);
        CHECK(product.window->lastPrintOutcome()->sidesDone == static_cast<int>(plan.value().sides.size()));
        return std::make_pair(plan.value(), sheetsOf(choice.outputFile, kDpi));
    };
    int tabs = product.window->documentCount();
    const auto [nonePlan, none] = printed(core::PrintComments::None, QStringLiteral("none.pdf"));
    const auto [shownPlan, shown] = printed(core::PrintComments::AsPrinted, QStringLiteral("shown.pdf"));
    CHECK(static_cast<int>(none.size()) == pages);
    CHECK(static_cast<int>(shown.size()) == pages);
    // Every page of comments-many carries a comment that prints: with them, each sheet differs from without.
    for (int p = 0; p < pages; ++p) {
        INFO("page " << p + 1);
        CHECK(none[static_cast<std::size_t>(p)] != shown[static_cast<std::size_t>(p)]);
    }

    // WITH THE SUMMARY AFTER, in the layout the setting names: the document's sheets as printed with comments, then the
    // summary's, each with something on it -- and no tab opened.
    for (const core::SummaryLayout layout : {core::SummaryLayout::CommentsOnly, core::SummaryLayout::Connectors}) {
        INFO(core::summaryLayoutName(layout));
        product.root->services().settings.set(core::keys::commenting::summaryLayout, layout);
        core::Result<ui::MainWindow::SummaryMade> summary = product.window->summaryOf(document, layout, false);
        REQUIRE(summary);
        const int sheets = static_cast<int>(summary.value().plan.report.sheets.size());
        core::Result<ui::PrintDialog::Offer> offer = product.window->printOffer(document);
        REQUIRE(offer);
        CHECK(static_cast<int>(offer.value().summarySheets.size()) == sheets);
        const auto [plan, after] = printed(core::PrintComments::Summary, QStringLiteral("after-%1.pdf").arg(static_cast<int>(layout)));
        CHECK(plan.documentPages == pages);
        CHECK(plan.appendedPages == sheets);
        REQUIRE(static_cast<int>(after.size()) == pages + sheets);
        for (int p = 0; p < pages; ++p) CHECK(after[static_cast<std::size_t>(p)] == shown[static_cast<std::size_t>(p)]);
        for (int s = 0; s < sheets; ++s) {
            INFO("summary sheet " << s + 1);
            CHECK(inkOf(after[static_cast<std::size_t>(pages + s)]) > 200);
        }
        CHECK(product.window->documentCount() == tabs);
        // ... and they ARE the summary's sheets: the same summary made into a tab of its own (`comment.summarize`) and
        // printed as printed gives the same sheets, pixel for pixel. (Differing from the document's pages was not enough:
        // T17's planted P11, the source's pages drawn at the summary's places, differed from them too and stayed green.)
        ui::MainWindow::setSummaryAnswerForTesting(asDocument(layout));
        product.window->activateDocument(0);   // the source in front -- the summary is of the document in front
        REQUIRE(product.window->currentDocument() == document);
        product.root->services().actions.dispatch(ActionId::CommentSummarize, core::KeyContext::Viewer);
        product.settle();
        ui::DocumentWindow* made = product.window->currentDocument();
        REQUIRE(made != nullptr);
        REQUIRE(made != document);
        REQUIRE(made->pageCount() == sheets);
        const auto [ownPlan, own] = printed(core::PrintComments::AsPrinted, QStringLiteral("own-%1.pdf").arg(static_cast<int>(layout)), made);
        REQUIRE(static_cast<int>(own.size()) == sheets);
        for (int s = 0; s < sheets; ++s) {
            INFO("summary sheet " << s + 1);
            CHECK(after[static_cast<std::size_t>(pages + s)] == own[static_cast<std::size_t>(s)]);
        }
        ui::MainWindow::setSummaryAnswerForTesting(std::nullopt, std::nullopt);
        ++tabs;
    }
    // Two-sided, reversed and two copies: the summary's sheets move with the rest.
    {
        ui::PrintDialog::Choice choice;
        choice.outputFile = QDir(product.scratch.path()).filePath(QStringLiteral("reversed.pdf"));
        choice.outputDpi = kDpi;
        choice.comments = core::PrintComments::Summary;
        choice.spec.reversed = true;
        choice.spec.copies = 2;
        core::Result<ui::PrintDialog::Offer> offer = product.window->printOffer(document);
        REQUIRE(offer);
        core::Result<core::PrintPlan> plan = ui::PrintDialog::planFor(choice, offer.value());
        REQUIRE(plan);
        CHECK(plan.value().sides.size() == 2 * (static_cast<std::size_t>(pages) + offer.value().summarySheets.size()));
        // Reversed: the summary's last sheet first.
        REQUIRE(!plan.value().sides.front().placements.empty());
        CHECK(plan.value().sides.front().placements.front().page == pages + static_cast<int>(offer.value().summarySheets.size()) - 1);
    }
}

// Stage 8 guide I-66 (`Deferred-Work.md` DW-7) -- A-162's window half: the pages with no listed comment placed when the
// person says so, the answer written back to `commenting/summaryAllPages`, and a print with the summary after drawing it so.
// comments-many's every page carries comments; the pane's status filter lists the three Ana Lima accepted, on pages 1, 6
// and 11, so the other twelve are pages with no listed comment.
TEST_CASE("summary through the window: every page when asked, written back, and printed so", "[summaryproduct][A-162][S8-I-66]")
{
    Answers reset;
    Product product;
    product.open("export/comments-many.pdf");
    ui::DocumentWindow* source = product.document();
    REQUIRE(source->pageCount() == 15);
    ui::CommentsPane* pane = product.window->commentsPane();
    REQUIRE(pane != nullptr);
    pane->setStatusFilter({QStringLiteral("Accepted")});
    REQUIRE(source->journal()->document().annotations().query(pane->filter(), pane->sortKey()).size() == 3);
    core::Settings& settings = product.root->services().settings;
    // The default since the user's decision 2026-12-27: every page (D8-29 as amended).
    REQUIRE(settings.get(core::keys::commenting::summaryAllPages));

    const auto summarize = [&](const ui::CommentSummaryDialog::Choice& choice) {
        product.window->activateDocument(0);
        product.settle();
        REQUIRE(product.window->currentDocument() == source);
        ui::MainWindow::setSummaryAnswerForTesting(choice);
        product.root->services().actions.dispatch(ActionId::CommentSummarize, core::KeyContext::Viewer);
        product.settle();
        REQUIRE(product.window->lastSummary().has_value());
        CHECK(product.window->lastSummary()->comments == 3);
        return product.window->lastSummary()->sheets;
    };
    // THE CONTROL: not asked, the three pages.
    CHECK(summarize(asDocument(core::SummaryLayout::PagesNumbered, false)) == 3);
    CHECK_FALSE(settings.get(core::keys::commenting::summaryAllPages));
    // Asked: every page, a sheet each, and the answer written back.
    CHECK(summarize(asDocument(core::SummaryLayout::PagesNumbered, true)) == 15);
    CHECK(settings.get(core::keys::commenting::summaryAllPages));
    ui::DocumentWindow* made = product.window->currentDocument();
    REQUIRE(made != source);
    CHECK(made->pageCount() == 15);

    // A CSV asks nothing about pages: the setting is left as it was.
    ui::CommentSummaryDialog::Choice csv;
    csv.csv = true;
    csv.allPages = false;
    csv.path = QDir(product.scratch.path()).filePath(QStringLiteral("accepted.csv"));
    summarize(csv);
    CHECK(settings.get(core::keys::commenting::summaryAllPages));

    // PRINTED WITH THE SUMMARY AFTER: the offer's sheets follow the setting, as `comment.summarize` makes them.
    product.window->activateDocument(0);
    product.settle();
    settings.set(core::keys::commenting::summaryLayout, core::SummaryLayout::Separate);
    for (const bool allPages : {false, true}) {
        INFO("every page " << allPages);
        settings.set(core::keys::commenting::summaryAllPages, allPages);
        core::Result<ui::MainWindow::SummaryMade> summary = product.window->summaryOf(source, core::SummaryLayout::Separate, allPages);
        REQUIRE(summary);
        const std::size_t sheets = summary.value().plan.report.sheets.size();
        core::Result<ui::PrintDialog::Offer> offer = product.window->printOffer(source);
        REQUIRE(offer);
        CHECK(offer.value().summarySheets.size() == sheets);
        // Separate: each listed page and its list -- and, asked, one sheet for each of the twelve others.
        CHECK(sheets == (allPages ? 6U + 12U : 6U));
    }
}
