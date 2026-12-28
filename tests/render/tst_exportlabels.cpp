// tst_exportlabels -- Stage 8's corpus, as the ENGINE reads it. Stage 8 T1, guide case A-15's engine half
// (`Stage8-SaveExport-Testing-Guide.md` §5.3), decision D8-34.
//
// WHY THE LABELS ARE CHECKED HERE AS WELL AS IN `corpus/exportcheck.py`. That script proves each label describes the
// BYTES. Four things it cannot say, and every later Stage 8 case stands on them: that the two JBIG2 streams -- whose
// encoder has no decoder of its own to check itself with -- decode to the bitmap the Group 4 twin holds; that a glyph
// shown only in a pattern, an appearance or a form IS DRAWN, so losing it would be seen; that the words a label lists
// are the words a reader gets back; and which of `flatten-annots.pdf`'s annotations PDFium draws, which is not always
// what the standard says it should (the label holds both).
//
// WHAT IT DOES NOT COVER (convention 19): whether the `conform/good-*` files conform -- only that they open with no
// repair and show their text. That is veraPDF's, in CI (`tests/gates/check-verapdf.py`), and for the two PDF/X files
// nobody's. Nor the image kinds' samples through the engine one by one: they are compared as pictures by the golden
// suite, and their bytes by `exportcheck.py`.

#include <catch2/catch_test_macros.hpp>

#include "TextOracle.h"
#include "core/doc/Metadata.h"
#include "core/doc/RepairReport.h"
#include "core/render/RenderRequest.h"

#include <QDir>

#include <cmath>
#include <cstring>
#include <set>
#include <string>
#include <vector>

using namespace rawpage;
using namespace rawpage::test_oracle;
using core::render::RenderFlags;

namespace {

// What `corpus/make-export.py` writes. Fixed, so a fixture dropped from the generator fails here. 27 at Stage 8 T1; 70 since
// T10, the 43 conformance bad files (`conform/bad-<rule>.pdf`), one page each; 72 at T11 (two more); 77 since Stage 8
// guide I-26 (five more); 78 since guide I-47 (`bad-fontCharSet.pdf`); 79 since guide I-57 (`paper.pdf`, M-06's faults);
// 82 since Stage 9 guide I-02 (three conformance bad files).
constexpr int kExportLabels = 82;

std::vector<QString> exportLabels()
{
    const QDir labels(corpusPath("labels"));
    std::vector<QString> names;
    for (const QString& file : labels.entryList({QStringLiteral("export-*.json")}, QDir::Files, QDir::Name))
        names.push_back(file.chopped(5));
    return names;
}

core::RasterImage raster(Opened& opened, int index, double scale, RenderFlags flags)
{
    const core::PdfSize shown = opened.page(index).displaySize();
    core::render::RenderRequest request;
    request.document = opened.handle;
    request.pageIndex = index;
    request.deviceScale = scale;
    request.revision = core::Revision::initial();
    request.flags = flags;
    request.tile = core::render::TileRect{0, 0, static_cast<int>(std::ceil(shown.width * scale)),
                                          static_cast<int>(std::ceil(shown.height * scale))};
    auto image = opened.backend.rasterizer(opened.handle)->raster(request);
    REQUIRE(image);
    return std::move(image).value();
}

const unsigned char* pixel(const core::RasterImage& image, int x, int y)
{
    return reinterpret_cast<const unsigned char*>(image.pixels.constData())
           + static_cast<std::ptrdiff_t>(y) * image.bytesPerLine + x * 4;
}

bool sameColour(const unsigned char* a, const unsigned char* b) { return std::memcmp(a, b, 3) == 0; }

// The device rectangle of a page-space one on an UNROTATED page.
struct Region {
    int left, top, right, bottom;
};

Region regionOf(const core::RasterImage& image, double scale, double x0, double y0, double x1, double y1)
{
    return {static_cast<int>(std::ceil(x0 * scale)), static_cast<int>(std::ceil(image.height - y1 * scale)),
            static_cast<int>(std::floor(x1 * scale)), static_cast<int>(std::floor(image.height - y0 * scale))};
}

int darkPixels(const core::RasterImage& image, const Region& region)
{
    int count = 0;
    for (int y = region.top; y < region.bottom; ++y)
        for (int x = region.left; x < region.right; ++x) count += pixel(image, x, y)[1] < 100 ? 1 : 0;
    return count;
}

int differingIn(const core::RasterImage& a, const core::RasterImage& b, const Region& region)
{
    REQUIRE(a.width == b.width);
    REQUIRE(a.height == b.height);
    int count = 0;
    for (int y = region.top; y < region.bottom; ++y)
        for (int x = region.left; x < region.right; ++x) count += sameColour(pixel(a, x, y), pixel(b, x, y)) ? 0 : 1;
    return count;
}

QString squeezed(QString text)
{
    text.remove(QRegularExpression(QStringLiteral("\\s+")));
    return text;
}

} // namespace

