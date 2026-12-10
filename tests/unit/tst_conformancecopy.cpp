// tests/unit/tst_conformancecopy -- a CONFORMING COPY: repaired, checked, and claimed only when its own file passes.
// Stage 8 T11 (`Stage8-SaveExport-Plan.md` D8-19, D8-12; `Stage8-SaveExport-Testing-Guide.md` A-65, A-66, A-68, §3.6).
//
// WHAT RUNS HERE: `pdf/ops/DocumentRewriter` with a conformance target over the first-party pipeline, NO ENGINE -- so
// what the engine lends a copy is a STAND-IN's (`standIn` below):
//   * a face for a font the file does not carry -- this test's own lookup of a system face file (Windows' Arial, Times
//     New Roman and Courier New, Linux's Liberation faces, which have the same metrics), not the platform resolver
//     the product asks through `pdf/render/FontResolverBridge` (convention 19: that half is `tst_conformancerender`'s);
//   * a page drawn as a picture -- a grey picture of the page's crop box and a line of stand-in text, not the page:
//     what is judged here is the STRUCTURE a flattened page is written with (the picture, the invisible font, its
//     `/ToUnicode`), which veraPDF reads in CI; the pixels and the text being the page's own is A-67's, with the engine.
// A-65's CI half: every claimed copy is written under `written/conformance-copies/<level>/`, listed in
// `written/conformance-claims.tsv`, and `tests/gates/check-verapdf.py --claims` has veraPDF judge each at its level.

#include <catch2/catch_test_macros.hpp>

#include "SaveSession.h"
#include "core/doc/Conformance.h"
#include "core/doc/XmpPacket.h"
#include "pdf/cos/IncrementalWriter.h"
#include "pdf/cos/XrefRepair.h"
#include "pdf/cos/XrefTable.h"
#include "pdf/cos/filters/Filter.h"
#include "pdf/ops/ConformanceChecker.h"
#include "pdf/ops/ConformanceRepair.h"
#include "pdf/ops/DocumentRewriter.h"
#include "pdf/ops/MetadataOps.h"
#include "pdf/ops/PageOps.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <iostream>
#include <map>
#include <set>
#include <string>
#include <vector>

using namespace rawpage;
using core::ConformanceTarget;
using pdf::ops::ConformanceChecker;
using pdf::ops::ConformanceRepair;
using pdf::ops::DocumentRewriter;

