// core/text/TextShaper -- one paragraph of text as positioned GLYPHS: ordered, itemized, shaped and broken into lines.
// Stage 8c T3, decisions D8c-4 and D8c-4a (`Stage8c-Scripts-Plan.md` §3.3).
//
// ---------------------------------------------------------------------------------------------
// THE FOUR STEPS, AND WHO DOES EACH
// ---------------------------------------------------------------------------------------------
//   1. ORDER -- ICU's bidi (`ubidi`, UAX #9): each UTF-16 unit's embedding level; the paragraph's direction from
//      its first strong character, left to right when it has none (P2-P3, ICU's UBIDI_DEFAULT_LTR).
//   2. ITEMIZE -- runs split where the level, the script, the face or Han's language changes:
//        * a character's script is ICU's (`ScriptFaces::scriptOf`); a Common or Inherited one -- a digit, a
//          space, punctuation, a combining mark -- takes the script of what comes before it, so `Ali said: ` is one
//          Latin run and `Цена: 25 €` one Cyrillic run; at the paragraph's start, and from an OPENING BRACKET on, it
//          takes the script of what comes after it, and a closing bracket takes its opening bracket's (ICU's
//          paired-bracket property) -- so `क्षत्रिय (Kshatriya)` draws both brackets with the word they hold;
//        * the face is chosen per GRAPHEME CLUSTER (ICU's character breaks), so a letter and its marks share one;
//        * HELVETICA (D8c-1): a cluster stays in base-14 Helvetica when the caller says every one of its characters
//          is in Windows-1252, whatever run it sits in -- `Цена: 25 €` is Cyrillic in Segoe UI and `: 25 €` in
//          Helvetica -- so text that is all Windows-1252 is all Helvetica and every layout made before Stage 8c is
//          unchanged. Decided per CLUSTER, so a combining mark outside 1252 takes its letter into the embedded face;
//        * Han's language (D6-34(b), kept): a span of CJK holding kana is Japanese, one holding Hangul Korean,
//          any other the caller's preference;
//        * a cluster no face of the table draws is an UNCOVERED run -- the caller refuses it (typed text) or draws
//          its code point (a summary, a report): D8c-8.
//   3. SHAPE -- HarfBuzz, each embedded run with its face's bytes, its script, direction and (for CJK) language,
//      the WHOLE LINE as context: glyph ids, advances, offsets and clusters. A Helvetica run is not shaped -- its
//      advances are the caller's (Helvetica's AFM widths), unkerned, as before.
//   4. BREAK -- where a line may break is Stage 6's rule wherever Stage 6 could lay text out -- after a run of
//      spaces and around each CJK character -- and ICU's line breaks (UAX #14, its dictionaries) INSIDE Thai,
//      Lao, Khmer and Myanmar, the scripts written without spaces (D8c-4 as amended at T3: ICU's rule everywhere
//      would also break after a hyphen and refuse to break before `。`, moving lines Stage 6 laid out). A word
//      wider than the line is broken between grapheme clusters. Each line is RE-SHAPED on its own text, so
//      nothing joins across a break, and its runs are put in DISPLAY order (UAX #9 L2) -- a right-to-left run's
//      glyphs already are, as HarfBuzz gives them.
//
// Units: every advance and offset is in EMS of the font size (a face's units over its units-per-em; Helvetica's
// thousandths over 1000), so a caller scales by its size once. Positions in the text are UTF-16 indices into the
// paragraph, as `QString` counts them -- a glyph's `cluster` too.
//
// One paragraph: the caller splits the text at its line breaks. A tab is a space, as Stage 6 has it.
//
// Thread-safe: a shaper holds a cache of HarfBuzz faces, one per family, behind a lock; the faces' bytes come from
// `FaceLibrary::bytes`. Pure and headless -- no display, no engine; ICU and HarfBuzz are PRIVATE to `rawpage_core`
// and this header names neither.

#ifndef RAWPAGE_CORE_TEXT_TEXTSHAPER_H
#define RAWPAGE_CORE_TEXT_TEXTSHAPER_H

