// tst_imagewriter -- Stage 8 T12 (`Stage8-SaveExport-Plan.md` §6, D8-22, D8-23): the picture encoders, headless. Guide
// cases A-70's and A-73's headless halves (`Stage8-SaveExport-Testing-Guide.md` §5.14).
//
// THE ORACLES are the libraries' own DECODERS -- libpng, libtiff and libjpeg-turbo reading what our writer wrote -- and,
// for BMP, a reader written here from the format's description, not from the writer. Each file is fed its rows in BANDS
// of unequal height, as an export feeds it, and compared with the source picture: RGB, PNG, BMP and TIFF pixel for
// pixel; grey as `core::greyOf`; black and white as the threshold of that grey; JPEG at quality 90 within a mean
// difference of 3 (the guide's §3.7); and the resolution read back as asked.
//
// WHAT IT DOES NOT COVER (convention 19): a page's pixels -- the picture here is synthetic. The rasterizer's bands written
// through the product and read by Pillow, an independent program, are `render.export.readback` (A-70's other half), and
// the engine's pages pixel for pixel are `tests/render/tst_exportengine.cpp`.

#include <catch2/catch_test_macros.hpp>

#include "core/backend.h"
#include "core/export/ImageExport.h"
#include "pdf/ops/ImageWriter.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>

#include <algorithm>
#include <cmath>
#include <csetjmp>
#include <cstring>
#include <optional>
#include <string>
#include <vector>

#include <png.h>
#include <tiffio.h>
extern "C" {
#include <jpeglib.h>
}

using namespace rawpage;
using core::ImageColour;
using core::ImageFormat;

