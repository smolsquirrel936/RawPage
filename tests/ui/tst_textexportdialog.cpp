// tests/ui/tst_textexportdialog.cpp -- what the text export dialog offers for Word and RTF: the engine (D8-27). Stage 8 T15;
// guide cases A-88 and A-89's dialog half (`Stage8-SaveExport-Testing-Guide.md` §5.17).
//
// WHAT IT DOES NOT COVER (convention 19). The dialog is never `exec()`d -- offscreen a modal is shown to nobody -- so what it
// would answer is read through `choice()` after its buttons are set. That the shell opens it on `convertFrom/officeEngine`,
// asks the platform whether Word is installed, and writes the choice back is `tests/composition/tst_wordexportproduct.cpp`'s
// (by a case's answer, past this dialog); that Word then converts is the by-hand `[A-88-word]`.

#include <catch2/catch_test_macros.hpp>

#include "ui/dialogs/TextExportDialog.h"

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
