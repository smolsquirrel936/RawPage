#include "pdf/render/PdfiumRasterizer.h"

#include "pdf/render/PdfiumDocument.h"
#include "pdf/render/PdfiumInit.h"

#include <fpdf_annot.h>
#include <fpdf_edit.h>
#include <fpdf_formfill.h>
#include <fpdfview.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <mutex>
#include <optional>
#include <utility>
#include <vector>

namespace rawpage::pdf::render {
namespace {

// `core/render/TileGrid`'s tile, and the largest pattern cell any other region is given a margin for.
constexpr int kTile = 512;
constexpr int kLargestCell = 512;
// The largest letter PDFium stamps as a picture, in device pixels of its em; a larger one is drawn as an outline.
constexpr int kLargestStampedLetter = 50;
// The most of the drawing buffer kept between two regions: a tile with the largest margin it may have, and more --
// 1,542 pixels square at most, 9.1 MiB; an ordinary tile's 563 by 514 is 1.1.
constexpr qsizetype kKeptBuffer = 10 << 20;

// THE BUFFER A REGION IS DRAWN INTO, kept from one region to the next: taken for as long as this lives and given back after.
// One for the process, the render worker being one; a second thread drawing at the same time has a buffer of its own for
// that once.
//
// NOT `thread_local`, which it first was. With this compiler a `thread_local` object's DESTRUCTOR RUNS AFTER ITS STORAGE HAS
// BEEN FREED, on every thread that ends (measured 2026-12-04 with a program of its own: 300 threads of 300, at -O0 and -O2).
// Destroying a `QByteArray` there frees whatever the heap has since put in its place. It passed the release suite whole and
// crashed one bench of the debug one (`Implementation-Plan.md` §1.5, convention 26).
class DrawingBuffer {
public:
    explicit DrawingBuffer(qsizetype bytes)
    {
        {
            const std::lock_guard<std::mutex> guard(mutex());
            held_ = std::exchange(kept(), QByteArray());
        }
        if (held_.size() < bytes) held_ = QByteArray(bytes, Qt::Uninitialized);
    }
    ~DrawingBuffer()
    {
        if (held_.size() > kKeptBuffer) return;   // a snapshot's 200 MB is not kept for the next tile
        const std::lock_guard<std::mutex> guard(mutex());
        if (kept().size() < held_.size()) kept().swap(held_);
    }
    DrawingBuffer(const DrawingBuffer&) = delete;
    DrawingBuffer& operator=(const DrawingBuffer&) = delete;

