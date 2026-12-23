// core/text/ComparisonReport -- implementation. Stage 8 T18 (D8-30). The header says what is in the two documents and how
// each difference is marked.

#include "core/text/ComparisonReport.h"

#include "core/doc/Annotation.h"

#include <QStringList>

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>

namespace rawpage::core::text {

namespace {

constexpr double kMargin = 48.0;
constexpr double kTitleSize = 14.0;
constexpr double kHeadSize = 8.0;          // the running head of every sheet after the first
constexpr double kPathSize = 8.5;
constexpr double kCountsSize = 9.5;
constexpr double kRowSize = 10.0;
constexpr double kWordsSize = 9.0;
constexpr double kSwatch = 8.0;
constexpr double kIndent = 14.0;           // a row's text, right of its swatch
constexpr double kRowGap = 6.0;
constexpr double kNoteSize = 20.0;         // a note's icon, as the overlay places one (`AnnotationOverlay::kNoteSize`)
constexpr double kLinkAbove = 24.0;        // a link puts its target this far below the top of the window
constexpr ReportColour kGrey{0.35, 0.35, 0.35};

Error badSpec(const QString& what)
{
    return Error{ErrorCode::InvalidArgument, QLatin1String("error.report.badSpec"), what};
}

double lineHeight(double size)
{
    return size * kTypedLeading;
}

PdfSize shownSize(const ComparisonReportPage& page)
{
    const bool turned = page.rotate == 90 || page.rotate == 270;
    return turned ? PdfSize{page.cropBox.size.height, page.cropBox.size.width} : page.cropBox.size;
}

PdfRect unionOf(const std::vector<PdfRect>& rects)
{
    double left = 1e18, bottom = 1e18, right = -1e18, top = -1e18;
    for (const PdfRect& r : rects) {
        left = std::min(left, r.left());
        bottom = std::min(bottom, r.bottom());
        right = std::max(right, r.right());
        top = std::max(top, r.top());
    }
    return PdfRect{PdfPoint{left, bottom}, PdfSize{std::max(0.0, right - left), std::max(0.0, top - bottom)}};
}

PdfRect clampedInto(PdfRect r, const PdfSize& sheet)
{
    const double left = std::clamp(r.left(), 0.0, sheet.width);
    const double bottom = std::clamp(r.bottom(), 0.0, sheet.height);
    const double right = std::clamp(r.right(), 0.0, sheet.width);
    const double top = std::clamp(r.top(), 0.0, sheet.height);
    return PdfRect{PdfPoint{left, bottom}, PdfSize{std::max(0.0, right - left), std::max(0.0, top - bottom)}};
}

PdfRect grown(const PdfRect& r, double by)
{
    return PdfRect{PdfPoint{r.left() - by, r.bottom() - by}, PdfSize{r.size.width + 2.0 * by, r.size.height + 2.0 * by}};
}

std::vector<double> colourOf(const ReportColour& c)
{
    return {c[0], c[1], c[2]};
}

// `text`'s first `limit` words, and the count of the rest in `more`'s words.
QString capped(const QString& text, int limit, const QString& more)
{
    const QStringList all = text.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    if (limit <= 0 || all.size() <= limit) return text;
    return QStringList(all.mid(0, limit)).join(QLatin1Char(' ')) + QLatin1Char(' ') + QString(more).arg(all.size() - limit);
}

// THE MARK'S KIND (the header's list).
enum class MarkKind { Highlight, Note, Square };

MarkKind markOf(DifferenceKind kind) noexcept
{
    switch (kind) {
    case DifferenceKind::Insert:
    case DifferenceKind::Replace:
    case DifferenceKind::Move:
    case DifferenceKind::Whitespace: return MarkKind::Highlight;
    case DifferenceKind::Delete:
    case DifferenceKind::PageDeleted:
    case DifferenceKind::PageMoved: return MarkKind::Note;
    case DifferenceKind::Layout:
    case DifferenceKind::Appearance:
    case DifferenceKind::PageInserted:
    case DifferenceKind::PageReplaced: return MarkKind::Square;
    }
    return MarkKind::Note;
}

class Planner {
public:
    Planner(const std::vector<Difference>& differences, const std::vector<PageMatch>& alignment,
            const std::vector<ComparisonReportPage>& older, const std::vector<ComparisonReportPage>& newer,
            const ComparisonReportOptions& options, const ComparisonReportWords& words)
        : differences_(differences), alignment_(alignment), older_(older), newer_(newer), options_(options), words_(words)
    {
    }

