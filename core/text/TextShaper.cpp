// core/text/TextShaper -- see the header. Stage 8c T3 (D8c-4, D8c-4a).

#include "core/text/TextShaper.h"

#include "core/text/FaceLibrary.h"

#include <hb.h>
#include <unicode/ubidi.h>
#include <unicode/ubrk.h>
#include <unicode/uchar.h>

#include <algorithm>
#include <map>
#include <mutex>
#include <string>

namespace rawpage::core::text {

namespace {

bool isCommonScript(Script s) noexcept { return s == Script::Common || s == Script::Inherited; }

bool isCjkScript(Script s) noexcept
{
    return s == Script::Han || s == Script::Hiragana || s == Script::Katakana || s == Script::Hangul
        || s == Script::Bopomofo;
}

// The scripts written without spaces between words, whose line breaks are ICU's dictionaries' (UAX #14 class SA).
bool breaksByDictionary(Script s) noexcept
{
    return s == Script::Thai || s == Script::Lao || s == Script::Khmer || s == Script::Myanmar;
}

bool isSpaceUnit(char16_t u) noexcept { return u == u' '; }

hb_script_t hbScript(Script s) noexcept
{
    switch (s) {
    case Script::Common:     return HB_SCRIPT_COMMON;
    case Script::Inherited:  return HB_SCRIPT_INHERITED;
    case Script::Latin:      return HB_SCRIPT_LATIN;
    case Script::Greek:      return HB_SCRIPT_GREEK;
    case Script::Cyrillic:   return HB_SCRIPT_CYRILLIC;
    case Script::Armenian:   return HB_SCRIPT_ARMENIAN;
    case Script::Georgian:   return HB_SCRIPT_GEORGIAN;
    case Script::Hebrew:     return HB_SCRIPT_HEBREW;
    case Script::Arabic:     return HB_SCRIPT_ARABIC;
    case Script::Devanagari: return HB_SCRIPT_DEVANAGARI;
    case Script::Bengali:    return HB_SCRIPT_BENGALI;
    case Script::Gurmukhi:   return HB_SCRIPT_GURMUKHI;
    case Script::Gujarati:   return HB_SCRIPT_GUJARATI;
    case Script::Oriya:      return HB_SCRIPT_ORIYA;
    case Script::Tamil:      return HB_SCRIPT_TAMIL;
    case Script::Telugu:     return HB_SCRIPT_TELUGU;
    case Script::Kannada:    return HB_SCRIPT_KANNADA;
    case Script::Malayalam:  return HB_SCRIPT_MALAYALAM;
    case Script::Sinhala:    return HB_SCRIPT_SINHALA;
    case Script::Thai:       return HB_SCRIPT_THAI;
    case Script::Lao:        return HB_SCRIPT_LAO;
    case Script::Khmer:      return HB_SCRIPT_KHMER;
    case Script::Ethiopic:   return HB_SCRIPT_ETHIOPIC;
    case Script::Myanmar:    return HB_SCRIPT_MYANMAR;
    case Script::Tibetan:    return HB_SCRIPT_TIBETAN;
    case Script::Han:        return HB_SCRIPT_HAN;
    case Script::Hiragana:   return HB_SCRIPT_HIRAGANA;
    case Script::Katakana:   return HB_SCRIPT_KATAKANA;
    case Script::Hangul:     return HB_SCRIPT_HANGUL;
    case Script::Bopomofo:   return HB_SCRIPT_BOPOMOFO;
    case Script::Other:      return HB_SCRIPT_UNKNOWN;
    }
    return HB_SCRIPT_UNKNOWN;
}

hb_language_t hbLanguage(HanLanguage han) noexcept
{
    switch (han) {
    case HanLanguage::Simplified:  return hb_language_from_string("zh-Hans", -1);
    case HanLanguage::Traditional: return hb_language_from_string("zh-Hant", -1);
    case HanLanguage::Japanese:    return hb_language_from_string("ja", -1);
    case HanLanguage::Korean:      return hb_language_from_string("ko", -1);
    }
    return HB_LANGUAGE_INVALID;
}

struct CodePoint {
    char32_t c = 0;
    int at = 0;    // UTF-16 index
    int units = 1;
};

std::vector<CodePoint> codePointsOf(const QString& text)
{
    std::vector<CodePoint> out;
    out.reserve(static_cast<std::size_t>(text.size()));
    for (int i = 0; i < text.size(); ++i) {
        const QChar u = text[i];
        if (u.isHighSurrogate() && i + 1 < text.size() && text[i + 1].isLowSurrogate()) {
            out.push_back({QChar::surrogateToUcs4(u, text[i + 1]), i, 2});
            ++i;
        } else {
            out.push_back({static_cast<char32_t>(u.unicode()), i, 1});
        }
    }
    return out;
}

// Grapheme cluster boundaries (ICU's character breaks), as UTF-16 indices, 0 and the end included.
std::vector<int> graphemeBoundaries(const QString& text)
{
    std::vector<int> out{0};
    UErrorCode status = U_ZERO_ERROR;
    UBreakIterator* it = ubrk_open(UBRK_CHARACTER, "", reinterpret_cast<const UChar*>(text.utf16()),
                                   static_cast<int32_t>(text.size()), &status);
    if (U_SUCCESS(status) && it != nullptr) {
        for (int32_t b = ubrk_next(it); b != UBRK_DONE; b = ubrk_next(it))
            if (b > out.back()) out.push_back(b);
    }
    if (it != nullptr) ubrk_close(it);
    if (out.back() != text.size()) out.push_back(static_cast<int>(text.size()));
    return out;
}

// ICU's line-break opportunities (UAX #14), as UTF-16 indices a line may start at.
std::vector<bool> icuLineBreaks(const QString& text)
{
    std::vector<bool> out(static_cast<std::size_t>(text.size()) + 1, false);
    UErrorCode status = U_ZERO_ERROR;
    UBreakIterator* it = ubrk_open(UBRK_LINE, "", reinterpret_cast<const UChar*>(text.utf16()),
                                   static_cast<int32_t>(text.size()), &status);
    if (U_SUCCESS(status) && it != nullptr) {
        for (int32_t b = ubrk_next(it); b != UBRK_DONE; b = ubrk_next(it))
            if (b >= 0 && b <= text.size()) out[static_cast<std::size_t>(b)] = true;
    }
    if (it != nullptr) ubrk_close(it);
    return out;
}

bool removedByX9(char32_t c) noexcept
{
    switch (u_charDirection(static_cast<UChar32>(c))) {
    case U_BOUNDARY_NEUTRAL:
    case U_LEFT_TO_RIGHT_EMBEDDING:
    case U_RIGHT_TO_LEFT_EMBEDDING:
    case U_LEFT_TO_RIGHT_OVERRIDE:
    case U_RIGHT_TO_LEFT_OVERRIDE:
    case U_POP_DIRECTIONAL_FORMAT:
        return true;
    default:
        return false;
    }
}

// What one grapheme cluster is drawn with.
struct Cluster {
    int start = 0;
    int end = 0;
    std::uint8_t level = 0;
    Script script = Script::Common;   // resolved
    HanLanguage han = HanLanguage::Simplified;
    RunKind kind = RunKind::Helvetica;
    std::shared_ptr<const Face> face;
};

bool sameRun(const Cluster& a, const Cluster& b) noexcept
{
    if (a.level != b.level || a.kind != b.kind) return false;
    if (a.kind != RunKind::Embedded) return true;
    return a.face == b.face && a.script == b.script && a.han == b.han;
}

} // namespace

// ---- Bidi ----------------------------------------------------------------------------------------------

BidiLevels bidiLevels(QStringView text, std::optional<std::uint8_t> paragraphLevel)
{
    BidiLevels out;
    const int32_t n = static_cast<int32_t>(text.size());
    if (n == 0) {
        out.paragraph = paragraphLevel.value_or(0) & 1u;
        return out;
    }
    UErrorCode status = U_ZERO_ERROR;
    UBiDi* bidi = ubidi_openSized(n, 0, &status);
    if (U_FAILURE(status) || bidi == nullptr) return out;
    const UBiDiLevel asked = paragraphLevel ? static_cast<UBiDiLevel>(*paragraphLevel & 1u) : UBIDI_DEFAULT_LTR;
    ubidi_setPara(bidi, reinterpret_cast<const UChar*>(text.utf16()), n, asked, nullptr, &status);
    const UBiDiLevel* levels = U_SUCCESS(status) ? ubidi_getLevels(bidi, &status) : nullptr;
    if (U_SUCCESS(status) && levels != nullptr) {
        out.paragraph = ubidi_getParaLevel(bidi);
        out.levels.assign(levels, levels + n);
        for (int32_t i = 0; i < n; ++i) {
            const QChar u = text[i];
            char32_t c = u.unicode();
            int units = 1;
            if (u.isHighSurrogate() && i + 1 < n && text[i + 1].isLowSurrogate()) {
                c = QChar::surrogateToUcs4(u, text[i + 1]);
                units = 2;
            }
            if (removedByX9(c))
                for (int k = 0; k < units; ++k) out.levels[static_cast<std::size_t>(i + k)] = kBidiRemoved;
            i += units - 1;
        }
    }
    ubidi_close(bidi);
    return out;
}

std::vector<int> displayOrder(const std::vector<std::uint8_t>& levels)
{
    std::vector<int> order;
    std::vector<std::uint8_t> level;
    for (std::size_t i = 0; i < levels.size(); ++i) {
        if (levels[i] == kBidiRemoved) continue;
        order.push_back(static_cast<int>(i));
        level.push_back(levels[i]);
    }
    if (order.empty()) return order;
    const std::uint8_t highest = *std::max_element(level.begin(), level.end());
    std::uint8_t lowestOdd = *std::min_element(level.begin(), level.end());
    if ((lowestOdd & 1u) == 0) ++lowestOdd;
    // L2: from the highest level down to the lowest odd one, reverse every run of at least that level.
    for (int k = highest; k >= lowestOdd; --k) {
        std::size_t i = 0;
        while (i < level.size()) {
            if (level[i] < k) {
                ++i;
                continue;
            }
            std::size_t j = i;
            while (j < level.size() && level[j] >= k) ++j;
            std::reverse(order.begin() + static_cast<std::ptrdiff_t>(i), order.begin() + static_cast<std::ptrdiff_t>(j));
            std::reverse(level.begin() + static_cast<std::ptrdiff_t>(i), level.begin() + static_cast<std::ptrdiff_t>(j));
            i = j;
        }
    }
    return order;
}

// ---- The shaper ----------------------------------------------------------------------------------------

bool ShapedParagraph::uncovered() const noexcept
{
    return std::any_of(runs.begin(), runs.end(), [](const ShapedRun& r) { return r.kind == RunKind::Uncovered; });
}

double ShapedParagraph::width() const noexcept
{
    double widest = 0.0;
    for (const ShapedLine& line : lines) widest = std::max(widest, line.width);
    return widest;
}

struct TextShaper::Impl {
    struct HbFace {
        std::shared_ptr<const std::string> bytes;   // kept alive for the blob, which does not copy them
        hb_blob_t* blob = nullptr;
        hb_face_t* face = nullptr;
        hb_font_t* font = nullptr;
        double unitsPerEm = 1000.0;
    };

