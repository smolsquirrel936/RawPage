// tst_formreader -- Stage 9 T3, guide cases A-10, A-11, A-12's engine half, A-13's corpus half, A-14's read half and
// A-17 (`Stage9-Forms-Testing-Guide.md` §5.3): `pdf/ops/FormReader` through the SHIPPED backend, graded against the
// generator's labels (`corpus/labels/forms-*.json`) and held to agree with the engine widget by widget (D9-2).
//
//   * **A-10.** Every field of every `forms/` fixture and of `ordinary/forms-acroform.pdf` read back as its label says:
//     full name, type, flags, value, default, options, widgets (page, rectangle, object, state), actions by trigger,
//     `/CO` and `/Tabs`. THE ORACLE IS THE GENERATOR (rule 7): the labels are what `corpus/make-forms.py` wrote, never
//     what PDFium says. Its control removes one label entry and requires the comparison to name the field as INVENTED.
//   * **A-11.** Over every corpus file with a form the engine opens, the two readings agree -- 0 disagreements.
//   * **A-12.** A real file whose check box's `/V` and `/AS` disagree -- the engine reads the widget, RawPage `/V` -- opens
//     READ-ONLY for the form, saying why; its twin that agrees opens fillable. (The planted doubles are `tst_formmodel`'s.)
//   * **A-13.** `hierarchy.pdf`: names joined, inherited keys resolved and named, a field of two widgets on two pages one
//     field. (The loop, the depth and the 100,001 fields are `tst_formmodel`'s, over files built in the test.)
//   * **A-14.** A read field's identity is its object number, as the label records it, and a rename does not move it.
//     (A created field's `/NM` is Stage 9 T13's: nothing creates a field yet.)
//   * **A-17.** `encrypted/form-aes-128.pdf`: the engine reads its field, the model lists it, and it is not fillable --
//     refused by `error.edit.encrypted`.
//
// WHAT THIS DOES NOT COVER (convention 19): A-11 compares what both readers expose -- name, type, value, flags, widget
// count -- so two readings that agree there and differ in an action or a `/DA` pass it; A-10 is what holds those, for
// the labelled files only. A rename here goes through `FormModel::mutableField`, a back door until T14's command.

#include <catch2/catch_test_macros.hpp>

#include "core/backend.h"
#include "core/doc/FormModel.h"
#include "pdf/DocumentBackendImpl.h"
#include "tests/unit/TinyPdf.h"

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QString>
#include <QStringList>
#include <QTemporaryDir>

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <optional>
#include <set>
#include <string>
#include <vector>

using namespace rawpage;

