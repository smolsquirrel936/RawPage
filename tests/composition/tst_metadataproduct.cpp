// tst_metadataproduct -- Stage 8 T5 through the PRODUCT (`Stage8-SaveExport-Plan.md` D8-9, D8-10): `app::CompositionRoot`
// and `ui::MainWindow` as `main.cpp` builds them, the shipped backend and its engine. Guide case A-38 -- Revert after ten
// mixed commands leaves the tab as a fresh open would, every page drawn the same, no undo, no recovery files, the page and
// the zoom kept; *No* changes nothing; a file changed on disk is said before the question and a file gone is said with
// none -- and A-36's product half: a save through the window writes the clock's date, and the dialog's facts say it
// (`Stage8-SaveExport-Testing-Guide.md` §5.7).
//
// WHAT IT DOES NOT COVER (convention 19). The question is answered by the case (`MainWindow::RevertAsk`), never by a
// message box -- offscreen nobody can be asked, which is why `file.revert` is disabled there (`tests/ui`); that a person
// sees the box and its text is M-01's. The dialog's fields are `tests/ui/tst_metadatadialog.cpp`'s.

#include <catch2/catch_test_macros.hpp>

#include "AnnotProduct.h"
#include "core/cmd/CommandJournal.h"
#include "core/cmd/commands/MetadataCommands.h"
#include "core/cmd/commands/PageCommands.h"
#include "core/doc/Document.h"
#include "ui/shell/Catalog.h"
#include "ui/shell/DocumentWindow.h"
#include "ui/shell/MainWindow.h"
#include "ui/viewer/PageView.h"
#include "ui/viewer/ViewportController.h"

#include <QDir>
#include <QDirIterator>
#include <QFile>

#include <memory>
#include <vector>

using namespace rawpage;
using annot_product::Product;

namespace {

// Every file under the product's recovery root.
QStringList recoveryFiles(Product& product)
{
    QStringList out;
    QDirIterator it(QDir(product.scratch.path()).filePath(QStringLiteral("recovery")), QDir::Files | QDir::Hidden,
                    QDirIterator::Subdirectories);
    while (it.hasNext()) out << it.next();
    return out;
}

std::vector<QImage> everyPage(Product& product)
{
    product.view = product.window->currentView();
    REQUIRE(product.view != nullptr);
    product.settle();
    std::vector<QImage> pages;
    for (int i = 0; i < product.view->pageCount(); ++i) pages.push_back(product.page(i, true));
    return pages;
}

int pixelsDiffering(const QImage& a, const QImage& b)
{
    if (a.size() != b.size()) return a.width() * a.height() + 1;
    int differing = 0;
    for (int y = 0; y < a.height(); ++y) {
        const QRgb* x = reinterpret_cast<const QRgb*>(a.constScanLine(y));
        const QRgb* z = reinterpret_cast<const QRgb*>(b.constScanLine(y));
        for (int i = 0; i < a.width(); ++i) differing += x[i] != z[i] ? 1 : 0;
    }
    return differing;
}

} // namespace

TEST_CASE("revert after ten mixed commands leaves the tab as a fresh open would", "[metadataproduct][A-38]")
{
    Product product;
    product.open("assembly/refs-every-kind.pdf");
    ui::DocumentWindow* document = product.document();
    const int pages = document->pageCount();
    REQUIRE(pages >= 6);
    // The zoom first: revert keeps it, so a fresh open's pages are compared at the same scale.
    product.view->setZoom(core::render::Zoom::percent(150));
    product.settle();
    const std::vector<QImage> fresh = everyPage(product);

    // Ten commands of five kinds.
    core::CommandJournal* journal = document->journal();
    REQUIRE(journal->run(std::make_unique<core::RotatePageCommand>(0, 90)));
    REQUIRE(journal->run(std::make_unique<core::RotatePageCommand>(2, 180)));
    REQUIRE(product.window->movePagesTo(document, {1}, pages));
    REQUIRE(product.window->movePagesTo(document, {4}, 0));
    REQUIRE(product.window->duplicatePages(document, {3}));
    REQUIRE(product.window->deletePages(document, {5}));
    core::MetadataEdit title;
    title.fields = {{core::Metadata::Field::Title, QStringLiteral("Never saved")}};
    REQUIRE(product.window->runMetadataCommand(document, std::make_unique<core::EditMetadataCommand>(title)));
    REQUIRE(journal->run(std::make_unique<core::RotatePageCommand>(3, 270)));
    core::MetadataEdit custom;
    custom.custom = std::vector<core::InfoEntry>{{QStringLiteral("Draft"), QStringLiteral("yes")}};
    REQUIRE(product.window->runMetadataCommand(document, std::make_unique<core::EditMetadataCommand>(custom)));
    REQUIRE(product.window->movePagesTo(document, {0}, 2));
    REQUIRE(journal->historySize() == 10);
    REQUIRE(document->isDirty());

    product.view = product.window->currentView();
    product.view->goToPage(3);
    product.settle();
    const int page = product.view->controller().currentPage();
    const core::render::Zoom zoom = product.view->controller().zoom();
    const QStringList journaled = recoveryFiles(product);
    REQUIRE_FALSE(journaled.isEmpty());   // the commands were journaled, which revert must end

    SECTION("No changes nothing")
    {
        QString asked;
        const core::Status refused = product.window->revertDocument(document, [&asked](const QString& text) {
            asked = text;
            return std::optional<bool>(false);
        });
        REQUIRE_FALSE(refused);
        CHECK(QString(refused.error().messageKey) == QStringLiteral("error.revert.cancelled"));
        CHECK_FALSE(asked.isEmpty());
        CHECK(product.document() == document);
        CHECK(document->isDirty());
        CHECK(journal->historySize() == 10);
        CHECK(recoveryFiles(product) == journaled);
        // A changed file is said in the question's own text; this one is not changed.
        CHECK_FALSE(asked.contains(ui::catalog::translate(ui::catalog::key::RevertChanged)));
    }
    SECTION("Yes: the file as it is on disk, no undo, no recovery files, the page and the zoom kept")
    {
        REQUIRE(product.window->revertDocument(document, [](const QString&) { return std::optional<bool>(true); }));
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        ui::DocumentWindow* reverted = product.document();
        REQUIRE(reverted != nullptr);
        CHECK(reverted->pageCount() == pages);
        CHECK_FALSE(reverted->isDirty());
        REQUIRE(reverted->journal() != nullptr);
        CHECK(reverted->journal()->historySize() == 0);
        CHECK_FALSE(reverted->journal()->canUndo());
        CHECK(reverted->journal()->document().metadata().title != QStringLiteral("Never saved"));
        for (const QString& file : journaled) CHECK_FALSE(QFile::exists(file));
        CHECK(product.window->documentCount() == 1);

        const std::vector<QImage> again = everyPage(product);
        REQUIRE(again.size() == fresh.size());
        for (std::size_t i = 0; i < fresh.size(); ++i) {
            INFO("page " << i);
            CHECK(pixelsDiffering(fresh[i], again[i]) == 0);
        }
        CHECK(product.view->controller().zoom() == zoom);
        CHECK(product.view->controller().currentPage() == page);
    }
}

