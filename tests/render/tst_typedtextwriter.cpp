// tests/render/tst_typedtextwriter -- Stage 8c guide A-18 (`Stage8c-Scripts-Testing-Guide.md` §5.5, D8c-1): every
// writer of typed text produces, after T5 put them all through `pdf/ops/TypedTextWriter`, the bytes it produced before.
//
// THE RECORD is `tests/render/typed-text-a18.txt`, one line per fixture -- its name, its length and its SHA-256 -- taken
// from the code BEFORE T5's change (`RAWPAGE_A18_RECORD=<file>` writes it instead of comparing). Each fixture is what one
// writer emits over its input, in Latin and in each of the predefined CJK faces, so a run switching between faces is
// in every writer's record:
//   * every appearance case the golden suite draws (`tests/golden/AppearanceCases`), and each typed one -- a text box,
//     a callout, a typewriter, the dynamic stamps, a redaction's overlay -- again with CJK in its text: the whole page
//     `appearancePdf` writes, its shared font objects included. From T6 these CJK fixtures hold Stage 6's predefined
//     collections only because this case lends NO faces (`core::setTypedTextFaces`, D8c-4); with faces lent, as the
//     product lends them, CJK is embedded -- A-20's and A-22's (`tst_typedcomments.cpp`);
//   * a header, a footer and Bates over a page, and a text watermark: `DecorationOps`' form, its dictionary and every
//     object it shares;
//   * `assembly/odd-count-5.pdf` imposed 2-up with sheet labels, in English and in Chinese: the whole document;
//   * `export/comments-many.pdf`'s comments summarized in each of the four layouts, and a hand-made report sheet with
//     texts in three colours and four faces: the whole document `ReportBuilder` writes;
//   * a table of contents with Latin and CJK titles: the page graph `ObjectGraphCopier::tableOfContents` writes.
// `RAWPAGE_A18_DUMP=<folder>` keeps each fixture's bytes there, to diff a red one.
//
// WHAT IT DOES NOT COVER (convention 19): the comparison report is reached as a report SHEET, not through
// `planComparisonReport` -- its texts, boxes and annotations go through the same `ReportBuilder` path the hand-made sheet
// and the summary take, and T5 changes nothing upstream of `ReportBuilder`. A record equal says the bytes did not move;
// it says nothing of whether they were right, which is every earlier stage's cases' to say.

#include <catch2/catch_test_macros.hpp>

#include "../golden/AppearanceCases.h"
#include "TextOracle.h"
#include "core/backend.h"
#include "core/doc/Assembly.h"
#include "core/doc/CommentSummary.h"
#include "core/doc/Document.h"
#include "core/doc/HeaderFooter.h"
#include "core/doc/Imposition.h"
#include "core/doc/Page.h"
#include "core/doc/PageTree.h"
#include "core/doc/Report.h"
#include "core/doc/Stamps.h"
#include "core/doc/TableOfContents.h"
#include "core/doc/Watermark.h"
#include "pdf/DocumentBackendImpl.h"
#include "pdf/cos/IncrementalWriter.h"
#include "pdf/ops/AppearanceStreamBuilder.h"
#include "pdf/ops/DecorationOps.h"
#include "pdf/ops/ObjectGraphCopier.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QRegularExpression>
#include <QTextStream>

#include <map>
#include <string>
#include <vector>

using namespace rawpage;
using rawpage::test_oracle::corpusPath;

