// tst_wordexportproduct -- Stage 8 T15 (`Stage8-SaveExport-Plan.md` D8-27, D8-28): Word out through the product. The
// window's `export.word` by RawPage's own writer; Word and RTF through Word's own conversion when the dialog's engine says
// so, the engine written back to `convertFrom/officeEngine`; and -- in two HIDDEN cases run by hand on a machine with Word
// (guide A-88) -- the real Word over the guide's §3.2 files, and a planted hang ended by the deadline.
//
// WHAT IT DOES NOT COVER (convention 19): the window's cases hand the product a STAND-IN for Word
// (`platform::IOfficeBridge`, as the composition root would hand the real one), so they prove what the product asks and
// what it does with the answer -- a copy in a scratch folder, never the person's file; the file put where asked; a
// refusal said -- and nothing of Word. The real Word is the hidden cases' (`[A-88-word]`, `[A-88-hang]`), which `ctest`
// does not run: a CI runner has no Word, and a Word started 26 times is not a suite's to start. What Word WROTE is scored
// by `render.flowexport.score` from what `[A-88-word]` left in `build/<preset>/word-export`; whether Word opens OUR files
// without a repair is A-90's, by hand.

#include <catch2/catch_test_macros.hpp>

#include "AnnotProduct.h"
#include "core/cmd/ActionRegistry.h"
#include "core/settings/Settings.h"
#include "platform/platform.h"
#include "platform/win/WinOfficeBridge.h"
#include "tests/render/TextOracle.h"
#include "ui/dialogs/ExportProgressDialog.h"
#include "ui/dialogs/TextExportDialog.h"
#include "ui/shell/Catalog.h"
#include "ui/shell/DocumentWindow.h"
#include "ui/shell/MainWindow.h"
#include "ui/shell/MessageBar.h"
#include "ui/shell/StatusBar.h"

#include <QCryptographicHash>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QPointer>
#include <QPushButton>

#include <windows.h>
#include <tlhelp32.h>

#include <atomic>
#include <chrono>
#include <mutex>
#include <set>
#include <thread>

using namespace rawpage;
using annot_product::Product;
using core::ActionId;

