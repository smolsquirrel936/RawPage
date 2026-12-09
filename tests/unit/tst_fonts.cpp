// tst_fonts -- Stage 8 T8 (`Stage8-SaveExport-Plan.md` §6, D8-15, Q3): a copy's fonts, headless. Guide cases A-52's,
// A-53, A-54 and A-55's headless halves (`Stage8-SaveExport-Testing-Guide.md` §5.10).
//
// THE ORACLES. `fonts-unused.pdf`'s and `fonts-standard.pdf`'s LABELS -- each face's program, its glyphs and where each
// is shown, the standard row's verdict -- written by the generator, not by the pass. What a program draws is asked of
// HarfBuzz (an outline's extents), which reads the original and the cut alike.
//
// WHAT IT DOES NOT COVER (convention 19): pixels and text. `tests/render/tst_fontsengine.cpp` draws every page of every
// subset copy through PDFium against its source (A-52) and reads its text back (A-56), and draws an embedded face
// (A-55). Here the face source is a STAND-IN handing the corpus's own block face, so this proves what the pass does with
// a face it is given -- not what `platform::IFontResolver` would hand it, which no surface asks before T11.

#include <catch2/catch_test_macros.hpp>

#include "SaveSession.h"
#include "pdf/cos/IncrementalWriter.h"
#include "pdf/cos/XrefRepair.h"
#include "pdf/cos/XrefTable.h"
#include "pdf/cos/filters/Filter.h"
#include "pdf/ops/DocumentRewriter.h"
#include "pdf/ops/FontSubsetter.h"

#include <QCryptographicHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

using namespace rawpage;
using pdf::cos::CosObject;
using pdf::ops::FontProgram;
using pdf::ops::ProgramKind;

