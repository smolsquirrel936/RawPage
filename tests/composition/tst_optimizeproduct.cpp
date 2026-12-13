// tst_optimizeproduct -- Stage 8 T9 through the PRODUCT (`Stage8-SaveExport-Plan.md` D8-2, D8-17, §5.3): `app::CompositionRoot`
// and `ui::MainWindow` as `main.cpp` builds them, the shipped backend and its engine. Guide case A-59 (§5.11), A-57 through
// the window, A-28's bar through the surface, and A-27's later `Ctrl+S` on a linearized copy.
//
// WHAT IT DOES NOT COVER (convention 19). The dialog is never `exec()`d -- offscreen nobody can be asked, which is why
// `save.optimize` is disabled here -- so the case builds `OptimizerDialog` with the WINDOW'S OWN runner
// (`MainWindow::optimizerRunner`), presses *Estimate* and *Save* (`tryAccept`), and hands the choice to
// `saveOptimizedCopy`, which the action reaches after `exec()`. The file's name is `setSaveAsAnswerForTesting`'s, not a
// file dialog's. What each option does to a copy is `tst_optimize`'s and `tst_fonts`'s; the 200 MB bound is A-60's.

#include <catch2/catch_test_macros.hpp>

#include "AnnotProduct.h"
#include "core/cmd/ActionRegistry.h"
#include "core/cmd/CommandJournal.h"
#include "core/cmd/commands/PageCommands.h"
#include "core/doc/OptimizeProfile.h"
#include "core/settings/Settings.h"
#include "ui/dialogs/OptimizerDialog.h"
#include "ui/shell/DocumentWindow.h"
#include "ui/shell/MainWindow.h"
#include "ui/shell/MessageBar.h"
#include "ui/shell/StatusBar.h"
#include "ui/shell/ThemeManager.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QLabel>
#include <QLayout>
#include <QPixmap>
#include <QPushButton>
#include <QTableWidget>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <optional>

#include <QThread>
#include <QTimer>

#include "core/WorkerThread.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

using namespace rawpage;
using annot_product::Product;
using core::ActionId;

namespace {

struct Answers {
    ~Answers() { ui::MainWindow::setSaveAsAnswerForTesting({}); }
};

QByteArray bytesOf(const QString& path)
{
    QFile file(path);
    REQUIRE(file.open(QIODevice::ReadOnly));
    return file.readAll();
}

QByteArray digest(const QByteArray& bytes)
{
    return QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex();
}

struct TabState {
    QString path;
    bool dirty = false;
    std::size_t position = 0;
    std::size_t history = 0;
    QByteArray file;
    bool operator==(const TabState&) const = default;
};

TabState stateOf(const ui::DocumentWindow* document)
{
    return TabState{document->path(), document->isDirty(), document->journal()->position(), document->journal()->historySize(),
                    digest(bytesOf(document->path()))};
}

void waitUntil(const std::function<bool()>& done)
{
    QElapsedTimer timer;
    timer.start();
    while (!done() && timer.elapsed() < 120000) QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    REQUIRE(done());
}

QStringList temporariesIn(const QString& directory)
{
    return QDir(directory).entryList(QStringList{QStringLiteral(".*.rawpage-*.tmp")}, QDir::Files | QDir::Hidden | QDir::System);
}

} // namespace

