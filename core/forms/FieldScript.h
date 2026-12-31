// core/forms/FieldScript.h -- the engine a form's JavaScript runs in: ONE QuickJS-ng runtime per document, inside budgets.
// Stage 9 T2 (Stage9-Forms-Plan.md Q1, D9-13); its host surface -- `this`, the fields, `event`, `app`, `util`, `color`,
// `display`, `console` and the AF library -- is T7's (D9-14, D9-15), built from `core/forms/HostSurface.def` and from
// nothing else: a member the table does not name is a BLOCKED CALL, refused to the script and reported by name.
//
// EVENTS IN, FIELD CHANGES OUT (T7). `dispatch` runs one action's script for one event over a SNAPSHOT of the form
// (`ScriptForm`) -- never the document itself, which lives on the UI thread -- and answers with what the script decided:
// `event.rc`, `event.value`, every field it changed (D9-14's settable members, collected for ONE `SetFieldValuesCommand`,
// D9-4), every blocked call, what it printed and what it asked the person. A calculation written in simplified field
// notation is evaluated natively (`core/forms/AcroForm`, D9-15) and runs no script at all.
//
// WHY AN ENGINE AND WHY THESE WALLS. A real form computes its totals, formats its numbers and checks its dates in
// JavaScript, with loops, functions and regular expressions, so the sandbox is drawn around the host objects and not
// around the language (Q1). Everything a document holds is hostile input, its scripts most of all, so three walls stand
// whatever the script is:
//   * NO DOOR OUT. QuickJS-ng is built WITHOUT its `libc` feature (vcpkg.json's `forms`), so its `std` and `os` modules --
//     files, processes, sockets, timers -- do not exist to be reached; no module loader is installed, so `import()` is
//     refused; no host object is defined here at all. `eval` and `Function` exist, inside the same walls.
//   * A MEMORY LIMIT, counted by OUR allocator rather than read back from the engine: the engine's own out-of-memory
//     error is an ordinary exception a script can catch and carry on from, whereas the allocator's refusal is recorded
//     where no script can reach it, and the next interrupt poll ends the event.
//   * A TIME LIMIT per event (200 ms) and per calculation cascade (2 s), through the engine's interrupt handler, whose
//     "interrupted" error no script can catch. A runaway stack is QuickJS-ng's RangeError at `stackBytes`.
// Past ANY of the three the event is aborted and THIS DOCUMENT's scripts stop for the session (`stopped()`), until the
// person asks for them again (`runAgain()`, the message bar's *Run scripts again*). Another document's runtime is
// another object and is not touched. A script that merely throws is an ordinary failure and stops nothing.
//
// THREADS. A runtime is single-threaded by design; D9-13 puts every document's runtime on ONE script thread
// (`core/forms/ScriptThread`, T7). Nothing here is locked: call one FieldScript from one thread at a time. `run()`
// re-reads the stack top on entry, so the runtime may be created on one thread and run on another. ONCE BOUND
// (`bindToCurrentThread`, which the script thread does), A CALL FROM ANY OTHER THREAD IS REFUSED -- NotRun, logged and
// counted (`wrongThreadCalls`, guide A-55): the UI thread never runs a script.
//
// The engine is PRIVATE to rawpage_core: no header names QuickJS, and nothing above this file reaches it.

#ifndef RAWPAGE_CORE_FORMS_FIELDSCRIPT_H
#define RAWPAGE_CORE_FORMS_FIELDSCRIPT_H

#include "core/Geometry.h"
#include "core/doc/FormField.h"

#include <QString>
#include <QStringList>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <vector>

namespace rawpage::core {
class FormModel;
}

