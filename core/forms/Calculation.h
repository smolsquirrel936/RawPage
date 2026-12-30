// core/forms/Calculation -- what one commit runs, and what a form's calculations read. Stage 9 T8 (`Stage9-Forms-Plan.md`
// Q8, D9-17 … D9-19).
//
// ===========================================================================================
// ONE COMMIT, IN ACROBAT'S ORDER (D9-17)
// ===========================================================================================
// A person commits a value -- `Tab`, `Enter`, a click elsewhere, a check box pressed. `runCommit` runs, over a SNAPSHOT
// of the form and on the script thread:
//   1. the field's KEYSTROKE script with `event.willCommit` -- the whole value, checked once more;
//   2. its VALIDATE script. Either one's `event.rc = false` REFUSES the commit: nothing changes, no command is made, and
//      the refusal's words (an AF function's catalog key, or the script's own `app.alert`) are the window's to show;
//   3. the CALCULATION CASCADE: every field of `/CO` that has a calculate script, IN `/CO` ORDER, EACH ONCE (D9-18, Q8),
//      inside the cascade's budget (D9-13: 2 s) -- each reading what the ones before it wrote;
//   4. the FORMAT script of every field whose value changed, for the text its appearance shows.
// What comes out is every field that changed, with its value and its text: the window makes them ONE
// `SetFieldValuesCommand` (D9-4), so one undo takes back the commit and all it set off.
//
// A budget passed anywhere stops the document's scripts (D9-13): a refused keystroke or validation keeps the field's
// value; a cascade cut short keeps what it had computed, and says so (`cut`).
//
// ===========================================================================================
// WHAT A CALCULATION READS (D9-18)
// ===========================================================================================
// `/CO` is the order -- what Acrobat and Firefox run -- and the DEPENDENCY GRAPH is what WARNS: a field run before one it
// reads (`forms/warnCalcOrder`), a CYCLE, named by its fields and never iterated to a fixed point, a name the form does
// not have, and a calculated field `/CO` does not list (never run). What a field reads is read from its script's text:
// `AFSimple_Calculate`'s list, simplified field notation's names, and every `getField("…")` with a literal name. A name
// computed at run time is not seen -- the graph is a reading of the text, not of the program.
//
// The graph's rules are the corpus generator's, which wrote the labels (`corpus/make-forms.py`, `_dependency_order`): a
// depth-first walk of the calculated fields in the form's order, each one's reads in the order written, a cycle's members
// collected as the walk meets them. Iterative, so a chain of 100,000 fields does not exhaust a stack.
//
// PURE: QtCore and std, and the script engine only through the runner a caller passes -- `tst_calc`, portable.

#ifndef RAWPAGE_CORE_FORMS_CALCULATION_H
#define RAWPAGE_CORE_FORMS_CALCULATION_H

#include "core/forms/FieldScript.h"

#include <QString>
#include <QStringList>

#include <chrono>
#include <cstddef>
#include <functional>
#include <optional>
#include <utility>
#include <vector>

namespace rawpage::core::forms {

// Every field name `script` reads, each once, in the order written: AFSimple_Calculate's list, then simplified field
// notation's names, then each literal `getField("…")`.
QStringList calculationReads(const QString& script);

struct CalculationGraph {
    std::vector<std::size_t> calculated;                      // fields with a calculate script, in the form's order
    std::vector<QStringList> reads;                           // per entry of `calculated`: the names it reads
    std::vector<std::size_t> order;                           // what a cascade runs: /CO's calculated fields, each once
    std::vector<std::size_t> dependencyOrder;                 // the walk's post-order: a field after what it reads
    std::vector<std::pair<std::size_t, std::size_t>> early;  // /CO runs .first before .second, which it reads
    std::vector<std::pair<std::size_t, QString>> missing;     // a calculated field, and a name it reads the form lacks
    std::vector<std::size_t> cycle;                           // every field of any cycle, as the walk met them
    std::vector<std::size_t> unlisted;                        // calculated, and not in /CO: never run

    static CalculationGraph of(const ScriptForm& form);
};

// D9-19: the required fields (`/Ff` Required) whose value is empty or absent, in the form's order -- what a submit and an
// export ask about. Their callers are T9's SubmitForm and T10's export.
std::vector<std::size_t> missingRequired(const ScriptForm& form);

// ---- One commit ------------------------------------------------------------------------------------------------------
struct CommitRequest {
    std::size_t field = 0;   // into ScriptForm::fields
    FieldValue value;        // what the person committed
    QString text;            // as typed -- the willCommit keystroke's `event.value`
};

// One script run, in the order run: what a window reports (blocked, stopped, not run, its console).
struct CommitStep {
    QString trigger;         // K, V, C or F
    std::size_t field = 0;
    ScriptAnswer answer;
};

struct CommitValue {
    std::size_t field = 0;
    FieldId id;
    FieldValue value;
    std::optional<QString> display;   // the format script's text; none: the value as it is
    // T9 (D9-4): what the commit's scripts set of the field besides, by member (`FieldChange::properties`), the last
    // set winning; and whether the value is the commit's -- false for a field whose properties alone a script changed,
    // listed after every changed value.
    std::map<QString, QString> properties;
    bool valueChanged = true;
};

struct CommitAnswer {
    bool refused = false;        // the willCommit keystroke or the validation said no: nothing changes
    QString refusedBy;           // K or V
    QString messageKey;          // the refusal's words, when an AF function gave them (convention 5)
    QStringList messageArgs;
    std::vector<CommitValue> values;   // the committed field first, then each the cascade changed, in /CO order
    std::vector<CommitStep> steps;
    bool cut = false;            // the cascade ended early: a budget stopped the document's scripts
};

// Runs one script for one event: the document's runtime (scripts on), or `nativeRunner` (scripts off).
using ScriptRunner = std::function<ScriptAnswer(const ScriptForm& form, const ScriptEvent& event, const QString& source,
                                                const QString& name, std::chrono::steady_clock::time_point cascadeDeadline)>;

// Scripts off (D9-15), or no script thread: a declaration answered natively, anything else not run and said.
ScriptRunner nativeRunner();

// D9-17 over `form` -- a copy, changed as the steps run. `document` names every step in a report and a stop.
CommitAnswer runCommit(ScriptForm form, const CommitRequest& request, const ScriptRunner& run,
                       std::chrono::milliseconds cascadeBudget, const QString& document);

} // namespace rawpage::core::forms

#endif // RAWPAGE_CORE_FORMS_CALCULATION_H
