// ui/shell/DocumentWindowScripts -- a document's form scripts, from the window. Stage 9 T7 (`Stage9-Forms-Plan.md` Q1,
// D9-13 … D9-16).
//
// THE UI THREAD NEVER RUNS A SCRIPT (D9-13, guide A-55). This file posts events to the document's runtime on the one
// script thread (`core::forms::DocumentScripts`) with a SNAPSHOT of the form (`ScriptForm::of`, taken here), and takes
// each answer back on this thread through the application object -- the answer names this window by a QPointer, so an
// answer that arrives after the window went is dropped, never applied to a journal that no longer exists.
//
// WHAT AN ANSWER DOES HERE. Its values -- every field the script set -- are ONE `SetFieldValuesCommand` through the
// overlay (D9-4); its other settable members (a colour, `display`, `readonly` …) are LOGGED AND NOT WRITTEN: the command
// carries values only, and a property written into the file is not built (T7's deviation, `Implementation-Plan.md` §4).
// What was BLOCKED (a member outside `core/forms/HostSurface.def`), STOPPED (past a budget: the document's scripts pause
// until *Run Scripts Again*) or NOT RUN (`javascript/enableFormScripts` off, and the script no declaration, D9-15) is
// said -- `scriptReported`, which `MainWindow` shows on the message bar under `javascript/warnBlockedScript`. The core
// has already logged each, whatever that setting says.
//
// `app.alert` IS A DIALOG IN THIS WINDOW (D9-13), opened without a nested event loop: the script waits on its own thread
// for the button, its budget paused, and this thread goes on painting. A window closed with one open answers Cancel.
//
// WHAT RUNS WHEN. At open: the document-level scripts, in name order, then a JavaScript /OpenAction (D9-16) -- posted
// before any field event, and the thread runs in order. A push button pressed: its widget's /AA /U, then its /A
// (`Mouse Up`).
//
// A COMMIT (T8, D9-17): the overlay hands it here when a script is concerned (`takeCommit`) and draws it pending. Commits
// go to the script thread ONE AT A TIME, in the order made, each over a snapshot taken when the one before it has been
// applied -- two quick commits must not both calculate from the values before either. The answer is ONE
// `SetFieldValuesCommand` of the committed field and every field its cascade changed, each with its format script's
// text, so one undo takes it all back; or, refused, nothing, and the refusal's words in a box.
//
// A KEYSTROKE (T8): offered before the editor takes it. A keystroke script that is a DECLARATION -- one AF call with
// literal arguments, `AFNumber_Keystroke(2, …)`, nine in ten -- is answered HERE, at once, natively (`FieldScript::native`,
// D9-15's path, no engine), so a refused character never appears; this is not a script run on the UI thread, which
// never happens (D9-13). Any other keystroke script is posted, the character taken meanwhile, and taken back if the
// script refuses it.
//
// THE CALCULATIONS JUDGED (T8, D9-18) once, at open, from the graph of what each reads: a cycle, a name the form lacks,
// a calculation /CO never runs -- and with `forms/warnCalcOrder` a field run before one it reads -- on the message bar
// (`calculationReport`) and in the log.

#include "ui/shell/DocumentWindow.h"

#include "core/Log.h"
#include "core/cmd/CommandJournal.h"
#include "core/cmd/commands/FormCommands.h"
#include "core/doc/Document.h"
#include "core/doc/FormModel.h"
#include "core/forms/Calculation.h"
#include "core/forms/ScriptThread.h"
#include "core/settings/Settings.h"
#include "ui/shell/Catalog.h"
#include "ui/viewer/FormOverlay.h"

#include <QAbstractButton>
#include <QCoreApplication>
#include <QMessageBox>
#include <QPointer>

#include <algorithm>
#include <map>

