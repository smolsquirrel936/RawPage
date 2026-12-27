// pdf/ops/FormReader -- the catalog's `/AcroForm`, read first-party into `core::FormModel`'s reading. Stage 9 T3,
// decision **D9-2** (`Stage9-Forms-Plan.md` §3.1).
//
// ===========================================================================================
// WHY FIRST-PARTY, WHEN PDFIUM READS FORMS
// ===========================================================================================
// Editing needs what PDFium's public API does not give: each field's object, its dictionary as written (an edit starts
// from it, D9-3), every trigger's script, `/CO`, and each page's `/Tabs`. We write through our own code, so we read
// the object we will rewrite through our own code. PDFium stays the renderer, and `core::FormModel::assess` holds the
// two readings to agree widget by widget; this reader exists to be compared, not trusted alone. It runs off the page
// walk `pdf/DocumentBackendImpl` already makes for every document -- no second parse.
//
// ===========================================================================================
// THE TREE, AS PDFIUM BUILDS IT
// ===========================================================================================
// Where ISO 32000-1 leaves a choice, this reader makes PDFium's (`CPDF_InteractiveForm::LoadField` and
// `AddTerminalField`), because the two readings are compared and a difference of convention would refuse a form that
// is not damaged:
//   * a node is TERMINAL when it has no `/Kids`, or when its FIRST kid has neither `/T` nor `/Kids` -- its kids are
//     then its widgets; otherwise each kid is a field node one level down;
//   * a widget is a kid -- or the terminal node itself, when it has no kids -- whose `/Subtype` is `/Widget`;
//   * the full name joins every non-empty `/T` from the root down, by dots;
//   * inheritable attributes (`/FT`, `/Ff`, `/V`, `/DV`, `/DA`, `/Q`, `/MaxLen`, `/Opt`) come from the nearest node
//     that writes them -- `/DA` and `/Q` from the form's own when none does.
// Where PDFium's reading and this one still differ on a damaged file -- PDFium follows `/Parent` for names and
// inherited values where this follows the descent; it keeps a field whose `/FT` comes from no nearer than its parent --
// the comparison sees it and the form is read-only, which is the purpose of the comparison.
//
// ===========================================================================================
// TOLERANT, BOUNDED, AND NEVER SILENT
// ===========================================================================================
// Nothing here fails. Each node is visited once, so a `/Kids` loop ends; the walk stops past `FormModel::kMaxFields`
// fields (counting every node and widget, so a tree of empty nodes is bounded too) and below `FormModel::kMaxDepth`
// levels; an action's `/Next` chain is followed at most `kMaxChain` deep. Each is a `core::FormNote`, and a model that
// stopped at a bound is read-only (`FormModel::fromReading`).

#ifndef RAWPAGE_PDF_OPS_FORMREADER_H
#define RAWPAGE_PDF_OPS_FORMREADER_H

#include "core/doc/FormModel.h"
#include "pdf/cos/XrefTable.h"
#include "pdf/ops/PageOps.h"

namespace rawpage::pdf::ops {

class FormReader {
public:
    static constexpr int kMaxChain = 64;

    // The form of `table`'s document, its widgets placed on the pages `walk` found. Never fails: a document with no
    // `/AcroForm` reads as an absent form with each page's `/Tabs`.
    static core::FormModel::Reading read(cos::XrefTable& table, const PageWalk& walk);
};

} // namespace rawpage::pdf::ops

#endif // RAWPAGE_PDF_OPS_FORMREADER_H
