// pdf/ops/ExportOps -- a document's own images, exported AS THEY ARE. Stage 8 T12 (`Stage8-SaveExport-Plan.md` D8-23;
// guide A-72). The pictures of PAGES are `core/export/ExportRunner`'s, through `pdf/ops/ImageWriter`.
//
// -------------------------------------------------------------------------------------------
// WHICH IMAGES, AND IN WHAT ORDER
// -------------------------------------------------------------------------------------------
// Every image a page DRAWS, as D8-6's walker finds it: in the page's content and its forms, its patterns, its glyph
// procedures, its soft masks' groups and every state of every annotation's appearance -- and inline images. An image
// that is only another's mask is drawn by nothing and goes out as that image's alpha. Each object ONCE, however often it
// is drawn, named by the first page drawing it and its order among the images first drawn there -- the walker's order,
// object number then place -- `<stem>-p<page>-<n><suffix>`, the page number zero-padded to the page count's width so
// the files sort as the pages do. Where a page was not walked to its end, the report says so (`complete`).
//
// -------------------------------------------------------------------------------------------
// WHAT EACH BECOMES (D8-23)
// -------------------------------------------------------------------------------------------
//   * COPIED, byte for byte, as `.jpg`: a JPEG -- its one filter `/DCTDecode` -- whose colour a JPEG file states:
//     grey or RGB (device, calibrated, or a one- or three-component profile), no `/Decode`, no soft mask, no other
//     mask, and the codestream's own component count that one, not an inverted Adobe CMYK.
//   * COPIED, as `.jp2` (a JP2 file) or `.j2k` (a bare codestream): a JPEG 2000 image -- its one filter `/JPXDecode`
//     -- with no soft mask, no mask in its data, no `/Decode`, and no colour space or a grey or RGB one.
//   * DECODED by `pdf/cos/` at its own size: everything else whose filters and colour space we read. PNG for grey and
//     RGB -- a soft mask as alpha, resampled to the image's size by the nearest sample where it is another size; TIFF
//     for one bit (a stencil's painted samples black) and for CMYK, whose samples stay ink.
//   * By the ENGINE: JBIG2, a colour space we do not convert (Separation, DeviceN, Lab), and any stream our decoders
//     refuse -- the image drawn alone in a one-page PDF (`OptimizeOps::onePagePdf`) and its pixels written as PNG, or
//     TIFF for a one-bit image. The engine answers without the mask.
//   * LEFT, and listed: an inline image only the engine could decode (`inlineEngine` -- it has no object to draw
//     alone); one larger than `kMaxPixels` (`tooLarge`); one nobody decodes (`notDecoded`).
// A CMYK image's soft mask, and every image's colour-key or stencil `/Mask`, is not carried -- written into its `why`.
//
// NOTHING IS OVERWRITTEN UNASKED: every name is decided, and checked against the folder, BEFORE the first file is
// written, so a folder holding one of them writes nothing at all (Stage 7 D7-5's rule, `error.export.exists`).
//
// PORTABLE, in `rawpage_ops`: no engine and no platform. The engine's pixels arrive through the callback.

#ifndef RAWPAGE_PDF_OPS_EXPORTOPS_H
#define RAWPAGE_PDF_OPS_EXPORTOPS_H

#include "core/Result.h"
#include "core/doc/Rewrite.h"
#include "core/export/ImageExport.h"

#include <string_view>

namespace rawpage::pdf::ops {

class ExportOps {
public:
    static constexpr long long kMaxPixels = 1LL << 28;

    // `file`, a whole document. Refused by key: what the reader cannot open (`error.export.unreadable`); an encrypted
    // file (`error.pdf.encrypted`, D8-35); a name the folder holds (`error.export.exists`, its name) unless asked; the
    // folder missing (`error.export.writeFailed`). A failure writing one file ends the run with that refusal; the files
    // written before it stay, and its context says how many. `engine` empty: what only it decodes is left, `notDecoded`.
    static core::Result<core::EmbeddedImagesReport> exportImages(std::string_view file, const core::EmbeddedImagesRequest& request,
                                                                 const core::EngineImageDecoder& engine,
                                                                 const core::EmbeddedImagesProgress& progress = {});
};

} // namespace rawpage::pdf::ops

#endif // RAWPAGE_PDF_OPS_EXPORTOPS_H
