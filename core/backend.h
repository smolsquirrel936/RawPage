// The ENGINE boundary. Interfaces only -- no implementation, and no PDF engine.
//
// ---------------------------------------------------------------------------------------------
// WHAT THIS FILE IS.
//
// The second of the two interface headers this architecture rests on. `platform/platform.h` is the
// OS boundary; this is the boundary between the domain and whatever reads and writes PDF bytes.
// Together they are what makes `core/` testable with no display and no engine linked, and what
// makes the engine replaceable -- Tech-Stack-Plan.md 4.2 states the rule, and this file is the
// half of it that faces `pdf/`.
//
// ---------------------------------------------------------------------------------------------
// WHAT IS AND IS NOT ALLOWED TO BE HERE, AND WHY IT IS MACHINE-CHECKED.
//
// This file is included by `core/`, `pdf/`, `ui/` and `app/`. So it carries its OWN layer-lint
// entry, the same treatment platform/platform.h has and for the same reason: if an `FPDF_` symbol,
// a PDFium header or a QtGui type ever reaches it, every one of those layers acquires the
// dependency transitively, and the failure would not show up here -- it would show up as the Linux
// portable-asan job no longer being able to build `core/`, which is the mechanical proof that the
// domain layer is portable. Prose in a header comment is not a rule; the gate is.
//
// The concrete consequence, and it is the one thing to remember about this file: WHAT CROSSES THIS
// BOUNDARY IS BUFFERS AND CALLBACKS. No PDFium object, no PDFium handle, no exception, no heap
// ownership, and no Qt GUI type. `IPageRasterizer` therefore hands back a `RasterImage` -- width,
// height, stride, format, bytes -- and NOT a `QImage`, which is QtGui and which `core/` may not
// name (CLAUDE.md convention 3, the same rule that made `core/cmd/Chord` first-party rather than a
// `QKeySequence`). `ui/` wraps those bytes in a `QImage` at the far side, where QtGui is allowed.
//
// ---------------------------------------------------------------------------------------------
// WHY ALL SEVEN INTERFACES ARE DECLARED NOW, WHEN STAGE 2 IMPLEMENTS TWO OF THEM.
//
// Decision D2-7 (Stage2-Rendering-Plan.md 3), which is Implementation-Plan.md's own instruction --
// "declared now, even where unimplemented, so later stages add no boundary". A boundary added later
// is a boundary added under pressure, by whoever needed one method, in the shape that one call site
// wanted.
//
// AN UNIMPLEMENTED INTERFACE RETURNS AN EXPLICIT NOT-IMPLEMENTED `Result`, NEVER A SILENT SUCCESS
// AND NEVER AN EMPTY VALUE. That is CLAUDE.md convention 6 -- written about `platform/` and not in
// the least platform-specific: a stub that quietly succeeds lets a caller believe a page was
// extracted or a signature applied, and that surfaces stages later as data nobody produced.
// `notImplementedError()` below is the one way to say it, and `unimplementedBackendInterfaces()`
// makes "not built yet" a countable, printable fact rather than something a caller discovers by
// getting no result.
//
// ---------------------------------------------------------------------------------------------
// DECLARED SURFACE VERSUS FINISHED SIGNATURE -- read this before adding a method.
//
// The SEVEN INTERFACES are the boundary and they are all here. A METHOD whose parameter type is a
// later stage's vocabulary is added in the same change as that type, and every such type is
// forward-declared in one block below with the file and stage that brings it, so the coupling is
// visible rather than discovered. Adding a method to one of these seven is ordinary work; adding an
// EIGHTH interface is an architectural decision and belongs in a plan, not in a diff.

#ifndef RAWPAGE_CORE_BACKEND_H
#define RAWPAGE_CORE_BACKEND_H

#include "core/Geometry.h"
#include "core/Result.h"
#include "core/Snap.h"
#include "core/doc/Assembly.h"   // Stage 7 T7: `assemblySource` hands its owner a `unique_ptr` of it
#include "core/doc/Merge.h"      // Stage 7 T10: `mergeFiles` answers a `MergedDocument` by value
#include "core/doc/Rewrite.h"    // Stage 8 T4: `rewriteSource` hands its owner a `unique_ptr` of it

