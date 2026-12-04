// pdf/cos/ContentStreamParser -- a content stream as the operators it is made of. Stage 8 T3, the READING half
// (`Stage8-SaveExport-Plan.md` D8-6); the rewriting half is Stage 10's.
//
// SCOPE. Bytes in, operators out, one at a time: which operator, its operands, where in the bytes it is, and an inline
// image's data. It knows ISO 32000-1 Table A.1 and what each operator takes. It does not know what any of them MEANS:
// the graphics state, fonts and resources are `pdf/ops/ContentWalker`'s.
//
// -------------------------------------------------------------------------------------------
// TOLERANT, AS THE LEXER AND THE PARSER ARE
// -------------------------------------------------------------------------------------------
// It never fails and never throws. What is damaged is NOTED and the reading goes on, because a page with one bad
// operator still shows the rest, and every caller here asks what a page SHOWS. The notes are for the tests, for the
// conformance checker (T10) and for a person reading a report; `ContentNote` says which there are.
//
//   * An operator with TOO FEW operands is given, with `usable` false: no reader can act on it.
//   * One with MORE than it takes keeps its last ones, which is what a reader that takes them off a stack does.
//   * One whose operands are of another TYPE is noted and still usable; `CosObject`'s accessors answer for it.
//   * A word that is no operator is given as `ContentOp::Unknown` with what stood before it -- noted unless it stands
//     between `BX` and `EX`, where the standard says it is to be passed over in silence (7.8.2).
//
// -------------------------------------------------------------------------------------------
// WHERE AN INLINE IMAGE ENDS (8.9.7)
// -------------------------------------------------------------------------------------------
// `BI ... ID <data> EI`, and the data is binary that may itself hold ` EI `. So the end is COMPUTED, not looked for:
// from the size its own dictionary states where nothing encodes it, and from the encoding where something does -- the
// byte after `>`, `~>`, a run-length or LZW end code, the end of the zlib stream, a JPEG's last marker. Only where
// neither gives an answer that `EI` follows -- CCITT data, a colour space nobody can resolve, a dictionary that lies --
// is the next `EI` looked for, and the note says the length was guessed. An image arrives as ONE operator,
// `ContentOp::InlineImage`, whose operands are its dictionary's keys and values in turn.
//
// ONE SEQUENCE. A page's content may be several streams, divided between any two tokens (7.8.2), so it is JOINED before
// it is parsed: `join` puts a space between them, as PDFium does.
//
// Portable std C++, like the rest of `pdf/cos/`.

#ifndef RAWPAGE_PDF_COS_CONTENTSTREAMPARSER_H
#define RAWPAGE_PDF_COS_CONTENTSTREAMPARSER_H

#include "pdf/cos/CosObject.h"
#include "pdf/cos/Lexer.h"
#include "pdf/cos/Parser.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace rawpage::pdf::cos {

// ISO 32000-1 Table A.1. `InlineImage` is BI, ID, the data and EI together.
enum class ContentOp : std::uint8_t {
    Unknown,
    // graphics state
    Save, Restore, Concat, LineWidth, LineCap, LineJoin, MiterLimit, Dash, RenderingIntent, Flatness, GraphicsState,
    // paths
    MoveTo, LineTo, CurveTo, CurveToV, CurveToY, ClosePath, Rectangle,
    Stroke, CloseStroke, Fill, FillEvenOdd, FillStroke, FillStrokeEvenOdd, CloseFillStroke, CloseFillStrokeEvenOdd, EndPath,
    Clip, ClipEvenOdd,
    // text
    BeginText, EndText, CharSpace, WordSpace, HorizontalScale, Leading, Font, RenderMode, Rise,
    MoveText, MoveTextLeading, TextMatrix, NextLine, ShowText, ShowTextArray, NextLineShow, NextLineSpacingShow,
    GlyphWidth, GlyphWidthBox,
    // colour
    StrokeSpace, FillSpace, StrokeColour, StrokeColourN, FillColour, FillColourN,
    StrokeGrey, FillGrey, StrokeRgb, FillRgb, StrokeCmyk, FillCmyk,
    // painting
    Shading, InlineImage, XObject,
    // marked content and compatibility
    MarkPoint, MarkPointProperties, BeginMarked, BeginMarkedProperties, EndMarked, BeginCompatibility, EndCompatibility,
};

