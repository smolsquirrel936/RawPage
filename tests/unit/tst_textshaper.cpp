// tests/unit/tst_textshaper.cpp -- Stage 8c T3 (`Stage8c-Scripts-Plan.md` D8c-4, D8c-4a): order, runs, shapes and
// lines, against `tests/fonts/`' faces lent by the stand-in (`tests/support/TestFaces.h`). Portable.
//
// Guide cases `Stage8c-Scripts-Testing-Guide.md` A-09 (UAX #9's own conformance file, as ICU 78.3 ships it --
// `tests/unicode/README.md`), A-10, A-11 (HarfBuzz's own shapings, recorded by `tests/unicode/record-hb-shape.py`) and
// A-12 (Stage 6's layout as the reference for Latin and CJK, ICU's WORD breaks for Thai).
//
// What these do NOT cover (convention 19): Windows' faces (A-14's, at T4, draws through them); whether a shaping is
// linguistically right beyond HarfBuzz's own (M-03); and the typed text's use of the shaper (T6).

#include <catch2/catch_test_macros.hpp>

#include "core/doc/TypedText.h"
#include "core/text/FaceLibrary.h"
#include "core/text/TextShaper.h"
#include "tests/fuzz/TextShaperFuzzBody.h"
#include "tests/support/TestFaces.h"

#include <QDir>
#include <QFile>
#include <QString>
#include <QStringList>

#include <unicode/ubrk.h>
#include <zlib.h>

#include <cmath>
#include <cstdint>
#include <random>
#include <set>
#include <sstream>
#include <string>
#include <vector>

using namespace rawpage;
using core::text::FaceLibrary;
using core::text::RunKind;
using core::text::Script;
using core::text::ShapedParagraph;
using core::text::ShapedRun;
using core::text::ShapeOptions;
using core::text::TextShaper;

namespace {

ShapeOptions withHelvetica(core::text::HanLanguage han = core::text::HanLanguage::Simplified)
{
    ShapeOptions options;
    options.han = han;
    options.helvetica = [](char32_t c) -> std::optional<int> {
        const auto code = core::winAnsiCode(c);
        if (!code) return std::nullopt;
        return core::helveticaWidth(*code);
    };
    return options;
}

struct Shaping {
    tests::StandInSource standIn;
    FaceLibrary faces;
    TextShaper shaper;
    Shaping() : standIn{tests::tableLending(), {}, std::make_shared<int>(0)}, faces(standIn.source()), shaper(faces) {}
};

std::string gunzip(const QString& path)
{
    QFile in(path);
    REQUIRE(in.open(QIODevice::ReadOnly));
    const QByteArray packed = in.readAll();
    z_stream z{};
    REQUIRE(inflateInit2(&z, 16 + MAX_WBITS) == Z_OK);
    z.next_in = reinterpret_cast<Bytef*>(const_cast<char*>(packed.constData()));
    z.avail_in = static_cast<uInt>(packed.size());
    std::string out;
    char chunk[1 << 16];
    int status = Z_OK;
    while (status == Z_OK) {
        z.next_out = reinterpret_cast<Bytef*>(chunk);
        z.avail_out = sizeof chunk;
        status = inflate(&z, Z_NO_FLUSH);
        out.append(chunk, sizeof chunk - z.avail_out);
    }
    inflateEnd(&z);
    REQUIRE(status == Z_STREAM_END);
    return out;
}

QString fromCodePoints(const std::vector<char32_t>& cps)
{
    QString s;
    for (const char32_t c : cps) {
        if (c > 0xFFFF) {
            s += QChar(QChar::highSurrogate(c));
            s += QChar(QChar::lowSurrogate(c));
        } else {
            s += QChar(static_cast<char16_t>(c));
        }
    }
    return s;
}

std::string describe(const ShapedRun& run, const QString& text)
{
    std::ostringstream os;
    os << "[" << run.start << "," << run.end << ") "
       << (run.kind == RunKind::Helvetica ? "Helvetica" : run.kind == RunKind::Embedded ? "Embedded" : "Uncovered")
       << " level " << int(run.level) << " " << core::text::scriptName(run.script) << " "
       << (run.face ? run.face->family().toStdString() : std::string("-")) << " '"
       << text.mid(run.start, run.end - run.start).toStdString() << "'";
    return os.str();
}

} // namespace

