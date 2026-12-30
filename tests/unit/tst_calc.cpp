// tests/unit/tst_calc.cpp -- Stage 9 T8 (`Stage9-Forms-Plan.md` Q8, D9-17 … D9-19): one commit in Acrobat's order and
// the calculation cascade, over the corpus's invoices read first-party (`pdf/ops/FormReader`), with no engine linked
// and no window -- `core/forms/Calculation` with a real `FieldScript` as its runner.
//
// THE ORACLE IS THE LABEL. `corpus/make-forms.py` computed each invoice's answers by D9-18's rule -- each input set
// applied to the file's saved values, then every /CO field once, in /CO order -- and wrote them, with the graph's facts
// (what each field reads, the cycle, the field run too early, the name the form lacks), into `corpus/labels/forms-
// invoice*.json`. A case here applies the same inputs and runs ONE commit -- the last input committed, the others already
// typed -- so the cascade runs once, as the label's rule says.
//
// WHAT THIS DOES NOT COVER (convention 19): the commit as a PERSON makes it -- the editor, `Tab`, the script thread, the
// command and its undo. That is `tests/ui/tst_formcalc.cpp`'s (guide A-56's product half, A-60, A-61). Nor what Acrobat
// does with a missing field or an unlisted one: the labels say what RAWPAGE does, and M-02 reads Acrobat.

#include <catch2/catch_test_macros.hpp>

#include "core/doc/FormModel.h"
#include "core/forms/Calculation.h"
#include "core/forms/FieldScript.h"
#include "pdf/ops/FormReader.h"
#include "pdf/ops/MutationSinkImpl.h"

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include <chrono>
#include <map>
#include <string>
#include <vector>

using namespace rawpage;
using namespace rawpage::core::forms;
using namespace std::chrono_literals;

namespace {

QByteArray corpusBytes(const QString& relative)
{
    QFile file(QStringLiteral(RAWPAGE_CORPUS_DIR) + QLatin1Char('/') + relative);
    REQUIRE(file.open(QIODevice::ReadOnly));
    return file.readAll();
}

QJsonObject label(const QString& name)
{
    const QJsonDocument document = QJsonDocument::fromJson(corpusBytes(QStringLiteral("labels/") + name));
    REQUIRE(document.isObject());
    return document.object();
}

core::FormModel modelOf(const QString& file)
{
    const QByteArray bytes = corpusBytes(QStringLiteral("forms/") + file);
    auto sink = pdf::ops::MutationSinkImpl::open(std::string_view(bytes.constData(), static_cast<std::size_t>(bytes.size())));
    REQUIRE(sink);
    return core::FormModel::fromReading(pdf::ops::FormReader::read(sink.value()->table(), sink.value()->pages()));
}

std::size_t at(const ScriptForm& form, const QString& name)
{
    const std::optional<std::size_t> index = form.find(name);
    REQUIRE(index);
    return *index;
}

QStringList namesOf(const ScriptForm& form, const std::vector<std::size_t>& fields)
{
    QStringList out;
    for (const std::size_t field : fields) out << form.fields[field].name;
    return out;
}

QStringList strings(const QJsonValue& value)
{
    QStringList out;
    for (const QJsonValue item : value.toArray()) out << item.toString();
    return out;
}

core::FieldValue text(const QString& value) { return core::FieldValue{core::ValueForm::Text, QStringList{value}}; }

// One document's runtime with its document-level scripts run, as the window runs them at open (D9-16).
struct Runtime {
    explicit Runtime(const core::FormModel& model, ScriptBudget budget = {}) : script(budget)
    {
        for (const core::DocumentScript& doc : model.documentScripts()) {
            const ScriptResult result = script.run(doc.script, doc.name);
            REQUIRE(result.end == ScriptEnd::Completed);
        }
    }
    ScriptRunner runner()
    {
        return [this](const ScriptForm& form, const ScriptEvent& event, const QString& source, const QString& name,
                      std::chrono::steady_clock::time_point deadline) {
            return script.dispatch(form, event, source, name, deadline);
        };
    }
    FieldScript script;
};

// Applies one of the label's input sets to `form` -- every input but the last typed already -- and commits the last.
CommitAnswer commitInputs(ScriptForm form, const QJsonObject& inputs, const ScriptRunner& run, const QString& last)
{
    for (auto it = inputs.begin(); it != inputs.end(); ++it)
        if (it.key() != last) form.fields[at(form, it.key())].value = text(it.value().toString());
    CommitRequest request;
    request.field = at(form, last);
    request.text = inputs.value(last).toString();
    request.value = text(request.text);
    const QString document = form.document;
    return runCommit(std::move(form), request, run, 2000ms, document);
}

// Every calculated field's value and text after `answer`, a field the commit did not change keeping `form`'s.
void checkValues(const ScriptForm& form, const CommitAnswer& answer, const QJsonObject& expected, int set)
{
    std::map<QString, CommitValue> changed;
    for (const CommitValue& value : answer.values) changed[form.fields[value.field].name] = value;
    for (auto it = expected.begin(); it != expected.end(); ++it) {
        const QString name = it.key();
        const QString value = it.value().toObject().value(QStringLiteral("value")).toString();
        const QString display = it.value().toObject().value(QStringLiteral("display")).toString();
        INFO("input set " << set << ", field " << name.toStdString());
        const auto found = changed.find(name);
        if (found == changed.end()) {
            // Unchanged: what the file held is the answer -- and its own appearance is what shows.
            CHECK(form.fields[at(form, name)].value.first() == value);
            continue;
        }
        CHECK(found->second.value.first().toStdString() == value.toStdString());
        CHECK(found->second.display.value_or(found->second.value.first()).toStdString() == display.toStdString());
    }
}

int runsOf(const CommitAnswer& answer, const QString& trigger, std::size_t field)
{
    int n = 0;
    for (const CommitStep& step : answer.steps) n += step.trigger == trigger && step.field == field ? 1 : 0;
    return n;
}

} // namespace

