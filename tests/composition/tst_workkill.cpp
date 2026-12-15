// tst_workkill -- TerminateProcess while a copy, an export or a print runs, through the PRODUCT'S composition. Stage 8 guide
// case A-110 (`Stage8-SaveExport-Testing-Guide.md` §5.22), built 2026-12-14 on the user's answer to T13's first question;
// its other half, Stage 8's two commands in the kill rotation, is `tests/platform/tst_recoverykill.cpp`'s `kill_stage8`.
//
// The child is `rawpage_workprobe` (`tests/composition/workprobe/main.cpp`): `app::CompositionRoot` and a `ui::MainWindow`
// with the real engine, one UNSAVED page turn journalled, then *Reduce Size*, the picture export or *Print* over and over.
// Each run of a case is killed at a random instant from the probe's first `start` line -- off the timer tick
// (`killprobe/KillHarness.h`, S4 guide I-30) -- within one and a half times what the reference run took, and then:
//   * THE SOURCE FILE is byte for byte what was copied in -- no copy, export or print writes it;
//   * THE JOURNAL is offered (the process is gone) and replays the one unsaved turn, and the model is the one that turn
//     makes on a fresh reading of the file -- work that is not a command leaves the journal as it was;
//   * NO HALF A FILE UNDER A FINAL NAME: a copy under its name is WHOLE BY ITS OWN STRUCTURE -- within 64 bytes of the
//     reference copy's length, ending in `%%EOF`, its `startxref` naming an object or an `xref` inside it -- and READ
//     BACK through our reader to the reference copy's model (`Document::modelHash`, which leaves the dates out). NOT ITS
//     BYTES: a copy of an unsaved document is dated (D8-9), and *Standard* packs the date into a Flate-compressed object
//     stream, whose length moves with the date's digits -- 2,695 … 2,700 bytes over an hour of seconds (Stage 8 guide
//     I-39, the debug suite's red of 2026-12-14) -- and whose every byte after a changed digit can change: a whole copy of
//     the reference's length read 4,639 bytes apart from it (I-41, the release suite's red of 2026-12-15). A picture under its name is the reference picture of that name byte for byte. A part file -- a copy's
//     `.<name>.rawpage-<pid>.tmp`, a picture's `<name>.rawpage-part` -- may be left behind by a kill, and is counted.
// EACH CASE MUST PROVE IT REACHED THE INSTANTS IT CLAIMS (A-68's rule): a kill while a run was going, and, for a copy and
// an export, a kill that left that run's output not yet under its name -- and, for a copy, a kill INSIDE THE WRITE: the
// probe holds its copy's file open and empty for 40 ms, and every third run is killed there. Without that hold a copy
// written in place, planted, passed: its bytes go in one call (the probe's header).
//
// WHAT IT DOES NOT COVER (convention 19). A PRINT'S OUTPUT: the probe prints into a PDF (`PrintDialog::Choice::outputFile`,
// a case's way, never offered), which Qt's PDF engine writes in place, so a print killed half-way leaves half a PDF under
// its name -- in the product the job is the spooler's, and what a spooler does with a job whose `EndDoc` never came is the
// spooler's, which no case reaches (P-3). A print is graded on the source and the journal alone. And a power loss: Windows
// survives every kill here, as in `tst_recoverykill`.

#include <catch2/catch_test_macros.hpp>

#include "tests/platform/killprobe/KillHarness.h"
#include "tests/unit/CosBackend.h"

#include "core/cmd/CommandJournal.h"
#include "core/cmd/RecoveryJournal.h"
#include "core/cmd/commands/PageCommands.h"
#include "core/doc/Document.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QTemporaryDir>

#include <cstdlib>
#include <iostream>
#include <map>
#include <string>

using namespace rawpage;
using tests::killharness::killProbe;
using tests::killharness::numberAfter;

