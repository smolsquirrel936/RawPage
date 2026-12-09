// tests/ui/tst_optimizerdialog.cpp -- what `save.optimize` asks: the profile the setting names, the options it fills, the
// audit shown per category, the estimate and its staleness, and the choice *Save* hands back. Stage 8 T9, decision D8-17;
// guide case A-59's dialog half and A-51's words (`Stage8-SaveExport-Testing-Guide.md` §5.11, §5.9).
//
// WHAT IT DOES NOT COVER (convention 19). The dialog is never `exec()`d -- offscreen a modal is shown to nobody -- so *Save*
// is `tryAccept()`, which the button calls. Its runner is a FAKE that answers with what a case hands it: that the estimate's
// bytes are the file written is `tests/unit/tst_rewriter.cpp`'s (A-57) and, through the window and the engine,
// `tests/composition/tst_optimizeproduct.cpp`'s (A-59).

#include <catch2/catch_test_macros.hpp>

#include "core/doc/OptimizeProfile.h"
#include "ui/dialogs/OptimizerDialog.h"
#include "ui/dialogs/ProfilePicker.h"
#include "ui/shell/Catalog.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSpinBox>
#include <QTableWidget>
#include <QTemporaryDir>

#include <memory>
#include <optional>

using namespace rawpage;
using ui::OptimizerDialog;

namespace {

// A runner whose answers the case delivers when it chooses.
struct FakeRunner {
    int audits = 0;
    int estimates = 0;
    int cancels = 0;
    OptimizerDialog::AuditDone pendingAudit;
    OptimizerDialog::EstimateDone pendingEstimate;
    std::optional<core::RewriteOptions> asked;

    OptimizerDialog::Runner runner()
    {
        OptimizerDialog::Runner r;
        r.audit = [this](OptimizerDialog::AuditDone done) {
            ++audits;
            pendingAudit = std::move(done);
            return core::Status{};
        };
        r.estimate = [this](core::RewriteOptions options, OptimizerDialog::Progress, OptimizerDialog::EstimateDone done) {
            ++estimates;
            asked = options;
            pendingEstimate = std::move(done);
            return core::Status{};
        };
        r.cancel = [this] { ++cancels; };
        return r;
    }
    void answerAudit(qint64 images, qint64 structure)
    {
        core::RewriteSource::Audits read;
        read.asSaved.bytes[static_cast<std::size_t>(core::SpaceCategory::Images)] = images;
        read.asSaved.bytes[static_cast<std::size_t>(core::SpaceCategory::FileStructure)] = structure;
        read.asSaved.size = images + structure;
        read.asCopied = read.asSaved;
        auto done = std::move(pendingAudit);
        done(read);
    }
    void answerEstimate(qint64 bytes)
    {
        REQUIRE(asked.has_value());
        auto copy = std::make_shared<core::BuiltCopy>();
        copy->bytes.assign(static_cast<std::size_t>(bytes), 'x');
        copy->report.bytes = bytes;
        copy->audit.size = bytes;
        copy->audit.bytes[static_cast<std::size_t>(core::SpaceCategory::Images)] = bytes - 100;
        copy->audit.bytes[static_cast<std::size_t>(core::SpaceCategory::FileStructure)] = 100;
        auto done = std::move(pendingEstimate);
        done(core::CopyEstimate{*asked, nullptr, copy});
    }
};

core::RewriteOptions builtInOptions(core::BuiltInProfile profile, core::PdfVersionTarget version = core::PdfVersionTarget::Document,
                                    bool linearize = false)
{
    return core::copyOptions(core::builtInProfile(profile), version, linearize);
}

} // namespace

