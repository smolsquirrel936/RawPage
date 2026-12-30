// core/cmd/commands/FormCommands -- the form commands (`Stage9-Forms-Plan.md` D9-1). Stage 9 T5: `SetFieldValuesCommand`,
// the first of the nine; T9, T13 … T18 add the rest.
//
// ===========================================================================================
// ONE COMMAND OVER A SET OF FIELDS (D9-1, D9-4)
// ===========================================================================================
// A person's commit and every field the calculation recalculated because of it (T8), a reset of all or some fields
// (T9), an import (T10) and a script's effect (T7) are the same change to the same objects -- values -- so they are one
// class, and ONE COMMAND IS ONE UNDO STEP however many fields it changes.
//
// VALUES ARE RECORDED, NEVER RECOMPUTED (D9-4). The command carries, for every field it changes, the value and the
// display text after -- the text the appearance draws, given by whoever formatted it (T8), else the field's own
// unformatted text (`FormField::displayText`) -- and, once it has run, the value and display text before. Its revert
// restores the fields before; its replay (redo, the recovery journal) writes the values after; NEITHER RUNS A SCRIPT,
// and nothing here can: no script engine is reachable from this file. A display text before of NONE means the field
// showed the FILE'S OWN appearance, which the revert hands back as the file had it (`FormField::display`).
//
// A JOURNAL LINE CARRIES BOTH HALVES, and a replay whose fields do not stand where the line says they stood before --
// another file, another order -- is refused by `error.form.valueMoved` rather than writing values onto a form the
// person never saw.
//
// WHAT IS REFUSED, BY KEY, WITH NOTHING CHANGED: a form RawPage may not fill (`FormModel::status`, D9-2); a field the
// model does not hold (`error.form.noField`); a kind with no value -- a push button, a signature, an unknown field
// (`error.form.fieldNotFillable`); A PASSWORD FIELD (`error.form.passwordNotStored`, D9-5: ISO 32000-1 Table 228 bit 14,
// "the text shall not be stored in the PDF file" -- the overlay keeps it, T6, and no command is ever made for it); a
// value of the wrong form for its kind, a check box's or radio button's state none of its widgets has, a choice not
// offered by a field that is not editable, several choices where one is allowed, a text past `/MaxLen` code points
// (`error.form.badValue`, the field's name and why as context); the same field twice (`error.form.fieldTwice`); more
// than `kMaxFields` fields or a text past `kMaxText` characters. A READ-ONLY field is set: read-only binds the person,
// not the data (D9-22), and the overlay refuses the person (T6).
//
// A RICH-TEXT FIELD (D9-12) is filled as plain text: the sink removes `/RV`. `richTextDropped()` counts the fields of the
// last apply that were, for the status bar to say so (T6).
//
// PROPERTIES (T9, D9-4): a change may carry, beside its value or instead of one, what a script or a Hide action set of
// the field -- `FieldProperties`: its visibility, read-only and required flags, character limit, text size and colour,
// fill and border colours, options. Recorded, replayed, reverted with the value, never recomputed. A change with no
// value leaves the value as it is and asks no `fits` -- so a push button and a password field may be hidden -- and a
// change with neither is refused (`error.form.badValue`). A property that changes how a widget LOOKS (a size, a colour,
// the options) has the field drawn by RawPage from then on: its display is its own text where none was given.

#ifndef RAWPAGE_CORE_CMD_COMMANDS_FORMCOMMANDS_H
#define RAWPAGE_CORE_CMD_COMMANDS_FORMCOMMANDS_H

#include "core/cmd/Command.h"
#include "core/doc/FormField.h"
#include "core/doc/Scope.h"

#include <QJsonObject>

#include <memory>
#include <optional>
#include <vector>

namespace rawpage::core {

// One field's change: what it holds after, and -- once the command has run, or as a journal line says -- before.
struct FieldValueChange {
    FieldId id;
    std::optional<FieldValue> value;  // none: the value is left as it is -- a change of properties alone (T9)
    std::optional<QString> display;   // the text drawn; none: the field's own `displayText()` of `value`
    FieldProperties properties;       // T9 (D9-4): what else was set; empty for none

    struct Before {
        FieldValue value;
        std::optional<QString> display;   // none: the file's own appearance
        bool operator==(const Before&) const = default;
    };
    std::optional<Before> before;

