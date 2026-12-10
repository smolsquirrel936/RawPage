// ui/shell/MainWindowConformance -- `save.checkConformance`: the conformance report, its check off the UI thread, and a
// row that leads to its place. Stage 8 T10 (`Stage8-SaveExport-Plan.md` D8-18; guide A-64). And since Stage 8 T11,
// `save.conformance`: a CONFORMING COPY (D8-19, D8-12; guide A-65 ... A-69) -- `MainWindow::conformingCopy` says the
// order. A translation unit of `MainWindow` for `MainWindowPages.cpp`'s reason.
//
// A REPORT IS NOT A COMMAND (D8-1): nothing here changes the document or writes a file. The check reads the document as
// a save would write it NOW (`core::CopyRunner::check`), so it runs on the window's copy runner, one run at a time with
// a copy, and is refused by key while one runs.
//
// NOBODY TO ASK IS NO OBSTACLE: the report asks nothing and blocks nothing -- it is not modal -- so the action is
// enabled offscreen too (convention 16 disables what needs a user; this needs none), which is what lets the product
// case drive it (`tst_conformanceproduct`).

#include "ui/shell/MainWindow.h"

#include "core/Log.h"
#include "core/cmd/ActionRegistry.h"
#include "core/doc/CopyRunner.h"
#include "core/settings/Settings.h"
#include "ui/shell/Catalog.h"
#include "ui/dialogs/ConformanceCopyDialog.h"
#include "ui/shell/DocumentWindow.h"
#include "ui/shell/StatusBar.h"
#include "ui/viewer/PageView.h"

#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QGuiApplication>
#include <QMessageBox>
#include <QPointer>
#include <QProgressDialog>
#include <QPushButton>
#include <QStringList>

#include <utility>

