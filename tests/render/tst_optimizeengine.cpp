// tst_optimizeengine -- Stage 8 T7 (`Stage8-SaveExport-Plan.md` §6, D8-14, D8-16): the ENGINE half of an optimized copy.
// Guide cases A-48, A-49's PDFium half, A-50's engine half and A-51's pixels (`Stage8-SaveExport-Testing-Guide.md` §3.4,
// §5.9).
//
// THE ORACLE IS THE SOURCE AS PDFium DRAWS IT. Every corpus file the shipped backend opens is copied through
// `IDocumentBackend::rewriteSource` under each built-in profile, packed, and every page of the copy is drawn against the
// source at 96 dpi -- §3.4's resolution -- and graded on its bars: *Lossless* 0 differing pixels; *Standard* a mean
// difference of at most 3 levels a channel and at most 1 % of pixels more than 32 off, *Smallest* 6 and 3 %; and a page
// that draws no image the copy wrote again, 0, under every profile. The sizes: *Lossless* no larger than Stage 7's Save
// As rewrite of the file, or over it by at most 1 KB; and on a file that holds an image, *Smallest* <= *Standard* <=
// *Lossless* <= the file. Then JBIG2 decoded by the real engine (Stage 2's I-06), and what PDFium reads of the JPEG and
// Group 4 streams we wrote.
//
// WHAT IT DOES NOT COVER (convention 19), each named in the printed result:
//   * At 96 dpi a file of more than 200 pages is drawn at every ninth page (A-24's bound).
//   * Which pages draw an image the copy wrote is the WALKER's answer (`ContentWalker`, its first 256 placements of an
//     image): a page past them is held to the image bars, not to 0.
//   * A real scan: the corpus's images are generated (the guide's §1).

#include <catch2/catch_test_macros.hpp>

#include "core/render/RenderRequest.h"
#include "pdf/DocumentBackendImpl.h"
#include "pdf/cos/XrefRepair.h"
#include "pdf/cos/XrefTable.h"
#include "pdf/cos/filters/Filter.h"
#include "pdf/ops/ContentWalker.h"
#include "pdf/ops/OptimizeOps.h"
#include "pdf/render/FontResolverBridge.h"
#include "pdf/render/PdfiumDocument.h"
#include "platform/win/WinFontResolver.h"

#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <iostream>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <vector>

using namespace rawpage;

namespace {

std::string corpusPath(const std::string& relative) { return std::string(RAWPAGE_CORPUS_DIR) + "/" + relative; }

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
    double mean = 0.0;       // mean absolute difference, levels a channel
    double over32 = 0.0;     // the fraction of pixels with a channel more than 32 off
    long long differing = 0; // pixels with any channel off
};

Difference compare(const core::RasterImage& a, const core::RasterImage& b)
{
    Difference d;
    if (a.width != b.width || a.height != b.height) {
        d.mean = 255;
        d.over32 = 1;
        d.differing = 1;
        return d;
    }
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

} // namespace

// ==========================================================================================
// A-48 -- and it still looks like itself; §3.4's sizes
// ==========================================================================================

