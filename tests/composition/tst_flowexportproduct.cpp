// tst_flowexportproduct -- Stage 8 T14 (`Stage8-SaveExport-Plan.md` D8-26, D8-25): text, HTML and RTF out through the
// product -- the window's three actions, the pages' text read on the composition's render thread, the window's copy runner
// writing, the setting written back, the questions a case answers (convention 16). Guide cases A-83 ... A-86's product
// halves (`Stage8-SaveExport-Testing-Guide.md` §5.16). Stage 8 T16 (D8-27, D8-33): Excel and PowerPoint the same way --
// `export.excel` a sheet per table or per page, the choice written back to `convertFrom/excelSheetPerPage`, a document
// with no table said so; `export.powerPoint` a slide per page -- guide A-92 and A-93's product halves (§5.18).
//
// WHAT IT DOES NOT COVER (convention 19): what the files SAY -- how well they read against the corpus labels -- is
// `tools/export-fidelity/score.py`'s over `tst_flowexport`'s files (`render.flowexport.score`), and each writer's rules
// are `tst_flowdocument`'s; the dialog's own widgets are answered past here, and a person opening the files in Firefox and
// Word is M-06's step 4; and the
// owner password -- offscreen nobody is asked for one, so the document refused here is `owner-empty-user.pdf`.

#include <catch2/catch_test_macros.hpp>

#include "AnnotProduct.h"
#include "core/cmd/ActionRegistry.h"
#include "core/cmd/CommandJournal.h"
#include "core/cmd/commands/PageCommands.h"
#include "core/settings/Settings.h"
#include "ui/dialogs/TextExportDialog.h"
#include "ui/shell/Catalog.h"
#include "ui/shell/DocumentWindow.h"
#include "ui/dialogs/ExportProgressDialog.h"
#include "ui/shell/MainWindow.h"
#include "ui/shell/MessageBar.h"
#include "ui/shell/StatusBar.h"

#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QLabel>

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

QString readAll(const QString& path)
{
    QFile file(path);
    REQUIRE(file.open(QIODevice::ReadOnly));
    return QString::fromUtf8(file.readAll());
}

ui::TextExportDialog::Choice choice(const QString& path, bool layout = false, bool beside = false, bool sheetPerPage = false)
{
    ui::TextExportDialog::Choice out;
    out.sheetPerPage = sheetPerPage;
    out.pages = ui::TextExportDialog::Pages::All;
    out.path = path;
    out.layoutPreserving = layout;
    out.picturesBeside = beside;
    return out;
}

struct Answers {
    ~Answers() { ui::MainWindow::setFlowExportAnswerForTesting(std::nullopt, std::nullopt); }
};

} // namespace

