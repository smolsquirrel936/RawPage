// tst_spaceaudit -- Stage 8 T7 (`Stage8-SaveExport-Plan.md` §6, D8-13): where a file's bytes are. Guide cases A-45 and
// A-46 (`Stage8-SaveExport-Testing-Guide.md` §5.9).
//
// TWO CASES ON PURPOSE (A-46's text): the SUM is the audit's by construction -- every byte no object claims is the file's
// structure -- so a case on the sum alone would pass an audit that put every image under *other*. A-45 holds the sum over
// every corpus file, the malformed ones and both of a source's readings included; A-46 holds each object's PLACE against
// an oracle that is not the audit: `dead-weight.pdf`'s label, written by the generator from what it wrote each object
// as, object by object; and for two older files no label covers, this suite's own scan of the file's text.
//
// WHAT IT DOES NOT COVER (convention 19): an encrypted file's object streams, which nothing here decodes -- their bytes are
// the file's structure, said by the case; and a category on a real-world document, which only the corpus's own exist for.

#include <catch2/catch_test_macros.hpp>

#include "SaveSession.h"
#include "core/doc/SpaceAudit.h"
#include "pdf/cos/IncrementalWriter.h"
#include "pdf/cos/XrefRepair.h"
#include "pdf/cos/XrefTable.h"
#include "pdf/ops/DocumentRewriter.h"
#include "pdf/ops/SpaceAudit.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include <filesystem>
#include <iostream>
#include <map>
#include <set>
#include <string>
#include <vector>

using namespace rawpage;

namespace {

std::string bytesOf(const QByteArray& bytes) { return std::string(bytes.constData(), static_cast<std::size_t>(bytes.size())); }

std::string read(const std::string& relative) { return bytesOf(tests::readAllBytes(tests::corpusFile(relative))); }

std::vector<std::string> everyCorpusPdf()
{
    namespace fs = std::filesystem;
    std::vector<std::string> files;
    for (const auto& entry : fs::recursive_directory_iterator(RAWPAGE_CORPUS_DIR)) {
        if (!entry.is_regular_file() || entry.path().extension() != ".pdf") continue;
        files.push_back(fs::relative(entry.path(), RAWPAGE_CORPUS_DIR).generic_string());
    }
    std::sort(files.begin(), files.end());
    return files;
}

std::string sums(const core::SpaceAudit& audit)
{
    std::string out;
    for (int c = 0; c < core::kSpaceCategories; ++c) {
        const qint64 v = audit.bytes[static_cast<std::size_t>(c)];
        if (v != 0) out += std::string(core::spaceCategoryName(static_cast<core::SpaceCategory>(c))) + "=" + std::to_string(v) + " ";
    }
    return out;
}

// The suite's OWN reading of a file's text, the generator's rule: `N G obj` at a line's start to the line end after the
// next `endobj`. It shares nothing with the audit's parser.
struct TextObject {
    long long number;
    std::size_t offset;
    std::size_t length;
};
std::vector<TextObject> textObjects(const std::string& file)
{
    // By hand, not `<regex>`: under the sanitizer job's flags GCC's `-O2` warns inside `<regex>` (Stage 3 guide I-08).
    std::vector<TextObject> out;
    auto digits = [&file](std::size_t& i) {
        const std::size_t start = i;
        while (i < file.size() && file[i] >= '0' && file[i] <= '9') ++i;
        return i > start;
    };
    for (std::size_t at = 0; at < file.size(); ++at) {
        if (at > 0 && file[at - 1] != '\n' && file[at - 1] != '\r') continue;
        std::size_t i = at;
        if (!digits(i) || i >= file.size() || file[i] != ' ') continue;
        const long long number = std::stoll(file.substr(at, i - at));
        ++i;
        if (!digits(i) || file.compare(i, 4, " obj") != 0) continue;
        if (!out.empty() && at < out.back().offset + out.back().length) continue;
        std::size_t end = file.find("endobj", at);
        if (end == std::string::npos) continue;
        end += 6;
        if (end < file.size() && file[end] == '\r') ++end;
        if (end < file.size() && file[end] == '\n') ++end;
        out.push_back({number, at, end - at});
    }
    return out;
}

} // namespace

// ==========================================================================================
// A-45 -- the audit adds up, to the byte, over every corpus file and both readings of each
// ==========================================================================================

