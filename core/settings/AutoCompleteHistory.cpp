// core/settings/AutoCompleteHistory -- implementation. Stage 9 T6. The header says what is never recorded and why.

#include "core/settings/AutoCompleteHistory.h"

namespace rawpage::core {

bool AutoCompleteHistory::records(const FormField& field)
{
    return field.type == FieldType::Text && !field.isPassword() && (field.flags & FieldFlag::FileSelect) == 0;
}

QStringList AutoCompleteHistory::recorded(QStringList list, const QString& value)
{
    if (value.trimmed().isEmpty()) return list;
    list.removeAll(value);
    list.prepend(value);
    while (list.size() > kCapacity) list.removeLast();
    return list;
}

QStringList AutoCompleteHistory::matching(const QStringList& list, const QString& prefix)
{
    QStringList out;
    if (prefix.isEmpty()) return out;
    for (const QString& item : list) {
        if (item.size() > prefix.size() && item.startsWith(prefix, Qt::CaseInsensitive)) out << item;
    }
    return out;
}

bool AutoCompleteHistory::note(Settings& settings, const FormField& field, const QString& value)
{
    if (!settings.get(keys::forms::autoComplete) || !records(field)) return false;
    const QStringList before = settings.get(keys::forms::autoCompleteHistory);
    const QStringList after = recorded(before, value);
    if (after == before) return false;
    settings.set(keys::forms::autoCompleteHistory, after);
    return true;
}

QStringList AutoCompleteHistory::suggestions(const Settings& settings, const FormField& field, const QString& prefix)
{
    if (!settings.get(keys::forms::autoComplete) || !records(field)) return {};
    return matching(settings.get(keys::forms::autoCompleteHistory), prefix);
}

QStringList AutoCompleteHistory::offered(const Settings& settings, const FormField& field)
{
    if (!settings.get(keys::forms::autoComplete) || !records(field)) return {};
    return settings.get(keys::forms::autoCompleteHistory);
}

void AutoCompleteHistory::clear(Settings& settings)
{
    settings.set(keys::forms::autoCompleteHistory, QStringList{});
}

} // namespace rawpage::core
