// tst_conformance -- Stage 8 T10 (`Stage8-SaveExport-Plan.md` §6, D8-18): checking conformance. Guide cases A-61, A-62
// and A-63's local half (`Stage8-SaveExport-Testing-Guide.md` §5.12).
//
// THE ORACLE FOR "IT FIRES" IS THE BAD SET'S LABELS, written by `corpus/make-export.py` from what each fault IS (the
// object it put the fault in, the page that object is on), never read back from the checker. `corpus/exportcheck.py`
// holds each label's byte pattern to the file and its good twin, so a label that named a fault its file does not carry
// fails there. The oracle for "it is RIGHT" is veraPDF, in CI (A-63): this suite writes our verdict on every corpus file
// at 1b, 2b and 3b for `tests/gates/check-agreement.py` to set beside veraPDF's.
//
// WHAT IT DOES NOT COVER (convention 19): PDF/X against any judge but our own rules (P-5); a real-world file, which only
// the corpus's generated ones stand in for; the rows of `ConformanceRules.def`'s UNCHECKED list, which by definition
// nothing here reads.

#include <catch2/catch_test_macros.hpp>

#include "SaveSession.h"
#include "TinyPdf.h"
#include "core/doc/Conformance.h"
#include "pdf/ops/ConformanceChecker.h"

#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>

#include <algorithm>
#include <filesystem>
#include <map>
#include <set>
#include <string>
#include <vector>

using namespace rawpage;
using core::ConformanceTarget;
using pdf::ops::ConformanceChecker;

namespace {

std::string bytesOf(const QByteArray& bytes) { return std::string(bytes.constData(), static_cast<std::size_t>(bytes.size())); }

std::string read(const std::string& relative) { return bytesOf(tests::readAllBytes(tests::corpusFile(relative))); }

QJsonObject label(const std::string& fixture)
{
    std::string name = fixture.substr(std::string("export/").size());
    std::replace(name.begin(), name.end(), '/', '-');
    name = "labels/export-" + name.substr(0, name.size() - 4) + ".json";
    return QJsonDocument::fromJson(tests::readAllBytes(tests::corpusFile(name))).object();
}

std::optional<ConformanceTarget> targetOf(const QString& title)
{
    for (const ConformanceTarget target : core::kConformanceTargets) {
        if (title.toStdString() == core::conformanceTargetTitle(target)) return target;
    }
    return std::nullopt;
}

std::set<std::string> rulesIn(const core::ConformanceReport& report)
{
    std::set<std::string> out;
    for (const core::ConformanceViolation& violation : report.violations) out.insert(violation.rule.toStdString());
    for (const auto& [rule, n] : report.omitted) out.insert(rule.toStdString());
    return out;
}

std::string listed(const core::ConformanceReport& report)
{
    std::string out;
    for (const core::ConformanceViolation& v : report.violations)
        out += "  " + v.rule.toStdString() + " object " + std::to_string(v.object) + " page " + std::to_string(v.page) + " ("
               + v.context.toStdString() + ")\n";
    return out;
}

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

core::ConformanceReports checked(const std::string& bytes)
{
    auto result = ConformanceChecker::check(bytes);
    INFO((result ? std::string() : QString(result.error().messageKey).toStdString()));
    REQUIRE(result);
    return std::move(result).value();
}

std::string stream(const std::string& dictionary, const std::string& data)
{
    return "<< " + dictionary + " /Length " + std::to_string(data.size()) + " >>\nstream\n" + data + "\nendstream";
}

} // namespace

// ==========================================================================================
// A-61 -- every rule seen to fire, alone
// ==========================================================================================

