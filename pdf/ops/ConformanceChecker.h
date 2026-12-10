// pdf/ops/ConformanceChecker -- is this file PDF/A-1b, 2b, 3b, PDF/X-1a or X-4, and where is it not. Stage 8 T10,
// decision D8-18 (`Stage8-SaveExport-Plan.md` §3.5; guide A-61 ... A-64). The rules are a TABLE,
// `pdf/ops/ConformanceRules.def`; the answer is `core/doc/Conformance.h`'s.
//
// -------------------------------------------------------------------------------------------
// WHAT IT READS -- and it reads, it does not ask PDFium
// -------------------------------------------------------------------------------------------
// The first-party reader (`cos::openWithRepair`) and D8-6's walk of every page (`ContentWalker`), and nothing else:
//   * **The file's bytes** -- the header at offset 0 and its comment of four bytes above 127; what follows the last
//     `%%EOF` (one end-of-line marker at most); whether the cross-reference is a stream or anything is packed.
//   * **The trailer**: its `/ID`.
//   * **Every object the trailer reaches**, once each: a stream dictionary's `/F`, `/FFilter`, `/FDecodeParms` and an
//     LZW filter; an image's `/Interpolate`, `/Alternates` and `/Intent`; a PostScript XObject, or a form that is one by
//     `/Subtype2` or `/PS`; every extended graphics state a resource dictionary lists, for `/TR`, `/TR2` and `/RI`;
//     every file specification with an embedded file -- refused in part 1, its claim read in part 2 (the attached
//     PDF opened and its `pdfaid:part` read: 1 or 2), its relationship and names in part 3.
//   * **The catalog**: `/OCProperties`, `/AA`, `/AcroForm /NeedAppearances`, `/OutputIntents` -- the PDF/A intent's
//     profile and its `/N`, that every intent with a profile names the SAME profile, the PDF/X intent's identifier and
//     its profile where no registry names the condition; `/Names /JavaScript`.
//   * **The walk**: each page's colour spaces painted with (an Indexed, Separation or DeviceN one by its base too, a
//     `/DefaultRGB` one as what it is remapped to); what is transparent, by the object that made it so; each font shown,
//     whether it was ever DRAWN (render mode 3 is not), and its codes; operators nobody defines, inside `BX`/`EX` too;
//     the rendering intents `ri` names; inline images' filters and `/I`.
//   * **Each font shown**: its program embedded (`/FontFile`, `/FontFile2`, `/FontFile3`, a composite font's descendant's);
//     a TrueType font's `/Encoding` against its symbolic flag; and for a simple font whose program is an sfnt or a CFF,
//     every code shown: the advance of the glyph it draws -- mapped by T8's own reading (`simpleGlyphs`) -- against its
//     `/Widths` entry, to within one unit in a thousand (ISO 19005-1 6.3.6); a code that maps to several possible
//     glyphs is a fault only when NONE of them fits.
//   * **Annotations**, each page's `/Annots`: the subtype against each part's list; `/F` (printed, and not hidden,
//     invisible or no-view, part 2 and 3 adding toggle-no-view); `/CA` in part 1; an appearance dictionary with any
//     key but `/N`; in parts 2 and 3 an annotation with no normal appearance, but a pop-up, a link or one of no size.
//   * **Actions** wherever one is: the catalog's open action and `/AA`, each page's `/AA`, each annotation's `/A` and
//     `/AA`, the outline's, the form fields', each one's `/Next` -- by type: what each part forbids, and a named action
//     beyond the four page moves. `/AA` itself on the catalog, a widget or a field (part 1), and a page (parts 2, 3).
//   * **Metadata**, through `MetadataOps::read` and `core/doc/XmpPacket`: the catalog's packet; its `pdfaid:part` and
//     `pdfaid:conformance` (A or B in part 1; A, B or U in 2 and 3) -- **without a packet the identification is not
//     ALSO reported: `metadataMissing` says it** -- and in part 1 every Info entry against its XMP counterpart, dates as
//     instants (`core::Metadata::disagrees`). PDF/X-1a's `/GTS_PDFXVersion` and `/Trapped` in the Info dictionary,
//     X-4's `pdfxid:GTS_PDFXVersion`, `pdf:Trapped` and `xmpMM:DocumentID`, `VersionID`, `RenditionClass` in the packet;
//     and every page's `/TrimBox` or `/ArtBox`.
//
// -------------------------------------------------------------------------------------------
// WHAT IT ANSWERS
// -------------------------------------------------------------------------------------------
// FIVE REPORTS FROM ONE READ (`check`): the walk is what costs, and every target reads the same one. A finding names
// the targets it breaks -- a Caret annotation breaks part 1 and not part 2 -- and a report holds those its target's
// row admits. One violation per rule, object and context; at most `ConformanceReport::kMaxPerRule` listed per rule.
// The object is in the file's own numbering; the page is the first whose dictionary reaches it, not through another
// page, the page tree, a `/Parent` or a `/P` -- so a field's widgets on three pages do not lend the field the first.
//
// REFUSED, by key: a file the reader cannot open (`error.conformance.unreadable`); an ENCRYPTED file
// (`error.pdf.encrypted`) -- its streams cannot be read before Stage 10 (D2-6), and no target admits encryption; a
// file with no page tree the walk can follow (the walk's own refusal).
//
// A FILE READ BY REPAIR is checked as read, and its report says so (`repaired`): its cross-reference table is what
// the `syntax` row says is not checked.
//
// PORTABLE, in `rawpage_ops`: no engine and no platform -- `tst_conformance` runs it under `portable-asan` over every
// corpus file, and CI holds its verdicts beside veraPDF's (guide A-63).

