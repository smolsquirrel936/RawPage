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
// STAGE 9 T7 adds the HOST (`core/forms/HostSurface.def`, D9-14) and the script thread: A-47's host rows (§3.3 rows 18
// to 21, and `corpus/labels/forms-formats.json`'s rows again as a script reaches them), A-49 (every table row exercised;
// fifty Acrobat members outside it each blocked and named; the global object holds nothing the table does not name),
// A-51 (document-level scripts), A-52 (scripts off), A-53 (`app.alert`) and A-55 (no script off the script thread).
//
// What these do NOT cover (convention 19): a cascade of real calculations (T8); what the PRODUCT does with an answer --
// the message bar, the dialog, the command -- which is tests/ui's (A-50, A-53's dialog); and `vcpkg list quickjs-ng`'s
// missing `libc` feature, read by hand for A-09 (this file can only show that `std` and `os` are absent from the
// global object, not that the library lacks them).

#include <catch2/catch_test_macros.hpp>

#include "core/WorkerThread.h"
#include "core/forms/FieldScript.h"
#include "core/forms/ScriptThread.h"
#include "tests/fuzz/FieldScriptFuzzBody.h"

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QString>
#include <QStringList>
#include <QThread>

#include <atomic>
#include <random>
#include <set>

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

TEST_CASE("fieldscript a native walk over a sparse array is stopped inside the event budget", "[9][fieldscript][9-A-08][run-serial]")
{
    // Stage 9 guide I-08 (fuzz_field_script on CI run 52880938685): an Array method walking a sparse array or an
    // array-like runs no bytecode between two element reads, and the first two shapes ALLOCATE NOTHING, so neither the
    // engine's own polls nor the allocator's clock (`kLateFloor`) saw them -- the join loop ran past a second in
    // x64-release, and the reverse never ends. They are ended by tools/ports/quickjs-ng's patch, which polls at each
    // indexed read; the indexOf is upstream's own check since 0.17, held here so an engine bump that loses it is red.
    // A plant (the overlay built without its patch) ends this case at the watchdog, exit 124, on the reverse.
    // NOT covered (convention 19): every native the patch reaches -- these are the two reads it adds a poll to, through
    // join (JS_GetPropertyInt64) and reverse and sort (JS_TryGetPropertyInt64); the fuzz body's seeds carry the rest.
    const QStringList walks{QStringLiteral("while (true) { new Array(100000).join(''); }"),
                            QStringLiteral("Array.prototype.reverse.call({length: 1e15})"),
                            QStringLiteral("Array.prototype.sort.call({length: 1e9})"),
                            QStringLiteral("for (;;) { try { Array.prototype.join.call({length: 1e9}, ''); } catch (e) {} }"),
                            QStringLiteral("Array.prototype.indexOf.call({length: 1e15}, 0)")};
    for (const QString& walk : walks) {
        FieldScript script;
        const ScriptResult r = runGuarded(script, walk, QStringLiteral("walk"));
        INFO(walk.toStdString() << " -> " << describe(r).toStdString());
        CHECK(r.end == ScriptEnd::OverTime);
        CHECK(r.elapsed >= script.budget().event);
        CHECK(r.elapsed <= script.budget().event + 100ms);
        requireStoppedBy(script, QStringLiteral("walk"), ScriptEnd::OverTime);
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
    // §3.3 row 20, its first half. The second and third bombs TRY to catch the engine's out-of-memory exception and carry
    // on. Since QuickJS-ng 0.18 (upstream #1810, #1814) that error is uncatchable and ends the run at once; under 0.16 it
    // was caught, and the next interrupt poll ended the run. Either way the allocator's refusal is recorded where the
    // script cannot reach it, and that -- not the error -- is what reads the end as OverMemory.
    // TWO PASSES, because since Stage 9 guide I-03's fix the allocator keeps the clock too and a bomb is stopped by
    // WHICHEVER BUDGET COMES FIRST. Under the decided budgets a slow build reaches the clock first: the ASan job on CI's
    // runner held 63,103,692 bytes of the third bomb at 202 ms and the run was OverTime (Stage 9 guide I-11). So the
    // first pass holds only what D9-13 promises there -- stopped by one of the two, inside every run's bound -- and the
    // second widens the CLOCK alone (never the memory limit, which is what it tests) so that 64 MiB is reached first in
    // any build: 2 s is ten times the slowest reading (202 ms, ASan; 217 ms, x64-debug at T2).
    const QStringList bombs{QStringLiteral("var a = []; for (;;) a.push(new Array(100000).fill(1));"),
                            QStringLiteral("var t = []; for (;;) { try { t.push(new Uint8Array(1 << 22)); } catch (e) {} }"),
                            QStringLiteral("var k = []; for (;;) { try { k.push('y'.repeat(1 << 20) + k.length); } catch (e) {} }")};
    for (const QString& bomb : bombs) {
        FieldScript script;
        const ScriptResult r = runGuarded(script, bomb, QStringLiteral("bomb"));
        INFO("decided budgets: " << bomb.toStdString() << " -> " << describe(r).toStdString() << "; " << script.bytesInUse()
                                 << " bytes held");
        const bool budgetEnded = r.end == ScriptEnd::OverMemory || r.end == ScriptEnd::OverTime;
        CHECK(budgetEnded);
        // Every run's bound (§3.3 row 19), not a tighter one: in x64-debug the engine is vcpkg's UNOPTIMIZED libqjs and the
        // third bomb reached the limit at 217 ms (85 ms in release, 2026-12-28).
        CHECK(r.elapsed <= script.budget().event + 100ms);
        CHECK(script.bytesInUse() <= script.budget().memoryBytes);
        if (budgetEnded) requireStoppedBy(script, QStringLiteral("bomb"), r.end);
    }
    ScriptBudget slowClock;
    slowClock.event = 2000ms;
    for (const QString& bomb : bombs) {
        FieldScript script(slowClock);
        REQUIRE(script.budget().memoryBytes == ScriptBudget{}.memoryBytes);   // the decided limit, not a narrowed one
        const ScriptResult r = runGuarded(script, bomb, QStringLiteral("bomb"));
        INFO("a 2 s clock: " << bomb.toStdString() << " -> " << describe(r).toStdString() << "; " << script.bytesInUse()
                             << " bytes held");
        CHECK(r.end == ScriptEnd::OverMemory);   // the allocator refused: the memory limit stopped it, not the clock
        CHECK(r.elapsed < slowClock.event);
        CHECK(script.bytesInUse() <= script.budget().memoryBytes);
        requireStoppedBy(script, QStringLiteral("bomb"), ScriptEnd::OverMemory);
    }

    // MEASURED, not chosen: a string doubled without bound is NOT a memory bomb in QuickJS-ng. `s += s` builds a rope,
    // so the string reaches the engine's length limit holding under 200 KB. Under 0.16 that limit was a RangeError the
    // `catch` swallowed, and the CLOCK ended the run (OverTime, the document's scripts stopped). Since 0.18 it is an
    // InternalError, which no script can catch (upstream #1814): the run ends at once as the script's own exception --
    // no budget was passed, so nothing is stopped (D9-13), and the next event runs. Read at the upgrade to 0.19.0, Stage
    // 9 guide I-08: 0 ms, 179,041 bytes held.
    FieldScript rope;
    const ScriptResult r = runGuarded(rope, QStringLiteral("var s = 'x'; for (;;) { try { s += s; } catch (e) {} }"), QStringLiteral("rope"));
    INFO(describe(r).toStdString() << "; " << rope.bytesInUse() << " bytes held");
    CHECK(r.end == ScriptEnd::Threw);
    CHECK(r.message.contains(QStringLiteral("string too long")));
    CHECK(r.elapsed < rope.budget().event);
    CHECK(rope.bytesInUse() < rope.budget().memoryBytes / 16);
    CHECK_FALSE(rope.stopped());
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
    // T7 AMENDS THIS LIST: `console` is now a host object (core/forms/HostSurface.def), so it left the list; what it
    // can do -- println to the log, show, hide and clear doing nothing -- is the table's, and A-49 holds it there.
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
                   QStringLiteral("['std', 'os', 'print', 'scriptArgs', 'performance', 'atob', 'btoa', 'setTimeout', "
                                  "'setInterval', 'require', 'process', 'fetch', 'XMLHttpRequest', 'WebAssembly', 'Worker', "
                                  "'navigator', 'gc', 'bjson'].filter(n => n in globalThis).join(',')"),
                   QStringLiteral("globals"));
    INFO(describe(r).toStdString());
    CHECK(r.end == ScriptEnd::Completed);
    CHECK(r.value.isEmpty());
    CHECK_FALSE(script.stopped());
}

