// core/render/RenderScheduler -- what gets rasterized, in what order, and what stops. Stage 2 T11,
// plan 5.3.
//
// ===========================================================================================
// I-05 IS CLOSED HERE, AND THE ARRANGEMENT IS **ONE RENDER THREAD WITH A QUEUE**
// ===========================================================================================
// Decision D2-9 said the tile pipeline holds no PDFium type and that `PdfiumRasterizer` is
// "thread-confined per worker". The first half stands. **The second half was measured false at
// T3** (issue I-05 in the Stage 2 guide's 8): what PDFium shares between threads is process-global
// -- its font mapper and its glyph caches -- so eight workers with a document and a page EACH
// corrupt the heap, and two are enough to do it. Confining a document to a worker confines the
// wrong thing.
//
// D2-9 named two arrangements that both keep D10's actual promise -- *the UI thread never parses or
// rasterizes* -- and left the choice to this task. **The choice is one render thread**, and it is
// made on the measurement rather than on taste:
//
//   * Eight workers behind the process-wide engine lock retire **1.05x** the tiles per second of
//     one worker (T3, `rawpage_bench_render`). The parallelism buys 5 %.
//   * Per-tile p95 is **0.532 ms against a 16.667 ms frame budget**. The engine is not the
//     bottleneck, so 5 % of it is not worth a concurrency bug.
//   * One consumer makes cancellation -- which plan 5.3 calls *the feature* -- provable rather than
//     probable, and makes PDFium's single-threadedness structural rather than a discipline every
//     future caller has to remember.
//
// **`Config::workerCount` still exists and still works**, defaulting to 1. It is kept for two
// reasons that are not hedging: T18 re-measures A2 through this pipeline and must be able to walk
// the worker count without a rebuild, and a future non-PDFium rasterizer (Stage 16's OCR is the
// nearest) is not bound by I-05. Each worker gets its OWN `IPageRasterizer` from the factory, which
// is what guide case A-45 already exercises -- and every one of them still serializes inside
// `pdf/render/PdfiumInit`'s engine lock, which is correct under either arrangement.
//
// ===========================================================================================
// DELIVERY IS ON THE PUMPING THREAD, AND NOTHING IS EVER CALLED FROM A WORKER
// ===========================================================================================
// A finished tile goes into a completion queue. `deliverReady()` -- called by the UI thread --
// drains it, inserts into the cache and calls the subscribers. A worker's only outward call is the
// WAKE handler, which takes no data and exists so the UI can post itself an event instead of
// polling; `ui/viewer/TilePresenter` (T13) wires it to a queued invocation.
//
// That is a stronger statement than "delivery is on the UI thread" and it is the one a test can
// assert: **no subscriber is ever entered from a worker thread**, which the suite checks by
// recording the thread id at every callback. It is also what makes `RenderCache` safe without a
// lock -- the cache is touched only from the pumping thread (`RenderCache.h`).
//
// Convention 10 (`CLAUDE.md`) in its threaded form: a `PageView` closed with four tiles in flight
// is Stage 1's I-12 with a thread in it. The destructor stops and JOINS before anything else is
// destroyed, and a subscription is removed by token rather than by hoping the lambda outlives
// nothing.
//
// ===========================================================================================
// STAGE 5 T2: A SECOND KIND OF JOB ON THE SAME THREAD (D5-3), AND A FOURTH LANE
// ===========================================================================================
// Text extraction is engine work, so it runs HERE -- on the one render thread, under the same
// engine lock -- as a job of its own kind beside the raster requests. A second thread that took the
// engine lock page by page would hold it for a whole page's text parse while a visible tile waited,
// and a mutex is not a priority queue: strict priority is what kept Stage 4's 900-page thumbnail
// pane from starving the page (D4-10), and a text job gets the same guarantee by being in the same
// queue. `Background`, below `Speculative`, is the lane for work nobody is watching -- an index
// build, a folder search, a comparison. A page a person is SELECTING on is asked for at `Visible`,
// because someone is waiting for it; that choice is the CALLER's (Stage 5 T5, T6), and this class
// only honours the lane it is given.
//
// **WHAT THIS DOES NOT GIVE: PREEMPTION.** A text job already inside PDFium runs to its end, as a
// speculative raster does, so one page's extraction time is the longest a visible tile can wait
// behind background work. That is the number Stage 5 T3 measures (D5-22), and why it is measured
// before any surface queues text here.
//
// What a text job is NOT: it is never looked up in or written to `RenderCache` (text is not tiles,
// and D5-4 keeps it out of the tile budget), it is never SUPERSEDED by `documentChanged()` (see
// `TextRequest`), and it is never reported to the latency probe, whose subject is the tile.
//
// ===========================================================================================
// STAGE 5 T8: A THIRD KIND -- THE ENGINE TASK (D5-12)
// ===========================================================================================
// Work for the engine thread that is neither a tile nor a page's text: the first is a document's
// SEARCH UNITS (`core/text/SearchUnit.h`), read part by part. Its caller hands over a callable that
// runs ON THE WORKER and keeps its own result -- the scheduler knows nothing of what the task reads --
// and is told on the pumping thread, by ticket, that it ran (`subscribeTasks`). Everything else is the
// text job's: the same queue and strict priority, the same tickets and cancellation, `cancelDocument()`
// reaching it in all three states, never cached, never superseded, never probed. **Not coalesced**: a
// task has no key to be equal by, so a caller that must not ask twice keeps its own record
// (`core/text/DocumentIndex` does). The task must take the engine lock itself, as every facade reader
// does, and **must be no longer than one page's work** -- strict priority is not preemption, so a long
// task is a visible tile's wait (`Tech-Stack-Plan.md` §3.3, *A2 at Stage 5*).
//
// ===========================================================================================
// STAGE 8 T2: A TILE SOMEBODY CONSUMES IS ANSWERED BY ITS TICKET, WHATEVER BECAME OF IT (D8-20)
// ===========================================================================================
// A tile on the screen that fails, is overtaken by an edit or is pushed out of a full queue is asked for again at
// the next paint, so nothing here reported it. A CONSUMER has no next paint: `core/render/PageRasterJob` waits for
// every band of a page, and one it never heard about would be an export that never ends. So every ticket asked for
// with `CachePolicy::Bypass` is answered ONCE, on the pumping thread, through `subscribeConsumed` -- with its
// pixels, or with why there will be none. By ticket and not by request, because a revision re-keys a queued tile
// and a page command moves it (S6 T4, S7 T3): what comes back may not be the request that was asked. A ticket its
// own holder cancelled is not answered.
//
// And `callOnPump`: a consumer's own thread hands a callable to the pumping thread through the same queue and the
// same wake, so one pump serves both and neither needs an event loop of its own.

