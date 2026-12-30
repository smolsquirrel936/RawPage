// core/forms/AcroForm -- the AF library and `util`, first-party and native. Stage 9 T7 (`Stage9-Forms-Plan.md` D9-15).
//
// ===========================================================================================
// WHAT THIS IS
// ===========================================================================================
// A form's format, keystroke, validate and calculate actions are, nine times in ten, ONE call into Acrobat's own
// JavaScript library -- `AFNumber_Format(2, 0, 0, 0, "$", true);` -- which Acrobat ships as its `AForm.js` and every
// other reader re-implements. This file is RawPage's: the functions are C++, called by a script through the host
// (`core/forms/FieldScript`, whose global `AFNumber_Format` is one of the rows of `HostSurface.def`), and called with NO
// engine at all when a person has turned scripts off (D9-15): an action that is EXACTLY one AF call with literal
// arguments is a declaration, not a program (`singleCall`, `call`). Simplified field notation -- the `BVCALC … EVCALC`
// block Acrobat writes for a calculation typed as `a * (b + 1)` -- is parsed and evaluated here as well, natively,
// whether scripts are on or off.
//
// WHAT IT IS HELD TO. `util.printd`, `printf`, `printx` and `scand` are specified by Adobe's *JavaScript for Acrobat API
// Reference* ("util methods"), and are written from its tables -- `tt` is "am/pm indication" with the example `am`,
// lower case. The AF functions are NOT in that reference (searched 2026-12-30, the whole HTML reference): they are
// Acrobat's AForm.js, held here to the rows `Stage9-Forms-Testing-Guide.md` §3.3 fixes and to the shapes Acrobat's
// fields are written in (`corpus/labels/forms-formats.json`). Names of months and days are English and the separators
// are the ones the call names, never the machine's locale (D9-15), so a form formats the same on every machine.
//
// A REFUSAL'S WORDS are a catalog key and its arguments (`AfEvent::messageKey`), never English (convention 5): the host
// shows them (T8). PURE: QtCore and std only -- `tst_acroform`, portable.

#ifndef RAWPAGE_CORE_FORMS_ACROFORM_H
#define RAWPAGE_CORE_FORMS_ACROFORM_H

#include <QDateTime>
#include <QString>
#include <QStringList>

#include <cstddef>
#include <functional>
#include <optional>
#include <variant>
#include <vector>

