// tests/unit/tst_formactions.cpp -- what a form's action IS and DOES, with no display. Stage 9 T9 (`Stage9-Forms-Plan.md`
// D9-4, D9-20, D9-21; guide A-63's reader and planner halves, A-66's command, A-67, A-68).
//
//   * READ: every button of `forms/actions.pdf` reads as its label says -- its kind, what it targets, the fields it names,
//     its flags, a chain in the order it runs -- and the `triggers` field's six triggers (`pdf/ops/FormReader`).
//   * DECIDED (`core/forms/FormActions`): the kind of each; a reset of all, of the two it names, of all but them; a hide;
//     the Named table; a submit's format, its data and the required fields that stop it.
//   * WRITTEN: a submit's data as FDF `/Fields` and XFDF `<fields>`, nested by name part (D9-21); what a script or a Hide
//     sets of a field -- D9-4's properties -- written into `/F`, `/Ff`, `/MaxLen` and `/MK`, put back by an undo before a
//     save (nothing to write) and after one; *Clear the form on open* as a ResetForm `/OpenAction` keeping what it held
//     after it (A-67); and every action and script kept byte for byte through unrelated edits and a save (A-68).
//
// WHAT IT DOES NOT COVER (convention 19): a click on the page, the order steps run in and what the shell does with each
// -- `tests/composition/tst_formactionsproduct` (A-63 … A-65 in the product); pypdf's reading of the open action, by hand
// over the file `RAWPAGE_FORM_WRITE_DUMP` names (the guide's §5.9 records the run).

#include <catch2/catch_test_macros.hpp>

#include "SaveSession.h"
#include "core/cmd/commands/FormCommands.h"
#include "core/cmd/commands/PageCommands.h"
#include "core/doc/Fdf.h"
#include "core/doc/FormModel.h"
#include "core/doc/XfdfCodec.h"
#include "core/forms/FormActions.h"
#include "pdf/cos/IncrementalWriter.h"
#include "pdf/cos/XrefRepair.h"
#include "pdf/ops/FdfCodec.h"
#include "pdf/ops/FormReader.h"
#include "pdf/ops/MutationSinkImpl.h"
#include "pdf/ops/RevisionWriter.h"

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include <algorithm>
#include <map>
#include <set>
#include <string>

using namespace rawpage;
using core::FieldValue;
using core::FieldValueChange;
using core::ValueForm;
using core::forms::ActionKind;

namespace {

template <typename T>
std::string keyOf(const core::Result<T>& result)
{
    return result ? std::string("ok") : QString(result.error().messageKey).toStdString();
}

QByteArray corpusBytes(const QString& relative)
{
    QFile file(QStringLiteral(RAWPAGE_CORPUS_DIR) + QLatin1Char('/') + relative);
    REQUIRE(file.open(QIODevice::ReadOnly));
    return file.readAll();
}

core::FormModel modelOf(const QString& file)
{
    const QByteArray bytes = corpusBytes(QStringLiteral("forms/") + file);
    auto sink = pdf::ops::MutationSinkImpl::open(std::string_view(bytes.constData(), static_cast<std::size_t>(bytes.size())));
    REQUIRE(sink);
    return core::FormModel::fromReading(pdf::ops::FormReader::read(sink.value()->table(), sink.value()->pages()));
}

const core::FormField& fieldIn(const core::FormModel& forms, const QString& name)
{
    const auto& fields = forms.fields();
    const auto found = std::find_if(fields.begin(), fields.end(), [&name](const core::FormField& f) { return f.name == name; });
    REQUIRE(found != fields.end());
    return *found;
}

const core::FieldAction& activation(const core::FormModel& forms, const QString& name)
{
    const core::FormField& field = fieldIn(forms, name);
    REQUIRE(field.widgets.size() == 1);
    const auto found = field.widgets[0].actions.find(QStringLiteral("A"));
    REQUIRE(found != field.widgets[0].actions.end());
    return found->second;
}

core::FormModel formAt(const QString& path)
{
    tests::CosBackend backend;
    auto handle = backend.open(path, nullptr);
    REQUIRE(handle);
    const core::FormModel* forms = backend.forms(handle.value());
    REQUIRE(forms != nullptr);
    REQUIRE(forms->status());
    return *forms;
}

pdf::cos::CosObject objectAt(const QString& path, long long number)
{
    const QByteArray bytes = tests::readAllBytes(path);
    auto opened = pdf::cos::openWithRepair(std::string_view(bytes.constData(), static_cast<std::size_t>(bytes.size())));
    REQUIRE(opened);
    auto fetched = opened.value().table.fetch(number);
    REQUIRE(fetched);
    return fetched.value().object;
}

pdf::cos::CosObject catalogAt(const QString& path)
{
    const QByteArray bytes = tests::readAllBytes(path);
    auto opened = pdf::cos::openWithRepair(std::string_view(bytes.constData(), static_cast<std::size_t>(bytes.size())));
    REQUIRE(opened);
    const pdf::cos::CosObject& root = opened.value().table.trailer().get("Root");
    REQUIRE(root.isReference());
    auto fetched = opened.value().table.fetch(root.reference().number);
    REQUIRE(fetched);
    return fetched.value().object;
}

QStringList namesOf(const core::FormModel& forms, const std::vector<FieldValueChange>& changes)
{
    QStringList out;
    for (const FieldValueChange& change : changes) {
        const std::optional<std::size_t> index = forms.find(change.id);
        REQUIRE(index);
        out << forms.fields()[*index].name;
    }
    out.sort();
    return out;
}

std::vector<long long> objectsASaveWrites(tests::SaveSession& session)
{
    auto composed = pdf::ops::RevisionWriter::compose(*session.sink(), false);
    REQUIRE(composed);
    return composed.value().objectsWritten;
}

void dumpTo(const QString& file, const QByteArray& bytes)
{
    const QString folder = qEnvironmentVariable("RAWPAGE_FORM_WRITE_DUMP");
    if (folder.isEmpty()) return;
    QDir().mkpath(folder);
    QFile out(folder + QLatin1Char('/') + file);
    REQUIRE(out.open(QIODevice::WriteOnly));
    out.write(bytes);
}

} // namespace

