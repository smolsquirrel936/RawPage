// tests/unit/tst_facelibrary.cpp -- Stage 8c T2 (`Stage8c-Scripts-Plan.md` D8c-3, D8c-3a): the faces, read and walked,
// against `tests/fonts/`' OFL faces lent by the stand-in (`tests/support/TestFaces.h`). Portable: built and run on
// Linux too, where these faces are the only ones there are.
//
// Guide cases `Stage8c-Scripts-Testing-Guide.md` A-06, A-07 and A-08, and the reader's own case: every glyph id below
// was read from the same files by fontTools 4.61.1 (`TTFont.getBestCmap`, 2026-12-24), an independent reader.
//
// What these do NOT cover (convention 19): Windows' faces -- `tests/render/tst_scriptfaces.cpp` (A-05) walks the table
// against this machine's fonts through the backend's real source; and the REFUSAL by key of a character no face draws
// (`error.edit.typedCharacterRefused`) -- that is the typed text's (T6), which these only hand a null face.

#include <catch2/catch_test_macros.hpp>

#include "core/text/FaceLibrary.h"
#include "core/text/ScriptFaces.h"
#include "tests/support/TestFaces.h"

#include <QDir>
#include <QFile>
#include <QStringList>

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

using namespace rawpage;
using core::text::Face;
using core::text::FaceAbsence;
using core::text::FaceLibrary;
using core::text::HanLanguage;
using core::text::Script;

namespace {

const QString kSans = QStringLiteral("RawPageTestSans-Regular.ttf");
const QString kThai = QStringLiteral("NotoSansThai-Regular.ttf");

// The OS/2 table's offset, found by a reader of the test's own -- not the product's.
std::optional<std::size_t> os2Offset(const std::string& font)
{
    auto u16 = [&](std::size_t at) { return (static_cast<unsigned char>(font[at]) << 8) | static_cast<unsigned char>(font[at + 1]); };
    auto u32 = [&](std::size_t at) {
        return (static_cast<std::uint32_t>(u16(at)) << 16) | static_cast<std::uint32_t>(u16(at + 2));
    };
    const int tables = u16(4);
    for (int i = 0; i < tables; ++i) {
        const std::size_t record = 12 + 16 * static_cast<std::size_t>(i);
        if (font.compare(record, 4, "OS/2") == 0) return u32(record + 8);
    }
    return std::nullopt;
}

std::string withFsType(std::string font, unsigned fsType)
{
    const auto os2 = os2Offset(font);
    REQUIRE(os2.has_value());
    font[*os2 + 8] = static_cast<char>((fsType >> 8) & 0xff);
    font[*os2 + 9] = static_cast<char>(fsType & 0xff);
    return font;
}

QString familyOf(const std::shared_ptr<const Face>& face) { return face ? face->family() : QStringLiteral("(none)"); }

} // namespace

TEST_CASE("a face's cmap reads as fontTools reads it", "[8c][8c-faces]")
{
    struct Probe {
        QString file;
        int format;
        int glyphs;
        std::vector<std::pair<char32_t, unsigned>> ids;
    };
    const std::vector<Probe> probes{
        // format 12 (3,10) beside a format 4: the whole of Unicode read
        {kSans, 12, 5694, {{U'A', 36}, {U'\u0101', 195}, {U'\u10D0', 4074}, {U'\u1C90', 3986}, {U'\u0639', 4351},
                           {U'\u05D0', 4167}, {U'\u0416', 430}, {U'\u0531', 3884}}},
        // format 4 alone
        {kThai, 4, 140, {{U'\u0E01', 29}, {U'\u0E33', 90}}},
        {QStringLiteral("NotoSansDevanagari-Regular.ttf"), 12, 845, {{U'\u0915', 56}, {U'\u094D', 103}}},
        {QStringLiteral("RawPageTestCJKSC-Regular.ttf"), 4, 607, {{U'\u6C49', 328}, {U'A', 34}}},
        {QStringLiteral("RawPageTestCJKKR-Regular.ttf"), 4, 640, {{U'\uD55C', 345}}},
    };
    for (const Probe& probe : probes) {
        INFO(probe.file.toStdString());
        const std::string bytes = tests::testFontBytes(probe.file);
        REQUIRE_FALSE(bytes.empty());
        FaceAbsence why = FaceAbsence::NotFound;
        const auto face = Face::read(QStringLiteral("probe"), bytes, &why);
        REQUIRE(face);
        CHECK(why == FaceAbsence::None);
        CHECK(face->cmapFormat() == probe.format);
        CHECK(face->glyphCount() == probe.glyphs);
        CHECK(face->unitsPerEm() == 1000);
        CHECK(face->fsType() == 0);
        CHECK(face->byteCount() == bytes.size());
        for (const auto& [c, id] : probe.ids) {
            INFO("U+" << std::hex << static_cast<std::uint32_t>(c));
            CHECK(face->glyphFor(c) == id);
        }
        // The control: a character in none of these faces maps nothing.
        CHECK(face->glyphFor(U'\U0001F970') == 0u);
        CHECK_FALSE(face->covers(U'\U0001F970'));
    }

    // Damaged bytes read as no face, never as a read past their end.
    const std::string sans = tests::testFontBytes(kSans);
    FaceAbsence why = FaceAbsence::None;
    CHECK_FALSE(Face::read(QStringLiteral("cut"), std::string_view(sans).substr(0, 200), &why));
    CHECK(why == FaceAbsence::NotAFace);
    CHECK_FALSE(Face::read(QStringLiteral("text"), std::string_view("not a font at all"), &why));
    CHECK(why == FaceAbsence::NotAFace);
    CHECK_FALSE(Face::read(QStringLiteral("empty"), std::string_view(), &why));
    CHECK(why == FaceAbsence::NotAFace);
}

