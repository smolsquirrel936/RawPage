// tst_exportengine -- Stage 8 T12 (`Stage8-SaveExport-Plan.md` §6, D8-20, D8-22, D8-23, D8-25): pictures out through the
// real engine, the shipped scheduler and the shipped encoders. Guide cases A-70 (the files `render.export.readback` hands
// to Pillow), A-71, A-72's engine half, A-73, A-74 and A-75 (`Stage8-SaveExport-Testing-Guide.md` §5.14).
//
// THE ORACLE for a page's picture is THE SAME PAGE DRAWN WHOLE by the same rasterizer, read back out of the file by a
// reader written here (BMP) or by libtiff. Not pixel for pixel: an export is drawn in BANDS (D8-20) and a band's clipped
// edges round a level or two from the whole page's -- guide A-17 measured it over the golden pages and set two bars,
// which these cases keep: no pixel past 8 levels at a band's seam, and at most 1 in 10,000 anywhere. That a page is the
// page it names is the same comparison against the OTHER pages, every one of which it must fail (rule 7).
//
// WHAT IT DOES NOT COVER (convention 19): the files read by a program other than ours -- Pillow reads A-70's set in
// `render.export.readback` -- and the dialog and the window, `ui.` and `ui.composition.`'s. A-75's live heap is sampled
// every 100 ms from a thread of the case's own, so a peak shorter than that can be missed.

#include <catch2/catch_test_macros.hpp>

#include "app/BackendRasterizer.h"
#include "core/WorkerThread.h"
#include "core/backend.h"
#include "core/doc/Page.h"
#include "core/doc/PageTree.h"
#include "core/doc/Permissions.h"
#include "core/export/ExportPlan.h"
#include "core/export/ExportRunner.h"
#include "core/render/DpiPolicy.h"
#include "core/render/RenderScheduler.h"
#include "core/render/TileGrid.h"
#include "pdf/BackendFactory.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>
#include <QThread>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstring>
#include <map>
#include <optional>
#include <thread>
#include <vector>

#include "tests/bench/HeapCensus.h"

#include <tiffio.h>

using namespace rawpage;
using core::render::RenderScheduler;

