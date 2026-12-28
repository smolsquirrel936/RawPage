// pdf/ops/ConformanceRepair -- implementation. Stage 8 T11, D8-19. The header says what each repair does, where, and
// what is left for the check to report.

#include "pdf/ops/ConformanceRepair.h"

#include "core/doc/Metadata.h"
#include "core/doc/XmpPacket.h"
#include "pdf/cos/FullWriter.h"
#include "pdf/cos/XrefRepair.h"
#include "pdf/cos/filters/Filter.h"
#include "pdf/ops/ConformanceChecker.h"
#include "pdf/ops/ContentWalker.h"
#include "pdf/ops/FontSubsetter.h"
#include "pdf/ops/MetadataOps.h"
#include "pdf/ops/PageOps.h"

#include <QCryptographicHash>

#include <algorithm>
#include <deque>
#include <map>
#include <mutex>
#include <optional>
#include <set>

namespace rawpage::pdf::ops {
namespace {

using core::ConformanceTarget;
using cos::CosObject;

const unsigned char kSrgb[] = {
#include "pdf/ops/SrgbProfile.inc"
};

const QString kPdfaId = QStringLiteral("http://www.aiim.org/pdfa/ns/id/");
const QString kPdfxId = QStringLiteral("http://www.npes.org/pdfx/ns/id/");
const QString kPdfUaId = QStringLiteral("http://www.aiim.org/pdfua/ns/id/");
const QString kPdf = QStringLiteral("http://ns.adobe.com/pdf/1.3/");
const QString kXmpMM = QStringLiteral("http://ns.adobe.com/xap/1.0/mm/");

std::mutex& skippedMutex()
{
    static std::mutex mutex;
    return mutex;
}
std::set<std::string>& skippedSlot()
{
    static std::set<std::string> skipped;
    return skipped;
}
bool skipped(const char* repair)
{
    const std::lock_guard<std::mutex> guard(skippedMutex());
    return skippedSlot().count(repair) != 0;
}

CosObject without(const CosObject& value, std::initializer_list<std::string_view> keys)
{
    std::vector<CosObject::Entry> entries;
    for (const CosObject::Entry& entry : value.entries())
        if (std::find(keys.begin(), keys.end(), entry.key) == keys.end()) entries.push_back(entry);
    return value.isStream() ? CosObject::makeStream(std::move(entries), cos::CosStreamData{}) : CosObject::makeDictionary(std::move(entries));
}
CosObject with(const CosObject& value, const std::string& key, CosObject item)
{
    CosObject out = without(value, {key});
    out.insert(key, std::move(item));
    return out;
}
CosObject name(const char* value) { return CosObject::makeName(value); }
CosObject integer(long long value) { return CosObject::makeInteger(value); }
QString text(std::string_view value) { return QString::fromUtf8(value.data(), static_cast<qsizetype>(value.size())); }
bool isName(const CosObject& value, std::string_view expected) { return value.isName() && value.text() == expected; }

bool partOne(ConformanceTarget target) { return target == ConformanceTarget::PdfA1b; }
bool laterPart(ConformanceTarget target) { return target == ConformanceTarget::PdfA2b || target == ConformanceTarget::PdfA3b; }

// One run's view of the document: each object as this pass has left it, and what it changed.
class Editor {
public:
    Editor(cos::XrefTable& table, cos::ObjectDelta& delta, std::vector<core::RewriteEntry>& entries)
        : table_(table), delta_(delta), entries_(entries)
    {
    }

    const CosObject* current(long long number)
    {
        if (const auto edited = edits_.find(number); edited != edits_.end()) return &edited->second.value;
        if (const auto cached = cache_.find(number); cached != cache_.end()) return cached->second ? &*cached->second : nullptr;
        auto fetched = table_.fetch(number);
        auto& slot = cache_[number];
        if (fetched) {
            slot = std::move(fetched).value().object;
            slot->clearSpansRecursively();
        }
        return slot ? &*slot : nullptr;
    }
    const CosObject* resolve(const CosObject& value) { return value.isReference() ? current(value.reference().number) : &value; }

    // `value` for object `number`; a stream keeps its data unless `data` is given.
    void set(long long number, CosObject value, std::optional<std::string> data = std::nullopt)
    {
        value.clearSpansRecursively();
        Edit& edit = edits_[number];
        if (value.isStream() && !data && !edit.data) data = rawData(number);
        edit.value = std::move(value);
        if (data) edit.data = std::move(data);
    }
    long long add(CosObject value, std::optional<std::string> data = std::nullopt)
    {
        const long long number = delta_.reserve();
        Edit& edit = edits_[number];
        edit.value = std::move(value);
        edit.data = std::move(data);
        edit.fresh = true;
        return number;
    }
    std::string rawData(long long number)
    {
        if (const auto edited = edits_.find(number); edited != edits_.end() && edited->second.data) return *edited->second.data;
        auto fetched = table_.fetch(number);
        if (!fetched || !fetched.value().object.isStream()) return {};
        return std::string(fetched.value().object.rawStreamData(table_.sourceOf(number)));
    }
    std::optional<std::string> decoded(long long number)
    {
        auto fetched = table_.fetch(number);
        if (!fetched || !fetched.value().object.isStream()) return std::nullopt;
        auto bytes = cos::decodeStream(fetched.value().object, table_.sourceOf(number));
        if (!bytes) return std::nullopt;
        return std::string(reinterpret_cast<const char*>(bytes.value().data()), bytes.value().size());
    }
    void note(const char* key, long long object, QString context) { entries_.push_back({QLatin1String(key), object, std::move(context)}); }

    // A dictionary held under `key` of the object `holder` -- direct inside it, or an object of its own -- as `change`
    // leaves it: `change` answers the new value, or nothing to remove the key.
    template <typename Change>
    void edit(long long holder, const char* key, Change change)
    {
        const CosObject* owner = current(holder);
        if (owner == nullptr || !owner->isDictionary()) return;
        const CosObject* found = owner->find(key);
        if (found == nullptr) return;
        if (found->isReference()) {
            const long long number = found->reference().number;
            const CosObject* value = current(number);
            if (value == nullptr) return;
            std::optional<CosObject> next = change(*value);
            if (!next) set(holder, without(*owner, {key}));
            else set(number, std::move(*next));
            return;
        }
        std::optional<CosObject> next = change(*found);
        set(holder, next ? with(*owner, key, std::move(*next)) : without(*owner, {key}));
    }

    void flush()
    {
        for (auto& [number, edit] : edits_) {
            if (edit.fresh) delta_.define(number, std::move(edit.value), std::move(edit.data));
            else delta_.replace(number, std::move(edit.value), std::move(edit.data));
        }
        edits_.clear();
    }

    cos::XrefTable& table() { return table_; }
    cos::ObjectDelta& delta() { return delta_; }

private:
    struct Edit {
        CosObject value;
        std::optional<std::string> data;
        bool fresh = false;
    };
    cos::XrefTable& table_;
    cos::ObjectDelta& delta_;
    std::vector<core::RewriteEntry>& entries_;
    std::map<long long, Edit> edits_;
    std::map<long long, std::optional<CosObject>> cache_;
};

// ---------------------------------------------------------------------------------------------
// The repairs
// ---------------------------------------------------------------------------------------------

class Repair {
public:
    Repair(Editor& editor, ConformanceTarget target, bool pagesDrawn) : e_(editor), target_(target), pagesDrawn_(pagesDrawn) {}

    core::Status run()
    {
        const CosObject& root = e_.table().trailer().get("Root");
        if (!root.isReference()) return core::Error{core::ErrorCode::ParseFailure, QLatin1String("error.pdf.writeNoRoot"), QString()};
        root_ = root.reference().number;
        if (auto walk = PageOps::walk(e_.table())) {
            for (const PageEntry& page : walk.value().pages) pages_.push_back(page);
        }
        const bool pdfa = core::isPdfA(target_);
        // Guide I-26: the structure first -- every later repair reads pages through what this leaves.
        if (!skipped("pageTree")) pageTree();
        if (laterPart(target_) && !skipped("pageResources")) pageResources();
        if (laterPart(target_) && !skipped("optionalContent")) optionalContent();
        if (pdfa && !skipped("actions")) actions();
        if (pdfa && !skipped("annotations")) annotations();
        if (laterPart(target_) && !skipped("xfa")) xfa();
        if (pdfa && !skipped("attachments")) attachments();
        if (pdfa && !skipped("images")) images();
        if (pdfa && !skipped("charSets")) charSets();
        if ((partOne(target_) || target_ == ConformanceTarget::PdfX1a) && !skipped("pageGroup")) pageGroups();
        if (pdfa && !skipped("intent")) intent();
        if (!core::isPdfA(target_) && !skipped("trimBox")) trimBoxes();
        if (!core::isPdfA(target_) && !skipped("trapped")) trappedInfo();
        // A CLAIM THE SOURCE MADE IS NOT THE COPY'S: every identification goes, whatever the target -- the one this copy
        // makes is `identify`'s, and only for a file that conforms (found by guide A-65's first run: a bad fixture's
        // copy, left with its fault, carried the claim of the file it came from).
        unclaimInfo();
        if ((pdfa || target_ == ConformanceTarget::PdfX4) && !skipped("metadata")) {
            if (core::Status written = metadata(); !written) return written;
        } else if (core::Status written = unclaimPacket(); !written) {
            return written;
        }
        e_.flush();
        return core::Status{};
    }

private:
    // --- The page tree and what pages inherit (guide I-26) --------------------------------------
    // What each page inherits of `PageOps::kInheritable`, read DOWN the tree as `PageOps::walk` reads it -- a node met
    // twice skipped -- so a page under a loop inherits what the path the walk took gives it. By page object.
    std::map<long long, std::map<std::string, CosObject>> inherited()
    {
        std::map<long long, std::map<std::string, CosObject>> out;
        const CosObject* catalog = e_.current(root_);
        const CosObject* pages = catalog != nullptr && catalog->isDictionary() ? catalog->find("Pages") : nullptr;
        if (pages == nullptr || !pages->isReference()) return out;
        struct Item {
            long long number;
            std::map<std::string, CosObject> passed;
            int depth;
        };
        std::vector<Item> stack{{pages->reference().number, {}, 0}};
        std::set<long long> visited;
        while (!stack.empty()) {
            Item item = std::move(stack.back());
            stack.pop_back();
            if (item.depth > PageOps::kMaxDepth || !visited.insert(item.number).second) continue;
            const CosObject* node = e_.current(item.number);
            if (node == nullptr || !node->isDictionary()) continue;
            const CosObject* kids = e_.resolve(node->get("Kids"));
            if (kids == nullptr || !kids->isArray()) {
                out.emplace(item.number, std::move(item.passed));
                continue;
            }
            for (const char* key : PageOps::kInheritable)
                if (const CosObject* value = node->find(key)) item.passed[key] = *value;
            const std::vector<CosObject> list = kids->items();
            for (auto kid = list.rbegin(); kid != list.rend(); ++kid)
                if (kid->isReference()) stack.push_back({kid->reference().number, item.passed, item.depth + 1});
        }
        return out;
    }

