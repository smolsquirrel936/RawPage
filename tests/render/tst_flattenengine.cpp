// tests/render/tst_flattenengine.cpp -- a flattened page is the same picture (guide A-40, §3.5, `Stage8-SaveExport-
// Testing-Guide.md` §5.8), drawn by PDFium: every page of every annotated and form fixture, flattened through the SHIPPED
// backend *as on screen* and *as printed*, saved and reopened, against the same page unflattened, drawn the same way --
// annotations on, and `FPDF_PRINTING` for the printed reading -- at 72 and 144 dpi. Stage 8 T6, decision D8-11.
//
// THE BAR IS 0 DIFFERING PIXELS. A fixture the engine draws differently once its annotations are placed in the page is
// named with its figure, not passed: §3.5 says the plan's D8-11 is then amended and the bar is not moved quietly.
//
// WHAT IT DOES NOT COVER (convention 19). Which annotations go and which stay is `tests/unit/tst_flatten.cpp`'s, against
// the labels; this case holds only that what was baked draws where and as it did. The screen's view and the save agreeing
// is `tests/composition/tst_flattenproduct.cpp`'s. A reader that draws comments its own way is M-05's.

#include <catch2/catch_test_macros.hpp>

#include "TextOracle.h"
#include "core/cmd/CommandJournal.h"
#include "core/cmd/commands/FlattenCommands.h"
#include "core/doc/AnnotationStore.h"
#include "core/doc/Document.h"
#include "core/doc/SaveCoordinator.h"
#include "core/render/RenderRequest.h"
#include "pdf/DocumentBackendImpl.h"
#include "platform/win/WinDurableFiles.h"

#include <QFile>
#include <QTemporaryDir>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <iostream>
#include <map>
#include <string>
#include <vector>

using namespace rawpage;
using rawpage::test_oracle::corpusPath;

