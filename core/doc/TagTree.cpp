#include "core/doc/TagTree.h"

#include "core/doc/PageMap.h"

#include <QCryptographicHash>
#include <QStringList>

#include <algorithm>
#include <set>

namespace rawpage::core {
namespace {

Error tagError(const char* key, QString context = {})
{
    return Error{ErrorCode::InvalidArgument, QLatin1String(key), std::move(context)};
}

void addInt(QByteArray& out, qint64 value)
{
    const quint64 bits = static_cast<quint64>(value);
    for (int shift = 56; shift >= 0; shift -= 8) out.append(static_cast<char>((bits >> shift) & 0xFF));
}

void addText(QByteArray& out, const QString& text)
{
    const QByteArray bytes = text.toUtf8();
    addInt(out, bytes.size());
    out.append(bytes);
}

void addKids(QByteArray& out, const std::vector<TagKid>& kids)
{
    addInt(out, static_cast<qint64>(kids.size()));
    for (const TagKid& kid : kids) {
        addInt(out, kid.isElement ? 1 : 0);
        addInt(out, kid.element);
        addInt(out, static_cast<qint64>(kid.content.kind));
        addInt(out, kid.content.mcid);
        addInt(out, kid.content.object);
        addInt(out, kid.content.page);
        addInt(out, kid.content.inStream ? 1 : 0);
    }
}

bool letter(QChar c)
{
    return (c >= QLatin1Char('a') && c <= QLatin1Char('z')) || (c >= QLatin1Char('A') && c <= QLatin1Char('Z'));
}

bool digit(QChar c)
{
    return c >= QLatin1Char('0') && c <= QLatin1Char('9');
}

PdfRect unite(const PdfRect& a, const PdfRect& b)
{
    const double left = std::min(a.left(), b.left());
    const double bottom = std::min(a.bottom(), b.bottom());
    const double right = std::max(a.right(), b.right());
    const double top = std::max(a.top(), b.top());
    return PdfRect{PdfPoint{left, bottom}, PdfSize{right - left, top - bottom}};
}

// A PDF name as a type may be written: 1 ... `kMaxTagTypeLength` characters, none white space, a delimiter or a control
// character -- what `/S` can carry without the writer escaping it into another name.
bool writableTypeName(const QString& type)
{
    if (type.isEmpty() || type.size() > kMaxTagTypeLength) return false;
    for (const QChar c : type) {
        const ushort u = c.unicode();
        if (u <= 0x20 || u >= 0x7F) return false;
        if (QStringLiteral("()<>[]{}/%#").contains(c)) return false;
    }
    return true;
}

QString xmlEscaped(const QString& text)
{
    QString out;
    out.reserve(text.size());
    for (const QChar c : text) {
        switch (c.unicode()) {
        case '&': out += QLatin1String("&amp;"); break;
        case '<': out += QLatin1String("&lt;"); break;
        case '>': out += QLatin1String("&gt;"); break;
        case '"': out += QLatin1String("&quot;"); break;
        default:
            // A control character no XML 1.0 document may hold is written as a space, never dropped silently.
            if (c.unicode() < 0x20 && c != QLatin1Char('\t') && c != QLatin1Char('\n') && c != QLatin1Char('\r')) out += QLatin1Char(' ');
            else out += c;
        }
    }
    return out;
}

// A title on one line of the text export: its quotes and line breaks escaped.
QString textQuoted(const QString& text)
{
    QString out = QStringLiteral("\"");
    for (const QChar c : text) {
        if (c == QLatin1Char('"') || c == QLatin1Char('\\')) out += QLatin1Char('\\');
        if (c == QLatin1Char('\n') || c == QLatin1Char('\r')) out += QLatin1Char(' ');
        else out += c;
    }
    return out + QLatin1Char('"');
}

} // namespace

TagKid TagKid::ofElement(TagElementId id)
{
    TagKid kid;
    kid.isElement = true;
    kid.element = id;
    return kid;
}

TagKid TagKid::ofContent(TagContent content)
{
    TagKid kid;
    kid.content = content;
    return kid;
}

// ---- Reading ---------------------------------------------------------------------------------------------------------

Status TagTree::add(TagElement element)
{
    if (element.id == kTagRoot || index_.count(element.id) != 0)
        return tagError("error.tag.badId", QString::number(element.id));
    if (elements_.size() >= kMaxTagElements)
        return tagError("error.tag.tooMany", QString::number(static_cast<qulonglong>(kMaxTagElements)));
    index_.emplace(element.id, elements_.size());
    elements_.push_back(std::move(element));
    return Status{};
}

TagTree TagTree::refused(Error why)
{
    TagTree out;
    out.status_ = std::move(why);
    return out;
}

void TagTree::indexElements()
{
    index_.clear();
    for (std::size_t at = 0; at < elements_.size(); ++at) index_.emplace(elements_[at].id, at);
}

const TagElement* TagTree::find(TagElementId id) const
{
    const auto found = index_.find(id);
    return found != index_.end() ? &elements_[found->second] : nullptr;
}

TagElement* TagTree::findMutable(TagElementId id)
{
    const auto found = index_.find(id);
    return found != index_.end() ? &elements_[found->second] : nullptr;
}

std::vector<TagKid>* TagTree::kidsOf(TagElementId id)
{
    if (id == kTagRoot) return &rootKids_;
    TagElement* element = findMutable(id);
    return element != nullptr ? &element->kids : nullptr;
}

const std::vector<TagKid>* TagTree::kidsOf(TagElementId id) const
{
    if (id == kTagRoot) return &rootKids_;
    const TagElement* element = find(id);
    return element != nullptr ? &element->kids : nullptr;
}

std::optional<TagElementId> TagTree::parentOf(TagElementId id) const
{
    const TagElement* element = find(id);
    if (element == nullptr) return std::nullopt;
    return element->parent;
}

std::vector<TagElementId> TagTree::elementKids(TagElementId id) const
{
    std::vector<TagElementId> out;
    if (const std::vector<TagKid>* kids = kidsOf(id)) {
        for (const TagKid& kid : *kids)
            if (kid.isElement) out.push_back(kid.element);
    }
    return out;
}

bool TagTree::isWithin(TagElementId id, TagElementId ancestor) const
{
    if (ancestor == kTagRoot) return id == kTagRoot || find(id) != nullptr;
    // Up the parents, bounded by the element count: a tree `validate` refused cannot loop this forever.
    TagElementId at = id;
    for (std::size_t steps = 0; steps <= elements_.size(); ++steps) {
        if (at == ancestor) return true;
        if (at == kTagRoot) return false;
        const TagElement* element = find(at);
        if (element == nullptr) return false;
        at = element->parent;
    }
    return false;
}

std::vector<TagRow> TagTree::preorder() const
{
    std::vector<TagRow> out;
    out.reserve(elements_.size());
    std::set<TagElementId> seen;
    // Iterative, deepest last: each list's kids pushed in reverse so the first pops first.
    std::vector<TagRow> stack;
    const auto pushKids = [&](const std::vector<TagKid>& kids, int depth) {
        for (auto kid = kids.rbegin(); kid != kids.rend(); ++kid)
            if (kid->isElement) stack.push_back(TagRow{kid->element, depth});
    };
    pushKids(rootKids_, 1);
    while (!stack.empty()) {
        const TagRow row = stack.back();
        stack.pop_back();
        const TagElement* element = find(row.id);
        if (element == nullptr || !seen.insert(row.id).second) continue;
        out.push_back(row);
        pushKids(element->kids, row.depth + 1);
    }
    return out;
}

QString TagTree::standardType(const QString& type) const
{
    QString at = type;
    for (int steps = 0; steps < kMaxRoleMapDepth; ++steps) {
        if (isStandardStructureType(at)) return at;
        const auto mapped = roleMap_.find(at);
        if (mapped == roleMap_.end() || mapped->second == at) return at;
        at = mapped->second;
    }
    return isStandardStructureType(at) ? at : type;
}

QString TagTree::effectiveLanguage(TagElementId id) const
{
    TagElementId at = id;
    for (std::size_t steps = 0; steps <= elements_.size() && at != kTagRoot; ++steps) {
        const TagElement* element = find(at);
        if (element == nullptr) break;
        if (!element->language.isEmpty()) return element->language;
        at = element->parent;
    }
    return language_;
}

int TagTree::effectivePage(TagElementId id) const
{
    TagElementId at = id;
    for (std::size_t steps = 0; steps <= elements_.size() && at != kTagRoot; ++steps) {
        const TagElement* element = find(at);
        if (element == nullptr) break;
        if (element->page >= 0) return element->page;
        at = element->parent;
    }
    return -1;
}

std::vector<TagOnPage> TagTree::onPage(int page) const
{
    std::vector<TagOnPage> out;
    if (page < 0) return out;
    for (const TagRow& row : preorder()) {
        const TagElement* element = find(row.id);
        TagOnPage entry;
        entry.id = row.id;
        for (const TagKid& kid : element->kids) {
            if (kid.isElement || kid.content.kind != TagContent::Kind::MarkedContent || kid.content.inStream) continue;
            if (kid.content.page == page && kid.content.mcid >= 0) entry.mcids.push_back(kid.content.mcid);
        }
        if (!entry.mcids.empty()) out.push_back(std::move(entry));
    }
    return out;
}

std::vector<TagHeading> TagTree::headingsOn(int page) const
{
    std::vector<TagHeading> out;
    if (page < 0) return out;
    for (const TagRow& row : preorder()) {
        const TagElement* element = find(row.id);
        const int level = headingLevelOf(standardType(element->type));
        if (level == 0) continue;
        // THE TEXT OF A HEADING is every marked-content sequence under it on the page -- its own and a `Span`'s within.
        TagHeading heading;
        heading.level = level;
        std::vector<TagElementId> stack{row.id};
        std::set<TagElementId> seen;
        while (!stack.empty()) {
            const TagElementId at = stack.back();
            stack.pop_back();
            const TagElement* current = find(at);
            if (current == nullptr || !seen.insert(at).second) continue;
            for (auto kid = current->kids.rbegin(); kid != current->kids.rend(); ++kid) {
                if (kid->isElement) stack.push_back(kid->element);
            }
            for (const TagKid& kid : current->kids) {
                if (kid.isElement || kid.content.kind != TagContent::Kind::MarkedContent || kid.content.inStream) continue;
                if (kid.content.page == page && kid.content.mcid >= 0) heading.mcids.push_back(kid.content.mcid);
            }
        }
        if (!heading.mcids.empty()) out.push_back(std::move(heading));
    }
    return out;
}

// ---- Editing ---------------------------------------------------------------------------------------------------------

Status TagTree::retype(TagElementId id, const QString& type)
{
    TagElement* element = findMutable(id);
    if (element == nullptr) return tagError("error.tag.notFound", QString::number(id));
    if (!element->isEditable()) return tagError("error.tag.notEditable", QString::number(id));
    if (!isKnownType(*this, type)) return tagError("error.tag.unknownType", type.left(kMaxTagTypeLength));
    if (element->type == type) return tagError("error.tag.unchanged", type);
    element->type = type;
    return Status{};
}

Status TagTree::move(TagElementId id, TagElementId parent, int position)
{
    TagElement* element = findMutable(id);
    if (element == nullptr) return tagError("error.tag.notFound", QString::number(id));
    if (!element->isEditable()) return tagError("error.tag.notEditable", QString::number(id));
    if (parent != kTagRoot) {
        const TagElement* target = find(parent);
        if (target == nullptr) return tagError("error.tag.notFound", QString::number(parent));
        if (!target->isEditable()) return tagError("error.tag.notEditable", QString::number(parent));
    }
    if (isWithin(parent, id)) return tagError("error.tag.intoItself", QString::number(id));

    const TagElementId from = element->parent;
    std::vector<TagKid>* fromKids = kidsOf(from);
    std::vector<TagKid>* toKids = kidsOf(parent);
    if (fromKids == nullptr || toKids == nullptr) return tagError("error.tag.notFound", QString::number(parent));
    // Where it is now, among its parent's ELEMENT kids -- what "already there" is measured against.
    int now = -1;
    {
        int count = 0;
        for (const TagKid& kid : *fromKids) {
            if (!kid.isElement) continue;
            if (kid.element == id) now = count;
            ++count;
        }
    }
    const int targetCount = static_cast<int>(elementKids(parent).size()) - (from == parent ? 1 : 0);
    if (position < 0 || position > targetCount) return tagError("error.tag.badPosition", QString::number(position));
    if (from == parent && now == position) return tagError("error.tag.unchanged", QString::number(position));

    // WHAT IT INHERITED, before it moves: made its own where the new place would give it another (see the header).
    const QString language = effectiveLanguage(id);
    const int page = effectivePage(id);
    const bool ownLanguage = !element->language.isEmpty();
    const bool ownPage = element->page >= 0;

    // Out of where it was ...
    const auto at = std::find_if(fromKids->begin(), fromKids->end(), [id](const TagKid& kid) { return kid.isElement && kid.element == id; });
    if (at == fromKids->end()) return tagError("error.tag.notFound", QString::number(id));
    fromKids->erase(at);
    // ... and in, before the `position`-th element kid of the new parent, or after its last kid.
    std::size_t insertAt = toKids->size();
    int seen = 0;
    for (std::size_t k = 0; k < toKids->size(); ++k) {
        if (!(*toKids)[k].isElement) continue;
        if (seen == position) {
            insertAt = k;
            break;
        }
        ++seen;
    }
    toKids->insert(toKids->begin() + static_cast<std::ptrdiff_t>(insertAt), TagKid::ofElement(id));
    // `toKids` may have reallocated nothing `element` points into: elements live in `elements_`, kids in each element.
    element = findMutable(id);
    element->parent = parent;
    if (!ownLanguage && !language.isEmpty() && effectiveLanguage(id) != language) element->language = language;
    if (!ownPage && page >= 0 && effectivePage(id) != page) element->page = page;
    return Status{};
}

Status TagTree::setElementLanguage(TagElementId id, const QString& language)
{
    if (!isWritableLanguage(language)) return tagError("error.tag.badLanguage", language.left(kMaxTagLanguageLength));
    if (id == kTagRoot) {
        if (language_ == language) return tagError("error.tag.unchanged", language);
        language_ = language;
        return Status{};
    }
    TagElement* element = findMutable(id);
    if (element == nullptr) return tagError("error.tag.notFound", QString::number(id));
    if (!element->isEditable()) return tagError("error.tag.notEditable", QString::number(id));
    if (element->language == language) return tagError("error.tag.unchanged", language);
    element->language = language;
    return Status{};
}

void TagTree::applyPageMap(const PageMap& map)
{
    const auto remapKids = [&map](std::vector<TagKid>& kids) {
        std::vector<TagKid> kept;
        kept.reserve(kids.size());
        for (TagKid& kid : kids) {
            if (!kid.isElement && kid.content.page >= 0) {
                const int moved = map.newIndexOf(kid.content.page);
                if (moved < 0) continue;   // on a page the document no longer has: gone, as the repair takes it
                kid.content.page = moved;
            }
            kept.push_back(kid);
        }
        kids = std::move(kept);
    };
    remapKids(rootKids_);
    for (TagElement& element : elements_) {
        if (element.page >= 0) {
            const int moved = map.newIndexOf(element.page);
            element.page = moved >= 0 ? moved : -1;
        }
        remapKids(element.kids);
    }
}

Status TagTree::validate() const
{
    if (elements_.size() > kMaxTagElements)
        return tagError("error.tag.tooMany", QString::number(static_cast<qulonglong>(elements_.size())));
    if (language_.size() > kMaxTagLanguageLength) return tagError("error.tag.badLanguage", language_.left(kMaxTagLanguageLength));
    std::set<TagElementId> ids;
    for (const TagElement& element : elements_) {
        if (element.id == kTagRoot || !ids.insert(element.id).second) return tagError("error.tag.badId", QString::number(element.id));
        if (element.type.isEmpty() || element.type.size() > kMaxTagTypeLength) return tagError("error.tag.unknownType", element.type.left(kMaxTagTypeLength));
        if (element.language.size() > kMaxTagLanguageLength) return tagError("error.tag.badLanguage", element.language.left(kMaxTagLanguageLength));
        if (element.title.size() > kMaxTagTitleLength) return tagError("error.tag.tooLong", QString::number(element.id));
    }
    // Every element reached ONCE from the root, under the parent it says, no deeper than the bound.
    std::set<TagElementId> reached;
    struct Visit {
        TagElementId parent;
        const std::vector<TagKid>* kids;
        int depth;
    };
    std::vector<Visit> stack{Visit{kTagRoot, &rootKids_, 1}};
    while (!stack.empty()) {
        const Visit visit = stack.back();
        stack.pop_back();
        for (const TagKid& kid : *visit.kids) {
            if (!kid.isElement) continue;
            const TagElement* element = find(kid.element);
            if (element == nullptr) return tagError("error.tag.notFound", QString::number(kid.element));
            if (!reached.insert(kid.element).second) return tagError("error.tag.reachedTwice", QString::number(kid.element));
            if (element->parent != visit.parent) return tagError("error.tag.badParent", QString::number(kid.element));
            if (visit.depth > kMaxTagDepth) return tagError("error.tag.tooDeep", QString::number(kMaxTagDepth));
            stack.push_back(Visit{kid.element, &element->kids, visit.depth + 1});
        }
    }
    if (reached.size() != elements_.size()) return tagError("error.tag.unreached", QString::number(static_cast<qulonglong>(elements_.size() - reached.size())));
    return Status{};
}

QByteArray TagTree::digest() const
{
    QByteArray buffer;
    addInt(buffer, tagged_ ? 1 : 0);
    addText(buffer, language_);
    addInt(buffer, static_cast<qint64>(roleMap_.size()));
    for (const auto& [from, to] : roleMap_) {
        addText(buffer, from);
        addText(buffer, to);
    }
    addKids(buffer, rootKids_);
    addInt(buffer, static_cast<qint64>(elements_.size()));
    for (const TagElement& element : elements_) {
        addInt(buffer, element.id);
        addInt(buffer, element.parent);
        addText(buffer, element.type);
        addText(buffer, element.title);
        addText(buffer, element.language);
        addInt(buffer, element.page);
        addKids(buffer, element.kids);
    }
    addInt(buffer, status_ ? 1 : 0);
    if (!status_) addText(buffer, QString(status_.error().messageKey));
    return QCryptographicHash::hash(buffer, QCryptographicHash::Sha256);
}

// ---- Free functions --------------------------------------------------------------------------------------------------

const std::vector<QString>& standardStructureTypes()
{
    // ISO 32000-1 14.8.4, Tables 333 ... 340: grouping, block-level, inline-level and illustration elements, in the
    // standard's order.
    static const std::vector<QString> types = [] {
        std::vector<QString> out;
        for (const char* name :
             {"Document", "Part", "Art", "Sect", "Div", "BlockQuote", "Caption", "TOC", "TOCI", "Index", "NonStruct", "Private",
              "P", "H", "H1", "H2", "H3", "H4", "H5", "H6", "L", "LI", "Lbl", "LBody", "Table", "TR", "TH", "TD", "THead",
              "TBody", "TFoot", "Span", "Quote", "Note", "Reference", "BibEntry", "Code", "Link", "Annot", "Ruby", "RB", "RT",
              "RP", "Warichu", "WT", "WP", "Figure", "Formula", "Form"})
            out.push_back(QLatin1String(name));
        return out;
    }();
    return types;
}

bool isStandardStructureType(const QString& type)
{
    const std::vector<QString>& types = standardStructureTypes();
    return std::find(types.begin(), types.end(), type) != types.end();
}

bool isKnownType(const TagTree& tree, const QString& type)
{
    if (!writableTypeName(type)) return false;
    return isStandardStructureType(type) || tree.roleMap().count(type) != 0;
}

bool isWritableLanguage(const QString& language)
{
    if (language.isEmpty()) return true;
    if (language.size() > kMaxTagLanguageLength) return false;
    const QStringList parts = language.split(QLatin1Char('-'));
    for (qsizetype p = 0; p < parts.size(); ++p) {
        const QString& part = parts[p];
        if (part.isEmpty() || part.size() > 8) return false;
        for (const QChar c : part) {
            if (p == 0 ? !letter(c) : !(letter(c) || digit(c))) return false;
        }
    }
    return true;
}

int headingLevelOf(const QString& standardType)
{
    if (standardType == QLatin1String("H")) return 1;
    if (standardType.size() == 2 && standardType.at(0) == QLatin1Char('H')) {
        const QChar n = standardType.at(1);
        if (n >= QLatin1Char('1') && n <= QLatin1Char('6')) return n.unicode() - '0';
    }
    return 0;
}

std::vector<TagOrderBox> orderBoxes(int page, const std::vector<TagOnPage>& elements, const std::vector<MarkedContentBox>& measured)
{
    std::map<int, PdfRect> byMcid;
    for (const MarkedContentBox& box : measured) {
        const auto [at, inserted] = byMcid.emplace(box.mcid, box.bounds);
        if (!inserted) at->second = unite(at->second, box.bounds);
    }
    std::vector<TagOrderBox> out;
    int number = 0;
    for (const TagOnPage& element : elements) {
        std::optional<PdfRect> bounds;
        for (const int mcid : element.mcids) {
            const auto found = byMcid.find(mcid);
            if (found == byMcid.end()) continue;
            bounds = bounds ? unite(*bounds, found->second) : found->second;
        }
        if (!bounds) continue;
        out.push_back(TagOrderBox{page, ++number, element.id, *bounds});
    }
    return out;
}

QByteArray exportTags(const TagTree& tree, TagExportFormat format)
{
    const std::vector<TagRow> rows = tree.preorder();
    QString out;
    if (format == TagExportFormat::Text) {
        out += QLatin1String("Document");
        if (!tree.language().isEmpty()) out += QLatin1String(" lang=") + tree.language();
        out += QLatin1Char('\n');
        for (const TagRow& row : rows) {
            const TagElement* element = tree.find(row.id);
            out += QString(row.depth * 2, QLatin1Char(' '));
            out += element->type;
            const QString standard = tree.standardType(element->type);
            if (standard != element->type) out += QLatin1String(" -> ") + standard;
            if (!element->title.isEmpty()) out += QLatin1Char(' ') + textQuoted(element->title);
            if (!element->language.isEmpty()) out += QLatin1String(" lang=") + element->language;
            out += QLatin1Char('\n');
        }
        return out.toUtf8();
    }
    out += QLatin1String("<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<tags");
    if (!tree.language().isEmpty()) out += QLatin1String(" lang=\"") + xmlEscaped(tree.language()) + QLatin1Char('"');
    out += QLatin1String(">\n");
    // Nested by depth: each row closes every open element at its depth or deeper before it opens its own.
    std::vector<int> open;
    const auto closeTo = [&](int depth) {
        while (!open.empty() && open.back() >= depth) {
            out += QString(open.back() * 2, QLatin1Char(' ')) + QLatin1String("</element>\n");
            open.pop_back();
        }
    };
    for (std::size_t r = 0; r < rows.size(); ++r) {
        const TagRow& row = rows[r];
        closeTo(row.depth);
        const TagElement* element = tree.find(row.id);
        out += QString(row.depth * 2, QLatin1Char(' ')) + QLatin1String("<element type=\"") + xmlEscaped(element->type) + QLatin1Char('"');
        const QString standard = tree.standardType(element->type);
        if (standard != element->type) out += QLatin1String(" standard=\"") + xmlEscaped(standard) + QLatin1Char('"');
        if (!element->title.isEmpty()) out += QLatin1String(" title=\"") + xmlEscaped(element->title) + QLatin1Char('"');
        if (!element->language.isEmpty()) out += QLatin1String(" lang=\"") + xmlEscaped(element->language) + QLatin1Char('"');
        const bool hasChildren = r + 1 < rows.size() && rows[r + 1].depth > row.depth;
        if (hasChildren) {
            out += QLatin1String(">\n");
            open.push_back(row.depth);
        } else {
            out += QLatin1String("/>\n");
        }
    }
    closeTo(1);
    out += QLatin1String("</tags>\n");
    return out.toUtf8();
}

} // namespace rawpage::core
