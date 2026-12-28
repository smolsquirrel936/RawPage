// tst_recoverykill -- TerminateProcess at random instants, then what survived. Stage 3 T9, guide cases A-65's
// child half, A-68 and A-69 (`Stage3-Mutation-Testing-Guide.md` §5.10), decisions D3-4 and D3-11.
//
// The child is `rawpage_killprobe` (tests/platform/killprobe/main.cpp). `QProcess::kill()` is
// `TerminateProcess` on Windows: no destructor, no crash handler, no flush on the way out -- the harsher
// condition, and the one D3-11's claim is written against.
//
// EACH CASE MUST PROVE IT REACHED THE INSTANTS IT CLAIMS (guide rule 4, Stage 2's I-41). The probe reports
// its phase before each step, the harness classifies where every kill landed, and a case whose twenty
// kills never landed in a required window FAILS AS UNMEASURED rather than passing. The windows are held
// open by the probe's test-only phase observers, which sleep; the header of the probe says why.
//
// A RANDOM DELAY IS NOT A RANDOM INSTANT UNLESS THE SLEEP IS OFF THE TICK (`Stage4-ViewingSurface-Testing-Guide.md`
// I-30, A-105). Until 2026-09-27 the harness slept with `QThread::msleep`, which wakes on Windows' 15.6 ms
// tick like the probe's own dwells, so every kill arrived as a dwell ended: 1 kill in 4 reached the
// window before the flush rather than 1 in 2, the floor below tripped by chance (about 0.4 % of runs), and
// a kill almost never reached the inside of a save's replace -- which is why A-69 had never seen a killed
// replace leave NO FILE at the target (I-31, A-106). `sleepOffTheTick` (`killprobe/KillHarness.h`) is the fix for both.
//
// WHAT THIS DOES NOT COVER (convention 19): a power loss -- the OS survives every kill here, so the file
// cache is flushed by Windows whether or not FlushFileBuffers ran; a kill in the OS's own write path; and
// the product's composition (T11's recovery prompt replays through `ui/`). The replay here runs through
// `tests/unit/CosBackend.h`, the first-party reader, as tst_recovery's does.

#include <catch2/catch_test_macros.hpp>

#include "tests/platform/killprobe/AnnotationSteps.h"
#include "tests/platform/killprobe/KillHarness.h"
#include "tests/platform/killprobe/PageSteps.h"
#include "tests/platform/killprobe/Stage8Steps.h"
#include "tests/platform/killprobe/Stage9Steps.h"
#include "core/forms/FieldScript.h"
#include "pdf/ops/RevisionWriter.h"
#include "tests/unit/CosBackend.h"

#include "core/cmd/CommandJournal.h"
#include "core/cmd/RecoveryJournal.h"
#include "core/cmd/commands/PageCommands.h"
#include "core/doc/Document.h"
#include "core/doc/DocumentId.h"
#include "core/doc/SaveCoordinator.h"
#include "platform/win/WinDurableFiles.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QProcess>
#include <QRandomGenerator>
#include <QTemporaryDir>
#include <QThread>

#include <windows.h>

#include <iostream>
#include <map>
#include <set>
#include <string>

using namespace rawpage;

namespace {

constexpr int kRuns = 20;
constexpr int kDwellMs = 15;
// Every fourth run of a case with a floor on its steps times its kill from the probe's progress (`killProbe`'s
// anchor), so five of the twenty are certain to reach the floor and fifteen still land from `ready` alone.
constexpr int kAnchoredEvery = 4;

std::string shaOf(const QString& path)
{
    QFile file(path);
    REQUIRE(file.open(QIODevice::ReadOnly));
    return QCryptographicHash::hash(file.readAll(), QCryptographicHash::Sha256).toHex().toStdString();
}

std::wstring wide(const QString& path)
{
    const QString native = QDir::toNativeSeparators(path);
    return std::wstring(reinterpret_cast<const wchar_t*>(native.utf16()), static_cast<std::size_t>(native.size()));
}

// Starts the probe and waits for its "ready" line. The harness's helpers -- the off-tick sleep (S4 guide I-30), the kill,
// the anchor (S7 guide I-22) -- are `tests/platform/killprobe/KillHarness.h`, shared since 2026-12-14 with the kills of
// Stage 8 guide A-110's composed probe.
std::unique_ptr<QProcess> startProbe(const QStringList& arguments)
{
    return tests::killharness::startProbe(QStringLiteral(RAWPAGE_KILLPROBE_PATH), arguments);
}

using tests::killharness::killProbe;
using tests::killharness::numberAfter;

} // namespace

// ==========================================================================================
// A-68 -- kills during commands: every acknowledged command is recovered
// ==========================================================================================

