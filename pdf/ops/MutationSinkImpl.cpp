// pdf/ops/MutationSinkImpl -- implementation. Stage 3 T3. See the header for desired state.

#include "pdf/ops/MutationSinkImpl.h"

#include "pdf/ops/FlattenOps.h"
#include "pdf/ops/FormReader.h"

#include "pdf/ops/LayerOps.h"
#include "pdf/ops/OutlineOps.h"
#include "pdf/ops/StructureOps.h"

#include "core/Measure.h"
#include "core/doc/AnnotationGeometry.h"
#include "core/doc/TypedText.h"
#include "core/doc/Stamps.h"
#include "pdf/cos/ContentStreamBuilder.h"
#include "pdf/cos/Parser.h"
#include "pdf/cos/XrefRepair.h"
#include "pdf/ops/AnnotationOps.h"
#include "pdf/ops/AnnotationReader.h"
#include "pdf/ops/AppearanceStreamBuilder.h"
#include "pdf/ops/DecorationOps.h"
#include "pdf/ops/EmbeddedFileReader.h"
#include "pdf/cos/filters/FlateFilter.h"
#include "pdf/cos/filters/Filter.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <set>

namespace rawpage::pdf::ops {
namespace {

core::Error sinkError(core::ErrorCode code, const char* key, long long detail = -1)
{
    return core::Error{code, QLatin1String(key),
                       detail < 0 ? QString() : QString::number(static_cast<qlonglong>(detail))};
}

// -90 -> 270, 450 -> 90; nullopt for anything that is not a whole number of quarter turns.
std::optional<int> normalizeDegrees(int degrees)
{
    if (degrees % 90 != 0)
        return std::nullopt;
    return ((degrees % 360) + 360) % 360;
}

// The table a sink compares against. Through `openWithRepair()`, the reader's one entry point, so a
// damaged file's sink sees the same objects the rest of the product does; whether a REPAIRED file's
// update is written as a complete section is the save path's decision (D3-6, T8), not this class's.
core::Result<cos::XrefTable> tableFor(std::string_view bytes)
{
    auto opened = cos::openWithRepair(bytes);
    if (!opened)
        return opened.error();
    return std::move(opened.value().table);
}

cos::CosObject withoutSpans(cos::CosObject value)
{
    value.clearSpansRecursively();
    return value;
}

long long generationOf(const cos::XrefTable& table, long long number)
{
    const cos::XrefEntry* entry = table.find(number);
    return entry != nullptr && entry->type == cos::XrefEntryType::InFile ? entry->field3 : 0;
}

core::Error placementError(const core::AnnotationPlacement& at)
{
    return core::Error{core::ErrorCode::InvalidArgument, QLatin1String("error.pdf.annotationPlacement"),
                       QStringLiteral("%1:%2").arg(at.page).arg(at.position)};
}

core::Error listingMismatch(int page)
{
    return core::Error{core::ErrorCode::Corrupted, QLatin1String("error.save.verifyFailed"),
                       QStringLiteral("annotations:%1").arg(page + 1)};
}

const std::vector<MutationSinkImpl::ListedEntry> kNoEntries;

// The page dictionary as it is now, ready to be changed: a loose stream keeps its data descriptor (its
// payload is copied when the delta is written), anything else is a plain dictionary -- the rule
// `PageOps::rotatedPage` follows for Stage 3 guide issue I-12.
core::Result<cos::CosObject> currentPage(cos::XrefTable& table, long long number)
{
    auto fetched = table.fetch(number);
    if (!fetched || !fetched.value().object.isDictionary())
        return sinkError(core::ErrorCode::NotFound, "error.pdf.objectMissing", number);
    const cos::CosObject& current = fetched.value().object;
    std::vector<cos::CosObject::Entry> entries(current.entries().begin(), current.entries().end());
    const cos::XrefEntry* placed = table.find(number);
    if (current.isStream() && placed != nullptr && placed->type == cos::XrefEntryType::InFile) {
        const std::size_t size = table.source().size();
        const cos::CosStreamData& data = current.streamData();
        if (data.dataOffset <= size && data.dataLength <= size - data.dataOffset)
            return cos::CosObject::makeStream(std::move(entries), data);
    }
    return cos::CosObject::makeDictionary(std::move(entries));
}

void countArrayUsers(const std::vector<MutationSinkImpl::PageListing>& listings, std::map<long long, int>& users)
{
    users.clear();
    for (const MutationSinkImpl::PageListing& listing : listings) {
        if (listing.arrayObject) ++users[*listing.arrayObject];
    }
}

bool sameListing(const std::vector<MutationSinkImpl::ListedEntry>& a, const std::vector<MutationSinkImpl::ListedEntry>& b)
{
    return a.size() == b.size()
           && std::equal(a.begin(), a.end(), b.begin(),
                         [](const MutationSinkImpl::ListedEntry& x, const MutationSinkImpl::ListedEntry& y) {
                             return x.sameEntry(y);
                         });
}

// T5 (D6-5): whether `now` is drawn exactly as `disk` is, but for where -- the same appearance carried into
// another rectangle. The fields a reader never draws are taken from `disk` first: who wrote it and when,
// its thread and state, its flags (a lock is not ink; `Hidden` hides the appearance it has), its pop-up --
// and its text, except for free text and a dynamic stamp, whose appearances draw their text.
bool drawnTheSame(const core::Annotation& disk, const core::Annotation& now)
{
    core::Annotation probe = now;
    probe.nm = disk.nm;
    probe.author = disk.author;
    probe.subject = disk.subject;
    probe.created = disk.created;
    probe.modified = disk.modified;
    probe.flags = disk.flags;
    probe.inReplyTo = disk.inReplyTo;
    probe.replyType = disk.replyType;
    probe.stateModel = disk.stateModel;
    probe.state = disk.state;
    probe.popup = disk.popup;
    probe.parent = disk.parent;
    probe.open = disk.open;
    probe.hasAppearance = disk.hasAppearance;
    probe.sound = disk.sound;   // T14: a sound's samples are heard, never drawn
    probe.action = disk.action;         // Stage 7 T12: where a link goes, and how it flashes when clicked, are
    probe.highlight = disk.highlight;   // never drawn
    // Stage 6 T10: and a DYNAMIC stamp's, whose appearance draws its `/Contents` -- the lines it baked -- as free text
    // draws its text (`core/doc/Stamps`).
    if (disk.subtype != core::AnnotationSubtype::FreeText && core::stampKind(disk) != core::StampKind::Dynamic) {
        probe.contents = disk.contents;
        probe.richText = disk.richText;
    }
    return core::isMappedCopy(disk, probe);
}

bool sameSize(const core::PdfRect& a, const core::PdfRect& b)
{
    return std::abs(a.size.width - b.size.width) <= 1e-9 && std::abs(a.size.height - b.size.height) <= 1e-9;
}

// Stage 6 T8: whether a dictionary on disk DRAWS something the model does not hold, so that our builder -- which
// draws from the model -- would lose it. Such an annotation is never redrawn: an edit that would need it redrawn is
// refused by key, and a move carries its producer's appearance. **Since T12 (D6-14) the model holds a Line's leaders
// and caption** (`/LL`, `/LLE`, `/LLO`, `/Cap`, `/CP`, `/CO`) and a `/Measure`, and the builder draws them, so what
// is left is what it cannot draw: a `/Measure` on anything that is not a measurement, or one whose reading this build
// does not display (`core::measured` -- a fraction, a chain of units, a `/GEO` measure); and a caption holding a
// character WinAnsi cannot write.
bool drawsUnmodelled(const std::optional<cos::CosObject>& dictionary, const core::Annotation& now)
{
    if (!dictionary || !dictionary->isDictionary()) return false;
    if (dictionary->has("Measure") && (!core::measureKindOf(now) || !core::measured(now))) return true;
    if (now.subtype == core::AnnotationSubtype::Line && now.caption && !core::measured(now)) {
        for (const QChar c : now.contents) {
            if (c == QLatin1Char('\r') || c == QLatin1Char('\n')) break;
            if (!core::winAnsiCode(c.unicode())) return true;
        }
    }
    return false;
}

// A `/Rect` read back as the four numbers written, within what a written real keeps.
bool rectReadsBack(const cos::CosObject& dictionary, const core::PdfRect& rect)
{
    const cos::CosObject* written = dictionary.find("Rect");
    if (written == nullptr || !written->isArray() || written->items().size() != 4) return false;
    const double want[4] = {rect.left(), rect.bottom(), rect.right(), rect.top()};
    for (std::size_t i = 0; i < 4; ++i) {
        const cos::CosObject& n = written->items()[i];
        if (!n.isNumber() || std::abs(n.numberValue() - want[i]) > 0.01) return false;
    }
    return true;
}

// Stage 6 T14: whether the form `value` names in `written` is a well-formed, unfiltered stream of our own -- what a
// created or redrawn appearance must read back as, `/AP /N` and a mark's `/RO` alike.
bool formReadsBack(cos::XrefTable& written, const cos::CosObject& value)
{
    if (!value.isReference()) return false;
    auto stream = written.fetch(value.reference().number);
    if (!stream || !stream.value().object.isStream() || stream.value().object.has("Filter")) return false;
    return static_cast<bool>(cos::ContentStreamBuilder::check(stream.value().object.rawStreamData(written.source())));
}

// Stage 6 T14: whether a Sound's `/Sound` -- read from `written` -- is a sound stream with `sound`'s numbers whose bytes
// are exactly `flate`, `/FlateDecode`d -- compared as written, not inflated, as an attached file's are.
bool soundStreamHolds(cos::XrefTable& written, const cos::CosObject* value, const core::SoundData& sound, const std::string& flate)
{
    if (value == nullptr || !value->isReference()) return false;
    auto stream = written.fetch(value->reference().number);
    if (!stream || !stream.value().object.isStream()) return false;
    const cos::CosObject& s = stream.value().object;
    const auto number = [&s](const char* key) {
        const cos::CosObject* v = s.find(key);
        return v != nullptr && v->isNumber() ? v->numberValue() : -1.0;
    };
    const cos::CosObject* encoding = s.find("E");
    const cos::CosObject* filter = s.find("Filter");
    return number("R") == sound.rate && number("C") == sound.channels && number("B") == sound.bits
           && encoding != nullptr && encoding->isName()
           && QString::fromStdString(encoding->text()) == QString(core::soundEncodingName(sound.encoding))
           && filter != nullptr && filter->isName() && filter->text() == "FlateDecode"
           && s.rawStreamData(written.source()) == std::string_view(flate);
}

// Stage 6 T11: whether `specification` -- read from `written` -- is a file specification whose `/EF /F` stream holds
// exactly `flate`, the bytes RawPage compressed when the file was attached, under `/FlateDecode`. Byte for byte
// rather than decoded, so verifying a 50 MB attachment after every command is a comparison, not an inflate.
bool specificationHolds(cos::XrefTable& written, const cos::CosObject* specification, const std::string& flate)
{
    if (specification == nullptr || !specification->isReference()) return false;
    auto spec = written.fetch(specification->reference().number);
    if (!spec || !spec.value().object.isDictionary()) return false;
    const cos::CosObject& ef = spec.value().object.get("EF");
    const cos::CosObject& file = ef.get("F");
    if (!file.isReference()) return false;
    auto stream = written.fetch(file.reference().number);
    if (!stream || !stream.value().object.isStream()) return false;
    const cos::CosObject* filter = stream.value().object.find("Filter");
    if (filter == nullptr || !filter->isName() || filter->text() != "FlateDecode") return false;
    return stream.value().object.rawStreamData(written.source()) == std::string_view(flate);
}

// The bytes a key is written as, as a PDF string: a literal for printable ASCII, else UTF-16BE as hex --
// `core::nameTreeKeyBytes`, which is also what the model sorts by.
cos::CosObject keyString(const QString& key)
{
    const QByteArray bytes = core::nameTreeKeyBytes(key);
    const bool unicode = bytes.startsWith("\xFE\xFF");
    return cos::CosObject::makeString(bytes.toStdString(), unicode ? cos::StringForm::Hex : cos::StringForm::Literal);
}

// A file name as a byte string for `/F`: printable ASCII kept, every other character `_` -- `/UF` carries the
// name in Unicode (ISO 32000-1 §7.11.3), and `/F` is what a reader with no `/UF` shows.
cos::CosObject asciiFileName(const QString& name)
{
    std::string out;
    for (const QChar c : name) out += (c.unicode() >= 0x20 && c.unicode() < 0x7F) ? static_cast<char>(c.unicode()) : '_';
    return cos::CosObject::makeString(std::move(out));
}

} // namespace

// Stage 6 T7: the objects appearances share -- a font, and since T10 an image -- written into THIS update, once per
// key however many appearances name them. One per compose: a font written by an earlier save is not reused, so an
// update is read whole without its predecessor's objects being assumed (a later save could be of a file that lost
// it). S7 T4: numbered by the book as `shared:<key>`, written again as it was when the object asked for is the one
// the last compose wrote, and every key asked for RECORDED -- the unit being built names them, so writing that unit
// again later can bring them with it (`reuseUnit`).
class MutationSinkImpl::DeltaObjects final : public AppearanceObjects {
public:
    DeltaObjects(MutationSinkImpl& sink, cos::ObjectDelta& delta) : sink_(sink), delta_(delta) {}
    cos::CosRef shared(const std::string& key, cos::CosObject object) override { return put(key, std::move(object), std::nullopt); }
    // Stage 6 T10: an image stamp's picture and its mask -- one object per image however many stamps paint it.
    cos::CosRef sharedStream(const std::string& key, cos::CosObject dictionary, std::string data) override
    {
        return put(key, std::move(dictionary), std::move(data));
    }
    // Stage 7 T13: a page stamp's objects name each other -- each number the book's for its name, which `put` asks for
    // again and is given the same.
    cos::CosRef reserved(const std::string& key) override
    {
        if (const auto found = written_.find(key); found != written_.end()) return found->second;
        return cos::CosRef{delta_.reserve("shared:" + key), 0};
    }

    void startRecording() { recorded_.clear(); }
    const std::vector<std::string>& recorded() const noexcept { return recorded_; }
    // `key`'s object in this compose without its value: false when no compose has written it at its number.
    bool reuse(const std::string& key)
    {
        if (written_.count(key) != 0) return true;
        const auto found = sink_.sharedUnits_.find(key);
        if (found == sink_.sharedUnits_.end() || !found->second.objects.complete()) return false;
        const long long number = delta_.reserve("shared:" + key);
        if (number != found->second.objects.numbers.front() || !delta_.reuse(found->second.objects.written.front()))
            return false;
        found->second.objects.round = sink_.round_;
        written_.emplace(key, cos::CosRef{number, 0});
        return true;
    }

private:
    cos::CosRef put(const std::string& key, cos::CosObject object, std::optional<std::string> data)
    {
        if (std::find(recorded_.begin(), recorded_.end(), key) == recorded_.end()) recorded_.push_back(key);
        if (const auto found = written_.find(key); found != written_.end()) return found->second;
        const long long number = delta_.reserve("shared:" + key);
        SharedUnit& unit = sink_.sharedUnits_[key];
        const bool same = unit.objects.complete() && unit.objects.numbers.front() == number && unit.object == object
                          && unit.data == data;
        if (!same || !delta_.reuse(unit.objects.written.front())) {
            unit.object = object;
            unit.data = data;
            unit.objects = UnitObjects{};
            unit.objects.names = {"shared:" + key};
            unit.objects.numbers = {number};
            delta_.define(number, std::move(object), std::move(data));
        }
        unit.objects.round = sink_.round_;
        const cos::CosRef at{number, 0};
        written_.emplace(key, at);
        return at;
    }

