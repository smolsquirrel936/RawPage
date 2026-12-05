// pdf/cos/Linearizer -- implementation. Stage 8 T4, D8-5. The header says what goes where and why the rules are
// qpdf's; the names below follow `QPDF_linearization.cc`'s where they mirror it (users, parts, hint fields).

#include "pdf/cos/Linearizer.h"

#include "pdf/cos/IncrementalWriter.h"
#include "pdf/cos/XrefTable.h"
#include "pdf/cos/filters/FlateFilter.h"

#include <QByteArrayView>
#include <QCryptographicHash>

#include <algorithm>
#include <map>
#include <optional>
#include <set>
#include <tuple>

namespace rawpage::pdf::cos {
namespace {

core::Error linError(core::ErrorCode code, const char* key, const QString& context = QString())
{
    return core::Error{code, QLatin1String(key), context};
}

bool isName(const CosObject& value, std::string_view name)
{
    return value.isName() && value.text() == name;
}

// `dictionary` with `key` set to `value`, every earlier occurrence of the key gone.
CosObject withEntry(const CosObject& dictionary, const std::string& key, CosObject value)
{
    std::vector<CosObject::Entry> entries;
    for (const CosObject::Entry& entry : dictionary.entries())
        if (entry.key != key) entries.push_back(entry);
    entries.push_back({key, std::move(value)});
    return dictionary.isStream() ? CosObject::makeStream(std::move(entries), dictionary.streamData())
                                 : CosObject::makeDictionary(std::move(entries));
}

CosObject withoutEntries(const CosObject& dictionary, const std::set<std::string>& keys)
{
    std::vector<CosObject::Entry> entries;
    for (const CosObject::Entry& entry : dictionary.entries())
        if (keys.count(entry.key) == 0) entries.push_back(entry);
    return dictionary.isStream() ? CosObject::makeStream(std::move(entries), dictionary.streamData())
                                 : CosObject::makeDictionary(std::move(entries));
}

const std::set<std::string>& inheritable()
{
    static const std::set<std::string> keys{"MediaBox", "CropBox", "Resources", "Rotate"};
    return keys;
}

// --- The page tree: each leaf once, with the nodes above it -------------------------------------------------

struct Tree {
    std::vector<long long> pages;
    std::vector<std::vector<long long>> ancestors;   // per page, root node first
    std::set<long long> nodes;
};

core::Result<Tree> walkTree(const std::map<long long, PlannedObject>& objects, long long root)
{
    Tree tree;
    const auto catalog = objects.find(root);
    const CosObject& top = catalog->second.value.get("Pages");
    if (!top.isReference()) return linError(core::ErrorCode::ParseFailure, "error.pdf.linearizeNoPages");
    std::set<long long> met;
    struct Frame {
        long long number;
        std::vector<long long> path;
    };
    std::vector<Frame> pending{{top.reference().number, {}}};
    while (!pending.empty()) {
        Frame frame = std::move(pending.back());
        pending.pop_back();
        if (static_cast<int>(frame.path.size()) > writeplan::kMaxTreeDepth || !met.insert(frame.number).second)
            return linError(core::ErrorCode::ParseFailure, "error.pdf.pageTreeDamaged", QString::number(frame.number));
        const auto found = objects.find(frame.number);
        if (found == objects.end() || found->second.value.type() != CosType::Dictionary)
            return linError(core::ErrorCode::ParseFailure, "error.pdf.pageTreeDamaged", QString::number(frame.number));
        const CosObject& value = found->second.value;
        const CosObject& kids = value.get("Kids");
        // A node is what has a `/Kids` array -- `pdf/ops/PageOps::walk`'s rule and qpdf's -- whatever its `/Type` says:
        // `fuzz_rewrite`'s mutations met a `/Type /Pages` with no `/Kids`, which every reader of ours calls a page.
        if (kids.isArray()) {
            tree.nodes.insert(frame.number);
            std::vector<long long> path = frame.path;
            path.push_back(frame.number);
            for (auto kid = kids.items().rbegin(); kid != kids.items().rend(); ++kid) {
                if (!kid->isReference())
                    return linError(core::ErrorCode::ParseFailure, "error.pdf.pageTreeDamaged", QString::number(frame.number));
                pending.push_back({kid->reference().number, path});
            }
        } else {
            tree.pages.push_back(frame.number);
            tree.ancestors.push_back(std::move(frame.path));
        }
    }
    if (tree.pages.empty()) return linError(core::ErrorCode::ParseFailure, "error.pdf.linearizeNoPages");
    return tree;
}

// --- Users: which page, catalog key or trailer key reaches each object (qpdf's `updateObjectMaps`) -----------

enum class UserKind { Page, Thumb, TrailerKey, RootKey, Root };

struct User {
    UserKind kind = UserKind::Root;
    int page = -1;
    std::string key;

    bool operator<(const User& other) const
    {
        return std::tie(kind, page, key) < std::tie(other.kind, other.page, other.key);
    }
};

class Users {
public:
    explicit Users(const std::map<long long, PlannedObject>& objects) : objects_(objects) {}