TEST_CASE("calc what a calculation reads is read from its script", "[calc][9][9-A-56]")
{
    CHECK(calculationReads(QStringLiteral(R"(AFSimple_Calculate("SUM", new Array ("line1", "line2", "line3"));)"))
          == QStringList{QStringLiteral("line1"), QStringLiteral("line2"), QStringLiteral("line3")});
    CHECK(calculationReads(QStringLiteral(R"(AFSimple_Calculate("PRD", ["qty", "price"]))"))
          == QStringList{QStringLiteral("qty"), QStringLiteral("price")});
    CHECK(calculationReads(QStringLiteral(R"(AFSimple_Calculate('AVG', 'a, b ,c'))"))
          == QStringList{QStringLiteral("a"), QStringLiteral("b"), QStringLiteral("c")});
    CHECK(calculationReads(QStringLiteral("/** BVCALC subtotal + tax * 2 EVCALC **/ event.value = 0"))
          == QStringList{QStringLiteral("subtotal"), QStringLiteral("tax")});
    CHECK(calculationReads(QStringLiteral(R"(event.value = this.getField("a.b").value + getField('c\'d').value;)"))
          == QStringList{QStringLiteral("a.b"), QStringLiteral("c'd")});
    // A name computed at run time is not seen, and a name read twice is listed once.
    CHECK(calculationReads(QStringLiteral(R"(var n = "x"; event.value = getField(n).value + getField("y").value + getField("y").value;)"))
          == QStringList{QStringLiteral("y")});
    CHECK(calculationReads(QStringLiteral("event.value = 3;")).isEmpty());
}