    // A tree the check would refuse (`ConformanceChecker::pageTreeFault`: a loop, a `/Count` or a `/Parent` wrong) is
    // written again FLAT: the root node lists every page the walk found, in its order, and each page holds what it
    // inherited -- the nodes it hung from are no longer reached.
    void pageTree()
    {
        const std::optional<long long> fault = ConformanceChecker::pageTreeFault(e_.table());
        if (!fault || pages_.empty()) return;
        const CosObject* catalog = e_.current(root_);
        const CosObject* pages = catalog != nullptr && catalog->isDictionary() ? catalog->find("Pages") : nullptr;
        if (pages == nullptr || !pages->isReference()) return;
        const long long node = pages->reference().number;
        const auto passed = inherited();
        std::vector<CosObject> kids;
        for (const PageEntry& page : pages_) {
            const CosObject* dictionary = e_.current(page.number);
            if (dictionary == nullptr || !dictionary->isDictionary()) continue;
            CosObject next = with(*dictionary, "Parent", CosObject::makeReference(node, 0));
            if (const auto found = passed.find(page.number); found != passed.end())
                for (const auto& [key, value] : found->second)
                    if (!next.has(key)) next.insert(key, value);
            e_.set(page.number, std::move(next));
            kids.push_back(CosObject::makeReference(page.number, 0));
        }
        const long long count = static_cast<long long>(kids.size());
        e_.set(node, CosObject::makeDictionary({{"Type", name("Pages")}, {"Kids", CosObject::makeArray(std::move(kids))}, {"Count", integer(count)}}));
        e_.note("conformance.changed", *fault, QStringLiteral("pageTree %1").arg(count));
    }

    // Parts 2 and 3: a page with content and no `/Resources` of its own is given what it inherits -- or an empty
    // dictionary, where it inherits none -- since only its own are "explicitly associated" (ISO 19005-2 6.2.2).
    void pageResources()
    {
        std::optional<std::map<long long, std::map<std::string, CosObject>>> passed;
        for (const PageEntry& page : pages_) {
            const CosObject* dictionary = e_.current(page.number);
            if (dictionary == nullptr || !dictionary->isDictionary() || dictionary->has("Resources") || !dictionary->has("Contents")) continue;
            if (!passed) passed = inherited();
            CosObject resources = CosObject::makeDictionary({});
            if (const auto found = passed->find(page.number); found != passed->end())
                if (const auto value = found->second.find("Resources"); value != found->second.end()) resources = value->second;
            e_.set(page.number, with(*dictionary, "Resources", std::move(resources)));
            e_.note("conformance.added", page.number, QStringLiteral("resources"));
        }
    }

    // Parts 2 and 3 (ISO 19005-2 6.9): each optional content configuration named, uniquely; its `/AS` taken out; and
    // its `/Order`, where it has one, listing every group -- those missing added at its end.
    void optionalContent()
    {
        const CosObject* catalog = e_.current(root_);
        if (catalog == nullptr || !catalog->isDictionary() || !catalog->has("OCProperties")) return;
        std::set<std::string> used;
        int made = 0;
        const auto fixed = [&](const CosObject& config, long long object) -> std::optional<CosObject> {
            if (!config.isDictionary()) return std::nullopt;
            CosObject next = config;
            bool changed = false;
            const CosObject* written = e_.resolve(config.get("Name"));
            if (written == nullptr || !written->isString() || written->text().empty() || used.count(written->text()) != 0) {
                std::string chosen;
                do chosen = made++ == 0 ? std::string("Default") : "Configuration " + std::to_string(made);
                while (used.count(chosen) != 0);
                next = with(next, "Name", CosObject::makeString(chosen));
                used.insert(chosen);
                e_.note("conformance.added", object, QStringLiteral("optionalContent Name"));
                changed = true;
            } else {
                used.insert(written->text());
            }
            if (next.has("AS")) {
                next = without(next, {"AS"});
                e_.note("conformance.removed", object, QStringLiteral("optionalContent AS"));
                changed = true;
            }
            return changed ? std::optional<CosObject>(std::move(next)) : std::nullopt;
        };
        e_.edit(root_, "OCProperties", [&](const CosObject& properties) -> std::optional<CosObject> {
            if (!properties.isDictionary()) return properties;
            std::vector<CosObject> groups;
            if (const CosObject* list = e_.resolve(properties.get("OCGs")); list != nullptr && list->isArray()) groups = list->items();
            CosObject out = properties;
            const auto one = [&](const CosObject& value) -> std::optional<CosObject> {
                const CosObject* config = e_.resolve(value);
                if (config == nullptr) return std::nullopt;
                const long long object = value.isReference() ? value.reference().number : root_;
                std::optional<CosObject> next = fixed(*config, object);
                // The order: every group listed somewhere in it, those that are not appended.
                const CosObject& base = next ? *next : *config;
                if (const CosObject* order = e_.resolve(base.get("Order")); order != nullptr && order->isArray()) {
                    std::set<long long> listed;
                    std::vector<CosObject> pending{*order};
                    while (!pending.empty()) {
                        CosObject item = std::move(pending.back());
                        pending.pop_back();
                        if (item.isReference()) listed.insert(item.reference().number);
                        else if (item.isArray())
                            for (const CosObject& inner : item.items()) pending.push_back(inner);
                    }
                    std::vector<CosObject> items = order->items();
                    for (const CosObject& group : groups)
                        if (group.isReference() && listed.insert(group.reference().number).second) items.push_back(group);
                    if (items.size() != order->items().size()) {
                        next = with(base, "Order", CosObject::makeArray(std::move(items)));
                        e_.note("conformance.changed", object, QStringLiteral("optionalContent Order"));
                    }
                }
                if (!next) return std::nullopt;
                if (value.isReference()) {
                    e_.set(value.reference().number, std::move(*next));
                    return std::nullopt;
                }
                return next;
            };
            if (const CosObject* d = out.find("D")) {
                if (std::optional<CosObject> next = one(*d)) out = with(out, "D", std::move(*next));
            }
            if (const CosObject* configs = out.find("Configs")) {
                const CosObject* list = e_.resolve(*configs);
                if (list != nullptr && list->isArray()) {
                    std::vector<CosObject> items = list->items();
                    bool changed = false;
                    for (CosObject& item : items) {
                        if (std::optional<CosObject> next = one(item)) {
                            item = std::move(*next);
                            changed = true;
                        }
                    }
                    if (changed) {
                        if (configs->isReference()) e_.set(configs->reference().number, CosObject::makeArray(std::move(items)));
                        else out = with(out, "Configs", CosObject::makeArray(std::move(items)));
                    }
                }
            }
            return out;
        });
    }

    // --- Actions -------------------------------------------------------------------------------
    // An action value -- a dictionary, a reference to one, or an array of them -- with every action the target forbids
    // taken out of its `/Next` chain. Nothing: none is left.
    std::optional<CosObject> admitted(const CosObject& value, long long holder, int depth = 0)
    {
        if (depth > 32) return value;
        if (value.isArray()) {
            std::vector<CosObject> kept;
            for (const CosObject& item : value.items())
                if (auto one = admitted(item, holder, depth + 1)) kept.push_back(std::move(*one));
            if (kept.empty()) return std::nullopt;
            return CosObject::makeArray(std::move(kept));
        }
        const CosObject* action = e_.resolve(value);
        if (action == nullptr || !action->isDictionary()) return value;
        const std::string kind = action->get("S").isName() ? action->get("S").text() : std::string();
        const std::string named = action->get("N").isName() ? action->get("N").text() : std::string();
        std::optional<CosObject> next;
        if (const CosObject* chained = action->find("Next")) next = admitted(*chained, holder, depth + 1);
        if (!ConformanceChecker::actionAdmitted(kind, named, target_)) {
            e_.note("conformance.removed", value.isReference() ? value.reference().number : holder,
                    QStringLiteral("action %1").arg(text(kind == "Named" ? "Named " + named : kind)));
            return next;
        }
        if (const CosObject* chained = action->find("Next")) {
            const bool same = next && *next == *chained;
            if (!same) {
                CosObject changed = next ? with(*action, "Next", std::move(*next)) : without(*action, {"Next"});
                if (value.isReference()) {
                    e_.set(value.reference().number, std::move(changed));
                    return value;
                }
                return changed;
            }
        }
        return value;
    }

