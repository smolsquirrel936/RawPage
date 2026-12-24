// tests/ui/tst_textexportdialog.cpp -- what the text export dialog offers for Word and RTF: the engine (D8-27). Stage 8 T15;
// guide cases A-88 and A-89's dialog half (`Stage8-SaveExport-Testing-Guide.md` §5.17).
//
// WHAT IT DOES NOT COVER (convention 19). The dialog is never `exec()`d -- offscreen a modal is shown to nobody -- so what it
// would answer is read through `choice()` after its buttons are set. That the shell opens it on `convertFrom/officeEngine`,
// asks the platform whether Word is installed, and writes the choice back is `tests/composition/tst_wordexportproduct.cpp`'s
// (by a case's answer, past this dialog); that Word then converts is the by-hand `[A-88-word]`.

#include <catch2/catch_test_macros.hpp>

#include "ui/dialogs/ExportProgressDialog.h"
#include "ui/dialogs/TextExportDialog.h"

#include <QLineEdit>
#include <QPointer>
#include <QPushButton>
#include <QRadioButton>

using namespace rawpage;
using ui::TextExportDialog;

namespace {

TextExportDialog::Offer offerOf(core::FlowFormat format, core::OfficeEngine engine, bool wordAvailable)
{
    TextExportDialog::Offer offer;
    offer.format = format;
    offer.pageCount = 5;
    offer.currentPage = 2;
    offer.path = QStringLiteral("C:/nowhere/report") + TextExportDialog::extensionOf(format);
    offer.engine = engine;
    offer.wordAvailable = wordAvailable;
    return offer;
}

QRadioButton* button(const TextExportDialog& dialog, const char* name)
{
    auto* found = dialog.findChild<QRadioButton*>(QString::fromLatin1(name));
    REQUIRE(found != nullptr);
    return found;
}

} // namespace

TEST_CASE("text export dialog: Word converts the whole document, and is not offered where it is not installed", "[textexportdialog][A-88][A-89]")
{
    CHECK(TextExportDialog::extensionOf(core::FlowFormat::Docx) == QStringLiteral(".docx"));

    SECTION("Word installed and remembered: chosen, the pages all, the other two not offered")
    {
        TextExportDialog dialog(offerOf(core::FlowFormat::Docx, core::OfficeEngine::OfficeBridge, true));
        CHECK(button(dialog, "flowEngineWord")->isEnabled());
        CHECK(button(dialog, "flowEngineWord")->isChecked());
        CHECK_FALSE(button(dialog, "flowPagesCurrent")->isEnabled());
        CHECK_FALSE(button(dialog, "flowPagesRange")->isEnabled());
        const TextExportDialog::Choice chosen = dialog.choice();
        CHECK(chosen.engine == core::OfficeEngine::OfficeBridge);
        CHECK(chosen.pages == TextExportDialog::Pages::All);

        // RawPage's own chosen instead: the pages offered again, and the current page can be chosen.
        button(dialog, "flowEngineFirstParty")->setChecked(true);
        CHECK(button(dialog, "flowPagesCurrent")->isEnabled());
        button(dialog, "flowPagesCurrent")->setChecked(true);
        CHECK(dialog.choice().engine == core::OfficeEngine::FirstParty);
        CHECK(dialog.choice().pages == TextExportDialog::Pages::Current);

        // And Word again: the current page is given up for all of them.
        button(dialog, "flowEngineWord")->setChecked(true);
        CHECK(dialog.choice().pages == TextExportDialog::Pages::All);
    }
    SECTION("Word remembered but not installed: RawPage's own, and Word disabled")
    {
        TextExportDialog dialog(offerOf(core::FlowFormat::Rtf, core::OfficeEngine::OfficeBridge, false));
        CHECK_FALSE(button(dialog, "flowEngineWord")->isEnabled());
        CHECK(button(dialog, "flowEngineFirstParty")->isChecked());
        CHECK(dialog.choice().engine == core::OfficeEngine::FirstParty);
        CHECK(button(dialog, "flowPagesRange")->isEnabled());
    }
    SECTION("plain text and HTML are RawPage's alone: no engine offered")
    {
        for (const core::FlowFormat format : {core::FlowFormat::Text, core::FlowFormat::Html}) {
            TextExportDialog dialog(offerOf(format, core::OfficeEngine::OfficeBridge, true));
            CHECK(button(dialog, "flowEngineWord")->isHidden());
            CHECK(button(dialog, "flowEngineFirstParty")->isHidden());
            // Control: the engine shown for Word is not hidden, so isHidden is not true of every button.
            CHECK_FALSE(button(dialog, "flowPagesAll")->isHidden());
            // A remembered Word does not reach a format Word does not write: the pages all offered, the engine ours.
            CHECK(button(dialog, "flowPagesCurrent")->isEnabled());
            CHECK(dialog.choice().engine == core::OfficeEngine::FirstParty);
        }
    }
}