TEST_CASE("text export through the window: each format written, the switch written back, a replace asked",
          "[flowexportproduct][A-84][A-85][A-86]")
{
    Answers reset;
    Product product;
    core::ActionRegistry& actions = product.root->services().actions;
    ui::MainWindow::setFlowExportAnswerForTesting(std::nullopt, std::nullopt);
    product.open("export/report.pdf");
    ui::DocumentWindow* document = product.document();
    // Offscreen and unanswered: nobody to ask, and the actions say so by being disabled (convention 16).
    for (const ActionId id : {ActionId::ExportText, ActionId::ExportHtml, ActionId::ExportRtf}) CHECK_FALSE(actions.isEnabled(id));
    const QString text = QDir(product.scratch.path()).filePath(QStringLiteral("report.txt"));
    ui::MainWindow::setFlowExportAnswerForTesting(choice(text, true), std::nullopt);
    for (const ActionId id : {ActionId::ExportText, ActionId::ExportHtml, ActionId::ExportRtf}) CHECK(actions.isEnabled(id));

    // PLAIN TEXT, the layout kept: a page a form feed, and the switch the settings' now.
    REQUIRE(product.window->exportFlow(document, core::FlowFormat::Text));
    CHECK(product.window->isExportingFlow());
    CHECK_FALSE(actions.isEnabled(ActionId::ExportHtml));   // one run at a time
    waitUntil([&] { return !product.window->isExportingFlow(); });
    REQUIRE(product.window->lastFlowReport().has_value());
    CHECK(product.window->lastFlowReport()->pages == document->pageCount());
    CHECK(product.root->services().settings.get(core::keys::convertFrom::textLayoutPreserving));
    const QString kept = readAll(text);
    CHECK(kept.count(QChar(0x0C)) == document->pageCount() - 1);
    CHECK(kept.contains(QStringLiteral("\r\n")));
    CHECK(product.window->statusBar()->message()->text().startsWith(ui::catalog::translate(ui::catalog::key::ExportsFlowDone)
                                                                         .arg(QDir::toNativeSeparators(text))
                                                                         .arg(document->pageCount())));

    // THE SAME NAME AGAIN: asked -- answered no, nothing written and nothing painted red; answered yes, replaced. Since
    // Stage 8 guide I-55 it is asked BEFORE a page is read, so a no starts no run at all, and with a person (not this
    // answer) the dialog comes back -- which this case cannot reach offscreen (convention 19): M-06's re-walk does.
    ui::MainWindow::setFlowExportAnswerForTesting(choice(text, false), false);
    const core::Status declined = product.window->exportFlow(document, core::FlowFormat::Text);
    REQUIRE_FALSE(declined);
    CHECK(QLatin1String(declined.error().messageKey) == QLatin1String("error.export.cancelled"));
    CHECK_FALSE(product.window->isExportingFlow());   // no page read, no run
    CHECK((product.window->flowProgress() == nullptr || product.window->flowProgress()->state() != ui::ExportProgressDialog::State::Working));
    CHECK(readAll(text) == kept);
    CHECK_FALSE(product.window->messageBar()->isShowing(ui::MessageBar::Kind::CopyFailed));
    CHECK(product.window->statusBar()->message()->text() == ui::catalog::translateError(QStringLiteral("error.export.cancelled"), QString()));
    ui::MainWindow::setFlowExportAnswerForTesting(choice(text, false), true);
    REQUIRE(product.window->exportFlow(document, core::FlowFormat::Text));
    waitUntil([&] { return !product.window->isExportingFlow(); });
    const QString reading = readAll(text);
    CHECK(reading != kept);
    CHECK_FALSE(reading.contains(QChar(0x0C)));   // reading order: no page feeds
    CHECK_FALSE(product.root->services().settings.get(core::keys::convertFrom::textLayoutPreserving));

    // HTML, its pictures in a folder beside it: the picture the report draws, a file of its own.
    const QString html = QDir(product.scratch.path()).filePath(QStringLiteral("report.html"));
    ui::MainWindow::setFlowExportAnswerForTesting(choice(html, false, true), std::nullopt);
    REQUIRE(product.window->exportFlow(document, core::FlowFormat::Html));
    waitUntil([&] { return !product.window->isExportingFlow(); });
    REQUIRE(product.window->lastFlowReport().has_value());
    CHECK(product.window->lastFlowReport()->pictures == 1);
    CHECK(product.window->lastFlowReport()->picturesRefused.isEmpty());
    const QString page = readAll(html);
    CHECK(page.startsWith(QStringLiteral("<!DOCTYPE html>")));
    CHECK_FALSE(page.contains(QStringLiteral("<script"), Qt::CaseInsensitive));
    CHECK(page.contains(QStringLiteral("src=\"report_files/picture-001.jpg\"")));
    CHECK(QFileInfo(QDir(product.scratch.path()).filePath(QStringLiteral("report_files/picture-001.jpg"))).size() > 0);

    // RTF: seven bits and the document's text.
    const QString rtf = QDir(product.scratch.path()).filePath(QStringLiteral("report.rtf"));
    ui::MainWindow::setFlowExportAnswerForTesting(choice(rtf), std::nullopt);
    REQUIRE(product.window->exportFlow(document, core::FlowFormat::Rtf));
    waitUntil([&] { return !product.window->isExportingFlow(); });
    QFile file(rtf);
    REQUIRE(file.open(QIODevice::ReadOnly));
    const QByteArray bytes = file.readAll();
    CHECK(bytes.startsWith("{\\rtf1"));
    int high = 0;
    for (const char c : bytes) high += static_cast<unsigned char>(c) >= 0x80 ? 1 : 0;
    CHECK(high == 0);
    CHECK(product.window->lastFlowReport()->pictures == 1);
}

