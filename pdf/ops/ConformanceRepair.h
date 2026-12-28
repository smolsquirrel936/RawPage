// pdf/ops/ConformanceRepair -- what a CONFORMING COPY changes so that it can claim PDF/A-1b, 2b, 3b, PDF/X-1a or X-4,
// and the claim itself. Stage 8 T11, decision D8-19 (`Stage8-SaveExport-Plan.md` §3.5; guide A-65 ... A-69), run by
// `pdf/ops/DocumentRewriter` (D8-3) as passes of the one pipeline. Nothing here writes a file or touches an open
// document; each change is an object replaced or added in one `cos::ObjectDelta`, and each is a report entry
// (`core/doc/Rewrite.h` lists the keys).
//
// -------------------------------------------------------------------------------------------
// THE CLAIM IS THE LAST THING WRITTEN (D8-19's why: what makes a false one impossible by construction)
// -------------------------------------------------------------------------------------------
// `DocumentRewriter` runs, in order: T8's font pass with `embedMissing` and T7's clean-up with `lzwAlways` (the fonts
// and the LZW filter, `pdf/ops/OptimizeOps`); `FlattenOps::flattenTransparentPages` where the target forbids
// transparency (D8-12); `run` below; the writer -- no object stream for PDF/A-1b or X-1a. Then
// `pdf/ops/ConformanceChecker` reads the WRITTEN file, and only when nothing is left but the identification's absence
// does `identify` write it, the writer write again, and the checker read that file: it conforms, or no claim is made.
// A copy with anything left claims nothing, and the person is told what is left.
//
// -------------------------------------------------------------------------------------------
// `run` -- THE REPAIRS, each where the target's rule asks for it (`pdf/ops/ConformanceRules.def`)
// -------------------------------------------------------------------------------------------
//   * THE PAGE TREE (every target; guide I-26, from what veraPDF could not read): a tree the check refuses -- a loop,
//     a `/Count` or a `/Parent` wrong (`ConformanceChecker::pageTreeFault`) -- written again FLAT, its root node
//     listing every page `PageOps::walk` found in its order, each page holding the `/Resources`, `/MediaBox`,
//     `/CropBox` and `/Rotate` it inherited down the path the walk took (`changed pageTree`). A sound tree is kept.
//   * A PAGE'S OWN RESOURCES (parts 2 and 3; guide I-26): a page with content and none of its own is given what it
//     inherits, or an empty dictionary (`added resources`) -- ISO 19005-2 6.2.2 counts only its own.
//   * LAYER CONFIGURATIONS (parts 2 and 3; guide I-26): `/D` and each `/Configs` entry named where it is not, or not
//     uniquely (`added optionalContent Name`); its `/AS` taken out; its `/Order` given every group it does not list.
//   * METADATA (every PDF/A target, X-4): the XMP packet made to agree with the Info dictionary -- edited in place by
//     span where there is one that parses (`core/doc/XmpPacket::withValues`, every unknown schema kept), written new
//     where there is none or it is malformed -- and written UNFILTERED (ISO 19005-1 6.7.2). An Info date that does
//     not read as a date is taken out of the Info dictionary (`changed date`): it can agree with nothing. In a PDF/A
//     copy, a property of a predefined schema that the schema does not define -- `pdf:Trapped` -- is taken out
//     (`removed metadata Trapped`; guide I-26), unless an extension schema in the packet describes its namespace.
//     A predefined property written as plain text where its schema asks for a list is written as that list of one
//     (`changed metadata language`; guide I-45) -- `dc:language="en"`, as Canva writes it.
//     In part 1, an Info entry that is there and empty is taken out (`removed empty Title`; guide I-46): it has no
//     counterpart in the packet, which part 1 asks of every entry.
//   * A SUBSET Type 1 FONT's `/CharSet` (PDF/A; guide I-47) written as its program's glyphs where the part asks for it or
//     the one there is wrong (`changed CharSet ABCDEF+Name`); in parts 2 and 3, one over a program that does not read is
//     taken out.
//   * WHAT A FILE SAYS OF PDF/UA (PDF/A; guide I-44): `pdfuaid:part`, `amd`, `corr` and `rev`, a schema no part of PDF/A
//     defines, DESCRIBED in the packet where nothing describes it (`added metadata PDF/UA description`), so the label is
//     kept. Only properties of ISO 14289's own, written as the type the description gives them; any other is left for
//     the check. **In a copy with a page drawn as a picture the label is TAKEN OUT instead** (`removed claim PDF/UA`):
//     that page's content carries no tag any more, so the label would be false. Whether the label was true of the
//     source is not judged.
//   * THE OUTPUT INTENT (PDF/A): a `GTS_PDFA1` intent. One the document has is kept; one sharing the profile of the
//     document's own intent where it has another (`intent shared`), so every intent names the SAME profile; else the
//     generated sRGB profile (`intent sRGB`, D8-34, `pdf/ops/SrgbProfile.inc`). A document that paints with DeviceCMYK
//     then breaks `deviceColourMismatch`, which nothing here rewrites (Stage 10's).
//   * ACTIONS (PDF/A): every action a part forbids taken out of its chain -- the open action, a link's `/A` (the link
//     stays), an outline item's, a trigger's -- and the `/JavaScript` name tree; `/AA` taken off the catalog, the
//     widgets and the fields (every part), and the pages (parts 2 and 3). What a part forbids is veraPDF's reading
//     since Stage 9 guide I-02: every type but GoTo, GoToR, GoToE, Thread, URI, SubmitForm and the four page moves.
//   * FORMS (PDF/A; Stage 9 guide I-02): a widget's `/A` taken out whole, an admitted action too (`widgetAction <S>`); a
//     button whose normal appearance is one stream given it as a set of one state, named by its `/AS` or `/Off`, with
//     `/AS` choosing it (`buttonAppearance <state>`) -- the same stream drawn; in parts 2 and 3 the form's `/XFA` and
//     the catalog's `/NeedsRendering` taken out (`xfa`, `needsRendering`).
//   * ANNOTATIONS (PDF/A): a subtype the part does not admit is removed with its pop-up (`annotation`). The flags: an
//     annotation that is shown NOWHERE -- hidden, or not printed and not viewed -- is removed (`hidden`), so the page
//     shows what it showed; any other gets Print and loses Hidden, Invisible and NoView (ToggleNoView too in parts 2
//     and 3: `flags`) -- so a comment that was on screen and not on paper now prints. An appearance dictionary keeps
//     `/N` alone (`appearance D`). `/NeedAppearances` true is taken out only where every widget has its appearance.
//     In part 1 a widget of NO size with no appearance -- a signature's -- is given an empty one (`added appearance
//     Widget`; guide I-26): it shows nothing either way. One with a size and none is left for the check.
//   * ATTACHMENTS: none in part 1 (the `/EmbeddedFiles` tree, `/AF`, and FileAttachment annotations by subtype); in
//     part 2 those that do not themselves claim PDF/A-1 or -2 (`attachment`); in part 3 each kept, given
//     `/AFRelationship /Unspecified`, `/F` and `/UF` from each other and a `/Subtype` where it lacks them
//     (`relationship`), and listed in the catalog's `/AF` -- the tree's, and since guide I-26 a FileAttachment
//     annotation's too, one written inside the annotation first made an object of its own (`relationship FS`).
//   * IMAGES: `/Interpolate` true taken off (`interpolate`); `/Alternates` (`alternates`). Neither changes a pixel
//     PDFium draws.
//   * A PAGE GROUP alone (part 1, X-1a): a page whose only transparency is its own `/Group` loses it -- with nothing
//     transparent on the page it composes nothing.
//   * PDF/X: `/Trapped /False` where the document says neither True nor False (`trapped False`) -- in the Info
//     dictionary for X-1a, and in the packet too for X-4 -- and a `/TrimBox` equal to the crop box on every page with
//     neither a trim nor an art box (`trimBox`); X-4's `xmpMM:DocumentID`, `VersionID` and `RenditionClass`. **The PDF/X
//     output intent is not written**: a printing condition is the printer's, not ours to invent; a document without
//     one is left with `outputIntentX`.
// What is NOT repaired is left for the check to report: optional content (part 1), a transfer function, a rendering
// intent of no known name, an unknown operator, PostScript, an external stream, a font no face could be found for or
// whose face's widths differ, a TrueType font's encoding, a code a font draws with no glyph, JPEG 2000 data, an
// annotation with no appearance, `/CA` in part 1, a device colour the intent does not match, a packet property of a
// schema neither predefined nor described (but PDF/UA's), and every colour PDF/X-1a forbids (D8-19: *"refused with the list"*).
//
// `identify` writes the claim: `pdfaid:part` and `pdfaid:conformance B` (PDF/A); `/GTS_PDFXVersion (PDF/X-1a:2003)` in
// the Info dictionary (X-1a, ISO 15930-4's form); `pdfxid:GTS_PDFXVersion` and the Info key (X-4).
//
// A CLAIM THE SOURCE MADE IS NOT THE COPY'S: `run` takes every identification out first -- `pdfaid:*`, `pdfxid:*`, the
// Info dictionary's `/GTS_PDFXVersion` and `/GTS_PDFXConformance` -- whatever the target, so a copy that cannot claim
// carries no claim of the file it came from (guide A-65's first run found that, a bad fixture's copy claiming part 1).
//
// PORTABLE, in `rawpage_ops`: no engine and no platform.