namespace {

// A picture with smooth gradients and a few hard edges -- what a page holds, and what JPEG at 90 keeps within the bar.
core::RasterImage picture(int width, int height, int seed = 0)
{
    core::RasterImage image;
    image.width = width;
    image.height = height;
    image.bytesPerLine = width * 4 + 8;   // padded, as a rasterizer may pad
    image.pixels = QByteArray(static_cast<qsizetype>(image.bytesPerLine) * height, '\0');
    for (int y = 0; y < height; ++y) {
        auto* row = reinterpret_cast<unsigned char*>(image.pixels.data()) + static_cast<qsizetype>(y) * image.bytesPerLine;
        for (int x = 0; x < width; ++x) {
            const bool box = (x / 16 + y / 16 + seed) % 5 == 0;
            row[x * 4 + 0] = static_cast<unsigned char>(box ? 30 : (x * 255) / std::max(1, width - 1));          // B
            row[x * 4 + 1] = static_cast<unsigned char>(box ? 40 : (y * 255) / std::max(1, height - 1));         // G
            row[x * 4 + 2] = static_cast<unsigned char>(box ? 200 : ((x + y + seed * 7) * 255) / std::max(1, width + height));   // R
            row[x * 4 + 3] = 255;
        }
    }
    return image;
}

core::RasterImage rowsOf(const core::RasterImage& image, int first, int count)
{
    core::RasterImage out;
    out.width = image.width;
    out.height = count;
    out.bytesPerLine = image.bytesPerLine;
    out.pixels = image.pixels.mid(static_cast<qsizetype>(first) * image.bytesPerLine, static_cast<qsizetype>(count) * image.bytesPerLine);
    return out;
}

// Written in bands of 1, 7, 13, ... rows, as unequal as an export's last band.
void feed(core::ImageFileWriter& writer, const core::RasterImage& image)
{
    REQUIRE(writer.beginPage(image.width, image.height));
    int row = 0;
    int band = 1;
    while (row < image.height) {
        const int count = std::min(band, image.height - row);
        REQUIRE(writer.writeRows(rowsOf(image, row, count)));
        row += count;
        band += 6;
    }
    REQUIRE(writer.endPage());
}

// What a page becomes, by the header's rule: three channels, one grey, or one of 0 and 255.
std::vector<unsigned char> expected(const core::RasterImage& image, ImageColour colour, int threshold = 128)
{
    std::vector<unsigned char> out;
    for (int y = 0; y < image.height; ++y) {
        const auto* row = reinterpret_cast<const unsigned char*>(image.pixels.constData()) + static_cast<qsizetype>(y) * image.bytesPerLine;
        for (int x = 0; x < image.width; ++x) {
            const unsigned char grey = core::greyOf(row[x * 4 + 2], row[x * 4 + 1], row[x * 4]);
            if (colour == ImageColour::Rgb) {
                out.push_back(row[x * 4 + 2]);
                out.push_back(row[x * 4 + 1]);
                out.push_back(row[x * 4]);
            } else if (colour == ImageColour::Grey) {
                out.push_back(grey);
            } else {
                out.push_back(grey >= threshold ? 255 : 0);
            }
        }
    }
    return out;
}

struct Decoded {
    int width = 0;
    int height = 0;
    int channels = 0;                    // 1 or 3 (4 for CMYK, 2 and 4 with alpha)
    std::vector<unsigned char> pixels;   // eight bits a sample; one bit expanded to 0 and 255
    double dpi = 0.0;
    int bits = 8;                        // as stored
    int pages = 1;
};

QByteArray fileBytes(const QString& path)
{
    QFile file(path);
    REQUIRE(file.open(QIODevice::ReadOnly));
    return file.readAll();
}

// --- libpng, reading --------------------------------------------------------------------------
struct PngRead {
    const QByteArray* bytes = nullptr;
    qsizetype at = 0;
};
void pngReadData(png_structp png, png_bytep out, std::size_t length)
{
    auto* source = static_cast<PngRead*>(png_get_io_ptr(png));
    if (source->at + static_cast<qsizetype>(length) > source->bytes->size()) png_error(png, "short");
    std::memcpy(out, source->bytes->constData() + source->at, length);
    source->at += static_cast<qsizetype>(length);
}
bool pngDecode(png_structp png, png_infop info, PngRead& source, Decoded& out)
{
    if (setjmp(png_jmpbuf(png)) != 0) return false;
    png_set_read_fn(png, &source, &pngReadData);
    png_read_info(png, info);
    out.width = static_cast<int>(png_get_image_width(png, info));
    out.height = static_cast<int>(png_get_image_height(png, info));
    out.bits = png_get_bit_depth(png, info);
    png_uint_32 xppm = 0, yppm = 0;
    int unit = 0;
    if (png_get_pHYs(png, info, &xppm, &yppm, &unit) != 0 && unit == PNG_RESOLUTION_METER) out.dpi = xppm * 0.0254;
    png_set_expand_gray_1_2_4_to_8(png);
    png_set_strip_16(png);
    png_read_update_info(png, info);
    out.channels = png_get_channels(png, info);
    out.pixels.resize(static_cast<std::size_t>(out.width) * static_cast<std::size_t>(out.height) * static_cast<std::size_t>(out.channels));
    for (int y = 0; y < out.height; ++y)
        png_read_row(png, out.pixels.data() + static_cast<std::size_t>(y) * static_cast<std::size_t>(out.width) * static_cast<std::size_t>(out.channels), nullptr);
    return true;
}
std::optional<Decoded> readPng(const QString& path)
{
    const QByteArray bytes = fileBytes(path);
    PngRead source{&bytes, 0};
    png_structp png = png_create_read_struct(PNG_LIBPNG_VER_STRING, nullptr, nullptr, nullptr);
    png_infop info = png_create_info_struct(png);
    Decoded out;
    const bool ok = pngDecode(png, info, source, out);
    png_destroy_read_struct(&png, &info, nullptr);
    if (!ok) return std::nullopt;
    return out;
}

// --- libjpeg, reading --------------------------------------------------------------------------
struct JpegReadError {
    jpeg_error_mgr base;
    std::jmp_buf escape;
};
void jpegReadExit(j_common_ptr info) { std::longjmp(reinterpret_cast<JpegReadError*>(info->err)->escape, 1); }
// `samplingH` is read BEFORE `jpeg_finish_decompress`: libjpeg frees `comp_info` with the image's pool there, and
// reading it after was a use-after-free that only CI's ASan saw (Stage 8 guide I-29).
bool jpegDecode(jpeg_decompress_struct& reader, JpegReadError& error, const QByteArray& bytes, Decoded& out, int* samplingH)
{
    if (setjmp(error.escape) != 0) return false;
    jpeg_create_decompress(&reader);
    jpeg_mem_src(&reader, reinterpret_cast<const unsigned char*>(bytes.constData()), static_cast<unsigned long>(bytes.size()));
    jpeg_read_header(&reader, TRUE);
    jpeg_start_decompress(&reader);
    if (samplingH != nullptr && reader.num_components > 0) *samplingH = reader.comp_info[0].h_samp_factor;
    out.width = static_cast<int>(reader.output_width);
    out.height = static_cast<int>(reader.output_height);
    out.channels = reader.output_components;
    out.dpi = reader.density_unit == 1 ? reader.X_density : 0.0;
    out.pixels.resize(static_cast<std::size_t>(out.width) * static_cast<std::size_t>(out.height) * static_cast<std::size_t>(out.channels));
    while (reader.output_scanline < reader.output_height) {
        JSAMPROW row = out.pixels.data() + static_cast<std::size_t>(reader.output_scanline) * static_cast<std::size_t>(out.width) * static_cast<std::size_t>(out.channels);
        jpeg_read_scanlines(&reader, &row, 1);
    }
    jpeg_finish_decompress(&reader);
    return true;
}
std::optional<Decoded> readJpeg(const QString& path, int* samplingH = nullptr)
{
    const QByteArray bytes = fileBytes(path);
    jpeg_decompress_struct reader{};
    JpegReadError error{};
    reader.err = jpeg_std_error(&error.base);
    error.base.error_exit = &jpegReadExit;
    Decoded out;
    const bool ok = jpegDecode(reader, error, bytes, out, samplingH);
    jpeg_destroy_decompress(&reader);
    if (!ok) return std::nullopt;
    return out;
}

// --- libtiff, reading (every page; `page` picks the one returned) -------------------------------
std::optional<Decoded> readTiff(const QString& path, int page = 0)
{
    TIFFSetWarningHandler(nullptr);
    TIFF* tiff = TIFFOpen(QDir::toNativeSeparators(path).toLocal8Bit().constData(), "r");
    if (tiff == nullptr) return std::nullopt;
    Decoded out;
    out.pages = TIFFNumberOfDirectories(tiff);
    if (TIFFSetDirectory(tiff, static_cast<tdir_t>(page)) != 1) {
        TIFFClose(tiff);
        return std::nullopt;
    }
    std::uint32_t width = 0, height = 0;
    std::uint16_t bits = 0, samples = 0, unit = 0, photometric = 0;
    float xres = 0.0f;
    TIFFGetField(tiff, TIFFTAG_IMAGEWIDTH, &width);
    TIFFGetField(tiff, TIFFTAG_IMAGELENGTH, &height);
    TIFFGetFieldDefaulted(tiff, TIFFTAG_BITSPERSAMPLE, &bits);
    TIFFGetFieldDefaulted(tiff, TIFFTAG_SAMPLESPERPIXEL, &samples);
    TIFFGetField(tiff, TIFFTAG_PHOTOMETRIC, &photometric);
    if (TIFFGetField(tiff, TIFFTAG_XRESOLUTION, &xres) == 1 && TIFFGetFieldDefaulted(tiff, TIFFTAG_RESOLUTIONUNIT, &unit) == 1 && unit == RESUNIT_INCH)
        out.dpi = xres;
    out.width = static_cast<int>(width);
    out.height = static_cast<int>(height);
    out.channels = samples;
    out.bits = bits;
    std::vector<unsigned char> line(static_cast<std::size_t>(TIFFScanlineSize(tiff)));
    out.pixels.reserve(static_cast<std::size_t>(width) * height * samples);
    for (std::uint32_t y = 0; y < height; ++y) {
        if (TIFFReadScanline(tiff, line.data(), y, 0) != 1) {
            TIFFClose(tiff);
            return std::nullopt;
        }
        for (std::uint32_t x = 0; x < width * samples; ++x) {
            if (bits == 1) {
                const bool one = (line[x / 8] >> (7 - x % 8)) & 1;
                const bool white = photometric == PHOTOMETRIC_MINISWHITE ? !one : one;
                out.pixels.push_back(white ? 255 : 0);
            } else {
                out.pixels.push_back(line[x]);
            }
        }
    }
    TIFFClose(tiff);
    return out;
}

// --- BMP, read from the format's description ---------------------------------------------------
std::uint32_t le32(const QByteArray& b, int at)
{
    return static_cast<std::uint32_t>(static_cast<unsigned char>(b[at])) | (static_cast<std::uint32_t>(static_cast<unsigned char>(b[at + 1])) << 8)
           | (static_cast<std::uint32_t>(static_cast<unsigned char>(b[at + 2])) << 16) | (static_cast<std::uint32_t>(static_cast<unsigned char>(b[at + 3])) << 24);
}
std::optional<Decoded> readBmp(const QString& path)
{
    const QByteArray b = fileBytes(path);
    if (b.size() < 54 || b[0] != 'B' || b[1] != 'M') return std::nullopt;
    Decoded out;
    const std::uint32_t offset = le32(b, 10);
    out.width = static_cast<int>(le32(b, 18));
    const auto rawHeight = static_cast<std::int32_t>(le32(b, 22));
    const bool topDown = rawHeight < 0;
    out.height = std::abs(rawHeight);
    const int bits = static_cast<unsigned char>(b[28]) | (static_cast<unsigned char>(b[29]) << 8);
    out.bits = bits;
    out.dpi = le32(b, 38) * 0.0254;
    out.channels = bits == 24 ? 3 : 1;
    const int stride = ((out.width * bits + 31) / 32) * 4;
    for (int y = 0; y < out.height; ++y) {
        const int fileRow = topDown ? y : out.height - 1 - y;
        const char* row = b.constData() + offset + static_cast<qsizetype>(fileRow) * stride;
        for (int x = 0; x < out.width; ++x) {
            if (bits == 24) {
                out.pixels.push_back(static_cast<unsigned char>(row[x * 3 + 2]));
                out.pixels.push_back(static_cast<unsigned char>(row[x * 3 + 1]));
                out.pixels.push_back(static_cast<unsigned char>(row[x * 3]));
            } else {
                const int index = bits == 8 ? static_cast<unsigned char>(row[x]) : (static_cast<unsigned char>(row[x / 8]) >> (7 - x % 8)) & 1;
                const int colours = static_cast<int>(le32(b, 46));
                REQUIRE(index < colours);
                out.pixels.push_back(static_cast<unsigned char>(b[54 + index * 4]));   // the palette's blue, which is its grey
            }
        }
    }
    return out;
}

std::optional<Decoded> readBack(const QString& path, ImageFormat format)
{
    switch (format) {
    case ImageFormat::Png: return readPng(path);
    case ImageFormat::Jpeg: return readJpeg(path);
    case ImageFormat::Bmp: return readBmp(path);
    case ImageFormat::Tiff: return readTiff(path);
    }
    return std::nullopt;
}

// How many samples of `a` differ from `b`'s, or -1 for vectors of different lengths. A CHECK on two vectors of a million
// samples prints them all, and the reporter died doing so (found by T12's planted controls, CLAUDE.md -> Traps): a count says
// as much and prints one number.
long long differing(const std::vector<unsigned char>& a, const std::vector<unsigned char>& b)
{
    if (a.size() != b.size()) return -1;
    long long count = 0;
    for (std::size_t i = 0; i < a.size(); ++i) count += a[i] != b[i] ? 1 : 0;
    return count;
}

double meanDifference(const std::vector<unsigned char>& a, const std::vector<unsigned char>& b)
{
    if (a.size() != b.size() || a.empty()) return 1e9;
    double sum = 0.0;
    for (std::size_t i = 0; i < a.size(); ++i) sum += std::abs(static_cast<int>(a[i]) - static_cast<int>(b[i]));
    return sum / static_cast<double>(a.size());
}

QString name(ImageFormat format, ImageColour colour, int dpi)
{
    return QStringLiteral("p-%1-%2-%3%4")
        .arg(QLatin1String(core::imageFormatName(format).data()))
        .arg(QLatin1String(core::imageColourName(colour).data()))
        .arg(dpi)
        .arg(QLatin1String(core::imageFormatSuffix(format).data()));
}

} // namespace