TEST_CASE("bidi levels and display order equal UAX 9's conformance file", "[8c][8c-A-09]")
{
    const std::string file = gunzip(QStringLiteral(RAWPAGE_UNICODE_DIR "/BidiCharacterTest.txt.gz"));
    std::istringstream lines(file);
    std::string line;
    int cases = 0, wrongLevels = 0, wrongOrder = 0, wrongParagraph = 0, rightToLeftCases = 0, shortcut = 0;
    std::vector<std::string> firstFailures;
    while (std::getline(lines, line)) {
        if (line.empty() || line[0] == '#') continue;
        std::vector<std::string> fields;
        std::istringstream split(line);
        for (std::string field; std::getline(split, field, ';');) fields.push_back(field);
        REQUIRE(fields.size() >= 5);

        std::vector<char32_t> cps;
        {
            std::istringstream in(fields[0]);
            for (std::string hex; in >> hex;) cps.push_back(static_cast<char32_t>(std::stoul(hex, nullptr, 16)));
        }
        const int direction = std::stoi(fields[1]);
        const int paragraph = std::stoi(fields[2]);
        std::vector<int> expectedLevels;   // -1 for x
        {
            std::istringstream in(fields[3]);
            for (std::string l; in >> l;) expectedLevels.push_back(l == "x" ? -1 : std::stoi(l));
        }
        std::vector<int> expectedOrder;
        {
            std::istringstream in(fields[4]);
            for (int i; in >> i;) expectedOrder.push_back(i);
        }
        REQUIRE(expectedLevels.size() == cps.size());
        ++cases;

        const QString text = fromCodePoints(cps);
        const auto bidi = core::text::bidiLevels(
            text, direction == 2 ? std::nullopt : std::optional<std::uint8_t>(static_cast<std::uint8_t>(direction)));
        REQUIRE(bidi.levels.size() == static_cast<std::size_t>(text.size()));
        // One level per code point: the level of its first UTF-16 unit.
        std::vector<std::uint8_t> perCodePoint;
        for (int i = 0; i < text.size(); ++i) {
            perCodePoint.push_back(bidi.levels[static_cast<std::size_t>(i)]);
            if (text[i].isHighSurrogate() && i + 1 < text.size()) ++i;
        }
        bool levelsOk = bidi.paragraph == paragraph;
        if (bidi.paragraph != paragraph) ++wrongParagraph;
        for (std::size_t k = 0; k < cps.size(); ++k) {
            const int got = perCodePoint[k] == core::text::kBidiRemoved ? -1 : perCodePoint[k];
            if (got != expectedLevels[k]) levelsOk = false;
        }
        // ICU's documented shortcut, which its own conformance test excuses the same way (icu4c
        // source/test/intltest/bidiconf.cpp, checkLevels): text whose levels are all even, or all odd, is returned
        // with every level the paragraph's -- `a LRE b PDF` gives b 0, not 2 -- which reorders identically. Excused
        // only when the expected and the actual levels have the same direction bits; counted, and the order is
        // still checked in full.
        const auto directionBits = [](const std::vector<int>& ls) {
            int bits = 0;
            for (const int l : ls)
                if (l >= 0) bits |= (l & 1) ? 2 : 1;
            return bits;
        };
        if (!levelsOk && bidi.paragraph == paragraph) {
            std::vector<int> got;
            for (const std::uint8_t l : perCodePoint) got.push_back(l == core::text::kBidiRemoved ? -1 : l);
            const int bits = directionBits(expectedLevels);
            if (bits != 3 && bits == directionBits(got)) {
                levelsOk = true;
                ++shortcut;
            }
        }
        if (!levelsOk) ++wrongLevels;
        const std::vector<int> order = core::text::displayOrder(perCodePoint);
        if (order != expectedOrder) ++wrongOrder;
        if (std::any_of(expectedLevels.begin(), expectedLevels.end(), [](int l) { return l > 0 && (l & 1); }))
            ++rightToLeftCases;
        if ((!levelsOk || order != expectedOrder) && firstFailures.size() < 5) {
            std::string got = line + "  -- got " + std::to_string(bidi.paragraph) + ";";
            for (const std::uint8_t l : perCodePoint) got += l == core::text::kBidiRemoved ? " x" : " " + std::to_string(l);
            firstFailures.push_back(got);
        }
    }
    INFO("cases " << cases << ", right-to-left " << rightToLeftCases << ", wrong paragraph " << wrongParagraph
                  << ", wrong levels " << wrongLevels << ", wrong order " << wrongOrder << ", ICU's shortcut " << shortcut);
    std::string failures;
    for (const std::string& failure : firstFailures) failures += failure + "\n";
    INFO(failures);
    CHECK(cases == 91670);
    CHECK(rightToLeftCases > 1000);
    CHECK(wrongParagraph == 0);
    CHECK(wrongLevels == 0);
    CHECK(wrongOrder == 0);
    CHECK(shortcut < 10);   // the excuse is rare -- 1 in ICU 78.3's copy -- and must stay so
}

