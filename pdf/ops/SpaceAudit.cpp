// pdf/ops/SpaceAudit -- implementation. Stage 8 T7, D8-13. The header says which bytes are an object's and which
// category each object is.

#include "pdf/ops/SpaceAudit.h"

#include "pdf/cos/Parser.h"
#include "pdf/cos/XrefRepair.h"
#include "pdf/cos/XrefTable.h"
#include "pdf/cos/filters/Filter.h"

#include <algorithm>
#include <deque>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace rawpage::pdf::ops {
namespace {

using core::SpaceCategory;

int rank(SpaceCategory category) noexcept { return static_cast<int>(category); }

bool isName(const cos::CosObject& value, std::string_view name) { return value.isName() && value.text() == name; }

// ---------------------------------------------------------------------------------------------
// The walk: which category every reached object is.
// ---------------------------------------------------------------------------------------------
class Walk {
public:
    explicit Walk(cos::XrefTable& table) : table_(table) {}

    std::map<long long, SpaceCategory> run()
    {
        const cos::CosObject& root = table_.trailer().get("Root");
        const cos::CosObject& info = table_.trailer().get("Info");
        if (root.isReference()) anchor(root.reference().number, SpaceCategory::Other);
        if (info.isReference()) anchor(info.reference().number, SpaceCategory::Metadata);
        if (root.isReference()) anchorPageTree(root.reference().number);
        for (const auto& [number, category] : anchored_) push(number, category);
        // Phase one: ownership, each reference saying what it is or passing on what reached it.
        while (!queue_.empty()) {
            const auto [number, category] = queue_.front();
            queue_.pop_front();
            const cos::CosObject* value = fetch(number);
            if (value == nullptr) continue;
            scan(*value, category, {}, {}, isPage(number), 0, false);
        }
        // Phase two: what only a pointer reaches takes the category of what pointed at it.
        std::deque<long long> rest;
        for (const auto& [number, category] : best_) rest.push_back(number);
        while (!rest.empty()) {
            const long long number = rest.front();
            rest.pop_front();
            const cos::CosObject* value = fetch(number);
            if (value == nullptr) continue;
            const SpaceCategory category = best_.at(number);
            std::vector<long long> found;
            collect(*value, found, 0);
            for (const long long target : found) {
                if (best_.count(target) != 0 || fetch(target) == nullptr) continue;
                best_[target] = category;
                rest.push_back(target);
            }
        }
        return best_;
    }

private:
    const cos::CosObject* fetch(long long number)
    {
        if (const auto cached = cache_.find(number); cached != cache_.end()) return cached->second ? &*cached->second : nullptr;
        auto fetched = table_.fetch(number);
        auto& slot = cache_[number];
        if (fetched) slot = std::move(fetched).value().object;
        return slot ? &*slot : nullptr;
    }

    void anchor(long long number, SpaceCategory category)
    {
        if (anchored_.emplace(number, category).second) return;
        // A number fixed twice (a page that is also the catalog): the first in D8-13's order.
        if (rank(category) < rank(anchored_[number])) anchored_[number] = category;
    }

    bool isPage(long long number) const { return pages_.count(number) != 0; }

    // The catalog's page tree, node by node, and every annotation each page lists.
    void anchorPageTree(long long root)
    {
        const cos::CosObject* catalog = fetch(root);
        if (catalog == nullptr || !catalog->isDictionary()) return;
        const cos::CosObject& top = catalog->get("Pages");
        if (!top.isReference()) return;
        std::deque<std::pair<long long, int>> todo{{top.reference().number, 0}};
        std::set<long long> met;
        while (!todo.empty()) {
            const auto [number, depth] = todo.front();
            todo.pop_front();
            if (!met.insert(number).second || depth > 256) continue;
            const cos::CosObject* node = fetch(number);
            if (node == nullptr || !node->isDictionary()) continue;
            anchor(number, SpaceCategory::Other);
            const cos::CosObject& kids = node->get("Kids");
            if (kids.isArray() && !isName(node->get("Type"), "Page")) {
                for (const cos::CosObject& kid : kids.items())
                    if (kid.isReference()) todo.push_back({kid.reference().number, depth + 1});
                continue;
            }
            pages_.insert(number);
            const cos::CosObject* annots = &node->get("Annots");
            if (annots->isReference()) annots = fetch(annots->reference().number);
            if (annots == nullptr || !annots->isArray()) continue;
            for (const cos::CosObject& item : annots->items()) {
                if (!item.isReference()) continue;
                const cos::CosObject* annotation = fetch(item.reference().number);
                if (annotation == nullptr || !annotation->isDictionary()) continue;
                anchor(item.reference().number,
                       isName(annotation->get("Subtype"), "Widget") ? SpaceCategory::FormFields : SpaceCategory::Annotations);
            }
        }
    }

