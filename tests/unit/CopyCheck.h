// tests/unit/CopyCheck.h -- is a COPY the document it was made from? Stage 8 T4, guide cases A-24, A-26 and A-27
// (`Stage8-SaveExport-Testing-Guide.md` §3.3, §5.6). Shared by `tst_fullwriter`'s option cases, `tst_linearize` and
// `tst_rewriter`.
//
// THE ORACLE IS NOT THE WRITER'S CODE. What a file reaches is found by this header's own walk (`reached`), and a
// source object is renumbered for comparison by this header's own remap -- never `pdf/cos/WritePlan`'s, which is the
// code under test. The copy's numbering is the one thing taken from the writer (`FullRewrite::renumbered`), and it is
// checked rather than believed: it must map what the source reaches ONTO what the copy reaches, one to one.
//
// WHAT IT CHECKS, each a line in the failures it returns:
//   * the copy opens through its own cross-reference structures with no repair;
//   * its header is the one the writer reports;
//   * what its trailer reaches is exactly the source's reach, renumbered; and nothing else is in use but the copy's
//     own structure -- object streams, cross-reference streams, a linearization dictionary and a hint stream;
//   * every object is the source's, value for value under the numbering (a stream: its dictionary but `/Length`,
//     its encoded bytes) -- but those the writer says it ADJUSTED (`Linearizer`'s pushed-down page attributes and
//     types), whose pages are checked instead to read every inheritable attribute as the source's page reads it;
//   * the page count.
//
// WHAT IT DOES NOT COVER (convention 19): pixels -- `tests/render/tst_copyengine.cpp`; the hint tables, which no
// reader of ours reads -- `qpdf --check-linearization` over `written/`; and what PDFium's own reading of the copy says.

#ifndef RAWPAGE_TESTS_UNIT_COPYCHECK_H
#define RAWPAGE_TESTS_UNIT_COPYCHECK_H

#include "pdf/cos/FullWriter.h"
#include "pdf/cos/XrefRepair.h"
#include "pdf/cos/XrefTable.h"
#include "pdf/cos/filters/Filter.h"

#include <algorithm>
#include <map>
#include <optional>
#include <set>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace rawpage::tests::copycheck {

inline const pdf::cos::CosObject* findIn(const pdf::cos::CosObject& value, std::string_view key)
{
    return value.find(key);
}

// What `table`'s trailer reaches, by references, a stream's `/Length` not followed.
inline std::set<long long> reached(pdf::cos::XrefTable& table)
{
    std::set<long long> out;
    std::vector<long long> pending;
    for (const char* key : {"Root", "Info"}) {
        const pdf::cos::CosObject* named = table.trailer().find(key);
        if (named != nullptr && named->isReference()) pending.push_back(named->reference().number);
    }
    while (!pending.empty()) {
        const long long number = pending.back();
        pending.pop_back();
        const pdf::cos::XrefEntry* entry = table.find(number);
        if (number <= 0 || entry == nullptr || entry->type == pdf::cos::XrefEntryType::Free || out.count(number) != 0) continue;
        auto fetched = table.fetch(number);
        if (!fetched) continue;
        out.insert(number);
        std::vector<const pdf::cos::CosObject*> values{&fetched.value().object};
        while (!values.empty()) {
            const pdf::cos::CosObject* value = values.back();
            values.pop_back();
            if (value->isReference()) pending.push_back(value->reference().number);
            for (const pdf::cos::CosObject& item : value->items()) values.push_back(&item);
            for (const pdf::cos::CosObject::Entry& e : value->entries()) {
                if (value->isStream() && e.key == "Length") continue;
                values.push_back(&e.value);
            }
        }
    }
    return out;
}

// A page's inheritable attribute as a reader resolves it: its own, or the nearest object up its `/Parent` chain that
// holds one -- the chain, not the `/Kids` path, because that is how PDFium inherits.
inline std::optional<pdf::cos::CosObject> effective(pdf::cos::XrefTable& table, long long page, const char* key)
{
    long long at = page;
    std::set<long long> met;
    for (int depth = 0; depth <= 64 && at > 0 && met.insert(at).second; ++depth) {
        auto fetched = table.fetch(at);
        if (!fetched) return std::nullopt;
        if (const pdf::cos::CosObject* held = fetched.value().object.find(key)) {
            pdf::cos::CosObject copy = *held;
            copy.clearSpansRecursively();
            return copy;
        }
        const pdf::cos::CosObject& parent = fetched.value().object.get("Parent");
        at = parent.isReference() ? parent.reference().number : -1;
    }
    return std::nullopt;
}