TEST_CASE("text export through the window: a command while the pages are read refuses it", "[flowexportproduct][A-83]")
{
    Answers reset;
    Product product;
    product.open("export/report.pdf");
    ui::DocumentWindow* document = product.document();
    const QString text = QDir(product.scratch.path()).filePath(QStringLiteral("changed.txt"));
    ui::MainWindow::setFlowExportAnswerForTesting(choice(text), std::nullopt);
    REQUIRE(product.window->exportFlow(document, core::FlowFormat::Text));
    // Before the pump hands the read pages back: a page deleted, so the text read is no longer the document's.
    REQUIRE(document->journal()->run(std::make_unique<core::DeletePagesCommand>(std::vector<int>{0})));
    waitUntil([&] { return !product.window->isExportingFlow(); });
    CHECK_FALSE(QFileInfo::exists(text));
    CHECK(product.window->messageBar()->textFor(ui::MessageBar::Kind::CopyFailed)
          == ui::catalog::translate(ui::catalog::key::ExportsRefused)
                 .arg(ui::catalog::translateError(QStringLiteral("error.pages.documentChanged"), QString())));
    // The control: the same export, nothing run between, is written.
    REQUIRE(product.window->exportFlow(document, core::FlowFormat::Text));
    waitUntil([&] { return !product.window->isExportingFlow(); });
    CHECK(QFileInfo::exists(text));
}

TEST_CASE("text export through the window: a document that does not permit copying refuses all five", "[flowexportproduct][A-83][D8-25]")
{
    Answers reset;
    Product product;
    product.open("encrypted/owner-empty-user.pdf");
    const QString text = QDir(product.scratch.path()).filePath(QStringLiteral("refused.txt"));
    ui::MainWindow::setFlowExportAnswerForTesting(choice(text), std::nullopt);
    for (const core::FlowFormat format : {core::FlowFormat::Text, core::FlowFormat::Html, core::FlowFormat::Rtf, core::FlowFormat::Xlsx,
                                          core::FlowFormat::Pptx}) {
        const core::Status refused = product.window->exportFlow(product.document(), format);
        REQUIRE_FALSE(refused);
        CHECK(QLatin1String(refused.error().messageKey) == QLatin1String("error.export.copyForbidden"));
        CHECK_FALSE(product.window->isExportingFlow());
    }
    CHECK_FALSE(QFileInfo::exists(text));
}

