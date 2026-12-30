// tst_formmodel -- Stage 9 T3, guide cases A-12's planted half and A-13's bounds (`Stage9-Forms-Testing-Guide.md` §5.3,
// D9-2): `core/doc/FormModel` with no engine linked, and `pdf/ops/FormReader` over forms built in the test.
//
//   * **A-12.** `assess` against engine facts that are doubles: every fact it compares planted one at a time -- the
//     name, the type, the flags, the widget count, the value, a widget the engine reads as no field, a field the
//     engine reads that this reading does not list, two fields of one name -- each refused by
//     `error.form.readingsDisagree` naming the field; THE CONTROL, the agreeing double, passes, and is asserted first so
//     a plant that fails is failing for its own reason (convention 7).
//   * **A-13.** The walk's bounds, on inputs no corpus file should carry (TinyPdf's argument): a `/Kids` loop ends and
//     says so; a tree deeper than `kMaxDepth` stops there; 100,001 fields stop at `kMaxFields`; each bounded reading is
//     read-only by `error.form.truncated`. And the rest of what the reader resolves: a direct field's identity,
//     inheritance from a grandparent, the form's `/DA` and `/Q`, a script in a stream, a `/Next` chain, a `/CO` entry
//     that is no field.
//
// WHAT THIS DOES NOT COVER (convention 19): the engine. Whether PDFium's facts are what these doubles say is
// `tests/render/tst_formreader.cpp`'s (A-11, and A-12 through the shipped backend).

#include <catch2/catch_test_macros.hpp>

#include "core/doc/FormModel.h"
#include "pdf/ops/FormReader.h"
#include "pdf/ops/MutationSinkImpl.h"
#include "tests/unit/TinyPdf.h"

#include <functional>
#include <optional>
#include <set>
#include <string>
#include <vector>

using namespace rawpage;
using core::FieldType;
using core::FormFieldFact;
using core::FormModel;

namespace {

// Two fields on page 1: a text field `a` and a check box `b`, as a reading would hold them.
FormModel::Reading twoFields()
{
    FormModel::Reading reading;
    reading.present = true;
    reading.tabs = {QString()};
    core::FormField a;
    a.id = core::FieldId::ofObject(10);
    a.name = QStringLiteral("a");
    a.ft = QStringLiteral("Tx");
    a.type = FieldType::Text;
    a.value = core::FieldValue{core::ValueForm::Text, {QStringLiteral("x")}};
    core::FieldWidget aw;
    aw.object = 10;
    aw.page = 0;
    aw.position = 0;
    a.widgets = {aw};
    core::FormField b;
    b.id = core::FieldId::ofObject(11);
    b.name = QStringLiteral("b");
    b.ft = QStringLiteral("Btn");
    b.type = FieldType::CheckBox;
    b.flags = core::FieldFlag::Required;
    b.value = core::FieldValue{core::ValueForm::Name, {QStringLiteral("Yes")}};
    core::FieldWidget bw;
    bw.object = 11;
    bw.page = 0;
    bw.position = 1;
    bw.states = {QStringLiteral("Yes"), QStringLiteral("Off")};
    bw.state = QStringLiteral("Yes");
    b.widgets = {bw};
    reading.fields = {a, b};
    reading.pages = {{core::WidgetRef{0, 0}, core::WidgetRef{1, 0}}};
    return reading;
}

std::vector<FormFieldFact> agreeingFacts()
{
    return {FormFieldFact{0, 0, QStringLiteral("a"), FieldType::Text, QStringLiteral("x"), 0, 1},
            FormFieldFact{0, 1, QStringLiteral("b"), FieldType::CheckBox, QStringLiteral("Yes"), core::FieldFlag::Required, 1}};
}

void requireDisagrees(const FormModel& model, const std::vector<FormFieldFact>& facts, const QString& context)
{
    const core::Status status = model.assess(facts);
    REQUIRE_FALSE(status);
    CHECK(status.error().messageKey == QLatin1String("error.form.readingsDisagree"));
    CHECK(status.error().context == context);
}

// The first-party reading of a document whose catalog's /AcroForm is `acroForm` and whose one page lists `annots`;
// `objects` adds whatever they refer to, first, so its numbers start at 4.
FormModel::Reading readForm(const std::function<void(tests::TinyPdf&)>& objects, const std::string& acroForm,
                            const std::string& annots = std::string())
{
    tests::TinyPdf pdf;
    const int catalog = pdf.reserve();   // 1
    const int pages = pdf.reserve();     // 2
    const int page = pdf.reserve();      // 3
    objects(pdf);
    pdf.set(page, "<< /Type /Page /Parent 2 0 R /MediaBox [ 0 0 612 792 ]" + (annots.empty() ? std::string() : " /Annots " + annots) + " >>");
    pdf.set(pages, "<< /Type /Pages /Kids [ 3 0 R ] /Count 1 >>");
    pdf.set(catalog, "<< /Type /Catalog /Pages 2 0 R /AcroForm " + acroForm + " >>");
    const std::string bytes = pdf.bytes(catalog);
    auto sink = pdf::ops::MutationSinkImpl::open(std::string_view(bytes));
    REQUIRE(sink);
    return pdf::ops::FormReader::read(sink.value()->table(), sink.value()->pages());
}

bool noted(const FormModel::Reading& reading, core::FormNoteKind kind)
{
    for (const core::FormNote& note : reading.notes) {
        if (note.kind == kind) return true;
    }
    return false;
}

} // namespace

