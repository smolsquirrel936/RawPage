// tst_rasterjob -- `core/render/PageRasterJob` over a fake engine, and `RenderScheduler` answering a consumer by its
// ticket. Stage 8 T2 (D8-20), guide case A-18; the last scheduler case is guide I-13's regression.
//
// The fake engine writes each pixel's own place on the page into it, so "every row once, in order, and none of a
// margin's" is a comparison of numbers and not of pictures. WHAT THESE CASES DO NOT COVER (convention 19): that the
// real engine draws a region as it draws the whole page -- it does not quite, and `tests/render/tst_rasterbands.cpp`
// (A-17) is where that is graded.

#include <catch2/catch_test_macros.hpp>

#include "core/doc/PageMap.h"
#include "core/doc/Scope.h"
#include "core/render/PageRasterJob.h"
#include "core/render/RenderCache.h"
#include "core/render/RenderScheduler.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <memory>
#include <mutex>
#include <optional>
#include <thread>
#include <vector>

using namespace rawpage::core;
using namespace rawpage::core::render;

namespace {

constexpr DocumentHandle kDoc{1};
constexpr DocumentHandle kOther{2};
constexpr int kMostMs = 10000;

// Page, column and ROW ON THE PAGE, in four bytes: what a pixel must hold wherever it ends up.
std::uint32_t pixelAt(int page, int x, int y)
{
    return (static_cast<std::uint32_t>(page & 0xf) << 28) | (static_cast<std::uint32_t>(x & 0xfff) << 16)
           | static_cast<std::uint32_t>(y & 0xffff);
}

struct Engine {
    std::mutex mutex;
    std::condition_variable moved;
    std::vector<RenderRequest> seen;
    int holdAfter = -1;      // hold every raster from this one on, until `release`
    int failAt = -1;

    Result<RasterImage> draw(const RenderRequest& request)
    {
        int number = 0;
        {
            std::unique_lock<std::mutex> lock(mutex);
            number = static_cast<int>(seen.size());
            seen.push_back(request);
            moved.notify_all();
            moved.wait(lock, [&] { return holdAfter < 0 || number < holdAfter; });
        }
        if (number == failAt) return Error{ErrorCode::ParseFailure, QLatin1String("error.render.noSuchPage"), QStringLiteral("7")};
        RasterImage image;
        image.width = request.tile.width;
        image.height = request.tile.height;
        image.bytesPerLine = request.tile.width * 4 + 8;   // PADDED: a consumer that assumed `width * 4` shears
        image.pixels = QByteArray(static_cast<qsizetype>(image.bytesPerLine) * image.height, '\x5a');
        for (int y = 0; y < image.height; ++y) {
            for (int x = 0; x < image.width; ++x) {
                const std::uint32_t value = pixelAt(request.pageIndex, request.tile.x + x, request.tile.y + y);
                std::memcpy(image.pixels.data() + static_cast<qsizetype>(y) * image.bytesPerLine + x * 4, &value, 4);
            }
        }
        return image;
    }

    void hold(int after)
    {
        const std::lock_guard<std::mutex> lock(mutex);
        holdAfter = after;
    }
    void release()
    {
        {
            const std::lock_guard<std::mutex> lock(mutex);
            holdAfter = -1;
        }
        moved.notify_all();
    }
    bool waitForCalls(int count)
    {
        std::unique_lock<std::mutex> lock(mutex);
        return moved.wait_for(lock, std::chrono::milliseconds(kMostMs), [&] { return static_cast<int>(seen.size()) >= count; });
    }
    std::vector<RenderRequest> calls()
    {
        const std::lock_guard<std::mutex> lock(mutex);
        return seen;
    }
};

class FakeRasterizer final : public IPageRasterizer {
public:
    explicit FakeRasterizer(Engine& engine) : engine_(engine) {}
    Result<RasterImage> raster(const RenderRequest& request) override { return engine_.draw(request); }

private:
    Engine& engine_;
};

RenderScheduler::RasterizerFactory factoryFor(Engine& engine)
{
    return [&engine] { return std::unique_ptr<IPageRasterizer>(new FakeRasterizer(engine)); };
}

RenderRequest pageOf(int width, int height, int page = 0, DocumentHandle document = kDoc)
{
    RenderRequest request;
    request.document = document;
    request.pageIndex = page;
    request.tile = TileRect{0, 0, width, height};
    request.deviceScale = 8.0;
    request.revision = Revision::initial();
    return request;
}

// What a consumer was given, checked as it comes: the rows in order, each once, each pixel the page's own.
struct Sheet {
    RenderRequest page;
    std::mutex mutex;
    int nextRow = 0;
    int bands = 0;
    int wrongPixels = 0;
    int outOfOrder = 0;
    std::thread::id thread;