namespace {

void waitUntil(const std::function<bool()>& done, int milliseconds = 120000)
{
    QElapsedTimer timer;
    timer.start();
    while (!done() && timer.elapsed() < milliseconds) QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    REQUIRE(done());
}

QByteArray bytesOf(const QString& path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

QString sha256(const QString& path)
{
    return QString::fromLatin1(QCryptographicHash::hash(bytesOf(path), QCryptographicHash::Sha256).toHex());
}

ui::TextExportDialog::Choice choice(const QString& path, core::OfficeEngine engine)
{
    ui::TextExportDialog::Choice out;
    out.pages = ui::TextExportDialog::Pages::All;
    out.path = path;
    out.engine = engine;
    return out;
}

struct Answers {
    ~Answers() { ui::MainWindow::setFlowExportAnswerForTesting(std::nullopt, std::nullopt); }
};

// What the product hands Word, and what Word answers -- recorded, from the copy runner's thread.
struct StandInWord final : platform::IOfficeBridge {
    bool available = true;
    const char* fails = nullptr;   // a key of static storage
    // Stage 8 guide I-59: a Word that works until it is asked to stop -- as a real one over a large deck -- and answers
    // as the bridge does when it is (`error.office.cancelled`). 30 s without a stop and it gives up, so a case fails
    // rather than hangs.
    bool untilStopped = false;
    std::atomic<bool> working{false};
    std::atomic<bool> wasStopped{false};
    mutable std::mutex mutex;
    std::vector<QString> pdfs;
    std::vector<QByteArray> heads;
    std::vector<bool> pdfExisted;

    bool isAvailable(Application application) const override { return available && application == Application::Word; }
    core::Result<QString> convertToPdf(const QString&, Application) override
    {
        return core::Error{core::ErrorCode::Unsupported, QLatin1String("error.office.unavailable"), QString()};
    }
    core::Result<QString> convertFromPdf(const QString& pdf, Application, const QString& target, const Stopped& stopped) override
    {
        {
            const std::lock_guard<std::mutex> lock(mutex);
            pdfs.push_back(pdf);
            heads.push_back(bytesOf(pdf).left(5));
            pdfExisted.push_back(QFileInfo::exists(pdf));
        }
        if (untilStopped) {
            working = true;
            QElapsedTimer waited;
            waited.start();
            while (!(stopped && stopped()) && waited.elapsed() < 30000) std::this_thread::sleep_for(std::chrono::milliseconds(10));
            working = false;
            wasStopped = stopped && stopped();
            if (wasStopped) return core::Error{core::ErrorCode::Cancelled, QLatin1String("error.office.cancelled"), QString()};
            return core::Error{core::ErrorCode::Cancelled, QLatin1String("error.office.timedOut"), QStringLiteral("30")};
        }
        if (fails != nullptr) return core::Error{core::ErrorCode::IoFailure, QLatin1String(fails), QStringLiteral("planted")};
        QFile out(target);
        if (!out.open(QIODevice::WriteOnly)) return core::Error{core::ErrorCode::IoFailure, QLatin1String("error.office.notWritten"), target};
        out.write("written by a stand-in for Word from " + QFileInfo(pdf).fileName().toUtf8());
        return target;
    }
};

// The processes of one image running, by process id: what a run must leave as it found.
std::set<DWORD> processesNamed(const wchar_t* image)
{
    std::set<DWORD> out;
    HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE) return out;
    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    for (BOOL more = Process32FirstW(snapshot, &entry); more; more = Process32NextW(snapshot, &entry))
        if (lstrcmpiW(entry.szExeFile, image) == 0) out.insert(entry.th32ProcessID);
    CloseHandle(snapshot);
    return out;
}

std::set<DWORD> wordProcesses() { return processesNamed(L"WINWORD.EXE"); }
// Word's PDF converter, which the system starts at Word's asking (Stage 8 guide I-64).
std::set<DWORD> converterProcesses() { return processesNamed(L"PDFREFLOW.EXE"); }

bool anyNew(const std::set<DWORD>& now, const std::set<DWORD>& before)
{
    for (const DWORD pid : now)
        if (before.count(pid) == 0U) return true;
    return false;
}

} // namespace