// A-12 -------------------------------------------------------------------------------------------

TEST_CASE("an agreeing engine double leaves the form fillable", "[formmodel][9][9-A-12]")
{
    const FormModel model = FormModel::fromReading(twoFields());
    REQUIRE(model.status());
    CHECK(model.assess(agreeingFacts()));
}

TEST_CASE("each planted difference from the engine refuses the form by key", "[formmodel][9][9-A-12]")
{
    const FormModel model = FormModel::fromReading(twoFields());
    REQUIRE(model.assess(agreeingFacts()));   // the control first: every plant below differs from it in one fact

    std::vector<FormFieldFact> facts = agreeingFacts();
    facts[0].name = QStringLiteral("z");
    requireDisagrees(model, facts, QStringLiteral("a: the engine reads z on page 1"));

    facts = agreeingFacts();
    facts[0].type = FieldType::ComboBox;
    requireDisagrees(model, facts, QStringLiteral("a: type text, the engine's combo"));

    facts = agreeingFacts();
    facts[1].flags = 0;
    requireDisagrees(model, facts, QStringLiteral("b: flags 2, the engine's 0"));

    facts = agreeingFacts();
    facts[0].widgets = 2;
    requireDisagrees(model, facts, QStringLiteral("a: 1 widget(s), the engine's 2"));

    facts = agreeingFacts();
    facts[1].value = QStringLiteral("Off");   // what the widget shows, not what /V says
    requireDisagrees(model, facts, QStringLiteral("b: the value"));

    facts = agreeingFacts();
    facts[0].name.clear();   // the engine files the widget under no field
    requireDisagrees(model, facts, QStringLiteral("a: the engine reads no field on page 1"));

    facts = agreeingFacts();
    facts.pop_back();   // nothing at all where the check box is listed
    requireDisagrees(model, facts, QStringLiteral("b: the engine reads no field on page 1"));

    facts = agreeingFacts();
    facts.push_back(FormFieldFact{0, 2, QStringLiteral("c"), FieldType::Text, QString(), 0, 1});
    requireDisagrees(model, facts, QStringLiteral("c: on page 1, a field this reading does not list"));

    FormModel::Reading twice = twoFields();
    twice.fields[1].name = QStringLiteral("a");
    requireDisagrees(FormModel::fromReading(twice), agreeingFacts(), QStringLiteral("a: two fields"));
}

TEST_CASE("a refused form keeps its fields and its digest says it is refused", "[formmodel][9][9-A-12]")
{
    FormModel model = FormModel::fromReading(twoFields());
    const QByteArray editable = model.digest();
    model.refuse(core::Error{core::ErrorCode::Corrupted, QLatin1String("error.form.readingsDisagree"), QStringLiteral("a: the value")});
    CHECK(model.fields().size() == 2);
    CHECK_FALSE(model.status());
    CHECK(model.digest() != editable);
    CHECK_FALSE(FormModel{}.status());   // unread: not assessed
    CHECK(FormModel{}.status().error().messageKey == QLatin1String("error.edit.notAssessed"));
}

