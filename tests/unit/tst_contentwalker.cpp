// tst_contentwalker -- `pdf/ops/ContentWalker` and `pdf/ops/CodeSpace`. Stage 8 T3: the headless half of guide case A-21 (what
// is shown where no text extractor looks) and A-22 (what a page draws, and how large), and what `complete` means.
//
// TWO ORACLES. The corpus's labels, written by the code that drew each file: which glyph is shown only in a pattern, how
// large each image is drawn. And, for the corners no corpus file has, small documents whose answer is worked out beside
// them. The engine's reading of the same pages is `tests/render/tst_walkerengine.cpp`'s.

#include <catch2/catch_test_macros.hpp>

#include "TinyPdf.h"
#include "WalkedCorpus.h"
#include "pdf/cos/filters/FlateFilter.h"
#include "pdf/ops/CodeSpace.h"
#include "pdf/ops/ContentWalker.h"

#include <cmath>
#include <functional>
#include <set>

using namespace rawpage;
using namespace rawpage::pdf::ops;
using rawpage::pdf::cos::ContentNote;

namespace {

std::string ref(int number) { return std::to_string(number) + " 0 R"; }

std::string stream(const std::string& dictionary, const std::string& data)
{
    return "<< " + dictionary + " /Length " + std::to_string(data.size()) + " >>\nstream\n" + data + "\nendstream";
}

std::string form(const std::string& data, const std::string& more = {})
{
    return stream("/Type /XObject /Subtype /Form /BBox [ 0 0 100 100 ] " + more, data);
}

// One page, `page`'s extra entries written on it, and the walk of it. The page's object is `use.pages[0].object`.
struct Walked {
    std::unique_ptr<tests::FirstParty> document;
    ContentUse use;
    const PageUse& page() const { return use.pages.at(0); }
    // The codes of a font, as bytes where they are one byte and as <hex> where they are not.
    std::string codes(int font) const
    {
        const auto found = use.fonts.find({font, {}});
        if (found == use.fonts.end()) return "(not shown)";
        std::string out;
        for (const CharCode& code : found->second.codes) {
            char text[16];
            std::snprintf(text, sizeof text, code.bytes == 1 && code.value < 0x80 ? "%c" : "<%0*X>", code.bytes == 1 && code.value < 0x80 ? static_cast<int>(code.value) : code.bytes * 2, code.value);
            out += text;
        }
        return out;
    }
    ShownCount count(int font, char code) const { return page().shown.at({font, {}}).at({static_cast<std::uint8_t>(code), 1}); }
    std::string spaces() const
    {
        std::string out;
        for (const auto& [space, how] : page().colourSpaces)
            out += (out.empty() ? "" : " ") + space.family + (space.base.empty() ? "" : "/" + space.base) + ':' + std::to_string(how);
        return out;
    }
    bool noted(WalkProblem problem) const
    {
        const auto& notes = page().notes;
        return std::any_of(notes.begin(), notes.end(), [problem](const WalkNote& one) { return one.problem == problem; });
    }
};

struct Doc {
    tests::TinyPdf pdf;
    int catalog = pdf.reserve();
    int pages = pdf.reserve();
    int page = pdf.reserve();
    int font(const std::string& more = {}) { return pdf.add("<< /Type /Font /Subtype /TrueType /BaseFont /A " + more + " >>"); }

    Walked walk(const std::string& content, const std::string& resources, const std::string& onPage = {})
    {
        const int contents = pdf.add(stream("", content));
        pdf.set(page, "<< /Type /Page /Parent " + ref(pages) + " /MediaBox [ 0 0 612 792 ] /Contents " + ref(contents) + " /Resources << " + resources
                          + " >> " + onPage + " >>");
        return walkAs();
    }
    Walked walkAs()
    {
        pdf.set(catalog, "<< /Type /Catalog /Pages " + ref(pages) + " >>");
        pdf.set(pages, "<< /Type /Pages /Kids [ " + ref(page) + " ] /Count 1 >>");
        Walked out;
        out.document = tests::FirstParty::of(pdf.bytes(catalog));
        REQUIRE(out.document != nullptr);
        auto use = ContentWalker::document(out.document->table());
        REQUIRE(use);
        REQUIRE(use.value().pages.size() == 1);
        out.use = std::move(use).value();
        return out;
    }
};

ContentUse useOf(const QString& file, std::unique_ptr<tests::FirstParty>* kept)
{
    *kept = tests::FirstParty::ofCorpus(file);
    REQUIRE(*kept != nullptr);
    auto use = ContentWalker::document((*kept)->table());
    REQUIRE(use);
    return std::move(use).value();
}

bool near(double a, double b) { return std::abs(a - b) <= 0.001 * std::abs(b); }

} // namespace

TEST_CASE("content walker reports the glyphs fonts-unused hides and no other", "[contentwalker][A-21]")
{
    std::unique_ptr<tests::FirstParty> document;
    const ContentUse use = useOf(QStringLiteral("export/fonts-unused.pdf"), &document);
    CHECK(use.complete());
    const QJsonArray faces = tests::corpusLabel(QStringLiteral("export-fonts-unused")).value(QLatin1String("faces")).toArray();
    REQUIRE(faces.size() == 5);
    for (const QJsonValue& value : faces) {
        const QJsonObject face = value.toObject();
        const UseKey key{face.value(QLatin1String("font")).toInt(), {}};
        INFO(face.value(QLatin1String("baseFont")).toString().toStdString());
        REQUIRE(use.fonts.count(key) == 1);
        const int bytes = face.value(QLatin1String("form")).toString().startsWith(QLatin1String("CID")) ? 2 : 1;
        std::set<CharCode> every, inContent, elsewhere;
        const QJsonObject shown = face.value(QLatin1String("shown")).toObject();
        for (auto place = shown.begin(); place != shown.end(); ++place) {
            for (const QJsonValue& one : place.value().toArray()) {
                const CharCode code{static_cast<std::uint32_t>(one.toObject().value(QLatin1String("code")).toInt()), bytes};
                every.insert(code);
                (place.key() == QLatin1String("page") || place.key() == QLatin1String("form") ? inContent : elsewhere).insert(code);
            }
        }
        CHECK(use.fonts.at(key).codes == every);
        CHECK(use.fonts.at(key).codesKnown);
        std::set<CharCode> seenInContent, seenElsewhere;
        for (const auto& [code, count] : use.pages.at(face.value(QLatin1String("pageIndex")).toInt()).shown.at(key)) {
            if (count.inContent > 0) seenInContent.insert(code);
            if (count.elsewhere > 0) seenElsewhere.insert(code);
        }
        CHECK(seenInContent == inContent);
        CHECK(seenElsewhere == elsewhere);
        // The faces are said to hide one glyph in each place, or the case would prove nothing.
        if (face.value(QLatin1String("pageIndex")).toInt() < 4) CHECK(shown.size() == 4);
    }
}

