// pdf/ops/FontSubsetter -- a font program cut to the glyphs a document shows, and which glyphs those are. Stage 8 T8,
// decision D8-15 (`Stage8-SaveExport-Plan.md` §3.4, Q3; guide A-52 ... A-56). `pdf/ops/OptimizeOps` runs the pass over a
// copy; this file holds its two halves that know about fonts.
//
// -------------------------------------------------------------------------------------------
// THE PROGRAM: HarfBuzz's subsetter, glyph ids KEPT
// -------------------------------------------------------------------------------------------
// `/ToUnicode`, `/Widths`, `/W`, `/CIDToGIDMap` and every content stream name a glyph by its CODE, and a code reaches
// its glyph by the glyph's number. So a cut program keeps every number where it was -- the glyphs not wanted are empty
// (`HB_SUBSET_FLAGS_RETAIN_GIDS`) -- and nothing else in the file changes. It ENDS at the highest glyph kept: a glyph
// past it was shown by nothing. (`_RETAIN_NUM_GLYPHS`, which would keep the count, is HarfBuzz's experimental API, which
// the port does not build.)
// What HarfBuzz would otherwise drop and a PDF reader reads is kept: the `cmap` whole (a simple TrueType font reaches
// its glyphs through it, and no Unicode is asked for), glyph names (`post`, and a CFF's charset: a Type1C font's
// `/Differences` name them), `.notdef`'s outline (a code with no glyph draws it), and every table HarfBuzz does not
// know. Layout tables are not closed over: a PDF shows glyphs, it does not shape.
// A BARE CFF (`/FontFile3 /Type1C`, `/CIDFontType0C`) is wrapped as an sfnt holding it and a `maxp` that counts its
// glyphs -- HarfBuzz reads only sfnts -- and unwrapped after. A CID-keyed CFF keeps its CIDs.
// A program HarfBuzz will not read or will not cut is REFUSED, and the font left whole.
//
// -------------------------------------------------------------------------------------------
// THE GLYPHS: every one a reader could draw for a code shown
// -------------------------------------------------------------------------------------------
// The codes come from `ContentWalker` (every page, pattern, appearance, form and Type 3 procedure). Which glyph a code
// picks is ISO 32000-1 9.6.6 and 9.7.4, and where a reader has more than one way to look -- a TrueType font's cmap by
// Unicode, by the code itself, by `0xF000` and the code, by the glyph's name -- EVERY way that finds a glyph is kept: a
// glyph too many costs bytes, a glyph too few is a letter gone (an S1 no page-one check finds). A TrueType code no
// way reaches draws `.notdef`, which is always kept (`ordinary/latin-embedded.pdf`'s space: seven capitals and no
// space glyph). A code whose way cannot be told here leaves the font whole (`std::nullopt`):
//   * Simple TrueType: the code's name -- its `/Differences` entry, else its base encoding's -- as Unicode through the
//     (3,1), (3,10) and (0,*) subtables, and by name through `post`; the code through (3,0) at `0xF000`, `0xF100`,
//     `0xF200` and itself, and through (1,0); with no cmap at all, the code is the glyph. A name's Unicode is known for
//     WinAnsi's names, `uniXXXX` and `uXXXX`: a code past 127 under MacRoman or Standard with no `/Differences` name is
//     not told, and the font stays whole.
//   * Type1C: the code's name through the CFF's charset -- by `/Differences`, else WinAnsi's names, else (no `/Encoding`
//     and the CFF's standard encoding) the ASCII ones. A name the font lacks, or a custom CFF encoding: whole.
//   * Type0: the code's CID by `Identity-H`/`-V` or an embedded CMap's `cidrange`/`cidchar` (another predefined one:
//     whole); then CIDFontType2's `/CIDToGIDMap` (`/Identity`, or its stream), CIDFontType0's CFF charset.
//
// PORTABLE, in `rawpage_ops`, and HarfBuzz is PRIVATE to it: no header here names it (Tech-Stack-Plan.md §4.2, Q3).

#ifndef RAWPAGE_PDF_OPS_FONTSUBSETTER_H
#define RAWPAGE_PDF_OPS_FONTSUBSETTER_H

#include "core/Result.h"
#include "pdf/cos/CosObject.h"
#include "pdf/ops/CodeSpace.h"

#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace rawpage::pdf::ops {

enum class ProgramKind {
    Sfnt,   // `/FontFile2`, or `/FontFile3 /OpenType`: TrueType or OpenType, `glyf` or `CFF `
    Cff,    // `/FontFile3 /Type1C` or `/CIDFontType0C`: a bare CFF
};

