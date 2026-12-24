// core/export/FlowDocument -- a document as a person READS it, the one model every text-bearing export is written from.
// Stage 8 T14 (`Stage8-SaveExport-Plan.md` D8-26; guide A-83 ... A-86). Text, HTML and RTF are written from it here, Word,
// Excel and PowerPoint at T15 and T16, and Stages 12 and 13 read the same model.
//
// -------------------------------------------------------------------------------------------
// ONE READING OF THE PAGE, NOT FOUR
// -------------------------------------------------------------------------------------------
// Four writers over four private readings of a page would each lose something different (D8-26). So the page is read
// ONCE, by the reading selection, copy, find and Reflow view already use -- `core/text/LayoutAnalyzer`'s lines, blocks,
// tables and order, walked through `TextSelection`'s `PageReading` -- and what that reading cannot say is decided here,
// once, for every format:
//   * PAGE FURNITURE: a block of one line in the outer `kFurnitureMargin` of the page, set at most 0.85 of the body or
//     repeated -- its digits aside -- in that margin of another page. Running heads and page numbers are the page's,
//     not the text's: they are LEFT OUT of the flow and COUNTED (`FlowDocument::furnitureLeftOut`).
//   * HEADINGS: where the document is TAGGED, its structure tree's `H1` ... `H6` (`FlowPage::headings`, read by the
//     caller as the outline generator reads them); otherwise a block of at most `kMaxHeadingLines` lines set larger than
//     the body, or bold throughout -- one line when it is smaller, never furniture's size -- that does not end a
//     sentence. The BODY size is the size most characters are set in over every page -- not the median line, which a page of short headings would pull up
//     (`OutlineGenerator`'s rule) -- and a heading's LEVEL is the rank of its size among the heading sizes found,
//     largest first.
//   * LIST ITEMS: a block whose first word is a marker -- a bullet, a dash, `1.`, `a)`, `iv.` -- which `LayoutAnalyzer`
//     already starts a block at. The marker is kept as written; ORDERED is a marker that counts.
//   * TABLES: `LayoutAnalyzer`'s table blocks, each line a cell. Rows by the lines' baselines, columns by the lines' left
//     edges against the grid's -- and, in a RULED table, by the page's rules, which also say where a cell SPANS: a cell
//     the rule between two columns does not cross at its row spans both.
//   * PICTURES: each placement the caller found (`FlowPage::pictures`), put before the first block in reading order that
//     starts below its top.
//   * LINKS: a run whose characters stand inside a link's rectangle carries its web address. Only web, mail and FTP
//     addresses are kept -- never a script, never a file.
//
// -------------------------------------------------------------------------------------------
// WHAT IS NEVER DROPPED SILENTLY
// -------------------------------------------------------------------------------------------
// A glyph with no trustworthy Unicode is a PLACEHOLDER, U+FFFD, one for each glyph, and counted (`unmapped`) -- never the
// engine's guess (`PageTextModel`'s S1) and never nothing. Furniture left out is counted; a picture the caller could not
// read is counted (`picturesLeft`). Everything else on the page is in the flow.
//
// -------------------------------------------------------------------------------------------
// WHAT IT DOES NOT CARRY
// -------------------------------------------------------------------------------------------
// A run's COLOUR: the page's text model holds none (`PageTextModel`, Stage 5 D5-2), so a run is black. Nested lists: a
// list item is one level. A paragraph that runs on over a page break is two. A rotated page is read in its own
// unrotated space, as every reader of the text model reads it.
//
// Headless and portable (D8-26): QtCore and `core/text/`, no engine, no widget. The pages' models are read by whoever
// calls -- the window, on the engine thread; a case, from the engine -- and the pictures by `RewriteSource::flowPictures`.

#ifndef RAWPAGE_CORE_EXPORT_FLOWDOCUMENT_H
#define RAWPAGE_CORE_EXPORT_FLOWDOCUMENT_H

#include "core/Geometry.h"
#include "core/Result.h"

#include <QByteArray>
#include <QString>

