// tst_printplan -- guide case A-76 (`Stage8-SaveExport-Testing-Guide.md` §5.15), Stage 8 T13, decision D8-24
// (`Stage8-SaveExport-Plan.md` §3.6): `core/print/PrintPlan`'s pages, sides, sheets, copies and geometry, pure.
//
// THE ORACLE IS A TABLE WRITTEN BY HAND, never the plan's own formula: which page on which side of which sheet for every
// page set, parity, duplex, reversal, copy and collation; every scaling and orientation as numbers worked out on paper,
// asymmetric margins turned with a landscape sheet, a page larger than the paper, mixed sizes; and n-up and booklets
// imposed at print time against tables of their own -- odd counts, so a padding slip shows.
//
// WHAT IT DOES NOT COVER (convention 19): whether the plan DRAWS as planned -- `tst_printproduct` (A-77, A-82) prints it
// into a PDF and reads each page's ink back; whether a printer turns the paper as `DuplexFlip` and the landscape turn
// assume, which is paper's (M-07); and the imposition's own order at every count, Stage 7's `tst_imposition` (A-102).

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include "core/print/PrintPlan.h"

#include <string>
#include <vector>

using namespace rawpage;
using core::DuplexFlip;
using core::PageParity;
using core::PageRotation;
using core::PdfSize;
using core::PrintDocument;
using core::PrintLayout;
using core::PrintPageSet;
using core::PrintPaper;
using core::PrintPlan;
using core::PrintScaling;
using core::PrintSpec;
using core::SheetOrientation;
using core::SheetRect;
using Catch::Matchers::WithinAbs;

namespace {

constexpr PdfSize kLetter{612.0, 792.0};
constexpr PdfSize kA4{595.0, 842.0};
constexpr PdfSize kA3{842.0, 1191.0};

PrintDocument documentOf(int pages, PdfSize size = kLetter)
{
    PrintDocument out;
    out.shown.assign(static_cast<std::size_t>(pages), size);
    return out;
}

// Letter paper with a quarter inch the printer cannot mark on every edge.
PrintPaper letterPaper(int dpi = 300)
{
    PrintPaper out;
    out.size = kLetter;
    out.printable = SheetRect{18.0, 18.0, 576.0, 756.0};
    out.dpi = dpi;
    return out;
}

PrintPlan plan(const PrintSpec& spec, const PrintDocument& document, const PrintPaper& paper = letterPaper())
{
    const core::Result<PrintPlan> made = core::planPrint(spec, paper, document);
    INFO((made ? std::string() : std::string(made.error().messageKey.data()) + " " + made.error().context.toStdString()));
    REQUIRE(made);
    return made.value();
}

// Each side as the page NUMBERS it carries, 1-based, in its placements' order; an empty side is {}.
std::vector<std::vector<int>> numbers(const PrintPlan& plan)
{
    std::vector<std::vector<int>> out;
    for (const core::PrintSide& side : plan.sides) {
        std::vector<int> pages;
        for (const core::PrintPlacement& placement : side.placements) pages.push_back(placement.page + 1);
        out.push_back(std::move(pages));
    }
    return out;
}

std::vector<int> sheetsOf(const PrintPlan& plan)
{
    std::vector<int> out;
    for (const core::PrintSide& side : plan.sides) out.push_back(side.sheet);
    return out;
}

std::vector<int> backsOf(const PrintPlan& plan)
{
    std::vector<int> out;
    for (const core::PrintSide& side : plan.sides) out.push_back(side.back ? 1 : 0);
    return out;
}

std::vector<int> copiesOf(const PrintPlan& plan)
{
    std::vector<int> out;
    for (const core::PrintSide& side : plan.sides) out.push_back(side.copy);
    return out;
}

void checkRect(const SheetRect& got, double x, double y, double width, double height)
{
    CHECK_THAT(got.x, WithinAbs(x, 0.001));
    CHECK_THAT(got.y, WithinAbs(y, 0.001));
    CHECK_THAT(got.width, WithinAbs(width, 0.001));
    CHECK_THAT(got.height, WithinAbs(height, 0.001));
}

std::vector<int> pagesNumbered(const core::Result<std::vector<int>>& pages)
{
    REQUIRE(pages);
    std::vector<int> out;
    for (const int page : pages.value()) out.push_back(page + 1);
    return out;
}

} // namespace

