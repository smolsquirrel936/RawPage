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
#include "core/export/FlowDocument.h"
#include "core/export/ImageExport.h"

#include <string_view>
#include <vector>

class QDateTime;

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

    // Stage 8 T14 (D8-26): the pictures pages `pages` of `file` draw, for a flow document (`core/export/FlowDocument`).
    // Each PLACEMENT is one picture -- an image drawn twice is in the flow twice -- at its box on the page (the unit
    // square through its matrix, before the page's /Rotate) and its own size in samples. The bytes are a JPEG's as the
    // document holds it, where the image above would be COPIED as `.jpg`; else a PNG of its samples, decoded as above or
    // drawn by the engine, a one-bit image as grey and a CMYK one as RGB (`ImageWriter::pngBytes`). A placement whose
    // image is LEFT above is counted in `left`, and so is one past the walker's `kMaxPlacements` of an image. Refused:
    // what the reader cannot open (`error.export.unreadable`); an encrypted file (`error.pdf.encrypted`).
    static core::Result<core::FlowPictures> flowPictures(std::string_view file, const std::vector<int>& pages,
                                                         const core::EngineImageDecoder& engine);

    // Stage 8 T16 (D8-27): pages `pages` of `file` each drawn by `engine` WITHOUT ITS TEXT, as shown, at `dpi` -- clamped
    // to 72 ... 600 -- and kept as a JPEG at quality `kBackdropQuality`: a slide's picture. A page `engine` refuses, or
    // whose samples do not encode, is counted in `left`; an empty `engine` leaves every page. Never refused.
    static constexpr int kBackdropQuality = 85;
    static core::Result<core::FlowPictures> pageBackdrops(std::string_view file, const std::vector<int>& pages, int dpi,
                                                          const core::EnginePageRenderer& engine);

    // Stage 8 guide I-62: each region of `regions` (`core::FlowRegion`) cut out of its page drawn as printed by `engine`
    // at `dpi` -- clamped to 72 ... 600 -- each page drawn once however many regions it holds, and kept as a PNG: a
    // figure's picture, whose `box` is the region. A region the engine refuses, outside its page, or whose samples do
    // not encode, is counted in `left`; an empty `engine` leaves every region. Never refused.
    static core::Result<core::FlowPictures> pageRegions(std::string_view file, const std::vector<core::FlowRegion>& regions, int dpi,
                                                        const core::EnginePageRenderer& engine);

    // Stage 8 T14: a writer's files (`core::FlowFiles`) put at `path`, and its pictures in the folder beside it. Every
    // name is checked BEFORE anything is written: `path`, or one of the folder's names, already there and `overwrite`
    // false refuses by `error.export.exists` (the name). Each file written to a part file and renamed; a failure is
    // `error.export.writeFailed` (the path), the files written before it left as they are -- the pictures first, the
    // document last, so a document never points at a picture not yet there. Answers the bytes written.
    static core::Result<qint64> writeFlowFiles(const core::FlowFiles& files, const QString& path, bool overwrite);
    // Stage 8 T15 (D8-27): `IDocumentBackend::convertThroughOffice` -- the copy into a scratch folder of its own under the
    // system's temporary folder, the conversion asked there, its file put at `path` by `writeFlowFiles`, the folder
    // removed whatever happens. Since Stage 8 guide I-64 (`Deferred-Work.md` DW-6): a folder that cannot be removed --
    // something still holds a file in it -- is logged, not passed over in silence; and each conversion first sweeps the
    // folders earlier runs left (`sweepOfficeScratch`, older than `kOfficeScratchStaleSeconds`).
    static core::Result<qint64> convertThroughOffice(core::RewriteSource& source, const core::OfficeConversion& convert,
                                                     const QString& path, bool overwrite);
    // The scratch folders' names begin so, under the system's temporary folder.
    static constexpr const char* kOfficeScratchPrefix = "RawPage-office-";
    // An HOUR: no conversion uses its folder that long -- the bridge's backstop ends Word at ten minutes
    // (`WinOfficeBridge::kDeadline`) -- so a folder older is one nothing will remove but this.
    static constexpr int kOfficeScratchStaleSeconds = 3600;
    // Removes every folder under `root` named `kOfficeScratchPrefix`... and last changed before `olderThan`, with what it
    // holds; a folder something still holds a file in is left for the next sweep. Answers how many went.
    static int sweepOfficeScratch(const QString& root, const QDateTime& olderThan);
};

} // namespace rawpage::pdf::ops

#endif // RAWPAGE_PDF_OPS_EXPORTOPS_H
