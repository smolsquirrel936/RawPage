// tests/unit/tst_fieldscript.cpp -- Stage 9 T2 (`Stage9-Forms-Plan.md` Q1, D9-13): the engine a form's JavaScript runs
// in, inside its budgets and its walls. Portable: it runs under portable-asan on Linux too (guide A-07).
//
// Guide cases `Stage9-Forms-Testing-Guide.md` A-08 (the budgets hold: a runaway loop, an allocation bomb, unbounded
// recursion, each in its own document's runtime, another document's runtime untouched) and A-09 (no door out:
// §3.3 row 21). §3.3 rows 19 and 20 are A-08's.
//
// EVERY RUN HAS A WATCHDOG. A script is run on a core::WorkerThread and waited for 10 s; past that the process prints
// what it was running and ENDS (exit 124), because a runtime whose budget does not hold cannot be stopped from outside
// -- which is exactly what the plants of A-08 (the interrupt handler removed, the memory limit removed) must show as red
// rather than as a hung suite.
//
// What these do NOT cover (convention 19): the host surface -- `event`, the fields, `app` and the blocked calls of §3.3
// row 18 -- which is T7's; the one script thread D9-13 puts every runtime on (T7); a cascade of real calculations (T8);
// and `vcpkg list quickjs-ng`'s missing `libc` feature, read by hand for A-09 (this file can only show that `std` and
// `os` are absent from the global object, not that the library lacks them).

#include <catch2/catch_test_macros.hpp>

#include "core/WorkerThread.h"
#include "core/forms/FieldScript.h"

#include <QString>
#include <QStringList>

#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <mutex>

using rawpage::core::forms::FieldScript;
using rawpage::core::forms::ScriptBudget;
using rawpage::core::forms::ScriptEnd;
using rawpage::core::forms::ScriptResult;
using rawpage::core::forms::scriptEndName;
using namespace std::chrono_literals;

namespace {

constexpr auto kWatchdog = 10s;

// Runs `body` on its own thread and waits; past the watchdog the process ends with the case's name.
void guarded(const char* what, const std::function<void()>& body)
{
    std::mutex lock;
    std::condition_variable changed;
    bool done = false;
    rawpage::core::WorkerThread worker([&] {
        body();
        const std::lock_guard<std::mutex> hold(lock);
        done = true;
        changed.notify_all();
    });
    {
        std::unique_lock<std::mutex> hold(lock);
        if (!changed.wait_for(hold, kWatchdog, [&] { return done; })) {
            std::fprintf(stderr, "WATCHDOG: '%s' still running after 10 s -- a budget did not hold\n", what);
            std::fflush(stderr);
            std::_Exit(124);
        }
    }
    worker.join();
}

ScriptResult runGuarded(FieldScript& script, const QString& source, const QString& name)
{
    ScriptResult result;
    guarded(qPrintable(name), [&] { result = script.run(source, name); });
    return result;
}

std::chrono::milliseconds ms(std::chrono::nanoseconds elapsed)
{
    return std::chrono::duration_cast<std::chrono::milliseconds>(elapsed);
}

QString describe(const ScriptResult& result)
{
    return QStringLiteral("%1 after %2 ms: %3")
        .arg(QString::fromLatin1(scriptEndName(result.end)))
        .arg(ms(result.elapsed).count())
        .arg(result.message.isEmpty() ? result.value : result.message);
}

// What the document's runtime says to a run once it has been stopped -- the next event is not run, and says by whom.
void requireStoppedBy(FieldScript& script, const QString& name, ScriptEnd how)
{
    CHECK(script.stopped());
    CHECK(script.stoppedBy() == name);
    CHECK(script.stoppedHow() == how);
    const ScriptResult later = runGuarded(script, QStringLiteral("1 + 1"), QStringLiteral("later"));
    CHECK(later.end == ScriptEnd::NotRun);
    CHECK(later.message == name);
}

} // namespace

TEST_CASE("fieldscript runs the language and keeps what a script defines", "[9][fieldscript]")
{
    FieldScript script;
    REQUIRE(script.isValid());
    ScriptResult r = runGuarded(script, QStringLiteral("function twice(x) { return 2 * x; } 'defined'"), QStringLiteral("doc"));
    INFO(describe(r).toStdString());
    CHECK(r.end == ScriptEnd::Completed);
    CHECK(r.value == QStringLiteral("defined"));
    r = runGuarded(script, QStringLiteral("twice(21)"), QStringLiteral("field"));
    CHECK(r.end == ScriptEnd::Completed);
    CHECK(r.value == QStringLiteral("42"));
    // Regular expressions, JSON, dates, eval and Function -- the language Acrobat's forms are written in.
    r = runGuarded(script, QStringLiteral("JSON.stringify({a: /^\\d+$/.test('123'), b: eval('6 * 7'), c: new Function('return 7')(), "
                                          "d: new Date(Date.UTC(2026, 11, 28)).getUTCDate()})"),
                   QStringLiteral("language"));
    INFO(describe(r).toStdString());
    CHECK(r.value == QStringLiteral("{\"a\":true,\"b\":42,\"c\":7,\"d\":28}"));
}