TEST_CASE("optimizer.dialog opens on the profile the setting names, with the version and Fast Web View given", "[optimizer][A-59]")
{
    FakeRunner fake;
    SECTION("the default, Standard")
    {
        OptimizerDialog dialog(nullptr, QStringLiteral(":standard"), core::PdfVersionTarget::Document, false, fake.runner());
        REQUIRE(dialog.options());
        CHECK(dialog.options().value() == builtInOptions(core::BuiltInProfile::Standard));
        CHECK(dialog.startFrom()->currentData().toInt() == static_cast<int>(core::BuiltInProfile::Standard));
        CHECK(fake.audits == 1);   // where the bytes are, asked for at once
    }
    SECTION("Smallest, at 1.5, linearized")
    {
        OptimizerDialog dialog(nullptr, QStringLiteral(":smallest"), core::PdfVersionTarget::V15, true, fake.runner());
        CHECK(dialog.options().value() == builtInOptions(core::BuiltInProfile::Smallest, core::PdfVersionTarget::V15, true));
    }
    SECTION("a name no profile carries: Standard")
    {
        OptimizerDialog dialog(nullptr, QStringLiteral("Gone"), core::PdfVersionTarget::Document, false, fake.runner());
        CHECK(dialog.options().value() == builtInOptions(core::BuiltInProfile::Standard));
        CHECK(dialog.picker()->selected().isEmpty());
    }
    SECTION("choosing Lossless fills every field from it, and Save names it")
    {
        OptimizerDialog dialog(nullptr, QStringLiteral(":standard"), core::PdfVersionTarget::Document, false, fake.runner());
        fake.answerAudit(1000, 50);
        dialog.loadBuiltIn(core::BuiltInProfile::Lossless);
        CHECK(dialog.options().value() == builtInOptions(core::BuiltInProfile::Lossless));
        REQUIRE(dialog.tryAccept());
        CHECK(dialog.choice().profileSetting == QStringLiteral(":lossless"));
        CHECK_FALSE(dialog.choice().estimate.has_value());   // nothing estimated: the copy is made again
    }
}

TEST_CASE("optimizer.dialog the audit is shown per category, the estimate beside it, and a changed field makes it stale",
          "[optimizer][A-59][A-57]")
{
    FakeRunner fake;
    OptimizerDialog dialog(nullptr, QStringLiteral(":standard"), core::PdfVersionTarget::Document, false, fake.runner());
    // While the audit runs: nothing can be estimated or saved, and Stop stops it.
    CHECK(dialog.isRunning());
    CHECK_FALSE(dialog.saveButton()->isEnabled());
    CHECK_FALSE(dialog.estimateButton()->isEnabled());
    dialog.stopButton()->click();
    CHECK(fake.cancels == 1);
    fake.answerAudit(1048576, 2048);
    CHECK_FALSE(dialog.isRunning());
    CHECK(dialog.saveButton()->isEnabled());
    QTableWidget* table = dialog.audit();
    REQUIRE(table->rowCount() == core::kSpaceCategories + 1);
    const QString images = table->item(static_cast<int>(core::SpaceCategory::Images), 1)->text();
    CHECK(images == QLocale().formattedDataSize(1048576, 1, QLocale::DataSizeTraditionalFormat));
    CHECK(table->item(core::kSpaceCategories, 1)->text() == QLocale().formattedDataSize(1048576 + 2048, 1, QLocale::DataSizeTraditionalFormat));
    for (int row = 0; row < core::kSpaceCategories; ++row) CHECK_FALSE(table->item(row, 0)->text().startsWith(QStringLiteral("optimize.")));

    // ESTIMATE: the options as they stand asked for; the figure and the estimate column shown.
    REQUIRE(dialog.estimate());
    CHECK(fake.estimates == 1);
    CHECK(*fake.asked == builtInOptions(core::BuiltInProfile::Standard));
    CHECK_FALSE(dialog.saveButton()->isEnabled());
    fake.answerEstimate(524288);
    REQUIRE(dialog.currentEstimate().has_value());
    CHECK_FALSE(dialog.isStale());
    CHECK(table->item(core::kSpaceCategories, 2)->text() == QLocale().formattedDataSize(524288, 1, QLocale::DataSizeTraditionalFormat));
    CHECK(dialog.state()->text().contains(QLocale().formattedDataSize(524288, 1, QLocale::DataSizeTraditionalFormat)));

    // A FIELD CHANGED: stale, said, and Save carries no estimate; changed back, fresh again and Save carries it.
    dialog.jpegQuality(0)->setValue(dialog.jpegQuality(0)->value() - 10);
    CHECK(dialog.isStale());
    CHECK(dialog.state()->text() == ui::catalog::translate(ui::catalog::key::OptimizeStale));
    dialog.jpegQuality(0)->setValue(dialog.jpegQuality(0)->value() + 10);
    CHECK_FALSE(dialog.isStale());
    dialog.linearize()->setChecked(true);
    CHECK(dialog.isStale());
    REQUIRE(dialog.tryAccept());
    CHECK_FALSE(dialog.choice().estimate.has_value());
    CHECK(dialog.choice().options.linearize);
}