class FontProgram {
public:
    // Refused where HarfBuzz reads no glyph in it, or a CFF does not parse. `bytes` are the program, decoded.
    static core::Result<FontProgram> read(std::string bytes, ProgramKind kind);
    // An sfnt read IN PLACE, the bytes shared rather than copied (Stage 8c T6, `EmbeddedFontWriter`: a face this machine
    // lends is held once by `core::text::FaceLibrary`, and an appearance reads it each time it is drawn -- measured at T6,
    // Stage 8c guide A-25, a Chinese, Japanese or Korean face's copy was most of what was left of a keystroke's cost).
    static core::Result<FontProgram> read(std::shared_ptr<const std::string> sfnt);
    ~FontProgram();
    FontProgram(FontProgram&&) noexcept;
    FontProgram& operator=(FontProgram&&) noexcept;

    ProgramKind kind() const noexcept;
    unsigned glyphCount() const noexcept;
    bool cidKeyed() const noexcept;      // a CFF with `/ROS`
    bool hasGlyf() const noexcept;       // TrueType outlines: an sfnt a `/FontFile2` holds
    unsigned unitsPerEm() const noexcept;
    std::optional<unsigned> fsType() const noexcept;   // `OS/2`'s; none without the table

    // A CID-keyed CFF's glyph for `cid`, by its charset.
    std::optional<unsigned> glyphOfCid(unsigned cid) const;
    // The glyph named `name`: by `post`, or a CFF's charset.
    std::optional<unsigned> glyphOfName(std::string_view name) const;
    std::string glyphName(unsigned glyph) const;
    // One cmap subtable's glyph for `code`; none where the subtable is absent or maps nothing there.
    std::optional<unsigned> glyphOfCode(int platform, int encoding, unsigned code) const;
    bool hasCmap(int platform, int encoding) const;
    bool hasAnyCmap() const;
    // An advance in font units; none for a glyph past the count.
    std::optional<int> advance(unsigned glyph) const;
    // Whether the glyph has an outline: its extents are not empty. What a cut glyph has not.
    bool drawsSomething(unsigned glyph) const;

    // Stage 8 T11: what a font descriptor says of a face embedded for a font that had none (a standard name), in the
    // face's own units -- `head`'s box, `hhea`'s ascent and descent (`OS/2`'s typographic ones where `hhea` has none),
    // `OS/2`'s cap height (the ascent where it has none), `post`'s italic angle, and `OS/2`'s weight class.
    struct Metrics {
        int xMin = 0, yMin = 0, xMax = 0, yMax = 0;
        int ascent = 0, descent = 0, capHeight = 0;
        double italicAngle = 0.0;
        int weight = 400;
    };
    Metrics metrics() const;

    // What a cut keeps besides the glyphs. `ForReaders` (Stage 8, the optimizer): everything a reader might look a glyph
    // up through -- the `cmap` whole, glyph names, every table HarfBuzz does not know (the header's paragraph). `Outlines`
    // (Stage 8c T6, `EmbeddedFontWriter`): a CIDFontType2 shown through `Identity-H` and `/CIDToGIDMap /Identity`, whose
    // code IS the glyph -- ISO 32000-1 9.9 names `glyf`, `loca`, `head`, `hhea`, `hmtx`, `maxp`, `cvt `, `fpgm` and `prep`
    // as what a reader uses then, so no `cmap`, no names, no layout, no vertical metrics, no bitmaps or colour, no table
    // HarfBuzz does not know. Measured at T6 (Stage 8c guide A-25): Yu Gothic cut to 25 glyphs was 313 KB with its `cmap`
    // and took 12 ms to compress, the most of a keystroke's 23 ms.
    enum class Keep : std::uint8_t { ForReaders, Outlines };

    // The program holding `glyphs` (and `.notdef`) at their own numbers, in this program's kind. Refused where
    // HarfBuzz will not cut it.
    core::Result<std::string> subset(const std::set<unsigned>& glyphs, Keep keep = Keep::ForReaders) const;

private:
    struct Data;
    explicit FontProgram(std::unique_ptr<Data> data);
    static core::Result<FontProgram> finish(std::unique_ptr<Data> data, std::string_view sfnt);
    std::unique_ptr<Data> d_;
};

// ---------------------------------------------------------------------------------------------
// Codes to glyphs
// ---------------------------------------------------------------------------------------------

