// tst_exportops -- Stage 8 T12 (`Stage8-SaveExport-Plan.md` §6, D8-23): a document's own images exported as they are,
// headless. Guide case A-72's headless half (`Stage8-SaveExport-Testing-Guide.md` §5.14).
//
// THE ORACLE is the generator's LABEL of `export/images-every-kind.pdf` and `export/image-jbig2.pdf`: each image's stored
// bytes' SHA-256 (a JPEG or JPEG 2000 copied must be them, byte for byte) and its decoded samples' (a decoded image's file
// must hold them, read back by libpng and libtiff -- independent decoders -- and its soft mask's as its alpha).
//
// WHAT IT DOES NOT COVER (convention 19): the ENGINE's decoding -- here a stand-in answers JBIG2 with the Group 4 twin's
// samples and a spot colour with a flat grey, so this proves what the export does with an engine's answer and not that the
// engine gives it. `tests/render/tst_exportengine.cpp` decodes both through PDFium.

#include <catch2/catch_test_macros.hpp>

#include "SaveSession.h"
#include "core/export/ImageExport.h"
#include "pdf/ops/DocumentRewriter.h"
#include "pdf/ops/ExportOps.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>

#include <cstring>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include <png.h>
#include <tiffio.h>

#ifdef _WIN32
#include <windows.h>
#endif

using namespace rawpage;

namespace {

QJsonObject label(const char* name)
{
    return QJsonDocument::fromJson(tests::readAllBytes(QStringLiteral(RAWPAGE_CORPUS_DIR "/labels/") + QLatin1String(name))).object();
}

QString sha(const QByteArray& bytes) { return QString::fromLatin1(QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex()); }
QString sha(const std::vector<unsigned char>& bytes)
{
    return sha(QByteArray(reinterpret_cast<const char*>(bytes.data()), static_cast<qsizetype>(bytes.size())));
}

// Samples as stored: a PNG's rows (eight bits, its channels), or a TIFF's scanlines (one-bit rows packed, MinIsBlack).
struct Read {
    int width = 0;
    int height = 0;
    int channels = 0;
    std::vector<unsigned char> samples;
};

struct Memory {
    const QByteArray* bytes = nullptr;
    qsizetype at = 0;
};
void readMemory(png_structp png, png_bytep out, std::size_t length)
{
    auto* source = static_cast<Memory*>(png_get_io_ptr(png));
    if (source->at + static_cast<qsizetype>(length) > source->bytes->size()) png_error(png, "short");
    std::memcpy(out, source->bytes->constData() + source->at, length);
    source->at += static_cast<qsizetype>(length);
}

bool pngRows(png_structp png, png_infop info, Memory& source, Read& out)
{
    if (setjmp(png_jmpbuf(png)) != 0) return false;
    png_set_read_fn(png, &source, &readMemory);
    png_read_info(png, info);
    out.width = static_cast<int>(png_get_image_width(png, info));
    out.height = static_cast<int>(png_get_image_height(png, info));
    out.channels = png_get_channels(png, info);
    const std::size_t stride = png_get_rowbytes(png, info);
    out.samples.resize(stride * static_cast<std::size_t>(out.height));
    for (int y = 0; y < out.height; ++y) png_read_row(png, out.samples.data() + stride * static_cast<std::size_t>(y), nullptr);
    return true;
}

std::optional<Read> readPng(const QString& path)
{
    const QByteArray bytes = tests::readAllBytes(path);
    Memory source{&bytes, 0};
    png_structp png = png_create_read_struct(PNG_LIBPNG_VER_STRING, nullptr, nullptr, nullptr);
    png_infop info = png_create_info_struct(png);
    Read out;
    const bool ok = pngRows(png, info, source, out);
    png_destroy_read_struct(&png, &info, nullptr);
    if (!ok) return std::nullopt;
    return out;
}

std::optional<Read> readTiff(const QString& path)
{
    TIFF* tiff = TIFFOpen(QDir::toNativeSeparators(path).toLocal8Bit().constData(), "r");
    if (tiff == nullptr) return std::nullopt;
    std::uint32_t width = 0, height = 0;
    std::uint16_t samples = 0;
    TIFFGetField(tiff, TIFFTAG_IMAGEWIDTH, &width);
    TIFFGetField(tiff, TIFFTAG_IMAGELENGTH, &height);
    TIFFGetFieldDefaulted(tiff, TIFFTAG_SAMPLESPERPIXEL, &samples);
    Read out;
    out.width = static_cast<int>(width);
    out.height = static_cast<int>(height);
    out.channels = samples;
    const auto stride = static_cast<std::size_t>(TIFFScanlineSize(tiff));
    out.samples.resize(stride * height);
    for (std::uint32_t y = 0; y < height; ++y) TIFFReadScanline(tiff, out.samples.data() + stride * y, y, 0);
    TIFFClose(tiff);
    return out;
}

std::vector<unsigned char> channel(const Read& read, int which, int of)
{
    std::vector<unsigned char> out;
    for (std::size_t i = static_cast<std::size_t>(which); i < read.samples.size(); i += static_cast<std::size_t>(of)) out.push_back(read.samples[i]);
    return out;
}
std::vector<unsigned char> colourOf(const Read& read)   // the first three of four channels
{
    std::vector<unsigned char> out;
    for (std::size_t i = 0; i + 3 < read.samples.size(); i += 4) out.insert(out.end(), read.samples.begin() + static_cast<std::ptrdiff_t>(i), read.samples.begin() + static_cast<std::ptrdiff_t>(i + 3));
    return out;
}

struct Exported {
    core::EmbeddedImagesReport report;
    std::map<long long, const core::EmbeddedImage*> byObject;
};

core::Result<core::EmbeddedImagesReport> exportFrom(const char* relative, const QString& folder, const core::EngineImageDecoder& engine = {},
                                                    const core::EmbeddedImagesProgress& progress = {}, bool overwrite = false)
{
    auto source = pdf::ops::DocumentRewriter::Source::open(tests::readAllBytes(tests::corpusFile(relative)),
                                                           core::RewriteEngine{engine, {}, {}, {}});
    if (!source) return source.error();
    core::EmbeddedImagesRequest request;
    request.folder = folder;
    request.stem = QStringLiteral("images");
    request.overwrite = overwrite;
    return source.value()->exportImages(request, progress);
}

std::map<long long, core::EmbeddedImage> byObject(const core::EmbeddedImagesReport& report)
{
    std::map<long long, core::EmbeddedImage> out;
    for (const core::EmbeddedImage& image : report.images)
        if (!image.isInline) out[image.object] = image;
    return out;
}

} // namespace

