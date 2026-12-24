// tests/render/tst_typedcomments -- Stage 8c T6 (`Stage8c-Scripts-Plan.md` §6; guide `Stage8c-Scripts-Testing-Guide.md`
// §5.6): typed comments in every script, drawn by the shipped appearance builder in this machine's faces and read back
// by PDFium.
//
//   * A-20: a text box, a callout, a typewriter and a dynamic stamp whose author is `Зоя Мюллер`, each in each of
//     `tests/fonts/samples.txt`'s fourteen lines: the text PDFium extracts equals the comment's (whitespace aside), and a
//     free text's every spacing glyph has ink where its layout put it.
//   * A-21: `Ali said: مرحبا` -- `Ali said: ` in `/Helv`, not embedded; the Arabic in the embedded face; its glyphs
//     right to left.
//   * A-22 (its engine half; the file half is `tests/unit/tst_annotfreetext.cpp`'s): kana in the Japanese face, Hangul
//     in the Korean, an ideograph in the language rule's (D6-34), and no predefined collection in any appearance.
//   * A-26: a comment written as Stage 6 wrote one -- a predefined collection, not embedded -- is left byte for byte as
//     it was when another page is turned and saved (D8c-2), and regenerated, embedded, when it is edited.
//
// HOW AN APPEARANCE IS READ: PDFium's text extraction reads a page's content and not an annotation's appearance, so
// each appearance is drawn onto a page of its own as a form XObject, mapped onto its rectangle as ISO 32000-1 12.5.5
// maps an appearance -- the bytes the builder made, unchanged. WHAT IT DOES NOT COVER (convention 19): how a READER
// shows an annotation's appearance -- PDFium draws the same form either way -- and Acrobat's reading of `/DA` (M-01).
//
// No corpus file holds a typed CJK comment (the guide's `corpus/annotations/` does not exist), so A-26 writes one
// from Stage 6's own pieces -- `layoutTypedText` in Standard, `AppearanceStreamBuilder::fontObject` and `encodeText`.

#include <catch2/catch_test_macros.hpp>

#include "core/backend.h"
#include "core/cmd/CommandJournal.h"
#include "core/cmd/commands/AnnotationCommands.h"
#include "core/cmd/commands/PageCommands.h"
#include "core/doc/Annotation.h"
#include "core/doc/Document.h"
#include "core/doc/SaveCoordinator.h"
#include "core/doc/Stamps.h"
#include "core/doc/TypedText.h"
#include "core/render/RenderRequest.h"
#include "core/text/FaceLibrary.h"
#include "core/text/PageTextModel.h"
#include "core/text/TextShaper.h"
#include "pdf/DocumentBackendImpl.h"
#include "pdf/cos/IncrementalWriter.h"
#include "pdf/ops/AppearanceStreamBuilder.h"
#include "pdf/render/FontResolverBridge.h"
#include "platform/win/WinDurableFiles.h"
#include "platform/win/WinFontResolver.h"

#include <QDir>
#include <QFile>
#include <QTemporaryDir>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <memory>
#include <string>
#include <vector>

using namespace rawpage;
using core::Annotation;
using core::AnnotationSubtype;
using core::FreeTextKind;
using core::PdfPoint;
using core::PdfRect;
using core::TypedFont;
using pdf::cos::CosObject;

