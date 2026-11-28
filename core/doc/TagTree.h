// core/doc/TagTree -- the document's logical structure as the domain sees it. Stage 7 T18, decisions D7-10 and D7-48
// (`Stage7-Assembly-Plan.md` §3): the structure tree's elements -- each one's type (`/S`) and the standard type the
// `/RoleMap` makes of it, its title (`/T`), its language (`/Lang`), its page and its kids in logical order -- with the
// document's own language (the catalog's `/Lang`).
//
// ---------------------------------------------------------------------------------------------
// WHY IT SURVIVED THE ACCESSIBILITY REMOVAL (2026-08-23)
// ---------------------------------------------------------------------------------------------
// Not as an accessibility feature: this is Write mode's structure under decision O2 (`Implementation-Plan.md` §8), where
// Stage 13's composer writes the tree and its converter reads it back (`Architecture-FileMap.md` flow H). No alt text, no
// table scope, no checker -- `Features.md` -> *Removed from scope*.
//
// ---------------------------------------------------------------------------------------------
// READ FIRST-PARTY, AND HELD TO PDFIUM ONLY BY THE SUITE
// ---------------------------------------------------------------------------------------------
// `pdf/ops/StructureOps::read` reads the whole tree from the catalog's `/StructTreeRoot`; PDFium's structure API
// (`fpdf_structtree.h`) reads it PAGE BY PAGE and names no object, so it cannot be the editing reading. The suite holds
// the two to agree (Stage 7 guide A-110, A-111); the product does not compare them at open, as it compares the outline's
// readings (D7-48(a)). What the walk cannot read whole it says -- an element reached twice (a cycle, or one element
// shared by two parents), more than `kMaxTagElements`, deeper than `kMaxTagDepth` -- and the tree is then SHOWN AND
// READ-ONLY (`status()`), with what was read before the bound.
//
// ---------------------------------------------------------------------------------------------
// WHAT A COMMAND CHANGES, AND WHAT IT NEVER TOUCHES (Q2, D7-48)
// ---------------------------------------------------------------------------------------------
// Three commands (`core/cmd/commands/StructureCommands`) change it: an element RETYPED, an element MOVED with everything
// under it, and a LANGUAGE set on an element or on the document. Each hands the sink the tree WHOLE, as the layers' and
// the outline's commands hand theirs. None touches a content stream or the parent tree: an element keeps every marked-
// content sequence and object it owns, so which element owns an MCID never changes. Adding and deleting tags, marking an
// artifact, a language on a run and auto-tagging rewrite content, and are Stage 10's (Q2).
//
// ---------------------------------------------------------------------------------------------
// PAGES ARE INDICES, REMAPPED (D7-3)
// ---------------------------------------------------------------------------------------------
// An element's page and each content item's are page INDICES -- what the pane shows and the overlay draws on -- carried
// through every page command by `applyPageMap`. A removed page takes its content items with it and clears an element's
// own page, as the file's repair does (D7-2, `pdf/ops/ReferenceRepair`). The sink never writes a page from here: it
// compares only what a command can change (type, language, parent, the order of an element's kids).

#ifndef RAWPAGE_CORE_DOC_TAGTREE_H
#define RAWPAGE_CORE_DOC_TAGTREE_H

#include "core/Geometry.h"
#include "core/Result.h"

#include <QByteArray>
#include <QString>

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <vector>

namespace rawpage::core {

class PageMap;

// THE BOUNDS a reader, a command and a replay share -- far past any real document's.
inline constexpr std::size_t kMaxTagElements = 100000;
inline constexpr int kMaxTagDepth = 64;
inline constexpr qsizetype kMaxTagTypeLength = 127;      // a PDF name's own limit
inline constexpr qsizetype kMaxTagLanguageLength = 64;
inline constexpr qsizetype kMaxTagTitleLength = 4096;    // a title is read up to this, never written
inline constexpr int kMaxRoleMapDepth = 16;              // `/RoleMap` followed this far, then the type as written

// WHICH ELEMENT: its object number, for the life of the document. 0 is the ROOT -- the structure tree root, which is the
// document's row. A NEGATIVE id is an element written DIRECTLY inside its parent rather than as an object of its own: it
// is read, shown and kept, and no command edits, moves or moves anything into it (`error.tag.notEditable`).
using TagElementId = long long;
inline constexpr TagElementId kTagRoot = 0;

// ONE CONTENT ITEM an element owns: a marked-content sequence (an MCID, written as an integer or an `/MCR`) or an object
// (`/OBJR` -- an annotation, a form XObject). `page` is where it is, an index; -1 for none or a page the document no
// longer has. `inStream` is an `/MCR` naming a content stream other than the page's own (`/Stm`): its MCID is that
// stream's, so the order overlay does not box it.
struct TagContent {
    enum class Kind : std::uint8_t { MarkedContent, Object };
    Kind kind = Kind::MarkedContent;
    int mcid = -1;
    long long object = -1;
    int page = -1;
    bool inStream = false;
    friend bool operator==(const TagContent&, const TagContent&) = default;
};

// ONE KID, in logical order: an element (by id) or a content item.
struct TagKid {
    TagElementId element = kTagRoot;   // meaningful when `isElement`
    bool isElement = false;
    TagContent content;
    friend bool operator==(const TagKid&, const TagKid&) = default;