namespace {

constexpr int kRuns = 12;
constexpr int kAnchoredEvery = 3;     // every third copy run is killed inside the write's hold
constexpr int kMostBytesApart = 64;   // a copy of an unsaved document against another: its LENGTH, which the date compressed
                                      // moves (the header) -- 5 bytes measured

QByteArray bytesOf(const QString& path)
{
    QFile file(path);
    REQUIRE(file.open(QIODevice::ReadOnly));
    return file.readAll();
}

// A string, not a QByteArray: a failed CHECK on two QByteArrays crashes the reporter (Stage 3 guide I-09).
std::string shaOf(const QByteArray& bytes)
{
    return QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex().toStdString();
}

// The journal the killed probe left: offered, and replaying the one unsaved turn onto a fresh reading of `document`.
void checkJournal(const QString& root, const QString& document)
{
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
    CHECK_FALSE(report.value().stoppedAtStep.has_value());
    CHECK(report.value().stepsApplied == 1);

    tests::CosBackend expectedBackend;
    auto expectedHandle = expectedBackend.open(document, nullptr);
    REQUIRE(expectedHandle);
    core::Document pristine;
    REQUIRE(pristine.hydrate(expectedBackend, expectedHandle.value()));
    core::CommandJournal expected(std::move(pristine), expectedBackend.mutationSink(expectedHandle.value()));
    REQUIRE(expected.run(std::make_unique<core::RotatePageCommand>(0, 90)));
    CHECK(journal.document().modelHash().toHex().toStdString() == expected.document().modelHash().toHex().toStdString());
}

// A copy read back through our own reader: the model it hydrates to, as hex -- empty if it does not open or hydrate.
std::string modelHashOf(const QString& path)
{
    tests::CosBackend backend;
    auto handle = backend.open(path, nullptr);
    if (!handle) return {};
    core::Document document;
    if (!document.hydrate(backend, handle.value())) return {};
    return document.modelHash().toHex().toStdString();
}

struct Tally {
    std::map<std::string, int> landed;   // where each kill fell
    int unfinishedLeftOut = 0;           // kills that left the run they stopped with no output, or less of it, under its name
    int partsLeft = 0;                   // part files left behind
};

// A copy's run: each file under `copy-<k>.pdf` is whole; a part file is counted; nothing else is there.
void checkCopies(const QDir& probe, int started, int done, Tally& tally)
{
    const QByteArray reference = bytesOf(probe.filePath(QStringLiteral("ref/copy-0.pdf")));
    const std::string referenceModel = modelHashOf(probe.filePath(QStringLiteral("ref/copy-0.pdf")));
    REQUIRE_FALSE(referenceModel.empty());   // the reference itself reads back
    const QDir out(probe.filePath(QStringLiteral("out")));
    const QRegularExpression finalName(QStringLiteral("^copy-(\\d+)\\.pdf$"));
    const QRegularExpression partName(QStringLiteral("^\\.copy-\\d+\\.pdf\\.rawpage-\\d+\\.tmp$"));
    int finals = 0;
    bool startedLeftOut = true;
    for (const QString& name : out.entryList(QDir::Files | QDir::Hidden | QDir::System)) {
        INFO(name.toStdString());
        if (partName.match(name).hasMatch()) {
            ++tally.partsLeft;
            continue;
        }
        const QRegularExpressionMatch match = finalName.match(name);
        REQUIRE(match.hasMatch());   // nothing but copies and their part files
        const int k = match.captured(1).toInt();
        CHECK(k <= started);
        if (k == started) startedLeftOut = false;
        ++finals;
        const QByteArray bytes = bytesOf(out.filePath(name));
        INFO(bytes.size() << " bytes, the reference " << reference.size());
        REQUIRE(std::abs(bytes.size() - reference.size()) <= kMostBytesApart);
        CHECK(bytes.right(16).contains("%%EOF"));
        // Its own cross-reference: what `startxref` names is in THIS file and begins an object or a table -- a file cut
        // short has no trailer of its own to name it.
        const qsizetype mark = bytes.lastIndexOf("startxref");
        REQUIRE(mark >= 0);
        bool parsed = false;
        const qsizetype at = bytes.mid(mark + 9, 24).trimmed().split('\n').front().trimmed().toLongLong(&parsed);
        REQUIRE(parsed);
        REQUIRE(at >= 0);
        REQUIRE(at < mark);
        CHECK(QRegularExpression(QStringLiteral("^(xref|\\d+ \\d+ obj)")).match(QString::fromLatin1(bytes.mid(at, 32))).hasMatch());
        // READ BACK, AS A DOCUMENT: the copy opens through our reader and holds the reference copy's model -- pages, labels,
        // annotations, metadata but its dates (`Document::modelHash`). Until Stage 8 guide I-41 a copy the reference's LENGTH
        // was held to 64 bytes apart from it, and the date sits in a Flate-compressed object stream: a date differing in an
        // earlier digit changed every compressed byte after it, and a whole copy read 4,639 bytes apart.
        CHECK(modelHashOf(out.filePath(name)) == referenceModel);
    }
    CHECK(finals >= done);           // every copy the probe said was done is there
    CHECK(finals <= done + 1);       // and at most the one it was killed after renaming
    if (started > done && startedLeftOut) ++tally.unfinishedLeftOut;
}

// An export's run: each picture under its name in `out/<k>` is the reference picture of that name.
void checkPictures(const QDir& probe, int started, int done, Tally& tally)
{
    const QDir reference(probe.filePath(QStringLiteral("ref/0")));
    std::map<QString, std::string> expected;
    for (const QString& name : reference.entryList(QDir::Files)) expected[name] = shaOf(bytesOf(reference.filePath(name)));
    REQUIRE(expected.size() >= 2);
    for (int k = 1; k <= started; ++k) {
        INFO("run " << k << ", the probe done with " << done);
        const QDir folder(probe.filePath(QStringLiteral("out/%1").arg(k)));
        int finals = 0;
        for (const QString& name : folder.entryList(QDir::Files | QDir::Hidden | QDir::System)) {
            INFO(name.toStdString());
            if (name.endsWith(QStringLiteral(".rawpage-part"))) {
                ++tally.partsLeft;
                continue;
            }
            REQUIRE(expected.count(name) == 1);   // nothing but pictures the reference has, and their part files
            CHECK(shaOf(bytesOf(folder.filePath(name))) == expected[name]);
            ++finals;
        }
        if (k <= done) CHECK(finals == static_cast<int>(expected.size()));
        else if (finals < static_cast<int>(expected.size())) ++tally.unfinishedLeftOut;
    }
}

void killWhileWorking(const char* mode, const char* fixture)
{
    const quint32 seed = QRandomGenerator::global()->generate();
    QRandomGenerator random(seed);
    std::cout << "kill_work " << mode << ": seed " << seed << std::endl;
    const QString which = QString::fromLatin1(mode);

    Tally tally;
    int mostDone = 0;
    for (int run = 1; run <= kRuns; ++run) {
        INFO(mode << " run " << run << " of " << kRuns << ", seed " << seed);
        QTemporaryDir dir;
        REQUIRE(dir.isValid());
        const QString document = dir.filePath(QStringLiteral("doc.pdf"));
        REQUIRE(QFile::copy(QString::fromStdString(RAWPAGE_CORPUS_DIR "/") + QString::fromLatin1(fixture), document));
        QFile::setPermissions(document, QFile::ReadOwner | QFile::WriteOwner);
        const std::string original = shaOf(bytesOf(document));
        const QDir probeDir(dir.filePath(QStringLiteral("probe")));
        REQUIRE(QDir().mkpath(probeDir.path()));

        // Its log -- the product's -- to a file beside its scratch, whose tail is printed if it ends by itself (Stage 8 guide I-40).
        auto probe = tests::killharness::startProbe(QStringLiteral(RAWPAGE_WORKPROBE_PATH), {which, document, probeDir.path()},
                                                    dir.filePath(QStringLiteral("probe.log")), 120000);
        qint64 referenceMs = 0;
        for (const QByteArray& line : probe->peek(1 << 20).split('\n'))
            if (numberAfter(line.trimmed(), "ref") >= 0) referenceMs = numberAfter(line.trimmed(), "ref");
        REQUIRE(referenceMs >= 0);
        // From the first run's start, within one and a half runs: the kill lands in the first run or the second. Every
        // third run of a copy is killed from its `writing 1` instead, inside the probe's 40 ms hold on the copy's file open
        // and empty -- the instant a copy written in place would be cut short under its name (the probe's header).
        const bool inTheWrite = which == QLatin1String("copy") && run % kAnchoredEvery == 0;
        const qint64 afterUs = inTheWrite ? static_cast<qint64>(random.bounded(20000u))
                                          : static_cast<qint64>(random.bounded(static_cast<quint32>(std::max<qint64>(1, referenceMs * 1500))));
        const QList<QByteArray> lines =
            killProbe(*probe, afterUs, inTheWrite ? QByteArrayLiteral("writing 1") : QByteArrayLiteral("start 1"), 120000);
        int started = 0;
        int done = 0;
        for (const QByteArray& line : lines) {
            started = std::max(started, numberAfter(line, "start"));
            done = std::max(done, numberAfter(line, "done"));
        }
        INFO("the reference took " << referenceMs << " ms; killed " << afterUs / 1000 << " ms after start 1, with " << done
                                   << " run(s) done of " << started << " started");
        ++tally.landed[started > done ? "while a run was going" : "between runs"];
        if (started > done && !lines.isEmpty() && numberAfter(lines.last(), "writing") == started) ++tally.landed["inside a copy's write"];
        mostDone = std::max(mostDone, done);

        CHECK(shaOf(bytesOf(document)) == original);
        checkJournal(probeDir.filePath(QStringLiteral("recovery")), document);
        if (which == QLatin1String("copy")) checkCopies(probeDir, started, done, tally);
        else if (which == QLatin1String("export")) checkPictures(probeDir, started, done, tally);
    }

    std::cout << "kill_work " << mode << ": where the " << kRuns << " kills landed --";
    for (const auto& [where, count] : tally.landed) std::cout << " " << where << ": " << count << ";";
    std::cout << " a killed run's output not yet under its name: " << tally.unfinishedLeftOut << "; part files left: "
              << tally.partsLeft << "; most runs done: " << mostDone << std::endl;
    // UNMEASURED IS A FAILURE, as A-68's.
    CHECK(tally.landed["while a run was going"] >= 1);
    if (which != QLatin1String("print")) CHECK(tally.unfinishedLeftOut >= 1);
    if (which == QLatin1String("copy")) CHECK(tally.landed["inside a copy's write"] >= 1);
}

} // namespace

TEST_CASE("recovery.kill_work: twelve kills while a copy is written leave the source and the journal and every copy whole",
          "[recovery][kill][S8-A-110]")
{
    killWhileWorking("copy", "ordinary/text-900.pdf");
}

TEST_CASE("recovery.kill_work: twelve kills while pictures are exported leave the source and the journal and every picture whole",
          "[recovery][kill][S8-A-110]")
{
    killWhileWorking("export", "assembly/odd-count-17.pdf");
}

TEST_CASE("recovery.kill_work: twelve kills while a document prints leave the source and the journal whole",
          "[recovery][kill][S8-A-110]")
{
    killWhileWorking("print", "assembly/odd-count-17.pdf");
}
