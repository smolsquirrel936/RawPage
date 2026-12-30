// tst_formfield -- Stage 9 T3 (`Stage9-Forms-Plan.md` D9-2): `core/doc/FormField`, with no engine linked. The kind a
// field is from `/FT` and its flags, the identity a command names it by, and the value PDFium would state from what
// RawPage read -- the rule `FormModel::assess` holds the two readings to (guide A-11, A-12).

#include <catch2/catch_test_macros.hpp>

#include "core/doc/FormField.h"

using namespace rawpage::core;

namespace {

FieldWidget button(const QString& on, const QString& state)
{
    FieldWidget widget;
    widget.page = 0;
    widget.states = {on, QStringLiteral("Off")};
    widget.state = state;
    return widget;
}

} // namespace

TEST_CASE("a field kind is its FT and its button and choice flags", "[formfield][9]")
{
    CHECK(fieldTypeOf(QStringLiteral("Tx"), 0) == FieldType::Text);
    CHECK(fieldTypeOf(QStringLiteral("Tx"), FieldFlag::Password) == FieldType::Text);
    CHECK(fieldTypeOf(QStringLiteral("Sig"), 0) == FieldType::Signature);
    CHECK(fieldTypeOf(QStringLiteral("Ch"), FieldFlag::Combo) == FieldType::ComboBox);
    CHECK(fieldTypeOf(QStringLiteral("Ch"), 0) == FieldType::ListBox);
    CHECK(fieldTypeOf(QStringLiteral("Btn"), 0) == FieldType::CheckBox);
    CHECK(fieldTypeOf(QStringLiteral("Btn"), FieldFlag::Radio) == FieldType::RadioButton);
    CHECK(fieldTypeOf(QStringLiteral("Btn"), FieldFlag::Pushbutton) == FieldType::PushButton);
    // Both bits set: Pushbutton, as ISO 32000-1 Table 226 and PDFium read them.
    CHECK(fieldTypeOf(QStringLiteral("Btn"), FieldFlag::Pushbutton | FieldFlag::Radio) == FieldType::PushButton);
    CHECK(fieldTypeOf(QString(), 0) == FieldType::Unknown);
    CHECK(fieldTypeOf(QStringLiteral("Xx"), 0) == FieldType::Unknown);
    CHECK(QString(fieldTypeName(FieldType::RadioButton)) == QStringLiteral("radio"));
    CHECK(QString(fieldTypeName(FieldType::Unknown)) == QStringLiteral("unknown"));
}

TEST_CASE("a field identity round-trips through its text", "[formfield][9][9-A-14]")
{
    for (const FieldId& id : {FieldId::ofObject(12), FieldId::ofDirect(7, 2), FieldId::ofDirect(0, 0),
                              FieldId::ofDirect(23, std::vector<int>{74, 24}), FieldId::ofDirect(0, std::vector<int>(FieldId::kMaxPath, 3)),
                              FieldId::ofCreated(QStringLiteral("rawpage-field-1"))}) {
        INFO(id.toString().toStdString());
        CHECK(id.isValid());
        CHECK(FieldId::fromString(id.toString()) == id);
    }
    CHECK_FALSE(FieldId{}.isValid());
    CHECK_FALSE(FieldId::fromString(QStringLiteral("obj:0")));
    CHECK_FALSE(FieldId::fromString(QStringLiteral("direct:-1:2")));
    // A direct field's path (Stage 9 guide I-06): one step is the text it always was, and a deeper one tells apart what
    // the single index could not; an empty step, a negative one or a path past the walk's depth is not an identity.
    CHECK(FieldId::ofDirect(7, 2).toString() == QStringLiteral("direct:7:2"));
    CHECK(FieldId::fromString(QStringLiteral("direct:23:74.24")) == FieldId::ofDirect(23, std::vector<int>{74, 24}));
    CHECK(FieldId::ofDirect(23, std::vector<int>{74, 24}) != FieldId::ofDirect(23, 24));
    CHECK(FieldId::ofDirect(23, 24) < FieldId::ofDirect(23, std::vector<int>{74, 24}));
    for (const char* bad : {"direct:7:", "direct:7:2.", "direct:7:.2", "direct:7:2.-1", "direct:7:2:3"}) {
        INFO(bad);
        CHECK_FALSE(FieldId::fromString(QString::fromLatin1(bad)));
    }
    QStringList deep;
    for (std::size_t step = 0; step <= FieldId::kMaxPath; ++step) deep.append(QStringLiteral("0"));
    CHECK_FALSE(FieldId::fromString(QStringLiteral("direct:7:") + deep.join(QLatin1Char('.'))));
    CHECK_FALSE(FieldId::ofDirect(7, std::vector<int>{}).isValid());
    CHECK_FALSE(FieldId::ofDirect(7, std::vector<int>{1, -1}).isValid());
    CHECK_FALSE(FieldId::fromString(QStringLiteral("nm:")));
    CHECK_FALSE(FieldId::fromString(QStringLiteral("name")));
    CHECK(FieldId::ofObject(3) < FieldId::ofObject(4));
}

