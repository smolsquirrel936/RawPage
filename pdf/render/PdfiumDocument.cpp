#include "pdf/render/PdfiumDocument.h"

#include "core/Log.h"
#include "core/text/LayoutAnalyzer.h"
#include "core/text/PageTextModel.h"
#include "core/doc/OutlineGenerator.h"
#include "pdf/cos/XrefRepair.h"
#include "pdf/render/PdfiumInit.h"
#include "pdf/render/PdfiumTextExtractor.h"

// fpdfview.h alone is not enough, and the split is not where you would guess: the page BOXES are
// in fpdf_transformpage.h (they share a header with the functions that MOVE a page, not with the
// ones that describe it), the ROTATION is in fpdf_edit.h, and the page LABEL in fpdf_doc.h.
// Stage 5 T8's search units add the annotations (fpdf_annot.h) and the attachments (fpdf_attachment.h).
#include <fpdf_annot.h>
#include <fpdf_attachment.h>
#include <fpdf_catalog.h>
#include <fpdf_doc.h>
#include <fpdf_edit.h>
#include <fpdf_formfill.h>
#include <fpdf_signature.h>
#include <fpdf_structtree.h>
#include <fpdf_text.h>
#include <fpdf_thumbnail.h>
#include <fpdf_transformpage.h>
#include <fpdfview.h>

#include <QFile>
#include <QFileInfo>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <functional>
#include <limits>
#include <mutex>
#include <optional>
#include <vector>