TEST_CASE("recovery.kill_commands: twenty kills during commands recover every acknowledged command", "[recovery][kill]")
{
    const quint32 seed = QRandomGenerator::global()->generate();
    QRandomGenerator random(seed);
    std::cout << "kill_commands: seed " << seed << std::endl;

    std::map<std::string, int> landed;
    for (int run = 1; run <= kRuns; ++run) {
        INFO("run " << run << " of " << kRuns << ", seed " << seed);
        QTemporaryDir dir;
        REQUIRE(dir.isValid());
        const QString document = dir.filePath(QStringLiteral("doc.pdf"));
        REQUIRE(QFile::copy(QString::fromStdString(RAWPAGE_CORPUS_DIR "/ordinary/text-a4.pdf"), document));
        const QString root = dir.filePath(QStringLiteral("recovery"));

        auto probe = startProbe({QStringLiteral("commands"), document, root, QString::number(kDwellMs)});
        if (run == 1) {
            // A-65's child half, first part: the probe is alive, so its journal is NOT offered.
            CHECK(core::RecoveryJournal::discover(root).empty());
        }
        const QList<QByteArray> lines = killProbe(*probe, 20000 + static_cast<qint64>(random.bounded(380000)));
        REQUIRE_FALSE(lines.isEmpty());

        int acknowledged = 0;
        for (const QByteArray& line : lines)
            acknowledged = std::max(acknowledged, numberAfter(line, "ack"));
        const QByteArray last = lines.last();
        const std::string where = last.startsWith("writing") ? "between apply and the flush"
                                  : last.startsWith("flushing") ? "inside the flush"
                                  : last.startsWith("apply") ? "inside apply"
                                                             : "between commands";
        ++landed[where];

        // The process is gone, so its lock is stale and its journal IS offered (A-65, second part).
        const auto candidates = core::RecoveryJournal::discover(root);
        REQUIRE(candidates.size() == 1);
        CHECK(candidates.front().sourceMatches);

        tests::CosBackend backend;
        auto handle = backend.open(document, nullptr);
        REQUIRE(handle);
        core::Document fresh;
        REQUIRE(fresh.hydrate(backend, handle.value()));
        core::CommandJournal journal(std::move(fresh), backend.mutationSink(handle.value()));
        auto report = core::RecoveryJournal::replay(candidates.front().directory, journal);
        REQUIRE(report);
        INFO("killed " << where << " after ack " << acknowledged << "; replayed " << report.value().stepsApplied
             << (report.value().tornTrailingLine ? " (a torn line reported)" : ""));
        CHECK_FALSE(report.value().stoppedAtStep.has_value());
        CHECK(report.value().stepsApplied >= acknowledged);          // nothing acknowledged is lost
        CHECK(report.value().stepsApplied <= acknowledged + 1);      // and at most the one still inside run()
    }

    std::cout << "kill_commands: where the " << kRuns << " kills landed --";
    for (const auto& [where, count] : landed)
        std::cout << " " << where << ": " << count << ";";
    std::cout << std::endl;
    // UNMEASURED IS A FAILURE: twenty kills that never reached these windows prove nothing about them.
    CHECK(landed["inside the flush"] >= 1);
    CHECK(landed["between apply and the flush"] >= 1);
}

// ==========================================================================================
// A-69 -- kills during saves: the target is never partial
// ==========================================================================================

