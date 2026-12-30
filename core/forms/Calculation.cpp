// core/forms/Calculation.cpp -- Stage 9 T8. The header says what a commit runs and what the graph is held to.

#include "core/forms/Calculation.h"

#include "core/Log.h"
#include "core/forms/AcroForm.h"

#include <QRegularExpression>

#include <algorithm>
#include <limits>

namespace rawpage::core::forms {

namespace {

using Clock = std::chrono::steady_clock;

void addOnce(QStringList& names, const QString& name)
{
    const QString trimmed = name.trimmed();
    if (!trimmed.isEmpty() && !names.contains(trimmed)) names.push_back(trimmed);
}

// The string literals of `text` from `from` up to the bracket that closes the one at `from - 1` -- `)` or `]` -- each
// unescaped. A literal holding the closing bracket is a literal, not the end.
QStringList literalsUntil(const QString& text, qsizetype from, QChar close)
{
    QStringList out;
    qsizetype i = from;
    while (i < text.size() && text[i] != close) {
        const QChar c = text[i];
        if (c == QLatin1Char('"') || c == QLatin1Char('\'')) {
            QString literal;
            ++i;
            while (i < text.size() && text[i] != c) {
                if (text[i] == QLatin1Char('\\') && i + 1 < text.size()) ++i;
                literal += text[i];
                ++i;
            }
            out.push_back(literal);
        }
        ++i;
    }
    return out;
}

bool isText(const ScriptField& field)
{
    return field.type == FieldType::Text || field.type == FieldType::ComboBox;
}

bool stoppedBy(ScriptEnd end)
{
    return end == ScriptEnd::OverTime || end == ScriptEnd::OverMemory || end == ScriptEnd::OverStack;
}

} // namespace

QStringList calculationReads(const QString& script)
{
    QStringList names;
    // AFSimple_Calculate("SUM", new Array ("a", "b")) -- or ["a", "b"], or one string "a, b" (Acrobat splits it at
    // commas).
    static const QRegularExpression simple(QStringLiteral(R"(AFSimple_Calculate\s*\(\s*(["'])[^"']*\1\s*,\s*)"));
    for (QRegularExpressionMatchIterator it = simple.globalMatch(script); it.hasNext();) {
        const QRegularExpressionMatch match = it.next();
        const qsizetype at = match.capturedEnd();
        if (at >= script.size()) continue;
        if (script.mid(at, 3) == QLatin1String("new")) {
            const qsizetype open = script.indexOf(QLatin1Char('('), at);
            if (open >= 0)
                for (const QString& name : literalsUntil(script, open + 1, QLatin1Char(')'))) addOnce(names, name);
        } else if (script[at] == QLatin1Char('[')) {
            for (const QString& name : literalsUntil(script, at + 1, QLatin1Char(']'))) addOnce(names, name);
        } else if (script[at] == QLatin1Char('"') || script[at] == QLatin1Char('\'')) {
            const QStringList literal = literalsUntil(script, at, QLatin1Char(')'));
            if (!literal.isEmpty())
                for (const QString& name : literal.front().split(QLatin1Char(','))) addOnce(names, name);
        }
    }
    // Simplified field notation: the expression's names, read by AcroForm's own parser (no value is needed for that).
    if (const std::optional<QString> expression = af::simplifiedNotation(script)) {
        AfEvent event;
        QStringList missing;
        AfContext context{event, [](const QString&) -> std::optional<QStringList> { return std::nullopt; }, &missing};
        for (const QString& name : af::evaluateNotation(*expression, context).names) addOnce(names, name);
    }
    // getField("name") with a literal name; a computed one is not seen (the header's limit).
    static const QRegularExpression getField(QStringLiteral(R"(getField\s*\(\s*(["'])((?:\\.|(?!\1).)*)\1\s*\))"));
    for (QRegularExpressionMatchIterator it = getField.globalMatch(script); it.hasNext();) {
        QString name = it.next().captured(2);
        name.replace(QRegularExpression(QStringLiteral(R"(\\(.))")), QStringLiteral("\\1"));
        addOnce(names, name);
    }
    return names;
}

CalculationGraph CalculationGraph::of(const ScriptForm& form)
{
    CalculationGraph graph;
    constexpr std::size_t none = std::numeric_limits<std::size_t>::max();
    std::vector<std::size_t> slot(form.fields.size(), none);   // field -> its entry in `calculated`
    for (std::size_t i = 0; i < form.fields.size(); ++i) {
        const QString* script = form.fields[i].script(QStringLiteral("C"));
        if (script == nullptr) continue;
        slot[i] = graph.calculated.size();
        graph.calculated.push_back(i);
        graph.reads.push_back(calculationReads(*script));
    }
    // Each calculated field's edges: the calculated fields at or under each name it reads, in the order written.
    std::vector<std::vector<std::size_t>> edges(graph.calculated.size());
    for (std::size_t k = 0; k < graph.calculated.size(); ++k) {
        for (const QString& name : graph.reads[k]) {
            const std::vector<std::size_t> under = form.under(name);
            if (under.empty()) graph.missing.emplace_back(graph.calculated[k], name);
            for (const std::size_t field : under)
                if (slot[field] != none) edges[k].push_back(slot[field]);
        }
    }
    // /CO: what runs, and where each entry stands.
    std::vector<std::size_t> position(form.fields.size(), none);
    std::vector<bool> listed(graph.calculated.size(), false);
    for (std::size_t p = 0; p < form.calculationOrder.size(); ++p) {
        const std::size_t field = form.calculationOrder[p];
        if (field >= form.fields.size()) continue;
        position[field] = p;
        if (slot[field] != none && !listed[slot[field]]) {
            listed[slot[field]] = true;
            graph.order.push_back(field);
        }
    }
    for (std::size_t k = 0; k < graph.calculated.size(); ++k)
        if (!listed[k]) graph.unlisted.push_back(graph.calculated[k]);

    // The walk, iterative: a frame is a calculated field and the next of its edges to follow.
    enum : unsigned char { Unseen, Open, Done };
    std::vector<unsigned char> state(graph.calculated.size(), Unseen);
    std::vector<std::size_t> openAt(graph.calculated.size(), 0);
    std::vector<bool> inCycle(graph.calculated.size(), false);
    struct Frame {
        std::size_t k;
        std::size_t next;
    };
    std::vector<Frame> stack;
    for (std::size_t start = 0; start < graph.calculated.size(); ++start) {
        if (state[start] != Unseen) continue;
        state[start] = Open;
        openAt[start] = 0;
        stack.push_back({start, 0});
        while (!stack.empty()) {
            Frame& frame = stack.back();
            if (frame.next < edges[frame.k].size()) {
                const std::size_t to = edges[frame.k][frame.next++];
                if (state[to] == Done) continue;
                if (state[to] == Open) {
                    // A CYCLE: every field from `to` up the walk to here.
                    for (std::size_t j = openAt[to]; j < stack.size(); ++j) {
                        const std::size_t member = stack[j].k;
                        if (!inCycle[member]) {
                            inCycle[member] = true;
                            graph.cycle.push_back(graph.calculated[member]);
                        }
                    }
                    continue;
                }
                state[to] = Open;
                openAt[to] = stack.size();
                stack.push_back({to, 0});   // `frame` is not used past here: the push may move it
                continue;
            }
            state[frame.k] = Done;
            graph.dependencyOrder.push_back(graph.calculated[frame.k]);
            stack.pop_back();
        }
    }
    // A field /CO runs before one it reads -- a cycle's members apart, which no order can satisfy.
    for (const std::size_t field : form.calculationOrder) {
        if (field >= form.fields.size() || slot[field] == none) continue;
        const std::size_t k = slot[field];
        for (const QString& name : graph.reads[k]) {
            for (const std::size_t read : form.under(name)) {
                if (position[read] == none || position[read] <= position[field]) continue;
                if (slot[read] != none && inCycle[slot[read]]) continue;
                const std::pair<std::size_t, std::size_t> pair{field, read};
                if (std::find(graph.early.begin(), graph.early.end(), pair) == graph.early.end()) graph.early.push_back(pair);
            }
        }
    }
    return graph;
}

std::vector<std::size_t> missingRequired(const ScriptForm& form)
{
    std::vector<std::size_t> out;
    for (std::size_t i = 0; i < form.fields.size(); ++i) {
        const ScriptField& field = form.fields[i];
        if ((field.flags & FieldFlag::Required) == 0 || field.type == FieldType::PushButton) continue;
        bool empty = true;
        for (const QString& item : field.value.items) empty = empty && item.isEmpty();
        // An unchecked box, or a radio group with none on, holds Off: nothing chosen.
        if ((field.type == FieldType::CheckBox || field.type == FieldType::RadioButton) && field.value.first() == QLatin1String("Off"))
            empty = true;
        if (empty) out.push_back(i);
    }
    return out;
}

ScriptRunner nativeRunner()
{
    return [](const ScriptForm& form, const ScriptEvent& event, const QString& source, const QString& name,
              Clock::time_point) -> ScriptAnswer {
        if (std::optional<ScriptAnswer> native = FieldScript::native(form, event, source)) return std::move(*native);
        ScriptAnswer answer;
        answer.value = event.value;
        answer.change = event.change;
        answer.selStart = event.selStart;
        answer.selEnd = event.selEnd;
        answer.notRun = true;
        answer.result.message = QStringLiteral("scripts are off");
        RAWPAGE_LOG_INFO(LogSubsystem::Script) << "scripts are off: not run" << name;
        return answer;
    };
}

CommitAnswer runCommit(ScriptForm form, const CommitRequest& request, const ScriptRunner& run,
                       std::chrono::milliseconds cascadeBudget, const QString& document)
{
    CommitAnswer out;
    if (request.field >= form.fields.size() || !run) {
        out.refused = true;
        return out;
    }
    std::vector<FieldValue> before;
    before.reserve(form.fields.size());
    for (const ScriptField& field : form.fields) before.push_back(field.value);
    const auto nameOf = [&form, &document](std::size_t field, const QString& trigger) {
        return document + QStringLiteral(" / ") + form.fields[field].name + QStringLiteral(" / ") + trigger;
    };
    // A script's own changes to other fields (`getField("x").value = …`), into the snapshot the next script reads; and
    // what each sets of a field besides, for the command (T9, D9-4).
    std::map<std::size_t, std::map<QString, QString>> setProperties;
    const auto takeProperties = [&form, &setProperties](const ScriptAnswer& answer) {
        for (const FieldChange& change : answer.changes) {
            if (change.field >= form.fields.size()) continue;
            for (const auto& [property, text] : change.properties) {
                form.fields[change.field].properties[property] = text;
                setProperties[change.field][property] = text;
            }
        }
    };
    const auto take = [&form, &takeProperties](const ScriptAnswer& answer) {
        for (const FieldChange& change : answer.changes) {
            if (change.field >= form.fields.size()) continue;
            if (change.value) form.fields[change.field].value = *change.value;
        }
        takeProperties(answer);
    };
    const auto event = [&request](const QString& name, const QString& trigger, std::size_t target, const QString& value) {
        ScriptEvent e;
        e.name = name;
        e.trigger = trigger;
        e.target = target;
        e.source = request.field;
        e.value = value;
        return e;
    };

    // 1 and 2: the keystroke with willCommit, then the validation. Either may refuse; either may rewrite the value.
    QString text = request.text;
    for (const QString& trigger : {QStringLiteral("K"), QStringLiteral("V")}) {
        const QString* script = form.fields[request.field].script(trigger);
        if (script == nullptr) continue;
        ScriptEvent e = event(trigger == QLatin1String("K") ? QStringLiteral("Keystroke") : QStringLiteral("Validate"), trigger,
                              request.field, text);
        e.willCommit = trigger == QLatin1String("K");
        e.selStart = e.selEnd = static_cast<int>(text.size());
        ScriptAnswer answer = run(form, e, *script, nameOf(request.field, trigger), Clock::time_point::max());
        const bool stopped = stoppedBy(answer.result.end);
        const bool refused = stopped || !answer.rc;
        if (refused) {
            out.refused = true;
            out.refusedBy = trigger;
            out.messageKey = answer.messageKey;
            out.messageArgs = answer.messageArgs;
            out.steps.push_back({trigger, request.field, std::move(answer)});
            return out;
        }
        if (answer.result.end == ScriptEnd::Completed) text = answer.value;
        take(answer);
        out.steps.push_back({trigger, request.field, std::move(answer)});
    }
    FieldValue value = request.value;
    if (isText(form.fields[request.field]) && text != request.text) value = FieldValue{ValueForm::Text, QStringList{text}};
    form.fields[request.field].value = value;

    // 3: the cascade, in /CO order, each field once, inside the cascade's budget.
    const Clock::time_point deadline = Clock::now() + cascadeBudget;
    std::vector<bool> listed(form.fields.size(), false);
    for (const std::size_t field : form.calculationOrder) {
        if (field >= form.fields.size() || listed[field]) continue;
        listed[field] = true;
        const QString* script = form.fields[field].script(QStringLiteral("C"));
        if (script == nullptr) continue;
        ScriptAnswer answer = run(form, event(QStringLiteral("Calculate"), QStringLiteral("C"), field, form.fields[field].value.first()),
                                  *script, nameOf(field, QStringLiteral("C")), deadline);
        const bool stopped = stoppedBy(answer.result.end);
        if (!stopped) {
            take(answer);
            if (answer.result.end == ScriptEnd::Completed && answer.rc && isText(form.fields[field]))
                form.fields[field].value = FieldValue{ValueForm::Text, QStringList{answer.value}};
        }
        out.steps.push_back({QStringLiteral("C"), field, std::move(answer)});
        if (stopped) {
            out.cut = true;
            break;
        }
    }

    // 4: what changed, the committed field first, then in /CO order, then any other a script set -- each formatted.
    std::vector<std::size_t> changed{request.field};
    std::vector<bool> taken(form.fields.size(), false);
    taken[request.field] = true;
    for (const std::size_t field : form.calculationOrder) {
        if (field < form.fields.size() && !taken[field] && !(form.fields[field].value == before[field])) {
            taken[field] = true;
            changed.push_back(field);
        }
    }
    for (std::size_t field = 0; field < form.fields.size(); ++field) {
        if (!taken[field] && !(form.fields[field].value == before[field])) {
            taken[field] = true;
            changed.push_back(field);
        }
    }
    for (const std::size_t field : changed) {
        CommitValue result;
        result.field = field;
        result.id = form.fields[field].id;
        result.value = form.fields[field].value;
        if (const QString* script = form.fields[field].script(QStringLiteral("F")); script != nullptr && isText(form.fields[field])) {
            ScriptAnswer answer = run(form, event(QStringLiteral("Format"), QStringLiteral("F"), field, result.value.first()),
                                      *script, nameOf(field, QStringLiteral("F")), Clock::time_point::max());
            if (answer.result.end == ScriptEnd::Completed && answer.rc) result.display = answer.value;
            takeProperties(answer);   // a format script colours a negative red: `event.target.textColor = color.red`
            out.steps.push_back({QStringLiteral("F"), field, std::move(answer)});
        }
        out.values.push_back(std::move(result));
    }
    // Each field's properties, onto its value; then each field whose properties alone changed.
    for (CommitValue& committed : out.values) {
        if (const auto set = setProperties.find(committed.field); set != setProperties.end()) {
            committed.properties = std::move(set->second);
            setProperties.erase(set);
        }
    }
    for (auto& [field, properties] : setProperties) {
        CommitValue result;
        result.field = field;
        result.id = form.fields[field].id;
        result.value = form.fields[field].value;
        result.properties = std::move(properties);
        result.valueChanged = false;
        out.values.push_back(std::move(result));
    }
    return out;
}

} // namespace rawpage::core::forms
