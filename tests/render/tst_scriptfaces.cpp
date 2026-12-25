// tests/render/tst_scriptfaces.cpp -- Stage 8c T2 (`Stage8c-Scripts-Plan.md` D8c-3, D8c-3a): the table walked against
// THIS MACHINE's faces, through the backend's own source (`IDocumentBackend::fontSource`, `DocumentBackendImpl::faceFor`
// over the installed `WinFontResolver`) -- the path the product takes.
//
// Guide case `Stage8c-Scripts-Testing-Guide.md` A-05, and A-06's Windows half. The characters of the down-the-list case
// were CHOSEN FROM THE MEASUREMENT (fontTools over C:\Windows\Fonts, 2026-12-24): Segoe UI covers every letter of its
// seven scripts that Arial, Tahoma or Sylfaen does -- U+1C90 included, which the guide had assumed absent -- so the
// walk is shown on a heavy check mark in a Japanese run (Yu Gothic lacks it, Meiryo has it), a smiling face in a run of
// symbols (Segoe UI lacks it, Segoe UI Symbol has it), a star in a Latin run (no Western family has it) and an emoji no
// face of the table draws (U+1F970; U+1F600 is in Segoe UI Symbol).
//
// What this does NOT cover (convention 19): a machine whose faces differ -- an older Windows, a font removed -- which
// is why the table walks on rather than trusting its first family; and the portable stand-in, `tests/unit/
// tst_facelibrary.cpp`'s. On a machine without Meiryo (CI's windows-2025 runner) the check mark's walk does NOT go
// down the script's own list -- it goes on to every face -- so there the step within the Japanese list is shown only
// by the portable stand-in.

#include <catch2/catch_test_macros.hpp>

#include "core/text/FaceLibrary.h"
#include "core/text/ScriptFaces.h"
#include "pdf/DocumentBackendImpl.h"
#include "pdf/render/FontResolverBridge.h"
#include "platform/win/WinFontResolver.h"

#include <cstdint>
#include <iostream>
#include <string>
#include <vector>

using namespace rawpage;
using core::text::FaceLibrary;
using core::text::HanLanguage;
using core::text::Script;

namespace {

struct FontScope {
    platform::win::WinFontResolver resolver;
    FontScope() { REQUIRE(pdf::render::FontResolverBridge::install(resolver)); }
    ~FontScope() { pdf::render::FontResolverBridge::uninstall(); }
};

QString familyOf(const std::shared_ptr<const core::text::Face>& face)
{
    return face ? face->family() : QStringLiteral("(none)");
}

} // namespace

TEST_CASE("every script of the table finds its first family on this machine", "[8c][8c-A-05]")
{
    FontScope fonts;
    pdf::DocumentBackendImpl backend;
    FaceLibrary faces(backend.fontSource());

    struct Sample {
        char32_t c;
        Script script;
        HanLanguage han;
    };
    const std::vector<Sample> samples{
        {U'\u0101', Script::Latin, HanLanguage::Simplified},      {U'\u03A9', Script::Greek, HanLanguage::Simplified},
        {U'\u0416', Script::Cyrillic, HanLanguage::Simplified},   {U'\u0531', Script::Armenian, HanLanguage::Simplified},
        {U'\u10D0', Script::Georgian, HanLanguage::Simplified},   {U'\u05D0', Script::Hebrew, HanLanguage::Simplified},
        {U'\u0639', Script::Arabic, HanLanguage::Simplified},     {U'\u0915', Script::Devanagari, HanLanguage::Simplified},
        {U'\u0995', Script::Bengali, HanLanguage::Simplified},    {U'\u0A15', Script::Gurmukhi, HanLanguage::Simplified},
        {U'\u0A95', Script::Gujarati, HanLanguage::Simplified},   {U'\u0B15', Script::Oriya, HanLanguage::Simplified},
        {U'\u0B95', Script::Tamil, HanLanguage::Simplified},      {U'\u0C15', Script::Telugu, HanLanguage::Simplified},
        {U'\u0C95', Script::Kannada, HanLanguage::Simplified},    {U'\u0D15', Script::Malayalam, HanLanguage::Simplified},
        {U'\u0D9A', Script::Sinhala, HanLanguage::Simplified},    {U'\u0E01', Script::Thai, HanLanguage::Simplified},
        {U'\u0E81', Script::Lao, HanLanguage::Simplified},        {U'\u1780', Script::Khmer, HanLanguage::Simplified},
        {U'\u1200', Script::Ethiopic, HanLanguage::Simplified},   {U'\u1000', Script::Myanmar, HanLanguage::Simplified},
        {U'\u0F40', Script::Tibetan, HanLanguage::Simplified},    {U'\u6C49', Script::Han, HanLanguage::Simplified},
        {U'\u6F22', Script::Han, HanLanguage::Traditional},       {U'\u6F22', Script::Han, HanLanguage::Japanese},
        {U'\u3042', Script::Hiragana, HanLanguage::Simplified},   {U'\u30A2', Script::Katakana, HanLanguage::Simplified},
        {U'\uD55C', Script::Hangul, HanLanguage::Simplified},     {U'\u3105', Script::Bopomofo, HanLanguage::Simplified},
    };
    for (const Sample& sample : samples) {
        INFO(core::text::scriptName(sample.script) << " U+" << std::hex << static_cast<std::uint32_t>(sample.c));
        REQUIRE(core::text::scriptOf(sample.c) == sample.script);
        const QString first = core::text::familiesFor(sample.script, sample.han).front();
        const auto face = core::text::faceFor(sample.c, sample.script, sample.han, faces);
        REQUIRE(face);
        CHECK(face->family() == first);
        CHECK(core::text::fsTypePermitsSubsetEmbedding(face->fsType()));
        const auto bytes = faces.bytes(face->family());
        REQUIRE(bytes);
        CHECK(bytes->size() == face->byteCount());
        std::cout << "A-05: " << core::text::scriptName(sample.script) << " -> " << face->family().toStdString() << ", "
                  << face->byteCount() << " bytes, fsType " << face->fsType() << ", cmap format " << face->cmapFormat()
                  << ", " << face->mappedCount() << " characters\n";
    }

    // The control: a family that is not installed is ABSENT -- the resolver's substitute is refused for the table,
    // and handed to an ask without `exactFamily`, as a conforming copy makes (Stage 8 T11).
    const QString nowhere = QStringLiteral("RawPage No Such Family");
    CHECK_FALSE(faces.face(nowhere));
    CHECK(faces.absence(nowhere) == core::text::FaceAbsence::NotFound);
    core::FontFaceRequest loose;
    loose.family = nowhere;
    const auto substitute = backend.fontSource()(loose);
    REQUIRE(substitute);
    CHECK_FALSE(substitute.value().empty());
}