namespace {

namespace fs = std::filesystem;

std::string bytesOf(const QByteArray& bytes) { return std::string(bytes.constData(), static_cast<std::size_t>(bytes.size())); }
std::string read(const std::string& relative) { return bytesOf(tests::readAllBytes(tests::corpusFile(relative))); }

std::string fileText(const fs::path& path)
{
    QFile file(QString::fromStdString(path.string()));
    if (!file.open(QIODevice::ReadOnly)) return {};
    return bytesOf(file.readAll());
}

// THE STAND-IN'S FACE: a system file of the family's metrics -- Arial, Times New Roman, Courier New, or Liberation's.
core::Result<std::string> standInFace(const core::FontFaceRequest& request)
{
    const QString family = request.family.toLower();
    const bool bold = request.weight >= 600;
    const bool italic = request.italic;
    std::string windows;
    std::string liberation;
    if (family == QLatin1String("helvetica") || family == QLatin1String("arial")) {
        windows = bold ? (italic ? "arialbi" : "arialbd") : (italic ? "ariali" : "arial");
        liberation = "LiberationSans";
    } else if (family == QLatin1String("times") || family == QLatin1String("times new roman")) {
        windows = bold ? (italic ? "timesbi" : "timesbd") : (italic ? "timesi" : "times");
        liberation = "LiberationSerif";
    } else if (family == QLatin1String("courier") || family == QLatin1String("courier new")) {
        windows = bold ? (italic ? "courbi" : "courbd") : (italic ? "couri" : "cour");
        liberation = "LiberationMono";
    } else {
        return core::Error{core::ErrorCode::NotFound, QLatin1String("error.font.noFace"), request.family};
    }
    const std::string style = bold ? (italic ? "-BoldItalic" : "-Bold") : (italic ? "-Italic" : "-Regular");
    for (const fs::path& candidate : {fs::path("C:/Windows/Fonts") / (windows + ".ttf"),
                                      fs::path("/usr/share/fonts/truetype/liberation") / (liberation + style + ".ttf"),
                                      fs::path("/usr/share/fonts/truetype/liberation2") / (liberation + style + ".ttf")}) {
        std::error_code ignored;
        if (!fs::exists(candidate, ignored)) continue;
        std::string bytes = fileText(candidate);
        if (!bytes.empty()) return bytes;
    }
    return core::Error{core::ErrorCode::NotFound, QLatin1String("error.font.noFace"), request.family};
}

// THE STAND-IN'S PAGE: a grey picture of the crop box at 18 ppi, and one line of text near its top.
core::Result<core::EnginePage> standInPage(const std::string& pdf, int pageIndex, int, const std::function<bool()>&)
{
    auto opened = pdf::cos::openWithRepair(pdf);
    if (!opened) return opened.error();
    auto walk = pdf::ops::PageOps::walk(opened.value().table);
    if (!walk || pageIndex >= static_cast<int>(walk.value().pages.size())) return core::Error{core::ErrorCode::NotFound, QLatin1String("error.render.failed"), QString()};
    const pdf::ops::PageEntry& page = walk.value().pages[static_cast<std::size_t>(pageIndex)];
    const auto box = page.cropBox ? page.cropBox : page.mediaBox;
    if (!box) return core::Error{core::ErrorCode::NotFound, QLatin1String("error.render.failed"), QString()};
    const auto& b = *box;
    core::EnginePage out;
    out.box = core::PdfRect{{std::min(b[0], b[2]), std::min(b[1], b[3])}, {std::fabs(b[2] - b[0]), std::fabs(b[3] - b[1])}};
    out.width = std::max(1, static_cast<int>(std::ceil(out.box.size.width / 4.0)));
    out.height = std::max(1, static_cast<int>(std::ceil(out.box.size.height / 4.0)));
    out.rgb.assign(static_cast<std::size_t>(out.width) * static_cast<std::size_t>(out.height) * 3u, 0xC0);
    core::text::PageTextModel text(pageIndex);
    const std::u32string line = U"Stand-in text \u00E9\u4E2D";
    double x = out.box.left() + 36.0;
    for (const char32_t c : line) {
        core::text::TextChar character;
        character.codepoint = c;
        character.box = core::PdfRect{{x, out.box.top() - 50.0}, {6.0, 12.0}};
        character.origin = core::PdfPoint{x, out.box.top() - 48.0};
        character.fontSize = 12.0;
        text.append(character);
        x += 6.0;
    }
    out.text = std::move(text);
    return out;
}

core::RewriteEngine standIn()
{
    core::RewriteEngine engine;
    engine.fonts = &standInFace;
    engine.pages = &standInPage;
    return engine;
}

core::RewriteOptions conforming(ConformanceTarget target)
{
    core::RewriteOptions options;
    options.conformance.target = target;
    return options;
}

std::vector<std::string> everyCorpusPdf()
{
    std::vector<std::string> files;
    for (const auto& entry : fs::recursive_directory_iterator(RAWPAGE_CORPUS_DIR)) {
        if (!entry.is_regular_file() || entry.path().extension() != ".pdf") continue;
        files.push_back(fs::relative(entry.path(), RAWPAGE_CORPUS_DIR).generic_string());
    }
    std::sort(files.begin(), files.end());
    return files;
}

core::Result<core::BuiltCopy> copyOf(const std::string& bytes, ConformanceTarget target, core::RewriteEngine engine = standIn())
{
    auto source = DocumentRewriter::Source::open(bytes, std::move(engine));
    if (!source) return source.error();
    return source.value()->build(conforming(target), {});
}

std::string levelName(ConformanceTarget target) { return std::string(core::conformanceTargetName(target)); }

} // namespace