TEST_CASE("imagewriter every format and colour reads back as written with its resolution", "[imagewriter][A-70]")
{
    QTemporaryDir dir;
    REQUIRE(dir.isValid());
    const core::RasterImage source = picture(97, 61);
    int files = 0;
    for (const ImageFormat format : core::kImageFormats) {
        for (const ImageColour colour : core::kImageColours) {
            for (const int dpi : {72, 150, 300, 600}) {
                const QString path = dir.filePath(name(format, colour, dpi));
                INFO(path.toStdString());
                core::ImageEncoding encoding;
                encoding.format = format;
                encoding.colour = colour;
                encoding.dpi = dpi;
                auto writer = pdf::ops::ImageWriter::open(path, encoding, false);
                REQUIRE(writer);
                feed(*writer.value(), source);
                const auto size = writer.value()->finish();
                REQUIRE(size);
                CHECK(size.value() == QFileInfo(path).size());
                CHECK_FALSE(QFileInfo::exists(pdf::ops::ImageWriter::partName(path)));
                const std::optional<Decoded> back = readBack(path, format);
                REQUIRE(back);
                CHECK(back->width == source.width);
                CHECK(back->height == source.height);
                CHECK(std::lround(back->dpi) == dpi);
                const std::vector<unsigned char> want = expected(source, colour);
                CHECK(back->channels == (colour == ImageColour::Rgb ? 3 : 1));
                if (format == ImageFormat::Jpeg) {
                    CHECK(meanDifference(back->pixels, want) <= 3.0);
                } else {
                    CHECK(differing(back->pixels, want) == 0);
                    // One bit stored where the format holds it, and eight where it does not.
                    if (colour == ImageColour::BlackWhite) CHECK(back->bits == 1);
                }
                ++files;
            }
        }
    }
    CHECK(files == 48);
}