namespace rawpage::core::forms {

// D9-13's budgets. The defaults ARE the decision; a test moves them, the product does not. (A-08's bombs WIDEN the clock
// alone, so the memory limit is what stops them in any build -- Stage 9 guide I-11.)
struct ScriptBudget {
    std::size_t memoryBytes = std::size_t{64} * 1024 * 1024;   // the whole runtime, the engine's own structures included
    std::chrono::milliseconds event{200};                        // one event: a keystroke, a commit, a calculation, a click
    std::chrono::milliseconds cascade{2000};                     // every calculation one commit sets off, together
    // The JavaScript stack. QuickJS-ng measures it on the C stack of the calling thread, so it must sit well inside the
    // smallest stack a caller runs on: a Windows thread's default is 1-2 MiB, and ASan's frames are larger.
    std::size_t stackBytes = std::size_t{256} * 1024;
};

// How one run ended. The three Over* values are the budgets, and each stops the document's scripts (`stopped()`).
enum class ScriptEnd {
    Completed,    // ran to its end; `value` holds its completion value as text
    Threw,        // an exception of the script's own: syntax, a TypeError, a `throw` -- stops nothing
    OverTime,     // past the event's or the cascade's time
    OverMemory,   // the allocator refused past `memoryBytes`
    OverStack,    // past `stackBytes`
    NotRun,       // this document's scripts were stopped by an earlier run, or the runtime could not be made
};

const char* scriptEndName(ScriptEnd end);

struct ScriptResult {
    ScriptEnd end = ScriptEnd::NotRun;
    QString value;     // Completed: the completion value, as JavaScript's String() would give it
    QString message;   // otherwise: the engine's own exception text, or for NotRun the script that stopped the document
    std::chrono::nanoseconds elapsed{0};
};

// ---- The host's view of a form (T7) ---------------------------------------------------------------------------------
// One field as a script sees it: a copy, made on the UI thread and read on the script thread.
struct ScriptField {
    FieldId id;
    QString name;
    FieldType type = FieldType::Unknown;
    std::uint32_t flags = 0;
    FieldValue value;
    FieldValue defaultValue;
    std::vector<FieldOption> options;
    std::optional<int> maxLen;
    int page = -1;                     // its first widget's
    PdfRect rect;                      // its first widget's
    std::uint32_t annotationFlags = 0; // its first widget's /F
    QStringList states;                // a check box's or radio button's on state, widget by widget
    QString tooltip;
    // D9-14's settable members other than `value` that a script set, as text -- `hidden` "true", `textColor`
    // "RGB 1 0 0" -- read back by the next script of the same run.
    std::map<QString, QString> properties;
    // T8 (D9-17): the field's own JavaScript triggers, by `/AA` key -- `K`, `F`, `V`, `C` -- what a commit runs. An
    // action of another type (`/S` not `JavaScript`) is not here: what it does is T9's.
    std::map<QString, QString> scripts;

    static ScriptField of(const FormField& field);
    // `trigger`'s script, or nullptr when the field has none.
    const QString* script(const QString& trigger) const;
};

struct ScriptForm {
    QString document;   // its name in a report: the file's name
    int pageCount = 0;
    std::vector<ScriptField> fields;
    // T8 (D9-18): `/CO`, into `fields`, each field once, in the order written -- what a cascade runs (each that has a
    // calculate script).
    std::vector<std::size_t> calculationOrder;

    static ScriptForm of(const FormModel& model, const QString& document);
    std::optional<std::size_t> find(const QString& name) const;
    // Every field at or under `name` (`address` covers `address.city`, never `addressee`).
    std::vector<std::size_t> under(const QString& name) const;
};

// One event (Adobe's "event properties"; its type and name together say what happened: Field/Keystroke, Doc/Open).
struct ScriptEvent {
    QString type = QStringLiteral("Field");
    QString name;                        // Keystroke, Validate, Calculate, Format, Mouse Up, Open, Exec ...
    QString trigger;                     // what ran it, for a report: the /AA key (K F V C U D E X Fo Bl), A, or the
                                         // document-level script's own name
    std::optional<std::size_t> target;   // into ScriptForm::fields; none: the document
    std::optional<std::size_t> source;
    QString value;
    QString change;
    QString changeEx;
    int selStart = -1;
    int selEnd = -1;
    bool willCommit = false;
    int commitKey = 0;
    bool fieldFull = false;
    bool keyDown = false;
    bool modifier = false;
    bool shift = false;
};

// How a script reached a member it was refused (D9-14; `Stage9-Forms-Testing-Guide.md` A-49). A READ is refused only
// of a member the table does not name; a WRITE of any member but a `Write` row; a DELETE or a DEFINE of every member,
// since nothing is added to or taken from a host object. So a member the table names CAN be refused -- `this.getField
// = 1`, `delete app.alert` -- and only ever by a write, a delete or a define (Stage 9 guide I-09).
enum class BlockedAccess { Read, Write, Delete, Define };

// A member a script was refused: one `HostSurface.def` does not name, or one it names that the script tried to change.
struct BlockedCall {
    QString member;     // `app.launchURL`, `Doc.submitForm`, `Net.HTTP`
    QString document;
    QString field;      // the event's target's full name; empty for a document's own script
    QString trigger;
    BlockedAccess access = BlockedAccess::Read;
    bool operator==(const BlockedCall&) const = default;
};

// What a script set of one field: its value, and D9-14's other settable members as text.
struct FieldChange {
    std::size_t field = 0;   // into ScriptForm::fields
    FieldId id;
    std::optional<FieldValue> value;
    std::map<QString, QString> properties;
};

// `app.alert`'s question (Adobe's "app methods > alert": nIcon 0 Error … 3 Status; nType 0 OK … 3 Yes No Cancel).
struct ScriptAlert {
    QString message;
    QString title;
    int icon = 0;
    int buttons = 0;
    int answer = 1;   // what came back: 1 OK, 2 Cancel, 3 No, 4 Yes
};

struct ScriptAnswer {
    ScriptResult result;
    bool rc = true;              // event.rc
    QString value;               // event.value after the script
    QString change;              // event.change after the script
    int selStart = -1;
    int selEnd = -1;
    // A refusal's words from the AF library, as a catalog key and its arguments (convention 5).
    QString messageKey;
    QStringList messageArgs;
    std::vector<FieldChange> changes;
    std::vector<BlockedCall> blocked;
    QStringList console;         // console.println, each line
    std::vector<ScriptAlert> alerts;
    QStringList missing;         // names a calculation read that the form lacks (D9-18)
    bool calculateAsked = false; // this.calculateNow() -- the cascade is T8's
    bool native = false;         // answered by core/forms/AcroForm with no engine: simplified field notation, or one AF
                                 // call with scripts off (D9-15)
    bool notRun = false;         // scripts are off and the script is no declaration: not run, reported (D9-15)
};

class FieldScript {
public:
    explicit FieldScript(ScriptBudget budget = {});
    ~FieldScript();
    FieldScript(const FieldScript&) = delete;
    FieldScript& operator=(const FieldScript&) = delete;

