// tests/ui/tst_flattendialog.cpp -- what `save.flatten` asks, and the one command its OK makes. Stage 8 T6, decision D8-11;
// guide case A-44's dialog half (`Stage8-SaveExport-Testing-Guide.md` §5.8).
//
// WHAT IT DOES NOT COVER (convention 19). The dialog is never `exec()`d -- offscreen a modal is shown to nobody -- so OK is
// `tryAccept()`, which the button calls. What the command does is `tests/unit/tst_flatten.cpp`'s; that the screen shows what
// the save writes after it, `tests/composition/tst_flattenproduct.cpp`'s.

#include <catch2/catch_test_macros.hpp>

#include "core/cmd/commands/FlattenCommands.h"
#include "ui/dialogs/FlattenDialog.h"

#include <QCheckBox>
#include <QLabel>
#include <QLineEdit>
#include <QRadioButton>

using namespace rawpage;
using ui::FlattenDialog;

namespace {

const core::FlattenOptions& optionsOf(const std::unique_ptr<core::Command>& command)
{
    const auto* flatten = dynamic_cast<const core::FlattenContentCommand*>(command.get());
    REQUIRE(flatten != nullptr);
    return flatten->options();
}

} // namespace

TEST_CASE("flatten.dialog OK makes one FlattenContentCommand of what was chosen, the view's hidden ones in it", "[flatten][A-44]")
{
    const std::vector<core::AnnotationId> hidden{core::AnnotationId::ofObject(21)};
    SECTION("the defaults: every page, on screen, comments and fields")
    {
        FlattenDialog dialog(3, 10, hidden);
        REQUIRE(dialog.tryAccept());
        const std::unique_ptr<core::Command> command = dialog.takeCommand();
        REQUIRE(command != nullptr);
        CHECK(command->typeId() == core::FlattenContentCommand::kTypeId);
        const core::FlattenOptions& options = optionsOf(command);
        CHECK(options.pages.empty());
        CHECK(options.reading == core::FlattenReading::Screen);
        CHECK(options.comments);
        CHECK(options.fields);
        CHECK_FALSE(options.removeHidden);
        CHECK(options.hiddenByLayer == hidden);
    }
    SECTION("the current page, as printed, comments alone, hidden ones removed")
    {
        FlattenDialog dialog(3, 10, hidden);
        dialog.currentPage()->setChecked(true);
        dialog.asPrinted()->setChecked(true);
        dialog.fields()->setChecked(false);
        dialog.removeHidden()->setChecked(true);
        REQUIRE(dialog.tryAccept());
        const std::unique_ptr<core::Command> command = dialog.takeCommand();
        const core::FlattenOptions& options = optionsOf(command);
        CHECK(options.pages == std::vector<int>{3});
        CHECK(options.reading == core::FlattenReading::Print);
        CHECK_FALSE(options.fields);
        CHECK(options.removeHidden);
    }
    SECTION("a range as typed")
    {
        FlattenDialog dialog(0, 10, {});
        dialog.rangeOfPages()->setChecked(true);
        dialog.rangeText()->setText(QStringLiteral("2-4, 7"));
        REQUIRE(dialog.tryAccept());
        CHECK(optionsOf(dialog.takeCommand()).pages == std::vector<int>{1, 2, 3, 6});
    }
}

TEST_CASE("flatten.dialog a range that does not parse, or nothing chosen, is refused in place", "[flatten][A-44]")
{
    FlattenDialog dialog(0, 10, {});
    dialog.rangeOfPages()->setChecked(true);
    dialog.rangeText()->setText(QStringLiteral("3-99"));
    CHECK_FALSE(dialog.tryAccept());
    CHECK(dialog.takeCommand() == nullptr);
    CHECK_FALSE(dialog.notice()->isHidden());
    dialog.rangeText()->setText(QStringLiteral("3"));
    dialog.comments()->setChecked(false);
    dialog.fields()->setChecked(false);
    CHECK_FALSE(dialog.tryAccept());
    CHECK(dialog.takeCommand() == nullptr);
    dialog.fields()->setChecked(true);
    CHECK(dialog.tryAccept());
}