TEST_CASE("conformance every rule of the table fires on its own bad file on its labelled object and page and no other rule does",
          "[conformance][A-61]")
{
    namespace fs = std::filesystem;
    std::set<std::string> ids;
    std::vector<std::string> failures;
    for (const pdf::ops::ConformanceRuleRow& row : ConformanceChecker::rules()) {
        const std::string id(row.id);
        ids.insert(id);
        const std::string fixture = "export/conform/bad-" + id + ".pdf";
        if (!fs::exists(fs::path(RAWPAGE_CORPUS_DIR) / fixture)) {
            failures.push_back(id + ": no bad file " + fixture);
            continue;
        }
        const QJsonObject wanted = label(fixture);
        if (wanted.value(QLatin1String("rule")).toString().toStdString() != id) {
            failures.push_back(id + ": its label names another rule");
            continue;
        }
        const std::optional<ConformanceTarget> target = targetOf(wanted.value(QLatin1String("target")).toString());
        if (!target || (row.targets & core::conformanceTargetBit(*target)) == 0) {
            failures.push_back(id + ": its label's target is not one the rule applies to");
            continue;
        }
        const core::ConformanceReports reports = checked(read(fixture));
        const core::ConformanceReport& report = *reports.of(*target);
        const std::set<std::string> rules = rulesIn(report);
        if (rules != std::set<std::string>{id}) failures.push_back(id + " at " + std::string(core::conformanceTargetName(*target)) + ":\n" + listed(report));
        const long long object = wanted.value(QLatin1String("object")).toInteger();
        const int page = wanted.value(QLatin1String("page")).toInt();
        const bool placed = std::any_of(report.violations.begin(), report.violations.end(), [&](const core::ConformanceViolation& v) {
            return v.rule.toStdString() == id && v.object == object && v.page == page;
        });
        if (!placed) failures.push_back(id + ": not on object " + std::to_string(object) + " page " + std::to_string(page) + ":\n" + listed(report));
        for (const core::ConformanceViolation& v : report.violations) {
            if (v.key.toStdString() != "conformance.rule." + id || v.clause.isEmpty()) failures.push_back(id + ": key or clause wrong");
        }
    }
    for (const std::string& f : failures) UNSCOPED_INFO(f);
    CHECK(failures.empty());

    // ...and no bad file is left that names no row: the walk goes both ways.
    std::set<std::string> files;
    for (const auto& entry : fs::directory_iterator(fs::path(RAWPAGE_CORPUS_DIR) / "export" / "conform")) {
        const std::string name = entry.path().filename().string();
        if (name.rfind("bad-", 0) == 0) files.insert(name.substr(4, name.size() - 8));
    }
    CHECK(files == ids);
    CHECK(ids.size() == ConformanceChecker::rules().size());
}

TEST_CASE("conformance the table is whole: ids distinct, keys conformance.rule. and a clause for every target a rule names",
          "[conformance][A-61]")
{
    std::set<std::string> ids;
    for (const auto* list : {&ConformanceChecker::rules(), &ConformanceChecker::unchecked()}) {
        const bool rule = list == &ConformanceChecker::rules();
        for (const pdf::ops::ConformanceRuleRow& row : *list) {
            INFO(std::string(row.id));
            CHECK(ids.insert(std::string(row.id)).second);
            CHECK(std::string(row.key) == std::string(rule ? "conformance.rule." : "conformance.unchecked.") + std::string(row.id));
            CHECK(row.targets != 0);
            CHECK((row.targets & ~core::kEveryConformanceTarget) == 0);
            if (row.targets & core::conformanceTargetBit(ConformanceTarget::PdfA1b)) CHECK_FALSE(row.clauseA1.empty());
            if (row.targets & (core::conformanceTargetBit(ConformanceTarget::PdfA2b) | core::conformanceTargetBit(ConformanceTarget::PdfA3b)))
                CHECK_FALSE(row.clauseA23.empty());
        }
    }
    const auto& fonts = ConformanceChecker::row(pdf::ops::ConformanceRule::FontNotEmbedded);
    CHECK(ConformanceChecker::clause(fonts, ConformanceTarget::PdfA1b) == QStringLiteral("ISO 19005-1 6.3.4"));
    CHECK(ConformanceChecker::clause(fonts, ConformanceTarget::PdfA2b) == QStringLiteral("ISO 19005-2 6.2.11.4.1"));
    CHECK(ConformanceChecker::clause(fonts, ConformanceTarget::PdfA3b) == QStringLiteral("ISO 19005-3 6.2.11.4.1"));
    CHECK(ConformanceChecker::clause(fonts, ConformanceTarget::PdfX4) == QStringLiteral("ISO 15930-7"));
}

// ==========================================================================================
// A-62 -- the good files are good, and what is not checked is said
// ==========================================================================================