// ==========================================================================================
// A-63's reader half -- each action of actions.pdf as its label says
// ==========================================================================================

TEST_CASE("unit.formactions: every action of actions.pdf reads as its label says", "[forms][T9][A-63]")
{
    const core::FormModel forms = modelOf(QStringLiteral("actions.pdf"));
    const QJsonDocument label = QJsonDocument::fromJson(corpusBytes(QStringLiteral("labels/forms-actions.json")));
    REQUIRE(label.isObject());
    const QJsonArray buttons = label.object().value(QStringLiteral("buttons")).toArray();
    REQUIRE(buttons.size() == 20);
    for (const QJsonValue& entry : buttons) {
        const QString name = entry.toObject().value(QStringLiteral("field")).toString();
        INFO(name.toStdString());
        CHECK(activation(forms, name).type == entry.toObject().value(QStringLiteral("action")).toString());
    }

    const core::FieldAction go = activation(forms, QStringLiteral("goto"));
    CHECK(go.target.kind == core::OutlineAction::Kind::GoTo);
    CHECK(go.target.destination.pageIndex == 1);
    CHECK(activation(forms, QStringLiteral("uri-https")).target.uri == QStringLiteral("https://example.com/form"));
    CHECK(activation(forms, QStringLiteral("uri-file")).target.uri == QStringLiteral("file:///C:/Windows/win.ini"));
    CHECK(activation(forms, QStringLiteral("reset-all")).fields.isEmpty());
    const core::FieldAction named = activation(forms, QStringLiteral("reset-named"));
    CHECK(named.fields == QStringList{QStringLiteral("name"), QStringLiteral("email")});
    CHECK(named.flags == 0);
    const core::FieldAction hide = activation(forms, QStringLiteral("hide"));
    CHECK(hide.fields == QStringList{QStringLiteral("email")});
    CHECK(hide.target.hide);
    for (const auto& [button, flags] : std::map<QString, int>{{QStringLiteral("submit-fdf"), 0}, {QStringLiteral("submit-xfdf"), 32},
                                                              {QStringLiteral("submit-html"), 4}, {QStringLiteral("submit-pdf"), 256}}) {
        INFO(button.toStdString());
        CHECK(activation(forms, button).flags == flags);
        CHECK(activation(forms, button).target.uri == QStringLiteral("https://example.com/submit"));
    }
    CHECK(activation(forms, QStringLiteral("named-next")).target.name == QStringLiteral("NextPage"));
    CHECK(activation(forms, QStringLiteral("named-unmapped")).target.name == QStringLiteral("AcroSendMail:SendMail"));

    // THE CHAIN, in the order it runs: the action, then its /Next's two.
    const core::FieldAction chain = activation(forms, QStringLiteral("chain"));
    CHECK(chain.chained == 2);
    REQUIRE(chain.next.size() == 2);
    CHECK(chain.script.contains(QStringLiteral("first")));
    CHECK(chain.next[0].script.contains(QStringLiteral("second")));
    CHECK(chain.next[1].script.contains(QStringLiteral("third")));
    CHECK(core::forms::stepsOf(chain).size() == 3);

    // THE SIX TRIGGERS, on the widget.
    const core::FormField triggers = fieldIn(forms, QStringLiteral("triggers"));
    REQUIRE(triggers.widgets.size() == 1);
    for (const char* trigger : {"E", "X", "D", "U", "Fo", "Bl"}) {
        INFO(trigger);
        const auto found = triggers.widgets[0].actions.find(QLatin1String(trigger));
        REQUIRE(found != triggers.widgets[0].actions.end());
        CHECK(found->second.type == QStringLiteral("JavaScript"));
    }
    CHECK_FALSE(forms.openAction().has_value());
    CHECK_FALSE(forms.clearsOnOpen());
}

