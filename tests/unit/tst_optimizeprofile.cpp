// tst_optimizeprofile -- Stage 8 T9 (`Stage8-SaveExport-Plan.md` D8-17, D8-33): what an optimizer profile holds, the three
// built in, a person's own as JSON and as a `ProfileStore` kind, the one `documents/optimizeProfile` names, and the three
// settings keys. Guide case A-58's headless half (`Stage8-SaveExport-Testing-Guide.md` §5.11); its second process is
// `tst_profilestore.cpp`'s restart probe, which now writes and reads an optimizer profile too.
//
// WHAT IT DOES NOT COVER (convention 19): the dialog's fields -- `tests/ui/tst_optimizerdialog.cpp`; *Reduce Size*
// reading the setting through the window -- `tests/composition/tst_optimizeproduct.cpp`; and what a profile's options DO
// to a copy -- `tst_optimize.cpp` and `tst_fonts.cpp`, which hold every option's pass to its label.

#include <catch2/catch_test_macros.hpp>

#include "core/doc/OptimizeProfile.h"
#include "core/settings/ProfileStore.h"
#include "core/settings/Settings.h"
#include "core/settings/SettingsSchema.h"

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QTemporaryDir>

#include <functional>
#include <string>
#include <vector>

using namespace rawpage;
using core::OptimizeProfile;

namespace {

std::string keyOf(const core::Error& error)
{
    return QString(error.messageKey).toStdString() + (error.context.isEmpty() ? "" : " " + error.context.toStdString());
}

// Every part unlike a built-in's, so a field read back as its default shows.
OptimizeProfile everything()
{
    OptimizeProfile p;
    p.optimize.images = core::ImageOptions{true, {110.0, 165.0, 55}, {72.0, 72.0, 0}, {240.0, 360.0, 0}};
    p.optimize.fonts.subset = false;
    p.optimize.fonts.unembedStandard = true;
    p.optimize.discard = core::kDiscardAll;
    p.optimize.flateWasteful = false;
    p.optimize.balancePageTree = true;
    p.objectStreams = false;
    p.renumber = true;
    return p;
}

} // namespace

TEST_CASE("optimize profile: the three built in are the plan's numbers, packed and renumbered", "[optimizeprofile][A-58]")
{
    CHECK(core::builtInProfile(core::BuiltInProfile::Lossless).optimize == core::OptimizeOptions::lossless());
    CHECK(core::builtInProfile(core::BuiltInProfile::Standard).optimize == core::OptimizeOptions::standard());
    CHECK(core::builtInProfile(core::BuiltInProfile::Smallest).optimize == core::OptimizeOptions::smallest());
    for (const core::BuiltInProfile builtIn : core::kBuiltInProfiles) {
        const OptimizeProfile p = core::builtInProfile(builtIn);
        INFO(std::string(core::builtInProfileName(builtIn)));
        CHECK(p.objectStreams);
        CHECK(p.renumber);
        CHECK(p.optimize.discard == 0u);          // a profile discards nothing a person did not ask to lose
        CHECK_FALSE(p.optimize.fonts.embedMissing);   // embedding is a conforming copy's (T11)
        CHECK(core::builtInFromSetting(core::builtInProfileSetting(builtIn)) == builtIn);
        CHECK(core::builtInProfileSetting(builtIn).startsWith(QLatin1Char(':')));
    }
    CHECK(core::builtInProfileSetting(core::BuiltInProfile::Standard) == QStringLiteral(":standard"));
    CHECK_FALSE(core::builtInFromSetting(QStringLiteral("standard")).has_value());   // a person's name, not the built-in
}