TEST_CASE("content walker measures every image as the label says it is drawn", "[contentwalker][A-22]")
{
    std::unique_ptr<tests::FirstParty> document;
    const ContentUse use = useOf(QStringLiteral("export/images-every-kind.pdf"), &document);
    CHECK(use.complete());
    const QJsonObject label = tests::corpusLabel(QStringLiteral("export-images-every-kind"));
    const QJsonArray images = label.value(QLatin1String("images")).toArray();
    REQUIRE(images.size() == 14);
    std::size_t drawn = 0;
    for (const QJsonValue& value : images) {
        const QJsonObject image = value.toObject();
        INFO(image.value(QLatin1String("name")).toString().toStdString());
        const auto found = use.images.find({image.value(QLatin1String("object")).toInt(), {}});
        const QJsonArray placements = image.value(QLatin1String("placements")).toArray();
        if (placements.isEmpty()) {   // a soft mask: drawn by nothing, and its image says it has one
            CHECK(found == use.images.end());
            continue;
        }
        ++drawn;
        REQUIRE(found != use.images.end());
        const ImageUse& seen = found->second;
        CHECK_FALSE(seen.isInline);
        CHECK(seen.width == image.value(QLatin1String("width")).toInt());
        CHECK(seen.height == image.value(QLatin1String("height")).toInt());
        CHECK(seen.drawn == placements.size());
        REQUIRE(static_cast<int>(seen.placements.size()) == placements.size());
        for (int i = 0; i < placements.size(); ++i) {
            const QJsonObject placed = placements[i].toObject();
            CHECK(seen.placements[static_cast<std::size_t>(i)].page == placed.value(QLatin1String("page")).toInt());
            CHECK(near(seen.placements[static_cast<std::size_t>(i)].width(), placed.value(QLatin1String("width")).toDouble()));
            CHECK(near(seen.placements[static_cast<std::size_t>(i)].height(), placed.value(QLatin1String("height")).toDouble()));
        }
        const QJsonObject largest = image.value(QLatin1String("largest")).toObject();
        CHECK(near(seen.widest, largest.value(QLatin1String("width")).toDouble()));
        CHECK(near(seen.tallest, largest.value(QLatin1String("height")).toDouble()));
        const std::string space = image.value(QLatin1String("colourSpace")).toString().toStdString();
        CHECK(seen.stencil == (space == "none (a stencil)"));
        const std::string mine = seen.colourSpace.family == "Indexed" ? "Indexed/" + seen.colourSpace.base : seen.colourSpace.family;
        CHECK((mine.empty() ? (seen.stencil ? "none (a stencil)" : "from the codestream") : mine) == space);
        CHECK((use.pages.at(1).transparency & ImageMasked) != 0);
    }
    CHECK(drawn == 13);
    // The inline one, its abbreviations written out.
    const QJsonObject inlined = label.value(QLatin1String("inline")).toArray()[0].toObject();
    int inlines = 0;
    for (const auto& [key, seen] : use.images) {
        if (!seen.isInline) continue;
        ++inlines;
        CHECK(key.object == use.pages.at(inlined.value(QLatin1String("page")).toInt()).object);
        CHECK(seen.width == inlined.value(QLatin1String("width")).toInt());
        CHECK(seen.dictionary.get("ColorSpace").text() == "DeviceRGB");
        CHECK(seen.dictionary.get("Filter").isArray() + seen.dictionary.get("Filter").isName() == 1);
        CHECK(near(seen.widest, inlined.value(QLatin1String("drawn")).toObject().value(QLatin1String("width")).toDouble()));
        CHECK(seen.inlineData.size() > 24U * 18U * 3U * 2U);
    }
    CHECK(inlines == 1);
}

TEST_CASE("content walker says which pages of the corpus it could not read whole, and which are transparent", "[contentwalker][A-22]")
{
    std::set<std::string> incomplete;
    int files = 0;
    for (const QString& file : tests::corpusFiles()) {
        auto document = tests::FirstParty::ofCorpus(file);
        if (document == nullptr) continue;
        auto use = ContentWalker::document(document->table());
        REQUIRE(use);
        ++files;
        if (!use.value().complete()) incomplete.insert(file.toStdString());
        for (const auto& [index, page] : use.value().pages) {
            INFO(file.toStdString() << " page " << index + 1);
            CHECK(page.countsExact);   // no corpus page is work enough to be pruned
        }
    }
    CHECK(files > 140);
    CHECK(incomplete == std::set<std::string>{"malformed/bad-flate-stream.pdf"});   // its first page's content does not decode

    std::unique_ptr<tests::FirstParty> document;
    const ContentUse use = useOf(QStringLiteral("export/transparent-page.pdf"), &document);
    const QJsonArray pages = tests::corpusLabel(QStringLiteral("export-transparent-page")).value(QLatin1String("pages")).toArray();
    REQUIRE(pages.size() == 3);
    for (int i = 0; i < 3; ++i) {
        const unsigned by = use.pages.at(i).transparency;
        CHECK(((by & ~static_cast<unsigned>(PageGrouped)) != 0) == pages[i].toObject().value(QLatin1String("usesTransparency")).toBool());
    }
    CHECK((use.pages.at(1).transparency & (SoftMasked | BlendsOver)) == (SoftMasked | BlendsOver));
}