namespace rawpage::core::forms {

// The parts of Acrobat's `event` the AF functions read and write ("event properties" in Adobe's reference).
struct AfEvent {
    QString name;          // Keystroke, Format, Validate, Calculate -- what the call was made for
    QString value;         // event.value
    QString change;        // event.change: what was typed, a keystroke's
    int selStart = -1;     // event.selStart, event.selEnd: the selection `change` replaces
    int selEnd = -1;
    bool willCommit = false;
    bool rc = true;        // event.rc: false refuses the keystroke or the value
    // A refusal's words (convention 5), shown by the host: `forms.script.*`, with its arguments.
    QString messageKey;
    QStringList messageArgs;
    // AFNumber_Format's negative styles 1 and 3 colour the field's text: red for a negative value, black otherwise. -1
    // when the call did not say.
    int textRed = -1;
};

// The values a calculation reads: every terminal field at or under `name` (`address` names `address.street` and
// `address.city`), its value as text -- or nullopt when the form has no such field.
using FieldValues = std::function<std::optional<QStringList>(const QString& name)>;

// One argument as a script or a literal call gives it. A list is an array of texts -- AFSimple_Calculate's names.
using AfArg = std::variant<std::monostate, double, QString, bool, QStringList>;

// What a call returns to the script. Most return nothing and change `event`.
struct AfReturn {
    enum class Kind { Undefined, Null, Number, Text, List, Date };
    Kind kind = Kind::Undefined;
    double number = 0.0;
    QString text;
    QStringList list;
    QDateTime date;
    // Set: the call was made wrongly -- an unknown style number, too few arguments -- and the script receives an
    // exception with these words (the script's own error, as Acrobat throws it; not a catalog message).
    QString error;
};

// What a call works on beyond its arguments.
struct AfContext {
    AfEvent& event;
    FieldValues values;                 // for AFSimple_Calculate; may be empty (no form)
    QStringList* missing = nullptr;     // names a calculation read that the form lacks (D9-18), each once
};

namespace af {

// ---- The table of functions -----------------------------------------------------------------------------------------
// Every AF function a script can reach, in the order `HostSurface.def` lists them. `call` refuses any other name.
const QStringList& functionNames();
// Runs `name` with `args`. Nullopt: no such AF function.
std::optional<AfReturn> call(const QString& name, const std::vector<AfArg>& args, AfContext& context);

// ---- D9-15: a declaration, not a program ----------------------------------------------------------------------------
struct AfCall {
    QString function;
    std::vector<AfArg> args;
};
// `script` IS exactly one call of a known AF function with literal arguments -- numbers, strings, `true`/`false`, and
// an array of strings as `["a", "b"]` or `new Array("a", "b")` -- optionally ended by `;`, with nothing else but
// white space and comments. What a person's scripts-off form still honours.
std::optional<AfCall> singleCall(const QString& script);

// ---- Simplified field notation --------------------------------------------------------------------------------------
// The text between `/** BVCALC` and `EVCALC **/` in a calculate script -- the person's expression, which Acrobat writes
// beside the JavaScript it generated -- or nullopt when the script carries none.
std::optional<QString> simplifiedNotation(const QString& script);
struct SfnResult {
    std::optional<double> value;   // nullopt: the expression does not parse
    QStringList names;             // every field the expression reads, once, in order of reading
    QString error;                 // why it does not parse
};
// Evaluates an expression of numbers, field names, `+ - * /`, unary signs and parentheses. A name is letters, digits,
// `_` and `.`, and `\` takes the next character as part of it (a space, an operator). A name's value is AFMakeNumber of
// its fields' values summed (a parent name covers its kids), 0 when empty; a name the form lacks is 0 and listed in
// `context.missing`.
SfnResult evaluateNotation(const QString& expression, AfContext& context);

// ---- The pieces, for the host and the tests --------------------------------------------------------------------------
QString mergeChange(const AfEvent& event);                     // AFMergeChange ("event properties > selEnd")
std::optional<double> makeNumber(const QString& text);         // AFMakeNumber
std::optional<QStringList> extractNums(const QString& text);   // AFExtractNums
// ECMAScript's Number::toString -- what a script's `String(n)` and a field set to a number read.
QString numberToString(double value);
// `value` with `decimals` places, grouped by `sepStyle` (0 `1,234.56`, 1 `1234.56`, 2 `1.234,56`, 3 `1234,56`,
// 4 `1'234.56`), no sign.
QString groupedNumber(double value, int decimals, int sepStyle);

QString printd(const QString& format, const QDateTime& date);   // "util methods > printd", the string patterns
QString printd(int format, const QDateTime& date);              // its numeric formats 0, 1 and 2
std::optional<QDateTime> scand(const QString& format, const QString& text);   // "util methods > scand"
// AFParseDateEx: `scand`, and failing that the reading a person's typing allows -- a month by name, a time with am or
// pm, numbers taken in the format's order with a four-digit one as the year.
std::optional<QDateTime> parseDateEx(const QString& text, const QString& format);
using PrintfArg = std::variant<double, QString>;
QString printf(const QString& format, const std::vector<PrintfArg>& args);   // "util methods > printf"
QString printx(const QString& format, const QString& source);                 // "util methods > printx"

// AFDate_Format's and AFTime_Format's indexed formats; empty past the end.
QString dateFormatOf(int index);
QString timeFormatOf(int index);

} // namespace af

} // namespace rawpage::core::forms

#endif // RAWPAGE_CORE_FORMS_ACROFORM_H