TEST_CASE("optimize profile: every option round-trips through its JSON, built-ins and a person's", "[optimizeprofile][A-58]")
{
    std::vector<OptimizeProfile> profiles{everything()};
    for (const core::BuiltInProfile builtIn : core::kBuiltInProfiles) profiles.push_back(core::builtInProfile(builtIn));
    // Each discard alone, so a name mapped to the wrong flag shows.
    for (const core::Discard flag : core::kDiscards) {
        OptimizeProfile one = core::builtInProfile(core::BuiltInProfile::Lossless);
        one.optimize.discard = flag;
        profiles.push_back(one);
    }
    for (const OptimizeProfile& p : profiles) {
        const QJsonObject json = core::profileToJson(p);
        INFO(QJsonDocument(json).toJson(QJsonDocument::Compact).toStdString());
        // Through text, as the store keeps it.
        const QJsonObject back = QJsonDocument::fromJson(QJsonDocument(json).toJson()).object();
        auto read = core::profileFromJson(back);
        REQUIRE(read);
        CHECK(read.value() == p);
    }
    // Every discard has a name, and no two the same one.
    QStringList names;
    for (const core::Discard flag : core::kDiscards) {
        const std::string_view name = core::discardName(flag);
        REQUIRE_FALSE(name.empty());
        names << QString::fromLatin1(name.data(), static_cast<qsizetype>(name.size()));
    }
    names.removeDuplicates();
    CHECK(names.size() == static_cast<int>(std::size(core::kDiscards)));
    CHECK(core::profileToJson(everything()).value(QStringLiteral("discard")).toArray().size() == 11);
}

TEST_CASE("optimize profile: what this version cannot read whole is refused, naming the field", "[optimizeprofile][A-58]")
{
    const QJsonObject good = core::profileToJson(everything());
    struct Case {
        const char* name;
        std::function<void(QJsonObject&)> spoil;
        const char* field;
    };
    const auto images = [](QJsonObject& o, const char* cls, const char* key, QJsonValue value) {
        QJsonObject im = o.value(QStringLiteral("images")).toObject();
        QJsonObject c = im.value(QLatin1String(cls)).toObject();
        c.insert(QLatin1String(key), value);
        im.insert(QLatin1String(cls), c);
        o.insert(QStringLiteral("images"), im);
    };
    const std::vector<Case> cases{
        {"a key missing", [](QJsonObject& o) { o.remove(QStringLiteral("renumber")); }, "renumber"},
        {"a key unknown", [](QJsonObject& o) { o.insert(QStringLiteral("embedMissing"), true); }, "embedMissing"},
        {"a flag that is no bool", [](QJsonObject& o) { o.insert(QStringLiteral("objectStreams"), 1); }, "objectStreams"},
        {"images no object", [](QJsonObject& o) { o.insert(QStringLiteral("images"), 3); }, "images"},
        {"a target below the floor", [&](QJsonObject& o) { images(o, "colour", "targetPpi", 5); }, "images.colour.targetPpi"},
        {"a target past the ceiling", [&](QJsonObject& o) { images(o, "grey", "targetPpi", 2401); }, "images.grey.targetPpi"},
        {"a threshold below its target", [&](QJsonObject& o) { images(o, "colour", "thresholdPpi", 100); }, "images.colour.thresholdPpi"},
        {"a quality past 100", [&](QJsonObject& o) { images(o, "colour", "jpegQuality", 101); }, "images.colour.jpegQuality"},
        {"a fractional quality", [&](QJsonObject& o) { images(o, "grey", "jpegQuality", 50.5); }, "images.grey.jpegQuality"},
        {"JPEG for one-bit images", [&](QJsonObject& o) { images(o, "monochrome", "jpegQuality", 80); }, "images.monochrome.jpegQuality"},
        {"a class key unknown", [&](QJsonObject& o) { images(o, "colour", "codec", QStringLiteral("jpx")); }, "images.colour.codec"},
        {"fonts asking to embed", [](QJsonObject& o) {
             QJsonObject f = o.value(QStringLiteral("fonts")).toObject();
             f.insert(QStringLiteral("embedMissing"), true);
             o.insert(QStringLiteral("fonts"), f);
         }, "fonts.embedMissing"},
        {"a discard nobody knows", [](QJsonObject& o) {
             QJsonArray d = o.value(QStringLiteral("discard")).toArray();
             d.append(QStringLiteral("hiddenLayers"));
             o.insert(QStringLiteral("discard"), d);
         }, "discard.hiddenLayers"},
        {"a discard that is no string", [](QJsonObject& o) { o.insert(QStringLiteral("discard"), QJsonArray{7}); }, "discard"},
    };
    for (const Case& c : cases) {
        INFO(c.name);
        QJsonObject spoiled = good;
        c.spoil(spoiled);
        auto read = core::profileFromJson(spoiled);
        REQUIRE_FALSE(read);
        CHECK(keyOf(read.error()) == std::string("error.optimize.badProfile ") + c.field);
    }
    CHECK(core::profileFromJson(good));   // the control: the same spec unspoiled reads
}

