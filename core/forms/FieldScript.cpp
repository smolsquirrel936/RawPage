// core/forms/FieldScript.cpp -- see the header for what the walls are and why. Notes here are about HOW.
//
// THE ALLOCATOR. QuickJS-ng takes its memory through a table of functions (JS_NewRuntime2). Ours puts a 16-byte header
// before each block holding its size, counts what is live, and refuses -- returning null, which the engine turns into
// its "out of memory" exception -- any request that would take the runtime past the budget, recording the refusal in
// `memoryRefused`. The interrupt handler reads that flag, so a script that catches the exception and carries on is
// ended at the next poll and reported as OverMemory, not as the time it went on to waste. The engine's own
// JS_SetMemoryLimit is not used: it would refuse just the same, but say so only through that catchable exception.
//
// THE CLOCK. The interrupt handler runs every 10,000 bytecode operations and inside the regular-expression matcher's
// backtracking (lre_check_timeout); it compares the steady clock with the run's deadline. Its "interrupted" error is
// uncatchable by design, so `try {} catch {}` around a loop does not save it.
//
// CLASSIFYING AN END reads the exception while the deadline still stands: an exception object is the script's own and
// its `message` or `toString` may be a getter that loops. A RangeError whose message is the engine's stack-overflow text
// is OverStack -- a script can forge one, and in doing so only stops its own document's scripts.

#include "core/forms/FieldScript.h"

#include <quickjs.h>

#include <QByteArray>

#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <cstring>
#include <limits>

namespace rawpage::core::forms {

const char* scriptEndName(ScriptEnd end)
{
    switch (end) {
    case ScriptEnd::Completed:  return "completed";
    case ScriptEnd::Threw:      return "threw";
    case ScriptEnd::OverTime:   return "over-time";
    case ScriptEnd::OverMemory: return "over-memory";
    case ScriptEnd::OverStack:  return "over-stack";
    case ScriptEnd::NotRun:     return "not-run";
    }
    return "?";
}

namespace {

using Clock = std::chrono::steady_clock;

// One block's header: its size. 16 bytes so that what follows keeps malloc's alignment on every target we build.
constexpr std::size_t kHeader = 16;
static_assert(kHeader >= sizeof(std::size_t) && kHeader % alignof(std::max_align_t) == 0);

struct Accounts {
    std::size_t limit = 0;
    std::size_t used = 0;
    bool refused = false;
};

bool admits(Accounts& accounts, std::size_t more)
{
    if (more > accounts.limit || accounts.used > accounts.limit - more) {
        accounts.refused = true;
        return false;
    }
    return true;
}

std::size_t& sizeOf(void* base) { return *static_cast<std::size_t*>(base); }

void* blockOf(void* base) { return static_cast<char*>(base) + kHeader; }

void* baseOf(const void* block) { return const_cast<char*>(static_cast<const char*>(block)) - kHeader; }

void* jsMalloc(void* opaque, std::size_t size)
{
    auto& accounts = *static_cast<Accounts*>(opaque);
    if (size > std::numeric_limits<std::size_t>::max() - kHeader || !admits(accounts, size)) return nullptr;
    void* base = std::malloc(size + kHeader);
    if (!base) return nullptr;
    sizeOf(base) = size;
    accounts.used += size;
    return blockOf(base);
}

void* jsCalloc(void* opaque, std::size_t count, std::size_t size)
{
    if (size != 0 && count > std::numeric_limits<std::size_t>::max() / size) return nullptr;
    void* block = jsMalloc(opaque, count * size);
    if (block) std::memset(block, 0, count * size);
    return block;
}

void jsFree(void* opaque, void* block)
{
    if (!block) return;
    auto& accounts = *static_cast<Accounts*>(opaque);
    void* base = baseOf(block);
    accounts.used -= sizeOf(base);
    std::free(base);
}

void* jsRealloc(void* opaque, void* block, std::size_t size)
{
    if (!block) return jsMalloc(opaque, size);
    auto& accounts = *static_cast<Accounts*>(opaque);
    void* base = baseOf(block);
    const std::size_t old = sizeOf(base);
    if (size > old && !admits(accounts, size - old)) return nullptr;
    if (size > std::numeric_limits<std::size_t>::max() - kHeader) return nullptr;
    void* moved = std::realloc(base, size + kHeader);
    if (!moved) return nullptr;   // the old block stands, and is still counted
    sizeOf(moved) = size;
    accounts.used = accounts.used - old + size;
    return blockOf(moved);
}

std::size_t jsUsableSize(const void* block)
{
    return block ? sizeOf(baseOf(block)) : 0;
}

constexpr JSMallocFunctions kAllocator = {jsCalloc, jsMalloc, jsFree, jsRealloc, jsUsableSize};

const char kStackOverflow[] = "Maximum call stack size exceeded";

} // namespace

struct FieldScript::Impl {
    ScriptBudget budget;
    Accounts accounts;
    JSRuntime* runtime = nullptr;
    JSContext* context = nullptr;
    Clock::time_point deadline = Clock::time_point::max();
    bool timedOut = false;
    bool stopped = false;
    QString stoppedBy;
    ScriptEnd stoppedHow = ScriptEnd::NotRun;