TEST_CASE("an optimized copy through the window: the estimate is the file, the tab unmoved, the bar opens the copy",
          "[optimizeproduct][A-59][A-57][A-28]")
{
    Answers answers;
    Product product;
    product.open("export/images-every-kind.pdf");
    ui::DocumentWindow* document = product.document();
    REQUIRE(document->journal()->run(std::make_unique<core::RotatePageCommand>(0, 90)));   // unsaved: the copy must hold it
    const TabState before = stateOf(document);
    REQUIRE(before.dirty);

    // THE DIALOG, run by the window's own runner: the audit first, then *Smallest* chosen and estimated.
    ui::OptimizerDialog dialog(product.root->services().stamps, QStringLiteral(":standard"), core::PdfVersionTarget::Document, true,
                               product.window->optimizerRunner(document), product.window.get());
    waitUntil([&] { return !dialog.isRunning(); });
    CHECK_FALSE(dialog.audit()->item(core::kSpaceCategories, 1)->text().isEmpty());
    CHECK(dialog.notice()->isHidden());
    dialog.loadBuiltIn(core::BuiltInProfile::Smallest);
    REQUIRE(dialog.estimate());
    waitUntil([&] { return !dialog.isRunning(); });
    REQUIRE(dialog.currentEstimate().has_value());
    const qint64 shown = dialog.currentEstimate()->copy->report.bytes;
    const QByteArray estimated = digest(QByteArray::fromStdString(dialog.currentEstimate()->copy->bytes));
    CHECK(shown > 0);
    CHECK(stateOf(document) == before);   // an estimate touches nothing
    REQUIRE(dialog.tryAccept());
    REQUIRE(dialog.choice().estimate.has_value());
    // AN EDIT AFTER THE ESTIMATE (a modal dialog prevents one; this case makes one to tell the two apart): the copy is
    // the estimate's bytes, so it does not hold this rotation -- a copy made again at Save would, which is the only way
    // to see the difference, the pipeline being deterministic (plant P17 stayed green until this line).
    REQUIRE(document->journal()->run(std::make_unique<core::RotatePageCommand>(1, 90)));
    const TabState edited = stateOf(document);

    // SAVE: the name asked, THOSE BYTES written.
    const QString target = QDir(product.scratch.path()).filePath(QStringLiteral("smaller.pdf"));
    ui::MainWindow::setSaveAsAnswerForTesting([&](const QString& proposed) -> std::optional<QString> {
        CHECK(proposed.endsWith(QStringLiteral(".pdf")));
        CHECK(proposed != document->path());
        return target;
    });
    REQUIRE(product.window->saveOptimizedCopy(document, dialog.choice()));
    waitUntil([&] { return !product.window->isCopying(); });
    REQUIRE(product.window->lastCopyPath() == target);
    const QByteArray written = bytesOf(target);
    CHECK(written.size() == shown);              // THE ESTIMATE IS THE RESULT, to the byte
    CHECK(digest(written) == estimated);         // ... and byte for byte
    CHECK(stateOf(document) == edited);          // A-28: the tab's path, dirty state, undo and file as they were
    CHECK(product.document() == document);
    CHECK(product.root->services().settings.get(core::keys::documents::optimizeProfile) == QStringLiteral(":smallest"));
    CHECK(temporariesIn(product.scratch.path()).isEmpty());
    CHECK(written.contains("/Linearized"));

    // THE BAR offers the new file; its button opens it in a tab of its own.
    ui::MessageBar* bar = product.window->messageBar();
    REQUIRE(bar->isShowing(ui::MessageBar::Kind::CopyWritten));
    CHECK(bar->textFor(ui::MessageBar::Kind::CopyWritten).contains(QStringLiteral("smaller.pdf")));
    QWidget* banner = bar->findChild<QWidget*>(QStringLiteral("messageBanner.CopyWritten"));
    REQUIRE(banner != nullptr);
    auto* open = banner->findChild<QPushButton*>(QStringLiteral("messageAction"));
    REQUIRE(open != nullptr);
    const int tabs = product.window->documentCount();
    open->click();
    QCoreApplication::processEvents();
    REQUIRE(product.window->documentCount() == tabs + 1);
    ui::DocumentWindow* copy = product.document();
    REQUIRE(copy != document);
    CHECK(QFileInfo(copy->path()) == QFileInfo(target));
    CHECK_FALSE(bar->isShowing(ui::MessageBar::Kind::CopyWritten));
    CHECK(copy->pageCount() == document->pageCount());

    // A-27: A LATER Ctrl+S ON THE LINEARIZED COPY APPENDS as any save does -- the copy's bytes first, unchanged.
    REQUIRE(copy->journal()->run(std::make_unique<core::RotatePageCommand>(1, 90)));
    REQUIRE(product.root->services().actions.dispatch(ActionId::FileSave, core::KeyContext::Viewer));
    QCoreApplication::processEvents();
    const QByteArray appended = bytesOf(target);
    CHECK(appended.size() > written.size());
    CHECK(appended.left(written.size()) == written);
    CHECK_FALSE(copy->isDirty());
    product.openFile(target);   // reopened by the product: no repair asked for, its pages there
    CHECK(product.document()->pageCount() == document->pageCount());
}

