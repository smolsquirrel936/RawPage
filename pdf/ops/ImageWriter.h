// pdf/ops/ImageWriter -- a picture written as PNG, JPEG, BMP or TIFF, a row at a time. Stage 8 T12
// (`Stage8-SaveExport-Plan.md` D8-22, D8-23; guide A-70, A-72, A-73).
//
// `core/export/ImageExport.h` owns the contract -- what a row becomes, the resolution written, the part file and when it
// becomes the file. This is the realization: libpng, libjpeg-turbo and libtiff, each through write callbacks onto a
// `QFile` (a path with characters outside the ANSI code page opens on Windows, which `fopen` would not), and BMP written
// by hand. Nothing here holds a page: every format is fed row by row, and a multi-page TIFF writes each page's directory
// as the page ends.
//
// -------------------------------------------------------------------------------------------
// EACH FORMAT, AS WRITTEN
// -------------------------------------------------------------------------------------------
//   * PNG  -- eight-bit RGB or grey, or one bit (1 white); `pHYs` in pixels a metre, rounded; no profile, no gamma.
//   * JPEG -- RGB as YCbCr 4:4:4 (D8-14(c)'s measurement: 4:2:0 costs a text page's colour edges), or grey; at
//             `jpegQuality`; JFIF density in dots an inch. Black and white is a grey JPEG of 0s and 255s.
//   * BMP  -- 24-bit, or eight bits through a 256-grey palette, or one bit through a black-and-white one; written TOP
//             DOWN (a negative height) because rows arrive top first and a bottom-up file would hold the page whole;
//             pixels a metre.
//   * TIFF -- RGB or grey with Deflate and the horizontal predictor; one bit with CCITT Group 4, 1 white
//             (`MinIsBlack`); resolution in inches; a multi-page file one directory a page, each `FILETYPE_PAGE`, pages
//             of any size. Classic TIFF: a file past 4 GB is refused by libtiff and said as a failed write.
// libpng and libjpeg report a fatal error by `longjmp`; every call into either is made from a function that calls
// `setjmp` and holds nothing with a destructor and reads no local changed after it (Stage 8 guide I-24's rule).
//
// PORTABLE, in `rawpage_ops`: QtCore's files and the three libraries, linked PRIVATE.

#ifndef RAWPAGE_PDF_OPS_IMAGEWRITER_H
#define RAWPAGE_PDF_OPS_IMAGEWRITER_H

#include "core/Result.h"
#include "core/export/ImageExport.h"

#include <QString>

#include <cstddef>
#include <memory>
#include <string>
#include <vector>

namespace rawpage::pdf::ops {

class ImageWriter {
public:
    // JPEG's own limit on a side.
    static constexpr int kMaxJpegSide = 65500;

    // A writer of `path` as `encoding` says -- its part file created now, empty. Refused by key: `path` exists and
    // `overwrite` is false (`error.export.exists`, its name); the part file cannot be made (`error.export.writeFailed`).
    static core::Result<std::unique_ptr<core::ImageFileWriter>> open(const QString& path, const core::ImageEncoding& encoding,
                                                                    bool overwrite);

    // Where the bytes go until `finish`.
    static QString partName(const QString& path) { return path + QStringLiteral(".rawpage-part"); }

    // D8-23: AN IMAGE ALREADY DECODED, written whole -- a document's own image at its own size, with what a page picture
    // never has: an alpha channel (its soft mask) and four components. Grey, GreyAlpha, Rgb and Rgba are written as PNG;
    // Cmyk (eight bits each, as the file holds them, `Separated`) and Bits (MSB first, 1 white) as TIFF, Deflate and
    // Group 4. `data` is the rows packed, top first, no padding but a Bits row's own to a whole byte. No resolution is
    // written: an image has none of its own until it is drawn. The part file and the refusals are `open`'s.
    struct Samples {
        enum class Kind { Grey, GreyAlpha, Rgb, Rgba, Cmyk, Bits };
        Kind kind = Kind::Grey;
        int width = 0;
        int height = 0;
        std::vector<unsigned char> data;
    };
    static bool writesTiff(Samples::Kind kind) noexcept { return kind == Samples::Kind::Cmyk || kind == Samples::Kind::Bits; }
    static std::size_t rowBytes(const Samples& samples) noexcept;
    static core::Result<qint64> writeSamples(const QString& path, const Samples& samples, bool overwrite);
    // A PNG file's bytes, in memory (Stage 8 T14, a flow document's pictures): one-bit samples as grey, CMYK as RGB by
    // ISO 32000-1's naive formula -- every other kind as it is.
    static core::Result<std::string> pngBytes(const Samples& samples);
};

} // namespace rawpage::pdf::ops

#endif // RAWPAGE_PDF_OPS_IMAGEWRITER_H