#include <cstdint>
#include <functional>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace rawpage::core::text {
class PageTextModel;
}

namespace rawpage::core {

struct Annotation;

// ------------------------------------------------------------------------------------------------------------------
// WHAT THE CALLER HANDS IN, A PAGE AT A TIME
// ------------------------------------------------------------------------------------------------------------------

// A picture the page draws, as `RewriteSource::flowPictures` found it: where, at what size of its own, and the bytes of
// a file of it -- a JPEG as the document holds it, or a PNG of its samples.
struct FlowPicture {
    int page = 0;                // 0-based
    PdfRect box;                 // in page space, the page's own units, before its /Rotate
    int width = 0;               // samples
    int height = 0;
    std::string bytes;           // the file
    QString mime;                // `image/jpeg` or `image/png`
};

// What `RewriteSource::flowPictures` answers: each placement of each picture on the pages asked, in page order and then
// the order the page draws them; and how many placements it could not read (`left`).
struct FlowPictures {
    std::vector<FlowPicture> pictures;
    int left = 0;
};

// A link's rectangle and where it goes. Only web, mail and FTP addresses are kept (`isKeptAddress`). Stage 8 guide
// I-58: or a place IN THE DOCUMENT -- `uri` empty, `page` the page it goes to (0-based) and `top` how far down, in that
// page's space (NaN: its top) -- which a writer that can hold one makes a jump to a bookmark there.
struct FlowLink {
    PdfRect rect;
    QString uri;
    int page = -1;
    double top = std::numeric_limits<double>::quiet_NaN();

    bool isInternal() const noexcept { return uri.isEmpty() && page >= 0; }
};

// Stage 8 guide I-62: a part of a page, drawn as a picture (`RewriteSource::pageRegions`).
struct FlowRegion {
    int page = 0;                // 0-based
    PdfRect box;                 // page space, before its /Rotate
};

// A heading the structure tree names, where its text starts (`IDocumentBackend::structureHeadings`' `HeadingLine`).
struct FlowHeadingHint {
    int level = 1;               // 1 ... 6
    PdfPoint at;                 // the left and the top of its text
};

struct FlowPage {
    int page = 0;                // 0-based, in the document
    PdfRect box;                 // the page's crop box: where the furniture margins and the layout grid are measured
    std::shared_ptr<const text::PageTextModel> model;   // null: a page whose text could not be read, and is said
    std::vector<FlowLink> links;
    std::vector<FlowHeadingHint> headings;
    std::vector<FlowPicture> pictures;
    int quarters = 0;            // Stage 8 T16: its /Rotate, in quarter turns clockwise, 0 ... 3
    // Stage 8 T16 (D8-27): the page drawn as printed WITHOUT ITS TEXT, as shown (its /Rotate applied) -- what a slide is
    // laid on, under its text boxes (`RewriteSource::pageBackdrops`). Absent where none was asked or none could be drawn.
    std::optional<FlowPicture> backdrop;
    // Stage 8 guide I-62: the FIGURES placed as pictures -- `FlowBuilder::figuresOf`'s regions, each drawn and put in
    // `pictures` by the caller. The text inside one is the picture's and is left out of the flow. Empty where no picture
    // of the page could be drawn: then the figure's text stays, as before.
    std::vector<PdfRect> figures;
};

// ------------------------------------------------------------------------------------------------------------------
// WHAT COMES OUT
// ------------------------------------------------------------------------------------------------------------------

struct FlowRun {
    QString text;
    QString face;                // the font's name, its subset tag taken off; empty when the engine named none
    double size = 0.0;           // points
    bool bold = false;
    bool italic = false;
    QString link;                // a web address, or empty
    // Stage 8 guide I-58: a jump to a place in the document -- `FlowBlock::anchor` of the block it lands on -- or empty.
    QString anchor;
    // Stage 8 guide I-56, I-61: the colour its first character is filled with, 0xAARRGGBB. A writer uses it only where
    // it can also keep what the text is read against (`FlowBlock::shading`), or over the page itself (PowerPoint).
    std::uint32_t colour = 0xFF000000u;