TEST_CASE("revert says a file changed on disk before the question, and a file gone with no question", "[metadataproduct][A-38]")
{
    Product product;
    product.open("assembly/refs-every-kind.pdf");
    ui::DocumentWindow* document = product.document();
    REQUIRE(document->journal()->run(std::make_unique<core::RotatePageCommand>(0, 90)));

    SECTION("changed: said first, and what is there now is loaded")
    {
        QByteArray other;
        {
            QFile file(test_oracle::corpusPath("assembly/odd-count-9.pdf"));
            REQUIRE(file.open(QIODevice::ReadOnly));
            other = file.readAll();
        }
        REQUIRE_FALSE(other.isEmpty());
        {
            QFile file(product.openedPath);
            REQUIRE(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
            REQUIRE(file.write(other) == other.size());
        }
        QString asked;
        REQUIRE(product.window->revertDocument(document, [&asked](const QString& text) {
            asked = text;
            return std::optional<bool>(true);
        }));
        const QString changed = ui::catalog::translate(ui::catalog::key::RevertChanged);
        REQUIRE(asked.contains(changed));
        CHECK(asked.indexOf(changed) < asked.indexOf(ui::catalog::translate(ui::catalog::key::RevertQuestion).left(12)));
        CHECK(product.document()->pageCount() == 9);   // what is on disk now
    }
    SECTION("gone: said, nothing asked, the tab as it was")
    {
        REQUIRE(QFile::remove(product.openedPath));
        bool asked = false;
        const core::Status refused = product.window->revertDocument(document, [&asked](const QString&) {
            asked = true;
            return std::optional<bool>(true);
        });
        REQUIRE_FALSE(refused);
        CHECK(QString(refused.error().messageKey) == QStringLiteral("error.revert.gone"));
        CHECK_FALSE(asked);
        CHECK(product.document() == document);
        CHECK(document->isDirty());
    }
}

TEST_CASE("a save through the window writes the date it was made, and the properties say it", "[metadataproduct][A-36]")
{
    Product product;
    product.open("export/meta-agree.pdf");
    ui::DocumentWindow* document = product.document();
    core::MetadataEdit edit;
    edit.fields = {{core::Metadata::Field::Title, QStringLiteral("Through the window")}};
    REQUIRE(product.window->runMetadataCommand(document, std::make_unique<core::EditMetadataCommand>(edit)));
    const QDateTime before = QDateTime::currentDateTime().addSecs(-2);
    REQUIRE(document->save());
    const QDateTime after = QDateTime::currentDateTime().addSecs(2);
    const ui::DocumentPropertiesDialog::Properties properties = product.window->documentProperties();
    CHECK(properties.info.title == QStringLiteral("Through the window"));
    const std::optional<QDateTime> modified = core::Metadata::parseDate(properties.info.modificationDate);
    REQUIRE(modified.has_value());
    CHECK(*modified >= before);
    CHECK(*modified <= after);
    const std::optional<QDateTime> xmp = core::Metadata::parseXmpDate(properties.info.fromXmp(core::Metadata::Field::Modified).value_or(QString()));
    REQUIRE(xmp.has_value());
    CHECK(xmp->toMSecsSinceEpoch() == modified->toMSecsSinceEpoch());
    CHECK(properties.info.disagreements().empty());
}
