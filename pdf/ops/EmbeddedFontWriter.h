// pdf/ops/EmbeddedFontWriter -- one face embedded as a composite font, and how a shaped run is shown in it. Stage 8c T4,
// decision D8c-5 (`Stage8c-Scripts-Plan.md` §3.3; guide A-14 ... A-17).
//
// -------------------------------------------------------------------------------------------
// THE FONT (D8c-5)
// -------------------------------------------------------------------------------------------
//   Type0, `/Encoding /Identity-H`        -- a two-byte code IS a CID
//     `/DescendantFonts` [CIDFontType2]   -- `/CIDToGIDMap /Identity`: the CID IS the face's glyph id, so the shaper's
//                                            glyph ids are written as they are, and the cut keeps them (FontSubsetter)
//       `/W`                              -- each glyph shown, its `hmtx` advance in thousandths of an em
//       `/FontDescriptor`                 -- from `head`, `hhea` and `OS/2` (`FontProgram::metrics`), flag 4 (symbolic:
//                                            its glyphs are not reached by the standard Latin set), `/FontFile2` the
//                                            face cut to the glyphs shown and `.notdef` -- their outlines and metrics
//                                            only, no `cmap` (`FontProgram::Keep::Outlines`, T6: the code is the glyph)
//     `/ToUnicode`                        -- each glyph to the characters it carries
//   `/BaseFont` and `/FontName` carry a six-letter subset tag from the glyphs held (`subsetTag`): the same glyphs of the
//   same face give the same name.
// A face with no `glyf` (a CFF-flavoured OpenType face) is REFUSED, `error.font.refused` (`FontSubsetter`'s key) with
// the reason `cff` as its context: it would be
// a CIDFontType0 over `/FontFile3 /OpenType`, which D8c-5 does not write and no face of D8c-3a's table needs (every one
// measured on this machine is TrueType). A face whose `OS/2.fsType` forbids embedding a subset is refused too -- the
// library never offers one (D8c-3), and the check is kept where the bytes are written.
//
// -------------------------------------------------------------------------------------------
// WHAT TEXT A GLYPH CARRIES, and where it cannot (D8c-5's `/ActualText`)
// -------------------------------------------------------------------------------------------
// A glyph that is ALONE in its cluster carries the cluster's characters -- `क्ष`'s one glyph carries all three, an
// Arabic letter its one. A glyph in a cluster of SEVERAL carries the character the face's `cmap` maps to it, if one of
// the cluster's does, else nothing (`น้ำ`'s four glyphs: the consonant, the tone mark and SARA AM's two halves). One
// mapping per glyph: the first use that carries something sets it. Where glyphs cannot give their text back alone,
// `/Span << /ActualText (...) >> BDC ... EMC` gives it, in LOGICAL order:
//   - a right-to-left run (its glyphs are in display order) is wrapped WHOLE;
//   - a left-to-right run needs a span where a cluster is drawn by several glyphs, or a glyph's mapping an earlier use
//     set to something else. In a script WRITTEN WITHOUT SPACES (`spansByCluster`: Thai, Lao, Khmer, Myanmar) ONLY
//     THOSE CLUSTERS are wrapped, each in its own span, the rest of the run read through `/ToUnicode`; in any other
//     script the whole run is wrapped. Stage 8c guide I-06 (2026-12-27), Acrobat's search in an untagged file: a Thai
//     line wrapped whole (it is one run) gives no word inside it, wrapped by cluster (Edge's shape) every word read --
//     ตาราง, กรุณา, หน้า; a Hindi run wrapped whole gives its words (its span holds spaces), wrapped by cluster none --
//     in Edge's file too. Only Thai and Devanagari were read; Lao, Khmer and Myanmar follow Thai as written without
//     spaces.
// AND A LINE whose runs are displayed out of their logical order -- a right-to-left paragraph holding a Latin word, a
// left-to-right one holding two Arabic runs -- is wrapped WHOLE, its characters from its start to its ink's end in
// logical order, and its runs are then not wrapped themselves (a span inside a span with `/ActualText` is ignored by
// one reader and doubled by another): a reader extracts glyphs in the order they are drawn, so a run's own span gives
// its own characters back in order and the RUNS still come back in display order (measured at T4: PDFium read
// `مرحبا بالعالم ع Ali said: مرحبا` as `مرحبا: Ali saidمرحبا بالعالم ع`). Who wraps the line is the caller -- it
// owns the line (`pdf/ops/TypedTextWriter`, T5); `lineDisplayedOutOfOrder` says when.
//
// -------------------------------------------------------------------------------------------
// HOW A RUN IS SHOWN
// -------------------------------------------------------------------------------------------
// One `TJ` array of two-byte codes, in the order the shaper gives the glyphs (display order). A reader advances the
// pen by each glyph's `/W` width; HarfBuzz's advance can differ (a mark's is zero, a kerned pair's less), and an
// x offset moves one glyph alone, so a number in the array before a glyph moves it to its offset and one after puts
// the pen where HarfBuzz says the next glyph starts. A y offset is a text rise (`Ts`), which a `TJ` array cannot
// change, so the array is split where the rise changes, and the rise is put back to 0 after the run. The pen ends
// the run's advance past where it started. The caller owns the text object, the font and size (`Tf`), and where the
// run starts.
//
// Portable, in `rawpage_ops`: HarfBuzz stays PRIVATE (the cut is `FontSubsetter`'s).

