// tst_printproduct -- Stage 8 T13 (`Stage8-SaveExport-Plan.md` D8-24, D8-25, Q5): printing through the product -- the
// window's `printDocument`, its plan, `ui/print/PagePrinter` drawing in bands on the composition's engine -- into a PDF that
// Qt's own PDF engine writes, read back by a FRESH engine. Guide cases A-77 (the sheet says what the plan said; §3.9's bar),
// A-78 (printed content is what printing shows), A-80's product half (a file that forbids printing) and A-82 (imposed at
// print time), `Stage8-SaveExport-Testing-Guide.md` §5.15.
//
// THE ORACLE (guide rules 6, 7 and 8): a sheet is the printed PDF's page drawn by a fresh engine at the plan's resolution.
// WHERE a page landed is its INK -- the box of what is not white -- against the ink of the same page drawn by the engine at
// the plan's scale and turn, placed where the plan puts it; WHICH page landed is what it SHOWS: of every page of the
// document drawn into that cell, the planned one must differ least (the assembly fixtures differ only by the identity
// across their centre). WHAT it carries is the engine's own raster of the page drawn as for paper (`RenderFlags::Printing`),
// held to guide A-17's two bars, as the export is (D8-22 as built): a band's clipped edges round a level or two from the
// whole page's.
//
// WHAT IT DOES NOT COVER (convention 19): a printer -- the job goes to Qt's PDF engine, never a driver, so what a driver does
// with the bands, its margins and its paper is M-07's (P-3: no printer on paper here); the dialog (`tests/ui/tst_printdialog`);
// a document opened with a user password -- offscreen nobody is asked, so low quality's 150 dpi is graded in the dialog's
// cases and here only through the plan; and the A2 figure while printing, `bench_surface --stage8` (A-103).

#include <catch2/catch_test_macros.hpp>

#include "AnnotProduct.h"
#include "core/cmd/ActionRegistry.h"
#include "core/cmd/CommandJournal.h"
#include "core/cmd/commands/PageCommands.h"
#include "core/doc/Document.h"
#include "core/doc/PageTree.h"
#include "core/render/DpiPolicy.h"
#include "core/render/TileGrid.h"
#include "core/settings/Settings.h"
#include "pdf/DocumentBackendImpl.h"
#include "pdf/cos/XrefRepair.h"
#include "pdf/cos/filters/Filter.h"
#include "ui/dialogs/PrintDialog.h"
#include "ui/shell/Catalog.h"
#include "ui/shell/MessageBar.h"
#include "ui/shell/DocumentWindow.h"
#include "ui/shell/MainWindow.h"
#include "ui/shell/StatusBar.h"

#include <QCryptographicHash>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QLabel>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>

using namespace rawpage;
using annot_product::Product;
using core::render::RenderFlags;

