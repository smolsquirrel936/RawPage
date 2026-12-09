// tst_optimize -- Stage 8 T7 (`Stage8-SaveExport-Plan.md` §6, D8-14, D8-16): a copy's optimizing passes, headless.
// Guide cases A-47, A-49, A-50's and A-51's headless halves (`Stage8-SaveExport-Testing-Guide.md` §5.9).
//
// THE ORACLES. Each image of `images-every-kind.pdf` against its LABEL -- its treatment, its largest drawn size, its mask
// -- written by the generator, not by the pass. The Group 4 encoder against Stage 2's decoder AND libtiff's; the JPEG
// encoder against libjpeg-turbo's decoder and its own quantization tables. The discards against `dead-weight.pdf`'s label,
// and "nothing beside it" against this suite's own walk of the source with only the label's objects taken away.
//
// WHAT IT DOES NOT COVER (convention 19): pixels -- `tests/render/tst_optimizeengine.cpp` draws every page of every copy
// through PDFium (A-48), and decodes JBIG2 through the engine (A-50); here a STAND-IN engine answers with the Group 4
// twin's pixels, so this proves what the pass does with an engine's answer and not that the engine gives that answer.
// The dialog's words (A-51's last clause) are T9's: no surface exists yet.

#include <catch2/catch_test_macros.hpp>

#include "SaveSession.h"
#include "pdf/cos/FullWriter.h"
#include "pdf/cos/XrefRepair.h"
#include "pdf/cos/XrefTable.h"
#include "pdf/cos/IncrementalWriter.h"
#include "pdf/cos/filters/AsciiHexFilter.h"
#include "pdf/cos/filters/CcittFilter.h"
#include "pdf/cos/filters/FlateFilter.h"
#include "pdf/cos/filters/DctFilter.h"
#include "pdf/cos/filters/Filter.h"
#include "pdf/ops/DocumentRewriter.h"
#include "pdf/ops/OptimizeOps.h"
#include "pdf/ops/PageOps.h"
#include "pdf/ops/SpaceAudit.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <optional>
#include <iostream>
#include <map>
#include <random>
#include <set>
#include <string>
#include <vector>

extern "C" {
#include <jpeglib.h>
}
#include <tiffio.h>

using namespace rawpage;
using pdf::cos::CosObject;

namespace {

std::string bytesOf(const QByteArray& bytes) { return std::string(bytes.constData(), static_cast<std::size_t>(bytes.size())); }
std::string read(const std::string& relative) { return bytesOf(tests::readAllBytes(tests::corpusFile(relative))); }
QJsonObject label(const char* name)
{
    return QJsonDocument::fromJson(tests::readAllBytes(QStringLiteral(RAWPAGE_CORPUS_DIR "/labels/") + QLatin1String(name))).object();
}

struct Profile {
    const char* name;
    core::OptimizeOptions options;
};
std::vector<Profile> profiles()
{
    return {{"lossless", core::OptimizeOptions::lossless()}, {"standard", core::OptimizeOptions::standard()},
            {"smallest", core::OptimizeOptions::smallest()}};
}

// A file opened, with its objects at hand.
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
        return fetched.value().object;
    }
    std::string data(long long number) { return std::string(object(number).rawStreamData(table().sourceOf(number))); }
    std::string decoded(long long number)
    {
        auto samples = pdf::cos::decodeStream(object(number), table().sourceOf(number));
        REQUIRE(samples);
        return std::string(samples.value().begin(), samples.value().end());
    }
};

std::string sha(const std::string& bytes)
{
    return QCryptographicHash::hash(QByteArray(bytes.data(), static_cast<qsizetype>(bytes.size())), QCryptographicHash::Sha256).toHex().toStdString();
}

std::map<long long, std::vector<core::RewriteEntry>> entriesByObject(const core::RewriteReport& report)
{
    std::map<long long, std::vector<core::RewriteEntry>> out;
    for (const core::RewriteEntry& entry : report.entries)
        if (entry.key.startsWith(QStringLiteral("optimize.image"))) out[entry.object].push_back(entry);
    return out;
}

pdf::ops::DocumentRewriter::Made made(const std::string& source, const core::RewriteOptions& options, const core::RewriteEngine& engine = {})
{
    auto result = pdf::ops::DocumentRewriter::make(source, options, {}, engine);
    REQUIRE(result);
    const core::Status verified = pdf::ops::DocumentRewriter::verify(result.value().file.bytes, result.value(), options);
    INFO((verified ? std::string() : QString(verified.error().messageKey).toStdString() + " " + verified.error().context.toStdString()));
    REQUIRE(verified);
    return std::move(result).value();
}

