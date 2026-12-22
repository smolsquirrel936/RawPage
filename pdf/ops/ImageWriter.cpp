#include "pdf/ops/ImageWriter.h"

#include "core/backend.h"

#include <QBuffer>
#include <QFile>
#include <QFileInfo>

#include <png.h>
#include <tiffio.h>

#include <algorithm>
#include <cmath>
#include <csetjmp>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <vector>

#include <jpeglib.h>
#include <jerror.h>

namespace rawpage::pdf::ops {
namespace {

core::Error writeFailed(const QString& path, const char* why = nullptr)
{
    return core::Error{core::ErrorCode::IoFailure, QLatin1String("error.export.writeFailed"),
                       why != nullptr && why[0] != '\0' ? QStringLiteral("%1 (%2)").arg(path, QString::fromLocal8Bit(why)) : path};
}

core::Error badRows(const char* why)
{
    return core::Error{core::ErrorCode::InvalidArgument, QLatin1String("error.export.badRows"), QString::fromLatin1(why)};
}

unsigned pixelsPerMetre(int dpi)
{
    return static_cast<unsigned>(std::lround(static_cast<double>(dpi) / 0.0254));
}

// ---------------------------------------------------------------------------------------------
// ONE ROW OF BGRA AS THE FILE WANTS IT -- `ImageExport.h`'s formula, threshold and diffusion
// ---------------------------------------------------------------------------------------------
class RowConverter {
public:
    enum class Kind { Rgb, Grey, Bits };

    void begin(int width, const core::ImageEncoding& encoding, bool bitsAllowed)
    {
        width_ = width;
        encoding_ = encoding;
        kind_ = encoding.colour == core::ImageColour::Rgb ? Kind::Rgb
                : encoding.colour == core::ImageColour::Grey || !bitsAllowed ? Kind::Grey
                                                                             : Kind::Bits;
        current_.assign(static_cast<std::size_t>(width) + 2, 0);
        next_.assign(static_cast<std::size_t>(width) + 2, 0);
        out_.assign(rowBytes(), 0);
    }

    Kind kind() const noexcept { return kind_; }
    std::size_t rowBytes() const noexcept
    {
        const auto width = static_cast<std::size_t>(width_);
        return kind_ == Kind::Rgb ? width * 3 : kind_ == Kind::Grey ? width : (width + 7) / 8;
    }

    // `bgra` holds `width` pixels. Answers the converted row, `rowBytes()` long.
    const unsigned char* convert(const unsigned char* bgra)
    {
        const bool mono = encoding_.colour == core::ImageColour::BlackWhite;
        const int threshold = std::clamp(encoding_.threshold, 0, 256);
        if (kind_ == Kind::Rgb) {
            for (int x = 0; x < width_; ++x) {
                out_[static_cast<std::size_t>(x) * 3] = bgra[x * 4 + 2];
                out_[static_cast<std::size_t>(x) * 3 + 1] = bgra[x * 4 + 1];
                out_[static_cast<std::size_t>(x) * 3 + 2] = bgra[x * 4];
            }
            return out_.data();
        }
        if (kind_ == Kind::Bits) std::fill(out_.begin(), out_.end(), static_cast<unsigned char>(0));
        const bool diffuse = mono && encoding_.monochrome == core::Monochrome::Diffusion;
        for (int x = 0; x < width_; ++x) {
            const int grey = core::greyOf(bgra[x * 4 + 2], bgra[x * 4 + 1], bgra[x * 4]);
            bool white = true;
            int value = grey;
            if (mono) {
                if (diffuse) {
                    const int carried = grey + current_[static_cast<std::size_t>(x) + 1];
                    white = carried >= threshold;
                    const int error = carried - (white ? 255 : 0);
                    current_[static_cast<std::size_t>(x) + 2] += error * 7 / 16;
                    next_[static_cast<std::size_t>(x)] += error * 3 / 16;
                    next_[static_cast<std::size_t>(x) + 1] += error * 5 / 16;
                    next_[static_cast<std::size_t>(x) + 2] += error / 16;
                } else {
                    white = grey >= threshold;
                }
                value = white ? 255 : 0;
            }
            if (kind_ == Kind::Grey) out_[static_cast<std::size_t>(x)] = static_cast<unsigned char>(value);
            else if (white) out_[static_cast<std::size_t>(x) / 8] |= static_cast<unsigned char>(0x80u >> (x % 8));
        }
        if (diffuse) {
            std::swap(current_, next_);
            std::fill(next_.begin(), next_.end(), 0);
        }
        return out_.data();
    }

private:
    int width_ = 0;
    core::ImageEncoding encoding_;
    Kind kind_ = Kind::Rgb;
    std::vector<int> current_;
    std::vector<int> next_;
    std::vector<unsigned char> out_;
};

// ---------------------------------------------------------------------------------------------
// THE PART FILE, AND EVERY FORMAT'S COMMON HALF
// ---------------------------------------------------------------------------------------------
class FileWriter : public core::ImageFileWriter {
public:
    FileWriter(QString path, const core::ImageEncoding& encoding, bool overwrite)
        : path_(std::move(path)), part_(ImageWriter::partName(path_)), encoding_(encoding), overwrite_(overwrite)
    {
    }
    ~FileWriter() override
    {
        if (!finished_) FileWriter::abandon();
    }

