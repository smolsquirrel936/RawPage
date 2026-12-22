// core/export/RtfWriter -- a flow document as RTF 1.9.1. Stage 8 T14 (`Stage8-SaveExport-Plan.md` D8-26, D8-27; guide
// A-86). RTF is one of the formats O1 decides at T15: this is the FIRST-PARTY candidate, and T15 scores it against Word's
// own conversion by the same scorer on the same files.
//
// THE BYTES ARE SEVEN-BIT. Every character past ASCII is `\uN?` -- N its UTF-16 unit as a signed 16-bit number, the
// two halves of a character past U+FFFF each their own, `?` what a reader that knows no Unicode shows (`\uc1`) -- and
// `\`, `{` and `}` are escaped. Groups balance: every `{` written is closed in the same function that opened it.
//
// WHAT EACH BLOCK BECOMES: a paragraph `\pard ... \par`, its runs `{\f \fs \b \i ...}`; a heading the same with
// `\outlinelevelN`, which Word reads as its heading level; a list item a real list -- `\lsN` over a `\listtable` entry of
// its own for each list as it runs, bullet, decimal, letter or roman as its marker counts, its marker written as
// `\listtext`; a table `\trowd` rows with `\cellx` edges at equal widths, a span `\clmgf`/`\clmrg` across and
// `\clvmgf`/`\clvmrg` down, ruled with single borders where the page ruled it; a picture `{\pict\jpegblip}` or
// `\pngblip`, its own pixels at the size it was drawn; a link a `HYPERLINK` field, written only for a web, mail or FTP
// address (`FlowBuilder::isKeptAddress`); a page break `\page`. The paper is the first page's size; right-to-left text
// is `\rtlpar` and right-aligned. Colour is not written: the flow holds none.

#ifndef RAWPAGE_CORE_EXPORT_RTFWRITER_H
#define RAWPAGE_CORE_EXPORT_RTFWRITER_H

#include "core/export/FlowDocument.h"

#include <string>

namespace rawpage::core {

class RtfWriter {
public:
    static std::string write(const FlowDocument& flow);

    // Text as RTF: seven-bit, `\`, `{` and `}` escaped, a TAB `\tab`, everything past ASCII `\uN?`.
    static std::string escaped(const QString& text);
};

} // namespace rawpage::core

#endif // RAWPAGE_CORE_EXPORT_RTFWRITER_H
