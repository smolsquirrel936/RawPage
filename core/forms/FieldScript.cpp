// core/forms/FieldScript.cpp -- see the header for what the walls are and why. Notes here are about HOW.
//
// THE ALLOCATOR. QuickJS-ng takes its memory through a table of functions (JS_NewRuntime2). Ours puts a 16-byte header
// before each block holding its size, counts what is live, and refuses -- returning null, which the engine turns into
// its "out of memory" exception -- any request that would take the runtime past the budget, recording the refusal in
// `memoryRefused`. The interrupt handler reads that flag, so a script that catches the exception and carries on is
// ended at the next poll and reported as OverMemory, not as the time it went on to waste. The engine's own
// JS_SetMemoryLimit is not used: it would refuse just the same, but say so only through that catchable exception.
//
// THE CLOCK. The interrupt handler runs once every 10,000 of the engine's polls, and inside the regular-expression
// matcher's backtracking (lre_check_timeout); it compares the steady clock with the run's deadline. Its "interrupted"
// error is uncatchable by design, so `try {} catch {}` around a loop does not save it. `app.alert` MOVES the deadline by
// the time the person took to answer (D9-13: the budget is paused while they read).
// WHERE THE ENGINE POLLS: at each bytecode branch and call, in a few loops of its own (six Array methods since 0.17),
// and -- by OUR patch to the engine (tools/ports/quickjs-ng, Stage 9 guide I-08) -- at each indexed read of a sparse
// array or an array-like past the fast-array path, which is where every element-walking native spends its time.
// Without the patch `new Array(1e5).join("")` in a loop allocates nothing and runs no bytecode between two reads, and
// held the thread for seconds with the clock never read; `Array.prototype.reverse.call({length: 1e15})`, for ever.
// AND THE ALLOCATOR KEEPS THE CLOCK TOO (T7, found by guide A-54's replay in x64-debug): a loop of few operations whose
// each one is long native work -- `a.push(new Array(100000).join("x"))` -- reached the MEMORY limit after 640 turns
// without the interrupt handler being asked once, 1,050 ms and more past a 50 ms budget in the unoptimized engine. Native
// work allocates even where it runs no bytecode, so past the deadline the allocator refuses (`Accounts::late`), the
// engine throws, and the next poll -- reached at once, the loop now failing fast -- ends the run as OverTime.
// ONLY A LARGE REQUEST IS REFUSED FOR TIME (`kLateFloor`, 64 KiB): the buffers native work grows. A first shape refused
// every allocation past the deadline, and the engine then could not build its own errors -- the uncatchable
// "interrupted" one included, which became a catchable out-of-memory error that a `try {} catch {}` loop outlived
// (x64-debug, T2's third bomb, intermittently past the 10 s watchdog). A small request is never refused for time.
// The floor is the allocator's half only: native work whose blocks stay under it is the engine patch's to end (I-08,
// whose input pushed 20 KB strings).
// `ended` disarms the allocator's copy before reading the exception's text, so an ended run keeps its message; the
// interrupt handler's deadline still stands over a getter that loops.
//
// CLASSIFYING AN END reads the exception while the deadline still stands: an exception object is the script's own and
// its `message` or `toString` may be a getter that loops. A RangeError whose message is the engine's stack-overflow text
// is OverStack -- a script can forge one, and in doing so only stops its own document's scripts.
//
// THE HOST (T7). Every host object is ONE class, `RawPageHost`, with EXOTIC behaviour: it has no property of its own, so
// the engine asks the class for every member read, write, `in`, `delete` and definition -- and the class answers from
// `HostSurface.def` (`kMembers`) or refuses. What a host object is -- the document, `app`, field 7 -- is packed into its
// opaque pointer (`HostRef`), so making one allocates nothing outside the counted heap. A method is one engine function
// per table row (`methods`), made the first time it is asked for, whose `this` says which object it was called on. The
// form a script reads and writes is a COPY (`Run::form`) of the snapshot it was dispatched with: a script that sets one
// field and reads it back sees its own write, and the snapshot the UI handed in is never touched.

#include "core/forms/FieldScript.h"

#include "core/Log.h"
#include "core/doc/FormModel.h"
#include "core/forms/AcroForm.h"

#include <quickjs.h>

#include <QByteArray>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QThread>

#include <algorithm>
#include <atomic>
#include <cmath>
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

// ---- The snapshot -------------------------------------------------------------------------------------------------------

ScriptField ScriptField::of(const FormField& field)
{
    ScriptField f;
    f.id = field.id;
    f.name = field.name;
    f.type = field.type;
    f.flags = field.flags;
    f.value = field.value;
    f.defaultValue = field.defaultValue;
    f.options = field.options;
    f.maxLen = field.maxLen;
    f.tooltip = field.tooltip;
    if (!field.widgets.empty()) {
        const FieldWidget& first = field.widgets.front();
        f.page = first.page;
        f.rect = first.rect;
        f.annotationFlags = first.annotationFlags;
    }
    if (field.type == FieldType::CheckBox || field.type == FieldType::RadioButton)
        for (int i = 0; i < static_cast<int>(field.widgets.size()); ++i) f.states.push_back(field.onState(i));
    for (const auto& [trigger, action] : field.actions)
        if (action.type == QLatin1String("JavaScript")) f.scripts[trigger] = action.script;
    return f;
}

const QString* ScriptField::script(const QString& trigger) const
{
    const auto it = scripts.find(trigger);
    return it == scripts.end() ? nullptr : &it->second;
}

ScriptForm ScriptForm::of(const FormModel& model, const QString& document)
{
    ScriptForm form;
    form.document = document;
    form.pageCount = model.pageCount();
    form.fields.reserve(model.fields().size());
    for (const FormField& field : model.fields()) form.fields.push_back(ScriptField::of(field));
    std::vector<bool> listed(form.fields.size(), false);
    for (const FieldId& id : model.calculationOrder()) {
        const std::optional<std::size_t> index = model.find(id);
        if (!index || listed[*index]) continue;   // a field /CO names twice runs once (D9-18)
        listed[*index] = true;
        form.calculationOrder.push_back(*index);
    }
    return form;
}

std::optional<std::size_t> ScriptForm::find(const QString& name) const
{
    for (std::size_t i = 0; i < fields.size(); ++i)
        if (fields[i].name == name) return i;
    return std::nullopt;
}

std::vector<std::size_t> ScriptForm::under(const QString& name) const
{
    std::vector<std::size_t> out;
    for (std::size_t i = 0; i < fields.size(); ++i) {
        const QString& n = fields[i].name;
        if (n == name || (n.startsWith(name) && n.size() > name.size() && n[name.size()] == QLatin1Char('.'))) out.push_back(i);
    }
    return out;
}

