// tests/render/tst_flowexport.cpp -- text, HTML and RTF out through the engine. Stage 8 T14, guide A-83 ... A-86
// (`Stage8-SaveExport-Testing-Guide.md` §5.16), decision D8-26.
//
// THE PAGES ARE READ AS THE WINDOW READS THEM: the engine's text of each page, its links from the annotation store, a
// tagged file's headings from its structure tree (`structureHeadings` over `TagTree::headingsOn`), and the pictures from
// a snapshot of the document (`RewriteSource::flowPictures`). Then `FlowExport::run` -- the function the window's worker
// runs -- writes each format through `pdf/ops/ExportOps::writeFlowFiles`.
//
// THE GRADE IS NOT HERE. The hidden `[A-83-files]` writes every format of every labelled page into the build tree with
// a manifest, and `tools/export-fidelity/score.py` -- the standard library only, sharing no line with the writers --
// reads each back against `corpus/labels/` and holds it to the guide's §3.2 (`render.flowexport.score`). The visible cases
// below hold what needs no scorer: a picture at its own pixels, an encrypted file's text without its pictures, a
// placeholder counted.
//
// WHAT IT DOES NOT COVER (convention 19): the window's off-thread reading of the same pages (`PageWorkRunner`, T9's) and
// its dialog (`tst_flowexportdialog`, ui.); Word's reading of the RTF (T15, M-06).

#include <catch2/catch_test_macros.hpp>

#include "TextOracle.h"
#include "core/doc/Annotation.h"
#include "core/doc/AnnotationStore.h"
#include "core/doc/OutlineGenerator.h"
#include "core/doc/TagTree.h"
#include "core/export/FlowExport.h"
#include "pdf/ops/ExportOps.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>

#include <memory>
#include <string>
#include <vector>

using namespace rawpage;
using namespace rawpage::test_oracle;

namespace {

// The pages of `opened` numbered `indices`, read as the window reads them.
std::vector<core::FlowPage> readPages(Opened& opened, const std::vector<int>& indices)
{
    std::vector<core::FlowPage> out;
    const core::AnnotationStore* annotations = opened.backend.annotations(opened.handle);
    const core::TagTree* tags = opened.backend.tags(opened.handle);
    for (const int index : indices) {
        core::FlowPage page;
        page.page = index;
        page.box = opened.page(index).cropBox();
        page.model = std::make_shared<const PageTextModel>(extract(opened, index));
        if (annotations != nullptr)
            for (const std::size_t at : annotations->onPage(index)) {
                const core::Annotation& annotation = annotations->at(at);
                if (annotation.subtype == core::AnnotationSubtype::Link && annotation.action.kind == core::OutlineAction::Kind::Uri)
                    page.links.push_back(core::FlowLink{annotation.rect, annotation.action.uri});
            }
        if (tags != nullptr) {
            std::vector<core::HeadingLine> headings;
            REQUIRE(opened.backend.structureHeadings(opened.handle, index, tags->headingsOn(index), headings));
            for (const core::HeadingLine& heading : headings)
                page.headings.push_back(core::FlowHeadingHint{heading.level, core::PdfPoint{heading.left, heading.top}});
        }
        out.push_back(std::move(page));
    }
    return out;
}

core::Result<core::FlowExportReport> exportPages(Opened& opened, const std::vector<int>& indices, core::FlowExportRequest request)
{
    request.pages = readPages(opened, indices);
    auto source = opened.backend.rewriteSource(opened.handle);
    const QString refusal = source ? QString() : QString(source.error().messageKey);
    return core::FlowExport::run(std::move(request), source ? source.value().get() : nullptr, refusal, &pdf::ops::ExportOps::writeFlowFiles);
}

struct Labelled {
    const char* name;      // the label's file, without `.json`
    const char* file;
    std::vector<int> pages;   // empty: every page
};

std::vector<int> labelledPages(const QJsonObject& label, int pageCount)
{
    std::vector<int> out;
    for (const QJsonValue& page : label.value(QStringLiteral("pages")).toArray()) {
        const QJsonObject one = page.toObject();
        if (one.contains(QStringLiteral("index"))) out.push_back(one.value(QStringLiteral("index")).toInt());
    }
    if (out.empty())
        for (int page = 0; page < pageCount; ++page) out.push_back(page);
    return out;
}

QJsonObject readLabel(const std::string& name)
{
    QFile file(corpusPath("labels/" + name + ".json"));
    INFO(name);
    REQUIRE(file.open(QIODevice::ReadOnly));
    const QJsonDocument document = QJsonDocument::fromJson(file.readAll());
    REQUIRE(document.isObject());
    return document.object();
}

} // namespace

