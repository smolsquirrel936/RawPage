// tests/render/tst_embeddedfont.cpp -- Stage 8c T4 (`Stage8c-Scripts-Plan.md` D8c-5): text shaped by `TextShaper` over
// THIS MACHINE's faces, written by `pdf/ops/EmbeddedFontWriter`, and read back by the ENGINE -- its characters extracted
// and its glyphs drawn.
//
// Guide cases `Stage8c-Scripts-Testing-Guide.md` A-14 (each script drawn and read back), A-15 (the font is what D8c-5
// says), A-16 (`/ActualText` where a glyph cannot carry its text) and A-17 (the subset holds exactly what is shown).
// Every sample of `tests/fonts/samples.txt` is shaped with NO Helvetica, so every character -- its spaces and Latin
// too -- is drawn in an embedded face.
//
// What this does NOT cover (convention 19): the five writers' use of the font (T5 onward); a reader other than PDFium
// (Acrobat's extraction is M-01's); whether a glyph drawn is the RIGHT glyph rather than some ink -- the read-back
// names each glyph's characters, and HarfBuzz's own shaping is A-11's. The `qpdf --check` half of A-15 is a by-hand
// step over the files this case keeps when `RAWPAGE_EMBEDDED_FONT_OUT` names a folder (`claude-plan/Runbook.md`).

#include <catch2/catch_test_macros.hpp>

#include "core/backend.h"
#include "core/doc/PageTree.h"
#include "core/render/RenderRequest.h"
#include "core/text/FaceLibrary.h"
#include "core/text/PageTextModel.h"
#include "core/text/TextShaper.h"
#include "pdf/DocumentBackendImpl.h"
#include "pdf/cos/IncrementalWriter.h"
#include "pdf/cos/filters/FlateFilter.h"
#include "pdf/ops/AppearanceStreamBuilder.h"
#include "pdf/ops/EmbeddedFontWriter.h"
#include "pdf/ops/FontSubsetter.h"
#include "pdf/render/FontResolverBridge.h"
#include "platform/win/WinFontResolver.h"

#include <QDir>
#include <QFile>
#include <QStringList>
#include <QTemporaryDir>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

using namespace rawpage;
using core::text::RunKind;
using core::text::ShapedParagraph;
using core::text::ShapedRun;
using pdf::cos::CosObject;
using pdf::ops::EmbeddedFont;

namespace {

struct FontScope {
    platform::win::WinFontResolver resolver;
    FontScope() { REQUIRE(pdf::render::FontResolverBridge::install(resolver)); }
    ~FontScope() { pdf::render::FontResolverBridge::uninstall(); }
};

constexpr double kSize = 16.0;
constexpr double kScale = 2.0;
constexpr double kPageWidth = 1400.0;
constexpr double kPageHeight = 120.0;
constexpr double kLeft = 20.0;
constexpr double kBaseline = 60.0;

// What a sample became on its page: the content, the fonts by resource name, and where each glyph was drawn.
struct Drawn {
    QString text;
    ShapedParagraph shaped;
    std::string content;
    std::vector<std::string> fontNames;   // `/F0`, `/F1` ... in the order the faces were first used
    struct Glyph {
        core::PdfRect box;   // page space: its advance wide, an em tall
        bool ink = true;     // false: a space, a mark (no advance), or a glyph the face draws as nothing
    };
    std::vector<Glyph> glyphs;
    std::vector<bool> spanned;   // per line run, in display order: whether it was wrapped in /ActualText
    bool wholeLine = false;      // whether the line was wrapped whole
};

struct Writer {
    FontScope scope;
    pdf::DocumentBackendImpl backend;
    core::text::FaceLibrary faces{backend.fontSource()};
    core::text::TextShaper shaper{faces};
    std::map<QString, std::unique_ptr<EmbeddedFont>> fonts;   // by family: one object per face per document (D8c-6)
    std::vector<QString> order;