namespace rawpage::pdf::render {
namespace {

core::Error openError(core::ErrorCode code, const char* key, const QString& context)
{
    return core::Error{code, QLatin1String(key), context};
}

// DOES THIS LOOK LIKE A PDF AT ALL? Asked only once PDFium has already refused the bytes, and only to
// choose between two refusals that PDFium reports identically (`FPDF_ERR_FORMAT` for both): *the file
// is damaged* and *this is not a PDF*. Stage 2 issue I-32 -- every damaged corpus file PDFium could
// not open was reported as "not a PDF file", which is false and sent the reader looking for the wrong
// problem.
//
// A `%PDF-` header anywhere in the first 4 KiB. ISO 32000 lets a header sit behind up to 1,024 bytes
// of junk (`corpus/malformed/junk-before-header.pdf` puts it exactly there), and the window is wider
// than that on purpose: this only picks a SENTENCE, so a generous window costs nothing, while a tight
// one would call a damaged file with a longer preamble "not a PDF" again.
bool looksLikePdf(const QByteArray& bytes)
{
    constexpr qsizetype kHeaderWindow = 4096;
    return bytes.left(kHeaderWindow).contains("%PDF-");
}

// A page label, as UTF-16LE from `FPDF_GetPageLabel`. Empty when the document has none, which is
// the ordinary case -- most files number their pages implicitly.
// S6 T2. PDFium's subtype constant as the model's. `core::AnnotationSubtype` happens to number its
// values as PDFium does; this maps them explicitly anyway, and the asserts are what would fail if
// either side ever renumbered.
core::AnnotationSubtype subtypeFromEngine(int subtype)
{
    static_assert(static_cast<int>(core::AnnotationSubtype::Text) == FPDF_ANNOT_TEXT);
    static_assert(static_cast<int>(core::AnnotationSubtype::Ink) == FPDF_ANNOT_INK);
    static_assert(static_cast<int>(core::AnnotationSubtype::ThreeD) == FPDF_ANNOT_THREED);
    static_assert(static_cast<int>(core::AnnotationSubtype::XfaWidget) == FPDF_ANNOT_XFAWIDGET);
    static_assert(static_cast<int>(core::AnnotationSubtype::Redact) == FPDF_ANNOT_REDACT);
    if (subtype < FPDF_ANNOT_UNKNOWN || subtype > FPDF_ANNOT_REDACT) return core::AnnotationSubtype::Unknown;
    return static_cast<core::AnnotationSubtype>(subtype);
}

// One loaded page's `/Annots`, entry by entry, as the engine reads them (D6-3). The caller holds the
// engine lock.
std::vector<core::AnnotationFact> annotationFactsOf(FPDF_PAGE page)
{
    std::vector<core::AnnotationFact> facts;
    const int count = FPDFPage_GetAnnotCount(page);
    facts.reserve(static_cast<std::size_t>(std::max(0, count)));
    for (int index = 0; index < count; ++index) {
        core::AnnotationFact fact;
        if (FPDF_ANNOTATION annotation = FPDFPage_GetAnnot(page, index)) {
            fact.dictionary = true;
            fact.subtype = subtypeFromEngine(FPDFAnnot_GetSubtype(annotation));
            FS_RECTF rect{};
            if (FPDFAnnot_GetRect(annotation, &rect))
                fact.rect = core::normalizedRect(rect.left, rect.bottom, rect.right, rect.top);
            FPDFPage_CloseAnnot(annotation);
        }
        facts.push_back(fact);
    }
    return facts;
}

QString pageLabel(FPDF_DOCUMENT document, int index)
{
    requireEngineLock();
    const unsigned long bytes = FPDF_GetPageLabel(document, index, nullptr, 0);
    // 2 is the terminator alone. PDFium reports the size INCLUDING it, so a label of zero
    // characters and no label at all are indistinguishable here -- and both mean "no label".
    if (bytes <= 2)
        return {};

    std::vector<char> buffer(bytes);
    const unsigned long written = FPDF_GetPageLabel(document, index, buffer.data(), bytes);
    if (written <= 2)
        return {};
    return QString::fromUtf16(reinterpret_cast<const char16_t*>(buffer.data()),
                              static_cast<qsizetype>((written / 2) - 1));
}

// ---------------------------------------------------------------------------------------------
// WHAT THE DOCUMENT SAYS ABOUT ITSELF -- the outline, the named destinations and the Info
// dictionary. S4 T4, decisions D4-3 and D4-4.
// ---------------------------------------------------------------------------------------------

// UTF-16LE out of one of PDFium's two-call string APIs: ask for the size, allocate, ask again.
// `reader` is the API, so the three callers below cannot each get the terminator arithmetic
// slightly differently -- which is the shape of bug that produces a title with a trailing NUL that
// only shows up in a tooltip.
template <typename Reader>
QString wideStringFrom(Reader reader)
{
    const unsigned long bytes = reader(nullptr, 0);
    // 2 is the terminator alone: an empty string and an absent one are indistinguishable here, and
    // both mean "nothing to show".
    if (bytes <= 2) return {};
    std::vector<char> buffer(bytes);
    const unsigned long written = reader(buffer.data(), bytes);
    if (written <= 2) return {};
    return QString::fromUtf16(reinterpret_cast<const char16_t*>(buffer.data()),
                              static_cast<qsizetype>((written / 2) - 1));
}

// S9 T3 (D9-2): the field types are PDFium's numbers, so the engine's reading and the first-party one compare as they are.
static_assert(static_cast<int>(core::FieldType::Unknown) == FPDF_FORMFIELD_UNKNOWN);
static_assert(static_cast<int>(core::FieldType::PushButton) == FPDF_FORMFIELD_PUSHBUTTON);
static_assert(static_cast<int>(core::FieldType::CheckBox) == FPDF_FORMFIELD_CHECKBOX);
static_assert(static_cast<int>(core::FieldType::RadioButton) == FPDF_FORMFIELD_RADIOBUTTON);
static_assert(static_cast<int>(core::FieldType::ComboBox) == FPDF_FORMFIELD_COMBOBOX);
static_assert(static_cast<int>(core::FieldType::ListBox) == FPDF_FORMFIELD_LISTBOX);
static_assert(static_cast<int>(core::FieldType::Text) == FPDF_FORMFIELD_TEXTFIELD);
static_assert(static_cast<int>(core::FieldType::Signature) == FPDF_FORMFIELD_SIGNATURE);

// S9 T3 (D9-2): every WIDGET of one loaded page, as the engine reads its field -- the full name, the type, the value,
// the flags and how many widgets the field has -- for `core::FormModel::assess`. Only a widget the engine files under a
// field gives a name; one it does not is kept with none, because a widget the first-party reader calls a field and the
// engine does not is a disagreement. Without a form-fill environment there is nothing to ask, and nothing is appended:
// a form then disagrees with an engine that reads no field, and is read-only. The caller holds the engine lock.
void appendFormFacts(FPDF_FORMHANDLE form, FPDF_PAGE page, int pageIndex, std::vector<core::FormFieldFact>& into)
{
    if (form == nullptr) return;
    const int count = FPDFPage_GetAnnotCount(page);
    for (int index = 0; index < count; ++index) {
        FPDF_ANNOTATION annotation = FPDFPage_GetAnnot(page, index);
        if (annotation == nullptr) continue;
        if (FPDFAnnot_GetSubtype(annotation) == FPDF_ANNOT_WIDGET) {
            core::FormFieldFact fact;
            fact.page = pageIndex;
            fact.position = index;
            fact.name = wideStringFrom([form, annotation](void* buffer, unsigned long size) {
                return FPDFAnnot_GetFormFieldName(form, annotation, static_cast<FPDF_WCHAR*>(buffer), size);
            });
            const int type = FPDFAnnot_GetFormFieldType(form, annotation);
            fact.type = type >= FPDF_FORMFIELD_UNKNOWN && type <= FPDF_FORMFIELD_SIGNATURE ? static_cast<core::FieldType>(type)
                                                                                           : core::FieldType::Unknown;
            fact.value = wideStringFrom([form, annotation](void* buffer, unsigned long size) {
                return FPDFAnnot_GetFormFieldValue(form, annotation, static_cast<FPDF_WCHAR*>(buffer), size);
            });
            const int flags = FPDFAnnot_GetFormFieldFlags(form, annotation);
            fact.flags = flags < 0 ? 0u : static_cast<std::uint32_t>(flags);
            fact.widgets = std::max(0, FPDFAnnot_GetFormControlCount(form, annotation));
            into.push_back(std::move(fact));
        }
        FPDFPage_CloseAnnot(annotation);
    }
}

core::Destination destinationFrom(FPDF_DOCUMENT document, FPDF_DEST dest)
{
    core::Destination destination;
    if (dest == nullptr) return destination;   // unresolved: pageIndex stays -1

    // -1 for a destination naming a page that is not there -- `corpus/ordinary/dests-named.pdf`'s
    // `ghost-page` is exactly this, and it is carried rather than dropped (D4-3).
    destination.pageIndex = FPDFDest_GetDestPageIndex(document, dest);

    unsigned long parameterCount = 0;
    FS_FLOAT parameters[4] = {0, 0, 0, 0};
    switch (FPDFDest_GetView(dest, &parameterCount, parameters)) {
    case PDFDEST_VIEW_XYZ:   destination.fit = core::Destination::Fit::XYZ; break;
    case PDFDEST_VIEW_FIT:   destination.fit = core::Destination::Fit::Fit; break;
    case PDFDEST_VIEW_FITH:  destination.fit = core::Destination::Fit::FitH; break;
    case PDFDEST_VIEW_FITV:  destination.fit = core::Destination::Fit::FitV; break;
    case PDFDEST_VIEW_FITR:  destination.fit = core::Destination::Fit::FitR; break;
    case PDFDEST_VIEW_FITB:  destination.fit = core::Destination::Fit::FitB; break;
    case PDFDEST_VIEW_FITBH: destination.fit = core::Destination::Fit::FitBH; break;
    case PDFDEST_VIEW_FITBV: destination.fit = core::Destination::Fit::FitBV; break;
    default:                 destination.fit = core::Destination::Fit::Unknown; break;
    }

    // `/XYZ null null null` is legal and means *keep what you have* for each null, so the three
    // flags travel separately from their values. `FPDFDest_GetLocationInPage` answers for /XYZ; for
    // /FitH and /FitV the single parameter is the top or the left, and PDFium reports it through
    // `FPDFDest_GetView`'s parameter array instead.
    FPDF_BOOL hasX = 0;
    FPDF_BOOL hasY = 0;
    FPDF_BOOL hasZoom = 0;
    FS_FLOAT x = 0;
    FS_FLOAT y = 0;
    FS_FLOAT zoom = 0;
    if (FPDFDest_GetLocationInPage(dest, &hasX, &hasY, &hasZoom, &x, &y, &zoom) != 0) {
        destination.hasX = hasX != 0;
        destination.hasY = hasY != 0;
        destination.hasZoom = hasZoom != 0;
        destination.x = x;
        destination.y = y;
        destination.zoom = zoom;
    } else if (parameterCount >= 1) {
        switch (destination.fit) {
        case core::Destination::Fit::FitH:
        case core::Destination::Fit::FitBH:
            destination.hasY = true;
            destination.y = parameters[0];
            break;
        case core::Destination::Fit::FitV:
        case core::Destination::Fit::FitBV:
            destination.hasX = true;
            destination.x = parameters[0];
            break;
        default:
            break;
        }
    }
    return destination;
}

// The bounds on the walk below. `/First` and `/Next` are references, and a damaged or hostile file
// can point them in a circle: a reader that follows one does not fail, it HANGS, on a document that
// opens fine everywhere else. Depth is the nesting a real outline reaches many times over; the node
// cap is far above any real document's outline and far below a number that takes noticeable time.
constexpr int kMaxOutlineDepth = 32;
constexpr std::size_t kMaxOutlineNodes = 20000;

void readOutlineLevel(FPDF_DOCUMENT document, FPDF_BOOKMARK parent, int depth,
                      std::size_t& budget, std::vector<core::OutlineItem>& into)
{
    if (depth >= kMaxOutlineDepth) return;
    for (FPDF_BOOKMARK bookmark = FPDFBookmark_GetFirstChild(document, parent); bookmark != nullptr;
         bookmark = FPDFBookmark_GetNextSibling(document, bookmark)) {
        if (budget == 0) return;
        --budget;

        core::OutlineItem item;
        item.title = wideStringFrom([bookmark](void* buffer, unsigned long size) {
            return FPDFBookmark_GetTitle(bookmark, buffer, size);
        });

        // A bookmark points either at a destination or at a GoTo action, and PDFium says which by
        // answering null to the first: a file whose bookmarks are all actions would otherwise read
        // as an outline that navigates nowhere.
        FPDF_DEST dest = FPDFBookmark_GetDest(document, bookmark);
        if (dest == nullptr) {
            if (const FPDF_ACTION action = FPDFBookmark_GetAction(bookmark))
                dest = FPDFAction_GetDest(document, action);
        }
        item.destination = destinationFrom(document, dest);

        // ISO 32000-1 Table 153: a POSITIVE /Count asks for the item to appear expanded, a negative
        // one collapsed. It is what the FILE asks for at first display and never the pane's live
        // state (`core/doc/Outline.h`).
        item.openByDefault = FPDFBookmark_GetCount(bookmark) > 0;

        readOutlineLevel(document, bookmark, depth + 1, budget, item.children);
        into.push_back(std::move(item));
    }
}

core::Outline readOutline(FPDF_DOCUMENT document)
{
    requireEngineLock();
    core::Outline outline;
    std::size_t budget = kMaxOutlineNodes;
    readOutlineLevel(document, nullptr, 0, budget, outline.roots());
    return outline;
}

core::Destinations readDestinations(FPDF_DOCUMENT document)
{
    requireEngineLock();
    core::Destinations destinations;
    const int count = static_cast<int>(FPDF_CountNamedDests(document));
    for (int index = 0; index < count; ++index) {
        // `FPDF_GetNamedDest` is a two-call API with a DIFFERENT shape from the rest: the length is
        // in/out and is reported in BYTES, and a first call with a null buffer fills it in. It is
        // not `wideStringFrom`'s shape, which is why this one is written out.
        long length = 0;
        if (FPDF_GetNamedDest(document, index, nullptr, &length) == nullptr && length <= 0) continue;
        if (length <= 2) continue;

        std::vector<char> buffer(static_cast<std::size_t>(length));
        const FPDF_DEST dest = FPDF_GetNamedDest(document, index, buffer.data(), &length);
        if (length <= 2) continue;

        core::NamedDestination entry;
        entry.name = QString::fromUtf16(reinterpret_cast<const char16_t*>(buffer.data()),
                                        static_cast<qsizetype>((length / 2) - 1));
        // A dest the engine could not resolve still gets its row: `pageIndex` stays -1 and the
        // pane shows it as unresolvable rather than omitting it (D4-3).
        entry.destination = destinationFrom(document, dest);
        destinations.add(std::move(entry));
    }
    return destinations;
}

core::Metadata readMetadata(FPDF_DOCUMENT document)
{
    requireEngineLock();
    core::Metadata metadata;
    const auto field = [document](const char* key) {
        return wideStringFrom([document, key](void* buffer, unsigned long size) {
            return FPDF_GetMetaText(document, key, buffer, size);
        });
    };
    metadata.title = field("Title");
    metadata.author = field("Author");
    metadata.subject = field("Subject");
    metadata.keywords = field("Keywords");
    metadata.creator = field("Creator");
    metadata.producer = field("Producer");
    // RAW, as stored. A malformed date is shown as the file wrote it rather than invented or
    // dropped (D4-4, guide case A-28); `core::Metadata::parseDate` is what a surface calls when it
    // wants to format one.
    metadata.creationDate = field("CreationDate");
    metadata.modificationDate = field("ModDate");

    // The file HEADER's version, which no Info field carries. PDFium reports it as an integer --
    // 17 for %PDF-1.7 -- and a document whose header it could not read leaves this empty rather
    // than claiming a version.
    int version = 0;
    if (FPDF_GetFileVersion(document, &version) != 0 && version > 0) {
        metadata.pdfVersion =
            QStringLiteral("%1.%2").arg(version / 10).arg(version % 10);
    }

    // **NO XMP IS READ HERE, and that is D4-4 rather than an omission.** Reading a packet to
    // display it duplicates these fields for most documents and disagrees with them for some, and
    // which wins is a policy that belongs with the Stage 8 writer that has to keep both consistent.
    return metadata;
}

core::PdfRect rectFrom(float left, float bottom, float right, float top)
{
    // PDFium reports a box's four edges without promising an order, and a file may write them in
    // either. Normalized here rather than trusted: an inverted rectangle produces a negative size,
    // which multiplies through a scale into a negative pixel count -- and a negative pixel count
    // allocates nothing and reads as a blank page.
    const double x0 = std::min(static_cast<double>(left), static_cast<double>(right));
    const double x1 = std::max(static_cast<double>(left), static_cast<double>(right));
    const double y0 = std::min(static_cast<double>(bottom), static_cast<double>(top));
    const double y1 = std::max(static_cast<double>(bottom), static_cast<double>(top));
    return core::PdfRect{core::PdfPoint{x0, y0}, core::PdfSize{x1 - x0, y1 - y0}};
}

// WHERE A STROKED PATH'S INK CAN REACH, from its own geometry -- Stage 7 guide I-16. `FPDFPageObj_GetBounds` puts a
// stroked path's bound the FULL line width past the path, where the stroke draws half of it: `cropbox-margins.pdf`'s
// panel, stroked 2 pt wide, has a bound 2 pt past its path and ink 1 pt past it, so a white-margin crop (D7-15) and Fit
// Visible (D4-14), which share the content box, left a point more white than asked on every side. Here, in the path's
// own space and then through its matrix:
//   * every point of the path (a curve's control points too, whose hull holds the curve) widened by half the line
//     width in both axes -- which holds a round or bevel join, a butt or round cap, a dash and the line between two
//     points, since all of them lie within half the width of the path;
//   * at a MITER join, the miter's tip, whatever the angle -- the engine reports no miter limit, so the tip is counted
//     as though the limit never bevels it, which can only make the bound larger;
//   * at an open end with a PROJECTING SQUARE cap, the cap's two far corners.
// None of it is smaller than the ink. The engine's bound holds the ink too, save a miter's tip at a corner sharper than
// about 60 degrees (a tip stands half the width over the sine of half the angle out, past the engine's whole width);
// and a curve's control hull, which this reads, can be far wider than the curve, which the engine reads exactly. So the
// caller takes the two bounds' INTERSECTION, widened to hold the miter tips (`tips`) -- smaller than either where it
// can be, and never inside the ink. `std::nullopt` -- the engine's bound kept -- for an object that is not a stroked
// path of positive width, whose geometry the engine will not give, or with a reversal, whose tip has no place.
// **Bounds** (convention 19): a path inside a form XObject is the form's bound, the engine's; a clip is not read.
struct StrokeReach {
    core::PdfRect reach;
    std::optional<core::PdfRect> tips;   // the miter tips alone, through the matrix
};

std::optional<StrokeReach> strokedPathReach(FPDF_PAGEOBJECT object)
{
    if (FPDFPageObj_GetType(object) != FPDF_PAGEOBJ_PATH) return std::nullopt;
    int fillMode = 0;
    FPDF_BOOL stroked = 0;
    if (!FPDFPath_GetDrawMode(object, &fillMode, &stroked) || !stroked) return std::nullopt;
    float width = 0.0F;
    if (!FPDFPageObj_GetStrokeWidth(object, &width) || !(width > 0.0F)) return std::nullopt;
    FS_MATRIX matrix{};
    if (!FPDFPageObj_GetMatrix(object, &matrix)) return std::nullopt;
    const double half = static_cast<double>(width) / 2.0;
    const int join = FPDFPageObj_GetLineJoin(object);
    const int cap = FPDFPageObj_GetLineCap(object);

    struct Point {
        double x;
        double y;
        bool onPath = true;   // false for a curve's control point, which no join or cap is at
    };
    std::vector<Point> reach;
    std::vector<Point> tips;
    const auto widened = [&](Point p) {
        for (const double dx : {-half, half})
            for (const double dy : {-half, half}) reach.push_back(Point{p.x + dx, p.y + dy});
    };
    const auto unit = [](Point from, Point to) -> std::optional<Point> {
        const double dx = to.x - from.x;
        const double dy = to.y - from.y;
        const double length = std::hypot(dx, dy);
        if (!(length > 1e-9)) return std::nullopt;
        return Point{dx / length, dy / length};
    };

    // ONE SUBPATH AT A TIME: its points in order, and whether it is closed (a join at its start, no caps).
    bool refused = false;
    const auto subpath = [&](const std::vector<Point>& points, bool closed) {
        for (const Point p : points) widened(p);
        const std::size_t n = points.size();
        if (n < 2) return;
        // The direction INTO point i and OUT of it, past any point that repeats it.
        const auto into = [&](std::size_t i) -> std::optional<Point> {
            for (std::size_t step = 1; step < n; ++step) {
                if (!closed && step > i) return std::nullopt;
                const std::size_t from = (i + n - step) % n;
                if (const auto d = unit(points[from], points[i])) return d;
            }
            return std::nullopt;
        };
        const auto outOf = [&](std::size_t i) -> std::optional<Point> {
            for (std::size_t step = 1; step < n; ++step) {
                if (!closed && i + step >= n) return std::nullopt;
                const std::size_t to = (i + step) % n;
                if (const auto d = unit(points[i], points[to])) return d;
            }
            return std::nullopt;
        };
        if (join == FPDF_LINEJOIN_MITER) {
            for (std::size_t i = 0; i < n; ++i) {
                if (!points[i].onPath) continue;   // a control point: the curve passes it by, and joins nothing there
                const auto u = into(i);
                const auto v = outOf(i);
                if (!u || !v) continue;   // an open end: a cap, below
                // The miter's tip is on the OUTER bisector, `u - v`, at half the width over the sine of half the angle
                // between the two segments' directions away from the point.
                const double cosine = std::clamp(-(u->x * v->x + u->y * v->y), -1.0, 1.0);
                const double sineHalf = std::sqrt((1.0 - cosine) / 2.0);
                const auto bisector = unit(Point{0.0, 0.0}, Point{u->x - v->x, u->y - v->y});
                if (!bisector) continue;          // straight on: no corner, nothing past the widened point
                if (sineHalf < 1e-3) {            // a reversal: a tip a thousand widths out -- the engine's bound
                    refused = true;
                    return;
                }
                const double length = half / sineHalf;
                const Point tip{points[i].x + bisector->x * length, points[i].y + bisector->y * length};
                reach.push_back(tip);
                tips.push_back(tip);
            }
        }
        if (cap == FPDF_LINECAP_PROJECTING_SQUARE && !closed) {
            const auto capAt = [&](Point end, std::optional<Point> away) {
                if (!away) return;
                const Point across{-away->y, away->x};
                for (const double side : {-half, half})
                    reach.push_back(Point{end.x + away->x * half + across.x * side, end.y + away->y * half + across.y * side});
            };
            if (const auto d = outOf(0)) capAt(points.front(), Point{-d->x, -d->y});
            capAt(points.back(), into(n - 1));
        }
    };

    const int segments = FPDFPath_CountSegments(object);
    if (segments <= 0) return std::nullopt;
    std::vector<Point> points;
    bool closed = false;
    int curvePoint = 0;   // a curve is three segments: two control points, then the point it ends on
    for (int i = 0; i < segments && !refused; ++i) {
        FPDF_PATHSEGMENT segment = FPDFPath_GetPathSegment(object, i);
        float x = 0.0F;
        float y = 0.0F;
        if (segment == nullptr || !FPDFPathSegment_GetPoint(segment, &x, &y)) return std::nullopt;
        const int type = FPDFPathSegment_GetType(segment);
        if (type == FPDF_SEGMENT_UNKNOWN) return std::nullopt;
        if (type == FPDF_SEGMENT_MOVETO && !points.empty()) {
            subpath(points, closed);
            points.clear();
            closed = false;
        }
        bool onPath = true;
        if (type == FPDF_SEGMENT_BEZIERTO) {
            onPath = curvePoint == 2;
            curvePoint = (curvePoint + 1) % 3;
        } else {
            curvePoint = 0;
        }
        points.push_back(Point{x, y, onPath});
        if (FPDFPathSegment_GetClose(segment)) closed = true;
    }
    if (!refused && !points.empty()) subpath(points, closed);
    if (refused || reach.empty()) return std::nullopt;

    // THROUGH THE OBJECT'S MATRIX: a square about each point becomes a parallelogram, whose corners are these, so the
    // box of the transformed points holds the transformed pen as the box of the points held the pen.
    const auto boxOf = [&matrix](const std::vector<Point>& corners) -> std::optional<core::PdfRect> {
        double x0 = std::numeric_limits<double>::infinity();
        double y0 = x0;
        double x1 = -x0;
        double y1 = -x0;
        for (const Point p : corners) {
            const double x = matrix.a * p.x + matrix.c * p.y + matrix.e;
            const double y = matrix.b * p.x + matrix.d * p.y + matrix.f;
            x0 = std::min(x0, x);
            y0 = std::min(y0, y);
            x1 = std::max(x1, x);
            y1 = std::max(y1, y);
        }
        if (!std::isfinite(x0) || !std::isfinite(y0) || !std::isfinite(x1) || !std::isfinite(y1)) return std::nullopt;
        return core::PdfRect{core::PdfPoint{x0, y0}, core::PdfSize{x1 - x0, y1 - y0}};
    };
    const std::optional<core::PdfRect> all = boxOf(reach);
    if (!all) return std::nullopt;
    StrokeReach out{*all, std::nullopt};
    if (!tips.empty()) {
        out.tips = boxOf(tips);
        if (!out.tips) return std::nullopt;
    }
    return out;
}

} // namespace

struct PdfiumDocument::Engine {
    FPDF_DOCUMENT document = nullptr;

