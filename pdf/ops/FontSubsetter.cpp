// pdf/ops/FontSubsetter -- implementation. Stage 8 T8, D8-15. The header says what is kept and why.

#include "pdf/ops/FontSubsetter.h"

#include "core/doc/TypedText.h"

#include <hb-subset.h>
#include <hb.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdint>
#include <cstring>
#include <utility>

namespace rawpage::pdf::ops {
namespace {

core::Error refused(QString what) { return core::Error{core::ErrorCode::Unsupported, QLatin1String("error.font.refused"), std::move(what)}; }

unsigned be16(std::string_view data, std::size_t at)
{
    if (at + 2 > data.size()) return 0;
    return (static_cast<unsigned>(static_cast<unsigned char>(data[at])) << 8) | static_cast<unsigned char>(data[at + 1]);
}
std::uint32_t be32(std::string_view data, std::size_t at)
{
    if (at + 4 > data.size()) return 0;
    return (static_cast<std::uint32_t>(be16(data, at)) << 16) | be16(data, at + 2);
}
std::uint32_t beN(std::string_view data, std::size_t at, int size)
{
    std::uint32_t out = 0;
    for (int i = 0; i < size; ++i) {
        if (at + static_cast<std::size_t>(i) >= data.size()) return 0;
        out = (out << 8) | static_cast<unsigned char>(data[at + static_cast<std::size_t>(i)]);
    }
    return out;
}

// ---------------------------------------------------------------------------------------------
// A bare CFF, read as far as the subsetter needs: how many glyphs, whether CID-keyed, and its charset.
// ---------------------------------------------------------------------------------------------
struct Cff {
    unsigned glyphs = 0;
    bool cidKeyed = false;
    std::vector<unsigned> charset;   // glyph -> SID or CID; empty for a predefined charset
};

// An INDEX at `at`: the offsets of its items (count + 1 of them, absolute), and where it ends.
bool readIndex(std::string_view data, std::size_t at, std::vector<std::size_t>& items, std::size_t& end)
{
    items.clear();
    const unsigned count = be16(data, at);
    if (at + 2 > data.size()) return false;
    if (count == 0) {
        end = at + 2;
        return true;
    }
    if (at + 3 > data.size()) return false;
    const int size = static_cast<unsigned char>(data[at + 2]);
    if (size < 1 || size > 4) return false;
    const std::size_t offsets = at + 3;
    const std::size_t base = offsets + (static_cast<std::size_t>(count) + 1) * static_cast<std::size_t>(size) - 1;
    if (base > data.size()) return false;
    for (unsigned i = 0; i <= count; ++i) {
        const std::uint32_t offset = beN(data, offsets + static_cast<std::size_t>(i) * static_cast<std::size_t>(size), size);
        if (offset == 0) return false;
        const std::size_t absolute = base + offset;
        if (absolute > data.size()) return false;
        items.push_back(absolute);
    }
    end = items.back();
    return true;
}

// A Top DICT's operators that matter, by operator: 15 charset, 16 encoding, 17 CharStrings, 1230 ROS.
std::map<int, std::vector<double>> readDict(std::string_view dict)
{
    std::map<int, std::vector<double>> out;
    std::vector<double> operands;
    std::size_t i = 0;
    while (i < dict.size()) {
        const int b0 = static_cast<unsigned char>(dict[i]);
        if (b0 <= 21) {
            int op = b0;
            ++i;
            if (b0 == 12) {
                if (i >= dict.size()) break;
                op = 1200 + static_cast<unsigned char>(dict[i]);
                ++i;
            }
            out[op] = operands;
            operands.clear();
        } else if (b0 == 28) {
            operands.push_back(static_cast<double>(static_cast<std::int16_t>(be16(dict, i + 1))));
            i += 3;
        } else if (b0 == 29) {
            operands.push_back(static_cast<double>(static_cast<std::int32_t>(be32(dict, i + 1))));
            i += 5;
        } else if (b0 == 30) {
            ++i;   // a real: nibbles to an `f`; its value matters to none of the four operators
            while (i < dict.size()) {
                const int b = static_cast<unsigned char>(dict[i++]);
                if ((b & 0x0f) == 0x0f || (b >> 4) == 0x0f) break;
            }
            operands.push_back(0.0);
        } else if (b0 >= 32 && b0 <= 246) {
            operands.push_back(b0 - 139);
            ++i;
        } else if (b0 >= 247 && b0 <= 250) {
            if (i + 1 >= dict.size()) break;
            operands.push_back((b0 - 247) * 256 + static_cast<unsigned char>(dict[i + 1]) + 108);
            i += 2;
        } else if (b0 >= 251 && b0 <= 254) {
            if (i + 1 >= dict.size()) break;
            operands.push_back(-(b0 - 251) * 256 - static_cast<unsigned char>(dict[i + 1]) - 108);
            i += 2;
        } else {
            ++i;   // 22 ... 27, 31, 255: reserved
        }
    }
    return out;
}

std::optional<Cff> readCff(std::string_view data)
{
    if (data.size() < 4 || data[0] != 1) return std::nullopt;
    const std::size_t header = static_cast<unsigned char>(data[2]);
    std::vector<std::size_t> names, dicts;
    std::size_t end = 0;
    if (!readIndex(data, header, names, end) || names.size() < 2) return std::nullopt;
    if (!readIndex(data, end, dicts, end) || dicts.size() < 2) return std::nullopt;
    const auto top = readDict(data.substr(dicts[0], dicts[1] - dicts[0]));
    Cff out;
    out.cidKeyed = top.count(1230) != 0;
    const auto charStrings = top.find(17);
    if (charStrings == top.end() || charStrings->second.empty()) return std::nullopt;
    std::vector<std::size_t> glyphs;
    const auto at = static_cast<std::size_t>(charStrings->second.back());
    if (at >= data.size() || !readIndex(data, at, glyphs, end) || glyphs.size() < 2) return std::nullopt;
    out.glyphs = static_cast<unsigned>(glyphs.size() - 1);
    const auto charset = top.find(15);
    const std::size_t offset = charset == top.end() || charset->second.empty() ? 0 : static_cast<std::size_t>(charset->second.back());
    if (offset <= 2) return out;   // a predefined charset (ISOAdobe, Expert, ExpertSubset)
    if (offset >= data.size()) return std::nullopt;
    out.charset.assign(1, 0);
    const int format = static_cast<unsigned char>(data[offset]);
    std::size_t p = offset + 1;
    while (out.charset.size() < out.glyphs) {
        if (format == 0) {
            if (p + 2 > data.size()) return std::nullopt;
            out.charset.push_back(be16(data, p));
            p += 2;
        } else if (format == 1 || format == 2) {
            const std::size_t width = format == 1 ? 3 : 4;
            if (p + width > data.size()) return std::nullopt;
            const unsigned first = be16(data, p);
            const unsigned left = format == 1 ? static_cast<unsigned char>(data[p + 2]) : be16(data, p + 2);
            p += width;
            for (unsigned i = 0; i <= left && out.charset.size() < out.glyphs; ++i) out.charset.push_back(first + i);
        } else {
            return std::nullopt;
        }
    }
    return out;
}

// The sfnt HarfBuzz reads a bare CFF as: the CFF and a `maxp` counting its glyphs.
std::string wrapCff(const std::string& cff, unsigned glyphs)
{
    hb_face_t* builder = hb_face_builder_create();
    hb_blob_t* table = hb_blob_create(cff.data(), static_cast<unsigned>(cff.size()), HB_MEMORY_MODE_READONLY, nullptr, nullptr);
    hb_face_builder_add_table(builder, HB_TAG('C', 'F', 'F', ' '), table);
    hb_blob_destroy(table);
    const std::array<char, 6> maxp{0, 0, 0x50, 0, static_cast<char>((glyphs >> 8) & 0xff), static_cast<char>(glyphs & 0xff)};
    hb_blob_t* count = hb_blob_create(maxp.data(), static_cast<unsigned>(maxp.size()), HB_MEMORY_MODE_DUPLICATE, nullptr, nullptr);
    hb_face_builder_add_table(builder, HB_TAG('m', 'a', 'x', 'p'), count);
    hb_blob_destroy(count);
    hb_blob_t* whole = hb_face_reference_blob(builder);
    unsigned length = 0;
    const char* bytes = hb_blob_get_data(whole, &length);
    std::string out(bytes != nullptr ? bytes : "", length);
    hb_blob_destroy(whole);
    hb_face_destroy(builder);
    return out;
}

// A table's length, without copying it.
unsigned tableLength(hb_face_t* face, hb_tag_t tag)
{
    hb_blob_t* blob = hb_face_reference_table(face, tag);
    const unsigned length = hb_blob_get_length(blob);
    hb_blob_destroy(blob);
    return length;
}

std::string tableOf(hb_face_t* face, hb_tag_t tag)
{
    hb_blob_t* blob = hb_face_reference_table(face, tag);
    unsigned length = 0;
    const char* bytes = hb_blob_get_data(blob, &length);
    std::string out(bytes != nullptr ? bytes : "", length);
    hb_blob_destroy(blob);
    return out;
}

} // namespace

// ---------------------------------------------------------------------------------------------
// FontProgram
// ---------------------------------------------------------------------------------------------
struct FontProgram::Data {
    ProgramKind kind = ProgramKind::Sfnt;
    std::string cff;    // a bare CFF's own bytes
    std::string sfnt;   // what HarfBuzz reads -- or, read in place,
    std::shared_ptr<const std::string> shared;   // the bytes it reads, kept alive
    hb_blob_t* blob = nullptr;
    hb_face_t* face = nullptr;
    hb_font_t* font = nullptr;
    unsigned glyphs = 0;
    bool cidKeyed = false;
    std::map<unsigned, unsigned> glyphOfCid;
    std::string cmap;
    std::map<std::pair<int, int>, std::size_t> subtables;   // (platform, encoding) -> offset in `cmap`