    explicit Impl(ScriptBudget b) : budget(b) { accounts.limit = budget.memoryBytes; create(); }
    ~Impl() { destroy(); }

    static int onInterrupt(JSRuntime*, void* opaque)
    {
        auto& self = *static_cast<Impl*>(opaque);
        if (self.accounts.refused) return 1;
        if (Clock::now() >= self.deadline) {
            self.timedOut = true;
            return 1;
        }
        return 0;
    }

    void create()
    {
        runtime = JS_NewRuntime2(&kAllocator, &accounts);
        if (!runtime) return;
        JS_SetMaxStackSize(runtime, budget.stackBytes);
        JS_SetInterruptHandler(runtime, &Impl::onInterrupt, this);
        // No module loader: `import` of anything is refused by the engine itself.
        context = JS_NewContextRaw(runtime);
        // The LANGUAGE, as JS_NewContext adds it, less `performance` and `atob`/`btoa`, which are hosts' objects.
        if (!context || JS_AddIntrinsicBaseObjects(context) || JS_AddIntrinsicDate(context) || JS_AddIntrinsicEval(context)
            || JS_AddIntrinsicRegExp(context) || JS_AddIntrinsicJSON(context) || JS_AddIntrinsicProxy(context)
            || JS_AddIntrinsicMapSet(context) || JS_AddIntrinsicTypedArrays(context) || JS_AddIntrinsicPromise(context)
            || JS_AddIntrinsicWeakRef(context)) {
            destroy();
        }
    }

    void destroy()
    {
        if (context) JS_FreeContext(context);
        if (runtime) JS_FreeRuntime(runtime);
        context = nullptr;
        runtime = nullptr;
        // `used` is NOT zeroed: JS_FreeRuntime returns every block through jsFree, the runtime's own last, so a count
        // left above zero is the engine's leak and stays counted against the next runtime rather than hidden.
        accounts.refused = false;
    }

    // Reads a value as text, inside whatever deadline stands; an exception while reading reads as nothing.
    QString text(JSValueConst value)
    {
        std::size_t length = 0;
        const char* chars = JS_ToCStringLen(context, &length, value);
        if (!chars) {
            JS_FreeValue(context, JS_GetException(context));
            return {};
        }
        QString out = QString::fromUtf8(chars, static_cast<qsizetype>(length));
        JS_FreeCString(context, chars);
        return out;
    }

    bool isStackOverflow(JSValueConst error)
    {
        if (!JS_IsError(error)) return false;
        JSValue name = JS_GetPropertyStr(context, error, "name");
        JSValue message = JS_GetPropertyStr(context, error, "message");
        const bool overflow = text(name) == QLatin1String("RangeError") && text(message) == QLatin1String(kStackOverflow);
        JS_FreeValue(context, name);
        JS_FreeValue(context, message);
        return overflow;
    }

