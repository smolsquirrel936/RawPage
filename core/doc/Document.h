// core/doc/Document -- the open document as the domain sees it. Stage 3 T4.
//
// WHAT IT HOLDS AT STAGE 3, and D3-8 is why the list is short: the page tree, the repair report, the
// pre-flight permissions, the identity of the file, the handle it came from, and the current
// revision. `Architecture-FileMap.md`'s row names an aggregate of eleven parts -- annotations, forms,
// outline, layers, tags, attachments, metadata -- and each arrives with the stage whose commands
// read it (`Outline` and `Metadata` at Stage 4). A model part with no caller is tested only against
// its own idea of what a caller wants.
//
// IT OWNS NO FILE AND KNOWS NO PDF SYNTAX. `hydrate()` copies what the backend already read; from
// then on the MODEL is what layout, the status bar and every other reader of page geometry consult,
// and the backend's own tree stays the engine's reading of the bytes it loaded (D3-15). After a
// rotation the two differ, on purpose, until a save.
//
// WHO MAY CHANGE IT (D3-10). Only `core/cmd/CommandJournal` (T5) holds a mutable `Document`;
// `ui/shell/DocumentWindow` receives `const Document&`. The non-const accessors below exist for the
// journal and for a command's `apply()`/`revert()`, which the journal hands a mutable reference --
// and that is a property of the types at T10, not of review.

#ifndef RAWPAGE_CORE_DOC_DOCUMENT_H
#define RAWPAGE_CORE_DOC_DOCUMENT_H

#include "core/Result.h"
#include "core/backend.h"
#include "core/doc/AnnotationStore.h"
#include "core/doc/Attachments.h"
#include "core/doc/DocumentId.h"
#include "core/doc/FormModel.h"
#include "core/doc/LayerTree.h"
#include "core/doc/Metadata.h"
#include "core/doc/Outline.h"
#include "core/doc/PageTree.h"
#include "core/doc/Permissions.h"
#include "core/doc/TagTree.h"
#include "core/doc/RepairReport.h"
#include "core/doc/Revision.h"

namespace rawpage::core {

class Document {
public:
    Document() = default;

    // Copies the page tree, the repair report, the permissions and the identity of `handle` from
    // `backend`. Fails, leaving this document unchanged, for a handle the backend does not know. A
    // backend that supplies no permissions or no identity leaves them unassessed and invalid -- which
    // refuses editing rather than allowing it.
    Status hydrate(const IDocumentBackend& backend, DocumentHandle handle);

    // After a save (Stage 3 T8): re-reads the identity and the repair report the backend now holds for
    // the file on disk -- and since Stage 8 T5 its metadata, which the save dated (D8-9) -- and NOT the page tree -- the model is already what was saved, and the engine's
    // tree still describes the bytes it loaded (D3-15). Fails, changing nothing, for an unknown handle.
    Status refreshFileState(const IDocumentBackend& backend);

    DocumentHandle handle() const noexcept { return handle_; }
    const DocumentId& id() const noexcept { return id_; }

    const PageTree& pages() const noexcept { return pages_; }
    PageTree& pages() noexcept { return pages_; }

    // THE ANNOTATIONS -- Stage 6 T3 (D6-1, D6-3). Copied from the backend's first-party reading at
    // hydration, and from then on changed ONLY by an annotation command's `apply()` and `revert()`,
    // exactly as the page tree is by a rotation. A backend that supplies none leaves the store
    // unassessed, which refuses every change to it.
    const AnnotationStore& annotations() const noexcept { return annotations_; }
    AnnotationStore& annotations() noexcept { return annotations_; }

    // THE FILES ATTACHED TO THE DOCUMENT AS A WHOLE -- Stage 6 T11 (D6-17). Copied from the backend's reading
    // at hydration, and from then on changed ONLY by an attachment command, as the annotations are. A file
    // attached by an annotation is that annotation's. A backend that supplies none leaves them unassessed,
    // which refuses every change.
    const Attachments& attachments() const noexcept { return attachments_; }
    Attachments& attachments() noexcept { return attachments_; }

    // THE OUTLINE -- Stage 7 T11 (D7-10). Copied from the backend's reading at hydration -- the first-party one,
    // ids and all, where the two readings agree, else the engine's, read-only and saying why -- and from then on
    // changed ONLY by a bookmark command, and REMAPPED by every page command (D7-3), as the annotations are. A
    // backend that supplies none leaves it refused, which refuses every change.
    const Outline& outline() const noexcept { return outline_; }
    Outline& outline() noexcept { return outline_; }

