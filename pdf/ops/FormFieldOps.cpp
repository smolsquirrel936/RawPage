// pdf/ops/FormFieldOps -- implementation. Stage 9 T5. The header says what a value owns.

#include "pdf/ops/FormFieldOps.h"

#include "pdf/ops/AnnotationOps.h"

#include <algorithm>

namespace rawpage::pdf::ops {

using cos::CosObject;

namespace {

core::Error formError(const char* key, const QString& context = QString())
{
    return core::Error{core::ErrorCode::InvalidArgument, QLatin1String(key), context};
}

CosObject set(const CosObject& dictionary, const std::string& key, std::optional<CosObject> value)
{
    if (!value) return dictionary.has(key) ? AnnotationOps::withoutEntry(dictionary, key) : dictionary;
    return AnnotationOps::withEntry(dictionary, key, std::move(*value));
}

CosObject colourArray(const std::vector<double>& colour)
{
    std::vector<CosObject> items;
    for (const double component : colour) items.push_back(CosObject::makeReal(component));
    return CosObject::makeArray(std::move(items));
}

const core::FieldWidget* widgetIn(const core::FormField& field, long long number)
{
    const auto found = std::find_if(field.widgets.begin(), field.widgets.end(),
                                    [number](const core::FieldWidget& w) { return w.object == number; });
    return found != field.widgets.end() ? &*found : nullptr;
}

} // namespace

bool FormFieldOps::sameProperties(const core::FormField& field, const core::FormField& disk)
{
    if (field.flags != disk.flags || field.maxLen != disk.maxLen || field.options != disk.options) return false;
    if (field.widgets.size() != disk.widgets.size()) return false;
    for (std::size_t i = 0; i < field.widgets.size(); ++i) {
        const core::FieldWidget& a = field.widgets[i];
        const core::FieldWidget& b = disk.widgets[i];
        if (a.annotationFlags != b.annotationFlags || a.look.background != b.look.background || a.look.border != b.look.border)
            return false;
    }
    return true;
}

CosObject FormFieldOps::withProperties(const CosObject& dictionary, long long number, const core::FormField& field,
                                       const core::FormField& disk, const Lookup& current)
{
    CosObject out = dictionary;
    if (number == field.id.object) {
        if (field.flags != disk.flags) out = set(out, "Ff", CosObject::makeInteger(static_cast<long long>(field.flags)));
        if (field.maxLen != disk.maxLen)
            out = set(out, "MaxLen", field.maxLen ? std::optional<CosObject>(CosObject::makeInteger(*field.maxLen)) : std::nullopt);
        if (field.options != disk.options) {
            std::vector<CosObject> options;
            for (const core::FieldOption& option : field.options) {
                // As a pair only where the two differ, as `setItems` and every writer do.
                if (option.exportValue == option.display) {
                    options.push_back(AnnotationOps::textString(option.display));
                } else {
                    options.push_back(CosObject::makeArray({AnnotationOps::textString(option.exportValue),
                                                            AnnotationOps::textString(option.display)}));
                }
            }
            out = set(out, "Opt", options.empty() ? std::nullopt : std::optional<CosObject>(CosObject::makeArray(std::move(options))));
        }
    }
    const core::FieldWidget* widget = widgetIn(field, number);
    const core::FieldWidget* was = widgetIn(disk, number);
    if (widget == nullptr || was == nullptr) return out;
    if (widget->annotationFlags != was->annotationFlags)
        out = set(out, "F", CosObject::makeInteger(static_cast<long long>(widget->annotationFlags)));
    const bool background = widget->look.background != was->look.background;
    const bool border = widget->look.border != was->look.border;
    if (background || border) {
        CosObject mk = CosObject::makeDictionary({});
        if (const CosObject* held = out.find("MK")) {
            if (held->isDictionary()) {
                mk = *held;
            } else if (held->isReference()) {
                if (std::optional<CosObject> resolved = current(held->reference().number); resolved && resolved->isDictionary()) mk = *resolved;
            }
        }
        if (background) mk = set(mk, "BG", widget->look.background.empty() ? std::nullopt : std::optional<CosObject>(colourArray(widget->look.background)));
        if (border) mk = set(mk, "BC", widget->look.border.empty() ? std::nullopt : std::optional<CosObject>(colourArray(widget->look.border)));
        out = set(out, "MK", std::move(mk));
    }
    return out;
}

const std::vector<std::string>& FormFieldOps::fieldKeys()
{
    static const std::vector<std::string> keys{"V", "RV", "I", "DA"};
    return keys;
}

const std::vector<std::string>& FormFieldOps::widgetKeys()
{
    static const std::vector<std::string> keys{"AP", "AS", "DA"};
    return keys;
}

std::optional<CosObject> FormFieldOps::valueObject(const core::FieldValue& value)
{
    switch (value.form) {
    case core::ValueForm::Text:
        return AnnotationOps::textString(value.first());
    case core::ValueForm::Name:
        return CosObject::makeName(value.first().toStdString());
    case core::ValueForm::List: {
        std::vector<CosObject> items;
        items.reserve(static_cast<std::size_t>(value.items.size()));
        for (const QString& item : value.items) items.push_back(AnnotationOps::textString(item));
        return CosObject::makeArray(std::move(items));
    }
    case core::ValueForm::Absent:
    case core::ValueForm::Other:
        break;
    }
    return std::nullopt;
}

core::Result<CosObject> FormFieldOps::valued(const CosObject& dictionary, const core::FormField& field, const QString& da)
{
    if (field.isPassword()) return formError("error.form.passwordNotStored", field.name);   // D9-5
    CosObject out = set(dictionary, "V", valueObject(field.value));
    if (field.type == core::FieldType::ListBox) {
        std::optional<CosObject> chosen;
        if (!field.selected.empty()) {
            std::vector<CosObject> indices;
            for (const int index : field.selected) indices.push_back(CosObject::makeInteger(index));
            chosen = CosObject::makeArray(std::move(indices));
        }
        out = set(out, "I", std::move(chosen));
    }
    out = set(out, "RV", std::nullopt);   // D9-12
    if (!da.isEmpty()) out = set(out, "DA", CosObject::makeString(da.toStdString()));
    return out;
}

CosObject FormFieldOps::restored(const CosObject& dictionary, const CosObject& from, const std::vector<std::string>& keys)
{
    CosObject out = dictionary;
    for (const std::string& key : keys) {
        const CosObject* was = from.find(key);
        out = set(out, key, was != nullptr ? std::optional<CosObject>(*was) : std::nullopt);
    }
    return out;
}

core::Result<std::map<long long, CosObject>> FormFieldOps::withResourceFonts(const CosObject& root, const Lookup& current,
                                                                              const std::vector<CosObject::Entry>& fonts)
{
    std::map<long long, CosObject> out;
    if (fonts.empty()) return out;
    if (!root.isReference()) return formError("error.form.noForm");
    const long long rootNumber = root.reference().number;
    const std::optional<CosObject> catalog = current(rootNumber);
    if (!catalog || !catalog->isDictionary()) return formError("error.form.noForm");

    // Each level: its object's number when it is indirect, else -1, and its dictionary.
    const auto level = [&current](const CosObject& value) -> std::pair<long long, std::optional<CosObject>> {
        if (value.isReference()) return {value.reference().number, current(value.reference().number)};
        if (value.isDictionary()) return {-1, value};
        return {-1, std::nullopt};
    };
    const auto [formNumber, form] = level(catalog->get("AcroForm"));
    if (!form || !form->isDictionary()) return formError("error.form.noForm");
    auto [drNumber, dr] = level(form->get("DR"));
    if (!dr || !dr->isDictionary()) {
        drNumber = -1;
        dr = CosObject::makeDictionary({});
    }
    auto [fontNumber, font] = level(dr->get("Font"));
    if (!font || !font->isDictionary()) {
        fontNumber = -1;
        font = CosObject::makeDictionary({});
    }

    CosObject fontDictionary = *font;
    bool added = false;
    for (const CosObject::Entry& entry : fonts) {
        if (fontDictionary.has(entry.key)) continue;
        fontDictionary = AnnotationOps::withEntry(fontDictionary, entry.key, entry.value);
        added = true;
    }
    if (!added) return out;
    if (fontNumber >= 0) {
        out.emplace(fontNumber, std::move(fontDictionary));
        return out;
    }
    CosObject resources = AnnotationOps::withEntry(*dr, "Font", std::move(fontDictionary));
    if (drNumber >= 0) {
        out.emplace(drNumber, std::move(resources));
        return out;
    }
    CosObject formDictionary = AnnotationOps::withEntry(*form, "DR", std::move(resources));
    if (formNumber >= 0) {
        out.emplace(formNumber, std::move(formDictionary));
        return out;
    }
    out.emplace(rootNumber, AnnotationOps::withEntry(*catalog, "AcroForm", std::move(formDictionary)));
    return out;
}

core::Status FormFieldOps::reconcile(cos::XrefTable& written, const std::vector<Expected>& expected)
{
    const auto failed = [](long long number) {
        return core::Error{core::ErrorCode::Corrupted, QLatin1String("error.save.verifyFailed"), QStringLiteral("field:%1").arg(number)};
    };
    for (const Expected& field : expected) {
        auto fetched = written.fetch(field.field);
        if (!fetched || !fetched.value().object.isDictionary()) return failed(field.field);
        CosObject dictionary = fetched.value().object;
        dictionary.clearSpansRecursively();
        const CosObject* value = dictionary.find("V");
        if (field.value.has_value() != (value != nullptr) || (value != nullptr && !(*value == *field.value)))
            return failed(field.field);
        for (const auto& [number, state] : field.states) {
            auto widget = written.fetch(number);
            if (!widget || !widget.value().object.isDictionary()) return failed(number);
            CosObject read = widget.value().object;
            read.clearSpansRecursively();
            const CosObject* as = read.find("AS");
            if (state.has_value() != (as != nullptr) || (as != nullptr && !(*as == *state))) return failed(number);
        }
    }
    return core::Status{};
}

} // namespace rawpage::pdf::ops
