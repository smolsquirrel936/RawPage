// tst_conformanceproduct -- Stage 8 T10 (`Stage8-SaveExport-Plan.md` D8-18): the conformance report through the product
// -- the window's action, its own copy runner checking the document as a save would write it, a row leading the
// document's view to its page. Guide case A-64's product half (`Stage8-SaveExport-Testing-Guide.md` §5.12).
//
// WHAT IT DOES NOT COVER (convention 19): the rules (`tst_conformance`); the dialog's own behaviour beyond what the
// window asks of it (`tst_conformancedialog`); the report shown to a person at 150 % -- nobody asked, the table is text.

#include <catch2/catch_test_macros.hpp>

#include "AnnotProduct.h"
#include "core/cmd/ActionRegistry.h"
#include "core/cmd/CommandJournal.h"
#include "core/cmd/commands/PageCommands.h"
#include "core/settings/Settings.h"
#include "ui/dialogs/ConformanceReportDialog.h"
#include "ui/shell/DocumentWindow.h"
#include "ui/shell/MainWindow.h"
#include "ui/viewer/PageView.h"
#include "ui/viewer/ViewportController.h"

#include <QCryptographicHash>
#include <QElapsedTimer>
#include <QFile>
#include <QTableWidget>

#include <set>

using namespace rawpage;
using annot_product::Product;
using core::ActionId;
using core::ConformanceTarget;

namespace {

void waitUntil(const std::function<bool()>& done)
{
    QElapsedTimer timer;
    timer.start();
    while (!done() && timer.elapsed() < 120000) QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    REQUIRE(done());
}

QByteArray digestOf(const QString& path)
{
    QFile file(path);
    REQUIRE(file.open(QIODevice::ReadOnly));
    return QCryptographicHash::hash(file.readAll(), QCryptographicHash::Sha256).toHex();
}

} // namespace

TEST_CASE("conformance through the window: the setting's target, the unsaved document checked, a row to its page, nothing changed",
          "[conformanceproduct][A-64]")
{
    Product product;
    core::ActionRegistry& actions = product.root->services().actions;
    // With no document, nothing to check.
    CHECK_FALSE(actions.isEnabled(ActionId::SaveCheckConformance));
    product.open("export/conform/bad-annotationFlags.pdf");
    ui::DocumentWindow* document = product.document();
    // Offscreen too: the report asks nobody and blocks nothing.
    CHECK(actions.isEnabled(ActionId::SaveCheckConformance));

    // An UNSAVED duplicate of the page: its copy of the square is a second violation, on page 2, that only the document
    // as a save would write it has -- the file on disk has one.
    REQUIRE(document->journal()->run(std::make_unique<core::DuplicatePagesCommand>(std::vector<int>{0})));
    const QByteArray file = digestOf(document->path());
    const std::size_t history = document->journal()->historySize();

    product.root->services().settings.set(core::keys::documents::conformanceTarget, ConformanceTarget::PdfA1b);
    REQUIRE(product.window->checkConformance(document));
    ui::ConformanceReportDialog* report = product.window->conformanceReport();
    REQUIRE(report != nullptr);
    CHECK(report->target() == ConformanceTarget::PdfA1b);
    waitUntil([&] { return !report->isChecking(); });
    REQUIRE(report->current() != nullptr);

    // The file's one fault, on both pages now: the rule and nothing else, at page 1 and page 2.
    std::set<int> pages;
    for (const core::ConformanceViolation& v : report->current()->violations) {
        INFO(v.rule.toStdString());
        CHECK(v.rule == QStringLiteral("annotationFlags"));
        pages.insert(v.page);
    }
    CHECK(pages == std::set<int>{0, 1});
    REQUIRE(report->table()->rowCount() == 2);

    // The row on page 2 leads the view there.
    ui::PageView* view = document->view();
    REQUIRE(view != nullptr);
    view->goToPage(0);
    product.settle();
    REQUIRE(view->controller().currentPage() == 0);
    int second = -1;
    for (std::size_t i = 0; i < report->current()->violations.size(); ++i)
        if (report->current()->violations[i].page == 1) second = static_cast<int>(i);
    REQUIRE(second >= 0);
    report->chooseRow(second);
    product.settle();
    CHECK(view->controller().currentPage() == 1);

    // Another target chosen is the setting's.
    report->setTarget(ConformanceTarget::PdfX4);
    CHECK(product.root->services().settings.get(core::keys::documents::conformanceTarget) == ConformanceTarget::PdfX4);

    // Nothing changed: the file, the undo history, the unsaved state.
    CHECK(digestOf(document->path()) == file);
    CHECK(document->journal()->historySize() == history);
    CHECK(document->isDirty());

    // Asked again, one report: the old one goes.
    QPointer<ui::ConformanceReportDialog> first(report);
    REQUIRE(product.window->checkConformance(document));
    QCoreApplication::processEvents();
    CHECK(product.window->conformanceReport() != first.data());
    waitUntil([&] { return !product.window->conformanceReport()->isChecking(); });
    product.window->conformanceReport()->close();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
}