namespace {

std::string bytesOf(const QByteArray& bytes) { return std::string(bytes.constData(), static_cast<std::size_t>(bytes.size())); }
std::string read(const std::string& relative) { return bytesOf(tests::readAllBytes(tests::corpusFile(relative))); }
QJsonObject label(const char* name)
{
    return QJsonDocument::fromJson(tests::readAllBytes(QStringLiteral(RAWPAGE_CORPUS_DIR "/labels/") + QLatin1String(name))).object();
}
std::string sha(const std::string& bytes)
{
    return QCryptographicHash::hash(QByteArray(bytes.data(), static_cast<qsizetype>(bytes.size())), QCryptographicHash::Sha256).toHex().toStdString();
}

struct Opened {
    std::string bytes;
    std::optional<pdf::cos::OpenedFile> file;
    explicit Opened(std::string b) : bytes(std::move(b))
    {
        auto opened = pdf::cos::openWithRepair(bytes);
        REQUIRE(opened);
        file.emplace(std::move(opened).value());
    }
    pdf::cos::XrefTable& table() { return file->table; }
    CosObject object(long long number)
    {
        auto fetched = table().fetch(number);
        REQUIRE(fetched);
        CosObject out = fetched.value().object;
        return out;
    }
    std::string decoded(long long number)
    {
        auto samples = pdf::cos::decodeStream(object(number), table().sourceOf(number));
        REQUIRE(samples);
        return std::string(samples.value().begin(), samples.value().end());
    }
    long long ref(long long number, const char* key)
    {
        const CosObject value = object(number);
        REQUIRE(value.get(key).isReference());
        return value.get(key).reference().number;
    }
    // A document with `delta` appended -- the delta made over this table.
    std::string with(const pdf::cos::ObjectDelta& delta)
    {
        auto update = pdf::cos::IncrementalWriter::append(bytes, table(), delta);
        REQUIRE(update);
        return bytes + update.value().bytes;
    }
};

ProgramKind kindOf(const QString& form)
{
    return form == QLatin1String("Type1C") || form == QLatin1String("CIDFontType0") ? ProgramKind::Cff : ProgramKind::Sfnt;
}

FontProgram program(const std::string& bytes, ProgramKind kind)
{
    auto read = FontProgram::read(bytes, kind);
    INFO((read ? std::string() : read.error().context.toStdString()));
    REQUIRE(read);
    return std::move(read).value();
}

std::set<unsigned> drawn(const FontProgram& font)
{
    std::set<unsigned> out;
    for (unsigned g = 0; g < font.glyphCount(); ++g)
        if (font.drawsSomething(g)) out.insert(g);
    return out;
}

// "missing 25; extra 30" -- what a cut program draws that it should not, and what it lost; empty when equal.
std::string difference(const std::set<unsigned>& expected, const std::set<unsigned>& actual)
{
    std::string missing, extra;
    for (const unsigned g : expected)
        if (actual.count(g) == 0) missing += " " + std::to_string(g);
    for (const unsigned g : actual)
        if (expected.count(g) == 0) extra += " " + std::to_string(g);
    if (missing.empty() && extra.empty()) return {};
    return "missing" + (missing.empty() ? std::string(" none") : missing) + "; extra" + (extra.empty() ? std::string(" none") : extra);
}

std::set<unsigned> shownOf(const QJsonObject& face)
{
    std::set<unsigned> out;
    for (const QJsonValue& glyph : face.value(QStringLiteral("glyphsShown")).toArray()) out.insert(static_cast<unsigned>(glyph.toInt()));
    return out;
}

pdf::ops::DocumentRewriter::Made made(const std::string& source, const core::OptimizeOptions& optimize, const core::RewriteEngine& engine = {})
{
    core::RewriteOptions options;
    options.optimize = optimize;
    auto result = pdf::ops::DocumentRewriter::make(source, options, {}, engine);
    INFO((result ? std::string() : result.error().context.toStdString()));
    REQUIRE(result);
    const core::Status verified = pdf::ops::DocumentRewriter::verify(result.value().file.bytes, result.value(), options);
    INFO((verified ? std::string() : QString(verified.error().messageKey).toStdString() + " " + verified.error().context.toStdString()));
    REQUIRE(verified);
    return std::move(result).value();
}

core::OptimizeOptions subsetting()
{
    core::OptimizeOptions options;
    options.fonts.subset = true;
    return options;
}

// Each font entry of a report, by object: "<key> <context>".
std::map<long long, std::vector<std::string>> fontEntries(const core::RewriteReport& report)
{
    std::map<long long, std::vector<std::string>> out;
    for (const core::RewriteEntry& entry : report.entries)
        if (entry.key.startsWith(QStringLiteral("optimize.font")))
            out[entry.object].push_back((entry.key + QLatin1Char(' ') + entry.context).toStdString());
    return out;
}

// A glob: `*` any run, `#` one capital, anything else itself. Not <regex>, which the portable-asan job's -Werror build
// refuses (Stage 3 guide I-08).
bool glob(std::string_view text, std::string_view pattern)
{
    if (pattern.empty()) return text.empty();
    if (pattern[0] == '*') {
        for (std::size_t skip = 0; skip <= text.size(); ++skip)
            if (glob(text.substr(skip), pattern.substr(1))) return true;
        return false;
    }
    if (text.empty()) return false;
    if (pattern[0] == '#' ? (text[0] < 'A' || text[0] > 'Z') : text[0] != pattern[0]) return false;
    return glob(text.substr(1), pattern.substr(1));
}

bool hasEntry(const std::map<long long, std::vector<std::string>>& entries, long long object, const std::string& pattern)
{
    const auto found = entries.find(object);
    if (found == entries.end()) return false;
    for (const std::string& entry : found->second)
        if (glob(entry, pattern)) return true;
    return false;
}

std::string describe(const std::map<long long, std::vector<std::string>>& entries)
{
    std::string out;
    for (const auto& [object, list] : entries)
        for (const std::string& entry : list) out += std::to_string(object) + ": " + entry + "\n";
    return out;
}

// The block face's TrueType program, as `fonts-unused.pdf` carries it: 201 glyphs, every advance 600 of 1000.
std::string blockFace()
{
    Opened source(read("export/fonts-unused.pdf"));
    return source.decoded(label("export-fonts-unused.json").value(QStringLiteral("faces")).toArray().at(0).toObject().value(QStringLiteral("program")).toInt());
}

// `face` with its `OS/2.fsType` set to `value`.
std::string withFsType(std::string face, unsigned value)
{
    const auto be16 = [&face](std::size_t at) { return (static_cast<unsigned>(static_cast<unsigned char>(face[at])) << 8) | static_cast<unsigned char>(face[at + 1]); };
    const unsigned tables = be16(4);
    for (unsigned i = 0; i < tables; ++i) {
        const std::size_t record = 12 + static_cast<std::size_t>(i) * 16;
        if (face.compare(record, 4, "OS/2") != 0) continue;
        const std::size_t offset = (static_cast<std::size_t>(be16(record + 8)) << 16) | be16(record + 10);
        face[offset + 8] = static_cast<char>((value >> 8) & 0xff);
        face[offset + 9] = static_cast<char>(value & 0xff);
        return face;
    }
    FAIL("no OS/2 table");
    return face;
}

} // namespace