TEST_CASE("word export through the window: RawPage's docx, then Word's own conversion of a copy, the engine written back",
          "[wordexportproduct][A-87][A-88]")
{
    Answers reset;
    Product product;
    core::ActionRegistry& actions = product.root->services().actions;
    product.open("export/report.pdf");
    ui::DocumentWindow* document = product.document();
    CHECK_FALSE(actions.isEnabled(ActionId::ExportWord));   // offscreen and unanswered: nobody to ask (convention 16)

    // RAWPAGE'S OWN: a package, and the engine the settings' now.
    const QString ours = QDir(product.scratch.path()).filePath(QStringLiteral("report.docx"));
    ui::MainWindow::setFlowExportAnswerForTesting(choice(ours, core::OfficeEngine::FirstParty), std::nullopt);
    CHECK(actions.isEnabled(ActionId::ExportWord));
    REQUIRE(product.window->exportFlow(document, core::FlowFormat::Docx));
    waitUntil([&] { return !product.window->isExportingFlow(); });
    REQUIRE(product.window->lastFlowReport().has_value());
    CHECK(product.window->lastFlowReport()->engine == core::OfficeEngine::FirstParty);
    CHECK(product.window->lastFlowReport()->pictures == 1);
    CHECK(bytesOf(ours).startsWith(QByteArray("PK\x03\x04", 4)));
    CHECK(product.root->services().settings.get(core::keys::convertFrom::officeEngine) == core::OfficeEngine::FirstParty);

    // THROUGH WORD: a stand-in in the platform's place. It is handed a COPY in a scratch folder -- a PDF, not the
    // person's file -- and what it writes is put where the person asked; the scratch folder is gone after.
    platform::Platform& bundle = product.root->platform();
    std::unique_ptr<platform::IOfficeBridge> real = std::move(bundle.officeBridge);
    auto* word = new StandInWord;
    bundle.officeBridge.reset(word);
    const QString opened = product.openedPath;
    const QString openedHash = sha256(opened);
    for (const auto& [format, name] : {std::pair{core::FlowFormat::Docx, QStringLiteral("word.docx")},
                                       std::pair{core::FlowFormat::Rtf, QStringLiteral("word.rtf")}}) {
        const QString target = QDir(product.scratch.path()).filePath(name);
        ui::MainWindow::setFlowExportAnswerForTesting(choice(target, core::OfficeEngine::OfficeBridge), std::nullopt);
        REQUIRE(product.window->exportFlow(document, format));
        waitUntil([&] { return !product.window->isExportingFlow(); });
        REQUIRE(product.window->lastFlowReport().has_value());
        CHECK(product.window->lastFlowReport()->engine == core::OfficeEngine::OfficeBridge);
        CHECK(product.window->lastFlowReport()->pages == document->pageCount());
        const std::lock_guard<std::mutex> lock(word->mutex);
        REQUIRE_FALSE(word->pdfs.empty());
        const QString handed = word->pdfs.back();
        CHECK(word->pdfExisted.back());
        CHECK(word->heads.back() == QByteArray("%PDF-"));
        CHECK(QFileInfo(handed).absoluteFilePath() != QFileInfo(opened).absoluteFilePath());
        CHECK(QFileInfo(handed).absolutePath().startsWith(QDir::tempPath(), Qt::CaseInsensitive));
        CHECK_FALSE(QFileInfo::exists(QFileInfo(handed).absolutePath()));   // the scratch folder removed
        CHECK(bytesOf(target).startsWith("written by a stand-in for Word from document.pdf"));
    }
    CHECK(word->pdfs.size() == 2);
    CHECK(sha256(opened) == openedHash);   // the person's file is never what Word opens
    CHECK(product.root->services().settings.get(core::keys::convertFrom::officeEngine) == core::OfficeEngine::OfficeBridge);
    CHECK(product.window->statusBar()->message()->text().startsWith(
        ui::catalog::translate(ui::catalog::key::ExportsFlowDoneWord).arg(QDir::toNativeSeparators(QDir(product.scratch.path()).filePath(QStringLiteral("word.rtf"))))
            .arg(document->pageCount())));

    // WORD FAILING: said in the red banner, and nothing written.
    word->fails = "error.office.timedOut";
    const QString failed = QDir(product.scratch.path()).filePath(QStringLiteral("failed.docx"));
    ui::MainWindow::setFlowExportAnswerForTesting(choice(failed, core::OfficeEngine::OfficeBridge), std::nullopt);
    REQUIRE(product.window->exportFlow(document, core::FlowFormat::Docx));
    waitUntil([&] { return !product.window->isExportingFlow(); });
    CHECK_FALSE(QFileInfo::exists(failed));
    CHECK(product.window->messageBar()->textFor(ui::MessageBar::Kind::CopyFailed)
          == ui::catalog::translate(ui::catalog::key::ExportsRefused)
                 .arg(ui::catalog::translateError(QStringLiteral("error.office.timedOut"), QStringLiteral("planted"))));

    // WORD NOT INSTALLED: refused before anything is written or asked of it.
    word->fails = nullptr;
    word->available = false;
    const std::size_t asked = word->pdfs.size();
    const core::Status refused = product.window->exportFlow(document, core::FlowFormat::Docx);
    REQUIRE_FALSE(refused);
    CHECK(QLatin1String(refused.error().messageKey) == QLatin1String("error.office.unavailable"));
    CHECK(word->pdfs.size() == asked);
    // Control: the same choice of RawPage's own writer is not refused.
    ui::MainWindow::setFlowExportAnswerForTesting(choice(failed, core::OfficeEngine::FirstParty), std::nullopt);
    REQUIRE(product.window->exportFlow(document, core::FlowFormat::Docx));
    waitUntil([&] { return !product.window->isExportingFlow(); });
    CHECK(QFileInfo::exists(failed));

    bundle.officeBridge = std::move(real);
}