// Bits of a bitmap, one byte a row padded: random, blank, or striped.
std::string bitmap(int width, int height, int kind, std::mt19937& random)
{
    const int stride = (width + 7) / 8;
    std::string out(static_cast<std::size_t>(stride * height), '\0');
    for (int y = 0; y < height; ++y)
        for (int x = 0; x < width; ++x) {
            bool one = false;
            switch (kind) {
            case 0: one = (random() & 1u) != 0; break;                       // noise
            case 1: one = true; break;                                     // all white (samples of 1)
            case 2: one = false; break;                                    // all black
            case 3: one = ((x / 3 + y / 5) % 2) == 0; break;               // a checker
            case 4: one = x < width / 2 ? (y % 7) != 0 : (random() % 97) != 0; break;   // long runs and specks
            default: break;
            }
            if (one) out[static_cast<std::size_t>(y * stride + x / 8)] = static_cast<char>(static_cast<unsigned char>(out[static_cast<std::size_t>(y * stride + x / 8)]) | (0x80u >> (x % 8)));
        }
    return out;
}

// libtiff's reading of a Group 4 stream: a one-strip TIFF around it, decoded by libtiff's own fax decoder. White is zero
// in the TIFF, so a black pixel is a 1 -- the samples of a `/BlackIs1 true` stream.
std::optional<std::string> libtiffDecode(const std::string& g4, int width, int height, const QString& path)
{
    auto u16 = [](std::string& s, unsigned v) { s += static_cast<char>(v & 0xFF); s += static_cast<char>((v >> 8) & 0xFF); };
    auto u32 = [](std::string& s, unsigned long v) { for (int i = 0; i < 4; ++i) s += static_cast<char>((v >> (8 * i)) & 0xFF); };
    std::string tiff = "II";
    u16(tiff, 42);
    u32(tiff, 8);
    struct Tag { unsigned tag, type; unsigned long count, value; };
    const unsigned long dataAt = 8 + 2 + 9 * 12 + 4;
    const std::vector<Tag> tags{{256, 4, 1, static_cast<unsigned long>(width)}, {257, 4, 1, static_cast<unsigned long>(height)},
                                {258, 3, 1, 1}, {259, 3, 1, 4}, {262, 3, 1, 0}, {273, 4, 1, dataAt},
                                {277, 3, 1, 1}, {278, 4, 1, static_cast<unsigned long>(height)}, {279, 4, 1, static_cast<unsigned long>(g4.size())}};
    u16(tiff, static_cast<unsigned>(tags.size()));
    for (const Tag& t : tags) {
        u16(tiff, t.tag);
        u16(tiff, t.type);
        u32(tiff, t.count);
        if (t.type == 3) {
            u16(tiff, static_cast<unsigned>(t.value));
            u16(tiff, 0);
        } else {
            u32(tiff, t.value);
        }
    }
    u32(tiff, 0);
    tiff += g4;
    QFile file(path);
    REQUIRE(file.open(QIODevice::WriteOnly));
    file.write(tiff.data(), static_cast<qint64>(tiff.size()));
    file.close();
    TIFFSetErrorHandler(nullptr);
    TIFFSetWarningHandler(nullptr);
    TIFF* handle = TIFFOpen(path.toLocal8Bit().constData(), "r");
    if (handle == nullptr) return std::nullopt;
    std::string out(static_cast<std::size_t>(TIFFStripSize(handle)), '\0');
    const tmsize_t got = TIFFReadEncodedStrip(handle, 0, out.data(), static_cast<tmsize_t>(out.size()));
    TIFFClose(handle);
    if (got < 0) return std::nullopt;
    out.resize(static_cast<std::size_t>(got));
    return out;
}

// What quality a JPEG's luminance table was written at: the one of 1 ... 100 whose scaled standard table it is.
int qualityOf(const std::string& jpeg)
{
    jpeg_decompress_struct info{};
    jpeg_error_mgr errors{};
    info.err = jpeg_std_error(&errors);
    jpeg_create_decompress(&info);
    jpeg_mem_src(&info, reinterpret_cast<const unsigned char*>(jpeg.data()), static_cast<unsigned long>(jpeg.size()));
    jpeg_read_header(&info, TRUE);
    std::vector<unsigned> table;
    if (info.quant_tbl_ptrs[0] != nullptr)
        for (int i = 0; i < DCTSIZE2; ++i) table.push_back(info.quant_tbl_ptrs[0]->quantval[i]);
    jpeg_destroy_decompress(&info);
    // ITU-T T.81 Annex K's luminance table, in natural order (libjpeg stores the tables in natural order).
    static const unsigned standard[64] = {16, 11, 10, 16, 24, 40, 51, 61, 12, 12, 14, 19, 26, 58, 60, 55, 14, 13, 16, 24, 40, 57, 69, 56,
                                          14, 17, 22, 29, 51, 87, 80, 62, 18, 22, 37, 56, 68, 109, 103, 77, 24, 35, 55, 64, 81, 104, 113, 92,
                                          49, 64, 78, 87, 103, 121, 120, 101, 72, 92, 95, 98, 112, 100, 103, 99};
    for (int q = 1; q <= 100; ++q) {
        const int scale = q < 50 ? 5000 / q : 200 - q * 2;
        bool same = table.size() == 64;
        for (int i = 0; same && i < 64; ++i) {
            const long v = std::clamp<long>((static_cast<long>(standard[i]) * scale + 50) / 100, 1, 255);
            same = static_cast<long>(table[static_cast<std::size_t>(i)]) == v;
        }
        if (same) return q;
    }
    return 0;
}

} // namespace