    bool operator==(const FieldValueChange&) const = default;
};

class SetFieldValuesCommand final : public Command {
public:
    static constexpr QLatin1String kTypeId{"form.setValues"};
    static constexpr int kMaxFields = 100000;   // FormModel::kMaxFields
    static constexpr int kMaxText = 65536;      // characters of one value's items together

    explicit SetFieldValuesCommand(std::vector<FieldValueChange> changes);
    // The changes -- with `before` filled once the command has run.
    const std::vector<FieldValueChange>& changes() const noexcept { return changes_; }

    // Whether `field` may hold `value`, or why not by key (the header's list), with nothing changed.
    static Status fits(const FormField& field, const FieldValue& value);

    QLatin1String typeId() const override { return kTypeId; }
    // command.form.setValue (one field, %1 its full name, once applied) or command.form.setValues (%1 fields)
    CatalogText name() const override;
    // {"type", "fields": [{"id", "value"?: {"form", "items"}, "display"?, "properties"?: {...}, "before"?: {"value",
    // "display"?}}]} -- `properties` holds only what is set: "visibility", "readOnly", "required", "charLimit", "textSize",
    // "textColour", "fillColour", "strokeColour", "items" ([[export, display], ...]).
    QJsonObject serialize() const override;
    static Result<std::unique_ptr<Command>> deserialize(const QJsonObject& json);

    // Every widget of every field it changes, by page and rectangle -- what the views draw again.
    Scope scope() const override { return scope_; }
    Operation operation() const override { return Operation::FillForm; }
    Status permitted(const Document& document) const override;
    std::optional<Error> refusal() const override { return refusal_; }
    bool apply(Document& document, MutationSink& sink) override;
    bool revert(Document& document, MutationSink& sink) override;

    // D9-12: how many rich-text fields the last apply filled as plain text.
    int richTextDropped() const noexcept { return richTextDropped_; }

private:
    std::vector<FieldValueChange> changes_;
    std::vector<FormField> before_;   // the fields as they were, for the revert
    Scope scope_ = Scope::nothing();
    std::optional<Error> refusal_;
    int richTextDropped_ = 0;
    QString firstName_;   // the first field's full name, once applied: the undo menu's word for one field
};

// CLEAR THE FORM WHEN THE DOCUMENT OPENS (Stage 9 T9, D9-1, D9-20): on, the catalog's `/OpenAction` becomes a ResetForm
// of every field, whatever it held before kept after it (`MutationSink::setFormClearsOnOpen`); off, that ResetForm is
// taken away. Opening such a document runs the reset as a `SetFieldValuesCommand` the person can undo (the window's).
// Asked for what the document already does, it is refused (`error.form.openActionUnchanged`): a command that changes
// nothing is not an undo step. Needs a form, and the right to fill it (`Operation::FillForm`): what it changes is what
// the form holds when it is opened.
class SetFormOpenActionCommand final : public Command {
public:
    static constexpr QLatin1String kTypeId{"form.setOpenAction"};

    explicit SetFormOpenActionCommand(bool clear);
    bool clears() const noexcept { return clear_; }

    QLatin1String typeId() const override { return kTypeId; }
    // command.form.clearOnOpen or command.form.keepOnOpen
    CatalogText name() const override;
    // {"type", "clear": bool}
    QJsonObject serialize() const override;
    static Result<std::unique_ptr<Command>> deserialize(const QJsonObject& json);

    Scope scope() const override { return Scope::nothing(); }   // no page draws differently
    Operation operation() const override { return Operation::FillForm; }
    Status permitted(const Document& document) const override;
    std::optional<Error> refusal() const override { return refusal_; }
    bool apply(Document& document, MutationSink& sink) override;
    bool revert(Document& document, MutationSink& sink) override;

    // The open action a document clearing on open is read with: a ResetForm of every field, then `before` and its chain.
    static FieldAction clearingAction(const std::optional<FieldAction>& before);
    // What follows the ResetForm `clearing` begins with: its chain, as an action again; none when nothing follows.
    static std::optional<FieldAction> withoutClearing(const FieldAction& clearing);

private:
    bool clear_ = true;
    std::optional<FieldAction> before_;   // the model's open action before the apply
    bool applied_ = false;
    std::optional<Error> refusal_;
};

} // namespace rawpage::core

#endif // RAWPAGE_CORE_CMD_COMMANDS_FORMCOMMANDS_H
