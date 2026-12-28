// core/doc/Rewrite -- a COPY of an open document, written again: what is asked for, and what comes back. Stage 8 T4,
// decisions D8-2, D8-3, D8-4, D8-5 and D8-35 (`Stage8-SaveExport-Plan.md` §3).
//
// -------------------------------------------------------------------------------------------
// A COPY IS NOT A COMMAND, AND THE TAB DOES NOT MOVE (D8-2, Q1)
// -------------------------------------------------------------------------------------------
// An output that renumbers objects -- packed, renumbered, linearized, or under a target version -- is written as a NEW
// FILE and the open document stays where it was: its path, dirty state, undo history and recovery journal, because
// every identity the session holds is an object number. So nothing here is journalled. What the backend hands over is
// a SOURCE (`IDocumentBackend::rewriteSource`): the document as a save would compose it NOW, unsaved edits included,
// held as a snapshot so that the work can run on another thread while the person goes on editing.
//
// `RewriteSource::write` runs D8-3's one pipeline -- the passes, then the writer, then a verify -- into a temporary file
// and reads that file back from its path before answering; `core/doc/CopyRunner` then flushes it and replaces the
// target, as a save does (D3-4). A pass states what it changed as `RewriteEntry`s; at Stage 8 T4 the one pass is D8-35's:
// a signed document's signature VALUES are removed rather than carried over broken.
//
// Pure: QtCore and the standard library -- `rawpage_tests`, under `portable-asan` too.

#ifndef RAWPAGE_CORE_DOC_REWRITE_H
#define RAWPAGE_CORE_DOC_REWRITE_H

#include "core/Result.h"
#include "core/doc/Conformance.h"
#include "core/doc/SpaceAudit.h"
#include "core/export/FlowDocument.h"
#include "core/export/ImageExport.h"
#include "core/text/PageTextModel.h"

#include <QDateTime>
#include <QString>

#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace rawpage::core {

// -------------------------------------------------------------------------------------------
// OPTIMIZING (Stage 8 T7: D8-14 images, D8-16 discards and clean-up)
// -------------------------------------------------------------------------------------------
// What an image of one class becomes (D8-14). An image is judged at the LARGEST size it is drawn at anywhere in the
// document (`pdf/ops/ContentWalker`); above `thresholdPpi` there it is resampled to `targetPpi`; then it is written by
// the class's codec -- and only if that is smaller than it was.
struct ImageClassOptions {
    double targetPpi = 0.0;      // 0: never resampled
    double thresholdPpi = 0.0;   // resampled only above this (at least `targetPpi`)
    int jpegQuality = 0;         // colour and grey: 1 ... 100 offers JPEG beside Flate, the smaller kept; 0: Flate alone
                                 // (lossless), and an image already JPEG or JPEG 2000 is left as it is
    bool operator==(const ImageClassOptions&) const = default;
};

struct ImageOptions {
    bool enabled = false;
    ImageClassOptions colour;       // three or four components
    ImageClassOptions grey;         // one component of more than one bit
    ImageClassOptions monochrome;   // one bit: always CCITT Group 4
    bool operator==(const ImageOptions&) const = default;
};

// D8-16's closed list, each with its meaning in `pdf/ops/OptimizeOps.h`. Discarding for size is NOT sanitizing.
enum Discard : unsigned {
    DiscardFormFields = 1u << 0,        // `/AcroForm` and every widget: REMOVED -- flattening is `content.flatten`'s
    DiscardScripts = 1u << 1,           // document, page, field and link JavaScript
    DiscardThumbnails = 1u << 2,
    DiscardAlternateImages = 1u << 3,
    DiscardLinks = 1u << 4,
    DiscardComments = 1u << 5,          // every annotation that is not a link or a widget, pop-ups with them
    DiscardBookmarks = 1u << 6,
    DiscardMetadata = 1u << 7,          // the catalog's XMP packet and the Info dictionary
    DiscardAttachments = 1u << 8,       // embedded files, `/AF`, file-attachment annotations
    DiscardPrivateData = 1u << 9,       // `/PieceInfo`
    DiscardStructureTree = 1u << 10,    // `/StructTreeRoot`, `/MarkInfo`, every `/StructParent(s)`
};
inline constexpr unsigned kDiscardAll = (1u << 11) - 1u;