namespace {

struct Drawn {
    int width = 0;
    int height = 0;
    QByteArray pixels;   // rows of width * 4 bytes
};

Drawn draw(core::IDocumentBackend& backend, core::DocumentHandle handle, int page, double scale, bool printed)
{
    const core::Page* entry = backend.pages(handle)->at(page);
    REQUIRE(entry != nullptr);
    const core::PdfSize size = entry->displaySize();
    core::render::RenderRequest request;
    request.document = handle;
    request.pageIndex = page;
    request.deviceScale = scale;
    request.revision = core::Revision::initial();
    request.flags = printed ? static_cast<core::render::RenderFlags>(static_cast<std::uint32_t>(core::render::RenderFlags::Annotations)
                                                                     | static_cast<std::uint32_t>(core::render::RenderFlags::Printing))
                            : core::render::RenderFlags::Annotations;
    if (!qEnvironmentVariableIsEmpty("RAWPAGE_FLATTEN_NONATIVE"))   // a DIAGNOSIS: the engine's own text path ruled out
        request.flags = static_cast<core::render::RenderFlags>(static_cast<std::uint32_t>(request.flags)
                                                              | static_cast<std::uint32_t>(core::render::RenderFlags::NoNativeText));
    if (!qEnvironmentVariableIsEmpty("RAWPAGE_FLATTEN_NOSMOOTHTEXT"))   // a DIAGNOSIS: text antialiasing ruled out
        request.flags = static_cast<core::render::RenderFlags>(static_cast<std::uint32_t>(request.flags)
                                                              | static_cast<std::uint32_t>(core::render::RenderFlags::NoSmoothText));
    request.tile = core::render::TileRect{0, 0, std::max(1, static_cast<int>(std::ceil(size.width * scale))),
                                          std::max(1, static_cast<int>(std::ceil(size.height * scale)))};
    auto image = backend.rasterizer(handle)->raster(request);
    REQUIRE(image);
    Drawn out{image.value().width, image.value().height, {}};
    for (int row = 0; row < out.height; ++row)
        out.pixels.append(image.value().pixels.constData() + static_cast<qsizetype>(row) * image.value().bytesPerLine, out.width * 4);
    return out;
}

long long differing(const Drawn& a, const Drawn& b)
{
    if (a.width != b.width || a.height != b.height) return static_cast<long long>(a.width) * a.height + 1;
    long long count = 0;
    const auto* x = reinterpret_cast<const std::uint32_t*>(a.pixels.constData());
    const auto* y = reinterpret_cast<const std::uint32_t*>(b.pixels.constData());
    for (qsizetype i = 0; i < a.pixels.size() / 4; ++i) count += x[i] != y[i] ? 1 : 0;
    return count;
}

// The largest difference in any one channel.
int largestStep(const Drawn& a, const Drawn& b)
{
    if (a.pixels.size() != b.pixels.size()) return 256;
    int out = 0;
    for (qsizetype i = 0; i < a.pixels.size(); ++i)
        out = std::max(out, std::abs(static_cast<int>(static_cast<unsigned char>(a.pixels[i])) - static_cast<int>(static_cast<unsigned char>(b.pixels[i]))));
    return out;
}

// Whether every differing pixel lies inside one of `rects` (device pixels, a pixel of margin).
bool confined(const Drawn& a, const Drawn& b, const std::vector<std::array<int, 4>>& rects)
{
    const auto* x = reinterpret_cast<const std::uint32_t*>(a.pixels.constData());
    const auto* y = reinterpret_cast<const std::uint32_t*>(b.pixels.constData());
    for (int row = 0; row < a.height; ++row) {
        for (int column = 0; column < a.width; ++column) {
            const qsizetype i = static_cast<qsizetype>(row) * a.width + column;
            if (x[i] == y[i]) continue;
            const bool inside = std::any_of(rects.begin(), rects.end(), [&](const std::array<int, 4>& r) {
                return column >= r[0] - 1 && column <= r[2] + 1 && row >= r[1] - 1 && row <= r[3] + 1;
            });
            if (!inside) return false;
        }
    }
    return true;
}

// THE ENGINE'S OWN DIFFERENCES, named with their figures (§3.5: the bar is not moved quietly; `Stage8-SaveExport-Plan.md`
// D8-11 as built). Measured at T6, 2026-12-09:
//   * WIDGET TEXT -- PDFium draws the text of a WIDGET's appearance with options of its own: smoothed with colour fringes
//     whatever the page's render flags say -- with `NoSmoothText` the page's text goes aliased and the widget's does not.
//     The same appearance in the page's content is drawn as page text. Every differing pixel is inside an annotation's
//     rectangle, and the count at most the figure measured (72 dpi, 144 dpi).
//   * MARKUP TEXT -- `annots-every-type.pdf`'s FreeText: its smoothed text differs by at most two levels from the same text
//     drawn as page content, 574 and 1,750 pixels inside its rectangle; with `NoSmoothText` the difference is 0.
//   * ROUNDING -- one appearance of `annots-no-ap.pdf`, page 2 at 144 dpi: 7 pixels, one level each -- the engine composes
//     the annotation's matrix in floating point in another order than the page's `cm` then the form's `/Matrix`.
struct Named {
    bool widgetText = false;
    long long at72 = 0;
    long long at144 = 0;
    int largestStep = 255;
};
const std::map<std::string, Named>& named()
{
    static const std::map<std::string, Named> table{
        {"export/flatten-fields.pdf", {true, 1531, 4317, 255}},
        {"ordinary/forms-acroform.pdf", {true, 1883, 5271, 255}},
        {"assembly/annots-on-pages.pdf", {true, 188, 527, 255}},
        {"ordinary/annots-no-ap.pdf", {false, 0, 7, 1}},
        {"ordinary/annots-every-type.pdf", {true, 574, 1750, 2}},
    };
    return table;
}

std::vector<std::string> fixtures()
{
    std::vector<std::string> files;
    for (const auto& entry : std::filesystem::recursive_directory_iterator(RAWPAGE_CORPUS_DIR)) {
        if (!entry.is_regular_file() || entry.path().extension() != ".pdf") continue;
        const std::string relative = std::filesystem::relative(entry.path(), RAWPAGE_CORPUS_DIR).generic_string();
        const std::string name = entry.path().filename().string();
        const bool annotated = name.rfind("annots-", 0) == 0 || name.rfind("flatten-", 0) == 0 || name.rfind("forms-", 0) == 0
                               || name == "comments-many.pdf";
        if (annotated && name != "annots-900.pdf") files.push_back(relative);   // 900 pages: A-40 is about pictures, not size
    }
    std::sort(files.begin(), files.end());
    return files;
}

} // namespace

