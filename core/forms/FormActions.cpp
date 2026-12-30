// core/forms/FormActions -- implementation. Stage 9 T9. The header says what each action does.

#include "core/forms/FormActions.h"

#include <algorithm>
#include <set>
#include <string_view>

namespace rawpage::core::forms {

namespace {

struct NamedRow {
    std::string_view name;
    ActionId id;
};

constexpr NamedRow kNamed[] = {
#define RAWPAGE_NAMED_ACTION(Name, Enumerator) NamedRow{Name, ActionId::Enumerator},
#include "core/forms/NamedActions.def"
#undef RAWPAGE_NAMED_ACTION
};

bool resettable(const FormField& field)
{
    return field.type != FieldType::PushButton && field.type != FieldType::Signature && field.type != FieldType::Unknown;
}

// What a field holds when it holds nothing, in the form its type takes.
FieldValue emptyOf(const FormField& field)
{
    switch (field.type) {
    case FieldType::CheckBox:
    case FieldType::RadioButton: return FieldValue{ValueForm::Name, {QStringLiteral("Off")}};
    case FieldType::ListBox: return FieldValue{ValueForm::List, {}};
    default: return FieldValue{ValueForm::Text, {QString()}};
    }
}

} // namespace

std::vector<const FieldAction*> stepsOf(const FieldAction& action)
{
    std::vector<const FieldAction*> out{&action};
    for (const FieldAction& next : action.next) out.push_back(&next);
    return out;
}

ActionKind kindOf(const FieldAction& action)
{
    const QString& type = action.type;
    if (type == QLatin1String("GoTo") || type == QLatin1String("GoToR") || type == QLatin1String("URI")) return ActionKind::Follow;
    if (type == QLatin1String("JavaScript")) return ActionKind::Script;
    if (type == QLatin1String("ResetForm")) return ActionKind::Reset;
    if (type == QLatin1String("Hide")) return ActionKind::Hide;
    if (type == QLatin1String("SubmitForm")) return ActionKind::Submit;
    if (type == QLatin1String("Named")) return ActionKind::Named;
    return ActionKind::Reported;
}

std::vector<std::size_t> namedFields(const FormModel& model, const QStringList& names, bool exclude)
{
    std::vector<std::size_t> out;
    const std::size_t count = model.fields().size();
    if (names.isEmpty()) {
        for (std::size_t i = 0; i < count; ++i) out.push_back(i);
        return out;
    }
    std::set<std::size_t> named;
    for (const QString& name : names)
        for (const std::size_t i : model.fieldsUnder(name)) named.insert(i);
    for (std::size_t i = 0; i < count; ++i) {
        if ((named.count(i) != 0) != exclude) out.push_back(i);
    }
    return out;
}

FieldValue resetValueOf(const FormField& field)
{
    return field.defaultValue.isAbsent() ? emptyOf(field) : field.defaultValue;
}

bool holdsNothing(const FormField& field)
{
    if ((field.type == FieldType::CheckBox || field.type == FieldType::RadioButton) && field.value.first() == QLatin1String("Off"))
        return true;
    return std::all_of(field.value.items.begin(), field.value.items.end(), [](const QString& item) { return item.isEmpty(); });
}

ResetPlan resetChanges(const FormModel& model, const QStringList& names, bool exclude)
{
    ResetPlan plan;
    for (const std::size_t i : namedFields(model, names, exclude)) {
        const FormField& field = model.fields()[i];
        if (!resettable(field) || field.isPassword()) continue;
        const FieldValue reset = resetValueOf(field);
        // Already there: the same value, or nothing where it is to hold nothing.
        if (field.value == reset) continue;
        if (field.defaultValue.isAbsent() && (field.value.isAbsent() || holdsNothing(field))) continue;
        if (!SetFieldValuesCommand::fits(field, reset)) {
            plan.unfit.push_back(i);
            continue;
        }
        FieldValueChange change;
        change.id = field.id;
        change.value = reset;
        plan.changes.push_back(std::move(change));
    }
    return plan;
}

std::vector<FieldValueChange> hideChanges(const FormModel& model, const QStringList& names, bool hide)
{
    std::vector<FieldValueChange> out;
    std::set<std::size_t> named;
    for (const QString& name : names)
        for (const std::size_t i : model.fieldsUnder(name)) named.insert(i);
    for (const std::size_t i : named) {
        const FormField& field = model.fields()[i];
        FieldProperties properties;
        properties.visibility = hide ? 1 : 0;
        if (withProperties(field, properties) == field) continue;
        FieldValueChange change;
        change.id = field.id;
        change.properties = properties;
        out.push_back(std::move(change));
    }
    return out;
}

std::optional<ActionId> namedAction(const QString& name)
{
    const QByteArray utf8 = name.toUtf8();
    const std::string_view wanted(utf8.constData(), static_cast<std::size_t>(utf8.size()));
    for (const NamedRow& row : kNamed) {
        if (row.name == wanted) return row.id;
    }
    return std::nullopt;
}

SubmitPlan submitPlan(const FormModel& model, const FieldAction& action)
{
    SubmitPlan plan;
    const int flags = action.flags;
    if ((flags & kSubmitPdf) != 0) plan.format = SubmitPlan::Format::Pdf;
    else if ((flags & kSubmitXfdf) != 0) plan.format = SubmitPlan::Format::Xfdf;
    else if ((flags & kSubmitExportFormat) != 0) plan.format = SubmitPlan::Format::Html;
    plan.url = action.target.uri;
    const bool noValues = (flags & kSubmitIncludeNoValueFields) != 0;
    for (const std::size_t i : namedFields(model, action.fields, (flags & kFlagExclude) != 0)) {
        const FormField& field = model.fields()[i];
        if (field.isRequired() && field.type != FieldType::PushButton && holdsNothing(field)) plan.missing.push_back(i);
        // Sent: a field with a value -- not a push button, not one marked not to be exported, never a password (D9-5).
        if (field.type == FieldType::PushButton || field.isNoExport() || field.isPassword()) continue;
        if (field.value.isAbsent() && !noValues) continue;
        plan.data.fields.push_back(Fdf::Field{field.name, field.value});
    }
    return plan;
}

} // namespace rawpage::core::forms