    // THE FORM-FILL ENVIRONMENT, AND IT IS HERE PURELY SO WIDGET APPEARANCES RASTERIZE (I-21).
    //
    // PDFium splits annotation drawing in two, and the split is invisible until a form page meets
    // a reference renderer. `FPDF_RenderPageBitmap` with `FPDF_ANNOT` draws every annotation
    // EXCEPT `/Subtype /Widget`; widgets are drawn only by `FPDF_FFLDraw`, which needs a handle
    // from `FPDFDOC_InitFormFillEnvironment`. `corpus/ordinary/annots-mixed.pdf` and
    // `corpus/ordinary/forms-acroform.pdf` are the two halves of that experiment and they were
    // sitting in the corpus the whole time: nine non-widget annotations with `/AP` all rendered,
    // eleven widget annotations with `/AP` rendered as an empty page, under the same flag.
    //
    // THIS IS NOT STAGE 9 ARRIVING EARLY. `Architecture-FileMap.md`'s `PdfiumFormFill` row is
    // about *live field appearances and widget states* -- focus, typing, validation, the
    // calculation cascade -- and none of that is here. What is here is the minimum that makes a
    // widget's ALREADY-COMPOSED `/AP` stream part of the page, which is what it is under ISO
    // 32000 and what every conforming viewer draws.
    //
    // `info` MUST OUTLIVE `form`: `FPDFDOC_InitFormFillEnvironment` keeps the pointer it is given
    // rather than copying the struct, so a stack temporary here would leave PDFium reading a dead
    // frame on the first widget it draws. It is a member for that reason and no other.
    FPDF_FORMFILLINFO info{};
    FPDF_FORMHANDLE  form = nullptr;

    // S6 T4 (D6-2): a RELOADED engine document reads these two through `access`, so they -- and this
    // struct, which `access.m_Param` points at -- must outlive `document`. Empty for the document
    // loaded at open, which reads `PdfiumDocument::bytes_` from memory.
    QByteArray base;
    QByteArray update;
    FPDF_FILEACCESS access{};

    // PDFium's read callback: `size` bytes at `position` of `base ⧺ update`, which may straddle the
    // two. 1 on success, 0 for a read past the end -- PDFium's contract.
    static int readBlock(void* param, unsigned long position, unsigned char* into, unsigned long size)
    {
        const auto* self = static_cast<const Engine*>(param);
        const auto baseSize = static_cast<std::uint64_t>(self->base.size());
        const auto total = baseSize + static_cast<std::uint64_t>(self->update.size());
        std::uint64_t at = position;
        std::uint64_t left = size;
        if (at > total || left > total - at) return 0;
        while (left > 0) {
            const bool inBase = at < baseSize;
            const char* from = inBase ? self->base.constData() + at : self->update.constData() + (at - baseSize);
            const std::uint64_t available = inBase ? baseSize - at : total - at;
            const std::uint64_t n = std::min(left, available);
            std::memcpy(into, from, static_cast<std::size_t>(n));
            into += n;
            at += n;
            left -= n;
        }
        return 1;
    }

    // Closes what this holds -- the form handle FIRST, and the order is not cosmetic: the environment
    // holds a reference to the document, and closing the document under it is a use-after-free that
    // shows up as a crash on close rather than as anything to do with forms. Under the engine lock.
    void closeLocked()
    {
        if (form != nullptr) {
            FPDFDOC_ExitFormFillEnvironment(form);
            form = nullptr;
        }
        if (document != nullptr) {
            FPDF_CloseDocument(document);
            document = nullptr;
        }
    }

    // The form-fill environment for widget appearances (I-21): version 2 and every callback null,
    // which makes it an appearance renderer and nothing interactive. Under the engine lock.
    void initFormLocked()
    {
        info = FPDF_FORMFILLINFO{};
        info.version = 2;
        form = FPDFDOC_InitFormFillEnvironment(document, &info);
    }
};

PdfiumDocument::PdfiumDocument() : engine_(std::make_unique<Engine>()) {}

PdfiumDocument::~PdfiumDocument()
{
    if (engine_ && engine_->document != nullptr) {
        const std::lock_guard<EngineMutex> guard(engineLock());
        engine_->closeLocked();
    }
}

void* PdfiumDocument::engineHandle() const noexcept
{
    adoptPendingLocked();
    if (refused_.load()) return nullptr;   // S7 T4: the last gate failed -- see `show`
    return engine_ ? static_cast<void*>(engine_->document) : nullptr;
}

// =============================================================================================
// THE GATE -- Stage 7 T4 (the header's `ShowGate` and `show`)
// =============================================================================================

void ShowGate::resolve(bool passed)
{
    {
        const std::lock_guard<std::mutex> guard(mutex_);
        if (passed_) return;
        passed_ = passed;
    }
    resolved_.notify_all();
}

bool ShowGate::wait() const
{
    std::unique_lock<std::mutex> lock(mutex_);
    resolved_.wait(lock, [this] { return passed_.has_value(); });
    return *passed_;
}

std::optional<bool> ShowGate::verdict() const
{
    const std::lock_guard<std::mutex> guard(mutex_);
    return passed_;
}

void PdfiumDocument::decideGatedLocked() const
{
    if (!gated_) return;
    const std::optional<bool> verdict = gated_->gate->verdict();
    if (!verdict) return;
    if (*verdict) {
        if (pending_) ++reloadStats_.coalesced;   // the revision queued before it is never drawn
        pending_ = std::move(gated_);
        pending_->gate.reset();
    } else {
        // DROPPED: the engine keeps what it draws, and nothing is queued for the refused revision.
        refused_.store(true);
        reloadStats_.pendingGeneration = pending_ ? pending_->generation : reloadStats_.shownGeneration;
    }
    gated_.reset();
}

void PdfiumDocument::awaitShown() const
{
    std::shared_ptr<ShowGate> gate;
    {
        const std::lock_guard<std::mutex> guard(pendingMutex_);
        if (gated_) gate = gated_->gate;
    }
    if (gate) gate->wait();
}

void PdfiumDocument::clearRefusal()
{
    const std::lock_guard<std::mutex> guard(pendingMutex_);
    decideGatedLocked();
    refused_.store(false);
}

// =============================================================================================
// THE RELOAD -- Stage 6 T4, D6-2 (the header's `show`)
// =============================================================================================

void PdfiumDocument::show(QByteArray base, QByteArray update, std::vector<int> from, std::shared_ptr<ShowGate> gate,
                          std::vector<std::optional<core::Page>> drawn)
{
    // S7 T5: no page from elsewhere is spelled empty too.
    if (std::none_of(drawn.begin(), drawn.end(), [](const std::optional<core::Page>& page) { return page.has_value(); }))
        drawn.clear();
    // THE IDENTITY IS SPELLED EMPTY, so a document no page command touched compares as it always did.
    bool identity = drawn.empty() && static_cast<int>(from.size()) == pages_.count();
    for (std::size_t i = 0; identity && i < from.size(); ++i) identity = from[i] == static_cast<int>(i);
    if (identity) from.clear();

    const std::lock_guard<std::mutex> guard(pendingMutex_);
    // S7 T4: a gate decided since the last show first -- its revision pending, or dropped -- and a new show ends a
    // refusal. One still undecided is superseded by this show (the backend waits for its verify before showing
    // again, so only a revision put back on the file's own bytes meets one).
    decideGatedLocked();
    gated_.reset();
    refused_.store(false);
    // Built here, on the caller's thread, so the swap under the engine lock only moves a pointer -- and only for
    // an order not already queued or drawn: an annotation edit after a move keeps the move's tree.
    std::shared_ptr<const core::PageTree> tree;
    const bool newOrder = from != (pending_ ? pending_->from : shownFrom_) || drawn != (pending_ ? pending_->drawn : shownDrawn_);
    if (!from.empty()) {
        if (!newOrder) tree = pending_ ? pending_->pages : drawn_;
        if (!tree) tree = std::make_shared<const core::PageTree>(pages_.reordered(from, drawn));
    }
    // A NEW ORDER MAKES EVERY CONTENT BOX'S KEY ANOTHER PAGE'S (S7 T3): forgotten now, before the next ask --
    // which comes from this thread, and computes from the reloaded document because the swap comes first.
    if (newOrder) {
        const std::lock_guard<std::mutex> boxes(contentBoxMutex_);
        contentBoxes_.clear();
    }
    // NO WORK FOR WHAT IS ALREADY DRAWN OR ALREADY QUEUED: the same buffer (by identity, which is what
    // sharing makes cheap to ask), the same update bytes and the same order.
    const auto same = [&](const QByteArray& otherBase, const QByteArray& otherUpdate, const std::vector<int>& otherFrom,
                          const std::vector<std::optional<core::Page>>& otherDrawn) {
        return otherBase.constData() == base.constData() && otherBase.size() == base.size()
               && otherUpdate == update && otherFrom == from && otherDrawn == drawn;
    };
    const bool drawnNow = shownBase_.isNull() ? same(bytes_, QByteArray(), shownFrom_, shownDrawn_)
                                              : same(shownBase_, shownUpdate_, shownFrom_, shownDrawn_);
    if (pending_ ? same(pending_->base, pending_->update, pending_->from, pending_->drawn) : drawnNow) return;
    if (gate) {
        // S7 T4: BEHIND ITS GATE. A revision already pending stays pending until the gate decides between them.
        Pending next;
        next.base = std::move(base);
        next.update = std::move(update);
        next.from = std::move(from);
        next.drawn = std::move(drawn);
        next.pages = std::move(tree);
        next.generation = ++nextGeneration_;
        next.gate = std::move(gate);
        reloadStats_.pendingGeneration = next.generation;
        gated_ = std::move(next);
        return;
    }
    if (pending_) {
        ++reloadStats_.coalesced;
        if (drawnNow) {
            // Back to what is drawn before the queued one was swapped in: the queue is simply emptied.
            pending_.reset();
            reloadStats_.pendingGeneration = ++nextGeneration_;
            reloadStats_.shownGeneration = reloadStats_.pendingGeneration;
            return;
        }
    }
    Pending next;
    next.base = std::move(base);
    next.update = std::move(update);
    next.from = std::move(from);
    next.drawn = std::move(drawn);
    next.pages = std::move(tree);
    next.generation = ++nextGeneration_;
    reloadStats_.pendingGeneration = next.generation;
    pending_ = std::move(next);
}

PdfiumDocument::ReloadStats PdfiumDocument::reloadStats() const
{
    const std::lock_guard<EngineMutex> engine(engineLock());
    const std::lock_guard<std::mutex> guard(pendingMutex_);
    ReloadStats stats = reloadStats_;
    stats.shownBase = shownBase_.isNull() ? static_cast<const void*>(bytes_.constData())
                                          : static_cast<const void*>(shownBase_.constData());
    return stats;
}

void PdfiumDocument::adoptPendingLocked() const
{
    // S7 T4: a gated revision's verdict first. Waited for HERE, under the engine lock, only by a caller that did not
    // `awaitShown()` before taking it; the verify takes no engine lock, so the wait always ends.
    std::shared_ptr<ShowGate> gate;
    {
        const std::lock_guard<std::mutex> guard(pendingMutex_);
        if (gated_) gate = gated_->gate;
    }
    if (gate) gate->wait();
    std::optional<Pending> next;
    {
        const std::lock_guard<std::mutex> guard(pendingMutex_);
        decideGatedLocked();
        if (!pending_) return;
        next.swap(pending_);
    }
    requireEngineLock();
    const auto began = std::chrono::steady_clock::now();

    auto fresh = std::make_unique<Engine>();
    fresh->base = next->base;
    fresh->update = next->update;
    const auto total = static_cast<std::uint64_t>(fresh->base.size()) + static_cast<std::uint64_t>(fresh->update.size());

    bool loaded = false;
    unsigned long error = 0;
    // `m_FileLen` is an `unsigned long` -- 32 bits on Windows -- so a composed file of 4 GiB or more
    // cannot be read through a callback at all; it is refused like any other load that fails.
    if (total <= std::numeric_limits<unsigned long>::max()) {
        fresh->access.m_FileLen = static_cast<unsigned long>(total);
        fresh->access.m_GetBlock = &Engine::readBlock;
        fresh->access.m_Param = fresh.get();
        // NO PASSWORD: an encrypted document has no sink and is never edited (D3-7), so nothing
        // shows it a revision. One that somehow did would fail here and keep its engine.
        fresh->document = FPDF_LoadCustomDocument(&fresh->access, nullptr);
        if (fresh->document == nullptr) {
            error = FPDF_GetLastError();
        } else {
            fresh->initFormLocked();
            loaded = true;
        }
    }

    const std::lock_guard<std::mutex> guard(pendingMutex_);
    if (!loaded) {
        ++reloadStats_.failures;
        RAWPAGE_LOG_WARNING(core::LogSubsystem::Render)
            << "reload: the engine refused revision" << QString::number(next->generation) << "of"
            << QFileInfo(path_).fileName() << "(" << QString::number(total) << "bytes, error"
            << QString::number(error) << ") -- it keeps drawing the revision it had";
        return;
    }
    if (engine_) engine_->closeLocked();
    engine_ = std::move(fresh);
    shownBase_ = std::move(next->base);
    shownUpdate_ = std::move(next->update);
    // THE TREE WITH THE DOCUMENT IT DESCRIBES (S7 T3), in the same swap under the same lock.
    shownFrom_ = std::move(next->from);
    shownDrawn_ = std::move(next->drawn);
    drawn_ = std::move(next->pages);
    ++reloadStats_.reloads;
    reloadStats_.lastLoad = std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - began);
    reloadStats_.lastThread = std::this_thread::get_id();
    reloadStats_.shownGeneration = next->generation;
}

void* PdfiumDocument::formHandle() const noexcept
{
    return engine_ ? static_cast<void*>(engine_->form) : nullptr;
}

int PdfiumDocument::openedIndexLocked(int index) const
{
    const std::lock_guard<std::mutex> guard(pendingMutex_);
    if (index >= 0 && index < static_cast<int>(shownDrawn_.size()) && shownDrawn_[static_cast<std::size_t>(index)]) return -1;
    if (shownFrom_.empty()) return index;
    return index >= 0 && index < static_cast<int>(shownFrom_.size()) ? shownFrom_[static_cast<std::size_t>(index)] : -1;
}