TEST_CASE("exportops every image of images-every-kind is exported once, as it is, by its label", "[exportops][A-72]")
{
    QTemporaryDir dir;
    REQUIRE(dir.isValid());
    const auto made = exportFrom("export/images-every-kind.pdf", dir.path());
    REQUIRE(made);
    const core::EmbeddedImagesReport& report = made.value();
    CHECK(report.complete);
    CHECK_FALSE(report.cancelled);
    const auto images = byObject(report);
    const QJsonObject truth = label("export-images-every-kind.json");
    std::map<QString, QJsonObject> named;
    for (const QJsonValue& value : truth.value(QLatin1String("images")).toArray()) named[value.toObject().value(QLatin1String("name")).toString()] = value.toObject();
    const auto object = [&named](const char* name) { return named.at(QLatin1String(name)).value(QLatin1String("object")).toInteger(); };
    const auto file = [&dir](const core::EmbeddedImage& image) { return dir.filePath(image.file); };

    // A mask drawn by nothing is not an image of its own; every other object, once.
    CHECK(images.count(object("SoftMask")) == 0);
    CHECK(images.size() == named.size() - 1);
    // One inline image, decoded.
    int inlines = 0;
    for (const core::EmbeddedImage& image : report.images)
        if (image.isInline) {
            ++inlines;
            CHECK(image.how == core::EmbeddedImageHow::Decoded);
            const auto read = readPng(dir.filePath(image.file));
            REQUIRE(read);
            CHECK(sha(read->samples) == truth.value(QLatin1String("inline")).toArray()[0].toObject().value(QLatin1String("decodedSha256")).toString());
        }
    CHECK(inlines == 1);

    // JPEG and JPEG 2000 byte for byte.
    for (const char* name : {"DctRgb", "DctGrey", "Jpx"}) {
        INFO(name);
        const core::EmbeddedImage& image = images.at(object(name));
        CHECK(image.how == core::EmbeddedImageHow::Copied);
        CHECK(sha(tests::readAllBytes(file(image))) == named.at(QLatin1String(name)).value(QLatin1String("encodedSha256")).toString());
    }
    CHECK(images.at(object("DctRgb")).file.endsWith(QLatin1String(".jpg")));
    CHECK((images.at(object("Jpx")).file.endsWith(QLatin1String(".jp2")) || images.at(object("Jpx")).file.endsWith(QLatin1String(".j2k"))));
    // A CMYK JPEG with no Adobe marker states no colour a JPEG file can: decoded, its ink kept, as a TIFF.
    {
        const core::EmbeddedImage& cmyk = images.at(object("DctCmyk"));
        CHECK(cmyk.how == core::EmbeddedImageHow::Decoded);
        CHECK(cmyk.file.endsWith(QLatin1String(".tif")));
        const auto read = readTiff(file(cmyk));
        REQUIRE(read);
        CHECK(read->channels == 4);
        CHECK(read->width == 240);
    }
    // Decoded at their own size, their samples the label's.
    for (const char* name : {"FlateRgb", "IccRgb", "ColourKey"}) {
        INFO(name);
        const core::EmbeddedImage& image = images.at(object(name));
        CHECK(image.how == core::EmbeddedImageHow::Decoded);
        const auto read = readPng(file(image));
        REQUIRE(read);
        CHECK(read->channels == 3);
        CHECK(sha(read->samples) == named.at(QLatin1String(name)).value(QLatin1String("decodedSha256")).toString());
    }
    CHECK(images.at(object("ColourKey")).why == QLatin1String("maskNotKept"));
    // The palette expanded.
    {
        const auto read = readPng(file(images.at(object("Indexed"))));
        REQUIRE(read);
        CHECK(read->channels == 3);
        CHECK(read->width == 240);
    }
    // One bit, as TIFF, the decoded rows the label's: Group 4, Group 3 with K > 0, a stencil. The stencil's `/Decode [1 0]`
    // makes its 1s paint, so the file -- 1 white -- holds its rows turned over: turned back, they are the label's.
    for (const char* name : {"Group4", "Group3Mixed", "Stencil"}) {
        INFO(name);
        const core::EmbeddedImage& image = images.at(object(name));
        CHECK(image.how == core::EmbeddedImageHow::Decoded);
        CHECK(image.file.endsWith(QLatin1String(".tif")));
        auto read = readTiff(file(image));
        REQUIRE(read);
        if (QLatin1String(name) == QLatin1String("Stencil"))
            for (unsigned char& sample : read->samples) sample = static_cast<unsigned char>(~sample);
        CHECK(sha(read->samples) == named.at(QLatin1String(name)).value(QLatin1String("decodedSha256")).toString());
    }
    // A soft mask as alpha: the colour the image's, the alpha the mask's.
    {
        const auto read = readPng(file(images.at(object("Masked"))));
        REQUIRE(read);
        REQUIRE(read->channels == 4);
        CHECK(sha(colourOf(*read)) == named.at(QLatin1String("Masked")).value(QLatin1String("decodedSha256")).toString());
        CHECK(sha(channel(*read, 3, 4)) == named.at(QLatin1String("SoftMask")).value(QLatin1String("decodedSha256")).toString());
    }
    // A spot colour only the engine converts, and there is none: left, and said.
    CHECK(images.at(object("Separation")).how == core::EmbeddedImageHow::Left);
    CHECK(images.at(object("Separation")).why == QLatin1String("notDecoded"));
    // Each named by the first page drawing it: FlateRgb is drawn on pages 1 and 3, and written once, as page 1's.
    CHECK(images.at(object("FlateRgb")).page == 0);
    CHECK(images.at(object("FlateRgb")).file.startsWith(QLatin1String("images-p1-")));
    CHECK(images.at(object("Stencil")).file.startsWith(QLatin1String("images-p2-")));
    // Nothing in the folder but what the report names, and no part file.
    QStringList listed;
    for (const core::EmbeddedImage& image : report.images)
        if (!image.file.isEmpty()) listed << image.file;
    listed.sort();
    QStringList onDisk = QDir(dir.path()).entryList(QDir::Files, QDir::Name);
    CHECK(onDisk == listed);
    CHECK(report.written() == listed.size());
}