#ifndef RAWPAGE_CORE_RENDER_RENDERSCHEDULER_H
#define RAWPAGE_CORE_RENDER_RENDERSCHEDULER_H

#include "core/WorkerThread.h"
#include "core/backend.h"
#include "core/doc/Revision.h"
#include "core/doc/Scope.h"
#include "core/render/RenderRequest.h"

#include <condition_variable>
#include <chrono>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <utility>
#include <vector>

namespace rawpage::core::text {
class PageTextModel;
}

namespace rawpage::core::render {

class RenderCache;

// Strict priority: a visible tile always goes before a prefetched one. Prefetch CAN starve while
// the user scrolls fast, and that is correct -- speculative work that runs instead of visible work
// is the defect, not the starvation.
enum class RenderPriority {
    Visible = 0,
    Prefetch = 1,
    Speculative = 2,   // a page the user has not reached; Stage 4's thumbnails
    Background = 3,    // Stage 5 (D5-3): text work nobody is watching -- an index, a folder, a diff
};

const char* renderPriorityName(RenderPriority priority) noexcept;

// ONE PAGE'S TEXT, asked of the engine thread -- Stage 5 T2, D5-3. Deliberately smaller than a
// `RenderRequest`, and the absences are the design:
//
//   * NO `Revision`. A page's text is in unrotated PAGE space (D5-2), so no rotation changes it, and
//     no annotation does either -- the engine RELOADS after an annotation edit (S6 T4, D6-2), but the
//     page's content is the same bytes -- so what a page's text is depends on the handle and the index
//     and on nothing a command up to Stage 6 can change. A revision here would make every rotation throw away a 900-page index build for
//     text that did not move. When a later stage's command changes a page's CONTENT, it is
//     `core/text/DocumentIndex` (T6) that drops the page by `Scope` -- the index is where text is
//     kept, so the index is where it goes stale.
//   * NO SCALE, NO FLAGS. Text has no resolution and no layers to hide.
//
// Its equality is what coalesces two asks for one page into one extraction, as two viewports over
// one tile share one rasterization.
//
// **AND AN EPOCH, since Stage 7 T3** (D7-3). A page command changes which page an index NAMES, so an ask for
// page 5 made before a move and one made after are asks for two different pages under one number. The asker
// -- `core/text/DocumentIndex`, the only one -- numbers its asks by the page commands it has seen, and a
// delivery from an older epoch is refused there rather than filed under the number's new page. Part of the
// equality, so two asks of different epochs never coalesce. Ignored by the extractor.
struct TextRequest {
    DocumentHandle document;
    int pageIndex = 0;
    std::uint64_t epoch = 0;