int PdfiumDocument::pageCount() const noexcept
{
    return pages_.count();
}

core::Result<bool> PdfiumDocument::hasTransparency(int pageIndex) const
{
    const std::lock_guard<EngineMutex> guard(engineLock());
    auto* document = static_cast<FPDF_DOCUMENT>(engineHandle());   // a queued revision first (D6-2)
    if (document == nullptr) return core::Error{core::ErrorCode::Unavailable, QLatin1String("error.render.documentClosed")};
    FPDF_PAGE page = drawnPagesLocked().at(pageIndex) == nullptr ? nullptr : FPDF_LoadPage(document, pageIndex);
    if (page == nullptr)
        return core::Error{core::ErrorCode::InvalidArgument, QLatin1String("error.render.noSuchPage"), QString::number(pageIndex)};
    const bool transparent = FPDFPage_HasTransparency(page) != 0;
    FPDF_ClosePage(page);
    return transparent;
}

core::Result<int> PdfiumDocument::fileVersion() const
{
    const std::lock_guard<EngineMutex> guard(engineLock());
    auto* document = static_cast<FPDF_DOCUMENT>(engineHandle());
    if (document == nullptr) return core::Error{core::ErrorCode::Unavailable, QLatin1String("error.render.documentClosed")};
    int version = 0;
    if (FPDF_GetFileVersion(document, &version) == 0)
        return core::Error{core::ErrorCode::NotFound, QLatin1String("error.render.noFileVersion")};
    return version;
}

core::Result<core::EnginePixels> PdfiumDocument::imagePixels(const std::string& onePagePdf)
{
    const core::Error notDecoded{core::ErrorCode::ParseFailure, QLatin1String("error.render.imageNotDecoded"), QString()};
    if (core::Status ready = ensure(); !ready) return ready.error();
    const std::lock_guard<EngineMutex> guard(engineLock());
    FPDF_DOCUMENT document = FPDF_LoadMemDocument64(onePagePdf.data(), onePagePdf.size(), nullptr);
    if (document == nullptr) return notDecoded;
    core::Result<core::EnginePixels> out = notDecoded;
    if (FPDF_PAGE page = FPDF_LoadPage(document, 0); page != nullptr) {
        const int count = FPDFPage_CountObjects(page);
        for (int i = 0; i < count; ++i) {
            FPDF_PAGEOBJECT object = FPDFPage_GetObject(page, i);
            if (object == nullptr || FPDFPageObj_GetType(object) != FPDF_PAGEOBJ_IMAGE) continue;
            FPDF_BITMAP bitmap = FPDFImageObj_GetBitmap(object);
            if (bitmap == nullptr) break;
            const int width = FPDFBitmap_GetWidth(bitmap);
            const int height = FPDFBitmap_GetHeight(bitmap);
            const int stride = FPDFBitmap_GetStride(bitmap);
            const int format = FPDFBitmap_GetFormat(bitmap);
            const auto* buffer = static_cast<const unsigned char*>(FPDFBitmap_GetBuffer(bitmap));
            const int step = format == FPDFBitmap_Gray ? 1 : format == FPDFBitmap_BGR ? 3 : format == FPDFBitmap_BGRx || format == FPDFBitmap_BGRA ? 4 : 0;
            if (buffer != nullptr && step > 0 && width > 0 && height > 0) {
                core::EnginePixels pixels;
                pixels.width = width;
                pixels.height = height;
                pixels.grey.reserve(static_cast<std::size_t>(width) * static_cast<std::size_t>(height));
                for (int y = 0; y < height; ++y) {
                    const unsigned char* row = buffer + static_cast<std::ptrdiff_t>(y) * stride;
                    for (int x = 0; x < width; ++x) {
                        const unsigned char* p = row + static_cast<std::ptrdiff_t>(x) * step;
                        pixels.grey.push_back(step == 1 ? p[0] : static_cast<unsigned char>((p[0] * 29u + p[1] * 150u + p[2] * 77u + 128u) >> 8));
                    }
                }
                // S8 T12 (D8-23): THE COLOUR AS DRAWN. `GetBitmap` answers a one-component image -- a Separation's tint -- as
                // grey samples, its colour space not applied (measured on `images-every-kind.pdf`'s spot colour: grey);
                // the RENDERED bitmap is the image converted as the page draws it, onto transparency, here put on white.
                // Kept only where it is the image's own size, as `onePagePdf` draws it.
                if (FPDF_BITMAP drawn = FPDFImageObj_GetRenderedBitmap(document, page, object); drawn != nullptr) {
                    const int dw = FPDFBitmap_GetWidth(drawn);
                    const int dh = FPDFBitmap_GetHeight(drawn);
                    const int dstride = FPDFBitmap_GetStride(drawn);
                    const int dformat = FPDFBitmap_GetFormat(drawn);
                    const auto* dbuffer = static_cast<const unsigned char*>(FPDFBitmap_GetBuffer(drawn));
                    const int dstep = dformat == FPDFBitmap_BGR ? 3 : dformat == FPDFBitmap_BGRx || dformat == FPDFBitmap_BGRA ? 4 : 0;
                    if (dbuffer != nullptr && dstep > 0 && dw == width && dh == height) {
                        pixels.rgb.reserve(static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 3);
                        for (int y = 0; y < height; ++y) {
                            const unsigned char* row = dbuffer + static_cast<std::ptrdiff_t>(y) * dstride;
                            for (int x = 0; x < width; ++x) {
                                const unsigned char* p = row + static_cast<std::ptrdiff_t>(x) * dstep;
                                const unsigned alpha = dformat == FPDFBitmap_BGRA ? p[3] : 255u;
                                for (const int c : {2, 1, 0})
                                    pixels.rgb.push_back(static_cast<unsigned char>((p[c] * alpha + 255u * (255u - alpha) + 127u) / 255u));
                            }
                        }
                    }
                    FPDFBitmap_Destroy(drawn);
                }
                out = std::move(pixels);
            }
            FPDFBitmap_Destroy(bitmap);
            break;
        }
        FPDF_ClosePage(page);
    }
    FPDF_CloseDocument(document);
    return out;
}

namespace {

// Stage 8 T16 (D8-27): every text object of `page` taken out -- those inside a form XObject too, at any depth -- so what
// is drawn after holds no glyph. A clipping path a text object added goes with it. The objects removed are destroyed
// here; the page is the engine's parse of the bytes, never written back. Called under the engine lock. Answers how many.
int removeTextObjects(FPDF_PAGEOBJECT form)
{
    int removed = 0;
    for (int k = FPDFFormObj_CountObjects(form) - 1; k >= 0; --k) {
        FPDF_PAGEOBJECT object = FPDFFormObj_GetObject(form, static_cast<unsigned long>(k));
        if (object == nullptr) continue;
        const int type = FPDFPageObj_GetType(object);
        if (type == FPDF_PAGEOBJ_FORM) {
            removed += removeTextObjects(object);
        } else if (type == FPDF_PAGEOBJ_TEXT && FPDFFormObj_RemoveObject(form, object)) {
            FPDFPageObj_Destroy(object);
            ++removed;
        }
    }
    return removed;
}

int removeTextObjects(FPDF_PAGE page)
{
    int removed = 0;
    for (int k = FPDFPage_CountObjects(page) - 1; k >= 0; --k) {
        FPDF_PAGEOBJECT object = FPDFPage_GetObject(page, k);
        if (object == nullptr) continue;
        const int type = FPDFPageObj_GetType(object);
        if (type == FPDF_PAGEOBJ_FORM) {
            removed += removeTextObjects(object);
        } else if (type == FPDF_PAGEOBJ_TEXT && FPDFPage_RemoveObject(page, object)) {
            FPDFPageObj_Destroy(object);
            ++removed;
        }
    }
    return removed;
}

} // namespace

core::Result<core::EnginePage> PdfiumDocument::pagePicture(const std::string& pdf, int pageIndex, int dpi,
                                                          const std::function<bool()>& stop)
{
    return drawPage(pdf, pageIndex, dpi, stop, false);
}

core::Result<core::EnginePage> PdfiumDocument::pageBackdrop(const std::string& pdf, int pageIndex, int dpi,
                                                           const std::function<bool()>& stop)
{
    return drawPage(pdf, pageIndex, dpi, stop, true);
}

core::Result<core::EnginePage> PdfiumDocument::drawPage(const std::string& pdf, int pageIndex, int dpi,
                                                       const std::function<bool()>& stop, bool backdrop)
{
    const core::Error failed{core::ErrorCode::ParseFailure, QLatin1String("error.render.failed"), QString::number(pageIndex)};
    if (core::Status ready = ensure(); !ready) return ready.error();
    if (dpi <= 0) return failed;
    FPDF_DOCUMENT document = nullptr;
    {
        const std::lock_guard<EngineMutex> guard(engineLock());
        document = FPDF_LoadMemDocument64(pdf.data(), pdf.size(), nullptr);
    }
    if (document == nullptr) return failed;
    struct Closer {
        FPDF_DOCUMENT document;
        ~Closer()
        {
            const std::lock_guard<EngineMutex> guard(engineLock());
            FPDF_CloseDocument(document);
        }
    } closer{document};

    core::EnginePage out;
    int quarters = 0;
    FS_RECTF box{};
    {
        const std::lock_guard<EngineMutex> guard(engineLock());
        FPDF_PAGE page = FPDF_LoadPage(document, pageIndex);
        if (page == nullptr) return failed;
        const bool bounded = FPDF_GetPageBoundingBox(page, &box) != 0;
        quarters = std::max(0, FPDFPage_GetRotation(page)) % 4;
        core::text::PageTextModel text(pageIndex);
        const bool read = !backdrop && PdfiumTextExtractor::readPage(page, text);
        FPDF_ClosePage(page);
        if (!bounded) return failed;
        if (read) out.text = std::move(text);
    }
    const double width = static_cast<double>(box.right) - box.left;
    const double height = static_cast<double>(box.top) - box.bottom;
    if (!(width > 0.0) || !(height > 0.0)) return failed;
    // A backdrop is the page AS SHOWN: a quarter turn either way swaps its sides.
    const bool turned = backdrop && quarters % 2 == 1;
    const int columns = std::max(1, static_cast<int>(std::ceil((turned ? height : width) * dpi / 72.0)));
    const int rows = std::max(1, static_cast<int>(std::ceil((turned ? width : height) * dpi / 72.0)));
    if (static_cast<long long>(columns) * rows > 100'000'000LL)
        return core::Error{core::ErrorCode::InvalidArgument, QLatin1String("error.render.tooLarge"), QString::number(pageIndex)};
    out.width = columns;
    out.height = rows;
    out.box = core::PdfRect{core::PdfPoint{static_cast<double>(box.left), static_cast<double>(box.bottom)}, core::PdfSize{width, height}};
    out.rgb.resize(static_cast<std::size_t>(columns) * static_cast<std::size_t>(rows) * 3u);
    // D8-20's band: a million pixels, never less than a row.
    const int bandRows = std::max(1, (1 << 20) / columns);
    std::vector<unsigned char> band(static_cast<std::size_t>(columns) * static_cast<std::size_t>(bandRows) * 4u);
    // `rotate` is added to the page's own turn: this cancels it -- for a backdrop, shown as a reader sees it, nothing.
    const int undo = backdrop ? 0 : (4 - quarters) % 4;
    for (int top = 0; top < rows; top += bandRows) {
        if (stop && stop()) return core::Error{core::ErrorCode::Cancelled, QLatin1String("error.rewrite.cancelled"), QString()};
        const int count = std::min(bandRows, rows - top);
        {
            const std::lock_guard<EngineMutex> guard(engineLock());
            FPDF_PAGE page = FPDF_LoadPage(document, pageIndex);
            if (page == nullptr) return failed;
            if (backdrop) (void)removeTextObjects(page);
            FPDF_BITMAP bitmap = FPDFBitmap_CreateEx(columns, count, FPDFBitmap_BGRx, band.data(), columns * 4);
            if (bitmap == nullptr) {
                FPDF_ClosePage(page);
                return failed;
            }
            FPDFBitmap_FillRect(bitmap, 0, 0, columns, count, 0xFFFFFFFF);
            FPDF_RenderPageBitmap(bitmap, page, 0, -top, columns, rows, undo, FPDF_PRINTING);
            FPDFBitmap_Destroy(bitmap);
            FPDF_ClosePage(page);
        }
        for (int y = 0; y < count; ++y) {
            const unsigned char* from = band.data() + static_cast<std::size_t>(y) * static_cast<std::size_t>(columns) * 4u;
            unsigned char* to = out.rgb.data() + (static_cast<std::size_t>(top + y) * static_cast<std::size_t>(columns)) * 3u;
            for (int x = 0; x < columns; ++x) {
                to[0] = from[2];
                to[1] = from[1];
                to[2] = from[0];
                to += 3;
                from += 4;
            }
        }
    }
    return out;
}

core::Result<int> PdfiumDocument::signatureValues() const
{
    const std::lock_guard<EngineMutex> guard(engineLock());
    auto* document = static_cast<FPDF_DOCUMENT>(engineHandle());
    if (document == nullptr) return core::Error{core::ErrorCode::Unavailable, QLatin1String("error.render.documentClosed")};
    const int listed = FPDF_GetSignatureCount(document);
    int holding = 0;
    for (int i = 0; i < listed; ++i) {
        FPDF_SIGNATURE signature = FPDF_GetSignatureObject(document, i);
        if (signature != nullptr && FPDFSignatureObj_GetContents(signature, nullptr, 0) > 0) ++holding;
    }
    return holding;
}