TEST_CASE("conformance each good file has no violation at its own target and claims it, and every report lists what is not checked",
          "[conformance][A-62]")
{
    const std::pair<const char*, ConformanceTarget> goods[] = {
        {"export/conform/good-a1b.pdf", ConformanceTarget::PdfA1b}, {"export/conform/good-a2b.pdf", ConformanceTarget::PdfA2b},
        {"export/conform/good-a3b.pdf", ConformanceTarget::PdfA3b}, {"export/conform/good-x1a.pdf", ConformanceTarget::PdfX1a},
        {"export/conform/good-x4.pdf", ConformanceTarget::PdfX4}};
    for (const auto& [file, target] : goods) {
        INFO(file);
        const core::ConformanceReports reports = checked(read(file));
        REQUIRE(reports.reports.size() == 5);
        const core::ConformanceReport& report = *reports.of(target);
        INFO(listed(report));
        CHECK(report.conforms());
        CHECK(report.claimed);
        CHECK_FALSE(report.repaired);
        // Every OTHER target refuses it -- at least its identification, which names another part or standard.
        for (const core::ConformanceReport& other : reports.reports) {
            if (other.target == target) continue;
            CHECK_FALSE(other.conforms());
            CHECK_FALSE(other.claimed);
        }
        // What is not checked is the table's UNCHECKED rows for the target, each with its clause -- never empty.
        std::set<std::string> expected;
        for (const auto& row : ConformanceChecker::unchecked()) {
            if (row.targets & core::conformanceTargetBit(target)) expected.insert(std::string(row.id));
        }
        std::set<std::string> said;
        for (const core::ConformanceUnchecked& u : report.notChecked) {
            said.insert(u.id.toStdString());
            CHECK_FALSE(u.clause.isEmpty());
            CHECK(u.key.startsWith(QStringLiteral("conformance.unchecked.")));
        }
        CHECK_FALSE(said.empty());
        CHECK(said == expected);
    }
}

TEST_CASE("conformance a file claiming part 1 checked as part 2 breaks only its identification and what part 1 admits part 2 does too",
          "[conformance][A-62]")
{
    const core::ConformanceReports reports = checked(read("export/conform/good-a1b.pdf"));
    for (const ConformanceTarget target : {ConformanceTarget::PdfA2b, ConformanceTarget::PdfA3b}) {
        const core::ConformanceReport& report = *reports.of(target);
        INFO(listed(report));
        CHECK(rulesIn(report) == std::set<std::string>{"identification"});
    }
    // ...and part 2's file checked as part 1: what part 1 forbids, each named -- its object streams, its blend mode, its
    // constant alpha, its page group -- and its identification.
    const core::ConformanceReports partTwo = checked(read("export/conform/good-a2b.pdf"));
    const core::ConformanceReport& one = *partTwo.of(ConformanceTarget::PdfA1b);
    INFO(listed(one));
    CHECK(rulesIn(one) == std::set<std::string>{"identification", "objectStreams", "blendMode", "constantAlpha", "transparencyGroup"});
}

// ==========================================================================================
// What the walk now says -- and the half that must NOT fire (convention 22)
// ==========================================================================================

TEST_CASE("conformance a font shown only invisibly is not a font that must be embedded and one drawn once is",
          "[conformance][A-61]")
{
    const auto document = [](const std::string& mode) {
        tests::TinyPdf pdf;
        const int catalog = pdf.reserve();
        const int pages = pdf.reserve();
        const int page = pdf.reserve();
        const int font = pdf.add("<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica /Encoding /WinAnsiEncoding >>");
        const int content = pdf.add(stream("", "BT " + mode + " /F1 12 Tf 72 700 Td (Hidden words) Tj ET"));
        pdf.set(catalog, "<< /Type /Catalog /Pages " + std::to_string(pages) + " 0 R >>");
        pdf.set(pages, "<< /Type /Pages /Kids [ " + std::to_string(page) + " 0 R ] /Count 1 >>");
        pdf.set(page, "<< /Type /Page /Parent " + std::to_string(pages) + " 0 R /MediaBox [ 0 0 612 792 ] /Resources << /Font << /F1 "
                          + std::to_string(font) + " 0 R >> >> /Contents " + std::to_string(content) + " 0 R >>");
        return std::make_pair(pdf.bytes(catalog), font);
    };
    const auto [invisible, font] = document("3 Tr");
    const core::ConformanceReports hidden = checked(invisible);
    CHECK(hidden.of(ConformanceTarget::PdfA1b)->count(QStringLiteral("fontNotEmbedded")) == 0);
    (void)font;
    const auto [drawn, again] = document("0 Tr");
    const core::ConformanceReports shown = checked(drawn);
    const core::ConformanceReport& report = *shown.of(ConformanceTarget::PdfA1b);
    CHECK(report.count(QStringLiteral("fontNotEmbedded")) == 1);
    CHECK(std::any_of(report.violations.begin(), report.violations.end(), [&](const core::ConformanceViolation& v) {
        return v.rule == QStringLiteral("fontNotEmbedded") && v.object == again && v.page == 0 && v.context == QStringLiteral("Helvetica");
    }));
}

