// core/cmd/commands/FormCommands -- implementation. Stage 9 T5. The header says what a command changes and refuses.

#include "core/cmd/commands/FormCommands.h"

#include "core/backend.h"
#include "core/doc/Document.h"
#include "core/doc/FormModel.h"

#include <QJsonArray>
#include <QJsonValue>

#include <cmath>
#include <set>
#include <utility>

namespace rawpage::core {
namespace {

Error badCommand(const char* field)
{
    return Error{ErrorCode::ParseFailure, QLatin1String("error.command.malformed"),
                 QString(SetFieldValuesCommand::kTypeId) + QLatin1Char('.') + QLatin1String(field)};
}

Error refused(const char* key, const QString& context = QString())
{
    return Error{ErrorCode::InvalidArgument, QLatin1String(key), context};
}

Error badValue(const FormField& field, const char* why)
{
    return refused("error.form.badValue", field.name + QLatin1String(": ") + QLatin1String(why));
}

// ---- A value as JSON -------------------------------------------------------------------------------------------

const char* formName(ValueForm form)
{
    switch (form) {
    case ValueForm::Absent: return "absent";
    case ValueForm::Text: return "text";
    case ValueForm::List: return "list";
    case ValueForm::Name: return "name";
    case ValueForm::Other: return "other";
    }
    return "other";
}

QJsonObject valueJson(const FieldValue& value)
{
    QJsonArray items;
    for (const QString& item : value.items) items.append(item);
    return QJsonObject{{QStringLiteral("form"), QLatin1String(formName(value.form))}, {QStringLiteral("items"), items}};
}

std::optional<FieldValue> valueFrom(const QJsonValue& json)
{
    if (!json.isObject()) return std::nullopt;
    const QJsonObject object = json.toObject();
    const QJsonValue form = object.value(QStringLiteral("form"));
    const QJsonValue items = object.value(QStringLiteral("items"));
    if (!form.isString() || !items.isArray()) return std::nullopt;
    FieldValue value;
    bool known = false;
    for (const ValueForm candidate : {ValueForm::Absent, ValueForm::Text, ValueForm::List, ValueForm::Name, ValueForm::Other}) {
        if (form.toString() == QLatin1String(formName(candidate))) {
            value.form = candidate;
            known = true;
        }
    }
    if (!known) return std::nullopt;
    qsizetype characters = 0;
    for (const QJsonValue& item : items.toArray()) {
        if (!item.isString()) return std::nullopt;
        characters += item.toString().size();
        if (characters > SetFieldValuesCommand::kMaxText) return std::nullopt;
        value.items << item.toString();
    }
    // The shapes a reading makes: one item for text and a name, none for absent and other.
    if ((value.form == ValueForm::Text || value.form == ValueForm::Name) && value.items.size() != 1) return std::nullopt;
    if ((value.form == ValueForm::Absent || value.form == ValueForm::Other) && !value.items.isEmpty()) return std::nullopt;
    return value;
}

bool isOption(const FormField& field, const QString& value)
{
    for (const FieldOption& option : field.options) {
        if (option.exportValue == value) return true;
    }
    return false;
}

// The display a change draws: the one it gives; else, with a value, the field's own text of it; else -- properties alone
// -- what the field drew, unless they change its look, when RawPage draws it from then on (the header).
std::optional<QString> displayOf(const FormField& before, const FormField& after, const FieldValueChange& change)
{
    if (change.display) return *change.display;
    if (change.value) return after.displayText();
    if (change.properties.changesAppearance()) return before.display.value_or(after.displayText());
    return before.display;
}

// ---- Properties as JSON (T9) -----------------------------------------------------------------------------------

QJsonObject propertiesJson(const FieldProperties& p)
{
    QJsonObject out;
    if (p.visibility) out.insert(QStringLiteral("visibility"), *p.visibility);
    if (p.readOnly) out.insert(QStringLiteral("readOnly"), *p.readOnly);
    if (p.required) out.insert(QStringLiteral("required"), *p.required);
    if (p.charLimit) out.insert(QStringLiteral("charLimit"), *p.charLimit);
    if (p.textSize) out.insert(QStringLiteral("textSize"), *p.textSize);
    if (p.textColour) out.insert(QStringLiteral("textColour"), *p.textColour);
    if (p.fillColour) out.insert(QStringLiteral("fillColour"), *p.fillColour);
    if (p.strokeColour) out.insert(QStringLiteral("strokeColour"), *p.strokeColour);
    if (p.items) {
        QJsonArray items;
        for (const FieldOption& option : *p.items) items.append(QJsonArray{option.exportValue, option.display});
        out.insert(QStringLiteral("items"), items);
    }
    return out;
}

std::optional<FieldProperties> propertiesFrom(const QJsonValue& json)
{
    if (!json.isObject()) return std::nullopt;
    const QJsonObject object = json.toObject();
    FieldProperties p;
    for (const QString& key : object.keys()) {
        const QJsonValue v = object.value(key);
        if (key == QLatin1String("visibility")) {
            if (!v.isDouble() || v.toDouble() != std::floor(v.toDouble()) || v.toInt() < 0 || v.toInt() > 3) return std::nullopt;
            p.visibility = v.toInt();
        } else if (key == QLatin1String("readOnly") || key == QLatin1String("required")) {
            if (!v.isBool()) return std::nullopt;
            (key == QLatin1String("readOnly") ? p.readOnly : p.required) = v.toBool();
        } else if (key == QLatin1String("charLimit")) {
            if (!v.isDouble() || v.toDouble() != std::floor(v.toDouble()) || v.toDouble() < 0 || v.toDouble() > (1 << 30)) return std::nullopt;
            p.charLimit = v.toInt();
        } else if (key == QLatin1String("textSize")) {
            if (!v.isDouble() || !std::isfinite(v.toDouble()) || v.toDouble() < 0 || v.toDouble() > 10000) return std::nullopt;
            p.textSize = v.toDouble();
        } else if (key == QLatin1String("textColour") || key == QLatin1String("fillColour") || key == QLatin1String("strokeColour")) {
            if (!v.isString() || !colourComponents(v.toString())) return std::nullopt;
            (key == QLatin1String("textColour") ? p.textColour : key == QLatin1String("fillColour") ? p.fillColour : p.strokeColour) = v.toString();
        } else if (key == QLatin1String("items")) {
            if (!v.isArray() || v.toArray().size() > 10000) return std::nullopt;
            std::vector<FieldOption> items;
            qsizetype characters = 0;
            for (const QJsonValue& entry : v.toArray()) {
                const QJsonArray pair = entry.toArray();
                if (!entry.isArray() || pair.size() != 2 || !pair[0].isString() || !pair[1].isString()) return std::nullopt;
                characters += pair[0].toString().size() + pair[1].toString().size();
                if (characters > SetFieldValuesCommand::kMaxText) return std::nullopt;
                items.push_back(FieldOption{pair[0].toString(), pair[1].toString()});
            }
            p.items = std::move(items);
        } else {
            return std::nullopt;   // a property this build does not know: a line it cannot replay faithfully
        }
    }
    if (p.isEmpty()) return std::nullopt;
    return p;
}

} // namespace

SetFieldValuesCommand::SetFieldValuesCommand(std::vector<FieldValueChange> changes) : changes_(std::move(changes)) {}

CatalogText SetFieldValuesCommand::name() const
{
    if (changes_.size() == 1 && !firstName_.isEmpty()) return CatalogText{QLatin1String("command.form.setValue"), {firstName_}};
    return CatalogText{QLatin1String("command.form.setValues"), {QString::number(changes_.size())}};
}

Status SetFieldValuesCommand::fits(const FormField& field, const FieldValue& value)
{
    switch (field.type) {
    case FieldType::PushButton:
    case FieldType::Signature:
    case FieldType::Unknown:
        return refused("error.form.fieldNotFillable", field.name);
    default:
        break;
    }
    if (field.isPassword()) return refused("error.form.passwordNotStored", field.name);   // D9-5
    qsizetype characters = 0;
    for (const QString& item : value.items) characters += item.size();
    if (characters > kMaxText) return badValue(field, "too long");

    switch (field.type) {
    case FieldType::Text: {
        if (value.form != ValueForm::Text || value.items.size() != 1) return badValue(field, "not a text");
        if (field.maxLen && *field.maxLen >= 0 && value.items.front().toUcs4().size() > *field.maxLen)
            return badValue(field, "past its maximum length");
        return Status{};
    }
    case FieldType::CheckBox:
    case FieldType::RadioButton: {
        if (value.form != ValueForm::Name || value.items.size() != 1) return badValue(field, "not a state");
        const QString& state = value.items.front();
        if (state == QLatin1String("Off")) return Status{};
        for (int i = 0; i < static_cast<int>(field.widgets.size()); ++i) {
            if (field.onState(i) == state) return Status{};
        }
        return badValue(field, "no widget has that state");
    }
    case FieldType::ComboBox: {
        if (value.form != ValueForm::Text || value.items.size() != 1) return badValue(field, "not a text");
        const bool editable = (field.flags & FieldFlag::Edit) != 0;
        if (!editable && !field.options.empty() && !value.items.front().isEmpty() && !isOption(field, value.items.front()))
            return badValue(field, "not an option");
        return Status{};
    }
    case FieldType::ListBox: {
        if (value.form != ValueForm::Text && value.form != ValueForm::List) return badValue(field, "not a choice");
        if (value.items.size() > 1 && (field.flags & FieldFlag::MultiSelect) == 0) return badValue(field, "one choice only");
        std::set<QString> seen;
        for (const QString& item : value.items) {
            if (!isOption(field, item)) return badValue(field, "not an option");
            if (!seen.insert(item).second) return badValue(field, "chosen twice");
        }
        return Status{};
    }
    default:
        return refused("error.form.fieldNotFillable", field.name);
    }
}

Status SetFieldValuesCommand::permitted(const Document& document) const
{
    if (Status status = document.permissions().may(Operation::FillForm); !status) return status;
    return document.forms().status();
}

bool SetFieldValuesCommand::apply(Document& document, MutationSink& sink)
{
    refusal_.reset();
    richTextDropped_ = 0;
    const auto refuse = [this](Error why) {
        refusal_ = std::move(why);
        return false;
    };
    if (changes_.empty() || static_cast<int>(changes_.size()) > kMaxFields)
        return refuse(refused("error.form.badValue", QString::number(changes_.size())));
    FormModel& forms = document.forms();
    if (Status status = forms.status(); !status) return refuse(status.error());

    // Everything validated before anything changes: the model, then the sink, then the model.
    std::vector<FormField> before;
    std::vector<FormField> after;
    std::set<FieldId> seen;
    std::vector<std::pair<int, PdfRect>> regions;
    int rich = 0;
    for (const FieldValueChange& change : changes_) {
        const FormField* field = forms.mutableField(change.id);
        if (field == nullptr) return refuse(refused("error.form.noField", change.id.toString()));
        if (!seen.insert(change.id).second) return refuse(refused("error.form.fieldTwice", field->name));
        if (!change.value && change.properties.isEmpty()) return refuse(badValue(*field, "nothing to change"));
        if (change.value) {
            if (Status fit = fits(*field, *change.value); !fit) return refuse(fit.error());
        }
        // A password field is never drawn by RawPage (D9-5), so nothing that would draw it is carried.
        if (field->isPassword() && change.properties.changesAppearance()) return refuse(badValue(*field, "password"));
        if (change.display && change.display->size() > kMaxText) return refuse(badValue(*field, "too long"));
        // A journal line's before, on a form that does not hold it: not this form, or not this moment of it.
        if (change.before && (change.before->value != field->value || change.before->display != field->display))
            return refuse(refused("error.form.valueMoved", field->name));
        before.push_back(*field);
        FormField changed = change.value ? withValue(*field, *change.value) : *field;
        changed = withProperties(std::move(changed), change.properties);   // T9 (D9-4)
        changed.display = displayOf(*field, changed, change);
        if (field->type == FieldType::Text && (field->flags & FieldFlag::RichText) != 0) ++rich;
        for (const FieldWidget& widget : changed.widgets) {
            if (widget.page >= 0 && widget.hasRect) regions.emplace_back(widget.page, widget.rect);
        }
        after.push_back(std::move(changed));
    }
    if (Status written = sink.setFieldValues(after); !written) return refuse(written.error());

    for (std::size_t i = 0; i < changes_.size(); ++i) {
        *forms.mutableField(changes_[i].id) = after[i];
        changes_[i].before = FieldValueChange::Before{before[i].value, before[i].display};
    }
    before_ = std::move(before);
    scope_ = regions.empty() ? Scope::nothing() : Scope::annotationRegions(std::move(regions));
    richTextDropped_ = rich;
    firstName_ = before_.front().name;
    return true;
}

bool SetFieldValuesCommand::revert(Document& document, MutationSink& sink)
{
    // The journal undoes in order, so the model is what this command made and `before_` is exact.
    if (before_.empty() || before_.size() != changes_.size()) return false;
    FormModel& forms = document.forms();
    for (const FormField& field : before_) {
        if (forms.mutableField(field.id) == nullptr) return false;
    }
    if (!sink.setFieldValues(before_)) return false;
    for (const FormField& field : before_) *forms.mutableField(field.id) = field;
    return true;
}

QJsonObject SetFieldValuesCommand::serialize() const
{
    QJsonArray fields;
    for (const FieldValueChange& change : changes_) {
        QJsonObject entry{{QStringLiteral("id"), change.id.toString()}};
        if (change.value) entry.insert(QStringLiteral("value"), valueJson(*change.value));
        if (change.display) entry.insert(QStringLiteral("display"), *change.display);
        if (!change.properties.isEmpty()) entry.insert(QStringLiteral("properties"), propertiesJson(change.properties));
        if (change.before) {
            QJsonObject before{{QStringLiteral("value"), valueJson(change.before->value)}};
            if (change.before->display) before.insert(QStringLiteral("display"), *change.before->display);
            entry.insert(QStringLiteral("before"), before);
        }
        fields.append(entry);
    }
    return QJsonObject{{QStringLiteral("type"), QLatin1String(kTypeId)}, {QStringLiteral("fields"), fields}};
}

Result<std::unique_ptr<Command>> SetFieldValuesCommand::deserialize(const QJsonObject& json)
{
    const QJsonValue type = json.value(QStringLiteral("type"));
    if (!type.isString() || type.toString() != kTypeId) return badCommand("type");
    const QJsonValue fields = json.value(QStringLiteral("fields"));
    if (!fields.isArray() || fields.toArray().isEmpty() || fields.toArray().size() > kMaxFields) return badCommand("fields");
    std::vector<FieldValueChange> changes;
    for (const QJsonValue& value : fields.toArray()) {
        if (!value.isObject()) return badCommand("fields");
        const QJsonObject entry = value.toObject();
        // A key this build does not know is a line it cannot replay faithfully (AnnotationCommands' rule for a property).
        for (const QString& key : entry.keys()) {
            if (key != QLatin1String("id") && key != QLatin1String("value") && key != QLatin1String("display")
                && key != QLatin1String("properties") && key != QLatin1String("before"))
                return badCommand("fields");
        }
        FieldValueChange change;
        const QJsonValue id = entry.value(QStringLiteral("id"));
        if (!id.isString()) return badCommand("id");
        const std::optional<FieldId> parsed = FieldId::fromString(id.toString());
        if (!parsed || !parsed->isValid()) return badCommand("id");
        change.id = *parsed;
        if (entry.contains(QStringLiteral("value"))) {
            const std::optional<FieldValue> after = valueFrom(entry.value(QStringLiteral("value")));
            if (!after) return badCommand("value");
            change.value = *after;
        }
        if (entry.contains(QStringLiteral("properties"))) {
            const std::optional<FieldProperties> properties = propertiesFrom(entry.value(QStringLiteral("properties")));
            if (!properties) return badCommand("properties");
            change.properties = *properties;
        }
        if (!change.value && change.properties.isEmpty()) return badCommand("value");
        if (entry.contains(QStringLiteral("display"))) {
            const QJsonValue display = entry.value(QStringLiteral("display"));
            if (!display.isString() || display.toString().size() > kMaxText) return badCommand("display");
            change.display = display.toString();
        }
        if (entry.contains(QStringLiteral("before"))) {
            const QJsonValue beforeValue = entry.value(QStringLiteral("before"));
            if (!beforeValue.isObject()) return badCommand("before");
            const QJsonObject before = beforeValue.toObject();
            const std::optional<FieldValue> was = valueFrom(before.value(QStringLiteral("value")));
            if (!was) return badCommand("before");
            FieldValueChange::Before held{*was, std::nullopt};
            if (before.contains(QStringLiteral("display"))) {
                const QJsonValue display = before.value(QStringLiteral("display"));
                if (!display.isString() || display.toString().size() > kMaxText) return badCommand("before");
                held.display = display.toString();
            }
            change.before = std::move(held);
        }
        changes.push_back(std::move(change));
    }
    return std::unique_ptr<Command>(new SetFieldValuesCommand(std::move(changes)));
}

// ---- SetFormOpenActionCommand (T9, D9-20) ------------------------------------------------------------------------

SetFormOpenActionCommand::SetFormOpenActionCommand(bool clear)
    : clear_(clear)
{
}

CatalogText SetFormOpenActionCommand::name() const
{
    return CatalogText{QLatin1String(clear_ ? "command.form.clearOnOpen" : "command.form.keepOnOpen"), {}};
}

QJsonObject SetFormOpenActionCommand::serialize() const
{
    return QJsonObject{{QStringLiteral("type"), QLatin1String(kTypeId)}, {QStringLiteral("clear"), clear_}};
}

Result<std::unique_ptr<Command>> SetFormOpenActionCommand::deserialize(const QJsonObject& json)
{
    const QJsonValue type = json.value(QStringLiteral("type"));
    if (!type.isString() || type.toString() != kTypeId) return badCommand("type");
    for (const QString& key : json.keys()) {
        if (key != QLatin1String("type") && key != QLatin1String("clear")) return badCommand("clear");
    }
    const QJsonValue clear = json.value(QStringLiteral("clear"));
    if (!clear.isBool()) return badCommand("clear");
    return std::unique_ptr<Command>(std::make_unique<SetFormOpenActionCommand>(clear.toBool()));
}

Status SetFormOpenActionCommand::permitted(const Document& document) const
{
    if (Status status = document.permissions().may(Operation::FillForm); !status) return status;
    if (!document.forms().hasForm()) return refused("error.form.noForm", QString());
    return document.forms().status();
}

FieldAction SetFormOpenActionCommand::clearingAction(const std::optional<FieldAction>& before)
{
    FieldAction reset;
    reset.type = QStringLiteral("ResetForm");
    reset.target.kind = OutlineAction::Kind::ResetForm;
    if (before) {
        FieldAction head = *before;
        std::vector<FieldAction> chain = std::move(head.next);
        head.next.clear();
        head.chained = 0;
        reset.next.push_back(std::move(head));
        for (FieldAction& next : chain) reset.next.push_back(std::move(next));
    }
    reset.chained = static_cast<int>(reset.next.size());
    return reset;
}

std::optional<FieldAction> SetFormOpenActionCommand::withoutClearing(const FieldAction& clearing)
{
    if (clearing.next.empty()) return std::nullopt;
    FieldAction head = clearing.next.front();
    head.next.assign(clearing.next.begin() + 1, clearing.next.end());
    head.chained = static_cast<int>(head.next.size());
    return head;
}

bool SetFormOpenActionCommand::apply(Document& document, MutationSink& sink)
{
    refusal_.reset();
    FormModel& forms = document.forms();
    if (Status status = forms.status(); !status) {
        refusal_ = status.error();
        return false;
    }
    if (forms.clearsOnOpen() == clear_) {
        refusal_ = refused("error.form.openActionUnchanged", QString());
        return false;
    }
    if (Status written = sink.setFormClearsOnOpen(clear_); !written) {
        refusal_ = written.error();
        return false;
    }
    before_ = forms.openAction();
    forms.setOpenAction(clear_ ? std::optional<FieldAction>(clearingAction(before_)) : withoutClearing(*before_));
    applied_ = true;
    return true;
}

bool SetFormOpenActionCommand::revert(Document& document, MutationSink& sink)
{
    if (!applied_) return false;
    if (!sink.setFormClearsOnOpen(!clear_)) return false;
    document.forms().setOpenAction(before_);
    applied_ = false;
    return true;
}

} // namespace rawpage::core
