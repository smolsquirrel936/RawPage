// ui/shell/DocumentWindowActions -- a form's actions, from the window. Stage 9 T9 (`Stage9-Forms-Plan.md` D9-20, Q3; guide
// A-63 … A-67).
//
// WHAT RUNS WHEN (D9-20, guide A-65). Every trigger of a widget runs its action: the pointer entering and leaving it
// (`E`, `X`), the button going down on it (`D`) and coming up over it (`U`, then its activation `A`), the keyboard
// arriving and leaving (`Fo`, `Bl`). The overlay says each (`FormOverlay::widgetTriggered`, `focusChanged`); `Space` on a
// push button is its `U` and `A` (`FormOverlay::buttonPressed`).
//
// ONE STEP AT A TIME, IN ORDER (guide A-64). A trigger's action and its `/Next` chain are queued, steps of later triggers
// after them, and run one after another: a JavaScript step is posted to the script thread and the NEXT step waits for its
// answer to be taken (`dispatchScript`'s continuation), so a reset after a script resets what the script set, and a
// second trigger's steps never overtake the first's. Every other step is done at once, here or by `MainWindow`.
//
// WHAT EACH STEP DOES -- decided in `core/forms/FormActions`, done here:
//   * ResetForm and Hide -- ONE `SetFieldValuesCommand` each, through the overlay (D9-4): one undo step;
//   * JavaScript -- the trigger's event, in the sandbox (`DocumentScripts`); with no script thread, said and skipped;
//   * GoTo, GoToR, URI, SubmitForm, Named, and the kinds that are reported -- `formAction`, which `MainWindow` takes
//     (`MainWindowFormActions.cpp`): a destination followed, a web address asked about, a submit's data offered to save,
//     a menu command run, the rest said.
//
// THE OPEN ACTION (D9-20): a document whose `/OpenAction` begins with a ResetForm has it run when the window is built, as
// an undoable `SetFieldValuesCommand` -- after the document-level scripts are posted. Nothing to reset makes no command.

#include "ui/shell/DocumentWindow.h"

#include "core/Log.h"
#include "core/cmd/CommandJournal.h"
#include "core/cmd/commands/FormCommands.h"
#include "core/doc/Document.h"
#include "core/doc/FormModel.h"
#include "core/forms/FormActions.h"
#include "core/forms/ScriptThread.h"
#include "ui/shell/Catalog.h"
#include "ui/viewer/FormOverlay.h"