TEST_CASE("conformance a violation's page is the first page whose own dictionary reaches its object, not one that only points at it",
          "[conformance][A-61]")
{
    // Three pages. A font the file does not embed, shown on page 3 alone; an image asking to be interpolated, drawn on
    // pages 2 and 3; and on page 1 a link whose destination is page 3 -- a POINTER to page 3, through which page 1 must
    // not reach page 3's font (plant P4 stayed green until this case: every rule's file is one page).
    tests::TinyPdf pdf;
    const int catalog = pdf.reserve();
    const int pages = pdf.reserve();
    const int one = pdf.reserve();
    const int two = pdf.reserve();
    const int three = pdf.reserve();
    const int font = pdf.add("<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica /Encoding /WinAnsiEncoding >>");
    const int image = pdf.add(stream("/Type /XObject /Subtype /Image /Width 1 /Height 1 /ColorSpace /DeviceGray /BitsPerComponent 8 /Interpolate true",
                                     std::string(1, '\x80')));
    const int link = pdf.add("<< /Type /Annot /Subtype /Link /Rect [ 10 10 50 50 ] /F 4 /Dest [ " + std::to_string(three) + " 0 R /Fit ] >>");
    const int plain = pdf.add(stream("", "0 g 10 10 5 5 re f"));
    const int drawn = pdf.add(stream("", "q 20 0 0 20 100 100 cm /Im0 Do Q"));
    const int shown = pdf.add(stream("", "q 20 0 0 20 100 100 cm /Im0 Do Q BT /F1 12 Tf 72 700 Td (Three) Tj ET"));
    const std::string parent = " /Parent " + std::to_string(pages) + " 0 R /MediaBox [ 0 0 612 792 ]";
    const std::string images = " /XObject << /Im0 " + std::to_string(image) + " 0 R >>";
    pdf.set(catalog, "<< /Type /Catalog /Pages " + std::to_string(pages) + " 0 R >>");
    pdf.set(pages, "<< /Type /Pages /Kids [ " + std::to_string(one) + " 0 R " + std::to_string(two) + " 0 R " + std::to_string(three)
                       + " 0 R ] /Count 3 >>");
    pdf.set(one, "<< /Type /Page" + parent + " /Annots [ " + std::to_string(link) + " 0 R ] /Contents " + std::to_string(plain) + " 0 R >>");
    pdf.set(two, "<< /Type /Page" + parent + " /Resources <<" + images + " >> /Contents " + std::to_string(drawn) + " 0 R >>");
    pdf.set(three, "<< /Type /Page" + parent + " /Resources <<" + images + " /Font << /F1 " + std::to_string(font) + " 0 R >> >> /Contents "
                       + std::to_string(shown) + " 0 R >>");
    const core::ConformanceReports reports = checked(pdf.bytes(catalog));
    const core::ConformanceReport& report = *reports.of(ConformanceTarget::PdfA2b);
    INFO(listed(report));
    const auto pageOf = [&](const char* rule, long long object) {
        for (const core::ConformanceViolation& v : report.violations)
            if (v.rule == QLatin1String(rule) && v.object == object) return v.page;
        return -9;
    };
    CHECK(pageOf("fontNotEmbedded", font) == 2);
    CHECK(pageOf("imageInterpolate", image) == 1);
}

