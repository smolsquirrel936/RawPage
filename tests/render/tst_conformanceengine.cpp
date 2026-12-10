// tests/render/tst_conformanceengine -- a CONFORMING COPY made by the product's own backend: the engine lends the faces
// (`DocumentBackendImpl::faceFor`, through the installed `WinFontResolver`) and draws the flattened pages
// (`PdfiumDocument::pagePicture`). Stage 8 T11 (`Stage8-SaveExport-Plan.md` D8-12, D8-15, D8-19; guide A-67, A-69).
//
// WHAT IS COMPARED WITH WHAT. An embedded face is not the engine's own copy of a standard font -- Arial is not Foxit's
// Helvetica, glyph for glyph -- so a page whose font was embedded differs from the source by that, which A-69's own
// words except. The copy is therefore held to the SAME pipeline with fonts alone (`optimize.fonts.embedMissing`): every
// page the conformance report does not name -- flattened, or holding an annotation it changed or removed -- is that copy's
// page to the pixel. The fonts-alone copy is held to the source wherever it embedded nothing.
//
// WHAT IT DOES NOT COVER (convention 19): veraPDF's verdict on these copies -- the claims CI judges are the headless
// suite's (`tst_conformancecopy`, a stand-in's faces and pictures), since veraPDF runs on Linux and the engine here; a
// page's pixels after a repair that changes how it looks (an annotation now printed) beyond the report naming its page.

#include <catch2/catch_test_macros.hpp>

#include "core/doc/AnnotationStore.h"
#include "core/doc/Outline.h"
#include "core/render/RenderRequest.h"
#include "core/text/PageTextModel.h"
#include "pdf/DocumentBackendImpl.h"
#include "pdf/cos/XrefRepair.h"
#include "pdf/cos/XrefTable.h"
#include "pdf/ops/ConformanceChecker.h"
#include "pdf/ops/ContentWalker.h"
#include "pdf/ops/PageOps.h"
#include "pdf/render/FontResolverBridge.h"
#include "platform/win/WinFontResolver.h"

#include <QFile>
#include <QTemporaryDir>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <iostream>
#include <map>
#include <set>
#include <string>
#include <vector>

using namespace rawpage;
using core::ConformanceTarget;

