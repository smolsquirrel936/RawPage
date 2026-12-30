// pdf/ops/MutationSinkImpl -- where a command's INTENT becomes an update to write. Stage 3 T3.
//
// The engine side of flow D (`Architecture-FileMap.md` §5): `RotatePageCommand::apply()` says
// "page 3 displays at 90 degrees" through `core::MutationSink`, and never touches bytes. This class
// decides which COS objects that means, and hands `pdf/cos/IncrementalWriter` a delta at save.
//
// -------------------------------------------------------------------------------------------
// DESIRED STATE, NOT A LOG (D3-5)
// -------------------------------------------------------------------------------------------
// It keeps, per page, the rotation the document should HAVE -- not the list of calls that got it
// there. `delta()` compares that desired state with the NEWEST REVISION ON DISK and emits only the
// pages that differ. Two properties follow, and guide cases A-31 and A-32 are each one of them:
//
//   * **An undo before a save writes nothing.** Rotate page 1 and rotate it back, or rotate it four
//     times: the desired rotation equals the one on disk, so the delta is empty -- not an update that
//     restates the original.
//   * **An undo after a save writes the page back.** `adopt()` moves the comparison onto the revision
//     just written; reverting then differs from THAT, so the delta holds the page's pre-rotation
//     dictionary. A sink that compared with the file as first opened would lose this undo on the next
//     save, silently.
//
// Which object and which dictionary is `pdf/ops/PageOps`' decision, including the rule that a
// rotation is never written onto an ancestor `/Pages` node.
//
// -------------------------------------------------------------------------------------------
// OWNERSHIP
// -------------------------------------------------------------------------------------------
// It owns the `XrefTable` of the revision it compares against and does NOT own the bytes that table
// points into -- the backend holds the opened bytes for the document's lifetime (D3-4), and a copy
// here would be a second 200 MB buffer for nothing. `adopt()` takes the next revision's bytes on the
// same terms. Not thread-safe: the journal calls it from one thread, and the save path is T8's.
//
// -------------------------------------------------------------------------------------------
// ANNOTATIONS -- Stage 6 T3 (D6-1, D6-4, D6-5): the same rule, over each page's `/Annots` listing
// -------------------------------------------------------------------------------------------
// It keeps, per page, the LISTING the page should have -- entry by entry, each either a reference the
// file already holds, a direct entry kept as written, or an annotation RawPage created -- and only for
// pages where that differs from the disk. A page whose listing is put back (add then undo; delete then
// undo) drops out, so an undo before a save writes nothing (guide case A-25). `delta()` writes, for
// each page that differs: the page's `/Annots` -- into its indirect array object when that object is
// the page's alone, else into the page dictionary, keeping every other key -- and, for each created
// annotation, its dictionary (`AnnotationOps::createdDictionary`) and its `/AP` normal appearance
// (`AppearanceStreamBuilder`). NOTHING ELSE: an annotation that is only re-listed or un-listed is not
// rewritten, so a deleted one's dictionary stays in the file exactly as it was, and an undone delete
// lists that same object again.
//
// IDENTITY ACROSS A SAVE. The model names a created annotation by its `/NM` for its whole life (D6-4);
// `adopt()` finds where the save put each one -- by `/NM`, on the page that lists it -- and from then
// on lists that object rather than writing a new one. A direct entry the model names by its page and
// position AT OPEN keeps that name across a save that moved it, and a removed one is kept here, by that
// name, so an undo after the save can list it again as it was written.
//
// EDITS IN PLACE -- Stage 6 T5 (D6-5): `replaceAnnotations` keeps, per annotation the file holds, the
// model as it is ON DISK and as it should BE -- only where the two differ, so an edit undone before a save
// writes nothing. `delta()` rewrites each such annotation from its dictionary on disk with only the changed
// modelled keys (`AnnotationOps::editedDictionary`), and redraws its `/AP` only where what it draws changed:
// an annotation carried into a new rectangle and otherwise drawn the same keeps the appearance it has,
// because ISO 32000-1 §12.5.5 maps that appearance into the rectangle (`core::isMappedCopy`). A change it
// cannot draw is refused when it is asked for, not at save. A DIRECT dictionary is written as a new object
// the first time it is edited and its page lists that object (D6-4) -- keeping, across the save, the
// (page, position) name the model gives it. A created annotation not yet saved is simply drawn anew.
// A SAVE WRITES ONLY WHAT A PAGE LISTS, so it drops only those edits: one of an annotation that is deleted, or on a deleted
// page, is kept for the undo that lists it again (Stage 8 guide I-09). And the undo may name an object a REWRITE dropped:
// `generationHeld` answers for the file and for the ones rewritten before it, and every reference written here to an object
// the document already had is at that generation (I-05, I-10).
//
// REFERENCES BETWEEN ANNOTATIONS -- Stage 6 T6. A note and its pop-up name each other (`/Popup`, `/Parent`),
// and a replace edit's strikeout names its caret (`/IRT`), before either has an object number. So a compose
// RESERVES a number for every created annotation it will write before it writes any of them, and every
// reference -- in a created dictionary and in an edited one -- is resolved through `resolveReference`: an
// object the file holds, a created annotation this delta writes, or one an earlier save wrote. A created
// target listed nowhere any more is written by nothing, and the key is left out rather than point at nothing.
// A `Popup` and a state reply (T9) are written with no `/AP` (`AppearanceStreamBuilder::drawsNothing`). Verify reads every created
// reference back as the object its target was written at.
//
// AN UNDO RETURNS THE DICTIONARY, NOT A REDRAWING OF IT. Every dictionary an edited annotation has had ON
// DISK is remembered beside the model it read as, from the first edit on; when an edit's result IS one of
// those models -- an undo after a save, a change put back -- that dictionary is written again verbatim, its
// producer's `/AP` with it. Found by guide case A-35 at T5: a highlight from the file recoloured, saved and
// undone was drawn by our builder in its old colour, not as the file had drawn it.
//
// ATTACHMENTS -- Stage 6 T11 (D6-17): the same rule over the catalog's `/Names /EmbeddedFiles` name tree. It keeps
// the tree the document should have -- entry by entry, each a pair the file holds kept AS WRITTEN or a file RawPage
// attaches -- only while that differs from the disk. `delta()` writes a new flat tree (one `/Names` array, sorted by
// the bytes of its keys, ISO 32000-1 §7.9.6) and points the catalog's `/Names` at it -- into the names dictionary's
// own object when it has one, else into the catalog -- plus, for each attached file, its `/EmbeddedFile` stream
// (`/FlateDecode`, compressed ONCE when it is attached, not at every compose: D6-2 composes after every command,
// and a 50 MB file recompressed for each highlight after it would be seconds of the UI thread each time) and its
// file specification. A file removed stays in the file, listed nowhere; one removed and put back -- an undo,
// before or after a save -- is listed again as the very pair it was, AT THE PLACE IT HAD, so a tree its producer
// wrote out of order is put back exactly. A `FileAttachment` annotation RawPage creates gets the same stream and
// specification as its `/FS`.
//
// REDACTION MARKS AND SOUNDS -- Stage 6 T14 (D6-25, D6-18). A mark RawPage creates, or redraws, is written with TWO
// forms: its `/AP /N` and its `/RO` (`AppearanceStreamBuilder::redactionOverlay`) -- and nothing else: a mark is an
// annotation like any other, and no page's content is read, let alone written (guide case A-100). A Sound RawPage
// creates gets its `/Sound` stream -- `/R`, `/C`, `/B`, `/E` and the samples, `/FlateDecode`d ONCE as an attached
// file is, for the same reason -- and verify compares that stream byte for byte with what was compressed.
//
// PAGES -- Stage 7 T2 (D7-2, D7-3, D7-24): the same rule over the page ORDER. The sink keeps every per-page
// fact -- the page's walk entry, its `/Annots` on disk and as desired, its rotation, its label -- in the order
// the document should have, and a page command PERMUTES them as its `PageMap` says, so every index-keyed rule
// above keeps comparing a page with ITSELF on disk. `delta()` lists that order in the page tree
// (`PageOps::composeTree`: only the nodes whose `/Kids` changed, a page's `/Parent` only where its node did,
// and each of the four inheritable keys a new parent would change made the page's own), writes `/PageLabels`
// back so each page keeps its label (`PageOps::labelTree`), and repairs what names a page the document no
// longer has (`ReferenceRepair`). An order put back -- a move undone, a delete restored -- equals the disk, and
// writes nothing. A DELETED page and everything the sink held for it is KEPT under the command's key, so a
// restore is exact before a save and after one; the values the repair changed in a saved revision are kept in
// a LEDGER, so an undo after the save writes them back (`ReferenceRepair` says how). A DUPLICATE is a new page
// object, numbered NEGATIVE until a compose gives it a number -- its dictionary the source's as it is now, its
// annotations COPIES written from the sources' dictionaries (`copies_`), its label the next of its range.
// The page tree is changed only where the walk read it without a note (`error.pdf.pageTreeDamaged`).
//
// THE COMPOSE KEEPS WHAT IT COMPOSED -- Stage 7 T4 (`Stage7-Assembly-Plan.md` Q4, `DW-4`'s second cause). D6-2
// composes the whole unsaved update after every command, so before T4 a one-page move after 1,500 unsaved
// highlights rebuilt and re-serialized 3,701 objects (25 ms of the UI thread; verify another 21). Two rules end
// that, and neither changes WHAT is written:
//   * **Every new object is numbered by NAME** (`cos::NumberBook`): `annot:<NM>`, `ap:<NM>`, `page:<n>`,
//     `shared:<key>`, ... -- kept from one compose to the next until a save, so a move renumbers nothing it did
//     not touch. A name no compose asks for any more gives its number back (see `cos::NumberBook`).
//   * **A UNIT whose inputs are what they were is written again as it was** (`cos::WrittenObject`, copied
//     verbatim): a created annotation -- its model, its page, the references it resolves, the shared objects
//     its appearance named -- an annotation edited in place, and a page's `/Annots` listing written into its
//     own array or a page dictionary nothing else changes. The inputs are COMPARED, every compose, rather
//     than tracked by the mutators: a comparison that is wrong rebuilds, where a missed mark would write a
//     stale object. Everything else -- the page tree, labels, repairs, the name tree, a copy on a duplicated
//     page -- is built again each time, as before; none of it grows with the unsaved annotations.
// `composed()` is what `RevisionWriter::compose` tells it once the writer has written the update: the round
// ends and each unit built in it keeps the bytes it was written as. `adopt()` drops all of it -- the next
// revision's numbers start above what the save wrote.
//
// PAGES FROM ELSEWHERE -- Stage 7 T5 (D7-4, D7-6). An insert or a replace hands the sink a GRAPH: the payload
// `ObjectGraphCopier` wrote, a small PDF holding the copied pages and everything they reach. The sink parses it
// once, keeps it by the command's key (`graphs_`) and takes its objects from it at every compose -- each written
// under the book name `g:<key>:<number>`, so a compose renumbers nothing it did not touch, and written again as
// it was, as ONE unit, when nothing it maps to has changed. A graph is written only while a page of the document
// draws from it, and after a save that wrote it, never again (`Graph::onDisk`): a page put back by a later undo
// points at the objects the file now holds.
//   * An INSERTED page is a new page, numbered negative until a compose gives it a number, as a duplicate is --
//     its dictionary the payload page's, its annotations COPIES written from the payload's dictionaries
//     (`copies_`, the same path a duplicate's copies take), its label the next of its range.
//   * A REPLACED page KEEPS ITS OBJECT (the user's choice, 2026-10-31): `replaced_` says which payload page it
//     draws, and the compose writes its dictionary with every key that DRAWS -- content, resources, the five
//     boxes, rotation, group, user unit -- taken from it and every other key its own; the payload page's
//     annotations are listed after its own. An undo puts back what it drew; after a save, from the dictionary
//     it had (`restored_`), so the undo is exact on either side of one.
// `drawnAs_` holds, per page object, the page as it was drawn when it arrived -- what the backend's page tree
// shows for a page the engine did not open (`drawnFacts`).
//
// THE OUTLINE -- Stage 7 T11 (D7-10, D7-34). `setOutline` hands the outline the document should have, whole; the sink
// keeps, per item, the model's properties and its TARGET -- *as the disk has it*, or one the sink resolved -- so an item
// whose target the model did not change keeps the bytes the file writes, and one it did names its page by REFERENCE,
// resolved from the index the model gave it at the command that set it. A page command then needs no word: a
// reference follows its page, and `ReferenceRepair` clears one to a page the document no longer has -- the disk's
// items through its ledger, each item this sink resolved by the same rule (`gonePages`). Whether a target is what the
// model says is decided by COMPARING the model's view of it now -- each page placed by the desired order, a page gone
// as unresolved -- with the model, so an undo after a delete and a save puts the very reference back. `delta()` writes
// an item only where what it composes differs from its dictionary on disk (through the ledger): a rename writes one
// dictionary. A created item is numbered by name (`outline:<key>`) and keeps, after a save, the number the save gave it.
//
// LINKS -- Stage 7 T12 (D7-12). A link is an annotation, so every rule above holds for it; what is its own is its TARGET,
// which names a page OBJECT the model only knows by index. So when a command hands the sink a link whose target differs
// from what its dictionary on disk says -- compared page OBJECT to page object, so a page command in between is no
// difference -- the target is resolved THEN, from the index the model gave it, and kept (`linkTargets_`); the compose
// writes it (`OutlineOps::withTarget`: a GoTo as `/Dest` by reference, anything else as `/A`) onto the dictionary it
// writes for the link, and a GoTo to a page the document no longer has as no target at all -- what `ReferenceRepair`
// makes of one on disk (D7-2). A link whose target is the disk's keeps its bytes. What the resolved page is goes into
// the unit's inputs, so a page removed or restored rebuilds it.
//
// NAMED DESTINATIONS -- Stage 7 T12 (D7-10, D7-35): see `setDestinations` and `composeDestinations`.
//
// LAYERS -- Stage 7 T17 (D7-9): the tree a layer command hands over, WHOLE (`setLayers`), compared at the compose with
// the tree the disk holds as the model last knew it -- read at open, the desired one at a save (`layerBaseline_`) -- and
// written only where they differ (`composeLayerEdits`, `LayerOps::compose`): a changed group's dictionary, a created one
// new (numbered by name, `layer:<key>`, and keeping after a save the number the save gave it), `/OCProperties` with the
// model's lists and every group it does not know kept. A MERGE IS WRITTEN LAST (`composeMerges`, Stage 8 guide I-02): every
// object naming the merged group -- found by one walk of the file per revision (`LayerOps::referencing`), no content stream
// touched -- AND every object the rest of the compose wrote, repointed at the group it went into. Composed first, as it was
// until then, it was written over by each step that starts from the disk's value: a page's comments listed again, a
// duplicate, a rotation. What an annotation command writes itself goes through `onSurvivors` as it is written, and the
// listing check reads a direct entry the same way. A merge stays in force after the save that wrote it, because an undo can
// still bring back what was taken out before it.
// A MERGE UNDONE AFTER A SAVE gives back what it moved (Stage 8 guide I-04). The saved file says only which group each thing is
// on now, so `adopt` keeps what each object the merges changed would be without them -- the save's state composed once more
// with none in force (`withoutMerges`) -- and `table_` reads it as that (`XrefTable::readAs`). So everything here starts from what
// was on which layer, the merges in force go over it last, and an undo is a smaller map: nothing else knows a save happened.
//
// THE METADATA -- Stage 8 T5 (D8-8, D8-9): the metadata a metadata command hands over, WHOLE (`setMetadata`), compared at
// the compose with what the disk holds (`MetadataOps::read`) and written only where they differ -- the Info dictionary
// from the disk's, every key the model does not name kept; the packet's stream, the model's bytes. LAST in a compose,
// so that whether the update holds anything else is known: a save's date (`setModified`) is written beside a change,
// never instead of one (`MetadataOps::compose`). A save writes all of it, so `adopt` drops the model's copy: the disk
// is it, dated.
//
// FLATTENING -- Stage 8 T6 (D8-11): a decoration of kind `Flatten`, held, written and taken out as every other one is, whose
// form paints each baked annotation's OWN normal appearance (`flattenAppearance`): the file's `/AP /N` -- by `/AS` where it
// has states -- for one the file holds and no edit redrew, else the one `AppearanceStreamBuilder` draws for it (a comment
// not yet saved, an edit that redraws), placed by ISO 32000-1 §12.5.5 (`FlattenOps`). A flatten that bakes widgets is
// recorded by its key (`flattenedWidgets_`), and the field tree as it was before any is kept once (`formLedger_`), so the
// form's `/Fields`, `/Kids` and `/CO` are composed from it without the widgets in force -- before a save or after one, an
// undo writing the ledger's value back by the same rule.
//
// FORM FIELDS' VALUES -- Stage 9 T5 (D9-1, D9-3, D9-4, D9-7): `setFieldValues` hands each field as the model holds it after a
// value command, compared with the disk's reading (`FormReader`, read lazily) and with the display a save last wrote for it, and
// held only where they differ -- so a fill undone before a save writes nothing. A field is refused when it is asked for if it is
// not an object of the file, if a widget of it is a direct dictionary, if it is a password field (D9-5), or if its appearance
// cannot be built (a dry build, into scratch objects). `composeFieldValues` writes, AFTER the flattened fields (it starts from
// what that step left in a dictionary both touch): for a field with a display, each widget's `/AP` and `/AS` from RawPage's
// appearance (`FieldAppearanceBuilder`) and the field's `/V`, `/I`, `/DA`, `/RV` removed (`FormFieldOps`), and `/AcroForm /DR
// /Font` what the `/DA`s name; for a field back to the file's own, those keys as each dictionary had them before RawPage first
// wrote it (`fieldOriginals_`, kept for the document's life). AN APPEARANCE IS BUILT ONCE per value: the build is kept with every
// object it asked for (`fieldBuilds_`), and a compose whose field is what it was replays those requests -- each must answer the
// number it answered -- instead of laying the text out again (D6-2 composes the whole unsaved update after every command).
// `adopt` takes the save as the disk: each written display is the file's (`diskDisplay_`), and the builds go with the book.
//
// THE TAG TREE -- Stage 7 T18 (D7-10, D7-48): the tree a structure command hands over, WHOLE (`setStructure`), compared at
// the compose with the tree the disk holds as the model last knew it (`structureBaseline_`) in what a command can change
// -- type, language, parent, the order of each list's element kids -- and written only where they differ
// (`composeStructureEdits`, `StructureOps::compose`): a changed element's dictionary, every other key kept; a changed
// list's `/K`, its content items as the disk writes them; the catalog's `/Lang`. Composed AFTER the repair a page delete
// makes -- which writes each key it changes from the disk's value -- so a list is built again on what the repair stripped,
// and no `/Pg` this writes names a page the document no longer has.
//
// DECORATIONS -- Stage 7 T14 (D7-7, D7-44). The same rule as T9's wrappers, over the same list: per page OBJECT, the
// decorations it should draw (`decorations_`) and the wrappers round its content (`wraps_`) -- each an id, and for one
// not yet written what it draws -- read from the page's `/Contents` by mark the first time a command asks
// (`PageOps::contentLayers`). The compose compares the ids each page should carry with the ids its contents list, and
// only where they differ writes `/Contents` again -- a layer on disk by the references it has, a new one as new streams
// (`DecorationOps`) -- and `/Resources`, through the record `DecorationOps` describes, so the last decoration taken out
// writes back exactly what the page had. `takeDecorations` takes every decoration of a kind with its wrapper, and keeps
// what each page had under its key; an undo puts that back, before a save or after one -- a layer on disk is found
// again by its mark, so nothing is rewritten that need not be. Built again at every compose, as T9's are (S7 T4 caches
// annotations, not pages).
//
// WHAT IT DOES NOT DO. It refuses nothing on policy -- whether this document may be edited at all is
// `core/doc/Permissions` (D3-7, T4) -- and it writes nothing: the update's bytes, the temporary file
// and the replace are `IncrementalWriter`, `SaveCoordinator` and `platform::IDurableFiles`.

