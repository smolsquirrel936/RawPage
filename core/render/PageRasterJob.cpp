// core/render/PageRasterJob -- implementation. Stage 8 T2. The header says which thread calls what, and why a band is
// the size it is.

#include "core/render/PageRasterJob.h"

#include <algorithm>
#include <utility>

namespace rawpage::core::render {

PageRasterJob::PageRasterJob(RenderScheduler& scheduler) : scheduler_(scheduler), alive_(std::make_shared<bool>(true))
{
    subscription_ = scheduler_.subscribeConsumed([this](RenderTicket ticket, const ConsumedTile& tile) { onTile(ticket, tile); });
    worker_ = std::thread([this] { workerLoop(); });
}

PageRasterJob::~PageRasterJob()
{
    *alive_ = false;
    scheduler_.unsubscribeConsumed(subscription_);
    for (const Asked& band : asked_) scheduler_.cancel(band.ticket);
    {
        const std::lock_guard<std::mutex> lock(mutex_);
        stopping_ = true;
        queue_.clear();
    }
    work_.notify_all();
    worker_.join();
}

int PageRasterJob::bandRows(int width, const Options& options) noexcept
{
    const int margin = std::max(0, options.marginRows);
    const int drawn = std::max(1, options.bandPixels) / std::max(1, width);
    return std::max({1, drawn - 2 * margin, 2 * margin});
}

Status PageRasterJob::start(const RenderRequest& page, const Options& options, Consumer consumer, Done done)
{
    if (running_) return Error{ErrorCode::Unavailable, QLatin1String("error.render.busy"), QString()};
    if (!page.isValid() || !consumer) {
        return Error{ErrorCode::InvalidArgument, QLatin1String("error.render.badRequest"), QString::number(page.pageIndex + 1)};
    }
    running_ = true;
    ending_.reset();
    page_ = page;
    options_ = options;
    options_.marginRows = std::max(0, options_.marginRows);
    options_.inHand = std::max(1, options_.inHand);
    done_ = std::move(done);
    bandRows_ = bandRows(page_.tile.width, options_);
    nextRow_ = 0;
    {
        const std::lock_guard<std::mutex> lock(mutex_);
        consumer_ = std::move(consumer);
        refused_ = false;
    }
    fill();
    return Status{};
}

void PageRasterJob::cancel()
{
    if (running_) end(Error{ErrorCode::Cancelled, QLatin1String("error.render.cancelled"), QString()});
}

void PageRasterJob::ask(Asked& band)
{
    RenderRequest request = page_;
    request.tile.y = page_.tile.y + band.firstRow - options_.marginRows;
    request.tile.height = band.rows + 2 * options_.marginRows;
    band.ticket = scheduler_.enqueue(request, RenderPriority::Background, CachePolicy::Bypass);
}

void PageRasterJob::fill()
{
    while (!ending_ && nextRow_ < page_.tile.height && static_cast<int>(asked_.size()) + handed_ < options_.inHand) {
        Asked band;
        band.firstRow = nextRow_;
        band.rows = std::min(bandRows_, page_.tile.height - nextRow_);
        nextRow_ += band.rows;
        ask(band);
        asked_.push_back(std::move(band));
    }
    if (!ending_ && asked_.empty() && handed_ == 0) end(Status{});
}

void PageRasterJob::onTile(RenderTicket ticket, const ConsumedTile& tile)
{
    if (ending_) return;
    const auto band = std::find_if(asked_.begin(), asked_.end(), [ticket](const Asked& asked) { return asked.ticket == ticket; });
    if (band == asked_.end()) return;   // another consumer's, or one this page no longer waits for

    switch (tile.fate) {
    case ConsumedFate::Dropped:
        ask(*band);   // its place in the page is kept
        return;
    case ConsumedFate::Changed:
        end(Error{ErrorCode::Unavailable, QLatin1String("error.render.pageChanged"), QString::number(page_.pageIndex + 1)});
        return;
    case ConsumedFate::Failed:
        end(tile.error);
        return;
    case ConsumedFate::Drawn:
        break;
    }
    band->image = tile.image;

    // IN PAGE ORDER, whatever order they came in: with one worker they come in order, and the scheduler allows more.
    bool handed = false;
    while (!asked_.empty() && asked_.front().image) {
        Asked& front = asked_.front();
        {
            const std::lock_guard<std::mutex> lock(mutex_);
            queue_.push_back(Handed{std::move(*front.image), front.firstRow, front.rows, options_.marginRows});
        }
        asked_.pop_front();
        ++handed_;
        handed = true;
    }
    if (handed) work_.notify_one();
}

void PageRasterJob::onConsumed(const Status& status)
{
    --handed_;
    if (ending_) {
        endIfIdle();
        return;
    }
    if (!status) {
        end(status);
        return;
    }
    fill();
}

void PageRasterJob::end(const Status& status)
{
    if (ending_) return;
    ending_ = status;
    for (const Asked& band : asked_) scheduler_.cancel(band.ticket);
    asked_.clear();
    {
        // What the consumer has not begun it never sees; what it is in the middle of it finishes.
        const std::lock_guard<std::mutex> lock(mutex_);
        handed_ -= static_cast<int>(queue_.size());
        queue_.clear();
    }
    endIfIdle();
}

void PageRasterJob::endIfIdle()
{
    if (handed_ > 0) return;
    // ALWAYS THROUGH THE PUMP, so `done` is never called from inside the caller's own `start` or `cancel`.
    scheduler_.callOnPump([this, alive = alive_] {
        if (!*alive) return;
        const Status status = *ending_;
        const Done done = std::move(done_);
        done_ = nullptr;
        {
            const std::lock_guard<std::mutex> lock(mutex_);
            consumer_ = nullptr;   // and what it holds -- a file, a printer
        }
        running_ = false;
        if (done) done(status);
    });
}

void PageRasterJob::workerLoop()
{
    for (;;) {
        Handed band;
        Consumer consumer;
        {
            std::unique_lock<std::mutex> lock(mutex_);
            work_.wait(lock, [this] { return stopping_ || !queue_.empty(); });
            if (stopping_) return;
            band = std::move(queue_.front());
            queue_.pop_front();
            // KNOWN HERE BEFORE THE PUMP KNOWS IT: the next band may already be waiting when a consumer refuses one.
            if (!refused_) consumer = consumer_;
        }
        if (!consumer) {
            scheduler_.callOnPump([this, alive = alive_] {
                if (*alive) onConsumed(Status{});
            });
            continue;
        }
        // THE MARGIN GOES HERE, off the thread that paints: four megabytes moved is most of a millisecond.
        RasterImage& image = band.image;
        const qsizetype stride = image.bytesPerLine;
        if (band.skip > 0) image.pixels = image.pixels.mid(stride * band.skip, stride * band.rows);
        image.height = band.rows;

        const Status status = consumer(image, band.firstRow);
        if (!status) {
            const std::lock_guard<std::mutex> lock(mutex_);
            refused_ = true;
        }
        consumer = nullptr;
        band = Handed{};
        scheduler_.callOnPump([this, alive = alive_, status] {
            if (*alive) onConsumed(status);
        });
    }
}

} // namespace rawpage::core::render
