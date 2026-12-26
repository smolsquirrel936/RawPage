// ui/shell/MainWindowPrint -- `file.print` (`Ctrl+P`). Stage 8 T13 (`Stage8-SaveExport-Plan.md` D8-24, D8-25, Q5; guide
// A-77 ... A-80, A-82, M-07). A translation unit of `MainWindow` for `MainWindowPages.cpp`'s reason.
//
// A PRINT IS NOT A COMMAND (D8-1): it changes nothing in the document. It is not journalled and has no undo; what it sent
// is said, and a cancel says how far it had got -- and that nothing was sent, the printer's job aborted.
//
// THE ORDER:
//   1. PRINT NOT ALLOWED refuses it, by key, before anything is asked (D8-25) -- the runner asks again. Low quality only
//      caps the resolution at 150 dpi, which the dialog says.
//   2. The dialog (`PrintDialog`), opened on the printers `platform::IPrinting` lists and on `commenting/printComments`,
//      which it then writes back; or a case's answer (`setPrintAnswerForTesting`) -- with nobody to ask and no answer the
//      action is disabled (convention 16).
//   3. THE PLAN is `PrintDialog::planFor` -- the one function the preview drew -- refused there by key.
//   4. The printer: by name, the whole paper its page (`setFullPage`), the plan's orientation, two-sided as the plan says,
//      grey or colour, the tray, ONE copy (the plan holds the copies, D8-24). A case's answer may name a PDF FILE instead
//      -- Qt's PDF engine, written where the case says: the way the print path is read back offscreen (guide A-77). It is
//      never offered to a person, and `layer-lint`'s filesystem-write rule cannot see it (Qt writes the file).
//   5. `ui/print/PagePrinter`: every side, page and band on the `Background` lane, a non-modal progress window whose
//      Cancel aborts the job within a band. The document closed takes the print with it.
//
// WITH THE SUMMARY AFTER (Stage 8 T17, D8-29; `commenting/printComments` = `summary`): the offer carries the comments
// summary's sheets as `commenting/summaryLayout` lays them out (`MainWindow::summaryOf`), so the plan -- and its preview --
// places them after the chosen pages, two-sided and copied with them. When the person prints, the summary is MADE from the
// document as it stands and opened in no tab (`openBytes`), the printer draws the appended pages from it, and it is closed
// when the print lets go. No tab is opened (guide A-98). A summary whose sheets are not the offer's refuses the print.

#include "ui/shell/MainWindow.h"

#include "core/Log.h"
#include "core/cmd/ActionRegistry.h"
#include "core/cmd/CommandJournal.h"
#include "core/doc/Document.h"
#include "core/doc/Page.h"
#include "core/doc/PageTree.h"
#include "core/doc/Permissions.h"
#include "core/settings/Settings.h"
#include "platform/platform.h"
#include "ui/dialogs/PrintDialog.h"
#include "ui/print/PagePrinter.h"
#include "ui/shell/Catalog.h"
#include "ui/shell/DocumentWindow.h"
#include "ui/shell/StatusBar.h"
#include "ui/viewer/PageView.h"
#include "ui/viewer/ViewportController.h"

#include <QDir>
#include <QFileInfo>
#include <QGuiApplication>
#include <QPageLayout>
#include <QPageSize>
#include <QPointer>
#include <QPrinter>
#include <QProgressDialog>

