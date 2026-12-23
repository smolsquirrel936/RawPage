// tst_comparisonreport -- Stage 8 T18, decision D8-30 (`Stage8-SaveExport-Plan.md` §3.8): the comparison's two documents as
// PLANNED, headless -- guide case A-99's plan half (`Stage8-SaveExport-Testing-Guide.md` §5.20).
//
// THE ORACLE IS WORKED OUT HERE: each difference is made by hand, its mark's rectangle mapped by hand from the page's box and
// turn, its row's words written out -- never read back from the plan's own arithmetic. What the documents ARE, drawn and read
// by PDFium over `corpus/compare/`, is `tests/render/tst_comparisonreport.cpp`'s.
//
// WHAT IT DOES NOT COVER (convention 19): whether a difference is RIGHT (`tst_comparecorpus`), the drawing and the written
// annotations (the render case), and the window (`tst_comparisonreportproduct`).

#include <catch2/catch_test_macros.hpp>

#include "core/doc/Annotation.h"
#include "core/text/ComparisonReport.h"

#include <QRegularExpression>
#include <QStringList>

#include <cmath>
#include <set>

using namespace rawpage;
using core::AnnotationSubtype;
using core::PdfPoint;
using core::PdfRect;
using core::PdfSize;
using core::text::ComparisonReportKind;
using core::text::ComparisonReportOptions;
using core::text::ComparisonReportPage;
using core::text::ComparisonReportPlan;
using core::text::Difference;
using core::text::DifferenceKind;
using core::text::PageMatch;

namespace {

const char* nameOf(DifferenceKind kind)
{
    switch (kind) {
    case DifferenceKind::Insert: return "Inserted";
    case DifferenceKind::Delete: return "Deleted";
    case DifferenceKind::Replace: return "Replaced";
    case DifferenceKind::Move: return "Moved";
    case DifferenceKind::Whitespace: return "Whitespace";
    case DifferenceKind::Layout: return "Layout";
    case DifferenceKind::Appearance: return "Appearance";
    case DifferenceKind::PageInserted: return "PageInserted";
    case DifferenceKind::PageDeleted: return "PageDeleted";
    case DifferenceKind::PageMoved: return "PageMoved";
    case DifferenceKind::PageReplaced: return "PageReplaced";
    }
    return "?";
}

QString page(int p)
{
    return p >= 0 ? QString::number(p + 1) : QStringLiteral("-");
}

core::text::ComparisonReportWords words()
{
    core::text::ComparisonReportWords w;
    w.title = QStringLiteral("Comparison of a.pdf and b.pdf");
    w.older = QStringLiteral("Older: %1");
    w.newer = QStringLiteral("Newer: %1");
    w.row = QStringLiteral("%1. %2 pages %3");
    w.more = QStringLiteral("(%1 more words)");
    w.undrawable = QStringLiteral("%1 characters shown as code points");
    w.author = QStringLiteral("RawPage comparison");
    w.counts = [](const std::vector<Difference>& all) { return QStringLiteral("%1 differences").arg(all.size()); };
    w.kind = [](const Difference& d) { return QString::fromLatin1(nameOf(d.kind)); };
    w.pages = [](const Difference& d) { return page(d.basePage) + QStringLiteral(" to ") + page(d.revisedPage); };
    w.words = [](const Difference& d) {
        if (!d.before.isEmpty() && !d.after.isEmpty()) return d.before + QStringLiteral(" becomes ") + d.after;
        return d.after.isEmpty() ? d.before : d.after;
    };
    return w;
}

Difference make(DifferenceKind kind, int base, int revised, QString before = {}, QString after = {}, std::vector<PdfRect> rects = {})
{
    Difference d;
    d.kind = kind;
    d.basePage = base;
    d.revisedPage = revised;
    d.before = std::move(before);
    d.after = std::move(after);
    d.revisedRects = std::move(rects);
    return d;
}

QString bare(const QString& text)
{
    static const QRegularExpression space(QStringLiteral("\\s+"));
    return QString(text).remove(space);
}

// Everything the summary's sheets say, whitespace aside.
QString summaryText(const ComparisonReportPlan& plan)
{
    QString out;
    for (int s = 0; s < plan.summarySheets; ++s)
        for (const core::ReportText& t : plan.report.sheets[static_cast<std::size_t>(s)].texts) out += t.text;
    return bare(out);
}

// Every kind of mark, on letter pages, unturned, with the alignment that holds them: older pages 0, 1, 2, 3 and newer pages
// 0, 1, 2, 3 -- older 2 deleted, newer 2 inserted after it, older 3 moved to newer 3.
struct Fixture {
    std::vector<ComparisonReportPage> older{{PdfRect{{0, 0}, {612, 792}}, 0}, {PdfRect{{0, 0}, {612, 792}}, 0},
                                            {PdfRect{{0, 0}, {612, 792}}, 0}, {PdfRect{{0, 0}, {612, 792}}, 0}};
    std::vector<ComparisonReportPage> newer{{PdfRect{{0, 0}, {612, 792}}, 0}, {PdfRect{{0, 0}, {612, 792}}, 0},
                                            {PdfRect{{0, 0}, {612, 792}}, 0}, {PdfRect{{0, 0}, {612, 792}}, 0}};
    std::vector<PageMatch> alignment{{PageMatch::Kind::Modified, 0, 0, 1.0}, {PageMatch::Kind::Modified, 1, 1, 1.0},
                                     {PageMatch::Kind::Deleted, 2, -1, 0.0}, {PageMatch::Kind::Inserted, -1, 2, 0.0},
                                     {PageMatch::Kind::Moved, 3, 3, 1.0}};
    std::vector<Difference> differences;