// Into RAWPAGE_FLOW_EXPORT_DIR: every labelled page of the guide's §3.2 files in every format, with the flow document's
// dump and a manifest, for the scorer (`render.flowexport.score`). Run by that test, never alone.
TEST_CASE("flowexport writes A-83's files for the scorer", "[.][A-83-files]")
{
    const QString out = QStringLiteral(RAWPAGE_FLOW_EXPORT_DIR);
    QDir(out).removeRecursively();
    REQUIRE(QDir().mkpath(out));
    const std::vector<std::string> labels = {"columns-two", "columns-three", "table-ruled",  "hyphenated",    "rtl-text",
                                             "cjk-readable", "cjk-vertical", "search-classes", "text-900", "text-tounicode",
                                             "export-report", "export-invoice", "export-slides"};
    QJsonArray manifest;
    QJsonObject word;
    if (QFile recorded(QDir(QStringLiteral(RAWPAGE_WORD_EXPORT_DIR)).filePath(QStringLiteral("word.json"))); recorded.open(QIODevice::ReadOnly))
        word = QJsonDocument::fromJson(recorded.readAll()).object();
    for (const std::string& name : labels) {
        const QJsonObject label = readLabel(name);
        const std::string file = label.value(QStringLiteral("file")).toString().toStdString();
        auto opened = openCorpus(file);
        const std::vector<int> pages = labelledPages(label, opened->pageCount());
        const QString stem = QString::fromStdString(name);
        QJsonObject entry{{QStringLiteral("label"), stem}, {QStringLiteral("file"), QString::fromStdString(file)}};

        // The flow document's own dump, read with the pictures as the HTML and RTF writers read them.
        {
            std::vector<core::FlowPage> read = readPages(*opened, pages);
            auto source = opened->backend.rewriteSource(opened->handle);
            REQUIRE(source);
            auto pictures = source.value()->flowPictures(pages);
            REQUIRE(pictures);
            for (core::FlowPicture& picture : pictures.value().pictures)
                for (core::FlowPage& page : read)
                    if (page.page == picture.page) page.pictures.push_back(picture);
            core::FlowDocument flow = core::FlowBuilder::build(read, stem);
            flow.picturesLeft = pictures.value().left;
            QFile dump(QDir(out).filePath(stem + QStringLiteral(".flow.json")));
            REQUIRE(dump.open(QIODevice::WriteOnly));
            REQUIRE(dump.write(core::flowJson(flow)) > 0);
            entry.insert(QStringLiteral("flow"), dump.fileName());
            // Each picture's own file, for the scorer's size check against the label's native pixels.
            QJsonArray files;
            for (std::size_t i = 0; i < flow.pictures.size(); ++i) {
                const core::FlowPicture& picture = flow.pictures[i];
                const QString path = QDir(out).filePath(QStringLiteral("%1.picture-%2%3").arg(stem).arg(i + 1)
                                                        .arg(picture.mime == QLatin1String("image/jpeg") ? QStringLiteral(".jpg") : QStringLiteral(".png")));
                QFile one(path);
                REQUIRE(one.open(QIODevice::WriteOnly));
                REQUIRE(one.write(picture.bytes.data(), static_cast<qint64>(picture.bytes.size())) == static_cast<qint64>(picture.bytes.size()));
                files.append(path);
            }
            entry.insert(QStringLiteral("pictures"), files);
        }

        const auto write = [&](const char* key, core::FlowFormat format, const QString& suffix, auto&& configure) {
            core::FlowExportRequest request;
            request.format = format;
            request.path = QDir(out).filePath(stem + suffix);
            request.title = stem;
            request.overwrite = true;
            configure(request);
            const auto report = exportPages(*opened, pages, request);
            INFO(name << " " << key);
            REQUIRE(report);
            CHECK(report.value().picturesRefused.isEmpty());
            entry.insert(QLatin1String(key), request.path);
        };
        write("text", core::FlowFormat::Text, QStringLiteral(".txt"), [](core::FlowExportRequest&) {});
        write("layout", core::FlowFormat::Text, QStringLiteral(".layout.txt"),
              [](core::FlowExportRequest& r) { r.textMode = core::TextWriter::Mode::Layout; });
        write("html", core::FlowFormat::Html, QStringLiteral(".html"), [](core::FlowExportRequest&) {});
        write("htmlBeside", core::FlowFormat::Html, QStringLiteral("-beside.html"),
              [](core::FlowExportRequest& r) { r.pictures = core::HtmlWriter::Pictures::Beside; });
        write("rtf", core::FlowFormat::Rtf, QStringLiteral(".rtf"), [](core::FlowExportRequest&) {});
        write("docx", core::FlowFormat::Docx, QStringLiteral(".docx"), [](core::FlowExportRequest&) {});
        // Word's own, where "[A-88-word]" left them: named even where Word wrote nothing, which the scorer scores 0
        // (§3.2's rule 1).
        if (const auto made = word.find(stem); made != word.end()) {
            const QJsonObject recorded = made.value().toObject();
            entry.insert(QStringLiteral("wordDocx"), recorded.value(QStringLiteral("docx")).toString());
            entry.insert(QStringLiteral("wordRtf"), recorded.value(QStringLiteral("rtf")).toString());
        }
        manifest.append(entry);
    }
    QFile file(QDir(out).filePath(QStringLiteral("manifest.json")));
    REQUIRE(file.open(QIODevice::WriteOnly));
    REQUIRE(file.write(QJsonDocument(manifest).toJson()) > 0);
}