TEST_CASE("runs break where script and level and face change", "[8c][8c-A-10]")
{
    Shaping s;
    struct Expected {
        int start, end;
        RunKind kind;
        int level;
        const char* family;   // nullptr for Helvetica
    };
    struct Case {
        QString text;
        core::text::HanLanguage han;
        std::vector<Expected> runs;
    };
    const QString segoe = QStringLiteral("Segoe UI");
    const std::vector<Case> cases{
        // The Latin and its punctuation and space in Helvetica; the Arabic one right-to-left run.
        {QStringLiteral(u"Ali said: \u0645\u0631\u062D\u0628\u0627"), core::text::HanLanguage::Simplified,
         {{0, 10, RunKind::Helvetica, 0, nullptr}, {10, 15, RunKind::Embedded, 1, "Segoe UI"}}},
        // The Cyrillic word embedded; its colon, digits, spaces and euro sign Helvetica, as Windows-1252 holds them.
        {QStringLiteral(u"\u0426\u0435\u043D\u0430: 25 \u20AC"), core::text::HanLanguage::Simplified,
         {{0, 4, RunKind::Embedded, 0, "Segoe UI"}, {4, 10, RunKind::Helvetica, 0, nullptr}}},
        // The same euro sign in a Latin line stays Helvetica.
        {QStringLiteral(u"Price: 25 \u20AC"), core::text::HanLanguage::Simplified, {{0, 11, RunKind::Helvetica, 0, nullptr}}},
        // The word, its conjuncts and viramas, one run; the space and the bracketed Latin Helvetica.
        {QStringLiteral(u"\u0915\u094D\u0937\u0924\u094D\u0930\u093F\u092F (Kshatriya)"), core::text::HanLanguage::Simplified,
         {{0, 8, RunKind::Embedded, 0, "Nirmala UI"}, {8, 20, RunKind::Helvetica, 0, nullptr}}},
        // Kana makes the span Japanese, so the ideographs are in the Japanese face; Han and kana are two scripts.
        {QStringLiteral(u"\u65E5\u672C\u8A9E\u306EEnglish"), core::text::HanLanguage::Simplified,
         {{0, 3, RunKind::Embedded, 0, "Yu Gothic"}, {3, 4, RunKind::Embedded, 0, "Yu Gothic"}, {4, 11, RunKind::Helvetica, 0, nullptr}}},
        // A combining mark stays with its letter: e + U+0301 is not Windows-1252, so the cluster is drawn embedded.
        {QStringLiteral(u"cafe\u0301"), core::text::HanLanguage::Simplified,
         {{0, 3, RunKind::Helvetica, 0, nullptr}, {3, 5, RunKind::Embedded, 0, "Segoe UI"}}},
        // A mark shown on a dotted circle: Segoe UI draws the circle but not the Devanagari stress sign, so the
        // CLUSTER is set in the first face that draws both -- never the circle in one face and its mark in another.
        {QStringLiteral(u"\u25CC\u0951"), core::text::HanLanguage::Simplified,
         {{0, 2, RunKind::Embedded, 0, "Nirmala UI"}}},
        // A character no face draws is its own run, uncovered.
        {QStringLiteral(u"ok \U0001F970"), core::text::HanLanguage::Simplified,
         {{0, 3, RunKind::Helvetica, 0, nullptr}, {3, 5, RunKind::Uncovered, 0, nullptr}}},
    };
    (void)segoe;
    for (const Case& c : cases) {
        INFO(c.text.toStdString());
        const ShapedParagraph p = s.shaper.shape(c.text, withHelvetica(c.han));
        std::string got;
        for (const ShapedRun& r : p.runs) got += describe(r, p.text) + "\n";
        INFO(got);
        REQUIRE(p.runs.size() == c.runs.size());
        for (std::size_t i = 0; i < c.runs.size(); ++i) {
            const ShapedRun& r = p.runs[i];
            const Expected& e = c.runs[i];
            CHECK(r.start == e.start);
            CHECK(r.end == e.end);
            CHECK(r.kind == e.kind);
            CHECK(int(r.level) == e.level);
            if (e.family != nullptr) {
                REQUIRE(r.face);
                CHECK(r.face->family() == QString::fromLatin1(e.family));
            }
        }
        CHECK(p.uncovered() == (c.runs.back().kind == RunKind::Uncovered));
    }

    // A Helvetica run in right-to-left text: its glyphs in display order, and a bracket drawn MIRRORED (UAX #9 L4), as
    // no shaper does it for an unshaped run -- `(` at level 1 is drawn as `)`.
    const ShapedParagraph p = s.shaper.shape(QStringLiteral(u"\u05E9\u05DC\u05D5\u05DD (\u05D0)"), withHelvetica());
    CHECK(p.level == 1);
    std::string got;
    for (const ShapedRun& r : p.runs) got += describe(r, p.text) + "\n";
    INFO(got);
    REQUIRE(p.runs.size() == 4);
    const ShapedRun& open = p.runs[1];
    REQUIRE(open.kind == RunKind::Helvetica);
    REQUIRE(open.glyphs.size() == 2);
    CHECK(open.glyphs[0].glyph == U')');   // the bracket, mirrored, drawn first: at the run's left
    CHECK(open.glyphs[0].cluster == 5);
    CHECK(open.glyphs[1].glyph == U' ');
    CHECK(p.runs[3].glyphs.front().glyph == U'(');   // the closing bracket, mirrored
    CHECK(std::lround(open.width * 1000) == core::helveticaWidth(*core::winAnsiCode(U')')) + core::helveticaWidth(*core::winAnsiCode(U' ')));
}

