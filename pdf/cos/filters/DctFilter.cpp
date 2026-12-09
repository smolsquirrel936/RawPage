#include "pdf/cos/filters/DctFilter.h"

#include <csetjmp>
#include <cstdio>
#include <cstdlib>
#include <string>

extern "C" {
#include <jpeglib.h>
}

namespace rawpage::pdf::cos::filters {
namespace {

core::Error failed(const std::string& what)
{
    return core::Error{core::ErrorCode::ParseFailure, QLatin1String("error.pdf.filterFailed"),
                       QStringLiteral("DCTDecode: ") + QString::fromStdString(what)};
}

// libjpeg signals a fatal error by calling `error_exit`, whose DEFAULT implementation calls
// `exit()`. A PDF reader that terminates the process on a malformed image is not a reader, so the
// handler is replaced with a longjmp back into the caller -- which is the arrangement libjpeg's own
// documentation prescribes and the only one it supports.
struct ErrorManager {
    jpeg_error_mgr base;
    std::jmp_buf escape;
    char message[JMSG_LENGTH_MAX] = {};
};

extern "C" void dctErrorExit(j_common_ptr info)
{
    auto* manager = reinterpret_cast<ErrorManager*>(info->err);
    (*info->err->format_message)(info, manager->message);
    std::longjmp(manager->escape, 1);
}

// Warnings are not errors: a corrupt-but-decodable JPEG emits them by the dozen, and libjpeg's
// default handler prints every one to stderr. A reader that spammed the console over a damaged
// thumbnail would train its user to ignore output that matters.
extern "C" void dctEmitMessage(j_common_ptr, int) {}

// THE FRAME libjpeg MAY longjmp INTO, and nothing else (Stage 8 guide I-24). A `longjmp` runs no destructor and leaves
// every automatic of the `setjmp` caller that changed after it indeterminate (C11 7.13.2.1). So this function calls
// `setjmp` and holds no object with a destructor and no local it reads after the jump: the samples, the row buffer and
// the decompressor are the CALLER's, made before it is called and destroyed after it returns, whichever way it does.
// Until the fix the row buffer was a `std::vector` made after `setjmp` in `dctDecode` itself -- each stop lost its 288
// bytes and more (the nightly soak, run 48349776033) -- and the rows kept were read back from a vector the jump had
// left indeterminate.
// Returns false when libjpeg stopped the decode, its message in `manager.message`; `out` holds the rows it had produced.
bool decodeRows(jpeg_decompress_struct& decompressor, ErrorManager& manager, std::string_view input, Bytes& out,
                Bytes& row, DctInfo& info)
{
    if (setjmp(manager.escape) != 0)
        return false;

    jpeg_create_decompress(&decompressor);
    jpeg_mem_src(&decompressor,
                 reinterpret_cast<const unsigned char*>(input.data()),
                 static_cast<unsigned long>(input.size()));

    // TRUE: require the whole image before returning. We always have the whole buffer -- a stream
    // is an offset and a length -- so there is no suspending source to get wrong, and progressive
    // JPEGs work without a second code path.
    jpeg_read_header(&decompressor, TRUE);

    // Adobe's CMYK JPEGs store inverted samples and say so in the APP14 marker. A decoder that
    // ignores this produces a photographic negative -- which reads as a colour-management problem
    // and is not one. libjpeg exposes the marker's presence; the inversion itself is ours to do,
    // because `/DCTDecode`'s output is defined as the samples the image dictionary interprets.
    const bool adobe = decompressor.saw_Adobe_marker != 0;

    jpeg_start_decompress(&decompressor);

    info.width = static_cast<int>(decompressor.output_width);
    info.height = static_cast<int>(decompressor.output_height);
    info.components = decompressor.output_components;
    info.adobeInverted = adobe && decompressor.output_components == 4;

    const auto rowBytes =
        static_cast<std::size_t>(decompressor.output_width) *
        static_cast<std::size_t>(decompressor.output_components);
    out.reserve(rowBytes * decompressor.output_height);

    row.resize(rowBytes);
    while (decompressor.output_scanline < decompressor.output_height) {
        JSAMPROW pointer = row.data();
        if (jpeg_read_scanlines(&decompressor, &pointer, 1) != 1)
            break;
        out.insert(out.end(), row.begin(), row.end());
    }

    jpeg_finish_decompress(&decompressor);
    return true;
}

} // namespace

core::Result<Bytes> dctDecode(std::string_view input)
{
    DctInfo ignored;
    return dctDecode(input, ignored);
}

core::Result<Bytes> dctDecode(std::string_view input, DctInfo& info)
{
    if (input.empty())
        return failed("empty stream");

    jpeg_decompress_struct decompressor{};
    ErrorManager manager{};
    Bytes out;
    Bytes row;

    decompressor.err = jpeg_std_error(&manager.base);
    manager.base.error_exit = &dctErrorExit;
    manager.base.emit_message = &dctEmitMessage;

    const bool whole = decodeRows(decompressor, manager, input, out, row, info);
    jpeg_destroy_decompress(&decompressor);
    if (!whole) {
        // Whatever decoded before the failure is KEPT when there is any: a truncated scan is the
        // ordinary damaged-file case, and the rows that exist are worth more than nothing. An
        // empty result is a real failure and says so.
        if (out.empty())
            return failed(manager.message[0] != '\0' ? manager.message : "decode failed");
        info.stopped = true;
    }

    if (info.adobeInverted) {
        for (std::uint8_t& sample : out)
            sample = static_cast<std::uint8_t>(255u - sample);
    }

    return out;
}

namespace {

// `decodeRows`' rule, for the encoder: `jpeg_mem_dest` moves `buffer` after `setjmp`, so `buffer` and `size` are the
// caller's, freed there whichever way this returns (Stage 8 guide I-24).
bool encodeRows(jpeg_compress_struct& compressor, ErrorManager& manager, std::string_view samples, int width, int height,
                int components, int quality, unsigned char*& buffer, unsigned long& size)
{
    const auto rowBytes = static_cast<std::size_t>(width) * static_cast<std::size_t>(components);
    if (setjmp(manager.escape) != 0)
        return false;
    jpeg_create_compress(&compressor);
    jpeg_mem_dest(&compressor, &buffer, &size);
    compressor.image_width = static_cast<JDIMENSION>(width);
    compressor.image_height = static_cast<JDIMENSION>(height);
    compressor.input_components = components;
    compressor.in_color_space = components == 1 ? JCS_GRAYSCALE : components == 3 ? JCS_RGB : JCS_CMYK;
    jpeg_set_defaults(&compressor);
    jpeg_set_quality(&compressor, quality, TRUE);
    compressor.optimize_coding = TRUE;
    if (components == 4) compressor.write_Adobe_marker = FALSE;
    // 4:4:4 -- every component at full resolution. libjpeg's default halves the chroma both ways, and a PDF image is
    // often drawn larger than its pixels: a checker and a hard colour edge drawn at 16 ppi lost 5 % of their pixels by
    // more than 32 levels to it at quality 80 (Stage 8 guide A-48, `ordinary/image-dct-rgb.pdf`).
    for (int c = 0; c < compressor.num_components; ++c) {
        compressor.comp_info[c].h_samp_factor = 1;
        compressor.comp_info[c].v_samp_factor = 1;
    }
    jpeg_start_compress(&compressor, TRUE);
    while (compressor.next_scanline < compressor.image_height) {
        JSAMPROW row = const_cast<JSAMPROW>(reinterpret_cast<const JSAMPLE*>(samples.data()) + rowBytes * compressor.next_scanline);
        jpeg_write_scanlines(&compressor, &row, 1);
    }
    jpeg_finish_compress(&compressor);
    return true;
}

} // namespace

// Stage 8 T7 (D8-14): the encoder. A 3-component image is written as libjpeg writes RGB -- YCbCr, which `/DCTDecode`'s
// default `/ColorTransform 1` undoes. A 4-component one is written WITHOUT the Adobe marker, so its samples are read
// as given -- by `dctDecode` above, which inverts only behind that marker, and by PDFium.
core::Result<Bytes> dctEncode(std::string_view samples, int width, int height, int components, int quality)
{
    if (width <= 0 || height <= 0 || (components != 1 && components != 3 && components != 4) || quality < 1 || quality > 100)
        return core::Error{core::ErrorCode::InvalidArgument, QLatin1String("error.pdf.filterFailed"), QStringLiteral("DCTEncode: arguments")};
    const auto rowBytes = static_cast<std::size_t>(width) * static_cast<std::size_t>(components);
    if (samples.size() < rowBytes * static_cast<std::size_t>(height))
        return core::Error{core::ErrorCode::InvalidArgument, QLatin1String("error.pdf.filterFailed"), QStringLiteral("DCTEncode: too few samples")};

    jpeg_compress_struct compressor{};
    ErrorManager manager{};
    unsigned char* buffer = nullptr;
    unsigned long size = 0;
    compressor.err = jpeg_std_error(&manager.base);
    manager.base.error_exit = &dctErrorExit;
    manager.base.emit_message = &dctEmitMessage;
    const bool written = encodeRows(compressor, manager, samples, width, height, components, quality, buffer, size);
    Bytes out;
    if (written) out.assign(buffer, buffer + size);
    jpeg_destroy_compress(&compressor);
    std::free(buffer);
    if (!written) return failed(manager.message[0] != '\0' ? manager.message : "encode failed");
    return out;
}

core::Result<DctInfo> dctInspect(std::string_view input)
{
    if (input.empty())
        return failed("empty stream");

    jpeg_decompress_struct decompressor{};
    ErrorManager manager{};

    decompressor.err = jpeg_std_error(&manager.base);
    manager.base.error_exit = &dctErrorExit;
    manager.base.emit_message = &dctEmitMessage;

    if (setjmp(manager.escape) != 0) {
        jpeg_destroy_decompress(&decompressor);
        return failed(manager.message[0] != '\0' ? manager.message : "header unreadable");
    }

    jpeg_create_decompress(&decompressor);
    jpeg_mem_src(&decompressor,
                 reinterpret_cast<const unsigned char*>(input.data()),
                 static_cast<unsigned long>(input.size()));
    jpeg_read_header(&decompressor, TRUE);

    DctInfo info;
    info.width = static_cast<int>(decompressor.image_width);
    info.height = static_cast<int>(decompressor.image_height);
    info.components = decompressor.num_components;
    info.adobeInverted = decompressor.saw_Adobe_marker != 0 && decompressor.num_components == 4;

    jpeg_destroy_decompress(&decompressor);
    return info;
}

} // namespace rawpage::pdf::cos::filters