namespace rawpage::ui {

using core::LogSubsystem;
using core::forms::ActionKind;
using core::forms::ScriptEvent;

namespace {

// Acrobat's `event.name` for each trigger (Adobe's *JavaScript for Acrobat API Reference*, "Event type/name combinations").
QString eventNameOf(const QString& trigger)
{
    if (trigger == QLatin1String("E")) return QStringLiteral("Mouse Enter");
    if (trigger == QLatin1String("X")) return QStringLiteral("Mouse Exit");
    if (trigger == QLatin1String("D")) return QStringLiteral("Mouse Down");
    if (trigger == QLatin1String("Fo")) return QStringLiteral("Focus");
    if (trigger == QLatin1String("Bl")) return QStringLiteral("Blur");
    return QStringLiteral("Mouse Up");   // U and the activation A
}

} // namespace

void DocumentWindow::runWidgetTrigger(const core::WidgetRef& ref, const QString& trigger)
{
    if (journal_ == nullptr) return;
    const core::FormModel& forms = journal_->document().forms();
    if (ref.field >= forms.fields().size() || ref.widget >= forms.fields()[ref.field].widgets.size()) return;
    const core::FormField& field = forms.fields()[ref.field];
    const core::FieldActions& actions = field.widgets[ref.widget].actions;
    const auto action = actions.find(trigger);
    if (action == actions.end()) return;
    for (const core::FieldAction* step : core::forms::stepsOf(action->second)) {
        ActionStep queued;
        queued.action = *step;
        queued.action.next.clear();
        queued.ref = ref;
        queued.trigger = trigger;
        queued.where = field.name;
        actionQueue_.push_back(std::move(queued));
    }
    if (!actionRunning_) runNextAction();
}

void DocumentWindow::pressButton(const core::WidgetRef& ref)
{
    // `Space` on a push button (S9 T7): what a click's release runs -- its Mouse Up, then its activation.
    runWidgetTrigger(ref, QStringLiteral("U"));
    runWidgetTrigger(ref, QStringLiteral("A"));
}

void DocumentWindow::trackFormFocus()
{
    if (forms_ == nullptr) return;
    const std::optional<core::WidgetRef> now = forms_->focused();
    if (now == lastFocused_) return;
    const std::optional<core::WidgetRef> left = std::exchange(lastFocused_, now);
    if (left) runWidgetTrigger(*left, QStringLiteral("Bl"));
    if (now) runWidgetTrigger(*now, QStringLiteral("Fo"));
}

void DocumentWindow::runOpenAction()
{
    if (journal_ == nullptr || forms_ == nullptr) return;
    const core::FormModel& forms = journal_->document().forms();
    if (!forms.clearsOnOpen()) return;
    // The ResetForm alone: a script after it is a document-level script, posted already (D9-16); a destination is the
    // viewer's.
    ActionStep step;
    step.action = *forms.openAction();
    step.action.next.clear();
    step.trigger = QStringLiteral("OpenAction");
    step.where = title();
    actionQueue_.push_back(std::move(step));
    if (!actionRunning_) runNextAction();
}

core::Status DocumentWindow::resetForm(const QStringList& names, bool exclude)
{
    if (journal_ == nullptr || forms_ == nullptr)
        return core::Error{core::ErrorCode::Unavailable, QLatin1String("error.command.noSink"), QString()};
    const core::forms::ResetPlan plan = core::forms::resetChanges(journal_->document().forms(), names, exclude);
    for (const std::size_t unfit : plan.unfit) {
        RAWPAGE_LOG_INFO(LogSubsystem::Ui) << "reset: field" << journal_->document().forms().fields()[unfit].name
                                           << "kept -- its default value is not one it can hold";
    }
    if (plan.changes.empty()) return core::Status{};
    return forms_->commitScriptValues(plan.changes);
}

void DocumentWindow::runNextAction()
{
    while (!actionQueue_.empty() && journal_ != nullptr) {
        ActionStep step = std::move(actionQueue_.front());
        actionQueue_.pop_front();
        actionsRun_ << step.trigger + QLatin1Char(':') + step.action.type;
        const core::FormModel& forms = journal_->document().forms();
        switch (core::forms::kindOf(step.action)) {
        case ActionKind::Script: {
            if (scripts_ == nullptr) {
                RAWPAGE_LOG_INFO(LogSubsystem::Script) << "an action's script in" << title() << step.where << step.trigger
                                                       << "not run -- the document has no script runtime";
                continue;
            }
            const bool known = step.ref && step.ref->field < forms.fields().size();
            ScriptEvent event;
            event.name = eventNameOf(step.trigger);
            event.trigger = step.trigger;
            if (known) {
                event.target = step.ref->field;
                event.source = step.ref->field;
                event.value = forms.fields()[step.ref->field].value.first();
            } else {
                event.type = QStringLiteral("Doc");
                event.name = QStringLiteral("Open");
            }
            actionRunning_ = true;
            // The next step when this one's answer has been taken -- on this thread, the window still there.
            dispatchScript(std::move(event), step.action.script, step.where, [this](const core::forms::ScriptAnswer&) {
                actionRunning_ = false;
                runNextAction();
            });
            return;
        }
        case ActionKind::Reset:
            actionRunning_ = true;
            (void)resetForm(step.action.fields, (step.action.flags & core::forms::kFlagExclude) != 0);
            actionRunning_ = false;
            continue;
        case ActionKind::Hide: {
            std::vector<core::FieldValueChange> changes = core::forms::hideChanges(forms, step.action.fields, step.action.target.hide);
            if (!changes.empty() && forms_ != nullptr) (void)forms_->commitScriptValues(std::move(changes));
            continue;
        }
        case ActionKind::Follow:
        case ActionKind::Submit:
        case ActionKind::Named:
        case ActionKind::Reported:
            // Held as running while `MainWindow` takes it: a dialog it opens runs events, and a trigger they bring is
            // queued behind this step rather than run inside it.
            actionRunning_ = true;
            emit formAction(step.action, step.where);
            actionRunning_ = false;
            continue;
        }
    }
    if (actionQueue_.empty() && !actionRunning_) emit actionsDone();
}

} // namespace rawpage::ui
