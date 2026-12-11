// core/export/ImageExport -- what a picture of a page is written as, the one object that writes it, and what an export of
// a document's own images answers. Stage 8 T12 (`Stage8-SaveExport-Plan.md` D8-22, D8-23; guide A-70, A-72).
//
// A HEADER OF ITS OWN for `core/doc/PdfVersionTarget.h`'s reason: the settings table names two of these enums, and
// `SettingsSchema.h` is included by every settings reader.
//
// -------------------------------------------------------------------------------------------
// WHY THE ENCODERS ARE BEHIND AN INTERFACE IN core/
// -------------------------------------------------------------------------------------------
// `ui/` has Qt's encoders, but `ui/` may not write a file and a batch run (flow K) has no `ui/` (D8-22). The encoders
// are `pdf/ops/ImageWriter`'s -- libpng, libjpeg-turbo, libtiff and BMP by hand -- and `core/export/ExportRunner` reaches
// them through `IDocumentBackend::imageFileWriter`, which hands back one of these: a FILE being written, a page at a
// time, the rows of each page in order as the bands of D8-20 arrive. It never holds a page whole.
//
// -------------------------------------------------------------------------------------------
// WHAT A ROW BECOMES
// -------------------------------------------------------------------------------------------
// The rows come as the rasterizer draws them: BGRA, eight bits, the page on white (`core::RasterImage`).
//   * `Rgb`        -- the three channels, as drawn. sRGB is what the engine draws in, and no profile is written.
//   * `Grey`       -- `greyOf`: Rec. 601's weights in eighths of 256 -- (77 R + 150 G + 29 B + 128) >> 8 -- the formula
//                     the engine's own grey answers use (`PdfiumDocument::imagePixels`), so a test can derive one from the
//                     other exactly.
//   * `BlackWhite` -- that grey against `threshold`: a grey AT OR ABOVE it is white. Or by ERROR DIFFUSION (Floyd and
//                     Steinberg, left to right, the error carried from one band to the next), which keeps the average.
//                     JPEG holds no single bit, so black and white in a JPEG is a grey file of 0s and 255s.
// The resolution is written into every file as the format states one: PNG's `pHYs` in pixels a metre, JPEG's JFIF
// density in dots an inch, BMP's pixels a metre, TIFF's resolution in inches.
//
// -------------------------------------------------------------------------------------------
// NO FILE IS EVER HALF-WRITTEN, AND NONE IS OVERWRITTEN UNASKED (guide A-73)
// -------------------------------------------------------------------------------------------
// The bytes go to a name of their own beside the file (`<name>.rawpage-part`) and become the file only at `finish`.
// `abandon`, or destroying the writer unfinished, removes them. A file of the final name that exists is refused by
// `error.export.exists` when the writer is made unless `overwrite` was asked, and checked again at `finish`.

#ifndef RAWPAGE_CORE_EXPORT_IMAGEEXPORT_H
#define RAWPAGE_CORE_EXPORT_IMAGEEXPORT_H

#include "core/Result.h"

#include <QString>

#include <functional>
#include <optional>
#include <string_view>
#include <vector>

namespace rawpage::core {

struct RasterImage;

enum class ImageFormat { Png, Jpeg, Bmp, Tiff };
enum class ImageColour { Rgb, Grey, BlackWhite };
enum class Monochrome { Threshold, Diffusion };

inline constexpr ImageFormat kImageFormats[] = {ImageFormat::Png, ImageFormat::Jpeg, ImageFormat::Bmp, ImageFormat::Tiff};
inline constexpr ImageColour kImageColours[] = {ImageColour::Rgb, ImageColour::Grey, ImageColour::BlackWhite};

// The token a setting stores and a catalog key's last segment: `png`, `jpeg`, `bmp`, `tiff`.
inline constexpr std::string_view imageFormatName(ImageFormat format) noexcept
{
    switch (format) {
    case ImageFormat::Png: return "png";
    case ImageFormat::Jpeg: return "jpeg";
    case ImageFormat::Bmp: return "bmp";
    case ImageFormat::Tiff: return "tiff";
    }
    return "png";
}

inline std::optional<ImageFormat> imageFormatFromName(std::string_view name) noexcept
{
    for (const ImageFormat format : kImageFormats)
        if (imageFormatName(format) == name) return format;
    return std::nullopt;
}

// The file name's suffix, with its dot.
inline constexpr std::string_view imageFormatSuffix(ImageFormat format) noexcept
{
    switch (format) {
    case ImageFormat::Png: return ".png";
    case ImageFormat::Jpeg: return ".jpg";
    case ImageFormat::Bmp: return ".bmp";
    case ImageFormat::Tiff: return ".tif";
    }
    return ".png";
}

// `rgb`, `grey`, `bw`.
inline constexpr std::string_view imageColourName(ImageColour colour) noexcept
{
    switch (colour) {
    case ImageColour::Rgb: return "rgb";
    case ImageColour::Grey: return "grey";
    case ImageColour::BlackWhite: return "bw";
    }
    return "rgb";
}

inline std::optional<ImageColour> imageColourFromName(std::string_view name) noexcept
{
    for (const ImageColour colour : kImageColours)
        if (imageColourName(colour) == name) return colour;
    return std::nullopt;
}

// The grey of one pixel -- the header's formula, the one every grey and black-and-white file of an export is made with.
inline constexpr unsigned char greyOf(unsigned red, unsigned green, unsigned blue) noexcept
{
    return static_cast<unsigned char>((red * 77u + green * 150u + blue * 29u + 128u) >> 8);
}

struct ImageEncoding {
    ImageFormat format = ImageFormat::Png;
    ImageColour colour = ImageColour::Rgb;
    Monochrome monochrome = Monochrome::Threshold;
    int threshold = 128;      // BlackWhite by threshold: a grey at or above it is white
    int jpegQuality = 90;     // the guide's §3.7 grades JPEG at 90
    int dpi = 150;            // written into the file

