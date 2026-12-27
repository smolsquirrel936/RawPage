// tst_rasterbands -- a page drawn in PIECES against the same page drawn WHOLE, by the real engine through the shipped
// scheduler and adapter: an export's bands (Stage 8 T2, D8-20, guide case A-17), and the viewer's tiles (guide I-11, A-120).
//
// -----------------------------------------------------------------------------------------------------------------
// WHAT "THE SAME" MEANS HERE, AND WHY IT IS NOT ZERO
// -----------------------------------------------------------------------------------------------------------------
// The guide asked for 0 differing pixels and the engine does not give it: it clips a path to the region it draws
// before it fills it, and the clipped edge's coverage rounds differently -- a level or two on some anti-aliased pixels.
// And it places a glyph by rounding half a pixel AWAY FROM ZERO, so one lying exactly on a half is a pixel higher or
// lower in a band that begins below its origin. Both measured over the corpus before the bars were written
// (2026-12-04); no margin of a few rows removes either, only a page drawn whole. So two bars:
//
//   * AT A SEAM -- a band's first and last row, a tile's first and last row and column, where a person would see a line --
//     no pixel is more than 8 levels from the whole page's. 8 is the golden suite's own tolerance (D2-13). An upright page
//     only: turned by the request, a line of text runs down the page, its glyphs start a band anywhere, and one on a half
//     pixel is cut a pixel out of step -- in 17 of the 1,206 turned pages at 300 and 600 dpi. A tile has seams both ways,
//     so this is asked of the bands.
//   * ANYWHERE, at most 1 pixel in 10,000 is, and 1 in 5,000 of a turned page's: a tenth and a fifth of what the golden
//     suite allows.
//
// WHY A PIECE AND A WHOLE AGREE AT ALL is `PdfiumRasterizer`'s margin: one pixel, and a tiling pattern's cell where a page
// has one. The controls draw the same pieces without it. WHAT THIS DOES NOT COVER (convention 19): a page inserted since the
// document was opened, and an encrypted one, whose patterns nobody reads (`pdf/render/PatternCells.h`).

#include <catch2/catch_test_macros.hpp>

#include "app/BackendRasterizer.h"
#include "core/backend.h"
#include "core/doc/Page.h"
#include "core/doc/PageTree.h"
#include "core/render/PageRasterJob.h"
#include "core/render/RenderScheduler.h"
#include "core/render/TileGrid.h"
#include "pdf/BackendFactory.h"
#include "pdf/render/PdfiumDocument.h"
#include "pdf/render/PdfiumRasterizer.h"
#include "tests/unit/TinyPdf.h"

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <map>
#include <optional>
#include <thread>
#include <vector>

using namespace rawpage;
using namespace rawpage::core::render;