TEST_CASE("print plan: the pages chosen -- all, current, range, selected, odd and even", "[printplan][A-76]")
{
    PrintDocument document = documentOf(7);
    document.current = 2;
    document.selected = {5, 1, 3, 3};
    const auto chosen = [&document](PrintPageSet set, PageParity parity = PageParity::Any, const char* range = "") {
        PrintSpec spec;
        spec.pages = set;
        spec.parity = parity;
        spec.range = QString::fromLatin1(range);
        return core::choosePrintPages(spec, document);
    };
    CHECK(pagesNumbered(chosen(PrintPageSet::All)) == std::vector<int>{1, 2, 3, 4, 5, 6, 7});
    CHECK(pagesNumbered(chosen(PrintPageSet::Current)) == std::vector<int>{3});
    CHECK(pagesNumbered(chosen(PrintPageSet::Range, PageParity::Any, "2-4, 6")) == std::vector<int>{2, 3, 4, 6});
    CHECK(pagesNumbered(chosen(PrintPageSet::Selected)) == std::vector<int>{2, 4, 6});
    CHECK(pagesNumbered(chosen(PrintPageSet::All, PageParity::Odd)) == std::vector<int>{1, 3, 5, 7});
    CHECK(pagesNumbered(chosen(PrintPageSet::All, PageParity::Even)) == std::vector<int>{2, 4, 6});
    CHECK(pagesNumbered(chosen(PrintPageSet::Range, PageParity::Odd, "2-5")) == std::vector<int>{3, 5});
    CHECK(pagesNumbered(chosen(PrintPageSet::Range, PageParity::Even, "-3")) == std::vector<int>{2});

    // Nothing left after the parity, and a range written backwards: refused by key.
    const auto none = chosen(PrintPageSet::Selected, PageParity::Odd);
    REQUIRE_FALSE(none);
    CHECK(none.error().messageKey == QLatin1String("error.print.noPages"));
    const auto backwards = chosen(PrintPageSet::Range, PageParity::Any, "4-2");
    REQUIRE_FALSE(backwards);
    CHECK(backwards.error().messageKey == QLatin1String("error.pages.badRange"));
    document.current = 9;
    CHECK_FALSE(chosen(PrintPageSet::Current));
    CHECK_FALSE(core::choosePrintPages(PrintSpec{}, PrintDocument{}));
}