// ---------------------------------------------------------------------------------------------
// A-52, the program: HarfBuzz cuts, glyph numbers kept
// ---------------------------------------------------------------------------------------------
TEST_CASE("fonts a program cut by HarfBuzz draws exactly the glyphs asked at their own numbers", "[fonts][S8-A-52]")
{
    Opened source(read("export/fonts-unused.pdf"));
    const QJsonArray faces = label("export-fonts-unused.json").value(QStringLiteral("faces")).toArray();
    REQUIRE(faces.size() == 5);
    for (const QJsonValue& value : faces) {
        const QJsonObject face = value.toObject();
        const std::string form = face.value(QStringLiteral("form")).toString().toStdString();
        CAPTURE(form);
        const std::string bytes = source.decoded(face.value(QStringLiteral("program")).toInt());
        REQUIRE(sha(bytes) == face.value(QStringLiteral("programSha256")).toString().toStdString());
        const FontProgram whole = program(bytes, kindOf(face.value(QStringLiteral("form")).toString()));
        CHECK(whole.glyphCount() == static_cast<unsigned>(face.value(QStringLiteral("glyphsInProgram")).toInt()));
        const std::set<unsigned> shown = shownOf(face);
        auto cut = whole.subset(shown);
        REQUIRE(cut);
        CHECK(cut.value().size() < bytes.size());
        const FontProgram after = program(cut.value(), whole.kind());
        CHECK(after.glyphCount() > *shown.rbegin());
        std::set<unsigned> expected;
        for (const unsigned g : drawn(whole))
            if (g == 0 || shown.count(g) != 0) expected.insert(g);
        CHECK(difference(expected, drawn(after)) == "");
        for (const unsigned g : shown) CHECK(after.drawsSomething(g));
        if (whole.cidKeyed())
            for (const unsigned g : shown) CHECK(after.glyphOfCid(g) == whole.glyphOfCid(g));
        if (form == "Type1C")
            for (const unsigned g : shown) CHECK(after.glyphOfName(whole.glyphName(g)) == std::optional<unsigned>(g));
        if (form == "TrueType")
            // The cmap whole: every code reaches the glyph it did -- where that glyph is still in the program, which ends
            // at the last glyph kept.
            for (unsigned code = 32; code < 127; ++code)
                if (const auto glyph = whole.glyphOfCode(3, 1, code); glyph && *glyph < after.glyphCount())
                    CHECK(after.glyphOfCode(3, 1, code) == glyph);
    }
}