    Result<ComparisonReportPlan> run()
    {
        const int olderCount = static_cast<int>(older_.size());
        const int newerCount = static_cast<int>(newer_.size());
        for (const Difference& d : differences_) {
            if (d.basePage >= olderCount || d.revisedPage >= newerCount || (d.basePage < 0 && d.revisedPage < 0))
                return badSpec(QStringLiteral("difference:%1:%2").arg(d.basePage + 1).arg(d.revisedPage + 1));
        }
        if (options_.kind == ComparisonReportKind::Annotated && newer_.empty()) return badSpec(QStringLiteral("newer"));
        if (!(options_.paper.width > 2.0 * kMargin + 72.0) || !(options_.paper.height > 2.0 * kMargin + 72.0))
            return badSpec(QStringLiteral("paper"));
        plan_.report.han = options_.han;
        summary();
        plan_.summarySheets = static_cast<int>(plan_.report.sheets.size());
        plan_.markSheet.assign(differences_.size(), -1);
        plan_.markIndex.assign(differences_.size(), -1);
        if (options_.kind == ComparisonReportKind::Annotated) {
            pages();
            for (std::size_t i = 0; i < differences_.size(); ++i) mark(i);
        }
        links();
        return std::move(plan_);
    }

private:
    QString drawable(const QString& text) { return drawableText(text, &plan_.undrawable); }

    int newSheet()
    {
        ReportSheet sheet;
        sheet.size = options_.paper;
        plan_.report.sheets.push_back(std::move(sheet));
        const int at = static_cast<int>(plan_.report.sheets.size()) - 1;
        y_ = options_.paper.height - kMargin;
        if (at > 0) {
            // THE RUNNING HEAD, under which the rows go on.
            for (const QString& line : reportLines(title_, kHeadSize, width(), options_.han)) text(at, line, kHeadSize, kGrey, 0.0);
            y_ -= 6.0;
        }
        return at;
    }

    double width() const { return options_.paper.width - 2.0 * kMargin; }

    // One line at the cursor, which moves down by its height.
    void text(int sheet, const QString& line, double size, const ReportColour& colour, double indent)
    {
        y_ -= size * kTypedAscent;
        plan_.report.sheets[static_cast<std::size_t>(sheet)].texts.push_back(ReportText{PdfPoint{kMargin + indent, y_}, size, line, colour});
        y_ -= lineHeight(size) - size * kTypedAscent;
    }