    EmbeddedFont& fontFor(const QString& family)
    {
        auto& slot = fonts[family];
        if (!slot) {
            auto made = EmbeddedFont::make(family, faces.bytes(family));
            INFO(family.toStdString());
            REQUIRE(made);
            slot = std::make_unique<EmbeddedFont>(std::move(made).value());
            order.push_back(family);
        }
        return *slot;
    }
    std::string resourceOf(const QString& family) const
    {
        return "F" + std::to_string(std::find(order.begin(), order.end(), family) - order.begin());
    }

    Drawn draw(const QString& text)
    {
        Drawn out;
        out.text = text;
        out.shaped = shaper.shape(text, core::text::ShapeOptions{});
        REQUIRE(out.shaped.lines.size() == 1);
        REQUIRE_FALSE(out.shaped.uncovered());
        double x = kLeft;
        const core::text::ShapedLine& line = out.shaped.lines.front();
        // The emitter's rule (T5's): a line displayed out of logical order is wrapped whole.
        const bool wholeLine = pdf::ops::lineDisplayedOutOfOrder(line);
        if (wholeLine)
            out.content += "/Span << /ActualText " + pdf::ops::hexTextString(QStringView(out.shaped.text).mid(line.start, line.inkEnd - line.start))
                           + " >> BDC\n";
        for (const ShapedRun& run : line.runs) {
            REQUIRE(run.kind == RunKind::Embedded);
            EmbeddedFont& font = fontFor(run.face->family());
            out.content += "BT /" + resourceOf(run.face->family()) + " " + pdf::ops::pdfNumber3(kSize) + " Tf 1 0 0 1 "
                           + pdf::ops::pdfNumber3(x) + " " + pdf::ops::pdfNumber3(kBaseline) + " Tm\n";
            out.content += font.show(run, out.shaped.text, kSize, !wholeLine);
            out.content += "ET\n";
            out.spanned.push_back(font.lastRunSpanned());
            for (const core::text::ShapedGlyph& g : run.glyphs) {
                Drawn::Glyph glyph;
                const double width = g.advance * kSize;
                glyph.box = core::PdfRect{x + g.xOffset * kSize, kBaseline - 0.3 * kSize, width, 1.3 * kSize};
                const QString chars = out.shaped.text.mid(g.cluster, 1);
                glyph.ink = width > 0.5 && !chars.trimmed().isEmpty();
                out.glyphs.push_back(glyph);
                x += width;
            }
        }
        if (wholeLine) out.content += "EMC\n";
        out.wholeLine = wholeLine;
        return out;
    }

