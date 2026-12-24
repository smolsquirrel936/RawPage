// core/doc/Report -- a NEW document drawn from nothing but a description: sheets of text, lines and boxes, with pages of
// an open document placed on them. Stage 8 T17 (`Stage8-SaveExport-Plan.md` D8-29); the comparison's two documents (T18,
// D8-30) are drawn through the same description.
//
// -------------------------------------------------------------------------------------------
// THE PLAN IS `core/`'s; `pdf/ops/ReportBuilder` DRAWS IT AND DECIDES NOTHING
// -------------------------------------------------------------------------------------------
// Where every line of text starts, where a page is placed and what each connector joins is decided headless, where a case
// reaches it with no engine (`core/doc/CommentSummary`'s `planSummary`, held by `tst_commentsummary`). The builder copies
// each placed page once (`ObjectGraphCopier`, as an imposition does), draws it as a form at its place, draws on it the
// APPEARANCES the plan names -- the comments the report is about, so the page shows what it is a summary of -- and then the
// boxes, the lines and the text, in that order, so a connector lies over the page it points into and the text over all.
//
// TEXT IS DRAWN IN `TypedFaces::Embedded` since Stage 8c T8 (`core/doc/TypedText.h`): Helvetica for WinAnsi and any other
// script in a face this machine lends, embedded, one font object per face for the whole report (D8c-6) -- with none lent,
// D6-7's faces. A report's text must still be DRAWABLE before it gets here -- `drawableText` turns each character NO face
// can show into its code point, `‹U+1F970›`, and counts it (D8c-8) -- and the builder refuses, by
// `error.edit.typedCharacterRefused`, a string that is not: the plan's mistake, never a character silently dropped. One
// `ReportText` is one line; the plan breaks lines (`reportLines`, each a shaped line's text in LOGICAL order).
//
// COORDINATES are a sheet's own: points from its LOWER-left corner, y upward, as PDF draws -- not the print plan's.
//
// Pure: QtCore and std only.

#ifndef RAWPAGE_CORE_DOC_REPORT_H
#define RAWPAGE_CORE_DOC_REPORT_H

#include "core/Geometry.h"
#include "core/Result.h"
#include "core/doc/Annotation.h"
#include "core/doc/TypedText.h"

#include <QByteArray>
#include <QString>
#include <QStringView>

#include <array>
#include <optional>
#include <vector>