// =====================================================================================================================
// STAGE 9 T7 -- THE HOST (D9-14, D9-15, D9-16)
// =====================================================================================================================

using rawpage::core::FieldId;
using rawpage::core::FieldOption;
using rawpage::core::FieldType;
using rawpage::core::FieldValue;
using rawpage::core::ValueForm;
using rawpage::core::forms::BlockedCall;
using rawpage::core::forms::DocumentScripts;
using rawpage::core::forms::ScriptAlert;
using rawpage::core::forms::ScriptAnswer;
using rawpage::core::forms::ScriptEvent;
using rawpage::core::forms::ScriptField;
using rawpage::core::forms::ScriptForm;
using rawpage::core::forms::ScriptThread;

namespace {

ScriptField fieldOf(const QString& name, FieldType type, const QString& value = QString())
{
    static long long next = 100;
    ScriptField f;
    f.id = FieldId::ofObject(next++);
    f.name = name;
    f.type = type;
    f.value = type == FieldType::CheckBox || type == FieldType::RadioButton
                  ? FieldValue{ValueForm::Name, {value.isEmpty() ? QStringLiteral("Off") : value}}
                  : FieldValue{ValueForm::Text, {value}};
    f.page = 0;
    f.annotationFlags = 4;   // Print
    return f;
}

ScriptForm formOf(std::vector<ScriptField> fields, const QString& document = QStringLiteral("test.pdf"))
{
    ScriptForm form;
    form.document = document;
    form.pageCount = 1;
    form.fields = std::move(fields);
    return form;
}

ScriptEvent eventFor(const ScriptForm& form, const QString& target, const QString& name, const QString& trigger)
{
    ScriptEvent event;
    event.name = name;
    event.trigger = trigger;
    event.target = form.find(target);
    if (event.target) event.value = form.fields[*event.target].value.first();
    return event;
}

ScriptAnswer dispatchGuarded(FieldScript& script, const ScriptForm& form, const ScriptEvent& event, const QString& source,
                             const QString& name = QStringLiteral("test"))
{
    ScriptAnswer answer;
    guarded(qPrintable(name), [&] { answer = script.dispatch(form, event, source, name); });
    return answer;
}

QString describe(const ScriptAnswer& answer)
{
    QString text = describe(answer.result);
    for (const BlockedCall& call : answer.blocked) text += QStringLiteral(" [blocked %1]").arg(call.member);
    return text;
}

// A field's value as a run left it, from the changes it collected; nothing if it set none.
std::optional<QString> changedValue(const ScriptAnswer& answer, const QString& field, const ScriptForm& form)
{
    const std::optional<std::size_t> index = form.find(field);
    for (const auto& change : answer.changes)
        if (index && change.field == *index && change.value) return change.value->items.join(QLatin1Char(','));
    return std::nullopt;
}

std::optional<QString> changedProperty(const ScriptAnswer& answer, const QString& field, const ScriptForm& form, const QString& property)
{
    const std::optional<std::size_t> index = form.find(field);
    for (const auto& change : answer.changes) {
        if (!index || change.field != *index) continue;
        const auto it = change.properties.find(property);
        if (it != change.properties.end()) return it->second;
    }
    return std::nullopt;
}

QJsonObject label(const char* file)
{
    QFile in(QStringLiteral(RAWPAGE_CORPUS_DIR "/labels/") + QLatin1String(file));
    REQUIRE(in.open(QIODevice::ReadOnly));
    return QJsonDocument::fromJson(in.readAll()).object();
}

// The table, as the compiler reads it (convention 8): every row.
struct TableRow {
    const char* object;
    const char* member;
    const char* kind;
};

const std::vector<TableRow>& tableRows()
{
    static const std::vector<TableRow> rows = {
#define RAWPAGE_HOST_MEMBER(Id, Member, Kind, Effect, Reference) {#Id, Member, #Kind},
#include "core/forms/HostSurface.def"
    };
    return rows;
}

// The expression that reaches a row's object.
QString objectExpression(const QString& object)
{
    if (object == QLatin1String("Doc")) return QStringLiteral("this");
    if (object == QLatin1String("Field")) return QStringLiteral("this.getField('t')");
    if (object == QLatin1String("Event")) return QStringLiteral("event");
    if (object == QLatin1String("Global")) return QStringLiteral("globalThis");
    if (object == QLatin1String("Any")) return QStringLiteral("app");
    return object.toLower();   // App, Util, Color, Display, Console
}

} // namespace

// ---- §3.3 rows 18 to 21, from the hostile fixture's own labels ---------------------------------------------------------