namespace {

QString corpusFile(const QString& relative)
{
    return QStringLiteral(RAWPAGE_CORPUS_DIR "/") + relative;
}

QJsonObject label(const QString& relative)
{
    QFile file(corpusFile(relative));
    REQUIRE(file.open(QIODevice::ReadOnly));
    return QJsonDocument::fromJson(file.readAll()).object();
}

core::DocumentHandle openOrFail(pdf::DocumentBackendImpl& backend, const QString& path,
                                const core::PasswordCallback& password = nullptr)
{
    auto opened = backend.open(path, password);
    INFO(path.toStdString());
    REQUIRE(opened);
    return opened.value();
}

bool near(double a, double b) { return std::fabs(a - b) <= 1e-3; }

QString joined(const QStringList& list) { return QLatin1Char('[') + list.join(QStringLiteral(", ")) + QLatin1Char(']'); }

// A label's value against the model's: `null` is absent; a string is one item (an empty one is absent, which is how the
// generator writes an empty text field -- no /V); an array is a list.
bool sameValue(const QJsonValue& want, const core::FieldValue& got)
{
    if (want.isNull() || want.isUndefined()) return got.isAbsent() || got.form == core::ValueForm::Other;
    if (want.isString()) {
        if (want.toString().isEmpty()) return got.isAbsent() || got.items == QStringList{QString()};
        return got.items == QStringList{want.toString()};
    }
    if (want.isArray()) {
        QStringList items;
        for (const QJsonValue item : want.toArray()) items << item.toString();
        return got.form == core::ValueForm::List && got.items == items;
    }
    return false;
}

// One label field against the model's field of that name. Each problem is a sentence naming what differed.
void compareField(const QJsonObject& want, const core::FormField& got, QStringList& problems)
{
    const QString name = want.value(QStringLiteral("name")).toString();
    auto bad = [&](const QString& what, const QString& detail = QString()) {
        problems << QStringLiteral("%1: %2 %3").arg(name, what, detail);
    };
    if (QString(core::fieldTypeName(got.type)) != want.value(QStringLiteral("type")).toString()) bad(QStringLiteral("type"), core::fieldTypeName(got.type));
    if (got.ft != want.value(QStringLiteral("ft")).toString()) bad(QStringLiteral("ft"), got.ft);
    if (static_cast<double>(got.flags) != want.value(QStringLiteral("flags")).toDouble()) bad(QStringLiteral("flags"), QString::number(got.flags));
    if (!sameValue(want.value(QStringLiteral("value")), got.value)) bad(QStringLiteral("value"), joined(got.value.items));
    if (!sameValue(want.value(QStringLiteral("default")), got.defaultValue)) bad(QStringLiteral("default"), joined(got.defaultValue.items));
    if (want.value(QStringLiteral("object")).toInteger() != got.id.object || got.id.kind != core::FieldId::Kind::Object)
        bad(QStringLiteral("identity"), got.id.toString());
    if (want.contains(QStringLiteral("maxLen"))) {
        const QJsonValue maxLen = want.value(QStringLiteral("maxLen"));
        if (maxLen.isNull() ? got.maxLen.has_value() : got.maxLen != maxLen.toInt()) bad(QStringLiteral("maxLen"));
    }
    if (want.contains(QStringLiteral("quadding")) && want.value(QStringLiteral("quadding")).toInt() != got.quadding)
        bad(QStringLiteral("quadding"), QString::number(got.quadding));
    if (want.value(QStringLiteral("tooltip")).toString() != got.tooltip) bad(QStringLiteral("tooltip"), got.tooltip);
    if (want.contains(QStringLiteral("da")) && want.value(QStringLiteral("da")).toString() != got.da) bad(QStringLiteral("da"), got.da);
    if (want.contains(QStringLiteral("inherited"))) {
        QStringList keys;
        for (const QJsonValue key : want.value(QStringLiteral("inherited")).toArray()) keys << key.toString();
        for (const QString& key : keys) {
            if (!got.inherited.contains(key)) bad(QStringLiteral("inherited"), key);
        }
    }
    if (want.contains(QStringLiteral("options"))) {
        const QJsonArray options = want.value(QStringLiteral("options")).toArray();
        bool same = static_cast<qsizetype>(got.options.size()) == options.size();
        for (qsizetype i = 0; same && i < options.size(); ++i) {
            const QJsonArray pair = options[i].toArray();
            same = got.options[static_cast<std::size_t>(i)].exportValue == pair[0].toString()
                   && got.options[static_cast<std::size_t>(i)].display == pair[1].toString();
        }
        if (!same) bad(QStringLiteral("options"));
    }

    const QJsonArray widgets = want.value(QStringLiteral("widgets")).toArray();
    if (static_cast<qsizetype>(got.widgets.size()) != widgets.size()) {
        bad(QStringLiteral("widgets"), QStringLiteral("%1 for %2").arg(got.widgets.size()).arg(widgets.size()));
    } else {
        for (qsizetype i = 0; i < widgets.size(); ++i) {
            const QJsonObject w = widgets[i].toObject();
            const core::FieldWidget& g = got.widgets[static_cast<std::size_t>(i)];
            const QString where = QStringLiteral("widget %1").arg(i);
            if (g.page != w.value(QStringLiteral("page")).toInt()) bad(where + QStringLiteral(" page"), QString::number(g.page));
            if (g.object != w.value(QStringLiteral("object")).toInteger()) bad(where + QStringLiteral(" object"), QString::number(g.object));
            const QJsonArray rect = w.value(QStringLiteral("rect")).toArray();
            if (!g.hasRect || rect.size() != 4 || !near(g.rect.left(), rect[0].toDouble()) || !near(g.rect.bottom(), rect[1].toDouble())
                || !near(g.rect.right(), rect[2].toDouble()) || !near(g.rect.top(), rect[3].toDouble()))
                bad(where + QStringLiteral(" rect"));
            if (g.appearance != w.value(QStringLiteral("appearance")).toBool()) bad(where + QStringLiteral(" appearance"));
            if (w.contains(QStringLiteral("state")) && g.state != w.value(QStringLiteral("state")).toString())
                bad(where + QStringLiteral(" state"), g.state);
            // The states are the names of the /AP /N appearances: a widget written with no /AP has none to read, whatever
            // the generator meant it to switch between (`needappearances.pdf`'s every second field).
            if (w.contains(QStringLiteral("states")) && w.value(QStringLiteral("appearance")).toBool()) {
                QStringList states;
                for (const QJsonValue s : w.value(QStringLiteral("states")).toArray()) states << s.toString();
                QStringList ours = g.states;
                states.sort();
                ours.sort();
                if (states != ours) bad(where + QStringLiteral(" states"), joined(g.states));
            }
            if (w.contains(QStringLiteral("annotationFlags"))
                && static_cast<double>(g.annotationFlags) != w.value(QStringLiteral("annotationFlags")).toDouble())
                bad(where + QStringLiteral(" annotationFlags"));
        }
    }

    // ACTIONS BY TRIGGER: the label's are the generator's `aa`, field and widget triggers together; a JavaScript action
    // is its script, any other `(an action)`.
    const QJsonObject actions = want.value(QStringLiteral("actions")).toObject();
    core::FieldActions ours = got.actions;
    if (!got.widgets.empty()) {
        for (const auto& [trigger, action] : got.widgets.front().actions) ours.emplace(trigger, action);
    }
    QStringList wantTriggers = actions.keys();
    QStringList gotTriggers;
    for (const auto& [trigger, action] : ours) gotTriggers << trigger;
    wantTriggers.sort();
    gotTriggers.sort();
    if (wantTriggers != gotTriggers) {
        bad(QStringLiteral("triggers"), joined(gotTriggers) + QStringLiteral(" for ") + joined(wantTriggers));
    } else {
        for (const QString& trigger : wantTriggers) {
            const QString script = actions.value(trigger).toString();
            const core::FieldAction& action = ours.at(trigger);
            if (script == QLatin1String("(an action)")) {
                if (action.type.isEmpty()) bad(QStringLiteral("action ") + trigger, QStringLiteral("no /S"));
            } else if (action.type != QLatin1String("JavaScript") || action.script != script) {
                bad(QStringLiteral("action ") + trigger, action.script);
            }
        }
    }
}

// Every field of `wanted` against the model, by name -- and the model's fields the label does not name, as INVENTED.
QStringList compareLabel(const QJsonObject& wanted, const core::FormModel& model)
{
    QStringList problems;
    std::set<QString> described;
    for (const QJsonValue value : wanted.value(QStringLiteral("fields")).toArray()) {
        const QJsonObject want = value.toObject();
        const QString name = want.value(QStringLiteral("name")).toString();
        described.insert(name);
        const std::optional<std::size_t> index = model.findByName(name);
        if (!index) {
            problems << name + QStringLiteral(": LOST");
            continue;
        }
        compareField(want, model.fields()[*index], problems);
    }
    for (const core::FormField& field : model.fields()) {
        if (described.count(field.name) == 0) problems << field.name + QStringLiteral(": INVENTED");
    }

    // /CO, by name, and each page's /Tabs.
    const QJsonValue co = wanted.value(QStringLiteral("co"));
    QStringList gotCo;
    for (const core::FieldId& id : model.calculationOrder()) {
        const std::optional<std::size_t> index = model.find(id);
        gotCo << (index ? model.fields()[*index].name : id.toString());
    }
    QStringList wantCo;
    for (const QJsonValue name : co.toArray()) wantCo << name.toString();
    if (gotCo != wantCo) problems << QStringLiteral("/CO ") + joined(gotCo) + QStringLiteral(" for ") + joined(wantCo);
    const QJsonArray tabs = wanted.value(QStringLiteral("tabs")).toArray();
    for (qsizetype page = 0; page < tabs.size(); ++page) {
        const QString want = tabs[page].isNull() ? QString() : tabs[page].toString();
        if (model.tabs(static_cast<int>(page)) != want)
            problems << QStringLiteral("page %1 /Tabs %2 for %3").arg(page + 1).arg(model.tabs(static_cast<int>(page)), want);
    }
    // Each page's field widgets in /Annots order, by name (`annotsOrder`).
    const QJsonArray order = wanted.value(QStringLiteral("annotsOrder")).toArray();
    for (qsizetype page = 0; page < order.size(); ++page) {
        QStringList want;
        for (const QJsonValue name : order[page].toArray()) want << name.toString();
        QStringList got;
        for (const core::WidgetRef& ref : model.widgetsOn(static_cast<int>(page))) got << model.fields()[ref.field].name;
        if (got != want) problems << QStringLiteral("page %1 widgets ").arg(page + 1) + joined(got) + QStringLiteral(" for ") + joined(want);
    }
    if (wanted.contains(QStringLiteral("needAppearances"))
        && wanted.value(QStringLiteral("needAppearances")).toBool() != model.needAppearances())
        problems << QStringLiteral("/NeedAppearances");
    return problems;
}

// Every labelled form: the `forms/` fixtures with fields (the recognition fixtures have none) and the Stage 1 form.
QStringList labelledForms()
{
    QStringList out;
    const QDir labels(corpusFile(QStringLiteral("labels")));
    for (const QString& name : labels.entryList({QStringLiteral("forms-*.json")}, QDir::Files, QDir::Name)) {
        const QJsonObject wanted = label(QStringLiteral("labels/") + name);
        if (!wanted.contains(QStringLiteral("fields")) || !wanted.value(QStringLiteral("file")).toString().startsWith(QLatin1String("forms/")))
            continue;
        out << QStringLiteral("labels/") + name;
    }
    return out;
}

} // namespace