TEST_CASE("imagewriter a JPEG is written 4:4:4 at the quality asked", "[imagewriter][A-70]")
{
    QTemporaryDir dir;
    const core::RasterImage source = picture(64, 40, 3);
    const QString path = dir.filePath(QStringLiteral("q.jpg"));
    core::ImageEncoding encoding;
    encoding.format = ImageFormat::Jpeg;
    auto writer = pdf::ops::ImageWriter::open(path, encoding, false);
    REQUIRE(writer);
    feed(*writer.value(), source);
    REQUIRE(writer.value()->finish());
    int sampling = 0;
    REQUIRE(readJpeg(path, &sampling));
    CHECK(sampling == 1);
}

TEST_CASE("imagewriter black and white by threshold is the threshold of the grey, at any threshold", "[imagewriter][A-70]")
{
    QTemporaryDir dir;
    const core::RasterImage source = picture(50, 30, 1);
    for (const int threshold : {1, 64, 128, 200, 255}) {
        const QString path = dir.filePath(QStringLiteral("t%1.png").arg(threshold));
        core::ImageEncoding encoding;
        encoding.colour = ImageColour::BlackWhite;
        encoding.threshold = threshold;
        auto writer = pdf::ops::ImageWriter::open(path, encoding, false);
        REQUIRE(writer);
        feed(*writer.value(), source);
        REQUIRE(writer.value()->finish());
        const auto back = readPng(path);
        REQUIRE(back);
        CHECK(differing(back->pixels, expected(source, ImageColour::BlackWhite, threshold)) == 0);
    }
}

