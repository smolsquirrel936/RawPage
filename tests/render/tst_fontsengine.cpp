// tst_fontsengine -- Stage 8 T8 (`Stage8-SaveExport-Plan.md` §6, D8-15): the ENGINE half of a copy's fonts. Guide cases
// A-52 (every page), A-55's drawing and A-56 (`Stage8-SaveExport-Testing-Guide.md` §5.10).
//
// THE ORACLE IS THE SOURCE AS PDFium DRAWS AND READS IT. Every corpus file the shipped backend opens is copied through
// `IDocumentBackend::rewriteSource` with fonts subset and nothing else, and every page of the copy is drawn against the
// source at 72 and 144 dpi -- 0 differing pixels, `fonts-unused.pdf`'s glyphs shown only in a pattern, an appearance and
// a form among them -- and its text read back through the backend's extractor: every character, its box, its origin,
// its size and its font (the name without its subset tag) as the source's.
//
// WHAT IT DOES NOT COVER (convention 19), each named in the printed result:
//   * Search, selection and copy are not driven here: each is computed from the page's text model (`core/text/`), so a
//     model equal character by character gives equal answers -- that is the claim, and its bound.
//   * A file of more than 200 pages is drawn and read at every ninth page (A-24's bound).
//   * A-55's face is a STAND-IN's -- the corpus's block face -- not one `platform::IFontResolver` chose: no surface asks
//     for a face before T11, and the backend lends none yet.

#include <catch2/catch_test_macros.hpp>

#include "core/render/RenderRequest.h"
#include "core/text/PageTextModel.h"
#include "pdf/DocumentBackendImpl.h"
#include "pdf/cos/IncrementalWriter.h"
#include "pdf/cos/XrefRepair.h"
#include "pdf/cos/XrefTable.h"
#include "pdf/cos/filters/Filter.h"
#include "pdf/cos/filters/FlateFilter.h"
#include "pdf/ops/DocumentRewriter.h"
#include "pdf/ops/FontSubsetter.h"
#include "pdf/render/FontResolverBridge.h"
#include "platform/win/WinFontResolver.h"

#include <QFile>
#include <QTemporaryDir>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <iostream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

using namespace rawpage;
using pdf::cos::CosObject;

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

long long differing(const core::RasterImage& a, const core::RasterImage& b)
{
    if (a.width != b.width || a.height != b.height) return static_cast<long long>(std::max(a.width, b.width)) * std::max(a.height, b.height);
    long long out = 0;
    for (int y = 0; y < a.height; ++y) {
        const auto* p = reinterpret_cast<const unsigned char*>(a.pixels.constData()) + static_cast<std::ptrdiff_t>(y) * a.bytesPerLine;
        const auto* q = reinterpret_cast<const unsigned char*>(b.pixels.constData()) + static_cast<std::ptrdiff_t>(y) * b.bytesPerLine;
        for (int x = 0; x < a.width; ++x)
            if (std::memcmp(p + x * 4, q + x * 4, 3) != 0) ++out;
    }
    return out;
}