// What happens to a copy's fonts (D8-15, Stage 8 T8; each rule is `pdf/ops/FontSubsetter.h`'s header).
struct FontOptions {
    bool subset = false;            // an embedded TrueType, CFF or CID program cut to the glyphs shown, glyph ids kept
    bool unembedStandard = false;   // a standard-14 name with that face's widths: its program taken out
    bool embedMissing = false;      // a font not embedded given the face `RewriteEngine::fonts` answers (PDF/A, T11)
    bool any() const noexcept { return subset || unembedStandard || embedMissing; }
    bool operator==(const FontOptions&) const = default;
};

struct OptimizeOptions {
    ImageOptions images;
    FontOptions fonts;
    unsigned discard = 0;              // `Discard` flags
    bool flateWasteful = false;        // a stream stored with ASCIIHex, ASCII85 or LZW written with Flate
    bool lzwAlways = false;            // Stage 8 T11: an LZW stream written with Flate even where that is larger --
                                       // PDF/A forbids the filter (D8-19); the ASCII filters stay "where not larger"
    bool balancePageTree = false;      // a page tree whose pages are at different depths, or a node of too many kids,
                                       // rebuilt balanced
    bool any() const noexcept { return images.enabled || fonts.any() || discard != 0 || flateWasteful || lzwAlways || balancePageTree; }
    bool operator==(const OptimizeOptions&) const = default;

    // The three built-in profiles (D8-17; a person's own are `core/doc/OptimizeProfile`'s, a `ProfileStore` kind since
    // T9, and the built-ins are named there too). Each cleans up and keeps everything:
    // a profile discards nothing a person did not ask to lose. Each SUBSETS fonts (T8), which changes no pixel, and
    // none unembeds: a reader's Helvetica is not the program the file carried, so the page would look different.
    //   *Lossless*: no image resampled and no lossy codec -- a Flate image written again with a predictor, a one-bit one
    //               in Group 4, each only where smaller; JPEG and JPEG 2000 left as they are.
    //   *Standard*: colour and grey to 150 ppi above 225, JPEG at 80 or Flate, the smaller; one-bit to 300 above 450.
    //   *Smallest*: colour and grey to 96 ppi above 144, JPEG at 60 or Flate; one-bit to 200 above 300.
    static OptimizeOptions lossless() { return profile({}, {}, {}); }
    static OptimizeOptions standard() { return profile({150.0, 225.0, 80}, {150.0, 225.0, 80}, {300.0, 450.0, 0}); }
    static OptimizeOptions smallest() { return profile({96.0, 144.0, 60}, {96.0, 144.0, 60}, {200.0, 300.0, 0}); }

private:
    static OptimizeOptions profile(ImageClassOptions colour, ImageClassOptions grey, ImageClassOptions monochrome)
    {
        OptimizeOptions options;
        options.images = ImageOptions{true, colour, grey, monochrome};
        options.fonts.subset = true;
        options.flateWasteful = true;
        options.balancePageTree = true;
        return options;
    }
};

// A CONFORMING COPY (Stage 8 T11, D8-19 and D8-12; `pdf/ops/ConformanceRepair.h` says what each repair does). With a
// target, the copy is REPAIRED, written, and the written file CHECKED (`pdf/ops/ConformanceChecker`); only when nothing
// but its identification is left is the identification written -- the last thing written -- and the result checked
// again. A copy with anything left claims nothing, and its report says what is left (`RewriteReport::conformance`).
struct ConformanceOptions {
    std::optional<ConformanceTarget> target;   // none: an ordinary copy
    int flattenDpi = 300;                       // a page whose transparency the target forbids is drawn at this (D8-12)
    bool operator==(const ConformanceOptions&) const = default;
};