namespace {

using Clock = std::chrono::steady_clock;

// ---- The allocator (T2) ------------------------------------------------------------------------------------------------

// One block's header: its size. 16 bytes so that what follows keeps malloc's alignment on every target we build.
constexpr std::size_t kHeader = 16;
static_assert(kHeader >= sizeof(std::size_t) && kHeader % alignof(std::max_align_t) == 0);

struct Accounts {
    std::size_t limit = 0;
    std::size_t used = 0;
    bool refused = false;
    // The run's deadline, as the allocator keeps it (THE CLOCK, above); `late` -- an allocation refused past it.
    std::chrono::steady_clock::time_point deadline = std::chrono::steady_clock::time_point::max();
    bool late = false;
};

// The smallest request refused for time (THE CLOCK, above): what native work grows is larger; what the engine needs to
// raise its own errors is smaller.
constexpr std::size_t kLateFloor = std::size_t{64} * 1024;

// `block` is the size the block will have -- for a realloc its NEW size, not the growth: a buffer grown by half each time
// never grows by 64 KiB in one step until it is far past it.
bool admits(Accounts& accounts, std::size_t more, std::size_t block)
{
    if (block >= kLateFloor && accounts.deadline != std::chrono::steady_clock::time_point::max()
        && std::chrono::steady_clock::now() >= accounts.deadline) {
        accounts.late = true;
        return false;
    }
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
    if (size > std::numeric_limits<std::size_t>::max() - kHeader || !admits(accounts, size, size)) return nullptr;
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
    if (size > old && !admits(accounts, size - old, size)) return nullptr;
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

// ---- The table (HostSurface.def) ---------------------------------------------------------------------------------------

enum class HostObject : int {
    Any,
    Global,
#define RAWPAGE_HOST_OBJECT(Id, Report, GlobalName, Reference) Id,
#include "core/forms/HostSurface.def"
};

enum class MemberKind { Read, Write, Method };
enum class MemberEffect { None, Field, Shows, Logs };

struct ObjectRow {
    HostObject id;
    const char* report;
    const char* global;
};

struct MemberRow {
    HostObject object;
    const char* member;
    MemberKind kind;
    MemberEffect effect;
};

constexpr ObjectRow kObjects[] = {
#define RAWPAGE_HOST_OBJECT(Id, Report, GlobalName, Reference) {HostObject::Id, Report, GlobalName},
#include "core/forms/HostSurface.def"
};

constexpr MemberRow kMembers[] = {
#define RAWPAGE_HOST_MEMBER(Id, Member, Kind, Effect, Reference) {HostObject::Id, Member, MemberKind::Kind, MemberEffect::Effect},
#include "core/forms/HostSurface.def"
};

constexpr int kMemberCount = static_cast<int>(sizeof(kMembers) / sizeof(kMembers[0]));

const char* reportName(HostObject object)
{
    for (const ObjectRow& row : kObjects)
        if (row.id == object) return row.report;
    return "?";
}

// The row answering `member` on `object` -- its own, then the rows every host object has. -1: none, a blocked call.
int findMember(HostObject object, const QByteArray& member)
{
    for (int i = 0; i < kMemberCount; ++i)
        if (kMembers[i].object == object && member == kMembers[i].member) return i;
    if (object != HostObject::Global)
        for (int i = 0; i < kMemberCount; ++i)
            if (kMembers[i].object == HostObject::Any && member == kMembers[i].member) return i;
    return -1;
}

bool is(const char* a, const char* b) { return std::strcmp(a, b) == 0; }

// What a host object is, packed into its opaque pointer: the object, and for a field its index plus one.
struct HostRef {
    HostObject object = HostObject::Any;
    int field = -1;
};

void* pack(HostRef ref)
{
    return reinterpret_cast<void*>((static_cast<std::uintptr_t>(ref.field + 1) << 8) | static_cast<std::uintptr_t>(ref.object));
}

HostRef unpack(void* opaque)
{
    const auto bits = reinterpret_cast<std::uintptr_t>(opaque);
    return HostRef{static_cast<HostObject>(bits & 0xFF), static_cast<int>(bits >> 8) - 1};
}

// A numeric literal, as a field's value reads as a Number to a script ("Field properties > value").
bool looksNumeric(const QString& text)
{
    static const QRegularExpression number(QStringLiteral("^\\s*[+-]?(\\d+\\.?\\d*|\\.\\d+)([eE][+-]?\\d+)?\\s*$"));
    return !text.isEmpty() && number.match(text).hasMatch();
}

QString typeWord(FieldType type)
{
    switch (type) {
    case FieldType::PushButton:  return QStringLiteral("button");
    case FieldType::CheckBox:    return QStringLiteral("checkbox");
    case FieldType::RadioButton: return QStringLiteral("radiobutton");
    case FieldType::ComboBox:    return QStringLiteral("combobox");
    case FieldType::ListBox:     return QStringLiteral("listbox");
    case FieldType::Text:        return QStringLiteral("text");
    case FieldType::Signature:   return QStringLiteral("signature");
    case FieldType::Unknown:     break;
    }
    return QStringLiteral("unknown");
}

// "Field properties > display": the four values from a widget's /F -- Hidden (bit 2), NoView (bit 6), Print (bit 3).
int displayOf(std::uint32_t flags)
{
    if ((flags & 2u) != 0) return 1;
    if ((flags & 32u) != 0) return 3;
    if ((flags & 4u) == 0) return 2;
    return 0;
}

// Colours as "color properties" writes them, held as text: "T", "G 0.5", "RGB 1 0 0", "CMYK 0 0 1 0".
std::vector<double> rgbOf(const QString& colour)
{
    const QStringList parts = colour.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    if (parts.isEmpty()) return {};
    std::vector<double> n;
    for (qsizetype i = 1; i < parts.size(); ++i) n.push_back(parts[i].toDouble());
    const QString& space = parts[0];
    if (space == QLatin1String("G") && n.size() == 1) return {n[0], n[0], n[0]};
    if (space == QLatin1String("RGB") && n.size() == 3) return n;
    if (space == QLatin1String("CMYK") && n.size() == 4)
        return {1.0 - std::min(1.0, n[0] + n[3]), 1.0 - std::min(1.0, n[1] + n[3]), 1.0 - std::min(1.0, n[2] + n[3])};
    return {};
}

QString convertColour(const QString& colour, const QString& space)
{
    const QStringList parts = colour.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    if (parts.isEmpty() || parts[0] == QLatin1String("T")) return QStringLiteral("T");
    if (parts[0] == space) return colour;
    const std::vector<double> rgb = rgbOf(colour);
    if (rgb.size() != 3) return colour;
    const auto num = [](double v) { return af::numberToString(v); };
    if (space == QLatin1String("RGB")) return QStringLiteral("RGB %1 %2 %3").arg(num(rgb[0]), num(rgb[1]), num(rgb[2]));
    if (space == QLatin1String("G")) return QStringLiteral("G %1").arg(num(0.3 * rgb[0] + 0.59 * rgb[1] + 0.11 * rgb[2]));
    if (space == QLatin1String("CMYK")) {
        const double k = 1.0 - std::max({rgb[0], rgb[1], rgb[2]});
        const double d = k < 1.0 ? 1.0 - k : 1.0;
        return QStringLiteral("CMYK %1 %2 %3 %4")
            .arg(num((1.0 - rgb[0] - k) / d), num((1.0 - rgb[1] - k) / d), num((1.0 - rgb[2] - k) / d), num(k));
    }
    return colour;
}

std::atomic<std::uint64_t> runsStartedCount{0};
std::atomic<std::uint64_t> wrongThreadCount{0};

} // namespace

// ---- The runtime ---------------------------------------------------------------------------------------------------------

struct FieldScript::Impl {
    ScriptBudget budget;
    Accounts accounts;
    JSRuntime* runtime = nullptr;
    JSContext* context = nullptr;
    JSClassID hostClass = 0;
    JSValue doc = JS_UNDEFINED;
    std::vector<JSValue> methods;   // one per kMembers row, made when first asked for
    Clock::time_point deadline = Clock::time_point::max();
    bool timedOut = false;
    bool stopped = false;
    QString stoppedBy;
    ScriptEnd stoppedHow = ScriptEnd::NotRun;
    AlertHandler alertHandler;
    QThread* owner = nullptr;
    bool calculate = true;   // Doc properties > calculate, app properties > calculate

    // What a dispatch runs over -- set for its length only.
    struct Run {
        ScriptForm form;
        ScriptEvent event;
        bool rc = true;
        ScriptAnswer* answer = nullptr;
    };
    Run* run = nullptr;

    explicit Impl(ScriptBudget b) : budget(b) { accounts.limit = budget.memoryBytes; create(); }
    ~Impl() { destroy(); }

    static Impl& of(JSContext* ctx) { return *static_cast<Impl*>(JS_GetContextOpaque(ctx)); }

    static int onInterrupt(JSContext*, void* opaque)   // QuickJS-ng 0.19 passes the context, 0.16 passed the runtime
    {
        auto& self = *static_cast<Impl*>(opaque);
        if (self.accounts.refused) return 1;
        if (self.accounts.late || Clock::now() >= self.deadline) {
            self.timedOut = true;
            return 1;
        }
        return 0;
    }