TEST_CASE("Reduce Size writes the setting's profile with no dialog, falls back to Standard by name, and a cancel leaves nothing",
          "[optimizeproduct][A-59]")
{
    Answers answers;
    Product product;
    product.open("export/dead-weight.pdf");
    ui::DocumentWindow* document = product.document();
    REQUIRE(document->journal()->run(std::make_unique<core::RotatePageCommand>(0, 180)));
    const TabState before = stateOf(document);
    core::ActionRegistry& actions = product.root->services().actions;

    // NOBODY TO ASK: the dialog's action is disabled offscreen; Reduce Size needs only a name, and with no answer, none.
    CHECK_FALSE(actions.isEnabled(ActionId::SaveOptimize));
    CHECK_FALSE(actions.isEnabled(ActionId::SaveReduceSize));

    QString target = QDir(product.scratch.path()).filePath(QStringLiteral("reduced.pdf"));
    ui::MainWindow::setSaveAsAnswerForTesting([&](const QString&) -> std::optional<QString> { return target; });
    CHECK(actions.isEnabled(ActionId::SaveReduceSize));
    CHECK_FALSE(actions.isEnabled(ActionId::SaveOptimize));   // still nobody to see the dialog

    product.root->services().settings.set(core::keys::documents::optimizeProfile, QStringLiteral(":lossless"));
    REQUIRE(actions.dispatch(ActionId::SaveReduceSize, core::KeyContext::Viewer));
    CHECK(product.window->isCopying());
    CHECK_FALSE(actions.isEnabled(ActionId::SaveReduceSize));   // one copy at a time
    waitUntil([&] { return !product.window->isCopying(); });
    REQUIRE(product.window->lastCopyPath() == target);
    const QByteArray lossless = bytesOf(target);
    CHECK(lossless.size() < bytesOf(document->path()).size());   // dead-weight's superseded and unreachable bytes gone
    CHECK(stateOf(document) == before);

    // A NAME NO PROFILE CARRIES: Standard, and said.
    target = QDir(product.scratch.path()).filePath(QStringLiteral("reduced-fallback.pdf"));
    product.root->services().settings.set(core::keys::documents::optimizeProfile, QStringLiteral("Gone"));
    REQUIRE(actions.dispatch(ActionId::SaveReduceSize, core::KeyContext::Viewer));
    waitUntil([&] { return !product.window->isCopying(); });
    CHECK(QFileInfo::exists(target));
    CHECK(product.window->statusBar()->message()->text().contains(QStringLiteral("Gone")));

    // CANCELLED AT ONCE: no file, no temporary file; the tab as it was.
    target = QDir(product.scratch.path()).filePath(QStringLiteral("reduced-cancelled.pdf"));
    REQUIRE(actions.dispatch(ActionId::SaveReduceSize, core::KeyContext::Viewer));
    product.window->cancelCopy();
    waitUntil([&] { return !product.window->isCopying(); });
    CHECK_FALSE(QFileInfo::exists(target));
    CHECK(temporariesIn(product.scratch.path()).isEmpty());
    CHECK(stateOf(document) == before);

    // A FILE ANOTHER TAB HOLDS: refused by key, nothing written (plant P16 stayed green until this part).
    product.open("ordinary/text-letter.pdf");
    ui::DocumentWindow* other = product.document();
    REQUIRE(other != document);
    const QByteArray otherBefore = digest(bytesOf(other->path()));
    for (int i = 0; i < product.window->documentCount(); ++i)
        if (product.window->documentAt(i) == document) product.window->activateDocument(i);
    REQUIRE(product.document() == document);
    target = other->path();
    REQUIRE(actions.dispatch(ActionId::SaveReduceSize, core::KeyContext::Viewer));
    CHECK_FALSE(product.window->isCopying());
    CHECK(digest(bytesOf(other->path())) == otherBefore);
    CHECK(product.window->statusBar()->message()->text().contains(QStringLiteral("text-letter.pdf")));

    // ITS OWN FILE: refused by key, nothing written.
    target = document->path();
    REQUIRE(actions.dispatch(ActionId::SaveReduceSize, core::KeyContext::Viewer));
    CHECK_FALSE(product.window->isCopying());
    CHECK(stateOf(document) == before);
}