// ==========================================================================================
// A-49 -- the two encoders
// ==========================================================================================

TEST_CASE("optimize the Group 4 encoder round-trips exactly through Stage 2's decoder and libtiff's", "[optimize][A-49]")
{
    QTemporaryDir scratch;
    REQUIRE(scratch.isValid());
    std::mt19937 random(20261209);
    int images = 0;
    auto check = [&](const std::string& samples, int width, int height, const std::string& what) {
        INFO(what << " " << width << "x" << height);
        for (const bool blackIs1 : {false, true}) {
            auto g4 = pdf::cos::filters::ccittEncodeG4(samples, width, height, blackIs1);
            REQUIRE(g4);
            const std::string encoded(g4.value().begin(), g4.value().end());
            pdf::cos::DecodeParms parms;
            parms.k = -1;
            parms.columnsCcitt = width;
            parms.rows = height;
            parms.blackIs1 = blackIs1;
            // Padding bits past a row's last pixel are not samples -- Stage 2's decoder writes them white -- so the
            // pixels are compared, and nothing else.
            const int stride = (width + 7) / 8;
            const unsigned char lastMask = static_cast<unsigned char>(0xFF << ((8 - width % 8) % 8));
            auto samePixels = [&](const std::string& a, const std::string& b) {
                if (a.size() != b.size()) return false;
                for (int y = 0; y < height; ++y)
                    for (int x = 0; x < stride; ++x) {
                        const unsigned char mask = x == stride - 1 ? lastMask : 0xFF;
                        const std::size_t at = static_cast<std::size_t>(y * stride + x);
                        if ((static_cast<unsigned char>(a[at]) & mask) != (static_cast<unsigned char>(b[at]) & mask)) return false;
                    }
                return true;
            };
            auto ours = pdf::cos::filters::ccittDecode(encoded, parms);
            REQUIRE(ours);
            CHECK(samePixels(std::string(ours.value().begin(), ours.value().end()), samples));
            // libtiff: white is zero there, so its bits are ours under BlackIs1 true and their inverse without it.
            const auto theirs = libtiffDecode(encoded, width, height, scratch.filePath(QStringLiteral("g4.tif")));
            REQUIRE(theirs);
            std::string expected = samples;
            if (!blackIs1)
                for (char& c : expected) c = static_cast<char>(~static_cast<unsigned char>(c));
            CHECK(samePixels(*theirs, expected));
        }
        ++images;
    };
    for (const auto& [w, h] : std::vector<std::pair<int, int>>{{1, 1}, {1, 40}, {7, 3}, {64, 64}, {400, 300}, {1728, 20}, {2600, 6}, {3000, 9}})
        for (int kind = 0; kind <= 4; ++kind) check(bitmap(w, h, kind, random), w, h, "kind " + std::to_string(kind));
    // The corpus's one-bit images, decoded by our filter.
    Opened corpus(read("export/images-every-kind.pdf"));
    for (const long long number : {13LL, 14LL, 15LL}) {
        const CosObject image = corpus.object(number);
        check(corpus.decoded(number), static_cast<int>(image.get("Width").integerValue()), static_cast<int>(image.get("Height").integerValue()),
              "object " + std::to_string(number));
    }
    std::cout << "optimize Group 4: " << images << " bitmaps, each both ways, exact by both decoders\n";
    CHECK(images == 43);
}

TEST_CASE("optimize the JPEG encoder writes the size, components and quality asked, read back by libjpeg-turbo", "[optimize][A-49]")
{
    for (const int components : {1, 3, 4}) {
        const int width = 96;
        const int height = 64;
        std::string samples;
        for (int y = 0; y < height; ++y)
            for (int x = 0; x < width; ++x)
                for (int c = 0; c < components; ++c) samples += static_cast<char>((x * 2 + y * 3 + c * 40) % 256);
        double previous = 1e9;
        for (const int quality : {30, 60, 80, 95}) {
            INFO(components << " components at " << quality);
            auto encoded = pdf::cos::filters::dctEncode(samples, width, height, components, quality);
            REQUIRE(encoded);
            const std::string jpeg(encoded.value().begin(), encoded.value().end());
            pdf::cos::filters::DctInfo info;
            auto decoded = pdf::cos::filters::dctDecode(jpeg, info);
            REQUIRE(decoded);
            CHECK(info.width == width);
            CHECK(info.height == height);
            CHECK(info.components == components);
            CHECK_FALSE(info.adobeInverted);   // a CMYK one carries no Adobe marker: its samples are as given
            CHECK(qualityOf(jpeg) == quality);
            REQUIRE(decoded.value().size() == samples.size());
            double error = 0;
            for (std::size_t i = 0; i < samples.size(); ++i)
                error += std::abs(static_cast<int>(decoded.value()[i]) - static_cast<int>(static_cast<unsigned char>(samples[i])));
            error /= static_cast<double>(samples.size());
            CHECK(error < 12.0);
            CHECK(error <= previous + 0.5);   // more quality, no more error
            previous = error;
        }
    }
    // Refused by key, nothing written.
    CHECK_FALSE(pdf::cos::filters::dctEncode("abc", 1, 1, 2, 80));
    CHECK_FALSE(pdf::cos::filters::dctEncode("abc", 2, 2, 1, 80));
}