namespace {

constexpr double kScale = 2.0;
constexpr double kPageWidth = 900.0;
constexpr double kPageHeight = 400.0;
const QString kAuthor = QStringLiteral("Зоя Мюллер");
constexpr std::int64_t kNow = 1'800'000'000;

// THIS MACHINE'S FACES lent to typed text, as the composition root lends them, and PDFium's font bridge for the rest.
struct LentFaces {
    platform::win::WinFontResolver resolver;
    pdf::DocumentBackendImpl backend;
    core::text::FaceLibrary faces{backend.fontSource()};
    LentFaces()
    {
        REQUIRE(pdf::render::FontResolverBridge::install(resolver));
        core::setTypedTextFaces(&faces);
    }
    ~LentFaces()
    {
        core::setTypedTextFaces(nullptr);
        pdf::render::FontResolverBridge::uninstall();
    }
};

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

std::string number(double value)
{
    char buffer[40];
    std::snprintf(buffer, sizeof buffer, "%.4f", value);
    return buffer;
}

// A free text as the tool makes one, fitted: box and callout 260 points wide, a typewriter on one line.
Annotation typed(FreeTextKind kind, const QString& text, TypedFont han = TypedFont::Simplified)
{
    Annotation a = core::newAnnotation(AnnotationSubtype::FreeText, 0, kAuthor, kNow);
    a.intent = QString(core::freeTextIntent(kind));
    a.contents = text;
    a.color = {0.0, 0.0, 0.6};
    a.borderWidth = kind == FreeTextKind::Typewriter ? 0.0 : 1.0;
    a.defaultAppearance = core::freeTextDefaultAppearance(TypedFont::Helvetica, 14.0, {0.0});
    const double inset = *a.borderWidth + core::kFreeTextPadding;
    a.rect = core::freeTextBoxAt(PdfPoint{120, 380}, kind == FreeTextKind::Typewriter ? 20.0 : 260.0, 14 * 1.2 + 2 * inset, 0);
    if (kind == FreeTextKind::Callout) {
        a.lineEndings = {QStringLiteral("OpenArrow")};
        a.callout = core::calloutLeader(PdfPoint{40, 60}, a.rect);
    }
    const core::Result<Annotation> fitted = core::fittedFreeText(a, han);
    INFO(text.toStdString() << (fitted ? std::string() : " " + std::string(fitted.error().messageKey.data())));
    REQUIRE(fitted);
    return fitted.value();
}

// The appearance's form drawn onto a page of its own, mapped onto its rectangle (ISO 32000-1 12.5.5).
struct Drawn {
    std::string pdf;
    std::vector<std::string> fonts;   // every font object's dictionary as written, serialized
    std::string content;              // the appearance's own content
};

std::array<double, 6> formToRect(const CosObject& form, const PdfRect& rect)
{
    const auto at = [](const CosObject& array, std::size_t i, double fallback) {
        return array.isArray() && array.items().size() > i ? array.items()[i].numberValue(fallback) : fallback;
    };
    const CosObject box = form.get("BBox");
    const CosObject m = form.get("Matrix");
    const double mm[6] = {at(m, 0, 1), at(m, 1, 0), at(m, 2, 0), at(m, 3, 1), at(m, 4, 0), at(m, 5, 0)};
    double x0 = 1e300, y0 = 1e300, x1 = -1e300, y1 = -1e300;
    for (const auto& [x, y] : {std::pair{at(box, 0, 0), at(box, 1, 0)}, std::pair{at(box, 2, 0), at(box, 1, 0)},
                               std::pair{at(box, 0, 0), at(box, 3, 0)}, std::pair{at(box, 2, 0), at(box, 3, 0)}}) {
        const double tx = mm[0] * x + mm[2] * y + mm[4];
        const double ty = mm[1] * x + mm[3] * y + mm[5];
        x0 = std::min(x0, tx), y0 = std::min(y0, ty), x1 = std::max(x1, tx), y1 = std::max(y1, ty);
    }
    const double sx = (x1 - x0) > 0 ? rect.size.width / (x1 - x0) : 1.0;
    const double sy = (y1 - y0) > 0 ? rect.size.height / (y1 - y0) : 1.0;
    return {sx, 0, 0, sy, rect.left() - x0 * sx, rect.bottom() - y0 * sy};
}

Drawn drawn(const Annotation& a)
{
    pdf::ops::CollectedAppearanceObjects objects(4);
    auto built = pdf::ops::AppearanceStreamBuilder::normal(a, objects);
    INFO((built ? std::string() : std::string(built.error().messageKey.data()) + " " + built.error().context.toStdString()));
    REQUIRE(built);
    Drawn out;
    out.content = built.value().data;
    std::vector<std::string> bodies;
    bodies.push_back("<< /Type /Catalog /Pages 2 0 R >>");
    bodies.push_back("<< /Type /Pages /Kids [3 0 R] /Count 1 >>");
    bodies.push_back(std::string());
    const auto stream = [](CosObject dictionary, const std::string& data) {
        dictionary.insert("Length", CosObject::makeInteger(static_cast<long long>(data.size())));
        return pdf::cos::serializeObject(dictionary) + "\nstream\n" + data + "\nendstream";
    };
    for (const auto& entry : objects.entries()) {
        REQUIRE(entry.at.number == static_cast<long long>(bodies.size()) + 1);
        bodies.push_back(entry.data ? stream(entry.object, *entry.data) : pdf::cos::serializeObject(entry.object));
        if (entry.object.isDictionary() && entry.object.get("Type").isName() && entry.object.get("Type").text() == "Font")
            out.fonts.push_back(pdf::cos::serializeObject(entry.object));
    }
    const long long form = static_cast<long long>(bodies.size()) + 1;
    bodies.push_back(stream(built.value().dictionary, built.value().data));
    const std::array<double, 6> m = formToRect(built.value().dictionary, a.rect);
    const std::string content = "q " + number(m[0]) + " 0 0 " + number(m[3]) + " " + number(m[4]) + " " + number(m[5]) + " cm /A Do Q";
    const long long contents = static_cast<long long>(bodies.size()) + 1;
    bodies.push_back("<< /Length " + std::to_string(content.size()) + " >>\nstream\n" + content + "\nendstream");
    bodies[2] = "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 " + number(kPageWidth) + " " + number(kPageHeight) + "] /Contents "
                + std::to_string(contents) + " 0 R /Resources << /XObject << /A " + std::to_string(form) + " 0 R >> >> >>";
    std::string pdf = "%PDF-1.7\n%\xE2\xE3\xCF\xD3\n";
    std::vector<std::size_t> offsets;
    for (std::size_t i = 0; i < bodies.size(); ++i) {
        offsets.push_back(pdf.size());
        pdf += std::to_string(i + 1) + " 0 obj\n" + bodies[i] + "\nendobj\n";
    }
    const std::size_t xref = pdf.size();
    pdf += "xref\n0 " + std::to_string(bodies.size() + 1) + "\n0000000000 65535 f \n";
    for (const std::size_t offset : offsets) {
        char line[24];
        std::snprintf(line, sizeof line, "%010zu 00000 n \n", offset);
        pdf += line;
    }
    pdf += "trailer\n<< /Size " + std::to_string(bodies.size() + 1) + " /Root 1 0 R >>\nstartxref\n" + std::to_string(xref) + "\n%%EOF\n";
    out.pdf = std::move(pdf);
    return out;
}

struct Opened {
    QTemporaryDir directory;
    core::DocumentHandle handle;
};

std::unique_ptr<Opened> open(pdf::DocumentBackendImpl& backend, const std::string& bytes)
{
    auto opened = std::make_unique<Opened>();
    REQUIRE(opened->directory.isValid());
    const QString path = opened->directory.filePath(QStringLiteral("comment.pdf"));
    QFile file(path);
    REQUIRE(file.open(QIODevice::WriteOnly));
    REQUIRE(file.write(bytes.data(), static_cast<qint64>(bytes.size())) == static_cast<qint64>(bytes.size()));
    file.close();
    auto handle = backend.open(path, nullptr);
    REQUIRE(handle);
    opened->handle = handle.value();
    return opened;
}

QString extracted(pdf::DocumentBackendImpl& backend, core::DocumentHandle handle)
{
    core::ITextExtractor* extractor = backend.textExtractor(handle);
    REQUIRE(extractor != nullptr);
    core::text::PageTextModel model;
    REQUIRE(extractor->extractPage(handle, 0, model));
    QString out;
    for (const core::text::TextChar& c : model.chars()) out += QString::fromUcs4(&c.codepoint, 1);
    return withoutSpaces(out);
}

core::RasterImage raster(pdf::DocumentBackendImpl& backend, core::DocumentHandle handle)
{
    core::render::RenderRequest request;
    request.document = handle;
    request.pageIndex = 0;
    request.deviceScale = kScale;
    request.revision = core::Revision::initial();
    request.flags = core::render::RenderFlags::Annotations;
    request.tile = core::render::TileRect{0, 0, static_cast<int>(kPageWidth * kScale), static_cast<int>(kPageHeight * kScale)};
    auto image = backend.rasterizer(handle)->raster(request);
    REQUIRE(image);
    return image.value();
}

int inkIn(const core::RasterImage& image, const PdfRect& box)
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

// Every spacing glyph of a free text's layout, where its appearance puts it on the page: a glyph's advance wide and an
// em tall, its text with it. Box and fitting as `AppearanceStreamBuilder`'s free text sets them (left-justified).
struct GlyphBox {
    PdfRect box;
    QString text;
};
std::vector<GlyphBox> glyphBoxes(const Annotation& a)
{
    const std::optional<core::FreeTextFrame> frame = core::freeTextFrame(a);
    REQUIRE(frame);
    const core::FreeTextStyle style = core::freeTextStyle(a);
    const std::optional<double> wrap = core::freeTextKind(a) == FreeTextKind::Typewriter
                                           ? std::nullopt
                                           : std::optional<double>(std::max(frame->width - 2.0 * frame->inset, 0.0));
    auto layout = core::layoutTypedText(a.contents, style.size, wrap, style.han.value_or(TypedFont::Simplified),
                                        core::TypedFaces::Embedded);
    REQUIRE(layout);
    const double size = layout.value().size;
    std::vector<GlyphBox> out;
    for (std::size_t i = 0; i < layout.value().lines.size(); ++i) {
        const core::TypedLine& line = layout.value().lines[i];
        double x = frame->inset;
        const double y = frame->height - frame->inset - core::kTypedAscent * size - static_cast<double>(i) * core::kTypedLeading * size;
        for (const core::TypedRun& run : line.runs) {
            const auto add = [&](double from, double width, const QString& text) {
                if (width < 0.5 || text.trimmed().isEmpty()) return;
                const PdfPoint p = frame->mapped(from, y - 0.3 * size);
                out.push_back(GlyphBox{PdfRect{p, core::PdfSize{width, 1.3 * size}}, text});
            };
            if (run.embedded()) {
                const auto& shaped = line.paragraph->lines[static_cast<std::size_t>(line.shapedLine)].runs[static_cast<std::size_t>(run.shaped)];
                for (const core::text::ShapedGlyph& g : shaped.glyphs) {
                    add(x + g.xOffset * size, g.advance * size, line.paragraph->text.mid(g.cluster, 1));
                    x += g.advance * size;
                }
            } else {
                for (const QChar c : run.text) {
                    const double w = core::typedAdvance(run.font, c.unicode()) * size / 1000.0;
                    add(x, w, QString(c));
                    x += w;
                }
            }
        }
    }
    return out;
}

bool predefinedCollection(const std::string& font)
{
    for (const char* name : {"STSong-Light", "MSung-Light", "KozMinPro-Regular", "HYSMyeongJo-Medium"})
        if (font.find(std::string("/BaseFont /") + name) != std::string::npos) return true;
    return false;
}

} // namespace