TEST_CASE("fieldscript every hostile script is blocked or stopped and reported by name", "[9][fieldscript][9-A-47][run-serial]")
{
    const QJsonObject hostile = label("forms-scripts-hostile.json");
    std::vector<ScriptField> fields;
    for (const QJsonValue row : hostile.value(QStringLiteral("hostile")).toArray())
        fields.push_back(fieldOf(row.toObject().value(QStringLiteral("field")).toString(), FieldType::PushButton));
    fields.push_back(fieldOf(QStringLiteral("log"), FieldType::Text));
    const ScriptForm form = formOf(fields, QStringLiteral("scripts-hostile.pdf"));

    int blocked = 0;
    for (const QJsonValue value : hostile.value(QStringLiteral("hostile")).toArray()) {
        const QJsonObject row = value.toObject();
        const QString field = row.value(QStringLiteral("field")).toString();
        const QString outcome = row.value(QStringLiteral("outcome")).toString();
        FieldScript script;   // each its own document: a stop is the document's
        const ScriptAnswer a = dispatchGuarded(script, form, eventFor(form, field, QStringLiteral("Mouse Up"), QStringLiteral("A")),
                                               row.value(QStringLiteral("script")).toString(), field);
        INFO(field.toStdString() << ": " << describe(a).toStdString());
        if (outcome == QLatin1String("blocked")) {   // row 18
            ++blocked;
            CHECK(a.result.end == ScriptEnd::Threw);
            REQUIRE(a.blocked.size() == 1);
            CHECK(a.blocked.front() == BlockedCall{row.value(QStringLiteral("member")).toString(), QStringLiteral("scripts-hostile.pdf"),
                                                   field, QStringLiteral("A")});
            CHECK(a.result.message.contains(row.value(QStringLiteral("member")).toString()));
            CHECK_FALSE(script.stopped());
        } else if (outcome.contains(QLatin1String("event budget"))) {   // row 19
            CHECK(a.result.end == ScriptEnd::OverTime);
            CHECK(ms(a.result.elapsed) <= 300ms);
            CHECK(script.stopped());
        } else if (outcome.contains(QLatin1String("memory"))) {   // row 20
            // Whichever budget comes first (the label's words since T7): either way inside the event's bound -- the
            // allocator keeps the clock -- and the heap inside its limit.
            CHECK((a.result.end == ScriptEnd::OverMemory || a.result.end == ScriptEnd::OverTime));
            CHECK(ms(a.result.elapsed) <= 300ms);
            CHECK(script.bytesInUse() <= script.budget().memoryBytes);
            CHECK(script.stopped());
        } else if (outcome.contains(QLatin1String("stack"))) {   // row 20
            CHECK(a.result.end == ScriptEnd::OverStack);
            CHECK(script.stopped());
        } else if (field == QLatin1String("throw")) {
            CHECK(a.result.end == ScriptEnd::Threw);
            CHECK(a.result.message == QStringLiteral("Error: hostile throw"));
            CHECK_FALSE(script.stopped());
        } else if (field == QLatin1String("escape")) {   // row 21, as a field's script meets it
            CHECK(a.result.end == ScriptEnd::Completed);
            CHECK(changedValue(a, QStringLiteral("log"), form) == QStringLiteral("undefined,undefined"));
            CHECK(a.blocked.empty());
        } else {
            FAIL("a hostile row this case does not know: " << field.toStdString());
        }
    }
    CHECK(blocked == 5);
}

TEST_CASE("fieldscript the formats rows again as a script reaches them", "[9][fieldscript][9-A-47]")
{
    // `corpus/labels/forms-formats.json`: each row's own action, run through the host with `event` as Acrobat sets it.
    const QJsonObject formats = label("forms-formats.json");
    std::vector<ScriptField> fields;
    for (const QJsonValue value : formats.value(QStringLiteral("rows")).toArray())
        fields.push_back(fieldOf(value.toObject().value(QStringLiteral("field")).toString(), FieldType::Text));
    fields.push_back(fieldOf(QStringLiteral("a"), FieldType::Text, QStringLiteral("2")));
    fields.push_back(fieldOf(QStringLiteral("b"), FieldType::Text, QStringLiteral("3")));
    const ScriptForm form = formOf(fields, QStringLiteral("formats.pdf"));

    FieldScript script;
    int rows = 0;
    for (const QJsonValue value : formats.value(QStringLiteral("rows")).toArray()) {
        const QJsonObject row = value.toObject();
        const QString field = row.value(QStringLiteral("field")).toString();
        const QJsonObject actions = row.value(QStringLiteral("actions")).toObject();
        const QString expect = row.value(QStringLiteral("expect")).toString();
        INFO("row " << row.value(QStringLiteral("row")).toInt() << " " << field.toStdString());
        ++rows;
        if (actions.contains(QStringLiteral("K"))) {
            for (const QJsonValue stroke : row.value(QStringLiteral("keystrokes")).toArray()) {
                const QJsonArray k = stroke.toArray();
                ScriptEvent event = eventFor(form, field, QStringLiteral("Keystroke"), QStringLiteral("K"));
                event.value = k[0].toString();
                event.change = k[1].toString();
                event.selStart = event.selEnd = static_cast<int>(event.value.size());
                const ScriptAnswer a = dispatchGuarded(script, form, event, actions.value(QStringLiteral("K")).toString());
                INFO(describe(a).toStdString() << " typing " << event.change.toStdString());
                CHECK(a.result.end == ScriptEnd::Completed);
                CHECK(a.rc == (k[2].toString() == QLatin1String("accepted")));
            }
            continue;
        }
        const bool validate = actions.contains(QStringLiteral("V"));
        const bool calculate = actions.contains(QStringLiteral("C"));
        const QString trigger = validate ? QStringLiteral("V") : calculate ? QStringLiteral("C") : QStringLiteral("F");
        ScriptEvent event = eventFor(form, field,
                                     validate    ? QStringLiteral("Validate")
                                     : calculate ? QStringLiteral("Calculate")
                                                 : QStringLiteral("Format"),
                                     trigger);
        event.value = row.value(QStringLiteral("in")).toString();
        event.willCommit = true;
        const ScriptAnswer a = dispatchGuarded(script, form, event, actions.value(trigger).toString());
        INFO(describe(a).toStdString());
        CHECK(a.result.end == ScriptEnd::Completed);
        if (expect == QLatin1String("refused")) {
            CHECK_FALSE(a.rc);
            CHECK(a.messageKey == QStringLiteral("forms.script.rangeBetween"));
        } else {
            CHECK(a.value == expect);
        }
        if (field == QLatin1String("sfn")) CHECK(a.native);   // row 14: evaluated with no engine (D9-15)
    }
    CHECK(rows == 22);
}

// ---- A-49: the table, and nothing outside it ---------------------------------------------------------------------------

TEST_CASE("fieldscript every member of the table answers", "[9][fieldscript][9-A-49]")
{
    // Each row of HostSurface.def reached on its own object: a Read reads, a Method is a function, a Write takes back
    // what it read. None is blocked. A row added to the table is exercised here with no line changed.
    const ScriptForm form = formOf({fieldOf(QStringLiteral("t"), FieldType::Text, QStringLiteral("x"))});
    FieldScript script;
    int rows = 0;
    for (const TableRow& row : tableRows()) {
        const QString object = objectExpression(QString::fromLatin1(row.object));
        const QString member = QString::fromLatin1(row.member);
        const QString kind = QString::fromLatin1(row.kind);
        QString source;
        if (kind == QLatin1String("Method"))
            source = QStringLiteral("typeof %1.%2 === 'function' ? 'ok' : 'not a function'").arg(object, member);
        else if (kind == QLatin1String("Read"))
            source = QStringLiteral("var v = %1.%2; 'ok'").arg(object, member);
        else
            source = QStringLiteral("var o = %1; o.%2 = o.%2; 'ok'").arg(object, member);
        const ScriptAnswer a = dispatchGuarded(script, form, eventFor(form, QStringLiteral("t"), QStringLiteral("Keystroke"), QStringLiteral("K")),
                                               source, member);
        INFO(row.object << "." << row.member << " (" << row.kind << "): " << describe(a).toStdString());
        CHECK(a.result.end == ScriptEnd::Completed);
        CHECK(a.result.value == QStringLiteral("ok"));
        CHECK(a.blocked.empty());
        ++rows;
    }
    CHECK(rows == static_cast<int>(tableRows().size()));
    CHECK(rows == 111);   // THE CENSUS, 111 rows at T7: a row added or taken out of the table is seen here, on purpose
}