namespace {

const QString kRecord = QStringLiteral(RAWPAGE_SOURCE_DIR "/tests/render/typed-text-a18.txt");

// Every CJK face's characters and Latin, so a line switches face three times.
const QString kCjk = QStringLiteral(" \u4E2D\u6587 \u304B\u306A \uD55C\uAD6D");

class Taken {
public:
    void add(const std::string& name, const std::string& bytes)
    {
        REQUIRE_FALSE(bytes.empty());
        REQUIRE(taken_.find(name) == taken_.end());
        taken_[name] = bytes;
    }
    const std::map<std::string, std::string>& all() const { return taken_; }

private:
    std::map<std::string, std::string> taken_;
};

// A whole document's bytes with its trailer's `/ID` blanked: it is made new for every document written (two runs over the
// same input differ there and nowhere else), and it is not text.
std::string withoutId(const QByteArray& bytes)
{
    QString text = QString::fromLatin1(bytes);
    static const QRegularExpression id(QStringLiteral("/ID ?\\[<[0-9A-Fa-f]*> ?<[0-9A-Fa-f]*>\\]"));
    REQUIRE(text.count(id) >= 1);
    text.replace(id, QStringLiteral("/ID [<> <>]"));
    return text.toLatin1().toStdString();
}

std::string collected(const pdf::ops::CollectedAppearanceObjects& objects)
{
    std::string out;
    for (const auto& entry : objects.entries()) {
        out += entry.key + ' ' + std::to_string(entry.at.number) + '\n' + pdf::cos::serializeObject(entry.object) + '\n';
        if (entry.data) out += *entry.data + '\n';
    }
    return out;
}

// THE APPEARANCES: each golden case, and each typed one again with CJK in it.
void appearances(Taken& taken)
{
    for (const golden::AppearanceCase& item : golden::appearanceCases()) {
        taken.add("appearance/" + item.name.toStdString(),
                  golden::appearancePdf(item.annotations, item.rotate, true, item.overlay));
        bool typed = false;
        std::vector<core::Annotation> cjk = item.annotations;
        for (core::Annotation& a : cjk) {
            if (a.subtype == core::AnnotationSubtype::FreeText) {
                a.contents += kCjk;
                typed = true;
            } else if (a.subtype == core::AnnotationSubtype::Stamp && core::stampKind(a) == core::StampKind::Dynamic) {
                a.contents += QStringLiteral("\n\u5F20\u4E09 \u304B\u306A");
                typed = true;
            } else if (a.subtype == core::AnnotationSubtype::Redact && !a.overlayText.isEmpty()) {
                a.overlayText += kCjk;
                typed = true;
            }
        }
        if (typed)
            taken.add("appearance/" + item.name.toStdString() + "+cjk", golden::appearancePdf(cjk, item.rotate, true, item.overlay));
    }
}

// THE DECORATIONS: a header, footer and Bates; a text watermark.
void decorations(Taken& taken)
{
    const core::Page page(0, core::PdfRect{core::PdfPoint{0, 0}, core::PdfSize{612, 792}});
    core::HeaderFooterSpec spec;
    spec.areas[static_cast<int>(core::HeaderFooterArea::HeaderLeft)] = QStringLiteral("Draft <<page>> of <<pages>>");
    spec.areas[static_cast<int>(core::HeaderFooterArea::HeaderRight)] = QStringLiteral("Report") + kCjk;
    spec.areas[static_cast<int>(core::HeaderFooterArea::FooterCentre)] = QStringLiteral("\u7B2C<<page>>\u9875");
    spec.underline = true;
    spec.colour = {0.2, 0.3, 0.8};
    core::FieldValues values;
    values.fileName = QStringLiteral("source.pdf");
    const core::FieldPage field{0, 5, QStringLiteral("1"), std::nullopt};
    for (const core::DecorationKind kind : {core::DecorationKind::HeaderFooter, core::DecorationKind::Bates}) {
        core::HeaderFooterSpec used = spec;
        if (kind == core::DecorationKind::Bates) {
            used.areas = {};
            used.areas[static_cast<int>(core::HeaderFooterArea::FooterRight)] = QStringLiteral("<<bates>>");
            used.bates.prefix = QStringLiteral("ACME-");
        }
        core::FieldPage at = field;
        if (kind == core::DecorationKind::Bates) at.bates = 42;
        auto laid = core::layoutHeaderFooter(used, kind, page, values, at);
        INFO((laid ? std::string() : laid.error().messageKey.data()));
        REQUIRE(laid);
        pdf::ops::CollectedAppearanceObjects objects(10);
        // Stage 8c T7: through the operation's emitter, as the sink draws it -- the same bytes (this case lends no faces).
        pdf::ops::TypedTextWriter writer(pdf::ops::TypedTextWriter::Order::ByFace);
        REQUIRE(pdf::ops::DecorationOps::useLines(writer, laid.value().lines));
        const pdf::cos::CosObject dictionary =
            pdf::ops::DecorationOps::formDictionary(laid.value(), QStringLiteral("d1"), writer.fonts(objects));
        taken.add(std::string("decoration/") + core::decorationKindName(kind).data(),
                  pdf::ops::DecorationOps::formContent(laid.value(), writer) + '\n' + pdf::cos::serializeObject(dictionary) + '\n'
                      + collected(objects));
    }
    for (const QString& text : {QStringLiteral("CONFIDENTIAL"), QStringLiteral("CONFIDENTIAL") + kCjk}) {
        core::WatermarkSpec mark;
        mark.text = text;
        mark.size = 48.0;
        auto laid = core::layoutWatermark(mark, page);
        REQUIRE(laid);
        REQUIRE(laid.value().watermark);
        pdf::ops::CollectedAppearanceObjects objects(10);
        auto source = pdf::ops::DecorationOps::watermarkSource(*laid.value().watermark, QStringLiteral("w1"), objects);
        REQUIRE(source);
        taken.add(std::string("decoration/watermark") + (text.size() > 12 ? "+cjk" : ""),
                  pdf::ops::DecorationOps::watermarkContent(*laid.value().watermark) + '\n' + collected(objects));
    }
}

// THE IMPOSED SHEETS, labelled.
void imposition(Taken& taken)
{
    pdf::DocumentBackendImpl backend;
    auto source = backend.open(corpusPath("assembly/odd-count-5.pdf"), nullptr);
    REQUIRE(source);
    auto snapshot = backend.assemblySource(source.value());
    REQUIRE(snapshot);
    core::ImpositionSpec spec;
    spec.sheetLabels = spec.cropMarks = true;
    const core::ImpositionText english{{QStringLiteral("Sheet %1 of %2"), QStringLiteral("Sheet %1 of %2, front"),
                                        QStringLiteral("Sheet %1 of %2, back")},
                                       core::TypedFont::Simplified};
    const core::ImpositionText chinese{{QStringLiteral("\u7B2C %1 \u5F20\uFF0C\u5171 %2 \u5F20"), QStringLiteral("\u7B2C %1 \u5F20 front"),
                                        QStringLiteral("\u7B2C %1 \u5F20 back")},
                                       core::TypedFont::Traditional};
    for (const auto& [name, text] : {std::pair{"en", english}, std::pair{"zh", chinese}}) {
        auto imposed = snapshot.value()->impose(spec, text);
        INFO((imposed ? std::string() : imposed.error().messageKey.data()));
        REQUIRE(imposed);
        taken.add(std::string("imposition/") + name, withoutId(imposed.value().bytes));
    }
    (void)backend.close(source.value());
}

core::SummaryWords words()
{
    core::SummaryWords w;
    w.title = QStringLiteral("Summary of comments");
    w.page = QStringLiteral("Page %1");
    w.pageContinued = QStringLiteral("Page %1 continued");
    w.counts = QStringLiteral("%1 comments on %2 pages");
    w.undrawable = QStringLiteral("%1 characters shown as code points");
    w.item = QStringLiteral("%1. %2 - %3, %4");
    w.reply = QStringLiteral("Reply - %1, %2");
    w.status = QStringLiteral("Status: %1");
    w.statusChange = QStringLiteral("%1 set %2, %3");
    w.noAuthor = QStringLiteral("(no author)");
    w.noDate = QStringLiteral("(no date)");
    return w;
}

// THE REPORTS: a summary in each layout, and a hand-made sheet.
void reports(Taken& taken)
{
    pdf::DocumentBackendImpl backend;
    auto source = backend.open(corpusPath("export/comments-many.pdf"), nullptr);
    REQUIRE(source);
    core::Document document;
    REQUIRE(document.hydrate(backend, source.value()));
    std::vector<core::SummaryPage> pages;
    std::vector<int> rotations;
    for (int at = 0; at < document.pages().count(); ++at) {
        pages.push_back(core::SummaryPage{document.pages().at(at)->cropBox(), static_cast<int>(document.pages().rotation(at))});
        rotations.push_back(pages.back().rotate);
    }
    auto snapshot = backend.assemblySource(source.value());
    REQUIRE(snapshot);
    const core::SummaryContent content =
        core::summaryContent(document.annotations(), {}, core::AnnotationStore::SortKey::Page, rotations, words());
    const std::pair<const char*, core::SummaryLayout> layouts[] = {{"connectors", core::SummaryLayout::Connectors},
                                                                   {"separate", core::SummaryLayout::Separate},
                                                                   {"commentsOnly", core::SummaryLayout::CommentsOnly},
                                                                   {"pagesNumbered", core::SummaryLayout::PagesNumbered}};
    for (const auto& [name, layout] : layouts) {
        core::SummaryOptions options;
        options.layout = layout;
        auto plan = core::planSummary(content, pages, options, words());
        REQUIRE(plan);
        auto report = snapshot.value()->report(plan.value().report);
        REQUIRE(report);
        taken.add(std::string("report/summary-") + name, withoutId(report.value().bytes));
    }

    core::ReportSpec spec;
    core::ReportSheet sheet;
    sheet.size = core::PdfSize{612, 792};
    sheet.pages.push_back(core::ReportPlacedPage{0, core::PdfRect{core::PdfPoint{72, 300}, core::PdfSize{300, 400}}, {}});
    sheet.boxes.push_back(core::ReportBox{core::PdfRect{core::PdfPoint{60, 60}, core::PdfSize{200, 40}}, core::ReportColour{1, 1, 0.8},
                                          core::ReportColour{0, 0, 0.6}, 0.5});
    sheet.texts.push_back(core::ReportText{core::PdfPoint{72, 740}, 18.0, QStringLiteral("Comparison of base.pdf"), core::kReportBlack});
    sheet.texts.push_back(core::ReportText{core::PdfPoint{72, 712}, 10.5, QStringLiteral("3 changes") + kCjk, core::ReportColour{0.8, 0.1, 0.1}});
    sheet.texts.push_back(core::ReportText{core::PdfPoint{72, 690}, 9.0, QStringLiteral("\u4E2D\u6587\u3068 English"), core::ReportColour{0.1, 0.4, 0.8}});
    spec.sheets.push_back(sheet);
    for (const core::TypedFont han : {core::TypedFont::Simplified, core::TypedFont::Japanese}) {
        spec.han = han;
        auto report = snapshot.value()->report(spec);
        INFO((report ? std::string() : report.error().messageKey.data()));
        REQUIRE(report);
        taken.add(std::string("report/sheet-") + (han == core::TypedFont::Simplified ? "sc" : "ja"), withoutId(report.value().bytes));
    }
    (void)backend.close(source.value());
}

// THE CONTENTS PAGE.
void contents(Taken& taken)
{
    core::TableOfContents toc;
    toc.heading = QStringLiteral("Contents");
    const std::pair<QString, int> titles[] = {{QStringLiteral("Introduction"), 0},
                                              {QStringLiteral("Scope and terms"), 1},
                                              {QStringLiteral("\u7B2C\u4E00\u7AE0 \u6982\u8981"), 0},
                                              {QStringLiteral("Appendix") + kCjk, 1}};
    int page = 0;
    for (const auto& [title, depth] : titles) {
        core::TableOfContentsEntry entry;
        entry.title = title;
        entry.depth = depth;
        entry.label = QString::number(page + 1);
        entry.destination.pageIndex = page++;
        entry.destination.fit = core::Destination::Fit::Fit;
        toc.entries.push_back(entry);
    }
    for (const core::TypedFont han : {core::TypedFont::Helvetica, core::TypedFont::Korean}) {
        toc.hanPreference = han;
        auto made = pdf::ops::ObjectGraphCopier::tableOfContents(toc);
        INFO((made ? std::string() : made.error().messageKey.data()));
        REQUIRE(made);
        taken.add(std::string("contents/") + (han == core::TypedFont::Helvetica ? "default" : "ko"), made.value().graph.toStdString());
    }
}

std::string digest(const std::string& bytes)
{
    return QCryptographicHash::hash(QByteArray::fromStdString(bytes), QCryptographicHash::Sha256).toHex().toStdString();
}

} // namespace