    void summary()
    {
        // EVERY STRING MADE DRAWABLE FIRST, so the count on the first sheet is the whole report's.
        title_ = drawable(words_.title);
        const QString older = drawable(QString(words_.older).arg(options_.olderPath));
        const QString newer = drawable(QString(words_.newer).arg(options_.newerPath));
        const QString counts = drawable(words_.counts ? words_.counts(differences_) : QString());
        std::vector<QString> headings, bodies;
        for (std::size_t i = 0; i < differences_.size(); ++i) {
            const Difference& d = differences_[i];
            headings.push_back(drawable(QString(words_.row).arg(QString::number(i + 1), words_.kind ? words_.kind(d) : QString(),
                                                                 words_.pages ? words_.pages(d) : QString())));
            bodies.push_back(drawable(capped(words_.words ? words_.words(d) : QString(), options_.maxWords, words_.more)));
        }

        int sheet = newSheet();
        for (const QString& line : reportLines(title_, kTitleSize, width(), options_.han)) text(sheet, line, kTitleSize, kReportBlack, 0.0);
        y_ -= 4.0;
        for (const QString& line : reportLines(older, kPathSize, width(), options_.han)) text(sheet, line, kPathSize, kGrey, 0.0);
        for (const QString& line : reportLines(newer, kPathSize, width(), options_.han)) text(sheet, line, kPathSize, kGrey, 0.0);
        y_ -= 6.0;
        for (const QString& line : reportLines(counts, kCountsSize, width(), options_.han)) text(sheet, line, kCountsSize, kReportBlack, 0.0);
        if (plan_.undrawable > 0) {
            // The count's own words are drawable: digits and the catalog's.
            const QString told = drawableText(QString(words_.undrawable).arg(plan_.undrawable));
            for (const QString& line : reportLines(told, kCountsSize, width(), options_.han)) text(sheet, line, kCountsSize, kGrey, 0.0);
        }
        y_ -= 4.0;
        plan_.report.sheets[static_cast<std::size_t>(sheet)].lines.push_back(
            ReportLine{PdfPoint{kMargin, y_}, PdfPoint{kMargin + width(), y_}, 0.5, kGrey});
        y_ -= 8.0;

        // THE ROWS, each kept on one sheet unless it is taller than a sheet.
        const double bottom = kMargin;
        bool rowsOnSheet = false;
        for (std::size_t i = 0; i < differences_.size(); ++i) {
            std::vector<std::pair<QString, double>> lines;
            for (const QString& line : reportLines(headings[i], kRowSize, width() - kIndent, options_.han)) lines.emplace_back(line, kRowSize);
            if (!bodies[i].isEmpty())
                for (const QString& line : reportLines(bodies[i], kWordsSize, width() - kIndent, options_.han)) lines.emplace_back(line, kWordsSize);
            double height = 0.0;
            for (const auto& line : lines) height += lineHeight(line.second);
            if (rowsOnSheet && y_ - height < bottom) {
                sheet = newSheet();
                rowsOnSheet = false;
            }
            const double top = y_;
            const int first = sheet;
            bool swatched = false;
            for (const auto& [line, size] : lines) {
                if (y_ - lineHeight(size) < bottom && rowsOnSheet) {
                    sheet = newSheet();
                }
                rowsOnSheet = true;
                text(sheet, line, size, size == kRowSize ? kReportBlack : kGrey, kIndent);
                if (!swatched) {
                    const double baseline = plan_.report.sheets[static_cast<std::size_t>(sheet)].texts.back().at.y;
                    plan_.report.sheets[static_cast<std::size_t>(sheet)].boxes.push_back(
                        ReportBox{PdfRect{PdfPoint{kMargin, baseline - 0.5}, PdfSize{kSwatch, kSwatch}},
                                  comparisonColour(differences_[i].kind), kReportBlack, 0.4});
                    swatched = true;
                }
            }
            // A row run onto a second sheet links from its first sheet's part.
            const double rowBottom = first == sheet ? y_ : bottom;
            plan_.rowSheet.push_back(first);
            plan_.rowRect.push_back(PdfRect{PdfPoint{kMargin, rowBottom}, PdfSize{width(), std::max(0.0, top - rowBottom)}});
            y_ -= kRowGap;
        }
    }

    // THE NEWER DOCUMENT'S PAGES, one sheet each, placed whole.
    void pages()
    {
        for (std::size_t p = 0; p < newer_.size(); ++p) {
            ReportSheet sheet;
            sheet.size = shownSize(newer_[p]);
            sheet.pages.push_back(ReportPlacedPage{static_cast<int>(p), PdfRect{PdfPoint{0.0, 0.0}, sheet.size}, {}});
            plan_.report.sheets.push_back(std::move(sheet));
        }
    }

    int sheetOf(int newerPage) const { return plan_.summarySheets + newerPage; }

    std::array<double, 6> matrixOf(int newerPage) const
    {
        const ComparisonReportPage& page = newer_[static_cast<std::size_t>(newerPage)];
        return placedPageMatrix(page.cropBox, page.rotate, PdfRect{PdfPoint{0.0, 0.0}, shownSize(page)});
    }