TEST_CASE("print plan: sides and sheets -- one-sided, duplex, reversed, copies collated and not", "[printplan][A-76]")
{
    const PrintDocument five = documentOf(5);
    using Sides = std::vector<std::vector<int>>;
    struct Row {
        const char* name;
        DuplexFlip duplex;
        bool reversed;
        int copies;
        bool collate;
        Sides sides;
        std::vector<int> sheets;
        std::vector<int> backs;
        std::vector<int> copy;
    };
    const std::vector<Row> rows{
        {"one-sided", DuplexFlip::OneSided, false, 1, true, {{1}, {2}, {3}, {4}, {5}}, {0, 1, 2, 3, 4}, {0, 0, 0, 0, 0}, {0, 0, 0, 0, 0}},
        {"one-sided reversed", DuplexFlip::OneSided, true, 1, true, {{5}, {4}, {3}, {2}, {1}}, {0, 1, 2, 3, 4}, {0, 0, 0, 0, 0}, {0, 0, 0, 0, 0}},
        {"long edge", DuplexFlip::LongEdge, false, 1, true, {{1}, {2}, {3}, {4}, {5}, {}}, {0, 0, 1, 1, 2, 2}, {0, 1, 0, 1, 0, 1}, {0, 0, 0, 0, 0, 0}},
        {"short edge", DuplexFlip::ShortEdge, false, 1, true, {{1}, {2}, {3}, {4}, {5}, {}}, {0, 0, 1, 1, 2, 2}, {0, 1, 0, 1, 0, 1}, {0, 0, 0, 0, 0, 0}},
        // REVERSED keeps each sheet's pair: the sheets last first, a front before its back.
        {"long edge reversed", DuplexFlip::LongEdge, true, 1, true, {{5}, {}, {3}, {4}, {1}, {2}}, {0, 0, 1, 1, 2, 2}, {0, 1, 0, 1, 0, 1}, {0, 0, 0, 0, 0, 0}},
        // Two copies two-sided: the empty back is what lets the second copy start on a front.
        {"long edge, two collated", DuplexFlip::LongEdge, false, 2, true,
         {{1}, {2}, {3}, {4}, {5}, {}, {1}, {2}, {3}, {4}, {5}, {}},
         {0, 0, 1, 1, 2, 2, 0, 0, 1, 1, 2, 2}, {0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1}, {0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 1, 1}},
        {"long edge, two not collated", DuplexFlip::LongEdge, false, 2, false,
         {{1}, {2}, {1}, {2}, {3}, {4}, {3}, {4}, {5}, {}, {5}, {}},
         {0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2}, {0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1}, {0, 0, 1, 1, 0, 0, 1, 1, 0, 0, 1, 1}},
        {"one-sided, three not collated", DuplexFlip::OneSided, false, 3, false,
         {{1}, {1}, {1}, {2}, {2}, {2}, {3}, {3}, {3}, {4}, {4}, {4}, {5}, {5}, {5}},
         {0, 0, 0, 1, 1, 1, 2, 2, 2, 3, 3, 3, 4, 4, 4}, {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0}, {0, 1, 2, 0, 1, 2, 0, 1, 2, 0, 1, 2, 0, 1, 2}},
        {"one-sided, two collated, reversed", DuplexFlip::OneSided, true, 2, true,
         {{5}, {4}, {3}, {2}, {1}, {5}, {4}, {3}, {2}, {1}}, {0, 1, 2, 3, 4, 0, 1, 2, 3, 4}, {0, 0, 0, 0, 0, 0, 0, 0, 0, 0}, {0, 0, 0, 0, 0, 1, 1, 1, 1, 1}},
    };
    for (const Row& row : rows) {
        INFO(row.name);
        PrintSpec spec;
        spec.duplex = row.duplex;
        spec.reversed = row.reversed;
        spec.copies = row.copies;
        spec.collate = row.collate;
        const PrintPlan made = plan(spec, five);
        CHECK(numbers(made) == row.sides);
        CHECK(sheetsOf(made) == row.sheets);
        CHECK(backsOf(made) == row.backs);
        CHECK(copiesOf(made) == row.copy);
        CHECK(made.copies == row.copies);
        CHECK(made.duplex == row.duplex);
        CHECK(made.sheetsPerCopy == (row.duplex == DuplexFlip::OneSided ? 5 : 3));
    }
    // An even count two-sided needs no empty back.
    PrintSpec duplex;
    duplex.duplex = DuplexFlip::LongEdge;
    CHECK(numbers(plan(duplex, documentOf(4))) == Sides{{1}, {2}, {3}, {4}});
}