    bool isValid() const noexcept { return document.isValid() && pageIndex >= 0; }

    friend bool operator==(const TextRequest& a, const TextRequest& b) noexcept
    {
        return a.document == b.document && a.pageIndex == b.pageIndex && a.epoch == b.epoch;
    }
    friend bool operator!=(const TextRequest& a, const TextRequest& b) noexcept { return !(a == b); }
};

struct TextRequestHash {
    std::size_t operator()(const TextRequest& request) const noexcept
    {
        return std::hash<std::uint64_t>{}(request.document.id)
               ^ (static_cast<std::size_t>(request.pageIndex) * 0x9e3779b97f4a7c15ULL)
               ^ (static_cast<std::size_t>(request.epoch) << 17);
    }
};

// What a text job delivers: the page's model, SHARED and immutable -- `core/text/DocumentIndex`
// keeps it and a selection reads it, and neither should pay for a copy -- or the error that says
// why there is none. A FAILURE IS DELIVERED, unlike a raster's: a tile that fails is asked for
// again at the next paint, but a caller waiting on a page's text has nothing to repaint, and a
// failure it never heard about is a selection that never starts (guide case A-26).
using TextResult = Result<std::shared_ptr<const text::PageTextModel>>;

// WHETHER A TILE GOES THROUGH `RenderCache` -- Stage 5 T3, for decision D5-4. `Use` is every tile
// the viewer asks for: looked up before it is queued, inserted when it is delivered. `Bypass` is a
// tile somebody CONSUMES rather than shows -- the 72-dpi rasters a comparison diffs (D5-17) -- which
// D5-4 keeps out of the tile budget, because a 900-page comparison's rasters inserted into the cache
// would evict the page a person is reading for pixels nobody will look at twice. A bypassing tile
// is neither looked up nor inserted; it is still coalesced with an equal request, and if ANY holder
// of a coalesced job asked for `Use`, the result is cached.
enum class CachePolicy {
    Use,
    Bypass,
};

// What became of a tile asked for with `CachePolicy::Bypass` (Stage 8 T2, the header).
enum class ConsumedFate {
    Drawn,     // `image` holds it
    Failed,    // the engine could not draw it, or its document was closed: `error` says which
    Changed,   // the document moved on from the revision, or the layer view, it was asked at
    Dropped,   // the queue was full and this was the least urgent thing in it: ask again
};
struct ConsumedTile {
    ConsumedFate fate = ConsumedFate::Drawn;
    RasterImage image;
    Error error;
};

// A ticket for one caller's interest in one tile. Deliberately NOT the request: two viewports over
// one tile coalesce into one rasterization and get two handles, so that either can cancel without
// cancelling the other's work.
struct RenderTicket {
    std::uint64_t id = 0;

    bool isValid() const noexcept { return id != 0; }
    friend bool operator==(RenderTicket a, RenderTicket b) noexcept { return a.id == b.id; }
    friend bool operator!=(RenderTicket a, RenderTicket b) noexcept { return a.id != b.id; }
};

class RenderScheduler {
public:
    // One rasterizer per worker (see the header). A factory rather than an instance, because
    // sharing one across threads is exactly what I-05 says must not happen.
    using RasterizerFactory = std::function<std::unique_ptr<IPageRasterizer>()>;

    // Stage 5 T2 (D5-3). One per worker, made ON the worker, for the rasterizer's reason. Null is
    // legitimate -- every suite and bench before Stage 5 builds a scheduler with no text -- and a
    // text job run without one is DELIVERED as a failure naming the interface, never dropped.
    using TextExtractorFactory = std::function<std::unique_ptr<ITextExtractor>()>;

    // Called from `deliverReady()`, on the pumping thread, never from a worker -- the tile rule.
    using TextReadyHandler = std::function<void(const TextRequest&, const TextResult&)>;

    // Called from `deliverReady()`, on the pumping thread, never from a worker.
    using ReadyHandler = std::function<void(const RenderRequest&, const RasterImage&)>;

    // STAGE 8 GUIDE I-16. A tile an edit reached WHILE THE ENGINE DREW IT: its pixels are at least as new as its request's
    // revision, and older than the document's -- a better picture of that place than any held before it, and not the one
    // asked for now. It went to nobody before, and while edits landed faster than such a tile is drawn, nothing of the
    // edited place reached the screen until they stopped. Handed here, on the pumping thread, once, under its own (old)
    // revision; never to the ready subscribers, never into the cache, never to the latency probe, never as a consumer's
    // tile. Not for a page COMMAND's supersession: which page the engine drew then cannot be said.
    using OutdatedHandler = std::function<void(const RenderRequest&, const RasterImage&)>;