core::Result<core::PdfRect> PdfiumDocument::contentBox(int pageIndex) const
{
    // THE PAGE IS CHECKED AGAINST THE ENGINE'S TREE, under the lock, below (S7 T3): a page command changes the
    // count, and a cached box exists only for a page that was in range when it was computed.

    // THE CACHE IS CONSULTED AND WRITTEN UNDER ITS OWN LOCK, and the engine is called with that
    // lock RELEASED. Holding both across `FPDF_LoadPage` would put the map's mutex inside the
    // process-wide engine lock, and every other caller of the map would then wait behind whatever
    // PDFium is doing on the render thread. The cost is that two threads asking about the same
    // uncached page may both compute it; the answer is identical, so the loser merely writes what
    // the winner wrote.
    {
        const std::lock_guard<std::mutex> guard(contentBoxMutex_);
        const auto found = contentBoxes_.find(pageIndex);
        if (found != contentBoxes_.end()) {
            if (!found->second.has_value()) {
                return core::Error{core::ErrorCode::NotFound,
                                   QLatin1String("error.render.pageHasNoContent"),
                                   QString::number(pageIndex)};
            }
            return *found->second;
        }
    }

    std::optional<core::PdfRect> computed;
    core::PdfRect crop;
    {
        const std::lock_guard<EngineMutex> guard(engineLock());
        auto* document = static_cast<FPDF_DOCUMENT>(engineHandle());   // a queued revision first (D6-2)
        if (document == nullptr) {
            return core::Error{core::ErrorCode::Unavailable,
                               QLatin1String("error.render.documentClosed")};
        }
        const core::Page* page = drawnPagesLocked().at(pageIndex);
        if (page == nullptr) {
            return core::Error{core::ErrorCode::InvalidArgument,
                               QLatin1String("error.render.noSuchPage"),
                               QString::number(pageIndex)};
        }
        crop = page->cropBox();

        FPDF_PAGE loaded = FPDF_LoadPage(document, pageIndex);
        if (loaded == nullptr) {
            // A page that will not load is the same state the page tree already records as a
            // zero-sized entry. It is not a content box of zero -- it is an absence, and the fit
            // falls back exactly as it does for an empty page.
            return core::Error{core::ErrorCode::NotFound,
                               QLatin1String("error.render.pageHasNoContent"),
                               QString::number(pageIndex)};
        }

        // THE UNION OF THE OBJECTS' BOUNDS. `FPDFPageObj_GetBounds` is the axis-aligned bound of
        // one object AFTER its own matrix, which is what a fit wants: the tighter quadpoint form
        // (`FPDFPageObj_GetRotatedBounds`) answers only for text and images, so a page with a
        // rotated path would silently lose it.
        //
        // An object whose bounds the engine declines to report is SKIPPED rather than treated as a
        // zero rectangle at the origin -- a single such object would otherwise drag the content box
        // down to the page's bottom-left corner and make Fit Visible fit the whole sheet plus the
        // margin nobody asked about.
        const int objects = FPDFPage_CountObjects(loaded);
        for (int i = 0; i < objects; ++i) {
            FPDF_PAGEOBJECT object = FPDFPage_GetObject(loaded, i);
            if (object == nullptr) continue;

            float left = 0.0F;
            float bottom = 0.0F;
            float right = 0.0F;
            float top = 0.0F;
            if (!FPDFPageObj_GetBounds(object, &left, &bottom, &right, &top)) continue;

            core::PdfRect bounds = rectFrom(left, bottom, right, top);
            // A STROKED PATH is read from its own geometry too (Stage 7 guide I-16): the engine's bound reaches the whole
            // line width past it where the stroke draws half, and stops short of a sharp miter's tip. Both hold the
            // rest of the ink, so the smaller of them, widened to its miter tips.
            if (const std::optional<StrokeReach> stroke = strokedPathReach(object)) {
                const core::PdfRect both = core::intersect(bounds, stroke->reach);
                core::PdfRect tighter = (both.size.width > 0.0 && both.size.height > 0.0) ? both : stroke->reach;
                if (stroke->tips) {
                    const double x0 = std::min(tighter.left(), stroke->tips->left());
                    const double y0 = std::min(tighter.bottom(), stroke->tips->bottom());
                    const double x1 = std::max(tighter.right(), stroke->tips->right());
                    const double y1 = std::max(tighter.top(), stroke->tips->top());
                    tighter = core::PdfRect{core::PdfPoint{x0, y0}, core::PdfSize{x1 - x0, y1 - y0}};
                }
                bounds = tighter;
            }
            if (!computed.has_value()) {
                computed = bounds;
                continue;
            }
            const double x0 = std::min(computed->left(), bounds.left());
            const double y0 = std::min(computed->bottom(), bounds.bottom());
            const double x1 = std::max(computed->right(), bounds.right());
            const double y1 = std::max(computed->top(), bounds.top());
            computed = core::PdfRect{core::PdfPoint{x0, y0}, core::PdfSize{x1 - x0, y1 - y0}};
        }

        FPDF_ClosePage(loaded);
    }

    // **INTERSECTED WITH THE CROPBOX, for `core::Page`'s own rule.** Ink outside the crop is not
    // drawn, and a content box that included it would make Fit Visible zoom out to show something
    // the reader cannot see -- which is worse than the CropBox fit it replaces.
    // `corpus/ordinary/cropbox-margins.pdf` has its ink well inside, so this clause is exercised by
    // files that bleed rather than by the case that proves the feature.
    if (computed.has_value()) {
        const core::PdfRect clipped = core::intersect(*computed, crop);
        computed = (clipped.size.width > 0.0 && clipped.size.height > 0.0)
                       ? std::optional<core::PdfRect>{clipped}
                       : std::nullopt;
    }

    {
        const std::lock_guard<std::mutex> guard(contentBoxMutex_);
        contentBoxes_[pageIndex] = computed;
    }

    if (!computed.has_value()) {
        return core::Error{core::ErrorCode::NotFound,
                           QLatin1String("error.render.pageHasNoContent"),
                           QString::number(pageIndex)};
    }
    return *computed;
}

core::Result<core::RasterImage> PdfiumDocument::embeddedThumbnail(int pageIndex) const
{
    const std::lock_guard<EngineMutex> guard(engineLock());
    auto* document = static_cast<FPDF_DOCUMENT>(engineHandle());
    if (document == nullptr) return core::Error{core::ErrorCode::Unavailable, QLatin1String("error.render.documentClosed")};
    if (drawnPagesLocked().at(pageIndex) == nullptr)
        return core::Error{core::ErrorCode::InvalidArgument, QLatin1String("error.render.noSuchPage"), QString::number(pageIndex)};
    FPDF_PAGE page = FPDF_LoadPage(document, pageIndex);
    if (page == nullptr)
        return core::Error{core::ErrorCode::NotFound, QLatin1String("error.render.noThumbnail"), QString::number(pageIndex)};
    FPDF_BITMAP bitmap = FPDFPage_GetThumbnailAsBitmap(page);
    if (bitmap == nullptr) {
        FPDF_ClosePage(page);
        return core::Error{core::ErrorCode::NotFound, QLatin1String("error.render.noThumbnail"), QString::number(pageIndex)};
    }
    // Whatever format the engine decoded it into -- grey, BGR, BGRx, BGRA -- as four bytes a pixel.
    core::RasterImage image;
    image.width = FPDFBitmap_GetWidth(bitmap);
    image.height = FPDFBitmap_GetHeight(bitmap);
    image.bytesPerLine = image.width * 4;
    image.format = core::PixelFormat::Bgrx8888;
    image.pixels = QByteArray(static_cast<qsizetype>(image.bytesPerLine) * image.height, '\0');
    const int format = FPDFBitmap_GetFormat(bitmap);
    const int stride = FPDFBitmap_GetStride(bitmap);
    const auto* source = static_cast<const unsigned char*>(FPDFBitmap_GetBuffer(bitmap));
    const int bytes = format == FPDFBitmap_Gray ? 1 : (format == FPDFBitmap_BGR ? 3 : 4);
    for (int y = 0; y < image.height && source != nullptr; ++y) {
        const unsigned char* row = source + static_cast<std::ptrdiff_t>(y) * stride;
        auto* out = reinterpret_cast<unsigned char*>(image.pixels.data()) + static_cast<std::ptrdiff_t>(y) * image.bytesPerLine;
        for (int x = 0; x < image.width; ++x) {
            const unsigned char* at = row + static_cast<std::ptrdiff_t>(x) * bytes;
            out[x * 4 + 0] = at[0];
            out[x * 4 + 1] = bytes == 1 ? at[0] : at[1];
            out[x * 4 + 2] = bytes == 1 ? at[0] : at[2];
            out[x * 4 + 3] = 0xff;
        }
    }
    FPDFBitmap_Destroy(bitmap);
    FPDF_ClosePage(page);
    return image;
}

// =============================================================================================
// A PAGE'S PATHS -- Stage 6 T12, D6-14 (the header's declaration says what is read)
// =============================================================================================

namespace {

// `m` after `inner`: a point through `inner` first, then `m` -- a form's object's matrix inside its form's.
FS_MATRIX compose(const FS_MATRIX& m, const FS_MATRIX& inner)
{
    return FS_MATRIX{m.a * inner.a + m.c * inner.b, m.b * inner.a + m.d * inner.b,
                     m.a * inner.c + m.c * inner.d, m.b * inner.c + m.d * inner.d,
                     m.a * inner.e + m.c * inner.f + m.e, m.b * inner.e + m.d * inner.f + m.f};
}

core::PdfPoint through(const FS_MATRIX& m, double x, double y)
{
    return core::PdfPoint{m.a * x + m.c * y + m.e, m.b * x + m.d * y + m.f};
}

// What one walk of a page collects, and where it stops.
struct PathWalk {
    std::vector<core::PathSegment> segments;
    std::vector<core::PdfPoint> anchors;
    std::size_t counted = 0;
    bool over = false;

    void add(core::PdfPoint a, core::PdfPoint b, bool curve)
    {
        if (over) return;
        if (++counted > core::PageGeometry::kMaxSegments) {
            over = true;
            return;
        }
        segments.push_back(core::PathSegment{a, b, curve});
    }
};

constexpr int kCurvePieces = 8;
constexpr int kMaxFormDepth = 8;

void walkPath(FPDF_PAGEOBJECT object, const FS_MATRIX& m, PathWalk& walk)
{
    int fill = 0;
    FPDF_BOOL stroke = 0;
    if (FPDFPath_GetDrawMode(object, &fill, &stroke) && fill == FPDF_FILLMODE_NONE && !stroke) return;
    const int count = FPDFPath_CountSegments(object);
    core::PdfPoint current{0.0, 0.0}, start{0.0, 0.0};
    bool started = false;
    for (int i = 0; i < count && !walk.over; ++i) {
        FPDF_PATHSEGMENT segment = FPDFPath_GetPathSegment(object, i);
        float x = 0.0F, y = 0.0F;
        if (segment == nullptr || !FPDFPathSegment_GetPoint(segment, &x, &y)) continue;
        const core::PdfPoint p = through(m, x, y);
        const int type = FPDFPathSegment_GetType(segment);
        if (type == FPDF_SEGMENT_MOVETO) {
            current = start = p;
            started = true;
        } else if (type == FPDF_SEGMENT_LINETO && started) {
            walk.add(current, p, false);
            current = p;
        } else if (type == FPDF_SEGMENT_BEZIERTO && started && i + 2 < count) {
            // A curve is three segments in PDFium: two control points and its end.
            FPDF_PATHSEGMENT second = FPDFPath_GetPathSegment(object, i + 1);
            FPDF_PATHSEGMENT third = FPDFPath_GetPathSegment(object, i + 2);
            float x2 = 0.0F, y2 = 0.0F, x3 = 0.0F, y3 = 0.0F;
            if (second == nullptr || third == nullptr || !FPDFPathSegment_GetPoint(second, &x2, &y2)
                || !FPDFPathSegment_GetPoint(third, &x3, &y3)) {
                i += 2;
                continue;
            }
            const core::PdfPoint c1 = p, c2 = through(m, x2, y2), end = through(m, x3, y3);
            walk.anchors.push_back(current);
            walk.anchors.push_back(end);
            core::PdfPoint from = current;
            for (int k = 1; k <= kCurvePieces; ++k) {
                const double t = static_cast<double>(k) / kCurvePieces, u = 1.0 - t;
                const core::PdfPoint to{u * u * u * current.x + 3 * u * u * t * c1.x + 3 * u * t * t * c2.x + t * t * t * end.x,
                                        u * u * u * current.y + 3 * u * u * t * c1.y + 3 * u * t * t * c2.y + t * t * t * end.y};
                walk.add(from, to, true);
                from = to;
            }
            current = end;
            segment = third;
            i += 2;
        } else {
            continue;
        }
        if (FPDFPathSegment_GetClose(segment) && started) {
            if (current.x != start.x || current.y != start.y) walk.add(current, start, false);
            current = start;
        }
    }
}

void walkObjects(FPDF_PAGEOBJECT form, int count, const std::function<FPDF_PAGEOBJECT(int)>& at, const FS_MATRIX& outer,
                 int depth, PathWalk& walk)
{
    (void)form;
    for (int i = 0; i < count && !walk.over; ++i) {
        FPDF_PAGEOBJECT object = at(i);
        if (object == nullptr) continue;
        FS_MATRIX own{1, 0, 0, 1, 0, 0};
        if (!FPDFPageObj_GetMatrix(object, &own)) continue;
        const FS_MATRIX m = compose(outer, own);
        const int type = FPDFPageObj_GetType(object);
        if (type == FPDF_PAGEOBJ_PATH) {
            walkPath(object, m, walk);
        } else if (type == FPDF_PAGEOBJ_FORM && depth < kMaxFormDepth) {
            const int children = FPDFFormObj_CountObjects(object);
            walkObjects(object, children,
                        [object](int k) { return FPDFFormObj_GetObject(object, static_cast<unsigned long>(k)); }, m,
                        depth + 1, walk);
        }
    }
}

} // namespace