// ==========================================================================================
// A-63's planner half, A-66's plan
// ==========================================================================================

TEST_CASE("unit.formactions: each kind is decided as D9-20 says", "[forms][T9][A-63][A-66]")
{
    core::FormModel forms = modelOf(QStringLiteral("actions.pdf"));
    const std::map<QString, ActionKind> kinds{
        {QStringLiteral("goto"), ActionKind::Follow},        {QStringLiteral("uri-https"), ActionKind::Follow},
        {QStringLiteral("javascript"), ActionKind::Script},  {QStringLiteral("reset-all"), ActionKind::Reset},
        {QStringLiteral("hide"), ActionKind::Hide},          {QStringLiteral("submit-fdf"), ActionKind::Submit},
        {QStringLiteral("named-next"), ActionKind::Named},   {QStringLiteral("import"), ActionKind::Reported},
        {QStringLiteral("launch"), ActionKind::Reported},    {QStringLiteral("sound"), ActionKind::Reported},
        {QStringLiteral("movie"), ActionKind::Reported},     {QStringLiteral("rendition"), ActionKind::Reported},
    };
    for (const auto& [button, kind] : kinds) {
        INFO(button.toStdString());
        CHECK(core::forms::kindOf(activation(forms, button)) == kind);
    }

    SECTION("a reset of every field, of the two named, of all but them")
    {
        // Every field that holds something other than its default: name and email ("Ada", "ada@…", defaults "").
        const core::forms::ResetPlan all = core::forms::resetChanges(forms, {}, false);
        CHECK(namesOf(forms, all.changes) == QStringList{QStringLiteral("email"), QStringLiteral("name")});
        CHECK(all.unfit.empty());
        for (const FieldValueChange& change : all.changes) CHECK(change.value == FieldValue{ValueForm::Text, {QString()}});
        const core::forms::ResetPlan two = core::forms::resetChanges(forms, {QStringLiteral("name")}, false);
        CHECK(namesOf(forms, two.changes) == QStringList{QStringLiteral("name")});
        const core::forms::ResetPlan butName = core::forms::resetChanges(forms, {QStringLiteral("name")}, true);
        CHECK(namesOf(forms, butName.changes) == QStringList{QStringLiteral("email")});
        // A field holding its default is no change; a push button is never reset.
        forms.mutableField(fieldIn(forms, QStringLiteral("name")).id)->value = FieldValue{ValueForm::Text, {QString()}};
        CHECK(namesOf(forms, core::forms::resetChanges(forms, {}, false).changes) == QStringList{QStringLiteral("email")});
        CHECK(core::forms::resetChanges(forms, {QStringLiteral("goto")}, false).changes.empty());
    }
    SECTION("a hide, and a show of what is shown already")
    {
        const std::vector<FieldValueChange> hidden = core::forms::hideChanges(forms, {QStringLiteral("email")}, true);
        REQUIRE(hidden.size() == 1);
        CHECK_FALSE(hidden[0].value.has_value());
        CHECK(hidden[0].properties.visibility == 1);
        CHECK(core::forms::hideChanges(forms, {QStringLiteral("email")}, false).empty());
    }
    SECTION("the Named table")
    {
        CHECK(core::forms::namedAction(QStringLiteral("NextPage")) == core::ActionId::NavNextPage);
        CHECK(core::forms::namedAction(QStringLiteral("PrevPage")) == core::ActionId::NavPrevPage);
        CHECK(core::forms::namedAction(QStringLiteral("FirstPage")) == core::ActionId::NavFirstPage);
        CHECK(core::forms::namedAction(QStringLiteral("LastPage")) == core::ActionId::NavLastPage);
        CHECK(core::forms::namedAction(QStringLiteral("Print")) == core::ActionId::FilePrint);
        CHECK(core::forms::namedAction(QStringLiteral("Find")) == core::ActionId::FindFind);
        CHECK_FALSE(core::forms::namedAction(QStringLiteral("AcroSendMail:SendMail")));
        CHECK_FALSE(core::forms::namedAction(QStringLiteral("nextpage")));   // matched exactly
        CHECK_FALSE(core::forms::namedAction(QStringLiteral("Quit")));
    }
    SECTION("a submit's format, its data, and the required field that stops it")
    {
        using Format = core::forms::SubmitPlan::Format;
        CHECK(core::forms::submitPlan(forms, activation(forms, QStringLiteral("submit-fdf"))).format == Format::Fdf);
        CHECK(core::forms::submitPlan(forms, activation(forms, QStringLiteral("submit-xfdf"))).format == Format::Xfdf);
        CHECK(core::forms::submitPlan(forms, activation(forms, QStringLiteral("submit-html"))).format == Format::Html);
        CHECK(core::forms::submitPlan(forms, activation(forms, QStringLiteral("submit-pdf"))).format == Format::Pdf);
        const core::forms::SubmitPlan plan = core::forms::submitPlan(forms, activation(forms, QStringLiteral("submit-fdf")));
        CHECK(plan.missing.empty());
        CHECK(plan.url == QStringLiteral("https://example.com/submit"));
        QStringList sent;
        for (const core::Fdf::Field& field : plan.data.fields) sent << field.name;
        sent.sort();
        // No push button; `log` and `triggers` hold nothing, and IncludeNoValueFields is off.
        CHECK(sent == QStringList{QStringLiteral("email"), QStringLiteral("name")});
        core::FieldAction withEmpty = activation(forms, QStringLiteral("submit-fdf"));
        withEmpty.flags |= core::forms::kSubmitIncludeNoValueFields;
        CHECK(core::forms::submitPlan(forms, withEmpty).data.fields.size() == 4);
        // Required and empty: the submit stops there.
        core::FormField* name = forms.mutableField(fieldIn(forms, QStringLiteral("name")).id);
        name->flags |= core::FieldFlag::Required;
        name->value = FieldValue{ValueForm::Text, {QString()}};
        const core::forms::SubmitPlan stopped = core::forms::submitPlan(forms, activation(forms, QStringLiteral("submit-fdf")));
        REQUIRE(stopped.missing.size() == 1);
        CHECK(forms.fields()[stopped.missing[0]].name == QStringLiteral("name"));
    }
}