// ==========================================================================================
// A-47 -- each image treated as its label says, under each profile
// ==========================================================================================

TEST_CASE("optimize every image of images-every-kind is written, kept or left as its label says, under each profile", "[optimize][A-47]")
{
    const std::string source = read("export/images-every-kind.pdf");
    const QJsonArray images = label("export-images-every-kind.json").value(QStringLiteral("images")).toArray();
    Opened before(source);
    for (const Profile& profile : profiles()) {
        core::RewriteOptions options;
        options.optimize = profile.options;
        const auto copy = made(source, options);
        Opened after(copy.file.bytes);
        const auto entries = entriesByObject(copy.report);
        int written = 0;
        for (const QJsonValue& value : images) {
            const QJsonObject image = value.toObject();
            const long long number = image.value(QStringLiteral("object")).toInteger();
            const std::string name = image.value(QStringLiteral("name")).toString().toStdString();
            const std::string treatment = image.value(QStringLiteral("treatment")).toString().toStdString();
            const std::string filter = image.value(QStringLiteral("filter")).toArray().at(0).toString().toStdString();
            const std::string klass = image.value(QStringLiteral("class")).toString().toStdString();
            INFO(profile.name << " " << name << " (object " << number << ")");
            const auto found = entries.find(number);
            const CosObject was = before.object(number);
            const CosObject is = after.object(number);
            // None larger than it was.
            CHECK(after.data(number).size() <= before.data(number).size());
            if (name == "SoftMask") {
                // Follows Masked: drawn by nothing, no entry of its own, always its image's size.
                CHECK(found == entries.end());
                const CosObject masked = after.object(17);
                CHECK(is.get("Width").integerValue() == masked.get("Width").integerValue());
                CHECK(is.get("Height").integerValue() == masked.get("Height").integerValue());
                continue;
            }
            if (treatment == "leave") {
                REQUIRE(found != entries.end());
                REQUIRE(found->second.size() == 1);
                CHECK(found->second[0].key == QStringLiteral("optimize.imageLeft"));
                CHECK(found->second[0].context.toStdString() == (name == "ColourKey" ? "colourKey" : "colourSpace Separation"));
                CHECK(after.data(number) == before.data(number));
                continue;
            }
            const bool lossyFormat = filter == "DCTDecode" || filter == "JPXDecode";
            if (std::string(profile.name) == "lossless" && lossyFormat) {
                CHECK(found == entries.end());   // nothing lossless to do
                CHECK(after.data(number) == before.data(number));
                continue;
            }
            REQUIRE(found != entries.end());
            REQUIRE(found->second.size() == 1);
            const QString key = found->second[0].key;
            CHECK((key == QStringLiteral("optimize.imageWritten") || key == QStringLiteral("optimize.imageKept")));
            // The size it is written at: resampled only above the threshold at its LARGEST drawn size.
            const core::ImageClassOptions& options2 = klass == "monochrome" ? profile.options.images.monochrome
                                                    : klass == "grey" ? profile.options.images.grey : profile.options.images.colour;
            const double ppi = image.value(QStringLiteral("largest")).toObject().value(QStringLiteral("pixelsPerInch")).toDouble();
            long long width = image.value(QStringLiteral("width")).toInteger();
            long long height = image.value(QStringLiteral("height")).toInteger();
            if (options2.targetPpi > 0 && ppi > std::max(options2.thresholdPpi, options2.targetPpi)) {
                width = std::llround(static_cast<double>(width) * options2.targetPpi / ppi);
                height = std::llround(static_cast<double>(height) * options2.targetPpi / ppi);
                CHECK(key == QStringLiteral("optimize.imageWritten"));   // a resampled image is always smaller here
            }
            if (key == QStringLiteral("optimize.imageWritten")) {
                ++written;
                CHECK(is.get("Width").integerValue() == width);
                CHECK(is.get("Height").integerValue() == height);
                CHECK(after.data(number).size() < before.data(number).size());
            } else {
                CHECK(after.data(number) == before.data(number));
            }
            if (name == "Stencil") CHECK(is.get("ImageMask").booleanValue());
            if (name == "FlateRgb") CHECK(is.get("Width").integerValue() == 240);   // small on page 1, full width on page 3
            (void)was;
        }
        std::cout << "optimize " << profile.name << ": " << written << " images written; report:";
        for (const core::RewriteEntry& e : copy.report.entries)
            if (e.key.startsWith(QStringLiteral("optimize.image")))
                std::cout << " [" << e.object << " " << e.key.mid(14).toStdString() << " " << e.context.toStdString() << "]";
        std::cout << "\n";
        CHECK(written > 0);
    }
}

// ==========================================================================================
// A-50 -- JBIG2, and CCITT with K > 0 (Stage 2's I-06), headless halves
// ==========================================================================================