TEST_CASE("typed comments a box a callout a typewriter and a dynamic stamp in every script are drawn and read back",
          "[typedcomments][8c-A-20]")
{
    LentFaces lent;
    int glyphsInked = 0;
    for (const QString& sample : samples()) {
        for (const FreeTextKind kind : {FreeTextKind::Box, FreeTextKind::Callout, FreeTextKind::Typewriter}) {
            INFO("free text " << static_cast<int>(kind) << ": " << sample.toStdString());
            const Annotation a = typed(kind, sample);
            const Drawn d = drawn(a);
            for (const std::string& font : d.fonts) CHECK_FALSE(predefinedCollection(font));
            auto opened = open(lent.backend, d.pdf);
            CHECK(extracted(lent.backend, opened->handle) == withoutSpaces(sample));
            const core::RasterImage image = raster(lent.backend, opened->handle);
            for (const GlyphBox& glyph : glyphBoxes(a)) {
                INFO("glyph " << glyph.text.toStdString());
                CHECK(inkIn(image, glyph.box) > 0);
                ++glyphsInked;
            }
            (void)lent.backend.close(opened->handle);
        }
        // A dynamic stamp: its baked lines, the author's name in Cyrillic, and the sample as a line of its own.
        auto stamp = core::newDynamicStamp(QStringLiteral("DynamicApproved"), 0, PdfPoint{450, 200}, kAuthor, kNow, 0);
        INFO("dynamic stamp: " << sample.toStdString());
        REQUIRE(stamp);
        Annotation s = stamp.value();
        s.contents += QLatin1Char('\n') + sample;
        auto fitted = core::stampFittedTo(s, PdfRect{PdfPoint{100, 60}, core::PdfSize{700, 300}});
        REQUIRE(fitted);
        const Drawn d = drawn(fitted.value());
        for (const std::string& font : d.fonts) CHECK_FALSE(predefinedCollection(font));
        auto opened = open(lent.backend, d.pdf);
        CHECK(extracted(lent.backend, opened->handle) == withoutSpaces(core::stampTitle(s.icon) + s.contents));
        CHECK(inkIn(raster(lent.backend, opened->handle), fitted.value().rect) > 0);
        (void)lent.backend.close(opened->handle);
    }
    // The walk saw the glyphs it says it did: 936 spacing glyphs on 2026-12-24, this machine's faces.
    CHECK(glyphsInked >= 900);
}