TEST_CASE("a model digest changes with a value and with nothing else", "[formmodel][9]")
{
    FormModel model = FormModel::fromReading(twoFields());
    const QByteArray before = model.digest();
    CHECK(FormModel::fromReading(twoFields()).digest() == before);
    // Through the back door commands will use (convention 19: T5's commands are not written yet).
    model.mutableField(core::FieldId::ofObject(10))->value.items = {QStringLiteral("y")};
    CHECK(model.digest() != before);
    model.mutableField(core::FieldId::ofObject(10))->value.items = {QStringLiteral("x")};
    CHECK(model.digest() == before);
    CHECK(model.mutableField(core::FieldId::ofObject(99)) == nullptr);
}

TEST_CASE("the engine reading of an unreadable form lists each name once", "[formmodel][9][9-A-17]")
{
    const std::vector<FormFieldFact> facts = {
        FormFieldFact{0, 0, QStringLiteral("phone"), FieldType::Text, QStringLiteral("555"), 0, 2},
        FormFieldFact{1, 3, QStringLiteral("phone"), FieldType::Text, QStringLiteral("555"), 0, 2},
        FormFieldFact{0, 1, QStringLiteral("agree"), FieldType::CheckBox, QStringLiteral("Yes"), 0, 1},
        FormFieldFact{0, 2, QString(), FieldType::Unknown, QString(), 0, 0},   // a widget the engine files under nothing
    };
    const FormModel model = FormModel::fromEngine(
        facts, 2, core::Error{core::ErrorCode::PermissionDenied, QLatin1String("error.edit.encrypted"), QString()});
    REQUIRE(model.fields().size() == 2);
    const core::FormField& phone = model.fields()[*model.findByName(QStringLiteral("phone"))];
    CHECK(phone.widgets.size() == 2);
    CHECK(phone.value.items == QStringList{QStringLiteral("555")});
    CHECK(model.fields()[*model.findByName(QStringLiteral("agree"))].value.form == core::ValueForm::Name);
    CHECK(model.widgetsOn(1).size() == 1);
    CHECK(model.status().error().messageKey == QLatin1String("error.edit.encrypted"));
}

// A-13 -------------------------------------------------------------------------------------------

TEST_CASE("a Kids loop ends and says so", "[formmodel][formreader][9][9-A-13]")
{
    // 4 is `top`, whose kid 5 lists 4 again: each node is read once.
    const FormModel::Reading reading = readForm(
        [](tests::TinyPdf& pdf) {
            pdf.add("<< /T (top) /Kids [ 5 0 R ] >>");
            pdf.add("<< /T (inner) /FT /Tx /Kids [ 4 0 R ] >>");
        },
        "<< /Fields [ 4 0 R ] >>");
    CHECK(noted(reading, core::FormNoteKind::NodeVisitedTwice));
    CHECK(reading.fields.size() <= 1);
}

TEST_CASE("a tree deeper than the bound stops there and is read-only", "[formmodel][formreader][9][9-A-13]")
{
    // A chain of 40 named nodes, each the only kid of the one before, and a text field at the bottom.
    const int depth = 40;
    const FormModel::Reading reading = readForm(
        [depth](tests::TinyPdf& pdf) {
            for (int level = 0; level < depth; ++level)
                pdf.add("<< /T (n" + std::to_string(level) + ") /Kids [ " + std::to_string(5 + level) + " 0 R ] >>");
            pdf.add("<< /T (leaf) /FT /Tx /V (deep) >>");
        },
        "<< /Fields [ 4 0 R ] >>");
    CHECK(noted(reading, core::FormNoteKind::DepthLimit));
    CHECK(reading.fields.empty());
    const FormModel model = FormModel::fromReading(reading);
    CHECK(model.truncated());
    REQUIRE_FALSE(model.status());
    CHECK(model.status().error().messageKey == QLatin1String("error.form.truncated"));
}