// ==========================================================================================
// D9-21 -- a form's data written as FDF and XFDF
// ==========================================================================================

TEST_CASE("unit.formactions: a form's data is written as FDF /Fields and XFDF <fields>, nested by name part", "[forms][T9][A-63]")
{
    core::Fdf data;
    data.file = QStringLiteral("form.pdf");
    data.fields = {{QStringLiteral("person.name"), FieldValue{ValueForm::Text, {QStringLiteral("Ada & <Grace> \u4e2d")}}},
                   {QStringLiteral("person.agree"), FieldValue{ValueForm::Name, {QStringLiteral("Yes")}}},
                   {QStringLiteral("fruits"), FieldValue{ValueForm::List, {QStringLiteral("apple"), QStringLiteral("pear")}}},
                   {QStringLiteral("blank"), FieldValue{}}};

    const std::string fdf = pdf::ops::FdfCodec::write(data);
    CHECK(fdf.find("/Annots") == std::string::npos);
    auto opened = pdf::cos::openWithRepair(std::string_view(fdf));
    REQUIRE(opened);
    auto catalog = opened.value().table.fetch(1);
    REQUIRE(catalog);
    const pdf::cos::CosObject& fields = catalog.value().object.get("FDF").get("Fields");
    REQUIRE(fields.isArray());
    REQUIRE(fields.items().size() == 3);   // person, fruits, blank
    const pdf::cos::CosObject& person = fields.items()[0];
    CHECK(person.get("T").text() == "person");
    REQUIRE(person.get("Kids").items().size() == 2);
    CHECK(person.get("Kids").items()[0].get("T").text() == "name");
    CHECK(person.get("Kids").items()[1].get("V").isName());
    CHECK(person.get("Kids").items()[1].get("V").text() == "Yes");
    CHECK(fields.items()[1].get("V").items().size() == 2);
    CHECK_FALSE(fields.items()[2].has("V"));   // no value: no /V

    const QString xfdf = QString::fromUtf8(core::XfdfCodec::write(data));
    CHECK_FALSE(xfdf.contains(QStringLiteral("<annots>")));
    CHECK(xfdf.contains(QStringLiteral("<fields>\n<field name=\"person\">\n<field name=\"name\">\n<value>Ada &amp; &lt;Grace&gt; \u4e2d</value>")));
    CHECK(xfdf.contains(QStringLiteral("<field name=\"fruits\">\n<value>apple</value>\n<value>pear</value>\n</field>")));
    CHECK(xfdf.contains(QStringLiteral("<field name=\"blank\">\n</field>")));

    // Comments alone still write <annots> and /Annots, as before T9.
    core::Fdf comments;
    CHECK(QString::fromUtf8(core::XfdfCodec::write(comments)).contains(QStringLiteral("<annots>")));
    CHECK(pdf::ops::FdfCodec::write(comments).find("/Annots") != std::string::npos);
}