TEST_CASE("print plan: each scaling worked by hand, centred and not, a page larger than the paper", "[printplan][A-76]")
{
    // Letter paper, a quarter inch the printer cannot mark all round: the printable area is (18, 18) 576 x 756.
    struct Row {
        const char* name;
        PdfSize page;
        PrintScaling scaling;
        double percent;
        bool centre;
        double x, y, width, height;
    };
    const std::vector<Row> rows{
        // A4 fitted: the height binds, 756 / 842 = 0.8978622; 595 of it is 534.228, centred across 576.
        {"A4 fit", kA4, PrintScaling::Fit, 100, true, 38.885986, 18.0, 534.228029, 756.0},
        // A small page fitted grows: 576 / 300 = 1.92, 756 / 400 = 1.89 binds.
        {"small fit", PdfSize{300, 400}, PrintScaling::Fit, 100, true, 22.5, 18.0, 567.0, 756.0},
        // ... and shrink-only leaves it at 100 %, centred: (576 - 300) / 2 = 138, (756 - 400) / 2 = 178.
        {"small shrink only", PdfSize{300, 400}, PrintScaling::ShrinkOnly, 100, true, 156.0, 196.0, 300.0, 400.0},
        // A3 is larger than the paper: shrink-only shrinks it as fit does -- 756 / 1191 = 0.6347607 binds.
        {"A3 shrink only", kA3, PrintScaling::ShrinkOnly, 100, true, 38.765743, 18.0, 534.468514, 756.0},
        {"A3 fit", kA3, PrintScaling::Fit, 100, true, 38.765743, 18.0, 534.468514, 756.0},
        // ... at actual size it overhangs every edge: (576 - 842) / 2 = -133, (756 - 1191) / 2 = -217.5.
        {"A3 actual", kA3, PrintScaling::ActualSize, 100, true, -115.0, -199.5, 842.0, 1191.0},
        {"A3 actual, top left", kA3, PrintScaling::ActualSize, 100, false, 18.0, 18.0, 842.0, 1191.0},
        // Letter at 50 %: 306 x 396, centred: 18 + 135, 18 + 180.
        {"letter 50 %", kLetter, PrintScaling::Percent, 50, true, 153.0, 198.0, 306.0, 396.0},
        {"letter 50 %, top left", kLetter, PrintScaling::Percent, 50, false, 18.0, 18.0, 306.0, 396.0},
        {"letter 150 %", kLetter, PrintScaling::Percent, 150, true, -153.0, -198.0, 918.0, 1188.0},
    };
    for (const Row& row : rows) {
        INFO(row.name);
        PrintSpec spec;
        spec.scaling = row.scaling;
        spec.percent = row.percent;
        spec.centre = row.centre;
        spec.orientation = SheetOrientation::Portrait;
        const PrintPlan made = plan(spec, documentOf(1, row.page));
        CHECK_FALSE(made.landscape);
        CHECK(made.sheet == kLetter);
        REQUIRE(made.sides.size() == 1);
        REQUIRE(made.sides[0].placements.size() == 1);
        const core::PrintPlacement& placed = made.sides[0].placements[0];
        CHECK(placed.turn == PageRotation::None);
        checkRect(placed.placed, row.x, row.y, row.width, row.height);
        // The clip is the placed page cut to the printable area -- for an overhanging page, the printable area itself.
        const double left = std::max(row.x, 18.0), top = std::max(row.y, 18.0);
        checkRect(placed.clip, left, top, std::min(row.x + row.width, 594.0) - left, std::min(row.y + row.height, 774.0) - top);
    }

    // Mixed sizes, each fitted to its own scale on the one sheet size.
    PrintDocument mixed;
    mixed.shown = {kLetter, kA3, PdfSize{300, 400}};
    PrintSpec fit;
    fit.orientation = SheetOrientation::Portrait;
    const PrintPlan made = plan(fit, mixed);
    REQUIRE(made.sides.size() == 3);
    // Letter: 576 / 612 = 0.9411765 binds -- 576 x 745.412, (756 - 745.412) / 2 down.
    checkRect(made.sides[0].placements[0].placed, 18.0, 23.294118, 576.0, 745.411765);
    checkRect(made.sides[1].placements[0].placed, 38.765743, 18.0, 534.468514, 756.0);
    checkRect(made.sides[2].placements[0].placed, 22.5, 18.0, 567.0, 756.0);

    // In the printer's pixels at 300 dpi -- 300 / 72 points each -- every edge rounded: A4 fitted is 162, 75 to 2388, 3225.
    const PrintPlan a4 = plan(fit, documentOf(1, kA4));
    CHECK(core::toPixels(a4.sides[0].placements[0].placed, 300) == core::PixelRect{162, 75, 2226, 3150});
    CHECK(core::toPixels(SheetRect{0, 0, 612, 792}, 600) == core::PixelRect{0, 0, 5100, 6600});
    CHECK(core::toPixels(SheetRect{0.09, 0.09, 1.0, 1.0}, 600) == core::PixelRect{1, 1, 8, 8});   // 0.75 -> 1, 9.08 -> 9
}