// Stage 8 guide I-37 (A-139), raised by the user at M-03: a copy aimed at a file a tab holds was refused on the status
// bar ALONE. Now the red banner, in the last action's slot -- and a person's own cancel is not painted, and a copy
// written takes it down. WHAT IT DOES NOT COVER (convention 19): a copy failing AFTER it started for a reason other than
// a cancel (`finishCopy`'s failure) is not induced here -- both ends call the same `tellCopyFailed`; the colour on the
// real desktop's style is the unit case's and M-03's.
TEST_CASE("a copy that is not written says so in red at the top; a cancel does not; a copy written takes it down",
          "[optimizeproduct][I-37][A-139]")
{
    Answers answers;
    Product product;
    product.open("export/dead-weight.pdf");
    ui::DocumentWindow* document = product.document();
    product.open("ordinary/text-letter.pdf");
    ui::DocumentWindow* other = product.document();
    for (int i = 0; i < product.window->documentCount(); ++i)
        if (product.window->documentAt(i) == document) product.window->activateDocument(i);
    REQUIRE(product.document() == document);
    core::ActionRegistry& actions = product.root->services().actions;
    ui::MessageBar* bar = product.window->messageBar();
    product.root->services().settings.set(core::keys::documents::optimizeProfile, QStringLiteral(":lossless"));

    QString target = QDir(product.scratch.path()).filePath(QStringLiteral("first.pdf"));
    ui::MainWindow::setSaveAsAnswerForTesting([&](const QString&) -> std::optional<QString> { return target; });
    REQUIRE(actions.dispatch(ActionId::SaveReduceSize, core::KeyContext::Viewer));
    waitUntil([&] { return !product.window->isCopying(); });
    REQUIRE(bar->isShowing(ui::MessageBar::Kind::CopyWritten));

    // REFUSED -- the file another tab holds, M-03's walk: red, on top, replacing the copy written.
    target = other->path();
    REQUIRE(actions.dispatch(ActionId::SaveReduceSize, core::KeyContext::Viewer));
    CHECK_FALSE(product.window->isCopying());
    REQUIRE(bar->isShowing(ui::MessageBar::Kind::CopyFailed));
    CHECK_FALSE(bar->isShowing(ui::MessageBar::Kind::CopyWritten));
    const QString said = bar->textFor(ui::MessageBar::Kind::CopyFailed);
    CHECK(said.contains(QStringLiteral("text-letter.pdf")));
    CHECK(said == product.window->statusBar()->message()->text());   // the status bar still says it too
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    REQUIRE(bar->layout()->count() >= 1);
    QWidget* top = bar->layout()->itemAt(0)->widget();
    REQUIRE(top != nullptr);
    CHECK(top->objectName() == QStringLiteral("messageBanner.CopyFailed"));
    CHECK(top->grab().toImage().pixelColor(2, 2) == product.window->theme()->color(ui::ThemeToken::ErrorBackground));

    // A CANCEL is the person's own: the status bar says it, nothing is painted red.
    bar->dismiss(ui::MessageBar::Kind::CopyFailed);
    target = QDir(product.scratch.path()).filePath(QStringLiteral("cancelled.pdf"));
    REQUIRE(actions.dispatch(ActionId::SaveReduceSize, core::KeyContext::Viewer));
    product.window->cancelCopy();
    waitUntil([&] { return !product.window->isCopying(); });
    CHECK_FALSE(QFileInfo::exists(target));
    CHECK_FALSE(bar->isShowing(ui::MessageBar::Kind::CopyFailed));

    // Refused again, then a copy WRITTEN: the red banner goes, the bar offers the new file.
    target = document->path();   // its own file
    REQUIRE(actions.dispatch(ActionId::SaveReduceSize, core::KeyContext::Viewer));
    REQUIRE(bar->isShowing(ui::MessageBar::Kind::CopyFailed));
    target = QDir(product.scratch.path()).filePath(QStringLiteral("second.pdf"));
    REQUIRE(actions.dispatch(ActionId::SaveReduceSize, core::KeyContext::Viewer));
    waitUntil([&] { return !product.window->isCopying(); });
    CHECK(QFileInfo::exists(target));
    CHECK_FALSE(bar->isShowing(ui::MessageBar::Kind::CopyFailed));
    CHECK(bar->isShowing(ui::MessageBar::Kind::CopyWritten));
}

