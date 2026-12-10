// ui/shell/MainWindowConformance -- `save.checkConformance`: the conformance report, its check off the UI thread, and a
// row that leads to its place. Stage 8 T10 (`Stage8-SaveExport-Plan.md` D8-18; guide A-64). A translation unit of
// `MainWindow` for `MainWindowPages.cpp`'s reason.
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
#include "ui/shell/DocumentWindow.h"
#include "ui/shell/StatusBar.h"
#include "ui/viewer/PageView.h"

#include <QPointer>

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

void MainWindow::registerConformanceActions()
{
    if (services_.actions.isRegistered(ActionId::SaveCheckConformance)) return;
    const auto current = []() -> DocumentWindow* {
        MainWindow* window = activeShell();
        return window ? window->currentDocument() : nullptr;
    };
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
