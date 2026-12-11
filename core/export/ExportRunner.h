// core/export/ExportRunner -- pictures of pages, from what the person asked to the files on disk. Stage 8 T12
// (`Stage8-SaveExport-Plan.md` D8-20, D8-22, D8-25; guide A-70, A-71, A-73 ... A-75).
//
// `ExportPlan` decides the files and their names; this draws each page as D8-20 says a page leaves -- in BANDS of a
// million pixels on the `Background` lane past the cache, at most two in hand (`core/render/PageRasterJob`) -- and hands
// each band, on the job's own thread, to the file being written (`IDocumentBackend::imageFileWriter`, `pdf/ops/`'s
// encoders). A page is never held whole and the one engine thread is never held for longer than one band, so a person
// reading another document scrolls as though nothing ran (A2 at Stage 8, `Tech-Stack-Plan.md` §3.3).
//
// -------------------------------------------------------------------------------------------
// WHAT IS DRAWN IS WHAT THE SCREEN SHOWS
// -------------------------------------------------------------------------------------------
// The model's page as it stands at `start`: its size and its rotation, an unsaved turn included (the request's delta
// against the engine's tree, as `TilePresenter` asks, D3-15); its annotations; the layers the screen hides hidden
// (`RenderScheduler::layerView`). Not the session's view rotation, which is nobody's document. Anti-aliasing off draws
// text, images and line art unsmoothed. The page is drawn at ONE revision (D8-20(c)): where the document changes while
// it exports, the run ends with `error.export.documentChanged`, the files finished before it kept and counted.
//
// -------------------------------------------------------------------------------------------
// D8-25: COPY NOT ALLOWED REFUSES IT
// -------------------------------------------------------------------------------------------
// `Permissions::mayExport` is asked at `start` -- here, not in a dialog, so a batch run (flow K) is held to it too.
//
// -------------------------------------------------------------------------------------------
// THE CONTRACT
// -------------------------------------------------------------------------------------------
// Everything but the bands' writing runs on the thread that pumps the scheduler (`RenderScheduler::deliverReady`).
// `done` is called exactly once for each run `start` accepted, from inside a `deliverReady()`, never from `start` or
// `cancel` themselves. CANCEL lets the band in the engine and the band being written finish, removes the file in hand
// -- nothing is half-written (guide A-73) -- and keeps every file finished before it, which `done` counts. Destroying
// the runner cancels and calls nothing.

#ifndef RAWPAGE_CORE_EXPORT_EXPORTRUNNER_H
#define RAWPAGE_CORE_EXPORT_EXPORTRUNNER_H

#include "core/backend.h"
#include "core/doc/Revision.h"
#include "core/export/ExportPlan.h"
#include "core/render/PageRasterJob.h"
#include "core/render/RenderScheduler.h"

#include <QString>

#include <functional>
#include <memory>
#include <optional>
#include <vector>

namespace rawpage::core {

class PageTree;

struct PictureOutcome {
    std::vector<QString> written;    // the files finished, their names, in the order written
    int pagesDrawn = 0;
    int pagesAsked = 0;
    bool cancelled = false;
    std::optional<Error> failed;     // why the run stopped early; unset when it finished or was cancelled
};

class ExportRunner {
public:
    // On the pumping thread, after each page -- and after the file it finished, if it finished one, is in place. It may
    // `cancel`; it may not destroy the runner.
    using Progress = std::function<void(int pagesDone, int pagesTotal)>;
    using Done = std::function<void(PictureOutcome)>;

    ExportRunner(IDocumentBackend& backend, render::RenderScheduler& scheduler);
    ~ExportRunner();
    ExportRunner(const ExportRunner&) = delete;
    ExportRunner& operator=(const ExportRunner&) = delete;

    // `model` is the document's pages as the screen shows them and `revision` the revision they are at; both are read
    // here and not kept. Refused, with no run and `done` not called: one already running (`error.export.busy`); the
    // document does not permit copying (`error.export.copyForbidden`, D8-25); `ExportPlan`'s refusals; an unknown
    // document; a planned name the folder holds while `request.overwrite` is false (`error.export.exists`, the first such
    // name -- every name is checked before the first file); the first file not made.
    Status start(DocumentHandle document, const PageTree& model, Revision revision, PictureRequest request, Progress progress,
                 Done done);
    bool isRunning() const noexcept { return run_ != nullptr; }
    DocumentHandle runningFor() const noexcept;
    void cancel();

    // The flags a picture is drawn with: annotations, and smoothing off where `antialias` is.
    static render::RenderFlags flagsFor(bool antialias) noexcept;

private:
    struct Run;
    Status openFile();
    Status startPage();
    void onPageDone(const Status& status);
    void finish(std::optional<Error> failed, bool cancelled);

    IDocumentBackend& backend_;
    render::RenderScheduler& scheduler_;
    std::unique_ptr<Run> run_;
    std::shared_ptr<bool> alive_ = std::make_shared<bool>(true);   // false once this is gone: what a queued `done` reads
    render::PageRasterJob job_;   // AFTER `run_`, so it is destroyed first and its consumer has let go of the writer
};

} // namespace rawpage::core

#endif // RAWPAGE_CORE_EXPORT_EXPORTRUNNER_H