#ifndef RAWPAGE_PDF_OPS_EMBEDDEDFONTWRITER_H
#define RAWPAGE_PDF_OPS_EMBEDDEDFONTWRITER_H

#include "core/Result.h"
#include "core/text/TextShaper.h"
#include "pdf/cos/CosObject.h"
#include "pdf/ops/FontSubsetter.h"

#include <QString>
#include <QStringView>

#include <map>
#include <memory>
#include <string>

namespace rawpage::pdf::ops {

class AppearanceObjects;

class EmbeddedFont {
public:
    // `bytes` a single sfnt (`FaceLibrary::bytes`). Refused, `error.font.refused`: bytes HarfBuzz does not read, a
    // face with no `glyf` (context `cff`), or one whose `fsType` forbids a subset (context `fsType`).
    static core::Result<EmbeddedFont> make(QString family, std::shared_ptr<const std::string> bytes);
    EmbeddedFont(EmbeddedFont&&) noexcept;
    EmbeddedFont& operator=(EmbeddedFont&&) noexcept;
    ~EmbeddedFont();

    const QString& family() const noexcept { return family_; }

    // `run` (an Embedded run of `paragraph`, as `TextShaper` gives it) shown at `size` points: the operators, every
    // glyph recorded as used. Empty for a run of another kind, or one with no glyph.
    // `spanAllowed` false: the caller has wrapped the whole line (`lineDisplayedOutOfOrder`), and no run is wrapped.
    std::string show(const core::text::ShapedRun& run, QStringView paragraph, double size, bool spanAllowed = true);
    // Whether `show` wrapped its last run, or any cluster of it, in `/ActualText`.
    bool lastRunSpanned() const noexcept { return lastSpanned_; }

    bool empty() const noexcept { return widths_.empty(); }
    // Each glyph used and its `/W` width; each glyph's characters, UTF-16.
    const std::map<unsigned, double>& widths() const noexcept { return widths_; }
    const std::map<unsigned, std::u16string>& unicode() const noexcept { return unicode_; }
    // `/BaseFont`: the tag, `+`, the family without its spaces.
    std::string baseFont() const;

    // The objects -- the Type0 font, its CIDFontType2, the descriptor, the program and `/ToUnicode` -- written into
    // `objects` under keys starting `key`; the Type0's reference. Refused when the cut is (FontSubsetter's keys).
    core::Result<cos::CosRef> write(AppearanceObjects& objects, const std::string& key) const;

    // How a glyph id is written in a content stream: `<XXXX>`.
    static std::string code(unsigned glyph);

private:
    EmbeddedFont(QString family, std::shared_ptr<const std::string> bytes, FontProgram program);
    double width(unsigned glyph);

    QString family_;
    std::shared_ptr<const std::string> bytes_;
    std::unique_ptr<FontProgram> program_;
    std::map<unsigned, double> widths_;
    std::map<unsigned, std::u16string> unicode_;
    bool lastSpanned_ = false;
};

// Whether `line`'s runs are displayed in another order than their logical one: then its text comes back from a reader
// only through one `/ActualText` around the whole line.
bool lineDisplayedOutOfOrder(const core::text::ShapedLine& line) noexcept;
// Whether a left-to-right run of `script` is wrapped cluster by cluster rather than whole: a script written without
// spaces between its words (Stage 8c guide I-06).
bool spansByCluster(core::text::Script script) noexcept;

// A PDF number as a content stream writes it: at most three decimals, no exponent, `0` for nothing.
std::string pdfNumber3(double value);
// `text` as a PDF text string in hex, UTF-16BE behind its byte-order mark: `<FEFF...>`.
std::string hexTextString(QStringView text);

} // namespace rawpage::pdf::ops

#endif // RAWPAGE_PDF_OPS_EMBEDDEDFONTWRITER_H