    // The PDF: the fonts written into collected objects numbered from 3, one page per drawn sample.
    std::string pdf(const std::vector<Drawn>& pages, pdf::ops::CollectedAppearanceObjects& objects)
    {
        std::string fontEntries;
        for (const QString& family : order) {
            auto ref = fonts.at(family)->write(objects, "font:" + family.toStdString());
            INFO(family.toStdString());
            REQUIRE(ref);
            fontEntries += "/" + resourceOf(family) + " " + std::to_string(ref.value().number) + " 0 R ";
        }
        std::vector<std::string> bodies;
        bodies.push_back("<< /Type /Catalog /Pages 2 0 R >>");
        bodies.push_back(std::string());
        for (const pdf::ops::CollectedAppearanceObjects::Entry& entry : objects.entries()) {
            REQUIRE(entry.at.number == static_cast<long long>(bodies.size()) + 1);
            if (entry.data) {
                CosObject dictionary = entry.object;
                dictionary.insert("Length", CosObject::makeInteger(static_cast<long long>(entry.data->size())));
                std::string head = pdf::cos::serializeObject(dictionary);
                bodies.push_back(head + "\nstream\n" + *entry.data + "\nendstream");
            } else {
                bodies.push_back(pdf::cos::serializeObject(entry.object));
            }
        }
        std::string kids;
        for (const Drawn& page : pages) {
            const int stream = static_cast<int>(bodies.size()) + 1;
            bodies.push_back("<< /Length " + std::to_string(page.content.size()) + " >>\nstream\n" + page.content + "\nendstream");
            const int number = static_cast<int>(bodies.size()) + 1;
            bodies.push_back("<< /Type /Page /Parent 2 0 R /MediaBox [0 0 " + pdf::ops::pdfNumber3(kPageWidth) + " "
                             + pdf::ops::pdfNumber3(kPageHeight) + "] /Contents " + std::to_string(stream)
                             + " 0 R /Resources << /Font << " + fontEntries + ">> >> >>");
            kids += std::to_string(number) + " 0 R ";
        }
        bodies[1] = "<< /Type /Pages /Kids [" + kids + "] /Count " + std::to_string(pages.size()) + " >>";
        std::string out = "%PDF-1.7\n%\xE2\xE3\xCF\xD3\n";
        std::vector<std::size_t> offsets;
        for (std::size_t i = 0; i < bodies.size(); ++i) {
            offsets.push_back(out.size());
            out += std::to_string(i + 1) + " 0 obj\n" + bodies[i] + "\nendobj\n";
        }
        const std::size_t xref = out.size();
        out += "xref\n0 " + std::to_string(bodies.size() + 1) + "\n0000000000 65535 f \n";
        for (const std::size_t offset : offsets) {
            char line[24];
            std::snprintf(line, sizeof line, "%010zu 00000 n \n", offset);
            out += line;
        }
        out += "trailer\n<< /Size " + std::to_string(bodies.size() + 1) + " /Root 1 0 R >>\nstartxref\n"
               + std::to_string(xref) + "\n%%EOF\n";
        return out;
    }
};

struct Opened {
    QTemporaryDir directory;
    pdf::DocumentBackendImpl backend;
    core::DocumentHandle handle;
};

std::unique_ptr<Opened> openBytes(const std::string& bytes, const char* name)
{
    auto opened = std::make_unique<Opened>();
    REQUIRE(opened->directory.isValid());
    const QString path = opened->directory.filePath(QString::fromLatin1(name));
    QFile file(path);
    REQUIRE(file.open(QIODevice::WriteOnly));
    REQUIRE(file.write(bytes.data(), static_cast<qint64>(bytes.size())) == static_cast<qint64>(bytes.size()));
    file.close();
    // Kept for `qpdf --check` (A-15's by-hand half) when a folder is named.
    const QString keep = qEnvironmentVariable("RAWPAGE_EMBEDDED_FONT_OUT");
    if (!keep.isEmpty()) QFile::copy(path, QDir(keep).filePath(QString::fromLatin1(name)));
    auto handle = opened->backend.open(path, nullptr);
    INFO(name);
    REQUIRE(handle);
    opened->handle = handle.value();
    return opened;
}

core::text::PageTextModel extract(Opened& opened, int page)
{
    core::ITextExtractor* extractor = opened.backend.textExtractor(opened.handle);
    REQUIRE(extractor != nullptr);
    core::text::PageTextModel model;
    REQUIRE(extractor->extractPage(opened.handle, page, model));
    return model;
}

core::RasterImage render(Opened& opened, int page)
{
    core::render::RenderRequest request;
    request.document = opened.handle;
    request.pageIndex = page;
    request.deviceScale = kScale;
    request.revision = core::Revision::initial();
    request.flags = core::render::RenderFlags::Annotations;
    request.tile = core::render::TileRect{0, 0, static_cast<int>(std::ceil(kPageWidth * kScale)),
                                          static_cast<int>(std::ceil(kPageHeight * kScale))};
    core::IPageRasterizer* rasterizer = opened.backend.rasterizer(opened.handle);
    REQUIRE(rasterizer != nullptr);
    auto image = rasterizer->raster(request);
    REQUIRE(image);
    return image.value();
}

// Pixels with ink in a page-space box (tst_typedtext's threshold: any channel below 224).
int inkIn(const core::RasterImage& image, const core::PdfRect& box)
{
    const int x0 = std::max(0, static_cast<int>(std::floor(box.left() * kScale)));
    const int x1 = std::min(image.width, static_cast<int>(std::ceil(box.right() * kScale)));
    const int y0 = std::max(0, static_cast<int>(std::floor((kPageHeight - box.top()) * kScale)));
    const int y1 = std::min(image.height, static_cast<int>(std::ceil((kPageHeight - box.bottom()) * kScale)));
    int dark = 0;
    for (int y = y0; y < y1; ++y) {
        const auto* row = reinterpret_cast<const unsigned char*>(image.pixels.constData()) + static_cast<qsizetype>(y) * image.bytesPerLine;
        for (int x = x0; x < x1; ++x) {
            const unsigned char* p = row + x * 4;
            if (p[0] < 224 || p[1] < 224 || p[2] < 224) ++dark;
        }
    }
    return dark;
}

// The samples: `tests/fonts/samples.txt`, each line without its label.
std::vector<QString> samples()
{
    QFile file(QStringLiteral(RAWPAGE_TEST_FONTS_DIR "/samples.txt"));
    REQUIRE(file.open(QIODevice::ReadOnly));
    std::vector<QString> out;
    for (const QString& line : QString::fromUtf8(file.readAll()).split(QLatin1Char('\n'))) {
        const qsizetype colon = line.indexOf(QStringLiteral(": "));
        if (colon < 0) continue;
        out.push_back(line.mid(colon + 2).trimmed());
    }
    REQUIRE(out.size() == 14);
    return out;
}

QString withoutSpaces(const QString& text)
{
    QString out;
    for (const QChar c : text)
        if (!c.isSpace()) out += c;
    return out;
}

const CosObject* entryAt(const pdf::ops::CollectedAppearanceObjects& objects, const CosObject& reference)
{
    for (const auto& entry : objects.entries())
        if (reference.isReference() && entry.at.number == reference.reference().number) return &entry.object;
    return nullptr;
}

const pdf::ops::CollectedAppearanceObjects::Entry* entryNamed(const pdf::ops::CollectedAppearanceObjects& objects,
                                                              const std::string& key)
{
    for (const auto& entry : objects.entries())
        if (entry.key == key) return &entry;
    return nullptr;
}


// The glyphs a TrueType face's shown glyphs draw with: each, and the components a composite glyph names, all the way
// down -- what HarfBuzz's cut keeps (a composite drawn without its parts draws nothing). Read from `head`, `loca` and
// `glyf` here, independently of the writer.
std::set<unsigned> withComponents(const std::string& sfnt, const std::set<unsigned>& shown)
{
    const auto u16 = [&sfnt](std::size_t at) -> unsigned {
        return at + 2 <= sfnt.size() ? (static_cast<unsigned char>(sfnt[at]) << 8) | static_cast<unsigned char>(sfnt[at + 1]) : 0u;
    };
    const auto u32 = [&](std::size_t at) -> std::size_t { return (std::size_t(u16(at)) << 16) | u16(at + 2); };
    std::map<std::string, std::size_t> tables;
    for (unsigned i = 0, n = u16(4); i < n; ++i) {
        const std::size_t record = 12 + 16 * std::size_t(i);
        tables[sfnt.substr(record, 4)] = u32(record + 8);
    }
    REQUIRE(tables.count("head") == 1);
    REQUIRE(tables.count("loca") == 1);
    REQUIRE(tables.count("glyf") == 1);
    const bool longOffsets = u16(tables["head"] + 50) == 1;
    const auto offsetOf = [&](unsigned glyph) {
        return longOffsets ? u32(tables["loca"] + 4 * std::size_t(glyph)) : 2 * std::size_t(u16(tables["loca"] + 2 * std::size_t(glyph)));
    };
    std::set<unsigned> out;
    std::vector<unsigned> todo(shown.begin(), shown.end());
    while (!todo.empty()) {
        const unsigned glyph = todo.back();
        todo.pop_back();
        if (!out.insert(glyph).second) continue;
        const std::size_t begin = offsetOf(glyph), end = offsetOf(glyph + 1);
        if (end <= begin) continue;
        const std::size_t at0 = tables["glyf"] + begin;
        if (static_cast<short>(u16(at0)) >= 0) continue;   // a simple glyph
        std::size_t at = at0 + 10;
        for (;;) {
            const unsigned flags = u16(at);
            todo.push_back(u16(at + 2));
            at += 4 + ((flags & 0x1) ? 4 : 2);
            if (flags & 0x8) at += 2;
            else if (flags & 0x40) at += 4;
            else if (flags & 0x80) at += 8;
            if (!(flags & 0x20)) break;
        }
    }
    return out;
}
} // namespace