    // ---- Making and unmaking ----------------------------------------------------------------------------------------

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
            || JS_AddIntrinsicWeakRef(context) || !host()) {
            destroy();
        }
    }

    // The host objects and the global functions, from the table.
    bool host()
    {
        static JSClassExoticMethods exotic = {&getOwnProperty, &getOwnPropertyNames, &deleteProperty, &defineOwnProperty,
                                             &hasProperty,    &getProperty,         &setProperty};
        static const JSClassDef definition = {"RawPageHost", nullptr, nullptr, nullptr, &exotic};
        JS_SetContextOpaque(context, this);
        if (JS_NewClassID(runtime, &hostClass) == 0 || JS_NewClass(runtime, hostClass, &definition) != 0) return false;
        methods.assign(static_cast<std::size_t>(kMemberCount), JS_UNDEFINED);
        doc = make(HostRef{HostObject::Doc, -1});
        if (JS_IsException(doc)) return false;
        JSValue global = JS_GetGlobalObject(context);
        bool ok = true;
        for (const ObjectRow& row : kObjects) {
            if (row.global[0] == '\0') continue;
            JSValue object = make(HostRef{row.id, -1});
            ok = ok && !JS_IsException(object)
                 && JS_DefinePropertyValueStr(context, global, row.global, object, JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE) >= 0;
        }
        for (int i = 0; ok && i < kMemberCount; ++i) {
            if (kMembers[i].object != HostObject::Global) continue;
            JSValue function = JS_NewCFunctionMagic(context, &globalFunction, kMembers[i].member, 0, JS_CFUNC_generic_magic, i);
            ok = !JS_IsException(function)
                 && JS_DefinePropertyValueStr(context, global, kMembers[i].member, function,
                                              JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE) >= 0;
        }
        JS_FreeValue(context, global);
        return ok;
    }

    void destroy()
    {
        if (context) {
            for (JSValue& method : methods) JS_FreeValue(context, method);
            JS_FreeValue(context, doc);
        }
        methods.clear();
        doc = JS_UNDEFINED;
        if (context) JS_FreeContext(context);
        if (runtime) JS_FreeRuntime(runtime);
        context = nullptr;
        runtime = nullptr;
        hostClass = 0;
        // `used` is NOT zeroed: JS_FreeRuntime returns every block through jsFree, the runtime's own last, so a count
        // left above zero is the engine's leak and stays counted against the next runtime rather than hidden.
        accounts.refused = false;
    }

    JSValue make(HostRef ref)
    {
        JSValue object = JS_NewObjectProtoClass(context, JS_NULL, hostClass);
        if (!JS_IsException(object)) JS_SetOpaque(object, pack(ref));
        return object;
    }

    // ---- Values --------------------------------------------------------------------------------------------------------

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

    // As `text`, but leaves the exception pending -- for a host function that must report it.
    std::optional<QString> textOrThrow(JSValueConst value)
    {
        std::size_t length = 0;
        const char* chars = JS_ToCStringLen(context, &length, value);
        if (!chars) return std::nullopt;
        QString out = QString::fromUtf8(chars, static_cast<qsizetype>(length));
        JS_FreeCString(context, chars);
        return out;
    }

    JSValue string(const QString& s)
    {
        const QByteArray utf8 = s.toUtf8();
        return JS_NewStringLen(context, utf8.constData(), static_cast<std::size_t>(utf8.size()));
    }

    JSValue strings(const QStringList& list)
    {
        JSValue array = JS_NewArray(context);
        for (qsizetype i = 0; i < list.size() && !JS_IsException(array); ++i)
            JS_SetPropertyUint32(context, array, static_cast<std::uint32_t>(i), string(list[i]));
        return array;
    }

    JSValue number(double n) { return JS_NewFloat64(context, n); }

    // An array's elements, at most `cap` of them, each as text; nullopt if it is no array or reading threw.
    std::optional<QStringList> list(JSValueConst value, std::int64_t cap = 100000)
    {
        if (!JS_IsArray(value)) return std::nullopt;
        std::int64_t length = 0;
        if (JS_GetLength(context, value, &length) < 0) return std::nullopt;
        QStringList out;
        for (std::int64_t i = 0; i < std::min(length, cap); ++i) {
            JSValue item = JS_GetPropertyUint32(context, value, static_cast<std::uint32_t>(i));
            if (JS_IsException(item)) return std::nullopt;
            const std::optional<QString> t = textOrThrow(item);
            JS_FreeValue(context, item);
            if (!t) return std::nullopt;
            out.push_back(*t);
        }
        return out;
    }

    // A colour array (`["RGB", 1, 0, 0]`) as its text; nullopt for anything else.
    std::optional<QString> colourOf(JSValueConst value)
    {
        const std::optional<QStringList> items = list(value, 5);
        if (!items || items->isEmpty()) return std::nullopt;
        const QString space = items->front();
        const qsizetype wanted = space == QLatin1String("T") ? 1 : space == QLatin1String("G") ? 2
                                 : space == QLatin1String("RGB") ? 4 : space == QLatin1String("CMYK") ? 5 : -1;
        if (wanted < 0 || items->size() != wanted) return std::nullopt;
        QStringList parts{space};
        for (qsizetype i = 1; i < items->size(); ++i) {
            const std::optional<double> n = af::makeNumber(items->at(i));
            if (!n) return std::nullopt;
            parts.push_back(af::numberToString(std::clamp(*n, 0.0, 1.0)));
        }
        return parts.join(QLatin1Char(' '));
    }

    JSValue colour(const QString& text)
    {
        const QStringList parts = text.split(QLatin1Char(' '), Qt::SkipEmptyParts);
        JSValue array = JS_NewArray(context);
        for (qsizetype i = 0; i < parts.size(); ++i)
            JS_SetPropertyUint32(context, array, static_cast<std::uint32_t>(i), i == 0 ? string(parts[i]) : number(parts[i].toDouble()));
        return array;
    }

    JSValue date(const QDateTime& when) { return JS_NewDate(context, static_cast<double>(when.toMSecsSinceEpoch())); }

    std::optional<QDateTime> dateOf(JSValueConst value)
    {
        if (!JS_IsDate(value)) return std::nullopt;
        double ms = 0.0;
        if (JS_ToFloat64(context, &ms, value) < 0 || !std::isfinite(ms)) return std::nullopt;
        return QDateTime::fromMSecsSinceEpoch(static_cast<qint64>(ms));
    }

    // ---- The run's state -----------------------------------------------------------------------------------------------

    ScriptField* field(int index)
    {
        if (run == nullptr || index < 0 || static_cast<std::size_t>(index) >= run->form.fields.size()) return nullptr;
        return &run->form.fields[static_cast<std::size_t>(index)];
    }

    FieldChange& changeOf(std::size_t index)
    {
        std::vector<FieldChange>& changes = run->answer->changes;
        for (FieldChange& change : changes)
            if (change.field == index) return change;
        FieldChange change;
        change.field = index;
        change.id = run->form.fields[index].id;
        changes.push_back(std::move(change));
        return changes.back();
    }

    void setValue(std::size_t index, FieldValue value)
    {
        run->form.fields[index].value = value;
        changeOf(index).value = std::move(value);
    }

    void setProperty(std::size_t index, const QString& member, const QString& value)
    {
        run->form.fields[index].properties[member] = value;
        changeOf(index).properties[member] = value;
    }

    QString targetName() const
    {
        if (run == nullptr || !run->event.target || *run->event.target >= run->form.fields.size()) return {};
        return run->form.fields[*run->event.target].name;
    }

    // A member the table does not name, or a change the table does not allow: reported, logged, and refused to the
    // script. `access` says which, so a refusal of a named member is never mistaken for a missing one (I-09).
    JSValue blocked(HostObject object, const QByteArray& member, BlockedAccess access)
    {
        BlockedCall call;
        call.member = QString::fromLatin1(reportName(object)) + QLatin1Char('.') + QString::fromUtf8(member);
        call.access = access;
        if (run != nullptr) {
            call.document = run->form.document;
            call.field = targetName();
            call.trigger = run->event.trigger;
            // One report per member, field and trigger, however it was reached: the person reads the member, not how.
            const auto same = [&call](const BlockedCall& other) {
                return other.member == call.member && other.document == call.document && other.field == call.field
                       && other.trigger == call.trigger;
            };
            if (std::none_of(run->answer->blocked.begin(), run->answer->blocked.end(), same)) run->answer->blocked.push_back(call);
        }
        RAWPAGE_LOG_WARNING(LogSubsystem::Script) << "blocked" << call.member << "in" << call.document << "field" << call.field
                                                  << "trigger" << call.trigger;
        const QByteArray words = call.member.toUtf8();
        return JS_ThrowTypeError(context, "%s is not available to a form's script in RawPage", words.constData());
    }

    // ---- The exotic class ----------------------------------------------------------------------------------------------

    HostRef refOf(JSValueConst object) const { return unpack(JS_GetOpaque(object, hostClass)); }

    static std::optional<QByteArray> memberName(JSContext* ctx, JSAtom atom)
    {
        JSValue key = JS_AtomToValue(ctx, atom);
        const bool symbol = JS_IsSymbol(key);
        JS_FreeValue(ctx, key);
        if (symbol) return std::nullopt;
        const char* chars = JS_AtomToCString(ctx, atom);
        if (!chars) return QByteArray();
        QByteArray name(chars);
        JS_FreeCString(ctx, chars);
        return name;
    }

    static int getOwnProperty(JSContext*, JSPropertyDescriptor*, JSValueConst, JSAtom) { return 0; }

    static int getOwnPropertyNames(JSContext*, JSPropertyEnum** table, std::uint32_t* length, JSValueConst)
    {
        *table = nullptr;
        *length = 0;
        return 0;
    }

    static int hasProperty(JSContext* ctx, JSValueConst object, JSAtom atom)
    {
        Impl& self = of(ctx);
        const std::optional<QByteArray> name = memberName(ctx, atom);
        return name && findMember(self.refOf(object).object, *name) >= 0 ? 1 : 0;
    }

    static int refuseChange(JSContext* ctx, JSValueConst object, JSAtom atom, BlockedAccess access)
    {
        Impl& self = of(ctx);
        const std::optional<QByteArray> name = memberName(ctx, atom);
        (void)self.blocked(self.refOf(object).object, name.value_or(QByteArrayLiteral("[symbol]")), access);
        return -1;
    }

    static int deleteProperty(JSContext* ctx, JSValueConst object, JSAtom atom)
    {
        return refuseChange(ctx, object, atom, BlockedAccess::Delete);
    }

    static int defineOwnProperty(JSContext* ctx, JSValueConst object, JSAtom atom, JSValueConst, JSValueConst, JSValueConst, int)
    {
        return refuseChange(ctx, object, atom, BlockedAccess::Define);   // nothing is added to a host object
    }

    static JSValue getProperty(JSContext* ctx, JSValueConst object, JSAtom atom, JSValueConst)
    {
        Impl& self = of(ctx);
        const HostRef ref = self.refOf(object);
        const std::optional<QByteArray> name = memberName(ctx, atom);
        if (!name) return JS_UNDEFINED;   // a symbol: what JavaScript asks of any object, and not a member
        const int row = findMember(ref.object, *name);
        if (row < 0) return self.blocked(ref.object, *name, BlockedAccess::Read);
        if (kMembers[row].kind == MemberKind::Method) return self.method(row);
        return self.read(ref, kMembers[row].member);
    }

    static int setProperty(JSContext* ctx, JSValueConst object, JSAtom atom, JSValueConst value, JSValueConst, int)
    {
        Impl& self = of(ctx);
        const HostRef ref = self.refOf(object);
        const std::optional<QByteArray> name = memberName(ctx, atom);
        const int row = name ? findMember(ref.object, *name) : -1;
        if (row < 0 || kMembers[row].kind != MemberKind::Write) {
            (void)self.blocked(ref.object, name.value_or(QByteArrayLiteral("[symbol]")), BlockedAccess::Write);
            return -1;
        }
        return self.write(ref, kMembers[row].member, value) ? 1 : -1;
    }

    JSValue method(int row)
    {
        JSValue& slot = methods[static_cast<std::size_t>(row)];
        if (JS_IsUndefined(slot)) {
            slot = JS_NewCFunctionMagic(context, &hostMethod, kMembers[row].member, 0, JS_CFUNC_generic_magic, row);
            if (JS_IsException(slot)) {
                slot = JS_UNDEFINED;
                return JS_EXCEPTION;
            }
        }
        return JS_DupValue(context, slot);
    }

    // ---- Reads ---------------------------------------------------------------------------------------------------------

    JSValue read(HostRef ref, const char* m)
    {
        switch (ref.object) {
        case HostObject::Doc: return readDoc(m);
        case HostObject::Field: return readField(ref.field, m);
        case HostObject::Event: return readEvent(m);
        case HostObject::App: return readApp(m);
        case HostObject::Color: return readColour(m);
        case HostObject::Display:
            return JS_NewInt32(context, is(m, "visible") ? 0 : is(m, "hidden") ? 1 : is(m, "noPrint") ? 2 : 3);
        default: return JS_UNDEFINED;
        }
    }

    JSValue readDoc(const char* m)
    {
        const std::size_t count = run != nullptr ? run->form.fields.size() : 0;
        if (is(m, "numFields")) return JS_NewInt32(context, static_cast<int>(count));
        if (is(m, "numPages")) return JS_NewInt32(context, run != nullptr ? run->form.pageCount : 0);
        if (is(m, "documentFileName")) return string(run != nullptr ? run->form.document : QString());
        if (is(m, "calculate")) return JS_NewBool(context, calculate);
        return JS_UNDEFINED;
    }

    JSValue fieldValue(const ScriptField& f)
    {
        switch (f.type) {
        case FieldType::CheckBox:
        case FieldType::RadioButton:
            return string(f.value.isAbsent() || f.value.first().isEmpty() ? QStringLiteral("Off") : f.value.first());
        case FieldType::ListBox:
            if (f.value.form == ValueForm::List && f.value.items.size() > 1) return strings(f.value.items);
            [[fallthrough]];
        case FieldType::Text:
        case FieldType::ComboBox: {
            const QString v = f.value.first();
            if (looksNumeric(v)) return number(v.trimmed().toDouble());
            return string(v);
        }
        default: return string(QString());
        }
    }

    int displayValue(const ScriptField& f) const
    {
        const auto it = f.properties.find(QStringLiteral("display"));
        return it != f.properties.end() ? it->second.toInt() : displayOf(f.annotationFlags);
    }

    bool flagValue(const ScriptField& f, const char* member, std::uint32_t flag) const
    {
        const auto it = f.properties.find(QString::fromLatin1(member));
        return it != f.properties.end() ? it->second == QLatin1String("true") : (f.flags & flag) != 0;
    }

    std::vector<int> chosenIndices(const ScriptField& f) const
    {
        std::vector<int> out;
        for (int i = 0; i < static_cast<int>(f.options.size()); ++i)
            if (f.value.items.contains(f.options[static_cast<std::size_t>(i)].exportValue)) out.push_back(i);
        return out;
    }

    JSValue readField(int index, const char* m)
    {
        const ScriptField* f = field(index);
        if (f == nullptr) return JS_ThrowTypeError(context, "this field is not in the form");
        const auto property = [f](const char* name) {
            const auto it = f->properties.find(QString::fromLatin1(name));
            return it != f->properties.end() ? std::optional<QString>(it->second) : std::nullopt;
        };
        if (is(m, "name")) return string(f->name);
        if (is(m, "type")) return string(typeWord(f->type));
        if (is(m, "value")) return fieldValue(*f);
        if (is(m, "valueAsString")) return string(f->value.items.join(QLatin1Char(',')));
        if (is(m, "defaultValue")) return string(f->defaultValue.first());
        if (is(m, "display")) return JS_NewInt32(context, displayValue(*f));
        if (is(m, "hidden")) return JS_NewBool(context, displayValue(*f) == 1);
        if (is(m, "readonly")) return JS_NewBool(context, flagValue(*f, "readonly", FieldFlag::ReadOnly));
        if (is(m, "required")) return JS_NewBool(context, flagValue(*f, "required", FieldFlag::Required));
        if (is(m, "textColor")) return colour(property("textColor").value_or(QStringLiteral("G 0")));
        if (is(m, "fillColor")) return colour(property("fillColor").value_or(QStringLiteral("T")));
        if (is(m, "strokeColor")) return colour(property("strokeColor").value_or(QStringLiteral("T")));
        if (is(m, "textSize")) return number(property("textSize").value_or(QStringLiteral("0")).toDouble());
        if (is(m, "charLimit"))
            return JS_NewInt32(context, property("charLimit") ? property("charLimit")->toInt() : f->maxLen.value_or(0));
        if (is(m, "currentValueIndices")) {
            const std::vector<int> chosen = chosenIndices(*f);
            if (chosen.size() > 1) {
                JSValue array = JS_NewArray(context);
                for (std::size_t i = 0; i < chosen.size(); ++i)
                    JS_SetPropertyUint32(context, array, static_cast<std::uint32_t>(i), JS_NewInt32(context, chosen[i]));
                return array;
            }
            return JS_NewInt32(context, chosen.empty() ? -1 : chosen.front());
        }
        if (is(m, "editable")) return JS_NewBool(context, (f->flags & FieldFlag::Edit) != 0);
        if (is(m, "multipleSelection")) return JS_NewBool(context, (f->flags & FieldFlag::MultiSelect) != 0);
        if (is(m, "numItems")) return JS_NewInt32(context, static_cast<int>(f->options.size()));
        if (is(m, "exportValues")) return strings(f->states);
        if (is(m, "page")) return JS_NewInt32(context, f->page);
        if (is(m, "rect")) {
            JSValue array = JS_NewArray(context);
            const double r[4] = {f->rect.left(), f->rect.top(), f->rect.right(), f->rect.bottom()};
            for (std::uint32_t i = 0; i < 4; ++i) JS_SetPropertyUint32(context, array, i, number(r[i]));
            return array;
        }
        if (is(m, "userName")) return string(f->tooltip);
        return JS_UNDEFINED;
    }

    JSValue readEvent(const char* m)
    {
        if (run == nullptr) return JS_UNDEFINED;
        const ScriptEvent& e = run->event;
        if (is(m, "change")) return string(e.change);
        if (is(m, "changeEx")) return string(e.changeEx);
        if (is(m, "commitKey")) return JS_NewInt32(context, e.commitKey);
        if (is(m, "fieldFull")) return JS_NewBool(context, e.fieldFull);
        if (is(m, "keyDown")) return JS_NewBool(context, e.keyDown);
        if (is(m, "modifier")) return JS_NewBool(context, e.modifier);
        if (is(m, "name")) return string(e.name);
        if (is(m, "rc")) return JS_NewBool(context, run->rc);
        if (is(m, "selEnd")) return JS_NewInt32(context, e.selEnd);
        if (is(m, "selStart")) return JS_NewInt32(context, e.selStart);
        if (is(m, "shift")) return JS_NewBool(context, e.shift);
        if (is(m, "type")) return string(e.type);
        if (is(m, "value")) return string(e.value);
        if (is(m, "willCommit")) return JS_NewBool(context, e.willCommit);
        if (is(m, "targetName")) return string(targetName());
        if (is(m, "target")) {
            if (e.target && *e.target < run->form.fields.size()) return make(HostRef{HostObject::Field, static_cast<int>(*e.target)});
            return JS_DupValue(context, doc);
        }
        if (is(m, "source")) {
            if (e.source && *e.source < run->form.fields.size()) return make(HostRef{HostObject::Field, static_cast<int>(*e.source)});
            return JS_NULL;
        }
        return JS_UNDEFINED;
    }

    JSValue readApp(const char* m)
    {
        // What RawPage says it is: not "Reader" -- it saves a filled form -- and not Acrobat ("app properties").
        if (is(m, "calculate")) return JS_NewBool(context, calculate);
        if (is(m, "formsVersion") || is(m, "viewerVersion")) return number(21.0);
        if (is(m, "language")) return string(QStringLiteral("ENU"));
#if defined(Q_OS_WIN)
        if (is(m, "platform")) return string(QStringLiteral("WIN"));
#elif defined(Q_OS_MACOS)
        if (is(m, "platform")) return string(QStringLiteral("MAC"));
#else
        if (is(m, "platform")) return string(QStringLiteral("UNIX"));
#endif
        if (is(m, "viewerType")) return string(QStringLiteral("Exchange"));
        if (is(m, "viewerVariation")) return string(QStringLiteral("Full"));
        return JS_UNDEFINED;
    }

    JSValue readColour(const char* m)
    {
        // "color properties", the reference's own table.
        if (is(m, "transparent")) return colour(QStringLiteral("T"));
        if (is(m, "black")) return colour(QStringLiteral("G 0"));
        if (is(m, "white")) return colour(QStringLiteral("G 1"));
        if (is(m, "red")) return colour(QStringLiteral("RGB 1 0 0"));
        if (is(m, "green")) return colour(QStringLiteral("RGB 0 1 0"));
        if (is(m, "blue")) return colour(QStringLiteral("RGB 0 0 1"));
        if (is(m, "cyan")) return colour(QStringLiteral("CMYK 1 0 0 0"));
        if (is(m, "magenta")) return colour(QStringLiteral("CMYK 0 1 0 0"));
        if (is(m, "yellow")) return colour(QStringLiteral("CMYK 0 0 1 0"));
        if (is(m, "dkGray")) return colour(QStringLiteral("G 0.25"));
        if (is(m, "gray")) return colour(QStringLiteral("G 0.5"));
        if (is(m, "ltGray")) return colour(QStringLiteral("G 0.75"));
        return JS_UNDEFINED;
    }

    // ---- Writes --------------------------------------------------------------------------------------------------------

    std::optional<FieldValue> valueFor(const ScriptField& f, JSValueConst v)
    {
        if (f.type == FieldType::ListBox && JS_IsArray(v)) {
            const std::optional<QStringList> items = list(v);
            if (!items) return std::nullopt;
            return items->size() == 1 ? FieldValue{ValueForm::Text, *items} : FieldValue{ValueForm::List, *items};
        }
        QString s;
        if (!JS_IsNull(v) && !JS_IsUndefined(v)) {
            const std::optional<QString> t = textOrThrow(v);
            if (!t) return std::nullopt;
            s = *t;
        }
        if (f.type == FieldType::CheckBox || f.type == FieldType::RadioButton)
            return FieldValue{ValueForm::Name, {s.isEmpty() ? QStringLiteral("Off") : s}};
        return FieldValue{ValueForm::Text, {s}};
    }

    bool write(HostRef ref, const char* m, JSValueConst v)
    {
        if (ref.object == HostObject::Doc || ref.object == HostObject::App) {   // `calculate`, the one writable member
            calculate = JS_ToBool(context, v) > 0;
            return true;
        }
        if (ref.object == HostObject::Event) return writeEvent(m, v);
        if (ref.object == HostObject::Field) return writeField(ref.field, m, v);
        return false;
    }

    bool writeEvent(const char* m, JSValueConst v)
    {
        if (run == nullptr) return true;
        ScriptEvent& e = run->event;
        if (is(m, "rc")) {
            run->rc = JS_ToBool(context, v) > 0;
            return true;
        }
        if (is(m, "selStart") || is(m, "selEnd")) {
            std::int32_t n = 0;
            if (JS_ToInt32(context, &n, v) < 0) return false;
            (is(m, "selStart") ? e.selStart : e.selEnd) = n;
            return true;
        }
        const std::optional<QString> t = JS_IsNull(v) || JS_IsUndefined(v) ? std::optional<QString>(QString()) : textOrThrow(v);
        if (!t) return false;
        if (is(m, "value")) e.value = *t;
        else if (is(m, "change")) e.change = *t;
        return true;
    }

    bool writeField(int index, const char* m, JSValueConst v)
    {
        ScriptField* f = field(index);
        if (f == nullptr) {
            JS_ThrowTypeError(context, "this field is not in the form");
            return false;
        }
        const std::size_t i = static_cast<std::size_t>(index);
        if (is(m, "value")) {
            const std::optional<FieldValue> value = valueFor(*f, v);
            if (!value) return false;
            setValue(i, *value);
            return true;
        }
        if (is(m, "hidden")) {
            setProperty(i, QStringLiteral("display"), QString::number(JS_ToBool(context, v) > 0 ? 1 : 0));
            return true;
        }
        if (is(m, "readonly") || is(m, "required")) {
            setProperty(i, QString::fromLatin1(m), JS_ToBool(context, v) > 0 ? QStringLiteral("true") : QStringLiteral("false"));
            return true;
        }
        if (is(m, "display") || is(m, "charLimit")) {
            std::int32_t n = 0;
            if (JS_ToInt32(context, &n, v) < 0) return false;
            if (is(m, "display") && (n < 0 || n > 3)) {
                JS_ThrowRangeError(context, "display takes 0 to 3");
                return false;
            }
            setProperty(i, QString::fromLatin1(m), QString::number(std::max(0, n)));
            return true;
        }
        if (is(m, "textSize")) {
            double n = 0.0;
            if (JS_ToFloat64(context, &n, v) < 0) return false;
            setProperty(i, QStringLiteral("textSize"), af::numberToString(std::isfinite(n) ? std::clamp(n, 0.0, 10000.0) : 0.0));
            return true;
        }
        if (is(m, "textColor") || is(m, "fillColor") || is(m, "strokeColor")) {
            const std::optional<QString> c = colourOf(v);
            if (!c) {
                JS_ThrowTypeError(context, "%s takes a colour array", m);
                return false;
            }
            setProperty(i, QString::fromLatin1(m), *c);
            return true;
        }
        if (is(m, "currentValueIndices")) {
            QStringList chosen;
            // Range-checked as a double BEFORE the cast: a script's 1e20 or NaN cast to an integer is undefined (Stage 9
            // guide I-10). (-1, size) keeps what truncation chose before: -0.5 is option 0.
            const auto add = [&](double n) {
                if (!(n > -1.0 && n < static_cast<double>(f->options.size()))) return;
                chosen.push_back(f->options[static_cast<std::size_t>(n)].exportValue);
            };
            if (JS_IsArray(v)) {
                const std::optional<QStringList> items = list(v);
                if (!items) return false;
                for (const QString& item : *items) add(item.toDouble());
            } else {
                double n = -1;
                if (JS_ToFloat64(context, &n, v) < 0) return false;
                add(n);
            }
            setValue(i, chosen.size() == 1 ? FieldValue{ValueForm::Text, chosen} : FieldValue{ValueForm::List, chosen});
            return true;
        }
        return false;
    }

    // ---- Methods -------------------------------------------------------------------------------------------------------

    static JSValue hostMethod(JSContext* ctx, JSValueConst self, int argc, JSValueConst* arguments, int row)
    {
        Impl& impl = of(ctx);
        HostRef ref{kMembers[row].object, -1};
        if (JS_GetOpaque(self, impl.hostClass) != nullptr) ref = impl.refOf(self);
        // A method taken off one object and called on another -- or on nothing -- is called on the object its row
        // belongs to; a field's method needs a field.
        if (kMembers[row].object != HostObject::Any && ref.object != kMembers[row].object) ref = HostRef{kMembers[row].object, -1};
        return impl.call(ref, kMembers[row].member, self, argc, arguments);
    }

    static JSValue globalFunction(JSContext* ctx, JSValueConst, int argc, JSValueConst* arguments, int row)
    {
        Impl& impl = of(ctx);
        const char* m = kMembers[row].member;
        if (is(m, "getField")) return impl.getField(argc, arguments);
        return impl.afCall(QString::fromLatin1(m), argc, arguments);
    }

    JSValue arg(int argc, JSValueConst* arguments, int i) { return i < argc ? JS_DupValue(context, arguments[i]) : JS_UNDEFINED; }

    JSValue call(HostRef ref, const char* m, JSValueConst self, int argc, JSValueConst* arguments)
    {
        if (is(m, "toString")) return string(QStringLiteral("[object %1]").arg(QString::fromLatin1(reportName(ref.object))));
        if (is(m, "valueOf")) return JS_DupValue(context, self);
        switch (ref.object) {
        case HostObject::Doc: return callDoc(m, argc, arguments);
        case HostObject::Field: return callField(ref.field, m, argc, arguments);
        case HostObject::App: return callApp(m, argc, arguments);
        case HostObject::Util: return callUtil(m, argc, arguments);
        case HostObject::Color: return callColour(m, argc, arguments);
        case HostObject::Console:
            if (is(m, "println") && argc > 0) {
                const QString line = text(arguments[0]);
                if (run != nullptr) run->answer->console.push_back(line);
                RAWPAGE_LOG_INFO(LogSubsystem::Script) << "console" << (run != nullptr ? run->form.document : QString()) << line;
            }
            return JS_UNDEFINED;
        default: return JS_UNDEFINED;
        }
    }

    JSValue getField(int argc, JSValueConst* arguments)
    {
        if (argc < 1 || run == nullptr) return JS_NULL;
        const std::optional<QString> name = textOrThrow(arguments[0]);
        if (!name) return JS_EXCEPTION;
        const std::optional<std::size_t> index = run->form.find(*name);
        if (!index) return JS_NULL;   // "Doc methods > getField": null for a name the form lacks
        return make(HostRef{HostObject::Field, static_cast<int>(*index)});
    }

    JSValue callDoc(const char* m, int argc, JSValueConst* arguments)
    {
        if (is(m, "getField")) return getField(argc, arguments);
        if (run == nullptr) return JS_UNDEFINED;
        if (is(m, "getNthFieldName")) {
            std::int32_t n = -1;
            if (argc < 1 || JS_ToInt32(context, &n, arguments[0]) < 0) return JS_EXCEPTION;
            if (n < 0 || static_cast<std::size_t>(n) >= run->form.fields.size()) return JS_UNDEFINED;
            return string(run->form.fields[static_cast<std::size_t>(n)].name);
        }
        if (is(m, "calculateNow")) {
            run->answer->calculateAsked = true;
            return JS_UNDEFINED;
        }
        if (is(m, "resetForm")) {
            std::vector<std::size_t> targets;
            if (argc < 1 || JS_IsUndefined(arguments[0]) || JS_IsNull(arguments[0])) {
                for (std::size_t i = 0; i < run->form.fields.size(); ++i) targets.push_back(i);
            } else {
                std::optional<QStringList> names = list(arguments[0]);
                if (!names) {
                    const std::optional<QString> one = textOrThrow(arguments[0]);
                    if (!one) return JS_EXCEPTION;
                    names = QStringList{*one};
                }
                for (const QString& name : *names)
                    for (const std::size_t i : run->form.under(name))
                        if (std::find(targets.begin(), targets.end(), i) == targets.end()) targets.push_back(i);
            }
            for (const std::size_t i : targets) {
                const ScriptField& f = run->form.fields[i];
                if (f.type == FieldType::PushButton || f.type == FieldType::Signature) continue;
                FieldValue reset = f.defaultValue;
                if (reset.isAbsent())
                    reset = f.type == FieldType::CheckBox || f.type == FieldType::RadioButton ? FieldValue{ValueForm::Name, {QStringLiteral("Off")}}
                                                                                          : FieldValue{ValueForm::Text, {QString()}};
                if (!(reset == f.value)) setValue(i, reset);
            }
            return JS_UNDEFINED;
        }
        return JS_UNDEFINED;
    }

    JSValue callField(int index, const char* m, int argc, JSValueConst* arguments)
    {
        ScriptField* f = field(index);
        if (f == nullptr) return JS_ThrowTypeError(context, "Field.%s needs a field", m);
        const std::size_t i = static_cast<std::size_t>(index);
        const auto intAt = [&](int k, int fallback) {
            std::int32_t n = fallback;
            if (k < argc && !JS_IsUndefined(arguments[k])) (void)JS_ToInt32(context, &n, arguments[k]);
            return static_cast<int>(n);
        };
        if (is(m, "getArray")) {
            JSValue array = JS_NewArray(context);
            JS_SetPropertyUint32(context, array, 0, make(HostRef{HostObject::Field, index}));
            return array;
        }
        if (is(m, "isBoxChecked")) {
            const int w = intAt(0, 0);
            return JS_NewBool(context, w >= 0 && w < f->states.size() && f->value.first() == f->states[w]);
        }
        if (is(m, "getItemAt")) {
            int k = intAt(0, 0);
            const bool exportValue = argc < 2 || JS_ToBool(context, arguments[1]) > 0;
            if (k < 0) k = static_cast<int>(f->options.size()) - 1;
            if (k < 0 || k >= static_cast<int>(f->options.size())) return JS_ThrowRangeError(context, "no item %d", k);
            const FieldOption& option = f->options[static_cast<std::size_t>(k)];
            return string(exportValue ? option.exportValue : option.display);
        }
        if (is(m, "checkThisBox")) {
            if (f->type != FieldType::CheckBox && f->type != FieldType::RadioButton) return JS_UNDEFINED;
            const int w = intAt(0, 0);
            if (w < 0 || w >= f->states.size()) return JS_ThrowRangeError(context, "no widget %d", w);
            const bool check = argc < 2 || JS_ToBool(context, arguments[1]) > 0;
            const QString state = f->states[w];
            if (check) setValue(i, FieldValue{ValueForm::Name, {state}});
            else if (f->value.first() == state) setValue(i, FieldValue{ValueForm::Name, {QStringLiteral("Off")}});
            return JS_UNDEFINED;
        }
        if (is(m, "setItems")) {
            if (argc < 1 || !JS_IsArray(arguments[0])) return JS_ThrowTypeError(context, "setItems takes an array");
            std::int64_t length = 0;
            if (JS_GetLength(context, arguments[0], &length) < 0) return JS_EXCEPTION;
            std::vector<FieldOption> options;
            QJsonArray written;
            for (std::int64_t k = 0; k < std::min<std::int64_t>(length, 10000); ++k) {
                JSValue item = JS_GetPropertyUint32(context, arguments[0], static_cast<std::uint32_t>(k));
                if (JS_IsException(item)) return JS_EXCEPTION;
                FieldOption option;
                if (const std::optional<QStringList> pair = JS_IsArray(item) ? list(item, 2) : std::nullopt; pair && pair->size() == 2) {
                    option.display = pair->at(0);
                    option.exportValue = pair->at(1);
                } else {
                    option.display = option.exportValue = text(item);
                }
                JS_FreeValue(context, item);
                options.push_back(option);
                written.push_back(QJsonArray{option.exportValue, option.display});
            }
            f->options = options;
            setProperty(i, QStringLiteral("items"), QString::fromUtf8(QJsonDocument(written).toJson(QJsonDocument::Compact)));
            return JS_UNDEFINED;
        }
        return JS_UNDEFINED;
    }

    JSValue callApp(const char* m, int argc, JSValueConst* arguments)
    {
        if (!is(m, "alert")) return JS_UNDEFINED;   // beep: no sound
        ScriptAlert alert;
        if (argc > 0 && JS_IsObject(arguments[0]) && !JS_IsArray(arguments[0])) {
            const auto prop = [&](const char* name) { return JS_GetPropertyStr(context, arguments[0], name); };
            JSValue msg = prop("cMsg"), icon = prop("nIcon"), type = prop("nType"), title = prop("cTitle");
            alert.message = text(msg);
            alert.title = JS_IsUndefined(title) ? QString() : text(title);
            std::int32_t n = 0;
            if (!JS_IsUndefined(icon) && JS_ToInt32(context, &n, icon) >= 0) alert.icon = n;
            if (!JS_IsUndefined(type) && JS_ToInt32(context, &n, type) >= 0) alert.buttons = n;
            JS_FreeValue(context, msg);
            JS_FreeValue(context, icon);
            JS_FreeValue(context, type);
            JS_FreeValue(context, title);
        } else {
            alert.message = argc > 0 ? text(arguments[0]) : QString();
            std::int32_t n = 0;
            if (argc > 1 && JS_ToInt32(context, &n, arguments[1]) >= 0) alert.icon = n;
            if (argc > 2 && JS_ToInt32(context, &n, arguments[2]) >= 0) alert.buttons = n;
            if (argc > 3) alert.title = text(arguments[3]);
        }
        alert.icon = std::clamp(alert.icon, 0, 3);
        alert.buttons = std::clamp(alert.buttons, 0, 3);
        if (alertHandler) {
            // D9-13: the budget is paused while the person reads -- the deadline moves by the time they took.
            const Clock::time_point asked = Clock::now();
            alert.answer = alertHandler(alert);
            const Clock::duration waited = Clock::now() - asked;
            if (deadline != Clock::time_point::max()) deadline += waited;
            if (accounts.deadline != Clock::time_point::max()) accounts.deadline += waited;
        } else {
            alert.answer = 1;   // headless (flow K): logged, and answered OK
            RAWPAGE_LOG_INFO(LogSubsystem::Script) << "alert, answered OK with no one to ask:" << alert.message;
        }
        if (run != nullptr) run->answer->alerts.push_back(alert);
        return JS_NewInt32(context, alert.answer);
    }

    JSValue callUtil(const char* m, int argc, JSValueConst* arguments)
    {
        if (is(m, "printf")) {
            if (argc < 1) return string(QString());
            const std::optional<QString> format = textOrThrow(arguments[0]);
            if (!format) return JS_EXCEPTION;
            std::vector<af::PrintfArg> args;
            for (int k = 1; k < argc; ++k) {
                if (JS_IsNumber(arguments[k])) {
                    double numeric = 0.0;   // not `d`: that is FieldScript's own Impl pointer, and clang's -Wshadow says so
                    JS_ToFloat64(context, &numeric, arguments[k]);
                    args.emplace_back(numeric);
                } else {
                    const std::optional<QString> t = textOrThrow(arguments[k]);
                    if (!t) return JS_EXCEPTION;
                    args.emplace_back(*t);
                }
            }
            return string(af::printf(*format, args));
        }
        if (is(m, "printx")) {
            const std::optional<QString> format = argc > 0 ? textOrThrow(arguments[0]) : std::optional<QString>(QString());
            const std::optional<QString> source = argc > 1 ? textOrThrow(arguments[1]) : std::optional<QString>(QString());
            if (!format || !source) return JS_EXCEPTION;
            return string(af::printx(*format, *source));
        }
        if (is(m, "printd")) {
            if (argc > 2 && JS_ToBool(context, arguments[2]) > 0)
                return JS_ThrowTypeError(context, "util.printd: XFA picture clauses are not supported");
            const std::optional<QDateTime> when = argc > 1 ? dateOf(arguments[1]) : std::nullopt;
            if (!when) return JS_ThrowTypeError(context, "util.printd takes a Date");
            if (argc > 0 && JS_IsNumber(arguments[0])) {
                std::int32_t n = 0;
                JS_ToInt32(context, &n, arguments[0]);
                return string(af::printd(n, *when));
            }
            const std::optional<QString> format = argc > 0 ? textOrThrow(arguments[0]) : std::optional<QString>(QString());
            if (!format) return JS_EXCEPTION;
            return string(af::printd(*format, *when));
        }
        if (is(m, "scand")) {
            const std::optional<QString> format = argc > 0 ? textOrThrow(arguments[0]) : std::optional<QString>(QString());
            const std::optional<QString> value = argc > 1 ? textOrThrow(arguments[1]) : std::optional<QString>(QString());
            if (!format || !value) return JS_EXCEPTION;
            const std::optional<QDateTime> when = af::scand(*format, *value);
            return when ? date(*when) : JS_NULL;   // "Returns: the converted Date object, or null if the conversion fails"
        }
        return JS_UNDEFINED;
    }

    JSValue callColour(const char* m, int argc, JSValueConst* arguments)
    {
        if (is(m, "convert")) {
            const std::optional<QString> c = argc > 0 ? colourOf(arguments[0]) : std::nullopt;
            const std::optional<QString> space = argc > 1 ? textOrThrow(arguments[1]) : std::nullopt;
            if (!c || !space) return JS_ThrowTypeError(context, "color.convert takes a colour array and a space");
            return colour(convertColour(*c, *space));
        }
        if (is(m, "equal")) {
            const std::optional<QString> a = argc > 0 ? colourOf(arguments[0]) : std::nullopt;
            const std::optional<QString> b = argc > 1 ? colourOf(arguments[1]) : std::nullopt;
            if (!a || !b) return JS_ThrowTypeError(context, "color.equal takes two colour arrays");
            if (a->startsWith(QLatin1Char('T')) || b->startsWith(QLatin1Char('T'))) return JS_NewBool(context, *a == *b);
            const std::vector<double> x = rgbOf(*a), y = rgbOf(*b);
            bool same = x.size() == 3 && y.size() == 3;
            for (std::size_t k = 0; same && k < 3; ++k) same = std::fabs(x[k] - y[k]) < 1e-6;
            return JS_NewBool(context, same);
        }
        return JS_UNDEFINED;
    }

    // ---- The AF library (core/forms/AcroForm) ---------------------------------------------------------------------------

    FieldValues valuesOf(const ScriptForm& form)
    {
        return [&form](const QString& name) -> std::optional<QStringList> {
            const std::vector<std::size_t> under = form.under(name);
            if (under.empty()) return std::nullopt;
            QStringList out;
            for (const std::size_t i : under) out.push_back(form.fields[i].value.items.join(QLatin1Char(',')));
            return out;
        };
    }

    std::optional<AfArg> afArg(JSValueConst v)
    {
        if (JS_IsUndefined(v) || JS_IsNull(v)) return AfArg();
        if (JS_IsBool(v)) return AfArg(JS_ToBool(context, v) > 0);
        if (JS_IsNumber(v)) {
            double numeric = 0.0;
            JS_ToFloat64(context, &numeric, v);
            return AfArg(numeric);
        }
        if (JS_IsArray(v)) {
            const std::optional<QStringList> items = list(v);
            if (!items) return std::nullopt;
            return AfArg(*items);
        }
        const std::optional<QString> t = textOrThrow(v);
        if (!t) return std::nullopt;
        return AfArg(*t);
    }

    JSValue afCall(const QString& name, int argc, JSValueConst* arguments)
    {
        std::vector<AfArg> args;
        for (int k = 0; k < argc; ++k) {
            std::optional<AfArg> a = afArg(arguments[k]);
            if (!a) return JS_EXCEPTION;
            args.push_back(std::move(*a));
        }
        static ScriptForm none;
        const ScriptForm& form = run != nullptr ? run->form : none;
        AfEvent event;
        if (run != nullptr) {
            event.name = run->event.name;
            event.value = run->event.value;
            event.change = run->event.change;
            event.selStart = run->event.selStart;
            event.selEnd = run->event.selEnd;
            event.willCommit = run->event.willCommit;
            event.rc = run->rc;
        }
        QStringList missing;
        AfContext afContext{event, valuesOf(form), &missing};
        const std::optional<AfReturn> r = af::call(name, args, afContext);
        if (!r) return JS_ThrowTypeError(context, "no AF function %s", name.toUtf8().constData());
        if (!r->error.isEmpty()) return JS_ThrowTypeError(context, "%s", r->error.toUtf8().constData());
        if (run != nullptr) applyAf(event, missing);
        switch (r->kind) {
        case AfReturn::Kind::Undefined: return JS_UNDEFINED;
        case AfReturn::Kind::Null: return JS_NULL;
        case AfReturn::Kind::Number: return number(r->number);
        case AfReturn::Kind::Text: return string(r->text);
        case AfReturn::Kind::List: return strings(r->list);
        case AfReturn::Kind::Date: return date(r->date);
        }
        return JS_UNDEFINED;
    }

    // What an AF call decided, onto the run's event and answer.
    void applyAf(const AfEvent& event, const QStringList& missing)
    {
        run->event.value = event.value;
        run->rc = event.rc;
        ScriptAnswer& answer = *run->answer;
        if (!event.messageKey.isEmpty()) {
            answer.messageKey = event.messageKey;
            answer.messageArgs = event.messageArgs;
        }
        for (const QString& name : missing)
            if (!answer.missing.contains(name)) answer.missing.push_back(name);
        if (event.textRed >= 0 && run->event.target && *run->event.target < run->form.fields.size())
            setProperty(*run->event.target, QStringLiteral("textColor"),
                        event.textRed == 1 ? QStringLiteral("RGB 1 0 0") : QStringLiteral("RGB 0 0 0"));
    }

    // ---- Running -------------------------------------------------------------------------------------------------------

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
        accounts.deadline = Clock::time_point::max();   // the text below may allocate; the interrupt's deadline stands
        if (accounts.refused) result.end = ScriptEnd::OverMemory;
        else if (timedOut || accounts.late) result.end = ScriptEnd::OverTime;
        else result.end = isStackOverflow(error) ? ScriptEnd::OverStack : ScriptEnd::Threw;
        // Reading the message runs no script once a budget has ended the run: the engine's own errors have plain
        // properties, and a script's getter is interrupted at once.
        result.message = text(error);
        JS_FreeValue(where, error);
        return result;
    }

    bool onOwnThread() const { return owner == nullptr || QThread::currentThread() == owner; }

    ScriptResult execute(const QString& source, const QString& name, Clock::time_point cascadeDeadline)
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
        accounts.deadline = deadline;
        accounts.late = false;

        const QByteArray code = source.toUtf8();   // JS_Eval reads one past the end: QByteArray's terminator
        const QByteArray file = name.toUtf8();
        JSValue value = JS_EvalThis(context, doc, code.constData(), static_cast<std::size_t>(code.size()), file.constData(),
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
                    if (accounts.refused || timedOut || accounts.late) result = ended(context);   // the completion value's own toString
                }
                break;
            }
        }
        JS_FreeValue(context, value);
        deadline = Clock::time_point::max();
        accounts.deadline = Clock::time_point::max();
        result.elapsed = Clock::now() - start;

        if (result.end == ScriptEnd::OverTime || result.end == ScriptEnd::OverMemory || result.end == ScriptEnd::OverStack) {
            stopped = true;
            stoppedBy = name;
            stoppedHow = result.end;
            RAWPAGE_LOG_WARNING(LogSubsystem::Script) << "stopped" << name << scriptEndName(result.end) << "after"
                                                      // qint64, not rep: rep is `long` on Linux (LP64), which LogRecord has no overload for
                                                      << static_cast<qint64>(std::chrono::duration_cast<std::chrono::milliseconds>(result.elapsed).count())
                                                      << "ms; this document's scripts stop";
        }
        return result;
    }

    ScriptAnswer dispatch(const ScriptForm& form, const ScriptEvent& event, const QString& source, const QString& name,
                          Clock::time_point cascadeDeadline)
    {
        ScriptAnswer answer;
        answer.value = event.value;
        answer.change = event.change;
        answer.selStart = event.selStart;
        answer.selEnd = event.selEnd;
        if (!onOwnThread()) {
            // A-55: the UI thread never runs a script. Refused, said, counted.
            wrongThreadCount.fetch_add(1, std::memory_order_relaxed);
            answer.result.message = QStringLiteral("wrong thread");
            RAWPAGE_LOG_ERROR(LogSubsystem::Script) << "a script was asked to run off the script thread, and refused:" << name;
            return answer;
        }
        if (event.name == QLatin1String("Calculate") && af::simplifiedNotation(source)) {
            if (std::optional<ScriptAnswer> sfn = native(form, event, source)) return *sfn;
        }
        Run state{form, event, true, &answer};
        run = &state;
        answer.result = execute(source, name, cascadeDeadline);
        run = nullptr;
        answer.rc = state.rc;
        answer.value = state.event.value;
        answer.change = state.event.change;
        answer.selStart = state.event.selStart;
        answer.selEnd = state.event.selEnd;
        return answer;
    }

    static std::optional<ScriptAnswer> native(const ScriptForm& form, const ScriptEvent& event, const QString& source)
    {
        ScriptAnswer answer;
        answer.value = event.value;
        answer.change = event.change;
        answer.selStart = event.selStart;
        answer.selEnd = event.selEnd;
        AfEvent af;
        af.name = event.name;
        af.value = event.value;
        af.change = event.change;
        af.selStart = event.selStart;
        af.selEnd = event.selEnd;
        af.willCommit = event.willCommit;
        QStringList missing;
        const FieldValues values = [&form](const QString& name) -> std::optional<QStringList> {
            const std::vector<std::size_t> under = form.under(name);
            if (under.empty()) return std::nullopt;
            QStringList out;
            for (const std::size_t i : under) out.push_back(form.fields[i].value.items.join(QLatin1Char(',')));
            return out;
        };
        AfContext context{af, values, &missing};
        const Clock::time_point start = Clock::now();
        if (event.name == QLatin1String("Calculate")) {
            if (const std::optional<QString> expression = af::simplifiedNotation(source)) {
                const af::SfnResult r = af::evaluateNotation(*expression, context);
                answer.native = true;
                answer.missing = missing;
                if (r.value) {
                    answer.value = af::numberToString(*r.value);
                    answer.result.end = ScriptEnd::Completed;
                    answer.result.value = answer.value;
                } else {
                    answer.result.end = ScriptEnd::Threw;
                    answer.result.message = QStringLiteral("simplified field notation: ") + r.error;
                }
                answer.result.elapsed = Clock::now() - start;
                return answer;
            }
        }
        const std::optional<af::AfCall> declared = af::singleCall(source);
        if (!declared) return std::nullopt;
        const std::optional<AfReturn> r = af::call(declared->function, declared->args, context);
        answer.native = true;
        answer.result.elapsed = Clock::now() - start;
        if (!r || !r->error.isEmpty()) {
            answer.result.end = ScriptEnd::Threw;
            answer.result.message = r ? r->error : declared->function;
            return answer;
        }
        answer.result.end = ScriptEnd::Completed;
        answer.rc = af.rc;
        answer.value = af.value;
        answer.messageKey = af.messageKey;
        answer.messageArgs = af.messageArgs;
        answer.missing = missing;
        if (af.textRed >= 0 && event.target && *event.target < form.fields.size()) {
            FieldChange change;
            change.field = *event.target;
            change.id = form.fields[*event.target].id;
            change.properties[QStringLiteral("textColor")] = af.textRed == 1 ? QStringLiteral("RGB 1 0 0") : QStringLiteral("RGB 0 0 0");
            answer.changes.push_back(std::move(change));
        }
        return answer;
    }
};