TEST_CASE("exportops JBIG2 and a spot colour come from the engine, and without one are left", "[exportops][A-72]")
{
    const QJsonObject truth = label("export-image-jbig2.json");
    std::map<QString, QJsonObject> named;
    for (const QJsonValue& value : truth.value(QLatin1String("images")).toArray()) named[value.toObject().value(QLatin1String("name")).toString()] = value.toObject();
    {
        QTemporaryDir dir;
        const auto made = exportFrom("export/image-jbig2.pdf", dir.path());
        REQUIRE(made);
        const auto images = byObject(made.value());
        CHECK(images.at(named.at(QStringLiteral("Jbig2Mmr")).value(QLatin1String("object")).toInteger()).how == core::EmbeddedImageHow::Left);
        CHECK(images.at(named.at(QStringLiteral("Jbig2Arith")).value(QLatin1String("object")).toInteger()).how == core::EmbeddedImageHow::Left);
        CHECK(images.at(named.at(QStringLiteral("Group4Twin")).value(QLatin1String("object")).toInteger()).how == core::EmbeddedImageHow::Decoded);
    }
    // A STAND-IN engine answering with the Group 4 twin's pixels, as grey: what the export writes of an engine's answer.
    QTemporaryDir dir;
    int asked = 0;
    core::EngineImageDecoder engine = [&asked](const std::string&) -> core::Result<core::EnginePixels> {
        ++asked;
        core::EnginePixels pixels;
        pixels.width = 400;
        pixels.height = 300;
        pixels.grey.assign(400u * 300u, 255);
        for (int y = 100; y < 200; ++y)
            for (int x = 100; x < 300; ++x) pixels.grey[static_cast<std::size_t>(y) * 400 + static_cast<std::size_t>(x)] = 0;
        return pixels;
    };
    const auto made = exportFrom("export/image-jbig2.pdf", dir.path(), engine);
    REQUIRE(made);
    CHECK(asked == 2);
    const auto images = byObject(made.value());
    for (const char* name : {"Jbig2Mmr", "Jbig2Arith"}) {
        const core::EmbeddedImage& image = images.at(named.at(QLatin1String(name)).value(QLatin1String("object")).toInteger());
        CHECK(image.how == core::EmbeddedImageHow::Engine);
        CHECK(image.file.endsWith(QLatin1String(".tif")));
        const auto read = readTiff(dir.filePath(image.file));
        REQUIRE(read);
        // The stand-in's black box, at one bit: row 150's first byte white, byte 20 (pixels 160 ... 167) black.
        const std::size_t stride = 50;
        CHECK(read->samples[150 * stride] == 0xFF);
        CHECK(read->samples[150 * stride + 20] == 0x00);
    }
}