TEST_CASE("content walker stops at a form that draws itself and calls the page whole", "[contentwalker][A-22]")
{
    std::unique_ptr<tests::FirstParty> document;
    const ContentUse use = useOf(QStringLiteral("export/operators.pdf"), &document);
    const PageUse& page = use.pages.at(2);
    CHECK(page.complete);
    std::vector<std::string> met;
    for (const WalkNote& note : page.notes) {
        if (note.problem == WalkProblem::DrawsItself) met.push_back(note.what);
    }
    CHECK(met.size() == 2);   // the one that draws itself, and the second of the two that draw each other
    // Once, as the engine draws it: one more time round shows the same, and a file may go round for ever.
    Doc doc;
    const int f1 = doc.font();
    const int loop = doc.pdf.reserve();
    doc.pdf.set(loop, form("(x) Tj /Me Do", "/Resources << /XObject << /Me " + ref(loop) + " >> >>"));
    CHECK(doc.walk("/F 9 Tf /Me Do /Me Do", "/Font << /F " + ref(f1) + " >> /XObject << /Me " + ref(loop) + " >>").count(f1, 'x').inContent == 2);
    // Page 1's Type 3 glyphs: their codes, and the colour only a procedure paints with.
    const QJsonObject type3 = tests::corpusLabel(QStringLiteral("export-operators")).value(QLatin1String("type3")).toObject();
    const UseKey font{type3.value(QLatin1String("font")).toInt(), {}};
    CHECK(use.fonts.at(font).codes == std::set<CharCode>{{97, 1}, {98, 1}});
    CHECK(use.pages.at(0).cellWidth == 10.0);
    CHECK(use.pages.at(0).cellHeight == 10.0);
}

TEST_CASE("content walker finds a glyph wherever it is hidden", "[contentwalker][A-21]")
{
    SECTION("a form that shows text in the font it was drawn under")
    {
        Doc doc;
        const int f1 = doc.font(), f2 = doc.font();
        const int x = doc.pdf.add(form("BT (in) Tj ET"));
        const Walked walked = doc.walk("/F1 9 Tf (a) Tj /X Do /F2 9 Tf /X Do (b) Tj", "/Font << /F1 " + ref(f1) + " /F2 " + ref(f2) + " >> /XObject << /X " + ref(x) + " >>");
        CHECK(walked.codes(f1) == "ain");
        CHECK(walked.codes(f2) == "bin");
        CHECK(walked.count(f1, 'i').inContent == 1);
        CHECK(walked.page().complete);
    }
    SECTION("Q brings the font back, and not past the stream's own beginning")
    {
        Doc doc;
        const int f1 = doc.font(), f2 = doc.font();
        const int x = doc.pdf.add(form("Q Q /F2 9 Tf (x) Tj"));
        const Walked walked = doc.walk("/F1 9 Tf q /F2 9 Tf (a) Tj Q (b) Tj /X Do (c) Tj", "/Font << /F1 " + ref(f1) + " /F2 " + ref(f2) + " >> /XObject << /X " + ref(x) + " >>");
        CHECK(walked.codes(f1) == "bc");
        CHECK(walked.codes(f2) == "ax");
    }
    SECTION("resources: a form's own, then the page's, then its parent node's")
    {
        Doc doc;
        const int f1 = doc.font(), f2 = doc.font();
        const int own = doc.pdf.add(form("/F1 9 Tf (o) Tj /F2 9 Tf (p) Tj", "/Resources << /Font << /F1 " + ref(f2) + " >> >>"));
        const int none = doc.pdf.add(form("/F1 9 Tf (n) Tj"));
        const Walked walked = doc.walk("/Own Do /None Do", "/Font << /F1 " + ref(f1) + " /F2 " + ref(f2) + " >> /XObject << /Own " + ref(own) + " /None " + ref(none) + " >>");
        CHECK(walked.codes(f2) == "op");
        CHECK(walked.codes(f1) == "n");

        Doc above;
        const int f = above.font();
        const int contents = above.pdf.add(stream("", "/F1 9 Tf (u) Tj"));
        const int node = above.pdf.reserve();
        above.pdf.set(above.page, "<< /Type /Page /Parent " + ref(node) + " /Contents [ " + ref(contents) + " ] >>");
        above.pdf.set(node, "<< /Type /Pages /Parent " + ref(above.pages) + " /Resources << /Font << /F1 " + ref(f) + " >> >> /Kids [ " + ref(above.page) + " ] /Count 1 >>");
        above.pdf.set(above.catalog, "<< /Type /Catalog /Pages " + ref(above.pages) + " >>");
        above.pdf.set(above.pages, "<< /Type /Pages /Kids [ " + ref(node) + " ] /Count 1 >>");
        auto document = tests::FirstParty::of(above.pdf.bytes(above.catalog));
        REQUIRE(document != nullptr);
        auto use = ContentWalker::document(document->table());
        REQUIRE(use);
        CHECK(use.value().fonts.count({f, {}}) == 1);
    }
    SECTION("a font set by a graphics state, and one written where it is used")
    {
        Doc doc;
        const int f1 = doc.font();
        const Walked walked = doc.walk("/G gs (g) Tj /Here 9 Tf (h) Tj", "/ExtGState << /G << /Font [ " + ref(f1) + " 12 ] >> >> /Font << /Here << /Type /Font /Subtype /Type1 >> >>");
        CHECK(walked.codes(f1) == "g");
        CHECK(walked.use.fonts.at({walked.page().object, "/Font/Here"}).codes == std::set<CharCode>{{'h', 1}});
    }
    SECTION("a pattern, where it is painted with and not where it is only declared or set")
    {
        Doc doc;
        const int f1 = doc.font();
        const auto pattern = [&](const std::string& text) {
            return doc.pdf.add(stream("/PatternType 1 /PaintType 1 /TilingType 1 /BBox [ 0 0 9 5 ] /XStep 9 /YStep 5 /Resources << /Font << /F1 " + ref(f1) + " >> >>", "/F1 4 Tf (" + text + ") Tj"));
        };
        const std::string named = "/Pattern << /Fill " + ref(pattern("f")) + " /Stroke " + ref(pattern("s")) + " /Text " + ref(pattern("t")) + " /Set " + ref(pattern("u"))
                                  + " /Unused " + ref(pattern("v")) + " >> /Font << /F1 " + ref(f1) + " >>";
        const Walked walked = doc.walk("/Pattern cs /Pattern CS /Set scn /Fill scn 0 0 9 9 re f /Stroke SCN 0 0 m 9 9 l S 0 G 0 g"
                                       " /Pattern cs /Text scn /F1 9 Tf (w) Tj 3 Tr /Set scn (i) Tj", named);
        CHECK(walked.codes(f1) == "fistw");
        CHECK(walked.count(f1, 'f').elsewhere == 1);
        CHECK(walked.count(f1, 'f').inContent == 0);
        CHECK(walked.count(f1, 'i').inContent == 1);   // invisible text is shown, to a reader that searches it
        CHECK(walked.spaces() == "DeviceGray:1 Pattern:3");   // the patterns' own letters are black
    }
    SECTION("a soft mask's group")
    {
        Doc doc;
        const int f1 = doc.font();
        const int group = doc.pdf.add(form("/F1 9 Tf (m) Tj", "/Group << /S /Transparency /CS /DeviceGray >>"));
        const Walked walked = doc.walk("/G gs 0 0 9 9 re f", "/Font << /F1 " + ref(f1) + " >> /ExtGState << /G << /SMask << /S /Luminosity /G " + ref(group) + " >> >> >>");
        CHECK(walked.codes(f1) == "m");
        CHECK(walked.page().transparency == SoftMasked);
    }
    SECTION("every state of every annotation's appearance")
    {
        Doc doc;
        const int f1 = doc.font();
        const std::string font = "/Resources << /Font << /F1 " + ref(f1) + " >> >>";
        const auto look = [&](const std::string& text) { return ref(doc.pdf.add(form("/F1 9 Tf (" + text + ") Tj", font))); };
        const Walked walked = doc.walk("", "", "/Annots [ << /Subtype /Widget /Rect [ 0 0 50 50 ] /AP << /N << /On " + look("n") + " /Off " + look("o") + " >> /D " + look("d")
                                                   + " /R " + look("r") + " >> >> << /Subtype /Link /Rect [ 0 0 1 1 ] >> null 7 ]");
        CHECK(walked.codes(f1) == "dnor");
        CHECK(walked.page().complete);
    }
    SECTION("a Type 3 glyph's procedure, and every procedure where its code names cannot be told")
    {
        Doc doc;
        const int f1 = doc.font();
        const auto procedure = [&](const std::string& text) { return ref(doc.pdf.add(stream("", "9 0 d0 /F1 9 Tf (" + text + ") Tj"))); };
        const std::string procedures = "/CharProcs << /a " + procedure("x") + " /b " + procedure("y") + " >> /Resources << /Font << /F1 " + ref(f1) + " >> >>";
        const int plain = doc.pdf.add("<< /Type /Font /Subtype /Type3 /FontMatrix [ 0.1 0 0 0.1 0 0 ] " + procedures + " /Encoding << /Differences [ 65 /a 70 /b /gone ] >> >>");
        const Walked walked = doc.walk("/T 9 Tf (A) Tj", "/Font << /T " + ref(plain) + " >>");
        CHECK(walked.codes(f1) == "x");
        CHECK(walked.codes(plain) == "A");
        Doc other;
        const int f2 = other.font();
        const auto procedure2 = [&](const std::string& text) { return ref(other.pdf.add(stream("", "9 0 d0 /F1 9 Tf (" + text + ") Tj"))); };
        const int based = other.pdf.add("<< /Type /Font /Subtype /Type3 /FontMatrix [ 0.1 0 0 0.1 0 0 ] /CharProcs << /A " + procedure2("x") + " /B " + procedure2("y")
                                        + " >> /Resources << /Font << /F1 " + ref(f2) + " >> >> /Encoding /WinAnsiEncoding >>");
        CHECK(other.walk("/T 9 Tf (A) Tj", "/Font << /T " + ref(based) + " >>").codes(f2) == "xy");
    }
    SECTION("text shown by every operator that shows it")
    {
        Doc doc;
        const int f1 = doc.font();
        CHECK(doc.walk("BT /F1 9 Tf (a) Tj [ (b) -9 (c) ] TJ (d) ' 1 2 (e) \" ET", "/Font << /F1 " + ref(f1) + " >>").codes(f1) == "abcde");
    }
}