// ---------------------------------------------------------------------------------------------
// A-52, the document: every face keeps exactly its label's glyphs
// ---------------------------------------------------------------------------------------------
TEST_CASE("fonts every face of fonts-unused keeps exactly its label's glyphs and the form's font stays whole", "[fonts][S8-A-52][S8-A-53]")
{
    const std::string bytes = read("export/fonts-unused.pdf");
    Opened source(bytes);
    const auto copy = made(bytes, subsetting());
    Opened after(copy.file.bytes);
    const auto entries = fontEntries(copy.report);
    INFO(describe(entries));
    const QJsonArray faces = label("export-fonts-unused.json").value(QStringLiteral("faces")).toArray();
    for (const QJsonValue& value : faces) {
        const QJsonObject face = value.toObject();
        const long long font = face.value(QStringLiteral("font")).toInt();
        const long long file = face.value(QStringLiteral("program")).toInt();
        const std::string base = face.value(QStringLiteral("baseFont")).toString().toStdString();
        CAPTURE(base);
        const ProgramKind kind = kindOf(face.value(QStringLiteral("form")).toString());
        const std::string before = source.decoded(file);
        if (face.contains(QStringLiteral("keepWhole"))) {
            CHECK(hasEntry(entries, font, "optimize.fontKept " + base + " form"));
            CHECK(after.decoded(file) == before);
            CHECK(after.object(font).get("BaseFont").text() == base);
            continue;
        }
        CHECK(hasEntry(entries, font, "optimize.fontSubset ######+" + base + " *"));
        const FontProgram whole = program(before, kind);
        const FontProgram cut = program(after.decoded(file), kind);
        std::set<unsigned> expected;
        const std::set<unsigned> shown = shownOf(face);
        for (const unsigned g : drawn(whole))
            if (g == 0 || shown.count(g) != 0) expected.insert(g);
        CHECK(difference(expected, drawn(cut)) == "");   // the pattern's, the appearance's and the form's glyph among them
        // The tag, on the font, its descendant and its descriptor alike; every other key as it was.
        const CosObject was = source.object(font);
        const CosObject now = after.object(font);
        const std::string tagged = now.get("BaseFont").text();
        CHECK(glob(tagged, "######+" + base));
        for (const CosObject::Entry& entry : was.entries()) {
            if (entry.key == "BaseFont") continue;
            CAPTURE(entry.key);
            const CosObject* same = now.find(entry.key);
            REQUIRE(same != nullptr);
            if (entry.value.isReference()) CHECK(same->isReference());
        }
        if (was.get("ToUnicode").isReference())
            CHECK(after.decoded(now.get("ToUnicode").reference().number) == source.decoded(was.get("ToUnicode").reference().number));
        long long described = font;
        if (was.get("Subtype").text() == "Type0") described = was.get("DescendantFonts").items().at(0).reference().number;
        CHECK(after.object(after.ref(described, "FontDescriptor")).get("FontName").text() == tagged);
    }
}

