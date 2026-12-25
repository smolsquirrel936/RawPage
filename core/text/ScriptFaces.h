// core/text/ScriptFaces -- which face draws a character: the TABLE of script to families, and the walk down it.
// Stage 8c T2, decision D8c-3a (`Stage8c-Scripts-Plan.md` §3.2).
//
// ---------------------------------------------------------------------------------------------
// THE TABLE IS A core/ RULE
// ---------------------------------------------------------------------------------------------
// Convention 11: the host lends bytes (`FaceLibrary`'s source), never the choice. The families are Windows' own, from
// the 2026-12-24 measurement that every one of them is installed with Windows 10 and 11 and permits editable
// embedding -- though Meiryo is one of the Japanese supplemental fonts, and CI's Windows Server 2025 runner walked
// past it as if absent (run 51659180999); on a machine without one the walk goes on to the next, and in the portable
// suites the stand-in lends `tests/fonts/`' OFL faces under these names.
//
//   Latin (beyond Windows-1252), Greek, Cyrillic, Armenian, Georgian, Hebrew, Arabic  -> Segoe UI, Arial, Tahoma, Sylfaen
//   Devanagari, Bengali, Gurmukhi, Gujarati, Oriya, Tamil, Telugu, Kannada, Malayalam,
//   Sinhala                                                                            -> Nirmala UI
//   Thai                                                                               -> Leelawadee UI, Tahoma
//   Lao, Khmer                                                                         -> Leelawadee UI
//   Ethiopic -> Ebrima;  Myanmar -> Myanmar Text;  Tibetan -> Microsoft Himalaya
//   Han, by its LANGUAGE (D6-34(b), kept): Simplified -> Microsoft YaHei, Traditional -> Microsoft JhengHei,
//     Japanese -> Yu Gothic, Meiryo, Korean -> Malgun Gothic;  kana -> the Japanese list;  Hangul -> the Korean;
//     Bopomofo -> the Traditional
//   Common and Inherited, when a run has nothing else (digits, punctuation, symbols)   -> Segoe UI, Segoe UI Symbol,
//                                                                                         Arial, Tahoma, Sylfaen
//
// THE WALK (D8c-3a): each character is checked against the chosen face's own `cmap`. One its script's first family
// lacks goes down that script's list; then to EVERY face of the table -- in the order above, except that Segoe UI
// Symbol comes straight after the four Western families; none draws it -> null, and the caller refuses it by name or
// draws its code point (D8c-8). Why Segoe UI Symbol moves (measured T2, 2026-12-24): in table order a check mark in a
// Latin comment (U+2714) was drawn by Meiryo, after reading four CJK collections to reach it -- and the table's own
// rule is "symbols -> Segoe UI Symbol". A face absent from the machine, or whose `fsType`
// forbids embedding, is skipped as if it were not listed (`FaceLibrary`).
//
// Common and Inherited characters (digits, punctuation, combining marks) take the face of the RUN they sit in: that
// is the itemizer's to decide (T3), so `faceFor` takes the run's script, not the character's.
//
// `scriptOf` is ICU's `uscript_getScript`, the one place ICU reaches this file; the header names no ICU type.

#ifndef RAWPAGE_CORE_TEXT_SCRIPTFACES_H
#define RAWPAGE_CORE_TEXT_SCRIPTFACES_H

#include <QString>

#include <cstdint>
#include <memory>
#include <string_view>
#include <vector>

namespace rawpage::core::text {

class Face;
class FaceLibrary;

// The scripts the table names, and `Other` for every script it does not (whose characters go straight to every face).
enum class Script : std::uint8_t {
    Common, Inherited,
    Latin, Greek, Cyrillic, Armenian, Georgian, Hebrew, Arabic,
    Devanagari, Bengali, Gurmukhi, Gujarati, Oriya, Tamil, Telugu, Kannada, Malayalam, Sinhala,
    Thai, Lao, Khmer, Ethiopic, Myanmar, Tibetan,
    Han, Hiragana, Katakana, Hangul, Bopomofo,
    Other,
};
inline constexpr int kScriptCount = static_cast<int>(Script::Other) + 1;
const char* scriptName(Script script) noexcept;

// Which language draws an ideograph (D6-34(b)): the caller's, from the run and the person's preference.
enum class HanLanguage : std::uint8_t { Simplified, Traditional, Japanese, Korean };

// The script ICU gives `c` (Unicode's Scripts.txt): Common and Inherited included.
Script scriptOf(char32_t c) noexcept;

// The table's families for a run of `script`, in order; empty for `Other`.
const std::vector<QString>& familiesFor(Script script, HanLanguage han);
// Every family the table names, once each, in the order above: the last resort of the walk.
const std::vector<QString>& allFamilies();

// The face that draws `c` in a run of `script`, by the walk above; null when no face of the table draws it.
std::shared_ptr<const Face> faceFor(char32_t c, Script script, HanLanguage han, FaceLibrary& faces);
// The same walk for a whole GRAPHEME CLUSTER (Stage 8c T3): the first face that draws EVERY character of it, so a
// letter and its combining marks are never set in two faces. A default-ignorable character (a joiner, a variation
// selector) need not be in the face -- HarfBuzz hides it.
std::shared_ptr<const Face> faceFor(std::u32string_view cluster, Script script, HanLanguage han, FaceLibrary& faces);
// Whether `c` is default-ignorable (Unicode's property, from ICU).
bool defaultIgnorable(char32_t c) noexcept;

} // namespace rawpage::core::text

#endif // RAWPAGE_CORE_TEXT_SCRIPTFACES_H