core::Status PdfiumDocument::pageGeometry(int pageIndex, core::PageGeometry& into) const
{
    PathWalk walk;
    {
        const std::lock_guard<EngineMutex> guard(engineLock());
        auto* document = static_cast<FPDF_DOCUMENT>(engineHandle());   // a queued revision first (D6-2)
        if (document == nullptr)
            return core::Error{core::ErrorCode::Unavailable, QLatin1String("error.render.documentClosed")};
        // S7 T3: against the ENGINE's tree, after the swap -- a page command changes which pages there are.
        if (drawnPagesLocked().at(pageIndex) == nullptr) {
            return core::Error{core::ErrorCode::InvalidArgument, QLatin1String("error.render.noSuchPage"),
                               QString::number(pageIndex)};
        }
        FPDF_PAGE page = FPDF_LoadPage(document, pageIndex);
        if (page == nullptr) {
            return core::Error{core::ErrorCode::ParseFailure, QLatin1String("error.measure.pathsUnreadable"),
                               QString::number(pageIndex)};
        }
        const FS_MATRIX identity{1, 0, 0, 1, 0, 0};
        walkObjects(nullptr, FPDFPage_CountObjects(page), [page](int k) { return FPDFPage_GetObject(page, k); },
                    identity, 0, walk);
        FPDF_ClosePage(page);
    }
    if (walk.over) {
        RAWPAGE_LOG_INFO(core::LogSubsystem::Render)
            << "page geometry: page" << pageIndex << "holds more than"
            << static_cast<qint64>(core::PageGeometry::kMaxSegments) << "path segments -- no object snaps on it";
        into = core::PageGeometry::tooManySegments(pageIndex, walk.counted);
        return {};
    }
    into = core::PageGeometry(pageIndex, std::move(walk.segments), std::move(walk.anchors));
    return {};
}

// =============================================================================================
// THE STRUCTURE TREE ON THE ENGINE -- Stage 7 T11 (D7-10) and T18 (D7-48): the text of the tree's headings, where each
// marked-content sequence draws, and PDFium's own reading of a page's tree (the suite's oracle)
// =============================================================================================

namespace {

constexpr int kMaxStructureDepth = 64;
constexpr int kMaxStructureElements = 20000;

QString utf16le(const std::vector<unsigned short>& buffer)
{
    std::size_t length = 0;
    while (length < buffer.size() && buffer[length] != 0) ++length;
    return QString::fromUtf16(reinterpret_cast<const char16_t*>(buffer.data()), static_cast<qsizetype>(length));
}

// One of PDFium's structure-element string getters, read whole.
template <typename Getter>
QString structureString(FPDF_STRUCTELEMENT element, Getter getter)
{
    const unsigned long bytes = getter(element, nullptr, 0);
    if (bytes == 0) return QString();
    std::vector<unsigned short> buffer(bytes / 2 + 1, 0);
    getter(element, buffer.data(), bytes);
    return utf16le(buffer);
}

void readStructure(FPDF_STRUCTELEMENT element, int depth, int& budget, std::vector<PdfiumDocument::StructureNode>& into)
{
    if (element == nullptr || depth > kMaxStructureDepth || budget-- <= 0) return;
    PdfiumDocument::StructureNode node;
    node.type = structureString(element, FPDF_StructElement_GetType);
    node.title = structureString(element, FPDF_StructElement_GetTitle);
    node.language = structureString(element, FPDF_StructElement_GetLang);
    const int own = FPDF_StructElement_GetMarkedContentIdCount(element);
    for (int i = 0; i < own; ++i) node.mcids.push_back(FPDF_StructElement_GetMarkedContentIdAtIndex(element, i));
    const int children = FPDF_StructElement_CountChildren(element);
    for (int i = 0; i < children; ++i) {
        const int mcid = FPDF_StructElement_GetChildMarkedContentID(element, i);
        if (mcid >= 0 && std::find(node.mcids.begin(), node.mcids.end(), mcid) == node.mcids.end()) node.mcids.push_back(mcid);
        readStructure(FPDF_StructElement_GetChildAtIndex(element, i), depth + 1, budget, node.children);
    }
    into.push_back(std::move(node));
}

} // namespace

core::Status PdfiumDocument::structureHeadings(int pageIndex, const std::vector<core::TagHeading>& headings,
                                              std::vector<core::HeadingLine>& into) const
{
    if (headings.empty()) return {};
    std::vector<core::HeadingLine> found(headings.size());
    {
        const std::lock_guard<EngineMutex> guard(engineLock());
        auto* document = static_cast<FPDF_DOCUMENT>(engineHandle());
        if (document == nullptr) return core::Error{core::ErrorCode::Unavailable, QLatin1String("error.render.documentClosed")};
        if (drawnPagesLocked().at(pageIndex) == nullptr)
            return core::Error{core::ErrorCode::InvalidArgument, QLatin1String("error.render.noSuchPage"), QString::number(pageIndex)};
        FPDF_PAGE page = FPDF_LoadPage(document, pageIndex);
        if (page == nullptr)
            return core::Error{core::ErrorCode::ParseFailure, QLatin1String("error.render.noSuchPage"), QString::number(pageIndex)};
        // THE TEXT EACH HEADING'S MARKED CONTENT DRAWS: every text object carrying one of its ids, in content order.
        FPDF_TEXTPAGE text = FPDFText_LoadPage(page);
        std::map<int, std::size_t> owner;
        for (std::size_t h = 0; h < headings.size(); ++h) {
            for (const int mcid : headings[h].mcids) owner.emplace(mcid, h);
        }
        std::vector<bool> placed(headings.size(), false);
        const int objects = FPDFPage_CountObjects(page);
        for (int k = 0; k < objects; ++k) {
            FPDF_PAGEOBJECT object = FPDFPage_GetObject(page, k);
            if (object == nullptr || FPDFPageObj_GetType(object) != FPDF_PAGEOBJ_TEXT) continue;
            const auto at = owner.find(FPDFPageObj_GetMarkedContentID(object));
            if (at == owner.end()) continue;
            const unsigned long bytes = FPDFTextObj_GetText(object, text, nullptr, 0);
            std::vector<unsigned short> buffer(bytes / 2 + 1, 0);
            if (bytes > 0) FPDFTextObj_GetText(object, text, buffer.data(), bytes);
            core::HeadingLine& line = found[at->second];
            const QString piece = utf16le(buffer);
            if (!line.text.isEmpty() && !piece.isEmpty()) line.text += QLatin1Char(' ');
            line.text += piece;
            float left = 0, bottom = 0, right = 0, top = 0;
            if (FPDFPageObj_GetBounds(object, &left, &bottom, &right, &top)) {
                line.left = placed[at->second] ? std::min(line.left, static_cast<double>(left)) : left;
                line.top = placed[at->second] ? std::max(line.top, static_cast<double>(top)) : top;
                placed[at->second] = true;
            }
        }
        if (text != nullptr) FPDFText_ClosePage(text);
        FPDF_ClosePage(page);
    }
    for (std::size_t h = 0; h < headings.size(); ++h) {
        found[h].page = pageIndex;
        found[h].level = headings[h].level;
        found[h].text = found[h].text.simplified();
    }
    // A heading whose marked content draws no text on this page -- its content elsewhere -- is not one of this page's.
    for (core::HeadingLine& line : found) {
        if (!line.text.isEmpty()) into.push_back(std::move(line));
    }
    return {};
}

core::Status PdfiumDocument::markedContentBoxes(int pageIndex, std::vector<core::MarkedContentBox>& into) const
{
    std::map<int, core::PdfRect> boxes;
    {
        const std::lock_guard<EngineMutex> guard(engineLock());
        auto* document = static_cast<FPDF_DOCUMENT>(engineHandle());
        if (document == nullptr) return core::Error{core::ErrorCode::Unavailable, QLatin1String("error.render.documentClosed")};
        if (pageIndex < 0 || pageIndex >= drawnPagesLocked().count() || drawnPagesLocked().at(pageIndex) == nullptr)
            return core::Error{core::ErrorCode::InvalidArgument, QLatin1String("error.render.noSuchPage"), QString::number(pageIndex)};
        FPDF_PAGE page = FPDF_LoadPage(document, pageIndex);
        if (page == nullptr)
            return core::Error{core::ErrorCode::ParseFailure, QLatin1String("error.render.noSuchPage"), QString::number(pageIndex)};
        // The PAGE'S OWN objects only: an MCID inside a form XObject is that stream's (`/StructParents` of the form), and
        // a box drawn for it would be some other element's on the page.
        const int objects = FPDFPage_CountObjects(page);
        for (int k = 0; k < objects; ++k) {
            FPDF_PAGEOBJECT object = FPDFPage_GetObject(page, k);
            if (object == nullptr) continue;
            const int mcid = FPDFPageObj_GetMarkedContentID(object);
            if (mcid < 0) continue;
            float left = 0, bottom = 0, right = 0, top = 0;
            if (!FPDFPageObj_GetBounds(object, &left, &bottom, &right, &top)) continue;
            const core::PdfRect box{core::PdfPoint{left, bottom}, core::PdfSize{right - left, top - bottom}};
            const auto [at, inserted] = boxes.emplace(mcid, box);
            if (!inserted) {
                const double l = std::min(at->second.left(), box.left());
                const double b = std::min(at->second.bottom(), box.bottom());
                const double r = std::max(at->second.right(), box.right());
                const double t = std::max(at->second.top(), box.top());
                at->second = core::PdfRect{core::PdfPoint{l, b}, core::PdfSize{r - l, t - b}};
            }
        }
        FPDF_ClosePage(page);
    }
    for (const auto& [mcid, box] : boxes) into.push_back(core::MarkedContentBox{mcid, box});
    return {};
}

core::Result<std::vector<PdfiumDocument::StructureNode>> PdfiumDocument::structureOfPage(int pageIndex) const
{
    std::vector<StructureNode> out;
    const std::lock_guard<EngineMutex> guard(engineLock());
    auto* document = static_cast<FPDF_DOCUMENT>(engineHandle());
    if (document == nullptr) return core::Error{core::ErrorCode::Unavailable, QLatin1String("error.render.documentClosed")};
    if (pageIndex < 0 || pageIndex >= drawnPagesLocked().count() || drawnPagesLocked().at(pageIndex) == nullptr)
        return core::Error{core::ErrorCode::InvalidArgument, QLatin1String("error.render.noSuchPage"), QString::number(pageIndex)};
    FPDF_PAGE page = FPDF_LoadPage(document, pageIndex);
    if (page == nullptr)
        return core::Error{core::ErrorCode::ParseFailure, QLatin1String("error.render.noSuchPage"), QString::number(pageIndex)};
    if (FPDF_STRUCTTREE tree = FPDF_StructTree_GetForPage(page)) {
        int budget = kMaxStructureElements;
        const int count = FPDF_StructTree_CountChildren(tree);
        for (int i = 0; i < count; ++i) readStructure(FPDF_StructTree_GetChildAtIndex(tree, i), 0, budget, out);
        FPDF_StructTree_Close(tree);
    }
    FPDF_ClosePage(page);
    return out;
}

QString PdfiumDocument::catalogLanguage() const
{
    const std::lock_guard<EngineMutex> guard(engineLock());
    auto* document = static_cast<FPDF_DOCUMENT>(engineHandle());
    if (document == nullptr) return QString();
    const unsigned long bytes = FPDFCatalog_GetLanguage(document, nullptr, 0);
    if (bytes <= 2) return QString();
    std::vector<unsigned short> buffer(bytes / 2 + 1, 0);
    FPDFCatalog_GetLanguage(document, buffer.data(), bytes);
    return utf16le(buffer);
}

// =============================================================================================
// THE SEARCH UNITS -- Stage 5 T8, D5-12 (the header's declaration says what each part holds)
// =============================================================================================

namespace {

using core::text::SearchUnit;

// ISO 32000-1 12.5.6.2: the MARKUP annotations, which are what a reader calls comments. A link, a popup
// (whose text is its parent's), a widget (a field's), and the multimedia and printer's marks are not.
bool isComment(int subtype)
{
    switch (subtype) {
    case FPDF_ANNOT_TEXT:
    case FPDF_ANNOT_FREETEXT:
    case FPDF_ANNOT_LINE:
    case FPDF_ANNOT_SQUARE:
    case FPDF_ANNOT_CIRCLE:
    case FPDF_ANNOT_POLYGON:
    case FPDF_ANNOT_POLYLINE:
    case FPDF_ANNOT_HIGHLIGHT:
    case FPDF_ANNOT_UNDERLINE:
    case FPDF_ANNOT_SQUIGGLY:
    case FPDF_ANNOT_STRIKEOUT:
    case FPDF_ANNOT_STAMP:
    case FPDF_ANNOT_CARET:
    case FPDF_ANNOT_INK:
    case FPDF_ANNOT_FILEATTACHMENT:
    case FPDF_ANNOT_SOUND:
    case FPDF_ANNOT_REDACT:
        return true;
    default:
        return false;
    }
}

void outlineUnits(const std::vector<core::OutlineItem>& items, const QString& path, int depth,
                  std::vector<SearchUnit>& into)
{
    // The reader's own depth bound (`kMaxOutlineDepth`) already holds; this one only keeps the recursion
    // from trusting that.
    if (depth >= kMaxOutlineDepth) return;
    for (std::size_t i = 0; i < items.size(); ++i) {
        const core::OutlineItem& item = items[i];
        const QString here = path.isEmpty() ? QString::number(i) : path + QLatin1Char('/') + QString::number(i);
        if (!item.title.isEmpty()) {
            SearchUnit unit;
            unit.contentClass = core::text::ContentClass::Bookmarks;
            unit.field = SearchUnit::Field::BookmarkTitle;
            unit.text = item.title;
            unit.locator = here;
            unit.destination = item.destination;
            into.push_back(std::move(unit));
        }
        outlineUnits(item.children, here, depth + 1, into);
    }
}

} // namespace