// ---------------------------------------------------------------------------------------------
// A-53: what must stay whole does, each with its reason
// ---------------------------------------------------------------------------------------------
TEST_CASE("fonts what must stay whole does and each is listed with its reason", "[fonts][S8-A-53]")
{
    const std::string bytes = read("export/fonts-unused.pdf");
    const QJsonArray faces = label("export-fonts-unused.json").value(QStringLiteral("faces")).toArray();
    const QJsonObject formFace = faces.at(4).toObject();
    const long long formFont = formFace.value(QStringLiteral("font")).toInt();
    const long long formProgram = formFace.value(QStringLiteral("program")).toInt();

    // The catalog's /AcroForm, and the one widget.
    Opened source(bytes);
    const long long catalog = source.table().trailer().get("Root").reference().number;
    CosObject root = source.object(catalog);
    root.clearSpansRecursively();
    REQUIRE(root.get("AcroForm").isDictionary());
    const CosObject acroForm = root.get("AcroForm");
    const long long widget = acroForm.get("Fields").items().at(0).reference().number;
    auto without = [](const CosObject& value, const char* key) {
        std::vector<CosObject::Entry> entries;
        for (const CosObject::Entry& e : value.entries())
            if (e.key != key) entries.push_back(e);
        return CosObject::makeDictionary(std::move(entries));
    };
    auto withForm = [&](const CosObject& form) {
        std::vector<CosObject::Entry> entries;
        for (const CosObject::Entry& e : root.entries()) entries.push_back(e.key == "AcroForm" ? CosObject::Entry{e.key, form} : e);
        return CosObject::makeDictionary(std::move(entries));
    };

    SECTION("a font only a widget's /DA names, through its appearance's resources")
    {
        pdf::cos::ObjectDelta delta(source.table());
        delta.replace(catalog, withForm(without(acroForm, "DR")));
        const std::string edited = source.with(delta);
        const auto copy = made(edited, subsetting());
        const auto entries = fontEntries(copy.report);
        INFO(describe(entries));
        CHECK(hasEntry(entries, formFont, "* form"));
        Opened after(copy.file.bytes);
        CHECK(sha(after.decoded(formProgram)) == formFace.value(QStringLiteral("programSha256")).toString().toStdString());
    }
    SECTION("the control: neither /DR nor a /DA names it, and it is cut")
    {
        CosObject field = source.object(widget);
        field.clearSpansRecursively();
        pdf::cos::ObjectDelta delta(source.table());
        delta.replace(catalog, withForm(without(without(acroForm, "DR"), "DA")));
        delta.replace(widget, without(field, "DA"));
        const auto copy = made(source.with(delta), subsetting());
        const auto entries = fontEntries(copy.report);
        INFO(describe(entries));
        CHECK(hasEntry(entries, formFont, "optimize.fontSubset *"));
    }
    SECTION("a Type 3 font")
    {
        const auto copy = made(read("export/operators.pdf"), subsetting());
        const auto entries = fontEntries(copy.report);
        INFO(describe(entries));
        bool type3 = false;
        for (const auto& [object, list] : entries)
            for (const std::string& entry : list) type3 = type3 || glob(entry, "optimize.fontKept * type3");
        CHECK(type3);
    }
    SECTION("a program HarfBuzz refuses")
    {
        const QJsonObject face = faces.at(0).toObject();
        const long long file = face.value(QStringLiteral("program")).toInt();
        const std::string junk = "this is no font program at all, which HarfBuzz will not read";
        pdf::cos::ObjectDelta delta(source.table());
        delta.replace(file, CosObject::makeStream({{"Length1", CosObject::makeInteger(static_cast<long long>(junk.size()))}}, pdf::cos::CosStreamData{}), junk);
        const auto copy = made(source.with(delta), subsetting());
        const auto entries = fontEntries(copy.report);
        INFO(describe(entries));
        CHECK(hasEntry(entries, face.value(QStringLiteral("font")).toInt(), "* refused"));
        Opened after(copy.file.bytes);
        CHECK(after.decoded(file) == junk);
        // ... and the other three faces are cut all the same.
        for (int i = 1; i < 4; ++i) CHECK(hasEntry(entries, faces.at(i).toObject().value(QStringLiteral("font")).toInt(), "optimize.fontSubset *"));
    }
    SECTION("a page not read whole: no font is cut, each listed")
    {
        // The first page's content made a Flate stream that does not decode: nothing may be taken for unused (D8-6(a)).
        const long long pagesNode = source.ref(catalog, "Pages");
        const long long first = source.object(pagesNode).get("Kids").items().at(0).reference().number;
        const CosObject contents = source.object(first).get("Contents");
        REQUIRE(contents.isReference());
        pdf::cos::ObjectDelta delta(source.table());
        delta.replace(contents.reference().number,
                      CosObject::makeStream({{"Filter", CosObject::makeName("FlateDecode")}}, pdf::cos::CosStreamData{}),
                      std::string("x\x9c not a deflate stream at all"));
        const auto copy = made(source.with(delta), subsetting());
        const auto entries = fontEntries(copy.report);
        INFO(describe(entries));
        for (int i = 0; i < 4; ++i) CHECK(hasEntry(entries, faces.at(i).toObject().value(QStringLiteral("font")).toInt(), "* incomplete"));
        int cut = 0;
        for (const auto& [object, list] : entries)
            for (const std::string& entry : list) cut += glob(entry, "optimize.fontSubset *") ? 1 : 0;
        CHECK(cut == 0);
    }
    SECTION("a font already subset to what is used")
    {
        const auto once = made(bytes, subsetting());
        const auto twice = made(once.file.bytes, subsetting());
        const auto entries = fontEntries(twice.report);
        INFO(describe(entries));
        Opened first(once.file.bytes);
        Opened second(twice.file.bytes);
        for (int i = 0; i < 4; ++i) {
            const QJsonObject face = faces.at(i).toObject();
            CHECK(hasEntry(entries, face.value(QStringLiteral("font")).toInt(), "* notSmaller"));
            const long long file = face.value(QStringLiteral("program")).toInt();
            CHECK(second.decoded(file) == first.decoded(file));
        }
    }
}