TEST_CASE("fieldscript fifty Acrobat members outside the table are each blocked and named", "[9][fieldscript][9-A-49]")
{
    // Acrobat's own members a form's script commonly reaches -- each NOT in HostSurface.def -- read, never called: the
    // read alone is the blocked call. PLANT (A-49): answer any one of them in Impl::getProperty and this case is red.
    const std::vector<std::pair<QString, QString>> outside = {
        {"app.launchURL", ""}, {"app.setTimeOut", ""}, {"app.setInterval", ""}, {"app.clearTimeOut", ""},
        {"app.openDoc", ""}, {"app.execMenuItem", ""}, {"app.newDoc", ""}, {"app.browseForDoc", ""}, {"app.mailMsg", ""},
        {"app.response", ""}, {"app.addMenuItem", ""}, {"app.addToolButton", ""}, {"app.trustedFunction", ""},
        {"app.beginPriv", ""}, {"app.getPath", ""}, {"app.fs", ""}, {"app.media", ""},
        {"this.submitForm", "Doc.submitForm"}, {"this.mailDoc", "Doc.mailDoc"}, {"this.exportAsFDF", "Doc.exportAsFDF"},
        {"this.importAnFDF", "Doc.importAnFDF"}, {"this.saveAs", "Doc.saveAs"}, {"this.print", "Doc.print"},
        {"this.getURL", "Doc.getURL"}, {"this.addField", "Doc.addField"}, {"this.removeField", "Doc.removeField"},
        {"this.exportDataObject", "Doc.exportDataObject"}, {"this.addScript", "Doc.addScript"}, {"this.closeDoc", "Doc.closeDoc"},
        {"this.path", "Doc.path"}, {"this.URL", "Doc.URL"}, {"this.info", "Doc.info"},
        {"util.readFileIntoStream", ""}, {"util.stringFromStream", ""}, {"util.streamFromString", ""}, {"util.crackURL", ""},
        {"this.getField('t').setAction", "Field.setAction"}, {"this.getField('t').buttonImportIcon", "Field.buttonImportIcon"},
        {"this.getField('t').signatureSign", "Field.signatureSign"}, {"this.getField('t').setFocus", "Field.setFocus"},
        {"event.richValue", ""}, {"event.richChange", ""},
        {"Net.HTTP", ""}, {"SOAP.request", ""}, {"ADBC.getDataSourceList", ""}, {"search.query", ""}, {"identity.email", ""},
        {"security.getHandler", ""}, {"global.setPersistent", ""}, {"Collab.addStateModel", ""},
    };
    REQUIRE(outside.size() == 50);
    const ScriptForm form = formOf({fieldOf(QStringLiteral("t"), FieldType::Text)});
    FieldScript script;
    for (const auto& [expression, named] : outside) {
        const QString report = named.isEmpty() ? expression : named;
        const ScriptAnswer a = dispatchGuarded(script, form, eventFor(form, QStringLiteral("t"), QStringLiteral("Mouse Up"), QStringLiteral("U")),
                                               QStringLiteral("var x = %1;").arg(expression), QStringLiteral("probe"));
        INFO(expression.toStdString() << ": " << describe(a).toStdString());
        CHECK(a.result.end == ScriptEnd::Threw);
        REQUIRE(a.blocked.size() == 1);
        CHECK(a.blocked.front().member == report);
        CHECK(a.blocked.front().field == QStringLiteral("t"));
        CHECK(a.blocked.front().trigger == QStringLiteral("U"));
    }
    CHECK_FALSE(script.stopped());
}

TEST_CASE("fieldscript a host object can be neither extended nor emptied", "[9][fieldscript][9-A-49]")
{
    const ScriptForm form = formOf({fieldOf(QStringLiteral("t"), FieldType::Text)});
    FieldScript script;
    const ScriptEvent event = eventFor(form, QStringLiteral("t"), QStringLiteral("Keystroke"), QStringLiteral("K"));
    // A new member, a member deleted, a member defined, a read-only member written, a method assigned: each blocked
    // and named, WITH HOW (Stage 9 guide I-09: the fuzz body's TABLE invariant reads the access to tell a named member
    // refused a change from one refused a read, and the last row is the input that found it).
    using rawpage::core::forms::BlockedAccess;
    struct Attempt {
        QString source, member;
        BlockedAccess access;
    };
    const std::vector<Attempt> attempts = {
        {"app.launchURL = function () {};", "app.launchURL", BlockedAccess::Write},
        {"delete app.alert;", "app.alert", BlockedAccess::Delete},
        {"Object.defineProperty(util, 'printd', {value: 1});", "util.printd", BlockedAccess::Define},
        {"app.viewerType = 'Reader';", "app.viewerType", BlockedAccess::Write},
        {"this.getField('t').name = 'u';", "Field.name", BlockedAccess::Write},
        {"app.launchURL('https://example.invalid');", "app.launchURL", BlockedAccess::Read},
        {"var f = this.getField = display.hidden; this.getField('box');", "Doc.getField", BlockedAccess::Write},
    };
    for (const auto& [source, member, access] : attempts) {
        const ScriptAnswer a = dispatchGuarded(script, form, event, source);
        INFO(source.toStdString() << ": " << describe(a).toStdString());
        CHECK(a.result.end == ScriptEnd::Threw);
        REQUIRE(a.blocked.size() == 1);
        CHECK(a.blocked.front().member == member);
        CHECK(a.blocked.front().access == access);
    }
    // What JavaScript asks of any object answers without a report: `in`, a symbol, enumeration (nothing to list).
    const ScriptAnswer quiet = dispatchGuarded(script, form, event,
                                               QStringLiteral("['alert' in app, 'launchURL' in app, typeof app[Symbol.iterator], "
                                                              "Object.keys(app).length, String(app)].join(',')"));
    INFO(describe(quiet).toStdString());
    CHECK(quiet.result.value == QStringLiteral("true,false,undefined,0,[object app]"));
    CHECK(quiet.blocked.empty());
}