// STAGE 8 GUIDE I-60 AND I-59, THROUGH THE WINDOW: an export opens its own window -- the step, the time, Cancel -- and
// says its outcome there, with the file to open; a failure is said there too; and Cancel pressed while Word works stops
// Word (the stand-in hears `stopped`), writes nothing, closes the window and says the person's no on the status bar,
// never in red. Its control is the run beside it that is NOT cancelled: the same stand-in, finishing.
// NOT COVERED (convention 19): the real Word ended by a cancel -- `[A-88-cancel]`, by hand; and the window on a real
// desktop, which M-06's re-walk sees.
TEST_CASE("word export I-60: the export's window shows the step, the outcome, and a cancel that stops Word",
          "[wordexportproduct][I-59][I-60]")
{
    Answers reset;
    std::vector<QString> shelled;
    Product product([&shelled](app::CompositionRoot::Options& options, const QString&) {
        options.openExternally = [&shelled](const QString& path) {
            shelled.push_back(path);
            return true;
        };
    });
    product.open("export/report.pdf");
    ui::DocumentWindow* document = product.document();

    // RAWPAGE'S OWN, FINISHED: the window says the outcome the status bar says, and Open File and Open Folder hand the
    // file and its folder to the shell.
    const QString ours = QDir(product.scratch.path()).filePath(QStringLiteral("window.docx"));
    ui::MainWindow::setFlowExportAnswerForTesting(choice(ours, core::OfficeEngine::FirstParty), std::nullopt);
    REQUIRE(product.window->exportFlow(document, core::FlowFormat::Docx));
    ui::ExportProgressDialog* window = product.window->flowProgress();
    REQUIRE(window != nullptr);
    CHECK(window->isVisible());
    CHECK(window->state() == ui::ExportProgressDialog::State::Working);
    CHECK(window->windowTitle() == ui::catalog::translate(ui::catalog::key::ExportsFlowTitleWord));
    CHECK(window->stepText() == ui::catalog::translate(ui::catalog::key::ExportsFlowReading).arg(document->pageCount()));
    CHECK(window->findChild<QPushButton*>(QStringLiteral("flowProgressCancel"))->isVisible());
    waitUntil([&] { return !product.window->isExportingFlow(); });
    REQUIRE(product.window->flowProgress() == window);
    CHECK(window->state() == ui::ExportProgressDialog::State::Done);
    CHECK(window->outcomeText() == product.window->statusBar()->message()->text());
    CHECK(window->path() == ours);
    CHECK_FALSE(window->findChild<QPushButton*>(QStringLiteral("flowProgressCancel"))->isVisible());
    window->findChild<QPushButton*>(QStringLiteral("flowProgressOpenFile"))->click();
    window->findChild<QPushButton*>(QStringLiteral("flowProgressOpenFolder"))->click();
    REQUIRE(shelled.size() == 2);
    CHECK(QFileInfo(shelled[0]) == QFileInfo(ours));
    CHECK(QFileInfo(shelled[1]) == QFileInfo(QFileInfo(ours).absolutePath()));

    platform::Platform& bundle = product.root->platform();
    std::unique_ptr<platform::IOfficeBridge> real = std::move(bundle.officeBridge);
    auto* word = new StandInWord;
    bundle.officeBridge.reset(word);

    // CONTROL: Word, not cancelled, finishing -- the window says Word's own outcome.
    const QString finished = QDir(product.scratch.path()).filePath(QStringLiteral("finished.docx"));
    ui::MainWindow::setFlowExportAnswerForTesting(choice(finished, core::OfficeEngine::OfficeBridge), std::nullopt);
    REQUIRE(product.window->exportFlow(document, core::FlowFormat::Docx));
    window = product.window->flowProgress();
    REQUIRE(window != nullptr);
    CHECK(window->stepText() == ui::catalog::translate(ui::catalog::key::ExportsFlowWorkingWord));
    CHECK(window->findChild<QLabel*>(QStringLiteral("flowProgressHint"))->text()
          == ui::catalog::translate(ui::catalog::key::ExportsProgressWordHint));
    waitUntil([&] { return !product.window->isExportingFlow(); });
    CHECK(window->state() == ui::ExportProgressDialog::State::Done);
    CHECK(QFileInfo::exists(finished));

    // CANCEL WHILE WORD WORKS: the stand-in hears the stop, nothing is written, the window closes, the no is not red.
    word->untilStopped = true;
    product.window->messageBar()->dismiss(ui::MessageBar::Kind::CopyFailed);
    const QString stopped = QDir(product.scratch.path()).filePath(QStringLiteral("stopped.docx"));
    ui::MainWindow::setFlowExportAnswerForTesting(choice(stopped, core::OfficeEngine::OfficeBridge), std::nullopt);
    REQUIRE(product.window->exportFlow(document, core::FlowFormat::Docx));
    waitUntil([&] { return word->working.load(); }, 30000);
    QElapsedTimer stopping;
    stopping.start();
    QPointer<ui::ExportProgressDialog> cancelled(product.window->flowProgress());
    REQUIRE(cancelled);
    cancelled->findChild<QPushButton*>(QStringLiteral("flowProgressCancel"))->click();
    waitUntil([&] { return !product.window->isExportingFlow(); }, 30000);
    CHECK(stopping.elapsed() < 10000);
    CHECK(word->wasStopped.load());
    CHECK_FALSE(QFileInfo::exists(stopped));
    // Closed: `deleteLater` runs only in an event loop, which this case's pump is not.
    waitUntil([&] { return cancelled.isNull() || !cancelled->isVisible(); }, 5000);
    CHECK_FALSE(product.window->messageBar()->isShowing(ui::MessageBar::Kind::CopyFailed));
    CHECK(product.window->statusBar()->message()->text() == ui::catalog::translateError(QStringLiteral("error.export.cancelled"), QString()));

    // A FAILURE: said in the window, and in the red banner as before.
    word->untilStopped = false;
    word->fails = "error.office.failed";
    const QString broken = QDir(product.scratch.path()).filePath(QStringLiteral("broken.docx"));
    ui::MainWindow::setFlowExportAnswerForTesting(choice(broken, core::OfficeEngine::OfficeBridge), std::nullopt);
    REQUIRE(product.window->exportFlow(document, core::FlowFormat::Docx));
    window = product.window->flowProgress();
    REQUIRE(window != nullptr);
    waitUntil([&] { return !product.window->isExportingFlow(); });
    CHECK(window->state() == ui::ExportProgressDialog::State::Failed);
    CHECK(window->outcomeText() == product.window->messageBar()->textFor(ui::MessageBar::Kind::CopyFailed));

    bundle.officeBridge = std::move(real);
}

