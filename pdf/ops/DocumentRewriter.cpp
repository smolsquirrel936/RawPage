// pdf/ops/DocumentRewriter -- implementation. Stage 8 T4, D8-3. The header says what each step does and why.

#include "pdf/ops/DocumentRewriter.h"

#include "pdf/cos/IncrementalWriter.h"
#include "pdf/cos/Parser.h"
#include "pdf/cos/Linearizer.h"
#include "pdf/cos/WritePlan.h"
#include "pdf/cos/XrefRepair.h"
#include "pdf/cos/XrefTable.h"
#include "pdf/ops/ConformanceChecker.h"
#include "pdf/ops/ConformanceRepair.h"
#include "pdf/ops/ExportOps.h"
#include "pdf/ops/FlattenOps.h"
#include "pdf/ops/MetadataOps.h"
#include "pdf/ops/OptimizeOps.h"
#include "pdf/ops/PageOps.h"
#include "pdf/ops/SpaceAudit.h"
#include "pdf/ops/SignatureFields.h"

#include <QFile>

#include <algorithm>
#include <map>
#include <mutex>
#include <optional>
#include <set>
#include <utility>

namespace rawpage::pdf::ops {
namespace {

std::mutex& faultMutex()
{
    static std::mutex mutex;
    return mutex;
}

DocumentRewriter::WriteFault& faultSlot()
{
    static DocumentRewriter::WriteFault fault;
    return fault;
}

DocumentRewriter::OpenedObserver& openedSlot()
{
    static DocumentRewriter::OpenedObserver observer;
    return observer;
}

// The observer called outside the lock, so it may sleep without holding up a fault being set.
void openedForTesting(const QString& path)
{
    DocumentRewriter::OpenedObserver observer;
    {
        const std::lock_guard<std::mutex> guard(faultMutex());
        observer = openedSlot();
    }
    if (observer) observer(path);
}

core::Error cancelled()
{
    return core::Error{core::ErrorCode::Cancelled, QLatin1String("error.rewrite.cancelled"), QString()};
}

core::Error verifyFailed(const char* what)
{
    return core::Error{core::ErrorCode::Corrupted, QLatin1String("error.rewrite.verifyFailed"), QLatin1String(what)};
}

bool proceed(const core::RewriteProgress& progress, int done)
{
    return !progress || progress(done, DocumentRewriter::kSteps);
}

cos::CosObject without(const cos::CosObject& dictionary, const std::set<std::string>& keys)
{
    std::vector<cos::CosObject::Entry> entries;
    for (const cos::CosObject::Entry& entry : dictionary.entries())
        if (keys.count(entry.key) == 0) entries.push_back(entry);
    return cos::CosObject::makeDictionary(std::move(entries));
}

// An object as the verify compares it: spans cleared, a stream as its dictionary but `/Length` and its encoded bytes.
cos::CosObject comparable(cos::XrefTable& table, long long number, const std::set<std::string>& dropKeys = {})
{
    auto fetched = table.fetch(number);
    if (!fetched) return cos::CosObject::makeName("#unfetchable");
    cos::CosObject value = fetched.value().object;
    value.clearSpansRecursively();
    std::set<std::string> keys = dropKeys;
    if (value.isStream()) keys.insert("Length");
    cos::CosObject out = keys.empty() ? value : without(value, keys);
    if (value.isStream())
        out.insert("#data", cos::CosObject::makeString(std::string(fetched.value().object.rawStreamData(table.sourceOf(number)))));
    return out;
}

// A page's inheritable attribute as a reader reads it: its own, or the nearest node's above it through `/Parent`.
std::optional<cos::CosObject> effective(cos::XrefTable& table, long long page, const char* key)
{
    long long at = page;
    std::set<long long> met;
    for (int depth = 0; depth <= cos::writeplan::kMaxTreeDepth && at > 0 && met.insert(at).second; ++depth) {
        auto fetched = table.fetch(at);
        if (!fetched) return std::nullopt;
        const cos::CosObject& value = fetched.value().object;
        if (const cos::CosObject* held = value.find(key)) {
            cos::CosObject copy = *held;
            copy.clearSpansRecursively();
            return copy;
        }
        const cos::CosObject& parent = value.get("Parent");
        at = parent.isReference() ? parent.reference().number : -1;
    }
    return std::nullopt;
}

QString versionText(int version)
{
    return QStringLiteral("%1.%2").arg(version / 10).arg(version % 10);
}

} // namespace

void DocumentRewriter::setWriteFaultForTesting(WriteFault fault)
{
    const std::lock_guard<std::mutex> guard(faultMutex());
    faultSlot() = std::move(fault);
}

void DocumentRewriter::setOpenedObserverForTesting(OpenedObserver observer)
{
    const std::lock_guard<std::mutex> guard(faultMutex());
    openedSlot() = std::move(observer);
}

core::Result<DocumentRewriter::Made> DocumentRewriter::make(std::string_view source, const core::RewriteOptions& options,
                                                            const core::RewriteProgress& progress, const core::RewriteEngine& engine,
                                                            const QString& producer)
{
    auto first = makeOnce(source, options, progress, engine, false, producer);
    if (!first || !options.conformance.target) return first;

    // --- Stage 8 T11 (D8-19): THE WRITTEN FILE CHECKED, AND THE CLAIM WRITTEN LAST ---------------------------------
    // Anything left but the identification's absence, and the copy claims nothing: the person is told what is left.
    const core::ConformanceTarget target = *options.conformance.target;
    Made& made = first.value();
    const auto left = [target](const core::ConformanceReports& reports) -> std::optional<core::ConformanceReport> {
        const core::ConformanceReport* report = reports.of(target);
        if (report == nullptr) return std::nullopt;
        return *report;
    };
    const auto onlyIdentification = [](const core::ConformanceReport& report) {
        if (!report.omitted.empty()) return false;
        for (const core::ConformanceViolation& violation : report.violations)
            if (violation.rule != QLatin1String("identification")) return false;
        return true;
    };
    auto checked = ConformanceChecker::check(made.file.bytes);
    if (!checked) return checked.error();
    std::optional<core::ConformanceReport> report = left(checked.value());
    if (!report) return core::Error{core::ErrorCode::InvalidArgument, QLatin1String("error.rewrite.verifyFailed"), QStringLiteral("conformance")};
    made.report.conformance = *report;
    made.report.claimed = false;
    if (!onlyIdentification(*report)) return first;

    core::RewriteOptions again = options;
    again.optimize = core::OptimizeOptions{};
    // The producer is in those bytes already (the first run wrote it); the second adds the claim alone.
    auto second = makeOnce(made.file.bytes, again, progress, engine, true, QString());
    if (!second) {
        if (second.error().code == core::ErrorCode::Cancelled) return second.error();
        made.report.entries.push_back({QStringLiteral("conformance.notIdentified"), -1, QString(second.error().messageKey)});
        return first;
    }
    auto confirmed = ConformanceChecker::check(second.value().file.bytes);
    if (!confirmed) return confirmed.error();
    std::optional<core::ConformanceReport> final = left(confirmed.value());
    if (!final || !final->conforms() || !final->claimed) {
        // The claim did not hold in the file that carries it: that file is not kept. The first is, claiming nothing.
        if (final) made.report.conformance = *final;
        made.report.entries.push_back({QStringLiteral("conformance.notIdentified"), -1, QStringLiteral("check")});
        return first;
    }
    Made out = std::move(second).value();
    std::vector<core::RewriteEntry> entries = std::move(made.report.entries);
    entries.insert(entries.end(), out.report.entries.begin(), out.report.entries.end());
    out.report.entries = std::move(entries);
    out.report.signaturesRemoved = made.report.signaturesRemoved;
    out.producer = made.producer;
    out.producerPacket = made.producerPacket;
    out.report.conformance = *final;
    out.report.claimed = true;
    return out;
}

core::Result<DocumentRewriter::Made> DocumentRewriter::makeOnce(std::string_view source, const core::RewriteOptions& options,
                                                                const core::RewriteProgress& progress,
                                                                const core::RewriteEngine& engine, bool identifying,
                                                                const QString& producer)
{
    if (!proceed(progress, 0)) return cancelled();
    Made made;
    // WHAT THE TABLE READS: the source IN PLACE until a pass appends an update, and then `made.prepared`, made ONCE at
    // its size -- the source and the update (Stage 8 guide I-23: a copy of a 200 MB scan held the source, a whole copy
    // of it made before any pass had run, and that copy grown by doubling, 1.35 GB of live heap at its peak).
    std::string_view current = source;
    const auto appended = [&made, &current](std::string_view update) {
        std::string next;
        next.reserve(current.size() + update.size());
        next.append(current);
        next.append(update);
        made.prepared = std::move(next);
        current = made.prepared;
    };
    std::optional<cos::OpenedFile> opened;
    {
        auto first = cos::openWithRepair(current);
        if (!first) return first.error();
        opened.emplace(std::move(first).value());
    }
    if (opened->table.isEncrypted())
        return core::Error{core::ErrorCode::Unsupported, QLatin1String("error.pdf.encrypted"), QString()};
    // A catalog that is no dictionary: a document only a repair can read, whose copy could only be read by one too --
    // refused here, as `Linearizer` refuses it, rather than written and refused by the verify (`fuzz_rewrite`'s mutations).
    {
        const cos::CosObject& root = opened->table.trailer().get("Root");
        auto catalog = root.isReference() ? opened->table.fetch(root.reference().number) : core::Result<cos::IndirectObject>(cancelled());
        if (!catalog || catalog.value().object.type() != cos::CosType::Dictionary)
            return core::Error{core::ErrorCode::ParseFailure, QLatin1String("error.pdf.writeNoRoot"), QString()};
    }

    // --- The passes. T4's one: a signature's value is not carried into a copy (D8-35). -------------------------
    {
        const std::vector<SignatureFields::Signed> signedList = SignatureFields::signedFields(opened->table);
        cos::ObjectDelta delta(opened->table);
        for (const SignatureFields::Signed& field : signedList) {
            if (field.number < 0) continue;   // a direct field: left, and the verify refuses what is left
            auto fetched = opened->table.fetch(field.number);
            if (!fetched || !fetched.value().object.isDictionary() || fetched.value().object.isStream()) continue;
            delta.replace(field.number, without(fetched.value().object, {"V"}));
            made.report.entries.push_back({QStringLiteral("rewrite.signatureRemoved"), field.number,
                                           QString::fromLatin1(field.name.data(), static_cast<qsizetype>(field.name.size()))});
            ++made.report.signaturesRemoved;
        }
        const cos::CosObject& root = opened->table.trailer().get("Root");
        if (!signedList.empty() && root.isReference()) {
            auto catalog = opened->table.fetch(root.reference().number);
            if (catalog && catalog.value().object.has("Perms") && !delta.touches(root.reference().number)) {
                delta.replace(root.reference().number, without(catalog.value().object, {"Perms"}));
                made.report.entries.push_back({QStringLiteral("rewrite.permsRemoved"), root.reference().number, QString()});
            }
        }
        if (!delta.isEmpty()) {
            cos::IncrementalWriter::protectOriginal(opened->table, delta);
            auto update = cos::IncrementalWriter::appendComplete(current, opened->table, delta);
            if (!update) return update.error();
            opened.reset();   // its table views the buffer the append is about to replace
            appended(update.value().bytes);
            auto again = cos::openWithRepair(current);
            if (!again) return again.error();
            opened.emplace(std::move(again).value());
        }
    }

    // Stage 8 T11: a conforming copy embeds the fonts it draws and has no LZW stream -- T8's and T7's passes, asked for.
    const std::optional<core::ConformanceTarget> target = options.conformance.target;
    core::OptimizeOptions optimize = options.optimize;
    if (target && !identifying) {
        optimize.fonts.embedMissing = true;
        optimize.lzwAlways = true;
    }
    // Asked again inside the passes, per image and font (Stage 8 T9, guide A-60): a scan's pass is minutes long.
    const std::function<bool()> stop = [&progress] { return !proceed(progress, 0); };
    // One complete section over what the passes before left, then the table read again over it.
    const auto compose = [&](cos::ObjectDelta& delta) -> core::Status {
        if (delta.isEmpty() && !delta.infoDropped() && !delta.info()) return core::Status{};
        cos::IncrementalWriter::protectOriginal(opened->table, delta);
        auto update = cos::IncrementalWriter::appendComplete(current, opened->table, delta);
        if (!update) return update.error();
        opened.reset();
        appended(update.value().bytes);
        auto again = cos::openWithRepair(current);
        if (!again) return again.error();
        opened.emplace(std::move(again).value());
        return core::Status{};
    };

    // --- Stage 8 guide I-35 (D8-9): the copy's producer, before the passes that may discard it or repair from it ------
    if (!identifying && !producer.isEmpty()) {
        cos::ObjectDelta delta(opened->table);
        auto produced = MetadataOps::produce(opened->table, producer, delta);
        if (!produced) return produced.error();
        made.producer = producer;
        made.producerPacket = produced.value().packetWritten;
        if (core::Status composed = compose(delta); !composed) return composed.error();
    }

    // --- Stage 8 T7: the optimizing passes (D8-14, D8-16), one complete section over what the passes before left. ------
    if (optimize.any()) {
        cos::ObjectDelta delta(opened->table);
        std::vector<core::RewriteEntry> entries;
        if (core::Status ran = OptimizeOps::run(opened->table, optimize, engine, delta, entries, stop); !ran) return ran.error();
        made.report.entries.insert(made.report.entries.end(), entries.begin(), entries.end());
        if (!delta.isEmpty() || delta.infoDropped()) {
            cos::IncrementalWriter::protectOriginal(opened->table, delta);
            auto update = cos::IncrementalWriter::appendComplete(current, opened->table, delta);
            if (!update) return update.error();
            opened.reset();
            appended(update.value().bytes);
            auto again = cos::openWithRepair(current);
            if (!again) return again.error();
            opened.emplace(std::move(again).value());
        }
    }

    // --- Stage 8 T11: a conforming copy's own passes (D8-12, D8-19) -- or, the second time, only its claim ----------
    if (target && !identifying) {
        bool pagesDrawn = false;
        // A page whose transparency part 1 forbids becomes a picture of itself. Not for X-1a, which forbids it too: the
        // picture is RGB, which X-1a forbids as well, so the copy is refused either way and keeps its vectors.
        if (*target == core::ConformanceTarget::PdfA1b) {
            cos::ObjectDelta delta(opened->table);
            std::vector<core::RewriteEntry> entries;
            if (core::Status ran = FlattenOps::flattenTransparentPages(opened->table, current, engine, options.conformance.flattenDpi,
                                                                       delta, entries, stop);
                !ran)
                return ran.error();
            pagesDrawn = std::any_of(entries.begin(), entries.end(), [](const core::RewriteEntry& entry) { return entry.key == QLatin1String("conformance.pageFlattened"); });
            made.report.entries.insert(made.report.entries.end(), entries.begin(), entries.end());
            if (core::Status composed = compose(delta); !composed) return composed.error();
        }
        cos::ObjectDelta delta(opened->table);
        std::vector<core::RewriteEntry> entries;
        if (core::Status ran = ConformanceRepair::run(opened->table, *target, delta, entries, pagesDrawn); !ran) return ran.error();
        made.report.entries.insert(made.report.entries.end(), entries.begin(), entries.end());
        if (core::Status composed = compose(delta); !composed) return composed.error();
    } else if (target && identifying) {
        cos::ObjectDelta delta(opened->table);
        std::vector<core::RewriteEntry> entries;
        if (core::Status ran = ConformanceRepair::identify(opened->table, *target, delta, entries); !ran) return ran.error();
        made.report.entries.insert(made.report.entries.end(), entries.begin(), entries.end());
        if (core::Status composed = compose(delta); !composed) return composed.error();
    }

    // --- The writer ----------------------------------------------------------------------------------------------
    if (!proceed(progress, 1)) return cancelled();
    // PDF/A-1b and X-1a are PDF 1.4's: no object stream, no cross-reference stream (Stage 8 T11).
    const bool packable = !(target && (*target == core::ConformanceTarget::PdfA1b || *target == core::ConformanceTarget::PdfX1a));
    const cos::WriteOptions writeOptions{options.objectStreams && packable, options.renumber, options.version};
    auto written = options.linearize ? cos::Linearizer::write(current, opened->table, writeOptions)
                                     : cos::FullWriter::rewrite(current, opened->table, writeOptions);
    if (!written) return written.error();
    made.file = std::move(written).value();

    core::RewriteReport& report = made.report;
    report.header = QString::fromLatin1(made.file.header.data(), static_cast<qsizetype>(made.file.header.size()));
    report.versionWritten = made.file.versionWritten;
    report.linearized = options.linearize;
    report.objects = static_cast<long long>(made.file.kept.size());
    report.objectStreams = made.file.objectStreams;
    report.packed = made.file.packed;
    report.bytes = static_cast<qint64>(made.file.bytes.size());
    if (auto walk = PageOps::walk(opened->table)) report.pages = static_cast<int>(walk.value().pages.size());
    for (const cos::VersionNeed& need : made.file.versionNeeds)
        report.entries.push_back({QStringLiteral("rewrite.versionNeeds"), need.object,
                                  QString::fromStdString(need.feature) + QLatin1Char(' ') + versionText(need.version)});
    if (made.file.packingWithheld) report.entries.push_back({QStringLiteral("rewrite.packingWithheld"), -1, versionText(options.version)});
    // What the writer was given, owned by what is returned: the source itself where no pass appended.
    if (made.prepared.empty()) {
        opened.reset();
        made.prepared.assign(source.data(), source.size());
    }
    return made;
}

core::Status DocumentRewriter::verify(std::string_view written, const Made& made, const core::RewriteOptions& options)
{
    auto reopened = cos::openWithRepair(written);
    if (!reopened || !reopened.value().usedOriginalXref || reopened.value().report.requiresSaveAs()) return verifyFailed("repair");
    cos::XrefTable& table = reopened.value().table;
    auto preparedOpen = cos::openWithRepair(made.prepared);
    if (!preparedOpen) return verifyFailed("prepared");
    cos::XrefTable& before = preparedOpen.value().table;

    // The header planned, and the version where one was claimed.
    const std::string& header = made.file.header;
    if (written.substr(0, header.size()) != header) return verifyFailed("header");
    if (made.file.versionWritten && cos::writeplan::versionOf(header) != options.version) return verifyFailed("version");

    // Packing, exactly as reported.
    std::set<long long> streams;
    long long packed = 0;
    for (const auto& [number, entry] : table.entries()) {
        if (entry.type != cos::XrefEntryType::InObjectStream) continue;
        ++packed;
        streams.insert(entry.field2);
    }
    if (packed != made.file.packed || static_cast<long long>(streams.size()) != made.file.objectStreams) return verifyFailed("packing");
    if (packed > 0 && !options.objectStreams) return verifyFailed("packing");

    // Linearization, as a reader decides it (ISO 32000-1 Annex F): the file is linearized when its FIRST object is a
    // dictionary with a `/Linearized` entry whose `/L` is the file's own length -- a copy asked for one is that, and
    // states its page count; any other is not. Not the word in the first object's text: a copy keeps the source's
    // objects, and one that only MENTIONS it -- a name, a key with no true length, a string -- is not a claim (Stage 8
    // guide I-19: the soak put the name in a font's `/Encoding`, object 1, and the plain copy writes it first).
    {
        const std::size_t at = written.find(" obj");
        std::optional<cos::CosObject> first;
        if (at != std::string_view::npos) {
            const std::size_t start = written.rfind('\n', at);
            cos::Parser parser(written);
            if (auto parsed = parser.parseIndirectObjectAt(start == std::string_view::npos ? 0 : start + 1))
                first = std::move(parsed).value().object;
        }
        const bool claims = first && first->isDictionary() && !first->isStream() && first->has("Linearized")
                            && first->get("L").integerValue(-1) == static_cast<long long>(written.size());
        if (claims != options.linearize) return verifyFailed("linearization");
        if (claims && first->get("N").integerValue(-1) != made.file.linearizedPages) return verifyFailed("linearization");
    }

    // What the trailer reaches: exactly what the writer was given reached, renumbered, each object the same.
    const std::vector<long long> reachedBefore = cos::FullWriter::reachable(before);
    const std::vector<long long> reachedAfter = cos::FullWriter::reachable(table);
    const bool renumbered = !made.file.renumbered.empty();
    const std::set<long long> adjusted(made.file.adjusted.begin(), made.file.adjusted.end());
    std::set<long long> expected;
    for (const long long number : reachedBefore) {
        if (!renumbered) {
            expected.insert(number);
            continue;
        }
        const auto found = made.file.renumbered.find(number);
        // Not written: only what a page-tree node's attribute alone reached, once `Linearizer` put it on the pages.
        if (found == made.file.renumbered.end()) {
            if (adjusted.empty()) return verifyFailed("reach");
            continue;
        }
        expected.insert(found->second);
    }
    if (expected != std::set<long long>(reachedAfter.begin(), reachedAfter.end())) return verifyFailed("reach");
    static const std::set<std::string> inheritable{"MediaBox", "CropBox", "Resources", "Rotate", "Type", "Version"};
    for (const long long number : reachedBefore) {
        if (renumbered && made.file.renumbered.count(number) == 0) continue;
        const long long now = renumbered ? made.file.renumbered.at(number) : number;
        const bool changed = adjusted.count(number) != 0;
        cos::CosObject want = comparable(before, number, changed ? inheritable : std::set<std::string>{});
        if (renumbered) want = cos::writeplan::remapped(want, made.file.renumbered);
        if (!(want == comparable(table, now, changed ? inheritable : std::set<std::string>{}))) return verifyFailed("object");
    }

    // The pages: as many, in order, each reading what it read. A page tree the first-party walk cannot read at all must
    // be unreadable in the copy the same way -- found by `fuzz_rewrite`'s replay over a cut file, whose copy holds the
    // same objects and was refused for it (the objects above are the check there).
    auto pagesBefore = PageOps::walk(before);
    auto pagesAfter = PageOps::walk(table);
    if (pagesBefore.hasValue() != pagesAfter.hasValue()) return verifyFailed("pages:walk");
    if (!pagesBefore) {
        if (pagesBefore.error().messageKey != pagesAfter.error().messageKey) return verifyFailed("pages:walk");
        if (made.report.signaturesRemoved > 0 && SignatureFields::count(table) != 0) return verifyFailed("signatures");
        return core::Status{};
    }
    if (pagesBefore.value().pages.size() != pagesAfter.value().pages.size()) return verifyFailed("pages:count");
    for (std::size_t i = 0; i < pagesBefore.value().pages.size(); ++i) {
        const long long was = pagesBefore.value().pages[i].number;
        const long long is = pagesAfter.value().pages[i].number;
        if ((renumbered ? made.file.renumbered.count(was) ? made.file.renumbered.at(was) : -1 : was) != is) return verifyFailed("pages:order");
        if (adjusted.count(was) == 0) continue;
        for (const char* key : {"MediaBox", "CropBox", "Resources", "Rotate"}) {
            std::optional<cos::CosObject> a = effective(before, was, key);
            const std::optional<cos::CosObject> b = effective(table, is, key);
            if (a && renumbered) a = cos::writeplan::remapped(*a, made.file.renumbered);
            if (a.has_value() != b.has_value() || (a && !(*a == *b))) return verifyFailed("pages:attribute");
        }
    }

    // The report's claims.
    if (made.report.signaturesRemoved > 0 && SignatureFields::count(table) != 0) return verifyFailed("signatures");
    // Stage 8 guide I-35: the producer the copy was given, in what it kept of its metadata. Not redundant with the
    // object-for-object check above, which holds the copy to what the writer was GIVEN: this holds that to the producer.
    if (!MetadataOps::checkProduced(table, made.producer, made.producerPacket)) return verifyFailed("producer");
    // Stage 8 T11: a claimed copy's claim is not checked AGAIN here. `make` checked those very bytes before it called the
    // copy claimed, and every object above is held to what the writer was given -- a planted fault this check alone could
    // see does not exist (guide A-65's control P23 stayed green), so it was taken out rather than kept as a check nothing
    // can reach.
    return core::Status{};
}

core::Result<std::unique_ptr<DocumentRewriter::Source>> DocumentRewriter::Source::open(std::string bytes, core::RewriteEngine engine,
                                                                                    QString producer)
{
    return open(QByteArray(bytes.data(), static_cast<qsizetype>(bytes.size())), std::move(engine), std::move(producer));
}

core::Result<std::unique_ptr<DocumentRewriter::Source>> DocumentRewriter::Source::open(QByteArray bytes, core::RewriteEngine engine,
                                                                                    QString producer)
{
    auto opened = cos::openWithRepair(std::string_view(bytes.constData(), static_cast<std::size_t>(bytes.size())));
    if (!opened) return opened.error();
    if (opened.value().table.isEncrypted())
        return core::Error{core::ErrorCode::Unsupported, QLatin1String("error.pdf.encrypted"), QString()};
    std::unique_ptr<Source> source(new Source());
    if (auto walk = PageOps::walk(opened.value().table)) source->pages_ = static_cast<int>(walk.value().pages.size());
    source->signatures_ = SignatureFields::count(opened.value().table);
    source->engine_ = std::move(engine);
    source->producer_ = std::move(producer);
    source->bytes_ = std::move(bytes);   // shared, not copied: `opened` views the same buffer, and is not used again
    return source;
}

core::Result<core::RewriteSource::Audits> DocumentRewriter::Source::audit()
{
    Audits out;
    out.asSaved = SpaceAuditor::read(view());
    auto made = make(view(), core::RewriteOptions{});
    if (!made) return made.error();
    out.asCopied = SpaceAuditor::read(made.value().file.bytes);
    return out;
}

core::Result<core::ConformanceReports> DocumentRewriter::Source::checkConformance()
{
    return ConformanceChecker::check(view());
}

core::Result<core::EmbeddedImagesReport> DocumentRewriter::Source::exportImages(const core::EmbeddedImagesRequest& request,
                                                                                const core::EmbeddedImagesProgress& progress)
{
    return ExportOps::exportImages(view(), request, engine_.images, progress);
}

core::Result<core::FlowPictures> DocumentRewriter::Source::flowPictures(const std::vector<int>& pages)
{
    return ExportOps::flowPictures(view(), pages, engine_.images);
}

core::Result<core::FlowPictures> DocumentRewriter::Source::pageBackdrops(const std::vector<int>& pages, int dpi)
{
    return ExportOps::pageBackdrops(view(), pages, dpi, engine_.backdrops);
}

core::Result<core::FlowPictures> DocumentRewriter::Source::pageRegions(const std::vector<core::FlowRegion>& regions, int dpi)
{
    return ExportOps::pageRegions(view(), regions, dpi, engine_.pages);
}

core::Result<core::RewriteReport> DocumentRewriter::Source::write(const core::RewriteOptions& options, const QString& temporaryPath,
                                                                  const core::RewriteProgress& progress)
{
    auto made = make(view(), options, progress, engine_, producer_);
    if (!made) return made.error();
    std::string bytes = made.value().file.bytes;
    {
        const std::lock_guard<std::mutex> guard(faultMutex());
        if (faultSlot()) faultSlot()(bytes);
    }
    if (!proceed(progress, 2)) return cancelled();

    // Under a name nothing holds: a file already there is refused, never replaced (the header).
    const core::Error writeFailed{core::ErrorCode::IoFailure, QLatin1String("error.rewrite.writeFailed"), temporaryPath};
    {
        QFile file(temporaryPath);
        if (!file.open(QIODevice::WriteOnly | QIODevice::NewOnly)) return writeFailed;
        openedForTesting(temporaryPath);
        const bool whole = file.write(bytes.data(), static_cast<qint64>(bytes.size())) == static_cast<qint64>(bytes.size());
        file.close();
        if (!whole || file.error() != QFileDevice::NoError) {
            QFile::remove(temporaryPath);
            return writeFailed;
        }
    }
    auto takeBack = [&temporaryPath](core::Error error) -> core::Result<core::RewriteReport> {
        QFile::remove(temporaryPath);
        return error;
    };
    if (!proceed(progress, 3)) return takeBack(cancelled());

    // READ BACK FROM THE PATH: the claim is about the file on disk.
    QFile back(temporaryPath);
    if (!back.open(QIODevice::ReadOnly)) return takeBack(writeFailed);
    const QByteArray onDisk = back.readAll();
    back.close();
    if (core::Status verified = verify(std::string_view(onDisk.constData(), static_cast<std::size_t>(onDisk.size())), made.value(), options);
        !verified)
        return takeBack(verified.error());
    if (!proceed(progress, kSteps)) return takeBack(cancelled());
    core::RewriteReport report = std::move(made.value().report);
    report.bytes = static_cast<qint64>(onDisk.size());
    return report;
}

core::Result<core::BuiltCopy> DocumentRewriter::Source::build(const core::RewriteOptions& options, const core::RewriteProgress& progress)
{
    auto made = make(view(), options, progress, engine_, producer_);
    if (!made) return made.error();
    core::BuiltCopy out;
    out.bytes = std::move(made.value().file.bytes);
    {
        const std::lock_guard<std::mutex> guard(faultMutex());
        if (faultSlot()) faultSlot()(out.bytes);
    }
    // No file: the step that writes one is `put`'s. The verify reads the bytes made, as `write`'s reads the file.
    if (!proceed(progress, 3)) return cancelled();
    if (core::Status verified = verify(out.bytes, made.value(), options); !verified) return verified.error();
    out.audit = SpaceAuditor::read(out.bytes);
    if (!proceed(progress, kSteps)) return cancelled();
    out.report = std::move(made.value().report);
    out.report.bytes = static_cast<qint64>(out.bytes.size());
    return out;
}

core::Result<core::RewriteReport> DocumentRewriter::Source::put(const core::BuiltCopy& copy, const QString& temporaryPath)
{
    const core::Error writeFailed{core::ErrorCode::IoFailure, QLatin1String("error.rewrite.writeFailed"), temporaryPath};
    {
        QFile file(temporaryPath);
        if (!file.open(QIODevice::WriteOnly | QIODevice::NewOnly)) return writeFailed;
        openedForTesting(temporaryPath);
        const auto size = static_cast<qint64>(copy.bytes.size());
        const bool whole = file.write(copy.bytes.data(), size) == size;
        file.close();
        if (!whole || file.error() != QFileDevice::NoError) {
            QFile::remove(temporaryPath);
            return writeFailed;
        }
    }
    // READ BACK FROM THE PATH: the file is the bytes `build` verified, or it is not kept.
    QFile back(temporaryPath);
    if (!back.open(QIODevice::ReadOnly)) {
        QFile::remove(temporaryPath);
        return writeFailed;
    }
    const QByteArray onDisk = back.readAll();
    back.close();
    if (std::string_view(onDisk.constData(), static_cast<std::size_t>(onDisk.size())) != std::string_view(copy.bytes)) {
        QFile::remove(temporaryPath);
        return core::Error{core::ErrorCode::Corrupted, QLatin1String("error.rewrite.verifyFailed"), QStringLiteral("bytes")};
    }
    core::RewriteReport report = copy.report;
    report.bytes = static_cast<qint64>(onDisk.size());
    return report;
}

} // namespace rawpage::pdf::ops