TEST_CASE("each script is drawn and read back", "[8c][8c-A-14]")
{
    Writer writer;
    std::vector<Drawn> pages;
    for (const QString& sample : samples()) pages.push_back(writer.draw(sample));
    pdf::ops::CollectedAppearanceObjects objects(3);
    const std::string bytes = writer.pdf(pages, objects);
    auto opened = openBytes(bytes, "8c-A-14-scripts.pdf");
    REQUIRE(opened->backend.pages(opened->handle)->count() == static_cast<int>(pages.size()));

    for (std::size_t p = 0; p < pages.size(); ++p) {
        const Drawn& drawn = pages[p];
        INFO("sample " << p << ": " << drawn.text.toStdString());
        // No glyph is .notdef: id 0 is never written.
        CHECK(drawn.content.find("<0000>") == std::string::npos);

        // The engine's characters, in order, equal the sample's (white space aside: the engine supplies its own).
        const core::text::PageTextModel model = extract(*opened, static_cast<int>(p));
        QString read;
        for (const core::text::TextChar& c : model.chars()) {
            if (c.codepoint > 0xFFFF) {
                read += QChar(QChar::highSurrogate(c.codepoint));
                read += QChar(QChar::lowSurrogate(c.codepoint));
            } else {
                read += QChar(static_cast<char16_t>(c.codepoint));
            }
        }
        INFO("read back: " << read.toStdString());
        CHECK(withoutSpaces(read).toStdString() == withoutSpaces(drawn.text).toStdString());

        // Every glyph with an advance and a character that is not a space has ink in its box.
        const core::RasterImage image = render(*opened, static_cast<int>(p));
        int inkless = 0;
        for (const Drawn::Glyph& glyph : drawn.glyphs)
            if (glyph.ink && inkIn(image, glyph.box) == 0) ++inkless;
        CHECK(inkless == 0);
    }
}