#ifndef RAWPAGE_PDF_OPS_MUTATIONSINKIMPL_H
#define RAWPAGE_PDF_OPS_MUTATIONSINKIMPL_H

#include "core/Result.h"
#include "core/backend.h"
#include "core/doc/Annotation.h"
#include "core/doc/Attachments.h"
#include "core/doc/CopiedPages.h"
#include "core/doc/FormModel.h"
#include "core/doc/LayerTree.h"
#include "core/doc/Outline.h"
#include "core/doc/TagTree.h"
#include "pdf/cos/IncrementalWriter.h"
#include "pdf/cos/XrefTable.h"
#include "pdf/ops/AppearanceStreamBuilder.h"
#include "pdf/ops/DestinationReader.h"
#include "pdf/ops/FieldAppearanceBuilder.h"
#include "pdf/ops/FormFieldOps.h"
#include "pdf/ops/MetadataOps.h"
#include "pdf/ops/OutlineReader.h"
#include "pdf/ops/PageOps.h"
#include "pdf/ops/ReferenceRepair.h"
#include "pdf/ops/TypedTextWriter.h"

#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace rawpage::pdf::ops {

class MutationSinkImpl final : public core::MutationSink {
public:
    // Reads the table and walks the page tree of `bytes`, which must outlive the sink (or the next
    // `adopt()`). Fails for a file with no usable cross-reference table or no page tree -- an
    // encrypted file is declined one layer down, by name (D2-6).
    static core::Result<std::unique_ptr<MutationSinkImpl>> open(std::string_view bytes);