    bool operator==(const ImageEncoding&) const = default;
};

// The resolutions an export offers and accepts (D8-22; the guide's §3.7 grades 72, 150, 300 and 600). A document that
// permits printing at low quality only caps every picture of it at `kLowQualityDpi` (D8-25).
inline constexpr int kMinExportDpi = 72;
inline constexpr int kMaxExportDpi = 600;
inline constexpr int kLowQualityDpi = 150;

// ONE FILE BEING WRITTEN. `beginPage`, then that page's rows top to bottom -- each `writeRows` as wide as the page, any
// number of rows, BGRA -- then `endPage`; only a TIFF takes more than one page. `finish` puts the file in place and
// answers its size. Any refusal leaves the writer unusable but for `abandon`, which removes everything it wrote.
// Not thread-safe: one thread at a time, which may change between calls.
class ImageFileWriter {
public:
    virtual ~ImageFileWriter() = default;   // an unfinished writer abandons

    virtual Status beginPage(int width, int height) = 0;
    virtual Status writeRows(const RasterImage& rows) = 0;
    virtual Status endPage() = 0;
    virtual Result<qint64> finish() = 0;
    virtual void abandon() = 0;
};

// ------------------------------------------------------------------------------------------------------------------
// D8-23: A DOCUMENT'S OWN IMAGES, AS THEY ARE
// ------------------------------------------------------------------------------------------------------------------
// `pdf/ops/ExportOps` says what each kind becomes. Each image object once, however often it is drawn, named by the page
// that first draws it and its order there: `<stem>-p<page>-<n><suffix>`.
enum class EmbeddedImageHow {
    Copied,      // the stream's own bytes, a JPEG or JPEG 2000 file byte for byte
    Decoded,     // decoded by `pdf/cos/` at its own size -- PNG, or TIFF for one bit or four components
    Engine,      // decoded by the engine (JBIG2, and what our decoders refuse)
    Left,        // not written; `why` says why
};

struct EmbeddedImage {
    long long object = 0;        // the image's object; for an inline image the content stream's
    bool isInline = false;
    int page = 0;                // 0-based: the first page drawing it
    int order = 0;               // 1-based, among the images first drawn on that page
    int width = 0;               // in samples
    int height = 0;
    EmbeddedImageHow how = EmbeddedImageHow::Left;
    QString file;                // the name written, in the folder; empty when Left
    QString why;                 // Left: `colourSpace <family>`, `notDecoded`, `inlineEngine`; else empty
    qint64 bytes = 0;
};

struct EmbeddedImagesReport {
    std::vector<EmbeddedImage> images;
    bool complete = true;        // every page was walked to its end; false: an image may be missing, and it is said
    bool cancelled = false;      // stopped by the progress callback: `images` is what was done before it
    int written() const noexcept
    {
        int count = 0;
        for (const EmbeddedImage& image : images)
            if (image.how != EmbeddedImageHow::Left) ++count;
        return count;
    }
};

struct EmbeddedImagesRequest {
    QString folder;
    QString stem;                // the document's name without its suffix
    bool overwrite = false;      // a name the folder holds is refused (`error.export.exists`) unless asked
};

// Called between images on the thread doing the work: `done` of `total`. Answering false cancels: the call answers the
// report so far with `cancelled` set -- the files finished before it kept, and counted -- and writes nothing more.
using EmbeddedImagesProgress = std::function<bool(int done, int total)>;

} // namespace rawpage::core

#endif // RAWPAGE_CORE_EXPORT_IMAGEEXPORT_H