// The operator a word is, or `Unknown`. `BI`, `ID` and `EI` are not words of their own here.
ContentOp contentOpFrom(std::string_view word) noexcept;
// How it is written; `BI` for an inline image, empty for `Unknown`.
std::string_view contentOpName(ContentOp op) noexcept;

enum class ContentNote : std::uint8_t {
    UnknownOperator,
    TooFewOperands,
    ExtraOperands,
    WrongOperandType,
    OperandsLeftOver,          // at the end, with no operator after them
    UnterminatedString,        // the stream ends inside a string
    DamagedToken,              // any other token the lexer had to tolerate
    DamagedObject,             // an array or a dictionary among the operands
    UnbalancedRestore,         // Q with no q
    UnclosedSave,              // q with no Q, at the end
    UnbalancedText,            // BT inside BT, ET with no BT, or BT with no ET at the end
    UnbalancedMarked,          // EMC with no BMC or BDC, or one with no EMC at the end
    InlineImageDictionary,     // a key that is no name, a value missing, or no ID
    InlineImageLengthGuessed,  // its end was looked for, not computed
    InlineImageNoEnd,          // no EI at all
};
const char* contentNoteName(ContentNote note) noexcept;

struct ContentNoteRecord {
    ContentNote note = ContentNote::UnknownOperator;
    std::size_t offset = 0;
    std::string what;   // the operator's word, where it is one's
};

struct ContentOperator {
    ContentOp op = ContentOp::Unknown;
    std::string_view word;               // as written, in the parser's source
    std::vector<CosObject> operands;     // each with its span in the source
    bool usable = true;                  // it has every operand it needs
    std::size_t offset = 0;              // from its first operand ...
    std::size_t length = 0;              // ... to the end of its word
    std::size_t dataOffset = 0;          // an inline image's data, still encoded
    std::size_t dataLength = 0;
};

class ContentStreamParser {
public:
    // How many components a colour space has -- for an unencoded inline image whose /CS is a name in the page's
    // resources, which this class cannot see. 0 for one nobody can resolve.
    using ComponentCount = std::function<int(const CosObject& colourSpace)>;

    // `source` must outlive the parser and what it returns.
    explicit ContentStreamParser(std::string_view source, ComponentCount components = {});

    // The next operator, or nothing at the end.
    std::optional<ContentOperator> next();

    // At most `kMaxNotes` are kept; `noteCount` counts them all.
    const std::vector<ContentNoteRecord>& notes() const noexcept { return notes_; }
    std::size_t noteCount() const noexcept { return noteCount_; }
    static constexpr std::size_t kMaxNotes = 1000;

    // The operands one operator may have before the oldest are let go. DeviceN's limit is 32 (Annex C).
    static constexpr std::size_t kMaxOperands = 256;

    // A page's streams as the one sequence they are.
    static std::string join(const std::vector<std::string_view>& streams);

private:
    void note(ContentNote which, std::size_t offset, std::string_view what = {});
    void noteToken(const Token& token);
    CosObject operandFrom(const Token& token);
    void finish(ContentOperator& done, const Token& word);
    void balance(const ContentOperator& done);
    ContentOperator inlineImage(const Token& begin);
    void placeInlineData(ContentOperator& image);
    std::optional<std::size_t> computedEnd(const ContentOperator& image, std::size_t from);
    bool endsAt(std::size_t position, std::size_t* after) const;

    std::string_view source_;
    ComponentCount components_;
    Lexer lexer_;
    Parser objects_;
    std::vector<ContentNoteRecord> notes_;
    std::size_t noteCount_ = 0;
    int saves_ = 0;
    int marks_ = 0;
    int compatibility_ = 0;
    bool inText_ = false;
    bool ended_ = false;
    // What the searches for an inline image's end may read in all. Without it a stream of nothing but images that
    // never end would be read from each of them to the end.
    std::size_t searchLeft_ = 0;
};

} // namespace rawpage::pdf::cos

#endif // RAWPAGE_PDF_COS_CONTENTSTREAMPARSER_H