// What a copy is written as (D8-4, D8-5). All false and 0 is an ordinary rewrite, every number kept -- Stage 7's
// Save As, here for a copy that changes nothing but its file.
struct RewriteOptions {
    bool objectStreams = false;   // objects packed into object streams, indexed by a cross-reference stream
    bool renumber = false;        // numbered from 1 in page order, with no gap
    bool linearize = false;       // ISO 32000-1 Annex F; implies `renumber`
    int version = 0;              // 0: the document's own; 14 ... 17: PDF 1.4 ... 1.7, claimed only when true
    OptimizeOptions optimize{};   // Stage 8 T7: the passes before the writer; none by default
    ConformanceOptions conformance{};   // Stage 8 T11: none by default. PDF/A-1b and X-1a write no object stream

    bool operator==(const RewriteOptions&) const = default;
};

// AN IMAGE ONLY THE ENGINE CAN DECODE (D8-14): a JBIG2 one, for which there is no permissible decoder (Stage 2 guide
// I-06). `pdf/ops/` names no engine (§5.1), so the pipeline hands the backend a ONE-PAGE PDF that draws the image alone
// -- the image's stream and what its dictionary names, copied -- and the backend answers with the pixels PDFium decoded:
// one byte each, 0 black and 255 white, rows top first, at the image's own size. Empty: no engine, the image is left
// and listed (`optimize.imageLeft`, `notDecoded`).
// Stage 8 T12 (D8-23): and `rgb`, three bytes a pixel: the image as the engine DRAWS it, its colour space applied, on
// white -- what an image's export writes when only the engine converts its colour space (Separation, DeviceN, Lab). `grey`
// is the decoded samples, which for a one-component image like a Separation are its tint and not its colour. Empty where
// the engine drew it at another size.
struct EnginePixels {
    int width = 0;
    int height = 0;
    std::vector<unsigned char> grey;
    std::vector<unsigned char> rgb;
};
using EngineImageDecoder = std::function<Result<EnginePixels>(const std::string& onePagePdf)>;

// A FACE FOR A FONT THE FILE DOES NOT CARRY (D8-15, embedding; T11 asks for it). Only `pdf/render/` may reach
// `platform::IFontResolver` (Stage 2 T16), so the pipeline asks the backend, which answers with the face's BYTES: one
// face of an sfnt (TrueType or OpenType), whatever collection it came from. Empty bytes, or a refusal: none. The pass
// checks what the face permits (`OS/2.fsType`) and its advances itself -- the answer is a candidate, not a verdict.
struct FontFaceRequest {
    QString family;          // `/BaseFont`, its subset tag and style suffix taken off
    int weight = 400;
    bool italic = false;
    bool serif = false;
    bool fixedPitch = false;
    bool symbolic = false;
    // Stage 8c T2 (Stage8c-Scripts-Plan.md D8c-3): THIS family or none -- a substitute the resolver would offer in its
    // place is refused (`error.font.noFace`). `core::text::FaceLibrary` asks so, because its table goes down a list of
    // families by its own rule (D8c-3a) and a resolver's Arial answering for an absent Myanmar Text would end that walk
    // on a face that draws nothing of the script. A conforming copy (T11) asks without it and takes the substitute.
    bool exactFamily = false;
};
using EngineFontSource = std::function<Result<std::string>(const FontFaceRequest&)>;

// A PAGE AS A PICTURE, AND ITS TEXT (D8-12, Stage 8 T11): a page whose transparency the target forbids becomes an image
// of itself. The pipeline hands the backend the document as the passes before have left it, whole, and a page's index;
// the backend answers the page DRAWN AS PRINTED WITHOUT ITS ANNOTATIONS -- which stay annotations -- at `dpi`, in
// bands, the engine taken for one band at a time (D8-20's reason: the person may be reading meanwhile), and the
// characters the engine extracts from it (`core/text/PageTextModel`, as search reads a page). `box` is the region
// drawn, the page's crop box in its own unrotated space: the picture covers exactly it. `stop` is asked between bands;
// answering true ends the call with `error.rewrite.cancelled`. Empty renderer: no page is flattened, and each one that
// needed it is listed.
struct EnginePage {
    int width = 0;                       // pixels
    int height = 0;
    std::vector<unsigned char> rgb;      // rows top first, three bytes a pixel
    PdfRect box;                         // where it lies on the page, in points
    text::PageTextModel text;
};
using EnginePageRenderer =
    std::function<Result<EnginePage>(const std::string& pdf, int pageIndex, int dpi, const std::function<bool()>& stop)>;