TEST_CASE("a check box compares its V with what its widgets show", "[formfield][9][9-A-12]")
{
    FormField box;
    box.type = FieldType::CheckBox;
    box.widgets = {button(QStringLiteral("Yes"), QStringLiteral("Yes"))};
    box.value = FieldValue{ValueForm::Name, {QStringLiteral("Yes")}};
    CHECK(box.comparableValue() == QStringLiteral("Yes"));
    box.value = FieldValue{};
    CHECK(box.comparableValue() == QStringLiteral("Off"));   // absent is off
    box.value = FieldValue{ValueForm::Name, {QStringLiteral("Off")}};
    CHECK(box.comparableValue() == QStringLiteral("Off"));
    // NOT the widgets': the comparison holds /V to what the engine reads from /AS, so it must come from /V.
    box.value = FieldValue{ValueForm::Name, {QStringLiteral("Yes")}};
    box.widgets.front().state = QStringLiteral("Off");
    CHECK(box.comparableValue() == QStringLiteral("Yes"));
    // A widget with no appearance names no on state: nothing to compare.
    box.widgets.front().states.clear();
    CHECK_FALSE(box.comparableValue().has_value());
}

TEST_CASE("a radio group with Opt compares the export value of the widget V names", "[formfield][9][9-A-12]")
{
    FormField radio;
    radio.type = FieldType::RadioButton;
    radio.widgets = {button(QStringLiteral("0"), QStringLiteral("Off")), button(QStringLiteral("1"), QStringLiteral("1"))};
    radio.options = {FieldOption{QStringLiteral("north"), QStringLiteral("north")},
                     FieldOption{QStringLiteral("south"), QStringLiteral("south")}};
    radio.value = FieldValue{ValueForm::Name, {QStringLiteral("1")}};
    CHECK(radio.comparableValue() == QStringLiteral("south"));
    radio.options.clear();
    CHECK(radio.comparableValue() == QStringLiteral("1"));
}

TEST_CASE("text choice and signature values compare as the engine states them", "[formfield][9]")
{
    FormField text;
    text.type = FieldType::Text;
    CHECK(text.comparableValue() == QString());
    text.defaultValue = FieldValue{ValueForm::Text, {QStringLiteral("default")}};
    CHECK(text.comparableValue() == QString());   // a text field's /DV is not its value
    text.value = FieldValue{ValueForm::Text, {QStringLiteral("typed")}};
    CHECK(text.comparableValue() == QStringLiteral("typed"));

    FormField list;
    list.type = FieldType::ListBox;
    list.defaultValue = FieldValue{ValueForm::Text, {QStringLiteral("apple")}};
    CHECK(list.comparableValue() == QStringLiteral("apple"));   // a choice falls back to /DV
    list.value = FieldValue{ValueForm::List, {QStringLiteral("render"), QStringLiteral("cache")}};
    CHECK(list.comparableValue() == QStringLiteral("render"));   // an array's first

    FormField signature;
    signature.type = FieldType::Signature;
    signature.value = FieldValue{ValueForm::Other, {}};
    CHECK(signature.comparableValue() == QString());
}

TEST_CASE("a password value is never searchable", "[formfield][9][9-A-15]")
{
    FormField field;
    field.type = FieldType::Text;
    field.value = FieldValue{ValueForm::Text, {QStringLiteral("hunter2")}};
    CHECK(field.searchableValue() == QStringLiteral("hunter2"));
    field.flags = FieldFlag::Password;
    CHECK(field.searchableValue().isEmpty());
    FormField list;
    list.type = FieldType::ListBox;
    list.value = FieldValue{ValueForm::List, {QStringLiteral("render"), QStringLiteral("cache")}};
    CHECK(list.searchableValue() == QStringLiteral("render\ncache"));
}