    // Stage 5 T8 (the header). The task runs ON THE WORKER; the handler, on the pumping thread, is told
    // which ticket's task has run. A task cancelled before it started never runs; one cancelled while
    // running is not reported.
    using EngineTask = std::function<void()>;
    using TaskDoneHandler = std::function<void(RenderTicket)>;

    // Stage 8 T2 (the header). Called from `deliverReady()`, once for each `Bypass` ticket not cancelled.
    using ConsumedHandler = std::function<void(RenderTicket, const ConsumedTile&)>;

    // Called FROM A WORKER, carrying nothing: "there is something to deliver". It must be safe to
    // call from another thread and must not touch the scheduler -- post an event and return.
    using WakeHandler = std::function<void()>;

    using SubscriptionToken = std::uint64_t;

    // A MEASUREMENT HOOK, AND NOTHING IN THE PRODUCT INSTALLS ONE -- S4 T14 (D4-16). Called from
    // `deliverReady()`, once per delivered tile, with the lane it waited in and the milliseconds
    // from `enqueue()` to that delivery: the QUEUED LATENCY, which is the quantity A2's product
    // figure names (`Tech-Stack-Plan.md` §3.3) and the one T2's bench measured by timing its own
    // enqueues.
    //
    // It exists because T14 cannot do that. T2 issued the request pattern itself and could stamp
    // it; T14's subject is *the shipped widgets issuing it*, and `ui/viewer/TilePresenter` calls
    // `enqueue()` where no bench can reach. Without a hook here the figure the verdict rests on
    // could only ever be measured from a harness that is not the product -- which is the exact
    // gap between the probe and the product that D2-1 exists to stop us confusing.
    //
    // This is the same call T11 made for its lane counters and for the same stated reason: a claim
    // that cannot be observed from outside gets an observation rather than a comment. Null by
    // default, checked once per delivered tile, and it costs one `steady_clock::now()` per enqueue
    // whether or not anybody is listening -- which is under the noise of the rasterization it is
    // timing and is not worth a branch to avoid.
    using LatencyProbe = std::function<void(RenderPriority lane, double queuedMs)>;

    struct Config {
        // ONE. See the header for the measurement behind it. `performance/renderWorkers` (T15)
        // writes this, and until that row exists this is the default's only home.
        int workerCount = 1;

        // A bound on the queue, so a runaway prefetch cannot grow it without limit. When it is
        // full the LOWEST-priority pending job is dropped to make room, because refusing the new
        // one would mean refusing a visible tile in favour of a speculative one.
        std::size_t maxPending = 4096;
    };

    // `cache` may be null. When it is not, the scheduler looks a request up before queueing it and
    // inserts every completed tile -- both on the pumping thread, which is what keeps the cache
    // single-threaded.
    //
    // Two constructors rather than one with a defaulted `Config`: a nested class's default member
    // initializers are not available inside the enclosing class's own definition, so
    // `Config config = {}` in this signature does not compile -- a C++ rule that costs one line
    // here and reads as a puzzle if it is met without the explanation.
    RenderScheduler(RasterizerFactory factory, TextExtractorFactory textFactory, RenderCache* cache,
                    Config config);
    RenderScheduler(RasterizerFactory factory, RenderCache* cache, Config config)
        : RenderScheduler(std::move(factory), nullptr, cache, config)
    {
    }
    RenderScheduler(RasterizerFactory factory, RenderCache* cache)
        : RenderScheduler(std::move(factory), nullptr, cache, Config{})
    {
    }
    ~RenderScheduler();

    RenderScheduler(const RenderScheduler&) = delete;
    RenderScheduler& operator=(const RenderScheduler&) = delete;

    // An invalid request is refused with an invalid ticket rather than queued: D2-12's `isValid()`
    // exists so a request with no real `Revision` cannot become a cache key, and queueing one would
    // spend a rasterization to produce a tile nothing can ever find again.
    RenderTicket enqueue(const RenderRequest& request, RenderPriority priority,
                         CachePolicy cachePolicy = CachePolicy::Use);

    // ONE PAGE'S TEXT, on the engine thread (Stage 5 T2, D5-3), delivered through
    // `subscribeText()`'s handlers from `deliverReady()`. Same queue, same strict priority, same
    // tickets, same cancellation as a tile: a text job not started is removed and the extractor is
    // never entered, a running one is marked and dropped on delivery. An equal request coalesces,
    // and a `Visible` ask raises a queued `Background` one -- the person who started selecting on a
    // page the index build had not reached yet must not wait behind the other 899.
    RenderTicket enqueueText(const TextRequest& request, RenderPriority priority);