    // `holder`'s `key`, an action, as `admitted` leaves it.
    void sanitize(long long holder, const char* key)
    {
        const CosObject* owner = e_.current(holder);
        if (owner == nullptr || !owner->isDictionary()) return;
        const CosObject* value = owner->find(key);
        if (value == nullptr) return;
        std::optional<CosObject> next = admitted(*value, holder);
        owner = e_.current(holder);
        if (!next) e_.set(holder, without(*owner, {key}));
        else if (!(*next == *value)) e_.set(holder, with(*owner, key, std::move(*next)));
    }

    // Every trigger of `holder`'s `/AA`, as `admitted` leaves it -- or the whole `/AA` removed (`remove`).
    void triggers(long long holder, bool remove, const char* who)
    {
        const CosObject* owner = e_.current(holder);
        if (owner == nullptr || !owner->isDictionary() || !owner->has("AA")) return;
        if (remove) {
            e_.set(holder, without(*owner, {"AA"}));
            e_.note("conformance.removed", holder, QStringLiteral("additionalActions %1").arg(QLatin1String(who)));
            return;
        }
        e_.edit(holder, "AA", [this, holder](const CosObject& aa) -> std::optional<CosObject> {
            if (!aa.isDictionary()) return aa;
            std::vector<CosObject::Entry> kept;
            for (const CosObject::Entry& entry : aa.entries())
                if (auto one = admitted(entry.value, holder)) kept.push_back({entry.key, std::move(*one)});
            if (kept.empty()) return std::nullopt;
            return CosObject::makeDictionary(std::move(kept));
        });
    }

    void actions()
    {
        // The catalog: its open action, `/AA` (every part), and the JavaScript name tree.
        sanitize(root_, "OpenAction");
        triggers(root_, true, "Catalog");
        if (const CosObject* catalog = e_.current(root_); catalog != nullptr && catalog->isDictionary()) {
            const CosObject* names = e_.resolve(catalog->get("Names"));
            if (names != nullptr && names->isDictionary() && names->has("JavaScript")) {
                e_.edit(root_, "Names", [](const CosObject& value) -> std::optional<CosObject> { return without(value, {"JavaScript"}); });
                e_.note("conformance.removed", root_, QStringLiteral("javaScript"));
            }
        }
        // The outline's items.
        if (const CosObject* catalog = e_.current(root_); catalog != nullptr) {
            if (const CosObject* outlines = e_.resolve(catalog->get("Outlines")); outlines != nullptr && outlines->isDictionary()) {
                std::deque<std::pair<CosObject, int>> items{{outlines->get("First"), 0}};
                std::set<long long> visited;
                while (!items.empty()) {
                    auto [value, depth] = items.front();
                    items.pop_front();
                    if (!value.isReference() || depth > 64 || !visited.insert(value.reference().number).second) continue;
                    const long long number = value.reference().number;
                    sanitize(number, "A");
                    const CosObject* item = e_.current(number);
                    if (item == nullptr || !item->isDictionary()) continue;
                    items.emplace_back(item->get("First"), depth + 1);
                    items.emplace_back(item->get("Next"), depth);
                }
            }
        }
        // The fields: `/AA` off each (every part).
        if (const CosObject* catalog = e_.current(root_); catalog != nullptr) {
            if (const CosObject* form = e_.resolve(catalog->get("AcroForm")); form != nullptr && form->isDictionary()) {
                std::deque<std::pair<CosObject, int>> fields;
                if (const CosObject* list = e_.resolve(form->get("Fields")); list != nullptr && list->isArray())
                    for (const CosObject& item : list->items()) fields.emplace_back(item, 0);
                std::set<long long> visited;
                while (!fields.empty()) {
                    auto [value, depth] = fields.front();
                    fields.pop_front();
                    if (!value.isReference() || depth > 32 || !visited.insert(value.reference().number).second) continue;
                    const long long number = value.reference().number;
                    triggers(number, true, "Field");
                    sanitize(number, "A");
                    const CosObject* field = e_.current(number);
                    if (field == nullptr || !field->isDictionary()) continue;
                    if (const CosObject* kids = e_.resolve(field->get("Kids")); kids != nullptr && kids->isArray())
                        for (const CosObject& kid : kids->items()) fields.emplace_back(kid, depth + 1);
                }
            }
        }
        // The pages: `/AA` off in parts 2 and 3, each trigger read in part 1.
        for (const PageEntry& page : pages_) triggers(page.number, laterPart(target_), "Page");
    }

    // --- Annotations ---------------------------------------------------------------------------
    // An annotation whose `/Rect` has no width and no height.
    bool sizeless(const CosObject& annotation)
    {
        const CosObject* rect = e_.resolve(annotation.get("Rect"));
        if (rect == nullptr || !rect->isArray() || rect->items().size() != 4) return false;
        const auto n = [&](std::size_t i) { return e_.resolve(rect->items()[i]) != nullptr ? e_.resolve(rect->items()[i])->numberValue() : 0.0; };
        return n(0) == n(2) && n(1) == n(3);
    }

    // A field's `/FT`, read up its `/Parent`s, where it is inherited from; empty for none. The checker's reading.
    std::string fieldType(long long object)
    {
        const CosObject* at = e_.current(object);
        for (int depth = 0; at != nullptr && at->isDictionary() && depth < 32; ++depth) {
            const CosObject* type = e_.resolve(at->get("FT"));
            if (type != nullptr && type->isName()) return type->text();
            at = e_.resolve(at->get("Parent"));
        }
        return {};
    }

    // Stage 9 guide I-02: a widget's `/A` taken out whole -- an admitted action too, since no part lets a field act
    // (`removed widgetAction <S>`).
    void widgetAction(long long object)
    {
        const CosObject* widget = e_.current(object);
        if (widget == nullptr || !widget->isDictionary() || !widget->has("A")) return;
        const CosObject* action = e_.resolve(widget->get("A"));
        const std::string kind = action != nullptr && action->isDictionary() && action->get("S").isName() ? action->get("S").text() : std::string();
        e_.set(object, without(*widget, {"A"}));
        e_.note("conformance.removed", object,
                kind.empty() ? QStringLiteral("widgetAction") : QStringLiteral("widgetAction %1").arg(text(kind)));
    }

    // Stage 9 guide I-02: a button whose normal appearance is ONE stream -- a push button, as most writers make one --
    // given it as a set of one state, named by its `/AS` where that is a name and `/Off` where not, and `/AS` written to
    // choose it (`changed buttonAppearance <state>`). What a reader draws is the same stream: PDFium, given no `/AS`, draws
    // the state the field's value names and else `/Off`. A normal appearance that does not resolve is left for the check.
    void buttonStates(long long object)
    {
        if (fieldType(object) != "Btn") return;
        const CosObject* widget = e_.current(object);
        const CosObject* appearance = e_.resolve(widget->get("AP"));
        if (appearance == nullptr || !appearance->isDictionary()) return;
        const CosObject* normal = appearance->find("N");
        const CosObject* stream = normal != nullptr ? e_.resolve(*normal) : nullptr;
        if (stream == nullptr || !stream->isStream()) return;
        const CosObject* chosen = e_.resolve(widget->get("AS"));
        const bool named = chosen != nullptr && chosen->isName() && !chosen->text().empty();
        const std::string state = named ? chosen->text() : std::string("Off");
        const CosObject entry = *normal;
        // Every pointer into the widget is read above: an `/AP` written inside it replaces the widget itself.
        e_.edit(object, "AP", [&entry, &state](const CosObject& value) -> std::optional<CosObject> {
            return with(value, "N", CosObject::makeDictionary({{state, entry}}));
        });
        if (!named) e_.set(object, with(*e_.current(object), "AS", name(state.c_str())));
        e_.note("conformance.changed", object, QStringLiteral("buttonAppearance %1").arg(text(state)));
    }

    // Stage 9 guide I-02, parts 2 and 3 (ISO 19005-2 6.4.2): the form's `/XFA` and the catalog's `/NeedsRendering` taken
    // out (`removed xfa`, `removed needsRendering`). What is left is the AcroForm a reader without XFA shows -- for a
    // dynamic form, the page its writer put there for such a reader.
    void xfa()
    {
        if (const CosObject* catalog = e_.current(root_); catalog != nullptr && catalog->isDictionary()) {
            const CosObject* form = e_.resolve(catalog->get("AcroForm"));
            if (form != nullptr && form->isDictionary() && form->has("XFA")) {
                e_.edit(root_, "AcroForm", [](const CosObject& value) -> std::optional<CosObject> { return without(value, {"XFA"}); });
                e_.note("conformance.removed", root_, QStringLiteral("xfa"));
            }
        }
        if (const CosObject* catalog = e_.current(root_); catalog != nullptr && catalog->isDictionary() && catalog->has("NeedsRendering")) {
            e_.set(root_, without(*catalog, {"NeedsRendering"}));
            e_.note("conformance.removed", root_, QStringLiteral("needsRendering"));
        }
    }