TEST_CASE("a character this machine's first family lacks goes down the list", "[8c][8c-A-06]")
{
    FontScope fonts;
    pdf::DocumentBackendImpl backend;
    FaceLibrary faces(backend.fontSource());

    struct Walk {
        char32_t c;
        Script script;
        HanLanguage han;
        const char* lacking;   // the script's first family, which must NOT draw it
        const char* drawnBy;
        const char* elseBy;    // where the walk goes on to when `drawnBy` is not installed here
    };
    // Meiryo is one of Windows' Japanese supplemental fonts: this machine has it, and CI's windows-2025 runner walked past
    // it to every face, where Segoe UI Symbol draws the check mark (run 51659180999, 2026-12-24).
    const std::vector<Walk> walks{
        {U'\u2714', Script::Hiragana, HanLanguage::Japanese, "Yu Gothic", "Meiryo", "Segoe UI Symbol"}, // the script's list
        {U'\u263A', Script::Common, HanLanguage::Simplified, "Segoe UI", "Segoe UI Symbol", nullptr},  // the Common list
        {U'\u2B50', Script::Latin, HanLanguage::Simplified, "Segoe UI", "Segoe UI Symbol", nullptr},   // every face
    };
    for (const Walk& walk : walks) {
        INFO("U+" << std::hex << static_cast<std::uint32_t>(walk.c));
        const auto first = faces.face(QString::fromLatin1(walk.lacking));
        REQUIRE(first);
        REQUIRE_FALSE(first->covers(walk.c));   // the control half: going down is needed
        const bool installed = faces.face(QString::fromLatin1(walk.drawnBy)) != nullptr;
        if (!installed) REQUIRE(walk.elseBy);   // only a walk that names where it goes on to may miss its face
        const QString expected = QString::fromLatin1(installed ? walk.drawnBy : walk.elseBy);
        const QString got = familyOf(core::text::faceFor(walk.c, walk.script, walk.han, faces));
        INFO("expected " << expected.toStdString() << ", drawn by " << got.toStdString());
        CHECK(got == expected);
        std::cout << "A-06: U+" << std::hex << static_cast<std::uint32_t>(walk.c) << std::dec << " -> "
                  << got.toStdString() << (installed ? "" : " (its family is not installed here)") << "\n";
    }

    // In no face of the table: none -- what the typed text refuses by name (T6) and a report draws as its code point.
    CHECK_FALSE(core::text::faceFor(U'\U0001F970', Script::Common, HanLanguage::Simplified, faces));
    // U+1F600, the guide's first choice, is drawn: Segoe UI Symbol has it.
    CHECK(familyOf(core::text::faceFor(U'\U0001F600', Script::Common, HanLanguage::Simplified, faces))
          == QStringLiteral("Segoe UI Symbol"));
}
