// tst_exportdialog -- Stage 8 T12 (`Stage8-SaveExport-Plan.md` D8-22): the picture export's dialog. Guide case A-71's
// widget half (`Stage8-SaveExport-Testing-Guide.md` §5.14); the window's run, the files and the refusals are
// `tests/composition/tst_exportproduct.cpp`'s.
//
// WHAT IT DOES NOT COVER (convention 19): anything drawn or written -- the dialog runs nothing; the folder picker, which a
// person answers (offscreen it is never opened); and the dialog's look at 150 %, M-08's to judge.

#include <catch2/catch_test_macros.hpp>

#include "ui/dialogs/ExportDialog.h"

#include <QCheckBox>
#include <QComboBox>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QRadioButton>
#include <QSpinBox>

using namespace rawpage;
using ui::ExportDialog;

namespace {

ExportDialog::Offer offer()
{
    ExportDialog::Offer out;
    out.pageCount = 12;
    out.currentPage = 4;
    out.folder = QStringLiteral("C:/out");
    out.namePattern = QStringLiteral("{name}-{page}");
    return out;
}

template <typename T> T* child(ExportDialog& dialog, const char* name)
{
    T* found = dialog.findChild<T*>(QLatin1String(name));
    REQUIRE(found != nullptr);
    return found;
}

} // namespace

TEST_CASE("exportdialog opens on the settings, and every page by default", "[exportdialog][A-71]")
{
    ExportDialog::Offer given = offer();
    given.encoding.format = core::ImageFormat::Jpeg;
    given.encoding.colour = core::ImageColour::Grey;
    given.encoding.dpi = 300;
    ExportDialog dialog(given);
    const ExportDialog::Choice choice = dialog.choice();
    CHECK(choice.encoding.format == core::ImageFormat::Jpeg);
    CHECK(choice.encoding.colour == core::ImageColour::Grey);
    CHECK(choice.encoding.dpi == 300);
    CHECK(choice.pages == ExportDialog::Pages::All);
    CHECK(choice.antialias);
    CHECK(choice.folder == QLatin1String("C:/out"));
    CHECK(choice.namePattern == QLatin1String("{name}-{page}"));
    const auto pages = ExportDialog::pagesOf(choice, given);
    REQUIRE(pages);
    CHECK(pages.value().size() == 12);
    // The resolution is held to 72 ... 600.
    QSpinBox* dpi = child<QSpinBox>(dialog, "exportDpi");
    CHECK(dpi->minimum() == 72);
    CHECK(dpi->maximum() == 600);
}

TEST_CASE("exportdialog offers the selected thumbnails and the selection only when there are some", "[exportdialog][A-71]")
{
    {
        ExportDialog dialog(offer());
        CHECK(child<QRadioButton>(dialog, "exportPagesSelected")->isHidden());
        CHECK(child<QRadioButton>(dialog, "exportPagesRegion")->isHidden());
    }
    ExportDialog::Offer given = offer();
    given.selectedPages = {2, 3, 7};
    given.regionPage = 6;
    ExportDialog dialog(given);
    CHECK_FALSE(child<QRadioButton>(dialog, "exportPagesSelected")->isHidden());
    CHECK_FALSE(child<QRadioButton>(dialog, "exportPagesRegion")->isHidden());
    // The thumbnails' set is what the person had chosen, so it is the default.
    CHECK(dialog.choice().pages == ExportDialog::Pages::Selected);
    CHECK(ExportDialog::pagesOf(dialog.choice(), given).value() == std::vector<int>{2, 3, 7});
    child<QRadioButton>(dialog, "exportPagesRegion")->setChecked(true);
    CHECK(dialog.choice().pages == ExportDialog::Pages::Region);
    CHECK(ExportDialog::pagesOf(dialog.choice(), given).value() == std::vector<int>{6});
    child<QRadioButton>(dialog, "exportPagesCurrent")->setChecked(true);
    CHECK(ExportDialog::pagesOf(dialog.choice(), given).value() == std::vector<int>{4});
}