TEST_CASE("fieldscript a script's own exception stops nothing", "[9][fieldscript]")
{
    FieldScript script;
    ScriptResult r = runGuarded(script, QStringLiteral("throw new TypeError('no such field')"), QStringLiteral("calc"));
    CHECK(r.end == ScriptEnd::Threw);
    CHECK(r.message == QStringLiteral("TypeError: no such field"));
    r = runGuarded(script, QStringLiteral("var = ;"), QStringLiteral("syntax"));
    CHECK(r.end == ScriptEnd::Threw);
    CHECK(r.message.startsWith(QStringLiteral("SyntaxError")));
    CHECK_FALSE(script.stopped());
    CHECK(runGuarded(script, QStringLiteral("'still running'"), QStringLiteral("next")).end == ScriptEnd::Completed);
}

TEST_CASE("fieldscript a runaway loop is stopped inside the event budget", "[9][fieldscript][9-A-08][run-serial]")
{
    // §3.3 row 19: stopped within 200 ms + 100 ms, reported, the document's scripts stop. A catch around the loop does
    // not save it (the interrupt is uncatchable), and a regular expression's backtracking is interrupted too.
    const QStringList loops{QStringLiteral("while (true) {}"),
                            QStringLiteral("for (;;) { try { while (true) {} } catch (e) {} }"),
                            QStringLiteral("/(a+)+$/.test('a'.repeat(64) + '!')"),
                            QStringLiteral("Promise.resolve().then(() => { for (;;) {} }); 'queued'")};
    for (const QString& loop : loops) {
        FieldScript script;
        const ScriptResult r = runGuarded(script, loop, QStringLiteral("runaway"));
        INFO(loop.toStdString() << " -> " << describe(r).toStdString());
        CHECK(r.end == ScriptEnd::OverTime);
        CHECK(r.elapsed >= script.budget().event);
        CHECK(r.elapsed <= script.budget().event + 100ms);
        requireStoppedBy(script, QStringLiteral("runaway"), ScriptEnd::OverTime);
    }
}

TEST_CASE("fieldscript a cascade's deadline ends an event before its own", "[9][fieldscript][9-A-08][run-serial]")
{
    FieldScript script;
    ScriptResult r;
    guarded("cascade", [&] {
        r = script.run(QStringLiteral("while (true) {}"), QStringLiteral("total"), std::chrono::steady_clock::now() + 50ms);
    });
    INFO(describe(r).toStdString());
    CHECK(r.end == ScriptEnd::OverTime);
    CHECK(r.elapsed < 150ms);   // the cascade's 50 ms, not the event's 200
    CHECK(script.stopped());
}

TEST_CASE("fieldscript an allocation bomb is stopped at the memory limit", "[9][fieldscript][9-A-08][run-serial]")
{
    // §3.3 row 20, its first half. The second and third bombs CATCH the engine's out-of-memory exception and carry on:
    // the allocator's refusal is recorded where the script cannot reach it, and the next interrupt poll ends the run.
    const QStringList bombs{QStringLiteral("var a = []; for (;;) a.push(new Array(100000).fill(1));"),
                            QStringLiteral("var t = []; for (;;) { try { t.push(new Uint8Array(1 << 22)); } catch (e) {} }"),
                            QStringLiteral("var k = []; for (;;) { try { k.push('y'.repeat(1 << 20) + k.length); } catch (e) {} }")};
    for (const QString& bomb : bombs) {
        FieldScript script;
        const ScriptResult r = runGuarded(script, bomb, QStringLiteral("bomb"));
        INFO(bomb.toStdString() << " -> " << describe(r).toStdString() << "; " << script.bytesInUse() << " bytes held");
        CHECK(r.end == ScriptEnd::OverMemory);   // the allocator refused: the limit stopped it, whatever the clock read
        // Every run's bound (§3.3 row 19), not a tighter one: in x64-debug the engine is vcpkg's UNOPTIMIZED libqjs and the
        // third bomb reached the limit at 217 ms (85 ms in release, 2026-12-28).
        CHECK(r.elapsed <= script.budget().event + 100ms);
        CHECK(script.bytesInUse() <= script.budget().memoryBytes);
        requireStoppedBy(script, QStringLiteral("bomb"), ScriptEnd::OverMemory);
    }

    // MEASURED, not chosen: a string doubled without bound is NOT a memory bomb in QuickJS-ng. `s += s` builds a rope,
    // so the string reaches the engine's length limit (a RangeError, caught here) holding about 165 KB, and the clock
    // ends it. It is stopped all the same -- by the other budget.
    FieldScript rope;
    const ScriptResult r = runGuarded(rope, QStringLiteral("var s = 'x'; for (;;) { try { s += s; } catch (e) {} }"), QStringLiteral("rope"));
    INFO(describe(r).toStdString() << "; " << rope.bytesInUse() << " bytes held");
    CHECK(r.end == ScriptEnd::OverTime);
    CHECK(rope.bytesInUse() < rope.budget().memoryBytes / 16);
    CHECK(rope.stopped());
}