    // AN ENGINE TASK for `document` (Stage 5 T8, the header), reported through `subscribeTasks()`'s
    // handlers. Refused with an invalid ticket for an empty task.
    //
    // Since Stage 5 T9 `document` may be INVALID -- a task of no open document: a folder search's open,
    // which has no handle until its last piece -- and `cancelDocument()` then never reaches it. And a task
    // may be EXCLUSIVE: it does not start while any job of its document is running, and no job of its
    // document starts while it runs. That is how a folder search CLOSES a document on the render thread
    // without blocking the UI thread on a drain: `cancelDocument()`, then an exclusive close, which waits
    // out whatever was already inside the engine for that document, with any number of workers.
    RenderTicket enqueueTask(DocumentHandle document, RenderPriority priority, EngineTask task,
                             bool exclusive = false);

    // Drops this caller's interest. The job goes only when NO ticket is left on it -- two viewports
    // over one tile must not have one of them cancel the other's pixels.
    //
    // A job that has not started is removed from the queue and the rasterizer is never entered
    // (guide case A-36). A job already running cannot be stopped -- `FPDF_RenderPageBitmap` has no
    // cancellation -- so it is marked and its result is DROPPED on delivery rather than cached,
    // which is plan 5.3's own wording.
    void cancel(RenderTicket ticket);
    void cancelAll();

    // Everything of this document, in all THREE states: queued (removed), running (marked, and
    // dropped on delivery) and FINISHED BUT NOT YET DELIVERED (removed from the completion queue).
    // The third is what makes "cancel, drain, `RenderCache::dropDocument()`, close" leave nothing
    // behind -- without it the next `deliverReady()` cached the finished tiles of a closed
    // document, which is Stage 2 issue I-35.
    void cancelDocument(DocumentHandle document);

    // A mutation landed. One call rather than three, so the three things that must happen together
    // cannot drift apart: the cache is invalidated, the new revision is recorded, and every request
    // in flight or in the queue for the touched scope is superseded. A result that arrives for a
    // superseded request is dropped and never cached -- A-38's second half, which is how a stale
    // tile reaches the screen.
    //
    // **AND ONLY THOSE, since Stage 6 T4** (the named work of A2 at Stage 6): a tile of the document at
    // the old revision that the scope does NOT reach (`tileTouchedBy`, over `pages`, the engine's tree)
    // is RE-KEYED to the new revision where it stands -- queued, running or finished -- because its
    // pixels are the same at both, as the cache re-keys what it holds. Until then every queued tile of
    // the document was cancelled by every revision, whatever page it was of, and the views asked for it
    // again at the back of the queue: under Stage 6's edits, 9,000 scrolled tiles in 30 s. A re-keyed job
    // that meets an equal request already queued at the new revision joins it.
    //
    // **A PAGE COMMAND'S SCOPE MOVES THE QUEUE, since Stage 7 T3** (D7-3, `Scope::pageMap`): a queued tile of
    // a page the command kept becomes the same tile of that page at its NEW index and revision, one of a
    // removed page is cancelled, and the cache moves what it holds the same way. A tile of the document that
    // is RUNNING or FINISHED is dropped -- the reload the command queued swaps in before the engine's next
    // call, so a tile that started in between drew the old index from the new document. Text and tasks are
    // their askers': the text index refuses a page read before the command by its epoch (`TextRequest`). And one
    // pixel of the first page the command moved is asked for at `Background`, bypassing the cache, so the reload
    // and the reloaded document's cold first page are paid while the engine is idle (`Stats::warmed`; the named
    // work of A2 at Stage 7, `Tech-Stack-Plan.md` §3.3).
    void documentChanged(DocumentHandle document, const Scope& scope, Revision newRevision,
                         const PageTree* pages = nullptr);

    // THE LAYERS THE SCREEN HIDES CHANGED -- Stage 7 T17 (D7-9). View state, not a revision: `key` is
    // `core::LayerView::key` of the new set, and from now on every tile of `document` is asked for with it
    // (`layerView`, which every caller building a request reads -- `RenderRequest::hiddenLayers`). A tile of the
    // document asked for under another key is SUPERSEDED exactly as one at an old revision is: cancelled before
    // it starts, dropped when it finishes, never cached -- the engine draws whatever view was handed it LAST, so
    // a tile that ran across the change would cache one view's pixels under the other's key. Tiles cached under
    // an earlier key stay cached: showing a layer again finds them. Call it BEFORE the backend is handed the
    // view (`IDocumentBackend::showLayers`), so nothing drawn after the swap can be keyed by the old view.
    void setLayerView(DocumentHandle document, std::vector<long long> key);
    std::vector<long long> layerView(DocumentHandle document) const;