// ==========================================================================================
// D9-4 -- a field's properties: read from a script, applied, carried, written and put back
// ==========================================================================================

TEST_CASE("unit.formactions: a script's properties are read, applied as PDFium sets them, and carried", "[forms][T9][D9-4]")
{
    const std::optional<core::FieldProperties> read = core::FieldProperties::fromScript({
        {QStringLiteral("display"), QStringLiteral("1")},   {QStringLiteral("readonly"), QStringLiteral("true")},
        {QStringLiteral("required"), QStringLiteral("false")}, {QStringLiteral("charLimit"), QStringLiteral("8")},
        {QStringLiteral("textSize"), QStringLiteral("10.5")},  {QStringLiteral("textColor"), QStringLiteral("RGB 1 0 0")},
        {QStringLiteral("fillColor"), QStringLiteral("T")},    {QStringLiteral("strokeColor"), QStringLiteral("G 0.25")},
        {QStringLiteral("items"), QStringLiteral("[[\"a\",\"Alpha\"],[\"b\",\"b\"]]")},
    });
    REQUIRE(read);
    CHECK(read->visibility == 1);
    CHECK(read->readOnly == true);
    CHECK(read->required == false);
    CHECK(read->charLimit == 8);
    CHECK(read->textSize == 10.5);
    CHECK(read->textColour == QStringLiteral("RGB 1 0 0"));
    REQUIRE(read->items);
    CHECK(read->items->size() == 2);
    CHECK(read->changesAppearance());
    // What it cannot read is left out; nothing left is none.
    CHECK_FALSE(core::FieldProperties::fromScript({{QStringLiteral("display"), QStringLiteral("7")},
                                                   {QStringLiteral("textColor"), QStringLiteral("RGB 1 0")},
                                                   {QStringLiteral("readonly"), QStringLiteral("maybe")}}));
    CHECK(core::colourComponents(QStringLiteral("T")) == std::vector<double>{});
    CHECK(core::colourComponents(QStringLiteral("CMYK 0 2 0 0")) == std::vector<double>{0.0, 1.0, 0.0, 0.0});   // clamped
    CHECK_FALSE(core::colourComponents(QStringLiteral("HSV 1 1 1")));

    // `display` onto `/F` as PDFium's CJS_Field::SetDisplay writes it: Invisible cleared; Hidden; Print; NoView.
    core::FormField field;
    field.type = core::FieldType::Text;
    field.da = QStringLiteral("/Helv 0 Tf 0 g");
    core::FieldWidget widget;
    widget.annotationFlags = 1u | 4u | 64u;   // Invisible, Print, ReadOnly -- the last not display's
    field.widgets = {widget};
    const auto flagsFor = [&field](int visibility) {
        core::FieldProperties p;
        p.visibility = visibility;
        return core::withProperties(field, p).widgets[0].annotationFlags;
    };
    CHECK(flagsFor(0) == (4u | 64u));
    CHECK(flagsFor(1) == (2u | 4u | 64u));
    CHECK(flagsFor(2) == 64u);
    CHECK(flagsFor(3) == (32u | 4u | 64u));
    core::FieldProperties look;
    look.textSize = 9;
    look.textColour = QStringLiteral("RGB 0 0 1");
    look.fillColour = QStringLiteral("G 0.5");
    look.charLimit = 0;
    const core::FormField drawn = core::withProperties(field, look);
    CHECK(drawn.da == QStringLiteral("/Helv 9 Tf 0 0 1 rg"));
    CHECK(drawn.widgets[0].look.background == std::vector<double>{0.5});
    CHECK_FALSE(drawn.maxLen.has_value());
}