// A-10 -------------------------------------------------------------------------------------------

TEST_CASE("every forms fixture reads as its labels", "[formreader][9][9-A-10]")
{
    pdf::DocumentBackendImpl backend;
    int files = 0;
    int fields = 0;
    for (const QString& labelPath : labelledForms()) {
        const QJsonObject wanted = label(labelPath);
        const QString file = wanted.value(QStringLiteral("file")).toString();
        const core::DocumentHandle handle = openOrFail(backend, corpusFile(file));
        const core::FormModel* model = backend.forms(handle);
        REQUIRE(model != nullptr);
        const QStringList problems = compareLabel(wanted, *model);
        INFO(file.toStdString() << "\n" << problems.join(QLatin1Char('\n')).toStdString());
        CHECK(problems.isEmpty());
        ++files;
        fields += static_cast<int>(wanted.value(QStringLiteral("fields")).toArray().size());
        REQUIRE(backend.close(handle));
    }
    std::printf("A-10: %d labelled forms, %d fields compared field by field\n", files, fields);
    CHECK(files >= 20);
}

TEST_CASE("a label field removed is reported as an invented field", "[formreader][9][9-A-10]")
{
    // THE CONTROL: the same comparison over a label with one field taken away must FAIL, by naming the field the label no
    // longer describes -- a comparison that only walked the label would pass it.
    pdf::DocumentBackendImpl backend;
    QJsonObject wanted = label(QStringLiteral("labels/forms-every-type.json"));
    const core::DocumentHandle handle = openOrFail(backend, corpusFile(wanted.value(QStringLiteral("file")).toString()));
    REQUIRE(compareLabel(wanted, *backend.forms(handle)).isEmpty());
    QJsonArray fields = wanted.value(QStringLiteral("fields")).toArray();
    const QString removed = fields.last().toObject().value(QStringLiteral("name")).toString();
    fields.removeLast();
    wanted.insert(QStringLiteral("fields"), fields);
    const QStringList problems = compareLabel(wanted, *backend.forms(handle));
    REQUIRE_FALSE(problems.isEmpty());
    CHECK(problems.contains(removed + QStringLiteral(": INVENTED")));
    REQUIRE(backend.close(handle));
}