TEST_CASE("spaceaudit every corpus file's categories sum to its size, on disk and as a copy would write it", "[spaceaudit][A-45]")
{
    int files = 0;
    int opened = 0;
    int copies = 0;
    qint64 bytes = 0;
    std::vector<std::string> failures;
    std::vector<std::string> notCopied;
    for (const std::string& relative : everyCorpusPdf()) {
        const std::string file = read(relative);
        const core::SpaceAudit audit = pdf::ops::SpaceAuditor::read(file);
        ++files;
        bytes += audit.size;
        if (audit.opened) ++opened;
        if (audit.size != static_cast<qint64>(file.size()) || audit.total() != audit.size)
            failures.push_back(relative + ": " + std::to_string(audit.total()) + " of " + std::to_string(file.size()));
        // No two objects' bytes overlap, and none passes the end.
        qint64 claimed = 0;
        for (const core::SpacedObject& object : audit.objects) {
            if (object.inStream >= 0) continue;
            if (object.offset < claimed || object.offset + object.length > audit.size) {
                failures.push_back(relative + ": object " + std::to_string(object.number) + " overlaps");
                break;
            }
            claimed = object.offset + object.length;
        }
        // The source as a copy would see it: as saved, and as the plain copy.
        auto source = pdf::ops::DocumentRewriter::Source::open(file);
        if (!source) {
            notCopied.push_back(relative + " (" + QString(source.error().messageKey).toStdString() + ")");
            continue;
        }
        auto audits = source.value()->audit();
        if (!audits) {
            notCopied.push_back(relative + " (" + QString(audits.error().messageKey).toStdString() + ")");
            continue;
        }
        ++copies;
        const core::SpaceAudit& saved = audits.value().asSaved;
        const core::SpaceAudit& copied = audits.value().asCopied;
        if (saved.total() != saved.size || saved.size != static_cast<qint64>(file.size()))
            failures.push_back(relative + ": as saved, " + std::to_string(saved.total()));
        if (copied.total() != copied.size) failures.push_back(relative + ": as copied, " + std::to_string(copied.total()) + " of " + std::to_string(copied.size));
        // A plain copy writes what the trailer reaches, once: nothing superseded or unreachable in it.
        if (copied.of(core::SpaceCategory::Superseded) != 0 || copied.of(core::SpaceCategory::Unreachable) != 0)
            failures.push_back(relative + ": the plain copy holds " + sums(copied));
    }
    std::cout << "spaceaudit: " << files << " files, " << bytes << " bytes, " << opened << " opened, " << copies
              << " audited as saved and as copied, " << failures.size() << " failures; not copied:";
    for (const std::string& n : notCopied) std::cout << " " << n;
    std::cout << "\n";
    for (const std::string& f : failures) UNSCOPED_INFO(f);
    CHECK(failures.empty());
    CHECK(files > 150);
    CHECK(copies > 140);
}

// ==========================================================================================
// A-46 -- each byte where it belongs
// ==========================================================================================

TEST_CASE("spaceaudit dead-weight's every object and every category is its label's", "[spaceaudit][A-46]")
{
    const std::string file = read("export/dead-weight.pdf");
    const QJsonObject label = QJsonDocument::fromJson(tests::readAllBytes(QStringLiteral(RAWPAGE_CORPUS_DIR "/labels/export-dead-weight.json"))).object();
    REQUIRE(label.value(QStringLiteral("size")).toInteger() == static_cast<qint64>(file.size()));
    const core::SpaceAudit audit = pdf::ops::SpaceAuditor::read(file);
    REQUIRE(audit.opened);

    SECTION("each category's bytes")
    {
        const QJsonObject categories = label.value(QStringLiteral("categories")).toObject();
        for (int c = 0; c < core::kSpaceCategories; ++c) {
            const auto category = static_cast<core::SpaceCategory>(c);
            const QString key = QString::fromLatin1(core::spaceCategoryName(category).data(),
                                                    static_cast<qsizetype>(core::spaceCategoryName(category).size()));
            INFO(key.toStdString());
            CHECK(audit.of(category) == categories.value(key).toInteger(0));
        }
    }
    SECTION("each object, where and how long it is and what it is, in the file's order")
    {
        const QJsonArray objects = label.value(QStringLiteral("objects")).toArray();
        REQUIRE(static_cast<qsizetype>(audit.objects.size()) == objects.size());
        for (qsizetype i = 0; i < objects.size(); ++i) {
            const QJsonObject want = objects.at(i).toObject();
            const core::SpacedObject& got = audit.objects[static_cast<std::size_t>(i)];
            INFO("object " << want.value(QStringLiteral("object")).toInteger() << " at " << want.value(QStringLiteral("offset")).toInteger());
            CHECK(got.number == want.value(QStringLiteral("object")).toInteger());
            CHECK(got.offset == want.value(QStringLiteral("offset")).toInteger());
            CHECK(got.length == want.value(QStringLiteral("length")).toInteger());
            CHECK(std::string(core::spaceCategoryName(got.category)) == want.value(QStringLiteral("category")).toString().toStdString());
        }
    }
}

