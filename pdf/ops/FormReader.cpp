// pdf/ops/FormReader -- implementation. Stage 9 T3. The header says how the tree is read and why.

#include "pdf/ops/FormReader.h"

#include "pdf/cos/CosObject.h"
#include "pdf/cos/filters/Filter.h"
#include "pdf/ops/EmbeddedFileReader.h"
#include "pdf/ops/FlattenOps.h"
#include "pdf/ops/OutlineReader.h"
#include "pdf/ops/ReferenceRepair.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace rawpage::pdf::ops {
namespace {

using cos::CosObject;

// A value with its number when it was a reference, resolved one level.
struct Resolved {
    CosObject object;
    long long number = -1;   // -1: a direct object
};

std::optional<Resolved> resolve(cos::XrefTable& table, const CosObject* value)
{
    if (value == nullptr) return std::nullopt;
    if (!value->isReference()) return Resolved{*value, -1};
    auto fetched = table.fetch(value->reference().number);
    if (!fetched) return std::nullopt;
    return Resolved{std::move(fetched.value().object), value->reference().number};
}

QString latin(const std::string& bytes)
{
    return QString::fromLatin1(bytes.data(), static_cast<qsizetype>(bytes.size()));
}

QString nameText(const CosObject& name)
{
    return QString::fromUtf8(name.text().data(), static_cast<qsizetype>(name.text().size()));
}

// A text string, or a text stream's decoded bytes read as one (ISO 32000-1 §7.9.3): what a value, a tooltip and a
// script may each be.
std::optional<QString> textOf(cos::XrefTable& table, const Resolved& value)
{
    if (value.object.isString()) return EmbeddedFileReader::decodeTextString(value.object.text());
    if (value.object.isStream()) {
        const auto decoded = cos::decodeStream(value.object, table.sourceOf(value.number));
        if (!decoded) return std::nullopt;
        const cos::Bytes& bytes = decoded.value();
        return EmbeddedFileReader::decodeTextString(std::string(reinterpret_cast<const char*>(bytes.data()), bytes.size()));
    }
    return std::nullopt;
}

core::FieldValue valueOf(cos::XrefTable& table, const std::optional<Resolved>& value)
{
    core::FieldValue out;
    if (!value || value->object.isNull()) return out;
    const CosObject& object = value->object;
    if (object.isName()) {
        out.form = core::ValueForm::Name;
        out.items.append(nameText(object));
        return out;
    }
    if (std::optional<QString> text = textOf(table, *value)) {
        out.form = core::ValueForm::Text;
        out.items.append(*text);
        return out;
    }
    if (object.isArray()) {
        out.form = core::ValueForm::List;
        for (const CosObject& item : object.items()) {
            std::optional<Resolved> entry = resolve(table, &item);
            if (!entry) {
                out.items.append(QString());
            } else if (entry->object.isName()) {
                out.items.append(nameText(entry->object));
            } else {
                out.items.append(textOf(table, *entry).value_or(QString()));
            }
        }
        return out;
    }
    out.form = core::ValueForm::Other;
    return out;
}

// The inheritable attributes a node passes down, each with whether it came from above the node holding it.
struct Inherited {
    struct Entry {
        std::optional<Resolved> value;
        bool fromAncestor = false;
    };
    // FT, Ff, V, DV, DA, Q, MaxLen, Opt -- ISO 32000-1 Tables 220, 222 and 228.
    static constexpr std::array<std::string_view, 8> kKeys = {"FT", "Ff", "V", "DV", "DA", "Q", "MaxLen", "Opt"};
    std::array<Entry, 8> entries;