TEST_CASE("optimize profile: the store keeps them as a kind of their own, and a built-in's name is not a person's",
          "[optimizeprofile][A-58]")
{
    QTemporaryDir root;
    REQUIRE(root.isValid());
    core::ProfileStore store(root.path());
    store.load();
    REQUIRE(store.saveProfile(core::ProfileKind::Optimize, QStringLiteral("Archive"), core::profileToJson(everything())));
    REQUIRE(store.saveProfile(core::ProfileKind::Imposition, QStringLiteral("Archive"), QJsonObject{{QStringLiteral("x"), 1}}));
    CHECK(store.profileNames(core::ProfileKind::Optimize) == QStringList{QStringLiteral("Archive")});
    CHECK(QFileInfo::exists(QDir(root.path()).filePath(QStringLiteral("profiles/optimize"))));

    // Reserved: a name starting with `:` names a built-in -- refused for this kind, saved and renamed.
    auto reserved = store.saveProfile(core::ProfileKind::Optimize, QStringLiteral(":standard"), core::profileToJson(everything()));
    REQUIRE_FALSE(reserved);
    CHECK(QString(reserved.error().messageKey) == QStringLiteral("error.stamps.badName"));
    auto renamed = store.renameProfile(core::ProfileKind::Optimize, QStringLiteral("Archive"), QStringLiteral(" :smallest"));
    REQUIRE_FALSE(renamed);
    CHECK(QString(renamed.error().messageKey) == QStringLiteral("error.stamps.badName"));
    CHECK(store.saveProfile(core::ProfileKind::Imposition, QStringLiteral(":fine"), QJsonObject{}));   // other kinds as before

    // Rename, then a fresh store over the same root -- what a second process reads.
    REQUIRE(store.renameProfile(core::ProfileKind::Optimize, QStringLiteral("Archive"), QStringLiteral("Scans")));
    core::ProfileStore again(root.path());
    again.load();
    CHECK(again.damaged().isEmpty());
    CHECK(again.profileNames(core::ProfileKind::Optimize) == QStringList{QStringLiteral("Scans")});
    auto json = again.profile(core::ProfileKind::Optimize, QStringLiteral("Scans"));
    REQUIRE(json);
    CHECK(core::profileFromJson(json.value()).value() == everything());

    // A file on disk under a reserved name is damaged, not a profile that shadows a built-in.
    {
        QFile file(QDir(root.path()).filePath(QStringLiteral("profiles/optimize/0123456789abcdef0123456789abcdef.json")));
        REQUIRE(file.open(QIODevice::WriteOnly));
        QJsonObject o{{QStringLiteral("version"), 1}, {QStringLiteral("name"), QStringLiteral(":standard")},
                      {QStringLiteral("spec"), core::profileToJson(everything())}};
        file.write(QJsonDocument(o).toJson());
    }
    core::ProfileStore third(root.path());
    third.load();
    CHECK(third.profileNames(core::ProfileKind::Optimize) == QStringList{QStringLiteral("Scans")});
    CHECK(third.damaged().size() == 1);

    // Delete.
    REQUIRE(third.removeProfile(core::ProfileKind::Optimize, QStringLiteral("Scans")));
    CHECK(third.profileNames(core::ProfileKind::Optimize).isEmpty());
}