    void annotations()
    {
        std::set<long long> widgetsWithout;   // widgets with no normal appearance, for `/NeedAppearances`
        bool anyWidget = false;
        for (const PageEntry& page : pages_) {
            const CosObject* dictionary = e_.current(page.number);
            if (dictionary == nullptr || !dictionary->isDictionary()) continue;
            const CosObject* list = e_.resolve(dictionary->get("Annots"));
            if (list == nullptr || !list->isArray()) continue;
            // Which annotations go: a subtype the part does not admit, or one shown nowhere -- and the pop-ups of those.
            std::set<long long> removed;
            std::vector<CosObject> items = list->items();
            for (const CosObject& item : items) {
                const CosObject* annotation = e_.resolve(item);
                if (annotation == nullptr || !annotation->isDictionary()) continue;
                const long long object = item.isReference() ? item.reference().number : page.number;
                const std::string subtype = annotation->get("Subtype").isName() ? annotation->get("Subtype").text() : std::string();
                if (!ConformanceChecker::annotationAdmitted(subtype, target_)) {
                    removed.insert(object);
                    e_.note("conformance.removed", object, QStringLiteral("annotation %1").arg(text(subtype)));
                    continue;
                }
                if (subtype == "Popup") continue;
                const long long flags = e_.resolve(annotation->get("F")) != nullptr ? e_.resolve(annotation->get("F"))->integerValue() : 0;
                const bool hidden = (flags & 2) != 0;
                const bool viewed = !hidden && (flags & 32) == 0;
                const bool printed = !hidden && (flags & 4) != 0;
                if (!viewed && !printed) {
                    removed.insert(object);
                    e_.note("conformance.removed", object, QStringLiteral("hidden %1").arg(text(subtype)));
                    continue;
                }
            }
            for (const CosObject& item : items) {
                const CosObject* annotation = e_.resolve(item);
                if (annotation == nullptr || !annotation->isDictionary() || !item.isReference()) continue;
                const CosObject& parent = annotation->get("Parent");
                if (isName(annotation->get("Subtype"), "Popup") && parent.isReference() && removed.count(parent.reference().number) != 0)
                    removed.insert(item.reference().number);
            }
            if (!removed.empty()) {
                std::vector<CosObject> kept;
                for (const CosObject& item : items)
                    if (!(item.isReference() && removed.count(item.reference().number) != 0)) kept.push_back(item);
                if (kept.size() == items.size()) {
                    // A DIRECT annotation that goes: its holder is the page; such an annotation is rare, and kept.
                } else {
                    e_.edit(page.number, "Annots", [&kept](const CosObject&) -> std::optional<CosObject> {
                        if (kept.empty()) return std::nullopt;
                        return CosObject::makeArray(kept);
                    });
                }
            }
            // What stays: its flags, its appearance's states, its actions.
            const CosObject* now = e_.resolve(e_.current(page.number)->get("Annots"));
            if (now == nullptr || !now->isArray()) continue;
            const std::vector<CosObject> remaining = now->items();
            for (const CosObject& item : remaining) {
                if (!item.isReference()) continue;
                const long long object = item.reference().number;
                const CosObject* annotation = e_.current(object);
                if (annotation == nullptr || !annotation->isDictionary()) continue;
                const std::string subtype = annotation->get("Subtype").isName() ? annotation->get("Subtype").text() : std::string();
                if (subtype != "Popup") {
                    const long long flags = e_.resolve(annotation->get("F")) != nullptr ? e_.resolve(annotation->get("F"))->integerValue() : 0;
                    long long next = (flags | 4) & ~(1LL | 2LL | 32LL);
                    if (laterPart(target_)) next &= ~256LL;
                    if (next != flags) {
                        e_.set(object, with(*annotation, "F", integer(next)));
                        e_.note("conformance.changed", object, QStringLiteral("flags %1 %2").arg(flags).arg(next));
                    }
                }
                annotation = e_.current(object);
                if (const CosObject* appearance = e_.resolve(annotation->get("AP")); appearance != nullptr && appearance->isDictionary()) {
                    std::vector<std::string> dropped;
                    for (const CosObject::Entry& entry : appearance->entries())
                        if (entry.key != "N") dropped.push_back(entry.key);
                    if (!dropped.empty()) {
                        e_.edit(object, "AP", [](const CosObject& value) -> std::optional<CosObject> {
                            CosObject out = CosObject::makeDictionary({});
                            if (const CosObject* normal = value.find("N")) out.insert("N", *normal);
                            return out;
                        });
                        for (const std::string& key : dropped)
                            e_.note("conformance.removed", object, QStringLiteral("appearance %1").arg(text(key)));
                    }
                }
                // A widget's `/A` goes whole, an admitted action too (Stage 9 guide I-02): no part lets a field act.
                if (subtype == "Widget" && !skipped("widgetAction")) widgetAction(object);
                // An annotation's actions are the action repair's (its seam takes these too).
                const bool acting = !skipped("actions");
                if (acting) sanitize(object, "A");
                if (subtype == "Widget") {
                    anyWidget = true;
                    if (acting) triggers(object, true, "Widget");
                    if (!skipped("buttonAppearance")) buttonStates(object);
                    const CosObject* appearance = e_.resolve(e_.current(object)->get("AP"));
                    if (appearance == nullptr || !appearance->isDictionary() || !appearance->has("N")) {
                        // Part 1 wants every widget's appearance, one of no size too (guide I-26: a signature's). It shows
                        // nothing, so an empty one changes nothing; a widget with a size and none stays for the check.
                        if (partOne(target_) && !skipped("fieldAppearance") && sizeless(*e_.current(object))) {
                            if (emptyForm_ < 0)
                                emptyForm_ = e_.add(CosObject::makeStream(std::vector<CosObject::Entry>{{"Type", name("XObject")}, {"Subtype", name("Form")},
                                                                                                        {"BBox", CosObject::makeArray({integer(0), integer(0), integer(0), integer(0)})}},
                                                                          cos::CosStreamData{}),
                                                    std::string());
                            e_.set(object, with(*e_.current(object), "AP", CosObject::makeDictionary({{"N", CosObject::makeReference(emptyForm_, 0)}})));
                            e_.note("conformance.added", object, QStringLiteral("appearance Widget"));
                        } else {
                            widgetsWithout.insert(object);
                        }
                    }
                } else if (acting) {
                    triggers(object, false, "Annotation");
                }
            }
        }
        // `/NeedAppearances` true: taken out where every widget has its appearance, so nothing changes how it shows.
        const CosObject* catalog = e_.current(root_);
        const CosObject* form = catalog != nullptr ? e_.resolve(catalog->get("AcroForm")) : nullptr;
        if (form != nullptr && form->isDictionary()) {
            const CosObject* need = e_.resolve(form->get("NeedAppearances"));
            if (need != nullptr && need->booleanValue() && widgetsWithout.empty()) {
                (void)anyWidget;
                e_.edit(root_, "AcroForm", [](const CosObject& value) -> std::optional<CosObject> { return without(value, {"NeedAppearances"}); });
                e_.note("conformance.changed", root_, QStringLiteral("needAppearances"));
            }
        }
    }

    // --- Attachments ---------------------------------------------------------------------------
    // Whether an embedded file claims PDF/A-1 or -2 itself (the checker's reading, ISO 19005-2 6.8).
    bool claimsPdfA(const CosObject& spec)
    {
        const CosObject* files = e_.resolve(spec.get("EF"));
        if (files == nullptr || !files->isDictionary()) return false;
        for (const char* key : {"UF", "F"}) {
            const CosObject* value = files->find(key);
            if (value == nullptr || !value->isReference()) continue;
            const std::optional<std::string> bytes = e_.decoded(value->reference().number);
            if (!bytes || bytes->rfind("%PDF-", 0) != 0) return false;
            auto opened = cos::openWithRepair(*bytes);
            if (!opened) return false;
            const MetadataOps::Reading inner = MetadataOps::read(opened.value().table);
            const std::optional<QString> part = inner.metadata.xmp.simpleProperty(kPdfaId, QStringLiteral("part"));
            return part && (*part == QLatin1String("1") || *part == QLatin1String("2"));
        }
        return false;
    }

    // A name tree's node as `keep` leaves its `/Names` pairs, its `/Kids` walked (each an object of its own, as ISO
    // 32000-1 7.9.6 has them). Nothing: unchanged. `seen` gets every value the leaves hold.
    template <typename Keep>
    std::optional<CosObject> nameTree(const CosObject& node, Keep keep, std::vector<CosObject>& seen, int depth)
    {
        if (depth > 32) return std::nullopt;
        const CosObject* value = e_.resolve(node);
        if (value == nullptr || !value->isDictionary()) return std::nullopt;
        std::optional<CosObject> out;
        if (const CosObject* names = e_.resolve(value->get("Names")); names != nullptr && names->isArray()) {
            std::vector<CosObject> kept;
            bool changed = false;
            for (std::size_t i = 0; i + 1 < names->items().size(); i += 2) {
                seen.push_back(names->items()[i + 1]);
                if (keep(names->items()[i + 1])) {
                    kept.push_back(names->items()[i]);
                    kept.push_back(names->items()[i + 1]);
                } else {
                    changed = true;
                }
            }
            if (changed) out = with(*value, "Names", CosObject::makeArray(std::move(kept)));
        }
        if (const CosObject* kids = e_.resolve(value->get("Kids")); kids != nullptr && kids->isArray()) {
            const std::vector<CosObject> list = kids->items();
            for (const CosObject& kid : list) {
                if (!kid.isReference()) continue;
                if (std::optional<CosObject> next = nameTree(kid, keep, seen, depth + 1)) e_.set(kid.reference().number, std::move(*next));
            }
        }
        if (out && node.isReference()) {
            e_.set(node.reference().number, std::move(*out));
            return std::nullopt;
        }
        return out;
    }

    // The holders of `/AF`: the catalog and every page.
    std::vector<long long> afHolders() const
    {
        std::vector<long long> all{root_};
        for (const PageEntry& page : pages_) all.push_back(page.number);
        return all;
    }