    ~Data()
    {
        if (font != nullptr) hb_font_destroy(font);
        if (face != nullptr) hb_face_destroy(face);
        if (blob != nullptr) hb_blob_destroy(blob);
    }
};

FontProgram::FontProgram(std::unique_ptr<Data> data) : d_(std::move(data)) {}
FontProgram::~FontProgram() = default;
FontProgram::FontProgram(FontProgram&&) noexcept = default;
FontProgram& FontProgram::operator=(FontProgram&&) noexcept = default;

core::Result<FontProgram> FontProgram::read(std::string bytes, ProgramKind kind)
{
    auto data = std::make_unique<Data>();
    data->kind = kind;
    if (kind == ProgramKind::Cff) {
        const std::optional<Cff> cff = readCff(bytes);
        if (!cff || cff->glyphs == 0 || cff->glyphs > 65535) return refused(QStringLiteral("cff"));
        data->cidKeyed = cff->cidKeyed;
        if (cff->cidKeyed) {
            if (cff->charset.empty()) {
                for (unsigned g = 0; g < cff->glyphs; ++g) data->glyphOfCid.emplace(g, g);
            } else {
                for (unsigned g = 0; g < cff->charset.size(); ++g) data->glyphOfCid.emplace(cff->charset[g], g);
            }
        }
        data->cff = std::move(bytes);
        data->sfnt = wrapCff(data->cff, cff->glyphs);
    } else {
        data->sfnt = std::move(bytes);
    }
    const std::string_view sfnt = data->sfnt;   // read before `data` moves: arguments are evaluated in no set order
    return finish(std::move(data), sfnt);
}

core::Result<FontProgram> FontProgram::read(std::shared_ptr<const std::string> sfnt)
{
    if (!sfnt) return refused(QStringLiteral("glyphs"));
    auto data = std::make_unique<Data>();
    data->kind = ProgramKind::Sfnt;
    data->shared = std::move(sfnt);
    const std::string_view bytes = *data->shared;
    return finish(std::move(data), bytes);
}

core::Result<FontProgram> FontProgram::finish(std::unique_ptr<Data> data, std::string_view sfnt)
{
    const ProgramKind kind = data->kind;
    data->blob = hb_blob_create(sfnt.data(), static_cast<unsigned>(sfnt.size()), HB_MEMORY_MODE_READONLY, nullptr, nullptr);
    data->face = hb_face_create(data->blob, 0);
    data->glyphs = hb_face_get_glyph_count(data->face);
    if (data->glyphs == 0) return refused(QStringLiteral("glyphs"));
    if (kind == ProgramKind::Sfnt && tableLength(data->face, HB_TAG('g', 'l', 'y', 'f')) == 0
        && tableLength(data->face, HB_TAG('C', 'F', 'F', ' ')) == 0)
        return refused(QStringLiteral("outlines"));
    data->font = hb_font_create(data->face);
    data->cmap = tableOf(data->face, HB_TAG('c', 'm', 'a', 'p'));
    const std::string_view cmap = data->cmap;
    const unsigned tables = be16(cmap, 2);
    for (unsigned i = 0; i < tables; ++i) {
        const std::size_t record = 4 + static_cast<std::size_t>(i) * 8;
        if (record + 8 > cmap.size()) break;
        const std::uint32_t offset = be32(cmap, record + 4);
        if (offset + 4 > cmap.size()) continue;
        data->subtables.emplace(std::pair<int, int>{static_cast<int>(be16(cmap, record)), static_cast<int>(be16(cmap, record + 2))}, offset);
    }
    return FontProgram(std::move(data));
}

ProgramKind FontProgram::kind() const noexcept { return d_->kind; }
unsigned FontProgram::glyphCount() const noexcept { return d_->glyphs; }
bool FontProgram::cidKeyed() const noexcept { return d_->cidKeyed; }
bool FontProgram::hasGlyf() const noexcept { return tableLength(d_->face, HB_TAG('g', 'l', 'y', 'f')) != 0; }
unsigned FontProgram::unitsPerEm() const noexcept { return hb_face_get_upem(d_->face); }

std::optional<unsigned> FontProgram::fsType() const noexcept
{
    const std::string os2 = tableOf(d_->face, HB_TAG('O', 'S', '/', '2'));
    if (os2.size() < 10) return std::nullopt;
    return be16(os2, 8);
}

std::optional<unsigned> FontProgram::glyphOfCid(unsigned cid) const
{
    const auto found = d_->glyphOfCid.find(cid);
    if (found == d_->glyphOfCid.end()) return std::nullopt;
    return found->second;
}

std::optional<unsigned> FontProgram::glyphOfName(std::string_view name) const
{
    if (name.empty() || name.size() > 255) return std::nullopt;
    hb_codepoint_t glyph = 0;
    if (!hb_font_get_glyph_from_name(d_->font, name.data(), static_cast<int>(name.size()), &glyph)) return std::nullopt;
    if (glyph >= d_->glyphs) return std::nullopt;
    return glyph;
}

std::string FontProgram::glyphName(unsigned glyph) const
{
    std::array<char, 256> buffer{};
    if (!hb_font_get_glyph_name(d_->font, glyph, buffer.data(), static_cast<unsigned>(buffer.size()))) return {};
    return std::string(buffer.data());
}

bool FontProgram::hasCmap(int platform, int encoding) const { return d_->subtables.count({platform, encoding}) != 0; }
bool FontProgram::hasAnyCmap() const { return !d_->subtables.empty(); }

std::optional<unsigned> FontProgram::glyphOfCode(int platform, int encoding, unsigned code) const
{
    const auto found = d_->subtables.find({platform, encoding});
    if (found == d_->subtables.end()) return std::nullopt;
    const std::string_view cmap = d_->cmap;
    const std::size_t at = found->second;
    unsigned glyph = 0;
    switch (be16(cmap, at)) {
    case 0:
        if (code < 256 && at + 6 + code < cmap.size()) glyph = static_cast<unsigned char>(cmap[at + 6 + code]);
        break;
    case 4: {
        if (code > 0xffff) break;
        const unsigned segments = be16(cmap, at + 6) / 2;
        const std::size_t ends = at + 14;
        const std::size_t starts = ends + 2 * static_cast<std::size_t>(segments) + 2;
        const std::size_t deltas = starts + 2 * static_cast<std::size_t>(segments);
        const std::size_t ranges = deltas + 2 * static_cast<std::size_t>(segments);
        for (unsigned s = 0; s < segments; ++s) {
            if (be16(cmap, ends + 2 * static_cast<std::size_t>(s)) < code) continue;
            const unsigned start = be16(cmap, starts + 2 * static_cast<std::size_t>(s));
            if (start > code) break;
            const unsigned delta = be16(cmap, deltas + 2 * static_cast<std::size_t>(s));
            const std::size_t rangeAt = ranges + 2 * static_cast<std::size_t>(s);
            const unsigned range = be16(cmap, rangeAt);
            if (range == 0) {
                glyph = (code + delta) & 0xffffu;
            } else {
                const unsigned raw = be16(cmap, rangeAt + range + 2 * static_cast<std::size_t>(code - start));
                glyph = raw == 0 ? 0 : ((raw + delta) & 0xffffu);
            }
            break;
        }
        break;
    }
    case 6: {
        const unsigned first = be16(cmap, at + 6);
        const unsigned count = be16(cmap, at + 8);
        if (code >= first && code < first + count) glyph = be16(cmap, at + 10 + 2 * static_cast<std::size_t>(code - first));
        break;
    }
    case 12: {
        const std::uint32_t groups = be32(cmap, at + 12);
        for (std::uint32_t g = 0; g < groups && g < 1'000'000; ++g) {
            const std::size_t group = at + 16 + static_cast<std::size_t>(g) * 12;
            if (group + 12 > cmap.size()) break;
            const std::uint32_t low = be32(cmap, group);
            const std::uint32_t high = be32(cmap, group + 4);
            if (code >= low && code <= high) {
                glyph = be32(cmap, group + 8) + (code - low);
                break;
            }
        }
        break;
    }
    default:
        break;
    }
    if (glyph == 0 || glyph >= d_->glyphs) return std::nullopt;
    return glyph;
}

std::optional<int> FontProgram::advance(unsigned glyph) const
{
    if (glyph >= d_->glyphs) return std::nullopt;
    return static_cast<int>(hb_font_get_glyph_h_advance(d_->font, glyph));
}

FontProgram::Metrics FontProgram::metrics() const
{
    const auto s16 = [](std::string_view data, std::size_t at) { return static_cast<int>(static_cast<std::int16_t>(be16(data, at))); };
    Metrics out;
    const std::string head = tableOf(d_->face, HB_TAG('h', 'e', 'a', 'd'));
    if (head.size() >= 44) {
        out.xMin = s16(head, 36);
        out.yMin = s16(head, 38);
        out.xMax = s16(head, 40);
        out.yMax = s16(head, 42);
    }
    const std::string os2 = tableOf(d_->face, HB_TAG('O', 'S', '/', '2'));
    const std::string hhea = tableOf(d_->face, HB_TAG('h', 'h', 'e', 'a'));
    if (hhea.size() >= 8) {
        out.ascent = s16(hhea, 4);
        out.descent = s16(hhea, 6);
    }
    if (out.ascent == 0 && os2.size() >= 72) {
        out.ascent = s16(os2, 68);
        out.descent = s16(os2, 70);
    }
    if (os2.size() >= 6) out.weight = static_cast<int>(be16(os2, 4));
    out.capHeight = os2.size() >= 90 && be16(os2, 0) >= 2 ? s16(os2, 88) : out.ascent;
    if (out.capHeight == 0) out.capHeight = out.ascent;
    const std::string post = tableOf(d_->face, HB_TAG('p', 'o', 's', 't'));
    if (post.size() >= 8) out.italicAngle = static_cast<double>(static_cast<std::int32_t>(be32(post, 4))) / 65536.0;
    return out;
}

std::optional<std::string> sfntFace(std::string_view bytes, unsigned index)
{
    if (bytes.size() < 12) return std::nullopt;
    if (bytes.substr(0, 4) != "ttcf") {
        if (index != 0) return std::nullopt;
        return std::string(bytes);
    }
    const std::uint32_t faces = be32(bytes, 8);
    if (index >= faces) return std::nullopt;
    hb_blob_t* blob = hb_blob_create(bytes.data(), static_cast<unsigned>(bytes.size()), HB_MEMORY_MODE_READONLY, nullptr, nullptr);
    hb_face_t* face = hb_face_create(blob, index);
    hb_face_t* builder = hb_face_builder_create();
    hb_tag_t tags[128];
    unsigned count = 128;
    unsigned total = hb_face_get_table_tags(face, 0, &count, tags);
    std::optional<std::string> out;
    if (total > 0 && total <= 128) {
        for (unsigned i = 0; i < count; ++i) {
            hb_blob_t* table = hb_face_reference_table(face, tags[i]);
            hb_face_builder_add_table(builder, tags[i], table);
            hb_blob_destroy(table);
        }
        hb_blob_t* whole = hb_face_reference_blob(builder);
        unsigned length = 0;
        const char* data = hb_blob_get_data(whole, &length);
        if (data != nullptr && length > 12) out = std::string(data, length);
        hb_blob_destroy(whole);
    }
    hb_face_destroy(builder);
    hb_face_destroy(face);
    hb_blob_destroy(blob);
    return out;
}

bool FontProgram::drawsSomething(unsigned glyph) const
{
    if (glyph >= d_->glyphs) return false;
    hb_glyph_extents_t extents{};
    if (!hb_font_get_glyph_extents(d_->font, glyph, &extents)) return false;
    return extents.width != 0 && extents.height != 0;
}

core::Result<std::string> FontProgram::subset(const std::set<unsigned>& glyphs, Keep keep) const
{
    hb_subset_input_t* input = hb_subset_input_create_or_fail();
    if (input == nullptr) return refused(QStringLiteral("input"));
    hb_set_t* wanted = hb_subset_input_glyph_set(input);
    hb_set_add(wanted, 0);
    for (const unsigned glyph : glyphs)
        if (glyph < d_->glyphs) hb_set_add(wanted, glyph);
    if (keep == Keep::ForReaders) {
        hb_set_t* whole = hb_subset_input_set(input, HB_SUBSET_SETS_NO_SUBSET_TABLE_TAG);
        hb_set_add(whole, HB_TAG('c', 'm', 'a', 'p'));
        hb_set_add(whole, HB_TAG('O', 'S', '/', '2'));
        hb_subset_input_set_flags(input, HB_SUBSET_FLAGS_RETAIN_GIDS
                                             | HB_SUBSET_FLAGS_NOTDEF_OUTLINE | HB_SUBSET_FLAGS_GLYPH_NAMES
                                             | HB_SUBSET_FLAGS_PASSTHROUGH_UNRECOGNIZED | HB_SUBSET_FLAGS_NAME_LEGACY
                                             | HB_SUBSET_FLAGS_NO_PRUNE_UNICODE_RANGES | HB_SUBSET_FLAGS_NO_LAYOUT_CLOSURE
                                             | HB_SUBSET_FLAGS_NO_BIDI_CLOSURE);
    } else {
        hb_set_t* drop = hb_subset_input_set(input, HB_SUBSET_SETS_DROP_TABLE_TAG);
        for (const hb_tag_t tag : {HB_TAG('c', 'm', 'a', 'p'), HB_TAG('G', 'S', 'U', 'B'), HB_TAG('G', 'P', 'O', 'S'),
                                   HB_TAG('G', 'D', 'E', 'F'), HB_TAG('B', 'A', 'S', 'E'), HB_TAG('J', 'S', 'T', 'F'),
                                   HB_TAG('M', 'A', 'T', 'H'), HB_TAG('k', 'e', 'r', 'n'), HB_TAG('m', 'o', 'r', 'x'),
                                   HB_TAG('k', 'e', 'r', 'x'), HB_TAG('v', 'h', 'e', 'a'), HB_TAG('v', 'm', 't', 'x'),
                                   HB_TAG('V', 'O', 'R', 'G'), HB_TAG('E', 'B', 'D', 'T'), HB_TAG('E', 'B', 'L', 'C'),
                                   HB_TAG('E', 'B', 'S', 'C'), HB_TAG('C', 'B', 'D', 'T'), HB_TAG('C', 'B', 'L', 'C'),
                                   HB_TAG('s', 'b', 'i', 'x'), HB_TAG('S', 'V', 'G', ' '), HB_TAG('C', 'O', 'L', 'R'),
                                   HB_TAG('C', 'P', 'A', 'L'), HB_TAG('h', 'd', 'm', 'x'), HB_TAG('L', 'T', 'S', 'H'),
                                   HB_TAG('V', 'D', 'M', 'X'), HB_TAG('D', 'S', 'I', 'G'), HB_TAG('m', 'e', 't', 'a')})
            hb_set_add(drop, tag);
        hb_subset_input_set_flags(input, HB_SUBSET_FLAGS_RETAIN_GIDS | HB_SUBSET_FLAGS_NOTDEF_OUTLINE
                                             | HB_SUBSET_FLAGS_NO_LAYOUT_CLOSURE | HB_SUBSET_FLAGS_NO_BIDI_CLOSURE);
    }
    hb_face_t* cut = hb_subset_or_fail(d_->face, input);
    hb_subset_input_destroy(input);
    if (cut == nullptr) return refused(QStringLiteral("subset"));
    std::string out;
    if (d_->kind == ProgramKind::Cff) {
        out = tableOf(cut, HB_TAG('C', 'F', 'F', ' '));
    } else {
        hb_blob_t* blob = hb_face_reference_blob(cut);
        unsigned length = 0;
        const char* bytes = hb_blob_get_data(blob, &length);
        out.assign(bytes != nullptr ? bytes : "", length);
        hb_blob_destroy(blob);
    }
    hb_face_destroy(cut);
    if (out.empty()) return refused(QStringLiteral("empty"));
    return out;
}

// ---------------------------------------------------------------------------------------------
// Names
// ---------------------------------------------------------------------------------------------
namespace {

// WinAnsiEncoding (ISO 32000-1 Annex D), codes 32 ... 255; empty where it defines nothing.
constexpr std::array<const char*, 224> kWinAnsi = {
    "space", "exclam", "quotedbl", "numbersign", "dollar", "percent", "ampersand", "quotesingle",
    "parenleft", "parenright", "asterisk", "plus", "comma", "hyphen", "period", "slash",
    "zero", "one", "two", "three", "four", "five", "six", "seven",
    "eight", "nine", "colon", "semicolon", "less", "equal", "greater", "question",
    "at", "A", "B", "C", "D", "E", "F", "G", "H", "I", "J", "K", "L", "M", "N", "O",
    "P", "Q", "R", "S", "T", "U", "V", "W", "X", "Y", "Z", "bracketleft", "backslash", "bracketright", "asciicircum", "underscore",
    "grave", "a", "b", "c", "d", "e", "f", "g", "h", "i", "j", "k", "l", "m", "n", "o",
    "p", "q", "r", "s", "t", "u", "v", "w", "x", "y", "z", "braceleft", "bar", "braceright", "asciitilde", "",
    // 128 ... 159
    "Euro", "", "quotesinglbase", "florin", "quotedblbase", "ellipsis", "dagger", "daggerdbl",
    "circumflex", "perthousand", "Scaron", "guilsinglleft", "OE", "", "Zcaron", "",
    "", "quoteleft", "quoteright", "quotedblleft", "quotedblright", "bullet", "endash", "emdash",
    "tilde", "trademark", "scaron", "guilsinglright", "oe", "", "zcaron", "Ydieresis",
    // 160 ... 255
    "space", "exclamdown", "cent", "sterling", "currency", "yen", "brokenbar", "section",
    "dieresis", "copyright", "ordfeminine", "guillemotleft", "logicalnot", "hyphen", "registered", "macron",
    "degree", "plusminus", "twosuperior", "threesuperior", "acute", "mu", "paragraph", "periodcentered",
    "cedilla", "onesuperior", "ordmasculine", "guillemotright", "onequarter", "onehalf", "threequarters", "questiondown",
    "Agrave", "Aacute", "Acircumflex", "Atilde", "Adieresis", "Aring", "AE", "Ccedilla",
    "Egrave", "Eacute", "Ecircumflex", "Edieresis", "Igrave", "Iacute", "Icircumflex", "Idieresis",
    "Eth", "Ntilde", "Ograve", "Oacute", "Ocircumflex", "Otilde", "Odieresis", "multiply",
    "Oslash", "Ugrave", "Uacute", "Ucircumflex", "Udieresis", "Yacute", "Thorn", "germandbls",
    "agrave", "aacute", "acircumflex", "atilde", "adieresis", "aring", "ae", "ccedilla",
    "egrave", "eacute", "ecircumflex", "edieresis", "igrave", "iacute", "icircumflex", "idieresis",
    "eth", "ntilde", "ograve", "oacute", "ocircumflex", "otilde", "odieresis", "divide",
    "oslash", "ugrave", "uacute", "ucircumflex", "udieresis", "yacute", "thorn", "ydieresis",
};

// Windows code page 1252's characters for 128 ... 159 (0: none); every other code is itself.
constexpr std::array<char16_t, 32> kCp1252High = {
    0x20AC, 0, 0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021, 0x02C6, 0x2030, 0x0160, 0x2039, 0x0152, 0, 0x017D, 0,
    0, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014, 0x02DC, 0x2122, 0x0161, 0x203A, 0x0153, 0, 0x017E, 0x0178};

std::optional<char32_t> cp1252(unsigned code)
{
    if (code < 32 || code > 255) return std::nullopt;
    if (code >= 128 && code < 160) {
        const char16_t c = kCp1252High[code - 128];
        if (c == 0) return std::nullopt;
        return static_cast<char32_t>(c);
    }
    if (code == 127) return std::nullopt;
    return static_cast<char32_t>(code);
}

const std::map<std::string_view, char32_t>& namedUnicode()
{
    static const std::map<std::string_view, char32_t> table = [] {
        std::map<std::string_view, char32_t> out;
        for (unsigned code = 32; code < 256; ++code) {
            const std::string_view name = kWinAnsi[code - 32];
            if (name.empty() || out.count(name) != 0) continue;   // `space` and `hyphen` are first at their ASCII codes
            if (const auto c = cp1252(code)) out.emplace(name, *c);
        }
        out.emplace("nbspace", 0x00A0);
        out.emplace("sfthyphen", 0x00AD);
        out.emplace("middot", 0x00B7);
        out.emplace("quoteleft", 0x2018);
        out.emplace("quoteright", 0x2019);
        return out;
    }();
    return table;
}

std::optional<char32_t> hexValue(std::string_view digits)
{
    char32_t value = 0;
    for (const char c : digits) {
        int d = -1;
        if (c >= '0' && c <= '9') d = c - '0';
        else if (c >= 'A' && c <= 'F') d = c - 'A' + 10;
        else return std::nullopt;   // AGL: uppercase only
        value = value * 16 + static_cast<char32_t>(d);
    }
    return value;
}

} // namespace

std::string_view winAnsiName(unsigned code) noexcept
{
    if (code < 32 || code > 255) return {};
    return kWinAnsi[code - 32];
}

std::optional<char32_t> unicodeOfName(std::string_view name) noexcept
{
    if (const auto found = namedUnicode().find(name); found != namedUnicode().end()) return found->second;
    if (name.size() >= 7 && name.substr(0, 3) == "uni") return hexValue(name.substr(3, 4));
    if (name.size() >= 5 && name.size() <= 7 && name[0] == 'u') return hexValue(name.substr(1));
    return std::nullopt;
}

// ---------------------------------------------------------------------------------------------
// Codes to glyphs
// ---------------------------------------------------------------------------------------------
SimpleEncoding simpleEncodingOf(const cos::CosObject& font, const CosResolver& resolve)
{
    SimpleEncoding out;
    auto base = [&out](const cos::CosObject& value) {
        if (!value.isName()) return value.isNull();
        const std::string& n = value.text();
        if (n == "WinAnsiEncoding") out.base = SimpleEncoding::Base::WinAnsi;
        else if (n == "MacRomanEncoding") out.base = SimpleEncoding::Base::MacRoman;
        else if (n == "StandardEncoding") out.base = SimpleEncoding::Base::Standard;
        else return false;
        return true;
    };
    const cos::CosObject* encoding = resolve(font.get("Encoding"));
    if (encoding == nullptr || encoding->isNull()) return out;
    if (encoding->isName()) {
        out.known = base(*encoding);
        return out;
    }
    if (!encoding->isDictionary()) {
        out.known = false;
        return out;
    }
    out.known = base(encoding->get("BaseEncoding"));
    const cos::CosObject* differences = resolve(encoding->get("Differences"));
    if (differences != nullptr && differences->isArray()) {
        long long code = -1;
        for (const cos::CosObject& item : differences->items()) {
            if (item.isInteger()) code = item.integerValue();
            else if (item.isName() && code >= 0 && code <= 255) out.differences[static_cast<unsigned>(code++)] = item.text();
        }
    }
    return out;
}

std::optional<GlyphsShown> simpleGlyphs(const FontProgram& program, bool trueType, bool symbolic,
                                        const SimpleEncoding& encoding, const std::set<CharCode>& codes)
{
    if (!encoding.known) return std::nullopt;
    GlyphsShown out;
    out.glyphs.insert(0);
    for (const CharCode& shown : codes) {
        if (shown.bytes != 1 || shown.value > 255) return std::nullopt;
        const unsigned code = shown.value;
        std::vector<std::string> names;
        const auto different = encoding.differences.find(code);
        if (different != encoding.differences.end()) {
            names.push_back(different->second);
        } else if (encoding.base == SimpleEncoding::Base::WinAnsi) {
            if (const std::string_view name = winAnsiName(code); !name.empty()) names.emplace_back(name);
        } else if (code >= 32 && code <= 126) {
            names.emplace_back(winAnsiName(code));
            if (encoding.base == SimpleEncoding::Base::Standard || encoding.base == SimpleEncoding::Base::None) {
                if (code == 39) names.emplace_back("quoteright");
                if (code == 96) names.emplace_back("quoteleft");
            }
        }
        std::set<unsigned> found;
        auto add = [&found](std::optional<unsigned> glyph) {
            if (glyph) found.insert(*glyph);
        };
        if (trueType) {
            std::set<char32_t> unicodes;
            for (const std::string& name : names)
                if (const auto u = unicodeOfName(name)) unicodes.insert(*u);
            if (different == encoding.differences.end() && encoding.base == SimpleEncoding::Base::WinAnsi)
                if (const auto u = cp1252(code)) unicodes.insert(*u);
            for (const char32_t u : unicodes) {
                add(program.glyphOfCode(3, 1, u));
                add(program.glyphOfCode(3, 10, u));
                for (int e = 0; e <= 6; ++e) add(program.glyphOfCode(0, e, u));
                if (u < 128) add(program.glyphOfCode(1, 0, u));
            }
            for (const std::string& name : names) add(program.glyphOfName(name));
            for (const unsigned high : {0u, 0xF000u, 0xF100u, 0xF200u}) add(program.glyphOfCode(3, 0, high + code));
            add(program.glyphOfCode(1, 0, code));
            if (!program.hasAnyCmap() && code < program.glyphCount()) found.insert(code);
            // A symbolic font a reader reaches by the code alone; a non-symbolic one whose name had no Unicode here
            // and no glyph by its name is not told -- its reader's way is the one not modelled.
            if (!symbolic && !names.empty()) {
                bool byName = false;
                for (const std::string& name : names) byName = byName || unicodeOfName(name).has_value() || program.glyphOfName(name).has_value();
                if (!byName) return std::nullopt;
            }
        } else {
            for (const std::string& name : names) {
                const auto glyph = program.glyphOfName(name);
                if (!glyph) continue;
                found.insert(*glyph);
                out.names.insert(name);
            }
        }
        // A TrueType code no way reaches draws `.notdef` in every reader, and that glyph is kept. A Type1C name the font
        // lacks may still be found by a reader through its glyph names' Unicode, which this does not model: whole.
        if (found.empty() && !trueType) return std::nullopt;
        out.glyphs.insert(found.begin(), found.end());
    }
    return out;
}

CidMapping CidMapping::identity()
{
    CidMapping out;
    out.identity_ = true;
    return out;
}

std::optional<CidMapping> CidMapping::fromProgram(std::string_view program)
{
    // Tokens: hex strings, names, numbers and words.
    std::vector<std::string_view> tokens;
    std::size_t i = 0;
    while (i < program.size() && tokens.size() < 1'000'000) {
        const char c = program[i];
        if (c == '%') {
            while (i < program.size() && program[i] != '\n' && program[i] != '\r') ++i;
        } else if (c == '<' && i + 1 < program.size() && program[i + 1] != '<') {
            const std::size_t end = program.find('>', i);
            if (end == std::string_view::npos) break;
            tokens.push_back(program.substr(i, end - i + 1));
            i = end + 1;
        } else if (c == '(') {
            int depth = 0;
            const std::size_t start = i;
            for (; i < program.size(); ++i) {
                if (program[i] == '\\') { ++i; continue; }
                if (program[i] == '(') ++depth;
                if (program[i] == ')' && --depth == 0) { ++i; break; }
            }
            tokens.push_back(program.substr(start, i - start));
        } else if (std::strchr(" \t\r\n\f", c) != nullptr || c == '\0') {
            ++i;
        } else if (std::strchr("[]{}", c) != nullptr || c == '<' || c == '>') {
            tokens.push_back(program.substr(i, c == '<' || c == '>' ? 2 : 1));
            i += c == '<' || c == '>' ? 2 : 1;
        } else {
            const std::size_t start = i;
            ++i;
            while (i < program.size() && std::strchr(" \t\r\n\f[]{}<>()/%", program[i]) == nullptr && program[i] != '\0') ++i;
            tokens.push_back(program.substr(start, i - start));
        }
    }
    auto hex = [](std::string_view token, int& bytes) -> std::optional<std::uint32_t> {
        if (token.size() < 2 || token.front() != '<' || token.back() != '>') return std::nullopt;
        std::string digits;
        for (const char c : token.substr(1, token.size() - 2))
            if (std::isxdigit(static_cast<unsigned char>(c))) digits.push_back(c);
        if (digits.empty() || digits.size() > 8 || digits.size() % 2 != 0) return std::nullopt;
        bytes = static_cast<int>(digits.size() / 2);
        return static_cast<std::uint32_t>(std::stoul(digits, nullptr, 16));
    };
    auto number = [](std::string_view token) -> std::optional<unsigned> {
        if (token.empty() || token.size() > 9) return std::nullopt;
        unsigned value = 0;
        for (const char c : token) {
            if (c < '0' || c > '9') return std::nullopt;
            value = value * 10 + static_cast<unsigned>(c - '0');
        }
        return value;
    };
    CidMapping out;
    for (std::size_t t = 0; t < tokens.size(); ++t) {
        const std::string_view token = tokens[t];
        if (token == "usecmap") {
            if (t == 0) return std::nullopt;
            const std::string_view base = tokens[t - 1];
            if (base != "/Identity-H" && base != "/Identity-V") return std::nullopt;
            out.identity_ = true;
        } else if (token == "begincidrange" || token == "beginnotdefrange") {
            const bool notdef = token == "beginnotdefrange";
            const std::string_view close = notdef ? "endnotdefrange" : "endcidrange";
            ++t;
            while (t + 2 < tokens.size() && tokens[t] != close) {
                int lowBytes = 0, highBytes = 0;
                const auto low = hex(tokens[t], lowBytes);
                const auto high = hex(tokens[t + 1], highBytes);
                const auto cid = number(tokens[t + 2]);
                if (!low || !high || !cid || lowBytes != highBytes) return std::nullopt;
                // A notdef range maps every code in it to ONE CID: written as a range of one CID per code would be wrong.
                if (notdef) {
                    for (std::uint32_t code = *low; code <= *high && code - *low < 65536; ++code)
                        out.ranges_.push_back({lowBytes, code, code, *cid});
                } else {
                    out.ranges_.push_back({lowBytes, *low, *high, *cid});
                }
                t += 3;
            }
        } else if (token == "begincidchar") {
            ++t;
            while (t + 1 < tokens.size() && tokens[t] != "endcidchar") {
                int bytes = 0;
                const auto code = hex(tokens[t], bytes);
                const auto cid = number(tokens[t + 1]);
                if (!code || !cid) return std::nullopt;
                out.ranges_.push_back({bytes, *code, *code, *cid});
                t += 2;
            }
        }
    }
    return out;
}

unsigned CidMapping::cidOf(const CharCode& code) const
{
    for (auto range = ranges_.rbegin(); range != ranges_.rend(); ++range)
        if (range->bytes == code.bytes && code.value >= range->low && code.value <= range->high)
            return range->cid + (code.value - range->low);
    return identity_ ? code.value : 0;
}

std::optional<GlyphsShown> compositeGlyphs(const FontProgram& program, bool trueType, const CidMapping& mapping,
                                           const std::optional<std::string>& cidToGid, const std::set<CharCode>& codes)
{
    if (!trueType && !program.cidKeyed()) return std::nullopt;
    GlyphsShown out;
    out.glyphs.insert(0);
    out.cids.insert(0);
    for (const CharCode& code : codes) {
        const unsigned cid = mapping.cidOf(code);
        out.cids.insert(cid);
        std::optional<unsigned> glyph;
        if (!trueType) {
            glyph = program.glyphOfCid(cid);
        } else if (!cidToGid) {
            glyph = cid;
        } else {
            const std::size_t at = static_cast<std::size_t>(cid) * 2;
            glyph = at + 1 < cidToGid->size() ? be16(*cidToGid, at) : 0;
        }
        // A CID with no glyph draws `.notdef`, which is kept.
        if (glyph && *glyph < program.glyphCount()) out.glyphs.insert(*glyph);
    }
    return out;
}

std::string subsetTag(long long program, const std::set<unsigned>& glyphs)
{
    std::uint64_t hash = 14695981039346656037ull;
    auto mix = [&hash](std::uint64_t value) {
        for (int i = 0; i < 8; ++i) {
            hash ^= (value >> (i * 8)) & 0xffu;
            hash *= 1099511628211ull;
        }
    };
    mix(static_cast<std::uint64_t>(program));
    for (const unsigned glyph : glyphs) mix(glyph);
    std::string out;
    for (int i = 0; i < 6; ++i) {
        out.push_back(static_cast<char>('A' + hash % 26));
        hash /= 26;
    }
    return out;
}

std::string_view withoutTag(std::string_view name) noexcept
{
    if (name.size() > 7 && name[6] == '+'
        && std::all_of(name.begin(), name.begin() + 6, [](char c) { return c >= 'A' && c <= 'Z'; }))
        return name.substr(7);
    return name;
}

bool isStandardName(std::string_view name) noexcept
{
    static constexpr std::array<std::string_view, 14> kNames = {
        "Times-Roman", "Times-Bold", "Times-Italic", "Times-BoldItalic",
        "Helvetica", "Helvetica-Bold", "Helvetica-Oblique", "Helvetica-BoldOblique",
        "Courier", "Courier-Bold", "Courier-Oblique", "Courier-BoldOblique",
        "Symbol", "ZapfDingbats"};
    return std::find(kNames.begin(), kNames.end(), name) != kNames.end();
}

std::optional<int> standardWidth(std::string_view name, unsigned code) noexcept
{
    if (code < 32 || code > 255 || winAnsiName(code).empty()) return std::nullopt;
    if (name == "Helvetica") {
        const int width = core::helveticaWidth(static_cast<std::uint8_t>(code));
        if (width == 0) return std::nullopt;
        return width;
    }
    if (name.substr(0, 7) == "Courier") return 600;
    return std::nullopt;
}

namespace {

bool type1Space(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\f' || c == '\0'; }
bool type1Delimiter(char c) { return type1Space(c) || c == '/' || c == '[' || c == ']' || c == '{' || c == '}' || c == '(' || c == ')' || c == '<' || c == '>'; }

// A Type 1 program's `/CharStrings` names (Adobe Type 1 Font Format, chapters 2 and 7): the clear text to `eexec`, the
// rest encrypted with r = 55665 and four leading bytes; each entry `/name length RD <bytes> ND`, whatever the two
// procedures are called. Bounded: 65,536 names, lengths that fit.
std::optional<std::set<std::string>> type1Names(std::string_view program)
{
    std::string joined;
    const auto u8 = [&program](std::size_t i) { return static_cast<std::size_t>(static_cast<unsigned char>(program[i])); };
    if (!program.empty() && u8(0) == 0x80) {
        std::size_t at = 0;
        while (at + 6 <= program.size() && u8(at) == 0x80 && u8(at + 1) != 3) {
            const std::size_t length = u8(at + 2) | (u8(at + 3) << 8) | (u8(at + 4) << 16) | (u8(at + 5) << 24);
            at += 6;
            if (length > program.size() - at) return std::nullopt;
            joined.append(program.substr(at, length));
            at += length;
        }
        program = joined;
    }
    const std::size_t eexec = program.find("eexec");
    if (eexec == std::string_view::npos) return std::nullopt;
    std::size_t at = eexec + 5;
    while (at < program.size() && type1Space(program[at]) && program[at] != '\0') ++at;
    std::string cipher;
    bool hex = program.size() - at >= 4;
    for (std::size_t i = 0; hex && i < 4; ++i) hex = std::isxdigit(static_cast<unsigned char>(program[at + i])) != 0;
    if (hex) {
        int high = -1;
        for (; at < program.size(); ++at) {
            const char c = program[at];
            if (type1Space(c)) continue;
            if (std::isxdigit(static_cast<unsigned char>(c)) == 0) break;
            const int v = (c <= '9') ? c - '0' : (std::tolower(static_cast<unsigned char>(c)) - 'a' + 10);
            if (high < 0) {
                high = v;
            } else {
                cipher.push_back(static_cast<char>((high << 4) | v));
                high = -1;
            }
        }
    } else {
        cipher.assign(program.substr(at));
    }
    std::string plain;
    plain.reserve(cipher.size());
    unsigned r = 55665;
    for (const char byte : cipher) {
        const unsigned c = static_cast<unsigned char>(byte);
        plain.push_back(static_cast<char>(c ^ (r >> 8)));
        r = ((c + r) * 52845u + 22719u) & 0xFFFFu;
    }
    if (plain.size() < 4) return std::nullopt;
    plain.erase(0, 4);
    std::size_t pos = plain.find("/CharStrings");
    if (pos == std::string::npos) return std::nullopt;
    pos = plain.find("begin", pos);
    if (pos == std::string::npos) return std::nullopt;
    pos += 5;
    std::set<std::string> names;
    while (pos < plain.size() && names.size() <= 65536) {
        while (pos < plain.size() && type1Space(plain[pos])) ++pos;
        if (pos >= plain.size()) break;
        if (plain.compare(pos, 3, "end") == 0 && (pos + 3 == plain.size() || type1Delimiter(plain[pos + 3]))) return names;
        if (plain[pos] != '/') {
            // What ends an entry: `ND`, `|-`, `noaccess def`.
            while (pos < plain.size() && !type1Space(plain[pos]) && plain[pos] != '/') ++pos;
            continue;
        }
        std::size_t end = pos + 1;
        while (end < plain.size() && !type1Delimiter(plain[end])) ++end;
        const std::string name = plain.substr(pos + 1, end - pos - 1);
        if (name.empty()) return std::nullopt;
        pos = end;
        while (pos < plain.size() && type1Space(plain[pos])) ++pos;
        std::size_t length = 0;
        int digits = 0;
        while (pos < plain.size() && plain[pos] >= '0' && plain[pos] <= '9' && digits < 8) {
            length = length * 10 + static_cast<std::size_t>(plain[pos] - '0');
            ++pos;
            ++digits;
        }
        if (digits == 0) return std::nullopt;
        while (pos < plain.size() && type1Space(plain[pos])) ++pos;
        while (pos < plain.size() && !type1Space(plain[pos])) ++pos;   // `RD`, `-|`
        ++pos;                                                          // the one space before the bytes
        if (pos > plain.size() || length > plain.size() - pos) return std::nullopt;
        pos += length;
        if (name != ".notdef") names.insert(name);
    }
    return std::nullopt;
}

} // namespace

std::optional<std::set<std::string>> programGlyphNames(std::string_view program, bool type1)
{
    if (type1) return type1Names(program);
    auto read = FontProgram::read(std::string(program), ProgramKind::Cff);
    if (!read || read.value().cidKeyed()) return std::nullopt;
    std::set<std::string> names;
    for (unsigned glyph = 0; glyph < read.value().glyphCount(); ++glyph) {
        std::string name = read.value().glyphName(glyph);
        if (name.empty()) return std::nullopt;
        if (name != ".notdef") names.insert(std::move(name));
    }
    return names;
}

} // namespace rawpage::pdf::ops