    ScriptResult ended(JSContext* where)
    {
        ScriptResult result;
        JSValue error = JS_GetException(where);
        if (accounts.refused) result.end = ScriptEnd::OverMemory;
        else if (timedOut) result.end = ScriptEnd::OverTime;
        else result.end = isStackOverflow(error) ? ScriptEnd::OverStack : ScriptEnd::Threw;
        // Reading the message runs no script once a budget has ended the run: the engine's own errors have plain
        // properties, and a script's getter is interrupted at once.
        result.message = text(error);
        JS_FreeValue(where, error);
        return result;
    }

    ScriptResult run(const QString& source, const QString& name, Clock::time_point cascadeDeadline)
    {
        ScriptResult result;
        if (!runtime) {
            result.message = QStringLiteral("no runtime");
            return result;
        }
        if (stopped) {
            result.message = stoppedBy;
            return result;
        }
        const Clock::time_point start = Clock::now();
        JS_UpdateStackTop(runtime);   // this thread's stack, which may not be the one that made the runtime
        deadline = std::min(start + budget.event, cascadeDeadline);
        timedOut = false;
        accounts.refused = false;

        const QByteArray code = source.toUtf8();   // JS_Eval reads one past the end: QByteArray's terminator
        const QByteArray file = name.toUtf8();
        JSValue value = JS_Eval(context, code.constData(), static_cast<std::size_t>(code.size()), file.constData(),
                                JS_EVAL_TYPE_GLOBAL);
        if (JS_IsException(value)) {
            result = ended(context);
        } else {
            // A promise's reactions belong to the event that queued them, and spend its budget.
            for (;;) {
                JSContext* job = nullptr;
                const int ran = JS_ExecutePendingJob(runtime, &job);
                if (ran > 0) continue;
                if (ran < 0) result = ended(job ? job : context);
                else {
                    result.end = ScriptEnd::Completed;
                    result.value = text(value);
                    if (accounts.refused || timedOut) result = ended(context);   // the completion value's own toString
                }
                break;
            }
        }
        JS_FreeValue(context, value);
        deadline = Clock::time_point::max();
        result.elapsed = Clock::now() - start;

        if (result.end == ScriptEnd::OverTime || result.end == ScriptEnd::OverMemory || result.end == ScriptEnd::OverStack) {
            stopped = true;
            stoppedBy = name;
            stoppedHow = result.end;
        }
        return result;
    }
};

FieldScript::FieldScript(ScriptBudget budget) : d(std::make_unique<Impl>(budget)) {}

FieldScript::~FieldScript() = default;

bool FieldScript::isValid() const { return d->runtime != nullptr; }

namespace {
std::atomic<std::uint64_t> runsStartedCount{0};
}

std::uint64_t FieldScript::runsStarted() noexcept { return runsStartedCount.load(std::memory_order_relaxed); }

ScriptResult FieldScript::run(const QString& source, const QString& name)
{
    return run(source, name, std::chrono::steady_clock::time_point::max());
}

ScriptResult FieldScript::run(const QString& source, const QString& name, std::chrono::steady_clock::time_point cascadeDeadline)
{
    runsStartedCount.fetch_add(1, std::memory_order_relaxed);
    return d->run(source, name, cascadeDeadline);
}

bool FieldScript::stopped() const { return d->stopped; }

QString FieldScript::stoppedBy() const { return d->stoppedBy; }

ScriptEnd FieldScript::stoppedHow() const { return d->stoppedHow; }

void FieldScript::runAgain()
{
    // A FRESH runtime: the run that was aborted may have left its globals half-built and its promise jobs still queued,
    // and neither may leak into the next event. What the document's own scripts define is the host's to run again (D9-16).
    d->destroy();
    d->create();
    d->stopped = false;
    d->stoppedBy.clear();
    d->stoppedHow = ScriptEnd::NotRun;
}

std::size_t FieldScript::bytesInUse() const { return d->accounts.used; }

const ScriptBudget& FieldScript::budget() const { return d->budget; }

} // namespace rawpage::core::forms
