// pdf/ops/FlattenOps -- the arithmetic and the bytes of a flatten, and a form's fields taken out with their widgets. Stage 8
// T6, decision D8-11 (`Stage8-SaveExport-Plan.md` §3.3). The sink (`MutationSinkImpl`) resolves WHICH appearance each
// annotation draws; this says where it goes and writes what draws it.
//
// THE MATRIX IS ISO 32000-1 §12.5.5's, which is what a reader draws an appearance with: the form's `/BBox` transformed by
// its `/Matrix`, its bounding box taken, and that box mapped onto the annotation's `/Rect` by a scale and a move -- `A`.
// The form is then painted with `q A cm /name Do Q`: `Do` applies the form's own `/Matrix` and clips to its `/BBox`, so the
// whole is `Matrix x A`, the standard's product. A `/BBox` that is not a rectangle of four numbers, or whose box has no
// width or no height after the matrix, draws nothing, and so does a non-invertible `/Matrix` (guide A-40's control plants
// the matrix as `/Rect`'s move alone).
//
// THE FORM'S FIELDS (`withoutFields`): the field tree as it was before any flatten -- every node held in a LEDGER the
// sink captures once -- with each node whose object is a baked widget taken out, each field whose `/Kids` are thereby
// emptied taken out with them, up the tree, and `/CO` keeping only fields still there. Answers the value each touched
// object should have, so an undo -- before a save or after one -- writes the ledger's value back by the same rule.

#ifndef RAWPAGE_PDF_OPS_FLATTENOPS_H
#define RAWPAGE_PDF_OPS_FLATTENOPS_H

#include "core/Geometry.h"
#include "core/Result.h"
#include "core/doc/Rewrite.h"
#include "pdf/cos/CosObject.h"

#include <array>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace rawpage::pdf::cos {
class ObjectDelta;
class XrefTable;
} // namespace rawpage::pdf::cos

namespace rawpage::pdf::ops {

class FlattenOps {
public:
    // A form XObject's `/BBox` and `/Matrix` (the identity when it has none). Nothing for a dictionary with no usable box.
    struct FormGeometry {
        std::array<double, 4> bbox{0.0, 0.0, 0.0, 0.0};
        std::array<double, 6> matrix{1.0, 0.0, 0.0, 1.0, 0.0, 0.0};
    };
    static std::optional<FormGeometry> geometryOf(const cos::CosObject& form);

    // §12.5.5's `A` for `form` on `rect`; nothing when it draws nothing (the header).
    static std::optional<std::array<double, 6>> placement(const FormGeometry& form, const core::PdfRect& rect);

    // `q A cm /resource Do Q`, one line -- its numbers to nine decimals, not the builder's four: the engine places an
    // appearance in floating point, and four decimals moved a slanted stamp's antialiasing by a level (measured at T6).
    // With `upright`, a `NoRotate` annotation on a page turned by that many degrees: turned back about its rectangle's
    // upper-left corner first (ISO 32000-1 §12.5.3).
    static std::string drawing(const std::string& resource, const std::array<double, 6>& placement,
                               const std::optional<std::array<double, 6>>& upright = std::nullopt);
    // The turn that keeps a `NoRotate` annotation upright on a page turned by `rotation` degrees; nothing at 0.
    static std::optional<std::array<double, 6>> upright(const core::PdfRect& rect, int rotation);

    // The resource name of the `index`-th appearance a flatten form paints.
    static std::string resourceName(int index);

    // THE FIELDS (the header). `ledger` holds every object of the field tree and the form's holder as they were before any
    // flatten; `holder` is the object holding `/AcroForm` (the catalog, its value with `/AcroForm` direct) or the form
    // dictionary's own object; `baked` the widgets in force. Answers EVERY ledger object as it should be: the ledger's value,
    // or the field with fewer `/Kids`, the form with fewer `/Fields` and `/CO`. The sink writes those that differ from disk.
    static std::map<long long, cos::CosObject> withoutFields(const std::map<long long, cos::CosObject>& ledger, long long holder,
                                                             const std::set<long long>& baked);

    // ---------------------------------------------------------------------------------------------
    // STAGE 8 T11, D8-12: A PAGE WHOSE TRANSPARENCY THE TARGET FORBIDS BECOMES A PICTURE OF ITSELF -- in a COPY only
    // ---------------------------------------------------------------------------------------------
    // Which pages: those D8-6's walk finds transparent (`PageUse::transparency`) -- but a page whose only transparency
    // is its own `/Group` (nothing on it composes) and a page whose every transparent object belongs to an annotation's
    // appearance (flattening the page would not touch it). For each, the backend draws it AS PRINTED WITHOUT ITS
    // ANNOTATIONS at `dpi` (`core::EnginePageRenderer`), and the page becomes:
    //   * one image of its crop box -- `OptimizeOps::rgbImage`, JPEG at 90 or Flate, the smaller -- drawn over exactly it;
    //   * its text, as the engine extracted it, drawn over the picture in render mode 3 -- INVISIBLE, so search, selection
    //     and copy still find it where it was: one character at a time at its origin, scaled to its box, in a Type 0 font
    //     of `Identity-H` codes whose `/ToUnicode` names each character. The font has no program: a font only ever shown
    //     invisibly needs none (ISO 19005-1 6.3.4, -2 6.2.11.4.1). Generated spaces are written as spaces; generated line
    //     ends and characters the engine could not map are not written;
    //   * no `/Group`; its own resources, the picture and the font. Its annotations, links and fields, its boxes, its
    //     `/Rotate` stay: the picture is of the unrotated page.
    // `file` is the whole document the table reads, handed to the renderer. Each page is a report entry
    // (`conformance.pageFlattened`, or `conformance.pageNotFlattened` with why). `stop` is asked before each page and by
    // the renderer between its bands; answering true ends the call with `error.rewrite.cancelled`.
    // WHAT IT DOES NOT KEEP: the page's marked content -- a structure tree's references into the old content are left
    // pointing at nothing (PDF/A level B asks for no structure) -- and its vectors, which is D8-12's whole point.
    static core::Status flattenTransparentPages(cos::XrefTable& table, std::string_view file, const core::RewriteEngine& engine,
                                                int dpi, cos::ObjectDelta& delta, std::vector<core::RewriteEntry>& entries,
                                                const std::function<bool()>& stop);
};

} // namespace rawpage::pdf::ops

#endif // RAWPAGE_PDF_OPS_FLATTENOPS_H