    Inherited passedDown() const
    {
        Inherited out = *this;
        for (Entry& entry : out.entries) entry.fromAncestor = entry.fromAncestor || entry.value.has_value();
        return out;
    }
    void takeOwn(cos::XrefTable& table, const CosObject& node)
    {
        for (std::size_t index = 0; index < kKeys.size(); ++index) {
            if (const CosObject* own = node.find(kKeys[index])) {
                entries[index].value = resolve(table, own);
                entries[index].fromAncestor = false;
            }
        }
    }
    const std::optional<Resolved>& get(std::string_view key) const
    {
        for (std::size_t index = 0; index < kKeys.size(); ++index) {
            if (kKeys[index] == key) return entries[index].value;
        }
        static const std::optional<Resolved> kNone;
        return kNone;
    }
};

bool isFieldTrigger(const QString& key)
{
    return key == QLatin1String("K") || key == QLatin1String("F") || key == QLatin1String("V")
           || key == QLatin1String("C");
}

// Each page's object number and its index -- where a GoTo's page reference points.
using PageIndex = std::map<long long, int>;

// T9 (D9-20): a field an action names by its DICTIONARY, held as this marker and its object number until the walk has
// named every node (`nameActionFields`). No full name holds the character, since none a reader keeps holds a control.
constexpr QChar kFieldObjectMarker{0x01};

// A ResetForm's or SubmitForm's `/Fields`, or a Hide's `/T`: a text string, a field's dictionary, or an array of them.
QStringList namedFields(cos::XrefTable& table, const CosObject* value)
{
    QStringList out;
    if (value == nullptr) return out;
    const auto one = [&out](const CosObject& item) {
        if (item.isReference()) {
            out.append(QString(kFieldObjectMarker) + QString::number(item.reference().number));
            return;
        }
        if (item.isString()) out.append(EmbeddedFileReader::decodeTextString(item.text()));
    };
    if (value->isReference()) {
        // A reference to an array of names is still a list; to a dictionary, one field.
        std::optional<Resolved> resolved = resolve(table, value);
        if (resolved && resolved->object.isArray()) {
            for (const CosObject& item : resolved->object.items()) one(item);
            return out;
        }
        one(*value);
        return out;
    }
    if (value->isArray()) {
        for (const CosObject& item : value->items()) one(item);
        return out;
    }
    one(*value);
    return out;
}

// ONE action's dictionary, its `/Next` not followed: its type, its script, and what it does (FormField.h's list).
core::FieldAction singleAction(cos::XrefTable& table, const Resolved& resolved, const PageIndex& pages)
{
    const CosObject& dictionary = resolved.object;
    core::FieldAction action;
    if (const CosObject& type = dictionary.get("S"); type.isName()) action.type = nameText(type);
    if (action.type == QLatin1String("JavaScript")) {
        if (std::optional<Resolved> script = resolve(table, dictionary.find("JS")))
            action.script = textOf(table, *script).value_or(QString());
    }
    // WHAT IT DOES, read as a link's action is (Stage 7): its page an index by the walk, a named destination a name.
    const ReferenceRepair::Ledger none;
    const ReferenceRepair::View view(table, none);
    OutlineReader::Facts facts;
    const CosObject holder = CosObject::makeDictionary(
        {{"A", resolved.number >= 0 ? CosObject::makeReference(resolved.number, 0) : dictionary}});
    OutlineReader::readTarget(view, holder, {}, action.target, facts);
    if (action.target.kind == core::OutlineAction::Kind::GoTo) {
        const auto page = facts.page >= 0 ? pages.find(facts.page) : pages.end();
        action.target.destination.pageIndex = page != pages.end() ? page->second : facts.page >= 0 ? -1 : facts.index;
    }
    if (action.type == QLatin1String("ResetForm") || action.type == QLatin1String("SubmitForm")) {
        action.fields = namedFields(table, dictionary.find("Fields"));
        if (const CosObject& flags = dictionary.get("Flags"); flags.isInteger())
            action.flags = static_cast<int>(std::clamp<long long>(flags.integerValue(), 0, (1LL << 31) - 1));
    } else if (action.type == QLatin1String("Hide")) {
        action.fields = namedFields(table, dictionary.find("T"));
    }
    return action;
}

// The `/Next` chain after `action`, in the order it runs (FormField.h): each action, then its own `/Next`.
void chainOf(cos::XrefTable& table, const CosObject& action, std::set<long long>& visited, int depth, const PageIndex& pages,
             std::vector<core::FieldAction>& out)
{
    if (depth >= FormReader::kMaxChain) return;
    const CosObject* next = action.find("Next");
    if (next == nullptr) return;
    std::vector<CosObject> items;
    if (next->isArray()) {
        items = next->items();
    } else {
        items.push_back(*next);
    }
    for (const CosObject& item : items) {
        if (item.isReference() && !visited.insert(item.reference().number).second) continue;
        std::optional<Resolved> resolved = resolve(table, &item);
        if (!resolved || !resolved->object.isDictionary()) continue;
        out.push_back(singleAction(table, *resolved, pages));
        chainOf(table, resolved->object, visited, depth + 1, pages, out);
    }
}

std::optional<core::FieldAction> actionOf(cos::XrefTable& table, const CosObject* value, const PageIndex& pages)
{
    std::optional<Resolved> resolved = resolve(table, value);
    if (!resolved || !resolved->object.isDictionary()) return std::nullopt;
    core::FieldAction action = singleAction(table, *resolved, pages);
    std::set<long long> visited;
    if (resolved->number >= 0) visited.insert(resolved->number);
    chainOf(table, resolved->object, visited, 0, pages, action.next);
    action.chained = static_cast<int>(action.next.size());
    return action;
}

// `/AA`'s entries, those `wanted` accepts, and `/A` when `activation`.
core::FieldActions actionsOf(cos::XrefTable& table, const CosObject& node, bool fieldTriggers, bool activation, const PageIndex& pages)
{
    core::FieldActions out;
    if (std::optional<Resolved> additional = resolve(table, node.find("AA")); additional && additional->object.isDictionary()) {
        for (const cos::CosDictEntry& entry : additional->object.entries()) {
            const QString key = latin(entry.key);
            if (isFieldTrigger(key) != fieldTriggers) continue;
            if (std::optional<core::FieldAction> action = actionOf(table, &entry.value, pages)) out.emplace(key, std::move(*action));
        }
    }
    if (activation) {
        if (std::optional<core::FieldAction> action = actionOf(table, node.find("A"), pages))
            out.emplace(QStringLiteral("A"), std::move(*action));
    }
    return out;
}

// T9: each field an action names by its dictionary, given the full name the walk gave that node; one it never read is
// left out.
void nameActionFields(core::FieldAction& action, const std::map<long long, QString>& names)
{
    QStringList named;
    for (const QString& entry : action.fields) {
        if (!entry.startsWith(kFieldObjectMarker)) {
            named.append(entry);
            continue;
        }
        bool ok = false;
        const long long number = entry.mid(1).toLongLong(&ok);
        const auto found = ok ? names.find(number) : names.end();
        if (found != names.end() && !found->second.isEmpty()) named.append(found->second);
    }
    action.fields = std::move(named);
    for (core::FieldAction& next : action.next) nameActionFields(next, names);
}

void nameActionFields(core::FieldActions& actions, const std::map<long long, QString>& names)
{
    for (auto& [trigger, action] : actions) nameActionFields(action, names);
}

std::optional<double> number(const CosObject& value)
{
    if (!value.isNumber()) return std::nullopt;
    const double out = value.numberValue();
    if (!std::isfinite(out)) return std::nullopt;
    return out;
}

// A colour array of 1, 3 or 4 finite numbers; anything else -- an empty array, ISO's transparent, included -- none.
std::vector<double> colourOf(cos::XrefTable& table, const CosObject* value)
{
    std::vector<double> out;
    std::optional<Resolved> array = resolve(table, value);
    if (!array || !array->object.isArray()) return out;
    for (const CosObject& item : array->object.items()) {
        const std::optional<double> component = number(item);
        if (!component) return {};
        out.push_back(*component);
    }
    if (out.size() != 1 && out.size() != 3 && out.size() != 4) out.clear();
    return out;
}

core::WidgetIcon iconOf(cos::XrefTable& table, const CosObject* value)
{
    core::WidgetIcon icon;
    if (value == nullptr || !value->isReference()) return icon;
    std::optional<Resolved> form = resolve(table, value);
    if (!form || !form->object.isStream()) return icon;
    const std::optional<FlattenOps::FormGeometry> geometry = FlattenOps::geometryOf(form->object);
    if (!geometry) return icon;
    icon.object = form->number;
    icon.bbox = geometry->bbox;
    icon.matrix = geometry->matrix;
    return icon;
}

QString textIn(cos::XrefTable& table, const CosObject* value)
{
    std::optional<Resolved> resolved = resolve(table, value);
    return resolved ? textOf(table, *resolved).value_or(QString()) : QString();
}

// `/MK`, `/BS` (or `/Border`), `/H`, and the widget's own `/DA` when `separate` -- the widget is a kid of its field.
core::WidgetLook lookOf(cos::XrefTable& table, const CosObject& d, bool separate)
{
    core::WidgetLook look;
    if (std::optional<Resolved> mk = resolve(table, d.find("MK")); mk && mk->object.isDictionary()) {
        const CosObject& c = mk->object;
        if (const std::optional<double> r = number(c.get("R"))) {
            const long long turn = std::llround(*r);
            if (std::fabs(*r - static_cast<double>(turn)) < 1e-9 && turn % 90 == 0) look.rotation = static_cast<int>(((turn % 360) + 360) % 360);
        }
        look.border = colourOf(table, c.find("BC"));
        look.background = colourOf(table, c.find("BG"));
        look.caption = textIn(table, c.find("CA"));
        look.rolloverCaption = textIn(table, c.find("RC"));
        look.downCaption = textIn(table, c.find("AC"));
        look.icon = iconOf(table, c.find("I"));
        look.rolloverIcon = iconOf(table, c.find("RI"));
        look.downIcon = iconOf(table, c.find("IX"));
        if (const CosObject& tp = c.get("TP"); tp.isInteger()) look.layout = static_cast<int>(std::clamp<long long>(tp.integerValue(), 0, 6));
        if (std::optional<Resolved> fit = resolve(table, c.find("IF")); fit && fit->object.isDictionary()) {
            if (const CosObject& sw = fit->object.get("SW"); sw.isName()) look.iconScale = nameText(sw);
            if (const CosObject& s = fit->object.get("S"); s.isName()) look.iconProportional = s.text() != "A";
            if (std::optional<Resolved> align = resolve(table, fit->object.find("A")); align && align->object.isArray() && align->object.items().size() == 2) {
                const std::optional<double> x = number(align->object.items()[0]);
                const std::optional<double> y = number(align->object.items()[1]);
                if (x && y) look.iconAlign = {std::clamp(*x, 0.0, 1.0), std::clamp(*y, 0.0, 1.0)};
            }
        }
    }
    if (std::optional<Resolved> bs = resolve(table, d.find("BS")); bs && bs->object.isDictionary()) {
        if (const std::optional<double> w = number(bs->object.get("W")); w && *w >= 0.0) look.borderWidth = *w;
        if (const CosObject& s = bs->object.get("S"); s.isName()) look.borderStyle = nameText(s);
        if (std::optional<Resolved> dash = resolve(table, bs->object.find("D")); dash && dash->object.isArray()) {
            for (const CosObject& item : dash->object.items()) {
                if (const std::optional<double> v = number(item); v && *v >= 0.0) look.dash.push_back(*v);
            }
        }
    } else if (std::optional<Resolved> border = resolve(table, d.find("Border")); border && border->object.isArray() && border->object.items().size() >= 3) {
        if (const std::optional<double> w = number(border->object.items()[2]); w && *w >= 0.0) look.borderWidth = *w;
    }
    if (const CosObject& h = d.get("H"); h.isName()) look.highlight = nameText(h);
    if (separate) {
        if (std::optional<Resolved> da = resolve(table, d.find("DA")); da && da->object.isString()) look.da = latin(da->object.text());
    }
    return look;
}

core::FieldWidget widgetOf(cos::XrefTable& table, const Resolved& node, const std::map<long long, std::pair<int, int>>& listed,
                           bool separate, const PageIndex& pages)
{
    core::FieldWidget widget;
    widget.object = node.number;
    const CosObject& d = node.object;
    if (std::optional<Resolved> rect = resolve(table, d.find("Rect")); rect && rect->object.isArray() && rect->object.items().size() == 4) {
        std::array<double, 4> edges{};
        bool finite = true;
        for (std::size_t i = 0; i < 4; ++i) {
            const std::optional<double> edge = number(rect->object.items()[i]);
            if (!edge) finite = false;
            edges[i] = edge.value_or(0.0);
        }
        if (finite) {
            widget.rect = core::PdfRect{core::PdfPoint{std::min(edges[0], edges[2]), std::min(edges[1], edges[3])},
                                        core::PdfSize{std::abs(edges[2] - edges[0]), std::abs(edges[3] - edges[1])}};
            widget.hasRect = true;
        }
    }
    if (const CosObject& state = d.get("AS"); state.isName()) widget.state = nameText(state);
    if (std::optional<Resolved> appearance = resolve(table, d.find("AP")); appearance && appearance->object.isDictionary()) {
        widget.appearance = true;
        if (std::optional<Resolved> normal = resolve(table, appearance->object.find("N"));
            normal && normal->object.isDictionary() && !normal->object.isStream()) {
            for (const cos::CosDictEntry& entry : normal->object.entries()) widget.states.append(QString::fromUtf8(entry.key.data(), static_cast<qsizetype>(entry.key.size())));
        }
    }
    if (const CosObject& flags = d.get("F"); flags.isInteger()) widget.annotationFlags = static_cast<std::uint32_t>(flags.integerValue());
    if (const CosObject& nm = d.get("NM"); nm.isString()) widget.nm = EmbeddedFileReader::decodeTextString(nm.text());
    widget.actions = actionsOf(table, d, false, true, pages);
    widget.look = lookOf(table, d, separate);
    if (node.number >= 0) {
        if (const auto at = listed.find(node.number); at != listed.end()) {
            widget.page = at->second.first;
            widget.position = at->second.second;
        }
    }
    return widget;
}

// Stage 9 T7 (D9-16): the /Names /JavaScript name tree's entries, leaf by leaf -- each node once, at most
// `FormReader::kMaxChain` levels and `kMaxDocumentScripts` scripts -- keeping those whose action is JavaScript.
constexpr std::size_t kMaxDocumentScripts = 1000;

void scriptsIn(cos::XrefTable& table, const CosObject* node, std::set<long long>& visited, int depth,
               std::vector<core::DocumentScript>& out)
{
    if (depth >= FormReader::kMaxChain || out.size() >= kMaxDocumentScripts) return;
    if (node != nullptr && node->isReference() && !visited.insert(node->reference().number).second) return;
    std::optional<Resolved> resolved = resolve(table, node);
    if (!resolved || !resolved->object.isDictionary()) return;
    if (std::optional<Resolved> names = resolve(table, resolved->object.find("Names")); names && names->object.isArray()) {
        const std::vector<CosObject>& items = names->object.items();
        for (std::size_t i = 0; i + 1 < items.size() && out.size() < kMaxDocumentScripts; i += 2) {
            std::optional<Resolved> key = resolve(table, &items[i]);
            if (!key || !key->object.isString()) continue;
            std::optional<core::FieldAction> action = actionOf(table, &items[i + 1], PageIndex{});
            if (!action || action->type != QLatin1String("JavaScript")) continue;
            out.push_back(core::DocumentScript{EmbeddedFileReader::decodeTextString(key->object.text()), action->script});
        }
    }
    if (std::optional<Resolved> kids = resolve(table, resolved->object.find("Kids")); kids && kids->object.isArray())
        for (const CosObject& kid : kids->object.items()) scriptsIn(table, &kid, visited, depth + 1, out);
}

std::vector<core::DocumentScript> documentScriptsOf(cos::XrefTable& table, const CosObject& catalog)
{
    std::vector<core::DocumentScript> out;
    if (std::optional<Resolved> names = resolve(table, catalog.find("Names")); names && names->object.isDictionary()) {
        std::set<long long> visited;
        scriptsIn(table, names->object.find("JavaScript"), visited, 0, out);
    }
    // In name order, as Acrobat runs them -- a name tree is sorted by its writer, and not every writer sorts.
    std::stable_sort(out.begin(), out.end(), [](const core::DocumentScript& a, const core::DocumentScript& b) { return a.name < b.name; });
    // Then the open action, when it is JavaScript (an /OpenAction that is a destination array is not an action) -- and,
    // since T9, each JavaScript action of its /Next chain, in order: a document that clears its form on open keeps the
    // script it opened with after the ResetForm (`SetFormOpenActionCommand`), and still runs it.
    if (std::optional<core::FieldAction> open = actionOf(table, catalog.find("OpenAction"), PageIndex{})) {
        if (open->type == QLatin1String("JavaScript")) out.push_back(core::DocumentScript{QStringLiteral("OpenAction"), open->script});
        for (const core::FieldAction& next : open->next) {
            if (next.type == QLatin1String("JavaScript")) out.push_back(core::DocumentScript{QStringLiteral("OpenAction"), next.script});
        }
    }
    return out;
}

bool isWidget(const CosObject& node)
{
    const CosObject& subtype = node.get("Subtype");
    return subtype.isName() && subtype.text() == "Widget";
}

std::vector<core::FieldOption> optionsOf(cos::XrefTable& table, const std::optional<Resolved>& value)
{
    std::vector<core::FieldOption> out;
    if (!value || !value->object.isArray()) return out;
    for (const CosObject& item : value->object.items()) {
        core::FieldOption option;
        std::optional<Resolved> entry = resolve(table, &item);
        if (entry && entry->object.isArray()) {
            const std::vector<CosObject>& pair = entry->object.items();
            if (!pair.empty()) {
                if (std::optional<Resolved> first = resolve(table, &pair[0]))
                    option.exportValue = textOf(table, *first).value_or(QString());
            }
            if (pair.size() > 1) {
                if (std::optional<Resolved> second = resolve(table, &pair[1]))
                    option.display = textOf(table, *second).value_or(QString());
            }
        } else if (entry) {
            option.exportValue = textOf(table, *entry).value_or(QString());
            option.display = option.exportValue;
        }
        out.push_back(std::move(option));
    }
    return out;
}

} // namespace