TEST_CASE("imagewriter error diffusion keeps the average and does not see the bands", "[imagewriter][A-70]")
{
    QTemporaryDir dir;
    // A flat grey of 77: by threshold all black; diffused about 30 % white.
    core::RasterImage flat = picture(80, 60);
    for (qsizetype i = 0; i < flat.pixels.size(); i += 4) {
        if ((i % flat.bytesPerLine) >= flat.width * 4) continue;
        flat.pixels[i] = flat.pixels[i + 1] = flat.pixels[i + 2] = static_cast<char>(77);
    }
    core::ImageEncoding encoding;
    encoding.colour = ImageColour::BlackWhite;
    encoding.monochrome = core::Monochrome::Diffusion;
    const QString banded = dir.filePath(QStringLiteral("banded.png"));
    auto writer = pdf::ops::ImageWriter::open(banded, encoding, false);
    REQUIRE(writer);
    feed(*writer.value(), flat);
    REQUIRE(writer.value()->finish());
    const QString whole = dir.filePath(QStringLiteral("whole.png"));
    auto one = pdf::ops::ImageWriter::open(whole, encoding, false);
    REQUIRE(one);
    REQUIRE(one.value()->beginPage(flat.width, flat.height));
    REQUIRE(one.value()->writeRows(flat));
    REQUIRE(one.value()->endPage());
    REQUIRE(one.value()->finish());
    const auto a = readPng(banded);
    const auto b = readPng(whole);
    REQUIRE(a);
    REQUIRE(b);
    CHECK(differing(a->pixels, b->pixels) == 0);
    const double white = static_cast<double>(std::count(a->pixels.begin(), a->pixels.end(), 255)) / static_cast<double>(a->pixels.size());
    CHECK(std::abs(white - 77.0 / 255.0) < 0.02);
    // The control: by threshold the same grey is all black -- so the average above is diffusion's, not the picture's.
    encoding.monochrome = core::Monochrome::Threshold;
    const QString thresholded = dir.filePath(QStringLiteral("threshold.png"));
    auto plain = pdf::ops::ImageWriter::open(thresholded, encoding, false);
    REQUIRE(plain);
    feed(*plain.value(), flat);
    REQUIRE(plain.value()->finish());
    const auto c = readPng(thresholded);
    REQUIRE(c);
    CHECK(std::count(c->pixels.begin(), c->pixels.end(), 255) == 0);
}