TEST_CASE("calc the invoice computes every labelled total in one commit", "[calc][9][9-A-56][run-serial]")
{
    const core::FormModel model = modelOf(QStringLiteral("invoice.pdf"));
    REQUIRE(model.status());
    const ScriptForm form = ScriptForm::of(model, QStringLiteral("invoice.pdf"));
    const QJsonObject calc = label(QStringLiteral("forms-invoice.json")).value(QStringLiteral("calculations")).toObject();
    const CalculationGraph graph = CalculationGraph::of(form);
    CHECK(namesOf(form, graph.order) == strings(calc.value(QStringLiteral("co"))));
    CHECK(namesOf(form, graph.dependencyOrder) == strings(calc.value(QStringLiteral("dependencyOrder"))));
    CHECK(graph.cycle.empty());
    CHECK(graph.early.empty());
    CHECK(graph.missing.empty());
    CHECK(graph.unlisted.empty());
    const QJsonObject reads = calc.value(QStringLiteral("reads")).toObject();
    for (std::size_t k = 0; k < graph.calculated.size(); ++k)
        CHECK(graph.reads[k] == strings(reads.value(form.fields[graph.calculated[k]].name)));

    Runtime runtime(model);
    const QJsonArray sets = calc.value(QStringLiteral("inputSets")).toArray();
    REQUIRE(sets.size() == 10);
    for (int set = 0; set < sets.size(); ++set) {
        const QJsonObject entry = sets[set].toObject();
        const CommitAnswer answer = commitInputs(form, entry.value(QStringLiteral("inputs")).toObject(), runtime.runner(),
                                                 QStringLiteral("price3"));
        INFO("input set " << set);
        REQUIRE_FALSE(answer.refused);
        CHECK_FALSE(answer.cut);
        checkValues(form, answer, entry.value(QStringLiteral("values")).toObject(), set);
        // Each calculated field once, in /CO order.
        std::vector<std::size_t> calculated;
        for (const CommitStep& step : answer.steps)
            if (step.trigger == QLatin1String("C")) calculated.push_back(step.field);
        CHECK(calculated == graph.order);
        for (const CommitStep& step : answer.steps) {
            INFO(step.trigger.toStdString() << " " << form.fields[step.field].name.toStdString() << ": "
                                            << step.answer.result.message.toStdString());
            CHECK(step.answer.result.end == ScriptEnd::Completed);
            CHECK(step.answer.blocked.empty());
        }
    }
    // The committed field leads, and is formatted by its own script: $ and two places.
    const CommitAnswer first = commitInputs(form, sets[2].toObject().value(QStringLiteral("inputs")).toObject(),
                                            runtime.runner(), QStringLiteral("price3"));
    REQUIRE_FALSE(first.values.empty());
    CHECK(form.fields[first.values.front().field].name == QStringLiteral("price3"));
    CHECK(first.values.front().display == QStringLiteral("$1.10"));
}

TEST_CASE("calc the bad order is run as /CO says and warned field by field", "[calc][9][9-A-57][run-serial]")
{
    const core::FormModel model = modelOf(QStringLiteral("invoice-badorder.pdf"));
    const ScriptForm form = ScriptForm::of(model, QStringLiteral("invoice-badorder.pdf"));
    const QJsonObject calc = label(QStringLiteral("forms-invoice-badorder.json")).value(QStringLiteral("calculations")).toObject();
    const CalculationGraph graph = CalculationGraph::of(form);
    CHECK(namesOf(form, graph.order) == strings(calc.value(QStringLiteral("co"))));
    QStringList early;
    for (const auto& [run, read] : graph.early) early << form.fields[run].name + QStringLiteral(">") + form.fields[read].name;
    QStringList expected;
    for (const QJsonValue pair : calc.value(QStringLiteral("runsBeforeWhatItReads")).toArray())
        expected << pair.toArray()[0].toString() + QStringLiteral(">") + pair.toArray()[1].toString();
    CHECK(early == expected);
    CHECK(graph.cycle.empty());

    Runtime runtime(model);
    const QJsonArray sets = calc.value(QStringLiteral("inputSets")).toArray();
    for (int set = 0; set < sets.size(); ++set) {
        const QJsonObject entry = sets[set].toObject();
        const CommitAnswer answer = commitInputs(form, entry.value(QStringLiteral("inputs")).toObject(), runtime.runner(),
                                                 QStringLiteral("price3"));
        REQUIRE_FALSE(answer.refused);
        checkValues(form, answer, entry.value(QStringLiteral("values")).toObject(), set);
    }
}