    // A note's icon with its top-left corner at `at`, kept on the sheet.
    static PdfRect noteAt(PdfPoint at, const PdfSize& sheet)
    {
        const double left = std::clamp(at.x - kNoteSize / 2.0, 0.0, std::max(0.0, sheet.width - kNoteSize));
        const double bottom = std::clamp(at.y, 0.0, std::max(0.0, sheet.height - kNoteSize));
        return PdfRect{PdfPoint{left, bottom}, PdfSize{kNoteSize, kNoteSize}};
    }

    void mark(std::size_t index)
    {
        const Difference& d = differences_[index];
        // WHICH NEWER PAGE carries it: its own, or -- for a page deleted -- the one that follows where it was.
        int page = d.revisedPage;
        bool atEnd = false;
        if (page < 0) {
            const auto here = std::find_if(alignment_.begin(), alignment_.end(),
                                           [&](const PageMatch& m) { return m.base == d.basePage && m.revised < 0; });
            const auto next = std::find_if(here == alignment_.end() ? alignment_.end() : here + 1, alignment_.end(),
                                           [](const PageMatch& m) { return m.revised >= 0; });
            if (next != alignment_.end()) {
                page = next->revised;
            } else {
                page = static_cast<int>(newer_.size()) - 1;
                atEnd = true;
            }
        }
        const int sheetIndex = sheetOf(page);
        ReportSheet& sheet = plan_.report.sheets[static_cast<std::size_t>(sheetIndex)];
        const std::array<double, 6> m = matrixOf(page);
        std::vector<PdfRect> rects;
        for (const PdfRect& r : d.revisedRects) rects.push_back(clampedInto(mapRect(m, r), sheet.size));
        const PdfSize size = sheet.size;
        const QString kind = words_.kind ? words_.kind(d) : QString();
        const QString pages = words_.pages ? words_.pages(d) : QString();
        const QString said = words_.words ? words_.words(d) : QString();

        MarkKind how = markOf(d.kind);
        if (how == MarkKind::Highlight && rects.empty()) how = MarkKind::Note;
        const bool wholePage = d.kind == DifferenceKind::PageInserted || d.kind == DifferenceKind::PageReplaced;
        if (how == MarkKind::Square && !wholePage && rects.empty()) how = MarkKind::Note;

        const AnnotationSubtype subtype = how == MarkKind::Highlight ? AnnotationSubtype::Highlight
                                        : how == MarkKind::Square    ? AnnotationSubtype::Square
                                                                     : AnnotationSubtype::Text;
        Annotation a = newAnnotation(subtype, sheetIndex, words_.author, options_.utcNow);
        a.subject = kind;
        a.contents = said.isEmpty() ? QStringLiteral("%1 (%2)").arg(kind, pages) : QStringLiteral("%1 (%2): %3").arg(kind, pages, said);
        a.color = colourOf(comparisonColour(d.kind));
        switch (how) {
        case MarkKind::Highlight: {
            for (const PdfRect& r : rects) {
                const std::vector<double> quad{r.left(), r.top(), r.right(), r.top(), r.left(), r.bottom(), r.right(), r.bottom()};
                a.quadPoints.insert(a.quadPoints.end(), quad.begin(), quad.end());
            }
            const std::optional<PdfRect> box = markupRect(a.quadPoints);
            a.rect = box ? *box : unionOf(rects);
            break;
        }
        case MarkKind::Square: {
            const PdfRect area = wholePage ? PdfRect{PdfPoint{6.0, 6.0}, PdfSize{size.width - 12.0, size.height - 12.0}}
                                           : clampedInto(grown(unionOf(rects), 2.0), size);
            a.rect = area;
            a.borderWidth = 1.5;
            break;
        }
        case MarkKind::Note: {
            PdfPoint at{kNoteSize / 2.0 + 4.0, size.height - kNoteSize - 4.0};      // the page's top-left corner
            if (atEnd) at = PdfPoint{size.width - kNoteSize / 2.0 - 4.0, size.height - kNoteSize - 4.0};
            if (d.kind == DifferenceKind::Delete && d.revisedPlace) {
                const PdfRect place = clampedInto(mapRect(m, *d.revisedPlace), size);
                at = PdfPoint{place.left(), place.top()};
            } else if (!rects.empty()) {
                const PdfRect box = unionOf(rects);
                at = PdfPoint{box.left(), box.top()};
            }
            a.rect = noteAt(at, size);
            a.icon = QStringLiteral("Comment");
            a.flags = AnnotationFlag::Print | AnnotationFlag::NoZoom | AnnotationFlag::NoRotate;
            break;
        }
        }
        plan_.markSheet[index] = sheetIndex;
        plan_.markIndex[index] = static_cast<int>(sheet.annotations.size());
        sheet.annotations.push_back(std::move(a));
    }

