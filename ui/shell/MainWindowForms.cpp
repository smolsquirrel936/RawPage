// ui/shell/MainWindowForms -- filling a form, from the shell. Stage 9 T6 (`Stage9-Forms-Plan.md` Q2, Q7, D9-9 … D9-12).
//
// THE *FORMS -- FILL* COMMANDS ARE THE PANE'S, REACHED THROUGH THE REGISTRY (convention 14): each handler resolves the
// window in front and the pane whose field has the keyboard (`DocumentWindow::formPane`) when it runs, and calls that
// pane -- so `Enter` from `ShortcutBinder`, a remapped chord and the tool finder are one path. Each is enabled exactly
// while a field has the keyboard, which is exactly while the context is *Forms -- Fill* (D9-9): there is no state in
// which a Fill chord is pressed and finds its command disabled.
//
// `form.highlightFields` is the one setting among them: `forms/highlightFields` turned over, every tab repainted
// through the settings subscription (`DocumentWindow::applyFormSettings`). It is reachable from the page (`Ctrl+Alt+G`,
// a Viewer row since T6, Q7 (a)) and from the form's message bar.
//
// THE FIELDS PANE (navigation) lists the model's fields; a row activated gives the field the keyboard on the page in
// front, its page brought into view. THE MESSAGE BAR (D9-10) says a document has a form -- with *Highlight Fields* --
// or why its form cannot be filled (D9-2); `forms/showFormBar` off, a fillable form says nothing.

#include "ui/shell/MainWindow.h"

#include "app/Services.h"
#include "core/Log.h"
#include "core/cmd/ActionRegistry.h"
#include "core/cmd/CommandJournal.h"
#include "core/doc/Document.h"
#include "core/doc/FormModel.h"
#include "ui/panes/FieldsPane.h"
#include "ui/shell/Catalog.h"
#include "ui/shell/DocumentWindow.h"
#include "ui/shell/MessageBar.h"
#include "ui/shell/SidebarDock.h"
#include "ui/shell/StatusBar.h"
#include "ui/viewer/FormOverlay.h"
#include "ui/viewer/PageView.h"