TEST_CASE("calc a cycle is named by its fields and each of them is calculated once", "[calc][9][9-A-58][run-serial]")
{
    const core::FormModel model = modelOf(QStringLiteral("invoice-cycle.pdf"));
    const ScriptForm form = ScriptForm::of(model, QStringLiteral("invoice-cycle.pdf"));
    const QJsonObject calc = label(QStringLiteral("forms-invoice-cycle.json")).value(QStringLiteral("calculations")).toObject();
    const CalculationGraph graph = CalculationGraph::of(form);
    CHECK(namesOf(form, graph.cycle) == strings(calc.value(QStringLiteral("cycle"))));
    CHECK(namesOf(form, graph.dependencyOrder) == strings(calc.value(QStringLiteral("dependencyOrder"))));
    CHECK(graph.early.empty());   // the one read past its place is into the cycle, which no order satisfies

    Runtime runtime(model);
    const QJsonArray sets = calc.value(QStringLiteral("inputSets")).toArray();
    const auto started = std::chrono::steady_clock::now();
    for (int set = 0; set < sets.size(); ++set) {
        const QJsonObject entry = sets[set].toObject();
        const CommitAnswer answer = commitInputs(form, entry.value(QStringLiteral("inputs")).toObject(), runtime.runner(),
                                                 QStringLiteral("price3"));
        REQUIRE_FALSE(answer.refused);
        CHECK_FALSE(answer.cut);
        checkValues(form, answer, entry.value(QStringLiteral("values")).toObject(), set);
        for (const std::size_t member : graph.cycle) CHECK(runsOf(answer, QStringLiteral("C"), member) == 1);
    }
    // Ten commits of a cycle, never iterated: nowhere near one cascade's budget.
    CHECK(std::chrono::steady_clock::now() - started < 2s);
}

TEST_CASE("calc a missing field is named and the rest is calculated", "[calc][9][9-A-59][run-serial]")
{
    const core::FormModel model = modelOf(QStringLiteral("invoice-missing.pdf"));
    const ScriptForm form = ScriptForm::of(model, QStringLiteral("invoice-missing.pdf"));
    const QJsonObject calc = label(QStringLiteral("forms-invoice-missing.json")).value(QStringLiteral("calculations")).toObject();
    const CalculationGraph graph = CalculationGraph::of(form);
    REQUIRE(graph.missing.size() == 1);
    CHECK(form.fields[graph.missing.front().first].name == QStringLiteral("subtotal"));
    CHECK(QStringList{graph.missing.front().second} == strings(calc.value(QStringLiteral("missing"))));

    Runtime runtime(model);
    const QJsonArray sets = calc.value(QStringLiteral("inputSets")).toArray();
    for (int set = 0; set < sets.size(); ++set) {
        const QJsonObject entry = sets[set].toObject();
        const CommitAnswer answer = commitInputs(form, entry.value(QStringLiteral("inputs")).toObject(), runtime.runner(),
                                                 QStringLiteral("price3"));
        REQUIRE_FALSE(answer.refused);
        checkValues(form, answer, entry.value(QStringLiteral("values")).toObject(), set);
    }
}

