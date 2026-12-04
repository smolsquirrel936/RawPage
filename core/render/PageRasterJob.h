// core/render/PageRasterJob -- how a page leaves the program as pixels: in BANDS. Stage 8 T2
// (`Stage8-SaveExport-Plan.md` D8-20; guide A-17, A-18 and the verdict of §3.1).
//
// A page at 600 dpi is 35 million pixels. Drawn as one job it is 140 MB held at once and 35 to 140 ms in which the
// one engine thread answers nobody; a person still reading waits for it. So a page is asked for in bands of whole
// rows, at `Background`, past the cache, at most two in hand at a time, and each is given to the caller on a thread
// of the job's own -- where an encoder or a printer may take as long as it likes without holding the thread that
// paints, and the next band is not asked for until it has finished with one.
//
// -------------------------------------------------------------------------------------------
// A BAND IS A MILLION PIXELS, NOT A TILE, AND THAT WAS MEASURED (2026-12-04)
// -------------------------------------------------------------------------------------------
// The engine does the whole page's fixed work again for every region: it parses the content, builds every
// annotation's appearance and decodes every picture. For a scanned page that is 22 ms whatever the band's size, so a
// tile's 65,536 pixels -- 540 bands for an A4 page at 600 dpi -- took 11.7 s where the page drawn whole takes 0.13.
// At 1,048,576 pixels it is 34 bands and 0.85 s; an ordinary page costs what it costs whole, and the longest band of
// the pages A2 is read on is 10 ms. Keeping the page loaded between bands was tried and gains nothing: the engine decodes again.
//
// -------------------------------------------------------------------------------------------
// A BAND IS DRAWN WITH A MARGIN, WHICH IS THROWN AWAY (the same day)
// -------------------------------------------------------------------------------------------
//   * ONE ROW above and below, always. Cut exactly at its edge, a band's first and last rows come out up to 142
//     levels from the same page drawn whole -- glyph edges, and a picture being enlarged. With one row more each
//     side the pictures are exact.
//   * THE TALLEST PATTERN CELL of the page, where it has tiling patterns: `Options::marginRows`. The engine lays a
//     pattern's cells out in one of two ways, by whether a cell fits the part of the object the region cuts, and the
//     two do not line up: a band that cut a patterned rectangle drew its pattern out of step with the next one's.
//     With a cell's height more each side, every band lays them out as the whole page does. The job cannot see a
//     page's patterns; its caller says.
// WHAT THE MARGIN DOES NOT REMOVE: the engine clips a path to the region before it fills it, and a clipped edge's
// coverage rounds differently, so an anti-aliased pixel may be a level or two from the whole page's (guide A-17 has
// the figures). The viewer's tiles are drawn by the same engine and have all of this and no margin.
//
// -------------------------------------------------------------------------------------------
// THE CONTRACT
// -------------------------------------------------------------------------------------------
// Everything but the consumer is called on the PUMPING thread, the one that calls `RenderScheduler::deliverReady()`.
// `start` refuses while a page is going. The consumer is called on the job's own thread, one band at a time, top to
// bottom, every row once and no row of a margin; answering an error ends the page with it. `done` is called exactly
// once for each page `start` accepted, from inside a `deliverReady()`, and never while the consumer is running or
// before its last call has returned. It may start the next page; it may not destroy the job.
//
// A PAGE IS DRAWN AT ONE REVISION. Where the document, or the layers the screen hides, move on while the page is
// going, the page ends with `error.render.pageChanged`: half of it drawn before an edit and half after would be a
// page that never existed. The caller asks for it again, at the revision and the index it has now.
//
// `cancel` lets the band in the engine and the band in the consumer finish and starts nothing else. Destroying the
// job does the same, waits for the consumer, and calls nothing.

#ifndef RAWPAGE_CORE_RENDER_PAGERASTERJOB_H
#define RAWPAGE_CORE_RENDER_PAGERASTERJOB_H

#include "core/Result.h"
#include "core/backend.h"
#include "core/render/RenderRequest.h"
#include "core/render/RenderScheduler.h"

#include <condition_variable>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <thread>

namespace rawpage::core::render {

class PageRasterJob {
public:
    struct Options {
        // The pixels one engine job draws, its margin included. Never fewer than one row, nor than the rows that keep
        // half of what is drawn: a margin larger than the band would draw each row many times over.
        int bandPixels = 1 << 20;
        int marginRows = 1;
        // Bands asked for and not yet finished with. Two keep the engine and the consumer both busy.
        int inHand = 2;
    };

    // ON THE JOB'S THREAD. `rows` is as wide as what was asked for; `firstRow` counts from its top.
    using Consumer = std::function<Status(const RasterImage& rows, int firstRow)>;
    using Done = std::function<void(const Status&)>;

    explicit PageRasterJob(RenderScheduler& scheduler);
    ~PageRasterJob();
    PageRasterJob(const PageRasterJob&) = delete;
    PageRasterJob& operator=(const PageRasterJob&) = delete;

    // `page.tile` is what to draw: the whole page (`TileGrid::pageBounds`) or a rectangle of it, at `page.deviceScale`.
    // The revision, the layer view and the unsaved rotation are the document's as they are now, as a view's are.
    Status start(const RenderRequest& page, const Options& options, Consumer consumer, Done done);
    bool isRunning() const noexcept { return running_; }
    void cancel();

    // The rows each band of a page `width` pixels wide hands over, its margin not counted.
    static int bandRows(int width, const Options& options) noexcept;

private:
    struct Asked {
        RenderTicket ticket;
        int firstRow = 0;   // of what is handed over
        int rows = 0;
        std::optional<RasterImage> image;
    };
    struct Handed {
        RasterImage image;
        int firstRow = 0;
        int rows = 0;
        int skip = 0;   // margin rows above
    };

    void ask(Asked& band);
    void fill();
    void onTile(RenderTicket ticket, const ConsumedTile& tile);
    void onConsumed(const Status& status);
    void end(const Status& status);
    void endIfIdle();
    void workerLoop();

    RenderScheduler& scheduler_;
    RenderScheduler::SubscriptionToken subscription_ = 0;

    // The pumping thread's alone.
    bool running_ = false;
    std::optional<Status> ending_;   // how the page ends, once the consumer has let go
    RenderRequest page_;
    Options options_;
    Done done_;
    int bandRows_ = 0;
    int nextRow_ = 0;
    std::deque<Asked> asked_;        // in page order
    int handed_ = 0;                 // with the consumer, or waiting for it
    std::shared_ptr<bool> alive_;    // false once this is gone: what a call still queued on the pump looks at

    // Shared with the consumer's thread.
    std::mutex mutex_;
    std::condition_variable work_;
    std::deque<Handed> queue_;
    Consumer consumer_;
    bool refused_ = false;   // the consumer answered an error: it is not called for what was already waiting
    bool stopping_ = false;
    std::thread worker_;
};

} // namespace rawpage::core::render

#endif // RAWPAGE_CORE_RENDER_PAGERASTERJOB_H