// Stage 8 T16 (D8-27, D8-33): Excel offers a sheet per table or a sheet per page, the remembered one chosen; PowerPoint
// offers neither, nor an engine -- Office cannot open a PDF (Q7), so RawPage's own is the only one.
TEST_CASE("text export dialog: Excel offers its sheets and PowerPoint nothing of its own", "[textexportdialog][A-92][A-93]")
{
    CHECK(TextExportDialog::extensionOf(core::FlowFormat::Xlsx) == QStringLiteral(".xlsx"));
    CHECK(TextExportDialog::extensionOf(core::FlowFormat::Pptx) == QStringLiteral(".pptx"));
    for (const bool perPage : {false, true}) {
        INFO("remembered a sheet per page: " << perPage);
        TextExportDialog::Offer offer = offerOf(core::FlowFormat::Xlsx, core::OfficeEngine::OfficeBridge, true);
        offer.sheetPerPage = perPage;
        TextExportDialog dialog(offer);
        CHECK_FALSE(button(dialog, "flowSheetsPerTable")->isHidden());
        CHECK(button(dialog, "flowSheetsPerPage")->isChecked() == perPage);
        CHECK(dialog.choice().sheetPerPage == perPage);
        button(dialog, perPage ? "flowSheetsPerTable" : "flowSheetsPerPage")->setChecked(true);
        CHECK(dialog.choice().sheetPerPage == !perPage);
        // Neither Word's engine nor the text's or pictures' choices: a remembered Word reaches no workbook.
        CHECK(button(dialog, "flowEngineWord")->isHidden());
        CHECK(button(dialog, "flowTextLayout")->isHidden());
        CHECK(button(dialog, "flowPicturesBeside")->isHidden());
        CHECK(dialog.choice().engine == core::OfficeEngine::FirstParty);
        CHECK(button(dialog, "flowPagesCurrent")->isEnabled());
    }
    TextExportDialog slides(offerOf(core::FlowFormat::Pptx, core::OfficeEngine::OfficeBridge, true));
    CHECK(button(slides, "flowSheetsPerTable")->isHidden());
    CHECK(button(slides, "flowEngineWord")->isHidden());
    CHECK(slides.choice().engine == core::OfficeEngine::FirstParty);
    // Control: the same buttons are found and shown where they belong, so isHidden is not true of every button.
    CHECK_FALSE(button(slides, "flowPagesAll")->isHidden());
}

// Stage 8 guide I-54, the user's at M-06: every export dialog opens at least 750 by 450 of Qt's units -- what the user
// asked for on the 4K monitor -- its content's size where that is more, and the dialog sizer still caps it to its screen
// (A-148's rule, I-48's precedent). The control: what each format's own layout asks is less, which is the size it opened at.
TEST_CASE("text export dialog I-54: every format asks to open at 750 by 450 at least", "[textexportdialog][S8-I-54]")
{
    CHECK(TextExportDialog::openingSize() == QSize(750, 450));
    for (const core::FlowFormat format : {core::FlowFormat::Text, core::FlowFormat::Html, core::FlowFormat::Rtf, core::FlowFormat::Docx,
                                          core::FlowFormat::Xlsx, core::FlowFormat::Pptx}) {
        INFO("format " << static_cast<int>(format));
        TextExportDialog dialog(offerOf(format, core::OfficeEngine::FirstParty, true));
        CHECK(dialog.sizeHint().width() >= 750);
        CHECK(dialog.sizeHint().height() >= 450);
        // The control: the layout alone asks less in one direction at least, so the floor is what made it larger.
        const QSize own = dialog.QDialog::sizeHint();
        CHECK((own.width() < 750 || own.height() < 450));
    }
}