TEST_CASE("exportops a folder holding one of the names writes nothing; asked, it replaces; cancelled, it keeps what it finished",
          "[exportops][A-73]")
{
    QTemporaryDir dir;
    // The names a first run writes.
    const auto first = exportFrom("export/images-every-kind.pdf", dir.path());
    REQUIRE(first);
    const QStringList written = QDir(dir.path()).entryList(QDir::Files, QDir::Name);
    REQUIRE(written.size() > 3);

    QTemporaryDir second;
    const QString taken = QDir(second.path()).filePath(written[2]);
    {
        QFile mine(taken);
        REQUIRE(mine.open(QIODevice::WriteOnly));
        mine.write("mine");
    }
    const auto refused = exportFrom("export/images-every-kind.pdf", second.path());
    REQUIRE_FALSE(refused);
    CHECK(QLatin1String(refused.error().messageKey) == QLatin1String("error.export.exists"));
    CHECK(refused.error().context == written[2]);
    CHECK(QDir(second.path()).entryList(QDir::Files) == QStringList{written[2]});
    CHECK(tests::readAllBytes(taken).toStdString() == "mine");
    const auto replaced = exportFrom("export/images-every-kind.pdf", second.path(), {}, {}, true);
    REQUIRE(replaced);
    CHECK(tests::readAllBytes(taken).toStdString() != "mine");

    QTemporaryDir third;
    int calls = 0;
    const auto cancelled = exportFrom("export/images-every-kind.pdf", third.path(), {}, [&calls](int done, int) {
        ++calls;
        return done < 3;
    });
    REQUIRE(cancelled);
    CHECK(cancelled.value().cancelled);
    CHECK(cancelled.value().images.size() == 3);
    CHECK(QDir(third.path()).entryList(QDir::Files).size() == cancelled.value().written());
    for (const QString& name : QDir(third.path()).entryList(QDir::Files)) CHECK_FALSE(name.endsWith(QLatin1String(".rawpage-part")));
}

TEST_CASE("exportops an encrypted document is refused by the first-party reader's key", "[exportops][A-72]")
{
    QTemporaryDir dir;
    const auto refused = exportFrom("encrypted/aes-128.pdf", dir.path());
    REQUIRE_FALSE(refused);
    CHECK(QLatin1String(refused.error().messageKey) == QLatin1String("error.pdf.encrypted"));
    CHECK(QDir(dir.path()).entryList(QDir::Files).isEmpty());
}

// =============================================================================================
// Stage 8 guide I-64 (`Deferred-Work.md` DW-6) -- A-161's headless half: the office scratch folder does not outlive its run
// =============================================================================================
//
// WHAT IT DOES NOT COVER (convention 19): Word, and the converter Word leaves running -- the bridge's ending of it is
// A-161's by-hand half (`tests/composition/tst_wordexportproduct.cpp`, `[A-88-cancel]`), on a machine with Word. Here a
// stand-in conversion stands in for Word, and a handle this case holds stands in for the converter's.