namespace {

constexpr int kDpi = 96;   // the plan's: a sheet of Letter is 816 x 1056 pixels

struct Answer {
    ~Answer() { ui::MainWindow::setPrintAnswerForTesting(std::nullopt); }
};

void waitUntil(const std::function<bool()>& done, int milliseconds = 180000)
{
    QElapsedTimer timer;
    timer.start();
    while (!done() && timer.elapsed() < milliseconds) QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    REQUIRE(done());
}

std::string digestOf(const QString& path)
{
    QFile file(path);
    REQUIRE(file.open(QIODevice::ReadOnly));
    return QCryptographicHash::hash(file.readAll(), QCryptographicHash::Sha256).toHex().toStdString();
}

QImage imageOf(const core::RasterImage& raster)
{
    const QImage wrapped(reinterpret_cast<const uchar*>(raster.pixels.constData()), raster.width, raster.height, raster.bytesPerLine,
                         QImage::Format_RGB32);
    return wrapped.copy();
}

ui::PrintDialog::Choice choiceInto(const QString& file, const core::PrintSpec& spec, int dpi = kDpi)
{
    ui::PrintDialog::Choice out;
    out.outputFile = file;
    out.outputDpi = dpi;
    out.outputPaper = core::PdfSize{612.0, 792.0};
    out.spec = spec;
    return out;
}

// Prints the product's current document as `choice` says, and answers the plan it printed.
core::PrintPlan print(Product& product, const ui::PrintDialog::Choice& choice)
{
    ui::MainWindow::setPrintAnswerForTesting(choice);
    ui::DocumentWindow* document = product.document();
    core::Result<ui::PrintDialog::Offer> offer = product.window->printOffer(document);
    REQUIRE(offer);
    core::Result<core::PrintPlan> plan = ui::PrintDialog::planFor(choice, offer.value());
    REQUIRE(plan);
    const core::Status started = product.window->printDocument(document);
    INFO((started ? std::string() : std::string(started.error().messageKey.data())));
    REQUIRE(started);
    waitUntil([&] { return !product.window->isPrinting(); });
    REQUIRE(product.window->lastPrintOutcome().has_value());
    CHECK_FALSE(product.window->lastPrintOutcome()->failed);
    CHECK_FALSE(product.window->lastPrintOutcome()->cancelled);
    CHECK(product.window->lastPrintOutcome()->sidesDone == static_cast<int>(plan.value().sides.size()));
    return plan.value();
}

// The printed file's pages, each drawn by a FRESH engine at the plan's resolution.
std::vector<QImage> sheetsOf(const QString& path, int dpi)
{
    pdf::DocumentBackendImpl fresh;
    auto opened = fresh.open(path, nullptr);
    REQUIRE(opened);
    const core::PageTree& pages = *fresh.pages(opened.value());
    std::vector<QImage> out;
    for (int index = 0; index < pages.count(); ++index) {
        core::render::Resolution resolution;
        resolution.dpi = dpi;
        core::render::RenderRequest request;
        request.document = opened.value();
        request.pageIndex = index;
        request.deviceScale = resolution.rasterScale();
        request.revision = core::Revision::initial();
        // UNSMOOTHED: the bands are images the printed file holds at exactly the plan's resolution, and a smoothed redrawing
        // blurs a stored pixel into its neighbours. Even so the fresh engine maps some rows half a pixel off (measured
        // 2026-12-12: 0.1 ... 0.7 % of a page's pixels past 8 levels where the bands themselves differ in none), which is
        // why WHERE is graded to a pixel here and WHAT on the bands themselves (`bandsIn`).
        request.flags = RenderFlags::NoSmoothImage;
        request.tile = core::render::TileGrid::pageBounds(*pages.at(index), resolution);
        auto raster = fresh.rasterizer(opened.value())->raster(request);
        REQUIRE(raster);
        out.push_back(imageOf(raster.value()));
    }
    fresh.close(opened.value());
    return out;
}

// THE BANDS the printed file holds, decoded by the first-party reader -- not Qt, which wrote them, nor PDFium, which would
// draw them again -- in the order the file numbers them, which is the order Qt drew them, stacked top to bottom. Grey bands
// come out grey. Every band as wide as the first, or the case fails.
QImage bandsIn(const QString& path)
{
    QFile file(path);
    REQUIRE(file.open(QIODevice::ReadOnly));
    const QByteArray bytes = file.readAll();
    auto opened = pdf::cos::openWithRepair(std::string_view(bytes.constData(), static_cast<std::size_t>(bytes.size())));
    REQUIRE(opened);
    pdf::cos::XrefTable& table = opened.value().table;
    std::vector<QImage> bands;
    for (const auto& [number, entry] : table.entries()) {
        (void)entry;
        auto fetched = table.fetch(number);
        if (!fetched || !fetched.value().object.isStream()) continue;
        const pdf::cos::CosObject& stream = fetched.value().object;
        if (stream.get("Subtype").text() != "Image") continue;
        const int width = static_cast<int>(stream.get("Width").integerValue());
        const int height = static_cast<int>(stream.get("Height").integerValue());
        REQUIRE(stream.get("BitsPerComponent").integerValue() == 8);
        auto pixels = pdf::cos::decodeStream(stream, table.source());
        REQUIRE(pixels);
        const std::size_t samples = static_cast<std::size_t>(width) * static_cast<std::size_t>(height);
        const std::size_t components = pixels.value().size() / samples;
        REQUIRE((components == 1 || components == 3));
        QImage band(width, height, QImage::Format_RGB32);
        const auto* in = reinterpret_cast<const unsigned char*>(pixels.value().data());
        for (int y = 0; y < height; ++y) {
            auto* row = reinterpret_cast<QRgb*>(band.scanLine(y));
            for (int x = 0; x < width; ++x) {
                const unsigned char* p = in + (static_cast<std::size_t>(y) * width + x) * components;
                row[x] = components == 1 ? qRgb(p[0], p[0], p[0]) : qRgb(p[0], p[1], p[2]);
            }
        }
        bands.push_back(std::move(band));
    }
    REQUIRE_FALSE(bands.empty());
    int height = 0;
    for (const QImage& band : bands) {
        REQUIRE(band.width() == bands.front().width());
        height += band.height();
    }
    QImage out(bands.front().width(), height, QImage::Format_RGB32);
    int y = 0;
    for (const QImage& band : bands) {
        for (int r = 0; r < band.height(); ++r)
            std::memcpy(out.scanLine(y + r), band.constScanLine(r), static_cast<std::size_t>(band.width()) * 4);
        y += band.height();
    }
    return out;
}

// One page of the open document as `placement` places it at `dpi`: drawn by the live engine at the plan's scale and turn,
// as the printer draws it -- the unsaved turn as a delta (D3-15) -- and with `flags`.
QImage pageAsPlaced(Product& product, int page, const core::PrintPlacement& placement, int dpi, RenderFlags flags)
{
    core::IDocumentBackend& backend = product.root->services().backend;
    ui::DocumentWindow* document = product.document();
    const core::PageTree& engine = *backend.pages(document->handle());
    const core::PageTree& model = document->journal()->document().pages();
    const core::Page* shown = model.at(page);
    REQUIRE(shown != nullptr);
    const core::PixelRect device = core::toPixels(placement.placed, dpi);
    const core::PdfSize size = shown->displaySize();
    core::render::Resolution resolution;
    resolution.dpi = 72.0 * device.width / (core::swapsAxes(placement.turn) ? size.height : size.width);
    core::render::RenderRequest request;
    request.document = document->handle();
    request.pageIndex = page;
    request.deviceScale = resolution.rasterScale();
    request.viewRotation = placement.turn;
    request.revision = core::Revision::initial();
    request.flags = flags;
    const int delta = (((static_cast<int>(model.rotation(page)) - static_cast<int>(engine.rotation(page))) % 360) + 360) % 360;
    request.pageRotationDelta = core::rotateBy(core::PageRotation::None, delta / 90);
    request.hiddenLayers = product.root->services().renderScheduler.layerView(document->handle());
    request.tile = core::render::TileGrid::pageBounds(*shown, resolution, placement.turn);
    auto raster = backend.rasterizer(document->handle())->raster(request);
    REQUIRE(raster);
    return imageOf(raster.value());
}

struct Box {
    int left = std::numeric_limits<int>::max();
    int top = std::numeric_limits<int>::max();
    int right = -1;
    int bottom = -1;
    bool empty() const { return right < left; }
};

// The box of INK -- any channel darker than `threshold` -- of `image` inside `within`, offset by `at`.
Box inkOf(const QImage& image, const QRect& within, QPoint at = {}, int threshold = 192)
{
    Box out;
    const QRect r = within.intersected(image.rect());
    for (int y = r.top(); y <= r.bottom(); ++y) {
        const auto* row = reinterpret_cast<const QRgb*>(image.constScanLine(y));
        for (int x = r.left(); x <= r.right(); ++x) {
            const QRgb p = row[x];
            if (std::min({qRed(p), qGreen(p), qBlue(p)}) < threshold) {
                out.left = std::min(out.left, x + at.x());
                out.top = std::min(out.top, y + at.y());
                out.right = std::max(out.right, x + at.x());
                out.bottom = std::max(out.bottom, y + at.y());
            }
        }
    }
    return out;
}

// Pixels of `printed` inside `clip` differing from `expected` drawn at `at` by more than `levels` in any channel.
long long differing(const QImage& printed, const QImage& expected, QPoint at, const QRect& clip, int levels, long long* compared = nullptr)
{
    long long n = 0, seen = 0;
    const QRect r = clip.intersected(printed.rect()).intersected(QRect(at, expected.size()));
    for (int y = r.top(); y <= r.bottom(); ++y)
        for (int x = r.left(); x <= r.right(); ++x) {
            const QRgb a = printed.pixel(x, y), b = expected.pixel(x - at.x(), y - at.y());
            ++seen;
            if (std::abs(qRed(a) - qRed(b)) > levels || std::abs(qGreen(a) - qGreen(b)) > levels || std::abs(qBlue(a) - qBlue(b)) > levels) ++n;
        }
    if (compared) *compared = seen;
    return n;
}

double meanDifference(const QImage& printed, const QImage& expected, QPoint at, const QRect& clip)
{
    double sum = 0.0;
    long long seen = 0;
    const QRect r = clip.intersected(printed.rect()).intersected(QRect(at, expected.size()));
    for (int y = r.top(); y <= r.bottom(); ++y)
        for (int x = r.left(); x <= r.right(); ++x) {
            const QRgb a = printed.pixel(x, y), b = expected.pixel(x - at.x(), y - at.y());
            sum += std::abs(qRed(a) - qRed(b)) + std::abs(qGreen(a) - qGreen(b)) + std::abs(qBlue(a) - qBlue(b));
            ++seen;
        }
    return seen > 0 ? sum / seen : 1e9;
}

QRect rectOf(const core::PixelRect& r) { return QRect(r.x, r.y, r.width, r.height); }

// GUIDE §3.9: every placement of every side -- its ink within one pixel of where the plan puts it and, where `identify`,
// the page it shows the planned one of the document's pages.
void checkSheets(Product& product, const core::PrintPlan& plan, const QString& path, bool identify, RenderFlags flags)
{
    const std::vector<QImage> sheets = sheetsOf(path, plan.dpi);
    REQUIRE(sheets.size() == plan.sides.size());
    const int pageCount = product.document()->journal()->document().pages().count();
    for (std::size_t s = 0; s < plan.sides.size(); ++s) {
        const QImage& sheet = sheets[s];
        const core::PixelRect whole = core::toPixels(core::SheetRect{0, 0, plan.sheet.width, plan.sheet.height}, plan.dpi);
        CHECK(sheet.width() == whole.width);
        CHECK(sheet.height() == whole.height);
        if (plan.sides[s].placements.empty()) {
            CHECK(inkOf(sheet, sheet.rect()).empty());   // an empty back is empty
            continue;
        }
        for (const core::PrintPlacement& placement : plan.sides[s].placements) {
            INFO("side " << s << " page " << placement.page + 1 << " turn " << static_cast<int>(placement.turn));
            const core::PixelRect device = core::toPixels(placement.placed, plan.dpi);
            const QRect clip = rectOf(core::toPixels(placement.clip, plan.dpi));
            const QImage expected = pageAsPlaced(product, placement.page, placement, plan.dpi, flags);
            const QPoint at(device.x, device.y);
            const Box want = inkOf(expected, QRect(clip.topLeft() - at, clip.size()), at);
            const Box got = inkOf(sheet, clip);
            REQUIRE_FALSE(want.empty());
            REQUIRE_FALSE(got.empty());
            INFO("ink planned " << want.left << ", " << want.top << " to " << want.right << ", " << want.bottom << "; printed " << got.left
                                << ", " << got.top << " to " << got.right << ", " << got.bottom);
            CHECK(std::abs(got.left - want.left) <= 1);
            CHECK(std::abs(got.top - want.top) <= 1);
            CHECK(std::abs(got.right - want.right) <= 1);
            CHECK(std::abs(got.bottom - want.bottom) <= 1);
            if (!identify) continue;
            // WHICH PAGE: the planned one differs least of every page drawn into that place -- and the planned page turned
            // the other way differs more, so a back printed upright where it should be turned is caught.
            const double planned = meanDifference(sheet, expected, at, clip);
            for (int other = 0; other < pageCount; ++other) {
                if (other == placement.page) continue;
                const double elsewhere = meanDifference(sheet, pageAsPlaced(product, other, placement, plan.dpi, flags), at, clip);
                INFO("against page " << other + 1 << ": " << planned << " vs " << elsewhere);
                CHECK(planned < elsewhere);
            }
            core::PrintPlacement turned = placement;
            turned.turn = core::rotateBy(placement.turn, 2);
            CHECK(planned < meanDifference(sheet, pageAsPlaced(product, placement.page, turned, plan.dpi, flags), at, clip));
        }
    }
}

std::vector<std::vector<int>> numbers(const core::PrintPlan& plan)
{
    std::vector<std::vector<int>> out;
    for (const core::PrintSide& side : plan.sides) {
        std::vector<int> pages;
        for (const core::PrintPlacement& placement : side.placements) pages.push_back(placement.page + 1);
        out.push_back(pages);
    }
    return out;
}

} // namespace

