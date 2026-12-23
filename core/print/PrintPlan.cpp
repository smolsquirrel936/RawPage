#include "core/print/PrintPlan.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <set>

namespace rawpage::core {

namespace {

Error badSpec(const char* field)
{
    return Error{ErrorCode::InvalidArgument, QLatin1String("error.print.badSpec"), QString::fromLatin1(field)};
}

bool finite(double value) noexcept { return std::isfinite(value); }

// The paper as a portrait sheet holds it: its size and its printable area, turned back when it was given wider than tall.
struct Portrait {
    PdfSize size;
    SheetRect printable;
};

Portrait portraitOf(const PrintPaper& paper) noexcept
{
    const SheetRect whole{0.0, 0.0, paper.size.width, paper.size.height};
    const SheetRect given = paper.printable.isEmpty() ? whole : paper.printable;
    if (paper.size.width <= paper.size.height) return Portrait{paper.size, given};
    // Given landscape: the header's turn undone. A landscape rect (X, Y, w, h) of a portrait paper W wide is the portrait
    // rect (W - Y - h, X, h, w).
    const double w = paper.size.height;   // the portrait width
    return Portrait{PdfSize{paper.size.height, paper.size.width},
                    SheetRect{w - given.y - given.height, given.x, given.height, given.width}};
}

// The header's turn: a portrait rect (x, y, w, h) of a paper W wide, on the landscape sheet, is (y, W - x - w, h, w).
SheetRect toLandscape(const SheetRect& r, double portraitWidth) noexcept
{
    return SheetRect{r.y, portraitWidth - r.x - r.width, r.height, r.width};
}

SheetRect intersect(const SheetRect& a, const SheetRect& b) noexcept
{
    const double left = std::max(a.x, b.x), top = std::max(a.y, b.y);
    const double right = std::min(a.right(), b.right()), bottom = std::min(a.bottom(), b.bottom());
    if (right <= left || bottom <= top) return SheetRect{left, top, 0.0, 0.0};
    return SheetRect{left, top, right - left, bottom - top};
}

Status validatePaper(const PrintPaper& paper)
{
    const auto side = [](double v) { return finite(v) && v >= kMinPaperSide && v <= kMaxPaperSide; };
    if (!side(paper.size.width) || !side(paper.size.height)) return badSpec("paper");
    if (paper.dpi < kMinPrintDpi || paper.dpi > kMaxPrintDpi) return badSpec("dpi");
    if (!paper.printable.isEmpty()) {
        const SheetRect& p = paper.printable;
        constexpr double kSlack = 0.01;
        if (!finite(p.x) || !finite(p.y) || !finite(p.width) || !finite(p.height) || p.x < -kSlack || p.y < -kSlack
            || p.right() > paper.size.width + kSlack || p.bottom() > paper.size.height + kSlack || p.width < kMinPrintable
            || p.height < kMinPrintable)
            return badSpec("printable");
    }
    return {};
}

Status validateSpec(const PrintSpec& spec)
{
    if (spec.copies < 1 || spec.copies > kMaxPrintCopies) return badSpec("copies");
    if (spec.scaling == PrintScaling::Percent && !(finite(spec.percent) && spec.percent >= kMinPrintPercent && spec.percent <= kMaxPrintPercent))
        return badSpec("percent");
    return {};
}

// One placement of a page on a sheet that holds one page a side.
PrintPlacement placeAlone(const PrintSpec& spec, int page, PdfSize shown, const SheetRect& area, bool sheetLandscape)
{
    PrintPlacement out;
    out.page = page;
    const bool pageLandscape = shown.width > shown.height;
    if (spec.orientation == SheetOrientation::Auto && pageLandscape != sheetLandscape) out.turn = PageRotation::Clockwise270;
    const double w = swapsAxes(out.turn) ? shown.height : shown.width;
    const double h = swapsAxes(out.turn) ? shown.width : shown.height;
    const double fit = std::min(area.width / w, area.height / h);
    double scale = 1.0;
    switch (spec.scaling) {
    case PrintScaling::Fit: scale = fit; break;
    case PrintScaling::ShrinkOnly: scale = std::min(1.0, fit); break;
    case PrintScaling::ActualSize: scale = 1.0; break;
    case PrintScaling::Percent: scale = spec.percent / 100.0; break;
    }
    const double width = w * scale, height = h * scale;
    const double x = spec.centre ? area.x + (area.width - width) / 2.0 : area.x;
    const double y = spec.centre ? area.y + (area.height - height) / 2.0 : area.y;
    out.placed = SheetRect{x, y, width, height};
    out.clip = intersect(out.placed, area);
    return out;
}

// Each sheet of one copy, its sides in order: front, then back where there is one.
using Sheets = std::vector<std::vector<PrintSide>>;

void addCopies(PrintPlan& plan, Sheets sheets, const PrintSpec& spec)
{
    if (spec.reversed) std::reverse(sheets.begin(), sheets.end());
    for (std::size_t s = 0; s < sheets.size(); ++s)
        for (PrintSide& side : sheets[s]) side.sheet = static_cast<int>(s);
    plan.sheetsPerCopy = static_cast<int>(sheets.size());
    plan.copies = spec.copies;
    const auto send = [&plan](const std::vector<PrintSide>& sheet, int copy) {
        for (PrintSide side : sheet) {
            side.copy = copy;
            plan.sides.push_back(std::move(side));
        }
    };
    if (spec.collate) {
        for (int copy = 0; copy < spec.copies; ++copy)
            for (const std::vector<PrintSide>& sheet : sheets) send(sheet, copy);
    } else {
        for (const std::vector<PrintSide>& sheet : sheets)
            for (int copy = 0; copy < spec.copies; ++copy) send(sheet, copy);
    }
}

} // namespace

Result<std::vector<int>> choosePrintPages(const PrintSpec& spec, const PrintDocument& document)
{
    const int count = static_cast<int>(document.shown.size());
    if (count <= 0) return Error{ErrorCode::InvalidArgument, QLatin1String("error.print.noPages"), QString()};
    std::vector<int> pages;
    switch (spec.pages) {
    case PrintPageSet::All:
        for (int page = 0; page < count; ++page) pages.push_back(page);
        break;
    case PrintPageSet::Current:
        if (document.current < 0 || document.current >= count)
            return Error{ErrorCode::InvalidArgument, QLatin1String("error.print.noPages"), QString::number(document.current + 1)};
        pages.push_back(document.current);
        break;
    case PrintPageSet::Range: {
        Result<std::vector<int>> parsed = parsePageRanges(spec.range, count);
        if (!parsed) return parsed.error();
        pages = std::move(parsed).value();
        break;
    }
    case PrintPageSet::Selected: {
        const std::set<int> chosen(document.selected.begin(), document.selected.end());
        for (const int page : chosen)
            if (page >= 0 && page < count) pages.push_back(page);
        break;
    }
    }
    if (spec.parity != PageParity::Any) {
        // By page NUMBER: page 1, index 0, is odd.
        const int keep = spec.parity == PageParity::Odd ? 0 : 1;
        std::erase_if(pages, [keep](int page) { return page % 2 != keep; });
    }
    if (pages.empty()) return Error{ErrorCode::InvalidArgument, QLatin1String("error.print.noPages"), QString()};
    return pages;
}

SheetRect orientPrintable(const PrintPaper& paper, bool landscape) noexcept
{
    const Portrait portrait = portraitOf(paper);
    return landscape ? toLandscape(portrait.printable, portrait.size.width) : portrait.printable;
}

Result<PrintPlan> planPrint(const PrintSpec& spec, const PrintPaper& paper, const PrintDocument& document)
{
    if (Status ok = validatePaper(paper); !ok) return ok.error();
    if (Status ok = validateSpec(spec); !ok) return ok.error();
    Result<std::vector<int>> chosen = choosePrintPages(spec, document);
    if (!chosen) return chosen.error();

    const Portrait portrait = portraitOf(paper);
    PrintPlan plan;
    plan.dpi = paper.dpi;
    plan.pages = std::move(chosen).value();
    plan.documentPages = static_cast<int>(document.shown.size());
    plan.appendedPages = static_cast<int>(document.appended.size());
    // S8 T17: the appended pages after the chosen ones, as pages past the document's own.
    for (std::size_t k = 0; k < document.appended.size(); ++k) plan.pages.push_back(plan.documentPages + static_cast<int>(k));
    const auto sizeOf = [&document](int page) {
        const std::size_t at = static_cast<std::size_t>(page);
        return at < document.shown.size() ? document.shown[at] : document.appended[at - document.shown.size()];
    };
    Sheets sheets;

    if (spec.layout == PrintLayout::Pages) {
        plan.landscape = spec.orientation == SheetOrientation::Landscape;
        plan.sheet = plan.landscape ? PdfSize{portrait.size.height, portrait.size.width} : portrait.size;
        plan.printable = orientPrintable(paper, plan.landscape);
        plan.duplex = spec.duplex;
        const bool twoSided = spec.duplex != DuplexFlip::OneSided;
        for (const int page : plan.pages) {
            PrintSide side;
            side.placements.push_back(placeAlone(spec, page, sizeOf(page), plan.printable, plan.landscape));
            if (twoSided && !sheets.empty() && sheets.back().size() == 1) {
                side.back = true;
                sheets.back().push_back(std::move(side));
            } else {
                sheets.push_back({std::move(side)});
            }
        }
    } else {
        ImpositionSpec imposed = spec.imposition;
        imposed.layout = spec.layout == PrintLayout::Booklet ? ImpositionLayout::Booklet : ImpositionLayout::NUp;
        imposed.sheet = portrait.size;
        imposed.orientation = spec.orientation;
        imposed.duplex = spec.duplex;
        imposed.cropMarks = imposed.registrationMarks = imposed.colourBar = imposed.sheetLabels = false;
        std::vector<PdfSize> shown;
        shown.reserve(plan.pages.size());
        for (const int page : plan.pages) shown.push_back(sizeOf(page));
        Result<ImpositionPlan> made = planImposition(imposed, shown);
        if (!made) return made.error();
        const ImpositionPlan& imposition = made.value();
        plan.sheet = imposition.sheet;
        plan.landscape = imposition.sheet.width > imposition.sheet.height;
        plan.printable = orientPrintable(paper, plan.landscape);
        plan.duplex = spec.duplex;
        std::map<int, std::size_t> sheetAt;   // the imposition's sheet -> its place in `sheets`
        for (const ImposedSide& imposedSide : imposition.sides) {
            PrintSide side;
            side.back = imposedSide.back;
            for (const ImposedCell& cell : imposedSide.cells) {
                if (cell.page < 0) continue;
                // The imposition's rects are PDF space, y upward; the sheet's are from its top, y downward.
                const auto fromPdf = [&imposition](const PdfRect& r) {
                    return SheetRect{r.left(), imposition.sheet.height - r.top(), r.size.width, r.size.height};
                };
                PrintPlacement placement;
                placement.page = plan.pages[static_cast<std::size_t>(cell.page)];
                placement.placed = fromPdf(onSheet(cell.placed, imposedSide, imposition.sheet));
                placement.clip = intersect(intersect(placement.placed, fromPdf(onSheet(cell.cell, imposedSide, imposition.sheet))), plan.printable);
                placement.turn = imposedSide.turned ? PageRotation::Half : PageRotation::None;
                side.placements.push_back(placement);
            }
            const auto [at, fresh] = sheetAt.try_emplace(imposedSide.sheet, sheets.size());
            if (fresh) sheets.emplace_back();
            // One-sided, every side is a pass of its own: a booklet's front and back are two of them.
            if (spec.duplex == DuplexFlip::OneSided && !sheets[at->second].empty()) {
                sheets.push_back({std::move(side)});
                at->second = sheets.size() - 1;
            } else {
                sheets[at->second].push_back(std::move(side));
            }
        }
    }

    // TWO-SIDED, every sheet has a back -- an empty one where it has nothing -- so the next sheet starts on a front.
    if (plan.duplex != DuplexFlip::OneSided)
        for (std::vector<PrintSide>& sheet : sheets)
            if (sheet.size() == 1) {
                PrintSide empty;
                empty.back = true;
                sheet.push_back(std::move(empty));
            }
    std::size_t sides = 0;
    for (const std::vector<PrintSide>& sheet : sheets) sides += sheet.size();
    if (sides * static_cast<std::size_t>(spec.copies) > static_cast<std::size_t>(kMaxPrintSides))
        return Error{ErrorCode::InvalidArgument, QLatin1String("error.print.tooManySheets"), QString::number(sides * static_cast<std::size_t>(spec.copies))};
    addCopies(plan, std::move(sheets), spec);
    return plan;
}

PixelRect toPixels(const SheetRect& rect, int dpi) noexcept
{
    const double k = dpi / 72.0;
    const auto at = [k](double points) { return static_cast<int>(std::lround(points * k)); };
    const int left = at(rect.x), top = at(rect.y), right = at(rect.right()), bottom = at(rect.bottom());
    return PixelRect{left, top, right - left, bottom - top};
}

std::string_view printScalingName(PrintScaling scaling) noexcept
{
    switch (scaling) {
    case PrintScaling::ShrinkOnly: return "shrinkOnly";
    case PrintScaling::ActualSize: return "actualSize";
    case PrintScaling::Percent: return "percent";
    case PrintScaling::Fit: break;
    }
    return "fit";
}

std::string_view printLayoutName(PrintLayout layout) noexcept
{
    switch (layout) {
    case PrintLayout::NUp: return "nUp";
    case PrintLayout::Booklet: return "booklet";
    case PrintLayout::Pages: break;
    }
    return "pages";
}

} // namespace rawpage::core