TEST_CASE("unit.formactions: properties are written, put back before a save and after one", "[forms][T9][D9-4][revert:SetFieldValuesCommand]")
{
    auto session = tests::openCopy("forms/actions.pdf");
    REQUIRE(session);
    session->coordinator->setClock(tests::undatedSaveClock);
    const core::Document& document = session->journal->document();
    const QByteArray hash = document.modelHash();
    const core::FormField email = fieldIn(document.forms(), QStringLiteral("email"));
    const core::FormField name = fieldIn(document.forms(), QStringLiteral("name"));
    const pdf::cos::CosObject originalEmail = objectAt(session->path, email.id.object);

    FieldValueChange hide;
    hide.id = email.id;
    hide.properties.visibility = 1;
    hide.properties.fillColour = QStringLiteral("RGB 1 1 0");
    hide.properties.charLimit = 40;
    FieldValueChange lock;
    lock.id = name.id;
    lock.properties.readOnly = true;
    REQUIRE(keyOf(session->journal->run(std::make_unique<core::SetFieldValuesCommand>(std::vector<FieldValueChange>{hide, lock}))) == "ok");
    CHECK(fieldIn(document.forms(), QStringLiteral("email")).value.first() == QStringLiteral("ada@example.com"));   // the value kept
    CHECK(fieldIn(document.forms(), QStringLiteral("email")).display.has_value());   // a colour: RawPage draws it from now on
    CHECK_FALSE(fieldIn(document.forms(), QStringLiteral("name")).display.has_value());   // a flag: the file's own kept

    // Undone before a save: nothing to write.
    REQUIRE(session->journal->undo());
    CHECK(document.modelHash() == hash);
    {
        auto delta = session->sink()->delta();
        REQUIRE(delta);
        CHECK(delta.value().isEmpty());
    }
    REQUIRE(session->journal->redo());
    REQUIRE(keyOf(session->coordinator->save(*session->journal, session->path)) == "ok");
    const core::FormModel saved = formAt(session->path);
    const core::FormField savedEmail = fieldIn(saved, QStringLiteral("email"));
    CHECK((savedEmail.widgets[0].annotationFlags & 2u) != 0);   // Hidden
    CHECK(savedEmail.widgets[0].look.background == std::vector<double>{1.0, 1.0, 0.0});
    CHECK(savedEmail.maxLen == 40);
    CHECK(savedEmail.value.first() == QStringLiteral("ada@example.com"));
    CHECK(fieldIn(saved, QStringLiteral("name")).isReadOnly());

    // Undone after the save: each key back as the file had it.
    REQUIRE(session->journal->undo());
    REQUIRE(keyOf(session->coordinator->save(*session->journal, session->path)) == "ok");
    const core::FormModel back = formAt(session->path);
    CHECK((fieldIn(back, QStringLiteral("email")).widgets[0].annotationFlags & 2u) == 0);
    CHECK_FALSE(fieldIn(back, QStringLiteral("name")).isReadOnly());
    CHECK_FALSE(fieldIn(back, QStringLiteral("email")).maxLen.has_value());
    const pdf::cos::CosObject restored = objectAt(session->path, email.id.object);
    for (const char* key : {"F", "MK", "MaxLen", "Ff", "V", "AP"}) {
        INFO(key);
        const pdf::cos::CosObject* was = originalEmail.find(key);
        const pdf::cos::CosObject* now = restored.find(key);
        CHECK((was == nullptr) == (now == nullptr));
        if (was != nullptr && now != nullptr && std::string(key) != "F" && std::string(key) != "MK")
            CHECK(pdf::cos::serializeObject(*was) == pdf::cos::serializeObject(*now));
    }
}

// ==========================================================================================
// A-66 -- a reset is ONE command an undo takes back
// ==========================================================================================

TEST_CASE("unit.formactions: a reset of all, or of some, is one command an undo takes back", "[forms][T9][A-66]")
{
    auto session = tests::openCopy("forms/actions.pdf");
    REQUIRE(session);
    const core::Document& document = session->journal->document();
    const QByteArray hash = document.modelHash();
    const std::size_t position = session->journal->position();
    const core::forms::ResetPlan all = core::forms::resetChanges(document.forms(), {}, false);
    REQUIRE(all.changes.size() == 2);
    REQUIRE(keyOf(session->journal->run(std::make_unique<core::SetFieldValuesCommand>(all.changes))) == "ok");
    CHECK(session->journal->position() == position + 1);
    CHECK(fieldIn(document.forms(), QStringLiteral("name")).value.first().isEmpty());
    CHECK(fieldIn(document.forms(), QStringLiteral("email")).value.first().isEmpty());
    REQUIRE(session->journal->undo());
    CHECK(document.modelHash() == hash);
    const core::forms::ResetPlan some = core::forms::resetChanges(document.forms(), {QStringLiteral("email")}, false);
    REQUIRE(keyOf(session->journal->run(std::make_unique<core::SetFieldValuesCommand>(some.changes))) == "ok");
    CHECK(fieldIn(document.forms(), QStringLiteral("name")).value.first() == QStringLiteral("Ada"));
    CHECK(fieldIn(document.forms(), QStringLiteral("email")).value.first().isEmpty());
}

