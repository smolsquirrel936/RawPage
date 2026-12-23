// tst_comparisonreportproduct -- Stage 8 T18 (`Stage8-SaveExport-Plan.md` D8-30): `compare.showReport` through the
// comparison window, on the composition's engine. Guide case A-100 (`Stage8-SaveExport-Testing-Guide.md` §5.20).
//
// What the window adds to `core::text::planComparisonReport` and `AssemblySource::report`, each graded here: the button
// on the comparison's bar, disabled while the run is unfinished and where nobody can be asked (convention 16); the report
// opened as an UNTITLED tab whose Save As proposes `<newer> - comparison.pdf` beside the newer file; its comments listed by
// Stage 6's pane under the author *RawPage comparison*, one per difference; and neither compared document changed -- both
// files byte-identical and unmoved in time, both tabs with nothing to undo and nothing to save.
//
// WHAT IT DOES NOT COVER (convention 19): the dialog a person sees -- offscreen nobody is asked, so every case answers with
// `setComparisonReportAnswerForTesting` (the dialog's two choices are graded on their widget below, not through `exec`);
// whether every change is in the report and where -- `render.comparison report ...` (A-99); what the report looks like (M-10).

#include <catch2/catch_test_macros.hpp>

#include "app/CompositionRoot.h"
#include "core/cmd/ActionRegistry.h"
#include "core/cmd/CommandJournal.h"
#include "core/doc/Document.h"
#include "core/render/RenderScheduler.h"
#include "core/settings/Settings.h"
#include "tests/render/TextOracle.h"
#include "ui/dialogs/ComparisonReportDialog.h"
#include "ui/panes/CommentsPane.h"
#include "ui/shell/ActionToolButton.h"
#include "ui/shell/Catalog.h"
#include "ui/shell/DocumentWindow.h"
#include "ui/shell/MainWindow.h"
#include "ui/viewer/ComparisonView.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QRadioButton>
#include <QToolButton>
#include <QTemporaryDir>

#include <memory>

using namespace rawpage;
using core::ActionId;
using core::text::ComparisonReportKind;
using core::text::CompareSensitivity;
using core::text::CompareSide;

namespace {

struct Answer {
    ~Answer() { ui::MainWindow::setComparisonReportAnswerForTesting(std::nullopt); }
};

struct Product {
    QTemporaryDir                         scratch;
    std::unique_ptr<app::CompositionRoot> root;
    std::unique_ptr<ui::MainWindow>       window;

    Product()
    {
        REQUIRE(scratch.isValid());
        app::CompositionRoot::Options options;
        options.settingsPath = QDir(scratch.path()).filePath(QStringLiteral("settings.ini"));
        options.sessionPath = QDir(scratch.path()).filePath(QStringLiteral("session.json"));
        options.recoveryRoot = QDir(scratch.path()).filePath(QStringLiteral("recovery"));
        root = std::make_unique<app::CompositionRoot>(std::move(options));
        window = std::make_unique<ui::MainWindow>(root->services());
        window->resize(1200, 900);
        window->show();
        QCoreApplication::processEvents();
    }
    ~Product()
    {
        if (ui::ComparisonView* comparison = window->comparison()) delete comparison;
        window.reset();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        QCoreApplication::processEvents();
        root.reset();
    }
    QString copy(const char* relative) const
    {
        const QString source = test_oracle::corpusPath(relative);
        const QString target = QDir(scratch.path()).filePath(QFileInfo(source).fileName());
        QFile::remove(target);
        REQUIRE(QFile::copy(source, target));
        QFile::setPermissions(target, QFile::ReadOwner | QFile::WriteOwner);
        return QFileInfo(target).absoluteFilePath();
    }
    void pump(int ms = 40) const
    {
        QCoreApplication::processEvents(QEventLoop::AllEvents, ms);
        root->services().renderScheduler.waitForIdle(ms);
        QCoreApplication::processEvents(QEventLoop::AllEvents, ms);
    }
    ui::ComparisonView& compare(const QString& older, const QString& newer, CompareSensitivity sensitivity)
    {
        ui::CompareDialog::Choice choice;
        choice.olderPath = older;
        choice.newerPath = newer;
        choice.options.sensitivity = sensitivity;
        const core::Result<ui::ComparisonView*> opened = window->compareDocuments(choice);
        REQUIRE(opened);
        return *opened.value();
    }
    void finish(ui::ComparisonView& comparison) const
    {
        QElapsedTimer timer;
        timer.start();
        while (!comparison.isFinished() && timer.elapsed() < 60000) pump();
        REQUIRE(comparison.isFinished());
        for (int round = 0; round < 4; ++round) pump();
    }
};

QByteArray sha256Of(const QString& path)
{
    QFile file(path);
    REQUIRE(file.open(QIODevice::ReadOnly));
    return QCryptographicHash::hash(file.readAll(), QCryptographicHash::Sha256).toHex();
}

} // namespace