core::FormModel::Reading FormReader::read(cos::XrefTable& table, const PageWalk& walk)
{
    core::FormModel::Reading reading;
    reading.tabs.resize(walk.pages.size());
    reading.pages.resize(walk.pages.size());

    // EVERY PAGE'S /Annots: where each indirect entry is first listed, and each page's /Tabs.
    std::map<long long, std::pair<int, int>> listed;
    PageIndex pages;   // T9: where an action's GoTo points
    for (std::size_t pageIndex = 0; pageIndex < walk.pages.size(); ++pageIndex) pages.emplace(walk.pages[pageIndex].number, static_cast<int>(pageIndex));
    for (std::size_t pageIndex = 0; pageIndex < walk.pages.size(); ++pageIndex) {
        auto fetched = table.fetch(walk.pages[pageIndex].number);
        if (!fetched || !fetched.value().object.isDictionary()) continue;
        const CosObject& page = fetched.value().object;
        if (const CosObject& tabs = page.get("Tabs"); tabs.isName()) reading.tabs[pageIndex] = nameText(tabs);
        std::optional<Resolved> annots = resolve(table, page.find("Annots"));
        if (!annots || !annots->object.isArray()) continue;
        const std::vector<CosObject>& entries = annots->object.items();
        for (std::size_t position = 0; position < entries.size(); ++position) {
            if (!entries[position].isReference()) continue;
            listed.emplace(entries[position].reference().number,
                           std::make_pair(static_cast<int>(pageIndex), static_cast<int>(position)));
        }
    }

    const std::optional<Resolved> catalog = resolve(table, table.trailer().find("Root"));
    if (!catalog || !catalog->object.isDictionary()) return reading;
    reading.documentScripts = documentScriptsOf(table, catalog->object);
    // T9 (D9-20): the open action when it is an action -- an array is a destination, which the viewer's, not a form's.
    reading.openAction = actionOf(table, catalog->object.find("OpenAction"), pages);
    // Every node's full name by its object, for the fields an action names by dictionary; applied before any return.
    std::map<long long, QString> nodeNames;
    const auto named = [&reading, &nodeNames] {
        if (reading.openAction) nameActionFields(*reading.openAction, nodeNames);
        for (core::FormField& field : reading.fields) {
            nameActionFields(field.actions, nodeNames);
            for (core::FieldWidget& widget : field.widgets) nameActionFields(widget.actions, nodeNames);
        }
    };
    const std::optional<Resolved> form = resolve(table, catalog->object.find("AcroForm"));
    if (!form || !form->object.isDictionary()) {
        named();
        return reading;
    }
    reading.present = true;
    const CosObject& acroForm = form->object;
    if (const CosObject& needs = acroForm.get("NeedAppearances"); needs.isBoolean()) reading.needAppearances = needs.booleanValue();
    reading.hasXfa = acroForm.find("XFA") != nullptr;
    if (const CosObject& sigFlags = acroForm.get("SigFlags"); sigFlags.isInteger()) reading.sigFlags = static_cast<int>(sigFlags.integerValue());
    if (std::optional<Resolved> da = resolve(table, acroForm.find("DA")); da && da->object.isString()) reading.da = latin(da->object.text());
    if (const CosObject& q = acroForm.get("Q"); q.isInteger()) reading.quadding = static_cast<int>(q.integerValue());
    if (std::optional<Resolved> resources = resolve(table, acroForm.find("DR")); resources && resources->object.isDictionary()) {
        if (std::optional<Resolved> fonts = resolve(table, resources->object.find("Font")); fonts && fonts->object.isDictionary()) {
            for (const cos::CosDictEntry& entry : fonts->object.entries()) reading.resourceFonts.append(QString::fromUtf8(entry.key.data(), static_cast<qsizetype>(entry.key.size())));
        }
    }

    const std::optional<Resolved> fields = resolve(table, acroForm.find("Fields"));
    if (!fields || !fields->object.isArray()) {
        if (fields) reading.notes.push_back(core::FormNote{core::FormNoteKind::FieldsNotArray, fields->number});
        named();
        return reading;
    }

    // DEPTH FIRST, IN ORDER: a stack of pending nodes, pushed in reverse so the first kid is read first.
    struct Pending {
        CosObject value;          // a reference or a direct dictionary
        long long holder = 0;     // the nearest indirect object whose /Kids holds it, through direct nodes; 0 for /Fields
        std::vector<int> path;    // its index there, then in each direct node's /Kids below it (`FieldId::path`)
        int depth = 0;
        Inherited inherited;
        QStringList names;
    };
    std::vector<Pending> pending;
    const std::vector<CosObject>& roots = fields->object.items();
    for (std::size_t i = roots.size(); i-- > 0;)
        pending.push_back(Pending{roots[i], 0, {static_cast<int>(i)}, 0, Inherited{}, {}});

    std::set<long long> visited;
    int budget = 4 * core::FormModel::kMaxFields;   // every node and widget, so a tree of empty nodes is bounded too
    std::map<long long, core::FieldId> fieldOfObject;
    bool stopped = false;
    while (!pending.empty() && !stopped) {
        Pending next = std::move(pending.back());
        pending.pop_back();
        const long long number = next.value.isReference() ? next.value.reference().number : -1;
        if (number >= 0 && !visited.insert(number).second) {
            reading.notes.push_back(core::FormNote{core::FormNoteKind::NodeVisitedTwice, number});
            continue;
        }
        if (next.depth > core::FormModel::kMaxDepth) {
            reading.notes.push_back(core::FormNote{core::FormNoteKind::DepthLimit, number});
            continue;
        }
        std::optional<Resolved> node = resolve(table, &next.value);
        if (!node || !node->object.isDictionary()) {
            reading.notes.push_back(core::FormNote{core::FormNoteKind::NodeNotDictionary, number});
            continue;
        }
        if (--budget < 0) {
            reading.notes.push_back(core::FormNote{core::FormNoteKind::FieldLimit, number});
            break;
        }
        const CosObject& d = node->object;
        Inherited inherited = next.inherited.passedDown();
        inherited.takeOwn(table, d);
        QStringList names = next.names;
        QString partial;
        if (std::optional<Resolved> title = resolve(table, d.find("T")); title && title->object.isString()) {
            partial = EmbeddedFileReader::decodeTextString(title->object.text());
            if (!partial.isEmpty()) names.append(partial);
        }
        if (number >= 0) nodeNames.emplace(number, names.join(QLatin1Char('.')));

        // TERMINAL OR NOT, PDFium's test: no /Kids, or a first kid with neither /T nor /Kids.
        std::optional<Resolved> kids = resolve(table, d.find("Kids"));
        bool terminal = !kids || !kids->object.isArray() || kids->object.items().empty();
        if (!terminal) {
            std::optional<Resolved> first = resolve(table, &kids->object.items().front());
            terminal = first && first->object.isDictionary() && !first->object.has("T") && !first->object.has("Kids");
        }
        if (!terminal) {
            const std::vector<CosObject>& items = kids->object.items();
            // A direct node has no number to hold its kids by: they keep its holder, and the path grows by their index
            // (Stage 9 guide I-06 -- with the index alone, two fields took one identity).
            const long long holder = number >= 0 ? number : next.holder;
            for (std::size_t i = items.size(); i-- > 0;) {
                std::vector<int> path = number >= 0 ? std::vector<int>{} : next.path;
                path.push_back(static_cast<int>(i));
                pending.push_back(Pending{items[i], holder, std::move(path), next.depth + 1, inherited, names});
            }
            continue;
        }

        if (static_cast<int>(reading.fields.size()) >= core::FormModel::kMaxFields) {
            reading.notes.push_back(core::FormNote{core::FormNoteKind::FieldLimit, number});
            break;
        }
        core::FormField field;
        field.id = number >= 0 ? core::FieldId::ofObject(number) : core::FieldId::ofDirect(next.holder, next.path);
        field.name = names.join(QLatin1Char('.'));
        field.partialName = partial;
        if (const auto& ft = inherited.get("FT"); ft && ft->object.isName()) field.ft = nameText(ft->object);
        if (const auto& ff = inherited.get("Ff"); ff && ff->object.isInteger())
            field.flags = static_cast<std::uint32_t>(ff->object.integerValue());
        field.type = core::fieldTypeOf(field.ft, field.flags);
        field.value = valueOf(table, inherited.get("V"));
        field.defaultValue = valueOf(table, inherited.get("DV"));
        if (const auto& maxLen = inherited.get("MaxLen"); maxLen && maxLen->object.isInteger())
            field.maxLen = static_cast<int>(std::clamp<long long>(maxLen->object.integerValue(), 0, 1 << 30));
        field.quadding = reading.quadding;
        if (const auto& q = inherited.get("Q"); q && q->object.isInteger()) field.quadding = static_cast<int>(q->object.integerValue());
        field.da = reading.da;
        if (const auto& da = inherited.get("DA"); da && da->object.isString()) field.da = latin(da->object.text());
        if (std::optional<Resolved> tooltip = resolve(table, d.find("TU")))
            field.tooltip = textOf(table, *tooltip).value_or(QString());
        if (std::optional<Resolved> mapping = resolve(table, d.find("TM")))
            field.mappingName = textOf(table, *mapping).value_or(QString());
        field.options = optionsOf(table, inherited.get("Opt"));
        if (std::optional<Resolved> chosen = resolve(table, d.find("I")); chosen && chosen->object.isArray()) {
            for (const CosObject& index : chosen->object.items()) {
                if (index.isInteger()) field.selected.push_back(static_cast<int>(std::clamp<long long>(index.integerValue(), -1, 1 << 30)));
            }
        }
        if (const CosObject& top = d.get("TI"); top.isInteger()) field.topIndex = static_cast<int>(std::clamp<long long>(top.integerValue(), 0, 1 << 30));
        for (std::size_t i = 0; i < Inherited::kKeys.size(); ++i) {
            if (inherited.entries[i].value && inherited.entries[i].fromAncestor)
                field.inherited.append(latin(std::string(Inherited::kKeys[i])));
        }
        field.actions = actionsOf(table, d, true, false, pages);

        // THE WIDGETS: the kids whose /Subtype is /Widget, or the node itself when it has no kids.
        if (!kids || !kids->object.isArray() || kids->object.items().empty()) {
            if (isWidget(d)) field.widgets.push_back(widgetOf(table, *node, listed, false, pages));
        } else {
            for (const CosObject& kid : kids->object.items()) {
                const long long kidNumber = kid.isReference() ? kid.reference().number : -1;
                if (kidNumber >= 0 && !visited.insert(kidNumber).second) {
                    reading.notes.push_back(core::FormNote{core::FormNoteKind::NodeVisitedTwice, kidNumber});
                    continue;
                }
                std::optional<Resolved> widget = resolve(table, &kid);
                if (!widget || !widget->object.isDictionary()) {
                    reading.notes.push_back(core::FormNote{core::FormNoteKind::NodeNotDictionary, kidNumber});
                    continue;
                }
                if (!isWidget(widget->object)) continue;
                if (--budget < 0) {
                    reading.notes.push_back(core::FormNote{core::FormNoteKind::FieldLimit, kidNumber});
                    stopped = true;
                    break;
                }
                field.widgets.push_back(widgetOf(table, *widget, listed, true, pages));
            }
        }
        for (const core::FieldWidget& widget : field.widgets) {
            if (widget.page < 0) reading.notes.push_back(core::FormNote{core::FormNoteKind::WidgetOnNoPage, widget.object});
        }
        if (number >= 0) fieldOfObject.emplace(number, field.id);
        reading.fields.push_back(std::move(field));
    }

    // TWO FIELDS, ONE NAME -- noted here, and refused by `FormModel::assess`, which says why.
    {
        std::set<QString> names;
        for (const core::FormField& field : reading.fields) {
            if (!names.insert(field.name).second) {
                reading.notes.push_back(core::FormNote{core::FormNoteKind::DuplicateName,
                                                       field.id.kind == core::FieldId::Kind::Object ? field.id.object : -1});
            }
        }
    }

    // EACH PAGE'S FIELD WIDGETS, in /Annots order.
    for (std::size_t index = 0; index < reading.fields.size(); ++index) {
        const std::vector<core::FieldWidget>& widgets = reading.fields[index].widgets;
        for (std::size_t w = 0; w < widgets.size(); ++w) {
            if (widgets[w].page >= 0) reading.pages[static_cast<std::size_t>(widgets[w].page)].push_back(core::WidgetRef{index, w});
        }
    }
    for (std::vector<core::WidgetRef>& page : reading.pages) {
        std::sort(page.begin(), page.end(), [&reading](const core::WidgetRef& a, const core::WidgetRef& b) {
            return reading.fields[a.field].widgets[a.widget].position < reading.fields[b.field].widgets[b.widget].position;
        });
    }

    // /CO: each entry a field the walk read, by its object.
    if (std::optional<Resolved> order = resolve(table, acroForm.find("CO")); order && order->object.isArray()) {
        for (const CosObject& entry : order->object.items()) {
            const long long target = entry.isReference() ? entry.reference().number : -1;
            const auto found = fieldOfObject.find(target);
            if (found == fieldOfObject.end()) {
                reading.notes.push_back(core::FormNote{core::FormNoteKind::CalculationNotField, target});
                continue;
            }
            reading.calculationOrder.push_back(found->second);
        }
    }
    named();
    return reading;
}

} // namespace rawpage::pdf::ops
