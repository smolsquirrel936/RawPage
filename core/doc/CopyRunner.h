// core/doc/CopyRunner -- a COPY of an open document, made off the thread that asked for it and put in place as a save
// is. Stage 8 T4 (`Stage8-SaveExport-Plan.md` D8-2, D8-3; guide A-28, A-29). Every copy surface -- Save As Optimized
// (T9), a conformance copy (T11), a target version, linearization -- starts one here; T4 builds it with none.
//
// IN `core/`, AND WRITING NO BYTE ITSELF, as `SaveCoordinator`: where the copy may go and in what order the steps run
// are domain policy flow K must reach without a window. The bytes are the backend's (`RewriteSource::write`), the flush
// and the replace `platform::IDurableFiles`' -- so a copy over an existing file is as safe as a save over one (D3-4).
//
// -------------------------------------------------------------------------------------------
// `start`, IN ORDER
// -------------------------------------------------------------------------------------------
//   0. **Refused at once, nothing written and `done` not called** (D8-2): a run still going (`error.rewrite.busy`); no
//      `IDurableFiles` (`error.save.noDurableFiles`); a target naming the document's OWN file (`error.rewrite.ownFile`) --
//      a copy renumbers, and the tab cannot follow it there -- or a file another tab holds (`error.rewrite.targetOpen`);
//      and the backend's refusal of the snapshot (`IDocumentBackend::rewriteSource`: encrypted, readings that disagree).
//      Paths are compared as `DocumentId::normalizePath` compares them.
//   1. **The snapshot**, on the calling thread: the document as a save would compose it now. What the person does next
//      changes nothing the copy writes, and the tab -- its path, dirty state, undo history, journal -- is not touched.
//   2. **On a thread of its own**: `RewriteSource::write` into `<dir>/.<name>.rawpage-<pid>.tmp`
//      (`SaveCoordinator::temporaryPathFor`), which verifies the file from its path; then `syncToDisk`, then
//      `replaceFile(target, temporary)`.
//   3. `done`, posted back, exactly once per run `start` accepted.
// **A failure or a cancel anywhere leaves the target as it was** -- absent, or the file it was -- and no temporary file.
// A cancel takes effect at the pipeline's next step or before the replace (`error.rewrite.cancelled`); once the replace
// has begun the copy is finished.
//
// THE OPTIMIZER (Stage 8 T9, D8-17: the estimate IS the result) splits `start` in two: `estimate` makes the copy in
// memory and verifies it, and `commit` writes THOSE bytes, read back from the temporary file before the replace -- so
// the size the dialog showed is the size of the file left, to the byte, and the copy is of the document as it stood
// when the estimate was asked for. `audit` reads where the document's bytes are, for the dialog's first column.
//
// WHAT A COPY SAYS OF ITSELF (Stage 8 guide I-35, D8-9 as the user decided it 2026-12-12): every copy `start` and
// `estimate` make is handed a `CopyStamp` -- this runner's clock read once and its producer, `RawPage <version>` -- so a
// copy says what made it, and a copy holding changes the file on disk does not have carries the date it was made.
//
// THREADS, as `MergeRunner`: `progress` and `done` are posted to the thread that called `start` and run in its event
// loop. Destroying the runner cancels a run, waits for its thread, and calls nothing.

#ifndef RAWPAGE_CORE_DOC_COPYRUNNER_H
#define RAWPAGE_CORE_DOC_COPYRUNNER_H

#include "core/WorkerThread.h"
#include "core/backend.h"
#include "core/doc/Rewrite.h"
#include "core/export/FlowExport.h"
#include "platform/platform.h"

#include <QDateTime>
#include <QObject>
#include <QString>

#include <atomic>
#include <functional>
#include <memory>
#include <vector>

namespace rawpage::core {

struct CopyRequest {
    QString target;                    // where the copy goes
    std::vector<QString> heldPaths;    // the files other tabs hold, which a copy may not replace
    RewriteOptions options;
};

struct CopiedDocument {
    QString path;
    RewriteReport report;
};

// Stage 8 T9 (D8-17): a copy made and verified in MEMORY, and the snapshot that made it -- whose `put` writes it.
struct CopyEstimate {
    RewriteOptions options;
    std::shared_ptr<RewriteSource> source;
    std::shared_ptr<const BuiltCopy> copy;
};

class CopyRunner {
public:
    using Progress = std::function<void(int done, int total)>;
    using Done = std::function<void(Result<CopiedDocument>)>;
    using AuditDone = std::function<void(Result<RewriteSource::Audits>)>;
    using EstimateDone = std::function<void(Result<CopyEstimate>)>;
    using CheckDone = std::function<void(Result<ConformanceReports>)>;
    using ImagesDone = std::function<void(Result<EmbeddedImagesReport>)>;
    using FlowDone = std::function<void(Result<FlowExportReport>)>;

    // `durableFiles` may be null, and every copy is then refused by key, as every save is.
    CopyRunner(IDocumentBackend& backend, platform::IDurableFiles* durableFiles);
    ~CopyRunner();
    CopyRunner(const CopyRunner&) = delete;
    CopyRunner& operator=(const CopyRunner&) = delete;

    // `ownPath` is the file `document` was opened from or last saved to; empty for an untitled one.
    Status start(DocumentHandle document, const QString& ownPath, CopyRequest request, Progress progress, Done done);