    Fixture()
    {
        differences.push_back(make(DifferenceKind::Insert, 0, 0, {}, QStringLiteral("brand new words"), {PdfRect{{100, 700}, {80, 12}}}));
        Difference deleted = make(DifferenceKind::Delete, 0, 0, QStringLiteral("gone words"));
        deleted.revisedPlace = PdfRect{{250, 650}, {0, 12}};
        differences.push_back(deleted);
        differences.push_back(make(DifferenceKind::Replace, 1, 1, QStringLiteral("table"), QStringLiteral("throughput"),
                                   {PdfRect{{72, 500}, {60, 12}}, {PdfRect{{72, 486}, {30, 12}}}}));
        differences.push_back(make(DifferenceKind::Move, 1, 1, QStringLiteral("moved run"), QStringLiteral("moved run"), {PdfRect{{72, 300}, {200, 12}}}));
        differences.push_back(make(DifferenceKind::Appearance, 1, 1, {}, {}, {PdfRect{{300, 100}, {160, 90}}}));
        differences.push_back(make(DifferenceKind::PageDeleted, 2, -1));
        differences.push_back(make(DifferenceKind::PageInserted, -1, 2));
        differences.push_back(make(DifferenceKind::PageMoved, 3, 3));
    }
};

ComparisonReportOptions options(ComparisonReportKind kind)
{
    ComparisonReportOptions o;
    o.kind = kind;
    o.olderPath = QStringLiteral("C:/x/a.pdf");
    o.newerPath = QStringLiteral("C:/x/b.pdf");
    o.utcNow = 1'800'000'000;
    return o;
}

bool near(double a, double b, double by = 0.01)
{
    return std::fabs(a - b) <= by;
}

} // namespace