TEST_CASE("shaping equals HarfBuzz's own", "[8c][8c-A-11]")
{
    Shaping s;
    struct Glyph {
        unsigned id;
        int cluster;
        int advance, xOffset, yOffset;   // font units, 1000 to the em in every face here
    };
    struct Case {
        QString text;
        bool rightToLeft;
        std::vector<Glyph> glyphs;
    };
    // Recorded 2026-12-24 by tests/unicode/record-hb-shape.py: uharfbuzz 0.57.0 -- HarfBuzz 15.0.0 (RawPage links
    // 14.3.1 through vcpkg). Same faces, same direction and script, no language.
    const std::vector<Case> cases{
        {QStringLiteral(u"\u0645\u0631\u062D\u0628\u0627"), true,   // Arabic, joined: RawPageTestSans
         {{4314, 4, 291, 0, 0}, {4613, 3, 0, 94, -3}, {4321, 3, 343, 0, 0}, {4332, 2, 589, 0, 0}, {4336, 1, 356, -40, 0},
          {4384, 0, 525, 0, 0}}},
        {QStringLiteral(u"\u0915\u094D\u0937"), false,   // a Devanagari conjunct, one glyph: NotoSansDevanagari
         {{90, 0, 717, 0, 0}}},
        {QStringLiteral(u"\u0E19\u0E49\u0E33"), false,   // Thai with its marks: NotoSansThai
         {{71, 0, 613, 0, 0}, {59, 0, 0, 0, 0}, {49, 0, 0, -29, 0}, {86, 0, 406, 0, 0}}},
        {QStringLiteral(u"\u05E9\u05B8\u05C1\u05DC\u05D5\u05B9\u05DD"), true,   // pointed Hebrew: RawPageTestSans
         {{4187, 6, 684, 0, 0}, {4207, 4, 0, 82, 0}, {4280, 4, 291, -10, 0}, {4216, 3, 522, 0, 0}, {4240, 0, 0, 227, 0},
          {4261, 0, 0, 539, 0}, {4257, 0, 730, 0, 0}}},
    };
    for (const Case& c : cases) {
        INFO(c.text.toStdString());
        const ShapedParagraph p = s.shaper.shape(c.text, ShapeOptions{});
        REQUIRE(p.runs.size() == 1);
        const ShapedRun& run = p.runs.front();
        REQUIRE(run.kind == RunKind::Embedded);
        CHECK(run.rightToLeft() == c.rightToLeft);
        REQUIRE(run.glyphs.size() == c.glyphs.size());
        for (std::size_t i = 0; i < c.glyphs.size(); ++i) {
            INFO("glyph " << i);
            CHECK(run.glyphs[i].glyph == c.glyphs[i].id);
            CHECK(run.glyphs[i].cluster == c.glyphs[i].cluster);
            CHECK(std::lround(run.glyphs[i].advance * 1000) == c.glyphs[i].advance);
            CHECK(std::lround(run.glyphs[i].xOffset * 1000) == c.glyphs[i].xOffset);
            CHECK(std::lround(run.glyphs[i].yOffset * 1000) == c.glyphs[i].yOffset);
        }
        // The one line is the same shaping: the whole run fits.
        REQUIRE(p.lines.size() == 1);
        REQUIRE(p.lines.front().runs.size() == 1);
        CHECK(p.lines.front().runs.front().glyphs.size() == c.glyphs.size());
    }
}