namespace {

constexpr int kTolerance = 8;

struct Case {
    QString file;
    QString password;
    std::vector<int> pages;
};

std::vector<Case> goldenPages()
{
    QFile file(QStringLiteral(RAWPAGE_GOLDEN_MANIFEST));
    if (!file.open(QIODevice::ReadOnly)) return {};
    std::vector<Case> out;
    for (const QJsonValue& value : QJsonDocument::fromJson(file.readAll()).object().value(QLatin1String("cases")).toArray()) {
        const QJsonObject row = value.toObject();
        Case one{row.value(QLatin1String("file")).toString(), row.value(QLatin1String("password")).toString(), {}};
        for (const QJsonValue& page : row.value(QLatin1String("pages")).toArray()) one.pages.push_back(page.toInt());
        out.push_back(std::move(one));
    }
    return out;
}

struct Opened {
    explicit Opened(core::IDocumentBackend& backend, const Case& one) : backend_(backend)
    {
        const QString password = one.password;
        const auto result = backend.open(QDir(QStringLiteral(RAWPAGE_CORPUS_DIR)).filePath(one.file),
                                         [password](int attempt) -> std::optional<QString> {
                                             return attempt > 1 || password.isEmpty() ? std::nullopt : std::optional<QString>(password);
                                         });
        if (result) handle = result.value();
    }
    ~Opened()
    {
        if (handle.isValid()) backend_.close(handle);
    }
    core::DocumentHandle handle;

private:
    core::IDocumentBackend& backend_;
};

RenderRequest wholePage(core::IDocumentBackend& backend, core::DocumentHandle document, int page, double dpi, core::PageRotation turned)
{
    RenderRequest request;
    const core::Page* info = backend.pages(document)->at(page);
    if (info == nullptr) return request;
    Resolution resolution;
    resolution.dpi = dpi;
    request.document = document;
    request.pageIndex = page;
    request.deviceScale = resolution.rasterScale();
    request.tile = TileGrid::pageBounds(*info, resolution, turned);
    request.viewRotation = turned;
    request.revision = core::Revision::initial();
    request.flags = RenderFlags::Annotations;
    return request;
}

// The page assembled from what the job hands over. Null pixels when it did not end well.
core::RasterImage assemble(RenderScheduler& scheduler, const RenderRequest& page, const PageRasterJob::Options& options, int* bandRows)
{
    core::RasterImage out;
    out.width = page.tile.width;
    out.height = page.tile.height;
    out.bytesPerLine = page.tile.width * 4;
    out.pixels = QByteArray(static_cast<qsizetype>(out.bytesPerLine) * out.height, '\0');
    *bandRows = PageRasterJob::bandRows(page.tile.width, options);
    std::optional<core::Status> ended;
    PageRasterJob job(scheduler);
    const core::Status started = job.start(
        page, options,
        [&out](const core::RasterImage& rows, int firstRow) -> core::Status {
            for (int y = 0; y < rows.height; ++y) {
                std::memcpy(out.pixels.data() + static_cast<qsizetype>(firstRow + y) * out.bytesPerLine,
                            rows.pixels.constData() + static_cast<qsizetype>(y) * rows.bytesPerLine, static_cast<std::size_t>(out.bytesPerLine));
            }
            return core::Status{};
        },
        [&ended](const core::Status& status) { ended = status; });
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::minutes(2);
    while (started && !ended && std::chrono::steady_clock::now() < deadline) {
        scheduler.deliverReady();
        std::this_thread::yield();
    }
    if (!ended || !*ended) out.pixels.clear();
    return out;
}

struct Difference {
    long long pixels = 0;        // differing at all
    long long over = 0;          // by more than the tolerance
    long long overAtSeam = 0;    // ... on a band's first or last row
    int most = 0;
};

Difference compare(const core::RasterImage& whole, const core::RasterImage& bands, int bandRows)
{
    Difference out;
    for (int y = 0; y < whole.height; ++y) {
        const char* a = whole.pixels.constData() + static_cast<qsizetype>(y) * whole.bytesPerLine;
        const char* b = bands.pixels.constData() + static_cast<qsizetype>(y) * bands.bytesPerLine;
        if (std::memcmp(a, b, static_cast<std::size_t>(whole.width) * 4) == 0) continue;
        const bool seam = (y % bandRows == 0 && y > 0) || (y % bandRows == bandRows - 1 && y + 1 < whole.height);
        for (int x = 0; x < whole.width * 4; x += 4) {
            if (std::memcmp(a + x, b + x, 4) == 0) continue;
            int levels = 0;
            for (int c = 0; c < 3; ++c) {
                levels = std::max(levels, std::abs(static_cast<int>(static_cast<unsigned char>(a[x + c]))
                                                   - static_cast<int>(static_cast<unsigned char>(b[x + c]))));
            }
            ++out.pixels;
            out.most = std::max(out.most, levels);
            if (levels > kTolerance) {
                ++out.over;
                if (seam) ++out.overAtSeam;
            }
        }
    }
    return out;
}

long long allowedOver(const core::RasterImage& page, core::PageRotation turned)
{
    return static_cast<long long>(page.width) * page.height / (turned == core::PageRotation::None ? 10'000 : 5'000);
}

// Every golden page at `dpi`, turned `turned`. Where the page is too large to draw whole, at 144.
void everyPage(double dpi, core::PageRotation turned)
{
    const auto backend = pdf::createBackend();
    REQUIRE(backend != nullptr);
    RenderScheduler scheduler([&backend]() -> std::unique_ptr<core::IPageRasterizer> { return std::make_unique<app::BackendRasterizer>(*backend); },
                              nullptr);
    const std::vector<Case> cases = goldenPages();
    REQUIRE(cases.size() > 100);
    int pages = 0, exact = 0, lowered = 0, most = 0;
    int seamsOver = 0;
    long long mostOver = 0;
    QString worst;
    for (const Case& one : cases) {
        const Opened opened(*backend, one);
        INFO(one.file.toStdString());
        REQUIRE(opened.handle.isValid());
        for (const int page : one.pages) {
            INFO("page " << page + 1);
            RenderRequest request = wholePage(*backend, opened.handle, page, dpi, turned);
            if (static_cast<double>(request.tile.width) * request.tile.height > 200e6) {
                request = wholePage(*backend, opened.handle, page, 144.0, turned);
                ++lowered;
            }
            REQUIRE(request.isValid());
            const auto whole = backend->rasterizer(opened.handle)->raster(request);
            REQUIRE(whole);
            PageRasterJob::Options options;
            int bandRows = 0;
            const core::RasterImage bands = assemble(scheduler, request, options, &bandRows);
            REQUIRE(bands.isValid());
            const Difference difference = compare(whole.value(), bands, bandRows);
            INFO(request.tile.width << " x " << request.tile.height << " in bands of " << bandRows << " rows: " << difference.pixels
                                    << " pixels differ, " << difference.over << " by more than " << kTolerance << " levels, most " << difference.most);
            if (turned == core::PageRotation::None) CHECK(difference.overAtSeam == 0);
            CHECK(difference.over <= allowedOver(whole.value(), turned));
            if (difference.overAtSeam > 0) ++seamsOver;
            ++pages;
            if (difference.pixels == 0) ++exact;
            most = std::max(most, difference.most);
            if (difference.over > mostOver) {
                mostOver = difference.over;
                worst = QStringLiteral("%1, page %2").arg(one.file).arg(page + 1);
            }
        }
    }
    CHECK(pages == 230);   // 201 until Stage 8 guide I-57 added `export/paper.pdf`'s three pages; 204 until Stage 9 T1's
                           // twenty-five form fixtures, twenty-six golden pages
    WARN(pages << " pages at " << dpi << " dpi (" << lowered << " too large, at 144), turned " << static_cast<int>(turned) << ": " << exact
               << " exact, at most " << mostOver << " pixels of a page over " << kTolerance << " levels (" << worst.toStdString() << "), the most "
               << most << "; " << seamsOver << " with one at a seam");
}

} // namespace