    void push(long long number, SpaceCategory category)
    {
        if (!seen_.insert({number, rank(category)}).second) return;
        const auto found = best_.find(number);
        if (found == best_.end() || rank(category) < rank(found->second)) best_[number] = category;
        queue_.push_back({number, category});
    }

    // What a reference under `key` in a dictionary itself under `parentKey` says the target is; or nothing, to pass on
    // `category`.
    std::optional<SpaceCategory> says(std::string_view key, std::string_view parentKey, bool fromPage, const cos::CosObject* target,
                                      bool inIccArray)
    {
        if (inIccArray || key == "DestOutputProfile") return SpaceCategory::ColourProfiles;
        if (key == "Thumb") return SpaceCategory::Thumbnails;
        if (target != nullptr && target->isDictionary()) {
            if (isName(target->get("Subtype"), "Image")) return SpaceCategory::Images;
            if (isName(target->get("Type"), "Font") || parentKey == "Font") return SpaceCategory::Fonts;
            if (isName(target->get("S"), "JavaScript")) return SpaceCategory::Scripts;
            if (isName(target->get("Type"), "Metadata")) return SpaceCategory::Metadata;
            if (isName(target->get("Type"), "EmbeddedFile")) return SpaceCategory::Attachments;
        }
        if (target != nullptr && target->isArray() && !target->items().empty() && isName(target->items()[0], "ICCBased"))
            return SpaceCategory::ColourProfiles;
        if (key == "JS" || key == "JavaScript") return SpaceCategory::Scripts;
        if (key == "Metadata") return SpaceCategory::Metadata;
        if (key == "EmbeddedFiles" || key == "EF" || key == "AF" || key == "FS") return SpaceCategory::Attachments;
        if (key == "StructTreeRoot") return SpaceCategory::StructureTree;
        if (key == "Outlines" || key == "Dests" || key == "PageLabels" || key == "Threads") return SpaceCategory::Navigation;
        if (key == "AcroForm") return SpaceCategory::FormFields;
        if (key == "Annots") return SpaceCategory::Annotations;
        if (fromPage && (key == "Contents" || key == "Resources")) return SpaceCategory::PageContent;
        return std::nullopt;
    }

    static bool isPointer(std::string_view key)
    {
        return key == "Parent" || key == "P" || key == "Pg" || key == "IRT" || key == "Obj" || key == "Popup";
    }

    // One value as it is held: `key` the dictionary key it is under, `parentKey` the key its dictionary is under.
    void scan(const cos::CosObject& value, SpaceCategory category, std::string_view key, std::string_view parentKey, bool fromPage,
              int depth, bool inIccArray)
    {
        if (depth > 64) return;
        if (value.isReference()) {
            if (isPointer(key)) return;
            const long long target = value.reference().number;
            if (anchored_.count(target) != 0) return;   // fixed: a reference gives it nothing
            const cos::CosObject* resolved = fetch(target);
            if (resolved == nullptr) return;
            push(target, says(key, parentKey, fromPage, resolved, inIccArray).value_or(category));
            return;
        }
        if (value.isArray()) {
            const bool icc = !value.items().empty() && isName(value.items()[0], "ICCBased");
            for (const cos::CosObject& item : value.items()) scan(item, category, key, parentKey, fromPage, depth + 1, icc);
            return;
        }
        if (!value.isDictionary()) return;
        // A direct dictionary under `key`: its own entries are judged with `key` as their parent; and what `key` says it
        // is, it is -- a page's direct `/Resources` is page content, an annotation's direct `/AA` passes the annotation on.
        const SpaceCategory here = key.empty() ? category : says(key, parentKey, fromPage, &value, false).value_or(category);
        for (const cos::CosObject::Entry& entry : value.entries())
            scan(entry.value, here, entry.key, key, key.empty() && fromPage, depth + 1, false);
    }

    // Every reference anywhere in `value`.
    void collect(const cos::CosObject& value, std::vector<long long>& out, int depth)
    {
        if (depth > 64) return;
        if (value.isReference()) {
            out.push_back(value.reference().number);
        } else if (value.isArray()) {
            for (const cos::CosObject& item : value.items()) collect(item, out, depth + 1);
        } else if (value.isDictionary()) {
            for (const cos::CosObject::Entry& entry : value.entries()) collect(entry.value, out, depth + 1);
        }
    }