namespace rawpage::ui {

using core::LogSubsystem;
using core::forms::CommitAnswer;
using core::forms::ScriptAlert;
using core::forms::ScriptAnswer;
using core::forms::ScriptEnd;
using core::forms::ScriptEvent;

namespace {

// A trigger's words: `forms.trigger.<name>`, by the /AA key (or /A) that ran the script; a document-level script's is
// `open`. A namespace reference for i18n-lint: "forms.trigger."
QString triggerWords(const QString& trigger)
{
    static const std::map<QString, QString> names = {
        {QStringLiteral("A"), QStringLiteral("activate")},  {QStringLiteral("U"), QStringLiteral("mouseUp")},
        {QStringLiteral("D"), QStringLiteral("mouseDown")}, {QStringLiteral("E"), QStringLiteral("enter")},
        {QStringLiteral("X"), QStringLiteral("exit")},      {QStringLiteral("Fo"), QStringLiteral("focus")},
        {QStringLiteral("Bl"), QStringLiteral("blur")},     {QStringLiteral("K"), QStringLiteral("keystroke")},
        {QStringLiteral("F"), QStringLiteral("format")},    {QStringLiteral("V"), QStringLiteral("validate")},
        {QStringLiteral("C"), QStringLiteral("calculate")},
    };
    const auto it = names.find(trigger);
    return catalog::translate(QStringLiteral("forms.trigger.") + (it != names.end() ? it->second : QStringLiteral("open")));
}

QString limitWords(ScriptEnd end)
{
    switch (end) {
    case ScriptEnd::OverMemory: return catalog::translate(catalog::key::FormsScriptLimitMemory);
    case ScriptEnd::OverStack: return catalog::translate(catalog::key::FormsScriptLimitStack);
    default: return catalog::translate(catalog::key::FormsScriptLimitTime);
    }
}

} // namespace

void DocumentWindow::startScripts()
{
    if (services_.scripts == nullptr || journal_ == nullptr || scripts_ != nullptr) return;
    const core::FormModel& forms = journal_->document().forms();
    if (forms.fields().empty() && forms.documentScripts().empty()) return;
    scripts_ = std::make_unique<core::forms::DocumentScripts>(*services_.scripts, title());
    // `app.alert`, asked on the script thread, shown on this one. The application object carries the call, and the
    // window is checked when it arrives -- a QPointer is read on this thread only.
    QPointer<DocumentWindow> self(this);
    scripts_->setAlertPresenter([self](const ScriptAlert& alert, std::function<void(int)> answer) {
        QMetaObject::invokeMethod(QCoreApplication::instance(), [self, alert, answer = std::move(answer)]() mutable {
            if (!self) return;   // gone: its scripts' destruction already answered Cancel
            self->showScriptAlert(alert, std::move(answer));
        }, Qt::QueuedConnection);
    });
    runDocumentScripts();
}

void DocumentWindow::runDocumentScripts()
{
    if (scripts_ == nullptr || journal_ == nullptr) return;
    for (const core::DocumentScript& script : journal_->document().forms().documentScripts()) {
        ScriptEvent event;
        event.type = QStringLiteral("Doc");
        event.name = QStringLiteral("Open");
        event.trigger = script.name;
        dispatchScript(std::move(event), script.script, catalog::translate(catalog::key::FormsScriptDocument).arg(script.name));
    }
}

void DocumentWindow::pressButton(const core::WidgetRef& ref)
{
    if (scripts_ == nullptr || journal_ == nullptr) return;
    const core::FormModel& forms = journal_->document().forms();
    if (ref.field >= forms.fields().size() || ref.widget >= forms.fields()[ref.field].widgets.size()) return;
    const core::FormField& field = forms.fields()[ref.field];
    const core::FieldWidget& widget = field.widgets[ref.widget];
    // Mouse Up: the widget's /AA /U, then its activation /A -- each that is JavaScript.
    for (const QString& trigger : {QStringLiteral("U"), QStringLiteral("A")}) {
        const auto action = widget.actions.find(trigger);
        if (action == widget.actions.end() || action->second.type != QLatin1String("JavaScript")) continue;
        ScriptEvent event;
        event.name = QStringLiteral("Mouse Up");
        event.trigger = trigger;
        event.target = ref.field;
        event.source = ref.field;
        event.value = field.value.first();
        dispatchScript(std::move(event), action->second.script, field.name);
    }
}

void DocumentWindow::dispatchScript(ScriptEvent event, const QString& source, const QString& where,
                                    std::function<void(const ScriptAnswer&)> then)
{
    if (scripts_ == nullptr || journal_ == nullptr) return;
    // Read as each script is about to run: a change in Preferences applies to the next event.
    scripts_->setEnabled(services_.settings.get(core::keys::javascript::enableFormScripts));
    auto form = std::make_shared<const core::forms::ScriptForm>(core::forms::ScriptForm::of(journal_->document().forms(), title()));
    const QString trigger = event.trigger;
    QPointer<DocumentWindow> self(this);
    // The name the core logs a stop and a refusal under: the document, where, and the trigger.
    const QString name = title() + QStringLiteral(" / ") + where + QStringLiteral(" / ") + trigger;
    scripts_->dispatch(std::move(form), std::move(event), source, name,
                       [self, where, trigger, then = std::move(then)](const ScriptAnswer& answer) {
                           // ON THE SCRIPT THREAD: carried to this one, and taken only if the window is still there.
                           QMetaObject::invokeMethod(QCoreApplication::instance(), [self, answer, where, trigger, then] {
                               if (!self) return;
                               self->takeScriptAnswer(answer, where, trigger);
                               if (then) then(answer);
                           }, Qt::QueuedConnection);
                       });
}

void DocumentWindow::takeScriptAnswer(const ScriptAnswer& answer, const QString& where, const QString& trigger)
{
    ++scriptAnswersTaken_;
    // THE VALUES: one command (D9-4), mapped by id onto the model as it now stands.
    std::vector<core::FieldValueChange> values;
    for (const core::forms::FieldChange& change : answer.changes) {
        if (change.value) {
            core::FieldValueChange value;
            value.id = change.id;
            value.value = *change.value;
            values.push_back(std::move(value));
        }
    }
    if (!values.empty() && forms_ != nullptr) (void)forms_->commitScriptValues(std::move(values));
    QStringList lines;
    const bool stopped = reportAnswer(answer, where, trigger, lines);
    sayReport(lines, stopped);
    emit scriptAnswered();
}

bool DocumentWindow::reportAnswer(const ScriptAnswer& answer, const QString& where, const QString& trigger, QStringList& lines)
{
    for (const core::forms::FieldChange& change : answer.changes) {
        for (const auto& [property, text] : change.properties) {
            RAWPAGE_LOG_INFO(LogSubsystem::Script) << "a script set" << property << "of" << change.id.toString() << "to" << text
                                                   << "-- not written: a field's properties are not yet written by a script";
        }
    }
    // WHAT WAS REFUSED, SAID. The newest report replaces the last; a stopped document's later events (NotRun, by the
    // script that stopped it) say nothing new.
    const QString document = title();
    const QString when = triggerWords(trigger);
    for (const core::forms::BlockedCall& call : answer.blocked)
        lines << catalog::translate(catalog::key::FormsScriptBlocked).arg(document, where, when, call.member);
    const ScriptEnd end = answer.result.end;
    const bool stopped = end == ScriptEnd::OverTime || end == ScriptEnd::OverMemory || end == ScriptEnd::OverStack;
    if (stopped) lines << catalog::translate(catalog::key::FormsScriptStopped).arg(document, where, when, limitWords(end));
    if (answer.notRun) lines << catalog::translate(catalog::key::FormsScriptNotRun).arg(document, where, when);
    if (answer.result.end == ScriptEnd::Threw && answer.blocked.empty()) {
        RAWPAGE_LOG_INFO(LogSubsystem::Script) << "a script threw in" << document << where << trigger << answer.result.message;
    }
    for (const QString& line : answer.console) {
        RAWPAGE_LOG_INFO(LogSubsystem::Script) << "console:" << line;
    }
    return stopped;
}

void DocumentWindow::sayReport(const QStringList& lines, bool stopped)
{
    if (lines.isEmpty()) return;
    scriptReport_ = lines.join(QLatin1Char('\n'));
    scriptsStopped_ = scriptsStopped_ || stopped;
    emit scriptReported(scriptReport_, scriptsStopped_);
}

// ---- T8: commits, keystrokes and the calculations judged ----------------------------------------------------------------

void DocumentWindow::startCalculations()
{
    if (journal_ == nullptr || forms_ == nullptr) return;
    const core::FormModel& forms = journal_->document().forms();
    if (forms.fields().empty()) return;
    forms_->setCommitter([this](std::size_t index, const core::FieldValue& value, const QString& text) {
        return takeCommit(index, value, text);
    });
    forms_->setKeystroker([this](std::size_t index, const FormOverlay::Keystroke& keystroke, FormOverlay::Later later) {
        const FormOverlay::KeystrokeVerdict accept{true, keystroke.change};
        if (journal_ == nullptr) return accept;
        const core::FormModel& model = journal_->document().forms();
        if (index >= model.fields().size()) return accept;
        const core::FormField& field = model.fields()[index];
        const auto action = field.actions.find(QStringLiteral("K"));
        if (action == field.actions.end() || action->second.type != QLatin1String("JavaScript")) return accept;
        ScriptEvent event;
        event.name = QStringLiteral("Keystroke");
        event.trigger = QStringLiteral("K");
        event.value = keystroke.value;
        event.change = keystroke.change;
        event.selStart = keystroke.selStart;
        event.selEnd = keystroke.selEnd;
        // A DECLARATION, answered here and now -- no engine, no form needed: the AF keystroke functions read the event.
        if (const std::optional<ScriptAnswer> native = core::forms::FieldScript::native(core::forms::ScriptForm{}, event, action->second.script))
            return FormOverlay::KeystrokeVerdict{native->rc, native->change};
        // A PROGRAM: posted; the character taken meanwhile, and taken back -- or rewritten -- when it answers.
        if (scripts_ == nullptr) return accept;
        event.target = index;
        event.source = index;
        dispatchScript(std::move(event), action->second.script, field.name,
                       [keystroke, later = std::move(later)](const ScriptAnswer& answer) {
                           if (!answer.rc) later(keystroke.value);
                           else if (answer.change != keystroke.change)
                               later(keystroke.value.left(keystroke.selStart) + answer.change + keystroke.value.mid(keystroke.selEnd));
                       });
        return accept;
    });

    // THE CALCULATIONS JUDGED, once (D9-18).
    const core::forms::ScriptForm form = core::forms::ScriptForm::of(forms, title());
    const core::forms::CalculationGraph graph = core::forms::CalculationGraph::of(form);
    calculates_ = !graph.order.empty();
    const QString document = title();
    QStringList lines;
    if (!graph.cycle.empty()) {
        QStringList names;
        for (const std::size_t field : graph.cycle) names << form.fields[field].name;
        lines << catalog::translate(catalog::key::FormsCalcCycle).arg(document, names.join(QStringLiteral(", ")));
    }
    for (const auto& [field, name] : graph.missing)
        lines << catalog::translate(catalog::key::FormsCalcMissing).arg(document, form.fields[field].name, name);
    for (const std::size_t field : graph.unlisted)
        lines << catalog::translate(catalog::key::FormsCalcUnlisted).arg(document, form.fields[field].name);
    if (services_.settings.get(core::keys::forms::warnCalcOrder)) {
        for (const auto& [run, read] : graph.early)
            lines << catalog::translate(catalog::key::FormsCalcOrder).arg(document, form.fields[run].name, form.fields[read].name);
    }
    for (const QString& line : lines) {
        RAWPAGE_LOG_WARNING(LogSubsystem::Script) << "calculation:" << line;
    }
    calculationReport_ = lines.join(QLatin1Char('\n'));
    if (!calculationReport_.isEmpty()) emit calculationsReported();
}

bool DocumentWindow::takeCommit(std::size_t index, const core::FieldValue& value, const QString& text)
{
    if (journal_ == nullptr) return false;
    const core::FormModel& forms = journal_->document().forms();
    if (index >= forms.fields().size()) return false;
    const core::FormField& field = forms.fields()[index];
    bool own = false;
    for (const QString& trigger : {QStringLiteral("K"), QStringLiteral("V"), QStringLiteral("F")}) {
        const auto action = field.actions.find(trigger);
        own = own || (action != field.actions.end() && action->second.type == QLatin1String("JavaScript"));
    }
    if (!own && !calculates_) return false;   // no script is concerned: the overlay commits it itself
    commits_.push_back(QueuedCommit{field.id, value, text});
    if (!committing_) postNextCommit();
    return true;
}

void DocumentWindow::postNextCommit()
{
    while (!committing_ && !commits_.empty()) {
        QueuedCommit next = std::move(commits_.front());
        commits_.pop_front();
        const std::optional<std::size_t> index = journal_ != nullptr ? journal_->document().forms().find(next.id) : std::nullopt;
        if (!index) {
            if (forms_ != nullptr) forms_->settle(next.id);
            continue;
        }
        // The snapshot is taken NOW, after the commit before this one was applied.
        auto form = std::make_shared<const core::forms::ScriptForm>(core::forms::ScriptForm::of(journal_->document().forms(), title()));
        core::forms::CommitRequest request;
        request.field = *index;
        request.value = std::move(next.value);
        request.text = std::move(next.text);
        committing_ = true;
        if (scripts_ != nullptr) {
            scripts_->setEnabled(services_.settings.get(core::keys::javascript::enableFormScripts));
            QPointer<DocumentWindow> self(this);
            const core::FieldId id = next.id;
            scripts_->commit(std::move(form), std::move(request), [self, id](const CommitAnswer& answer) {
                QMetaObject::invokeMethod(QCoreApplication::instance(), [self, id, answer] {
                    if (self) self->takeCommitAnswer(id, answer);
                }, Qt::QueuedConnection);
            });
        } else {
            // No script thread (a companion window): what needs no engine is still done -- D9-15's declarations.
            takeCommitAnswer(next.id, core::forms::runCommit(*form, request, core::forms::nativeRunner(),
                                                             core::forms::ScriptBudget{}.cascade, title()));
        }
    }
}

void DocumentWindow::takeCommitAnswer(const core::FieldId& id, const CommitAnswer& answer)
{
    committing_ = false;
    ++scriptAnswersTaken_;
    QStringList lines;
    bool stopped = false;
    const core::FormModel* forms = journal_ != nullptr ? &journal_->document().forms() : nullptr;
    for (const core::forms::CommitStep& step : answer.steps) {
        const QString where = forms != nullptr && step.field < forms->fields().size() ? forms->fields()[step.field].name : QString();
        stopped = reportAnswer(step.answer, where, step.trigger, lines) || stopped;
    }
    if (answer.cut) {
        RAWPAGE_LOG_WARNING(LogSubsystem::Script) << "a calculation cascade in" << title() << "was cut short by a budget";
    }
    if (answer.refused) {
        RAWPAGE_LOG_INFO(LogSubsystem::Script) << "a commit of" << id.toString() << "was refused by its" << answer.refusedBy << "script";
        if (!answer.messageKey.isEmpty()) {
            QString text = catalog::translate(answer.messageKey);
            for (const QString& argument : answer.messageArgs) text = text.arg(argument);
            showCommitRefusal(text);
        }
    } else if (forms_ != nullptr) {
        // ONE command: the committed field and all its cascade changed (D9-4) -- one undo step.
        std::vector<core::FieldValueChange> values;
        for (const core::forms::CommitValue& value : answer.values) {
            core::FieldValueChange change;
            change.id = value.id;
            change.value = value.value;
            change.display = value.display;
            values.push_back(std::move(change));
        }
        (void)forms_->commitScriptValues(std::move(values));
    }
    if (forms_ != nullptr) forms_->settle(id);
    sayReport(lines, stopped);
    emit scriptAnswered();
    postNextCommit();
}

void DocumentWindow::showCommitRefusal(const QString& text)
{
    auto* box = new QMessageBox(QMessageBox::Warning, catalog::translate(catalog::key::FormsCalcRefusedTitle), text,
                                QMessageBox::Ok, this);
    box->setObjectName(QStringLiteral("scriptRefusal"));
    box->setTextFormat(Qt::PlainText);
    box->setAttribute(Qt::WA_DeleteOnClose);
    box->open();
}

void DocumentWindow::runScriptsAgain()
{
    if (scripts_ == nullptr) return;
    QPointer<DocumentWindow> self(this);
    scripts_->runAgain([self] {
        QMetaObject::invokeMethod(QCoreApplication::instance(), [self] {
            if (!self) return;
            self->scriptReport_.clear();
            self->scriptsStopped_ = false;
            emit self->scriptReported(QString(), false);
            // D9-16: a fresh runtime has none of what the document's own scripts defined -- they run again.
            self->runDocumentScripts();
        }, Qt::QueuedConnection);
    });
}

void DocumentWindow::showScriptAlert(const ScriptAlert& alert, std::function<void(int)> answer)
{
    // "app methods > alert": nIcon 0 Error, 1 Warning, 2 Question, 3 Status; nType 0 OK, 1 OK Cancel, 2 Yes No, 3 Yes No
    // Cancel; the answer 1 OK, 2 Cancel, 3 No, 4 Yes.
    static const QMessageBox::Icon icons[] = {QMessageBox::Critical, QMessageBox::Warning, QMessageBox::Question,
                                              QMessageBox::Information};
    static const QMessageBox::StandardButtons buttons[] = {
        QMessageBox::Ok, QMessageBox::Ok | QMessageBox::Cancel, QMessageBox::Yes | QMessageBox::No,
        QMessageBox::Yes | QMessageBox::No | QMessageBox::Cancel};
    const QString title = alert.title.isEmpty() ? catalog::translate(catalog::key::FormsScriptAlertTitle) : alert.title;
    auto* box = new QMessageBox(icons[std::clamp(alert.icon, 0, 3)], title, alert.message, buttons[std::clamp(alert.buttons, 0, 3)], this);
    box->setObjectName(QStringLiteral("scriptAlert"));
    box->setTextFormat(Qt::PlainText);   // the document's words, never its markup
    box->setAttribute(Qt::WA_DeleteOnClose);
    // The button's answer, once: the box owns the connection and goes with the window (convention 10).
    connect(box, &QMessageBox::finished, box, [box, answer = std::move(answer)](int) {
        const QMessageBox::StandardButton pressed = box->standardButton(box->clickedButton());
        answer(pressed == QMessageBox::Ok    ? 1
               : pressed == QMessageBox::Yes ? 4
               : pressed == QMessageBox::No  ? 3
                                             : 2);
    });
    box->open();
}

} // namespace rawpage::ui