core::Status PdfiumDocument::searchUnits(int part, const std::vector<std::pair<QString, QString>>& descriptions,
                                         std::vector<core::text::SearchUnit>& into, const core::Outline* outline) const
{
    using core::text::ContentClass;

    // BUILT ASIDE AND SWAPPED IN AT THE END, for the extractor's reason: a failure leaves `into` untouched.
    std::vector<SearchUnit> units;

    if (part == core::text::kOutlinePart) {
        outlineUnits((outline != nullptr ? *outline : outline_).roots(), QString(), 0, units);
        into = std::move(units);
        return {};
    }

    if (part == core::text::kAttachmentsPart) {
        // A BOUND ON THE COUNT, for the name tree's reason: a hostile file can claim a great many.
        constexpr int kMaxAttachments = 10000;
        int count = 0;
        {
            const std::lock_guard<EngineMutex> guard(engineLock());
            if (engineHandle() == nullptr)   // a queued revision first (D6-2)
                return core::Error{core::ErrorCode::Unavailable, QLatin1String("error.render.documentClosed")};
            count = std::min(FPDFDoc_GetAttachmentCount(engine_->document), kMaxAttachments);
        }
        for (int index = 0; index < count; ++index) {
            QString name;
            QByteArray bytes;
            {
                // ONE ATTACHMENT PER LOCK: its name and its bytes, and nothing else held.
                const std::lock_guard<EngineMutex> guard(engineLock());
                auto* document = static_cast<FPDF_DOCUMENT>(engineHandle());
                if (document == nullptr) continue;
                FPDF_ATTACHMENT attachment = FPDFDoc_GetAttachment(document, index);
                if (attachment == nullptr) continue;
                name = wideStringFrom([attachment](void* buffer, unsigned long size) {
                    return FPDFAttachment_GetName(attachment, static_cast<FPDF_WCHAR*>(buffer), size);
                });
                unsigned long length = 0;
                if (FPDFAttachment_GetFile(attachment, nullptr, 0, &length) && length > 0
                    && length < static_cast<unsigned long>(std::numeric_limits<int>::max())) {
                    bytes.resize(static_cast<qsizetype>(length));
                    unsigned long written = 0;
                    if (!FPDFAttachment_GetFile(attachment, bytes.data(), length, &written) || written != length)
                        bytes.clear();
                }
            }

            const QString locator = name;
            if (!name.isEmpty()) {
                SearchUnit unit;
                unit.contentClass = ContentClass::Attachments;
                unit.field = SearchUnit::Field::AttachmentName;
                unit.text = name;
                unit.locator = locator;
                units.push_back(std::move(unit));
            }
            // THE DESCRIPTION, JOINED BY POSITION AND CONFIRMED BY NAME (`EmbeddedFileReader`): one that
            // names another file is dropped rather than attached to this one.
            if (index < static_cast<int>(descriptions.size())) {
                const auto& [describedName, description] = descriptions[static_cast<std::size_t>(index)];
                if (describedName == name && !description.isEmpty()) {
                    SearchUnit unit;
                    unit.contentClass = ContentClass::Attachments;
                    unit.field = SearchUnit::Field::AttachmentDescription;
                    unit.text = description;
                    unit.locator = locator;
                    units.push_back(std::move(unit));
                } else if (describedName != name) {
                    RAWPAGE_LOG_WARNING(core::LogSubsystem::Render)
                        << "search units: attachment" << index << "is" << name << "to the engine and"
                        << describedName << "to the first-party reader -- its description is not searched";
                }
            }

            // AN ATTACHED PDF'S TEXT, ONE LEVEL DEEP, FROM MEMORY. `openBytes` takes the engine lock in its
            // own pieces; no password callback, so an encrypted attachment is refused, never prompted for.
            // Its attachments are never asked for -- this function is not called on it.
            if (!looksLikePdf(bytes)) continue;
            auto attached = openBytes(bytes, name, core::PasswordCallback{});
            if (!attached) {
                RAWPAGE_LOG_INFO(core::LogSubsystem::Render)
                    << "search units: attachment" << name << "is a PDF that does not open --"
                    << QString(attached.error().messageKey) << "-- searched by name only";
                continue;
            }
            // A HANDLE NO BACKEND ISSUED: the extractor refuses any other, so it can answer only for this one.
            const core::DocumentHandle self{std::numeric_limits<std::uint64_t>::max()};
            PdfiumTextExtractor extractor(*attached.value(), self);
            const int pages = attached.value()->pageCount();
            for (int page = 0; page < pages; ++page) {
                core::text::PageTextModel model(page);
                if (!extractor.extractPage(self, page, model)) continue;
                // In READING order, as the page's own search reads it, with an unmapped glyph as U+FFFD --
                // which `TextNormalizer::normalizeString` matches to nothing.
                const QString text = core::text::LayoutAnalyzer::readingText(
                    model, core::text::LayoutAnalyzer::analyze(model, nullptr));
                if (text.trimmed().isEmpty()) continue;
                SearchUnit unit;
                unit.contentClass = ContentClass::Attachments;
                unit.field = SearchUnit::Field::AttachedText;
                unit.text = text;
                unit.locator = locator;
                unit.attachedPage = page;
                units.push_back(std::move(unit));
            }        }
        into = std::move(units);
        return {};
    }

    {
        // ONE PAGE, AND THE WHOLE OF IT UNDER THE LOCK -- the page load, each annotation and both closes.
        const std::lock_guard<EngineMutex> guard(engineLock());
        auto* document = static_cast<FPDF_DOCUMENT>(engineHandle());   // a queued revision first (D6-2)
        if (document == nullptr)
            return core::Error{core::ErrorCode::Unavailable, QLatin1String("error.render.documentClosed")};
        // S7 T3: against the ENGINE's tree, after the swap -- a page command changes which pages there are.
        if (drawnPagesLocked().at(part) == nullptr) {
            return core::Error{core::ErrorCode::InvalidArgument, QLatin1String("error.render.noSuchPage"),
                               QString::number(part)};
        }
        FPDF_PAGE page = FPDF_LoadPage(document, part);
        if (page == nullptr) {
            return core::Error{core::ErrorCode::ParseFailure, QLatin1String("error.text.extractFailed"),
                               QString::number(part)};
        }
        FPDF_FORMHANDLE form = engine_->form;

        const int count = FPDFPage_GetAnnotCount(page);
        for (int index = 0; index < count; ++index) {
            FPDF_ANNOTATION annotation = FPDFPage_GetAnnot(page, index);
            if (annotation == nullptr) continue;
            const int subtype = FPDFAnnot_GetSubtype(annotation);

            SearchUnit base;
            base.page = part;
            FS_RECTF rect{};
            if (FPDFAnnot_GetRect(annotation, &rect)) {
                base.rect = rectFrom(rect.left, rect.bottom, rect.right, rect.top);
                base.hasRect = true;
            }
            const auto add = [&](ContentClass contentClass, SearchUnit::Field field, QString text, QString locator) {
                if (text.isEmpty()) return;
                SearchUnit unit = base;
                unit.contentClass = contentClass;
                unit.field = field;
                unit.text = std::move(text);
                unit.locator = std::move(locator);
                units.push_back(std::move(unit));
            };

            if (subtype == FPDF_ANNOT_WIDGET) {
                // A FIELD, through the form-fill environment open() made. Without one there are no field
                // names to read, and the page's fields are not searched (logged at open).
                if (form != nullptr) {
                    const QString fieldName = wideStringFrom([form, annotation](void* buffer, unsigned long size) {
                        return FPDFAnnot_GetFormFieldName(form, annotation, static_cast<FPDF_WCHAR*>(buffer), size);
                    });
                    const QString value = wideStringFrom([form, annotation](void* buffer, unsigned long size) {
                        return FPDFAnnot_GetFormFieldValue(form, annotation, static_cast<FPDF_WCHAR*>(buffer), size);
                    });
                    add(ContentClass::Fields, SearchUnit::Field::FieldName, fieldName, fieldName);
                    add(ContentClass::Fields, SearchUnit::Field::FieldValue, value, fieldName);
                }
            } else if (isComment(subtype)) {
                const QString locator = QString::number(index);
                add(ContentClass::Comments, SearchUnit::Field::CommentContents,
                    wideStringFrom([annotation](void* buffer, unsigned long size) {
                        return FPDFAnnot_GetStringValue(annotation, "Contents", static_cast<FPDF_WCHAR*>(buffer), size);
                    }),
                    locator);
                add(ContentClass::Comments, SearchUnit::Field::CommentSubject,
                    wideStringFrom([annotation](void* buffer, unsigned long size) {
                        return FPDFAnnot_GetStringValue(annotation, "Subj", static_cast<FPDF_WCHAR*>(buffer), size);
                    }),
                    locator);
            }
            FPDFPage_CloseAnnot(annotation);
        }
        FPDF_ClosePage(page);
    }

    into = std::move(units);
    return {};
}

core::Result<std::unique_ptr<PdfiumDocument>> PdfiumDocument::open(
    const QString& path, const core::PasswordCallback& password)
{
    const QFileInfo info(path);
    if (!info.exists() || !info.isFile()) {
        return openError(core::ErrorCode::NotFound, "error.open.notFound", path);
    }

    // Read through QFile, which takes a QString and gets the Windows encoding right by
    // construction. Handing PDFium a `const char*` path is convention 1's trap one layer over --
    // this machine's code page 950 turned an emoji filename into `report-?????.pdf`.
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        return openError(core::ErrorCode::IoFailure, "error.open.notFound", info.fileName());
    }
    QByteArray bytes = file.readAll();
    file.close();

    return openBytes(std::move(bytes), path, password);
}

core::Result<std::unique_ptr<PdfiumDocument>> PdfiumDocument::openBytes(
    QByteArray bytes, const QString& displayPath, const core::PasswordCallback& password)
{
    // THE STAGED OPEN, RUN TO ITS END (S5 T9): one open, whether a window asks for it in one call or a
    // folder search asks for it a piece at a time.
    Opening opening(std::move(bytes), displayPath, password);
    while (!opening.done()) {
        if (const core::Status piece = opening.step(); !piece) return piece.error();
    }
    return opening.take();
}

// =============================================================================================
// The open in pieces -- S5 T9 (the header's `Opening`)
// =============================================================================================

PdfiumDocument::Opening::Opening(QByteArray bytes, QString displayPath, core::PasswordCallback password)
    : document_(new PdfiumDocument()), password_(std::move(password))
{
    document_->bytes_ = std::move(bytes);
    document_->path_ = std::move(displayPath);
}

PdfiumDocument::Opening::~Opening() = default;

bool PdfiumDocument::Opening::done() const noexcept
{
    return stage_ == Stage::Done;
}

bool PdfiumDocument::Opening::nextNeedsEngine() const noexcept
{
    switch (stage_) {
    case Stage::Load:
    case Stage::FormEnvironment:
    case Stage::Count:
    case Stage::Pages:
    case Stage::Readers:
        return true;
    case Stage::FirstParty:
    case Stage::Done:
    case Stage::Failed:
        return false;
    }
    return false;
}

std::unique_ptr<PdfiumDocument> PdfiumDocument::Opening::take()
{
    if (stage_ != Stage::Done) return nullptr;
    return std::move(document_);
}