    // The embedded-file tree, walked with `keep`; its new value written where it lives.
    template <typename Keep>
    std::vector<CosObject> embeddedFiles(Keep keep)
    {
        std::vector<CosObject> seen;
        const CosObject* catalog = e_.current(root_);
        const CosObject* names = catalog != nullptr ? e_.resolve(catalog->get("Names")) : nullptr;
        if (names == nullptr || !names->isDictionary() || !names->has("EmbeddedFiles")) return seen;
        const CosObject node = names->get("EmbeddedFiles");
        if (std::optional<CosObject> next = nameTree(node, keep, seen, 0)) {
            e_.edit(root_, "Names", [&next](const CosObject& value) -> std::optional<CosObject> { return with(value, "EmbeddedFiles", *next); });
        }
        return seen;
    }

    void attachments()
    {
        const CosObject* catalog = e_.current(root_);
        if (catalog == nullptr || !catalog->isDictionary()) return;
        if (partOne(target_)) {
            const CosObject* names = e_.resolve(catalog->get("Names"));
            if (names != nullptr && names->isDictionary() && names->has("EmbeddedFiles")) {
                e_.edit(root_, "Names", [](const CosObject& value) -> std::optional<CosObject> { return without(value, {"EmbeddedFiles"}); });
                e_.note("conformance.removed", root_, QStringLiteral("attachment"));
            }
            for (const long long holder : afHolders()) {
                const CosObject* value = e_.current(holder);
                if (value != nullptr && value->isDictionary() && value->has("AF")) {
                    e_.set(holder, without(*value, {"AF"}));
                    e_.note("conformance.removed", holder, QStringLiteral("attachment"));
                }
            }
            return;   // a FileAttachment annotation is a subtype part 1 does not admit: `annotations` took it out
        }
        if (target_ == ConformanceTarget::PdfA2b) {
            // Those that do not claim PDF/A themselves, out of the tree, every `/AF` and every FileAttachment annotation.
            std::set<long long> dropped;
            const auto keep = [this, &dropped](const CosObject& spec) {
                const CosObject* value = e_.resolve(spec);
                if (value == nullptr || !value->isDictionary() || !value->has("EF") || claimsPdfA(*value)) return true;
                if (spec.isReference() && dropped.insert(spec.reference().number).second)
                    e_.note("conformance.removed", spec.reference().number, QStringLiteral("attachment"));
                return false;
            };
            embeddedFiles(keep);
            for (const long long holder : afHolders()) {
                const CosObject* value = e_.current(holder);
                const CosObject* af = value != nullptr ? e_.resolve(value->get("AF")) : nullptr;
                if (af == nullptr || !af->isArray()) continue;
                std::vector<CosObject> kept;
                for (const CosObject& item : af->items())
                    if (keep(item)) kept.push_back(item);
                if (kept.size() == af->items().size()) continue;
                e_.edit(holder, "AF", [&kept](const CosObject&) -> std::optional<CosObject> {
                    if (kept.empty()) return std::nullopt;
                    return CosObject::makeArray(kept);
                });
            }
            for (const PageEntry& page : pages_) {
                const CosObject* dictionary = e_.current(page.number);
                const CosObject* list = dictionary != nullptr ? e_.resolve(dictionary->get("Annots")) : nullptr;
                if (list == nullptr || !list->isArray()) continue;
                std::vector<CosObject> kept;
                bool changed = false;
                for (const CosObject& item : list->items()) {
                    const CosObject* annotation = e_.resolve(item);
                    if (annotation != nullptr && isName(annotation->get("Subtype"), "FileAttachment")) {
                        const CosObject* spec = e_.resolve(annotation->get("FS"));
                        if (spec != nullptr && spec->isDictionary() && spec->has("EF") && !claimsPdfA(*spec)) {
                            changed = true;
                            e_.note("conformance.removed", item.isReference() ? item.reference().number : page.number,
                                    QStringLiteral("annotation FileAttachment"));
                            continue;
                        }
                    }
                    kept.push_back(item);
                }
                if (changed)
                    e_.edit(page.number, "Annots", [&kept](const CosObject&) -> std::optional<CosObject> {
                        if (kept.empty()) return std::nullopt;
                        return CosObject::makeArray(kept);
                    });
            }
            return;
        }
        // Part 3: each file named and related wherever it is held -- the tree, an `/AF`, a FileAttachment annotation --
        // and the tree's listed in the catalog's `/AF`.
        const std::vector<CosObject> tree = embeddedFiles([](const CosObject&) { return true; });
        const auto related = [this](const CosObject& spec) -> std::optional<CosObject> {
            const CosObject* value = e_.resolve(spec);
            if (value == nullptr || !value->isDictionary() || !value->has("EF")) return std::nullopt;
            CosObject next = *value;
            bool changed = false;
            if (!next.get("AFRelationship").isName()) {
                next = with(next, "AFRelationship", name("Unspecified"));
                changed = true;
            }
            if (!next.has("F") && next.get("UF").isString()) {
                next = with(next, "F", next.get("UF"));
                changed = true;
            }
            if (!next.has("UF") && next.get("F").isString()) {
                next = with(next, "UF", next.get("F"));
                changed = true;
            }
            if (const CosObject* files = e_.resolve(next.get("EF")); files != nullptr && files->isDictionary()) {
                for (const char* key : {"UF", "F"}) {
                    const CosObject* stream = files->find(key);
                    if (stream == nullptr || !stream->isReference()) continue;
                    const CosObject* data = e_.current(stream->reference().number);
                    if (data != nullptr && data->isStream() && !data->get("Subtype").isName()) {
                        e_.set(stream->reference().number, with(*data, "Subtype", CosObject::makeName("application/octet-stream")));
                        e_.note("conformance.changed", stream->reference().number, QStringLiteral("relationship Subtype"));
                    }
                }
            }
            if (!changed) return std::nullopt;
            return next;
        };
        std::set<long long> fixed;
        const auto fix = [&](const CosObject& spec, long long holder) {
            if (spec.isReference()) {
                if (!fixed.insert(spec.reference().number).second) return;
                if (std::optional<CosObject> next = related(spec)) {
                    e_.set(spec.reference().number, std::move(*next));
                    e_.note("conformance.changed", spec.reference().number, QStringLiteral("relationship"));
                }
            }
            // A direct specification in an `/AF` array is left as it is, and the check reports it if it lacks anything.
            (void)holder;
        };
        for (const CosObject& spec : tree) fix(spec, root_);
        for (const long long holder : afHolders()) {
            const CosObject* value = e_.current(holder);
            const CosObject* af = value != nullptr ? e_.resolve(value->get("AF")) : nullptr;
            if (af != nullptr && af->isArray())
                for (const CosObject& item : std::vector<CosObject>(af->items())) fix(item, holder);
        }
        // A FileAttachment annotation's file, ASSOCIATED with the document too (guide I-26: ISO 19005-3 6.8 wants every
        // embedded file listed by an `/AF` array, and the annotation's `/FS` is none) -- one written inside the annotation
        // made an object of its own first, so an array can name it.
        std::vector<CosObject> annotated;
        for (const PageEntry& page : pages_) {
            const CosObject* dictionary = e_.current(page.number);
            const CosObject* list = dictionary != nullptr ? e_.resolve(dictionary->get("Annots")) : nullptr;
            if (list == nullptr || !list->isArray()) continue;
            for (const CosObject& item : std::vector<CosObject>(list->items())) {
                if (!item.isReference()) continue;
                const CosObject* annotation = e_.current(item.reference().number);
                if (annotation == nullptr || !isName(annotation->get("Subtype"), "FileAttachment")) continue;
                const CosObject spec = annotation->get("FS");
                if (spec.isReference()) {
                    fix(spec, item.reference().number);
                    if (const CosObject* value = e_.current(spec.reference().number); value != nullptr && value->isDictionary() && value->has("EF"))
                        annotated.push_back(spec);
                } else if (spec.isDictionary() && spec.has("EF")) {
                    const long long made = e_.add(related(spec).value_or(spec));
                    e_.set(item.reference().number, with(*annotation, "FS", CosObject::makeReference(made, 0)));
                    e_.note("conformance.changed", item.reference().number, QStringLiteral("relationship FS"));
                    annotated.push_back(CosObject::makeReference(made, 0));
                }
            }
        }
        std::set<long long> listed;
        for (const long long holder : afHolders()) {
            const CosObject* value = e_.current(holder);
            if (const CosObject* af = value != nullptr ? e_.resolve(value->get("AF")) : nullptr; af != nullptr && af->isArray())
                for (const CosObject& item : af->items())
                    if (item.isReference()) listed.insert(item.reference().number);
        }
        std::vector<CosObject> added;
        for (const std::vector<CosObject>* specs : std::initializer_list<const std::vector<CosObject>*>{&tree, &annotated})
            for (const CosObject& spec : *specs)
                if (spec.isReference() && listed.insert(spec.reference().number).second) added.push_back(spec);
        if (!added.empty()) {
            const CosObject* now = e_.current(root_);
            std::vector<CosObject> af;
            if (const CosObject* existing = e_.resolve(now->get("AF")); existing != nullptr && existing->isArray()) af = existing->items();
            af.insert(af.end(), added.begin(), added.end());
            e_.set(root_, with(*e_.current(root_), "AF", CosObject::makeArray(std::move(af))));
            e_.note("conformance.changed", root_, QStringLiteral("relationship AF"));
        }
    }

