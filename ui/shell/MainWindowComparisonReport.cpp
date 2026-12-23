// ui/shell/MainWindowComparisonReport -- `compare.showReport`: the open comparison as a NEW document, a summary of every
// difference or the annotated report. Stage 8 T18 (`Stage8-SaveExport-Plan.md` D8-30; guide A-99, A-100, M-10). A translation
// unit of `MainWindow` for `MainWindowSummary.cpp`'s reason: one feature's registration and handler in one place.
//
// A REPORT IS NOT A COMMAND (D7-5's rule for every new document): it changes neither compared document -- the comparison
// holds handles of its own, opened for it, with no journal (D5-18) -- so nothing is journalled and nothing is undone.
//
// THE ORDER:
//   1. WHAT IS IN IT is the comparison window's result, in the order its Differences pane lists it
//      (`ComparisonView::differences`), each row worded by the pane's own functions (`DifferencesPane::kindText`,
//      `pagesText`, `wordsText`, `countsText`) -- the report says what the window said.
//   2. The dialog (`ComparisonReportDialog`): the summary, or the annotated report; or a case's answer
//      (`setComparisonReportAnswerForTesting`) -- with nobody to ask and no answer, the action is disabled (convention 16).
//   3. `core::text::planComparisonReport` lays it out: the summary on `documents/defaultPageSize`'s paper in the CJK forms
//      the newer side's view draws in, then -- annotated -- every page of the newer document with each difference marked.
//   4. The NEWER document's snapshot (`IDocumentBackend::assemblySource` of the comparison's own handle: its bytes as
//      opened) draws it (`AssemblySource::report`, `pdf/ops/ReportBuilder`), annotations and links written as RawPage
//      writes its own; the bytes open as an untitled tab a Save As keeps (`BytesOrigin::Assembly`), proposing
//      `<newer> - comparison.pdf` beside the newer file. The main window is brought forward, where the tab is.
//
// `compare.showReport` has no chord (`Features.md` §8 binds none) and no ribbon control: it is a button on the comparison
// window's bar, made here by the window's `ActionFactory` (D1-7) when a comparison opens.

#include "ui/shell/MainWindow.h"

#include "core/Log.h"
#include "core/cmd/ActionRegistry.h"
#include "core/doc/Attachments.h"
#include "core/doc/Page.h"
#include "core/doc/PageTree.h"
#include "core/doc/PaperSize.h"
#include "core/settings/Settings.h"
#include "ui/dialogs/ComparisonReportDialog.h"
#include "ui/panes/DifferencesPane.h"
#include "ui/shell/Catalog.h"
#include "ui/shell/DocumentWindow.h"
#include "ui/shell/StatusBar.h"
#include "ui/viewer/ComparisonView.h"
#include "ui/viewer/PageView.h"

#include <QDateTime>
#include <QDir>
#include <QFileInfo>

