// core/doc/FormField -- implementation. Stage 9 T3. The header says what a field is.

#include "core/doc/FormField.h"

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
    FieldId id;
    id.kind = Kind::Direct;
    id.object = holder;
    id.position = position;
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
    case Kind::Direct: return object >= 0 && position >= 0;
    case Kind::Created: return !nm.isEmpty();
    }
    return false;
}

bool FieldId::operator<(const FieldId& other) const
{
    if (kind != other.kind) return kind < other.kind;
    switch (kind) {
    case Kind::Object: return object < other.object;
    case Kind::Direct: return object != other.object ? object < other.object : position < other.position;
    case Kind::Created: return nm < other.nm;
    }
    return false;
}

QString FieldId::toString() const
{
    switch (kind) {
    case Kind::Object: return QStringLiteral("obj:%1").arg(object);
    case Kind::Direct: return QStringLiteral("direct:%1:%2").arg(object).arg(position);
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
        bool okHolder = false;
        bool okPosition = false;
        if (parts.size() == 2) {
            const long long holder = parts[0].toLongLong(&okHolder);
            const int position = parts[1].toInt(&okPosition);
            if (okHolder && okPosition && holder >= 0 && position >= 0) return ofDirect(holder, position);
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

} // namespace rawpage::core