TEST_CASE("a family is read once for its coverage and once more for its bytes", "[8c][8c-faces]")
{
    tests::StandInSource standIn;
    standIn.lending = tests::tableLending();
    FaceLibrary faces(standIn.source());

    const QString segoe = QStringLiteral("Segoe UI");
    REQUIRE(faces.face(segoe));
    REQUIRE(faces.face(segoe));
    CHECK(faces.sourceCalls() == 1);
    CHECK(*standIn.calls == 1);

    // An absence is remembered too.
    const QString missing = QStringLiteral("Ebrima");
    CHECK_FALSE(faces.face(missing));
    CHECK(faces.absence(missing) == FaceAbsence::NotFound);
    CHECK(faces.sourceCalls() == 2);

    // Bytes: asked once more, then kept; never for a family that has no face.
    const auto bytes = faces.bytes(segoe);
    REQUIRE(bytes);
    CHECK(*bytes == tests::testFontBytes(kSans));
    CHECK(faces.bytes(segoe) == bytes);
    CHECK(faces.sourceCalls() == 3);
    CHECK_FALSE(faces.bytes(missing));
    CHECK(faces.sourceCalls() == 3);

    // The control: a library with no source asks nothing and has nothing.
    FaceLibrary none{core::EngineFontSource{}};
    CHECK_FALSE(none.face(segoe));
    CHECK(none.absence(segoe) == FaceAbsence::NoSource);
    CHECK(none.sourceCalls() == 0);
}

TEST_CASE("a character goes down the list and one in no face has none", "[8c][8c-A-06]")
{
    // Segoe UI is lent a face WITHOUT Georgian (the Thai face), Arial one with it: the Georgian letter must go down
    // the Western list to Arial.
    tests::StandInSource standIn;
    standIn.lending = {{QStringLiteral("Segoe UI"), kThai}, {QStringLiteral("Arial"), kSans}};
    FaceLibrary faces(standIn.source());
    const char32_t an = U'\u10D0';   // GEORGIAN LETTER AN
    REQUIRE(core::text::scriptOf(an) == Script::Georgian);

    // The control half: the first family IS there and does not draw it, so going down the list is needed.
    const auto first = faces.face(QStringLiteral("Segoe UI"));
    REQUIRE(first);
    REQUIRE_FALSE(first->covers(an));
    CHECK(familyOf(core::text::faceFor(an, Script::Georgian, HanLanguage::Simplified, faces)) == QStringLiteral("Arial"));

    // Nothing in the script's list draws it: the walk goes on to every face of the table.
    tests::StandInSource elsewhere;
    elsewhere.lending = {{QStringLiteral("Segoe UI"), kThai}, {QStringLiteral("Malgun Gothic"), kSans}};
    FaceLibrary walked(elsewhere.source());
    CHECK(familyOf(core::text::faceFor(an, Script::Georgian, HanLanguage::Simplified, walked)) == QStringLiteral("Malgun Gothic"));

    // A character no face draws: none, with every family of the table asked once.
    tests::StandInSource whole;
    whole.lending = tests::tableLending();
    FaceLibrary all(whole.source());
    CHECK_FALSE(core::text::faceFor(U'\U0001F970', Script::Common, HanLanguage::Simplified, all));
    CHECK(all.sourceCalls() == static_cast<int>(core::text::allFamilies().size()));
}