TEST_CASE("conformance copy every corpus file to 1b 2b and 3b claims exactly when its own file conforms", "[conformancecopy][A-65]")
{
    const QString base = QStringLiteral(RAWPAGE_WRITTEN_DIR) + QStringLiteral("/conformance-copies");
    QDir(base).removeRecursively();
    QString claims;
    std::vector<std::string> failures;
    std::map<std::string, std::map<std::string, int>> reasons;   // level -> rule -> files it kept from a claim
    std::map<std::string, int> claimed, unclaimed, refused;
    for (const std::string& relative : everyCorpusPdf()) {
        const std::string bytes = read(relative);
        for (const ConformanceTarget target : {ConformanceTarget::PdfA1b, ConformanceTarget::PdfA2b, ConformanceTarget::PdfA3b}) {
            const std::string level = levelName(target);
            auto copy = copyOf(bytes, target);
            if (!copy) {
                ++refused[level];
                continue;
            }
            const core::RewriteReport& report = copy.value().report;
            if (!report.conformance) {
                failures.push_back(relative + " " + level + ": no conformance report");
                continue;
            }
            auto again = ConformanceChecker::check(copy.value().bytes);
            if (!again) {
                failures.push_back(relative + " " + level + ": its own copy does not read: " + std::string(again.error().messageKey.data()));
                continue;
            }
            const core::ConformanceReport* now = again.value().of(target);
            if (report.claimed) {
                ++claimed[level];
                if (!now->conforms() || !now->claimed) failures.push_back(relative + " " + level + ": claimed, and its file does not conform");
                const QString name = QString::fromStdString(relative).replace(QLatin1Char('/'), QLatin1Char('-'));
                const QString path = base + QLatin1Char('/') + QString::fromStdString(level) + QLatin1Char('/') + name;
                QDir().mkpath(QFileInfo(path).absolutePath());
                QFile out(path);
                REQUIRE(out.open(QIODevice::WriteOnly | QIODevice::Truncate));
                REQUIRE(out.write(copy.value().bytes.data(), static_cast<qint64>(copy.value().bytes.size())) == static_cast<qint64>(copy.value().bytes.size()));
                claims += QStringLiteral("conformance-copies/%1/%2\t%1\n").arg(QString::fromStdString(level), name);
            } else {
                ++unclaimed[level];
                // A copy that claims nothing: its file says no such thing, and what is left is listed.
                if (now->claimed) failures.push_back(relative + " " + level + ": not claimed, and its file claims it");
                if (report.conformance->conforms()) failures.push_back(relative + " " + level + ": not claimed with nothing left");
                std::set<QString> rules;
                for (const core::ConformanceViolation& v : report.conformance->violations)
                    if (v.rule != QLatin1String("identification")) rules.insert(v.rule);
                for (const auto& [rule, n] : report.conformance->omitted) rules.insert(rule);
                for (const QString& rule : rules) ++reasons[level][rule.toStdString()];
            }
        }
    }
    for (const auto& [level, n] : claimed) std::cout << "conformance copy " << level << ": " << n << " claimed, " << unclaimed[level] << " not, " << refused[level] << " refused\n";
    for (const auto& [level, rules] : reasons) {
        std::cout << "  " << level << " left:";
        for (const auto& [rule, n] : rules) std::cout << " " << rule << " " << n;
        std::cout << "\n";
    }
    for (const std::string& f : failures) UNSCOPED_INFO(f);
    CHECK(failures.empty());
    QFile list(QStringLiteral(RAWPAGE_WRITTEN_DIR) + QStringLiteral("/conformance-claims.tsv"));
    REQUIRE(list.open(QIODevice::WriteOnly | QIODevice::Truncate));
    list.write(claims.toUtf8());
}

namespace {

struct Planted {
    const char* repair;     // `ConformanceRepair::setSkippedForTesting`'s name; empty: the engine's half is taken away
    const char* fixture;
    ConformanceTarget target;
    const char* rule;       // what is then left
    const char* engine;     // "fonts" or "pages": that half of the stand-in removed instead
};

std::set<std::string> rulesLeft(const core::ConformanceReport& report)
{
    std::set<std::string> out;
    for (const core::ConformanceViolation& v : report.violations) out.insert(v.rule.toStdString());
    for (const auto& [rule, n] : report.omitted) out.insert(rule.toStdString());
    return out;
}

} // namespace