// What a LINEARIZED copy of `table`'s document should reach: as `reached`, but a page-tree node's inheritable attributes
// are not followed and each page's inherited ones are -- the attributes having moved onto the pages that read them.
inline std::set<long long> reachedAsLinearized(pdf::cos::XrefTable& table)
{
    static const char* const keys[] = {"MediaBox", "CropBox", "Resources", "Rotate"};
    std::set<long long> nodes;
    std::set<long long> leaves;
    {
        const pdf::cos::CosObject& root = table.trailer().get("Root");
        auto catalog = root.isReference() ? table.fetch(root.reference().number) : decltype(table.fetch(0))(core::Error{});
        std::vector<std::pair<long long, int>> pending;
        if (catalog && catalog.value().object.get("Pages").isReference())
            pending.emplace_back(catalog.value().object.get("Pages").reference().number, 0);
        std::set<long long> met;
        while (!pending.empty()) {
            const auto [number, depth] = pending.back();
            pending.pop_back();
            if (depth > 64 || !met.insert(number).second) continue;
            auto fetched = table.fetch(number);
            if (!fetched) continue;
            const pdf::cos::CosObject& kids = fetched.value().object.get("Kids");
            if (!kids.isArray()) {
                leaves.insert(number);
                continue;
            }
            nodes.insert(number);
            for (const pdf::cos::CosObject& kid : kids.items())
                if (kid.isReference()) pending.emplace_back(kid.reference().number, depth + 1);
        }
    }
    std::set<long long> out;
    std::vector<long long> pending;
    for (const char* key : {"Root", "Info"}) {
        const pdf::cos::CosObject* named = table.trailer().find(key);
        if (named != nullptr && named->isReference()) pending.push_back(named->reference().number);
    }
    while (!pending.empty()) {
        const long long number = pending.back();
        pending.pop_back();
        const pdf::cos::XrefEntry* entry = table.find(number);
        if (number <= 0 || entry == nullptr || entry->type == pdf::cos::XrefEntryType::Free || out.count(number) != 0) continue;
        auto fetched = table.fetch(number);
        if (!fetched) continue;
        out.insert(number);
        std::vector<pdf::cos::CosObject> extra;
        if (leaves.count(number) != 0) {
            for (const char* key : keys)
                if (!fetched.value().object.has(key))
                    if (std::optional<pdf::cos::CosObject> value = effective(table, number, key)) extra.push_back(*value);
        }
        std::vector<const pdf::cos::CosObject*> values{&fetched.value().object};
        for (const pdf::cos::CosObject& value : extra) values.push_back(&value);
        bool top = true;
        while (!values.empty()) {
            const pdf::cos::CosObject* value = values.back();
            values.pop_back();
            if (value->isReference()) pending.push_back(value->reference().number);
            for (const pdf::cos::CosObject& item : value->items()) values.push_back(&item);
            for (const pdf::cos::CosObject::Entry& e : value->entries()) {
                if (value->isStream() && e.key == "Length") continue;
                if (top && value == &fetched.value().object && nodes.count(number) != 0
                    && (e.key == "MediaBox" || e.key == "CropBox" || e.key == "Resources" || e.key == "Rotate"))
                    continue;
                values.push_back(&e.value);
            }
            top = false;
        }
    }
    return out;
}

// `value` as the copy should hold it: references renumbered, a reference to a number the numbering does not name null
// -- the writer's rule (`WritePlan`'s header), restated here from the header and not from its code.
inline pdf::cos::CosObject renumbered(const pdf::cos::CosObject& value, const std::map<long long, long long>& numbers,
                                      const std::set<long long>& held)
{
    using pdf::cos::CosObject;
    switch (value.type()) {
    case pdf::cos::CosType::Reference: {
        if (numbers.empty()) return value;   // numbers kept: a reference is written as it was, dangling or not
        const auto found = numbers.find(value.reference().number);
        return found == numbers.end() ? CosObject::makeNull() : CosObject::makeReference(found->second, 0);
    }
    case pdf::cos::CosType::Array: {
        std::vector<CosObject> items;
        for (const CosObject& item : value.items()) items.push_back(renumbered(item, numbers, held));
        return CosObject::makeArray(std::move(items));
    }
    case pdf::cos::CosType::Dictionary:
    case pdf::cos::CosType::Stream: {
        std::vector<CosObject::Entry> entries;
        for (const CosObject::Entry& e : value.entries()) {
            if (value.isStream() && e.key == "Length") continue;
            entries.push_back({e.key, renumbered(e.value, numbers, held)});
        }
        return CosObject::makeDictionary(std::move(entries));
    }
    default:
        return value;
    }
}

