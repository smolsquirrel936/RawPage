// core/doc/Permissions -- may this document be changed, and if not, why not. Stage 3 T4 builds the
// PRE-FLIGHT half; the permission bits of an encrypted document are Stage 10's (decision D3-7,
// `Stage3-Mutation-Plan.md` §3).
//
// ONE PREDICATE, `may(Operation)`, that every command asks before it runs -- `CommandJournal::run`
// asks it first (T5), so a refusal leaves no trace. Stage 10 adds the permission bits to the same
// predicate rather than threading a second check through every command.
//
// -------------------------------------------------------------------------------------------
// WHAT STAGE 3 REFUSES, each by its own catalog key
// -------------------------------------------------------------------------------------------
//   * `error.edit.encrypted` -- the first-party reader declines an encrypted document (D2-6), so
//     there is no object model to write through. Refused UP FRONT, not at Save: a user who rotates
//     twenty pages and is then told the file cannot be saved has lost the work by design.
//   * `error.edit.noPageMap` -- the first-party reader could not walk a page tree at all.
//   * `error.edit.pageCountDisagrees`, `error.edit.pageRotationDisagrees`,
//     `error.edit.pageSizeDisagrees` -- **the engine and the first-party reader read the pages
//     differently.** A rotation is applied to the object `pdf/ops/PageOps` calls page n and drawn by
//     the engine's page n; if those are not the same page, the product saves a rotation onto a page
//     nobody saw. Neither reader exposes an object number the other shares, so agreement is judged
//     on what distinguishes pages -- the count, and per index the rotation and the media box size --
//     which Stage 3 guide case A-29 measured as sufficient over the corpus, and which caught the one
//     corpus file the two read differently (`malformed/pages-loop.pdf`, guide issue I-07).
//   * `error.edit.notAssessed` -- a default-constructed value. Nothing is editable until a backend
//     has said it is.
//
// -------------------------------------------------------------------------------------------
// WHAT STAGE 6 ADDS: `Operation::Annotate`, AND A PAGE WHERE THE TWO READERS DISAGREE (D6-3)
// -------------------------------------------------------------------------------------------
// An annotation is edited through the first-party reading (`pdf/ops/AnnotationReader`) and drawn by
// the engine, so the two must read each page's `/Annots` alike -- the same number of entries, and per
// entry the same subtype and the same rectangle (within the engine's `float`). `assessAnnotations()`
// compares them PER PAGE, and a page where they differ is READ-ONLY for annotations, refused by
// `error.edit.annotationsDisagree` with that page named; the rest of the document stays editable. It is
// D3-7's rule one level down: a comment written onto the entry the first-party reader calls the third
// would otherwise land on an annotation the engine draws as something else.
//
// WHY THE ASSESSMENT IS HERE AND NOT IN THE BACKEND. The comparison is a domain rule -- which facts
// must agree, and how closely -- and `core/` owns domain rules (convention 11). The backend supplies
// both readers' facts and calls `assess()`; `tst_permissions` plants each disagreement with no engine
// linked at all.

// -------------------------------------------------------------------------------------------
// WHAT STAGE 8 ADDS: WHAT AN ENCRYPTED DOCUMENT PERMITS A READER (D8-25)
// -------------------------------------------------------------------------------------------
// `DocumentRights`: the three facts of ISO 32000-1 Table 22 a reader must honour before Stage 10 enforces the rest --
// print (bit 3), print at full quality (bit 12) and copy or otherwise extract text and graphics (bit 5). The ENGINE
// reads them (`FPDF_GetDocPermissions`, which answers everything allowed for a document opened with its owner password
// and for one not encrypted at all), the backend sets them at open, and they are kept whatever the document's edits
// are refused for -- an encrypted document is refused every edit and is still exported as it permits.
//   * `mayExport()`: every export of text or images, a copy to the clipboard, a snapshot and a drag -- refused by
//     `error.export.copyForbidden` where copying is not permitted.
//   * `mayPrint()`: `error.print.forbidden`; and `printDpiCap()`, `core::kLowQualityDpi` where only low quality is.

