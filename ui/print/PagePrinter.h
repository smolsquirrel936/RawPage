// ui/print/PagePrinter -- a print plan DRAWN: side by side, page by page, band by band, onto a printer or onto the print
// dialog's preview. Stage 8 T13 (`Stage8-SaveExport-Plan.md` D8-20, D8-24, D8-25, Q5; guide A-77 ... A-80, A-82, A-103).
//
// RAWPAGE PRINTS PIXELS (Q5): PDFium's vector print call takes a Windows device context, which may not cross into
// `pdf/render/` (`DW-2`). So each page of `core::PrintPlan` is drawn as D8-20 says a page leaves -- in BANDS of a million
// pixels on the `Background` lane past the cache, at most two in hand (`core/render/PageRasterJob`) -- at the plan's
// resolution, turned as the plan turns it (the request's view rotation), and only the part of it the plan's clip lets
// onto the sheet: a page overhanging the paper at actual size is never drawn past its edge. The one engine thread is held
// for one band at a time, so a person reading another document scrolls as though nothing ran (A2 at Stage 8, guide A-103).
//
// WHAT IS DRAWN is what printing shows: the flags the caller passes -- `RenderFlags::Printing`, so optional content follows
// its `/Print` usage and an annotation its print flag; the annotations or the form fields alone (`commenting/printComments`);
// grey -- the page's unsaved state (its revision, an unsaved turn as a delta against the engine's tree, D3-15) and the
// layers the screen hides. A page is drawn at ONE revision (D8-20(c)): where the document changes while it prints, the run
// ends with `error.print.documentChanged`.
//
// -------------------------------------------------------------------------------------------
// WHERE THE SHEETS GO: a `SheetSink`, so the printer and the preview draw the SAME plan the same way (guide A-79)
// -------------------------------------------------------------------------------------------
// `PrinterSheets` paints onto a `QPrinter` with the whole paper as its page (`setFullPage`), so a plan's points map to the
// printer's pixels by its resolution alone; where the printer's resolution is not the plan's -- a 1,200 dpi printer, a
// document permitted low quality only (150 dpi, D8-25) -- it scales by the ratio. `PictureSheets` paints each side into an
// image, the preview's, at whatever resolution it is given.
//
// THE THREADS. A sink's `beginSide`, `endSide`, `finish` and `abandon` are called on the thread that pumps the scheduler;
// `drawBand` on the raster job's own thread, never while any of the others runs -- the job hands over a band only between
// `start` and its `done`, and calls `done` only once the consumer has let go -- so a painter begun on one thread paints on
// another strictly after it, and nothing the UI thread does waits for a band to be painted.
//
// THE CONTRACT, as `core::ExportRunner`'s: `done` exactly once for each run `start` accepted, from inside a
// `deliverReady()`, never from `start` or `cancel`. CANCEL lets the band in the engine and the one being painted finish,
// abandons the sink -- a printer's job is aborted, so nothing half-printed is spooled -- and calls `done` with `cancelled`.
// Destroying the printer cancels and calls nothing.

#ifndef RAWPAGE_UI_PRINT_PAGEPRINTER_H
#define RAWPAGE_UI_PRINT_PAGEPRINTER_H

#include "core/Result.h"
#include "core/backend.h"
#include "core/doc/Revision.h"
#include "core/print/PrintPlan.h"
#include "core/render/PageRasterJob.h"
#include "core/render/RenderRequest.h"
#include "core/render/RenderScheduler.h"

#include <QImage>
#include <QPainter>
#include <QPoint>
#include <QRect>
#include <QString>

#include <functional>
#include <memory>
#include <optional>
#include <vector>

class QPrinter;

namespace rawpage::core {
class PageTree;
}