// What the backend lends a copy's passes: any may be empty, and what it would have served is then left and listed.
struct RewriteEngine {
    EngineImageDecoder images;
    EngineFontSource fonts;
    EnginePageRenderer pages;   // Stage 8 T11
    // Stage 8 T16 (D8-27): a page drawn as printed WITHOUT ITS TEXT -- every text object taken out, a form's too -- and
    // without its annotations, AS SHOWN: its /Rotate applied, so `width` x `height` is the page as a reader sees it.
    // `box` is still its crop box, unrotated; `text` is empty. What a slide lays its text boxes over.
    EnginePageRenderer backdrops;
};

// One fact of a copy, by catalog key: what a pass changed, or why an option was not honoured. `object` is in the
// SOURCE's numbering (-1 for none), `context` the key's argument -- a feature, a field's name.
//   * `rewrite.signatureRemoved`   -- a signature field's value, not carried over (D8-35); `context` its name
//   * `rewrite.permsRemoved`       -- the catalog's `/Perms`, which named a removed signature
//   * `rewrite.versionNeeds`       -- why the target version was not written: `context` the feature and the version
//   * `rewrite.packingWithheld`    -- object streams asked for under a 1.4 target, which has none
// Stage 8 T7's passes (`pdf/ops/OptimizeOps.h` says when each is written):
//   * `optimize.imageWritten`      -- an image written again; `context` "<codec> <width>x<height> <bytes before> <after>"
//   * `optimize.imageKept`         -- an image the codec did not make smaller, left as it was; `context` its size
//   * `optimize.imageLeft`         -- an image the pass will not touch; `context` why: `colourSpace <family>`,
//                                     `colourKey`, `alternates`, `notDecoded`, `decode`, `mask`
//   * `optimize.discarded`         -- what a box took out; `context` its category and how many: "scripts 6"
//   * `optimize.flated`            -- a stream stored with ASCII or LZW written with Flate
//   * `optimize.pageTreeBalanced`  -- the page tree rebuilt; `context` the depth it was
// Stage 8 T8's (`pdf/ops/FontSubsetter.h`), `object` the font dictionary's:
//   * `optimize.fontSubset`        -- a program cut; `context` "<BaseFont> <glyphs kept> <glyphs> <bytes before> <after>"
//   * `optimize.fontKept`          -- an embedded font left whole; `context` "<BaseFont> <why>": `form`, `type3`,
//                                     `refused`, `notSmaller`, `glyphs`, `codes`, `incomplete`, `direct`, `kind`
//   * `optimize.fontUnembedded`    -- a standard-14 font's program taken out; `context` its name
//   * `optimize.fontStandardKept`  -- a standard name whose program stays; `context` "<BaseFont> <why>": `widths`,
//                                     `encoding`, `metrics`, `shared`
//   * `optimize.fontEmbedded`      -- a face embedded; `context` "<BaseFont> <bytes>"
//   * `optimize.fontRefused`       -- a font not embedded; `context` "<BaseFont> <why>": `none`, `fsType`, `widths`,
//                                     `kind`, `refused`, `encoding` (T11: a standard font whose codes WinAnsi reads
//                                     otherwise), `metrics`
// Stage 8 T11's (`pdf/ops/ConformanceRepair.h`, D8-19), each repair of a conforming copy, `object` what it changed:
//   * `conformance.removed`        -- taken out; `context` "<what> <detail>": `annotation <Subtype>`, `action <S>`,
//                                     `additionalActions <holder>`, `javaScript`, `attachment`, `appearance <key>`,
//                                     `alternates`, `hidden <Subtype>` (an annotation nobody sees, which part 1 forbids
//                                     to be hidden: removed, so the page shows what it showed), `widgetAction <S>`,
//                                     `xfa`, `needsRendering` (Stage 9 guide I-02)
//   * `conformance.changed`        -- made legal in place; `context` "<what> <detail>": `flags <before> <after>`,
//                                     `interpolate`, `needAppearances`, `relationship`, `date <Info key>`,
//                                     `buttonAppearance <state>` (Stage 9 guide I-02)
//   * `conformance.added`          -- written new; `context`: `intent sRGB`, `intent shared`, `metadata`,
//                                     `trapped False`, `trimBox`
//   * `conformance.pageFlattened`  -- a page drawn as a picture with its text kept invisible (D8-12); `object` the
//                                     page, `context` "<page number> <dpi> <characters>"
//   * `conformance.pageNotFlattened` -- one that needed it and was not: `context` "<page number> <why>": `none` (no
//                                     engine), `refused`, `unread`
//   * `conformance.identified`     -- the identification written, the last thing: `context` the target's name
//   * `conformance.notIdentified`  -- the identification was not written although nothing else was left: `context` why
//   * `conformance.notRepaired`    -- a repair that could not be made, the copy then not claimed: `context` "metadata
//                                     <property>" (a value a packet cannot hold), `xmpIdentifiers`
struct RewriteEntry {
    QString key;
    long long object = -1;
    QString context;
};

