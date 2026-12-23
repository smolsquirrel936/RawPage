// core/text/ComparisonReport -- the comparison's two documents, PLANNED: a summary of every difference, and the annotated
// report -- that summary in front of the newer document's pages, each difference on them a real annotation. Stage 8 T18,
// decision D8-30 (`Stage8-SaveExport-Plan.md` §3.8); guide cases A-99, A-100 and M-10.
//
// -------------------------------------------------------------------------------------------
// WHAT IS IN IT IS WHAT THE COMPARISON WINDOW LISTS
// -------------------------------------------------------------------------------------------
// The differences come in the order the Differences pane lists them (`ComparisonView::differences`: by aligned pair in the
// newer document's order, then top to bottom), and each row says what the pane's row says -- its kind (with its band), its
// pages and its words -- through `ComparisonReportWords`, which the window fills from the pane's own wording. A row's words
// stop after `maxWords` words with the count of the rest: a page-long replacement would otherwise be the summary.
//
// -------------------------------------------------------------------------------------------
// THE SUMMARY: counts, then a row per difference, each row a LINK
// -------------------------------------------------------------------------------------------
// Sheets of `paper`, portrait: a heading with both files' paths, the pane's counts by kind, then the rows, each led by a
// swatch of the colour its mark has in the report. A row is never split across sheets unless it is taller than a sheet.
// EACH ROW IS A LINK over its own lines: in the ANNOTATED report, to the sheet its mark is on, at the mark (`/XYZ`, a little
// above it); in a SUMMARY made on its own, which has no pages of its own to go to, to the page in the COMPARED FILE --
// the newer one's, or the older one's for a page deleted -- as a link to another document (`/GoToR`, the absolute path as
// the window opened it). Nothing is compared again: the plan is the window's result.
//
// -------------------------------------------------------------------------------------------
// THE ANNOTATED REPORT: the newer document's pages, each difference a real annotation
// -------------------------------------------------------------------------------------------
// After the summary, EVERY page of the newer document, one sheet each the size it is shown at (its crop box turned by its
// rotation), the page placed whole -- its content only: its own comments, links and fields are NOT carried, so the report's
// comment list is the comparison's. On it, one annotation per difference, authored `ComparisonReportWords::author`
// (*RawPage comparison*), its subject the kind, its text the row's -- in the sheet's points, each rectangle of the page
// mapped through `core::placedPageMatrix` as the page is drawn:
//   * inserted, replaced, moved and re-spaced words -- a HIGHLIGHT over the newer words' lines, one quadrilateral a line;
//   * deleted words -- a NOTE at the place they stood (`Difference::revisedPlace`), red;
//   * a layout or appearance change -- a SQUARE round its rectangles;
//   * a page inserted or replaced -- a SQUARE inside the page's edge; a page moved -- a NOTE at its top-left corner; a page
//     deleted -- a NOTE at the top-left corner of the newer page that follows where it was (the last page's top-right when
//     nothing follows).
// A text change with no rectangle (none is reported, but nothing forbids it) is a note at the page's top-left corner.
//
// Pure: QtCore and std. `pdf/ops/ReportBuilder` draws the plan and writes its annotations; it decides nothing.

#ifndef RAWPAGE_CORE_TEXT_COMPARISONREPORT_H
#define RAWPAGE_CORE_TEXT_COMPARISONREPORT_H

#include "core/Geometry.h"
#include "core/Result.h"
#include "core/doc/Report.h"
#include "core/doc/TypedText.h"
#include "core/text/DocumentComparer.h"

#include <QString>

#include <cstdint>
#include <functional>
#include <vector>

namespace rawpage::core::text {

// The words of a report, all from the catalog -- `core/` holds no English (convention 5).
struct ComparisonReportWords {
    QString title;           // every sheet's running head, both names already in it: "Comparison of a.pdf and b.pdf"
    QString older;           // "Older: %1" -- the path
    QString newer;           // "Newer: %1"
    QString row;             // a row's heading: "%1. %2 -- pages %3" -- number, kind, pages
    QString more;            // what ends a row cut short: "... (%1 more words)"
    QString undrawable;      // "%1 characters ... shown as their code points"
    QString author;          // every annotation's `/T`: "RawPage comparison"
    std::function<QString(const std::vector<Difference>&)> counts;   // the pane's summary: the total, then by kind
    std::function<QString(const Difference&)> kind;                  // the pane's change column
    std::function<QString(const Difference&)> pages;                 // the pane's pages column
    std::function<QString(const Difference&)> words;                 // the pane's text column, whole
};

// One page of a compared document as a reader is shown it.
struct ComparisonReportPage {
    PdfRect cropBox;
    int rotate = 0;          // 0, 90, 180, 270
};

enum class ComparisonReportKind { Summary, Annotated };

struct ComparisonReportOptions {
    ComparisonReportKind kind = ComparisonReportKind::Annotated;
    PdfSize paper{595.276, 841.89};      // the summary's sheets, portrait
    TypedFont han = TypedFont::Simplified;
    QString olderPath;                   // a summary on its own links into these
    QString newerPath;
    std::int64_t utcNow = 0;             // the annotations' dates, seconds
    int maxWords = 60;                   // a row's words, before the count of the rest
};

// The colour a kind of difference is marked in, in the report and on the summary's swatch.
ReportColour comparisonColour(DifferenceKind kind) noexcept;

struct ComparisonReportPlan {
    ReportSpec report;
    int summarySheets = 0;
    // PER DIFFERENCE, in the order given: the summary sheet its row is on and its row's box (the link's area) ...
    std::vector<int> rowSheet;
    std::vector<PdfRect> rowRect;
    // ... and, in the annotated report, the sheet its mark is on and the mark's index in that sheet's annotations (-1 in a
    // summary on its own).
    std::vector<int> markSheet;
    std::vector<int> markIndex;
    int undrawable = 0;                  // characters shown as code points
};

// The plan. `differences` in the pane's order; `older` and `newer` every page of each compared document. Refused by key:
// `error.report.badSpec` for a difference on a page the documents do not hold, or an annotated report of a newer document
// with no page.
Result<ComparisonReportPlan> planComparisonReport(const std::vector<Difference>& differences,
                                                  const std::vector<PageMatch>& alignment,
                                                  const std::vector<ComparisonReportPage>& older,
                                                  const std::vector<ComparisonReportPage>& newer,
                                                  const ComparisonReportOptions& options, const ComparisonReportWords& words);

} // namespace rawpage::core::text

#endif // RAWPAGE_CORE_TEXT_COMPARISONREPORT_H
