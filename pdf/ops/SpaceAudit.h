// pdf/ops/SpaceAudit -- where a file's bytes are, every byte to one category and the sum the file's size. Stage 8 T7,
// decision D8-13 (`Stage8-SaveExport-Plan.md` §3.4; guide A-45, A-46). The categories are `core/doc/SpaceAudit.h`'s.
//
// -------------------------------------------------------------------------------------------
// WHICH BYTES ARE AN OBJECT'S
// -------------------------------------------------------------------------------------------
// An object is its bytes from `N G obj` to the line end after `endobj` -- the rule `corpus/make-export.py` labelled
// `dead-weight.pdf` by. They are found by reading the file, not only the table: every `N G obj` at a line's start that
// parses, and every offset the cross-reference table names, in file order, each claiming its bytes unless an earlier
// one already has them -- so a header inside a stream's data, which lies inside that stream's bytes, claims nothing,
// and no byte is counted twice. Every byte no object claims is the file's structure. The sum is the size BY
// CONSTRUCTION; what a case checks is that each object went where it belongs (A-46).
//
// An object found in the file is then one of:
//   * **current** -- the table places this number here: its category below;
//   * **superseded** -- the table has this number elsewhere, or free: an earlier revision's;
//   * **unreachable** -- current, or named by no table at all, and reached by nothing from the trailer;
//   * **file structure** -- a cross-reference stream, a linearization dictionary and its hint stream.
// An OBJECT STREAM is not a category of its own: its bytes are divided among the objects it holds, each by its share of
// the decoded length (largest remainder, so the shares sum to the stream's length), and each share goes where its
// object goes -- the table placing it in this stream at this index, or else superseded. A stream that does not decode
// is the file's structure: nothing can say whose its bytes are.
//
// -------------------------------------------------------------------------------------------
// WHICH CATEGORY AN OBJECT IS -- by how it is reached
// -------------------------------------------------------------------------------------------
// Some objects are fixed by what they ARE: the catalog, every page-tree node and page (`Other`), the trailer's Info
// dictionary (`Metadata`), and every annotation a page lists (`FormFields` for a widget, else `Annotations`). A reference
// to one of them from anywhere else -- a bookmark's destination, a structure element's `/Pg`, a reply's `/IRT` -- gives
// it nothing: those are pointers, not ownership. Every other object takes the category of what reaches it, except where
// the reference itself says what it is: an image XObject is `Images`; a font dictionary `Fonts`; an `/ICCBased` array and
// its profile, and an output intent's profile, `ColourProfiles`; a JavaScript action or `/JS` `Scripts`; a page's
// `/Contents` and `/Resources` `PageContent`; `/Thumb` `Thumbnails`; `/Metadata` `Metadata`; `/EmbeddedFiles`, `/EF`,
// `/AF` and `/FS` `Attachments`; `/StructTreeRoot` `StructureTree`; `/Outlines`, `/Dests`, `/PageLabels`, `/Threads`
// `Navigation`; `/AcroForm` `FormFields`. An object two categories reach is the FIRST's in D8-13's order. Last, anything
// the trailer reaches only through a pointer -- a field reached only by a widget's `/Parent` -- takes the category of
// what pointed at it, so `Unreachable` is exactly what nothing reaches.
//
// TWO READINGS (D8-13): `read` takes a file as it is -- on disk, or as a save would write it; `DocumentRewriter::Source`
// also audits the plain copy it would write, which has no superseded or unreachable byte.
//
// PORTABLE, in `rawpage_ops`: no engine and no platform -- under `portable-asan`, and over every corpus file in A-45.

#ifndef RAWPAGE_PDF_OPS_SPACEAUDIT_H
#define RAWPAGE_PDF_OPS_SPACEAUDIT_H

#include "core/doc/SpaceAudit.h"

#include <map>
#include <string_view>

namespace rawpage::pdf::cos {
class XrefTable;
}

namespace rawpage::pdf::ops {

class SpaceAuditor {
public:
    // Never fails: a file nothing can open is every byte its structure (`opened` false).
    static core::SpaceAudit read(std::string_view file);

    // The category of every object the trailer reaches, by number -- the walk above, for `read` and for the optimizer's
    // and a case's own questions. Not const: fetching decodes object streams.
    static std::map<long long, core::SpaceCategory> categorize(cos::XrefTable& table);
};

} // namespace rawpage::pdf::ops

#endif // RAWPAGE_PDF_OPS_SPACEAUDIT_H