    core::Status create()
    {
        file_.setFileName(part_);
        if (!file_.open(QIODevice::ReadWrite | QIODevice::Truncate)) return writeFailed(path_);
        return {};
    }

    core::Status beginPage(int width, int height) override
    {
        if (broken_) return badRows("writer refused earlier");
        if (inPage_) return badRows("page not ended");
        if (width <= 0 || height <= 0) return badRows("empty page");
        if (pages_ > 0 && !multiPage()) {
            broken_ = true;
            return core::Error{core::ErrorCode::InvalidArgument, QLatin1String("error.export.onePage"), path_};
        }
        if (core::Status fits = fitsFormat(width, height); !fits) {
            broken_ = true;
            return fits;
        }
        width_ = width;
        height_ = height;
        rows_ = 0;
        converter_.begin(width, encoding_, bitsAllowed());
        if (core::Status started = startPage(); !started) {
            broken_ = true;
            return started;
        }
        inPage_ = true;
        return {};
    }

    core::Status writeRows(const core::RasterImage& rows) override
    {
        if (broken_ || !inPage_) return badRows("no page begun");
        if (rows.width != width_ || !rows.isValid()) return badRows("rows not as wide as the page");
        if (rows_ + rows.height > height_) return badRows("more rows than the page");
        for (int y = 0; y < rows.height; ++y) {
            const auto* bgra = reinterpret_cast<const unsigned char*>(rows.pixels.constData()) + static_cast<qsizetype>(y) * rows.bytesPerLine;
            if (core::Status put = putRow(converter_.convert(bgra)); !put) {
                broken_ = true;
                return put;
            }
            ++rows_;
        }
        return {};
    }

    core::Status endPage() override
    {
        if (broken_ || !inPage_) return badRows("no page begun");
        if (rows_ != height_) {
            broken_ = true;
            return badRows("fewer rows than the page");
        }
        if (core::Status ended = finishPage(); !ended) {
            broken_ = true;
            return ended;
        }
        inPage_ = false;
        ++pages_;
        return {};
    }

    core::Result<qint64> finish() override
    {
        if (broken_ || inPage_ || pages_ == 0) {
            abandon();
            return badRows("nothing finished to write");
        }
        if (core::Status closed = closeFormat(); !closed) {
            abandon();
            return closed.error();
        }
        file_.flush();
        const qint64 size = file_.size();
        const bool sound = file_.error() == QFileDevice::NoError;
        file_.close();
        if (!sound) {
            abandon();
            return writeFailed(path_);
        }
        if (QFileInfo::exists(path_)) {
            if (!overwrite_) {
                abandon();
                return core::Error{core::ErrorCode::Unavailable, QLatin1String("error.export.exists"), QFileInfo(path_).fileName()};
            }
            if (!QFile::remove(path_)) {   // the person was asked, and said replace it (guide A-73)
                abandon();
                return writeFailed(path_);
            }
        }
        if (!QFile::rename(part_, path_)) {
            abandon();
            return writeFailed(path_);
        }
        finished_ = true;
        return size;
    }

    void abandon() override
    {
        if (finished_) return;
        abandonFormat();
        if (file_.isOpen()) file_.close();
        QFile::remove(part_);
        finished_ = true;   // nothing more is written, and the destructor does nothing more
        broken_ = true;
    }

protected:
    virtual bool multiPage() const noexcept { return false; }
    virtual bool bitsAllowed() const noexcept { return true; }
    virtual core::Status fitsFormat(int, int) const { return {}; }
    virtual core::Status startPage() = 0;
    virtual core::Status putRow(const unsigned char* row) = 0;
    virtual core::Status finishPage() = 0;
    virtual core::Status closeFormat() = 0;
    virtual void abandonFormat() {}

    bool write(const void* data, std::size_t size)
    {
        return file_.write(static_cast<const char*>(data), static_cast<qint64>(size)) == static_cast<qint64>(size);
    }

