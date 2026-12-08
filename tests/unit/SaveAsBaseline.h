// tests/unit/SaveAsBaseline.h -- what Stage 7's writer wrote, as SHA-256 per corpus file. Stage 8 T4, guide case A-25
// (`Stage8-SaveExport-Testing-Guide.md` §5.6), decision D8-4 (`Stage8-SaveExport-Plan.md` §3.1): `FullWriter` gains
// options, and its DEFAULT output does not change by a byte.
//
// TWO PATHS, each one Stage 7 signed off and each ending in `pdf/cos/FullWriter`'s default:
//   * `rewrite` -- `FullWriter::rewrite` over the file as it is on disk, its table as `openWithRepair` reads it;
//   * `saveas`  -- Stage 7 guide A-122's Save As: the first page moved to the end and a highlight added on the new
//                  first page, then `SaveCoordinator::saveAs` (a signed file is kept by appending, as A-122 says).
// NOT AN EXTRACT: `DocumentAssembler` seeds each new document's `/ID` afresh (D7-30), so two runs differ by design --
// measured: 148 of 152 extracts differed between two captures at `37f67bc` -- and its bytes are written by
// `FullWriter::rewrite`, which the `rewrite` rows hold.
// A file a path refuses is a row too, with the refusal's key in place of a hash, so a refusal that changed is seen.
//
// THE BASELINE WAS CAPTURED AT `37f67bc`, Stage 7's sign-off, before T4 touched the writer: this header was copied
// into a worktree of that commit with HEAD's `corpus/` beside it, and its capture case run there
// (`tests/baselines/stage7-saveas-sha256.txt`'s own first lines say how). The comparison in `tst_fullwriter.cpp`
// runs the SAME function on today's code.
//
// DETERMINISM. Nothing here may read the clock or a random source: the highlight's `/NM` is fixed and its date is
// A-122's. A case that captured twice and differed would be a baseline of nothing -- the capture is run twice.
//
// WHAT IT DOES NOT COVER (convention 19): an option's output -- `tst_fullwriter`'s option cases and `tst_rewriter`;
// an encrypted file, which no first-party path writes. THE DATE (Stage 8 T5, D8-9): the `saveas` rows are written
// with a clock that writes none, so they stay Stage 7's bytes; the dated Save As is compared with them object by object
// in `tst_fullwriter.cpp`, and differs in the date's objects alone (A-25's amendment, listed in A-36).

#ifndef RAWPAGE_TESTS_UNIT_SAVEASBASELINE_H
#define RAWPAGE_TESTS_UNIT_SAVEASBASELINE_H

#include "SaveSession.h"
#include "core/cmd/commands/AnnotationCommands.h"
#include "core/cmd/commands/PageCommands.h"
#include "core/doc/Annotation.h"
#include "core/doc/AnnotationGeometry.h"
#include "pdf/cos/FullWriter.h"
#include "pdf/cos/XrefRepair.h"

#include <QByteArray>
#include <QString>

#include <algorithm>
#include <filesystem>
#include <string>
#include <vector>

namespace rawpage::tests::saveas_baseline {

struct Row {
    std::string kind;   // rewrite, saveas
    std::string file;   // relative to corpus/, with '/'
    std::string value;  // a SHA-256 in hex, or "refused <key> <context>", or "not-editable"