    // core::MutationSink. `degrees` is normalized: -90 is 270 and 450 is 90. A value that is not a
    // multiple of 90, or a page index outside the document, is refused with nothing changed.
    core::Status setPageRotation(int pageIndex, int degrees) override;

    // The update the desired state needs, against the newest revision on disk. Empty when nothing
    // differs. The delta is built over `table()`, which is what `IncrementalWriter` must be handed
    // with it. S7 T4: its new objects are numbered by this sink's book, which the delta points at.
    core::Result<cos::ObjectDelta> delta();
    // S7 T4: `IncrementalWriter::protectOriginal` for `delta`, from a walk made once per revision.
    void protect(cos::ObjectDelta& delta);
    // S7 T4: the writer wrote `delta()`'s update as `update` -- every unit built in the compose keeps the objects it
    // was written as (see the header); the book's round ended with `delta()`. Not called for a compose that failed.
    void composed(const cos::WrittenUpdate& update);
    // S7 T4: the same for a compose that wrote nothing at all.
    void composedNothing();
    // S7 T4's TEST SEAM (guide A-128): everything composed is forgotten -- every unit, the annotations' block -- and the
    // book KEPT, so the next compose builds every object from nothing at the numbers it has. What it writes must be
    // byte for byte what a compose that kept them writes.
    void forgetComposedForTesting();

    // After a save: compare against `bytes` from now on. The page count must be unchanged -- nothing
    // at Stage 3 adds or removes a page -- and desired rotations now equal to the disk are dropped. Every
    // annotation listing this sink changed must read back as it composed it (`reconcile`), or nothing
    // moves; after it, no annotation change is pending.
    core::Status adopt(std::string_view bytes);
    // STAGE 7 T6 (D7-29): after a save that REWROTE (`pdf/cos/FullWriter`) -- `bytes` the rewritten file and `before`
    // the whole file it was rewritten from, which the sink now OWNS and keeps for the life of the document. The
    // rewrite dropped what nothing reached; the undo history may still name it -- a deleted page, a deleted
    // annotation -- so `table()` reads a dropped number from `before` (`XrefTable::setRetired`) and every compose
    // writes back each dropped object its update now reaches, at its old number and generation (`revive`). On
    // failure nothing moves and `before` is not kept.
    core::Status adoptRewrite(std::string_view bytes, std::string before);
    // How many revisions a rewrite left behind are held (each a whole file), and how many objects the last compose
    // brought back from them -- for the guide's cases.
    std::size_t retiredRevisions() const noexcept { return retired_.size(); }
    std::size_t revivedLastCompose() const noexcept { return revivedLast_; }

    int pageCount() const noexcept { return static_cast<int>(walk_.pages.size()); }
    const PageWalk& pages() const noexcept { return walk_; }
    std::string_view bytes() const noexcept { return bytes_; }
    const cos::XrefTable& table() const noexcept { return table_; }
    // For `RevisionWriter::compose`, which hands it to `IncrementalWriter::protectOriginal` -- whose
    // walk fetches, and fetching caches.
    cos::XrefTable& table() noexcept { return table_; }

    // The rotation page `pageIndex` will display at once the desired state is written.
    int desiredRotation(int pageIndex) const;

    // --- Pages (Stage 7 T2) -- see the header ----------------------------------------------------
    core::Result<core::PageCommandReport> reorderPages(const core::PageMap& map) override;
    core::Result<core::PageCommandReport> removePages(const std::vector<int>& pages, const QString& key) override;
    core::Status restorePages(const std::vector<int>& pages, const QString& key) override;
    core::Result<core::DuplicatedPages> duplicatePages(const std::vector<int>& pages, const QString& key,
                                                       const std::vector<std::vector<core::AnnotationCopy>>& copies) override;
    // Whether page `pageIndex` is a NEW page no save has written yet -- verify's question.
    bool isNewPage(int pageIndex) const;
    // S7 T3 (D7-3): for each page of the desired order, the index in the NEWEST REVISION ON DISK of the page
    // it shows -- itself, or for a page a duplicate made, the page it copies; -1 for one it cannot name. What
    // the engine draws at each index once `showEdits` hands it this state, which is what the backend's page
    // tree follows.
    std::vector<int> desiredDiskIndices() const;
    // Stage 7 guide I-10: for each page of the desired order, the page OBJECT it shows -- its own number, or for a page
    // a duplicate made the number of the page it copies; 0 for a page drawn from another document's graph. A page an
    // undo put back after a save is on no disk revision, and `desiredDiskIndices` answers -1 for it: this is how the
    // backend still finds it in the tree it opened.
    std::vector<long long> desiredPageObjects() const;
    // Each page's label once the desired state is written; empty for a document with no /PageLabels.
    QString pageLabel(int pageIndex) const;

    // --- Pages from elsewhere (Stage 7 T5) -- see the header ----------------------------------------
    core::Result<core::InsertedPages> insertPages(int at, const QString& key, const QByteArray& graph) override;
    core::Result<core::InsertedPages> replacePages(const std::vector<int>& pages, const QString& key,
                                                   const QByteArray& graph) override;
    core::Status restoreReplacedPages(const std::vector<int>& pages, const QString& key) override;
    // For each page of the desired order: the page as it was DRAWN when it arrived, for a page the engine did not
    // open -- inserted, replaced, or a duplicate of one -- and nullopt for every other. What the backend's page tree
    // holds for it (D7-3's tree, in which a page carries the facts it was first drawn with).
    std::vector<std::optional<core::Page>> drawnFacts() const;

    // --- Boxes, content, labels and thumbnails (Stage 7 T9) -- see the header -------------------------------
    core::Status setPageBoxes(const std::vector<int>& pages, const std::vector<core::PageBoxes>& boxes,
                              const QString& key) override;
    core::Status restorePageBoxes(const std::vector<int>& pages, const QString& key) override;
    core::Status wrapPageContents(const std::vector<int>& pages, const std::vector<core::PageContentWrap>& wraps,
                                  const QString& key) override;
    core::Status unwrapPageContents(const std::vector<int>& pages, const QString& key) override;
    core::Result<std::vector<QString>> setPageLabels(const std::vector<int>& pages, const std::vector<core::PageLabelSpec>& labels,
                                                     const QString& key) override;
    core::Result<std::vector<QString>> restorePageLabels(const QString& key) override;
    core::Status setPageThumbnails(const std::vector<int>& pages, const std::vector<core::PageThumbnail>& thumbnails,
                                   const QString& key) override;
    core::Status restorePageThumbnails(const std::vector<int>& pages, const QString& key) override;
    // For each page of the desired order: the boxes a box command gave it, nullopt for every other -- what the backend's
    // page tree must say the engine draws (D7-3's tree), and what verify reads back.
    std::vector<std::optional<core::PageBoxes>> drawnBoxes() const;

