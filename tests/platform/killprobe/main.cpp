// rawpage_killprobe -- a process to be KILLED: it edits or saves in a loop and says where it is, so a
// harness can call TerminateProcess at a random instant and then check what survived. Stage 3 T9, guide
// cases A-65's child half, A-68 and A-69 (`Stage3-Mutation-Testing-Guide.md` §5.10), decision D3-11.
//
// A HELPER EXECUTABLE, NOT A TEST TARGET (`Stage3-Mutation-Plan.md` §4): `tests/platform/tst_recoverykill.cpp`
// runs it. It installs no crash handler and flushes nothing on the way out -- a TerminateProcess runs no
// handler at all, which is the harsher condition the recovery claim rests on (D3-11).
//
//   rawpage_killprobe commands <document> <recovery root> <dwell ms>
//       Opens <document> and a RecoveryJournal under <recovery root>, then rotates pages forever.
//   rawpage_killprobe saves <document> <dwell ms>
//       Opens <document> and saves a rotation of page 1 through SaveCoordinator and the REAL
//       WinDurableFiles, forever.
//   rawpage_killprobe pages <document> <recovery root> <dwell ms>
//       `commands`, but each step is the page cycle of `PageSteps.h` -- a move, a duplicate, a delete, a move of
//       a set. Stage 7 T2, guide A-28.
//   rawpage_killprobe annotations <document> <recovery root> <dwell ms>
//       `commands`, but each step is the annotation cycle of `AnnotationSteps.h` -- an ink, a highlight, a
//       move, a delete and a 200 KiB attachment, the last a SIDE FILE (D6-23). Stage 6 T15, guide A-107.
//   rawpage_killprobe annotsaves <document> <dwell ms>
//       `saves`, but each save follows one step of that cycle. Stage 6 T15, guide A-107.
//   rawpage_killprobe stage8 <document> <recovery root> <dwell ms>
//       `commands`, but each step is Stage 8's cycle of `Stage8Steps.h` -- a metadata edit, a highlight, a flatten of its
//       page. Stage 8 guide A-110, 2026-12-14.
//   rawpage_killprobe stage9 <document> <recovery root> <dwell ms>
//       `commands`, but each step is Stage 9's cycle of `Stage9Steps.h` over `forms/invoice.pdf` -- one field, five
//       fields at once, a field with a display text. Stage 9 guide A-30, Stage 9 T5.
//   rawpage_killprobe rewrite <document> <recovery root> <dwell ms> <target>
//       `pages`, but after the cycle's first `kPageCycle` steps a SAVE AS THAT REWRITES to <target> (D7-25), and only
//       then `ready` -- so every kill lands after the rewrite, on a journal that now names <target>. Stage 7 T6, guide
//       A-124's recovery clause.
//
// THE PROTOCOL, one line per event on stdout, each flushed before the step it announces:
//   ready <pid>
//   commands:  apply <k> | writing <k> | flushing <k> | flushed <k> | ack <k>
//   saves:     writing <k> | written <k> | replacing <k> sha=<hex of the temporary file> | replaced <k> | ack <k> sha=<hex>
//
// THE DWELL. The windows the harness must prove it reached -- between a command's apply and its flush,
// inside the flush, between writing a save's temporary file and the replace -- are microseconds wide on
// an SSD, and twenty kills at random would almost never land in them. So the TEST-ONLY phase observers
// sleep <dwell ms> at those phases. The product code is unchanged; the sleep holds a real phase open.

#include "tests/platform/killprobe/AnnotationSteps.h"
#include "tests/unit/CosBackend.h"

#include "core/cmd/CommandJournal.h"
#include "core/cmd/RecoveryJournal.h"
#include "core/cmd/commands/PageCommands.h"
#include "tests/platform/killprobe/PageSteps.h"
#include "tests/platform/killprobe/Stage8Steps.h"
#include "tests/platform/killprobe/Stage9Steps.h"
#include "core/doc/Document.h"
#include "core/doc/SaveCoordinator.h"
#include "platform/win/WinDurableFiles.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QFile>

#include <cstdio>
#include <memory>
#include <string>
#include <thread>

using namespace rawpage;

namespace {

int current = 0;   // the operation in progress, 1-based

void say(const std::string& line)
{
    std::fputs((line + "\n").c_str(), stdout);
    std::fflush(stdout);
}

std::string shaOf(const QString& path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return "unreadable";
    return QCryptographicHash::hash(file.readAll(), QCryptographicHash::Sha256).toHex().toStdString();
}

void dwell(int ms)
{
    std::this_thread::sleep_for(std::chrono::milliseconds(ms));
}

} // namespace