    explicit Impl(FaceLibrary& library) : faces(library) {}
    ~Impl()
    {
        for (auto& [family, hb] : cache) {
            hb_font_destroy(hb.font);
            hb_face_destroy(hb.face);
            hb_blob_destroy(hb.blob);
        }
    }

    // The HarfBuzz font of `face`, made once; null when its bytes cannot be had.
    const HbFace* hbFace(const Face& face)
    {
        const std::lock_guard<std::mutex> guard(mutex);
        if (const auto it = cache.find(face.family()); it != cache.end()) return &it->second;
        HbFace made;
        made.bytes = faces.bytes(face.family());
        if (!made.bytes) return nullptr;
        made.blob = hb_blob_create(made.bytes->data(), static_cast<unsigned>(made.bytes->size()),
                                   HB_MEMORY_MODE_READONLY, nullptr, nullptr);
        made.face = hb_face_create(made.blob, 0);
        made.font = hb_font_create(made.face);
        const unsigned upem = hb_face_get_upem(made.face);
        made.unitsPerEm = upem > 0 ? static_cast<double>(upem) : 1000.0;
        hb_font_set_scale(made.font, static_cast<int>(made.unitsPerEm), static_cast<int>(made.unitsPerEm));
        return &cache.emplace(face.family(), made).first->second;
    }