TEST_CASE("print plan: orientation -- auto turns a page the other way, a landscape sheet turns the margins", "[printplan][A-76]")
{
    const PdfSize wide{792.0, 612.0};
    // AUTO on portrait paper: a landscape page is turned a quarter counter-clockwise -- 612 x 792 to fit, 576 / 612 binds.
    PrintSpec automatic;
    const PrintPlan turned = plan(automatic, documentOf(1, wide));
    CHECK_FALSE(turned.landscape);
    CHECK(turned.sheet == kLetter);
    const core::PrintPlacement& t = turned.sides[0].placements[0];
    CHECK(t.turn == PageRotation::Clockwise270);
    checkRect(t.placed, 18.0, 23.294118, 576.0, 745.411765);
    // ... and a portrait page is not, nor is a square one.
    CHECK(plan(automatic, documentOf(1, kA4)).sides[0].placements[0].turn == PageRotation::None);
    CHECK(plan(automatic, documentOf(1, PdfSize{500, 500})).sides[0].placements[0].turn == PageRotation::None);

    // LANDSCAPE: the sheet is 792 x 612, nothing turned; the printable area turned with it.
    PrintSpec landscape;
    landscape.orientation = SheetOrientation::Landscape;
    const PrintPlan sideways = plan(landscape, documentOf(1, wide));
    CHECK(sideways.landscape);
    CHECK(sideways.sheet == wide);
    checkRect(sideways.printable, 18.0, 18.0, 756.0, 576.0);
    CHECK(sideways.sides[0].placements[0].turn == PageRotation::None);
    checkRect(sideways.sides[0].placements[0].placed, 23.294118, 18.0, 745.411765, 576.0);
    // A portrait page on it is fitted, not turned: 576 / 792 binds, (756 - 445.091) / 2 across.
    checkRect(plan(landscape, documentOf(1, kLetter)).sides[0].placements[0].placed, 173.454545, 18.0, 445.090909, 576.0);

    // ASYMMETRIC MARGINS, worked on paper: portrait left 10, top 20, right 30, bottom 30. Turned counter-clockwise the
    // paper's top is the sheet's left (20), its right the sheet's top (30), its bottom the sheet's right (30) and its left
    // the sheet's bottom (10).
    PrintPaper odd;
    odd.size = kLetter;
    odd.printable = SheetRect{10.0, 20.0, 572.0, 742.0};
    checkRect(core::orientPrintable(odd, false), 10.0, 20.0, 572.0, 742.0);
    checkRect(core::orientPrintable(odd, true), 20.0, 30.0, 742.0, 572.0);
    // The same paper given wider than tall, with the same margins as that sheet holds them, is the same paper.
    PrintPaper given;
    given.size = wide;
    given.printable = SheetRect{20.0, 30.0, 742.0, 572.0};
    checkRect(core::orientPrintable(given, false), 10.0, 20.0, 572.0, 742.0);
    checkRect(core::orientPrintable(given, true), 20.0, 30.0, 742.0, 572.0);
    // An empty printable area is the whole paper.
    PrintPaper whole;
    whole.size = kLetter;
    checkRect(core::orientPrintable(whole, true), 0.0, 0.0, 792.0, 612.0);
    // Centred on that area, not on the paper: A4 actual on the odd margins sits (572 - 595) / 2 left of the area's left.
    PrintSpec actual;
    actual.scaling = PrintScaling::ActualSize;
    actual.orientation = SheetOrientation::Portrait;
    checkRect(plan(actual, documentOf(1, kA4), odd).sides[0].placements[0].placed, -1.5, -30.0, 595.0, 842.0);
}

