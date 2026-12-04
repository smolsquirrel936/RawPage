// pdf/render/PatternCells -- how large a page's tiling-pattern cells are drawn, for the margin `PdfiumRasterizer` draws a
// region with. Stage 8 guide I-11 (`Stage8-SaveExport-Testing-Guide.md` §8).
//
// WHY THE RASTERIZER MUST KNOW. PDFium lays a tiling pattern out in one of two ways, by whether its cell fits the part of
// the painted object a region cuts: the cell drawn once and stamped at whole pixels, or the cell's content drawn again at
// each place. The two do not line up, so a tile that cut a patterned rectangle thin drew it out of step with the tile
// beside it. Drawn with a cell's size more each side, every region stamps.
//
// PDFium says nothing of a page's patterns, so this asks `pdf/ops/ContentWalker`, over the bytes the document was opened
// from and the cross-reference table the open has just read them with. IN TWO STEPS, because nearly no document has one:
// which pages DECLARE a pattern is read from their resources at open, 1 microsecond a page and 30 where it has ten comments
// (measured 2026-12-04), and when none does nothing is kept, not the table either. A page that does is walked when it is
// first drawn, as the engine parses it then.
//
// WHAT IT DOES NOT KNOW: a page that came into the document since it was opened (inserted from another), until it is opened
// again; an ENCRYPTED document, whose streams `pdf/cos/` cannot read before Stage 10; and what a page not read to its end
// may still hold. Such a page is drawn with the margin every region has.
//
// `of` FROM ANY THREAD, under a lock of its own and never the engine's: walking a page here is no PDFium call, and the
// engine's queue does not wait behind it.

#ifndef RAWPAGE_PDF_RENDER_PATTERNCELLS_H
#define RAWPAGE_PDF_RENDER_PATTERNCELLS_H

#include <QByteArray>

#include <map>
#include <memory>
#include <mutex>

namespace rawpage::pdf::cos {
class XrefTable;
}

namespace rawpage::pdf::render {

// In points, in the page's own space, before its /Rotate. Zero where there is none.
struct PatternCell {
    double width = 0.0;
    double height = 0.0;
};

class PatternCells {
public:
    // `table` was read from `bytes` and is taken. Null where no page declares a tiling pattern.
    static std::unique_ptr<PatternCells> of(QByteArray bytes, cos::XrefTable&& table);
    ~PatternCells();
    PatternCells(const PatternCells&) = delete;
    PatternCells& operator=(const PatternCells&) = delete;

    // The largest cell the page at `index` of those bytes paints with. Negative, or past the end: none.
    PatternCell cellOf(int index);

private:
    PatternCells();

    std::mutex mutex_;
    QByteArray bytes_;                          // what the table points into
    std::unique_ptr<cos::XrefTable> table_;
    std::map<int, long long> declaring_;        // page index -> its object, those not walked yet
    std::map<int, PatternCell> known_;
};

} // namespace rawpage::pdf::render

#endif // RAWPAGE_PDF_RENDER_PATTERNCELLS_H
