// core/forms/FormActions -- what a form's action DOES, decided with no display. Stage 9 T9 (`Stage9-Forms-Plan.md` D9-20,
// Q3; guide A-63 … A-67).
//
// ===========================================================================================
// ONE STEP AT A TIME, IN ORDER (D9-20, guide A-64)
// ===========================================================================================
// A trigger runs its action and then the action's `/Next` chain, depth first, each action once (`FormReader` has
// flattened it: `FieldAction::next`). `stepsOf` lists them; the window runs them ONE AFTER ANOTHER, a script's step
// finishing -- its answer taken -- before the next begins, so a reset after a script sees what the script set.
//
// WHAT EACH KIND IS (`kindOf`):
//   * GoTo, a named destination, GoToR and URI -- FOLLOWED, as a link's are (Stage 7's `core::followLink`, D7-35(h)): a
//     page navigated to, a web address asked about and handed over, a `file:` address refused;
//   * JavaScript -- RUN in the sandbox (`core/forms/FieldScript`), as the trigger's event;
//   * ResetForm -- ONE `SetFieldValuesCommand` (`resetChanges`), undone in one step (A-66);
//   * Hide -- ONE `SetFieldValuesCommand` of each named field's visibility (`hideChanges`), D9-4's property;
//   * SubmitForm -- PLANNED (`submitPlan`): the required fields it would send that are empty, else the data it would
//     send and the format its flags name -- offered to the person to SAVE; nothing is sent (Q3 (b));
//   * Named -- the `ActionId` `core/forms/NamedActions.def` maps it to (`namedAction`), else reported;
//   * ImportData, Launch, Sound, Movie, Rendition and anything else -- REPORTED, never run (Q3 (b), (d)).
//
// A RESET (ISO 32000-1 §12.7.5.3): each field back to its `/DV`, else to nothing -- an empty text, no choice, Off. A
// push button and a signature are not reset. `/Fields` names fields by full name; a name above fields names every
// field under it (`FormModel::fieldsUnder`); with the Include/Exclude flag (bit 1) it is every field BUT those. A
// field that already holds its reset is no change. A `/DV` this field could not take -- an option it lacks -- leaves
// it as it is, reported in `ResetPlan::unfit`, rather than refusing the whole reset.
//
// Pure: no display, no engine -- `tst_formactions` in `rawpage_tests`.

#ifndef RAWPAGE_CORE_FORMS_FORMACTIONS_H
#define RAWPAGE_CORE_FORMS_FORMACTIONS_H

#include "core/cmd/ActionId.h"
#include "core/cmd/commands/FormCommands.h"
#include "core/doc/Fdf.h"
#include "core/doc/FormField.h"
#include "core/doc/FormModel.h"

#include <QString>
#include <QStringList>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

namespace rawpage::core::forms {

// The action, then its `/Next` chain, in the order they run.
std::vector<const FieldAction*> stepsOf(const FieldAction& action);

enum class ActionKind : std::uint8_t {
    Follow,       // GoTo, a named destination, GoToR, URI: `core::followLink`
    Script,       // JavaScript
    Reset,
    Hide,
    Submit,
    Named,
    Reported,     // ImportData, Launch, Sound, Movie, Rendition, and anything else
};
ActionKind kindOf(const FieldAction& action);

// ResetForm's and SubmitForm's `/Flags` bit 1 (ISO 32000-1 Tables 237 and 238): `/Fields` names those LEFT OUT.
inline constexpr int kFlagExclude = 1 << 0;
// SubmitForm's (Table 237).
inline constexpr int kSubmitIncludeNoValueFields = 1 << 1;
inline constexpr int kSubmitExportFormat = 1 << 2;   // HTML form encoding
inline constexpr int kSubmitXfdf = 1 << 5;
inline constexpr int kSubmitPdf = 1 << 8;

// The fields an action's `/Fields` names: every field when it names none; with `exclude`, every field but those.
std::vector<std::size_t> namedFields(const FormModel& model, const QStringList& names, bool exclude);

// What a reset sets a field to: its `/DV`, else nothing.
FieldValue resetValueOf(const FormField& field);

struct ResetPlan {
    std::vector<FieldValueChange> changes;   // one per field that does not hold its reset; empty: nothing to do
    std::vector<std::size_t> unfit;          // fields whose `/DV` they cannot take, left as they are
};
ResetPlan resetChanges(const FormModel& model, const QStringList& names, bool exclude);

// Hide or show the fields `names` names (each field under a node too): their visibility, 1 or 0, where it differs.
std::vector<FieldValueChange> hideChanges(const FormModel& model, const QStringList& names, bool hide);

// The `ActionId` a Named action runs, by `NamedActions.def`; none for a name not in it.
std::optional<ActionId> namedAction(const QString& name);

// WHAT A SUBMIT WOULD SEND, and as what (D9-20).
struct SubmitPlan {
    enum class Format : std::uint8_t { Fdf, Xfdf, Html, Pdf };
    Format format = Format::Fdf;             // Html is written as XFDF, and said; Pdf is *Save a Copy*
    std::vector<std::size_t> missing;        // required fields it would send that are empty: it goes no further
    Fdf data;                                // the fields it would send, by full name -- none marked NoExport
    QString url;                             // where it would have sent them; shown, never fetched
};
SubmitPlan submitPlan(const FormModel& model, const FieldAction& action);

// Whether a field holds nothing: every item empty, or a button Off (what `required` refuses).
bool holdsNothing(const FormField& field);

} // namespace rawpage::core::forms

#endif // RAWPAGE_CORE_FORMS_FORMACTIONS_H