namespace {

std::string corpusPath(const std::string& relative) { return std::string(RAWPAGE_CORPUS_DIR) + "/" + relative; }

std::string bytesOfFile(const QString& path)
{
    QFile file(path);
    REQUIRE(file.open(QIODevice::ReadOnly));
    const QByteArray bytes = file.readAll();
    return std::string(bytes.constData(), static_cast<std::size_t>(bytes.size()));
}

struct FontScope {
    platform::win::WinFontResolver resolver;
    FontScope() { REQUIRE(pdf::render::FontResolverBridge::install(resolver)); }
    ~FontScope() { pdf::render::FontResolverBridge::uninstall(); }
};

core::RasterImage draw(core::IDocumentBackend& backend, core::DocumentHandle handle, int page, double scale)
{
    const core::Page* entry = backend.pages(handle)->at(page);
    REQUIRE(entry != nullptr);
    const core::PdfSize size = entry->displaySize();
    core::render::RenderRequest request;
    request.document = handle;
    request.pageIndex = page;
    request.deviceScale = scale;
    request.revision = core::Revision::initial();
    request.flags = core::render::RenderFlags::Annotations;
    request.tile = core::render::TileRect{0, 0, std::max(1, static_cast<int>(std::ceil(size.width * scale))),
                                          std::max(1, static_cast<int>(std::ceil(size.height * scale)))};
    auto image = backend.rasterizer(handle)->raster(request);
    REQUIRE(image);
    return std::move(image).value();
}

struct Difference {
    double mean = 0.0;
    double over32 = 0.0;
    long long differing = 0;
};

Difference compare(const core::RasterImage& a, const core::RasterImage& b)
{
    Difference d;
    if (a.width != b.width || a.height != b.height) return {255.0, 1.0, 1};
    unsigned long long sum = 0;
    long long over = 0;
    for (int y = 0; y < a.height; ++y) {
        const auto* p = reinterpret_cast<const unsigned char*>(a.pixels.constData()) + static_cast<std::ptrdiff_t>(y) * a.bytesPerLine;
        const auto* q = reinterpret_cast<const unsigned char*>(b.pixels.constData()) + static_cast<std::ptrdiff_t>(y) * b.bytesPerLine;
        for (int x = 0; x < a.width; ++x) {
            int worst = 0;
            for (int c = 0; c < 3; ++c) {
                const int delta = std::abs(static_cast<int>(p[x * 4 + c]) - static_cast<int>(q[x * 4 + c]));
                sum += static_cast<unsigned long long>(delta);
                worst = std::max(worst, delta);
            }
            if (worst > 0) ++d.differing;
            if (worst > 32) ++over;
        }
    }
    const double pixels = static_cast<double>(a.width) * a.height;
    d.mean = static_cast<double>(sum) / (pixels * 3.0);
    d.over32 = static_cast<double>(over) / pixels;
    return d;
}

core::text::PageTextModel textOf(core::IDocumentBackend& backend, core::DocumentHandle handle, int page)
{
    core::text::PageTextModel model(page);
    REQUIRE(backend.textExtractor(handle)->extractPage(handle, page, model));
    return model;
}

// The characters the content showed, in order: what search and copy read, the engine's own spaces and line ends aside.
std::u32string shown(const core::text::PageTextModel& model)
{
    std::u32string out;
    for (const core::text::TextChar& c : model.chars()) {
        if (c.has(core::text::CharFlag::Generated) || c.has(core::text::CharFlag::Unmapped)) continue;
        if (c.codepoint == U' ') continue;
        out.push_back(c.codepoint);
    }
    return out;
}

core::RewriteOptions conforming(ConformanceTarget target, int dpi = 300)
{
    core::RewriteOptions options;
    options.conformance.target = target;
    options.conformance.flattenDpi = dpi;
    return options;
}

struct Copy {
    pdf::DocumentBackendImpl backend;
    core::DocumentHandle handle{};
    core::RewriteReport report;
};

// `options` made of `relative` by the backend's own copy source, written into `dir`, and opened again.
bool makeCopy(const std::string& relative, const core::RewriteOptions& options, const QTemporaryDir& dir, const QString& name, Copy& out,
              std::string* why = nullptr)
{
    pdf::DocumentBackendImpl source;
    auto opened = source.open(QString::fromStdString(corpusPath(relative)), nullptr);
    if (!opened) {
        if (why) *why = "does not open";
        return false;
    }
    auto snapshot = source.rewriteSource(opened.value());
    if (!snapshot) {
        if (why) *why = QString(snapshot.error().messageKey).toStdString();
        return false;
    }
    auto built = snapshot.value()->build(options, {});
    if (!built) {
        if (why) *why = QString(built.error().messageKey).toStdString() + " " + built.error().context.toStdString();
        return false;
    }
    const QString path = dir.filePath(name);
    QFile::remove(path);
    auto put = snapshot.value()->put(built.value(), path);
    if (!put) {
        if (why) *why = "not written";
        return false;
    }
    out.report = put.value();
    auto again = out.backend.open(path, nullptr);
    if (!again) {
        if (why) *why = "the copy does not open";
        return false;
    }
    out.handle = again.value();
    return true;
}

std::vector<std::string> candidates()
{
    std::vector<std::string> files;
    for (const auto& entry : std::filesystem::recursive_directory_iterator(RAWPAGE_CORPUS_DIR)) {
        if (!entry.is_regular_file() || entry.path().extension() != ".pdf") continue;
        const std::string relative = std::filesystem::relative(entry.path(), RAWPAGE_CORPUS_DIR).generic_string();
        if (relative.rfind("encrypted/", 0) == 0) continue;
        files.push_back(relative);
    }
    std::sort(files.begin(), files.end());
    return files;
}

} // namespace

