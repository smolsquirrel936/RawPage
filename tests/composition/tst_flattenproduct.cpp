// tst_flattenproduct -- Stage 8 T6 through the PRODUCT (`Stage8-SaveExport-Plan.md` D8-11): `app::CompositionRoot` and
// `ui::MainWindow` as `main.cpp` builds them, the shipped backend and its engine. Guide case A-44: a flatten made through its
// dialog -- the view's hidden ones handed to it by the window -- then every page as the SCREEN shows it against the same
// page of the saved file reopened in a tab of its own: 0 pixels (`Stage8-SaveExport-Testing-Guide.md` §5.8).
//
// WHAT IT DOES NOT COVER (convention 19). The dialog is never `exec()`d: its OK (`tryAccept`) and the window's runner are
// called, which the action reaches. Which annotations go is `tests/unit/tst_flatten.cpp`'s; that a flattened page draws as
// the page did before is `tests/render/tst_flattenengine.cpp`'s (A-40). `qpdf`'s half is CI's, over the files the unit
// cases keep.

#include <catch2/catch_test_macros.hpp>

#include "AnnotProduct.h"
#include "core/cmd/CommandJournal.h"
#include "core/cmd/commands/FlattenCommands.h"
#include "core/doc/AnnotationStore.h"
#include "core/doc/Document.h"
#include "core/settings/Settings.h"
#include "ui/dialogs/FlattenDialog.h"
#include "ui/shell/DocumentWindow.h"
#include "ui/shell/MainWindow.h"

#include <QCheckBox>
#include <QDir>

#include <vector>

using namespace rawpage;
using annot_product::Product;

namespace {

std::vector<QImage> everyPage(Product& product)
{
    product.view = product.window->currentView();
    REQUIRE(product.view != nullptr);
    product.settle();
    std::vector<QImage> pages;
    for (int i = 0; i < product.view->pageCount(); ++i) pages.push_back(product.page(i, true));
    return pages;
}

} // namespace

TEST_CASE("a flatten through its dialog: the screen shows what the saved file draws", "[flattenproduct][A-44]")
{
    for (const char* fixture : {"export/flatten-annots.pdf", "export/flatten-fields.pdf"}) {
        INFO(fixture);
        Product product;
        product.open(fixture);
        ui::DocumentWindow* document = product.document();
        const int pages = document->pageCount();

        // The window hands the dialog what its view's layers hide: the label's layer-off annotation, where there is one.
        const std::vector<core::AnnotationId> hidden = product.window->hiddenByLayer(document);
        if (QString::fromLatin1(fixture).contains(QStringLiteral("annots")))
            CHECK(std::find(hidden.begin(), hidden.end(), core::AnnotationId::ofObject(21)) != hidden.end());
        ui::FlattenDialog dialog(0, pages, hidden, core::FlattenTargets::Both, product.window.get());
        REQUIRE(dialog.tryAccept());
        REQUIRE(product.window->runFlattenCommand(document, dialog.takeCommand()));
        CHECK(document->isDirty());
        CHECK(document->journal()->historySize() == 1);
        const std::vector<QImage> shown = everyPage(product);

        const QString target = QDir(product.scratch.path()).filePath(QStringLiteral("flattened.pdf"));
        REQUIRE(document->saveACopy(target));
        product.openFile(target);
        const std::vector<QImage> saved = everyPage(product);
        REQUIRE(saved.size() == shown.size());
        for (std::size_t i = 0; i < shown.size(); ++i) {
            INFO("page " << i + 1);
            CHECK(shown[i] == saved[i]);
        }
    }
}

// Stage 8 guide A-140's shell half (`Stage8-SaveExport-Testing-Guide.md` §5.8): the window opens the dialog on
// `documents/flattenTargets` and writes back what was ticked when OK is pressed -- the path `save.flatten` takes, `exec()`
// apart. WHAT IT DOES NOT COVER (convention 19): `exec()` and the OK button reaching `tryAccept` (A-44's bound, above);
// a Preferences page showing the row is the generated page's, `tests/ui/tst_recoverydialog.cpp` naming every Documents row.
TEST_CASE("a flatten's dialog opens on documents/flattenTargets and OK writes back what was ticked", "[flattenproduct][A-140]")
{
    Product product;
    product.open("export/flatten-annots.pdf");
    ui::DocumentWindow* document = product.document();
    core::Settings& settings = product.root->services().settings;
    REQUIRE(settings.get(core::keys::documents::flattenTargets) == core::FlattenTargets::Both);

    // Opened on the setting.
    settings.set(core::keys::documents::flattenTargets, core::FlattenTargets::Fields);
    {
        const std::unique_ptr<ui::FlattenDialog> dialog = product.window->flattenDialogFor(document);
        CHECK_FALSE(dialog->comments()->isChecked());
        CHECK(dialog->fields()->isChecked());

        // OK refused -- nothing ticked -- is not remembered, and runs nothing.
        dialog->fields()->setChecked(false);
        REQUIRE_FALSE(dialog->tryAccept());
        CHECK_FALSE(product.window->acceptFlatten(document, *dialog));
        CHECK(settings.get(core::keys::documents::flattenTargets) == core::FlattenTargets::Fields);
        CHECK(document->journal()->historySize() == 0);

        // Comments alone, OK: remembered, and the command is the one the boxes asked for.
        dialog->comments()->setChecked(true);
        REQUIRE(dialog->tryAccept());
        REQUIRE(product.window->acceptFlatten(document, *dialog));
        CHECK(settings.get(core::keys::documents::flattenTargets) == core::FlattenTargets::Comments);
        CHECK(document->journal()->historySize() == 1);
    }

    // The next one opens on what the last OK said.
    const std::unique_ptr<ui::FlattenDialog> again = product.window->flattenDialogFor(document);
    CHECK(again->comments()->isChecked());
    CHECK_FALSE(again->fields()->isChecked());
}