TEST_CASE("content walker sizes what it draws through every matrix it is under", "[contentwalker][A-22]")
{
    SECTION("an image in a form in a form, turned and stretched")
    {
        Doc doc;
        const int image = doc.pdf.add(stream("/Type /XObject /Subtype /Image /Width 4 /Height 2 /ColorSpace /DeviceGray /BitsPerComponent 8", "abcdefgh"));
        const std::string resources = "/Resources << /XObject << /Im " + ref(image) + " >> >>";
        const int inner = doc.pdf.add(form("q 10 0 0 5 1 1 cm /Im Do Q", resources + " /Matrix [ 2 0 0 2 0 0 ]"));
        const int outer = doc.pdf.add(form("0 3 -3 0 0 0 cm /Inner Do", "/Resources << /XObject << /Inner " + ref(inner) + " >> >>"));
        const Walked walked = doc.walk("q /Outer Do Q q 1 0 0 2 0 0 cm /Outer Do Q 0.5 0 0 0.5 0 0 cm /Outer Do", "/XObject << /Outer " + ref(outer) + " >>");
        const ImageUse& use = walked.use.images.at({image, {}});
        REQUIRE(use.placements.size() == 3);   // and the last, half as large, changes neither
        // 10 x 5, twice as large, three times as large and a quarter round; then twice as tall on the page.
        CHECK(near(use.placements[0].width(), 60.0));
        CHECK(near(use.placements[0].height(), 30.0));
        CHECK(near(use.placements[1].width(), 120.0));
        CHECK(near(use.placements[1].height(), 30.0));
        CHECK(near(use.widest, 120.0));
        CHECK(near(use.tallest, 30.0));
    }
    SECTION("an image in an appearance, fitted to the annotation's rectangle")
    {
        Doc doc;
        const int image = doc.pdf.add(stream("/Type /XObject /Subtype /Image /Width 1 /Height 1 /ColorSpace /DeviceGray /BitsPerComponent 8", "a"));
        const int look = doc.pdf.add(form("100 0 0 100 0 0 cm /Im Do", "/Matrix [ 0 1 -1 0 0 0 ] /Resources << /XObject << /Im " + ref(image) + " >> >>"));
        const Walked walked = doc.walk("", "", "/Annots [ << /Subtype /Stamp /Rect [ 10 10 60 210 ] /AP << /N " + ref(look) + " >> >> ]");
        const ImageUse& use = walked.use.images.at({image, {}});
        CHECK(near(use.widest, 200.0));   // its width runs up the page, whose box is 200 tall
        CHECK(near(use.tallest, 50.0));
    }
    SECTION("an image in a Type 3 glyph")
    {
        Doc doc;
        const int glyph = doc.pdf.add(stream("", "1000 0 d0 500 0 0 250 0 0 cm BI /W 1 /H 1 /BPC 8 /CS /G ID a EI"));
        const int font = doc.pdf.add("<< /Type /Font /Subtype /Type3 /FontMatrix [ 0.001 0 0 0.001 0 0 ] /CharProcs << /a " + ref(glyph) + " >> /Encoding << /Differences [ 97 /a ] >> >>");
        const Walked walked = doc.walk("3 0 0 3 0 0 cm BT /T 20 Tf 50 Tz 2 0 0 2 0 0 Tm (a) Tj ET", "/Font << /T " + ref(font) + " >>");
        REQUIRE(walked.use.images.size() == 1);
        CHECK(near(walked.use.images.begin()->second.widest, 0.5 * 20 * 0.5 * 2 * 3));
        CHECK(near(walked.use.images.begin()->second.tallest, 0.25 * 20 * 2 * 3));
    }
    SECTION("a pattern's cell: in the space of the stream that paints with it, whatever `cm` says")
    {
        Doc doc;
        const int pattern = doc.pdf.add(stream("/PatternType 1 /PaintType 1 /TilingType 1 /BBox [ 0 0 8 3 ] /XStep 8 /YStep 3 /Matrix [ 2 0 0 2 0 0 ]", ""));
        const std::string patterns = "/Pattern << /P " + ref(pattern) + " >>";
        const std::string paint = "/Pattern cs /P scn 0 0 9 9 re f";
        {
            const Walked walked = doc.walk("50 0 0 50 0 0 cm " + paint, patterns);
            CHECK(near(walked.page().cellWidth, 16.0));
            CHECK(near(walked.page().cellHeight, 6.0));
        }
        Doc other;
        const int same = other.pdf.add(stream("/PatternType 1 /PaintType 1 /TilingType 1 /BBox [ 0 0 8 3 ] /XStep 8 /YStep 3 /Matrix [ 2 0 0 2 0 0 ]", ""));
        const int inside = other.pdf.add(form(paint, "/Matrix [ 0 5 -5 0 0 0 ] /Resources << /Pattern << /P " + ref(same) + " >> >>"));
        const Walked walked = other.walk("3 0 0 3 0 0 cm /X Do", "/XObject << /X " + ref(inside) + " >>");
        CHECK(near(walked.page().cellWidth, 90.0));    // 3 · 2 · 5 · 3, a quarter round
        CHECK(near(walked.page().cellHeight, 240.0));
    }
}