// Where two pages' text differs: empty when every character is the source's.
std::string textDifference(const core::text::PageTextModel& a, const core::text::PageTextModel& b)
{
    if (a.size() != b.size()) return "characters " + std::to_string(a.size()) + " and " + std::to_string(b.size());
    for (std::size_t i = 0; i < a.size(); ++i) {
        const core::text::TextChar& x = a.chars()[i];
        const core::text::TextChar& y = b.chars()[i];
        const bool same = x.codepoint == y.codepoint && x.box.left() == y.box.left() && x.box.bottom() == y.box.bottom()
                          && x.box.right() == y.box.right() && x.box.top() == y.box.top() && x.origin.x == y.origin.x && x.origin.y == y.origin.y
                          && x.angle == y.angle && x.fontSize == y.fontSize && x.flags == y.flags;
        if (!same) return "character " + std::to_string(i) + " (U+" + std::to_string(static_cast<unsigned>(x.codepoint)) + ")";
        const core::text::FontIdentity* fx = a.fontOf(x);
        const core::text::FontIdentity* fy = b.fontOf(y);
        if ((fx == nullptr) != (fy == nullptr)) return "character " + std::to_string(i) + "'s font";
        if (fx != nullptr) {
            const std::string nx = fx->name.toStdString();
            const std::string ny = fy->name.toStdString();
            if (pdf::ops::withoutTag(nx) != pdf::ops::withoutTag(ny) || fx->flags != fy->flags || fx->weight != fy->weight)
                return "character " + std::to_string(i) + "'s font: " + nx + " and " + ny;
        }
    }
    return {};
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

void writeFile(const QString& path, const std::string& bytes)
{
    QFile file(path);
    REQUIRE(file.open(QIODevice::WriteOnly));
    REQUIRE(file.write(bytes.data(), static_cast<qint64>(bytes.size())) == static_cast<qint64>(bytes.size()));
}

struct FontScope {
    platform::win::WinFontResolver resolver;
    FontScope() { REQUIRE(pdf::render::FontResolverBridge::install(resolver)); }
    ~FontScope() { pdf::render::FontResolverBridge::uninstall(); }
};

} // namespace

// ==========================================================================================
// A-52 and A-56 -- no glyph lost, and the text is the text
// ==========================================================================================
TEST_CASE("render.fonts every page of every subset copy draws and reads as its source", "[render][fonts][S8-A-52][S8-A-56]")
{
    FontScope fonts;
    QTemporaryDir scratch;
    REQUIRE(scratch.isValid());
    int files = 0;
    int renders = 0;
    int pagesRead = 0;
    int subset = 0;
    int filesCut = 0;
    std::vector<std::string> unusedSizes;   // fonts-unused.pdf's four cuts, "<BaseFont> <before> -> <after>"
    std::map<std::string, std::vector<std::string>> kept;   // why -> each font kept whole, "file BaseFont"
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
        core::RewriteOptions options;
        options.optimize.fonts.subset = true;
        const QString path = scratch.filePath(QStringLiteral("copy-%1.pdf").arg(files));
        auto written = snapshot.value()->write(options, path, {});
        if (!written) {
            failures.push_back(relative + ": refused " + QString(written.error().messageKey).toStdString() + " " + written.error().context.toStdString());
            continue;
        }
        int cut = 0;
        for (const core::RewriteEntry& entry : written.value().entries) {
            if (entry.key == QLatin1String("optimize.fontSubset")) ++cut;
            if (entry.key == QLatin1String("optimize.fontKept"))
                kept[entry.context.section(QLatin1Char(' '), -1).toStdString()].push_back(relative + " " + entry.context.section(QLatin1Char(' '), 0, -2).toStdString());
        }
        subset += cut;
        if (cut > 0) ++filesCut;
        if (relative == "export/fonts-unused.pdf")
            for (const core::RewriteEntry& entry : written.value().entries)
                if (entry.key == QLatin1String("optimize.fontSubset"))
                    unusedSizes.push_back(entry.context.section(QLatin1Char(' '), 0, 0).toStdString() + " "
                                          + entry.context.section(QLatin1Char(' '), 3, 3).toStdString() + " -> "
                                          + entry.context.section(QLatin1Char(' '), 4, 4).toStdString());
        if (relative == "export/fonts-unused.pdf" && cut != 4) failures.push_back(relative + ": " + std::to_string(cut) + " fonts cut, not 4");
        if (cut == 0) {
            QFile::remove(path);
            continue;   // nothing changed but the file's own writing: Stage 7's Save As, judged elsewhere (A-25)
        }
        pdf::DocumentBackendImpl copyBackend;
        auto copy = copyBackend.open(path, nullptr);
        const int count = backend.pages(source.value())->count();
        if (!copy || copyBackend.pages(copy.value())->count() != count) {
            failures.push_back(relative + ": the copy does not open as the source");
            continue;
        }
        for (int page = 0; page < count; ++page) {
            if (count > 200 && page % 9 != 0) continue;
            const std::string where = relative + " page " + std::to_string(page + 1);
            for (const double dpi : {72.0, 144.0}) {
                const long long off = differing(draw(backend, source.value(), page, dpi / 72.0), draw(copyBackend, copy.value(), page, dpi / 72.0));
                renders += 2;
                if (off != 0) failures.push_back(where + " at " + std::to_string(static_cast<int>(dpi)) + " dpi: " + std::to_string(off) + " pixels differ");
            }
            core::text::PageTextModel before;
            core::text::PageTextModel after;
            REQUIRE(backend.textExtractor(source.value())->extractPage(source.value(), page, before));
            REQUIRE(copyBackend.textExtractor(copy.value())->extractPage(copy.value(), page, after));
            ++pagesRead;
            if (const std::string d = textDifference(before, after); !d.empty()) failures.push_back(where + " text: " + d);
        }
        QFile::remove(path);
    }
    std::ostringstream out;
    out << "A-52/A-56: " << files << " files copied, " << subset << " fonts cut in " << filesCut << " files, " << renders << " renders at 72 and 144 dpi, "
        << pagesRead << " pages' text read back; kept whole:";
    for (const auto& [why, list] : kept) {
        out << " " << why << " " << list.size() << " (";
        for (const std::string& font : list) out << font << (&font == &list.back() ? ")" : ", ");
    }
    out << "; " << refused.size() << " not copied:";
    for (const std::string& r : refused) out << " " << r << ";";
    out << " fonts-unused.pdf's programs, stored bytes:";
    for (const std::string& size : unusedSizes) out << " " << size << ";";
    out << " -- search, selection and copy are the text model's (not driven); past 200 pages every ninth.";
    std::cout << out.str() << "\n";
    for (const std::string& f : failures) UNSCOPED_INFO(f);
    CHECK(failures.empty());
    CHECK(subset > 0);
}