#include "core/text/ScriptFaces.h"

#include <QString>
#include <QStringView>

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <vector>

namespace rawpage::core::text {

class Face;
class FaceLibrary;

struct ShapeOptions {
    HanLanguage han = HanLanguage::Simplified;
    // A character base-14 Helvetica draws: its advance in thousandths of an em -- or none, when it is not in
    // Windows-1252. Empty: no character is drawn in Helvetica.
    std::function<std::optional<int>(char32_t)> helvetica;
};

enum class RunKind : std::uint8_t { Helvetica, Embedded, Uncovered };

struct ShapedGlyph {
    // Embedded: the face's glyph id. Helvetica: the character drawn -- at an odd level its mirrored form where it has
    // one (UAX #9 L4: `(` drawn as `)`). Uncovered: the character.
    unsigned glyph = 0;
    int cluster = 0;        // the UTF-16 index, in the paragraph, of the first unit of the characters it draws
    double advance = 0.0;   // ems
    double xOffset = 0.0;   // ems
    double yOffset = 0.0;   // ems
};

struct ShapedRun {
    int start = 0;   // UTF-16 [start, end) of the paragraph, logical
    int end = 0;
    std::uint8_t level = 0;   // its bidi level: odd is right to left
    Script script = Script::Common;
    HanLanguage han = HanLanguage::Simplified;
    RunKind kind = RunKind::Helvetica;
    std::shared_ptr<const Face> face;   // Embedded only
    // In DISPLAY order (a right-to-left run's reversed): Embedded, as HarfBuzz gives them; Helvetica, one a character,
    // its advance the caller's; Uncovered, one a character, no advance.
    std::vector<ShapedGlyph> glyphs;
    double width = 0.0;   // ems

    bool rightToLeft() const noexcept { return (level & 1u) != 0; }
};

struct ShapedLine {
    int start = 0;     // UTF-16 [start, end) of the paragraph this line holds, its trailing spaces included
    int end = 0;
    int inkEnd = 0;    // past its last character that is not a space
    std::vector<ShapedRun> runs;   // its characters up to `inkEnd`, in DISPLAY order, left to right
    double width = 0.0;            // ems, trailing spaces NOT counted -- what a box is fitted to
};

struct ShapedParagraph {
    QString text;                  // as shaped: a tab made a space
    std::uint8_t level = 0;        // the paragraph's: 0 left to right, 1 right to left
    std::vector<ShapedRun> runs;   // LOGICAL order
    std::vector<ShapedLine> lines;
    bool uncovered() const noexcept;   // whether any run is Uncovered
    double width() const noexcept;     // the widest line, ems
};

class TextShaper {
public:
    explicit TextShaper(FaceLibrary& faces);
    ~TextShaper();
    TextShaper(const TextShaper&) = delete;
    TextShaper& operator=(const TextShaper&) = delete;

    // `paragraph` (no line break in it) itemized, shaped and broken into lines at most `width` ems wide (none: one
    // line).
    ShapedParagraph shape(QStringView paragraph, const ShapeOptions& options, std::optional<double> width = std::nullopt);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

// ---- The bidirectional algorithm alone (UAX #9), for the conformance case and the shaper ------------------

inline constexpr std::uint8_t kBidiRemoved = 0xff;   // a character rule X9 removes (BN, the explicit embeddings)

struct BidiLevels {
    std::uint8_t paragraph = 0;
    std::vector<std::uint8_t> levels;   // one per UTF-16 unit, after rule L1; kBidiRemoved for a removed one
};
// `paragraphLevel` 0 or 1 forces the direction; none takes it from the first strong character (left to right if
// none). Empty levels for text ICU refuses.
BidiLevels bidiLevels(QStringView text, std::optional<std::uint8_t> paragraphLevel);
// Rule L2: the indices of `levels`, in display order, a removed one left out.
std::vector<int> displayOrder(const std::vector<std::uint8_t>& levels);

} // namespace rawpage::core::text

#endif // RAWPAGE_CORE_TEXT_TEXTSHAPER_H