TEST_CASE("conformance copy with any one repair planted out claims nothing and lists what is left", "[conformancecopy][A-66]")
{
    const std::vector<Planted> plants{
        {"metadata", "export/conform/bad-metadataMissing.pdf", ConformanceTarget::PdfA1b, "metadataMissing", nullptr},
        {"metadata", "export/conform/bad-infoMatchesXmp.pdf", ConformanceTarget::PdfA1b, "infoMatchesXmp", nullptr},
        {"intent", "export/conform/bad-deviceColourNoIntent.pdf", ConformanceTarget::PdfA1b, "deviceColourNoIntent", nullptr},
        {"actions", "export/conform/bad-forbiddenAction.pdf", ConformanceTarget::PdfA1b, "forbiddenAction", nullptr},
        {"actions", "export/conform/bad-additionalActions.pdf", ConformanceTarget::PdfA1b, "additionalActions", nullptr},
        {"annotations", "export/conform/bad-annotationFlags.pdf", ConformanceTarget::PdfA1b, "annotationFlags", nullptr},
        {"annotations", "export/conform/bad-annotationType.pdf", ConformanceTarget::PdfA1b, "annotationType", nullptr},
        {"annotations", "export/conform/bad-appearanceKeys.pdf", ConformanceTarget::PdfA1b, "appearanceKeys", nullptr},
        {"annotations", "export/conform/bad-needAppearances.pdf", ConformanceTarget::PdfA1b, "needAppearances", nullptr},
        {"attachments", "export/conform/bad-embeddedFile.pdf", ConformanceTarget::PdfA1b, "embeddedFile", nullptr},
        {"attachments", "export/conform/bad-embeddedFileNotPdfA.pdf", ConformanceTarget::PdfA2b, "embeddedFileNotPdfA", nullptr},
        {"attachments", "export/conform/bad-embeddedFileRelation.pdf", ConformanceTarget::PdfA3b, "embeddedFileRelation", nullptr},
        {"images", "export/conform/bad-imageInterpolate.pdf", ConformanceTarget::PdfA1b, "imageInterpolate", nullptr},
        {"images", "export/conform/bad-imageAlternates.pdf", ConformanceTarget::PdfA1b, "imageAlternates", nullptr},
        {"trapped", "export/conform/bad-trapped.pdf", ConformanceTarget::PdfX1a, "trapped", nullptr},
        {"trimBox", "export/conform/bad-trimBox.pdf", ConformanceTarget::PdfX4, "trimBox", nullptr},
        {"xmpIdentifiers", "export/conform/bad-xmpIdentifiers.pdf", ConformanceTarget::PdfX4, "xmpIdentifiers", nullptr},
        {"", "export/conform/bad-fontNotEmbedded.pdf", ConformanceTarget::PdfA1b, "fontNotEmbedded", "fonts"},
        {"", "export/conform/bad-blendMode.pdf", ConformanceTarget::PdfA1b, "blendMode", "pages"},
    };
    struct Reset {
        ~Reset() { ConformanceRepair::setSkippedForTesting({}); }
    } reset;
    for (const Planted& plant : plants) {
        INFO(plant.fixture << " " << levelName(plant.target) << " without " << (*plant.repair ? plant.repair : plant.engine));
        const std::string bytes = read(plant.fixture);

        // With every repair: claimed, and its file conforms (the control -- the plant is what takes the claim away).
        ConformanceRepair::setSkippedForTesting({});
        auto whole = copyOf(bytes, plant.target);
        REQUIRE(whole.hasValue());
        CHECK(whole.value().report.claimed);

        // Without one: no claim, the rule listed, and the file says no claim either.
        core::RewriteEngine engine = standIn();
        if (*plant.repair) ConformanceRepair::setSkippedForTesting({plant.repair});
        else if (std::string(plant.engine) == "fonts") engine.fonts = nullptr;
        else engine.pages = nullptr;
        auto source = DocumentRewriter::Source::open(bytes, engine);
        REQUIRE(source.hasValue());
        auto copy = source.value()->build(conforming(plant.target), {});
        REQUIRE(copy.hasValue());
        CHECK_FALSE(copy.value().report.claimed);
        REQUIRE(copy.value().report.conformance.has_value());
        CHECK(rulesLeft(*copy.value().report.conformance).count(plant.rule) == 1);

        // KEPT AS AN ORDINARY PDF (D8-19): the same bytes written to a file, read back, claiming nothing.
        const QString path = QStringLiteral(RAWPAGE_WRITTEN_DIR) + QStringLiteral("/conformance-unclaimed.pdf");
        QFile::remove(path);
        auto put = source.value()->put(copy.value(), path);
        REQUIRE(put.hasValue());
        const std::string onDisk = bytesOf(tests::readAllBytes(path));
        CHECK(onDisk == copy.value().bytes);
        auto checked = ConformanceChecker::check(onDisk);
        REQUIRE(checked.hasValue());
        for (const core::ConformanceReport& report : checked.value().reports) CHECK_FALSE(report.claimed);
        QFile::remove(path);
    }
}

