// core/doc/CommentSummary -- the comments of a document as a person hands them to somebody else: a NEW document in one of
// four layouts, or a CSV file. Stage 8 T17, decision D8-29 (`Stage8-SaveExport-Plan.md` §3.8); guide cases A-94 ... A-98.
//
// -------------------------------------------------------------------------------------------
// WHAT IS IN IT IS THE COMMENTS PANE'S QUERY (D8-29, D6-12)
// -------------------------------------------------------------------------------------------
// `summaryContent` asks `AnnotationStore::query` with the pane's own filter and sort -- so a summary holds exactly the
// top-level comments the pane lists, in its order, and nothing it hides -- and gives each its WHOLE THREAD: the comment,
// then every reply under it at any depth, depth first and oldest first as the pane shows them, then its review statuses
// oldest first (`reviewHistory`), each a line naming who set what and when. A group member (`/RT /Group`) is the pane's
// one item with its parent and is not listed again. Each comment carries its SEQUENCE NUMBER -- the pane's (`Features.md`
// §4.2: by page, then top to bottom and left to right as the page is shown) -- so "comment 12" means one thing in the
// pane, on the summary and in the CSV.
//
// -------------------------------------------------------------------------------------------
// THE FOUR LAYOUTS (`commenting/summaryLayout`), as `planSummary` lays them out
// -------------------------------------------------------------------------------------------
//   * CONNECTORS -- a LANDSCAPE sheet per page that has a listed comment: the page on the left, fitted and centred; its
//     comments in a column on the right; a line from each comment's box to its annotation's rectangle on the page, ending
//     ON that rectangle (the point of it nearest the line's start), which is outlined. A page whose comments outrun the
//     column continues on a sheet of its own, the page placed again, so every line stays on one sheet. The lines start at
//     the column's left edge and run left, so none crosses another comment's text.
//   * SEPARATE -- a portrait sheet per page that has a listed comment, each comment outlined on it and tagged with its
//     number; then that page's comments listed, numbered, on the sheets after it.
//   * COMMENTS ONLY -- the comments listed, in the pane's order, a heading each time the page changes.
//   * PAGES NUMBERED -- each page that has a listed comment, its comments outlined and tagged with their numbers. NO
//     comment's text is drawn: a reader finds each comment by its number, which is the one text this layout carries.
// THE PAGES WITH NO COMMENT (`SummaryOptions::allPages`, `commenting/summaryAllPages`; Stage 8 guide I-66, `Deferred-Work.md`
// DW-7): off -- D8-29 as T17 built it, and `SummaryOptions`' own default, what a case gets without asking -- the three
// layouts that place pages place only a page with a listed comment. On -- THE PRODUCT'S DEFAULT since 2026-12-27, the
// setting's, by the user's decision -- they place EVERY page, in page order, each in the place it has in the layout: CONNECTORS its landscape sheet with an empty
// column; SEPARATE its sheet and no list after it; PAGES NUMBERED its sheet with no tag. "No comment" is the pane's word: a
// page whose comments its filter hides is one. COMMENTS ONLY places no page and is the same either way, as the CSV is.
// A placed page shows the page's content AND THE APPEARANCES OF THE COMMENTS LISTED on it (`ReportPlacedPage`), so a
// highlight is seen where it is; the page's other annotations -- links, fields, comments the filter hides -- are not drawn.
// Every sheet carries a running head (the title); the FIRST also carries how many comments on how many pages, and -- when
// any -- how many characters are shown as code points.
//
// -------------------------------------------------------------------------------------------
// A CHARACTER NO FACE CAN DRAW IS SHOWN AS WHAT IT IS (D8-29, guide A-96)
// -------------------------------------------------------------------------------------------
// Since Stage 8c T8 text is drawn in any face this machine lends, embedded (D8c-8): Cyrillic, Greek, Hebrew and the rest
// as written. A character NO face covers -- and with no faces lent, any D6-7's faces cannot show -- is drawn as its code
// point, `‹U+1F970›` (`drawableText`), never dropped and never a reason to refuse the summary -- refusing a whole summary
// because one reviewer wrote a Cyrillic name would make it useless exactly where several people reviewed. The count is on
// the first sheet. The CSV carries every character as written: it needs no face.
//
// -------------------------------------------------------------------------------------------
// THE CSV (D8-29)
// -------------------------------------------------------------------------------------------
// The search export's shape (`core/Csv`: UTF-8 with a byte-order mark, RFC 4180, CRLF) -- one row per line of every
// thread, in the summary's order: the comment's number, its page, what the row is (a comment, a reply or a status), the
// kind of annotation, who, when, the status, and the text. A cell a spreadsheet would run is written so it shows it.
//
// WORDS ARE THE HOST'S: `core/` holds no user-facing English (convention 5). `SummaryWords` carries the catalog's
// sentences and the three functions that word a kind, a status and a date; a case may leave the functions unset, when the
// PDF name, the state and the UTC instant are used.
//
// Pure: QtCore and std only -- `tst_commentsummary` in `rawpage_tests`; on the engine, `tst_summaryreport`.

