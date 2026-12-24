// pdf/ops/ReportBuilder -- a report DRAWN: `core/doc/Report.h`'s sheets written as a new document, the source's pages placed
// on them. Stage 8 T17, decision D8-29 (`Stage8-SaveExport-Plan.md` §3.8); T18's comparison documents are drawn here too.
// Guide cases A-94 ... A-96.
//
// -------------------------------------------------------------------------------------------
// THE PLAN IS `core/`'s; THIS FILE DRAWS IT AND DECIDES NOTHING
// -------------------------------------------------------------------------------------------
//   * EVERY PAGE THE SPEC PLACES IS COPIED ONCE by `ObjectGraphCopier`, however many sheets place it, and made ONE form by
//     `PageStamp::pageForm` -- as an imposition's pages are (`pdf/ops/ImpositionOps`): what pages share written once.
//   * ITS APPEARANCES: each annotation a placement names -- by its position in its page's `/Annots` -- is read from the
//     SOURCE (the copy leaves a page's annotations behind with its form), its normal appearance chosen as a reader chooses
//     it (`/AP /N`, a stream, or the entry `/AS` names in a dictionary of states), its graph copied (`PageStamp::copyGraph`)
//     and drawn over the page with ISO 32000-1 §12.5.5's matrix (`FlattenOps::placement`), a `NoRotate` one turned back
//     upright. A HIDDEN annotation, and one with no normal appearance, is not drawn and is counted (`appearancesMissing`):
//     the plan's outline and line still mark where it is.
//   * Each SHEET is one page of the new document, its size the sheet's, with ONE content stream: per placement, a clip to
//     its box, the page's form and its appearances, all through `core::placedPageMatrix`; then the boxes (fill, stroke,
//     both), the lines, and the text -- each line laid out by `core::layoutTypedText` in `TypedFaces::Embedded` (Stage 8c
//     T8: one writer for every sheet, so one font object per face, D8c-6), a character none can
//     show refusing the report by `error.edit.typedCharacterRefused` (the plan made it drawable; this is the check).
//   * T18 (D8-30): A SHEET'S OWN ANNOTATIONS AND LINKS, after its content: each annotation's appearance drawn by
//     `AppearanceStreamBuilder` and its dictionary written by `AnnotationOps::createdDictionary` -- `/NM`, `/T`, the dates,
//     `/P` the sheet -- exactly as a comment RawPage creates is saved, so a reader lists them; each link a `Link` with no
//     border, its target written by `OutlineOps::withTarget` (`/Dest [sheet /XYZ null top null]`, or `/A /GoToR`). A kind
//     Stage 6 cannot draw refuses the report by its key (`error.pdf.appearanceUnsupported`), before anything is made.
//   * The payload -- catalog 1, node 2, the sheets 3 ... in order, then every other object -- is BUILT by
//     `DocumentAssembler` and VERIFIED against it as an imposition's is.
//
// REFUSED by key, with nothing made: `error.report.badSpec` (no sheet, more than `core::kMaxReportSheets`, a sheet of no
// size, a page or an appearance position the source does not hold), `error.report.pageUnsupported` (a page whose box or
// content a form cannot carry: its number and what was met), the copier's, the layout's and the verify's.
//
// PORTABLE, in `rawpage_ops`: no engine -- `portable-asan` builds it, and `qpdf --check`s what `tst_commentsummary` keeps.

#ifndef RAWPAGE_PDF_OPS_REPORTBUILDER_H
#define RAWPAGE_PDF_OPS_REPORTBUILDER_H

#include "core/Result.h"
#include "core/doc/Report.h"

#include <string>
#include <string_view>

namespace rawpage::pdf::cos {
class XrefTable;
}

namespace rawpage::pdf::ops {

struct PageWalk;

class ReportBuilder {
public:
    struct Payload {
        std::string pdf;                 // catalog 1, node 2, the sheets from 3 -- not yet built
        int pagesPlaced = 0;
        int appearancesDrawn = 0;
        int appearancesMissing = 0;
        int annotationsWritten = 0;      // T18: the sheets' own annotations
        int linksWritten = 0;
    };

    // `spec` over `source` (walked as `walk`) -- the payload, not built.
    static core::Result<Payload> payload(cos::XrefTable& source, const PageWalk& walk, const core::ReportSpec& spec);

    // The payload built and verified, as a new document. `idSeed` is folded into its `/ID`; the caller makes it unique.
    static core::Result<core::ReportDocument> build(cos::XrefTable& source, const PageWalk& walk, const core::ReportSpec& spec,
                                                    std::string_view idSeed);
};

} // namespace rawpage::pdf::ops

#endif // RAWPAGE_PDF_OPS_REPORTBUILDER_H