TEST_CASE("conformance copy to PDF/X is made from a CMYK or grey document and refused with each colour of an RGB one", "[conformancecopy][A-68]")
{
    // MADE: CMYK to X-1a, grey to X-4 -- our checker clean (P-5: no other judge).
    for (const auto& [fixture, target] : {std::pair{"export/conform/good-x1a.pdf", ConformanceTarget::PdfX1a},
                                          std::pair{"export/conform/bad-trapped.pdf", ConformanceTarget::PdfX1a},
                                          std::pair{"export/conform/good-x4.pdf", ConformanceTarget::PdfX4},
                                          std::pair{"export/conform/bad-xmpIdentifiers.pdf", ConformanceTarget::PdfX4}}) {
        INFO(fixture << " to " << levelName(target));
        auto copy = copyOf(read(fixture), target);
        REQUIRE(copy.hasValue());
        CHECK(copy.value().report.claimed);
        auto again = ConformanceChecker::check(copy.value().bytes);
        REQUIRE(again.hasValue());
        CHECK(again.value().of(target)->conforms());
        CHECK(again.value().of(target)->claimed);
    }
    // A REGISTERED CONDITION WITH NO PROFILE: X-1a's way, and not X-4's, which embeds its profile.
    {
        auto copy = copyOf(read("export/conform/good-x1a.pdf"), ConformanceTarget::PdfX4);
        REQUIRE(copy.hasValue());
        CHECK_FALSE(copy.value().report.claimed);
        CHECK(rulesLeft(*copy.value().report.conformance).count("outputIntentX") == 1);
    }
    // RGB to X-1a: refused, each RGB colour by its object and page.
    {
        auto copy = copyOf(read("export/conform/bad-colourNotCmyk.pdf"), ConformanceTarget::PdfX1a);
        REQUIRE(copy.hasValue());
        CHECK_FALSE(copy.value().report.claimed);
        const core::ConformanceReport& left = *copy.value().report.conformance;
        bool named = false;
        for (const core::ConformanceViolation& v : left.violations) {
            if (v.rule != QLatin1String("colourNotCmyk")) continue;
            named = true;
            CHECK(v.object > 0);
            CHECK(v.page == 0);
            CHECK(v.context == QLatin1String("DeviceRGB"));
        }
        CHECK(named);
        CHECK(rulesLeft(left) == std::set<std::string>{"colourNotCmyk", "identification"});
    }
    // RGB to X-4: the grey document with an RGB rectangle added, its intent's profile grey -- refused by that colour.
    {
        const std::string grey = read("export/conform/good-x4.pdf");
        auto opened = pdf::cos::openWithRepair(grey);
        REQUIRE(opened.hasValue());
        pdf::cos::XrefTable& table = opened.value().table;
        auto walk = pdf::ops::PageOps::walk(table);
        REQUIRE(walk.hasValue());
        const long long page = walk.value().pages.front().number;
        auto pageValue = table.fetch(page);
        REQUIRE(pageValue.hasValue());
        pdf::cos::ObjectDelta delta(table);
        pdf::cos::IncrementalWriter::protectOriginal(table, delta);
        const long long painted = delta.add(pdf::cos::CosObject::makeStream(std::vector<pdf::cos::CosObject::Entry>{}, pdf::cos::CosStreamData{}),
                                            std::string("0.2 0.4 0.6 rg 360 520 60 60 re f\n"));
        pdf::cos::CosObject next = pageValue.value().object;
        next.clearSpansRecursively();
        std::vector<pdf::cos::CosObject::Entry> entries;
        for (const auto& entry : next.entries())
            if (entry.key != "Contents") entries.push_back(entry);
        entries.push_back({"Contents", pdf::cos::CosObject::makeArray({next.get("Contents"), pdf::cos::CosObject::makeReference(painted, 0)})});
        delta.replace(page, pdf::cos::CosObject::makeDictionary(std::move(entries)));
        auto update = pdf::cos::IncrementalWriter::append(grey, table, delta);
        REQUIRE(update.hasValue());
        auto copy = copyOf(grey + update.value().bytes, ConformanceTarget::PdfX4);
        REQUIRE(copy.hasValue());
        CHECK_FALSE(copy.value().report.claimed);
        bool named = false;
        for (const core::ConformanceViolation& v : copy.value().report.conformance->violations) {
            if (v.rule != QLatin1String("deviceColourMismatch")) continue;
            named = true;
            CHECK(v.page == 0);
            CHECK(v.context == QLatin1String("DeviceRGB"));
        }
        CHECK(named);
    }
}

TEST_CASE("conformance copy writes the claim last and takes every earlier claim away", "[conformancecopy][A-65]")
{
    // A file claiming part 1, copied to part 2: its packet claims part 2 and nothing of part 1's.
    auto copy = copyOf(read("export/conform/good-a1b.pdf"), ConformanceTarget::PdfA2b);
    REQUIRE(copy.hasValue());
    REQUIRE(copy.value().report.claimed);
    auto checked = ConformanceChecker::check(copy.value().bytes);
    REQUIRE(checked.hasValue());
    CHECK(checked.value().of(ConformanceTarget::PdfA2b)->claimed);
    CHECK_FALSE(checked.value().of(ConformanceTarget::PdfA1b)->claimed);
    // The claim is the report's LAST entry (`identify`, the second pass), and the identification is no violation.
    REQUIRE_FALSE(copy.value().report.entries.empty());
    CHECK(copy.value().report.entries.back().key == QLatin1String("conformance.identified"));
    CHECK(copy.value().report.entries.back().context == QLatin1String("a2b"));

    // A file claiming X-1a copied to PDF/A-2b: its Info dictionary says no PDF/X any more.
    auto print = copyOf(read("export/conform/good-x1a.pdf"), ConformanceTarget::PdfA2b);
    REQUIRE(print.hasValue());
    auto printChecked = ConformanceChecker::check(print.value().bytes);
    REQUIRE(printChecked.hasValue());
    CHECK_FALSE(printChecked.value().of(ConformanceTarget::PdfX1a)->claimed);
    CHECK(print.value().bytes.find("GTS_PDFXVersion") == std::string::npos);
}

TEST_CASE("conformance copy embeds the corpus's own sRGB profile", "[conformancecopy][A-65]")
{
    // `pdf/ops/SrgbProfile.inc` is `corpus/iccenc.py`'s srgb() (`gates.srgb_profile.reproducible`); the corpus's good
    // PDF/A files, which veraPDF passes in CI, carry the same bytes.
    const std::string good = read("export/conform/good-a1b.pdf");
    auto opened = pdf::cos::openWithRepair(good);
    REQUIRE(opened.hasValue());
    pdf::cos::XrefTable& table = opened.value().table;
    auto root = table.fetch(table.trailer().get("Root").reference().number);
    REQUIRE(root.hasValue());
    const pdf::cos::CosObject& intents = root.value().object.get("OutputIntents");
    REQUIRE(intents.isArray());
    auto intent = table.fetch(intents.items()[0].reference().number);
    REQUIRE(intent.hasValue());
    const long long profile = intent.value().object.get("DestOutputProfile").reference().number;
    auto stream = table.fetch(profile);
    REQUIRE(stream.hasValue());
    auto decoded = pdf::cos::decodeStream(stream.value().object, table.sourceOf(profile));
    REQUIRE(decoded.hasValue());
    const std::string bytes(reinterpret_cast<const char*>(decoded.value().data()), decoded.value().size());
    CHECK(bytes == std::string(ConformanceRepair::srgbProfile()));
    CHECK(ConformanceRepair::srgbProfile().size() == 2508);
}