TEST_CASE("spaceaudit an incremental file's earlier revisions are superseded, byte for byte as its text says", "[spaceaudit][A-46]")
{
    const std::string file = read("ordinary/incremental-3gen.pdf");
    const core::SpaceAudit audit = pdf::ops::SpaceAuditor::read(file);
    // The text's own reading: every definition of a number but its last is an earlier revision's.
    const std::vector<TextObject> text = textObjects(file);
    std::map<long long, std::size_t> last;
    for (std::size_t i = 0; i < text.size(); ++i) last[text[i].number] = i;
    qint64 superseded = 0;
    int earlier = 0;
    for (std::size_t i = 0; i < text.size(); ++i) {
        if (last[text[i].number] == i) continue;
        superseded += static_cast<qint64>(text[i].length);
        ++earlier;
    }
    std::cout << "spaceaudit incremental-3gen: " << earlier << " earlier definitions, " << superseded << " bytes; the audit: " << sums(audit) << "\n";
    REQUIRE(earlier >= 3);   // page 2, page 1 and the Info dictionary, at least (`corpus/PROVENANCE.md`)
    CHECK(audit.of(core::SpaceCategory::Superseded) == superseded);
    CHECK(audit.of(core::SpaceCategory::Unreachable) == 0);
    // Every object the text holds is one of the audit's, at the same place and length.
    REQUIRE(audit.objects.size() == text.size());
    for (std::size_t i = 0; i < text.size(); ++i) {
        CHECK(audit.objects[i].offset == static_cast<qint64>(text[i].offset));
        CHECK(audit.objects[i].length == static_cast<qint64>(text[i].length));
    }
}

TEST_CASE("spaceaudit a packed file's object streams are shared out among what they hold, and its xref stream is structure",
          "[spaceaudit][A-46]")
{
    const std::string file = read("ordinary/objstm-xrefstream.pdf");
    const core::SpaceAudit audit = pdf::ops::SpaceAuditor::read(file);
    auto opened = pdf::cos::openWithRepair(file);
    REQUIRE(opened);
    pdf::cos::XrefTable& table = opened.value().table;
    // What the table packs, by stream, against the audit's shares; and each stream's text length against their sum.
    std::map<long long, std::set<long long>> packed;
    for (const auto& [number, entry] : table.entries())
        if (entry.type == pdf::cos::XrefEntryType::InObjectStream) packed[entry.field2].insert(number);
    REQUIRE(!packed.empty());
    const std::vector<TextObject> text = textObjects(file);
    std::map<long long, std::size_t> lengthOf;
    for (const TextObject& t : text) lengthOf[t.number] = t.length;
    std::map<long long, std::set<long long>> shared;
    std::map<long long, qint64> shares;
    for (const core::SpacedObject& object : audit.objects) {
        if (object.inStream < 0) continue;
        shared[object.inStream].insert(object.number);
        shares[object.inStream] += object.length;
        CHECK(object.category != core::SpaceCategory::FileStructure);
        CHECK(object.category != core::SpaceCategory::Superseded);
    }
    CHECK(shared == packed);
    for (const auto& [stream, total] : shares) {
        INFO("object stream " << stream);
        CHECK(total == static_cast<qint64>(lengthOf.at(stream)));
    }
    // The cross-reference stream: the object at the newest section's offset, every byte of it structure.
    const std::size_t xrefAt = table.sections().front().offset;
    qint64 xrefLength = 0;
    for (const TextObject& t : text)
        if (t.offset == xrefAt) xrefLength = static_cast<qint64>(t.length);
    REQUIRE(xrefLength > 0);
    for (const core::SpacedObject& object : audit.objects)
        if (object.offset == static_cast<qint64>(xrefAt) && object.inStream < 0) CHECK(object.category == core::SpaceCategory::FileStructure);
    CHECK(audit.of(core::SpaceCategory::FileStructure) >= xrefLength);
    CHECK(audit.of(core::SpaceCategory::Superseded) == 0);
    CHECK(audit.of(core::SpaceCategory::Unreachable) == 0);
    CHECK(audit.total() == static_cast<qint64>(file.size()));
}