    // Removed by TOKEN, never by hoping. Convention 10's threaded form: a subscriber that outlives
    // its object is Stage 1's I-12, and a worker thread makes it a use-after-free rather than a
    // repaint of a dead widget.
    SubscriptionToken subscribeReady(ReadyHandler handler);
    void unsubscribeReady(SubscriptionToken token);
    SubscriptionToken subscribeOutdated(OutdatedHandler handler);   // Stage 8 guide I-16, above
    void unsubscribeOutdated(SubscriptionToken token);
    SubscriptionToken subscribeText(TextReadyHandler handler);
    void unsubscribeText(SubscriptionToken token);
    SubscriptionToken subscribeTasks(TaskDoneHandler handler);
    void unsubscribeTasks(SubscriptionToken token);
    SubscriptionToken subscribeConsumed(ConsumedHandler handler);
    void unsubscribeConsumed(SubscriptionToken token);

    // FROM ANY THREAD: `call` runs on the pumping thread inside the next `deliverReady()`, which is woken for it, in
    // order with what else is delivered (Stage 8 T2). Not a job: no lane, no ticket, and no engine. The caller makes
    // sure what it touches is still there.
    void callOnPump(std::function<void()> call);
    void setWakeHandler(WakeHandler handler);
    void setLatencyProbe(LatencyProbe probe);

    // THE PUMP. Call it on the UI thread. Returns how many results it delivered.
    int deliverReady();

    // `platform::IPowerSession` throttling (plan 5.3): the number of workers allowed to run,
    // clamped to [1, workerCount]. T12 wires it to `performance/throttleOnBattery`. Never zero --
    // a viewer that stops rendering on battery is a viewer that looks broken.
    void setActiveWorkerLimit(int limit);
    int activeWorkerLimit() const;

    // Stops workers from STARTING anything. Existing work finishes. It is how guide case A-36
    // proves a cancelled request is never started rather than merely never delivered, and it is
    // also what a window that has just been minimized would use.
    void pause();
    void resume();
    bool isPaused() const;

    // Blocks until nothing is queued or running, or until the timeout. For tests and for an orderly
    // shutdown; it is NOT a way to render synchronously. "Running" lasts until the worker has
    // RETURNED from the wake handler, not merely until the rasterizer has: a caller that returns from
    // here has seen every wake its work produced.
    bool waitForIdle(int milliseconds);

    std::size_t pendingCount() const;
    std::size_t runningCount() const;

    // THE GENERAL COUNTERS COUNT BOTH KINDS OF JOB -- `enqueued`, the lanes, `coalesced`,
    // `started`, `completed`, the cancellations, `droppedOverflow`, `failed`, `delivered`,
    // `priorityRaised` -- because each describes the one queue and the one engine thread, which
    // is what a starvation question is about. `servedFromCache` and `droppedSuperseded` are TILE
    // counters: a text job is never cached and never superseded. The `text*` counters are the text
    // subset, so the tile figures are the general ones minus them.
    struct Stats {
        long long enqueued = 0;

        // WHICH LANE EACH ENQUEUE WENT INTO -- S4 T11, and their sum is `enqueued`. Added for the
        // A2 named work this stage inherited (`Tech-Stack-Plan.md` §3.3, *A2 at Stage 4*): a window
        // that does not have focus asks for its viewport at `Prefetch` rather than at `Visible`,
        // and that change is invisible from outside -- the tiles still arrive, the picture is
        // identical, and only the queue they waited in differs. A counter is the only thing that
        // can say so, which is why the claim gets one rather than a comment.
        long long enqueuedVisible = 0;
        long long enqueuedPrefetch = 0;
        long long enqueuedSpeculative = 0;
        long long enqueuedBackground = 0;   // Stage 5 T2
        long long enqueuedBypassingCache = 0;   // Stage 5 T3 (D5-4): tiles asked for with `Bypass`
        long long coalesced = 0;          // an equal request joined a job already queued or running
        long long revived = 0;            // S8 guide I-16: ... one cancelled in the engine, which it took back
        long long servedFromCache = 0;
        long long started = 0;
        long long completed = 0;
        long long cancelledBeforeStart = 0;   // A-36's number: the rasterizer was never entered
        long long rekeyed = 0;                // S6 T4: a tile a mutation did not reach, kept at its new revision
        long long remapped = 0;               // S7 T3: a queued tile a page command moved to its page's new index
        long long warmed = 0;                 // S7 T3: page commands whose reloaded document was asked to warm
        long long droppedCancelled = 0;       // finished, but nobody wants it any more
        long long droppedSuperseded = 0;      // finished at a revision that has since moved
        long long deliveredOutdated = 0;      // S8 guide I-16: a superseded tile handed to the outdated subscribers
        long long droppedOverflow = 0;        // the queue was full and this was the lowest priority
        long long delivered = 0;
        long long failed = 0;
        long long priorityRaised = 0;     // a prefetch job that a visible request joined