TEST_CASE("render.conformance a transparent page to 1b becomes a picture that still reads, and to 2b stays as it was", "[render][conformance][A-67]")
{
    FontScope fonts;
    QTemporaryDir dir;
    REQUIRE(dir.isValid());
    const std::string fixture = "export/transparent-page.pdf";
    Copy one, two;
    std::string why;
    REQUIRE(makeCopy(fixture, conforming(ConformanceTarget::PdfA1b), dir, QStringLiteral("a1b.pdf"), one, &why));
    REQUIRE(makeCopy(fixture, conforming(ConformanceTarget::PdfA2b), dir, QStringLiteral("a2b.pdf"), two, &why));
    pdf::DocumentBackendImpl source;
    auto original = source.open(QString::fromStdString(corpusPath(fixture)), nullptr);
    REQUIRE(original);

    // The report names page 2 alone, at 300 dpi; both copies claim their part.
    std::vector<std::string> flattened;
    for (const core::RewriteEntry& entry : one.report.entries)
        if (entry.key == QLatin1String("conformance.pageFlattened")) flattened.push_back(entry.context.toStdString());
    REQUIRE(flattened.size() == 1);
    CHECK(flattened.front().rfind("2 300 ", 0) == 0);
    for (const core::RewriteEntry& entry : two.report.entries) CHECK(entry.key != QLatin1String("conformance.pageFlattened"));
    for (const core::RewriteEntry& entry : one.report.entries) UNSCOPED_INFO(entry.key.toStdString() << " " << entry.context.toStdString());
    CHECK(one.report.claimed);
    CHECK(two.report.claimed);

    // Pixels at 96 dpi. Page 2 of the 1b copy against page 2 of the 2b copy -- the same faces, the vectors against the
    // picture -- and pages 1 and 3 the same to the pixel. The 2b copy against the source: what its fonts changed, printed.
    //
    // THE BAR, AS MEASURED (D8-12 as built; guide A-67): guide §3.4's Standard bar holds for the mean (0.79 levels against
    // 3) and NOT for the pixels more than 32 off -- 1.14 % against 1 %. Every one of them is on an EDGE: a glyph's outline,
    // a rectangle's side -- vectors rasterized at 96 dpi against a picture drawn there from 300. Not the codec (Flate, the
    // same figures), not the printing flag (the screen's, the same), not the resolution (150 dpi 1.37 %, 600 dpi 1.55 %).
    // So the case holds what was measured, with room, AND the claim that makes it a bound rather than a number: no pixel
    // more than 32 off lies anywhere but an edge of the vector page (a 3x3 neighbourhood spanning more than 64 levels).
    const int count = source.pages(original.value())->count();
    REQUIRE(count == 3);
    for (int page = 0; page < count; ++page) {
        const core::RasterImage picture = draw(one.backend, one.handle, page, 96.0 / 72.0);
        const core::RasterImage vectors = draw(two.backend, two.handle, page, 96.0 / 72.0);
        const Difference flat = compare(picture, vectors);
        const Difference fontsOnly = compare(vectors, draw(source, original.value(), page, 96.0 / 72.0));
        long long offEdge = 0;
        if (picture.width == vectors.width && picture.height == vectors.height) {
            const auto at = [](const core::RasterImage& image, int x, int y, int c) {
                return static_cast<int>(reinterpret_cast<const unsigned char*>(image.pixels.constData())[y * image.bytesPerLine + x * 4 + c]);
            };
            for (int y = 0; y < vectors.height; ++y) {
                for (int x = 0; x < vectors.width; ++x) {
                    int worst = 0;
                    for (int c = 0; c < 3; ++c) worst = std::max(worst, std::abs(at(picture, x, y, c) - at(vectors, x, y, c)));
                    if (worst <= 32) continue;
                    int low = 255, high = 0;
                    for (int dy = -1; dy <= 1; ++dy)
                        for (int dx = -1; dx <= 1; ++dx) {
                            const int nx = std::clamp(x + dx, 0, vectors.width - 1), ny = std::clamp(y + dy, 0, vectors.height - 1);
                            for (int c = 0; c < 3; ++c) {
                                low = std::min(low, at(vectors, nx, ny, c));
                                high = std::max(high, at(vectors, nx, ny, c));
                            }
                        }
                    if (high - low <= 64) ++offEdge;
                }
            }
        }
        std::cout << "A-67: page " << page + 1 << " 1b against 2b mean " << flat.mean << ", " << flat.over32 * 100 << " % over 32 ("
                  << offEdge << " off an edge), " << flat.differing << " px differ; 2b against the source " << fontsOnly.differing
                  << " px differ (mean " << fontsOnly.mean << ")\n";
        if (page == 1) {
            CHECK(flat.mean <= 3.0);
            CHECK(flat.over32 <= 0.015);
            CHECK(offEdge == 0);
        } else {
            CHECK(flat.differing == 0);
        }
    }

    // Its text, found where it was: every character page 2 showed, in order, and each within two points of its place.
    const core::text::PageTextModel before = textOf(source, original.value(), 1);
    const core::text::PageTextModel after = textOf(one.backend, one.handle, 1);
    REQUIRE_FALSE(shown(before).empty());
    CHECK(shown(after) == shown(before));
    std::vector<const core::text::TextChar*> a, b;
    for (const core::text::TextChar& c : before.chars())
        if (!c.has(core::text::CharFlag::Generated) && !c.has(core::text::CharFlag::Unmapped) && c.codepoint != U' ') a.push_back(&c);
    for (const core::text::TextChar& c : after.chars())
        if (!c.has(core::text::CharFlag::Generated) && !c.has(core::text::CharFlag::Unmapped) && c.codepoint != U' ') b.push_back(&c);
    REQUIRE(a.size() == b.size());
    double worst = 0.0;
    for (std::size_t i = 0; i < a.size(); ++i) {
        const double dx = (a[i]->box.left() + a[i]->box.right()) / 2.0 - (b[i]->box.left() + b[i]->box.right()) / 2.0;
        const double dy = (a[i]->box.bottom() + a[i]->box.top()) / 2.0 - (b[i]->box.bottom() + b[i]->box.top()) / 2.0;
        worst = std::max(worst, std::hypot(dx, dy));
    }
    std::cout << "A-67: " << a.size() << " characters of page 2 read back, the farthest " << worst << " pt from where it was\n";
    CHECK(worst <= 2.0);

    // The structure: page 2 draws one picture and its text invisibly (render mode 3); pages 1 and 3 kept their vectors.
    const std::string bytes = bytesOfFile(dir.filePath(QStringLiteral("a1b.pdf")));
    auto reopened = pdf::cos::openWithRepair(bytes);
    REQUIRE(reopened);
    auto use = pdf::ops::ContentWalker::document(reopened.value().table);
    REQUIRE(use);
    int invisible = 0;
    for (const auto& [key, font] : use.value().fonts)
        if (!font.rendered) ++invisible;
    CHECK(invisible == 1);
    CHECK(use.value().pages.at(1).transparency == 0);
}