TEST_CASE("conformance copy xmp properties are written added and taken out by span and read back", "[conformancecopy][xmp]")
{
    const QString pdfaid = QStringLiteral("http://www.aiim.org/pdfa/ns/id/");
    const QString zoo = QStringLiteral("http://example.org/ns/zoo/1.0/");
    // A new packet: parsed, its fields what it was given.
    auto fresh = core::XmpPacket::fresh({{core::XmpField::Title, QStringLiteral("A <title> & more")}, {core::XmpField::Producer, QStringLiteral("RawPage")}});
    REQUIRE(fresh.hasValue());
    const core::XmpPacket made = core::XmpPacket::parse(fresh.value());
    REQUIRE(made.isParsed());
    CHECK(made.value(core::XmpField::Title) == std::optional<QString>(QStringLiteral("A <title> & more")));
    CHECK(made.value(core::XmpField::Producer) == std::optional<QString>(QStringLiteral("RawPage")));
    CHECK(fresh.value().startsWith("<?xpacket begin=\"\xEF\xBB\xBF\" id="));
    CHECK_FALSE(fresh.value().contains("bytes="));
    CHECK_FALSE(fresh.value().contains("encoding="));

    // Added, then replaced as an element, then taken out -- every field as it was each time.
    auto claimed = made.withSimpleProperties({{pdfaid, QStringLiteral("pdfaid"), QStringLiteral("part"), QStringLiteral("2")}});
    REQUIRE(claimed.hasValue());
    const core::XmpPacket two = core::XmpPacket::parse(claimed.value());
    CHECK(two.simpleProperty(pdfaid, QStringLiteral("part")) == std::optional<QString>(QStringLiteral("2")));
    CHECK(two.value(core::XmpField::Title) == made.value(core::XmpField::Title));
    auto replaced = two.withSimpleProperties({{pdfaid, QStringLiteral("pdfaid"), QStringLiteral("part"), QStringLiteral("3")}});
    REQUIRE(replaced.hasValue());
    CHECK(core::XmpPacket::parse(replaced.value()).simpleProperty(pdfaid, QStringLiteral("part")) == std::optional<QString>(QStringLiteral("3")));
    auto removed = core::XmpPacket::parse(replaced.value()).withoutSimpleProperties({{pdfaid, QStringLiteral("part")}});
    REQUIRE(removed.hasValue());
    const core::XmpPacket none = core::XmpPacket::parse(removed.value());
    CHECK_FALSE(none.simpleProperty(pdfaid, QStringLiteral("part")).has_value());
    CHECK(none.value(core::XmpField::Producer) == made.value(core::XmpField::Producer));

    // As an ATTRIBUTE of the description: replaced and taken out in place.
    const QByteArray attribute = QByteArrayLiteral(
        "<x:xmpmeta xmlns:x=\"adobe:ns:meta/\"><rdf:RDF xmlns:rdf=\"http://www.w3.org/1999/02/22-rdf-syntax-ns#\">"
        "<rdf:Description rdf:about=\"\" xmlns:pdfaid=\"http://www.aiim.org/pdfa/ns/id/\" pdfaid:part=\"1\" pdfaid:conformance=\"B\"/>"
        "</rdf:RDF></x:xmpmeta>");
    const core::XmpPacket attributed = core::XmpPacket::parse(attribute);
    REQUIRE(attributed.isParsed());
    auto turned = attributed.withSimpleProperties({{pdfaid, QStringLiteral("pdfaid"), QStringLiteral("part"), QStringLiteral("2")}});
    REQUIRE(turned.hasValue());
    CHECK(core::XmpPacket::parse(turned.value()).simpleProperty(pdfaid, QStringLiteral("part")) == std::optional<QString>(QStringLiteral("2")));
    auto gone = attributed.withoutSimpleProperties({{pdfaid, QStringLiteral("part")}, {pdfaid, QStringLiteral("conformance")}});
    REQUIRE(gone.hasValue());
    CHECK_FALSE(core::XmpPacket::parse(gone.value()).simpleProperty(pdfaid, QStringLiteral("part")).has_value());
    CHECK_FALSE(core::XmpPacket::parse(gone.value()).simpleProperty(pdfaid, QStringLiteral("conformance")).has_value());

    // A form this does not edit -- a property with child elements -- is refused, never half-written (convention 22).
    const QByteArray nested = QByteArrayLiteral(
        "<x:xmpmeta xmlns:x=\"adobe:ns:meta/\"><rdf:RDF xmlns:rdf=\"http://www.w3.org/1999/02/22-rdf-syntax-ns#\">"
        "<rdf:Description rdf:about=\"\" xmlns:pdfaid=\"http://www.aiim.org/pdfa/ns/id/\"><pdfaid:part><rdf:Alt><rdf:li>1</rdf:li></rdf:Alt></pdfaid:part>"
        "</rdf:Description></rdf:RDF></x:xmpmeta>");
    const core::XmpPacket child = core::XmpPacket::parse(nested);
    REQUIRE(child.isParsed());
    auto refused = child.withSimpleProperties({{pdfaid, QStringLiteral("pdfaid"), QStringLiteral("part"), QStringLiteral("2")}});
    REQUIRE_FALSE(refused.hasValue());
    CHECK(QLatin1String(refused.error().messageKey) == QLatin1String("error.xmp.notEditable"));

    // The schemas a packet's properties belong to, and those an extension schema describes.
    const QByteArray described = QByteArrayLiteral(
        "<x:xmpmeta xmlns:x=\"adobe:ns:meta/\"><rdf:RDF xmlns:rdf=\"http://www.w3.org/1999/02/22-rdf-syntax-ns#\">"
        "<rdf:Description rdf:about=\"\" xmlns:zoo=\"http://example.org/ns/zoo/1.0/\" xmlns:dc=\"http://purl.org/dc/elements/1.1/\" dc:format=\"application/pdf\">"
        "<zoo:Animal>Lynx</zoo:Animal></rdf:Description>"
        "<rdf:Description rdf:about=\"\" xmlns:pdfaExtension=\"http://www.aiim.org/pdfa/ns/extension/\" xmlns:pdfaSchema=\"http://www.aiim.org/pdfa/ns/schema#\">"
        "<pdfaExtension:schemas><rdf:Bag><rdf:li rdf:parseType=\"Resource\"><pdfaSchema:namespaceURI>http://example.org/ns/zoo/1.0/</pdfaSchema:namespaceURI>"
        "</rdf:li></rdf:Bag></pdfaExtension:schemas></rdf:Description></rdf:RDF></x:xmpmeta>");
    const core::XmpPacket schemas = core::XmpPacket::parse(described);
    REQUIRE(schemas.isParsed());
    const std::vector<QString> properties = schemas.propertyNamespaces();
    CHECK(std::find(properties.begin(), properties.end(), zoo) != properties.end());
    CHECK(std::find(properties.begin(), properties.end(), QStringLiteral("http://purl.org/dc/elements/1.1/")) != properties.end());
    CHECK(std::find(properties.begin(), properties.end(), QStringLiteral("http://www.aiim.org/pdfa/ns/schema#")) == properties.end());
    CHECK(schemas.describedNamespaces() == std::vector<QString>{zoo});
}