struct RewriteReport {
    QString header;               // the header line written, `%PDF-1.7`
    bool versionWritten = false;  // `RewriteOptions::version` is that header
    bool linearized = false;
    long long objects = 0;        // objects the copy holds that its trailer reaches
    long long objectStreams = 0;
    long long packed = 0;         // objects inside them
    int pages = 0;
    qint64 bytes = 0;
    int signaturesRemoved = 0;
    std::vector<RewriteEntry> entries;
    // Stage 8 T11 (D8-19): a conforming copy's own file checked against the target asked for, and whether it CLAIMS
    // it -- its identification written, which happens only when nothing else was left. Unset for an ordinary copy.
    // Not claimed, `conformance->violations` is what is left (its identification's absence among them).
    std::optional<ConformanceReport> conformance;
    bool claimed = false;
};

// Called between the pipeline's steps, on the thread running it: `done` of `total`. Answering false cancels, and the
// call ends with `error.rewrite.cancelled` and no file.
using RewriteProgress = std::function<bool(int done, int total)>;

// Stage 8 T9 (D8-17, THE ESTIMATE IS THE RESULT): a copy made and verified IN MEMORY -- the bytes a save of it writes,
// what the pipeline did, and where those bytes are (D8-13), which is what the optimizer shows per category.
struct BuiltCopy {
    std::string bytes;      // the whole file; `report.bytes` is its size
    RewriteReport report;
    SpaceAudit audit;       // of `bytes`: its sum is `bytes`' size
};

// WHAT A COPY SAYS OF ITSELF -- Stage 8 guide I-35 (D8-9, as the user decided it 2026-12-12). Handed to
// `IDocumentBackend::rewriteSource` by `CopyRunner` for a copy it makes; empty for anything else that reads a snapshot.
//   `modified`: the copy's date, composed into the snapshot as a save composes its own -- written beside the unsaved
//               update and never instead of one, so a copy holding changes the file on disk does not have is dated and
//               a copy of an unchanged document keeps the document's date. A copy's own passes are not a change.
//   `producer`: its `/Producer` and `pdf:Producer` (`pdf/ops/MetadataOps::produce`); empty, the source's as written.
struct CopyStamp {
    std::optional<QDateTime> modified;
    QString producer;
};

class RewriteSource {
public:
    virtual ~RewriteSource() = default;

    virtual int pageCount() const = 0;
    // Signatures a copy will NOT carry: each field holding one, read first-party (`pdf/ops/SignatureFields`).
    virtual int signatureCount() const = 0;

    // The pipeline into `temporaryPath` -- a name nothing holds, which this creates -- verified FROM THAT PATH. On any
    // failure, a cancel included, the file does not exist and the refusal is by key: `error.rewrite.cancelled`,
    // `error.rewrite.writeFailed` (the path), `error.rewrite.verifyFailed` (what failed), the writers' own
    // (`error.pdf.*`). Callable from any thread, once at a time: the snapshot is the source's own.
    virtual Result<RewriteReport> write(const RewriteOptions& options, const QString& temporaryPath,
                                        const RewriteProgress& progress) = 0;

