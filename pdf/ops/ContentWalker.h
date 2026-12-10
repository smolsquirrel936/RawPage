// pdf/ops/ContentWalker -- what a document's pages SHOW: which codes of which fonts, which images and how large, which
// colour spaces, whether anything is transparent, and how tall a page's tiling patterns are. Stage 8 T3
// (`Stage8-SaveExport-Plan.md` D8-6; guide A-20 … A-23).
//
// ONE WALKER for the optimizer, the font subsetter, the conformance checker and the picture export, because four would
// disagree about the corners: a glyph shown only inside a tiling pattern inside a comment's appearance is shown, and a
// subsetter that missed it would delete it. So everything a page can draw is followed: its content, form XObjects,
// tiling patterns where they are painted with, Type 3 glyph procedures, soft masks' groups, and every state of every
// annotation's appearance, shown or not.
//
// -------------------------------------------------------------------------------------------
// IT NEVER SAYS MORE THAN IT READ
// -------------------------------------------------------------------------------------------
// A caller deletes things on the strength of this. So what could not be read is said where it is:
//   * `PageUse::complete` is false where anything the page draws was not followed to its end -- a stream that does not
//     decode, one past the depth or the work allowed. Nothing may then be taken for unused.
//   * `FontUse::codesKnown` is false for a font whose strings could not be divided into codes.
//   * A form that draws ITSELF stops at the second, as PDFium stops it, and the page is still complete: that is all
//     there is to see. It is noted.
// Content that is damaged and read past is noted (`WalkNote`) and does not make a page incomplete: the engine reads past
// it too.
//
// -------------------------------------------------------------------------------------------
// HOW MUCH WORK A PAGE MAY BE
// -------------------------------------------------------------------------------------------
// A form is walked again for each time it is drawn, because what it inherits -- the font, the colour, the size -- may
// differ. A file can ask for that without end: ten forms that each draw the next ten times are ten thousand million.
// So past `kExactWork` of repeated work a form is walked again only where that could say something new: not under a
// state it was already walked under, unless it draws something whose SIZE is asked for, at a size not yet seen. Counts
// are then at least what they say (`PageUse::countsExact`). Past `kMaxRepeatedWork` nothing is repeated at all and
// the page is not complete. What is walked for the first time has no limit but its own length.
//
// WHAT IT READS is the file an `XrefTable` was made of -- not a session's unsaved edits. And not an ENCRYPTED one, whose
// streams `pdf/cos/` cannot read before Stage 10: a caller that must know of one asks elsewhere, or takes the worst.

#ifndef RAWPAGE_PDF_OPS_CONTENTWALKER_H
#define RAWPAGE_PDF_OPS_CONTENTWALKER_H

#include "core/Result.h"
#include "pdf/cos/ContentStreamParser.h"
#include "pdf/cos/CosObject.h"
#include "pdf/ops/CodeSpace.h"

#include <array>
#include <compare>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

namespace rawpage::pdf::cos {
class XrefTable;
}