#include <QByteArray>
#include <QDateTime>      // Stage 8 T5: the modification date a save writes (D8-9)
#include <QLatin1String>
#include <QString>

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace rawpage::core {

// =======================================================================================
// Vocabulary that arrives later, forward-declared here
// =======================================================================================
// Each is a type this boundary genuinely names, owned by another file, listed with the stage that
// creates it. A forward declaration is how an interface is declared ahead of its vocabulary; the
// list is short on purpose, and it is the checkable record of what this header is waiting for.

class PageTree;              // core/doc/PageTree.h        -- Stage 2 T9 (read half, D2-5)
class RepairReport;          // core/doc/RepairReport.h    -- Stage 2 T8
class Permissions;           // core/doc/Permissions.h     -- Stage 3 T4 (pre-flight half, D3-7)
struct DocumentId;           // core/doc/DocumentId.h      -- Stage 3 T4
class Outline;               // core/doc/Outline.h         -- Stage 4 T4 (read half, D4-3)
class Destinations;          // core/doc/Destinations.h    -- Stage 4 T4 (read half, D4-3)
struct Metadata;             // core/doc/Metadata.h        -- Stage 4 T4 (Info, D4-4); Info and XMP, edited, Stage 8 T5 (D8-8)
class PageTransitions;       // core/doc/PageTransitions.h -- Stage 4 T10 (D4-12)
class AnnotationStore;       // core/doc/AnnotationStore.h -- Stage 6 T2 (read half, D6-3)
struct Annotation;           // core/doc/Annotation.h      -- Stage 6 T2; the sink's intents from T3
struct AnnotationPlacement;  // core/doc/Annotation.h      -- Stage 6 T3
struct AnnotationId;         // core/doc/Annotation.h      -- Stage 6 T14 (a sound's samples, D6-18)
class Attachments;           // core/doc/Attachments.h     -- Stage 6 T11 (D6-17)
struct AttachmentRef;        // core/doc/Attachments.h     -- Stage 6 T11
struct DocumentAttachment;   // core/doc/Attachments.h     -- Stage 6 T11
struct Fdf;                  // core/doc/Fdf.h             -- Stage 6 T13 (D6-20)
enum class ExchangeFormat : std::uint8_t;   // core/doc/Fdf.h -- Stage 6 T13
class PageMap;               // core/doc/PageMap.h         -- Stage 7 T2 (D7-3)
struct PageCommandReport;    // core/doc/PageMap.h         -- Stage 7 T2 (D7-2)
struct DuplicatedPages;      // core/doc/PageMap.h         -- Stage 7 T2
struct AnnotationCopy;       // core/doc/Annotation.h      -- Stage 7 T2
struct CopiedPages;          // core/doc/CopiedPages.h     -- Stage 7 T5 (D7-4, D7-6)
struct InsertedPages;        // core/doc/CopiedPages.h     -- Stage 7 T5
struct StampPage;            // core/doc/Annotation.h      -- Stage 7 T13 (D7-36)
struct PageBoxes;            // core/doc/Page.h            -- Stage 7 T9 (D7-15)
struct PageContentWrap;      // core/doc/Page.h            -- Stage 7 T9 (D7-7, D7-32)
struct PageLabelSpec;        // core/doc/Page.h            -- Stage 7 T9
struct PageThumbnail;        // core/doc/Page.h            -- Stage 7 T9
struct PageDecoration;       // core/doc/HeaderFooter.h    -- Stage 7 T14 (D7-7)
struct DecorationEntry;      // core/doc/HeaderFooter.h    -- Stage 7 T15 (D7-45)
struct StampImage;           // core/doc/Annotation.h      -- Stage 6 T10; an image page at Stage 7 T15
enum class DecorationKind : std::uint8_t;   // core/doc/HeaderFooter.h -- Stage 7 T14
struct OutlineItem;          // core/doc/Outline.h         -- Stage 7 T11 (D7-10)
struct HeadingLine;          // core/doc/OutlineGenerator.h -- Stage 7 T11
struct TableOfContents;      // core/doc/TableOfContents.h -- Stage 7 T11 (D7-11)
enum class OutlineFormat : std::uint8_t;   // core/doc/OutlineExchange.h -- Stage 7 T11
class LayerTree;             // core/doc/LayerTree.h       -- Stage 7 T17 (D7-9)
struct LayerId;              // core/doc/LayerTree.h       -- Stage 7 T17
class TagTree;               // core/doc/TagTree.h         -- Stage 7 T18 (D7-10, D7-48)
class FormModel;             // core/doc/FormModel.h       -- Stage 9 T3 (D9-2)
struct FormField;            // core/doc/FormField.h       -- Stage 9 T5 (D9-1, D9-4): the sink's form intent
struct TagHeading;           // core/doc/TagTree.h         -- Stage 7 T18
struct MarkedContentBox;     // core/doc/TagTree.h         -- Stage 7 T18
enum class TagExportFormat : std::uint8_t;   // core/doc/TagTree.h -- Stage 7 T18 (D7-25)

namespace render {
struct RenderRequest;        // core/render/RenderRequest.h -- Stage 2 T10
}
namespace text {
class PageTextModel;         // core/text/PageTextModel.h   -- Stage 5
struct SearchUnit;           // core/text/SearchUnit.h      -- Stage 5 T8 (D5-12)
}
namespace security {
struct SignatureRequest;     // core/security/SignatureRequest.h -- Stage 11
}

// =======================================================================================
// Value types crossing the boundary
// =======================================================================================

// An open document, as far as anything outside `pdf/` is concerned: an opaque token. It is
// deliberately NOT a pointer -- a pointer invites a caller to guess at what it points to, and the
// whole point of this boundary is that the engine's own object graph never leaves `pdf/`.
struct DocumentHandle {
    std::uint64_t id = 0;

    bool isValid() const noexcept { return id != 0; }

    friend bool operator==(DocumentHandle a, DocumentHandle b) noexcept { return a.id == b.id; }
    friend bool operator!=(DocumentHandle a, DocumentHandle b) noexcept { return a.id != b.id; }
};

// How a raster buffer's bytes are laid out. Both are 32 bits per pixel in BGRA byte order on a
// little-endian machine, which is what PDFium produces and what QImage::Format_ARGB32 and
// Format_RGB32 consume without a conversion -- so `ui/` wraps the bytes rather than copying them.
// The alpha byte is the only difference: `Bgrx8888` carries no transparency and its fourth byte is
// padding, which is the ordinary case for a page rendered onto white.
// HOW A SAVE WRITES THE FILE -- Stage 7 T6, D7-25 (`Stage7-Assembly-Plan.md` §3). `Append`: the newest revision on
// disk copied verbatim and the update after it (D3-4) -- every signed byte range intact. `Rewrite`: ONE revision of
// what the trailer reaches, every object at its own number and generation (`pdf/cos/FullWriter`) -- what deleting
// pages leaves behind is gone, and a signature over the old bytes no longer verifies. Which one a save uses is
// `core/doc/SaveCoordinator`'s policy; the backend writes what it is asked.
enum class SaveForm { Append, Rewrite };

// WHERE A DOCUMENT OPENED FROM BYTES CAME FROM -- Stage 7 T7 (D7-30): `IDocumentBackend::openBytes`' refusal names it.
// `Attachment`: an attached PDF (Stage 6 T11, D6-17), refused by `error.edit.attachmentCopy`. `Assembly`: a new
// document an extract made (D7-5), refused by `error.edit.unsavedAssembly`. Both are read-only until Saved As.
enum class BytesOrigin { Attachment, Assembly };

enum class PixelFormat {
    Bgra8888,   // ← QImage::Format_ARGB32 (not premultiplied)
    Bgrx8888,   // ← QImage::Format_RGB32
};

// The rasterizer's output. Bytes and geometry -- no image class, no engine bitmap, no ownership
// crossing the boundary. `bytesPerLine` is carried rather than computed because a rasterizer is
// entitled to align its rows, and a caller that assumes `width * 4` on a padded buffer draws
// diagonal garbage -- a bug that looks like a rendering defect rather than an arithmetic one.
struct RasterImage {
    int         width = 0;
    int         height = 0;
    int         bytesPerLine = 0;
    PixelFormat format = PixelFormat::Bgra8888;
    QByteArray  pixels;

    bool isValid() const noexcept
    {
        return width > 0 && height > 0 && bytesPerLine >= width * 4
               && pixels.size() >= static_cast<qsizetype>(bytesPerLine) * height;
    }
};

// Asked for a password when a document is encrypted (D2-6). `attempt` is 1-based, so a caller can
// say "that was wrong, try again" on the second ask without keeping its own counter, and returning
// `std::nullopt` means the user gave up -- which is `ErrorCode::Cancelled`, not a failure to open.
//
// It is a CALLBACK rather than a password parameter because the engine is what discovers the file
// is encrypted, and it may discover it after reading a good deal of the file. A caller with no user
// to ask (the batch runner, a test) passes a callback that returns `std::nullopt` immediately.
using PasswordCallback = std::function<std::optional<QString>(int attempt)>;

// What OCR is asked to produce. Both modes recognize the same pixels; they differ in what is
// written back -- an invisible text layer behind the original image, or replacement text.
enum class OcrOutputMode {
    SearchableImage,
    EditableText,
};

struct OcrPageResult {
    QString text;
    double  confidence = 0.0;   // 0..1 over the page as a whole
};

// AN OPEN IN PIECES -- Stage 5 T9 (D5-13 as amended at T3). Where one has got to: the opening it is,
// whether it is DONE (and then the handle, registered exactly as `open()` registers one), and whether
// the NEXT piece needs the engine -- which is what tells a caller where to run it: an engine piece as a
// task on the render thread, every other piece (reading the file, the first-party reading) anywhere but
// the UI thread.
using OpeningId = std::uint64_t;

struct OpenProgress {
    OpeningId      opening = 0;
    bool           done = false;
    bool           nextNeedsEngine = false;
    DocumentHandle handle;           // valid once `done`
};

// One hit from the cross-file index (Stage 16; risk R2 -- Xapian is GPL, so the index is ours).
struct IndexHit {
    QString path;
    int     pageIndex = 0;
    double  score = 0.0;
};

// =======================================================================================
// The census
// =======================================================================================
// Declared before the interfaces because `IDocumentBackend` reports its own membership of it.

enum class BackendInterface : std::size_t {
    DocumentBackend = 0,
    PageRasterizer,
    TextExtractor,
    Mutation,
    Signer,
    OcrEngine,
    Indexer,
};

inline constexpr std::size_t kBackendInterfaceCount = 7;

inline const std::array<std::string_view, kBackendInterfaceCount>& backendInterfaceNames()
{
    static constexpr std::array<std::string_view, kBackendInterfaceCount> kNames{
        "IDocumentBackend", "IPageRasterizer", "ITextExtractor", "MutationSink",
        "ISigner", "IOcrEngine", "IIndexer",
    };
    return kNames;
}

inline std::string_view backendInterfaceName(BackendInterface which)
{
    return backendInterfaceNames()[static_cast<std::size_t>(which)];
}

// THE ONE WAY TO SAY "NOT BUILT YET" (D2-7). The message is a catalog key, never a sentence, for
// the reason core/Result.h gives: `core/` holds no user-facing English. The context names the
// interface and the method, untranslated, because that is the part a support log needs and the
// part no translator can supply.
inline constexpr QLatin1String kBackendNotImplementedKey{"error.backend.notImplemented"};

inline Error notImplementedError(BackendInterface which, std::string_view method)
{
    QString where = QString::fromUtf8(backendInterfaceName(which).data(),
                                      static_cast<qsizetype>(backendInterfaceName(which).size()));
    if (!method.empty()) {
        where += QLatin1String("::");
        where += QString::fromUtf8(method.data(), static_cast<qsizetype>(method.size()));
    }
    // `Unsupported` rather than `NotFound`: the operation is well-formed and named, and this build
    // does not implement it. A CLI or batch caller acts differently on the two (core/Result.h).
    return Error{ErrorCode::Unsupported, kBackendNotImplementedKey, std::move(where)};
}

// =======================================================================================
// 1. IPageRasterizer -- one request in, one buffer out
// =======================================================================================
// Stage 2 T9 implements it (`pdf/render/PdfiumRasterizer`). THREAD-CONFINED PER WORKER (D2-9): the
// scheduler owns one instance per worker thread and never shares one between them, so nothing here
// needs a lock and PDFium never sees two threads at once.
//
// `RenderRequest` carries the page, the tile rect, the device resolution, the `Revision` and the
// render flags -- and its equality IS the cache key, which is why the rasterizer takes the whole
// request rather than a parameter list nobody can hash.
class IPageRasterizer {
public:
    virtual ~IPageRasterizer() = default;

    // Blocking, and expected to be called on a worker thread. The UI thread never rasterizes.
    virtual Result<RasterImage> raster(const render::RenderRequest& request) = 0;
};

// =======================================================================================
// 2. ITextExtractor -- glyphs with geometry, for selection, find and copy
// =======================================================================================
// Stage 5 (`pdf/render/PdfiumTextExtractor`). It fills a `core/text/PageTextModel` -- characters
// with rects, writing direction and font identity -- rather than returning a string, because every
// consumer downstream of it (selection, find, the reflow converter) needs the geometry and not
// only the text.
class ITextExtractor {
public:
    virtual ~ITextExtractor() = default;

    virtual Status extractPage(DocumentHandle document, int pageIndex, text::PageTextModel& into) = 0;
};

// =======================================================================================
// 3. MutationSink -- the engine side of every document change
// =======================================================================================
// Stage 3 (`pdf/ops/MutationSinkImpl`). READ FLOW D IN Architecture-FileMap.md 5 BEFORE ADDING TO
// THIS INTERFACE. A `Command::apply()` expresses INTENT here -- "page 3 is now rotated 90 degrees"
// -- and never touches bytes; `pdf/ops/` decides how intent becomes COS objects. That split is what
// gives undo, crash recovery, precise invalidation and incremental save their shape, and it is the
// single most load-bearing design in the product.
//
// One method per mutation kind, each arriving with the `Command` subclass that emits it.
// `setPageRotation` is here now because it is the first-milestone mutation and therefore the shape
// every later one copies.
class MutationSink {
public:
    virtual ~MutationSink() = default;

    virtual Status setPageRotation(int pageIndex, int degrees) = 0;

    // ANNOTATIONS -- Stage 6 T3 (`Stage6-Annotations-Plan.md` D6-1, D6-4, D6-5). Two intents over a
    // page's `/Annots` LISTING, each over a SET and ALL OR NOTHING, because one command -- *delete
    // every comment on these pages*, an import -- changes many entries and is one undo step. Each
    // placement is counted in the listing as the entries before it in the same call left it, exactly
    // as `AnnotationStore::insert` and `remove` count them: the store and the sink hold the same
    // listing, read from the same array, and a command tells both the same thing.
    //
    // `insertAnnotations` lists `annotations[i]` at `at[i]`. Which bytes that means is the sink's: an
    // annotation the file already holds -- one being restored by an undo -- is listed again AS IT IS
    // ON DISK, unmodelled keys and producer's appearance included (D6-5), and one RawPage created is
    // written new with its own `/AP` (D6-6). Refused, with nothing changed, for a placement out of
    // range, for a created annotation of a kind the sink cannot write yet, or for an id it cannot
    // place -- the sizes differ, which is what a malformed or hostile replay looks like.
    //
    // `removeAnnotations` drops the listing entry at each placement. The dictionary it named stays
    // in the file -- an incremental update never removes an object -- and is no longer listed, which
    // is what deleting an annotation means to every reader.
    virtual Status insertAnnotations(const std::vector<AnnotationPlacement>& at,
                                     const std::vector<Annotation>& annotations) = 0;
    virtual Status removeAnnotations(const std::vector<AnnotationPlacement>& at) = 0;

    // A THIRD INTENT -- Stage 6 T5, decision D6-5: annotations CHANGED IN PLACE. `before[i]` is the model's
    // annotation as it stands, `after[i]` what it becomes, same identity; every listing stays as it is.
    // Which bytes that means is the sink's: an annotation the file holds is rewritten from its dictionary
    // ON DISK with only the changed modelled keys overwritten, and its appearance redrawn only where what
    // it draws changed -- a move or a resize carries the producer's appearance with the rectangle
    // (ISO 32000-1 §12.5.5) -- so a kind the sink cannot draw yet can still be moved, locked or re-worded.
    // All or nothing: refused, with nothing changed, for an annotation the sink cannot name, sizes that
    // differ, or an appearance change it cannot draw.
    virtual Status replaceAnnotations(const std::vector<Annotation>& before,
                                      const std::vector<Annotation>& after) = 0;

    // FILES ATTACHED TO THE DOCUMENT AS A WHOLE -- Stage 6 T11, decision D6-17: the catalog's `/Names
    // /EmbeddedFiles` name tree, each entry named by its KEY (`core/doc/Attachments`), each over a set and all
    // or nothing. `insertAttachments` lists each file under its key: a file the sink removed is listed again AS
    // IT WAS ON DISK -- its file specification and its stream untouched -- and one RawPage attaches is written
    // new, from its bytes. Refused, with nothing changed, for a key the tree already lists, for a new file that
    // carries no bytes, or for an empty set. `removeAttachments` drops each key's entry; the file specification
    // stays in the file, listed nowhere, as an incremental update leaves every object it does not rewrite.
    // Where in the tree each goes is the sink's: a name tree is sorted by its keys' bytes.
    virtual Status insertAttachments(const std::vector<DocumentAttachment>& files) = 0;
    virtual Status removeAttachments(const std::vector<QString>& keys) = 0;

    // PAGES -- Stage 7 T2 (`Stage7-Assembly-Plan.md` D7-2, D7-3, D7-24). Four intents over the document's
    // page ORDER, each over a set and all or nothing, each named in page INDICES as the model counts them
    // when the command runs -- the journal's order is the order they ran, so an index is unambiguous at a
    // replay (D7-24). Which objects that means is the sink's: a page is its page OBJECT, so a move reorders
    // the page tree and never copies a page, and everything that names a page by reference follows it with
    // no write at all; what names a page any other way -- `/PageLabels`, a reference to a page that is no
    // longer in the document -- is the sink's to repair (D7-2).
    //
    // `reorderPages`: the pages in `map`'s order. `map` must be a PERMUTATION of every page. Its report
    // lists what names a page by index -- a remote `GoToR`, an integer destination -- which no page command
    // repairs and every one reports (guide A-22).
    virtual Result<PageCommandReport> reorderPages(const PageMap& map) = 0;
    // `removePages`: the pages at `pages` (a set, `PageMap::isPageSet`) leave the document, and every
    // reference to them is treated as D7-2 says -- cleared, removed or unlinked -- in the same command.
    // What it found is the report. The pages and their state are KEPT under `key`, so `restorePages` with
    // the same key puts them back exactly -- before a save or after one, when the repaired objects are
    // written back as they were. Refused for a set that is every page (D7-21), or a key already holding pages.
    virtual Result<PageCommandReport> removePages(const std::vector<int>& pages, const QString& key) = 0;
    // `restorePages`: the pages `removePages` kept under `key` back at `pages`, the indices they had.
    virtual Status restorePages(const std::vector<int>& pages, const QString& key) = 0;
    // `duplicatePages`: a NEW page object after each of `pages`, a copy of it as it is now -- its content,
    // its boxes and rotation, every inherited attribute made its own -- whose annotations are `copies[i]`: a
    // copy of each source written from the source's dictionary as it is, its appearance shared, its `/NM` and
    // `/P` its own (D7-2). References elsewhere keep pointing at the ORIGINALS. A key that `removePages` holds
    // -- the duplicate undone and now redone -- puts back THOSE pages rather than making new ones, so a
    // duplicate saved, undone and redone is the same object. Returns the copies' page labels -- each takes
    // the next label of the range it lands in (guide A-21) -- and a report.
    virtual Result<DuplicatedPages> duplicatePages(const std::vector<int>& pages, const QString& key,
                                                   const std::vector<std::vector<AnnotationCopy>>& copies) = 0;

    // PAGES FROM ELSEWHERE -- Stage 7 T5 (`Stage7-Assembly-Plan.md` D7-4, D7-6). `graph` is D7-6's payload,
    // `CopiedPages::graph` -- pages `IDocumentBackend::copyPages` or `blankPages` copied, everything they reach with
    // them -- and the sink takes its objects from it, renumbered at every compose; the source is never read again.
    // Each answers the pages as the model holds them and their annotations as COPIES named from `key`
    // (`key-0`, `key-1`, ... over the pages in order), so a replay names the same ones (D6-4).
    //
    // `insertPages`: the pages, in order, at index `at` (0 ... the page count) -- each a NEW page object, its label
    // the next of the range it lands in (guide A-21). Undone by `removePages` with the same key, which keeps them;
    // a key `removePages` holds puts back THOSE pages, so an insert saved, undone and redone is the same objects.
    virtual Result<InsertedPages> insertPages(int at, const QString& key, const QByteArray& graph) = 0;
    // `replacePages`: page `pages[i]` draws the payload's page `i` -- the set and the payload the same size. Each
    // replaced page KEEPS ITS OBJECT (the user's choice, 2026-10-31), so a bookmark, a link or a destination naming
    // it still lands on it, with no repair: what it DRAWS -- content, resources, the five boxes, rotation, group --
    // is the payload page's, every other key is its own, and the payload page's annotations are added after its own.
    // The model's half answered as `insertPages` answers it, its labels the pages' own. `restoreReplacedPages` with
    // the same key puts back what each page drew and listed -- before a save and after one.
    virtual Result<InsertedPages> replacePages(const std::vector<int>& pages, const QString& key, const QByteArray& graph) = 0;
    virtual Status restoreReplacedPages(const std::vector<int>& pages, const QString& key) = 0;

    // A PAGE'S BOXES, CONTENT, LABEL AND THUMBNAIL -- Stage 7 T9 (`Stage7-Assembly-Plan.md` D7-15, D7-32). Four pairs, each
    // over a set and all or nothing, each set KEEPING what it replaced under `key`, so its restore with the same key puts
    // back exactly that -- before a save and after one, when the values a save wrote are written back as they were.
    // Refused, with nothing changed, for a set that is not one, sizes that differ, a key already holding a change of the
    // same kind, and a restore whose key holds none.
    //
    // `setPageBoxes`: page `pages[i]` shows `boxes[i]` -- each box set where it is given, and an absent one REMOVED so it
    // defaults (`PageBoxes`). Which keys that means is the sink's: a box the page would inherit from its tree is written
    // on the page itself only where the inherited one differs. Already clipped to the MediaBox -- the command's job.
    virtual Status setPageBoxes(const std::vector<int>& pages, const std::vector<PageBoxes>& boxes, const QString& key) = 0;
    virtual Status restorePageBoxes(const std::vector<int>& pages, const QString& key) = 0;
    // `wrapPageContents`: page `pages[i]`'s content drawn through `wraps[i]` -- a marked stream before it and one after
    // (D7-7), so `unwrapPageContents` takes exactly those two out again, by list, with no content stream parsed.
    virtual Status wrapPageContents(const std::vector<int>& pages, const std::vector<PageContentWrap>& wraps,
                                    const QString& key) = 0;
    virtual Status unwrapPageContents(const std::vector<int>& pages, const QString& key) = 0;
    // `setPageLabels`: page `pages[i]` labelled `labels[i]`; every other page KEEPS the label it shows. Answers EVERY
    // page's label afterwards, as a reader shows it -- a document that had no labels now has one on every page, its
    // own number where nothing else numbers it. `restorePageLabels` puts back the whole numbering the key replaced, and
    // answers every page's label likewise (empty where the document then has none).
    virtual Result<std::vector<QString>> setPageLabels(const std::vector<int>& pages, const std::vector<PageLabelSpec>& labels,
                                                       const QString& key) = 0;
    virtual Result<std::vector<QString>> restorePageLabels(const QString& key) = 0;
    // `setPageThumbnails`: page `pages[i]` carries `thumbnails[i]` as its `/Thumb` -- or none, for an empty one.
    virtual Status setPageThumbnails(const std::vector<int>& pages, const std::vector<PageThumbnail>& thumbnails,
                                     const QString& key) = 0;
    virtual Status restorePageThumbnails(const std::vector<int>& pages, const QString& key) = 0;

    // DECORATIONS -- Stage 7 T14 (`Stage7-Assembly-Plan.md` D7-7, D7-44): a header, a footer, a Bates number (and T15's
    // watermark) drawn by streams of their OWN, marked with their kind and `key`, so they are found and taken out again by
    // list, with no content stream parsed. Each pair all or nothing, each over a set.
    //
    // `addPageDecorations`: page `pages[i]` draws `decorations[i]` -- behind its content or in front, its content drawn
    // through the decoration's wrapper -- above every decoration it already has. Refused, with nothing changed, for a set
    // that is not one, sizes that differ, or a key a page already carries. `removePageDecorations` takes out exactly
    // what that key added (its undo).
    virtual Status addPageDecorations(const std::vector<int>& pages, const std::vector<PageDecoration>& decorations,
                                      const QString& key) = 0;
    virtual Status removePageDecorations(const std::vector<int>& pages, const QString& key) = 0;
    // `takeDecorations`: EVERY decoration of `kind` on every page -- written by any earlier command, saved or not, and
    // only RawPage's: a stream another producer wrote is never one (D7-7) -- taken out with its wrapper, and kept under
    // `key`; answers the pages it was on, in order -- none, with nothing changed, when there was none. Stage 7 T15:
    // with `only` not empty, only the decorations of those ids (a watermark chosen from several).
    // `restoreDecorations` with the same key puts them back where they were (its undo) -- before a save and after one.
    //
    // A WATERMARK (T15, D7-45) whose `WatermarkDrawing::keepSourceOf` names another draws THAT one's picture -- the
    // bytes it carries, or the object it draws on disk, by reference -- found where it is held: on a page, or taken out
    // by an earlier `takeDecorations` (an update takes the old one first). Refused by `error.decorate.sourceGone`,
    // nothing changed, when no watermark of that id can be found. A watermark for printing or for the screen only is
    // put in an optional-content group of its own, listed in the document's `/OCProperties` while any page draws it.
    virtual Result<std::vector<int>> takeDecorations(DecorationKind kind, const QString& key, const std::vector<QString>& only) = 0;
    virtual Status restoreDecorations(const QString& key) = 0;

    // THE OUTLINE -- Stage 7 T11 (`Stage7-Assembly-Plan.md` D7-10, D7-34). The outline the document should have, WHOLE,
    // as the model holds it after the command -- every item by its id, its destinations named in page INDICES as the
    // model counts them now. Which dictionaries that means is the sink's: an item whose target is what the model says
    // it is keeps the target the file writes -- by REFERENCE, so a page command needs no word here -- and only an item
    // whose title, colour, style, open state, target or place changed is written, its unknown keys kept (D6-5's
    // rule). The revert hands the outline before. Refused, with nothing changed, for an outline past
    // `core::Outline::validate`'s bounds, a destination past the last page, or a target this build cannot write.
    virtual Status setOutline(const Outline& outline) = 0;

    // THE NAMED DESTINATIONS -- Stage 7 T12 (`Stage7-Assembly-Plan.md` D7-10, D7-35). The table the document should have,
    // WHOLE, as the model holds it after the command -- every entry by its name and its table, its page an INDEX as the
    // model counts pages now. Which objects that means is the sink's: an entry the file holds whose destination is what
    // the model says is written AS IT WAS -- its value by reference, so a page command needs no word here -- and a renamed
    // one keeps the value it had; one RawPage creates names its page by REFERENCE, resolved from the index when the
    // command ran. Each table is written FLAT (one `/Names` array, sorted by its keys' bytes), and only where it differs
    // from the disk's. The revert hands the table before. Refused, with nothing changed, for a table past
    // `core::Destinations::validate`'s bounds, or an entry it cannot write -- a new one with no page.
    virtual Status setDestinations(const Destinations& destinations) = 0;

    // THE LAYERS -- Stage 7 T17 (`Stage7-Assembly-Plan.md` D7-9). The tree the document should have, WHOLE, as the model
    // holds it after the command -- every group by its id, the default configuration's order, radio groups, locks, states
    // and usage, and every merge made. Which objects that means is the sink's: a tree equal to the disk's is not written;
    // a group whose name or usage changed is its dictionary again, its unknown keys kept; a list of `/D` is written only
    // where it changed; a created group is a new object; a merged group's every `/Properties` entry, `/OC` and membership
    // naming it is repointed at the group it went into -- no content stream touched. The revert hands the tree before.
    // Refused, with nothing changed, for a tree past `core::LayerTree::validate`'s bounds.
    virtual Status setLayers(const LayerTree& layers) = 0;

    // THE TAG TREE -- Stage 7 T18 (`Stage7-Assembly-Plan.md` D7-10, D7-48). The tree the document should have, WHOLE, as
    // the model holds it after the command. Which objects that means is the sink's, comparing it with the tree the disk
    // holds as the model last knew it in exactly what a structure command can change: an element whose type, language or
    // parent changed is its dictionary again, every other key kept (`/P` naming its new parent, and the `/Pg` it
    // inherited written onto it where its new place would give its content another page); an element or the root whose
    // element kids changed has its `/K` again -- the kids as the disk writes them, the elements in the model's order;
    // the catalog's `/Lang` the document's language. No content stream and no `/ParentTree` is touched: no MCID changes
    // owner. The revert hands the tree before. Refused, with nothing changed, for a tree `core::TagTree::validate`
    // refuses, or an element the disk does not hold.
    virtual Status setStructure(const TagTree& tags) = 0;

    // THE METADATA -- Stage 8 T5 (`Stage8-SaveExport-Plan.md` D8-8). The metadata the document should have, WHOLE, as
    // the model holds it after the command: the Info dictionary's title, author, subject, keywords and creator, its custom
    // keys, and the packet. Which objects that means is the sink's, comparing it with what the disk holds: the Info
    // dictionary again only where one of those differs -- every key the model does not name kept as it is, a document with
    // none given one -- and the packet's stream again, as the bytes the model holds, unfiltered, only where they differ. The
    // dates, the producer and the creation date are never written from here: a save writes the modification date
    // (`writeRevision`'s `modified`, D8-9). The revert hands the metadata before. Refused, with nothing changed, for a
    // packet where the document has none, or one that does not parse.
    virtual Status setMetadata(const Metadata& metadata) = 0;

    // FORM FIELDS' VALUES -- Stage 9 T5 (`Stage9-Forms-Plan.md` D9-1, D9-3, D9-4, D9-5, D9-7). Each field as the model holds
    // it after the command, WHOLE: its value, its list's chosen indices, its buttons' states, and `display` -- the text
    // RawPage draws, or nullopt for the file's own appearance. Which bytes that means is the sink's (`pdf/ops/FormFieldOps`):
    // a field with a display has `/V` (and a list's `/I`) on its dictionary, `/RV` removed (D9-12), and on each widget
    // RawPage's appearance (`FieldAppearanceBuilder`) as `/AP`, with `/AS` for a button, `/DA` naming the face drawn in and
    // `/AcroForm /DR /Font` the resource it names -- every other key as it was (D9-3); a field back to the file's own is
    // its dictionaries as the file had them, before a save or after one. Compared with the disk: a field the file already
    // holds as it is asked for writes nothing. The revert hands the fields before. Refused, with nothing changed, for a
    // field the disk does not hold as an object, a password field (D9-5: its value is never written), or an appearance
    // this build cannot draw -- a character no face covers, a widget with no rectangle.
    virtual Status setFieldValues(const std::vector<FormField>& fields) = 0;

    // CLEAR THE FORM WHEN THE DOCUMENT OPENS -- Stage 9 T9 (`Stage9-Forms-Plan.md` D9-20). `clear`: the catalog's
    // `/OpenAction` becomes a ResetForm action of every field, whatever it held before kept as that action's `/Next` (a
    // destination array as a GoTo); not `clear`: a ResetForm the open action begins with is taken away and what followed
    // it is the open action again (none: no `/OpenAction`). Compared with the disk: asked for what the file already
    // holds, nothing is written -- so an undo before a save writes nothing. The revert hands the other. Refused, with
    // nothing changed, for a document with no form.
    virtual Status setFormClearsOnOpen(bool clear) = 0;
};

// =======================================================================================
// 4. ISigner -- digital signatures
// =======================================================================================
// Stage 11 (`pdf/ops/SignatureOps`). The crypto itself is `platform::ICryptoProvider`'s; this
// interface owns the PDF half -- reserving the `/Contents` byte range, hashing the exact bytes,
// embedding the CMS blob, timestamp and revocation data.
class ISigner {
public:
    virtual ~ISigner() = default;

    virtual Status sign(DocumentHandle document, const security::SignatureRequest& request) = 0;
};

// =======================================================================================
// 5. IOcrEngine -- recognition over a rendered page
// =======================================================================================
// Stage 16 (`core/ocr/OcrPipeline`, over Tesseract). Note that this one is implemented in `core/`
// rather than in `pdf/`: it consumes a raster buffer and produces text, and neither end of that is
// PDF syntax. It is declared here because it is a replaceable ENGINE, which is what this header is
// the contract for.
class IOcrEngine {
public:
    virtual ~IOcrEngine() = default;

    virtual Result<OcrPageResult> recognize(const RasterImage& page, OcrOutputMode mode) = 0;
};

// =======================================================================================
// 6. IIndexer -- the cross-file full-text index
// =======================================================================================
// Stage 16 (`core/text/CatalogIndex`), and first-party by necessity: Xapian is GPL and D4 forbids
// it outright, which is risk R2 in Tech-Stack-Plan.md 10.
class IIndexer {
public:
    virtual ~IIndexer() = default;

    virtual Status addDocument(const QString& path) = 0;
    virtual Result<std::vector<IndexHit>> search(const QString& query, int maxHits) const = 0;
};

// =======================================================================================
// 7. IDocumentBackend -- the root, and the only one `app/` ever names
// =======================================================================================
// Stage 2 T9 implements it (`pdf/DocumentBackendImpl`). It opens and closes documents and hands out
// the other six for a document it opened. `app/CompositionRoot` constructs exactly one, through
// `pdf::createBackend()`, and everything downstream sees this interface and never a concrete type.
//
// The sub-interface accessors return a POINTER, and null means "this build does not implement that
// one" -- the same fact `implementedInterfaces()` reports, in the form a call site can act on.
// That is the direct analogue of `platform::Platform`'s null members, and it is deliberately not an
// empty stub: a caller must be able to tell "not built" from "built and it did nothing".
class IDocumentBackend {
public:
    virtual ~IDocumentBackend() = default;

    // Which of the seven this build actually implements, in the order of `BackendInterface`. A
    // backend that implements none of them is a legitimate state -- it is what Stage 2 T1 ships,
    // and it says so rather than pretending.
    virtual std::array<bool, kBackendInterfaceCount> implementedInterfaces() const = 0;

    // Opens a document, asking `password` if the file is encrypted (D2-6). WHETHER THE BYTES ARE A
    // PDF IS THIS METHOD'S QUESTION, not the caller's: Stage 1 decided a file by its suffix and
    // said so at the time (case A-58), and Stage 2 T9 is where that stops.
    virtual Result<DocumentHandle> open(const QString& path, const PasswordCallback& password) = 0;

    // THE SAME OPEN, IN PIECES -- Stage 5 T9, for a folder search (D5-13 as amended at T3). `open()`
    // runs on the UI thread and holds the engine for a whole document's page walk -- ~145 ms for 900
    // pages, measured at T3 -- and a folder search may open a hundred files while a person reads. So it
    // asks for the open one PIECE at a time, each no longer than one page's extraction where it needs
    // the engine: the engine pieces run as tasks on the render thread, behind every visible tile, and
    // the others (reading the file, the first-party reading) off the UI thread altogether.
    //
    // `beginOpen` does no work; each `continueOpen` does one piece and says what the next one needs;
    // the last one registers the document and returns its handle, which is then a handle like any other
    // `open()` returns -- `close()` it the same way. A refusal is `open()`'s refusal, with its key.
    // `abandonOpen` drops an opening at any point between pieces; never call it, or `continueOpen`,
    // while another piece of the same opening is running -- the caller serializes one opening's pieces.
    virtual Result<OpenProgress> beginOpen(const QString& path, const PasswordCallback& password) = 0;
    virtual Result<OpenProgress> continueOpen(OpeningId opening) = 0;
    virtual void abandonOpen(OpeningId opening) = 0;

    virtual Status close(DocumentHandle document) = 0;

    // THE DOCUMENT'S PAGE STRUCTURE, added at Stage 2 T13 -- and the reason it is on the interface
    // rather than on the concrete backend is worth stating, because it was on the concrete backend
    // first (Stage 2 guide issue I-08).
    //
    // T9 put `pages()` on `pdf::DocumentBackendImpl` with a comment saying `ui/` would reach it
    // "through the backend it was handed, which is still a `core::` type". That was not achievable:
    // `ui/` is handed a `core::IDocumentBackend&`, `ui/` may never name `pdf/`, and a
    // `dynamic_cast` to the concrete type would be the layering violation the whole boundary
    // exists to prevent. So T13 -- the first task with a viewer that needs to know how many pages
    // there are and how big they are -- moves the declaration here.
    //
    // A page tree is not something a signer or an OCR engine has, which was the original argument
    // for keeping it off this header. But this is `IDocumentBackend`, not one of the six
    // sub-interfaces: opening a document and saying what is in it are the same responsibility, and
    // `open()` already returns a handle that means nothing without it.
    //
    // Null for a handle this backend did not open, or has closed. The pointee is owned by the
    // backend and is valid until `close()`.
    //
    // SINCE STAGE 7 T3 IT IS THE TREE THE ENGINE DRAWS (`Stage7-Assembly-Plan.md` D7-3). A page command's show
    // step (D6-2) reloads the engine with the pages in a new order, and this tree follows -- assigned IN PLACE,
    // so a pointer to it stays valid, and only when the order changed, so a page of it stays valid across an
    // edit that moved none. Page n is the page the engine draws at n, as it was read at OPEN: its boxes and its
    // `/Rotate` are the opened page's wherever it moves, so a request's unsaved-rotation delta (D3-15) means
    // what it always meant -- the model's rotation of that page against the one it opened with. After a save
    // it is the order just written. Every index-keyed consumer of the product remaps through the command's
    // `Scope::pageMap` at the same command.
    virtual const PageTree* pages(DocumentHandle document) const = 0;

    // WHAT HAD TO BE RECONSTRUCTED TO OPEN THIS FILE, or null for a handle this backend did not
    // open. Empty for a file that needed nothing, which is not the same as null.
    //
    // MOVED HERE AT T14, from `pdf::DocumentBackendImpl`, for exactly the reason `pages()` moved at
    // T13 -- and the repetition is the point. T13 left this one on the concrete type deliberately,
    // saying its first consumer would find out; `ui/shell/MessageBar` is that consumer, `ui/` is
    // handed this interface and may never name `pdf/`, and the two-line move is made at the call
    // site that needs it rather than in advance. (Stage 2 guide issue I-08.)
    //
    // Stage 3 reads it for a harder reason than a banner: a document whose cross-reference table
    // was reconstructed must have its first save forced to Save-As, because appending to a file
    // whose structure was guessed is how an original gets destroyed. `RepairReport::requiresSaveAs()`
    // is that question and it is deliberately not `!isEmpty()`.
    virtual const RepairReport* repairReport(DocumentHandle document) const = 0;

    // WHETHER THIS DOCUMENT MAY BE EDITED IN THIS BUILD, and if not the refusal's catalog key -- or
    // null for a handle this backend did not open. Added at Stage 3 T4 (decision D3-7). The
    // assessment itself is `Permissions::assess()` in `core/`; the backend is what holds BOTH readings
    // the rule compares, the engine's page tree and the first-party reader's, so it is the one that
    // calls it, once, at open.
    virtual const Permissions* permissions(DocumentHandle document) const = 0;

    // HOW MANY SIGNATURES THE DOCUMENT CARRIES -- Stage 7 T6, D7-20's reading (`Stage7-Assembly-Plan.md` §3): the
    // signature fields of its `/AcroForm` (`/FT /Sig`, inherited through `/Parent`) that hold a value, read
    // first-party at open. Nothing is validated -- that is Stage 11's. 0 for a document the first-party reader did
    // not read (an encrypted one) or a handle this backend did not open. A rewrite breaks every one of them, so Save
    // As asks first (D7-25).
    virtual int signatureCount(DocumentHandle document) const = 0;

    // WHICH FILE THIS IS -- path, size, modification time and a hash of the bytes that were opened --
    // or null for a handle this backend did not open. Added at Stage 3 T4: "taken at open" (D3-16) is
    // only possible where the bytes are read, and a second read of the file by a caller could hash a
    // file that had already changed.
    virtual const DocumentId* documentId(DocumentHandle document) const = 0;
    // A DOCUMENT OPENED FROM A RECOVERY CHECKPOINT takes the identity of the file it stands for -- Stage 7 guide I-11.
    // A checkpoint (`core/cmd/RecoveryJournal`) is the saved file's bytes and an update appended to them, written in the
    // recovery folder; the document opened from it IS the user's file with unsaved changes, so Save must check THAT
    // file (D3-16) and the next journal must describe it. Not pure: a backend that never recovers refuses it.
    virtual Status assumeIdentity(DocumentHandle document, const DocumentId& identity)
    {
        (void)document;
        (void)identity;   // a forward declaration here: `core/backend.h` includes no model header it can avoid
        return Error{ErrorCode::Unsupported, QLatin1String("error.recovery.checkpoint"), QString()};
    }

    // WHAT THE DOCUMENT SAYS ABOUT ITSELF -- the outline, the named destinations and the Info
    // dictionary -- or null for a handle this backend did not open. Added at Stage 4 T4 (D4-3,
    // D4-4), and read ONCE, at open, like everything else on this interface (guide case A-30): a
    // pane that re-read the engine every time it was shown would be a cost nobody measured.
    //
    // THREE MEMBERS RATHER THAN A FOURTH SUB-INTERFACE, deliberately. `BackendInterface` names the
    // seven capabilities a build may or may not have -- rasterizing, extracting text, signing -- and
    // these are not capabilities: opening a document and saying what is in it are the same
    // responsibility, which is `pages()`'s argument (Stage 2 I-08) reaching its third and fourth
    // subjects. The implemented-interface census is therefore unchanged by this task.
    //
    // **EMPTY IS THE ORDINARY ANSWER AND IS NOT A FAILURE.** Most documents have no outline and no
    // named destinations; most generated ones have no `/Info` either. A caller distinguishes *this
    // handle is not mine* (null) from *this document has none* (empty), and a pane shows its empty
    // state for the second rather than an error.
    //
    // **SINCE STAGE 7 T3 THE OUTLINE AND THE NAMED DESTINATIONS NAME PAGES AS THEY STAND NOW** (D7-3): read at
    // open, each destination's page is carried to where that page OBJECT is drawn after a page command, or to
    // unresolved (-1) where the command removed it -- what `ReferenceRepair` makes of it in the file (D7-2). A copy
    // a duplicate made is never what a destination names. Titles, the tree and the table's entries are as read
    // at open: editing them is Stage 7 T11's.
    virtual const Outline* outline(DocumentHandle document) const = 0;
    virtual const Destinations* destinations(DocumentHandle document) const = 0;
    // THE METADATA -- since Stage 8 T5 (D8-8) read FIRST-PARTY where the document has a sink: the Info dictionary's every
    // key and the catalog's XMP packet, as the newest revision ON DISK holds them -- read again at `adoptRevision`, so a
    // save's modification date is what it says. The model's copy is `Document::metadata()`, which commands change; this
    // one is the file's. A document with no sink (encrypted) has the engine's reading of the eight Info fields, read-only
    // and saying why (`Metadata::refusal`). `pdfVersion` is the engine's either way.
    virtual const Metadata* metadata(DocumentHandle document) const = 0;

    // THE LAYERS -- Stage 7 T17 (D7-9), read ONCE, at open, first-party: no PDFium API names optional content, so there
    // is no second reading to hold this one to. Empty is the ordinary answer. A tree read only up to a bound, or not
    // read at all (an encrypted file), is READ-ONLY AND SAYS WHY (`status()`).
    virtual const LayerTree* layers(DocumentHandle document) const = 0;

    // THE TAG TREE -- Stage 7 T18 (D7-10, D7-48), read ONCE, at open, first-party: the whole structure tree and the
    // document's language. PDFium's structure API reads a page at a time and names no object, so it is the suite's
    // oracle rather than a reading this one is held to. An untagged document's is an empty, editable one (its language
    // can still be set). One read only up to a bound, or not read at all (an encrypted file), is READ-ONLY AND SAYS WHY.
    virtual const TagTree* tags(DocumentHandle document) const = 0;

    // THE FORM -- Stage 9 T3 (D9-2), read ONCE, at open, first-party (`pdf/ops/FormReader`): every terminal field, its
    // widgets and actions, `/CO` and each page's `/Tabs`. PDFium still draws the widgets and is THE CHECK: the two readings
    // are held to agree widget by widget (`FormModel::assess`), and a form they read differently is READ-ONLY, saying why
    // (`status()`). A document with no first-party reading (an encrypted one, D2-6) has the engine's fields, read-only.
    // A document with no form has an empty, editable one. Null for a handle this backend did not open.
    virtual const FormModel* forms(DocumentHandle document) const = 0;

    // THE DOCUMENT'S PRESENTATION INSTRUCTIONS -- per-page `/Trans` and `/Dur`, and the catalog's
    // `/PageMode` -- added at Stage 4 T10 (D4-12), and read once at open like the three above.
    //
    // **THIS ONE IS NOT READ THROUGH PDFIUM, AND IT IS THE FIRST THAT IS NOT.** D4-3's rule is
    // *read through PDFium*, and the engine's public C API exposes `/Trans` nowhere at all -- so
    // the implementation hydrates it from the FIRST-PARTY page walk that `open()` already runs on
    // every document to check its reading against the engine's. The exception is *unless PDFium
    // cannot*, and it does not license re-reading the outline first-party, which PDFium can.
    //
    // Empty is the ordinary answer: almost no document carries a transition.
    virtual const PageTransitions* pageTransitions(DocumentHandle document) const = 0;

    // EVERY ANNOTATION OF THE DOCUMENT -- added at Stage 6 T2 (D6-3), or null for a handle this
    // backend did not open. Hydrated ONCE, at open, from the same first-party walk as the transitions,
    // because editing needs what PDFium's API does not give: each annotation's object number and its
    // dictionary as written (`pdf/ops/AnnotationReader`). PDFium still draws them, and `permissions()`
    // carries the per-page agreement of the two readings (`Permissions::mayAnnotate`). For a document
    // the first-party reader declines -- an encrypted one (D2-6) -- the store is EMPTY AND SAYS WHY:
    // `status()` is the refusal, never an empty success.
    virtual const AnnotationStore* annotations(DocumentHandle document) const = 0;

    // THE FILES ATTACHED TO THE DOCUMENT AS A WHOLE -- added at Stage 6 T11 (D6-17), or null for a handle this
    // backend did not open. Read ONCE, at open, off the same first-party walk as the annotations (the engine's
    // attachment API has no `/Desc` -- `pdf/ops/EmbeddedFileReader`), names, descriptions, types, sizes and dates
    // and NEVER the bytes. A file attached by an annotation is that annotation's (`Annotation::attachment`). An
    // encrypted document's is refused, with the reason.
    virtual const Attachments* attachments(DocumentHandle document) const = 0;

    // AN ATTACHMENT'S BYTES, decoded -- Stage 6 T11. As the document stands NOW: a file attached and not yet
    // saved is read from the edit that attached it, one on disk from the newest revision's stream, so an attached
    // PDF opens and an extract writes what the person sees listed. `NotFound` for an attachment the document does
    // not hold; `Corrupted` for a stream whose filters will not decode, or whose decoded length disagrees with its
    // `/Params /Size`.
    virtual Result<QByteArray> attachmentData(DocumentHandle document, const AttachmentRef& attachment) = 0;

    // A SOUND'S SAMPLES -- Stage 6 T14 (D6-18): as the document stands now, as `attachmentData` reads a file -- a sound
    // recorded and not yet saved from the command that carries it, one on disk from its `/Sound` stream, filters
    // undone: interleaved and big-endian, as ISO 32000-1 §13.3 stores them (`core/doc/SoundData`). `NotFound`
    // (`error.sound.noData`) for an annotation that is no Sound with a stream; `Corrupted` for one that will not decode.
    virtual Result<QByteArray> soundSamples(DocumentHandle document, const AnnotationId& annotation) = 0;

    // EXTRACT (D6-17): `attachmentData`'s bytes written to `path`, and nothing else written -- the write is
    // `pdf/`'s, so no layer-lint waiver: an attachment reaches the disk through the layer that owns the file
    // format. The folder `path` names is created when it does not exist. A file already at `path` is replaced
    // only when `overwrite`; refused otherwise, by `error.attachment.exists`. On failure no file is left at `path`.
    virtual Status extractAttachment(DocumentHandle document, const AttachmentRef& attachment, const QString& path,
                                     bool overwrite) = 0;

    // A DOCUMENT FROM BYTES -- Stage 6 T11 (D6-17): an attached PDF opened in a tab with no file written. Exactly
    // `open()` over `bytes` but for where they came from: its identity names no path (`name` is what a person
    // calls it), and it is NEVER EDITABLE -- its permissions refuse every command by `error.edit.attachmentCopy`
    // -- while a Save As writes it, unchanged, to a file of its own: the tab is read-only until then.
    // STAGE 7 T7 (D7-30): `origin` -- an extract's new document is opened the same way, refused by
    // `error.edit.unsavedAssembly` instead.
    virtual Result<DocumentHandle> openBytes(const QByteArray& bytes, const QString& name,
                                             const PasswordCallback& password, BytesOrigin origin) = 0;

    // COMMENTS IN AND OUT -- Stage 6 T13 (D6-20). FDF is PDF syntax, so its reader and writer are `pdf/`'s
    // (`pdf/ops/FdfCodec`); XFDF is XML, `core/doc/XfdfCodec`'s -- and both FILES go through here, so the one read and
    // the one write of an exchange are the layer's that owns the format, and the write needs no layer-lint waiver.
    //
    // `readAnnotationExchange`: `path`'s comments, either syntax, told by the file's first bytes. Refused by key for
    // a file that is neither, too large, malformed, or an XFDF with a document type declaration (never resolved).
    // Needs no document: what the comments are is the file's; where they go is `AnnotationStore::importFdf`'s.
    virtual Result<Fdf> readAnnotationExchange(const QString& path) = 0;
    // `writeAnnotationExchange`: `exchange` written to `path` in `format` -- each FileAttachment's file with its
    // bytes, read from `document` where the exchange does not carry them (`Fdf::sources` says which annotation each
    // came from). A file already at `path` is replaced only when `overwrite` (`error.exchange.exists`).
    virtual Status writeAnnotationExchange(DocumentHandle document, const Fdf& exchange, ExchangeFormat format,
                                           const QString& path, bool overwrite) = 0;
    // WHETHER THIS BUILD CAN WRITE `annotation` AS A NEW ONE -- the question the sink asks before it lists one
    // (`MutationSink::insertAnnotations`), asked BEFORE a command exists: an import, a migration and a paste refuse
    // the one comment that cannot be written and keep the rest, rather than failing whole at the sink. Refused by the
    // builder's key (`error.pdf.appearanceUnsupported`, `error.edit.stampNotRedrawable` …).
    virtual Status annotationWritable(const Annotation& annotation) const = 0;

    // PAGES COPIED OUT OF ANOTHER FILE -- Stage 7 T5 (`Stage7-Assembly-Plan.md` D7-4, D7-6). The pages at `pages` (a
    // strictly ascending set of indices) of the PDF at `path`, copied with everything they reach -- each object once,
    // inheritance made each page's own, the page tree left behind -- as the payload an `InsertPagesCommand` or a
    // `ReplacePagesCommand` carries. Read through the first-party reader, which is what writes the copy: refused by
    // key for an encrypted file (`error.pdf.encrypted`, D7-21), one whose page tree the walk noted anything about,
    // a page set that is not one, and a graph past the copy's budget (`error.copy.tooLarge`). A file opened by a
    // repair is copied as the repair read it. Never changes an open document; the file is read once, here.
    virtual Result<CopiedPages> copyPages(const QString& path, const std::vector<int>& pages) = 0;
    // HOW MANY PAGES the PDF at `path` has, read as `copyPages` reads it (Stage 7 T8): what a page range typed against
    // a FILE is checked against before its pages are copied -- an insert's *pages 3-* or *every page*, a replace's
    // source run. Refused by `copyPages`' keys.
    virtual Result<int> filePageCount(const QString& path) = 0;
    // `count` BLANK pages of `size` points -- no content stream, an empty `/Resources` -- as the same payload (guide
    // A-45). Refused for a size outside ISO 32000-1 Annex C's 3 ... 14,400 units.
    virtual Result<CopiedPages> blankPages(PdfSize size, int count) = 0;
    // A PAGE AS A STAMP -- Stage 7 T13 (`Stage7-Assembly-Plan.md` D7-36): page `page` of the PDF at `path`, copied as
    // `copyPages` copies it, and checked as `pdf/ops/PageStamp` will draw it -- its content one form XObject, every
    // filter it names one this writer reads -- with the size it shows. Refused by `copyPages`' keys, and by
    // `error.edit.stampPageUnsupported` naming what the page holds that a stamp cannot draw. Changes nothing.
    virtual Result<StampPage> stampPage(const QString& path, int page) = 0;
    // AN IMAGE AS A PAGE -- Stage 7 T15 (Q5(d), D7-31(j), D7-45): one page the image's size at 96 pixels to the inch
    // (scaled down to fit ISO 32000-1 Annex C's 14,400 units, never below 3), the image drawn over all of it -- as the
    // same payload `blankPages` makes, for an `InsertPagesCommand`. Refused by `error.edit.stampImageUnsupported` for an
    // image `core::invalidStampImage` refuses.
    virtual Result<CopiedPages> imagePage(const StampImage& image) = 0;
    // THE DECORATIONS OF `kind` RAWPAGE WROTE, as `document` stands now -- saved or not -- in the order a page lists
    // them, each with the pages it is on and what its mark records (Stage 7 T15: the watermarks an *Update* or a
    // *Remove* chooses from). Empty when there are none or the document has no sink.
    virtual Result<std::vector<DecorationEntry>> decorations(DocumentHandle document, DecorationKind kind) = 0;

    // NEW DOCUMENTS FROM THIS ONE -- Stage 7 T7 (`Stage7-Assembly-Plan.md` D7-5, D7-30). A SNAPSHOT of `document` as
    // it stands now: the newest revision on disk followed by its unsaved update, composed as a save would compose
    // it (so an extract takes what the screen shows), opened and walked once -- from which extract and split make any
    // number of new documents (`core/doc/Assembly.h`, `pdf/ops/DocumentAssembler`). An edit made after it is taken
    // changes nothing it makes. Refused by key: a handle this backend did not open (`error.backend.unknownDocument`),
    // a document the first-party reader cannot copy -- encrypted (`error.pdf.encrypted`), a damaged page tree
    // (`error.pdf.pageTreeDamaged`) -- and an update that does not compose. Changes nothing.
    virtual Result<std::unique_ptr<AssemblySource>> assemblySource(DocumentHandle document) = 0;

    // A COPY OF THIS ONE -- Stage 8 T4 (`Stage8-SaveExport-Plan.md` D8-2, D8-3, D8-35; `core/doc/Rewrite.h`). A SNAPSHOT
    // of `document` composed as a save would compose it now, as `assemblySource`'s is, from which
    // `RewriteSource::write` makes a packed, renumbered, linearized or version-targeted COPY, on any thread. Refused by
    // key: an unknown handle; a document the first-party reader declines (`error.pdf.encrypted`); one whose two readings
    // disagree (`error.rewrite.readingsDisagree`, `Permissions::readingsDisagree`); an update that does not compose.
    // A repaired document is copied from its repaired reading -- D3-6's complete section. Changes nothing.
    // Stage 8 guide I-35: `stamp`, what the copy says of itself (`core/doc/Rewrite.h`) -- its date composed into the
    // snapshot beside the unsaved update, as a save's is, and its producer handed to the source.
    virtual Result<std::unique_ptr<RewriteSource>> rewriteSource(DocumentHandle document, const CopyStamp& stamp = {}) = 0;

    // A PICTURE FILE BEING WRITTEN -- Stage 8 T12 (`Stage8-SaveExport-Plan.md` D8-22; `core/export/ImageExport.h`). The
    // encoders are `pdf/ops/`'s, because `ui/` may not write a file and a batch run has no `ui/`; `core/export/ExportRunner`
    // feeds what the rasterizer drew into one of these, band by band. No document: it encodes rows, whatever drew them.
    // Refused by key: `path` exists and `overwrite` is false (`error.export.exists`); the file cannot be made
    // (`error.export.writeFailed`). Any thread.
    virtual Result<std::unique_ptr<ImageFileWriter>> imageFileWriter(const QString& path, const ImageEncoding& encoding, bool overwrite) = 0;
    // A TEXT, HTML OR RTF FILE -- Stage 8 T14 (D8-26; `core/export/FlowDocument.h`): what a writer made put at `path`,
    // and its pictures in the folder beside it, by `pdf/ops/ExportOps::writeFlowFiles` -- every name checked before
    // anything is written (`error.export.exists`), each file through a part file (`error.export.writeFailed`). Answers
    // the bytes written. No document. Any thread.
    virtual Result<qint64> writeFlowFiles(const FlowFiles& files, const QString& path, bool overwrite) = 0;
    // THE MACHINE'S FACES, AS BYTES -- Stage 8c T2 (`Stage8c-Scripts-Plan.md` D8c-3): the source the composition root
    // hands `core::text::FaceLibrary`, the same path a conforming copy embeds a missing font by (Stage 8 T11). No
    // document. Any thread. Empty -- the default, and every test double's -- means no face is lent, so nothing beyond
    // Windows-1252 is drawn: the state before Stage 8c, not a failure.
    virtual EngineFontSource fontSource() { return {}; }
    // WORD'S OWN CONVERSION OF THIS DOCUMENT -- Stage 8 T15 (D8-27): `source` written as a save would write it into a
    // SCRATCH FOLDER of its own, `convert` asked to make it into a file there, and that file put at `path` -- so whatever
    // converts is handed a copy and never the person's file, and writes nowhere the person sees. The name is checked
    // before anything is written (`error.export.exists`); the scratch folder is removed whatever happens. Refused by key:
    // the copy (`source.write`'s), the conversion (`convert`'s), the placing (`writeFlowFiles`'). Answers the bytes put.
    // Any thread; blocks for as long as `convert` does.
    virtual Result<qint64> convertThroughOffice(RewriteSource& source, const OfficeConversion& convert, const QString& path,
                                                bool overwrite) = 0;

    // MANY FILES MADE ONE -- Stage 7 T10 (`Stage7-Assembly-Plan.md` D7-16, `core/doc/Merge.h`). Each input read from its
    // path through the first-party reader, its pages copied with their comments, links, outline, form fields and
    // layers, and all of them built into ONE new document, verified as an extract's is -- returned in memory, never
    // written. An input that cannot be merged is SKIPPED and reported with its reason; the merge is refused only when
    // none could be (`error.merge.nothingMerged`), when `progress` answers false (`error.merge.cancelled`), or when
    // the built document fails its verify. **CALLABLE FROM ANY THREAD**: it touches no open document and no engine,
    // which is what lets `core/doc/MergeRunner` run it off the UI thread.
    virtual Result<MergedDocument> mergeFiles(const std::vector<MergeInput>& inputs, const MergeOptions& options,
                                              const MergeProgress& progress) = 0;

    // THE BOOKMARKS' OWN READING AND WRITING -- Stage 7 T11 (`Stage7-Assembly-Plan.md` D7-10, D7-11).
    //
    // `structureHeadings`: the TEXT of page `page`'s headings -- what the outline generator reads for a tagged document.
    // WHICH elements are headings, and their levels, is the tag tree's since Stage 7 T18 (`TagTree::headingsOn`, D7-10's
    // source: the `/RoleMap` followed and an unsaved retype counted); the engine answers, for each in `headings`, in
    // order, the text its marked content draws on the page and the left and top of that text. A heading whose content
    // draws no text there is left out. ON THE ENGINE THREAD, as `searchUnits` is. Success and none for an empty list.
    virtual Status structureHeadings(DocumentHandle document, int page, const std::vector<TagHeading>& headings,
                                     std::vector<HeadingLine>& into) = 0;
    // WHERE EACH MARKED-CONTENT SEQUENCE DRAWS -- Stage 7 T18 (D7-48, the order overlay). For page `page` as the engine
    // draws it now, every MCID a page-level object is marked with and the union of those objects' bounds, in PDF points;
    // content inside a form XObject is that stream's and is not measured. ON THE ENGINE THREAD. Success and none for an
    // untagged page.
    virtual Status markedContentBoxes(DocumentHandle document, int page, std::vector<MarkedContentBox>& into) = 0;
    // THE TAG TREE'S EXPORT (D7-25): `core::exportTags` written to `path` through `pdf/ops`, so no layer-lint waiver --
    // replaced only when `overwrite` (`error.tag.exportExists`); `error.tag.exportFailed` for a write that did not finish
    // and left nothing.
    virtual Status writeTagExport(const TagTree& tags, TagExportFormat format, const QString& path, bool overwrite) = 0;
    // A bookmark file read and written by the layer that owns the format's files (`pdf/ops/OutlineFiles`), so no
    // layer-lint waiver: `readOutlineExchange` -- every item new, ids `key`-0 ..., destinations checked against
    // `pageCount` -- and `writeOutlineExchange`, a file already at `path` replaced only when `overwrite`.
    virtual Result<std::vector<OutlineItem>> readOutlineExchange(const QString& path, int pageCount, const QString& key) = 0;
    virtual Status writeOutlineExchange(const std::vector<OutlineItem>& items, OutlineFormat format, const QString& path,
                                        bool overwrite) = 0;
    // A CONTENTS PAGE as the payload one `InsertPagesCommand` carries (D7-11, `pdf/ops/ObjectGraphCopier::tableOfContents`).
    virtual Result<CopiedPages> tableOfContents(const TableOfContents& toc) = 0;

    // THE PAGE'S CONTENT BOUNDING BOX -- the union of its objects' bounds, in PDF points, added at
    // Stage 4 T12 (**D4-14**) to close Stage 2's **I-28**. Fit Visible is defined over it
    // (`Features.md` §1.2); `core/render/FitPolicy` is what decides the fit, and this is where the
    // rectangle it decides from comes from.
    //
    // **ON DEMAND AND CACHED, unlike everything above it on this interface.** The other readers are
    // hydrated once at open because a document has one outline and one Info dictionary; a content
    // box is PER PAGE, and computing every page's at open would walk every object of a 900-page
    // document to answer a question about the one page being fitted. So it is computed for the page
    // asked about and kept -- asking twice calls the engine once (guide case A-67).
    //
    // **THREE ANSWERS, AND THE CALLER MUST NOT COLLAPSE THEM**:
    //   * a rectangle -- the page has objects, and this is their union intersected with the CropBox;
    //   * `ErrorCode::NotFound` -- the page HAS NO OBJECTS. An empty page is not a failure and
    //     `core/render/FitPolicy` falls back to the CropBox for it, which is what `Ctrl+3` did for
    //     the whole of Stages 2 and 3;
    //   * `ErrorCode::InvalidArgument` for a handle this backend did not open or a page index out
    //     of range, and `ErrorCode::Unsupported` from a build that does not implement it.
    virtual Result<PdfRect> contentBox(DocumentHandle document, int pageIndex) = 0;

    // WHAT A SEARCH FINDS OUTSIDE THE PAGE TEXT -- comments, form fields, bookmarks and attachments as
    // plain search units (`core/text/SearchUnit.h`), added at Stage 5 T8 (**D5-12**). One read-only
    // reader for four classes, so Stage 5 builds none of Stage 6's or Stage 9's models.
    //
    // **ONE PART AT A TIME, AND ON THE ENGINE THREAD.** `part` is a page index -- that page's comments and
    // fields -- or `text::kOutlinePart` or `text::kAttachmentsPart`; `SearchUnit.h` says why a document is
    // never read whole. Like `ITextExtractor::extractPage` it is called from the render scheduler's worker
    // as a job of its own, never from the UI thread, and `close()`'s protocol (cancel, drain, close) covers
    // it the same way.
    //
    // Fills `into` or leaves it UNTOUCHED and fails: `InvalidArgument` for a handle this backend did not
    // open or a part that does not exist, `Unsupported` from a build that does not implement it. A part
    // with nothing in it is SUCCESS and an empty list -- most pages carry no annotation.
    virtual Status searchUnits(DocumentHandle document, int part, std::vector<text::SearchUnit>& into) = 0;

    // WHAT A MEASUREMENT SNAPS TO -- the page's PATHS, added at Stage 6 T12 (**D6-14**): every stroked or filled
    // path object's segments in page space (before `/Rotate`), each object's matrix applied, a form XObject's
    // objects read through it, a Bezier curve flattened into pieces marked `curve` with its two ends as anchors.
    // Text, images and shadings are not paths and are not read.
    //
    // **ONE PAGE, ON THE ENGINE THREAD, BOUNDED.** Called from the render scheduler's worker as an engine task,
    // as `searchUnits` is, and kept by `core/text/DocumentIndex` beside the page's text, so a page is read once.
    // A page holding more than `PageGeometry::kMaxSegments` segments stops being read there and is answered
    // `PageGeometry::tooManySegments` -- SUCCESS, with no targets: the view says once that it gives no object
    // snaps, rather than sorting a hundred thousand candidates under the pointer.
    //
    // Fills `into` or leaves it UNTOUCHED and fails: `InvalidArgument` for a handle this backend did not open or a
    // page out of range, `Unsupported` from a build that does not implement it. A page with no path is SUCCESS and
    // an empty geometry.
    virtual Status pageGeometry(DocumentHandle document, int pageIndex, PageGeometry& into) = 0;

    // THE BACKEND'S HALF OF SAVE, added at Stage 3 T8 (`Stage3-Mutation-Plan.md` D3-4, §5.3). Flow F
    // once sketched one `save(Incremental)` doing the whole job; D3-4 splits it three ways, and these
    // are the two steps only the backend can take -- `core/doc/SaveCoordinator` owns the order, and
    // `platform::IDurableFiles` flushes and replaces between them.
    //
    // `writeRevision`: write the newest revision on disk, COPIED VERBATIM, followed by the update the
    // document's mutation sink holds, to `temporaryPath`; then read that file back from its path and
    // verify it -- the prefix identical, the file opening with no repair, every page as the model
    // says -- before returning. A document whose opening needed a repair gets D3-6's complete
    // section. On failure the temporary file does not exist.
    //
    // STAGE 7 T6 (D7-25): `form`. `Rewrite` writes that same whole file again as one revision of what it reaches,
    // numbers kept, and verifies the rewrite as `pdf/ops/RevisionWriter::rewrite` says -- refused for a document with
    // no sink (`error.save.notRewritable`). A document with NO SINK -- one this build reads and will not edit, an
    // encrypted one -- has no update, and `Append` writes the bytes it opened, verified byte for byte: Save As of it
    // is a copy (guide A-126).
    //
    // STAGE 8 T5 (D8-9, the user's Q8): `modified`. When set, and the update holds a change -- never instead of one --
    // the same update writes it as the Info dictionary's `/ModDate`, and as the packet's `xmp:ModifyDate` and
    // `xmp:MetadataDate` where there is a parsed packet. A document with no Info dictionary gets one holding it; one with
    // no packet gets none. Unset, as every caller but `core/doc/SaveCoordinator` leaves it, no date is written.
    virtual Status writeRevision(DocumentHandle document, const QString& temporaryPath, SaveForm form,
                                 const std::optional<QDateTime>& modified = std::nullopt) = 0;

    // `adoptRevision`: after the replace, `path` holds the newest revision on disk. The sink compares
    // against it from now on, and `repairReport()` and `documentId()` describe it. The ENGINE is not
    // reloaded by a save: it goes on drawing what `showEdits` last handed it, which is what was just
    // written (S6 T4, D6-2). Its PAGE TREE (`pages()`) is unchanged by the save -- the order just written,
    // each page as read at open -- and an unsaved rotation's render delta stays relative to it (D3-15).
    // STAGE 7 T6 (D7-29): after a `Rewrite`, the sink also keeps the file the rewrite was made from, so an undo can
    // bring back what the rewrite dropped. A document with no sink adopts only the file's identity.
    virtual Status adoptRevision(DocumentHandle document, const QString& path) = 0;

    // WHAT THE SCREEN SHOWS IS WHAT SAVE WRITES -- Stage 6 T4, decision **D6-2**, which ends D3-15 for
    // every edit a render parameter cannot express (an annotation's appearance is the first). Composes
    // `document`'s update exactly as `writeRevision` would, VERIFIES the composition exactly as it does,
    // and then has the engine of `document` -- and of each handle in `viewers`, a `window.new` companion
    // that draws the same document through a handle of its own -- draw the newest revision on disk
    // followed by that update. The engine swaps it in on the render thread, between jobs, before its
    // next call for that handle; this returns once it is queued. `CommandJournal` calls it after every
    // command, undo and redo, so an edit Save could not write is REFUSED WHEN IT IS MADE: on any
    // failure nothing is queued, every engine keeps what it draws, and the refusal is
    // `error.edit.notShown` with the failure's key as its context.
    //
    // A document with NO SINK (one this build will not edit) has no update: its engine is put back on
    // the bytes it opened, which is no work when it never left them -- what a companion detached from
    // its leader asks for its own handle.
    virtual Status showEdits(DocumentHandle document, const std::vector<DocumentHandle>& viewers) = 0;

    // THE VERIFY RUNS OFF THE CALLING THREAD -- Stage 7 T4 (`Stage7-Assembly-Plan.md` Q4, `DW-4`'s second cause). A
    // backend may compose, hand every engine the update GATED on the verify, start the verify elsewhere and return:
    // a compose that fails is still refused at once, by the same key, and an engine swaps the update in only once
    // the verify has passed -- a job that needs it waits -- so what the screen shows is still what Save writes.
    //
    // `settleEdits` WAITS for the verify of `document`'s last `showEdits` and answers it, ONCE: success, or
    // `error.edit.notShown` with the verify's key as its context -- after which every engine, and `pages()`,
    // `outline()` and `destinations()`, are back on what they were before that show. Success when none is pending,
    // which is every answer of a backend that verifies before `showEdits` returns. `CommandJournal::settle` calls
    // it, and takes the operation back on a refusal.
    //
    // `setEditsSettled` names what to call -- ON THE VERIFYING THREAD -- when a verify of `document` finishes, so a
    // window can post itself a `settle` and a refusal is taken back without waiting for the next command. Never
    // called once it returns with an empty function, or once the document is closed.
    virtual Status settleEdits(DocumentHandle document) = 0;
    virtual void setEditsSettled(DocumentHandle document, std::function<void()> settled) = 0;

    // WHICH LAYERS THE SCREEN HIDES -- Stage 7 T17, decision D7-9. VIEW STATE, NOT AN EDIT: from now on the engine of
    // `document` -- this handle alone; a companion window has its own -- draws whatever `showEdits` hands it followed by
    // a VIEW-ONLY update, the default configuration's `/OFF` the groups named here and every other one on, `/AS`'s
    // screen applications taken out so a print-only group shown is drawn. **Save never writes it and the sink never
    // sees it**: no byte of the document changes and nothing is dirtied. Kept per handle across later shows; the empty
    // list hides nothing. A group the document no longer lists is skipped. Refused, with every engine drawing what it
    // drew, for an unknown handle, a document with no layers, or a view the engine cannot be handed
    // (`error.layer.viewNotShown` with the reason). The caller keys its tiles by `LayerView::key` of the same set.
    virtual Status showLayers(DocumentHandle document, const std::vector<LayerId>& hidden) = 0;
    // THE ANNOTATIONS THAT VIEW HIDES -- Stage 8 guide I-01: each that names a layer in `/OC` which is off on this
    // handle's screen, by where the document as last shown lists it, which is where the model's store lists it. The engine
    // does not draw them; nothing may be clicked, edited or aimed at there (D6-27's rule for a hidden annotation). Asked
    // again after `showLayers` and after every command. Empty for a document with none, and for an unknown handle.
    virtual std::vector<AnnotationPlacement> annotationsOffScreen(DocumentHandle document) const = 0;

    // The six, for a document this backend opened. Null when unimplemented; never a silent stub.
    virtual IPageRasterizer* rasterizer(DocumentHandle document) = 0;
    virtual ITextExtractor*  textExtractor(DocumentHandle document) = 0;
    virtual MutationSink*    mutationSink(DocumentHandle document) = 0;
    virtual ISigner*         signer(DocumentHandle document) = 0;
    virtual IOcrEngine*      ocrEngine() = 0;
    virtual IIndexer*        indexer() = 0;
};

// The names of the interfaces `backend` does not implement. Empty means all seven, which will not
// be true before Stage 16. Written as one function rather than seven `if`s at each call site, and
// kept beside the names so that adding an interface without extending both is a size mismatch the
// compiler reports.
inline std::vector<std::string_view> unimplementedBackendInterfaces(const IDocumentBackend& backend)
{
    const std::array<bool, kBackendInterfaceCount> present = backend.implementedInterfaces();
    std::vector<std::string_view> missing;
    for (std::size_t i = 0; i < kBackendInterfaceCount; ++i) {
        if (!present[i]) missing.push_back(backendInterfaceNames()[i]);
    }
    return missing;
}

} // namespace rawpage::core

#endif // RAWPAGE_CORE_BACKEND_H
