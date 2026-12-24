// core/text/FaceLibrary -- see the header. Stage 8c T2 (D8c-3).

#include "core/text/FaceLibrary.h"

#include "core/Log.h"

#include <algorithm>
#include <optional>

namespace rawpage::core::text {

namespace {

// Every read is bounds-checked against the whole buffer: the bytes come from the machine or a test, but a damaged
// face must read as NotAFace, never as a read past the end.
struct Bytes {
    std::string_view data;

    bool has(std::size_t at, std::size_t count) const noexcept
    {
        return at <= data.size() && count <= data.size() - at;
    }
    std::optional<std::uint16_t> u16(std::size_t at) const noexcept
    {
        if (!has(at, 2)) return std::nullopt;
        return static_cast<std::uint16_t>((static_cast<unsigned char>(data[at]) << 8) | static_cast<unsigned char>(data[at + 1]));
    }
    std::optional<std::uint32_t> u32(std::size_t at) const noexcept
    {
        if (!has(at, 4)) return std::nullopt;
        std::uint32_t value = 0;
        for (std::size_t i = 0; i < 4; ++i) value = (value << 8) | static_cast<unsigned char>(data[at + i]);
        return value;
    }
};

constexpr std::uint32_t tag(char a, char b, char c, char d) noexcept
{
    return (static_cast<std::uint32_t>(static_cast<unsigned char>(a)) << 24)
         | (static_cast<std::uint32_t>(static_cast<unsigned char>(b)) << 16)
         | (static_cast<std::uint32_t>(static_cast<unsigned char>(c)) << 8) | static_cast<unsigned char>(d);
}

struct Table {
    std::size_t offset = 0;
    std::size_t length = 0;
};

// The table `wanted` of a single sfnt (TrueType or OpenType; a collection is the source's to split, as
// `pdf/ops/FontSubsetter::sfntFace` does for Stage 8 T11).
std::optional<Table> findTable(const Bytes& bytes, std::uint32_t wanted)
{
    const auto version = bytes.u32(0);
    if (!version) return std::nullopt;
    if (*version != 0x00010000u && *version != tag('O', 'T', 'T', 'O') && *version != tag('t', 'r', 'u', 'e'))
        return std::nullopt;
    const auto count = bytes.u16(4);
    if (!count) return std::nullopt;
    for (std::size_t i = 0; i < *count; ++i) {
        const std::size_t record = 12 + 16 * i;
        const auto name = bytes.u32(record);
        const auto offset = bytes.u32(record + 8);
        const auto length = bytes.u32(record + 12);
        if (!name || !offset || !length) return std::nullopt;
        if (*name != wanted) continue;
        if (!bytes.has(*offset, *length)) return std::nullopt;
        return Table{*offset, *length};
    }
    return std::nullopt;
}

// No face maps more characters than Unicode has; a cmap claiming more is damaged.
constexpr std::size_t kMostMapped = 0x110000;

bool readFormat12(const Bytes& bytes, std::size_t at, int glyphCount, std::vector<std::pair<char32_t, std::uint16_t>>& into)
{
    const auto groups = bytes.u32(at + 12);
    if (!groups || !bytes.has(at + 16, static_cast<std::size_t>(*groups) * 12)) return false;
    for (std::size_t g = 0; g < *groups; ++g) {
        const std::size_t group = at + 16 + 12 * g;
        const std::uint32_t first = *bytes.u32(group);
        const std::uint32_t last = *bytes.u32(group + 4);
        const std::uint32_t glyph = *bytes.u32(group + 8);
        if (last < first || last > 0x10FFFFu) return false;
        if (into.size() + (last - first + 1) > kMostMapped) return false;
        for (std::uint32_t c = first; c <= last; ++c) {
            const std::uint32_t id = glyph + (c - first);
            if (id != 0 && id < static_cast<std::uint32_t>(glyphCount))
                into.emplace_back(static_cast<char32_t>(c), static_cast<std::uint16_t>(id));
        }
    }
    return true;
}

bool readFormat4(const Bytes& bytes, std::size_t at, int glyphCount, std::vector<std::pair<char32_t, std::uint16_t>>& into)
{
    const auto doubled = bytes.u16(at + 6);
    if (!doubled || *doubled == 0 || (*doubled % 2) != 0) return false;
    const std::size_t segments = *doubled / 2;
    const std::size_t ends = at + 14;
    const std::size_t starts = ends + *doubled + 2;
    const std::size_t deltas = starts + *doubled;
    const std::size_t ranges = deltas + *doubled;
    if (!bytes.has(ends, *doubled) || !bytes.has(ranges, *doubled)) return false;
    // Segments of a sound subtable do not overlap, so together they span at most the BMP; more is damage, and
    // overlapping segments are how a damaged one would make this loop run for billions of characters.
    std::size_t spanned = 0;
    for (std::size_t s = 0; s < segments; ++s) {
        const std::uint16_t last = *bytes.u16(ends + 2 * s);
        const std::uint16_t first = *bytes.u16(starts + 2 * s);
        const std::uint16_t delta = *bytes.u16(deltas + 2 * s);
        const std::uint16_t rangeOffset = *bytes.u16(ranges + 2 * s);
        if (last < first) return false;
        spanned += static_cast<std::size_t>(last - first) + 1;
        if (spanned > 0x10000u) return false;
        for (std::uint32_t c = first; c <= last; ++c) {
            if (c == 0xFFFFu) break;   // the closing segment's sentinel maps nothing
            std::uint32_t id = 0;
            if (rangeOffset == 0) {
                id = (c + delta) & 0xFFFFu;
            } else {
                const std::size_t where = ranges + 2 * s + rangeOffset + 2 * (c - first);
                const auto raw = bytes.u16(where);
                if (!raw) return false;
                id = *raw == 0 ? 0 : ((*raw + delta) & 0xFFFFu);
            }
            if (id != 0 && id < static_cast<std::uint32_t>(glyphCount))
                into.emplace_back(static_cast<char32_t>(c), static_cast<std::uint16_t>(id));
        }
    }
    return true;
}

} // namespace

const char* faceAbsenceName(FaceAbsence absence) noexcept
{
    switch (absence) {
    case FaceAbsence::None:      return "none";
    case FaceAbsence::NoSource:  return "no source";
    case FaceAbsence::NotFound:  return "not found";
    case FaceAbsence::NotAFace:  return "not a face";
    case FaceAbsence::Forbidden: return "fsType forbids embedding";
    }
    return "?";
}

bool fsTypePermitsSubsetEmbedding(unsigned fsType) noexcept
{
    // pdf/ops/OptimizeOps.cpp's rule for an embedded subset, word for word (Stage 8 T8): restricted licence with no
    // less restrictive bit beside it, bitmap embedding only, or no subsetting.
    return !((fsType & 0x000fu) == 0x0002u || (fsType & 0x0200u) != 0 || (fsType & 0x0100u) != 0);
}

std::shared_ptr<const Face> Face::read(QString family, std::string_view bytes, FaceAbsence* why)
{
    auto refuse = [why](FaceAbsence reason) -> std::shared_ptr<const Face> {
        if (why != nullptr) *why = reason;
        return nullptr;
    };
    std::shared_ptr<Face> face(new Face);
    face->family_ = std::move(family);
    face->byteCount_ = bytes.size();
    const Bytes data{bytes};

    const auto maxp = findTable(data, tag('m', 'a', 'x', 'p'));
    const auto head = findTable(data, tag('h', 'e', 'a', 'd'));
    const auto cmap = findTable(data, tag('c', 'm', 'a', 'p'));
    if (!maxp || !head || !cmap) return refuse(FaceAbsence::NotAFace);
    const auto glyphs = data.u16(maxp->offset + 4);
    const auto unitsPerEm = data.u16(head->offset + 18);
    if (!glyphs || *glyphs == 0 || !unitsPerEm || *unitsPerEm == 0) return refuse(FaceAbsence::NotAFace);
    face->glyphCount_ = *glyphs;
    face->unitsPerEm_ = *unitsPerEm;

    if (const auto os2 = findTable(data, tag('O', 'S', '/', '2'))) {
        const auto fsType = data.u16(os2->offset + 8);
        if (!fsType) return refuse(FaceAbsence::NotAFace);
        face->fsType_ = *fsType;
    }
    if (!fsTypePermitsSubsetEmbedding(face->fsType_)) return refuse(FaceAbsence::Forbidden);

    // The Unicode subtable to read: the whole of Unicode first -- Windows' (3,10), then Unicode's own (0,4 / 0,6) --
    // then the BMP, Windows' (3,1) and Unicode's (0,3 and older). A symbol face's (3,0) maps private-use codes and is
    // not Unicode text.
    const auto subtables = data.u16(cmap->offset + 2);
    if (!subtables) return refuse(FaceAbsence::NotAFace);
    int bestRank = 0;
    std::size_t bestAt = 0;
    int bestFormat = 0;
    for (std::size_t i = 0; i < *subtables; ++i) {
        const std::size_t record = cmap->offset + 4 + 8 * i;
        const auto platform = data.u16(record);
        const auto encoding = data.u16(record + 2);
        const auto offset = data.u32(record + 4);
        if (!platform || !encoding || !offset) return refuse(FaceAbsence::NotAFace);
        const std::size_t at = cmap->offset + *offset;
        const auto format = data.u16(at);
        if (!format) continue;
        int rank = 0;
        if (*format == 12 && *platform == 3 && *encoding == 10) rank = 4;
        else if (*format == 12 && *platform == 0) rank = 3;
        else if (*format == 4 && *platform == 3 && *encoding == 1) rank = 2;
        else if (*format == 4 && *platform == 0) rank = 1;
        if (rank > bestRank) {
            bestRank = rank;
            bestAt = at;
            bestFormat = *format;
        }
    }
    if (bestRank == 0) return refuse(FaceAbsence::NotAFace);
    const bool read = bestFormat == 12 ? readFormat12(data, bestAt, face->glyphCount_, face->map_)
                                       : readFormat4(data, bestAt, face->glyphCount_, face->map_);
    if (!read || face->map_.empty()) return refuse(FaceAbsence::NotAFace);
    face->cmapFormat_ = bestFormat;
    std::sort(face->map_.begin(), face->map_.end());
    face->map_.erase(std::unique(face->map_.begin(), face->map_.end(),
                                 [](const auto& a, const auto& b) { return a.first == b.first; }),
                     face->map_.end());
    if (why != nullptr) *why = FaceAbsence::None;
    return face;
}

unsigned Face::glyphFor(char32_t c) const noexcept
{
    const auto it = std::lower_bound(map_.begin(), map_.end(), c,
                                     [](const std::pair<char32_t, std::uint16_t>& entry, char32_t wanted) {
                                         return entry.first < wanted;
                                     });
    return it != map_.end() && it->first == c ? it->second : 0u;
}

FaceLibrary::FaceLibrary(EngineFontSource source) : source_(std::move(source)) {}

Result<std::string> FaceLibrary::askLocked(const QString& family)
{
    ++sourceCalls_;
    FontFaceRequest request;
    request.family = family;
    request.exactFamily = true;
    return source_(request);
}

FaceLibrary::Entry& FaceLibrary::entryLocked(const QString& family)
{
    const auto found = entries_.find(family);
    if (found != entries_.end()) return found->second;

    Entry entry;
    if (!source_) {
        entry.absence = FaceAbsence::NoSource;
    } else {
        auto bytes = askLocked(family);
        if (!bytes || bytes.value().empty()) {
            entry.absence = FaceAbsence::NotFound;
        } else {
            entry.face = Face::read(family, bytes.value(), &entry.absence);
        }
    }
    if (entry.face) {
        RAWPAGE_LOG_INFO(LogSubsystem::Render)
            << "faces:" << family << "--" << static_cast<qint64>(entry.face->byteCount()) << "bytes, fsType"
            << static_cast<int>(entry.face->fsType()) << ", cmap format" << entry.face->cmapFormat() << ","
            << static_cast<qint64>(entry.face->mappedCount()) << "characters";
    } else {
        RAWPAGE_LOG_INFO(LogSubsystem::Render) << "faces:" << family << "-- absent:" << faceAbsenceName(entry.absence);
    }
    return entries_.emplace(family, std::move(entry)).first->second;
}

std::shared_ptr<const Face> FaceLibrary::face(const QString& family)
{
    const std::lock_guard<std::mutex> guard(mutex_);
    return entryLocked(family).face;
}

FaceAbsence FaceLibrary::absence(const QString& family)
{
    const std::lock_guard<std::mutex> guard(mutex_);
    return entryLocked(family).absence;
}

std::shared_ptr<const std::string> FaceLibrary::bytes(const QString& family)
{
    const std::lock_guard<std::mutex> guard(mutex_);
    Entry& entry = entryLocked(family);
    if (!entry.face) return nullptr;
    if (entry.bytes) return entry.bytes;
    auto bytes = askLocked(family);
    // The same face or none: a coverage read from other bytes would not describe these.
    if (!bytes || bytes.value().size() != entry.face->byteCount()) {
        RAWPAGE_LOG_WARNING(LogSubsystem::Render) << "faces:" << family << "-- its bytes changed since its coverage was read";
        return nullptr;
    }
    entry.bytes = std::make_shared<const std::string>(std::move(bytes.value()));
    return entry.bytes;
}

int FaceLibrary::sourceCalls() const
{
    const std::lock_guard<std::mutex> guard(mutex_);
    return sourceCalls_;
}

} // namespace rawpage::core::text