    // --- Decorations (Stage 7 T14) -- see the header --------------------------------------------------------------
    core::Status addPageDecorations(const std::vector<int>& pages, const std::vector<core::PageDecoration>& decorations,
                                    const QString& key) override;
    core::Status removePageDecorations(const std::vector<int>& pages, const QString& key) override;
    core::Result<std::vector<int>> takeDecorations(core::DecorationKind kind, const QString& key,
                                                   const std::vector<QString>& only) override;
    core::Status restoreDecorations(const QString& key) override;
    // Stage 7 T15: the decorations of `kind` every page draws now -- `IDocumentBackend::decorations`. Reads; changes
    // nothing the compose writes.
    std::vector<core::DecorationEntry> listDecorations(core::DecorationKind kind);
    // For each page of the desired order: the ids of the decorations it will carry, behind then in front, in order --
    // nullopt for a page no decoration command touched. What verify reads back (`PageOps::contentLayers`).
    struct DecorationIds {
        std::vector<QString> behind;
        std::vector<QString> front;
        bool operator==(const DecorationIds&) const = default;
    };
    std::vector<std::optional<DecorationIds>> drawnDecorations() const;
    // The labels every page will carry once the desired state is written, as `PageOps::readLabels` reads them back;
    // and whether a label command has run since the sink opened -- verify's question.
    const std::vector<PageLabelRange>& desiredLabels() const noexcept { return labels_; }
    bool labelsChanged() const noexcept { return labelsTouched_; }
    // --- The named destinations (Stage 7 T12) -- see `setDestinations` in `core/backend.h` -------------------------
    core::Status setDestinations(const core::Destinations& destinations) override;
    bool hasDestinationChanges() const noexcept { return destinations_.has_value(); }
    // The table as the document now stands -- the desired one once a destination command ran, else the disk's -- each
    // entry's page placed by the desired order (-1 for one the document no longer has).
    core::Destinations destinationsNow();
    // THE CHECK `RevisionWriter::verify` AND `adopt()` SHARE: `written`'s tables hold the desired entries -- each name in
    // its table, none other.
    core::Status reconcileDestinations(cos::XrefTable& written) const;

    // --- The layers (Stage 7 T17) -- see `setLayers` in `core/backend.h` and the header ----------------------------
    core::Status setLayers(const core::LayerTree& layers) override;
    bool hasLayerChanges() const noexcept { return layers_.has_value(); }
    // THE NUMBER A GROUP IS WRITTEN AT NOW: the file's own, or a created one's -- the last compose's, else the one a save
    // put it at; nullopt for a created group no compose has written. What the view section names a hidden group by.
    std::optional<long long> layerNumber(const core::LayerId& id) const;
    // Every created group's number, as `layerNumber` answers it -- what a view drawn later names one by.
    std::map<QString, long long> createdLayerNumbers() const;
    // THE CHECK `RevisionWriter::verify` AND `adopt()` SHARE: every group of the desired tree is listed in `written` under
    // its name, and none it removed is.
    core::Status reconcileLayers(cos::XrefTable& written) const;

    // --- The tag tree (Stage 7 T18) -- see `setStructure` in `core/backend.h` and the header -------------------------
    core::Status setStructure(const core::TagTree& tags) override;
    bool hasStructureChanges() const noexcept { return structure_.has_value(); }
    // THE CHECK `RevisionWriter::verify` AND `adopt()` SHARE (`StructureOps::reconcile`): what `written` holds of every
    // editable element, as the desired tree says.
    core::Status reconcileStructure(cos::XrefTable& written) const;

    // --- The metadata (Stage 8 T5) -- see `setMetadata` in `core/backend.h` and the header ------------------------------
    core::Status setMetadata(const core::Metadata& metadata) override;
    bool hasMetadataChanges() const noexcept { return metadata_.has_value(); }
    // What the newest revision on disk holds -- the backend's `metadata()` reading, read again after every adopt.
    const MetadataOps::Reading& diskMetadata();
    // D8-9: the date the NEXT compose writes beside a change, set by the backend for a save and cleared after it. The
    // screen's composes (`showEdits`) carry none: a date draws nothing.
    // Out of line, by const reference: inlined, the sanitizer build's -O2 read a moved optional<QDateTime> as maybe
    // uninitialized (-Werror, measured at T5).
    void setModified(const std::optional<QDateTime>& modified);
    // THE CHECK `RevisionWriter::verify` makes: what the last compose wrote of the Info dictionary and the packet.
    core::Status reconcileMetadata(cos::XrefTable& written) const;
    // Stage 8 T6 (D8-11): no field the written form lists is a widget a flatten in force baked.
    core::Status reconcileFlattenedFields(cos::XrefTable& written) const;

    // --- Form fields' values (Stage 9 T5) -- see `setFieldValues` in `core/backend.h` and the header -------------------------
    core::Status setFieldValues(const std::vector<core::FormField>& fields) override;
    bool hasFieldChanges() const noexcept { return !fieldValues_.empty(); }
    // Stage 9 T9 (D9-20): see `setFormClearsOnOpen` in `core/backend.h`. Held only where it differs from the disk.
    core::Status setFormClearsOnOpen(bool clear) override;
    // THE CHECK `RevisionWriter::verify` AND `adopt()` SHARE: each field the last compose wrote reads back with its `/V`, and
    // each of its widgets with its `/AS`.
    core::Status reconcileFields(cos::XrefTable& written) const;
    // How many field appearances the compose built, and how many it took from what it built before -- for the guide's cases
    // and the bench.
    long long fieldBuildsMade() const noexcept { return fieldBuildsMade_; }
    long long fieldBuildsReused() const noexcept { return fieldBuildsReused_; }

    // --- The outline (Stage 7 T11) -- see the header ----------------------------------------------------------
    core::Status setOutline(const core::Outline& outline) override;
    bool hasOutlineChanges() const noexcept { return outline_.has_value(); }
    // The outline as the document now stands -- the desired one once a bookmark command ran, else the disk's -- each
    // destination placed by the desired page order, unresolved where its page is gone. What the backend hands the panes.
    core::Outline outlineNow();
    // THE CHECK `RevisionWriter::verify` AND `adopt()` SHARE: `written`'s outline is the desired one -- the same items in
    // the same places, each the number this sink composed it at, each with its title.
    core::Status reconcileOutline(cos::XrefTable& written) const;

    // --- Annotations (Stage 6 T3) --------------------------------------------------------------
    // Whether a CREATED annotation can be written new: a kind this build draws (D6-6) or one with no appearance at
    // all, and a FileAttachment carrying its file. What `insertAnnotations` asks of each, and -- Stage 6 T13 -- what
    // `IDocumentBackend::annotationWritable` answers before a command exists.
    static core::Status canCreate(const core::Annotation& annotation);
    core::Status insertAnnotations(const std::vector<core::AnnotationPlacement>& at,
                                   const std::vector<core::Annotation>& annotations) override;
    core::Status removeAnnotations(const std::vector<core::AnnotationPlacement>& at) override;
    // Stage 6 T5 -- see the header.
    core::Status replaceAnnotations(const std::vector<core::Annotation>& before,
                                    const std::vector<core::Annotation>& after) override;

    // --- Attachments (Stage 6 T11) -- see the header --------------------------------------------------
    core::Status insertAttachments(const std::vector<core::DocumentAttachment>& files) override;
    core::Status removeAttachments(const std::vector<QString>& keys) override;

    // One entry of the name tree, as the sink holds it.
    struct ListedFile {
        enum class Kind : std::uint8_t { Disk, Created };
        Kind kind = Kind::Disk;
        cos::CosObject keyObject;     // Disk: the key as written
        cos::CosObject value;         // Disk: the value as written (a reference, or a direct specification)
        QString key;                  // the model's name for it: the key decoded; empty for a key that is no string
        QByteArray keyBytes;          // what it sorts by: the key's bytes as written, or as RawPage writes them
        core::DocumentAttachment created;   // Created: the file, its bytes carried
        bool sameEntry(const ListedFile& other) const;
    };
    // The tree the document will have once the desired state is written, in order.
    const std::vector<ListedFile>& desiredFiles() const;
    bool hasAttachmentChanges() const noexcept { return desiredFiles_.has_value(); }

    // An attachment's bytes AS THE DOCUMENT NOW STANDS (`IDocumentBackend::attachmentData`): a file attached and
    // not saved from the edit that attached it, one the file holds from its stream. A `FileAttachment` annotation
    // likewise -- created, or one the file lists. `NotFound` for one the document does not hold.
    core::Result<QByteArray> attachmentData(const core::AttachmentRef& attachment);

    // T14: a Sound's samples AS THE DOCUMENT NOW STANDS (`IDocumentBackend::soundSamples`): one created and not saved
    // from the command that carries them, one the file lists from its `/Sound` stream, its filters undone.
    // `NotFound` (`error.sound.noData`) for an annotation that is no Sound with a stream.
    core::Result<QByteArray> soundSamples(const core::AnnotationId& annotation);

    // One entry of a page's `/Annots`, as the sink holds it.
    struct ListedEntry {
        enum class Kind : std::uint8_t { Reference, Value, Created };
        Kind kind = Kind::Value;
        cos::CosRef reference;                  // Reference: an object the file holds
        cos::CosObject value;                   // Value: a direct entry, kept as written
        QString nm;                             // Created: an annotation RawPage writes
        std::optional<core::AnnotationId> id;   // the model's name for it; none for a non-annotation

        bool sameEntry(const ListedEntry& other) const;   // the same bytes would be listed
    };
    struct PageListing {
        std::vector<ListedEntry> entries;
        bool present = false;                   // the page dictionary has an /Annots key at all
        std::optional<long long> arrayObject;   // /Annots is a reference to this array object
    };

    // The listing page `page` will have once the desired state is written; empty past the last page.
    const std::vector<ListedEntry>& desiredListing(int page) const;
    // A created annotation not yet on disk, by its `/NM`; null for one that is not.
    const core::Annotation* createdAnnotation(const QString& nm) const;
    // Pages whose listing differs from the disk.
    std::vector<int> pagesWithAnnotationChanges() const;

    // An annotation the file holds, changed in place (T5): as on disk, as it will be written, and whether
    // its appearance is drawn anew. Null for one that is not edited.
    struct Edit {
        core::Annotation disk;
        core::Annotation now;
        bool redraw = false;
        std::optional<cos::CosObject> restore;   // `now` is a version the file has held: this dictionary
    };
    const Edit* editOf(const core::AnnotationId& id) const;