TEST_CASE("lines break where the script allows", "[8c][8c-A-12]")
{
    Shaping s;

    SECTION("Latin and CJK break exactly as Stage 6's layout did")
    {
        struct Case {
            QString text;
            double size, wrap;
        };
        const std::vector<Case> cases{
            {QStringLiteral("The quick brown fox jumps over the lazy dog, twice over and again."), 12, 100},
            {QStringLiteral("  leading spaces and a verylongwordthatcannotfitonthelineatall here"), 12, 60},
            {QStringLiteral("trailing spaces at the end    "), 10, 50},
            {QStringLiteral(u"\u6C49\u5B57\u4E2D\u6587\u6D4B\u8BD5\u7B80\u4F53 mixed with Latin \u68C0\u67E5"), 12, 40},
            {QStringLiteral("a b c d e f g h i j k l m n o p"), 12, 20},
            {QStringLiteral(u"\u20AC 25, \u2014 quoted \u201Cwords\u201D \u2026 end"), 11, 45},
        };
        for (const Case& c : cases) {
            INFO(c.text.toStdString() << " at " << c.size << " pt, " << c.wrap << " pt");
            const auto old = core::layoutTypedText(c.text, c.size, c.wrap, core::TypedFont::Simplified);
            REQUIRE(old);
            const ShapedParagraph p = s.shaper.shape(c.text, withHelvetica(), c.wrap / c.size);
            REQUIRE(p.lines.size() == old.value().lines.size());
            for (std::size_t i = 0; i < p.lines.size(); ++i) {
                QString before;
                for (const core::TypedRun& run : old.value().lines[i].runs) before += run.text;
                const QString now = p.text.mid(p.lines[i].start, p.lines[i].end - p.lines[i].start);
                INFO("line " << i);
                CHECK(now.toStdString() == before.toStdString());
                // The same width wherever every character is Helvetica (the CJK faces' advances are not the
                // collections' -- Q2's change, T6's to amend).
                bool helveticaOnly = true;
                for (const ShapedRun& r : p.lines[i].runs) helveticaOnly = helveticaOnly && r.kind == RunKind::Helvetica;
                if (helveticaOnly) CHECK(std::abs(p.lines[i].width * c.size - old.value().lines[i].width) < 1e-6);
            }
        }
    }

    SECTION("Thai breaks only between ICU's words")
    {
        const QString thai = QStringLiteral(u"\u0E20\u0E32\u0E29\u0E32\u0E44\u0E17\u0E22\u0E44\u0E21\u0E48\u0E21\u0E35"
                                            u"\u0E01\u0E32\u0E23\u0E40\u0E27\u0E49\u0E19\u0E27\u0E23\u0E23\u0E04\u0E23"
                                            u"\u0E30\u0E2B\u0E27\u0E48\u0E32\u0E07\u0E04\u0E33");
        // ICU's WORD boundaries -- another iterator than the line breaker's.
        std::set<int> words;
        UErrorCode status = U_ZERO_ERROR;
        UBreakIterator* it = ubrk_open(UBRK_WORD, "th", reinterpret_cast<const UChar*>(thai.utf16()),
                                       static_cast<int32_t>(thai.size()), &status);
        REQUIRE(U_SUCCESS(status));
        for (int32_t b = ubrk_first(it); b != UBRK_DONE; b = ubrk_next(it)) words.insert(b);
        ubrk_close(it);
        REQUIRE(words.size() >= 6);

        const ShapedParagraph p = s.shaper.shape(thai, withHelvetica(), 60.0 / 12.0);
        INFO("lines " << p.lines.size());
        REQUIRE(p.lines.size() >= 3);
        for (const auto& line : p.lines) {
            INFO("line [" << line.start << "," << line.end << ")");
            CHECK(words.count(line.start) == 1);
            CHECK(line.width <= 60.0 / 12.0 + 1e-9);
            REQUIRE(line.runs.size() == 1);
            CHECK(line.runs.front().face->family() == QStringLiteral("Leelawadee UI"));
        }
        // The control: with no width, one line -- the breaks are the width's doing.
        CHECK(s.shaper.shape(thai, withHelvetica()).lines.size() == 1);
    }

    SECTION("a right-to-left paragraph's lines are each put in display order")
    {
        // Arabic, a Latin word, Arabic: the paragraph right to left (its first strong character is Arabic).
        const QString text = QStringLiteral(u"\u0645\u0631\u062D\u0628\u0627 Ali \u0628\u0627\u0644\u0639\u0627\u0644\u0645 "
                                            u"\u0645\u0631\u062D\u0628\u0627 Ben \u0628\u0627\u0644\u0639\u0627\u0644\u0645");
        const ShapedParagraph p = s.shaper.shape(text, withHelvetica(), 6.0);
        CHECK(p.level == 1);
        REQUIRE(p.lines.size() >= 2);
        for (const auto& line : p.lines) {
            INFO("line [" << line.start << "," << line.end << ")");
            REQUIRE_FALSE(line.runs.empty());
            // Right to left: the run holding the line's logically FIRST character is drawn at its right end.
            CHECK(line.runs.back().start == line.start);
            for (const ShapedRun& r : line.runs) {
                // The Latin word is embedded left to right (level 2); a space beside it is the paragraph's (1).
                const bool letters = p.text.mid(r.start, r.end - r.start).trimmed().size() == r.end - r.start;
                if (r.kind == RunKind::Helvetica && letters) CHECK(r.level == 2);
                else if (r.kind == RunKind::Embedded) CHECK(r.level == 1);
            }
        }
    }
}