    MutationSinkImpl& sink_;
    cos::ObjectDelta& delta_;
    std::map<std::string, cos::CosRef> written_;
    std::vector<std::string> recorded_;
};

namespace {

// S7 T4: a book name for an annotation identity, stable for the life of the revision.
std::string nameOf(const core::AnnotationId& id)
{
    switch (id.kind) {
    case core::AnnotationId::Kind::Object: return "o" + std::to_string(id.object);
    case core::AnnotationId::Kind::Created: return "c" + id.nm.toStdString();
    case core::AnnotationId::Kind::Direct: return "d" + std::to_string(id.page) + "." + std::to_string(id.position);
    }
    return "?";
}

} // namespace

cos::NumberBook& MutationSinkImpl::book()
{
    // Above every number the file defines, and every one it REFERENCES (Stage 3 guide I-12) -- the floor
    // `reserveNumbersThrough` used to raise in each compose, raised once, and THROUGH THE ALLOCATOR'S RULE: a
    // reference past ISO 32000-1 Annex C's limit names nothing and is ignored (Stage 7 guide I-04, found by
    // `fuzz_annot_pipeline` -- `largestReferenced + 1` overflowed on a reference to 2^63-1, and one just past the
    // limit numbered every new object where the reader refuses it).
    if (!book_) {
        cos::ObjectAllocator floor = cos::ObjectAllocator::forTable(table_);
        floor.reserveThrough(protection().largestReferenced);
        // S7 T6 (D7-29): and above every number a rewrite dropped, which an undo may bring back.
        for (const auto& retired : retired_) floor.reserveThrough(retired->floor);
        book_.emplace(floor.nextNumber());
    }
    return *book_;
}

const cos::Protection& MutationSinkImpl::protection()
{
    if (!protection_) protection_ = cos::IncrementalWriter::protection(table_);
    return *protection_;
}

void MutationSinkImpl::protect(cos::ObjectDelta& delta)
{
    cos::IncrementalWriter::protect(protection(), delta);
}

bool MutationSinkImpl::reuseUnit(UnitObjects& objects, cos::ObjectDelta& delta, DeltaObjects& shared)
{
    if (!objects.complete()) return false;
    for (std::size_t at = 0; at < objects.names.size(); ++at) {
        // An empty name is an object the file has, replaced: it has no number to keep.
        if (!objects.names[at].empty() && delta.reserve(objects.names[at]) != objects.numbers[at]) return false;
        if (delta.touches(objects.numbers[at])) return false;
    }
    for (const std::string& key : objects.shared) {
        if (!shared.reuse(key)) return false;
    }
    for (const Written& written : objects.written) delta.reuse(written);
    objects.round = round_;
    return true;
}

void MutationSinkImpl::composed(const cos::WrittenUpdate& update)
{
    // The writer lists its objects in number order.
    const auto writtenAt = [&update](long long number) -> const Written* {
        const auto found = std::lower_bound(update.objects.begin(), update.objects.end(), number,
                                            [](const Written& w, long long n) { return w->number < n; });
        return found != update.objects.end() && (*found)->number == number ? &*found : nullptr;
    };
    // Each unit used this round keeps its objects as written -- the ones built anew get them now -- and a
    // unit no compose used this round goes, its names already given back by the book.
    const auto keep = [&](UnitObjects& objects) {
        if (objects.round != round_) return false;
        if (!objects.complete()) {
            objects.written.clear();
            for (const long long number : objects.numbers) {
                const Written* found = writtenAt(number);
                if (found == nullptr) {
                    objects.written.clear();
                    return true;   // kept, but built again next time
                }
                objects.written.push_back(*found);
            }
        }
        return true;
    };
    for (auto it = createdUnits_.begin(); it != createdUnits_.end();)
        it = keep(it->second.objects) ? std::next(it) : createdUnits_.erase(it);
    for (auto it = editUnits_.begin(); it != editUnits_.end();)
        it = keep(it->second.objects) ? std::next(it) : editUnits_.erase(it);
    for (auto it = listingUnits_.begin(); it != listingUnits_.end();)
        it = keep(it->second.objects) ? std::next(it) : listingUnits_.erase(it);
    for (auto it = sharedUnits_.begin(); it != sharedUnits_.end();)
        it = keep(it->second.objects) ? std::next(it) : sharedUnits_.erase(it);
    for (auto& [key, graph] : graphs_) {   // S7 T5
        if (!keep(graph.unit)) {
            graph.unit = UnitObjects{};
            graph.mapping.clear();
        }
    }
    // And the annotations' block, when this round composed it anew.
    if (block_.round == round_ && !block_.complete()) {
        block_.written.clear();
        for (const long long number : block_.numbers) {
            const Written* found = writtenAt(number);
            if (found == nullptr) {
                block_ = AnnotationBlock{};
                break;
            }
            block_.written.push_back(*found);
        }
    }
    lastWritten_ = update.objects.size();
}

void MutationSinkImpl::composedNothing()
{
    composed(cos::WrittenUpdate{});
}

void MutationSinkImpl::forgetComposedForTesting()
{
    createdUnits_.clear();
    editUnits_.clear();
    listingUnits_.clear();
    sharedUnits_.clear();
    block_ = AnnotationBlock{};
    for (auto& [key, graph] : graphs_) {
        graph.unit = UnitObjects{};
        graph.mapping.clear();
    }
    fieldBuilds_.clear();   // S9 T5: every field's appearance built again
}

MutationSinkImpl::MutationSinkImpl(std::string_view bytes, cos::XrefTable table, PageWalk walk)
    : bytes_(bytes), table_(std::move(table)), walk_(std::move(walk))
{
    disk_ = readListings(table_, walk_);
    countArrayUsers(disk_, arrayUsers_);
    diskFiles_ = readFiles(table_);
    // S7 T2: the order on disk, the pages it lists, and their labels.
    diskWalk_ = walk_;
    for (const PageEntry& page : walk_.pages) knownPages_.insert(page.number);
    labels_ = PageOps::readLabels(table_, pageCount());
}

core::Result<std::unique_ptr<MutationSinkImpl>> MutationSinkImpl::open(std::string_view bytes)
{
    auto table = tableFor(bytes);
    if (!table)
        return table.error();
    auto walk = PageOps::walk(table.value());
    if (!walk)
        return walk.error();
    return std::unique_ptr<MutationSinkImpl>(
        new MutationSinkImpl(bytes, std::move(table).value(), std::move(walk).value()));
}

core::Status MutationSinkImpl::setPageRotation(int pageIndex, int degrees)
{
    // Validated in full before anything changes: A-33's "refused without trace".
    if (pageIndex < 0 || pageIndex >= pageCount())
        return sinkError(core::ErrorCode::InvalidArgument, "error.pdf.pageOutOfRange", pageIndex);
    const std::optional<int> normalized = normalizeDegrees(degrees);
    if (!normalized)
        return sinkError(core::ErrorCode::InvalidArgument, "error.pdf.rotationNotRightAngle",
                         degrees);

    const PageEntry& page = walk_.pages[static_cast<std::size_t>(pageIndex)];
    if (*normalized == page.effectiveRotate())
        desired_.erase(pageIndex);          // back to the disk: nothing to write for this page
    else
        desired_[pageIndex] = *normalized;
    return core::Status{};
}

int MutationSinkImpl::desiredRotation(int pageIndex) const
{
    if (const auto found = desired_.find(pageIndex); found != desired_.end())
        return found->second;
    if (pageIndex < 0 || pageIndex >= pageCount())
        return 0;
    return walk_.pages[static_cast<std::size_t>(pageIndex)].effectiveRotate();
}

// S7 T11: the outline's walks, used by the compose and by `adopt`.
namespace {

core::Error outlineError(core::ErrorCode code, const char* key, QString context = {})
{
    return core::Error{code, QLatin1String(key), std::move(context)};
}

// Every item of `items`, depth first.
template <typename Item, typename Visit>
void eachHeld(Item& items, Visit&& visit)
{
    for (auto& item : items) {
        visit(item);
        eachHeld(item.children, visit);
    }
}

void eachRead(const std::vector<core::OutlineItem>& items, const std::function<void(const core::OutlineItem&)>& visit)
{
    for (const core::OutlineItem& item : items) {
        visit(item);
        eachRead(item.children, visit);
    }
}

} // namespace

core::Result<cos::ObjectDelta> MutationSinkImpl::delta()
{
    // S7 T4: one round of the book -- every name this compose asks for keeps its number (see the header).
    ++round_;
    composedGroups_.clear();   // S7 T15
    composedText_.clear();     // Stage 8c T7
    book().beginRound();
    cos::ObjectDelta delta(table_, book());
    delta.reserveChanges(lastWritten_ + 16);
    // S7 T6 (D7-29): a number a rewrite dropped may be written again, at the generation it had.
    if (!retired_.empty()) delta.setRevival([this](long long number) { return retiredGeneration(number); });
    // A page dictionary is written ONCE, carrying every change to it: its rotation and, from Stage 6
    // T3, its /Annots -- `ObjectDelta` refuses one object replaced twice. Since Stage 7 T2 every object
    // two parts of a compose may both change -- a page's /Parent and its /Annots, the catalog's
    // /PageLabels, /OpenAction and /Names -- is gathered here and written once at the end.
    std::map<long long, cos::CosObject> pageDictionaries;

    // S7 T2: the page order first -- the tree, each moved or new page's /Parent and rotation -- so a new
    // page has a number and a dictionary before its annotations are listed on it; then the labels and
    // the repair of what names a page the document no longer has.
    std::set<int> handled;
    bool orderChanged = walk_.pages.size() != diskWalk_.pages.size();
    for (std::size_t at = 0; !orderChanged && at < walk_.pages.size(); ++at)
        orderChanged = walk_.pages[at].number != diskWalk_.pages[at].number;
    // S7 T5: every new page's number first, then the graphs pages draw from -- which point at those numbers -- and
    // each replaced or restored page's dictionary.
    numberNewPages(delta);
    if (core::Status graphs = composeGraphs(delta); !graphs) return graphs.error();
    if (core::Status replaced = composeReplacements(pageDictionaries, handled); !replaced) return replaced.error();
    // S7 T17 (D7-9): the layer commands' tree, before the groups inserted pages bring are listed on top of it.
    if (core::Status edited = composeLayerEdits(delta, pageDictionaries); !edited) return edited.error();
    if (core::Status layers = composeLayers(pageDictionaries); !layers) return layers.error();
    if (orderChanged) {
        if (core::Status order = composePageOrder(delta, pageDictionaries, handled); !order) return order.error();
    }
    for (const auto& [pageIndex, degrees] : desired_) {
        if (handled.count(pageIndex) != 0) continue;   // composed with its new parent above
        const PageEntry& page = walk_.pages[static_cast<std::size_t>(pageIndex)];
        auto dictionary = PageOps::rotatedPage(table_, page, degrees);
        if (!dictionary)
            return dictionary.error();
        if (dictionary.value())
            pageDictionaries.emplace(page.number, std::move(*dictionary.value()));
    }
    // S7 T9: boxes, a resize's wrapper and the thumbnail -- last of what a page dictionary carries, onto whatever the
    // steps above made of it.
    if (core::Status edits = composePageEdits(delta, pageDictionaries); !edits) return edits.error();
    // S7 T15 (D7-45): the watermark groups the pages now draw, listed -- after the forms that name them are written.
    if (core::Status groups = composeWatermarkGroups(pageDictionaries); !groups) return groups.error();
    if (core::Status labels = composeLabels(pageDictionaries); !labels) return labels.error();
    if (core::Status repairs = composeRepairs(pageDictionaries); !repairs) return repairs.error();
    // S7 T18 (D7-48): the tag tree's edits AFTER the repair -- which writes each key it changes from the DISK's value, so a
    // `/K` the tags reordered would be lost under one it stripped -- building each list again on what the repair left.
    if (core::Status tags = composeStructureEdits(pageDictionaries); !tags) return tags.error();
    // S7 T12: a link target a save could not write, its page now back -- onto the dictionary as the repair left it.
    if (core::Status parked = composeParkedLinks(pageDictionaries); !parked) return parked.error();
    // S7 T11 (D7-34): the outline AFTER the repair, which rewrites an item key by key over whatever is pending -- so a
    // target a bookmark command set is the one written, and an item the repair cleared is composed from what it made.
    if (core::Status outline = composeOutline(delta, pageDictionaries); !outline) return outline.error();
    // S7 T12 (D7-35): the named destinations, after the repair too, and before the attachments -- both write the catalog's
    // `/Names`, each through `pending`, so neither undoes the other.
    if (core::Status destinations = composeDestinations(delta, pageDictionaries); !destinations) return destinations.error();
    if (core::Status annotations = composeAnnotations(delta, pageDictionaries); !annotations)
        return annotations.error();
    if (core::Status files = composeFiles(delta, pageDictionaries); !files)   // Stage 6 T11
        return files.error();
    // S8 T6 (D8-11): the form without the fields whose widgets a flatten in force baked.
    if (core::Status fields = composeFlattenedFields(pageDictionaries); !fields) return fields.error();
    // S9 T5 (D9-4, D9-7): the fields' values AFTER the flattened fields -- from what that step left in a dictionary both touch.
    if (core::Status values = composeFieldValues(delta, pageDictionaries); !values) return values.error();
    // S9 T9 (D9-20): the open action, over whatever the repair left in the catalog.
    if (core::Status open = composeOpenAction(pageDictionaries); !open) return open.error();
    composeMerges(delta, pageDictionaries);   // S8 guide I-02: last, so no step above writes a merged group back

    std::set<long long> reserved;   // S7 T2: a new page is DEFINED at the number its compose reserved
    for (const auto& [negative, given] : composeNumbers_) reserved.insert(given);
    for (auto& [number, dictionary] : pageDictionaries) {
        if (reserved.count(number) != 0) {
            if (dictionary.isStream()) {
                const cos::CosStreamData& data = dictionary.streamData();
                std::string payload(bytes_.substr(data.dataOffset, data.dataLength));
                if (!delta.define(number, std::move(dictionary), std::move(payload)))
                    return sinkError(core::ErrorCode::Corrupted, "error.pdf.pageTreeChanged", number);
            } else if (!delta.define(number, std::move(dictionary))) {
                return sinkError(core::ErrorCode::Corrupted, "error.pdf.pageTreeChanged", number);
            }
            continue;
        }
        if (dictionary.isStream()) {
            // A page dictionary is a stream here only when its data lies in this buffer (issue I-12).
            const cos::CosStreamData& data = dictionary.streamData();
            std::string payload(bytes_.substr(data.dataOffset, data.dataLength));
            delta.replace(number, std::move(dictionary), std::move(payload));
        } else {
            delta.replace(number, std::move(dictionary));
        }
    }
    revive(delta);   // S7 T6 (D7-29): what a rewrite dropped and this update reaches again
    // S8 T5 (D8-8, D8-9): the metadata LAST, so the date goes beside a change and never instead of one.
    {
        const bool changed = !delta.isEmpty();
        auto metadata = MetadataOps::compose(table_, diskMetadata(), metadata_ ? &*metadata_ : nullptr, modified_, changed, delta);
        if (!metadata) return metadata.error();
        composedMetadata_ = std::move(metadata).value();
    }
    // S7 T4: the round ends HERE, before anything is written -- a name this compose did not ask for gives its number
    // back now, so the update's `/Size` and its free rows are the ones the next compose of the same state writes
    // (found by guide A-128: ended after the write, a deleted annotation's numbers were still counted by the update
    // the screen was shown, and given back for the save's).
    book().endRound();
    return delta;
}

// ==========================================================================================
// Annotations (Stage 6 T3)
// ==========================================================================================

bool MutationSinkImpl::ListedEntry::sameEntry(const ListedEntry& other) const
{
    if (kind != other.kind) return false;
    switch (kind) {
    case Kind::Reference: return reference == other.reference;
    case Kind::Value: return value == other.value;
    case Kind::Created: return nm == other.nm;
    }
    return false;
}

std::vector<MutationSinkImpl::PageListing> MutationSinkImpl::readListings(cos::XrefTable& table, const PageWalk& walk)
{
    std::vector<PageListing> out(walk.pages.size());
    for (std::size_t index = 0; index < walk.pages.size(); ++index) {
        auto page = table.fetch(walk.pages[index].number);
        if (!page || !page.value().object.isDictionary()) continue;
        const cos::CosObject* annots = page.value().object.find("Annots");
        if (annots == nullptr) continue;
        PageListing& listing = out[index];
        listing.present = true;

        std::optional<cos::IndirectObject> holder;
        const cos::CosObject* array = annots;
        if (annots->isReference()) {
            auto fetched = table.fetch(annots->reference().number);
            if (!fetched || !fetched.value().object.isArray()) continue;   // the reader notes it: nothing listed
            holder = std::move(fetched).value();
            array = &holder->object;
            listing.arrayObject = annots->reference().number;
        }
        if (!array->isArray()) continue;
        const std::vector<cos::CosObject>& items = array->items();
        listing.entries.reserve(items.size());
        for (std::size_t position = 0; position < items.size(); ++position) {
            ListedEntry entry;
            if (items[position].isReference()) {
                // Named as the reader names it -- by object number -- without fetching it: whether it is
                // a dictionary is the reader's question, and the sink never looks behind a reference.
                entry.kind = ListedEntry::Kind::Reference;
                entry.reference = items[position].reference();
                entry.id = core::AnnotationId::ofObject(entry.reference.number);
            } else {
                entry.kind = ListedEntry::Kind::Value;
                entry.value = items[position];
                entry.value.clearSpansRecursively();
                if (entry.value.isDictionary())
                    entry.id = core::AnnotationId::ofDirect(static_cast<int>(index), static_cast<int>(position));
            }
            listing.entries.push_back(std::move(entry));
        }
    }
    return out;
}

const std::vector<MutationSinkImpl::ListedEntry>& MutationSinkImpl::desiredListing(int page) const
{
    if (const auto found = desiredListings_.find(page); found != desiredListings_.end()) return found->second;
    if (page < 0 || page >= static_cast<int>(disk_.size())) return kNoEntries;
    return disk_[static_cast<std::size_t>(page)].entries;
}

const core::Annotation* MutationSinkImpl::createdAnnotation(const QString& nm) const
{
    const auto found = created_.find(nm);
    return found == created_.end() ? nullptr : &found->second;
}

std::vector<int> MutationSinkImpl::pagesWithAnnotationChanges() const
{
    std::vector<int> pages;
    for (const auto& [page, listing] : desiredListings_) pages.push_back(page);
    return pages;
}

std::vector<MutationSinkImpl::ListedEntry>& MutationSinkImpl::listingToChange(
    int page, std::map<int, std::vector<ListedEntry>>& scratch) const
{
    auto found = scratch.find(page);
    if (found == scratch.end()) found = scratch.emplace(page, desiredListing(page)).first;
    return found->second;
}

void MutationSinkImpl::commitListings(std::map<int, std::vector<ListedEntry>> changed)
{
    for (auto& [page, listing] : changed) {
        if (sameListing(listing, disk_[static_cast<std::size_t>(page)].entries))
            desiredListings_.erase(page);   // back to the disk: nothing to write for this page
        else
            desiredListings_[page] = std::move(listing);
    }
    // A created annotation no desired listing names any more is not written (add, then undo).
    std::set<QString> listed;
    for (const auto& [page, listing] : desiredListings_) {
        for (const ListedEntry& entry : listing) {
            if (entry.kind == ListedEntry::Kind::Created) listed.insert(entry.nm);
        }
    }
    for (auto it = created_.begin(); it != created_.end();) {
        if (listed.count(it->first) == 0) it = created_.erase(it);
        else ++it;
    }
}

core::Status MutationSinkImpl::canCreate(const core::Annotation& annotation)
{
    // A pop-up and a state reply are drawn by no appearance at all (T6, T9).
    if (!AppearanceStreamBuilder::drawsNothing(annotation)) {
        auto appearance = AppearanceStreamBuilder::normal(annotation);
        if (!appearance) return appearance.error();
    }
    // T11: a FileAttachment RawPage creates carries the file it attaches -- there is nothing to write as its /FS
    // otherwise.
    if (annotation.subtype == core::AnnotationSubtype::FileAttachment
        && (!annotation.attachment || !annotation.attachment->carried))
        return sinkError(core::ErrorCode::InvalidArgument, "error.attachment.noData", annotation.page);
    // T14: a redaction mark's `/RO` is drawn beside its `/AP` -- an overlay text no face can show is refused HERE, by
    // name, before any command exists -- and a Sound RawPage creates carries its samples.
    if (annotation.subtype == core::AnnotationSubtype::Redact) {
        auto overlay = AppearanceStreamBuilder::redactionOverlay(annotation);
        if (!overlay) return overlay.error();
    }
    if (annotation.subtype == core::AnnotationSubtype::Sound && (!annotation.sound || !annotation.sound->carried))
        return sinkError(core::ErrorCode::InvalidArgument, "error.sound.noData", annotation.page);
    return core::Status{};
}

core::Status MutationSinkImpl::insertAnnotations(const std::vector<core::AnnotationPlacement>& at,
                                                 const std::vector<core::Annotation>& annotations)
{
    ++annotationEpoch_;   // S7 T4: what the annotations compose to may change (`composeAnnotations`)
    if (at.empty() || at.size() != annotations.size())
        return sinkError(core::ErrorCode::InvalidArgument, "error.pdf.annotationPlacement",
                         static_cast<long long>(annotations.size()));

    // Everything on scratch copies of the touched listings: refused part-way, nothing has changed.
    std::map<int, std::vector<ListedEntry>> scratch;
    std::map<QString, core::Annotation> created;
    std::map<core::AnnotationId, LinkTarget> targets;   // S7 T12: a created link's target, resolved now
    for (std::size_t i = 0; i < at.size(); ++i) {
        const core::AnnotationPlacement& place = at[i];
        const core::Annotation& annotation = annotations[i];
        if (place.page < 0 || place.page >= pageCount()) return placementError(place);
        std::vector<ListedEntry>& listing = listingToChange(place.page, scratch);
        if (place.position < 0 || static_cast<std::size_t>(place.position) > listing.size())
            return placementError(place);

        ListedEntry entry;
        entry.id = annotation.id;
        if (const auto removed = removedEntries_.find(annotation.id); removed != removedEntries_.end()) {
            entry = removed->second;                        // listed again exactly as it was written
            entry.id = annotation.id;
        } else if (annotation.id.kind == core::AnnotationId::Kind::Object) {
            // S8 guide I-05: or the object a rewrite dropped -- deleted, saved whole, the delete undone (`revive`).
            const std::optional<long long> generation = generationHeld(annotation.id.object);
            if (!generation) return sinkError(core::ErrorCode::NotFound, "error.pdf.annotationUnknown", annotation.id.object);
            entry.kind = ListedEntry::Kind::Reference;      // the object on disk, unmodelled keys and all
            entry.reference = cos::CosRef{annotation.id.object, *generation};
        } else if (annotation.id.kind == core::AnnotationId::Kind::Created) {
            if (const auto saved = createdOnDisk_.find(annotation.id.nm); saved != createdOnDisk_.end()) {
                entry.kind = ListedEntry::Kind::Reference;  // created, and since saved: list that object
                entry.reference = saved->second;
            } else if (copies_.count(annotation.id.nm) != 0) {
                entry.kind = ListedEntry::Kind::Created;    // S7 T2: a copy, written from its source again
                entry.nm = annotation.id.nm;
            } else {
                // Written new -- so it must be a kind this build can draw (D6-6), asked now, not at save.
                if (core::Status writable = canCreate(annotation); !writable) return writable;
                if (annotation.subtype == core::AnnotationSubtype::Link) {
                    auto target = resolveLinkTarget(annotation);
                    if (!target) return target.error();
                    targets.insert_or_assign(annotation.id, std::move(target).value());
                }
                entry.kind = ListedEntry::Kind::Created;
                entry.nm = annotation.id.nm;
                created.insert_or_assign(entry.nm, annotation);
            }
        } else {
            // A direct entry the sink never removed: there is nothing on disk to list again.
            return sinkError(core::ErrorCode::NotFound, "error.pdf.annotationUnknown", annotation.id.position);
        }
        listing.insert(listing.begin() + place.position, std::move(entry));
    }

    for (auto& [nm, annotation] : created) created_.insert_or_assign(nm, std::move(annotation));
    for (auto& [id, target] : targets) linkTargets_.insert_or_assign(id, std::move(target));
    commitListings(std::move(scratch));
    return core::Status{};
}

core::Status MutationSinkImpl::removeAnnotations(const std::vector<core::AnnotationPlacement>& at)
{
    ++annotationEpoch_;   // S7 T4: what the annotations compose to may change (`composeAnnotations`)
    if (at.empty()) return sinkError(core::ErrorCode::InvalidArgument, "error.pdf.annotationPlacement", 0);
    std::map<int, std::vector<ListedEntry>> scratch;
    std::vector<std::pair<core::AnnotationId, ListedEntry>> removed;
    for (const core::AnnotationPlacement& place : at) {
        if (place.page < 0 || place.page >= pageCount()) return placementError(place);
        std::vector<ListedEntry>& listing = listingToChange(place.page, scratch);
        if (place.position < 0 || static_cast<std::size_t>(place.position) >= listing.size())
            return placementError(place);
        const ListedEntry& entry = listing[static_cast<std::size_t>(place.position)];
        if (!entry.id) return placementError(place);   // not an annotation: not the model's to drop
        // Kept when nothing else could list it again: a direct entry, or one a save promoted (T5) -- an
        // object number names itself, and a created annotation is the sink's own.
        if (entry.kind != ListedEntry::Kind::Created && entry.id->kind == core::AnnotationId::Kind::Direct)
            removed.emplace_back(*entry.id, entry);
        listing.erase(listing.begin() + place.position);
    }
    for (auto& [id, entry] : removed) removedEntries_.insert_or_assign(id, std::move(entry));
    commitListings(std::move(scratch));
    return core::Status{};
}

const MutationSinkImpl::Edit* MutationSinkImpl::editOf(const core::AnnotationId& id) const
{
    const auto found = edits_.find(id);
    return found == edits_.end() ? nullptr : &found->second;
}

std::optional<cos::CosObject> MutationSinkImpl::dictionaryOnDisk(const core::AnnotationId& id)
{
    const auto listedIn = [&id](const std::vector<ListedEntry>& entries) {
        return std::find_if(entries.begin(), entries.end(), [&id](const ListedEntry& entry) { return entry.id && *entry.id == id; });
    };
    // S8 guide I-09: as the file lists it, or -- deleted, saved, and the delete undone -- as it is listed again.
    for (const bool desired : {false, true}) {
        for (int page = 0; page < pageCount(); ++page) {
            const std::vector<ListedEntry>& entries = desired ? desiredListing(page) : disk_[static_cast<std::size_t>(page)].entries;
            const auto entry = listedIn(entries);
            if (entry == entries.end()) continue;
            if (entry->kind == ListedEntry::Kind::Value) return entry->value;
            if (entry->kind != ListedEntry::Kind::Reference) return std::nullopt;
            auto fetched = table_.fetch(entry->reference.number);
            if (!fetched || !fetched.value().object.isDictionary()) return std::nullopt;
            cos::CosObject object = fetched.value().object;
            object.clearSpansRecursively();
            return object;
        }
    }
    return std::nullopt;
}

core::Status MutationSinkImpl::replaceAnnotations(const std::vector<core::Annotation>& before,
                                                  const std::vector<core::Annotation>& after)
{
    ++annotationEpoch_;   // S7 T4: what the annotations compose to may change (`composeAnnotations`)
    if (before.empty() || before.size() != after.size())
        return sinkError(core::ErrorCode::InvalidArgument, "error.pdf.annotationUnknown",
                         static_cast<long long>(after.size()));

    // Everything on scratch copies: refused part-way, nothing has changed.
    std::map<core::AnnotationId, Edit> edits = edits_;
    std::map<QString, core::Annotation> created;
    std::map<core::AnnotationId, std::optional<LinkTarget>> targets;   // S7 T12: nullopt -- the disk's again
    // S7 T12: a link's target as the model has it, resolved now -- or nullopt where its dictionary on disk says the same.
    const auto linkTarget = [this](const core::Annotation& link, bool mayBeDisk) -> core::Result<std::optional<LinkTarget>> {
        auto target = resolveLinkTarget(link);
        if (!target) return target.error();
        if (mayBeDisk && linkTargetOnDisk(link.id, target.value())) return std::optional<LinkTarget>{};
        // Written, so it must be writable -- asked now, so a refusal changes nothing.
        auto writable = OutlineOps::withTarget(cos::CosObject::makeDictionary({}), link.action, cos::CosObject::makeReference(1, 0));
        if (!writable) return writable.error();
        return std::optional<LinkTarget>{std::move(target).value()};
    };
    for (std::size_t i = 0; i < after.size(); ++i) {
        const core::Annotation& was = before[i];
        const core::Annotation& now = after[i];
        const auto where = static_cast<long long>(i);
        if (!(was.id == now.id) || was.subtype != now.subtype || !now.id.isValid())
            return sinkError(core::ErrorCode::InvalidArgument, "error.pdf.annotationUnknown", where);

        // S7 T2: a COPY on a duplicated page is written from its source's dictionary, and editing one before
        // the duplicate is saved is refused by key -- after the save it is an annotation the file holds.
        if (now.id.kind == core::AnnotationId::Kind::Created && copies_.count(now.id.nm) != 0
            && createdOnDisk_.count(now.id.nm) == 0) {
            // Stage 7 guide I-23 (D7-37): but a LINK copy whose only change is its TARGET -- a pasted page's link named
            // again -- is a target the model set, held as any link's is (`linkTargets_`) and written over the copied
            // dictionary when it is composed (`copiedDictionary`); its target as copied again holds none.
            core::Annotation retargeted = was;
            retargeted.action = now.action;
            if (now.subtype != core::AnnotationSubtype::Link || !(retargeted == now))
                return sinkError(core::ErrorCode::Unsupported, "error.edit.copyNotSaved", where);
            if (now == copies_.at(now.id.nm).model) {
                targets.insert_or_assign(now.id, std::nullopt);
                continue;
            }
            auto target = linkTarget(now, false);
            if (!target) return target.error();
            targets.insert_or_assign(now.id, std::move(target).value());
            continue;
        }
        // A created annotation not yet saved is drawn anew from the model at compose: the change is the model's.
        if (now.id.kind == core::AnnotationId::Kind::Created && created_.count(now.id.nm) != 0) {
            if (!AppearanceStreamBuilder::drawsNothing(now)) {
                auto appearance = AppearanceStreamBuilder::normal(now);
                if (!appearance) return appearance.error();
            }
            if (now.subtype == core::AnnotationSubtype::Redact) {   // T14: and its /RO
                auto overlay = AppearanceStreamBuilder::redactionOverlay(now);
                if (!overlay) return overlay.error();
            }
            if (now.subtype == core::AnnotationSubtype::Link) {   // S7 T12: its target, resolved now
                auto target = linkTarget(now, false);
                if (!target) return target.error();
                targets.insert_or_assign(now.id, std::move(target).value());
            }
            created.insert_or_assign(now.id.nm, now);
            continue;
        }

        // Anything else must be something the file holds that this sink can name.
        bool known = false;
        switch (now.id.kind) {
        case core::AnnotationId::Kind::Object:
            known = generationHeld(now.id.object).has_value();   // S8 guide I-05: a dropped one too
            break;
        case core::AnnotationId::Kind::Created:
            known = createdOnDisk_.count(now.id.nm) != 0;
            break;
        case core::AnnotationId::Kind::Direct:
            for (int page = 0; page < pageCount() && !known; ++page) {
                for (const ListedEntry& entry : desiredListing(page)) {
                    if (entry.id && *entry.id == now.id) known = true;
                }
            }
            known = known || removedEntries_.count(now.id) != 0;
            break;
        }
        if (!known) return sinkError(core::ErrorCode::NotFound, "error.pdf.annotationUnknown", where);

        const auto existing = edits.find(now.id);
        const core::Annotation disk = existing != edits.end() ? existing->second.disk : was;
        if (now.subtype == core::AnnotationSubtype::Link) {   // S7 T12: the disk's target, or the model's resolved now
            auto target = linkTarget(now, true);
            if (!target) return target.error();
            targets.insert_or_assign(now.id, std::move(target).value());
        }
        if (now == disk) {
            edits.erase(now.id);   // back to the disk: nothing to write for it
            continue;
        }
        // The dictionary on disk, remembered the first time it is edited (see the header).
        if (existing == edits.end()) {
            std::vector<std::pair<core::Annotation, cos::CosObject>>& held = versions_[now.id];
            const bool seen = std::any_of(held.begin(), held.end(), [&disk](const auto& v) { return v.first == disk; });
            if (!seen) {
                if (std::optional<cos::CosObject> dictionary = dictionaryOnDisk(now.id))
                    held.emplace_back(disk, std::move(*dictionary));
            }
        }
        if (const auto remembered = versions_.find(now.id); remembered != versions_.end()) {
            const auto version = std::find_if(remembered->second.begin(), remembered->second.end(),
                                              [&now](const auto& v) { return v.first == now; });
            if (version != remembered->second.end()) {
                // A version the file has held: written again as it was, its own appearance with it.
                Edit edit{disk, now, false, version->second};
                edits.insert_or_assign(now.id, std::move(edit));
                continue;
            }
        }
        // REDRAWN only where what it draws changed -- or where it was scaled and this build can draw it,
        // since a stretched border is the producer's line made wider than they drew it. One with no `/AP`
        // keeps none: every reader draws it from the dictionary, which is rewritten. A STAMP scaled is not
        // redrawn (T10): it is a picture, drawn at its natural size and mapped onto whatever rectangle it has
        // (`core/doc/Stamps`), so the producer's own is carried -- an image stamp read from a file, whose pixels
        // the model does not hold, resizes like any other.
        Edit edit{disk, now, false, std::nullopt};
        const bool carried = drawnTheSame(disk, now);
        const bool picture = now.subtype == core::AnnotationSubtype::Stamp;
        if (disk.hasAppearance && (!carried || (!picture && !sameSize(disk.rect, now.rect)))) {
            if (AppearanceStreamBuilder::supports(now.subtype) && !drawsUnmodelled(dictionaryOnDisk(now.id), now)) {
                auto appearance = AppearanceStreamBuilder::normal(now);
                if (!appearance) return appearance.error();
                if (now.subtype == core::AnnotationSubtype::Redact) {   // T14: a mark is redrawn with its /RO
                    auto overlay = AppearanceStreamBuilder::redactionOverlay(now);
                    if (!overlay) return overlay.error();
                }
                edit.redraw = true;
            } else if (!carried) {
                return core::Error{core::ErrorCode::Unsupported, QLatin1String("error.pdf.appearanceUnsupported"),
                                   QString(core::annotationSubtypeName(now.subtype))};
            }
        }
        edits.insert_or_assign(now.id, std::move(edit));
    }

    edits_ = std::move(edits);
    for (auto& [nm, annotation] : created) created_.insert_or_assign(nm, std::move(annotation));
    for (auto& [id, target] : targets) {
        if (target) linkTargets_.insert_or_assign(id, std::move(*target));
        else linkTargets_.erase(id);
    }
    return core::Status{};
}

std::vector<int> MutationSinkImpl::pagesToRewrite() const
{
    std::set<int> pages;
    for (const auto& [page, listing] : desiredListings_) pages.insert(page);
    if (!edits_.empty()) {
        for (int page = 0; page < pageCount(); ++page) {
            for (const ListedEntry& entry : desiredListing(page)) {
                if (entry.kind == ListedEntry::Kind::Value && entry.id && edits_.count(*entry.id) != 0) {
                    pages.insert(page);
                    break;
                }
            }
        }
    }
    return std::vector<int>(pages.begin(), pages.end());
}

std::optional<cos::CosRef> MutationSinkImpl::resolveReference(const core::AnnotationId& id,
                                                              const std::map<QString, long long>& written) const
{
    switch (id.kind) {
    case core::AnnotationId::Kind::Object:
        return cos::CosRef{id.object, generationHeld(id.object).value_or(0)};
    case core::AnnotationId::Kind::Created:
        if (const auto here = written.find(id.nm); here != written.end()) return cos::CosRef{here->second, 0};
        if (const auto saved = createdOnDisk_.find(id.nm); saved != createdOnDisk_.end()) return saved->second;
        return std::nullopt;   // listed nowhere: nothing writes it
    case core::AnnotationId::Kind::Direct:
        break;
    }
    return std::nullopt;   // PDF can only point at an indirect object
}

core::Result<cos::CosObject> MutationSinkImpl::editedFrom(const cos::CosObject& onDisk, const Edit& edit,
                                                          cos::ObjectDelta& delta,
                                                          const std::map<QString, long long>& written,
                                                          AppearanceObjects& shared, const std::string& name)
{
    if (!onDisk.isDictionary())
        return sinkError(core::ErrorCode::NotFound, "error.pdf.annotationUnknown", edit.now.page);
    if (edit.restore) return *edit.restore;   // a version the file held, verbatim
    const ReferenceResolver resolve = [this, &written](const core::AnnotationId& id) { return resolveReference(id, written); };
    cos::CosObject edited = AnnotationOps::editedDictionary(onDisk, edit.disk, edit.now, resolve);
    if (edit.redraw) {
        auto appearance = AppearanceStreamBuilder::normal(edit.now, shared);
        if (!appearance) return appearance.error();
        const long long number =
            delta.add(name + ":ap", std::move(appearance.value().dictionary), std::move(appearance.value().data));
        edited = AnnotationOps::withEntry(edited, "AP",
                                          cos::CosObject::makeDictionary({{"N", cos::CosObject::makeReference(number, 0)}}));
        // T14: a redaction mark redrawn has its `/RO` drawn again too -- the overlay text, the fill and the repeat are
        // what an edit of a mark changes.
        if (edit.now.subtype == core::AnnotationSubtype::Redact) {
            auto overlay = AppearanceStreamBuilder::redactionOverlay(edit.now, shared);
            if (!overlay) return overlay.error();
            const long long ro = delta.add(name + ":ro", std::move(overlay.value().dictionary), std::move(overlay.value().data));
            edited = AnnotationOps::withEntry(edited, "RO", cos::CosObject::makeReference(ro, 0));
        }
    }
    return withLinkTarget(std::move(edited), edit.now.id);   // S7 T12: a target the model set
}

long long MutationSinkImpl::referenceFloor()
{
    // S7 T4: the same walk as `protection()`'s, made once per revision for both.
    return protection().largestReferenced;
}

namespace {

bool sameEdit(const MutationSinkImpl::Edit& a, const MutationSinkImpl::Edit& b)
{
    return a.redraw == b.redraw && a.disk == b.disk && a.now == b.now && a.restore == b.restore;
}

} // namespace

core::Status MutationSinkImpl::composeAnnotations(cos::ObjectDelta& delta,
                                                  std::map<long long, cos::CosObject>& pageDictionaries)
{
    const std::vector<int> rewrite = pagesToRewrite();
    if (rewrite.empty() && edits_.empty()) return core::Status{};
    // Before the first number is handed out: a number the file references without defining must not
    // be given a meaning by an annotation (Stage 3 guide issue I-12 -- `protectOriginal` raises the same
    // floor, but only after the delta is built, which is too late for the objects added here). S7 T4: the
    // book starts above it already; this keeps a delta without one honest.
    delta.reserveNumbersThrough(referenceFloor());

    // S7 T4: NOTHING ABOUT THE ANNOTATIONS CHANGED since the last compose -- no annotation command and no page removed,
    // restored or duplicated (each moves `annotationEpoch_`) -- so every object it wrote for them is written again as it
    // was, without visiting a unit: the visit was 1.3 microseconds an annotation (3.4 ms for 1,500, measured), and a held
    // `Alt+Down` pays it on every press. The page ORDER and a rotation leave them as they were, because what each one
    // writes is keyed by page OBJECT, not by index -- except a page whose dictionary this compose changes for another
    // reason, which its listing joins: then the units are visited, as they are after any failed compose.
    if (block_.complete() && block_.epoch == annotationEpoch_ && block_.round + 1 == round_) {
        // Nothing this compose already writes, or will write from `pageDictionaries`, is one of them.
        bool clear = true;
        for (const auto& [number, dictionary] : pageDictionaries)
            clear = clear && !std::binary_search(block_.numbers.begin(), block_.numbers.end(), number);
        for (std::size_t at = 0; clear && at < block_.numbers.size(); ++at) clear = !delta.touches(block_.numbers[at]);
        if (clear) {
            for (const std::string& name : block_.names) delta.reserve(name);
            for (const Written& object : block_.written) delta.reuse(object);
            for (auto& [nm, unit] : createdUnits_) unit.objects.round = round_;
            for (auto& [number, unit] : editUnits_) unit.objects.round = round_;
            for (auto& [number, unit] : listingUnits_) unit.objects.round = round_;
            for (auto& [key, unit] : sharedUnits_) unit.objects.round = round_;
            block_.round = round_;
            return core::Status{};
        }
    }
    block_ = AnnotationBlock{};
    AnnotationBlock block;
    block.epoch = annotationEpoch_;
    block.round = round_;
    bool blockable = true;
    const std::size_t firstChange = delta.changes().size();
    struct Tracing {
        cos::NumberBook& book;
        ~Tracing() { book.trace(nullptr); }
    } tracing{book()};
    book().trace(&block.names);

    std::map<QString, long long> written;   // nm -> the number this delta gave it
    DeltaObjects shared(*this, delta);      // T7: fonts, once each -- S7 T4: and as they were written
    std::map<core::AnnotationId, long long> promoted;   // T5: a direct dictionary edited -> its new object

    // T6: EVERY created annotation's number first, so two that name each other can both be written -- each
    // defined below, in the loop that lists it, or the compose fails and the delta is discarded. S7 T4: by
    // name, so the number is the one the last compose gave it.
    for (const int page : rewrite) {
        for (const ListedEntry& entry : desiredListing(page)) {
            if (entry.kind == ListedEntry::Kind::Created && written.count(entry.nm) == 0)
                written.emplace(entry.nm, delta.reserve("annot:" + entry.nm.toStdString()));
        }
    }
    const ReferenceResolver resolve = [this, &written](const core::AnnotationId& id) { return resolveReference(id, written); };
    // S7 T4: what a dictionary's three reference fields resolve to -- an input of it like the model itself.
    // S7 T12: and a link's, the page its target is written as now -- a page removed or restored rebuilds the unit.
    const auto referencesOf = [this, &resolve](const core::Annotation& a) {
        const auto one = [&resolve](const std::optional<core::AnnotationId>& id) {
            return id ? resolve(*id) : std::optional<cos::CosRef>{};
        };
        return std::vector<std::optional<cos::CosRef>>{one(a.popup), one(a.parent), one(a.inReplyTo), linkPageReference(a.id)};
    };

    for (const int page : rewrite) {
        const std::vector<ListedEntry>& listing = desiredListing(page);
        const long long pageNumber = objectOf(page);   // S7 T2: a new page's number in this compose
        const cos::CosRef pageRef{pageNumber, generationHeld(pageNumber).value_or(0)};

        std::vector<cos::CosObject> items;
        items.reserve(listing.size());
        for (const ListedEntry& entry : listing) {
            switch (entry.kind) {
            case ListedEntry::Kind::Reference:
                items.push_back(cos::CosObject::makeReference(entry.reference.number, entry.reference.generation));
                break;
            case ListedEntry::Kind::Value: {
                const auto edit = entry.id ? edits_.find(*entry.id) : edits_.end();
                if (edit == edits_.end()) {
                    items.push_back(onSurvivors(entry.value));   // S8 guide I-02
                    break;
                }
                // A direct dictionary first edited becomes an object (D6-4), and the page lists that.
                auto number = promoted.find(*entry.id);
                if (number == promoted.end()) {
                    const std::string name = "promoted:" + nameOf(*entry.id);
                    auto dictionary = editedFrom(entry.value, edit->second, delta, written, shared, name);
                    if (!dictionary) return dictionary.error();
                    number = promoted.emplace(*entry.id, delta.add(name, onSurvivors(std::move(dictionary).value()))).first;
                }
                items.push_back(cos::CosObject::makeReference(number->second, 0));
                break;
            }
            case ListedEntry::Kind::Created: {
                const auto number = written.find(entry.nm);
                if (number == written.end())
                    return sinkError(core::ErrorCode::NotFound, "error.pdf.annotationUnknown", page);
                // Its first listing writes it -- defined, or written again as it was -- and a second lists it.
                const bool first = !delta.touches(number->second);
                if (first && copies_.count(entry.nm) != 0) {
                    // S7 T2: a copy on a duplicated page, from its source's dictionary (D7-2).
                    auto copied = copiedDictionary(entry.nm, pageRef, delta, written, shared);
                    if (!copied) return copied.error();
                    if (!delta.define(number->second, onSurvivors(std::move(copied).value())))
                        return sinkError(core::ErrorCode::Corrupted, "error.pdf.annotationUnknown", page);
                } else if (first) {
                    const core::Annotation* annotation = createdAnnotation(entry.nm);
                    if (annotation == nullptr)
                        return sinkError(core::ErrorCode::NotFound, "error.pdf.annotationUnknown", page);
                    // S7 T4: WRITTEN AGAIN AS IT WAS when nothing it is built from changed (see the header).
                    std::vector<std::optional<cos::CosRef>> references = referencesOf(*annotation);
                    CreatedUnit& unit = createdUnits_[entry.nm];
                    if (unit.page == pageRef && unit.references == references && unit.annotation == *annotation
                        && reuseUnit(unit.objects, delta, shared)) {
                        items.push_back(cos::CosObject::makeReference(number->second, 0));
                        break;
                    }
                    const std::string base = entry.nm.toStdString();
                    UnitObjects objects;
                    objects.names.push_back("annot:" + base);
                    objects.numbers.push_back(number->second);
                    shared.startRecording();
                    std::optional<cos::CosRef> appearanceRef;
                    if (!AppearanceStreamBuilder::drawsNothing(*annotation)) {
                        auto appearance = AppearanceStreamBuilder::normal(*annotation, shared);
                        if (!appearance) return appearance.error();
                        appearanceRef = cos::CosRef{delta.add("ap:" + base, std::move(appearance.value().dictionary),
                                                              std::move(appearance.value().data)), 0};
                        objects.names.push_back("ap:" + base);
                        objects.numbers.push_back(appearanceRef->number);
                    }
                    auto dictionary = AnnotationOps::createdDictionary(*annotation, pageRef, appearanceRef, resolve);
                    if (!dictionary) return dictionary.error();
                    dictionary = withLinkTarget(std::move(dictionary).value(), annotation->id);   // S7 T12
                    if (!dictionary) return dictionary.error();
                    // T11: a FileAttachment's file, as its /FS -- its stream compressed once (`compressedFor`).
                    if (annotation->subtype == core::AnnotationSubtype::FileAttachment && annotation->attachment
                        && annotation->attachment->carried) {
                        const std::string* flate = compressedFor(QStringLiteral("nm:") + entry.nm, annotation->attachment->data);
                        if (flate == nullptr) return sinkError(core::ErrorCode::Corrupted, "error.attachment.undecodable", page);
                        const cos::CosRef spec = addFileSpecification(delta, "nm:" + base, *annotation->attachment, *flate);
                        dictionary = AnnotationOps::withEntry(dictionary.value(), "FS",
                                                              cos::CosObject::makeReference(spec.number, spec.generation));
                        for (const char* part : {":stream", ":spec"}) {
                            objects.names.push_back("nm:" + base + part);
                            objects.numbers.push_back(delta.reserve("nm:" + base + part));
                        }
                    }
                    // T14: a redaction mark's /RO, and a sound's samples as its /Sound stream -- compressed once.
                    if (annotation->subtype == core::AnnotationSubtype::Redact) {
                        auto overlay = AppearanceStreamBuilder::redactionOverlay(*annotation, shared);
                        if (!overlay) return overlay.error();
                        const long long ro = delta.add("ro:" + base, std::move(overlay.value().dictionary),
                                                       std::move(overlay.value().data));
                        dictionary = AnnotationOps::withEntry(dictionary.value(), "RO", cos::CosObject::makeReference(ro, 0));
                        objects.names.push_back("ro:" + base);
                        objects.numbers.push_back(ro);
                    }
                    if (annotation->subtype == core::AnnotationSubtype::Sound && annotation->sound && annotation->sound->carried) {
                        const core::SoundData& sound = *annotation->sound;
                        const std::string* flate = compressedFor(QStringLiteral("sound:") + entry.nm, sound.samples);
                        if (flate == nullptr) return sinkError(core::ErrorCode::Corrupted, "error.sound.undecodable", page);
                        const long long at = delta.add("sound:" + base, cos::CosObject::makeStream({
                            {"Type", cos::CosObject::makeName("Sound")},
                            {"R", cos::CosObject::makeInteger(sound.rate)},
                            {"C", cos::CosObject::makeInteger(sound.channels)},
                            {"B", cos::CosObject::makeInteger(sound.bits)},
                            {"E", cos::CosObject::makeName(QString(core::soundEncodingName(sound.encoding)).toStdString())},
                            {"Filter", cos::CosObject::makeName("FlateDecode")},
                        }, cos::CosStreamData{}), *flate);
                        dictionary = AnnotationOps::withEntry(dictionary.value(), "Sound", cos::CosObject::makeReference(at, 0));
                        objects.names.push_back("sound:" + base);
                        objects.numbers.push_back(at);
                    }
                    if (!delta.define(number->second, std::move(dictionary).value()))
                        return sinkError(core::ErrorCode::Corrupted, "error.pdf.annotationUnknown", page);
                    objects.shared = shared.recorded();
                    objects.round = round_;
                    unit.annotation = *annotation;
                    unit.page = pageRef;
                    unit.references = std::move(references);
                    unit.objects = std::move(objects);
                }
                items.push_back(cos::CosObject::makeReference(number->second, 0));
                break;
            }
            }
        }
        const bool empty = items.empty();

        // Into the page's own indirect array when it has one nobody else lists; else into the page. A
        // page left with NOTHING listed loses the key -- the value a page with no annotation had before
        // one was added and saved, and the one every reader reads an empty array as anyway (guide A-25).
        const PageListing& disk = disk_[static_cast<std::size_t>(page)];
        const bool ownArray = !empty && disk.arrayObject && arrayUsers_[*disk.arrayObject] == 1;
        // S7 T4: a listing WRITTEN AGAIN AS IT WAS when it lists what it listed -- into its own array, or into a
        // page dictionary nothing else in this compose changes (the order, a rotation and the labels come first).
        const long long target = ownArray ? *disk.arrayObject : pageNumber;
        const bool alone = ownArray || (pageDictionaries.count(pageNumber) == 0 && !delta.isNew(pageNumber));
        if (!alone) blockable = false;
        else if (!ownArray) block.intoPages.push_back(pageNumber);
        if (alone) {
            ListingUnit& unit = listingUnits_[target];
            if (unit.intoPage == !ownArray && unit.objects.complete() && unit.items == items
                && delta.reuse(unit.objects.written.front())) {
                unit.objects.round = round_;
                continue;
            }
            unit.items = items;
            unit.intoPage = !ownArray;
            unit.objects = UnitObjects{};
            unit.objects.numbers = {target};
            unit.objects.names = {std::string()};   // an object the file has: no book name
            unit.objects.round = round_;
        }
        cos::CosObject array = cos::CosObject::makeArray(std::move(items));
        if (ownArray) {
            delta.replace(*disk.arrayObject, std::move(array));
            continue;
        }
        auto base = pageDictionaries.find(pageNumber);
        if (base == pageDictionaries.end()) {
            auto current = currentPage(table_, pageNumber);
            if (!current) return current.error();
            base = pageDictionaries.emplace(pageNumber, std::move(current).value()).first;
        }
        base->second = empty ? AnnotationOps::withoutEntry(base->second, "Annots")
                             : AnnotationOps::withEntry(base->second, "Annots", std::move(array));
    }

    // T5: each edited annotation an object number names, rewritten ONCE however many pages list it -- and
    // only while some page lists it: an edit to an annotation since deleted is not what the update needs.
    std::set<core::AnnotationId> done;
    for (int page = 0; page < pageCount() && !edits_.empty(); ++page) {
        for (const ListedEntry& entry : desiredListing(page)) {
            if (entry.kind != ListedEntry::Kind::Reference || !entry.id) continue;
            const auto edit = edits_.find(*entry.id);
            if (edit == edits_.end() || !done.insert(*entry.id).second) continue;
            const long long target = entry.reference.number;
            const std::string name = "edit:" + nameOf(*entry.id);
            // S7 T4, guide I-03: ALREADY REWRITTEN BY THE REPAIR in this compose -- a link moved, then the page it
            // targets deleted (D7-2) -- so the edit is made ON the repaired dictionary and goes back where the repair
            // put it: one object, written once. A version the file held is not restored over a repair (it would
            // take the repair back); the edit is made from the model instead.
            if (const auto repaired = pageDictionaries.find(target); repaired != pageDictionaries.end()) {
                Edit onRepaired = edit->second;
                onRepaired.restore.reset();
                auto dictionary = editedFrom(repaired->second, onRepaired, delta, written, shared, name);
                if (!dictionary) return dictionary.error();
                repaired->second = std::move(dictionary).value();
                blockable = false;
                continue;
            }
            // S7 T4: written again as it was when the edit and what its references resolve to are the same.
            std::vector<std::optional<cos::CosRef>> references = referencesOf(edit->second.disk);
            for (std::optional<cos::CosRef>& now : referencesOf(edit->second.now)) references.push_back(now);
            EditUnit& unit = editUnits_[target];
            if (unit.references == references && sameEdit(unit.edit, edit->second) && reuseUnit(unit.objects, delta, shared))
                continue;
            auto onDisk = table_.fetch(target);
            if (!onDisk) return onDisk.error();
            shared.startRecording();
            auto dictionary = editedFrom(onDisk.value().object, edit->second, delta, written, shared, name);
            if (!dictionary) return dictionary.error();
            delta.replace(target, onSurvivors(std::move(dictionary).value()));
            UnitObjects objects;
            objects.names = {std::string()};
            objects.numbers = {target};
            if (!edit->second.restore && edit->second.redraw) {
                objects.names.push_back(name + ":ap");
                objects.numbers.push_back(delta.reserve(name + ":ap"));
                if (edit->second.now.subtype == core::AnnotationSubtype::Redact) {
                    objects.names.push_back(name + ":ro");
                    objects.numbers.push_back(delta.reserve(name + ":ro"));
                }
            }
            objects.shared = shared.recorded();
            objects.round = round_;
            unit.edit = edit->second;
            unit.references = std::move(references);
            unit.objects = std::move(objects);
        }
    }
    // Every number reserved is defined: a created annotation is listed on a page this compose rewrote.
    for (const auto& [nm, number] : written) {
        if (!delta.touches(number))
            return sinkError(core::ErrorCode::Corrupted, "error.pdf.annotationUnknown", static_cast<long long>(written.size()));
    }
    // S7 T4: what to write again whole next time -- `composed()` gives it the bytes.
    if (blockable) {
        for (std::size_t at = firstChange; at < delta.changes().size(); ++at) block.numbers.push_back(delta.changes()[at].number);
        for (const long long page : block.intoPages) block.numbers.push_back(page);
        std::sort(block.numbers.begin(), block.numbers.end());
        block_ = std::move(block);
    }
    return core::Status{};
}

core::Result<MutationSinkImpl::Reconciled> MutationSinkImpl::reconcile(cos::XrefTable& written, const PageWalk& walk,
                                                                       bool strict) const
{
    Reconciled out;
    out.listings = readListings(written, walk);
    if (out.listings.size() != disk_.size()) return listingMismatch(static_cast<int>(out.listings.size()));

    // S8 guide I-02: a direct entry is its VALUE, and a merge writes one that was on the merged layer naming the survivor.
    const auto sameEntry = [this](const ListedEntry& got, const ListedEntry& want) {
        if (want.kind != ListedEntry::Kind::Value || mergedInto_.empty()) return got.sameEntry(want);
        return got.kind == ListedEntry::Kind::Value && got.value == onSurvivors(want.value);
    };
    const std::vector<int> rewrite = pagesToRewrite();
    for (std::size_t index = 0; index < out.listings.size(); ++index) {
        const int page = static_cast<int>(index);
        std::vector<ListedEntry>& actual = out.listings[index].entries;
        const bool touched = std::binary_search(rewrite.begin(), rewrite.end(), page);
        const std::vector<ListedEntry>& expected = desiredListing(page);

        if (!touched) {
            // A page this sink did not change: the same listing, whose entries keep their names.
            if (!std::equal(actual.begin(), actual.end(), expected.begin(), expected.end(), sameEntry)) {
                if (strict) return listingMismatch(page);
                continue;   // a file this sink did not compose: read as it is
            }
            for (std::size_t at = 0; at < actual.size(); ++at) actual[at].id = expected[at].id;
            continue;
        }

        if (actual.size() != expected.size()) return listingMismatch(page);
        for (std::size_t at = 0; at < actual.size(); ++at) {
            const ListedEntry& want = expected[at];
            ListedEntry& got = actual[at];
            if (want.kind == ListedEntry::Kind::Value && want.id && edits_.count(*want.id) != 0) {
                // T5: a direct dictionary edited -- listed now as the object it became.
                if (got.kind != ListedEntry::Kind::Reference) return listingMismatch(page);
                got.id = want.id;
                continue;
            }
            if (want.kind != ListedEntry::Kind::Created) {
                if (!sameEntry(got, want)) return listingMismatch(page);
                got.id = want.id;
                continue;
            }
            // S7 T2: a COPY reads back as a reference to a dictionary with its /NM and its page as /P; its
            // appearance is its source's, carried as written.
            if (copies_.count(want.nm) != 0) {
                if (got.kind != ListedEntry::Kind::Reference) return listingMismatch(page);
                // S7 T5: a copy listed by a second page (its source was listed by two) is the SAME object -- its /P
                // names the page that wrote it, which was checked there.
                if (const auto seen = out.created.find(want.nm); seen != out.created.end()) {
                    if (!(seen->second == got.reference)) return listingMismatch(page);
                    got.id = want.id;
                    continue;
                }
                auto object = written.fetch(got.reference.number);
                if (!object || object.value().object.type() != cos::CosType::Dictionary) return listingMismatch(page);
                const cos::CosObject& d = object.value().object;
                const cos::CosObject* nm = d.find("NM");
                const cos::CosObject* owner = d.find("P");
                if (nm == nullptr || !nm->isString() || EmbeddedFileReader::decodeTextString(nm->text()) != want.nm
                    || owner == nullptr || !owner->isReference() || owner->reference().number != walk.pages[index].number)
                    return listingMismatch(page);
                got.id = want.id;
                out.created.insert_or_assign(want.nm, got.reference);
                continue;
            }
            // A created annotation: a reference to a dictionary that IS it -- its /NM, its /Subtype, its
            // page as /P -- with a well-formed normal appearance of our own, unfiltered.
            const core::Annotation* annotation = createdAnnotation(want.nm);
            if (got.kind != ListedEntry::Kind::Reference || annotation == nullptr) return listingMismatch(page);
            auto object = written.fetch(got.reference.number);
            if (!object || object.value().object.type() != cos::CosType::Dictionary) return listingMismatch(page);
            const cos::CosObject& d = object.value().object;
            const cos::CosObject* nm = d.find("NM");
            const cos::CosObject* subtype = d.find("Subtype");
            const cos::CosObject* owner = d.find("P");
            if (nm == nullptr || !nm->isString() || EmbeddedFileReader::decodeTextString(nm->text()) != want.nm
                || subtype == nullptr || !subtype->isName()
                || QString::fromStdString(subtype->text()) != QString(core::annotationSubtypeName(annotation->subtype))
                || owner == nullptr || !owner->isReference() || owner->reference().number != walk.pages[index].number)
                return listingMismatch(page);
            if (AppearanceStreamBuilder::drawsNothing(*annotation)) {
                if (d.has("AP")) return listingMismatch(page);   // T6: a pop-up is written with none
            } else {
                const cos::CosObject& normal = d.get("AP").get("N");
                if (!normal.isReference()) return listingMismatch(page);
                auto stream = written.fetch(normal.reference().number);
                if (!stream || !stream.value().object.isStream() || stream.value().object.has("Filter"))
                    return listingMismatch(page);
                if (!cos::ContentStreamBuilder::check(stream.value().object.rawStreamData(written.source())))
                    return listingMismatch(page);
            }
            // T14: a created mark's /RO is a well-formed form of our own; a created sound's /Sound holds exactly the
            // samples compressed when it was made.
            if (annotation->subtype == core::AnnotationSubtype::Redact && !formReadsBack(written, d.get("RO")))
                return listingMismatch(page);
            if (annotation->subtype == core::AnnotationSubtype::Sound) {
                const auto cached = compressed_.find(QStringLiteral("sound:") + want.nm);
                if (!annotation->sound || cached == compressed_.end()
                    || !soundStreamHolds(written, d.find("Sound"), *annotation->sound, cached->second.flate))
                    return listingMismatch(page);
            }
            // T11: a created FileAttachment's /FS holds the very bytes compressed when it was made.
            if (annotation->subtype == core::AnnotationSubtype::FileAttachment) {
                const auto cached = compressed_.find(QStringLiteral("nm:") + want.nm);
                if (cached == compressed_.end() || !specificationHolds(written, d.find("FS"), cached->second.flate))
                    return listingMismatch(page);
            }
            got.id = want.id;
            out.created.insert_or_assign(want.nm, got.reference);
        }
    }

    // T6: every reference a created annotation makes to another created one reads back as the object that one
    // was written at -- a note's `/Popup`, its pop-up's `/Parent`, a strikeout's `/IRT` to its caret -- and one
    // whose target nothing wrote is absent rather than pointing somewhere.
    for (const auto& [nm, at] : out.created) {
        const core::Annotation* annotation = createdAnnotation(nm);
        if (annotation == nullptr) continue;
        auto object = written.fetch(at.number);
        if (!object || !object.value().object.isDictionary()) return listingMismatch(annotation->page);
        const cos::CosObject& d = object.value().object;
        for (const auto& [key, target] : {std::pair{"IRT", annotation->inReplyTo}, std::pair{"Popup", annotation->popup},
                                          std::pair{"Parent", annotation->parent}}) {
            if (!target || target->kind != core::AnnotationId::Kind::Created) continue;
            std::optional<cos::CosRef> want;
            if (const auto here = out.created.find(target->nm); here != out.created.end()) want = here->second;
            else if (const auto saved = createdOnDisk_.find(target->nm); saved != createdOnDisk_.end()) want = saved->second;
            const cos::CosObject* value = d.find(key);
            if (!want) {
                if (value != nullptr) return listingMismatch(annotation->page);
                continue;
            }
            if (value == nullptr || !value->isReference() || value->reference().number != want->number)
                return listingMismatch(annotation->page);
        }
    }

    // T5: every edited annotation reads back edited -- the dictionary its listing names has its subtype and
    // its new rectangle, and a well-formed appearance of our own where it was redrawn.
    for (std::size_t index = 0; index < out.listings.size() && !edits_.empty(); ++index) {
        for (const ListedEntry& entry : out.listings[index].entries) {
            if (entry.kind != ListedEntry::Kind::Reference || !entry.id) continue;
            const auto edit = edits_.find(*entry.id);
            if (edit == edits_.end()) continue;
            const int page = static_cast<int>(index);
            auto object = written.fetch(entry.reference.number);
            if (!object || !object.value().object.isDictionary()) return listingMismatch(page);
            const cos::CosObject& d = object.value().object;
            const cos::CosObject* subtype = d.find("Subtype");
            if (subtype == nullptr || !subtype->isName()
                || QString::fromStdString(subtype->text()) != QString(core::annotationSubtypeName(edit->second.now.subtype))
                || !rectReadsBack(d, edit->second.now.rect))
                return listingMismatch(page);
            if (edit->second.redraw) {
                const cos::CosObject& normal = d.get("AP").get("N");
                if (!normal.isReference()) return listingMismatch(page);
                auto stream = written.fetch(normal.reference().number);
                if (!stream || !stream.value().object.isStream() || stream.value().object.has("Filter")
                    || !cos::ContentStreamBuilder::check(stream.value().object.rawStreamData(written.source())))
                    return listingMismatch(page);
                if (edit->second.now.subtype == core::AnnotationSubtype::Redact && !formReadsBack(written, d.get("RO")))
                    return listingMismatch(page);   // T14: a mark redrawn with its /RO
            }
        }
    }
    return out;
}

// ==========================================================================================
// Attachments (Stage 6 T11) -- the header's rule over `/Names /EmbeddedFiles`
// ==========================================================================================

bool MutationSinkImpl::ListedFile::sameEntry(const ListedFile& other) const
{
    if (kind != other.kind) return false;
    if (kind == Kind::Disk) return keyObject == other.keyObject && value == other.value;
    return key == other.key && created == other.created;
}

std::vector<MutationSinkImpl::ListedFile> MutationSinkImpl::readFiles(cos::XrefTable& table)
{
    std::vector<ListedFile> out;
    for (NameTreeEntry& entry : EmbeddedFileReader::entries(table)) {
        ListedFile file;
        file.kind = ListedFile::Kind::Disk;
        if (entry.key.isString()) {
            file.key = EmbeddedFileReader::decodeTextString(entry.key.text());
            file.keyBytes = QByteArray(entry.key.text().data(), static_cast<qsizetype>(entry.key.text().size()));
        }
        file.keyObject = std::move(entry.key);
        file.value = std::move(entry.value);
        out.push_back(std::move(file));
    }
    return out;
}

const std::vector<MutationSinkImpl::ListedFile>& MutationSinkImpl::desiredFiles() const
{
    return desiredFiles_ ? *desiredFiles_ : diskFiles_;
}

void MutationSinkImpl::commitFiles(std::vector<ListedFile> files)
{
    const bool asOnDisk = files.size() == diskFiles_.size()
                          && std::equal(files.begin(), files.end(), diskFiles_.begin(),
                                        [](const ListedFile& a, const ListedFile& b) { return a.sameEntry(b); });
    if (asOnDisk) desiredFiles_.reset();   // back to the disk: nothing to write
    else desiredFiles_ = std::move(files);
    // A carried file nothing desired names any more is not compressed for any compose (attach, then undo).
    const std::vector<ListedFile>& now = desiredFiles();
    for (auto it = compressed_.begin(); it != compressed_.end();) {
        const bool named = !it->first.startsWith(QLatin1String("key:"))
                           || std::any_of(now.begin(), now.end(), [&it](const ListedFile& f) {
                                  return f.kind == ListedFile::Kind::Created && QStringLiteral("key:") + f.key == it->first;
                              });
        if (named) ++it;
        else it = compressed_.erase(it);
    }
}

core::Status MutationSinkImpl::insertAttachments(const std::vector<core::DocumentAttachment>& files)
{
    if (files.empty()) return sinkError(core::ErrorCode::InvalidArgument, "error.attachment.unknown", 0);
    // Everything on scratch copies: refused part-way, nothing has changed.
    std::vector<ListedFile> scratch = desiredFiles();
    std::map<QString, RemovedFile> removed = removedFiles_;
    std::vector<const core::DocumentAttachment*> restores;
    std::vector<const core::DocumentAttachment*> attached;
    std::set<QString> keys;
    for (const core::DocumentAttachment& file : files) {
        if (file.key.isEmpty() || !keys.insert(file.key).second)
            return core::Error{core::ErrorCode::InvalidArgument, QLatin1String("error.attachment.duplicateKey"), file.key};
        if (std::any_of(scratch.begin(), scratch.end(), [&file](const ListedFile& f) { return f.key == file.key; }))
            return core::Error{core::ErrorCode::InvalidArgument, QLatin1String("error.attachment.duplicateKey"), file.key};
        if (removed.count(file.key) != 0) restores.push_back(&file);
        else if (file.file.carried) attached.push_back(&file);
        else return core::Error{core::ErrorCode::InvalidArgument, QLatin1String("error.attachment.noData"), file.key};
    }

    // The pairs put back first, the LATEST removal first, each at the place it had -- undo is last-in-first-out,
    // so each place is the one its removal left.
    std::sort(restores.begin(), restores.end(), [&removed](const core::DocumentAttachment* a, const core::DocumentAttachment* b) {
        return removed.at(a->key).sequence > removed.at(b->key).sequence;
    });
    for (const core::DocumentAttachment* file : restores) {
        const RemovedFile was = removed.at(file->key);
        scratch.insert(scratch.begin() + static_cast<std::ptrdiff_t>(std::min(was.position, scratch.size())), was.entry);
        removed.erase(file->key);
    }
    // Then each new file where its key sorts.
    for (const core::DocumentAttachment* file : attached) {
        ListedFile entry;
        entry.kind = ListedFile::Kind::Created;
        entry.key = file->key;
        entry.keyBytes = core::nameTreeKeyBytes(file->key);
        entry.created = *file;
        const auto at = std::find_if(scratch.begin(), scratch.end(),
                                     [&entry](const ListedFile& f) { return entry.keyBytes < f.keyBytes; });
        scratch.insert(at, std::move(entry));
    }
    removedFiles_ = std::move(removed);
    commitFiles(std::move(scratch));
    return core::Status{};
}

core::Status MutationSinkImpl::removeAttachments(const std::vector<QString>& keys)
{
    if (keys.empty()) return sinkError(core::ErrorCode::InvalidArgument, "error.attachment.unknown", 0);
    std::vector<ListedFile> scratch = desiredFiles();
    std::map<QString, RemovedFile> removed = removedFiles_;
    long long sequence = removalSequence_;
    for (const QString& key : keys) {
        const auto at = std::find_if(scratch.begin(), scratch.end(),
                                     [&key](const ListedFile& f) { return !key.isEmpty() && f.key == key; });
        if (at == scratch.end()) return core::Error{core::ErrorCode::NotFound, QLatin1String("error.attachment.unknown"), key};
        // A pair the file holds is kept, so an undo lists it again; an attached one is its command's to carry.
        if (at->kind == ListedFile::Kind::Disk)
            removed.insert_or_assign(key, RemovedFile{*at, static_cast<std::size_t>(at - scratch.begin()), ++sequence});
        scratch.erase(at);
    }
    removedFiles_ = std::move(removed);
    removalSequence_ = sequence;
    commitFiles(std::move(scratch));
    return core::Status{};
}

const std::string* MutationSinkImpl::compressedFor(const QString& cacheKey, const QByteArray& data)
{
    if (const auto found = compressed_.find(cacheKey); found != compressed_.end() && found->second.data == data)
        return &found->second.flate;
    auto flate = cos::filters::flateEncode(std::string_view(data.constData(), static_cast<std::size_t>(data.size())));
    if (!flate) return nullptr;
    Compressed entry{data, std::string(flate.value().begin(), flate.value().end())};
    return &compressed_.insert_or_assign(cacheKey, std::move(entry)).first->second.flate;
}

cos::CosRef MutationSinkImpl::addFileSpecification(cos::ObjectDelta& delta, const std::string& name,
                                                   const core::EmbeddedFile& file, std::string compressed)
{
    using cos::CosObject;
    std::vector<CosObject::Entry> params;
    const long long size = file.carried ? static_cast<long long>(file.data.size()) : file.size;
    if (size >= 0) params.push_back({"Size", CosObject::makeInteger(size)});
    if (file.checksum.size() == 16)
        params.push_back({"CheckSum", CosObject::makeString(file.checksum.toStdString(), cos::StringForm::Hex)});
    if (!file.created.raw.isEmpty()) params.push_back({"CreationDate", AnnotationOps::textString(file.created.raw)});
    if (!file.modified.raw.isEmpty()) params.push_back({"ModDate", AnnotationOps::textString(file.modified.raw)});

    std::vector<CosObject::Entry> stream{{"Type", CosObject::makeName("EmbeddedFile")}};
    if (!file.mime.isEmpty()) stream.push_back({"Subtype", CosObject::makeName(file.mime.toStdString())});
    stream.push_back({"Params", CosObject::makeDictionary(std::move(params))});
    stream.push_back({"Filter", CosObject::makeName("FlateDecode")});
    const long long streamNumber =
        delta.add(name + ":stream", CosObject::makeStream(std::move(stream), cos::CosStreamData{}), std::move(compressed));

    std::vector<CosObject::Entry> spec{
        {"Type", CosObject::makeName("Filespec")},
        {"F", asciiFileName(file.name)},
        {"UF", AnnotationOps::textString(file.name)},
    };
    if (!file.description.isEmpty()) spec.push_back({"Desc", AnnotationOps::textString(file.description)});
    spec.push_back({"EF", CosObject::makeDictionary({{"F", CosObject::makeReference(streamNumber, 0)},
                                                     {"UF", CosObject::makeReference(streamNumber, 0)}})});
    return cos::CosRef{delta.add(name + ":spec", CosObject::makeDictionary(std::move(spec))), 0};
}

core::Status MutationSinkImpl::composeFiles(cos::ObjectDelta& delta, std::map<long long, cos::CosObject>& pending)
{
    if (!desiredFiles_) return core::Status{};
    delta.reserveNumbersThrough(referenceFloor());

    // The tree, flat: one `/Names` array in the order the sink keeps -- every key's place decided when it was put
    // there, by the bytes it is written as.
    std::vector<cos::CosObject> pairs;
    pairs.reserve(desiredFiles_->size() * 2);
    for (const ListedFile& file : *desiredFiles_) {
        if (file.kind == ListedFile::Kind::Disk) {
            pairs.push_back(file.keyObject);
            pairs.push_back(file.value);
            continue;
        }
        const std::string* flate = compressedFor(QStringLiteral("key:") + file.key, file.created.file.data);
        if (flate == nullptr) return sinkError(core::ErrorCode::Corrupted, "error.attachment.undecodable", -1);
        const cos::CosRef spec = addFileSpecification(delta, "key:" + file.key.toStdString(), file.created.file, *flate);
        pairs.push_back(keyString(file.key));
        pairs.push_back(cos::CosObject::makeReference(spec.number, spec.generation));
    }
    std::optional<cos::CosObject> tree;
    if (!pairs.empty()) {
        const long long number =
            delta.add("names:EmbeddedFiles", cos::CosObject::makeDictionary({{"Names", cos::CosObject::makeArray(std::move(pairs))}}));
        tree = cos::CosObject::makeReference(number, 0);
    }
    const auto withTree = [&tree](const cos::CosObject& names) {
        return tree ? AnnotationOps::withEntry(names, "EmbeddedFiles", *tree) : AnnotationOps::withoutEntry(names, "EmbeddedFiles");
    };

    // The catalog's `/Names`: into the names dictionary's own object when it has one, else into the catalog.
    const cos::CosObject& root = table_.trailer().get("Root");
    if (!root.isReference()) return sinkError(core::ErrorCode::Corrupted, "error.pdf.objectMissing", -1);
    // S7 T2: the catalog and the names dictionary through `pending` -- the page labels and the repair may
    // already have changed them in this compose.
    cos::CosObject catalogDictionary;
    if (const auto held = pending.find(root.reference().number); held != pending.end()) {
        catalogDictionary = held->second;
    } else {
        auto catalog = table_.fetch(root.reference().number);
        if (!catalog || !catalog.value().object.isDictionary())
            return sinkError(core::ErrorCode::NotFound, "error.pdf.objectMissing", root.reference().number);
        catalogDictionary = catalog.value().object;
        catalogDictionary.clearSpansRecursively();
    }
    const cos::CosObject* names = catalogDictionary.find("Names");
    if (names != nullptr && names->isReference()) {
        const long long number = names->reference().number;
        if (const auto held = pending.find(number); held != pending.end() && held->second.isDictionary()) {
            held->second = withTree(held->second);
            return core::Status{};
        }
        auto namesObject = table_.fetch(number);
        if (namesObject && namesObject.value().object.isDictionary() && !namesObject.value().object.isStream()) {
            cos::CosObject current = namesObject.value().object;
            current.clearSpansRecursively();
            pending.insert_or_assign(number, withTree(current));
            return core::Status{};
        }
    }
    const cos::CosObject current = (names != nullptr && names->isDictionary()) ? *names : cos::CosObject::makeDictionary({});
    pending.insert_or_assign(root.reference().number, AnnotationOps::withEntry(catalogDictionary, "Names", withTree(current)));
    return core::Status{};
}

core::Result<std::vector<MutationSinkImpl::ListedFile>> MutationSinkImpl::reconcileFiles(cos::XrefTable& written, bool strict) const
{
    const auto mismatch = [] {
        return core::Error{core::ErrorCode::Corrupted, QLatin1String("error.save.verifyFailed"), QStringLiteral("attachments")};
    };
    std::vector<ListedFile> actual = readFiles(written);
    const std::vector<ListedFile>& expected = desiredFiles();
    if (!desiredFiles_) {
        // A tree this sink did not change: the same pairs, or -- adopting a file it did not compose -- as it is.
        const bool same = actual.size() == expected.size()
                          && std::equal(actual.begin(), actual.end(), expected.begin(),
                                        [](const ListedFile& a, const ListedFile& b) { return a.sameEntry(b); });
        if (!same && strict) return mismatch();
        return actual;
    }
    if (actual.size() != expected.size()) return mismatch();
    for (std::size_t at = 0; at < actual.size(); ++at) {
        const ListedFile& want = expected[at];
        const ListedFile& got = actual[at];
        if (want.kind == ListedFile::Kind::Disk) {
            if (!got.sameEntry(want)) return mismatch();
            continue;
        }
        // An attached file: under its key, a specification whose stream is the bytes compressed at attach.
        const auto cached = compressed_.find(QStringLiteral("key:") + want.key);
        if (got.keyBytes != want.keyBytes || cached == compressed_.end()
            || !specificationHolds(written, &got.value, cached->second.flate))
            return mismatch();
    }
    return actual;
}

core::Result<QByteArray> MutationSinkImpl::attachmentData(const core::AttachmentRef& attachment)
{
    const auto notFound = [&attachment] {
        return core::Error{core::ErrorCode::NotFound, QLatin1String("error.attachment.unknown"),
                           attachment.kind == core::AttachmentRef::Kind::Document ? attachment.key
                                                                                 : attachment.annotation.toString()};
    };
    if (attachment.kind == core::AttachmentRef::Kind::Document) {
        for (const ListedFile& file : desiredFiles()) {
            if (attachment.key.isEmpty() || file.key != attachment.key) continue;
            if (file.kind == ListedFile::Kind::Created) return file.created.file.data;
            return EmbeddedFileReader::dataOf(table_, &file.value);
        }
        return notFound();
    }
    // A FileAttachment: one created and not saved carries its file; one the file lists has its /FS on disk.
    if (attachment.annotation.kind == core::AnnotationId::Kind::Created) {
        if (const core::Annotation* created = createdAnnotation(attachment.annotation.nm)) {
            if (created->attachment && created->attachment->carried) return created->attachment->data;
            return notFound();
        }
    }
    const std::optional<cos::CosObject> dictionary = dictionaryOnDisk(attachment.annotation);
    if (!dictionary) return notFound();
    return EmbeddedFileReader::dataOf(table_, dictionary->find("FS"));
}

core::Result<QByteArray> MutationSinkImpl::soundSamples(const core::AnnotationId& annotation)
{
    const auto noData = [&annotation] {
        return core::Error{core::ErrorCode::NotFound, QLatin1String("error.sound.noData"), annotation.toString()};
    };
    if (annotation.kind == core::AnnotationId::Kind::Created) {
        if (const core::Annotation* created = createdAnnotation(annotation.nm)) {
            if (created->sound && created->sound->carried) return created->sound->samples;
            return noData();
        }
    }
    const std::optional<cos::CosObject> dictionary = dictionaryOnDisk(annotation);
    if (!dictionary) return noData();
    const cos::CosObject* value = dictionary->find("Sound");
    std::optional<cos::IndirectObject> holder;
    if (value != nullptr && value->isReference()) {
        auto fetched = table_.fetch(value->reference().number);
        if (!fetched) return noData();
        holder = std::move(fetched).value();
        value = &holder->object;
    }
    if (value == nullptr || !value->isStream()) return noData();
    // A stream's bytes lie in the buffer the table was loaded over: a stream is never packed in an object stream.
    auto decoded = cos::decodeStream(*value, table_.source());
    if (!decoded)
        return core::Error{core::ErrorCode::Corrupted, QLatin1String("error.sound.undecodable"), QString(decoded.error().messageKey)};
    return QByteArray(reinterpret_cast<const char*>(decoded.value().data()), static_cast<qsizetype>(decoded.value().size()));
}

core::Status MutationSinkImpl::adopt(std::string_view bytes)
{
    auto table = tableFor(bytes);
    if (!table)
        return table.error();
    auto walk = PageOps::walk(table.value());
    if (!walk)
        return walk.error();
    if (walk.value().pages.size() != walk_.pages.size())
        return sinkError(core::ErrorCode::Corrupted, "error.pdf.pageTreeChanged",
                         static_cast<long long>(walk.value().pages.size()));
    // S7 T2: every page this sink lists is where the desired order put it -- a new page anywhere new.
    for (std::size_t at = 0; at < walk_.pages.size(); ++at) {
        const long long want = walk_.pages[at].number;
        const long long got = walk.value().pages[at].number;
        if ((want >= 0 && got != want) || (want < 0 && knownPages_.count(got) != 0))
            return sinkError(core::ErrorCode::Corrupted, "error.pdf.pageTreeChanged", got);
    }

    // The annotations: every listing this sink changed must read back as it composed it, and each
    // entry keeps the name the model gives it -- a created annotation is now the object the save put it at.
    auto reconciled = reconcile(table.value(), walk.value(), false);
    if (!reconciled)
        return reconciled.error();
    auto files = reconcileFiles(table.value(), false);   // T11: the tree, as it composed it
    if (!files)
        return files.error();
    // S7 T11: the outline, as it composed it -- each created item now the object the save put it at.
    if (core::Status outline = reconcileOutline(table.value()); !outline) return outline;
    if (core::Status destinations = reconcileDestinations(table.value()); !destinations) return destinations;   // S7 T12
    if (core::Status layers = reconcileLayers(table.value()); !layers) return layers;   // S7 T17
    if (core::Status tags = reconcileStructure(table.value()); !tags) return tags;      // S7 T18
    if (core::Status values = reconcileFields(table.value()); !values) return values;    // S9 T5

    auto unmerged = withoutMerges();   // S8 guide I-04: from the file before and the state this save composed, both still here
    if (!unmerged) return unmerged.error();

    bytes_ = bytes;
    table_ = std::move(table).value();
    diskWatermarks_.clear();   // S7 T15: read from the file the new table is
    // S7 T6 (D7-29): what a rewrite dropped stays readable through the new table, and no written object of the old
    // revision is reused, so the references read from them go.
    if (!retired_.empty()) table_.setRetired(retired_.front()->table.get());
    writtenReferences_.clear();
    // S8 guide I-04: read from here on as if no merge had been written -- each that differs from what the file now holds, what
    // a rewrite dropped among them -- so every step composes from what was on which layer, and the merges in force go over
    // it last, as before any save.
    {
        const auto same = [](const cos::CosObject& a, const cos::CosObject& b) {
            if (a.isStream() != b.isStream()) return false;
            return a.isStream() ? AnnotationOps::withoutEntry(cos::CosObject::makeDictionary(a.entries()), "Length")
                                      == AnnotationOps::withoutEntry(cos::CosObject::makeDictionary(b.entries()), "Length")
                                : a == b;
        };
        for (auto it = unmerged.value().begin(); it != unmerged.value().end();) {
            auto held = table_.fetchWritten(it->first);
            it = !held || same(it->second, withoutSpans(std::move(held.value().object))) ? unmerged.value().erase(it) : std::next(it);
        }
        table_.readAs(std::move(unmerged).value());
    }
    // S7 T9: each page's boxes, wrapper and thumbnail follow it to the number the save gave it; an image the save
    // WROTE is the file's now, so nothing writes it again; and what an undo would put back for a page the save first
    // wrote -- "as the page it is drawn from has it" -- is said as what that was: none, for a page drawn from one
    // carrying no thumbnail (a page whose source carried one keeps the new one on such an undo -- a bound, D7-32).
    {
        std::map<long long, long long> numbers;
        for (std::size_t at = 0; at < walk_.pages.size(); ++at) {
            const long long was = walk_.pages[at].number;
            if (was < 0) numbers.emplace(was, walk.value().pages[at].number);
            if (const auto thumb = thumbs_.find(was); thumb != thumbs_.end() && thumb->second.image) thumbs_.erase(thumb);
        }
        for (auto& [key, entries] : thumbStash_) {
            for (auto& [number, state] : entries) {
                if (!state.keep || (number >= 0 && replaced_.count(number) == 0)) continue;
                bool carries = false;
                const auto made = newPages_.find(number);
                std::optional<GraphPage> drawnFrom;
                if (made != newPages_.end()) drawnFrom = made->second.graph;
                else if (const auto replacing = replaced_.find(number); replacing != replaced_.end()) drawnFrom = replacing->second;
                if (drawnFrom) {
                    if (const auto graph = graphs_.find(drawnFrom->key); graph != graphs_.end()) {
                        auto fetched = graph->second.table.fetch(drawnFrom->local);
                        carries = fetched && fetched.value().object.has("Thumb");
                    }
                } else if (made != newPages_.end()) {
                    auto fetched = table_.fetch(made->second.source);
                    carries = fetched && fetched.value().object.has("Thumb");
                }
                if (!carries) state = ThumbState{};
            }
        }
        renumberPageEdits(numbers);
        // S7 T11: a bookmark's target on a page the save first numbered names that number now.
        if (outline_) {
            eachHeld(*outline_, [&numbers](HeldItem& h) {
                if (!h.target.page || *h.target.page >= 0) return;
                if (const auto given = numbers.find(*h.target.page); given != numbers.end()) h.target.page = given->second;
            });
        }
        // S7 T12: and a link's, held or parked.
        for (auto* held : {&linkTargets_, &parkedLinks_}) {
            for (auto& [id, target] : *held) {
                if (!target.page || *target.page >= 0) continue;
                if (const auto given = numbers.find(*target.page); given != numbers.end()) target.page = given->second;
            }
        }
        // S7 T12: and a named destination's.
        if (destinations_) {
            for (HeldDestination& h : *destinations_) {
                if (!h.page || *h.page >= 0) continue;
                if (const auto given = numbers.find(*h.page); given != numbers.end()) h.page = given->second;
            }
        }
    }
    // S7 T2: the new pages are now objects the file holds; what the repair wrote joins the ledger -- an older
    // value it holds stays, being the one before RawPage changed anything -- and a value back as it was
    // leaves it; and the scan and the shape, read from the old revision, go.
    for (std::size_t at = 0; at < walk_.pages.size(); ++at) {
        const long long was = walk_.pages[at].number;
        const long long now = walk.value().pages[at].number;
        if (was < 0) {
            if (const auto made = newPages_.find(was); made != newPages_.end() && made->second.graph)
                graphOfPage_.insert_or_assign(now, made->second.graph->key);
            newPages_.erase(was);
        }
        if (const auto replacing = replaced_.find(now); replacing != replaced_.end())
            graphOfPage_.insert_or_assign(now, replacing->second.key);
        // S7 T5: a page that arrived from elsewhere is drawn as it arrived, under the number the save gave it; a
        // replaced or restored one is what the file now holds.
        if (const auto drawn = drawnAs_.find(was); was < 0 && drawn != drawnAs_.end()) {
            core::Page facts = drawn->second;
            drawnAs_.erase(drawn);
            drawnAs_.insert_or_assign(now, std::move(facts));
        }
        replaced_.erase(now);
        restored_.erase(now);
    }
    for (auto& [key, graph] : graphs_) {
        for (const auto& [object, number] : graph.composedAt) graph.onDisk.insert_or_assign(object, number);
        graph.composedAt.clear();
        graph.unit = UnitObjects{};
        graph.mapping.clear();
    }
    graphMaps_.clear();
    for (auto& [number, keys] : composedLedger_) {
        for (auto& [key, value] : keys) ledger_[number].emplace(key, std::move(value));
    }
    composedLedger_.clear();
    for (auto it = ledger_.begin(); it != ledger_.end();) {
        auto now = table_.fetch(it->first);
        cos::CosObject current = now ? now.value().object : cos::CosObject::makeNull();
        current.clearSpansRecursively();
        for (auto key = it->second.begin(); key != it->second.end();) {
            const cos::CosObject* value = key->first.empty() ? &current : current.find(key->first);
            const bool back = key->second ? (value != nullptr && *value == *key->second) : value == nullptr;
            key = back ? it->second.erase(key) : std::next(key);
        }
        it = it->second.empty() ? ledger_.erase(it) : std::next(it);
    }
    for (const auto& [nm, reference] : reconciled.value().created) copies_.erase(nm);
    walk_ = std::move(walk).value();
    diskWalk_ = walk_;
    for (const PageEntry& page : walk_.pages) knownPages_.insert(page.number);
    if (!labels_.empty()) labels_ = PageOps::readLabels(table_, pageCount());
    scan_.reset();
    shape_.reset();
    composeNumbers_.clear();
    disk_ = std::move(reconciled.value().listings);
    if (!table_.readAs().empty()) {   // S8 guide I-04: a comment written inline is its value, so its layer is the one it was on
        std::vector<PageListing> read = readListings(table_, walk_);
        for (std::size_t page = 0; page < disk_.size() && page < read.size(); ++page) {
            for (std::size_t at = 0; at < disk_[page].entries.size() && at < read[page].entries.size(); ++at) {
                if (disk_[page].entries[at].kind == ListedEntry::Kind::Value) disk_[page].entries[at].value = std::move(read[page].entries[at].value);
            }
        }
    }
    countArrayUsers(disk_, arrayUsers_);
    for (auto& [nm, reference] : reconciled.value().created) createdOnDisk_.insert_or_assign(nm, reference);
    desiredListings_.clear();
    created_.clear();
    // S8 guide I-09: an edit is the file's now ONLY where the save wrote it -- where a page lists the annotation. One deleted,
    // or on a deleted page, is in no listing, so its edit is in no update: kept, for the undo that lists it again.
    std::set<core::AnnotationId> listed;
    if (!edits_.empty() || !linkTargets_.empty()) {
        for (const PageListing& page : disk_) {
            for (const ListedEntry& entry : page.entries) {
                if (entry.id) listed.insert(*entry.id);
            }
        }
    }
    std::erase_if(edits_, [&listed](const auto& edit) { return listed.count(edit.first) != 0; });
    // S7 T12: every target is now the file's -- but one on a page that is gone, which the save could not write, is kept
    // for the undo that brings the page back; and one kept so whose page is back was written by this save.
    for (auto it = parkedLinks_.begin(); it != parkedLinks_.end();)
        it = it->second.page && pagePresent(*it->second.page) ? parkedLinks_.erase(it) : std::next(it);
    for (auto& [id, target] : linkTargets_) {
        if (listed.count(id) != 0 && target.page && !pagePresent(*target.page)) parkedLinks_.insert_or_assign(id, std::move(target));
    }
    std::erase_if(linkTargets_, [&listed](const auto& target) { return listed.count(target.first) != 0; });   // I-09, for a link
    referenceFloor_.reset();
    // S7 T4: the next revision's numbers start above what this save wrote, and nothing composed against the
    // old one is written again.
    book_.reset();
    protection_.reset();
    createdUnits_.clear();
    editUnits_.clear();
    listingUnits_.clear();
    sharedUnits_.clear();
    block_ = AnnotationBlock{};
    diskFiles_ = std::move(files).value();
    desiredFiles_.reset();
    // S7 T11: a created item keeps the number the save gave it; a target on a page the save first numbered follows it; and
    // what was read of the old revision goes.
    for (const auto& [key, number] : outlineComposed_) outlineOnDisk_.insert_or_assign(key, number);
    // S7 T17: a created group keeps the number the save gave it, and the tree saved is the disk's as the model knows it.
    for (const auto& [key, number] : layersComposed_) layersOnDisk_.insert_or_assign(key, number);
    layersComposed_.clear();
    layerBaseline_ = layers_;
    layerReferences_.reset();
    // S7 T18: the tree saved is the disk's as the model knows it -- a removed page's content, which the save stripped,
    // is gone from the model too (`TagTree::applyPageMap`), and pages are never compared.
    if (structure_) structureBaseline_ = structure_;
    else structureBaseline_.reset();
    // S8 T5: the save wrote the metadata the model held, and dated it -- the disk is it now.
    metadata_.reset();
    // S9 T5: and the fields' values -- each display written is the file's now, a field put back to the file's own is the
    // file's own again; the builds go with the book that numbered their objects.
    for (const auto& [id, field] : fieldValues_) {
        if (field.display) diskDisplay_.insert_or_assign(id, *field.display);
        else diskDisplay_.erase(id);
    }
    fieldValues_.clear();
    clearOnOpen_.reset();   // S9 T9: what was asked for is the disk's now
    diskForms_.reset();
    fieldBuilds_.clear();
    composedFields_.clear();
    diskMetadata_.reset();
    modified_.reset();
    composedMetadata_ = MetadataOps::Expected{};
    outlineComposed_.clear();
    outlineRootComposed_.reset();
    diskOutline_.reset();
    // S7 T12: the table the save wrote is the disk's now, so what the sink holds is dropped -- UNLESS an entry was left
    // out because its page is gone: the save's flat tree no longer has it, and nothing on disk would give it back to an
    // undo of the delete. Then the table is kept, each entry the save wrote taken as the file now writes it.
    diskDestinations_.reset();
    if (destinations_) {
        const std::set<long long> gone = gonePages();
        const bool parked = std::any_of(destinations_->begin(), destinations_->end(), [&gone](const HeldDestination& h) {
            return h.page && gone.count(*h.page) != 0;
        });
        if (!parked) {
            destinations_.reset();
        } else {
            const DestinationReader::Reading& written = diskDestinations();
            for (HeldDestination& h : *destinations_) {
                if (h.page && gone.count(*h.page) != 0) continue;
                for (const DestinationReader::Entry& entry : written.entries) {
                    if (entry.form != h.form || entry.key != h.key) continue;
                    h.keyObject = entry.keyObject;
                    h.value = entry.value;
                    break;
                }
            }
        }
    }
    named_.reset();
    looseItems_.clear();
    compressed_.clear();   // every carried file is now the file's: its bytes are read from the stream
    for (auto it = desired_.begin(); it != desired_.end();) {
        if (it->second == walk_.pages[static_cast<std::size_t>(it->first)].effectiveRotate())
            it = desired_.erase(it);
        else
            ++it;
    }
    // S7 T14: a page whose decorations and wrappers are now EXACTLY what the written file lists is no longer held -- it is
    // read again from its contents when a command asks (`decorationsOf`, `wrapsOf`), each layer with the streams it lists --
    // so a compose after the save does not compare every decorated page with the file. Measured at T14 on pages-900.pdf
    // with a saved header on every page: 10.9 ms a command before this, the pages compared at every compose.
    for (int index = 0; index < pageCount(); ++index) {
        const long long number = walk_.pages[static_cast<std::size_t>(index)].number;
        const auto decorated = decorations_.find(number);
        const auto wrapped = wraps_.find(number);
        if (decorated == decorations_.end() && wrapped == wraps_.end()) continue;
        const std::optional<cos::CosObject> base = baseDictionary(index);
        if (!base) continue;
        const PageOps::ContentLayers read = PageOps::contentLayers(table_, base->get("Contents"));
        bool same = true;
        if (decorated != decorations_.end()) {
            std::vector<QString> want;
            std::vector<QString> have;
            for (const DecorationLayer& layer : decorated->second) want.push_back((layer.behind ? QStringLiteral("b:") : QStringLiteral("f:")) + layer.id);
            for (const auto& d : read.behind) have.push_back(QStringLiteral("b:") + d.id);
            for (const auto& d : read.front) have.push_back(QStringLiteral("f:") + d.id);
            same = want == have;
        }
        if (same && wrapped != wraps_.end()) {
            std::vector<QString> want;
            for (auto layer = wrapped->second.rbegin(); layer != wrapped->second.rend(); ++layer) want.push_back(layer->id);
            std::vector<QString> have;
            for (const PageOps::ContentLayers::Layer& layer : read.layers) have.push_back(layer.id);
            same = want == have;
        }
        if (!same) continue;
        if (decorated != decorations_.end()) decorations_.erase(decorated);
        if (wrapped != wraps_.end()) wraps_.erase(wrapped);
    }
    return core::Status{};
}

// ==========================================================================================
// What a rewrite dropped (Stage 7 T6, D7-29) -- `adoptRewrite`'s note in the header
// ==========================================================================================

namespace {

// Every reference in `value` but a stream's `/Length`, which the writer replaces with a direct one -- the walk
// `pdf/cos/FullWriter` makes, so what it dropped and what this brings back are counted the same way.
void referencesOf(const cos::CosObject& value, std::vector<long long>& out)
{
    switch (value.type()) {
    case cos::CosType::Reference:
        out.push_back(value.reference().number);
        return;
    case cos::CosType::Array:
        for (const cos::CosObject& item : value.items()) referencesOf(item, out);
        return;
    case cos::CosType::Dictionary:
    case cos::CosType::Stream:
        for (const cos::CosObject::Entry& entry : value.entries()) {
            if (value.isStream() && entry.key == "Length") continue;
            referencesOf(entry.value, out);
        }
        return;
    default:
        return;
    }
}

} // namespace

core::Status MutationSinkImpl::adoptRewrite(std::string_view bytes, std::string before)
{
    auto retired = std::make_unique<Retired>();
    retired->bytes = std::move(before);
    // A file this sink composed: it opens through its own structures, a repaired original's complete section included.
    auto opened = cos::openWithRepair(retired->bytes);
    if (!opened) return opened.error();
    retired->table = std::make_unique<cos::XrefTable>(std::move(opened.value().table));
    if (!retired_.empty()) retired->table->setRetired(retired_.front()->table.get());
    retired->floor = std::max(retired->table->largestObjectNumber(), cos::IncrementalWriter::largestReference(*retired->table));
    retired_.insert(retired_.begin(), std::move(retired));
    if (core::Status adopted = adopt(bytes); !adopted) {
        retired_.erase(retired_.begin());   // `adopt` moved nothing, `table_` still reads what it read
        return adopted;
    }
    return core::Status{};
}

std::optional<long long> MutationSinkImpl::retiredGeneration(long long number) const
{
    for (const auto& retired : retired_) {
        const cos::XrefEntry* entry = retired->table->find(number);
        if (entry != nullptr && entry->type != cos::XrefEntryType::Free)
            return entry->type == cos::XrefEntryType::InFile ? entry->field3 : 0;
    }
    return std::nullopt;
}

std::optional<long long> MutationSinkImpl::generationHeld(long long number) const
{
    const cos::XrefEntry* entry = table_.find(number);
    if (entry != nullptr && entry->type != cos::XrefEntryType::Free) return generationOf(table_, number);
    return retiredGeneration(number);
}

cos::CosObject MutationSinkImpl::referenceTo(long long number) const
{
    return cos::CosObject::makeReference(number, generationHeld(number).value_or(0));   // a new object's is 0
}

void MutationSinkImpl::revive(cos::ObjectDelta& delta)
{
    revivedLast_ = 0;
    if (retired_.empty()) return;
    // What the update names: each change's references -- an object written in an earlier compose of this revision
    // read back from its bytes once, by digest.
    std::vector<long long> pending;
    for (const cos::ObjectChange& change : delta.changes()) {
        if (!change.written) {
            referencesOf(change.object, pending);
            continue;
        }
        auto known = writtenReferences_.find(change.written->digest);
        if (known == writtenReferences_.end()) {
            std::vector<long long> found;
            cos::Parser parser{std::string_view(change.written->bytes)};
            if (auto parsed = parser.parseIndirectObject()) referencesOf(parsed.value().object, found);
            known = writtenReferences_.emplace(change.written->digest, std::move(found)).first;
        }
        pending.insert(pending.end(), known->second.begin(), known->second.end());
    }
    // Each dropped object named, written back as the file before the rewrite held it -- and what it names in turn.
    std::set<long long> seen;
    while (!pending.empty()) {
        const long long number = pending.back();
        pending.pop_back();
        if (number <= 0 || !seen.insert(number).second || delta.touches(number) || delta.isNew(number)) continue;
        const cos::XrefEntry* entry = table_.find(number);
        if (entry != nullptr && entry->type != cos::XrefEntryType::Free) continue;   // the file holds it
        if (!retiredGeneration(number)) continue;   // named nothing before the rewrite either: null, as it was
        auto fetched = table_.fetch(number);        // through the retired chain
        if (!fetched) continue;
        cos::CosObject value = std::move(fetched.value().object);
        std::optional<std::string> data;
        if (value.isStream()) data = std::string(value.rawStreamData(table_.sourceOf(number)));
        value.clearSpansRecursively();
        value = onSurvivors(std::move(value));   // S8 guide I-02: dropped before the merge, back after it
        referencesOf(value, pending);
        delta.replace(number, std::move(value), std::move(data));
        ++revivedLast_;
    }
}

// ==========================================================================================
// Pages (Stage 7 T2) -- the header's rule over the page order
// ==========================================================================================

namespace {

core::Error pagesError(const char* key, long long detail = -1)
{
    return core::Error{core::ErrorCode::InvalidArgument, QLatin1String(key),
                       detail < 0 ? QString() : QString::number(static_cast<qlonglong>(detail))};
}

// The four inheritable keys `node` passes down when it is reached through its `/Parent` chain on disk -- for a
// page the tree no longer lists, whose old parent is known only by that chain. Bounded, visited.
std::map<std::string, cos::CosObject> inheritedThrough(cos::XrefTable& table, const cos::CosObject& parent)
{
    std::vector<std::map<std::string, cos::CosObject>> chain;
    std::set<long long> visited;
    cos::CosObject at = parent;
    while (at.isReference() && visited.insert(at.reference().number).second && chain.size() < 256) {
        auto node = table.fetch(at.reference().number);
        if (!node || !node.value().object.isDictionary()) break;
        std::map<std::string, cos::CosObject> own;
        for (const char* key : PageOps::kInheritable) {
            if (const cos::CosObject* value = node.value().object.find(key)) {
                cos::CosObject held = *value;
                held.clearSpansRecursively();
                own[key] = std::move(held);
            }
        }
        chain.push_back(std::move(own));
        at = node.value().object.get("Parent");
    }
    std::map<std::string, cos::CosObject> out;
    for (auto level = chain.rbegin(); level != chain.rend(); ++level) {
        for (auto& [key, value] : *level) out[key] = value;
    }
    return out;
}

// `/Rotate` as a page under a parent passing `inherited` must have to display at `degrees` -- PageOps'
// `rotatedPage` rule over a dictionary in hand: set only where it differs from what the page inherits.
cos::CosObject withRotation(const cos::CosObject& page, int inherited, int degrees)
{
    const cos::CosObject* own = page.find("Rotate");
    const int effective = (own != nullptr && own->isNumber()) ? PageOps::normalizeRotate(*own) : inherited;
    if (effective == degrees) return page;
    cos::CosObject out = AnnotationOps::withoutEntry(page, "Rotate");
    if (degrees != inherited) out = AnnotationOps::withEntry(out, "Rotate", cos::CosObject::makeInteger(degrees));
    return out;
}

} // namespace

core::Status MutationSinkImpl::mayRestructure() const
{
    if (!diskWalk_.notes.empty())
        return core::Error{core::ErrorCode::Unsupported, QLatin1String("error.pdf.pageTreeDamaged"),
                           QString::number(static_cast<qlonglong>(diskWalk_.notes.front().objectNumber))};
    return core::Status{};
}

std::map<long long, int> MutationSinkImpl::indexOfPages() const
{
    std::map<long long, int> out;
    for (std::size_t at = 0; at < walk_.pages.size(); ++at) {
        if (walk_.pages[at].number >= 0) out.emplace(walk_.pages[at].number, static_cast<int>(at));
    }
    return out;
}

const ReferenceRepair::Scan& MutationSinkImpl::referenceScan()
{
    if (!scan_) {
        const ReferenceRepair::View view(table_, ledger_);
        scan_ = ReferenceRepair::scan(view, std::vector<long long>(knownPages_.begin(), knownPages_.end()));
    }
    return *scan_;
}

std::set<long long> MutationSinkImpl::gonePages() const
{
    std::set<long long> gone = knownPages_;
    for (const PageEntry& page : walk_.pages) gone.erase(page.number);
    return gone;
}

long long MutationSinkImpl::objectOf(int pageIndex) const
{
    const long long number = walk_.pages[static_cast<std::size_t>(pageIndex)].number;
    if (number >= 0) return number;
    const auto found = composeNumbers_.find(number);
    return found == composeNumbers_.end() ? number : found->second;
}

bool MutationSinkImpl::isNewPage(int pageIndex) const
{
    return pageIndex >= 0 && pageIndex < pageCount() && walk_.pages[static_cast<std::size_t>(pageIndex)].number < 0;
}

std::vector<int> MutationSinkImpl::desiredDiskIndices() const
{
    std::map<long long, int> onDisk;
    for (std::size_t i = 0; i < diskWalk_.pages.size(); ++i)
        onDisk.emplace(diskWalk_.pages[i].number, static_cast<int>(i));
    std::vector<int> indices;
    indices.reserve(walk_.pages.size());
    for (const PageEntry& page : walk_.pages) {
        long long number = page.number;
        if (number < 0) {
            const auto copy = newPages_.find(number);
            number = copy != newPages_.end() ? copy->second.source : 0;
        }
        const auto found = onDisk.find(number);
        indices.push_back(found != onDisk.end() ? found->second : -1);
    }
    return indices;
}

std::vector<long long> MutationSinkImpl::desiredPageObjects() const
{
    std::vector<long long> objects;
    objects.reserve(walk_.pages.size());
    for (const PageEntry& page : walk_.pages) {
        long long number = page.number;
        if (number < 0) {
            const auto copy = newPages_.find(number);
            number = copy != newPages_.end() ? copy->second.source : 0;
        }
        objects.push_back(number);
    }
    return objects;
}

QString MutationSinkImpl::pageLabel(int pageIndex) const
{
    if (labels_.empty() || pageIndex < 0 || pageIndex >= static_cast<int>(labels_.size())) return {};
    return PageOps::formatLabel(labels_[static_cast<std::size_t>(pageIndex)]);
}

std::vector<MutationSinkImpl::PageSlot> MutationSinkImpl::takeSlots(const core::PageMap& map) const
{
    std::vector<PageSlot> out;
    for (const int old : map.removed()) {
        PageSlot slot;
        slot.entry = walk_.pages[static_cast<std::size_t>(old)];
        slot.disk = disk_[static_cast<std::size_t>(old)];
        if (const auto found = desired_.find(old); found != desired_.end()) slot.rotation = found->second;
        if (const auto found = desiredListings_.find(old); found != desiredListings_.end()) {
            slot.listing = found->second;
            for (const ListedEntry& entry : found->second) {
                if (entry.kind != ListedEntry::Kind::Created) continue;
                if (const auto made = created_.find(entry.nm); made != created_.end()) slot.created.emplace(made->first, made->second);
            }
        }
        if (!labels_.empty()) slot.label = labels_[static_cast<std::size_t>(old)];
        out.push_back(std::move(slot));
    }
    return out;
}

void MutationSinkImpl::applyOrder(const core::PageMap& map, std::vector<PageSlot> inserted)
{
    std::vector<PageEntry> pages;
    std::vector<PageListing> disk;
    std::vector<PageLabelRange> labels;
    std::map<int, int> rotations;
    std::map<int, std::vector<ListedEntry>> listings;
    std::size_t next = 0;
    for (int now = 0; now < map.newCount(); ++now) {
        const int old = map.oldIndexOf(now);
        if (old != core::PageMap::kNone) {
            pages.push_back(walk_.pages[static_cast<std::size_t>(old)]);
            disk.push_back(std::move(disk_[static_cast<std::size_t>(old)]));
            if (!labels_.empty()) labels.push_back(labels_[static_cast<std::size_t>(old)]);
            if (const auto found = desired_.find(old); found != desired_.end()) rotations.emplace(now, found->second);
            if (auto found = desiredListings_.find(old); found != desiredListings_.end())
                listings.emplace(now, std::move(found->second));
            continue;
        }
        PageSlot& slot = inserted[next++];
        pages.push_back(slot.entry);
        disk.push_back(std::move(slot.disk));
        if (!labels_.empty()) labels.push_back(slot.label.value_or(PageLabelRange{}));
        if (slot.rotation) rotations.emplace(now, *slot.rotation);
        if (slot.listing) listings.emplace(now, std::move(*slot.listing));
        for (auto& [nm, annotation] : slot.created) created_.insert_or_assign(nm, std::move(annotation));
    }
    walk_.pages = std::move(pages);
    disk_ = std::move(disk);
    if (!labels_.empty()) labels_ = std::move(labels);
    desired_ = std::move(rotations);
    desiredListings_ = std::move(listings);
}

core::Result<core::PageCommandReport> MutationSinkImpl::reorderPages(const core::PageMap& map)
{
    if (map.oldCount() != pageCount() || !map.isPermutation())
        return pagesError("error.pdf.pageOutOfRange", map.oldCount());
    if (core::Status ok = mayRestructure(); !ok) return ok.error();
    core::PageCommandReport report = ReferenceRepair::report(referenceScan(), {}, indexOfPages(), true);
    applyOrder(map, {});
    return report;
}

core::Result<core::PageCommandReport> MutationSinkImpl::removePages(const std::vector<int>& pages, const QString& key)
{
    ++annotationEpoch_;   // S7 T4: what the annotations compose to may change (`composeAnnotations`)
    const std::optional<core::PageMap> map = core::PageMap::removal(pageCount(), pages);
    if (!map) return pagesError("error.pdf.pageOutOfRange", static_cast<long long>(pages.size()));
    if (map->newCount() == 0) return pagesError("error.edit.noPagesLeft");
    if (key.isEmpty() || stash_.count(key) != 0) return pagesError("error.command.malformed");
    if (core::Status ok = mayRestructure(); !ok) return ok.error();

    std::set<long long> gone;
    for (const int page : pages) {
        const long long number = walk_.pages[static_cast<std::size_t>(page)].number;
        if (number >= 0) gone.insert(number);
    }
    core::PageCommandReport report = ReferenceRepair::report(referenceScan(), gone, indexOfPages(), true);
    stash_.emplace(key, takeSlots(*map));
    applyOrder(*map, {});
    return report;
}

core::Status MutationSinkImpl::restorePages(const std::vector<int>& pages, const QString& key)
{
    ++annotationEpoch_;   // S7 T4: what the annotations compose to may change (`composeAnnotations`)
    const auto found = stash_.find(key);
    if (found == stash_.end() || found->second.size() != pages.size())
        return pagesError("error.command.malformed", static_cast<long long>(pages.size()));
    const std::optional<core::PageMap> removal = core::PageMap::removal(pageCount() + static_cast<int>(pages.size()), pages);
    if (!removal) return pagesError("error.pdf.pageOutOfRange", static_cast<long long>(pages.size()));
    std::vector<PageSlot> taken = std::move(found->second);
    stash_.erase(found);
    applyOrder(removal->inverse(), std::move(taken));
    return core::Status{};
}

core::Result<core::DuplicatedPages> MutationSinkImpl::duplicatePages(const std::vector<int>& pages, const QString& key,
                                                                     const std::vector<std::vector<core::AnnotationCopy>>& copies)
{
    ++annotationEpoch_;   // S7 T4: what the annotations compose to may change (`composeAnnotations`)
    const std::optional<core::PageMap> map = core::PageMap::duplication(pageCount(), pages);
    if (!map || copies.size() != pages.size()) return pagesError("error.pdf.pageOutOfRange", static_cast<long long>(pages.size()));
    if (key.isEmpty()) return pagesError("error.command.malformed");
    if (core::Status ok = mayRestructure(); !ok) return ok.error();

    core::DuplicatedPages out;
    out.report = ReferenceRepair::report(referenceScan(), {}, indexOfPages(), true);

    // A duplicate undone keeps its pages under its key: a redo puts back THOSE (see the interface).
    std::vector<PageSlot> taken;
    if (const auto kept = stash_.find(key); kept != stash_.end()) {
        if (kept->second.size() != pages.size()) return pagesError("error.command.malformed");
        taken = std::move(kept->second);
        stash_.erase(kept);
    } else {
        for (std::size_t at = 0; at < pages.size(); ++at) {
            const int page = pages[at];
            const PageEntry& source = walk_.pages[static_cast<std::size_t>(page)];
            PageSlot slot;
            slot.entry = source;
            slot.entry.number = nextNewPage_--;
            const auto origin = newPages_.find(source.number);
            NewPage drawsFrom{source.number, std::nullopt, false};
            if (origin != newPages_.end()) {
                drawsFrom = origin->second;
                drawsFrom.duplicate = drawsFrom.duplicate || drawsFrom.graph.has_value();
            } else if (const auto replacing = replaced_.find(source.number); replacing != replaced_.end()) {
                drawsFrom = NewPage{0, replacing->second, true};   // S7 T5: what the replaced page draws now
            }
            newPages_.emplace(slot.entry.number, std::move(drawsFrom));
            if (const auto drawn = drawnAs_.find(source.number); drawn != drawnAs_.end())
                drawnAs_.insert_or_assign(slot.entry.number, drawn->second);
            // S7 T9: a copy of the page as it is now -- its boxes, its resize's wrapper and its thumbnail with it.
            if (const auto boxes = boxes_.find(source.number); boxes != boxes_.end()) boxes_.insert_or_assign(slot.entry.number, boxes->second);
            if (const auto wraps = wraps_.find(source.number); wraps != wraps_.end()) wraps_.insert_or_assign(slot.entry.number, wraps->second);
            // S7 T14: and its decorations.
            if (const auto decs = decorations_.find(source.number); decs != decorations_.end())
                decorations_.insert_or_assign(slot.entry.number, decs->second);
            if (const auto thumb = thumbs_.find(source.number); thumb != thumbs_.end()) thumbs_.insert_or_assign(slot.entry.number, thumb->second);
            if (const auto turned = desired_.find(page); turned != desired_.end()) slot.rotation = turned->second;
            if (!labels_.empty()) {
                slot.label = labels_[static_cast<std::size_t>(page)];
                ++slot.label->value;   // the next label of the range it lands in (guide A-21)
            }

            // Its annotations, each a copy written from its source's dictionary as it is now.
            std::vector<ListedEntry> listing;
            const std::vector<ListedEntry>& sourceListing = desiredListing(page);
            for (const core::AnnotationCopy& copy : copies[at]) {
                const bool listedThere = std::any_of(sourceListing.begin(), sourceListing.end(), [&](const ListedEntry& e) {
                    return e.id && *e.id == copy.source;
                });
                if (!listedThere || copy.copy.id.kind != core::AnnotationId::Kind::Created || copy.copy.id.nm.isEmpty())
                    return sinkError(core::ErrorCode::NotFound, "error.pdf.annotationUnknown", page);
                const QString& nm = copy.copy.id.nm;
                if (copy.source.kind == core::AnnotationId::Kind::Created && created_.count(copy.source.nm) != 0) {
                    slot.created.emplace(nm, copy.copy);   // a copy of one not yet written is drawn as it is
                } else if (copy.source.kind == core::AnnotationId::Kind::Created && copies_.count(copy.source.nm) != 0) {
                    CopySource chained = copies_.at(copy.source.nm);
                    chained.model = copy.copy;
                    copies_.insert_or_assign(nm, std::move(chained));
                } else {
                    std::optional<cos::CosObject> dictionary;
                    if (copy.source.kind == core::AnnotationId::Kind::Created) {
                        if (const auto saved = createdOnDisk_.find(copy.source.nm); saved != createdOnDisk_.end()) {
                            if (auto fetched = table_.fetch(saved->second.number); fetched && fetched.value().object.isDictionary()) {
                                dictionary = fetched.value().object;
                                dictionary->clearSpansRecursively();
                            }
                        }
                    } else {
                        dictionary = dictionaryOnDisk(copy.source);
                    }
                    if (!dictionary) return sinkError(core::ErrorCode::NotFound, "error.pdf.annotationUnknown", page);
                    CopySource made{std::move(*dictionary), std::nullopt, copy.copy, QString(), std::nullopt};
                    if (const auto edit = edits_.find(copy.source); edit != edits_.end()) made.edit = edit->second;
                    copies_.insert_or_assign(nm, std::move(made));
                }
                ListedEntry entry;
                entry.kind = ListedEntry::Kind::Created;
                entry.nm = nm;
                entry.id = copy.copy.id;
                listing.push_back(std::move(entry));
            }
            if (!listing.empty()) slot.listing = std::move(listing);
            taken.push_back(std::move(slot));
        }
    }
    for (const PageSlot& slot : taken) {
        if (!labels_.empty()) out.labels.push_back(PageOps::formatLabel(slot.label.value_or(PageLabelRange{})));
        else out.labels.emplace_back();
    }
    applyOrder(*map, std::move(taken));
    return out;
}

core::Status MutationSinkImpl::composePageOrder(cos::ObjectDelta&, std::map<long long, cos::CosObject>& pending,
                                                std::set<int>& handled)
{
    if (!shape_) {
        auto read = PageOps::shape(table_);
        if (!read) return read.error();
        shape_ = std::move(read).value();
    }
    const PageTreeShape& shape = *shape_;

    // Every new page has its number for this compose already (`numberNewPages`, S7 T5).
    std::vector<long long> order;
    std::set<long long> fresh;
    order.reserve(walk_.pages.size());
    for (const PageEntry& page : walk_.pages) {
        long long number = page.number;
        if (number < 0) number = composeNumbers_.at(number);
        if (shape.parentOf.count(number) == 0) fresh.insert(number);   // new, or back after a save removed it
        order.push_back(number);
    }
    const ComposedTree tree = PageOps::composeTree(shape, order, fresh);
    const std::vector<std::map<std::string, cos::CosObject>> passed = PageOps::inheritedValues(table_, shape);
    std::map<long long, int> nodeIndex;
    for (std::size_t at = 0; at < shape.nodes.size(); ++at) nodeIndex.emplace(shape.nodes[at].number, static_cast<int>(at));

    // The nodes whose /Kids or /Count changed.
    std::set<long long> nodes;
    for (const auto& [number, kids] : tree.kids) nodes.insert(number);
    for (const auto& [number, count] : tree.counts) nodes.insert(number);
    for (const long long number : nodes) {
        auto base = pending.find(number);
        if (base == pending.end()) {
            auto current = currentPage(table_, number);
            if (!current) return current.error();
            base = pending.emplace(number, std::move(current).value()).first;
        }
        if (const auto kids = tree.kids.find(number); kids != tree.kids.end()) {
            std::vector<cos::CosObject> listed;   // S8 guide I-10: the tree speaks of numbers; each is named at its generation
            listed.reserve(kids->second.size());
            for (const cos::CosObject& kid : kids->second) listed.push_back(referenceTo(kid.reference().number));
            base->second = AnnotationOps::withEntry(base->second, "Kids", cos::CosObject::makeArray(std::move(listed)));
        }
        if (const auto count = tree.counts.find(number); count != tree.counts.end())
            base->second = AnnotationOps::withEntry(base->second, "Count", cos::CosObject::makeInteger(count->second));
    }

    // Each page whose node changed, and each new page: its /Parent, what it would stop inheriting made its
    // own, and its rotation as the desired state has it.
    for (std::size_t at = 0; at < walk_.pages.size(); ++at) {
        const long long original = walk_.pages[at].number;
        const long long number = order[at];
        const auto parentFound = tree.parents.find(number);
        if (parentFound == tree.parents.end()) return sinkError(core::ErrorCode::Corrupted, "error.pdf.pageTreeChanged", number);
        const long long parent = parentFound->second;
        const auto oldNode = shape.parentOf.find(number);
        const bool isNew = original < 0;
        if (!isNew && oldNode != shape.parentOf.end() && shape.nodes[static_cast<std::size_t>(oldNode->second)].number == parent)
            continue;   // the same node: nothing about the page itself changed

        cos::CosObject page;
        const NewPage* made = isNew ? &newPages_.at(original) : nullptr;
        if (made != nullptr && made->graph) {
            // S7 T5: a page from another document -- the payload's, renumbered; every inheritable key its own.
            auto drawn = graphPage(*made->graph);
            if (!drawn) return drawn.error();
            page = std::move(drawn).value();
        } else if (isNew) {
            const long long source = made->source;
            // A copy of a page whose replace is undone after a save copies the dictionary the undo writes back.
            if (const auto back = restored_.find(source); back != restored_.end()) {
                page = back->second;
            } else {
                auto current = currentPage(table_, source);
                if (!current) return current.error();
                page = std::move(current).value();
            }
            page.clearSpansRecursively();
            for (const char* key : {"Annots", "StructParents", "B", "Parent"}) page = AnnotationOps::withoutEntry(page, key);
        } else if (auto base = pending.find(number); base != pending.end()) {
            page = base->second;
        } else {
            auto current = currentPage(table_, number);
            if (!current) return current.error();
            page = std::move(current).value();
        }
        std::map<std::string, cos::CosObject> before;
        if (made != nullptr && made->graph) {
            // Nothing: the copier made every inheritable key the page's own (D7-4).
        } else if (isNew) {
            const long long source = made->source;
            const auto sourceNode = shape.parentOf.find(source);
            if (sourceNode != shape.parentOf.end()) before = passed[static_cast<std::size_t>(sourceNode->second)];
            else if (auto sourcePage = table_.fetch(source); sourcePage && sourcePage.value().object.isDictionary())
                before = inheritedThrough(table_, sourcePage.value().object.get("Parent"));
        } else if (oldNode != shape.parentOf.end()) {
            before = passed[static_cast<std::size_t>(oldNode->second)];
        } else {
            before = inheritedThrough(table_, page.get("Parent"));
        }
        const std::map<std::string, cos::CosObject>& after = passed[static_cast<std::size_t>(nodeIndex.at(parent))];
        for (const char* key : PageOps::kInheritable) {
            if (page.has(key)) continue;
            const auto was = before.find(key);
            const auto now = after.find(key);
            const bool same = (was == before.end() && now == after.end())
                              || (was != before.end() && now != after.end() && was->second == now->second);
            if (same) continue;
            if (was != before.end()) {
                page = AnnotationOps::withEntry(page, key, was->second);
            } else if (std::string(key) == "Rotate") {
                page = AnnotationOps::withEntry(page, key, cos::CosObject::makeInteger(0));
            } else if (std::string(key) == "CropBox") {
                const cos::CosObject* media = page.find("MediaBox");
                const auto inheritedMedia = before.find("MediaBox");
                if (media != nullptr) page = AnnotationOps::withEntry(page, key, *media);
                else if (inheritedMedia != before.end()) page = AnnotationOps::withEntry(page, key, inheritedMedia->second);
            } else if (std::string(key) == "Resources") {
                page = AnnotationOps::withEntry(page, key, cos::CosObject::makeDictionary({}));
            }
        }
        page = AnnotationOps::withEntry(page, "Parent", referenceTo(parent));
        const auto inheritedRotate = after.find("Rotate");
        page = withRotation(page, inheritedRotate == after.end() ? 0 : PageOps::normalizeRotate(inheritedRotate->second),
                            desiredRotation(static_cast<int>(at)));
        pending.insert_or_assign(number, std::move(page));
        handled.insert(static_cast<int>(at));
    }
    return core::Status{};
}

core::Status MutationSinkImpl::composeLabels(std::map<long long, cos::CosObject>& pending)
{
    // S7 T9: NO LABELS after a label command -- one undone after a save that wrote them -- takes /PageLabels away.
    if (labels_.empty() && !labelsTouched_) return core::Status{};
    if (PageOps::readLabels(table_, pageCount()) == labels_) return core::Status{};   // the disk already says it
    const cos::CosObject& root = table_.trailer().get("Root");
    if (!root.isReference()) return sinkError(core::ErrorCode::Corrupted, "error.pdf.objectMissing", -1);
    const long long catalogNumber = root.reference().number;

    auto catalog = pending.find(catalogNumber);
    if (catalog == pending.end()) {
        auto current = table_.fetch(catalogNumber);
        if (!current || !current.value().object.isDictionary())
            return sinkError(core::ErrorCode::NotFound, "error.pdf.objectMissing", catalogNumber);
        cos::CosObject value = current.value().object;
        value.clearSpansRecursively();
        catalog = pending.emplace(catalogNumber, std::move(value)).first;
    }
    if (labels_.empty()) {
        catalog->second = AnnotationOps::withoutEntry(catalog->second, "PageLabels");
        return core::Status{};
    }
    cos::CosObject tree = PageOps::labelTree(labels_);
    // Into the number tree's own object when the catalog names one, else into the catalog.
    const cos::CosObject* labels = catalog->second.find("PageLabels");
    if (labels != nullptr && labels->isReference()) {
        pending.insert_or_assign(labels->reference().number, std::move(tree));
        return core::Status{};
    }
    catalog->second = AnnotationOps::withEntry(catalog->second, "PageLabels", std::move(tree));
    return core::Status{};
}

core::Status MutationSinkImpl::composeRepairs(std::map<long long, cos::CosObject>& pending)
{
    composedLedger_.clear();
    const std::set<long long> gone = gonePages();
    if (gone.empty() && ledger_.empty()) return core::Status{};
    const ReferenceRepair::View view(table_, ledger_);
    auto touched = ReferenceRepair::compose(view, referenceScan(), gone, pending);
    if (!touched) return touched.error();
    composedLedger_ = std::move(touched).value();
    return core::Status{};
}

core::Result<cos::CosObject> MutationSinkImpl::copiedDictionary(const QString& nm, const cos::CosRef& page,
                                                                cos::ObjectDelta& delta,
                                                                const std::map<QString, long long>& written,
                                                                AppearanceObjects& shared)
{
    const CopySource& copy = copies_.at(nm);
    cos::CosObject dictionary = copy.dictionary;
    if (!copy.graph.isEmpty()) {
        // S7 T5: from the payload -- renumbered as this compose writes it. A link whose page no page of this
        // document draws now (its copy deleted) keeps its rectangle and loses its action (D7-2).
        bool dangling = false;
        const auto map = graphMaps_.find(copy.graph);
        const auto pageGone = [&](const cos::CosObject& destination) {
            if (!destination.isArray() || destination.items().empty() || !destination.items().front().isReference()) return false;
            if (map == graphMaps_.end()) return true;
            const auto found = map->second.find(destination.items().front().reference().number);
            return found == map->second.end() || found->second < 0;
        };
        if (dictionary.get("Subtype").isName() && dictionary.get("Subtype").text() == "Link") {
            dangling = pageGone(dictionary.get("Dest")) || pageGone(dictionary.get("A").get("D"));
        }
        dictionary = mapped(copy.graph, dictionary);
        if (dangling) {
            dictionary = AnnotationOps::withoutEntry(dictionary, "Dest");
            dictionary = AnnotationOps::withoutEntry(dictionary, "A");
        }
        // S7 T11 (D7-11): a contents page's link to a page of this document -- by reference to that page's object, or
        // no destination at all once the document no longer has it (D7-2), as any link.
        if (copy.localTarget) {
            long long number = *copy.localTarget;
            bool present = false;
            for (const PageEntry& entry : walk_.pages) present = present || entry.number == number;
            if (number < 0) {
                const auto given = composeNumbers_.find(number);
                number = given != composeNumbers_.end() ? given->second : 0;
            }
            const cos::CosObject& dest = dictionary.get("Dest");
            if (present && number > 0 && dest.isArray() && !dest.items().empty()) {
                std::vector<cos::CosObject> items = dest.items();
                items.front() = cos::CosObject::makeReference(number, generationHeld(number).value_or(0));
                dictionary = AnnotationOps::withEntry(dictionary, "Dest", cos::CosObject::makeArray(std::move(items)));
            } else {
                dictionary = AnnotationOps::withoutEntry(dictionary, "Dest");
            }
        }
    }
    if (copy.edit) {
        auto edited = editedFrom(dictionary, *copy.edit, delta, written, shared, "copy:" + nm.toStdString());
        if (!edited) return edited.error();
        dictionary = std::move(edited).value();
    }
    dictionary = AnnotationOps::withEntry(dictionary, "P", cos::CosObject::makeReference(page.number, page.generation));
    dictionary = AnnotationOps::withEntry(dictionary, "NM", AnnotationOps::textString(nm));
    dictionary = AnnotationOps::withoutEntry(dictionary, "StructParent");
    for (const auto& [key, target] : {std::pair{"IRT", copy.model.inReplyTo}, std::pair{"Popup", copy.model.popup},
                                      std::pair{"Parent", copy.model.parent}}) {
        if (!dictionary.has(key)) continue;
        const std::optional<cos::CosRef> to = target ? resolveReference(*target, written) : std::nullopt;
        dictionary = to ? AnnotationOps::withEntry(dictionary, key, cos::CosObject::makeReference(to->number, to->generation))
                        : AnnotationOps::withoutEntry(dictionary, key);
    }
    // A copied link to a page the document no longer has loses its action, as any link does (D7-2).
    const cos::CosObject& subtype = dictionary.get("Subtype");
    if (subtype.isName() && subtype.text() == "Link") {
        // Stage 7 guide I-23 (D7-37): a target the model set on the copy since it was copied (`replaceAnnotations`).
        auto targeted = withLinkTarget(dictionary, core::AnnotationId::ofCreated(nm));   // a copy: `subtype` reads this one
        if (!targeted) return targeted.error();
        dictionary = std::move(targeted).value();
        const std::set<long long> gone = gonePages();
        if (!gone.empty()) {
            const ReferenceRepair::View view(table_, ledger_);
            if (std::optional<cos::CosObject> cleared = ReferenceRepair::clearedTarget(view, dictionary, gone, referenceScan().named))
                dictionary = std::move(*cleared);
        }
    }
    return dictionary;
}

// ==========================================================================================
// Pages from elsewhere (Stage 7 T5) -- the header's rule over a payload of copied pages
// ==========================================================================================

namespace {

core::Error graphError(const char* what, long long detail = -1)
{
    return core::Error{core::ErrorCode::ParseFailure, QLatin1String("error.copy.malformed"),
                       QLatin1String(what) + (detail < 0 ? QString() : QLatin1Char(':') + QString::number(static_cast<qlonglong>(detail)))};
}

// The keys of a page dictionary that say what it DRAWS -- what a replaced page takes from the page that replaces it.
// Every other key is the page's own (D7-2's identity rule: a page is its object).
constexpr std::array<const char*, 14> kDrawingKeys{"Contents", "Resources", "MediaBox", "CropBox", "BleedBox", "TrimBox",
                                                   "ArtBox", "BoxColorInfo", "Rotate", "Group", "UserUnit", "Thumb",
                                                   "SeparationInfo", "VP"};

std::optional<core::PdfRect> boxOf(const cos::CosObject& value)
{
    if (!value.isArray() || value.items().size() != 4) return std::nullopt;
    double edges[4];
    for (std::size_t i = 0; i < 4; ++i) {
        if (!value.items()[i].isNumber()) return std::nullopt;
        edges[i] = value.items()[i].numberValue();
    }
    const double x0 = std::min(edges[0], edges[2]);
    const double y0 = std::min(edges[1], edges[3]);
    return core::PdfRect{core::PdfPoint{x0, y0}, core::PdfSize{std::max(edges[0], edges[2]) - x0, std::max(edges[1], edges[3]) - y0}};
}

} // namespace

core::Result<MutationSinkImpl::Graph> MutationSinkImpl::parseGraph(const QByteArray& graph)
{
    if (graph.isEmpty() || graph.size() > core::kMaxCopiedGraphBytes) return graphError("size", graph.size());
    Graph out;
    out.bytes = graph;
    auto table = cos::XrefTable::load(std::string_view(out.bytes.constData(), static_cast<std::size_t>(out.bytes.size())));
    if (!table) return graphError("xref");
    if (table.value().isEncrypted()) return graphError("encrypted");
    if (table.value().entryCount() > 2'000'000) return graphError("objects", static_cast<long long>(table.value().entryCount()));
    out.table = std::move(table).value();
    auto walk = PageOps::walk(out.table);
    if (!walk) return graphError("pages");
    if (!walk.value().notes.empty() || walk.value().pages.empty()) return graphError("pages", static_cast<long long>(walk.value().pages.size()));
    out.walk = std::move(walk).value();
    auto shape = PageOps::shape(out.table);
    if (!shape) return graphError("tree");
    std::set<long long> frame;
    for (const PageTreeNode& node : shape.value().nodes) frame.insert(node.number);
    const cos::CosObject& root = out.table.trailer().get("Root");
    if (root.isReference()) frame.insert(root.reference().number);
    for (const PageEntry& page : out.walk.pages) {
        auto fetched = out.table.fetch(page.number);
        if (!fetched || !fetched.value().object.isDictionary() || !out.pageObjects.insert(page.number).second)
            return graphError("page", page.number);
        const cos::CosObject& annots = fetched.value().object.get("Annots");
        if (annots.isArray()) {
            for (const cos::CosObject& item : annots.items()) {
                if (item.isReference()) out.annotationObjects.insert(item.reference().number);
            }
        }
    }
    for (const auto& [number, entry] : out.table.entries()) {
        if (entry.type == cos::XrefEntryType::Free || number == 0) continue;
        if (frame.count(number) != 0 || out.pageObjects.count(number) != 0 || out.annotationObjects.count(number) != 0) continue;
        out.objects.push_back(number);
    }
    // S7 T11 (D7-11): a contents page's payload names this document's pages by index (`core/doc/TableOfContents.h`).
    if (root.isReference()) {
        if (auto catalog = out.table.fetch(root.reference().number); catalog && catalog.value().object.isDictionary())
            out.localTargets = catalog.value().object.get("RawPageLocalTargets").booleanValue(false);
    }
    // Stage 7 guide I-07: the groups it uses, as the copier wrote them into its catalog -- each one an object it holds.
    if (root.isReference()) {
        if (auto catalog = out.table.fetch(root.reference().number); catalog && catalog.value().object.isDictionary()) {
            const cos::CosObject& layers = catalog.value().object.get("OCProperties");
            if (layers.isDictionary()) {
                for (const cos::CosObject& group : layers.get("OCGs").items()) {
                    if (!group.isReference() || !std::binary_search(out.objects.begin(), out.objects.end(), group.reference().number))
                        return graphError("layers", group.isReference() ? group.reference().number : -1);
                    out.layerGroups.insert(group.reference().number);
                }
                out.layers = withoutSpans(layers);
            }
        }
    }
    return out;
}

core::Result<MutationSinkImpl::Graph*> MutationSinkImpl::graphFor(const QString& key, const QByteArray& graph)
{
    if (const auto found = graphs_.find(key); found != graphs_.end()) {
        // A key names one payload for the session: a replay or a redo hands the same bytes again.
        if (found->second.bytes != graph) return graphError("key");
        return &found->second;
    }
    auto parsed = parseGraph(graph);
    if (!parsed) return parsed.error();
    return &graphs_.emplace(key, std::move(parsed).value()).first->second;
}

core::Page MutationSinkImpl::pageFactsOf(Graph& graph, int index)
{
    const PageEntry& entry = graph.walk.pages[static_cast<std::size_t>(index)];
    const core::PdfRect letter{core::PdfPoint{0.0, 0.0}, core::PdfSize{612.0, 792.0}};
    std::optional<core::PdfRect> media;
    if (entry.mediaBox) {
        const std::array<double, 4>& b = *entry.mediaBox;
        media = boxOf(cos::CosObject::makeArray({cos::CosObject::makeReal(b[0]), cos::CosObject::makeReal(b[1]),
                                                 cos::CosObject::makeReal(b[2]), cos::CosObject::makeReal(b[3])}));
    }
    core::Page page(index, media.value_or(letter));
    if (entry.cropBox) {
        const std::array<double, 4>& b = *entry.cropBox;
        page.setCropBox(boxOf(cos::CosObject::makeArray({cos::CosObject::makeReal(b[0]), cos::CosObject::makeReal(b[1]),
                                                         cos::CosObject::makeReal(b[2]), cos::CosObject::makeReal(b[3])})));
    }
    if (auto fetched = graph.table.fetch(entry.number); fetched && fetched.value().object.isDictionary()) {
        const cos::CosObject& dictionary = fetched.value().object;
        page.setBleedBox(boxOf(dictionary.get("BleedBox")));
        page.setTrimBox(boxOf(dictionary.get("TrimBox")));
        page.setArtBox(boxOf(dictionary.get("ArtBox")));
    }
    page.setRotation(entry.effectiveRotate());
    return page;
}

MutationSinkImpl::Copies MutationSinkImpl::copiesOf(const QString& key, Graph& graph, const std::vector<int>& targets) const
{
    Copies out;
    const core::AnnotationStore::Reading reading = AnnotationReader::read(graph.table, graph.walk);
    // Each annotation the payload's pages list -- by object, as the copier wrote every one -- its copy's name.
    std::map<std::size_t, QString> names;
    int ordinal = 0;
    for (const std::vector<core::AnnotationListingEntry>& listing : reading.pages) {
        for (const core::AnnotationListingEntry& entry : listing) {
            if (!entry.annotation || names.count(*entry.annotation) != 0) continue;
            if (reading.annotations[*entry.annotation].id.kind != core::AnnotationId::Kind::Object) continue;
            names.emplace(*entry.annotation, key + QLatin1Char('-') + QString::number(ordinal++));
        }
    }
    std::map<core::AnnotationId, core::AnnotationId> copyOf;
    for (const auto& [index, nm] : names) copyOf.emplace(reading.annotations[index].id, core::AnnotationId::ofCreated(nm));

    out.model.resize(reading.pages.size());
    out.listings.resize(reading.pages.size());
    std::set<QString> sourced;
    for (std::size_t page = 0; page < reading.pages.size(); ++page) {
        for (const core::AnnotationListingEntry& entry : reading.pages[page]) {
            if (!entry.annotation) continue;
            const auto name = names.find(*entry.annotation);
            if (name == names.end()) continue;   // a direct dictionary: the copier writes none, and this payload is not its
            const core::Annotation& source = reading.annotations[*entry.annotation];
            core::Annotation copy = source;
            copy.nm = name->second;
            copy.id = core::AnnotationId::ofCreated(copy.nm);
            const int owner = source.page >= 0 && static_cast<std::size_t>(source.page) < targets.size() ? source.page
                                                                                                          : static_cast<int>(page);
            copy.page = targets[static_cast<std::size_t>(owner)];
            // S7 T12 (D7-3): a link's GoTo, read by the payload's own walk, names a payload page by its index there -- the
            // page it lands as; a contents page's (`localTargets`) names THIS document's page by index before the insert.
            if (copy.subtype == core::AnnotationSubtype::Link && copy.action.kind == core::OutlineAction::Kind::GoTo) {
                int& target = copy.action.destination.pageIndex;
                const int landed = static_cast<int>(targets.size());
                if (graph.localTargets && !targets.empty())
                    target = target >= 0 && target < pageCount() ? (target < targets.front() ? target : target + landed) : -1;
                else
                    target = target >= 0 && target < landed ? targets[static_cast<std::size_t>(target)] : -1;
            }
            for (std::optional<core::AnnotationId>* link : {&copy.popup, &copy.parent, &copy.inReplyTo}) {
                if (!*link) continue;
                const auto target = copyOf.find(**link);
                if (target == copyOf.end()) link->reset();
                else *link = target->second;
            }
            ListedEntry listed;
            listed.id = copy.id;
            if (const auto saved = createdOnDisk_.find(copy.nm); saved != createdOnDisk_.end()) {
                listed.kind = ListedEntry::Kind::Reference;   // a save wrote it: list that object
                listed.reference = saved->second;
            } else {
                listed.kind = ListedEntry::Kind::Created;
                listed.nm = copy.nm;
                if (sourced.insert(copy.nm).second) {
                    auto dictionary = graph.table.fetch(source.id.object);
                    if (dictionary && dictionary.value().object.isDictionary()) {
                        CopySource made{withoutSpans(dictionary.value().object), std::nullopt, copy, key, std::nullopt};
                        // S7 T11 (D7-11): a link naming a page of THIS document by index -- its page object NOW, before
                        // the insert moves anything; a page past the last names none.
                        if (graph.localTargets) {
                            const cos::CosObject& dest = made.dictionary.get("Dest");
                            if (dest.isArray() && !dest.items().empty() && dest.items().front().isInteger()) {
                                const long long index = dest.items().front().integerValue();
                                made.localTarget = index >= 0 && index < pageCount() ? walk_.pages[static_cast<std::size_t>(index)].number : 0;
                            }
                        }
                        out.sources.emplace_back(copy.nm, std::move(made));
                    }
                }
            }
            core::AnnotationFact fact = entry.fact;
            out.model[page].entries.push_back({fact, copy});
            out.listings[page].push_back(std::move(listed));
        }
    }
    return out;
}

core::Result<core::InsertedPages> MutationSinkImpl::insertPages(int at, const QString& key, const QByteArray& graph)
{
    ++annotationEpoch_;   // S7 T4: what the annotations compose to may change (`composeAnnotations`)
    if (at < 0 || at > pageCount()) return pagesError("error.pdf.pageOutOfRange", at);
    if (key.isEmpty()) return pagesError("error.command.malformed");
    if (core::Status ok = mayRestructure(); !ok) return ok.error();
    auto found = graphFor(key, graph);
    if (!found) return found.error();
    Graph& payload = *found.value();
    const int count = static_cast<int>(payload.walk.pages.size());
    const std::optional<core::PageMap> map = core::PageMap::insertion(pageCount(), at, count);
    if (!map) return pagesError("error.pdf.pageOutOfRange", count);

    core::InsertedPages out;
    out.report = ReferenceRepair::report(referenceScan(), {}, indexOfPages(), true);
    std::vector<int> targets;
    for (int i = 0; i < count; ++i) targets.push_back(at + i);
    Copies copies = copiesOf(key, payload, targets);

    // An insert undone keeps its pages under its key: a redo puts back THOSE (see the interface).
    std::vector<PageSlot> taken;
    if (const auto kept = stash_.find(key); kept != stash_.end()) {
        if (kept->second.size() != static_cast<std::size_t>(count)) return pagesError("error.command.malformed");
        taken = std::move(kept->second);
        stash_.erase(kept);
    } else {
        for (auto& [nm, source] : copies.sources) copies_.insert_or_assign(nm, std::move(source));
        for (int i = 0; i < count; ++i) {
            PageSlot slot;
            slot.entry = payload.walk.pages[static_cast<std::size_t>(i)];
            slot.entry.ownRotate = slot.entry.effectiveRotate();
            slot.entry.inheritedRotate = 0;
            const long long local = slot.entry.number;
            slot.entry.number = nextNewPage_--;
            newPages_.emplace(slot.entry.number, NewPage{0, GraphPage{key, local}, false});
            drawnAs_.insert_or_assign(slot.entry.number, pageFactsOf(payload, i));
            if (!copies.listings[static_cast<std::size_t>(i)].empty()) slot.listing = copies.listings[static_cast<std::size_t>(i)];
            if (!labels_.empty()) {
                // The next label of the range it lands in (guide A-21); at the front, the first page's range from 1.
                PageLabelRange label = labels_[static_cast<std::size_t>(at > 0 ? at - 1 : 0)];
                label.value = at > 0 ? label.value + 1 + i : 1 + i;
                slot.label = label;
            }
            taken.push_back(std::move(slot));
        }
    }
    for (int i = 0; i < count; ++i) {
        core::Page page = pageFactsOf(payload, i);
        const PageSlot& slot = taken[static_cast<std::size_t>(i)];
        if (!labels_.empty()) page.setLabel(PageOps::formatLabel(slot.label.value_or(PageLabelRange{})));
        out.pages.push_back(std::move(page));
    }
    out.listings = std::move(copies.model);
    applyOrder(*map, std::move(taken));
    return out;
}

core::Result<core::InsertedPages> MutationSinkImpl::replacePages(const std::vector<int>& pages, const QString& key,
                                                                 const QByteArray& graph)
{
    ++annotationEpoch_;
    if (!core::PageMap::isPageSet(pageCount(), pages)) return pagesError("error.pdf.pageOutOfRange", static_cast<long long>(pages.size()));
    if (key.isEmpty() || replacedStash_.count(key) != 0) return pagesError("error.command.malformed");
    for (const int page : pages) {
        // A page no save has written yet is replaced by replacing what it copies -- which a later undo could not
        // tell from the page itself; it is refused by key, as an edit to a copy not yet saved is.
        if (walk_.pages[static_cast<std::size_t>(page)].number < 0) return pagesError("error.edit.pageNotSaved", page);
    }
    auto found = graphFor(key, graph);
    if (!found) return found.error();
    Graph& payload = *found.value();
    if (payload.walk.pages.size() != pages.size()) return pagesError("error.edit.replaceCount", static_cast<long long>(pages.size()));

    core::InsertedPages out;
    Copies copies = copiesOf(key, payload, pages);
    std::vector<ReplacedSlot> kept;
    for (std::size_t i = 0; i < pages.size(); ++i) {
        const int index = pages[i];
        ReplacedSlot slot;
        slot.index = index;
        slot.number = walk_.pages[static_cast<std::size_t>(index)].number;
        slot.entry = walk_.pages[static_cast<std::size_t>(index)];
        slot.rotation = desiredRotation(index);
        slot.listing = desiredListing(index);
        if (const auto r = replaced_.find(slot.number); r != replaced_.end()) slot.replacement = r->second;
        if (const auto r = restored_.find(slot.number); r != restored_.end()) slot.restored = r->second;
        if (const auto d = drawnAs_.find(slot.number); d != drawnAs_.end()) slot.drawnAs = d->second;
        if (const auto g = graphOfPage_.find(slot.number); g != graphOfPage_.end()) slot.graphOf = g->second;
        if (const auto b = boxes_.find(slot.number); b != boxes_.end()) slot.boxes = b->second;
        if (const auto w = wraps_.find(slot.number); w != wraps_.end()) slot.wraps = w->second;
        if (const auto d = decorations_.find(slot.number); d != decorations_.end()) slot.decorations = d->second;
        if (const auto t = thumbs_.find(slot.number); t != thumbs_.end()) slot.thumb = t->second;
        if (auto current = table_.fetch(slot.number); current && current.value().object.isDictionary())
            slot.onDisk = withoutSpans(current.value().object);
        // What it drew no longer matches its structure: said, and its /StructParents dropped when it is written.
        if (slot.onDisk && slot.onDisk->has("StructParents")) {
            out.report.references.push_back(core::PageReference{core::PageReference::Kind::StructureElement,
                                                                core::PageReference::Treatment::Reported, QString(),
                                                                slot.number, index});
        }
        kept.push_back(std::move(slot));
    }
    for (auto& [nm, source] : copies.sources) copies_.insert_or_assign(nm, std::move(source));
    for (std::size_t i = 0; i < pages.size(); ++i) {
        const int index = pages[i];
        PageEntry entry = payload.walk.pages[i];
        entry.ownRotate = entry.effectiveRotate();
        entry.inheritedRotate = 0;
        const long long local = entry.number;
        entry.number = kept[i].number;
        walk_.pages[static_cast<std::size_t>(index)] = entry;
        desired_.erase(index);   // it displays at the rotation the page replacing it has
        replaced_.insert_or_assign(entry.number, GraphPage{key, local});
        restored_.erase(entry.number);
        graphOfPage_.erase(entry.number);
        boxes_.erase(entry.number);   // S7 T9: what it draws is the payload page's now
        wraps_.erase(entry.number);
        decorations_.erase(entry.number);   // S7 T14: the payload page's contents carry none
        thumbs_.erase(entry.number);
        core::Page facts = pageFactsOf(payload, static_cast<int>(i));
        drawnAs_.insert_or_assign(entry.number, facts);
        if (!copies.listings[i].empty()) {
            std::vector<ListedEntry> listing = desiredListing(index);
            listing.insert(listing.end(), copies.listings[i].begin(), copies.listings[i].end());
            desiredListings_.insert_or_assign(index, std::move(listing));
        }
        facts.setLabel(pageLabel(index));
        out.pages.push_back(std::move(facts));
    }
    out.listings = std::move(copies.model);
    replacedStash_.emplace(key, std::move(kept));
    return out;
}

core::Status MutationSinkImpl::restoreReplacedPages(const std::vector<int>& pages, const QString& key)
{
    ++annotationEpoch_;
    const auto found = replacedStash_.find(key);
    if (found == replacedStash_.end() || found->second.size() != pages.size())
        return pagesError("error.command.malformed", static_cast<long long>(pages.size()));
    for (std::size_t i = 0; i < pages.size(); ++i) {
        const ReplacedSlot& slot = found->second[i];
        if (slot.index != pages[i] || pages[i] >= pageCount() || walk_.pages[static_cast<std::size_t>(pages[i])].number != slot.number)
            return pagesError("error.command.malformed", pages[i]);
    }
    for (const ReplacedSlot& slot : found->second) {
        const auto at = static_cast<std::size_t>(slot.index);
        walk_.pages[at] = slot.entry;
        if (slot.rotation == slot.entry.effectiveRotate()) desired_.erase(slot.index);
        else desired_[slot.index] = slot.rotation;
        if (sameListing(slot.listing, disk_[at].entries)) desiredListings_.erase(slot.index);
        else desiredListings_.insert_or_assign(slot.index, slot.listing);
        if (slot.replacement) replaced_.insert_or_assign(slot.number, *slot.replacement);
        else replaced_.erase(slot.number);
        // What it was before: an earlier replace not saved, a restore not saved -- or, once a save wrote the
        // replace, the dictionary it had when it was replaced, written back (see the header).
        std::optional<cos::CosObject> back = slot.restored;
        if (!back && !slot.replacement && slot.onDisk) {
            auto current = table_.fetch(slot.number);
            if (!current || withoutSpans(current.value().object) != *slot.onDisk) back = slot.onDisk;
        }
        if (back) restored_.insert_or_assign(slot.number, *back);
        else restored_.erase(slot.number);
        if (slot.drawnAs) drawnAs_.insert_or_assign(slot.number, *slot.drawnAs);
        else drawnAs_.erase(slot.number);
        if (slot.graphOf) graphOfPage_.insert_or_assign(slot.number, *slot.graphOf);
        else graphOfPage_.erase(slot.number);
        if (slot.boxes) boxes_.insert_or_assign(slot.number, *slot.boxes);
        else boxes_.erase(slot.number);
        if (slot.wraps) wraps_.insert_or_assign(slot.number, *slot.wraps);
        else wraps_.erase(slot.number);
        if (slot.decorations) decorations_.insert_or_assign(slot.number, *slot.decorations);
        else decorations_.erase(slot.number);
        if (slot.thumb) thumbs_.insert_or_assign(slot.number, *slot.thumb);
        else thumbs_.erase(slot.number);
    }
    replacedStash_.erase(found);
    return core::Status{};
}

std::vector<std::optional<core::Page>> MutationSinkImpl::drawnFacts() const
{
    std::vector<std::optional<core::Page>> out;
    out.reserve(walk_.pages.size());
    for (const PageEntry& page : walk_.pages) {
        const auto found = drawnAs_.find(page.number);
        out.push_back(found != drawnAs_.end() ? std::optional<core::Page>(found->second) : std::nullopt);
    }
    return out;
}

std::string MutationSinkImpl::newPageName(long long number) const
{
    const auto found = newPages_.find(number);
    if (found != newPages_.end() && found->second.graph && !found->second.duplicate)
        return "g:" + found->second.graph->key.toStdString() + ":" + std::to_string(found->second.graph->local);
    return "page:" + std::to_string(-number);
}

void MutationSinkImpl::numberNewPages(cos::ObjectDelta& delta)
{
    composeNumbers_.clear();
    bool any = false;
    for (const PageEntry& page : walk_.pages) any = any || page.number < 0;
    if (!any) return;
    // After the floor no reference may cross (Stage 3 I-12).
    delta.reserveNumbersThrough(referenceFloor());
    for (const PageEntry& page : walk_.pages) {
        if (page.number < 0) composeNumbers_.emplace(page.number, delta.reserve(newPageName(page.number)));
    }
}

cos::CosObject MutationSinkImpl::mapped(const QString& key, const cos::CosObject& value) const
{
    switch (value.type()) {
    case cos::CosType::Reference: {
        const auto map = graphMaps_.find(key);
        if (map == graphMaps_.end()) return cos::CosObject::makeNull();
        const auto found = map->second.find(value.reference().number);
        return found != map->second.end() && found->second >= 0 ? cos::CosObject::makeReference(found->second, 0)
                                                                 : cos::CosObject::makeNull();
    }
    case cos::CosType::Array: {
        std::vector<cos::CosObject> items;
        items.reserve(value.items().size());
        for (const cos::CosObject& item : value.items()) items.push_back(mapped(key, item));
        return cos::CosObject::makeArray(std::move(items));
    }
    case cos::CosType::Dictionary:
    case cos::CosType::Stream: {
        std::vector<cos::CosObject::Entry> entries;
        entries.reserve(value.entries().size());
        for (const cos::CosObject::Entry& entry : value.entries()) entries.push_back({entry.key, mapped(key, entry.value)});
        return value.isStream() ? cos::CosObject::makeStream(std::move(entries), cos::CosStreamData{})
                                : cos::CosObject::makeDictionary(std::move(entries));
    }
    default:
        return withoutSpans(value);
    }
}

core::Result<cos::CosObject> MutationSinkImpl::graphPage(const GraphPage& page) const
{
    const auto graph = graphs_.find(page.key);
    if (graph == graphs_.end()) return sinkError(core::ErrorCode::NotFound, "error.pdf.objectMissing", page.local);
    auto fetched = const_cast<Graph&>(graph->second).table.fetch(page.local);
    if (!fetched || !fetched.value().object.isDictionary())
        return sinkError(core::ErrorCode::NotFound, "error.pdf.objectMissing", page.local);
    cos::CosObject dictionary = cos::CosObject::makeDictionary(
        std::vector<cos::CosObject::Entry>(fetched.value().object.entries().begin(), fetched.value().object.entries().end()));
    for (const char* key : {"Parent", "Annots", "StructParents", "B"}) dictionary = AnnotationOps::withoutEntry(dictionary, key);
    return mapped(page.key, dictionary);
}

core::Status MutationSinkImpl::composeGraphs(cos::ObjectDelta& delta)
{
    graphMaps_.clear();
    for (auto& [key, graph] : graphs_) graph.composedAt.clear();
    if (graphs_.empty()) return core::Status{};
    // Which graphs a page of the document draws from, and the page of THIS document each payload page is.
    // A graph whose pages a save wrote is live too (`liveGraphs`): it writes nothing more, and its numbers name its
    // layers (`composeLayers`).
    std::map<QString, std::map<long long, long long>> targets;
    const std::set<QString> live = liveGraphs();
    for (const PageEntry& page : walk_.pages) {
        if (page.number < 0) {
            const auto made = newPages_.find(page.number);
            if (made == newPages_.end() || !made->second.graph) continue;
            if (!made->second.duplicate) targets[made->second.graph->key][made->second.graph->local] = composeNumbers_.at(page.number);
        } else if (const auto replacing = replaced_.find(page.number); replacing != replaced_.end()) {
            targets[replacing->second.key][replacing->second.local] = page.number;
        }
    }
    for (const QString& key : live) {
        Graph& graph = graphs_.at(key);
        std::map<long long, long long>& map = graphMaps_[key];
        std::vector<long long> mapping;
        std::vector<std::string> names;
        std::vector<long long> numbers;
        mapping.reserve(graph.objects.size() + graph.pageObjects.size());
        const std::string prefix = "g:" + key.toStdString() + ":";
        for (const long long object : graph.objects) {
            if (const auto saved = graph.onDisk.find(object); saved != graph.onDisk.end()) {
                map[object] = saved->second;
            } else {
                names.push_back(prefix + std::to_string(object));
                map[object] = delta.reserve(names.back());
                numbers.push_back(map[object]);
                graph.composedAt.emplace(object, map[object]);
            }
            mapping.push_back(map[object]);
        }
        const auto& drawn = targets[key];
        for (const long long page : graph.pageObjects) {
            const auto found = drawn.find(page);
            map[page] = found != drawn.end() ? found->second : -1;
            mapping.push_back(map[page]);
        }
        for (const long long annotation : graph.annotationObjects) map[annotation] = -1;
        if (numbers.empty()) continue;   // a save wrote them all
        // S7 T4's rule, the graph one unit: the same mapping writes the same bytes.
        bool reused = graph.unit.complete() && graph.mapping == mapping && graph.unit.numbers == numbers;
        for (std::size_t at = 0; reused && at < numbers.size(); ++at) reused = !delta.touches(numbers[at]);
        if (reused) {
            for (const Written& written : graph.unit.written) delta.reuse(written);
            graph.unit.round = round_;
            continue;
        }
        graph.mapping = std::move(mapping);
        graph.unit = UnitObjects{};
        graph.unit.names = names;
        graph.unit.numbers = numbers;
        graph.unit.round = round_;
        for (const long long object : graph.objects) {
            if (graph.onDisk.count(object) != 0) continue;
            auto fetched = graph.table.fetch(object);
            if (!fetched) {
                if (!delta.define(map[object], cos::CosObject::makeNull())) return graphError("define", object);
                continue;
            }
            const cos::CosObject& value = fetched.value().object;
            std::optional<std::string> data;
            if (value.isStream()) data = std::string(value.rawStreamData(graph.table.source()));
            if (!delta.define(map[object], mapped(key, value), std::move(data))) return graphError("define", object);
        }
    }
    return core::Status{};
}

std::set<QString> MutationSinkImpl::liveGraphs() const
{
    std::set<QString> live;
    for (const PageEntry& page : walk_.pages) {
        if (page.number < 0) {
            const auto made = newPages_.find(page.number);
            if (made != newPages_.end() && made->second.graph) live.insert(made->second.graph->key);
        } else if (const auto replacing = replaced_.find(page.number); replacing != replaced_.end()) {
            live.insert(replacing->second.key);
        } else if (const auto saved = graphOfPage_.find(page.number); saved != graphOfPage_.end()) {
            live.insert(saved->second);
        }
    }
    return live;
}

namespace {

bool namesAny(const cos::CosObject& item, const std::set<long long>& numbers)
{
    return item.isReference() && numbers.count(item.reference().number) != 0;
}

// `list` without the groups in `gone` -- nested arrays filtered too, and one left with no group dropped.
std::optional<cos::CosObject> withoutGroups(const cos::CosObject& list, const std::set<long long>& gone, int depth = 0)
{
    if (!list.isArray() || depth > 32) return list;
    std::vector<cos::CosObject> items;
    bool group = false;
    for (const cos::CosObject& item : list.items()) {
        if (namesAny(item, gone)) continue;
        if (item.isArray()) {
            if (std::optional<cos::CosObject> inner = withoutGroups(item, gone, depth + 1)) {
                items.push_back(std::move(*inner));
                group = true;
            }
            continue;
        }
        group = group || item.isReference();
        items.push_back(item);
    }
    if (depth > 0 && !group) return std::nullopt;
    return cos::CosObject::makeArray(std::move(items));
}

std::set<long long> groupsIn(const cos::CosObject& list)
{
    std::set<long long> out;
    for (const cos::CosObject& item : list.items()) {
        if (item.isReference()) out.insert(item.reference().number);
    }
    return out;
}

} // namespace

core::Status MutationSinkImpl::composeLayers(std::map<long long, cos::CosObject>& pending)
{
    // What each graph brings, and what each one added that the document no longer draws.
    const std::set<QString> live = liveGraphs();
    std::vector<cos::CosObject> added;
    std::set<long long> gone;
    for (const auto& [key, graph] : graphs_) {
        if (!graph.layers) continue;
        if (live.count(key) != 0) {
            added.push_back(mapped(key, *graph.layers));
        } else {
            for (const long long group : graph.layerGroups) {
                if (const auto saved = graph.onDisk.find(group); saved != graph.onDisk.end()) gone.insert(saved->second);
            }
        }
    }
    if (added.empty() && gone.empty()) return core::Status{};

    const cos::CosObject& root = table_.trailer().get("Root");
    if (!root.isReference()) return sinkError(core::ErrorCode::Corrupted, "error.pdf.objectMissing", -1);
    const long long catalogNumber = root.reference().number;
    // The catalog as this compose has it so far -- written back into `pending` only when this changes it.
    cos::CosObject catalog;
    if (const auto composed = pending.find(catalogNumber); composed != pending.end()) {
        catalog = composed->second;
    } else {
        auto current = table_.fetch(catalogNumber);
        if (!current || !current.value().object.isDictionary())
            return sinkError(core::ErrorCode::NotFound, "error.pdf.objectMissing", catalogNumber);
        catalog = withoutSpans(current.value().object);
    }
    const cos::CosObject* held = catalog.find("OCProperties");
    std::optional<long long> holder;
    cos::CosObject properties = cos::CosObject::makeDictionary({});
    if (held != nullptr && held->isReference()) {
        holder = held->reference().number;
        if (auto it = pending.find(*holder); it != pending.end()) properties = it->second;
        else if (auto fetched = table_.fetch(*holder); fetched && fetched.value().object.isDictionary()) properties = withoutSpans(fetched.value().object);
    } else if (held != nullptr && held->isDictionary()) {
        properties = *held;
    }
    const cos::CosObject before = properties;
    const auto resolved = [this](const cos::CosObject& value) {
        if (!value.isReference()) return value;
        auto fetched = table_.fetch(value.reference().number);
        return fetched ? withoutSpans(fetched.value().object) : cos::CosObject::makeNull();
    };
    cos::CosObject defaults = resolved(properties.get("D"));
    if (!defaults.isDictionary()) defaults = cos::CosObject::makeDictionary({});

    // Out first: every group a graph added that no page draws now, from every list that names it.
    std::vector<cos::CosObject> groups = withoutGroups(resolved(properties.get("OCGs")), gone).value_or(cos::CosObject::makeArray({})).items();
    const auto filtered = [&](const char* key) {
        return withoutGroups(resolved(defaults.get(key)), gone).value_or(cos::CosObject::makeArray({})).items();
    };
    std::vector<cos::CosObject> order = filtered("Order");
    std::vector<cos::CosObject> off = filtered("OFF");
    std::vector<cos::CosObject> on = filtered("ON");
    std::vector<cos::CosObject> locked = filtered("Locked");
    std::vector<cos::CosObject> radios = filtered("RBGroups");
    std::vector<cos::CosObject> usage;
    const cos::CosObject applications = resolved(defaults.get("AS"));
    for (const cos::CosObject& entry : applications.items()) {
        cos::CosObject application = resolved(entry);
        if (!application.isDictionary()) continue;
        std::optional<cos::CosObject> members = withoutGroups(resolved(application.get("OCGs")), gone);
        if (!members || members->items().empty()) continue;
        usage.push_back(AnnotationOps::withEntry(application, "OCGs", std::move(*members)));
    }
    // Then in: each live graph's groups not listed yet, with its default states. Under `/BaseState /OFF` a group the
    // source showed is named in `/ON`, so it shows here too.
    const cos::CosObject& base = defaults.get("BaseState");
    const bool baseOff = base.isName() && base.text() != "ON";
    std::set<long long> listed = groupsIn(cos::CosObject::makeArray(groups));
    for (const cos::CosObject& layers : added) {
        const cos::CosObject& d = layers.get("D");
        const std::set<long long> hidden = groupsIn(d.get("OFF"));
        std::set<long long> fresh;
        for (const cos::CosObject& group : layers.get("OCGs").items()) {
            if (!group.isReference() || !listed.insert(group.reference().number).second) continue;
            fresh.insert(group.reference().number);
            groups.push_back(group);
            if (hidden.count(group.reference().number) != 0) off.push_back(group);
            else if (baseOff) on.push_back(group);
        }
        if (fresh.empty()) continue;
        for (const cos::CosObject& item : d.get("Order").items()) order.push_back(item);
        for (const cos::CosObject& item : d.get("Locked").items()) locked.push_back(item);
        for (const cos::CosObject& item : d.get("RBGroups").items()) radios.push_back(item);
        for (const cos::CosObject& item : d.get("AS").items()) usage.push_back(item);
    }

    // No group left -- an insert that brought the only ones, undone after a save: no optional content at all.
    if (groups.empty()) {
        if (held != nullptr) pending.insert_or_assign(catalogNumber, AnnotationOps::withoutEntry(catalog, "OCProperties"));
        return core::Status{};
    }
    cos::CosObject newDefaults = defaults;
    const auto put = [&newDefaults](const char* key, std::vector<cos::CosObject> items) {
        newDefaults = items.empty() ? AnnotationOps::withoutEntry(newDefaults, key)
                                    : AnnotationOps::withEntry(newDefaults, key, cos::CosObject::makeArray(std::move(items)));
    };
    put("Order", std::move(order));
    put("OFF", std::move(off));
    put("ON", std::move(on));
    put("Locked", std::move(locked));
    put("RBGroups", std::move(radios));
    put("AS", std::move(usage));
    cos::CosObject out = AnnotationOps::withEntry(properties, "OCGs", cos::CosObject::makeArray(std::move(groups)));
    // `/D` written where it was: into its own object when it has one, else inline.
    if (const cos::CosObject& d = properties.get("D"); d.isReference()) {
        if (!(resolved(d) == newDefaults)) pending.insert_or_assign(d.reference().number, std::move(newDefaults));
    } else {
        out = AnnotationOps::withEntry(out, "D", std::move(newDefaults));
    }
    if (out == before) return core::Status{};
    if (holder) pending.insert_or_assign(*holder, std::move(out));
    else pending.insert_or_assign(catalogNumber, AnnotationOps::withEntry(catalog, "OCProperties", std::move(out)));
    return core::Status{};
}

core::Status MutationSinkImpl::composeReplacements(std::map<long long, cos::CosObject>& pending, std::set<int>& handled)
{
    if (replaced_.empty() && restored_.empty()) return core::Status{};
    const std::map<long long, int> indexOf = indexOfPages();
    const auto finish = [&](long long number, int index, cos::CosObject page) -> core::Status {
        const std::map<std::string, cos::CosObject> passed = inheritedThrough(table_, page.get("Parent"));
        if (!page.has("CropBox") && passed.count("CropBox") != 0) {
            if (const cos::CosObject* media = page.find("MediaBox")) page = AnnotationOps::withEntry(page, "CropBox", *media);
        }
        const auto rotate = passed.find("Rotate");
        page = withRotation(page, rotate == passed.end() ? 0 : PageOps::normalizeRotate(rotate->second), desiredRotation(index));
        auto current = currentPage(table_, number);
        if (!current) return current.error();
        if (withoutSpans(current.value()) == page) return core::Status{};   // the disk already says it: nothing to write
        pending.insert_or_assign(number, std::move(page));
        handled.insert(index);
        return core::Status{};
    };
    for (const auto& [number, page] : replaced_) {
        const auto at = indexOf.find(number);
        if (at == indexOf.end()) continue;   // a page the document does not have now: nothing is drawn from it
        auto base = currentPage(table_, number);
        if (!base) return base.error();
        cos::CosObject out = withoutSpans(base.value());
        for (const char* key : kDrawingKeys) out = AnnotationOps::withoutEntry(out, key);
        out = AnnotationOps::withoutEntry(out, "StructParents");
        auto drawn = graphPage(page);
        if (!drawn) return drawn.error();
        for (const cos::CosObject::Entry& entry : drawn.value().entries()) {
            for (const char* key : kDrawingKeys) {
                if (entry.key == key) out = AnnotationOps::withEntry(out, entry.key, entry.value);
            }
        }
        if (core::Status done = finish(number, at->second, std::move(out)); !done) return done;
    }
    for (const auto& [number, dictionary] : restored_) {
        const auto at = indexOf.find(number);
        if (at == indexOf.end() || replaced_.count(number) != 0) continue;
        auto current = currentPage(table_, number);
        if (!current) return current.error();
        // The dictionary it had, under the parent it has now and listing what the disk lists -- the listing is the
        // annotations' compose's, which writes it when it differs.
        // In place, key for key: the dictionary it had is written back exactly (A-24's rule for an undo).
        const cos::CosObject* annots = current.value().find("Annots");
        cos::CosObject out = annots != nullptr ? AnnotationOps::withEntry(dictionary, "Annots", withoutSpans(*annots))
                                               : AnnotationOps::withoutEntry(dictionary, "Annots");
        out = AnnotationOps::withEntry(out, "Parent", withoutSpans(current.value().get("Parent")));
        if (core::Status done = finish(number, at->second, std::move(out)); !done) return done;
    }
    return core::Status{};
}


// ==========================================================================================
// Boxes, content, labels and thumbnails (Stage 7 T9) -- the header's last section
// ==========================================================================================
// Four kinds of per-page value, each keyed by the page OBJECT so a page command carries them with no work, each set
// from a command and KEPT under its key so the restore puts back exactly what was there. Each compose writes, for every
// page in the order one of them touches, the page dictionary as it would be written anyway with these applied last --
// and nothing when that is the dictionary it already has, which is what makes an undo before a save write nothing.

namespace {

core::Error editsError(const char* key, long long detail = -1)
{
    return core::Error{core::ErrorCode::InvalidArgument, QLatin1String(key),
                       detail < 0 ? QString() : QString::number(static_cast<qlonglong>(detail))};
}

} // namespace

std::string MutationSinkImpl::pageBookName(int index) const
{
    const long long number = walk_.pages[static_cast<std::size_t>(index)].number;
    return number >= 0 ? "p" + std::to_string(number) : newPageName(number);
}

std::optional<cos::CosObject> MutationSinkImpl::baseDictionary(int index)
{
    long long number = walk_.pages[static_cast<std::size_t>(index)].number;
    if (const auto back = restored_.find(number); back != restored_.end()) return back->second;
    if (number < 0) {
        const auto made = newPages_.find(number);
        if (made == newPages_.end() || made->second.graph) return std::nullopt;   // drawn from a payload: `drawnAs_` says
        number = made->second.source;
        if (const auto back = restored_.find(number); back != restored_.end()) return back->second;
    }
    auto current = currentPage(table_, number);
    if (!current) return std::nullopt;
    return withoutSpans(current.value());
}

core::PageBoxes MutationSinkImpl::shownBoxes(int index)
{
    const long long number = walk_.pages[static_cast<std::size_t>(index)].number;
    if (const auto found = boxes_.find(number); found != boxes_.end()) return found->second;
    // A page that arrived from elsewhere, or was replaced by one, shows what it was drawn with.
    if (const auto drawn = drawnAs_.find(number); drawn != drawnAs_.end()) return core::boxesOf(drawn->second);
    if (std::optional<cos::CosObject> page = baseDictionary(index))
        return PageOps::shownBoxes(*page, inheritedThrough(table_, page->get("Parent")));
    return core::PageBoxes{core::PdfRect{core::PdfPoint{0.0, 0.0}, core::PdfSize{612.0, 792.0}}, {}, {}, {}, {}};
}

MutationSinkImpl::ThumbState MutationSinkImpl::thumbOf(int index)
{
    const long long number = walk_.pages[static_cast<std::size_t>(index)].number;
    if (const auto found = thumbs_.find(number); found != thumbs_.end()) return found->second;
    ThumbState state;
    if (number < 0 || replaced_.count(number) != 0) {
        state.keep = true;   // a page no save has written: whatever it is drawn from has (see `adopt`)
        return state;
    }
    if (std::optional<cos::CosObject> page = baseDictionary(index)) {
        if (const cos::CosObject* thumb = page->find("Thumb")) state.value = withoutSpans(*thumb);
    }
    return state;
}

core::Status MutationSinkImpl::setPageBoxes(const std::vector<int>& pages, const std::vector<core::PageBoxes>& boxes,
                                            const QString& key)
{
    if (!core::PageMap::isPageSet(pageCount(), pages) || boxes.size() != pages.size())
        return editsError("error.pdf.pageOutOfRange", static_cast<long long>(pages.size()));
    if (key.isEmpty() || boxStash_.count(key) != 0) return editsError("error.command.malformed");
    for (const core::PageBoxes& box : boxes) {
        if (box.media.size.width <= 0.0 || box.media.size.height <= 0.0) return editsError("error.pages.boxTooSmall");
    }
    std::vector<std::pair<long long, core::PageBoxes>> before;
    for (const int page : pages) before.emplace_back(walk_.pages[static_cast<std::size_t>(page)].number, shownBoxes(page));
    for (std::size_t i = 0; i < pages.size(); ++i) boxes_.insert_or_assign(before[i].first, boxes[i]);
    boxStash_.emplace(key, std::move(before));
    return core::Status{};
}

core::Status MutationSinkImpl::restorePageBoxes(const std::vector<int>& pages, const QString& key)
{
    const auto found = boxStash_.find(key);
    if (found == boxStash_.end() || found->second.size() != pages.size())
        return editsError("error.command.malformed", static_cast<long long>(pages.size()));
    // What each page SHOWED is put back as what it shows -- an override equal to what the dictionary says writes
    // nothing, and after a save writes the boxes it had.
    for (const auto& [number, shown] : found->second) boxes_.insert_or_assign(number, shown);
    boxStash_.erase(found);
    return core::Status{};
}

core::Status MutationSinkImpl::wrapPageContents(const std::vector<int>& pages, const std::vector<core::PageContentWrap>& wraps,
                                                const QString& key)
{
    if (!core::PageMap::isPageSet(pageCount(), pages) || wraps.size() != pages.size())
        return editsError("error.pdf.pageOutOfRange", static_cast<long long>(pages.size()));
    if (key.isEmpty()) return editsError("error.command.malformed");
    for (const int page : pages) {
        const long long number = walk_.pages[static_cast<std::size_t>(page)].number;
        if (const auto found = wraps_.find(number); found != wraps_.end()) {
            if (std::any_of(found->second.begin(), found->second.end(), [&key](const WrapLayer& l) { return l.id == key; }))
                return editsError("error.command.malformed", page);
        }
    }
    for (std::size_t i = 0; i < pages.size(); ++i)
        wrapsOf(pages[i]).push_back(WrapLayer{key, wraps[i], std::nullopt, std::nullopt});
    return core::Status{};
}

core::Status MutationSinkImpl::unwrapPageContents(const std::vector<int>& pages, const QString& key)
{
    if (!core::PageMap::isPageSet(pageCount(), pages)) return editsError("error.pdf.pageOutOfRange", static_cast<long long>(pages.size()));
    for (const int page : pages) {
        // Through `wrapsOf` (S7 T14): a page a save left as the file lists it is held no more, and is read again here.
        const std::vector<WrapLayer>& held = wrapsOf(page);
        if (std::none_of(held.begin(), held.end(), [&key](const WrapLayer& l) { return l.id == key; }))
            return editsError("error.command.malformed", page);
    }
    for (const int page : pages) {
        std::vector<WrapLayer>& layers = wraps_.at(walk_.pages[static_cast<std::size_t>(page)].number);
        layers.erase(std::remove_if(layers.begin(), layers.end(), [&key](const WrapLayer& l) { return l.id == key; }), layers.end());
    }
    return core::Status{};
}

// ==========================================================================================
// Decorations (Stage 7 T14, D7-7, D7-44) -- see the header
// ==========================================================================================

std::vector<MutationSinkImpl::WrapLayer>& MutationSinkImpl::wrapsOf(int index)
{
    const long long number = walk_.pages[static_cast<std::size_t>(index)].number;
    auto found = wraps_.find(number);
    if (found != wraps_.end()) return found->second;
    // THE WRAPPERS THE PAGE ALREADY HAS -- read from its contents, innermost first, each with the streams it lists.
    std::vector<WrapLayer> layers;
    if (std::optional<cos::CosObject> base = baseDictionary(index)) {
        const PageOps::ContentLayers read = PageOps::contentLayers(table_, base->get("Contents"));
        for (auto layer = read.layers.rbegin(); layer != read.layers.rend(); ++layer)
            layers.push_back(WrapLayer{layer->id, std::nullopt, std::nullopt, std::pair{layer->before, layer->after}});
    }
    return wraps_.emplace(number, std::move(layers)).first->second;
}

std::vector<MutationSinkImpl::DecorationLayer>& MutationSinkImpl::decorationsOf(int index)
{
    const long long number = walk_.pages[static_cast<std::size_t>(index)].number;
    auto found = decorations_.find(number);
    if (found != decorations_.end()) return found->second;
    // THE DECORATIONS THE PAGE ALREADY HAS: behind ones first, each with the stream that paints it and its form.
    std::vector<DecorationLayer> layers;
    if (std::optional<cos::CosObject> base = baseDictionary(index)) {
        const PageOps::ContentLayers read = PageOps::contentLayers(table_, base->get("Contents"));
        const cos::CosObject resources = base->get("Resources");
        const auto add = [&](const PageOps::ContentLayers::Decoration& d, bool behind) {
            DecorationLayer layer{d.id, d.kind, behind, nullptr, d.stream, DecorationOps::formOf(table_, resources, d.id), std::nullopt};
            layers.push_back(std::move(layer));
        };
        for (const PageOps::ContentLayers::Decoration& d : read.behind) add(d, true);
        for (const PageOps::ContentLayers::Decoration& d : read.front) add(d, false);
    }
    return decorations_.emplace(number, std::move(layers)).first->second;
}

core::Status MutationSinkImpl::addPageDecorations(const std::vector<int>& pages, const std::vector<core::PageDecoration>& decorations,
                                                  const QString& key)
{
    if (!core::PageMap::isPageSet(pageCount(), pages) || decorations.size() != pages.size())
        return editsError("error.pdf.pageOutOfRange", static_cast<long long>(pages.size()));
    if (key.isEmpty()) return editsError("error.command.malformed");
    for (const int page : pages) {
        const long long number = walk_.pages[static_cast<std::size_t>(page)].number;
        const auto decs = decorations_.find(number);
        const auto wraps = wraps_.find(number);
        if ((decs != decorations_.end()
             && std::any_of(decs->second.begin(), decs->second.end(), [&key](const DecorationLayer& l) { return l.id == key; }))
            || (wraps != wraps_.end()
                && std::any_of(wraps->second.begin(), wraps->second.end(), [&key](const WrapLayer& l) { return l.id == key; })))
            return editsError("error.command.malformed", page);
    }
    // S7 T15 (D7-45): A WATERMARK KEEPING ANOTHER'S PICTURE draws it as that one does -- its bytes where it carries them,
    // else the object it paints on disk, by reference -- found before anything changes, so a refusal changes nothing.
    std::map<QString, KeptSource> kept;
    for (const core::PageDecoration& decoration : decorations) {
        if (!decoration.watermark || decoration.watermark->keepSourceOf.isEmpty()) continue;
        const QString& of = decoration.watermark->keepSourceOf;
        if (kept.count(of) != 0) continue;
        std::optional<KeptSource> found = sourceOf(of);
        const bool sameKind = found && (!found->drawing || (found->drawing->watermark && found->drawing->watermark->source == decoration.watermark->source));
        if (!found || !sameKind) return editsError("error.decorate.sourceGone", static_cast<long long>(pages.size()));
        kept.emplace(of, std::move(*found));
    }
    for (std::size_t i = 0; i < pages.size(); ++i) {
        core::PageDecoration decoration = decorations[i];
        std::optional<cos::CosObject> source;
        if (decoration.watermark && !decoration.watermark->keepSourceOf.isEmpty()) {
            const KeptSource& from = kept.at(decoration.watermark->keepSourceOf);
            if (from.drawing) {
                decoration.watermark->image = from.drawing->watermark->image;
                decoration.watermark->page = from.drawing->watermark->page;
            } else {
                source = from.object;
            }
        }
        std::vector<DecorationLayer>& layers = decorationsOf(pages[i]);
        DecorationLayer layer{key, decoration.kind, decoration.behind, std::make_shared<const core::PageDecoration>(decoration),
                              std::nullopt, std::nullopt, source};
        if (decoration.behind) {
            // Above every decoration already behind, and still behind the content.
            const auto firstFront = std::find_if(layers.begin(), layers.end(), [](const DecorationLayer& l) { return !l.behind; });
            layers.insert(firstFront, std::move(layer));
        } else {
            layers.push_back(std::move(layer));
        }
        if (decoration.wrap) wrapsOf(pages[i]).push_back(WrapLayer{key, decoration.wrap, decoration.kind, std::nullopt});
    }
    // S8 T6 (D8-11): a flatten that bakes widgets takes their fields out of the form -- the tree as it was kept once.
    std::set<long long> widgets;
    for (const core::PageDecoration& decoration : decorations) {
        if (!decoration.flatten) continue;
        for (const core::Annotation& annotation : decoration.flatten->annotations) {
            if (annotation.subtype == core::AnnotationSubtype::Widget && annotation.id.kind == core::AnnotationId::Kind::Object)
                widgets.insert(annotation.id.object);
        }
    }
    if (!widgets.empty()) {
        captureFormLedger();
        flattenedWidgets_[key] = std::move(widgets);
    }
    return core::Status{};
}

core::Status MutationSinkImpl::removePageDecorations(const std::vector<int>& pages, const QString& key)
{
    if (!core::PageMap::isPageSet(pageCount(), pages)) return editsError("error.pdf.pageOutOfRange", static_cast<long long>(pages.size()));
    for (const int page : pages) {
        // Through `decorationsOf`: a page a save left as the file lists it is held no more, and is read again here.
        const std::vector<DecorationLayer>& held = decorationsOf(page);
        if (std::none_of(held.begin(), held.end(), [&key](const DecorationLayer& l) { return l.id == key; }))
            return editsError("error.command.malformed", page);
    }
    for (const int page : pages) {
        const long long number = walk_.pages[static_cast<std::size_t>(page)].number;
        std::vector<DecorationLayer>& layers = decorations_.at(number);
        layers.erase(std::remove_if(layers.begin(), layers.end(), [&key](const DecorationLayer& l) { return l.id == key; }), layers.end());
        std::vector<WrapLayer>& w = wrapsOf(page);
        w.erase(std::remove_if(w.begin(), w.end(), [&key](const WrapLayer& l) { return l.id == key; }), w.end());
    }
    flattenedWidgets_.erase(key);   // S8 T6: its fields back in the form
    return core::Status{};
}

core::Result<std::vector<int>> MutationSinkImpl::takeDecorations(core::DecorationKind kind, const QString& key,
                                                                  const std::vector<QString>& only)
{
    if (key.isEmpty() || decorationStash_.count(key) != 0) return editsError("error.command.malformed");
    // S7 T15: of `kind`, and -- when ids are named -- one of them.
    const std::set<QString> named(only.begin(), only.end());
    const auto chosen = [&](core::DecorationKind k, const QString& id) { return k == kind && (named.empty() || named.count(id) != 0); };
    std::vector<int> pages;
    std::vector<TakenDecorations> taken;
    for (int index = 0; index < pageCount(); ++index) {
        const long long number = walk_.pages[static_cast<std::size_t>(index)].number;
        // Whether the page draws one of `kind` -- asked of its contents only where no command has touched it, so a page
        // of a 900-page document that carries none costs one read of its `/Contents`.
        bool has = false;
        if (const auto held = decorations_.find(number); held != decorations_.end()) {
            has = std::any_of(held->second.begin(), held->second.end(), [&](const DecorationLayer& l) { return chosen(l.kind, l.id); });
        } else if (std::optional<cos::CosObject> base = baseDictionary(index)) {
            const PageOps::ContentLayers read = PageOps::contentLayers(table_, base->get("Contents"));
            const auto ofKind = [&](const PageOps::ContentLayers::Decoration& d) { return chosen(d.kind, d.id); };
            has = std::any_of(read.behind.begin(), read.behind.end(), ofKind) || std::any_of(read.front.begin(), read.front.end(), ofKind);
        }
        if (!has) continue;
        // WHAT THE PAGE DRAWS, AS IT STANDS -- read from its contents where the sink holds nothing (a save that left the page
        // as the file lists it lets it go, `adopt`), so the undo puts these very layers back even after a LATER save has
        // taken them out of the file. Found by `tst_decoration`'s undo-after-save case once `adopt` began letting pages go.
        TakenDecorations was{number, decorationsOf(index), wrapsOf(index)};
        std::vector<DecorationLayer>& layers = decorationsOf(index);
        std::set<QString> ids;
        for (const DecorationLayer& layer : layers) {
            if (chosen(layer.kind, layer.id)) ids.insert(layer.id);
        }
        layers.erase(std::remove_if(layers.begin(), layers.end(), [&](const DecorationLayer& l) { return chosen(l.kind, l.id); }), layers.end());
        std::vector<WrapLayer>& wraps = wrapsOf(index);
        wraps.erase(std::remove_if(wraps.begin(), wraps.end(), [&ids](const WrapLayer& l) { return ids.count(l.id) != 0; }), wraps.end());
        pages.push_back(index);
        taken.push_back(std::move(was));
    }
    if (!pages.empty()) decorationStash_.emplace(key, std::move(taken));
    return pages;
}

core::Status MutationSinkImpl::restoreDecorations(const QString& key)
{
    const auto found = decorationStash_.find(key);
    if (found == decorationStash_.end()) return editsError("error.command.malformed");
    for (TakenDecorations& was : found->second) {
        if (was.decorations) decorations_.insert_or_assign(was.page, std::move(*was.decorations));
        else decorations_.erase(was.page);
        if (was.wraps) wraps_.insert_or_assign(was.page, std::move(*was.wraps));
        else wraps_.erase(was.page);
    }
    decorationStash_.erase(found);
    return core::Status{};
}

std::vector<std::optional<MutationSinkImpl::DecorationIds>> MutationSinkImpl::drawnDecorations() const
{
    std::vector<std::optional<DecorationIds>> out;
    out.reserve(walk_.pages.size());
    for (const PageEntry& page : walk_.pages) {
        const auto found = decorations_.find(page.number);
        if (found == decorations_.end()) {
            out.emplace_back();
            continue;
        }
        DecorationIds ids;
        for (const DecorationLayer& layer : found->second) (layer.behind ? ids.behind : ids.front).push_back(layer.id);
        out.push_back(std::move(ids));
    }
    return out;
}

// ---- Watermarks (Stage 7 T15, D7-45) -- see `core/backend.h` ----------------------------------------------------------

namespace {

// `value` resolved through `table` when it is a reference; its spans cleared.
cos::CosObject resolvedThrough(cos::XrefTable& table, const cos::CosObject& value)
{
    if (!value.isReference()) return value;
    auto fetched = table.fetch(value.reference().number);
    if (!fetched) return cos::CosObject::makeNull();
    cos::CosObject out = fetched.value().object;
    out.clearSpansRecursively();
    return out;
}

// What a watermark's form on disk paints: its `/RawPageSrc`, as written (a reference).
std::optional<cos::CosObject> paintedSource(cos::XrefTable& table, const cos::CosObject& form)
{
    const cos::CosObject dictionary = resolvedThrough(table, form);
    if (!dictionary.isStream() && !dictionary.isDictionary()) return std::nullopt;
    const cos::CosObject resources = resolvedThrough(table, dictionary.get("Resources"));
    const cos::CosObject xobjects = resolvedThrough(table, resources.get("XObject"));
    const cos::CosObject* source = xobjects.find(DecorationOps::kSourceResource);
    if (source == nullptr || !source->isReference()) return std::nullopt;
    return *source;
}

} // namespace

std::vector<MutationSinkImpl::ListedDecoration> MutationSinkImpl::decorationsListed(int index, core::DecorationKind kind)
{
    std::vector<ListedDecoration> out;
    const auto fromForm = [&](const QString& id, const std::optional<cos::CosObject>& form) {
        ListedDecoration listed{id, std::nullopt, std::nullopt};
        if (form) {
            const cos::CosObject dictionary = resolvedThrough(table_, *form);
            listed.spec = DecorationOps::recordedSpec(dictionary);
            if (const cos::CosObject* group = dictionary.find("OC"); group != nullptr && group->isReference()) listed.group = *group;
        }
        return listed;
    };
    const long long number = walk_.pages[static_cast<std::size_t>(index)].number;
    if (const auto held = decorations_.find(number); held != decorations_.end()) {
        for (const DecorationLayer& layer : held->second) {
            if (layer.kind != kind) continue;
            if (layer.drawing) {
                ListedDecoration listed{layer.id, std::nullopt, std::nullopt};
                if (layer.drawing->watermark) {
                    listed.spec = layer.drawing->watermark->spec;
                    if (const auto made = composedGroups_.find(layer.id); made != composedGroups_.end())
                        listed.group = cos::CosObject::makeReference(made->second.number, made->second.generation);
                }
                out.push_back(std::move(listed));
            } else {
                out.push_back(fromForm(layer.id, layer.form));
            }
        }
        return out;
    }
    const std::optional<cos::CosObject> base = baseDictionary(index);
    if (!base) return out;
    const PageOps::ContentLayers read = PageOps::contentLayers(table_, base->get("Contents"));
    for (const auto* side : {&read.behind, &read.front}) {
        for (const PageOps::ContentLayers::Decoration& d : *side) {
            if (d.kind == kind) out.push_back(fromForm(d.id, DecorationOps::formOf(table_, base->get("Resources"), d.id)));
        }
    }
    return out;
}

const std::vector<MutationSinkImpl::ListedDecoration>& MutationSinkImpl::watermarksListed(int index)
{
    const long long number = walk_.pages[static_cast<std::size_t>(index)].number;
    // Held, new, or put back by an undo: what it draws is the sink's, not the file's -- read again.
    if (number < 0 || decorations_.count(number) != 0 || restored_.count(number) != 0) {
        listedScratch_ = decorationsListed(index, core::DecorationKind::Watermark);
        return listedScratch_;
    }
    auto found = diskWatermarks_.find(number);
    if (found == diskWatermarks_.end())
        found = diskWatermarks_.emplace(number, decorationsListed(index, core::DecorationKind::Watermark)).first;
    return found->second;
}

std::vector<core::DecorationEntry> MutationSinkImpl::listDecorations(core::DecorationKind kind)
{
    std::vector<core::DecorationEntry> out;
    std::map<QString, std::size_t> at;
    for (int index = 0; index < pageCount(); ++index) {
        for (ListedDecoration& listed : decorationsListed(index, kind)) {
            auto found = at.find(listed.id);
            if (found == at.end()) {
                found = at.emplace(listed.id, out.size()).first;
                out.push_back(core::DecorationEntry{listed.id, kind, {}, listed.spec.value_or(QJsonObject())});
            }
            out[found->second].pages.push_back(index);
        }
    }
    return out;
}

std::optional<MutationSinkImpl::KeptSource> MutationSinkImpl::sourceOf(const QString& id)
{
    const auto fromLayer = [this](const DecorationLayer& layer) -> std::optional<KeptSource> {
        if (layer.kind != core::DecorationKind::Watermark) return std::nullopt;
        if (layer.drawing && layer.drawing->watermark) {
            const core::WatermarkDrawing& w = *layer.drawing->watermark;
            if (!w.image.isEmpty() || !w.page.isEmpty()) return KeptSource{layer.drawing, std::nullopt};
            if (layer.source) return KeptSource{nullptr, layer.source};
            return std::nullopt;
        }
        if (layer.form) {
            if (std::optional<cos::CosObject> painted = paintedSource(table_, *layer.form)) return KeptSource{nullptr, painted};
        }
        return std::nullopt;
    };
    const auto search = [&](const std::vector<DecorationLayer>& layers) -> std::optional<KeptSource> {
        for (const DecorationLayer& layer : layers) {
            if (layer.id != id) continue;
            if (std::optional<KeptSource> found = fromLayer(layer)) return found;
        }
        return std::nullopt;
    };
    for (const auto& [number, layers] : decorations_) {
        if (std::optional<KeptSource> found = search(layers)) return found;
    }
    for (const auto& [key, pages] : decorationStash_) {
        for (const TakenDecorations& taken : pages) {
            if (!taken.decorations) continue;
            if (std::optional<KeptSource> found = search(*taken.decorations)) return found;
        }
    }
    // On a page no command has touched: read from its contents.
    for (int index = 0; index < pageCount(); ++index) {
        if (decorations_.count(walk_.pages[static_cast<std::size_t>(index)].number) != 0) continue;
        const std::optional<cos::CosObject> base = baseDictionary(index);
        if (!base) continue;
        const PageOps::ContentLayers read = PageOps::contentLayers(table_, base->get("Contents"));
        for (const auto* side : {&read.behind, &read.front}) {
            for (const PageOps::ContentLayers::Decoration& d : *side) {
                if (d.id != id || d.kind != core::DecorationKind::Watermark) continue;
                if (std::optional<cos::CosObject> form = DecorationOps::formOf(table_, base->get("Resources"), d.id)) {
                    if (std::optional<cos::CosObject> painted = paintedSource(table_, *form)) return KeptSource{nullptr, painted};
                }
            }
        }
    }
    return std::nullopt;
}

core::Status MutationSinkImpl::composeWatermarkGroups(std::map<long long, cos::CosObject>& pending)
{
    const cos::CosObject& root = table_.trailer().get("Root");
    if (!root.isReference()) return core::Status{};
    const long long catalogNumber = root.reference().number;
    cos::CosObject catalog;
    if (const auto composed = pending.find(catalogNumber); composed != pending.end()) {
        catalog = composed->second;
    } else {
        auto current = table_.fetch(catalogNumber);
        if (!current || !current.value().object.isDictionary()) return core::Status{};
        catalog = withoutSpans(current.value().object);
    }
    const cos::CosObject* held = catalog.find("OCProperties");
    std::optional<long long> holder;
    cos::CosObject properties = cos::CosObject::makeDictionary({});
    if (held != nullptr && held->isReference()) {
        holder = held->reference().number;
        if (auto it = pending.find(*holder); it != pending.end()) properties = it->second;
        else if (auto fetched = table_.fetch(*holder); fetched && fetched.value().object.isDictionary()) properties = withoutSpans(fetched.value().object);
    } else if (held != nullptr && held->isDictionary()) {
        properties = *held;
    }
    const cos::CosObject listedGroups = resolvedThrough(table_, properties.get("OCGs"));
    // OURS LISTED NOW: each group the list names that carries a watermark's mark.
    std::set<long long> ours;
    for (const cos::CosObject& item : listedGroups.items()) {
        if (!item.isReference()) continue;
        if (DecorationOps::markedId(resolvedThrough(table_, item))) ours.insert(item.reference().number);
    }
    // Nothing of ours listed and no watermark held that may name a group -- a new one with one, or one on disk a command
    // put back (a removal undone after a save) -- so no page can draw a group of ours: nothing to read.
    bool anyHeld = false;
    for (const auto& [number, layers] : decorations_) {
        anyHeld = anyHeld || std::any_of(layers.begin(), layers.end(), [](const DecorationLayer& l) {
                      if (l.kind != core::DecorationKind::Watermark) return false;
                      if (l.drawing && l.drawing->watermark) return l.drawing->watermark->usage != core::WatermarkUsage::Always;
                      return true;
                  });
    }
    if (ours.empty() && !anyHeld) return core::Status{};

    // EVERY GROUP A PAGE DRAWS NOW, in the order the pages first name them.
    std::vector<cos::CosObject> live;
    std::set<long long> liveNumbers;
    for (int index = 0; index < pageCount(); ++index) {
        for (const ListedDecoration& listed : watermarksListed(index)) {
            if (listed.group && listed.group->isReference() && liveNumbers.insert(listed.group->reference().number).second)
                live.push_back(*listed.group);
        }
    }
    std::set<long long> gone;
    for (const long long number : ours) {
        if (liveNumbers.count(number) == 0) gone.insert(number);
    }
    const std::set<long long> listed = groupsIn(listedGroups);
    std::vector<cos::CosObject> added;
    for (const cos::CosObject& group : live) {
        if (listed.count(group.reference().number) == 0) added.push_back(group);
    }
    if (gone.empty() && added.empty()) return core::Status{};

    // OUT: ours no page draws, from `/OCGs` and `/D /AS` -- the only lists ours are ever put in. IN: each new one, its two
    // usage applications appended. Nothing else of the document's is touched (§3.8: removal gives back what was there).
    std::vector<cos::CosObject> groups;
    for (const cos::CosObject& item : listedGroups.items()) {
        if (!(item.isReference() && gone.count(item.reference().number) != 0)) groups.push_back(item);
    }
    for (const cos::CosObject& group : added) groups.push_back(group);
    const bool hadDefaults = properties.find("D") != nullptr;
    cos::CosObject defaults = resolvedThrough(table_, properties.get("D"));
    if (!defaults.isDictionary()) defaults = cos::CosObject::makeDictionary({});
    const bool hadUsage = defaults.find("AS") != nullptr;
    std::vector<cos::CosObject> usage;
    const cos::CosObject applications = resolvedThrough(table_, defaults.get("AS"));
    for (const cos::CosObject& entry : applications.items()) {
        cos::CosObject application = resolvedThrough(table_, entry);
        if (!application.isDictionary()) {
            usage.push_back(entry);
            continue;
        }
        const cos::CosObject members = resolvedThrough(table_, application.get("OCGs"));
        std::vector<cos::CosObject> kept;
        bool removed = false;
        for (const cos::CosObject& item : members.items()) {
            if (item.isReference() && gone.count(item.reference().number) != 0) removed = true;
            else kept.push_back(item);
        }
        if (!removed) usage.push_back(entry);
        else if (!kept.empty()) usage.push_back(AnnotationOps::withEntry(application, "OCGs", cos::CosObject::makeArray(std::move(kept))));
    }
    for (const cos::CosObject& group : added) {
        for (const char* event : {"View", "Print"}) {
            usage.push_back(cos::CosObject::makeDictionary({{"Event", cos::CosObject::makeName(event)},
                                                            {"OCGs", cos::CosObject::makeArray({group})},
                                                            {"Category", cos::CosObject::makeArray({cos::CosObject::makeName(event)})}}));
        }
    }
    if (groups.empty() && held == nullptr) return core::Status{};
    if (groups.empty() && listed.size() == ours.size()) {
        // ONLY OURS WERE LISTED, and none is drawn: the `/OCProperties` this sink made is taken away whole.
        pending.insert_or_assign(catalogNumber, AnnotationOps::withoutEntry(catalog, "OCProperties"));
        return core::Status{};
    }
    cos::CosObject newDefaults = defaults;
    if (!usage.empty()) newDefaults = AnnotationOps::withEntry(newDefaults, "AS", cos::CosObject::makeArray(std::move(usage)));
    else if (hadUsage) newDefaults = AnnotationOps::withoutEntry(newDefaults, "AS");
    if (held == nullptr) {
        // MADE HERE: ours hidden from a reader's layers panel by an empty `/Order`.
        newDefaults = AnnotationOps::withEntry(newDefaults, "Order", cos::CosObject::makeArray({}));
    }
    cos::CosObject out = AnnotationOps::withEntry(properties, "OCGs", cos::CosObject::makeArray(std::move(groups)));
    if (const cos::CosObject& d = properties.get("D"); d.isReference()) {
        pending.insert_or_assign(d.reference().number, std::move(newDefaults));
    } else if (hadDefaults || !newDefaults.entries().empty()) {
        out = AnnotationOps::withEntry(out, "D", std::move(newDefaults));
    }
    if (holder) pending.insert_or_assign(*holder, std::move(out));
    else pending.insert_or_assign(catalogNumber, AnnotationOps::withEntry(catalog, "OCProperties", std::move(out)));
    return core::Status{};
}

core::Result<const MutationSinkImpl::ComposedText*> MutationSinkImpl::composedText(const QString& id, AppearanceObjects& shared)
{
    if (const auto made = composedText_.find(id); made != composedText_.end()) return &made->second;
    // Every page's lines of this decoration, so its fonts hold every glyph any page shows (D8c-6).
    ComposedText text;
    text.writer = std::make_unique<TypedTextWriter>(TypedTextWriter::Order::ByFace);
    for (const auto& [number, layers] : decorations_) {
        for (const DecorationLayer& layer : layers) {
            if (layer.id != id || !layer.drawing || layer.drawing->watermark || layer.drawing->flatten) continue;
            if (core::Status used = DecorationOps::useLines(*text.writer, layer.drawing->lines); !used) return used.error();
        }
    }
    text.fonts = text.writer->fonts(shared);
    if (text.writer->error()) return *text.writer->error();
    return &composedText_.emplace(id, std::move(text)).first->second;
}

core::Status MutationSinkImpl::composeContentLayers(int index, cos::CosObject& page, cos::ObjectDelta& delta, AppearanceObjects& shared)
{
    const long long number = walk_.pages[static_cast<std::size_t>(index)].number;
    const cos::CosObject contents = page.get("Contents");
    const PageOps::ContentLayers read = PageOps::contentLayers(table_, contents);

    // WHAT IT LISTS, and what it should: wrappers outermost first, decorations behind and in front in order.
    std::vector<QString> haveWraps;
    for (const PageOps::ContentLayers::Layer& layer : read.layers) haveWraps.push_back(layer.id);
    std::vector<QString> haveBehind;
    std::vector<QString> haveFront;
    for (const auto& d : read.behind) haveBehind.push_back(d.id);
    for (const auto& d : read.front) haveFront.push_back(d.id);

    const auto wraps = wraps_.find(number);
    const auto decorated = decorations_.find(number);
    std::vector<const WrapLayer*> wantWraps;   // outermost first
    if (wraps != wraps_.end()) {
        for (auto layer = wraps->second.rbegin(); layer != wraps->second.rend(); ++layer) wantWraps.push_back(&*layer);
    }
    std::vector<const DecorationLayer*> wantBehind;
    std::vector<const DecorationLayer*> wantFront;
    if (decorated != decorations_.end()) {
        for (const DecorationLayer& layer : decorated->second) (layer.behind ? wantBehind : wantFront).push_back(&layer);
    }
    const auto ids = [](const auto& layers) {
        std::vector<QString> out;
        for (const auto* layer : layers) out.push_back(layer->id);
        return out;
    };
    const std::vector<QString> wrapIds = wraps != wraps_.end() ? ids(wantWraps) : haveWraps;
    const std::vector<QString> behindIds = decorated != decorations_.end() ? ids(wantBehind) : haveBehind;
    const std::vector<QString> frontIds = decorated != decorations_.end() ? ids(wantFront) : haveFront;
    const bool decorationsDiffer = behindIds != haveBehind || frontIds != haveFront;
    if (wrapIds == haveWraps && !decorationsDiffer) return core::Status{};   // the contents already list them

    const bool decoratedNow = !read.behind.empty() || !read.front.empty();
    const bool layeredNow = decoratedNow || !read.layers.empty();
    const std::string book = pageBookName(index);

    // THE FORMS, before `/Resources` is written over: each decoration's, as its page names it now, or new.
    std::vector<std::pair<std::string, cos::CosObject>> forms;
    std::map<QString, cos::CosObject> streams;   // each decoration's painting stream, by id
    std::optional<core::Error> failure;          // S7 T15: a watermark's source this compose cannot write
    const auto place = [&](const PageOps::ContentLayers::Decoration* onDisk, const DecorationLayer* layer) -> bool {
        if (onDisk) {
            streams.emplace(layer ? layer->id : onDisk->id, onDisk->stream);
            if (std::optional<cos::CosObject> form = DecorationOps::formOf(table_, page.get("Resources"), onDisk->id))
                forms.emplace_back(DecorationOps::resourceName(onDisk->id), *form);
            else if (layer && layer->form)
                forms.emplace_back(DecorationOps::resourceName(layer->id), *layer->form);
            return true;
        }
        if (layer->stream && layer->form) {   // taken out, saved, and put back: the very streams it had
            streams.emplace(layer->id, *layer->stream);
            forms.emplace_back(DecorationOps::resourceName(layer->id), *layer->form);
            return true;
        }
        if (!layer->drawing) return false;   // on disk once, and no longer listed or remembered: nothing to list
        const std::string name = "dec:" + layer->id.toStdString() + ":" + book;
        long long form = 0;
        if (const std::optional<core::WatermarkDrawing>& w = layer->drawing->watermark) {
            // S7 T15 (D7-45): the source written once a compose (or kept, by reference), the group once a compose.
            cos::CosObject source;
            if (layer->source) {
                source = *layer->source;
            } else {
                core::Result<cos::CosRef> written = DecorationOps::watermarkSource(*w, layer->id, shared);
                if (!written) {
                    failure = written.error();
                    return false;
                }
                source = cos::CosObject::makeReference(written.value().number, written.value().generation);
            }
            std::optional<cos::CosObject> group;
            if (w->usage != core::WatermarkUsage::Always) {
                auto made = composedGroups_.find(layer->id);
                if (made == composedGroups_.end()) {
                    const long long written = delta.add("wmocg:" + layer->id.toStdString(), DecorationOps::groupDictionary(layer->id, w->usage));
                    made = composedGroups_.emplace(layer->id, cos::CosRef{written, 0}).first;
                }
                group = cos::CosObject::makeReference(made->second.number, made->second.generation);
            }
            form = delta.add(name + ":form", DecorationOps::watermarkFormDictionary(*layer->drawing, layer->id, source, group),
                             DecorationOps::watermarkContent(*w));
        } else if (layer->drawing->flatten) {
            // S8 T6 (D8-11): each baked annotation's own appearance, placed as a reader places it.
            auto built = flattenForm(*layer->drawing, layer->id, delta, shared, name);
            if (!built) {
                failure = built.error();
                return false;
            }
            form = delta.add(name + ":form", std::move(built.value().first), std::move(built.value().second));
        } else {
            core::Result<const ComposedText*> text = composedText(layer->id, shared);
            if (!text) {
                failure = text.error();
                return false;
            }
            const cos::CosObject formDictionary = DecorationOps::formDictionary(*layer->drawing, layer->id, text.value()->fonts);
            form = delta.add(name + ":form", formDictionary, DecorationOps::formContent(*layer->drawing, *text.value()->writer));
        }
        const cos::CosObject marked = DecorationOps::markedDictionary(layer->id, layer->kind, layer->behind);
        std::vector<cos::CosObject::Entry> entries(marked.entries().begin(), marked.entries().end());
        const long long paint = delta.add(name + ":draw", cos::CosObject::makeStream(std::move(entries), cos::CosStreamData{}),
                                          DecorationOps::drawContent(*layer->drawing, layer->id));
        streams.emplace(layer->id, cos::CosObject::makeReference(paint, 0));
        forms.emplace_back(DecorationOps::resourceName(layer->id), cos::CosObject::makeReference(form, 0));
        return true;
    };
    std::map<QString, const PageOps::ContentLayers::Decoration*> decorationsOnDisk;
    for (const auto& d : read.behind) decorationsOnDisk.emplace(d.id, &d);
    for (const auto& d : read.front) decorationsOnDisk.emplace(d.id, &d);
    std::vector<QString> behindListed;
    std::vector<QString> frontListed;
    if (decorated != decorations_.end()) {
        for (const DecorationLayer& layer : decorated->second) {
            const auto disk = decorationsOnDisk.find(layer.id);
            if (place(disk != decorationsOnDisk.end() ? disk->second : nullptr, &layer)) (layer.behind ? behindListed : frontListed).push_back(layer.id);
        }
    } else {
        for (const auto& d : read.behind) {
            place(&d, nullptr);
            behindListed.push_back(d.id);
        }
        for (const auto& d : read.front) {
            place(&d, nullptr);
            frontListed.push_back(d.id);
        }
    }
    if (failure) return *failure;

    // THE WRAPPERS: as listed, remembered, or new.
    std::map<QString, const PageOps::ContentLayers::Layer*> wrapsOnDisk;
    for (const PageOps::ContentLayers::Layer& layer : read.layers) wrapsOnDisk.emplace(layer.id, &layer);
    std::vector<cos::CosObject> before;
    std::vector<cos::CosObject> after;
    if (wraps != wraps_.end()) {
        for (const WrapLayer* layer : wantWraps) {   // outermost first
            cos::CosObject front;
            cos::CosObject back;
            if (const auto disk = wrapsOnDisk.find(layer->id); disk != wrapsOnDisk.end()) {
                front = disk->second->before;
                back = disk->second->after;
            } else if (layer->listed) {
                front = layer->listed->first;
                back = layer->listed->second;
            } else if (layer->wrap) {
                const std::string name = "wrap:" + layer->id.toStdString() + ":" + book;
                const cos::CosObject marked =
                    layer->kind ? PageOps::wrapDictionary(layer->id, *layer->kind) : PageOps::wrapDictionary(layer->id);
                std::vector<cos::CosObject::Entry> entries(marked.entries().begin(), marked.entries().end());
                front = cos::CosObject::makeReference(
                    delta.add(name + ":q", cos::CosObject::makeStream(entries, cos::CosStreamData{}), PageOps::wrapPrefix(*layer->wrap)), 0);
                back = cos::CosObject::makeReference(
                    delta.add(name + ":Q", cos::CosObject::makeStream(entries, cos::CosStreamData{}), PageOps::wrapSuffix()), 0);
            } else {
                continue;   // a wrapper on disk that the contents no longer hold: nothing to list
            }
            before.push_back(std::move(front));
            after.insert(after.begin(), std::move(back));
        }
    } else {
        for (const PageOps::ContentLayers::Layer& layer : read.layers) {
            before.push_back(layer.before);
            after.insert(after.begin(), layer.after);
        }
    }

    std::vector<cos::CosObject> items;
    for (const QString& id : behindListed) items.push_back(streams.at(id));
    items.insert(items.end(), before.begin(), before.end());
    items.insert(items.end(), read.content.begin(), read.content.end());
    items.insert(items.end(), after.begin(), after.end());
    for (const QString& id : frontListed) items.push_back(streams.at(id));

    // `/Contents`: the record of a value a list cannot put back -- a reference to an ARRAY object -- kept while the page
    // is layered, and written back with the last layer gone (`DecorationOps`).
    std::optional<cos::CosObject> contentsRecord;
    if (layeredNow) {
        if (const cos::CosObject* record = page.find(DecorationOps::kContentsRecord)) contentsRecord = *record;
    } else if (contents.isReference()) {
        auto target = table_.fetch(contents.reference().number);
        if (target && target.value().object.isArray()) contentsRecord = contents;
    }
    const bool layeredAfter = !behindListed.empty() || !frontListed.empty() || !before.empty();
    if (!layeredAfter && contentsRecord) {
        page = AnnotationOps::withEntry(page, "Contents", *contentsRecord);
    } else if (items.size() == 1 && items.front().isReference() && !layeredAfter) {
        // NO LAYER LEFT around a single stream: written as the one reference -- the form most files use. (S7 T15: a lone
        // decoration BEHIND a page with no content of its own is still a list, or nothing could find it by its mark.)
        page = AnnotationOps::withEntry(page, "Contents", items.front());
    } else if (items.empty()) {
        page = AnnotationOps::withoutEntry(page, "Contents");
    } else {
        page = AnnotationOps::withEntry(page, "Contents", cos::CosObject::makeArray(std::move(items)));
    }
    if (layeredAfter && contentsRecord) page = AnnotationOps::withEntry(page, DecorationOps::kContentsRecord, *contentsRecord);
    else page = AnnotationOps::withoutEntry(page, DecorationOps::kContentsRecord);

    // `/Resources`, through its record, only where the decorations changed.
    if (decorationsDiffer || behindListed != haveBehind || frontListed != haveFront) {
        std::optional<cos::CosObject> base;   // the page's own `/Resources` as it had it; none: it had none
        const cos::CosObject* record = page.find(DecorationOps::kResourcesRecord);
        if (decoratedNow && record) {
            if (!(record->isName() && record->text() == DecorationOps::kAbsent)) base = *record;
        } else if (const cos::CosObject* own = page.find("Resources")) {
            base = *own;
        }
        if (forms.empty()) {
            page = base ? AnnotationOps::withEntry(page, "Resources", *base) : AnnotationOps::withoutEntry(page, "Resources");
            page = AnnotationOps::withoutEntry(page, DecorationOps::kResourcesRecord);
        } else {
            cos::CosObject effective = base ? *base : cos::CosObject();
            if (!base) {
                const std::map<std::string, cos::CosObject> inherited = inheritedThrough(table_, page.get("Parent"));
                if (const auto found = inherited.find("Resources"); found != inherited.end()) effective = found->second;
            }
            if (effective.isReference()) {
                auto fetched = table_.fetch(effective.reference().number);
                effective = fetched ? withoutSpans(fetched.value().object) : cos::CosObject();
            }
            page = AnnotationOps::withEntry(page, "Resources", DecorationOps::decoratedResources(table_, effective, forms));
            page = AnnotationOps::withEntry(page, DecorationOps::kResourcesRecord,
                                            base ? *base : cos::CosObject::makeName(DecorationOps::kAbsent));
        }
    }
    return core::Status{};
}

core::Result<std::vector<QString>> MutationSinkImpl::setPageLabels(const std::vector<int>& pages,
                                                                   const std::vector<core::PageLabelSpec>& labels, const QString& key)
{
    if (!core::PageMap::isPageSet(pageCount(), pages) || labels.size() != pages.size())
        return editsError("error.pdf.pageOutOfRange", static_cast<long long>(pages.size()));
    if (key.isEmpty() || labelStash_.count(key) != 0) return editsError("error.command.malformed");
    for (const core::PageLabelSpec& label : labels) {
        if (label.value < 1) return editsError("error.command.malformed", label.value);
    }
    labelStash_.emplace(key, labels_);
    if (labels_.empty()) {
        // A DOCUMENT WITH NO LABELS: every page is numbered as a reader numbers it -- its own number -- before these.
        labels_.resize(walk_.pages.size());
        for (std::size_t page = 0; page < labels_.size(); ++page)
            labels_[page] = PageLabelRange{"D", std::nullopt, static_cast<long long>(page) + 1};
    }
    for (std::size_t i = 0; i < pages.size(); ++i) labels_[static_cast<std::size_t>(pages[i])] = PageOps::labelRange(labels[i]);
    // A LABEL WITH NO NUMBER counts nothing, but a reader counts it within its range all the same (`readLabels`): each
    // such page is numbered as the range that will be written numbers it, so what is composed is what reads back.
    for (std::size_t page = 0; page < labels_.size(); ++page) {
        PageLabelRange& label = labels_[page];
        if (!label.style.empty()) continue;
        const bool continues = page > 0 && labels_[page - 1].style.empty() && labels_[page - 1].prefix == label.prefix;
        label.value = continues ? labels_[page - 1].value + 1 : 1;
    }
    labelsTouched_ = true;
    std::vector<QString> out;
    for (int page = 0; page < pageCount(); ++page) out.push_back(pageLabel(page));
    return out;
}

core::Result<std::vector<QString>> MutationSinkImpl::restorePageLabels(const QString& key)
{
    const auto found = labelStash_.find(key);
    if (found == labelStash_.end() || (!found->second.empty() && found->second.size() != walk_.pages.size()))
        return editsError("error.command.malformed");
    labels_ = std::move(found->second);
    labelStash_.erase(found);
    std::vector<QString> out;
    for (int page = 0; page < pageCount(); ++page) out.push_back(pageLabel(page));
    return out;
}

core::Status MutationSinkImpl::setPageThumbnails(const std::vector<int>& pages, const std::vector<core::PageThumbnail>& thumbnails,
                                                 const QString& key)
{
    if (!core::PageMap::isPageSet(pageCount(), pages) || thumbnails.size() != pages.size())
        return editsError("error.pdf.pageOutOfRange", static_cast<long long>(pages.size()));
    if (key.isEmpty() || thumbStash_.count(key) != 0) return editsError("error.command.malformed");
    std::vector<ThumbState> made;
    made.reserve(pages.size());
    for (const core::PageThumbnail& thumbnail : thumbnails) {
        ThumbState state;
        if (!thumbnail.isEmpty()) {
            if (!thumbnail.isWellFormed()) return editsError("error.command.malformed");
            // COMPRESSED ONCE, here, as an attached file is: every compose after this one writes these bytes again.
            auto flate = cos::filters::flateEncode(std::string_view(thumbnail.rgb.constData(), static_cast<std::size_t>(thumbnail.rgb.size())));
            if (!flate) return flate.error();
            state.image = true;
            state.width = thumbnail.width;
            state.height = thumbnail.height;
            state.flate.assign(flate.value().begin(), flate.value().end());
            state.key = key;
        }
        made.push_back(std::move(state));
    }
    std::vector<std::pair<long long, ThumbState>> before;
    for (const int page : pages) before.emplace_back(walk_.pages[static_cast<std::size_t>(page)].number, thumbOf(page));
    for (std::size_t i = 0; i < pages.size(); ++i) thumbs_.insert_or_assign(before[i].first, std::move(made[i]));
    thumbStash_.emplace(key, std::move(before));
    return core::Status{};
}

core::Status MutationSinkImpl::restorePageThumbnails(const std::vector<int>& pages, const QString& key)
{
    const auto found = thumbStash_.find(key);
    if (found == thumbStash_.end() || found->second.size() != pages.size())
        return editsError("error.command.malformed", static_cast<long long>(pages.size()));
    for (auto& [number, state] : found->second) {
        if (state.keep) thumbs_.erase(number);
        else thumbs_.insert_or_assign(number, std::move(state));
    }
    thumbStash_.erase(found);
    return core::Status{};
}

std::vector<std::optional<core::PageBoxes>> MutationSinkImpl::drawnBoxes() const
{
    std::vector<std::optional<core::PageBoxes>> out;
    out.reserve(walk_.pages.size());
    for (const PageEntry& page : walk_.pages) {
        const auto found = boxes_.find(page.number);
        out.push_back(found != boxes_.end() ? std::optional<core::PageBoxes>(found->second) : std::nullopt);
    }
    return out;
}

core::Status MutationSinkImpl::composePageEdits(cos::ObjectDelta& delta, std::map<long long, cos::CosObject>& pending)
{
    if (boxes_.empty() && wraps_.empty() && thumbs_.empty() && decorations_.empty()) return core::Status{};
    // S7 T14: a decoration's fonts, written once a compose -- under names of their own, so they never meet the annotations'.
    DeltaObjects deltaObjects(*this, delta);
    class Prefixed final : public AppearanceObjects {
    public:
        explicit Prefixed(AppearanceObjects& inner) : inner_(inner) {}
        cos::CosRef shared(const std::string& key, cos::CosObject object) override { return inner_.shared("dec:" + key, std::move(object)); }
        cos::CosRef sharedStream(const std::string& key, cos::CosObject dictionary, std::string data) override
        {
            return inner_.sharedStream("dec:" + key, std::move(dictionary), std::move(data));
        }
        cos::CosRef reserved(const std::string& key) override { return inner_.reserved("dec:" + key); }

    private:
        AppearanceObjects& inner_;
    } decorationObjects(deltaObjects);
    for (int index = 0; index < pageCount(); ++index) {
        const long long number = walk_.pages[static_cast<std::size_t>(index)].number;
        const auto boxes = boxes_.find(number);
        const auto wraps = wraps_.find(number);
        const auto thumb = thumbs_.find(number);
        const auto decorated = decorations_.find(number);
        if (boxes == boxes_.end() && wraps == wraps_.end() && thumb == thumbs_.end() && decorated == decorations_.end()) continue;

        const long long written = objectOf(index);
        cos::CosObject base;
        if (const auto held = pending.find(written); held != pending.end()) {
            base = held->second;
        } else {
            if (number < 0) return sinkError(core::ErrorCode::Corrupted, "error.pdf.pageTreeChanged", index);
            auto current = currentPage(table_, number);
            if (!current) return current.error();
            base = withoutSpans(current.value());
        }
        cos::CosObject page = base;

        if (boxes != boxes_.end()) page = PageOps::withBoxes(page, inheritedThrough(table_, page.get("Parent")), boxes->second);

        if (wraps != wraps_.end() || decorated != decorations_.end()) {
            if (core::Status layered = composeContentLayers(index, page, delta, decorationObjects); !layered) return layered;
        }

        if (thumb != thumbs_.end() && !thumb->second.keep) {
            const ThumbState& state = thumb->second;
            if (state.image) {
                const long long image = delta.add("thumb:" + state.key.toStdString() + ":" + pageBookName(index),
                                                  cos::CosObject::makeStream(PageOps::thumbnailDictionary(core::PageThumbnail{
                                                                                 state.width, state.height, QByteArray()}),
                                                                             cos::CosStreamData{}),
                                                  state.flate);
                page = AnnotationOps::withEntry(page, "Thumb", cos::CosObject::makeReference(image, 0));
            } else if (state.value) {
                if (!(page.get("Thumb") == *state.value)) page = AnnotationOps::withEntry(page, "Thumb", *state.value);
            } else {
                page = AnnotationOps::withoutEntry(page, "Thumb");
            }
        }

        if (page == base) continue;   // the dictionary already says it: nothing to write
        pending.insert_or_assign(written, std::move(page));
    }
    return core::Status{};
}

void MutationSinkImpl::renumberPageEdits(const std::map<long long, long long>& numbers)
{
    const auto follow = [&numbers](auto& map) {
        for (const auto& [was, now] : numbers) {
            auto node = map.extract(was);
            if (!node.empty()) {
                node.key() = now;
                map.insert(std::move(node));
            }
        }
    };
    follow(boxes_);
    follow(wraps_);
    follow(thumbs_);
    follow(decorations_);   // S7 T14
    for (auto& [key, pages] : decorationStash_) {
        for (TakenDecorations& taken : pages) {
            if (const auto now = numbers.find(taken.page); now != numbers.end()) taken.page = now->second;
        }
    }
    for (auto& [key, entries] : boxStash_) {
        for (auto& [number, shown] : entries) {
            if (const auto now = numbers.find(number); now != numbers.end()) number = now->second;
        }
    }
    for (auto& [key, entries] : thumbStash_) {
        for (auto& [number, state] : entries) {
            if (const auto now = numbers.find(number); now != numbers.end()) number = now->second;
        }
    }
}


// ==========================================================================================
// The outline (Stage 7 T11) -- see the header
// ==========================================================================================


const OutlineReader::Reading& MutationSinkImpl::diskOutline()
{
    if (!diskOutline_) {
        const ReferenceRepair::View view(table_, ledger_);
        diskOutline_ = OutlineReader::read(view);
    }
    return *diskOutline_;
}

const std::map<std::string, cos::CosObject>& MutationSinkImpl::namedDestinations()
{
    if (!named_) {
        const ReferenceRepair::View view(table_, ledger_);
        named_ = ReferenceRepair::namedArrays(view);
    }
    return *named_;
}

long long MutationSinkImpl::outlineNumber(const core::OutlineItemId& id) const
{
    if (id.object > 0) return id.object;
    const auto found = outlineOnDisk_.find(id.created);
    return found == outlineOnDisk_.end() ? -1 : found->second;
}

const std::pair<core::OutlineItem, OutlineReader::Facts>* MutationSinkImpl::diskItem(const core::OutlineItemId& id)
{
    const long long number = outlineNumber(id);
    if (number <= 0) return nullptr;
    auto loose = looseItems_.find(number);
    if (loose == looseItems_.end()) {
        const ReferenceRepair::View view(table_, ledger_);
        loose = looseItems_.emplace(number, OutlineReader::readItem(view, number, namedDestinations())).first;
    }
    return loose->second ? &*loose->second : nullptr;
}

std::map<long long, int> MutationSinkImpl::placedPages() const
{
    std::map<long long, int> out;
    for (std::size_t at = 0; at < walk_.pages.size(); ++at) out.emplace(walk_.pages[at].number, static_cast<int>(at));
    return out;
}

std::pair<core::OutlineAction, core::Destination> MutationSinkImpl::outlineView(const core::OutlineItemId& id,
                                                                                const OutlineTarget& target,
                                                                                const std::map<long long, int>& placed)
{
    if (target.disk) {
        const auto* disk = diskItem(id);
        if (disk == nullptr) return {};
        core::OutlineItem item = disk->first;
        OutlineReader::resolveItem(item, disk->second, placed);
        return {item.action, item.destination};
    }
    core::OutlineAction action = target.action;
    core::Destination destination;
    if (action.kind == core::OutlineAction::Kind::GoTo) {
        const auto found = target.page ? placed.find(*target.page) : placed.end();
        action.destination.pageIndex = found != placed.end() ? found->second : -1;
        destination = action.destination;
    } else if (action.kind == core::OutlineAction::Kind::GoToNamed) {
        const auto& named = namedDestinations();
        const auto found = named.find(AnnotationOps::textString(action.name).text());
        action.destination.pageIndex = -1;
        if (found != named.end() && found->second.isArray() && !found->second.items().empty()) {
            const cos::CosObject& first = found->second.items().front();
            if (first.isReference()) {
                const auto page = placed.find(first.reference().number);
                action.destination.pageIndex = page != placed.end() ? page->second : -1;
            } else if (first.isInteger()) {
                action.destination.pageIndex = static_cast<int>(first.integerValue());
            }
        }
        destination = action.destination;
    }
    return {action, destination};
}

core::Status MutationSinkImpl::setOutline(const core::Outline& model)
{
    if (core::Status valid = model.validate(); !valid) return valid;
    const std::map<long long, int> placed = placedPages();
    std::map<core::OutlineItemId, OutlineTarget> held;
    if (outline_) eachHeld(*outline_, [&held](const HeldItem& item) { held.emplace(item.properties.id, item.target); });

    core::Status failure;
    const auto same = [](const std::pair<core::OutlineAction, core::Destination>& view, const core::OutlineItem& item) {
        return view.first == item.action && view.second == item.destination;
    };
    std::function<std::vector<HeldItem>(const std::vector<core::OutlineItem>&)> build =
        [&](const std::vector<core::OutlineItem>& items) {
            std::vector<HeldItem> out;
            out.reserve(items.size());
            for (const core::OutlineItem& item : items) {
                if (!failure) return out;
                HeldItem h;
                h.properties = item;
                h.properties.children.clear();
                // THE DISK'S TARGET FIRST, then the one this sink holds: a revert to what the file writes is the file's
                // bytes again, so an undo before a save writes nothing.
                const OutlineTarget disk;
                const auto previous = held.find(item.id);
                if (diskItem(item.id) != nullptr && same(outlineView(item.id, disk, placed), item)) {
                    h.target = disk;
                } else if (previous != held.end() && same(outlineView(item.id, previous->second, placed), item)) {
                    h.target = previous->second;
                } else {
                    // A TARGET THE MODEL SET: its page resolved NOW, by the index the model gave it.
                    OutlineTarget target;
                    target.disk = false;
                    target.action = item.action;
                    if (item.action.kind == core::OutlineAction::Kind::GoTo) {
                        const int index = item.action.destination.pageIndex;
                        if (index >= pageCount()) {
                            failure = outlineError(core::ErrorCode::InvalidArgument, "error.outline.badDestination",
                                                   QString::number(index));
                            return out;
                        }
                        if (index >= 0) target.page = walk_.pages[static_cast<std::size_t>(index)].number;
                    }
                    // Whether it can be written at all -- asked now, so a refusal changes nothing.
                    auto writable = OutlineOps::withTarget(cos::CosObject::makeDictionary({}), target.action,
                                                           cos::CosObject::makeReference(1, 0));
                    if (!writable) {
                        failure = writable.error();
                        return out;
                    }
                    h.target = std::move(target);
                }
                h.children = build(item.children);
                out.push_back(std::move(h));
            }
            return out;
        };
    std::vector<HeldItem> tree = build(model.roots());
    if (!failure) return failure;
    outline_ = std::move(tree);
    return core::Status{};
}

core::Outline MutationSinkImpl::outlineNow()
{
    const std::map<long long, int> placed = placedPages();
    if (!outline_) {
        OutlineReader::Reading reading = diskOutline();
        OutlineReader::resolve(reading, placed);
        return std::move(reading.outline);
    }
    std::function<std::vector<core::OutlineItem>(const std::vector<HeldItem>&)> build = [&](const std::vector<HeldItem>& items) {
        std::vector<core::OutlineItem> out;
        out.reserve(items.size());
        for (const HeldItem& h : items) {
            core::OutlineItem item = h.properties;
            const auto [action, destination] = outlineView(item.id, h.target, placed);
            item.action = action;
            item.destination = destination;
            item.children = build(h.children);
            out.push_back(std::move(item));
        }
        return out;
    };
    core::Outline outline;
    outline.roots() = build(*outline_);
    return outline;
}

core::Status MutationSinkImpl::composeOutline(cos::ObjectDelta& delta, std::map<long long, cos::CosObject>& pending)
{
    outlineComposed_.clear();
    outlineRootComposed_.reset();
    if (!outline_) return core::Status{};
    const OutlineReader::Reading& disk = diskOutline();

    // What each object is now: what another part of this compose made of it -- the repair, which ran first -- else the
    // disk's. An item is written only where what is composed here differs from that.
    const auto current = [&](long long number) -> std::optional<cos::CosObject> {
        if (const auto held = pending.find(number); held != pending.end()) return held->second;
        auto fetched = table_.fetch(number);
        if (!fetched || !fetched.value().object.isDictionary()) return std::nullopt;
        cos::CosObject out = fetched.value().object;
        out.clearSpansRecursively();
        return out;
    };
    const auto reference = [this](long long number) {
        return cos::CosObject::makeReference(number, generationHeld(number).value_or(0));
    };

    // Every item's number: its object, the one a save gave it, or one of this compose's, by name.
    std::map<core::OutlineItemId, long long> numberOf;
    std::set<long long> fresh;
    eachHeld(*outline_, [&](const HeldItem& h) {
        long long number = outlineNumber(h.properties.id);
        if (number <= 0) {
            number = delta.reserve("outline:" + h.properties.id.created.toStdString());
            fresh.insert(number);
            outlineComposed_.insert_or_assign(h.properties.id.created, number);
        }
        numberOf.emplace(h.properties.id, number);
    });
    long long root = disk.root;
    bool newRoot = false;
    if (root < 0) {
        if (outline_->empty() && !disk.rootDictionary) return core::Status{};
        root = delta.reserve("outline:root");
        newRoot = true;
        outlineRootComposed_ = root;
    }

    std::map<long long, const core::OutlineItem*> diskItems;
    eachRead(disk.outline.roots(), [&diskItems](const core::OutlineItem& item) { diskItems.emplace(item.id.object, &item); });
    std::set<long long> present;
    for (const PageEntry& page : walk_.pages) present.insert(page.number);
    const auto visibleBelow = [](const HeldItem& top) {
        std::function<long long(const HeldItem&)> count = [&count](const HeldItem& h) {
            long long n = 0;
            for (const HeldItem& child : h.children) n += 1 + (child.properties.openByDefault ? count(child) : 0);
            return n;
        };
        return count(top);
    };

    core::Status failure;
    // Each level after its children, so an item knows whether its whole subtree is as the disk has it -- which keeps a
    // producer's `/Count` where nothing under it moved. Answers whether every item of `items` is.
    std::function<bool(const std::vector<HeldItem>&, long long)> level = [&](const std::vector<HeldItem>& items, long long parent) {
        bool allSame = true;
        for (std::size_t i = 0; i < items.size() && failure; ++i) {
            const HeldItem& h = items[i];
            const long long n = numberOf.at(h.properties.id);
            const bool childrenSame = level(h.children, n);
            if (!failure) return false;
            const auto onDisk = diskItems.find(n);
            bool same = childrenSame && onDisk != diskItems.end()
                        && onDisk->second->openByDefault == h.properties.openByDefault
                        && onDisk->second->children.size() == h.children.size();
            for (std::size_t k = 0; same && k < h.children.size(); ++k)
                same = onDisk->second->children[k].id.object == numberOf.at(h.children[k].properties.id);

            const bool created = fresh.count(n) != 0;
            cos::CosObject base;
            if (created) {
                base = cos::CosObject::makeDictionary({});
            } else {
                std::optional<cos::CosObject> now = current(n);
                if (!now) {
                    failure = outlineError(core::ErrorCode::Corrupted, "error.outline.itemUnreadable", QString::number(n));
                    return false;
                }
                base = std::move(*now);
            }
            cos::CosObject dictionary = OutlineOps::withProperties(base, h.properties);
            if (!h.target.disk) {
                std::optional<cos::CosObject> page;
                if (h.target.action.kind == core::OutlineAction::Kind::GoTo && h.target.page
                    && present.count(*h.target.page) != 0) {
                    long long number = *h.target.page;
                    if (number < 0) {
                        const auto given = composeNumbers_.find(number);
                        number = given != composeNumbers_.end() ? given->second : -1;
                    }
                    if (number > 0) page = reference(number);
                }
                auto targeted = OutlineOps::withTarget(dictionary, h.target.action, std::move(page));
                if (!targeted) {
                    failure = targeted.error();
                    return false;
                }
                // S7 T12 (D7-35): a name in the PDF 1.1 dictionary is reached as a NAME.
                dictionary = withNamedForm(std::move(targeted).value(), h.target.action);
            }
            const auto link = [&](const char* key, long long number) {
                dictionary = number > 0 ? AnnotationOps::withEntry(dictionary, key, reference(number))
                                        : AnnotationOps::withoutEntry(dictionary, key);
            };
            link("Parent", parent);
            link("Prev", i > 0 ? numberOf.at(items[i - 1].properties.id) : -1);
            link("Next", i + 1 < items.size() ? numberOf.at(items[i + 1].properties.id) : -1);
            link("First", h.children.empty() ? -1 : numberOf.at(h.children.front().properties.id));
            link("Last", h.children.empty() ? -1 : numberOf.at(h.children.back().properties.id));
            if (h.children.empty()) {
                if (!same) dictionary = AnnotationOps::withoutEntry(dictionary, "Count");
            } else if (!same || !base.has("Count")) {
                const long long below = visibleBelow(h);
                dictionary = AnnotationOps::withEntry(dictionary, "Count",
                                                      cos::CosObject::makeInteger(h.properties.openByDefault ? below : -below));
            }
            if (created) {
                if (!delta.define(n, std::move(dictionary))) {
                    failure = outlineError(core::ErrorCode::Corrupted, "error.outline.itemUnreadable", QString::number(n));
                    return false;
                }
            } else if (!(dictionary == base)) {
                pending.insert_or_assign(n, std::move(dictionary));
            }
            allSame = allSame && same;
        }
        return allSame;
    };
    bool topSame = level(*outline_, root);
    if (!failure) return failure;
    topSame = topSame && disk.outline.roots().size() == outline_->size();
    for (std::size_t k = 0; topSame && k < outline_->size(); ++k)
        topSame = disk.outline.roots()[k].id.object == numberOf.at((*outline_)[k].properties.id);

    // The root: its first, last and count; a new one listed by the catalog.
    cos::CosObject rootBase;
    if (newRoot) {
        rootBase = disk.rootDictionary ? *disk.rootDictionary
                                       : cos::CosObject::makeDictionary({{"Type", cos::CosObject::makeName("Outlines")}});
    } else {
        std::optional<cos::CosObject> now = current(root);
        if (!now) return outlineError(core::ErrorCode::Corrupted, "error.outline.itemUnreadable", QString::number(root));
        rootBase = std::move(*now);
    }
    cos::CosObject rootDictionary = rootBase;
    if (outline_->empty()) {
        rootDictionary = AnnotationOps::withoutEntry(AnnotationOps::withoutEntry(rootDictionary, "First"), "Last");
        if (!topSame) rootDictionary = AnnotationOps::withoutEntry(rootDictionary, "Count");
    } else {
        rootDictionary = AnnotationOps::withEntry(rootDictionary, "First", reference(numberOf.at(outline_->front().properties.id)));
        rootDictionary = AnnotationOps::withEntry(rootDictionary, "Last", reference(numberOf.at(outline_->back().properties.id)));
        if (!topSame || !rootBase.has("Count")) {
            long long visible = 0;
            for (const HeldItem& h : *outline_) visible += 1 + (h.properties.openByDefault ? visibleBelow(h) : 0);
            rootDictionary = AnnotationOps::withEntry(rootDictionary, "Count", cos::CosObject::makeInteger(visible));
        }
    }
    if (newRoot) {
        if (!delta.define(root, std::move(rootDictionary)))
            return outlineError(core::ErrorCode::Corrupted, "error.outline.itemUnreadable", QString::number(root));
        const cos::CosObject& rootRef = table_.trailer().get("Root");
        if (!rootRef.isReference()) return outlineError(core::ErrorCode::Corrupted, "error.outline.itemUnreadable", QStringLiteral("catalog"));
        std::optional<cos::CosObject> catalog = current(rootRef.reference().number);
        if (!catalog) return outlineError(core::ErrorCode::Corrupted, "error.outline.itemUnreadable", QStringLiteral("catalog"));
        pending.insert_or_assign(rootRef.reference().number,
                                 AnnotationOps::withEntry(*catalog, "Outlines", cos::CosObject::makeReference(root, 0)));
    } else if (!(rootDictionary == rootBase)) {
        pending.insert_or_assign(root, std::move(rootDictionary));
    }
    return core::Status{};
}

core::Status MutationSinkImpl::reconcileOutline(cos::XrefTable& written) const
{
    if (!outline_) return core::Status{};
    const ReferenceRepair::Ledger none;
    const ReferenceRepair::View view(written, none);
    const OutlineReader::Reading reading = OutlineReader::read(view);
    const auto mismatch = [](QString where) {
        return core::Error{core::ErrorCode::Corrupted, QLatin1String("error.save.verifyFailed"), QStringLiteral("outline:") + where};
    };
    if (reading.truncated) return mismatch(QStringLiteral("truncated"));
    const auto numberOf = [this](const core::OutlineItemId& id) {
        if (id.object > 0) return id.object;
        if (const auto composed = outlineComposed_.find(id.created); composed != outlineComposed_.end()) return composed->second;
        if (const auto saved = outlineOnDisk_.find(id.created); saved != outlineOnDisk_.end()) return saved->second;
        return -1LL;
    };
    std::function<core::Status(const std::vector<HeldItem>&, const std::vector<core::OutlineItem>&)> compare =
        [&](const std::vector<HeldItem>& want, const std::vector<core::OutlineItem>& got) -> core::Status {
            if (want.size() != got.size()) return mismatch(QStringLiteral("shape"));
            for (std::size_t i = 0; i < want.size(); ++i) {
                if (numberOf(want[i].properties.id) != got[i].id.object) return mismatch(want[i].properties.id.toString());
                if (want[i].properties.title != got[i].title) return mismatch(QStringLiteral("title ") + want[i].properties.id.toString());
                if (core::Status inner = compare(want[i].children, got[i].children); !inner) return inner;
            }
            return core::Status{};
        };
    return compare(*outline_, reading.outline.roots());
}

// ==========================================================================================
// Link targets (Stage 7 T12, D7-12) -- the header's LINKS paragraph
// ==========================================================================================

core::Result<MutationSinkImpl::LinkTarget> MutationSinkImpl::resolveLinkTarget(const core::Annotation& annotation) const
{
    LinkTarget target;
    target.action = annotation.action;
    if (annotation.action.kind == core::OutlineAction::Kind::GoTo) {
        const int index = annotation.action.destination.pageIndex;
        if (index >= pageCount())
            return sinkError(core::ErrorCode::InvalidArgument, "error.link.badDestination", index);
        if (index >= 0) {
            target.page = walk_.pages[static_cast<std::size_t>(index)].number;
        } else {
            // UNRESOLVED: the page a held target names, where that page is gone and the rest of the target is the same.
            for (const auto* held : {&linkTargets_, &parkedLinks_}) {
                const auto found = held->find(annotation.id);
                if (found == held->end() || !found->second.page || pagePresent(*found->second.page)) continue;
                core::OutlineAction was = found->second.action;
                was.destination.pageIndex = -1;
                if (was != annotation.action) continue;
                target.page = found->second.page;
                break;
            }
        }
    }
    return target;
}

bool MutationSinkImpl::pagePresent(long long number) const
{
    return std::any_of(walk_.pages.begin(), walk_.pages.end(), [number](const PageEntry& page) { return page.number == number; });
}

const MutationSinkImpl::LinkTarget* MutationSinkImpl::linkTargetOf(const core::AnnotationId& id) const
{
    if (const auto set = linkTargets_.find(id); set != linkTargets_.end()) return &set->second;
    const auto parked = parkedLinks_.find(id);
    if (parked != parkedLinks_.end() && parked->second.page && pagePresent(*parked->second.page)) return &parked->second;
    return nullptr;
}

std::optional<long long> MutationSinkImpl::objectOnDisk(const core::AnnotationId& id) const
{
    if (id.kind == core::AnnotationId::Kind::Object) return id.object;
    if (id.kind == core::AnnotationId::Kind::Created) {
        if (const auto saved = createdOnDisk_.find(id.nm); saved != createdOnDisk_.end()) return saved->second.number;
    }
    for (const PageListing& listing : disk_) {
        for (const ListedEntry& entry : listing.entries) {
            if (entry.id && *entry.id == id && entry.kind == ListedEntry::Kind::Reference) return entry.reference.number;
        }
    }
    return std::nullopt;
}

core::Status MutationSinkImpl::composeParkedLinks(std::map<long long, cos::CosObject>& pending)
{
    for (const auto& [id, target] : parkedLinks_) {
        // Its page back, no newer target set, and not an edit -- an edit's dictionary carries it (`editedFrom`).
        if (!target.page || !pagePresent(*target.page) || linkTargets_.count(id) != 0 || edits_.count(id) != 0) continue;
        const std::optional<long long> number = objectOnDisk(id);
        if (!number) continue;   // listed nowhere the save wrote: nothing to put it back on
        cos::CosObject base;
        if (const auto held = pending.find(*number); held != pending.end()) {
            base = held->second;
        } else {
            auto fetched = table_.fetch(*number);
            if (!fetched || !fetched.value().object.isDictionary()) continue;
            base = fetched.value().object;
            base.clearSpansRecursively();
        }
        auto targeted = withLinkTarget(base, id);
        if (!targeted) return targeted.error();
        if (!(targeted.value() == base)) pending.insert_or_assign(*number, std::move(targeted).value());
    }
    return core::Status{};
}

bool MutationSinkImpl::linkTargetOnDisk(const core::AnnotationId& id, const LinkTarget& target)
{
    const std::optional<cos::CosObject> dictionary = dictionaryOnDisk(id);
    if (!dictionary) return false;
    const ReferenceRepair::View view(table_, ledger_);
    core::OutlineAction action;
    OutlineReader::Facts facts;
    OutlineReader::readTarget(view, *dictionary, {}, action, facts);
    if (action.kind != target.action.kind) return false;
    if (action.kind == core::OutlineAction::Kind::GoTo) {
        // The page compared as an OBJECT -- a page command between the two is no difference -- and the view as written.
        // A target the model holds no page for (unresolved, or an integer) is compared by WHERE IT POINTS NOW: the disk's
        // page placed by the desired order, -1 for one not in it -- so a link to a page outside the tree, recoloured,
        // keeps the `/Dest` its producer wrote rather than losing it (found at T12 reading this, before any case did).
        if (target.page) {
            if (facts.page < 0 || *target.page != facts.page) return false;
        } else {
            int placedIndex = facts.index;
            if (facts.page >= 0) {
                const std::map<long long, int> placed = placedPages();
                const auto at = placed.find(facts.page);
                placedIndex = at == placed.end() ? -1 : at->second;
            }
            if (placedIndex != target.action.destination.pageIndex) return false;
        }
        core::Destination written = action.destination;
        written.pageIndex = target.action.destination.pageIndex;
        return written == target.action.destination && action.name == target.action.name;
    }
    return action == target.action;
}

std::optional<cos::CosRef> MutationSinkImpl::linkPageReference(const core::AnnotationId& id) const
{
    const LinkTarget* found = linkTargetOf(id);
    if (found == nullptr || !found->page) return std::nullopt;
    long long number = *found->page;
    if (!pagePresent(number)) return std::nullopt;   // a page the document no longer has: no target (D7-2)
    if (number < 0) {
        const auto given = composeNumbers_.find(number);
        if (given == composeNumbers_.end()) return std::nullopt;
        number = given->second;
    }
    return cos::CosRef{number, generationHeld(number).value_or(0)};
}

core::Result<cos::CosObject> MutationSinkImpl::withLinkTarget(cos::CosObject dictionary, const core::AnnotationId& id)
{
    const LinkTarget* found = linkTargetOf(id);
    if (found == nullptr) return dictionary;
    const core::OutlineAction action = found->action;
    std::optional<cos::CosObject> page;
    if (const std::optional<cos::CosRef> at = linkPageReference(id)) page = cos::CosObject::makeReference(at->number, at->generation);
    auto targeted = OutlineOps::withTarget(std::move(dictionary), action, std::move(page));
    if (!targeted) return targeted;
    return withNamedForm(std::move(targeted).value(), action);
}

bool MutationSinkImpl::namesDictionaryEntry(const QString& name)
{
    if (destinations_) {
        for (const HeldDestination& h : *destinations_) {
            if (heldName(h) == name) return h.form == core::NamedDestination::Form::Dictionary;
        }
        return false;
    }
    for (const DestinationReader::Entry& entry : diskDestinations().entries) {
        if (DestinationReader::nameOf(entry) == name) return entry.form == core::NamedDestination::Form::Dictionary;
    }
    return false;
}

cos::CosObject MutationSinkImpl::withNamedForm(cos::CosObject dictionary, const core::OutlineAction& action)
{
    if (action.kind != core::OutlineAction::Kind::GoToNamed || !namesDictionaryEntry(action.name)) return dictionary;
    return AnnotationOps::withEntry(dictionary, "Dest", cos::CosObject::makeName(action.name.toLatin1().toStdString()));
}

// ==========================================================================================
// Named destinations (Stage 7 T12, D7-10, D7-35) -- `setDestinations` in `core/backend.h`
// ==========================================================================================

const DestinationReader::Reading& MutationSinkImpl::diskDestinations()
{
    if (!diskDestinations_) {
        const ReferenceRepair::View view(table_, ledger_);
        diskDestinations_ = DestinationReader::read(view);
        for (const DestinationReader::Entry& entry : diskDestinations_->entries) {
            const bool known = std::any_of(rememberedDestinations_.begin(), rememberedDestinations_.end(), [&entry](const HeldDestination& h) {
                return h.form == entry.form && h.key == entry.key && h.value && *h.value == entry.value;
            });
            if (known) continue;
            HeldDestination h;
            h.form = entry.form;
            h.key = entry.key;
            h.keyObject = entry.keyObject;
            h.value = entry.value;
            if (entry.page >= 0) h.page = entry.page;
            h.index = entry.index;
            h.view = entry.view;
            rememberedDestinations_.push_back(std::move(h));
        }
    }
    return *diskDestinations_;
}

std::vector<MutationSinkImpl::HeldDestination> MutationSinkImpl::heldFromDisk()
{
    std::vector<HeldDestination> out;
    for (const DestinationReader::Entry& entry : diskDestinations().entries) {
        HeldDestination h;
        h.form = entry.form;
        h.key = entry.key;
        h.keyObject = entry.keyObject;
        h.value = entry.value;
        if (entry.page >= 0) h.page = entry.page;
        h.index = entry.index;
        h.view = entry.view;
        out.push_back(std::move(h));
    }
    return out;
}

QString MutationSinkImpl::heldName(const HeldDestination& held) const
{
    DestinationReader::Entry entry;
    entry.form = held.form;
    entry.key = held.key;
    return DestinationReader::nameOf(entry);
}

core::Destination MutationSinkImpl::placedNow(const HeldDestination& held, const std::map<long long, int>& placed) const
{
    core::Destination d = held.view;
    if (held.page) {
        const auto at = placed.find(*held.page);
        d.pageIndex = at == placed.end() ? -1 : at->second;
    } else {
        d.pageIndex = held.index;
    }
    return d;
}

core::Status MutationSinkImpl::setDestinations(const core::Destinations& table)
{
    if (core::Status valid = table.validate(); !valid) return valid;
    const std::map<long long, int> placed = placedPages();
    // What an entry may be taken from: the disk's FIRST -- so a table put back is the file's bytes again and an undo
    // before a save writes nothing -- then what this sink holds already.
    std::vector<HeldDestination> candidates = heldFromDisk();
    if (destinations_) candidates.insert(candidates.end(), destinations_->begin(), destinations_->end());
    candidates.insert(candidates.end(), rememberedDestinations_.begin(), rememberedDestinations_.end());
    std::set<QString> wanted;
    for (const core::NamedDestination& entry : table.all()) wanted.insert(entry.name);

    std::vector<HeldDestination> held;
    held.reserve(table.size());
    for (const core::NamedDestination& entry : table.all()) {
        const auto matches = [&](const HeldDestination& c, bool sameName) {
            if (c.form != entry.form || !(placedNow(c, placed) == entry.destination)) return false;
            const QString name = heldName(c);
            return sameName ? name == entry.name : wanted.count(name) == 0;   // renamed: its old name is gone
        };
        // 1. The same entry: its name, its table and where it points.
        auto source = std::find_if(candidates.begin(), candidates.end(), [&](const HeldDestination& c) { return matches(c, true); });
        if (source != candidates.end()) {
            held.push_back(*source);
            continue;
        }
        // A key a person typed: its bytes are its characters (`isWritableDestinationName` holds it to ASCII).
        if (!core::isWritableDestinationName(entry.name))
            return core::Error{core::ErrorCode::InvalidArgument, QLatin1String("error.destination.badName"), entry.name.left(64)};
        HeldDestination h;
        // 2. RENAMED: an entry pointing where this one does, in its table, whose name the table no longer has -- its value
        //    kept as written (D7-10: a pair not changed is the pair, the key aside).
        source = std::find_if(candidates.begin(), candidates.end(), [&](const HeldDestination& c) { return matches(c, false); });
        if (source != candidates.end()) {
            h = *source;
        } else {
            // 3. NEW: its page by reference, resolved now from the index the model gave it.
            const int index = entry.destination.pageIndex;
            if (index < 0 || index >= pageCount())
                return core::Error{core::ErrorCode::InvalidArgument, QLatin1String("error.destination.badDestination"), entry.name};
            h.form = entry.form;
            h.page = walk_.pages[static_cast<std::size_t>(index)].number;
            h.view = entry.destination;
            h.view.pageIndex = -1;
        }
        h.key = entry.name.toLatin1().toStdString();
        h.keyObject.reset();
        held.push_back(std::move(h));
    }
    destinations_ = std::move(held);
    return core::Status{};
}

core::Destinations MutationSinkImpl::destinationsNow()
{
    const std::map<long long, int> placed = placedPages();
    core::Destinations out;
    for (const HeldDestination& h : destinations_ ? *destinations_ : heldFromDisk()) {
        core::NamedDestination entry;
        entry.name = heldName(h);
        entry.form = h.form;
        entry.destination = placedNow(h, placed);
        out.add(std::move(entry));
    }
    return out;
}

core::Status MutationSinkImpl::composeDestinations(cos::ObjectDelta& delta, std::map<long long, cos::CosObject>& pending)
{
    if (!destinations_) return core::Status{};
    const std::set<long long> gone = gonePages();
    const auto left = [&gone](const std::optional<long long>& page) { return page && gone.count(*page) != 0; };

    // What each table should hold -- an entry to a page the document no longer has left out, as the repair leaves one
    // out on disk (D7-2) -- each pair as (key bytes, key object, value).
    struct Pair {
        std::string key;
        cos::CosObject keyObject;
        cos::CosObject value;
        bool operator==(const Pair& o) const { return key == o.key && keyObject == o.keyObject && value == o.value; }
    };
    std::vector<Pair> tree, dictionary;
    for (const HeldDestination& h : *destinations_) {
        if (left(h.page)) continue;
        cos::CosObject value;
        if (h.value) {
            value = *h.value;
        } else {
            long long number = h.page ? *h.page : -1;
            if (number < 0) {
                const auto given = composeNumbers_.find(number);
                if (given == composeNumbers_.end())
                    return core::Error{core::ErrorCode::Corrupted, QLatin1String("error.destination.badDestination"), heldName(h)};
                number = given->second;
            }
            value = OutlineOps::destinationArray(cos::CosObject::makeReference(number, generationHeld(number).value_or(0)), h.view);
        }
        Pair pair{h.key, h.keyObject ? *h.keyObject : cos::CosObject::makeString(h.key), std::move(value)};
        (h.form == core::NamedDestination::Form::NameTree ? tree : dictionary).push_back(std::move(pair));
    }
    // A name tree is SORTED by its keys' bytes (ISO 32000-1 §7.9.6); a dictionary keeps the order it is held in.
    std::stable_sort(tree.begin(), tree.end(), [](const Pair& a, const Pair& b) { return a.key < b.key; });

    // The disk's tables as the repair leaves them -- compared, so a table equal to it is not written at all.
    std::vector<Pair> diskTree, diskDictionary;
    for (const DestinationReader::Entry& entry : diskDestinations().entries) {
        if (entry.page >= 0 && gone.count(entry.page) != 0) continue;
        Pair pair{entry.key, entry.keyObject, entry.value};
        (entry.form == core::NamedDestination::Form::NameTree ? diskTree : diskDictionary).push_back(std::move(pair));
    }
    std::stable_sort(diskTree.begin(), diskTree.end(), [](const Pair& a, const Pair& b) { return a.key < b.key; });
    const bool treeSame = tree == diskTree;
    const bool dictionarySame = dictionary == diskDictionary;
    if (treeSame && dictionarySame) return core::Status{};

    const cos::CosObject& root = table_.trailer().get("Root");
    if (!root.isReference()) return sinkError(core::ErrorCode::Corrupted, "error.pdf.objectMissing", -1);
    const long long catalogNumber = root.reference().number;
    // The catalog and the names dictionary through `pending`: the labels and the repair may have changed them already.
    const auto current = [&](long long number) -> std::optional<cos::CosObject> {
        if (const auto held = pending.find(number); held != pending.end()) return held->second;
        auto fetched = table_.fetch(number);
        if (!fetched || !fetched.value().object.isDictionary() || fetched.value().object.isStream()) return std::nullopt;
        cos::CosObject out = fetched.value().object;
        out.clearSpansRecursively();
        return out;
    };
    std::optional<cos::CosObject> catalog = current(catalogNumber);
    if (!catalog) return sinkError(core::ErrorCode::NotFound, "error.pdf.objectMissing", catalogNumber);

    if (!treeSame) {
        // A NEW FLAT TREE, one `/Names` array, pointed at from `/Names /Dests` -- into the names dictionary's own object
        // when it has one, else into the catalog (as `composeFiles` writes `/EmbeddedFiles`). A tree emptied is no tree.
        std::optional<cos::CosObject> treeRef;
        if (!tree.empty()) {
            std::vector<cos::CosObject> pairs;
            pairs.reserve(tree.size() * 2);
            for (Pair& pair : tree) {
                pairs.push_back(std::move(pair.keyObject));
                pairs.push_back(std::move(pair.value));
            }
            const long long number =
                delta.add("names:Dests", cos::CosObject::makeDictionary({{"Names", cos::CosObject::makeArray(std::move(pairs))}}));
            treeRef = cos::CosObject::makeReference(number, 0);
        }
        const auto withTree = [&treeRef](const cos::CosObject& names) {
            return treeRef ? AnnotationOps::withEntry(names, "Dests", *treeRef) : AnnotationOps::withoutEntry(names, "Dests");
        };
        const cos::CosObject* names = catalog->find("Names");
        std::optional<cos::CosObject> namesObject;
        if (names != nullptr && names->isReference()) namesObject = current(names->reference().number);
        if (namesObject) {
            pending.insert_or_assign(names->reference().number, withTree(*namesObject));
        } else {
            const cos::CosObject base = names != nullptr && names->isDictionary() ? *names : cos::CosObject::makeDictionary({});
            catalog = AnnotationOps::withEntry(*catalog, "Names", withTree(base));
            pending.insert_or_assign(catalogNumber, *catalog);
        }
    }
    if (!dictionarySame) {
        // The PDF 1.1 dictionary, whole: into its own object when it has one, else into the catalog.
        std::vector<cos::CosObject::Entry> entries;
        entries.reserve(dictionary.size());
        for (Pair& pair : dictionary) entries.push_back({pair.key, std::move(pair.value)});
        cos::CosObject value = cos::CosObject::makeDictionary(std::move(entries));
        const cos::CosObject* dests = catalog->find("Dests");
        if (dests != nullptr && dests->isReference() && current(dests->reference().number)) {
            pending.insert_or_assign(dests->reference().number, std::move(value));
        } else {
            catalog = dictionary.empty() ? AnnotationOps::withoutEntry(*catalog, "Dests")
                                         : AnnotationOps::withEntry(*catalog, "Dests", std::move(value));
            pending.insert_or_assign(catalogNumber, *catalog);
        }
    }
    return core::Status{};
}

core::Status MutationSinkImpl::reconcileDestinations(cos::XrefTable& written) const
{
    if (!destinations_) return core::Status{};
    const ReferenceRepair::Ledger none;
    const ReferenceRepair::View view(written, none);
    const DestinationReader::Reading reading = DestinationReader::read(view);
    const auto mismatch = [](const QString& where) {
        return core::Error{core::ErrorCode::Corrupted, QLatin1String("error.save.verifyFailed"), QStringLiteral("destinations:") + where};
    };
    if (reading.truncated) return mismatch(QStringLiteral("truncated"));
    const std::set<long long> gone = gonePages();
    std::multiset<std::pair<int, std::string>> want, got;
    for (const HeldDestination& h : *destinations_) {
        if (h.page && gone.count(*h.page) != 0) continue;
        want.emplace(static_cast<int>(h.form), h.key);
    }
    for (const DestinationReader::Entry& entry : reading.entries) got.emplace(static_cast<int>(entry.form), entry.key);
    if (want != got) return mismatch(QString::number(static_cast<qulonglong>(got.size())));
    return core::Status{};
}

// ==========================================================================================
// Layers (Stage 7 T17, D7-9) -- see the header
// ==========================================================================================

core::Status MutationSinkImpl::setLayers(const core::LayerTree& layers)
{
    if (core::Status valid = layers.validate(); !valid) return valid;
    layers_ = layers;
    return core::Status{};
}

const core::LayerTree& MutationSinkImpl::layerBaseline()
{
    if (!layerBaseline_) layerBaseline_ = LayerOps::read(table_);
    return *layerBaseline_;
}

std::optional<long long> MutationSinkImpl::layerNumber(const core::LayerId& id) const
{
    if (!id.isCreated()) return id.object > 0 ? std::optional<long long>(id.object) : std::nullopt;
    if (const auto composed = layersComposed_.find(id.created); composed != layersComposed_.end()) return composed->second;
    if (const auto saved = layersOnDisk_.find(id.created); saved != layersOnDisk_.end()) return saved->second;
    return std::nullopt;
}

std::map<QString, long long> MutationSinkImpl::createdLayerNumbers() const
{
    std::map<QString, long long> out = layersOnDisk_;
    for (const auto& [key, number] : layersComposed_) out.insert_or_assign(key, number);
    return out;
}

std::set<long long> MutationSinkImpl::removedLayers()
{
    std::set<long long> out;
    if (!layers_) return out;
    for (const core::Layer& layer : layerBaseline().layers()) {
        if (layers_->find(layer.id) != nullptr) continue;
        if (const std::optional<long long> number = layerNumber(layer.id)) out.insert(*number);
    }
    for (const auto& merge : layers_->merges()) {
        if (const std::optional<long long> number = layerNumber(merge.first)) out.insert(*number);
    }
    return out;
}

core::Status MutationSinkImpl::composeLayerEdits(cos::ObjectDelta& delta, std::map<long long, cos::CosObject>& pending)
{
    layersComposed_.clear();
    mergesToWrite_ = layers_ && layers_->digest() != layerBaseline().digest();
    if (!mergesToWrite_) {
        resolveMerges();
        return core::Status{};
    }
    const core::LayerTree& model = *layers_;
    const auto current = [&](long long number) -> std::optional<cos::CosObject> {
        if (const auto held = pending.find(number); held != pending.end()) return held->second;
        auto fetched = table_.fetch(number);
        if (!fetched) return std::nullopt;
        return withoutSpans(fetched.value().object);
    };

    // 1. EACH GROUP'S DICTIONARY: a created one new; one whose name or usage changed written again, its other keys kept.
    for (const core::Layer& layer : model.layers()) {
        if (layer.decoration) continue;
        if (layer.id.isCreated() && layersOnDisk_.count(layer.id.created) == 0) {
            const long long number =
                delta.add("layer:" + layer.id.created.toStdString(), LayerOps::groupDictionary(layer, cos::CosObject::makeDictionary({})));
            layersComposed_.insert_or_assign(layer.id.created, number);
            continue;
        }
        const std::optional<long long> number = layerNumber(layer.id);
        if (!number) return sinkError(core::ErrorCode::Corrupted, "error.layer.notWritten", -1);
        const std::optional<cos::CosObject> dictionary = current(*number);
        if (!dictionary || !dictionary->isDictionary()) return sinkError(core::ErrorCode::NotFound, "error.pdf.objectMissing", *number);
        const core::Layer read = LayerOps::layerOf(table_, *dictionary);
        if (read.name != layer.name || read.print != layer.print || read.view != layer.view || read.exportUsage != layer.exportUsage)
            pending.insert_or_assign(*number, LayerOps::groupDictionary(layer, *dictionary));
    }

    // 2. EACH MERGE, worked out now that every group has its number; written last (`composeMerges`).
    resolveMerges();

    // 3. `/OCProperties`: the model's lists, what it does not know kept, each part written where it is held.
    const cos::CosObject& root = table_.trailer().get("Root");
    if (!root.isReference()) return sinkError(core::ErrorCode::Corrupted, "error.pdf.objectMissing", -1);
    const long long catalogNumber = root.reference().number;
    std::optional<cos::CosObject> catalog = current(catalogNumber);
    if (!catalog || !catalog->isDictionary()) return sinkError(core::ErrorCode::NotFound, "error.pdf.objectMissing", catalogNumber);
    const cos::CosObject* held = catalog->find("OCProperties");
    std::optional<long long> holder;
    cos::CosObject properties = cos::CosObject::makeDictionary({});
    if (held != nullptr && held->isReference()) {
        holder = held->reference().number;
        if (std::optional<cos::CosObject> found = current(*holder); found && found->isDictionary()) properties = *found;
    } else if (held != nullptr && held->isDictionary()) {
        properties = *held;
    }
    const cos::CosObject dHeld = properties.get("D");
    cos::CosObject defaults = cos::CosObject::makeDictionary({});
    if (dHeld.isReference()) {
        if (std::optional<cos::CosObject> found = current(dHeld.reference().number); found && found->isDictionary()) defaults = *found;
    } else if (dHeld.isDictionary()) {
        defaults = dHeld;
    }
    const std::set<long long> removed = removedLayers();
    auto composed = LayerOps::compose(table_, properties, defaults, model, removed, [&](const core::LayerId& id) -> std::optional<cos::CosObject> {
        const std::optional<long long> number = layerNumber(id);
        if (!number) return std::nullopt;
        return cos::CosObject::makeReference(*number, id.isCreated() ? 0 : generationHeld(*number).value_or(0));
    });
    if (!composed) return composed.error();
    cos::CosObject out = properties;
    if (const cos::CosObject& groups = properties.get("OCGs"); groups.isReference()) {
        pending.insert_or_assign(groups.reference().number, std::move(composed.value().groups));
    } else {
        out = AnnotationOps::withEntry(out, "OCGs", std::move(composed.value().groups));
    }
    if (dHeld.isReference()) pending.insert_or_assign(dHeld.reference().number, std::move(composed.value().defaults));
    else out = AnnotationOps::withEntry(out, "D", std::move(composed.value().defaults));
    if (holder) pending.insert_or_assign(*holder, std::move(out));
    else pending.insert_or_assign(catalogNumber, AnnotationOps::withEntry(*catalog, "OCProperties", std::move(out)));
    return core::Status{};
}

void MutationSinkImpl::resolveMerges()
{
    // Followed to the last merge, and only where that group has an object (one created and deleted unsaved has none: the
    // content is then left naming the merged group, orphaned with it).
    std::map<long long, cos::CosObject> into;
    if (layers_ && !layers_->merges().empty() && !mergesSuspended_) {
        std::map<core::LayerId, core::LayerId> next;
        for (const auto& merge : layers_->merges()) next[merge.first] = merge.second;
        for (const auto& merge : layers_->merges()) {
            core::LayerId last = merge.second;
            for (std::size_t steps = 0; next.count(last) != 0 && steps <= layers_->merges().size(); ++steps) last = next[last];
            const std::optional<long long> fromNumber = layerNumber(merge.first);
            const std::optional<long long> toNumber = layerNumber(last);
            if (!fromNumber || !toNumber || *fromNumber == *toNumber) continue;
            into.insert_or_assign(*fromNumber,
                                  cos::CosObject::makeReference(*toNumber, last.isCreated() ? 0 : generationHeld(*toNumber).value_or(0)));
        }
    }
    if (into == mergedInto_) return;
    mergedInto_ = std::move(into);
    editUnits_.clear();
    listingUnits_.clear();
    block_ = AnnotationBlock{};
}

cos::CosObject MutationSinkImpl::onSurvivors(cos::CosObject value) const
{
    if (mergedInto_.empty()) return value;
    std::optional<cos::CosObject> moved = LayerOps::repointed(value, mergedInto_);
    return moved ? std::move(*moved) : value;
}

void MutationSinkImpl::composeMerges(const cos::ObjectDelta& delta, std::map<long long, cos::CosObject>& pending)
{
    if (mergesSuspended_) return;
    for (auto& [number, value] : pending) value = onSurvivors(std::move(value));
    if (!mergesToWrite_) return;
    // What the file holds against what it should: every object that names a group, and -- S8 guide I-04 -- every one a save
    // wrote with a merge in it, which `table_` reads as it was without: a merge undone writes those back.
    std::set<long long> numbers;
    for (const auto& [number, value] : table_.readAs()) numbers.insert(number);
    if (!mergedInto_.empty()) {
        if (!layerReferences_) {
            std::set<long long> groups;
            for (const core::Layer& layer : layerBaseline().layers()) {
                if (const std::optional<long long> number = layerNumber(layer.id)) groups.insert(*number);
            }
            for (const auto& entry : mergedInto_) groups.insert(entry.first);
            layerReferences_ = LayerOps::referencing(table_, groups);
        }
        numbers.insert(layerReferences_->begin(), layerReferences_->end());
    }
    for (const long long number : numbers) {
        // What the annotations wrote into the delta themselves names no merged group already; what a rewrite dropped is
        // written only where something names it (`revive`).
        if (pending.count(number) != 0 || delta.touches(number)) continue;
        const cos::XrefEntry* entry = table_.find(number);
        if (entry == nullptr || entry->type == cos::XrefEntryType::Free) continue;
        auto held = table_.fetch(number);
        auto written = table_.fetchWritten(number);
        if (!held || !written) continue;
        cos::CosObject value = onSurvivors(withoutSpans(std::move(held.value().object)));
        if (!(value == withoutSpans(std::move(written.value().object)))) pending.emplace(number, std::move(value));
    }
}

core::Result<std::map<long long, cos::CosObject>> MutationSinkImpl::withoutMerges()
{
    std::map<long long, cos::CosObject> out;
    if (mergedInto_.empty() && table_.readAs().empty()) return out;
    // Every object a merge may have changed, as the file before this save is read; then, over those, what this save composed
    // -- composed once more with no merge in force. The numbers are the save's: the book gives each name the number it had.
    std::set<long long> numbers;
    for (const auto& [number, value] : table_.readAs()) numbers.insert(number);
    if (layerReferences_) numbers.insert(layerReferences_->begin(), layerReferences_->end());
    for (const long long number : numbers) {
        if (auto held = table_.fetch(number)) out.emplace(number, withoutSpans(std::move(held.value().object)));
    }
    mergesSuspended_ = true;
    auto composed = delta();
    mergesSuspended_ = false;
    resolveMerges();
    if (!composed) return composed.error();
    for (const cos::ObjectChange& change : composed.value().changes()) {
        if (!change.written) {
            out.insert_or_assign(change.number, withoutSpans(change.object));
            continue;
        }
        cos::Parser parser{std::string_view(change.written->bytes)};
        if (auto parsed = parser.parseIndirectObject()) out.insert_or_assign(change.number, withoutSpans(std::move(parsed.value().object)));
    }
    return out;
}

core::Status MutationSinkImpl::reconcileLayers(cos::XrefTable& written) const
{
    if (!layers_) return core::Status{};
    const core::LayerTree read = LayerOps::read(written);
    const auto mismatch = [](const QString& where) {
        return core::Error{core::ErrorCode::Corrupted, QLatin1String("error.save.verifyFailed"), QStringLiteral("layers:") + where};
    };
    std::map<long long, const core::Layer*> listed;
    for (const core::Layer& layer : read.layers()) listed.emplace(layer.id.object, &layer);
    for (const core::Layer& layer : layers_->layers()) {
        if (layer.decoration) continue;
        const std::optional<long long> number = layerNumber(layer.id);
        if (!number) return mismatch(layer.id.toString());
        const auto found = listed.find(*number);
        if (found == listed.end()) return mismatch(QString::number(*number));
        if (found->second->name != layer.name) return mismatch(QStringLiteral("name:") + QString::number(*number));
    }
    for (const auto& merge : layers_->merges()) {
        if (const std::optional<long long> number = layerNumber(merge.first); number && listed.count(*number) != 0)
            return mismatch(QStringLiteral("merged:") + QString::number(*number));
    }
    return core::Status{};
}

// ==========================================================================================
// The tag tree (Stage 7 T18, D7-10, D7-48) -- see the header
// ==========================================================================================

core::Status MutationSinkImpl::setStructure(const core::TagTree& tags)
{
    if (core::Status valid = tags.validate(); !valid) return valid;
    // Every editable element must be one the disk holds: no command creates one, so an id the baseline does not know is
    // a tree from somewhere else.
    const core::TagTree& baseline = structureBaseline();
    for (const core::TagElement& element : tags.elements()) {
        if (element.isEditable() && baseline.find(element.id) == nullptr)
            return sinkError(core::ErrorCode::InvalidArgument, "error.tag.notWritten", element.id);
    }
    structure_ = tags;
    return core::Status{};
}

const core::TagTree& MutationSinkImpl::structureBaseline()
{
    if (!structureBaseline_) structureBaseline_ = StructureOps::read(table_);
    return *structureBaseline_;
}

core::Status MutationSinkImpl::composeStructureEdits(std::map<long long, cos::CosObject>& pending)
{
    if (!structure_) return core::Status{};
    const auto current = [&](long long number) -> std::optional<cos::CosObject> {
        if (const auto held = pending.find(number); held != pending.end()) return held->second;
        auto fetched = table_.fetch(number);
        if (!fetched) return std::nullopt;
        return withoutSpans(fetched.value().object);
    };
    return StructureOps::compose(table_, structureBaseline(), *structure_, current, gonePages(), pending);
}

core::Status MutationSinkImpl::reconcileStructure(cos::XrefTable& written) const
{
    if (!structure_) return core::Status{};
    return StructureOps::reconcile(written, *structure_);
}

// ==========================================================================================
// The metadata (Stage 8 T5, D8-8, D8-9) -- see the header
// ==========================================================================================

const MetadataOps::Reading& MutationSinkImpl::diskMetadata()
{
    if (!diskMetadata_) diskMetadata_ = MetadataOps::read(table_);
    return *diskMetadata_;
}

core::Status MutationSinkImpl::setMetadata(const core::Metadata& metadata)
{
    const MetadataOps::Reading& disk = diskMetadata();
    if (metadata.xmp.bytes() != disk.metadata.xmp.bytes()) {
        // A packet only where the document has one, and only one that parses (D8-8).
        if (disk.packetNumber <= 0 || metadata.xmp.isAbsent())
            return core::Error{core::ErrorCode::InvalidArgument, QLatin1String("error.metadata.noPacket"), QString()};
        if (!metadata.xmp.isParsed())
            return core::Error{core::ErrorCode::InvalidArgument, QLatin1String("error.metadata.packetInvalid"), QString()};
    }
    metadata_ = metadata;
    return core::Status{};
}

void MutationSinkImpl::setModified(const std::optional<QDateTime>& modified)
{
    if (modified) modified_ = *modified;
    else modified_.reset();
}

core::Status MutationSinkImpl::reconcileMetadata(cos::XrefTable& written) const
{
    return MetadataOps::reconcile(written, composedMetadata_);
}

// ==========================================================================================
// Flattening (Stage 8 T6, D8-11) -- see the header
// ==========================================================================================

core::Result<std::optional<std::pair<cos::CosObject, cos::CosObject>>>
MutationSinkImpl::flattenAppearance(const core::Annotation& annotation, cos::ObjectDelta& delta, AppearanceObjects& shared,
                                    const std::string& name)
{
    using Answer = std::optional<std::pair<cos::CosObject, cos::CosObject>>;
    // Ours to draw: a comment not yet saved, or an edit that redraws -- what the screen shows of it (D6-2).
    const Edit* edit = editOf(annotation.id);
    const bool ours = annotation.id.kind == core::AnnotationId::Kind::Created || (edit != nullptr && edit->redraw && !edit->restore);
    if (ours) {
        auto appearance = AppearanceStreamBuilder::normal(annotation, shared);
        if (!appearance) return appearance.error();
        cos::CosObject dictionary = appearance.value().dictionary;
        const long long number = delta.add(name + ":ap", std::move(appearance.value().dictionary), std::move(appearance.value().data));
        return Answer{std::make_pair(cos::CosObject::makeReference(number, 0), std::move(dictionary))};
    }
    // The file's: its dictionary as it is drawn now -- a version an undo restored, else the object, else as listed.
    std::optional<cos::CosObject> dictionary;
    if (edit != nullptr && edit->restore) {
        dictionary = *edit->restore;
    } else if (annotation.id.kind == core::AnnotationId::Kind::Object) {
        auto fetched = table_.fetch(annotation.id.object);
        if (fetched && fetched.value().object.isDictionary()) dictionary = withoutSpans(fetched.value().object);
    } else {
        dictionary = dictionaryOnDisk(annotation.id);
    }
    if (!dictionary) return Answer{};
    const auto resolved = [this](const cos::CosObject& value) -> std::optional<cos::CosObject> {
        if (!value.isReference()) return value;
        auto fetched = table_.fetch(value.reference().number);
        if (!fetched) return std::nullopt;
        return withoutSpans(fetched.value().object);
    };
    const std::optional<cos::CosObject> ap = resolved(dictionary->get("AP"));
    if (!ap || !ap->isDictionary()) return Answer{};
    cos::CosObject normal = ap->get("N");
    if (!normal.isReference()) {
        // A dictionary of states, chosen by `/AS`; a stream is never direct.
        const std::optional<cos::CosObject> states = resolved(normal);
        const cos::CosObject& state = dictionary->get("AS");
        if (!states || states->isStream() || !states->isDictionary() || !state.isName()) return Answer{};
        normal = states->get(state.text());
        if (!normal.isReference()) return Answer{};
    } else {
        auto target = table_.fetch(normal.reference().number);
        if (target && target.value().object.type() == cos::CosType::Dictionary) {
            const cos::CosObject& state = dictionary->get("AS");
            if (!state.isName()) return Answer{};
            normal = target.value().object.get(state.text());
            if (!normal.isReference()) return Answer{};
        }
    }
    auto form = table_.fetch(normal.reference().number);
    if (!form || !form.value().object.isStream()) return Answer{};
    return Answer{std::make_pair(normal, withoutSpans(form.value().object))};
}

core::Result<std::pair<cos::CosObject, std::string>> MutationSinkImpl::flattenForm(const core::PageDecoration& decoration,
                                                                                    const QString& id, cos::ObjectDelta& delta,
                                                                                    AppearanceObjects& shared, const std::string& name)
{
    std::vector<cos::CosObject::Entry> xobjects;
    std::string content;
    int index = 0;
    for (const core::Annotation& annotation : decoration.flatten->annotations) {
        auto appearance = flattenAppearance(annotation, delta, shared, name + ":" + std::to_string(index));
        if (!appearance) return appearance.error();
        if (!appearance.value()) continue;
        const std::optional<FlattenOps::FormGeometry> geometry = FlattenOps::geometryOf(appearance.value()->second);
        if (!geometry) continue;
        const std::optional<std::array<double, 6>> placed = FlattenOps::placement(*geometry, annotation.rect);
        if (!placed) continue;
        const std::string resource = FlattenOps::resourceName(index++);
        xobjects.push_back({resource, appearance.value()->first});
        const std::optional<std::array<double, 6>> turned =
            (annotation.flags & core::AnnotationFlag::NoRotate) != 0 ? FlattenOps::upright(annotation.rect, decoration.flatten->rotation)
                                                                     : std::nullopt;
        content += FlattenOps::drawing(resource, *placed, turned);
    }
    const cos::CosObject mark = DecorationOps::markedDictionary(id, decoration.kind);
    std::vector<cos::CosObject::Entry> entries{
        {"Type", cos::CosObject::makeName("XObject")},
        {"Subtype", cos::CosObject::makeName("Form")},
        {"BBox", cos::CosObject::makeArray({cos::CosObject::makeReal(decoration.box.left()), cos::CosObject::makeReal(decoration.box.bottom()),
                                            cos::CosObject::makeReal(decoration.box.right()), cos::CosObject::makeReal(decoration.box.top())})},
        {"Resources", cos::CosObject::makeDictionary({{"XObject", cos::CosObject::makeDictionary(std::move(xobjects))}})},
    };
    for (const cos::CosObject::Entry& entry : mark.entries()) entries.push_back(entry);
    return std::make_pair(cos::CosObject::makeStream(std::move(entries), cos::CosStreamData{}), std::move(content));
}

std::set<long long> MutationSinkImpl::flattenedWidgets() const
{
    std::set<long long> out;
    for (const auto& [key, widgets] : flattenedWidgets_) out.insert(widgets.begin(), widgets.end());
    return out;
}

void MutationSinkImpl::captureFormLedger()
{
    if (formHolder_ > 0) return;   // once: the tree as it was before any flatten
    const cos::CosObject& root = table_.trailer().get("Root");
    if (!root.isReference()) return;
    auto catalog = table_.fetch(root.reference().number);
    if (!catalog || !catalog.value().object.isDictionary()) return;
    const cos::CosObject& form = catalog.value().object.get("AcroForm");
    long long holder = root.reference().number;
    cos::CosObject formValue = form;
    if (form.isReference()) {
        holder = form.reference().number;
        auto fetched = table_.fetch(holder);
        if (!fetched || !fetched.value().object.isDictionary()) return;
        formValue = fetched.value().object;
        formLedger_.emplace(holder, withoutSpans(formValue));
    } else if (form.isDictionary()) {
        formLedger_.emplace(holder, withoutSpans(catalog.value().object));
    } else {
        return;
    }
    // Every node of the field tree, bounded.
    std::vector<long long> pending;
    for (const cos::CosObject& field : formValue.get("Fields").items()) {
        if (field.isReference()) pending.push_back(field.reference().number);
    }
    while (!pending.empty() && formLedger_.size() < 100000) {
        const long long number = pending.back();
        pending.pop_back();
        if (formLedger_.count(number) != 0) continue;
        auto fetched = table_.fetch(number);
        if (!fetched || !fetched.value().object.isDictionary()) continue;
        formLedger_.emplace(number, withoutSpans(fetched.value().object));
        for (const cos::CosObject& kid : fetched.value().object.get("Kids").items()) {
            if (kid.isReference()) pending.push_back(kid.reference().number);
        }
    }
    formHolder_ = holder;
}

core::Status MutationSinkImpl::composeFlattenedFields(std::map<long long, cos::CosObject>& pending)
{
    if (formHolder_ <= 0) return core::Status{};
    // The holder may be the catalog another step of this compose changed: its other keys as that step left them.
    std::map<long long, cos::CosObject> ledger = formLedger_;
    if (const auto held = pending.find(formHolder_); held != pending.end()) {
        const cos::CosObject& form = formLedger_.at(formHolder_).get("AcroForm");
        if (form.isDictionary()) ledger[formHolder_] = AnnotationOps::withEntry(held->second, "AcroForm", form);
    }
    const std::map<long long, cos::CosObject> wanted = FlattenOps::withoutFields(ledger, formHolder_, flattenedWidgets());
    for (const auto& [number, value] : wanted) {
        if (const auto held = pending.find(number); held != pending.end()) {
            if (!(held->second == value)) held->second = value;
            continue;
        }
        auto fetched = table_.fetch(number);
        if (fetched && withoutSpans(fetched.value().object) == value) continue;
        pending.emplace(number, value);
    }
    return core::Status{};
}

core::Status MutationSinkImpl::reconcileFlattenedFields(cos::XrefTable& written) const
{
    if (formHolder_ <= 0) return core::Status{};
    const std::set<long long> baked = flattenedWidgets();
    if (baked.empty()) return core::Status{};
    auto holder = written.fetch(formHolder_);
    if (!holder || !holder.value().object.isDictionary()) return core::Status{};
    const cos::CosObject form = holder.value().object.has("Fields") ? holder.value().object : holder.value().object.get("AcroForm");
    std::vector<long long> pending;
    std::set<long long> seen;
    for (const cos::CosObject& field : form.get("Fields").items())
        if (field.isReference()) pending.push_back(field.reference().number);
    while (!pending.empty() && seen.size() < 100000) {
        const long long number = pending.back();
        pending.pop_back();
        if (!seen.insert(number).second) continue;
        if (baked.count(number) != 0)
            return core::Error{core::ErrorCode::Corrupted, QLatin1String("error.save.verifyFailed"),
                               QStringLiteral("flatten:field:%1").arg(number)};
        auto fetched = written.fetch(number);
        if (!fetched) continue;
        for (const cos::CosObject& kid : fetched.value().object.get("Kids").items())
            if (kid.isReference()) pending.push_back(kid.reference().number);
    }
    return core::Status{};
}


// ==========================================================================================
// Form fields' values (Stage 9 T5, D9-1, D9-3, D9-4, D9-5, D9-7) -- see the header
// ==========================================================================================

const core::FormModel::Reading& MutationSinkImpl::diskForms()
{
    if (!diskForms_) diskForms_ = FormReader::read(table_, diskWalk_);
    return *diskForms_;
}

core::Status MutationSinkImpl::setFieldValues(const std::vector<core::FormField>& fields)
{
    const auto refused = [](const char* key, const QString& context) {
        return core::Error{core::ErrorCode::InvalidArgument, QLatin1String(key), context};
    };
    const core::FormModel::Reading& disk = diskForms();
    std::vector<const core::FormField*> onDisk;
    // EVERYTHING VALIDATED FIRST, so a refusal changes nothing.
    for (const core::FormField& field : fields) {
        if (field.id.kind != core::FieldId::Kind::Object) return refused("error.form.fieldNotWritable", field.name);
        const auto found = std::find_if(disk.fields.begin(), disk.fields.end(),
                                        [&field](const core::FormField& read) { return read.id == field.id; });
        if (found == disk.fields.end()) return refused("error.form.noField", field.name);
        // D9-5: a password field's value is never written, nor drawn; what a script sets of it besides (T9) is.
        if (field.isPassword() && (field.value != found->value || field.display)) return refused("error.form.passwordNotStored", field.name);
        for (const core::FieldWidget& widget : field.widgets) {
            if (widget.object < 0) return refused("error.form.fieldNotWritable", field.name);
        }
        // A change it cannot draw is refused when it is asked for, not at the compose: a dry build into scratch objects.
        if (field.display) {
            CollectedAppearanceObjects scratch;
            for (int w = 0; w < static_cast<int>(field.widgets.size()); ++w) {
                auto built = FieldAppearanceBuilder::build(field, w, *field.display, scratch);
                if (!built) return built.error();
            }
        }
        onDisk.push_back(&*found);
    }
    for (std::size_t i = 0; i < fields.size(); ++i) {
        const core::FormField& field = fields[i];
        // Each dictionary as the file has it before RawPage first writes it -- what a field back to its own is written as.
        const auto keep = [this](long long number) {
            if (fieldOriginals_.count(number) != 0) return;
            auto fetched = table_.fetch(number);
            if (fetched && fetched.value().object.isDictionary()) fieldOriginals_.emplace(number, withoutSpans(fetched.value().object));
        };
        keep(field.id.object);
        for (const core::FieldWidget& widget : field.widgets) keep(widget.object);
        const auto shown = diskDisplay_.find(field.id);
        const std::optional<QString> written = shown != diskDisplay_.end() ? std::optional<QString>(shown->second) : std::nullopt;
        // Back to the file's own when its value, its display and -- since T9 (D9-4) -- its properties are the file's.
        if (field.value == onDisk[i]->value && field.display == written && FormFieldOps::sameProperties(field, *onDisk[i]))
            fieldValues_.erase(field.id);
        else fieldValues_.insert_or_assign(field.id, field);
    }
    return core::Status{};
}

core::Result<const std::vector<FieldAppearances>*> MutationSinkImpl::fieldAppearances(const core::FormField& field,
                                                                                    AppearanceObjects& objects)
{
    using Call = FieldObjectCall;
    FieldBuild& held = fieldBuilds_[field.id];
    if (!held.built.empty() && held.field == field) {
        // The same field, the same value: each request again, and each must be answered as it was.
        bool same = true;
        for (const Call& call : held.calls) {
            cos::CosRef got;
            switch (call.kind) {
            case Call::Kind::Shared: got = objects.shared(call.key, call.object); break;
            case Call::Kind::Stream: got = objects.sharedStream(call.key, call.object, call.data); break;
            case Call::Kind::Reserved: got = objects.reserved(call.key); break;
            }
            if (!(got == call.answered)) {
                same = false;
                break;
            }
        }
        if (same) {
            ++fieldBuildsReused_;
            return &held.built;
        }
    }
    // Built anew, every request it makes of the compose's objects recorded with its answer.
    class Recording final : public AppearanceObjects {
    public:
        Recording(AppearanceObjects& inner, std::vector<Call>& calls) : inner_(inner), calls_(calls) {}
        cos::CosRef shared(const std::string& key, cos::CosObject object) override
        {
            const cos::CosRef at = inner_.shared(key, object);
            calls_.push_back(Call{Call::Kind::Shared, key, std::move(object), std::string(), at});
            return at;
        }
        cos::CosRef sharedStream(const std::string& key, cos::CosObject dictionary, std::string data) override
        {
            const cos::CosRef at = inner_.sharedStream(key, dictionary, data);
            calls_.push_back(Call{Call::Kind::Stream, key, std::move(dictionary), std::move(data), at});
            return at;
        }
        cos::CosRef reserved(const std::string& key) override
        {
            const cos::CosRef at = inner_.reserved(key);
            calls_.push_back(Call{Call::Kind::Reserved, key, cos::CosObject::makeNull(), std::string(), at});
            return at;
        }

    private:
        AppearanceObjects& inner_;
        std::vector<Call>& calls_;
    };
    FieldBuild fresh;
    fresh.field = field;
    Recording recording(objects, fresh.calls);
    const QString display = field.display.value_or(field.displayText());
    for (int w = 0; w < static_cast<int>(field.widgets.size()); ++w) {
        auto built = FieldAppearanceBuilder::build(field, w, display, recording);
        if (!built) {
            fieldBuilds_.erase(field.id);
            return built.error();
        }
        fresh.built.push_back(std::move(built).value());
    }
    ++fieldBuildsMade_;
    held = std::move(fresh);
    return &held.built;
}

core::Status MutationSinkImpl::composeFieldValues(cos::ObjectDelta& delta, std::map<long long, cos::CosObject>& pending)
{
    composedFields_.clear();
    if (fieldValues_.empty()) return core::Status{};
    DeltaObjects shared(*this, delta);
    std::map<long long, cos::CosObject> written;   // this step's dictionaries
    const FormFieldOps::Lookup current = [&](long long number) -> std::optional<cos::CosObject> {
        if (const auto at = written.find(number); at != written.end()) return at->second;
        if (const auto held = pending.find(number); held != pending.end()) return held->second;
        auto fetched = table_.fetch(number);
        if (!fetched || !fetched.value().object.isDictionary()) return std::nullopt;
        return withoutSpans(fetched.value().object);
    };
    const auto gone = [](long long number) { return sinkError(core::ErrorCode::Corrupted, "error.form.fieldGone", number); };
    // T9 (D9-4): each of the field's objects with the properties it does not hold as the file does.
    const core::FormModel::Reading& disk = diskForms();
    const auto withProperties = [&](const core::FormField& field) -> core::Status {
        const auto read = std::find_if(disk.fields.begin(), disk.fields.end(), [&field](const core::FormField& f) { return f.id == field.id; });
        if (read == disk.fields.end()) return gone(field.id.object);
        if (FormFieldOps::sameProperties(field, *read)) return core::Status{};
        std::set<long long> objects{field.id.object};
        for (const core::FieldWidget& widget : field.widgets) objects.insert(widget.object);
        for (const long long n : objects) {
            std::optional<cos::CosObject> now = current(n);
            if (!now) return gone(n);
            written.insert_or_assign(n, FormFieldOps::withProperties(*now, n, field, *read, current));
        }
        return core::Status{};
    };
    std::vector<cos::CosObject::Entry> fonts;
    for (const auto& [id, field] : fieldValues_) {
        const long long number = id.object;
        FormFieldOps::Expected expected;
        expected.field = number;
        if (!field.display) {
            // THE FILE'S OWN (D9-4): each key a value owns, as the dictionary had it before RawPage first wrote it.
            std::set<long long> objects{number};
            for (const core::FieldWidget& widget : field.widgets) objects.insert(widget.object);
            for (const long long n : objects) {
                const std::optional<cos::CosObject> now = current(n);
                const auto was = fieldOriginals_.find(n);
                if (!now || was == fieldOriginals_.end()) return gone(n);
                std::vector<std::string> keys;
                if (n == number) keys = FormFieldOps::fieldKeys();
                const bool widget = std::any_of(field.widgets.begin(), field.widgets.end(),
                                                [n](const core::FieldWidget& w) { return w.object == n; });
                if (widget) {
                    for (const std::string& key : FormFieldOps::widgetKeys())
                        if (std::find(keys.begin(), keys.end(), key) == keys.end()) keys.push_back(key);
                }
                written.insert_or_assign(n, FormFieldOps::restored(*now, was->second, keys));
            }
            if (const cos::CosObject* value = fieldOriginals_.at(number).find("V")) expected.value = *value;
            for (const core::FieldWidget& widget : field.widgets) {
                const cos::CosObject* state = fieldOriginals_.at(widget.object).find("AS");
                expected.states.emplace_back(widget.object, state != nullptr ? std::optional<cos::CosObject>(*state) : std::nullopt);
            }
            if (core::Status properties = withProperties(field); !properties) return properties;
            composedFields_.push_back(std::move(expected));
            continue;
        }
        // RAWPAGE'S OWN (D9-7): each widget's appearance, then the field's value.
        auto built = fieldAppearances(field, shared);
        if (!built) return built.error();
        const std::vector<FieldAppearances>& appearances = *built.value();
        const QString da = appearances.empty() ? QString() : appearances.front().da;
        for (std::size_t i = 0; i < field.widgets.size() && i < appearances.size(); ++i) {
            const long long at = field.widgets[i].object;
            std::optional<cos::CosObject> now = current(at);
            if (!now) return gone(at);
            cos::CosObject dictionary = std::move(*now);
            // A widget of its own keeps no `/DA` of its own: the field's is the one written.
            if (at != number && dictionary.has("DA") && !da.isEmpty())
                dictionary = AnnotationOps::withEntry(dictionary, "DA", cos::CosObject::makeString(da.toStdString()));
            written.insert_or_assign(at, FieldAppearanceBuilder::applied(dictionary, appearances[i], shared, "fieldw:" + std::to_string(at)));
            for (const cos::CosObject::Entry& font : appearances[i].resourceFonts) {
                if (std::none_of(fonts.begin(), fonts.end(), [&font](const cos::CosObject::Entry& e) { return e.key == font.key; }))
                    fonts.push_back(font);
            }
            expected.states.emplace_back(at, appearances[i].state.isEmpty()
                                                 ? std::nullopt
                                                 : std::optional<cos::CosObject>(cos::CosObject::makeName(appearances[i].state.toStdString())));
        }
        const std::optional<cos::CosObject> now = current(number);
        if (!now) return gone(number);
        auto valued = FormFieldOps::valued(*now, field, da);
        if (!valued) return valued.error();
        written.insert_or_assign(number, std::move(valued).value());
        if (core::Status properties = withProperties(field); !properties) return properties;
        expected.value = FormFieldOps::valueObject(field.value);
        composedFields_.push_back(std::move(expected));
    }
    // `/AcroForm /DR /Font`: every resource a written `/DA` names.
    auto resources = FormFieldOps::withResourceFonts(table_.trailer().get("Root"), current, fonts);
    if (!resources) return resources.error();
    for (auto& [number, dictionary] : resources.value()) written.insert_or_assign(number, std::move(dictionary));
    for (auto& [number, dictionary] : written) {
        // An object another step wrote straight into the delta cannot be written twice (an annotation edit of a widget).
        if (delta.touches(number)) return sinkError(core::ErrorCode::Corrupted, "error.form.writtenTwice", number);
        pending.insert_or_assign(number, std::move(dictionary));
    }
    return core::Status{};
}

core::Status MutationSinkImpl::reconcileFields(cos::XrefTable& written) const
{
    return FormFieldOps::reconcile(written, composedFields_);
}

// ==========================================================================================
// Clear the form when the document opens (Stage 9 T9, D9-20) -- see `setFormClearsOnOpen` in core/backend.h
// ==========================================================================================

core::Status MutationSinkImpl::setFormClearsOnOpen(bool clear)
{
    const core::FormModel::Reading& disk = diskForms();
    if (!disk.present) return sinkError(core::ErrorCode::InvalidArgument, "error.form.noForm", -1);
    const bool onDisk = disk.openAction && disk.openAction->type == QLatin1String("ResetForm");
    if (clear == onDisk) clearOnOpen_.reset();
    else clearOnOpen_ = clear;
    return core::Status{};
}

core::Status MutationSinkImpl::composeOpenAction(std::map<long long, cos::CosObject>& pending)
{
    if (!clearOnOpen_) return core::Status{};
    const cos::CosObject& root = table_.trailer().get("Root");
    if (!root.isReference()) return sinkError(core::ErrorCode::Corrupted, "error.form.noForm", -1);
    const long long number = root.reference().number;
    cos::CosObject catalog;
    if (const auto held = pending.find(number); held != pending.end()) {
        catalog = held->second;
    } else {
        auto fetched = table_.fetch(number);
        if (!fetched || !fetched.value().object.isDictionary()) return sinkError(core::ErrorCode::Corrupted, "error.form.noForm", number);
        catalog = withoutSpans(fetched.value().object);
    }
    const cos::CosObject* old = catalog.find("OpenAction");
    const auto resolved = [this](const cos::CosObject& value) -> std::optional<cos::CosObject> {
        if (!value.isReference()) return value;
        auto fetched = table_.fetch(value.reference().number);
        if (!fetched) return std::nullopt;
        return withoutSpans(fetched.value().object);
    };
    if (*clearOnOpen_) {
        // A ResetForm of every field, then whatever the document opened with -- a destination array as a GoTo.
        std::vector<cos::CosObject::Entry> reset{{"Type", cos::CosObject::makeName("Action")},
                                                 {"S", cos::CosObject::makeName("ResetForm")}};
        if (old != nullptr) {
            const std::optional<cos::CosObject> value = resolved(*old);
            if (value && value->isArray()) {
                reset.push_back({"Next", cos::CosObject::makeDictionary({{"Type", cos::CosObject::makeName("Action")},
                                                                        {"S", cos::CosObject::makeName("GoTo")},
                                                                        {"D", *old}})});
            } else if (value && value->isDictionary()) {
                reset.push_back({"Next", *old});
            }
        }
        catalog = AnnotationOps::withEntry(catalog, "OpenAction", cos::CosObject::makeDictionary(std::move(reset)));
    } else {
        // The ResetForm taken away: what followed it opens the document now.
        const std::optional<cos::CosObject> action = old != nullptr ? resolved(*old) : std::nullopt;
        const cos::CosObject* next = action && action->isDictionary() ? action->find("Next") : nullptr;
        std::vector<cos::CosObject> chain;
        if (next != nullptr) {
            if (next->isArray()) chain = next->items();
            else chain.push_back(*next);
        }
        if (chain.empty()) {
            catalog = catalog.has("OpenAction") ? AnnotationOps::withoutEntry(catalog, "OpenAction") : catalog;
        } else if (chain.size() == 1) {
            catalog = AnnotationOps::withEntry(catalog, "OpenAction", chain.front());
        } else {
            // The first, with its own /Next and then the rest after it -- the order they ran in (ISO 32000-1 §12.6.2).
            std::optional<cos::CosObject> first = resolved(chain.front());
            if (!first || !first->isDictionary()) return sinkError(core::ErrorCode::Corrupted, "error.form.openActionUnreadable", number);
            std::vector<cos::CosObject> rest;
            if (const cos::CosObject* own = first->find("Next")) {
                if (own->isArray()) rest = own->items();
                else rest.push_back(*own);
            }
            rest.insert(rest.end(), chain.begin() + 1, chain.end());
            catalog = AnnotationOps::withEntry(catalog, "OpenAction",
                                               AnnotationOps::withEntry(*first, "Next", cos::CosObject::makeArray(std::move(rest))));
        }
    }
    pending.insert_or_assign(number, std::move(catalog));
    return core::Status{};
}

} // namespace rawpage::pdf::ops