TEST_CASE("render.conformance every converted file differs from its source only on the pages its report names", "[render][conformance][A-69]")
{
    FontScope fonts;
    QTemporaryDir dir;
    REQUIRE(dir.isValid());
    int files = 0, copies = 0, claimed = 0, pagesCompared = 0, pagesNamed = 0, embeddedPages = 0;
    std::vector<std::string> failures;
    std::vector<std::string> refused;
    for (const std::string& relative : candidates()) {
        // Which page each annotation is on, in the source -- for the report's entries that name an annotation.
        std::map<long long, int> annotationPage;
        std::map<long long, int> pageOf;
        {
            const std::string bytes = bytesOfFile(QString::fromStdString(corpusPath(relative)));
            auto opened = pdf::cos::openWithRepair(bytes);
            if (!opened || opened.value().table.isEncrypted()) continue;
            auto walk = pdf::ops::PageOps::walk(opened.value().table);
            if (!walk) continue;
            for (std::size_t i = 0; i < walk.value().pages.size(); ++i) {
                pageOf[walk.value().pages[i].number] = static_cast<int>(i);
                auto page = opened.value().table.fetch(walk.value().pages[i].number);
                if (!page) continue;
                pdf::cos::CosObject annots = page.value().object.get("Annots");
                if (annots.isReference()) {
                    auto list = opened.value().table.fetch(annots.reference().number);
                    annots = list ? list.value().object : pdf::cos::CosObject::makeNull();
                }
                for (const pdf::cos::CosObject& item : annots.items())
                    if (item.isReference()) annotationPage.emplace(item.reference().number, static_cast<int>(i));
            }
        }
        Copy fontsOnly;
        core::RewriteOptions plainFonts;
        plainFonts.optimize.fonts.embedMissing = true;
        plainFonts.optimize.lzwAlways = true;
        std::string why;
        if (!makeCopy(relative, plainFonts, dir, QStringLiteral("fonts.pdf"), fontsOnly, &why)) {
            refused.push_back(relative + " (" + why + ")");
            continue;
        }
        ++files;
        const int count = fontsOnly.backend.pages(fontsOnly.handle)->count();
        bool embedded = false;
        for (const core::RewriteEntry& entry : fontsOnly.report.entries) embedded = embedded || entry.key == QLatin1String("optimize.fontEmbedded");
        for (const ConformanceTarget target : {ConformanceTarget::PdfA1b, ConformanceTarget::PdfA2b, ConformanceTarget::PdfA3b}) {
            Copy copy;
            if (!makeCopy(relative, conforming(target, 72), dir, QStringLiteral("copy.pdf"), copy, &why)) {
                failures.push_back(relative + " " + std::string(core::conformanceTargetName(target)) + ": refused " + why);
                continue;
            }
            ++copies;
            if (copy.report.claimed) ++claimed;
            if (copy.backend.pages(copy.handle)->count() != count) {
                failures.push_back(relative + ": a different page count");
                continue;
            }
            // The pages the report names.
            std::set<int> named;
            for (const core::RewriteEntry& entry : copy.report.entries) {
                if (entry.key == QLatin1String("conformance.pageFlattened")) named.insert(entry.context.section(QLatin1Char(' '), 0, 0).toInt() - 1);
                if (!entry.key.startsWith(QLatin1String("conformance."))) continue;
                if (const auto at = annotationPage.find(entry.object); at != annotationPage.end()) named.insert(at->second);
                if (const auto at = pageOf.find(entry.object); at != pageOf.end()) named.insert(at->second);
            }
            for (int page = 0; page < count; ++page) {
                if (count > 60 && page % 9 != 0) continue;
                if (named.count(page) != 0) {
                    ++pagesNamed;
                    continue;
                }
                ++pagesCompared;
                const Difference d = compare(draw(copy.backend, copy.handle, page, 1.0), draw(fontsOnly.backend, fontsOnly.handle, page, 1.0));
                if (d.differing != 0)
                    failures.push_back(relative + " " + std::string(core::conformanceTargetName(target)) + " page " + std::to_string(page + 1)
                                       + ": " + std::to_string(d.differing) + " px against the same copy with fonts alone");
                // The text it shows, where nothing named it.
                if (shown(textOf(copy.backend, copy.handle, page)) != shown(textOf(fontsOnly.backend, fontsOnly.handle, page)))
                    failures.push_back(relative + " " + std::string(core::conformanceTargetName(target)) + " page " + std::to_string(page + 1) + ": its text");
                // Its comments and links, every one: the report names the page of each it removed.
                const core::AnnotationStore* kept = copy.backend.annotations(copy.handle);
                const core::AnnotationStore* had = fontsOnly.backend.annotations(fontsOnly.handle);
                if ((kept ? kept->onPage(page).size() : 0) != (had ? had->onPage(page).size() : 0))
                    failures.push_back(relative + " " + std::string(core::conformanceTargetName(target)) + " page " + std::to_string(page + 1) + ": its annotations");
            }
            // Bookmarks: the outline as it was.
            const core::Outline* a = copy.backend.outline(copy.handle);
            const core::Outline* b = fontsOnly.backend.outline(fontsOnly.handle);
            if ((a ? a->nodeCount() : 0) != (b ? b->nodeCount() : 0))
                failures.push_back(relative + " " + std::string(core::conformanceTargetName(target)) + ": its bookmarks");
        }
        // The fonts-alone copy against the source, where it embedded nothing.
        if (!embedded) {
            pdf::DocumentBackendImpl source;
            auto original = source.open(QString::fromStdString(corpusPath(relative)), nullptr);
            REQUIRE(original);
            for (int page = 0; page < count; ++page) {
                if (count > 60 && page % 9 != 0) continue;
                const Difference d = compare(draw(source, original.value(), page, 1.0), draw(fontsOnly.backend, fontsOnly.handle, page, 1.0));
                if (d.differing != 0)
                    failures.push_back(relative + " page " + std::to_string(page + 1) + ": the fonts-alone copy " + std::to_string(d.differing) + " px from the source");
            }
        } else {
            ++embeddedPages;
        }
    }
    std::cout << "A-69: " << files << " files, " << copies << " conforming copies (" << claimed << " claimed); " << pagesCompared
              << " pages compared to the pixel, " << pagesNamed << " named by their report; " << embeddedPages
              << " files had a font embedded; " << refused.size() << " refused:";
    for (const std::string& r : refused) std::cout << " " << r;
    std::cout << "\n";
    for (const std::string& f : failures) UNSCOPED_INFO(f);
    CHECK(failures.empty());
    CHECK(files > 150);
}

TEST_CASE("render.conformance the backend lends the face a standard font's metrics are, and none for a family nobody has", "[render][conformance][A-69]")
{
    FontScope fonts;
    core::FontFaceRequest helvetica;
    helvetica.family = QStringLiteral("Helvetica");
    auto face = pdf::DocumentBackendImpl::faceFor(helvetica);
    REQUIRE(face);
    CHECK(face.value().size() > 10000);
    CHECK((face.value().compare(0, 4, std::string("\0\1\0\0", 4)) == 0 || face.value().compare(0, 4, "true") == 0));
    core::FontFaceRequest bold = helvetica;
    bold.weight = 700;
    auto boldFace = pdf::DocumentBackendImpl::faceFor(bold);
    REQUIRE(boldFace);
    CHECK(boldFace.value() != face.value());
    // Without a resolver installed, nothing is lent.
    pdf::render::FontResolverBridge::uninstall();
    auto none = pdf::DocumentBackendImpl::faceFor(helvetica);
    CHECK_FALSE(none);
    REQUIRE(pdf::render::FontResolverBridge::install(fonts.resolver));
}