TEST_CASE("export labels: every fixture opens with no repair and the pages its label lists", "[render][export][A-15]")
{
    const std::vector<QString> names = exportLabels();
    REQUIRE(static_cast<int>(names.size()) == kExportLabels);
    int pagesRead = 0;
    for (const QString& name : names) {
        const QJsonObject label = loadLabel(name.toStdString());
        const std::string file = label.value(QStringLiteral("file")).toString().toStdString();
        INFO(file);
        auto opened = openCorpus(file);
        const core::RepairReport* report = opened->backend.repairReport(opened->handle);
        CHECK((report == nullptr || report->isEmpty()));
        if (label.contains(QStringLiteral("pages")))
            CHECK(opened->pageCount() == label.value(QStringLiteral("pages")).toArray().size());
        pagesRead += opened->pageCount();
    }
    // images 3, jbig2 3, fonts 5 + 1, operators 3, dead-weight 5, flatten 4 + 1 + 1, transparent 3, metadata 8, conform 5,
    // report 2, invoice 1, slides 8, comments 15 -- since Stage 8 T10, the 43 conformance bad files, a page each -- and since
    // guide I-57, paper 3.
    CHECK(pagesRead == 68 + 54 + 3);   // 45 bad files at Stage 8 T11, 50 since guide I-26, 51 since I-47, 54 since Stage 9 guide
                                       // I-02; paper's 3 since I-57
}

TEST_CASE("export labels: PDFium decodes both JBIG2 streams to the bitmap their Group 4 twin holds", "[render][export][A-15]")
{
    const QJsonObject label = loadLabel("export-image-jbig2");
    auto opened = openCorpus("export/image-jbig2.pdf");
    // Each image is 400 samples over 240 points, so 120 dpi draws one sample a pixel; one image a page, all three at the
    // same place on it, so nothing but their samples can differ.
    const double scale = 120.0 / 72.0;
    const QJsonArray images = label.value(QStringLiteral("images")).toArray();
    REQUIRE(images.size() == 3);
    std::vector<core::RasterImage> drawn;
    for (int page = 0; page < 3; ++page) drawn.push_back(raster(*opened, page, scale, RenderFlags::None));
    const Region region = regionOf(drawn[0], scale, 48, 540, 288, 720);

    // The twin itself is a drawing, not a blank: a blank would match two streams that decoded to nothing.
    CHECK(darkPixels(drawn[2], region) > 20000);
    CHECK(differingIn(drawn[0], drawn[2], region) == 0);
    CHECK(differingIn(drawn[1], drawn[2], region) == 0);
    // THE CONTROL: the same comparison one sample aside must not pass.
    int aside = 0;
    for (int y = region.top; y < region.bottom; ++y)
        for (int x = region.left; x < region.right - 1; ++x) aside += sameColour(pixel(drawn[0], x, y), pixel(drawn[2], x + 1, y)) ? 0 : 1;
    CHECK(aside > 1000);
}

TEST_CASE("export labels: a glyph shown only in a pattern, a form or an appearance is drawn", "[render][export][A-15]")
{
    const QJsonObject label = loadLabel("export-fonts-unused");
    auto opened = openCorpus("export/fonts-unused.pdf");
    const double scale = 2.0;
    int facesChecked = 0;
    for (const QJsonValue value : label.value(QStringLiteral("faces")).toArray()) {
        const QJsonObject face = value.toObject();
        const int page = face.value(QStringLiteral("pageIndex")).toInt();
        INFO("page " << page << ", " << face.value(QStringLiteral("baseFont")).toString().toStdString());
        const core::RasterImage image = raster(*opened, page, scale, RenderFlags::Annotations | RenderFlags::FormFields);
        const QJsonObject shown = face.value(QStringLiteral("shown")).toObject();
        if (shown.contains(QStringLiteral("pattern"))) {
            CHECK(darkPixels(image, regionOf(image, scale, 48, 530, 228, 610)) > 400);       // the pattern, six cells
            CHECK(darkPixels(image, regionOf(image, scale, 48, 440, 108, 480)) > 80);        // the form
            CHECK(darkPixels(image, regionOf(image, scale, 50, 342, 106, 378)) > 80);        // the appearance
            // THE CONTROL: with annotations off the appearance's glyph goes and the other two stay.
            const core::RasterImage bare = raster(*opened, page, scale, RenderFlags::None);
            CHECK(darkPixels(bare, regionOf(bare, scale, 50, 342, 106, 378)) == 0);
            CHECK(darkPixels(bare, regionOf(bare, scale, 48, 530, 228, 610)) > 400);
        }
        // What the page shows comes back as the label's text, a number glyph as the number it draws.
        QString wanted;
        for (const QString& place : {QStringLiteral("page"), QStringLiteral("form")})
            for (const QJsonValue glyph : shown.value(place).toArray()) wanted += glyph.toObject().value(QStringLiteral("text")).toString();
        const QString text = squeezed(extract(*opened, page).text());
        for (const QString& place : {QStringLiteral("page"), QStringLiteral("form")}) {
            QString run;
            for (const QJsonValue glyph : shown.value(place).toArray()) run += glyph.toObject().value(QStringLiteral("text")).toString();
            INFO("looking for " << run.toStdString() << " in " << text.toStdString());
            CHECK(text.contains(run));
        }
        ++facesChecked;
    }
    CHECK(facesChecked == 5);
}

