// tst_printdialog -- Stage 8 T13 (`Stage8-SaveExport-Plan.md` D8-24, D8-25): the print dialog and `file.print`. Guide case
// A-79 (`Stage8-SaveExport-Testing-Guide.md` §5.15) -- the dialog's fields, the printers as `IPrinting` says, the preview
// drawn from the plan -- and A-80's widget half: `Ctrl+P` from the page, a pane and a text field; disabled with nobody to
// ask; refused by key where the document forbids printing; 150 dpi and said where it permits low quality only.
//
// WHAT IT DOES NOT COVER (convention 19): ink -- this fixture's rasterizer paints every page flat blue, so the preview is
// checked for WHERE each page lands, not what it shows; what a printed page carries and where its identity falls are
// `tests/composition/tst_printproduct.cpp`'s, over the engine (A-77, A-78, A-82); this machine's printers are a stand-in
// list here, `tests/platform/tst_printing.cpp` reads the real ones (A-81); a printer on paper is M-07's.

#include <catch2/catch_test_macros.hpp>

#include "core/cmd/ActionRegistry.h"
#include "core/doc/Permissions.h"
#include "tests/ui/ShellFixture.h"
#include "ui/dialogs/PrintDialog.h"
#include "ui/shell/Catalog.h"
#include "ui/shell/DocumentWindow.h"
#include "ui/shell/MainWindow.h"
#include "ui/shell/SidebarDock.h"
#include "ui/shell/StatusBar.h"
#include "ui/viewer/PageView.h"

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QRadioButton>

using namespace rawpage;
using ui::PrintDialog;

namespace {

struct Fixture : uitest::ShellFixture {};

template <typename T> T* child(QWidget& parent, const char* name)
{
    T* found = parent.findChild<T*>(QLatin1String(name));
    REQUIRE(found != nullptr);
    return found;
}

// The fixture has no wake handler, so the case pumps the scheduler itself (`ShellFixture::pumpTiles`, its back door named
// there): the preview's and the print's bands are delivered, and their `done`s run, only when it is pumped.
void waitUntil(uitest::ShellFixture& fixture, const std::function<bool()>& done, int milliseconds = 20000)
{
    QElapsedTimer timer;
    timer.start();
    while (!done() && timer.elapsed() < milliseconds) fixture.pumpTiles(50);
    REQUIRE(done());
}

platform::PrinterInfo office()
{
    platform::PrinterInfo out;
    out.name = QStringLiteral("Office Laser");
    out.isDefault = true;
    out.supportsDuplex = true;
    out.supportsColor = true;
    out.trays = {platform::PrinterTray{7, QStringLiteral("Automatically Select")}, platform::PrinterTray{260, QStringLiteral("Tray 2")}};
    out.dpi = 600;
    out.paperWidth = 612.0;
    out.paperHeight = 792.0;
    out.printableX = 18.0;
    out.printableY = 18.0;
    out.printableWidth = 576.0;
    out.printableHeight = 756.0;
    return out;
}

platform::PrinterInfo mono()
{
    platform::PrinterInfo out;
    out.name = QStringLiteral("Hallway Mono");
    out.dpi = 300;
    out.paperWidth = 595.0;
    out.paperHeight = 842.0;
    out.printableX = 12.0;
    out.printableY = 12.0;
    out.printableWidth = 571.0;
    out.printableHeight = 818.0;
    return out;
}

PrintDialog::Offer plainOffer()
{
    PrintDialog::Offer out;
    out.printers = {mono(), office()};
    out.document.shown.assign(5, core::PdfSize{612.0, 792.0});
    out.document.current = 1;
    out.comments = core::PrintComments::None;
    return out;
}

QString openable(const QTemporaryDir& directory, const QString& name)
{
    const QString path = QDir(directory.path()).filePath(name);
    QFile file(path);
    REQUIRE(file.open(QIODevice::WriteOnly));
    file.write("the fake backend decides, not these bytes");
    file.close();
    return QFileInfo(path).absoluteFilePath();
}

bool blue(const QImage& image, int x, int y)
{
    const QColor c = image.pixelColor(x, y);
    return c.red() == uitest::kFakeTileRed && c.green() == uitest::kFakeTileGreen && c.blue() == uitest::kFakeTileBlue;
}

bool white(const QImage& image, int x, int y)
{
    return image.pixelColor(x, y) == QColor(Qt::white);
}

// Every placement of `side` is blue inside its clip, a pixel in from each edge, and the paper is white a pixel out.
void checkPreview(const QImage& image, const core::PrintSide& side, int dpi)
{
    REQUIRE_FALSE(image.isNull());
    for (const core::PrintPlacement& placement : side.placements) {
        const core::PixelRect clip = core::toPixels(placement.clip, dpi);
        INFO("page " << placement.page + 1 << " clip " << clip.x << ", " << clip.y << " " << clip.width << " x " << clip.height);
        REQUIRE(clip.width > 4);
        REQUIRE(clip.height > 4);
        CHECK(blue(image, clip.x + clip.width / 2, clip.y + clip.height / 2));
        CHECK(blue(image, clip.x + 1, clip.y + 1));
        CHECK(blue(image, clip.x + clip.width - 2, clip.y + clip.height - 2));
        // White a pixel out -- unless that pixel is another page's: cells with no gutter touch.
        const auto outside = [&](int x, int y) {
            if (x < 0 || y < 0 || x >= image.width() || y >= image.height()) return;
            for (const core::PrintPlacement& other : side.placements) {
                const core::PixelRect r = core::toPixels(other.clip, dpi);
                if (x >= r.x && x < r.x + r.width && y >= r.y && y < r.y + r.height) return;
            }
            CHECK(white(image, x, y));
        };
        outside(clip.x - 2, clip.y + clip.height / 2);
        outside(clip.x + clip.width / 2, clip.y - 2);
        outside(clip.x + clip.width + 1, clip.y + clip.height / 2);
        outside(clip.x + clip.width / 2, clip.y + clip.height + 1);
    }
}

} // namespace

