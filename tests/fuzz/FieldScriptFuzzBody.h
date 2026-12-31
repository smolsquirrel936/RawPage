// The body of `fuzz_field_script` -- Stage 9 T7, guide case A-54 (`Stage9-Forms-Testing-Guide.md` §5.7; D9-13, D9-14,
// D9-15) -- in a header for `LexerFuzzBody.h`'s reason: the target builds only under `portable-fuzz` (clang and
// libFuzzer, Linux), so `tests/unit/tst_fieldscript.cpp` replays the SAME function on every Windows `ctest` run. That is
// not fuzzing; it keeps the entry point compiling and makes a Linux finding reproducible in `x64-debug`.
//
// WHY THIS TARGET EXISTS. Every script a form carries is the document author's, and a document is anybody's. The host
// turns a script's every member access into a lookup in `core/forms/HostSurface.def`, converts the script's values into
// field values, colours, lists and dates, and hands `core/forms/AcroForm`'s parsers -- dates, numbers, masks, the
// notation -- whatever text the script chose. Each is where an index goes out of range, a value is read after the engine
// freed it, or a refusal is reported as something it is not.
//
// THE DECODING.
//   byte 0     options, low nibble (so a seed is a text file whose first character is '0' ... '?'):
//              & 0x03 the event: 0 Keystroke, 1 Format, 2 Validate, 3 Calculate
//              & 0x04 scripts OFF: the native path alone (D9-15) -- no engine may run
//              & 0x08 willCommit
//   the rest   the script, as UTF-8; at most `kFuzzMaxScriptBytes`.
// THE FORM is fixed: text fields `a` "2", `b` "3" and `t` "abc" (the target), a check box `box`, a combo box `choice`.
// THE BUDGETS are D9-13's but the event's, which is 50 ms so a runaway input costs the fuzzer little.
//
// THE INVARIANTS, each a defect the host could plausibly have:
//   * BUDGET   -- the run ends inside the event budget plus a second; the runtime's heap is inside its limit; an end
//                 past a budget stops the document's scripts, and no other end does;
//   * TABLE    -- every blocked call names an object the table has, with the document and the trigger it was
//                 dispatched with, and a refusal never names nothing; a member the table names is never refused a
//                 READ, and a `Write` row never a WRITE -- a named member refused at all is a write of one the table
//                 does not let a script set, a delete or a define (A-49; until I-09 this read "never refused", which
//                 A-49 contradicts: `this.getField = 1` is refused, and was reported as a missing member);
//   * CHANGES  -- every change names a field of the form, by its own id, once;
//   * OFF      -- with scripts off the engine is never started.
//
// WHAT IS NOT A FINDING: a script that throws, or is stopped by a budget -- that is the host working.

#ifndef RAWPAGE_TESTS_FUZZ_FIELDSCRIPTFUZZBODY_H
#define RAWPAGE_TESTS_FUZZ_FIELDSCRIPTFUZZBODY_H

#include "core/doc/FormField.h"
#include "core/forms/FieldScript.h"

#include <QString>
#include <QStringList>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace rawpage::fuzz {

inline constexpr std::size_t kFuzzMaxScriptBytes = 4096;

struct FieldScriptVerdict {
    bool ok = true;
    std::string failure;
    int blocked = 0;
    int changes = 0;
    bool stopped = false;
};

namespace scriptdetail {

using core::FieldType;
using core::FieldValue;
using core::ValueForm;
using core::forms::ScriptField;
using core::forms::ScriptForm;

inline ScriptField field(long long object, const char* name, FieldType type, const char* value)
{
    ScriptField f;
    f.id = core::FieldId::ofObject(object);
    f.name = QString::fromLatin1(name);
    f.type = type;
    f.value = FieldValue{type == FieldType::CheckBox ? ValueForm::Name : ValueForm::Text, {QString::fromLatin1(value)}};
    f.defaultValue = f.value;
    f.page = 0;
    f.annotationFlags = 4;
    return f;
}

inline const ScriptForm& form()
{
    static const ScriptForm f = [] {
        ScriptForm out;
        out.document = QStringLiteral("fuzz.pdf");
        out.pageCount = 1;
        out.fields.push_back(field(10, "a", FieldType::Text, "2"));
        out.fields.push_back(field(11, "b", FieldType::Text, "3"));
        out.fields.push_back(field(12, "t", FieldType::Text, "abc"));
        ScriptField box = field(13, "box", FieldType::CheckBox, "Off");
        box.states = {QStringLiteral("Yes")};
        out.fields.push_back(box);
        ScriptField choice = field(14, "choice", FieldType::ComboBox, "x");
        choice.options = {core::FieldOption{QStringLiteral("x"), QStringLiteral("Ex")}, core::FieldOption{QStringLiteral("y"), QStringLiteral("Why")}};
        out.fields.push_back(choice);
        return out;
    }();
    return f;
}

// The table's (report name, member) pairs, each with its row's kind (`Read`, `Write`, `Method`), as the compiler reads
// them. An object's own row is taken before an `Any` row, as the host's `findMember` takes it.
inline const std::map<std::pair<std::string, std::string>, std::string>& tableMembers()
{
    static const std::map<std::pair<std::string, std::string>, std::string> members = [] {
        std::vector<std::pair<std::string, std::string>> objects = {
#define RAWPAGE_HOST_OBJECT(Id, Report, GlobalName, Reference) {#Id, Report},
#include "core/forms/HostSurface.def"
        };
        std::map<std::pair<std::string, std::string>, std::string> out;
        struct Row {
            std::string id, member, kind;
        };
        const std::vector<Row> rows = {
#define RAWPAGE_HOST_MEMBER(Id, Member, Kind, Effect, Reference) {#Id, Member, #Kind},
#include "core/forms/HostSurface.def"
        };
        for (const bool own : {true, false}) {
            for (const Row& row : rows) {
                if ((row.id == "Any") == own) continue;
                for (const auto& [objectId, report] : objects)
                    if (objectId == row.id || row.id == "Any") out.emplace(std::pair{report, row.member}, row.kind);
            }
        }
        return out;
    }();
    return members;
}

inline const std::set<std::string>& reportNames()
{
    static const std::set<std::string> names = {
#define RAWPAGE_HOST_OBJECT(Id, Report, GlobalName, Reference) Report,
#include "core/forms/HostSurface.def"
    };
    return names;
}

} // namespace scriptdetail