// A simple font's encoding, as its `/Encoding` says it.
struct SimpleEncoding {
    enum class Base { None, WinAnsi, MacRoman, Standard } base = Base::None;
    std::map<unsigned, std::string> differences;   // code -> name
    bool known = true;                             // false: an encoding this cannot read (a name it does not know)
};

// A simple font dictionary's `/Encoding`, read: a name, or a dictionary's `/BaseEncoding` and `/Differences`. `resolve`
// follows a reference (and answers a direct value as itself). Stage 8 T8's reading, shared since T10 with the
// conformance checker's widths rule (`pdf/ops/ConformanceChecker`), so the two map a code to a glyph alike.
using CosResolver = std::function<const cos::CosObject*(const cos::CosObject&)>;
SimpleEncoding simpleEncodingOf(const cos::CosObject& font, const CosResolver& resolve);

struct GlyphsShown {
    std::set<unsigned> glyphs;
    std::set<unsigned> cids;          // a composite font's, for `/CIDSet`
    std::set<std::string> names;      // a Type1C font's, for `/CharSet`
};

// The glyphs a SIMPLE font's `codes` may draw. `symbolic` is the descriptor's flag 3. None: a code not told.
std::optional<GlyphsShown> simpleGlyphs(const FontProgram& program, bool trueType, bool symbolic,
                                        const SimpleEncoding& encoding, const std::set<CharCode>& codes);

// A Type0 font's codes to CIDs.
class CidMapping {
public:
    static CidMapping identity();
    // An embedded CMap's `cidrange`/`cidchar`; none where it builds on a predefined CMap other than Identity.
    static std::optional<CidMapping> fromProgram(std::string_view program);
    unsigned cidOf(const CharCode& code) const;   // 0 for a code it does not map

private:
    struct Range {
        int bytes = 2;
        std::uint32_t low = 0;
        std::uint32_t high = 0;
        unsigned cid = 0;
    };
    bool identity_ = false;
    std::vector<Range> ranges_;
};

// The glyphs a Type0 font's `codes` may draw. `cidToGid` is CIDFontType2's map: empty for `/Identity`, else its
// stream's bytes. None: a code not told.
std::optional<GlyphsShown> compositeGlyphs(const FontProgram& program, bool trueType, const CidMapping& mapping,
                                           const std::optional<std::string>& cidToGid, const std::set<CharCode>& codes);

// WinAnsiEncoding's name for `code` (32 ... 255), empty where it has none; and a name's Unicode, where it is known.
std::string_view winAnsiName(unsigned code) noexcept;
std::optional<char32_t> unicodeOfName(std::string_view name) noexcept;

// Stage 8 T11: face `index` of `bytes` as an sfnt of its own -- a TrueType Collection's face rebuilt from its tables, a
// single sfnt (index 0) as it is. None: no such face, or bytes that are not an sfnt.
std::optional<std::string> sfntFace(std::string_view bytes, unsigned index);

// Stage 8 guide I-47: every glyph name a SIMPLE font's program holds but `.notdef` -- a Type 1 program's (`/FontFile`:
// its `/CharStrings`, read from the eexec-encrypted part, binary or hex, a PFB's segment headers skipped) when `type1`,
// else a bare CFF's charset (`/FontFile3 /Type1C`; none for a CID-keyed one). What a `/CharSet` is held to. None where
// the program does not read -- never a guess.
std::optional<std::set<std::string>> programGlyphNames(std::string_view program, bool type1);

// The six capitals a subset's `/BaseFont` starts with, from what it holds: the same glyphs give the same tag.
std::string subsetTag(long long program, const std::set<unsigned>& glyphs);
// A name without its subset tag: `ABCDEF+Name` -> `Name`.
std::string_view withoutTag(std::string_view name) noexcept;

// ---------------------------------------------------------------------------------------------
// The standard 14, for unembedding (D8-15)
// ---------------------------------------------------------------------------------------------
// A face's advance for WinAnsi code `code`, where this holds the face's metrics: Helvetica's (Adobe's AFM, through
// `core/doc/TypedText`) and the four Couriers (600 every code). None for every other face and every code it has no
// glyph at: such a font keeps its program (`metrics`).
bool isStandardName(std::string_view name) noexcept;
std::optional<int> standardWidth(std::string_view name, unsigned code) noexcept;

} // namespace rawpage::pdf::ops

#endif // RAWPAGE_PDF_OPS_FONTSUBSETTER_H