    static TagKid ofElement(TagElementId id);
    static TagKid ofContent(TagContent content);
};

struct TagElement {
    TagElementId id = kTagRoot;
    TagElementId parent = kTagRoot;
    QString type;       // `/S` as written
    QString title;      // `/T`, read only
    QString language;   // `/Lang`; empty for none -- the element then inherits
    int page = -1;      // its own `/Pg`, an index; -1 for none
    std::vector<TagKid> kids;
    friend bool operator==(const TagElement&, const TagElement&) = default;

    bool isEditable() const noexcept { return id > 0; }
};

// ONE ROW of the logical order -- what the pane lists, the export writes and the overlay numbers.
struct TagRow {
    TagElementId id = kTagRoot;
    int depth = 1;   // 1 at the top level
};

// THE ORDER OVERLAY'S INPUT FOR ONE PAGE: each element owning marked content on it, in logical order, with the MCIDs it
// owns there. An element appears once, however its content interleaves with others'.
struct TagOnPage {
    TagElementId id = kTagRoot;
    std::vector<int> mcids;
};

// What the engine says one MCID draws on one page: the union of the bounds of every page object marked with it.
struct MarkedContentBox {
    int mcid = -1;
    PdfRect bounds;
};

// AND WHAT THE OVERLAY DRAWS: a numbered box per element, 1 ... n per page in logical order, round the union of its
// MCIDs' boxes. An element whose content draws nothing has no box and takes no number.
struct TagOrderBox {
    int page = -1;
    int number = 0;
    TagElementId id = kTagRoot;
    PdfRect bounds;
};

// THE HEADINGS THE TREE NAMES ON ONE PAGE (D7-10's source): each element whose standard type is `H` (level 1) or
// `H1` ... `H6`, in logical order, with its MCIDs on that page -- the engine reads the text they draw.
struct TagHeading {
    int level = 0;
    std::vector<int> mcids;
};

class TagTree {
public:
    // ---- What was read ----------------------------------------------------------------------------------------------
    // The catalog names a structure tree root: whether the document is TAGGED. An untagged document still has a
    // language of its own, and the root's row says so.
    bool tagged() const noexcept { return tagged_; }
    void setTagged(bool tagged) noexcept { tagged_ = tagged; }
    const QString& language() const noexcept { return language_; }   // the catalog's `/Lang`
    void setLanguage(QString language) { language_ = std::move(language); }
    // `/RoleMap`: a type as written -> the type it maps to. Read only.
    const std::map<QString, QString>& roleMap() const noexcept { return roleMap_; }
    std::map<QString, QString>& roleMap() noexcept { return roleMap_; }
    // The root's kids, in logical order.
    const std::vector<TagKid>& rootKids() const noexcept { return rootKids_; }
    std::vector<TagKid>& rootKids() noexcept { return rootKids_; }
    // Every element, in the order read; looked up by id.
    const std::vector<TagElement>& elements() const noexcept { return elements_; }
    // Adds `element` (its id unique, not the root) -- for a reader; refused past `kMaxTagElements`.
    Status add(TagElement element);
    std::size_t size() const noexcept { return elements_.size(); }
    bool isEmpty() const noexcept { return elements_.empty(); }

    // WHETHER IT MAY BE EDITED: success, or the refusal (see the header). A default tree is an assessed, untagged one.
    const Status& status() const noexcept { return status_; }
    void setStatus(Status status) { status_ = std::move(status); }
    static TagTree refused(Error why);

    // ---- Reading it --------------------------------------------------------------------------------------------------
    const TagElement* find(TagElementId id) const;
    // The parent of `id`: an element, the root (`kTagRoot`), or nullopt for an id not here.
    std::optional<TagElementId> parentOf(TagElementId id) const;
    // `id`'s element kids, in order -- the root's for `kTagRoot`.
    std::vector<TagElementId> elementKids(TagElementId id) const;
    // True when `id` is `ancestor` or lies under it (the root is above everything).
    bool isWithin(TagElementId id, TagElementId ancestor) const;
    // Every element, depth first in logical order.
    std::vector<TagRow> preorder() const;
    // The type `/RoleMap` makes of `type` -- followed up to `kMaxRoleMapDepth`, stopping at a standard type or at a type
    // it maps to itself; the type as written when the chain does not end.
    QString standardType(const QString& type) const;
    // The language in force at `id`: its own, else its nearest ancestor's, else the document's. The root's is the
    // document's. Empty for none.
    QString effectiveLanguage(TagElementId id) const;
    // The page an element is on: its own, else its nearest ancestor's; -1 for none.
    int effectivePage(TagElementId id) const;
    // THE ORDER OVERLAY'S INPUT (see `TagOnPage`) and D7-10'S HEADINGS for page `page`. A content item's page is
    // already resolved -- its own `/Pg`, else its element's chain -- by the reader, once.
    std::vector<TagOnPage> onPage(int page) const;
    std::vector<TagHeading> headingsOn(int page) const;