TEST_CASE("spaceaudit every ICC profile the corpus holds is a colour profile, its array direct or an object of its own",
          "[spaceaudit][A-46]")
{
    // `dead-weight.pdf` names its profile through an array that is an object of its own; most files write the array
    // DIRECT in the colour space (`/ColorSpace [/ICCBased 5 0 R]`). Both spellings, found here in the files' own objects.
    int profiles = 0;
    int direct = 0;
    std::vector<std::string> failures;
    for (const std::string& relative : everyCorpusPdf()) {
        const std::string file = read(relative);
        auto opened = pdf::cos::openWithRepair(file);
        if (!opened || opened.value().table.isEncrypted()) continue;
        pdf::cos::XrefTable& table = opened.value().table;
        const std::map<long long, core::SpaceCategory> categories = pdf::ops::SpaceAuditor::categorize(table);
        std::set<long long> iccArrays;
        std::map<long long, bool> profileDirect;   // profile -> named by a direct array somewhere
        for (const auto& [number, category] : categories) {
            auto fetched = table.fetch(number);
            if (!fetched) continue;
            const pdf::cos::CosObject& value = fetched.value().object;
            if (value.isArray() && !value.items().empty() && value.items()[0].isName() && value.items()[0].text() == "ICCBased")
                iccArrays.insert(number);
            std::vector<std::pair<const pdf::cos::CosObject*, bool>> stack{{&value, false}};
            while (!stack.empty()) {
                auto [v, top] = stack.back();
                stack.pop_back();
                if (v->isArray() && v->items().size() > 1 && v->items()[0].isName() && v->items()[0].text() == "ICCBased"
                    && v->items()[1].isReference())
                    profileDirect[v->items()[1].reference().number] = profileDirect[v->items()[1].reference().number] || v != &value;
                for (const auto& item : v->items()) stack.push_back({&item, false});
                for (const auto& kv : v->entries()) stack.push_back({&kv.value, false});
                (void)top;
            }
        }
        for (const auto& [profile, viaDirect] : profileDirect) {
            if (categories.count(profile) == 0) continue;   // named, not reached
            ++profiles;
            if (viaDirect) ++direct;
            if (categories.at(profile) != core::SpaceCategory::ColourProfiles)
                failures.push_back(relative + ": profile " + std::to_string(profile) + " is "
                                   + std::string(core::spaceCategoryName(categories.at(profile))));
        }
        for (const long long array : iccArrays)
            if (categories.at(array) != core::SpaceCategory::ColourProfiles)
                failures.push_back(relative + ": ICC array " + std::to_string(array) + " is " + std::string(core::spaceCategoryName(categories.at(array))));
    }
    std::cout << "spaceaudit ICC: " << profiles << " profiles reached, " << direct << " named by a direct array, " << failures.size() << " failures\n";
    for (const std::string& f : failures) UNSCOPED_INFO(f);
    CHECK(failures.empty());
    CHECK(profiles > 0);

    // The corpus names no profile through a DIRECT array, so one is made: `images-every-kind.pdf`'s ICC image (object
    // 11) with `/ColorSpace [/ICCBased 9 0 R]` written in it, in place of its reference to the array object 10.
    const std::string source = read("export/images-every-kind.pdf");
    auto opened = pdf::cos::openWithRepair(source);
    REQUIRE(opened);
    auto image = opened.value().table.fetch(11);
    REQUIRE(image);
    pdf::cos::CosObject value = image.value().object;
    const std::string data(value.rawStreamData(opened.value().table.sourceOf(11)));
    value.clearSpansRecursively();
    std::vector<pdf::cos::CosObject::Entry> entries;
    for (const auto& e : value.entries())
        if (e.key != "ColorSpace" && e.key != "Length") entries.push_back(e);
    entries.push_back({"ColorSpace", pdf::cos::CosObject::makeArray({pdf::cos::CosObject::makeName("ICCBased"),
                                                                     pdf::cos::CosObject::makeReference(9, 0)})});
    pdf::cos::ObjectDelta delta(opened.value().table);
    delta.replace(11, pdf::cos::CosObject::makeStream(std::move(entries), pdf::cos::CosStreamData{}), data);
    auto update = pdf::cos::IncrementalWriter::append(source, opened.value().table, delta);
    REQUIRE(update);
    const std::string madeFile = source + update.value().bytes;
    auto reopened = pdf::cos::openWithRepair(madeFile);
    REQUIRE(reopened);
    const auto made = pdf::ops::SpaceAuditor::categorize(reopened.value().table);
    REQUIRE(made.count(9) == 1);
    CHECK(made.at(9) == core::SpaceCategory::ColourProfiles);
}