    // THE NAMED DESTINATIONS -- Stage 7 T12 (D7-10, D7-35). Copied from the backend's reading at hydration, as the
    // outline is -- the first-party one where the two readings agree, else the engine's, read-only and saying why --
    // and from then on changed ONLY by a destination command, and REMAPPED by every page command (D7-3).
    const Destinations& destinations() const noexcept { return destinations_; }
    Destinations& destinations() noexcept { return destinations_; }

    // THE LAYERS -- Stage 7 T17 (D7-9). Copied from the backend's first-party reading at hydration -- the only one there
    // is, PDFium naming no optional content -- and from then on changed ONLY by a layer command. Showing and hiding a
    // layer is not a change to it (`LayerView`). A backend that supplies none leaves it refused, which refuses every change.
    const LayerTree& layers() const noexcept { return layers_; }
    LayerTree& layers() noexcept { return layers_; }

    // THE TAG TREE -- Stage 7 T18 (D7-10, D7-48): the structure tree and the document's language. Copied from the
    // backend's first-party reading at hydration -- the editing reading; PDFium's page-by-page one is the suite's oracle
    // -- and from then on changed ONLY by a structure command, and REMAPPED by every page command (D7-3). The order
    // overlay is not a change to it. A backend that supplies none leaves it refused, which refuses every change.
    const TagTree& tags() const noexcept { return tags_; }
    TagTree& tags() noexcept { return tags_; }

    // THE METADATA -- Stage 8 T5 (D8-8): the Info dictionary and the XMP packet. Copied from the backend's reading at
    // hydration -- first-party where there is a sink, else the engine's, read-only and saying why (`Metadata::refusal`) --
    // and from then on changed ONLY by `EditMetadataCommand`, and read again after a save (`refreshFileState`), which
    // writes the modification date (D8-9). A backend that supplies none leaves it refused.
    const Metadata& metadata() const noexcept { return metadata_; }
    Metadata& metadata() noexcept { return metadata_; }

    // THE FORM -- Stage 9 T3 (D9-2). Copied from the backend's reading at hydration -- first-party and held to the engine's,
    // read-only and saying why where the two disagree or there is no first-party reading -- and from then on changed ONLY by
    // a form command (Stage 9 T5). A backend that supplies none leaves it unassessed, which refuses every change.
    const FormModel& forms() const noexcept { return forms_; }
    FormModel& forms() noexcept { return forms_; }

    const RepairReport& repairReport() const noexcept { return repair_; }
    const Permissions& permissions() const noexcept { return permissions_; }
    // Stage 7 T2: a page command carries the per-page refusals with the pages it moves (D7-21).
    Permissions& permissions() noexcept { return permissions_; }

    // Starts at `Revision::initial()` on hydration and only ever goes up (`Revision::next()`), so an
    // undo is a new revision -- which is why dirty is not "revision differs from the saved one"
    // (D3-10(c)).
    Revision revision() const noexcept { return revision_; }
    void advanceRevision() noexcept { revision_ = revision_.next(); }

    // A SHA-256 over the MODEL -- every page's index, boxes, rotation and label, in order, and since
    // Stage 6 T3 every page's annotation LISTING, entry by entry, with each annotation's every
    // modelled field, and since Stage 6 T11 every document-level attachment, every field, and since Stage 7 T11 the outline, every item and field, and since T12 the named destinations, T17 the layers and T18 the tag tree, and since Stage 9 T3 the form -- and nothing else: not the revision, which only goes up, and not the handle or identity, which no
    // command changes. Stage 3 T5. Two properties are measured with it: apply-then-revert restores it
    // exactly (guide case A-43), and a refused or failed command leaves it unchanged (A-40). Stage 6
    // and later extend it as the model grows; a model part a command can change and this hash cannot
    // see is a reversibility test that passes for the wrong reason.
    QByteArray modelHash() const;

private:
    DocumentHandle handle_;
    DocumentId id_;
    PageTree pages_;
    AnnotationStore annotations_;
    Attachments attachments_;
    Outline outline_ = Outline::refused(Error{ErrorCode::Unavailable, QLatin1String("error.edit.notAssessed"), QString()});
    Destinations destinations_ = Destinations::refused(Error{ErrorCode::Unavailable, QLatin1String("error.edit.notAssessed"), QString()});
    LayerTree layers_ = LayerTree::refused(Error{ErrorCode::Unavailable, QLatin1String("error.edit.notAssessed"), QString()});
    TagTree tags_ = TagTree::refused(Error{ErrorCode::Unavailable, QLatin1String("error.edit.notAssessed"), QString()});
    Metadata metadata_;
    FormModel forms_;
    RepairReport repair_;
    Permissions permissions_;
    Revision revision_ = Revision::invalid();
};

} // namespace rawpage::core

#endif // RAWPAGE_CORE_DOC_DOCUMENT_H