TEST_CASE("render.optimize every page of every copy under each profile meets its bar, and the sizes fall in order",
          "[render][optimize][A-48]")
{
    FontScope fonts;
    struct Profile {
        const char* name;
        core::OptimizeOptions options;
        double mean;
        double over;
    };
    const std::vector<Profile> profiles{{"lossless", core::OptimizeOptions::lossless(), 0.0, 0.0},
                                        {"standard", core::OptimizeOptions::standard(), 3.0, 0.01},
                                        {"smallest", core::OptimizeOptions::smallest(), 6.0, 0.03}};
    QTemporaryDir scratch;
    REQUIRE(scratch.isValid());
    int files = 0;
    int copies = 0;
    int renders = 0;
    int withImages = 0;
    std::map<std::string, std::pair<double, std::string>> worst;   // profile -> (mean, where)
    std::vector<std::string> failures;
    std::vector<std::string> refused;
    for (const std::string& relative : candidates()) {
        pdf::DocumentBackendImpl backend;
        auto source = backend.open(QString::fromStdString(corpusPath(relative)), nullptr);
        if (!source) {
            refused.push_back(relative + " (does not open)");
            continue;
        }
        auto snapshot = backend.rewriteSource(source.value());
        if (!snapshot) {
            refused.push_back(relative + " (" + QString(snapshot.error().messageKey).toStdString() + ")");
            continue;
        }
        ++files;
        const int count = backend.pages(source.value())->count();
        std::vector<int> drawnPages;
        for (int page = 0; page < count; ++page)
            if (count <= 200 || page % 9 == 0) drawnPages.push_back(page);
        std::map<int, core::RasterImage> original;
        for (const int page : drawnPages) {
            original[page] = draw(backend, source.value(), page, 96.0 / 72.0);
            ++renders;
        }
        // Which pages draw which images, by the walker over the source.
        std::map<long long, std::set<int>> imagePages;
        bool holdsImage = false;
        {
            const std::string bytes = bytesOfFile(QString::fromStdString(corpusPath(relative)));
            if (auto opened = pdf::cos::openWithRepair(bytes)) {
                if (auto use = pdf::ops::ContentWalker::document(opened.value().table)) {
                    for (const auto& [key, image] : use.value().images) {
                        if (!key.place.empty()) continue;
                        holdsImage = true;
                        for (const pdf::ops::ImagePlacement& p : image.placements) imagePages[key.object].insert(p.page);
                    }
                }
            }
        }
        // Stage 7's Save As rewrite of the same file, for Lossless's bar.
        const QString plainPath = scratch.filePath(QStringLiteral("plain-%1.pdf").arg(files));
        auto plain = snapshot.value()->write(core::RewriteOptions{}, plainPath, {});
        REQUIRE(plain);
        const qint64 plainSize = QFileInfo(plainPath).size();
        QFile::remove(plainPath);
        std::map<std::string, qint64> sizes;
        for (const Profile& profile : profiles) {
            core::RewriteOptions options{true, false, false, 0};
            options.optimize = profile.options;
            const QString path = scratch.filePath(QStringLiteral("copy-%1-%2.pdf").arg(files).arg(QLatin1String(profile.name)));
            auto written = snapshot.value()->write(options, path, {});
            if (!written) {
                failures.push_back(relative + " " + profile.name + ": refused " + QString(written.error().messageKey).toStdString());
                continue;
            }
            ++copies;
            sizes[profile.name] = QFileInfo(path).size();
            std::set<int> touched;   // pages that draw an image this copy wrote again
            bool anyWritten = false;
            for (const core::RewriteEntry& entry : written.value().entries) {
                if (entry.key != QStringLiteral("optimize.imageWritten")) continue;
                anyWritten = true;
                const auto pages = imagePages.find(entry.object);
                if (pages != imagePages.end()) touched.insert(pages->second.begin(), pages->second.end());
            }
            if (std::string(profile.name) == "lossless" && plainSize + 1024 < sizes[profile.name])
                failures.push_back(relative + " lossless: " + std::to_string(sizes[profile.name]) + " bytes against Save As's " + std::to_string(plainSize));
            pdf::DocumentBackendImpl copyBackend;
            auto copy = copyBackend.open(path, nullptr);
            if (!copy || copyBackend.pages(copy.value())->count() != count) {
                failures.push_back(relative + " " + profile.name + ": the copy does not open as the source");
                continue;
            }
            for (const int page : drawnPages) {
                const core::RasterImage again = draw(copyBackend, copy.value(), page, 96.0 / 72.0);
                ++renders;
                const Difference d = compare(original[page], again);
                const bool imaged = anyWritten && (touched.count(page) != 0 || imagePages.empty());
                const std::string where = relative + " page " + std::to_string(page + 1);
                if (d.mean > worst[profile.name].first) worst[profile.name] = {d.mean, where + " (" + std::to_string(d.over32 * 100) + " % over 32)"};
                const bool lossless = std::string(profile.name) == "lossless";
                if ((lossless || !imaged) && d.differing != 0) {
                    std::ostringstream out;
                    out << where << " " << profile.name << ": " << d.differing << " pixels differ, mean " << d.mean;
                    failures.push_back(out.str());
                } else if (d.mean > profile.mean || d.over32 > profile.over) {
                    std::ostringstream out;
                    out << where << " " << profile.name << ": mean " << d.mean << ", " << d.over32 * 100 << " % over 32";
                    failures.push_back(out.str());
                }
            }
            QFile::remove(path);
        }
        const qint64 sourceSize = QFileInfo(QString::fromStdString(corpusPath(relative))).size();
        if (holdsImage && sizes.size() == 3) {
            ++withImages;
            if (!(sizes["smallest"] <= sizes["standard"] && sizes["standard"] <= sizes["lossless"] && sizes["lossless"] <= sourceSize))
                failures.push_back(relative + ": sizes out of order -- smallest " + std::to_string(sizes["smallest"]) + ", standard "
                                   + std::to_string(sizes["standard"]) + ", lossless " + std::to_string(sizes["lossless"]) + ", source "
                                   + std::to_string(sourceSize));
        }
    }
    std::cout << "render.optimize: " << files << " files (" << withImages << " holding images), " << copies << " copies, " << renders
              << " renders at 96 dpi, " << failures.size() << " failures; worst page per profile:";
    for (const auto& [name, at] : worst) std::cout << " " << name << " mean " << at.first << " at " << at.second << ";";
    std::cout << " not copied:";
    for (const std::string& n : refused) std::cout << " " << n;
    std::cout << "\n";
    for (const std::string& f : failures) UNSCOPED_INFO(f);
    CHECK(failures.empty());
    CHECK(files > 140);
}