TEST_CASE("flowexport a report's picture is in the flow at its own pixels and its link is kept", "[flowexport][A-83]")
{
    auto opened = openCorpus("export/report.pdf");
    std::vector<int> pages;
    for (int page = 0; page < opened->pageCount(); ++page) pages.push_back(page);
    std::vector<core::FlowPage> read = readPages(*opened, pages);
    auto source = opened->backend.rewriteSource(opened->handle);
    REQUIRE(source);
    auto pictures = source.value()->flowPictures(pages);
    REQUIRE(pictures);
    CHECK(pictures.value().left == 0);
    REQUIRE(pictures.value().pictures.size() == 1);
    const core::FlowPicture& picture = pictures.value().pictures.front();
    // The label's picture: a JPEG 160 x 120, drawn at [56 293 256 443] (`labels/export-report.json`).
    CHECK(picture.mime == QStringLiteral("image/jpeg"));
    CHECK(picture.width == 160);
    CHECK(picture.height == 120);
    CHECK(std::abs(picture.box.left() - 56.0) < 0.5);
    CHECK(std::abs(picture.box.top() - 443.0) < 0.5);
    const QJsonObject label = readLabel("export-report");
    QString sha;
    for (const QJsonValue& item : label.value(QStringLiteral("flow")).toArray())
        if (item.toObject().value(QStringLiteral("kind")).toString() == QStringLiteral("picture"))
            sha = item.toObject().value(QStringLiteral("encodedSha256")).toString();
    const QByteArray bytes = QByteArray::fromRawData(picture.bytes.data(), static_cast<qsizetype>(picture.bytes.size()));
    CHECK(QString::fromLatin1(QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex()) == sha);

    for (core::FlowPage& page : read)
        if (page.page == picture.page) page.pictures.push_back(picture);
    const core::FlowDocument flow = core::FlowBuilder::build(read, QStringLiteral("report"));
    int linked = 0;
    for (const core::FlowBlock& block : flow.blocks)
        for (const core::FlowRun& run : block.runs)
            if (run.link == QStringLiteral("https://example.org/figures")) ++linked;
    CHECK(linked >= 1);
    CHECK(flow.pictures.size() == 1);
    CHECK(flow.furnitureLeftOut >= 4);   // two pages' running head and page number
}