    // --- Images --------------------------------------------------------------------------------
    void images()
    {
        for (const long long number : cos::FullWriter::reachable(e_.table())) {
            const CosObject* value = e_.current(number);
            if (value == nullptr || !value->isStream() || !isName(value->get("Subtype"), "Image")) continue;
            CosObject next = *value;
            bool changed = false;
            if (const CosObject* interpolate = e_.resolve(value->get("Interpolate")); interpolate != nullptr && interpolate->booleanValue()) {
                next = without(next, {"Interpolate"});
                e_.note("conformance.changed", number, QStringLiteral("interpolate"));
                changed = true;
            }
            if (value->has("Alternates")) {
                next = without(next, {"Alternates"});
                e_.note("conformance.removed", number, QStringLiteral("alternates"));
                changed = true;
            }
            if (changed) e_.set(number, std::move(next));
        }
    }

    // --- A subset Type 1 font's /CharSet (guide I-47) ------------------------------------------------
    // Written as its program's glyphs, `.notdef` aside, where the part asks for it or the one there is wrong: what part 1
    // and parts 2 and 3 both accept. A program that does not read: in parts 2 and 3 the list is taken out -- it is not
    // asked for; in part 1 it is left, and the check says so.
    void charSets()
    {
        for (const long long number : cos::FullWriter::reachable(e_.table())) {
            const CosObject* value = e_.current(number);
            if (value == nullptr || !value->isDictionary() || !isName(value->get("Type"), "FontDescriptor")) continue;
            // Through a reference too, as pdfTeX writes an included figure's names (guide I-50).
            const CosObject* named = e_.resolve(value->get("FontName"));
            const std::string fontName = named != nullptr && named->isName() ? named->text() : std::string();
            if (!ConformanceChecker::subsetName(fontName)) continue;
            bool type1 = true;
            long long program = -1;
            if (const CosObject* one = value->find("FontFile"); one != nullptr && one->isReference()) {
                program = one->reference().number;
            } else if (const CosObject* three = value->find("FontFile3"); three != nullptr && three->isReference()) {
                const CosObject* stream = e_.current(three->reference().number);
                if (stream == nullptr || !isName(stream->get("Subtype"), "Type1C")) continue;
                type1 = false;
                program = three->reference().number;
            } else {
                continue;
            }
            std::optional<std::set<std::string>> names;
            if (auto fetched = e_.table().fetch(program); fetched && fetched.value().object.isStream()) {
                if (auto bytes = cos::decodeStream(fetched.value().object, e_.table().sourceOf(program)))
                    names = programGlyphNames(std::string_view(reinterpret_cast<const char*>(bytes.value().data()), bytes.value().size()), type1);
            }
            const CosObject* written = e_.resolve(value->get("CharSet"));
            std::optional<std::set<std::string>> listed;
            if (written != nullptr && written->isString()) listed = ConformanceChecker::charSetNames(written->text());
            const QString font = QString::fromStdString(fontName);
            if (!names) {
                if (listed && !partOne(target_)) {
                    e_.set(number, without(*value, {"CharSet"}));
                    e_.note("conformance.removed", number, QStringLiteral("CharSet %1").arg(font));
                }
                continue;
            }
            const bool wrong = partOne(target_) ? (!listed || !std::includes(listed->begin(), listed->end(), names->begin(), names->end()))
                                                : (listed && *listed != *names);
            if (!wrong) continue;
            std::string charSet;
            for (const std::string& name : *names) charSet += "/" + name;
            e_.set(number, with(*value, "CharSet", CosObject::makeString(charSet)));
            e_.note("conformance.changed", number, QStringLiteral("CharSet %1").arg(font));
        }
    }

    // --- A page's own group, alone ------------------------------------------------------------
    void pageGroups()
    {
        auto contents = ContentWalker::document(e_.table());
        if (!contents) return;
        for (const auto& [index, use] : contents.value().pages) {
            if (use.transparency != PageGrouped) continue;
            const CosObject* page = e_.current(use.object);
            if (page == nullptr || !page->isDictionary() || !page->has("Group")) continue;
            e_.set(use.object, without(*page, {"Group"}));
            e_.note("conformance.removed", use.object, QStringLiteral("pageGroup"));
        }
    }

    // --- The output intent ---------------------------------------------------------------------
    void intent()
    {
        const CosObject* catalog = e_.current(root_);
        if (catalog == nullptr || !catalog->isDictionary()) return;
        std::vector<CosObject> list;
        if (const CosObject* intents = e_.resolve(catalog->get("OutputIntents")); intents != nullptr && intents->isArray()) list = intents->items();
        long long shared = -1;
        for (const CosObject& item : list) {
            const CosObject* intent = e_.resolve(item);
            if (intent == nullptr || !intent->isDictionary()) continue;
            const CosObject* profile = intent->find("DestOutputProfile");
            const bool hasProfile = profile != nullptr && profile->isReference();
            if (isName(intent->get("S"), "GTS_PDFA1") && hasProfile) return;   // the document's own
            if (hasProfile && shared < 0) shared = profile->reference().number;
        }
        long long profile = shared;
        QString how = QStringLiteral("intent shared");
        if (profile < 0) {
            const std::string bytes(reinterpret_cast<const char*>(kSrgb), sizeof(kSrgb));
            profile = e_.add(CosObject::makeStream(std::vector<CosObject::Entry>{{"N", integer(3)}}, cos::CosStreamData{}), bytes);
            how = QStringLiteral("intent sRGB");
        }
        const long long intent = e_.add(CosObject::makeDictionary(
            {{"Type", name("OutputIntent")}, {"S", name("GTS_PDFA1")},
             {"OutputConditionIdentifier", CosObject::makeString(shared >= 0 ? "Custom" : "sRGB IEC61966-2.1")},
             {"Info", CosObject::makeString(shared >= 0 ? "Custom" : "sRGB IEC61966-2.1")},
             {"DestOutputProfile", CosObject::makeReference(profile, 0)}}));
        list.push_back(CosObject::makeReference(intent, 0));
        e_.set(root_, with(*e_.current(root_), "OutputIntents", CosObject::makeArray(std::move(list))));
        e_.note("conformance.added", intent, how);
    }

    // --- PDF/X ---------------------------------------------------------------------------------
    // A page's effective crop box (its media box where it has none), through its `/Parent` chain.
    std::optional<CosObject> effectiveBox(const PageEntry& page)
    {
        if (page.cropBox) {
            const auto& b = *page.cropBox;
            return CosObject::makeArray({CosObject::makeReal(b[0]), CosObject::makeReal(b[1]), CosObject::makeReal(b[2]), CosObject::makeReal(b[3])});
        }
        if (page.mediaBox) {
            const auto& b = *page.mediaBox;
            return CosObject::makeArray({CosObject::makeReal(b[0]), CosObject::makeReal(b[1]), CosObject::makeReal(b[2]), CosObject::makeReal(b[3])});
        }
        return std::nullopt;
    }

    void trimBoxes()
    {
        for (const PageEntry& page : pages_) {
            const CosObject* dictionary = e_.current(page.number);
            if (dictionary == nullptr || !dictionary->isDictionary() || dictionary->has("TrimBox") || dictionary->has("ArtBox")) continue;
            std::optional<CosObject> box = effectiveBox(page);
            if (!box) continue;
            e_.set(page.number, with(*dictionary, "TrimBox", std::move(*box)));
            e_.note("conformance.added", page.number, QStringLiteral("trimBox"));
        }
    }

    // The Info dictionary, made where there is none.
    long long infoObject()
    {
        const CosObject& info = e_.table().trailer().get("Info");
        if (info.isReference()) {
            const CosObject* value = e_.current(info.reference().number);
            if (value != nullptr && value->isDictionary()) return info.reference().number;
        }
        if (infoMade_ < 0) {
            infoMade_ = e_.add(CosObject::makeDictionary({}));
            e_.delta().setInfo(infoMade_);
        }
        return infoMade_;
    }

    // The claims a packet and an Info dictionary can make, each taken out.
    static std::vector<std::pair<QString, QString>> claimProperties()
    {
        return {{kPdfaId, QStringLiteral("part")}, {kPdfaId, QStringLiteral("conformance")}, {kPdfaId, QStringLiteral("amd")},
                {kPdfaId, QStringLiteral("rev")}, {kPdfxId, QStringLiteral("GTS_PDFXVersion")}, {kPdfxId, QStringLiteral("GTS_PDFXConformance")}};
    }

    void unclaimInfo()
    {
        const CosObject& named = e_.table().trailer().get("Info");
        const long long info = named.isReference() ? named.reference().number : infoMade_;
        if (info < 0) return;
        const CosObject* value = e_.current(info);
        if (value == nullptr || !value->isDictionary()) return;
        for (const char* key : {"GTS_PDFXVersion", "GTS_PDFXConformance"}) {
            value = e_.current(info);
            if (!value->has(key)) continue;
            e_.set(info, without(*value, {std::string_view(key)}));
            e_.note("conformance.removed", info, QStringLiteral("claim %1").arg(QLatin1String(key)));
        }
    }

    // A packet's claims taken out, where no other repair writes the packet (X-1a). A claim in a form the span edit will
    // not take out (`withoutSimpleProperties` refuses) is not left behind: the packet is written new from the Info
    // dictionary instead, what it held beside lost, and said (`changed metadata replaced`).
    core::Status unclaimPacket()
    {
        const MetadataOps::Reading reading = MetadataOps::read(e_.table());
        const core::XmpPacket& packet = reading.metadata.xmp;
        if (reading.packetNumber < 0 || !packet.isParsed()) return core::Status{};
        auto bytes = packet.withoutSimpleProperties(claimProperties());
        QByteArray written;
        if (bytes) {
            if (bytes.value() == packet.bytes()) return core::Status{};
            written = std::move(bytes).value();
            e_.note("conformance.removed", reading.packetNumber, QStringLiteral("claim metadata"));
        } else {
            written = withFields(core::XmpPacket::fresh({}).valueOr(QByteArray()), valuesOf(reading.metadata));
            e_.note("conformance.changed", reading.packetNumber, QStringLiteral("metadata replaced"));
        }
        e_.set(reading.packetNumber,
               CosObject::makeStream(std::vector<CosObject::Entry>{{"Type", name("Metadata")}, {"Subtype", name("XML")}}, cos::CosStreamData{}),
               std::string(written.constData(), static_cast<std::size_t>(written.size())));
        return core::Status{};
    }