// ==========================================================================================
// A-50 -- JBIG2 decoded by the engine (Stage 2's I-06)
// ==========================================================================================

TEST_CASE("render.optimize JBIG2 is decoded by the engine to its twin's pixels, and a copy draws as its source", "[render][optimize][A-50]")
{
    FontScope fonts;
    const std::string bytes = bytesOfFile(QString::fromStdString(corpusPath("export/image-jbig2.pdf")));
    auto opened = pdf::cos::openWithRepair(bytes);
    REQUIRE(opened);
    // The engine's pixels of each, against the Group 4 twin's samples as Stage 2's decoder reads them.
    auto twinObject = opened.value().table.fetch(6);
    REQUIRE(twinObject);
    auto twin = pdf::cos::decodeStream(twinObject.value().object, opened.value().table.sourceOf(6));
    REQUIRE(twin);
    for (const long long number : {4LL, 5LL, 6LL}) {
        INFO("object " << number);
        auto pixels = pdf::render::PdfiumDocument::imagePixels(pdf::ops::OptimizeOps::onePagePdf(opened.value().table, number));
        REQUIRE(pixels);
        REQUIRE(pixels.value().width == 400);
        REQUIRE(pixels.value().height == 300);
        long long differ = 0;
        for (int y = 0; y < 300; ++y)
            for (int x = 0; x < 400; ++x) {
                const bool white = ((twin.value()[static_cast<std::size_t>(y * 50 + x / 8)] >> (7 - x % 8)) & 1u) != 0;
                if ((pixels.value().grey[static_cast<std::size_t>(y * 400 + x)] >= 128) != white) ++differ;
            }
        CHECK(differ == 0);
    }
    // Through the shipped backend: the MMR one written in Group 4, the arithmetic one kept, and every page as it was.
    pdf::DocumentBackendImpl backend;
    auto source = backend.open(QString::fromStdString(corpusPath("export/image-jbig2.pdf")), nullptr);
    REQUIRE(source);
    auto snapshot = backend.rewriteSource(source.value());
    REQUIRE(snapshot);
    QTemporaryDir scratch;
    const QString path = scratch.filePath(QStringLiteral("jbig2.pdf"));
    core::RewriteOptions options;
    options.optimize = core::OptimizeOptions::standard();
    auto written = snapshot.value()->write(options, path, {});
    REQUIRE(written);
    std::map<long long, QString> said;
    for (const core::RewriteEntry& e : written.value().entries)
        if (e.key.startsWith(QStringLiteral("optimize.image"))) said[e.object] = e.key;
    CHECK(said[4] == QStringLiteral("optimize.imageWritten"));
    CHECK(said[5] == QStringLiteral("optimize.imageKept"));
    pdf::DocumentBackendImpl copyBackend;
    auto copy = copyBackend.open(path, nullptr);
    REQUIRE(copy);
    for (int page = 0; page < 3; ++page) {
        INFO("page " << page + 1);
        for (const double scale : {1.0, 2.0}) CHECK(compare(draw(backend, source.value(), page, scale), draw(copyBackend, copy.value(), page, scale)).differing == 0);
    }
}

// ==========================================================================================
// A-49 -- what PDFium reads of the streams our encoders wrote
// ==========================================================================================

