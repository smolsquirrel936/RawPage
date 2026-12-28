// core/forms/FieldScript.h -- the engine a form's JavaScript runs in: ONE QuickJS-ng runtime per document, inside budgets.
// Stage 9 T2 (Stage9-Forms-Plan.md Q1, D9-13); its host surface -- `event`, the fields, `app`, the AF library -- is T7's
// (D9-14, core/forms/HostSurface.def), so a script here reaches the LANGUAGE and nothing else.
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
// THREADS. A runtime is single-threaded by design; D9-13 puts every document's runtime on ONE script thread, which is
// T7's to start. Nothing here is locked: call one FieldScript from one thread at a time. `run()` re-reads the stack top
// on entry, so the runtime may be created on one thread and run on another.
//
// The engine is PRIVATE to rawpage_core: no header names QuickJS, and nothing above this file reaches it.

#ifndef RAWPAGE_CORE_FORMS_FIELDSCRIPT_H
#define RAWPAGE_CORE_FORMS_FIELDSCRIPT_H

#include <QString>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>

namespace rawpage::core::forms {

// D9-13's budgets. The defaults ARE the decision; a test narrows them, the product does not.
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

class FieldScript {
public:
    explicit FieldScript(ScriptBudget budget = {});
    ~FieldScript();
    FieldScript(const FieldScript&) = delete;
    FieldScript& operator=(const FieldScript&) = delete;

    // False if the runtime could not be made (no memory); every run is then NotRun.
    bool isValid() const;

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