// ==========================================================================================
// A-67 -- clear the form when the document opens
// ==========================================================================================

TEST_CASE("unit.formactions: clearing on open writes a ResetForm open action, kept and taken away", "[forms][T9][A-67][revert:SetFormOpenActionCommand]")
{
    auto session = tests::openCopy("forms/actions.pdf");
    REQUIRE(session);
    session->coordinator->setClock(tests::undatedSaveClock);
    const core::Document& document = session->journal->document();
    const QByteArray hash = document.modelHash();
    REQUIRE_FALSE(catalogAt(session->path).has("OpenAction"));

    REQUIRE(keyOf(session->journal->run(std::make_unique<core::SetFormOpenActionCommand>(true))) == "ok");
    CHECK(document.forms().clearsOnOpen());
    CHECK(document.modelHash() != hash);
    // Asked again: refused, nothing changed.
    CHECK(keyOf(session->journal->run(std::make_unique<core::SetFormOpenActionCommand>(true))) == "error.form.openActionUnchanged");
    // Undone before a save: nothing to write.
    REQUIRE(session->journal->undo());
    CHECK(document.modelHash() == hash);
    {
        auto delta = session->sink()->delta();
        REQUIRE(delta);
        CHECK(delta.value().isEmpty());
    }
    REQUIRE(session->journal->redo());
    REQUIRE(keyOf(session->coordinator->save(*session->journal, session->path)) == "ok");
    dumpTo(QStringLiteral("clear-on-open.pdf"), tests::readAllBytes(session->path));
    const pdf::cos::CosObject open = catalogAt(session->path).get("OpenAction");
    REQUIRE(open.isDictionary());
    CHECK(open.get("S").text() == "ResetForm");
    CHECK_FALSE(open.has("Next"));   // it opened with nothing before
    CHECK(formAt(session->path).clearsOnOpen());

    // Off after the save: no open action, as the file began.
    REQUIRE(keyOf(session->journal->run(std::make_unique<core::SetFormOpenActionCommand>(false))) == "ok");
    REQUIRE(keyOf(session->coordinator->save(*session->journal, session->path)) == "ok");
    CHECK_FALSE(catalogAt(session->path).has("OpenAction"));
    CHECK_FALSE(formAt(session->path).clearsOnOpen());
}

TEST_CASE("unit.formactions: clearing on open keeps the script a form opened with, and runs it still", "[forms][T9][A-67]")
{
    // A form whose /OpenAction is JavaScript (D9-16) -- `export/dead-weight.pdf`'s, the corpus's one form opening with an
    // action: after the ResetForm, as its /Next, and still read as a document script.
    auto session = tests::openCopy("export/dead-weight.pdf");
    REQUIRE(session);
    session->coordinator->setClock(tests::undatedSaveClock);
    const pdf::cos::CosObject before = catalogAt(session->path);
    const pdf::cos::CosObject* opened = before.find("OpenAction");
    REQUIRE(opened != nullptr);
    REQUIRE(session->journal->document().forms().openAction().has_value());
    CHECK(session->journal->document().forms().openAction()->type == QStringLiteral("JavaScript"));
    const std::size_t scripts = session->journal->document().forms().documentScripts().size();
    REQUIRE(keyOf(session->journal->run(std::make_unique<core::SetFormOpenActionCommand>(true))) == "ok");
    REQUIRE(keyOf(session->coordinator->save(*session->journal, session->path)) == "ok");
    const pdf::cos::CosObject open = catalogAt(session->path).get("OpenAction");
    CHECK(open.get("S").text() == "ResetForm");
    REQUIRE(open.has("Next"));
    CHECK(pdf::cos::serializeObject(open.get("Next")) == pdf::cos::serializeObject(*opened));
    const core::FormModel cleared = formAt(session->path);
    CHECK(cleared.clearsOnOpen());
    CHECK(cleared.documentScripts().size() == scripts);
    REQUIRE(cleared.openAction()->next.size() == 1);
    CHECK(cleared.openAction()->next[0].type == QStringLiteral("JavaScript"));
    // Off: the open action it had, as it had it.
    REQUIRE(keyOf(session->journal->run(std::make_unique<core::SetFormOpenActionCommand>(false))) == "ok");
    REQUIRE(keyOf(session->coordinator->save(*session->journal, session->path)) == "ok");
    const pdf::cos::CosObject after = catalogAt(session->path);
    REQUIRE(after.has("OpenAction"));
    CHECK(pdf::cos::serializeObject(after.get("OpenAction")) == pdf::cos::serializeObject(*opened));
    CHECK_FALSE(formAt(session->path).clearsOnOpen());
}