TEST_CASE("exportdialog a range that does not read disables Export and says why", "[exportdialog][A-71]")
{
    ExportDialog dialog(offer());
    QLabel* problem = child<QLabel>(dialog, "exportProblem");
    child<QRadioButton>(dialog, "exportPagesRange")->setChecked(true);
    QLineEdit* range = child<QLineEdit>(dialog, "exportRange");
    CHECK(range->isEnabled());
    range->setText(QStringLiteral("7-3"));
    CHECK_FALSE(problem->isHidden());
    CHECK_FALSE(problem->text().isEmpty());
    QPushButton* go = nullptr;
    for (QPushButton* button : dialog.findChildren<QPushButton*>())
        if (button->objectName() != QLatin1String("exportBrowse") && button->isEnabled() == false) go = button;
    REQUIRE(go != nullptr);   // Export, disabled
    range->setText(QStringLiteral("1-3, 9"));
    CHECK(problem->isHidden());
    CHECK(go->isEnabled());
    CHECK(ExportDialog::pagesOf(dialog.choice(), offer()).value() == std::vector<int>{0, 1, 2, 8});
    // No folder, and no pattern: each disables Export, each said.
    child<QLineEdit>(dialog, "exportFolder")->setText(QString());
    CHECK_FALSE(go->isEnabled());
    CHECK_FALSE(problem->isHidden());
    child<QLineEdit>(dialog, "exportFolder")->setText(QStringLiteral("C:/out"));
    child<QLineEdit>(dialog, "exportPattern")->setText(QStringLiteral("  "));
    CHECK_FALSE(go->isEnabled());
}

TEST_CASE("exportdialog black and white asks how, a threshold asks how much, and one TIFF needs TIFF and pages", "[exportdialog][A-70]")
{
    ExportDialog dialog(offer());
    QComboBox* colour = child<QComboBox>(dialog, "exportColour");
    QComboBox* method = child<QComboBox>(dialog, "exportMonochrome");
    QSpinBox* threshold = child<QSpinBox>(dialog, "exportThreshold");
    CHECK_FALSE(method->isEnabled());
    CHECK_FALSE(threshold->isEnabled());
    colour->setCurrentIndex(colour->findData(static_cast<int>(core::ImageColour::BlackWhite)));
    CHECK(method->isEnabled());
    CHECK(threshold->isEnabled());
    threshold->setValue(200);
    CHECK(dialog.choice().encoding.threshold == 200);
    method->setCurrentIndex(method->findData(static_cast<int>(core::Monochrome::Diffusion)));
    CHECK_FALSE(threshold->isEnabled());
    CHECK(dialog.choice().encoding.monochrome == core::Monochrome::Diffusion);

    QComboBox* format = child<QComboBox>(dialog, "exportFormat");
    QCheckBox* multi = child<QCheckBox>(dialog, "exportMultiPage");
    CHECK_FALSE(multi->isEnabled());   // PNG
    format->setCurrentIndex(format->findData(static_cast<int>(core::ImageFormat::Tiff)));
    CHECK(multi->isEnabled());
    multi->setChecked(true);
    CHECK(dialog.choice().multiPage);
    child<QRadioButton>(dialog, "exportPagesCurrent")->setChecked(true);   // one page: nothing to put together
    CHECK_FALSE(multi->isEnabled());
    CHECK_FALSE(dialog.choice().multiPage);
    child<QCheckBox>(dialog, "exportAntialias")->setChecked(false);
    CHECK_FALSE(dialog.choice().antialias);
}

// Stage 8 guide I-54 and I-55, the user's at M-06, the picture export's half: it opens at least 750 by 450 of Qt's units,
// and shown again after a person would not replace the files there, its choices are kept and the names' pattern is chosen
// to type over. NOT COVERED (convention 19): that `MainWindow::exportPictures` shows it again on a no -- `exec()` offscreen
// shows nobody; M-06's re-walk does.
TEST_CASE("exportdialog I-54 I-55: 750 by 450 at least, and shown again with the pattern chosen", "[exportdialog][S8-I-54][S8-I-55]")
{
    ExportDialog dialog(offer());
    CHECK(ExportDialog::openingSize() == QSize(750, 450));
    CHECK(dialog.sizeHint().width() >= 750);
    CHECK(dialog.sizeHint().height() >= 450);
    const QSize own = dialog.QDialog::sizeHint();
    CHECK((own.width() < 750 || own.height() < 450));   // the control: the floor is what made it larger
    auto* pattern = child<QLineEdit>(dialog, "exportPattern");
    pattern->setText(QStringLiteral("{name}-x-{page}"));
    dialog.chooseAnotherName();
    CHECK(pattern->selectedText() == QStringLiteral("{name}-x-{page}"));
    CHECK(dialog.choice().namePattern == QStringLiteral("{name}-x-{page}"));
    CHECK(dialog.choice().folder == QStringLiteral("C:/out"));
}