TEST_CASE("conformance an operator nobody defines is found inside BX and EX too where the parser's notes leave it out",
          "[conformance][A-61]")
{
    tests::TinyPdf pdf;
    const int catalog = pdf.reserve();
    const int pages = pdf.reserve();
    const int page = pdf.reserve();
    const int content = pdf.add(stream("", "BX rawpageinside EX 0 g 72 72 10 10 re f"));
    pdf.set(catalog, "<< /Type /Catalog /Pages " + std::to_string(pages) + " 0 R >>");
    pdf.set(pages, "<< /Type /Pages /Kids [ " + std::to_string(page) + " 0 R ] /Count 1 >>");
    pdf.set(page, "<< /Type /Page /Parent " + std::to_string(pages) + " 0 R /MediaBox [ 0 0 612 792 ] /Contents "
                      + std::to_string(content) + " 0 R >>");
    const core::ConformanceReports reports = checked(pdf.bytes(catalog));
    const core::ConformanceReport& report = *reports.of(ConformanceTarget::PdfA2b);
    CHECK(std::any_of(report.violations.begin(), report.violations.end(), [&](const core::ConformanceViolation& v) {
        return v.rule == QStringLiteral("unknownOperator") && v.object == page && v.context == QStringLiteral("rawpageinside");
    }));
}

TEST_CASE("conformance a violation of an image carries the box it is first drawn in and one of an annotation its rectangle",
          "[conformance][A-64]")
{
    const core::ConformanceReports images = checked(read("export/conform/bad-imageInterpolate.pdf"));
    const core::ConformanceReport& image = *images.of(ConformanceTarget::PdfA1b);
    REQUIRE(image.violations.size() == 1);
    REQUIRE(image.violations.front().box.has_value());
    // `DRAW_JPEG`: `q 160 0 0 120 48 420 cm /Im0 Do Q` (corpus/make-export.py).
    CHECK(*image.violations.front().box == core::PdfRect{{48, 420}, {160, 120}});
    const core::ConformanceReports annotations = checked(read("export/conform/bad-annotationFlags.pdf"));
    const core::ConformanceReport& annotation = *annotations.of(ConformanceTarget::PdfA1b);
    REQUIRE(annotation.violations.size() == 1);
    REQUIRE(annotation.violations.front().box.has_value());
    CHECK(*annotation.violations.front().box == core::PdfRect{{400, 560}, {80, 40}});
    // A fault of the file has no place on any page.
    const core::ConformanceReports headers = checked(read("export/conform/bad-fileHeader.pdf"));
    const core::ConformanceReport& header = *headers.of(ConformanceTarget::PdfA1b);
    REQUIRE(header.violations.size() == 1);
    CHECK(header.violations.front().page == -1);
    CHECK(header.violations.front().object == -1);
    CHECK_FALSE(header.violations.front().box.has_value());
}

TEST_CASE("conformance refuses what it cannot read: an encrypted file and bytes that are no PDF",
          "[conformance][A-62]")
{
    const auto encrypted = ConformanceChecker::check(read("encrypted/rc4-40.pdf"));
    REQUIRE_FALSE(encrypted);
    CHECK(QString(encrypted.error().messageKey).toStdString() == "error.pdf.encrypted");
    const auto nothing = ConformanceChecker::check(std::string("this is not a PDF at all"));
    REQUIRE_FALSE(nothing);
    CHECK(QString(nothing.error().messageKey).toStdString() == "error.conformance.unreadable");
}

TEST_CASE("conformance a report lists at most its cap per rule and counts the rest as omitted", "[conformance][A-61]")
{
    // 250 pages, each painting in DeviceRGB with no output intent: one violation a page, of one rule.
    tests::TinyPdf pdf;
    const int catalog = pdf.reserve();
    const int pages = pdf.reserve();
    const int content = pdf.add(stream("", "0.5 0.5 0.5 rg 10 10 20 20 re f"));
    std::string kids;
    for (int i = 0; i < 250; ++i) {
        const int page = pdf.add("<< /Type /Page /Parent " + std::to_string(pages) + " 0 R /MediaBox [ 0 0 100 100 ] /Contents "
                                 + std::to_string(content) + " 0 R >>");
        kids += std::to_string(page) + " 0 R ";
    }
    pdf.set(catalog, "<< /Type /Catalog /Pages " + std::to_string(pages) + " 0 R >>");
    pdf.set(pages, "<< /Type /Pages /Kids [ " + kids + "] /Count 250 >>");
    const core::ConformanceReports reports = checked(pdf.bytes(catalog));
    const core::ConformanceReport& report = *reports.of(ConformanceTarget::PdfA2b);
    CHECK(report.count(QStringLiteral("deviceColourNoIntent")) == 250);
    CHECK(report.omitted.at(QStringLiteral("deviceColourNoIntent")) == 50);
    CHECK_FALSE(report.conforms());
}