FieldScript::FieldScript(ScriptBudget budget) : d(std::make_unique<Impl>(budget)) {}

FieldScript::~FieldScript() = default;

bool FieldScript::isValid() const { return d->runtime != nullptr; }

std::uint64_t FieldScript::runsStarted() noexcept { return runsStartedCount.load(std::memory_order_relaxed); }

std::uint64_t FieldScript::wrongThreadCalls() noexcept { return wrongThreadCount.load(std::memory_order_relaxed); }

ScriptResult FieldScript::run(const QString& source, const QString& name)
{
    return run(source, name, std::chrono::steady_clock::time_point::max());
}

ScriptResult FieldScript::run(const QString& source, const QString& name, std::chrono::steady_clock::time_point cascadeDeadline)
{
    // The language with the host over NO form: `this` the document, with no field.
    ScriptEvent event;
    event.type = QStringLiteral("Doc");
    event.name = QStringLiteral("Exec");
    event.trigger = name;
    return dispatch(ScriptForm{}, event, source, name, cascadeDeadline).result;
}

ScriptAnswer FieldScript::dispatch(const ScriptForm& form, const ScriptEvent& event, const QString& source, const QString& name)
{
    return dispatch(form, event, source, name, std::chrono::steady_clock::time_point::max());
}

ScriptAnswer FieldScript::dispatch(const ScriptForm& form, const ScriptEvent& event, const QString& source, const QString& name,
                                   std::chrono::steady_clock::time_point cascadeDeadline)
{
    runsStartedCount.fetch_add(1, std::memory_order_relaxed);
    return d->dispatch(form, event, source, name, cascadeDeadline);
}

std::optional<ScriptAnswer> FieldScript::native(const ScriptForm& form, const ScriptEvent& event, const QString& source)
{
    return Impl::native(form, event, source);
}

void FieldScript::setAlertHandler(AlertHandler handler) { d->alertHandler = std::move(handler); }

void FieldScript::bindToCurrentThread() { d->owner = QThread::currentThread(); }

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
    d->calculate = true;
}

std::size_t FieldScript::bytesInUse() const { return d->accounts.used; }

const ScriptBudget& FieldScript::budget() const { return d->budget; }

} // namespace rawpage::core::forms