TEST_CASE("raster bands make the page: every golden page at 144 dpi", "[render][rasterbands][A-17]")
{
    for (const core::PageRotation turned :
         {core::PageRotation::None, core::PageRotation::Clockwise90, core::PageRotation::Half, core::PageRotation::Clockwise270})
        everyPage(144.0, turned);
}

TEST_CASE("raster bands make the page: every golden page at 300 dpi", "[render][rasterbands][A-17]")
{
    everyPage(300.0, core::PageRotation::None);
}

TEST_CASE("raster bands make the page: every golden page at 600 dpi", "[render][rasterbands][A-17]")
{
    everyPage(600.0, core::PageRotation::None);
}

// THE REST OF A-17's GRID, by hand: six more passes whose seams are the same arithmetic over turned pages.
TEST_CASE("raster bands make the page: turned at 300 and 600 dpi", "[.][rasterbands-turned][A-17]")
{
    for (const double dpi : {300.0, 600.0}) {
        for (const core::PageRotation turned : {core::PageRotation::Clockwise90, core::PageRotation::Half, core::PageRotation::Clockwise270})
            everyPage(dpi, turned);
    }
}

namespace {

// The page as the viewer holds it: its tiles (`TileGrid`'s size, or `size`), each asked for by itself. `differing` is
// against the page drawn whole; a seam is a tile's first or last row or column, but where it is the page's own edge.
Difference tilesAgainstWhole(core::IPageRasterizer& rasterizer, const RenderRequest& page, int size = TileGrid().config().tileSize)
{
    const auto whole = rasterizer.raster(page);
    REQUIRE(whole);
    const core::RasterImage& image = whole.value();
    Difference out;
    for (int y = 0; y < page.tile.height; y += size) {
        for (int x = 0; x < page.tile.width; x += size) {
            RenderRequest request = page;
            request.tile = TileRect{x, y, std::min(size, page.tile.width - x), std::min(size, page.tile.height - y)};
            const auto tile = rasterizer.raster(request);
            REQUIRE(tile);
            REQUIRE(tile.value().width == request.tile.width);
            REQUIRE(tile.value().height == request.tile.height);
            REQUIRE(tile.value().isValid());
            for (int row = 0; row < request.tile.height; ++row) {
                const char* a = image.pixels.constData() + static_cast<qsizetype>(y + row) * image.bytesPerLine + static_cast<qsizetype>(x) * 4;
                const char* b = tile.value().pixels.constData() + static_cast<qsizetype>(row) * tile.value().bytesPerLine;
                if (std::memcmp(a, b, static_cast<std::size_t>(request.tile.width) * 4) == 0) continue;
                for (int column = 0; column < request.tile.width; ++column) {
                    int levels = 0;
                    for (int c = 0; c < 3; ++c)
                        levels = std::max(levels, std::abs(static_cast<int>(static_cast<unsigned char>(a[column * 4 + c])) - static_cast<int>(static_cast<unsigned char>(b[column * 4 + c]))));
                    if (levels == 0) continue;
                    ++out.pixels;
                    out.most = std::max(out.most, levels);
                    if (levels <= kTolerance) continue;
                    ++out.over;
                    if ((row == 0 && y > 0) || (column == 0 && x > 0) || (row + 1 == size && y + size < page.tile.height) || (column + 1 == size && x + size < page.tile.width))
                        ++out.overAtSeam;
                }
            }
        }
    }
    return out;
}

} // namespace