TEST_CASE("render.optimize PDFium decodes every JPEG and Group 4 image the optimizer wrote as our own decoders do",
          "[render][optimize][A-49]")
{
    pdf::DocumentBackendImpl backend;
    auto source = backend.open(QString::fromStdString(corpusPath("export/images-every-kind.pdf")), nullptr);
    REQUIRE(source);
    auto snapshot = backend.rewriteSource(source.value());
    REQUIRE(snapshot);
    QTemporaryDir scratch;
    int jpegs = 0;
    int faxes = 0;
    for (const core::OptimizeOptions& profile : {core::OptimizeOptions::standard(), core::OptimizeOptions::smallest()}) {
        const QString path = scratch.filePath(QStringLiteral("written-%1.pdf").arg(jpegs + faxes));
        core::RewriteOptions options;
        options.optimize = profile;
        auto written = snapshot.value()->write(options, path, {});
        REQUIRE(written);
        const std::string bytes = bytesOfFile(path);
        auto opened = pdf::cos::openWithRepair(bytes);
        REQUIRE(opened);
        pdf::cos::XrefTable& table = opened.value().table;
        for (const core::RewriteEntry& entry : written.value().entries) {
            if (entry.key != QStringLiteral("optimize.imageWritten")) continue;
            const bool jpeg = entry.context.startsWith(QStringLiteral("DCT"));
            const bool fax = entry.context.startsWith(QStringLiteral("CCITTFax"));
            if (!jpeg && !fax) continue;
            auto image = table.fetch(entry.object);
            REQUIRE(image);
            const pdf::cos::CosObject& dict = image.value().object;
            if (dict.get("ImageMask").booleanValue() || dict.has("SMask")) continue;   // the engine's grey would be the mask's
            INFO("object " << entry.object << " " << entry.context.toStdString());
            auto ours = pdf::cos::decodeStream(dict, table.sourceOf(entry.object));
            REQUIRE(ours);
            auto theirs = pdf::render::PdfiumDocument::imagePixels(pdf::ops::OptimizeOps::onePagePdf(table, entry.object));
            REQUIRE(theirs);
            const int width = static_cast<int>(dict.get("Width").integerValue());
            const int height = static_cast<int>(dict.get("Height").integerValue());
            REQUIRE(theirs.value().width == width);
            REQUIRE(theirs.value().height == height);
            const std::string space = dict.get("ColorSpace").isName() ? dict.get("ColorSpace").text() : std::string();
            if (fax) {
                long long differ = 0;
                const int stride = (width + 7) / 8;
                for (int y = 0; y < height; ++y)
                    for (int x = 0; x < width; ++x) {
                        const bool one = ((ours.value()[static_cast<std::size_t>(y * stride + x / 8)] >> (7 - x % 8)) & 1u) != 0;
                        if ((theirs.value().grey[static_cast<std::size_t>(y * width + x)] >= 128) != one) ++differ;
                    }
                CHECK(differ == 0);
                ++faxes;
            } else if (space == "DeviceGray") {
                // The same JPEG through two decoders: at most a level or two apart.
                int worst = 0;
                for (std::size_t i = 0; i < theirs.value().grey.size(); ++i)
                    worst = std::max(worst, std::abs(static_cast<int>(theirs.value().grey[i]) - static_cast<int>(ours.value()[i])));
                CHECK(worst <= 2);
                ++jpegs;
            } else {
                // Colour: decoded, at its size -- the samples are compared through the copy's pages (A-48).
                ++jpegs;
            }
        }
    }
    std::cout << "render.optimize: " << jpegs << " JPEG and " << faxes << " Group 4 images we wrote, decoded by PDFium\n";
    CHECK(jpegs > 0);
    CHECK(faxes > 0);
}

// ==========================================================================================
// A-51 -- what a box discards that draws nothing: every page as it was
// ==========================================================================================

TEST_CASE("render.optimize a discard that names nothing drawn leaves every page of dead-weight as it was", "[render][optimize][A-51]")
{
    FontScope fonts;
    pdf::DocumentBackendImpl backend;
    auto source = backend.open(QString::fromStdString(corpusPath("export/dead-weight.pdf")), nullptr);
    REQUIRE(source);
    auto snapshot = backend.rewriteSource(source.value());
    REQUIRE(snapshot);
    QTemporaryDir scratch;
    const int count = backend.pages(source.value())->count();
    const std::vector<std::pair<const char*, unsigned>> boxes{
        {"scripts", core::DiscardScripts}, {"thumbnails", core::DiscardThumbnails}, {"alternateImages", core::DiscardAlternateImages},
        {"bookmarks", core::DiscardBookmarks}, {"metadata", core::DiscardMetadata}, {"attachments", core::DiscardAttachments},
        {"privateData", core::DiscardPrivateData}, {"structureTree", core::DiscardStructureTree}};
    for (const auto& [name, flag] : boxes) {
        INFO(name);
        core::RewriteOptions options;
        options.optimize.discard = flag;
        options.optimize.flateWasteful = true;
        options.optimize.balancePageTree = true;
        const QString path = scratch.filePath(QStringLiteral("%1.pdf").arg(QLatin1String(name)));
        REQUIRE(snapshot.value()->write(options, path, {}));
        pdf::DocumentBackendImpl copyBackend;
        auto copy = copyBackend.open(path, nullptr);
        REQUIRE(copy);
        REQUIRE(copyBackend.pages(copy.value())->count() == count);
        for (int page = 0; page < count; ++page)
            for (const double scale : {1.0, 2.0})
                CHECK(compare(draw(backend, source.value(), page, scale), draw(copyBackend, copy.value(), page, scale)).differing == 0);
    }
}