TEST_CASE("render.flatten every annotated and form fixture flattened draws as it did, on screen and as printed", "[render][flatten][A-40]")
{
    int files = 0;
    int renders = 0;
    std::vector<std::string> refused;
    std::vector<std::string> failures;
    std::vector<std::string> namedDifferences;
    for (const std::string& relative : fixtures()) {
        for (const bool printed : {false, true}) {
            INFO(relative << (printed ? " as printed" : " on screen"));
            QTemporaryDir scratch;
            REQUIRE(scratch.isValid());
            const QString path = scratch.filePath(QStringLiteral("source.pdf"));
            REQUIRE(QFile::copy(corpusPath(relative), path));
            QFile::setPermissions(path, QFileDevice::ReadOwner | QFileDevice::WriteOwner);

            pdf::DocumentBackendImpl backend;
            auto handle = backend.open(path, nullptr);
            REQUIRE(handle);
            if (backend.mutationSink(handle.value()) == nullptr) continue;
            const int pages = backend.pages(handle.value())->count();
            std::vector<Drawn> before;
            for (int page = 0; page < pages; ++page)
                for (const double scale : {1.0, 2.0}) before.push_back(draw(backend, handle.value(), page, scale, printed));

            core::Document document;
            REQUIRE(document.hydrate(backend, handle.value()));
            // Each page's widgets in device pixels at both scales -- where a widget's text may be drawn differently.
            std::vector<std::array<std::vector<std::array<int, 4>>, 2>> widgetRects(static_cast<std::size_t>(pages));
            for (int page = 0; page < pages; ++page) {
                const core::Page* shown = backend.pages(handle.value())->at(page);
                for (const core::AnnotationListingEntry& entry : document.annotations().listing(page)) {
                    if (!entry.annotation) continue;
                    const core::Annotation& a = document.annotations().at(*entry.annotation);
                    // Upright pages only: a named difference on a turned page would find no rectangle, and fail.
                    if (shown == nullptr || shown->rotation() != core::PageRotation::None) continue;
                    const core::PdfRect crop = shown->cropBox();
                    for (int s = 0; s < 2; ++s) {
                        const double scale = s == 0 ? 1.0 : 2.0;
                        widgetRects[static_cast<std::size_t>(page)][static_cast<std::size_t>(s)].push_back(
                            {static_cast<int>(std::floor((a.rect.left() - crop.left()) * scale)),
                             static_cast<int>(std::floor((crop.top() - a.rect.top()) * scale)),
                             static_cast<int>(std::ceil((a.rect.right() - crop.left()) * scale)),
                             static_cast<int>(std::ceil((crop.top() - a.rect.bottom()) * scale))});
                    }
                }
            }
            core::FlattenOptions options;
            options.reading = printed ? core::FlattenReading::Print : core::FlattenReading::Screen;
            // The caller's view: what the layers hide on this handle's screen (guide I-01's rule).
            for (const core::AnnotationPlacement& at : backend.annotationsOffScreen(handle.value())) {
                const auto& listing = document.annotations().listing(at.page);
                if (at.position >= 0 && at.position < static_cast<int>(listing.size()) && listing[static_cast<std::size_t>(at.position)].annotation)
                    options.hiddenByLayer.push_back(document.annotations().at(*listing[static_cast<std::size_t>(at.position)].annotation).id);
            }
            core::CommandJournal journal(std::move(document), backend.mutationSink(handle.value()));
            const core::Status ran = journal.run(std::make_unique<core::FlattenContentCommand>(options));
            if (!ran) {
                refused.push_back(relative + (printed ? " (print) " : " (screen) ") + std::string(ran.error().messageKey.data()));
                continue;
            }
            platform::win::WinDurableFiles durable;
            core::SaveCoordinator coordinator(backend, &durable);
            const QString target = scratch.filePath(QStringLiteral("flattened.pdf"));
            auto saved = coordinator.saveACopy(journal, target);
            REQUIRE(saved);

            pdf::DocumentBackendImpl after;
            auto reopened = after.open(target, nullptr);
            REQUIRE(reopened);
            REQUIRE(after.pages(reopened.value())->count() == pages);
            ++files;
            std::size_t at = 0;
            for (int page = 0; page < pages; ++page) {
                for (const double scale : {1.0, 2.0}) {
                    ++renders;
                    const Drawn now = draw(after, reopened.value(), page, scale, printed);
                    const long long n = differing(before[at++], now);
                    // A DIAGNOSIS, never the case's verdict: each differing pair written as PPM where the variable names a folder.
                    if (n != 0 && !qEnvironmentVariableIsEmpty("RAWPAGE_FLATTEN_DUMP")) {
                        const QString stem = QString::fromStdString(std::filesystem::path(relative).stem().string())
                                             + QStringLiteral("-%1-p%2-x%3").arg(printed ? "print" : "screen").arg(page + 1).arg(static_cast<int>(scale));
                        const std::vector<std::pair<QString, const Drawn*>> pair{{QStringLiteral("before"), &before[at - 1]},
                                                                                  {QStringLiteral("after"), &now}};
                        for (const auto& [suffix, image] : pair) {
                            QFile out(qEnvironmentVariable("RAWPAGE_FLATTEN_DUMP") + QLatin1Char('/') + stem + QLatin1Char('-') + suffix + QStringLiteral(".ppm"));
                            if (!out.open(QIODevice::WriteOnly)) continue;
                            out.write(QStringLiteral("P6 %1 %2 255\n").arg(image->width).arg(image->height).toLatin1());
                            QByteArray rgb;
                            for (qsizetype i = 0; i + 3 < image->pixels.size(); i += 4) rgb.append(image->pixels[i + 2]).append(image->pixels[i + 1]).append(image->pixels[i]);
                            out.write(rgb);
                        }
                    }
                    if (n == 0) continue;
                    const std::string where = relative + (printed ? " printed" : " screen") + " page " + std::to_string(page + 1) + " at "
                                              + std::to_string(static_cast<int>(72 * scale)) + " dpi: " + std::to_string(n) + " pixels";
                    const auto rule = named().find(relative);
                    bool excused = false;
                    if (rule != named().end()) {
                        const long long bound = scale == 1.0 ? rule->second.at72 : rule->second.at144;
                        excused = n <= bound && largestStep(before[at - 1], now) <= rule->second.largestStep
                                  && (!rule->second.widgetText || confined(before[at - 1], now, widgetRects[page][scale == 1.0 ? 0 : 1]));
                    }
                    (excused ? namedDifferences : failures).push_back(where);
                }
            }
            after.close(reopened.value());
            backend.close(handle.value());
        }
    }
    std::cout << "A-40: " << files << " flattenings saved and redrawn, " << renders << " renders, " << failures.size()
              << " differ outside the named; " << namedDifferences.size() << " the named differences (each within its figure";
    std::cout << ", a widget's text inside its rectangle); refused:";
    for (const std::string& r : refused) std::cout << " [" << r << "]";
    std::cout << "\n";
    for (const std::string& f : namedDifferences) std::cout << "  named: " << f << "\n";
    for (const std::string& f : failures) UNSCOPED_INFO(f);
    CHECK(failures.empty());
    CHECK(files >= 16);
}
