// tst_rewriter -- Stage 8 T4 (`Stage8-SaveExport-Plan.md` §6, D8-2, D8-3, D8-35): D8-3's one pipeline and the runner that
// puts a copy in place, headless. Guide cases A-24's pipeline half, A-26's report, A-28, A-29 and A-30's headless halves
// (`Stage8-SaveExport-Testing-Guide.md` §5.6).
//
// THE ORACLE for "nothing lost" is `tests/unit/CopyCheck.h`'s walk and remap, over what the pipeline was given; for "the
// tab stays where it was" it is the tab's own state read before and after -- its file's bytes, its recovery journal's
// bytes, its undo and redo, its dirty flag -- and every undo and redo afterwards.
//
// WHAT IT DOES NOT COVER (convention 19): pixels and PDFium's reading -- `tests/render/tst_copyengine.cpp`; an
// encrypted document, which this backend does not open -- the same file's A-30; the real replace -- this suite's
// `FakeDurableFiles` removes and renames (its header says so), `platform/win/WinDurableFiles` is measured by
// `tests/platform/tst_durablefiles.cpp`; and every surface that makes a copy, T9's and T11's.

#include <catch2/catch_test_macros.hpp>

#include "CopyCheck.h"
#include "SaveSession.h"
#include "TinyPdf.h"
#include "core/cmd/RecoveryJournal.h"
#include "core/cmd/commands/AnnotationCommands.h"
#include "core/cmd/commands/PageCommands.h"
#include "core/doc/Annotation.h"
#include "core/doc/AnnotationGeometry.h"
#include "core/doc/CopyRunner.h"
#include "core/doc/OptimizeProfile.h"
#include "pdf/cos/FullWriter.h"
#include "pdf/cos/XrefRepair.h"
#include "pdf/ops/DocumentRewriter.h"
#include "pdf/ops/MetadataOps.h"
#include "pdf/ops/PageOps.h"
#include "pdf/ops/RevisionWriter.h"
#include "pdf/ops/SignatureFields.h"
#include "tests/fuzz/RewriteFuzzBody.h"

#include <QCoreApplication>
#include <QDir>
#include <QDirIterator>
#include <QElapsedTimer>
#include <QFile>
#include <QRegularExpression>
#include <QTimeZone>

#include <filesystem>
#include <iostream>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

// Under AddressSanitizer -- GCC says so with a macro, clang through `__has_feature` (as `tst_annotstore.cpp` explains).
#if defined(__SANITIZE_ADDRESS__)
#define RAWPAGE_TEST_UNDER_ASAN 1
#elif defined(__has_feature)
#if __has_feature(address_sanitizer)
#define RAWPAGE_TEST_UNDER_ASAN 1
#endif
#endif

using namespace rawpage;