// ==========================================================================================
// A-60 -- 200 MB (§3.8), through the window's own runner. HIDDEN and serial: it needs `make-scan.py`'s file, which is never
// committed, and takes minutes -- run by hand once per push to the stage's close (the guide's §5.11):
//   python corpus/make-scan.py --megabytes 200 tests/manual/M-03/scan-200.pdf
//   $env:RAWPAGE_A60_SCAN='tests\manual\M-03\scan-200.pdf'; .\build\x64-release\bin\rawpage_composition_tests.exe "[A-60]"
// WHAT IT DOES NOT COVER (convention 19): a real scan (P-7) -- the file is generated pictures of text; the live heap is
// sampled every 100 ms from a thread of the case's own, so a peak shorter than that can be missed.
// ==========================================================================================

namespace {

// The sum of every busy block in every heap of this process: Stage 4's *live heap* (convention 23), never private bytes.
qint64 liveHeapBytes()
{
    HANDLE heaps[256];
    const DWORD count = GetProcessHeaps(256, heaps);
    qint64 busy = 0;
    for (DWORD i = 0; i < count && i < 256; ++i) {
        if (!HeapLock(heaps[i])) continue;
        PROCESS_HEAP_ENTRY entry{};
        while (HeapWalk(heaps[i], &entry)) {
            if ((entry.wFlags & PROCESS_HEAP_ENTRY_BUSY) != 0) busy += static_cast<qint64>(entry.cbData);
        }
        HeapUnlock(heaps[i]);
    }
    return busy;
}

} // namespace