    bool sameStyle(const FlowRun& other) const noexcept
    {
        return face == other.face && size == other.size && bold == other.bold && italic == other.italic && link == other.link
               && anchor == other.anchor && colour == other.colour;
    }
};

struct FlowCell {
    int row = 0;
    int column = 0;
    int rowSpan = 1;
    int columnSpan = 1;
    std::vector<FlowRun> runs;
    QString text() const;
};

enum class FlowKind { Heading, Paragraph, ListItem, Table, Picture, PageBreak };

struct FlowBlock {
    FlowKind kind = FlowKind::Paragraph;
    int page = 0;
    PdfRect box;
    bool rightToLeft = false;

    std::vector<FlowRun> runs;   // Heading, Paragraph, ListItem
    int level = 0;               // Heading: 1 ... 6
    bool ordered = false;        // ListItem
    QString marker;              // ListItem: as written, `-` or `3.`

    int rows = 0;                // Table
    int columns = 0;
    bool ruled = false;
    std::vector<FlowCell> cells; // row by row; a place a span covers holds no cell

    int picture = -1;            // Picture: into `FlowDocument::pictures`

    // Stage 8 guide I-61: Heading, Paragraph, ListItem -- the colour of the filled rectangle the block stands on, when
    // the page sets it on one that is not white (0xAARRGGBB); absent otherwise. Its runs keep their own colours.
    std::optional<std::uint32_t> shading;
    // Stage 8 guide I-58: a name a jump in the document lands on (`FlowRun::anchor`), or empty.
    QString anchor;

    QString text() const;        // the runs, or the cells a row at a time
};

// HOW A LIST COUNTS, read from its first item's marker -- one reading for every writer that writes a real list (RTF's
// `\listtable`, Word's numbering part). A marker that does not count is a bullet, kept as written.
struct FlowListStyle {
    enum class Numbering { Bullet, Decimal, LowerRoman, UpperLetter, LowerLetter };
    Numbering numbering = Numbering::Bullet;
    int start = 1;
    QString suffix;      // `.` or `)` after the number
    QString bullet;      // the bullet as written