// Stage 8 guide I-55, the user's at M-06: a person who will not replace the file there is given the SAME dialog back --
// every choice as they left it -- with the name, not its folder or extension, chosen to type over.
// NOT COVERED (convention 19): that `MainWindow::exportFlow` shows it again on a no -- `exec()` offscreen shows nobody;
// M-06's re-walk does, and `tst_flowexportproduct.cpp` holds that an answered no starts no run.
TEST_CASE("text export dialog I-55: shown again, the choices kept and the name chosen", "[textexportdialog][S8-I-55]")
{
    TextExportDialog dialog(offerOf(core::FlowFormat::Docx, core::OfficeEngine::FirstParty, true));
    button(dialog, "flowPagesCurrent")->setChecked(true);
    auto* path = dialog.findChild<QLineEdit*>(QStringLiteral("flowPath"));
    REQUIRE(path != nullptr);
    dialog.chooseAnotherName();
    CHECK(path->selectedText() == QStringLiteral("report"));
    CHECK(path->selectionStart() == QStringLiteral("C:/nowhere/").size());
    CHECK(path->text() == QStringLiteral("C:/nowhere/report.docx"));
    CHECK(dialog.choice().pages == TextExportDialog::Pages::Current);   // kept
}

// Stage 8 guide I-60: the export's own window, alone. Closed while it works -- Escape, the cross -- it asks once to
// cancel and is gone; closed when finished, or dismissed by its owner, it asks nothing. Its first build overrode
// `reject` to call `close()`, which `QDialog::closeEvent` calls back into: the nested close was refused and the window
// stayed open (found by `[I-60]`'s product case on its first run).
TEST_CASE("export progress window I-60: closing it while it works is one cancel, and it closes", "[textexportdialog][S8-I-60]")
{
    int asked = 0;
    {
        // On the heap, as the window makes it: it deletes itself on close (`WA_DeleteOnClose`).
        QPointer<ui::ExportProgressDialog> held(new ui::ExportProgressDialog(QStringLiteral("Export to Word")));
        ui::ExportProgressDialog& window = *held;
        QObject::connect(&window, &ui::ExportProgressDialog::cancelRequested, [&asked] { ++asked; });
        window.show();
        window.setStep(QStringLiteral("Reading"), 4, [] { return 2; });
        CHECK(window.state() == ui::ExportProgressDialog::State::Working);
        CHECK(window.stepText() == QStringLiteral("Reading"));
        window.reject();
        CHECK(asked == 1);
        CHECK_FALSE(window.isVisible());
        delete held.data();
    }
    {
        // On the heap, as the window makes it: it deletes itself on close (`WA_DeleteOnClose`).
        QPointer<ui::ExportProgressDialog> held(new ui::ExportProgressDialog(QStringLiteral("Export to Word")));
        ui::ExportProgressDialog& window = *held;
        QObject::connect(&window, &ui::ExportProgressDialog::cancelRequested, [&asked] { ++asked; });
        window.show();
        window.finish(QStringLiteral("Exported."), QString());
        CHECK(window.state() == ui::ExportProgressDialog::State::Done);
        CHECK(window.outcomeText() == QStringLiteral("Exported."));
        CHECK(window.findChild<QPushButton*>(QStringLiteral("flowProgressClose"))->isVisibleTo(&window));
        CHECK_FALSE(window.findChild<QPushButton*>(QStringLiteral("flowProgressOpenFile"))->isVisibleTo(&window));   // no file
        window.findChild<QPushButton*>(QStringLiteral("flowProgressClose"))->click();
        CHECK_FALSE(window.isVisible());
        delete held.data();
    }
    {
        // On the heap, as the window makes it: it deletes itself on close (`WA_DeleteOnClose`).
        QPointer<ui::ExportProgressDialog> held(new ui::ExportProgressDialog(QStringLiteral("Export to Word")));
        ui::ExportProgressDialog& window = *held;
        QObject::connect(&window, &ui::ExportProgressDialog::cancelRequested, [&asked] { ++asked; });
        window.show();
        window.dismiss();
        CHECK_FALSE(window.isVisible());
        delete held.data();
    }
    CHECK(asked == 1);   // the first window's, and no other
}