    // ---- THE OPTIMIZER'S THREE (Stage 8 T9, D8-17) -- each one run at a time with `start`, each refused at once by
    // `error.rewrite.busy` beside one, each answering `done` exactly once, posted back, as `start` does.
    // Where the document's bytes are now, as saved and as a plain copy (D8-13) -- the dialog's first column. Step 0's
    // backend refusals; nothing written.
    Status audit(DocumentHandle document, AuditDone done);
    // THE ESTIMATE: the copy `options` asks for, made and verified in memory (`RewriteSource::build`) from a snapshot
    // taken now -- unsaved edits in it -- with the audit of its bytes. Nothing written; a cancel answers
    // `error.rewrite.cancelled`.
    Status estimate(DocumentHandle document, RewriteOptions options, Progress progress, EstimateDone done);
    // ACCEPTING IT: `estimate`'s bytes put where `request.target` names, as `start` puts a copy -- refused at once as
    // `start` refuses (busy, no durable files, the document's own file, one another tab holds), and by
    // `error.rewrite.staleEstimate` when `request.options` are not the options it was made with; then on a thread of
    // its own, `RewriteSource::put` into the temporary path (read back: those bytes or nothing), the flush, the
    // replace. A cancel before the replace leaves no file. The bytes are NOT made again: the file is the estimate.
    Status commit(const QString& ownPath, CopyRequest request, CopyEstimate estimate, Progress progress, Done done);

    // ---- Stage 8 T10 (D8-18): THE CONFORMANCE CHECK, the report dialog's. The document as a save would write it NOW --
    // unsaved edits in it -- checked against the five targets on the worker (`RewriteSource::checkConformance`); one run
    // at a time with the others, refused at once by `error.rewrite.busy` beside one and by the backend's refusal of the
    // snapshot (an encrypted document: `error.pdf.encrypted`); `done` exactly once, posted back. Nothing written.
    Status check(DocumentHandle document, CheckDone done);

    // ---- Stage 8 T12 (D8-23): THE DOCUMENT'S OWN IMAGES exported as they are, from the document as a save would write it
    // NOW, on the worker (`RewriteSource::exportImages`): one run at a time with the others, refused at once by
    // `error.rewrite.busy` beside one and by the backend's refusal of the snapshot (an encrypted document:
    // `error.pdf.encrypted`); `progress` posted back between images; `cancel` answers the images finished so far with
    // `cancelled` set. `done` exactly once, posted back. The permission to copy is the caller's to ask first (D8-25).
    Status exportImages(DocumentHandle document, EmbeddedImagesRequest request, Progress progress, ImagesDone done);

    // ---- Stage 8 T14 (D8-26): TEXT, HTML OR RTF OUT -- `FlowExport::run` on the worker: the pages' text, read before by
    // the caller on the engine thread, built into a flow document with the pictures the document as a save would write
    // it draws, written, and put at `request.path` by the backend (`writeFlowFiles`). One run at a time with the others,
    // refused at once by `error.rewrite.busy` beside one. A document no snapshot is taken of (an encrypted one) is still
    // exported, without its pictures, and the report says so. `done` exactly once, posted back. The permission to copy
    // is the caller's to ask first (D8-25). Stage 8 T15 (D8-27): with `request.office` set, Word's own conversion of the
    // whole document instead -- a snapshot refused is refused at once, its key answered -- through
    // `IDocumentBackend::convertThroughOffice` on the worker.
    Status exportFlow(DocumentHandle document, FlowExportRequest request, FlowDone done);

    bool isRunning() const noexcept { return running_; }
    void cancel() noexcept { cancelled_->store(true); }

    // ---- WHAT A COPY SAYS OF ITSELF -- Stage 8 guide I-35 (D8-9; `CopyStamp`, `core/doc/Rewrite.h`). `start` and
    // `estimate` read the clock once and hand the backend that date with the producer; `audit`, `check` and
    // `exportImages` make no copy and hand neither. THE CLOCK is injected, as `SaveCoordinator`'s is, so a suite's
    // copies are reproducible: the product's is the local time with its offset, to the second, and a clock answering an
    // INVALID time dates nothing. THE PRODUCER is `defaultProducer()` unless a case sets another; empty, none is written.
    void setClock(std::function<QDateTime()> clock) { clock_ = std::move(clock); }
    void setProducer(QString producer) { producer_ = std::move(producer); }
    // "RawPage" and the version `rawpage --version` prints (`project(RawPage VERSION ...)`).
    static QString defaultProducer();

    // The process id the temporary file is named by. The product's own, unless a test says otherwise.
    void setProcessIdForTesting(qint64 processId) { processId_ = processId; }

private:
    void join();
    // The stamp a copy is made with: the clock read now, and the producer.
    CopyStamp stamp() const;
    // Step 0's checks of where a copy may go (D8-2).
    Status admit(const QString& ownPath, const CopyRequest& request) const;
    // `work` on the worker, `done` posted back with its answer, `log` first. The one shape of every run.
    template <typename T>
    void launch(std::function<Result<T>(const RewriteProgress&, const std::atomic<bool>&)> work, Progress progress,
                std::function<void(Result<T>)> done, std::function<void(const Result<T>&)> log);

    IDocumentBackend& backend_;
    platform::IDurableFiles* durableFiles_;
    QObject context_;
    WorkerThread worker_;
    std::shared_ptr<std::atomic<bool>> cancelled_;
    bool running_ = false;
    qint64 processId_;
    std::function<QDateTime()> clock_;
    QString producer_ = defaultProducer();
};

} // namespace rawpage::core

#endif // RAWPAGE_CORE_DOC_COPYRUNNER_H