TEST_CASE("printdialog offers the printers, trays, two-sided and colour as IPrinting says", "[printdialog][A-79]")
{
    PrintDialog::Offer given = plainOffer();
    PrintDialog dialog(given);
    QComboBox* printer = child<QComboBox>(dialog, "printPrinter");
    QComboBox* tray = child<QComboBox>(dialog, "printTray");
    QComboBox* duplex = child<QComboBox>(dialog, "printDuplex");
    QCheckBox* grey = child<QCheckBox>(dialog, "printGrey");
    // The DEFAULT printer is chosen, not the first listed; the setting's comments are what the dialog opens on.
    CHECK(printer->count() == 2);
    CHECK(dialog.choice().printer == QLatin1String("Office Laser"));
    CHECK(dialog.choice().comments == core::PrintComments::None);
    // Its trays by the driver's names, after the printer's own choice; two-sided offered; colour allowed.
    REQUIRE(tray->count() == 3);
    CHECK(tray->itemText(1) == QLatin1String("Automatically Select"));
    CHECK(tray->itemText(2) == QLatin1String("Tray 2"));
    CHECK(tray->isEnabled());
    tray->setCurrentIndex(2);
    CHECK(dialog.choice().tray == 260);
    CHECK(duplex->isEnabled());
    duplex->setCurrentIndex(duplex->findData(static_cast<int>(core::DuplexFlip::ShortEdge)));
    CHECK(dialog.choice().spec.duplex == core::DuplexFlip::ShortEdge);
    CHECK(grey->isEnabled());
    CHECK_FALSE(dialog.choice().grey);
    // The plan is on THAT printer's paper: Letter, a quarter inch all round, 600 dpi.
    const auto planned = dialog.plan();
    REQUIRE(planned);
    CHECK(planned.value().sheet == core::PdfSize{612.0, 792.0});
    CHECK(planned.value().printable == core::SheetRect{18.0, 18.0, 576.0, 756.0});
    CHECK(planned.value().dpi == 600);
    CHECK(planned.value().duplex == core::DuplexFlip::ShortEdge);

    // A printer with no duplex and no colour: two-sided taken away, grey fixed, no trays to choose.
    printer->setCurrentIndex(printer->findText(QStringLiteral("Hallway Mono")));
    CHECK_FALSE(duplex->isEnabled());
    CHECK(dialog.choice().spec.duplex == core::DuplexFlip::OneSided);
    CHECK_FALSE(grey->isEnabled());
    CHECK(dialog.choice().grey);
    CHECK_FALSE(tray->isEnabled());
    const auto onMono = dialog.plan();
    REQUIRE(onMono);
    CHECK(onMono.value().sheet == core::PdfSize{595.0, 842.0});
    CHECK(onMono.value().dpi == 300);
    // ... and it is the one function the shell prints with, on the same choice.
    CHECK(PrintDialog::planFor(dialog.choice(), given).value().sides == onMono.value().sides);
}