TEST_CASE("recovery.kill_saves: twenty kills during saves leave the target at a whole revision with its stream", "[recovery][kill]")
{
    const quint32 seed = QRandomGenerator::global()->generate();
    QRandomGenerator random(seed);
    std::cout << "kill_saves: seed " << seed << std::endl;
    const QByteArray zone = "[ZoneTransfer]\r\nZoneId=3\r\n";

    std::map<std::string, int> landed;
    for (int run = 1; run <= kRuns; ++run) {
        INFO("run " << run << " of " << kRuns << ", seed " << seed);
        QTemporaryDir dir;
        REQUIRE(dir.isValid());
        const QString target = dir.filePath(QStringLiteral("approval.pdf"));
        REQUIRE(QFile::copy(QString::fromStdString(RAWPAGE_CORPUS_DIR "/signed/approval.pdf"), target));
        QFile::setPermissions(target, QFileDevice::ReadOwner | QFileDevice::WriteOwner);
        {
            const HANDLE stream = CreateFileW(wide(target + QStringLiteral(":Zone.Identifier")).c_str(), GENERIC_WRITE, 0,
                                              nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
            REQUIRE(stream != INVALID_HANDLE_VALUE);
            DWORD written = 0;
            WriteFile(stream, zone.constData(), static_cast<DWORD>(zone.size()), &written, nullptr);
            CloseHandle(stream);
        }
        const std::string original = shaOf(target);

        auto probe = startProbe({QStringLiteral("saves"), target, QString::number(kDwellMs)});
        const qint64 probePid = probe->processId();
        const QList<QByteArray> lines = killProbe(*probe, 30000 + static_cast<qint64>(random.bounded(570000)));
        REQUIRE_FALSE(lines.isEmpty());

        // The hashes the target may legitimately have: the last acknowledged save's (or the original), and
        // the temporary file that was about to replace it if a replace had begun.
        std::set<std::string> allowed{original};
        int acknowledged = 0;
        for (const QByteArray& line : lines) {
            if (numberAfter(line, "ack") > 0) {
                acknowledged = numberAfter(line, "ack");
                allowed = {line.mid(line.indexOf("sha=") + 4).toStdString()};
            }
        }
        for (const QByteArray& line : lines)
            if (numberAfter(line, "replacing") == acknowledged + 1)
                allowed.insert(line.mid(line.indexOf("sha=") + 4).toStdString());

        const QByteArray last = lines.last();
        const std::string where = last.startsWith("written") ? "between writing the temporary file and the replace"
                                  : last.startsWith("replacing") ? "inside the replace"
                                  : last.startsWith("writing") ? "writing the temporary file"
                                                               : "between saves";
        ++landed[where];

        INFO("killed " << where << " after save " << acknowledged << "; the directory holds: "
             << QDir(dir.path()).entryList(QDir::Files | QDir::Hidden).join(QStringLiteral(", ")).toStdString());
        REQUIRE(QFileInfo::exists(target));                           // a kill never leaves the path empty
        const std::string now = shaOf(target);
        CHECK(allowed.count(now) == 1);                              // a whole revision, never anything else
        std::string streamBytes;
        {
            const HANDLE read = CreateFileW(wide(target + QStringLiteral(":Zone.Identifier")).c_str(), GENERIC_READ,
                                            FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
            REQUIRE(read != INVALID_HANDLE_VALUE);
            char buffer[256];
            DWORD got = 0;
            ReadFile(read, buffer, sizeof buffer, &got, nullptr);
            CloseHandle(read);
            streamBytes.assign(buffer, got);
        }
        CHECK(streamBytes == zone.toStdString());                    // the stream survived every replace

        // A stray temporary file the killed probe left is removed by the next save (A-60).
        tests::CosBackend backend;
        platform::win::WinDurableFiles durableFiles;
        auto handle = backend.open(target, nullptr);
        REQUIRE(handle);
        core::Document document;
        REQUIRE(document.hydrate(backend, handle.value()));
        core::CommandJournal journal(std::move(document), backend.mutationSink(handle.value()));
        REQUIRE(journal.run(std::make_unique<core::RotatePageCommand>(0, 90)));
        core::SaveCoordinator coordinator(backend, &durableFiles);
        auto saved = coordinator.save(journal, target);
        REQUIRE(saved);
        CHECK(saved.value().kind == core::SaveOutcome::Kind::Saved);
        CHECK_FALSE(QFileInfo::exists(core::SaveCoordinator::temporaryPathFor(target, probePid)));
    }

    std::cout << "kill_saves: where the " << kRuns << " kills landed --";
    for (const auto& [where, count] : landed)
        std::cout << " " << where << ": " << count << ";";
    std::cout << std::endl;
    CHECK(landed["between writing the temporary file and the replace"] >= 1);
}

// ==========================================================================================
// Stage 6 guide A-107 -- a killed session recovers its annotations (Stage 6 T15, D6-23)
// ==========================================================================================
//
// The same twenty kills, over the annotation cycle of `killprobe/AnnotationSteps.h` -- an ink, a highlight, a
// move, a delete and a 200 KiB attachment that D6-23 puts in a SIDE FILE -- and the expectation is a SECOND
// RUN of the same steps in this process: the cycle is deterministic, so what step k left in the probe is what
// step k leaves here, compared by `Document::modelHash`, which covers every page's annotation listing and every
// document-level attachment (Stage 6 T3, T11).
//
// WHAT THIS DOES NOT COVER (convention 19): the product's composition -- the replay is `tests::CosBackend`'s, as
// A-68's is, and the product's own offer of a killed journal is `tst_recoveryproduct`'s (Stage 3 guide A-74);
// a session that ENDS CLEANLY offering nothing is the product's close path, and is that file's too.

namespace {

// The model after the first `steps` steps of the cycle, run here on a pristine copy of `corpusRelative`.
struct Expected {
    QByteArray modelHash;
    std::set<QString> names;          // the kill-* annotations listed
    std::set<QString> attachments;    // the document-level attachments' keys
};

Expected expectedAfter(const QString& corpusRelative, int steps, const QString& scratch)
{
    const QString copy = QDir(scratch).filePath(QStringLiteral("expected-%1.pdf").arg(steps));
    QFile::remove(copy);
    REQUIRE(QFile::copy(QString::fromStdString(RAWPAGE_CORPUS_DIR "/") + corpusRelative, copy));
    tests::CosBackend backend;
    auto handle = backend.open(copy, nullptr);
    REQUIRE(handle);
    core::Document document;
    REQUIRE(document.hydrate(backend, handle.value()));
    core::CommandJournal journal(std::move(document), backend.mutationSink(handle.value()));
    for (int k = 1; k <= steps; ++k)
        REQUIRE(journal.run(tests::killsteps::step(k, journal.document())));
    Expected expected;
    expected.modelHash = journal.document().modelHash();
    for (const core::Annotation& a : journal.document().annotations().all())
        if (a.nm.startsWith(QStringLiteral("kill-"))) expected.names.insert(a.nm);
    for (const core::DocumentAttachment& file : journal.document().attachments().files()) expected.attachments.insert(file.key);
    return expected;
}

int payloadSteps(int steps)
{
    int n = 0;
    for (int k = 1; k <= steps; ++k)
        if (tests::killsteps::isPayloadStep(k)) ++n;
    return n;
}

} // namespace

TEST_CASE("recovery.kill_annotations: twenty kills during annotation commands recover every acknowledged one and its payloads",
          "[recovery][kill][A-107]")
{
    const quint32 seed = QRandomGenerator::global()->generate();
    QRandomGenerator random(seed);
    std::cout << "kill_annotations: seed " << seed << std::endl;

    std::map<std::string, int> landed;
    int runsWithPayload = 0;
    int mostSteps = 0;
    for (int run = 1; run <= kRuns; ++run) {
        INFO("run " << run << " of " << kRuns << ", seed " << seed);
        QTemporaryDir dir;
        REQUIRE(dir.isValid());
        const QString document = dir.filePath(QStringLiteral("doc.pdf"));
        REQUIRE(QFile::copy(QString::fromStdString(RAWPAGE_CORPUS_DIR "/ordinary/text-a4.pdf"), document));
        const QString root = dir.filePath(QStringLiteral("recovery"));

        auto probe = startProbe({QStringLiteral("annotations"), document, root, QString::number(kDwellMs)});
        // An anchored run is killed after the first payload's line is WRITTEN (`flushing`), so it replays a side file.
        const QByteArray anchor = run % kAnchoredEvery == 0 ? QByteArray("flushing 5") : QByteArray();
        const QList<QByteArray> lines = killProbe(*probe, 20000 + static_cast<qint64>(random.bounded(380000)), anchor);
        REQUIRE_FALSE(lines.isEmpty());

        int acknowledged = 0;
        for (const QByteArray& line : lines)
            acknowledged = std::max(acknowledged, numberAfter(line, "ack"));
        const QByteArray last = lines.last();
        const std::string where = last.startsWith("writing") ? "between apply and the flush"
                                  : last.startsWith("flushing") ? "inside the flush"
                                  : last.startsWith("apply") ? "inside apply"
                                                             : "between commands";
        ++landed[where];

        const auto candidates = core::RecoveryJournal::discover(root);
        REQUIRE(candidates.size() == 1);
        CHECK(candidates.front().sourceMatches);

        tests::CosBackend backend;
        auto handle = backend.open(document, nullptr);
        REQUIRE(handle);
        core::Document fresh;
        REQUIRE(fresh.hydrate(backend, handle.value()));
        core::CommandJournal journal(std::move(fresh), backend.mutationSink(handle.value()));
        auto report = core::RecoveryJournal::replay(candidates.front().directory, journal);
        REQUIRE(report);
        const int steps = report.value().stepsApplied;
        INFO("killed " << where << " after ack " << acknowledged << "; replayed " << steps
             << (report.value().tornTrailingLine ? " (a torn line reported)" : ""));
        CHECK_FALSE(report.value().stoppedAtStep.has_value());
        CHECK(steps >= acknowledged);          // nothing acknowledged is lost
        CHECK(steps <= acknowledged + 1);      // and at most the one still inside run()
        mostSteps = std::max(mostSteps, steps);

        // THE STORE EQUALS THE JOURNAL'S LAST LINE: the replayed model is the one the same steps make here.
        const Expected expected = expectedAfter(QStringLiteral("ordinary/text-a4.pdf"), steps, dir.path());
        CHECK(journal.document().modelHash().toHex().toStdString() == expected.modelHash.toHex().toStdString());

        // THE SIDE FILES: one per payload replayed -- and one more only when the kill fell between a side file's
        // write and the line that names it, which D6-23 writes in that order.
        const int payloads = payloadSteps(steps);
        const int sides = static_cast<int>(
            QDir(candidates.front().directory).entryList(QStringList{QStringLiteral("*.side")}, QDir::Files).size());
        CHECK(sides >= payloads);
        CHECK(sides <= payloads + 1);
        // And each payload replayed is its bytes, from the side file, byte for byte (compared as SHA-256 --
        // CLAUDE.md's reporter trap on two QByteArrays).
        for (int k = 1; k <= steps; ++k) {
            if (!tests::killsteps::isPayloadStep(k)) continue;
            const auto bytes = backend.attachmentData(handle.value(),
                                                      core::AttachmentRef::ofDocument(QStringLiteral("payload-%1.bin").arg(k)));
            REQUIRE(bytes);
            CHECK(QCryptographicHash::hash(bytes.value(), QCryptographicHash::Sha256).toHex().toStdString()
                  == QCryptographicHash::hash(tests::killsteps::payload(k), QCryptographicHash::Sha256).toHex().toStdString());
        }
        if (payloads > 0) ++runsWithPayload;
    }

    std::cout << "kill_annotations: where the " << kRuns << " kills landed --";
    for (const auto& [where, count] : landed)
        std::cout << " " << where << ": " << count << ";";
    std::cout << " runs replaying a side file: " << runsWithPayload << "; most steps replayed: " << mostSteps << std::endl;
    // UNMEASURED IS A FAILURE, as A-68's: the windows reached, and a large payload among what was recovered.
    CHECK(landed["inside the flush"] >= 1);
    CHECK(landed["between apply and the flush"] >= 1);
    CHECK(runsWithPayload >= 1);
}

// ==========================================================================================
// Stage 7 T2 -- A-28: kills during PAGE commands, replayed against the file as opened (D7-24)
// ==========================================================================================

TEST_CASE("recovery.kill_pages: twenty kills during page commands recover every acknowledged one and the same file",
          "[recovery][kill][pages][S7-A-28]")
{
    // The replayed document is graded twice against the SAME steps run here on a pristine copy: its model (the
    // page tree, every page's label, the annotation listings) by `modelHash`, and the FILE a save would write by
    // the composed update's BYTES -- the page tree, the labels, every reference repaired -- so a replay that put
    // a page in another place, or repaired a reference differently, fails here. That those bytes are RIGHT --
    // every reference landing on the page it named -- is `render.reference_repair`'s, which grades the same
    // commands by what PDFium extracts from the saved pages (Stage 7 guide A-19, A-20).
    const quint32 seed = QRandomGenerator::global()->generate();
    QRandomGenerator random(seed);
    std::cout << "kill_pages: seed " << seed << std::endl;
    const QString fixture = QStringLiteral("assembly/refs-every-kind.pdf");

    std::map<std::string, int> landed;
    int mostSteps = 0;
    for (int run = 1; run <= kRuns; ++run) {
        INFO("run " << run << " of " << kRuns << ", seed " << seed);
        QTemporaryDir dir;
        REQUIRE(dir.isValid());
        const QString document = dir.filePath(QStringLiteral("doc.pdf"));
        REQUIRE(QFile::copy(QString::fromStdString(RAWPAGE_CORPUS_DIR "/") + fixture, document));
        const QString root = dir.filePath(QStringLiteral("recovery"));

        auto probe = startProbe({QStringLiteral("pages"), document, root, QString::number(kDwellMs)});
        // An anchored run is killed after the cycle's last step's line is WRITTEN, so it replays every kind.
        const QByteArray anchor = run % kAnchoredEvery == 0
                                      ? QByteArray("flushing ") + QByteArray::number(tests::killsteps::kPageCycle)
                                      : QByteArray();
        const QList<QByteArray> lines = killProbe(*probe, 20000 + static_cast<qint64>(random.bounded(380000)), anchor);
        REQUIRE_FALSE(lines.isEmpty());
        int acknowledged = 0;
        for (const QByteArray& line : lines)
            acknowledged = std::max(acknowledged, numberAfter(line, "ack"));
        const QByteArray last = lines.last();
        const std::string where = last.startsWith("writing") ? "between apply and the flush"
                                  : last.startsWith("flushing") ? "inside the flush"
                                  : last.startsWith("apply") ? "inside apply"
                                                             : "between commands";
        ++landed[where];

        const auto candidates = core::RecoveryJournal::discover(root);
        REQUIRE(candidates.size() == 1);
        CHECK(candidates.front().sourceMatches);

        tests::CosBackend backend;
        auto handle = backend.open(document, nullptr);
        REQUIRE(handle);
        core::Document fresh;
        REQUIRE(fresh.hydrate(backend, handle.value()));
        core::CommandJournal journal(std::move(fresh), backend.mutationSink(handle.value()));
        auto report = core::RecoveryJournal::replay(candidates.front().directory, journal);
        REQUIRE(report);
        const int steps = report.value().stepsApplied;
        INFO("killed " << where << " after ack " << acknowledged << "; replayed " << steps);
        CHECK_FALSE(report.value().stoppedAtStep.has_value());
        CHECK(steps >= acknowledged);
        CHECK(steps <= acknowledged + 1);
        mostSteps = std::max(mostSteps, steps);

        // The same steps, here, on a pristine copy.
        const QString copy = dir.filePath(QStringLiteral("expected.pdf"));
        REQUIRE(QFile::copy(QString::fromStdString(RAWPAGE_CORPUS_DIR "/") + fixture, copy));
        tests::CosBackend expectedBackend;
        auto expectedHandle = expectedBackend.open(copy, nullptr);
        REQUIRE(expectedHandle);
        core::Document pristine;
        REQUIRE(pristine.hydrate(expectedBackend, expectedHandle.value()));
        core::CommandJournal expected(std::move(pristine), expectedBackend.mutationSink(expectedHandle.value()));
        for (int k = 1; k <= steps; ++k) REQUIRE(expected.run(tests::killsteps::pageStep(k, expected.document())));
        CHECK(journal.document().modelHash().toHex().toStdString() == expected.document().modelHash().toHex().toStdString());

        auto replayed = pdf::ops::RevisionWriter::compose(*backend.sinkFor(handle.value()), false);
        auto planned = pdf::ops::RevisionWriter::compose(*expectedBackend.sinkFor(expectedHandle.value()), false);
        REQUIRE(replayed);
        REQUIRE(planned);
        // As SHA-256 hex: CLAUDE.md's reporter trap on two QByteArrays.
        CHECK(QCryptographicHash::hash(replayed.value().bytes, QCryptographicHash::Sha256).toHex().toStdString()
              == QCryptographicHash::hash(planned.value().bytes, QCryptographicHash::Sha256).toHex().toStdString());
    }

    std::cout << "kill_pages: where the " << kRuns << " kills landed --";
    for (const auto& [where, count] : landed)
        std::cout << " " << where << ": " << count << ";";
    std::cout << " most steps replayed: " << mostSteps << std::endl;
    CHECK(landed["inside the flush"] >= 1);
    CHECK(landed["between apply and the flush"] >= 1);
    CHECK(mostSteps >= tests::killsteps::kPageCycle);   // every kind of page command was among what was recovered
}

// ==========================================================================================
// Stage 7 T6 (S7 guide A-124) -- kills after a Save As that rewrote: the journal names the rewrite, and its replay
// equals the steps run again over the same rewrite
// ==========================================================================================

TEST_CASE("recovery.kill_rewrite: twenty kills after a Save As that rewrote recover every acknowledged page command",
          "[recovery][kill][pages][S7-A-124]")
{
    // The probe runs the page cycle once, Saves As -- a REWRITE, D7-25 -- to `saved.pdf`, and only then says it is
    // ready, so every kill lands after the rewrite. The journal must then name `saved.pdf`, and its replay over that
    // file must equal the same steps run here over the same file: the cycle on a pristine copy and the same Save As
    // make `expected-saved.pdf`, compared BYTE FOR BYTE with the probe's -- the writer is deterministic -- and the
    // steps after the save are then run over THAT FILE, opened fresh, as the replay runs over the probe's. Fresh,
    // because a model carried across a save is not a fresh reading of the file it saved: this backend reads no
    // `/PageLabels`, and a created annotation keeps its `/NM` identity in the session that made it where a reading
    // names it by its object (measured at T6, after an append save as after a rewrite) -- neither is the replay's
    // question.
    //
    // WHAT IT DOES NOT COVER (convention 19): an UNDO after the rewrite of a step from before it. The recovery journal
    // replays such an undo as the command's `revert()` (`RecoveryJournal.h`), and a page delete's revert needs the pages
    // the killed process held; whether that replays is not this case's question.
    const quint32 seed = QRandomGenerator::global()->generate();
    QRandomGenerator random(seed);
    std::cout << "kill_rewrite: seed " << seed << std::endl;
    const QString fixture = QStringLiteral("assembly/refs-every-kind.pdf");

    std::map<std::string, int> landed;
    int mostSteps = 0;
    for (int run = 1; run <= kRuns; ++run) {
        INFO("run " << run << " of " << kRuns << ", seed " << seed);
        QTemporaryDir dir;
        REQUIRE(dir.isValid());
        const QString document = dir.filePath(QStringLiteral("doc.pdf"));
        const QString saved = dir.filePath(QStringLiteral("saved.pdf"));
        REQUIRE(QFile::copy(QString::fromStdString(RAWPAGE_CORPUS_DIR "/") + fixture, document));
        const QString root = dir.filePath(QStringLiteral("recovery"));

        auto probe = startProbe({QStringLiteral("rewrite"), document, root, QString::number(kDwellMs), saved});
        // An anchored run is killed after the SECOND step past the rewrite has its line written (the probe numbers
        // on from the cycle's), so it replays two.
        const QByteArray anchor = run % kAnchoredEvery == 0
                                      ? QByteArray("flushing ") + QByteArray::number(tests::killsteps::kPageCycle + 2)
                                      : QByteArray();
        const QList<QByteArray> lines = killProbe(*probe, 20000 + static_cast<qint64>(random.bounded(380000)), anchor);
        REQUIRE_FALSE(lines.isEmpty());
        int acknowledged = 0;
        for (const QByteArray& line : lines)
            acknowledged = std::max(acknowledged, numberAfter(line, "ack"));
        const QByteArray last = lines.last();
        const std::string where = last.startsWith("writing") ? "between apply and the flush"
                                  : last.startsWith("flushing") ? "inside the flush"
                                  : last.startsWith("apply") ? "inside apply"
                                                             : "between commands";
        ++landed[where];

        const auto candidates = core::RecoveryJournal::discover(root);
        REQUIRE(candidates.size() == 1);
        CHECK(candidates.front().sourceMatches);
        CHECK(core::DocumentId::normalizePath(candidates.front().meta.sourcePath) == core::DocumentId::normalizePath(saved));

        // What this case expects: the cycle and the same Save As, here.
        const QString copy = dir.filePath(QStringLiteral("expected.pdf"));
        const QString expectedSaved = dir.filePath(QStringLiteral("expected-saved.pdf"));
        REQUIRE(QFile::copy(QString::fromStdString(RAWPAGE_CORPUS_DIR "/") + fixture, copy));
        tests::CosBackend expectedBackend;
        auto expectedHandle = expectedBackend.open(copy, nullptr);
        REQUIRE(expectedHandle);
        core::Document pristine;
        REQUIRE(pristine.hydrate(expectedBackend, expectedHandle.value()));
        core::CommandJournal expected(std::move(pristine), expectedBackend.mutationSink(expectedHandle.value()));
        for (int k = 1; k <= tests::killsteps::kPageCycle; ++k) REQUIRE(expected.run(tests::killsteps::pageStep(k, expected.document())));
        platform::win::WinDurableFiles files;
        core::SaveCoordinator coordinator(expectedBackend, &files);
        // AMENDED AT STAGE 8 T5 (D8-9; guide A-36 lists it): the probe's Save As and this one write the same date.
        coordinator.setClock(tests::killsteps::saveClock);
        auto expectedSave = coordinator.saveAs(expected, expectedSaved);
        REQUIRE(expectedSave);
        REQUIRE(expectedSave.value().form == core::SaveForm::Rewrite);
        CHECK(shaOf(saved) == shaOf(expectedSaved));
        tests::CosBackend afterBackend;
        auto afterHandle = afterBackend.open(expectedSaved, nullptr);
        REQUIRE(afterHandle);
        core::Document reread;
        REQUIRE(reread.hydrate(afterBackend, afterHandle.value()));
        core::CommandJournal after(std::move(reread), afterBackend.mutationSink(afterHandle.value()));

        tests::CosBackend backend;
        auto handle = backend.open(saved, nullptr);
        REQUIRE(handle);
        core::Document fresh;
        REQUIRE(fresh.hydrate(backend, handle.value()));
        core::CommandJournal journal(std::move(fresh), backend.mutationSink(handle.value()));
        auto report = core::RecoveryJournal::replay(candidates.front().directory, journal);
        REQUIRE(report);
        const int steps = report.value().stepsApplied;
        INFO("killed " << where << " after ack " << acknowledged << "; replayed " << steps);
        CHECK_FALSE(report.value().stoppedAtStep.has_value());
        const int afterSave = acknowledged >= tests::killsteps::kPageCycle + 1 ? acknowledged - tests::killsteps::kPageCycle : 0;
        CHECK(steps >= afterSave);
        CHECK(steps <= afterSave + 1);
        mostSteps = std::max(mostSteps, steps);

        for (int k = 1; k <= steps; ++k)
            REQUIRE(after.run(tests::killsteps::pageStep(tests::killsteps::kPageCycle + k, after.document())));
        CHECK(journal.document().modelHash().toHex().toStdString() == after.document().modelHash().toHex().toStdString());
        auto replayed = pdf::ops::RevisionWriter::compose(*backend.sinkFor(handle.value()), false);
        auto planned = pdf::ops::RevisionWriter::compose(*afterBackend.sinkFor(afterHandle.value()), false);
        REQUIRE(replayed);
        REQUIRE(planned);
        CHECK(QCryptographicHash::hash(replayed.value().bytes, QCryptographicHash::Sha256).toHex().toStdString()
              == QCryptographicHash::hash(planned.value().bytes, QCryptographicHash::Sha256).toHex().toStdString());
    }

    std::cout << "kill_rewrite: where the " << kRuns << " kills landed --";
    for (const auto& [where, count] : landed)
        std::cout << " " << where << ": " << count << ";";
    std::cout << " most steps replayed after the rewrite: " << mostSteps << std::endl;
    CHECK(landed["inside the flush"] >= 1);
    CHECK(landed["between apply and the flush"] >= 1);
    CHECK(mostSteps >= 2);
}

TEST_CASE("recovery.kill_annotsaves: twenty kills during saves of annotation edits leave the target a whole revision",
          "[recovery][kill][A-107]")
{
    const quint32 seed = QRandomGenerator::global()->generate();
    QRandomGenerator random(seed);
    std::cout << "kill_annotsaves: seed " << seed << std::endl;

    std::map<std::string, int> landed;
    int mostSaves = 0;
    for (int run = 1; run <= kRuns; ++run) {
        INFO("run " << run << " of " << kRuns << ", seed " << seed);
        QTemporaryDir dir;
        REQUIRE(dir.isValid());
        const QString target = dir.filePath(QStringLiteral("doc.pdf"));
        REQUIRE(QFile::copy(QString::fromStdString(RAWPAGE_CORPUS_DIR "/ordinary/text-a4.pdf"), target));
        QFile::setPermissions(target, QFileDevice::ReadOwner | QFileDevice::WriteOwner);
        const std::string original = shaOf(target);

        auto probe = startProbe({QStringLiteral("annotsaves"), target, QString::number(kDwellMs)});
        const QList<QByteArray> lines = killProbe(*probe, 30000 + static_cast<qint64>(random.bounded(570000)));
        REQUIRE_FALSE(lines.isEmpty());

        // Each hash the target may have, with the number of steps that file holds: the last acknowledged save's
        // (or the original's, 0), and the temporary file about to replace it if a replace had begun.
        std::map<std::string, int> allowed{{original, 0}};
        int acknowledged = 0;
        for (const QByteArray& line : lines) {
            if (numberAfter(line, "ack") > 0) {
                acknowledged = numberAfter(line, "ack");
                allowed = {{line.mid(line.indexOf("sha=") + 4).toStdString(), acknowledged}};
            }
        }
        for (const QByteArray& line : lines)
            if (numberAfter(line, "replacing") == acknowledged + 1)
                allowed.emplace(line.mid(line.indexOf("sha=") + 4).toStdString(), acknowledged + 1);
        mostSaves = std::max(mostSaves, acknowledged);

        const QByteArray last = lines.last();
        const std::string where = last.startsWith("written") ? "between writing the temporary file and the replace"
                                  : last.startsWith("replacing") ? "inside the replace"
                                  : last.startsWith("writing") ? "writing the temporary file"
                                                               : "between saves";
        ++landed[where];

        INFO("killed " << where << " after save " << acknowledged);
        REQUIRE(QFileInfo::exists(target));                        // a kill never leaves the path empty
        const auto found = allowed.find(shaOf(target));
        REQUIRE(found != allowed.end());                           // a whole revision, never anything else

        // AND THAT REVISION READS BACK as the steps it holds: every kill-* annotation and attachment the same
        // steps leave here, by name, through the first-party reader.
        tests::CosBackend backend;
        auto handle = backend.open(target, nullptr);
        REQUIRE(handle);
        core::Document reopened;
        REQUIRE(reopened.hydrate(backend, handle.value()));
        const Expected expected = expectedAfter(QStringLiteral("ordinary/text-a4.pdf"), found->second, dir.path());
        std::set<QString> names;
        for (const core::Annotation& a : reopened.annotations().all())
            if (a.nm.startsWith(QStringLiteral("kill-"))) names.insert(a.nm);
        std::set<QString> attachments;
        for (const core::DocumentAttachment& file : reopened.attachments().files()) attachments.insert(file.key);
        CHECK(names == expected.names);
        CHECK(attachments == expected.attachments);
    }

    std::cout << "kill_annotsaves: where the " << kRuns << " kills landed --";
    for (const auto& [where, count] : landed)
        std::cout << " " << where << ": " << count << ";";
    std::cout << " most saves acknowledged: " << mostSaves << std::endl;
    CHECK(landed["between writing the temporary file and the replace"] >= 1);
}

// ==========================================================================================
// Stage 8 guide A-110 -- kills during Stage 8's two commands: a metadata edit and a flatten, recovered and the same file
// ==========================================================================================

TEST_CASE("recovery.kill_stage8: twenty kills during metadata edits and flattens recover every acknowledged one and the same file",
          "[recovery][kill][S8-A-110]")
{
    // `rawpage_killprobe stage8`: `Stage8Steps.h`'s cycle -- EditMetadata, a highlight, FlattenContent of its page -- graded
    // as A-28's page cycle is: the replayed MODEL by `modelHash` and the FILE a save would write by the composed update's
    // BYTES (the Info dictionary and packet, the baked page content, the listing without the highlight), each against the
    // same steps run here on a pristine copy. WHAT IT DOES NOT COVER (convention 19): that the baked page DRAWS as the
    // highlight did -- `render.flatten`'s (A-40); and the product's composition, which `ui.composition.recovery.kill_work`
    // (`tests/composition/tst_workkill.cpp`) kills while a copy, an export or a print runs.
    const quint32 seed = QRandomGenerator::global()->generate();
    QRandomGenerator random(seed);
    std::cout << "kill_stage8: seed " << seed << std::endl;
    const QString fixture = QStringLiteral("ordinary/text-a4.pdf");

    std::map<std::string, int> landed;
    std::map<int, int> lastKind;   // the kind of the last step replayed, (steps - 1) % 3, over the runs
    int mostSteps = 0;
    for (int run = 1; run <= kRuns; ++run) {
        INFO("run " << run << " of " << kRuns << ", seed " << seed);
        QTemporaryDir dir;
        REQUIRE(dir.isValid());
        const QString document = dir.filePath(QStringLiteral("doc.pdf"));
        REQUIRE(QFile::copy(QString::fromStdString(RAWPAGE_CORPUS_DIR "/") + fixture, document));
        const QString root = dir.filePath(QStringLiteral("recovery"));
        const std::string original = shaOf(document);

        auto probe = startProbe({QStringLiteral("stage8"), document, root, QString::number(kDwellMs)});
        // An anchored run is killed after the first flatten's line is WRITTEN, so it replays both commands.
        const QByteArray anchor = run % kAnchoredEvery == 0
                                      ? QByteArray("flushing ") + QByteArray::number(tests::killsteps::kStage8Cycle)
                                      : QByteArray();
        const QList<QByteArray> lines = killProbe(*probe, 20000 + static_cast<qint64>(random.bounded(380000)), anchor);
        REQUIRE_FALSE(lines.isEmpty());
        int acknowledged = 0;
        for (const QByteArray& line : lines)
            acknowledged = std::max(acknowledged, numberAfter(line, "ack"));
        const QByteArray last = lines.last();
        const std::string where = last.startsWith("writing") ? "between apply and the flush"
                                  : last.startsWith("flushing") ? "inside the flush"
                                  : last.startsWith("apply") ? "inside apply"
                                                             : "between commands";
        ++landed[where];
        CHECK(shaOf(document) == original);   // a command never writes the file

        const auto candidates = core::RecoveryJournal::discover(root);
        REQUIRE(candidates.size() == 1);
        CHECK(candidates.front().sourceMatches);

        tests::CosBackend backend;
        auto handle = backend.open(document, nullptr);
        REQUIRE(handle);
        core::Document fresh;
        REQUIRE(fresh.hydrate(backend, handle.value()));
        core::CommandJournal journal(std::move(fresh), backend.mutationSink(handle.value()));
        auto report = core::RecoveryJournal::replay(candidates.front().directory, journal);
        REQUIRE(report);
        const int steps = report.value().stepsApplied;
        INFO("killed " << where << " after ack " << acknowledged << "; replayed " << steps);
        CHECK_FALSE(report.value().stoppedAtStep.has_value());
        CHECK(steps >= acknowledged);
        CHECK(steps <= acknowledged + 1);
        mostSteps = std::max(mostSteps, steps);
        if (steps > 0) ++lastKind[(steps - 1) % tests::killsteps::kStage8Cycle];

        // The same steps, here, on a pristine copy.
        const QString copy = dir.filePath(QStringLiteral("expected.pdf"));
        REQUIRE(QFile::copy(QString::fromStdString(RAWPAGE_CORPUS_DIR "/") + fixture, copy));
        tests::CosBackend expectedBackend;
        auto expectedHandle = expectedBackend.open(copy, nullptr);
        REQUIRE(expectedHandle);
        core::Document pristine;
        REQUIRE(pristine.hydrate(expectedBackend, expectedHandle.value()));
        core::CommandJournal expected(std::move(pristine), expectedBackend.mutationSink(expectedHandle.value()));
        for (int k = 1; k <= steps; ++k) REQUIRE(expected.run(tests::killsteps::stage8Step(k, expected.document())));
        CHECK(journal.document().modelHash().toHex().toStdString() == expected.document().modelHash().toHex().toStdString());

        auto replayed = pdf::ops::RevisionWriter::compose(*backend.sinkFor(handle.value()), false);
        auto planned = pdf::ops::RevisionWriter::compose(*expectedBackend.sinkFor(expectedHandle.value()), false);
        REQUIRE(replayed);
        REQUIRE(planned);
        // As SHA-256 hex: CLAUDE.md's reporter trap on two QByteArrays.
        CHECK(QCryptographicHash::hash(replayed.value().bytes, QCryptographicHash::Sha256).toHex().toStdString()
              == QCryptographicHash::hash(planned.value().bytes, QCryptographicHash::Sha256).toHex().toStdString());
    }

    std::cout << "kill_stage8: where the " << kRuns << " kills landed --";
    for (const auto& [where, count] : landed)
        std::cout << " " << where << ": " << count << ";";
    std::cout << " last step replayed a metadata edit " << lastKind[0] << ", a highlight " << lastKind[1] << ", a flatten "
              << lastKind[2] << " time(s); most steps replayed: " << mostSteps << std::endl;
    // UNMEASURED IS A FAILURE, as A-68's: the windows reached, and both commands among what was recovered.
    CHECK(landed["inside the flush"] >= 1);
    CHECK(landed["between apply and the flush"] >= 1);
    CHECK(mostSteps >= tests::killsteps::kStage8Cycle);
}

TEST_CASE("recovery.kill_stage9: twenty kills during form fills recover every acknowledged value and never run a script",
          "[recovery][kill][S9-A-30]")
{
    // `rawpage_killprobe stage9`: `Stage9Steps.h`'s cycle over `forms/invoice.pdf` -- one field, five at once, a field with
    // a display text -- graded as A-110's is: the replayed MODEL by `modelHash` (every value and display text) and the FILE
    // a save would write by the composed update's BYTES, each against the same steps run here on a pristine copy. And
    // NO SCRIPT RUNS during a replay: `FieldScript::runsStarted()` in this process is where it was before the replay.
    // WHAT IT DOES NOT COVER (convention 19): there is no script host before Stage 9 T7 and no cascade before T8, so the
    // counter holding still is, at T5, true by construction -- its plant (a replay that runs a script) is what shows it
    // can turn red; the invoice's tax script reading the clock is T8's to replay against.
    const quint32 seed = QRandomGenerator::global()->generate();
    QRandomGenerator random(seed);
    std::cout << "kill_stage9: seed " << seed << std::endl;
    const QString fixture = QString::fromLatin1(tests::killsteps::kStage9Fixture);

    std::map<std::string, int> landed;
    std::map<int, int> lastKind;
    int mostSteps = 0;
    for (int run = 1; run <= kRuns; ++run) {
        INFO("run " << run << " of " << kRuns << ", seed " << seed);
        QTemporaryDir dir;
        REQUIRE(dir.isValid());
        const QString document = dir.filePath(QStringLiteral("doc.pdf"));
        REQUIRE(QFile::copy(QString::fromStdString(RAWPAGE_CORPUS_DIR "/") + fixture, document));
        const QString root = dir.filePath(QStringLiteral("recovery"));
        const std::string original = shaOf(document);

        auto probe = startProbe({QStringLiteral("stage9"), document, root, QString::number(kDwellMs)});
        const QByteArray anchor = run % kAnchoredEvery == 0
                                      ? QByteArray("flushing ") + QByteArray::number(tests::killsteps::kStage9Cycle)
                                      : QByteArray();
        const QList<QByteArray> lines = killProbe(*probe, 20000 + static_cast<qint64>(random.bounded(380000)), anchor);
        REQUIRE_FALSE(lines.isEmpty());
        int acknowledged = 0;
        for (const QByteArray& line : lines)
            acknowledged = std::max(acknowledged, numberAfter(line, "ack"));
        const QByteArray last = lines.last();
        const std::string where = last.startsWith("writing") ? "between apply and the flush"
                                  : last.startsWith("flushing") ? "inside the flush"
                                  : last.startsWith("apply") ? "inside apply"
                                                             : "between commands";
        ++landed[where];
        CHECK(shaOf(document) == original);   // a fill never writes the file

        const auto candidates = core::RecoveryJournal::discover(root);
        REQUIRE(candidates.size() == 1);
        CHECK(candidates.front().sourceMatches);

        tests::CosBackend backend;
        auto handle = backend.open(document, nullptr);
        REQUIRE(handle);
        core::Document fresh;
        REQUIRE(fresh.hydrate(backend, handle.value()));
        core::CommandJournal journal(std::move(fresh), backend.mutationSink(handle.value()));
        const std::uint64_t scriptsBefore = core::forms::FieldScript::runsStarted();
        auto report = core::RecoveryJournal::replay(candidates.front().directory, journal);
        REQUIRE(report);
        CHECK(core::forms::FieldScript::runsStarted() == scriptsBefore);   // A-30: values replayed, never scripts
        const int steps = report.value().stepsApplied;
        INFO("killed " << where << " after ack " << acknowledged << "; replayed " << steps);
        CHECK_FALSE(report.value().stoppedAtStep.has_value());
        CHECK(steps >= acknowledged);
        CHECK(steps <= acknowledged + 1);
        mostSteps = std::max(mostSteps, steps);
        if (steps > 0) ++lastKind[(steps - 1) % tests::killsteps::kStage9Cycle];

        const QString copy = dir.filePath(QStringLiteral("expected.pdf"));
        REQUIRE(QFile::copy(QString::fromStdString(RAWPAGE_CORPUS_DIR "/") + fixture, copy));
        tests::CosBackend expectedBackend;
        auto expectedHandle = expectedBackend.open(copy, nullptr);
        REQUIRE(expectedHandle);
        core::Document pristine;
        REQUIRE(pristine.hydrate(expectedBackend, expectedHandle.value()));
        core::CommandJournal expected(std::move(pristine), expectedBackend.mutationSink(expectedHandle.value()));
        for (int k = 1; k <= steps; ++k) {
            auto step = tests::killsteps::stage9Step(k, expected.document());
            REQUIRE(step);
            REQUIRE(expected.run(std::move(step)));
        }
        CHECK(journal.document().modelHash().toHex().toStdString() == expected.document().modelHash().toHex().toStdString());

        auto replayed = pdf::ops::RevisionWriter::compose(*backend.sinkFor(handle.value()), false);
        auto planned = pdf::ops::RevisionWriter::compose(*expectedBackend.sinkFor(expectedHandle.value()), false);
        REQUIRE(replayed);
        REQUIRE(planned);
        CHECK(QCryptographicHash::hash(replayed.value().bytes, QCryptographicHash::Sha256).toHex().toStdString()
              == QCryptographicHash::hash(planned.value().bytes, QCryptographicHash::Sha256).toHex().toStdString());
    }

    std::cout << "kill_stage9: where the " << kRuns << " kills landed --";
    for (const auto& [where, count] : landed)
        std::cout << " " << where << ": " << count << ";";
    std::cout << " last step replayed one field " << lastKind[0] << ", five fields " << lastKind[1] << ", a display text "
              << lastKind[2] << " time(s); most steps replayed: " << mostSteps << std::endl;
    CHECK(landed["inside the flush"] >= 1);
    CHECK(landed["between apply and the flush"] >= 1);
    CHECK(mostSteps >= tests::killsteps::kStage9Cycle);
}
