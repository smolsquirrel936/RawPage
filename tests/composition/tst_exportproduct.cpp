// tst_exportproduct -- Stage 8 T12 (`Stage8-SaveExport-Plan.md` D8-22, D8-23, D8-25): pictures out through the product --
// the window's actions, its own export runner and copy runner on the composition's engine, the settings written back,
// the questions a case answers (convention 16). Guide cases A-71's, A-73's and A-74's product halves, and A-72's
// (`Stage8-SaveExport-Testing-Guide.md` §5.14) -- with Stage 8 guide I-27: Stage 5's copy and snapshot held to the
// document's permission to copy.
//
// WHAT IT DOES NOT COVER (convention 19): the pictures' pixels (`tst_exportengine`, and Pillow in `render.export.readback`);
// the owner password -- offscreen nobody is asked for one, so the document refused here is `owner-empty-user.pdf`, whose
// user password is empty; `tst_exportengine` opens `no-copy.pdf` both ways through the backend; the dialog itself
// (`tst_exportdialog`); and a person reading while it runs, M-08's.

#include <catch2/catch_test_macros.hpp>

#include "AnnotProduct.h"
#include "core/cmd/ActionRegistry.h"
#include "core/settings/Settings.h"
#include "ui/dialogs/ExportDialog.h"
#include "ui/shell/Catalog.h"
#include "ui/shell/MessageBar.h"
#include "ui/shell/DocumentWindow.h"
#include "ui/shell/MainWindow.h"
#include "ui/shell/StatusBar.h"
#include "ui/viewer/PageView.h"
#include "ui/viewer/SelectionOverlay.h"

#include <QApplication>
#include <QClipboard>
#include <QCryptographicHash>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QLabel>
#include <QMimeData>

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

// A string, not a QByteArray: a failed CHECK on two QByteArrays crashes the reporter (Stage 3 guide I-09).
std::string digestOf(const QString& path)
{
    QFile file(path);
    REQUIRE(file.open(QIODevice::ReadOnly));
    return QCryptographicHash::hash(file.readAll(), QCryptographicHash::Sha256).toHex().toStdString();
}

ui::ExportDialog::Choice choice(const QString& folder, core::ImageFormat format = core::ImageFormat::Png, int dpi = 72)
{
    ui::ExportDialog::Choice out;
    out.pages = ui::ExportDialog::Pages::All;
    out.encoding.format = format;
    out.encoding.dpi = dpi;
    out.folder = folder;
    out.namePattern = QStringLiteral("{name}-{page}");
    return out;
}

struct Answers {
    ~Answers() { ui::MainWindow::setExportAnswerForTesting(std::nullopt, std::nullopt, std::nullopt); }
};

} // namespace

