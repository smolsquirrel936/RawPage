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
#include "TinyPdf.h"
#include "core/doc/Conformance.h"
#include "core/doc/CopyRunner.h"
#include "core/doc/XmpPacket.h"
#include "pdf/cos/FullWriter.h"
#include "pdf/cos/IncrementalWriter.h"
#include "pdf/cos/XrefRepair.h"
#include "pdf/cos/XrefTable.h"
#include "pdf/cos/filters/Filter.h"
#include "pdf/ops/ConformanceChecker.h"
#include "pdf/ops/ConformanceRepair.h"
#include "pdf/ops/DocumentRewriter.h"
#include "pdf/ops/FontSubsetter.h"
#include "pdf/ops/MetadataOps.h"
#include "pdf/ops/PageOps.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>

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

// Stage 8 guide I-35: with the producer every copy the product makes carries (D8-9), so a claim is judged on the copy
// the product writes -- the producer in both halves, which PDF/A holds to agree.
core::Result<core::BuiltCopy> copyOf(const std::string& bytes, ConformanceTarget target, core::RewriteEngine engine = standIn())
{
    auto source = DocumentRewriter::Source::open(bytes, std::move(engine), core::CopyRunner::defaultProducer());
    if (!source) return source.error();
    return source.value()->build(conforming(target), {});
}

// `fixture` with `xml` written into its packet before the end tag `before` -- an update appended, as a save appends one.
std::string withPacketXml(const std::string& fixture, const QByteArray& xml, const QByteArray& before)
{
    const std::string source = read(fixture);
    auto opened = pdf::cos::openWithRepair(source);
    REQUIRE(opened.hasValue());
    pdf::cos::XrefTable& table = opened.value().table;
    const pdf::ops::MetadataOps::Reading reading = pdf::ops::MetadataOps::read(table);
    REQUIRE(reading.packetNumber > 0);
    QByteArray packet = reading.metadata.xmp.bytes();
    const qsizetype at = packet.indexOf(before);
    REQUIRE(at > 0);
    packet.insert(at, xml);
    pdf::cos::ObjectDelta delta(table);
    pdf::cos::IncrementalWriter::protectOriginal(table, delta);
    delta.replace(reading.packetNumber,
                  pdf::cos::CosObject::makeStream(std::vector<pdf::cos::CosObject::Entry>{{"Type", pdf::cos::CosObject::makeName("Metadata")},
                                                                                         {"Subtype", pdf::cos::CosObject::makeName("XML")}},
                                                  pdf::cos::CosStreamData{}),
                  bytesOf(packet));
    auto update = pdf::cos::IncrementalWriter::append(source, table, delta);
    REQUIRE(update.hasValue());
    return source + update.value().bytes;
}

// Stage 8 guide I-44: files that say they are PDF/UA and describe no such schema -- as an element with an amendment, as an
// attribute (Canva's form, the file it was found on), and beside a schema the packet does describe.
const QByteArray kUaElements = QByteArrayLiteral(
    "<pdfuaid:part xmlns:pdfuaid=\"http://www.aiim.org/pdfua/ns/id/\">1</pdfuaid:part>"
    "<pdfuaid:amd xmlns:pdfuaid=\"http://www.aiim.org/pdfua/ns/id/\">2014</pdfuaid:amd>");
const QByteArray kUaAttribute = QByteArrayLiteral(
    "<rdf:Description rdf:about=\"\" xmlns:pdfuaid=\"http://www.aiim.org/pdfua/ns/id/\" pdfuaid:part=\"1\"/>");
const QByteArray kUaBesideDescribed = QByteArrayLiteral(
    "<rdf:Description rdf:about=\"\" xmlns:zoo=\"http://example.org/ns/zoo/1.0/\" xmlns:pdfuaid=\"http://www.aiim.org/pdfua/ns/id/\">"
    "<zoo:Animal>Lynx</zoo:Animal><pdfuaid:part>1</pdfuaid:part></rdf:Description>"
    "<rdf:Description rdf:about=\"\" xmlns:pdfaExtension=\"http://www.aiim.org/pdfa/ns/extension/\""
    " xmlns:pdfaSchema=\"http://www.aiim.org/pdfa/ns/schema#\" xmlns:pdfaProperty=\"http://www.aiim.org/pdfa/ns/property#\">"
    "<pdfaExtension:schemas><rdf:Bag><rdf:li rdf:parseType=\"Resource\"><pdfaSchema:schema>Zoo</pdfaSchema:schema>"
    "<pdfaSchema:namespaceURI>http://example.org/ns/zoo/1.0/</pdfaSchema:namespaceURI><pdfaSchema:prefix>zoo</pdfaSchema:prefix>"
    "<pdfaSchema:property><rdf:Seq><rdf:li rdf:parseType=\"Resource\"><pdfaProperty:name>Animal</pdfaProperty:name>"
    "<pdfaProperty:valueType>Text</pdfaProperty:valueType><pdfaProperty:category>external</pdfaProperty:category>"
    "<pdfaProperty:description>An animal</pdfaProperty:description></rdf:li></rdf:Seq></pdfaSchema:property></rdf:li></rdf:Bag>"
    "</pdfaExtension:schemas></rdf:Description>");

// Guide I-45: the whole of Canva's description -- everything an attribute, its language no list, `pdf:Trapped` beside it.
const QByteArray kUaCanva = QByteArrayLiteral(
    "<rdf:Description rdf:about=\"\" xmlns:dc=\"http://purl.org/dc/elements/1.1/\" xmlns:pdf=\"http://ns.adobe.com/pdf/1.3/\""
    " xmlns:pdfuaid=\"http://www.aiim.org/pdfua/ns/id/\" dc:language=\"zh-TW\" pdf:Trapped=\"False\" pdfuaid:part=\"1\"/>");

