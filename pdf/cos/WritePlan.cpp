// pdf/cos/WritePlan -- implementation. Stage 8 T4. The header says what each piece is for.

#include "pdf/cos/WritePlan.h"

#include "pdf/cos/FullWriter.h"
#include "pdf/cos/IncrementalWriter.h"
#include "pdf/cos/XrefTable.h"
#include "pdf/cos/filters/FlateFilter.h"

#include <algorithm>
#include <charconv>
#include <functional>

namespace rawpage::pdf::cos::writeplan {
namespace {

bool isName(const CosObject& value, std::string_view name)
{
    return value.isName() && value.text() == name;
}

// Every reference inside `value`, a stream's `/Length` excepted -- `FullWriter`'s walk, the same rule.
void referencesIn(const CosObject& value, std::vector<long long>& out, bool skipParent)
{
    switch (value.type()) {
    case CosType::Reference:
        out.push_back(value.reference().number);
        return;
    case CosType::Array:
        for (const CosObject& item : value.items()) referencesIn(item, out, false);
        return;
    case CosType::Dictionary:
    case CosType::Stream:
        for (const CosObject::Entry& entry : value.entries()) {
            if (value.isStream() && entry.key == "Length") continue;
            if (skipParent && entry.key == "Parent") continue;
            referencesIn(entry.value, out, false);
        }
        return;
    default:
        return;
    }
}

void appendBigEndian(std::string& out, long long value, int width)
{
    for (int shift = (width - 1) * 8; shift >= 0; shift -= 8)
        out += static_cast<char>((static_cast<unsigned long long>(value) >> shift) & 0xFF);
}

void appendPadded(std::string& out, long long value, std::size_t width)
{
    std::string digits = std::to_string(value);
    if (digits.size() < width) out.append(width - digits.size(), '0');
    out += digits;
}

std::vector<std::vector<std::pair<long long, XrefRow>>> runsOf(const std::map<long long, XrefRow>& rows)
{
    std::vector<std::vector<std::pair<long long, XrefRow>>> runs;
    for (const auto& [number, row] : rows) {
        if (runs.empty() || runs.back().back().first + 1 != number) runs.emplace_back();
        runs.back().emplace_back(number, row);
    }
    return runs;
}

// --- versionNeeds' table -------------------------------------------------------------------------------------

struct Needs {
    long long object = 0;
    std::set<std::pair<std::string, int>> found;   // feature, version