TEST_CASE("a tree at the depth bound is read whole", "[formmodel][formreader][9][9-A-13]")
{
    // THE CONTROL for the case above: kMaxDepth levels of names and the field at the last level that is read.
    const int depth = FormModel::kMaxDepth;
    const FormModel::Reading reading = readForm(
        [depth](tests::TinyPdf& pdf) {
            for (int level = 0; level < depth; ++level)
                pdf.add("<< /T (n" + std::to_string(level) + ") /Kids [ " + std::to_string(5 + level) + " 0 R ] >>");
            pdf.add("<< /T (leaf) /FT /Tx /V (deep) >>");
        },
        "<< /Fields [ 4 0 R ] >>");
    CHECK_FALSE(noted(reading, core::FormNoteKind::DepthLimit));
    REQUIRE(reading.fields.size() == 1);
    CHECK(reading.fields.front().name.endsWith(QStringLiteral(".leaf")));
    CHECK(FormModel::fromReading(reading).status());
}

TEST_CASE("one field past the field bound stops the walk and says so", "[formmodel][formreader][9][9-A-13]")
{
    // 100,001 direct fields in /Fields: no object each, so the file is one array and the bound is what stops it.
    std::string fields = "<< /Fields [";
    fields.reserve(static_cast<std::size_t>(FormModel::kMaxFields + 1) * 32);
    for (int index = 0; index <= FormModel::kMaxFields; ++index) fields += " << /T (f" + std::to_string(index) + ") /FT /Tx >>";
    fields += " ] >>";
    const FormModel::Reading reading = readForm([](tests::TinyPdf&) {}, fields);
    CHECK(static_cast<int>(reading.fields.size()) == FormModel::kMaxFields);
    CHECK(noted(reading, core::FormNoteKind::FieldLimit));
    const FormModel model = FormModel::fromReading(reading);
    REQUIRE_FALSE(model.status());
    CHECK(model.status().error().messageKey == QLatin1String("error.form.truncated"));
}

TEST_CASE("the reader resolves identity inheritance and the form defaults", "[formmodel][formreader][9][9-A-13][9-A-14]")
{
    // 4: a root with /FT, /Ff and /DA; 5: a node between; 6: a terminal field merged with its widget, listed by the page.
    // 7: a direct field in /Fields. The form's /DA and /Q are the fallback 7 takes.
    const FormModel::Reading reading = readForm(
        [](tests::TinyPdf& pdf) {
            pdf.add("<< /T (root) /FT /Tx /Ff 2 /DA (/Helv 9 Tf 0 g) /Kids [ 5 0 R ] >>");
            pdf.add("<< /T (mid) /Parent 4 0 R /Kids [ 6 0 R ] >>");
            pdf.add("<< /T (leaf) /Parent 5 0 R /Type /Annot /Subtype /Widget /Rect [ 10 20 110 40 ] /V (v) >>");
        },
        "<< /Fields [ 4 0 R << /T (direct) /FT /Tx >> ] /DA (/Cour 12 Tf 0 g) /Q 1 >>", "[ 6 0 R ]");
    REQUIRE(reading.fields.size() == 2);
    const core::FormField& leaf = reading.fields[0];
    CHECK(leaf.name == QStringLiteral("root.mid.leaf"));
    CHECK(leaf.id == core::FieldId::ofObject(6));
    CHECK(leaf.type == FieldType::Text);
    CHECK(leaf.isRequired());
    CHECK(leaf.da == QStringLiteral("/Helv 9 Tf 0 g"));
    CHECK(leaf.quadding == 1);
    CHECK(leaf.inherited == QStringList{QStringLiteral("FT"), QStringLiteral("Ff"), QStringLiteral("DA")});
    REQUIRE(leaf.widgets.size() == 1);
    CHECK(leaf.widgets.front().page == 0);
    CHECK(leaf.widgets.front().position == 0);
    CHECK(leaf.widgets.front().rect.size.width == 100.0);
    const core::FormField& direct = reading.fields[1];
    CHECK(direct.id == core::FieldId::ofDirect(0, 1));
    CHECK(direct.da == QStringLiteral("/Cour 12 Tf 0 g"));
    CHECK(direct.widgets.empty());   // no /Subtype /Widget: a field nothing draws
    REQUIRE(reading.pages.size() == 1);
    CHECK(reading.pages.front().size() == 1);
}

