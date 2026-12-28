// tst_formentry -- Stage 9 T6, guide case A-43's core half and the values a person's input becomes
// (`Stage9-Forms-Testing-Guide.md` §5.6): `core/settings/AutoCompleteHistory` (D9-11) and `core/doc/FormField`'s
// `typedValue`, `toggledValue` and `chosenValue` -- what `ui/viewer/FormOverlay` hands `SetFieldValuesCommand`.
//
// A-43: off by default and nothing recorded; on, committed text values offered by prefix, newest first, never a
// password's or a file-select's; at most 500; Clear empties it -- and the list survives a real INI through our own codecs
// (convention 4). WHAT IT DOES NOT COVER (convention 19): the completer the editor shows and the Forms page's button,
// which are `tst_formoverlay`'s.

#include <catch2/catch_test_macros.hpp>

#include "core/doc/FormField.h"
#include "core/settings/AutoCompleteHistory.h"
#include "core/settings/Settings.h"

#include <QDir>
#include <QString>
#include <QStringList>
#include <QTemporaryDir>

#include <string>

using namespace rawpage;
using core::AutoCompleteHistory;

namespace {

std::string text(const QStringList& list)
{
    return list.join(QStringLiteral(" | ")).toStdString();
}

core::FormField textField(std::uint32_t flags = 0)
{
    core::FormField field;
    field.id = core::FieldId::ofObject(5);
    field.name = QStringLiteral("name");
    field.type = core::FieldType::Text;
    field.flags = flags;
    return field;
}

} // namespace

TEST_CASE("auto-complete is off by default and records nothing", "[formentry][9][9-A-43]")
{
    QTemporaryDir dir;
    REQUIRE(dir.isValid());
    core::Settings settings(QDir(dir.path()).filePath(QStringLiteral("settings.ini")));
    CHECK_FALSE(settings.get(core::keys::forms::autoComplete));
    CHECK_FALSE(AutoCompleteHistory::note(settings, textField(), QStringLiteral("Ada Lovelace")));
    CHECK(settings.get(core::keys::forms::autoCompleteHistory).isEmpty());
    CHECK(AutoCompleteHistory::offered(settings, textField()).isEmpty());
    // THE CONTROL: on, the same note is recorded -- so the off case could have failed.
    settings.set(core::keys::forms::autoComplete, true);
    CHECK(AutoCompleteHistory::note(settings, textField(), QStringLiteral("Ada Lovelace")));
    CHECK(text(settings.get(core::keys::forms::autoCompleteHistory)) == "Ada Lovelace");
}

TEST_CASE("auto-complete offers committed values by prefix, newest first, and never a password's", "[formentry][9][9-A-43]")
{
    QTemporaryDir dir;
    REQUIRE(dir.isValid());
    const QString ini = QDir(dir.path()).filePath(QStringLiteral("settings.ini"));
    {
        core::Settings settings(ini);
        settings.set(core::keys::forms::autoComplete, true);
        for (const char* value : {"Alpha Street", "Beta Road", "alpine way", "Alpha Street", "   "})
            (void)AutoCompleteHistory::note(settings, textField(), QString::fromLatin1(value));
        // Deduplicated, newest first; a blank value not recorded.
        CHECK(text(settings.get(core::keys::forms::autoCompleteHistory)) == "Alpha Street | alpine way | Beta Road");
        // By prefix, case ignored, never the prefix itself.
        CHECK(text(AutoCompleteHistory::suggestions(settings, textField(), QStringLiteral("al"))) == "Alpha Street | alpine way");
        CHECK(AutoCompleteHistory::suggestions(settings, textField(), QStringLiteral("Beta Road")).isEmpty());
        // A PASSWORD AND A FILE SELECT ARE NEVER RECORDED, nor offered anything (S1 if a password is, the guide says).
        const core::FormField password = textField(core::FieldFlag::Password);
        const core::FormField file = textField(core::FieldFlag::FileSelect);
        CHECK_FALSE(AutoCompleteHistory::records(password));
        CHECK_FALSE(AutoCompleteHistory::records(file));
        CHECK_FALSE(AutoCompleteHistory::note(settings, password, QStringLiteral("hunter2")));
        CHECK_FALSE(AutoCompleteHistory::note(settings, file, QStringLiteral("C:/secret.txt")));
        CHECK_FALSE(settings.get(core::keys::forms::autoCompleteHistory).contains(QStringLiteral("hunter2")));
        CHECK(AutoCompleteHistory::offered(settings, password).isEmpty());
        CHECK(AutoCompleteHistory::suggestions(settings, password, QStringLiteral("Al")).isEmpty());
        // Nor a combo box's: auto-complete is for what is TYPED into a text field.
        core::FormField combo = textField();
        combo.type = core::FieldType::ComboBox;
        CHECK_FALSE(AutoCompleteHistory::records(combo));
        REQUIRE(settings.sync());
    }
    // THROUGH A REAL INI (convention 4): the list read back as written, order kept.
    core::Settings again(ini);
    CHECK(text(again.get(core::keys::forms::autoCompleteHistory)) == "Alpha Street | alpine way | Beta Road");
    // Turned off, nothing is offered -- though what was recorded stays until it is cleared.
    again.set(core::keys::forms::autoComplete, false);
    CHECK(AutoCompleteHistory::offered(again, textField()).isEmpty());
    CHECK_FALSE(again.get(core::keys::forms::autoCompleteHistory).isEmpty());
    AutoCompleteHistory::clear(again);
    CHECK(again.get(core::keys::forms::autoCompleteHistory).isEmpty());
}