TEST_CASE("print through the window: each page's ink and identity where the plan puts it, the document unchanged",
          "[printproduct][A-77]")
{
    Answer reset;
    Product product;
    product.open("assembly/odd-count-17.pdf");
    const std::string before = digestOf(product.openedPath);
    const RenderFlags flags = ui::PagePrinter::flagsFor(true, false);
    struct Row {
        const char* name;
        core::PrintSpec spec;
    };
    std::vector<Row> rows;
    {
        core::PrintSpec all;
        rows.push_back({"every page fitted", all});
        core::PrintSpec range;
        range.pages = core::PrintPageSet::Range;
        range.range = QStringLiteral("2-4");
        range.duplex = core::DuplexFlip::LongEdge;
        range.copies = 2;
        rows.push_back({"pages 2 to 4 two-sided, two collated copies", range});
        core::PrintSpec odd;
        odd.parity = core::PageParity::Odd;
        odd.reversed = true;
        rows.push_back({"odd pages reversed", odd});
        core::PrintSpec actual;
        actual.scaling = core::PrintScaling::ActualSize;
        actual.centre = false;
        actual.pages = core::PrintPageSet::Range;
        actual.range = QStringLiteral("5");
        rows.push_back({"actual size at the top left", actual});
        core::PrintSpec half;
        half.scaling = core::PrintScaling::Percent;
        half.percent = 50.0;
        half.pages = core::PrintPageSet::Range;
        half.range = QStringLiteral("9-10");
        rows.push_back({"50 per cent", half});
        core::PrintSpec landscape;
        landscape.orientation = core::SheetOrientation::Landscape;
        landscape.pages = core::PrintPageSet::Range;
        landscape.range = QStringLiteral("17");
        rows.push_back({"a landscape sheet", landscape});
    }
    int n = 0;
    for (const Row& row : rows) {
        INFO(row.name);
        const QString file = QDir(product.scratch.path()).filePath(QStringLiteral("printed-%1.pdf").arg(++n));
        const core::PrintPlan plan = print(product, choiceInto(file, row.spec));
        checkSheets(product, plan, file, true, flags);
    }
    // The plan's sides for the second row, by hand: (2, 3), (4, empty), twice.
    {
        core::PrintSpec range = rows[1].spec;
        const QString file = QDir(product.scratch.path()).filePath(QStringLiteral("printed-again.pdf"));
        CHECK(numbers(print(product, choiceInto(file, range))) == std::vector<std::vector<int>>{{2}, {3}, {4}, {}, {2}, {3}, {4}, {}});
    }
    // THE DOCUMENT NOT CHANGED: its file, its undo, its dirty state -- and the status bar says where the sides went.
    CHECK(digestOf(product.openedPath) == before);
    CHECK_FALSE(product.document()->journal()->canUndo());
    CHECK_FALSE(product.document()->isDirty());
    CHECK(product.window->statusBar()->message()->text().contains(QDir::toNativeSeparators(QDir(product.scratch.path()).filePath(QStringLiteral("printed-again.pdf")))));
    // Never above 600 dpi, whatever is asked.
    core::Result<ui::PrintDialog::Offer> offer = product.window->printOffer(product.document());
    REQUIRE(offer);
    CHECK(ui::PrintDialog::planFor(choiceInto(QStringLiteral("x.pdf"), core::PrintSpec{}, 1200), offer.value()).value().dpi == 600);
}