int main(int argc, char** argv)
{
    QCoreApplication app(argc, argv);
    const QStringList args = app.arguments();
    if (args.size() < 4)
        return 2;
    const QString mode = args.at(1);
    const QString documentPath = args.at(2);

    tests::CosBackend backend;
    platform::win::WinDurableFiles durableFiles;
    auto handle = backend.open(documentPath, nullptr);
    if (!handle || backend.mutationSink(handle.value()) == nullptr)
        return 3;
    core::Document document;
    if (!document.hydrate(backend, handle.value()))
        return 3;
    core::CommandJournal journal(std::move(document), backend.mutationSink(handle.value()));
    const int pages = journal.document().pages().count();

    const bool annotating = mode == QLatin1String("annotations") || mode == QLatin1String("annotsaves");
    const bool paging = mode == QLatin1String("pages");
    const bool stage8 = mode == QLatin1String("stage8");
    const bool stage9 = mode == QLatin1String("stage9");
    // Step `k` of what this mode edits: a rotation, the annotation cycle (A-107), the page cycle (S7 A-28), or Stage 8's
    // two commands (S8 A-110).
    const auto stepFor = [&](int k, int rotatePage) -> std::unique_ptr<core::Command> {
        if (annotating) return tests::killsteps::step(k, journal.document());
        if (paging) return tests::killsteps::pageStep(k, journal.document());
        if (stage8) return tests::killsteps::stage8Step(k, journal.document());
        if (stage9) return tests::killsteps::stage9Step(k, journal.document());
        return std::make_unique<core::RotatePageCommand>(rotatePage, 90);
    };

    const bool rewriting = mode == QLatin1String("rewrite");
    if ((mode == QLatin1String("commands") || mode == QLatin1String("annotations") || paging || stage8 || stage9 || rewriting) && args.size() >= 5) {
        const int dwellMs = args.at(4).toInt();
        auto recovery = core::RecoveryJournal::open(args.at(3), documentPath, journal.document().id(), &durableFiles);
        if (!recovery->isRecoverable())
            return 4;
        journal.setRecorder(recovery.get());
        core::RecoveryJournal::setPhaseObserverForTesting([dwellMs](core::RecoveryJournal::Phase phase) {
            switch (phase) {
            case core::RecoveryJournal::Phase::Writing:
                say("writing " + std::to_string(current));
                dwell(dwellMs);               // applied, the line not yet written: between apply and the flush
                break;
            case core::RecoveryJournal::Phase::Flushing:
                say("flushing " + std::to_string(current));
                dwell(dwellMs);               // written, the flush not yet complete: inside the flush
                break;
            case core::RecoveryJournal::Phase::Flushed:
                say("flushed " + std::to_string(current));
                break;
            }
        });
        int first = 1;
        if (rewriting) {
            // The cycle once, then the Save As -- every kind of page command written into the rewrite -- before `ready`.
            if (args.size() < 6) return 2;
            for (current = 1; current <= tests::killsteps::kPageCycle; ++current) {
                if (!journal.run(tests::killsteps::pageStep(current, journal.document()))) return 5;
            }
            core::SaveCoordinator coordinator(backend, &durableFiles);
            coordinator.setClock(tests::killsteps::saveClock);   // S8 T5: the case's expected save reads the same
            auto saved = coordinator.saveAs(journal, args.at(5));
            if (!saved || saved.value().kind != core::SaveOutcome::Kind::Saved || saved.value().form != core::SaveForm::Rewrite)
                return 6;
            first = current;
        }
        say("ready " + std::to_string(QCoreApplication::applicationPid()));
        for (current = first; current < 1000000; ++current) {
            say("apply " + std::to_string(current));
            auto step = rewriting ? tests::killsteps::pageStep(current, journal.document()) : stepFor(current, current % pages);
            if (!step || !journal.run(std::move(step)))
                return 5;
            say("ack " + std::to_string(current));
        }
        return 0;
    }

    if (mode == QLatin1String("saves") || mode == QLatin1String("annotsaves")) {
        const int dwellMs = args.at(3).toInt();
        core::SaveCoordinator coordinator(backend, &durableFiles);
        core::SaveCoordinator::setPhaseObserverForTesting([dwellMs](core::SaveCoordinator::Phase phase, const QString& temporary) {
            switch (phase) {
            case core::SaveCoordinator::Phase::Writing:
                say("writing " + std::to_string(current));
                break;
            case core::SaveCoordinator::Phase::Written:
                say("written " + std::to_string(current));
                dwell(dwellMs);               // the temporary file is on disk and the replace has not begun
                break;
            case core::SaveCoordinator::Phase::Replacing:
                say("replacing " + std::to_string(current) + " sha=" + shaOf(temporary));
                break;
            case core::SaveCoordinator::Phase::Replaced:
                say("replaced " + std::to_string(current));
                break;
            }
        });
        say("ready " + std::to_string(QCoreApplication::applicationPid()));
        for (current = 1; current < 1000000; ++current) {
            if (!journal.run(stepFor(current, 0)))
                return 5;
            auto saved = coordinator.save(journal, documentPath);
            if (!saved || saved.value().kind != core::SaveOutcome::Kind::Saved)
                return 6;
            say("ack " + std::to_string(current) + " sha=" + shaOf(documentPath));
        }
        return 0;
    }
    return 2;
}