TEST_CASE("printdialog the layout, pages and size fields make the spec, and a bad range disables Print", "[printdialog][A-79]")
{
    PrintDialog::Offer given = plainOffer();
    given.document.selected = {0, 3};
    PrintDialog dialog(given);
    QPushButton* print = nullptr;
    for (QPushButton* button : dialog.findChildren<QPushButton*>())
        if (button->text() == ui::catalog::translate(ui::catalog::key::PrintingPrint)) print = button;
    REQUIRE(print != nullptr);
    CHECK(print->isEnabled());
    CHECK_FALSE(child<QRadioButton>(dialog, "printPagesSelected")->isHidden());
    child<QRadioButton>(dialog, "printPagesRange")->setChecked(true);
    child<QLineEdit>(dialog, "printRange")->setText(QStringLiteral("4-2"));
    CHECK_FALSE(print->isEnabled());
    CHECK_FALSE(child<QLabel>(dialog, "printProblem")->isHidden());
    child<QLineEdit>(dialog, "printRange")->setText(QStringLiteral("2-5"));
    CHECK(print->isEnabled());
    QComboBox* parity = child<QComboBox>(dialog, "printParity");
    parity->setCurrentIndex(parity->findData(static_cast<int>(core::PageParity::Even)));
    child<QCheckBox>(dialog, "printReversed")->setChecked(true);
    const PrintDialog::Choice chosen = dialog.choice();
    CHECK(chosen.spec.pages == core::PrintPageSet::Range);
    CHECK(chosen.spec.parity == core::PageParity::Even);
    CHECK(chosen.spec.reversed);
    CHECK(core::choosePrintPages(chosen.spec, given.document).value() == std::vector<int>{1, 3});

    // Size is one page a side's; a booklet takes its binding instead.
    QComboBox* layout = child<QComboBox>(dialog, "printLayout");
    QComboBox* scaling = child<QComboBox>(dialog, "printScaling");
    QComboBox* binding = child<QComboBox>(dialog, "printBinding");
    CHECK(scaling->isEnabled());
    CHECK_FALSE(binding->isEnabled());
    scaling->setCurrentIndex(scaling->findData(static_cast<int>(core::PrintScaling::Percent)));
    CHECK(child<QWidget>(dialog, "printPercent")->isEnabled());
    layout->setCurrentIndex(layout->findData(-1));   // the booklet
    CHECK_FALSE(scaling->isEnabled());
    CHECK(binding->isEnabled());
    binding->setCurrentIndex(binding->findData(static_cast<int>(core::ImpositionBinding::Right)));
    CHECK(dialog.choice().spec.layout == core::PrintLayout::Booklet);
    CHECK(dialog.choice().spec.imposition.binding == core::ImpositionBinding::Right);
    layout->setCurrentIndex(layout->findData(4));
    CHECK(dialog.choice().spec.layout == core::PrintLayout::NUp);
    CHECK(dialog.choice().spec.imposition.perSheet == 4);

    // No printer installed: said, and Print disabled.
    PrintDialog::Offer none = plainOffer();
    none.printers.clear();
    PrintDialog empty(none);
    CHECK_FALSE(child<QLabel>(empty, "printProblem")->isHidden());
    CHECK(child<QLabel>(empty, "printProblem")->text() == ui::catalog::translate(ui::catalog::key::PrintingNoPrinter));
}