    cos::XrefTable& table_;
    std::map<long long, std::optional<cos::CosObject>> cache_;
    std::map<long long, SpaceCategory> anchored_;
    std::set<long long> pages_;
    std::set<std::pair<long long, int>> seen_;
    std::deque<std::pair<long long, SpaceCategory>> queue_;
    std::map<long long, SpaceCategory> best_;
};

bool isSpace(char c) { return c == ' ' || c == '\n' || c == '\r' || c == '\t' || c == '\f' || c == '\0'; }
bool isDigit(char c) { return c >= '0' && c <= '9'; }

// `N G obj` begins at `at`: digits, white space, digits, white space, `obj`.
bool looksLikeHeader(std::string_view file, std::size_t at)
{
    std::size_t i = at;
    auto digits = [&] {
        const std::size_t start = i;
        while (i < file.size() && isDigit(file[i]) && i - start < 10) ++i;
        return i > start;
    };
    auto spaces = [&] {
        const std::size_t start = i;
        while (i < file.size() && isSpace(file[i])) ++i;
        return i > start;
    };
    return digits() && spaces() && digits() && spaces() && file.substr(i, 3) == "obj";
}

// One found object: where it starts and ends, and what it is.
struct Found {
    std::size_t start = 0;
    std::size_t end = 0;
    long long number = 0;
    cos::CosObject value;
};

// Shares of `length` by `weights`, summing to it exactly: floor each, then one more to the largest remainders.
std::vector<qint64> apportion(qint64 length, const std::vector<qint64>& weights)
{
    std::vector<qint64> out(weights.size(), 0);
    qint64 total = 0;
    for (const qint64 w : weights) total += w;
    if (total <= 0 || weights.empty()) return out;
    std::vector<std::pair<qint64, std::size_t>> remainders;
    qint64 given = 0;
    // length * w / total without the product: length = q * total + r, so it is q * w + (r * w) / total, and r * w stays
    // below total * w, which fits for any weight below 2^31 of a total below 2^32 -- a decoded stream of 4 GB.
    const qint64 q = length / total;
    const qint64 r = length % total;
    for (std::size_t i = 0; i < weights.size(); ++i) {
        const auto rw = static_cast<unsigned long long>(r) * static_cast<unsigned long long>(weights[i]);
        out[i] = q * weights[i] + static_cast<qint64>(rw / static_cast<unsigned long long>(total));
        remainders.push_back({static_cast<qint64>(rw % static_cast<unsigned long long>(total)), i});
        given += out[i];
    }
    std::stable_sort(remainders.begin(), remainders.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
    for (std::size_t k = 0; given < length && k < remainders.size(); ++k, ++given) ++out[remainders[k].second];
    return out;
}

} // namespace

std::map<long long, core::SpaceCategory> SpaceAuditor::categorize(cos::XrefTable& table)
{
    return Walk(table).run();
}

core::SpaceAudit SpaceAuditor::read(std::string_view file)
{
    core::SpaceAudit audit;
    audit.size = static_cast<qint64>(file.size());
    auto give = [&audit](core::SpacedObject object) {
        audit.bytes[static_cast<std::size_t>(object.category)] += object.length;
        audit.objects.push_back(object);
    };
    auto finish = [&audit] {
        qint64 claimed = 0;
        for (const core::SpacedObject& object : audit.objects) claimed += object.length;
        audit.bytes[static_cast<std::size_t>(SpaceCategory::FileStructure)] += audit.size - claimed;
    };

    auto opened = cos::openWithRepair(file);
    if (!opened) {
        audit.opened = false;
        finish();
        return audit;
    }
    cos::XrefTable& table = opened.value().table;

    // Where the table places each number, and every candidate start: the table's offsets and every header at a line's start.
    std::map<long long, std::size_t> placed;
    std::set<std::size_t> tableOffsets;
    for (const auto& [number, entry] : table.entries()) {
        if (entry.type != cos::XrefEntryType::InFile || entry.field2 < 0 || static_cast<std::size_t>(entry.field2) >= file.size()) continue;
        placed[number] = static_cast<std::size_t>(entry.field2);
        tableOffsets.insert(static_cast<std::size_t>(entry.field2));
    }
    std::set<std::size_t> candidates = tableOffsets;
    for (std::size_t at = 0; at < file.size(); ++at) {
        if (!isDigit(file[at]) || (at > 0 && !isSpace(file[at - 1]) && file[at - 1] != '>')) continue;
        if (looksLikeHeader(file, at)) candidates.insert(at);
    }

    // Claimed in file order, each to the line end after its `endobj`, never into bytes already claimed nor past the next
    // offset the table names.
    std::vector<Found> found;
    std::size_t claimedEnd = 0;
    cos::Parser parser(file);
    parser.setLengthResolver(table.lengthResolver());
    for (const std::size_t at : candidates) {
        if (at < claimedEnd && !found.empty()) continue;
        auto parsed = parser.parseIndirectObjectAt(at);
        if (!parsed || !parsed.value().span.valid) continue;
        std::size_t end = parsed.value().span.offset + parsed.value().span.length;
        if (end > parsed.value().span.offset && file.substr(end - std::min<std::size_t>(end, 6), 6) == "endobj") {
            if (end < file.size() && file[end] == '\r') ++end;
            if (end < file.size() && file[end] == '\n') ++end;
        }
        if (const auto next = tableOffsets.upper_bound(at); next != tableOffsets.end()) end = std::min(end, *next);
        end = std::min(end, file.size());
        if (end <= at) continue;
        found.push_back({at, end, parsed.value().number, std::move(parsed).value().object});
        claimedEnd = end;
    }

    const std::map<long long, SpaceCategory> reached = categorize(table);

    // A linearization dictionary is the first object and says so; its hint stream is the object at `/H`'s offset.
    std::optional<std::size_t> hintAt;
    if (!found.empty() && found.front().value.isDictionary() && found.front().value.has("Linearized")) {
        const cos::CosObject& h = found.front().value.get("H");
        if (h.isArray() && !h.items().empty() && h.items()[0].isInteger())
            hintAt = static_cast<std::size_t>(std::max<long long>(0, h.items()[0].integerValue()));
    }

    auto categoryOfCurrent = [&reached](long long number) {
        const auto r = reached.find(number);
        return r == reached.end() ? SpaceCategory::Unreachable : r->second;
    };

    for (std::size_t index = 0; index < found.size(); ++index) {
        const Found& object = found[index];
        core::SpacedObject spaced{object.number, static_cast<qint64>(object.start), static_cast<qint64>(object.end - object.start), -1,
                                  SpaceCategory::Other};
        const auto here = placed.find(object.number);
        const bool current = here != placed.end() && here->second == object.start;
        if (!current) {
            spaced.category = table.find(object.number) != nullptr ? SpaceCategory::Superseded : SpaceCategory::Unreachable;
            give(spaced);
            continue;
        }
        const cos::CosObject& value = object.value;
        if ((index == 0 && value.isDictionary() && value.has("Linearized")) || (hintAt && *hintAt == object.start)
            || (value.isStream() && isName(value.get("Type"), "XRef"))) {
            spaced.category = SpaceCategory::FileStructure;
            give(spaced);
            continue;
        }
        if (value.isStream() && isName(value.get("Type"), "ObjStm")) {
            // Divided among what it holds, by each one's decoded length.
            auto decoded = cos::decodeStream(value, file);
            std::vector<cos::IndirectObject> members;
            if (decoded) {
                const std::string_view payload(reinterpret_cast<const char*>(decoded.value().data()), decoded.value().size());
                if (auto parsed = cos::Parser::parseObjectStream(payload, value.get("N").integerValue(0), value.get("First").integerValue(0)))
                    members = std::move(parsed).value();
            }
            if (members.empty()) {
                spaced.category = SpaceCategory::FileStructure;
                give(spaced);
                continue;
            }
            std::vector<qint64> weights;
            for (const cos::IndirectObject& member : members) weights.push_back(std::max<qint64>(1, static_cast<qint64>(member.span.length)));
            const std::vector<qint64> shares = apportion(spaced.length, weights);
            for (std::size_t m = 0; m < members.size(); ++m) {
                const cos::XrefEntry* entry = table.find(members[m].number);
                const bool here2 = entry != nullptr && entry->type == cos::XrefEntryType::InObjectStream && entry->field2 == object.number;
                core::SpacedObject share{members[m].number, spaced.offset, shares[m], object.number,
                                         here2 ? categoryOfCurrent(members[m].number)
                                               : entry != nullptr ? SpaceCategory::Superseded : SpaceCategory::Unreachable};
                give(share);
            }
            continue;
        }
        spaced.category = categoryOfCurrent(object.number);
        give(spaced);
    }
    finish();
    return audit;
}

} // namespace rawpage::pdf::ops