    PageRasterJob::Consumer consumer()
    {
        return [this](const RasterImage& rows, int firstRow) -> Status {
            const std::lock_guard<std::mutex> lock(mutex);
            thread = std::this_thread::get_id();
            if (firstRow != nextRow || rows.width != page.tile.width || !rows.isValid()) ++outOfOrder;
            for (int y = 0; y < rows.height; ++y) {
                for (int x = 0; x < rows.width; ++x) {
                    std::uint32_t value = 0;
                    std::memcpy(&value, rows.pixels.constData() + static_cast<qsizetype>(y) * rows.bytesPerLine + x * 4, 4);
                    if (value != pixelAt(page.pageIndex, page.tile.x + x, page.tile.y + firstRow + y)) ++wrongPixels;
                }
            }
            nextRow = firstRow + rows.height;
            ++bands;
            return Status{};
        };
    }
    int rowsSeen()
    {
        const std::lock_guard<std::mutex> lock(mutex);
        return nextRow;
    }
    int bandsSeen()
    {
        const std::lock_guard<std::mutex> lock(mutex);
        return bands;
    }
};

// Pumps until `until` answers true. False on the time-out, so a case fails rather than hanging a run.
template <typename Until>
bool pump(RenderScheduler& scheduler, Until until)
{
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(kMostMs);
    while (!until()) {
        if (std::chrono::steady_clock::now() > deadline) return false;
        scheduler.deliverReady();
        std::this_thread::yield();
    }
    return true;
}

struct Ended {
    int times = 0;
    std::optional<Status> status;
    PageRasterJob::Done handler()
    {
        return [this](const Status& with) {
            ++times;
            status = with;
        };
    }
    bool ok() const { return status && status->hasValue(); }
    QLatin1String key() const { return status && !*status ? status->error().messageKey : QLatin1String("(none)"); }
};

PageRasterJob::Options bands(int pixels, int margin = 1)
{
    PageRasterJob::Options options;
    options.bandPixels = pixels;
    options.marginRows = margin;
    return options;
}

} // namespace

TEST_CASE("raster job hands over every row of a page once, in order, and none of a margin", "[core][render][rasterjob][A-18]")
{
    struct Shape {
        int width, height, pixels, margin;
    };
    for (const Shape& shape : {Shape{50, 333, 1000, 1}, Shape{50, 333, 1000, 0}, Shape{50, 333, 1000, 25}, Shape{50, 20, 1000, 1},
                               Shape{50, 18, 1000, 1}, Shape{50, 19, 1000, 1}, Shape{300, 5, 100, 1}, Shape{50, 1, 1000, 1}}) {
        INFO(shape.width << " x " << shape.height << ", " << shape.pixels << " pixels, margin " << shape.margin);
        Engine engine;
        RenderScheduler scheduler(factoryFor(engine), nullptr);
        PageRasterJob job(scheduler);
        Sheet sheet;
        sheet.page = pageOf(shape.width, shape.height, 3);
        Ended ended;
        const PageRasterJob::Options options = bands(shape.pixels, shape.margin);
        REQUIRE(job.start(sheet.page, options, sheet.consumer(), ended.handler()));
        CHECK(job.isRunning());
        REQUIRE(pump(scheduler, [&] { return ended.times > 0; }));
        CHECK(ended.ok());
        CHECK_FALSE(job.isRunning());
        CHECK(sheet.rowsSeen() == shape.height);
        CHECK(sheet.outOfOrder == 0);
        CHECK(sheet.wrongPixels == 0);
        const int rows = PageRasterJob::bandRows(shape.width, options);
        CHECK(sheet.bandsSeen() == (shape.height + rows - 1) / rows);
        // ON ITS OWN THREAD, never the one that pumps (D8-20): an encoder there would hold the thread that paints.
        CHECK(sheet.thread != std::this_thread::get_id());
        // Each asked for with its margin, so the next band's rows overlap this one's -- and nothing overlapped was kept.
        for (const RenderRequest& asked : engine.calls()) {
            CHECK(asked.tile.x == 0);
            CHECK(asked.tile.width == shape.width);
            CHECK(asked.tile.height <= rows + 2 * shape.margin);
        }
        scheduler.deliverReady();
        CHECK(ended.times == 1);
    }
}

TEST_CASE("raster job draws a RECTANGLE of a page where that is what was asked for", "[core][render][rasterjob][A-18]")
{
    Engine engine;
    RenderScheduler scheduler(factoryFor(engine), nullptr);
    PageRasterJob job(scheduler);
    Sheet sheet;
    sheet.page = pageOf(40, 90);
    sheet.page.tile = TileRect{120, 700, 40, 90};   // a selection's rectangle (D8-22)
    Ended ended;
    REQUIRE(job.start(sheet.page, bands(800), sheet.consumer(), ended.handler()));
    REQUIRE(pump(scheduler, [&] { return ended.times > 0; }));
    CHECK(ended.ok());
    CHECK(sheet.rowsSeen() == 90);
    CHECK(sheet.wrongPixels == 0);
    CHECK(sheet.outOfOrder == 0);
}