// STAGE 8 GUIDE I-60, THE READING HALF: Cancel while the pages are read stops the run -- nothing written, no run left,
// the window closed -- and the next export runs as if none had been cancelled.
TEST_CASE("flow export I-60: a cancel while the pages are read stops the export", "[wordexportproduct][I-60]")
{
    Answers reset;
    Product product;
    product.open("export/report.pdf");
    ui::DocumentWindow* document = product.document();
    const QString target = QDir(product.scratch.path()).filePath(QStringLiteral("reading.docx"));
    ui::MainWindow::setFlowExportAnswerForTesting(choice(target, core::OfficeEngine::FirstParty), std::nullopt);
    REQUIRE(product.window->exportFlow(document, core::FlowFormat::Docx));
    QPointer<ui::ExportProgressDialog> window(product.window->flowProgress());
    REQUIRE(window);
    REQUIRE(product.window->isExportingFlow());
    window->findChild<QPushButton*>(QStringLiteral("flowProgressCancel"))->click();   // before the pump runs a page's task
    CHECK_FALSE(product.window->isExportingFlow());
    waitUntil([&] { return window.isNull() || !window->isVisible(); }, 5000);   // closed
    QElapsedTimer settle;
    settle.start();
    while (settle.elapsed() < 500) QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    CHECK_FALSE(QFileInfo::exists(target));
    CHECK_FALSE(product.window->messageBar()->isShowing(ui::MessageBar::Kind::CopyFailed));
    // Control: the same export, not cancelled, is written.
    REQUIRE(product.window->exportFlow(document, core::FlowFormat::Docx));
    waitUntil([&] { return !product.window->isExportingFlow(); });
    CHECK(QFileInfo::exists(target));
}