        // A JOB STARTED WHILE A MORE URGENT ONE WAITED -- counted at the pick, under the lock that
        // decides it, so it is exact (Stage 5 guide I-12). Strict priority makes it zero except where
        // an exclusive task holds a document's work back (S5 T9). A job already running when a more
        // urgent one arrives is not counted: it was picked before the other existed, and the wait it
        // causes is the bounded one D5-3 accepts. `bench_pipeline --stage5` reads its inversions here;
        // until I-12 it inferred them from start stamps taken after the pick, and counted a column's
        // first job, picked before the first tile was queued, whenever its stamp landed after it.
        long long startedWhileMoreUrgentWaited = 0;

        // Stage 5 T2 -- the text subset of the counters above.
        long long textEnqueued = 0;
        long long textCompleted = 0;      // the extractor returned, success or not
        long long textFailed = 0;         // ... and it was a failure, which is still DELIVERED
        long long textDelivered = 0;
        // Stage 7 guide I-05: an ask answered by an extraction that had FINISHED and was still waiting to be delivered --
        // no job made, no extractor entered. Also counted in `coalesced`.
        long long textAnsweredByDelivery = 0;

        // Stage 5 T8 -- the engine-task subset, likewise.
        long long taskEnqueued = 0;
        long long taskCompleted = 0;
        long long taskDelivered = 0;
    };
    Stats stats() const;

private:
    // The last two are only ever a COMPLETION's: a consumer told there will be no tile, and a call for the pump.
    enum class JobKind { Raster, Text, Task, Lost, Call };

    struct Job {
        JobKind kind = JobKind::Raster;
        RenderRequest request;   // meaningful for a Raster job
        TextRequest text;        // meaningful for a Text job
        DocumentHandle taskDocument;   // meaningful for a Task job; invalid for a task of no document
        EngineTask task;               // ... and what it runs
        bool exclusive = false;        // ... alone against its document's other jobs (Stage 5 T9)
        RenderPriority priority = RenderPriority::Visible;
        std::uint64_t sequence = 0;

        // When `enqueue()` took it. The clock is monotonic because the quantity is a duration and
        // a wall clock can step backwards over one.
        std::chrono::steady_clock::time_point enqueuedAt{};
        std::vector<std::uint64_t> tickets;
        std::vector<std::uint64_t> consumers;   // of those, the ones asked for with `Bypass` (Stage 8 T2)
        // False only while EVERY holder asked for `CachePolicy::Bypass` (Stage 5 T3).
        bool cacheable = true;
        bool started = false;
        bool cancelled = false;
        bool superseded = false;
        // An EDIT reached it while it ran (not a page command): finished, it goes to the outdated subscribers
        // (Stage 8 guide I-16), cancelled or not.
        bool outdated = false;
    };

    struct Completion {
        JobKind kind = JobKind::Raster;
        RenderRequest request;
        RasterImage image;
        // A Text completion's payload: the model or the error. A text completion is ALWAYS usable
        // -- a failure is delivered (see `TextResult`).
        TextRequest text;
        std::shared_ptr<TextResult> textResult;
        // A Task completion: whose task ran, for which document.
        RenderTicket taskTicket;
        DocumentHandle taskDocument;
        bool usable = false;
        // A hit is delivered through the same path as a render so that no subscriber has to know
        // where a tile came from -- but it must not be written BACK into the cache, or the
        // insertion and eviction counts O7 is measured on would grow with every lookup.
        bool fromCache = false;
        // Stage 5 T3 (D5-4): a tile nobody asked to keep is delivered and not inserted.
        bool cacheable = true;
        // Stage 8 guide I-16: for the outdated subscribers alone.
        bool outdated = false;

        // Stage 8 T2: the tickets to answer, and for a `Lost` one with what. A `Call` is only its callable.
        std::vector<std::uint64_t> consumers;
        ConsumedFate fate = ConsumedFate::Drawn;
        Error error;
        std::function<void()> call;