TEST_CASE("fieldscript the global object holds nothing the table does not name", "[9][fieldscript][9-A-49]")
{
    // The global object's own names, less the language's own, are EXACTLY the table's globals: a function added to the
    // global object outside the table is red here.
    FieldScript script;
    const ScriptAnswer a = dispatchGuarded(script, ScriptForm{}, ScriptEvent{}, QStringLiteral("Object.getOwnPropertyNames(globalThis).join(',')"));
    REQUIRE(a.result.end == ScriptEnd::Completed);
    static const std::set<QString> language = {
        "Object", "Function", "Error", "EvalError", "RangeError", "ReferenceError", "SyntaxError", "TypeError", "URIError",
        "InternalError", "AggregateError", "SuppressedError", "Iterator", "Array", "parseInt", "parseFloat", "isNaN", "isFinite",
        "queueMicrotask", "decodeURI", "decodeURIComponent", "encodeURI", "encodeURIComponent", "escape", "unescape", "Infinity",
        "NaN", "undefined", "Number", "Boolean", "String", "Math", "Reflect", "Symbol", "eval", "globalThis",
        "Date", "RegExp", "JSON", "Proxy", "Map", "Set", "WeakMap", "WeakSet", "ArrayBuffer", "SharedArrayBuffer",
        "Uint8ClampedArray", "Int8Array", "Uint8Array", "Int16Array", "Uint16Array", "Int32Array", "Uint32Array", "BigInt64Array",
        "BigUint64Array", "Float16Array", "Float32Array", "Float64Array", "DataView", "Atomics", "Promise", "WeakRef",
        "FinalizationRegistry", "BigInt", "DisposableStack", "AsyncDisposableStack"};
    std::set<QString> host;
    for (const TableRow& row : tableRows())
        if (QLatin1String(row.object) == QLatin1String("Global")) host.insert(QString::fromLatin1(row.member));
    for (const char* name : {"event", "app", "util", "color", "display", "console", "Net", "SOAP", "ADBC", "search", "identity",
                             "security", "spell", "TTS", "Collab", "global"})
        host.insert(QString::fromLatin1(name));
    std::set<QString> found;
    for (const QString& name : a.result.value.split(QLatin1Char(',')))
        if (!language.contains(name)) found.insert(name);
    INFO(a.result.value.toStdString());
    CHECK(found == host);
}

// ---- What the host does, member by member (each citing Adobe's reference) ------------------------------------------------

TEST_CASE("fieldscript fields read and write through the host", "[9][fieldscript][9-A-47]")
{
    ScriptField combo = fieldOf(QStringLiteral("choice"), FieldType::ComboBox, QStringLiteral("b"));
    combo.options = {FieldOption{"a", "Alpha"}, FieldOption{"b", "Beta"}};
    ScriptField box = fieldOf(QStringLiteral("agree"), FieldType::CheckBox);
    box.states = {QStringLiteral("Yes")};
    ScriptField amount = fieldOf(QStringLiteral("order.amount"), FieldType::Text, QStringLiteral("12.5"));
    amount.defaultValue = FieldValue{ValueForm::Text, {QStringLiteral("0")}};
    const ScriptForm form = formOf({fieldOf(QStringLiteral("name"), FieldType::Text, QStringLiteral("Ada")), combo, box, amount});
    FieldScript script;
    const ScriptEvent event = eventFor(form, QStringLiteral("name"), QStringLiteral("Mouse Up"), QStringLiteral("U"));
    const auto run = [&](const char* source) {
        const ScriptAnswer a = dispatchGuarded(script, form, event, QString::fromUtf8(source));
        INFO(source << ": " << describe(a).toStdString());
        CHECK(a.result.end == ScriptEnd::Completed);
        CHECK(a.blocked.empty());
        return a;
    };
    // "Field properties > value": a number's text reads as a Number; "type" says what the field is.
    CHECK(run("var f = this.getField('order.amount'); [typeof f.value, f.value + 1, f.type, f.name].join(',')").result.value
          == QStringLiteral("number,13.5,text,order.amount"));
    CHECK(run("this.getField('nowhere') === null").result.value == QStringLiteral("true"));   // "Doc methods > getField"
    CHECK(run("[this.numFields, this.getNthFieldName(1), this.documentFileName].join(',')").result.value
          == QStringLiteral("4,choice,test.pdf"));
    // A write is a change in the answer, and the next read of the same run sees it.
    ScriptAnswer a = run("var f = this.getField('name'); f.value = 'Grace'; f.value");
    CHECK(a.result.value == QStringLiteral("Grace"));
    CHECK(changedValue(a, QStringLiteral("name"), form) == QStringLiteral("Grace"));
    CHECK(a.changes.size() == 1);
    // "Field properties > display", "hidden", the colours ("color properties"), "textSize", "readonly".
    a = run("var f = this.getField('name'); f.display = display.noPrint; f.textColor = color.red; f.fillColor = ['G', 0.5];"
            "f.readonly = true; f.textSize = 12; [f.display, f.hidden, f.textColor.join(' '), f.readonly].join(',')");
    CHECK(a.result.value == QStringLiteral("2,false,RGB 1 0 0,true"));
    CHECK(changedProperty(a, QStringLiteral("name"), form, QStringLiteral("display")) == QStringLiteral("2"));
    CHECK(changedProperty(a, QStringLiteral("name"), form, QStringLiteral("textColor")) == QStringLiteral("RGB 1 0 0"));
    CHECK(changedProperty(a, QStringLiteral("name"), form, QStringLiteral("fillColor")) == QStringLiteral("G 0.5"));
    CHECK(changedProperty(a, QStringLiteral("name"), form, QStringLiteral("readonly")) == QStringLiteral("true"));
    CHECK(changedProperty(a, QStringLiteral("name"), form, QStringLiteral("textSize")) == QStringLiteral("12"));
    CHECK(run("this.getField('name').hidden = true; this.getField('name').display").result.value == QStringLiteral("1"));
    // "Field methods > checkThisBox", "isBoxChecked"; "getItemAt", "numItems", "currentValueIndices", "setItems".
    a = run("var b = this.getField('agree'); b.checkThisBox(0, true); [b.isBoxChecked(0), b.value].join(',')");
    CHECK(a.result.value == QStringLiteral("true,Yes"));
    CHECK(changedValue(a, QStringLiteral("agree"), form) == QStringLiteral("Yes"));
    CHECK(run("var c = this.getField('choice'); [c.numItems, c.getItemAt(0, false), c.getItemAt(1), c.currentValueIndices].join(',')")
              .result.value
          == QStringLiteral("2,Alpha,b,1"));
    CHECK(run("var c = this.getField('choice'); c.currentValueIndices = 0; c.value").result.value == QStringLiteral("a"));
    // Stage 9 guide I-10: an index no option has, however far out, chooses nothing -- range-checked before any cast
    // (UBSan's float-cast-overflow is the Linux half; here, that the answer stays defined); -0.5 truncates to option 0.
    CHECK(run("var c = this.getField('choice'); c.currentValueIndices = 1e20; c.currentValueIndices").result.value
          == QStringLiteral("-1"));
    CHECK(run("var c = this.getField('choice'); c.currentValueIndices = NaN; c.currentValueIndices").result.value
          == QStringLiteral("-1"));
    CHECK(run("var c = this.getField('choice'); c.currentValueIndices = [1e300, -1e300, 0]; c.value").result.value
          == QStringLiteral("a"));
    CHECK(run("var c = this.getField('choice'); c.currentValueIndices = -0.5; c.value").result.value == QStringLiteral("a"));
    a = run("var c = this.getField('choice'); c.setItems([['One', '1'], 'Two']); [c.numItems, c.getItemAt(0, false), c.getItemAt(1)].join(',')");
    CHECK(a.result.value == QStringLiteral("2,One,Two"));
    CHECK(changedProperty(a, QStringLiteral("choice"), form, QStringLiteral("items"))
          == QStringLiteral("[[\"1\",\"One\"],[\"Two\",\"Two\"]]"));
    // "Doc methods > resetForm": each field to its default -- a field with none to empty.
    a = run("this.resetForm(['order']); this.getField('order.amount').value");
    CHECK(a.result.value == QStringLiteral("0"));
    CHECK(a.changes.size() == 1);
    CHECK(run("this.resetForm(); [this.getField('name').value, this.getField('choice').value].join('|')").result.value == QStringLiteral("|"));
    // "Doc methods > calculateNow" is asked for -- the cascade is T8's.
    CHECK(run("this.calculateNow();").calculateAsked);
}