TEST_CASE("content walker names the colour spaces a page paints with and not those it declares", "[contentwalker][A-22]")
{
    Doc doc;
    const int profile = doc.pdf.add(stream("/N 3", "profile"));
    const int tint = doc.pdf.add("<< /FunctionType 2 /Domain [ 0 1 ] /C0 [ 0 0 0 0 ] /C1 [ 1 0 0 0 ] /N 1 >>");
    const std::string spaces = "/ColorSpace << /Icc [ /ICCBased " + ref(profile) + " ] /Spot [ /Separation /Red /DeviceCMYK " + ref(tint)
                               + " ] /Under [ /Pattern [ /ICCBased " + ref(profile) + " ] ] /Table [ /Indexed [ /ICCBased " + ref(profile) + " ] 1 <000000000000> ]";
    SECTION("what is painted")
    {
        CHECK(doc.walk("0 0 9 9 re f", "").spaces() == "DeviceGray:1");   // black, which nobody set
        Doc none;
        CHECK(none.walk("1 0 0 rg 0 1 0 RG 0 0 9 9 re n", "").spaces().empty());
        Doc both;
        CHECK(both.walk("1 0 0 rg 0 0 0 1 K 0 0 9 9 re B*", "").spaces() == "DeviceCMYK:2 DeviceRGB:1");
        Doc back;
        CHECK(back.walk("q 1 0 0 rg Q 0 0 9 9 re f", "").spaces() == "DeviceGray:1");
    }
    SECTION("text, by how it is drawn")
    {
        const int font = doc.font();
        CHECK(doc.walk("1 0 0 rg 0 0 0 1 K /F 9 Tf 1 Tr (a) Tj 3 Tr (b) Tj", "/Font << /F " + ref(font) + " >>").spaces() == "DeviceCMYK:2");
    }
    SECTION("by name, and what each is over")
    {
        const Walked walked = doc.walk("/Icc cs 0 0 9 9 re f /Spot CS 1 SC 0 0 m 9 9 l S", spaces + " >>");
        CHECK(walked.spaces() == "DeviceCMYK:2 ICCBased:1 Separation/DeviceCMYK:2");
        CHECK(walked.page().colourSpaces.count({"ICCBased", "", {profile, ""}}) == 1);
    }
    SECTION("an image's palette, a shading's, and a pattern's that takes its colour from the page")
    {
        const int image = doc.pdf.add(stream("/Type /XObject /Subtype /Image /Width 1 /Height 1 /BitsPerComponent 8 /ColorSpace /Table", "a"));
        const int pattern = doc.pdf.add(stream("/PatternType 1 /PaintType 2 /TilingType 1 /BBox [ 0 0 8 3 ] /XStep 8 /YStep 3", "0 0 4 3 re f"));
        const int shaded = doc.pdf.add("<< /PatternType 2 /Shading << /ShadingType 2 /ColorSpace /DeviceCMYK >> /ExtGState << /ca 0.5 >> >>");
        const Walked walked = doc.walk("/Im Do /S sh /Under cs 1 0 0 /P scn 0 0 9 9 re f /Pattern cs /Q scn 0 0 9 9 re f",
                                       spaces + " >> /XObject << /Im " + ref(image) + " >> /Shading << /S << /ShadingType 2 /ColorSpace /DeviceRGB >> >> /Pattern << /P "
                                           + ref(pattern) + " /Q " + ref(shaded) + " >>");
        CHECK(walked.spaces() == "DeviceCMYK:8 DeviceRGB:8 ICCBased:5 Indexed/ICCBased:4 Pattern:1 Pattern/ICCBased:1");
        CHECK(walked.page().transparency == ConstantAlpha);
        CHECK(walked.use.images.at({image, {}}).colourSpace.base == "ICCBased");
    }
    SECTION("a device space the page remaps")
    {
        const Walked walked = doc.walk("1 0 0 rg 0 0 9 9 re f 0 g 0 0 9 9 re f", spaces + " /DefaultRGB [ /ICCBased " + ref(profile) + " ] /DefaultGray /DefaultGray >>");
        CHECK(walked.spaces() == "DeviceGray:1 ICCBased:1");   // and one defined as itself is itself
    }
    SECTION("transparency: what is set, and not what is said to be off")
    {
        const std::string off = "/ExtGState << /Off << /ca 1 /CA 1.0 /BM /Normal /SMask /None >> /On << /BM [ /Multiply /Normal ] >> >>";
        CHECK(doc.walk("/Off gs 0 0 9 9 re f", off).page().transparency == 0);
        Doc on;
        CHECK(on.walk("/On gs 0 0 9 9 re f", off).page().transparency == BlendsOver);
        Doc never;
        CHECK(never.walk("0 0 9 9 re f", off).page().transparency == 0);   // declared and not used
        Doc group;
        const int x = group.pdf.add(form("", "/Group << /S /Transparency >>"));
        CHECK(group.walk("/X Do", "/XObject << /X " + ref(x) + " >>", "/Group << /S /Transparency >>").page().transparency == (Grouped | PageGrouped));
    }
}