    // The Info dictionary's eight fields as the packet's values, the dates written as XMP writes them.
    static std::vector<std::pair<core::XmpField, QString>> valuesOf(const core::Metadata& info)
    {
        std::vector<std::pair<core::XmpField, QString>> values;
        for (int f = 0; f < core::Metadata::kFieldCount; ++f) {
            const auto field = static_cast<core::Metadata::Field>(f);
            QString value = info.info(field);
            if (value.isEmpty()) continue;
            if (field == core::Metadata::Field::Created || field == core::Metadata::Field::Modified) {
                const std::optional<QDateTime> when = core::Metadata::parseDate(value);
                if (!when) continue;
                value = core::Metadata::xmpDate(*when);
            }
            values.emplace_back(core::Metadata::xmpField(field), value);
        }
        return values;
    }

    // `bytes` with each of `values` written, ONE AT A TIME: a value a packet cannot hold (a control character in a title)
    // is left out and said (`notRepaired`), and the check then reports the disagreement -- the copy is not refused for it.
    QByteArray withFields(QByteArray bytes, const std::vector<std::pair<core::XmpField, QString>>& values)
    {
        for (const auto& value : values) {
            auto next = core::XmpPacket::parse(bytes).withValues({value});
            if (next) {
                bytes = std::move(next).value();
            } else {
                e_.note("conformance.notRepaired", -1, QStringLiteral("metadata %1").arg(core::XmpPacket::localNameOf(value.first)));
            }
        }
        return bytes;
    }

    void trappedInfo()
    {
        const long long info = infoObject();
        const CosObject* value = e_.current(info);
        const CosObject& trapped = value->get("Trapped");
        if (isName(trapped, "True") || isName(trapped, "False")) return;
        e_.set(info, with(*value, "Trapped", name("False")));
        e_.note("conformance.added", info, QStringLiteral("trapped False"));
    }

    // Guide I-44: what the packet says of PDF/UA (the header) -- described, or taken out where a page was drawn as a picture.
    void pdfUa(QByteArray& written, long long packetNumber, const std::vector<std::pair<core::XmpField, QString>>& values)
    {
        const core::XmpPacket now = core::XmpPacket::parse(written);
        std::vector<std::pair<QString, QString>> said;
        for (const auto& property : now.properties())
            if (property.first == kPdfUaId) said.push_back(property);
        if (said.empty()) return;
        if (pagesDrawn_) {
            auto without = now.withoutSimpleProperties(said);
            // In a form the span edit will not take out: the packet written new, as for any other claim (`unclaimPacket`).
            written = without ? std::move(without).value() : withFields(core::XmpPacket::fresh({}).valueOr(QByteArray()), values);
            e_.note("conformance.removed", packetNumber, QStringLiteral("claim PDF/UA"));
            return;
        }
        const std::vector<QString> described = now.describedNamespaces();
        if (skipped("pdfUa") || std::find(described.begin(), described.end(), kPdfUaId) != described.end()) return;
        core::XmpPacket::SchemaDescription schema{QStringLiteral("PDF/UA identification schema"), kPdfUaId, QStringLiteral("pdfuaid"), {}};
        for (const auto& [ns, local] : said) {
            const bool number = local == QLatin1String("part") || local == QLatin1String("rev");
            const bool text = local == QLatin1String("amd") || local == QLatin1String("corr");
            if (!number && !text) return;   // no property of ISO 14289's: left for the check
            // Of the type it will be described as: a simple value (one the span edit could take out), and a number a number.
            if (!now.withoutSimpleProperties({{ns, local}})) return;
            const QString value = now.simpleProperty(ns, local).value_or(QString());
            if (number && (value.isEmpty() || !std::all_of(value.begin(), value.end(), [](QChar c) { return c >= QLatin1Char('0') && c <= QLatin1Char('9'); })))
                return;
            const QString words = local == QLatin1String("part") ? QStringLiteral("The part of ISO 14289 the document conforms to")
                                  : local == QLatin1String("rev") ? QStringLiteral("The year of the revision of ISO 14289")
                                  : local == QLatin1String("amd") ? QStringLiteral("The amendment of ISO 14289")
                                                                  : QStringLiteral("The corrigendum of ISO 14289");
            schema.properties.push_back({local, number ? QStringLiteral("Integer") : QStringLiteral("Text"), QStringLiteral("internal"), words});
        }
        auto more = now.withSchemaDescribed(schema);
        if (!more) return;   // left for the check
        written = std::move(more).value();
        e_.note("conformance.added", packetNumber, QStringLiteral("metadata PDF/UA description"));
    }