TEST_CASE("raster job asks for no more than the stated band, in the last lane, past the cache", "[core][render][rasterjob][A-18]")
{
    // THE STATED BAND. An A4 page at 600 dpi: 4,961 pixels wide, 211 rows drawn and 209 kept.
    PageRasterJob::Options shipped;
    CHECK(shipped.bandPixels == 1 << 20);
    CHECK(shipped.marginRows == 1);
    CHECK(shipped.inHand == 2);
    CHECK(PageRasterJob::bandRows(4961, shipped) == 209);
    CHECK((PageRasterJob::bandRows(4961, shipped) + 2) * 4961 <= shipped.bandPixels);
    // A margin that would leave little of a band keeps half of what is drawn (a 40-point pattern cell at 600 dpi).
    shipped.marginRows = 334;
    CHECK(PageRasterJob::bandRows(4961, shipped) == 668);
    // A page so wide that three rows are more than a band still gets its two rows.
    shipped.marginRows = 1;
    CHECK(PageRasterJob::bandRows(120000, shipped) == 6);
    shipped.bandPixels = 65536;
    CHECK(PageRasterJob::bandRows(120000, shipped) == 2);
    shipped.marginRows = 0;
    CHECK(PageRasterJob::bandRows(120000, shipped) == 1);

    Engine engine;
    RenderCache cache;
    RenderScheduler scheduler(factoryFor(engine), &cache);
    PageRasterJob job(scheduler);
    Sheet sheet;
    sheet.page = pageOf(100, 2000);
    sheet.page.flags = RenderFlags::Printing | RenderFlags::Annotations;
    Ended ended;
    REQUIRE(job.start(sheet.page, bands(5000), sheet.consumer(), ended.handler()));
    int mostAsked = 0;
    REQUIRE(pump(scheduler, [&] {
        // From ONE snapshot: `pendingCount() + runningCount()` is two, and a band the worker takes in between is in both.
        const RenderScheduler::Stats now = scheduler.stats();
        mostAsked = std::max(mostAsked, static_cast<int>(now.enqueued - now.completed));
        return ended.times > 0;
    }));
    CHECK(ended.ok());
    CHECK(sheet.wrongPixels == 0);
    CHECK(mostAsked <= 2);
    CHECK(mostAsked >= 1);
    const RenderScheduler::Stats stats = scheduler.stats();
    CHECK(stats.enqueued == sheet.bandsSeen());
    CHECK(stats.enqueuedBackground == stats.enqueued);
    CHECK(stats.enqueuedBypassingCache == stats.enqueued);
    CHECK(cache.stats().lookups == 0);
    CHECK(cache.stats().insertions == 0);
    CHECK(cache.entryCount() == 0);
    for (const RenderRequest& asked : engine.calls()) {
        CHECK(asked.tile.width * asked.tile.height <= 5000);
        CHECK(asked.flags == sheet.page.flags);
    }
}