    void add(std::string feature, int version) { found.emplace(std::move(feature), version); }
};

int annotationVersion(std::string_view subtype)
{
    if (subtype == "Polygon" || subtype == "PolyLine" || subtype == "Caret" || subtype == "Screen") return 15;
    if (subtype == "Watermark" || subtype == "3D") return 16;
    if (subtype == "Redact" || subtype == "RichMedia" || subtype == "Projection") return 17;
    return 0;
}

void filtersOf(const CosObject& filter, Needs& needs)
{
    auto one = [&](const CosObject& name) {
        if (!name.isName()) return;
        if (name.text() == "JPXDecode") needs.add("JPXDecode", 15);
        else if (name.text() == "Crypt") needs.add("Crypt", 15);
        else if (name.text() == "JBIG2Decode") needs.add("JBIG2Decode", 14);
    };
    if (filter.isArray()) {
        for (const CosObject& item : filter.items()) one(item);
    } else {
        one(filter);
    }
}

// One dictionary (a stream's included), and every dictionary directly inside it.
void scan(const CosObject& value, bool isCatalog, Needs& needs, int depth)
{
    if (depth > 64) return;
    if (value.isArray()) {
        for (const CosObject& item : value.items()) scan(item, false, needs, depth + 1);
        return;
    }
    if (!value.isDictionary()) return;

    const CosObject& type = value.get("Type");
    const CosObject& subtype = value.get("Subtype");
    if (value.isStream()) filtersOf(value.get("Filter"), needs);
    if (const CosObject* smask = value.find("SMask"); smask != nullptr && !isName(*smask, "None") && !smask->isNull())
        needs.add("transparency", 14);
    for (const char* alpha : {"CA", "ca"}) {
        const CosObject* constant = value.find(alpha);
        if (constant != nullptr && constant->isNumber() && constant->numberValue() < 1.0) needs.add("transparency", 14);
    }
    if (const CosObject* blend = value.find("BM"); blend != nullptr) {
        if (blend->isArray() || (blend->isName() && blend->text() != "Normal" && blend->text() != "Compatible"))
            needs.add("transparency", 14);
    }
    if (isName(value.get("S"), "Transparency")) needs.add("transparency", 14);
    if (const CosObject* inData = value.find("SMaskInData"); inData != nullptr && inData->integerValue() > 0)
        needs.add("transparency", 15);
    if (value.has("OC") || isName(type, "OCG") || isName(type, "OCMD")) needs.add("optionalContent", 15);
    if (isName(type, "Annot") || (subtype.isName() && value.has("Rect"))) {
        if (subtype.isName()) {
            if (const int version = annotationVersion(subtype.text()); version > 0)
                needs.add("annotation:" + subtype.text(), version);
        }
    }
    if (value.has("UF") && (isName(type, "Filespec") || value.has("F") || value.has("EF"))) needs.add("unicodeFileName", 17);
    if (isCatalog) {
        if (value.has("OCProperties")) needs.add("optionalContent", 15);
        if (value.has("Metadata")) needs.add("metadata", 14);
        if (value.has("Collection")) needs.add("collection", 17);
        if (value.has("Requirements")) needs.add("requirements", 17);
        if (value.has("AF") || value.has("DPartRoot")) needs.add("pdf2", 20);
        if (catalogVersion(value) >= 20) needs.add("pdf2", 20);
    }
    for (const CosObject::Entry& entry : value.entries()) {
        if (entry.value.isDictionary() || entry.value.isArray()) scan(entry.value, false, needs, depth + 1);
    }
}

} // namespace

std::map<long long, PlannedObject> reach(std::string_view source, XrefTable& table)
{
    std::map<long long, PlannedObject> out;
    for (const long long number : FullWriter::reachable(table)) {
        auto fetched = table.fetch(number);
        if (!fetched) continue;   // `reachable` fetched it; a cache that forgot is not a reachable object
        const XrefEntry* entry = table.find(number);
        PlannedObject planned;
        planned.generation = entry != nullptr && entry->type == XrefEntryType::InFile ? entry->field3 : 0;
        planned.value = std::move(fetched).value().object;
        if (planned.value.isStream()) planned.data = std::string(planned.value.rawStreamData(source));
        planned.value.clearSpansRecursively();
        out.emplace(number, std::move(planned));
    }
    return out;
}

std::string headerOf(std::string_view source)
{
    const std::size_t at = source.substr(0, 1024).find("%PDF-");
    if (at == std::string_view::npos) return "%PDF-1.7";
    std::size_t end = at + 5;
    while (end < source.size() && end < at + 16 && ((source[end] >= '0' && source[end] <= '9') || source[end] == '.'))
        ++end;
    return end > at + 5 ? std::string(source.substr(at, end - at)) : std::string("%PDF-1.7");
}

namespace {

int parseVersion(std::string_view text)
{
    const std::size_t dot = text.find('.');
    if (dot == std::string_view::npos || dot == 0 || dot + 1 >= text.size()) return 0;
    int major = 0;
    int minor = 0;
    if (std::from_chars(text.data(), text.data() + dot, major).ec != std::errc{}) return 0;
    if (std::from_chars(text.data() + dot + 1, text.data() + dot + 2, minor).ec != std::errc{}) return 0;
    if (major < 1 || major > 9) return 0;
    return major * 10 + minor;
}

} // namespace

int versionOf(std::string_view header)
{
    if (header.rfind("%PDF-", 0) != 0) return 0;
    return parseVersion(header.substr(5));
}

int catalogVersion(const CosObject& catalog)
{
    const CosObject& version = catalog.get("Version");
    return version.isName() ? parseVersion(version.text()) : 0;
}

std::vector<long long> pages(const std::map<long long, PlannedObject>& objects, long long root, std::set<long long>* nodes)
{
    std::vector<long long> out;
    const auto catalog = objects.find(root);
    if (catalog == objects.end()) return out;
    const CosObject& top = catalog->second.value.get("Pages");
    if (!top.isReference()) return out;
    std::set<long long> met;
    std::vector<std::pair<long long, int>> pending{{top.reference().number, 0}};
    while (!pending.empty()) {
        const auto [number, depth] = pending.back();
        pending.pop_back();
        if (depth > kMaxTreeDepth || !met.insert(number).second) continue;
        const auto found = objects.find(number);
        if (found == objects.end() || !found->second.value.isDictionary() || found->second.value.isStream()) continue;
        const CosObject& value = found->second.value;
        const CosObject& kids = value.get("Kids");
        if (isName(value.get("Type"), "Pages") || kids.isArray()) {
            if (nodes != nullptr) nodes->insert(number);
            for (auto kid = kids.items().rbegin(); kid != kids.items().rend(); ++kid)
                if (kid->isReference()) pending.emplace_back(kid->reference().number, depth + 1);
        } else {
            out.push_back(number);
        }
    }
    return out;
}

std::vector<long long> pageOrder(const std::map<long long, PlannedObject>& objects, long long root)
{
    std::set<long long> nodes;
    const std::vector<long long> pageList = pages(objects, root, &nodes);
    const std::set<long long> pageSet(pageList.begin(), pageList.end());
    std::vector<long long> order;
    std::set<long long> placed;
    auto place = [&](long long number) {
        if (objects.count(number) != 0 && placed.insert(number).second) order.push_back(number);
    };
    place(root);
    std::vector<long long> found;
    for (const long long page : pageList) {
        std::vector<long long> pending{page};
        while (!pending.empty()) {
            const long long number = pending.back();
            pending.pop_back();
            if (number != page && (pageSet.count(number) != 0 || nodes.count(number) != 0)) continue;
            const auto object = objects.find(number);
            if (object == objects.end() || placed.count(number) != 0) continue;
            place(number);
            found.clear();
            referencesIn(object->second.value, found, number == page);
            for (auto it = found.rbegin(); it != found.rend(); ++it) pending.push_back(*it);
        }
    }
    for (const auto& [number, object] : objects) place(number);
    return order;
}

CosObject remapped(const CosObject& value, const std::map<long long, long long>& numbers)
{
    switch (value.type()) {
    case CosType::Reference: {
        const auto found = numbers.find(value.reference().number);
        return found == numbers.end() ? CosObject::makeNull() : CosObject::makeReference(found->second, 0);
    }
    case CosType::Array: {
        std::vector<CosObject> items;
        items.reserve(value.items().size());
        for (const CosObject& item : value.items()) items.push_back(remapped(item, numbers));
        return CosObject::makeArray(std::move(items));
    }
    case CosType::Dictionary:
    case CosType::Stream: {
        std::vector<CosObject::Entry> entries;
        entries.reserve(value.entries().size());
        for (const CosObject::Entry& entry : value.entries()) entries.push_back({entry.key, remapped(entry.value, numbers)});
        if (value.isStream()) return CosObject::makeStream(std::move(entries), value.streamData());
        return CosObject::makeDictionary(std::move(entries));
    }
    default:
        return value;
    }
}

std::vector<VersionNeed> versionNeeds(const std::map<long long, PlannedObject>& objects, long long root, int version)
{
    std::vector<VersionNeed> out;
    for (const auto& [number, object] : objects) {
        Needs needs;
        needs.object = number;
        scan(object.value, number == root, needs, 0);
        for (const auto& [feature, needed] : needs.found)
            if (needed > version) out.push_back({number, feature, needed});
    }
    return out;
}

VersionPlan planVersion(std::string_view source, const std::map<long long, PlannedObject>& objects, long long root,
                        int target, bool objectStreams)
{
    VersionPlan plan;
    const std::string fileHeader = headerOf(source);
    plan.header = fileHeader;
    plan.pack = objectStreams;
    if (target != 0) {
        if (plan.pack && target < 15) {
            plan.pack = false;
            plan.packingWithheld = true;
        }
        plan.needs = versionNeeds(objects, root, target);
        const bool pdf2Listed = std::any_of(plan.needs.begin(), plan.needs.end(),
                                            [](const VersionNeed& need) { return need.feature == "pdf2"; });
        if (versionOf(fileHeader) >= 20 && !pdf2Listed) plan.needs.push_back({root, "pdf2", 20});
        if (plan.needs.empty()) {
            plan.header = "%PDF-" + std::to_string(target / 10) + '.' + std::to_string(target % 10);
            plan.written = true;
            const auto catalog = objects.find(root);
            plan.dropCatalogVersion = catalog != objects.end() && catalog->second.value.has("Version");
        }
    }
    if (plan.pack && versionOf(plan.header) < 15) plan.header = "%PDF-1.5";
    return plan;
}

CosObject withoutVersion(const CosObject& catalog)
{
    std::vector<CosObject::Entry> entries;
    for (const CosObject::Entry& entry : catalog.entries())
        if (entry.key != "Version") entries.push_back(entry);
    return CosObject::makeDictionary(std::move(entries));
}

bool isSignatureDictionary(const CosObject& value)
{
    if (!value.isDictionary() || value.isStream()) return false;
    const CosObject& type = value.get("Type");
    if (isName(type, "Sig") || isName(type, "DocTimeStamp")) return true;
    return value.has("ByteRange") && value.has("Contents");
}

bool mayPack(const PlannedObject& object)
{
    return !object.value.isStream() && object.generation == 0 && !isSignatureDictionary(object.value);
}

core::Result<PackedStream> pack(const std::vector<std::pair<long long, const CosObject*>>& members)
{
    PackedStream out;
    std::string header;
    std::string body;
    for (const auto& [number, value] : members) {
        header += std::to_string(number) + ' ' + std::to_string(body.size()) + ' ';
        body += serializeObject(*value);
        body += '\n';
        out.members.push_back(number);
    }
    if (!header.empty()) header.back() = '\n';
    const std::string raw = header + body;
    auto encoded = filters::flateEncode(raw);
    if (!encoded)
        return core::Error{core::ErrorCode::Unknown, QLatin1String("error.pdf.writeEncodeFailed"), QString()};
    out.data.assign(encoded.value().begin(), encoded.value().end());
    std::vector<CosObject::Entry> entries;
    entries.push_back({"Type", CosObject::makeName("ObjStm")});
    entries.push_back({"N", CosObject::makeInteger(static_cast<long long>(members.size()))});
    entries.push_back({"First", CosObject::makeInteger(static_cast<long long>(header.size()))});
    entries.push_back({"Filter", CosObject::makeName("FlateDecode")});
    out.dictionary = CosObject::makeStream(std::move(entries), CosStreamData{});
    return out;
}

int bytesFor(long long value)
{
    int bytes = 1;
    while (bytes < 8 && (static_cast<unsigned long long>(value) >> (bytes * 8)) != 0) ++bytes;
    return bytes;
}

XrefStreamRows xrefStreamRows(const std::map<long long, XrefRow>& rows, int minWidth2)
{
    XrefStreamRows out;
    long long widest2 = 0;
    long long widest3 = 0;
    for (const auto& [number, row] : rows) {
        widest2 = std::max(widest2, row.field2);
        widest3 = std::max(widest3, row.field3);
    }
    out.width2 = std::max(minWidth2, bytesFor(widest2));
    out.width3 = bytesFor(widest3);
    for (const auto& run : runsOf(rows)) {
        out.index.push_back(CosObject::makeInteger(run.front().first));
        out.index.push_back(CosObject::makeInteger(static_cast<long long>(run.size())));
        for (const auto& [number, row] : run) {
            out.data += static_cast<char>(row.type);
            appendBigEndian(out.data, row.field2, out.width2);
            appendBigEndian(out.data, row.field3, out.width3);
        }
    }
    return out;
}

std::string classicSection(const std::map<long long, XrefRow>& rows)
{
    std::string out = "xref\n";
    for (const auto& run : runsOf(rows)) {
        out += std::to_string(run.front().first) + ' ' + std::to_string(run.size()) + '\n';
        for (const auto& [number, row] : run) {
            appendPadded(out, row.field2, 10);
            out += ' ';
            appendPadded(out, std::min<long long>(row.field3, 65535), 5);
            out += row.type == 0 ? " f\r\n" : " n\r\n";
        }
    }
    return out;
}

} // namespace rawpage::pdf::cos::writeplan
