#include "pdf/ops/StructureOps.h"

#include "pdf/ops/AnnotationOps.h"
#include "pdf/ops/AttachmentFiles.h"
#include "pdf/ops/EmbeddedFileReader.h"
#include "pdf/ops/PageOps.h"

#include <algorithm>
#include <set>
#include <vector>

namespace rawpage::pdf::ops {

using cos::CosObject;
using core::TagContent;
using core::TagElement;
using core::TagElementId;
using core::TagKid;
using core::TagTree;

namespace {

CosObject resolvedIn(cos::XrefTable& table, const CosObject& value)
{
    if (!value.isReference()) return value;
    auto fetched = table.fetch(value.reference().number);
    if (!fetched) return CosObject::makeNull();
    CosObject out = fetched.value().object;
    out.clearSpansRecursively();
    return out;
}

long long generationIn(const cos::XrefTable& table, long long number)
{
    const cos::XrefEntry* entry = table.find(number);
    return entry != nullptr && entry->type == cos::XrefEntryType::InFile ? entry->field3 : 0;
}

core::Error tagWriteError(const char* key, long long detail = -1)
{
    return core::Error{core::ErrorCode::Corrupted, QLatin1String(key), detail >= 0 ? QString::number(detail) : QString()};
}

QString textOf(const CosObject& value, qsizetype bound)
{
    if (!value.isString()) return QString();
    return EmbeddedFileReader::decodeTextString(value.text()).left(bound);
}

// `/Type /MCR` or `/Type /OBJR`: a content item rather than an element.
bool isContentDictionary(const CosObject& value)
{
    if (!value.isDictionary()) return false;
    const CosObject& type = value.get("Type");
    return type.isName() && (type.text() == "MCR" || type.text() == "OBJR");
}

// A content item read from its value -- the integer, or the dictionary -- on the page its owner's chain gives it.
std::optional<TagContent> contentOf(const CosObject& value, int ownerPage, const std::map<long long, int>& pageIndex)
{
    TagContent out;
    out.page = ownerPage;
    if (value.isInteger()) {
        out.kind = TagContent::Kind::MarkedContent;
        out.mcid = static_cast<int>(std::clamp<long long>(value.integerValue(), -1, 0x7fffffff));
        return out;
    }
    if (!isContentDictionary(value)) return std::nullopt;
    if (const CosObject& page = value.get("Pg"); page.isReference()) {
        const auto found = pageIndex.find(page.reference().number);
        out.page = found != pageIndex.end() ? found->second : -1;
    }
    if (value.get("Type").text() == "MCR") {
        out.kind = TagContent::Kind::MarkedContent;
        out.mcid = static_cast<int>(std::clamp<long long>(value.get("MCID").integerValue(-1), -1, 0x7fffffff));
        out.inStream = value.has("Stm");
    } else {
        out.kind = TagContent::Kind::Object;
        const CosObject& object = value.get("Obj");
        out.object = object.isReference() ? object.reference().number : -1;
    }
    return out;
}

std::vector<CosObject> kidItems(const CosObject& kids)
{
    if (kids.isArray()) return kids.items();
    if (kids.isNull()) return {};
    return {kids};
}

// ---- The compose's view of one list of kids, as the disk writes it ---------------------------------------------------

struct DiskKid {
    enum class Kind { Element, DirectElement, Content, Other } kind = Kind::Other;
    long long element = -1;   // Element: its number
    TagContent::Kind contentKind = TagContent::Kind::MarkedContent;
    long long key = -1;       // Content: the MCID, or the object an OBJR names
    CosObject value;          // as written
    bool used = false;
};

std::vector<DiskKid> classify(const std::vector<CosObject>& items, const StructureOps::Current& current)
{
    std::vector<DiskKid> out;
    out.reserve(items.size());
    for (const CosObject& item : items) {
        DiskKid kid;
        kid.value = item;
        CosObject value = item;
        if (item.isReference()) {
            std::optional<CosObject> fetched = current(item.reference().number);
            value = fetched ? *fetched : CosObject::makeNull();
        }
        if (value.isInteger()) {
            kid.kind = DiskKid::Kind::Content;
            kid.contentKind = TagContent::Kind::MarkedContent;
            kid.key = value.integerValue();
        } else if (isContentDictionary(value)) {
            kid.kind = DiskKid::Kind::Content;
            if (value.get("Type").text() == "MCR") {
                kid.contentKind = TagContent::Kind::MarkedContent;
                kid.key = value.get("MCID").integerValue(-1);
            } else {
                kid.contentKind = TagContent::Kind::Object;
                kid.key = value.get("Obj").isReference() ? value.get("Obj").reference().number : -1;
            }
        } else if (value.isDictionary()) {
            kid.kind = item.isReference() ? DiskKid::Kind::Element : DiskKid::Kind::DirectElement;
            if (item.isReference()) kid.element = item.reference().number;
        }
        out.push_back(std::move(kid));
    }
    return out;
}

// THE KIDS WRITTEN AGAIN (see the header): `model`'s order, the disk's values.
std::vector<CosObject> rebuiltKids(cos::XrefTable& table, const std::vector<TagKid>& model, std::vector<DiskKid> disk)
{
    std::vector<CosObject> out;
    std::size_t flushed = 0;   // every disk kid before this one is placed or matched
    const auto flushBefore = [&](std::size_t end) {
        for (; flushed < end; ++flushed) {
            DiskKid& kid = disk[flushed];
            if (kid.used || kid.kind == DiskKid::Kind::Element) continue;   // an element goes where the model says
            if (kid.kind == DiskKid::Kind::DirectElement) continue;          // matched in order below, or kept at the end
            kid.used = true;
            out.push_back(kid.value);
        }
    };
    for (const TagKid& kid : model) {
        if (kid.isElement && kid.element > 0) {
            out.push_back(CosObject::makeReference(kid.element, generationIn(table, kid.element)));
            for (DiskKid& d : disk) {
                if (!d.used && d.kind == DiskKid::Kind::Element && d.element == kid.element) {
                    d.used = true;
                    break;
                }
            }
            continue;
        }
        // A DIRECT element, or a content item: the next of its kind the disk holds, kept as written.
        std::size_t match = disk.size();
        for (std::size_t j = 0; j < disk.size(); ++j) {
            const DiskKid& d = disk[j];
            if (d.used) continue;
            if (kid.isElement ? d.kind == DiskKid::Kind::DirectElement
                              : (d.kind == DiskKid::Kind::Content && d.contentKind == kid.content.kind
                                 && d.key == (kid.content.kind == TagContent::Kind::Object ? kid.content.object
                                                                                           : static_cast<long long>(kid.content.mcid)))) {
                match = j;
                break;
            }
        }
        if (match == disk.size()) continue;   // the disk no longer holds it -- a removed page's, which the repair drops
        flushBefore(match);
        disk[match].used = true;
        out.push_back(disk[match].value);
    }
    flushBefore(disk.size());
    // A direct element the model did not place is kept, at the end: nothing moves one.
    for (DiskKid& d : disk) {
        if (!d.used && d.kind == DiskKid::Kind::DirectElement) out.push_back(d.value);
    }
    return out;
}

std::vector<TagElementId> elementKidIds(const std::vector<TagKid>& kids)
{
    std::vector<TagElementId> out;
    for (const TagKid& kid : kids)
        if (kid.isElement) out.push_back(kid.element);
    return out;
}

} // namespace

// =====================================================================================================================
// read
// =====================================================================================================================

TagTree StructureOps::read(cos::XrefTable& table)
{
    TagTree tree;
    const CosObject catalog = resolvedIn(table, table.trailer().get("Root"));
    if (!catalog.isDictionary()) return tree;
    tree.setLanguage(textOf(resolvedIn(table, catalog.get("Lang")), core::kMaxTagLanguageLength));
    const CosObject root = resolvedIn(table, catalog.get("StructTreeRoot"));
    if (!root.isDictionary()) return tree;
    tree.setTagged(true);

    const CosObject roleMap = resolvedIn(table, root.get("RoleMap"));
    if (roleMap.isDictionary()) {
        for (const CosObject::Entry& entry : roleMap.entries()) {
            if (entry.value.isName())
                tree.roleMap().emplace(QString::fromUtf8(entry.key.c_str()), QString::fromUtf8(entry.value.text().c_str()));
        }
    }

    std::map<long long, int> pageIndex;
    if (auto walk = PageOps::walk(table)) {
        for (std::size_t i = 0; i < walk.value().pages.size(); ++i) pageIndex.emplace(walk.value().pages[i].number, static_cast<int>(i));
    }

    // ITERATIVE, depth first, each element read once: its kids listed in order, its element kids pushed to be read --
    // in reverse, so the tree's own order is the order elements are added.
    struct Visit {
        CosObject item;        // the kid as its parent writes it
        TagElementId id;       // its object number, or the negative id a direct element is given
        TagElementId parent;
        int parentPage;
        int depth;
    };
    std::vector<Visit> stack;
    std::set<long long> seen;
    long long nextDirect = -1;
    core::Status status;
    const auto refuse = [&status](const char* key, long long detail) {
        if (status) status = tagWriteError(key, detail);
    };

    // The kids of one list: content read in place, elements given ids and queued. Returns the list.
    const auto readKids = [&](const CosObject& kids, TagElementId owner, int ownerPage, int depth) {
        std::vector<TagKid> out;
        std::vector<Visit> queued;
        // `/K` held as an object of its own is that ARRAY; a reference to anything else is ONE kid, the reference itself --
        // resolved here it would read as an element written in place, with no object number to edit it by.
        const CosObject held = resolvedIn(table, kids);
        const std::vector<CosObject> items = held.isArray() ? held.items() : kidItems(kids);
        for (const CosObject& item : items) {
            CosObject value = resolvedIn(table, item);
            if (std::optional<TagContent> content = contentOf(value, ownerPage, pageIndex)) {
                out.push_back(TagKid::ofContent(*content));
                continue;
            }
            if (!value.isDictionary()) continue;   // unreadable: kept on disk by the compose, not shown
            TagElementId id = 0;
            if (item.isReference()) {
                id = item.reference().number;
                if (!seen.insert(id).second) {
                    refuse("error.tag.reachedTwice", id);
                    continue;
                }
            } else {
                id = nextDirect--;
            }
            if (depth > core::kMaxTagDepth) {
                refuse("error.tag.tooDeep", core::kMaxTagDepth);
                continue;
            }
            out.push_back(TagKid::ofElement(id));
            queued.push_back(Visit{item, id, owner, ownerPage, depth});
        }
        for (auto it = queued.rbegin(); it != queued.rend(); ++it) stack.push_back(*it);
        return out;
    };

    tree.rootKids() = readKids(root.get("K"), core::kTagRoot, -1, 1);
    while (!stack.empty()) {
        const Visit visit = stack.back();
        stack.pop_back();
        if (tree.size() >= core::kMaxTagElements) {
            refuse("error.tag.tooMany", static_cast<long long>(core::kMaxTagElements));
            break;
        }
        const CosObject value = resolvedIn(table, visit.item);
        TagElement element;
        element.id = visit.id;
        element.parent = visit.parent;
        element.type = value.get("S").isName() ? QString::fromUtf8(value.get("S").text().c_str()).left(core::kMaxTagTypeLength) : QString();
        element.title = textOf(resolvedIn(table, value.get("T")), core::kMaxTagTitleLength);
        element.language = textOf(resolvedIn(table, value.get("Lang")), core::kMaxTagLanguageLength);
        if (const CosObject& page = value.get("Pg"); page.isReference()) {
            const auto found = pageIndex.find(page.reference().number);
            element.page = found != pageIndex.end() ? found->second : -1;
        }
        element.kids = readKids(value.get("K"), element.id, element.page >= 0 ? element.page : visit.parentPage, visit.depth + 1);
        if (core::Status added = tree.add(std::move(element)); !added) refuse("error.tag.tooMany", static_cast<long long>(core::kMaxTagElements));
    }
    tree.setStatus(status);
    return tree;
}

// =====================================================================================================================
// compose
// =====================================================================================================================

core::Status StructureOps::compose(cos::XrefTable& table, const TagTree& baseline, const TagTree& model, const Current& current,
                                   const std::set<long long>& gone, std::map<long long, CosObject>& pending)
{
    const CosObject& rootRef = table.trailer().get("Root");
    if (!rootRef.isReference()) return tagWriteError("error.pdf.objectMissing");
    const long long catalogNumber = rootRef.reference().number;
    const auto catalogNow = [&]() -> std::optional<CosObject> {
        std::optional<CosObject> value = current(catalogNumber);
        if (!value || !value->isDictionary()) return std::nullopt;
        return value;
    };

    // 1. THE DOCUMENT'S LANGUAGE -- the catalog's `/Lang`.
    if (model.language() != baseline.language()) {
        std::optional<CosObject> catalog = catalogNow();
        if (!catalog) return tagWriteError("error.pdf.objectMissing", catalogNumber);
        pending.insert_or_assign(catalogNumber, model.language().isEmpty()
                                                    ? AnnotationOps::withoutEntry(*catalog, "Lang")
                                                    : AnnotationOps::withEntry(*catalog, "Lang", AnnotationOps::textString(model.language())));
    }
    if (model.isEmpty() && baseline.isEmpty()) return core::Status{};

    std::optional<CosObject> catalog = catalogNow();
    if (!catalog) return tagWriteError("error.pdf.objectMissing", catalogNumber);
    const CosObject rootHeld = catalog->get("StructTreeRoot");
    const std::optional<long long> rootNumber = rootHeld.isReference() ? std::optional<long long>(rootHeld.reference().number) : std::nullopt;

    // The disk's own `/Pg` of an element, as the file holds it -- what an inherited page is read from.
    const auto diskPage = [&](TagElementId id) -> std::optional<CosObject> {
        if (id <= 0) return std::nullopt;
        auto fetched = table.fetch(id);
        if (!fetched || !fetched.value().object.isDictionary()) return std::nullopt;
        const CosObject& page = fetched.value().object.get("Pg");
        if (!page.isReference()) return std::nullopt;
        return CosObject::makeReference(page.reference().number, page.reference().generation);
    };
    // THE PAGES EACH ELEMENT WILL HOLD, in the model's order so a parent's is planned before its kids': its own, else --
    // for one that moved -- the page its old place gave it, where its new place would give another.
    std::map<TagElementId, CosObject> planned;
    const auto inheritedIn = [&](TagElementId from, const auto& parentOf, const auto& pageOf) -> std::optional<CosObject> {
        TagElementId at = from;
        for (std::size_t steps = 0; steps <= model.size() + baseline.size() && at != core::kTagRoot; ++steps) {
            if (std::optional<CosObject> page = pageOf(at)) return page;
            const std::optional<TagElementId> up = parentOf(at);
            if (!up) break;
            at = *up;
        }
        return std::nullopt;
    };

    for (const core::TagRow& row : model.preorder()) {
        const TagElement& element = *model.find(row.id);
        if (!element.isEditable()) {
            if (std::optional<CosObject> own = diskPage(element.id)) planned.emplace(element.id, *own);
            continue;
        }
        const TagElement* base = baseline.find(element.id);
        if (base == nullptr) return tagWriteError("error.tag.notWritten", element.id);
        std::optional<CosObject> dictionary = current(element.id);
        if (!dictionary || !dictionary->isDictionary()) return tagWriteError("error.tag.notWritten", element.id);
        CosObject out = *dictionary;
        bool changed = false;

        if (element.type != base->type) {
            out = AnnotationOps::withEntry(out, "S", CosObject::makeName(element.type.toStdString()));
            changed = true;
        }
        if (element.language != base->language) {
            out = element.language.isEmpty() ? AnnotationOps::withoutEntry(out, "Lang")
                                             : AnnotationOps::withEntry(out, "Lang", AnnotationOps::textString(element.language));
            changed = true;
        }
        std::optional<CosObject> ownPage = diskPage(element.id);
        if (element.parent != base->parent) {
            if (element.parent == core::kTagRoot) {
                if (!rootNumber) return tagWriteError("error.tag.rootNotObject");
                out = AnnotationOps::withEntry(out, "P", CosObject::makeReference(*rootNumber, generationIn(table, *rootNumber)));
            } else {
                out = AnnotationOps::withEntry(out, "P", CosObject::makeReference(element.parent, generationIn(table, element.parent)));
            }
            changed = true;
            if (!ownPage) {   // the DISK's dictionary had no `/Pg` -- the repair may since have taken one off
                // OLD: the disk's chain -- the baseline's parents, each one's `/Pg` as the file holds it.
                const std::optional<CosObject> old = inheritedIn(
                    base->parent, [&](TagElementId id) { return baseline.parentOf(id); }, diskPage);
                // NEW: the model's chain, each one's page as planned above.
                const std::optional<CosObject> next = inheritedIn(
                    element.parent, [&](TagElementId id) { return model.parentOf(id); },
                    [&](TagElementId id) -> std::optional<CosObject> {
                        const auto found = planned.find(id);
                        if (found == planned.end()) return std::nullopt;
                        return found->second;
                    });
                if (old && gone.count(old->reference().number) == 0 && !(next && next->reference() == old->reference())) {
                    out = AnnotationOps::withEntry(out, "Pg", *old);
                    ownPage = old;
                }
            }
        }
        if (ownPage) planned.emplace(element.id, *ownPage);

        // THE ELEMENT KIDS' ORDER: the whole `/K` again, where it is held.
        if (elementKidIds(element.kids) != elementKidIds(base->kids)) {
            const CosObject kids = out.get("K");
            if (kids.isReference()) {
                const long long holder = kids.reference().number;
                std::optional<CosObject> array = current(holder);
                if (array && array->isArray()) {
                    pending.insert_or_assign(holder, CosObject::makeArray(rebuiltKids(table, element.kids, classify(array->items(), current))));
                } else {
                    std::vector<CosObject> items = rebuiltKids(table, element.kids, classify({kids}, current));
                    out = items.empty() ? AnnotationOps::withoutEntry(out, "K") : AnnotationOps::withEntry(out, "K", CosObject::makeArray(std::move(items)));
                    changed = true;
                }
            } else {
                std::vector<CosObject> items = rebuiltKids(table, element.kids, classify(kidItems(kids), current));
                out = items.empty() ? AnnotationOps::withoutEntry(out, "K") : AnnotationOps::withEntry(out, "K", CosObject::makeArray(std::move(items)));
                changed = true;
            }
        }
        if (changed) pending.insert_or_assign(element.id, std::move(out));
    }

    // 2. THE ROOT'S KIDS, where they changed.
    if (elementKidIds(model.rootKids()) != elementKidIds(baseline.rootKids())) {
        std::optional<CosObject> root = rootNumber ? current(*rootNumber) : std::optional<CosObject>(rootHeld);
        if (!root || !root->isDictionary()) return tagWriteError("error.tag.notWritten", rootNumber.value_or(0));
        const CosObject kids = root->get("K");
        CosObject written = *root;
        bool rootChanged = false;
        std::optional<CosObject> array = kids.isReference() ? current(kids.reference().number) : std::nullopt;
        if (kids.isReference() && array && array->isArray()) {
            pending.insert_or_assign(kids.reference().number,
                                     CosObject::makeArray(rebuiltKids(table, model.rootKids(), classify(array->items(), current))));
        } else {
            std::vector<CosObject> items = rebuiltKids(table, model.rootKids(), classify(kidItems(kids), current));
            written = items.empty() ? AnnotationOps::withoutEntry(written, "K") : AnnotationOps::withEntry(written, "K", CosObject::makeArray(std::move(items)));
            rootChanged = true;
        }
        if (rootChanged) {
            if (rootNumber) {
                pending.insert_or_assign(*rootNumber, std::move(written));
            } else {
                std::optional<CosObject> now = catalogNow();
                if (!now) return tagWriteError("error.pdf.objectMissing", catalogNumber);
                pending.insert_or_assign(catalogNumber, AnnotationOps::withEntry(*now, "StructTreeRoot", std::move(written)));
            }
        }
    }
    return core::Status{};
}

// =====================================================================================================================
// reconcile and export
// =====================================================================================================================

core::Status StructureOps::reconcile(cos::XrefTable& written, const TagTree& model)
{
    const TagTree read = StructureOps::read(written);
    const auto mismatch = [](const QString& where) {
        return core::Error{core::ErrorCode::Corrupted, QLatin1String("error.save.verifyFailed"), QStringLiteral("tags:") + where};
    };
    if (read.language() != model.language()) return mismatch(QStringLiteral("language"));
    if (elementKidIds(read.rootKids()) != elementKidIds(model.rootKids())) return mismatch(QStringLiteral("root"));
    for (const TagElement& element : model.elements()) {
        if (!element.isEditable()) continue;
        const TagElement* found = read.find(element.id);
        if (found == nullptr) return mismatch(QString::number(element.id));
        if (found->type != element.type) return mismatch(QStringLiteral("type:") + QString::number(element.id));
        if (found->language != element.language) return mismatch(QStringLiteral("lang:") + QString::number(element.id));
        if (found->parent != element.parent) return mismatch(QStringLiteral("parent:") + QString::number(element.id));
        if (elementKidIds(found->kids) != elementKidIds(element.kids)) return mismatch(QStringLiteral("kids:") + QString::number(element.id));
    }
    return core::Status{};
}

core::Status StructureOps::writeExport(const TagTree& tree, core::TagExportFormat format, const QString& path, bool overwrite)
{
    const core::Status written = AttachmentFiles::write(core::exportTags(tree, format), path, overwrite);
    if (written) return written;
    if (written.error().messageKey == QLatin1String("error.attachment.exists"))
        return core::Error{written.error().code, QLatin1String("error.tag.exportExists"), written.error().context};
    return core::Error{written.error().code, QLatin1String("error.tag.exportFailed"), written.error().context};
}

} // namespace rawpage::pdf::ops