TEST_CASE("print plan: imposed at print time -- 2-up and a booklet against hand tables", "[printplan][A-76][A-82]")
{
    using Sides = std::vector<std::vector<int>>;
    PrintPaper paper = letterPaper();
    paper.printable = SheetRect{};   // the whole sheet, so the imposition's own margin is all that is left clear

    // 2-UP of five pages: (1, 2), (3, 4), (5) -- one-sided, every side a sheet; reversed, the sheets last first.
    PrintSpec twoUp;
    twoUp.layout = PrintLayout::NUp;
    twoUp.imposition.perSheet = 2;
    const PrintPlan nUp = plan(twoUp, documentOf(5), paper);
    CHECK(numbers(nUp) == Sides{{1, 2}, {3, 4}, {5}});
    CHECK(sheetsOf(nUp) == std::vector<int>{0, 1, 2});
    CHECK(nUp.landscape);   // two portrait Letter pages fit larger side by side on a landscape sheet
    twoUp.reversed = true;
    CHECK(numbers(plan(twoUp, documentOf(5), paper)) == Sides{{5}, {3, 4}, {1, 2}});
    twoUp.reversed = false;
    // The pages CHOSEN are imposed, and each cell carries the document's page: pages 2 ... 6 of seven.
    twoUp.pages = PrintPageSet::Range;
    twoUp.range = QStringLiteral("2-6");
    CHECK(numbers(plan(twoUp, documentOf(7), paper)) == Sides{{2, 3}, {4, 5}, {6}});
    // Two-sided, the sides pair into sheets, the last back empty.
    twoUp.pages = PrintPageSet::All;
    twoUp.duplex = DuplexFlip::LongEdge;
    const PrintPlan nUpDuplex = plan(twoUp, documentOf(5), paper);
    CHECK(numbers(nUpDuplex) == Sides{{1, 2}, {3, 4}, {5}, {}});
    CHECK(sheetsOf(nUpDuplex) == std::vector<int>{0, 0, 1, 1});
    CHECK(backsOf(nUpDuplex) == std::vector<int>{0, 1, 0, 1});

    // THE CELLS, by hand: Letter pages two-up on a landscape Letter sheet, the imposition's 36-point margin, no gutter --
    // each cell 360 x 540, a page 360 x 465.882 (360 / 612 binds), (540 - 465.882) / 2 = 37.059 below the cell's top.
    twoUp.duplex = DuplexFlip::OneSided;
    const PrintPlan cells = plan(twoUp, documentOf(2), paper);
    REQUIRE(cells.sides.size() == 1);
    REQUIRE(cells.sides[0].placements.size() == 2);
    checkRect(cells.sides[0].placements[0].placed, 36.0, 73.058824, 360.0, 465.882353);
    checkRect(cells.sides[0].placements[1].placed, 396.0, 73.058824, 360.0, 465.882353);
    checkRect(cells.sides[0].placements[0].clip, 36.0, 73.058824, 360.0, 465.882353);
    CHECK(cells.sides[0].placements[0].turn == PageRotation::None);

    // A BOOKLET of five, left binding, padded to eight: sheet 0 (blank | 1) and (2 | blank), sheet 1 (blank | 3) and
    // (4 | 5) -- the blanks placed nowhere.
    PrintSpec booklet;
    booklet.layout = PrintLayout::Booklet;
    booklet.duplex = DuplexFlip::ShortEdge;
    const PrintPlan bound = plan(booklet, documentOf(5), paper);
    CHECK(numbers(bound) == Sides{{1}, {2}, {3}, {4, 5}});
    CHECK(sheetsOf(bound) == std::vector<int>{0, 0, 1, 1});
    CHECK(backsOf(bound) == std::vector<int>{0, 1, 0, 1});
    CHECK(bound.landscape);
    // Short edge on a landscape sheet turns no back (Stage 7's rule); long edge turns every back half.
    for (const core::PrintSide& side : bound.sides)
        for (const core::PrintPlacement& placement : side.placements) CHECK(placement.turn == PageRotation::None);
    booklet.duplex = DuplexFlip::LongEdge;
    const PrintPlan flipped = plan(booklet, documentOf(5), paper);
    for (const core::PrintSide& side : flipped.sides)
        for (const core::PrintPlacement& placement : side.placements) CHECK(placement.turn == (side.back ? PageRotation::Half : PageRotation::None));
    // A turned back's page lands half-turned on the sheet: page 2 on sheet 0's back sits in the LEFT cell of its side,
    // and so in the RIGHT half of the sheet once turned.
    REQUIRE(flipped.sides[1].placements.size() == 1);
    CHECK(flipped.sides[1].placements[0].placed.x > 396.0 - 0.001);
    // A booklet printed one-sided is fed through twice: every side its own pass.
    booklet.duplex = DuplexFlip::OneSided;
    const PrintPlan fed = plan(booklet, documentOf(5), paper);
    CHECK(numbers(fed) == Sides{{1}, {2}, {3}, {4, 5}});
    CHECK(sheetsOf(fed) == std::vector<int>{0, 1, 2, 3});
    CHECK(backsOf(fed) == std::vector<int>{0, 1, 0, 1});
    CHECK(fed.duplex == DuplexFlip::OneSided);
    // Reversed, a booklet's sheets come last first, each still front then back.
    booklet.duplex = DuplexFlip::ShortEdge;
    booklet.reversed = true;
    CHECK(numbers(plan(booklet, documentOf(5), paper)) == Sides{{3}, {4, 5}, {1}, {2}});
    // Two copies of the booklet, collated: the whole booklet twice.
    booklet.reversed = false;
    booklet.copies = 2;
    CHECK(numbers(plan(booklet, documentOf(5), paper)) == Sides{{1}, {2}, {3}, {4, 5}, {1}, {2}, {3}, {4, 5}});

    // The printer's unprintable edge clips a cell where the imposition's margin is narrower than it.
    PrintPaper narrow = letterPaper();
    narrow.printable = SheetRect{50.0, 50.0, 512.0, 692.0};   // portrait; on the landscape sheet (50, 50) 692 x 512
    PrintSpec plain2;
    plain2.layout = PrintLayout::NUp;
    plain2.imposition.perSheet = 2;
    const PrintPlan clipped = plan(plain2, documentOf(2), narrow);
    checkRect(clipped.sides[0].placements[0].clip, 50.0, 73.058824, 346.0, 465.882353);
}