    // ---- The editing half: each refused changing nothing -------------------------------------------------------------
    // `id`'s type to `type` -- a standard type or one the `/RoleMap` names (`isKnownType`). Refused: an id not here or not
    // editable, a type unknown, the same type.
    Status retype(TagElementId id, const QString& type);
    // `id` with everything under it to `parent`'s kids (an element, or the root), before the `position`-th of its ELEMENT
    // kids -- at the end for `position` equal to their count. Its content items keep their order. A language or a page
    // `id` INHERITED is made its own when the new place would give it another, so the move changes where it stands and
    // nothing it means (D7-48(d)) -- the sink writes the same `/Pg` from the file's own chain (see
    // `MutationSink::setStructure`). Refused: an id not here or not editable, a parent not here or not editable, `id`
    // itself or under it, a position out of range, the place it is at already.
    Status move(TagElementId id, TagElementId parent, int position);
    // The language of `id` -- `kTagRoot` for the document's -- to `language`; empty clears it. Refused: an id not here or
    // not editable, a language not `isWritableLanguage`, the same language.
    Status setElementLanguage(TagElementId id, const QString& language);

    // D7-3: every page index carried through `map`; a content item on a removed page is dropped, and an element's own
    // page on one cleared -- what the file's repair does to the same tree.
    void applyPageMap(const PageMap& map);

    // The bounds; every id unique and not the root; every kid element present, under the parent it says, reached once
    // from the root; no type, language or title past its bound.
    Status validate() const;

    // Every element and every field, the root's kids, the languages and the role map, in order, and whether it may be
    // edited -- `Document::modelHash`'s input.
    QByteArray digest() const;

private:
    TagElement* findMutable(TagElementId id);
    std::vector<TagKid>* kidsOf(TagElementId id);
    const std::vector<TagKid>* kidsOf(TagElementId id) const;
    void indexElements();

    bool tagged_ = false;
    QString language_;
    std::map<QString, QString> roleMap_;
    std::vector<TagKid> rootKids_;
    std::vector<TagElement> elements_;
    std::map<TagElementId, std::size_t> index_;
    Status status_;
};

// ISO 32000-1 14.8.4's standard structure types -- the types a retype offers before the role map's own.
const std::vector<QString>& standardStructureTypes();
bool isStandardStructureType(const QString& type);
// A type a retype may write in `tree`: a standard one, or one its `/RoleMap` names.
bool isKnownType(const TagTree& tree, const QString& type);
// A language a command may write: empty (none), or a tag of 1 ... `kMaxTagLanguageLength` characters shaped as
// RFC 5646's -- `[A-Za-z]{1,8}` then any number of `-[A-Za-z0-9]{1,8}`.
bool isWritableLanguage(const QString& language);
// The heading level a standard type is: `H` 1, `H1` ... `H6` their number, anything else 0.
int headingLevelOf(const QString& standardType);

// THE OVERLAY'S BOXES for one page (see `TagOrderBox`): `onPage` numbered in order against what the engine measured.
std::vector<TagOrderBox> orderBoxes(int page, const std::vector<TagOnPage>& elements, const std::vector<MarkedContentBox>& measured);

// =====================================================================================================================
// THE TREE'S EXPORT -- D7-25 (*export the document's tag tree*, brought in from Stage 8), Stage 7 guide A-127
// =====================================================================================================================
// Every element in logical order with its type, its standard type where the role map makes it another, its title and
// its language -- the document's language first -- and nothing else: no page, no content item, no object number.
enum class TagExportFormat : std::uint8_t { Text, Xml };
// `Text`: a first line `Document` (with `lang=` when the document has one), then one line per element indented two
// spaces a level -- `Type`, ` -> Standard` when mapped, ` "title"` when it has one, ` lang=xx` when it has its own.
// `Xml`: `<tags lang="...">` with one `<element type=... standard=... title=... lang=...>` per element, nested.
QByteArray exportTags(const TagTree& tree, TagExportFormat format);

} // namespace rawpage::core

#endif // RAWPAGE_CORE_DOC_TAGTREE_H
