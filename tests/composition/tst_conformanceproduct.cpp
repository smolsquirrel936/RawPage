// tst_conformanceproduct -- Stage 8 T10 (`Stage8-SaveExport-Plan.md` D8-18): the conformance report through the product
// -- the window's action, its own copy runner checking the document as a save would write it, a row leading the
// document's view to its page. Guide case A-64's product half (`Stage8-SaveExport-Testing-Guide.md` §5.12). Stage 8 T11
// (D8-19): a CONFORMING COPY through the window -- claimed and written; unclaimed and kept as an ordinary PDF, or not;
// a PDF/X copy with a colour to rewrite refused -- its dialog's and question's answers a case's (convention 16), the
// faces the composition's own resolver's.
//
// WHAT IT DOES NOT COVER (convention 19): the rules (`tst_conformance`); the dialog's own behaviour beyond what the
// window asks of it (`tst_conformancedialog`); the report shown to a person at 150 % -- nobody asked, the table is text.

#include <catch2/catch_test_macros.hpp>

#include "AnnotProduct.h"
#include "core/cmd/ActionRegistry.h"
#include "core/cmd/CommandJournal.h"
#include "core/cmd/commands/PageCommands.h"
#include "core/settings/Settings.h"
#include "pdf/ops/ConformanceChecker.h"
#include "ui/dialogs/ConformanceCopyDialog.h"
#include "ui/dialogs/ConformanceReportDialog.h"
#include "ui/shell/Catalog.h"
#include "ui/shell/MessageBar.h"
#include "ui/shell/DocumentWindow.h"
#include "ui/shell/MainWindow.h"
#include "ui/viewer/PageView.h"
#include "ui/viewer/ViewportController.h"

#include <QCryptographicHash>
#include <QElapsedTimer>
#include <QDir>
#include <QFile>
#include <QFileInfo>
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