namespace rawpage::ui {

using core::ActionId;
using core::KeyContext;
using core::LogSubsystem;

ConformanceReportDialog::Runner MainWindow::conformanceRunner(DocumentWindow* document)
{
    ConformanceReportDialog::Runner runner;
    QPointer<DocumentWindow> tab(document);
    QPointer<MainWindow> self(this);
    runner.check = [self, tab](ConformanceReportDialog::CheckDone done) -> core::Status {
        if (!self || !tab) return core::Error{core::ErrorCode::Unavailable, QLatin1String("error.save.notEditable"), QString()};
        auto told = [self, done = std::move(done)](core::Result<core::ConformanceReports> answer) {
            if (self && self->status_ && answer) {
                const core::ConformanceTarget target = self->services_.settings.get(core::keys::documents::conformanceTarget);
                if (const core::ConformanceReport* report = answer.value().of(target)) {
                    const std::string_view title = core::conformanceTargetTitle(target);
                    self->status_->setMessage(catalog::translate(catalog::key::ConformanceDone)
                                                  .arg(static_cast<qlonglong>(report->violations.size()))
                                                  .arg(QString::fromLatin1(title.data(), static_cast<qsizetype>(title.size()))));
                }
            }
            done(std::move(answer));
        };
        return self->copyRunner().check(tab->handle(), std::move(told));
    };
    runner.show = [tab](int page, std::optional<core::PdfRect> box) {
        if (!tab) return;
        PageView* view = tab->view();
        if (view == nullptr) return;
        if (box) view->revealPageRect(page, *box);
        else view->goToPage(page);
    };
    runner.chose = [self](core::ConformanceTarget target) {
        if (self) self->services_.settings.set(core::keys::documents::conformanceTarget, target);
    };
    return runner;
}

core::Status MainWindow::checkConformance(DocumentWindow* document)
{
    if (!document) return core::Error{core::ErrorCode::Unavailable, QLatin1String("error.save.notEditable"), QString()};
    if (isCopying()) return core::Error{core::ErrorCode::Unavailable, QLatin1String("error.rewrite.busy"), QString()};
    // One report per window: asked again, the old one goes and a new one checks the document now in front.
    if (conformanceReport_) conformanceReport_->close();
    const core::ConformanceTarget target = services_.settings.get(core::keys::documents::conformanceTarget);
    auto* dialog = new ConformanceReportDialog(target, conformanceRunner(document), this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    conformanceReport_ = dialog;
    dialog->show();
    RAWPAGE_LOG_INFO(LogSubsystem::Ui) << "conformance: report opened on"
                                       << QLatin1String(core::conformanceTargetName(target).data()) << "for" << document->title();
    return dialog->isChecking() ? core::Status{}
                                : core::Status(core::Error{core::ErrorCode::Unavailable, QLatin1String("error.rewrite.busy"), QString()});
}

// ---------------------------------------------------------------------------------------------
// Stage 8 T11: A CONFORMING COPY (D8-19, D8-12) -- `MainWindow.h` says the order.
// ---------------------------------------------------------------------------------------------
namespace {

std::optional<ConformanceCopyDialog::Choice>& choiceAnswer()
{
    static std::optional<ConformanceCopyDialog::Choice> answer;
    return answer;
}

std::optional<bool>& keepAnswer()
{
    static std::optional<bool> answer;
    return answer;
}

bool aPersonCanRead()
{
    return QGuiApplication::platformName() != QLatin1String("offscreen");
}

QString titleOf(core::ConformanceTarget target)
{
    const std::string_view title = core::conformanceTargetTitle(target);
    return QString::fromLatin1(title.data(), static_cast<qsizetype>(title.size()));
}

} // namespace

void MainWindow::setConformanceAnswerForTesting(std::optional<ConformanceCopyDialog::Choice> choice, std::optional<bool> keepUnclaimed)
{
    choiceAnswer() = choice;
    keepAnswer() = keepUnclaimed;
}

core::Status MainWindow::conformingCopy(DocumentWindow* document)
{
    if (!document) return core::Error{core::ErrorCode::Unavailable, QLatin1String("error.save.notEditable"), QString()};
    if (isCopying()) return core::Error{core::ErrorCode::Unavailable, QLatin1String("error.rewrite.busy"), QString()};
    std::optional<ConformanceCopyDialog::Choice> choice = choiceAnswer();
    QPointer<DocumentWindow> tab(document);
    if (!choice) {
        if (!ConformanceCopyDialog::canAsk())
            return core::Error{core::ErrorCode::Unavailable, QLatin1String("error.revert.nobodyToAsk"), QString()};
        ConformanceCopyDialog dialog(services_.settings.get(core::keys::documents::conformanceTarget), this);
        if (dialog.exec() != QDialog::Accepted || !tab)
            return core::Error{core::ErrorCode::Cancelled, QLatin1String("error.rewrite.cancelled"), QString()};
        choice = dialog.choice();
    }
    services_.settings.set(core::keys::documents::conformanceTarget, choice->target);

    // The file's name: `<name> (PDF-A-2b).pdf` beside the document, a slash being no character of a file's name.
    const QFileInfo source(document->path().isEmpty() ? document->suggestedSavePath() : document->path());
    const QString base = source.completeBaseName().isEmpty() ? catalog::translate(catalog::key::DocumentUntitled) : source.completeBaseName();
    const QString proposed = QDir(source.absolutePath())
                                 .filePath(catalog::translate(catalog::key::ConformanceCopyName)
                                               .arg(base, titleOf(choice->target).replace(QLatin1Char('/'), QLatin1Char('-')))
                                           + QLatin1String(".pdf"));
    std::optional<QString> path;
    if (hasSaveAsAnswer()) {
        path = answerSaveAs(proposed);
    } else if (aPersonCanRead()) {
        const QString chosen = QFileDialog::getSaveFileName(this, catalog::translate(catalog::key::ConformanceCopyTitle), proposed,
                                                            catalog::translate(catalog::key::SaveAsFilter));
        if (!chosen.isEmpty()) path = chosen;
    }
    if (!path) return core::Error{core::ErrorCode::Cancelled, QLatin1String("error.save.cancelled"), document->title()};

    core::RewriteOptions options;
    options.conformance.target = choice->target;
    options.conformance.flattenDpi = choice->dpi;
    options.linearize = services_.settings.get(core::keys::documents::linearizeOnSave);
    options.renumber = options.linearize;

    QPointer<MainWindow> self(this);
    auto progress = [self](int done, int total) {
        if (!self) return;
        if (auto* window = qobject_cast<QProgressDialog*>(self->copyProgress_.data())) {
            window->setMaximum(total);
            window->setValue(done);
        }
        if (self->status_) self->status_->setMessage(catalog::translate(catalog::key::ConformanceCopyWorking).arg(done).arg(total));
    };
    const QString target = *path;
    auto done = [self, tab, target, options](core::Result<core::CopyEstimate> made) {
        if (self) self->finishConformingCopy(tab, target, options, std::move(made));
    };
    if (const core::Status started = copyRunner().estimate(document->handle(), options, progress, done); !started) {
        if (status_) status_->setMessage(catalog::translate(catalog::key::ConformanceCopyRefused)
                                             .arg(catalog::translateError(QString(started.error().messageKey), started.error().context)));
        return started;
    }
    // Non-modal, as the optimizer's: its Cancel stops the copy at its next step, and nothing is written.
    auto* window = new QProgressDialog(catalog::translate(catalog::key::ConformanceCopyTitle), catalog::translate(catalog::key::OptimizeCancel),
                                       0, 4, this);
    window->setObjectName(QStringLiteral("conformanceProgress"));
    window->setWindowTitle(catalog::translate(catalog::key::ConformanceCopyTitle));
    window->setWindowModality(Qt::NonModal);
    window->setMinimumDuration(0);
    window->setAutoClose(false);
    window->setAutoReset(false);
    window->setAttribute(Qt::WA_DeleteOnClose);
    connect(window, &QProgressDialog::canceled, this, &MainWindow::cancelCopy);
    copyProgress_ = window;
    window->setValue(0);
    RAWPAGE_LOG_INFO(LogSubsystem::Ui) << "conformance: a copy to" << QLatin1String(core::conformanceTargetName(choice->target).data())
                                       << "at" << choice->dpi << "dpi for" << target;
    return core::Status{};
}

void MainWindow::finishConformingCopy(QPointer<DocumentWindow> tab, const QString& path, const core::RewriteOptions& options,
                                      core::Result<core::CopyEstimate> made)
{
    if (copyProgress_) {
        copyProgress_->close();
        copyProgress_ = nullptr;
    }
    if (!made) {
        RAWPAGE_LOG_WARNING(LogSubsystem::Ui) << "conformance: the copy was not made --" << made.error().messageKey << made.error().context;
        if (status_) status_->setMessage(catalog::translate(catalog::key::ConformanceCopyRefused)
                                             .arg(catalog::translateError(QString(made.error().messageKey), made.error().context)));
        return;
    }
    const core::RewriteReport& report = made.value().copy->report;
    lastConformanceReport_ = report;
    const core::ConformanceTarget target = options.conformance.target.value_or(core::ConformanceTarget::PdfA2b);
    if (!tab) return;
    if (report.claimed) {
        copyNote_ = catalog::translate(catalog::key::ConformanceCopyClaims).arg(titleOf(target));
        writeCopy(tab.data(), path, options, made.value());
        return;
    }

    // WHAT IS LEFT, each requirement by its words and its page.
    QStringList left;
    bool colour = false;
    long long count = 0;
    if (report.conformance) {
        for (const core::ConformanceViolation& violation : report.conformance->violations) {
            if (violation.rule == QLatin1String("identification")) continue;
            ++count;
            colour = colour || violation.rule == QLatin1String("colourNotCmyk") || violation.rule == QLatin1String("deviceColourMismatch");
            QString line = catalog::translate(violation.key).arg(violation.context);
            if (violation.page >= 0) line += QStringLiteral(" -- ") + catalog::translate(catalog::key::ConformanceColumnPage) + QLatin1Char(' ') + QString::number(violation.page + 1);
            left << line;
        }
        for (const auto& [rule, n] : report.conformance->omitted) count += n;
    }
    for (const QString& line : left) RAWPAGE_LOG_INFO(LogSubsystem::Ui) << "conformance: left --" << line;

    // A PDF/X copy with a colour to rewrite is REFUSED with the list (D8-19): nothing is offered to keep.
    if (colour && !core::isPdfA(target)) {
        const QString told = catalog::translate(catalog::key::ConformanceCopyColour).arg(titleOf(target));
        if (status_) status_->setMessage(told);
        if (aPersonCanRead()) {
            auto* box = new QMessageBox(QMessageBox::Warning, catalog::translate(catalog::key::ConformanceCopyTitle), told, QMessageBox::Ok, this);
            box->setObjectName(QStringLiteral("conformanceRefused"));
            box->setDetailedText(left.join(QLatin1Char('\n')));
            box->setAttribute(Qt::WA_DeleteOnClose);
            box->setWindowModality(Qt::NonModal);
            box->show();
        }
        return;
    }

    // KEPT AS AN ORDINARY PDF, or not: the person's to say.
    const QString question = catalog::translate(catalog::key::ConformanceCopyLeft).arg(titleOf(target)).arg(count);
    bool keep = false;
    if (keepAnswer()) {
        keep = *keepAnswer();
    } else if (aPersonCanRead()) {
        QMessageBox box(QMessageBox::Question, catalog::translate(catalog::key::ConformanceCopyTitle), question, QMessageBox::NoButton, this);
        box.setObjectName(QStringLiteral("conformanceLeft"));
        box.setDetailedText(left.join(QLatin1Char('\n')));
        QPushButton* keepButton = box.addButton(catalog::translate(catalog::key::ConformanceCopyKeep), QMessageBox::AcceptRole);
        box.addButton(catalog::translate(catalog::key::ConformanceCopyDiscard), QMessageBox::RejectRole);
        box.exec();
        keep = box.clickedButton() == keepButton;
    }
    if (!keep || !tab) {
        if (status_) status_->setMessage(catalog::translate(catalog::key::ConformanceCopyNotKept).arg(titleOf(target)));
        RAWPAGE_LOG_INFO(LogSubsystem::Ui) << "conformance: the unclaimed copy not kept";
        return;
    }
    copyNote_ = catalog::translate(catalog::key::ConformanceCopyOrdinary);
    writeCopy(tab.data(), path, options, made.value());
}

void MainWindow::registerConformanceActions()
{
    if (services_.actions.isRegistered(ActionId::SaveCheckConformance)) return;
    const auto current = []() -> DocumentWindow* {
        MainWindow* window = activeShell();
        return window ? window->currentDocument() : nullptr;
    };
    {
        core::ActionRegistry::Registration copy;
        copy.handler = [current](KeyContext) {
            if (DocumentWindow* document = current()) activeShell()->conformingCopy(document);
        };
        copy.enable = [current] {
            const MainWindow* window = activeShell();
            return current() != nullptr && (ConformanceCopyDialog::canAsk() || choiceAnswer().has_value()) && canAskSavePath()
                   && !(window && window->isCopying());
        };
        copy.unavailableKey = "shell.tooltip.copyUnavailable";
        if (const core::Result<void> r = services_.actions.register_(ActionId::SaveConformance, std::move(copy)); !r) {
            RAWPAGE_LOG_ERROR(LogSubsystem::Ui) << "save.conformance registration refused --" << r.error().messageKey;
        }
    }
    core::ActionRegistry::Registration check;
    check.handler = [current](KeyContext) {
        if (DocumentWindow* document = current()) activeShell()->checkConformance(document);
    };
    check.enable = [current] {
        const MainWindow* window = activeShell();
        return current() != nullptr && !(window && window->isCopying());
    };
    check.unavailableKey = "shell.tooltip.copyUnavailable";
    if (const core::Result<void> r = services_.actions.register_(ActionId::SaveCheckConformance, std::move(check)); !r) {
        RAWPAGE_LOG_ERROR(LogSubsystem::Ui) << "save.checkConformance registration refused --" << r.error().messageKey;
    }
}

} // namespace rawpage::ui