TEST_CASE("the embedded font is what D8c-5 says", "[8c][8c-A-15]")
{
    Writer writer;
    std::vector<Drawn> pages;
    for (const QString& sample : samples()) pages.push_back(writer.draw(sample));
    pdf::ops::CollectedAppearanceObjects objects(3);
    (void)writer.pdf(pages, objects);
    REQUIRE(writer.order.size() >= 6);

    for (const QString& family : writer.order) {
        INFO(family.toStdString());
        const std::string key = "font:" + family.toStdString();
        const auto* type0Entry = entryNamed(objects, key);
        REQUIRE(type0Entry != nullptr);
        const CosObject& type0 = type0Entry->object;
        CHECK(type0.get("Subtype").text() == "Type0");
        CHECK(type0.get("Encoding").text() == "Identity-H");
        const std::string base = type0.get("BaseFont").text();
        REQUIRE(base.size() > 7);
        CHECK(base[6] == '+');
        CHECK(std::all_of(base.begin(), base.begin() + 6, [](char c) { return c >= 'A' && c <= 'Z'; }));
        REQUIRE(entryAt(objects, type0.get("ToUnicode")) != nullptr);

        REQUIRE(type0.get("DescendantFonts").items().size() == 1);
        const CosObject* cid = entryAt(objects, type0.get("DescendantFonts").items().front());
        REQUIRE(cid != nullptr);
        CHECK(cid->get("Subtype").text() == "CIDFontType2");
        CHECK(cid->get("CIDToGIDMap").text() == "Identity");
        CHECK(cid->get("BaseFont").text() == base);

        // `/W` equals the face's advances, in thousandths of an em, for exactly the glyphs used.
        const auto original = pdf::ops::FontProgram::read(*writer.faces.bytes(family), pdf::ops::ProgramKind::Sfnt);
        REQUIRE(original);
        const double perEm = 1000.0 / original.value().unitsPerEm();
        std::set<unsigned> listed;
        const std::vector<CosObject>& w = cid->get("W").items();
        for (std::size_t i = 0; i + 1 < w.size(); i += 2) {
            unsigned glyph = static_cast<unsigned>(w[i].integerValue());
            for (const CosObject& value : w[i + 1].items()) {
                INFO("glyph " << glyph);
                CHECK(std::abs(value.numberValue() - original.value().advance(glyph).value_or(-1) * perEm) < 0.001);
                listed.insert(glyph++);
            }
        }
        std::set<unsigned> used;
        for (const auto& [glyph, width] : writer.fonts.at(family)->widths()) used.insert(glyph);
        CHECK(listed == used);

        // The program: an sfnt whose glyphs end at the highest one kept.
        const CosObject* descriptor = entryAt(objects, cid->get("FontDescriptor"));
        REQUIRE(descriptor != nullptr);
        CHECK(descriptor->get("FontName").text() == base);
        const auto* file = entryNamed(objects, key + ":program");
        REQUIRE(file != nullptr);
        REQUIRE(file->data);
        CHECK(descriptor->get("FontFile2").reference().number == file->at.number);
        auto inflated = pdf::cos::filters::flateDecode(*file->data);
        REQUIRE(inflated);
        const std::string program(inflated.value().begin(), inflated.value().end());
        CHECK(file->object.get("Length1").integerValue() == static_cast<long long>(program.size()));
        auto cut = pdf::ops::FontProgram::read(program, pdf::ops::ProgramKind::Sfnt);
        REQUIRE(cut);
        // The glyphs kept are those shown and the components they draw with (HarfBuzz closes a composite over its parts).
        const std::set<unsigned> kept = withComponents(*writer.faces.bytes(family), used);
        CHECK(cut.value().glyphCount() == *kept.rbegin() + 1);
    }
}

