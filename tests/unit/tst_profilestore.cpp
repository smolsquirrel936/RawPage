// tst_profilestore -- Stage 6 T10: the custom-stamp library, `core/settings/ProfileStore` (D6-16; guide A-79,
// `Stage6-Annotations-Testing-Guide.md` §5.13).
//
//   * A stamp added is two files under the root -- its image as it was given, and its description -- and a new
//     store over the same root reads it back: name, category, favourite, format.
//   * A-79's damage: a TRUNCATED description, one naming an image that is not there, one out of range and a
//     damaged favourites file are each REPORTED by file name, and every other stamp still loads.
//   * What is not an image -- a PDF among it -- is refused by `add` by key, naming the file the person chose, and
//     nothing is written: a page is `addPage`'s.
//   * Stage 7 T13 (D7-36, Stage 7 guide A-90): a PAGE stamp is its page as the copier copied it, its size in its
//     description and its picture beside it; a page with no picture, or a damaged one, still loads; a page that is
//     not one is refused by key, and its damaged file is reported by `pageOf`. The restart carries one too.
//   * Built-in favourites live in `favourites.json`, by `/Name`; a custom stamp's in its own file.
//   * A-79's restart: the library written by ONE process and read by ANOTHER (`unit.profile_store.restart`,
//     `RunProfileRestart.cmake`), with a control -- an empty root must make the reader fail.
//
// WHAT IT DOES NOT COVER (convention 19): the palette that shows the library and the dialog that adds to it --
// `tests/ui/tst_stamps` -- and the product's root, `%APPDATA%\RawPage\stamps\`, which `app/` chooses and every
// case here replaces with a scratch directory, so no case reads or writes the library of whoever runs it.

#include <catch2/catch_test_macros.hpp>

#include "core/doc/HeaderFooter.h"
#include "core/doc/Stamps.h"
#include "core/doc/Imposition.h"
#include "core/doc/OptimizeProfile.h"
#include "core/doc/Watermark.h"
#include "core/settings/ProfileStore.h"
#include "pdf/ops/ObjectGraphCopier.h"
#include "pdf/ops/PageStamp.h"

#include <QDir>
#include <QFile>
#include <QJsonObject>
#include <QTemporaryDir>
#include <QtGlobal>

#include <algorithm>
#include <cstdio>
#include <optional>
#include <string>
#include <tuple>

using rawpage::core::CustomStamp;
using rawpage::core::ProfileStore;