    // One embedded run shaped by HarfBuzz: `context` is the text it sits in, from UTF-16 index `contextStart` of the
    // paragraph; the run is [start, end) of the paragraph.
    bool shapeRun(ShapedRun& run, const QString& text, int contextStart, int contextEnd)
    {
        run.glyphs.clear();
        run.width = 0.0;
        const HbFace* hb = run.face ? hbFace(*run.face) : nullptr;
        if (hb == nullptr) return false;
        hb_buffer_t* buffer = hb_buffer_create();
        hb_buffer_add_utf16(buffer, reinterpret_cast<const std::uint16_t*>(text.utf16()) + contextStart,
                            contextEnd - contextStart, static_cast<unsigned>(run.start - contextStart),
                            run.end - run.start);
        hb_buffer_set_direction(buffer, run.rightToLeft() ? HB_DIRECTION_RTL : HB_DIRECTION_LTR);
        hb_script_t script = hbScript(run.script);
        if (script == HB_SCRIPT_UNKNOWN && run.end > run.start) {
            const QChar first = text[run.start];
            char32_t c = first.unicode();
            if (first.isHighSurrogate() && run.start + 1 < run.end) c = QChar::surrogateToUcs4(first, text[run.start + 1]);
            script = hb_unicode_script(hb_unicode_funcs_get_default(), c);
        }
        hb_buffer_set_script(buffer, script);
        if (isCjkScript(run.script)) hb_buffer_set_language(buffer, hbLanguage(run.han));
        hb_shape(hb->font, buffer, nullptr, 0);

        unsigned count = 0;
        const hb_glyph_info_t* info = hb_buffer_get_glyph_infos(buffer, &count);
        const hb_glyph_position_t* position = hb_buffer_get_glyph_positions(buffer, &count);
        run.glyphs.reserve(count);
        for (unsigned i = 0; i < count; ++i) {
            ShapedGlyph g;
            g.glyph = info[i].codepoint;
            g.cluster = static_cast<int>(info[i].cluster) + contextStart;
            g.advance = position[i].x_advance / hb->unitsPerEm;
            g.xOffset = position[i].x_offset / hb->unitsPerEm;
            g.yOffset = position[i].y_offset / hb->unitsPerEm;
            run.width += g.advance;
            run.glyphs.push_back(g);
        }
        hb_buffer_destroy(buffer);
        return true;
    }