TEST_CASE("content walker says when there was more than it read", "[contentwalker][A-21]")
{
    SECTION("a stream that does not decode")
    {
        Doc doc;
        const int f1 = doc.font();
        const int bad = doc.pdf.add(form("not deflated", "/Filter /FlateDecode"));
        const Walked walked = doc.walk("/F 9 Tf (a) Tj /X Do (b) Tj", "/Font << /F " + ref(f1) + " >> /XObject << /X " + ref(bad) + " >>");
        CHECK_FALSE(walked.page().complete);
        CHECK(walked.noted(WalkProblem::NotDecoded));
        CHECK(walked.codes(f1) == "ab");
    }
    SECTION("a filter written in an object of its own is still the stream's")
    {
        Doc doc;
        const int f1 = doc.font();
        const int filter = doc.pdf.add("[ /ASCIIHexDecode ]");
        const int x = doc.pdf.add(form("2F46203920546620287829546A>", "/Filter " + ref(filter)));   // /F 9 Tf (x)Tj
        const Walked walked = doc.walk("/X Do", "/Font << /F " + ref(f1) + " >> /XObject << /X " + ref(x) + " >>");
        CHECK(walked.page().complete);
        CHECK(walked.codes(f1) == "x");
    }
    SECTION("what is not there draws nothing, and nothing was missed")
    {
        Doc doc;
        const int f1 = doc.font();
        const Walked walked = doc.walk("/Gone 9 Tf (a) Tj /Gone Do /Gone gs /Gone sh /Pattern cs /Gone scn 0 0 9 9 re f /Gone cs /F 9 Tf (b) Tj", "/Font << /F " + ref(f1) + " >>");
        CHECK(walked.page().complete);
        CHECK(walked.codes(f1) == "b");
        CHECK(walked.noted(WalkProblem::NoSuchResource));
        CHECK(walked.use.fonts.size() == 1);
    }
    SECTION("streams nested past the limit")
    {
        const auto nested = [](int levels) {
            Doc doc;
            const int f1 = doc.font();
            int x = doc.pdf.add(form("/F 9 Tf (z) Tj"));
            for (int i = 1; i < levels; ++i) x = doc.pdf.add(form("/X Do", "/Resources << /XObject << /X " + ref(x) + " >> >>"));
            const Walked walked = doc.walk("/X Do", "/Font << /F " + ref(f1) + " >> /XObject << /X " + ref(x) + " >>");
            return std::pair{walked.page().complete, walked.codes(f1)};
        };
        CHECK(nested(ContentWalker::kMaxDepth) == std::pair{true, std::string("z")});
        CHECK(nested(ContentWalker::kMaxDepth + 1) == std::pair{false, std::string("(not shown)")});
    }
    SECTION("a composite font whose CMap says nothing")
    {
        Doc doc;
        const auto composite = [&](const std::string& encoding) {
            return doc.pdf.add("<< /Type /Font /Subtype /Type0 /BaseFont /C /Encoding " + encoding + " /DescendantFonts [ << /Subtype /CIDFontType2 >> ] >>");
        };
        const int known = composite("/Identity-H"), unknown = composite("/Nobodys-H");
        const Walked walked = doc.walk("/K 9 Tf <00410042> Tj /U 9 Tf <0043> Tj", "/Font << /K " + ref(known) + " /U " + ref(unknown) + " >>");
        CHECK(walked.use.fonts.at({known, {}}).codesKnown);
        CHECK(walked.codes(known) == "<0041><0042>");
        CHECK_FALSE(walked.use.fonts.at({unknown, {}}).codesKnown);
        CHECK(walked.noted(WalkProblem::CodesUnknown));
        CHECK(walked.page().complete);
    }
    SECTION("saves past what is kept")
    {
        Doc doc;
        std::string content;
        for (int i = 0; i < 5000; ++i) content += "q ";
        CHECK_FALSE(doc.walk(content, "").page().complete);
    }
}