TEST_CASE("printdialog a document permitting low quality says so and plans at 150 dpi", "[printdialog][A-80]")
{
    PrintDialog::Offer given = plainOffer();
    given.dpiCap = core::kLowQualityDpi;
    PrintDialog dialog(given);
    QLabel* note = child<QLabel>(dialog, "printLowQuality");
    CHECK_FALSE(note->isHidden());
    CHECK(note->text() == ui::catalog::translate(ui::catalog::key::PrintingLowQuality).arg(150));
    CHECK(dialog.plan().value().dpi == 150);
    PrintDialog full(plainOffer());
    CHECK(child<QLabel>(full, "printLowQuality")->isHidden());
    CHECK(full.plan().value().dpi == 600);
}

TEST_CASE("printdialog the preview is the plan drawn small, side by side", "[printdialog][A-79]")
{
    Fixture fixture;
    ui::MainWindow window(fixture.services());
    window.openFiles({openable(fixture.directory, QStringLiteral("preview.pdf"))});
    ui::DocumentWindow* document = window.currentDocument();
    REQUIRE(document != nullptr);
    core::Result<PrintDialog::Offer> offered = window.printOffer(document);
    REQUIRE(offered);
    PrintDialog::Offer offer = std::move(offered).value();
    REQUIRE(offer.document.shown.size() == 3);
    offer.printers = {office()};
    PrintDialog dialog(offer);
    waitUntil(fixture, [&] { return !dialog.isPreviewing() && !dialog.previewImage().isNull(); });
    // One page a side: three sides, the first previewed -- the page fitted in the printable area, white round it.
    auto planned = dialog.plan();
    REQUIRE(planned);
    REQUIRE(planned.value().sides.size() == 3);
    CHECK(dialog.previewSides() == 3);
    CHECK(dialog.previewSide() == 0);
    const int dpi = dialog.previewDpi();
    CHECK(dpi > 0);
    const core::PixelRect sheet = core::toPixels(core::SheetRect{0, 0, planned.value().sheet.width, planned.value().sheet.height}, dpi);
    CHECK(dialog.previewImage().width() == sheet.width);
    CHECK(dialog.previewImage().height() == sheet.height);
    checkPreview(dialog.previewImage(), planned.value().sides[0], dpi);

    // Two a side: the plan's two cells, touching (no gutter), white round them.
    QComboBox* layout = child<QComboBox>(dialog, "printLayout");
    layout->setCurrentIndex(layout->findData(2));
    planned = dialog.plan();
    REQUIRE(planned);
    REQUIRE(planned.value().sides.size() == 2);
    REQUIRE(planned.value().sides[0].placements.size() == 2);
    waitUntil(fixture, [&] { return !dialog.isPreviewing() && dialog.previewImage().width() == core::toPixels(core::SheetRect{0, 0, planned.value().sheet.width, planned.value().sheet.height}, dialog.previewDpi()).width; });
    checkPreview(dialog.previewImage(), planned.value().sides[0], dialog.previewDpi());
    // The next side: page 3 alone in the first cell, the second empty.
    child<QPushButton>(dialog, "printNext")->click();
    CHECK(dialog.previewSide() == 1);
    waitUntil(fixture, [&] { return !dialog.isPreviewing(); });
    REQUIRE(planned.value().sides[1].placements.size() == 1);
    checkPreview(dialog.previewImage(), planned.value().sides[1], dialog.previewDpi());
    const core::PixelRect secondCell = core::toPixels(planned.value().sides[0].placements[1].clip, dialog.previewDpi());
    CHECK(white(dialog.previewImage(), secondCell.x + secondCell.width / 2, secondCell.y + secondCell.height / 2));
}

