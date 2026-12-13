// ui/shell/MainWindowOptimize -- `save.optimize` and `save.reduceSize`: the optimizer's dialog, the copy written off the UI
// thread, and the bar that offers the new file. Stage 8 T9 (`Stage8-SaveExport-Plan.md` D8-2, D8-17, §5.3; guide A-57 ...
// A-60, M-02, M-03). A translation unit of `MainWindow` for `MainWindowPages.cpp`'s reason.
//
// A COPY IS NOT A COMMAND AND THE TAB DOES NOT MOVE (D8-1, D8-2, Q1): both actions write a NEW file through
// `core::CopyRunner` and leave the tab on its own path, dirty state, undo history and journal. A bar then offers the new
// file (`MessageBar::Kind::CopyWritten`, window-scoped: it is news about an action, not a condition of the document).
//
// THE ESTIMATE IS THE RESULT (D8-17): the dialog's *Estimate* runs `CopyRunner::estimate` -- the copy made and verified
// in memory -- and *Save*, when the figure shown is of the options chosen, hands back that estimate, whose BYTES
// `CopyRunner::commit` writes. Otherwise -- no estimate, a stale one, or *Reduce Size*, which asks only for the file's
// name -- the copy is made as it is written (`CopyRunner::start`). Either way the copy is of the document as it stands,
// unsaved edits in it.
//
// WHO CAN ASK: the dialog needs a person (convention 16, `OptimizerDialog::canAsk`); both need somebody to name the file
// (`canAskSavePath`, which a case satisfies with `setSaveAsAnswerForTesting`). One copy at a time per window: both are
// disabled while one runs.

#include "ui/shell/MainWindow.h"

#include "core/Log.h"
#include "core/cmd/ActionRegistry.h"
#include "core/doc/CopyRunner.h"
#include "core/doc/OptimizeProfile.h"
#include "core/settings/Settings.h"
#include "ui/dialogs/OptimizerDialog.h"
#include "ui/shell/Catalog.h"
#include "ui/shell/DocumentWindow.h"
#include "ui/shell/MessageBar.h"
#include "ui/shell/StatusBar.h"

#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QGuiApplication>
#include <QLocale>
#include <QMessageBox>
#include <QPointer>
#include <QProgressDialog>
#include <QStringList>

#include <utility>