TEST_CASE("calc a calculated field /CO does not list is named and never run", "[calc][9][9-A-59][run-serial]")
{
    const core::FormModel model = modelOf(QStringLiteral("invoice-unlisted.pdf"));
    const ScriptForm form = ScriptForm::of(model, QStringLiteral("invoice-unlisted.pdf"));
    const QJsonObject calc = label(QStringLiteral("forms-invoice-unlisted.json")).value(QStringLiteral("calculations")).toObject();
    const CalculationGraph graph = CalculationGraph::of(form);
    CHECK(namesOf(form, graph.unlisted) == strings(calc.value(QStringLiteral("unlisted"))));

    Runtime runtime(model);
    const QJsonArray sets = calc.value(QStringLiteral("inputSets")).toArray();
    for (int set = 0; set < sets.size(); ++set) {
        const QJsonObject entry = sets[set].toObject();
        const CommitAnswer answer = commitInputs(form, entry.value(QStringLiteral("inputs")).toObject(), runtime.runner(),
                                                 QStringLiteral("price3"));
        REQUIRE_FALSE(answer.refused);
        checkValues(form, answer, entry.value(QStringLiteral("values")).toObject(), set);
        CHECK(runsOf(answer, QStringLiteral("C"), at(form, QStringLiteral("total"))) == 0);
    }
}

TEST_CASE("calc a refused value changes nothing and says why", "[calc][9][9-A-60]")
{
    const core::FormModel model = modelOf(QStringLiteral("invoice.pdf"));
    const ScriptForm form = ScriptForm::of(model, QStringLiteral("invoice.pdf"));
    Runtime runtime(model);
    const std::size_t qty1 = at(form, QStringLiteral("qty1"));

    SECTION("past the range: the validation refuses, with AFRange_Validate's words")
    {
        const CommitAnswer answer = runCommit(form, CommitRequest{qty1, text(QStringLiteral("20000")), QStringLiteral("20000")},
                                              runtime.runner(), 2000ms, form.document);
        CHECK(answer.refused);
        CHECK(answer.refusedBy == QStringLiteral("V"));
        CHECK(answer.messageKey == QStringLiteral("forms.script.rangeBetween"));
        CHECK(answer.messageArgs == QStringList{QStringLiteral("0"), QStringLiteral("10000")});
        CHECK(answer.values.empty());
        CHECK(runsOf(answer, QStringLiteral("C"), at(form, QStringLiteral("line1"))) == 0);   // no cascade
    }
    SECTION("not a number: the keystroke with willCommit refuses first")
    {
        const CommitAnswer answer = runCommit(form, CommitRequest{qty1, text(QStringLiteral("abc")), QStringLiteral("abc")},
                                              runtime.runner(), 2000ms, form.document);
        CHECK(answer.refused);
        CHECK(answer.refusedBy == QStringLiteral("K"));
        CHECK(answer.messageKey == QStringLiteral("forms.script.notNumber"));
        CHECK(answer.values.empty());
        CHECK(answer.steps.size() == 1);   // the validation never ran
    }
    SECTION("control: inside the range, accepted and calculated")
    {
        const CommitAnswer answer = runCommit(form, CommitRequest{qty1, text(QStringLiteral("3")), QStringLiteral("3")},
                                              runtime.runner(), 2000ms, form.document);
        CHECK_FALSE(answer.refused);
        REQUIRE(answer.values.size() >= 2);
        CHECK(answer.values.front().value.first() == QStringLiteral("3"));
        CHECK(answer.values.front().display == QStringLiteral("3"));
    }
}