TEST_CASE("printdialog file.print is disabled with nobody to ask, and Ctrl+P reaches it from the page a pane and a text field",
          "[printdialog][A-80]")
{
    Fixture fixture;
    ui::MainWindow window(fixture.services());
    core::ActionRegistry& actions = fixture.actions;
    ui::MainWindow::setPrintAnswerForTesting(std::nullopt);
    REQUIRE(actions.isRegistered(core::ActionId::FilePrint));
    CHECK_FALSE(actions.isEnabled(core::ActionId::FilePrint));   // nothing open
    window.openFiles({openable(fixture.directory, QStringLiteral("print.pdf"))});
    window.show();
    ui::DocumentWindow* document = window.currentDocument();
    REQUIRE(document != nullptr);
    // A document, and still nobody to ask offscreen: disabled (convention 16), never a dialog nobody sees.
    CHECK_FALSE(actions.isEnabled(core::ActionId::FilePrint));

    struct Reset {
        ~Reset() { ui::MainWindow::setPrintAnswerForTesting(std::nullopt); }
    } reset;
    int run = 0;
    const auto answer = [&]() {
        PrintDialog::Choice choice;
        choice.outputFile = QDir(fixture.directory.path()).filePath(QStringLiteral("printed-%1.pdf").arg(++run));
        choice.outputDpi = 72;
        ui::MainWindow::setPrintAnswerForTesting(choice);
        return choice.outputFile;
    };
    const auto press = [&](QWidget* target) {
        QKeyEvent key(QEvent::KeyPress, Qt::Key_P, Qt::ControlModifier);
        key.ignore();
        QCoreApplication::sendEvent(target, &key);
        return key.isAccepted();
    };
    const auto printedBy = [&](QWidget* target) {
        const QString file = answer();
        CHECK(actions.isEnabled(core::ActionId::FilePrint));
        target->setFocus(Qt::OtherFocusReason);
        CHECK(press(target));
        waitUntil(fixture, [&] { return !window.isPrinting() && window.lastPrintOutcome().has_value(); });
        REQUIRE(window.lastPrintOutcome().has_value());
        CHECK_FALSE(window.lastPrintOutcome()->failed);
        CHECK(window.lastPrintOutcome()->sidesDone == 3);
        CHECK(QFileInfo(file).size() > 0);
        CHECK(window.statusBar()->message()->text()
              == ui::catalog::translate(ui::catalog::key::PrintingDone).arg(3).arg(QDir::toNativeSeparators(file)));
    };
    // From the page.
    INFO("the page");
    printedBy(document->view());
    // From a pane: a widget of the sidebar that takes the focus.
    QWidget* pane = nullptr;
    for (QWidget* each : window.sidebar()->findChildren<QWidget*>())
        if (each->isVisible() && each->focusPolicy() != Qt::NoFocus) {
            pane = each;
            break;
        }
    REQUIRE(pane != nullptr);
    INFO("a pane");
    printedBy(pane);
    // From a text field, which does not edit with Ctrl+P.
    auto* field = new QLineEdit(&window);
    field->show();
    INFO("a text field");
    printedBy(field);
}