TEST_CASE("imagewriter a multi-page TIFF holds its pages in order, each its own size", "[imagewriter][A-70]")
{
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("pages.tif"));
    core::ImageEncoding encoding;
    encoding.format = ImageFormat::Tiff;
    encoding.dpi = 300;
    auto writer = pdf::ops::ImageWriter::open(path, encoding, false);
    REQUIRE(writer);
    const std::vector<core::RasterImage> pages{picture(40, 30, 0), picture(30, 50, 1), picture(70, 20, 2)};
    for (const core::RasterImage& page : pages) feed(*writer.value(), page);
    REQUIRE(writer.value()->finish());
    for (int i = 0; i < 3; ++i) {
        const auto back = readTiff(path, i);
        REQUIRE(back);
        CHECK(back->pages == 3);
        CHECK(back->width == pages[static_cast<std::size_t>(i)].width);
        CHECK(back->height == pages[static_cast<std::size_t>(i)].height);
        CHECK(differing(back->pixels, expected(pages[static_cast<std::size_t>(i)], ImageColour::Rgb)) == 0);
        CHECK(std::lround(back->dpi) == 300);
    }
}

TEST_CASE("imagewriter nothing is left half-written, and nothing is overwritten unasked", "[imagewriter][A-73]")
{
    QTemporaryDir dir;
    const core::RasterImage source = picture(20, 20);
    const QString path = dir.filePath(QStringLiteral("a.png"));
    core::ImageEncoding encoding;

    // Abandoned, and destroyed unfinished: no file, no part file.
    {
        auto writer = pdf::ops::ImageWriter::open(path, encoding, false);
        REQUIRE(writer);
        REQUIRE(writer.value()->beginPage(20, 20));
        REQUIRE(writer.value()->writeRows(rowsOf(source, 0, 7)));
        CHECK(QFileInfo::exists(pdf::ops::ImageWriter::partName(path)));
        CHECK_FALSE(QFileInfo::exists(path));
    }
    CHECK_FALSE(QFileInfo::exists(pdf::ops::ImageWriter::partName(path)));
    CHECK_FALSE(QFileInfo::exists(path));
    {
        auto writer = pdf::ops::ImageWriter::open(path, encoding, false);
        REQUIRE(writer);
        feed(*writer.value(), source);
        writer.value()->abandon();
        CHECK_FALSE(writer.value()->finish());
    }
    CHECK(QDir(dir.path()).entryList(QDir::Files).isEmpty());

    // An existing file: refused unless asked, and replaced when asked.
    {
        QFile mine(path);
        REQUIRE(mine.open(QIODevice::WriteOnly));
        mine.write("mine");
    }
    const auto refused = pdf::ops::ImageWriter::open(path, encoding, false);
    REQUIRE_FALSE(refused);
    CHECK(QLatin1String(refused.error().messageKey) == QLatin1String("error.export.exists"));
    CHECK(fileBytes(path).toStdString() == "mine");
    // ... and checked again at `finish`: a file appearing while it was written is not replaced.
    const QString later = dir.filePath(QStringLiteral("b.png"));
    {
        auto writer = pdf::ops::ImageWriter::open(later, encoding, false);
        REQUIRE(writer);
        feed(*writer.value(), source);
        QFile appeared(later);
        REQUIRE(appeared.open(QIODevice::WriteOnly));
        appeared.write("theirs");
        appeared.close();
        const auto finished = writer.value()->finish();
        REQUIRE_FALSE(finished);
        CHECK(QLatin1String(finished.error().messageKey) == QLatin1String("error.export.exists"));
        CHECK(fileBytes(later).toStdString() == "theirs");
        CHECK_FALSE(QFileInfo::exists(pdf::ops::ImageWriter::partName(later)));
    }
    auto replacing = pdf::ops::ImageWriter::open(path, encoding, true);
    REQUIRE(replacing);
    feed(*replacing.value(), source);
    REQUIRE(replacing.value()->finish());
    REQUIRE(readPng(path));

    // What a writer refuses: a second page but in a TIFF, rows of another width, a JPEG past its limit, a short page.
    auto png = pdf::ops::ImageWriter::open(dir.filePath(QStringLiteral("c.png")), encoding, false);
    REQUIRE(png);
    feed(*png.value(), source);
    const auto second = png.value()->beginPage(20, 20);
    REQUIRE_FALSE(second);
    CHECK(QLatin1String(second.error().messageKey) == QLatin1String("error.export.onePage"));
    auto narrow = pdf::ops::ImageWriter::open(dir.filePath(QStringLiteral("d.png")), encoding, false);
    REQUIRE(narrow);
    REQUIRE(narrow.value()->beginPage(21, 20));
    CHECK_FALSE(narrow.value()->writeRows(source));
    core::ImageEncoding jpeg;
    jpeg.format = ImageFormat::Jpeg;
    auto huge = pdf::ops::ImageWriter::open(dir.filePath(QStringLiteral("e.jpg")), jpeg, false);
    REQUIRE(huge);
    const auto tooLarge = huge.value()->beginPage(pdf::ops::ImageWriter::kMaxJpegSide + 1, 10);
    REQUIRE_FALSE(tooLarge);
    CHECK(QLatin1String(tooLarge.error().messageKey) == QLatin1String("error.export.tooLarge"));
    auto shortPage = pdf::ops::ImageWriter::open(dir.filePath(QStringLiteral("f.png")), encoding, false);
    REQUIRE(shortPage);
    REQUIRE(shortPage.value()->beginPage(20, 20));
    REQUIRE(shortPage.value()->writeRows(rowsOf(source, 0, 19)));
    CHECK_FALSE(shortPage.value()->endPage());
}