        // Carried from the job so `deliverReady()` can report the queued latency without looking
        // the job up -- by then it has been erased. A CACHE HIT carries its own enqueue instant and
        // the lane it was asked for in, so the probe sees hits and renders alike: a hit is a
        // delivered tile, and excluding it would report the pipeline as slower than it is.
        RenderPriority priority = RenderPriority::Visible;
        std::chrono::steady_clock::time_point enqueuedAt{};
    };

    void workerLoop(int index);
    // Requires the lock. Forgets a job -- its tickets and its coalescing key, by kind -- and erases
    // it. It does not touch `pending_`; the caller knows whether the job is in it.
    void forgetJobLocked(std::unordered_map<std::uint64_t, Job>::iterator job);
    // Requires the lock. Returns 0 when nothing may start.
    std::uint64_t selectNextLocked(int workerIndex) const;
    void dropLowestPriorityLocked();
    // Requires the lock. Queues the answer `consumers` will get instead of a tile, and empties it (Stage 8 T2).
    // True when there was anybody to tell: the caller then wakes the pump once it has let the lock go.
    bool loseLocked(std::vector<std::uint64_t>& consumers, ConsumedFate fate, const Error& error = {});
    // Requires the lock. Removes the finished tiles `gone` names from the delivery queue, telling their consumers.
    template <typename Predicate>
    bool dropFinishedLocked(ConsumedFate fate, const Error& error, Predicate gone);
    bool isSupersededLocked(const RenderRequest& request) const;
    bool textAwaitingDeliveryLocked(const TextRequest& request) const;   // Stage 7 guide I-05
    // Requires the lock. Moves a queued or running raster job to `revision` (S6 T4). False when an equal
    // request is already a job of its own: the caller then folds this one into it, or drops its result.
    bool rekeyLocked(std::unordered_map<std::uint64_t, Job>::iterator job, Revision revision);
    // Requires the lock. `documentChanged`'s page-command half (S7 T3, D7-3) -- see there.
    void pagesRemappedLocked(DocumentHandle document, const PageMap& map, Revision newRevision);

    RasterizerFactory factory_;
    TextExtractorFactory textFactory_;
    RenderCache* cache_ = nullptr;
    Config config_;

    mutable std::mutex mutex_;
    std::condition_variable workAvailable_;
    std::condition_variable idle_;

    std::unordered_map<std::uint64_t, Job> jobs_;             // by job id
    std::unordered_map<RenderRequest, std::uint64_t> byRequest_;
    std::unordered_map<TextRequest, std::uint64_t, TextRequestHash> byText_;
    std::unordered_map<std::uint64_t, std::uint64_t> ticketToJob_;
    std::vector<std::uint64_t> pending_;                       // job ids, chosen by priority
    std::size_t running_ = 0;
    // Workers between finishing a tile and returning from the wake handler. Counted for
    // `waitForIdle()` only, so `runningCount()` keeps meaning "inside the rasterizer".
    std::size_t handingOff_ = 0;

    std::deque<Completion> completed_;
    // TEXT RESULTS BEING HANDED OVER by the `deliverReady()` that is running -- swapped out of `completed_`, so an
    // ask made by a subscriber of an earlier one in the same batch must find them here (Stage 7 guide I-05). A count
    // per request: a nested `deliverReady()` may add the same one again.
    std::unordered_map<TextRequest, int, TextRequestHash> delivering_;
    std::unordered_map<std::uint64_t, Revision> revisions_;
    std::unordered_map<std::uint64_t, std::vector<long long>> views_;   // S7 T17: each document's layer view, once set

    std::uint64_t nextJobId_ = 1;
    std::uint64_t nextTicketId_ = 1;
    std::uint64_t nextSequence_ = 1;
    SubscriptionToken nextToken_ = 1;

    std::vector<std::pair<SubscriptionToken, ReadyHandler>> subscribers_;
    std::vector<std::pair<SubscriptionToken, OutdatedHandler>> outdatedSubscribers_;   // Stage 8 guide I-16
    std::vector<std::pair<SubscriptionToken, TextReadyHandler>> textSubscribers_;
    std::vector<std::pair<SubscriptionToken, TaskDoneHandler>> taskSubscribers_;
    std::vector<std::pair<SubscriptionToken, ConsumedHandler>> consumedSubscribers_;
    WakeHandler wake_;
    LatencyProbe latencyProbe_;

    std::vector<WorkerThread> workers_;
    int activeWorkerLimit_ = 1;
    bool paused_ = false;
    bool stopping_ = false;
    Stats stats_;
};

} // namespace rawpage::core::render

#endif // RAWPAGE_CORE_RENDER_RENDERSCHEDULER_H