TEST_CASE("typed comments a mixed line keeps Latin in Helvetica and sets the Arabic right to left in an embedded face",
          "[typedcomments][8c-A-21]")
{
    LentFaces lent;
    const QString text = QStringLiteral("Ali said: مرحبا");
    const Annotation a = typed(FreeTextKind::Box, text);
    const Drawn d = drawn(a);
    // `Ali said: ` in /Helv, as WinAnsi codes; the Arabic in an embedded face, as a TJ array.
    CHECK(d.content.find("/Helv 14 Tf\n<416C6920736169643A20> Tj") != std::string::npos);
    CHECK(d.content.find("/RPSegoeUI 14 Tf\n") != std::string::npos);
    CHECK(d.content.find("] TJ") != std::string::npos);
    int helvetica = 0, embedded = 0;
    for (const std::string& font : d.fonts) {
        if (font.find("/BaseFont /Helvetica") != std::string::npos) {
            ++helvetica;
            CHECK(font.find("/FontDescriptor") == std::string::npos);
        }
        if (font.find("SegoeUI") != std::string::npos && font.find("/Type0") != std::string::npos) ++embedded;
    }
    CHECK(helvetica == 1);
    CHECK(embedded == 1);
    // The Arabic's glyphs, left to right on the page, are its characters right to left.
    auto layout = core::layoutTypedText(text, 14.0, std::nullopt, TypedFont::Simplified, core::TypedFaces::Embedded);
    REQUIRE(layout);
    REQUIRE(layout.value().lines.size() == 1);
    const core::TypedLine& line = layout.value().lines.front();
    REQUIRE(line.runs.size() == 2);
    CHECK_FALSE(line.runs[0].embedded());
    REQUIRE(line.runs[1].embedded());
    const auto& arabic = line.paragraph->lines.front().runs[static_cast<std::size_t>(line.runs[1].shaped)];
    REQUIRE(arabic.glyphs.size() >= 2);
    for (std::size_t i = 1; i < arabic.glyphs.size(); ++i) CHECK(arabic.glyphs[i].cluster <= arabic.glyphs[i - 1].cluster);
    CHECK(arabic.glyphs.front().cluster > arabic.glyphs.back().cluster);
    auto opened = open(lent.backend, d.pdf);
    CHECK(extracted(lent.backend, opened->handle) == withoutSpaces(text));
    (void)lent.backend.close(opened->handle);
}