TEST_CASE("optimize profile: the setting names a built-in, a person's, or falls back to Standard and says so",
          "[optimizeprofile][A-58]")
{
    QTemporaryDir root;
    REQUIRE(root.isValid());
    core::ProfileStore store(root.path());
    store.load();
    REQUIRE(store.saveProfile(core::ProfileKind::Optimize, QStringLiteral("Scans"), core::profileToJson(everything())));
    QJsonObject unreadable = core::profileToJson(everything());
    unreadable.remove(QStringLiteral("fonts"));
    REQUIRE(store.saveProfile(core::ProfileKind::Optimize, QStringLiteral("Broken"), unreadable));

    const core::ResolvedProfile smallest = core::resolveProfile(QStringLiteral(":smallest"), &store);
    CHECK_FALSE(smallest.fellBack);
    CHECK(smallest.profile == core::builtInProfile(core::BuiltInProfile::Smallest));
    const core::ResolvedProfile scans = core::resolveProfile(QStringLiteral("Scans"), &store);
    CHECK_FALSE(scans.fellBack);
    CHECK(scans.profile == everything());
    for (const char* name : {"Gone", "Broken", ":medium", ""}) {
        INFO(name);
        const core::ResolvedProfile fell = core::resolveProfile(QString::fromLatin1(name), &store);
        CHECK(fell.fellBack);
        CHECK(fell.profile == core::builtInProfile(core::BuiltInProfile::Standard));
        CHECK(fell.name == QString::fromLatin1(name));
    }
    // No store: a person's name cannot be found.
    CHECK(core::resolveProfile(QStringLiteral("Scans"), nullptr).fellBack);

    // The copy a profile asks for: linearization renumbers; the version's number.
    OptimizeProfile p = everything();
    p.renumber = false;
    const core::RewriteOptions plain = core::copyOptions(p, core::PdfVersionTarget::Document, false);
    CHECK_FALSE(plain.renumber);
    CHECK_FALSE(plain.linearize);
    CHECK(plain.version == 0);
    CHECK(plain.optimize == p.optimize);
    CHECK(plain.objectStreams == p.objectStreams);
    const core::RewriteOptions web = core::copyOptions(p, core::PdfVersionTarget::V15, true);
    CHECK(web.renumber);
    CHECK(web.linearize);
    CHECK(web.version == 15);
}

TEST_CASE("optimize profile: the three keys are declared with their defaults and survive a real INI", "[optimizeprofile][settings][A-58]")
{
    QTemporaryDir dir;
    REQUIRE(dir.isValid());
    const QString ini = QDir(dir.path()).filePath(QStringLiteral("settings.ini"));
    {
        core::Settings settings(ini);
        CHECK(settings.get(core::keys::documents::optimizeProfile) == QStringLiteral(":standard"));
        CHECK(settings.get(core::keys::documents::targetPdfVersion) == core::PdfVersionTarget::Document);
        CHECK_FALSE(settings.get(core::keys::documents::linearizeOnSave));
        settings.set(core::keys::documents::optimizeProfile, QStringLiteral("Scans"));
        settings.set(core::keys::documents::targetPdfVersion, core::PdfVersionTarget::V16);
        settings.set(core::keys::documents::linearizeOnSave, true);
        REQUIRE(settings.sync());
    }
    {
        QFile file(ini);
        REQUIRE(file.open(QIODevice::ReadOnly));
        const QByteArray text = file.readAll();
        CHECK(text.contains("targetPdfVersion=1.6"));   // the token is the version a person reads
    }
    core::Settings again(ini);
    CHECK(again.get(core::keys::documents::optimizeProfile) == QStringLiteral("Scans"));
    CHECK(again.get(core::keys::documents::targetPdfVersion) == core::PdfVersionTarget::V16);
    CHECK(again.get(core::keys::documents::linearizeOnSave));
    // Every token reads back as itself; a token nobody wrote is no version.
    for (const core::PdfVersionTarget t : core::kPdfVersionTargets)
        CHECK(core::pdfVersionTargetFromName(core::pdfVersionTargetName(t)) == t);
    CHECK_FALSE(core::pdfVersionTargetFromName("2.0").has_value());
}