TEST_CASE("comparison report every difference is a row in order with its words", "[comparisonreport][A-99]")
{
    const Fixture f;
    for (const ComparisonReportKind kind : {ComparisonReportKind::Summary, ComparisonReportKind::Annotated}) {
        auto plan = core::text::planComparisonReport(f.differences, f.alignment, f.older, f.newer, options(kind), words());
        REQUIRE(plan);
        const ComparisonReportPlan& p = plan.value();
        REQUIRE(p.summarySheets >= 1);
        const QString said = summaryText(p);
        CHECK(said.contains(bare(QStringLiteral("8 differences"))));
        CHECK(said.contains(bare(QStringLiteral("Older: C:/x/a.pdf"))));
        CHECK(said.contains(bare(QStringLiteral("Newer: C:/x/b.pdf"))));
        // EACH ROW, written out here, in the order given.
        const QStringList rows{
            QStringLiteral("1. Inserted pages 1 to 1 brand new words"),  QStringLiteral("2. Deleted pages 1 to 1 gone words"),
            QStringLiteral("3. Replaced pages 2 to 2 table becomes throughput"), QStringLiteral("4. Moved pages 2 to 2 moved run becomes moved run"),
            QStringLiteral("5. Appearance pages 2 to 2"),                 QStringLiteral("6. PageDeleted pages 3 to -"),
            QStringLiteral("7. PageInserted pages - to 3"),               QStringLiteral("8. PageMoved pages 4 to 4")};
        qsizetype from = 0;
        for (const QString& row : rows) {
            INFO(row.toStdString());
            const qsizetype at = said.indexOf(bare(row), from);
            CHECK(at >= 0);
            if (at >= 0) from = at;
        }
        REQUIRE(p.rowSheet.size() == f.differences.size());
        REQUIRE(p.rowRect.size() == f.differences.size());
        // Each row's box holds its heading's baseline, and the boxes run down the sheet in order.
        for (std::size_t i = 0; i < f.differences.size(); ++i) {
            CHECK(p.rowSheet[i] < p.summarySheets);
            CHECK(p.rowRect[i].size.height > 10.0);
            if (i > 0 && p.rowSheet[i] == p.rowSheet[i - 1]) CHECK(p.rowRect[i].top() <= p.rowRect[i - 1].bottom() + 0.01);
        }
        CHECK(p.undrawable == 0);
        if (kind == ComparisonReportKind::Summary) CHECK(p.report.sheets.size() == static_cast<std::size_t>(p.summarySheets));
        else CHECK(p.report.sheets.size() == static_cast<std::size_t>(p.summarySheets) + f.newer.size());
    }
}