// A-11 -------------------------------------------------------------------------------------------

TEST_CASE("the engine and the first-party reader agree on every form of the corpus", "[formreader][9][9-A-11]")
{
    pdf::DocumentBackendImpl backend;
    int files = 0;
    int fields = 0;
    int widgets = 0;
    QStringList disagreements;
    QDirIterator walk(QStringLiteral(RAWPAGE_CORPUS_DIR), {QStringLiteral("*.pdf")}, QDir::Files, QDirIterator::Subdirectories);
    while (walk.hasNext()) {
        const QString path = walk.next();
        auto opened = backend.open(path, [](int) { return std::optional<QString>(QStringLiteral("user")); });
        if (!opened) continue;   // the engine refuses it: nothing to agree on
        const core::DocumentHandle handle = opened.value();
        const core::FormModel* model = backend.forms(handle);
        REQUIRE(model != nullptr);
        const core::Status status = model->status();
        const bool encrypted = !status && status.error().messageKey == QLatin1String("error.edit.encrypted");
        if (model->hasForm() && !encrypted && !model->fields().empty()) {
            ++files;
            fields += static_cast<int>(model->fields().size());
            for (const core::FormField& field : model->fields()) widgets += static_cast<int>(field.widgets.size());
            if (!status) {
                disagreements << QStringLiteral("%1 (%2 %3)")
                                     .arg(QDir(QStringLiteral(RAWPAGE_CORPUS_DIR)).relativeFilePath(path), status.error().messageKey,
                                          status.error().context);
            }
        }
        REQUIRE(backend.close(handle));
    }
    std::printf("A-11: %d files with a form, %d fields, %d widgets; %d disagree%s\n", files, fields, widgets,
                static_cast<int>(disagreements.size()),
                disagreements.isEmpty() ? "" : (": " + disagreements.join(QStringLiteral("; ")).toStdString()).c_str());
    CHECK(files >= 25);
    CHECK(disagreements.isEmpty());
}