TEST_CASE("printdialog a document that forbids printing is refused by key and nothing is printed", "[printdialog][A-80]")
{
    Fixture fixture;
    ui::MainWindow window(fixture.services());
    window.openFiles({openable(fixture.directory, QStringLiteral("forbidden.pdf"))});
    ui::DocumentWindow* document = window.currentDocument();
    REQUIRE(document != nullptr);
    core::DocumentRights forbidden;
    forbidden.print = false;
    forbidden.printHighQuality = false;
    fixture.backend.rightsOf[document->handle().id] = forbidden;
    struct Reset {
        ~Reset() { ui::MainWindow::setPrintAnswerForTesting(std::nullopt); }
    } reset;
    PrintDialog::Choice choice;
    choice.outputFile = QDir(fixture.directory.path()).filePath(QStringLiteral("never.pdf"));
    ui::MainWindow::setPrintAnswerForTesting(choice);
    const core::Status refused = window.printDocument(document);
    REQUIRE_FALSE(refused);
    CHECK(refused.error().messageKey == QLatin1String("error.print.forbidden"));
    CHECK_FALSE(window.isPrinting());
    CHECK_FALSE(QFileInfo::exists(choice.outputFile));
    CHECK(window.statusBar()->message()->text()
          == ui::catalog::translate(ui::catalog::key::PrintingRefused).arg(ui::catalog::translateError(QStringLiteral("error.print.forbidden"), QString())));

    // Low quality only: printed, and at 150 dpi however fine the printer -- the plan says so.
    core::DocumentRights low;
    low.printHighQuality = false;
    fixture.backend.rightsOf[document->handle().id] = low;
    core::Result<PrintDialog::Offer> offer = window.printOffer(document);
    REQUIRE(offer);
    CHECK(offer.value().dpiCap == core::kLowQualityDpi);
    choice.outputDpi = 600;
    CHECK(PrintDialog::planFor(choice, offer.value()).value().dpi == core::kLowQualityDpi);
}

TEST_CASE("printdialog the summary after is offered only where there is one, and its sheets follow the pages", "[printdialog][A-98]")
{
    // Stage 8 T17 (D8-29): `commenting/printComments` = `summary`. With no summary sheets offered -- nothing to summarize --
    // the choice is not in the list, and the setting asking for it opens on the document's comments as it prints them.
    PrintDialog::Offer bare = plainOffer();
    bare.comments = core::PrintComments::Summary;
    PrintDialog without(bare);
    QComboBox* comments = child<QComboBox>(without, "printComments");
    CHECK(comments->findData(static_cast<int>(core::PrintComments::Summary)) < 0);
    CHECK(without.choice().comments == core::PrintComments::AsPrinted);

    PrintDialog::Offer given = plainOffer();
    given.comments = core::PrintComments::Summary;
    given.summarySheets.assign(3, core::PdfSize{595.276, 841.89});
    PrintDialog dialog(given);
    comments = child<QComboBox>(dialog, "printComments");
    REQUIRE(comments->findData(static_cast<int>(core::PrintComments::Summary)) >= 0);
    CHECK(dialog.choice().comments == core::PrintComments::Summary);
    // The plan: the five pages, then the three summary sheets as pages 5, 6 and 7 past the document's own.
    const core::PrintPlan plan = dialog.plan().value();
    CHECK(plan.documentPages == 5);
    CHECK(plan.appendedPages == 3);
    CHECK(plan.pages == std::vector<int>{0, 1, 2, 3, 4, 5, 6, 7});
    REQUIRE(plan.sides.size() == 8);
    CHECK(plan.sides[5].placements.front().page == 5);
    // A range takes the document's pages; the summary follows whatever is chosen.
    PrintDialog::Choice choice = dialog.choice();
    choice.spec.pages = core::PrintPageSet::Range;
    choice.spec.range = QStringLiteral("2");
    const core::PrintPlan ranged = PrintDialog::planFor(choice, given).value();
    CHECK(ranged.pages == std::vector<int>{1, 5, 6, 7});
    // And none: the same offer, the summary not chosen, the five pages alone.
    choice.comments = core::PrintComments::AsPrinted;
    choice.spec.pages = core::PrintPageSet::All;
    CHECK(PrintDialog::planFor(choice, given).value().pages == std::vector<int>{0, 1, 2, 3, 4});
}