    // From `number` (`first` null) or from the value `first` (a catalog key's, which may be direct).
    void traverse(const User& user, long long number, const CosObject* first)
    {
        struct Frame {
            const CosObject* value;
            long long number;
            bool top;
            User user;
        };
        std::set<long long> visited;
        std::vector<Frame> pending{{first, first == nullptr ? number : -1, true, user}};
        while (!pending.empty()) {
            Frame frame = std::move(pending.back());
            pending.pop_back();
            const CosObject* value = frame.value;
            long long at = frame.number;
            if (value != nullptr && value->isReference()) at = value->reference().number;
            if (value == nullptr || value->isReference()) {
                const auto found = objects_.find(at);
                if (found == objects_.end()) continue;   // written as `null`: no object, no user
                value = &found->second.value;
            }
            const bool isPage = value->type() == CosType::Dictionary && isName(value->get("Type"), "Page");
            if (isPage && !frame.top) continue;
            if (at >= 0) {
                if (!visited.insert(at).second) continue;
                of[at].insert(frame.user);
            }
            if (value->isArray()) {
                for (const CosObject& item : value->items()) pending.push_back({&item, -1, false, frame.user});
            } else if (value->isDictionary()) {
                for (const CosObject::Entry& entry : value->entries()) {
                    if (value->find(entry.key) != &entry.value) continue;   // a duplicated key: its last value
                    if (value->isStream() && entry.key == "Length") continue;   // written direct
                    if (isPage && entry.key == "Thumb") {
                        pending.push_back({&entry.value, -1, false, User{UserKind::Thumb, frame.user.page, {}}});
                    } else if (isPage && entry.key == "Parent") {
                        continue;
                    } else {
                        pending.push_back({&entry.value, -1, false, frame.user});
                    }
                }
            }
        }
    }