TEST_CASE("export labels: what PDFium draws of each annotation to be flattened is what the label measured", "[render][export][A-15]")
{
    // The label holds the standard's answer (`onScreen`, `printed`) and the engine's. Where they differ the DIFFERENCE is
    // the fact this case pins: PDFium draws a Square with no appearance from its /C. It does not ask an annotation's /OC
    // either, which the shipped backend's view corrects (guide I-01, `tst_layerannots`).
    const QJsonObject label = loadLabel("export-flatten-annots");
    auto opened = openCorpus("export/flatten-annots.pdf");
    const double scale = 2.0;
    const core::RasterImage bare = raster(*opened, 0, scale, RenderFlags::None);
    const core::RasterImage screen = raster(*opened, 0, scale, RenderFlags::Annotations);
    const core::RasterImage barePrint = raster(*opened, 0, scale, RenderFlags::Printing);
    const core::RasterImage print = raster(*opened, 0, scale, RenderFlags::Annotations | RenderFlags::Printing);
    int checked = 0;
    std::set<std::string> otherwise;
    for (const QJsonValue value : label.value(QStringLiteral("annots")).toArray()) {
        const QJsonObject annot = value.toObject();
        const std::string name = annot.value(QStringLiteral("name")).toString().toStdString();
        if (annot.value(QStringLiteral("page")).toInt() != 0 || !annot.contains(QStringLiteral("engineOnScreen"))) continue;
        INFO(name);
        const QJsonArray rect = annot.value(QStringLiteral("rect")).toArray();
        const Region region = regionOf(screen, scale, rect.at(0).toDouble() - 1, rect.at(1).toDouble() - 1, rect.at(2).toDouble() + 1,
                                       rect.at(3).toDouble() + 1);
        CHECK((differingIn(screen, bare, region) > 0) == annot.value(QStringLiteral("engineOnScreen")).toBool());
        CHECK((differingIn(print, barePrint, region) > 0) == annot.value(QStringLiteral("enginePrinted")).toBool());
        if (annot.value(QStringLiteral("engineOnScreen")) != annot.value(QStringLiteral("onScreen"))) otherwise.insert(name);
        ++checked;
    }
    CHECK(checked == 13);
    CHECK(otherwise == std::set<std::string>{"no-appearance"});
}

TEST_CASE("export labels: the engine reads each Info dictionary as its label does", "[render][export][A-15]")
{
    int checked = 0;
    for (const QString& name : exportLabels()) {
        if (!name.startsWith(QLatin1String("export-meta-"))) continue;
        const QJsonObject label = loadLabel(name.toStdString());
        INFO(name.toStdString());
        auto opened = openCorpus(label.value(QStringLiteral("file")).toString().toStdString());
        const core::Metadata* metadata = opened->backend.metadata(opened->handle);
        REQUIRE(metadata != nullptr);
        const QJsonObject info = label.value(QStringLiteral("info")).toObject();   // null reads as empty: no /Info
        CHECK(metadata->title == info.value(QStringLiteral("title")).toString());
        CHECK(metadata->author == info.value(QStringLiteral("author")).toString());
        CHECK(metadata->subject == info.value(QStringLiteral("subject")).toString());
        CHECK(metadata->keywords == info.value(QStringLiteral("keywords")).toString());
        CHECK(metadata->creator == info.value(QStringLiteral("creator")).toString());
        CHECK(metadata->producer == info.value(QStringLiteral("producer")).toString());
        CHECK(metadata->modificationDate == info.value(QStringLiteral("modificationDate")).toString());
        ++checked;
    }
    CHECK(checked == 8);
}

TEST_CASE("export labels: the report, the invoice and the slides give back every line they were laid out in", "[render][export][A-15]")
{
    int lines = 0;
    for (const char* name : {"report", "invoice", "slides", "transparent-page"}) {
        const QJsonObject label = loadLabel(std::string("export-") + name);
        auto opened = openCorpus(std::string("export/") + name + ".pdf");
        for (const QJsonValue value : label.value(QStringLiteral("pages")).toArray()) {
            const QJsonObject page = value.toObject();
            const int index = page.value(QStringLiteral("index")).toInt();
            const QString text = squeezed(extract(*opened, index).text());
            for (const QJsonValue line : page.value(QStringLiteral("lines")).toArray()) {
                const QString wanted = line.toObject().value(QStringLiteral("text")).toString();
                INFO(name << " page " << index << ": " << wanted.toStdString());
                CHECK(text.contains(squeezed(wanted)));
                ++lines;
            }
        }
    }
    CHECK(lines > 150);
}