    // --- Metadata ------------------------------------------------------------------------------
    // Never refuses the copy: what cannot be written is left for the check to report.
    core::Status metadata()
    {
        // The packet and the Info dictionary as the table reads them; an Info date that is no date can agree with
        // nothing, and is taken out.
        const MetadataOps::Reading reading = MetadataOps::read(e_.table());
        core::Metadata info = reading.metadata;
        const long long infoNumber = reading.infoNumber >= 0 ? reading.infoNumber : infoMade_;
        for (const core::Metadata::Field field : {core::Metadata::Field::Created, core::Metadata::Field::Modified}) {
            const QString value = info.info(field);
            if (value.isEmpty() || core::Metadata::parseDate(value)) continue;
            info.setInfo(field, QString());
            if (infoNumber >= 0) {
                const CosObject* dictionary = e_.current(infoNumber);
                if (dictionary != nullptr && dictionary->isDictionary()) {
                    e_.set(infoNumber, without(*dictionary, {std::string_view(core::Metadata::infoKey(field))}));
                    e_.note("conformance.changed", infoNumber, QStringLiteral("date %1").arg(QLatin1String(core::Metadata::infoKey(field))));
                }
            }
        }
        // Guide I-46: an Info entry that is there and empty -- `hyperref` writes four -- has no counterpart, which part 1
        // asks for; it says nothing, and goes.
        if (partOne(target_) && infoNumber >= 0 && !skipped("emptyInfo")) {
            for (int f = 0; f < core::Metadata::kFieldCount; ++f) {
                const auto field = static_cast<core::Metadata::Field>(f);
                if (!info.info(field).isEmpty()) continue;
                const CosObject* dictionary = e_.current(infoNumber);
                if (dictionary == nullptr || !dictionary->isDictionary()) break;
                const char* key = core::Metadata::infoKey(field);
                const CosObject* entry = e_.resolve(dictionary->get(key));
                if (entry == nullptr || entry->isNull()) continue;
                e_.set(infoNumber, without(*dictionary, {std::string_view(key)}));
                e_.note("conformance.removed", infoNumber, QStringLiteral("empty %1").arg(QLatin1String(key)));
            }
        }
        const std::vector<std::pair<core::XmpField, QString>> values = valuesOf(info);
        const core::XmpPacket& packet = reading.metadata.xmp;
        QByteArray written = withFields(packet.isParsed() ? packet.bytes() : core::XmpPacket::fresh({}).valueOr(QByteArray()), values);
        {
            auto unclaimed = core::XmpPacket::parse(written).withoutSimpleProperties(claimProperties());
            if (unclaimed) {
                if (unclaimed.value() != written) e_.note("conformance.removed", reading.packetNumber, QStringLiteral("claim metadata"));
                written = std::move(unclaimed).value();
            } else {
                // A claim the span edit will not take out: the packet written new (`unclaimPacket` says why).
                written = withFields(core::XmpPacket::fresh({}).valueOr(QByteArray()), values);
                e_.note("conformance.changed", reading.packetNumber, QStringLiteral("metadata replaced"));
            }
        }
        // Guide I-26: a property of a predefined schema that the schema does not define -- `pdf:Trapped`, which X-4 asks
        // for and no PDF/A part's Adobe PDF schema has -- taken out, unless an extension schema in the packet describes
        // its namespace. One of a schema neither predefined nor described is kept, and the check says so (`xmpSchema`).
        if (core::isPdfA(target_) && !skipped("xmpProperties")) {
            const core::XmpPacket now = core::XmpPacket::parse(written);
            const std::vector<QString> described = now.describedNamespaces();
            std::vector<std::pair<QString, QString>> foreign;
            for (const auto& [ns, local] : now.properties()) {
                if (std::find(described.begin(), described.end(), ns) != described.end()) continue;
                if (ConformanceChecker::xmpSchemaPredefined(ns) && !ConformanceChecker::xmpPropertyAdmitted(ns, local, target_))
                    foreign.emplace_back(ns, local);
            }
            if (!foreign.empty()) {
                auto fewer = now.withoutSimpleProperties(foreign);
                if (fewer) {
                    written = std::move(fewer).value();
                    for (const auto& [ns, local] : foreign)
                        e_.note("conformance.removed", reading.packetNumber, QStringLiteral("metadata %1").arg(local));
                } else {
                    e_.note("conformance.notRepaired", reading.packetNumber, QStringLiteral("xmpSchema"));
                }
            }
        }
        // Guide I-45: a predefined property written as plain text where its schema asks for a list -- Canva's `dc:language` --
        // written as that list of one. Any other value not as its schema has it is kept, and the check says so.
        if (core::isPdfA(target_) && !skipped("xmpValues")) {
            const core::XmpPacket stated = core::XmpPacket::parse(written);
            const std::vector<QString> described = stated.describedNamespaces();
            for (const core::XmpPacket::PropertyValue& value : stated.propertyValues()) {
                if (std::find(described.begin(), described.end(), value.namespaceUri) != described.end()) continue;
                const auto form = ConformanceChecker::xmpPropertyForm(value.namespaceUri, value.localName);
                if (!form || value.form != core::XmpPacket::ValueForm::Simple || *form == value.form) continue;
                core::XmpPacket::PropertyValue listed = value;
                listed.form = *form;
                if (!ConformanceChecker::xmpValueFits(listed)) continue;
                const QString prefix = value.namespaceUri.contains(QLatin1String("purl.org")) ? QStringLiteral("dc")
                                       : value.namespaceUri.contains(QLatin1String("/rights/")) ? QStringLiteral("xmpRights")
                                       : value.namespaceUri.contains(QLatin1String("/mm/")) ? QStringLiteral("xmpMM") : QStringLiteral("xmp");
                auto next = core::XmpPacket::parse(written).withSimpleAsList(value.namespaceUri, prefix, value.localName, *form);
                if (!next) continue;
                written = std::move(next).value();
                e_.note("conformance.changed", reading.packetNumber, QStringLiteral("metadata %1").arg(value.localName));
            }
        }
        if (core::isPdfA(target_)) pdfUa(written, reading.packetNumber, values);
        if (target_ == ConformanceTarget::PdfX4 && !skipped("xmpIdentifiers")) {
            const core::XmpPacket now = core::XmpPacket::parse(written);
            // A document's identity: the trailer's first `/ID` element, as a UUID's digits -- the same document, the same id.
            const CosObject& id = e_.table().trailer().get("ID");
            const std::string seed = id.isArray() && !id.items().empty() && id.items()[0].isString() ? id.items()[0].text() : std::string("RawPage");
            const QByteArray hash = QCryptographicHash::hash(QByteArray(seed.data(), static_cast<qsizetype>(seed.size())), QCryptographicHash::Sha256).toHex();
            const QString uuid = QStringLiteral("uuid:%1-%2-%3-%4-%5").arg(QLatin1String(hash.mid(0, 8)), QLatin1String(hash.mid(8, 4)),
                                                                          QLatin1String(hash.mid(12, 4)), QLatin1String(hash.mid(16, 4)),
                                                                          QLatin1String(hash.mid(20, 12)));
            std::vector<core::XmpPacket::SimpleProperty> extra;
            if (!now.simpleProperty(kXmpMM, QStringLiteral("DocumentID"))) extra.push_back({kXmpMM, QStringLiteral("xmpMM"), QStringLiteral("DocumentID"), uuid});
            if (!now.simpleProperty(kXmpMM, QStringLiteral("VersionID"))) extra.push_back({kXmpMM, QStringLiteral("xmpMM"), QStringLiteral("VersionID"), QStringLiteral("1")});
            if (!now.simpleProperty(kXmpMM, QStringLiteral("RenditionClass")))
                extra.push_back({kXmpMM, QStringLiteral("xmpMM"), QStringLiteral("RenditionClass"), QStringLiteral("default")});
            const QString trapped = now.simpleProperty(kPdf, QStringLiteral("Trapped")).value_or(QString());
            if (trapped != QLatin1String("True") && trapped != QLatin1String("False") && !skipped("trapped"))
                extra.push_back({kPdf, QStringLiteral("pdf"), QStringLiteral("Trapped"), QStringLiteral("False")});
            if (!extra.empty()) {
                auto more = now.withSimpleProperties(extra);
                if (more) written = std::move(more).value();
                else e_.note("conformance.notRepaired", reading.packetNumber, QStringLiteral("xmpIdentifiers"));
            }
        }
        // Written UNFILTERED, whether or not it changed (ISO 19005-1 6.7.2).
        const std::string data(written.constData(), static_cast<std::size_t>(written.size()));
        CosObject stream = CosObject::makeStream(std::vector<CosObject::Entry>{{"Type", name("Metadata")}, {"Subtype", name("XML")}},
                                                 cos::CosStreamData{});
        if (reading.packetNumber >= 0 && packet.isParsed()) {
            e_.set(reading.packetNumber, std::move(stream), data);
            if (written != packet.bytes()) e_.note("conformance.changed", reading.packetNumber, QStringLiteral("metadata"));
        } else {
            const long long number = e_.add(std::move(stream), data);
            e_.set(root_, with(*e_.current(root_), "Metadata", CosObject::makeReference(number, 0)));
            e_.note("conformance.added", number, QStringLiteral("metadata"));
        }
        return core::Status{};
    }

    Editor& e_;
    ConformanceTarget target_;
    bool pagesDrawn_ = false;
    long long root_ = -1;
    long long infoMade_ = -1;
    long long emptyForm_ = -1;   // the one empty appearance every sizeless widget is given
    std::vector<PageEntry> pages_;
};

} // namespace

std::string_view ConformanceRepair::srgbProfile()
{
    return {reinterpret_cast<const char*>(kSrgb), sizeof(kSrgb)};
}

void ConformanceRepair::setSkippedForTesting(std::vector<std::string> repairs)
{
    const std::lock_guard<std::mutex> guard(skippedMutex());
    skippedSlot() = std::set<std::string>(repairs.begin(), repairs.end());
}

core::Status ConformanceRepair::run(cos::XrefTable& table, ConformanceTarget target, cos::ObjectDelta& delta,
                                    std::vector<core::RewriteEntry>& entries, bool pagesDrawn)
{
    if (!delta.isEmpty())
        return core::Error{core::ErrorCode::InvalidArgument, QLatin1String("error.rewrite.verifyFailed"), QStringLiteral("repair: delta")};
    delta.reserveNumbersThrough(cos::IncrementalWriter::largestReference(table));
    Editor editor(table, delta, entries);
    return Repair(editor, target, pagesDrawn).run();
}

core::Status ConformanceRepair::identify(cos::XrefTable& table, ConformanceTarget target, cos::ObjectDelta& delta,
                                         std::vector<core::RewriteEntry>& entries)
{
    if (!delta.isEmpty())
        return core::Error{core::ErrorCode::InvalidArgument, QLatin1String("error.rewrite.verifyFailed"), QStringLiteral("identify: delta")};
    delta.reserveNumbersThrough(cos::IncrementalWriter::largestReference(table));
    Editor e(table, delta, entries);
    const CosObject& root = table.trailer().get("Root");
    if (!root.isReference()) return core::Error{core::ErrorCode::ParseFailure, QLatin1String("error.pdf.writeNoRoot"), QString()};

    // The Info dictionary's keys: X-1a's identification, and X-4's beside its packet's.
    if (!core::isPdfA(target)) {
        long long info = -1;
        if (const CosObject& named = table.trailer().get("Info"); named.isReference()) {
            const CosObject* value = e.current(named.reference().number);
            if (value != nullptr && value->isDictionary()) info = named.reference().number;
        }
        if (info < 0) {
            info = e.add(CosObject::makeDictionary({}));
            delta.setInfo(info);
        }
        CosObject next = *e.current(info);
        if (target == ConformanceTarget::PdfX1a) {
            // ISO 15930-4's form (PDF/X-1a:2003, PDF 1.4) -- the standard the checker cites -- with no
            // `/GTS_PDFXConformance`, which only the 2001 form (PDF 1.3) writes.
            next = with(next, "GTS_PDFXVersion", CosObject::makeString("PDF/X-1a:2003"));
        } else {
            next = with(next, "GTS_PDFXVersion", CosObject::makeString("PDF/X-4"));
        }
        e.set(info, std::move(next));
    }
    if (target != ConformanceTarget::PdfX1a) {
        const MetadataOps::Reading reading = MetadataOps::read(table);
        if (reading.packetNumber < 0 || !reading.metadata.xmp.isParsed())
            return core::Error{core::ErrorCode::Unsupported, QLatin1String("error.xmp.notEditable"), QStringLiteral("identify")};
        std::vector<core::XmpPacket::SimpleProperty> claim;
        if (core::isPdfA(target)) {
            const QString part = target == ConformanceTarget::PdfA1b ? QStringLiteral("1") : target == ConformanceTarget::PdfA2b ? QStringLiteral("2") : QStringLiteral("3");
            claim.push_back({kPdfaId, QStringLiteral("pdfaid"), QStringLiteral("part"), part});
            claim.push_back({kPdfaId, QStringLiteral("pdfaid"), QStringLiteral("conformance"), QStringLiteral("B")});
        } else {
            claim.push_back({kPdfxId, QStringLiteral("pdfxid"), QStringLiteral("GTS_PDFXVersion"), QStringLiteral("PDF/X-4")});
        }
        auto bytes = reading.metadata.xmp.withSimpleProperties(claim);
        if (!bytes) return bytes.error();
        const QByteArray& written = bytes.value();
        e.set(reading.packetNumber,
              CosObject::makeStream(std::vector<CosObject::Entry>{{"Type", name("Metadata")}, {"Subtype", name("XML")}}, cos::CosStreamData{}),
              std::string(written.constData(), static_cast<std::size_t>(written.size())));
    }
    e.note("conformance.identified", root.reference().number, text(core::conformanceTargetName(target)));
    e.flush();
    return core::Status{};
}

} // namespace rawpage::pdf::ops