TEST_CASE("word export: the bridge refuses what is not Word's before it starts Word", "[wordexportproduct][A-88]")
{
    platform::win::WinOfficeBridge bridge;
    const std::set<DWORD> before = wordProcesses();
    const auto excel = bridge.convertFromPdf(QStringLiteral("x.pdf"), platform::IOfficeBridge::Application::Excel, QStringLiteral("x.xlsx"), {});
    REQUIRE_FALSE(excel);
    CHECK(QLatin1String(excel.error().messageKey) == QLatin1String("error.office.unavailable"));
    CHECK_FALSE(bridge.isAvailable(platform::IOfficeBridge::Application::Excel));
    const auto text = bridge.convertFromPdf(QStringLiteral("x.pdf"), platform::IOfficeBridge::Application::Word, QStringLiteral("x.txt"), {});
    REQUIRE_FALSE(text);
    // Where Word is installed the extension is what refuses; where it is not, Word's absence.
    CHECK(QLatin1String(text.error().messageKey)
          == QLatin1String(bridge.isAvailable(platform::IOfficeBridge::Application::Word) ? "error.office.unsupportedFormat" : "error.office.unavailable"));
    const auto pdf = bridge.convertToPdf(QStringLiteral("x.docx"), platform::IOfficeBridge::Application::Word);
    REQUIRE_FALSE(pdf);   // Stage 12's direction
    CHECK(wordProcesses() == before);
}

// GUIDE A-88, BY HAND (`rawpage_composition_tests.exe "[A-88-word]"`, on a machine with Word past its first run -- P-1):
// each of §3.2's files through the PRODUCT'S path -- the document opened, a copy written by the backend into a scratch
// folder, Word's conversion of it as `.docx` and as `.rtf` -- into `RAWPAGE_WORD_EXPORT_DIR`, with `word.json` naming
// each file or why there is none, and how long Word took. Every file is run before any figure is looked at (§3.2).
// Held here: the corpus file and the opened copy unchanged, and no Word left by any run.
TEST_CASE("word export A-88: the real Word over the guide's files", "[.][A-88-word]")
{
    // §3.2's rule 1 is this case's to apply: the scorer reads no time, and the product's backstop is ten minutes since
    // Stage 8 guide I-59 -- so Word is given the 60 s the verdict was measured with (A-89).
    platform::win::WinOfficeBridge bridge(std::chrono::milliseconds(60000));
    if (!bridge.isAvailable(platform::IOfficeBridge::Application::Word)) SKIP("Microsoft Word is not installed");
    const QString out = QStringLiteral(RAWPAGE_WORD_EXPORT_DIR);
    QDir(out).removeRecursively();
    REQUIRE(QDir().mkpath(out));
    const std::vector<std::string> labels = {"columns-two", "columns-three", "table-ruled",  "hyphenated",    "rtl-text",
                                             "cjk-readable", "cjk-vertical", "search-classes", "text-900", "text-tounicode",
                                             "export-report", "export-invoice", "export-slides"};
    const std::set<DWORD> before = wordProcesses();
    Product product;
    core::IDocumentBackend& backend = product.root->services().backend;
    QJsonObject record;
    for (const std::string& name : labels) {
        QFile labelFile(test_oracle::corpusPath("labels/" + name + ".json"));
        REQUIRE(labelFile.open(QIODevice::ReadOnly));
        const std::string file = QJsonDocument::fromJson(labelFile.readAll()).object().value(QStringLiteral("file")).toString().toStdString();
        const QString corpus = test_oracle::corpusPath(file);
        const QString corpusHash = sha256(corpus);
        product.open(file.c_str());
        const QString openedHash = sha256(product.openedPath);
        QJsonObject entry{{QStringLiteral("file"), QString::fromStdString(file)}};
        for (const QString& format : {QStringLiteral("docx"), QStringLiteral("rtf")}) {
            INFO(name << " " << format.toStdString());
            const QString target = QDir(out).filePath(QString::fromStdString(name) + QStringLiteral(".word.") + format);
            auto source = backend.rewriteSource(product.document()->handle());
            QElapsedTimer timer;
            timer.start();
            core::Result<qint64> made = source ? backend.convertThroughOffice(
                                                     *source.value(),
                                                     [&bridge](const QString& pdf, const QString& output) {
                                                         return bridge.convertFromPdf(pdf, platform::IOfficeBridge::Application::Word, output, {});
                                                     },
                                                     target, true)
                                               : core::Result<qint64>(source.error());
            entry.insert(format, target);
            entry.insert(format + QStringLiteral("Seconds"), static_cast<double>(timer.elapsed()) / 1000.0);
            if (!made) entry.insert(format + QStringLiteral("Error"), QString(made.error().messageKey) + QLatin1Char(' ') + made.error().context);
            WARN(name << " " << format.toStdString() << ": " << (made ? "written" : made.error().messageKey.data()) << " in "
                      << timer.elapsed() << " ms");
            CHECK(wordProcesses() == before);   // no Word left, after success or failure
        }
        CHECK(sha256(corpus) == corpusHash);
        CHECK(sha256(product.openedPath) == openedHash);
        record.insert(QString::fromStdString(name), entry);
    }
    QFile json(QDir(out).filePath(QStringLiteral("word.json")));
    REQUIRE(json.open(QIODevice::WriteOnly));
    json.write(QJsonDocument(record).toJson());
}