TEST_CASE("optimizer.dialog Save hands back the estimate shown, of exactly the options chosen", "[optimizer][A-59][A-57]")
{
    FakeRunner fake;
    OptimizerDialog dialog(nullptr, QStringLiteral(":smallest"), core::PdfVersionTarget::Document, true, fake.runner());
    fake.answerAudit(4000, 100);
    REQUIRE(dialog.estimate());
    fake.answerEstimate(1234);
    REQUIRE(dialog.tryAccept());
    REQUIRE(dialog.choice().estimate.has_value());
    CHECK(dialog.choice().estimate->copy->report.bytes == 1234);
    CHECK(dialog.choice().estimate->options == dialog.choice().options);
    CHECK(dialog.choice().options == builtInOptions(core::BuiltInProfile::Smallest, core::PdfVersionTarget::Document, true));
    CHECK(dialog.choice().profileSetting == QStringLiteral(":smallest"));
}

TEST_CASE("optimizer.dialog every field reaches the options, and a threshold below its target is refused in place",
          "[optimizer][A-59]")
{
    FakeRunner fake;
    OptimizerDialog dialog(nullptr, QStringLiteral(":lossless"), core::PdfVersionTarget::Document, false, fake.runner());
    fake.answerAudit(10, 10);
    for (const core::Discard flag : core::kDiscards) dialog.discardBox(flag)->setChecked(true);
    dialog.unembedFonts()->setChecked(true);
    dialog.subsetFonts()->setChecked(false);
    dialog.objectStreams()->setChecked(false);
    dialog.version()->setCurrentIndex(dialog.version()->findData(14));
    const core::RewriteOptions o = dialog.options().value();
    CHECK(o.optimize.discard == core::kDiscardAll);
    CHECK(o.optimize.fonts.unembedStandard);
    CHECK_FALSE(o.optimize.fonts.subset);
    CHECK_FALSE(o.objectStreams);
    CHECK(o.version == 14);

    // The not-sanitizing sentence (A-51's words) is shown beside the boxes, from the catalog.
    CHECK(dialog.notSanitizing()->text() == ui::catalog::translate(ui::catalog::key::OptimizeNotSanitizing));
    CHECK_FALSE(dialog.notSanitizing()->text().startsWith(QStringLiteral("optimize.")));

    // Colour downsampled to 300 when above 200: refused in place, the dialog stays open, nothing asked of the runner.
    dialog.targetPpi(0)->setValue(300);
    QSpinBox* threshold = dialog.findChild<QSpinBox*>(QStringLiteral("optimizeThreshold0"));
    REQUIRE(threshold != nullptr);
    threshold->setValue(200);
    // Lossless does not resample: tick the colour class's box -- the first checkbox after the images box.
    dialog.images()->setChecked(true);
    for (QCheckBox* box : dialog.findChildren<QCheckBox*>()) {
        if (box->text() == ui::catalog::translate(ui::catalog::key::OptimizeDownsample)) {
            box->setChecked(true);
            break;
        }
    }
    CHECK_FALSE(dialog.options());
    CHECK_FALSE(dialog.estimate());
    CHECK(fake.estimates == 0);
    CHECK_FALSE(dialog.tryAccept());
    CHECK_FALSE(dialog.notice()->isHidden());
    CHECK(dialog.notice()->text().contains(QStringLiteral("images.colour.thresholdPpi")));
    threshold->setValue(450);
    CHECK(dialog.options());
    CHECK(dialog.options().value().optimize.images.colour.targetPpi == 300.0);
}