TEST_CASE("the Stage 2 form reads as its generator wrote it", "[formreader][9][9-A-10]")
{
    // `ordinary/forms-acroform.pdf` has no label file: its generator (`corpus/make-ordinary.py`, `forms_acroform`) is the
    // oracle, transcribed here field by field -- names, kinds, flags, values and widget counts as that source writes them.
    struct Want {
        const char* name;
        core::FieldType type;
        std::uint32_t flags;
        QStringList value;
        std::size_t widgets;
    };
    const std::vector<Want> wanted = {
        {"name", core::FieldType::Text, 0, {QStringLiteral("Ada Lovelace")}, 1},
        {"notes", core::FieldType::Text, 4096, {QStringLiteral("multiline field")}, 1},
        {"secret", core::FieldType::Text, 8192, {QStringLiteral("hidden")}, 1},
        {"agree", core::FieldType::CheckBox, 0, {QStringLiteral("Yes")}, 1},
        {"subscribe", core::FieldType::CheckBox, 0, {QStringLiteral("Off")}, 1},
        {"choice", core::FieldType::RadioButton, 32768, {QStringLiteral("A")}, 3},
        {"country", core::FieldType::ComboBox, 131072, {QStringLiteral("Scotland")}, 1},
        {"tags", core::FieldType::ListBox, 0, {QStringLiteral("render")}, 1},
        {"submit", core::FieldType::PushButton, 65536, {}, 1},
    };
    pdf::DocumentBackendImpl backend;
    const core::DocumentHandle handle = openOrFail(backend, corpusFile(QStringLiteral("ordinary/forms-acroform.pdf")));
    const core::FormModel& model = *backend.forms(handle);
    REQUIRE(model.status());
    REQUIRE(model.fields().size() == wanted.size());
    for (const Want& want : wanted) {
        INFO(want.name);
        const std::optional<std::size_t> index = model.findByName(QLatin1String(want.name));
        REQUIRE(index);
        const core::FormField& field = model.fields()[*index];
        CHECK(field.type == want.type);
        CHECK(field.flags == want.flags);
        CHECK(field.value.items == want.value);
        CHECK(field.widgets.size() == want.widgets);
        CHECK(field.widgets.front().page == 0);
    }
    // The combo box's and the list's options are each a plain string: export value and display the same.
    const core::FormField& country = model.fields()[*model.findByName(QStringLiteral("country"))];
    REQUIRE(country.options.size() == 3);
    CHECK(country.options[1].exportValue == QStringLiteral("Taiwan"));
    CHECK(country.options[1].display == QStringLiteral("Taiwan"));
    REQUIRE(backend.close(handle));
}

// A-12 -------------------------------------------------------------------------------------------