TEST_CASE("typed comments kana in the Japanese face Hangul in the Korean and an ideograph in its language's",
          "[typedcomments][8c-A-22]")
{
    LentFaces lent;
    struct Case {
        QString text;
        TypedFont han;
        QString family;   // every embedded run's (a run ends where the script does: 日本語, の and テキスト are three)
    };
    const std::vector<Case> cases{
        {QStringLiteral("漢字"), TypedFont::Simplified, QStringLiteral("Microsoft YaHei")},
        {QStringLiteral("漢字"), TypedFont::Traditional, QStringLiteral("Microsoft JhengHei")},
        {QStringLiteral("漢字"), TypedFont::Japanese, QStringLiteral("Yu Gothic")},
        {QStringLiteral("漢字"), TypedFont::Korean, QStringLiteral("Malgun Gothic")},
        // Kana is Japanese and Hangul Korean whatever the person's language (D6-34 (a)).
        {QStringLiteral("かな"), TypedFont::Simplified, QStringLiteral("Yu Gothic")},
        {QStringLiteral("한글"), TypedFont::Traditional, QStringLiteral("Malgun Gothic")},
        // Ideographs beside kana are Japanese, whatever the person's language.
        {QStringLiteral("日本語のテキスト"), TypedFont::Simplified, QStringLiteral("Yu Gothic")},
    };
    for (const Case& c : cases) {
        INFO(c.text.toStdString() << " under " << static_cast<int>(c.han));
        auto layout = core::layoutTypedText(c.text, 14.0, std::nullopt, c.han, core::TypedFaces::Embedded);
        REQUIRE(layout);
        REQUIRE_FALSE(layout.value().lines.front().runs.empty());
        for (const core::TypedRun& run : layout.value().lines.front().runs) {
            REQUIRE(run.embedded());
            INFO(run.text.toStdString() << " in " << run.face->family().toStdString());
            CHECK(run.face->family() == c.family);
        }
        const Annotation a = typed(FreeTextKind::Typewriter, c.text, c.han);
        const Drawn d = drawn(a);
        REQUIRE_FALSE(d.fonts.empty());
        for (const std::string& font : d.fonts) CHECK_FALSE(predefinedCollection(font));
        auto opened = open(lent.backend, d.pdf);
        CHECK(extracted(lent.backend, opened->handle) == withoutSpaces(c.text));
        (void)lent.backend.close(opened->handle);
    }
}

