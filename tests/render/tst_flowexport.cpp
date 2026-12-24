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
#include "core/export/DocxWriter.h"
#include "core/export/FlowExport.h"
#include "core/export/OpcPackage.h"
#include "core/export/PptxWriter.h"
#include "core/text/TextSelection.h"
#include "pdf/ops/ExportOps.h"
#include "pdf/render/PdfiumDocument.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QStringList>
#include <QTemporaryDir>

#include <cmath>
#include <cstdio>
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
        page.quarters = static_cast<int>(opened.page(index).rotation()) / 90;
        page.model = std::make_shared<const PageTextModel>(extract(opened, index));
        if (annotations != nullptr)
            for (const std::size_t at : annotations->onPage(index)) {
                const core::Annotation& annotation = annotations->at(at);
                if (std::optional<core::FlowLink> link = core::FlowBuilder::linkOf(annotation)) page.links.push_back(std::move(*link));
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

// Guide §3.2's files, fixed: Stage 5's labelled text pages and Stage 8's three.
const std::vector<std::string>& labelledFiles()
{
    static const std::vector<std::string> labels = {"columns-two", "columns-three", "table-ruled",  "hyphenated",    "rtl-text",
                                                    "cjk-readable", "cjk-vertical", "search-classes", "text-900", "text-tounicode",
                                                    "export-report", "export-invoice", "export-slides"};
    return labels;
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
    const std::vector<std::string>& labels = labelledFiles();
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
        // Stage 8 T16: Excel both ways, and PowerPoint (guide A-92, A-93) -- the only engine for each (Q7).
        write("xlsx", core::FlowFormat::Xlsx, QStringLiteral(".xlsx"), [](core::FlowExportRequest& r) {
            r.sheetNames = {QStringLiteral("Table %1"), QStringLiteral("Page %1")};
        });
        write("xlsxPages", core::FlowFormat::Xlsx, QStringLiteral("-pages.xlsx"), [](core::FlowExportRequest& r) {
            r.sheets = core::XlsxWriter::Sheets::PerPage;
            r.sheetNames = {QStringLiteral("Table %1"), QStringLiteral("Page %1")};
        });
        write("pptx", core::FlowFormat::Pptx, QStringLiteral(".pptx"), [](core::FlowExportRequest&) {});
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

    // Stage 8 T16 (guide A-93): a turned and a mixed-size document as slides -- labelled by nothing, so scored by
    // nothing; opened in the real PowerPoint and checked as packages (`package.py`). Listed in `extras.json`.
    QJsonArray extras;
    for (const char* extra : {"ordinary/rotated-pages.pdf", "ordinary/mixed-page-sizes.pdf"}) {
        auto opened = openCorpus(extra);
        std::vector<int> pages;
        for (int page = 0; page < opened->pageCount(); ++page) pages.push_back(page);
        core::FlowExportRequest request;
        request.format = core::FlowFormat::Pptx;
        request.path = QDir(out).filePath(QFileInfo(QString::fromLatin1(extra)).completeBaseName() + QStringLiteral(".pptx"));
        request.overwrite = true;
        const auto report = exportPages(*opened, pages, request);
        INFO(extra);
        REQUIRE(report);
        CHECK(report.value().slides == opened->pageCount());
        CHECK(report.value().picturesLeft == 0);
        extras.append(request.path);
    }
    QFile listed(QDir(out).filePath(QStringLiteral("extras.json")));
    REQUIRE(listed.open(QIODevice::WriteOnly));
    REQUIRE(listed.write(QJsonDocument(extras).toJson()) > 0);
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

// Stage 8 T16, guide A-93: "the picture behind holds no text that a box also holds". The page drawn whole
// (`PdfiumDocument::pagePicture`) and drawn as a slide's backdrop (`pageBackdrop`), at one resolution: every pixel where the
// two differ lies on a character the engine read from the page (its box widened by two pixels for smoothing), and inside
// each character's box the backdrop is FLAT -- at most 1 % of those pixels more than 24 levels of brightness from the
// box's commonest -- where the whole drawing, its glyphs there, is not: over 10 % (the measure's own control, convention
// 22). Flat, not light: the slides set their titles white on a dark band, and the band stays.
//
// WHAT IT DOES NOT COVER (convention 19): text drawn as a PICTURE (a scan's) or as paths is not text to the engine and
// stays in the backdrop, by design (`PptxWriter.h`); that a box holds the text is score.py's, over the package. Text inside a
// form XObject the page draws is held on a page built here, not on a corpus file (none has one).
// A one-page PDF from its objects' bodies, numbered from 1 -- the cross-reference table computed, so the engine reads it
// as written and repairs nothing.
std::string pdfOf(const std::vector<std::string>& objects)
{
    std::string out = "%PDF-1.7\n";
    std::vector<std::size_t> offsets;
    for (std::size_t k = 0; k < objects.size(); ++k) {
        offsets.push_back(out.size());
        out += std::to_string(k + 1) + " 0 obj\n" + objects[k] + "\nendobj\n";
    }
    const std::size_t xref = out.size();
    out += "xref\n0 " + std::to_string(objects.size() + 1) + "\n0000000000 65535 f \n";
    for (const std::size_t at : offsets) {
        char line[24];
        std::snprintf(line, sizeof line, "%010zu 00000 n \n", at);
        out += line;
    }
    out += "trailer\n<< /Size " + std::to_string(objects.size() + 1) + " /Root 1 0 R >>\nstartxref\n" + std::to_string(xref) + "\n%%EOF\n";
    return out;
}

std::string streamOf(const std::string& dictionary, const std::string& data)
{
    return "<< " + dictionary + " /Length " + std::to_string(data.size()) + " >>\nstream\n" + data + "\nendstream";
}

TEST_CASE("flowexport a slide's backdrop holds no text the page drew", "[flowexport][A-93]")
{
    // A page whose ONLY text is two form XObjects deep: the page draws /Outer, /Outer draws /Inner, /Inner sets the text.
    // No corpus file draws text inside a form the page itself draws -- `fonts-unused.pdf`'s are field appearances, which
    // a backdrop never draws -- so the recursion is held here (Stage 8 T16's plant P12 stayed green until this page).
    const std::string nested = pdfOf({
        "<< /Type /Catalog /Pages 2 0 R >>",
        "<< /Type /Pages /Kids [3 0 R] /Count 1 >>",
        "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 400 300] /Contents 4 0 R /Resources << /XObject << /Outer 5 0 R >> >> >>",
        streamOf("", "0.9 0.9 0.6 rg 20 20 360 60 re f q 1 0 0 1 40 150 cm /Outer Do Q"),
        streamOf("/Type /XObject /Subtype /Form /BBox [0 0 360 120] /Resources << /XObject << /Inner 6 0 R >> >>",
                 "0.2 0.4 0.7 RG 2 w 0 0 300 100 re S q 1 0 0 1 10 30 cm /Inner Do Q"),
        streamOf("/Type /XObject /Subtype /Form /BBox [0 0 300 80] /Resources << /Font << /F1 7 0 R >> >>",
                 "BT /F1 24 Tf 0 0 Td (Nested twice) Tj ET"),
        "<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica >>",
    });
    std::vector<std::pair<std::string, std::string>> pages = {{"two forms deep", nested}};
    for (const char* file : {"export/slides.pdf", "export/report.pdf", "ordinary/columns-two.pdf", "ordinary/cjk-vertical.pdf"}) {
        QFile in(corpusPath(file));
        REQUIRE(in.open(QIODevice::ReadOnly));
        const QByteArray read = in.readAll();
        pages.emplace_back(file, std::string(read.constData(), static_cast<std::size_t>(read.size())));
    }
    for (const auto& [file, bytes] : pages) {
        INFO(file);
        constexpr int kDpi = 96;
        auto whole = pdf::render::PdfiumDocument::pagePicture(bytes, 0, kDpi, {});
        auto backdrop = pdf::render::PdfiumDocument::pageBackdrop(bytes, 0, kDpi, {});
        REQUIRE(whole);
        REQUIRE(backdrop);
        const core::EnginePage& w = whole.value();
        const core::EnginePage& b = backdrop.value();
        REQUIRE(w.width == b.width);
        REQUIRE(w.height == b.height);
        REQUIRE(b.text.chars().empty());   // a backdrop reads no text
        // Where the page's characters are, in pixels.
        std::vector<unsigned char> onText(static_cast<std::size_t>(w.width) * static_cast<std::size_t>(w.height), 0);
        const double scale = kDpi / 72.0;
        for (const core::text::TextChar& c : w.text.chars()) {
            if (c.isGenerated()) continue;
            const int x0 = std::max(0, static_cast<int>(std::floor((c.box.left() - w.box.left()) * scale)) - 2);
            const int x1 = std::min(w.width - 1, static_cast<int>(std::ceil((c.box.right() - w.box.left()) * scale)) + 2);
            const int y0 = std::max(0, static_cast<int>(std::floor((w.box.top() - c.box.top()) * scale)) - 2);
            const int y1 = std::min(w.height - 1, static_cast<int>(std::ceil((w.box.top() - c.box.bottom()) * scale)) + 2);
            for (int y = y0; y <= y1; ++y)
                for (int x = x0; x <= x1; ++x) onText[static_cast<std::size_t>(y) * static_cast<std::size_t>(w.width) + static_cast<std::size_t>(x)] = 1;
        }
        long long differentOff = 0;
        for (std::size_t at = 0; at < onText.size(); ++at) {
            if (onText[at]) continue;
            const unsigned char* pw = &w.rgb[at * 3];
            const unsigned char* pb = &b.rgb[at * 3];
            differentOff += std::abs(pw[0] - pb[0]) > 8 || std::abs(pw[1] - pb[1]) > 8 || std::abs(pw[2] - pb[2]) > 8 ? 1 : 0;
        }
        CHECK(differentOff == 0);
        // Inside each character's own box: the pixels more than 24 levels from the box's commonest brightness.
        const auto uneven = [&](const core::EnginePage& page, long long& inside) {
            long long off = 0;
            inside = 0;
            for (const core::text::TextChar& c : w.text.chars()) {
                if (c.isGenerated() || QChar::isSpace(c.codepoint)) continue;
                const int x0 = std::max(0, static_cast<int>(std::ceil((c.box.left() - w.box.left()) * scale)));
                const int x1 = std::min(w.width - 1, static_cast<int>(std::floor((c.box.right() - w.box.left()) * scale)));
                const int y0 = std::max(0, static_cast<int>(std::ceil((w.box.top() - c.box.top()) * scale)));
                const int y1 = std::min(w.height - 1, static_cast<int>(std::floor((w.box.top() - c.box.bottom()) * scale)));
                if (x1 < x0 || y1 < y0) continue;
                int histogram[256] = {};
                std::vector<int> levels;
                for (int y = y0; y <= y1; ++y)
                    for (int x = x0; x <= x1; ++x) {
                        const unsigned char* p = &page.rgb[(static_cast<std::size_t>(y) * static_cast<std::size_t>(w.width) + static_cast<std::size_t>(x)) * 3];
                        const int level = (299 * p[0] + 587 * p[1] + 114 * p[2]) / 1000;
                        ++histogram[level];
                        levels.push_back(level);
                    }
                const int mode = static_cast<int>(std::max_element(histogram, histogram + 256) - histogram);
                for (const int level : levels) off += std::abs(level - mode) > 24 ? 1 : 0;
                inside += static_cast<long long>(levels.size());
            }
            return off;
        };
        long long inside = 0;
        const long long glyphs = uneven(w, inside);
        REQUIRE(inside > 1000);
        CHECK(glyphs * 10 > inside);       // the measure sees the text where it is drawn
        const long long left = uneven(b, inside);
        CHECK(left * 100 <= inside);       // and none of it in the backdrop
    }
}

// Stage 8 T16, guide A-93's turned document: a page with `/Rotate` gives a backdrop AS SHOWN -- its sides swapped for a
// quarter turn -- where the whole drawing a copy puts back under the page is not turned; the slide is that page's shape.
TEST_CASE("flowexport a turned page's backdrop is the page as shown", "[flowexport][A-93]")
{
    auto opened = openCorpus("ordinary/rotated-pages.pdf");
    QFile in(corpusPath("ordinary/rotated-pages.pdf"));
    REQUIRE(in.open(QIODevice::ReadOnly));
    const QByteArray read = in.readAll();
    const std::string bytes(read.constData(), static_cast<std::size_t>(read.size()));
    int turned = 0;
    for (int page = 0; page < opened->pageCount(); ++page) {
        INFO("page " << page);
        const int quarters = static_cast<int>(opened->page(page).rotation()) / 90;
        auto whole = pdf::render::PdfiumDocument::pagePicture(bytes, page, 72, {});
        auto backdrop = pdf::render::PdfiumDocument::pageBackdrop(bytes, page, 72, {});
        REQUIRE(whole);
        REQUIRE(backdrop);
        const core::EnginePage& w = whole.value();
        const core::EnginePage& b = backdrop.value();
        if (quarters % 2 == 1) {
            ++turned;
            REQUIRE(b.width == w.height);
            REQUIRE(b.height == w.width);
        } else {
            REQUIRE(b.width == w.width);
            REQUIRE(b.height == w.height);
        }
        // AND ITS MARKS WHERE THE TURN PUTS THEM: the page drawn whole (not turned) carried through the page's turn -- a
        // quarter clockwise puts the unturned (x, y) at (H-1-y, x) -- holds its ink, away from the characters, where the
        // backdrop holds it: at least 90 % of the whole drawing's dark pixels dark in the backdrop too.
        std::vector<unsigned char> onText(static_cast<std::size_t>(w.width) * static_cast<std::size_t>(w.height), 0);
        for (const core::text::TextChar& c : w.text.chars()) {
            if (c.isGenerated()) continue;
            const int x0 = std::max(0, static_cast<int>(std::floor(c.box.left() - w.box.left())) - 3);
            const int x1 = std::min(w.width - 1, static_cast<int>(std::ceil(c.box.right() - w.box.left())) + 3);
            const int y0 = std::max(0, static_cast<int>(std::floor(w.box.top() - c.box.top())) - 3);
            const int y1 = std::min(w.height - 1, static_cast<int>(std::ceil(w.box.top() - c.box.bottom())) + 3);
            for (int y = y0; y <= y1; ++y)
                for (int x = x0; x <= x1; ++x) onText[static_cast<std::size_t>(y) * static_cast<std::size_t>(w.width) + static_cast<std::size_t>(x)] = 1;
        }
        const auto luma = [](const std::vector<unsigned char>& rgb, std::size_t at) {
            return (299 * rgb[at * 3] + 587 * rgb[at * 3 + 1] + 114 * rgb[at * 3 + 2]) / 1000;
        };
        long long ink = 0;
        long long kept = 0;
        for (int y = 0; y < w.height; ++y)
            for (int x = 0; x < w.width; ++x) {
                const std::size_t at = static_cast<std::size_t>(y) * static_cast<std::size_t>(w.width) + static_cast<std::size_t>(x);
                if (onText[at] || luma(w.rgb, at) >= 128) continue;
                int X = x;
                int Y = y;
                if (quarters == 1) { X = w.height - 1 - y; Y = x; }
                if (quarters == 2) { X = w.width - 1 - x; Y = w.height - 1 - y; }
                if (quarters == 3) { X = y; Y = w.width - 1 - x; }
                ++ink;
                // A pixel either way, for the edge a turned drawing rounds another way.
                bool dark = false;
                for (int dy = -1; dy <= 1 && !dark; ++dy)
                    for (int dx = -1; dx <= 1 && !dark; ++dx) {
                        const int xx = X + dx;
                        const int yy = Y + dy;
                        if (xx < 0 || yy < 0 || xx >= b.width || yy >= b.height) continue;
                        dark = luma(b.rgb, static_cast<std::size_t>(yy) * static_cast<std::size_t>(b.width) + static_cast<std::size_t>(xx)) < 128;
                    }
                kept += dark ? 1 : 0;
            }
        REQUIRE(ink > 100);   // the page draws marks of its own, or this proved nothing
        CHECK(kept * 10 >= ink * 9);
    }
    REQUIRE(turned > 0);   // the fixture has a quarter turn, or this proved nothing
    QTemporaryDir dir;
    core::FlowExportRequest request;
    request.format = core::FlowFormat::Pptx;
    request.path = QDir(dir.path()).filePath(QStringLiteral("turned.pptx"));
    std::vector<int> pages;
    for (int page = 0; page < opened->pageCount(); ++page) pages.push_back(page);
    const auto report = exportPages(*opened, pages, request);
    REQUIRE(report);
    CHECK(report.value().slides == opened->pageCount());
    CHECK(report.value().pictures == opened->pageCount());
    CHECK(report.value().picturesLeft == 0);
    CHECK(report.value().picturesRefused.isEmpty());
}

// Stage 8 T16, guide A-92 through the product's pipeline: the invoice as a sheet per table -- its three tables -- and as
// a sheet per page; a page of text with no table asked a sheet per table is written a sheet per page, and said.
TEST_CASE("flowexport the invoice becomes a sheet per table or per page", "[flowexport][A-92]")
{
    QTemporaryDir dir;
    auto invoice = openCorpus("export/invoice.pdf");
    core::FlowExportRequest request;
    request.format = core::FlowFormat::Xlsx;
    request.path = QDir(dir.path()).filePath(QStringLiteral("tables.xlsx"));
    request.sheets = core::XlsxWriter::Sheets::PerTable;
    auto report = exportPages(*invoice, {0}, request);
    REQUIRE(report);
    CHECK(report.value().sheets == 3);
    CHECK(report.value().tablesFound);
    CHECK(QFileInfo(request.path).size() == report.value().bytes);
    request.path = QDir(dir.path()).filePath(QStringLiteral("pages.xlsx"));
    request.sheets = core::XlsxWriter::Sheets::PerPage;
    report = exportPages(*invoice, {0}, request);
    REQUIRE(report);
    CHECK(report.value().sheets == 1);
    auto text = openCorpus("ordinary/columns-two.pdf");
    request.path = QDir(dir.path()).filePath(QStringLiteral("none.xlsx"));
    request.sheets = core::XlsxWriter::Sheets::PerTable;
    report = exportPages(*text, {0, 1}, request);
    REQUIRE(report);
    CHECK_FALSE(report.value().tablesFound);
    CHECK(report.value().sheets == 2);
}

// Stage 8 T16: an encrypted document draws no backdrop -- the snapshot is refused as its pictures are -- and its slides
// still carry every line's box, the refusal said by its key.
TEST_CASE("flowexport an encrypted document's slides keep their text without a picture behind", "[flowexport][A-93]")
{
    auto opened = openCorpus("encrypted/owner-empty-user.pdf");
    QTemporaryDir dir;
    core::FlowExportRequest request;
    request.format = core::FlowFormat::Pptx;
    request.path = QDir(dir.path()).filePath(QStringLiteral("out.pptx"));
    std::vector<int> pages;
    for (int page = 0; page < opened->pageCount(); ++page) pages.push_back(page);
    const auto report = exportPages(*opened, pages, request);
    REQUIRE(report);
    CHECK(report.value().picturesRefused == QStringLiteral("error.pdf.encrypted"));
    CHECK(report.value().slides == opened->pageCount());
    CHECK(report.value().boxes > 0);
    CHECK(report.value().pictures == 0);
    QFile out(request.path);
    REQUIRE(out.open(QIODevice::ReadOnly));
    CHECK_FALSE(out.readAll().contains("ppt/media/"));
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

// Stage 8 T16, guide A-93 -- BY HAND, after `tools/export-fidelity/office-open.ps1` has had the real PowerPoint open each
// labelled `.pptx` `[A-83-files]` wrote and save it as PDF (`build/<preset>/office-open/<name>.pptx.pdf`): WHERE POWERPOINT
// DREW EACH LABELLED LINE. PowerPoint's own PDF is read by the engine as any document is, and each labelled line's text
// found in it -- the slide its page became, the line whose text holds it, its leftmost drawn character's left edge (the
// rightmost's right edge for a line read right to left, against `x1`) and the line's baseline -- against the label's
// `x0` and `baseline`: within 3 pt both ways is placed (§3.2's PowerPoint row). A line drawn in pieces -- two directions
// -- is found by its words on one baseline. Text is matched decomposed in compatibility form (NFKD), the drawn and the labelled.
// A top-to-bottom line is not measured: the label's `x0` and `baseline` are a horizontal line's. Writes
// `office-open/powerpoint-drawn.json` and prints each file's figure; a file PowerPoint did not draw is skipped, said.
//
// WHAT IT DOES NOT COVER (convention 19): the text F1 and the slide size are score.py's, over the package; this reads
// PowerPoint's drawing through our own engine's text extraction, which is not the writer's code but is ours.
TEST_CASE("flowexport PowerPoint draws each labelled line where the page did", "[.][A-93-drawn]")
{
    const QDir drawn(QDir(QStringLiteral(RAWPAGE_FLOW_EXPORT_DIR)).filePath(QStringLiteral("../office-open")));
    QJsonObject results;
    int files = 0;
    for (const std::string& name : labelledFiles()) {
        const QString stem = QString::fromStdString(name);
        const QString pdfPath = drawn.filePath(stem + QStringLiteral(".pptx.pdf"));
        if (!QFileInfo::exists(pdfPath)) {
            WARN(name << ": no PowerPoint drawing at " << pdfPath.toStdString());
            continue;
        }
        ++files;
        const QJsonObject label = readLabel(name);
        pdf::DocumentBackendImpl backend;
        auto handle = backend.open(pdfPath, nullptr);
        INFO(name);
        REQUIRE(handle);
        core::ITextExtractor* extractor = backend.textExtractor(handle.value());
        REQUIRE(extractor != nullptr);
        const QJsonArray pages = label.value(QStringLiteral("pages")).toArray();
        REQUIRE(backend.pages(handle.value())->count() == pages.size());
        int total = 0;
        int placed = 0;
        int missing = 0;
        QJsonArray notFound;
        QJsonArray notPlaced;
        double worstX = 0.0;
        double worstBaseline = 0.0;
        for (qsizetype k = 0; k < pages.size(); ++k) {
            auto model = std::make_shared<PageTextModel>(static_cast<int>(k));
            REQUIRE(extractor->extractPage(handle.value(), static_cast<int>(k), *model));
            const auto reading = core::text::PageReading::build(model);
            // Each drawn line as text, with each character's left edge (none for a space the reading put in).
            struct Drawn {
                QString text;
                std::vector<double> lefts;
                std::vector<double> rights;
                double baseline = 0.0;
            };
            std::vector<Drawn> lines;
            for (std::size_t l = 0; l < reading->layout().lines.size(); ++l) {
                Drawn line;
                line.baseline = reading->layout().lines[l].baseline;
                const core::text::Span span = reading->lineSpan(static_cast<int>(l));
                for (int p = span.begin; p < span.end; ++p) {
                    const core::text::TextChar& c = reading->charAt(p);
                    const bool gap = p > span.begin && reading->breakBefore(p) == core::text::ReadingItem::Kind::WordGap;
                    if ((gap || (c.isGenerated() && QChar::isSpace(c.codepoint))) && !line.text.endsWith(QLatin1Char(' '))) {
                        line.text += QLatin1Char(' ');
                        line.lefts.push_back(std::nan(""));
                        line.rights.push_back(std::nan(""));
                    }
                    if (c.isGenerated() && QChar::isSpace(c.codepoint)) continue;
                    const QString glyph = QString::fromUcs4(&c.codepoint, 1).normalized(QString::NormalizationForm_KD);
                    for (qsizetype g = 0; g < glyph.size(); ++g) {
                        line.text += glyph.at(g);
                        line.lefts.push_back(c.isGenerated() ? std::nan("") : c.box.left());
                        line.rights.push_back(c.isGenerated() ? std::nan("") : c.box.right());
                    }
                }
                lines.push_back(std::move(line));
            }
            for (const QJsonValue& value : pages[k].toObject().value(QStringLiteral("lines")).toArray()) {
                const QJsonObject one = value.toObject();
                if (one.value(QStringLiteral("direction")).toString() == QLatin1String("ttb")) continue;
                // Found decomposed in compatibility form (NFKD), as is each drawn character: the writer writes a
                // ligature's letters (`text-tounicode.pdf`'s U+FB01 as `fi`), and where a line stands does not turn on
                // that. Decomposed, not composed, because a drawn line is decomposed a character at a time and a
                // composed form would join `e` and U+0301 in the label and never in the drawing.
                const QString want = one.value(QStringLiteral("text")).toString().normalized(QString::NormalizationForm_KD).simplified();
                if (want.isEmpty()) continue;
                ++total;
                // WHERE THE LINE STARTS: its left edge, or -- read right to left -- its right edge, `x1`, which a box set
                // from the right keeps whatever face PowerPoint draws it in.
                const bool rightToLeft = one.value(QStringLiteral("direction")).toString() == QLatin1String("rtl");
                const double x0 = one.value(rightToLeft ? QStringLiteral("x1") : QStringLiteral("x0")).toDouble();
                const double baseline = one.value(QStringLiteral("baseline")).toDouble();
                double best = -1.0;
                double bestX = 0.0;
                double bestBaseline = 0.0;
                // The edge of the characters [at, at + length) of `line`, or NaN when none was drawn.
                const auto edge = [rightToLeft](const Drawn& line, qsizetype at, qsizetype length) {
                    double x = std::nan("");
                    for (qsizetype c = at; c < at + length; ++c) {
                        const double here = (rightToLeft ? line.rights : line.lefts)[static_cast<std::size_t>(c)];
                        if (!std::isnan(here) && (std::isnan(x) || (rightToLeft ? here > x : here < x))) x = here;
                    }
                    return x;
                };
                const auto consider = [&](double x, double lineBaseline) {
                    if (std::isnan(x)) return;
                    const double distance = std::abs(x - x0) + std::abs(lineBaseline - baseline);
                    if (best < 0.0 || distance < best) {
                        best = distance;
                        bestX = x - x0;
                        bestBaseline = lineBaseline - baseline;
                    }
                };
                for (const Drawn& line : lines)
                    for (qsizetype at = line.text.indexOf(want); at >= 0; at = line.text.indexOf(want, at + 1))
                        consider(edge(line, at, want.size()), line.baseline);
                // NOT WHOLE ANYWHERE -- a line of two directions is drawn in pieces, one at each change, which the reading
                // of PowerPoint's drawing may take as two lines on one baseline: its words, each found on a line within
                // 3 pt of the labelled baseline, and the edge of them all.
                if (best < 0.0) {
                    double x = std::nan("");
                    double at = 0.0;
                    bool all = true;
                    for (const QString& word : want.split(QLatin1Char(' '), Qt::SkipEmptyParts)) {
                        bool found = false;
                        for (const Drawn& line : lines) {
                            if (std::abs(line.baseline - baseline) > 3.0) continue;
                            const qsizetype where = line.text.indexOf(word);
                            if (where < 0) continue;
                            const double here = edge(line, where, word.size());
                            if (!std::isnan(here) && (std::isnan(x) || (rightToLeft ? here > x : here < x))) {
                                x = here;
                                at = line.baseline;
                            }
                            found = true;
                            break;
                        }
                        all = all && found;
                    }
                    if (all) consider(x, at);
                }
                if (best < 0.0) {
                    ++missing;
                    notFound.append(want);
                    continue;
                }
                if (std::abs(bestX) <= 3.0 && std::abs(bestBaseline) <= 3.0) ++placed;
                else notPlaced.append(want);
                worstX = std::max(worstX, std::abs(bestX));
                worstBaseline = std::max(worstBaseline, std::abs(bestBaseline));
            }
        }
        const double share = total > 0 ? static_cast<double>(placed) / total : 1.0;
        WARN(name << ": " << placed << " of " << total << " labelled lines within 3 pt (" << share << "), " << missing
                  << " not found; worst across " << worstX << " pt, worst baseline " << worstBaseline << " pt");
        results.insert(stem, QJsonObject{{QStringLiteral("lines"), total}, {QStringLiteral("placed"), placed},
                                         {QStringLiteral("missing"), missing}, {QStringLiteral("notFound"), notFound},
                                         {QStringLiteral("notPlaced"), notPlaced}, {QStringLiteral("share"), share},
                                         {QStringLiteral("worstX"), worstX}, {QStringLiteral("worstBaseline"), worstBaseline}});
    }
    REQUIRE(files > 0);
    QFile out(drawn.filePath(QStringLiteral("powerpoint-drawn.json")));
    REQUIRE(out.open(QIODevice::WriteOnly));
    REQUIRE(out.write(QJsonDocument(results).toJson()) > 0);
}

// ------------------------------------------------------------------------------------------------------------------
// STAGE 8 GUIDE I-56 ... I-63 (M-06, 2026-12-24): `export/paper.pdf` and the slides, through the engine.
// ------------------------------------------------------------------------------------------------------------------

namespace {

QJsonObject paperItem(const QJsonObject& label, const char* key)
{
    for (const QJsonValue& item : label.value(QStringLiteral("flow")).toArray())
        if (item.toObject().contains(QLatin1String(key))) return item.toObject();
    return {};
}

const core::FlowBlock* blockStarting(const core::FlowDocument& flow, const QString& start)
{
    for (const core::FlowBlock& block : flow.blocks)
        if (block.text().startsWith(start)) return &block;
    return nullptr;
}

// What `FlowExport::run` hands the disk, kept instead: the main file's bytes.
core::Result<core::FlowExportReport> exportInMemory(Opened& opened, const std::vector<int>& indices, core::FlowFormat format,
                                                   std::string& out)
{
    core::FlowExportRequest request;
    request.format = format;
    request.path = QStringLiteral("memory");
    request.pages = readPages(opened, indices);
    auto source = opened.backend.rewriteSource(opened.handle);
    REQUIRE(source);
    return core::FlowExport::run(std::move(request), source.value().get(), QString(),
                                 [&out](const core::FlowFiles& files, const QString&, bool) -> core::Result<qint64> {
                                     out = files.main;
                                     return static_cast<qint64>(files.main.size());
                                 });
}

} // namespace

// I-57: an abstract set ten points on twelve, with one glyph from a face declaring a descent of -960, comes out as its
// four lines in order. Before the fix the glyph's loose box reached into the line beneath, the two lines were one band,
// and their words were interleaved. The control is the same paragraph's lines read from the label, not from the engine.
TEST_CASE("flowexport I-57: lines set tight around a deep glyph are read in order", "[flowexport][S8-I-57]")
{
    auto opened = openCorpus("export/paper.pdf");
    const QJsonObject label = readLabel("export-paper");
    const core::FlowDocument flow = core::FlowBuilder::build(readPages(*opened, {0}), QStringLiteral("paper"));
    QStringList lines;
    for (const QJsonValue& line : label.value(QStringLiteral("tight")).toObject().value(QStringLiteral("lines")).toArray())
        lines << line.toString();
    REQUIRE(lines.size() == 4);
    const core::FlowBlock* abstract = blockStarting(flow, QStringLiteral("We measure"));
    REQUIRE(abstract != nullptr);
    CHECK(abstract->text() == lines.join(QLatin1Char(' ')));
}

// I-58: a jump to a heading two pages on lands there -- the run carries an anchor and the heading is named by it -- and
// an address broken over two lines is one address, no space where the line broke.
TEST_CASE("flowexport I-58: a jump in the document lands on its heading and a broken address is whole", "[flowexport][S8-I-58]")
{
    auto opened = openCorpus("export/paper.pdf");
    const QJsonObject label = readLabel("export-paper");
    const QString address = paperItem(label, "address").value(QStringLiteral("address")).toObject().value(QStringLiteral("uri")).toString();
    std::vector<core::FlowPage> read = readPages(*opened, {0, 1, 2});
    int jumps = 0;
    for (const core::FlowLink& link : read[0].links) jumps += link.isInternal() ? 1 : 0;
    REQUIRE(jumps == 1);
    const core::FlowDocument flow = core::FlowBuilder::build(read, QStringLiteral("paper"));
    QString anchor;
    for (const core::FlowBlock& block : flow.blocks)
        for (const core::FlowRun& run : block.runs)
            if (!run.anchor.isEmpty()) {
                CHECK(run.text.contains(QStringLiteral("Section 3")));
                anchor = run.anchor;
            }
    REQUIRE_FALSE(anchor.isEmpty());
    const core::FlowBlock* results = blockStarting(flow, QStringLiteral("3 Results"));
    REQUIRE(results != nullptr);
    CHECK(results->anchor == anchor);
    const core::FlowBlock* tools = blockStarting(flow, QStringLiteral("The tools are published"));
    REQUIRE(tools != nullptr);
    CHECK(tools->text().contains(address));
    QString linked;
    for (const core::FlowRun& run : tools->runs)
        if (run.link == address) linked += run.text;
    CHECK(linked.trimmed() == address);

    // And as HTML: the jump an in-page link to the heading's id, the address one link.
    std::string html;
    REQUIRE(exportInMemory(*opened, {0, 1, 2}, core::FlowFormat::Html, html));
    const QString page = QString::fromStdString(html);
    CHECK(page.contains(QStringLiteral("href=\"#%1\"").arg(anchor)));
    CHECK(page.contains(QStringLiteral("id=\"%1\"").arg(anchor)));
    CHECK(page.contains(QStringLiteral("href=\"%1\"").arg(address)));
    CHECK_FALSE(page.contains(QStringLiteral("github. com")));
}

// I-62: a figure drawn as paths becomes a picture where it stood, and its own words leave the text. Its control: the
// caption beneath it, which is text, stays text.
TEST_CASE("flowexport I-62: a figure of paths is placed as a picture and its words leave the text", "[flowexport][S8-I-62]")
{
    auto opened = openCorpus("export/paper.pdf");
    const QJsonObject figure = readLabel("export-paper").value(QStringLiteral("figure")).toObject();
    const QJsonArray box = figure.value(QStringLiteral("box")).toArray();
    std::vector<core::FlowPage> read = readPages(*opened, {1});
    REQUIRE(read.front().model != nullptr);
    CHECK_FALSE(read.front().model->drawings().empty());
    const std::vector<core::PdfRect> found = core::FlowBuilder::figuresOf(read.front());
    REQUIRE(found.size() == 1);
    // What is DRAWN, not the form's declared box: inside the box, and holding every path -- the axes from (30, 20) to
    // (390, 250) of the form's space, which stands at the box's lower left (`make-export.py`'s `paper`).
    const double x0 = box[0].toDouble();
    const double y0 = box[1].toDouble();
    CHECK(found.front().left() >= x0 - 1.0);
    CHECK(found.front().bottom() >= y0 - 1.0);
    CHECK(found.front().right() <= box[2].toDouble() + 1.0);
    CHECK(found.front().top() <= box[3].toDouble() + 1.0);
    CHECK(found.front().left() <= x0 + 30.0);
    CHECK(found.front().bottom() <= y0 + 20.0);
    CHECK(found.front().right() >= x0 + 390.0);
    CHECK(found.front().top() >= y0 + 250.0);
    // No figure on a page of text and a JPEG: the scan is a picture already, and nothing else is drawn.
    CHECK(core::FlowBuilder::figuresOf(readPages(*opened, {2}).front()).empty());

    std::string html;
    const auto report = exportInMemory(*opened, {1}, core::FlowFormat::Html, html);
    REQUIRE(report);
    CHECK(report.value().figures == 1);
    CHECK(report.value().pictures == 1);
    const QString page = QString::fromStdString(html);
    CHECK(page.contains(QStringLiteral("<img")));
    CHECK_FALSE(page.contains(QStringLiteral("Accuracy")));
    CHECK(page.contains(QStringLiteral("Figure 1: accuracy by epoch")));
}

// I-63: words set invisibly over a scan are read as invisible, and a slide keeps them as text nobody sees -- in RawPage's
// reading of the page, the flow; in PowerPoint's, a run filled at no opacity. Its control: the visible heading's runs
// are not.
TEST_CASE("flowexport I-63: a scan's invisible words stay invisible on a slide", "[flowexport][S8-I-63]")
{
    auto opened = openCorpus("export/paper.pdf");
    const QString words = readLabel("export-paper").value(QStringLiteral("invisible")).toObject().value(QStringLiteral("text")).toString();
    std::vector<core::FlowPage> read = readPages(*opened, {2});
    REQUIRE(read.front().model != nullptr);
    QString invisible;
    for (const core::text::TextChar& c : read.front().model->chars())
        if (c.isInvisible()) invisible += QString::fromUcs4(&c.codepoint, 1);
    CHECK(invisible.remove(QLatin1Char(' ')) == QString(words).remove(QLatin1Char(' ')));
    const core::FlowDocument flow = core::FlowBuilder::build(read, QStringLiteral("paper"));
    bool hidden = false;
    bool shown = false;
    for (const core::FlowLayoutPage& page : flow.layout)
        for (const core::FlowLine& line : page.lines)
            for (const core::FlowPiece& piece : line.pieces) {
                if (piece.text.contains(QStringLiteral("scanner"))) hidden = piece.invisible;
                if (piece.text.contains(QStringLiteral("Results"))) shown = !piece.invisible;
            }
    CHECK(hidden);
    CHECK(shown);
    const core::OpcPackage deck = core::PptxWriter::package(flow);
    const std::string* slide = deck.part(QStringLiteral("ppt/slides/slide1.xml"));
    REQUIRE(slide != nullptr);
    CHECK(QString::fromStdString(*slide).contains(QStringLiteral("<a:alpha val=\"0\"/>")));
}

// I-56 AND I-61: a slide's white title on its blue bar. PowerPoint keeps the title's colour over the page's own picture;
// Word, which has no picture behind, keeps it only with the bar's colour as the paragraph's shading -- both or neither.
TEST_CASE("flowexport I-56 I-61: a white title on a coloured bar keeps both its colour and the bar", "[flowexport][S8-I-56][S8-I-61]")
{
    auto opened = openCorpus("export/slides.pdf");
    const core::FlowDocument flow = core::FlowBuilder::build(readPages(*opened, {0}), QStringLiteral("slides"));
    const core::FlowBlock* title = blockStarting(flow, QStringLiteral("Getting documents out"));
    REQUIRE(title != nullptr);
    REQUIRE(title->shading.has_value());
    // `0.12 0.2 0.38 rg`, to the nearest of 255.
    CHECK(*title->shading == 0xFF1F3361u);
    REQUIRE_FALSE(title->runs.empty());
    CHECK(title->runs.front().colour == 0xFFFFFFFFu);
    // Control: a bullet beneath, on the white page, is black and unshaded.
    const core::FlowBlock* bullet = nullptr;
    for (const core::FlowBlock& block : flow.blocks)
        if (block.kind == core::FlowKind::ListItem) bullet = bullet ? bullet : &block;
    REQUIRE(bullet != nullptr);
    CHECK_FALSE(bullet->shading.has_value());
    CHECK(bullet->runs.front().colour == 0xFF000000u);

    const core::OpcPackage deck = core::PptxWriter::package(flow);
    const QString slide = QString::fromStdString(*deck.part(QStringLiteral("ppt/slides/slide1.xml")));
    CHECK(slide.contains(QStringLiteral("<a:srgbClr val=\"FFFFFF\"")));
    const core::OpcPackage document = core::DocxWriter::package(flow);
    const QString body = QString::fromStdString(*document.part(QStringLiteral("word/document.xml")));
    CHECK(body.contains(QStringLiteral("w:fill=\"1F3361\"")));
    CHECK(body.contains(QStringLiteral("<w:color w:val=\"FFFFFF\"/>")));
}