TEST_CASE("calc the events of a commit run in Acrobat's order", "[calc][9][9-A-62]")
{
    // An instrumented form: each script prints its event, so the order is read from what they printed.
    ScriptForm form;
    form.document = QStringLiteral("instrumented.pdf");
    const auto add = [&form](const QString& name, std::map<QString, QString> scripts) {
        ScriptField field;
        field.id = core::FieldId::fromString(QStringLiteral("obj:%1").arg(form.fields.size() + 10)).value();
        field.name = name;
        field.type = core::FieldType::Text;
        field.value = text(QStringLiteral("0"));
        field.scripts = std::move(scripts);
        form.fields.push_back(std::move(field));
    };
    const QString say = QStringLiteral("console.println(event.name + ' ' + event.target.name + (event.willCommit ? ' commit' : ''));");
    add(QStringLiteral("a"), {{QStringLiteral("K"), say}, {QStringLiteral("V"), say}, {QStringLiteral("F"), say}});
    add(QStringLiteral("c1"), {{QStringLiteral("C"), say + QStringLiteral(" event.value = Number(this.getField('c2').value) + 1;")},
                               {QStringLiteral("F"), say}});
    add(QStringLiteral("c2"), {{QStringLiteral("C"), say + QStringLiteral(" event.value = Number(this.getField('a').value) * 2;")},
                               {QStringLiteral("F"), say}});
    form.calculationOrder = {2, 1};   // c2 first: /CO, not the form's order
    FieldScript script;
    const ScriptRunner run = [&script](const ScriptForm& f, const ScriptEvent& e, const QString& s, const QString& n,
                                       std::chrono::steady_clock::time_point d) { return script.dispatch(f, e, s, n, d); };
    const CommitAnswer answer = runCommit(form, CommitRequest{0, text(QStringLiteral("5")), QStringLiteral("5")}, run, 2000ms,
                                          form.document);
    REQUIRE_FALSE(answer.refused);
    QStringList printed;
    for (const CommitStep& step : answer.steps) printed << step.answer.console;
    CHECK(printed.join(QLatin1Char('|')).toStdString()
          == "Keystroke a commit|Validate a|Calculate c2|Calculate c1|Format a|Format c2|Format c1");
    // And each read what the one before it wrote.
    REQUIRE(answer.values.size() == 3);
    CHECK(answer.values[1].value.first() == QStringLiteral("10"));
    CHECK(answer.values[2].value.first() == QStringLiteral("11"));
}

TEST_CASE("calc with scripts off the declarations still calculate and the rest is not run", "[calc][9][9-A-56][9-A-52]")
{
    const core::FormModel model = modelOf(QStringLiteral("invoice.pdf"));
    const ScriptForm form = ScriptForm::of(model, QStringLiteral("invoice.pdf"));
    const QJsonObject inputs = label(QStringLiteral("forms-invoice.json"))
                                   .value(QStringLiteral("calculations")).toObject()
                                   .value(QStringLiteral("inputSets")).toArray()[1].toObject()
                                   .value(QStringLiteral("inputs")).toObject();   // qty1 1250, price1 10
    const CommitAnswer answer = commitInputs(form, inputs, nativeRunner(), QStringLiteral("price3"));
    REQUIRE_FALSE(answer.refused);
    std::map<QString, CommitValue> changed;
    for (const CommitValue& value : answer.values) changed[form.fields[value.field].name] = value;
    // AFSimple_Calculate is a declaration (D9-15); the subtotal's sum too; the tax is a program -- not run, said.
    CHECK(changed[QStringLiteral("line1")].value.first() == QStringLiteral("12500"));
    CHECK(changed[QStringLiteral("line1")].display == QStringLiteral("$12,500.00"));
    CHECK(changed[QStringLiteral("subtotal")].value.first() == QStringLiteral("12500"));
    bool taxNotRun = false;
    for (const CommitStep& step : answer.steps)
        if (step.field == at(form, QStringLiteral("tax")) && step.trigger == QLatin1String("C")) taxNotRun = step.answer.notRun;
    CHECK(taxNotRun);
    // Simplified field notation is native: the total is the subtotal and the tax the file held.
    CHECK(changed[QStringLiteral("total")].value.first() == QStringLiteral("12506.5"));
}