    char* data() { return held_.data(); }

private:
    static std::mutex& mutex()
    {
        static std::mutex one;
        return one;
    }
    static QByteArray& kept()
    {
        static QByteArray one;
        return one;
    }
    QByteArray held_;
};

core::Error rasterError(core::ErrorCode code, const char* key, const QString& context)
{
    return core::Error{code, QLatin1String(key), context};
}

// A PAGE'S FIELDS AS PAPER SHOWS THEM, for as long as this lives (Stage 8 guide I-01). `FPDF_FFLDraw` draws a field by what
// its flags say of the SCREEN and never asks whether it is printing: one that is not viewed and is printed stays off the
// paper, and one viewed and not printed goes on it. `FPDF_RenderPageBitmap` reads the flags of every other annotation
// rightly, the print flag being its. So while a page is drawn for paper each field's screen flag says what its print flag
// says, and is put back after -- in the engine's own copy, which nothing writes.
class FieldsForPaper {
public:
    FieldsForPaper(FPDF_PAGE page, bool printing) : page_(page)
    {
        if (!printing) return;
        const int count = FPDFPage_GetAnnotCount(page_);
        for (int index = 0; index < count; ++index) {
            FPDF_ANNOTATION annotation = FPDFPage_GetAnnot(page_, index);
            if (annotation == nullptr) continue;
            if (FPDFAnnot_GetSubtype(annotation) == FPDF_ANNOT_WIDGET) {
                const int flags = FPDFAnnot_GetFlags(annotation);
                const int wanted = (flags & FPDF_ANNOT_FLAG_PRINT) != 0 ? flags & ~FPDF_ANNOT_FLAG_NOVIEW : flags | FPDF_ANNOT_FLAG_NOVIEW;
                if (wanted != flags && FPDFAnnot_SetFlags(annotation, wanted)) changed_.emplace_back(index, flags);
            }
            FPDFPage_CloseAnnot(annotation);
        }
    }
    ~FieldsForPaper()
    {
        for (const auto& [index, flags] : changed_) {
            FPDF_ANNOTATION annotation = FPDFPage_GetAnnot(page_, index);
            if (annotation == nullptr) continue;
            (void)FPDFAnnot_SetFlags(annotation, flags);
            FPDFPage_CloseAnnot(annotation);
        }
    }
    FieldsForPaper(const FieldsForPaper&) = delete;
    FieldsForPaper& operator=(const FieldsForPaper&) = delete;

private:
    FPDF_PAGE page_;
    std::vector<std::pair<int, int>> changed_;
};

// A REGION IS DRAWN WITH A MARGIN THAT IS THROWN AWAY -- Stage 8 guide I-11. How many pixels more on each side, along one
// axis: what is asked for is `size` of them, and the page's cell is `cell` of them there.
//
//   * ONE PIXEL, always. What is drawn at a region's very edge is drawn without its neighbours: a picture being enlarged
//     came out up to 45 levels from the same page drawn whole, and a letter cut there up to 142.
//   * A LETTER'S WIDTH ON THE LEFT, always. PDFium stamps letters of up to `kLargestStampedLetter` pixels at whole ones, and
//     one whose origin lies LEFT of the region -- a negative place -- lands a pixel from where it lands in the page: the
//     first columns of every tile that cut a word, 24,333 pixels of `text-a4.pdf` at 288 dpi against 125 with this
//     (measured 2026-12-04). The other three sides have no such place.
//   * A TILING PATTERN'S CELL, so that every region lays the pattern out the same way (`PatternCells.h`). Not where a cell
//     is larger than the viewer's tile, though: then none of the tiles beside this one can hold a cell either, and they
//     agree without it. For a region that is no tile the bound is the most a margin may cost.
int marginFor(double cell, int size, int otherSize) noexcept
{
    const int cellPixels = static_cast<int>(std::ceil(std::min(cell, 1e6)));
    if (cellPixels <= 0) return 1;
    const bool tile = size <= kTile && otherSize <= kTile;
    return cellPixels <= (tile ? kTile + 2 : kLargestCell) ? cellPixels + 1 : 1;   // the two a tile is drawn with anyway
}

} // namespace

PdfiumRasterizer::PdfiumRasterizer(PdfiumDocument& document, bool seamless) : document_(document), seamless_(seamless) {}

core::Result<core::RasterImage> PdfiumRasterizer::raster(const core::render::RenderRequest& request)
{
    if (!request.isValid()) {
        // Refused rather than rendered. Every field `isValid()` checks has a silent failure mode:
        // a zero scale divides, an empty tile allocates nothing and returns a valid-LOOKING empty
        // image, and an invalid `Revision` is D2-12's stale-tile bug arriving as a cache key.
        return rasterError(core::ErrorCode::InvalidArgument, "error.render.badRequest",
                           QString::number(request.pageIndex));
    }

    // THE PAGE IS READ FROM THE TREE THE ENGINE DRAWS, UNDER THE LOCK, AFTER THE SWAP (Stage 7 T3, D7-3). A page
    // command reloads the engine with the pages in a new order, and the swap happens at the top of the first
    // engine call after it -- so the page read before taking the lock could be the old order's page at this
    // index, sized and turned for another page. Read inside, it is always the page the engine is about to draw.
    // The cost is that the bitmap's size is known only under the lock; the buffer is still allocated outside it.
    core::PdfSize pageSize;
    core::PageRotation pageOwnRotation = core::PageRotation::None;
    int openedIndex = -1;
    // S7 T4: a revision waiting for its verify is waited for HERE, holding no lock -- so other documents' jobs and
    // the UI thread's engine calls do not wait behind it (`PdfiumDocument::show`).
    document_.awaitShown();
    {
        const std::lock_guard<EngineMutex> guard(engineLock());
        if (document_.engineHandle() == nullptr) {
            return rasterError(core::ErrorCode::Corrupted, "error.render.failed",
                               QString::number(request.pageIndex));
        }
        const core::Page* page = document_.drawnPagesLocked().at(request.pageIndex);
        if (page == nullptr) {
            return rasterError(core::ErrorCode::NotFound, "error.render.noSuchPage",
                               QString::number(request.pageIndex));
        }
        pageSize = page->displaySize();
        pageOwnRotation = page->rotation();
        openedIndex = document_.openedIndexLocked(request.pageIndex);
    }

    // The page's size in device pixels, rounded UP. Rounding down loses the last row and column of
    // a page whose scaled size is fractional, which shows as a one-pixel white line along two
    // edges of every page at most zoom levels.
    // The page's own `/Rotate` is already in `displaySize()` AND is already applied by PDFium.
    // The VIEW rotation is ours and is passed to `FPDF_RenderPageBitmap` below as its `rotate`
    // argument, which is additive -- so here it only swaps the extent we ask for.
    // Stage 3 T8 (D3-15): an unsaved page rotation arrives as a DELTA on top of the `/Rotate` PDFium
    // already applies, and composes with the view rotation exactly as a second view turn would.
    const core::PageRotation drawn = core::combine(request.viewRotation, request.pageRotationDelta);
    const core::PdfSize display = core::swapsAxes(drawn)
                                      ? core::PdfSize{pageSize.height, pageSize.width}
                                      : pageSize;
    const int pageWidth =
        std::max(1, static_cast<int>(std::ceil(display.width * request.deviceScale)));
    const int pageHeight =
        std::max(1, static_cast<int>(std::ceil(display.height * request.deviceScale)));

    // A tile entirely outside the page is a caller error rather than an empty image, because an
    // empty image is indistinguishable from a blank page and would be cached as one.
    if (request.tile.x >= pageWidth || request.tile.y >= pageHeight) {
        return rasterError(core::ErrorCode::InvalidArgument, "error.render.badRequest",
                           QString::number(request.pageIndex));
    }

    // WHAT IS DRAWN is what was asked for and a margin round it, never past the page: a page drawn whole, and a side of a
    // region that is the page's own, are drawn exactly as they always were.
    int left = request.tile.x, top = request.tile.y;
    int right = request.tile.x + request.tile.width, bottom = request.tile.y + request.tile.height;
    if (seamless_ && (left > 0 || top > 0 || right < pageWidth || bottom < pageHeight)) {
        const PatternCell cell = document_.patternCell(openedIndex);
        const bool turned = core::swapsAxes(core::combine(pageOwnRotation, drawn));
        const double across = (turned ? cell.height : cell.width) * request.deviceScale;
        const double down = (turned ? cell.width : cell.height) * request.deviceScale;
        // Both or neither: a cell that does not fit one way is not stamped whatever it is given the other.
        const bool either = marginFor(across, request.tile.width, request.tile.height) == 1 || marginFor(down, request.tile.height, request.tile.width) == 1;
        const int x = either ? 1 : marginFor(across, request.tile.width, request.tile.height);
        const int y = either ? 1 : marginFor(down, request.tile.height, request.tile.width);
        left = std::min(left, std::max(0, left - std::max(x, kLargestStampedLetter)));
        top = std::min(top, std::max(0, top - y));
        right = std::max(right, std::min(pageWidth, right + x));
        bottom = std::max(bottom, std::min(pageHeight, bottom + y));
    }

    // TRANSPARENT OR WHITE, and the choice reaches the bitmap's FORMAT as well as its fill.
    // `Bgrx8888` has no alpha channel at all, so asking for a transparent background while
    // reporting that format would hand `ui/` four bytes whose fourth is padding -- and the page
    // would composite as opaque whatever was drawn.
    const bool transparent =
        core::render::hasFlag(request.flags, core::render::RenderFlags::TransparentBackground);

    core::RasterImage image;
    image.width = right - left;
    image.height = bottom - top;
    image.bytesPerLine = image.width * 4;
    image.format = transparent ? core::PixelFormat::Bgra8888 : core::PixelFormat::Bgrx8888;

    // Allocated before the lock is taken. A large allocation inside the engine lock would serialize
    // every worker on the allocator as well as on PDFium, which is the difference between a lock
    // that costs 5 % and one that costs half the throughput.
    //
    // A REGION DRAWN WIDER THAN IT WAS ASKED FOR -- every tile that does not begin at the page's left -- is drawn into a
    // buffer that is kept, and what was asked for is copied out of it below: a second fresh quarter of a megabyte a tile
    // costs more than the columns that are thrown away (measured 2026-12-04).
    std::optional<DrawingBuffer> drawnInto;
    const qsizetype drawnBytes = static_cast<qsizetype>(image.bytesPerLine) * image.height;
    const bool copied = image.width != request.tile.width;
    if (copied) {
        drawnInto.emplace(drawnBytes);
    } else {
        image.pixels = QByteArray(drawnBytes, Qt::Uninitialized);
    }
    char* const buffer = copied ? drawnInto->data() : image.pixels.data();

    int flags = FPDF_ANNOT;   // annotation appearances are part of the page unless asked otherwise
    if (!core::render::hasFlag(request.flags, core::render::RenderFlags::Annotations))
        flags = 0;
    if (core::render::hasFlag(request.flags, core::render::RenderFlags::Grayscale))
        flags |= FPDF_GRAYSCALE;
    if (core::render::hasFlag(request.flags, core::render::RenderFlags::NoSmoothText))
        flags |= FPDF_RENDER_NO_SMOOTHTEXT;
    if (core::render::hasFlag(request.flags, core::render::RenderFlags::NoSmoothImage))
        flags |= FPDF_RENDER_NO_SMOOTHIMAGE;
    if (core::render::hasFlag(request.flags, core::render::RenderFlags::NoSmoothPath))
        flags |= FPDF_RENDER_NO_SMOOTHPATH;
    if (core::render::hasFlag(request.flags, core::render::RenderFlags::NoNativeText))
        flags |= FPDF_NO_NATIVETEXT;
    // S7 T15 (D7-45): PDFium judges optional content by its `/Print` usage under this flag, its `/View` one without.
    if (core::render::hasFlag(request.flags, core::render::RenderFlags::Printing))
        flags |= FPDF_PRINTING;

    {
        // EVERYTHING inside the lock -- LoadPage, bitmap creation, the render, and the destroy.
        // Locking only the render call leaves `FPDFBitmap_Create` and `_Destroy` racing on
        // PDFium's allocator, which is what the T3 probe crashed inside (I-05).
        const std::lock_guard<EngineMutex> guard(engineLock());

        auto* document = static_cast<FPDF_DOCUMENT>(document_.engineHandle());
        if (document == nullptr) {
            return rasterError(core::ErrorCode::Corrupted, "error.render.failed",
                               QString::number(request.pageIndex));
        }
        // ANOTHER SWAP MAY HAVE COME BETWEEN THE TWO LOCKS -- a content box asked on the UI thread enters the
        // engine too. A page that is no longer the one this bitmap was sized for is refused, and the tile is
        // asked for again at the next paint, rather than drawn into the other page's extent.
        const core::Page* page = document_.drawnPagesLocked().at(request.pageIndex);
        if (page == nullptr || page->displaySize() != pageSize || page->rotation() != pageOwnRotation) {
            return rasterError(core::ErrorCode::Unavailable, "error.render.failed",
                               QString::number(request.pageIndex));
        }

        FPDF_PAGE enginePage = FPDF_LoadPage(document, request.pageIndex);
        if (enginePage == nullptr) {
            return rasterError(core::ErrorCode::ParseFailure, "error.render.noSuchPage",
                               QString::number(request.pageIndex));
        }

        // Stage 6 T4 (D6-2): AFTER A RELOAD the engine may hold a newer `/Rotate` than `pages()`
        // describes -- the composed update carries any unsaved rotation as well as the annotations --
        // while the request's delta is relative to `pages()`. So the loaded page's own rotation is read
        // and the difference handed back here; before any reload the two agree and this adds nothing.
        // Without it, a rotation followed by a highlight on the same page turns that page twice.
        const int loadedQuarters = FPDFPage_GetRotation(enginePage);
        const int correction = static_cast<int>(page->rotation()) / 90 - (loadedQuarters < 0 ? 0 : loadedQuarters);
        const int rotate = static_cast<int>(core::rotateBy(drawn, correction)) / 90;

        // The bitmap is built over OUR buffer rather than PDFium's, so the pixels never have to be
        // copied out -- `FPDFBitmap_CreateEx` takes the stride, which is why `RasterImage` carries
        // one rather than assuming `width * 4` (I-03's argument, and the reason a padded buffer
        // draws diagonal garbage when a caller assumes otherwise).
        FPDF_BITMAP bitmap = FPDFBitmap_CreateEx(
            image.width, image.height, transparent ? FPDFBitmap_BGRA : FPDFBitmap_BGRx,
            buffer, image.bytesPerLine);
        if (bitmap == nullptr) {
            FPDF_ClosePage(enginePage);
            return rasterError(core::ErrorCode::IoFailure, "error.render.failed",
                               QString::number(request.pageIndex));
        }

        // WHITE unless the transparency grid asked otherwise. A page is paper, and leaving the
        // buffer uninitialized would render text onto whatever the allocator last held -- so the
        // fill is unconditional and only its COLOUR moves. `0x00000000` is fully transparent
        // black, which is what lets a viewer show what is behind an unpainted region.
        FPDFBitmap_FillRect(bitmap, 0, 0, image.width, image.height,
                            transparent ? 0x00000000 : 0xFFFFFFFF);

        // THE CALL THAT LOOKS WRONG AND IS NOT. The size arguments are the WHOLE scaled page and
        // the origin is NEGATIVE: that is how `FPDF_RenderPageBitmap` renders a region into a
        // smaller bitmap. Passing the tile's size as the page size scales the entire page into the
        // tile instead, putting a thumbnail of the page in every tile.
        // `rotate` IS THE VIEW ROTATION PLUS THE UNSAVED DELTA (and, after a reload, the correction
        // above), AND NOTHING ELSE. PDFium applies the
        // page's `/Rotate` itself, so passing the page's whole rotation here would rotate it twice --
        // which reads as "rotate view is broken for some documents and fine for others", the worst
        // shape of rendering bug because it depends on the file.
        FPDF_RenderPageBitmap(bitmap, enginePage, -left, -top, pageWidth, pageHeight, rotate, flags);

        // AND THE WIDGETS, WHICH THE CALL ABOVE DOES NOT DRAW (I-21). PDFium renders every
        // annotation except `/Subtype /Widget` from `FPDF_RenderPageBitmap`; a widget's `/AP` is
        // reachable only through `FPDF_FFLDraw`. Without this, `forms-acroform.pdf` renders as its
        // labels and eleven blank spaces -- committed as a golden baseline for four days, because
        // a suite comparing our output with our own earlier output cannot see an absence.
        //
        // SAME GEOMETRY, SAME ROTATION, DELIBERATELY. The arguments mirror the render exactly: a
        // widget layer drawn at a different origin or rotation is worse than none, since it lands
        // on the page looking like a rendering fault rather than like a missing feature.
        //
        // GATED ON THE ANNOTATIONS FLAG, because a widget IS an annotation. Someone turning
        // annotations off and still getting form fields would be reading a flag that half works.
        //
        // OR ON `FormFields` ALONE (Stage 8 T13, D8-24): a page printed with no comments still carries its form fields -- a
        // field's value is the document's, not a comment on it -- so the widgets are drawn and every other annotation is
        // not. Nothing asked for `FormFields` without `Annotations` before T13.
        auto* form = static_cast<FPDF_FORMHANDLE>(document_.formHandle());
        const bool fieldsAlone = (flags & FPDF_ANNOT) == 0 && core::render::hasFlag(request.flags, core::render::RenderFlags::FormFields);
        if (form != nullptr && ((flags & FPDF_ANNOT) != 0 || fieldsAlone)) {
            // `FORM_OnAfterLoadPage` is what gives PDFium a per-page view of the form for this
            // page; `FPDF_FFLDraw` without it draws nothing at all on some documents and is the
            // kind of omission that looks like the feature simply not working. Its partner is
            // called before the page closes, below, and the pairing is why both are here rather
            // than one being folded into the draw.
            //
            // A FACT ABOUT THIS ARRANGEMENT, recorded because it is true rather than because
            // anything depends on it yet: the page's form view is created and torn down **inside
            // one tile's render**, so no form state survives between renders. That is exactly
            // right for drawing a `/AP` stream, which is what this is for, and it is the reason
            // nothing here is a foundation for interaction -- a field the user had focused or
            // typed into has nowhere to live across two tiles of the same page.
            const FieldsForPaper paper(enginePage, (flags & FPDF_PRINTING) != 0);
            FORM_OnAfterLoadPage(enginePage, form);
            FPDF_FFLDraw(form, bitmap, enginePage, -left, -top, pageWidth, pageHeight, rotate, fieldsAlone ? (flags | FPDF_ANNOT) : flags);
            FORM_OnBeforeClosePage(enginePage, form);
        }

        FPDFBitmap_Destroy(bitmap);
        FPDF_ClosePage(enginePage);
    }

    // THE MARGIN GOES, outside the lock: whole rows let go where they lie, or the region copied out from between them.
    const int skipRows = request.tile.y - top;
    const int skipColumns = request.tile.x - left;
    if (copied) {
        const qsizetype stride = static_cast<qsizetype>(request.tile.width) * 4;
        image.pixels = QByteArray(stride * request.tile.height, Qt::Uninitialized);
        char* const wanted = image.pixels.data();
        for (int row = 0; row < request.tile.height; ++row) {
            std::memcpy(wanted + stride * row, buffer + static_cast<qsizetype>(skipRows + row) * image.bytesPerLine + static_cast<qsizetype>(skipColumns) * 4,
                        static_cast<std::size_t>(stride));
        }
        image.bytesPerLine = static_cast<int>(stride);
        image.width = request.tile.width;
    } else if (bottom - top != request.tile.height) {
        image.pixels.remove(0, static_cast<qsizetype>(skipRows) * image.bytesPerLine);
        image.pixels.truncate(static_cast<qsizetype>(request.tile.height) * image.bytesPerLine);
    }
    image.height = request.tile.height;
    if (!image.isValid()) {
        return rasterError(core::ErrorCode::Corrupted, "error.render.failed",
                           QString::number(request.pageIndex));
    }
    return image;
}

} // namespace rawpage::pdf::render