TEST_CASE("unit.formactions: the open action's chain is taken apart in the order it runs", "[forms][T9][A-67]")
{
    core::FieldAction script;
    script.type = QStringLiteral("JavaScript");
    script.script = QStringLiteral("one");
    core::FieldAction two = script;
    two.script = QStringLiteral("two");
    script.next = {two};
    script.chained = 1;
    const core::FieldAction clearing = core::SetFormOpenActionCommand::clearingAction(script);
    CHECK(clearing.type == QStringLiteral("ResetForm"));
    REQUIRE(clearing.next.size() == 2);
    CHECK(clearing.next[0].script == QStringLiteral("one"));
    CHECK(clearing.next[1].script == QStringLiteral("two"));
    const std::optional<core::FieldAction> back = core::SetFormOpenActionCommand::withoutClearing(clearing);
    REQUIRE(back);
    CHECK(*back == script);
    CHECK_FALSE(core::SetFormOpenActionCommand::withoutClearing(core::SetFormOpenActionCommand::clearingAction(std::nullopt)));
}

// ==========================================================================================
// A-68 -- every action and script kept byte for byte through unrelated edits and a save (D9-3)
// ==========================================================================================

TEST_CASE("unit.formactions: every action and script survives unrelated edits and a save byte for byte", "[forms][T9][A-68]")
{
    auto session = tests::openCopy("forms/actions.pdf");
    REQUIRE(session);
    session->coordinator->setClock(tests::undatedSaveClock);
    const core::Document& document = session->journal->document();
    // Every field's and widget's /A and /AA as the fixture has them -- the triggers field's among them.
    std::map<long long, std::string> before;
    std::set<long long> objects;
    for (const core::FormField& field : document.forms().fields()) {
        objects.insert(field.id.object);
        for (const core::FieldWidget& widget : field.widgets) objects.insert(widget.object);
    }
    const auto actionsOf = [](const pdf::cos::CosObject& d) {
        std::string out;
        for (const char* key : {"A", "AA"})
            if (const pdf::cos::CosObject* value = d.find(key)) out += std::string(key) + "=" + pdf::cos::serializeObject(*value) + ";";
        return out;
    };
    for (const long long number : objects) before[number] = actionsOf(objectAt(session->path, number));

    // UNRELATED EDITS: the triggers field filled (its dictionary rewritten), email hidden, a page turned.
    const core::FormField triggers = fieldIn(document.forms(), QStringLiteral("triggers"));
    FieldValueChange typed;
    typed.id = triggers.id;
    typed.value = FieldValue{ValueForm::Text, {QStringLiteral("kept")}};
    FieldValueChange hidden;
    hidden.id = fieldIn(document.forms(), QStringLiteral("email")).id;
    hidden.properties.visibility = 1;
    REQUIRE(keyOf(session->journal->run(std::make_unique<core::SetFieldValuesCommand>(std::vector<FieldValueChange>{typed, hidden}))) == "ok");
    REQUIRE(keyOf(session->journal->run(std::make_unique<core::RotatePageCommand>(1, 90))) == "ok");
    const std::vector<long long> written = objectsASaveWrites(*session);
    CHECK(std::find(written.begin(), written.end(), triggers.id.object) != written.end());   // the edit was written
    REQUIRE(keyOf(session->coordinator->save(*session->journal, session->path)) == "ok");

    for (const long long number : objects) {
        INFO(number);
        CHECK(actionsOf(objectAt(session->path, number)) == before[number]);
    }
    // And the model reads every action back as it did.
    const core::FormModel saved = formAt(session->path);
    const core::FormModel fixture = modelOf(QStringLiteral("actions.pdf"));
    for (const core::FormField& field : fixture.fields()) {
        INFO(field.name.toStdString());
        const core::FormField& again = fieldIn(saved, field.name);
        CHECK(again.actions == field.actions);
        REQUIRE(again.widgets.size() == field.widgets.size());
        for (std::size_t w = 0; w < field.widgets.size(); ++w) CHECK(again.widgets[w].actions == field.widgets[w].actions);
    }
}