// THE ENGINE'S RULES (the extractor's stroked paths of more than one subpath, read an edge at a time and joined): the
// invoice draws its table's grid as one path of many `re`, and its spans are where an edge is missing. Read as one box,
// the path gave no rule at all, and the table was a column of paragraphs.
TEST_CASE("flowexport the invoice's ruled table keeps its spans from the engine's rules", "[flowexport][A-83]")
{
    auto opened = openCorpus("export/invoice.pdf");
    std::vector<core::FlowPage> read = readPages(*opened, {0});
    const core::FlowDocument flow = core::FlowBuilder::build(read, QStringLiteral("invoice"));
    const core::FlowBlock* table = nullptr;
    for (const core::FlowBlock& block : flow.blocks)
        if (block.kind == core::FlowKind::Table && block.ruled && block.rows == 8) table = &block;
    REQUIRE(table != nullptr);
    CHECK(table->columns == 5);
    // The label's three spans (`labels/export-invoice.json`): Price across two, Services down two, Total across four.
    const auto spanOf = [table](const QString& text) -> std::pair<int, int> {
        for (const core::FlowCell& cell : table->cells)
            if (cell.text().trimmed() == text) return {cell.rowSpan, cell.columnSpan};
        return {0, 0};
    };
    CHECK(spanOf(QStringLiteral("Price")) == std::pair<int, int>{1, 2});
    CHECK(spanOf(QStringLiteral("Services")) == std::pair<int, int>{2, 1});
    CHECK(spanOf(QStringLiteral("Total")) == std::pair<int, int>{1, 4});
}

TEST_CASE("flowexport an encrypted document exports its text without its pictures and says why", "[flowexport][A-83]")
{
    auto opened = openCorpus("encrypted/owner-empty-user.pdf");
    QTemporaryDir dir;
    core::FlowExportRequest request;
    request.format = core::FlowFormat::Html;
    request.path = QDir(dir.path()).filePath(QStringLiteral("out.html"));
    std::vector<int> pages;
    for (int page = 0; page < opened->pageCount(); ++page) pages.push_back(page);
    const auto report = exportPages(*opened, pages, request);
    REQUIRE(report);
    CHECK(report.value().picturesRefused == QStringLiteral("error.pdf.encrypted"));
    CHECK(report.value().blocks > 0);
    CHECK(QFileInfo(request.path).size() == report.value().bytes);
}

TEST_CASE("flowexport an existing file is refused unless asked and nothing is written", "[flowexport][A-85]")
{
    auto opened = openCorpus("export/report.pdf");
    QTemporaryDir dir;
    const QString path = QDir(dir.path()).filePath(QStringLiteral("report.html"));
    const QString folder = QDir(dir.path()).filePath(QStringLiteral("report_files"));
    REQUIRE(QDir().mkpath(folder));
    {
        QFile held(QDir(folder).filePath(QStringLiteral("picture-001.jpg")));
        REQUIRE(held.open(QIODevice::WriteOnly));
        held.write("held");
    }
    core::FlowExportRequest request;
    request.format = core::FlowFormat::Html;
    request.pictures = core::HtmlWriter::Pictures::Beside;
    request.path = path;
    const auto refused = exportPages(*opened, {0, 1}, request);
    REQUIRE_FALSE(refused);
    CHECK(QString(refused.error().messageKey) == QStringLiteral("error.export.exists"));
    CHECK_FALSE(QFileInfo::exists(path));
    request.overwrite = true;
    const auto made = exportPages(*opened, {0, 1}, request);
    REQUIRE(made);
    CHECK(QFileInfo::exists(path));
    CHECK(QFileInfo(QDir(folder).filePath(QStringLiteral("picture-001.jpg"))).size() > 4);
}