TEST_CASE("calc a cascade past its budget is cut and stops the document's scripts", "[calc][9][9-A-58][run-serial]")
{
    ScriptForm form;
    form.document = QStringLiteral("slow.pdf");
    for (int i = 0; i < 4; ++i) {
        ScriptField field;
        field.id = core::FieldId::fromString(QStringLiteral("obj:%1").arg(i + 10)).value();
        field.name = QStringLiteral("f%1").arg(i);
        field.type = core::FieldType::Text;
        field.value = text(QStringLiteral("0"));
        if (i > 0) {
            // 120 ms each, inside one event's 200 ms -- and three of them past a 300 ms cascade.
            field.scripts[QStringLiteral("C")] = QStringLiteral("var t = Date.now(); while (Date.now() - t < 120) {} event.value = %1;").arg(i);
            form.calculationOrder.push_back(static_cast<std::size_t>(i));
        }
        form.fields.push_back(std::move(field));
    }
    FieldScript script;
    const ScriptRunner run = [&script](const ScriptForm& f, const ScriptEvent& e, const QString& s, const QString& n,
                                       std::chrono::steady_clock::time_point d) { return script.dispatch(f, e, s, n, d); };
    const auto started = std::chrono::steady_clock::now();
    const CommitAnswer answer = runCommit(form, CommitRequest{0, text(QStringLiteral("1")), QStringLiteral("1")}, run, 300ms,
                                          form.document);
    const auto took = std::chrono::steady_clock::now() - started;
    CHECK_FALSE(answer.refused);
    CHECK(answer.cut);
    CHECK(script.stopped());
    CHECK(took < 300ms + 150ms);
    // What was computed before the cut is kept, with the committed value.
    std::map<QString, QString> values;
    for (const CommitValue& value : answer.values) values[form.fields[value.field].name] = value.value.first();
    CHECK(values[QStringLiteral("f0")] == QStringLiteral("1"));
    CHECK(values[QStringLiteral("f1")] == QStringLiteral("1"));
    CHECK(values[QStringLiteral("f2")] == QStringLiteral("2"));
    CHECK(values.count(QStringLiteral("f3")) == 0);
}

TEST_CASE("calc a 200-field chain calculates in one cascade", "[calc][9][9-A-56][run-serial]")
{
    const core::FormModel model = modelOf(QStringLiteral("calc-200.pdf"));
    const ScriptForm form = ScriptForm::of(model, QStringLiteral("calc-200.pdf"));
    const CalculationGraph graph = CalculationGraph::of(form);
    CHECK(graph.order.size() == 200);
    CHECK(graph.dependencyOrder == graph.order);
    CHECK(graph.cycle.empty());
    CHECK(graph.early.empty());
    Runtime runtime(model);
    const CommitAnswer answer = runCommit(form, CommitRequest{at(form, QStringLiteral("seed")), text(QStringLiteral("3")), QStringLiteral("3")},
                                          runtime.runner(), 2000ms, form.document);
    REQUIRE_FALSE(answer.refused);
    REQUIRE_FALSE(answer.cut);
    REQUIRE(answer.values.size() == 201);
    CHECK(answer.values.back().value.first() == QStringLiteral("600"));   // "with seed s every cNNN is NNN * s"
}

TEST_CASE("calc a required field left empty is listed by name", "[calc][9][D9-19]")
{
    ScriptForm form;
    const auto add = [&form](const QString& name, core::FieldType type, std::uint32_t flags, const QString& value) {
        ScriptField field;
        field.name = name;
        field.type = type;
        field.flags = flags;
        if (!value.isNull()) field.value = core::FieldValue{core::ValueForm::Text, QStringList{value}};
        form.fields.push_back(std::move(field));
    };
    add(QStringLiteral("name"), core::FieldType::Text, core::FieldFlag::Required, QString());          // absent
    add(QStringLiteral("city"), core::FieldType::Text, core::FieldFlag::Required, QStringLiteral(""));  // empty
    add(QStringLiteral("zip"), core::FieldType::Text, core::FieldFlag::Required, QStringLiteral("12345"));
    add(QStringLiteral("note"), core::FieldType::Text, 0, QString());                                   // not required
    add(QStringLiteral("agree"), core::FieldType::CheckBox, core::FieldFlag::Required, QStringLiteral("Off"));
    add(QStringLiteral("send"), core::FieldType::PushButton, core::FieldFlag::Required, QString());     // holds nothing
    CHECK(namesOf(form, missingRequired(form)) == QStringList{QStringLiteral("name"), QStringLiteral("city"), QStringLiteral("agree")});
}
