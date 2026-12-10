// pdf/ops/OptimizeOps -- the optimizing passes of a COPY: what a person discards, the images written again, and the
// clean-up. Stage 8 T7, decisions D8-14 and D8-16 (`Stage8-SaveExport-Plan.md` §3.4; guide A-47 ... A-51). The fonts are
// T8's (D8-15). Run by `pdf/ops/DocumentRewriter` (D8-3) after D8-35's signature pass and before the writer, as ONE set
// of replaced objects composed onto the source; nothing here writes a file or touches an open document.
//
// -------------------------------------------------------------------------------------------
// DISCARDS -- D8-16's closed list, each with the meaning it has here (`core::Discard`)
// -------------------------------------------------------------------------------------------
//   * form fields      -- `/AcroForm` and every widget a page lists. REMOVED: to keep a form's look, flatten it first
//                         (`content.flatten`, D8-11), which is a command on the open document, then copy.
//   * scripts          -- the `/JavaScript` name tree; an `/OpenAction` that is JavaScript; every `/AA` -- the
//                         catalog's, a page's, an annotation's, a field's; a link's `/A` that is JavaScript (the link
//                         stays, going nowhere).
//   * thumbnails       -- every page's `/Thumb`.
//   * alternate images -- every image's `/Alternates`.
//   * links            -- every Link annotation.
//   * comments         -- every annotation that is not a link or a widget: their pop-ups and replies with them.
//   * bookmarks        -- `/Outlines`, and a `/PageMode` that opened them.
//   * metadata         -- the catalog's and every page's `/Metadata`, and the trailer's Info dictionary.
//   * attachments      -- `/EmbeddedFiles`, the catalog's and the pages' `/AF`, every FileAttachment annotation.
//   * private data     -- `/PieceInfo` on the catalog and the pages.
//   * structure tree   -- `/StructTreeRoot`, `/MarkInfo`, every page's `/StructParents` and annotation's `/StructParent`.
// What a box takes out is reached by nothing afterwards, and the writer -- which writes only what the trailer reaches
// -- drops it. **Discarding for size is not sanitizing** (D8-16): marked content stays in the streams, a removed
// object's bytes are gone from the COPY only, and the security claim is Stage 10's.
//
// -------------------------------------------------------------------------------------------
// IMAGES -- D8-14
// -------------------------------------------------------------------------------------------
// Each image XObject the trailer reaches, but those that are another image's mask, which follow it. Its class is its
// colour: ONE BIT of one component (or a stencil) is monochrome; one component of more is grey; three or four, or an
// Indexed space over those, colour. Its size is the LARGEST it is drawn anywhere (`ContentWalker`, every page,
// appearance and pattern): above the class's threshold there, it is resampled to the target -- by area, its soft mask
// and its stencil mask by the same ratio -- and only when every page was walked whole, since a placement nobody saw
// could be larger. Then it is written by its class's codec -- Group 4 for monochrome; for grey and colour JPEG at the
// profile's quality and Flate with the PNG predictor, the SMALLER; Flate alone where the profile is lossless; an Indexed
// image resampled is also offered as Indexed, its indices by the nearest sample, since expanded to its base it can be
// larger than it was (guide A-47 found the corpus's 315-byte palette image so) -- and
// **written only if that is smaller than it was**, else kept and said (`optimize.imageKept`).
// **Left, and listed** (`optimize.imageLeft`) with why: a colour space that is not device, calibrated, ICC or Indexed
// over those (`colourSpace Separation`); a colour-key mask (a lossy codec moves the keyed samples off the key); kept
// `/Alternates`; an Indexed image with a `/Decode`; a CMYK JPEG stored inverted (`inverted`); a JPEG 2000 image carrying
// its own mask; and anything that does not decode to the samples its dictionary promises (`notDecoded`).
// Under a lossless profile a JPEG or JPEG 2000 image is left as it is and not listed: there is nothing lossless to do.
// **JBIG2 is decoded by the ENGINE** (Stage 2 guide I-06): the image, alone on a page, is handed to the backend's
// `EngineImageDecoder`, and its pixels are written in Group 4 only if that is smaller. Without one it is left,
// `notDecoded`.
//
// -------------------------------------------------------------------------------------------
// CLEAN-UP -- D8-16
// -------------------------------------------------------------------------------------------
//   * A stream whose filters begin with ASCIIHex, ASCII85 or LZW has those undone and is written with Flate before the
//     filters that follow -- an image codec stays -- where that is not larger (`optimize.flated`).
//   * A page tree whose pages are not all at one depth, or with a node of more than 32 kids, is rebuilt as the
//     assembler builds one (`DocumentAssembler::kMaxKids`): the root keeps its number, every page its own number with
//     the four inheritable attributes written on it, new nodes between (`optimize.pageTreeBalanced`).
//   * Unreferenced objects and superseded revisions need no pass: the writer writes what the trailer reaches, once.
//   * Object streams are the writer's option (`RewriteOptions::objectStreams`).
//
// PORTABLE, in `rawpage_ops`: no engine and no platform. JBIG2's pixels arrive through the callback.

#ifndef RAWPAGE_PDF_OPS_OPTIMIZEOPS_H
#define RAWPAGE_PDF_OPS_OPTIMIZEOPS_H

#include "core/Result.h"
#include "core/doc/Rewrite.h"
#include "pdf/cos/CosObject.h"

#include <functional>
#include <optional>
#include <utility>
#include <string>
#include <string_view>
#include <vector>

namespace rawpage::pdf::cos {
class ObjectDelta;
class XrefTable;
} // namespace rawpage::pdf::cos

namespace rawpage::pdf::ops {

class OptimizeOps {
public:
    static constexpr int kMaxKids = 32;

    // Every pass `options` asks for, over `table` (loaded over the buffer it reads), into `delta` -- which must be EMPTY
    // and made over `table`: what changes is replaced, a new page-tree node added. What each pass did is appended to
    // `entries`. Refused only for a delta that is not empty; a pass that cannot read something leaves it and says so.
    // Stage 8 T9 (guide A-60, §3.8's *cancel to stopped* within 1 s): `stop` is asked before each pass, each image and
    // each font program -- the units whose work is a scanned page's decode and encode -- and answering true ends the
    // run with `error.rewrite.cancelled` and `delta` as it stood, which the caller then discards. Empty: never stopped.
    static core::Status run(cos::XrefTable& table, const core::OptimizeOptions& options, const core::RewriteEngine& engine,
                            cos::ObjectDelta& delta, std::vector<core::RewriteEntry>& entries,
                            const std::function<bool()>& stop = {});

    // The one-page PDF that draws image `number` alone -- its stream and the `/JBIG2Globals` it names -- at its own size,
    // which an `EngineImageDecoder` is handed. Empty when `number` is no image.
    static std::string onePagePdf(cos::XrefTable& table, long long number);

    // Stage 8 T11 (D8-12): eight-bit RGB samples as an image XObject's dictionary -- its size, `/DeviceRGB`, its filter
    // -- and its encoded data: JPEG at `jpegQuality`, 4:4:4 (D8-14(c)), or Flate with the PNG predictor, the SMALLER.
    // `jpegQuality` 0: Flate alone. Nothing for samples that are not `width` x `height` x 3.
    static std::optional<std::pair<cos::CosObject, std::string>> rgbImage(const std::vector<unsigned char>& rgb, int width,
                                                                          int height, int jpegQuality);
};

} // namespace rawpage::pdf::ops

#endif // RAWPAGE_PDF_OPS_OPTIMIZEOPS_H
