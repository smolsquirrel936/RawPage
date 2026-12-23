// core/print/PrintPlan -- which page goes where, on which side of which sheet, before anything is drawn. Stage 8 T13
// (`Stage8-SaveExport-Plan.md` D8-24, Q5; guide A-76, A-77, A-79, A-82 and §3.9).
//
// ===========================================================================================
// WHY THE PRINT IS A PLAN FIRST (D8-24)
// ===========================================================================================
// The order and the placement are what go wrong on paper: a back side carrying the wrong page, a page cut off at the
// printer's unprintable edge, the second copy starting on the back of the first copy's last sheet. Each looks fine on the
// screen and costs a ream to find. So they are arithmetic here, headless -- QtCore and std only -- and `tst_printplan`
// holds them against tables written BY HAND. `ui/print/PagePrinter` draws exactly what a plan says and decides nothing,
// and the print dialog's preview is the SAME plan drawn small (guide A-79): a preview computed apart from the print is
// how the two come to disagree.
//
// ===========================================================================================
// THE PAGES
// ===========================================================================================
// All, the current page, a RANGE as the page dialogs take one (`core::parsePageRanges`: numbers from 1, never labels),
// or the thumbnails selected; then ODD or EVEN by page NUMBER (page 1 is odd, as `core::filterPages` counts) -- in
// ascending order, each page once. REVERSED prints the SHEETS last first, each sheet's front still before its back, so a
// face-down stack comes out in order and a duplex sheet keeps its pair: pages 1 ... 3 two-sided reversed are the sheet
// (3, blank) and then (1, 2). One-sided, that is the pages last first.
//
// ===========================================================================================
// THE SHEET -- POINTS FROM ITS TOP LEFT, y DOWNWARD, AS THE PRINTER DRAWS
// ===========================================================================================
// Everything a plan places is in points of the SHEET AS ORIENTED, from its top-left corner, y downward (`SheetRect`):
// the space a printer's painter draws in with the whole paper as its page, scaled by the resolution (`toPixels`). A
// LANDSCAPE sheet is the portrait paper turned a quarter COUNTER-CLOCKWISE -- what Windows calls landscape
// (`DC_ORIENTATION`'s 90) -- so the paper's top edge is the sheet's left, and the printer's unprintable margins turn with it.
// `PrintPaper` is given as the printer states it; a paper given wider than tall is taken as the same paper turned.
//
// ORIENTATION. PORTRAIT and LANDSCAPE fix the sheet and never turn a page. AUTO keeps the paper as the printer holds it,
// portrait, and TURNS a page whose shape is the other way -- wider than tall on a portrait sheet -- a quarter
// counter-clockwise (`PageRotation::Clockwise270`), its top to the sheet's left, as Acrobat's *Auto portrait/landscape*
// does. A square page is portrait. On a duplex sheet a turned page's back reads upright only when the printer flips on
// the SHORT edge; which edge is the person's to choose, as in every print dialog.
//
// SCALING, of the page as it SHOWS -- its crop box turned by its `/Rotate` and any unsaved turn -- into the PRINTABLE
// area: FIT, the largest that fits, up or down; SHRINK ONLY, fit but never above 100 %; ACTUAL SIZE, 100 %; a PERCENT,
// 10 ... 400. CENTRED on the printable area, or at its top-left. What falls outside the printable area is clipped to it
// (`PrintPlacement::clip`): a page larger than the paper printed at actual size loses its edges on paper, as it must.
//
// ===========================================================================================
// IMPOSED AT PRINT TIME (Stage 7's Q5(b)) -- n-up and booklets through `core/doc/Imposition`, unchanged
// ===========================================================================================
// The pages chosen are imposed as Stage 7 imposes them into a new document (`planImposition`): its sheet is the paper,
// its duplex this plan's, its orientation this plan's (AUTO choosing the one in which the first page fits its cell
// larger), and NO MARKS -- crop marks, registration, the colour bar and the label are a press's, drawn by Stage 7's
// assembly. A cell's page is placed where the imposition puts it, clipped to its cell and to the printable area; a back
// side the imposition half-turns (`ImposedSide::turned`) has every page on it drawn turned half (`PageRotation::Half`).
// Scaling does not apply: imposition fits each page to its cell. Nothing is opened and no document is made (guide A-82).
//
// ===========================================================================================
// SIDES, SHEETS, COPIES
// ===========================================================================================
// ONE-SIDED, every side is a sheet. DUPLEX (either edge), a sheet's front and back follow each other, and a sheet whose
// back has nothing is given an EMPTY back, so the next sheet -- and the next copy -- starts on a front. A booklet is
// always fronts and backs; printed one-sided it is fed through twice, every side its own pass (`DuplexFlip::OneSided`).
// COPIES are planned here, not left to a driver: the same rule for every printer -- Qt's engine copies by the driver
// only where the driver says it can, a PDF engine never -- at the cost of drawing each copy again. COLLATED, each copy
// is every sheet in order; NOT, each SHEET is repeated -- front and back together -- before the next.
//
// Refused, by key: `error.print.badSpec` naming the field (copies 1 ... 999, a percent 10 ... 400, a resolution
// 72 ... 600 dpi, paper 1 ... 200 inches a side with a printable area of at least half an inch inside it); `error.print.noPages`
// (nothing left after the parity); `error.print.tooManySheets` (more than `kMaxPrintSides` sides with the copies);
// `core::parsePageRanges`' and `planImposition`'s own.
//
// Pure: QtCore and std only -- `tst_printplan` in `rawpage_tests`; on the engine, `tst_printproduct`.

#ifndef RAWPAGE_CORE_PRINT_PRINTPLAN_H
#define RAWPAGE_CORE_PRINT_PRINTPLAN_H

