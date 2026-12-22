// core/export/TextWriter -- a flow document as PLAIN TEXT, in one of two modes. Stage 8 T14 (`Stage8-SaveExport-Plan.md`
// D8-26; guide A-84). One switch chooses the mode: `convertFrom/textLayoutPreserving`.
//
// READING ORDER (the default): what a person reads, a blank line between blocks -- a heading and a paragraph as their
// text, a list item behind its marker as written, a table a row to a line with its cells parted by TABs (a span's
// places left empty), a picture nothing. Page furniture is not in the flow (`FlowDocument::furnitureLeftOut`).
//
// LAYOUT KEPT: every line of every page where it stands, on a grid of characters, furniture included -- the page as it
// stands. A line's column is its left edge over the page's narrowest character: the width of the line whose characters
// are narrowest, so no line's text reaches past the place the next one on its row starts, and the lines of one column
// of the page start at one column of the text. A line that would still meet the one before it on its row starts one
// space after it. Rows are the lines' baselines; a gap between rows of more than a line and a half is one blank line,
// of more than three lines two. Pages are parted by a FORM FEED (U+000C), as `pdftotext -layout` parts them.
//
// THE BYTES: UTF-8, no byte-order mark; lines end CR LF, the Windows convention every editor here reads. An unmapped
// glyph is the placeholder U+FFFD (`FlowDocument::unmapped`). Right-to-left text is in its logical order.

#ifndef RAWPAGE_CORE_EXPORT_TEXTWRITER_H
#define RAWPAGE_CORE_EXPORT_TEXTWRITER_H

#include "core/export/FlowDocument.h"

#include <string>

namespace rawpage::core {

class TextWriter {
public:
    enum class Mode { ReadingOrder, Layout };

    static std::string write(const FlowDocument& flow, Mode mode);
};

} // namespace rawpage::core

#endif // RAWPAGE_CORE_EXPORT_TEXTWRITER_H