TEST_CASE("comparison report through the window: an untitled tab of our comments and neither file changed",
          "[comparisonreportproduct][A-100]")
{
    Answer reset;
    ui::MainWindow::setComparisonReportAnswerForTesting(std::nullopt);
    Product product;
    core::ActionRegistry& actions = product.root->services().actions;
    const QString older = product.copy("compare/report-v1.pdf");
    const QString newer = product.copy("compare/report-v2.pdf");
    const QByteArray olderHash = sha256Of(older);
    const QByteArray newerHash = sha256Of(newer);
    const QDateTime olderTime = QFileInfo(older).lastModified();
    const QDateTime newerTime = QFileInfo(newer).lastModified();

    // BOTH OPEN IN TABS FIRST, so there are two journals a report could reach if anything did.
    product.window->openFiles({older, newer});
    REQUIRE(product.window->documentCount() == 2);
    for (int round = 0; round < 6; ++round) product.pump();
    CHECK_FALSE(actions.isEnabled(ActionId::CompareShowReport));   // no comparison

    ui::ComparisonView& comparison = product.compare(older, newer, CompareSensitivity::Appearance);
    // THE BUTTON ON THE COMPARISON'S BAR, showing the action (convention 23).
    auto* button = comparison.findChild<QToolButton*>(QStringLiteral("comparisonShowReport"));
    REQUIRE(button != nullptr);
    product.finish(comparison);
    REQUIRE(comparison.result() != nullptr);
    const int differences = static_cast<int>(comparison.differences().size());
    REQUIRE(differences > 0);
    // Finished, but offscreen and unanswered: nobody to ask, so disabled (convention 16) -- the button, re-asked on
    // `finished`, with it.
    CHECK_FALSE(actions.isEnabled(ActionId::CompareShowReport));
    CHECK_FALSE(button->isEnabled());
    ui::MainWindow::setComparisonReportAnswerForTesting(ComparisonReportKind::Annotated);
    REQUIRE(actions.isEnabled(ActionId::CompareShowReport));

    actions.dispatch(ActionId::CompareShowReport, core::KeyContext::Viewer);
    for (int round = 0; round < 6; ++round) product.pump();
    REQUIRE(product.window->lastComparisonReport().has_value());
    const ui::MainWindow::ComparisonReportOutcome made = *product.window->lastComparisonReport();
    CHECK(made.differences == differences);
    CHECK(made.annotations == differences);
    CHECK(made.links == differences);
    CHECK(made.sheets == made.summarySheets + product.root->services().backend.pages(comparison.handle(CompareSide::Revised))->count());

    // AN UNTITLED TAB (D7-5): no file behind it, dirty from the start, Save As proposing `report-v2 - comparison.pdf`
    // beside the newer file.
    REQUIRE(product.window->documentCount() == 3);
    ui::DocumentWindow* report = product.window->currentDocument();
    REQUIRE(report != nullptr);
    CHECK(report->handle() == made.handle);
    CHECK(report->path().isEmpty());
    CHECK(report->isDirty());
    CHECK(report->pageCount() == made.sheets);
    CHECK(QFileInfo(report->suggestedSavePath()).absolutePath() == QFileInfo(newer).absolutePath());
    CHECK(QFileInfo(report->suggestedSavePath()).fileName()
          == ui::catalog::translate(ui::catalog::key::CompareReportSuggestedName).arg(QStringLiteral("report-v2")) + QStringLiteral(".pdf"));

    // ITS COMMENTS, AS STAGE 6'S PANE LISTS THEM, grouped by author: one group ours, one comment per difference. The pane
    // lists a LINK as it lists one in any document (a link is a comment underneath, Stage 7 D7-12), so the summary's row
    // links are listed too, in a group of their own with no author -- exactly the links and nothing else.
    ui::CommentsPane* pane = product.window->commentsPane();
    REQUIRE(pane != nullptr);
    REQUIRE(pane->store() == &report->journal()->document().annotations());
    pane->setGroupKey(core::AnnotationStore::GroupKey::Author);
    product.pump();
    CHECK(pane->listedCount() == 2 * differences);
    const core::AnnotationStore& comments = *pane->store();
    const auto groups = comments.grouped(pane->filter(), core::AnnotationStore::GroupKey::Author, pane->sortKey());
    int ours = 0, links = 0, other = 0;
    for (const auto& group : groups)
        for (const std::size_t item : group.items) {
            const core::Annotation& a = comments.at(item);
            if (a.subtype == core::AnnotationSubtype::Link) {
                CHECK(a.author.isEmpty());
                ++links;
            } else if (group.key == ui::catalog::translate(ui::catalog::key::CompareReportAuthor) && a.author == QStringLiteral("RawPage comparison")) {
                ++ours;
            } else {
                ++other;
            }
        }
    CHECK(ours == differences);
    CHECK(links == differences);
    CHECK(other == 0);
    CHECK(groups.size() == 2);

    // THE SUMMARY ON ITS OWN: no comments, only the summary's sheets.
    ui::MainWindow::setComparisonReportAnswerForTesting(ComparisonReportKind::Summary);
    product.window->activateDocument(0);   // the comparison is the window's, whatever tab is current
    actions.dispatch(ActionId::CompareShowReport, core::KeyContext::Viewer);
    for (int round = 0; round < 6; ++round) product.pump();
    REQUIRE(product.window->documentCount() == 4);
    CHECK(product.window->lastComparisonReport()->annotations == 0);
    CHECK(product.window->lastComparisonReport()->links == differences);
    CHECK(product.window->lastComparisonReport()->sheets == product.window->lastComparisonReport()->summarySheets);
    CHECK(product.window->currentDocument()->journal()->document().annotations().size() == static_cast<std::size_t>(differences));

    comparison.close();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    for (int round = 0; round < 4; ++round) product.pump();
    CHECK_FALSE(actions.isEnabled(ActionId::CompareShowReport));

    // NEITHER COMPARED DOCUMENT CHANGED: nothing to undo, nothing to save, both files byte-identical and unmoved in time.
    for (int index = 0; index < 2; ++index) {
        ui::DocumentWindow* document = product.window->documentAt(index);
        REQUIRE(document != nullptr);
        CHECK_FALSE(document->journal()->canUndo());
        CHECK_FALSE(document->isDirty());
    }
    CHECK(sha256Of(older) == olderHash);
    CHECK(sha256Of(newer) == newerHash);
    CHECK(QFileInfo(older).lastModified() == olderTime);
    CHECK(QFileInfo(newer).lastModified() == newerTime);
}

