// tests/ui/tst_commentsummarydialog.cpp -- what `comment.summarize` asks. Stage 8 T17, decision D8-29; guide case A-94's
// dialog half (`Stage8-SaveExport-Testing-Guide.md` §5.19).
//
// WHAT IT DOES NOT COVER (convention 19). The dialog is never `exec()`d -- offscreen a modal is shown to nobody -- so OK is
// `tryAccept()`, which the button calls; and the file chooser behind Browse is never opened. What the window does with the
// choice is `tests/composition/tst_summaryproduct.cpp`'s.

#include <catch2/catch_test_macros.hpp>

#include "ui/dialogs/CommentSummaryDialog.h"
#include "ui/shell/Catalog.h"

#include <QCheckBox>
#include <QLabel>
#include <QLineEdit>
#include <QRadioButton>

using namespace rawpage;
using core::SummaryLayout;
using ui::CommentSummaryDialog;

TEST_CASE("commentsummary.dialog opens on the setting's layout and says what OK makes", "[commentsummarydialog][A-94]")
{
    for (const SummaryLayout layout : {SummaryLayout::Connectors, SummaryLayout::Separate, SummaryLayout::CommentsOnly,
                                       SummaryLayout::PagesNumbered}) {
        INFO(core::summaryLayoutName(layout));
        CommentSummaryDialog dialog(64, layout, false, QStringLiteral("C:/scratch/a - comments.csv"));
        CHECK(dialog.layoutButton(layout)->isChecked());
        CHECK(dialog.asDocument()->isChecked());
        CHECK_FALSE(dialog.path()->isEnabled());   // a document needs no file
        auto chosen = dialog.choice();
        REQUIRE(chosen);
        CHECK(chosen.value().layout == layout);
        CHECK_FALSE(chosen.value().csv);
        REQUIRE(dialog.tryAccept());
        CHECK(dialog.result() == QDialog::Accepted);
    }
    // The count says how many the pane lists, in the catalog's words.
    CommentSummaryDialog counted(7, SummaryLayout::Connectors, false, QString());
    CHECK(counted.count()->text() == ui::catalog::translate(ui::catalog::key::SummaryCount).arg(7));
    // Another layout chosen is the choice.
    counted.layoutButton(SummaryLayout::PagesNumbered)->setChecked(true);
    CHECK(counted.choice().value().layout == SummaryLayout::PagesNumbered);
}

TEST_CASE("commentsummary.dialog a CSV needs a file and leaves the layout aside", "[commentsummarydialog][A-97]")
{
    CommentSummaryDialog dialog(12, SummaryLayout::Separate, false, QStringLiteral("C:/scratch/report - comments.csv"));
    dialog.asCsv()->setChecked(true);
    CHECK(dialog.path()->isEnabled());
    for (const SummaryLayout layout : {SummaryLayout::Connectors, SummaryLayout::Separate, SummaryLayout::CommentsOnly,
                                       SummaryLayout::PagesNumbered})
        CHECK_FALSE(dialog.layoutButton(layout)->isEnabled());   // a CSV holds text and no page
    auto chosen = dialog.choice();
    REQUIRE(chosen);
    CHECK(chosen.value().csv);
    CHECK(chosen.value().path == QStringLiteral("C:/scratch/report - comments.csv"));

    // No file: refused in place, by key, the dialog left open.
    dialog.path()->setText(QStringLiteral("   "));
    auto refused = dialog.choice();
    REQUIRE_FALSE(refused);
    CHECK(QLatin1String(refused.error().messageKey) == QLatin1String("error.summary.noFile"));
    CHECK_FALSE(dialog.tryAccept());
    CHECK(dialog.result() != QDialog::Accepted);
    CHECK_FALSE(dialog.notice()->isHidden());
    CHECK(dialog.notice()->text() == ui::catalog::translateError(QStringLiteral("error.summary.noFile"), QString()));
    // Back to a document: the notice goes, the layouts come back.
    dialog.asDocument()->setChecked(true);
    CHECK(dialog.notice()->isHidden());
    CHECK(dialog.layoutButton(SummaryLayout::Connectors)->isEnabled());
    CHECK(dialog.tryAccept());
}

TEST_CASE("commentsummary.dialog has nobody to ask offscreen", "[commentsummarydialog]")
{
    // Convention 16: offscreen there is no person, so the action is disabled unless a case answers.
    CHECK_FALSE(CommentSummaryDialog::canAsk());
}

// Stage 8 guide I-66 (`Deferred-Work.md` DW-7) -- A-162's dialog half: whether the pages with no comment are placed.
TEST_CASE("commentsummary.dialog asks whether the pages with no comment are placed where a layout places pages",
          "[commentsummarydialog][A-162][S8-I-66]")
{
    for (const bool allPages : {false, true}) {
        INFO("opened " << allPages);
        CommentSummaryDialog dialog(3, SummaryLayout::Connectors, allPages, QStringLiteral("C:/scratch/deck - comments.csv"));
        REQUIRE(dialog.allPages() != nullptr);
        CHECK(dialog.allPages()->isChecked() == allPages);   // opened on the setting
        CHECK(dialog.allPages()->text() == ui::catalog::translate(ui::catalog::key::SummaryAllPages));
        CHECK(dialog.choice().value().allPages == allPages);
        dialog.allPages()->setChecked(!allPages);
        CHECK(dialog.choice().value().allPages == !allPages);   // and the choice says what it shows
    }
    CommentSummaryDialog dialog(3, SummaryLayout::Separate, true, QStringLiteral("C:/scratch/deck - comments.csv"));
    // Each layout that places pages asks it; *Comments only* places none, and a CSV holds no page.
    for (const SummaryLayout layout : {SummaryLayout::Connectors, SummaryLayout::Separate, SummaryLayout::PagesNumbered}) {
        INFO(core::summaryLayoutName(layout));
        dialog.layoutButton(layout)->setChecked(true);
        CHECK(dialog.allPages()->isEnabled());
    }
    dialog.layoutButton(SummaryLayout::CommentsOnly)->setChecked(true);
    CHECK_FALSE(dialog.allPages()->isEnabled());
    dialog.layoutButton(SummaryLayout::PagesNumbered)->setChecked(true);
    CHECK(dialog.allPages()->isEnabled());   // the control: greyed by the layout, not for good
    dialog.asCsv()->setChecked(true);
    CHECK_FALSE(dialog.allPages()->isEnabled());
    dialog.asDocument()->setChecked(true);
    CHECK(dialog.allPages()->isEnabled());
}