TEST_CASE("fieldscript unbounded recursion is stopped at the stack limit", "[9][fieldscript][9-A-08][run-serial]")
{
    // §3.3 row 20, its second half: the process alive, the run reported.
    FieldScript script;
    const ScriptResult r = runGuarded(script, QStringLiteral("function f(n) { return f(n + 1) + 1; } f(0)"), QStringLiteral("deep"));
    INFO(describe(r).toStdString());
    CHECK(r.end == ScriptEnd::OverStack);
    CHECK(r.message == QStringLiteral("RangeError: Maximum call stack size exceeded"));
    requireStoppedBy(script, QStringLiteral("deep"), ScriptEnd::OverStack);

    // A script that catches its own overflow and recurses again is ended by the clock instead.
    FieldScript stubborn;
    const ScriptResult s = runGuarded(stubborn, QStringLiteral("function g() { try { return g(); } catch (e) { return g(); } } g()"),
                                      QStringLiteral("stubborn"));
    INFO(describe(s).toStdString());
    CHECK((s.end == ScriptEnd::OverStack || s.end == ScriptEnd::OverTime));
    CHECK(stubborn.stopped());
}

TEST_CASE("fieldscript one document's stop leaves another document's runtime alone", "[9][fieldscript][9-A-08][run-serial]")
{
    FieldScript first;
    FieldScript second;
    REQUIRE(runGuarded(second, QStringLiteral("var kept = 'second'; kept"), QStringLiteral("second-doc")).end == ScriptEnd::Completed);
    CHECK(runGuarded(first, QStringLiteral("while (true) {}"), QStringLiteral("first-loop")).end == ScriptEnd::OverTime);
    CHECK(runGuarded(first, QStringLiteral("var a = []; for (;;) a.push(new Array(100000).fill(1));"), QStringLiteral("again")).end
          == ScriptEnd::NotRun);
    const ScriptResult r = runGuarded(second, QStringLiteral("kept + ' ' + (1 + 1)"), QStringLiteral("second-field"));
    CHECK(r.end == ScriptEnd::Completed);
    CHECK(r.value == QStringLiteral("second 2"));
    CHECK_FALSE(second.stopped());
}

TEST_CASE("fieldscript run scripts again starts a fresh runtime", "[9][fieldscript][9-A-08][run-serial]")
{
    FieldScript script;
    REQUIRE(runGuarded(script, QStringLiteral("var defined = 1; while (true) {}"), QStringLiteral("loop")).end == ScriptEnd::OverTime);
    script.runAgain();
    CHECK_FALSE(script.stopped());
    REQUIRE(script.isValid());
    const ScriptResult r = runGuarded(script, QStringLiteral("typeof defined"), QStringLiteral("after"));
    CHECK(r.end == ScriptEnd::Completed);
    CHECK(r.value == QStringLiteral("undefined"));   // the aborted runtime's globals did not survive it
}

TEST_CASE("fieldscript no door out of the sandbox", "[9][fieldscript][9-A-09]")
{
    // §3.3 row 21: `typeof std`, `typeof os`, `import("os")` -> undefined, undefined, refused. And nothing else a host
    // would add is on the global object: no printing, no timers, no files, no network, no WebAssembly.
    FieldScript script;
    CHECK(runGuarded(script, QStringLiteral("typeof std"), QStringLiteral("std")).value == QStringLiteral("undefined"));
    CHECK(runGuarded(script, QStringLiteral("typeof os"), QStringLiteral("os")).value == QStringLiteral("undefined"));

    ScriptResult r = runGuarded(script,
                                QStringLiteral("var outcome = 'pending'; import('os').then(() => { outcome = 'loaded'; }, "
                                               "e => { outcome = 'refused: ' + e; }); 'asked'"),
                                QStringLiteral("dynamic-import"));
    REQUIRE(r.end == ScriptEnd::Completed);
    r = runGuarded(script, QStringLiteral("outcome"), QStringLiteral("outcome"));
    INFO(describe(r).toStdString());
    CHECK(r.value.startsWith(QStringLiteral("refused: ")));

    r = runGuarded(script, QStringLiteral("import * as os from 'os';"), QStringLiteral("static-import"));
    CHECK(r.end == ScriptEnd::Threw);
    CHECK(r.message.startsWith(QStringLiteral("SyntaxError")));

    r = runGuarded(script,
                   QStringLiteral("['std', 'os', 'print', 'console', 'scriptArgs', 'performance', 'atob', 'btoa', 'setTimeout', "
                                  "'setInterval', 'require', 'process', 'fetch', 'XMLHttpRequest', 'WebAssembly', 'Worker', "
                                  "'navigator', 'gc', 'bjson'].filter(n => n in globalThis).join(',')"),
                   QStringLiteral("globals"));
    INFO(describe(r).toStdString());
    CHECK(r.end == ScriptEnd::Completed);
    CHECK(r.value.isEmpty());
    CHECK_FALSE(script.stopped());
}