    // Every page's `/Annots` as `table` holds it, entries identified as the reader at open names them.
    static std::vector<PageListing> readListings(cos::XrefTable& table, const PageWalk& walk);

    // THE CHECK `RevisionWriter::verify` AND `adopt()` SHARE: `written` is a file this sink composed, so
    // every page's listing in it must be the desired one -- a created annotation as a reference to a
    // dictionary with its `/NM`, its `/Subtype`, its page as `/P`, and an `/AP /N` stream that is
    // well-formed. Returns the listings as they are in `written`, each entry carrying the model's id.
    // `strict` (the save's verify): a page this sink did not change must read back unchanged too. Not
    // strict (adopt): such a page is taken as the file has it.
    struct Reconciled {
        std::vector<PageListing> listings;
        std::map<QString, cos::CosRef> created;   // by /NM: where `written` put each created annotation
    };
    // T5: an edited annotation must read back edited -- its `/Subtype`, its `/Rect`, and a well-formed `/AP`
    // where it was redrawn -- and a direct one first edited must be listed as the object it became.
    core::Result<Reconciled> reconcile(cos::XrefTable& written, const PageWalk& walk, bool strict) const;

    // T11: `written`'s name tree is the desired one -- every pair the sink kept, the same pair, and every attached
    // file a specification whose stream holds exactly the bytes compressed when it was attached. Returns the tree
    // as `written` holds it. `strict` (the save's verify): an unchanged tree must read back unchanged too.
    core::Result<std::vector<ListedFile>> reconcileFiles(cos::XrefTable& written, bool strict) const;

private:
    MutationSinkImpl(std::string_view bytes, cos::XrefTable table, PageWalk walk);

    std::vector<ListedEntry>& listingToChange(int page, std::map<int, std::vector<ListedEntry>>& scratch) const;
    void commitListings(std::map<int, std::vector<ListedEntry>> changed);
    core::Status composeAnnotations(cos::ObjectDelta& delta, std::map<long long, cos::CosObject>& pageDictionaries);
    long long referenceFloor();
    // T5: the pages whose /Annots the next delta writes -- those whose listing changed, and those listing a
    // direct dictionary that is edited (it becomes an object, and the page lists that object).
    std::vector<int> pagesToRewrite() const;
    // T5: an edited annotation's dictionary as it will be written, from `onDisk`; its appearance added to
    // `delta` when it is redrawn.
    // T7: its appearance's shared objects (a font) through `shared`, one per compose.
    // S7 T4: `name` prefixes the book names of the appearance objects it adds (`<name>:ap`, `<name>:ro`).
    core::Result<cos::CosObject> editedFrom(const cos::CosObject& onDisk, const Edit& edit, cos::ObjectDelta& delta,
                                            const std::map<QString, long long>& written, AppearanceObjects& shared,
                                            const std::string& name);
    // T6: where a reference to `id` is written -- see the header. `written` is this compose's created numbers.
    std::optional<cos::CosRef> resolveReference(const core::AnnotationId& id,
                                                const std::map<QString, long long>& written) const;

    std::string_view bytes_;
    cos::XrefTable table_;
    PageWalk walk_;                // S7 T2: the DESIRED order -- a new page's number negative (see the header)
    std::map<int, int> desired_;   // pageIndex -> rotation, only where it differs from the disk

    // --- Pages (Stage 7 T2) ----------------------------------------------------------------------
    // One page and everything the sink holds for it, as a page command takes it out and puts it back.
    struct PageSlot {
        PageEntry entry;
        PageListing disk;
        std::optional<int> rotation;
        std::optional<std::vector<ListedEntry>> listing;
        std::optional<PageLabelRange> label;
        std::map<QString, core::Annotation> created;   // created annotations its listing names
    };
    std::vector<PageSlot> takeSlots(const core::PageMap& map) const;
    void applyOrder(const core::PageMap& map, std::vector<PageSlot> inserted);
    core::Status mayRestructure() const;   // the tree read with no note
    std::map<long long, int> indexOfPages() const;   // page object -> index, the real pages
    const ReferenceRepair::Scan& referenceScan();
    std::set<long long> gonePages() const;
    long long objectOf(int pageIndex) const;   // a new page's number in THIS compose
    core::Status composePageOrder(cos::ObjectDelta& delta, std::map<long long, cos::CosObject>& pending,
                                  std::set<int>& handled);
    core::Status composeLabels(std::map<long long, cos::CosObject>& pending);
    core::Status composeRepairs(std::map<long long, cos::CosObject>& pending);
    core::Result<cos::CosObject> copiedDictionary(const QString& nm, const cos::CosRef& page, cos::ObjectDelta& delta,
                                                  const std::map<QString, long long>& written, AppearanceObjects& shared);

    PageWalk diskWalk_;                                   // the newest revision on disk, in its order
    std::vector<PageLabelRange> labels_;                  // desired, by index; empty: no /PageLabels
    // S7 T5: a page of a graph -- the command's key and the page's number in the payload.
    struct GraphPage {
        QString key;
        long long local = 0;
        bool operator==(const GraphPage& other) const { return key == other.key && local == other.local; }
    };
    struct NewPage {
        long long source = 0;                             // the page on disk it copies; 0 for one from a graph
        std::optional<GraphPage> graph;                   // S7 T5: the payload page it draws
        bool duplicate = false;                           // S7 T5: a duplicate of it, not the inserted page itself
    };
    std::map<long long, NewPage> newPages_;               // by its negative number
    long long nextNewPage_ = -1;
    std::map<QString, std::vector<PageSlot>> stash_;      // what each removal took, by its command's key
    // An annotation COPIED onto a new page: what it copies, its dictionary as it was when copied (and the
    // edit pending on it then), and the copy as the model holds it -- its references.
    struct CopySource {
        cos::CosObject dictionary;
        std::optional<Edit> edit;
        core::Annotation model;
        QString graph;   // S7 T5: the payload `dictionary` is read from -- its references are the payload's; empty: the file's
        // S7 T11 (D7-11): a contents page's link -- the page OBJECT of this document its `/Dest` names, resolved from the
        // index the payload gave when the insert ran (negative for a new page until a save numbers it).
        std::optional<long long> localTarget;
    };
    std::map<QString, CopySource> copies_;                // by the copy's /NM; kept until a save writes it

    std::set<long long> knownPages_;                      // every page object a revision on disk listed
    ReferenceRepair::Ledger ledger_;                      // values the repair changed in a saved revision
    ReferenceRepair::Ledger composedLedger_;              // what the last compose's repair changed
    std::optional<ReferenceRepair::Scan> scan_;           // through the ledger; dropped by adopt
    std::optional<PageTreeShape> shape_;                  // of the disk; dropped by adopt
    std::map<long long, long long> composeNumbers_;       // a new page -> the number the current compose gave it

    std::vector<PageListing> disk_;                              // every page's /Annots on disk
    std::map<int, std::vector<ListedEntry>> desiredListings_;   // only pages that differ from the disk
    std::map<QString, core::Annotation> created_;              // by /NM: listed, and not on disk
    std::map<QString, cos::CosRef> createdOnDisk_;             // by /NM: where a save put it
    // Entries removed that no object number names -- a direct dictionary, or one a save promoted -- by the
    // model's name, so an undo lists them again as they were (T3; T5 holds the entry, not just a value).
    std::map<core::AnnotationId, ListedEntry> removedEntries_;
    std::map<core::AnnotationId, Edit> edits_;                 // T5: annotations on disk edited in place
    // T5: every dictionary an edited annotation has had on disk, with the model it read as -- see the header.
    std::map<core::AnnotationId, std::vector<std::pair<core::Annotation, cos::CosObject>>> versions_;
    std::optional<cos::CosObject> dictionaryOnDisk(const core::AnnotationId& id);
    std::map<long long, int> arrayUsers_;                      // an /Annots array object -> its pages
    std::optional<long long> referenceFloor_;                  // largest number the file references

    // T11: the name tree on disk and as it should be (only while they differ), and every pair removed from it,
    // by key, with where it was and the order it went in -- an undo, before a save or after one, lists it again
    // there (see the header). Kept across a save, as `removedEntries_` is.
    struct RemovedFile {
        ListedFile entry;
        std::size_t position = 0;
        long long sequence = 0;
    };
    static std::vector<ListedFile> readFiles(cos::XrefTable& table);
    void commitFiles(std::vector<ListedFile> files);
    core::Status composeFiles(cos::ObjectDelta& delta, std::map<long long, cos::CosObject>& pending);
    // The `/EmbeddedFile` stream and the file specification for `file`, added to `delta`; the reference to the
    // specification. `compressed` is the stream's data, `/FlateDecode`d once (`compressedFor`).
    // S7 T4: numbered by the book as `<name>:stream` and `<name>:spec`.
    static cos::CosRef addFileSpecification(cos::ObjectDelta& delta, const std::string& name, const core::EmbeddedFile& file,
                                            std::string compressed);
    // Null when the bytes will not compress -- which zlib does not do short of running out of memory.
    const std::string* compressedFor(const QString& cacheKey, const QByteArray& data);
    std::vector<ListedFile> diskFiles_;
    std::optional<std::vector<ListedFile>> desiredFiles_;
    std::map<QString, RemovedFile> removedFiles_;
    long long removalSequence_ = 0;
    // `/FlateDecode` of each carried file, compressed once: `key:<key>` for a document-level file, `nm:<nm>` for a
    // FileAttachment's. Dropped when nothing desired names it any more.
    struct Compressed {
        QByteArray data;          // what was compressed -- a new file under an old key is compressed anew
        std::string flate;
    };
    std::map<QString, Compressed> compressed_;