TEST_CASE("optimize a K > 0 image decodes to its label's samples and is written in Group 4 holding them", "[optimize][A-50]")
{
    const std::string source = read("export/images-every-kind.pdf");
    const QJsonArray images = label("export-images-every-kind.json").value(QStringLiteral("images")).toArray();
    std::string labelled;
    for (const QJsonValue& v : images)
        if (v.toObject().value(QStringLiteral("name")).toString() == QStringLiteral("Group3Mixed"))
            labelled = v.toObject().value(QStringLiteral("decodedSha256")).toString().toStdString();
    REQUIRE(!labelled.empty());
    Opened before(source);
    CHECK(sha(before.decoded(14)) == labelled);
    core::RewriteOptions options;
    options.optimize = core::OptimizeOptions::lossless();
    const auto copy = made(source, options);
    Opened after(copy.file.bytes);
    const CosObject is = after.object(14);
    const std::string written = after.data(14) != before.data(14) ? "written" : "kept";
    std::cout << "optimize K > 0: " << before.data(14).size() << " bytes of Group 3 mixed, " << after.data(14).size() << " after (" << written << ")\n";
    if (written == "written") CHECK(is.get("DecodeParms").get("K").integerValue() == -1);
    CHECK(sha(after.decoded(14)) == labelled);
}

TEST_CASE("optimize a JBIG2 image is left without an engine, and written in Group 4 from the engine's pixels only where smaller",
          "[optimize][A-50]")
{
    const std::string source = read("export/image-jbig2.pdf");
    Opened before(source);
    const std::string twin = before.decoded(6);   // the Group 4 twin's samples: the same bitmap
    core::RewriteOptions options;
    options.optimize = core::OptimizeOptions::standard();

    SECTION("no engine: both left, by name")
    {
        const auto copy = made(source, options);
        const auto entries = entriesByObject(copy.report);
        for (const long long number : {4LL, 5LL}) {
            REQUIRE(entries.count(number) == 1);
            CHECK(entries.at(number)[0].key == QStringLiteral("optimize.imageLeft"));
            CHECK(entries.at(number)[0].context == QStringLiteral("notDecoded"));
        }
    }
    SECTION("a stand-in engine: handed the image alone, answered with the twin's pixels")
    {
        int asked = 0;
        core::RewriteEngine engine;
        engine.images = [&](const std::string& onePage) -> core::Result<core::EnginePixels> {
            ++asked;
            // What it is handed: a file of one page whose one image is the JBIG2 stream, byte for byte, and its globals.
            auto opened = pdf::cos::openWithRepair(onePage);
            REQUIRE(opened);
            CHECK(opened.value().usedOriginalXref);
            auto image = opened.value().table.fetch(4);
            REQUIRE(image);
            CHECK(image.value().object.get("Filter").text() == "JBIG2Decode");
            const std::string data(image.value().object.rawStreamData(opened.value().table.sourceOf(4)));
            CHECK((data == before.data(4) || data == before.data(5)));
            core::EnginePixels pixels;
            pixels.width = 400;
            pixels.height = 300;
            for (int y = 0; y < 300; ++y)
                for (int x = 0; x < 400; ++x)
                    pixels.grey.push_back(((static_cast<unsigned char>(twin[static_cast<std::size_t>(y * 50 + x / 8)]) >> (7 - x % 8)) & 1u) ? 255 : 0);
            return pixels;
        };
        const auto copy = made(source, options, engine);
        CHECK(asked == 2);
        Opened after(copy.file.bytes);
        const auto entries = entriesByObject(copy.report);
        int writtenCount = 0;
        for (const long long number : {4LL, 5LL}) {
            REQUIRE(entries.count(number) == 1);
            const QString key = entries.at(number)[0].key;
            INFO("object " << number << " " << key.toStdString() << " " << entries.at(number)[0].context.toStdString());
            // Written exactly when Group 4 is smaller than the JBIG2 stream; and then it holds the bitmap.
            auto g4 = pdf::cos::filters::ccittEncodeG4(twin, 400, 300, false);
            REQUIRE(g4);
            const bool smaller = g4.value().size() < before.data(number).size();
            CHECK(key == (smaller ? QStringLiteral("optimize.imageWritten") : QStringLiteral("optimize.imageKept")));
            if (smaller) {
                ++writtenCount;
                CHECK(after.decoded(number) == twin);
            } else {
                CHECK(after.data(number) == before.data(number));
            }
            std::cout << "optimize JBIG2 object " << number << ": " << before.data(number).size() << " bytes, Group 4 " << g4.value().size()
                      << " -- " << key.toStdString() << "\n";
        }
        CHECK(writtenCount >= 1);
    }
}

// ==========================================================================================
// A-51 -- each thing discarded, and nothing beside it
// ==========================================================================================