TEST_CASE("auto-complete keeps at most 500 entries, dropping the oldest", "[formentry][9][9-A-43]")
{
    QStringList list;
    for (int i = 0; i < 600; ++i) list = AutoCompleteHistory::recorded(list, QStringLiteral("value %1").arg(i));
    REQUIRE(list.size() == AutoCompleteHistory::kCapacity);
    CHECK(AutoCompleteHistory::kCapacity == 500);
    CHECK(list.front() == QStringLiteral("value 599"));
    CHECK(list.back() == QStringLiteral("value 100"));
    // A value recorded again moves to the front and is not counted twice.
    list = AutoCompleteHistory::recorded(list, QStringLiteral("value 300"));
    CHECK(list.size() == 500);
    CHECK(list.front() == QStringLiteral("value 300"));
    CHECK(list.count(QStringLiteral("value 300")) == 1);
}

TEST_CASE("what a person's input becomes: text, a toggle, a choice", "[formentry][9][9-A-46]")
{
    // TEXT: as typed; a combo box's shown text becomes its option's export value, and a text not among them stays.
    core::FormField combo = textField();
    combo.type = core::FieldType::ComboBox;
    combo.options = {core::FieldOption{QStringLiteral("NL"), QStringLiteral("Netherlands")},
                     core::FieldOption{QStringLiteral("TW"), QStringLiteral("Taiwan")}};
    CHECK(core::typedValue(textField(), QStringLiteral("x")) == core::FieldValue{core::ValueForm::Text, {QStringLiteral("x")}});
    CHECK(core::typedValue(combo, QStringLiteral("Taiwan")) == core::FieldValue{core::ValueForm::Text, {QStringLiteral("TW")}});
    CHECK(core::typedValue(combo, QStringLiteral("Elsewhere")) == core::FieldValue{core::ValueForm::Text, {QStringLiteral("Elsewhere")}});

    // A CHECK BOX: off to its on state, on to Off.
    core::FormField check;
    check.type = core::FieldType::CheckBox;
    core::FieldWidget box;
    box.states = {QStringLiteral("Yes"), QStringLiteral("Off")};
    check.widgets = {box};
    check.value = core::FieldValue{core::ValueForm::Name, {QStringLiteral("Off")}};
    CHECK(core::toggledValue(check, 0) == core::FieldValue{core::ValueForm::Name, {QStringLiteral("Yes")}});
    check.value = core::FieldValue{core::ValueForm::Name, {QStringLiteral("Yes")}};
    CHECK(core::toggledValue(check, 0) == core::FieldValue{core::ValueForm::Name, {QStringLiteral("Off")}});

    // A RADIO GROUP: a press on another button chooses it; on the chosen one with NoToggleToOff it stays on.
    core::FormField radio;
    radio.type = core::FieldType::RadioButton;
    core::FieldWidget a, b;
    a.states = {QStringLiteral("a"), QStringLiteral("Off")};
    b.states = {QStringLiteral("b"), QStringLiteral("Off")};
    radio.widgets = {a, b};
    radio.flags = core::FieldFlag::NoToggleToOff;
    radio.value = core::FieldValue{core::ValueForm::Name, {QStringLiteral("a")}};
    CHECK(core::toggledValue(radio, 1) == core::FieldValue{core::ValueForm::Name, {QStringLiteral("b")}});
    CHECK(core::toggledValue(radio, 0) == core::FieldValue{core::ValueForm::Name, {QStringLiteral("a")}});
    radio.flags = 0;
    CHECK(core::toggledValue(radio, 0) == core::FieldValue{core::ValueForm::Name, {QStringLiteral("Off")}});

    // A LIST BOX: the chosen options' export values, in option order and each once -- one a text, more a list.
    core::FormField list = combo;
    list.type = core::FieldType::ListBox;
    CHECK(core::chosenValue(list, {1}) == core::FieldValue{core::ValueForm::Text, {QStringLiteral("TW")}});
    CHECK(core::chosenValue(list, {1, 0, 1}) == core::FieldValue{core::ValueForm::List, {QStringLiteral("NL"), QStringLiteral("TW")}});
}
