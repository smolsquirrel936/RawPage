// pdf/cos/Linearizer -- a whole file written again LINEARIZED, ISO 32000-1 Annex F. Stage 8 T4, decision D8-5
// (`Stage8-SaveExport-Plan.md` §3.1), judged by `qpdf --check-linearization` (guide A-27), never by our own reader:
// a reader with the whole file ignores the hint tables, so tables of zeros would pass every test of ours.
//
// -------------------------------------------------------------------------------------------
// WHAT IT WRITES, IN FILE ORDER (Annex F.2, and the order qpdf's check recomputes)
// -------------------------------------------------------------------------------------------
//   1. The header, the linearization dictionary -- the file's FIRST object, its numbers padded to a fixed width so
//      that one pass fixes every offset -- and the first-page cross-reference section with its trailer (`/Prev` the
//      main section).
//   4. The catalog and what opening the document needs: everything only `/ViewerPreferences`, `/PageMode`,
//      `/Threads`, `/OpenAction` or `/AcroForm` reaches.
//   5. The primary hint stream: the page offset table, the shared object table, and an outline table whenever the
//      catalog has `/Outlines`.
//   6. The first page: its page object, what only it reaches, what it shares with others, and the outlines when
//      `/PageMode /UseOutlines` shows them first.
//   7. Every other page in order, each page object followed by what only that page reaches.
//   8. What several later pages share.
//   9. The rest: the page tree, thumbnails, the outlines when not shown first, everything else.
//  11. The main cross-reference section covering 0 to the first-page section, and `startxref` naming the FIRST one.
//
// WHY ITS RULES ARE qpdf's. `--check-linearization` does not read a layout and approve it: it rebuilds the parts from
// the written file -- which object is used by which page, walking from each page without entering another page or its
// `/Parent`, from each catalog key and from the trailer -- and compares the hint tables with what it computed, counting
// a page's objects as CONSECUTIVE NUMBERS from its page object. So the numbering here is that of the file order, page
// by page, and the categories are qpdf's own (`QPDF::calculateLinearizationData`). An object that nothing but a skipped
// page reaches -- an orphan page dictionary an annotation names -- has no part, and goes last.
//
// WHAT IT CHANGES BESIDES NUMBERS, so a hint table is about the file it is in (`FullRewrite::adjusted` lists them):
//   * **Inherited page attributes are pushed down.** `/MediaBox`, `/CropBox`, `/Resources` and `/Rotate` on a page
//     tree node are written on each page below it that lacks them, and taken off the node -- what every page reads
//     is unchanged (ISO 32000-1 7.7.3.4), and a node that still holds one is a file qpdf's check refuses outright.
//   * **A page without `/Type /Page`**, or a node without `/Type /Pages`, gets it; the check would type them so in
//     memory and then disagree with its own counts.
//   * Every object at generation 0, a dangling reference `null` -- `WritePlan`'s renumbering, which this always does.
//
// WITH `objectStreams` (D8-4, "together"): every object that may be packed -- never the catalog, a page, a stream or a
// signature dictionary -- goes into object streams grouped by the part it belongs to, and both sections are
// cross-reference streams, the first-page one uncompressed so that its length is known before the offsets are. A
// stream counts as one object wherever a page's objects are counted, which is how qpdf counts it.
//
// REFUSED, nothing produced: what `FullWriter` refuses; a version outside 14 ... 17 and not 0; a document with no page
// (`error.pdf.linearizeNoPages`); a page tree whose leaves are not each named once (`error.pdf.pageTreeDamaged`); and a
// document Annex F cannot lay out as this writer does (`error.pdf.linearizeUnsupported`, with why): a direct `/Outlines`
// dictionary, or a page something other than its own place in the tree uses as a catalog key.
//
// PORTABLE (`pdf/cos/` by rule): std C++ and QtCore's hash, built by `portable-asan` and `portable-fuzz`.

#ifndef RAWPAGE_PDF_COS_LINEARIZER_H
#define RAWPAGE_PDF_COS_LINEARIZER_H

#include "core/Result.h"
#include "pdf/cos/FullWriter.h"
#include "pdf/cos/WritePlan.h"

#include <string_view>

namespace rawpage::pdf::cos {

class XrefTable;

class Linearizer {
public:
    // `table` loaded over exactly `source`. `options.renumber` is implied; `objectStreams` and `version` as
    // `FullWriter` reads them. The result's `renumbered` maps every source number written to its new one.
    static core::Result<FullRewrite> write(std::string_view source, XrefTable& table, const WriteOptions& options);
};

} // namespace rawpage::pdf::cos

#endif // RAWPAGE_PDF_COS_LINEARIZER_H