namespace {

// `copy` is `source` with things only TAKEN AWAY: a dictionary's entries a subset, each no wider; an array's items a
// subsequence; anything else equal.
bool narrower(const CosObject& copy, const CosObject& source)
{
    if (copy == source) return true;
    if (copy.isDictionary() && source.isDictionary() && copy.isStream() == source.isStream()) {
        for (const CosObject::Entry& entry : copy.entries()) {
            if (copy.isStream() && entry.key == "Length") continue;
            const CosObject* was = source.find(entry.key);
            if (was == nullptr || !narrower(entry.value, *was)) return false;
        }
        return true;
    }
    if (copy.isArray() && source.isArray()) {
        std::size_t at = 0;
        for (const CosObject& item : copy.items()) {
            while (at < source.items().size() && !(source.items()[at] == item)) ++at;
            if (at == source.items().size()) return false;
            ++at;
        }
        return true;
    }
    return false;
}

// What the source reaches from its catalog (and Info, unless gone) with `gone` taken away.
std::set<long long> reachWithout(pdf::cos::XrefTable& table, const std::set<long long>& gone, bool withInfo)
{
    std::set<long long> out;
    std::vector<long long> todo;
    for (const char* key : {"Root", "Info"}) {
        if (std::string(key) == "Info" && !withInfo) continue;
        const CosObject& value = table.trailer().get(key);
        if (value.isReference()) todo.push_back(value.reference().number);
    }
    while (!todo.empty()) {
        const long long number = todo.back();
        todo.pop_back();
        if (gone.count(number) != 0 || !out.insert(number).second) continue;
        auto fetched = table.fetch(number);
        if (!fetched) continue;
        const CosObject keep = fetched.value().object;
        std::vector<const CosObject*> stack{&keep};
        while (!stack.empty()) {
            const CosObject* v = stack.back();
            stack.pop_back();
            if (v->isReference()) todo.push_back(v->reference().number);
            for (const CosObject& item : v->items()) stack.push_back(&item);
            for (const CosObject::Entry& entry : v->entries())
                if (!(v->isStream() && entry.key == "Length")) stack.push_back(&entry.value);
        }
    }
    return out;
}

std::set<long long> numbers(const QJsonValue& value)
{
    std::set<long long> out;
    for (const QJsonValue& v : value.toArray()) out.insert(v.toInteger());
    return out;
}

} // namespace

TEST_CASE("optimize each discard of dead-weight takes its own and nothing beside it, with no reference left dangling", "[optimize][A-51]")
{
    const std::string source = read("export/dead-weight.pdf");
    const QJsonObject discard = label("export-dead-weight.json").value(QStringLiteral("discard")).toObject();
    struct Box {
        unsigned flag;
        const char* key;
        std::optional<core::SpaceCategory> emptied;   // a category that box leaves with no byte
    };
    const std::vector<Box> boxes{
        {core::DiscardFormFields, "formFields", core::SpaceCategory::FormFields},
        {core::DiscardScripts, "scripts", core::SpaceCategory::Scripts},
        {core::DiscardThumbnails, "thumbnails", core::SpaceCategory::Thumbnails},
        {core::DiscardAlternateImages, "alternateImages", std::nullopt},
        {core::DiscardLinks, "links", std::nullopt},
        {core::DiscardComments, "comments", std::nullopt},
        {core::DiscardBookmarks, "bookmarks", std::nullopt},
        {core::DiscardMetadata, "metadata", core::SpaceCategory::Metadata},
        {core::DiscardAttachments, "attachments", core::SpaceCategory::Attachments},
        {core::DiscardPrivateData, "privateData", std::nullopt},
        {core::DiscardStructureTree, "structureTree", core::SpaceCategory::StructureTree},
    };
    Opened before(source);
    for (const Box& box : boxes) {
        INFO(box.key);
        core::RewriteOptions options;
        options.optimize.discard = box.flag;
        const auto copy = made(source, options);
        Opened after(copy.file.bytes);
        const std::set<long long> reached = [&] {
            const std::vector<long long> r = pdf::cos::FullWriter::reachable(after.table());
            return std::set<long long>(r.begin(), r.end());
        }();
        const bool metadata = box.flag == core::DiscardMetadata;
        std::set<long long> gone;
        if (std::string(box.key) == "privateData") {
            CHECK_FALSE(after.object(10).has("PieceInfo"));
            CHECK_FALSE(after.object(11).has("PieceInfo"));
        } else {
            gone = numbers(discard.value(QLatin1String(box.key)));
            REQUIRE(!gone.empty());
            for (const long long n : gone) CHECK(reached.count(n) == 0);
        }
        if (metadata) CHECK_FALSE(after.table().trailer().has("Info"));
        // Nothing beside it: exactly what the source reaches with the box's objects taken away, each object no wider.
        CHECK(reached == reachWithout(before.table(), gone, !metadata));
        for (const long long n : reached) {
            INFO("object " << n);
            CosObject a = after.object(n);
            CosObject b = before.object(n);
            a.clearSpansRecursively();
            b.clearSpansRecursively();
            CHECK(narrower(a, b));
            if (a.isStream()) CHECK(after.data(n) == before.data(n));
            // No reference dangles.
            std::vector<const CosObject*> stack{&a};
            while (!stack.empty()) {
                const CosObject* v = stack.back();
                stack.pop_back();
                if (v->isReference()) CHECK(reached.count(v->reference().number) == 1);
                for (const CosObject& item : v->items()) stack.push_back(&item);
                for (const CosObject::Entry& entry : v->entries()) stack.push_back(&entry.value);
            }
        }
        const core::SpaceAudit audit = pdf::ops::SpaceAuditor::read(copy.file.bytes);
        if (box.emptied) CHECK(audit.of(*box.emptied) == 0);
        bool said = false;
        for (const core::RewriteEntry& e : copy.report.entries) said = said || e.key == QStringLiteral("optimize.discarded");
        CHECK(said);
    }
}

