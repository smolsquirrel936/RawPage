// core/export/DocxWriter -- a flow document as a Word document, `.docx` (Office Open XML, ISO/IEC 29500 transitional).
// Stage 8 T15 (`Stage8-SaveExport-Plan.md` D8-27, D8-28; guide A-87, A-90, A-91). The FIRST-PARTY candidate for Word:
// T15 scores it against Word's own conversion (`platform/win/WinOfficeBridge`) by the same scorer on the same files, and
// §3.2's rule chooses.
//
// THE PACKAGE (`OpcPackage`), and nothing else in it: `[Content_Types].xml`; `_rels/.rels`; `docProps/core.xml` (the
// title, and NO date -- a date would make two exports of one document differ) and `docProps/app.xml`; `word/document.xml`;
// `word/styles.xml`; `word/settings.xml` (compatibility mode 15, so Word does not open it in Compatibility Mode);
// `word/numbering.xml` when there is a list; `word/media/imageN.jpeg` or `.png`, one for each picture, STORED; and the
// document's relationships. No macro, no theme, no font table, no external relationship but a link a person can follow
// (`FlowBuilder::isKeptAddress`) -- D8-28's "minimal".
//
// WHAT EACH BLOCK BECOMES: a paragraph `w:p`, its runs `w:r` with their face, size, weight and slant written on the run
// -- never left to a style, so what the run says is what Word shows; a heading the same with the built-in style
// `Heading1` ... `Heading6`, whose outline level is Word's heading level; a list item a paragraph with `w:numPr` over a
// numbering definition of its own for each list as it runs, bullet, decimal, letter or roman as its marker counts
// (`FlowListStyle`); a table `w:tbl` on a grid of equal columns, a span `w:gridSpan` across and `w:vMerge` down, every
// place on the grid a cell, ruled with single borders where the page ruled it; a picture an inline drawing of its own
// pixels at the size it was drawn, narrowed to the text's width when it is wider; a link `w:hyperlink` over a
// relationship of its own; a page break `w:pageBreakBefore` on the next paragraph, or a paragraph of its own before a
// table. Right-to-left text is a `w:bidi` paragraph. The paper is the first page's size, with 2 cm margins as RTF's.
//
// XML 1.0 CANNOT HOLD every character a run can: a control character is dropped, a TAB is `w:tab`, a line break `w:br`,
// a lone surrogate half dropped. The placeholder U+FFFD is a character like any other.

#ifndef RAWPAGE_CORE_EXPORT_DOCXWRITER_H
#define RAWPAGE_CORE_EXPORT_DOCXWRITER_H

#include "core/Result.h"
#include "core/export/FlowDocument.h"
#include "core/export/OpcPackage.h"

#include <string>

namespace rawpage::core {

class DocxWriter {
public:
    // The package's bytes; refused only as `OpcPackage::bytes` refuses (`error.export.packageTooLarge`).
    static Result<std::string> write(const FlowDocument& flow);
    // The parts before they are zipped: what `write` zips, and what a case reads.
    static OpcPackage package(const FlowDocument& flow);

    // Text as XML character data or an attribute's value: `&`, `<`, `>` and `"` escaped, what XML 1.0 cannot hold
    // dropped, UTF-8.
    static std::string escaped(const QString& text);
};

} // namespace rawpage::core

#endif // RAWPAGE_CORE_EXPORT_DOCXWRITER_H
