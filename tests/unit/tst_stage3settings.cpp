// Stage 3 T12 -- the two `documents/` keys D3-9 kept (`Stage3-Mutation-Plan.md` §3), and the one function that
// turns the first of them into a directory. Guide case A-82's key half (`Stage3-Mutation-Testing-Guide.md`
// §5.12).
//
// WHY A FILE OF ITS OWN, for `tst_stage2settings.cpp`'s reason: `tst_settings.cpp` tests the MECHANISM, and
// every case there passes with an empty table. This file tests the ROWS -- that they exist, in the group that
// makes the Documents page ship, with the defaults D3-6 and D3-9 argue for, and that they survive a real INI.
//
// WHAT IT DOES NOT COVER (convention 19): that the product OBEYS either key. `documents/recoveryDir` reaching a
// new journal and the prompt is `tests/ui/tst_recoverydialog.cpp`'s; `documents/warnOnRepairedSave` off still
// forcing Save-As is `tests/ui/tst_mutationcommands.cpp`'s (A-77).

#include <catch2/catch_test_macros.hpp>

#include "core/Log.h"
#include "core/cmd/RecoveryJournal.h"
#include "core/settings/Settings.h"
#include "core/settings/SettingsSchema.h"

#include <QDir>
#include <QFile>
#include <QTemporaryDir>

#include <string>
#include <vector>

using namespace rawpage;
using core::SettingsGroup;
namespace keys = core::keys;

TEST_CASE("the two Stage 3 keys are declared in the Documents group and only Stage 5's four joined it", "[settings][stage3]")
// ... and, since Stage 7 T6, `documents/saveMode` -- the key D3-9 sent to Stage 8, declared by D7-25 with the writer it
// needed -- and, since Stage 7 T8, `documents/defaultPageSize` (guide A-45), and since T9 `documents/cropRemoveWhiteMargins`
// (D7-15), and since T10 `documents/mergeBookmarkPerFile` and `documents/renameCollidingFields` (D7-16), and since T14 the
// header/footer profile and the four Bates keys (D7-22). The case keeps its name (convention: a case is found by its name across stages).
{
    std::vector<std::string> documents;
    for (const core::SettingsKeyInfo& info : core::SettingsSchema::allKeys())
        if (info.group == SettingsGroup::Documents) documents.emplace_back(info.path);

    // THE WHOLE GROUP, in table order -- Stage 1's two rows, then D3-9's two, then since Stage 7 T6 `documents/saveMode`
    // (D7-25), then since Stage 5 T13 the four comparison rows (D5-20). A count alone would stay green if a key
    // arrived in place of another.
    CHECK(documents == std::vector<std::string>{"documents/recentCount", "documents/recentPinned",
                                                "documents/recoveryDir", "documents/warnOnRepairedSave",
                                                "documents/saveMode", "documents/defaultPageSize",
                                                "documents/cropRemoveWhiteMargins",
                                                "documents/mergeBookmarkPerFile", "documents/renameCollidingFields",
                                                "documents/headerFooterProfile", "documents/watermarkProfile",
                                                "documents/impositionProfile",
                                                // Stage 8 T9 (D8-33): the optimizer's three, after the profiles of Stage 7.
                                                "documents/optimizeProfile", "documents/targetPdfVersion",
                                                "documents/linearizeOnSave",
                                                // Stage 8 T10 (D8-18, D8-33): the standard the conformance report opens on.
                                                "documents/conformanceTarget",
                                                // D8-33's tenth, declared 2026-12-14 after Stage 8 guide M-05.
                                                "documents/flattenTargets", "documents/batesStart",
                                                "documents/batesDigits", "documents/batesPrefix", "documents/batesSuffix",
                                                "documents/compareSensitivity", "documents/compareIgnoreHeaderFooter",
                                                "documents/compareIgnorePageNumbers", "documents/compareIgnoreWhitespace"});

    // D3-9 MOVED TWO KEYS AWAY. `documents/saveMode` came back at Stage 7 T6 (D7-25); the other is Stage 13's and
    // must not be declared anywhere.
    for (const core::SettingsKeyInfo& info : core::SettingsSchema::allKeys())
        CHECK(info.path != "documents/autosaveIntervalSec");
}

TEST_CASE("the Stage 3 keys default to the default root and to explaining", "[settings][stage3]")
{
    QTemporaryDir directory;
    core::Settings settings(QDir(directory.path()).filePath(QStringLiteral("settings.ini")));
    CHECK(settings.get(keys::documents::recoveryDir).isEmpty());
    CHECK(settings.get(keys::documents::warnOnRepairedSave) == true);
}

TEST_CASE("the Stage 3 keys round-trip through a real settings file", "[settings][stage3]")
{
    QTemporaryDir directory;
    const QString ini = QDir(directory.path()).filePath(QStringLiteral("settings.ini"));
    // A Windows path with a space, a non-ASCII name and backslashes: every character QSettings' INI format
    // escapes or might, in one value.
    const QString folder = QStringLiteral("C:\\Users\\someone\\R\u00e9cup\u00e9ration dir\\\u5fa9\u539f");
    {
        core::Settings settings(ini);
        settings.set(keys::documents::recoveryDir, folder);
        settings.set(keys::documents::warnOnRepairedSave, false);
        REQUIRE(settings.sync());
    }
    core::Settings reloaded(ini);
    CHECK(reloaded.get(keys::documents::recoveryDir) == folder);
    CHECK(reloaded.get(keys::documents::warnOnRepairedSave) == false);

    // And back: a value set to its default reads as the default after a reload.
    {
        core::Settings settings(ini);
        settings.set(keys::documents::recoveryDir, QString());
        settings.set(keys::documents::warnOnRepairedSave, true);
        REQUIRE(settings.sync());
    }
    core::Settings again(ini);
    CHECK(again.get(keys::documents::recoveryDir).isEmpty());
    CHECK(again.isAtDefault(keys::documents::warnOnRepairedSave));
}

