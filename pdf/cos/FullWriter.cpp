// pdf/cos/FullWriter -- implementation. Stage 7 T6. The header says what is written, what is dropped and why a
// dropped number keeps its generation.

#include "pdf/cos/FullWriter.h"

#include "pdf/cos/IncrementalWriter.h"
#include "pdf/cos/XrefTable.h"
#include "pdf/cos/filters/FlateFilter.h"

#include <QByteArrayView>
#include <QCryptographicHash>

#include <algorithm>
#include <map>
#include <optional>
#include <set>

namespace rawpage::pdf::cos {
namespace {

core::Error writeError(core::ErrorCode code, const char* key, long long detail = -1)
{
    return core::Error{code, QLatin1String(key),
                       detail >= 0 ? QString::number(static_cast<qlonglong>(detail)) : QString()};
}

bool inUse(const XrefEntry* entry) noexcept
{
    return entry != nullptr && entry->type != XrefEntryType::Free;
}

// Every reference inside `value`, the stream's `/Length` excepted (the header says why). The parser bounds a
// value's depth (`Parser::kMaxDepth`), so the recursion is bounded too.
void referencesIn(const CosObject& value, std::vector<long long>& out)
{
    switch (value.type()) {
    case CosType::Reference:
        out.push_back(value.reference().number);
        return;
    case CosType::Array:
        for (const CosObject& item : value.items()) referencesIn(item, out);
        return;
    case CosType::Dictionary:
    case CosType::Stream:
        for (const CosObject::Entry& entry : value.entries()) {
            if (value.isStream() && entry.key == "Length") continue;
            referencesIn(entry.value, out);
        }
        return;
    default:
        return;
    }
}

// The walk, and the fetched objects it met, so the rewrite does not fetch each object twice.
std::map<long long, IndirectObject> reachableObjects(XrefTable& table)
{
    std::map<long long, IndirectObject> reached;
    std::vector<long long> pending;
    for (const char* key : {"Root", "Info"}) {
        const CosObject* named = table.trailer().find(key);
        if (named != nullptr && named->isReference()) pending.push_back(named->reference().number);
    }
    std::vector<long long> found;
    while (!pending.empty()) {
        const long long number = pending.back();
        pending.pop_back();
        if (number <= 0 || reached.count(number) != 0 || !inUse(table.find(number))) continue;
        auto fetched = table.fetch(number);
        if (!fetched) continue;   // nothing a reader resolves either: not reached
        found.clear();
        referencesIn(fetched.value().object, found);
        reached.emplace(number, std::move(fetched).value());
        for (const long long next : found) {
            if (reached.count(next) == 0) pending.push_back(next);
        }
    }
    return reached;
}

// `%PDF-1.x` from the file's first kilobyte, which is where ISO 32000-1 7.5.2 lets a reader look for it.
std::string headerOf(std::string_view source)
{
    const std::size_t at = source.substr(0, 1024).find("%PDF-");
    if (at == std::string_view::npos) return "%PDF-1.7";
    std::size_t end = at + 5;
    while (end < source.size() && end < at + 16
           && ((source[end] >= '0' && source[end] <= '9') || source[end] == '.'))
        ++end;
    return end > at + 5 ? std::string(source.substr(at, end - at)) : std::string("%PDF-1.7");
}

void appendPadded(std::string& out, long long value, std::size_t width)
{
    std::string digits = std::to_string(value);
    if (digits.size() < width) out.append(width - digits.size(), '0');
    out += digits;
}

struct Row {
    bool free = true;
    long long offset = 0;       // in use: where its header begins
    long long generation = 0;
    long long nextFree = 0;     // free: the next free number
};

} // namespace

std::vector<long long> FullWriter::reachable(XrefTable& table)
{
    std::vector<long long> out;
    for (const auto& [number, object] : reachableObjects(table)) out.push_back(number);
    return out;
}

core::Result<FullRewrite> FullWriter::rewrite(std::string_view source, XrefTable& table)
{
    if (table.source().data() != source.data() || table.source().size() != source.size())
        return writeError(core::ErrorCode::InvalidArgument, "error.pdf.writeWrongBuffer");
    if (table.isEncrypted())
        return writeError(core::ErrorCode::Unsupported, "error.pdf.encrypted");
    const CosObject& root = table.trailer().get("Root");
    if (!root.isReference())
        return writeError(core::ErrorCode::ParseFailure, "error.pdf.writeNoRoot");

    std::map<long long, IndirectObject> reached = reachableObjects(table);
    if (reached.count(root.reference().number) == 0)
        return writeError(core::ErrorCode::NotFound, "error.pdf.objectMissing", root.reference().number);

    FullRewrite out;
    std::string& bytes = out.bytes;
    bytes = headerOf(source);
    bytes += "\n%\xE2\xE3\xCF\xD3\n";

    // The objects, in number order, each at the number and generation it has.
    std::map<long long, Row> rows;
    for (auto& [number, fetched] : reached) {
        const XrefEntry* entry = table.find(number);
        const long long generation = entry->type == XrefEntryType::InFile ? entry->field3 : 0;
        CosObject value = std::move(fetched.object);
        value.clearSpansRecursively();
        std::optional<std::string> data;
        if (value.isStream()) data = std::string(value.rawStreamData(source));
        rows[number] = Row{false, static_cast<long long>(bytes.size()), generation, 0};
        bytes += serializeIndirect(number, generation, value, data);
        out.kept.push_back(number);
    }

    // `/Size`: one past the largest number in use, dropped ones included (the header: a number an undo may revive
    // is never one a later edit allocates). The rows: 0, every number in use, every number the table listed free.
    long long largest = 0;
    for (const auto& [number, entry] : table.entries()) {
        if (number <= 0 || number > kMaxObjectNumber) continue;
        if (entry.type != XrefEntryType::Free) {
            largest = std::max(largest, number);
            if (rows.count(number) == 0) {
                rows[number] = Row{true, 0, entry.type == XrefEntryType::InFile ? entry.field3 : 0, 0};
                out.dropped.push_back(number);
            }
        }
    }
    out.size = largest + 1;
    for (const auto& [number, entry] : table.entries()) {
        if (number <= 0 || number >= out.size || entry.type != XrefEntryType::Free || rows.count(number) != 0) continue;
        rows[number] = Row{true, 0, std::min<long long>(entry.field3, 65535), 0};
    }
    rows[0] = Row{true, 0, 65535, 0};
    // The free list, ascending, ending back at 0 (ISO 32000-1 7.5.4).
    {
        long long previous = 0;
        for (auto& [number, row] : rows) {
            if (!row.free || number == 0) continue;
            rows[previous].nextFree = number;
            previous = number;
        }
        rows[previous].nextFree = 0;
    }

    const std::size_t sectionOffset = bytes.size();
    std::string section = "xref\n";
    for (auto it = rows.begin(); it != rows.end();) {
        auto end = it;
        long long count = 0;
        while (end != rows.end() && end->first == it->first + count) {
            ++end;
            ++count;
        }
        section += std::to_string(it->first) + ' ' + std::to_string(count) + '\n';
        for (; it != end; ++it) {
            const Row& row = it->second;
            appendPadded(section, row.free ? row.nextFree : row.offset, 10);
            section += ' ';
            appendPadded(section, row.generation, 5);
            section += row.free ? " f\r\n" : " n\r\n";
        }
    }
    bytes += section;

    // The `/ID`: its first element kept, its second a hash of everything written before the trailer.
    std::string firstId;
    const CosObject& id = table.trailer().get("ID");
    if (id.isArray() && !id.items().empty() && id.items()[0].isString()) firstId = id.items()[0].text();
    QCryptographicHash hash(QCryptographicHash::Md5);
    hash.addData(QByteArrayView(firstId.data(), static_cast<qsizetype>(firstId.size())));
    hash.addData(QByteArrayView(bytes.data(), static_cast<qsizetype>(bytes.size())));
    const QByteArray digest = hash.result();
    const std::string second(digest.constData(), static_cast<std::size_t>(digest.size()));

    std::vector<CosObject::Entry> trailer;
    trailer.push_back({"Size", CosObject::makeInteger(out.size)});
    trailer.push_back({"Root", root});
    const CosObject* info = table.trailer().find("Info");
    if (info != nullptr && info->isReference() && rows.count(info->reference().number) != 0
        && !rows[info->reference().number].free)
        trailer.push_back({"Info", *info});
    trailer.push_back({"ID", CosObject::makeArray({CosObject::makeString(firstId.empty() ? second : firstId, StringForm::Hex),
                                                   CosObject::makeString(second, StringForm::Hex)})});
    bytes += "trailer\n";
    bytes += serializeObject(CosObject::makeDictionary(std::move(trailer)));
    bytes += "\nstartxref\n" + std::to_string(sectionOffset) + "\n%%EOF\n";
    return out;
}

// ---------------------------------------------------------------------------------------------
// Stage 8 T4 (D8-4): the options. `WriteOptions{}` goes to the rewrite above and nowhere else.
// ---------------------------------------------------------------------------------------------

core::Result<FullRewrite> FullWriter::rewrite(std::string_view source, XrefTable& table, const WriteOptions& options)
{
    if (options == WriteOptions{}) {
        auto plain = rewrite(source, table);
        if (plain) plain.value().header = headerOf(source);
        return plain;
    }
    if (options.version != 0 && (options.version < 14 || options.version > 17))
        return writeError(core::ErrorCode::InvalidArgument, "error.pdf.writeBadVersion", options.version);
    if (table.source().data() != source.data() || table.source().size() != source.size())
        return writeError(core::ErrorCode::InvalidArgument, "error.pdf.writeWrongBuffer");
    if (table.isEncrypted())
        return writeError(core::ErrorCode::Unsupported, "error.pdf.encrypted");
    const CosObject& root = table.trailer().get("Root");
    if (!root.isReference())
        return writeError(core::ErrorCode::ParseFailure, "error.pdf.writeNoRoot");
    const long long rootNumber = root.reference().number;

    std::map<long long, PlannedObject> objects = writeplan::reach(source, table);
    if (objects.count(rootNumber) == 0)
        return writeError(core::ErrorCode::NotFound, "error.pdf.objectMissing", rootNumber);
    long long infoNumber = -1;
    if (const CosObject* info = table.trailer().find("Info");
        info != nullptr && info->isReference() && objects.count(info->reference().number) != 0)
        infoNumber = info->reference().number;

    const writeplan::VersionPlan version =
        writeplan::planVersion(source, objects, rootNumber, options.version, options.objectStreams);
    FullRewrite out;
    out.header = version.header;
    out.versionWritten = version.written;
    out.versionNeeds = version.needs;
    out.packingWithheld = version.packingWithheld;

    // The numbers: the file's own, or dense in page order.
    std::map<long long, long long> numbers;
    if (options.renumber) {
        long long next = 1;
        for (const long long old : writeplan::pageOrder(objects, rootNumber)) numbers[old] = next++;
        out.renumbered = numbers;
    } else {
        for (const auto& [old, object] : objects) numbers[old] = old;
    }

    std::map<long long, PlannedObject> written;
    for (auto& [old, object] : objects) {
        PlannedObject planned;
        planned.generation = options.renumber ? 0 : object.generation;
        planned.value = options.renumber ? writeplan::remapped(object.value, numbers) : std::move(object.value);
        if (old == rootNumber && version.dropCatalogVersion) planned.value = writeplan::withoutVersion(planned.value);
        planned.data = std::move(object.data);
        written.emplace(numbers.at(old), std::move(planned));
        out.kept.push_back(old);
    }

    // The rows a number keeps without the object: as the rewrite above when numbers are kept, none when renumbered.
    std::map<long long, writeplan::XrefRow> rows;
    long long size = 0;
    std::set<long long> named;   // numbers at or past /Size that a written object names: never given to a new object
    if (!options.renumber) {
        long long largest = 0;
        for (const auto& [number, entry] : table.entries()) {
            if (number <= 0 || number > kMaxObjectNumber || entry.type == XrefEntryType::Free) continue;
            largest = std::max(largest, number);
            if (written.count(number) == 0) {
                rows[number] = {0, 0, entry.type == XrefEntryType::InFile ? entry.field3 : 0};
                out.dropped.push_back(number);
            }
        }
        size = largest + 1;
        // A NUMBER A WRITTEN OBJECT NAMES AND NOTHING DEFINES (Stage 8 guide I-20): a dangling `5 0 R` means null, and
        // an object stream or cross-reference stream this copy adds must not take its number and give it a meaning --
        // a cut file's copy, packed with its numbers kept, reached its own object stream through one. So the numbers
        // the new objects take, from `/Size` up, skip every number a written object names (`named`, below) -- skipped
        // rather than raised past, so a hostile reference near the largest number allowed does not push them out of it.
        std::vector<const CosObject*> stack;
        for (const auto& [number, planned] : written) {
            stack.assign(1, &planned.value);
            while (!stack.empty()) {
                const CosObject* value = stack.back();
                stack.pop_back();
                if (value->isReference() && value->reference().number >= size) named.insert(value->reference().number);
                for (const CosObject& item : value->items()) stack.push_back(&item);
                for (const CosObject::Entry& entry : value->entries()) stack.push_back(&entry.value);
            }
        }
        for (const auto& [number, entry] : table.entries()) {
            if (number <= 0 || number >= size || entry.type != XrefEntryType::Free || rows.count(number) != 0
                || written.count(number) != 0)
                continue;
            rows[number] = {0, 0, std::min<long long>(entry.field3, 65535)};
        }
    } else {
        for (const auto& [number, entry] : table.entries())
            if (number > 0 && number <= kMaxObjectNumber && entry.type != XrefEntryType::Free && numbers.count(number) == 0)
                out.dropped.push_back(number);
        size = static_cast<long long>(written.size()) + 1;
    }
    rows[0] = {0, 0, 65535};

    std::string& bytes = out.bytes;
    bytes = version.header;
    bytes += "\n%\xE2\xE3\xCF\xD3\n";
    long long nextNumber = size;
    auto take = [&nextNumber, &named]() {
        while (named.count(nextNumber) != 0) ++nextNumber;
        return nextNumber++;
    };
    std::vector<std::pair<long long, const CosObject*>> group;
    auto flush = [&]() -> core::Status {
        if (group.empty()) return core::Status{};
        auto stream = writeplan::pack(group);
        if (!stream) return stream.error();
        const long long streamNumber = take();
        rows[streamNumber] = {1, static_cast<long long>(bytes.size()), 0};
        bytes += serializeIndirect(streamNumber, 0, stream.value().dictionary, stream.value().data);
        for (std::size_t i = 0; i < group.size(); ++i)
            rows[group[i].first] = {2, streamNumber, static_cast<long long>(i)};
        out.packed += static_cast<long long>(group.size());
        ++out.objectStreams;
        group.clear();
        return core::Status{};
    };
    for (const auto& [number, planned] : written) {
        if (version.pack && writeplan::mayPack(planned)) continue;
        rows[number] = {1, static_cast<long long>(bytes.size()), planned.generation};
        bytes += serializeIndirect(number, planned.generation, planned.value, planned.data);
    }
    if (version.pack) {
        for (const auto& [number, planned] : written) {
            if (!writeplan::mayPack(planned)) continue;
            group.emplace_back(number, &planned.value);
            if (static_cast<int>(group.size()) == writeplan::kObjectsPerStream) {
                if (core::Status done = flush(); !done) return done.error();
            }
        }
        if (core::Status done = flush(); !done) return done.error();
    }

    // The free list, ascending, ending back at 0 (ISO 32000-1 7.5.4).
    {
        long long previous = 0;
        for (auto& [number, row] : rows) {
            if (row.type != 0 || number == 0) continue;
            rows[previous].field2 = number;
            previous = number;
        }
        rows[previous].field2 = 0;
    }

    std::string firstId;
    const CosObject& id = table.trailer().get("ID");
    if (id.isArray() && !id.items().empty() && id.items()[0].isString()) firstId = id.items()[0].text();
    QCryptographicHash hash(QCryptographicHash::Md5);
    hash.addData(QByteArrayView(firstId.data(), static_cast<qsizetype>(firstId.size())));
    hash.addData(QByteArrayView(bytes.data(), static_cast<qsizetype>(bytes.size())));
    const QByteArray digest = hash.result();
    const std::string second(digest.constData(), static_cast<std::size_t>(digest.size()));

    auto trailerEntries = [&](long long declaredSize) {
        std::vector<CosObject::Entry> entries;
        entries.push_back({"Size", CosObject::makeInteger(declaredSize)});
        entries.push_back({"Root", options.renumber ? CosObject::makeReference(numbers.at(rootNumber), 0) : root});
        if (infoNumber > 0) {
            entries.push_back({"Info", options.renumber ? CosObject::makeReference(numbers.at(infoNumber), 0)
                                                        : *table.trailer().find("Info")});
        }
        entries.push_back({"ID", CosObject::makeArray({CosObject::makeString(firstId.empty() ? second : firstId, StringForm::Hex),
                                                       CosObject::makeString(second, StringForm::Hex)})});
        return entries;
    };

    const std::size_t sectionOffset = bytes.size();
    if (!version.pack) {
        out.size = std::max(size, nextNumber);
        bytes += writeplan::classicSection(rows);
        bytes += "trailer\n";
        bytes += serializeObject(CosObject::makeDictionary(trailerEntries(out.size)));
        bytes += '\n';
    } else {
        const long long xrefNumber = take();
        out.size = nextNumber;
        rows[xrefNumber] = {1, static_cast<long long>(sectionOffset), 0};
        const writeplan::XrefStreamRows table2 = writeplan::xrefStreamRows(rows);
        auto encoded = filters::flateEncode(table2.data);
        if (!encoded) return writeError(core::ErrorCode::Unknown, "error.pdf.writeEncodeFailed");
        std::vector<CosObject::Entry> entries;
        entries.push_back({"Type", CosObject::makeName("XRef")});
        for (CosObject::Entry& entry : trailerEntries(out.size)) entries.push_back(std::move(entry));
        entries.push_back({"W", CosObject::makeArray({CosObject::makeInteger(1), CosObject::makeInteger(table2.width2),
                                                      CosObject::makeInteger(table2.width3)})});
        entries.push_back({"Index", CosObject::makeArray(table2.index)});
        entries.push_back({"Filter", CosObject::makeName("FlateDecode")});
        bytes += serializeIndirect(xrefNumber, 0, CosObject::makeStream(std::move(entries), CosStreamData{}),
                                   std::string(encoded.value().begin(), encoded.value().end()));
    }
    bytes += "startxref\n" + std::to_string(sectionOffset) + "\n%%EOF\n";
    return out;
}

} // namespace rawpage::pdf::cos
