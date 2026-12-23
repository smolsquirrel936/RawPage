// core/export/PptxWriter -- a flow document's pages as a PowerPoint presentation, `.pptx` (Office Open XML
// PresentationML, ISO/IEC 29500 transitional). Stage 8 T16 (`Stage8-SaveExport-Plan.md` D8-27, D8-28; guide A-91, A-93).
// PowerPoint opens no PDF (Q7), so this is the ONLY engine for PowerPoint, and guide §3.2's PowerPoint row holds it alone.
//
// ONE SLIDE PER PAGE, each laid as the page is shown:
//   * BEHIND, the page's own picture WITHOUT ITS TEXT (`FlowLayoutPage::backdrop`, `RewriteSource::pageBackdrops`) -- so
//     no glyph a box holds is also in the picture under it, and a box moved shows no ghost of itself (guide A-93);
//   * OVER IT, EACH PIECE OF EACH LINE A TEXT BOX (`FlowLayoutPage::lines`, `FlowLine::pieces`): its text, its line's
//     size, face, weight and slant, the box's left edge at the piece's and its baseline on the line's -- a line cut where
//     the page leaves a wide gap, so a bullet stands apart from its item and a table's cells in their columns, and a
//     person can move or retype any of them. A vertical line is one box whose text runs top to bottom (`vert="eaVert"`).
//     The text is black: the flow keeps no colour.
// A PAGE THAT IS TURNED (`/Rotate`) is shown turned: the picture as shown, and each box turned with the page about its
// own centre (`rot`), its centre where the line's is on the page as shown.
//
// THE SLIDE SIZE is the first page's, as shown -- a presentation has one -- bounded to what PowerPoint takes (1 to 56
// inches). A page of another size or shape is scaled to fit the slide, centred, its boxes and their type with it.
//
// WHERE A BOX'S BASELINE FALLS: a box has no insets, one paragraph at an EXACT line spacing of its type's size, and its
// top is set `kBaselineDrop` of that size above the line's baseline -- the fraction of an exact line pitch at which
// PowerPoint puts the first baseline, MEASURED in the real PowerPoint (guide A-93), not derived.
//
// THE PACKAGE (`OpcPackage`, D8-28's deterministic and minimal): `[Content_Types].xml`, `_rels/.rels`, `docProps/core.xml`
// (the title, no date) and `docProps/app.xml`, `ppt/presentation.xml`, `ppt/presProps.xml`, `ppt/viewProps.xml`,
// `ppt/tableStyles.xml`, one slide master, one blank layout and one theme, `ppt/slides/slideN.xml`, `ppt/media/imageN.jpeg`
// STORED, and their relationships. No macro, no external target, no font embedded.

#ifndef RAWPAGE_CORE_EXPORT_PPTXWRITER_H
#define RAWPAGE_CORE_EXPORT_PPTXWRITER_H

#include "core/Result.h"
#include "core/export/FlowDocument.h"
#include "core/export/OpcPackage.h"

#include <string>

namespace rawpage::core {

class PptxWriter {
public:
    // See the header: the first baseline's depth below a box's top, as a fraction of its exact line pitch.
    static constexpr double kBaselineDrop = 0.8;
    // A slide's sides, in points: PowerPoint's own bounds.
    static constexpr double kMinSide = 72.0;
    static constexpr double kMaxSide = 4032.0;

    struct Written {
        std::string bytes;
        int slides = 0;
        int boxes = 0;
        int backdrops = 0;   // slides with the page's picture behind
    };

    // Refused only as `OpcPackage::bytes` refuses (`error.export.packageTooLarge`).
    static Result<Written> write(const FlowDocument& flow);
    static OpcPackage package(const FlowDocument& flow, Written* said = nullptr);

    // A page's size as shown, in points: its box with a quarter turn's sides swapped.
    static PdfSize shownSize(const FlowLayoutPage& page);
    // The slide's size for `flow`, in points.
    static PdfSize slideSize(const FlowDocument& flow);
};

} // namespace rawpage::core

#endif // RAWPAGE_CORE_EXPORT_PPTXWRITER_H