TEST_CASE("the recovery root is the setting when it is absolute, then the composition's, then the default", "[settings][stage3][recovery]")
{
    QTemporaryDir directory;
    const QString configured = QDir(directory.path()).filePath(QStringLiteral("configured"));
    const QString fallback = QDir(directory.path()).filePath(QStringLiteral("fallback"));
    const QString defaultRoot = core::RecoveryJournal::defaultRoot();

    CHECK(core::RecoveryJournal::resolveRoot(configured, fallback) == QDir::cleanPath(configured));
    CHECK(core::RecoveryJournal::resolveRoot(QString(), fallback) == fallback);
    CHECK(core::RecoveryJournal::resolveRoot(QStringLiteral("   "), fallback) == fallback);
    CHECK(core::RecoveryJournal::resolveRoot(QString(), QString()) == defaultRoot);
    CHECK(core::RecoveryJournal::resolveRoot(configured + QStringLiteral("/./x/.."), QString()) == QDir::cleanPath(configured));

    // A RELATIVE PATH IS IGNORED, and said: it would resolve against whatever directory the process started in.
    std::vector<std::string> warnings;
    core::setLogSink([&warnings](const core::LogRecordData& record) {
        if (record.level == core::LogLevel::Warning) warnings.push_back(record.message.toStdString());
    });
    CHECK(core::RecoveryJournal::resolveRoot(QStringLiteral("recovery"), fallback) == fallback);
    CHECK(core::RecoveryJournal::resolveRoot(QStringLiteral("..\\elsewhere"), QString()) == defaultRoot);
    core::setLogSink({});
    REQUIRE(warnings.size() == 2);
    CHECK(warnings.front().find("documents/recoveryDir") != std::string::npos);
}

// Stage 8 guide A-140 (`Stage8-SaveExport-Testing-Guide.md` §5.8): `documents/flattenTargets`, D8-33's tenth key, declared
// 2026-12-14 after M-05 found it in the plan's list and in no table. WHAT IT DOES NOT COVER (convention 19): that the Flatten
// dialog opens on it and the shell writes it back -- `tests/ui/tst_flattendialog.cpp` and
// `tests/composition/tst_flattenproduct.cpp`.
TEST_CASE("documents/flattenTargets defaults to both and is kept by name", "[settings][A-140]")
{
    QTemporaryDir directory;
    const QString ini = QDir(directory.path()).filePath(QStringLiteral("settings.ini"));
    {
        core::Settings settings(ini);
        CHECK(settings.get(keys::documents::flattenTargets) == core::FlattenTargets::Both);
        settings.set(keys::documents::flattenTargets, core::FlattenTargets::Fields);
        REQUIRE(settings.sync());
    }
    QFile file(ini);
    REQUIRE(file.open(QIODevice::ReadOnly));
    CHECK(file.readAll().contains("flattenTargets=fields"));
    file.close();
    {
        core::Settings reloaded(ini);
        CHECK(reloaded.get(keys::documents::flattenTargets) == core::FlattenTargets::Fields);
        reloaded.set(keys::documents::flattenTargets, core::FlattenTargets::Comments);
        REQUIRE(reloaded.sync());
    }
    CHECK(core::Settings(ini).get(keys::documents::flattenTargets) == core::FlattenTargets::Comments);

    // A token no build wrote -- `none`, which is not a value -- reads as the default, never as nothing ticked.
    {
        QFile edited(ini);
        REQUIRE(edited.open(QIODevice::WriteOnly | QIODevice::Truncate));
        edited.write("[documents]\nflattenTargets=none\n");
    }
    CHECK(core::Settings(ini).get(keys::documents::flattenTargets) == core::FlattenTargets::Both);

    // The Preferences row: a choice of the three, each with its own catalog key.
    const core::SettingsKeyInfo* info = core::SettingsSchema::findKey(QStringLiteral("documents/flattenTargets"));
    REQUIRE(info != nullptr);
    CHECK(info->group == SettingsGroup::Documents);
    CHECK(info->editor == core::SettingsEditor::Choice);
    std::vector<std::string> tokens, labels;
    for (const core::SettingsChoice& choice : info->choices) {
        tokens.push_back(choice.token);
        labels.push_back(choice.labelKey);
    }
    CHECK(tokens == std::vector<std::string>{"both", "comments", "fields"});
    CHECK(labels == std::vector<std::string>{"prefs.choice.flattenTargets.both", "prefs.choice.flattenTargets.comments",
                                             "prefs.choice.flattenTargets.fields"});

    // Two ticks to targets, and back: nothing ticked has none.
    CHECK(core::flattenTargetsOf(true, true) == core::FlattenTargets::Both);
    CHECK(core::flattenTargetsOf(true, false) == core::FlattenTargets::Comments);
    CHECK(core::flattenTargetsOf(false, true) == core::FlattenTargets::Fields);
    CHECK_FALSE(core::flattenTargetsOf(false, false).has_value());
    for (const core::FlattenTargets each : core::kFlattenTargets)
        CHECK(core::flattenTargetsOf(core::flattensComments(each), core::flattensFields(each)) == each);
}