namespace {

// One page, one check box merged with its widget, its /V and /AS as given. Written to `path`.
void writeCheckBox(const QString& path, const char* value, const char* state)
{
    tests::TinyPdf pdf;
    const int catalog = pdf.reserve();
    const int pages = pdf.reserve();
    const int page = pdf.reserve();
    const int on = pdf.add("<< /Type /XObject /Subtype /Form /BBox [ 0 0 16 16 ] /Length 16 >>\nstream\n0 g 4 4 8 8 re f\nendstream");
    const int off = pdf.add("<< /Type /XObject /Subtype /Form /BBox [ 0 0 16 16 ] /Length 0 >>\nstream\n\nendstream");
    const int box = pdf.add(std::string("<< /Type /Annot /Subtype /Widget /FT /Btn /T (agree) /V /") + value + " /AS /" + state
                            + " /Rect [ 100 700 116 716 ] /F 4 /P " + std::to_string(page) + " 0 R /AP << /N << /Yes "
                            + std::to_string(on) + " 0 R /Off " + std::to_string(off) + " 0 R >> >> >>");
    pdf.set(page, "<< /Type /Page /Parent " + std::to_string(pages) + " 0 R /MediaBox [ 0 0 612 792 ] /Annots [ "
                      + std::to_string(box) + " 0 R ] >>");
    pdf.set(pages, "<< /Type /Pages /Kids [ " + std::to_string(page) + " 0 R ] /Count 1 >>");
    pdf.set(catalog, "<< /Type /Catalog /Pages " + std::to_string(pages) + " 0 R /AcroForm << /Fields [ " + std::to_string(box)
                         + " 0 R ] >> >>");
    const std::string bytes = pdf.bytes(catalog);
    QFile file(path);
    REQUIRE(file.open(QIODevice::WriteOnly));
    REQUIRE(file.write(bytes.data(), static_cast<qint64>(bytes.size())) == static_cast<qint64>(bytes.size()));
}

} // namespace

TEST_CASE("a form the two readers read differently opens read-only and says why", "[formreader][9][9-A-12]")
{
    // THE PLANT: a check box whose /V says Yes and whose widget shows Off. PDFium states the value from the widget (Off),
    // RawPage reads /V (Yes): which one the person is filling cannot be told, so the form is read-only, by key, naming the
    // field. THE CONTROL: its twin, /V and /AS both Off, opens fillable -- the same file shape, the same path.
    QTemporaryDir scratch;
    REQUIRE(scratch.isValid());
    const QString planted = scratch.filePath(QStringLiteral("planted.pdf"));
    const QString twin = scratch.filePath(QStringLiteral("twin.pdf"));
    writeCheckBox(planted, "Yes", "Off");
    writeCheckBox(twin, "Off", "Off");

    pdf::DocumentBackendImpl backend;
    const core::DocumentHandle agreeing = openOrFail(backend, twin);
    REQUIRE(backend.forms(agreeing)->fields().size() == 1);
    CHECK(backend.forms(agreeing)->status());
    REQUIRE(backend.close(agreeing));

    const core::DocumentHandle disagreeing = openOrFail(backend, planted);
    const core::FormModel& model = *backend.forms(disagreeing);
    REQUIRE(model.fields().size() == 1);   // still listed: read-only is not empty
    const core::Status status = model.status();
    REQUIRE_FALSE(status);
    CHECK(status.error().messageKey == QLatin1String("error.form.readingsDisagree"));
    CHECK(status.error().context == QStringLiteral("agree: the value"));
    // The rest of the document is not refused for it: the pages stay editable.
    CHECK(backend.permissions(disagreeing)->may(core::Operation::EditPages));
    REQUIRE(backend.close(disagreeing));
}

// A-13 -------------------------------------------------------------------------------------------