TEST_CASE("excel and powerpoint export through the window: sheets, the switch written back, slides", "[flowexportproduct][A-92][A-93]")
{
    Answers reset;
    Product product;
    core::ActionRegistry& actions = product.root->services().actions;
    ui::MainWindow::setFlowExportAnswerForTesting(std::nullopt, std::nullopt);
    product.open("export/invoice.pdf");
    ui::DocumentWindow* document = product.document();
    for (const ActionId id : {ActionId::ExportExcel, ActionId::ExportPowerPoint}) CHECK_FALSE(actions.isEnabled(id));   // convention 16
    const QString tables = QDir(product.scratch.path()).filePath(QStringLiteral("invoice.xlsx"));
    ui::MainWindow::setFlowExportAnswerForTesting(choice(tables), std::nullopt);
    for (const ActionId id : {ActionId::ExportExcel, ActionId::ExportPowerPoint}) CHECK(actions.isEnabled(id));

    // A SHEET PER TABLE: the invoice's three, and the switch written back.
    product.root->services().settings.set(core::keys::convertFrom::excelSheetPerPage, true);
    REQUIRE(product.window->exportFlow(document, core::FlowFormat::Xlsx));
    waitUntil([&] { return !product.window->isExportingFlow(); });
    REQUIRE(product.window->lastFlowReport().has_value());
    CHECK(product.window->lastFlowReport()->sheets == 3);
    CHECK(product.window->lastFlowReport()->tablesFound);
    CHECK_FALSE(product.root->services().settings.get(core::keys::convertFrom::excelSheetPerPage));
    QFile workbook(tables);
    REQUIRE(workbook.open(QIODevice::ReadOnly));
    CHECK(workbook.read(2) == QByteArray("PK"));
    CHECK(QFileInfo(tables).size() == product.window->lastFlowReport()->bytes);

    // A SHEET PER PAGE, written back the other way.
    const QString pages = QDir(product.scratch.path()).filePath(QStringLiteral("invoice-pages.xlsx"));
    ui::MainWindow::setFlowExportAnswerForTesting(choice(pages, false, false, true), std::nullopt);
    REQUIRE(product.window->exportFlow(document, core::FlowFormat::Xlsx));
    waitUntil([&] { return !product.window->isExportingFlow(); });
    CHECK(product.window->lastFlowReport()->sheets == document->pageCount());
    CHECK(product.root->services().settings.get(core::keys::convertFrom::excelSheetPerPage));

    // POWERPOINT: a slide per page, a box per piece of a line, the backdrop drawn.
    const QString slides = QDir(product.scratch.path()).filePath(QStringLiteral("invoice.pptx"));
    ui::MainWindow::setFlowExportAnswerForTesting(choice(slides), std::nullopt);
    REQUIRE(product.window->exportFlow(document, core::FlowFormat::Pptx));
    waitUntil([&] { return !product.window->isExportingFlow(); });
    REQUIRE(product.window->lastFlowReport().has_value());
    CHECK(product.window->lastFlowReport()->slides == document->pageCount());
    CHECK(product.window->lastFlowReport()->boxes > 0);
    CHECK(product.window->lastFlowReport()->picturesRefused.isEmpty());
    CHECK(product.window->lastFlowReport()->picturesLeft == 0);
    CHECK(product.window->lastFlowReport()->pictures == document->pageCount());   // a backdrop behind every slide
    CHECK(QFileInfo(slides).size() == product.window->lastFlowReport()->bytes);
}

TEST_CASE("excel export through the window: a document with no table is written a sheet per page, and said", "[flowexportproduct][A-92]")
{
    Answers reset;
    Product product;
    product.open("ordinary/columns-two.pdf");
    ui::DocumentWindow* document = product.document();
    const QString book = QDir(product.scratch.path()).filePath(QStringLiteral("columns.xlsx"));
    ui::MainWindow::setFlowExportAnswerForTesting(choice(book), std::nullopt);
    REQUIRE(product.window->exportFlow(document, core::FlowFormat::Xlsx));
    waitUntil([&] { return !product.window->isExportingFlow(); });
    REQUIRE(product.window->lastFlowReport().has_value());
    CHECK_FALSE(product.window->lastFlowReport()->tablesFound);
    CHECK(product.window->lastFlowReport()->sheets == document->pageCount());
    CHECK(product.window->statusBar()->message()->text().contains(ui::catalog::translate(ui::catalog::key::ExportsFlowNoTables)));
    // The control: a document with tables is not told so.
    product.open("export/invoice.pdf");
    REQUIRE(product.window->exportFlow(product.document(), core::FlowFormat::Xlsx));
    waitUntil([&] { return !product.window->isExportingFlow(); });
    CHECK_FALSE(product.window->statusBar()->message()->text().contains(ui::catalog::translate(ui::catalog::key::ExportsFlowNoTables)));
}