TEST_CASE("raster job holds two bands and no more while its consumer is slow", "[core][render][rasterjob][A-18]")
{
    // A page is never held whole: an encoder that takes its time must not let the engine run ahead of it.
    Engine engine;
    RenderScheduler scheduler(factoryFor(engine), nullptr);
    PageRasterJob job(scheduler);
    Ended ended;
    std::mutex mutex;
    std::condition_variable go;
    int allowed = 0;
    std::atomic<int> entered{0};
    REQUIRE(job.start(pageOf(10, 200), bands(100, 0),
                      [&](const RasterImage&, int) -> Status {
                          ++entered;
                          std::unique_lock<std::mutex> lock(mutex);
                          go.wait(lock, [&] { return allowed > 0; });
                          --allowed;
                          return Status{};
                      },
                      ended.handler()));
    REQUIRE(pump(scheduler, [&] { return entered.load() == 1 && engine.calls().size() == 2; }));
    // Nothing more however long the pump runs: the first is with the consumer and the second waits for it.
    for (int i = 0; i < 200; ++i) {
        scheduler.deliverReady();
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    CHECK(engine.calls().size() == 2);
    CHECK(entered.load() == 1);
    // One let go is one more asked for.
    {
        const std::lock_guard<std::mutex> lock(mutex);
        allowed = 1;
    }
    go.notify_all();
    REQUIRE(pump(scheduler, [&] { return engine.calls().size() >= 3 && entered.load() == 2; }));
    for (int i = 0; i < 100; ++i) {
        scheduler.deliverReady();
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    CHECK(engine.calls().size() == 3);   // ONE, and looked at again after it had time to be two
    CHECK(ended.times == 0);
    {
        const std::lock_guard<std::mutex> lock(mutex);
        allowed = 1000;
    }
    go.notify_all();
    REQUIRE(pump(scheduler, [&] { return ended.times > 0; }));
    CHECK(ended.ok());
    CHECK(engine.calls().size() == 20);
}

TEST_CASE("raster job lets a visible tile go before its next band", "[core][render][rasterjob][A-18]")
{
    Engine engine;
    RenderScheduler scheduler(factoryFor(engine), nullptr);
    PageRasterJob job(scheduler);
    Sheet sheet;
    sheet.page = pageOf(10, 100);
    Ended ended;
    engine.hold(3);
    REQUIRE(job.start(sheet.page, bands(100, 0), sheet.consumer(), ended.handler()));
    // The fourth band is inside the engine and the fifth is queued behind it.
    REQUIRE(pump(scheduler, [&] { return engine.calls().size() == 4 && scheduler.pendingCount() == 1; }));
    const RenderRequest tile = pageOf(8, 8, 5, kOther);
    REQUIRE(scheduler.enqueue(tile, RenderPriority::Visible).isValid());
    engine.release();
    REQUIRE(pump(scheduler, [&] { return ended.times > 0; }));
    const std::vector<RenderRequest> order = engine.calls();
    REQUIRE(order.size() == 11);
    CHECK(order[4] == tile);   // the very next job, before the band that was already queued
    CHECK(scheduler.stats().startedWhileMoreUrgentWaited == 0);
    CHECK(sheet.wrongPixels == 0);
    CHECK(sheet.rowsSeen() == 100);
}

TEST_CASE("raster job stops inside one band when it is cancelled", "[core][render][rasterjob][A-18]")
{
    Engine engine;
    RenderScheduler scheduler(factoryFor(engine), nullptr);
    PageRasterJob job(scheduler);
    Sheet sheet;
    sheet.page = pageOf(10, 1000);
    Ended ended;
    engine.hold(4);
    REQUIRE(job.start(sheet.page, bands(100, 0), sheet.consumer(), ended.handler()));
    REQUIRE(pump(scheduler, [&] { return engine.calls().size() == 5 && sheet.bandsSeen() == 4 && scheduler.pendingCount() == 1; }));

    job.cancel();
    CHECK(ended.times == 0);   // never from inside the call that asked for it
    CHECK(scheduler.pendingCount() == 0);
    REQUIRE(pump(scheduler, [&] { return ended.times > 0; }));
    CHECK(ended.key() == QLatin1String("error.render.cancelled"));
    CHECK(ended.status->error().code == ErrorCode::Cancelled);
    CHECK_FALSE(job.isRunning());
    engine.release();
    REQUIRE(scheduler.waitForIdle(kMostMs));
    scheduler.deliverReady();
    CHECK(engine.calls().size() == 5);   // the band that was in the engine, and none after it
    CHECK(sheet.bandsSeen() == 4);       // and it was not handed over
    CHECK(ended.times == 1);

    SECTION("and the same page asked for again is drawn whole")
    {
        Sheet again;
        again.page = sheet.page;
        Ended second;
        REQUIRE(job.start(again.page, bands(100, 0), again.consumer(), second.handler()));
        REQUIRE(pump(scheduler, [&] { return second.times > 0; }));
        CHECK(second.ok());
        CHECK(again.rowsSeen() == 1000);
        CHECK(again.wrongPixels == 0);
    }
}

TEST_CASE("raster job cancelled waits for the consumer it is in the middle of", "[core][render][rasterjob][A-18]")
{
    // `done` closes the file. It must not be called while the consumer is still writing to it.
    Engine engine;
    RenderScheduler scheduler(factoryFor(engine), nullptr);
    PageRasterJob job(scheduler);
    Ended ended;
    std::atomic<bool> inside{false};
    std::atomic<bool> leave{false};
    std::atomic<int> entered{0};
    REQUIRE(job.start(pageOf(10, 100), bands(100, 0),
                      [&](const RasterImage&, int) -> Status {
                          ++entered;
                          inside = true;
                          while (!leave.load()) std::this_thread::yield();
                          inside = false;
                          return Status{};
                      },
                      ended.handler()));
    // One band with the consumer, and one waiting for it.
    REQUIRE(pump(scheduler, [&] { return inside.load() && engine.calls().size() == 2 && scheduler.runningCount() == 0; }));
    scheduler.deliverReady();
    job.cancel();
    for (int i = 0; i < 50; ++i) {
        scheduler.deliverReady();
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    CHECK(ended.times == 0);
    CHECK(job.isRunning());
    CHECK(job.start(pageOf(10, 100), bands(100), [](const RasterImage&, int) { return Status{}; }, {}).error().messageKey
          == QLatin1String("error.render.busy"));
    leave = true;
    REQUIRE(pump(scheduler, [&] { return ended.times > 0; }));
    CHECK(ended.key() == QLatin1String("error.render.cancelled"));
    CHECK(entered.load() == 1);   // the band that was waiting was never begun
}

TEST_CASE("raster job ends with the consumer's own error, and calls it no more", "[core][render][rasterjob]")
{
    Engine engine;
    RenderScheduler scheduler(factoryFor(engine), nullptr);
    PageRasterJob job(scheduler);
    Ended ended;
    std::atomic<int> entered{0};
    REQUIRE(job.start(pageOf(10, 1000), bands(100, 0),
                      [&](const RasterImage&, int) -> Status {
                          if (++entered == 3) return Error{ErrorCode::IoFailure, QLatin1String("error.save.writeFailed"), QStringLiteral("full")};
                          return Status{};
                      },
                      ended.handler()));
    REQUIRE(pump(scheduler, [&] { return ended.times > 0; }));
    CHECK(ended.key() == QLatin1String("error.save.writeFailed"));
    REQUIRE(scheduler.waitForIdle(kMostMs));
    scheduler.deliverReady();
    CHECK(entered.load() == 3);
    CHECK(ended.times == 1);
}

TEST_CASE("raster job ends when the engine cannot draw the page, instead of waiting for it", "[core][render][rasterjob]")
{
    Engine engine;
    engine.failAt = 2;
    RenderScheduler scheduler(factoryFor(engine), nullptr);
    PageRasterJob job(scheduler);
    Sheet sheet;
    sheet.page = pageOf(10, 1000);
    Ended ended;
    REQUIRE(job.start(sheet.page, bands(100, 0), sheet.consumer(), ended.handler()));
    REQUIRE(pump(scheduler, [&] { return ended.times > 0; }));
    CHECK(ended.key() == QLatin1String("error.render.noSuchPage"));
    CHECK(sheet.rowsSeen() <= 20);
}

TEST_CASE("raster job ends when the document changes under it, whatever state its bands are in", "[core][render][rasterjob]")
{
    // Half a page drawn before an edit and half after is a page that never existed.
    Engine engine;
    RenderScheduler scheduler(factoryFor(engine), nullptr);
    PageRasterJob job(scheduler);
    Sheet sheet;
    sheet.page = pageOf(10, 1000);
    Ended ended;
    engine.hold(4);
    REQUIRE(job.start(sheet.page, bands(100, 0), sheet.consumer(), ended.handler()));
    REQUIRE(pump(scheduler, [&] { return engine.calls().size() == 5 && scheduler.pendingCount() == 1; }));
    const Revision next = Revision::initial().next();

    SECTION("an edit of the whole document")
    {
        scheduler.documentChanged(kDoc, Scope::wholeDocument(), next);
    }
    SECTION("an edit of another page: what is in hand is kept, and the next band is at a revision that is gone")
    {
        scheduler.documentChanged(kDoc, Scope::page(7), next);
    }
    SECTION("the layers the screen hides")
    {
        scheduler.setLayerView(kDoc, {12});
    }
    SECTION("a page command that moves the page")
    {
        scheduler.documentChanged(kDoc, Scope::pageCommand(*PageMap::move(10, {0}, 5)), next);
    }
    engine.release();
    REQUIRE(pump(scheduler, [&] { return ended.times > 0; }));
    CHECK(ended.key() == QLatin1String("error.render.pageChanged"));
    CHECK(ended.status->error().context == QStringLiteral("1"));
    CHECK(sheet.wrongPixels == 0);
    CHECK(sheet.rowsSeen() < 1000);
    CHECK(ended.times == 1);
}

TEST_CASE("raster job ends when its document is closed, and another document's closing is nothing to it",
          "[core][render][rasterjob]")
{
    Engine engine;
    RenderScheduler scheduler(factoryFor(engine), nullptr);
    PageRasterJob job(scheduler);
    Sheet sheet;
    sheet.page = pageOf(10, 1000);
    Ended ended;
    engine.hold(4);
    REQUIRE(job.start(sheet.page, bands(100, 0), sheet.consumer(), ended.handler()));
    REQUIRE(pump(scheduler, [&] { return engine.calls().size() == 5 && scheduler.pendingCount() == 1; }));
    scheduler.cancelDocument(kOther);
    scheduler.deliverReady();
    CHECK(ended.times == 0);

    scheduler.cancelDocument(kDoc);
    engine.release();
    REQUIRE(pump(scheduler, [&] { return ended.times > 0; }));
    CHECK(ended.key() == QLatin1String("error.render.documentClosed"));
    CHECK(engine.calls().size() == 5);
}

TEST_CASE("raster job asks again for a band the full queue dropped", "[core][render][rasterjob]")
{
    // A prefetch that fills the queue drops the least urgent job in it, which is always a band.
    Engine engine;
    RenderScheduler::Config config;
    config.maxPending = 2;
    RenderScheduler scheduler(factoryFor(engine), nullptr, config);
    PageRasterJob job(scheduler);
    Sheet sheet;
    sheet.page = pageOf(10, 100);
    Ended ended;
    engine.hold(2);
    REQUIRE(job.start(sheet.page, bands(100, 0), sheet.consumer(), ended.handler()));
    REQUIRE(pump(scheduler, [&] { return engine.calls().size() == 3 && scheduler.pendingCount() == 1; }));
    for (int x = 0; x < 2; ++x) {
        RenderRequest tile = pageOf(8, 8, 5, kOther);
        tile.tile.x = x * 8;
        scheduler.enqueue(tile, RenderPriority::Visible);
    }
    CHECK(scheduler.stats().droppedOverflow == 1);
    engine.release();
    REQUIRE(pump(scheduler, [&] { return ended.times > 0; }));
    CHECK(ended.ok());
    CHECK(sheet.rowsSeen() == 100);
    CHECK(sheet.outOfOrder == 0);
    CHECK(sheet.wrongPixels == 0);
}

TEST_CASE("raster job keeps page order when bands come back out of it", "[core][render][rasterjob]")
{
    // With more than one worker the second band can finish first (`Config::workerCount`, a knob the product leaves at 1).
    for (int round = 0; round < 20; ++round) {
        Engine engine;
        RenderScheduler::Config config;
        config.workerCount = 4;
        RenderScheduler scheduler(factoryFor(engine), nullptr, config);
        PageRasterJob job(scheduler);
        Sheet sheet;
        sheet.page = pageOf(10, 400);
        Ended ended;
        PageRasterJob::Options options = bands(100, 0);
        options.inHand = 8;
        REQUIRE(job.start(sheet.page, options, sheet.consumer(), ended.handler()));
        REQUIRE(pump(scheduler, [&] { return ended.times > 0; }));
        CHECK(ended.ok());
        CHECK(sheet.outOfOrder == 0);
        CHECK(sheet.wrongPixels == 0);
        CHECK(sheet.rowsSeen() == 400);
    }
}

TEST_CASE("raster job draws the next page from inside the last one's done", "[core][render][rasterjob]")
{
    Engine engine;
    RenderScheduler scheduler(factoryFor(engine), nullptr);
    PageRasterJob job(scheduler);
    std::vector<int> pages;
    int failures = 0;
    std::function<void(int)> draw = [&](int page) {
        if (page == 5) return;
        const Status started = job.start(pageOf(10, 100, page), bands(300), [](const RasterImage&, int) { return Status{}; },
                                         [&, page](const Status& status) {
                                             if (!status) ++failures;
                                             pages.push_back(page);
                                             draw(page + 1);
                                         });
        if (!started) ++failures;
    };
    draw(0);
    REQUIRE(pump(scheduler, [&] { return pages.size() == 5 && !job.isRunning(); }));
    CHECK(pages == std::vector<int>{0, 1, 2, 3, 4});
    CHECK(failures == 0);
}

TEST_CASE("raster job refuses what it cannot draw, and is not running afterwards", "[core][render][rasterjob]")
{
    Engine engine;
    RenderScheduler scheduler(factoryFor(engine), nullptr);
    PageRasterJob job(scheduler);
    Ended ended;
    RenderRequest noRevision = pageOf(10, 100);
    noRevision.revision = Revision{};
    CHECK(job.start(noRevision, {}, [](const RasterImage&, int) { return Status{}; }, ended.handler()).error().messageKey
          == QLatin1String("error.render.badRequest"));
    CHECK(job.start(pageOf(10, 0), {}, [](const RasterImage&, int) { return Status{}; }, ended.handler()).error().messageKey
          == QLatin1String("error.render.badRequest"));
    CHECK_FALSE(job.start(pageOf(10, 100), {}, {}, ended.handler()));
    CHECK_FALSE(job.isRunning());
    job.cancel();   // nothing to cancel, and nothing is called for it
    scheduler.deliverReady();
    CHECK(ended.times == 0);
    CHECK(engine.calls().empty());
}

TEST_CASE("raster job destroyed in the middle of a page waits for its consumer and calls nothing", "[core][render][rasterjob]")
{
    Engine engine;
    RenderScheduler scheduler(factoryFor(engine), nullptr);
    Ended ended;
    std::atomic<bool> inside{false};
    std::atomic<int> finished{0};
    {
        const auto owned = std::make_unique<PageRasterJob>(scheduler);   // on the heap, where the sanitizer's job sees a use after it
        PageRasterJob& job = *owned;
        REQUIRE(job.start(pageOf(10, 1000), bands(100, 0),
                          [&](const RasterImage&, int) -> Status {
                              inside = true;
                              std::this_thread::sleep_for(std::chrono::milliseconds(20));
                              ++finished;
                              inside = false;
                              return Status{};
                          },
                          ended.handler()));
        REQUIRE(pump(scheduler, [&] { return inside.load(); }));
    }
    CHECK_FALSE(inside.load());
    const int after = finished.load();
    const long long asked = scheduler.stats().enqueued;
    REQUIRE(scheduler.waitForIdle(kMostMs));
    scheduler.deliverReady();   // the consumer's last word, for a job that is gone
    scheduler.deliverReady();
    CHECK(scheduler.stats().enqueued == asked);   // a job that answered it would have asked for its next band
    CHECK(finished.load() == after);
    CHECK(ended.times == 0);
}

// ============================================================================================================
// The scheduler's half: a consumer is answered once for each ticket
// ============================================================================================================

namespace {

struct Answers {
    std::vector<std::pair<std::uint64_t, ConsumedFate>> seen;
    std::vector<std::thread::id> threads;
    RenderScheduler::ConsumedHandler handler()
    {
        return [this](RenderTicket ticket, const ConsumedTile& tile) {
            seen.emplace_back(ticket.id, tile.fate);
            threads.push_back(std::this_thread::get_id());
        };
    }
    std::vector<ConsumedFate> of(RenderTicket ticket) const
    {
        std::vector<ConsumedFate> out;
        for (const auto& [id, fate] : seen)
            if (id == ticket.id) out.push_back(fate);
        return out;
    }
};

RenderRequest tileAt(int page, int x = 0, DocumentHandle document = kDoc)
{
    RenderRequest request = pageOf(8, 8, page, document);
    request.tile.x = x * 8;
    return request;
}

using Fates = std::vector<ConsumedFate>;

} // namespace

TEST_CASE("render scheduler answers a bypassing ticket once, and no other", "[core][render][consumed]")
{
    Engine engine;
    RenderScheduler scheduler(factoryFor(engine), nullptr);
    Answers answers;
    scheduler.subscribeConsumed(answers.handler());
    scheduler.pause();
    const RenderTicket shown = scheduler.enqueue(tileAt(0), RenderPriority::Visible);
    const RenderTicket alone = scheduler.enqueue(tileAt(1), RenderPriority::Background, CachePolicy::Bypass);
    const RenderTicket joined = scheduler.enqueue(tileAt(0), RenderPriority::Background, CachePolicy::Bypass);
    const RenderTicket given = scheduler.enqueue(tileAt(1), RenderPriority::Background, CachePolicy::Bypass);
    scheduler.cancel(given);
    scheduler.resume();
    REQUIRE(scheduler.waitForIdle(kMostMs));
    CHECK(scheduler.deliverReady() == 2);
    CHECK(answers.of(alone) == Fates{ConsumedFate::Drawn});
    CHECK(answers.of(joined) == Fates{ConsumedFate::Drawn});
    CHECK(answers.of(shown).empty());
    CHECK(answers.of(given).empty());
    for (const std::thread::id thread : answers.threads) CHECK(thread == std::this_thread::get_id());
}

TEST_CASE("render scheduler tells a consumer why there will be no tile", "[core][render][consumed]")
{
    Engine engine;
    RenderScheduler::Config config;
    config.maxPending = 3;
    RenderScheduler scheduler(factoryFor(engine), nullptr, config);
    Answers answers;
    scheduler.subscribeConsumed(answers.handler());
    int wakes = 0;
    scheduler.setWakeHandler([&] { ++wakes; });
    scheduler.pause();
    const RenderTicket first = scheduler.enqueue(tileAt(0), RenderPriority::Background, CachePolicy::Bypass);
    const RenderTicket second = scheduler.enqueue(tileAt(1), RenderPriority::Background, CachePolicy::Bypass);

    SECTION("its page is changed by an edit; the other's is kept")
    {
        scheduler.documentChanged(kDoc, Scope::page(1), Revision::initial().next());
        CHECK(wakes > 0);   // or nothing would ever pump: no worker has anything to finish
        scheduler.deliverReady();
        CHECK(answers.of(second) == Fates{ConsumedFate::Changed});
        CHECK(answers.of(first).empty());
        scheduler.resume();
        REQUIRE(scheduler.waitForIdle(kMostMs));
        scheduler.deliverReady();
        CHECK(answers.of(first) == Fates{ConsumedFate::Drawn});   // at the revision it was re-keyed to
    }
    SECTION("its page is deleted; the other's moves, and is answered from where it went")
    {
        scheduler.documentChanged(kDoc, Scope::pageCommand(*PageMap::removal(4, {0})), Revision::initial().next());
        CHECK(wakes > 0);
        scheduler.deliverReady();
        CHECK(answers.of(first) == Fates{ConsumedFate::Changed});
        scheduler.resume();
        REQUIRE(scheduler.waitForIdle(kMostMs));
        scheduler.deliverReady();
        CHECK(answers.of(second) == Fates{ConsumedFate::Drawn});
        REQUIRE_FALSE(engine.calls().empty());
        CHECK(engine.calls().front().pageIndex == 0);
    }
    SECTION("the layer view changes")
    {
        scheduler.setLayerView(kDoc, {3});
        CHECK(wakes > 0);
        scheduler.deliverReady();
        CHECK(answers.of(first) == Fates{ConsumedFate::Changed});
        CHECK(answers.of(second) == Fates{ConsumedFate::Changed});
    }
    SECTION("the document is closed")
    {
        scheduler.cancelDocument(kDoc);
        CHECK(wakes > 0);
        scheduler.deliverReady();
        CHECK(answers.of(first) == Fates{ConsumedFate::Failed});
        CHECK(answers.of(second) == Fates{ConsumedFate::Failed});
        // ... and closing it again takes nothing back: an answer already queued is not a tile of the document's.
        scheduler.cancelDocument(kDoc);
        scheduler.deliverReady();
        CHECK(answers.seen.size() == 2);
    }
    SECTION("everything is cancelled by somebody else")
    {
        scheduler.cancelAll();
        CHECK(wakes > 0);
        scheduler.deliverReady();
        CHECK(answers.of(first) == Fates{ConsumedFate::Failed});
        CHECK(answers.of(second) == Fates{ConsumedFate::Failed});
    }
    SECTION("the queue is full")
    {
        scheduler.enqueue(tileAt(2, 0, kOther), RenderPriority::Visible);
        scheduler.enqueue(tileAt(2, 1, kOther), RenderPriority::Visible);
        scheduler.deliverReady();
        CHECK(answers.of(first) == Fates{ConsumedFate::Dropped});
        CHECK(answers.of(second).empty());
    }
}

TEST_CASE("render scheduler tells a consumer whose tile was running or finished when the document changed",
          "[core][render][consumed]")
{
    Engine engine;
    RenderScheduler scheduler(factoryFor(engine), nullptr);
    Answers answers;
    scheduler.subscribeConsumed(answers.handler());
    const RenderTicket finished = scheduler.enqueue(tileAt(0), RenderPriority::Background, CachePolicy::Bypass);
    REQUIRE(scheduler.waitForIdle(kMostMs));   // finished, and not delivered
    engine.hold(1);
    const RenderTicket running = scheduler.enqueue(tileAt(1), RenderPriority::Background, CachePolicy::Bypass);
    REQUIRE(engine.waitForCalls(2));
    ConsumedFate expected = ConsumedFate::Changed;
    SECTION("an edit") { scheduler.documentChanged(kDoc, Scope::wholeDocument(), Revision::initial().next()); }
    SECTION("a page command") { scheduler.documentChanged(kDoc, Scope::pageCommand(*PageMap::move(4, {3}, 0)), Revision::initial().next()); }
    SECTION("the layer view") { scheduler.setLayerView(kDoc, {3}); }
    SECTION("the document closed")
    {
        scheduler.cancelDocument(kDoc);
        expected = ConsumedFate::Failed;
    }
    engine.release();
    REQUIRE(scheduler.waitForIdle(kMostMs));
    scheduler.deliverReady();
    CHECK(answers.of(finished) == Fates{expected});
    CHECK(answers.of(running) == Fates{expected});
}

TEST_CASE("render scheduler answers both consumers of two jobs a change makes one", "[core][render][consumed]")
{
    // A tile asked for at the new revision before the scheduler is told of it, and the same tile still queued at the old.
    Engine engine;
    RenderScheduler scheduler(factoryFor(engine), nullptr);
    Answers answers;
    scheduler.subscribeConsumed(answers.handler());
    scheduler.pause();
    const Revision next = Revision::initial().next();
    RenderRequest ahead = tileAt(2);
    ahead.revision = next;
    SECTION("an edit that does not reach the tile")
    {
        const RenderTicket old = scheduler.enqueue(tileAt(2), RenderPriority::Background, CachePolicy::Bypass);
        const RenderTicket newer = scheduler.enqueue(ahead, RenderPriority::Background, CachePolicy::Bypass);
        scheduler.documentChanged(kDoc, Scope::page(7), next);
        CHECK(scheduler.pendingCount() == 1);
        scheduler.resume();
        REQUIRE(scheduler.waitForIdle(kMostMs));
        scheduler.deliverReady();
        CHECK(answers.of(old) == Fates{ConsumedFate::Drawn});
        CHECK(answers.of(newer) == Fates{ConsumedFate::Drawn});
    }
    SECTION("a page command that brings the tile's page to where the other was asked for")
    {
        // Page 1 goes to the end, so the fourth page stands third, where a tile was already asked for at the new revision.
        // WHAT THIS DOES NOT SAY: that the joined tile is the right page's. Asked for before the scheduler is told of the
        // command, it is moved with the old ones; nothing in the product asks in that moment.
        const RenderTicket old = scheduler.enqueue(tileAt(3), RenderPriority::Background, CachePolicy::Bypass);
        ahead.pageIndex = 2;
        const RenderTicket newer = scheduler.enqueue(ahead, RenderPriority::Background, CachePolicy::Bypass);
        const std::optional<PageMap> moved = PageMap::move(4, {0}, 3);
        REQUIRE(moved);
        scheduler.documentChanged(kDoc, Scope::pageCommand(*moved), next);
        CHECK(scheduler.stats().coalesced == 1);
        scheduler.resume();
        REQUIRE(scheduler.waitForIdle(kMostMs));
        scheduler.deliverReady();
        CHECK(answers.of(old) == Fates{ConsumedFate::Drawn});
        CHECK(answers.of(newer) == Fates{ConsumedFate::Drawn});
    }
}

TEST_CASE("render scheduler runs a call on the pumping thread, in order, and wakes the pump for it", "[core][render][consumed]")
{
    Engine engine;
    RenderScheduler scheduler(factoryFor(engine), nullptr);
    std::atomic<int> wakes{0};
    scheduler.setWakeHandler([&] { ++wakes; });
    std::vector<int> order;
    std::thread::id ranOn;
    std::thread other([&] {
        for (int i = 0; i < 3; ++i) {
            scheduler.callOnPump([&, i] {
                order.push_back(i);
                ranOn = std::this_thread::get_id();
            });
        }
    });
    other.join();
    CHECK(wakes.load() == 3);
    CHECK(order.empty());
    scheduler.cancelDocument(kDoc);   // no document's, so closing one does not take it
    CHECK(scheduler.deliverReady() == 0);   // and it is not a result
    CHECK(order == std::vector<int>{0, 1, 2});
    CHECK(ranOn == std::this_thread::get_id());
    scheduler.deliverReady();
    CHECK(order.size() == 3);
}

TEST_CASE("render scheduler does not join a tile asked for again to the cancelled one still in the engine",
          "[core][render][S8-I-13]")
{
    // Stage 8 guide I-13. A tile that scrolls out of view is cancelled, and one scrolled straight back is asked for
    // again -- while the first is still being drawn. It joined that job, and was dropped with it.
    Engine engine;
    RenderScheduler scheduler(factoryFor(engine), nullptr);
    int delivered = 0;
    scheduler.subscribeReady([&](const RenderRequest&, const RasterImage&) { ++delivered; });
    engine.hold(0);
    const RenderTicket first = scheduler.enqueue(tileAt(0), RenderPriority::Visible);
    REQUIRE(engine.waitForCalls(1));
    scheduler.cancel(first);
    REQUIRE(scheduler.enqueue(tileAt(0), RenderPriority::Visible).isValid());
    engine.release();
    REQUIRE(scheduler.waitForIdle(kMostMs));
    scheduler.deliverReady();
    CHECK(delivered == 1);
    CHECK(engine.calls().size() == 2);
}