    // Stage 8 T9 (D8-17): `write`'s pipeline with the file held in MEMORY -- the passes, the writer, and the same verify,
    // of the bytes made -- and the audit of those bytes. Nothing is written to disk. `progress` asks as `write`'s does,
    // the file's step (2) excepted; the refusals are `write`'s. Any thread, once at a time, as `write`.
    virtual Result<BuiltCopy> build(const RewriteOptions& options, const RewriteProgress& progress) = 0;
    // `copy.bytes` -- THOSE bytes, which `build` verified -- written into `temporaryPath`, which this creates as `write`
    // does, and READ BACK FROM IT: the file is exactly those bytes, or it is removed and the refusal is
    // `error.rewrite.verifyFailed` (`bytes`); `error.rewrite.writeFailed` (the path) for a file that could not be made.
    // Reads no snapshot: any thread, beside anything.
    virtual Result<RewriteReport> put(const BuiltCopy& copy, const QString& temporaryPath) = 0;

    // Stage 8 T7 (D8-13): where the source's bytes are -- as a save would write it (`asSaved`: the file on disk with
    // the unsaved update after it), and as a plain copy would (`asCopied`: what its trailer reaches, written once). Pure
    // reading; any thread, once at a time, as `write`.
    struct Audits {
        SpaceAudit asSaved;
        SpaceAudit asCopied;
    };
    virtual Result<Audits> audit() = 0;

    // Stage 8 T10 (D8-18): the source AS A SAVE WOULD WRITE IT, checked against all five targets
    // (`pdf/ops/ConformanceChecker`) -- the numbering every identity in the session uses, so a violation's object is the
    // object the person has. Pure reading; any thread, once at a time, as `write`.
    virtual Result<ConformanceReports> checkConformance() = 0;

    // Stage 8 T12 (D8-23): the source's OWN IMAGES, as a save would write it, exported as they are into
    // `request.folder` (`pdf/ops/ExportOps` says what each becomes and how it is named). The refusals and the cancel are
    // `ExportOps::exportImages`'. Any thread, once at a time, as `write`.
    virtual Result<EmbeddedImagesReport> exportImages(const EmbeddedImagesRequest& request, const EmbeddedImagesProgress& progress) = 0;

    // Stage 8 T14 (D8-26): the PICTURES pages `pages` (0-based, ascending) draw, as a save would write the source -- each
    // placement where it stands and the bytes of a file of its image (`pdf/ops/ExportOps::flowPictures` says which).
    // Refused only for a source whose pages cannot be found (`error.export.unreadable`). Any thread, once at a time, as
    // `write`.
    virtual Result<FlowPictures> flowPictures(const std::vector<int>& pages) = 0;

    // Stage 8 T16 (D8-27): pages `pages` (0-based, ascending) each drawn WITHOUT ITS TEXT at `dpi`, as a save would write
    // the source (`RewriteEngine::backdrops`), each a JPEG of the page as shown -- `box` its crop box, `width` and
    // `height` the picture's pixels. A page the engine could not draw is left out and counted in `left`; no renderer,
    // every page left. Never refused. Any thread, once at a time, as `write`.
    virtual Result<FlowPictures> pageBackdrops(const std::vector<int>& pages, int dpi) = 0;

    // Stage 8 guide I-62: each REGION drawn as printed (`RewriteEngine::pages`) at `dpi` and cut out of its page -- a
    // figure a flow document places as a picture -- each a PNG whose `box` is the region. A region the engine could not
    // draw is left out and counted in `left`; no renderer, every region left. Never refused. Any thread, once at a time,
    // as `write`.
    virtual Result<FlowPictures> pageRegions(const std::vector<FlowRegion>& regions, int dpi) = 0;
};

} // namespace rawpage::core

#endif // RAWPAGE_CORE_DOC_REWRITE_H