    // False if the runtime could not be made (no memory); every run is then NotRun.
    bool isValid() const;

    // ---- T7: the host ----------------------------------------------------------------------------------------------
    // Runs `source` for `event` over `form`, inside one event's budget (or what is left of `cascadeDeadline`), with
    // `this` the document. A calculation in simplified field notation is answered natively.
    ScriptAnswer dispatch(const ScriptForm& form, const ScriptEvent& event, const QString& source, const QString& name);
    ScriptAnswer dispatch(const ScriptForm& form, const ScriptEvent& event, const QString& source, const QString& name,
                          std::chrono::steady_clock::time_point cascadeDeadline);

    // D9-15, with no engine: the answer `source` gives for `event` if it is a declaration -- simplified field notation,
    // or EXACTLY one AF call with literal arguments; nullopt for anything else. What a form with scripts off still does.
    static std::optional<ScriptAnswer> native(const ScriptForm& form, const ScriptEvent& event, const QString& source);

    // `app.alert`: called on the script thread while the script waits; returns the button pressed. THE BUDGET IS PAUSED
    // while it waits (D9-13). Unset -- headless, flow K -- the alert is logged and answered OK (convention 16).
    using AlertHandler = std::function<int(const ScriptAlert&)>;
    void setAlertHandler(AlertHandler handler);

    // From now on only the calling thread may run this runtime's scripts (the script thread, D9-13).
    void bindToCurrentThread();
    // Calls refused because they came from another thread than the bound one, in this process (guide A-55).
    static std::uint64_t wrongThreadCalls() noexcept;

    // Runs `source` as global code, named `name` in its stack traces and in the stop it may cause, and then every job it
    // queued (a promise's reactions) -- inside one event's budget, or inside what is left of `cascadeDeadline` if that is
    // sooner. Global declarations persist from run to run: a document-level script's functions are there for the
    // field scripts after it (D9-16).
    ScriptResult run(const QString& source, const QString& name);
    ScriptResult run(const QString& source, const QString& name, std::chrono::steady_clock::time_point cascadeDeadline);

    // A budget was passed: this document's scripts stop for the session.
    bool stopped() const;
    QString stoppedBy() const;   // the name of the script that passed it
    ScriptEnd stoppedHow() const;

    // *Run scripts again*: the stop is lifted on a FRESH runtime -- the aborted run may have left its globals half-built
    // and its promise jobs queued, and neither may reach the next event. What the document's own scripts defined is gone
    // with it; running them again is the host's (D9-16).
    void runAgain();

    // The bytes the runtime holds now, as our allocator counts them -- what `memoryBytes` is compared with.
    std::size_t bytesInUse() const;

    const ScriptBudget& budget() const;

    // Every run asked of any runtime in this process, NotRun included -- Stage 9 T5 (guide A-30): a journal replayed must
    // leave it where it was, because recovery replays the values a session committed and never the scripts that made them.
    static std::uint64_t runsStarted() noexcept;

private:
    struct Impl;
    std::unique_ptr<Impl> d;
};

} // namespace rawpage::core::forms

#endif // RAWPAGE_CORE_FORMS_FIELDSCRIPT_H