namespace rawpage::core {

using ReportColour = std::array<double, 3>;   // RGB, 0 ... 1

inline constexpr ReportColour kReportBlack{0.0, 0.0, 0.0};
inline constexpr ReportColour kReportWhite{1.0, 1.0, 1.0};

// One line of text: its baseline starts at `at`.
struct ReportText {
    PdfPoint at;
    double size = 10.0;
    QString text;                   // drawable (`drawableText`), one line -- no line break
    ReportColour colour = kReportBlack;
    bool operator==(const ReportText&) const = default;
};

struct ReportLine {
    PdfPoint from;
    PdfPoint to;
    double width = 0.75;
    ReportColour colour = kReportBlack;
    bool operator==(const ReportLine&) const = default;
};

// A box filled, stroked, or both.
struct ReportBox {
    PdfRect rect;
    std::optional<ReportColour> fill;
    std::optional<ReportColour> stroke;
    double width = 0.5;
    bool operator==(const ReportBox&) const = default;
};

// A page of the source as a reader SHOWS it -- its crop box turned by its rotation -- scaled onto `placed`, clipped to it;
// and over it the normal appearances of `appearances`: annotations of that page, each named by its POSITION in the page's
// `/Annots` as the model lists it now (`AnnotationStore::placementsOf`) -- one name for an annotation read from the file, a
// direct one and one made this session alike -- and drawn where the page puts it.
struct ReportPlacedPage {
    int page = -1;                               // the source's, 0-based
    PdfRect placed;
    std::vector<int> appearances;
    bool operator==(const ReportPlacedPage&) const = default;
};

// STAGE 8 T18 (D8-30): a LINK on a sheet -- an area a reader clicks. It goes to another sheet of the report, at `top` on it
// (`/XYZ`, the left edge kept), or -- with `file` set -- to page `filePage` of ANOTHER document (`/GoToR`), the comparison's
// summary made on its own pointing into the documents it compared. A link draws nothing (`/Border [0 0 0]`).
struct ReportLink {
    PdfRect rect;
    int sheet = -1;                 // the report's own sheet, 0-based; -1 when `file` is set
    double top = 0.0;               // where on that sheet the reader is put, in its points
    QString file;                   // another document's path, as written in `/F`
    int filePage = -1;              // its page, 0-based
    bool operator==(const ReportLink&) const = default;
};

struct ReportSheet {
    PdfSize size;
    std::vector<ReportPlacedPage> pages;
    std::vector<ReportBox> boxes;
    std::vector<ReportLine> lines;
    std::vector<ReportText> texts;
    // STAGE 8 T18 (D8-30): REAL ANNOTATIONS on the sheet, in the sheet's own points -- each written as RawPage writes one it
    // creates (`pdf/ops/AnnotationOps::createdDictionary`), with the appearance `pdf/ops/AppearanceStreamBuilder` draws, so a
    // reader's comment list shows them. Its `page` is not read: the sheet is its page. Then the links.
    std::vector<Annotation> annotations;
    std::vector<ReportLink> links;
};

struct ReportSpec {
    std::vector<ReportSheet> sheets;
    TypedFont han = TypedFont::Simplified;       // the forms a CJK character is drawn in
};

// The report, in memory: one revision, verified as an imposition is.
struct ReportDocument {
    QByteArray bytes;
    int pageCount = 0;
    int pagesPlaced = 0;           // placements drawn, over every sheet
    int appearancesDrawn = 0;
    int appearancesMissing = 0;    // named by the plan, with no normal appearance to draw: the page shows nothing for them
    int annotationsWritten = 0;    // T18: the sheets' own annotations (`ReportSheet::annotations`)
    int linksWritten = 0;          // ... and links
};

inline constexpr int kMaxReportSheets = 20000;

// ---- Text a report can draw ------------------------------------------------------------------------------------------

// `text` with every character no face can show written as its code point -- `‹U+1F970›`; with no faces lent, D6-7's rule,
// `‹U+0416›` -- and each
// such character counted into `replaced`. A tab becomes a space; a line break is kept; a lone surrogate is a character
// none can show. What comes back always lays out (`layoutTypedText`).
QString drawableText(QStringView text, int* replaced = nullptr);

// `text` (drawable) broken into lines at most `width` points wide at `size` -- `layoutTypedText`'s breaks, each line's
// runs joined; a paragraph break is a line of its own and nothing is dropped. A word wider than the line that holds code
// points is cut only BETWEEN whole `‹U+…›` tokens (Stage 8 guide I-52). Moved here from `CommentSummary` at T18, which
// lays out the comparison's summary with it too.
std::vector<QString> reportLines(const QString& text, double size, double width, TypedFont han);
// The width `text` lays out at `size`, in points.
double reportTextWidth(const QString& text, double size, TypedFont han);

// ---- Pages placed --------------------------------------------------------------------------------------------------

// The matrix (a b c d e f) that takes page space onto `placed`: the page as SHOWN -- `cropBox` turned CLOCKWISE by `rotate`
// (0, 90, 180, 270), its lower-left corner at the origin -- scaled onto `placed`'s size and moved to its corner. The same
// matrix `pdf/ops/PageStamp::showMatrix` draws with, so a rectangle of the page mapped by it lands where the page drew it.
std::array<double, 6> placedPageMatrix(const PdfRect& cropBox, int rotate, const PdfRect& placed) noexcept;
// `rect`, of page space, as `matrix` places it: the box round its four corners.
PdfRect mapRect(const std::array<double, 6>& matrix, const PdfRect& rect) noexcept;

} // namespace rawpage::core

#endif // RAWPAGE_CORE_DOC_REPORT_H