namespace rawpage::ui {

using core::ActionId;
using core::KeyContext;
using core::LogSubsystem;

void MainWindow::updateFieldsPane(DocumentWindow* document)
{
    if (!fields_) return;
    const core::CommandJournal* journal = document != nullptr ? document->journal() : nullptr;
    fields_->setFields(journal != nullptr ? &journal->document().forms() : nullptr);
    if (document != nullptr) {
        if (const FormOverlay* forms = document->formOverlay(); forms != nullptr && forms->focusedField() != nullptr)
            fields_->selectField(forms->focusedField()->id);
    }
}

void MainWindow::focusFieldFromPane(const core::FieldId& id)
{
    DocumentWindow* document = currentDocument();
    PageView* pane = document != nullptr ? document->view() : nullptr;
    FormOverlay* forms = document != nullptr ? document->formOverlay() : nullptr;
    if (pane == nullptr || forms == nullptr) return;
    const std::optional<core::WidgetRef> ref = forms->firstWidgetOf(id);
    if (!ref) return;
    if (!pane->focusFormField(*ref, true)) {
        // NOT A STOP -- read-only, hidden, a signature, or a form that may not be filled: the page is still shown.
        const core::FormField& field = forms->forms()->fields()[ref->field];
        const core::FieldWidget& widget = field.widgets[ref->widget];
        if (widget.page >= 0 && widget.hasRect) pane->revealPageRect(widget.page, widget.rect);
        if (status_) status_->setMessage(catalog::translate(catalog::key::FormsStatusNotFillable).arg(field.name));
    }
}

void MainWindow::showFormBar(DocumentWindow* document)
{
    if (!messageBar_ || document == nullptr) return;
    const core::CommandJournal* journal = document->journal();
    if (journal == nullptr) return;
    const core::FormModel& forms = journal->document().forms();
    if (!forms.hasForm() || forms.fields().empty()) return;
    const core::Status status = forms.status();
    // A protected file's form is read-only for the reason its own banner already gives, and is not said twice.
    if (!status && status.error().messageKey == QLatin1String("error.edit.encrypted")) return;
    if (status && !services_.settings.get(core::keys::forms::showFormBar)) return;

    MessageBar::Message message;
    message.kind = MessageBar::Kind::HasForm;
    // Stage 9 T3 (D9-2): A FORM THAT CANNOT BE FILLED SAYS WHY -- its two readings disagree, or it was too large to
    // read whole -- whatever `forms/showFormBar` says: a form that will not take a click must say so.
    message.text = status ? catalog::translate(catalog::key::FormsBarFillable)
                          : catalog::translateError(QString(status.error().messageKey), status.error().context);
    message.actionLabel = catalog::translateAction(ActionId::FormHighlightFields);
    message.action = [this] { (void)services_.actions.dispatch(ActionId::FormHighlightFields, KeyContext::Global); };
    messageBar_->showMessage(std::move(message));
}

void MainWindow::showScriptBar(DocumentWindow* document)
{
    // Stage 9 T7 (D9-14): WHAT A FORM'S SCRIPT WAS REFUSED -- blocked, stopped, or not run -- with *Run Scripts Again*
    // while the document's scripts are paused. `javascript/warnBlockedScript` off, nothing is shown: the log has it.
    if (!messageBar_ || document == nullptr) return;
    if (document->scriptReport().isEmpty() || !services_.settings.get(core::keys::javascript::warnBlockedScript)) {
        messageBar_->dismiss(MessageBar::Kind::ScriptBlocked);
        return;
    }
    MessageBar::Message message;
    message.kind = MessageBar::Kind::ScriptBlocked;
    message.text = document->scriptReport();
    if (document->scriptsStopped()) {
        message.actionLabel = catalog::translate(catalog::key::FormsScriptRunAgain);
        // The window is resolved when the button is pressed, never captured (convention 14).
        message.action = [this] {
            if (DocumentWindow* front = currentDocument()) front->runScriptsAgain();
        };
    }
    messageBar_->showMessage(std::move(message));
}

void MainWindow::showCalculationBar(DocumentWindow* document)
{
    // Stage 9 T8 (D9-18): WHAT THE FORM'S CALCULATIONS DO WRONG, judged at open -- a cycle, a name the form lacks, a
    // calculation /CO never runs, a field run before one it reads (`forms/warnCalcOrder`, read by the window). Said
    // whatever `javascript/warnBlockedScript` says: it is the form's arithmetic, not a script refused.
    if (!messageBar_ || document == nullptr) return;
    if (document->calculationReport().isEmpty()) {
        messageBar_->dismiss(MessageBar::Kind::FormCalculation);
        return;
    }
    MessageBar::Message message;
    message.kind = MessageBar::Kind::FormCalculation;
    message.text = document->calculationReport();
    messageBar_->showMessage(std::move(message));
}

void MainWindow::registerFormActions()
{
    const auto registerOne = [this](ActionId id, std::function<void(KeyContext)> handler, std::function<bool()> enable,
                                    const char* unavailable, std::function<bool()> checked = {}) {
        if (services_.actions.isRegistered(id)) return;
        core::ActionRegistry::Registration registration;
        registration.handler = std::move(handler);
        registration.enable = std::move(enable);
        registration.checked = std::move(checked);
        if (unavailable != nullptr) registration.unavailableKey = unavailable;
        const core::Result<void> registered = services_.actions.register_(id, std::move(registration));
        if (!registered) {
            const std::string_view name = core::actionStringId(id);
            RAWPAGE_LOG_ERROR(LogSubsystem::Ui) << "form action registration refused for"
                                                << QString::fromUtf8(name.data(), static_cast<qsizetype>(name.size())) << "--"
                                                << registered.error().messageKey;
        }
    };
    // The pane whose field has the keyboard, in the window in front -- resolved at dispatch, never captured.
    const auto focusedPane = []() -> PageView* {
        MainWindow* window = activeShell();
        DocumentWindow* document = window != nullptr ? window->currentDocument() : nullptr;
        return document != nullptr ? document->formPane() : nullptr;
    };
    const auto hasFocus = [focusedPane] { return focusedPane() != nullptr; };
    const auto fillCommand = [&registerOne, focusedPane, hasFocus](ActionId id, bool (PageView::*call)()) {
        registerOne(id,
                    [focusedPane, call](KeyContext) {
                        if (PageView* pane = focusedPane()) (void)(pane->*call)();
                    },
                    hasFocus, "forms.tooltip.needsField");
    };

    // --- The *Forms -- Fill* table (Features.md §8) ---------------------------------------------------------------
    fillCommand(ActionId::FormCommitField, &PageView::formCommit);         // Enter
    fillCommand(ActionId::FormRevertField, &PageView::formRevert);         // Esc
    fillCommand(ActionId::FormBeginEdit, &PageView::formBeginEdit);        // F2
    fillCommand(ActionId::FormInsertNewLine, &PageView::formInsertNewLine);   // Ctrl+Enter
    fillCommand(ActionId::FormToggleFocused, &PageView::formToggleFocused);   // Space
    registerOne(ActionId::FormShowFieldTooltip,   // Ctrl+Shift+K
                [focusedPane](KeyContext) {
                    if (PageView* pane = focusedPane()) (void)pane->formShowTooltip();
                },
                hasFocus, "forms.tooltip.needsField");

    // --- form.highlightFields -- `Ctrl+Alt+G` (Viewer and Forms -- Fill), and the message bar's button ---------------
    registerOne(ActionId::FormHighlightFields,
                [](KeyContext) {
                    MainWindow* window = activeShell();
                    if (window == nullptr) return;
                    core::Settings& settings = window->services_.settings;
                    settings.set(core::keys::forms::highlightFields, !settings.get(core::keys::forms::highlightFields));
                },
                [] { return activeShell() != nullptr; }, nullptr,
                [] {
                    const MainWindow* window = activeShell();
                    return window != nullptr && window->services_.settings.get(core::keys::forms::highlightFields);
                });

    // --- pane.fields -- `Ctrl+Shift+I` (Features.md §8, Global) -----------------------------------------------------
    registerOne(ActionId::PaneFields,
                [](KeyContext) {
                    MainWindow* window = activeShell();
                    if (!window || !window->sidebar()) return;
                    window->sidebar()->setAutoHidden(false);
                    window->sidebar()->show();
                    window->sidebar()->showPane(ActionId::PaneFields);
                    if (QWidget* pane = window->sidebar()->paneWidget(ActionId::PaneFields)) pane->setFocus(Qt::OtherFocusReason);
                },
                {}, nullptr);
}

} // namespace rawpage::ui