// ---------------------------------------------------------------------------------------------
// A-54: unembedding by name AND by width
// ---------------------------------------------------------------------------------------------
TEST_CASE("fonts a standard name loses its program only with that face's widths", "[fonts][S8-A-54]")
{
    const std::string bytes = read("export/fonts-standard.pdf");
    Opened source(bytes);
    const QJsonObject truth = label("export-fonts-standard.json");
    core::OptimizeOptions options;
    options.fonts.unembedStandard = true;
    const auto copy = made(bytes, options);
    Opened after(copy.file.bytes);
    const auto entries = fontEntries(copy.report);
    INFO(describe(entries));
    int unembedded = 0;
    for (const QJsonValue& value : truth.value(QStringLiteral("faces")).toArray()) {
        const QJsonObject face = value.toObject();
        const long long font = face.value(QStringLiteral("font")).toInt();
        const long long file = face.value(QStringLiteral("program")).toInt();
        const std::string verdict = face.value(QStringLiteral("verdict")).toString().toStdString();
        CAPTURE(font, verdict);
        const long long descriptor = after.ref(font, "FontDescriptor");
        if (verdict == "unembed") {
            ++unembedded;
            CHECK(hasEntry(entries, font, "optimize.fontUnembedded Helvetica"));
            CHECK_FALSE(after.object(descriptor).has("FontFile2"));
        } else {
            CHECK(after.object(descriptor).get("FontFile2").reference().number == file);
            CHECK(sha(after.decoded(file)) == face.value(QStringLiteral("programSha256")).toString().toStdString());
            if (face.value(QStringLiteral("baseFont")).toString() == QLatin1String("Helvetica"))
                CHECK(hasEntry(entries, font, "optimize.fontStandardKept Helvetica widths"));
            else
                CHECK(entries.count(font) == 0);   // not a standard name: not even considered
        }
    }
    CHECK(unembedded == 1);
    for (const QJsonValue& value : truth.value(QStringLiteral("notEmbedded")).toArray())
        CHECK(entries.count(value.toObject().value(QStringLiteral("font")).toInt()) == 0);

    SECTION("the control: not asked, nothing is taken")
    {
        const auto plain = made(bytes, core::OptimizeOptions{});
        CHECK(fontEntries(plain.report).empty());
    }
}