// ==========================================================================================
// A-63's local half -- our verdict on every corpus file, for CI to set beside veraPDF's
// ==========================================================================================

TEST_CASE("conformance every corpus file is checked at every target and our verdicts at 1b 2b and 3b are written for veraPDF",
          "[conformance][A-63]")
{
    QString lines;
    int files = 0;
    int refused = 0;
    std::map<std::string, int> passes;
    std::vector<std::string> failures;
    std::set<std::string> refusedOthers;
    for (const std::string& relative : everyCorpusPdf()) {
        auto result = ConformanceChecker::check(read(relative));
        if (!result) {
            ++refused;
            const QString key(result.error().messageKey);
            // Encrypted files are refused by name; every other refusal is a file the reader cannot open at all.
            if (relative.rfind("encrypted/", 0) == 0 && key != QStringLiteral("error.pdf.encrypted"))
                failures.push_back(relative + ": refused by " + key.toStdString());
            if (relative.rfind("encrypted/", 0) != 0) refusedOthers.insert(relative + " " + key.toStdString());
            for (const char* level : {"1b", "2b", "3b"})
                lines += QStringLiteral("%1\t%2\trefused\t%3\n").arg(QString::fromStdString(relative), QLatin1String(level), key);
            continue;
        }
        ++files;
        for (const ConformanceTarget target : {ConformanceTarget::PdfA1b, ConformanceTarget::PdfA2b, ConformanceTarget::PdfA3b}) {
            const core::ConformanceReport& report = *result.value().of(target);
            QStringList rules;
            for (const std::string& rule : rulesIn(report)) rules << QString::fromStdString(rule);
            const QString level = QString::fromLatin1(core::conformanceTargetName(target).data() + 1, 2);
            lines += QStringLiteral("%1\t%2\t%3\t%4\n").arg(QString::fromStdString(relative), level,
                                                           report.conforms() ? QStringLiteral("pass") : QStringLiteral("fail"),
                                                           rules.join(QLatin1Char(',')));
            if (report.conforms()) ++passes[relative + " " + level.toStdString()];
        }
    }
    // What passes is exactly the three good PDF/A files, each at its own part.
    CHECK(passes == std::map<std::string, int>{{"export/conform/good-a1b.pdf 1b", 1}, {"export/conform/good-a2b.pdf 2b", 1},
                                               {"export/conform/good-a3b.pdf 3b", 1}});
    for (const std::string& f : failures) UNSCOPED_INFO(f);
    CHECK(failures.empty());
    // The refusals that are not encryption: files with no page tree a walk can follow, damaged on purpose -- each listed,
    // so a new refusal is a red case, not a smaller count.
    for (const std::string& r : refusedOthers) UNSCOPED_INFO("refused: " << r);
    CHECK(refusedOthers.size() + 7 == static_cast<std::size_t>(refused));   // the seven encrypted files; six until S9 T3's form.pdf, five until S8 T12's no-copy.pdf
    for (const std::string& r : refusedOthers) CHECK((r.rfind("malformed/", 0) == 0 || r.rfind("assembly/merge-not-a-pdf.pdf", 0) == 0));
    CHECK(files + refused == static_cast<int>(everyCorpusPdf().size()));
    UNSCOPED_INFO("checked " << files << " corpus files, " << refused << " refused");

    const QString dir = QStringLiteral(RAWPAGE_WRITTEN_DIR);
    QDir().mkpath(dir);
    QFile out(QDir(dir).filePath(QStringLiteral("conformance-verdicts.tsv")));
    REQUIRE(out.open(QIODevice::WriteOnly | QIODevice::Truncate));
    const QByteArray utf8 = lines.toUtf8();
    REQUIRE(out.write(utf8) == utf8.size());
}