TEST_CASE("content walker ends on a file that asks for endless work, and knows what it skipped", "[contentwalker][A-21]")
{
    SECTION("forms that each draw the next ten times, at one size: pruned, and whole")
    {
        Doc doc;
        const int f1 = doc.font();
        int x = doc.pdf.add(form("/F 9 Tf (z) Tj"));
        for (int i = 0; i < 12; ++i) {
            std::string body;
            for (int j = 0; j < 10; ++j) body += "/X Do ";
            x = doc.pdf.add(form(body, "/Resources << /XObject << /X " + ref(x) + " >> >>"));
        }
        const Walked walked = doc.walk("/X Do", "/Font << /F " + ref(f1) + " >> /XObject << /X " + ref(x) + " >>");
        CHECK(walked.page().complete);
        CHECK_FALSE(walked.page().countsExact);
        CHECK(walked.codes(f1) == "z");
        CHECK(walked.count(f1, 'z').inContent > 1000);
    }
    SECTION("the same with an image, each time at another size: stopped, and not whole")
    {
        Doc doc;
        const int image = doc.pdf.add(stream("/Type /XObject /Subtype /Image /Width 1 /Height 1 /ColorSpace /DeviceGray /BitsPerComponent 8", "a"));
        int x = doc.pdf.add(form("/Im Do", "/Resources << /XObject << /Im " + ref(image) + " >> >>"));
        for (int i = 0; i < 12; ++i) {
            std::string body;
            for (int j = 0; j < 10; ++j) body += "q 1." + std::to_string(j) + std::to_string(i) + "7 0 0 1.1 0 0 cm /X Do Q ";
            x = doc.pdf.add(form(body, "/Resources << /XObject << /X " + ref(x) + " >> >>"));
        }
        const Walked walked = doc.walk("/X Do", "/XObject << /X " + ref(x) + " >>");
        CHECK_FALSE(walked.page().complete);
        CHECK(walked.noted(WalkProblem::TooMuch));
        CHECK(walked.use.images.at({image, {}}).placements.size() == ContentWalker::kMaxPlacements);
    }
    SECTION("a form with an image drawn a quarter of a million times, and the last time larger")
    {
        Doc doc;
        const int image = doc.pdf.add(stream("/Type /XObject /Subtype /Image /Width 1 /Height 1 /ColorSpace /DeviceGray /BitsPerComponent 8", "a"));
        const int x = doc.pdf.add(form("/Im Do", "/Resources << /XObject << /Im " + ref(image) + " >> >>"));
        std::string content;
        for (int i = 0; i < 250'000; ++i) content += "/X Do\n";
        const Walked walked = doc.walk(content + "7 0 0 7 0 0 cm /X Do", "/XObject << /X " + ref(x) + " >>");
        CHECK(walked.page().complete);
        CHECK_FALSE(walked.page().countsExact);
        CHECK(near(walked.use.images.at({image, {}}).widest, 7.0));
        CHECK(walked.use.images.at({image, {}}).drawn > 20'000);
    }
    SECTION("a stream too large to keep, that draws another such")
    {
        Doc doc;
        const int f1 = doc.font();
        const auto huge = [&](const std::string& body, const std::string& more) {
            const auto packed = pdf::cos::filters::flateEncode(std::string(std::size_t{20} << 20, ' ') + body);
            REQUIRE(packed);
            return doc.pdf.add(form(std::string(packed.value().begin(), packed.value().end()), "/Filter /FlateDecode " + more));
        };
        const int c = huge("(c) Tj", "");
        const int b = huge("/C Do (b) Tj", "/Resources << /XObject << /C " + ref(c) + " >> >>");
        const int a = huge("/B Do (a) Tj", "/Resources << /XObject << /B " + ref(b) + " >> >>");
        const Walked walked = doc.walk("/F 9 Tf /A Do", "/Font << /F " + ref(f1) + " >> /XObject << /A " + ref(a) + " >>");
        CHECK(walked.page().complete);
        CHECK(walked.codes(f1) == "abc");
    }
    SECTION("pruning does not take a reading cut short for the whole of it")
    {
        // B draws A in another font, and is first met inside A, where it stops. Drawn from the page it shows A's letter in
        // that font, which nothing has yet: taking the first reading for B's would lose it.
        Doc doc;
        const int f1 = doc.font(), f2 = doc.font();
        const int a = doc.pdf.reserve(), b = doc.pdf.reserve(), filler = doc.pdf.add(form("q Q q Q q Q q Q q Q q Q q Q q Q q Q q Q"));
        const std::string resources = "/Resources << /XObject << /A " + ref(a) + " /B " + ref(b) + " >> /Font << /F2 " + ref(f2) + " >> >>";
        doc.pdf.set(a, form("/B Do (a) Tj", resources));
        doc.pdf.set(b, form("/F2 9 Tf /A Do", resources));
        std::string fill;
        for (int i = 0; i < 12'000; ++i) fill += "/Filler Do\n";   // past `kExactWork`
        const Walked walked = doc.walk("/F1 9 Tf /A Do " + fill + " /B Do", "/Font << /F1 " + ref(f1) + " >> /XObject << /A " + ref(a) + " /B " + ref(b) + " /Filler " + ref(filler) + " >>");
        CHECK(walked.page().complete);
        CHECK(walked.codes(f1) == "a");
        CHECK(walked.codes(f2) == "a");
    }
}

TEST_CASE("content walker says which pages declare a tiling pattern without reading them", "[contentwalker][A-120][S8-I-11]")
{
    // Over the corpus: a page that declares none paints with none. The other way need not hold.
    int declaring = 0, painting = 0;
    for (const QString& file : tests::corpusFiles()) {
        auto document = tests::FirstParty::ofCorpus(file);
        if (document == nullptr) continue;
        auto use = ContentWalker::document(document->table());
        REQUIRE(use);
        for (const auto& [index, page] : use.value().pages) {
            INFO(file.toStdString() << " page " << index + 1);
            const bool declares = ContentWalker::declaresTilingPattern(document->table(), page.object);
            CHECK((declares || page.cellWidth == 0.0));
            declaring += declares ? 1 : 0;
            painting += page.cellWidth > 0.0 ? 1 : 0;
        }
    }
    CHECK(painting == 6);
    CHECK(declaring == 6);

    // And wherever one may stand.
    const auto declares = [](Doc& doc, const std::string& resources, const std::string& onPage = {}) {
        Walked walked = doc.walk("", resources, onPage);
        return ContentWalker::declaresTilingPattern(walked.document->table(), walked.page().object);
    };
    const auto tiled = [](Doc& doc) { return "/Pattern << /P " + ref(doc.pdf.add(stream("/PatternType 1 /PaintType 1 /TilingType 1 /BBox [ 0 0 8 3 ] /XStep 8 /YStep 3", ""))) + " >>"; };
    {
        Doc doc;
        CHECK(declares(doc, tiled(doc)));
        Doc shaded;
        CHECK_FALSE(declares(shaded, "/Pattern << /P << /PatternType 2 /Shading << /ShadingType 2 /ColorSpace /DeviceRGB >> >> >>"));
        Doc none;
        CHECK_FALSE(declares(none, ""));
    }
    {
        Doc doc;
        const int inner = doc.pdf.add(form("", "/Resources << " + tiled(doc) + " >>"));
        const int outer = doc.pdf.add(form("", "/Resources << /XObject << /X " + ref(inner) + " >> >>"));
        CHECK(declares(doc, "/XObject << /X " + ref(outer) + " >>"));
    }
    {
        Doc doc;
        CHECK(declares(doc, "/Font << /T << /Subtype /Type3 /CharProcs << >> /Resources << " + tiled(doc) + " >> >> >>"));
    }
    {
        Doc doc;
        const int group = doc.pdf.add(form("", "/Resources << " + tiled(doc) + " >>"));
        CHECK(declares(doc, "/ExtGState << /G << /SMask << /G " + ref(group) + " >> >> >>"));
    }
    {
        Doc doc;
        const int look = doc.pdf.add(form("", "/Resources << " + tiled(doc) + " >>"));
        CHECK(declares(doc, "", "/Annots [ << /AP << /N << /Off " + ref(look) + " >> >> >> ]"));
    }
    {
        Doc loop;
        const int x = loop.pdf.reserve();
        loop.pdf.set(x, form("", "/Resources << /XObject << /X " + ref(x) + " >> >>"));
        CHECK_FALSE(declares(loop, "/XObject << /X " + ref(x) + " >>"));
    }
}

TEST_CASE("code space divides a string as the CMap says", "[contentwalker][codespace][A-21]")
{
    const auto split = [](const CodeSpace& space, std::string_view shown) {
        std::string out;
        for (std::size_t at = 0; at < shown.size();) {
            const CharCode code = space.next(shown, at);
            char text[16];
            std::snprintf(text, sizeof text, "%s%0*X", out.empty() ? "" : " ", code.bytes * 2, code.value);
            out += text;
        }
        return out;
    };
    const auto named = [](std::string_view name) {
        INFO(name);
        const auto space = CodeSpace::predefined(name);
        REQUIRE(space);
        return *space;
    };
    CHECK(split(CodeSpace::simple(), "\x01\xFF") == "01 FF");
    CHECK(split(named("Identity-H"), std::string_view("\x00\x41\x42", 3)) == "0041 42");   // a string that ends inside a code
    CHECK(split(named("H"), "\x30\x21\x7E\x7E") == "3021 7E7E");
    // One byte or two, by the first.
    CHECK(split(named("90ms-RKSJ-H"), "A\x82\xA0\xB1\xE0\x40z") == "41 82A0 B1 E040 7A");
    CHECK(split(named("90ms-RKSJ-V"), "\xFC\xFC") == "FCFC");
    CHECK(split(named("GBK-EUC-H"), "a\x81\x40\xFE\xFEz") == "61 8140 FEFE 7A");
    CHECK(split(named("ETen-B5-H"), "\xA4\x40" "b") == "A440 62");
    CHECK(split(named("KSCms-UHC-H"), "\x81\x41" "c") == "8141 63");
    CHECK(split(named("EUC-H"), "\x8E\xB1\xB0\xA1" "d") == "8EB1 B0A1 64");
    // Two or four.
    CHECK(split(named("GBK2K-H"), "\x81\x30\x81\x30\x81\x40" "a") == "81308130 8140 61");
    CHECK(split(named("CNS-EUC-H"), "\x8E\xA2\xA1\xA1\xA4\xA1") == "8EA2A1A1 A4A1");
    CHECK(split(named("UniGB-UTF16-H"), "\x4E\x2D\xD8\x40\xDC\x0B") == "4E2D D840DC0B");
    CHECK(split(named("UniGB-UCS2-H"), "\x4E\x2D\x65\x87") == "4E2D 6587");
    // A first byte no range begins with is let go alone; a second byte that fits none goes with its first.
    CHECK(split(named("90ms-RKSJ-H"), "\xFF" "A") == "FF 41");
    CHECK(split(named("90ms-RKSJ-H"), "\x82\x20" "A") == "8220 41");
    // Table 118, every name of it, both ways of writing.
    for (const char* name : {"GB-EUC", "GBpc-EUC", "GBK-EUC", "GBKp-EUC", "GBK2K", "UniGB-UCS2", "UniGB-UTF16", "B5pc", "HKscs-B5", "ETen-B5", "ETenms-B5", "CNS-EUC",
                             "UniCNS-UCS2", "UniCNS-UTF16", "90ms-RKSJ", "90msp-RKSJ", "Add-RKSJ", "EUC", "Ext-RKSJ", "UniJIS-UCS2", "UniJIS-UCS2-HW", "UniJIS-UTF16",
                             "KSC-EUC", "KSCms-UHC", "KSCms-UHC-HW", "UniKS-UCS2", "UniKS-UTF16", "Identity"}) {
        INFO(name);
        CHECK(CodeSpace::predefined(std::string(name) + "-H"));
        CHECK(CodeSpace::predefined(std::string(name) + "-V"));
        CHECK_FALSE(CodeSpace::predefined(name));
    }
    for (const char* name : {"83pv-RKSJ-H", "90pv-RKSJ-H", "KSCpc-EUC-H", "H", "V"}) CHECK(CodeSpace::predefined(name));
    for (const char* name : {"", "-H", "X-H", "WinAnsiEncoding", "Unicode-H"}) CHECK_FALSE(CodeSpace::predefined(name));

    // An embedded one, alone and over another.
    const std::string program = "/CIDInit /ProcSet findresource begin begincmap /90ms-RKSJ-H usecmap 2 begincodespacerange <00> <7F> <8000> <FFFF>"
                                " endcodespacerange 1 begincidrange <00> <10> 0 endcidrange endcmap";
    CHECK(CodeSpace::usedBy(program) == "90ms-RKSJ-H");
    CHECK(CodeSpace::usedBy("begincmap /A 1 usecmap").empty());
    CHECK(split(CodeSpace::fromProgram(program, nullptr), "a\x80\x01" "b") == "61 8001 62");
    const CodeSpace base = named("Identity-H");
    CHECK(split(CodeSpace::fromProgram("1 begincodespacerange <0000> <00> endcodespacerange", &base), "ab") == "6162");   // a range of two lengths is none
    CHECK(CodeSpace::fromProgram("nothing", nullptr).isEmpty());
    CHECK(split(CodeSpace{}, "abc") == "6162 63");
}

TEST_CASE("content walker reads a font's own CMap and the one it starts from", "[contentwalker][codespace][A-21]")
{
    Doc doc;
    const int base = doc.pdf.add(stream("/Type /CMap", "1 begincodespacerange <00> <7F> endcodespacerange"));
    const int own = doc.pdf.add(stream("/Type /CMap /UseCMap " + ref(base), "1 begincodespacerange <8000> <FFFF> endcodespacerange"));
    const int loop = doc.pdf.reserve();
    doc.pdf.set(loop, stream("/Type /CMap /UseCMap " + ref(loop), "1 begincodespacerange <0000> <FFFF> endcodespacerange"));
    const auto composite = [&](int encoding) {
        return doc.pdf.add("<< /Type /Font /Subtype /Type0 /BaseFont /C /Encoding " + ref(encoding) + " /DescendantFonts [ << /Subtype /CIDFontType0 >> ] >>");
    };
    const int mixed = composite(own), looped = composite(loop);
    const Walked walked = doc.walk("/M 9 Tf <4180014242> Tj /L 9 Tf <0001> Tj", "/Font << /M " + ref(mixed) + " /L " + ref(looped) + " >>");
    CHECK(walked.codes(mixed) == "AB<8001>");
    CHECK(walked.codes(looped) == "<0001>");
    CHECK(walked.page().complete);
}