TEST_CASE("export through the window: every page a file, the settings written back, a replace asked, a cancel counted",
          "[exportproduct][A-71][A-73]")
{
    Answers reset;
    Product product;
    core::ActionRegistry& actions = product.root->services().actions;
    ui::MainWindow::setExportAnswerForTesting(std::nullopt, std::nullopt, std::nullopt);
    product.open("ordinary/mixed-page-sizes.pdf");
    ui::DocumentWindow* document = product.document();
    // Offscreen and unanswered: nobody to ask, and the action says so by being disabled (convention 16).
    CHECK_FALSE(actions.isEnabled(ActionId::ExportImage));
    const QString out = QDir(product.scratch.path()).filePath(QStringLiteral("out"));
    REQUIRE(QDir().mkpath(out));
    ui::MainWindow::setExportAnswerForTesting(choice(out, core::ImageFormat::Bmp, 96), std::nullopt, std::nullopt);
    CHECK(actions.isEnabled(ActionId::ExportImage));
    REQUIRE(product.window->exportPictures(document));
    CHECK(product.window->isExporting());
    CHECK_FALSE(actions.isEnabled(ActionId::ExportImage));   // one run at a time
    waitUntil([&] { return !product.window->isExporting(); });
    REQUIRE(product.window->lastPictureOutcome().has_value());
    const core::PictureOutcome& outcome = *product.window->lastPictureOutcome();
    CHECK_FALSE(outcome.failed);
    CHECK(outcome.written == std::vector<QString>{QStringLiteral("mixed-page-sizes-1.bmp"), QStringLiteral("mixed-page-sizes-2.bmp"),
                                                  QStringLiteral("mixed-page-sizes-3.bmp"), QStringLiteral("mixed-page-sizes-4.bmp")});
    for (const QString& name : outcome.written) CHECK(QFileInfo(QDir(out).filePath(name)).size() > 54);
    // What the status bar says names the count and the folder.
    CHECK(product.window->statusBar()->message()->text()
          == ui::catalog::translate(ui::catalog::key::ExportsDone).arg(4).arg(QDir::toNativeSeparators(out)));
    // The choice is the settings' now.
    core::Settings& settings = product.root->services().settings;
    CHECK(settings.get(core::keys::convertFrom::exportFormat) == core::ImageFormat::Bmp);
    CHECK(settings.get(core::keys::convertFrom::exportDpi) == 96);

    // The same names again: asked -- answered no, nothing written; answered yes, replaced.
    const std::string before = digestOf(QDir(out).filePath(QStringLiteral("mixed-page-sizes-1.bmp")));
    ui::ExportDialog::Choice grey = choice(out, core::ImageFormat::Bmp, 96);
    grey.encoding.colour = core::ImageColour::Grey;
    ui::MainWindow::setExportAnswerForTesting(grey, false, std::nullopt);
    const core::Status declined = product.window->exportPictures(document);
    REQUIRE_FALSE(declined);
    CHECK(declined.error().code == core::ErrorCode::Cancelled);
    CHECK_FALSE(product.window->messageBar()->isShowing(ui::MessageBar::Kind::CopyFailed));   // I-37: the person's own no is not painted red
    CHECK_FALSE(product.window->isExporting());
    CHECK(digestOf(QDir(out).filePath(QStringLiteral("mixed-page-sizes-1.bmp"))) == before);
    ui::MainWindow::setExportAnswerForTesting(grey, true, std::nullopt);
    REQUIRE(product.window->exportPictures(document));
    waitUntil([&] { return !product.window->isExporting(); });
    CHECK_FALSE(product.window->lastPictureOutcome()->failed);
    CHECK(digestOf(QDir(out).filePath(QStringLiteral("mixed-page-sizes-1.bmp"))) != before);

    // A cancel at once: whatever was finished is kept and counted, nothing else is in the folder.
    const QString cancelled = QDir(product.scratch.path()).filePath(QStringLiteral("cancelled"));
    REQUIRE(QDir().mkpath(cancelled));
    ui::MainWindow::setExportAnswerForTesting(choice(cancelled, core::ImageFormat::Png, 600), std::nullopt, std::nullopt);
    REQUIRE(product.window->exportPictures(document));
    product.window->cancelExport();
    waitUntil([&] { return !product.window->isExporting(); });
    const core::PictureOutcome& stopped = *product.window->lastPictureOutcome();
    CHECK(stopped.cancelled);
    CHECK(QDir(cancelled).entryList(QDir::Files).size() == static_cast<int>(stopped.written.size()));
    CHECK(product.window->statusBar()->message()->text()
          == ui::catalog::translate(ui::catalog::key::ExportsCancelled).arg(static_cast<int>(stopped.written.size())).arg(QDir::toNativeSeparators(cancelled)));
    CHECK_FALSE(product.window->messageBar()->isShowing(ui::MessageBar::Kind::CopyFailed));   // I-37: nor is a cancel
}

// Stage 8 guide I-38 (and I-36's mechanism): the runner lets its run go and then queues the outcome through the pump, so a
// window that asked the runner alone said it was not exporting for a pump's turn with no outcome yet -- the first run's
// outcome missing, a later run's the run before it. Pumped ONE PASS AT A TIME, so the turn between the two is a turn this
// loop looks in; `waitUntil`'s 20 ms passes usually ran both, and CI's runner once did not.
TEST_CASE("export through the window: not exporting means the run's outcome is in", "[exportproduct][A-71][I-38]")
{
    Answers reset;
    Product product;
    product.open("ordinary/mixed-page-sizes.pdf");
    const auto runAndLook = [&](const QString& folder, const QString& pattern) {
        INFO("pattern " << pattern.toStdString());
        ui::ExportDialog::Choice asked = choice(folder);
        asked.namePattern = pattern;
        ui::MainWindow::setExportAnswerForTesting(asked, std::nullopt, std::nullopt);
        REQUIRE(product.window->exportPictures(product.document()));
        QElapsedTimer timer;
        timer.start();
        while (product.window->isExporting() && timer.elapsed() < 120000) QCoreApplication::processEvents();
        REQUIRE_FALSE(product.window->isExporting());
        REQUIRE(product.window->lastPictureOutcome().has_value());
        const core::PictureOutcome& outcome = *product.window->lastPictureOutcome();
        CHECK_FALSE(outcome.failed.has_value());
        CHECK(outcome.pagesDrawn == 4);
        REQUIRE(outcome.written.size() == 4);
        CHECK(outcome.written.front() == QString(pattern).replace(QStringLiteral("{page}"), QStringLiteral("1")) + QStringLiteral(".png"));
    };
    const QString first = QDir(product.scratch.path()).filePath(QStringLiteral("first"));
    const QString second = QDir(product.scratch.path()).filePath(QStringLiteral("second"));
    REQUIRE(QDir().mkpath(first));
    REQUIRE(QDir().mkpath(second));
    runAndLook(first, QStringLiteral("one-{page}"));    // no outcome before it: a missing one is seen
    runAndLook(second, QStringLiteral("two-{page}"));   // one before it: the last run's is seen
}