TEST_CASE("optimize the clean-up re-encodes the wasteful streams, balances the page tree and keeps every page's attributes",
          "[optimize][A-51]")
{
    const std::string source = read("export/dead-weight.pdf");
    const QJsonObject cleanUp = label("export-dead-weight.json").value(QStringLiteral("cleanUp")).toObject();
    core::RewriteOptions options;
    options.optimize.flateWasteful = true;
    options.optimize.balancePageTree = true;
    const auto copy = made(source, options);
    Opened before(source);
    Opened after(copy.file.bytes);
    // The two wasteful streams: Flate now, decoding to the same bytes.
    for (const QJsonValue& v : cleanUp.value(QStringLiteral("wastefulStreams")).toArray()) {
        const long long n = v.toObject().value(QStringLiteral("object")).toInteger();
        INFO("object " << n);
        const CosObject is = after.object(n);
        const CosObject& filter = is.get("Filter");
        CHECK((filter.isName() ? filter.text() : filter.items().at(0).text()) == "FlateDecode");
        CHECK(after.decoded(n) == before.decoded(n));
        CHECK(after.data(n).size() < before.data(n).size());
    }
    // The tree: every page one node down, in the same order, each reading what it read through its parents.
    const QJsonObject tree = cleanUp.value(QStringLiteral("pageTree")).toObject();
    const std::set<long long> pages = numbers(tree.value(QStringLiteral("pages")));
    auto walkBefore = pdf::ops::PageOps::walk(before.table());
    auto walkAfter = pdf::ops::PageOps::walk(after.table());
    REQUIRE(walkBefore);
    REQUIRE(walkAfter);
    REQUIRE(walkAfter.value().pages.size() == walkBefore.value().pages.size());
    auto shape = pdf::ops::PageOps::shape(after.table());
    REQUIRE(shape);
    CHECK(shape.value().nodes.size() == 1);
    for (std::size_t i = 0; i < walkAfter.value().pages.size(); ++i) {
        const auto& was = walkBefore.value().pages[i];
        const auto& is = walkAfter.value().pages[i];
        CHECK(was.number == is.number);
        CHECK(was.mediaBox == is.mediaBox);
        CHECK(was.effectiveRotate() == is.effectiveRotate());
        CHECK(pages.count(is.number) == 1);
    }
    bool said = false;
    for (const core::RewriteEntry& e : copy.report.entries)
        if (e.key == QStringLiteral("optimize.pageTreeBalanced")) said = e.context == QString::number(tree.value(QStringLiteral("depth")).toInteger());
    CHECK(said);
    // The old nodes are reached by nothing, and dropped.
    const std::vector<long long> reached = pdf::cos::FullWriter::reachable(after.table());
    for (const QJsonValue& node : tree.value(QStringLiteral("nodes")).toArray())
        if (node.toInteger() != shape.value().nodes[0].number) CHECK(std::count(reached.begin(), reached.end(), node.toInteger()) == 0);
    // And the superseded and unreachable bytes are gone with the plain rewrite.
    const core::SpaceAudit audit = pdf::ops::SpaceAuditor::read(copy.file.bytes);
    CHECK(audit.of(core::SpaceCategory::Superseded) == 0);
    CHECK(audit.of(core::SpaceCategory::Unreachable) == 0);
}