TEST_CASE("conformance copy of each bad file whose rule a repair answers claims its target", "[conformancecopy][A-65]")
{
    // The rules D8-19's repairs (and T11's two beside them, `Interpolate` and `Alternates`) answer, each at its fixture's
    // own target: the copy claims it. The rules no repair answers are the sweep's `left` lines.
    const std::vector<std::pair<const char*, ConformanceTarget>> repaired{
        {"lzw", ConformanceTarget::PdfA1b}, {"objectStreams", ConformanceTarget::PdfA1b}, {"embeddedFile", ConformanceTarget::PdfA1b},
        {"embeddedFileNotPdfA", ConformanceTarget::PdfA2b}, {"embeddedFileRelation", ConformanceTarget::PdfA3b},
        {"softMask", ConformanceTarget::PdfA1b}, {"blendMode", ConformanceTarget::PdfA1b}, {"constantAlpha", ConformanceTarget::PdfA1b},
        {"imageSoftMask", ConformanceTarget::PdfA1b}, {"transparencyGroup", ConformanceTarget::PdfA1b},
        {"deviceColourNoIntent", ConformanceTarget::PdfA1b}, {"imageInterpolate", ConformanceTarget::PdfA1b},
        {"imageAlternates", ConformanceTarget::PdfA1b}, {"fontNotEmbedded", ConformanceTarget::PdfA1b},
        {"annotationType", ConformanceTarget::PdfA1b}, {"annotationFlags", ConformanceTarget::PdfA1b},
        {"appearanceKeys", ConformanceTarget::PdfA1b}, {"forbiddenAction", ConformanceTarget::PdfA1b},
        {"additionalActions", ConformanceTarget::PdfA1b}, {"needAppearances", ConformanceTarget::PdfA1b},
        {"metadataMissing", ConformanceTarget::PdfA1b}, {"identification", ConformanceTarget::PdfA1b},
        {"infoMatchesXmp", ConformanceTarget::PdfA1b}, {"trimBox", ConformanceTarget::PdfX4}, {"trapped", ConformanceTarget::PdfX1a},
        {"xmpIdentifiers", ConformanceTarget::PdfX4}, {"trailerId", ConformanceTarget::PdfA1b}, {"afterEof", ConformanceTarget::PdfA1b},
        {"fileHeader", ConformanceTarget::PdfA1b},
    };
    for (const auto& [rule, target] : repaired) {
        INFO(rule);
        auto copy = copyOf(read(std::string("export/conform/bad-") + rule + ".pdf"), target);
        REQUIRE(copy.hasValue());
        CHECK(copy.value().report.claimed);
    }
}