TEST_CASE("print plan: the refusals, each by key", "[printplan][A-76]")
{
    const auto refusal = [](const PrintSpec& spec, const PrintPaper& paper, const PrintDocument& document) {
        const core::Result<PrintPlan> made = core::planPrint(spec, paper, document);
        REQUIRE_FALSE(made);
        return std::string(made.error().messageKey.data()) + ":" + made.error().context.toStdString();
    };
    const PrintDocument three = documentOf(3);
    PrintSpec spec;
    spec.copies = 0;
    CHECK(refusal(spec, letterPaper(), three) == "error.print.badSpec:copies");
    spec.copies = 1000;
    CHECK(refusal(spec, letterPaper(), three) == "error.print.badSpec:copies");
    spec = PrintSpec{};
    spec.scaling = PrintScaling::Percent;
    spec.percent = 5.0;
    CHECK(refusal(spec, letterPaper(), three) == "error.print.badSpec:percent");
    spec.percent = 401.0;
    CHECK(refusal(spec, letterPaper(), three) == "error.print.badSpec:percent");
    spec = PrintSpec{};
    CHECK(refusal(spec, letterPaper(1200), three) == "error.print.badSpec:dpi");
    CHECK(refusal(spec, letterPaper(71), three) == "error.print.badSpec:dpi");
    PrintPaper tiny = letterPaper();
    tiny.size = PdfSize{50, 792};
    CHECK(refusal(spec, tiny, three) == "error.print.badSpec:paper");
    PrintPaper narrow = letterPaper();
    narrow.printable = SheetRect{18, 18, 30, 756};
    CHECK(refusal(spec, narrow, three) == "error.print.badSpec:printable");
    PrintPaper outside = letterPaper();
    outside.printable = SheetRect{18, 18, 600, 756};
    CHECK(refusal(spec, outside, three) == "error.print.badSpec:printable");
    // 999 copies of 300 one-sided sheets is past the bound.
    spec.copies = 999;
    CHECK(refusal(spec, letterPaper(), documentOf(300)).rfind("error.print.tooManySheets:", 0) == 0);
    // An imposition's own refusal passes through: a cell under half an inch.
    PrintSpec sixteen;
    sixteen.layout = PrintLayout::NUp;
    sixteen.imposition.perSheet = 16;
    sixteen.imposition.margin = 144.0;
    sixteen.imposition.gutter = 144.0;
    CHECK(refusal(sixteen, letterPaper(), three).rfind("error.imposition.", 0) == 0);
}
