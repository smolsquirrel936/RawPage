#include "core/export/ExportRunner.h"

#include "core/Log.h"
#include "core/doc/Page.h"
#include "core/doc/PageTree.h"
#include "core/doc/Permissions.h"
#include "core/render/DpiPolicy.h"
#include "core/render/TileGrid.h"

#include <QDir>

#include <algorithm>
#include <cmath>
#include <map>

namespace rawpage::core {

struct ExportRunner::Run {
    DocumentHandle document;
    PictureRequest request;
    std::vector<PlannedPicture> files;
    std::map<int, render::RenderRequest> asks;   // each page's request, made at `start`
    std::size_t file = 0;
    std::size_t pageInFile = 0;
    std::unique_ptr<ImageFileWriter> writer;
    PictureOutcome outcome;
    Progress progress;
    Done done;
    bool cancelling = false;
};

ExportRunner::ExportRunner(IDocumentBackend& backend, render::RenderScheduler& scheduler)
    : backend_(backend), scheduler_(scheduler), job_(scheduler)
{
}

ExportRunner::~ExportRunner()
{
    *alive_ = false;
    if (run_) run_->done = nullptr;
    job_.cancel();
    // `job_` is destroyed next and waits for the band being written; then `run_`, whose writer removes its part file.
}

DocumentHandle ExportRunner::runningFor() const noexcept
{
    return run_ ? run_->document : DocumentHandle{};
}

render::RenderFlags ExportRunner::flagsFor(bool antialias) noexcept
{
    render::RenderFlags flags = render::RenderFlags::Annotations;
    if (!antialias) flags = flags | render::RenderFlags::NoSmoothText | render::RenderFlags::NoSmoothImage | render::RenderFlags::NoSmoothPath;
    return flags;
}

Status ExportRunner::start(DocumentHandle document, const PageTree& model, Revision revision, PictureRequest request, Progress progress,
                           Done done)
{
    if (run_) return Error{ErrorCode::Unavailable, QLatin1String("error.export.busy"), QString()};
    const PageTree* engine = backend_.pages(document);
    if (engine == nullptr) return Error{ErrorCode::InvalidArgument, QLatin1String("error.backend.unknownDocument"), QString()};
    if (const Permissions* permissions = backend_.permissions(document); permissions != nullptr)
        if (Status allowed = permissions->mayExport(); !allowed) return allowed;

    std::vector<QString> labels;
    labels.reserve(static_cast<std::size_t>(model.count()));
    for (int page = 0; page < model.count(); ++page) labels.push_back(model.at(page) != nullptr ? model.at(page)->label() : QString());
    Result<std::vector<PlannedPicture>> files = exporting::plan(request, labels);
    if (!files) return files.error();
    // EVERY NAME AGAINST THE FOLDER BEFORE THE FIRST FILE (Stage 7 D7-5's rule): one it holds, unasked, writes nothing.
    if (!request.overwrite) {
        const QDir folder(request.folder);
        const std::vector<QString> there = exporting::existing(files.value(), [&folder](const QString& name) { return folder.exists(name); });
        if (!there.empty()) return Error{ErrorCode::Unavailable, QLatin1String("error.export.exists"), there.front()};
    }

    auto run = std::make_unique<Run>();
    run->document = document;
    render::Resolution resolution;
    resolution.dpi = request.encoding.dpi;
    const std::vector<long long> hidden = scheduler_.layerView(document);
    for (const PlannedPicture& file : files.value()) {
        for (const int page : file.pages) {
            const Page* shown = model.at(page);
            if (shown == nullptr) return Error{ErrorCode::InvalidArgument, QLatin1String("error.export.noPages"), QString::number(page + 1)};
            render::RenderRequest ask;
            ask.document = document;
            ask.pageIndex = page;
            ask.deviceScale = resolution.rasterScale();
            ask.tile = render::TileGrid::pageBounds(*shown, resolution);
            ask.revision = revision;
            ask.flags = flagsFor(request.antialias);
            if (page < engine->count()) {
                const int delta = (((static_cast<int>(model.rotation(page)) - static_cast<int>(engine->rotation(page))) % 360) + 360) % 360;
                ask.pageRotationDelta = rotateBy(PageRotation::None, delta / 90);
            }
            ask.hiddenLayers = hidden;
            if (request.region) {
                // The region in raster pixels of the page as shown, its edges outward to whole pixels, clipped to the page --
                // an edge within a millionth of a pixel of a whole one IS on it: 216 points at 150 dpi is 450.0000000001.
                const ShownRect& r = *request.region;
                const double scale = ask.deviceScale;
                constexpr double kOnEdge = 1e-6;
                const int left = std::max(0, static_cast<int>(std::floor(r.x * scale + kOnEdge)));
                const int top = std::max(0, static_cast<int>(std::floor(r.y * scale + kOnEdge)));
                const int right = std::min(ask.tile.width, static_cast<int>(std::ceil((r.x + r.width) * scale - kOnEdge)));
                const int bottom = std::min(ask.tile.height, static_cast<int>(std::ceil((r.y + r.height) * scale - kOnEdge)));
                if (right <= left || bottom <= top) return Error{ErrorCode::InvalidArgument, QLatin1String("error.export.emptyRegion"), QString()};
                ask.tile = render::TileRect{left, top, right - left, bottom - top};
            }
            if (!ask.isValid()) return Error{ErrorCode::InvalidArgument, QLatin1String("error.export.noPages"), QString::number(page + 1)};
            run->outcome.pagesAsked += 1;
            run->asks.emplace(page, ask);
        }
    }
    run->request = std::move(request);
    run->files = std::move(files).value();
    run->progress = std::move(progress);
    run->done = std::move(done);
    run_ = std::move(run);
    if (Status opened = openFile(); !opened) {
        run_.reset();
        return opened;
    }
    if (Status started = startPage(); !started) {
        run_->writer->abandon();
        run_.reset();
        return started;
    }
    RAWPAGE_LOG_INFO(LogSubsystem::Render) << "export:" << run_->outcome.pagesAsked << "page(s) into" << static_cast<int>(run_->files.size())
                                           << "file(s) at" << run_->request.encoding.dpi << "dpi in" << run_->request.folder;
    return {};
}

Status ExportRunner::openFile()
{
    const PlannedPicture& file = run_->files[run_->file];
    Result<std::unique_ptr<ImageFileWriter>> writer =
        backend_.imageFileWriter(QDir(run_->request.folder).filePath(file.name), run_->request.encoding, run_->request.overwrite);
    if (!writer) return writer.error();
    run_->writer = std::move(writer).value();
    run_->pageInFile = 0;
    return {};
}

Status ExportRunner::startPage()
{
    const int page = run_->files[run_->file].pages[run_->pageInFile];
    const render::RenderRequest& ask = run_->asks.at(page);
    if (Status begun = run_->writer->beginPage(ask.tile.width, ask.tile.height); !begun) return begun;
    ImageFileWriter* writer = run_->writer.get();
    return job_.start(
        ask, render::PageRasterJob::Options{},
        [writer](const RasterImage& rows, int) { return writer->writeRows(rows); },
        [this](const Status& status) { onPageDone(status); });
}

void ExportRunner::onPageDone(const Status& status)
{
    if (!run_) return;
    Run& run = *run_;
    if (run.cancelling) {
        run.writer->abandon();
        return finish(std::nullopt, true);
    }
    if (!status) {
        run.writer->abandon();
        Error error = status.error();
        if (QLatin1String(error.messageKey) == QLatin1String("error.render.pageChanged"))
            error = Error{ErrorCode::Unavailable, QLatin1String("error.export.documentChanged"), error.context};
        return finish(error, false);
    }
    if (Status ended = run.writer->endPage(); !ended) {
        run.writer->abandon();
        return finish(ended.error(), false);
    }
    run.outcome.pagesDrawn += 1;
    run.pageInFile += 1;
    const bool fileDone = run.pageInFile == run.files[run.file].pages.size();
    if (fileDone) {
        Result<qint64> finished = run.writer->finish();
        run.writer.reset();
        if (!finished) return finish(finished.error(), false);
        run.outcome.written.push_back(run.files[run.file].name);
        run.file += 1;
    }
    // AFTER the file is in place, so a cancel from inside it keeps the page it was told of; and BEFORE the next page, so
    // a cancel from inside it starts nothing (`cancel` cannot stop a job here: none is running).
    if (run.progress) run.progress(run.outcome.pagesDrawn, run.outcome.pagesAsked);
    if (run.cancelling) {
        if (run.writer) run.writer->abandon();
        return finish(std::nullopt, true);
    }
    if (run.file == run.files.size()) return finish(std::nullopt, false);
    if (fileDone)
        if (Status opened = openFile(); !opened) return finish(opened.error(), false);
    if (Status started = startPage(); !started) {
        run.writer->abandon();
        return finish(started.error(), false);
    }
}

void ExportRunner::cancel()
{
    if (!run_ || run_->cancelling) return;
    run_->cancelling = true;
    // A run always has a page in the engine but inside `onPageDone` -- from its progress callback -- which looks at the
    // flag before it starts another. The writer is never let go while a job may still be writing into it.
    if (job_.isRunning()) job_.cancel();
}

void ExportRunner::finish(std::optional<Error> failed, bool cancelled)
{
    std::unique_ptr<Run> run = std::move(run_);
    run->outcome.failed = std::move(failed);
    run->outcome.cancelled = cancelled;
    RAWPAGE_LOG_INFO(LogSubsystem::Render) << "export:" << static_cast<int>(run->outcome.written.size()) << "file(s) written,"
                                           << run->outcome.pagesDrawn << "of" << run->outcome.pagesAsked << "page(s)"
                                           << (cancelled ? "-- cancelled" : run->outcome.failed ? "-- stopped" : "");
    // THROUGH THE PUMP AGAIN, so the caller's `done` may destroy this runner: here it is inside the job's own `done`.
    Done done = std::move(run->done);
    PictureOutcome outcome = std::move(run->outcome);
    scheduler_.callOnPump([alive = alive_, done = std::move(done), outcome = std::move(outcome)]() mutable {
        if (*alive && done) done(std::move(outcome));
    });
}

} // namespace rawpage::core