    std::string line() const { return kind + ' ' + value + ' ' + file; }
};

inline std::string keyOf(const core::Error& error)
{
    return "refused " + QString(error.messageKey).toStdString() + " " + error.context.toStdString();
}

inline std::vector<std::string> corpusFiles()
{
    namespace fs = std::filesystem;
    std::vector<std::string> files;
    for (const auto& entry : fs::recursive_directory_iterator(RAWPAGE_CORPUS_DIR)) {
        if (!entry.is_regular_file() || entry.path().extension() != ".pdf") continue;
        const std::string relative = fs::relative(entry.path(), RAWPAGE_CORPUS_DIR).generic_string();
        if (relative.rfind("encrypted/", 0) == 0) continue;
        files.push_back(relative);
    }
    std::sort(files.begin(), files.end());
    return files;
}

inline std::string hashOf(const std::string& bytes)
{
    return sha256(QByteArray(bytes.data(), static_cast<qsizetype>(bytes.size())));
}

inline std::string sourceOf(const std::string& relative)
{
    const QByteArray file = readAllBytes(corpusFile(relative));
    return std::string(file.constData(), static_cast<std::size_t>(file.size()));
}

inline std::string rewriteOf(const std::string& relative)
{
    const std::string source = sourceOf(relative);
    auto opened = pdf::cos::openWithRepair(source);
    if (!opened) return keyOf(opened.error());
    auto written = pdf::cos::FullWriter::rewrite(source, opened.value().table);
    if (!written) return keyOf(written.error());
    return hashOf(written.value().bytes);
}

// A-122's highlight, with a fixed name so that two runs write the same bytes.
inline core::Annotation highlightOn(SaveSession& session, int page)
{
    const core::Page* entry = session.backend.pages(session.handle)->at(page);
    REQUIRE(entry != nullptr);
    const core::PdfRect box = entry->cropBox();
    const double left = box.left() + box.size.width * 0.1;
    const double right = left + box.size.width * 0.3;
    const double top = box.bottom() + box.size.height * 0.6;
    core::Annotation a = core::newAnnotation(core::AnnotationSubtype::Highlight, page, QStringLiteral("A-122"), 1791504000);
    a.nm = QStringLiteral("stage8-a25-highlight");
    a.id = core::AnnotationId::ofCreated(a.nm);
    a.quadPoints = {left, top, right, top, left, top - 14.0, right, top - 14.0};
    a.rect = *core::boundsOfPoints(a.quadPoints);
    a.color = {1.0, 0.8, 0.0};
    a.contents = QStringLiteral("rewritten");
    return a;
}

// The Save As of `relative` after the move and the highlight -- its bytes in `out` when there are any. UNDATED (Stage 8 T5,
// D8-9): the session's clock writes no date, so these are the bytes Stage 7 wrote; `dated` writes the fixed clock's, as
// every other session does. A-25 compares the two object by object.
inline std::string saveAsOf(const std::string& relative, bool dated = false, QByteArray* out = nullptr)
{
    auto session = openCopy(relative);
    if (!session) return "not-editable";
    if (!dated) session->coordinator->setClock(undatedSaveClock);
    const int pages = session->journal->document().pages().count();
    if (pages >= 2) {
        if (core::Status moved = session->journal->run(std::make_unique<core::MovePagesCommand>(std::vector<int>{0}, pages - 1));
            !moved)
            return keyOf(moved.error());
    }
    if (session->backend.permissions(session->handle)->mayAnnotate(0)) {
        if (core::Status added = session->journal->run(
                std::make_unique<core::AddAnnotationCommand>(std::vector<core::Annotation>{highlightOn(*session, 0)}));
            !added)
            return keyOf(added.error());
    }
    const QString target = session->directory.filePath(QStringLiteral("rewritten.pdf"));
    auto saved = session->coordinator->saveAs(*session->journal, target);
    if (!saved) return keyOf(saved.error());
    if (saved.value().kind != core::SaveOutcome::Kind::Saved) return "save-as-required";
    const QByteArray bytes = readAllBytes(target);
    if (out != nullptr) *out = bytes;
    return sha256(bytes);
}

inline std::vector<Row> compute()
{
    std::vector<Row> rows;
    for (const std::string& relative : corpusFiles()) {
        rows.push_back({"rewrite", relative, rewriteOf(relative)});
        rows.push_back({"saveas", relative, saveAsOf(relative)});
    }
    return rows;
}

} // namespace rawpage::tests::saveas_baseline

#endif // RAWPAGE_TESTS_UNIT_SAVEASBASELINE_H