// The libFuzzer target runs on Linux only (D2-5); this runs the SAME body (`tests/fuzz/TextShaperFuzzBody.h`) here, over
// its seeds, over strings chosen to be hostile, and over seeded random bytes. Not fuzzing -- it keeps the target's
// entry point compiling and a Linux finding reproducible in x64-debug.
TEST_CASE("the shaper's fuzz body holds over its seeds and hostile text", "[8c][8c-A-13]")
{
    const auto run = [](const std::vector<std::uint8_t>& bytes) {
        const rawpage::fuzz::TextShaperVerdict v = rawpage::fuzz::textShaperFuzzOnce(bytes.data(), bytes.size());
        INFO(v.failure);
        CHECK(v.ok);
        return v;
    };
    const auto utf16 = [](std::uint8_t options, const std::u16string& units) {
        std::vector<std::uint8_t> bytes{static_cast<std::uint8_t>(options | 0x80)};
        for (const char16_t u : units) {
            bytes.push_back(static_cast<std::uint8_t>(u & 0xFF));
            bytes.push_back(static_cast<std::uint8_t>(u >> 8));
        }
        return bytes;
    };

    int seeds = 0, lines = 0;
    const QDir dir(QStringLiteral(RAWPAGE_UNICODE_DIR "/shaper-seeds"));
    for (const QString& name : dir.entryList({QStringLiteral("*.txt")}, QDir::Files, QDir::Name)) {
        QFile f(dir.filePath(name));
        REQUIRE(f.open(QIODevice::ReadOnly));
        const QByteArray b = f.readAll();
        INFO(name.toStdString());
        lines += run(std::vector<std::uint8_t>(b.begin(), b.end())).lines;
        ++seeds;
    }
    CHECK(seeds == 15);
    CHECK(lines > seeds);   // the seeds' widths wrap them

    // Hostile, each with and without a width, with and without Helvetica.
    const std::vector<std::u16string> hostile{
        u"\xD800", u"a\xDC00" u"b", u"\xD83D", u"\x0301\x0301\x0301", u"\x202E\x202E\x202E\x202C",
        u"\x2067\x05D0\x2069\x2066", u"\x200D\x200D", u"\x0645\x200D\x0915\x094D\x200D\x0E19\x0E49",
        u"(((((\x0645)))))", u"\x0915\x094D\x094D\x094D", u"\xFEFF\xFFFE\xFFFF\x0000", u"   ", u"",
        u"\x05D0 1 2 3 \x0661\x0662 a",
    };
    for (const std::u16string& text : hostile)
        for (const std::uint8_t options : {0x00, 0x04, 0x0C, 0x7F}) run(utf16(static_cast<std::uint8_t>(options), text));

    // Ten thousand alternating directions and scripts: bounded at kFuzzMaxShaperUnits, and not quadratic.
    std::u16string alternating;
    for (int i = 0; i < 5000; ++i) alternating += (i % 3 == 0) ? u"a\x0645" : (i % 3 == 1) ? u"\x05D0 " : u"\x0E01\x4E00";
    const auto v = run(utf16(0x0C, alternating));
    CHECK(v.runs > 1000);
    CHECK(v.lines > 100);

    // Seeded random bytes, both decodings.
    std::mt19937 random(20261224);
    for (int round = 0; round < 400; ++round) {
        std::vector<std::uint8_t> bytes(1 + random() % 200);
        for (auto& b : bytes) b = static_cast<std::uint8_t>(random());
        INFO("round " << round);
        run(bytes);
    }
}