// ==========================================================================================
// A-55 -- an embedded face draws as the whole face would
// ==========================================================================================
TEST_CASE("render.fonts a face the pass embeds draws as the whole face embedded by hand", "[render][fonts][S8-A-55]")
{
    FontScope fonts;
    // The document: `font-not-embedded.pdf` showing capitals, its serif font's widths made the block face's (600).
    const std::string bytes = bytesOfFile(QString::fromStdString(corpusPath("ordinary/font-not-embedded.pdf")));
    auto opened = pdf::cos::openWithRepair(bytes);
    REQUIRE(opened);
    pdf::cos::XrefTable& table = opened.value().table;
    auto fetch = [&table](long long number) {
        auto fetched = table.fetch(number);
        REQUIRE(fetched);
        CosObject out = fetched.value().object;
        out.clearSpansRecursively();
        return out;
    };
    const long long pagesNode = fetch(table.trailer().get("Root").reference().number).get("Pages").reference().number;
    const long long page = fetch(pagesNode).get("Kids").items().at(0).reference().number;
    const CosObject pageValue = fetch(page);
    const long long serif = pageValue.get("Resources").get("Font").get("F3").reference().number;
    const CosObject serifValue = fetch(serif);
    const long long descriptor = serifValue.get("FontDescriptor").reference().number;
    std::vector<CosObject::Entry> entries;
    for (const CosObject::Entry& e : serifValue.entries())
        entries.push_back(e.key == "Widths" ? CosObject::Entry{"Widths", CosObject::makeArray(std::vector<CosObject>(95, CosObject::makeInteger(600)))} : e);
    pdf::cos::ObjectDelta delta(table);
    delta.replace(serif, CosObject::makeDictionary(std::move(entries)));
    delta.replace(pageValue.get("Contents").reference().number, CosObject::makeStream(std::vector<CosObject::Entry>{}, pdf::cos::CosStreamData{}),
                  std::string("BT /F3 28 Tf 48 650 Td (SERIF SAMPLE 42) Tj ET\nBT /F4 28 Tf 48 600 Td (SANS SAMPLE 42) Tj ET\n"));
    auto update = pdf::cos::IncrementalWriter::append(bytes, table, delta);
    REQUIRE(update);
    const std::string document = bytes + update.value().bytes;

    // The face: the corpus's block face, whole.
    const std::string unused = bytesOfFile(QString::fromStdString(corpusPath("export/fonts-unused.pdf")));
    auto unusedOpened = pdf::cos::openWithRepair(unused);
    REQUIRE(unusedOpened);
    auto program = unusedOpened.value().table.fetch(4);
    REQUIRE(program);
    auto face = pdf::cos::decodeStream(program.value().object, unusedOpened.value().table.sourceOf(4));
    REQUIRE(face);
    const std::string faceBytes(face.value().begin(), face.value().end());

    // By the pass, through a stand-in source.
    core::RewriteOptions options;
    options.optimize.fonts.embedMissing = true;
    core::RewriteEngine engine;
    engine.fonts = [&faceBytes](const core::FontFaceRequest&) -> core::Result<std::string> { return faceBytes; };
    auto made = pdf::ops::DocumentRewriter::make(document, options, {}, engine);
    REQUIRE(made);
    bool embedded = false;
    for (const core::RewriteEntry& entry : made.value().report.entries) embedded = embedded || (entry.key == QLatin1String("optimize.fontEmbedded") && entry.object == serif);
    REQUIRE(embedded);

    // By hand: the whole face, nothing else changed.
    auto handOpened = pdf::cos::openWithRepair(document);
    REQUIRE(handOpened);
    pdf::cos::XrefTable& handTable = handOpened.value().table;
    auto flated = pdf::cos::filters::flateEncode(faceBytes);
    REQUIRE(flated);
    pdf::cos::ObjectDelta numbered(handTable);
    numbered.reserveNumbersThrough(pdf::cos::IncrementalWriter::largestReference(handTable));
    const long long file = numbered.reserve();
    REQUIRE(numbered.define(file, CosObject::makeStream(std::vector<CosObject::Entry>{{"Filter", CosObject::makeName("FlateDecode")},
                                                                                              {"Length1", CosObject::makeInteger(static_cast<long long>(faceBytes.size()))}},
                                                               pdf::cos::CosStreamData{}),
                                           std::string(flated.value().begin(), flated.value().end())));
    auto handDescriptor = handTable.fetch(descriptor);
    REQUIRE(handDescriptor);
    CosObject described = handDescriptor.value().object;
    described.clearSpansRecursively();
    described.insert("FontFile2", CosObject::makeReference(file, 0));
    numbered.replace(descriptor, described);
    auto handUpdate = pdf::cos::IncrementalWriter::append(document, handTable, numbered);
    REQUIRE(handUpdate);

    QTemporaryDir scratch;
    REQUIRE(scratch.isValid());
    writeFile(scratch.filePath(QStringLiteral("pass.pdf")), made.value().file.bytes);
    writeFile(scratch.filePath(QStringLiteral("hand.pdf")), document + handUpdate.value().bytes);
    pdf::DocumentBackendImpl passBackend;
    pdf::DocumentBackendImpl handBackend;
    auto pass = passBackend.open(scratch.filePath(QStringLiteral("pass.pdf")), nullptr);
    auto hand = handBackend.open(scratch.filePath(QStringLiteral("hand.pdf")), nullptr);
    REQUIRE(pass);
    REQUIRE(hand);
    for (const double dpi : {72.0, 144.0}) {
        const long long off = differing(draw(passBackend, pass.value(), 0, dpi / 72.0), draw(handBackend, hand.value(), 0, dpi / 72.0));
        CAPTURE(dpi);
        CHECK(off == 0);
    }
    // ... and it is not what the substitute draws: the embedding changed the page.
    pdf::DocumentBackendImpl plainBackend;
    writeFile(scratch.filePath(QStringLiteral("plain.pdf")), document);
    auto plain = plainBackend.open(scratch.filePath(QStringLiteral("plain.pdf")), nullptr);
    REQUIRE(plain);
    CHECK(differing(draw(plainBackend, plain.value(), 0, 1.0), draw(passBackend, pass.value(), 0, 1.0)) > 0);
}