namespace rawpage::ui {

using core::ActionId;
using core::KeyContext;
using core::LogSubsystem;
using core::text::CompareSide;
using core::text::ComparisonReportKind;

namespace {

std::optional<ComparisonReportKind>& reportAnswer()
{
    static std::optional<ComparisonReportKind> held;
    return held;
}

std::vector<core::text::ComparisonReportPage> pagesOf(const core::PageTree* tree)
{
    std::vector<core::text::ComparisonReportPage> out;
    if (tree == nullptr) return out;
    for (int at = 0; at < tree->count(); ++at) {
        const core::Page* page = tree->at(at);
        out.push_back(core::text::ComparisonReportPage{page ? page->cropBox() : core::PdfRect{}, static_cast<int>(tree->rotation(at))});
    }
    return out;
}

} // namespace

void MainWindow::setComparisonReportAnswerForTesting(std::optional<ComparisonReportKind> kind)
{
    reportAnswer() = kind;
}

core::Status MainWindow::showComparisonReport(ComparisonView* comparison, ComparisonReportKind kind)
{
    const auto refuse = [this](const core::Error& error) {
        RAWPAGE_LOG_WARNING(LogSubsystem::Ui) << "comparison report: refused --" << error.messageKey << error.context;
        if (status_)
            status_->setMessage(
                catalog::translate(catalog::key::CompareReportRefused).arg(catalog::translateError(QString(error.messageKey), error.context)));
        return core::Status(error);
    };
    if (comparison == nullptr || !comparison->isFinished() || comparison->result() == nullptr)
        return refuse(core::Error{core::ErrorCode::Unavailable, QLatin1String("error.command.noSink"), QString()});

    const QString olderPath = comparison->path(CompareSide::Base);
    const QString newerPath = comparison->path(CompareSide::Revised);
    const std::vector<core::text::Difference>& differences = comparison->differences();

    core::text::ComparisonReportWords words;
    words.title = catalog::translate(catalog::key::CompareReportHeading).arg(QFileInfo(olderPath).fileName(), QFileInfo(newerPath).fileName());
    words.older = catalog::translate(catalog::key::CompareReportOlder);
    words.newer = catalog::translate(catalog::key::CompareReportNewer);
    words.row = catalog::translate(catalog::key::CompareReportRow);
    words.more = catalog::translate(catalog::key::CompareReportMore);
    words.undrawable = catalog::translate(catalog::key::SummaryUndrawable);
    words.author = catalog::translate(catalog::key::CompareReportAuthor);
    words.counts = &DifferencesPane::countsText;
    words.kind = &DifferencesPane::kindText;
    words.pages = &DifferencesPane::pagesText;
    words.words = &DifferencesPane::wordsText;

    core::text::ComparisonReportOptions options;
    options.kind = kind;
    options.paper = core::paperSizePoints(services_.settings.get(core::keys::documents::defaultPageSize));
    if (const PageView* view = comparison->view(CompareSide::Revised)) options.han = view->hanPreference();
    options.olderPath = olderPath;
    options.newerPath = newerPath;
    options.utcNow = QDateTime::currentSecsSinceEpoch();

    const std::vector<core::text::ComparisonReportPage> older = pagesOf(services_.backend.pages(comparison->handle(CompareSide::Base)));
    const std::vector<core::text::ComparisonReportPage> newer = pagesOf(services_.backend.pages(comparison->handle(CompareSide::Revised)));
    auto plan = core::text::planComparisonReport(differences, comparison->result()->pages, older, newer, options, words);
    if (!plan) return refuse(plan.error());

    // DRAWN FROM THE NEWER DOCUMENT AS THE COMPARISON OPENED IT -- its own handle, no tab's.
    core::Result<std::unique_ptr<core::AssemblySource>> source = services_.backend.assemblySource(comparison->handle(CompareSide::Revised));
    if (!source) return refuse(source.error());
    core::Result<core::ReportDocument> report = source.value()->report(plan.value().report);
    if (!report) return refuse(report.error());

    const QFileInfo newerFile(newerPath);
    const QString stem = newerFile.completeBaseName().isEmpty() ? catalog::translate(catalog::key::DocumentUntitled) : newerFile.completeBaseName();
    const QString name = catalog::translate(kind == ComparisonReportKind::Annotated ? catalog::key::CompareReportSuggestedName
                                                                                     : catalog::key::CompareReportSummaryName)
                             .arg(stem);
    const QString suggested = newerFile.absoluteDir().filePath(core::safeFileName(name) + QLatin1String(".pdf"));
    core::Result<core::DocumentHandle> opened = services_.backend.openBytes(report.value().bytes, catalog::translate(catalog::key::DocumentUntitled),
                                                                            core::PasswordCallback{}, core::BytesOrigin::Assembly);
    if (!opened) return refuse(opened.error());
    adoptDocument(new DocumentWindow(services_, opened.value(), DocumentWindow::Assembled{suggested}));
    updateDocumentChrome();

    const core::text::ComparisonReportPlan& made = plan.value();
    lastComparisonReport_ = ComparisonReportOutcome{static_cast<int>(differences.size()), report.value().pageCount, made.summarySheets,
                                                    report.value().annotationsWritten, report.value().linksWritten, made.undrawable,
                                                    opened.value()};
    QString told = catalog::translate(catalog::key::CompareReportDone).arg(static_cast<int>(differences.size())).arg(report.value().pageCount);
    if (made.undrawable > 0) told += QLatin1Char(' ') + catalog::translate(catalog::key::SummaryUndrawnTold).arg(made.undrawable);
    if (status_) status_->setMessage(told);
    // THE TAB IS IN THIS WINDOW, behind the comparison's: brought forward so the person sees what was made.
    raise();
    activateWindow();
    RAWPAGE_LOG_INFO(LogSubsystem::Ui) << "comparison report:" << (kind == ComparisonReportKind::Annotated ? "annotated" : "summary")
                                       << static_cast<int>(differences.size()) << "difference(s)," << report.value().pageCount << "sheet(s),"
                                       << report.value().annotationsWritten << "annotation(s)," << report.value().linksWritten << "link(s),"
                                       << made.undrawable << "character(s) as code points; opened untitled as handle"
                                       << static_cast<int>(opened.value().id);
    return {};
}

void MainWindow::registerComparisonReportActions()
{
    if (services_.actions.isRegistered(ActionId::CompareShowReport)) return;
    core::ActionRegistry::Registration show;
    show.handler = [](KeyContext) {
        MainWindow* window = activeShell();
        ComparisonView* comparison = window ? window->comparison() : nullptr;
        if (comparison == nullptr || !comparison->isFinished()) return;
        std::optional<ComparisonReportKind> kind = reportAnswer();
        if (!kind) {
            ComparisonReportDialog dialog(static_cast<int>(comparison->differences().size()), comparison);
            if (dialog.exec() != QDialog::Accepted) return;
            kind = dialog.choice();
        }
        // The window may have gone while the dialog was open.
        window = activeShell();
        comparison = window ? window->comparison() : nullptr;
        if (comparison != nullptr) (void)window->showComparisonReport(comparison, *kind);
    };
    // A comparison that has FINISHED -- a report of a run in progress would be a report of nothing yet -- and somebody to
    // ask (convention 16). No differences is a report too: it says so.
    show.enable = [] {
        MainWindow* window = activeShell();
        const ComparisonView* comparison = window ? window->comparison() : nullptr;
        return comparison != nullptr && comparison->isFinished() && comparison->result() != nullptr
               && (ComparisonReportDialog::canAsk() || reportAnswer().has_value());
    };
    show.unavailableKey = "shell.tooltip.needsDocument";
    if (const core::Result<void> r = services_.actions.register_(ActionId::CompareShowReport, std::move(show)); !r) {
        RAWPAGE_LOG_ERROR(LogSubsystem::Ui) << "compare.showReport registration refused --" << r.error().messageKey;
    }
}

} // namespace rawpage::ui