// A value with a stream's `/Length` dropped and its encoded bytes as an entry of its own, spans cleared.
inline pdf::cos::CosObject comparable(pdf::cos::XrefTable& table, long long number)
{
    using pdf::cos::CosObject;
    auto fetched = table.fetch(number);
    if (!fetched) return CosObject::makeName("unfetchable");
    CosObject value = fetched.value().object;
    value.clearSpansRecursively();
    if (!value.isStream()) return value;
    std::vector<CosObject::Entry> entries;
    for (const CosObject::Entry& e : value.entries())
        if (e.key != "Length") entries.push_back(e);
    entries.push_back({"#data", CosObject::makeString(std::string(fetched.value().object.rawStreamData(table.sourceOf(number))))});
    return CosObject::makeDictionary(std::move(entries));
}

// The pages under `/Root /Pages`, each with its inheritable attributes as read through its ancestors.
struct PageRead {
    long long number = 0;
    std::map<std::string, pdf::cos::CosObject> inherited;
};
inline std::vector<PageRead> pagesOf(pdf::cos::XrefTable& table)
{
    std::vector<PageRead> out;
    const pdf::cos::CosObject& root = table.trailer().get("Root");
    if (!root.isReference()) return out;
    auto catalog = table.fetch(root.reference().number);
    if (!catalog) return out;
    const pdf::cos::CosObject& top = catalog.value().object.get("Pages");
    if (!top.isReference()) return out;
    struct Frame {
        long long number;
        std::map<std::string, pdf::cos::CosObject> inherited;
        int depth;
    };
    std::set<long long> met;
    std::vector<Frame> pending{{top.reference().number, {}, 0}};
    while (!pending.empty()) {
        Frame frame = pending.back();
        pending.pop_back();
        if (frame.depth > 64 || !met.insert(frame.number).second) continue;
        auto fetched = table.fetch(frame.number);
        if (!fetched) continue;
        const pdf::cos::CosObject& node = fetched.value().object;
        for (const char* key : {"MediaBox", "CropBox", "Resources", "Rotate"}) {
            if (const pdf::cos::CosObject* held = node.find(key); held != nullptr) {
                pdf::cos::CosObject copy = *held;
                copy.clearSpansRecursively();
                frame.inherited[key] = copy;
            }
        }
        const pdf::cos::CosObject& kids = node.get("Kids");
        if (kids.isArray() || (node.get("Type").isName() && node.get("Type").text() == "Pages")) {
            for (auto kid = kids.items().rbegin(); kid != kids.items().rend(); ++kid)
                if (kid->isReference()) pending.push_back({kid->reference().number, frame.inherited, frame.depth + 1});
        } else {
            out.push_back({frame.number, frame.inherited});
        }
    }
    return out;
}

struct Expectation {
    bool linearized = false;
    bool packed = false;        // object streams were asked for and allowed
};