core::Status PdfiumDocument::Opening::step()
{
    if (stage_ == Stage::Failed) return *failure_;
    if (stage_ == Stage::Done) return {};

    PdfiumDocument* self = document_.get();
    const QFileInfo info(self->path_);
    const auto fail = [this](core::Error error) -> core::Status {
        stage_ = Stage::Failed;
        failure_ = error;
        return error;
    };

    switch (stage_) {
    case Stage::Load: {
        if (self->bytes_.isEmpty())
            return fail(openError(core::ErrorCode::ParseFailure, "error.open.notPdf", info.fileName()));

        if (const core::Status ready = ensure(); !ready) return fail(ready.error());

        // THE PASSWORD LOOP. PDFium tells us a file is encrypted by failing with FPDF_ERR_PASSWORD, so
        // the first attempt is always made without one -- which is also what makes
        // `corpus/encrypted/owner-empty-user.pdf` open with no prompt at all, as it must: an empty user
        // password is the case a reader mistakes for an unencrypted file.
        QByteArray attemptPassword;
        int attempt = 0;
        for (;;) {
            unsigned long error = 0;
            {
                // THE ERROR IS READ UNDER THE SAME LOCK AS THE LOAD (Stage 5 guide I-01): PDFium's last
                // error is process-global, and another thread's call between the two would answer for
                // a different document.
                const std::lock_guard<EngineMutex> guard(engineLock());
                self->engine_->document = FPDF_LoadMemDocument64(
                    self->bytes_.constData(), static_cast<size_t>(self->bytes_.size()),
                    attempt == 0 ? nullptr : attemptPassword.constData());
                if (self->engine_->document == nullptr) error = FPDF_GetLastError();
            }
            if (self->engine_->document != nullptr)
                break;

            if (error != FPDF_ERR_PASSWORD) {
                // Not an encryption problem: the bytes are not a PDF, or are damaged past what even
                // PDFium's own silent repair can do -- and PDFium does not say which, so the header
                // does (I-32).
                return fail(openError(core::ErrorCode::ParseFailure,
                                      looksLikePdf(self->bytes_) ? "error.open.damaged" : "error.open.notPdf",
                                      info.fileName()));
            }
            if (!password_) {
                // No one to ask. A batch run, a test and a FOLDER SEARCH (D5-13) all land here, and it
                // is a REFUSAL rather than a failure to parse -- the file is fine and we have no key.
                return fail(openError(core::ErrorCode::PermissionDenied, "error.open.badPassword",
                                      info.fileName()));
            }

            ++attempt;
            const std::optional<QString> supplied = password_(attempt);
            if (!supplied) {
                // The user gave up. `Cancelled`, NOT a failure to open: a cancelled prompt is not a
                // damaged file, and a message bar that said so would be lying.
                return fail(openError(core::ErrorCode::Cancelled, "error.open.cancelled", info.fileName()));
            }
            attemptPassword = supplied->toUtf8();
            attemptPassword.append('\0');

            // A bound, because `password` is supplied by a caller and a callback that always returns
            // the same wrong string would otherwise spin forever inside an open.
            if (attempt >= 16) {
                return fail(openError(core::ErrorCode::PermissionDenied, "error.open.badPassword",
                                      info.fileName()));
            }
        }
        stage_ = Stage::FormEnvironment;
        return {};
    }

    case Stage::FormEnvironment: {
        // --- The form-fill environment, for widget appearance streams only (I-21) ------------
        const std::lock_guard<EngineMutex> guard(engineLock());

        // VERSION 2 is what a document with no XFA wants; `FPDF_FORMFILLINFO` is otherwise all
        // zeroes, which is the whole point. Every callback in it is a way for PDFium to ask the
        // HOST to do something -- pop a dialog, set a timer, move focus -- and a read-only
        // rasterizer answers none of them. Leaving them null is supported and is what makes this
        // an appearance-stream renderer rather than an interactive form layer.
        self->engine_->initFormLocked();

        // A DOCUMENT WITH NO `/AcroForm` STILL GETS A HANDLE, and that is correct rather than
        // wasteful: PDFium returns one regardless, `FPDF_FFLDraw` on a page with no widgets draws
        // nothing, and branching on the presence of a form dictionary here would add a second code
        // path that only the form corpus file ever takes.
        if (self->engine_->form == nullptr) {
            // NOT AN OPEN FAILURE. The page content is unaffected; what is lost is widget
            // appearances, and a document that opens without them is far better than one that
            // does not open. Logged so the degradation is visible rather than silent.
            RAWPAGE_LOG_WARNING(core::LogSubsystem::Render)
                << "form: no form-fill environment for" << info.fileName()
                << "-- widget appearance streams will not be drawn";
        }
        stage_ = Stage::Count;
        return {};
    }

    case Stage::Count: {
        {
            const std::lock_guard<EngineMutex> guard(engineLock());
            count_ = FPDF_GetPageCount(self->engine_->document);
            self->permissionBits_ = FPDF_GetDocPermissions(self->engine_->document);   // S8 T12 (D8-25)
        }
        pages_.reserve(static_cast<std::size_t>(std::max(0, count_)));
        annotationFacts_.reserve(static_cast<std::size_t>(std::max(0, count_)));
        stage_ = Stage::Pages;
        return {};
    }

    case Stage::Pages: {
        // --- The page tree, `kPagesPerPiece` pages a piece ---------------------------------------
        // A LOCK PER PAGE, NOT ONE ACROSS THE WALK (Stage 5 T3). Held across all 900 pages of
        // `text-900.pdf`, the walk kept the engine for ~150 ms -- measured by `bench_pipeline --stage5`,
        // where a folder search's open made a viewport tile wait 141-260 ms. Taken per page, the render
        // worker gets the engine between two pages; nothing else can see this document yet, so the walk
        // loses nothing by being interleaved. And since S5 T9 the walk is also cut into PIECES, so a
        // folder search running it on the render thread puts a visible tile behind at most one piece.
        FPDF_DOCUMENT document = self->engine_->document;
        // BOUNDED BY TIME, NOT BY A COUNT: pages until `kPieceBudget` has passed, at least one. A count was
        // tried first -- eight pages -- and measured at up to 3.5 ms a piece on `text-900.pdf`, a page's walk
        // costing 0.2 to 0.44 ms on this machine where T3 had measured 0.16; a count is one machine's
        // arithmetic, and a budget holds on any.
        const auto began = std::chrono::steady_clock::now();
        int index = nextPage_;
        for (; index < count_; ++index) {
            if (index > nextPage_ && std::chrono::steady_clock::now() - began >= kPieceBudget) break;
            const std::lock_guard<EngineMutex> guard(engineLock());
            // Boxes are read WITHOUT loading the page where PDFium allows it, because loading
            // every page of a 900-page document to learn its size is the difference between an
            // open that feels instant and one that does not. `FPDFPage_Get*Box` needs a page, so
            // this does load -- and closes each one immediately rather than holding 900 open.
            FPDF_PAGE page = FPDF_LoadPage(document, index);
            if (page == nullptr) {
                // A page that will not load is not a reason to refuse the document: the other
                // pages are still readable, and A-21's argument about damaged files applies here
                // too. It gets a zero-sized entry so indices stay aligned with the engine's, and
                // the TRAILING run of these is dropped below.
                pages_.emplace_back(index, core::PdfRect{});
                annotationFacts_.emplace_back();
                continue;
            }

            float left = 0.0F;
            float bottom = 0.0F;
            float right = 0.0F;
            float top = 0.0F;

            // **`FPDFPage_GetMediaBox` and `FPDFPage_GetCropBox` read the PAGE DICTIONARY ALONE** --
            // neither follows inheritance, though PDFium's own renderer does. Until Stage 7 T1 this
            // took their silence for "no box anywhere", so a page inheriting its /MediaBox from a
            // /Pages node was laid out as US Letter while the engine drew it as A4, and a page
            // inheriting its /CropBox was shown uncropped (Stage 7 guide I-01,
            // `corpus/assembly/inherit-resources.pdf`, the first corpus file to inherit either box).
            //
            // `FPDF_GetPageBoundingBox` is the one call that does inherit: it is the box the engine
            // DRAWS, the media box intersected with the crop box. So the page's own boxes are taken
            // where it states them, and the drawn box stands in for what it inherits: as the media
            // box when it states none (there is no inherited media box to be had apart from the crop
            // box), and as the crop box when the drawn box is smaller than the media box it states.
            // What that leaves inexact, and says so here rather than in a plan: a page inheriting
            // its /MediaBox AND a smaller /CropBox reports the drawn box as its media box. What is
            // SHOWN is right either way -- `cropBox()` is the drawn box -- and the media box itself
            // is first set or read apart from the crop by Stage 7's page-box commands (plan D7-15).
            core::Page built(index, core::PdfRect{});
            FS_RECTF drawnEdges{};
            const bool drawnRead = FPDF_GetPageBoundingBox(page, &drawnEdges) != 0;
            const core::PdfRect drawn = rectFrom(drawnEdges.left, drawnEdges.bottom, drawnEdges.right, drawnEdges.top);
            const bool ownMedia = FPDFPage_GetMediaBox(page, &left, &bottom, &right, &top) != 0;
            if (ownMedia) {
                built.setMediaBox(rectFrom(left, bottom, right, top));
            } else if (drawnRead && drawn.size.width > 0.0 && drawn.size.height > 0.0) {
                built.setMediaBox(drawn);
            } else {
                // No /MediaBox anywhere up the inheritance chain. US Letter is what every reader
                // substitutes, and a page of zero size would divide by zero in layout.
                built.setMediaBox(core::PdfRect{core::PdfPoint{0.0, 0.0}, core::PdfSize{612.0, 792.0}});
            }
            if (FPDFPage_GetCropBox(page, &left, &bottom, &right, &top)) {
                built.setCropBox(rectFrom(left, bottom, right, top));
            } else if (ownMedia && drawnRead && !(drawn == built.mediaBox())) {
                built.setCropBox(drawn);
            }
            if (FPDFPage_GetBleedBox(page, &left, &bottom, &right, &top))
                built.setBleedBox(rectFrom(left, bottom, right, top));
            if (FPDFPage_GetTrimBox(page, &left, &bottom, &right, &top))
                built.setTrimBox(rectFrom(left, bottom, right, top));
            if (FPDFPage_GetArtBox(page, &left, &bottom, &right, &top))
                built.setArtBox(rectFrom(left, bottom, right, top));

            // PDFium reports rotation in QUARTER TURNS (0..3), not degrees. Passing it straight to
            // `setRotation` would turn every 270° page into 3° -- which normalizes to 0 and shows
            // a landscape page sideways.
            built.setRotation(FPDFPage_GetRotation(page) * 90);
            built.setLabel(pageLabel(document, index));

            // S6 T2 (D6-3): the page's `/Annots` as the engine reads it, while the page is loaded.
            // `FPDFPage_GetAnnotCount` is the ARRAY's length, whatever its entries are; an entry that
            // is not a dictionary gives no annotation handle, and is a fact in its own right.
            annotationFacts_.push_back(annotationFactsOf(page));
            // S9 T3 (D9-2): and each widget's field, as the engine reads it.
            appendFormFacts(self->engine_->form, page, index, formFacts_);

            FPDF_ClosePage(page);
            pages_.push_back(std::move(built));
        }
        nextPage_ = index;
        if (nextPage_ < count_) return {};

        // **THE TREE IS AUTHORITATIVE, NOT `/Count`** -- and this is a correction to what the engine
        // reports, not a defensive flourish. `FPDF_GetPageCount` returns the `/Pages` dictionary's
        // `/Count` field verbatim, so `corpus/malformed/pages-count-wrong.pdf` -- which declares
        // `/Count 97` over three real kids -- opens through PDFium claiming **97 pages**. Measured at
        // T9; that file exists precisely to decide which of the two wins, and `PROVENANCE.md` says in
        // as many words that the answer has to be the tree.
        //
        // The page count reaches the status bar and the scrollbar before anything walks the document,
        // so believing it would give a three-page file a scrollbar 97 pages long and 94 blank pages to
        // scroll through. Only the TRAILING run of unloadable pages is dropped: a page that fails in
        // the MIDDLE keeps its placeholder, because removing it would renumber every page after it and
        // a link or an outline entry pointing at page 40 would land on page 39.
        while (!pages_.empty() && pages_.back().mediaBox().size.width <= 0.0
               && pages_.back().mediaBox().size.height <= 0.0) {
            pages_.pop_back();
            annotationFacts_.pop_back();
        }

        // **A DOCUMENT WITH NO READABLE PAGE IS REFUSED, not opened** (Stage 2 issue I-31). There is
        // nothing to show, nothing to navigate and nothing to edit, and opening it anyway produced a
        // tab with an empty desk and no word of explanation -- the silent empty window M-07 forbids.
        // `corpus/malformed/objstm-corrupt.pdf` reaches here: PDFium opens it, and with every object in
        // the corrupt object stream unreadable its page tree has no page. Refusing HERE rather than in
        // the shell means the batch path and the CLI get the same answer as a double-click.
        if (pages_.empty()) {
            RAWPAGE_LOG_WARNING(core::LogSubsystem::Render)
                << "open: refusing" << info.fileName() << "-- the engine opened it and found no page";
            return fail(openError(core::ErrorCode::ParseFailure, "error.open.noPages", info.fileName()));
        }

        self->pages_ = core::PageTree(std::move(pages_));
        pages_.clear();
        self->annotationFacts_ = std::move(annotationFacts_);
        annotationFacts_.clear();
        // The trailing pages dropped above loaded nothing, so none of their widgets is here to drop.
        self->formFacts_ = std::move(formFacts_);
        formFacts_.clear();
        stage_ = Stage::Readers;
        return {};
    }

    case Stage::Readers: {
        // --- What the document says about itself (S4 T4) ---------------------------------------
        // Once, here. A pane that re-read these every time it was shown would be a cost nobody
        // measured (guide case A-30), and a lazy reader would have to keep the engine handle reachable
        // from `core/`, which is the layering this facade exists to prevent.
        //
        // **UNDER THE ENGINE LOCK, which they were not from Stage 4 T4 to Stage 5 T3** (Stage 5 guide
        // issue **I-01**): every call below enters PDFium, the product opens documents on the UI thread
        // while the render worker is inside the engine, and I-05 measured two threads in PDFium
        // corrupting the heap. Each reader now counts an entry made without the lock
        // (`requireEngineLock()`), and `tst_pdfiumdoc` asserts that count is zero.
        const std::lock_guard<EngineMutex> guard(engineLock());
        self->outline_ = readOutline(self->engine_->document);
        self->destinations_ = readDestinations(self->engine_->document);
        self->metadata_ = readMetadata(self->engine_->document);
        stage_ = Stage::FirstParty;
        return {};
    }

    case Stage::FirstParty: {
        // --- What the first-party reader thinks of the same bytes ------------------------------
        // **PDFium repairs silently and reports nothing.** A document it opened may have had its
        // cross-reference table reconstructed entirely, and the user would never know -- which is
        // exactly the risk `Stage2-Rendering-Plan.md` §5.4 says Stage 3 has to act on before allowing
        // a plain Save. So the COS reader is run over the same buffer for its report; rendering goes
        // through the engine. NO ENGINE, which is why a folder
        // search runs this piece off the render thread (S5 T9).
        //
        // A failure here is NOT a failure to open: an encrypted file is declined by `pdf/cos/` on
        // purpose (D2-6) while PDFium has just opened it successfully, and that disagreement is the
        // arrangement rather than a defect.
        const std::string_view view(self->bytes_.constData(), static_cast<std::size_t>(self->bytes_.size()));
        auto inspected = cos::openWithRepair(view);
        if (inspected) {
            self->repair_ = inspected.value().report;
            // And for which pages paint with a tiling pattern (Stage 8 guide I-11); the table is kept only where one does.
            self->patterns_ = PatternCells::of(self->bytes_, std::move(inspected.value().table));
        }

        if (self->wasRepaired()) {
            RAWPAGE_LOG_INFO(core::LogSubsystem::Render)
                << "open: repaired" << info.fileName() << "-- reconstructed"
                << static_cast<int>(self->repair_.objectsReconstructed()) << "of"
                << static_cast<int>(self->repair_.objectsTotal()) << "objects";
        }
        stage_ = Stage::Done;
        return {};
    }

    case Stage::Done:
    case Stage::Failed:
        break;
    }
    return {};
}

} // namespace rawpage::pdf::render