TEST_CASE("names inheritance and shared widgets read from the hierarchy fixture", "[formreader][9][9-A-13]")
{
    pdf::DocumentBackendImpl backend;
    const core::DocumentHandle handle = openOrFail(backend, corpusFile(QStringLiteral("forms/hierarchy.pdf")));
    const core::FormModel& model = *backend.forms(handle);
    REQUIRE(model.status());
    // Inherited /FT, /Ff and /DA resolved, and named as inherited.
    const core::FormField& street = model.fields()[*model.findByName(QStringLiteral("address.street"))];
    CHECK(street.type == core::FieldType::Text);
    CHECK(street.isRequired());
    CHECK(street.da == QStringLiteral("/Helv 9 Tf 0 0 1 rg"));
    CHECK(street.inherited.contains(QStringLiteral("FT")));
    CHECK(street.inherited.contains(QStringLiteral("Ff")));
    CHECK(street.inherited.contains(QStringLiteral("DA")));
    CHECK(street.partialName == QStringLiteral("street"));
    // A name three levels deep, and a parent's name reaching its fields and no other.
    CHECK(model.findByName(QStringLiteral("a.b.c")));
    std::vector<QString> under;
    for (const std::size_t index : model.fieldsUnder(QStringLiteral("address"))) under.push_back(model.fields()[index].name);
    CHECK(under == std::vector<QString>{QStringLiteral("address.street"), QStringLiteral("address.city")});
    CHECK(model.fieldsUnder(QStringLiteral("addr")).empty());
    // One field, two widgets on two pages -- one field, not two.
    const core::FormField& total = model.fields()[*model.findByName(QStringLiteral("total"))];
    REQUIRE(total.widgets.size() == 2);
    CHECK(total.widgets[0].page == 0);
    CHECK(total.widgets[1].page == 1);
    CHECK(model.requiredFields().size() == 2);
    REQUIRE(backend.close(handle));
}

// A-14 -------------------------------------------------------------------------------------------

TEST_CASE("a read field's identity is its object and not its name", "[formreader][9][9-A-14]")
{
    pdf::DocumentBackendImpl backend;
    const QJsonObject wanted = label(QStringLiteral("labels/forms-every-type.json"));
    const core::DocumentHandle handle = openOrFail(backend, corpusFile(wanted.value(QStringLiteral("file")).toString()));
    core::FormModel model = *backend.forms(handle);
    for (const QJsonValue value : wanted.value(QStringLiteral("fields")).toArray()) {
        const QJsonObject field = value.toObject();
        const core::FieldId id = core::FieldId::ofObject(field.value(QStringLiteral("object")).toInteger());
        INFO(field.value(QStringLiteral("name")).toString().toStdString());
        const std::optional<std::size_t> index = model.find(id);
        REQUIRE(index);
        CHECK(model.fields()[*index].name == field.value(QStringLiteral("name")).toString());
    }
    // A RENAME MOVES NOTHING: found by its object under the new name, and the old name finds nothing. Through the
    // model's back door -- T14's rename command is what will do this in the product (convention 19).
    const core::FieldId nameField = core::FieldId::ofObject(7);
    REQUIRE(model.mutableField(nameField) != nullptr);
    model.mutableField(nameField)->name = QStringLiteral("full name");
    CHECK(model.find(nameField) == model.findByName(QStringLiteral("full name")));
    CHECK_FALSE(model.findByName(QStringLiteral("name")));
    CHECK(core::FieldId::fromString(nameField.toString()) == nameField);
    REQUIRE(backend.close(handle));
}

// A-17 -------------------------------------------------------------------------------------------

TEST_CASE("an encrypted form is read from the engine and not filled", "[formreader][9][9-A-17]")
{
    pdf::DocumentBackendImpl backend;
    const core::DocumentHandle handle = openOrFail(backend, corpusFile(QStringLiteral("encrypted/form.pdf")),
                                                   [](int) { return std::optional<QString>(QStringLiteral("user")); });
    const core::FormModel& model = *backend.forms(handle);
    // Listed, from the engine's reading: the name and the value the enciphered strings hold.
    REQUIRE(model.fields().size() == 1);
    const core::FormField& field = model.fields().front();
    CHECK(field.name == QStringLiteral("name"));
    CHECK(field.type == core::FieldType::Text);
    CHECK(field.value.items == QStringList{QStringLiteral("Ada Lovelace")});
    REQUIRE(field.widgets.size() == 1);
    CHECK(field.widgets.front().page == 0);
    CHECK_FALSE(field.id.isValid());   // no object: nothing is ever edited through the engine's reading
    // Not fillable, and saying why.
    const core::Status status = model.status();
    REQUIRE_FALSE(status);
    CHECK(status.error().messageKey == QLatin1String("error.edit.encrypted"));
    REQUIRE(backend.close(handle));
}
