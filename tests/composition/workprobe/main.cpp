// rawpage_workprobe -- the PRODUCT'S OWN COMPOSITION doing slow work forever, so a harness can TerminateProcess it while a
// copy, an export or a print runs and check what survived. Stage 8 guide case A-110 (`Stage8-SaveExport-Testing-Guide.md`
// §5.22), built 2026-12-14 on the user's answer to T13's first question; `tests/composition/tst_workkill.cpp` runs it.
//
// A HELPER EXECUTABLE, NOT A TEST TARGET, as `rawpage_killprobe` is -- but where that probe drives the first-party layers
// alone, this one is `app::CompositionRoot` and a `ui::MainWindow` (offscreen) with the real engine, so the work is the
// shipped runners' -- `core::CopyRunner` behind *Reduce Size*, `core::ExportRunner` behind the picture export,
// `ui/print/PrinterJob` behind *Print* -- each reached the way a person reaches it, with a case's answer in place of the
// dialog. It installs no crash handler and flushes nothing on the way out.
//
//   rawpage_workprobe copy|export|print <document> <scratch>
//
// Every root -- settings, session, recovery -- is in <scratch>. The probe opens <document>, turns its first page by 90 (one
// UNSAVED command, journalled and flushed before it goes on), does the work once into <scratch>/ref as the harness's
// reference, and then over and over into <scratch>/out:
//   copy     *Reduce Size* at *Standard* to out/copy-<k>.pdf
//   export   every page as a PNG at 72 dpi into out/<k>/, named `{name}-{page}`
//   print    every page at 150 dpi into out/print-<k>.pdf -- a PDF in place of a printer, `PrintDialog::Choice::outputFile`,
//            a case's way that is never offered: the printer is the spooler's, which no case reaches
//
// THE PROTOCOL, one line per event on stdout, each flushed: `edited`, `ref <ms>` (how long the reference took), `ready
// <pid>`, then `start <k>` and `done <k>` around each run -- and, in a copy's run, `writing <k>` once the copy's file is
// open and empty, before a byte goes in.
//
// THE DWELL, as `rawpage_killprobe`'s: a copy's bytes go to disk in ONE call, so the instant at which a file written in
// place would be under its name and not whole is microseconds wide, and no random kill finds it (the first form of
// A-110's copy case passed with the copy written in place, planted). So the copy writer's test-only observer
// (`pdf::ops::DocumentRewriter::setOpenedObserverForTesting`) sleeps 40 ms there; the product code is unchanged, and the
// sleep holds a real phase open. Exit codes: 2 usage, 3 the document did not open, 4 the edit
// was refused, 5 a run failed, 6 a run never ended (120 s).
//
// A CRASH SAYS WHERE (Stage 8 guide I-40). CI run 49315527401's print probe ended within milliseconds of `start 1`, and
// nothing it said survived. A print -- into a file too -- goes through `QPrinter`, whose constructor opens the DEFAULT
// printer's native engine and loads that printer's driver into this process (measured 2026-12-15: `WINSPOOL.DRV`,
// `PrintConfig.dll`, `mxdwdrv.dll`, `prntvpt.dll` for *Microsoft Print to PDF*) -- the runner's code, not ours. So an
// unhandled exception writes `failed crashed <code> at <module>+<offset>` before the process dies as it would have, and
// an abort `failed aborted`: the harness prints every line, and the next such red names the module it died in.

#include "app/CompositionRoot.h"
#include "core/Log.h"
#include "core/cmd/ActionRegistry.h"
#include "core/cmd/CommandJournal.h"
#include "core/cmd/commands/PageCommands.h"
#include "core/settings/Settings.h"
#include "pdf/ops/DocumentRewriter.h"
#include "ui/dialogs/ExportDialog.h"
#include "ui/dialogs/PrintDialog.h"
#include "ui/shell/DocumentWindow.h"
#include "ui/shell/MainWindow.h"

#include <QApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFileInfo>

#include <windows.h>

#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <memory>
#include <string>
#include <thread>

using namespace rawpage;

namespace {

void say(const std::string& line)
{
    std::fputs((line + "\n").c_str(), stdout);
    std::fflush(stdout);
}

// Straight to the handle, not through stdio, whose lock a crash may hold. Every `say` flushed, so nothing is behind it.
void sayRaw(const char* line)
{
    DWORD written = 0;
    WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), line, static_cast<DWORD>(std::strlen(line)), &written, nullptr);
}