// The checks of the header, of `written` against `source` and the writer's `made`. Empty: a faithful copy.
inline std::vector<std::string> compare(std::string_view source, std::string_view written,
                                        const pdf::cos::FullRewrite& made, const Expectation& expect)
{
    using pdf::cos::CosObject;
    std::vector<std::string> failures;
    auto from = pdf::cos::openWithRepair(source);
    auto to = pdf::cos::openWithRepair(written);
    if (!from || !to) return {"a file does not open at all"};
    pdf::cos::XrefTable& a = from.value().table;
    pdf::cos::XrefTable& b = to.value().table;
    if (!to.value().usedOriginalXref || to.value().report.requiresSaveAs()) failures.push_back("the copy needs a repair");
    if (written.substr(0, made.header.size()) != made.header) failures.push_back("the header is not " + made.header);

    const std::set<long long> sourceReach = expect.linearized ? reachedAsLinearized(a) : reached(a);
    const std::set<long long> copyReach = reached(b);
    std::set<long long> expected;
    for (const long long number : sourceReach) {
        if (made.renumbered.empty()) {
            expected.insert(number);
            continue;
        }
        const auto found = made.renumbered.find(number);
        if (found == made.renumbered.end()) {
            failures.push_back("source object " + std::to_string(number) + " has no number in the copy");
            continue;
        }
        expected.insert(found->second);
    }
    if (!made.renumbered.empty() && made.renumbered.size() != sourceReach.size())
        failures.push_back("the numbering names objects the source does not reach, or misses some");
    if (expected != copyReach) failures.push_back("the copy does not reach exactly what the source reaches");

    // Nothing else in use but the copy's own structure.
    int structure = 0;
    for (const auto& [number, entry] : b.entries()) {
        if (number <= 0 || entry.type == pdf::cos::XrefEntryType::Free || copyReach.count(number) != 0) continue;
        auto fetched = b.fetch(number);
        if (!fetched) {
            failures.push_back("copy object " + std::to_string(number) + " does not fetch");
            continue;
        }
        const CosObject& value = fetched.value().object;
        const CosObject& type = value.get("Type");
        const bool own = (type.isName() && (type.text() == "ObjStm" || type.text() == "XRef"))
                         || (expect.linearized && (value.has("Linearized") || (value.isStream() && value.has("S"))));
        if (!own) failures.push_back("copy object " + std::to_string(number) + " is in use and reached by nothing");
        ++structure;
    }

    // Each packed object's INDEX names it in its stream's own header: our reader looks a packed object up by number and
    // takes the index as a hint (`objstm-corrupt.pdf`), PDFium does not -- so the header is read here, pair by pair.
    {
        std::map<long long, std::vector<long long>> headers;   // object stream -> the numbers its header lists, in order
        for (const auto& [number, entry] : b.entries()) {
            if (entry.type != pdf::cos::XrefEntryType::InObjectStream) continue;
            if (headers.count(entry.field2) == 0) {
                std::vector<long long>& listed = headers[entry.field2];
                auto stream = b.fetch(entry.field2);
                if (!stream) continue;
                auto decoded = pdf::cos::decodeStream(stream.value().object, b.sourceOf(entry.field2));
                if (!decoded) continue;
                const long long first = stream.value().object.get("First").integerValue(0);
                const std::string head(decoded.value().begin(),
                                       decoded.value().begin() + std::min<long long>(first, static_cast<long long>(decoded.value().size())));
                std::istringstream pairs(head);
                long long objectNumber = 0;
                long long offset = 0;
                while (pairs >> objectNumber >> offset) listed.push_back(objectNumber);
            }
            const std::vector<long long>& listed = headers[entry.field2];
            if (entry.field3 < 0 || entry.field3 >= static_cast<long long>(listed.size()) || listed[static_cast<std::size_t>(entry.field3)] != number)
                failures.push_back("packed object " + std::to_string(number) + " is not at index " + std::to_string(entry.field3)
                                   + " of stream " + std::to_string(entry.field2));
        }
    }

    std::set<long long> adjusted(made.adjusted.begin(), made.adjusted.end());
    for (const long long number : sourceReach) {
        if (adjusted.count(number) != 0) continue;
        const long long copied = made.renumbered.empty() ? number : made.renumbered.count(number) ? made.renumbered.at(number) : -1;
        if (copied < 0) continue;
        CosObject want = renumbered(comparable(a, number), made.renumbered, copyReach);
        CosObject got = comparable(b, copied);
        if (!(want == got)) {
            failures.push_back("object " + std::to_string(number) + " (copy " + std::to_string(copied) + ") differs");
            if (failures.size() > 20) break;
        }
    }

    // Pages: as many, in order, each reading every inheritable attribute as the source's does.
    const std::vector<PageRead> sourcePages = pagesOf(a);
    const std::vector<PageRead> copyPages = pagesOf(b);
    if (sourcePages.size() != copyPages.size()) failures.push_back("page count");
    for (std::size_t i = 0; i < std::min(sourcePages.size(), copyPages.size()); ++i) {
        const long long want = made.renumbered.empty() ? sourcePages[i].number
                                                       : (made.renumbered.count(sourcePages[i].number) ? made.renumbered.at(sourcePages[i].number) : -1);
        if (want != copyPages[i].number) {
            failures.push_back("page " + std::to_string(i + 1) + " is not the source's page");
            continue;
        }
        if (adjusted.count(sourcePages[i].number) == 0) continue;
        auto sourcePage = a.fetch(sourcePages[i].number);
        auto copyPage = b.fetch(copyPages[i].number);
        if (!sourcePage || !copyPage) continue;
        for (const char* key : {"MediaBox", "CropBox", "Resources", "Rotate"}) {
            const std::optional<CosObject> before = effective(a, sourcePages[i].number, key);
            const std::optional<CosObject> after = effective(b, copyPages[i].number, key);
            const bool same = (!before && !after)
                              || (before && after && renumbered(*before, made.renumbered, copyReach) == *after);
            if (!same) failures.push_back("page " + std::to_string(i + 1) + " reads /" + key + " differently");
        }
    }
    (void)structure;
    (void)expect.packed;
    return failures;
}

} // namespace rawpage::tests::copycheck

#endif // RAWPAGE_TESTS_UNIT_COPYCHECK_H