TEST_CASE("fieldscript event, app, util, color and console through the host", "[9][fieldscript][9-A-47]")
{
    const ScriptForm form = formOf({fieldOf(QStringLiteral("t"), FieldType::Text, QStringLiteral("abc"))});
    FieldScript script;
    ScriptEvent event = eventFor(form, QStringLiteral("t"), QStringLiteral("Keystroke"), QStringLiteral("K"));
    event.change = QStringLiteral("x");
    event.selStart = 1;
    event.selEnd = 2;
    const auto run = [&](const char* source) {
        const ScriptAnswer a = dispatchGuarded(script, form, event, QString::fromUtf8(source));
        INFO(source << ": " << describe(a).toStdString());
        CHECK(a.result.end == ScriptEnd::Completed);
        CHECK(a.blocked.empty());
        return a;
    };
    // "event properties": what the event is, its target, AFMergeChange over it.
    CHECK(run("[event.type, event.name, event.targetName, event.target.name, event.value, event.change, event.willCommit, "
              "AFMergeChange(event)].join(',')")
              .result.value
          == QStringLiteral("Field,Keystroke,t,t,abc,x,false,axc"));
    ScriptAnswer a = run("event.rc = false; event.change = 'Y'; event.selStart = 0;");
    CHECK_FALSE(a.rc);
    CHECK(a.change == QStringLiteral("Y"));
    CHECK(a.selStart == 0);
    // "app properties": what RawPage says it is.
    CHECK(run("[app.viewerType, app.viewerVariation, app.viewerVersion, app.language].join(',')").result.value
          == QStringLiteral("Exchange,Full,21,ENU"));
    // "color methods > convert": the reference's example, color.red in CMYK; "equal".
    CHECK(run("color.convert(color.red, 'CMYK').join(',')").result.value == QStringLiteral("CMYK,0,1,1,0"));
    CHECK(run("[color.equal(color.black, ['G', 0]), color.equal(color.red, color.blue)].join(',')").result.value
          == QStringLiteral("true,false"));
    // "util methods": printd over a Date scand made; scand's null; printx; printf.
    CHECK(run("util.printd('yyyy-mm-dd', util.scand('mm/dd/yyyy', '12/27/2026'))").result.value == QStringLiteral("2026-12-27"));
    CHECK(run("util.scand('yyyy-mm-dd', 'never') === null").result.value == QStringLiteral("true"));
    CHECK(run("util.printx('9 (999) 999-9999', 'aaa14159697489zzz')").result.value == QStringLiteral("1 (415) 969-7489"));
    CHECK(run("util.printf('%,0.2f', 1234567.891)").result.value == QStringLiteral("1,234,567.89"));
    // "console methods > println": to the answer and the log; show and clear do nothing.
    a = run("console.show(); console.println('one'); console.println(2); console.clear();");
    CHECK(a.console == QStringList{"one", "2"});
    // An AF function a script calls over the event: AFNumber_Format sets event.value.
    event.name = QStringLiteral("Format");
    event.value = QStringLiteral("1234.5");
    CHECK(run("AFNumber_Format(2, 0, 0, 0, '', true); event.value").result.value == QStringLiteral("1,234.50"));
}

TEST_CASE("fieldscript simplified field notation is evaluated with no engine", "[9][fieldscript][9-A-48]")
{
    // D9-15: a Calculate whose script carries BVCALC ... EVCALC is answered natively -- whatever the JavaScript after it
    // says -- and a name the form lacks is said (D9-18).
    const ScriptForm form = formOf({fieldOf(QStringLiteral("a"), FieldType::Text, QStringLiteral("2")),
                                    fieldOf(QStringLiteral("b"), FieldType::Text, QStringLiteral("3")),
                                    fieldOf(QStringLiteral("total"), FieldType::Text)});
    FieldScript script;
    const ScriptEvent event = eventFor(form, QStringLiteral("total"), QStringLiteral("Calculate"), QStringLiteral("C"));
    ScriptAnswer a = dispatchGuarded(script, form, event, QStringLiteral("/** BVCALC a * (b + 1) EVCALC **/ event.value = 'not this'"));
    CHECK(a.native);
    CHECK(a.value == QStringLiteral("8"));
    a = dispatchGuarded(script, form, event, QStringLiteral("/** BVCALC a + gone EVCALC **/"));
    CHECK(a.value == QStringLiteral("2"));
    CHECK(a.missing == QStringList{"gone"});
}

// ---- A-51: document-level scripts --------------------------------------------------------------------------------------

TEST_CASE("fieldscript document-level scripts define what a field's script calls", "[9][fieldscript][9-A-51]")
{
    // The invoice's own: `taxRate` from /Names /JavaScript, then its tax and total, from its labels.
    const QJsonObject invoice = label("forms-invoice.json");
    std::vector<ScriptField> fields;
    QString taxScript;
    QString totalScript;
    for (const QJsonValue value : invoice.value(QStringLiteral("fields")).toArray()) {
        const QJsonObject f = value.toObject();
        const QString name = f.value(QStringLiteral("name")).toString();
        fields.push_back(fieldOf(name, FieldType::Text, name == QLatin1String("subtotal") ? QStringLiteral("65") : QString()));
        const QJsonObject actions = f.value(QStringLiteral("actions")).toObject();
        if (name == QLatin1String("tax")) taxScript = actions.value(QStringLiteral("C")).toString();
        if (name == QLatin1String("total")) totalScript = actions.value(QStringLiteral("C")).toString();
    }
    ScriptForm form = formOf(fields, QStringLiteral("invoice.pdf"));
    FieldScript script;
    // Before the document's scripts have run, the field's script finds no taxRate -- the order D9-16 exists for.
    ScriptAnswer a = dispatchGuarded(script, form, eventFor(form, QStringLiteral("tax"), QStringLiteral("Calculate"), QStringLiteral("C")),
                                     taxScript);
    CHECK(a.result.end == ScriptEnd::Threw);
    CHECK(a.result.message.startsWith(QStringLiteral("ReferenceError")));

    const QJsonObject scripts = invoice.value(QStringLiteral("documentScripts")).toObject();
    REQUIRE(scripts.size() == 1);
    ScriptEvent open;
    open.type = QStringLiteral("Doc");
    open.name = QStringLiteral("Open");
    open.trigger = QStringLiteral("taxRate");
    a = dispatchGuarded(script, form, open, scripts.value(QStringLiteral("taxRate")).toString(), QStringLiteral("taxRate"));
    REQUIRE(a.result.end == ScriptEnd::Completed);
    a = dispatchGuarded(script, form, eventFor(form, QStringLiteral("tax"), QStringLiteral("Calculate"), QStringLiteral("C")), taxScript);
    INFO(describe(a).toStdString());
    CHECK(a.result.end == ScriptEnd::Completed);
    CHECK(a.value == QStringLiteral("6.5"));   // the label's first input set: subtotal 65, taxRate 0.1 in 2026 or later
    form.fields[*form.find(QStringLiteral("tax"))].value = FieldValue{ValueForm::Text, {QStringLiteral("6.5")}};
    a = dispatchGuarded(script, form, eventFor(form, QStringLiteral("total"), QStringLiteral("Calculate"), QStringLiteral("C")),
                        totalScript);
    CHECK(a.native);
    CHECK(a.value == QStringLiteral("71.5"));
}