LPTOP_LEVEL_EXCEPTION_FILTER previousFilter = nullptr;

LONG WINAPI sayCrash(EXCEPTION_POINTERS* info)
{
    const DWORD code = info->ExceptionRecord->ExceptionCode;
    const auto at = reinterpret_cast<std::uintptr_t>(info->ExceptionRecord->ExceptionAddress);
    HMODULE module = nullptr;
    char name[MAX_PATH] = "?";
    std::uintptr_t offset = at;
    if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           reinterpret_cast<LPCWSTR>(info->ExceptionRecord->ExceptionAddress), &module)) {
        wchar_t path[MAX_PATH] = L"";
        const DWORD length = GetModuleFileNameW(module, path, MAX_PATH);
        const wchar_t* base = path;
        for (DWORD i = 0; i < length; ++i)
            if (path[i] == L'\\' || path[i] == L'/') base = path + i + 1;
        WideCharToMultiByte(CP_UTF8, 0, base, -1, name, sizeof name, nullptr, nullptr);
        offset = at - reinterpret_cast<std::uintptr_t>(module);
    }
    char line[MAX_PATH + 96];
    std::snprintf(line, sizeof line, "failed crashed 0x%08lx at %s+0x%llx\n", static_cast<unsigned long>(code), name,
                  static_cast<unsigned long long>(offset));
    sayRaw(line);
    return previousFilter != nullptr ? previousFilter(info) : EXCEPTION_CONTINUE_SEARCH;
}

// Said, and ended at once: the runtime's abort would put up a message box first, and the process would wait on it, alive,
// until the harness's kill -- which then graded it as killed (Stage 8 guide I-40's control P3).
void sayAbort(int)
{
    sayRaw("failed aborted\n");
    _exit(3);
}

bool waitUntil(const std::function<bool()>& done)
{
    QElapsedTimer timer;
    timer.start();
    while (!done() && timer.elapsed() < 120000) QCoreApplication::processEvents(QEventLoop::AllEvents, 5);
    return done();
}

} // namespace