TEST_CASE("ActualText where a glyph cannot carry its text", "[8c][8c-A-16]")
{
    Writer writer;
    struct Case {
        QString text;
        bool spanned;
        const char* why;
    };
    const std::vector<Case> cases{
        {QStringLiteral(u"\u05E9\u05DC\u05D5\u05DD"), true, "a right-to-left run"},
        {QStringLiteral(u"\u0645\u0631\u062D\u0628\u0627"), true, "a right-to-left run, joined"},
        {QStringLiteral(u"\u0E19\u0E49\u0E33"), true, "a cluster of four glyphs"},
        {QStringLiteral(u"\u041F\u0440\u0438\u0432\u0435\u0442"), false, "one glyph a character, left to right"},
        {QStringLiteral(u"\u10D2\u10D0\u10DB\u10D0\u10E0\u10EF\u10DD\u10D1\u10D0"), false, "one glyph a character, left to right"},
    };
    for (const Case& c : cases) {
        INFO(c.why << ": " << c.text.toStdString());
        const Drawn drawn = writer.draw(c.text);
        REQUIRE(drawn.spanned.size() == 1);
        CHECK(drawn.spanned.front() == c.spanned);
        const std::string actual = "/ActualText " + pdf::ops::hexTextString(c.text);
        CHECK((drawn.content.find(actual) != std::string::npos) == c.spanned);
        CHECK((drawn.content.find("BDC") != std::string::npos) == c.spanned);
        CHECK_FALSE(drawn.wholeLine);
    }

    const auto spansIn = [](const std::string& content) {
        std::size_t spans = 0;
        for (std::size_t at = content.find("BDC"); at != std::string::npos; at = content.find("BDC", at + 1)) ++spans;
        return spans;
    };

    // A left-to-right run in a script written without spaces wraps ONLY the clusters that need it (Stage 8c guide I-06:
    // Acrobat's search finds no Thai word inside a span round the whole line, which is one run). `ตาราง น้ำ`: `น้ำ`, four
    // glyphs, wrapped alone; `ตาราง` read through `/ToUnicode`. `น้ำ` above left SARA AA's glyph (half of SARA AM)
    // carrying nothing, so `ตาราง`'s first use of it sets its mapping -- and is not wrapped for it.
    const QString thai = QStringLiteral(u"\u0E15\u0E32\u0E23\u0E32\u0E07 \u0E19\u0E49\u0E33");
    const Drawn line = writer.draw(thai);
    {
        INFO("a Thai line: " << thai.toStdString());
        REQUIRE(line.spanned.size() == 1);
        CHECK(line.spanned.front());
        CHECK_FALSE(line.wholeLine);
        CHECK(spansIn(line.content) == 1);
        CHECK(line.content.find("/ActualText " + pdf::ops::hexTextString(QStringLiteral(u"\u0E19\u0E49\u0E33"))) != std::string::npos);
        CHECK(line.content.find("/ActualText " + pdf::ops::hexTextString(thai)) == std::string::npos);
        // `ตาราง`'s glyphs are shown before the span opens.
        CHECK(line.content.find("TJ") < line.content.find("BDC"));
        const ShapedRun& run = line.shaped.lines.front().runs.front();
        for (const core::text::ShapedGlyph& g : run.glyphs) {
            if (g.cluster != 1) continue;
            const auto& unicode = writer.fonts.at(run.face->family())->unicode();
            REQUIRE(unicode.count(g.glyph) == 1);
            CHECK(unicode.at(g.glyph) == std::u16string(u"\u0E32"));
        }
    }

    // In a script written WITH spaces the run is wrapped whole, as before I-06's fix: M-01's Hindi line, whose clusters
    // of several glyphs (`ता`, `लि`, `का` ...) Acrobat's search did not find wrapped one by one -- in Edge's file either --
    // and found wrapped whole.
    const QString hindi = QStringLiteral(u"\u0915\u0943\u092A\u092F\u093E \u0924\u093E\u0932\u093F\u0915\u093E \u091C\u093E\u0901\u091A\u0947\u0902");
    const Drawn devanagari = writer.draw(hindi);
    {
        INFO("a Hindi line: " << hindi.toStdString());
        REQUIRE(devanagari.spanned.size() == 1);
        CHECK(devanagari.spanned.front());
        CHECK(spansIn(devanagari.content) == 1);
        CHECK(devanagari.content.find("/ActualText " + pdf::ops::hexTextString(hindi)) != std::string::npos);
    }

    // A glyph whose mapping an earlier use set to something else needs a span too: HYPHEN-MINUS and HYPHEN are one
    // glyph in Segoe UI (its `cmap`, read 2026-12-27), and the second use carries U+2010 -- a Latin run, so wrapped whole.
    const QString hyphens = QStringLiteral(u"a-b\u2010c");
    const Drawn twice = writer.draw(hyphens);
    {
        INFO("hyphen-minus, then hyphen");
        REQUIRE(twice.spanned.size() == 1);
        const ShapedRun& run = twice.shaped.lines.front().runs.front();
        REQUIRE(run.glyphs.size() == 5);
        REQUIRE(run.glyphs[1].glyph == run.glyphs[3].glyph);
        CHECK(twice.spanned.front());
        CHECK(spansIn(twice.content) == 1);
        CHECK(twice.content.find("/ActualText " + pdf::ops::hexTextString(hyphens)) != std::string::npos);
    }

    // Each read back by the engine as written, in order.
    pdf::ops::CollectedAppearanceObjects objects(3);
    auto opened = openBytes(writer.pdf({line, devanagari, twice}, objects), "8c-A-16-clusters.pdf");
    for (const auto& [page, drawn] : std::vector<std::pair<int, const Drawn*>>{{0, &line}, {1, &devanagari}, {2, &twice}}) {
        QString read;
        const core::text::PageTextModel model = extract(*opened, page);
        for (const core::text::TextChar& c : model.chars()) read += QChar(static_cast<char16_t>(c.codepoint));
        INFO("page " << page << " read back: " << read.toStdString());
        CHECK(withoutSpaces(read).toStdString() == withoutSpaces(drawn->text).toStdString());
    }

    // A line displayed out of logical order: wrapped ONCE, whole, its runs not wrapped inside it.
    const QString mixed = QStringLiteral(u"\u0645\u0631\u062D\u0628\u0627 Ali \u0628\u0627\u0644\u0639\u0627\u0644\u0645");
    const Drawn drawn = writer.draw(mixed);
    CHECK(drawn.wholeLine);
    REQUIRE(drawn.spanned.size() >= 3);
    for (const bool spanned : drawn.spanned) CHECK_FALSE(spanned);
    CHECK(drawn.content.find("/ActualText " + pdf::ops::hexTextString(mixed)) != std::string::npos);
    CHECK(spansIn(drawn.content) == 1);
}