// GUIDE A-88's PLANTED HANG, BY HAND (`"[A-88-hang]"`): a deadline Word cannot meet -- 1.5 s for a document it takes
// longer over -- ends Word, answers `error.office.timedOut`, writes nothing, and leaves no Word.
TEST_CASE("word export A-88: a planted hang is ended by the deadline", "[.][A-88-hang]")
{
    platform::win::WinOfficeBridge bridge(std::chrono::milliseconds(1500));
    if (!bridge.isAvailable(platform::IOfficeBridge::Application::Word)) SKIP("Microsoft Word is not installed");
    const std::set<DWORD> before = wordProcesses();
    Product product;
    product.open("export/report.pdf");
    const QString target = QDir(product.scratch.path()).filePath(QStringLiteral("hung.docx"));
    auto source = product.root->services().backend.rewriteSource(product.document()->handle());
    REQUIRE(source);
    QElapsedTimer timer;
    timer.start();
    const core::Result<qint64> made = product.root->services().backend.convertThroughOffice(
        *source.value(),
        [&bridge](const QString& pdf, const QString& output) {
            return bridge.convertFromPdf(pdf, platform::IOfficeBridge::Application::Word, output, {});
        },
        target, true);
    WARN("ended after " << timer.elapsed() << " ms");
    REQUIRE_FALSE(made);
    CHECK(QLatin1String(made.error().messageKey) == QLatin1String("error.office.timedOut"));
    CHECK_FALSE(QFileInfo::exists(target));
    CHECK(timer.elapsed() < 30000);
    CHECK(wordProcesses() == before);
}

// STAGE 8 GUIDE I-59, BY HAND (`"[A-88-cancel]"`): a person's Cancel while Word works -- `stopped` answering true after
// 1.5 s, the deadline left at its ten-minute backstop -- ends Word within a second of being asked, answers
// `error.office.cancelled` (not `timedOut`), writes nothing, and leaves no Word. Its control is `[A-88-hang]` above: the
// same Word ended by the deadline answers the other key.
TEST_CASE("word export I-59: a cancel ends Word and answers cancelled", "[.][A-88-cancel]")
{
    platform::win::WinOfficeBridge bridge;
    REQUIRE(bridge.deadlineForTesting() == std::chrono::milliseconds(600000));
    if (!bridge.isAvailable(platform::IOfficeBridge::Application::Word)) SKIP("Microsoft Word is not installed");
    const std::set<DWORD> before = wordProcesses();
    Product product;
    product.open("export/report.pdf");
    const QString target = QDir(product.scratch.path()).filePath(QStringLiteral("cancelled.docx"));
    auto source = product.root->services().backend.rewriteSource(product.document()->handle());
    REQUIRE(source);
    QElapsedTimer timer;
    timer.start();
    qint64 askedAt = -1;
    const core::Result<qint64> made = product.root->services().backend.convertThroughOffice(
        *source.value(),
        [&bridge, &timer, &askedAt](const QString& pdf, const QString& output) {
            return bridge.convertFromPdf(pdf, platform::IOfficeBridge::Application::Word, output, [&timer, &askedAt] {
                if (timer.elapsed() < 1500) return false;
                if (askedAt < 0) askedAt = timer.elapsed();
                return true;
            });
        },
        target, true);
    WARN("asked at " << askedAt << " ms, ended after " << timer.elapsed() << " ms");
    REQUIRE_FALSE(made);
    CHECK(QLatin1String(made.error().messageKey) == QLatin1String("error.office.cancelled"));
    CHECK(askedAt >= 1500);
    CHECK(timer.elapsed() - askedAt < 10000);   // ending Word and joining its thread, not Word's whole conversion
    CHECK_FALSE(QFileInfo::exists(target));
    CHECK(wordProcesses() == before);
}