    static FlowListStyle of(const FlowBlock& item);
};

// A run of a line's text with no wide gap in it -- a bullet apart from its item, a table's cells apart from each other --
// and where it stands across the page (Stage 8 T16: a slide's box is one, so each sits where the page set it).
struct FlowPiece {
    QString text;
    double left = 0.0;
    double right = 0.0;
    // Stage 8 guide I-56, I-63: its first drawn character's fill colour (0xAARRGGBB), and whether every character of
    // it is drawn invisible -- a scan's OCR layer, which a slide keeps as text nobody sees.
    std::uint32_t colour = 0xFF000000u;
    bool invisible = false;
};

// The page's lines where they stand, for plain text that keeps the layout (`TextWriter`'s second mode) and for a slide's
// text boxes (`PptxWriter`, Stage 8 T16).
struct FlowLine {
    QString text;                // in reading order, unmapped glyphs as placeholders
    double left = 0.0;           // page space
    double right = 0.0;
    double baseline = 0.0;       // a vertical line's: the x its glyphs stand on
    double size = 0.0;
    // Stage 8 T16: the rest of the line's box, which way it runs, and the style of its first character -- a slide's box
    // is a line, so it carries one style.
    double bottom = 0.0;
    double top = 0.0;
    bool vertical = false;       // top to bottom
    QString face;
    bool bold = false;
    bool italic = false;
    // Its pieces, left to right as read: split where the gap between two drawn characters passes
    // `FlowBuilder::kPieceGap` of its size. One piece, the line itself, when there is no such gap; a vertical line is
    // never split. Empty only in a line built by hand.
    std::vector<FlowPiece> pieces;
};

struct FlowLayoutPage {
    int page = 0;
    PdfRect box;
    std::vector<FlowLine> lines; // top to bottom, then left to right; furniture included -- the page as it stands
    int quarters = 0;                    // Stage 8 T16: `FlowPage::quarters`
    std::optional<FlowPicture> backdrop; // Stage 8 T16: `FlowPage::backdrop`
};

struct FlowDocument {
    QString title;               // what a writer names the document by
    std::vector<FlowBlock> blocks;            // in reading order; a PageBreak between two pages' blocks
    std::vector<FlowPicture> pictures;
    std::vector<FlowLayoutPage> layout;       // every page, for the layout mode
    int pages = 0;
    double bodySize = 0.0;
    int unmapped = 0;            // placeholders written for glyphs with no Unicode
    int furnitureLeftOut = 0;    // blocks of page furniture not in `blocks`
    int picturesLeft = 0;        // set by the caller: pictures the page draws that could not be read
    int pagesUnread = 0;         // pages whose text could not be read
};

// WHAT A WRITER MAKES: the file's bytes, and -- for HTML whose pictures stand beside it -- the folder's name and the files
// in it. Bytes, never a path: `pdf/ops/ExportOps::writeFlowFiles` puts them on disk (`IDocumentBackend::writeFlowFiles`),
// because `core/` writes no file.
struct FlowFiles {
    std::string main;
    QString folder;                                         // beside the file; empty when there is none
    std::vector<std::pair<QString, std::string>> beside;    // a name in the folder, and its bytes
};

// WORD'S OWN CONVERSION, as `core/` asks for it -- Stage 8 T15 (D8-27): a PDF on disk made into `output` (`.docx` or
// `.rtf`) by whatever the caller holds -- the product's `platform::IOfficeBridge` -- answering `output` or why not. The
// backend calls it with a copy of the document in a scratch folder (`IDocumentBackend::convertThroughOffice`).
using OfficeConversion = std::function<Result<QString>(const QString& pdf, const QString& output)>;

class FlowBuilder {
public:
    static constexpr double kFurnitureMargin = 0.08;   // of the page's height, top and bottom
    // Stage 8 T16: a gap between two drawn characters of a line wider than this much of its size splits it into
    // `FlowLine::pieces`. A word gap is a space, about a quarter of the size; the slides label's bullets stand two-thirds
    // of it before their items (`corpus/labels/export-slides.json`), a table's columns several times it.
    static constexpr double kPieceGap = 0.5;
    static constexpr int kMaxHeadingLines = 3;

    static FlowDocument build(const std::vector<FlowPage>& pages, const QString& title);

    // Stage 8 guide I-62: the parts of `page` that are FIGURES drawn as vector graphics -- each drawing the page holds
    // (`PageTextModel::drawings`, a form XObject of paths) of at least `kFigureMinPaths` paths and `kFigureMinSide`
    // points a side, inside the page, at most `kFigureMaxShare` of it, and whose text covers at most `kFigureMaxText`
    // of it (a chart's labels, not a column of prose a producer wrapped in a form); overlapping ones made one. Empty
    // for a page with no model.
    static constexpr int kFigureMinPaths = 3;
    static constexpr double kFigureMinSide = 36.0;
    static constexpr double kFigureMaxShare = 0.6;
    static constexpr double kFigureMaxText = 0.15;
    static std::vector<PdfRect> figuresOf(const FlowPage& page);

    // A web, mail or FTP address: what a link may carry out of the document. Never `javascript:`, `file:` or `data:`.
    static bool isKeptAddress(const QString& uri);
    // `ABCDEF+Helvetica-Bold` -> `Helvetica-Bold`.
    static QString faceOf(const QString& engineName);

    // What a page's annotation gives a flow as a link -- a web address (`/URI`), or, since Stage 8 guide I-58, a place
    // in the document a `GoTo` or a resolved named destination goes to -- or nothing. One reading for the window and
    // every case that reads pages as it does.
    static std::optional<FlowLink> linkOf(const Annotation& annotation);
};

// THE DUMP the scorer reads (`tools/export-fidelity/score.py --format flow`): UTF-8 JSON, the blocks as written, every
// picture's size and type but not its bytes.
QByteArray flowJson(const FlowDocument& flow);

} // namespace rawpage::core

#endif // RAWPAGE_CORE_EXPORT_FLOWDOCUMENT_H