std::map<std::string, std::string> madeSources()
{
    std::map<std::string, std::string> made;
    for (const char* good : {"good-a1b", "good-a2b"}) {
        const std::string fixture = std::string("export/conform/") + good + ".pdf";
        made[std::string("made/ua-elements-") + good + ".pdf"] = withPacketXml(fixture, kUaElements, "</rdf:Description>");
        made[std::string("made/ua-attribute-") + good + ".pdf"] = withPacketXml(fixture, kUaAttribute, "</rdf:RDF>");
        made[std::string("made/ua-canva-") + good + ".pdf"] = withPacketXml(fixture, kUaCanva, "</rdf:RDF>");
        made[std::string("made/ua-beside-described-") + good + ".pdf"] = withPacketXml(fixture, kUaBesideDescribed, "</rdf:RDF>");
    }
    return made;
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
    // The corpus, and guide I-44's and I-45's eight files made here, so that veraPDF judges those copies too.
    const std::map<std::string, std::string> made = madeSources();
    std::vector<std::string> files = everyCorpusPdf();
    for (const auto& [name, bytes] : made) files.push_back(name);
    for (const std::string& relative : files) {
        const std::string bytes = made.count(relative) != 0 ? made.at(relative) : read(relative);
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
                {
                    // I-35: the producer in both halves of the copy the claim is made of.
                    auto opened = pdf::cos::openWithRepair(copy.value().bytes);
                    REQUIRE(opened);
                    const pdf::ops::MetadataOps::Reading reading = pdf::ops::MetadataOps::read(opened.value().table);
                    if (reading.metadata.producer != core::CopyRunner::defaultProducer()
                        || reading.metadata.xmp.value(core::XmpField::Producer) != std::optional<QString>(core::CopyRunner::defaultProducer()))
                        failures.push_back(relative + " " + level + ": claimed, and its producer is not ours in both halves");
                }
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
        // Stage 8 guide I-26's five.
        {"pageTree", "export/conform/bad-pageTree.pdf", ConformanceTarget::PdfA1b, "pageTree", nullptr},
        {"pageResources", "export/conform/bad-pageResources.pdf", ConformanceTarget::PdfA2b, "pageResources", nullptr},
        {"optionalContent", "export/conform/bad-optionalContentConfig.pdf", ConformanceTarget::PdfA2b, "optionalContentConfig", nullptr},
        {"fieldAppearance", "export/conform/bad-fieldAppearance.pdf", ConformanceTarget::PdfA1b, "fieldAppearance", nullptr},
        // Stage 8 guide I-47.
        {"charSets", "export/conform/bad-fontCharSet.pdf", ConformanceTarget::PdfA1b, "fontCharSet", nullptr},
        // Stage 9 guide I-02's three.
        {"widgetAction", "export/conform/bad-widgetAction.pdf", ConformanceTarget::PdfA1b, "widgetAction", nullptr},
        {"buttonAppearance", "export/conform/bad-buttonAppearance.pdf", ConformanceTarget::PdfA1b, "buttonAppearance", nullptr},
        {"xfa", "export/conform/bad-xfa.pdf", ConformanceTarget::PdfA2b, "xfa", nullptr},
        {"xmpProperties", "export/conform/good-x4.pdf", ConformanceTarget::PdfA2b, "xmpSchema", nullptr},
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
        // Stage 8 guide I-26's four that a repair answers (`fontGlyphs` and part 2's `jpx` no repair can).
        {"pageTree", ConformanceTarget::PdfA1b}, {"pageResources", ConformanceTarget::PdfA2b},
        {"optionalContentConfig", ConformanceTarget::PdfA2b}, {"fieldAppearance", ConformanceTarget::PdfA1b},
        {"fontCharSet", ConformanceTarget::PdfA1b},   // guide I-47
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
    // Part 1 refuses SetOCGState too: veraPDF 1.30.4 does, measured on a probe (Stage 9 guide I-02, which corrected the
    // reading this case held until then -- part 1 admitting it because it forbids layers whole).
    CHECK_FALSE(ConformanceChecker::actionAdmitted("SetOCGState", "", ConformanceTarget::PdfA1b));
    CHECK_FALSE(ConformanceChecker::actionAdmitted("SetOCGState", "", ConformanceTarget::PdfA2b));
    CHECK(ConformanceChecker::actionAdmitted("GoToE", "", ConformanceTarget::PdfA1b));
    CHECK(ConformanceChecker::annotationAdmitted("Caret", ConformanceTarget::PdfA2b));
    CHECK_FALSE(ConformanceChecker::annotationAdmitted("Caret", ConformanceTarget::PdfA1b));
}

// ==========================================================================================
// Stage 8 guide I-26 -- what veraPDF found 31 claimed copies were not, each repaired or refused
// ==========================================================================================

namespace {

bool noted(const core::BuiltCopy& copy, const char* key, const QString& context)
{
    return std::any_of(copy.report.entries.begin(), copy.report.entries.end(), [&](const core::RewriteEntry& entry) {
        return entry.key == QLatin1String(key) && entry.context.startsWith(context);
    });
}

// An object of `table`, `value` resolved -- an empty dictionary where there is none.
pdf::cos::CosObject resolved(pdf::cos::XrefTable& table, const pdf::cos::CosObject& value)
{
    if (!value.isReference()) return value;
    auto fetched = table.fetch(value.reference().number);
    return fetched ? fetched.value().object : pdf::cos::CosObject::makeDictionary({});
}

pdf::cos::CosObject catalogOf(pdf::cos::XrefTable& table) { return resolved(table, table.trailer().get("Root")); }

std::string box(const std::string& type, const std::string& body)
{
    const std::size_t length = body.size() + 8;
    std::string out{static_cast<char>((length >> 24) & 0xFF), static_cast<char>((length >> 16) & 0xFF),
                    static_cast<char>((length >> 8) & 0xFF), static_cast<char>(length & 0xFF)};
    return out + type + body;
}
std::string ihdr(int channels, int depth)
{
    std::string body("\x00\x00\x00\x10\x00\x00\x00\x10", 8);   // 16 by 16
    body += static_cast<char>(channels >> 8);
    body += static_cast<char>(channels & 0xFF);
    body += static_cast<char>(depth);
    body += std::string("\x07\x00\x00", 3);
    return box("ihdr", body);
}
std::string colr(int method, int approx, int enumerated)
{
    std::string body{static_cast<char>(method), '\x00', static_cast<char>(approx)};
    body += std::string("\x00\x00\x00", 3) + static_cast<char>(enumerated);
    return box("colr", body);
}
std::string jp2(const std::string& header)
{
    return std::string("\x00\x00\x00\x0C\x6A\x50\x20\x20\x0D\x0A\x87\x0A", 12) + box("ftyp", std::string("jp2 \x00\x00\x00\x00jp2 ", 12))
           + box("jp2h", header) + box("jp2c", std::string("\xFF\x4F\xFF\x51", 4));
}

} // namespace

TEST_CASE("conformance copy writes a damaged page tree again flat and leaves a sound one as it is", "[conformancecopy][S8-I-26]")
{
    for (const char* fixture : {"malformed/pages-loop.pdf", "malformed/pages-count-wrong.pdf"}) {
        INFO(fixture);
        const std::string bytes = read(fixture);
        auto source = pdf::cos::openWithRepair(bytes);
        REQUIRE(source.hasValue());
        CHECK(ConformanceChecker::pageTreeFault(source.value().table).has_value());   // what veraPDF gave no verdict on
        auto pages = pdf::ops::PageOps::walk(source.value().table);
        REQUIRE(pages.hasValue());
        auto copy = copyOf(bytes, ConformanceTarget::PdfA1b);
        REQUIRE(copy.hasValue());
        CHECK(copy.value().report.claimed);
        CHECK(noted(copy.value(), "conformance.changed", QStringLiteral("pageTree")));
        auto written = pdf::cos::openWithRepair(copy.value().bytes);
        REQUIRE(written.hasValue());
        CHECK_FALSE(ConformanceChecker::pageTreeFault(written.value().table).has_value());
        auto after = pdf::ops::PageOps::walk(written.value().table);
        REQUIRE(after.hasValue());
        CHECK(after.value().pages.size() == pages.value().pages.size());
    }
    // The other half (convention 22): a SOUND tree three levels deep keeps every node it had.
    auto copy = copyOf(read("assembly/inherit-resources.pdf"), ConformanceTarget::PdfA1b);
    REQUIRE(copy.hasValue());
    CHECK_FALSE(noted(copy.value(), "conformance.changed", QStringLiteral("pageTree")));
    auto written = pdf::cos::openWithRepair(copy.value().bytes);
    REQUIRE(written.hasValue());
    auto shape = pdf::ops::PageOps::shape(written.value().table);
    REQUIRE(shape.hasValue());
    CHECK(shape.value().nodes.size() == 7);
}

TEST_CASE("conformance copy to part 2 gives a page the resources it inherits and a page with its own nothing", "[conformancecopy][S8-I-26]")
{
    auto copy = copyOf(read("assembly/inherit-resources.pdf"), ConformanceTarget::PdfA2b);
    REQUIRE(copy.hasValue());
    CHECK(copy.value().report.claimed);
    auto written = pdf::cos::openWithRepair(copy.value().bytes);
    REQUIRE(written.hasValue());
    auto pages = pdf::ops::PageOps::walk(written.value().table);
    REQUIRE(pages.hasValue());
    REQUIRE(pages.value().pages.size() == 5);
    for (const pdf::ops::PageEntry& page : pages.value().pages) {
        auto dictionary = written.value().table.fetch(page.number);
        REQUIRE(dictionary.hasValue());
        CHECK(dictionary.value().object.has("Resources"));
    }
    // Part 1 has no such rule, and a page that has its own is not touched.
    auto one = copyOf(read("assembly/inherit-resources.pdf"), ConformanceTarget::PdfA1b);
    REQUIRE(one.hasValue());
    CHECK_FALSE(noted(one.value(), "conformance.added", QStringLiteral("resources")));
    auto own = copyOf(read("export/conform/good-a2b.pdf"), ConformanceTarget::PdfA2b);
    REQUIRE(own.hasValue());
    CHECK(own.value().report.claimed);
    CHECK_FALSE(noted(own.value(), "conformance.added", QStringLiteral("resources")));
}

TEST_CASE("conformance copy to part 2 names each layer configuration and takes its AS out", "[conformancecopy][S8-I-26]")
{
    auto copy = copyOf(read("assembly/layers.pdf"), ConformanceTarget::PdfA2b);
    REQUIRE(copy.hasValue());
    CHECK(copy.value().report.claimed);
    CHECK(noted(copy.value(), "conformance.removed", QStringLiteral("optionalContent AS")));
    auto written = pdf::cos::openWithRepair(copy.value().bytes);
    REQUIRE(written.hasValue());
    pdf::cos::XrefTable& table = written.value().table;
    const pdf::cos::CosObject properties = resolved(table, catalogOf(table).get("OCProperties"));
    const pdf::cos::CosObject d = resolved(table, properties.get("D"));
    CHECK(d.get("Name").isString());
    CHECK_FALSE(d.has("AS"));
    // The fixture's default was already named: it keeps its name (`Default`, the corpus's), not a made one.
    CHECK(d.get("Name").text() == "Default");
    CHECK_FALSE(noted(copy.value(), "conformance.added", QStringLiteral("optionalContent Name")));

    // An `/Order` that leaves a group out is given it (added when the plant taking that out, P10, stayed green): the
    // corpus has no such file, so this one is built here.
    tests::TinyPdf pdf;
    const int catalog = pdf.reserve();
    const int pages = pdf.reserve();
    const int page = pdf.reserve();
    const int shown = pdf.add("<< /Type /OCG /Name (Shown) >>");
    const int unlisted = pdf.add("<< /Type /OCG /Name (Unlisted) >>");
    const auto ref = [](int n) { return std::to_string(n) + " 0 R"; };
    pdf.set(catalog, "<< /Type /Catalog /Pages " + ref(pages) + " /OCProperties << /OCGs [ " + ref(shown) + " " + ref(unlisted)
                         + " ] /D << /Name (Default) /Order [ " + ref(shown) + " ] >> >> >>");
    pdf.set(pages, "<< /Type /Pages /Kids [ " + ref(page) + " ] /Count 1 >>");
    pdf.set(page, "<< /Type /Page /Parent " + ref(pages) + " /MediaBox [ 0 0 612 792 ] /Resources << >> >>");
    auto ordered = copyOf(pdf.bytes(catalog), ConformanceTarget::PdfA2b);
    REQUIRE(ordered.hasValue());
    CHECK(noted(ordered.value(), "conformance.changed", QStringLiteral("optionalContent Order")));
    auto reopened = pdf::cos::openWithRepair(ordered.value().bytes);
    REQUIRE(reopened.hasValue());
    pdf::cos::XrefTable& again = reopened.value().table;
    const pdf::cos::CosObject order = resolved(again, resolved(again, resolved(again, catalogOf(again).get("OCProperties")).get("D")).get("Order"));
    CHECK(order.items().size() == 2);
    auto checked = ConformanceChecker::check(ordered.value().bytes);
    REQUIRE(checked.hasValue());
    for (const core::ConformanceViolation& v : checked.value().of(ConformanceTarget::PdfA2b)->violations)
        CHECK(v.rule != QLatin1String("optionalContentConfig"));
}

TEST_CASE("conformance copy to part 1 gives a signature's widget of no size an empty appearance", "[conformancecopy][S8-I-26]")
{
    for (const char* fixture : {"signed/approval.pdf", "signed/certified-nochanges.pdf"}) {
        INFO(fixture);
        auto copy = copyOf(read(fixture), ConformanceTarget::PdfA1b);
        REQUIRE(copy.hasValue());
        CHECK(copy.value().report.claimed);
        CHECK(noted(copy.value(), "conformance.added", QStringLiteral("appearance Widget")));
    }
    // Parts 2 and 3 exempt a widget of no size: nothing is added there.
    auto two = copyOf(read("signed/approval.pdf"), ConformanceTarget::PdfA2b);
    REQUIRE(two.hasValue());
    CHECK(two.value().report.claimed);
    CHECK_FALSE(noted(two.value(), "conformance.added", QStringLiteral("appearance Widget")));
}

TEST_CASE("conformance copy to part 3 associates a file attachment annotation's file and the check sees one that is not", "[conformancecopy][S8-I-26]")
{
    auto copy = copyOf(read("ordinary/attachments.pdf"), ConformanceTarget::PdfA3b);
    REQUIRE(copy.hasValue());
    CHECK(copy.value().report.claimed);
    auto written = pdf::cos::openWithRepair(copy.value().bytes);
    REQUIRE(written.hasValue());
    pdf::cos::XrefTable& table = written.value().table;
    const pdf::cos::CosObject af = resolved(table, catalogOf(table).get("AF"));
    std::set<long long> listed;
    for (const pdf::cos::CosObject& item : af.items())
        if (item.isReference()) listed.insert(item.reference().number);
    auto pages = pdf::ops::PageOps::walk(table);
    REQUIRE(pages.hasValue());
    int attachments = 0;
    for (const pdf::ops::PageEntry& page : pages.value().pages) {
        const pdf::cos::CosObject annots = resolved(table, resolved(table, pdf::cos::CosObject::makeReference(page.number, 0)).get("Annots"));
        for (const pdf::cos::CosObject& item : annots.items()) {
            const pdf::cos::CosObject annotation = resolved(table, item);
            if (!(annotation.get("Subtype").isName() && annotation.get("Subtype").text() == "FileAttachment")) continue;
            ++attachments;
            REQUIRE(annotation.get("FS").isReference());
            CHECK(listed.count(annotation.get("FS").reference().number) == 1);
        }
    }
    CHECK(attachments == 1);
    // The check's half: the same copy with every `/AF` key misspelt (one byte, offsets kept) lists each file as not
    // associated -- the reading veraPDF's 6.8 has, which T11's checker did not.
    std::string unlisted = copy.value().bytes;
    for (std::size_t at = unlisted.find("/AF ["); at != std::string::npos; at = unlisted.find("/AF [", at)) unlisted[at + 2] = 'G';
    auto checked = ConformanceChecker::check(unlisted);
    REQUIRE(checked.hasValue());
    const core::ConformanceReport& three = *checked.value().of(ConformanceTarget::PdfA3b);
    CHECK_FALSE(three.conforms());
    CHECK(std::any_of(three.violations.begin(), three.violations.end(), [](const core::ConformanceViolation& v) {
        return v.rule == QLatin1String("embeddedFileRelation") && v.context == QLatin1String("AF");
    }));
}

TEST_CASE("conformance copy to part 2 takes pdf Trapped out of the packet and keeps what the schemas define", "[conformancecopy][S8-I-26]")
{
    auto copy = copyOf(read("export/conform/good-x4.pdf"), ConformanceTarget::PdfA2b);
    REQUIRE(copy.hasValue());
    CHECK(copy.value().report.claimed);
    CHECK(noted(copy.value(), "conformance.removed", QStringLiteral("metadata Trapped")));
    auto written = pdf::cos::openWithRepair(copy.value().bytes);
    REQUIRE(written.hasValue());
    const pdf::ops::MetadataOps::Reading reading = pdf::ops::MetadataOps::read(written.value().table);
    const QString pdf13 = QStringLiteral("http://ns.adobe.com/pdf/1.3/");
    const QString mm = QStringLiteral("http://ns.adobe.com/xap/1.0/mm/");
    CHECK_FALSE(reading.metadata.xmp.simpleProperty(pdf13, QStringLiteral("Trapped")).has_value());
    CHECK(reading.metadata.xmp.simpleProperty(pdf13, QStringLiteral("Producer")).has_value());
    CHECK(reading.metadata.xmp.simpleProperty(mm, QStringLiteral("DocumentID")).has_value());
    // ...and to X-4 it stays: X-4 asks for it.
    auto x4 = copyOf(read("export/conform/good-x4.pdf"), ConformanceTarget::PdfX4);
    REQUIRE(x4.hasValue());
    CHECK(x4.value().report.claimed);
    CHECK_FALSE(noted(x4.value(), "conformance.removed", QStringLiteral("metadata Trapped")));
}

TEST_CASE("conformance xmp properties are admitted by name where their schema's are listed and by namespace elsewhere", "[conformancecopy][S8-I-26]")
{
    const QString pdf13 = QStringLiteral("http://ns.adobe.com/pdf/1.3/");
    const QString xmp = QStringLiteral("http://ns.adobe.com/xap/1.0/");
    const QString mm = QStringLiteral("http://ns.adobe.com/xap/1.0/mm/");
    for (const ConformanceTarget target : {ConformanceTarget::PdfA1b, ConformanceTarget::PdfA2b, ConformanceTarget::PdfA3b}) {
        INFO(levelName(target));
        CHECK_FALSE(ConformanceChecker::xmpPropertyAdmitted(pdf13, QStringLiteral("Trapped"), target));
        CHECK(ConformanceChecker::xmpPropertyAdmitted(pdf13, QStringLiteral("Producer"), target));
        CHECK(ConformanceChecker::xmpPropertyAdmitted(mm, QStringLiteral("DocumentID"), target));
        CHECK(ConformanceChecker::xmpPropertyAdmitted(QStringLiteral("http://ns.adobe.com/photoshop/1.0/"), QStringLiteral("Anything"), target));
        CHECK_FALSE(ConformanceChecker::xmpPropertyAdmitted(QStringLiteral("http://example.org/ns/zoo/1.0/"), QStringLiteral("Animal"), target));
    }
    // XMP 2005's additions: parts 2 and 3, not part 1.
    CHECK_FALSE(ConformanceChecker::xmpPropertyAdmitted(xmp, QStringLiteral("Rating"), ConformanceTarget::PdfA1b));
    CHECK(ConformanceChecker::xmpPropertyAdmitted(xmp, QStringLiteral("Rating"), ConformanceTarget::PdfA2b));
    CHECK_FALSE(ConformanceChecker::xmpPropertyAdmitted(mm, QStringLiteral("InstanceID"), ConformanceTarget::PdfA1b));
    CHECK(ConformanceChecker::xmpPropertyAdmitted(mm, QStringLiteral("InstanceID"), ConformanceTarget::PdfA3b));
    CHECK(ConformanceChecker::xmpPropertyAdmitted(pdf13, QStringLiteral("Trapped"), ConformanceTarget::PdfX4));
}

TEST_CASE("conformance jpeg 2000 data in parts 2 and 3 is read as a JP2 file and a sound one passes", "[conformancecopy][S8-I-26]")
{
    const std::string sound = jp2(ihdr(3, 7) + colr(1, 0, 16));
    CHECK(ConformanceChecker::jpxFault(sound).isEmpty());
    CHECK(ConformanceChecker::jpxFault(jp2(ihdr(1, 7) + colr(1, 1, 17) + colr(2, 0, 0))).isEmpty());   // one of the best fidelity
    CHECK(ConformanceChecker::jpxFault(std::string("\xFF\x4F\xFF\x51", 4)) == QStringLiteral("codestream"));
    CHECK(ConformanceChecker::jpxFault(jp2(colr(1, 0, 16))) == QStringLiteral("ihdr"));
    CHECK(ConformanceChecker::jpxFault(jp2(ihdr(2, 7) + colr(1, 0, 16))) == QStringLiteral("channels"));
    CHECK(ConformanceChecker::jpxFault(jp2(ihdr(3, 255) + box("bpcc", std::string("\x07\x07\x0F", 3)) + colr(1, 0, 16))) == QStringLiteral("depth"));
    CHECK(ConformanceChecker::jpxFault(jp2(ihdr(3, 255) + box("bpcc", std::string("\x07\x07\x07", 3)) + colr(1, 0, 16))).isEmpty());
    CHECK(ConformanceChecker::jpxFault(jp2(ihdr(3, 7))) == QStringLiteral("colr"));
    CHECK(ConformanceChecker::jpxFault(jp2(ihdr(3, 7) + colr(1, 0, 16) + colr(2, 0, 0))) == QStringLiteral("approx"));
    CHECK(ConformanceChecker::jpxFault(jp2(ihdr(3, 7) + colr(4, 0, 0))) == QStringLiteral("method"));
    CHECK(ConformanceChecker::jpxFault(jp2(ihdr(3, 7) + colr(1, 0, 19))) == QStringLiteral("enumCs"));
    // The corpus's own: a bare codestream, refused in every part, so neither its file nor `bad-jpx.pdf` claims 2b.
    auto copy = copyOf(read("ordinary/image-jpx.pdf"), ConformanceTarget::PdfA2b);
    REQUIRE(copy.hasValue());
    CHECK_FALSE(copy.value().report.claimed);
    REQUIRE(copy.value().report.conformance.has_value());
    CHECK(rulesLeft(*copy.value().report.conformance).count("jpx") == 1);
}

TEST_CASE("conformance a code a simple font draws with no glyph is refused and the copy of such a file claims nothing", "[conformancecopy][S8-I-26]")
{
    // `latin-embedded.pdf` draws O and P in a face of seven glyphs: veraPDF's 6.3.5 / 6.2.11.4.1, which T11's width
    // check skipped (it compared no `.notdef`).
    for (const ConformanceTarget target : {ConformanceTarget::PdfA1b, ConformanceTarget::PdfA2b, ConformanceTarget::PdfA3b}) {
        INFO(levelName(target));
        auto copy = copyOf(read("ordinary/latin-embedded.pdf"), target);
        REQUIRE(copy.hasValue());
        CHECK_FALSE(copy.value().report.claimed);
        REQUIRE(copy.value().report.conformance.has_value());
        CHECK(rulesLeft(*copy.value().report.conformance).count("fontGlyphs") == 1);
        CHECK(rulesLeft(*copy.value().report.conformance).count("fontWidths") == 0);   // the fault is the glyph, said once
    }
    // The other half: its sibling with every glyph it draws claims each part.
    auto sibling = copyOf(read("ordinary/cjk-embedded.pdf"), ConformanceTarget::PdfA2b);
    REQUIRE(sibling.hasValue());
    CHECK(sibling.value().report.claimed);
}

// Stage 8 guide I-44, the user's request at M-04: a presentation that says it is PDF/UA could be no PDF/A for that alone.
TEST_CASE("conformance copy describes what a file says of PDF UA and drops it where a page is drawn as a picture", "[conformancecopy][S8-I-44][A-143]")
{
    struct Reset {
        ~Reset() { ConformanceRepair::setSkippedForTesting({}); }
    } reset;
    const QString ua = QStringLiteral("http://www.aiim.org/pdfua/ns/id/");
    const auto packetOf = [](const std::string& bytes) {
        auto opened = pdf::cos::openWithRepair(bytes);
        REQUIRE(opened.hasValue());
        return pdf::ops::MetadataOps::read(opened.value().table).metadata.xmp;
    };
    const auto timesDescribed = [&](const core::XmpPacket& packet) {
        const std::vector<QString> all = packet.describedNamespaces();
        return std::count(all.begin(), all.end(), ua);
    };
    for (const auto& [name, bytes] : madeSources()) {
        for (const ConformanceTarget target : {ConformanceTarget::PdfA1b, ConformanceTarget::PdfA2b, ConformanceTarget::PdfA3b}) {
            INFO(name << " " << levelName(target));
            ConformanceRepair::setSkippedForTesting({});
            auto copy = copyOf(bytes, target);
            REQUIRE(copy.hasValue());
            CHECK(copy.value().report.claimed);
            const core::XmpPacket packet = packetOf(copy.value().bytes);
            // `good-a2b.pdf`'s page is transparent, so part 1 draws it as a picture: the label goes. Everywhere else it stays.
            const bool drawn = noted(copy.value(), "conformance.pageFlattened", QString());
            CHECK(drawn == (target == ConformanceTarget::PdfA1b && name.find("good-a2b") != std::string::npos));
            CHECK(packet.simpleProperty(ua, QStringLiteral("part")).has_value() == !drawn);
            CHECK(noted(copy.value(), "conformance.removed", QStringLiteral("claim PDF/UA")) == drawn);
            CHECK(noted(copy.value(), "conformance.added", QStringLiteral("metadata PDF/UA description")) == !drawn);
            CHECK(timesDescribed(packet) == (drawn ? 0 : 1));
            // What was described beside it still is.
            if (name.find("beside") != std::string::npos) {
                const std::vector<QString> all = packet.describedNamespaces();
                CHECK(std::count(all.begin(), all.end(), QStringLiteral("http://example.org/ns/zoo/1.0/")) == 1);
            }
            // The CONTROL (A-66's way): without the repair, nothing claimed and the schema left -- where the label stays.
            if (!drawn) {
                ConformanceRepair::setSkippedForTesting({"pdfUa"});
                auto left = copyOf(bytes, target);
                REQUIRE(left.hasValue());
                CHECK_FALSE(left.value().report.claimed);
                CHECK(rulesLeft(*left.value().report.conformance).count("xmpSchema") == 1);
            }
            // A copy of the copy describes it no second time.
            ConformanceRepair::setSkippedForTesting({});
            auto again = copyOf(copy.value().bytes, target);
            REQUIRE(again.hasValue());
            CHECK(again.value().report.claimed);
            CHECK(timesDescribed(packetOf(again.value().bytes)) == (drawn ? 0 : 1));
        }
    }
    // WHEN IT SHOULD NOT (convention 22): a part that is no number, a property ISO 14289 does not have, one with children --
    // a description would be false of each, so none is written and nothing is claimed.
    for (const char* odd : {"<u:part xmlns:u=\"http://www.aiim.org/pdfua/ns/id/\">one</u:part>",
                            "<u:colour xmlns:u=\"http://www.aiim.org/pdfua/ns/id/\">1</u:colour>",
                            "<u:part xmlns:u=\"http://www.aiim.org/pdfua/ns/id/\"><rdf:Alt><rdf:li>1</rdf:li></rdf:Alt></u:part>"}) {
        INFO(odd);
        auto copy = copyOf(withPacketXml("export/conform/good-a1b.pdf", odd, "</rdf:Description>"), ConformanceTarget::PdfA2b);
        REQUIRE(copy.hasValue());
        CHECK_FALSE(copy.value().report.claimed);
        CHECK(rulesLeft(*copy.value().report.conformance).count("xmpSchema") == 1);
        CHECK_FALSE(noted(copy.value(), "conformance.added", QStringLiteral("metadata PDF/UA")));
    }
}

TEST_CASE("conformance xmp a schema is described in the packet's own list or a new one and nothing else moves", "[conformancecopy][xmp][S8-I-44][A-143]")
{
    const core::XmpPacket::SchemaDescription schema{QStringLiteral("A <schema> & more"), QStringLiteral("http://example.org/ns/one/"), QStringLiteral("one"),
                                                    {{QStringLiteral("Thing"), QStringLiteral("Text"), QStringLiteral("external"), QStringLiteral("a thing")}}};
    const auto packetWith = [](const QByteArray& inside) {
        return QByteArray("<x:xmpmeta xmlns:x=\"adobe:ns:meta/\"><r:RDF xmlns:r=\"http://www.w3.org/1999/02/22-rdf-syntax-ns#\">"
                          "<r:Description r:about=\"\" xmlns:dc=\"http://purl.org/dc/elements/1.1/\" dc:format=\"application/pdf\"/>")
               + inside + "</r:RDF></x:xmpmeta>";
    };
    const QByteArray list = "<r:Description r:about=\"\" xmlns:pdfaExtension=\"http://www.aiim.org/pdfa/ns/extension/\"><pdfaExtension:schemas>";
    // None, and one with an empty-but-open list: described once, and with the insertion taken out every byte is what it was.
    for (const QByteArray& inside : {QByteArray(), QByteArray(list + "<r:Bag> </r:Bag></pdfaExtension:schemas></r:Description>")}) {
        const QByteArray source = packetWith(inside);
        auto described = core::XmpPacket::parse(source).withSchemaDescribed(schema);
        REQUIRE(described.hasValue());
        const QByteArray& out = described.value();
        CHECK(core::XmpPacket::parse(out).describedNamespaces() == std::vector<QString>{schema.namespaceUri});
        qsizetype same = 0;
        while (same < source.size() && source.at(same) == out.at(same)) ++same;
        CHECK(out.right(source.size() - same) == source.mid(same));
        CHECK(out.count("pdfaExtension:schemas>") == 2);   // one list, opened and closed
    }
    // A list in a form this does not add to, and a packet not parsed: refused, nothing written.
    for (const QByteArray& source : {packetWith(list + "<r:Bag/></pdfaExtension:schemas></r:Description>"), QByteArray("not a packet")}) {
        auto refused = core::XmpPacket::parse(source).withSchemaDescribed(schema);
        REQUIRE_FALSE(refused.hasValue());
        CHECK(QLatin1String(refused.error().messageKey) == QLatin1String("error.xmp.notEditable"));
    }
}

// Stage 8 guide I-45: a value not written as its schema has it. Found by veraPDF on the user's own file once I-44's repair
// let it claim: a copy with no fault left that this checker knew, and not PDF/A.
TEST_CASE("conformance copy writes a language in plain text as the list its schema asks for and claims nothing over a value it cannot", "[conformancecopy][S8-I-45][A-144]")
{
    struct Reset {
        ~Reset() { ConformanceRepair::setSkippedForTesting({}); }
    } reset;
    using Form = core::XmpPacket::ValueForm;
    const QString dc = QStringLiteral("http://purl.org/dc/elements/1.1/");
    const std::string canva = madeSources().at("made/ua-canva-good-a1b.pdf");
    for (const ConformanceTarget target : {ConformanceTarget::PdfA1b, ConformanceTarget::PdfA2b, ConformanceTarget::PdfA3b}) {
        INFO(levelName(target));
        ConformanceRepair::setSkippedForTesting({});
        auto copy = copyOf(canva, target);
        REQUIRE(copy.hasValue());
        CHECK(copy.value().report.claimed);
        CHECK(noted(copy.value(), "conformance.changed", QStringLiteral("metadata language")));
        auto opened = pdf::cos::openWithRepair(copy.value().bytes);
        REQUIRE(opened.hasValue());
        int languages = 0;
        for (const auto& value : pdf::ops::MetadataOps::read(opened.value().table).metadata.xmp.propertyValues()) {
            if (value.namespaceUri != dc || value.localName != QLatin1String("language")) continue;
            ++languages;
            CHECK(value.form == Form::Bag);
            CHECK(value.items == std::vector<QString>{QStringLiteral("zh-TW")});
        }
        CHECK(languages == 1);
        // The control: without the repair the value is seen, and nothing is claimed.
        ConformanceRepair::setSkippedForTesting({"xmpValues"});
        auto left = copyOf(canva, target);
        REQUIRE(left.hasValue());
        CHECK_FALSE(left.value().report.claimed);
        CHECK(rulesLeft(*left.value().report.conformance).count("xmpSchema") == 1);
    }
    ConformanceRepair::setSkippedForTesting({});
    // What no repair answers -- a date that is none, a list of the wrong kind, a flag no Boolean: left, and nothing claimed.
    for (const char* odd : {"<d:date xmlns:d=\"http://purl.org/dc/elements/1.1/\">last spring</d:date>",
                            "<d:language xmlns:d=\"http://purl.org/dc/elements/1.1/\"><rdf:Seq><rdf:li>en</rdf:li></rdf:Seq></d:language>",
                            "<r:Marked xmlns:r=\"http://ns.adobe.com/xap/1.0/rights/\">yes</r:Marked>"}) {
        INFO(odd);
        auto copy = copyOf(withPacketXml("export/conform/good-a1b.pdf", odd, "</rdf:Description>"), ConformanceTarget::PdfA2b);
        REQUIRE(copy.hasValue());
        CHECK_FALSE(copy.value().report.claimed);
        CHECK(rulesLeft(*copy.value().report.conformance).count("xmpSchema") == 1);
        // ...and as it was: a date that is none is not made a list of one, for nothing.
        CHECK_FALSE(noted(copy.value(), "conformance.changed", QStringLiteral("metadata date")));
    }
}

TEST_CASE("conformance xmp values are read with their form and held to what each property is", "[conformancecopy][xmp][S8-I-45][A-144]")
{
    using Form = core::XmpPacket::ValueForm;
    const auto packetWith = [](const QByteArray& description) {
        return QByteArray("<x:xmpmeta xmlns:x=\"adobe:ns:meta/\"><rdf:RDF xmlns:rdf=\"http://www.w3.org/1999/02/22-rdf-syntax-ns#\">")
               + description + "</rdf:RDF></x:xmpmeta>";
    };
    const QByteArray open = "<rdf:Description rdf:about=\"\" xmlns:dc=\"http://purl.org/dc/elements/1.1/\" xmlns:xmp=\"http://ns.adobe.com/xap/1.0/\""
                            " xmlns:xmpRights=\"http://ns.adobe.com/xap/1.0/rights/\" xmlns:xmpMM=\"http://ns.adobe.com/xap/1.0/mm/\"";
    struct Row {
        const char* property;
        Form form;
        bool fits;
    };
    for (const Row& row : std::vector<Row>{
             {"<dc:language>en</dc:language>", Form::Simple, false},
             {"<dc:language><rdf:Bag><rdf:li>en</rdf:li></rdf:Bag></dc:language>", Form::Bag, true},
             {"<dc:creator><rdf:Seq><rdf:li>A</rdf:li><rdf:li>B</rdf:li></rdf:Seq></dc:creator>", Form::Seq, true},
             {"<dc:creator><rdf:Bag><rdf:li>A</rdf:li></rdf:Bag></dc:creator>", Form::Bag, false},
             {"<dc:title><rdf:Alt><rdf:li xml:lang=\"x-default\">T</rdf:li></rdf:Alt></dc:title>", Form::Alt, true},
             {"<dc:subject><rdf:Bag><rdf:li rdf:parseType=\"Resource\"><dc:x>1</dc:x></rdf:li></rdf:Bag></dc:subject>", Form::Bag, false},
             {"<dc:date><rdf:Seq><rdf:li>2026-12-22</rdf:li></rdf:Seq></dc:date>", Form::Seq, true},
             {"<dc:format>application/pdf</dc:format>", Form::Simple, true},
             {"<dc:format>a PDF</dc:format>", Form::Simple, false},
             {"<xmp:CreateDate>2026-12-22T04:25:39+08:00</xmp:CreateDate>", Form::Simple, true},
             {"<xmp:CreateDate>22 December</xmp:CreateDate>", Form::Simple, false},
             {"<xmp:Rating>4</xmp:Rating>", Form::Simple, true},
             {"<xmp:Rating>good</xmp:Rating>", Form::Simple, false},
             {"<xmp:BaseURL rdf:resource=\"http://example.org/\"/>", Form::Simple, true},
             {"<xmpRights:Marked>True</xmpRights:Marked>", Form::Simple, true},
             {"<xmpRights:Marked>true</xmpRights:Marked>", Form::Simple, false},
             {"<xmpMM:DerivedFrom rdf:parseType=\"Resource\"><dc:x>1</dc:x></xmpMM:DerivedFrom>", Form::Other, true},
             {"<xmpMM:History><rdf:Seq><rdf:li rdf:parseType=\"Resource\"><dc:x>1</dc:x></rdf:li></rdf:Seq></xmpMM:History>", Form::Seq, true},
             {"<xmpMM:History><rdf:Seq><rdf:li>saved</rdf:li></rdf:Seq></xmpMM:History>", Form::Seq, false},
             {"<xmpMM:History>saved</xmpMM:History>", Form::Simple, false}}) {
        INFO(row.property);
        const std::vector<core::XmpPacket::PropertyValue> values =
            core::XmpPacket::parse(packetWith(open + ">" + row.property + "</rdf:Description>")).propertyValues();
        REQUIRE(values.size() == 1);
        CHECK(values.front().form == row.form);
        CHECK(ConformanceChecker::xmpValueFits(values.front()) == row.fits);
    }
    // An attribute, in a description with no end tag and in one with: written as the list, the title still what it was.
    for (const char* close : {"/>", "><xmp:Nickname>N</xmp:Nickname></rdf:Description>"}) {
        INFO(close);
        const core::XmpPacket packet = core::XmpPacket::parse(packetWith(open + " dc:title=\"One &amp; two\" dc:source=\"s\"" + close));
        REQUIRE(packet.isParsed());
        const QString dc = QStringLiteral("http://purl.org/dc/elements/1.1/");
        auto listed = packet.withSimpleAsList(dc, QStringLiteral("dc"), QStringLiteral("title"), Form::Alt);
        REQUIRE(listed.hasValue());
        const core::XmpPacket after = core::XmpPacket::parse(listed.value());
        CHECK(after.value(core::XmpField::Title) == std::optional<QString>(QStringLiteral("One & two")));
        CHECK(after.simpleProperty(dc, QStringLiteral("source")) == std::optional<QString>(QStringLiteral("s")));
        for (const core::XmpPacket::PropertyValue& value : after.propertyValues())
            if (value.localName == QLatin1String("title")) CHECK(value.form == Form::Alt);
        // One that is a list already is not written again.
        CHECK_FALSE(after.withSimpleAsList(dc, QStringLiteral("dc"), QStringLiteral("title"), Form::Alt).hasValue());
    }
}

// ==========================================================================================
// Stage 8 guide I-46, I-47 and I-49 -- what veraPDF found false in M-04's claimed copies
// ==========================================================================================

namespace {

// `source` with object `number` replaced by `object` (and its stream's bytes) -- an update appended, as a save appends one.
std::string withObject(const std::string& source, long long number, const pdf::cos::CosObject& object,
                       std::optional<std::string> streamBytes = {})
{
    auto opened = pdf::cos::openWithRepair(source);
    REQUIRE(opened.hasValue());
    pdf::cos::XrefTable& table = opened.value().table;
    pdf::cos::ObjectDelta delta(table);
    pdf::cos::IncrementalWriter::protectOriginal(table, delta);
    delta.replace(number, object, std::move(streamBytes));
    auto update = pdf::cos::IncrementalWriter::append(source, table, delta);
    REQUIRE(update.hasValue());
    return source + update.value().bytes;
}

pdf::cos::CosObject objectOf(const std::string& bytes, long long number)
{
    auto opened = pdf::cos::openWithRepair(bytes);
    REQUIRE(opened.hasValue());
    auto fetched = opened.value().table.fetch(number);
    REQUIRE(fetched.hasValue());
    return fetched.value().object;
}

// `dictionary` with `key` set to `value`, or taken out where `value` is none.
pdf::cos::CosObject withKey(const pdf::cos::CosObject& dictionary, const std::string& key, std::optional<pdf::cos::CosObject> value)
{
    std::vector<pdf::cos::CosObject::Entry> entries;
    for (const auto& entry : dictionary.entries())
        if (entry.key != key) entries.push_back(entry);
    if (value) entries.push_back({key, *value});
    return pdf::cos::CosObject::makeDictionary(std::move(entries));
}

// The good part-1 file with the four Info entries pdfTeX's `hyperref` leaves empty: `/Title ()` beside a packet whose
// dc:title is not, and `/Author ()`, `/Subject ()`, `/Keywords ()` with no counterpart at all.
std::string withEmptyInfo()
{
    const std::string source = read("export/conform/good-a1b.pdf");
    auto opened = pdf::cos::openWithRepair(source);
    REQUIRE(opened.hasValue());
    const long long info = pdf::ops::MetadataOps::read(opened.value().table).infoNumber;
    REQUIRE(info > 0);
    pdf::cos::CosObject dictionary = objectOf(source, info);
    for (const char* key : {"Title", "Author", "Subject", "Keywords"})
        dictionary = withKey(dictionary, key, pdf::cos::CosObject::makeString(std::string()));
    return withObject(source, info, dictionary);
}

std::size_t violationsOf(const core::ConformanceReports& reports, ConformanceTarget target, const char* rule)
{
    const core::ConformanceReport& report = *reports.of(target);
    return static_cast<std::size_t>(std::count_if(report.violations.begin(), report.violations.end(),
                                                  [&](const core::ConformanceViolation& v) { return v.rule == QLatin1String(rule); }));
}

// The fixture's subset Type 1 font: its dictionary's number, its descriptor's, and its program's.
struct Type1Font {
    long long font = -1;
    long long descriptor = -1;
    long long program = -1;
};

Type1Font charSetFont(const std::string& bytes)
{
    const QJsonObject wanted = [] {
        QFile file(tests::corpusFile("labels/export-conform-bad-fontCharSet.json"));
        REQUIRE(file.open(QIODevice::ReadOnly));
        return QJsonDocument::fromJson(file.readAll()).object();
    }();
    Type1Font out;
    out.font = wanted.value(QLatin1String("object")).toInteger();
    const pdf::cos::CosObject font = objectOf(bytes, out.font);
    REQUIRE(font.get("FontDescriptor").isReference());
    out.descriptor = font.get("FontDescriptor").reference().number;
    const pdf::cos::CosObject descriptor = objectOf(bytes, out.descriptor);
    REQUIRE(descriptor.get("FontFile").isReference());
    out.program = descriptor.get("FontFile").reference().number;
    return out;
}

std::string programBytes(const std::string& bytes, long long number)
{
    auto opened = pdf::cos::openWithRepair(bytes);
    REQUIRE(opened.hasValue());
    auto fetched = opened.value().table.fetch(number);
    REQUIRE(fetched.hasValue());
    auto decoded = pdf::cos::decodeStream(fetched.value().object, opened.value().table.sourceOf(number));
    REQUIRE(decoded.hasValue());
    return std::string(reinterpret_cast<const char*>(decoded.value().data()), decoded.value().size());
}

} // namespace

TEST_CASE("conformance part 1 holds an empty Info entry to its counterpart and the copy takes it out", "[conformancecopy][S8-I-46][A-145]")
{
    struct Reset {
        ~Reset() { ConformanceRepair::setSkippedForTesting({}); }
    } reset;
    const std::string source = withEmptyInfo();
    auto checked = ConformanceChecker::check(source);
    REQUIRE(checked.hasValue());
    // veraPDF's 6.7.3 tests 2 to 5 on M-04's paper: each empty entry with no counterpart, or a counterpart that is not empty.
    CHECK(violationsOf(checked.value(), ConformanceTarget::PdfA1b, "infoMatchesXmp") == 4);
    CHECK(violationsOf(checked.value(), ConformanceTarget::PdfA2b, "infoMatchesXmp") == 0);   // part 1's rule only
    // The control: the good file it was made from has none.
    auto good = ConformanceChecker::check(read("export/conform/good-a1b.pdf"));
    REQUIRE(good.hasValue());
    CHECK(violationsOf(good.value(), ConformanceTarget::PdfA1b, "infoMatchesXmp") == 0);

    auto copy = copyOf(source, ConformanceTarget::PdfA1b);
    REQUIRE(copy.hasValue());
    CHECK(copy.value().report.claimed);
    for (const char* key : {"Title", "Author", "Subject", "Keywords"}) {
        INFO(key);
        CHECK(noted(copy.value(), "conformance.removed", QStringLiteral("empty %1").arg(QLatin1String(key))));
    }
    auto opened = pdf::cos::openWithRepair(copy.value().bytes);
    REQUIRE(opened.hasValue());
    const pdf::ops::MetadataOps::Reading reading = pdf::ops::MetadataOps::read(opened.value().table);
    REQUIRE(reading.infoNumber > 0);
    const pdf::cos::CosObject info = objectOf(copy.value().bytes, reading.infoNumber);
    for (const char* key : {"Author", "Subject", "Keywords"}) CHECK_FALSE(info.has(key));
    // Part 2 asks nothing of an empty entry: its copy leaves them.
    auto two = copyOf(source, ConformanceTarget::PdfA2b);
    REQUIRE(two.hasValue());
    CHECK(two.value().report.claimed);
    CHECK_FALSE(noted(two.value(), "conformance.removed", QStringLiteral("empty")));
    // The plant: without the repair the check finds them and nothing is claimed.
    ConformanceRepair::setSkippedForTesting({"emptyInfo"});
    auto left = copyOf(source, ConformanceTarget::PdfA1b);
    REQUIRE(left.hasValue());
    CHECK_FALSE(left.value().report.claimed);
    CHECK(rulesLeft(*left.value().report.conformance).count("infoMatchesXmp") == 1);
}

TEST_CASE("conformance a Type 1 program's glyph names are read in binary hex and PFB form and refused when they do not read",
          "[conformancecopy][S8-I-47][A-146]")
{
    const std::string file = read("export/conform/bad-fontCharSet.pdf");
    const Type1Font font = charSetFont(file);
    const std::string program = programBytes(file, font.program);
    const std::set<std::string> glyphs{"a", "b"};   // `.notdef` aside, as veraPDF reads it
    auto names = pdf::ops::programGlyphNames(program, true);
    REQUIRE(names.has_value());
    CHECK(*names == glyphs);

    // The same program with its encrypted part in hex, as some fonts carry it.
    const std::size_t eexec = program.find("eexec\n");
    REQUIRE(eexec != std::string::npos);
    const std::size_t clearEnd = eexec + 6;
    const std::size_t trailer = program.find(std::string(64, '0'));
    REQUIRE(trailer != std::string::npos);
    std::string hex = program.substr(0, clearEnd);
    static const char digits[] = "0123456789abcdef";
    for (std::size_t i = clearEnd; i < trailer; ++i) {
        const auto byte = static_cast<unsigned char>(program[i]);
        hex.push_back(digits[byte >> 4]);
        hex.push_back(digits[byte & 15]);
        if ((i - clearEnd) % 32 == 31) hex.push_back('\n');
    }
    hex.push_back('\n');
    hex += program.substr(trailer);
    names = pdf::ops::programGlyphNames(hex, true);
    REQUIRE(names.has_value());
    CHECK(*names == glyphs);

    // As a PFB: each part behind a six-byte segment header.
    const auto segment = [](unsigned char type, const std::string& part) {
        std::string out{static_cast<char>(0x80), static_cast<char>(type)};
        for (int shift = 0; shift < 32; shift += 8) out.push_back(static_cast<char>((part.size() >> shift) & 0xFF));
        return out + part;
    };
    const std::string pfb = segment(1, program.substr(0, clearEnd)) + segment(2, program.substr(clearEnd, trailer - clearEnd))
                            + segment(1, program.substr(trailer)) + std::string{static_cast<char>(0x80), 3};
    names = pdf::ops::programGlyphNames(pfb, true);
    REQUIRE(names.has_value());
    CHECK(*names == glyphs);

    // What does not read is refused, never guessed: no eexec, the encrypted part cut, a segment longer than the file.
    CHECK_FALSE(pdf::ops::programGlyphNames(program.substr(0, eexec), true).has_value());
    CHECK_FALSE(pdf::ops::programGlyphNames(program.substr(0, clearEnd + (trailer - clearEnd) / 2), true).has_value());
    CHECK_FALSE(pdf::ops::programGlyphNames(pfb.substr(0, 40), true).has_value());
    CHECK_FALSE(pdf::ops::programGlyphNames("not a font at all", true).has_value());

    CHECK(ConformanceChecker::charSetNames("/.notdef/a/b") == glyphs);
    CHECK(ConformanceChecker::charSetNames("/b /a") == glyphs);
    CHECK(ConformanceChecker::subsetName("RPCTYA+RawPageCorpusType1"));
    CHECK_FALSE(ConformanceChecker::subsetName("RawPageCorpusType1"));
    CHECK_FALSE(ConformanceChecker::subsetName("RPCTyA+RawPageCorpusType1"));
}

TEST_CASE("conformance a subset Type 1 font's CharSet is held to its program as veraPDF holds each part and the copy writes it",
          "[conformancecopy][S8-I-47][A-146]")
{
    struct Reset {
        ~Reset() { ConformanceRepair::setSkippedForTesting({}); }
    } reset;
    const std::string file = read("export/conform/bad-fontCharSet.pdf");
    const Type1Font font = charSetFont(file);
    const pdf::cos::CosObject descriptor = objectOf(file, font.descriptor);
    const auto charSet = [&](std::optional<std::string> value) {
        return withObject(file, font.descriptor,
                          withKey(descriptor, "CharSet", value ? std::optional<pdf::cos::CosObject>(pdf::cos::CosObject::makeString(*value))
                                                               : std::nullopt));
    };
    // What veraPDF 1.30.4 said of each, measured 2026-12-22 (guide I-47): part 1 faults a list missing a glyph or no
    // list; parts 2 and 3 fault a list that is not the glyphs exactly, and no list is no fault. NOT COVERED here
    // (convention 19): the fixture SHOWS every glyph its program holds, so this matrix cannot tell the program's glyphs
    // from the glyphs shown -- where our part 1 is stricter than veraPDF's test (guide I-50); A-149 holds that apart.
    struct Case {
        const char* what;
        std::string bytes;
        bool one;
        bool later;
    };
    const std::vector<Case> cases{
        {"missing b", file, true, true},
        {"exact", charSet("/a/b"), false, false},
        {"exact with .notdef, in another order", charSet("/b/.notdef/a"), false, false},
        {"one name more", charSet("/a/b/c"), false, true},
        {"none", charSet(std::nullopt), true, false},
    };
    for (const Case& c : cases) {
        INFO(c.what);
        auto checked = ConformanceChecker::check(c.bytes);
        REQUIRE(checked.hasValue());
        CHECK((violationsOf(checked.value(), ConformanceTarget::PdfA1b, "fontCharSet") == 1) == c.one);
        CHECK((violationsOf(checked.value(), ConformanceTarget::PdfA2b, "fontCharSet") == 1) == c.later);
        CHECK((violationsOf(checked.value(), ConformanceTarget::PdfA3b, "fontCharSet") == 1) == c.later);
    }
    // A font whose name does not say subset is asked nothing (veraPDF's own reading): the control on the name.
    {
        const pdf::cos::CosObject whole = withKey(objectOf(file, font.font), "BaseFont", pdf::cos::CosObject::makeName("RawPageCorpusType1"));
        auto checked = ConformanceChecker::check(withObject(file, font.font, whole));
        REQUIRE(checked.hasValue());
        CHECK(violationsOf(checked.value(), ConformanceTarget::PdfA1b, "fontCharSet") == 0);
        CHECK(violationsOf(checked.value(), ConformanceTarget::PdfA2b, "fontCharSet") == 0);
    }
    // Each part's copy writes the program's glyphs and claims; the plant leaves the rule and claims nothing.
    for (const ConformanceTarget target : {ConformanceTarget::PdfA1b, ConformanceTarget::PdfA2b, ConformanceTarget::PdfA3b}) {
        INFO(levelName(target));
        ConformanceRepair::setSkippedForTesting({});
        auto copy = copyOf(file, target);
        REQUIRE(copy.hasValue());
        CHECK(copy.value().report.claimed);
        CHECK(noted(copy.value(), "conformance.changed", QStringLiteral("CharSet RPCTYA+RawPageCorpusType1")));
        auto opened = pdf::cos::openWithRepair(copy.value().bytes);
        REQUIRE(opened.hasValue());
        int fonts = 0;
        for (const long long number : pdf::cos::FullWriter::reachable(opened.value().table)) {
            auto value = opened.value().table.fetch(number);
            if (!value || !value.value().object.isDictionary()) continue;
            const pdf::cos::CosObject& object = value.value().object;
            const pdf::cos::CosObject fontName = resolved(opened.value().table, object.get("FontName"));   // a reference (guide I-50)
            if (!fontName.isName() || fontName.text() != "RPCTYA+RawPageCorpusType1") continue;
            ++fonts;
            REQUIRE(object.get("CharSet").isString());
            CHECK(ConformanceChecker::charSetNames(object.get("CharSet").text()) == std::set<std::string>{"a", "b"});
        }
        CHECK(fonts == 1);
        ConformanceRepair::setSkippedForTesting({"charSets"});
        auto left = copyOf(file, target);
        REQUIRE(left.hasValue());
        CHECK_FALSE(left.value().report.claimed);
        CHECK(rulesLeft(*left.value().report.conformance).count("fontCharSet") == 1);
    }
    ConformanceRepair::setSkippedForTesting({});
    // A program that does not read: parts 2 and 3 take the list out, which they do not ask for, and claim; part 1, which
    // asks for it, is left with the rule.
    const std::string unreadable = withObject(file, font.program,
                                              pdf::cos::CosObject::makeStream(std::vector<pdf::cos::CosObject::Entry>{
                                                                                  {"Length1", pdf::cos::CosObject::makeInteger(9)},
                                                                                  {"Length2", pdf::cos::CosObject::makeInteger(0)},
                                                                                  {"Length3", pdf::cos::CosObject::makeInteger(0)}},
                                                                              pdf::cos::CosStreamData{}),
                                              std::string("not a font"));
    auto two = copyOf(unreadable, ConformanceTarget::PdfA2b);
    REQUIRE(two.hasValue());
    CHECK(noted(two.value(), "conformance.removed", QStringLiteral("CharSet RPCTYA+RawPageCorpusType1")));
    CHECK(rulesLeft(*two.value().report.conformance).count("fontCharSet") == 0);
    auto one = copyOf(unreadable, ConformanceTarget::PdfA1b);
    REQUIRE(one.hasValue());
    CHECK_FALSE(one.value().report.claimed);
    CHECK(rulesLeft(*one.value().report.conformance).count("fontCharSet") == 1);
}

TEST_CASE("conformance a font's name is read through a reference and part 1 asks every glyph of the program",
          "[conformancecopy][S8-I-50][A-149]")
{
    const std::string file = read("export/conform/bad-fontCharSet.pdf");
    const Type1Font font = charSetFont(file);
    const pdf::cos::CosObject dictionary = objectOf(file, font.font);
    const pdf::cos::CosObject descriptor = objectOf(file, font.descriptor);
    // The fixture keeps pdfTeX's shape for a figure's font: both names are references, the font drawn in a form.
    REQUIRE(dictionary.get("BaseFont").isReference());
    REQUIRE(descriptor.get("FontName").isReference());
    const QString name = QStringLiteral("RPCTYA+RawPageCorpusType1");
    const auto contextOf = [](const core::ConformanceReports& reports, ConformanceTarget target, const char* rule) {
        for (const core::ConformanceViolation& v : reports.of(target)->violations)
            if (v.rule == QLatin1String(rule)) return v.context;
        return QStringLiteral("<none>");
    };

    // The three places the check names a font, each through the reference: the CharSet rule (which skipped a font it
    // could not name), an unembedded font's, and a width's.
    auto checked = ConformanceChecker::check(file);
    REQUIRE(checked.hasValue());
    CHECK(contextOf(checked.value(), ConformanceTarget::PdfA1b, "fontCharSet") == name);
    CHECK(contextOf(checked.value(), ConformanceTarget::PdfA2b, "fontCharSet") == name);
    {
        auto bare = ConformanceChecker::check(withObject(file, font.descriptor, withKey(descriptor, "FontFile", std::nullopt)));
        REQUIRE(bare.hasValue());
        CHECK(contextOf(bare.value(), ConformanceTarget::PdfA1b, "fontNotEmbedded") == name);
    }
    {
        // The width rule reads TrueType and CFF programs, not a Type 1 `/FontFile`: the page's TrueType face is made to
        // name itself through the same reference, with every width wrong.
        long long face = -1;
        pdf::cos::CosObject faceDictionary;
        auto opened = pdf::cos::openWithRepair(file);
        REQUIRE(opened.hasValue());
        for (const long long number : pdf::cos::FullWriter::reachable(opened.value().table)) {
            auto value = opened.value().table.fetch(number);
            if (value && value.value().object.isDictionary() && value.value().object.get("Subtype").isName()
                && value.value().object.get("Subtype").text() == "TrueType") {
                face = number;
                faceDictionary = value.value().object;
            }
        }
        REQUIRE(face > 0);
        const pdf::cos::CosObject* widths = faceDictionary.find("Widths");
        REQUIRE(widths != nullptr);
        REQUIRE(widths->isArray());
        std::vector<pdf::cos::CosObject> narrow(widths->items().size(), pdf::cos::CosObject::makeInteger(1));
        const pdf::cos::CosObject renamed = withKey(withKey(faceDictionary, "Widths", pdf::cos::CosObject::makeArray(narrow)),
                                                    "BaseFont", dictionary.get("BaseFont"));
        auto wrong = ConformanceChecker::check(withObject(file, face, renamed));
        REQUIRE(wrong.hasValue());
        CHECK(contextOf(wrong.value(), ConformanceTarget::PdfA1b, "fontWidths").startsWith(name + QLatin1Char(' ')));
    }
    // The control: the reference is FOLLOWED, not taken as a subset -- one to a name that does not say subset is asked
    // nothing, as a plain name is (A-146).
    {
        const long long nameObject = dictionary.get("BaseFont").reference().number;
        auto whole = ConformanceChecker::check(withObject(file, nameObject, pdf::cos::CosObject::makeName("RawPageCorpusType1")));
        REQUIRE(whole.hasValue());
        CHECK(violationsOf(whole.value(), ConformanceTarget::PdfA1b, "fontCharSet") == 0);
        CHECK(violationsOf(whole.value(), ConformanceTarget::PdfA2b, "fontCharSet") == 0);
    }

    // Part 1 asks every glyph of the PROGRAM, as its clause says ("the character names defined in the font subset") --
    // stricter than veraPDF 1.30.4's test, which passed M-04's paper's lists of the glyphs SHOWN (guide I-50, the user's
    // choice 2026-12-22). The form made to show `a` alone, the list `/a`: part 1 faults it; parts 2 and 3 too, as veraPDF.
    {
        long long form = -1;
        auto opened = pdf::cos::openWithRepair(file);
        REQUIRE(opened.hasValue());
        for (const long long number : pdf::cos::FullWriter::reachable(opened.value().table)) {
            auto value = opened.value().table.fetch(number);
            if (value && value.value().object.isStream() && value.value().object.get("Subtype").isName()
                && value.value().object.get("Subtype").text() == "Form")
                form = number;
        }
        REQUIRE(form > 0);
        const pdf::cos::CosObject original = objectOf(file, form);
        std::vector<pdf::cos::CosObject::Entry> entries;
        for (const auto& entry : original.entries())
            if (entry.key != "Length" && entry.key != "Filter" && entry.key != "DecodeParms") entries.push_back(entry);
        const std::string showsA = withObject(file, form, pdf::cos::CosObject::makeStream(entries, pdf::cos::CosStreamData{}),
                                              std::string("BT /Ft 24 Tf 1 0 0 1 48 300 Tm (a) Tj ET\n"));
        auto shown = ConformanceChecker::check(showsA);
        REQUIRE(shown.hasValue());
        CHECK(violationsOf(shown.value(), ConformanceTarget::PdfA1b, "fontCharSet") == 1);
        CHECK(violationsOf(shown.value(), ConformanceTarget::PdfA2b, "fontCharSet") == 1);
        // Its copy writes the program's glyphs, which both readings accept, and claims.
        auto copy = copyOf(showsA, ConformanceTarget::PdfA1b);
        REQUIRE(copy.hasValue());
        CHECK(copy.value().report.claimed);
        CHECK(noted(copy.value(), "conformance.changed", QStringLiteral("CharSet ") + name));
    }
}

TEST_CASE("conformance part 1 admits PDF 1.4's annotation types and not Polygon or PolyLine", "[conformancecopy][S8-I-49][A-147]")
{
    for (const char* type : {"Text", "Link", "FreeText", "Line", "Square", "Circle", "Highlight", "Underline", "Squiggly",
                             "StrikeOut", "Stamp", "Ink", "Popup", "Widget", "PrinterMark", "TrapNet"}) {
        INFO(type);
        CHECK(ConformanceChecker::annotationAdmitted(type, ConformanceTarget::PdfA1b));
    }
    for (const char* type : {"Polygon", "PolyLine"}) {
        INFO(type);
        CHECK_FALSE(ConformanceChecker::annotationAdmitted(type, ConformanceTarget::PdfA1b));
        CHECK(ConformanceChecker::annotationAdmitted(type, ConformanceTarget::PdfA2b));   // PDF 1.5's, which part 2 is past
        CHECK(ConformanceChecker::annotationAdmitted(type, ConformanceTarget::PdfA3b));
    }
    // A file with one of each (M-04's annots-every-type): part 1's copy takes both out; part 2's keeps them.
    const std::string every = read("ordinary/annots-every-type.pdf");
    auto one = copyOf(every, ConformanceTarget::PdfA1b);
    REQUIRE(one.hasValue());
    CHECK(noted(one.value(), "conformance.removed", QStringLiteral("annotation Polygon")));
    CHECK(noted(one.value(), "conformance.removed", QStringLiteral("annotation PolyLine")));
    CHECK(rulesLeft(*one.value().report.conformance).count("annotationType") == 0);
    auto two = copyOf(every, ConformanceTarget::PdfA2b);
    REQUIRE(two.hasValue());
    CHECK_FALSE(noted(two.value(), "conformance.removed", QStringLiteral("annotation Poly")));
}

namespace {

// Stage 9 guide I-02: a one-page document whose one annotation is `annotation` (its object number is 4), and whose
// catalog adds `catalogExtra` -- read by the checker alone, so what else it breaks does not matter: only the rule asked.
std::string onePage(const std::string& annotation, const std::string& catalogExtra = {}, const std::vector<std::string>& more = {})
{
    tests::TinyPdf pdf;
    const int catalog = pdf.reserve();
    const int pages = pdf.reserve();
    const int page = pdf.reserve();
    const int annot = pdf.reserve();
    for (const std::string& body : more) pdf.add(body);
    pdf.set(catalog, "<< /Type /Catalog /Pages " + std::to_string(pages) + " 0 R " + catalogExtra + " >>");
    pdf.set(pages, "<< /Type /Pages /Kids [ " + std::to_string(page) + " 0 R ] /Count 1 >>");
    pdf.set(page, "<< /Type /Page /Parent 2 0 R /MediaBox [ 0 0 200 200 ] /Resources << >> /Annots [ " + std::to_string(annot) + " 0 R ] >>");
    pdf.set(annot, annotation);
    return pdf.bytes(catalog);
}

// Each context the checker gives `rule` for `target` in `bytes`.
std::set<std::string> contextsOf(const std::string& bytes, ConformanceTarget target, const char* rule)
{
    std::set<std::string> out;
    auto checked = ConformanceChecker::check(bytes);
    REQUIRE(checked.hasValue());
    for (const core::ConformanceViolation& v : checked.value().of(target)->violations)
        if (v.rule == QLatin1String(rule)) out.insert(v.context.toStdString());
    return out;
}

// The copy's first page's first widget, read back.
pdf::cos::CosObject firstWidget(pdf::cos::XrefTable& table)
{
    const auto fetch = [&table](const pdf::cos::CosObject& value) {
        return value.isReference() ? table.fetch(value.reference().number).value().object : value;
    };
    const pdf::cos::CosObject root = fetch(table.trailer().get("Root"));
    const pdf::cos::CosObject pages = fetch(root.get("Pages"));
    const pdf::cos::CosObject kids = fetch(pages.get("Kids"));
    const pdf::cos::CosObject page = fetch(kids.items()[0]);
    const pdf::cos::CosObject annots = fetch(page.get("Annots"));
    for (const pdf::cos::CosObject& item : annots.items()) {
        const pdf::cos::CosObject annotation = fetch(item);
        if (annotation.get("Subtype").isName() && annotation.get("Subtype").text() == "Widget") return annotation;
    }
    return pdf::cos::CosObject{};
}

} // namespace

TEST_CASE("conformance a form's copy acts nowhere gives each button its states and carries no XFA", "[conformancecopy][S9-I-02][A-123]")
{
    // THE FILES CI FOUND (run 52172984449, Stage 8 guide A-65): every one claimed again, and its own file conforms --
    // veraPDF's verdict on them is the CI step's and this machine's local run, not this case's.
    for (const char* fixture : {"forms/actions.pdf", "forms/scripts-hostile.pdf", "forms/xfa-dynamic.pdf"}) {
        for (const ConformanceTarget target : {ConformanceTarget::PdfA1b, ConformanceTarget::PdfA2b, ConformanceTarget::PdfA3b}) {
            INFO(fixture << " to " << levelName(target));
            auto copy = copyOf(read(fixture), target);
            REQUIRE(copy.hasValue());
            CHECK(copy.value().report.claimed);
            auto again = ConformanceChecker::check(copy.value().bytes);
            REQUIRE(again.hasValue());
            CHECK(again.value().of(target)->conforms());
        }
    }

    // A WIDGET'S ACTION goes whole -- a URI, which a link keeps.
    {
        auto copy = copyOf(read("export/conform/bad-widgetAction.pdf"), ConformanceTarget::PdfA1b);
        REQUIRE(copy.hasValue());
        CHECK(copy.value().report.claimed);
        CHECK(noted(copy.value(), "conformance.removed", QStringLiteral("widgetAction URI")));
        auto opened = pdf::cos::openWithRepair(copy.value().bytes);
        REQUIRE(opened.hasValue());
        const pdf::cos::CosObject widget = firstWidget(opened.value().table);
        REQUIRE(widget.isDictionary());
        CHECK_FALSE(widget.has("A"));
        CHECK(copy.value().bytes.find("/URI (https://example.org/)") != std::string::npos);   // the page's link keeps its own
    }

    // A BUTTON'S ONE STREAM becomes a state of one, `/Off` where no `/AS` names it, and `/AS` chooses it: the same stream.
    {
        const std::string bytes = read("export/conform/bad-buttonAppearance.pdf");
        auto openedBefore = pdf::cos::openWithRepair(bytes);
        REQUIRE(openedBefore.hasValue());
        pdf::cos::XrefTable* before = &openedBefore.value().table;
        const pdf::cos::CosObject source = firstWidget(*before);
        const pdf::cos::CosObject sourceAp = source.get("AP").isReference()
                                                 ? before->fetch(source.get("AP").reference().number).value().object : source.get("AP");
        REQUIRE(sourceAp.get("N").isReference());
        auto sourceStream = before->fetch(sourceAp.get("N").reference().number);
        REQUIRE(sourceStream.hasValue());
        auto drawn = pdf::cos::decodeStream(sourceStream.value().object, before->sourceOf(sourceAp.get("N").reference().number));
        REQUIRE(drawn.hasValue());

        auto copy = copyOf(bytes, ConformanceTarget::PdfA1b);
        REQUIRE(copy.hasValue());
        CHECK(copy.value().report.claimed);
        CHECK(noted(copy.value(), "conformance.changed", QStringLiteral("buttonAppearance Off")));
        auto opened = pdf::cos::openWithRepair(copy.value().bytes);
        REQUIRE(opened.hasValue());
        pdf::cos::XrefTable* table = &opened.value().table;
        const pdf::cos::CosObject widget = firstWidget(*table);
        REQUIRE(widget.isDictionary());
        CHECK(widget.get("AS").isName());
        CHECK(widget.get("AS").text() == "Off");
        const pdf::cos::CosObject ap = widget.get("AP").isReference() ? table->fetch(widget.get("AP").reference().number).value().object : widget.get("AP");
        const pdf::cos::CosObject states = ap.get("N").isReference() ? table->fetch(ap.get("N").reference().number).value().object : ap.get("N");
        REQUIRE(states.type() == pdf::cos::CosType::Dictionary);
        REQUIRE(states.entries().size() == 1);
        REQUIRE(states.get("Off").isReference());
        auto stream = table->fetch(states.get("Off").reference().number);
        REQUIRE(stream.hasValue());
        REQUIRE(stream.value().object.isStream());
        auto copied = pdf::cos::decodeStream(stream.value().object, table->sourceOf(states.get("Off").reference().number));
        REQUIRE(copied.hasValue());
        CHECK(copied.value() == drawn.value());
    }

    // THE CHECKER'S READINGS, each on a document built here. A button's type read up its `/Parent`; a state set passes.
    const std::string form = "/T (b) /Rect [ 10 10 60 30 ] /F 4";
    const std::vector<std::string> appearance{"<< /Type /XObject /Subtype /Form /BBox [ 0 0 50 20 ] /Length 0 >>\nstream\n\nendstream"};
    const std::vector<std::string> parent{appearance[0], "<< /FT /Btn /Ff 65536 /T (group) >>"};
    CHECK(contextsOf(onePage("<< /Type /Annot /Subtype /Widget /FT /Btn " + form + " /AP << /N 5 0 R >> >>", {}, appearance),
                     ConformanceTarget::PdfA1b, "buttonAppearance").size() == 1);
    CHECK(contextsOf(onePage("<< /Type /Annot /Subtype /Widget /Parent 6 0 R " + form + " /AP << /N 5 0 R >> >>", {}, parent),
                     ConformanceTarget::PdfA2b, "buttonAppearance").size() == 1);
    CHECK(contextsOf(onePage("<< /Type /Annot /Subtype /Widget /FT /Btn " + form + " /AS /Off /AP << /N << /Off 5 0 R >> >> >>", {}, appearance),
                     ConformanceTarget::PdfA1b, "buttonAppearance").empty());   // the control: a set of states
    CHECK(contextsOf(onePage("<< /Type /Annot /Subtype /Widget /FT /Tx " + form + " /AP << /N 5 0 R >> >>", {}, appearance),
                     ConformanceTarget::PdfA1b, "buttonAppearance").empty());   // ... and a text field's one stream
    // A widget's `/A`, of a type a link may have; a link's is not this rule.
    CHECK(contextsOf(onePage("<< /Type /Annot /Subtype /Widget /FT /Tx " + form + " /A << /S /GoTo /D [ 3 0 R /Fit ] >> >>"),
                     ConformanceTarget::PdfA3b, "widgetAction").size() == 1);
    CHECK(contextsOf(onePage("<< /Type /Annot /Subtype /Link /Rect [ 10 10 60 30 ] /F 4 /A << /S /GoTo /D [ 3 0 R /Fit ] >> >>"),
                     ConformanceTarget::PdfA1b, "widgetAction").empty());
    // XFA and `/NeedsRendering`, each alone, in parts 2 and 3 -- and not part 1's.
    const std::string link = "<< /Type /Annot /Subtype /Link /Rect [ 10 10 60 30 ] /F 4 >>";
    const std::string xfa = onePage(link, "/AcroForm << /Fields [ ] /XFA 5 0 R >>", {"<< /Length 0 >>\nstream\n\nendstream"});
    const std::string needs = onePage(link, "/NeedsRendering true");
    CHECK(contextsOf(xfa, ConformanceTarget::PdfA2b, "xfa") == std::set<std::string>{"XFA"});
    CHECK(contextsOf(needs, ConformanceTarget::PdfA3b, "xfa") == std::set<std::string>{"NeedsRendering"});
    CHECK(contextsOf(xfa, ConformanceTarget::PdfA1b, "xfa").empty());
    CHECK(contextsOf(needs, ConformanceTarget::PdfA1b, "xfa").empty());
    // ... and the repair takes `/NeedsRendering` out where the check asks: the corpus's dynamic form, at 2b.
    {
        auto copy = copyOf(read("forms/xfa-dynamic.pdf"), ConformanceTarget::PdfA2b);
        REQUIRE(copy.hasValue());
        CHECK(noted(copy.value(), "conformance.removed", QStringLiteral("xfa")));
        CHECK(noted(copy.value(), "conformance.removed", QStringLiteral("needsRendering")));
    }

    // ACTIONS AS VERAPDF READS THEM (measured 2026-12-28 on probes of good-a1b.pdf): Rendition, SetOCGState, Trans and
    // GoTo3DView refused in part 1 too, an undefined type and one with no `/S` in every part; GoToE admitted in every part.
    const auto linkWith = [](const std::string& action) {
        return onePage("<< /Type /Annot /Subtype /Link /Rect [ 10 10 60 30 ] /F 4 /A << " + action + " >> >>");
    };
    for (const char* refused : {"/S /Rendition /OP 0", "/S /SetOCGState /State [ ]", "/S /Trans", "/S /GoTo3DView /V /F",
                                "/S /RichMediaExecute", "/URI (https://example.org/)"}) {
        INFO(refused);
        for (const ConformanceTarget target : {ConformanceTarget::PdfA1b, ConformanceTarget::PdfA2b, ConformanceTarget::PdfA3b})
            CHECK(contextsOf(linkWith(refused), target, "forbiddenAction").size() == 1);
    }
    for (const char* admitted : {"/S /GoToE /D [ 0 /Fit ]", "/S /URI /URI (https://example.org/)", "/S /Named /N /NextPage"}) {
        INFO(admitted);
        for (const ConformanceTarget target : {ConformanceTarget::PdfA1b, ConformanceTarget::PdfA2b, ConformanceTarget::PdfA3b})
            CHECK(contextsOf(linkWith(admitted), target, "forbiddenAction").empty());
    }
}