// STAGE 8 GUIDE I-64, BY HAND (`"[A-161-word]"`, `Deferred-Work.md` DW-6): Word's converter does not outlive the run. A
// Cancel asked only once `PDFREFLOW.EXE` from THIS run is seen -- over `text-900.pdf`, which Word takes long enough over --
// so the case proves something only when a converter was there to be left (REQUIRED, convention 7). After it: no
// converter and no Word from the run, and no scratch folder. Then a small file converted to the end -- the path a person
// takes most -- leaves no converter either, and how long the run took is said.
TEST_CASE("word export I-64: a cancel while Word's converter works leaves no converter and no scratch folder", "[.][A-161-word]")
{
    platform::win::WinOfficeBridge bridge;
    if (!bridge.isAvailable(platform::IOfficeBridge::Application::Word)) SKIP("Microsoft Word is not installed");
    const std::set<DWORD> words = wordProcesses();
    const std::set<DWORD> converters = converterProcesses();
    Product product;
    product.open("ordinary/text-900.pdf");
    const QString target = QDir(product.scratch.path()).filePath(QStringLiteral("cancelled.docx"));
    auto source = product.root->services().backend.rewriteSource(product.document()->handle());
    REQUIRE(source);
    QElapsedTimer timer;
    timer.start();
    qint64 seenAt = -1;
    QString folder;
    const core::Result<qint64> made = product.root->services().backend.convertThroughOffice(
        *source.value(),
        [&](const QString& pdf, const QString& output) {
            folder = QFileInfo(pdf).absolutePath();
            return bridge.convertFromPdf(pdf, platform::IOfficeBridge::Application::Word, output, [&] {
                if (seenAt < 0 && anyNew(converterProcesses(), converters)) seenAt = timer.elapsed();
                return seenAt >= 0 || timer.elapsed() > 120000;
            });
        },
        target, true);
    WARN("converter seen at " << seenAt << " ms, ended after " << timer.elapsed() << " ms");
    REQUIRE(seenAt >= 0);   // THE CONTROL: a converter from this run was there to be left
    REQUIRE_FALSE(made);
    CHECK(QLatin1String(made.error().messageKey) == QLatin1String("error.office.cancelled"));
    CHECK_FALSE(QFileInfo::exists(target));
    CHECK(wordProcesses() == words);
    CHECK(converterProcesses() == converters);
    REQUIRE_FALSE(folder.isEmpty());
    CHECK_FALSE(QFileInfo::exists(folder));

    // TO THE END: a small file, not cancelled.
    product.open("export/report.pdf");
    const QString written = QDir(product.scratch.path()).filePath(QStringLiteral("report.docx"));
    auto small = product.root->services().backend.rewriteSource(product.document()->handle());
    REQUIRE(small);
    timer.restart();
    bool seen = false;
    const core::Result<qint64> converted = product.root->services().backend.convertThroughOffice(
        *small.value(),
        [&](const QString& pdf, const QString& output) {
            folder = QFileInfo(pdf).absolutePath();
            return bridge.convertFromPdf(pdf, platform::IOfficeBridge::Application::Word, output, [&] {
                seen = seen || anyNew(converterProcesses(), converters);
                return false;
            });
        },
        written, true);
    WARN("to the end in " << timer.elapsed() << " ms, a converter seen " << seen);
    REQUIRE(converted);
    CHECK(QFileInfo::exists(written));
    CHECK(wordProcesses() == words);
    CHECK(converterProcesses() == converters);
    CHECK_FALSE(QFileInfo::exists(folder));
}