TEST_CASE("conformance copy removes an annotation shown nowhere and prints one only shown on screen", "[conformancecopy][A-69]")
{
    // `bad-annotationFlags.pdf`'s square is flagged printed AND hidden: hidden wins, so it is shown nowhere -- removed,
    // so the page shows what it showed (convention 22: a repair that made it VISIBLE would also conform).
    const std::string bytes = read("export/conform/bad-annotationFlags.pdf");
    auto copy = copyOf(bytes, ConformanceTarget::PdfA1b);
    REQUIRE(copy.hasValue());
    REQUIRE(copy.value().report.claimed);
    bool removed = false;
    for (const core::RewriteEntry& entry : copy.value().report.entries)
        removed = removed || (entry.key == QLatin1String("conformance.removed") && entry.context == QLatin1String("hidden Square"));
    CHECK(removed);
    auto opened = pdf::cos::openWithRepair(copy.value().bytes);
    REQUIRE(opened.hasValue());
    CHECK(copy.value().bytes.find("/Subtype /Square") == std::string::npos);
    CHECK(copy.value().bytes.find("/Subtype /Link") != std::string::npos);   // the page's link stays
}

TEST_CASE("conformance copy does not draw as a picture a page whose only transparency is an annotation's appearance", "[conformancecopy][A-67]")
{
    // `annots-every-type.pdf`'s highlights multiply in their APPEARANCES; its pages' own content is opaque. Drawing a
    // page as a picture would not touch an appearance (the annotations stay annotations), so it would cost the page its
    // vectors for nothing: no page is flattened, and the appearances' transparency is what is left (convention 22 --
    // the flattening is seen to fire on `transparent-page.pdf`, A-65 and A-67).
    auto copy = copyOf(read("ordinary/annots-every-type.pdf"), ConformanceTarget::PdfA1b);
    REQUIRE(copy.hasValue());
    for (const core::RewriteEntry& entry : copy.value().report.entries) {
        INFO(entry.context.toStdString());
        CHECK(entry.key != QLatin1String("conformance.pageFlattened"));
    }
    CHECK_FALSE(copy.value().report.claimed);
    REQUIRE(copy.value().report.conformance.has_value());
    CHECK(rulesLeft(*copy.value().report.conformance).count("blendMode") == 1);
}

TEST_CASE("conformance part 1 forbids Hide SetState and NoOp and admits what moves a reader", "[conformancecopy][A-61]")
{
    // Guide I-25's third reading: ISO 19005-1 6.6.1 as corrected forbids Hide and the deprecated set-state and no-op
    // actions too -- and convention 22's other half, the actions every part admits, stay admitted.
    for (const char* kind : {"Hide", "SetState", "NoOp", "JavaScript", "Launch"}) {
        INFO(kind);
        for (const ConformanceTarget target : {ConformanceTarget::PdfA1b, ConformanceTarget::PdfA2b, ConformanceTarget::PdfA3b})
            CHECK_FALSE(ConformanceChecker::actionAdmitted(kind, "", target));
        CHECK(ConformanceChecker::actionAdmitted(kind, "", ConformanceTarget::PdfX1a));
    }
    for (const char* kind : {"GoTo", "GoToR", "URI", "Thread"}) {
        INFO(kind);
        CHECK(ConformanceChecker::actionAdmitted(kind, "", ConformanceTarget::PdfA1b));
    }
    CHECK(ConformanceChecker::actionAdmitted("Named", "NextPage", ConformanceTarget::PdfA1b));
    CHECK_FALSE(ConformanceChecker::actionAdmitted("Named", "Print", ConformanceTarget::PdfA1b));
    CHECK(ConformanceChecker::actionAdmitted("SetOCGState", "", ConformanceTarget::PdfA1b));   // part 1 forbids layers whole
    CHECK_FALSE(ConformanceChecker::actionAdmitted("SetOCGState", "", ConformanceTarget::PdfA2b));
    CHECK(ConformanceChecker::annotationAdmitted("Caret", ConformanceTarget::PdfA2b));
    CHECK_FALSE(ConformanceChecker::annotationAdmitted("Caret", ConformanceTarget::PdfA1b));
}