namespace {

std::string keyOf(const core::Error& error)
{
    return QString(error.messageKey).toStdString() + (error.context.isEmpty() ? "" : " " + error.context.toStdString());
}

std::string bytesOf(const QByteArray& bytes)
{
    return std::string(bytes.constData(), static_cast<std::size_t>(bytes.size()));
}

struct Way {
    const char* name;
    core::RewriteOptions options;
};

const std::vector<Way>& ways()
{
    static const std::vector<Way> all{
        {"plain", {}},
        {"packed", {true, false, false, 0}},
        {"renumbered", {false, true, false, 0}},
        {"linearized", {false, false, true, 0}},
        {"together", {true, true, true, 0}},
    };
    return all;
}

std::vector<std::string> editableCandidates()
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

// A-122's edits: the first page moved to the end, a highlight on the new first page -- named, so runs agree.
core::Status editAsA122(tests::SaveSession& session)
{
    const int pages = session.journal->document().pages().count();
    if (pages >= 2) {
        if (core::Status moved = session.journal->run(std::make_unique<core::MovePagesCommand>(std::vector<int>{0}, pages - 1)); !moved)
            return moved;
    }
    if (!session.backend.permissions(session.handle)->mayAnnotate(0)) return core::Status{};
    const core::Page* entry = session.backend.pages(session.handle)->at(0);
    const core::PdfRect box = entry->cropBox();
    const double left = box.left() + box.size.width * 0.1;
    const double top = box.bottom() + box.size.height * 0.6;
    core::Annotation a = core::newAnnotation(core::AnnotationSubtype::Highlight, 0, QStringLiteral("A-24"), 1791504000);
    a.nm = QStringLiteral("stage8-a24-highlight");
    a.id = core::AnnotationId::ofCreated(a.nm);
    a.quadPoints = {left, top, left + box.size.width * 0.3, top, left, top - 14.0, left + box.size.width * 0.3, top - 14.0};
    a.rect = *core::boundsOfPoints(a.quadPoints);
    a.color = {1.0, 0.8, 0.0};
    return session.journal->run(std::make_unique<core::AddAnnotationCommand>(std::vector<core::Annotation>{a}));
}

void keep(const std::string& name, const std::string& bytes)
{
    const QString dir = QStringLiteral(RAWPAGE_WRITTEN_DIR);
    QDir().mkpath(dir);
    QFile file(QDir(dir).filePath(QString::fromStdString(name)));
    REQUIRE(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
    REQUIRE(file.write(bytes.data(), static_cast<qint64>(bytes.size())) == static_cast<qint64>(bytes.size()));
}

// The thread `CopyRunner` posts back to needs an event loop; this suite has no application of its own.
struct Loop {
    int argc = 1;
    char name[16] = "rawpage_tests";
    char* argv[2] = {name, nullptr};
    std::unique_ptr<QCoreApplication> owned;
    Loop()
    {
        if (QCoreApplication::instance() == nullptr) owned = std::make_unique<QCoreApplication>(argc, argv);
    }
};

core::Result<core::CopiedDocument> copyThrough(core::CopyRunner& runner, tests::SaveSession& session, core::CopyRequest request,
                                               bool cancelAtOnce = false)
{
    std::optional<core::Result<core::CopiedDocument>> answer;
    const core::Status started = runner.start(session.handle, session.path, std::move(request), {},
                                              [&answer](core::Result<core::CopiedDocument> done) { answer = std::move(done); });
    if (!started) return started.error();
    if (cancelAtOnce) runner.cancel();
    QElapsedTimer timer;
    timer.start();
    while (!answer && timer.elapsed() < 120000) QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    REQUIRE(answer.has_value());
    REQUIRE_FALSE(runner.isRunning());
    return std::move(*answer);
}

// Every file in `directory`, by name and content -- a recovery journal's bytes.
std::string directoryDigest(const QString& directory)
{
    std::map<QString, std::string> files;
    QDirIterator it(directory, QDir::Files | QDir::Hidden, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const QString path = it.next();
        files[QDir(directory).relativeFilePath(path)] = tests::sha256(tests::readAllBytes(path));
    }
    std::string out;
    for (const auto& [name, digest] : files) out += name.toStdString() + "=" + digest + ";";
    return out;
}

// What the tab is: its file, journal, history and dirty state (A-28).
struct TabState {
    QString path;
    bool dirty = false;
    std::size_t position = 0;
    std::size_t history = 0;
    std::string file;
    std::string journal;

    bool operator==(const TabState&) const = default;
};

TabState stateOf(tests::SaveSession& session, const core::RecoveryJournal& recovery)
{
    return TabState{session.journal->document().id().path, session.journal->isDirty(), session.journal->position(),
                    session.journal->historySize(), tests::sha256(tests::readAllBytes(session.path)),
                    directoryDigest(recovery.directory())};
}

QStringList temporariesIn(const QString& directory)
{
    return QDir(directory).entryList(QStringList{QStringLiteral(".*.rawpage-*.tmp")}, QDir::Files | QDir::Hidden | QDir::System);
}

} // namespace

// ==========================================================================================
// A-24's pipeline half -- every editable corpus file, edited, copied each way
// ==========================================================================================

TEST_CASE("rewriter every editable corpus file, edited, copies each way into a file its verify accepts and holds what the save would write",
          "[rewriter][A-24]")
{
    int files = 0;
    int copies = 0;
    std::vector<std::string> notEditable;
    std::vector<std::string> treeRefusals;
    std::vector<std::string> failures;
    for (const std::string& relative : editableCandidates()) {
        auto session = tests::openCopy(relative);
        if (!session) {
            notEditable.push_back(relative);
            continue;
        }
        INFO(relative);
        if (core::Status edited = editAsA122(*session); !edited) {
            failures.push_back(relative + ": an edit was refused " + keyOf(edited.error()));
            continue;
        }
        const bool complete = session->backend.repairReport(session->handle)->requiresSaveAs();
        auto composed = pdf::ops::RevisionWriter::compose(*session->sink(), complete);
        REQUIRE(composed);
        const std::string whole = bytesOf(composed.value().bytes);
        auto source = session->backend.rewriteSource(session->handle);
        if (!source) {
            failures.push_back(relative + ": no source " + keyOf(source.error()));
            continue;
        }
        ++files;
        for (const Way& way : ways()) {
            // In memory, held to what the writer was given by this suite's own walk ...
            auto made = pdf::ops::DocumentRewriter::make(whole, way.options);
            if (!made) {
                // Linearizing a page tree the first-party walk noted anything about is refused by key (the
                // `Linearizer`'s header): its shape would be a guess. Accepted only where the walk did note something.
                bool damaged = false;
                if (way.options.linearize && QString(made.error().messageKey) == QStringLiteral("error.pdf.pageTreeDamaged")) {
                    auto opened = pdf::cos::openWithRepair(whole);
                    REQUIRE(opened);
                    auto walk = pdf::ops::PageOps::walk(opened.value().table);
                    damaged = walk && !walk.value().notes.empty();
                }
                if (damaged) {
                    treeRefusals.push_back(relative + " " + way.name);
                    continue;
                }
                failures.push_back(relative + " " + way.name + ": " + keyOf(made.error()));
                continue;
            }
            const bool packed = way.options.objectStreams && !made.value().file.packingWithheld;
            for (const std::string& f : tests::copycheck::compare(made.value().prepared, made.value().file.bytes, made.value().file,
                                                                  {way.options.linearize, packed}))
                failures.push_back(relative + " " + way.name + ": " + f);
            // ... and through the source, to a file on disk its own verify read back -- the same bytes.
            const QString path = session->directory.filePath(QStringLiteral("copy-%1.pdf").arg(QLatin1String(way.name)));
            auto written = source.value()->write(way.options, path, {});
            if (!written) {
                failures.push_back(relative + " " + way.name + ": write refused " + keyOf(written.error()));
                continue;
            }
            ++copies;
            const QByteArray onDisk = tests::readAllBytes(path);
            if (bytesOf(onDisk) != made.value().file.bytes) failures.push_back(relative + " " + way.name + ": the file is not the bytes made");
            if (written.value().bytes != onDisk.size() || written.value().pages != session->journal->document().pages().count())
                failures.push_back(relative + " " + way.name + ": the report's size or pages");
            // Named after a source damaged on purpose, as `tst_linearize` names its copies (CI's `--source` rule, I-13).
            const std::string folder = relative.substr(0, relative.rfind('/'));
            keep(folder == "malformed" || folder == "export"
                     ? "copy-edited-" + std::string(way.name) + "-" + folder + "-" + relative.substr(folder.size() + 1)
                     : "copy-edited-" + std::string(way.name) + "-" + std::to_string(files) + ".pdf",
                 bytesOf(onDisk));
        }
        if (!temporariesIn(session->directory.path()).isEmpty()) failures.push_back(relative + ": a temporary file is left");
    }
    std::cout << "rewriter: " << files << " files, " << copies << " copies on disk, " << failures.size() << " failures; not editable:";
    for (const std::string& n : notEditable) std::cout << " " << n;
    std::cout << "; not linearized, the tree damaged:";
    for (const std::string& n : treeRefusals) std::cout << " " << n;
    std::cout << "\n";
    for (const std::string& f : failures) UNSCOPED_INFO(f);
    CHECK(failures.empty());
    CHECK(files > 140);
    CHECK(treeRefusals.size() <= 2);
}

// ==========================================================================================
// A-26 -- a version target is true or is not written, and the report says why
// ==========================================================================================

TEST_CASE("rewriter a version below what the document uses is reported by object and not written",
          "[rewriter][A-26]")
{
    int written = 0;
    int kept = 0;
    std::vector<std::string> failures;
    for (const std::string& relative : editableCandidates()) {
        const QByteArray raw = tests::readAllBytes(tests::corpusFile(relative));
        for (const int version : {14, 15, 16, 17}) {
            auto made = pdf::ops::DocumentRewriter::make(bytesOf(raw), {true, false, false, version});
            if (!made) continue;
            const core::RewriteReport& report = made.value().report;
            int needs = 0;
            for (const core::RewriteEntry& entry : report.entries) {
                if (entry.key != QStringLiteral("rewrite.versionNeeds")) continue;
                ++needs;
                if (entry.object <= 0) failures.push_back(relative + ": a need names no object");
            }
            if (report.versionWritten) {
                ++written;
                if (needs != 0) failures.push_back(relative + ": written with needs listed");
                if (report.header != QStringLiteral("%PDF-%1.%2").arg(version / 10).arg(version % 10))
                    failures.push_back(relative + ": written, header " + report.header.toStdString());
            } else {
                ++kept;
                if (needs == 0) failures.push_back(relative + " " + std::to_string(version) + ": not written, and no need listed");
            }
            const std::string& bytes = made.value().file.bytes;
            if (version == 14 && (bytes.find("/ObjStm") != std::string::npos || bytes.find("/XRef") != std::string::npos))
                failures.push_back(relative + ": a stream of objects or of the table at 1.4");
            if (version == 14) {
                bool withheld = false;
                for (const core::RewriteEntry& entry : report.entries) withheld = withheld || entry.key == QStringLiteral("rewrite.packingWithheld");
                if (!withheld) failures.push_back(relative + ": packing at 1.4 not said to be withheld");
            }
        }
    }
    std::cout << "rewriter versions: " << written << " written, " << kept << " kept the file's own\n";
    for (const std::string& f : failures) UNSCOPED_INFO(f);
    CHECK(failures.empty());
    CHECK(written > 300);
    CHECK(kept > 10);

    // What is named: JPEG 2000 and a soft mask in the image fixture at 1.4, optional content in a layered one at 1.4.
    auto named = [](const std::string& relative, int version) {
        auto made = pdf::ops::DocumentRewriter::make(bytesOf(tests::readAllBytes(tests::corpusFile(relative))), {false, false, false, version});
        REQUIRE(made);
        std::set<std::string> out;
        for (const core::RewriteEntry& entry : made.value().report.entries)
            if (entry.key == QStringLiteral("rewrite.versionNeeds")) out.insert(entry.context.toStdString());
        return out;
    };
    const std::set<std::string> images = named("export/images-every-kind.pdf", 14);
    CHECK(images.count("JPXDecode 1.5") == 1);
    CHECK(images.count("transparency 1.4") == 0);   // 1.4 itself has transparency
    CHECK(named("export/images-every-kind.pdf", 15).count("JPXDecode 1.5") == 0);   // 1.5 has JPEG 2000
}

// ==========================================================================================
// A-28 -- the tab stays where it was
// ==========================================================================================

TEST_CASE("rewriter a copy made each way leaves the tab's file, journal, history and dirty state as they were",
          "[rewriter][A-28]")
{
    Loop loop;
    auto session = tests::openCopy("assembly/refs-every-kind.pdf");
    REQUIRE(session);
    QTemporaryDir root;
    REQUIRE(root.isValid());
    auto recovery = core::RecoveryJournal::open(root.path(), session->path, session->journal->document().id(), &session->durableFiles);
    REQUIRE(recovery->isRecoverable());
    session->journal->setRecorder(recovery.get());
    // Four commands, two undone: two unsaved and two to redo.
    REQUIRE(session->rotate(0));
    REQUIRE(session->rotate(1));
    REQUIRE(session->rotate(2));
    REQUIRE(session->rotate(3));
    REQUIRE(session->journal->undo());
    REQUIRE(session->journal->undo());
    const TabState before = stateOf(*session, *recovery);
    REQUIRE(before.dirty);
    REQUIRE(before.position == 2);
    REQUIRE(before.history == 4);

    core::CopyRunner runner(session->backend, &session->durableFiles);
    for (const Way& way : ways()) {
        INFO(way.name);
        const QString target = session->directory.filePath(QStringLiteral("copy-%1.pdf").arg(QLatin1String(way.name)));
        auto copied = copyThrough(runner, *session, core::CopyRequest{target, {}, way.options});
        REQUIRE(copied);
        CHECK(copied.value().path == target);
        CHECK(QFileInfo::exists(target));
        CHECK(stateOf(*session, *recovery) == before);
        CHECK(session->journal->document().id().path == core::DocumentId::normalizePath(session->path));
    }
    // A copy is of the document as it STANDS: two rotations in it, the two undone not.
    {
        // The bytes held for as long as the table views them (it reads from the buffer it was opened over).
        const std::string together = bytesOf(tests::readAllBytes(session->directory.filePath(QStringLiteral("copy-together.pdf"))));
        auto opened = pdf::cos::openWithRepair(together);
        REQUIRE(opened);
        auto walk = pdf::ops::PageOps::walk(opened.value().table);
        REQUIRE(walk);
        CHECK(walk.value().pages[0].effectiveRotate() == 90);
        CHECK(walk.value().pages[1].effectiveRotate() == 90);
        CHECK(walk.value().pages[2].effectiveRotate() == 0);
    }
    // Every undo and redo afterwards as before.
    REQUIRE(session->journal->redo());
    REQUIRE(session->journal->redo());
    CHECK_FALSE(session->journal->canRedo());
    for (int i = 0; i < 4; ++i) REQUIRE(session->journal->undo());
    CHECK_FALSE(session->journal->canUndo());
    CHECK_FALSE(session->journal->isDirty());

    // Refused by key, nothing written: the document's own file, and a file another tab holds.
    const std::string ownBefore = tests::sha256(tests::readAllBytes(session->path));
    auto own = copyThrough(runner, *session, core::CopyRequest{session->path, {}, {true, false, false, 0}});
    REQUIRE_FALSE(own);
    CHECK(QString(own.error().messageKey) == QStringLiteral("error.rewrite.ownFile"));
    CHECK(tests::sha256(tests::readAllBytes(session->path)) == ownBefore);
    const QString held = session->directory.filePath(QStringLiteral("held-by-another-tab.pdf"));
    REQUIRE(QFile::copy(tests::corpusFile("ordinary/text-letter.pdf"), held));
    const std::string heldBefore = tests::sha256(tests::readAllBytes(held));
    auto other = copyThrough(runner, *session, core::CopyRequest{QDir::toNativeSeparators(held).toUpper(), {held}, {}});
    REQUIRE_FALSE(other);
    CHECK(QString(other.error().messageKey) == QStringLiteral("error.rewrite.targetOpen"));
    CHECK(tests::sha256(tests::readAllBytes(held)) == heldBefore);
    CHECK(temporariesIn(session->directory.path()).isEmpty());
}

// ==========================================================================================
// A-29 -- nothing half-written is left
// ==========================================================================================

TEST_CASE("rewriter a verify that fails, a write the file system refuses and a cancel in each phase leave no file",
          "[rewriter][A-29]")
{
    Loop loop;
    auto session = tests::openCopy("assembly/refs-every-kind.pdf");
    REQUIRE(session);
    REQUIRE(session->rotate(0));
    core::CopyRunner runner(session->backend, &session->durableFiles);
    const QString dir = session->directory.path();
    const QString existing = session->directory.filePath(QStringLiteral("existing.pdf"));
    REQUIRE(QFile::copy(tests::corpusFile("ordinary/text-letter.pdf"), existing));
    const std::string existingBefore = tests::sha256(tests::readAllBytes(existing));

    SECTION("a planted verify failure, over nothing and over a file")
    {
        // Cut from the end: the copy's cross-reference section, which its verify must refuse to open as written.
        pdf::ops::DocumentRewriter::setWriteFaultForTesting([](std::string& bytes) { bytes.resize(bytes.size() - 40); });
        struct Clear { ~Clear() { pdf::ops::DocumentRewriter::setWriteFaultForTesting({}); } } clear;
        const QString absent = session->directory.filePath(QStringLiteral("never.pdf"));
        auto first = copyThrough(runner, *session, core::CopyRequest{absent, {}, {true, true, false, 0}});
        REQUIRE_FALSE(first);
        CHECK(QString(first.error().messageKey) == QStringLiteral("error.rewrite.verifyFailed"));
        CHECK_FALSE(QFileInfo::exists(absent));
        auto second = copyThrough(runner, *session, core::CopyRequest{existing, {}, {false, false, true, 0}});
        REQUIRE_FALSE(second);
        CHECK(QString(second.error().messageKey) == QStringLiteral("error.rewrite.verifyFailed"));
        CHECK(tests::sha256(tests::readAllBytes(existing)) == existingBefore);
    }
    SECTION("a write the file system refuses: no such folder, and a replace refused")
    {
        const QString nowhere = session->directory.filePath(QStringLiteral("no-such-folder/copy.pdf"));
        auto first = copyThrough(runner, *session, core::CopyRequest{nowhere, {}, {}});
        REQUIRE_FALSE(first);
        CHECK(QString(first.error().messageKey) == QStringLiteral("error.rewrite.writeFailed"));
        CHECK_FALSE(QFileInfo::exists(nowhere));
        session->durableFiles.failReplaceTarget = existing;
        auto second = copyThrough(runner, *session, core::CopyRequest{existing, {}, {true, false, false, 0}});
        REQUIRE_FALSE(second);
        CHECK(QString(second.error().messageKey) == QStringLiteral("error.file.inUse"));
        CHECK(tests::sha256(tests::readAllBytes(existing)) == existingBefore);
    }
    SECTION("a cancel in each phase, and one through the runner")
    {
        auto source = session->backend.rewriteSource(session->handle);
        REQUIRE(source);
        for (int phase = 0; phase <= pdf::ops::DocumentRewriter::kSteps; ++phase) {
            INFO("phase " << phase);
            const QString path = session->directory.filePath(QStringLiteral("cancelled.pdf"));
            int asked = 0;
            auto written = source.value()->write({true, true, true, 0}, path, [&](int done, int total) {
                ++asked;
                CHECK(total == pdf::ops::DocumentRewriter::kSteps);
                return done != phase;
            });
            REQUIRE_FALSE(written);
            CHECK(QString(written.error().messageKey) == QStringLiteral("error.rewrite.cancelled"));
            CHECK(asked == phase + 1);
            CHECK_FALSE(QFileInfo::exists(path));
        }
        const QString target = session->directory.filePath(QStringLiteral("cancelled-by-runner.pdf"));
        auto cancelled = copyThrough(runner, *session, core::CopyRequest{target, {}, {}}, true);
        REQUIRE_FALSE(cancelled);
        CHECK(QString(cancelled.error().messageKey) == QStringLiteral("error.rewrite.cancelled"));
        CHECK_FALSE(QFileInfo::exists(target));
        CHECK(tests::sha256(tests::readAllBytes(existing)) == existingBefore);
    }
    CHECK(temporariesIn(dir).isEmpty());
    CHECK(QDir(dir).entryList(QStringList{QStringLiteral("*.tmp")}, QDir::Files | QDir::Hidden).isEmpty());
}

// ==========================================================================================
// Stage 8 T9 -- A-57: THE ESTIMATE IS THE RESULT (D8-17), headless; and A-28's and A-29's bars through the two halves
// ==========================================================================================

namespace {

core::Result<core::CopyEstimate> estimateThrough(core::CopyRunner& runner, tests::SaveSession& session, const core::RewriteOptions& options,
                                                 bool cancelAtOnce = false)
{
    std::optional<core::Result<core::CopyEstimate>> answer;
    const core::Status started =
        runner.estimate(session.handle, options, {}, [&answer](core::Result<core::CopyEstimate> done) { answer = std::move(done); });
    if (!started) return started.error();
    if (cancelAtOnce) runner.cancel();
    QElapsedTimer timer;
    timer.start();
    while (!answer && timer.elapsed() < 120000) QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    REQUIRE(answer.has_value());
    REQUIRE_FALSE(runner.isRunning());
    return std::move(*answer);
}

core::Result<core::CopiedDocument> commitThrough(core::CopyRunner& runner, tests::SaveSession& session, core::CopyRequest request,
                                                 const core::CopyEstimate& estimate, bool cancelAtOnce = false)
{
    std::optional<core::Result<core::CopiedDocument>> answer;
    const core::Status started = runner.commit(session.path, std::move(request), estimate, {},
                                               [&answer](core::Result<core::CopiedDocument> done) { answer = std::move(done); });
    if (!started) return started.error();
    if (cancelAtOnce) runner.cancel();
    QElapsedTimer timer;
    timer.start();
    while (!answer && timer.elapsed() < 120000) QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    REQUIRE(answer.has_value());
    REQUIRE_FALSE(runner.isRunning());
    return std::move(*answer);
}

} // namespace

TEST_CASE("rewriter the estimate is the file a save of it writes, to the byte, under every profile", "[rewriter][A-57]")
{
    Loop loop;
    // Ten files: pictures of every kind, fonts to cut, everything a discard takes, a JBIG2 image (left: no engine here),
    // links and a tree to balance, fields, transparency, metadata, plain text.
    const std::vector<std::string> files{"export/images-every-kind.pdf", "export/fonts-unused.pdf", "export/dead-weight.pdf",
                                         "export/image-jbig2.pdf",       "ordinary/image-dct-rgb.pdf", "assembly/refs-every-kind.pdf",
                                         "export/flatten-fields.pdf",    "export/transparent-page.pdf", "export/meta-agree.pdf",
                                         "ordinary/text-letter.pdf"};
    int compared = 0;
    for (const std::string& relative : files) {
        INFO(relative);
        auto session = tests::openCopy(relative);
        REQUIRE(session);
        REQUIRE(session->rotate(0));   // an unsaved edit: the copy is of the document as it stands
        core::CopyRunner runner(session->backend, &session->durableFiles);
        for (const core::BuiltInProfile builtIn : core::kBuiltInProfiles) {
            const std::string profileName(core::builtInProfileName(builtIn));
            INFO(profileName);
            for (const bool linearize : {false, true}) {
                INFO("linearized " << linearize);
                const core::RewriteOptions options = core::copyOptions(core::builtInProfile(builtIn), core::PdfVersionTarget::Document, linearize);
                auto estimate = estimateThrough(runner, *session, options);
                REQUIRE(estimate);
                const core::BuiltCopy& built = *estimate.value().copy;
                // The figure shown: its size, and where those bytes are -- summing to it (D8-13).
                CHECK(built.report.bytes == static_cast<qint64>(built.bytes.size()));
                CHECK(built.audit.size == built.report.bytes);
                CHECK(built.audit.total() == built.report.bytes);
                CHECK(built.report.linearized == linearize);
                // Nothing written yet.
                CHECK(temporariesIn(session->directory.path()).isEmpty());

                const QString target = session->directory.filePath(QStringLiteral("estimated-%1-%2.pdf")
                                                                       .arg(QString::fromStdString(profileName))
                                                                       .arg(linearize ? 1 : 0));
                auto written = commitThrough(runner, *session, core::CopyRequest{target, {}, options}, estimate.value());
                REQUIRE(written);
                const QByteArray onDisk = tests::readAllBytes(target);
                // TO THE BYTE: the file is the estimate's bytes, not merely its size.
                CHECK(onDisk.size() == built.report.bytes);
                CHECK(written.value().report.bytes == built.report.bytes);
                CHECK(tests::sha256(onDisk) == tests::sha256(QByteArray::fromStdString(built.bytes)));
                // The copy holds the unsaved rotation.
                {
                    const std::string held = bytesOf(onDisk);
                    auto opened = pdf::cos::openWithRepair(held);
                    REQUIRE(opened);
                    CHECK(opened.value().usedOriginalXref);
                    auto walk = pdf::ops::PageOps::walk(opened.value().table);
                    REQUIRE(walk);
                    CHECK(walk.value().pages[0].effectiveRotate() == 90);
                }
                ++compared;
            }
        }
        CHECK(temporariesIn(session->directory.path()).isEmpty());
    }
    CHECK(compared == 60);
    std::cout << "A-57: " << compared << " estimates written, each file its estimate's bytes\n";
}

TEST_CASE("rewriter an estimate is not written for other options, and a cancel of either half leaves nothing",
          "[rewriter][A-57][A-29]")
{
    Loop loop;
    auto session = tests::openCopy("export/images-every-kind.pdf");
    REQUIRE(session);
    core::CopyRunner runner(session->backend, &session->durableFiles);
    const core::RewriteOptions standard = core::copyOptions(core::builtInProfile(core::BuiltInProfile::Standard), core::PdfVersionTarget::Document, false);
    auto estimate = estimateThrough(runner, *session, standard);
    REQUIRE(estimate);

    // AN OPTION CHANGED: the estimate is refused for it, by key, with nothing written -- the window then makes the copy again.
    core::RewriteOptions other = standard;
    other.optimize.images.colour.jpegQuality = 60;
    const QString target = session->directory.filePath(QStringLiteral("stale.pdf"));
    auto stale = commitThrough(runner, *session, core::CopyRequest{target, {}, other}, estimate.value());
    REQUIRE_FALSE(stale);
    CHECK(QString(stale.error().messageKey) == QStringLiteral("error.rewrite.staleEstimate"));
    CHECK_FALSE(QFileInfo::exists(target));
    // ... and refused as `start` refuses: the document's own file, a file another tab holds.
    auto own = commitThrough(runner, *session, core::CopyRequest{session->path, {}, standard}, estimate.value());
    REQUIRE_FALSE(own);
    CHECK(QString(own.error().messageKey) == QStringLiteral("error.rewrite.ownFile"));
    auto held = commitThrough(runner, *session, core::CopyRequest{target, {target}, standard}, estimate.value());
    REQUIRE_FALSE(held);
    CHECK(QString(held.error().messageKey) == QStringLiteral("error.rewrite.targetOpen"));

    // CANCELLED: the estimate, at once -- nothing made; the commit, at once -- no file, no temporary file.
    auto cancelled = estimateThrough(runner, *session, standard, true);
    REQUIRE_FALSE(cancelled);
    CHECK(QString(cancelled.error().messageKey) == QStringLiteral("error.rewrite.cancelled"));
    auto stopped = commitThrough(runner, *session, core::CopyRequest{target, {}, standard}, estimate.value(), true);
    REQUIRE_FALSE(stopped);
    CHECK(QString(stopped.error().messageKey) == QStringLiteral("error.rewrite.cancelled"));
    CHECK_FALSE(QFileInfo::exists(target));
    // Over an existing file, cancelled: the file as it was.
    REQUIRE(QFile::copy(tests::corpusFile("ordinary/text-letter.pdf"), target));
    const std::string before = tests::sha256(tests::readAllBytes(target));
    auto overExisting = commitThrough(runner, *session, core::CopyRequest{target, {}, standard}, estimate.value(), true);
    REQUIRE_FALSE(overExisting);
    CHECK(tests::sha256(tests::readAllBytes(target)) == before);

    // A VERIFY THAT FAILS IN MEMORY: the planted fault, now before the in-memory verify -- refused, nothing made.
    {
        pdf::ops::DocumentRewriter::setWriteFaultForTesting([](std::string& bytes) { bytes.resize(bytes.size() - 40); });
        struct Clear { ~Clear() { pdf::ops::DocumentRewriter::setWriteFaultForTesting({}); } } clear;
        auto faulted = estimateThrough(runner, *session, standard);
        REQUIRE_FALSE(faulted);
        CHECK(QString(faulted.error().messageKey) == QStringLiteral("error.rewrite.verifyFailed"));
    }
    // `put` READS BACK: a file already at its temporary path is refused, never replaced (NewOnly), and is left alone.
    {
        const QString occupied = session->directory.filePath(QStringLiteral("occupied.tmp"));
        REQUIRE(QFile::copy(tests::corpusFile("ordinary/text-letter.pdf"), occupied));
        auto put = estimate.value().source->put(*estimate.value().copy, occupied);
        REQUIRE_FALSE(put);
        CHECK(QString(put.error().messageKey) == QStringLiteral("error.rewrite.writeFailed"));
        CHECK(QFileInfo(occupied).size() == QFileInfo(tests::corpusFile("ordinary/text-letter.pdf")).size());
        QFile::remove(occupied);
    }
    // The same estimate, accepted after all that: still those bytes.
    REQUIRE(QFile::remove(target));
    auto accepted = commitThrough(runner, *session, core::CopyRequest{target, {}, standard}, estimate.value());
    REQUIRE(accepted);
    CHECK(tests::sha256(tests::readAllBytes(target)) == tests::sha256(QByteArray::fromStdString(estimate.value().copy->bytes)));
    CHECK(temporariesIn(session->directory.path()).isEmpty());
}

TEST_CASE("rewriter an estimate and its save leave the tab's file, journal, history and dirty state as they were",
          "[rewriter][A-57][A-28]")
{
    Loop loop;
    auto session = tests::openCopy("assembly/refs-every-kind.pdf");
    REQUIRE(session);
    QTemporaryDir root;
    REQUIRE(root.isValid());
    auto recovery = core::RecoveryJournal::open(root.path(), session->path, session->journal->document().id(), &session->durableFiles);
    session->journal->setRecorder(recovery.get());
    REQUIRE(session->rotate(0));
    REQUIRE(session->rotate(1));
    REQUIRE(session->rotate(2));
    REQUIRE(session->journal->undo());
    const TabState before = stateOf(*session, *recovery);
    core::CopyRunner runner(session->backend, &session->durableFiles);

    // The audit of the source, as saved and as a plain copy, each summing to its size.
    std::optional<core::Result<core::RewriteSource::Audits>> audits;
    REQUIRE(runner.audit(session->handle, [&audits](core::Result<core::RewriteSource::Audits> done) { audits = std::move(done); }));
    while (!audits) QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    REQUIRE(*audits);
    CHECK(audits->value().asSaved.total() == audits->value().asSaved.size);
    CHECK(audits->value().asCopied.total() == audits->value().asCopied.size);
    CHECK(audits->value().asSaved.of(core::SpaceCategory::Superseded) > 0);   // the unsaved update supersedes pages
    CHECK(stateOf(*session, *recovery) == before);

    const core::RewriteOptions options = core::copyOptions(core::builtInProfile(core::BuiltInProfile::Lossless), core::PdfVersionTarget::V17, true);
    auto estimate = estimateThrough(runner, *session, options);
    REQUIRE(estimate);
    CHECK(stateOf(*session, *recovery) == before);
    // The person edits after the estimate: the copy is still of the document as it stood when it was asked for.
    REQUIRE(session->rotate(3));
    const TabState edited = stateOf(*session, *recovery);
    const QString target = session->directory.filePath(QStringLiteral("estimated.pdf"));
    auto written = commitThrough(runner, *session, core::CopyRequest{target, {}, options}, estimate.value());
    REQUIRE(written);
    CHECK(stateOf(*session, *recovery) == edited);
    const std::string held = bytesOf(tests::readAllBytes(target));
    auto opened = pdf::cos::openWithRepair(held);
    REQUIRE(opened);
    auto walk = pdf::ops::PageOps::walk(opened.value().table);
    REQUIRE(walk);
    CHECK(walk.value().pages[0].effectiveRotate() == 90);
    CHECK(walk.value().pages[1].effectiveRotate() == 90);
    CHECK(walk.value().pages[2].effectiveRotate() == 0);   // undone before the estimate
    CHECK(walk.value().pages[3].effectiveRotate() == 0);   // made after it
}

// ==========================================================================================
// A-30's headless half -- signed, repaired, disagreeing
// ==========================================================================================

TEST_CASE("rewriter a signed document is copied with every signature value removed and named, and its permissions with them",
          "[rewriter][A-30]")
{
    for (const char* name : {"signed/approval.pdf", "signed/approval-then-update.pdf", "signed/approval-xrefstream.pdf",
                             "signed/certified-nochanges.pdf"}) {
        INFO(name);
        const std::string bytes = bytesOf(tests::readAllBytes(tests::corpusFile(name)));
        auto opened = pdf::cos::openWithRepair(bytes);
        REQUIRE(opened);
        const int signatures = pdf::ops::SignatureFields::count(opened.value().table);
        REQUIRE(signatures > 0);
        const bool hadPerms = bytes.find("/Perms") != std::string::npos;
        for (const Way& way : ways()) {
            auto made = pdf::ops::DocumentRewriter::make(bytes, way.options);
            REQUIRE(made);
            CHECK(made.value().report.signaturesRemoved == signatures);
            int named = 0;
            bool perms = false;
            for (const core::RewriteEntry& entry : made.value().report.entries) {
                if (entry.key == QStringLiteral("rewrite.signatureRemoved")) {
                    ++named;
                    CHECK(entry.object > 0);
                    CHECK_FALSE(entry.context.isEmpty());
                }
                perms = perms || entry.key == QStringLiteral("rewrite.permsRemoved");
            }
            CHECK(named == signatures);
            CHECK(perms == hadPerms);
            CHECK(pdf::ops::DocumentRewriter::verify(made.value().file.bytes, made.value(), way.options));
            auto copy = pdf::cos::openWithRepair(made.value().file.bytes);
            REQUIRE(copy);
            CHECK(pdf::ops::SignatureFields::count(copy.value().table) == 0);
            CHECK(made.value().file.bytes.find("/ByteRange") == std::string::npos);
            CHECK(made.value().file.bytes.find("/Perms") == std::string::npos);
        }
    }
}

TEST_CASE("rewriter a repaired document is copied from its repaired reading into a file that needs none",
          "[rewriter][A-30]")
{
    int copied = 0;
    std::vector<std::string> refused;
    for (const std::string& relative : editableCandidates()) {
        if (relative.rfind("malformed/", 0) != 0) continue;
        auto session = tests::openCopy(relative);
        if (!session) {
            refused.push_back(relative + " (not editable)");
            continue;
        }
        auto source = session->backend.rewriteSource(session->handle);
        if (!source) {
            refused.push_back(relative + " (" + keyOf(source.error()) + ")");
            continue;
        }
        for (const Way& way : ways()) {
            INFO(relative << " " << way.name);
            const QString path = session->directory.filePath(QStringLiteral("copy-%1.pdf").arg(QLatin1String(way.name)));
            auto written = source.value()->write(way.options, path, {});
            if (!written) {
                refused.push_back(relative + " " + way.name + " (" + keyOf(written.error()) + ")");
                continue;
            }
            const std::string bytes = bytesOf(tests::readAllBytes(path));   // held while the table views it
            auto reopened = pdf::cos::openWithRepair(bytes);
            REQUIRE(reopened);
            CHECK(reopened.value().usedOriginalXref);
            CHECK_FALSE(reopened.value().report.requiresSaveAs());
            ++copied;
        }
    }
    std::cout << "rewriter repaired: " << copied << " copies; refused:";
    for (const std::string& r : refused) std::cout << " " << r;
    std::cout << "\n";
    CHECK(copied > 60);
}

TEST_CASE("rewriter a document whose two readings disagree is not copied", "[rewriter][A-30]")
{
    {
        auto session = tests::openBuilt(QStringLiteral("disagree.pdf"), tests::annotatedDocument(2, [](int, tests::TinyPdf&, int) { return std::string(); }),
                                        [](tests::CosBackend& backend) { backend.plantAnnotationDisagreement(1); });
        REQUIRE(session);
        auto source = session->backend.rewriteSource(session->handle);
        REQUIRE_FALSE(source);
        CHECK(QString(source.error().messageKey) == QStringLiteral("error.rewrite.readingsDisagree"));
    }
    {
        // Its control: the same document, read alike, is copied.
        auto session = tests::openBuilt(QStringLiteral("agree.pdf"), tests::annotatedDocument(2, [](int, tests::TinyPdf&, int) { return std::string(); }));
        REQUIRE(session);
        CHECK(session->backend.rewriteSource(session->handle));
    }
}

// ==========================================================================================
// D8-4 -- what is never packed
// ==========================================================================================

TEST_CASE("rewriter a stream, an object at a later generation and a signature dictionary are never packed",
          "[rewriter][fullwriter.options]")
{
    // Hand-written: object 4 at generation 2, object 5 a signature dictionary, object 6 a plain dictionary.
    std::string body = "%PDF-1.7\n";
    std::vector<std::size_t> at(7, 0);
    auto add = [&](int number, int generation, const std::string& text) {
        at[static_cast<std::size_t>(number)] = body.size();
        body += std::to_string(number) + " " + std::to_string(generation) + " obj\n" + text + "\nendobj\n";
    };
    add(1, 0, "<< /Type /Catalog /Pages 2 0 R /Extra [4 2 R 5 0 R 6 0 R] >>");
    add(2, 0, "<< /Type /Pages /Kids [3 0 R] /Count 1 >>");
    add(3, 0, "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 200 200] >>");
    add(4, 2, "<< /Later true >>");
    add(5, 0, "<< /Type /Sig /Filter /Adobe.PPKLite /ByteRange [0 1 2 3] /Contents <00> >>");
    add(6, 0, "<< /Plain true >>");
    const std::size_t xref = body.size();
    body += "xref\n0 7\n0000000000 65535 f \n";
    for (int n = 1; n <= 6; ++n) {
        char line[24];
        std::snprintf(line, sizeof line, "%010zu %05d n \n", at[static_cast<std::size_t>(n)], n == 4 ? 2 : 0);
        body += line;
    }
    body += "trailer\n<< /Size 7 /Root 1 0 R >>\nstartxref\n" + std::to_string(xref) + "\n%%EOF\n";

    auto opened = pdf::cos::openWithRepair(body);
    REQUIRE(opened);
    auto made = pdf::cos::FullWriter::rewrite(body, opened.value().table, {true, false, 0});
    REQUIRE(made);
    auto copy = pdf::cos::openWithRepair(made.value().bytes);
    REQUIRE(copy);
    auto typeOf = [&](long long number) { return copy.value().table.find(number)->type; };
    CHECK(typeOf(4) == pdf::cos::XrefEntryType::InFile);
    CHECK(copy.value().table.find(4)->field3 == 2);
    CHECK(typeOf(5) == pdf::cos::XrefEntryType::InFile);
    CHECK(typeOf(6) == pdf::cos::XrefEntryType::InObjectStream);
    CHECK(typeOf(2) == pdf::cos::XrefEntryType::InObjectStream);
    CHECK(made.value().packed == 4);   // 1, 2, 3 and 6
    CHECK(tests::copycheck::compare(body, made.value().bytes, made.value(), {false, true}).empty());
}

// ==========================================================================================
// A-31's replay -- fuzz_rewrite's body over the corpus, whole and cut
// ==========================================================================================
// The libFuzzer target runs on Linux only (D2-5); this runs the SAME body (`tests/fuzz/RewriteFuzzBody.h`) here, over
// every corpus file whole, cut at three places, and with one byte in its middle changed -- inputs every reader of ours
// has met, which a fuzzer starts from. What it does not cover: the mutations libFuzzer makes, which are the job's; and
// the target's object bound, which it lifts (`kNoObjectBound`) so the corpus's largest files run here -- A-126 is the bound's.

TEST_CASE("rewriter fuzz_rewrite's body over the corpus whole, cut and damaged breaks no invariant", "[rewriter][A-31]")
{
    namespace fs = std::filesystem;
    int inputs = 0;
    int copies = 0;
    std::vector<std::string> findings;
    for (const auto& entry : fs::recursive_directory_iterator(RAWPAGE_CORPUS_DIR)) {
        if (!entry.is_regular_file() || entry.path().extension() != ".pdf") continue;
        const std::string relative = fs::relative(entry.path(), RAWPAGE_CORPUS_DIR).generic_string();
        const std::string whole = bytesOf(tests::readAllBytes(tests::corpusFile(relative)));
        if (whole.size() > fuzz::kFuzzMaxRewriteInput) continue;
        std::vector<std::pair<std::string, std::string>> variants{{"whole", whole}};
        for (const double cut : {0.25, 0.5, 0.9}) variants.emplace_back("cut", whole.substr(0, static_cast<std::size_t>(whole.size() * cut)));
        std::string damaged = whole;
        damaged[damaged.size() / 2] = static_cast<char>(damaged[damaged.size() / 2] ^ 0x20);
        variants.emplace_back("damaged", damaged);
        for (const auto& [how, bytes] : variants) {
            ++inputs;
            const fuzz::RewriteVerdict verdict =
                fuzz::rewriteFuzzOnce(reinterpret_cast<const std::uint8_t*>(bytes.data()), bytes.size(), fuzz::kNoObjectBound);
            copies += verdict.copies;
            if (!verdict.ok) findings.push_back(relative + " " + how + ": " + verdict.failure);
        }
    }
    std::cout << "fuzz_rewrite replay: " << inputs << " inputs, " << copies << " copies verified, " << findings.size() << " findings\n";
    for (const std::string& f : findings) UNSCOPED_INFO(f);
    CHECK(findings.empty());
    CHECK(copies > 1000);
}

// ==========================================================================================
// A-126 -- fuzz_rewrite's object bound (Stage 8 guide I-18)
// ==========================================================================================
// The first soak of `fuzz_rewrite` (run 47645584252) timed out on a mutation of `annots-900.pdf`, whose 10,824 objects
// took the body 26 s unmutated under the soak's instrumentation: a bound on the input's BYTES bounded nothing, because
// the work is linear in the OBJECTS (`tests/fuzz/RewriteFuzzBody.h`, its TWO BOUNDS). What this does not cover
// (convention 19): the soak's own instrumentation, which only the soak has -- this grades the shipped build's time.

TEST_CASE("rewriter fuzz_rewrite's object bound skips the corpus's densest file and admits only bounded work",
          "[rewriter][S8-A-126][S8-I-18][run-serial]")
{
    const std::string dense = bytesOf(tests::readAllBytes(tests::corpusFile("ordinary/annots-900.pdf")));
    auto run = [](const std::string& bytes, std::size_t bound) {
        return fuzz::rewriteFuzzOnce(reinterpret_cast<const std::uint8_t*>(bytes.data()), bytes.size(), bound);
    };

    SECTION("the soak's seed, whole and repaired, is skipped -- and unbounded it is copied, so the bound is what took it")
    {
        // The soak's input needed a repair, which costs more; a cross-reference offset nothing can use forces one.
        std::string repaired = dense;
        const std::size_t at = repaired.rfind("startxref");
        REQUIRE(at != std::string::npos);
        repaired.replace(at, std::string::npos, "startxref\n1\n%%EOF\n");
        auto opened = pdf::cos::openWithRepair(repaired);
        REQUIRE(opened);
        REQUIRE_FALSE(opened.value().usedOriginalXref);
        REQUIRE(opened.value().table.entries().size() > fuzz::kFuzzMaxRewriteObjects);

        for (const std::string* bytes : {&dense, static_cast<const std::string*>(&repaired)}) {
            const fuzz::RewriteVerdict bounded = run(*bytes, fuzz::kFuzzMaxRewriteObjects);
            CHECK(bounded.ok);
            CHECK(bounded.skipped);
            CHECK(bounded.copies == 0);
        }
        // The control: the same file with the bound lifted, as the replay runs it, makes every way's copy.
        const fuzz::RewriteVerdict unbounded = run(dense, fuzz::kNoObjectBound);
        CHECK(unbounded.ok);
        CHECK_FALSE(unbounded.skipped);
        CHECK(unbounded.copies == fuzz::kRewriteWays);
    }

    SECTION("every corpus file the bound admits runs the body inside its budget, the 900-page text files among them")
    {
        namespace fs = std::filesystem;
        int admitted = 0;
        qint64 slowest = 0;
        std::string slowestFile;
        bool textAdmitted = false;
        for (const auto& entry : fs::recursive_directory_iterator(RAWPAGE_CORPUS_DIR)) {
            if (!entry.is_regular_file() || entry.path().extension() != ".pdf") continue;
            const std::string relative = fs::relative(entry.path(), RAWPAGE_CORPUS_DIR).generic_string();
            const std::string bytes = bytesOf(tests::readAllBytes(tests::corpusFile(relative)));
            QElapsedTimer clock;
            clock.start();
            const fuzz::RewriteVerdict verdict = run(bytes, fuzz::kFuzzMaxRewriteObjects);
            const qint64 ms = clock.elapsed();
            if (verdict.skipped) continue;
            ++admitted;
            // Every way but the conforming one, which its own bound keeps off a file of 1,848 objects (the body's header).
            if (relative == "ordinary/text-900.pdf") textAdmitted = verdict.copies == fuzz::kRewriteWays - 1;
            if (ms > slowest) {
                slowest = ms;
                slowestFile = relative;
            }
        }
        std::cout << "A-126: " << admitted << " corpus files admitted, the slowest " << slowestFile << " at " << slowest << " ms\n";
        CHECK(admitted > 100);
        CHECK(textAdmitted);
        // THE BUDGET IS THE SHIPPED BUILD'S, ON CI'S RUNNER (Stage 8 guide I-22, I-67): 3 s in `x64-release`. The soak
        // runs on a CI runner, and its instrumentation costs about 12 times THIS machine's release build (`annots-900.pdf`, 2.2 s
        // here and 26 s there) -- about 5.4 times CI's own, which runs 2.2 times slower than this machine (`text-900.pdf`
        // through this body after T7's two profile ways: 482 ms here, 1,060 ms in run 48301787466). So 2 s on CI is
        // about 11 s in the soak, inside its 30 s `-timeout`, and 2 s here would be about 24 s -- this machine reads
        // the case leniently, CI's runner closely. `text-900.pdf` measured 123 ms at I-18's fix, with five ways.
        // RE-DERIVED AT 3 s (Stage 8 guide I-67, 2026-12-31, the user's decision): the body on `text-900.pdf` reads
        // 468-722 ms here (482 at I-22), about 1.0-1.6 s on CI's runner by I-22's ratio, and run 52908482558's runner,
        // twice as slow as the two runs before it on the same code, read 2,311 ms. 3 s there is about 16 s in the soak,
        // still inside its 30 s `-timeout`, which is the bound this budget stands for.
        // Unoptimized and under ASan it proves the run ENDS. Since Stage 8 T11 the eighth way, a conforming copy, runs
        // only on inputs of at most `kFuzzMaxConformingObjects`: on `text-900.pdf` it cost about 400 ms here, and the
        // debug build read 11.9 s against its 10 s with it (T11's first full run) -- its own bound, not a looser budget.
#if defined(RAWPAGE_TEST_UNDER_ASAN)
        CHECK(slowest < 30000);
#elif defined(NDEBUG)
        CHECK(slowest < 3000);
#else
        CHECK(slowest < 10000);
#endif
    }
}

// ==========================================================================================
// A-127 -- what makes a copy linearized is a reader's test, not a word (Stage 8 guide I-19)
// ==========================================================================================
// The soak of 2026-12-08 (run 48079555005) inserted the NAME `/Linearized` into a font's `/Encoding`, object 1 of its
// file. The plain copy writes objects in number order, so that font was its first object, and the verify -- which asked
// whether the first object's TEXT held `/Linearized` -- refused a sound copy. A reader takes a file as linearized when its
// first object is a dictionary with a `/Linearized` entry whose `/L` is the file's length (ISO 32000-1 Annex F); the
// verify now asks that. What this does not cover (convention 19): what PDFium or any other reader makes of such a first
// object -- `tests/render/tst_copyengine.cpp` draws the corpus's copies, not these.

namespace {

// Object 1 is a font holding `fontEntries`, so the plain copy writes it first; 2 the catalog, 3 the pages, 4 the page.
std::string documentWithFirstObject(const std::string& fontEntries)
{
    std::string body = "%PDF-1.7\n";
    std::vector<std::size_t> at(5, 0);
    auto add = [&](int number, const std::string& text) {
        at[static_cast<std::size_t>(number)] = body.size();
        body += std::to_string(number) + " 0 obj\n" + text + "\nendobj\n";
    };
    add(1, "<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica " + fontEntries + " >>");
    add(2, "<< /Type /Catalog /Pages 3 0 R >>");
    add(3, "<< /Type /Pages /Kids [4 0 R] /Count 1 >>");
    add(4, "<< /Type /Page /Parent 3 0 R /MediaBox [0 0 200 200] /Resources << /Font << /F1 1 0 R >> >> >>");
    const std::size_t xref = body.size();
    body += "xref\n0 5\n0000000000 65535 f \n";
    for (int n = 1; n <= 4; ++n) {
        char line[24];
        std::snprintf(line, sizeof line, "%010zu 00000 n \n", at[static_cast<std::size_t>(n)]);
        body += line;
    }
    body += "trailer\n<< /Size 5 /Root 2 0 R >>\nstartxref\n" + std::to_string(xref) + "\n%%EOF\n";
    return body;
}

} // namespace

TEST_CASE("rewriter a copy whose first object only mentions Linearized is not taken for a linearized one",
          "[rewriter][S8-A-127][S8-I-19]")
{
    SECTION("the word as a name, a key, a key with a length that is not the file's, and inside a string: every way")
    {
        for (const std::string& entries : {std::string("/Encoding /Linearized"), std::string("/Linearized 1"),
                                           std::string("/Linearized 1 /L 1 /N 1"), std::string("/Note (/Linearized)")}) {
            INFO(entries);
            const std::string bytes = documentWithFirstObject(entries);
            // The plain copy's first object IS the font, or this case proves nothing.
            auto plain = pdf::ops::DocumentRewriter::make(bytes, {});
            REQUIRE(plain);
            const std::string& written = plain.value().file.bytes;
            const std::size_t first = written.find(" obj");
            REQUIRE(first != std::string::npos);
            CHECK(written.substr(written.rfind('\n', first) + 1, first - written.rfind('\n', first) - 1) == "1 0");
            CHECK(written.find("/Linearized", first) < written.find("endobj", first));

            const fuzz::RewriteVerdict verdict =
                fuzz::rewriteFuzzOnce(reinterpret_cast<const std::uint8_t*>(bytes.data()), bytes.size());
            CHECK(verdict.failure.empty());
            CHECK(verdict.ok);
            CHECK(verdict.copies == fuzz::kRewriteWays);
        }
    }
    SECTION("the controls: a linearized copy verified as a plain one, and a plain one as linearized, are refused")
    {
        const std::string bytes = documentWithFirstObject("/Encoding /WinAnsiEncoding");
        const core::RewriteOptions plainWay{};
        const core::RewriteOptions linearizedWay{false, false, true, 0};
        auto linearized = pdf::ops::DocumentRewriter::make(bytes, linearizedWay);
        REQUIRE(linearized);
        REQUIRE(pdf::ops::DocumentRewriter::verify(linearized.value().file.bytes, linearized.value(), linearizedWay));
        auto asPlain = pdf::ops::DocumentRewriter::verify(linearized.value().file.bytes, linearized.value(), plainWay);
        REQUIRE_FALSE(asPlain);
        CHECK(keyOf(asPlain.error()) == "error.rewrite.verifyFailed linearization");

        auto plain = pdf::ops::DocumentRewriter::make(bytes, plainWay);
        REQUIRE(plain);
        REQUIRE(pdf::ops::DocumentRewriter::verify(plain.value().file.bytes, plain.value(), plainWay));
        auto asLinearized = pdf::ops::DocumentRewriter::verify(plain.value().file.bytes, plain.value(), linearizedWay);
        REQUIRE_FALSE(asLinearized);
        CHECK(keyOf(asLinearized.error()) == "error.rewrite.verifyFailed linearization");

        // And a linearized copy whose `/L` no longer states its length -- one byte appended -- is no longer one.
        std::string grown = linearized.value().file.bytes + "\n";
        auto stale = pdf::ops::DocumentRewriter::verify(grown, linearized.value(), linearizedWay);
        REQUIRE_FALSE(stale);
    }
}

// ==========================================================================================
// A-128 -- a dangling reference past /Size, in a copy packed with its numbers kept (Stage 8 guide I-20)
// ==========================================================================================
// Found by `fuzz_rewrite`'s replay at T7, the first way of the body that PACKS WITHOUT RENUMBERING: a file cut short still
// names an object the cut removed, and the object stream the copy added took that number -- `/Size` -- so the dangling
// reference, which every reader resolves as null, named the object stream, and the copy's own verify refused it by
// `reach`. Renumbered copies write a dangling reference `null` (D8-4) and never met it. What it does not cover (convention
// 19): a linearized copy, which is always renumbered.

TEST_CASE("rewriter a packed copy keeping its numbers gives no new object a number a dangling reference names",
          "[rewriter][S8-A-128][S8-I-20]")
{
    namespace fs = std::filesystem;
    int copies = 0;
    int dangling = 0;
    std::vector<std::string> failures;
    for (const auto& entry : fs::recursive_directory_iterator(RAWPAGE_CORPUS_DIR)) {
        if (!entry.is_regular_file() || entry.path().extension() != ".pdf") continue;
        const std::string relative = fs::relative(entry.path(), RAWPAGE_CORPUS_DIR).generic_string();
        const std::string whole = bytesOf(tests::readAllBytes(tests::corpusFile(relative)));
        if (whole.size() > fuzz::kFuzzMaxRewriteInput) continue;
        for (const double cut : {0.5, 0.9, 1.0}) {
            const std::string bytes = whole.substr(0, static_cast<std::size_t>(static_cast<double>(whole.size()) * cut));
            const core::RewriteOptions packed{true, false, false, 0};
            auto made = pdf::ops::DocumentRewriter::make(bytes, packed);
            if (!made) continue;
            if (core::Status verified = pdf::ops::DocumentRewriter::verify(made.value().file.bytes, made.value(), packed); !verified) {
                failures.push_back(relative + " cut " + std::to_string(cut) + ": " + verified.error().context.toStdString());
                continue;
            }
            ++copies;
            // Every number the source names and does not define names nothing in the copy either.
            auto source = pdf::cos::openWithRepair(made.value().prepared);
            auto copy = pdf::cos::openWithRepair(made.value().file.bytes);
            REQUIRE(source);
            REQUIRE(copy);
            for (const long long number : pdf::cos::FullWriter::reachable(source.value().table)) {
                auto fetched = source.value().table.fetch(number);
                if (!fetched) continue;
                std::vector<const pdf::cos::CosObject*> stack{&fetched.value().object};
                while (!stack.empty()) {
                    const pdf::cos::CosObject* value = stack.back();
                    stack.pop_back();
                    if (value->isReference() && !source.value().table.fetch(value->reference().number)) {
                        ++dangling;
                        if (copy.value().table.fetch(value->reference().number))
                            failures.push_back(relative + " cut " + std::to_string(cut) + ": dangling "
                                               + std::to_string(value->reference().number) + " names an object in the copy");
                    }
                    for (const auto& item : value->items()) stack.push_back(&item);
                    for (const auto& kv : value->entries()) stack.push_back(&kv.value);
                }
            }
        }
    }
    std::cout << "A-128: " << copies << " packed copies keeping their numbers, " << dangling << " dangling references, "
              << failures.size() << " failures\n";
    for (const std::string& f : failures) UNSCOPED_INFO(f);
    CHECK(failures.empty());
    CHECK(copies > 250);   // 274 measured 2026-12-09
    CHECK(dangling > 0);   // the case met what it is about
}

// ==========================================================================================
// Stage 8 guide I-23 (A-130) -- a copy of a 200 MB scan peaked at 1.35 GB of live heap (A-60): the snapshot copied the
// open file's buffer, `make` copied it again before any pass, and grew that copy by doubling. This case holds the two
// mechanisms; A-60 (hidden, by hand) holds the bound itself.
// ==========================================================================================

TEST_CASE("rewriter a copy's source shares the open file's buffer and a pass's update makes one buffer of its size",
          "[rewriter][S8-A-130][S8-I-23]")
{
    const QByteArray file = tests::readAllBytes(tests::corpusFile("export/images-every-kind.pdf"));
    REQUIRE(file.size() > 0);
    QByteArray handed = file;   // one buffer, two references
    auto source = pdf::ops::DocumentRewriter::Source::open(std::move(handed));
    REQUIRE(source);
    // SHARED: the source holds a reference to the file's buffer, not a copy of it.
    CHECK_FALSE(file.isDetached());

    const std::string_view view(file.constData(), static_cast<std::size_t>(file.size()));
    const core::RewriteOptions standard = core::copyOptions(core::builtInProfile(core::BuiltInProfile::Standard), core::PdfVersionTarget::Document, false);
    auto made = pdf::ops::DocumentRewriter::make(view, standard);
    REQUIRE(made);
    const std::string& prepared = made.value().prepared;
    // A pass appended: what the writer read is the source and the update, made once at its size -- not a copy grown by
    // doubling (libstdc++'s `reserve` gives exactly what is asked; its growth gives twice the old capacity).
    REQUIRE(prepared.size() > view.size());
    CHECK(prepared.compare(0, view.size(), view) == 0);
    CHECK(prepared.capacity() == prepared.size());
    // No pass: what the writer read is the source, byte for byte.
    auto plain = pdf::ops::DocumentRewriter::make(view, core::RewriteOptions{});
    REQUIRE(plain);
    CHECK(plain.value().prepared == view);
}

// ==========================================================================================
// A-134 -- what a copy says of itself (Stage 8 guide I-35; D8-9 as the user decided it 2026-12-12)
// ==========================================================================================
//
// THROUGH `CopyRunner` and this suite's backend, whose `rewriteSource` composes the stamp as the shipped one does
// (`tests/unit/CosBackend.h`): the shipped backend's half -- `DocumentBackendImpl::rewriteSource` -- is A-135's
// (`tests/render/tst_copyengine.cpp`).

namespace {

struct CopyMetadata {
    core::Metadata metadata;
    bool packet = false;
};

CopyMetadata metadataOf(const std::string& bytes)
{
    auto opened = pdf::cos::openWithRepair(bytes);
    REQUIRE(opened);
    const pdf::ops::MetadataOps::Reading reading = pdf::ops::MetadataOps::read(opened.value().table);
    return {reading.metadata, reading.packetNumber > 0};
}

CopyMetadata metadataOfFile(const QString& path) { return metadataOf(bytesOf(tests::readAllBytes(path))); }

std::optional<QString> xmpOf(const CopyMetadata& m, core::XmpField field) { return m.metadata.xmp.value(field); }

} // namespace

TEST_CASE("rewriter a copy says RawPage made it and is dated only when it holds changes its file does not",
          "[rewriter][A-134][S8-I-35]")
{
    Loop loop;
    const QString producer = core::CopyRunner::defaultProducer();
    CHECK(QRegularExpression(QStringLiteral("^RawPage \\d+\\.\\d+\\.\\d+$")).match(producer).hasMatch());
    const QDateTime when(QDate(2026, 12, 12), QTime(16, 0, 0), QTimeZone(8 * 3600));

    // `meta-disagree.pdf`: an Info dictionary and a packet, which disagree in the title, the author and the date.
    auto session = tests::openCopy("export/meta-disagree.pdf");
    REQUIRE(session);
    const CopyMetadata source = metadataOfFile(session->path);
    REQUIRE(source.packet);
    REQUIRE(source.metadata.producer != producer);
    core::CopyRunner runner(session->backend, &session->durableFiles);
    runner.setClock([when] { return when; });
    const auto copy = [&](const char* name, core::RewriteOptions options = {}) {
        const QString target = session->directory.filePath(QString::fromLatin1(name));
        auto copied = copyThrough(runner, *session, core::CopyRequest{target, {}, options});
        REQUIRE(copied);
        return metadataOfFile(target);
    };
    const auto keepsTheFilesDate = [&source](const CopyMetadata& got) {
        CHECK(got.metadata.modificationDate == source.metadata.modificationDate);
        CHECK(xmpOf(got, core::XmpField::ModifyDate) == xmpOf(source, core::XmpField::ModifyDate));
        CHECK(xmpOf(got, core::XmpField::MetadataDate) == xmpOf(source, core::XmpField::MetadataDate));
    };

    SECTION("unchanged: the producer in both halves, every date and every other field as the file has them")
    {
        const CopyMetadata got = copy("unchanged.pdf", {true, true, true, 0});
        CHECK(got.metadata.producer == producer);
        CHECK(xmpOf(got, core::XmpField::Producer) == std::optional<QString>(producer));
        keepsTheFilesDate(got);
        for (const auto field : {core::Metadata::Field::Title, core::Metadata::Field::Author, core::Metadata::Field::Subject,
                                 core::Metadata::Field::Keywords, core::Metadata::Field::Creator, core::Metadata::Field::Created}) {
            CHECK(got.metadata.info(field) == source.metadata.info(field));
            CHECK(got.metadata.fromXmp(field) == source.metadata.fromXmp(field));
        }
        CHECK(got.metadata.custom == source.metadata.custom);
    }
    SECTION("an edit undone is the file again: not dated")
    {
        REQUIRE(session->rotate(0));
        REQUIRE(session->journal->undo());
        const CopyMetadata got = copy("undone.pdf");
        CHECK(got.metadata.producer == producer);
        keepsTheFilesDate(got);
    }
    SECTION("an unsaved edit: dated in the Info dictionary and both of the packet's dates, the clock's second")
    {
        REQUIRE(session->rotate(0));
        const CopyMetadata got = copy("edited.pdf", {true, true, true, 0});
        CHECK(got.metadata.producer == producer);
        CHECK(xmpOf(got, core::XmpField::Producer) == std::optional<QString>(producer));
        CHECK(got.metadata.modificationDate == core::Metadata::pdfDate(when));
        CHECK(xmpOf(got, core::XmpField::ModifyDate) == std::optional<QString>(core::Metadata::xmpDate(when)));
        CHECK(xmpOf(got, core::XmpField::MetadataDate) == std::optional<QString>(core::Metadata::xmpDate(when)));
        // The tab is untouched by the date: its next compose for the screen carries none.
        CHECK(session->journal->isDirty());
    }
    SECTION("a clock answering an invalid time dates nothing, an edit or not")
    {
        REQUIRE(session->rotate(0));
        runner.setClock([] { return QDateTime(); });
        keepsTheFilesDate(copy("no-clock.pdf"));
    }
    SECTION("an empty producer writes none: the file's own, as written")
    {
        runner.setProducer(QString());
        const CopyMetadata got = copy("no-producer.pdf");
        CHECK(got.metadata.producer == source.metadata.producer);
        CHECK(xmpOf(got, core::XmpField::Producer) == xmpOf(source, core::XmpField::Producer));
    }
    SECTION("a copy that discards the metadata (D8-16) discards the producer with it, and its verify accepts that")
    {
        REQUIRE(session->rotate(0));
        core::RewriteOptions options;
        options.optimize.discard = core::DiscardMetadata;
        const CopyMetadata got = copy("discarded.pdf", options);
        CHECK_FALSE(got.metadata.hasInfo);
        CHECK_FALSE(got.packet);
    }
    SECTION("an estimate is stamped as a copy is")
    {
        REQUIRE(session->rotate(0));
        std::optional<core::Result<core::CopyEstimate>> answer;
        REQUIRE(runner.estimate(session->handle, core::RewriteOptions{true, true, true, 0}, {},
                                [&answer](core::Result<core::CopyEstimate> done) { answer = std::move(done); }));
        QElapsedTimer timer;
        timer.start();
        while (!answer && timer.elapsed() < 120000) QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
        REQUIRE(answer.has_value());
        REQUIRE(*answer);
        const CopyMetadata got = metadataOf(answer->value().copy->bytes);
        CHECK(got.metadata.producer == producer);
        CHECK(got.metadata.modificationDate == core::Metadata::pdfDate(when));
    }
}

TEST_CASE("rewriter a copy of a document with no Info dictionary gains one holding its producer alone",
          "[rewriter][A-134][S8-I-35]")
{
    Loop loop;
    const QString producer = core::CopyRunner::defaultProducer();
    for (const char* relative : {"export/meta-xmp-only.pdf", "minimal.pdf"}) {
        INFO(relative);
        auto session = tests::openCopy(relative);
        REQUIRE(session);
        const CopyMetadata source = metadataOfFile(session->path);
        REQUIRE_FALSE(source.metadata.hasInfo);
        core::CopyRunner runner(session->backend, &session->durableFiles);
        const QString target = session->directory.filePath(QStringLiteral("copy.pdf"));
        auto copied = copyThrough(runner, *session, core::CopyRequest{target, {}, {true, true, false, 0}});
        REQUIRE(copied);
        const CopyMetadata got = metadataOfFile(target);
        CHECK(got.metadata.hasInfo);
        CHECK(got.metadata.producer == producer);
        CHECK(got.metadata.modificationDate.isEmpty());   // unchanged: no date the file did not have
        CHECK(got.metadata.custom.empty());
        CHECK(got.packet == source.packet);
        if (source.packet) CHECK(xmpOf(got, core::XmpField::Producer) == std::optional<QString>(producer));
    }
}