namespace {

QString corpus(const char* relative) { return QDir(QStringLiteral(RAWPAGE_CORPUS_DIR)).filePath(QLatin1String(relative)); }

struct Engine {
    std::unique_ptr<core::IDocumentBackend> backend = pdf::createBackend();
    RenderScheduler scheduler{[this]() -> std::unique_ptr<core::IPageRasterizer> { return std::make_unique<app::BackendRasterizer>(*backend); },
                              nullptr};
};

struct Opened {
    Opened(core::IDocumentBackend& backend, const QString& path, const QString& password = {}) : backend_(backend)
    {
        const auto result = backend.open(path, [password](int attempt) -> std::optional<QString> {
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

// A run to its end, the scheduler pumped as the UI thread pumps it. `onPage` is called after each page.
core::PictureOutcome exportPictures(Engine& engine, core::ExportRunner& runner, core::DocumentHandle document, const core::PageTree& model,
                                    core::PictureRequest request, const std::function<void(int)>& onPage = {})
{
    std::optional<core::PictureOutcome> outcome;
    const core::Status started = runner.start(
        document, model, core::Revision::initial(), std::move(request),
        [&onPage](int done, int) {
            if (onPage) onPage(done);
        },
        [&outcome](core::PictureOutcome done) { outcome = std::move(done); });
    if (!started) {
        core::PictureOutcome refused;
        refused.failed = started.error();
        return refused;
    }
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::minutes(20);
    while (!outcome && std::chrono::steady_clock::now() < deadline) {
        engine.scheduler.deliverReady();
        std::this_thread::yield();
    }
    REQUIRE(outcome.has_value());
    return *outcome;
}

core::PictureRequest pictures(std::vector<int> pages, const QString& folder, core::ImageFormat format = core::ImageFormat::Bmp, int dpi = 72)
{
    core::PictureRequest request;
    request.pages = std::move(pages);
    request.encoding.format = format;
    request.encoding.dpi = dpi;
    request.folder = folder;
    request.pattern = QStringLiteral("{name}-{page}");
    request.stem = QStringLiteral("page");
    return request;
}

core::render::RenderRequest wholeRequest(core::IDocumentBackend& backend, core::DocumentHandle document, const core::PageTree& model, int page,
                                         int dpi, bool antialias)
{
    core::render::RenderRequest request;
    core::render::Resolution resolution;
    resolution.dpi = dpi;
    request.document = document;
    request.pageIndex = page;
    request.deviceScale = resolution.rasterScale();
    request.tile = core::render::TileGrid::pageBounds(*model.at(page), resolution);
    request.revision = core::Revision::initial();
    request.flags = core::ExportRunner::flagsFor(antialias);
    const int delta = (((static_cast<int>(model.rotation(page)) - static_cast<int>(backend.pages(document)->rotation(page))) % 360) + 360) % 360;
    request.pageRotationDelta = core::rotateBy(core::PageRotation::None, delta / 90);
    return request;
}

// RGB, three bytes a pixel, rows top first.
struct Picture {
    int width = 0;
    int height = 0;
    std::vector<unsigned char> rgb;
};

Picture fromRaster(const core::RasterImage& image)
{
    Picture out;
    out.width = image.width;
    out.height = image.height;
    out.rgb.reserve(static_cast<std::size_t>(image.width) * static_cast<std::size_t>(image.height) * 3);
    for (int y = 0; y < image.height; ++y) {
        const auto* row = reinterpret_cast<const unsigned char*>(image.pixels.constData()) + static_cast<qsizetype>(y) * image.bytesPerLine;
        for (int x = 0; x < image.width; ++x) {
            out.rgb.push_back(row[x * 4 + 2]);
            out.rgb.push_back(row[x * 4 + 1]);
            out.rgb.push_back(row[x * 4]);
        }
    }
    return out;
}

Picture whole(core::IDocumentBackend& backend, core::DocumentHandle document, const core::PageTree& model, int page, int dpi, bool antialias = true)
{
    const auto raster = backend.rasterizer(document)->raster(wholeRequest(backend, document, model, page, dpi, antialias));
    REQUIRE(raster);
    return fromRaster(raster.value());
}

Picture crop(const Picture& page, int x, int y, int width, int height)
{
    Picture out;
    out.width = width;
    out.height = height;
    for (int row = y; row < y + height; ++row)
        out.rgb.insert(out.rgb.end(), page.rgb.begin() + (static_cast<std::ptrdiff_t>(row) * page.width + x) * 3,
                       page.rgb.begin() + (static_cast<std::ptrdiff_t>(row) * page.width + x + width) * 3);
    return out;
}

// A 24-bit BMP, top down or bottom up, read from the format's description.
std::optional<Picture> readBmp(const QString& path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) return std::nullopt;
    const QByteArray b = file.readAll();
    const auto u32 = [&b](int at) {
        return static_cast<std::uint32_t>(static_cast<unsigned char>(b[at])) | (static_cast<std::uint32_t>(static_cast<unsigned char>(b[at + 1])) << 8)
               | (static_cast<std::uint32_t>(static_cast<unsigned char>(b[at + 2])) << 16) | (static_cast<std::uint32_t>(static_cast<unsigned char>(b[at + 3])) << 24);
    };
    if (b.size() < 54 || b[0] != 'B' || b[1] != 'M' || static_cast<unsigned char>(b[28]) != 24) return std::nullopt;
    Picture out;
    const std::uint32_t offset = u32(10);
    out.width = static_cast<int>(u32(18));
    const auto height = static_cast<std::int32_t>(u32(22));
    out.height = std::abs(height);
    const int stride = ((out.width * 24 + 31) / 32) * 4;
    for (int y = 0; y < out.height; ++y) {
        const char* row = b.constData() + offset + static_cast<qsizetype>(height < 0 ? y : out.height - 1 - y) * stride;
        for (int x = 0; x < out.width; ++x) {
            out.rgb.push_back(static_cast<unsigned char>(row[x * 3 + 2]));
            out.rgb.push_back(static_cast<unsigned char>(row[x * 3 + 1]));
            out.rgb.push_back(static_cast<unsigned char>(row[x * 3]));
        }
    }
    return out;
}

struct Agreement {
    bool sameSize = false;
    long long over = 0;      // pixels more than 8 levels apart
    long long pixels = 0;
    bool withinBars() const noexcept { return sameSize && over <= pixels / 10'000; }
};

Agreement agree(const Picture& a, const Picture& b)
{
    Agreement out;
    out.sameSize = a.width == b.width && a.height == b.height && a.rgb.size() == b.rgb.size();
    if (!out.sameSize) return out;
    out.pixels = static_cast<long long>(a.width) * a.height;
    for (std::size_t i = 0; i < a.rgb.size(); i += 3) {
        int most = 0;
        for (int c = 0; c < 3; ++c) most = std::max(most, std::abs(static_cast<int>(a.rgb[i + static_cast<std::size_t>(c)]) - static_cast<int>(b.rgb[i + static_cast<std::size_t>(c)])));
        if (most > 8) ++out.over;
    }
    return out;
}

// The live heap (convention 23), never private bytes: the census the benches and A-97 read (`tests/bench/HeapCensus`).
qint64 liveHeapBytes() { return static_cast<qint64>(bench::heapCensus().busyBytes); }

} // namespace

TEST_CASE("exportengine each file holds the page it names, drawn as that page is drawn whole", "[exportengine][A-71]")
{
    Engine engine;
    REQUIRE(engine.backend != nullptr);
    const Opened opened(*engine.backend, corpus("ordinary/mixed-page-sizes.pdf"));
    REQUIRE(opened.handle.isValid());
    const core::PageTree& model = *engine.backend->pages(opened.handle);
    REQUIRE(model.count() == 4);
    QTemporaryDir dir;
    core::ExportRunner runner(*engine.backend, engine.scheduler);
    const core::PictureOutcome outcome = exportPictures(engine, runner, opened.handle, model, pictures({3, 0, 2}, dir.path()));
    REQUIRE_FALSE(outcome.failed);
    CHECK(outcome.written == std::vector<QString>{QStringLiteral("page-4.bmp"), QStringLiteral("page-1.bmp"), QStringLiteral("page-3.bmp")});
    CHECK(outcome.pagesDrawn == 3);
    std::vector<Picture> pages;
    for (int page = 0; page < 4; ++page) pages.push_back(whole(*engine.backend, opened.handle, model, page, 72));
    for (const int page : {3, 0, 2}) {
        INFO("page " << page + 1);
        const auto file = readBmp(QDir(dir.path()).filePath(QStringLiteral("page-%1.bmp").arg(page + 1)));
        REQUIRE(file);
        const Agreement same = agree(*file, pages[static_cast<std::size_t>(page)]);
        INFO(same.over << " of " << same.pixels << " pixels past 8 levels");
        CHECK(same.withinBars());
        // Rule 7: and it is NOT any other page.
        for (int other = 0; other < 4; ++other)
            if (other != page) CHECK_FALSE(agree(*file, pages[static_cast<std::size_t>(other)]).withinBars());
    }
}

TEST_CASE("exportengine a region is that rectangle of the page as shown, and an unsaved turn is drawn", "[exportengine][A-71]")
{
    Engine engine;
    const Opened opened(*engine.backend, corpus("ordinary/mixed-page-sizes.pdf"));
    REQUIRE(opened.handle.isValid());
    const core::PageTree& drawnTree = *engine.backend->pages(opened.handle);
    QTemporaryDir dir;
    core::ExportRunner runner(*engine.backend, engine.scheduler);

    // A rectangle 2 x 1.5 inches from an inch in, at 150 dpi: 300 x 225 pixels of the page drawn whole.
    core::PictureRequest region = pictures({0}, dir.path(), core::ImageFormat::Bmp, 150);
    region.region = core::ShownRect{72, 72, 144, 108};
    region.pattern = QStringLiteral("region");
    const core::PictureOutcome cut = exportPictures(engine, runner, opened.handle, drawnTree, region);
    REQUIRE_FALSE(cut.failed);
    const auto file = readBmp(QDir(dir.path()).filePath(QStringLiteral("region.bmp")));
    REQUIRE(file);
    CHECK(file->width == 300);
    CHECK(file->height == 225);
    const Picture page = whole(*engine.backend, opened.handle, drawnTree, 0, 150);
    CHECK(agree(*file, crop(page, 150, 150, 300, 225)).withinBars());
    CHECK_FALSE(agree(*file, crop(page, 0, 0, 300, 225)).withinBars());   // the control: another rectangle of the same page

    // The model turned page 1 a quarter; the engine has not: the picture is the page as the screen shows it, turned.
    core::PageTree model = drawnTree;
    REQUIRE(model.setRotation(0, (static_cast<int>(model.rotation(0)) + 90) % 360));
    const core::PictureOutcome turned = exportPictures(engine, runner, opened.handle, model, pictures({0}, dir.path()));
    REQUIRE_FALSE(turned.failed);
    const auto turnedFile = readBmp(QDir(dir.path()).filePath(QStringLiteral("page-1.bmp")));
    REQUIRE(turnedFile);
    const Picture upright = whole(*engine.backend, opened.handle, drawnTree, 0, 72);
    CHECK(turnedFile->width == upright.height);
    CHECK(turnedFile->height == upright.width);
    CHECK(agree(*turnedFile, whole(*engine.backend, opened.handle, model, 0, 72)).withinBars());
}

TEST_CASE("exportengine a multi-page TIFF holds the pages asked, in order, each its own size", "[exportengine][A-70]")
{
    Engine engine;
    const Opened opened(*engine.backend, corpus("ordinary/mixed-page-sizes.pdf"));
    REQUIRE(opened.handle.isValid());
    const core::PageTree& model = *engine.backend->pages(opened.handle);
    QTemporaryDir dir;
    core::ExportRunner runner(*engine.backend, engine.scheduler);
    core::PictureRequest request = pictures({2, 0, 1, 3}, dir.path(), core::ImageFormat::Tiff, 72);
    request.multiPage = true;
    const core::PictureOutcome outcome = exportPictures(engine, runner, opened.handle, model, request);
    REQUIRE_FALSE(outcome.failed);
    REQUIRE(outcome.written == std::vector<QString>{QStringLiteral("page-3.tif")});
    TIFF* tiff = TIFFOpen(QDir::toNativeSeparators(QDir(dir.path()).filePath(QStringLiteral("page-3.tif"))).toLocal8Bit().constData(), "r");
    REQUIRE(tiff != nullptr);
    CHECK(TIFFNumberOfDirectories(tiff) == 4);
    int index = 0;
    for (const int page : {2, 0, 1, 3}) {
        INFO("directory " << index << ", page " << page + 1);
        REQUIRE(TIFFSetDirectory(tiff, static_cast<tdir_t>(index)) == 1);
        std::uint32_t width = 0, height = 0;
        TIFFGetField(tiff, TIFFTAG_IMAGEWIDTH, &width);
        TIFFGetField(tiff, TIFFTAG_IMAGELENGTH, &height);
        Picture read;
        read.width = static_cast<int>(width);
        read.height = static_cast<int>(height);
        std::vector<unsigned char> line(static_cast<std::size_t>(TIFFScanlineSize(tiff)));
        for (std::uint32_t y = 0; y < height; ++y) {
            REQUIRE(TIFFReadScanline(tiff, line.data(), y, 0) == 1);
            read.rgb.insert(read.rgb.end(), line.begin(), line.begin() + static_cast<std::ptrdiff_t>(width) * 3);
        }
        CHECK(agree(read, whole(*engine.backend, opened.handle, model, page, 72)).withinBars());
        ++index;
    }
    TIFFClose(tiff);
}

TEST_CASE("exportengine JBIG2 and a spot colour are decoded by the engine, and named so", "[exportengine][A-72]")
{
    Engine engine;
    {
        const Opened opened(*engine.backend, corpus("export/image-jbig2.pdf"));
        REQUIRE(opened.handle.isValid());
        auto source = engine.backend->rewriteSource(opened.handle);
        REQUIRE(source);
        QTemporaryDir dir;
        core::EmbeddedImagesRequest request;
        request.folder = dir.path();
        request.stem = QStringLiteral("jbig2");
        const auto made = source.value()->exportImages(request, {});
        REQUIRE(made);
        std::map<long long, core::EmbeddedImage> images;
        for (const core::EmbeddedImage& image : made.value().images) images[image.object] = image;
        // The label's objects 4 and 5 are JBIG2, 6 the Group 4 twin of the same picture: all three the same bits.
        std::vector<QByteArray> rows;
        for (const long long object : {4, 5, 6}) {
            INFO("object " << object);
            const core::EmbeddedImage& image = images.at(object);
            CHECK(image.how == (object == 6 ? core::EmbeddedImageHow::Decoded : core::EmbeddedImageHow::Engine));
            TIFF* tiff = TIFFOpen(QDir::toNativeSeparators(QDir(dir.path()).filePath(image.file)).toLocal8Bit().constData(), "r");
            REQUIRE(tiff != nullptr);
            QByteArray all;
            QByteArray line(static_cast<qsizetype>(TIFFScanlineSize(tiff)), '\0');
            for (std::uint32_t y = 0; y < 300; ++y) {
                REQUIRE(TIFFReadScanline(tiff, line.data(), y, 0) == 1);
                all += line;
            }
            TIFFClose(tiff);
            rows.push_back(all);
        }
        // As digests: a failed CHECK on two QByteArrays crashes the reporter (Stage 3 guide I-09).
        const auto digest = [](const QByteArray& bytes) { return QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex().toStdString(); };
        CHECK(digest(rows[0]) == digest(rows[2]));
        CHECK(digest(rows[1]) == digest(rows[2]));
    }
    const Opened every(*engine.backend, corpus("export/images-every-kind.pdf"));
    REQUIRE(every.handle.isValid());
    auto source = engine.backend->rewriteSource(every.handle);
    REQUIRE(source);
    QTemporaryDir dir;
    core::EmbeddedImagesRequest request;
    request.folder = dir.path();
    request.stem = QStringLiteral("every");
    const auto made = source.value()->exportImages(request, {});
    REQUIRE(made);
    bool separation = false;
    for (const core::EmbeddedImage& image : made.value().images) {
        if (image.object != 20) continue;   // the label's Separation
        separation = true;
        CHECK(image.how == core::EmbeddedImageHow::Engine);
        CHECK(image.file.endsWith(QLatin1String(".png")));
        CHECK(image.width == 120);
        // In COLOUR: a spot colour's ink, converted by the engine, is not grey. PNG's IHDR colour type, byte 25: 2 is RGB.
        QFile png(QDir(dir.path()).filePath(image.file));
        REQUIRE(png.open(QIODevice::ReadOnly));
        const QByteArray header = png.read(26);
        REQUIRE(header.size() == 26);
        CHECK(static_cast<int>(header[25]) == 2);
    }
    CHECK(separation);
}

TEST_CASE("exportengine a cancel keeps the files finished and counts them, and a name the folder holds writes nothing",
          "[exportengine][A-73]")
{
    Engine engine;
    const Opened opened(*engine.backend, corpus("ordinary/text-900.pdf"));
    REQUIRE(opened.handle.isValid());
    const core::PageTree& model = *engine.backend->pages(opened.handle);
    core::ExportRunner runner(*engine.backend, engine.scheduler);
    {
        QTemporaryDir dir;
        const core::PictureOutcome outcome =
            exportPictures(engine, runner, opened.handle, model, pictures({0, 1, 2, 3, 4, 5, 6, 7}, dir.path(), core::ImageFormat::Png, 150),
                           [&runner](int done) {
                               if (done == 3) runner.cancel();
                           });
        CHECK(outcome.cancelled);
        CHECK_FALSE(outcome.failed);
        CHECK(outcome.written.size() == 3);
        QStringList onDisk = QDir(dir.path()).entryList(QDir::Files, QDir::Name);
        CHECK(onDisk == QStringList{QStringLiteral("page-001.png"), QStringLiteral("page-002.png"), QStringLiteral("page-003.png")});
        for (const QString& name : onDisk) CHECK_FALSE(name.endsWith(QLatin1String(".rawpage-part")));
    }
    {
        QTemporaryDir dir;
        QFile mine(QDir(dir.path()).filePath(QStringLiteral("page-003.png")));
        REQUIRE(mine.open(QIODevice::WriteOnly));
        mine.write("mine");
        mine.close();
        const core::PictureOutcome refused = exportPictures(engine, runner, opened.handle, model, pictures({0, 1, 2}, dir.path(), core::ImageFormat::Png));
        REQUIRE(refused.failed);
        CHECK(QLatin1String(refused.failed->messageKey) == QLatin1String("error.export.exists"));
        CHECK(refused.failed->context == QLatin1String("page-003.png"));
        CHECK(QDir(dir.path()).entryList(QDir::Files) == QStringList{QStringLiteral("page-003.png")});
        core::PictureRequest replace = pictures({0, 1, 2}, dir.path(), core::ImageFormat::Png);
        replace.overwrite = true;
        const core::PictureOutcome replaced = exportPictures(engine, runner, opened.handle, model, replace);
        INFO((replaced.failed ? QString(replaced.failed->messageKey) + QLatin1Char(' ') + replaced.failed->context : QString()).toStdString());
        CHECK_FALSE(replaced.failed);
        CHECK(replaced.written.size() == 3);
        CHECK(QFileInfo(mine).size() > 4);
    }
}

TEST_CASE("exportengine copy not allowed refuses every export, and the owner password allows it", "[exportengine][A-74]")
{
    Engine engine;
    QTemporaryDir dir;
    core::ExportRunner runner(*engine.backend, engine.scheduler);
    {
        const Opened user(*engine.backend, corpus("encrypted/no-copy.pdf"), QStringLiteral("user"));
        REQUIRE(user.handle.isValid());
        const core::Permissions* permissions = engine.backend->permissions(user.handle);
        REQUIRE(permissions != nullptr);
        CHECK_FALSE(permissions->rights().copy);
        CHECK(permissions->rights().print);
        CHECK_FALSE(permissions->rights().printHighQuality);
        CHECK(permissions->printDpiCap() == core::kLowQualityDpi);
        const core::PictureOutcome refused = exportPictures(engine, runner, user.handle, *engine.backend->pages(user.handle), pictures({0}, dir.path()));
        REQUIRE(refused.failed);
        CHECK(QLatin1String(refused.failed->messageKey) == QLatin1String("error.export.copyForbidden"));
        CHECK(QDir(dir.path()).entryList(QDir::Files).isEmpty());
        // Its own images: the first-party reader declines an encrypted document before any permission is asked.
        CHECK_FALSE(engine.backend->rewriteSource(user.handle));
    }
    {
        const Opened owner(*engine.backend, corpus("encrypted/no-copy.pdf"), QStringLiteral("owner"));
        REQUIRE(owner.handle.isValid());
        CHECK(engine.backend->permissions(owner.handle)->rights() == core::DocumentRights{});
        const core::PictureOutcome allowed = exportPictures(engine, runner, owner.handle, *engine.backend->pages(owner.handle), pictures({0}, dir.path()));
        CHECK_FALSE(allowed.failed);
        CHECK(allowed.written.size() == 1);
    }
    {
        const Opened empty(*engine.backend, corpus("encrypted/owner-empty-user.pdf"));
        REQUIRE(empty.handle.isValid());
        CHECK_FALSE(engine.backend->permissions(empty.handle)->rights().copy);
        CHECK_FALSE(engine.backend->permissions(empty.handle)->rights().print);
        CHECK(QLatin1String(engine.backend->permissions(empty.handle)->mayPrint().error().messageKey) == QLatin1String("error.print.forbidden"));
    }
    {
        // The control: a document not encrypted permits everything.
        const Opened plain(*engine.backend, corpus("ordinary/mixed-page-sizes.pdf"));
        CHECK(engine.backend->permissions(plain.handle)->rights() == core::DocumentRights{});
    }
}

TEST_CASE("exportengine 900 pages to one TIFF at 300 dpi do not pile up in memory", "[exportengine][A-75][run-serial]")
{
    Engine engine;
    const Opened opened(*engine.backend, corpus("ordinary/text-900.pdf"));
    REQUIRE(opened.handle.isValid());
    const core::PageTree& model = *engine.backend->pages(opened.handle);
    REQUIRE(model.count() == 900);
    QTemporaryDir dir;
    core::ExportRunner runner(*engine.backend, engine.scheduler);
    std::vector<int> pages(900);
    for (int i = 0; i < 900; ++i) pages[static_cast<std::size_t>(i)] = i;
    core::PictureRequest request = pictures(pages, dir.path(), core::ImageFormat::Tiff, 300);
    request.multiPage = true;

    std::atomic<bool> sampling{true};
    std::atomic<qint64> peak{0};
    const qint64 baseline = liveHeapBytes();
    core::WorkerThread sampler([&] {
        while (sampling.load()) {
            const qint64 now = liveHeapBytes();
            if (now > peak.load()) peak.store(now);
            QThread::msleep(100);
        }
    });
    qint64 at100 = 0, at800 = 0;
    const auto started = std::chrono::steady_clock::now();
    const core::PictureOutcome outcome = exportPictures(engine, runner, opened.handle, model, request, [&](int done) {
        if (done == 100) at100 = liveHeapBytes();
        if (done == 800) at800 = liveHeapBytes();
    });
    const auto seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
    sampling.store(false);
    sampler.join();
    REQUIRE_FALSE(outcome.failed);
    CHECK(outcome.pagesDrawn == 900);
    const double peakMiB = static_cast<double>(peak.load() - baseline) / (1024.0 * 1024.0);
    const double driftMiB = static_cast<double>(at800 - at100) / (1024.0 * 1024.0);
    WARN("A-75: 900 pages at 300 dpi in " << seconds << " s, " << QFileInfo(QDir(dir.path()).filePath(outcome.written.front())).size() / (1024 * 1024)
                                          << " MiB; live heap peak " << peakMiB << " MiB over the start; page 800 - page 100: " << driftMiB << " MiB");
    CHECK(peakMiB <= 128.0);
    CHECK(std::abs(driftMiB) <= 16.0);
}

// ==========================================================================================
// A-70's FILES, for Pillow (`render.export.readback`, `RunExportReadback.cmake`): HIDDEN, run by that script alone.
// Into RAWPAGE_EXPORT_READBACK_DIR: for the A5 page of `mixed-page-sizes.pdf`, every format, colour, resolution (72, 150,
// 300, 600) and smoothing through the PRODUCT's runner, beside the page drawn whole as raw RGB; the same page at 150 dpi
// fed WHOLE to each encoder, which must come out pixel for pixel; and the four pages as one TIFF. `manifest.json` says
// what each file must be.
// ==========================================================================================
TEST_CASE("exportengine writes A-70's files for the read-back", "[.][A-70-files]")
{
    const QString out = QStringLiteral(RAWPAGE_EXPORT_READBACK_DIR);
    QDir(out).removeRecursively();
    REQUIRE(QDir().mkpath(out));
    Engine engine;
    const Opened opened(*engine.backend, corpus("ordinary/mixed-page-sizes.pdf"));
    REQUIRE(opened.handle.isValid());
    const core::PageTree& model = *engine.backend->pages(opened.handle);
    core::ExportRunner runner(*engine.backend, engine.scheduler);
    QJsonArray files;
    const auto writeReference = [&](int page, int dpi, bool antialias) {
        const Picture drawn = whole(*engine.backend, opened.handle, model, page, dpi, antialias);
        const QString name = QStringLiteral("ref-p%1-%2-%3.rgb").arg(page + 1).arg(dpi).arg(antialias ? "aa" : "noaa");
        QFile file(QDir(out).filePath(name));
        REQUIRE(file.open(QIODevice::WriteOnly));
        file.write(reinterpret_cast<const char*>(drawn.rgb.data()), static_cast<qint64>(drawn.rgb.size()));
        return std::pair<QString, Picture>{name, drawn};
    };
    constexpr int kPage = 2;   // A5
    for (const int dpi : {72, 150, 300, 600}) {
        for (const bool antialias : {true, false}) {
            const auto [reference, drawn] = writeReference(kPage, dpi, antialias);
            for (const core::ImageFormat format : core::kImageFormats) {
                for (const core::ImageColour colour : core::kImageColours) {
                    core::PictureRequest request = pictures({kPage}, out, format, dpi);
                    request.encoding.colour = colour;
                    request.antialias = antialias;
                    request.pattern = QStringLiteral("product-%1-%2-%3-%4")
                                          .arg(QLatin1String(core::imageFormatName(format).data()))
                                          .arg(QLatin1String(core::imageColourName(colour).data()))
                                          .arg(dpi)
                                          .arg(antialias ? "aa" : "noaa");
                    const core::PictureOutcome outcome = exportPictures(engine, runner, opened.handle, model, request);
                    REQUIRE_FALSE(outcome.failed);
                    files.append(QJsonObject{{QStringLiteral("file"), outcome.written.front()}, {QStringLiteral("reference"), reference},
                                             {QStringLiteral("kind"), QStringLiteral("product")},
                                             {QStringLiteral("format"), QLatin1String(core::imageFormatName(format).data())},
                                             {QStringLiteral("colour"), QLatin1String(core::imageColourName(colour).data())},
                                             {QStringLiteral("dpi"), dpi}, {QStringLiteral("width"), drawn.width}, {QStringLiteral("height"), drawn.height}});
                    if (dpi != 150) continue;
                    // The same page WHOLE into the encoder: no band, so pixel for pixel.
                    const QString exact = QStringLiteral("exact-%1-%2-%3%4")
                                              .arg(QLatin1String(core::imageFormatName(format).data()))
                                              .arg(QLatin1String(core::imageColourName(colour).data()))
                                              .arg(antialias ? "aa" : "noaa")
                                              .arg(QLatin1String(core::imageFormatSuffix(format).data()));
                    core::ImageEncoding encoding = request.encoding;
                    auto writer = engine.backend->imageFileWriter(QDir(out).filePath(exact), encoding, true);
                    REQUIRE(writer);
                    const auto raster = engine.backend->rasterizer(opened.handle)->raster(wholeRequest(*engine.backend, opened.handle, model, kPage, dpi, antialias));
                    REQUIRE(raster);
                    REQUIRE(writer.value()->beginPage(raster.value().width, raster.value().height));
                    REQUIRE(writer.value()->writeRows(raster.value()));
                    REQUIRE(writer.value()->endPage());
                    REQUIRE(writer.value()->finish());
                    files.append(QJsonObject{{QStringLiteral("file"), exact}, {QStringLiteral("reference"), reference},
                                             {QStringLiteral("kind"), QStringLiteral("exact")},
                                             {QStringLiteral("format"), QLatin1String(core::imageFormatName(format).data())},
                                             {QStringLiteral("colour"), QLatin1String(core::imageColourName(colour).data())},
                                             {QStringLiteral("dpi"), dpi}, {QStringLiteral("width"), drawn.width}, {QStringLiteral("height"), drawn.height}});
                }
            }
        }
    }
    // Four pages of four sizes as one TIFF, and each page's reference.
    QJsonArray pages;
    for (const int page : {2, 0, 1, 3}) {
        const auto [reference, drawn] = writeReference(page, 72, true);
        pages.append(QJsonObject{{QStringLiteral("reference"), reference}, {QStringLiteral("width"), drawn.width}, {QStringLiteral("height"), drawn.height}});
    }
    core::PictureRequest multi = pictures({2, 0, 1, 3}, out, core::ImageFormat::Tiff, 72);
    multi.multiPage = true;
    multi.pattern = QStringLiteral("multipage");
    const core::PictureOutcome outcome = exportPictures(engine, runner, opened.handle, model, multi);
    REQUIRE_FALSE(outcome.failed);
    QJsonObject manifest{{QStringLiteral("files"), files},
                         {QStringLiteral("multiPage"), QJsonObject{{QStringLiteral("file"), outcome.written.front()}, {QStringLiteral("dpi"), 72},
                                                                   {QStringLiteral("pages"), pages}}}};
    QFile json(QDir(out).filePath(QStringLiteral("manifest.json")));
    REQUIRE(json.open(QIODevice::WriteOnly));
    json.write(QJsonDocument(manifest).toJson());
    CHECK(files.size() == 96 + 24);
}