TEST_CASE("a direct field inside a direct node takes an identity of its own", "[formmodel][formreader][9][9-A-16]")
{
    // Stage 9 guide I-06, the soak of 2026-12-30: 4 holds a direct node at its /Kids position 0, whose own direct kid
    // sits at position 1 -- and 4's own direct field sits at position 1 too. With the holder and one index, both were
    // `direct:4:1`; the path tells them apart, and a field of /Fields at that position besides.
    const FormModel::Reading reading = readForm(
        [](tests::TinyPdf& pdf) {
            pdf.add("<< /T (top) /Kids [ << /T (inner) /Kids [ << /T (a) /FT /Tx >> << /T (b) /FT /Tx >> ] >> << /T (c) /FT /Tx >> ] >>");
        },
        "<< /Fields [ << /T (d) /FT /Tx >> 4 0 R ] >>");
    REQUIRE(reading.fields.size() == 4);
    CHECK(reading.fields[0].id == core::FieldId::ofDirect(0, 0));
    CHECK(reading.fields[1].name == QStringLiteral("top.inner.a"));
    CHECK(reading.fields[1].id == core::FieldId::ofDirect(4, std::vector<int>{0, 0}));
    CHECK(reading.fields[2].name == QStringLiteral("top.inner.b"));
    CHECK(reading.fields[2].id == core::FieldId::ofDirect(4, std::vector<int>{0, 1}));
    CHECK(reading.fields[2].id.toString() == QStringLiteral("direct:4:0.1"));
    CHECK(reading.fields[3].name == QStringLiteral("top.c"));
    CHECK(reading.fields[3].id == core::FieldId::ofDirect(4, 1));
    std::set<core::FieldId> ids;
    for (const core::FormField& field : reading.fields) CHECK(ids.insert(field.id).second);
    const FormModel model = FormModel::fromReading(reading);
    for (std::size_t index = 0; index < model.fields().size(); ++index) CHECK(model.find(model.fields()[index].id) == index);
}

TEST_CASE("the reader takes a script from a stream and counts a Next chain", "[formmodel][formreader][9]")
{
    // 4: the field; 5: its keystroke action, whose /JS is the stream 6 and whose /Next is two more actions.
    const FormModel::Reading reading = readForm(
        [](tests::TinyPdf& pdf) {
            pdf.add("<< /T (f) /FT /Tx /Type /Annot /Subtype /Widget /Rect [ 0 0 10 10 ] /AA << /K 5 0 R >> /A << /S /GoTo /D [ 3 0 R /Fit ] >> >>");
            pdf.add("<< /S /JavaScript /JS 6 0 R /Next [ << /S /JavaScript /JS (a) >> << /S /ResetForm >> ] >>");
            pdf.add("<< /Length 21 >>\nstream\nevent.rc = true; // k\nendstream");
        },
        "<< /Fields [ 4 0 R ] >>", "[ 4 0 R ]");
    REQUIRE(reading.fields.size() == 1);
    const core::FormField& field = reading.fields.front();
    REQUIRE(field.actions.count(QStringLiteral("K")) == 1);
    const core::FieldAction& keystroke = field.actions.at(QStringLiteral("K"));
    CHECK(keystroke.type == QStringLiteral("JavaScript"));
    CHECK(keystroke.script == QStringLiteral("event.rc = true; // k"));
    CHECK(keystroke.chained == 2);
    // The activation action is the widget's, not the field's.
    REQUIRE(field.widgets.size() == 1);
    REQUIRE(field.widgets.front().actions.count(QStringLiteral("A")) == 1);
    CHECK(field.widgets.front().actions.at(QStringLiteral("A")).type == QStringLiteral("GoTo"));
    CHECK(field.actions.count(QStringLiteral("A")) == 0);
}

TEST_CASE("a CO entry that is no field is noted and left out", "[formmodel][formreader][9]")
{
    const FormModel::Reading reading = readForm(
        [](tests::TinyPdf& pdf) { pdf.add("<< /T (sum) /FT /Tx >>"); },
        "<< /Fields [ 4 0 R ] /CO [ 3 0 R 4 0 R ] >>");
    REQUIRE(reading.calculationOrder.size() == 1);
    CHECK(reading.calculationOrder.front() == core::FieldId::ofObject(4));
    CHECK(noted(reading, core::FormNoteKind::CalculationNotField));
}