TEST_CASE("imagewriter a decoded image is written whole: grey, alpha and RGB as PNG, CMYK and one bit as TIFF", "[imagewriter][A-72]")
{
    QTemporaryDir dir;
    using Kind = pdf::ops::ImageWriter::Samples::Kind;
    for (const Kind kind : {Kind::Grey, Kind::GreyAlpha, Kind::Rgb, Kind::Rgba, Kind::Cmyk, Kind::Bits}) {
        pdf::ops::ImageWriter::Samples samples;
        samples.kind = kind;
        samples.width = 13;
        samples.height = 9;
        const std::size_t stride = pdf::ops::ImageWriter::rowBytes(samples);
        for (std::size_t i = 0; i < stride * 9; ++i) samples.data.push_back(static_cast<unsigned char>((i * 37 + 11) & 0xFF));
        if (kind == Kind::Bits)   // the bits past the width are padding, and nobody reads them back
            for (int y = 0; y < 9; ++y) samples.data[static_cast<std::size_t>(y) * stride + 1] &= 0xF8;
        const bool tiff = pdf::ops::ImageWriter::writesTiff(kind);
        const QString path = dir.filePath(QStringLiteral("s%1%2").arg(static_cast<int>(kind)).arg(tiff ? ".tif" : ".png"));
        INFO(path.toStdString());
        const auto written = pdf::ops::ImageWriter::writeSamples(path, samples, false);
        REQUIRE(written);
        CHECK(written.value() == QFileInfo(path).size());
        const auto back = tiff ? readTiff(path) : readPng(path);
        REQUIRE(back);
        CHECK(back->width == 13);
        CHECK(back->height == 9);
        if (kind == Kind::Bits) {
            for (int y = 0; y < 9; ++y)
                for (int x = 0; x < 13; ++x) {
                    const bool white = (samples.data[static_cast<std::size_t>(y) * stride + static_cast<std::size_t>(x) / 8] >> (7 - x % 8)) & 1;
                    CHECK(back->pixels[static_cast<std::size_t>(y) * 13 + static_cast<std::size_t>(x)] == (white ? 255 : 0));
                }
        } else {
            CHECK(differing(back->pixels, samples.data) == 0);
        }
        const auto again = pdf::ops::ImageWriter::writeSamples(path, samples, false);
        REQUIRE_FALSE(again);
        CHECK(QLatin1String(again.error().messageKey) == QLatin1String("error.export.exists"));
    }
}