TEST_CASE("A-60: a 200 MB scan is estimated within its bounds, and a cancel stops it within a second", "[.][A-60][run-serial]")
{
    const QString scan = qEnvironmentVariable("RAWPAGE_A60_SCAN");
    if (scan.isEmpty() || !QFileInfo::exists(scan)) SKIP("RAWPAGE_A60_SCAN names no file -- make-scan.py's, never committed");
    Answers answers;
    Product product;
    const QString copy = QDir(product.scratch.path()).filePath(QStringLiteral("scan.pdf"));
    REQUIRE(QFile::copy(scan, copy));
    product.openFile(copy);
    ui::DocumentWindow* document = product.document();
    const ui::OptimizerDialog::Runner runner = product.window->optimizerRunner(document);
    const core::RewriteOptions standard = core::copyOptions(core::builtInProfile(core::BuiltInProfile::Standard), core::PdfVersionTarget::Document, false);

    // THE UI THREAD: the longest gap between two turns of its event loop while the work runs, a 5 ms timer the probe.
    QElapsedTimer clock;
    clock.start();
    qint64 lastTick = clock.elapsed();
    qint64 longestGap = 0;
    QTimer tick;
    tick.setInterval(5);
    QObject::connect(&tick, &QTimer::timeout, [&] {
        const qint64 now = clock.elapsed();
        longestGap = std::max(longestGap, now - lastTick);
        lastTick = now;
    });

    // THE LIVE HEAP, from a thread of the case's own: its peak above where it stood before.
    std::atomic<bool> sampling{true};
    std::atomic<qint64> peak{0};
    const qint64 baseline = liveHeapBytes();
    core::WorkerThread sampler([&] {
        while (sampling.load()) {
            const qint64 now = liveHeapBytes();
            if (now > peak.load()) peak.store(now);
            QThread::msleep(100);
        }
    });

    // ESTIMATE TO ITS FIGURE.
    std::optional<core::Result<core::CopyEstimate>> made;
    tick.start();
    lastTick = clock.elapsed();
    const qint64 started = clock.elapsed();
    REQUIRE(runner.estimate(standard, {}, [&made](core::Result<core::CopyEstimate> done) { made = std::move(done); }));
    while (!made && clock.elapsed() - started < 15 * 60 * 1000) QCoreApplication::processEvents(QEventLoop::AllEvents, 5);
    const qint64 estimateMs = clock.elapsed() - started;
    const qint64 estimateGap = longestGap;
    tick.stop();
    sampling.store(false);
    sampler.join();
    REQUIRE(made.has_value());
    REQUIRE(*made);
    const qint64 estimated = made->value().copy->report.bytes;

    // ACCEPTED: those bytes written, to the byte.
    const QString target = QDir(product.scratch.path()).filePath(QStringLiteral("scan-standard.pdf"));
    ui::MainWindow::setSaveAsAnswerForTesting([&](const QString&) -> std::optional<QString> { return target; });
    REQUIRE(product.window->saveOptimizedCopy(document, ui::OptimizerDialog::Choice{standard, made->value(), QString()}));
    made.reset();   // the commit holds the estimate's bytes now; this case holds none
    QElapsedTimer waited;
    waited.start();
    while (product.window->isCopying() && waited.elapsed() < 15 * 60 * 1000) QCoreApplication::processEvents(QEventLoop::AllEvents, 5);
    REQUIRE_FALSE(product.window->isCopying());

    // CANCEL TO STOPPED: an estimate cancelled two seconds in -- inside the image pass -- and how long it took to answer.
    std::optional<core::Result<core::CopyEstimate>> cancelled;
    const qint64 writtenSize = QFileInfo(target).size();
    REQUIRE(runner.estimate(standard, {}, [&cancelled](core::Result<core::CopyEstimate> done) { cancelled = std::move(done); }));
    const qint64 asked = clock.elapsed();
    while (clock.elapsed() - asked < 2000) QCoreApplication::processEvents(QEventLoop::AllEvents, 5);
    REQUIRE_FALSE(cancelled.has_value());
    const qint64 cancelAt = clock.elapsed();
    runner.cancel();
    while (!cancelled && clock.elapsed() - cancelAt < 60000) QCoreApplication::processEvents(QEventLoop::AllEvents, 1);
    const qint64 cancelMs = clock.elapsed() - cancelAt;
    REQUIRE(cancelled.has_value());
    CHECK(QString(cancelled->error().messageKey) == QStringLiteral("error.rewrite.cancelled"));

    std::printf("A-60 (%s, %.1f MB, Standard): estimate %.1f s (bound 300 s); live-heap peak %.0f MB, %.0f MB before "
                "(bound 1024 MB); longest UI-thread gap %lld ms (bound 100 ms); cancel to stopped %lld ms (bound 1000 ms); "
                "estimate %lld bytes, written %lld bytes\n",
                qPrintable(QFileInfo(scan).fileName()), static_cast<double>(QFileInfo(scan).size()) / 1048576.0,
                static_cast<double>(estimateMs) / 1000.0, static_cast<double>(peak.load()) / 1048576.0,
                static_cast<double>(baseline) / 1048576.0, estimateGap, cancelMs, estimated, writtenSize);
    CHECK(estimateMs <= 300000);
    CHECK(peak.load() <= 1024LL * 1024 * 1024);
    CHECK(estimateGap <= 100);
    CHECK(cancelMs <= 1000);
    CHECK(writtenSize == estimated);
    CHECK(temporariesIn(product.scratch.path()).isEmpty());
}