TEST_CASE("exportops the office scratch folder is gone after a conversion that wrote and one that failed", "[exportops][A-161][S8-I-64]")
{
    QTemporaryDir out;
    REQUIRE(out.isValid());
    for (const bool fails : {false, true}) {
        INFO("fails " << fails);
        auto source = pdf::ops::DocumentRewriter::Source::open(tests::readAllBytes(tests::corpusFile("ordinary/text-a4.pdf")), {});
        REQUIRE(source);
        QString folder;
        const core::Result<qint64> made = pdf::ops::ExportOps::convertThroughOffice(
            *source.value(),
            [&](const QString& pdf, const QString& output) -> core::Result<QString> {
                folder = QFileInfo(pdf).absolutePath();
                CHECK(QFileInfo(folder).fileName().startsWith(QLatin1String(pdf::ops::ExportOps::kOfficeScratchPrefix)));
                QFile written(output);
                REQUIRE(written.open(QIODevice::WriteOnly));
                written.write("converted");
                written.close();
                if (fails) return core::Error{core::ErrorCode::Cancelled, QLatin1String("error.office.cancelled"), QString()};
                return output;
            },
            out.filePath(QStringLiteral("made.docx")), true);
        CHECK(static_cast<bool>(made) == !fails);
        REQUIRE_FALSE(folder.isEmpty());
        CHECK_FALSE(QFileInfo::exists(folder));   // the copy, what the conversion wrote and the folder: all gone
    }
}

TEST_CASE("exportops the sweep removes office scratch folders older than its bound and nothing else", "[exportops][A-161][S8-I-64]")
{
    QTemporaryDir root;
    REQUIRE(root.isValid());
    const QDir dir(root.path());
    const auto make = [&](const QString& name, bool withFile) {
        REQUIRE(dir.mkpath(name));
        if (!withFile) return;
        QFile file(dir.filePath(name + QStringLiteral("/document.pdf")));
        REQUIRE(file.open(QIODevice::WriteOnly));
        file.write("%PDF-1.7");
    };
    make(QStringLiteral("RawPage-office-aaaaaa"), true);
    make(QStringLiteral("RawPage-office-bbbbbb"), false);
    make(QStringLiteral("Other-office-cccccc"), true);   // not RawPage's: never touched
    // THE CONTROL: nothing older than an hour ago, nothing removed -- a conversion now running keeps its folder.
    const QDateTime now = QDateTime::currentDateTime();
    CHECK(pdf::ops::ExportOps::sweepOfficeScratch(root.path(), now.addSecs(-pdf::ops::ExportOps::kOfficeScratchStaleSeconds)) == 0);
    CHECK(dir.exists(QStringLiteral("RawPage-office-aaaaaa")));
    CHECK(dir.exists(QStringLiteral("RawPage-office-bbbbbb")));
    // Every RawPage folder changed before the bound goes, with what it holds; the other stays.
    CHECK(pdf::ops::ExportOps::sweepOfficeScratch(root.path(), now.addSecs(60)) == 2);
    CHECK_FALSE(dir.exists(QStringLiteral("RawPage-office-aaaaaa")));
    CHECK_FALSE(dir.exists(QStringLiteral("RawPage-office-bbbbbb")));
    CHECK(dir.exists(QStringLiteral("Other-office-cccccc")));
#ifdef _WIN32
    // A FILE HELD OPEN, as the converter held the copy (I-64): the folder stays, and the next sweep takes it once let go.
    make(QStringLiteral("RawPage-office-held"), true);
    const QString held = QDir::toNativeSeparators(dir.filePath(QStringLiteral("RawPage-office-held/document.pdf")));
    HANDLE handle = CreateFileW(reinterpret_cast<const wchar_t*>(held.utf16()), GENERIC_READ, 0, nullptr, OPEN_EXISTING,
                                FILE_ATTRIBUTE_NORMAL, nullptr);
    REQUIRE(handle != INVALID_HANDLE_VALUE);
    CHECK(pdf::ops::ExportOps::sweepOfficeScratch(root.path(), QDateTime::currentDateTime().addSecs(60)) == 0);
    CHECK(QFileInfo::exists(dir.filePath(QStringLiteral("RawPage-office-held/document.pdf"))));
    CloseHandle(handle);
    CHECK(pdf::ops::ExportOps::sweepOfficeScratch(root.path(), QDateTime::currentDateTime().addSecs(60)) == 1);
    CHECK_FALSE(dir.exists(QStringLiteral("RawPage-office-held")));
#endif
}