TEST_CASE("typed comments an appearance written before 8c is left alone and an edit regenerates it embedded",
          "[typedcomments][8c-A-26]")
{
    LentFaces lent;
    QTemporaryDir scratch;
    REQUIRE(scratch.isValid());

    // A FILE AS STAGE 6 WROTE IT: two pages, a free text on the first in STSong-Light and Helvetica, not embedded.
    const QString contents = QStringLiteral("中文 comment");
    Annotation a = core::newAnnotation(AnnotationSubtype::FreeText, 0, kAuthor, kNow);
    a.rect = PdfRect{PdfPoint{100, 600}, core::PdfSize{200, 30}};
    a.contents = contents;
    a.defaultAppearance = QStringLiteral("/STSong 12 Tf 0 g");
    auto laid = core::layoutTypedText(contents, 12.0, std::nullopt, TypedFont::Simplified, core::TypedFaces::Standard);
    REQUIRE(laid);
    REQUIRE(laid.value().primary == TypedFont::Simplified);
    pdf::ops::CollectedAppearanceObjects objects(8);
    std::string fonts;
    std::string text = "BT 0 g 1 0 0 1 3 9 Tm\n";
    for (const core::TypedRun& run : laid.value().lines.front().runs) {
        const pdf::cos::CosRef at = pdf::ops::AppearanceStreamBuilder::fontObject(run.font, objects);
        const std::string resource = core::typedFontSpec(run.font).resource;
        if (fonts.find("/" + resource + " ") == std::string::npos) fonts += "/" + resource + " " + std::to_string(at.number) + " 0 R ";
        std::string hex;
        for (const unsigned char ch : pdf::ops::AppearanceStreamBuilder::encodeText(run.font, run.text)) {
            char two[3];
            std::snprintf(two, sizeof two, "%02X", ch);
            hex += two;
        }
        text += "/" + resource + " 12 Tf\n<" + hex + "> Tj\n";
    }
    text += "ET";
    std::vector<std::string> bodies(7);
    bodies[0] = "<< /Type /Catalog /Pages 2 0 R >>";
    bodies[1] = "<< /Type /Pages /Kids [3 0 R 4 0 R] /Count 2 >>";
    bodies[2] = "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 612 792] /Annots [5 0 R] >>";
    bodies[3] = "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 612 792] >>";
    bodies[4] = "<< /Type /Annot /Subtype /FreeText /Rect [100 600 300 630] /Contents <FEFF4E2D658700200063006F006D006D0065006E0074>"
                " /DA (/STSong 12 Tf 0 g) /NM (s6-cjk) /F 4 /P 3 0 R /AP << /N 6 0 R >> >>";
    bodies[5] = "<< /Type /XObject /Subtype /Form /BBox [0 0 200 30] /Resources << /Font << "
                + fonts + ">> >> /Length " + std::to_string(text.size()) + " >>\nstream\n" + text + "\nendstream";
    bodies[6] = "<< /Producer (A-26) >>";
    for (const auto& entry : objects.entries()) {
        REQUIRE(entry.at.number == static_cast<long long>(bodies.size()) + 1);
        bodies.push_back(pdf::cos::serializeObject(entry.object));
    }
    std::string file = "%PDF-1.7\n%\xE2\xE3\xCF\xD3\n";
    std::vector<std::size_t> offsets;
    for (std::size_t i = 0; i < bodies.size(); ++i) {
        offsets.push_back(file.size());
        file += std::to_string(i + 1) + " 0 obj\n" + bodies[i] + "\nendobj\n";
    }
    const std::size_t xref = file.size();
    file += "xref\n0 " + std::to_string(bodies.size() + 1) + "\n0000000000 65535 f \n";
    for (const std::size_t offset : offsets) {
        char line[24];
        std::snprintf(line, sizeof line, "%010zu 00000 n \n", offset);
        file += line;
    }
    file += "trailer\n<< /Size " + std::to_string(bodies.size() + 1) + " /Root 1 0 R /Info 7 0 R >>\nstartxref\n"
            + std::to_string(xref) + "\n%%EOF\n";
    const QString path = QDir(scratch.path()).filePath(QStringLiteral("stage6-cjk.pdf"));
    {
        QFile out(path);
        REQUIRE(out.open(QIODevice::WriteOnly));
        out.write(file.data(), static_cast<qint64>(file.size()));
    }

    platform::win::WinDurableFiles durable;
    pdf::DocumentBackendImpl& backend = lent.backend;
    auto handle = backend.open(path, nullptr);
    REQUIRE(handle);
    core::Document document;
    REQUIRE(document.hydrate(backend, handle.value()));
    core::CommandJournal journal(std::move(document), backend.mutationSink(handle.value()));
    core::SaveCoordinator coordinator(backend, &durable);
    const auto readFile = [&] {
        QFile in(path);
        REQUIRE(in.open(QIODevice::ReadOnly));
        return in.readAll().toStdString();
    };

    // ANOTHER PAGE TURNED and saved: the comment's appearance is not rewritten (D8c-2) -- what the save appends holds
    // neither the annotation nor its form, so both stay byte for byte where Stage 6 wrote them.
    REQUIRE(journal.run(std::make_unique<core::RotatePageCommand>(1, 90)));
    auto saved = coordinator.save(journal, path);
    INFO((saved ? std::string() : std::string(saved.error().messageKey.data())));
    REQUIRE(saved);
    REQUIRE(saved.value().kind == core::SaveOutcome::Kind::Saved);
    const std::string afterTurn = readFile();
    REQUIRE(afterTurn.size() > file.size());
    CHECK(afterTurn.compare(0, file.size(), file) == 0);
    const std::string turned = afterTurn.substr(file.size());
    CHECK(turned.find("/FreeText") == std::string::npos);
    CHECK(turned.find("\n5 0 obj") == std::string::npos);
    CHECK(turned.find("\n6 0 obj") == std::string::npos);

    // EDITED: regenerated through the new path -- embedded, no predefined collection, `/DA` naming the embedded face.
    const core::AnnotationStore& store = journal.document().annotations();
    REQUIRE(store.size() == 1);
    Annotation edited = store.at(0);
    edited.contents = QStringLiteral("中文 comment, edited");
    auto fitted = core::fittedFreeText(edited, TypedFont::Simplified);
    REQUIRE(fitted);
    REQUIRE(journal.run(std::make_unique<core::EditAnnotationCommand>(std::vector<Annotation>{fitted.value()})));
    auto again = coordinator.save(journal, path);
    REQUIRE(again);
    const std::string afterEdit = readFile().substr(afterTurn.size());
    CHECK(afterEdit.find("/FreeText") != std::string::npos);
    CHECK(afterEdit.find("/FontFile2") != std::string::npos);
    CHECK(afterEdit.find("/Identity-H") != std::string::npos);
    CHECK(afterEdit.find("STSong") == std::string::npos);
    CHECK(afterEdit.find("RPMicrosoftYaHei") != std::string::npos);
    (void)backend.close(handle.value());
}