namespace rawpage::ui {

using core::ActionId;
using core::KeyContext;
using core::LogSubsystem;

namespace {

std::optional<PrintDialog::Choice>& printAnswer()
{
    static std::optional<PrintDialog::Choice> held;
    return held;
}

// A driver's bin number as Qt names it. 1 ... 15 are the bins every driver shares; a driver's own (256 and up) is Qt's
// CUSTOM source, which its Windows engine takes as the first such bin the driver lists -- a second custom tray cannot be
// chosen through Qt's public interface, and the job then goes to the first.
std::optional<QPrinter::PaperSource> paperSourceOf(int tray)
{
    switch (tray) {
    case 1: return QPrinter::OnlyOne;
    case 2: return QPrinter::Lower;
    case 3: return QPrinter::Middle;
    case 4: return QPrinter::Manual;
    case 5: return QPrinter::Envelope;
    case 6: return QPrinter::EnvelopeManual;
    case 7: return QPrinter::Auto;
    case 8: return QPrinter::Tractor;
    case 9: return QPrinter::SmallFormat;
    case 10: return QPrinter::LargeFormat;
    case 11: return QPrinter::LargeCapacity;
    case 14: return QPrinter::Cassette;
    case 15: return QPrinter::FormSource;
    default: break;
    }
    if (tray >= 256) return QPrinter::CustomSource;
    return std::nullopt;
}

QString stemOf(const DocumentWindow& document)
{
    const QFileInfo source(document.path().isEmpty() ? document.suggestedSavePath() : document.path());
    const QString base = source.completeBaseName();
    return base.isEmpty() ? catalog::translate(catalog::key::DocumentUntitled) : base;
}

} // namespace

void MainWindow::setPrintAnswerForTesting(std::optional<PrintDialog::Choice> choice)
{
    printAnswer() = std::move(choice);
}

// UNTIL THE OUTCOME IS TOLD, not until the runner stops: the runner lets go a pump turn before its `done` is delivered, and
// the job is released only there -- so nothing that waits on this reads the last print's outcome as this one's.
bool MainWindow::isPrinting() const
{
    return printJob_ != nullptr;
}

void MainWindow::cancelPrint()
{
    if (printJob_) printJob_->runner().cancel();
}

core::Result<PrintDialog::Offer> MainWindow::printOffer(DocumentWindow* document) const
{
    if (!document || !document->handle().isValid())
        return core::Error{core::ErrorCode::Unavailable, QLatin1String("error.command.noSink"), QString()};
    const core::PageTree* model = document->journal() ? &document->journal()->document().pages() : services_.backend.pages(document->handle());
    if (model == nullptr || model->count() <= 0) return core::Error{core::ErrorCode::Unavailable, QLatin1String("error.command.noSink"), QString()};
    PrintDialog::Offer offer;
    if (services_.platform.printing) {
        core::Result<std::vector<platform::PrinterInfo>> listed = services_.platform.printing->printers();
        if (listed) offer.printers = std::move(listed).value();
    }
    for (int page = 0; page < model->count(); ++page) offer.document.shown.push_back(model->at(page) ? model->at(page)->displaySize() : core::PdfSize{});
    offer.document.current = document->view() ? std::clamp(document->view()->controller().currentPage(), 0, model->count() - 1) : 0;
    offer.document.selected = selectedPagesOf(*document);
    offer.comments = services_.settings.get(core::keys::commenting::printComments);
    // S8 T17: the summary's sheets, where the pane lists anything to summarize.
    if (core::Result<SummaryMade> summary = summaryOf(document, services_.settings.get(core::keys::commenting::summaryLayout),
                                                         services_.settings.get(core::keys::commenting::summaryAllPages)); summary)
        for (const core::ReportSheet& sheet : summary.value().plan.report.sheets) offer.summarySheets.push_back(sheet.size);
    if (const core::Permissions* permissions = services_.backend.permissions(document->handle()); permissions != nullptr)
        offer.dpiCap = std::min(offer.dpiCap, permissions->printDpiCap());
    offer.backend = &services_.backend;
    offer.scheduler = &services_.renderScheduler;
    offer.handle = document->handle();
    offer.model = model;
    offer.revision = document->revision();
    return offer;
}

core::Status MainWindow::printDocument(DocumentWindow* document)
{
    const auto refuse = [this](const core::Error& error) {
        RAWPAGE_LOG_WARNING(LogSubsystem::Ui) << "print: refused --" << error.messageKey << error.context;
        tellCopyFailed(catalog::translate(catalog::key::PrintingRefused).arg(catalog::translateError(QString(error.messageKey), error.context)), error);
        return core::Status(error);
    };
    if (!document || !document->handle().isValid() || document->pageCount() <= 0)
        return refuse(core::Error{core::ErrorCode::Unavailable, QLatin1String("error.command.noSink"), QString()});
    if (isPrinting()) return refuse(core::Error{core::ErrorCode::Unavailable, QLatin1String("error.print.busy"), QString()});
    // 1. D8-25, before anything is asked.
    if (const core::Permissions* permissions = services_.backend.permissions(document->handle()); permissions != nullptr)
        if (core::Status allowed = permissions->mayPrint(); !allowed) return refuse(allowed.error());

    // 2. What to print, on what.
    core::Result<PrintDialog::Offer> offered = printOffer(document);
    if (!offered) return refuse(offered.error());
    const PrintDialog::Offer offer = std::move(offered).value();
    const core::PageTree* model = offer.model;
    QPointer<DocumentWindow> tab(document);
    std::optional<PrintDialog::Choice> choice = printAnswer();
    core::Result<core::PrintPlan> plan = core::Error{core::ErrorCode::Unavailable, QLatin1String("error.print.cancelled"), QString()};
    if (choice) {
        plan = PrintDialog::planFor(*choice, offer);
    } else {
        if (!PrintDialog::canAsk()) return refuse(core::Error{core::ErrorCode::Unavailable, QLatin1String("error.revert.nobodyToAsk"), QString()});
        PrintDialog dialog(offer, this);
        if (dialog.exec() != QDialog::Accepted || !tab) return core::Error{core::ErrorCode::Cancelled, QLatin1String("error.print.cancelled"), QString()};
        choice = dialog.choice();
        plan = dialog.plan();
    }
    services_.settings.set(core::keys::commenting::printComments, choice->comments);
    // 3. The plan the preview drew.
    if (!plan) return refuse(plan.error());

    // 4. The printer.
    auto printer = std::make_unique<QPrinter>(QPrinter::HighResolution);
    const QString where = choice->outputFile.isEmpty() ? choice->printer : QDir::toNativeSeparators(choice->outputFile);
    if (!choice->outputFile.isEmpty()) {
        printer->setOutputFormat(QPrinter::PdfFormat);
        printer->setOutputFileName(choice->outputFile);
        printer->setResolution(plan.value().dpi);
        printer->setPageSize(QPageSize(QSizeF(choice->outputPaper.width, choice->outputPaper.height), QPageSize::Point));
    } else {
        printer->setPrinterName(choice->printer);
        if (!printer->isValid()) return refuse(core::Error{core::ErrorCode::Unavailable, QLatin1String("error.print.noPrinter"), choice->printer});
        if (const std::optional<QPrinter::PaperSource> source = choice->tray > 0 ? paperSourceOf(choice->tray) : std::nullopt) printer->setPaperSource(*source);
    }
    printer->setFullPage(true);
    printer->setPageMargins(QMarginsF(0, 0, 0, 0), QPageLayout::Point);
    printer->setPageOrientation(plan.value().landscape ? QPageLayout::Landscape : QPageLayout::Portrait);
    printer->setDuplex(plan.value().duplex == core::DuplexFlip::LongEdge    ? QPrinter::DuplexLongSide
                       : plan.value().duplex == core::DuplexFlip::ShortEdge ? QPrinter::DuplexShortSide
                                                                            : QPrinter::DuplexNone);
    printer->setColorMode(choice->grey ? QPrinter::GrayScale : QPrinter::Color);
    printer->setCopyCount(1);
    printer->setDocName(stemOf(*document));

    // 4b. S8 T17: THE SUMMARY the plan appends, made now and opened in no tab -- its sheets must be the ones offered.
    if (printSummary_.isValid()) {
        (void)services_.backend.close(printSummary_);
        printSummary_ = {};
    }
    std::optional<PagePrinter::Appendix> appendix;
    if (plan.value().appendedPages > 0) {
        core::Result<SummaryMade> summary = summaryOf(document, services_.settings.get(core::keys::commenting::summaryLayout),
                                                         services_.settings.get(core::keys::commenting::summaryAllPages));
        if (!summary) return refuse(summary.error());
        if (summary.value().plan.report.sheets.size() != static_cast<std::size_t>(plan.value().appendedPages))
            return refuse(core::Error{core::ErrorCode::Unavailable, QLatin1String("error.print.documentChanged"), QString()});
        core::Result<std::unique_ptr<core::AssemblySource>> source = services_.backend.assemblySource(document->handle());
        if (!source) return refuse(source.error());
        core::Result<core::ReportDocument> report = source.value()->report(summary.value().plan.report);
        if (!report) return refuse(report.error());
        core::Result<core::DocumentHandle> opened = services_.backend.openBytes(report.value().bytes, catalog::translate(catalog::key::DocumentUntitled),
                                                                                core::PasswordCallback{}, core::BytesOrigin::Assembly);
        if (!opened) return refuse(opened.error());
        printSummary_ = opened.value();
        const core::PageTree* pages = services_.backend.pages(printSummary_);
        if (pages == nullptr || pages->count() != plan.value().appendedPages) {
            (void)services_.backend.close(printSummary_);
            printSummary_ = {};
            return refuse(core::Error{core::ErrorCode::Unavailable, QLatin1String("error.print.documentChanged"), QString()});
        }
        appendix = PagePrinter::Appendix{printSummary_, pages, core::Revision::initial()};
        RAWPAGE_LOG_INFO(LogSubsystem::Ui) << "print: the comments summary after --" << static_cast<int>(summary.value().content.items.size()) << "comment(s) on"
                                           << pages->count() << "sheet(s), handle" << static_cast<int>(printSummary_.id);
    }

    // 5. The run.
    printJob_.reset();
    printJob_ = std::make_unique<PrinterJob>(services_.backend, services_.renderScheduler, std::move(printer), plan.value().dpi);
    PagePrinter::Options options;
    options.flags = PagePrinter::flagsFor(choice->comments != core::PrintComments::None, choice->grey);
    options.appendix = appendix;
    QPointer<MainWindow> self(this);
    const int sides = static_cast<int>(plan.value().sides.size());
    const core::Status started = printJob_->runner().start(
        document->handle(), *model, document->revision(), plan.value(), options, printJob_->sheets(),
        [self](int done, int total) {
            if (!self) return;
            if (auto* window = qobject_cast<QProgressDialog*>(self->printProgress_.data())) {
                window->setMaximum(total);
                window->setValue(done);
            }
            if (self->status_) self->status_->setMessage(catalog::translate(catalog::key::PrintingWorking).arg(done).arg(total));
        },
        [self, where](PrintOutcome outcome) {
            if (!self) return;
            if (self->printProgress_) self->printProgress_->close();
            if (outcome.failed)
                self->tellCopyFailed(catalog::translate(catalog::key::PrintingStopped)
                                         .arg(outcome.sidesDone)
                                         .arg(catalog::translateError(QString(outcome.failed->messageKey), outcome.failed->context)),
                                     *outcome.failed);
            else if (outcome.cancelled) {
                if (self->status_) self->status_->setMessage(catalog::translate(catalog::key::PrintingCancelled).arg(outcome.sidesDone));
            } else
                self->tellCopyDone(catalog::translate(catalog::key::PrintingDone).arg(outcome.sidesDone).arg(where));
            self->lastPrintOutcome_ = std::move(outcome);
            // The printer let go: the job is spooled, or aborted. Called through the pump, so the runner may go -- and the
            // summary it drew from with it (S8 T17).
            self->printJob_.reset();
            if (self->printSummary_.isValid()) {
                (void)self->services_.backend.close(self->printSummary_);
                self->printSummary_ = {};
            }
        });
    if (!started) {
        printJob_.reset();
        if (printSummary_.isValid()) {
            (void)services_.backend.close(printSummary_);
            printSummary_ = {};
        }
        return refuse(started.error());
    }
    RAWPAGE_LOG_INFO(LogSubsystem::Ui) << "print:" << sides << "side(s) to" << where;
    // The document closed takes the print with it: its pages would never all be drawn.
    const core::DocumentHandle handle = document->handle();
    connect(document, &QObject::destroyed, this, [this, handle] {
        if (printJob_ && printJob_->runner().isRunning() && printJob_->runner().runningFor() == handle) printJob_->runner().cancel();
    }, Qt::SingleShotConnection);
    // Non-modal, as the export's: the person reads on while it prints, and Cancel stops it within a band.
    auto* window = new QProgressDialog(catalog::translate(catalog::key::PrintingTitle), catalog::translate(catalog::key::OptimizeCancel), 0, std::max(1, sides), this);
    window->setObjectName(QStringLiteral("printProgress"));
    window->setWindowTitle(catalog::translate(catalog::key::PrintingTitle));
    window->setWindowModality(Qt::NonModal);
    window->setMinimumDuration(0);
    window->setAutoClose(false);
    window->setAutoReset(false);
    window->setAttribute(Qt::WA_DeleteOnClose);
    connect(window, &QProgressDialog::canceled, this, &MainWindow::cancelPrint);
    printProgress_ = window;
    window->setValue(0);
    return {};
}

void MainWindow::registerPrintActions()
{
    if (services_.actions.isRegistered(ActionId::FilePrint)) return;
    const auto current = []() -> DocumentWindow* {
        MainWindow* window = activeShell();
        return window ? window->currentDocument() : nullptr;
    };
    core::ActionRegistry::Registration print;
    print.handler = [current](KeyContext) {
        if (DocumentWindow* document = current()) (void)activeShell()->printDocument(document);
    };
    // DISABLED WITH NOBODY TO ASK (convention 16), and while this window prints. A document that forbids printing is
    // REFUSED BY KEY when asked, not disabled: the person is told why (D8-25).
    print.enable = [current] {
        const MainWindow* window = activeShell();
        const DocumentWindow* document = current();
        return document != nullptr && document->pageCount() > 0 && (PrintDialog::canAsk() || printAnswer().has_value())
               && !(window && window->isPrinting());
    };
    print.unavailableKey = "shell.tooltip.needsDocument";
    if (const core::Result<void> r = services_.actions.register_(ActionId::FilePrint, std::move(print)); !r) {
        RAWPAGE_LOG_ERROR(LogSubsystem::Ui) << "file.print registration refused --" << r.error().messageKey;
    }
}

} // namespace rawpage::ui