    // EACH ROW A LINK: to its mark in the report, or into the compared file.
    void links()
    {
        for (std::size_t i = 0; i < differences_.size(); ++i) {
            const Difference& d = differences_[i];
            ReportLink link;
            link.rect = plan_.rowRect[i];
            if (options_.kind == ComparisonReportKind::Annotated) {
                const int sheet = plan_.markSheet[i];
                const ReportSheet& target = plan_.report.sheets[static_cast<std::size_t>(sheet)];
                const Annotation& a = target.annotations[static_cast<std::size_t>(plan_.markIndex[i])];
                link.sheet = sheet;
                link.top = std::min(target.size.height, a.rect.top() + kLinkAbove);
            } else {
                const bool newer = d.revisedPage >= 0;
                link.file = newer ? options_.newerPath : options_.olderPath;
                link.filePage = newer ? d.revisedPage : d.basePage;
                if (link.file.isEmpty()) continue;
                const ComparisonReportPage& page = (newer ? newer_ : older_)[static_cast<std::size_t>(link.filePage)];
                const std::vector<PdfRect>& rects = newer ? d.revisedRects : d.baseRects;
                link.top = rects.empty() ? page.cropBox.top() : std::min(page.cropBox.top(), unionOf(rects).top() + kLinkAbove);
            }
            plan_.report.sheets[static_cast<std::size_t>(plan_.rowSheet[i])].links.push_back(std::move(link));
        }
    }

    const std::vector<Difference>& differences_;
    const std::vector<PageMatch>& alignment_;
    const std::vector<ComparisonReportPage>& older_;
    const std::vector<ComparisonReportPage>& newer_;
    const ComparisonReportOptions& options_;
    const ComparisonReportWords& words_;
    ComparisonReportPlan plan_;
    QString title_;
    double y_ = 0.0;
};

} // namespace

ReportColour comparisonColour(DifferenceKind kind) noexcept
{
    switch (kind) {
    case DifferenceKind::Insert: return {0.55, 0.78, 1.0};         // the overlay's newer ink is blue
    case DifferenceKind::Replace: return {1.0, 0.78, 0.35};
    case DifferenceKind::Move: return {0.6, 0.9, 0.55};
    case DifferenceKind::Whitespace: return {1.0, 0.95, 0.4};
    case DifferenceKind::Delete: return {0.9, 0.2, 0.2};          // ... and its older ink red
    case DifferenceKind::Layout:
    case DifferenceKind::Appearance: return {0.75, 0.15, 0.75};
    case DifferenceKind::PageInserted:
    case DifferenceKind::PageReplaced: return {0.15, 0.45, 0.95};
    case DifferenceKind::PageDeleted: return {0.9, 0.2, 0.2};
    case DifferenceKind::PageMoved: return {0.95, 0.55, 0.1};
    }
    return kReportBlack;
}

Result<ComparisonReportPlan> planComparisonReport(const std::vector<Difference>& differences, const std::vector<PageMatch>& alignment,
                                                  const std::vector<ComparisonReportPage>& older,
                                                  const std::vector<ComparisonReportPage>& newer,
                                                  const ComparisonReportOptions& options, const ComparisonReportWords& words)
{
    return Planner(differences, alignment, older, newer, options, words).run();
}

} // namespace rawpage::core::text