    // --- The compose that keeps what it composed (Stage 7 T4) -- see the header ---------------------
    cos::NumberBook& book();
    const cos::Protection& protection();
    // --- What a rewrite dropped (Stage 7 T6, D7-29) ---------------------------------------------------------------
    // Each a whole file a save rewrote, newest first; `table` reads its own `bytes` and falls back to the next older
    // (`XrefTable::setRetired`), and `table_` to the newest. `floor` is the largest number it used or referenced, which
    // the book stays above, so no new object takes a number an undo may bring back.
    struct Retired {
        std::string bytes;
        std::unique_ptr<cos::XrefTable> table;
        long long floor = 0;
    };
    std::vector<std::unique_ptr<Retired>> retired_;
    // The generation a dropped number comes back at, or nothing when no retired file holds it in use.
    std::optional<long long> retiredGeneration(long long number) const;
    // S8 guide I-05: the generation of an object this document holds -- in the file, or dropped from it by a rewrite and
    // written back when an update names it -- or nothing for a number neither holds.
    std::optional<long long> generationHeld(long long number) const;
    cos::CosObject referenceTo(long long number) const;   // `number` at that generation
    // Writes into `delta`, at its old number and generation, every object a rewrite dropped that `delta` now reaches
    // -- and what those reach in turn. Nothing when no rewrite happened. Called at the end of `delta()`.
    void revive(cos::ObjectDelta& delta);
    std::map<std::string, std::vector<long long>> writtenReferences_;   // by a written object's digest
    std::size_t revivedLast_ = 0;
    std::optional<cos::NumberBook> book_;            // dropped by adopt
    std::optional<cos::Protection> protection_;      // dropped by adopt
    std::uint64_t round_ = 0;                        // the compose in progress, or the last
    std::size_t lastWritten_ = 0;                    // objects the last compose wrote
    using Written = std::shared_ptr<const cos::WrittenObject>;
    // ONE UNIT's objects: their book names and numbers, the shared appearance objects it named, and -- once the
    // writer has written them -- each object as written. `round` is the compose that last used it.
    struct UnitObjects {
        std::vector<std::string> names;
        std::vector<long long> numbers;
        std::vector<std::string> shared;
        std::vector<Written> written;
        std::uint64_t round = 0;
        bool complete() const noexcept { return !numbers.empty() && written.size() == numbers.size(); }
    };
    // A created annotation, as the last compose that built it built it.
    struct CreatedUnit {
        core::Annotation annotation;
        cos::CosRef page;
        std::vector<std::optional<cos::CosRef>> references;   // what its references resolved to
        UnitObjects objects;                                  // the dictionary first
    };
    std::map<QString, CreatedUnit> createdUnits_;            // by /NM
    // An annotation on disk edited in place: its edit, and the references it resolved.
    struct EditUnit {
        Edit edit;
        std::vector<std::optional<cos::CosRef>> references;
        UnitObjects objects;                                  // the replaced object first
    };
    std::map<long long, EditUnit> editUnits_;                // by its object number
    // A page's `/Annots` listing written into its own array object, or into a page dictionary nothing else
    // in the compose changed: what was listed, and the object as written.
    struct ListingUnit {
        std::vector<cos::CosObject> items;
        bool intoPage = false;
        UnitObjects objects;
    };
    std::map<long long, ListingUnit> listingUnits_;          // by the number it is written at
    // A shared appearance object (a font, an image): what it is, and as written.
    struct SharedUnit {
        cos::CosObject object;
        std::optional<std::string> data;
        UnitObjects objects;
    };
    std::map<std::string, SharedUnit> sharedUnits_;          // by key
    // EVERY object the last compose wrote for the annotations, for a compose after which nothing about them changed
    // -- `annotationEpoch_`, moved by each command that can change them -- to write again whole (`composeAnnotations`).
    struct AnnotationBlock {
        std::uint64_t epoch = 0;
        std::uint64_t round = 0;
        std::vector<std::string> names;      // every book name the annotations asked for
        std::vector<long long> numbers;      // every object, ascending
        std::vector<long long> intoPages;    // the page dictionaries among them, which carry nothing but a listing
        std::vector<Written> written;
        bool complete() const noexcept { return !numbers.empty() && written.size() == numbers.size(); }
    };
    AnnotationBlock block_;
    std::uint64_t annotationEpoch_ = 0;
    class DeltaObjects;                                      // the compose's `AppearanceObjects`
    // Re-lists `objects` in `delta` as written, marking each name used; false -- the unit is to be built
    // again -- when one is not written, its name now has another number, or a shared object cannot follow.
    bool reuseUnit(UnitObjects& objects, cos::ObjectDelta& delta, DeltaObjects& shared);

    // --- Pages from elsewhere (Stage 7 T5) -- see the header ----------------------------------------
    struct Graph {
        QByteArray bytes;                                 // the payload, which `table` views
        cos::XrefTable table;
        PageWalk walk;
        std::set<long long> pageObjects;                  // its pages, by their number in the payload
        std::set<long long> annotationObjects;            // the annotations they list -- written as copies
        std::vector<long long> objects;                   // every other object it holds, ascending
        std::map<long long, long long> onDisk;            // after a save that wrote them: each one's number there
        std::map<long long, long long> composedAt;        // the last compose's numbers for them
        // ONE unit (S7 T4's rule): its objects as the last compose wrote them, and what that compose mapped
        // every payload number to -- the same mapping writes the same bytes.
        std::vector<long long> mapping;
        UnitObjects unit;
        // Stage 7 guide I-07: the optional-content groups its pages use, as the copier narrowed the source's
        // `/OCProperties` -- payload numbers; none when it uses none.
        std::optional<cos::CosObject> layers;
        std::set<long long> layerGroups;
        // S7 T11 (D7-11): its links name this document's pages by INDEX (`/RawPageLocalTargets` in its catalog).
        bool localTargets = false;
    };
    // The payload `graph`, parsed and checked: refused by key for one that is not a payload this sink can take.
    static core::Result<Graph> parseGraph(const QByteArray& graph);
    // The graph under `key` -- parsed once, kept for the session (a page put back by an undo draws from it).
    core::Result<Graph*> graphFor(const QString& key, const QByteArray& graph);
    // `graph`'s page `index` as it draws: its boxes and rotation, from the payload's own dictionary.
    static core::Page pageFactsOf(Graph& graph, int index);
    // Every annotation the payload's pages list, as COPIES named `<key>-0`, `<key>-1`, ... over the pages in order --
    // the model's listings (page `i`'s copies owned by `targets[i]`), the sink's, and each copy's source. Changes
    // nothing: the caller keeps what it takes. A copy a save already wrote is listed as the object it is.
    struct Copies {
        std::vector<core::AnnotationStore::PageListing> model;
        std::vector<std::vector<ListedEntry>> listings;
        std::vector<std::pair<QString, CopySource>> sources;
    };
    Copies copiesOf(const QString& key, Graph& graph, const std::vector<int>& targets) const;
    // Each new page's number for this compose, by name: `g:<key>:<n>` for an inserted page, `page:<n>` for
    // any other (S7 T4). Before anything else in the compose, so a graph can name the pages it points at.
    void numberNewPages(cos::ObjectDelta& delta);
    std::string newPageName(long long number) const;
    // Every graph a page of the document draws from, written -- or written again as it was, or not at all once a
    // save wrote it -- and `graphMaps_` filled: each payload number's number in this compose, -1 for none.
    core::Status composeGraphs(cos::ObjectDelta& delta);
    // A value of `key`'s payload with every reference renumbered through `graphMaps_` -- null for what this
    // compose does not write.
    cos::CosObject mapped(const QString& key, const cos::CosObject& value) const;
    // A graph page's dictionary as a page of THIS document draws it: renumbered, its tree and listing keys gone.
    core::Result<cos::CosObject> graphPage(const GraphPage& page) const;
    // Each replaced page's dictionary, and each restored one's (see the header), into `pending`.
    core::Status composeReplacements(std::map<long long, cos::CosObject>& pending, std::set<int>& handled);
    // Stage 7 guide I-07: the document's `/OCProperties` as the pages it draws need it -- the disk's, every group a graph
    // added that no page draws from now taken out, and every live graph's groups added with their default states, so a
    // group its source hid stays hidden. Into `pending` (the catalog, or `/OCProperties`' own object).
    core::Status composeLayers(std::map<long long, cos::CosObject>& pending);
    std::set<QString> liveGraphs() const;
    std::map<QString, Graph> graphs_;                     // by the command's key
    std::map<QString, std::map<long long, long long>> graphMaps_;   // this compose's, by key
    std::map<long long, GraphPage> replaced_;             // a page on disk -> the payload page it draws
    std::map<long long, cos::CosObject> restored_;        // a page on disk -> the dictionary an undo writes back
    std::map<long long, core::Page> drawnAs_;             // by page object (negative for a new one)
    // A page ON DISK that draws a graph's page -- inserted, or replaced, and saved -- by the graph's key: what keeps that
    // graph's layers in the document after the save (`liveGraphs`).
    std::map<long long, QString> graphOfPage_;
    // --- Stage 7 T9's per-page values (see below), declared before the replace's slot that keeps them ---
    // A resize's wrapper: its command's key, and its matrix and clip for one not yet written (none: one on disk).
    // S7 T14: a decoration's wrapper too, marked with its kind (none: a resize's).
    struct WrapLayer {
        QString id;
        std::optional<core::PageContentWrap> wrap;
        std::optional<core::DecorationKind> kind;
        // S7 T14: for one read from disk, its two references as listed -- so a layer a later command took out, and an
        // undo after a save puts back, is listed again as those very streams.
        std::optional<std::pair<cos::CosObject, cos::CosObject>> listed;
    };
    // S7 T14: one decoration on a page -- its key, its kind, which side of the content, and what it draws for one not
    // yet written (null: one on disk, found by its mark).
    struct DecorationLayer {
        QString id;
        core::DecorationKind kind = core::DecorationKind::HeaderFooter;
        bool behind = false;
        std::shared_ptr<const core::PageDecoration> drawing;
        // For one read from disk: the stream that paints it and the form it paints, as listed (see `WrapLayer::listed`).
        std::optional<cos::CosObject> stream;
        std::optional<cos::CosObject> form;
        // S7 T15: a watermark keeping another's picture that is ON DISK -- the object that picture is, by reference.
        std::optional<cos::CosObject> source;
    };
    // A page's `/Thumb`: an image a command set (`flate` its pixels, compressed once), or a value as written --
    // a reference, or none -- or, for a page no save has written, whatever the page it is drawn from has (`keep`).
    struct ThumbState {
        bool image = false;
        bool keep = false;
        int width = 0;
        int height = 0;
        std::string flate;
        QString key;                                   // the command that set the image: names its stream
        std::optional<cos::CosObject> value;
    };
    // What a replace took, per page, so its undo puts it back.
    struct ReplacedSlot {
        int index = 0;
        long long number = 0;
        PageEntry entry;                                  // the walk's entry before
        int rotation = 0;                                 // the rotation it displayed at before
        std::vector<ListedEntry> listing;                 // its listing before
        std::optional<GraphPage> replacement;             // what it drew from before, if anything
        std::optional<NewPage> newPage;                   // a new page: what it was before
        std::optional<cos::CosObject> restored;           // its `restored_` entry before
        std::optional<cos::CosObject> onDisk;             // a page on disk: its dictionary when replaced
        std::optional<core::Page> drawnAs;
        std::optional<QString> graphOf;                   // its `graphOfPage_` entry before
        // S7 T9: what a box, wrap or thumbnail command had given it -- the old page's, put back by the undo.
        std::optional<core::PageBoxes> boxes;
        std::optional<std::vector<WrapLayer>> wraps;
        std::optional<ThumbState> thumb;
        std::optional<std::vector<DecorationLayer>> decorations;   // S7 T14
    };
    std::map<QString, std::vector<ReplacedSlot>> replacedStash_;