#ifndef RAWPAGE_CORE_DOC_PERMISSIONS_H
#define RAWPAGE_CORE_DOC_PERMISSIONS_H

#include "core/Geometry.h"
#include "core/Result.h"
#include "core/doc/Annotation.h"

#include <QLatin1String>
#include <QString>

#include <optional>
#include <vector>

namespace rawpage::core {

class PageMap;
class PageTree;

// What a command may do. Stage 3 has one kind of edit; later stages add theirs as their commands
// arrive, and Stage 10 answers each against the permission bits as well. `Annotate` is Stage 6's
// (D6-3), asked per page through `mayAnnotate`.
// Stage 6 T11: `Attach` -- a file attached to, or removed from, the document as a whole (D6-17). Not `Annotate`:
// ISO 32000-1 Table 22 grants annotation and document assembly separately, and Stage 10 answers each by its bit.
// EditOutline: Stage 7 T11; EditLayers: T17; EditTags: T18 -- the structure tree and the document's language (D7-48).
// FillForm: Stage 9 T5 -- a field's value set (D9-1); ISO 32000-1 Table 22 grants it by its own bit (9), Stage 10's to answer.
enum class Operation { EditPages, Annotate, Attach, EditOutline, EditLayers, EditTags, EditMetadata, FillForm };   // S9 T5: the last

// D8-25: the three permission bits a reader honours. Default: everything allowed, as for a document not encrypted.
struct DocumentRights {
    bool print = true;
    bool printHighQuality = true;
    bool copy = true;

    // From the `/P` value the engine answers (a signed 32-bit field, as unsigned). Bit 12 matters only with bit 3.
    static DocumentRights fromBits(unsigned long bits) noexcept
    {
        DocumentRights out;
        out.print = (bits & (1ul << 2)) != 0;
        out.copy = (bits & (1ul << 4)) != 0;
        out.printHighQuality = out.print && (bits & (1ul << 11)) != 0;
        return out;
    }
    bool operator==(const DocumentRights&) const = default;
};

// One entry of a page's `/Annots`, as either reader sees it -- what D6-3 compares.
struct AnnotationFact {
    bool dictionary = false;                                    // the entry resolves to a dictionary
    AnnotationSubtype subtype = AnnotationSubtype::Unknown;
    std::optional<PdfRect> rect;                                // normalized; absent or non-finite: none
};

// What the first-party reader could make of the document.
enum class CosReading { Read, Encrypted, NoPageMap };

// One page, as the first-party reader sees it.
//
// `drawnSize` is the size of the box the page is DRAWN in -- its /MediaBox intersected with its
// /CropBox, each its own or inherited. Until Stage 7 T1 this compared the /MediaBox alone, and the
// engine's media box was the page dictionary's own: a page inheriting its boxes read as US Letter to
// the engine and as A4 here, and the whole document was refused (Stage 7 guide I-01). The drawn box
// is what both readers can state through inheritance -- PDFium exposes the inherited media box only
// intersected with the crop box -- and it is the box a rotation is seen in.
struct CosPageFacts {
    int rotation = 0;                    // effective, normalized to 0 / 90 / 180 / 270
    std::optional<PdfSize> drawnSize;    // absent when no /MediaBox is written anywhere above it
};

class Permissions {
public:
    Permissions() = default;             // refused: not assessed

    // Drawn box sizes agree within this many points: the engine reports them through `float`.
    static constexpr double kSizeTolerance = 0.01;

    static Permissions assess(const PageTree& engine, CosReading reading,
                              const std::vector<CosPageFacts>& cos);

    Status may(Operation operation) const;