TEST_CASE("print through the window: mixed sizes, a turned page and a page larger than the paper", "[printproduct][A-77]")
{
    Answer reset;
    Product product;
    product.open("ordinary/mixed-page-sizes.pdf");
    const RenderFlags flags = ui::PagePrinter::flagsFor(true, false);
    int n = 0;
    for (const core::PrintScaling scaling : {core::PrintScaling::Fit, core::PrintScaling::ShrinkOnly, core::PrintScaling::ActualSize}) {
        core::PrintSpec spec;
        spec.scaling = scaling;   // AUTO: the A4 landscape page turned onto the portrait sheet
        INFO(std::string(core::printScalingName(scaling)));
        const QString file = QDir(product.scratch.path()).filePath(QStringLiteral("mixed-%1.pdf").arg(++n));
        const core::PrintPlan plan = print(product, choiceInto(file, spec));
        bool turned = false;
        for (const core::PrintSide& side : plan.sides)
            for (const core::PrintPlacement& placement : side.placements) turned = turned || placement.turn == core::PageRotation::Clockwise270;
        CHECK(turned);
        checkSheets(product, plan, file, false, flags);
    }
}

TEST_CASE("print through the window: imposed at print time, the cells of Stage 7's tables by identity, no document made",
          "[printproduct][A-82]")
{
    Answer reset;
    Product product;
    product.open("assembly/odd-count-17.pdf");
    const int tabs = product.window->documentCount();
    const RenderFlags flags = ui::PagePrinter::flagsFor(true, false);
    using Sides = std::vector<std::vector<int>>;
    struct Row {
        const char* name;
        core::PrintLayout layout;
        int perSheet;
        core::DuplexFlip duplex;
        Sides sides;   // by hand, Stage 7 A-102's rule: 2-up and 4-up across; the booklet padded to 20, left binding
    };
    const std::vector<Row> rows{
        {"2-up", core::PrintLayout::NUp, 2, core::DuplexFlip::OneSided,
         {{1, 2}, {3, 4}, {5, 6}, {7, 8}, {9, 10}, {11, 12}, {13, 14}, {15, 16}, {17}}},
        {"4-up", core::PrintLayout::NUp, 4, core::DuplexFlip::OneSided, {{1, 2, 3, 4}, {5, 6, 7, 8}, {9, 10, 11, 12}, {13, 14, 15, 16}, {17}}},
        // Sheet s: front 20-2s | 2s+1, back 2s+2 | 19-2s -- the pages past 17 blank and placed nowhere.
        {"booklet", core::PrintLayout::Booklet, 2, core::DuplexFlip::ShortEdge,
         {{1}, {2}, {3}, {4, 17}, {16, 5}, {6, 15}, {14, 7}, {8, 13}, {12, 9}, {10, 11}}},
        // Long edge on a landscape sheet: every back half-turned, and the identity check holds it to that.
        {"booklet, long edge", core::PrintLayout::Booklet, 2, core::DuplexFlip::LongEdge,
         {{1}, {2}, {3}, {4, 17}, {16, 5}, {6, 15}, {14, 7}, {8, 13}, {12, 9}, {10, 11}}},
    };
    int n = 0;
    for (const Row& row : rows) {
        INFO(row.name);
        core::PrintSpec spec;
        spec.layout = row.layout;
        spec.imposition.perSheet = row.perSheet;
        spec.duplex = row.duplex;
        const QString file = QDir(product.scratch.path()).filePath(QStringLiteral("imposed-%1.pdf").arg(++n));
        const core::PrintPlan plan = print(product, choiceInto(file, spec));
        CHECK(numbers(plan) == row.sides);
        // THE TURN, from Stage 7's rule (`core/doc/Imposition.h`) and not from the plan, which `checkSheets` draws its
        // expectation from: a back is half-turned when (landscape and LONG edge) or (portrait and SHORT edge), nothing else.
        const bool turns = (plan.landscape && row.duplex == core::DuplexFlip::LongEdge) || (!plan.landscape && row.duplex == core::DuplexFlip::ShortEdge);
        for (const core::PrintSide& side : plan.sides)
            for (const core::PrintPlacement& placement : side.placements)
                CHECK(placement.turn == (side.back && turns ? core::PageRotation::Half : core::PageRotation::None));
        if (row.layout == core::PrintLayout::Booklet) CHECK(plan.landscape);
        checkSheets(product, plan, file, true, flags);
    }
    // No tab opened and no document made: the imposition is the printer's, not an assembly.
    CHECK(product.window->documentCount() == tabs);
}