#ifndef RAWPAGE_PDF_OPS_CONFORMANCEREPAIR_H
#define RAWPAGE_PDF_OPS_CONFORMANCEREPAIR_H

#include "core/Result.h"
#include "core/doc/ConformanceTarget.h"
#include "core/doc/Rewrite.h"
#include "pdf/cos/IncrementalWriter.h"
#include "pdf/cos/XrefTable.h"

#include <string>
#include <string_view>
#include <vector>

namespace rawpage::pdf::ops {

class ConformanceRepair {
public:
    // The repairs `target` asks for, into `delta` (which must be empty), each stated in `entries`. `pagesDrawn`: a page of
    // this copy was drawn as a picture (`FlattenOps::flattenTransparentPages`, run before).
    static core::Status run(cos::XrefTable& table, core::ConformanceTarget target, cos::ObjectDelta& delta,
                            std::vector<core::RewriteEntry>& entries, bool pagesDrawn = false);

    // The claim, into `delta` (which must be empty). Refused by key where the packet cannot take it
    // (`error.xmp.notEditable`) -- the copy then claims nothing.
    static core::Status identify(cos::XrefTable& table, core::ConformanceTarget target, cos::ObjectDelta& delta,
                                 std::vector<core::RewriteEntry>& entries);

    // The sRGB profile an added intent embeds (D8-34): `corpus/iccenc.py`'s, byte for byte.
    static std::string_view srgbProfile();

    // THE TEST SEAM (guide A-66): a repair named here is not made -- `metadata`, `intent`, `actions`, `annotations`,
    // `attachments`, `images`, `pageGroup`, `trapped`, `trimBox`, `xmpIdentifiers`, and guide I-26's `pageTree`,
    // `pageResources`, `optionalContent`, `fieldAppearance`, `xmpProperties`, guide I-44's `pdfUa`, I-45's `xmpValues`, I-46's `emptyInfo` and I-47's `charSets`,
    // and Stage 9 guide I-02's `widgetAction`, `buttonAppearance` and `xfa`. Process-wide, empty in the product; every
    // case that sets it clears it.
    static void setSkippedForTesting(std::vector<std::string> repairs);
};

} // namespace rawpage::pdf::ops

#endif // RAWPAGE_PDF_OPS_CONFORMANCEREPAIR_H