// ---------------------------------------------------------------------------------------------
// A-55: embedding, when the face allows it
// ---------------------------------------------------------------------------------------------
namespace {

// `font-not-embedded.pdf` showing capitals the block face has, its serif font's widths made the block face's.
struct Absent {
    std::string bytes;
    long long serif = -1;
    long long sans = -1;
};
Absent absentDocument()
{
    const std::string bytes = read("ordinary/font-not-embedded.pdf");
    Opened source(bytes);
    const auto pages = source.object(source.ref(source.table().trailer().get("Root").reference().number, "Pages"));
    const long long page = pages.get("Kids").items().at(0).reference().number;
    const CosObject pageValue = source.object(page);
    const CosObject resources = pageValue.get("Resources");
    const CosObject fonts = resources.get("Font");
    Absent out;
    out.serif = fonts.get("F3").reference().number;
    out.sans = fonts.get("F4").reference().number;
    CosObject serif = source.object(out.serif);
    serif.clearSpansRecursively();
    std::vector<CosObject> widths(95, CosObject::makeInteger(600));
    std::vector<CosObject::Entry> entries;
    for (const CosObject::Entry& e : serif.entries()) entries.push_back(e.key == "Widths" ? CosObject::Entry{"Widths", CosObject::makeArray(widths)} : e);
    pdf::cos::ObjectDelta delta(source.table());
    delta.replace(out.serif, CosObject::makeDictionary(std::move(entries)));
    const std::string content = "BT /F3 28 Tf 48 650 Td (SERIF SAMPLE 42) Tj ET\nBT /F4 28 Tf 48 600 Td (SANS SAMPLE 42) Tj ET\n";
    delta.replace(pageValue.get("Contents").reference().number, CosObject::makeStream(std::vector<CosObject::Entry>{}, pdf::cos::CosStreamData{}), content);
    out.bytes = source.with(delta);
    return out;
}

} // namespace

TEST_CASE("fonts a face is embedded only where it permits it and its advances are the widths", "[fonts][S8-A-55]")
{
    const Absent document = absentDocument();
    const std::string face = blockFace();
    core::OptimizeOptions options;
    options.fonts.embedMissing = true;
    std::vector<core::FontFaceRequest> asked;
    auto answering = [&asked](std::string bytes) {
        core::RewriteEngine engine;
        engine.fonts = [&asked, bytes](const core::FontFaceRequest& request) -> core::Result<std::string> {
            asked.push_back(request);
            return bytes;
        };
        return engine;
    };

    SECTION("allowed and matching: embedded and cut; the other font's widths are not the face's")
    {
        const auto copy = made(document.bytes, options, answering(face));
        const auto entries = fontEntries(copy.report);
        INFO(describe(entries));
        REQUIRE(asked.size() == 2);
        CHECK(asked[0].family == QLatin1String("RawPageAbsentSerif"));
        CHECK(asked[0].serif);
        CHECK(asked[1].family == QLatin1String("RawPageAbsentSans"));
        CHECK_FALSE(asked[1].serif);
        CHECK(hasEntry(entries, document.serif, "optimize.fontEmbedded ######+RawPageAbsentSerif *"));
        CHECK(hasEntry(entries, document.sans, "optimize.fontRefused RAWPGB+RawPageAbsentSans widths"));
        Opened after(copy.file.bytes);
        const long long descriptor = after.ref(document.serif, "FontDescriptor");
        const long long file = after.ref(descriptor, "FontFile2");
        const FontProgram embedded = program(after.decoded(file), ProgramKind::Sfnt);
        const FontProgram whole = program(face, ProgramKind::Sfnt);
        std::set<unsigned> expected{0};
        for (const char c : std::string("SERIFAMPL42 "))
            if (const auto g = whole.glyphOfCode(3, 1, static_cast<unsigned char>(c))) expected.insert(*g);
        std::set<unsigned> wanted;
        for (const unsigned g : drawn(whole))
            if (expected.count(g) != 0) wanted.insert(g);
        CHECK(difference(wanted, drawn(embedded)) == "");
        CHECK(after.object(document.serif).get("BaseFont").text() == after.object(descriptor).get("FontName").text());
        CHECK_FALSE(after.object(after.ref(document.sans, "FontDescriptor")).has("FontFile2"));
    }
    SECTION("a face whose fsType forbids embedding: nothing embedded")
    {
        const auto copy = made(document.bytes, options, answering(withFsType(face, 0x0002)));
        const auto entries = fontEntries(copy.report);
        INFO(describe(entries));
        CHECK(hasEntry(entries, document.serif, "* fsType"));
        CHECK(hasEntry(entries, document.sans, "* fsType"));
        Opened after(copy.file.bytes);
        for (const long long font : {document.serif, document.sans}) CHECK_FALSE(after.object(after.ref(font, "FontDescriptor")).has("FontFile2"));
    }
    SECTION("a face that forbids subsetting, and the control: one that permits editing")
    {
        CHECK(hasEntry(fontEntries(made(document.bytes, options, answering(withFsType(face, 0x0100))).report), document.serif, "* fsType"));
        CHECK(hasEntry(fontEntries(made(document.bytes, options, answering(withFsType(face, 0x0008))).report), document.serif, "optimize.fontEmbedded *"));
    }
    SECTION("no face: refused by name, nothing embedded -- and so with no source at all")
    {
        for (const core::RewriteEngine& engine : {answering(std::string()), core::RewriteEngine{}}) {
            const auto copy = made(document.bytes, options, engine);
            const auto entries = fontEntries(copy.report);
            INFO(describe(entries));
            CHECK(hasEntry(entries, document.serif, "optimize.fontRefused RAWPGA+RawPageAbsentSerif none"));
            CHECK(hasEntry(entries, document.sans, "* none"));
        }
    }
}