    std::map<long long, std::set<User>> of;

private:
    const std::map<long long, PlannedObject>& objects_;
};

// --- Parts: qpdf's categories, over a set of users --------------------------------------------------------------

enum class Part { Root, Outlines, Open, FirstPrivate, FirstShared, OtherPrivate, OtherShared, ThumbPrivate, ThumbShared,
                  Other, Unplaced };

struct Category {
    Part part = Part::Unplaced;
    int page = -1;   // OtherPrivate, ThumbPrivate: whose
};

Category classify(const std::set<User>& users)
{
    if (users.empty()) return {Part::Unplaced, -1};
    static const std::set<std::string> openKeys{"ViewerPreferences", "PageMode", "Threads", "OpenAction", "AcroForm"};
    bool open = false;
    bool first = false;
    bool outlines = false;
    bool root = false;
    int otherPages = 0;
    int otherPage = -1;
    int thumbs = 0;
    int thumbPage = -1;
    int others = 0;
    for (const User& user : users) {
        switch (user.kind) {
        case UserKind::TrailerKey:
            if (user.key == "Encrypt") open = true;
            else ++others;
            break;
        case UserKind::Thumb:
            ++thumbs;
            thumbPage = user.page;
            break;
        case UserKind::RootKey:
            if (openKeys.count(user.key) != 0) open = true;
            else if (user.key == "Outlines") outlines = true;
            else ++others;
            break;
        case UserKind::Page:
            if (user.page == 0) {
                first = true;
            } else {
                ++otherPages;
                otherPage = user.page;
            }
            break;
        case UserKind::Root:
            root = true;
            break;
        }
    }
    if (root) return {Part::Root, -1};
    if (outlines) return {Part::Outlines, -1};
    if (open) return {Part::Open, -1};
    if (first && others == 0 && otherPages == 0 && thumbs == 0) return {Part::FirstPrivate, -1};
    if (first) return {Part::FirstShared, -1};
    if (otherPages == 1 && others == 0 && thumbs == 0) return {Part::OtherPrivate, otherPage};
    if (otherPages > 1) return {Part::OtherShared, -1};
    if (thumbs == 1 && others == 0) return {Part::ThumbPrivate, thumbPage};
    if (thumbs > 1) return {Part::ThumbShared, -1};
    return {Part::Other, -1};
}

// --- Units: what a hint table counts -- an object written loose, or an object stream -------------------------

struct Unit {
    long long object = -1;               // a loose object: its SOURCE number; -1 for an object stream
    std::vector<long long> members;      // an object stream: its members' source numbers, in order
    std::set<User> users;
    Category category;
    long long number = 0;                // written
    std::vector<long long> memberNumbers;
    std::string bytes;
    long long at = 0;                    // offset as laid out WITHOUT the hint stream
};

// --- Bits, as the hint tables are written: high bit first, each row ending on a byte ------------------------

class BitWriter {
public:
    void write(unsigned long long value, int bits)
    {
        for (int i = bits - 1; i >= 0; --i) {
            accumulator_ = static_cast<unsigned>((accumulator_ << 1) | ((value >> i) & 1U));
            if (++count_ == 8) {
                out_ += static_cast<char>(accumulator_);
                accumulator_ = 0;
                count_ = 0;
            }
        }
    }
    void flush()
    {
        if (count_ == 0) return;
        out_ += static_cast<char>(accumulator_ << (8 - count_));
        accumulator_ = 0;
        count_ = 0;
    }
    const std::string& bytes() const { return out_; }

private:
    std::string out_;
    unsigned accumulator_ = 0;
    int count_ = 0;
};

int nbits(long long value)
{
    int bits = 0;
    while (value > 0) {
        ++bits;
        value >>= 1;
    }
    return bits;
}

// A number padded with spaces to `width` characters, so a later pass fills it without moving a byte.
std::string padded(long long value, std::size_t width = 20)
{
    std::string out = std::to_string(value);
    if (out.size() < width) out.append(width - out.size(), ' ');
    return out;
}

std::string hexOf(const std::string& bytes)
{
    return serializeObject(CosObject::makeString(bytes, StringForm::Hex));
}

void appendBigEndian(std::string& out, long long value, int width)
{
    for (int shift = (width - 1) * 8; shift >= 0; shift -= 8)
        out += static_cast<char>((static_cast<unsigned long long>(value) >> shift) & 0xFF);
}

} // namespace

core::Result<FullRewrite> Linearizer::write(std::string_view source, XrefTable& table, const WriteOptions& options)
{
    if (options.version != 0 && (options.version < 14 || options.version > 17))
        return linError(core::ErrorCode::InvalidArgument, "error.pdf.writeBadVersion", QString::number(options.version));
    if (table.source().data() != source.data() || table.source().size() != source.size())
        return linError(core::ErrorCode::InvalidArgument, "error.pdf.writeWrongBuffer");
    if (table.isEncrypted()) return linError(core::ErrorCode::Unsupported, "error.pdf.encrypted");
    const CosObject& rootRef = table.trailer().get("Root");
    if (!rootRef.isReference()) return linError(core::ErrorCode::ParseFailure, "error.pdf.writeNoRoot");
    const long long root = rootRef.reference().number;

    std::map<long long, PlannedObject> objects = writeplan::reach(source, table);
    if (objects.count(root) == 0)
        return linError(core::ErrorCode::NotFound, "error.pdf.objectMissing", QString::number(root));
    if (objects.at(root).value.type() != CosType::Dictionary)
        return linError(core::ErrorCode::ParseFailure, "error.pdf.writeNoRoot");
    long long info = -1;
    if (const CosObject* named = table.trailer().find("Info");
        named != nullptr && named->isReference() && objects.count(named->reference().number) != 0)
        info = named->reference().number;

    auto walked = walkTree(objects, root);
    if (!walked) return walked.error();
    const Tree& tree = walked.value();
    const std::set<long long> pageSet(tree.pages.begin(), tree.pages.end());

    const writeplan::VersionPlan version = writeplan::planVersion(source, objects, root, options.version, options.objectStreams);
    FullRewrite out;
    out.header = version.header;
    out.versionWritten = version.written;
    out.versionNeeds = version.needs;
    out.packingWithheld = version.packingWithheld;
    out.linearizedPages = static_cast<long long>(tree.pages.size());

    // --- What it changes besides numbers (the header) ----------------------------------------------------------
    std::set<long long> adjusted;
    // Each page's inherited attributes are taken through its `/Parent` chain, as every reader -- PDFium among them --
    // resolves them, and not along the `/Kids` path the tree was walked by: `fuzz_rewrite`'s mutations made the two
    // disagree, and what must not change is what is drawn. Every value is read before any node loses its own.
    std::vector<std::vector<std::pair<std::string, CosObject>>> pushed(tree.pages.size());
    for (std::size_t i = 0; i < tree.pages.size(); ++i) {
        const CosObject& page = objects.at(tree.pages[i]).value;
        for (const std::string& key : inheritable()) {
            if (page.has(key)) continue;
            std::set<long long> met{tree.pages[i]};
            const CosObject* parent = page.find("Parent");
            for (int depth = 0; parent != nullptr && parent->isReference() && depth <= writeplan::kMaxTreeDepth; ++depth) {
                const long long at = parent->reference().number;
                const auto node = objects.find(at);
                if (node == objects.end() || !met.insert(at).second) break;
                if (const CosObject* held = node->second.value.find(key)) {
                    pushed[i].emplace_back(key, *held);
                    break;
                }
                parent = node->second.value.find("Parent");
            }
        }
    }
    for (std::size_t i = 0; i < tree.pages.size(); ++i) {
        PlannedObject& page = objects.at(tree.pages[i]);
        for (auto& [key, value] : pushed[i]) {
            page.value = withEntry(page.value, key, std::move(value));
            adjusted.insert(tree.pages[i]);
        }
        if (!isName(page.value.get("Type"), "Page")) {
            page.value = withEntry(page.value, "Type", CosObject::makeName("Page"));
            adjusted.insert(tree.pages[i]);
        }
    }
    for (const long long node : tree.nodes) {
        PlannedObject& object = objects.at(node);
        bool held = false;
        for (const std::string& key : inheritable()) held = held || object.value.has(key);
        if (held) {
            object.value = withoutEntries(object.value, inheritable());
            adjusted.insert(node);
        }
        if (!isName(object.value.get("Type"), "Pages")) {
            object.value = withEntry(object.value, "Type", CosObject::makeName("Pages"));
            adjusted.insert(node);
        }
    }
    if (version.dropCatalogVersion) {
        objects.at(root).value = writeplan::withoutVersion(objects.at(root).value);
        adjusted.insert(root);
    }
    out.adjusted.assign(adjusted.begin(), adjusted.end());

    // What a node's attribute alone reached is reached no more once the attribute is on the pages that read it -- a
    // `/Resources` every page below overrides (`fuzz_rewrite`'s mutations). Reached again from `/Root` and `/Info`, a
    // stream's `/Length` not followed, and what nothing reaches is not written: it is in `dropped`, as an unreachable
    // object of the source is.
    {
        std::set<long long> reached;
        std::vector<long long> pending{root};
        if (info > 0) pending.push_back(info);
        while (!pending.empty()) {
            const long long number = pending.back();
            pending.pop_back();
            const auto found = objects.find(number);
            if (found == objects.end() || !reached.insert(number).second) continue;
            std::vector<const CosObject*> values{&found->second.value};
            while (!values.empty()) {
                const CosObject* value = values.back();
                values.pop_back();
                if (value->isReference()) pending.push_back(value->reference().number);
                for (const CosObject& item : value->items()) values.push_back(&item);
                for (const CosObject::Entry& entry : value->entries()) {
                    if (value->isStream() && entry.key == "Length") continue;
                    values.push_back(&entry.value);
                }
            }
        }
        for (auto it = objects.begin(); it != objects.end();) it = reached.count(it->first) != 0 ? std::next(it) : objects.erase(it);
    }

    const CosObject* outlinesEntry = objects.at(root).value.find("Outlines");
    long long outlinesRoot = -1;
    if (outlinesEntry != nullptr && !outlinesEntry->isNull()) {
        if (!outlinesEntry->isReference())
            return linError(core::ErrorCode::Unsupported, "error.pdf.linearizeUnsupported", QStringLiteral("Outlines"));
        if (objects.count(outlinesEntry->reference().number) != 0) outlinesRoot = outlinesEntry->reference().number;
    }
    const bool outlinesFirst = outlinesRoot > 0 && isName(objects.at(root).value.get("PageMode"), "UseOutlines");

    // --- Users ------------------------------------------------------------------------------------------------
    Users users(objects);
    for (std::size_t i = 0; i < tree.pages.size(); ++i)
        users.traverse(User{UserKind::Page, static_cast<int>(i), {}}, tree.pages[i], nullptr);
    if (info > 0) users.traverse(User{UserKind::TrailerKey, -1, "Info"}, info, nullptr);
    const CosObject& catalog = objects.at(root).value;
    for (const CosObject::Entry& entry : catalog.entries()) {
        if (catalog.find(entry.key) != &entry.value) continue;
        users.traverse(User{UserKind::RootKey, -1, entry.key}, -1, &entry.value);
    }
    users.of[root].insert(User{UserKind::Root, -1, {}});

    // --- Units: loose objects and, with `pack`, object streams grouped by part ----------------------------------
    std::vector<Unit> units;
    std::map<long long, std::size_t> unitOf;   // source number -> unit
    std::map<std::tuple<int, int>, std::vector<long long>> groups;
    for (const auto& [number, object] : objects) {
        const Category category = classify(users.of[number]);
        const bool packable = version.pack && writeplan::mayPack(object) && number != root && pageSet.count(number) == 0
                              && category.part != Part::Unplaced;
        if (packable) {
            groups[{static_cast<int>(category.part), category.page}].push_back(number);
            continue;
        }
        Unit unit;
        unit.object = number;
        unit.users = users.of[number];
        unitOf[number] = units.size();
        units.push_back(std::move(unit));
    }
    for (const auto& [key, members] : groups) {
        for (std::size_t begin = 0; begin < members.size(); begin += writeplan::kObjectsPerStream) {
            Unit unit;
            const std::size_t end = std::min(members.size(), begin + writeplan::kObjectsPerStream);
            for (std::size_t i = begin; i < end; ++i) {
                unit.members.push_back(members[i]);
                unitOf[members[i]] = units.size();
                const std::set<User>& memberUsers = users.of[members[i]];
                unit.users.insert(memberUsers.begin(), memberUsers.end());
            }
            units.push_back(std::move(unit));
        }
    }
    for (Unit& unit : units) unit.category = classify(unit.users);

    // Which units each user reaches -- qpdf's `obj_user_to_objects`, compressed objects counted as their stream.
    std::map<User, std::set<std::size_t>> unitsOf;
    for (const auto& [number, userSet] : users.of) {
        const auto found = unitOf.find(number);
        if (found == unitOf.end()) continue;
        for (const User& user : userSet) unitsOf[user].insert(found->second);
    }

    // Every page must be where qpdf's check looks for it.
    for (std::size_t i = 0; i < tree.pages.size(); ++i) {
        const Category& category = units[unitOf.at(tree.pages[i])].category;
        const bool right = i == 0 ? category.part == Part::FirstPrivate
                                  : category.part == Part::OtherPrivate && category.page == static_cast<int>(i);
        if (!right)
            return linError(core::ErrorCode::Unsupported, "error.pdf.linearizeUnsupported",
                            QStringLiteral("page %1").arg(i + 1));
    }

    // --- Parts, in file order -----------------------------------------------------------------------------------
    std::vector<bool> placed(units.size(), false);
    auto take = [&](std::vector<std::size_t>& part, std::size_t index) {
        if (placed[index]) return;
        placed[index] = true;
        part.push_back(index);
    };
    auto inPart = [&](Part part) {
        std::vector<std::size_t> out2;
        for (std::size_t i = 0; i < units.size(); ++i)
            if (!placed[i] && units[i].category.part == part) out2.push_back(i);
        return out2;
    };
    std::vector<std::size_t> part4;
    std::vector<std::size_t> part6;
    std::vector<std::size_t> part7;
    std::vector<std::size_t> part8;
    std::vector<std::size_t> part9;
    take(part4, unitOf.at(root));
    for (const std::size_t i : inPart(Part::Open)) take(part4, i);

    auto pushOutlines = [&](std::vector<std::size_t>& part) -> long long {
        if (outlinesRoot < 0) return 0;
        const std::size_t first = unitOf.at(outlinesRoot);
        const std::size_t before = part.size();
        take(part, first);
        for (const std::size_t i : inPart(Part::Outlines)) take(part, i);
        return static_cast<long long>(part.size() - before);
    };

    take(part6, unitOf.at(tree.pages[0]));
    for (const std::size_t i : inPart(Part::FirstPrivate)) take(part6, i);
    for (const std::size_t i : inPart(Part::FirstShared)) take(part6, i);
    long long outlineUnits = 0;
    if (outlinesFirst) outlineUnits = pushOutlines(part6);

    std::vector<long long> pageUnits(tree.pages.size(), 0);   // the page offset table's object counts
    pageUnits[0] = static_cast<long long>(part6.size());
    for (std::size_t page = 1; page < tree.pages.size(); ++page) {
        const std::size_t before = part7.size();
        take(part7, unitOf.at(tree.pages[page]));
        for (const std::size_t i : unitsOf[User{UserKind::Page, static_cast<int>(page), {}}]) {
            if (units[i].category.part == Part::OtherPrivate && units[i].category.page == static_cast<int>(page))
                take(part7, i);
        }
        pageUnits[page] = static_cast<long long>(part7.size() - before);
    }
    for (const std::size_t i : inPart(Part::OtherShared)) take(part8, i);

    for (const std::size_t i : unitsOf[User{UserKind::RootKey, -1, "Pages"}])
        if (units[i].category.part == Part::Other) take(part9, i);
    for (std::size_t page = 0; page < tree.pages.size(); ++page) {
        const CosObject& thumb = objects.at(tree.pages[page]).value.get("Thumb");
        if (thumb.isReference()) {
            const auto found = unitOf.find(thumb.reference().number);
            if (found != unitOf.end() && units[found->second].category.part == Part::ThumbPrivate) take(part9, found->second);
        }
        for (const std::size_t i : unitsOf[User{UserKind::Thumb, static_cast<int>(page), {}}])
            if (units[i].category.part == Part::ThumbPrivate) take(part9, i);
    }
    for (const std::size_t i : inPart(Part::ThumbPrivate)) take(part9, i);
    for (const std::size_t i : inPart(Part::ThumbShared)) take(part9, i);
    if (!outlinesFirst) outlineUnits = pushOutlines(part9);
    for (const std::size_t i : inPart(Part::Other)) take(part9, i);
    for (std::size_t i = 0; i < units.size(); ++i) take(part9, i);   // the unplaced, and anything left: last

    // --- Numbers ------------------------------------------------------------------------------------------------
    const bool streams = version.pack;
    std::map<long long, long long> numbers;   // source -> written
    long long next = 1;
    auto numberUnits = [&](const std::vector<std::size_t>& part) {
        for (const std::size_t i : part) {
            units[i].number = next++;
            if (units[i].object >= 0) numbers[units[i].object] = units[i].number;
        }
    };
    auto numberMembers = [&](const std::vector<std::size_t>& part) {
        for (const std::size_t i : part) {
            for (const long long member : units[i].members) {
                units[i].memberNumbers.push_back(next);
                numbers[member] = next++;
            }
        }
    };
    numberUnits(part7);
    numberUnits(part8);
    numberUnits(part9);
    const long long mainXrefNumber = streams ? next++ : -1;
    numberMembers(part7);
    numberMembers(part8);
    numberMembers(part9);
    const long long firstSection = next;   // F: the first-page section's first number, and the main section's /Size
    const long long linNumber = next++;
    const long long firstXrefNumber = streams ? next++ : -1;
    numberUnits(part4);
    const long long hintNumber = next++;
    numberUnits(part6);
    numberMembers(part4);
    numberMembers(part6);
    const long long total = next;
    out.size = total;
    out.renumbered = numbers;
    for (const auto& [number, object] : objects) out.kept.push_back(number);
    for (const auto& [number, entry] : table.entries())
        if (number > 0 && number <= kMaxObjectNumber && entry.type != XrefEntryType::Free && numbers.count(number) == 0)
            out.dropped.push_back(number);

    // --- The units' bytes ---------------------------------------------------------------------------------------
    std::map<long long, CosObject> remappedValues;
    for (const auto& [number, object] : objects) remappedValues.emplace(number, writeplan::remapped(object.value, numbers));
    for (Unit& unit : units) {
        if (unit.object >= 0) {
            unit.bytes = serializeIndirect(unit.number, 0, remappedValues.at(unit.object), objects.at(unit.object).data);
            continue;
        }
        std::vector<std::pair<long long, const CosObject*>> members;
        for (std::size_t m = 0; m < unit.members.size(); ++m)
            members.emplace_back(unit.memberNumbers[m], &remappedValues.at(unit.members[m]));
        auto packed = writeplan::pack(members);
        if (!packed) return packed.error();
        unit.bytes = serializeIndirect(unit.number, 0, packed.value().dictionary, packed.value().data);
        out.packed += static_cast<long long>(unit.members.size());
        ++out.objectStreams;
    }

    // The `/ID`: its first element kept, its second a hash of every object written -- not of the offsets, which this
    // hash must be known before.
    std::string firstId;
    const CosObject& id = table.trailer().get("ID");
    if (id.isArray() && !id.items().empty() && id.items()[0].isString()) firstId = id.items()[0].text();
    std::string second;
    {
        QCryptographicHash hash(QCryptographicHash::Md5);
        hash.addData(QByteArrayView(firstId.data(), static_cast<qsizetype>(firstId.size())));
        for (const auto* part : {&part4, &part6, &part7, &part8, &part9})
            for (const std::size_t i : *part)
                hash.addData(QByteArrayView(units[i].bytes.data(), static_cast<qsizetype>(units[i].bytes.size())));
        const QByteArray digest = hash.result();
        second.assign(digest.constData(), static_cast<std::size_t>(digest.size()));
    }
    const std::string idText = "[" + hexOf(firstId.empty() ? second : firstId) + hexOf(second) + "]";
    const long long rootNumber = numbers.at(root);
    const long long infoNumber = info > 0 ? numbers.at(info) : -1;

    // --- The fixed-width pieces ahead of the hint stream --------------------------------------------------------
    const std::string head = version.header + "\n%\xE2\xE3\xCF\xD3\n";
    auto linearizationObject = [&](long long length, long long hintAt, long long hintLength, long long firstPageEnd,
                                   long long mainAt) {
        return std::to_string(linNumber) + " 0 obj\n<< /Linearized 1 /L " + padded(length) + " /H [ " + padded(hintAt)
               + ' ' + padded(hintLength) + " ] /O " + std::to_string(units[part6.front()].number) + " /E "
               + padded(firstPageEnd) + " /N " + std::to_string(tree.pages.size()) + " /T " + padded(mainAt)
               + " >>\nendobj\n";
    };
    const long long firstCount = total - firstSection;
    // An upper bound on any offset or number this file will hold, so the first section's widths are known first.
    long long bound = static_cast<long long>(head.size()) + 4096 + total * 64;
    for (const Unit& unit : units) bound += static_cast<long long>(unit.bytes.size());
    bound += static_cast<long long>(tree.pages.size()) * 64 + 65536;   // the hint stream, generously
    const int width2 = std::max(writeplan::bytesFor(bound), writeplan::bytesFor(total));
    const int width3 = 1;   // the first section holds no free row and no index past 255 (kObjectsPerStream is 100)
    auto trailerText = [&](long long mainAt) {
        std::string text = "/Size " + std::to_string(total) + " /Root " + std::to_string(rootNumber) + " 0 R";
        if (infoNumber > 0) text += " /Info " + std::to_string(infoNumber) + " 0 R";
        text += " /ID " + idText + " /Prev " + padded(mainAt);
        return text;
    };
    auto firstSectionBytes = [&](const std::map<long long, writeplan::XrefRow>& rows, long long mainAt) {
        if (!streams) {
            std::string text = writeplan::classicSection(rows);
            text += "trailer\n<< " + trailerText(mainAt) + " >>\nstartxref\n0\n%%EOF\n";
            return text;
        }
        std::string data;
        for (const auto& [number, row] : rows) {
            data += static_cast<char>(row.type);
            appendBigEndian(data, row.field2, width2);
            appendBigEndian(data, row.field3, width3);
        }
        return std::to_string(firstXrefNumber) + " 0 obj\n<< /Type /XRef /Index [ " + std::to_string(firstSection) + ' '
               + std::to_string(firstCount) + " ] /W [ 1 " + std::to_string(width2) + ' ' + std::to_string(width3) + " ] "
               + trailerText(mainAt) + " /Length " + std::to_string(data.size()) + " >>\nstream\n" + data
               + "\nendstream\nendobj\n";
    };
    auto placeholderRows = [&]() {
        std::map<long long, writeplan::XrefRow> rows;
        for (long long n = firstSection; n < total; ++n) rows[n] = {1, 0, 0};
        return rows;
    };
    const long long linAt = static_cast<long long>(head.size());
    const long long linSize = static_cast<long long>(linearizationObject(0, 0, 0, 0, 0).size());
    const long long firstXrefAt = linAt + linSize;
    const long long firstXrefSize = static_cast<long long>(firstSectionBytes(placeholderRows(), 0).size());

    // --- Laid out without the hint stream: what every hint table offset means (Annex F.4) ------------------------
    long long cursor = firstXrefAt + firstXrefSize;
    for (const std::size_t i : part4) {
        units[i].at = cursor;
        cursor += static_cast<long long>(units[i].bytes.size());
    }
    const long long hintAt = cursor;
    for (const auto* part : {&part6, &part7, &part8, &part9}) {
        for (const std::size_t i : *part) {
            units[i].at = cursor;
            cursor += static_cast<long long>(units[i].bytes.size());
        }
    }
    const long long mainAtUnadjusted = cursor;
    auto lengthOf = [&](const std::vector<std::size_t>& part, std::size_t from, long long count) {
        long long length = 0;
        for (long long k = 0; k < count; ++k) length += static_cast<long long>(units[part[from + static_cast<std::size_t>(k)]].bytes.size());
        return length;
    };

    // --- The hint tables ---------------------------------------------------------------------------------------
    std::map<std::size_t, long long> sharedIndex;   // unit -> its row in the shared object table
    for (const std::size_t i : part6) sharedIndex[i] = static_cast<long long>(sharedIndex.size());
    for (const std::size_t i : part8) sharedIndex[i] = static_cast<long long>(sharedIndex.size());
    const long long sharedFirstPage = static_cast<long long>(part6.size());
    const long long sharedTotal = static_cast<long long>(sharedIndex.size());

    std::vector<long long> pageLength(tree.pages.size(), 0);
    std::vector<std::vector<long long>> pageShared(tree.pages.size());
    {
        pageLength[0] = lengthOf(part6, 0, pageUnits[0]);
        std::size_t from = 0;
        for (std::size_t page = 1; page < tree.pages.size(); ++page) {
            pageLength[page] = lengthOf(part7, from, pageUnits[page]);
            from += static_cast<std::size_t>(pageUnits[page]);
            std::vector<std::pair<long long, long long>> shared;   // written number, index
            for (const std::size_t i : unitsOf[User{UserKind::Page, static_cast<int>(page), {}}]) {
                const auto found = sharedIndex.find(i);
                if (units[i].users.size() > 1 && found != sharedIndex.end()) shared.emplace_back(units[i].number, found->second);
            }
            std::sort(shared.begin(), shared.end());
            for (const auto& [number, index] : shared) pageShared[page].push_back(index);
        }
    }
    const long long minObjects = *std::min_element(pageUnits.begin(), pageUnits.end());
    const long long maxObjects = *std::max_element(pageUnits.begin(), pageUnits.end());
    const long long minLength = *std::min_element(pageLength.begin(), pageLength.end());
    const long long maxLength = *std::max_element(pageLength.begin(), pageLength.end());
    long long maxShared = 0;
    for (const auto& shared : pageShared) maxShared = std::max(maxShared, static_cast<long long>(shared.size()));
    const int bitsObjects = nbits(maxObjects - minObjects);
    const int bitsLength = nbits(maxLength - minLength);
    const int bitsShared = nbits(maxShared);
    const int bitsIdentifier = nbits(sharedTotal);

    BitWriter bits;
    bits.write(static_cast<unsigned long long>(minObjects), 32);
    bits.write(static_cast<unsigned long long>(units[part6.front()].at), 32);
    bits.write(static_cast<unsigned long long>(bitsObjects), 16);
    bits.write(static_cast<unsigned long long>(minLength), 32);
    bits.write(static_cast<unsigned long long>(bitsLength), 16);
    bits.write(0, 32);                                              // least content offset (Acrobat's 0)
    bits.write(0, 16);
    bits.write(static_cast<unsigned long long>(minLength), 32);     // content length: the page's, as qpdf writes
    bits.write(static_cast<unsigned long long>(bitsLength), 16);
    bits.write(static_cast<unsigned long long>(bitsShared), 16);
    bits.write(static_cast<unsigned long long>(bitsIdentifier), 16);
    bits.write(0, 16);                                              // numerator bits
    bits.write(4, 16);                                              // denominator
    for (const long long count : pageUnits) bits.write(static_cast<unsigned long long>(count - minObjects), bitsObjects);
    bits.flush();
    for (const long long length : pageLength) bits.write(static_cast<unsigned long long>(length - minLength), bitsLength);
    bits.flush();
    for (const auto& shared : pageShared) bits.write(shared.size(), bitsShared);
    bits.flush();
    for (const auto& shared : pageShared)
        for (const long long index : shared) bits.write(static_cast<unsigned long long>(index), bitsIdentifier);
    bits.flush();
    bits.flush();   // numerators: none, at 0 bits
    bits.flush();   // content offsets: 0 bits
    for (const long long length : pageLength) bits.write(static_cast<unsigned long long>(length - minLength), bitsLength);
    bits.flush();
    const long long sharedAt = static_cast<long long>(bits.bytes().size());

    std::vector<long long> groupLength;
    for (const std::size_t i : part6) groupLength.push_back(static_cast<long long>(units[i].bytes.size()));
    for (const std::size_t i : part8) groupLength.push_back(static_cast<long long>(units[i].bytes.size()));
    const long long minGroup = *std::min_element(groupLength.begin(), groupLength.end());
    const long long maxGroup = *std::max_element(groupLength.begin(), groupLength.end());
    const int bitsGroup = nbits(maxGroup - minGroup);
    bits.write(part8.empty() ? 0ULL : static_cast<unsigned long long>(units[part8.front()].number), 32);
    bits.write(part8.empty() ? 0ULL : static_cast<unsigned long long>(units[part8.front()].at), 32);
    bits.write(static_cast<unsigned long long>(sharedFirstPage), 32);
    bits.write(static_cast<unsigned long long>(sharedTotal), 32);
    bits.write(0, 16);                                              // bits for a group's object count: one each
    bits.write(static_cast<unsigned long long>(minGroup), 32);
    bits.write(static_cast<unsigned long long>(bitsGroup), 16);
    for (const long long length : groupLength) bits.write(static_cast<unsigned long long>(length - minGroup), bitsGroup);
    bits.flush();
    for (std::size_t k = 0; k < groupLength.size(); ++k) bits.write(0, 1);   // no MD5 signature
    bits.flush();
    bits.flush();   // object counts minus one: 0 bits
    long long outlineAt = -1;
    if (outlinesRoot > 0) {
        outlineAt = static_cast<long long>(bits.bytes().size());
        const Unit& first = units[unitOf.at(outlinesRoot)];
        long long end = first.at;
        for (const std::size_t i : unitsOf[User{UserKind::RootKey, -1, "Outlines"}])
            end = std::max(end, units[i].at + static_cast<long long>(units[i].bytes.size()));
        bits.write(static_cast<unsigned long long>(first.number), 32);
        bits.write(static_cast<unsigned long long>(first.at), 32);
        bits.write(static_cast<unsigned long long>(outlineUnits), 32);
        bits.write(static_cast<unsigned long long>(end - first.at), 32);
        bits.flush();
    }
    std::string hint;
    {
        auto encoded = filters::flateEncode(bits.bytes());
        if (!encoded) return linError(core::ErrorCode::Unknown, "error.pdf.writeEncodeFailed");
        std::vector<CosObject::Entry> entries;
        entries.push_back({"S", CosObject::makeInteger(sharedAt)});
        if (outlineAt >= 0) entries.push_back({"O", CosObject::makeInteger(outlineAt)});
        entries.push_back({"Filter", CosObject::makeName("FlateDecode")});
        hint = serializeIndirect(hintNumber, 0, CosObject::makeStream(std::move(entries), CosStreamData{}),
                                 std::string(encoded.value().begin(), encoded.value().end()));
    }
    const long long hintLength = static_cast<long long>(hint.size());

    // --- The real offsets: everything after the hint stream moves by its length ---------------------------------
    auto actual = [&](long long at) { return at >= hintAt ? at + hintLength : at; };
    const long long mainAt = mainAtUnadjusted + hintLength;
    const Unit& lastFirstPage = units[part6.back()];
    const long long firstPageEnd = actual(lastFirstPage.at) + static_cast<long long>(lastFirstPage.bytes.size());

    std::map<long long, writeplan::XrefRow> firstRows;
    std::map<long long, writeplan::XrefRow> mainRows;
    auto rowsFor = [&](long long number) -> std::map<long long, writeplan::XrefRow>& {
        return number >= firstSection ? firstRows : mainRows;
    };
    mainRows[0] = {0, 0, 65535};
    firstRows[linNumber] = {1, linAt, 0};
    if (streams) firstRows[firstXrefNumber] = {1, firstXrefAt, 0};
    firstRows[hintNumber] = {1, hintAt, 0};
    for (const Unit& unit : units) {
        rowsFor(unit.number)[unit.number] = {1, actual(unit.at), 0};
        for (std::size_t m = 0; m < unit.memberNumbers.size(); ++m)
            rowsFor(unit.memberNumbers[m])[unit.memberNumbers[m]] = {2, unit.number, static_cast<long long>(m)};
    }

    // The main section, and `/T`: the white space before its first entry, or its stream's own offset.
    std::string mainSection;
    long long mainT = 0;
    if (!streams) {
        mainSection = writeplan::classicSection(mainRows);
        mainT = mainAt + static_cast<long long>(std::string("xref\n0 ").size() + std::to_string(firstSection).size());
        mainSection += "trailer\n<< /Size " + std::to_string(firstSection) + " /ID " + idText + " >>\n";
    } else {
        mainRows[mainXrefNumber] = {1, mainAt, 0};
        const writeplan::XrefStreamRows rows = writeplan::xrefStreamRows(mainRows);
        auto encoded = filters::flateEncode(rows.data);
        if (!encoded) return linError(core::ErrorCode::Unknown, "error.pdf.writeEncodeFailed");
        std::vector<CosObject::Entry> entries;
        entries.push_back({"Type", CosObject::makeName("XRef")});
        entries.push_back({"Size", CosObject::makeInteger(firstSection)});
        entries.push_back({"Index", CosObject::makeArray(rows.index)});
        entries.push_back({"W", CosObject::makeArray({CosObject::makeInteger(1), CosObject::makeInteger(rows.width2),
                                                      CosObject::makeInteger(rows.width3)})});
        entries.push_back({"ID", CosObject::makeArray({CosObject::makeString(firstId.empty() ? second : firstId, StringForm::Hex),
                                                       CosObject::makeString(second, StringForm::Hex)})});
        entries.push_back({"Filter", CosObject::makeName("FlateDecode")});
        mainSection = serializeIndirect(mainXrefNumber, 0, CosObject::makeStream(std::move(entries), CosStreamData{}),
                                        std::string(encoded.value().begin(), encoded.value().end()));
        mainT = mainAt;
    }
    mainSection += "startxref\n" + std::to_string(firstXrefAt) + "\n%%EOF\n";

    // --- The file ----------------------------------------------------------------------------------------------
    std::string& bytes = out.bytes;
    const long long length = mainAt + static_cast<long long>(mainSection.size());
    bytes.reserve(static_cast<std::size_t>(length));
    bytes = head;
    bytes += linearizationObject(length, hintAt, hintLength, firstPageEnd, mainT);
    const std::string firstXref = firstSectionBytes(firstRows, mainAt);
    if (static_cast<long long>(bytes.size()) != firstXrefAt || static_cast<long long>(firstXref.size()) != firstXrefSize)
        return linError(core::ErrorCode::Unknown, "error.pdf.linearizeLayout", QStringLiteral("first section"));
    bytes += firstXref;
    for (const std::size_t i : part4) bytes += units[i].bytes;
    if (static_cast<long long>(bytes.size()) != hintAt)
        return linError(core::ErrorCode::Unknown, "error.pdf.linearizeLayout", QStringLiteral("hint"));
    bytes += hint;
    for (const auto* part : {&part6, &part7, &part8, &part9})
        for (const std::size_t i : *part) bytes += units[i].bytes;
    if (static_cast<long long>(bytes.size()) != mainAt)
        return linError(core::ErrorCode::Unknown, "error.pdf.linearizeLayout", QStringLiteral("main section"));
    bytes += mainSection;
    if (static_cast<long long>(bytes.size()) != length)
        return linError(core::ErrorCode::Unknown, "error.pdf.linearizeLayout", QStringLiteral("length"));
    return out;
}

} // namespace rawpage::pdf::cos