namespace rawpage::ui {

using core::ActionId;
using core::KeyContext;
using core::LogSubsystem;

namespace {

bool aPersonCanRead()
{
    return QGuiApplication::platformName() != QLatin1String("offscreen");
}

QString sizeText(qint64 bytes)
{
    return QLocale().formattedDataSize(bytes, 1, QLocale::DataSizeTraditionalFormat);
}

} // namespace

void MainWindow::tellCopyFailed(const QString& text, const core::Error& error)
{
    if (error.code == core::ErrorCode::Cancelled) {
        if (status_) status_->setMessage(text);   // the person's own cancel: said, not painted red
        return;
    }
    tellCopyFailed(text);
}

void MainWindow::tellCopyFailed(const QString& text)
{
    if (status_) status_->setMessage(text);
    if (messageBar_) messageBar_->showMessage({MessageBar::Kind::CopyFailed, text, {}, {}});
}

void MainWindow::tellCopyDone(const QString& text)
{
    if (status_) status_->setMessage(text);
    if (messageBar_) messageBar_->dismiss(MessageBar::Kind::CopyFailed);
}

core::CopyRunner& MainWindow::copyRunner()
{
    if (!copyRunner_) copyRunner_ = std::make_unique<core::CopyRunner>(services_.backend, services_.platform.durableFiles.get());
    return *copyRunner_;
}

bool MainWindow::isCopying() const
{
    return copyRunner_ && copyRunner_->isRunning();
}

std::vector<QString> MainWindow::pathsHeldByTabs() const
{
    std::vector<QString> held;
    for (MainWindow* window : shellWindows()) {
        for (int i = 0; i < window->documentCount(); ++i) {
            if (const DocumentWindow* document = window->documentAt(i); document && !document->path().isEmpty())
                held.push_back(document->path());
        }
    }
    return held;
}

OptimizerDialog::Runner MainWindow::optimizerRunner(DocumentWindow* document)
{
    OptimizerDialog::Runner runner;
    QPointer<DocumentWindow> tab(document);
    runner.audit = [this, tab](OptimizerDialog::AuditDone done) -> core::Status {
        if (!tab) return core::Error{core::ErrorCode::Unavailable, QLatin1String("error.save.notEditable"), QString()};
        return copyRunner().audit(tab->handle(), std::move(done));
    };
    runner.estimate = [this, tab](core::RewriteOptions options, OptimizerDialog::Progress progress,
                                  OptimizerDialog::EstimateDone done) -> core::Status {
        if (!tab) return core::Error{core::ErrorCode::Unavailable, QLatin1String("error.save.notEditable"), QString()};
        return copyRunner().estimate(tab->handle(), std::move(options), std::move(progress), std::move(done));
    };
    runner.cancel = [this] {
        if (copyRunner_) copyRunner_->cancel();
    };
    return runner;
}

QString MainWindow::proposedCopyPath(const DocumentWindow* document) const
{
    const QFileInfo source(document->path().isEmpty() ? document->suggestedSavePath() : document->path());
    const QString base = source.completeBaseName().isEmpty() ? catalog::translate(catalog::key::DocumentUntitled) : source.completeBaseName();
    return QDir(source.absolutePath()).filePath(catalog::translate(catalog::key::OptimizeSuggestedName).arg(base) + QLatin1String(".pdf"));
}

std::optional<QString> MainWindow::askCopyPath(const DocumentWindow* document)
{
    const QString proposed = proposedCopyPath(document);
    if (hasSaveAsAnswer()) return answerSaveAs(proposed);
    if (!aPersonCanRead()) return std::nullopt;
    const QString chosen = QFileDialog::getSaveFileName(this, catalog::translate(catalog::key::OptimizeSaveTitle), proposed,
                                                        catalog::translate(catalog::key::SaveAsFilter));
    if (chosen.isEmpty()) return std::nullopt;
    return chosen;
}

core::Status MainWindow::optimizeDocument(DocumentWindow* document)
{
    if (!document) return core::Error{core::ErrorCode::Unavailable, QLatin1String("error.save.notEditable"), QString()};
    if (!OptimizerDialog::canAsk()) return core::Error{core::ErrorCode::Unavailable, QLatin1String("error.revert.nobodyToAsk"), QString()};
    if (isCopying()) return core::Error{core::ErrorCode::Unavailable, QLatin1String("error.rewrite.busy"), QString()};
    OptimizerDialog dialog(services_.stamps, services_.settings.get(core::keys::documents::optimizeProfile),
                           services_.settings.get(core::keys::documents::targetPdfVersion),
                           services_.settings.get(core::keys::documents::linearizeOnSave), optimizerRunner(document), this);
    QPointer<DocumentWindow> tab(document);
    if (dialog.exec() != QDialog::Accepted || !tab) return core::Error{core::ErrorCode::Cancelled, QLatin1String("error.rewrite.cancelled"), QString()};
    return saveOptimizedCopy(tab, dialog.choice());
}

core::Status MainWindow::saveOptimizedCopy(DocumentWindow* document, const OptimizerDialog::Choice& choice)
{
    if (!document) return core::Error{core::ErrorCode::Unavailable, QLatin1String("error.save.notEditable"), QString()};
    const std::optional<QString> target = askCopyPath(document);
    if (!target) return core::Error{core::ErrorCode::Cancelled, QLatin1String("error.save.cancelled"), document->title()};
    const core::Status started = writeCopy(document, *target, choice.options, choice.estimate);
    if (started && !choice.profileSetting.isEmpty())
        services_.settings.set(core::keys::documents::optimizeProfile, choice.profileSetting);
    return started;
}

core::Status MainWindow::reduceSize(DocumentWindow* document)
{
    if (!document) return core::Error{core::ErrorCode::Unavailable, QLatin1String("error.save.notEditable"), QString()};
    if (isCopying()) return core::Error{core::ErrorCode::Unavailable, QLatin1String("error.rewrite.busy"), QString()};
    const QString setting = services_.settings.get(core::keys::documents::optimizeProfile);
    const core::ResolvedProfile resolved = core::resolveProfile(setting, services_.stamps);
    const core::RewriteOptions options = core::copyOptions(resolved.profile, services_.settings.get(core::keys::documents::targetPdfVersion),
                                                           services_.settings.get(core::keys::documents::linearizeOnSave));
    const std::optional<QString> target = askCopyPath(document);
    if (!target) return core::Error{core::ErrorCode::Cancelled, QLatin1String("error.save.cancelled"), document->title()};
    if (resolved.fellBack) {
        RAWPAGE_LOG_WARNING(LogSubsystem::Ui) << "reduce size: no profile named" << setting << "-- Standard used";
        copyNote_ = catalog::translate(catalog::key::OptimizeFellBack).arg(setting);
    }
    return writeCopy(document, *target, options, std::nullopt);
}

core::Status MainWindow::writeCopy(DocumentWindow* document, const QString& target, const core::RewriteOptions& options,
                                   const std::optional<core::CopyEstimate>& estimate)
{
    const auto refuse = [this](const core::Error& error) {
        RAWPAGE_LOG_WARNING(LogSubsystem::Ui) << "copy refused --" << error.messageKey << error.context;
        tellCopyFailed(catalog::translate(catalog::key::OptimizeRefused).arg(catalog::translateError(QString(error.messageKey), error.context)), error);
        copyNote_.clear();
        return core::Status(error);
    };
    core::CopyRequest request{target, pathsHeldByTabs(), options};
    const QString ownPath = document->path();
    const QString title = document->title();
    QPointer<MainWindow> self(this);
    auto progress = [self](int done, int total) {
        if (!self) return;
        if (auto* window = qobject_cast<QProgressDialog*>(self->copyProgress_.data())) {
            window->setMaximum(total);
            window->setValue(done);
        }
        if (self->status_) self->status_->setMessage(catalog::translate(catalog::key::OptimizeWorking).arg(done).arg(total));
    };
    auto done = [self, title](core::Result<core::CopiedDocument> copied) {
        if (self) self->finishCopy(std::move(copied), title);
    };
    const core::Status started = estimate ? copyRunner().commit(ownPath, std::move(request), *estimate, progress, done)
                                          : copyRunner().start(document->handle(), ownPath, std::move(request), progress, done);
    if (!started) return refuse(started.error());

    // Non-modal, as the merge's: `setValue` never spins an event loop of its own; its Cancel stops the copy at its next
    // step, and nothing is left (guide A-29).
    auto* window = new QProgressDialog(catalog::translate(catalog::key::OptimizeProgressTitle), catalog::translate(catalog::key::OptimizeCancel),
                                       0, 4, this);
    window->setObjectName(QStringLiteral("copyProgress"));
    window->setWindowTitle(catalog::translate(catalog::key::OptimizeTitle));
    window->setWindowModality(Qt::NonModal);
    window->setMinimumDuration(0);
    window->setAutoClose(false);
    window->setAutoReset(false);
    window->setAttribute(Qt::WA_DeleteOnClose);
    connect(window, &QProgressDialog::canceled, this, &MainWindow::cancelCopy);
    copyProgress_ = window;
    window->setValue(0);
    if (status_) status_->setMessage(catalog::translate(catalog::key::OptimizeWorking).arg(0).arg(4));
    RAWPAGE_LOG_INFO(LogSubsystem::Ui) << "copy:" << (estimate ? "the estimate of" : "made for") << target << "-- images"
                                       << options.optimize.images.enabled << "discard" << static_cast<int>(options.optimize.discard) << "linearized"
                                       << options.linearize << "version" << options.version;
    return {};
}

void MainWindow::cancelCopy()
{
    if (!isCopying()) return;
    RAWPAGE_LOG_INFO(LogSubsystem::Ui) << "copy: cancel asked";
    copyRunner_->cancel();
}

void MainWindow::finishCopy(core::Result<core::CopiedDocument> copied, const QString& title)
{
    if (copyProgress_) {
        copyProgress_->close();
        copyProgress_ = nullptr;
    }
    const QString note = std::exchange(copyNote_, QString());
    if (!copied) {
        RAWPAGE_LOG_WARNING(LogSubsystem::Ui) << "copy ended --" << copied.error().messageKey << copied.error().context;
        tellCopyFailed(catalog::translate(catalog::key::OptimizeRefused)
                           .arg(catalog::translateError(QString(copied.error().messageKey), copied.error().context)),
                       copied.error());
        return;
    }
    const core::CopiedDocument& made = copied.value();
    QString told = catalog::translate(catalog::key::OptimizeDone)
                       .arg(QFileInfo(made.path).fileName(), sizeText(made.report.bytes), title);
    if (!note.isEmpty()) told += QLatin1Char(' ') + note;
    tellCopyDone(told);
    lastCopyPath_ = made.path;

    // THE BAR OFFERS THE NEW FILE (D8-2): opened as any file is, in a tab of its own.
    if (messageBar_) {
        QPointer<MainWindow> self(this);
        const QString path = made.path;
        messageBar_->showMessage({MessageBar::Kind::CopyWritten, told, catalog::translate(catalog::key::OptimizeOpenCopy), [self, path] {
                                      if (!self) return;
                                      self->messageBar_->dismiss(MessageBar::Kind::CopyWritten);
                                      self->openFiles({path});
                                  }});
    }
    QStringList lines;
    for (const core::RewriteEntry& entry : made.report.entries) lines << catalog::translateError(entry.key, entry.context);
    for (const QString& line : lines) RAWPAGE_LOG_INFO(LogSubsystem::Ui) << "copy report:" << line;
    if (!lines.isEmpty() && aPersonCanRead()) {
        auto* box = new QMessageBox(QMessageBox::Information, catalog::translate(catalog::key::OptimizeReportTitle), told, QMessageBox::Ok, this);
        box->setObjectName(QStringLiteral("copyReport"));
        box->setDetailedText(lines.join(QLatin1Char('\n')));
        box->setAttribute(Qt::WA_DeleteOnClose);
        box->setWindowModality(Qt::NonModal);
        box->show();
    }
}

void MainWindow::registerOptimizeActions()
{
    if (services_.actions.isRegistered(ActionId::SaveOptimize)) return;
    const auto current = []() -> DocumentWindow* {
        MainWindow* window = activeShell();
        return window ? window->currentDocument() : nullptr;
    };
    {
        core::ActionRegistry::Registration optimize;
        optimize.handler = [current](KeyContext) {
            if (DocumentWindow* document = current()) activeShell()->optimizeDocument(document);
        };
        optimize.enable = [current] {
            const MainWindow* window = activeShell();
            return current() != nullptr && OptimizerDialog::canAsk() && canAskSavePath() && !(window && window->isCopying());
        };
        optimize.unavailableKey = "shell.tooltip.copyUnavailable";
        if (const core::Result<void> r = services_.actions.register_(ActionId::SaveOptimize, std::move(optimize)); !r) {
            RAWPAGE_LOG_ERROR(LogSubsystem::Ui) << "save.optimize registration refused --" << r.error().messageKey;
        }
    }
    {
        core::ActionRegistry::Registration reduce;
        reduce.handler = [current](KeyContext) {
            if (DocumentWindow* document = current()) activeShell()->reduceSize(document);
        };
        reduce.enable = [current] {
            const MainWindow* window = activeShell();
            return current() != nullptr && canAskSavePath() && !(window && window->isCopying());
        };
        reduce.unavailableKey = "shell.tooltip.copyUnavailable";
        if (const core::Result<void> r = services_.actions.register_(ActionId::SaveReduceSize, std::move(reduce)); !r) {
            RAWPAGE_LOG_ERROR(LogSubsystem::Ui) << "save.reduceSize registration refused --" << r.error().messageKey;
        }
    }
}

} // namespace rawpage::ui