// ---------------------------------------------------------------------------------------------
// A-52: a CID-keyed CFF's glyph is its charset's, not its CID -- which the corpus cannot show
// ---------------------------------------------------------------------------------------------
// `fonts-unused.pdf`'s CID-keyed CFF numbers CIDs as its glyphs (a format-2 charset from CID 1), so a subsetter
// that took the CID for the glyph would pass every corpus case (the T8 plant P13 did). This copy moves the range to
// start at CID 1001: glyph g is CID g + 1000.
TEST_CASE("fonts a CID-keyed CFF's codes reach the glyphs its charset gives, not their CIDs", "[fonts][S8-A-52]")
{
    Opened source(read("export/fonts-unused.pdf"));
    const QJsonObject face = label("export-fonts-unused.json").value(QStringLiteral("faces")).toArray().at(3).toObject();
    REQUIRE(face.value(QStringLiteral("form")).toString() == QLatin1String("CIDFontType0"));
    std::string cff = source.decoded(face.value(QStringLiteral("program")).toInt());
    const std::string range("\x02\x00\x01\x00\xc7", 5);   // format 2: from CID 1, 199 more
    REQUIRE(cff.find(range) != std::string::npos);
    REQUIRE(cff.find(range) == cff.rfind(range));
    cff.replace(cff.find(range), range.size(), std::string("\x02\x03\xe9\x00\xc7", 5));   // from CID 1001
    const FontProgram moved = program(cff, ProgramKind::Cff);
    REQUIRE(moved.cidKeyed());
    CHECK(moved.glyphOfCid(1010) == std::optional<unsigned>(10));
    CHECK_FALSE(moved.glyphOfCid(10).has_value());

    const std::set<pdf::ops::CharCode> codes{{1010, 2}, {1100, 2}, {10, 2}};
    const auto shown = pdf::ops::compositeGlyphs(moved, false, pdf::ops::CidMapping::identity(), std::nullopt, codes);
    REQUIRE(shown);
    CHECK(shown->glyphs == std::set<unsigned>{0, 10, 100});   // CID 10 names no glyph here: `.notdef`
    CHECK(shown->cids == std::set<unsigned>{0, 10, 1010, 1100});
    auto cut = moved.subset(shown->glyphs);
    REQUIRE(cut);
    const FontProgram after = program(cut.value(), ProgramKind::Cff);
    CHECK(after.glyphOfCid(1010) == std::optional<unsigned>(10));
    CHECK(after.glyphOfCid(1100) == std::optional<unsigned>(100));
    CHECK(after.drawsSomething(10));
    CHECK(after.drawsSomething(100));
    CHECK_FALSE(after.drawsSomething(50));
}