int main(int argc, char** argv)
{
    // No error box for a crash: Windows' error reporting would hold a crashed probe open until the harness's kill (Stage 8
    // guide I-40's control P1), and the harness would read the kill's code.
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);
    previousFilter = SetUnhandledExceptionFilter(&sayCrash);
    std::signal(SIGABRT, &sayAbort);
    qputenv("QT_QPA_PLATFORM", "offscreen");
    QApplication application(argc, argv);
    const QStringList args = QCoreApplication::arguments();
    if (args.size() < 4) return 2;
    const QString mode = args.at(1);
    const QString document = args.at(2);
    const QDir scratch(args.at(3));
    if (mode != QLatin1String("copy") && mode != QLatin1String("export") && mode != QLatin1String("print")) return 2;

    app::CompositionRoot::Options options;
    options.settingsPath = scratch.filePath(QStringLiteral("settings.ini"));
    options.sessionPath = scratch.filePath(QStringLiteral("session.json"));
    options.recoveryRoot = scratch.filePath(QStringLiteral("recovery"));
    options.loginName = QStringLiteral("workprobe-login");
    // The product's log to standard error, which the harness keeps in a file and prints the tail of when the probe ends by
    // itself (Stage 8 guide I-40). With no sink the product logs nothing: core/Log.h's default.
    options.baseSink = [](const core::LogRecordData& record) {
        std::fprintf(stderr, "%d %s\n", static_cast<int>(record.level), record.message.toUtf8().constData());
        std::fflush(stderr);
    };
    app::CompositionRoot root(std::move(options));
    ui::MainWindow window(root.services());
    window.resize(1100, 1000);
    window.show();
    QCoreApplication::processEvents();

    window.openFiles({document});
    QCoreApplication::processEvents();
    ui::DocumentWindow* tab = window.currentDocument();
    if (tab == nullptr || tab->journal() == nullptr) return 3;
    if (!tab->journal()->run(std::make_unique<core::RotatePageCommand>(0, 90))) return 4;
    say("edited");

    root.services().settings.set(core::keys::documents::optimizeProfile, QStringLiteral(":standard"));
    static std::atomic<int> running{0};
    if (mode == QLatin1String("copy")) {
        pdf::ops::DocumentRewriter::setOpenedObserverForTesting([](const QString&) {
            say("writing " + std::to_string(running.load()));
            std::this_thread::sleep_for(std::chrono::milliseconds(40));   // the file open and empty: the dwell
        });
    }
    QString copyTarget;
    ui::MainWindow::setSaveAsAnswerForTesting([&copyTarget](const QString&) -> std::optional<QString> { return copyTarget; });

    // A run that did not finish as asked says why before the probe exits: the case prints what the probe said (Stage 8
    // guide I-38: CI's first red read only "code 5"), and since I-40 the tail of its standard error, the product's log.
    const auto refused = [](const std::string& why) {
        say("failed " + why);
        return 5;
    };
    const auto stopped = [&refused](const auto& outcome) {
        if (!outcome) return refused("with no outcome");
        if (outcome->failed)
            return refused("stopped: " + QString(outcome->failed->messageKey).toStdString() + " " + outcome->failed->context.toStdString());
        return outcome->cancelled ? refused("cancelled") : 0;
    };
    const auto refusedBy = [&refused](const core::Status& started) {
        return refused("refused: " + QString(started.error().messageKey).toStdString() + " " + started.error().context.toStdString());
    };
    // Still busy after waitUntil's two minutes; said, as every other way a run ends short (Stage 8 guide I-40).
    const auto stuck = [] {
        say("failed still running after 120 s");
        return 6;
    };

    // One run into `folder`, `k` naming it; 0 when it finished as asked.
    const auto run = [&](const QDir& folder, int k) -> int {
        running = k;
        if (mode == QLatin1String("copy")) {
            copyTarget = folder.filePath(QStringLiteral("copy-%1.pdf").arg(k));
            if (!root.services().actions.dispatch(core::ActionId::SaveReduceSize, core::KeyContext::Viewer)) return refused("not dispatched");
            if (!waitUntil([&] { return !window.isCopying(); })) return stuck();
            if (window.lastCopyPath() != copyTarget) return refused("the last copy is " + window.lastCopyPath().toStdString());
            return QFileInfo::exists(copyTarget) ? 0 : refused("no file under the copy's name");
        }
        if (mode == QLatin1String("export")) {
            const QString into = folder.filePath(QString::number(k));
            if (!QDir().mkpath(into)) return refused("no folder " + into.toStdString());
            ui::ExportDialog::Choice choice;
            choice.pages = ui::ExportDialog::Pages::All;
            choice.encoding.format = core::ImageFormat::Png;
            choice.encoding.dpi = 72;
            choice.folder = into;
            choice.namePattern = QStringLiteral("{name}-{page}");
            ui::MainWindow::setExportAnswerForTesting(choice, std::nullopt, std::nullopt);
            if (const core::Status started = window.exportPictures(tab); !started) return refusedBy(started);
            if (!waitUntil([&] { return !window.isExporting(); })) return stuck();
            return stopped(window.lastPictureOutcome());
        }
        ui::PrintDialog::Choice choice;
        choice.outputFile = folder.filePath(QStringLiteral("print-%1.pdf").arg(k));
        choice.outputDpi = 150;
        choice.outputPaper = core::PdfSize{612.0, 792.0};
        ui::MainWindow::setPrintAnswerForTesting(choice);
        if (const core::Status started = window.printDocument(tab); !started) return refusedBy(started);
        if (!waitUntil([&] { return !window.isPrinting(); })) return stuck();
        return stopped(window.lastPrintOutcome());
    };

    const QDir reference(scratch.filePath(QStringLiteral("ref")));
    const QDir out(scratch.filePath(QStringLiteral("out")));
    if (!QDir().mkpath(reference.path()) || !QDir().mkpath(out.path())) return refused("no folders under " + scratch.path().toStdString());
    QElapsedTimer timer;
    timer.start();
    if (const int failed = run(reference, 0); failed != 0) return failed;
    say("ref " + std::to_string(timer.elapsed()));
    say("ready " + std::to_string(QCoreApplication::applicationPid()));
    for (int k = 1; k < 1000000; ++k) {
        say("start " + std::to_string(k));
        if (const int failed = run(out, k); failed != 0) return failed;
        say("done " + std::to_string(k));
    }
    return 0;
}