TEST_CASE("a document with no AcroForm reads as no form and each page tabs", "[formmodel][formreader][9]")
{
    tests::TinyPdf pdf;
    pdf.add("<< /Type /Catalog /Pages 2 0 R >>");
    pdf.add("<< /Type /Pages /Kids [ 3 0 R ] /Count 1 >>");
    pdf.add("<< /Type /Page /Parent 2 0 R /MediaBox [ 0 0 612 792 ] /Tabs /S >>");
    const std::string bytes = pdf.bytes(1);
    auto sink = pdf::ops::MutationSinkImpl::open(std::string_view(bytes));
    REQUIRE(sink);
    const FormModel model = FormModel::fromReading(pdf::ops::FormReader::read(sink.value()->table(), sink.value()->pages()));
    CHECK_FALSE(model.hasForm());
    CHECK(model.status());
    CHECK(model.tabs(0) == QStringLiteral("S"));
    CHECK(model.assess({}));
}

TEST_CASE("the reader takes the document-level scripts by name and then the open action", "[formmodel][formreader][9][9-A-51]")
{
    // Stage 9 T7 (D9-16): /Names /JavaScript is a NAME TREE -- read through its /Kids, each node once (a loop ends), an
    // entry whose action is not JavaScript left out, the scripts sorted by name whatever order the writer kept; then a
    // JavaScript /OpenAction, named "OpenAction". A destination-array /OpenAction is no script.
    tests::TinyPdf pdf;
    const int catalog = pdf.reserve();   // 1
    const int pages = pdf.reserve();     // 2
    const int page = pdf.reserve();      // 3
    const int leaf = pdf.add("<< /Names [ (zeta) << /S /JavaScript /JS (var z = 1;) >> (alpha) << /S /JavaScript /JS (var a = 1;) >>"
                             " (uri) << /S /URI /URI (https://example.com/) >> ] /Kids [ 5 0 R ] >>");   // 4, its kid a loop back
    const int root = pdf.add("<< /Kids [ 4 0 R 4 0 R ] >>");                                               // 5
    pdf.set(page, "<< /Type /Page /Parent 2 0 R /MediaBox [ 0 0 612 792 ] >>");
    pdf.set(pages, "<< /Type /Pages /Kids [ 3 0 R ] /Count 1 >>");
    pdf.set(catalog, "<< /Type /Catalog /Pages 2 0 R /Names << /JavaScript " + std::to_string(root)
                         + " 0 R >> /OpenAction << /S /JavaScript /JS (var opened = 1;) >> >>");
    (void)leaf;
    const std::string bytes = pdf.bytes(catalog);
    auto sink = pdf::ops::MutationSinkImpl::open(std::string_view(bytes));
    REQUIRE(sink);
    const FormModel model = FormModel::fromReading(pdf::ops::FormReader::read(sink.value()->table(), sink.value()->pages()));
    CHECK_FALSE(model.hasForm());   // no /AcroForm -- and the scripts are read all the same
    REQUIRE(model.documentScripts().size() == 3);
    CHECK(model.documentScripts()[0] == core::DocumentScript{QStringLiteral("alpha"), QStringLiteral("var a = 1;")});
    CHECK(model.documentScripts()[1] == core::DocumentScript{QStringLiteral("zeta"), QStringLiteral("var z = 1;")});
    CHECK(model.documentScripts()[2] == core::DocumentScript{QStringLiteral("OpenAction"), QStringLiteral("var opened = 1;")});

    // THE CONTROL (convention 7): a destination /OpenAction and no /Names -- nothing.
    tests::TinyPdf plain;
    plain.add("<< /Type /Catalog /Pages 2 0 R /OpenAction [ 3 0 R /Fit ] >>");
    plain.add("<< /Type /Pages /Kids [ 3 0 R ] /Count 1 >>");
    plain.add("<< /Type /Page /Parent 2 0 R /MediaBox [ 0 0 612 792 ] >>");
    const std::string plainBytes = plain.bytes(1);
    auto plainSink = pdf::ops::MutationSinkImpl::open(std::string_view(plainBytes));
    REQUIRE(plainSink);
    CHECK(FormModel::fromReading(pdf::ops::FormReader::read(plainSink.value()->table(), plainSink.value()->pages()))
              .documentScripts()
              .empty());
}