TEST_CASE("optimizer.dialog a person's profile is saved from the fields, chosen again, and named by Save", "[optimizer][A-58]")
{
    QTemporaryDir scratch;
    REQUIRE(scratch.isValid());
    core::ProfileStore store(QDir(scratch.path()).filePath(QStringLiteral("stamps")));
    store.load();
    FakeRunner fake;
    OptimizerDialog dialog(&store, QStringLiteral(":standard"), core::PdfVersionTarget::Document, false, fake.runner());
    fake.answerAudit(10, 10);
    dialog.discardBox(core::DiscardThumbnails)->setChecked(true);
    dialog.jpegQuality(1)->setValue(42);
    const core::RewriteOptions saved = dialog.options().value();
    ui::ProfilePicker::setManagerForTesting([](ui::ProfileManagerDialog& manager) {
        manager.nameField()->setText(QStringLiteral("Scans"));
        manager.saveButton()->click();
    });
    dialog.picker()->manageButton()->click();
    ui::ProfilePicker::setManagerForTesting({});
    CHECK(store.profileNames(core::ProfileKind::Optimize) == QStringList{QStringLiteral("Scans")});
    CHECK(dialog.picker()->selected() == QStringLiteral("Scans"));

    // A built-in chosen, then the person's again: what was saved comes back, every field.
    dialog.loadBuiltIn(core::BuiltInProfile::Smallest);
    CHECK_FALSE(dialog.options().value() == saved);
    REQUIRE(dialog.loadProfile(QStringLiteral("Scans")));
    CHECK(dialog.options().value() == saved);
    dialog.picker()->reload(QStringLiteral("Scans"));
    REQUIRE(dialog.tryAccept());
    CHECK(dialog.choice().profileSetting == QStringLiteral("Scans"));

    // A profile this version cannot read whole is refused in place, by its field, and the fields stay.
    QJsonObject broken = core::profileToJson(core::builtInProfile(core::BuiltInProfile::Smallest));
    broken.remove(QStringLiteral("renumber"));
    REQUIRE(store.saveProfile(core::ProfileKind::Optimize, QStringLiteral("Broken"), broken));
    OptimizerDialog second(&store, QStringLiteral("Scans"), core::PdfVersionTarget::Document, false, fake.runner());
    CHECK(second.options().value() == saved);   // opened on the person's profile the setting names
    CHECK_FALSE(second.loadProfile(QStringLiteral("Broken")));
    CHECK(second.notice()->text().contains(QStringLiteral("renumber")));
    CHECK(second.options().value() == saved);
}

TEST_CASE("optimizer.dialog closed while a run goes cancels it, and an answer arriving afterwards changes nothing",
          "[optimizer][A-59]")
{
    FakeRunner fake;
    auto dialog = std::make_unique<OptimizerDialog>(nullptr, QStringLiteral(":standard"), core::PdfVersionTarget::Document, false,
                                                    fake.runner());
    fake.answerAudit(10, 10);
    REQUIRE(dialog->estimate());
    dialog->reject();
    CHECK(fake.cancels == 1);
    dialog.reset();
    fake.answerEstimate(77);   // a late answer, into a dialog that is gone
    CHECK_FALSE(OptimizerDialog::canAsk());   // offscreen: nobody to ask, and save.optimize is disabled for it
}
