// core/export/HtmlWriter -- a flow document as ONE HTML FILE that stands by itself. Stage 8 T14
// (`Stage8-SaveExport-Plan.md` D8-26; guide A-85).
//
// TWO FORMS, asked each time: the pictures INSIDE the file, as `data:` addresses -- one file to send -- or BESIDE it, in a
// folder named after it (`<name>_files`), each picture a file there, named in order (`picture-001.jpg`), the file
// pointing at them by relative address. Nothing else is ever referred to: no style sheet, no font, no script.
//
// WHAT IS NEVER WRITTEN, and why it is the S1 of this file (the guide's A-85): a SCRIPT. No `<script>`, no event
// attribute, no `javascript:` address -- a link is written only for a web, mail or FTP address
// (`FlowBuilder::isKeptAddress`). Every string the document holds is ESCAPED where it goes -- `&`, `<`, `>`, `"` and
// `'` -- so a document whose text is `<script>alert(1)</script>` is shown as that text. A control character, which HTML
// does not allow, is left out; U+FFFD, the placeholder for a glyph with no Unicode, is kept.
//
// WHAT EACH BLOCK BECOMES: a heading `<h1>` ... `<h6>`; a paragraph `<p>`; list items one `<ul>` or `<ol>` while they
// run -- an ordered one starting where its first marker counts from; a table `<table>` with `colspan` and `rowspan`,
// ruled when the page ruled it; a picture `<figure><img>` at the size it was drawn, its own pixels inside. A run is
// `<b>`, `<i>` and a `<span>` with its size in points where it differs from its block's, a link `<a href>` around it.
// Right-to-left text says `dir="rtl"`. The document is UTF-8 and says so; every element is closed.

#ifndef RAWPAGE_CORE_EXPORT_HTMLWRITER_H
#define RAWPAGE_CORE_EXPORT_HTMLWRITER_H

#include "core/export/FlowDocument.h"

namespace rawpage::core {

class HtmlWriter {
public:
    enum class Pictures { Inside, Beside };

    // `folder` names the folder beside the file for `Beside`: `<stem>_files`, by `folderFor`.
    static FlowFiles write(const FlowDocument& flow, Pictures pictures, const QString& folder = {});
    static QString folderFor(const QString& stem) { return stem + QStringLiteral("_files"); }

    // Text made safe for an element or a quoted attribute.
    static QString escaped(const QString& text);
};

} // namespace rawpage::core

#endif // RAWPAGE_CORE_EXPORT_HTMLWRITER_H
