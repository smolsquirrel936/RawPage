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
// THREADS, as `MergeRunner`: `progress` and `done` are posted to the thread that called `start` and run in its event
// loop. Destroying the runner cancels a run, waits for its thread, and calls nothing.

#ifndef RAWPAGE_CORE_DOC_COPYRUNNER_H
#define RAWPAGE_CORE_DOC_COPYRUNNER_H

#include "core/WorkerThread.h"
#include "core/backend.h"
#include "core/doc/Rewrite.h"
#include "platform/platform.h"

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

class CopyRunner {
public:
    using Progress = std::function<void(int done, int total)>;
    using Done = std::function<void(Result<CopiedDocument>)>;

    // `durableFiles` may be null, and every copy is then refused by key, as every save is.
    CopyRunner(IDocumentBackend& backend, platform::IDurableFiles* durableFiles);
    ~CopyRunner();
    CopyRunner(const CopyRunner&) = delete;
    CopyRunner& operator=(const CopyRunner&) = delete;

    // `ownPath` is the file `document` was opened from or last saved to; empty for an untitled one.
    Status start(DocumentHandle document, const QString& ownPath, CopyRequest request, Progress progress, Done done);
    bool isRunning() const noexcept { return running_; }
    void cancel() noexcept { cancelled_->store(true); }

    // The process id the temporary file is named by. The product's own, unless a test says otherwise.
    void setProcessIdForTesting(qint64 processId) { processId_ = processId; }

private:
    void join();

    IDocumentBackend& backend_;
    platform::IDurableFiles* durableFiles_;
    QObject context_;
    WorkerThread worker_;
    std::shared_ptr<std::atomic<bool>> cancelled_;
    bool running_ = false;
    qint64 processId_;
};

} // namespace rawpage::core

#endif // RAWPAGE_CORE_DOC_COPYRUNNER_H