TEST_CASE("export through the window: the snapshot's band is the selection, drawn as one picture", "[exportproduct][A-71]")
{
    Answers reset;
    Product product;
    ui::PageView* view = product.open("ordinary/mixed-page-sizes.pdf");
    // A band over the first page: the snapshot tool's own call, as the tool makes it.
    const core::render::PageSlot* slot = view->layoutEngine().layout().slotForPage(0);
    REQUIRE(slot != nullptr);
    REQUIRE(view->takeSnapshot(QRect(40, 60, 200, 120)));
    product.settle();
    const std::optional<ui::PageView::ExportRegion> region = view->exportRegion();
    REQUIRE(region.has_value());
    CHECK(region->page == 0);
    CHECK(region->rect.width > 0.0);
    const QString out = QDir(product.scratch.path()).filePath(QStringLiteral("region"));
    REQUIRE(QDir().mkpath(out));
    ui::ExportDialog::Choice asked = choice(out, core::ImageFormat::Bmp, 144);
    asked.pages = ui::ExportDialog::Pages::Region;
    asked.namePattern = QStringLiteral("cut");
    ui::MainWindow::setExportAnswerForTesting(asked, std::nullopt, std::nullopt);
    REQUIRE(product.window->exportPictures(product.document()));
    waitUntil([&] { return !product.window->isExporting(); });
    // Stage 8 guide I-36: WHY a run stopped is named before what it wrote -- CI's runner once wrote nothing here, and the
    // case's first assertion on the outcome was the one that lost its cause.
    REQUIRE(product.window->lastPictureOutcome().has_value());
    const core::PictureOutcome& outcome = *product.window->lastPictureOutcome();
    INFO("failed " << (outcome.failed ? QString(outcome.failed->messageKey).toStdString() + " " + outcome.failed->context.toStdString()
                                      : std::string("no"))
                   << ", pages drawn " << outcome.pagesDrawn << " of " << outcome.pagesAsked << ", cancelled " << outcome.cancelled);
    CHECK_FALSE(outcome.failed.has_value());
    REQUIRE(outcome.written == std::vector<QString>{QStringLiteral("cut.bmp")});
    // Its size is the region's, at 144 dpi: two pixels a point, give or take the edge rounded outward.
    QFile file(QDir(out).filePath(QStringLiteral("cut.bmp")));
    REQUIRE(file.open(QIODevice::ReadOnly));
    const QByteArray header = file.read(26);
    const auto u32 = [&header](int at) {
        return static_cast<int>(static_cast<unsigned char>(header[at]) | (static_cast<unsigned char>(header[at + 1]) << 8)
                                | (static_cast<unsigned char>(header[at + 2]) << 16) | (static_cast<unsigned char>(header[at + 3]) << 24));
    };
    CHECK(std::abs(u32(18) - static_cast<int>(region->rect.width * 2.0)) <= 2);
    CHECK(std::abs(std::abs(u32(22)) - static_cast<int>(region->rect.height * 2.0)) <= 2);
}