#include "core/Geometry.h"
#include "core/Result.h"
#include "core/doc/Imposition.h"
#include "core/doc/PageRanges.h"

#include <QString>

#include <cstdint>
#include <string_view>
#include <vector>

namespace rawpage::core {

enum class PrintPageSet : std::uint8_t { All, Current, Range, Selected };
enum class PrintScaling : std::uint8_t { Fit, ShrinkOnly, ActualSize, Percent };
enum class PrintLayout : std::uint8_t { Pages, NUp, Booklet };

inline constexpr int kMaxPrintCopies = 999;
inline constexpr double kMinPrintPercent = 10.0;
inline constexpr double kMaxPrintPercent = 400.0;
inline constexpr int kMinPrintDpi = 72;
inline constexpr int kMaxPrintDpi = 600;        // D8-24: a page leaves at the printer's resolution, never above this
inline constexpr double kMinPaperSide = 72.0;   // one inch
inline constexpr double kMaxPaperSide = 14400.0;
inline constexpr double kMinPrintable = 36.0;   // half an inch, either way
inline constexpr int kMaxPrintSides = 200000;

// A rectangle of the sheet as oriented: points from its top-left corner, y downward.
struct SheetRect {
    double x = 0.0;
    double y = 0.0;
    double width = 0.0;
    double height = 0.0;
    double right() const noexcept { return x + width; }
    double bottom() const noexcept { return y + height; }
    bool isEmpty() const noexcept { return !(width > 0.0 && height > 0.0); }
    bool operator==(const SheetRect&) const = default;
};

// The same in the printer's pixels.
struct PixelRect {
    int x = 0;
    int y = 0;
    int width = 0;
    int height = 0;
    bool isEmpty() const noexcept { return width <= 0 || height <= 0; }
    bool operator==(const PixelRect&) const = default;
};

// What the printer says of the paper it will print on.
struct PrintPaper {
    PdfSize size{612.0, 792.0};   // points, as the printer holds it
    SheetRect printable;          // what it can mark, in the same orientation, from the top-left; empty: all of it
    int dpi = 600;                // the resolution the job is drawn at, both ways
};

struct PrintSpec {
    PrintPageSet pages = PrintPageSet::All;
    QString range;                                  // `PrintPageSet::Range`'s text
    PageParity parity = PageParity::Any;
    bool reversed = false;
    PrintScaling scaling = PrintScaling::Fit;
    double percent = 100.0;                         // `PrintScaling::Percent`'s
    SheetOrientation orientation = SheetOrientation::Auto;
    bool centre = true;
    int copies = 1;
    bool collate = true;
    DuplexFlip duplex = DuplexFlip::OneSided;
    PrintLayout layout = PrintLayout::Pages;
    // `NUp` and `Booklet`: the imposition, whose `sheet`, `duplex`, `orientation` and marks this plan sets; its layout
    // is `layout`'s.
    ImpositionSpec imposition;
    bool operator==(const PrintSpec&) const = default;
};

// What the document says: each page's size AS SHOWN (rotation applied), the current page, the thumbnails selected.
// APPENDED (Stage 8 T17, D8-24, D8-29) are pages of ANOTHER document printed after the chosen ones -- the comments summary --
// each once, in order, whatever the page set and the parity; a placement names the k-th as page `shown.size() + k`, and
// they are laid out, two-sided, imposed, reversed and copied with the rest, as one more run of pages.
struct PrintDocument {
    std::vector<PdfSize> shown;
    int current = 0;                 // 0-based
    std::vector<int> selected;       // 0-based, any order
    std::vector<PdfSize> appended;
};

struct PrintPlacement {
    int page = -1;                                  // the document's page, 0-based
    SheetRect placed;                               // the page as it shows, turned by `turn`, scaled to this
    SheetRect clip;                                 // what of `placed` may be marked
    PageRotation turn = PageRotation::None;         // clockwise, applied to the page as it shows
    bool operator==(const PrintPlacement&) const = default;
};

struct PrintSide {
    int copy = 0;
    int sheet = 0;                                  // of one copy, from 0, in the order printed
    bool back = false;
    std::vector<PrintPlacement> placements;         // none: an empty side
    bool operator==(const PrintSide&) const = default;
};

struct PrintPlan {
    PdfSize sheet;                                  // as oriented
    bool landscape = false;
    SheetRect printable;                            // as oriented
    int dpi = 600;
    DuplexFlip duplex = DuplexFlip::OneSided;       // what the printer is told -- a booklet printed one-sided is fed twice
    std::vector<int> pages;                         // the pages chosen, ascending -- then the appended ones (S8 T17)
    int documentPages = 0;                          // the document's own page count: a placement past it is appended
    int appendedPages = 0;                          // ... and how many are
    int sheetsPerCopy = 0;
    int copies = 1;
    std::vector<PrintSide> sides;                   // every side the printer receives, in order, every copy
};

// The pages `spec` chooses of `document`, ascending -- refused by `parsePageRanges`' keys and `error.print.noPages`.
Result<std::vector<int>> choosePrintPages(const PrintSpec& spec, const PrintDocument& document);

Result<PrintPlan> planPrint(const PrintSpec& spec, const PrintPaper& paper, const PrintDocument& document);

// Points to the printer's pixels at `dpi`, each edge rounded to the nearest pixel.
PixelRect toPixels(const SheetRect& rect, int dpi) noexcept;

// The paper's printable area as a sheet of that orientation holds it (the header's turn), and the empty one as the whole.
SheetRect orientPrintable(const PrintPaper& paper, bool landscape) noexcept;

std::string_view printScalingName(PrintScaling scaling) noexcept;
std::string_view printLayoutName(PrintLayout layout) noexcept;

} // namespace rawpage::core

#endif // RAWPAGE_CORE_PRINT_PRINTPLAN_H