    // --- Boxes, content, labels and thumbnails (Stage 7 T9) -- see the header -------------------------------
    // Each keyed by the page OBJECT -- negative for a new page until a save numbers it -- so a page command that
    // moves, removes or puts back pages carries them with no work: a page not in the order is simply not composed.
    std::map<long long, core::PageBoxes> boxes_;          // what a box command made the page show
    std::map<QString, std::vector<std::pair<long long, core::PageBoxes>>> boxStash_;   // what each showed before
    std::map<long long, std::vector<WrapLayer>> wraps_;   // INNERMOST first; only pages a wrap touched
    // S7 T14: the decorations each page draws -- behind ones first, each side in drawing order; only pages a decoration
    // command touched -- and what each `takeDecorations` took, per page, so its restore puts it back.
    std::map<long long, std::vector<DecorationLayer>> decorations_;
    struct TakenDecorations {
        long long page = 0;
        std::optional<std::vector<DecorationLayer>> decorations;
        std::optional<std::vector<WrapLayer>> wraps;
    };
    std::map<QString, std::vector<TakenDecorations>> decorationStash_;
    // The layers page `index` draws now -- read from its contents the first time a command asks.
    std::vector<WrapLayer>& wrapsOf(int index);
    std::vector<DecorationLayer>& decorationsOf(int index);
    // S7 T15 (D7-45): what a page's decorations of `kind` are -- by id, in order, each with its record -- as held, or
    // read from its contents where nothing is held. Reads only.
    struct ListedDecoration {
        QString id;
        std::optional<QJsonObject> spec;
        std::optional<cos::CosObject> group;   // a watermark's optional-content group, by reference
    };
    std::vector<ListedDecoration> decorationsListed(int index, core::DecorationKind kind);
    // The same for a page's watermarks, a page no command holds and drawn as the file lists it read ONCE a revision
    // (`diskWatermarks_`, cleared by `adopt`) -- measured at T15 on pages-900.pdf with a print-only watermark saved on
    // every page: a later command's run and compose 11.84 ms when every compose read every page, against 0.85 ms with an
    // always-shown one, which needs no group.
    const std::vector<ListedDecoration>& watermarksListed(int index);
    std::map<long long, std::vector<ListedDecoration>> diskWatermarks_;
    std::vector<ListedDecoration> listedScratch_;
    // S7 T15: the picture watermark `id` draws -- its drawing, for one not yet written, or the object it paints on
    // disk -- wherever it is held: on a page, in a take's stash, or on disk.
    struct KeptSource {
        std::shared_ptr<const core::PageDecoration> drawing;
        std::optional<cos::CosObject> object;
    };
    std::optional<KeptSource> sourceOf(const QString& id);
    // S7 T15: each watermark group this compose wrote, by the watermark's id -- so every page's form names one object.
    std::map<QString, cos::CosRef> composedGroups_;
    // Stage 8c T7 (D8c-6): each header's, footer's or Bates run's emitter this compose, by its id -- given EVERY page's
    // lines before its fonts are written, so each face is one object across the pages -- and the fonts it wrote.
    struct ComposedText {
        std::unique_ptr<TypedTextWriter> writer;
        std::vector<cos::CosObject::Entry> fonts;
    };
    std::map<QString, ComposedText> composedText_;
    core::Result<const ComposedText*> composedText(const QString& id, AppearanceObjects& shared);
    // S7 T15: `/OCProperties` listing every print- or screen-only watermark group a page draws, and none other of ours.
    core::Status composeWatermarkGroups(std::map<long long, cos::CosObject>& pending);
    // `pending` page `written`'s `/Contents` and `/Resources` rebuilt for the layers it should draw -- see the header.
    core::Status composeContentLayers(int index, cos::CosObject& page, cos::ObjectDelta& delta, AppearanceObjects& shared);
    std::map<long long, ThumbState> thumbs_;
    std::map<QString, std::vector<std::pair<long long, ThumbState>>> thumbStash_;
    std::map<QString, std::vector<PageLabelRange>> labelStash_;   // the whole numbering each label command replaced
    bool labelsTouched_ = false;
    // What page `index` shows now, its `/Thumb` as the compose would write it, and the dictionary those are read from.
    core::PageBoxes shownBoxes(int index);
    ThumbState thumbOf(int index);
    std::optional<cos::CosObject> baseDictionary(int index);
    // A book name for page `index`'s objects: stable from one compose to the next.
    std::string pageBookName(int index) const;
    // Every page a box, wrap or thumbnail command touched, its dictionary changed into `pending` where it differs.
    core::Status composePageEdits(cos::ObjectDelta& delta, std::map<long long, cos::CosObject>& pending);
    // After a save renumbered new pages: each map above follows its page.
    void renumberPageEdits(const std::map<long long, long long>& numbers);
    // --- The outline (Stage 7 T11) -- see the header ----------------------------------------------------------
    // What an item's `/Dest` or `/A` will be: as its dictionary on disk has it, or the model's action with its page
    // resolved to an object -- negative for a new page until a save numbers it, none for no page. Stage 7 guide I-20:
    // this was `-1` for none, and -1 is also the FIRST new page's number, so a bookmark set to it was written with no
    // destination.
    struct OutlineTarget {
        bool disk = true;
        core::OutlineAction action;
        std::optional<long long> page;
    };
    struct HeldItem {
        core::OutlineItem properties;   // the model's item -- its children not kept here
        OutlineTarget target;
        std::vector<HeldItem> children;
    };
    // The disk's reading, through the ledger -- the outline, and every item read loose (one an edit took out of the
    // tree). Dropped by adopt.
    const OutlineReader::Reading& diskOutline();
    const std::map<std::string, cos::CosObject>& namedDestinations();
    const std::pair<core::OutlineItem, OutlineReader::Facts>* diskItem(const core::OutlineItemId& id);
    long long outlineNumber(const core::OutlineItemId& id) const;   // its object, or -1 for one never saved
    std::map<long long, int> placedPages() const;                    // every page of the desired order, new ones too
    // The model's view of `target` for item `id` now: its action, and where `Enter` goes.
    std::pair<core::OutlineAction, core::Destination> outlineView(const core::OutlineItemId& id, const OutlineTarget& target,
                                                                  const std::map<long long, int>& placed);
    core::Status composeOutline(cos::ObjectDelta& delta, std::map<long long, cos::CosObject>& pending);
    std::optional<std::vector<HeldItem>> outline_;                  // desired, once a bookmark command ran
    std::optional<OutlineReader::Reading> diskOutline_;
    std::optional<std::map<std::string, cos::CosObject>> named_;
    std::map<long long, std::optional<std::pair<core::OutlineItem, OutlineReader::Facts>>> looseItems_;
    std::map<QString, long long> outlineOnDisk_;                   // a created item -> where a save put it
    std::map<QString, long long> outlineComposed_;                 // ... and where the last compose numbered it
    std::optional<long long> outlineRootComposed_;                 // a root the last compose created