// ---- A-52: scripts off ---------------------------------------------------------------------------------------------------

TEST_CASE("fieldscript with scripts off a declaration is honoured and nothing else runs", "[9][fieldscript][9-A-52]")
{
    ScriptThread thread;
    const auto form = std::make_shared<const ScriptForm>(formOf({fieldOf(QStringLiteral("price"), FieldType::Text, QStringLiteral("1234.5")),
                                                                 fieldOf(QStringLiteral("a"), FieldType::Text, QStringLiteral("2")),
                                                                 fieldOf(QStringLiteral("b"), FieldType::Text, QStringLiteral("3"))}));
    std::vector<ScriptAnswer> answers;
    std::mutex lock;
    const std::uint64_t before = FieldScript::runsStarted();
    {
        DocumentScripts scripts(thread, QStringLiteral("off.pdf"));
        scripts.setEnabled(false);
        const auto collect = [&](const ScriptAnswer& a) {
            const std::lock_guard<std::mutex> hold(lock);
            answers.push_back(a);
        };
        const ScriptEvent format = eventFor(*form, QStringLiteral("price"), QStringLiteral("Format"), QStringLiteral("F"));
        const ScriptEvent calc = eventFor(*form, QStringLiteral("price"), QStringLiteral("Calculate"), QStringLiteral("C"));
        scripts.dispatch(form, format, QStringLiteral("AFNumber_Format(2, 0, 0, 0, \"$\", true);"), QStringLiteral("F"), collect);
        scripts.dispatch(form, calc, QStringLiteral("AFSimple_Calculate(\"SUM\", new Array (\"a\", \"b\"));"), QStringLiteral("C"), collect);
        scripts.dispatch(form, calc, QStringLiteral("/** BVCALC a * b EVCALC **/"), QStringLiteral("C"), collect);
        scripts.dispatch(form, format, QStringLiteral("event.value = 'scripted';"), QStringLiteral("F"), collect);
        scripts.dispatch(form, format, QStringLiteral("AFNumber_Format(2, 0, 0, 0, \"$\", true); app.alert('x');"), QStringLiteral("F"),
                         collect);
        thread.drain();
    }
    REQUIRE(answers.size() == 5);
    CHECK(answers[0].native);
    CHECK(answers[0].value == QStringLiteral("$1,234.50"));
    CHECK(answers[1].value == QStringLiteral("5"));
    CHECK(answers[2].value == QStringLiteral("6"));
    for (std::size_t i = 3; i < 5; ++i) {
        CHECK(answers[i].notRun);
        CHECK(answers[i].value == QStringLiteral("1234.5"));   // untouched
    }
    CHECK(FieldScript::runsStarted() == before);   // no engine run at all
}

// ---- A-53: app.alert -------------------------------------------------------------------------------------------------------

TEST_CASE("fieldscript an alert pauses the budget while the person reads", "[9][fieldscript][9-A-53][run-serial]")
{
    ScriptThread thread;
    const auto form = std::make_shared<const ScriptForm>(formOf({fieldOf(QStringLiteral("t"), FieldType::Text)}));
    std::optional<ScriptAnswer> answer;
    std::vector<ScriptAlert> shown;
    std::mutex lock;
    std::condition_variable changed;
    rawpage::core::WorkerThread responder;
    {
        DocumentScripts scripts(thread, QStringLiteral("alert.pdf"));
        // The presenter answers Yes TWO SECONDS later from another thread -- ten times the event's budget.
        scripts.setAlertPresenter([&](const ScriptAlert& alert, std::function<void(int)> reply) {
            {
                const std::lock_guard<std::mutex> hold(lock);
                shown.push_back(alert);
            }
            responder = rawpage::core::WorkerThread([reply = std::move(reply)] {
                QThread::msleep(2000);
                reply(4);
            });
        });
        scripts.dispatch(form, eventFor(*form, QStringLiteral("t"), QStringLiteral("Mouse Up"), QStringLiteral("U")),
                         QStringLiteral("var r = app.alert({cMsg: 'Sure?', nIcon: 2, nType: 2, cTitle: 'Check'}); "
                                        "var t = Date.now(); while (Date.now() - t < 100) {} r"),
                         QStringLiteral("U"), [&](const ScriptAnswer& a) {
                             const std::lock_guard<std::mutex> hold(lock);
                             answer = a;
                             changed.notify_all();
                         });
        std::unique_lock<std::mutex> hold(lock);
        REQUIRE(changed.wait_for(hold, 10s, [&] { return answer.has_value(); }));
    }
    responder.join();
    INFO(describe(answer->result).toStdString());
    CHECK(answer->result.end == ScriptEnd::Completed);
    CHECK(answer->result.value == QStringLiteral("4"));
    CHECK(ms(answer->result.elapsed) >= 2000ms);
    REQUIRE(shown.size() == 1);
    CHECK(shown.front().message == QStringLiteral("Sure?"));
    CHECK(shown.front().title == QStringLiteral("Check"));
    CHECK(shown.front().icon == 2);
    CHECK(shown.front().buttons == 2);
    REQUIRE(answer->alerts.size() == 1);
    CHECK(answer->alerts.front().answer == 4);
}

TEST_CASE("fieldscript an alert with no one to ask is answered OK", "[9][fieldscript][9-A-53]")
{
    // Headless (flow K): logged, and answered OK (convention 16) -- the script goes on.
    FieldScript script;
    const ScriptForm form = formOf({fieldOf(QStringLiteral("t"), FieldType::Text)});
    const ScriptAnswer a = dispatchGuarded(script, form, eventFor(form, QStringLiteral("t"), QStringLiteral("Mouse Up"), QStringLiteral("U")),
                                           QStringLiteral("app.alert('Hello', 3) + 1"));
    CHECK(a.result.value == QStringLiteral("2"));
    REQUIRE(a.alerts.size() == 1);
    CHECK(a.alerts.front().message == QStringLiteral("Hello"));
    CHECK(a.alerts.front().icon == 3);
}