TEST_CASE("the subset holds exactly the glyphs shown", "[8c][8c-A-17]")
{
    Writer writer;
    std::vector<Drawn> pages;
    for (const QString& sample : samples()) pages.push_back(writer.draw(sample));
    pdf::ops::CollectedAppearanceObjects objects(3);
    (void)writer.pdf(pages, objects);
    for (const QString& family : writer.order) {
        INFO(family.toStdString());
        const auto original = pdf::ops::FontProgram::read(*writer.faces.bytes(family), pdf::ops::ProgramKind::Sfnt);
        REQUIRE(original);
        const auto* file = entryNamed(objects, "font:" + family.toStdString() + ":program");
        REQUIRE(file != nullptr);
        auto inflated = pdf::cos::filters::flateDecode(*file->data);
        REQUIRE(inflated);
        auto cut = pdf::ops::FontProgram::read(std::string(inflated.value().begin(), inflated.value().end()),
                                               pdf::ops::ProgramKind::Sfnt);
        REQUIRE(cut);
        std::set<unsigned> used{0};
        for (const auto& [glyph, width] : writer.fonts.at(family)->widths()) used.insert(glyph);
        // What a reader draws: the glyphs shown, `.notdef`, and the components of a composite among them.
        const std::set<unsigned> shown = withComponents(*writer.faces.bytes(family), used);
        int missing = 0, extra = 0;
        // A glyph shown keeps its outline (a space has none in the face either) -- one past the cut's end has lost it,
        // which a walk of the cut alone would never reach; one not shown has none.
        for (const unsigned g : shown)
            if (original.value().drawsSomething(g) && (g >= cut.value().glyphCount() || !cut.value().drawsSomething(g))) ++missing;
        for (unsigned g = 0; g < cut.value().glyphCount(); ++g)
            if (shown.count(g) == 0 && cut.value().drawsSomething(g)) ++extra;
        CHECK(missing == 0);
        CHECK(extra == 0);
    }
}