TEST_CASE("typed text every writer's bytes are the ones recorded before the one emitter", "[8c-A-18][typedtextwriter]")
{
    Taken taken;
    appearances(taken);
    decorations(taken);
    imposition(taken);
    reports(taken);
    contents(taken);

    if (const QString dump = qEnvironmentVariable("RAWPAGE_A18_DUMP"); !dump.isEmpty()) {
        for (const auto& [name, bytes] : taken.all()) {
            const QString path = QDir(dump).filePath(QString::fromStdString(name).replace(QLatin1Char('/'), QLatin1Char('_')) + QStringLiteral(".bin"));
            QFile file(path);
            REQUIRE(file.open(QIODevice::WriteOnly));
            file.write(QByteArray::fromStdString(bytes));
        }
    }
    if (const QString record = qEnvironmentVariable("RAWPAGE_A18_RECORD"); !record.isEmpty()) {
        QFile file(record);
        REQUIRE(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
        for (const auto& [name, bytes] : taken.all())
            file.write(QByteArray::fromStdString(name + ' ' + std::to_string(bytes.size()) + ' ' + digest(bytes) + '\n'));
        WARN("recorded " << taken.all().size() << " fixtures to " << record.toStdString());
        return;
    }

    QFile file(kRecord);
    REQUIRE(file.open(QIODevice::ReadOnly | QIODevice::Text));
    std::map<std::string, std::string> recorded;
    for (const QByteArray& line : file.readAll().split('\n')) {
        const QList<QByteArray> parts = line.trimmed().split(' ');
        if (parts.size() == 3) recorded[parts[0].toStdString()] = parts[1].toStdString() + ' ' + parts[2].toStdString();
    }
    CHECK(recorded.size() == taken.all().size());
    int moved = 0;
    for (const auto& [name, bytes] : taken.all()) {
        const auto at = recorded.find(name);
        const std::string now = std::to_string(bytes.size()) + ' ' + digest(bytes);
        if (at == recorded.end() || at->second != now) {
            ++moved;
            UNSCOPED_INFO(name << ": recorded " << (at == recorded.end() ? std::string("nothing") : at->second) << ", now " << now);
        }
    }
    CHECK(moved == 0);
}
