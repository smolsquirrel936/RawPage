// pdf/ops/EmbeddedFontWriter -- see the header. Stage 8c T4 (D8c-5).

#include "pdf/ops/EmbeddedFontWriter.h"

#include "core/text/FaceLibrary.h"
#include "pdf/cos/filters/FlateFilter.h"
#include "pdf/ops/AppearanceStreamBuilder.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <set>
#include <vector>

namespace rawpage::pdf::ops {

using cos::CosObject;

namespace {

core::Error refused(QString what)
{
    return core::Error{core::ErrorCode::Unsupported, QLatin1String("error.font.refused"), std::move(what)};
}

std::string hex4(unsigned value)
{
    char buffer[8];
    std::snprintf(buffer, sizeof buffer, "%04X", value & 0xFFFFu);
    return buffer;
}

std::string hexUnits(std::u16string_view units)
{
    std::string out;
    for (const char16_t u : units) out += hex4(u);
    return out;
}

// The `/ToUnicode` CMap: each glyph (its CID, Identity) to its characters.
std::string toUnicodeCMap(const std::map<unsigned, std::u16string>& unicode)
{
    std::string out = "/CIDInit /ProcSet findresource begin\n12 dict begin\nbegincmap\n"
                      "/CIDSystemInfo << /Registry (Adobe) /Ordering (UCS) /Supplement 0 >> def\n"
                      "/CMapName /Adobe-Identity-UCS def\n/CMapType 2 def\n"
                      "1 begincodespacerange\n<0000> <FFFF>\nendcodespacerange\n";
    std::vector<std::pair<unsigned, const std::u16string*>> rows;
    for (const auto& [glyph, text] : unicode)
        if (!text.empty()) rows.emplace_back(glyph, &text);
    for (std::size_t at = 0; at < rows.size(); at += 100) {
        const std::size_t n = std::min<std::size_t>(100, rows.size() - at);
        out += std::to_string(n) + " beginbfchar\n";
        for (std::size_t i = at; i < at + n; ++i)
            out += "<" + hex4(rows[i].first) + "> <" + hexUnits(*rows[i].second) + ">\n";
        out += "endbfchar\n";
    }
    out += "endcmap\nCMapName currentdict /CMap defineresource pop\nend\nend\n";
    return out;
}

std::optional<std::string> flated(std::string_view bytes)
{
    auto encoded = cos::filters::flateEncode(bytes);
    if (!encoded) return std::nullopt;
    return std::string(encoded.value().begin(), encoded.value().end());
}

} // namespace

std::string pdfNumber3(double value)
{
    if (!std::isfinite(value)) return "0";
    value = std::round(value * 1000.0) / 1000.0;
    if (value == 0.0) return "0";
    char buffer[64];
    const auto result = std::to_chars(buffer, buffer + sizeof buffer, value, std::chars_format::fixed, 3);
    std::string text(buffer, result.ptr);
    if (text.find('.') != std::string::npos) {
        while (text.back() == '0') text.pop_back();
        if (text.back() == '.') text.pop_back();
    }
    return text;
}

std::string hexTextString(QStringView text)
{
    std::string out = "<FEFF";
    for (const QChar c : text) out += hex4(c.unicode());
    return out + ">";
}

std::string EmbeddedFont::code(unsigned glyph)
{
    return "<" + hex4(glyph) + ">";
}

core::Result<EmbeddedFont> EmbeddedFont::make(QString family, std::shared_ptr<const std::string> bytes)
{
    if (!bytes) return refused(QStringLiteral("%1: no bytes").arg(family));
    auto program = FontProgram::read(bytes);   // T6: in place, not copied (FontSubsetter.h)
    if (!program) return program.error();
    if (!program.value().hasGlyf()) return refused(QStringLiteral("%1: cff").arg(family));
    if (const auto fs = program.value().fsType(); fs && !core::text::fsTypePermitsSubsetEmbedding(*fs))
        return refused(QStringLiteral("%1: fsType").arg(family));
    return EmbeddedFont(std::move(family), std::move(bytes), std::move(program).value());
}

EmbeddedFont::EmbeddedFont(QString family, std::shared_ptr<const std::string> bytes, FontProgram program)
    : family_(std::move(family)), bytes_(std::move(bytes)), program_(std::make_unique<FontProgram>(std::move(program)))
{
}

EmbeddedFont::EmbeddedFont(EmbeddedFont&&) noexcept = default;
EmbeddedFont& EmbeddedFont::operator=(EmbeddedFont&&) noexcept = default;
EmbeddedFont::~EmbeddedFont() = default;

double EmbeddedFont::width(unsigned glyph)
{
    if (const auto it = widths_.find(glyph); it != widths_.end()) return it->second;
    const unsigned upem = program_->unitsPerEm() > 0 ? program_->unitsPerEm() : 1000;
    const double w = std::round(program_->advance(glyph).value_or(0) * 1000.0 / upem * 1000.0) / 1000.0;
    widths_.emplace(glyph, w);
    return w;
}

std::string EmbeddedFont::baseFont() const
{
    std::set<unsigned> glyphs;
    for (const auto& [glyph, w] : widths_) glyphs.insert(glyph);
    std::string name;
    for (const QChar c : family_)
        if (c.unicode() > 0x20 && c.unicode() < 0x7F && c != QLatin1Char('/') && c != QLatin1Char('(')
            && c != QLatin1Char(')') && c != QLatin1Char('<') && c != QLatin1Char('>') && c != QLatin1Char('[')
            && c != QLatin1Char(']') && c != QLatin1Char('{') && c != QLatin1Char('}') && c != QLatin1Char('%')
            && c != QLatin1Char('#'))
            name.push_back(static_cast<char>(c.unicode()));
    if (name.empty()) name = "RawPageFace";
    // The family's own hash joins the glyphs', so two faces holding the same glyph ids do not share a tag.
    // Unsigned, so the hash wraps rather than overflowing: a long family name overflowed a `long long`, which UBSan
    // refused (CI run 51659180999). The bits are the ones the wrapping signed sum gave, so no tag changes.
    std::uint64_t seed = 0;
    for (const char c : name) seed = seed * 131 + static_cast<unsigned char>(c);
    return subsetTag(static_cast<long long>(seed), glyphs) + "+" + name;
}

bool spansByCluster(core::text::Script script) noexcept
{
    using core::text::Script;
    return script == Script::Thai || script == Script::Lao || script == Script::Khmer || script == Script::Myanmar;
}

bool lineDisplayedOutOfOrder(const core::text::ShapedLine& line) noexcept
{
    for (std::size_t i = 1; i < line.runs.size(); ++i)
        if (line.runs[i].start < line.runs[i - 1].start) return true;
    return false;
}

std::string EmbeddedFont::show(const core::text::ShapedRun& run, QStringView paragraph, double size, bool spanAllowed)
{
    lastSpanned_ = false;
    if (run.kind != core::text::RunKind::Embedded || run.glyphs.empty()) return {};

    // The run's clusters: where each starts, and so what each holds.
    std::vector<int> starts;
    for (const core::text::ShapedGlyph& g : run.glyphs) starts.push_back(g.cluster);
    std::sort(starts.begin(), starts.end());
    starts.erase(std::unique(starts.begin(), starts.end()), starts.end());
    const auto clusterEnd = [&](int start) {
        const auto next = std::upper_bound(starts.begin(), starts.end(), start);
        return next == starts.end() ? run.end : *next;
    };
    std::map<int, int> glyphsIn;
    for (const core::text::ShapedGlyph& g : run.glyphs) ++glyphsIn[g.cluster];
    const auto clusterText = [&](int start) {
        const int end = std::min<int>(clusterEnd(start), static_cast<int>(paragraph.size()));
        return start < end ? paragraph.mid(start, end - start) : QStringView();
    };

    // The run is wrapped WHOLE when its glyphs are not in logical order: right to left, or (never seen from HarfBuzz's
    // default cluster level) a left-to-right run whose clusters go backwards. Otherwise, in a script written without
    // spaces, only the clusters whose glyphs cannot give their text back alone are wrapped, each in its own span; in
    // any other script the run is wrapped whole when one of them needs it (`spansByCluster`, Stage 8c guide I-06).
    bool whole = run.rightToLeft();
    for (std::size_t i = 1; i < run.glyphs.size(); ++i)
        if (run.glyphs[i].cluster < run.glyphs[i - 1].cluster) whole = true;
    std::set<int> needsSpan;   // cluster starts
    for (const core::text::ShapedGlyph& g : run.glyphs) {
        width(g.glyph);
        const int start = g.cluster;
        const QStringView text = clusterText(start);
        std::u16string carries;
        if (glyphsIn[start] == 1) {
            carries.assign(reinterpret_cast<const char16_t*>(text.utf16()), static_cast<std::size_t>(text.size()));
        } else {
            needsSpan.insert(start);
            // A glyph of several: the cluster's character the face maps to it, if any.
            for (qsizetype i = 0; i < text.size(); ++i) {
                char32_t c = text[i].unicode();
                int units = 1;
                if (text[i].isHighSurrogate() && i + 1 < text.size() && text[i + 1].isLowSurrogate()) {
                    c = QChar::surrogateToUcs4(text[i], text[i + 1]);
                    units = 2;
                }
                if (program_->glyphOfCode(3, c > 0xFFFF ? 10 : 1, static_cast<unsigned>(c)) == g.glyph
                    || program_->glyphOfCode(3, 10, static_cast<unsigned>(c)) == g.glyph) {
                    carries.assign(reinterpret_cast<const char16_t*>(text.utf16()) + i, static_cast<std::size_t>(units));
                    break;
                }
                i += units - 1;
            }
        }
        const auto [at, fresh] = unicode_.emplace(g.glyph, carries);
        if (!fresh && at->second.empty() && !carries.empty()) {
            // An earlier use carried nothing -- a glyph of several, inside its own cluster's span -- so this one sets
            // the mapping and needs no span (`น้ำ`'s SARA AM is drawn with า's glyph: every later า would be wrapped).
            at->second = carries;
        } else if (!fresh && at->second != carries && glyphsIn[start] == 1) {
            needsSpan.insert(start);
        }
    }
    if (!spanAllowed) {
        whole = false;
        needsSpan.clear();
    } else if (whole || (!needsSpan.empty() && !spansByCluster(run.script))) {
        whole = true;
        needsSpan.clear();
    }

    // The glyphs, in one TJ array split where the rise changes and around each cluster's span.
    std::string out;
    if (whole) {
        out += "/Span << /ActualText " + hexTextString(paragraph.mid(run.start, run.end - run.start)) + " >> BDC\n";
        lastSpanned_ = true;
    }
    double rise = 0.0;
    double pending = 0.0;   // thousandths of an em, as a TJ number: positive moves the pen LEFT
    std::string array;
    const auto flush = [&] {
        if (std::abs(pending) >= 0.0005) {
            array += (array.empty() ? "" : " ") + pdfNumber3(pending);
            pending = 0.0;
        }
        if (!array.empty()) out += "[" + array + "] TJ\n";
        array.clear();
    };
    int open = -1;   // the cluster whose span is open
    for (const core::text::ShapedGlyph& g : run.glyphs) {
        if (g.cluster != open) {
            if (open >= 0) {
                flush();
                out += "EMC\n";
                open = -1;
            }
            if (needsSpan.count(g.cluster) != 0) {
                flush();
                out += "/Span << /ActualText " + hexTextString(clusterText(g.cluster)) + " >> BDC\n";
                open = g.cluster;
                lastSpanned_ = true;
            }
        }
        const double y = g.yOffset * size;
        if (std::abs(y - rise) >= 0.0005) {
            flush();
            rise = y;
            out += pdfNumber3(rise) + " Ts\n";
        }
        const double xOffset = g.xOffset * 1000.0;
        pending -= xOffset;
        if (std::abs(pending) >= 0.0005) array += (array.empty() ? "" : " ") + pdfNumber3(pending);
        pending = 0.0;
        array += code(g.glyph);
        pending = xOffset + widths_.at(g.glyph) - g.advance * 1000.0;
    }
    flush();
    if (open >= 0) out += "EMC\n";
    if (rise != 0.0) out += "0 Ts\n";
    if (whole) out += "EMC\n";
    return out;
}

core::Result<cos::CosRef> EmbeddedFont::write(AppearanceObjects& objects, const std::string& key) const
{
    if (widths_.empty()) return refused(QStringLiteral("%1: nothing shown").arg(family_));
    std::set<unsigned> glyphs;
    for (const auto& [glyph, w] : widths_) glyphs.insert(glyph);
    auto cut = program_->subset(glyphs, FontProgram::Keep::Outlines);   // T6: no cmap -- the code is the glyph
    if (!cut) return cut.error();
    const std::string program = std::move(cut).value();
    const std::optional<std::string> packed = flated(program);
    if (!packed) return refused(QStringLiteral("%1: flate").arg(family_));
    const std::string base = baseFont();

    const cos::CosRef file = objects.sharedStream(
        key + ":program",
        CosObject::makeStream(std::vector<CosObject::Entry>{{"Filter", CosObject::makeName("FlateDecode")},
                                                            {"Length1", CosObject::makeInteger(static_cast<long long>(program.size()))}},
                              cos::CosStreamData{}),
        *packed);

    const FontProgram::Metrics m = program_->metrics();
    const double scale = 1000.0 / (program_->unitsPerEm() > 0 ? program_->unitsPerEm() : 1000);
    const auto units = [scale](int value) { return CosObject::makeInteger(static_cast<long long>(std::lround(value * scale))); };
    const cos::CosRef descriptor = objects.shared(key + ":descriptor", CosObject::makeDictionary({
        {"Type", CosObject::makeName("FontDescriptor")},
        {"FontName", CosObject::makeName(base)},
        {"Flags", CosObject::makeInteger(4)},
        {"FontBBox", CosObject::makeArray({units(m.xMin), units(m.yMin), units(m.xMax), units(m.yMax)})},
        {"ItalicAngle", CosObject::makeReal(m.italicAngle)},
        {"Ascent", units(m.ascent)},
        {"Descent", units(m.descent)},
        {"CapHeight", units(m.capHeight)},
        {"StemV", CosObject::makeInteger(m.weight >= 600 ? 140 : 80)},
        {"FontFile2", CosObject::makeReference(file.number, file.generation)},
    }));

    // `/W`: runs of consecutive glyphs, `c [w1 w2 ...]`.
    std::vector<CosObject> w;
    for (auto it = widths_.begin(); it != widths_.end();) {
        const unsigned first = it->first;
        std::vector<CosObject> run;
        unsigned expect = first;
        while (it != widths_.end() && it->first == expect) {
            const double value = it->second;
            run.push_back(value == std::round(value) ? CosObject::makeInteger(static_cast<long long>(value))
                                                     : CosObject::makeReal(value));
            ++expect;
            ++it;
        }
        w.push_back(CosObject::makeInteger(first));
        w.push_back(CosObject::makeArray(std::move(run)));
    }
    const cos::CosRef cid = objects.shared(key + ":cid", CosObject::makeDictionary({
        {"Type", CosObject::makeName("Font")},
        {"Subtype", CosObject::makeName("CIDFontType2")},
        {"BaseFont", CosObject::makeName(base)},
        {"CIDSystemInfo", CosObject::makeDictionary({{"Registry", CosObject::makeString("Adobe")},
                                                     {"Ordering", CosObject::makeString("Identity")},
                                                     {"Supplement", CosObject::makeInteger(0)}})},
        {"FontDescriptor", CosObject::makeReference(descriptor.number, descriptor.generation)},
        {"DW", CosObject::makeInteger(1000)},
        {"W", CosObject::makeArray(std::move(w))},
        {"CIDToGIDMap", CosObject::makeName("Identity")},
    }));

    const std::string cmap = toUnicodeCMap(unicode_);
    const std::optional<std::string> cmapPacked = flated(cmap);
    const cos::CosRef toUnicode = cmapPacked
        ? objects.sharedStream(key + ":tounicode",
                               CosObject::makeStream(std::vector<CosObject::Entry>{{"Filter", CosObject::makeName("FlateDecode")}},
                                                     cos::CosStreamData{}),
                               *cmapPacked)
        : objects.sharedStream(key + ":tounicode", CosObject::makeStream(std::vector<CosObject::Entry>{}, cos::CosStreamData{}), cmap);

    return objects.shared(key, CosObject::makeDictionary({
        {"Type", CosObject::makeName("Font")},
        {"Subtype", CosObject::makeName("Type0")},
        {"BaseFont", CosObject::makeName(base)},
        {"Encoding", CosObject::makeName("Identity-H")},
        {"DescendantFonts", CosObject::makeArray({CosObject::makeReference(cid.number, cid.generation)})},
        {"ToUnicode", CosObject::makeReference(toUnicode.number, toUnicode.generation)},
    }));
}

} // namespace rawpage::pdf::ops