TEST_CASE("viewer tiles make the page: every golden page at the viewer's own resolutions", "[render][rasterbands][A-120][S8-I-11]")
{
    for (const double dpi : {144.0, 288.0}) {
        int pages = 0, exact = 0, seams = 0, most = 0;
        long long mostOver = 0, over = 0;
        QString worst;
        for (const Case& one : goldenPages()) {
            auto document = pdf::render::PdfiumDocument::open(QDir(QStringLiteral(RAWPAGE_CORPUS_DIR)).filePath(one.file), [&one](int attempt) -> std::optional<QString> {
                return attempt > 1 || one.password.isEmpty() ? std::nullopt : std::optional<QString>(one.password);
            });
            INFO(one.file.toStdString());
            REQUIRE(document);
            pdf::render::PdfiumRasterizer rasterizer(*document.value());
            for (const int page : one.pages) {
                INFO("page " << page + 1 << " at " << dpi);
                Resolution resolution;
                resolution.dpi = dpi;
                RenderRequest request;
                request.document = core::DocumentHandle{1};
                request.pageIndex = page;
                request.deviceScale = resolution.rasterScale();
                request.revision = core::Revision::initial();
                request.flags = RenderFlags::Annotations;
                request.tile = TileGrid::pageBounds(*document.value()->pages().at(page), resolution, core::PageRotation::None);
                const Difference difference = tilesAgainstWhole(rasterizer, request);
                INFO(difference.pixels << " pixels differ, " << difference.over << " by more than " << kTolerance << " levels, " << difference.overAtSeam << " of them at a seam, most " << difference.most);
                CHECK(difference.over <= static_cast<long long>(request.tile.width) * request.tile.height / 10'000);
                ++pages;
                exact += difference.pixels == 0 ? 1 : 0;
                seams += difference.overAtSeam > 0 ? 1 : 0;
                most = std::max(most, difference.most);
                over += difference.over;
                if (difference.over > mostOver) {
                    mostOver = difference.over;
                    worst = QStringLiteral("%1, page %2").arg(one.file).arg(page + 1);
                }
            }
        }
        CHECK(pages == 230);   // 201 until Stage 8 guide I-57's `export/paper.pdf`; 204 until Stage 9 T1's form fixtures
        WARN(pages << " pages at " << dpi << " dpi: " << exact << " exact, " << over << " pixels over " << kTolerance << " levels in all and at most " << mostOver << " of a page ("
                   << worst.toStdString() << "), the most " << most << "; " << seams << " with one at a seam");
    }
}

TEST_CASE("a region is drawn with a margin: what each part of it is for", "[render][rasterbands][A-17][A-120]")
{
    // The controls (convention 7): the same pieces from a rasterizer that draws what it is asked and nothing round it.
    const auto tiles = [](const QString& file, double dpi, bool seamless) {
        auto document = pdf::render::PdfiumDocument::open(QDir(QStringLiteral(RAWPAGE_CORPUS_DIR)).filePath(file), nullptr);
        REQUIRE(document);
        pdf::render::PdfiumRasterizer rasterizer(*document.value(), seamless);
        Resolution resolution;
        resolution.dpi = dpi;
        RenderRequest request;
        request.document = core::DocumentHandle{1};
        request.deviceScale = resolution.rasterScale();
        request.revision = core::Revision::initial();
        request.flags = RenderFlags::Annotations;
        request.tile = TileGrid::pageBounds(*document.value()->pages().at(0), resolution, core::PageRotation::None);
        return tilesAgainstWhole(rasterizer, request);
    };
    // A LETTER'S WIDTH: without it one that begins left of a tile stands a pixel off in it.
    CHECK(tiles(QStringLiteral("ordinary/text-a4.pdf"), 288.0, false).over > 10'000);
    CHECK(tiles(QStringLiteral("ordinary/text-a4.pdf"), 288.0, true).over < 200);
    // ONE PIXEL: without it an enlarged picture has a line at each tile's edge.
    CHECK(tiles(QStringLiteral("ordinary/image-dct-rgb.pdf"), 288.0, false).overAtSeam > 0);
    CHECK(tiles(QStringLiteral("ordinary/image-dct-rgb.pdf"), 288.0, true).overAtSeam == 0);
    // A PATTERN'S CELL: without it the pattern is out of step from tile to tile.
    CHECK(tiles(QStringLiteral("ordinary/tiling-pattern.pdf"), 288.0, false).over > 10'000);
    CHECK(tiles(QStringLiteral("ordinary/tiling-pattern.pdf"), 288.0, true).over < 100);
}

TEST_CASE("a long thin pattern cell turned on its side has its margin turned with it", "[render][rasterbands][A-120][S8-I-11]")
{
    // 57.3 points by 5.7 -- no whole number of pixels, or the two layouts would be one -- painted over a rectangle whose edges stand inside tiles: what a tile holds of it is thinner than the
    // cell is long, along whichever axis the page has turned the cell to.
    const std::string cell = "0.5 w 0 0 m 57.3 5.7 l S 0.8 0.2 0.1 rg 4 1 9 2 re f 0.1 0.3 0.8 rg 33 2 14 2 re f\n";
    const std::string content = "/Pattern cs /P scn 30 30 m 290 30 l 290 290 l 30 290 l h f\n";
    for (const int rotate : {0, 90}) {
        tests::TinyPdf pdf;
        const int catalog = pdf.reserve(), pages = pdf.reserve(), page = pdf.reserve();
        const auto stream = [&pdf](const std::string& dictionary, const std::string& data) {
            return pdf.add("<< " + dictionary + " /Length " + std::to_string(data.size()) + " >>\nstream\n" + data + "\nendstream");
        };
        const int pattern = stream("/PatternType 1 /PaintType 1 /TilingType 1 /BBox [ 0 0 57.3 5.7 ] /XStep 57.3 /YStep 5.7 /Resources << >>", cell);
        const int contents = stream("", content);
        pdf.set(catalog, "<< /Type /Catalog /Pages " + std::to_string(pages) + " 0 R >>");
        pdf.set(pages, "<< /Type /Pages /Kids [ " + std::to_string(page) + " 0 R ] /Count 1 >>");
        pdf.set(page, "<< /Type /Page /Parent " + std::to_string(pages) + " 0 R /MediaBox [ 0 0 320.7 320.7 ] /Rotate " + std::to_string(rotate) + " /Contents "
                          + std::to_string(contents) + " 0 R /Resources << /Pattern << /P " + std::to_string(pattern) + " 0 R >> >> >>");
        auto document = pdf::render::PdfiumDocument::openBytes(QByteArray::fromStdString(pdf.bytes(catalog)), QStringLiteral("cell.pdf"), nullptr);
        REQUIRE(document);
        for (const core::PageRotation turned : {core::PageRotation::None, core::PageRotation::Clockwise90}) {
            Resolution resolution;
            resolution.dpi = 288.0;
            RenderRequest request;
            request.document = core::DocumentHandle{1};
            request.deviceScale = resolution.rasterScale();
            request.viewRotation = turned;
            request.revision = core::Revision::initial();
            request.flags = RenderFlags::Annotations;
            request.tile = TileGrid::pageBounds(*document.value()->pages().at(0), resolution, turned);
            pdf::render::PdfiumRasterizer rasterizer(*document.value()), bare(*document.value(), false);
            const Difference with = tilesAgainstWhole(rasterizer, request), without = tilesAgainstWhole(bare, request);
            INFO("/Rotate " << rotate << ", turned " << static_cast<int>(turned) << ": " << with.over << " with, " << without.over << " without");
            CHECK(with.over < 200);
            CHECK(without.over > 2000);
        }
    }
}

TEST_CASE("viewer tiles of a patterned page agree however it is turned", "[render][rasterbands][A-120][S8-I-11]")
{
    // A cell of 60 by 40 points: turned a quarter it is as tall as it was wide, and the margin with it.
    auto document = pdf::render::PdfiumDocument::open(QDir(QStringLiteral(RAWPAGE_CORPUS_DIR)).filePath(QStringLiteral("export/fonts-unused.pdf")), nullptr);
    REQUIRE(document);
    CHECK(document.value()->patternCell(0).width == 60.0);
    CHECK(document.value()->patternCell(0).height == 40.0);
    CHECK(document.value()->patternCell(4).width == 0.0);    // the page with the form, which has no pattern
    CHECK(document.value()->patternCell(-1).width == 0.0);
    CHECK(document.value()->patternCell(99).width == 0.0);
    for (const core::PageRotation turned : {core::PageRotation::None, core::PageRotation::Clockwise90, core::PageRotation::Half, core::PageRotation::Clockwise270}) {
        Resolution resolution;
        resolution.dpi = 288.0;
        RenderRequest request;
        request.document = core::DocumentHandle{1};
        request.deviceScale = resolution.rasterScale();
        request.viewRotation = turned;
        request.revision = core::Revision::initial();
        request.flags = RenderFlags::Annotations;
        request.tile = TileGrid::pageBounds(*document.value()->pages().at(0), resolution, turned);
        pdf::render::PdfiumRasterizer rasterizer(*document.value());
        pdf::render::PdfiumRasterizer bare(*document.value(), false);
        // THE CONTROL CUTS AT 256 PIXELS, and the margin is asked to hold there too: at the viewer's 512 (since
        // 2026-12-05) this page's tiles turned a quarter agree with the page without any margin, so a control at that
        // size proves nothing about it (convention 7).
        const Difference with = tilesAgainstWhole(rasterizer, request), withFine = tilesAgainstWhole(rasterizer, request, 256),
                         without = tilesAgainstWhole(bare, request, 256);
        INFO("turned " << static_cast<int>(turned) << ": " << with.over << " with, " << withFine.over << " with at 256, " << without.over << " without at 256");
        CHECK(with.over < 100);
        CHECK(withFine.over < 100);
        CHECK(without.over > 500);
    }
}