TEST_CASE("comparison report marks each kind of difference as D8-30 says", "[comparisonreport][A-99]")
{
    const Fixture f;
    auto plan = core::text::planComparisonReport(f.differences, f.alignment, f.older, f.newer, options(ComparisonReportKind::Annotated), words());
    REQUIRE(plan);
    const ComparisonReportPlan& p = plan.value();
    const int s0 = p.summarySheets;
    // EVERY NEWER PAGE a sheet of its own size, placed whole, carrying none of its own annotations.
    for (std::size_t n = 0; n < f.newer.size(); ++n) {
        const core::ReportSheet& sheet = p.report.sheets[static_cast<std::size_t>(s0) + n];
        CHECK(near(sheet.size.width, 612.0));
        CHECK(near(sheet.size.height, 792.0));
        REQUIRE(sheet.pages.size() == 1);
        CHECK(sheet.pages[0].page == static_cast<int>(n));
        CHECK(sheet.pages[0].appearances.empty());
        CHECK(sheet.pages[0].placed == PdfRect{{0, 0}, {612, 792}});
    }
    const auto mark = [&](std::size_t i) -> const core::Annotation& {
        REQUIRE(p.markSheet[i] >= s0);
        REQUIRE(p.markIndex[i] >= 0);
        REQUIRE(static_cast<std::size_t>(p.markIndex[i]) < p.report.sheets[static_cast<std::size_t>(p.markSheet[i])].annotations.size());
        return p.report.sheets[static_cast<std::size_t>(p.markSheet[i])].annotations[static_cast<std::size_t>(p.markIndex[i])];
    };
    std::set<QString> names;
    for (std::size_t i = 0; i < f.differences.size(); ++i) {
        const core::Annotation& a = mark(i);
        INFO("difference " << i);
        CHECK(a.author == QStringLiteral("RawPage comparison"));
        CHECK(a.subject == QString::fromLatin1(nameOf(f.differences[i].kind)));
        CHECK(a.contents.startsWith(QString::fromLatin1(nameOf(f.differences[i].kind))));
        CHECK(a.hasFlag(core::AnnotationFlag::Print));
        CHECK(a.created.utcSeconds == std::optional<std::int64_t>(1'800'000'000));
        CHECK(names.insert(a.nm).second);   // each its own identity
        const core::ReportColour want = core::text::comparisonColour(f.differences[i].kind);
        CHECK(a.color == std::vector<double>{want[0], want[1], want[2]});   // its kind's colour
    }
    // An insertion: a highlight over its line, one quadrilateral, on its page.
    {
        const core::Annotation& a = mark(0);
        CHECK(p.markSheet[0] == s0 + 0);
        CHECK(a.subtype == AnnotationSubtype::Highlight);
        CHECK(a.quadPoints == std::vector<double>{100, 712, 180, 712, 100, 700, 180, 700});
        CHECK(a.contents.contains(QStringLiteral("brand new words")));
    }
    // A deletion: a note whose top-left sits at the place the words stood.
    {
        const core::Annotation& a = mark(1);
        CHECK(a.subtype == AnnotationSubtype::Text);
        CHECK(a.icon == QStringLiteral("Comment"));
        CHECK(near(a.rect.left(), 250.0 - 10.0));
        CHECK(near(a.rect.bottom(), 662.0));
        CHECK(a.contents.contains(QStringLiteral("gone words")));
    }
    // A replacement: two lines, two quadrilaterals.
    CHECK(mark(2).subtype == AnnotationSubtype::Highlight);
    CHECK(mark(2).quadPoints.size() == 16);
    CHECK(p.markSheet[2] == s0 + 1);
    // An appearance change: a box round it, grown 2 pt.
    {
        const core::Annotation& a = mark(4);
        CHECK(a.subtype == AnnotationSubtype::Square);
        CHECK(a.rect == PdfRect{{298, 98}, {164, 94}});
        CHECK(a.borderWidth == std::optional<double>(1.5));
    }
    // A page deleted: a note at the top-left of the newer page that FOLLOWS where it was -- newer page 2.
    CHECK(mark(5).subtype == AnnotationSubtype::Text);
    CHECK(p.markSheet[5] == s0 + 2);
    CHECK(mark(5).rect.top() > 760.0);
    CHECK(mark(5).rect.left() < 20.0);
    // A page inserted: a box inside its edge.
    CHECK(mark(6).subtype == AnnotationSubtype::Square);
    CHECK(p.markSheet[6] == s0 + 2);
    CHECK(mark(6).rect == PdfRect{{6, 6}, {600, 780}});
    // A page moved: a note at its top-left.
    CHECK(mark(7).subtype == AnnotationSubtype::Text);
    CHECK(p.markSheet[7] == s0 + 3);

    // EACH ROW LINKS TO ITS MARK, a little above it.
    std::size_t links = 0;
    for (int s = 0; s < s0; ++s) links += p.report.sheets[static_cast<std::size_t>(s)].links.size();
    CHECK(links == f.differences.size());
    for (std::size_t i = 0; i < f.differences.size(); ++i) {
        const core::ReportSheet& sheet = p.report.sheets[static_cast<std::size_t>(p.rowSheet[i])];
        const auto found = std::find_if(sheet.links.begin(), sheet.links.end(), [&](const core::ReportLink& l) { return l.rect == p.rowRect[i]; });
        REQUIRE(found != sheet.links.end());
        CHECK(found->file.isEmpty());
        CHECK(found->sheet == p.markSheet[i]);
        CHECK(found->top >= mark(i).rect.top());
        CHECK(found->top <= mark(i).rect.top() + 30.0);
    }
}

TEST_CASE("comparison report a page deleted at the end is noted on the last page's top-right", "[comparisonreport][A-99]")
{
    Fixture f;
    f.alignment = {{PageMatch::Kind::Identical, 0, 0, 1.0}, {PageMatch::Kind::Identical, 1, 1, 1.0}, {PageMatch::Kind::Identical, 2, 2, 1.0},
                   {PageMatch::Kind::Identical, 3, 3, 1.0}, {PageMatch::Kind::Deleted, 4, -1, 0.0}};
    f.older.push_back(f.older.back());
    f.differences = {make(DifferenceKind::PageDeleted, 4, -1)};
    auto plan = core::text::planComparisonReport(f.differences, f.alignment, f.older, f.newer, options(ComparisonReportKind::Annotated), words());
    REQUIRE(plan);
    CHECK(plan.value().markSheet[0] == plan.value().summarySheets + 3);
    REQUIRE(plan.value().report.sheets.back().annotations.size() == 1);   // REQUIRE: an index past an empty list is no failure, it is a crash
    const core::Annotation& a = plan.value().report.sheets.back().annotations.front();
    CHECK(a.rect.right() > 590.0);
    CHECK(a.rect.top() > 760.0);
}

TEST_CASE("comparison report a summary on its own links each row into the compared file", "[comparisonreport][A-99]")
{
    const Fixture f;
    auto plan = core::text::planComparisonReport(f.differences, f.alignment, f.older, f.newer, options(ComparisonReportKind::Summary), words());
    REQUIRE(plan);
    const ComparisonReportPlan& p = plan.value();
    for (const core::ReportSheet& sheet : p.report.sheets) CHECK(sheet.annotations.empty());
    for (std::size_t i = 0; i < f.differences.size(); ++i) {
        const core::ReportSheet& sheet = p.report.sheets[static_cast<std::size_t>(p.rowSheet[i])];
        const auto found = std::find_if(sheet.links.begin(), sheet.links.end(), [&](const core::ReportLink& l) { return l.rect == p.rowRect[i]; });
        REQUIRE(found != sheet.links.end());
        CHECK(found->sheet == -1);
        // THE NEWER FILE's page, or the older one's for a page deleted.
        const bool deleted = f.differences[i].revisedPage < 0;
        CHECK(found->file == (deleted ? QStringLiteral("C:/x/a.pdf") : QStringLiteral("C:/x/b.pdf")));
        CHECK(found->filePage == (deleted ? f.differences[i].basePage : f.differences[i].revisedPage));
    }
}

TEST_CASE("comparison report maps a mark on a turned page as the page is shown", "[comparisonreport][A-99]")
{
    // A page 600 x 400 in a crop box from (10, 20), turned 90 clockwise: SHOWN 400 x 600. By hand: a point (x, y) of the page
    // shows at (y - 20, 610 - x) -- the crop box's left edge at the top, its bottom edge at the left.
    Fixture f;
    f.newer = {{PdfRect{{10, 20}, {600, 400}}, 90}};
    f.older = f.newer;
    f.alignment = {{PageMatch::Kind::Modified, 0, 0, 1.0}};
    f.differences = {make(DifferenceKind::Insert, 0, 0, {}, QStringLiteral("x"), {PdfRect{{110, 120}, {50, 10}}})};
    auto plan = core::text::planComparisonReport(f.differences, f.alignment, f.older, f.newer, options(ComparisonReportKind::Annotated), words());
    REQUIRE(plan);
    const core::ReportSheet& sheet = plan.value().report.sheets.back();
    CHECK(near(sheet.size.width, 400.0));
    CHECK(near(sheet.size.height, 600.0));
    REQUIRE(sheet.annotations.size() == 1);
    const core::Annotation& a = sheet.annotations.front();
    // The rectangle's corners (110, 120) and (160, 130) show at (100, 500) and (110, 450): one quadrilateral, that box.
    REQUIRE(a.quadPoints.size() == 8);
    const std::vector<double> expected{100, 500, 110, 500, 100, 450, 110, 450};
    for (std::size_t k = 0; k < 8; ++k) CHECK(near(a.quadPoints[k], expected[k]));
    CHECK(a.rect.left() <= 100.0);
    CHECK(a.rect.top() >= 500.0);
}

TEST_CASE("comparison report cuts a long row with the count of the rest and shows what cannot be drawn", "[comparisonreport][A-99]")
{
    Fixture f;
    QStringList many;
    for (int i = 0; i < 75; ++i) many << QStringLiteral("w%1").arg(i);
    f.differences = {make(DifferenceKind::Insert, 0, 0, {}, many.join(QLatin1Char(' ')), {PdfRect{{100, 700}, {80, 12}}}),
                     make(DifferenceKind::Insert, 0, 0, {}, QStringLiteral("Привет"), {PdfRect{{100, 600}, {80, 12}}})};
    auto plan = core::text::planComparisonReport(f.differences, f.alignment, f.older, f.newer, options(ComparisonReportKind::Annotated), words());
    REQUIRE(plan);
    const QString said = summaryText(plan.value());
    CHECK(said.contains(QStringLiteral("w59(15morewords)")));
    CHECK_FALSE(said.contains(QStringLiteral("w60")));
    CHECK(said.contains(QStringLiteral("‹U+041F›‹U+0440›")));
    CHECK(plan.value().undrawable == 6);
    CHECK(said.contains(QStringLiteral("6charactersshownascodepoints")));
    // The annotation's text is the comparison's, whole -- a reader's comment list can show it.
    const auto& marks = plan.value().report.sheets[static_cast<std::size_t>(plan.value().summarySheets)].annotations;
    REQUIRE(marks.size() == 2);
    CHECK(marks[0].contents.contains(QStringLiteral("w74")));
    CHECK(marks[1].contents.contains(QStringLiteral("Привет")));
}

TEST_CASE("comparison report many rows run onto further sheets each under the running head", "[comparisonreport][A-99]")
{
    Fixture f;
    f.differences.clear();
    for (int i = 0; i < 200; ++i)
        f.differences.push_back(make(DifferenceKind::Insert, 0, 0, {}, QStringLiteral("row %1 words").arg(i), {PdfRect{{100, 700}, {80, 12}}}));
    auto plan = core::text::planComparisonReport(f.differences, f.alignment, f.older, f.newer, options(ComparisonReportKind::Annotated), words());
    REQUIRE(plan);
    const ComparisonReportPlan& p = plan.value();
    CHECK(p.summarySheets > 2);
    for (int s = 1; s < p.summarySheets; ++s) {
        const auto& texts = p.report.sheets[static_cast<std::size_t>(s)].texts;
        REQUIRE_FALSE(texts.empty());
        CHECK(texts.front().text == QStringLiteral("Comparison of a.pdf and b.pdf"));
    }
    // Every text inside its sheet's margins: the paper is A4 unless asked otherwise, 841.89 pt high, margins 48.
    for (int s = 0; s < p.summarySheets; ++s)
        for (const core::ReportText& t : p.report.sheets[static_cast<std::size_t>(s)].texts) {
            CHECK(t.at.y >= 47.0);
            CHECK(t.at.y <= 841.89 - 48.0);
        }
    const QString said = summaryText(p);
    for (int i = 0; i < 200; ++i) CHECK(said.contains(QStringLiteral("%1.Insertedpages1to1row%2words").arg(i + 1).arg(i)));
}

TEST_CASE("comparison report refuses a difference on a page the documents do not hold", "[comparisonreport][A-99]")
{
    Fixture f;
    f.differences = {make(DifferenceKind::Insert, 0, 9, {}, QStringLiteral("x"))};
    auto plan = core::text::planComparisonReport(f.differences, f.alignment, f.older, f.newer, options(ComparisonReportKind::Annotated), words());
    REQUIRE_FALSE(plan);
    CHECK(QLatin1String(plan.error().messageKey) == QLatin1String("error.report.badSpec"));
    // ... and no differences is a report that says so.
    auto none = core::text::planComparisonReport({}, f.alignment, f.older, f.newer, options(ComparisonReportKind::Annotated), words());
    REQUIRE(none);
    CHECK(summaryText(none.value()).contains(QStringLiteral("0differences")));
}