TEST_CASE("export through the window: a document's own images, once each, a replace asked", "[exportproduct][A-72]")
{
    Answers reset;
    Product product;
    product.open("export/images-every-kind.pdf");
    const QString out = QDir(product.scratch.path()).filePath(QStringLiteral("images"));
    REQUIRE(QDir().mkpath(out));
    ui::MainWindow::setExportAnswerForTesting(std::nullopt, std::nullopt, out);
    REQUIRE(product.window->exportImages(product.document()));
    waitUntil([&] { return !product.window->isCopying(); });
    REQUIRE(product.window->lastImagesReport().has_value());
    const core::EmbeddedImagesReport first = *product.window->lastImagesReport();
    // Thirteen image objects drawn (the fourteenth is a soft mask) and one inline image: every one written -- the spot
    // colour by the engine, which the composition has.
    CHECK(first.images.size() == 14);
    CHECK(first.written() == 14);
    CHECK(QDir(out).entryList(QDir::Files).size() == 14);
    // Again: the folder holds them; asked, and replaced.
    ui::MainWindow::setExportAnswerForTesting(std::nullopt, true, out);
    REQUIRE(product.window->exportImages(product.document()));
    waitUntil([&] { return !product.window->isCopying() && product.window->lastImagesReport().has_value(); });
    waitUntil([&] { return !product.window->isCopying(); });
    CHECK(product.window->lastImagesReport()->written() == 14);
    CHECK(QDir(out).entryList(QDir::Files).size() == 14);
}

TEST_CASE("export through the window: a document that does not permit copying refuses every export, the copy and the snapshot",
          "[exportproduct][A-74][S8-I-27]")
{
    Answers reset;
    Product product;
    ui::PageView* view = product.open("encrypted/owner-empty-user.pdf");
    const QString refused = ui::catalog::translateError(QStringLiteral("error.export.copyForbidden"), QString());
    const QString out = QDir(product.scratch.path()).filePath(QStringLiteral("out"));
    REQUIRE(QDir().mkpath(out));
    ui::MainWindow::setExportAnswerForTesting(choice(out), std::nullopt, out);

    // Stage 8 guide I-37 (A-139): each refusal told in the red banner at the top as well as on the status bar.
    ui::MessageBar* bar = product.window->messageBar();
    const QString told = ui::catalog::translate(ui::catalog::key::ExportsRefused).arg(refused);
    const core::Status pictures = product.window->exportPictures(product.document());
    REQUIRE_FALSE(pictures);
    CHECK(QLatin1String(pictures.error().messageKey) == QLatin1String("error.export.copyForbidden"));
    CHECK(bar->textFor(ui::MessageBar::Kind::CopyFailed) == told);
    bar->dismiss(ui::MessageBar::Kind::CopyFailed);
    const core::Status images = product.window->exportImages(product.document());
    REQUIRE_FALSE(images);
    CHECK(QLatin1String(images.error().messageKey) == QLatin1String("error.export.copyForbidden"));
    CHECK(bar->textFor(ui::MessageBar::Kind::CopyFailed) == told);
    CHECK(QDir(out).entryList(QDir::Files).isEmpty());

    // Stage 5's snapshot: nothing asked for, and said.
    QApplication::clipboard()->setText(QStringLiteral("before"));
    CHECK_FALSE(view->copyPermitted());
    CHECK_FALSE(view->takeSnapshot(QRect(40, 60, 200, 120)));
    product.settle();
    CHECK(product.window->statusBar()->message()->text() == refused);
    CHECK(QApplication::clipboard()->text() == QLatin1String("before"));

    // Stage 5's copy: the whole document selected, the copy refused by key, the clipboard as it was.
    REQUIRE(product.document()->selection() != nullptr);
    product.document()->selection()->selectAll();
    product.root->services().actions.dispatch(ActionId::EditCopy, core::KeyContext::Viewer);
    product.settle();
    CHECK(product.window->statusBar()->message()->text() == refused);
    CHECK(QApplication::clipboard()->text() == QLatin1String("before"));

    // The control: a document that permits copying gives the snapshot its picture.
    product.open("ordinary/mixed-page-sizes.pdf");
    CHECK(product.view->copyPermitted());
    CHECK(product.view->takeSnapshot(QRect(40, 60, 200, 120)));

    // I-37: an export that IS written takes the red banner down (the last action's slot).
    REQUIRE(bar->isShowing(ui::MessageBar::Kind::CopyFailed));
    REQUIRE(product.window->exportPictures(product.document()));
    waitUntil([&] { return !product.window->isExporting(); });
    CHECK_FALSE(product.window->lastPictureOutcome()->failed);
    CHECK_FALSE(bar->isShowing(ui::MessageBar::Kind::CopyFailed));
}