TEST_CASE("conformance copy through the window: claimed and written, unclaimed kept or not as asked, a PDF/X colour refused",
          "[conformanceproduct][A-65]")
{
    struct Reset {
        ~Reset()
        {
            ui::MainWindow::setSaveAsAnswerForTesting({});
            ui::MainWindow::setConformanceAnswerForTesting(std::nullopt, std::nullopt);
        }
    } reset;
    Product product;
    core::ActionRegistry& actions = product.root->services().actions;
    CHECK_FALSE(actions.isEnabled(ActionId::SaveConformance));   // no document
    product.open("export/conform/good-a2b.pdf");
    // Offscreen with nobody to answer the dialog: disabled (convention 16).
    CHECK_FALSE(actions.isEnabled(ActionId::SaveConformance));

    QString proposed;
    QString target;
    ui::MainWindow::setSaveAsAnswerForTesting([&](const QString& path) -> std::optional<QString> {
        proposed = path;
        return target;
    });
    const auto make = [&](ConformanceTarget to, std::optional<bool> keep, const char* name) {
        target = QDir(product.scratch.path()).filePath(QLatin1String(name));
        QFile::remove(target);
        ui::MainWindow::setConformanceAnswerForTesting(ui::ConformanceCopyDialog::Choice{to, 150}, keep);
        REQUIRE(actions.isEnabled(ActionId::SaveConformance));
        REQUIRE(product.window->conformingCopy(product.document()));
        // The copy in memory, then -- claimed or kept -- its bytes written: until neither runs.
        waitUntil([&] { return !product.window->isCopying() && product.window->lastConformanceReport().has_value()
                               && product.window->lastConformanceReport()->conformance
                               && product.window->lastConformanceReport()->conformance->target == to; });
        waitUntil([&] { return !product.window->isCopying(); });
        product.settle();
    };

    // CLAIMED: the file written, conforming and claiming, the bar offering it; the tab as it was.
    ui::DocumentWindow* document = product.document();
    const QString own = document->path();
    const QByteArray file = digestOf(own);
    make(ConformanceTarget::PdfA2b, std::nullopt, "claimed.pdf");
    CHECK(proposed.endsWith(QStringLiteral("good-a2b (PDF-A-2b).pdf")));
    REQUIRE(product.window->lastConformanceReport()->claimed);
    REQUIRE(QFileInfo::exists(target));
    {
        QFile copy(target);
        REQUIRE(copy.open(QIODevice::ReadOnly));
        const QByteArray bytes = copy.readAll();
        auto checked = pdf::ops::ConformanceChecker::check(std::string_view(bytes.constData(), static_cast<std::size_t>(bytes.size())));
        REQUIRE(checked.hasValue());
        CHECK(checked.value().of(ConformanceTarget::PdfA2b)->conforms());
        CHECK(checked.value().of(ConformanceTarget::PdfA2b)->claimed);
    }
    CHECK(product.window->messageBar()->isShowing(ui::MessageBar::Kind::CopyWritten));
    CHECK(product.root->services().settings.get(core::keys::documents::conformanceTarget) == ConformanceTarget::PdfA2b);
    CHECK(product.document()->path() == own);
    CHECK(digestOf(own) == file);
    CHECK_FALSE(product.document()->isDirty());

    // NOT CLAIMED, NOT KEPT: optional content part 1 does not have -- nothing written, what is left said.
    product.open("export/conform/bad-optionalContent.pdf");
    make(ConformanceTarget::PdfA1b, false, "unkept.pdf");
    CHECK_FALSE(product.window->lastConformanceReport()->claimed);
    CHECK(product.window->lastConformanceReport()->conformance->count(QStringLiteral("optionalContent")) == 1);
    CHECK_FALSE(QFileInfo::exists(target));
    CHECK_FALSE(product.window->messageBar()->isShowing(ui::MessageBar::Kind::CopyFailed));   // I-37: not kept is the person's answer, not a failure

    // NOT CLAIMED, KEPT AS AN ORDINARY PDF: written, and claiming nothing at all.
    make(ConformanceTarget::PdfA1b, true, "ordinary.pdf");
    REQUIRE(QFileInfo::exists(target));
    {
        QFile copy(target);
        REQUIRE(copy.open(QIODevice::ReadOnly));
        const QByteArray bytes = copy.readAll();
        auto checked = pdf::ops::ConformanceChecker::check(std::string_view(bytes.constData(), static_cast<std::size_t>(bytes.size())));
        REQUIRE(checked.hasValue());
        for (const core::ConformanceReport& report : checked.value().reports) CHECK_FALSE(report.claimed);
    }

    // A PDF/X COPY WITH A COLOUR TO REWRITE: refused with the list, nothing written, even asked to keep it.
    product.open("export/conform/bad-colourNotCmyk.pdf");
    make(ConformanceTarget::PdfX1a, true, "refused.pdf");
    CHECK(product.window->lastConformanceReport()->conformance->count(QStringLiteral("colourNotCmyk")) >= 1);
    CHECK_FALSE(QFileInfo::exists(target));
    // Stage 8 guide I-37 (A-139): refused, and told in the red banner at the top.
    CHECK(product.window->messageBar()->textFor(ui::MessageBar::Kind::CopyFailed)
          == ui::catalog::translate(ui::catalog::key::ConformanceCopyColour).arg(QStringLiteral("PDF/X-1a")));

    // And a copy aimed at the file the first tab holds -- written or kept, it reaches the copy's own path -- refused, in
    // red too, and that file untouched.
    target = own;
    ui::MainWindow::setConformanceAnswerForTesting(ui::ConformanceCopyDialog::Choice{ConformanceTarget::PdfA2b, 150}, true);
    REQUIRE(product.window->conformingCopy(product.document()));
    waitUntil([&] { return !product.window->isCopying(); });
    product.settle();
    CHECK(product.window->messageBar()->textFor(ui::MessageBar::Kind::CopyFailed).contains(QStringLiteral("good-a2b.pdf")));
    CHECK(digestOf(own) == file);
}
