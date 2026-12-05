// core/doc/Rewrite -- a COPY of an open document, written again: what is asked for, and what comes back. Stage 8 T4,
// decisions D8-2, D8-3, D8-4, D8-5 and D8-35 (`Stage8-SaveExport-Plan.md` §3).
//
// -------------------------------------------------------------------------------------------
// A COPY IS NOT A COMMAND, AND THE TAB DOES NOT MOVE (D8-2, Q1)
// -------------------------------------------------------------------------------------------
// An output that renumbers objects -- packed, renumbered, linearized, or under a target version -- is written as a NEW
// FILE and the open document stays where it was: its path, dirty state, undo history and recovery journal, because
// every identity the session holds is an object number. So nothing here is journalled. What the backend hands over is
// a SOURCE (`IDocumentBackend::rewriteSource`): the document as a save would compose it NOW, unsaved edits included,
// held as a snapshot so that the work can run on another thread while the person goes on editing.
//
// `RewriteSource::write` runs D8-3's one pipeline -- the passes, then the writer, then a verify -- into a temporary file
// and reads that file back from its path before answering; `core/doc/CopyRunner` then flushes it and replaces the
// target, as a save does (D3-4). A pass states what it changed as `RewriteEntry`s; at Stage 8 T4 the one pass is D8-35's:
// a signed document's signature VALUES are removed rather than carried over broken.
//
// Pure: QtCore and the standard library -- `rawpage_tests`, under `portable-asan` too.

#ifndef RAWPAGE_CORE_DOC_REWRITE_H
#define RAWPAGE_CORE_DOC_REWRITE_H

#include "core/Result.h"

#include <QString>

#include <functional>
#include <vector>

namespace rawpage::core {

// What a copy is written as (D8-4, D8-5). All false and 0 is an ordinary rewrite, every number kept -- Stage 7's
// Save As, here for a copy that changes nothing but its file.
struct RewriteOptions {
    bool objectStreams = false;   // objects packed into object streams, indexed by a cross-reference stream
    bool renumber = false;        // numbered from 1 in page order, with no gap
    bool linearize = false;       // ISO 32000-1 Annex F; implies `renumber`
    int version = 0;              // 0: the document's own; 14 ... 17: PDF 1.4 ... 1.7, claimed only when true

    bool operator==(const RewriteOptions&) const = default;
};

// One fact of a copy, by catalog key: what a pass changed, or why an option was not honoured. `object` is in the
// SOURCE's numbering (-1 for none), `context` the key's argument -- a feature, a field's name.
//   * `rewrite.signatureRemoved`   -- a signature field's value, not carried over (D8-35); `context` its name
//   * `rewrite.permsRemoved`       -- the catalog's `/Perms`, which named a removed signature
//   * `rewrite.versionNeeds`       -- why the target version was not written: `context` the feature and the version
//   * `rewrite.packingWithheld`    -- object streams asked for under a 1.4 target, which has none
struct RewriteEntry {
    QString key;
    long long object = -1;
    QString context;
};

struct RewriteReport {
    QString header;               // the header line written, `%PDF-1.7`
    bool versionWritten = false;  // `RewriteOptions::version` is that header
    bool linearized = false;
    long long objects = 0;        // objects the copy holds that its trailer reaches
    long long objectStreams = 0;
    long long packed = 0;         // objects inside them
    int pages = 0;
    qint64 bytes = 0;
    int signaturesRemoved = 0;
    std::vector<RewriteEntry> entries;
};

// Called between the pipeline's steps, on the thread running it: `done` of `total`. Answering false cancels, and the
// call ends with `error.rewrite.cancelled` and no file.
using RewriteProgress = std::function<bool(int done, int total)>;

class RewriteSource {
public:
    virtual ~RewriteSource() = default;

    virtual int pageCount() const = 0;
    // Signatures a copy will NOT carry: each field holding one, read first-party (`pdf/ops/SignatureFields`).
    virtual int signatureCount() const = 0;

    // The pipeline into `temporaryPath` -- a name nothing holds, which this creates -- verified FROM THAT PATH. On any
    // failure, a cancel included, the file does not exist and the refusal is by key: `error.rewrite.cancelled`,
    // `error.rewrite.writeFailed` (the path), `error.rewrite.verifyFailed` (what failed), the writers' own
    // (`error.pdf.*`). Callable from any thread, once at a time: the snapshot is the source's own.
    virtual Result<RewriteReport> write(const RewriteOptions& options, const QString& temporaryPath,
                                        const RewriteProgress& progress) = 0;
};

} // namespace rawpage::core

#endif // RAWPAGE_CORE_DOC_REWRITE_H