    // --- Link targets (Stage 7 T12, D7-12) -- see the header ---------------------------------------------------
    // A LINK's target the model SET: its action, and the page OBJECT a GoTo names, resolved WHEN THE COMMAND RAN from
    // the index the model gave it -- negative for a new page, numbered at compose; none for a GoTo with no page. A link
    // whose target is what its dictionary on disk says has no entry: those bytes are kept.
    struct LinkTarget {
        core::OutlineAction action;
        std::optional<long long> page;
    };
    // `annotation`'s target now -- refused, by key, for a GoTo past the last page or a target this build cannot write.
    core::Result<LinkTarget> resolveLinkTarget(const core::Annotation& annotation) const;
    // Whether the dictionary on disk for `id` already says what `target` says -- the same kind and fields, a GoTo to
    // the same page object and view.
    bool linkTargetOnDisk(const core::AnnotationId& id, const LinkTarget& target);
    // The page a target's GoTo is written as NOW: nullopt for none, or for a page the document no longer has.
    std::optional<cos::CosRef> linkPageReference(const core::AnnotationId& id) const;
    // `dictionary` with the target the model set for `id` written (`OutlineOps::withTarget`); unchanged for none.
    core::Result<cos::CosObject> withLinkTarget(cos::CosObject dictionary, const core::AnnotationId& id);
    std::map<core::AnnotationId, LinkTarget> linkTargets_;
    // A TARGET WHOSE PAGE IS GONE, kept ACROSS A SAVE: the save wrote the link with no target, and nothing on disk would
    // give the target back to an undo of the delete -- the repair's ledger holds only what the file held. Written again,
    // onto the link's dictionary as the file then has it, once the page is back (`composeParkedLinks`). And a command
    // that hands an UNRESOLVED GoTo for a link whose target is held on a page that is gone keeps that page: the model
    // cannot say which page an unresolved target named, and the sink can (T11's rule for an outline item).
    std::map<core::AnnotationId, LinkTarget> parkedLinks_;
    const LinkTarget* linkTargetOf(const core::AnnotationId& id) const;
    bool pagePresent(long long number) const;
    std::optional<long long> objectOnDisk(const core::AnnotationId& id) const;
    core::Status composeParkedLinks(std::map<long long, cos::CosObject>& pending);

    // --- Named destinations (Stage 7 T12, D7-10, D7-35) ----------------------------------------------------------
    // ONE ENTRY THE DOCUMENT SHOULD HAVE: its table and the bytes its key is written as, and either its value AS WRITTEN
    // (an entry the file holds, or one renamed from it) or a page object and a view to write a new array from. `page`
    // and `index` say where it points either way -- the page object (negative for a new page) or an integer page --
    // so a page the document no longer has leaves it out, as `ReferenceRepair` leaves one out on disk (D7-2).
    struct HeldDestination {
        core::NamedDestination::Form form = core::NamedDestination::Form::NameTree;
        std::string key;
        std::optional<cos::CosObject> keyObject;   // a tree key as the file writes it, when the key is the file's
        std::optional<cos::CosObject> value;       // as written; none: a new array from `page` and `view`
        std::optional<long long> page;
        int index = -1;
        core::Destination view;                    // the fit and its parameters, the page unresolved
    };
    const DestinationReader::Reading& diskDestinations();
    std::vector<HeldDestination> heldFromDisk();
    QString heldName(const HeldDestination& held) const;
    core::Destination placedNow(const HeldDestination& held, const std::map<long long, int>& placed) const;
    core::Status composeDestinations(cos::ObjectDelta& delta, std::map<long long, cos::CosObject>& pending);
    // WHETHER `name` IS IN THE PDF 1.1 DICTIONARY (D7-35) -- the desired table's answer once a destination command ran, else
    // the disk's -- so a link or a bookmark set to name it is written `/Dest /name`, a NAME, and one in the tree a string.
    bool namesDictionaryEntry(const QString& name);
    // `dictionary`, a GoToNamed's `/Dest` written in the form its table reaches it by.
    cos::CosObject withNamedForm(cos::CosObject dictionary, const core::OutlineAction& action);
    std::optional<std::vector<HeldDestination>> destinations_;   // desired, once a destination command ran
    std::optional<DestinationReader::Reading> diskDestinations_; // through the ledger; dropped by adopt
    // EVERY ENTRY THE DISK HAS HELD, as written -- kept across a save, so an entry a save left out (deleted, renamed) and
    // an undo puts back is written as the very pair it was, as an attachment is (D6-38) and an annotation is (D6-5).
    std::vector<HeldDestination> rememberedDestinations_;

    // --- The layers (Stage 7 T17) -- see the header ---------------------------------------------------------------------
    core::Status composeLayerEdits(cos::ObjectDelta& delta, std::map<long long, cos::CosObject>& pending);
    // S8 guide I-02: the merges, onto everything this compose writes -- see the header.
    void composeMerges(const cos::ObjectDelta& delta, std::map<long long, cos::CosObject>& pending);
    // Works out `mergedInto_`; where it is not what the last compose's was, nothing composed under that one is written again.
    void resolveMerges();
    // S8 guide I-04: what each object the save being adopted holds would be with no merge in force -- for those a merge may
    // have changed, by number. Empty when none was.
    core::Result<std::map<long long, cos::CosObject>> withoutMerges();
    cos::CosObject onSurvivors(cos::CosObject value) const;   // `value`, naming no merged group
    const core::LayerTree& layerBaseline();
    // Every group number the desired tree no longer holds and the baseline did: deleted, or merged into another.
    std::set<long long> removedLayers();
    std::optional<core::LayerTree> layers_;            // desired, once a layer command ran
    std::optional<core::LayerTree> layerBaseline_;     // the disk's as the model knows it; read lazily, set by adopt
    std::map<QString, long long> layersComposed_;      // a created group -> the number the last compose gave it
    std::map<QString, long long> layersOnDisk_;        // a created group -> where a save put it
    std::optional<std::set<long long>> layerReferences_;   // objects naming a group, this revision (a merge's walk)
    std::map<long long, cos::CosObject> mergedInto_;   // a merged group's number -> a reference to the one it went into
    bool mergesToWrite_ = false;                       // the disk's objects may still name one: no save has written it
    bool mergesSuspended_ = false;                     // composing what the document would be without them (`withoutMerges`)

    // --- The tag tree (Stage 7 T18) -- see the header ------------------------------------------------------------------
    core::Status composeStructureEdits(std::map<long long, cos::CosObject>& pending);
    const core::TagTree& structureBaseline();
    std::optional<core::TagTree> structure_;            // desired, once a structure command ran
    std::optional<core::TagTree> structureBaseline_;    // the disk's as the model knows it; read lazily, set by adopt

    // --- The metadata (Stage 8 T5) -- see the header ----------------------------------------------------------------------
    std::optional<core::Metadata> metadata_;            // desired, once a metadata command ran; dropped by a save
    // --- Form fields' values (Stage 9 T5) -- see the header ---------------------------------------------------------------
    const core::FormModel::Reading& diskForms();
    core::Status composeFieldValues(cos::ObjectDelta& delta, std::map<long long, cos::CosObject>& pending);
    // S9 T9 (D9-20): the catalog's `/OpenAction`, where clearing the form on open differs from the disk.
    core::Status composeOpenAction(std::map<long long, cos::CosObject>& pending);
    // One request a field's appearance build made of the compose's objects, and what it was answered.
    struct FieldObjectCall {
        enum class Kind { Shared, Stream, Reserved } kind = Kind::Shared;
        std::string key;
        cos::CosObject object;
        std::string data;
        cos::CosRef answered;
    };
    struct FieldBuild {
        core::FormField field;
        std::vector<FieldAppearances> built;   // one per widget
        std::vector<FieldObjectCall> calls;
    };
    core::Result<const std::vector<FieldAppearances>*> fieldAppearances(const core::FormField& field, AppearanceObjects& objects);
    std::map<core::FieldId, core::FormField> fieldValues_;          // desired, only where it differs from the disk
    std::optional<core::FormModel::Reading> diskForms_;              // read lazily, dropped by adopt
    std::map<core::FieldId, QString> diskDisplay_;                   // the display a save wrote, while the file still holds it
    std::map<long long, cos::CosObject> fieldOriginals_;             // each dictionary before RawPage first wrote it
    std::map<core::FieldId, FieldBuild> fieldBuilds_;                // dropped by adopt, with the book
    std::vector<FormFieldOps::Expected> composedFields_;             // what the last compose wrote
    std::optional<bool> clearOnOpen_;                                // S9 T9: desired, only where it differs from the disk
    long long fieldBuildsMade_ = 0;
    long long fieldBuildsReused_ = 0;
    std::optional<MetadataOps::Reading> diskMetadata_;  // read lazily, dropped by adopt
    std::optional<QDateTime> modified_;                 // the save's date (D8-9)
    MetadataOps::Expected composedMetadata_;            // what the last compose wrote

    // --- Flattening (Stage 8 T6) -- see the header ----------------------------------------------------------------------
    // The form XObject a flatten decoration paints -- each baked annotation's own appearance, placed by §12.5.5 -- and its
    // content, for a decoration not yet on disk.
    core::Result<std::pair<cos::CosObject, std::string>> flattenForm(const core::PageDecoration& decoration, const QString& id,
                                                                     cos::ObjectDelta& delta, AppearanceObjects& shared,
                                                                     const std::string& name);
    // One annotation's normal appearance as it draws now: a reference to the form, and its geometry; nothing for none.
    core::Result<std::optional<std::pair<cos::CosObject, cos::CosObject>>> flattenAppearance(const core::Annotation& annotation,
                                                                                             cos::ObjectDelta& delta,
                                                                                             AppearanceObjects& shared,
                                                                                             const std::string& name);
    void captureFormLedger();
    core::Status composeFlattenedFields(std::map<long long, cos::CosObject>& pending);
    std::set<long long> flattenedWidgets() const;
    std::map<QString, std::set<long long>> flattenedWidgets_;   // by the command's key: the widgets it baked
    std::map<long long, cos::CosObject> formLedger_;          // the field tree before any flatten, kept across saves
    long long formHolder_ = -1;                               // the object holding /AcroForm's fields
};

} // namespace rawpage::pdf::ops

#endif // RAWPAGE_PDF_OPS_MUTATIONSINKIMPL_H
