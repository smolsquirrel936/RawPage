// pdf/ops/StructureOps -- the document's structure tree, read and written first-party. Stage 7 T18, decisions D7-10 and
// D7-48 (`Stage7-Assembly-Plan.md` §3); the model is `core/doc/TagTree`, whose header says what a command changes.
//
// ===========================================================================================
// READ: THE WHOLE TREE (`read`)
// ===========================================================================================
// The catalog's `/Lang`, and from `/StructTreeRoot` its `/RoleMap` and every element reached through `/K` in order --
// each one's `/S`, `/T`, `/Lang` and `/Pg`, and its kids: elements, marked-content sequences (an integer MCID, or an
// `/MCR` with its own `/Pg` and perhaps a `/Stm`) and objects (`/OBJR`). A kid's PARENT is the element whose `/K` holds
// it, not what its `/P` says. Pages are page indices from the page walk. Hostile input is bounded, not trusted: an
// element reached twice (`error.tag.reachedTwice` -- a cycle, or one element under two parents), one deeper than
// `kMaxTagDepth` (`error.tag.tooDeep`) and a tree past `kMaxTagElements` (`error.tag.tooMany`) are read up to the bound
// and the tree is READ-ONLY. An element written directly inside its parent takes a NEGATIVE id and is never edited.
//
// ===========================================================================================
// COMPOSE: ONLY WHAT A COMMAND CAN CHANGE (`compose`)
// ===========================================================================================
// The model against the BASELINE -- the tree the disk holds as the model last knew it -- in type, language, parent and
// the order of each list's element kids, never in pages (a page command moves those, and they are not written from
// here). An element that changed is its dictionary again, every other key kept: `/S`; `/Lang` set or removed; and for a
// move, `/P` naming its new parent and -- where it had no `/Pg` of its own and its new place would give its content
// another page -- the `/Pg` its old place gave it (D7-48(d)). A list whose element kids changed is written again: the
// kids AS THE DISK WRITES THEM, each content item matched to the model's in order (an MCID by its number, an object by
// its number), the elements in the model's order, and a disk kid the model does not know kept where it was. A `/K`
// held in an object of its own is that object written. No content stream and no `/ParentTree` is touched.
//
// ===========================================================================================
// EXPORT (`writeExport`)
// ===========================================================================================
// `core::exportTags` written through `AttachmentFiles::write` -- `QSaveFile`, nothing left by a failed write, a file
// already there replaced only when asked -- so the export needs no layer-lint waiver (A-09), as the bookmarks' does not.

#ifndef RAWPAGE_PDF_OPS_STRUCTUREOPS_H
#define RAWPAGE_PDF_OPS_STRUCTUREOPS_H

#include "core/Result.h"
#include "core/doc/TagTree.h"
#include "pdf/cos/CosObject.h"
#include "pdf/cos/XrefTable.h"

#include <QString>

#include <functional>
#include <map>
#include <optional>
#include <set>

namespace rawpage::pdf::ops {

class StructureOps {
public:
    // The tree `table`'s document holds -- an untagged one's is empty, with the catalog's language. See the header.
    static core::TagTree read(cos::XrefTable& table);

    // THE COMPOSE (see the header). `current` answers an object as this compose holds it now -- what an earlier part of
    // it wrote (the page-delete repair among them), else the disk's; every object to write goes into `pending`. `gone`
    // are the page objects the document no longer has: a page an element inherited is written onto it only where it is
    // not one of them. Refused by key: an element of the model
    // the disk does not hold or does not hold as a dictionary (`error.tag.notWritten`), a move to the root of a tree
    // whose root is no object of its own (`error.tag.rootNotObject`).
    using Current = std::function<std::optional<cos::CosObject>(long long)>;
    static core::Status compose(cos::XrefTable& table, const core::TagTree& baseline, const core::TagTree& model,
                                const Current& current, const std::set<long long>& gone,
                                std::map<long long, cos::CosObject>& pending);

    // THE CHECK `RevisionWriter::verify` AND `adopt()` SHARE: the tree `written` holds says, for every editable element
    // of `model`, its type, its language, its parent and its element kids in order -- and the document's language.
    static core::Status reconcile(cos::XrefTable& written, const core::TagTree& model);

    // The export (see the header): `error.tag.exportExists`, `error.tag.exportFailed`.
    static core::Status writeExport(const core::TagTree& tree, core::TagExportFormat format, const QString& path, bool overwrite);
};

} // namespace rawpage::pdf::ops

#endif // RAWPAGE_PDF_OPS_STRUCTUREOPS_H
