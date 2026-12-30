// core/forms/ScriptThread.h -- the ONE thread every document's form scripts run on, and a document's handle on it.
// Stage 9 T7 (`Stage9-Forms-Plan.md` D9-13, guide A-55).
//
// WHY ONE THREAD. A QuickJS-ng runtime is single-threaded, and a script must never run on the UI thread: a budget of
// 200 ms per event is a frozen window for 200 ms. So every document's `FieldScript` lives on this thread and nowhere
// else -- it is made here, bound here (`FieldScript::bindToCurrentThread`, which then refuses any other thread) and
// destroyed here. Events queue in the order they were posted; one document's runaway script costs every other
// document at most its own budget before it is stopped.
//
// A DOCUMENT'S HANDLE (`DocumentScripts`) posts its events and is told the answer ON THE SCRIPT THREAD: the caller --
// `ui/`'s form overlay -- marshals the answer back to its own thread. Destroying the handle stops its pending events
// (they are dropped, unanswered), cancels an alert being shown and posts the runtime's destruction to the script
// thread, so the window that owned it may go at once.
//
// `app.alert` WAITS ON THE SCRIPT THREAD for the person's answer, which the UI gives asynchronously
// (`AlertPresenter`); the budget is paused while it waits (D9-13). With no presenter -- headless, flow K -- the alert
// is logged and answered OK (convention 16).

#ifndef RAWPAGE_CORE_FORMS_SCRIPTTHREAD_H
#define RAWPAGE_CORE_FORMS_SCRIPTTHREAD_H

#include "core/forms/Calculation.h"
#include "core/forms/FieldScript.h"

#include <QString>

#include <cstdint>
#include <functional>
#include <memory>

namespace rawpage::core::forms {

class ScriptThread {
public:
    ScriptThread();
    // Runs what is queued to its end, then joins.
    ~ScriptThread();
    ScriptThread(const ScriptThread&) = delete;
    ScriptThread& operator=(const ScriptThread&) = delete;

    // Queues `task` to run on the script thread.
    void post(std::function<void()> task);
    // Is the calling thread the script thread?
    bool isCurrent() const;
    // Runs every task posted before this call, then returns. For tests and shutdown; never from the script thread.
    void drain();

private:
    struct Impl;
    std::unique_ptr<Impl> d;
};

class DocumentScripts {
public:
    // `document` names the document in every report (its file's name).
    DocumentScripts(ScriptThread& thread, QString document, ScriptBudget budget = {});
    ~DocumentScripts();
    DocumentScripts(const DocumentScripts&) = delete;
    DocumentScripts& operator=(const DocumentScripts&) = delete;

    // Called ON THE SCRIPT THREAD with the answer; not called for an event dropped because the handle went.
    using Done = std::function<void(const ScriptAnswer&)>;
    // Runs `source` for `event` over `form`. With scripts off (`setEnabled(false)`), a declaration is answered natively
    // and anything else is answered `notRun` (D9-15).
    void dispatch(std::shared_ptr<const ScriptForm> form, ScriptEvent event, QString source, QString name, Done done);

    // S9 T8 (D9-17): one commit -- keystroke with willCommit, validate, the cascade in /CO order, format -- over `form`,
    // as ONE event on the script thread, so no other event of this document runs between its steps. `done` is called on
    // the script thread with what changed, or why nothing did.
    using Committed = std::function<void(const CommitAnswer&)>;
    void commit(std::shared_ptr<const ScriptForm> form, CommitRequest request, Committed done);

    // `app.alert`'s question, shown by the UI, which calls `answer` -- from any thread, once -- with the button
    // pressed (1 OK, 2 Cancel, 3 No, 4 Yes). Set before the first dispatch; may be empty.
    using AlertPresenter = std::function<void(const ScriptAlert& alert, std::function<void(int)> answer)>;
    void setAlertPresenter(AlertPresenter presenter);

    // `javascript/enableFormScripts`, read by the caller (core/ holds no settings policy for it, convention 11).
    void setEnabled(bool enabled);
    bool enabled() const;

    // Stopped by a budget (`FieldScript::stopped`), as last seen on the script thread.
    bool stopped() const;
    // The message bar's *Run Scripts Again*: a fresh runtime; `done` (on the script thread) when it is ready.
    void runAgain(std::function<void()> done = {});

    const QString& document() const;

private:
    struct State;
    std::shared_ptr<State> state_;
    ScriptThread& thread_;
};

} // namespace rawpage::core::forms

#endif // RAWPAGE_CORE_FORMS_SCRIPTTHREAD_H