inline FieldScriptVerdict fieldScriptFuzzOnce(const std::uint8_t* data, std::size_t size)
{
    using namespace core::forms;
    FieldScriptVerdict verdict;
    const auto fail = [&verdict](std::string why) {
        verdict.ok = false;
        verdict.failure = std::move(why);
        return verdict;
    };
    if (size == 0) return verdict;
    const std::uint8_t options = data[0] & 0x0F;
    const std::size_t length = std::min(size - 1, kFuzzMaxScriptBytes);
    const QString source = QString::fromUtf8(reinterpret_cast<const char*>(data + 1), static_cast<qsizetype>(length));

    const ScriptForm& form = scriptdetail::form();
    ScriptEvent event;
    static const char* const names[] = {"Keystroke", "Format", "Validate", "Calculate"};
    static const char* const triggers[] = {"K", "F", "V", "C"};
    event.name = QString::fromLatin1(names[options & 0x03]);
    event.trigger = QString::fromLatin1(triggers[options & 0x03]);
    event.target = 2;   // `t`
    event.value = QStringLiteral("abc");
    event.change = QStringLiteral("d");
    event.selStart = 3;
    event.selEnd = 3;
    event.willCommit = (options & 0x08) != 0;

    ScriptAnswer answer;
    if ((options & 0x04) != 0) {
        // OFF: the native path, and no engine.
        const std::uint64_t before = FieldScript::runsStarted();
        if (std::optional<ScriptAnswer> native = FieldScript::native(form, event, source)) answer = std::move(*native);
        if (FieldScript::runsStarted() != before) return fail("scripts off, and an engine run started");
    } else {
        ScriptBudget budget;
        budget.event = std::chrono::milliseconds(50);
        FieldScript script(budget);
        if (!script.isValid()) return fail("no runtime");
        answer = script.dispatch(form, event, source, QStringLiteral("fuzz"));
        // BUDGET
        if (answer.result.elapsed > budget.event + std::chrono::seconds(1)) return fail("a run outlived its budget by a second");
        if (script.bytesInUse() > budget.memoryBytes) return fail("the runtime's heap is past its limit");
        const bool overBudget = answer.result.end == ScriptEnd::OverTime || answer.result.end == ScriptEnd::OverMemory
                                || answer.result.end == ScriptEnd::OverStack;
        if (overBudget != script.stopped()) return fail("a budget's end and the document's stop disagree");
        verdict.stopped = script.stopped();
    }
    // TABLE
    for (const BlockedCall& call : answer.blocked) {
        const std::string member = call.member.toStdString();
        const std::size_t dot = member.find('.');
        if (dot == std::string::npos) return fail("a blocked call names no object: " + member);
        const std::string object = member.substr(0, dot);
        if (!scriptdetail::reportNames().contains(object)) return fail("a blocked call names an object the table lacks: " + member);
        const auto row = scriptdetail::tableMembers().find({object, member.substr(dot + 1)});
        if (row != scriptdetail::tableMembers().end()) {
            if (call.access == BlockedAccess::Read) return fail("a member the table names was refused a read: " + member);
            if (call.access == BlockedAccess::Write && row->second == "Write")
                return fail("a member the table lets a script set was refused a write: " + member);
        }
        if (call.document != form.document || call.trigger != event.trigger) return fail("a blocked call misnames its document or trigger");
        ++verdict.blocked;
    }
    // CHANGES
    std::set<std::size_t> seen;
    for (const FieldChange& change : answer.changes) {
        if (change.field >= form.fields.size()) return fail("a change names a field the form lacks");
        if (!(change.id == form.fields[change.field].id)) return fail("a change's id is not its field's");
        if (!seen.insert(change.field).second) return fail("one field changed twice in one answer");
        ++verdict.changes;
    }
    return verdict;
}

} // namespace rawpage::fuzz

#endif // RAWPAGE_TESTS_FUZZ_FIELDSCRIPTFUZZBODY_H
