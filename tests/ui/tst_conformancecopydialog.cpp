// tst_conformancecopydialog -- Stage 8 T11 (`Stage8-SaveExport-Plan.md` D8-19, D8-12): what a conforming copy is made
// to -- the dialog collects it and runs nothing. Guide A-65's surface (`Stage8-SaveExport-Testing-Guide.md` §5.13).
//
// WHAT IT DOES NOT COVER (convention 19): the copy itself (`tst_conformancecopy`, `tst_conformanceengine`) and the
// window's flow (`tst_conformanceproduct`, which answers this dialog with `setConformanceAnswerForTesting` -- offscreen a
// person is not there, so the dialog is never shown by the product there).

#include <catch2/catch_test_macros.hpp>

#include "ui/dialogs/ConformanceCopyDialog.h"

#include <QComboBox>
#include <QDialogButtonBox>
#include <QPushButton>
#include <QSpinBox>

using namespace rawpage;
using core::ConformanceTarget;
using ui::ConformanceCopyDialog;

TEST_CASE("conformance copy dialog opens on the target it is given and offers the resolution for part 1 alone", "[conformancecopydialog][A-65]")
{
    ConformanceCopyDialog dialog(ConformanceTarget::PdfA3b);
    auto* target = dialog.findChild<QComboBox*>(QStringLiteral("conformanceCopyTarget"));
    auto* dpi = dialog.findChild<QSpinBox*>(QStringLiteral("conformanceCopyDpi"));
    REQUIRE(target != nullptr);
    REQUIRE(dpi != nullptr);

    // The five targets, in the table's order, opening on the one given.
    REQUIRE(target->count() == core::kConformanceTargetCount);
    for (int i = 0; i < target->count(); ++i) CHECK(target->itemData(i).toInt() == static_cast<int>(core::kConformanceTargets[i]));
    CHECK(dialog.choice() == ConformanceCopyDialog::Choice{ConformanceTarget::PdfA3b, 300});

    // The resolution: offered for PDF/A-1b, the one target that draws a page as a picture; 300 by default, 72 ... 600.
    CHECK_FALSE(dialog.resolutionOffered());
    CHECK_FALSE(dpi->isEnabled());
    target->setCurrentIndex(static_cast<int>(ConformanceTarget::PdfA1b));
    CHECK(dialog.resolutionOffered());
    CHECK(dpi->isEnabled());
    CHECK(dpi->value() == 300);
    CHECK(dpi->minimum() == ConformanceCopyDialog::kMinimumDpi);
    CHECK(dpi->maximum() == ConformanceCopyDialog::kMaximumDpi);
    dpi->setValue(150);
    CHECK(dialog.choice() == ConformanceCopyDialog::Choice{ConformanceTarget::PdfA1b, 150});
    target->setCurrentIndex(static_cast<int>(ConformanceTarget::PdfX4));
    CHECK_FALSE(dpi->isEnabled());
    CHECK(dialog.choice().target == ConformanceTarget::PdfX4);

    // Its buttons accept and reject, and nothing else happens: it runs nothing.
    auto* buttons = dialog.findChild<QDialogButtonBox*>();
    REQUIRE(buttons != nullptr);
    buttons->button(QDialogButtonBox::Ok)->click();
    CHECK(dialog.result() == QDialog::Accepted);

    // Offscreen, nobody to ask (convention 16).
    CHECK_FALSE(ConformanceCopyDialog::canAsk());
}