    // D6-3: compare each page's `/Annots` as the engine reads it (`engine`) with the first-party
    // reading (`cos`), one vector per page. A page that disagrees becomes read-only for annotations.
    // Meaningful only on an editable assessment; called once, at open, by the backend.
    void assessAnnotations(const std::vector<std::vector<AnnotationFact>>& engine,
                           const std::vector<std::vector<AnnotationFact>>& cos);
    // May annotations on `page` (0-based) be changed? The document's refusal first, then the page's.
    Status mayAnnotate(int page) const;
    const std::vector<int>& annotationDisagreements() const noexcept { return disagreeing_; }

    // STAGE 7 T2 (D7-21): may a page command NAME `page`? The document's refusal first, then the page's -- a
    // page whose `/Annots` the two readers read differently is refused by `error.edit.pageReadingsDisagree`,
    // because a command that moves, deletes or copies it would carry a listing the engine draws as something
    // else (D3-7's rule, met by a new command). The rest of the document stays editable.
    Status mayEditPage(int page) const;
    // And may a page command change the page TREE at all? Refused, by `error.pdf.pageTreeDamaged` with the
    // object named, when the first-party walk noted anything about the tree -- a loop, a kid that is no
    // reference or does not fetch, one past the depth bound: its shape would be a guess, and a rotation,
    // which writes no node, stays allowed. Set by the backend at open (`setPageTreeDamaged`).
    Status mayRestructurePages() const;
    void setPageTreeDamaged(long long objectNumber) { treeDamage_ = objectNumber; }
    // The disagreeing pages renumbered as a page command moved them -- the model's half of D7-3, so a page
    // keeps its refusal wherever it goes. No page command can REMOVE or COPY such a page, since it may not
    // name one; one only moves it by moving others past it, and the inverse map moves it back.
    void applyPageMap(const PageMap& map);

    // Rectangles agree within this many points, or this fraction of the coordinate, whichever is
    // larger: the engine reports them through `float`, whose step at 10,000 pt is about 0.001.
    static constexpr double kRectTolerance = 0.01;
    static constexpr double kRectRelativeTolerance = 1e-6;

    // A document this build reads and will not edit, by `key` -- Stage 6 T11: an attached PDF opened from its bytes
    // (`IDocumentBackend::openBytes`, `error.edit.attachmentCopy`), read-only until it has a file of its own. `key`
    // must be a string literal: the refusal holds it by pointer.
    static Permissions readOnly(const char* key) { return refused(key); }

    // STAGE 8 T4 (D8-35): do the engine and the first-party reader read this document DIFFERENTLY -- its pages (the
    // three `*Disagrees` refusals) or any page's `/Annots` (`annotationDisagreements`)? A copy (`core/doc/Rewrite.h`)
    // is written from the first-party reading and then drawn by every other reader, so such a document is not copied;
    // its pictures and its printing are the engine's reading alone and stay allowed.
    bool readingsDisagree() const noexcept;

    // STAGE 8 T12 (D8-25): what the document permits a reader -- set by the backend at open, kept through every other
    // assessment. The header's last section.
    void setRights(const DocumentRights& rights) noexcept { rights_ = rights; }
    const DocumentRights& rights() const noexcept { return rights_; }
    Status mayExport() const;
    Status mayPrint() const;
    int printDpiCap() const noexcept;

    bool canEditPages() const noexcept { return editable_; }
    QLatin1String refusalKey() const noexcept { return refusalKey_; }
    const QString& refusalContext() const noexcept { return refusalContext_; }

private:
    static Permissions refused(const char* key, QString context = {});

    bool editable_ = false;
    QLatin1String refusalKey_{"error.edit.notAssessed"};
    QString refusalContext_;
    std::vector<int> disagreeing_;   // 0-based pages whose /Annots the two readers read differently
    std::optional<long long> treeDamage_;   // S7 T2: an object the page walk noted
    DocumentRights rights_;                 // S8 T12 (D8-25)
};

} // namespace rawpage::core

#endif // RAWPAGE_CORE_DOC_PERMISSIONS_H