TEST_CASE("print through the window: what is printed is what printing shows", "[printproduct][A-78]")
{
    Answer reset;
    // Each row: a file, the comments and grey chosen, and the page compared -- the printed sheet against the engine's own
    // raster drawn as for paper with the printer's flags, held to A-17's bars; and the CONTROL that the row means
    // something: the same page drawn as the SCREEN draws it, or with the other choice, differs from what was printed.
    struct Row {
        const char* name;
        const char* file;
        int page;
        bool comments;
        bool grey;
        RenderFlags control;   // a raster the printed page must NOT be
    };
    const std::vector<Row> rows{
        // Page 2 (`labels/assembly-layers.json`): a print-only group drawn and a screen-only one not (`/Usage /Print`), and
        // French, a group the file turns off. Page 1 has neither, and printed it equals the screen -- the control's first run.
        {"layers", "assembly/layers.pdf", 1, true, false, RenderFlags::Annotations | RenderFlags::FormFields},
        // Hidden, print-only, screen-only and no-view annotations, as printed ...
        {"comments as printed", "export/flatten-annots.pdf", 0, true, false, RenderFlags::FormFields | RenderFlags::Printing},
        // ... and none: the page alone.
        {"no comments", "export/flatten-annots.pdf", 0, false, false, RenderFlags::Annotations | RenderFlags::FormFields | RenderFlags::Printing},
        // Form fields printed with no comments, their values with them.
        {"fields without comments", "ordinary/forms-acroform.pdf", 0, false, false, RenderFlags::Printing},
        {"fields with comments", "export/flatten-fields.pdf", 0, true, false, RenderFlags::Printing},
        {"grey", "ordinary/image-dct-rgb.pdf", 0, true, true, RenderFlags::Annotations | RenderFlags::FormFields | RenderFlags::Printing},
    };
    for (const Row& row : rows) {
        INFO(row.name);
        Product product;
        product.open(row.file);
        core::PrintSpec spec;
        spec.pages = core::PrintPageSet::Range;
        spec.range = QString::number(row.page + 1);
        spec.orientation = core::SheetOrientation::Portrait;
        ui::PrintDialog::Choice choice = choiceInto(QDir(product.scratch.path()).filePath(QStringLiteral("content.pdf")), spec, 150);
        choice.comments = row.comments ? core::PrintComments::AsPrinted : core::PrintComments::None;
        choice.grey = row.grey;
        const core::PrintPlan plan = print(product, choice);
        REQUIRE(plan.sides.size() == 1);
        REQUIRE(plan.sides[0].placements.size() == 1);
        const core::PrintPlacement& placement = plan.sides[0].placements[0];
        // WHAT WAS SENT: the band images the printed file holds, read by the first-party reader, stacked in the order they
        // were drawn -- the PRINTER's pixels, not another engine's redrawing of them (see `bandsIn`).
        const QImage sent = bandsIn(choice.outputFile);
        const RenderFlags flags = ui::PagePrinter::flagsFor(row.comments, row.grey);
        const QImage expected = pageAsPlaced(product, row.page, placement, plan.dpi, flags);
        const core::PixelRect device = core::toPixels(placement.placed, plan.dpi);
        const QRect clip = rectOf(core::toPixels(placement.clip, plan.dpi));
        // One page, fitted inside the paper: what was sent is the page's tile cut to the clip, from its top left.
        REQUIRE(device.x >= 0);
        REQUIRE(device.y >= 0);
        CHECK(sent.width() == clip.width());
        CHECK(sent.height() == clip.height());
        long long compared = 0;
        const long long changed = differing(sent, expected, QPoint(0, 0), sent.rect(), 0, &compared);
        INFO(changed << " of " << compared << " pixels differ");
        CHECK(compared > 10000);
        CHECK(changed == 0);   // the guide's bar: 0 px against `RenderFlags::Printing`'s raster
        // THE CONTROL: what was sent is not the other choice's raster.
        const QImage other = pageAsPlaced(product, row.page, placement, plan.dpi, row.control);
        CHECK(differing(sent, other, QPoint(0, 0), sent.rect(), 8) > 100);
        if (row.grey) {
            long long coloured = 0;
            for (int y = 0; y < sent.height(); ++y)
                for (int x = 0; x < sent.width(); ++x) {
                    const QRgb p = sent.pixel(x, y);
                    if (qRed(p) != qGreen(p) || qGreen(p) != qBlue(p)) ++coloured;
                }
            CHECK(coloured == 0);
        }
        // The setting is the choice now.
        CHECK(product.root->services().settings.get(core::keys::commenting::printComments) == choice.comments);
    }
}

