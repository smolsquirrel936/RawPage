#include "ui/print/PagePrinter.h"

#include "core/Log.h"
#include "core/doc/Page.h"
#include "core/doc/PageTree.h"
#include "core/doc/Permissions.h"
#include "core/render/DpiPolicy.h"
#include "core/render/TileGrid.h"

#include <QPrinter>

#include <algorithm>

namespace rawpage::ui {

using core::LogSubsystem;

namespace {

core::Error printFailed(const char* where)
{
    return core::Error{core::ErrorCode::IoFailure, QLatin1String("error.print.failed"), QString::fromLatin1(where)};
}

} // namespace

// =============================================================================================
// The sinks
// =============================================================================================

PrinterSheets::PrinterSheets(QPrinter& printer, int planDpi) : printer_(printer), planDpi_(planDpi) {}

PrinterSheets::~PrinterSheets()
{
    if (painter_.isActive()) painter_.end();
}

core::Status PrinterSheets::beginSide(const core::PrintSide&, int index)
{
    if (index == 0 || !painter_.isActive()) {
        if (!painter_.begin(&printer_)) return printFailed("begin");
    } else if (!printer_.newPage()) {
        return printFailed("newPage");
    }
    // The printer's pixels per plan pixel: 1 unless the printer prints finer than the plan was drawn.
    scale_ = planDpi_ > 0 ? static_cast<double>(printer_.resolution()) / planDpi_ : 1.0;
    painter_.resetTransform();
    painter_.scale(scale_, scale_);
    painter_.setRenderHint(QPainter::SmoothPixmapTransform, false);
    // LOSSLESS (measured 2026-12-12, guide A-78): Qt's PDF engine otherwise stores a band as JPEG wherever that is smaller,
    // and 0.3 ... 1.5 % of a printed page's pixels came back more than 8 levels off. A Windows printer is drawn through GDI
    // and never meets the hint; a PDF engine -- the one a case reads, or a driver's own -- must keep the pixels drawn.
    painter_.setRenderHint(QPainter::LosslessImageRendering, true);
    return {};
}

core::Status PrinterSheets::drawBand(const QImage& rows, QPoint at, const QRect& clip)
{
    if (!painter_.isActive()) return printFailed("draw");
    painter_.setClipRect(clip);
    painter_.drawImage(at, rows);
    return {};
}

core::Status PrinterSheets::finish()
{
    if (painter_.isActive() && !painter_.end()) return printFailed("end");
    return {};
}

void PrinterSheets::abandon()
{
    // ABORTED, so nothing half-printed is spooled; then the painter let go of the device.
    printer_.abort();
    if (painter_.isActive()) painter_.end();
}

core::Status PictureSheets::beginSide(const core::PrintSide&, int)
{
    QImage side(size_, QImage::Format_RGB32);
    side.fill(Qt::white);
    sides_.push_back(std::move(side));
    return {};
}

core::Status PictureSheets::drawBand(const QImage& rows, QPoint at, const QRect& clip)
{
    if (sides_.empty()) return printFailed("draw");
    QPainter painter(&sides_.back());
    painter.setClipRect(clip);
    painter.drawImage(at, rows);
    return {};
}

// =============================================================================================
// The printer
// =============================================================================================

struct PagePrinter::Run {
    core::DocumentHandle document;
    core::PrintPlan plan;
    Options options;
    SheetSink* sink = nullptr;
    int dpi = 0;
    int side = 0;            // the side being drawn, an index into `plan.sides`
    int lastSide = 0;        // one past the last side drawn
    std::size_t placement = 0;
    std::vector<std::vector<core::render::RenderRequest>> asks;   // each side's placements' requests, made at `start`
    std::vector<std::vector<QPoint>> at;                          // where each request's tile lands on its side
    std::vector<std::vector<QRect>> clips;
    PrintOutcome outcome;
    Progress progress;
    Done done;
    bool cancelling = false;
};

PagePrinter::PagePrinter(core::IDocumentBackend& backend, core::render::RenderScheduler& scheduler)
    : backend_(backend), scheduler_(scheduler), job_(scheduler)
{
}

PagePrinter::~PagePrinter()
{
    *alive_ = false;
    if (run_) run_->done = nullptr;
    job_.cancel();
    // `job_` is destroyed next and waits for the band being painted; the sink is the caller's.
}

core::DocumentHandle PagePrinter::runningFor() const noexcept
{
    return run_ ? run_->document : core::DocumentHandle{};
}

core::render::RenderFlags PagePrinter::flagsFor(bool comments, bool grey) noexcept
{
    using core::render::RenderFlags;
    RenderFlags flags = RenderFlags::Printing | RenderFlags::FormFields;
    if (comments) flags = flags | RenderFlags::Annotations;
    if (grey) flags = flags | RenderFlags::Grayscale;
    return flags;
}

core::Status PagePrinter::start(core::DocumentHandle document, const core::PageTree& model, core::Revision revision, const core::PrintPlan& plan,
                                const Options& options, SheetSink& sink, Progress progress, Done done)
{
    if (run_) return core::Error{core::ErrorCode::Unavailable, QLatin1String("error.print.busy"), QString()};
    const core::PageTree* engine = backend_.pages(document);
    if (engine == nullptr) return core::Error{core::ErrorCode::InvalidArgument, QLatin1String("error.backend.unknownDocument"), QString()};
    if (const core::Permissions* permissions = backend_.permissions(document); permissions != nullptr)
        if (core::Status allowed = permissions->mayPrint(); !allowed) return allowed;

    auto run = std::make_unique<Run>();
    run->document = document;
    run->plan = plan;
    run->options = options;
    run->sink = &sink;
    run->dpi = options.dpi > 0 ? options.dpi : plan.dpi;
    const int total = static_cast<int>(plan.sides.size());
    run->side = std::clamp(options.firstSide, 0, total);
    run->lastSide = options.sideCount < 0 ? total : std::min(total, run->side + options.sideCount);
    run->outcome.sidesTotal = run->lastSide - run->side;

    // EVERY REQUEST AT `start`, against the model as it is now -- a page the model does not have refuses the run.
    const std::vector<long long> hidden = scheduler_.layerView(document);
    run->asks.resize(plan.sides.size());
    run->at.resize(plan.sides.size());
    run->clips.resize(plan.sides.size());
    // S8 T17: an APPENDED page -- past the document's own -- is the appendix's, at its own index; with none, left blank.
    const core::PageTree* appended = options.appendix ? options.appendix->model : nullptr;
    const core::PageTree* appendedEngine = options.appendix ? backend_.pages(options.appendix->document) : nullptr;
    const std::vector<long long> appendedHidden = options.appendix ? scheduler_.layerView(options.appendix->document) : std::vector<long long>{};
    if (options.appendix && (appended == nullptr || appendedEngine == nullptr))
        return core::Error{core::ErrorCode::InvalidArgument, QLatin1String("error.backend.unknownDocument"), QString()};
    for (int s = run->side; s < run->lastSide; ++s) {
        for (const core::PrintPlacement& placement : plan.sides[static_cast<std::size_t>(s)].placements) {
            const bool isAppended = placement.page >= model.count() && placement.page >= plan.documentPages;
            if (isAppended && appended == nullptr) {
                if (placement.page < plan.documentPages + plan.appendedPages) continue;   // the preview's blank
                return core::Error{core::ErrorCode::InvalidArgument, QLatin1String("error.print.noPages"), QString::number(placement.page + 1)};
            }
            const int index = isAppended ? placement.page - plan.documentPages : placement.page;
            const core::PageTree& from = isAppended ? *appended : model;
            const core::PageTree* fromEngine = isAppended ? appendedEngine : engine;
            const core::Page* shown = from.at(index);
            if (shown == nullptr) return core::Error{core::ErrorCode::InvalidArgument, QLatin1String("error.print.noPages"), QString::number(placement.page + 1)};
            const core::PixelRect device = core::toPixels(placement.placed, run->dpi);
            const core::PixelRect clip = core::toPixels(placement.clip, run->dpi);
            if (device.isEmpty() || clip.isEmpty()) continue;
            // The page's own scale: its width as it shows, turned, onto the placed width in pixels.
            const core::PdfSize size = shown->displaySize();
            const double across = core::swapsAxes(placement.turn) ? size.height : size.width;
            if (!(across > 0.0)) continue;
            core::render::Resolution resolution;
            resolution.dpi = 72.0 * device.width / across;
            core::render::RenderRequest ask;
            ask.document = isAppended ? options.appendix->document : document;
            ask.pageIndex = index;
            ask.deviceScale = resolution.rasterScale();
            ask.viewRotation = placement.turn;
            const core::render::TileRect whole = core::render::TileGrid::pageBounds(*shown, resolution, placement.turn);
            // ONLY WHAT THE CLIP LETS ONTO THE SHEET is drawn: the page's tile cut to the clip, in the page's own pixels.
            const int left = std::max(0, clip.x - device.x);
            const int top = std::max(0, clip.y - device.y);
            const int right = std::min(whole.width, clip.x + clip.width - device.x);
            const int bottom = std::min(whole.height, clip.y + clip.height - device.y);
            if (right <= left || bottom <= top) continue;
            ask.tile = core::render::TileRect{left, top, right - left, bottom - top};
            ask.revision = isAppended ? options.appendix->revision : revision;
            ask.flags = isAppended ? (options.flags | core::render::RenderFlags::Annotations) : options.flags;
            if (index < fromEngine->count()) {
                const int delta = (((static_cast<int>(from.rotation(index)) - static_cast<int>(fromEngine->rotation(index))) % 360) + 360) % 360;
                ask.pageRotationDelta = core::rotateBy(core::PageRotation::None, delta / 90);
            }
            ask.hiddenLayers = isAppended ? appendedHidden : hidden;
            if (!ask.isValid()) return core::Error{core::ErrorCode::InvalidArgument, QLatin1String("error.print.noPages"), QString::number(placement.page + 1)};
            run->asks[static_cast<std::size_t>(s)].push_back(ask);
            run->at[static_cast<std::size_t>(s)].push_back(QPoint(device.x + left, device.y + top));
            run->clips[static_cast<std::size_t>(s)].push_back(QRect(clip.x, clip.y, clip.width, clip.height));
        }
    }
    run->progress = std::move(progress);
    run->done = std::move(done);
    run_ = std::move(run);
    if (run_->outcome.sidesTotal == 0) {
        finish(std::nullopt, false);
        return {};
    }
    if (core::Status begun = startSide(); !begun) {
        run_.reset();
        return begun;
    }
    RAWPAGE_LOG_INFO(LogSubsystem::Render) << "print:" << run_->outcome.sidesTotal << "side(s) at" << run_->dpi << "dpi";
    return {};
}

core::Status PagePrinter::startSide()
{
    Run& run = *run_;
    if (core::Status begun = run.sink->beginSide(run.plan.sides[static_cast<std::size_t>(run.side)], run.side); !begun) return begun;
    run.placement = 0;
    return startPlacement();
}

core::Status PagePrinter::startPlacement()
{
    Run& run = *run_;
    const std::vector<core::render::RenderRequest>& asks = run.asks[static_cast<std::size_t>(run.side)];
    if (run.placement >= asks.size()) {
        // A side with nothing (left) to draw -- an empty back -- ends at once, through the pump.
        scheduler_.callOnPump([alive = alive_, this] {
            if (*alive) onPlacementDone(core::Status{});
        });
        return {};
    }
    const QPoint at = run.at[static_cast<std::size_t>(run.side)][run.placement];
    const QRect clip = run.clips[static_cast<std::size_t>(run.side)][run.placement];
    SheetSink* sink = run.sink;
    return job_.start(
        asks[run.placement], core::render::PageRasterJob::Options{},
        [sink, at, clip](const core::RasterImage& rows, int firstRow) {
            // Bgrx8888 is QImage's RGB32 byte for byte; wrapped, not copied -- the band lives until this returns.
            const QImage band(reinterpret_cast<const uchar*>(rows.pixels.constData()), rows.width, rows.height, rows.bytesPerLine,
                              QImage::Format_RGB32);
            return sink->drawBand(band, QPoint(at.x(), at.y() + firstRow), clip);
        },
        [this](const core::Status& status) { onPlacementDone(status); });
}

void PagePrinter::onPlacementDone(const core::Status& status)
{
    if (!run_) return;
    Run& run = *run_;
    if (run.cancelling) {
        run.sink->abandon();
        return finish(std::nullopt, true);
    }
    if (!status) {
        run.sink->abandon();
        core::Error error = status.error();
        if (QLatin1String(error.messageKey) == QLatin1String("error.render.pageChanged"))
            error = core::Error{core::ErrorCode::Unavailable, QLatin1String("error.print.documentChanged"), error.context};
        return finish(error, false);
    }
    run.placement += 1;
    if (run.placement < run.asks[static_cast<std::size_t>(run.side)].size()) {
        if (core::Status started = startPlacement(); !started) {
            run.sink->abandon();
            return finish(started.error(), false);
        }
        return;
    }
    advance();
}

void PagePrinter::advance()
{
    Run& run = *run_;
    if (core::Status ended = run.sink->endSide(); !ended) {
        run.sink->abandon();
        return finish(ended.error(), false);
    }
    run.outcome.sidesDone += 1;
    run.side += 1;
    // AFTER the side, so a cancel from inside it keeps what was told; BEFORE the next, so a cancel starts nothing.
    if (run.progress) run.progress(run.outcome.sidesDone, run.outcome.sidesTotal);
    if (run.cancelling) {
        run.sink->abandon();
        return finish(std::nullopt, true);
    }
    if (run.side >= run.lastSide) {
        if (core::Status finished = run.sink->finish(); !finished) return finish(finished.error(), false);
        return finish(std::nullopt, false);
    }
    if (core::Status started = startSide(); !started) {
        run.sink->abandon();
        return finish(started.error(), false);
    }
}

void PagePrinter::cancel()
{
    if (!run_ || run_->cancelling) return;
    run_->cancelling = true;
    if (job_.isRunning()) job_.cancel();
}

void PagePrinter::finish(std::optional<core::Error> failed, bool cancelled)
{
    std::unique_ptr<Run> run = std::move(run_);
    run->outcome.failed = std::move(failed);
    run->outcome.cancelled = cancelled;
    RAWPAGE_LOG_INFO(LogSubsystem::Render) << "print:" << run->outcome.sidesDone << "of" << run->outcome.sidesTotal << "side(s)"
                                           << (cancelled ? "-- cancelled" : run->outcome.failed ? "-- stopped" : "");
    Done done = std::move(run->done);
    PrintOutcome outcome = std::move(run->outcome);
    scheduler_.callOnPump([alive = alive_, done = std::move(done), outcome = std::move(outcome)]() mutable {
        if (*alive && done) done(std::move(outcome));
    });
}

PrinterJob::PrinterJob(core::IDocumentBackend& backend, core::render::RenderScheduler& scheduler, std::unique_ptr<QPrinter> printer, int planDpi)
    : printer_(std::move(printer)), sheets_(std::make_unique<PrinterSheets>(*printer_, planDpi)), runner_(backend, scheduler)
{
}

PrinterJob::~PrinterJob() = default;

} // namespace rawpage::ui