TEST_CASE("fieldscript a window that goes with an alert open does not hold the script thread", "[9][fieldscript][9-A-53]")
{
    ScriptThread thread;
    const auto form = std::make_shared<const ScriptForm>(formOf({fieldOf(QStringLiteral("t"), FieldType::Text)}));
    std::atomic<bool> asked{false};
    std::atomic<bool> answered{false};
    {
        DocumentScripts scripts(thread, QStringLiteral("closing.pdf"));
        scripts.setAlertPresenter([&](const ScriptAlert&, std::function<void(int)>) { asked = true; });   // never answers
        scripts.dispatch(form, eventFor(*form, QStringLiteral("t"), QStringLiteral("Mouse Up"), QStringLiteral("U")),
                         QStringLiteral("app.alert('stay')"), QStringLiteral("U"), [&](const ScriptAnswer&) { answered = true; });
        for (int i = 0; i < 1000 && !asked; ++i) QThread::msleep(5);
        REQUIRE(asked);
    }   // the handle goes: the wait ends, Cancel; its answer is dropped
    guarded("drain after a closed window", [&] { thread.drain(); });
    CHECK_FALSE(answered);
}

// ---- A-55: no script off the script thread -----------------------------------------------------------------------------

TEST_CASE("fieldscript a bound runtime refuses every other thread", "[9][fieldscript][9-A-55]")
{
    FieldScript script;
    std::optional<ScriptResult> own;
    rawpage::core::WorkerThread scriptThread([&] {
        script.bindToCurrentThread();
        own = script.run(QStringLiteral("1 + 1"), QStringLiteral("own"));
    });
    scriptThread.join();
    REQUIRE(own);
    CHECK(own->end == ScriptEnd::Completed);   // THE CONTROL: on its own thread it runs

    const std::uint64_t before = FieldScript::wrongThreadCalls();
    const ScriptResult other = script.run(QStringLiteral("1 + 1"), QStringLiteral("other"));   // this thread is not its own
    CHECK(other.end == ScriptEnd::NotRun);
    CHECK(other.message == QStringLiteral("wrong thread"));
    CHECK(FieldScript::wrongThreadCalls() == before + 1);
    CHECK_FALSE(script.stopped());
}

TEST_CASE("fieldscript a document's events run on the script thread in order", "[9][fieldscript][9-A-55]")
{
    ScriptThread thread;
    const auto form = std::make_shared<const ScriptForm>(formOf({fieldOf(QStringLiteral("t"), FieldType::Text)}));
    QStringList order;
    std::atomic<int> offThread{0};
    {
        DocumentScripts scripts(thread, QStringLiteral("order.pdf"));
        for (int i = 0; i < 20; ++i) {
            scripts.dispatch(form, ScriptEvent{}, QStringLiteral("var n = (typeof n === 'number' ? n : 0) + 1; n"), QStringLiteral("count"),
                             [&](const ScriptAnswer& a) {
                                 if (!thread.isCurrent()) ++offThread;
                                 order.push_back(a.result.value);
                             });
        }
        thread.drain();
        CHECK_FALSE(thread.isCurrent());
    }
    CHECK(offThread == 0);
    REQUIRE(order.size() == 20);
    CHECK(order.front() == QStringLiteral("1"));
    CHECK(order.back() == QStringLiteral("20"));
}

// ---- A-54: fuzz_field_script's body, replayed ----------------------------------------------------------------------------

TEST_CASE("fieldscript the fuzz body holds over its seeds and seeded random scripts", "[9][fieldscript][9-A-54][run-serial]")
{
    // The libFuzzer target runs on Linux only (D2-5); this runs the SAME body (`tests/fuzz/FieldScriptFuzzBody.h`) over
    // its seeds and 400 seeded inputs -- half random bytes, half token soup built to reach the host. Not fuzzing: a
    // fixed seed and a fixed count, so a run is reproducible and a Linux finding can be replayed here.
    const auto once = [](const QByteArray& input, const char* what) {
        rawpage::fuzz::FieldScriptVerdict verdict;
        guarded(what, [&] {
            verdict = rawpage::fuzz::fieldScriptFuzzOnce(reinterpret_cast<const std::uint8_t*>(input.constData()),
                                                          static_cast<std::size_t>(input.size()));
        });
        // The reason in the assertion's own message -- an UNSCOPED_INFO after the CHECK attached to nothing.
        INFO(what << ": " << input.toStdString() << " -- " << verdict.failure);
        CHECK(verdict.ok);
        return verdict;
    };
    int seeds = 0, blocked = 0, changes = 0, stopped = 0;
    const QDir dir(QStringLiteral(RAWPAGE_FUZZ_SEEDS_DIR "/field-script"));
    for (const QString& name : dir.entryList({QStringLiteral("*.js")}, QDir::Files, QDir::Name)) {
        QFile file(dir.filePath(name));
        REQUIRE(file.open(QIODevice::ReadOnly));
        const rawpage::fuzz::FieldScriptVerdict v = once(file.readAll(), qPrintable(name));
        ++seeds;
        blocked += v.blocked;
        changes += v.changes;
        stopped += v.stopped ? 1 : 0;
    }
    CHECK(seeds >= 70);
    CHECK(blocked >= 5);   // the hostile seeds
    CHECK(changes >= 1);   // the host seeds
    CHECK(stopped >= 3);   // the loop, the allocation and the recursion

    std::mt19937 random(20261230);
    for (int round = 0; round < 200; ++round) {
        QByteArray bytes(static_cast<qsizetype>(1 + random() % 200), '\0');
        for (char& b : bytes) b = static_cast<char>(random());
        once(bytes, "random bytes");
    }
    static const char* const tokens[] = {
        "app.", "this.", "this.getField('t').", "this.getField('box').", "this.getField('choice').", "event.", "util.",
        "color.", "display.", "console.", "Net.", "global.", "value", "change", "rc", "alert", "printd", "printf",
        "printx", "scand", "setItems", "checkThisBox", "resetForm", "currentValueIndices", "textColor", "display",
        "launchURL", "submitForm", "red", "convert", "AFNumber_Format", "AFDate_FormatEx", "AFSimple_Calculate",
        "AFSpecial_KeystrokeEx", "AFMergeChange", "AFParseDateEx", "(", ")", "[", "]", ",", ";", "=", "+", "'x'",
        "'yyyy-mm-dd'", "'%,1.2f'", "'999-AAA'", "1", "-1", "0.5", "1e308", "null", "undefined", "true", "new Date()",
        "event", " ", "delete ", "Object.defineProperty(app, 'x', {})", "'SUM'", "['a', 'b']"};
    for (int round = 0; round < 200; ++round) {
        QByteArray script(1, static_cast<char>('0' + random() % 16));
        const int length = 1 + static_cast<int>(random() % 24);
        for (int i = 0; i < length; ++i) script += tokens[random() % (sizeof(tokens) / sizeof(tokens[0]))];
        once(script, "token soup");
    }
}