TEST_CASE("print through the window: the unsaved changes are on the sheet", "[printproduct][A-78]")
{
    Answer reset;
    Product product;
    product.open("assembly/odd-count-17.pdf");
    // An unsaved turn of page 2.
    core::CommandJournal& journal = *product.document()->journal();
    REQUIRE(journal.run(std::make_unique<core::RotatePageCommand>(1, 90)));
    product.settle();
    core::PrintSpec spec;
    spec.pages = core::PrintPageSet::Range;
    spec.range = QStringLiteral("2");
    spec.orientation = core::SheetOrientation::Portrait;
    const QString file = QDir(product.scratch.path()).filePath(QStringLiteral("turned.pdf"));
    const core::PrintPlan plan = print(product, choiceInto(file, spec));
    // The page shows landscape now, so it is fitted landscape onto the portrait sheet -- wider than tall.
    REQUIRE(plan.sides[0].placements.size() == 1);
    CHECK(plan.sides[0].placements[0].placed.width > plan.sides[0].placements[0].placed.height);
    checkSheets(product, plan, file, true, ui::PagePrinter::flagsFor(true, false));
    CHECK(journal.canUndo());   // the edit is still the person's, unsaved
}

TEST_CASE("print through the window: a file that forbids printing is refused by key, and nothing is written",
          "[printproduct][A-80]")
{
    Answer reset;
    Product product;
    product.open("encrypted/owner-empty-user.pdf");
    core::ActionRegistry& actions = product.root->services().actions;
    const QString file = QDir(product.scratch.path()).filePath(QStringLiteral("forbidden.pdf"));
    ui::MainWindow::setPrintAnswerForTesting(choiceInto(file, core::PrintSpec{}));
    CHECK(actions.isEnabled(core::ActionId::FilePrint));   // enabled: a press is told WHY (D8-25), not met with a grey button
    const core::Status refused = product.window->printDocument(product.document());
    REQUIRE_FALSE(refused);
    CHECK(refused.error().messageKey == QLatin1String("error.print.forbidden"));
    CHECK_FALSE(product.window->isPrinting());
    CHECK_FALSE(QFileInfo::exists(file));
    CHECK(product.window->statusBar()->message()->text()
          == ui::catalog::translate(ui::catalog::key::PrintingRefused).arg(ui::catalog::translateError(QStringLiteral("error.print.forbidden"), QString())));
    // Stage 8 guide I-37 (A-139): and in the red banner at the top, the same words.
    CHECK(product.window->messageBar()->textFor(ui::MessageBar::Kind::CopyFailed) == product.window->statusBar()->message()->text());
}