TEST_CASE("comparison report through the window: disabled until the run finishes", "[comparisonreportproduct][A-100]")
{
    Answer reset;
    Product product;
    core::ActionRegistry& actions = product.root->services().actions;
    ui::MainWindow::setComparisonReportAnswerForTesting(ComparisonReportKind::Annotated);
    const QString older = product.copy("compare/base.pdf");
    const QString newer = product.copy("compare/word-inserted.pdf");
    ui::ComparisonView& comparison = product.compare(older, newer, CompareSensitivity::TextOnly);
    // Asked AT ONCE, before the run's thread can have finished a page: a report of a run in progress would be a report of
    // nothing yet.
    if (!comparison.isFinished()) CHECK_FALSE(actions.isEnabled(ActionId::CompareShowReport));
    product.finish(comparison);
    CHECK(actions.isEnabled(ActionId::CompareShowReport));
    auto* button = comparison.findChild<QToolButton*>(QStringLiteral("comparisonShowReport"));
    REQUIRE(button != nullptr);
    CHECK(button->isEnabled());   // re-asked on `finished`, with nothing else refreshing it

    // A RE-RUN keeps the last result until it finishes (a changed setting compares again, `ComparisonView::onSettingsChanged`):
    // while it runs, the report of the OLD result is not offered -- the button with it, re-asked on the status the run sets.
    const auto& sensitivity = core::keys::documents::compareSensitivity;
    product.root->services().settings.set(sensitivity, product.root->services().settings.get(sensitivity) == CompareSensitivity::TextOnly
                                                           ? CompareSensitivity::TextAndLayout
                                                           : CompareSensitivity::TextOnly);
    REQUIRE_FALSE(comparison.isFinished());
    REQUIRE(comparison.result() != nullptr);   // the old one, still held
    CHECK_FALSE(actions.isEnabled(ActionId::CompareShowReport));
    CHECK_FALSE(button->isEnabled());
    product.finish(comparison);
    CHECK(actions.isEnabled(ActionId::CompareShowReport));
    CHECK(button->isEnabled());
}

TEST_CASE("comparison report dialog offers the two documents, the annotated one first", "[comparisonreportproduct][A-100]")
{
    ui::ComparisonReportDialog dialog(7);
    auto* annotated = dialog.findChild<QRadioButton*>(QStringLiteral("comparisonReportAnnotated"));
    auto* summary = dialog.findChild<QRadioButton*>(QStringLiteral("comparisonReportSummary"));
    REQUIRE(annotated != nullptr);
    REQUIRE(summary != nullptr);
    CHECK(annotated->isChecked());
    CHECK(dialog.choice() == ComparisonReportKind::Annotated);
    summary->setChecked(true);
    CHECK(dialog.choice() == ComparisonReportKind::Summary);
    CHECK_FALSE(ui::ComparisonReportDialog::canAsk());   // offscreen
}