#ifndef RAWPAGE_CORE_DOC_COMMENTSUMMARY_H
#define RAWPAGE_CORE_DOC_COMMENTSUMMARY_H

#include "core/Geometry.h"
#include "core/Result.h"
#include "core/doc/Annotation.h"
#include "core/doc/AnnotationStore.h"
#include "core/doc/Report.h"
#include "core/doc/TypedText.h"
#include "core/settings/CommentingTypes.h"

#include <QByteArray>
#include <QString>
#include <QStringList>

#include <cstddef>
#include <functional>
#include <vector>

namespace rawpage::core {

struct SummaryWords {
    QString title;            // every sheet's running head -- the document's name already in it
    QString page;             // "Page %1"
    QString pageContinued;    // "Page %1 (continued)"
    QString counts;           // "%1 comments on %2 pages"
    QString undrawable;       // "%1 characters ... shown as their code points"
    QString item;             // a comment's heading: "%1. %2 -- %3, %4" -- number, kind, author, date
    QString reply;            // "Reply -- %1, %2" -- author, date
    QString status;           // "Status: %1"
    QString statusChange;     // "%1 set %2, %3" -- author, state, date
    QString noAuthor;         // what an author is written as when there is none
    QString noDate;           // what a date is written as when there is none
    QString rowComment;       // the CSV's word for each kind of row
    QString rowReply;
    QString rowStatus;
    std::function<QString(const Annotation&)> kind;       // the kind of annotation, in words
    std::function<QString(const QString&)> state;         // a review state, in words
    std::function<QString(const PdfDate&)> date;          // a date, in the host's zone and form; empty: none
};

// One line of a thread: the comment itself, a reply, or a status set on it.
struct SummaryEntry {
    enum class Kind { Comment, Reply, State };
    Kind kind = Kind::Comment;
    int depth = 0;                 // 0 the comment, 1 a reply to it, 2 a reply to that ...
    std::size_t index = 0;         // the annotation in `AnnotationStore::all()` -- for a status, the state reply
    QString heading;               // worded
    QString text;                  // as written: `/Contents` (a status: empty)
    // What the CSV's cells say.
    QString row;                   // `rowComment`, `rowReply` or `rowStatus`
    QString kindWord;
    QString author;
    QString date;
    QString state;
};

struct SummaryItem {
    std::size_t index = 0;
    AnnotationId id;
    int page = -1;
    int number = 0;                // the sequence number; 0 when the pane does not number it
    int listing = -1;              // its position in its page's `/Annots` now; -1 when it is not listed there
    PdfRect rect;                  // in page space
    bool rectFinite = true;
    std::vector<SummaryEntry> entries;   // the comment first, then its thread
};

struct SummaryContent {
    std::vector<SummaryItem> items;      // the pane's order
    int pages = 0;                       // distinct pages they are on
};

// The pane's query and every thread under it. `rotations` (0, 90, 180, 270 per page; missing is 0) turn the reading
// order the sequence numbers follow, as the pane's do.
SummaryContent summaryContent(const AnnotationStore& store, const AnnotationStore::Filter& filter, AnnotationStore::SortKey sort,
                              const std::vector<int>& rotations, const SummaryWords& words);

// ---- The layout ------------------------------------------------------------------------------------------------------

// What a page of the source is, as the model shows it.
struct SummaryPage {
    PdfRect cropBox;
    int rotate = 0;                // 0, 90, 180, 270 -- every turn, saved or not
};

struct SummaryOptions {
    SummaryLayout layout = SummaryLayout::Connectors;
    PdfSize paper{595.276, 841.89};      // portrait; CONNECTORS turns it landscape
    TypedFont han = TypedFont::Simplified;
    bool allPages = false;               // the pages with no listed comment placed too (the header says where)
};

// Sizes, in points.
inline constexpr double kSummaryMargin = 36.0;
inline constexpr double kSummaryHeadSize = 8.0;          // the running head
inline constexpr double kSummaryTitleSize = 13.0;
inline constexpr double kSummaryHeadingSize = 8.0;       // a thread line's heading
inline constexpr double kSummaryBodySize = 9.5;          // what was written
inline constexpr double kSummaryPageHeadingSize = 11.0;
inline constexpr double kSummaryPad = 4.0;               // inside a comment's box
inline constexpr double kSummaryIndent = 12.0;           // a reply's, per depth
inline constexpr double kSummaryGap = 6.0;               // between two comments
inline constexpr double kSummaryColumnShare = 0.36;      // CONNECTORS: the column's share of the width inside the margins
inline constexpr double kSummaryGutter = 24.0;           // CONNECTORS: between the page and the column
inline constexpr double kSummaryTagSize = 7.0;           // a number on a page
inline constexpr int kMaxSummaryComments = 50000;

inline constexpr ReportColour kSummaryInk{0.12, 0.38, 0.78};     // connectors, outlines, tags
inline constexpr ReportColour kSummaryGrey{0.38, 0.38, 0.38};    // headings, the running head
inline constexpr ReportColour kSummaryRule{0.72, 0.72, 0.72};    // a comment's box
inline constexpr ReportColour kSummaryFill{0.965, 0.965, 0.965};

struct SummaryPlan {
    ReportSpec report;
    int undrawable = 0;                  // characters shown as code points
    int pagesPlaced = 0;                 // placements, continuation sheets counted
    // What a case grades -- where the plan put each comment, its line and its tag.
    struct Row {
        std::size_t item = 0;            // into `SummaryContent::items`
        int sheet = 0;
        PdfRect box;                     // its first part's box
    };
    struct Connector {
        std::size_t item = 0;
        int sheet = 0;
        PdfPoint from;                   // on the column's left edge
        PdfPoint to;                     // on `target`
        PdfRect target;                  // the annotation's rectangle as placed
    };
    struct Tag {
        std::size_t item = 0;
        int sheet = 0;
        PdfRect box;                     // the number's box
        PdfRect target;
    };
    std::vector<Row> rows;
    std::vector<Connector> connectors;
    std::vector<Tag> tags;
};

// The content laid out in `options.layout` over `pages` (every page of the source, indexed as the items name them).
// Refused by key: `error.summary.noComments` (nothing listed), `error.summary.tooMany` (past `kMaxSummaryComments`, or past
// `kMaxReportSheets` sheets), `error.summary.badPaper` (a paper the margins leave nothing of), `error.summary.badPage` (an
// item naming a page `pages` does not hold).
Result<SummaryPlan> planSummary(const SummaryContent& content, const std::vector<SummaryPage>& pages, const SummaryOptions& options,
                                const SummaryWords& words);

// The CSV: `headings` (eight, the caller's language) and a row for every entry of every item.
QByteArray summaryCsv(const SummaryContent& content, const QStringList& headings);

} // namespace rawpage::core

#endif // RAWPAGE_CORE_DOC_COMMENTSUMMARY_H