namespace rawpage::ui {

class SheetSink {
public:
    virtual ~SheetSink() = default;
    // On the pumping thread: side `index` of the plan begins (from 0, in the order printed).
    virtual core::Status beginSide(const core::PrintSide& side, int index) = 0;
    // On the raster job's thread: rows of a page, at the sink's resolution, their top-left at `at`, nothing outside `clip`.
    virtual core::Status drawBand(const QImage& rows, QPoint at, const QRect& clip) = 0;
    virtual core::Status endSide() = 0;
    virtual core::Status finish() = 0;
    virtual void abandon() = 0;
};

// Onto a printer, its painter begun at the first side. `planDpi` is the resolution the bands are drawn at.
class PrinterSheets final : public SheetSink {
public:
    PrinterSheets(QPrinter& printer, int planDpi);
    ~PrinterSheets() override;
    core::Status beginSide(const core::PrintSide& side, int index) override;
    core::Status drawBand(const QImage& rows, QPoint at, const QRect& clip) override;
    core::Status endSide() override { return {}; }
    core::Status finish() override;
    void abandon() override;

private:
    QPrinter& printer_;
    int planDpi_ = 0;
    double scale_ = 1.0;   // the printer's pixels per plan pixel
    QPainter painter_;
};

// Into images, one a side, white where nothing is drawn -- the print dialog's preview.
class PictureSheets final : public SheetSink {
public:
    explicit PictureSheets(QSize side) : size_(side) {}
    core::Status beginSide(const core::PrintSide& side, int index) override;
    core::Status drawBand(const QImage& rows, QPoint at, const QRect& clip) override;
    core::Status endSide() override { return {}; }
    core::Status finish() override { return {}; }
    void abandon() override {}
    const std::vector<QImage>& sides() const noexcept { return sides_; }

private:
    QSize size_;
    std::vector<QImage> sides_;
};

struct PrintOutcome {
    int sidesDone = 0;
    int sidesTotal = 0;
    bool cancelled = false;
    std::optional<core::Error> failed;   // why it stopped early; unset when it finished or was cancelled
};

class PagePrinter {
public:
    // STAGE 8 T17 (D8-29): the document a plan's APPENDED pages come from -- the comments summary, opened for the print and
    // in no tab -- drawn as printing shows it, its annotations with it (it has none). Absent, an appended page is left
    // blank: the preview, which draws the sheet and not the summary's pages.
    struct Appendix {
        core::DocumentHandle document;
        const core::PageTree* model = nullptr;
        core::Revision revision;
    };
    struct Options {
        core::render::RenderFlags flags = core::render::RenderFlags::Printing | core::render::RenderFlags::Annotations;
        int dpi = 0;                      // the resolution drawn at; 0: the plan's
        int firstSide = 0;                // the sides drawn: [firstSide, firstSide + sideCount) -- the preview draws one
        int sideCount = -1;               // -1: to the last
        std::optional<Appendix> appendix;
    };
    using Progress = std::function<void(int sidesDone, int sidesTotal)>;
    using Done = std::function<void(PrintOutcome)>;

    PagePrinter(core::IDocumentBackend& backend, core::render::RenderScheduler& scheduler);
    ~PagePrinter();
    PagePrinter(const PagePrinter&) = delete;
    PagePrinter& operator=(const PagePrinter&) = delete;

    // `model` is the document's pages as the screen shows them and `revision` the revision they are at; read here and not
    // kept. Refused, `done` not called: one already running (`error.print.busy`); the document does not permit printing
    // (`error.print.forbidden`, D8-25 -- asked here too, so nothing reaches paper past it); an unknown document; a plan
    // naming a page the model does not have; the sink's first side refused.
    core::Status start(core::DocumentHandle document, const core::PageTree& model, core::Revision revision, const core::PrintPlan& plan,
                       const Options& options, SheetSink& sink, Progress progress, Done done);
    bool isRunning() const noexcept { return run_ != nullptr; }
    core::DocumentHandle runningFor() const noexcept;
    void cancel();

    // The flags a page is printed with: as printing shows it, with its comments or its form fields alone, grey or not.
    static core::render::RenderFlags flagsFor(bool comments, bool grey) noexcept;

private:
    struct Run;
    core::Status startSide();
    core::Status startPlacement();
    void onPlacementDone(const core::Status& status);
    void advance();
    void finish(std::optional<core::Error> failed, bool cancelled);

    core::IDocumentBackend& backend_;
    core::render::RenderScheduler& scheduler_;
    std::unique_ptr<Run> run_;
    std::shared_ptr<bool> alive_ = std::make_shared<bool>(true);
    core::render::PageRasterJob job_;   // AFTER `run_`, so it is destroyed first and its consumer has let go of the sink
};

// ONE PRINT, AS THE SHELL HOLDS IT: the printer, the sink painting onto it, and the runner -- destroyed runner first, so
// nothing is still painting when the printer goes.
class PrinterJob {
public:
    PrinterJob(core::IDocumentBackend& backend, core::render::RenderScheduler& scheduler, std::unique_ptr<QPrinter> printer, int planDpi);
    ~PrinterJob();
    PrinterJob(const PrinterJob&) = delete;
    PrinterJob& operator=(const PrinterJob&) = delete;
    QPrinter& printer() noexcept { return *printer_; }
    PrinterSheets& sheets() noexcept { return *sheets_; }
    PagePrinter& runner() noexcept { return runner_; }

private:
    std::unique_ptr<QPrinter> printer_;
    std::unique_ptr<PrinterSheets> sheets_;
    PagePrinter runner_;
};

} // namespace rawpage::ui

#endif // RAWPAGE_UI_PRINT_PAGEPRINTER_H