namespace {

constexpr std::int64_t kNow = 1791106200;

std::string keyOf(const rawpage::core::Error& error)
{
    return std::string(error.messageKey.data(), static_cast<std::size_t>(error.messageKey.size()));
}

QByteArray corpus(const char* relative)
{
    QFile file(QStringLiteral(RAWPAGE_CORPUS_DIR "/") + QLatin1String(relative));
    REQUIRE(file.open(QIODevice::ReadOnly));
    return file.readAll();
}

void writeFile(const QString& path, const QByteArray& bytes)
{
    QFile file(path);
    REQUIRE(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
    REQUIRE(file.write(bytes) == bytes.size());
}

// What one process writes and another reads: a stamp in a category of its own, a favourite signature, and a
// favourite built-in.
void writeLibrary(ProfileStore& store)
{
    auto seal = store.add(QStringLiteral("Seal"), QStringLiteral("Office"), corpus("stamps/seal-rgba.png"), kNow);
    REQUIRE(seal);
    auto signature = store.add(QStringLiteral("My signature"), QLatin1String(ProfileStore::kSignaturesCategory),
                               corpus("stamps/signature.jpg"), kNow + 1);
    REQUIRE(signature);
    REQUIRE(store.setFavourite(signature.value().id, true));
    REQUIRE(store.setFavourite(QStringLiteral("NotApproved"), true));
}

std::string checkLibrary(const ProfileStore& store)
{
    if (!store.damaged().isEmpty()) return "damaged: " + store.damaged().join(QLatin1Char(',')).toStdString();
    std::vector<CustomStamp> images;   // the image stamps -- a page stamp beside them is `checkPage`'s (Stage 7 T13)
    for (const CustomStamp& stamp : store.stamps())
        if (stamp.format != QLatin1String("pdf")) images.push_back(stamp);
    if (images.size() != 2) return "stamps: " + std::to_string(images.size());
    const CustomStamp& seal = images[0];
    const CustomStamp& signature = images[1];
    if (seal.name != QLatin1String("Seal") || seal.category != QLatin1String("Office") || seal.favourite || seal.format != QLatin1String("png"))
        return "the seal";
    if (signature.category != QLatin1String(ProfileStore::kSignaturesCategory) || !signature.favourite || signature.format != QLatin1String("jpg"))
        return "the signature";
    if (!store.isFavourite(QStringLiteral("NotApproved")) || store.isFavourite(QStringLiteral("Approved"))) return "the built-in favourite";
    auto bytes = store.imageBytes(signature.id);
    if (!bytes || bytes.value() != corpus("stamps/signature.jpg")) return "the signature's image";
    return {};
}

// Stage 7 T13: refs-every-kind.pdf's page 3 as a stamp's page, as the backend makes one.
rawpage::core::StampPage pageThree()
{
    const QByteArray bytes = corpus("assembly/refs-every-kind.pdf");
    auto copied = rawpage::pdf::ops::ObjectGraphCopier::copyFile(std::string_view(bytes.constData(), static_cast<std::size_t>(bytes.size())), {2});
    REQUIRE(copied);
    auto page = rawpage::pdf::ops::PageStamp::fromPayload(copied.value().graph);
    REQUIRE(page);
    return page.value();
}

// What the restart's writer adds beside `writeLibrary`'s: a page stamp and its picture.
void writePage(ProfileStore& store)
{
    auto page = store.addPage(QStringLiteral("Page three"), QStringLiteral("Pages"), pageThree(), kNow + 2);
    REQUIRE(page);
    REQUIRE(store.setPreview(page.value().id, corpus("stamps/seal-rgba.png")));
}

std::string checkPage(const ProfileStore& store)
{
    const auto found = std::find_if(store.stamps().begin(), store.stamps().end(),
                                    [](const CustomStamp& s) { return s.format == QLatin1String("pdf"); });
    if (found == store.stamps().end()) return "no page stamp";
    if (found->name != QLatin1String("Page three") || found->category != QLatin1String("Pages")) return "the page stamp's name";
    const rawpage::core::StampPage want = pageThree();
    auto page = store.pageOf(found->id);
    if (!page) return "the page: " + keyOf(page.error());
    if (page.value() != want) return "the page's graph or size";
    if (store.previewBytes(found->id) != std::optional<QByteArray>(corpus("stamps/seal-rgba.png"))) return "the page's picture";
    return {};
}

// Stage 7 T14 (guide A-97): two header/footer profiles, each a whole spec.
rawpage::core::HeaderFooterSpec profileSpec(const QString& centre, double size)
{
    rawpage::core::HeaderFooterSpec spec;
    spec.areas[1] = centre;
    spec.areas[5] = QStringLiteral("Page <<page>> of <<count>>");
    spec.size = size;
    spec.colour = {0.5, 0, 0.25};
    spec.underline = true;
    spec.shrink = true;
    spec.parity = rawpage::core::PageParity::Odd;
    spec.range = QStringLiteral("2-9");
    spec.bates = rawpage::core::BatesFormat{QStringLiteral("LEGAL-"), QStringLiteral("-A"), 8, 1000};
    return spec;
}

// Stage 7 T15 (guide A-97): two watermark profiles -- text, and a picture whose bytes are past the 64 KiB a header/footer
// profile may be, so the watermark kind's own bound is the one read.
rawpage::core::WatermarkSpec watermarkText()
{
    rawpage::core::WatermarkSpec spec;
    spec.text = QStringLiteral("CONFIDENTIAL\nDO NOT COPY");
    spec.size = 54;
    spec.colour = {0.7, 0.1, 0.1};
    spec.opacity = 0.35;
    spec.rotation = -45;
    spec.usage = rawpage::core::WatermarkUsage::PrintOnly;
    spec.parity = rawpage::core::PageParity::Even;
    return spec;
}

rawpage::core::WatermarkSpec watermarkPicture()
{
    QByteArray rgb;
    for (int i = 0; i < 160 * 160; ++i) {
        const quint32 v = static_cast<quint32>(i) * 2654435761u;   // noise: deflate cannot make it small
        rgb.append(static_cast<char>(v >> 24));
        rgb.append(static_cast<char>(v >> 16));
        rgb.append(static_cast<char>(v >> 8));
    }
    auto image = rawpage::core::stampImageFromPixels(160, 160, rgb, QByteArray());
    REQUIRE(image);
    REQUIRE(image.value().data.size() > 64 * 1024);
    rawpage::core::WatermarkSpec spec;
    spec.source = rawpage::core::WatermarkSource::Image;
    spec.image = image.value();
    spec.sourceName = QStringLiteral("noise.png");
    spec.tile = true;
    spec.behind = false;
    spec.anchor = rawpage::core::WatermarkAnchor::TopLeft;
    return spec;
}

// Stage 7 T16 (D7-22, D7-46, guide A-97): an imposition profile -- a marked right-bound booklet on A3.
rawpage::core::ImpositionSpec impositionBooklet()
{
    rawpage::core::ImpositionSpec spec;
    spec.layout = rawpage::core::ImpositionLayout::Booklet;
    spec.binding = rawpage::core::ImpositionBinding::Right;
    spec.sheet = rawpage::core::PdfSize{842.0, 1191.0};
    spec.creep = 0.35;
    spec.duplex = rawpage::core::DuplexFlip::LongEdge;
    spec.cropMarks = spec.sheetLabels = true;
    return spec;
}

// Stage 8 T9 (S8 guide A-58): an optimizer profile unlike every built-in in each part, so a field read back as its
// default would show.
rawpage::core::OptimizeProfile optimizeArchive()
{
    rawpage::core::OptimizeProfile profile = rawpage::core::builtInProfile(rawpage::core::BuiltInProfile::Smallest);
    profile.optimize.images.colour = {120.0, 180.0, 70};
    profile.optimize.images.grey = {0.0, 0.0, 0};
    profile.optimize.images.monochrome = {250.0, 400.0, 0};
    profile.optimize.fonts.unembedStandard = true;
    profile.optimize.discard = rawpage::core::DiscardScripts | rawpage::core::DiscardThumbnails | rawpage::core::DiscardStructureTree;
    profile.optimize.balancePageTree = false;
    profile.renumber = false;
    return profile;
}

void writeProfiles(ProfileStore& store)
{
    REQUIRE(store.saveProfile(rawpage::core::ProfileKind::HeaderFooter, QStringLiteral("Legal"),
                              rawpage::core::specToJson(profileSpec(QStringLiteral("<<date>> CONFIDENTIAL"), 9))));
    REQUIRE(store.saveProfile(rawpage::core::ProfileKind::HeaderFooter, QStringLiteral("draft"),
                              rawpage::core::specToJson(profileSpec(QStringLiteral("Draft"), 14))));
    REQUIRE(store.saveProfile(rawpage::core::ProfileKind::Watermark, QStringLiteral("Confidential"),
                              rawpage::core::watermarkToJson(watermarkText(), true)));
    REQUIRE(store.saveProfile(rawpage::core::ProfileKind::Watermark, QStringLiteral("noise"),
                              rawpage::core::watermarkToJson(watermarkPicture(), true)));
    REQUIRE(store.saveProfile(rawpage::core::ProfileKind::Imposition, QStringLiteral("Zine"),
                              rawpage::core::impositionToJson(impositionBooklet())));
    REQUIRE(store.saveProfile(rawpage::core::ProfileKind::Optimize, QStringLiteral("Archive"),
                              rawpage::core::profileToJson(optimizeArchive())));   // S8 T9
}

std::string checkProfiles(const ProfileStore& store)
{
    if (store.profileNames(rawpage::core::ProfileKind::HeaderFooter) != QStringList{QStringLiteral("draft"), QStringLiteral("Legal")})
        return "the header/footer profiles' names";
    for (const auto& [name, centre, size] : {std::tuple{"Legal", "<<date>> CONFIDENTIAL", 9.0}, std::tuple{"draft", "Draft", 14.0}}) {
        auto json = store.profile(rawpage::core::ProfileKind::HeaderFooter, QLatin1String(name));
        if (!json) return std::string("the profile ") + name;
        auto spec = rawpage::core::specFromJson(json.value());
        if (!spec || !(spec.value() == profileSpec(QString::fromUtf8(centre), size))) return std::string("the spec of ") + name;
    }
    if (store.profileNames(rawpage::core::ProfileKind::Watermark) != QStringList{QStringLiteral("Confidential"), QStringLiteral("noise")})
        return "the watermark profiles' names";
    for (const auto& [name, want] : {std::pair{"Confidential", watermarkText()}, std::pair{"noise", watermarkPicture()}}) {
        auto json = store.profile(rawpage::core::ProfileKind::Watermark, QLatin1String(name));
        if (!json) return std::string("the watermark profile ") + name;
        auto spec = rawpage::core::watermarkFromJson(json.value(), true);
        if (!spec || !(spec.value() == want)) return std::string("the watermark spec of ") + name;
    }
    // Stage 7 T16: the imposition kind, apart from the others.
    if (store.profileNames(rawpage::core::ProfileKind::Imposition) != QStringList{QStringLiteral("Zine")}) return "the imposition profiles' names";
    auto json = store.profile(rawpage::core::ProfileKind::Imposition, QStringLiteral("Zine"));
    if (!json) return "the imposition profile";
    auto imposition = rawpage::core::impositionFromJson(json.value());
    if (!imposition || !(imposition.value() == impositionBooklet())) return "the imposition spec";
    // Stage 8 T9 (S8 guide A-58): the optimizer's kind, apart from the others, every option as written.
    if (store.profileNames(rawpage::core::ProfileKind::Optimize) != QStringList{QStringLiteral("Archive")}) return "the optimizer profiles' names";
    auto optimize = store.profile(rawpage::core::ProfileKind::Optimize, QStringLiteral("Archive"));
    if (!optimize) return "the optimizer profile";
    auto profile = rawpage::core::profileFromJson(optimize.value());
    if (!profile || !(profile.value() == optimizeArchive())) return "the optimizer profile's options";
    return {};
}

} // namespace

TEST_CASE("profile store: a page stamp is its page, its size and its picture, and a new store reads all three",
          "[profilestore][A-90][D7-36]")
{
    QTemporaryDir root;
    REQUIRE(root.isValid());
    ProfileStore store(root.filePath(QStringLiteral("stamps")));
    store.load();
    const rawpage::core::StampPage three = pageThree();
    auto page = store.addPage(QStringLiteral("Page three"), QStringLiteral("Pages"), three, kNow);
    REQUIRE(page);
    CHECK(page.value().format == QStringLiteral("pdf"));
    const QString id = page.value().id;
    // No picture yet: the stamp is whole without one.
    CHECK_FALSE(store.previewBytes(id).has_value());
    CHECK(QDir(store.root()).entryList(QDir::Files).size() == 2);   // the page and its description
    // An image stamp's bytes it has none of; a picture that is no PNG is refused.
    CHECK(keyOf(store.imageBytes(id).error()) == "error.stamps.damaged");
    CHECK(keyOf(store.setPreview(id, corpus("stamps/signature.jpg")).error()) == "error.stamps.notAnImage");
    REQUIRE(store.setPreview(id, corpus("stamps/seal-rgba.png")));
    CHECK(QDir(store.root()).entryList(QDir::Files).size() == 3);

    ProfileStore again(store.root());
    again.load();
    CHECK(again.damaged().isEmpty());
    INFO(checkPage(again));
    CHECK(checkPage(again).empty());
    REQUIRE(again.find(id));
    CHECK(again.find(id)->pageWidth == three.width);
    CHECK(again.find(id)->pageHeight == three.height);

    // A DAMAGED picture is no picture -- the stamp still loads and places. A damaged PAGE is reported when it is read.
    writeFile(QDir(store.root()).filePath(id + QStringLiteral(".preview.png")), QByteArray("not a png"));
    ProfileStore third(store.root());
    third.load();
    CHECK(third.damaged().isEmpty());
    CHECK_FALSE(third.previewBytes(id).has_value());
    REQUIRE(third.pageOf(id));
    writeFile(QDir(store.root()).filePath(id + QStringLiteral(".pdf")), QByteArray("truncated"));
    CHECK(keyOf(third.pageOf(id).error()) == "error.stamps.damaged");
    // A size no page has, in the description: reported by name at load.
    QFile description(QDir(store.root()).filePath(id + QStringLiteral(".json")));
    REQUIRE(description.open(QIODevice::ReadOnly));
    QByteArray json = description.readAll();
    description.close();
    json.replace("\"pageWidth\"", "\"pageWidth\": 0, \"was\"");
    writeFile(description.fileName(), json);
    ProfileStore fourth(store.root());
    fourth.load();
    CHECK(fourth.damaged() == QStringList{id + QStringLiteral(".json")});

    // Removed: all three files go.
    REQUIRE(again.remove(id));
    CHECK(QDir(store.root()).entryList(QDir::Files).isEmpty());

    // Refused before anything is written: no page, and a page no size can show.
    ProfileStore empty(root.filePath(QStringLiteral("other")));
    empty.load();
    CHECK(keyOf(empty.addPage(QStringLiteral("x"), QStringLiteral("Pages"), rawpage::core::StampPage{QByteArray("nope"), 100, 100}, kNow,
                              QStringLiteral("nope.pdf")).error()) == "error.stamps.notAPage");
    CHECK(keyOf(empty.addPage(QStringLiteral("x"), QStringLiteral("Pages"), rawpage::core::StampPage{three.graph, 1.0, 100}, kNow).error())
          == "error.stamps.notAPage");
    CHECK(keyOf(empty.addPage(QStringLiteral(" "), QStringLiteral("Pages"), three, kNow).error()) == "error.stamps.badName");
    CHECK_FALSE(QDir(empty.root()).exists());
}

TEST_CASE("profile store: a stamp is its image and its description and a new store reads both", "[profilestore][A-79]")
{
    QTemporaryDir root;
    REQUIRE(root.isValid());
    ProfileStore store(root.filePath(QStringLiteral("stamps")));
    store.load();   // a root that does not exist yet is an empty library, not a damaged one
    CHECK(store.stamps().empty());
    CHECK(store.damaged().isEmpty());

    writeLibrary(store);
    const QStringList files = QDir(store.root()).entryList(QDir::Files, QDir::Name);
    CHECK(files.size() == 5);   // two images, two descriptions, the favourites
    CHECK(store.categories() == QStringList({QLatin1String(ProfileStore::kSignaturesCategory), QStringLiteral("Office")}));

    ProfileStore again(store.root());
    again.load();
    INFO(checkLibrary(again));
    CHECK(checkLibrary(again).empty());

    // Renamed, refiled and removed -- each written at once.
    const QString seal = again.stamps()[0].id;
    REQUIRE(again.rename(seal, QStringLiteral("Office seal")));
    REQUIRE(again.setCategory(seal, QStringLiteral("Seals")));
    ProfileStore third(store.root());
    third.load();
    REQUIRE(third.find(seal));
    CHECK(third.find(seal)->name == QStringLiteral("Office seal"));
    CHECK(third.find(seal)->category == QStringLiteral("Seals"));
    REQUIRE(third.remove(seal));
    ProfileStore fourth(store.root());
    fourth.load();
    CHECK(fourth.stamps().size() == 1);
    CHECK(QDir(store.root()).entryList(QDir::Files).size() == 3);
}

TEST_CASE("profile store: a damaged file is reported by name and the rest of the library loads", "[profilestore][A-79]")
{
    QTemporaryDir root;
    REQUIRE(root.isValid());
    ProfileStore store(root.filePath(QStringLiteral("stamps")));
    store.load();
    writeLibrary(store);
    auto third = store.add(QStringLiteral("Third"), QStringLiteral("Office"), corpus("stamps/seal-rgba.png"), kNow + 2);
    auto fourth = store.add(QStringLiteral("Fourth"), QStringLiteral("Office"), corpus("stamps/seal-rgba.png"), kNow + 3);
    REQUIRE(third);
    REQUIRE(fourth);
    const QDir dir(store.root());

    // TRUNCATED: the seal's description cut in half, as a crash mid-write of anything but `QSaveFile` would leave it.
    const QString sealFile = store.stamps()[0].id + QStringLiteral(".json");
    QFile description(dir.filePath(sealFile));
    REQUIRE(description.open(QIODevice::ReadOnly));
    const QByteArray whole = description.readAll();
    description.close();
    writeFile(dir.filePath(sealFile), whole.left(whole.size() / 2));
    // An image gone, and a category no person can type.
    REQUIRE(QFile::remove(dir.filePath(third.value().id + QStringLiteral(".png"))));
    QByteArray outOfRange = whole;
    outOfRange.replace("\"Office\"", "\":nobody\"");
    writeFile(dir.filePath(fourth.value().id + QStringLiteral(".json")), outOfRange);
    // And the favourites file, truncated.
    writeFile(dir.filePath(QStringLiteral("favourites.json")), QByteArray("{\"builtIn\": [\"NotAppr"));

    ProfileStore damaged(store.root());
    damaged.load();
    const QStringList reported = damaged.damaged();
    INFO(reported.join(QLatin1Char(' ')).toStdString());
    CHECK(reported.size() == 4);
    CHECK(reported.contains(sealFile));
    CHECK(reported.contains(third.value().id + QStringLiteral(".json")));
    CHECK(reported.contains(fourth.value().id + QStringLiteral(".json")));
    CHECK(reported.contains(QStringLiteral("favourites.json")));
    // The rest of the library: the signature, still a favourite.
    REQUIRE(damaged.stamps().size() == 1);
    CHECK(damaged.stamps()[0].name == QStringLiteral("My signature"));
    CHECK(damaged.stamps()[0].favourite);
    CHECK_FALSE(damaged.isFavourite(QStringLiteral("NotApproved")));   // the damaged list lost, not invented
}

TEST_CASE("profile store: what is not an image is refused by name and nothing is written", "[profilestore][A-78]")
{
    QTemporaryDir root;
    REQUIRE(root.isValid());
    ProfileStore store(root.filePath(QStringLiteral("stamps")));
    store.load();
    auto pdf = store.add(QStringLiteral("A page"), QStringLiteral("Office"), corpus("ordinary/text-a4.pdf"), kNow, QStringLiteral("text-a4.pdf"));
    REQUIRE_FALSE(pdf);
    CHECK(keyOf(pdf.error()) == "error.stamps.notAnImage");
    CHECK(pdf.error().context == QStringLiteral("text-a4.pdf"));
    CHECK_FALSE(QDir(store.root()).exists());

    CHECK(keyOf(store.add(QStringLiteral("  "), QStringLiteral("Office"), corpus("stamps/seal-rgba.png"), kNow).error()) == "error.stamps.badName");
    CHECK(keyOf(store.add(QStringLiteral("Seal"), QStringLiteral(":mine"), corpus("stamps/seal-rgba.png"), kNow).error()) == "error.stamps.badName");
    CHECK(ProfileStore::imageFormatOf(corpus("stamps/seal-rgba.png")) == QStringLiteral("png"));
    CHECK(ProfileStore::imageFormatOf(corpus("stamps/signature.jpg")) == QStringLiteral("jpg"));
    CHECK(ProfileStore::imageFormatOf(QByteArray("%PDF-1.7")).isEmpty());
}

// ==========================================================================================
// A-97 -- header/footer profiles: saved, loaded, replaced, deleted (Stage 7 T14, D7-22)
// ==========================================================================================

TEST_CASE("profile store: a header/footer profile is its whole spec under its name -- saved, replaced, deleted, and a damaged one named", "[profilestore][A-97]")
{
    QTemporaryDir scratch;
    REQUIRE(scratch.isValid());
    const QString root = QDir(scratch.path()).filePath(QStringLiteral("stamps"));
    {
        ProfileStore store(root);
        store.load();
        CHECK(store.profileNames(rawpage::core::ProfileKind::HeaderFooter).isEmpty());
        writeProfiles(store);
        CHECK(checkProfiles(store).empty());
        // Saved again under the same name: REPLACED, not a second one.
        REQUIRE(store.saveProfile(rawpage::core::ProfileKind::HeaderFooter, QStringLiteral("draft"),
                                  rawpage::core::specToJson(profileSpec(QStringLiteral("Draft"), 14))));
        CHECK(store.profileNames(rawpage::core::ProfileKind::HeaderFooter).size() == 2);
        CHECK(QDir(QDir(root).filePath(QStringLiteral("profiles/headerFooter"))).entryList(QDir::Files).size() == 2);
        CHECK_FALSE(store.saveProfile(rawpage::core::ProfileKind::HeaderFooter, QStringLiteral("   "), QJsonObject{}));
        CHECK(store.profile(rawpage::core::ProfileKind::HeaderFooter, QStringLiteral("nothing")).error().messageKey
              == QLatin1String("error.profiles.unknown"));
    }
    // A NEW store reads both; one deleted; a damaged file reported by name and the other kept.
    ProfileStore again(root);
    again.load();
    CHECK(checkProfiles(again).empty());
    REQUIRE(again.removeProfile(rawpage::core::ProfileKind::HeaderFooter, QStringLiteral("draft")));
    CHECK(again.profileNames(rawpage::core::ProfileKind::HeaderFooter) == QStringList{QStringLiteral("Legal")});
    {
        QFile broken(QDir(root).filePath(QStringLiteral("profiles/headerFooter/0123456789abcdef0123456789abcdef.json")));
        REQUIRE(broken.open(QIODevice::WriteOnly));
        broken.write("{ not json");
    }
    ProfileStore third(root);
    third.load();
    CHECK(third.profileNames(rawpage::core::ProfileKind::HeaderFooter) == QStringList{QStringLiteral("Legal")});
    CHECK(third.damaged() == QStringList{QStringLiteral("profiles/headerFooter/0123456789abcdef0123456789abcdef.json")});
    CHECK(third.stamps().empty());   // the stamp library is not confused by the profiles beside it
}

// S7 guide I-36 (D7-49): a rename keeps the profile's spec and its FILE -- one file before and after, read back under the
// new name by a new store -- and refuses an unknown profile, a bad name and a name another profile of the kind has; a
// name another KIND has is free.
TEST_CASE("profile store: a renamed profile keeps its spec and its file and a taken name is refused", "[profilestore][A-97][I-36]")
{
    QTemporaryDir scratch;
    REQUIRE(scratch.isValid());
    const QString root = QDir(scratch.path()).filePath(QStringLiteral("stamps"));
    const QDir files(QDir(root).filePath(QStringLiteral("profiles/headerFooter")));
    QStringList before;
    {
        ProfileStore store(root);
        store.load();
        writeProfiles(store);   // header/footer "Legal" and "draft"; watermark "Confidential" and "noise"
        before = files.entryList(QDir::Files);
        REQUIRE(before.size() == 2);
        REQUIRE(store.renameProfile(rawpage::core::ProfileKind::HeaderFooter, QStringLiteral("draft"), QStringLiteral("  Court  ")));
        CHECK(store.profileNames(rawpage::core::ProfileKind::HeaderFooter) == QStringList{QStringLiteral("Court"), QStringLiteral("Legal")});
        CHECK(files.entryList(QDir::Files) == before);   // the same file, rewritten -- not a second one
        CHECK(store.profile(rawpage::core::ProfileKind::HeaderFooter, QStringLiteral("draft")).error().messageKey
              == QLatin1String("error.profiles.unknown"));

        const auto refusal = [&store](const QString& from, const QString& to) {
            const rawpage::core::Status status = store.renameProfile(rawpage::core::ProfileKind::HeaderFooter, from, to);
            return status ? QString() : QString(status.error().messageKey);
        };
        CHECK(refusal(QStringLiteral("Court"), QStringLiteral("Legal")) == QStringLiteral("error.profiles.nameTaken"));
        CHECK(refusal(QStringLiteral("nothing"), QStringLiteral("New")) == QStringLiteral("error.profiles.unknown"));
        CHECK(refusal(QStringLiteral("Court"), QStringLiteral("   ")) == QStringLiteral("error.stamps.badName"));
        CHECK(refusal(QStringLiteral("Court"), QString(ProfileStore::kMaxNameLength + 1, QLatin1Char('x')))
              == QStringLiteral("error.stamps.badName"));
        CHECK(refusal(QStringLiteral("Court"), QStringLiteral("Court")).isEmpty());          // its own name: nothing to do
        CHECK(refusal(QStringLiteral("Court"), QStringLiteral("Confidential")).isEmpty());   // a WATERMARK's name: free here
        CHECK(store.profileNames(rawpage::core::ProfileKind::Watermark)
              == QStringList{QStringLiteral("Confidential"), QStringLiteral("noise")});   // and the watermark untouched
        REQUIRE(store.renameProfile(rawpage::core::ProfileKind::HeaderFooter, QStringLiteral("Confidential"), QStringLiteral("Court")));
    }
    // A NEW store reads the renamed profile with the spec "draft" was saved with, and no damage.
    ProfileStore again(root);
    again.load();
    CHECK(again.damaged().isEmpty());
    CHECK(again.profileNames(rawpage::core::ProfileKind::HeaderFooter) == QStringList{QStringLiteral("Court"), QStringLiteral("Legal")});
    auto json = again.profile(rawpage::core::ProfileKind::HeaderFooter, QStringLiteral("Court"));
    REQUIRE(json);
    auto spec = rawpage::core::specFromJson(json.value());
    REQUIRE(spec);
    CHECK(spec.value() == profileSpec(QStringLiteral("Draft"), 14));
    CHECK(files.entryList(QDir::Files) == before);
}

TEST_CASE("profile store: a watermark profile is its whole spec with its picture, beside the header/footer ones and apart from them", "[profilestore][A-97]")
{
    QTemporaryDir scratch;
    REQUIRE(scratch.isValid());
    const QString root = QDir(scratch.path()).filePath(QStringLiteral("stamps"));
    {
        ProfileStore store(root);
        store.load();
        writeProfiles(store);
        CHECK(checkProfiles(store).empty());
        CHECK(QDir(QDir(root).filePath(QStringLiteral("profiles/watermark"))).entryList(QDir::Files).size() == 2);
        // Removing a watermark profile leaves the header/footer one of a similar name alone, and the reverse.
        REQUIRE(store.removeProfile(rawpage::core::ProfileKind::Watermark, QStringLiteral("noise")));
        CHECK(store.profileNames(rawpage::core::ProfileKind::HeaderFooter).size() == 2);
        CHECK_FALSE(store.removeProfile(rawpage::core::ProfileKind::Watermark, QStringLiteral("Legal")));
    }
    ProfileStore again(root);
    again.load();
    CHECK(again.profileNames(rawpage::core::ProfileKind::Watermark) == QStringList{QStringLiteral("Confidential")});
    CHECK(again.damaged().isEmpty());
}

// ---- The restart, as two processes (`RunProfileRestart.cmake`) --------------------------------------
// HIDDEN: each needs `RAWPAGE_PROFILE_PROBE_ROOT` and is run by the script, the writer first.

TEST_CASE("profile store restart probe writes", "[.][restart]")
{
    const QString root = qEnvironmentVariable("RAWPAGE_PROFILE_PROBE_ROOT");
    REQUIRE_FALSE(root.isEmpty());
    ProfileStore store(root);
    store.load();
    REQUIRE(store.stamps().empty());
    writeLibrary(store);
    writePage(store);   // Stage 7 T13: and a page stamp with its picture (guide A-90)
    writeProfiles(store);   // Stage 7 T14: and two header/footer profiles (guide A-97)
}

TEST_CASE("profile store restart probe reads", "[.][restart]")
{
    const QString root = qEnvironmentVariable("RAWPAGE_PROFILE_PROBE_ROOT");
    REQUIRE_FALSE(root.isEmpty());
    ProfileStore store(root);
    store.load();
    std::string wrong = checkPage(store);
    if (wrong.empty()) wrong = checkLibrary(store);
    if (wrong.empty()) wrong = checkProfiles(store);
    INFO("what did not survive the restart: " << wrong);
    CHECK(wrong.empty());
    std::printf("profile store restart: a category, a favourite signature, a favourite built-in, a page stamp with "
                "its picture, two header/footer profiles, two watermark profiles, an imposition profile and an optimizer profile read back "
                "by a second process\n");
}