#ifndef RAWPAGE_PDF_OPS_CONFORMANCECHECKER_H
#define RAWPAGE_PDF_OPS_CONFORMANCECHECKER_H

#include "core/Result.h"
#include "core/doc/Conformance.h"

#include <QString>

#include <string_view>
#include <vector>

namespace rawpage::pdf::ops {

enum class ConformanceRule {
#define RAWPAGE_CONFORMANCE_RULE(Enumerator, Id, Targets, ClauseA1, ClauseA23, Key) Enumerator,
#include "pdf/ops/ConformanceRules.def"
#undef RAWPAGE_CONFORMANCE_RULE
};

struct ConformanceRuleRow {
    ConformanceRule rule;
    std::string_view id;
    unsigned targets;              // `core::conformanceTargetBit`s
    std::string_view clauseA1;     // the section of ISO 19005-1
    std::string_view clauseA23;    // of ISO 19005-2 and -3
    std::string_view key;
};

class ConformanceChecker {
public:
    // The table's rows, in its order: the rules, and what is not checked.
    static const std::vector<ConformanceRuleRow>& rules();
    static const std::vector<ConformanceRuleRow>& unchecked();   // `rule` is meaningless there
    static const ConformanceRuleRow& row(ConformanceRule rule);

    // A row's clause for `target`: `ISO 19005-2 6.2.11.4.1`; a PDF/X target's standard alone (`ConformanceRules.def`).
    static QString clause(const ConformanceRuleRow& row, core::ConformanceTarget target);

    // Every target's report, from one read of `file` -- a whole file, as on disk or as a save would write it.
    static core::Result<core::ConformanceReports> check(std::string_view file);

    // Stage 8 T11: the lists the rules read, for `pdf/ops/ConformanceRepair` -- so what a conforming copy removes is
    // exactly what the check would report, read from one place. An annotation subtype `target` admits
    // (`annotationType`); an action type -- `named`, a named action's `/N` -- it admits (`forbiddenAction`). A PDF/X
    // target restricts neither.
    static bool annotationAdmitted(std::string_view subtype, core::ConformanceTarget target);
    static bool actionAdmitted(std::string_view kind, std::string_view named, core::ConformanceTarget target);
};

} // namespace rawpage::pdf::ops

#endif // RAWPAGE_PDF_OPS_CONFORMANCECHECKER_H