    FaceLibrary& faces;
    std::mutex mutex;
    std::map<QString, HbFace> cache;
};

TextShaper::TextShaper(FaceLibrary& faces) : impl_(std::make_unique<Impl>(faces)) {}
TextShaper::~TextShaper() = default;

ShapedParagraph TextShaper::shape(QStringView paragraph, const ShapeOptions& options, std::optional<double> width)
{
    ShapedParagraph out;
    out.text = paragraph.toString();
    out.text.replace(QLatin1Char('\t'), QLatin1Char(' '));
    const QString& text = out.text;
    const int n = static_cast<int>(text.size());
    if (n == 0) {
        out.lines.push_back(ShapedLine{});
        return out;
    }

    // 1. Order.
    BidiLevels bidi = bidiLevels(text, std::nullopt);
    out.level = bidi.paragraph;
    std::vector<std::uint8_t> level(static_cast<std::size_t>(n), bidi.paragraph);
    if (bidi.levels.size() == static_cast<std::size_t>(n)) {
        // A character X9 removes (a joiner, an embedding) takes the level before it, so it never splits a run.
        std::uint8_t carried = bidi.paragraph;
        for (int i = 0; i < n; ++i) {
            const std::uint8_t l = bidi.levels[static_cast<std::size_t>(i)];
            if (l != kBidiRemoved) carried = l;
            level[static_cast<std::size_t>(i)] = carried;
        }
    }

    // 2. Itemize: scripts resolved, then grapheme clusters, then their faces.
    const std::vector<CodePoint> cps = codePointsOf(text);
    std::vector<Script> own(cps.size()), resolved(cps.size());
    for (std::size_t i = 0; i < cps.size(); ++i) own[i] = scriptOf(cps[i].c);
    // The next strong script at or after each position: what a run of Common characters opening with a bracket, or
    // opening the paragraph, takes.
    std::vector<std::optional<Script>> nextStrong(cps.size() + 1);
    for (std::size_t i = cps.size(); i-- > 0;)
        nextStrong[i] = isCommonScript(own[i]) ? nextStrong[i + 1] : std::optional<Script>(own[i]);
    std::optional<Script> previous;
    std::optional<Script> commonRun;   // the script the current run of Common characters takes
    std::vector<std::pair<char32_t, Script>> open;   // opening brackets in effect: the closing one, its script
    for (std::size_t i = 0; i < cps.size(); ++i) {
        const char32_t c = cps[i].c;
        if (!isCommonScript(own[i])) {
            previous = own[i];
            commonRun.reset();
            resolved[i] = own[i];
            continue;
        }
        const auto bracket = static_cast<UBidiPairedBracketType>(
            u_getIntPropertyValue(static_cast<UChar32>(c), UCHAR_BIDI_PAIRED_BRACKET_TYPE));
        if (bracket == U_BPT_CLOSE) {
            // A closing bracket takes its opening bracket's script.
            const auto match = std::find_if(open.rbegin(), open.rend(), [c](const auto& entry) { return entry.first == c; });
            if (match != open.rend()) {
                resolved[i] = match->second;
                open.erase(std::next(match).base(), open.end());
                continue;
            }
        }
        if (!commonRun || bracket == U_BPT_OPEN) {
            // A run of Common characters takes the script before it -- unless it opens the paragraph, or from an
            // opening bracket on, when it takes the script after it.
            if (!previous || bracket == U_BPT_OPEN) commonRun = nextStrong[i] ? nextStrong[i] : previous;
            else commonRun = previous;
        }
        resolved[i] = commonRun.value_or(Script::Common);
        if (bracket == U_BPT_OPEN) open.emplace_back(static_cast<char32_t>(u_getBidiPairedBracket(static_cast<UChar32>(c))), resolved[i]);
    }
    std::vector<int> cpIndex(static_cast<std::size_t>(n) + 1, static_cast<int>(cps.size()));
    for (std::size_t i = 0; i < cps.size(); ++i)
        for (int k = 0; k < cps[i].units; ++k) cpIndex[static_cast<std::size_t>(cps[i].at + k)] = static_cast<int>(i);

    const std::vector<int> bounds = graphemeBoundaries(text);
    std::vector<Cluster> clusters;
    clusters.reserve(bounds.size());
    for (std::size_t b = 0; b + 1 < bounds.size(); ++b) {
        Cluster g;
        g.start = bounds[b];
        g.end = bounds[b + 1];
        g.level = level[static_cast<std::size_t>(g.start)];
        const int first = cpIndex[static_cast<std::size_t>(g.start)];
        g.script = resolved[static_cast<std::size_t>(first)];
        clusters.push_back(g);
    }

    // Han's language, per span of CJK clusters (D6-34(b)).
    for (std::size_t i = 0; i < clusters.size();) {
        if (!isCjkScript(clusters[i].script)) {
            ++i;
            continue;
        }
        std::size_t j = i;
        bool kana = false, hangul = false;
        while (j < clusters.size() && isCjkScript(clusters[j].script)) {
            kana = kana || clusters[j].script == Script::Hiragana || clusters[j].script == Script::Katakana;
            hangul = hangul || clusters[j].script == Script::Hangul;
            ++j;
        }
        const HanLanguage han = kana ? HanLanguage::Japanese : hangul ? HanLanguage::Korean : options.han;
        for (std::size_t k = i; k < j; ++k) clusters[k].han = han;
        i = j;
    }

    for (Cluster& g : clusters) {
        std::u32string chars;
        // D8c-1, per CLUSTER: Helvetica when every character of it is one Windows-1252 holds, whatever run it sits
        // in -- so a mark outside 1252 takes its letter into the embedded face with it.
        bool helvetica = static_cast<bool>(options.helvetica);
        for (int k = cpIndex[static_cast<std::size_t>(g.start)]; k < static_cast<int>(cps.size()) && cps[static_cast<std::size_t>(k)].at < g.end; ++k) {
            const char32_t c = cps[static_cast<std::size_t>(k)].c;
            chars.push_back(c);
            if (helvetica && !options.helvetica(c)) helvetica = false;
        }
        if (helvetica) {
            g.kind = RunKind::Helvetica;
            continue;
        }
        g.face = faceFor(std::u32string_view(chars), g.script, g.han, impl_->faces);
        g.kind = g.face ? RunKind::Embedded : RunKind::Uncovered;
    }

    // Runs: clusters joined while nothing that matters changes.
    for (const Cluster& g : clusters) {
        if (!out.runs.empty()) {
            ShapedRun& last = out.runs.back();
            Cluster tail;
            tail.level = last.level;
            tail.kind = last.kind;
            tail.face = last.face;
            tail.script = last.script;
            tail.han = last.han;
            if (sameRun(tail, g)) {
                last.end = g.end;
                continue;
            }
        }
        ShapedRun run;
        run.start = g.start;
        run.end = g.end;
        run.level = g.level;
        run.script = g.script;
        run.han = g.han;
        run.kind = g.kind;
        run.face = g.face;
        out.runs.push_back(std::move(run));
    }

    // 3. Shape, over the whole paragraph: the advances the line breaker measures with.
    // A run no shaper sees: one glyph a character, the character itself in `glyph`. At an odd level it is drawn right
    // to left, so its glyphs are put in display order, as HarfBuzz gives an embedded run's, and a Helvetica character
    // with a mirrored form -- a bracket, `<` -- is drawn as that form (UAX #9 L4: HarfBuzz does it for a run it shapes,
    // and nothing else would for this one). Every mirrored pair Windows-1252 holds is in it, so the width is known.
    const auto fillUnshaped = [&](ShapedRun& run) {
        run.glyphs.clear();
        run.width = 0.0;
        for (int i = run.start; i < run.end; ++i) {
            const QChar u = text[i];
            char32_t c = u.unicode();
            if (u.isHighSurrogate() && i + 1 < run.end && text[i + 1].isLowSurrogate()) c = QChar::surrogateToUcs4(u, text[i + 1]);
            ShapedGlyph g;
            g.cluster = i;
            if (run.kind == RunKind::Helvetica && run.rightToLeft()) {
                const char32_t mirrored = static_cast<char32_t>(u_charMirror(static_cast<UChar32>(c)));
                if (mirrored != c && options.helvetica(mirrored)) c = mirrored;
            }
            g.glyph = static_cast<unsigned>(c);
            if (run.kind == RunKind::Helvetica) g.advance = options.helvetica(c).value_or(0) / 1000.0;
            run.width += g.advance;
            run.glyphs.push_back(g);
            if (c > 0xFFFF) ++i;
        }
        if (run.rightToLeft()) std::reverse(run.glyphs.begin(), run.glyphs.end());
    };
    for (ShapedRun& run : out.runs) {
        if (run.kind == RunKind::Embedded) {
            if (!impl_->shapeRun(run, text, 0, n)) {
                run.kind = RunKind::Uncovered;   // the face's bytes changed since its coverage was read
                run.face.reset();
            }
        }
        if (run.kind != RunKind::Embedded) fillUnshaped(run);
    }
    std::vector<double> advance(static_cast<std::size_t>(n) + 1, 0.0);
    for (const ShapedRun& run : out.runs)
        for (const ShapedGlyph& g : run.glyphs)
            if (g.cluster >= 0 && g.cluster < n) advance[static_cast<std::size_t>(g.cluster)] += g.advance;

    // 4. Break. Where a line may start: Stage 6's rule, and ICU's inside the scripts written without spaces.
    std::vector<const Cluster*> clusterAt(static_cast<std::size_t>(n), nullptr);
    for (const Cluster& g : clusters)
        for (int i = g.start; i < g.end; ++i) clusterAt[static_cast<std::size_t>(i)] = &g;
    const auto cjkAt = [&](int i) {
        const Cluster* g = clusterAt[static_cast<std::size_t>(i)];
        return g != nullptr && isCjkScript(g->script) && g->kind != RunKind::Helvetica;
    };
    const std::vector<bool> icu = icuLineBreaks(text);
    std::vector<bool> mayStart(static_cast<std::size_t>(n) + 1, false);
    for (std::size_t b = 1; b + 1 < bounds.size(); ++b) {
        const int p = bounds[b];
        if (isSpaceUnit(text[p].unicode())) continue;
        bool ok = isSpaceUnit(text[p - 1].unicode()) || cjkAt(p) || cjkAt(p - 1);
        const Cluster* before = clusterAt[static_cast<std::size_t>(p - 1)];
        const Cluster* after = clusterAt[static_cast<std::size_t>(p)];
        if (!ok && before != nullptr && after != nullptr && breaksByDictionary(before->script)
            && breaksByDictionary(after->script) && icu[static_cast<std::size_t>(p)])
            ok = true;
        mayStart[static_cast<std::size_t>(p)] = ok;
    }

    // Pieces, placed whole: a word and the spaces after it (Stage 6's shape of the problem).
    struct Piece {
        int begin, inkEnd, end;
    };
    std::vector<Piece> pieces;
    {
        int i = 0;
        while (i < n) {
            Piece piece{i, i, i};
            int j = i;
            if (isSpaceUnit(text[j].unicode())) {
                // spaces that open a paragraph are a piece of their own
            } else {
                ++j;
                while (j < n && !mayStart[static_cast<std::size_t>(j)] && !isSpaceUnit(text[j].unicode())) ++j;
            }
            piece.inkEnd = j;
            while (j < n && isSpaceUnit(text[j].unicode())) ++j;
            piece.end = j;
            pieces.push_back(piece);
            i = j;
        }
    }
    const auto span = [&](int from, int to) {
        double w = 0.0;
        for (int i = from; i < to; ++i) w += advance[static_cast<std::size_t>(i)];
        return w;
    };

    std::vector<std::pair<int, int>> lineSpans;   // [start, end)
    int lineStart = 0;
    int cursor = 0;          // where the line placed so far ends
    double full = 0.0;       // its width with its trailing spaces
    bool empty = true;
    const auto finish = [&] {
        lineSpans.emplace_back(lineStart, cursor);
        lineStart = cursor;
        full = 0.0;
        empty = true;
    };
    const double limit = width ? *width + 1e-9 : 0.0;
    const auto placeBroken = [&](const Piece& piece) {
        // A word wider than the line: broken between its grapheme clusters.
        // The boundaries inside the piece only: walking all of them for each piece is quadratic in a long paragraph.
        for (auto b = std::lower_bound(bounds.begin(), bounds.end(), piece.begin); b + 1 < bounds.end(); ++b) {
            const int from = *b, to = *(b + 1);
            if (from >= piece.inkEnd) break;
            const double a = span(from, to);
            if (!empty && full + a > limit) finish();
            full += a;
            cursor = to;
            empty = false;
        }
        full += span(piece.inkEnd, piece.end);
        cursor = piece.end;
    };
    for (const Piece& piece : pieces) {
        const double ink = span(piece.begin, piece.inkEnd);
        if (!width || empty || full + ink <= limit) {
            if (width && empty && ink > limit) {
                placeBroken(piece);
            } else {
                full += span(piece.begin, piece.end);
                cursor = piece.end;
                empty = false;
            }
            continue;
        }
        finish();
        if (ink > limit) placeBroken(piece);
        else {
            full += span(piece.begin, piece.end);
            cursor = piece.end;
            empty = false;
        }
    }
    lineSpans.emplace_back(lineStart, n);

    // Each line re-shaped on its own text, then put in display order. Lines and runs both go forward, so the first
    // run a line can hold is never before the last line's.
    std::size_t firstRun = 0;
    for (const auto& [start, end] : lineSpans) {
        ShapedLine line;
        line.start = start;
        line.end = end;
        line.inkEnd = end;
        while (line.inkEnd > start && isSpaceUnit(text[line.inkEnd - 1].unicode())) --line.inkEnd;
        std::vector<ShapedRun> logical;
        while (firstRun < out.runs.size() && out.runs[firstRun].end <= start) ++firstRun;
        for (std::size_t r = firstRun; r < out.runs.size() && out.runs[r].start < line.inkEnd; ++r) {
            const ShapedRun& whole = out.runs[r];
            const int from = std::max(whole.start, start);
            const int to = std::min(whole.end, line.inkEnd);
            if (from >= to) continue;
            ShapedRun piece;   // not a copy of `whole`: its glyphs are the whole paragraph's, and each line re-shapes
            piece.start = from;
            piece.end = to;
            piece.level = whole.level;
            piece.script = whole.script;
            piece.han = whole.han;
            piece.kind = whole.kind;
            piece.face = whole.face;
            if (piece.kind == RunKind::Embedded) {
                if (!impl_->shapeRun(piece, text, start, end)) {
                    piece.kind = RunKind::Uncovered;
                    piece.face.reset();
                }
            }
            if (piece.kind != RunKind::Embedded) fillUnshaped(piece);
            logical.push_back(std::move(piece));
        }
        std::vector<std::uint8_t> runLevels;
        runLevels.reserve(logical.size());
        for (const ShapedRun& r : logical) runLevels.push_back(r.level);
        for (const int i : displayOrder(runLevels)) {
            line.width += logical[static_cast<std::size_t>(i)].width;
            line.runs.push_back(std::move(logical[static_cast<std::size_t>(i)]));
        }
        out.lines.push_back(std::move(line));
    }
    return out;
}

} // namespace rawpage::core::text