    QString path_;
    QString part_;
    core::ImageEncoding encoding_;
    QFile file_;
    RowConverter converter_;
    int width_ = 0;
    int height_ = 0;
    int rows_ = 0;
    int pages_ = 0;

private:
    bool overwrite_ = false;
    bool inPage_ = false;
    bool broken_ = false;
    bool finished_ = false;
};

// ---------------------------------------------------------------------------------------------
// PNG
// ---------------------------------------------------------------------------------------------
struct PngState {
    png_structp png = nullptr;
    png_infop info = nullptr;
    QIODevice* file = nullptr;   // a file, or a buffer for `pngBytes`
    char message[256] = {};
};

void pngError(png_structp png, png_const_charp message)
{
    auto* state = static_cast<PngState*>(png_get_error_ptr(png));
    if (state != nullptr && message != nullptr) std::snprintf(state->message, sizeof state->message, "%s", message);
    png_longjmp(png, 1);
}

void pngWarning(png_structp, png_const_charp) {}

void pngWrite(png_structp png, png_bytep data, std::size_t length)
{
    auto* state = static_cast<PngState*>(png_get_io_ptr(png));
    if (state->file->write(reinterpret_cast<const char*>(data), static_cast<qint64>(length)) != static_cast<qint64>(length))
        png_error(png, "write failed");
}

void pngFlush(png_structp) {}

// Each of these calls `setjmp` and holds nothing a jump could leave behind (Stage 8 guide I-24's rule).
bool pngHeader(PngState& state, int width, int height, int depth, int colour, unsigned ppm)
{
    if (setjmp(png_jmpbuf(state.png)) != 0) return false;
    png_set_write_fn(state.png, &state, &pngWrite, &pngFlush);
    png_set_IHDR(state.png, state.info, static_cast<png_uint_32>(width), static_cast<png_uint_32>(height), depth, colour,
                 PNG_INTERLACE_NONE, PNG_COMPRESSION_TYPE_DEFAULT, PNG_FILTER_TYPE_DEFAULT);
    png_set_pHYs(state.png, state.info, ppm, ppm, PNG_RESOLUTION_METER);
    png_write_info(state.png, state.info);
    return true;
}

bool pngRow(PngState& state, const unsigned char* row)
{
    if (setjmp(png_jmpbuf(state.png)) != 0) return false;
    png_write_row(state.png, const_cast<png_bytep>(row));
    return true;
}

bool pngEnd(PngState& state)
{
    if (setjmp(png_jmpbuf(state.png)) != 0) return false;
    png_write_end(state.png, state.info);
    return true;
}

class PngWriter final : public FileWriter {
public:
    using FileWriter::FileWriter;
    ~PngWriter() override { release(); }

protected:
    core::Status startPage() override
    {
        state_.file = &file_;
        state_.png = png_create_write_struct(PNG_LIBPNG_VER_STRING, &state_, &pngError, &pngWarning);
        if (state_.png != nullptr) state_.info = png_create_info_struct(state_.png);
        if (state_.png == nullptr || state_.info == nullptr) return writeFailed(path_, "libpng");
        const RowConverter::Kind kind = converter_.kind();
        const int colour = kind == RowConverter::Kind::Rgb ? PNG_COLOR_TYPE_RGB : PNG_COLOR_TYPE_GRAY;
        const int depth = kind == RowConverter::Kind::Bits ? 1 : 8;
        if (!pngHeader(state_, width_, height_, depth, colour, pixelsPerMetre(encoding_.dpi))) return writeFailed(path_, state_.message);
        return {};
    }
    core::Status putRow(const unsigned char* row) override
    {
        return pngRow(state_, row) ? core::Status{} : core::Status(writeFailed(path_, state_.message));
    }
    core::Status finishPage() override { return pngEnd(state_) ? core::Status{} : core::Status(writeFailed(path_, state_.message)); }
    core::Status closeFormat() override
    {
        release();
        return {};
    }
    void abandonFormat() override { release(); }

private:
    void release()
    {
        if (state_.png != nullptr) png_destroy_write_struct(&state_.png, state_.info != nullptr ? &state_.info : nullptr);
        state_.png = nullptr;
        state_.info = nullptr;
    }
    PngState state_;
};

// ---------------------------------------------------------------------------------------------
// JPEG
// ---------------------------------------------------------------------------------------------
struct JpegState {
    jpeg_compress_struct compressor{};
    jpeg_error_mgr errors{};
    jpeg_destination_mgr destination{};
    std::jmp_buf escape{};
    QFile* file = nullptr;
    bool created = false;
    char message[JMSG_LENGTH_MAX] = {};
    unsigned char buffer[1 << 16] = {};
};

JpegState* jpegStateOf(j_common_ptr info)
{
    return reinterpret_cast<JpegState*>(reinterpret_cast<char*>(info->err) - offsetof(JpegState, errors));
}

void jpegErrorExit(j_common_ptr info)
{
    JpegState* state = jpegStateOf(info);
    (*info->err->format_message)(info, state->message);
    std::longjmp(state->escape, 1);
}

void jpegEmitMessage(j_common_ptr, int) {}

JpegState* jpegStateOf(j_compress_ptr compressor)
{
    return reinterpret_cast<JpegState*>(reinterpret_cast<char*>(compressor->dest) - offsetof(JpegState, destination));
}

void jpegInitDestination(j_compress_ptr compressor)
{
    JpegState* state = jpegStateOf(compressor);
    state->destination.next_output_byte = state->buffer;
    state->destination.free_in_buffer = sizeof state->buffer;
}

boolean jpegEmptyBuffer(j_compress_ptr compressor)
{
    JpegState* state = jpegStateOf(compressor);
    if (state->file->write(reinterpret_cast<const char*>(state->buffer), sizeof state->buffer) != static_cast<qint64>(sizeof state->buffer))
        ERREXIT(compressor, JERR_FILE_WRITE);
    state->destination.next_output_byte = state->buffer;
    state->destination.free_in_buffer = sizeof state->buffer;
    return TRUE;
}

void jpegTermDestination(j_compress_ptr compressor)
{
    JpegState* state = jpegStateOf(compressor);
    const auto used = static_cast<qint64>(sizeof state->buffer - state->destination.free_in_buffer);
    if (used > 0 && state->file->write(reinterpret_cast<const char*>(state->buffer), used) != used) ERREXIT(compressor, JERR_FILE_WRITE);
}

bool jpegStart(JpegState& state, int width, int height, bool colour, int quality, int dpi)
{
    if (setjmp(state.escape) != 0) return false;
    jpeg_create_compress(&state.compressor);
    state.created = true;
    state.compressor.dest = &state.destination;
    state.compressor.image_width = static_cast<JDIMENSION>(width);
    state.compressor.image_height = static_cast<JDIMENSION>(height);
    state.compressor.input_components = colour ? 3 : 1;
    state.compressor.in_color_space = colour ? JCS_RGB : JCS_GRAYSCALE;
    jpeg_set_defaults(&state.compressor);
    jpeg_set_quality(&state.compressor, quality, TRUE);
    if (colour) {
        for (int c = 0; c < 3; ++c) {
            state.compressor.comp_info[c].h_samp_factor = 1;
            state.compressor.comp_info[c].v_samp_factor = 1;
        }
    }
    state.compressor.write_JFIF_header = TRUE;
    state.compressor.density_unit = 1;   // dots an inch
    state.compressor.X_density = static_cast<UINT16>(dpi);
    state.compressor.Y_density = static_cast<UINT16>(dpi);
    jpeg_start_compress(&state.compressor, TRUE);
    return true;
}

bool jpegRow(JpegState& state, const unsigned char* row)
{
    if (setjmp(state.escape) != 0) return false;
    JSAMPROW rows[1] = {const_cast<JSAMPROW>(row)};
    jpeg_write_scanlines(&state.compressor, rows, 1);
    return true;
}

bool jpegFinish(JpegState& state)
{
    if (setjmp(state.escape) != 0) return false;
    jpeg_finish_compress(&state.compressor);
    return true;
}

class JpegWriter final : public FileWriter {
public:
    using FileWriter::FileWriter;
    ~JpegWriter() override { release(); }

protected:
    bool bitsAllowed() const noexcept override { return false; }
    core::Status fitsFormat(int width, int height) const override
    {
        if (width > ImageWriter::kMaxJpegSide || height > ImageWriter::kMaxJpegSide)
            return core::Error{core::ErrorCode::Unsupported, QLatin1String("error.export.tooLarge"),
                               QStringLiteral("%1 x %2").arg(width).arg(height)};
        return {};
    }
    core::Status startPage() override
    {
        state_ = std::make_unique<JpegState>();
        state_->file = &file_;
        state_->compressor.err = jpeg_std_error(&state_->errors);
        state_->errors.error_exit = &jpegErrorExit;
        state_->errors.emit_message = &jpegEmitMessage;
        state_->destination.init_destination = &jpegInitDestination;
        state_->destination.empty_output_buffer = &jpegEmptyBuffer;
        state_->destination.term_destination = &jpegTermDestination;
        if (!jpegStart(*state_, width_, height_, converter_.kind() == RowConverter::Kind::Rgb, std::clamp(encoding_.jpegQuality, 1, 100),
                       std::clamp(encoding_.dpi, 1, 65535)))
            return writeFailed(path_, state_->message);
        return {};
    }
    core::Status putRow(const unsigned char* row) override
    {
        return jpegRow(*state_, row) ? core::Status{} : core::Status(writeFailed(path_, state_->message));
    }
    core::Status finishPage() override
    {
        return jpegFinish(*state_) ? core::Status{} : core::Status(writeFailed(path_, state_->message));
    }
    core::Status closeFormat() override
    {
        release();
        return {};
    }
    void abandonFormat() override { release(); }

private:
    void release()
    {
        if (state_ && state_->created) jpeg_destroy_compress(&state_->compressor);
        state_.reset();
    }
    std::unique_ptr<JpegState> state_;
};

// ---------------------------------------------------------------------------------------------
// BMP, by hand: BITMAPFILEHEADER and BITMAPINFOHEADER, top down
// ---------------------------------------------------------------------------------------------
void put16(std::vector<unsigned char>& out, unsigned value)
{
    out.push_back(static_cast<unsigned char>(value & 0xFF));
    out.push_back(static_cast<unsigned char>((value >> 8) & 0xFF));
}
void put32(std::vector<unsigned char>& out, std::uint32_t value)
{
    for (int shift = 0; shift < 32; shift += 8) out.push_back(static_cast<unsigned char>((value >> shift) & 0xFF));
}

class BmpWriter final : public FileWriter {
public:
    using FileWriter::FileWriter;

protected:
    core::Status fitsFormat(int width, int height) const override
    {
        const double bytes = (static_cast<double>(width) * 3 + 3) * static_cast<double>(height);
        if (bytes > 4.0e9)
            return core::Error{core::ErrorCode::Unsupported, QLatin1String("error.export.tooLarge"),
                               QStringLiteral("%1 x %2").arg(width).arg(height)};
        return {};
    }
    core::Status startPage() override
    {
        const RowConverter::Kind kind = converter_.kind();
        const unsigned bits = kind == RowConverter::Kind::Rgb ? 24 : kind == RowConverter::Kind::Grey ? 8 : 1;
        const std::uint32_t colours = bits == 24 ? 0 : bits == 8 ? 256 : 2;
        stride_ = ((static_cast<std::size_t>(width_) * bits + 31) / 32) * 4;
        const std::uint32_t offset = 14 + 40 + colours * 4;
        const auto imageBytes = static_cast<std::uint32_t>(stride_ * static_cast<std::size_t>(height_));
        std::vector<unsigned char> header;
        header.reserve(offset);
        header.push_back('B');
        header.push_back('M');
        put32(header, offset + imageBytes);
        put32(header, 0);
        put32(header, offset);
        put32(header, 40);
        put32(header, static_cast<std::uint32_t>(width_));
        put32(header, static_cast<std::uint32_t>(-height_));   // negative: the rows are top down
        put16(header, 1);
        put16(header, bits);
        put32(header, 0);   // BI_RGB
        put32(header, imageBytes);
        put32(header, pixelsPerMetre(encoding_.dpi));
        put32(header, pixelsPerMetre(encoding_.dpi));
        put32(header, colours);
        put32(header, 0);
        for (std::uint32_t index = 0; index < colours; ++index) {
            const auto level = static_cast<unsigned char>(colours == 2 ? (index == 0 ? 0 : 255) : index);
            header.push_back(level);
            header.push_back(level);
            header.push_back(level);
            header.push_back(0);
        }
        row_.assign(stride_, 0);
        return write(header.data(), header.size()) ? core::Status{} : core::Status(writeFailed(path_));
    }
    core::Status putRow(const unsigned char* row) override
    {
        const std::size_t bytes = converter_.rowBytes();
        if (converter_.kind() == RowConverter::Kind::Rgb) {
            for (int x = 0; x < width_; ++x) {   // BGR on disk
                row_[static_cast<std::size_t>(x) * 3] = row[x * 3 + 2];
                row_[static_cast<std::size_t>(x) * 3 + 1] = row[x * 3 + 1];
                row_[static_cast<std::size_t>(x) * 3 + 2] = row[x * 3];
            }
        } else {
            std::memcpy(row_.data(), row, bytes);   // palette index 0 black, 1 white; or the grey itself
        }
        return write(row_.data(), row_.size()) ? core::Status{} : core::Status(writeFailed(path_));
    }
    core::Status finishPage() override { return {}; }
    core::Status closeFormat() override { return {}; }

private:
    std::size_t stride_ = 0;
    std::vector<unsigned char> row_;
};

// ---------------------------------------------------------------------------------------------
// TIFF, through libtiff's client procedures onto the part file
// ---------------------------------------------------------------------------------------------
struct TiffState {
    QFile* file = nullptr;
    char message[256] = {};
};

tmsize_t tiffRead(thandle_t handle, void* data, tmsize_t size)
{
    return static_cast<tmsize_t>(static_cast<TiffState*>(handle)->file->read(static_cast<char*>(data), static_cast<qint64>(size)));
}
tmsize_t tiffWrite(thandle_t handle, void* data, tmsize_t size)
{
    return static_cast<tmsize_t>(static_cast<TiffState*>(handle)->file->write(static_cast<const char*>(data), static_cast<qint64>(size)));
}
toff_t tiffSeek(thandle_t handle, toff_t offset, int whence)
{
    QFile* file = static_cast<TiffState*>(handle)->file;
    qint64 to = static_cast<qint64>(offset);
    if (whence == SEEK_CUR) to += file->pos();
    else if (whence == SEEK_END) to += file->size();
    if (to < 0) return static_cast<toff_t>(-1);
    // Past the end is allowed: the gap is written as zeros, as a file's seek would leave it.
    if (to > file->size() && !file->resize(to)) return static_cast<toff_t>(-1);
    return file->seek(to) ? static_cast<toff_t>(to) : static_cast<toff_t>(-1);
}
int tiffClose(thandle_t) { return 0; }
toff_t tiffSize(thandle_t handle) { return static_cast<toff_t>(static_cast<TiffState*>(handle)->file->size()); }
int tiffMap(thandle_t, void**, toff_t*) { return 0; }
void tiffUnmap(thandle_t, void*, toff_t) {}

int tiffError(TIFF*, void* user, const char* module, const char* format, va_list arguments)
{
    auto* state = static_cast<TiffState*>(user);
    char text[200] = {};
    std::vsnprintf(text, sizeof text, format, arguments);
    std::snprintf(state->message, sizeof state->message, "%s: %s", module != nullptr ? module : "libtiff", text);
    return 1;   // handled: nothing reaches the process's stderr
}
int tiffWarning(TIFF*, void*, const char*, const char*, va_list) { return 1; }

class TiffWriter final : public FileWriter {
public:
    using FileWriter::FileWriter;
    ~TiffWriter() override { release(); }

protected:
    bool multiPage() const noexcept override { return true; }
    core::Status startPage() override
    {
        if (tiff_ == nullptr) {
            state_.file = &file_;
            TIFFOpenOptions* options = TIFFOpenOptionsAlloc();
            TIFFOpenOptionsSetErrorHandlerExtR(options, &tiffError, &state_);
            TIFFOpenOptionsSetWarningHandlerExtR(options, &tiffWarning, &state_);
            tiff_ = TIFFClientOpenExt("rawpage", "w", &state_, &tiffRead, &tiffWrite, &tiffSeek, &tiffClose, &tiffSize, &tiffMap,
                                      &tiffUnmap, options);
            TIFFOpenOptionsFree(options);
            if (tiff_ == nullptr) return writeFailed(path_, state_.message);
        }
        const RowConverter::Kind kind = converter_.kind();
        const bool bits = kind == RowConverter::Kind::Bits;
        bool set = TIFFSetField(tiff_, TIFFTAG_IMAGEWIDTH, static_cast<std::uint32_t>(width_)) == 1;
        set = set && TIFFSetField(tiff_, TIFFTAG_IMAGELENGTH, static_cast<std::uint32_t>(height_)) == 1;
        set = set && TIFFSetField(tiff_, TIFFTAG_BITSPERSAMPLE, static_cast<std::uint16_t>(bits ? 1 : 8)) == 1;
        set = set && TIFFSetField(tiff_, TIFFTAG_SAMPLESPERPIXEL, static_cast<std::uint16_t>(kind == RowConverter::Kind::Rgb ? 3 : 1)) == 1;
        set = set && TIFFSetField(tiff_, TIFFTAG_PHOTOMETRIC, kind == RowConverter::Kind::Rgb ? PHOTOMETRIC_RGB : PHOTOMETRIC_MINISBLACK) == 1;
        set = set && TIFFSetField(tiff_, TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG) == 1;
        set = set && TIFFSetField(tiff_, TIFFTAG_COMPRESSION, bits ? COMPRESSION_CCITTFAX4 : COMPRESSION_ADOBE_DEFLATE) == 1;
        if (!bits) set = set && TIFFSetField(tiff_, TIFFTAG_PREDICTOR, PREDICTOR_HORIZONTAL) == 1;
        set = set && TIFFSetField(tiff_, TIFFTAG_XRESOLUTION, static_cast<float>(encoding_.dpi)) == 1;
        set = set && TIFFSetField(tiff_, TIFFTAG_YRESOLUTION, static_cast<float>(encoding_.dpi)) == 1;
        set = set && TIFFSetField(tiff_, TIFFTAG_RESOLUTIONUNIT, RESUNIT_INCH) == 1;
        set = set && TIFFSetField(tiff_, TIFFTAG_SUBFILETYPE, FILETYPE_PAGE) == 1;
        set = set && TIFFSetField(tiff_, TIFFTAG_ROWSPERSTRIP, TIFFDefaultStripSize(tiff_, 0)) == 1;
        if (!set) return writeFailed(path_, state_.message);
        row_.assign(converter_.rowBytes(), 0);
        return {};
    }
    core::Status putRow(const unsigned char* row) override
    {
        std::memcpy(row_.data(), row, row_.size());   // libtiff may write into the row it is handed
        if (TIFFWriteScanline(tiff_, row_.data(), static_cast<std::uint32_t>(rows_), 0) != 1) return writeFailed(path_, state_.message);
        return {};
    }
    core::Status finishPage() override
    {
        return TIFFWriteDirectory(tiff_) == 1 ? core::Status{} : core::Status(writeFailed(path_, state_.message));
    }
    core::Status closeFormat() override
    {
        release();
        return {};
    }
    void abandonFormat() override { release(); }

private:
    void release()
    {
        if (tiff_ != nullptr) TIFFClose(tiff_);
        tiff_ = nullptr;
    }
    TiffState state_;
    TIFF* tiff_ = nullptr;
    std::vector<unsigned char> row_;
};

// ---------------------------------------------------------------------------------------------
// D8-23: AN IMAGE WRITTEN WHOLE
// ---------------------------------------------------------------------------------------------
bool pngWhole(PngState& state, int width, int height, int colour, int depth, const unsigned char* data, std::size_t stride)
{
    if (setjmp(png_jmpbuf(state.png)) != 0) return false;
    png_set_write_fn(state.png, &state, &pngWrite, &pngFlush);
    png_set_IHDR(state.png, state.info, static_cast<png_uint_32>(width), static_cast<png_uint_32>(height), depth, colour,
                 PNG_INTERLACE_NONE, PNG_COMPRESSION_TYPE_DEFAULT, PNG_FILTER_TYPE_DEFAULT);
    png_write_info(state.png, state.info);
    for (int y = 0; y < height; ++y) png_write_row(state.png, const_cast<png_bytep>(data + static_cast<std::size_t>(y) * stride));
    png_write_end(state.png, state.info);
    return true;
}

core::Status writePng(QIODevice& file, const ImageWriter::Samples& samples, const QString& path)
{
    PngState state;
    state.file = &file;
    state.png = png_create_write_struct(PNG_LIBPNG_VER_STRING, &state, &pngError, &pngWarning);
    if (state.png != nullptr) state.info = png_create_info_struct(state.png);
    using Kind = ImageWriter::Samples::Kind;
    const int colour = samples.kind == Kind::Grey ? PNG_COLOR_TYPE_GRAY : samples.kind == Kind::GreyAlpha ? PNG_COLOR_TYPE_GRAY_ALPHA
                       : samples.kind == Kind::Rgb ? PNG_COLOR_TYPE_RGB : PNG_COLOR_TYPE_RGB_ALPHA;
    const bool written = state.png != nullptr && state.info != nullptr
                         && pngWhole(state, samples.width, samples.height, colour, 8, samples.data.data(), ImageWriter::rowBytes(samples));
    if (state.png != nullptr) png_destroy_write_struct(&state.png, state.info != nullptr ? &state.info : nullptr);
    return written ? core::Status{} : core::Status(writeFailed(path, state.message));
}

core::Status writeTiff(QFile& file, const ImageWriter::Samples& samples, const QString& path)
{
    TiffState state;
    state.file = &file;
    TIFFOpenOptions* options = TIFFOpenOptionsAlloc();
    TIFFOpenOptionsSetErrorHandlerExtR(options, &tiffError, &state);
    TIFFOpenOptionsSetWarningHandlerExtR(options, &tiffWarning, &state);
    TIFF* tiff = TIFFClientOpenExt("rawpage", "w", &state, &tiffRead, &tiffWrite, &tiffSeek, &tiffClose, &tiffSize, &tiffMap,
                                   &tiffUnmap, options);
    TIFFOpenOptionsFree(options);
    if (tiff == nullptr) return writeFailed(path, state.message);
    const bool bits = samples.kind == ImageWriter::Samples::Kind::Bits;
    bool set = TIFFSetField(tiff, TIFFTAG_IMAGEWIDTH, static_cast<std::uint32_t>(samples.width)) == 1;
    set = set && TIFFSetField(tiff, TIFFTAG_IMAGELENGTH, static_cast<std::uint32_t>(samples.height)) == 1;
    set = set && TIFFSetField(tiff, TIFFTAG_BITSPERSAMPLE, static_cast<std::uint16_t>(bits ? 1 : 8)) == 1;
    set = set && TIFFSetField(tiff, TIFFTAG_SAMPLESPERPIXEL, static_cast<std::uint16_t>(bits ? 1 : 4)) == 1;
    set = set && TIFFSetField(tiff, TIFFTAG_PHOTOMETRIC, bits ? PHOTOMETRIC_MINISBLACK : PHOTOMETRIC_SEPARATED) == 1;
    if (!bits) set = set && TIFFSetField(tiff, TIFFTAG_INKSET, INKSET_CMYK) == 1;
    set = set && TIFFSetField(tiff, TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG) == 1;
    set = set && TIFFSetField(tiff, TIFFTAG_COMPRESSION, bits ? COMPRESSION_CCITTFAX4 : COMPRESSION_ADOBE_DEFLATE) == 1;
    set = set && TIFFSetField(tiff, TIFFTAG_ROWSPERSTRIP, TIFFDefaultStripSize(tiff, 0)) == 1;
    const std::size_t stride = ImageWriter::rowBytes(samples);
    std::vector<unsigned char> row(stride);
    for (int y = 0; set && y < samples.height; ++y) {
        std::memcpy(row.data(), samples.data.data() + static_cast<std::size_t>(y) * stride, stride);
        set = TIFFWriteScanline(tiff, row.data(), static_cast<std::uint32_t>(y), 0) == 1;
    }
    set = set && TIFFWriteDirectory(tiff) == 1;
    TIFFClose(tiff);
    return set ? core::Status{} : core::Status(writeFailed(path, state.message));
}

} // namespace

std::size_t ImageWriter::rowBytes(const Samples& samples) noexcept
{
    const auto width = static_cast<std::size_t>(std::max(0, samples.width));
    switch (samples.kind) {
    case Samples::Kind::Grey: return width;
    case Samples::Kind::GreyAlpha: return width * 2;
    case Samples::Kind::Rgb: return width * 3;
    case Samples::Kind::Rgba:
    case Samples::Kind::Cmyk: return width * 4;
    case Samples::Kind::Bits: return (width + 7) / 8;
    }
    return width;
}

core::Result<std::string> ImageWriter::pngBytes(const Samples& given)
{
    if (given.width <= 0 || given.height <= 0 || given.data.size() < rowBytes(given) * static_cast<std::size_t>(given.height))
        return badRows("samples not as large as the image");
    const auto count = static_cast<std::size_t>(given.width) * static_cast<std::size_t>(given.height);
    Samples converted;
    const Samples* samples = &given;
    if (given.kind == Samples::Kind::Bits) {
        // One bit, 1 white, MSB first: grey.
        converted.kind = Samples::Kind::Grey;
        converted.width = given.width;
        converted.height = given.height;
        converted.data.resize(count);
        const std::size_t stride = rowBytes(given);
        for (int y = 0; y < given.height; ++y)
            for (int x = 0; x < given.width; ++x) {
                const unsigned char byte = given.data[static_cast<std::size_t>(y) * stride + static_cast<std::size_t>(x) / 8];
                converted.data[static_cast<std::size_t>(y) * static_cast<std::size_t>(given.width) + static_cast<std::size_t>(x)]
                    = (byte & (0x80u >> (x % 8))) != 0 ? 255 : 0;
            }
        samples = &converted;
    } else if (given.kind == Samples::Kind::Cmyk) {
        // Ink to light by the naive formula, ISO 32000-1 10.3.5: a picture to look at, not a proof.
        converted.kind = Samples::Kind::Rgb;
        converted.width = given.width;
        converted.height = given.height;
        converted.data.resize(count * 3);
        for (std::size_t i = 0; i < count; ++i) {
            const int k = given.data[i * 4 + 3];
            for (int c = 0; c < 3; ++c)
                converted.data[i * 3 + static_cast<std::size_t>(c)]
                    = static_cast<unsigned char>(255 - std::min(255, given.data[i * 4 + static_cast<std::size_t>(c)] + k));
        }
        samples = &converted;
    }
    QByteArray bytes;
    QBuffer buffer(&bytes);
    buffer.open(QIODevice::WriteOnly);
    const core::Status written = writePng(buffer, *samples, QStringLiteral("png"));
    if (!written) return written.error();
    return bytes.toStdString();
}

core::Result<qint64> ImageWriter::writeSamples(const QString& path, const Samples& samples, bool overwrite)
{
    if (samples.width <= 0 || samples.height <= 0 || samples.data.size() < rowBytes(samples) * static_cast<std::size_t>(samples.height))
        return badRows("samples not as large as the image");
    if (!overwrite && QFileInfo::exists(path))
        return core::Error{core::ErrorCode::Unavailable, QLatin1String("error.export.exists"), QFileInfo(path).fileName()};
    const QString part = partName(path);
    QFile file(part);
    if (!file.open(QIODevice::ReadWrite | QIODevice::Truncate)) return writeFailed(path);
    const core::Status written = writesTiff(samples.kind) ? writeTiff(file, samples, path) : writePng(file, samples, path);
    file.flush();
    const qint64 size = file.size();
    const bool sound = written && file.error() == QFileDevice::NoError;
    file.close();
    const auto fail = [&part](core::Error error) -> core::Result<qint64> {
        QFile::remove(part);
        return error;
    };
    if (!sound) return fail(written ? writeFailed(path) : written.error());
    if (QFileInfo::exists(path)) {
        if (!overwrite) return fail(core::Error{core::ErrorCode::Unavailable, QLatin1String("error.export.exists"), QFileInfo(path).fileName()});
        if (!QFile::remove(path)) return fail(writeFailed(path));
    }
    if (!QFile::rename(part, path)) return fail(writeFailed(path));
    return size;
}

core::Result<std::unique_ptr<core::ImageFileWriter>> ImageWriter::open(const QString& path, const core::ImageEncoding& encoding,
                                                                      bool overwrite)
{
    if (!overwrite && QFileInfo::exists(path))
        return core::Error{core::ErrorCode::Unavailable, QLatin1String("error.export.exists"), QFileInfo(path).fileName()};
    std::unique_ptr<FileWriter> writer;
    switch (encoding.format) {
    case core::ImageFormat::Png: writer = std::make_unique<PngWriter>(path, encoding, overwrite); break;
    case core::ImageFormat::Jpeg: writer = std::make_unique<JpegWriter>(path, encoding, overwrite); break;
    case core::ImageFormat::Bmp: writer = std::make_unique<BmpWriter>(path, encoding, overwrite); break;
    case core::ImageFormat::Tiff: writer = std::make_unique<TiffWriter>(path, encoding, overwrite); break;
    }
    if (core::Status created = writer->create(); !created) return created.error();
    return std::unique_ptr<core::ImageFileWriter>(std::move(writer));
}

} // namespace rawpage::pdf::ops
