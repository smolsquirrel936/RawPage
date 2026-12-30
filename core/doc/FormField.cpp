// core/doc/FormField -- implementation. Stage 9 T3. The header says what a field is.

#include "core/doc/FormField.h"

#include "core/doc/TypedText.h"

#include <QJsonArray>
#include <QJsonDocument>

#include <algorithm>
#include <cmath>

namespace rawpage::core {

FieldType fieldTypeOf(const QString& ft, std::uint32_t flags) noexcept
{
    if (ft == QLatin1String("Tx")) return FieldType::Text;
    if (ft == QLatin1String("Sig")) return FieldType::Signature;
    if (ft == QLatin1String("Ch")) return (flags & FieldFlag::Combo) != 0 ? FieldType::ComboBox : FieldType::ListBox;
    if (ft == QLatin1String("Btn")) {
        // Pushbutton wins over Radio when a file sets both: ISO 32000-1 Table 226 says Radio "if Pushbutton is clear",
        // and PDFium reads them in the same order.
        if ((flags & FieldFlag::Pushbutton) != 0) return FieldType::PushButton;
        if ((flags & FieldFlag::Radio) != 0) return FieldType::RadioButton;
        return FieldType::CheckBox;
    }
    return FieldType::Unknown;
}

QLatin1String fieldTypeName(FieldType type) noexcept
{
    switch (type) {
    case FieldType::PushButton: return QLatin1String("pushbutton");
    case FieldType::CheckBox: return QLatin1String("checkbox");
    case FieldType::RadioButton: return QLatin1String("radio");
    case FieldType::ComboBox: return QLatin1String("combo");
    case FieldType::ListBox: return QLatin1String("list");
    case FieldType::Text: return QLatin1String("text");
    case FieldType::Signature: return QLatin1String("signature");
    case FieldType::Unknown: break;
    }
    return QLatin1String("unknown");
}

FieldId FieldId::ofObject(long long number)
{
    FieldId id;
    id.kind = Kind::Object;
    id.object = number;
    return id;
}

FieldId FieldId::ofDirect(long long holder, int position)
{
    return ofDirect(holder, std::vector<int>{position});
}

FieldId FieldId::ofDirect(long long holder, std::vector<int> path)
{
    FieldId id;
    id.kind = Kind::Direct;
    id.object = holder;
    id.path = std::move(path);
    return id;
}

FieldId FieldId::ofCreated(const QString& nm)
{
    FieldId id;
    id.kind = Kind::Created;
    id.nm = nm;
    return id;
}

bool FieldId::isValid() const noexcept
{
    switch (kind) {
    case Kind::Object: return object > 0;
    case Kind::Direct:
        return object >= 0 && !path.empty() && path.size() <= kMaxPath
               && std::all_of(path.begin(), path.end(), [](int index) { return index >= 0; });
    case Kind::Created: return !nm.isEmpty();
    }
    return false;
}

bool FieldId::operator<(const FieldId& other) const
{
    if (kind != other.kind) return kind < other.kind;
    switch (kind) {
    case Kind::Object: return object < other.object;
    case Kind::Direct: return object != other.object ? object < other.object : path < other.path;
    case Kind::Created: return nm < other.nm;
    }
    return false;
}

QString FieldId::toString() const
{
    switch (kind) {
    case Kind::Object: return QStringLiteral("obj:%1").arg(object);
    case Kind::Direct: {
        QStringList steps;
        for (const int index : path) steps.append(QString::number(index));
        return QStringLiteral("direct:%1:%2").arg(object).arg(steps.join(QLatin1Char('.')));
    }
    case Kind::Created: return QStringLiteral("nm:") + nm;
    }
    return QString();
}

std::optional<FieldId> FieldId::fromString(const QString& text)
{
    if (text.startsWith(QLatin1String("obj:"))) {
        bool ok = false;
        const long long number = text.mid(4).toLongLong(&ok);
        if (ok && number > 0) return ofObject(number);
    } else if (text.startsWith(QLatin1String("direct:"))) {
        const QStringList parts = text.mid(7).split(QLatin1Char(':'));
        if (parts.size() == 2) {
            bool okHolder = false;
            const long long holder = parts[0].toLongLong(&okHolder);
            const QStringList steps = parts[1].split(QLatin1Char('.'));
            if (!okHolder || holder < 0 || steps.size() > static_cast<qsizetype>(kMaxPath)) return std::nullopt;
            std::vector<int> path;
            for (const QString& step : steps) {
                bool okStep = false;
                const int index = step.toInt(&okStep);
                if (!okStep || index < 0) return std::nullopt;
                path.push_back(index);
            }
            return ofDirect(holder, std::move(path));
        }
    } else if (text.startsWith(QLatin1String("nm:")) && text.size() > 3) {
        return ofCreated(text.mid(3));
    }
    return std::nullopt;
}

std::optional<QString> FormField::comparableValue() const
{
    if (type == FieldType::CheckBox || type == FieldType::RadioButton) {
        // Each widget's on state: the first appearance name that is not Off (PDFium's `GetOnStateName`).
        QStringList onStates;
        for (const FieldWidget& widget : widgets) {
            QString on;
            for (const QString& appearanceName : widget.states) {
                if (appearanceName != QLatin1String("Off")) {
                    on = appearanceName;
                    break;
                }
            }
            if (on.isEmpty()) return std::nullopt;   // no on state to read: the engine calls it off whatever /V says
            onStates << on;
        }
        const QString named = value.form == ValueForm::Name || value.form == ValueForm::Text ? value.first() : QString();
        if (named.isEmpty() || named == QLatin1String("Off")) return QStringLiteral("Off");
        if (!options.empty()) {
            const qsizetype index = onStates.indexOf(named);
            if (index >= 0 && static_cast<std::size_t>(index) < options.size())
                return options[static_cast<std::size_t>(index)].exportValue;
        }
        return named;
    }
    if (value.form == ValueForm::Text || value.form == ValueForm::List || value.form == ValueForm::Name)
        return value.first();
    if (value.form == ValueForm::Other) return QString();
    if (type != FieldType::Text) {
        if (defaultValue.form == ValueForm::Text || defaultValue.form == ValueForm::List
            || defaultValue.form == ValueForm::Name)
            return defaultValue.first();
    }
    return QString();
}

QString FormField::searchableValue() const
{
    if (isPassword()) return QString();
    if (value.form == ValueForm::Other || value.form == ValueForm::Absent) return QString();
    return value.items.join(QLatin1Char('\n'));
}

QString FormField::displayText() const
{
    switch (type) {
    case FieldType::Text:
        return isPassword() ? QString() : value.items.join(QLatin1Char('\r'));
    case FieldType::ComboBox: {
        const QString chosen = value.first();
        for (const FieldOption& option : options) {
            if (option.exportValue == chosen) return option.display;
        }
        return chosen;
    }
    default:
        return QString();
    }
}

QString FormField::onState(int index) const
{
    if (index < 0 || index >= static_cast<int>(widgets.size())) return QString();
    const FieldWidget& widget = widgets[static_cast<std::size_t>(index)];
    for (const QString& state : widget.states) {
        if (state != QLatin1String("Off")) return state;
    }
    if (!widget.state.isEmpty() && widget.state != QLatin1String("Off")) return widget.state;
    if (index < static_cast<int>(options.size()) && !options[static_cast<std::size_t>(index)].exportValue.isEmpty())
        return options[static_cast<std::size_t>(index)].exportValue;
    return type == FieldType::CheckBox ? QStringLiteral("Yes") : QString::number(index);
}

FormField withValue(FormField field, FieldValue value)
{
    field.value = std::move(value);
    if (field.type == FieldType::ListBox) {
        field.selected.clear();
        for (int i = 0; i < static_cast<int>(field.options.size()); ++i) {
            if (field.value.items.contains(field.options[static_cast<std::size_t>(i)].exportValue)) field.selected.push_back(i);
        }
    }
    const bool button = field.type == FieldType::CheckBox || field.type == FieldType::RadioButton;
    // Each on state first: a widget's is read from the states it has before this value redraws them.
    std::vector<QString> on;
    for (int i = 0; i < static_cast<int>(field.widgets.size()); ++i) on.push_back(button ? field.onState(i) : QString());
    for (std::size_t i = 0; i < field.widgets.size(); ++i) {
        FieldWidget& widget = field.widgets[i];
        widget.appearance = true;
        if (!button) continue;
        widget.states = QStringList{on[i], QStringLiteral("Off")};
        widget.state = !on[i].isEmpty() && field.value.first() == on[i] ? on[i] : QStringLiteral("Off");
    }
    return field;
}


// ---- What a person's fill means (Stage 9 T6) -- the header says why one rule serves both callers ---------------------

FieldValue typedValue(const FormField& field, const QString& text)
{
    QString value = text;
    if (field.type == FieldType::ComboBox) {
        for (const FieldOption& option : field.options) {
            const QString shown = option.display.isEmpty() ? option.exportValue : option.display;
            if (shown == text) {
                value = option.exportValue;
                break;
            }
        }
    }
    return FieldValue{ValueForm::Text, QStringList{value}};
}

FieldValue toggledValue(const FormField& field, int index)
{
    const QString off = QStringLiteral("Off");
    if (index < 0 || index >= static_cast<int>(field.widgets.size())) return field.value;
    const QString on = field.onState(index);
    const bool isOn = !field.value.isAbsent() && field.value.first() == on && on != off;
    if (field.type == FieldType::CheckBox) return FieldValue{ValueForm::Name, QStringList{isOn ? off : on}};
    if (field.type == FieldType::RadioButton) {
        if (isOn && (field.flags & FieldFlag::NoToggleToOff) != 0) return FieldValue{ValueForm::Name, QStringList{on}};
        return FieldValue{ValueForm::Name, QStringList{isOn ? off : on}};
    }
    return field.value;
}

FieldValue chosenValue(const FormField& field, std::vector<int> indices)
{
    std::sort(indices.begin(), indices.end());
    indices.erase(std::unique(indices.begin(), indices.end()), indices.end());
    QStringList items;
    for (const int index : indices) {
        if (index >= 0 && index < static_cast<int>(field.options.size()))
            items << field.options[static_cast<std::size_t>(index)].exportValue;
    }
    if (items.size() == 1) return FieldValue{ValueForm::Text, items};
    return FieldValue{ValueForm::List, items};
}

// ---- Properties (Stage 9 T9, D9-4) -------------------------------------------------------------------------------

namespace {

// ISO 32000-1 Table 165.
constexpr std::uint32_t kInvisible = 1u << 0;
constexpr std::uint32_t kHidden = 1u << 1;
constexpr std::uint32_t kPrint = 1u << 2;
constexpr std::uint32_t kNoView = 1u << 5;

// `display` as PDFium's `CJS_Field::SetDisplay` writes it: Invisible always cleared; visible -- Print; hidden -- Hidden
// and Print; noPrint -- neither; noView -- NoView and Print.
std::uint32_t withVisibility(std::uint32_t flags, int visibility)
{
    flags &= ~(kInvisible | kHidden | kNoView | kPrint);
    switch (visibility) {
    case 1: return flags | kHidden | kPrint;
    case 2: return flags;
    case 3: return flags | kNoView | kPrint;
    default: return flags | kPrint;
    }
}

std::uint32_t withFlag(std::uint32_t flags, std::uint32_t flag, bool on)
{
    return on ? flags | flag : flags & ~flag;
}

// `/DA` with a new size or colour: the parsed operators, written back; a `/DA` with no font named keeps its size as
// Helvetica's, as every reader defaults it.
QString daWith(const QString& da, const std::optional<double>& size, const std::optional<std::vector<double>>& colour)
{
    DefaultAppearance parsed = DefaultAppearance::parse(da).value_or(DefaultAppearance{});
    if (parsed.font.isEmpty()) parsed.font = QStringLiteral("Helv");
    if (size) parsed.size = *size;
    if (colour && !colour->empty()) parsed.colour = *colour;   // `T`, no colour, leaves the text's as it was
    return parsed.toString();
}

std::optional<double> numberOf(const QString& text)
{
    bool ok = false;
    const double value = text.trimmed().toDouble(&ok);
    if (!ok || !std::isfinite(value)) return std::nullopt;
    return value;
}

} // namespace

bool FieldProperties::changesAppearance() const noexcept
{
    return textSize.has_value() || textColour.has_value() || fillColour.has_value() || strokeColour.has_value()
           || items.has_value();
}

std::optional<std::vector<double>> colourComponents(const QString& colour)
{
    const QStringList parts = colour.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    if (parts.isEmpty()) return std::nullopt;
    const QString& space = parts.front();
    const qsizetype wanted = space == QLatin1String("T")     ? 1
                             : space == QLatin1String("G")   ? 2
                             : space == QLatin1String("RGB") ? 4
                             : space == QLatin1String("CMYK") ? 5
                                                              : -1;
    if (wanted < 0 || parts.size() != wanted) return std::nullopt;
    std::vector<double> out;
    for (qsizetype i = 1; i < parts.size(); ++i) {
        const std::optional<double> component = numberOf(parts[i]);
        if (!component) return std::nullopt;
        out.push_back(std::clamp(*component, 0.0, 1.0));
    }
    return out;
}

std::optional<FieldProperties> FieldProperties::fromScript(const std::map<QString, QString>& members)
{
    FieldProperties out;
    const auto member = [&members](const char* name) -> const QString* {
        const auto found = members.find(QLatin1String(name));
        return found != members.end() ? &found->second : nullptr;
    };
    const auto truth = [](const QString& text) -> std::optional<bool> {
        if (text == QLatin1String("true")) return true;
        if (text == QLatin1String("false")) return false;
        return std::nullopt;
    };
    if (const QString* display = member("display")) {
        bool ok = false;
        const int value = display->toInt(&ok);
        if (ok && value >= 0 && value <= 3) out.visibility = value;
    }
    if (const QString* readOnly = member("readonly")) out.readOnly = truth(*readOnly);
    if (const QString* required = member("required")) out.required = truth(*required);
    if (const QString* limit = member("charLimit")) {
        bool ok = false;
        const int value = limit->toInt(&ok);
        if (ok && value >= 0) out.charLimit = value;
    }
    if (const QString* size = member("textSize")) {
        if (const std::optional<double> value = numberOf(*size); value && *value >= 0.0) out.textSize = *value;
    }
    if (const QString* colour = member("textColor"); colour && colourComponents(*colour)) out.textColour = *colour;
    if (const QString* colour = member("fillColor"); colour && colourComponents(*colour)) out.fillColour = *colour;
    if (const QString* colour = member("strokeColor"); colour && colourComponents(*colour)) out.strokeColour = *colour;
    if (const QString* items = member("items")) {
        // `setItems`'s answer: a JSON array of [export, display] pairs (`core/forms/FieldScript`).
        const QJsonDocument json = QJsonDocument::fromJson(items->toUtf8());
        if (json.isArray()) {
            std::vector<FieldOption> options;
            bool readable = true;
            for (const QJsonValue& entry : json.array()) {
                const QJsonArray pair = entry.toArray();
                if (!entry.isArray() || pair.size() != 2 || !pair[0].isString() || !pair[1].isString()) {
                    readable = false;
                    break;
                }
                options.push_back(FieldOption{pair[0].toString(), pair[1].toString()});
            }
            if (readable) out.items = std::move(options);
        }
    }
    if (out.isEmpty()) return std::nullopt;
    return out;
}

FormField withProperties(FormField field, const FieldProperties& properties)
{
    if (properties.visibility) {
        for (FieldWidget& widget : field.widgets) widget.annotationFlags = withVisibility(widget.annotationFlags, *properties.visibility);
    }
    if (properties.readOnly) field.flags = withFlag(field.flags, FieldFlag::ReadOnly, *properties.readOnly);
    if (properties.required) field.flags = withFlag(field.flags, FieldFlag::Required, *properties.required);
    if (properties.charLimit) field.maxLen = *properties.charLimit > 0 ? std::optional<int>(*properties.charLimit) : std::nullopt;
    if (properties.textSize || properties.textColour) {
        const std::optional<std::vector<double>> colour =
            properties.textColour ? colourComponents(*properties.textColour) : std::nullopt;
        field.da = daWith(field.da, properties.textSize, colour);
        for (FieldWidget& widget : field.widgets) {
            if (!widget.look.da.isEmpty()) widget.look.da = daWith(widget.look.da, properties.textSize, colour);
        }
    }
    if (properties.fillColour) {
        const std::vector<double> colour = colourComponents(*properties.fillColour).value_or(std::vector<double>{});
        for (FieldWidget& widget : field.widgets) widget.look.background = colour;
    }
    if (properties.strokeColour) {
        const std::vector<double> colour = colourComponents(*properties.strokeColour).value_or(std::vector<double>{});
        for (FieldWidget& widget : field.widgets) widget.look.border = colour;
    }
    if (properties.items) {
        field.options = *properties.items;
        // A list's chosen indices follow its value into the new options.
        if (field.type == FieldType::ListBox) {
            field.selected.clear();
            for (int i = 0; i < static_cast<int>(field.options.size()); ++i) {
                if (field.value.items.contains(field.options[static_cast<std::size_t>(i)].exportValue)) field.selected.push_back(i);
            }
        }
    }
    return field;
}

} // namespace rawpage::core