TEST_CASE("optimize every discard at once, every profile, over the corpus: each copy verified, the passes refused by nothing",
          "[optimize][A-51]")
{
    namespace fs = std::filesystem;
    int copies = 0;
    std::vector<std::string> failures;
    for (const auto& entry : fs::recursive_directory_iterator(RAWPAGE_CORPUS_DIR)) {
        if (!entry.is_regular_file() || entry.path().extension() != ".pdf") continue;
        const std::string relative = fs::relative(entry.path(), RAWPAGE_CORPUS_DIR).generic_string();
        if (relative.rfind("encrypted/", 0) == 0) continue;
        const std::string bytes = read(relative);
        if (!pdf::cos::openWithRepair(bytes)) continue;
        for (const Profile& profile : profiles()) {
            core::RewriteOptions options{true, false, false, 0};
            options.optimize = profile.options;
            options.optimize.discard = core::kDiscardAll;
            auto result = pdf::ops::DocumentRewriter::make(bytes, options);
            if (!result) {
                const QString key(result.error().messageKey);
                if (!key.startsWith(QStringLiteral("error.pdf."))) failures.push_back(relative + " " + profile.name + ": " + key.toStdString());
                continue;
            }
            if (const core::Status verified = pdf::ops::DocumentRewriter::verify(result.value().file.bytes, result.value(), options); !verified) {
                failures.push_back(relative + " " + profile.name + ": " + QString(verified.error().messageKey).toStdString() + " "
                                   + verified.error().context.toStdString());
                continue;
            }
            // Every page reads what it read -- its boxes, its turn and its resources, through whatever tree the clean-up
            // left: a rebuilt tree must have put on each page what its old nodes gave it.
            {
                auto before = pdf::cos::openWithRepair(bytes);
                auto after = pdf::cos::openWithRepair(result.value().file.bytes);
                REQUIRE(before);
                REQUIRE(after);
                auto pagesBefore = pdf::ops::PageOps::walk(before.value().table);
                auto pagesAfter = pdf::ops::PageOps::walk(after.value().table);
                if (pagesBefore && pagesAfter) {
                    bool same = pagesBefore.value().pages.size() == pagesAfter.value().pages.size();
                    for (std::size_t i = 0; same && i < pagesBefore.value().pages.size(); ++i) {
                        const auto& a = pagesBefore.value().pages[i];
                        const auto& b = pagesAfter.value().pages[i];
                        same = a.number == b.number && a.mediaBox == b.mediaBox && a.cropBox == b.cropBox && a.effectiveRotate() == b.effectiveRotate();
                        auto resources = [](pdf::cos::XrefTable& table, long long page) {
                            long long at = page;
                            for (int depth = 0; depth < 64 && at > 0; ++depth) {
                                auto fetched = table.fetch(at);
                                if (!fetched) return std::string("?");
                                if (const CosObject* held = fetched.value().object.find("Resources"))
                                    return held->isReference() ? "ref " + std::to_string(held->reference().number) : std::string("direct");
                                const CosObject& parent = fetched.value().object.get("Parent");
                                at = parent.isReference() ? parent.reference().number : -1;
                            }
                            return std::string("none");
                        };
                        same = same && resources(before.value().table, a.number) == resources(after.value().table, b.number);
                    }
                    if (!same) failures.push_back(relative + " " + profile.name + ": a page reads other boxes, turn or resources");
                }
            }
            ++copies;
            // Kept for `qpdf --check` in the portable-asan job (A-31), named so a damaged source's own damage is excused.
            std::string flat = relative;
            std::replace(flat.begin(), flat.end(), '/', '-');
            const QString dir = QStringLiteral(RAWPAGE_WRITTEN_DIR);
            REQUIRE(QDir().mkpath(dir));
            QFile kept(QDir(dir).filePath(QStringLiteral("optimize-%1-%2").arg(QLatin1String(profile.name), QString::fromStdString(flat))));
            REQUIRE(kept.open(QIODevice::WriteOnly | QIODevice::Truncate));
            kept.write(result.value().file.bytes.data(), static_cast<qint64>(result.value().file.bytes.size()));
        }
    }
    std::cout << "optimize everything: " << copies << " copies verified, " << failures.size() << " failures\n";
    for (const std::string& f : failures) UNSCOPED_INFO(f);
    CHECK(failures.empty());
    CHECK(copies > 400);
}

TEST_CASE("optimize the clean-up undoes a wasteful layer before an image codec and keeps the codec", "[optimize][A-51]")
{
    // No corpus stream has an ASCII or LZW layer IN FRONT OF an image codec, so one is made: `images-every-kind.pdf`'s
    // RGB JPEG (object 4) stored again behind ASCIIHex. The clean-up must undo the hex, write Flate, and keep DCT after it
    // with the JPEG's bytes as they were.
    const std::string source = read("export/images-every-kind.pdf");
    Opened before(source);
    const std::string jpeg = before.data(4);
    CosObject image = before.object(4);
    image.clearSpansRecursively();
    std::vector<CosObject::Entry> entries;
    for (const CosObject::Entry& e : image.entries())
        if (e.key != "Filter" && e.key != "Length") entries.push_back(e);
    entries.push_back({"Filter", CosObject::makeArray({CosObject::makeName("ASCIIHexDecode"), CosObject::makeName("DCTDecode")})});
    auto hexed = pdf::cos::filters::asciiHexEncode(jpeg);
    REQUIRE(hexed);
    pdf::cos::ObjectDelta delta(before.table());
    delta.replace(4, CosObject::makeStream(std::move(entries), pdf::cos::CosStreamData{}), std::string(hexed.value().begin(), hexed.value().end()));
    auto update = pdf::cos::IncrementalWriter::append(before.bytes, before.table(), delta);   // the buffer the table views
    REQUIRE(update);
    const std::string wasteful = before.bytes + update.value().bytes;

    core::RewriteOptions options;
    options.optimize.flateWasteful = true;
    const auto copy = made(wasteful, options);
    Opened after(copy.file.bytes);
    const CosObject is = after.object(4);
    const CosObject& filter = is.get("Filter");
    REQUIRE(filter.isArray());
    REQUIRE(filter.items().size() == 2);
    CHECK(filter.items()[0].text() == "FlateDecode");
    CHECK(filter.items()[1].text() == "DCTDecode");
    auto inflated = pdf::cos::filters::flateDecode(after.data(4));
    REQUIRE(inflated);
    CHECK(std::string(inflated.value().begin(), inflated.value().end()) == jpeg);
    CHECK(after.data(4).size() < hexed.value().size());
}