TEST_CASE("a face whose fsType forbids embedding is absent", "[8c][8c-A-07]")
{
    const std::string sans = tests::testFontBytes(kSans);
    REQUIRE_FALSE(sans.empty());
    const char32_t aMacron = U'\u0101';

    struct Plant {
        unsigned fsType;
        bool permitted;
    };
    // Restricted, bitmap only and no subsetting refused; installable, preview and print, editable, and restricted
    // beside a less restrictive bit (the least restrictive wins) permitted -- pdf/ops/OptimizeOps' rule.
    const std::vector<Plant> plants{{0x0002, false}, {0x0200, false}, {0x0100, false}, {0x0108, false},
                                    {0x0000, true},  {0x0004, true},  {0x0008, true},  {0x0006, true}};
    for (const Plant& plant : plants) {
        INFO("fsType 0x" << std::hex << plant.fsType);
        CHECK(core::text::fsTypePermitsSubsetEmbedding(plant.fsType) == plant.permitted);

        tests::StandInSource standIn;
        standIn.planted = {{QStringLiteral("Segoe UI"), withFsType(sans, plant.fsType)}};
        standIn.lending = {{QStringLiteral("Arial"), kSans}};
        FaceLibrary faces(standIn.source());
        const auto drawn = core::text::faceFor(aMacron, Script::Latin, HanLanguage::Simplified, faces);
        if (plant.permitted) {
            CHECK(familyOf(drawn) == QStringLiteral("Segoe UI"));
            CHECK(faces.absence(QStringLiteral("Segoe UI")) == FaceAbsence::None);
        } else {
            CHECK(familyOf(drawn) == QStringLiteral("Arial"));
            CHECK(faces.absence(QStringLiteral("Segoe UI")) == FaceAbsence::Forbidden);
            CHECK_FALSE(faces.bytes(QStringLiteral("Segoe UI")));
        }
    }
}

TEST_CASE("the stand-in resolves every script of the samples to its first family", "[8c][8c-A-08]")
{
    tests::StandInSource standIn;
    standIn.lending = tests::tableLending();
    FaceLibrary faces(standIn.source());

    QFile samples(tests::testFontsDir() + QStringLiteral("/samples.txt"));
    REQUIRE(samples.open(QIODevice::ReadOnly | QIODevice::Text));
    const QStringList lines = QString::fromUtf8(samples.readAll()).split(QLatin1Char('\n'), Qt::SkipEmptyParts);
    REQUIRE(lines.size() >= 14);

    int checked = 0;
    for (const QString& line : lines) {
        const qsizetype colon = line.indexOf(QLatin1Char(':'));
        REQUIRE(colon > 0);
        const QString name = line.left(colon);
        const QString text = line.mid(colon + 1);
        INFO(name.toStdString());
        HanLanguage han = HanLanguage::Simplified;
        if (name == QLatin1String("Chinese, traditional")) han = HanLanguage::Traditional;
        else if (name == QLatin1String("Japanese")) han = HanLanguage::Japanese;
        else if (name == QLatin1String("Korean")) han = HanLanguage::Korean;

        // The run's script: its first character of a script of its own (Common for a line of punctuation alone).
        Script run = Script::Common;
        for (char32_t c : text.toUcs4()) {
            const Script s = core::text::scriptOf(c);
            if (s != Script::Common && s != Script::Inherited) {
                run = s;
                break;
            }
        }
        for (char32_t c : text.toUcs4()) {
            if (c == U' ') continue;
            INFO("U+" << std::hex << static_cast<std::uint32_t>(c));
            const Script own = core::text::scriptOf(c);
            const Script script = (own == Script::Common || own == Script::Inherited) ? run : own;
            const auto face = core::text::faceFor(c, script, han, faces);
            REQUIRE(face);
            // A character of a script of its own is drawn by that script's FIRST family.
            if (own != Script::Common && own != Script::Inherited) {
                const auto& wanted = core::text::familiesFor(own, han);
                REQUIRE_FALSE(wanted.empty());
                CHECK(face->family() == wanted.front());
            }
            ++checked;
        }
    }
    CHECK(checked > 300);

    // The provenance half: every face in the folder is named in its README, under the OFL.
    QFile readme(tests::testFontsDir() + QStringLiteral("/README.md"));
    REQUIRE(readme.open(QIODevice::ReadOnly | QIODevice::Text));
    const QString provenance = QString::fromUtf8(readme.readAll());
    CHECK(provenance.contains(QLatin1String("SIL Open Font License 1.1")));
    const QStringList faceFiles = QDir(tests::testFontsDir()).entryList({QStringLiteral("*.ttf")}, QDir::Files);
    CHECK(faceFiles.size() == 7);
    for (const QString& file : faceFiles) {
        INFO(file.toStdString());
        CHECK(provenance.contains(file));
    }
}
