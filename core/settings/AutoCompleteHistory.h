// core/settings/AutoCompleteHistory -- what a person typed into forms, offered back as they type. Stage 9 T6
// (`Stage9-Forms-Plan.md` D9-11).
//
// OFF BY DEFAULT, AND THAT IS THE DECISION THIS FILE SERVES. It records what people type into forms -- names,
// addresses, account numbers -- so nothing is recorded until a person turns `forms/autoComplete` on, and NOTHING HERE
// RECORDS A PASSWORD'S OR A FILE-SELECT FIELD'S VALUE, whoever asks: the refusal is the domain's (convention 11), not a
// widget's habit, so a caller that forgot to check still records nothing.
//
// FREE FUNCTIONS OVER `Settings`, as `ComparePairs`: the list lives in `forms/autoCompleteHistory` (an Internal row --
// state, not a preference) and is read and written whole on each call, through the settings file's own codecs
// (convention 4), on this machine only. NEWEST FIRST, each value once (a value typed again moves to the front), at most
// `kCapacity`. A suggestion is matched by PREFIX, ignoring case, newest first, never the text itself.

#ifndef RAWPAGE_CORE_SETTINGS_AUTOCOMPLETEHISTORY_H
#define RAWPAGE_CORE_SETTINGS_AUTOCOMPLETEHISTORY_H

#include "core/doc/FormField.h"
#include "core/settings/Settings.h"

#include <QString>
#include <QStringList>

namespace rawpage::core {

struct AutoCompleteHistory {
    static constexpr int kCapacity = 500;

    // Whether `field`'s committed value may ever be recorded: a text field that is neither a password nor a file select.
    static bool records(const FormField& field);

    // Records `value` committed into `field` -- only while `forms/autoComplete` is on, only where `records(field)`,
    // only a value with something in it. True when the list changed.
    static bool note(Settings& settings, const FormField& field, const QString& value);

    // What to offer for `prefix` typed into `field`: the recorded values it begins, newest first -- nothing while
    // `forms/autoComplete` is off, for a field that is never recorded, or for an empty prefix.
    static QStringList suggestions(const Settings& settings, const FormField& field, const QString& prefix);
    // Everything that may be offered for `field`, newest first, under the same rules -- what the editor's completer is
    // handed, which then matches by prefix as the person types.
    static QStringList offered(const Settings& settings, const FormField& field);

    // Empties it (the Forms page's button).
    static void clear(Settings& settings);

    // The pure halves, for the cases: `list` with `value` recorded, newest first and bounded; `list`'s matches.
    static QStringList recorded(QStringList list, const QString& value);
    static QStringList matching(const QStringList& list, const QString& prefix);
};

} // namespace rawpage::core

#endif // RAWPAGE_CORE_SETTINGS_AUTOCOMPLETEHISTORY_H