namespace rawpage::pdf::ops {

// Which font, image or profile: its object -- or, for one written where it is used, that object and the place in it.
struct UseKey {
    long long object = 0;
    std::string place;   // empty for an object of its own; "/Font/F1", "@120" for an inline image at byte 120
    auto operator<=>(const UseKey&) const = default;
};

struct FontUse {
    cos::CosObject dictionary;
    bool codesKnown = true;
    std::set<CharCode> codes;   // shown anywhere in what was walked
    // Stage 8 T10 (D8-18): shown at least once in a render mode other than 3, *neither fill nor stroke* -- what PDF/A
    // requires embedded (ISO 19005-1 6.3.4). A font shown only invisibly, as an OCR layer's is, is not drawn.
    bool rendered = false;
};

// How often a code was shown on a page: in its content and the forms drawn there, which is what a text extractor reads;
// and in its patterns, glyph procedures, masks and annotations' appearances.
struct ShownCount {
    long long inContent = 0;
    long long elsewhere = 0;
};

struct ImagePlacement {
    int page = 0;
    std::array<double, 6> matrix{1, 0, 0, 1, 0, 0};   // the unit square to the page's own space, before its /Rotate
    double width() const noexcept;                    // the lengths of its sides, in the page's units
    double height() const noexcept;
};

// A colour space painted with. `family` is ISO 32000-1's name (`DeviceRGB`, `ICCBased`, `Separation`, `Pattern`), and
// `base` the family of what an Indexed, Separation, DeviceN or Pattern one is over. `key` names the profile of an
// ICCBased one and the array of any other. A device space a page remaps (/DefaultRGB) is what it is remapped to.
struct ColourSpaceUse {
    std::string family;
    std::string base;
    UseKey key;
    auto operator<=>(const ColourSpaceUse&) const = default;
};
enum ColourUse : unsigned { FilledWith = 1, StrokedWith = 2, ImageIn = 4, ShadedWith = 8 };

struct ImageUse {
    cos::CosObject dictionary;   // an inline image's with its abbreviations written out
    std::string inlineData;      // an inline image's data, still encoded
    bool isInline = false;
    bool stencil = false;
    long long width = 0;         // in samples
    long long height = 0;
    ColourSpaceUse colourSpace;  // empty for a stencil, and for a JPEG 2000 image that says its own
    long long drawn = 0;         // times
    // The first `kMaxPlacements` of them; the sizes below are over all.
    std::vector<ImagePlacement> placements;
    double widest = 0.0;         // each over every time it was drawn, so a caller must serve both
    double tallest = 0.0;
};

// What on a page is transparent (ISO 32000-1 clause 11), each where it is used, not where it is declared.
enum TransparencyUse : unsigned {
    BlendsOver = 1,         // a blend mode that is not Normal
    ConstantAlpha = 2,      // /CA or /ca below 1
    SoftMasked = 4,         // a graphics state's /SMask
    ImageMasked = 8,        // an image with an /SMask, or with its own alpha
    Grouped = 16,           // a form that is a transparency group
    PageGrouped = 32,       // the page's own /Group: how it is composed, by itself nothing transparent
};

enum class WalkProblem {
    Content,            // `content` says what
    NoSuchResource,     // a name the resources do not hold, or that is not what the operator needs
    DrawsItself,        // a stream met again while it is being drawn
    NotDecoded,         // a stream that does not decode: incomplete
    TooDeep,            // incomplete
    TooMuch,            // the work allowed is used up: incomplete
    CodesUnknown,       // a composite font whose CMap says nothing
};
struct WalkNote {
    WalkProblem problem = WalkProblem::Content;
    cos::ContentNote content = cos::ContentNote::UnknownOperator;
    long long object = 0;   // the stream it is in; the page's object for its content
    std::string what;       // the operator, or the resource
};

struct PageUse {
    long long object = 0;
    bool complete = true;
    bool countsExact = true;
    std::map<UseKey, std::map<CharCode, ShownCount>> shown;
    std::map<ColourSpaceUse, unsigned> colourSpaces;   // `ColourUse` flags
    unsigned transparency = 0;                         // `TransparencyUse` flags
    // The largest extents, in the page's units, of a tiling pattern's cell painted with on it: its /BBox through
    // everything it is drawn under. A region of the page is drawn right only with this much round it, which
    // `pdf/render/PdfiumRasterizer` adds to every tile and band (through `PatternCells`) and throws away.
    double cellWidth = 0.0;
    double cellHeight = 0.0;
    std::vector<WalkNote> notes;   // at most `ContentWalker::kMaxNotes`

    // Stage 8 T10 (D8-18) -- what a conformance check must NAME, not only know:
    //   * the object that first made the page transparent in each way (`TransparencyUse` bit -> object): the graphics
    //     state, the image, the form; the page's own object for its `/Group`;
    //   * every operator no reader knows, by the stream it is in -- INSIDE `BX`/`EX` too, which the parser's notes leave
    //     out on purpose (a reader may skip them there) and PDF/A forbids all the same (ISO 19005-1 6.2.10);
    //   * every rendering intent the `ri` operator names, by the stream it is in.
    // Each list holds at most `ContentWalker::kMaxNotes`.
    std::map<unsigned, long long> transparencyAt;
    std::vector<std::pair<long long, std::string>> unknownOperators;
    std::vector<std::pair<long long, std::string>> renderingIntents;
};

struct ContentUse {
    std::map<UseKey, FontUse> fonts;
    std::map<UseKey, ImageUse> images;
    std::map<int, PageUse> pages;      // by page index, those walked
    bool complete() const noexcept;    // every page walked is
};

class ContentWalker {
public:
    // The table must outlive the walker. Not const: reading an object decodes the stream it is packed in.
    explicit ContentWalker(cos::XrefTable& table);
    ~ContentWalker();
    ContentWalker(const ContentWalker&) = delete;
    ContentWalker& operator=(const ContentWalker&) = delete;

    // Walks the page whose dictionary is `object`, as page `index`, into `use()`.
    void page(long long object, int index);
    const ContentUse& use() const noexcept { return use_; }
    ContentUse take() noexcept { return std::move(use_); }

    // Every page of the document.
    static core::Result<ContentUse> document(cos::XrefTable& table);

    // Whether anything the page could draw DECLARES a tiling pattern: its resources and those of the streams they name,
    // no content read. False for nearly every page there is, and then `cellWidth` and `cellHeight` would be 0.
    static bool declaresTilingPattern(cos::XrefTable& table, long long page);

    static constexpr int kMaxDepth = 40;                          // streams inside streams; PDFium's own limit
    // Repeated work a page: a stream entered again, an operator in it, sixteen bytes of one. Half a second at the most.
    static constexpr long long kExactWork = 50'000;               // ... before it is pruned
    static constexpr long long kMaxRepeatedWork = 500'000;        // ... and before it ends
    static constexpr std::size_t kMaxPlacements = 256;
    static constexpr std::size_t kMaxNotes = 100;

private:
    class Walk;
    cos::XrefTable& table_;
    ContentUse use_;
    std::unique_ptr<Walk> walk_;
};

} // namespace rawpage::pdf::ops

#endif // RAWPAGE_PDF_OPS_CONTENTWALKER_H
