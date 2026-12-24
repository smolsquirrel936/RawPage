// tst_comparisonreport -- Stage 8 T18, decision D8-30 (`Stage8-SaveExport-Plan.md` §3.8): the comparison's two documents
// made from `corpus/compare/` and READ BACK -- guide case A-99 (`Stage8-SaveExport-Testing-Guide.md` §5.20).
//
// THE ORACLE IS THE GENERATOR'S LABELS AND THE ENGINE, never the plan: each pair is compared as the window compares it
// (the shipped backend's text and rasters, `DocumentComparer`), the report planned and drawn through the NEWER document's
// snapshot as the window draws it (`IDocumentBackend::assemblySource`, `AssemblySource::report`), and the bytes opened
// again by the shipped backend. Then, for every change `corpus/make-compare.py` recorded:
//   * THE SUMMARY: its words -- the label's, not the comparer's -- are in the text PDFium EXTRACTS from the summary sheets;
//   * THE REPORT: an annotation by *RawPage comparison* on the sheet of the newer page the label puts the change on, read by
//     the first-party annotation reader the Comments pane lists from -- a highlight whose quadrilaterals hold, in what PDFium
//     extracts, the label's new words; a note whose point is where the label's deleted words stood (the newer words after
//     it follow those words in the OLDER page's text); a box the size the label's image move makes; a box round a page
//     inserted; a note for a page deleted, on the page after it -- and each highlight's own colour DRAWN by PDFium there;
//   * THE LINKS: the summary row that holds the label's words links to the sheet that holds its mark, at the mark;
//   * NONE INVENTED: one annotation per difference, and at *text only* `tst_comparecorpus` holds every difference to a label.
// Every report is kept in `RAWPAGE_WRITTEN_DIR` for `qpdf --check` (`tests/gates/check-qpdf.py`, by hand).
//
// Stage 8c T8 (`Stage8c-Scripts-Plan.md` D8c-8) adds 8c-A-31 at the end: a report whose changed words are Greek and Arabic,
// this machine's faces lent, read back as written.
//
// WHAT IT DOES NOT COVER (convention 19): the window -- `compare.showReport`, the tab, the inputs untouched
// (`tst_comparisonreportproduct`); what the sheets look like (nothing golden: M-10 is a person's reading); whether the
// comparison is right (`tst_comparecorpus`); Acrobat's comment list (M-10).

#include <catch2/catch_test_macros.hpp>

#include "TextOracle.h"
#include "WindowsFaces.h"
#include "core/backend.h"
#include "core/doc/Assembly.h"
#include "core/doc/Document.h"
#include "core/doc/Page.h"
#include "core/doc/PageTree.h"
#include "core/render/RenderRequest.h"
#include "core/text/ComparisonReport.h"
#include "core/text/DocumentComparer.h"
#include "core/doc/Revision.h"
#include "core/text/TextSelection.h"
#include "pdf/DocumentBackendImpl.h"

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QStringList>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <iostream>
#include <memory>
#include <string>
#include <vector>

using namespace rawpage;
using namespace rawpage::test_oracle;
using core::AnnotationSubtype;
using core::text::CompareDocument;
using core::text::CompareOptions;
using core::text::ComparePage;
using core::text::CompareSensitivity;
using core::text::CompareSide;
using core::text::ComparisonReportKind;
using core::text::ComparisonResult;
using core::text::Difference;
using core::text::DifferenceKind;
using core::text::DocumentComparer;
using core::text::PageReading;

namespace {

constexpr double kImageWidth = 160.0;    // `corpus/make-compare.py`'s IMAGE_W x IMAGE_H
constexpr double kImageHeight = 90.0;

QString bare(const QString& text)
{
    static const QRegularExpression space(QStringLiteral("\\s+"));
    return QString(text).remove(space);
}

QString joined(const QJsonValue& words)
{
    if (words.isString()) return words.toString();
    QStringList out;
    for (const QJsonValue w : words.toArray()) out << w.toString();
    return out.join(QLatin1Char(' '));
}

// ONE DOCUMENT AS THE ENGINE GIVES IT: its pages read, and each drawn at 72 dpi (tst_comparecorpus's way).
struct Side {
    std::unique_ptr<Opened> opened;
    CompareDocument pages;
    std::vector<core::text::ComparisonReportPage> shown;

    std::optional<core::RasterImage> raster(int index) const
    {
        const core::Page& page = opened->page(index);
        const core::PdfSize display = page.displaySize();
        core::render::RenderRequest request;
        request.document = opened->handle;
        request.pageIndex = index;
        request.deviceScale = 1.0;
        request.revision = core::Revision::initial();
        request.tile = core::render::TileRect{0, 0, static_cast<int>(std::ceil(display.width)), static_cast<int>(std::ceil(display.height))};
        auto image = opened->backend.rasterizer(opened->handle)->raster(request);
        if (!image) return std::nullopt;
        return std::move(image).value();
    }
    QString pageText(int index) const
    {
        const PageTextModel model = extract(*opened, index);
        QString out;
        for (const TextChar& c : model.chars()) out += QString::fromUcs4(&c.codepoint, 1);
        return bare(out);
    }
};

Side load(const std::string& relative)
{
    Side side;
    side.opened = openCorpus(relative);
    for (int i = 0; i < side.opened->pageCount(); ++i) {
        ComparePage page;
        page.reading = PageReading::build(std::make_shared<const core::text::PageTextModel>(extract(*side.opened, i)));
        page.cropBox = side.opened->page(i).cropBox();
        page.rotation = side.opened->page(i).rotation();
        side.shown.push_back(core::text::ComparisonReportPage{page.cropBox, static_cast<int>(page.rotation)});
        side.pages.push_back(std::move(page));
    }
    return side;
}

core::text::ComparisonReportWords words()
{
    core::text::ComparisonReportWords w;
    w.title = QStringLiteral("Comparison of the pair");
    w.older = QStringLiteral("Older: %1");
    w.newer = QStringLiteral("Newer: %1");
    w.row = QStringLiteral("%1. %2 pages %3");
    w.more = QStringLiteral("(%1 more words)");
    w.undrawable = QStringLiteral("%1 characters shown as code points");
    w.author = QStringLiteral("RawPage comparison");
    w.counts = [](const std::vector<Difference>& all) { return QStringLiteral("%1 differences").arg(all.size()); };
    w.kind = [](const Difference& d) { return QStringLiteral("kind%1").arg(static_cast<int>(d.kind)); };
    w.pages = [](const Difference& d) { return QStringLiteral("%1 to %2").arg(d.basePage + 1).arg(d.revisedPage + 1); };
    w.words = [](const Difference& d) {
        if (!d.before.isEmpty() && !d.after.isEmpty()) return d.before + QStringLiteral(" becomes ") + d.after;
        return d.after.isEmpty() ? d.before : d.after;
    };
    return w;
}

// THE GENERATOR'S RECORDS, each with the base page it is on and the revised page that base page became (tst_comparecorpus's
// reading of `make-compare.py`'s `apply()`: a record's `page` is in the numbering of the moment it was made).
struct Record {
    QJsonObject change;
    QString kind;
    int base = -1;
    int revised = -1;
};

std::vector<Record> recordsOf(const QJsonObject& pair, int basePages, std::vector<int>* finalOrder = nullptr)
{
    std::vector<int> current;
    for (int i = 0; i < basePages; ++i) current.push_back(i);
    std::vector<Record> out;
    for (const QJsonValue value : pair.value(QStringLiteral("changes")).toArray()) {
        Record r;
        r.change = value.toObject();
        r.kind = r.change.value(QStringLiteral("kind")).toString();
        if (r.change.contains(QStringLiteral("page"))) r.base = current[static_cast<std::size_t>(r.change.value(QStringLiteral("page")).toInt())];
        const int at = r.change.value(QStringLiteral("at")).toInt();
        if (r.kind == QStringLiteral("page-insert")) current.insert(current.begin() + at, -1);
        else if (r.kind == QStringLiteral("page-delete")) {
            r.base = current[static_cast<std::size_t>(at)];
            current.erase(current.begin() + at);
        } else if (r.kind == QStringLiteral("page-order")) {
            std::vector<int> reordered;
            for (const QJsonValue to : r.change.value(QStringLiteral("order")).toArray()) reordered.push_back(current[static_cast<std::size_t>(to.toInt())]);
            current = reordered;
        }
        out.push_back(std::move(r));
    }
    if (finalOrder != nullptr) *finalOrder = current;
    for (Record& r : out) {
        if (r.kind == QStringLiteral("page-insert")) r.revised = static_cast<int>(std::find(current.begin(), current.end(), -1) - current.begin());
        else if (r.base >= 0) {
            const auto it = std::find(current.begin(), current.end(), r.base);
            r.revised = it == current.end() ? -1 : static_cast<int>(it - current.begin());
        }
    }
    return out;
}

// THE REPORT, opened again by the shipped backend: PDFium's text and raster, the first-party annotation reader's comments.
struct Read {
    pdf::DocumentBackendImpl& backend;
    core::DocumentHandle handle;
    core::Document document;
    std::vector<PageTextModel> text;

    Read(pdf::DocumentBackendImpl& b, core::DocumentHandle h) : backend(b), handle(h)
    {
        REQUIRE(document.hydrate(backend, handle));
        const int count = backend.pages(handle)->count();
        for (int s = 0; s < count; ++s) {
            core::ITextExtractor* extractor = backend.textExtractor(handle);
            REQUIRE(extractor != nullptr);
            PageTextModel model;
            REQUIRE(extractor->extractPage(handle, s, model));
            text.push_back(std::move(model));
        }
    }
    QString sheetText(int sheet) const
    {
        QString out;
        for (const TextChar& c : text[static_cast<std::size_t>(sheet)].chars()) out += QString::fromUcs4(&c.codepoint, 1);
        return bare(out);
    }
    // The characters whose box's middle is inside one of `quads` (8 numbers each) -- what a highlight covers.
    QString textInQuads(int sheet, const std::vector<double>& quads) const
    {
        QString out;
        for (const TextChar& c : text[static_cast<std::size_t>(sheet)].chars()) {
            const double x = c.box.left() + c.box.size.width / 2.0, y = c.box.bottom() + c.box.size.height / 2.0;
            for (std::size_t q = 0; q + 8 <= quads.size(); q += 8) {
                const double left = std::min({quads[q], quads[q + 2], quads[q + 4], quads[q + 6]});
                const double right = std::max({quads[q], quads[q + 2], quads[q + 4], quads[q + 6]});
                const double bottom = std::min({quads[q + 1], quads[q + 3], quads[q + 5], quads[q + 7]});
                const double top = std::max({quads[q + 1], quads[q + 3], quads[q + 5], quads[q + 7]});
                if (x >= left && x <= right && y >= bottom && y <= top) {
                    out += QString::fromUcs4(&c.codepoint, 1);
                    break;
                }
            }
        }
        return bare(out);
    }
    // THE SHEET'S TEXT FROM THE CHARACTER AT `point` ON, in reading order: the first character whose box holds the point's
    // x within 2 pt of its left edge and whose line holds the point's height.
    QString textFrom(int sheet, core::PdfPoint point) const
    {
        const auto& chars = text[static_cast<std::size_t>(sheet)].chars();
        for (std::size_t i = 0; i < chars.size(); ++i) {
            const PdfRect& b = chars[i].box;
            if (std::fabs(b.left() - point.x) <= 2.0 && point.y >= b.bottom() - 2.0 && point.y <= b.top() + 2.0) {
                QString out;
                for (std::size_t k = i; k < chars.size() && out.size() < 60; ++k) out += QString::fromUcs4(&chars[k].codepoint, 1);
                return bare(out);
            }
        }
        return {};
    }
    std::vector<const core::Annotation*> marksOn(int sheet) const
    {
        std::vector<const core::Annotation*> out;
        for (const core::Annotation& a : document.annotations().all())
            if (a.page == sheet && a.subtype != AnnotationSubtype::Link) out.push_back(&a);
        return out;
    }
    std::vector<const core::Annotation*> links() const
    {
        std::vector<const core::Annotation*> out;
        for (const core::Annotation& a : document.annotations().all())
            if (a.subtype == AnnotationSubtype::Link) out.push_back(&a);
        return out;
    }
    core::RasterImage raster(int sheet) const
    {
        const core::Page* page = backend.pages(handle)->at(sheet);
        REQUIRE(page != nullptr);
        const core::PdfSize size = page->displaySize();
        core::render::RenderRequest request;
        request.document = handle;
        request.pageIndex = sheet;
        request.deviceScale = 1.0;
        request.revision = core::Revision::initial();
        request.flags = core::render::RenderFlags::Annotations;
        request.tile = core::render::TileRect{0, 0, static_cast<int>(std::ceil(size.width)), static_cast<int>(std::ceil(size.height))};
        auto image = backend.rasterizer(handle)->raster(request);
        REQUIRE(image);
        return image.value();
    }
};

// A pixel inside `rect` (sheet points, y up) tinted as `colour` multiplies white: its blue and red differ as the colour's do.
bool tinted(const core::RasterImage& image, double sheetHeight, const PdfRect& rect, const core::ReportColour& colour)
{
    const int wantSign = colour[2] > colour[0] + 0.2 ? 1 : colour[0] > colour[2] + 0.2 ? -1 : 0;
    for (int y = static_cast<int>(sheetHeight - rect.top()) + 1; y < static_cast<int>(sheetHeight - rect.bottom()); ++y)
        for (int x = static_cast<int>(rect.left()) + 1; x < static_cast<int>(rect.right()); ++x) {
            if (x < 0 || y < 0 || x >= image.width || y >= image.height) continue;
            const auto* p = reinterpret_cast<const unsigned char*>(image.pixels.constData()) + static_cast<qsizetype>(y) * image.bytesPerLine + x * 4;
            const int b = p[0], r = p[2];
            if (wantSign > 0 && b - r >= 40) return true;
            if (wantSign < 0 && r - b >= 40) return true;
            if (wantSign == 0 && std::abs(r - b) < 40 && (r < 250 || b < 250)) return true;
        }
    return false;
}

struct Made {
    core::text::ComparisonReportPlan plan;
    core::DocumentHandle report;
};

Made makeReport(const std::string& name, const Side& base, const Side& revised, const ComparisonResult& result, ComparisonReportKind kind)
{
    core::text::ComparisonReportOptions options;
    options.kind = kind;
    options.olderPath = corpusPath(base.opened->file);
    options.newerPath = corpusPath(revised.opened->file);
    options.utcNow = 1'800'000'000;
    auto plan = core::text::planComparisonReport(result.differences, result.pages, base.shown, revised.shown, options, words());
    REQUIRE(plan);
    auto snapshot = revised.opened->backend.assemblySource(revised.opened->handle);
    REQUIRE(snapshot);
    auto report = snapshot.value()->report(plan.value().report);
    INFO((report ? std::string() : std::string(report.error().messageKey.data()) + " " + report.error().context.toStdString()));
    REQUIRE(report);
    CHECK(report.value().annotationsWritten == (kind == ComparisonReportKind::Annotated ? static_cast<int>(result.differences.size()) : 0));
    CHECK(report.value().linksWritten == static_cast<int>(result.differences.size()));
    // KEPT, for `qpdf --check` by hand.
    const QString dir = QStringLiteral(RAWPAGE_WRITTEN_DIR);
    QDir().mkpath(dir);
    QFile file(QDir(dir).filePath(QStringLiteral("comparison-%1-%2.pdf")
                                      .arg(QString::fromStdString(name), kind == ComparisonReportKind::Annotated ? QStringLiteral("annotated")
                                                                                                                 : QStringLiteral("summary"))));
    REQUIRE(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
    file.write(report.value().bytes);
    file.close();
    auto opened = revised.opened->backend.openBytes(report.value().bytes, QStringLiteral("Untitled"), nullptr, core::BytesOrigin::Assembly);
    REQUIRE(opened);
    REQUIRE(revised.opened->backend.pages(opened.value())->count() == static_cast<int>(plan.value().report.sheets.size()));
    return Made{std::move(plan).value(), opened.value()};
}

const std::vector<std::string>& pairs()
{
    static const std::vector<std::string> kPairs = {"word-inserted",   "word-deleted", "word-replaced",   "paragraph-moved",
                                                    "image-moved",     "page-inserted", "page-deleted",   "pages-reordered",
                                                    "header-changed",  "page-numbers-shifted", "whitespace-only", "report",
                                                    "identical"};
    return kPairs;
}

} // namespace

TEST_CASE("comparison report every labelled change is in the summary and marked on its page in the report",
          "[comparisonreportcorpus][A-99]")
{
    int changes = 0, marks = 0, followed = 0;
    for (const std::string& name : pairs()) {
        INFO("pair " << name);
        QFile labels(corpusPath("compare/" + name + ".expected.json"));
        REQUIRE(labels.open(QIODevice::ReadOnly));
        const QJsonObject pair = QJsonDocument::fromJson(labels.readAll()).object();
        const Side base = load(pair.value(QStringLiteral("base")).toString().toStdString());
        const Side revised = load(pair.value(QStringLiteral("revised")).toString().toStdString());
        std::vector<int> order;   // the base page at each newer position, -1 for one inserted
        const std::vector<Record> records = recordsOf(pair, static_cast<int>(base.pages.size()), &order);

        // COMPARED AS THE GRADING DOES (tst_comparecorpus): page numbers ignored but where they are the change; appearance
        // only where an image moved, so every difference at text only is a label's.
        CompareOptions options;
        options.ignorePageNumbers = std::none_of(records.begin(), records.end(), [](const Record& r) { return r.kind == QStringLiteral("page-numbers"); });
        options.sensitivity = std::any_of(records.begin(), records.end(), [](const Record& r) { return r.kind == QStringLiteral("image-move"); })
                                  ? CompareSensitivity::Appearance
                                  : CompareSensitivity::TextOnly;
        const ComparisonResult result = DocumentComparer::compare(
            base.pages, revised.pages, options, [&](CompareSide side, int page) { return side == CompareSide::Base ? base.raster(page) : revised.raster(page); });

        const Made made = makeReport(name, base, revised, result, ComparisonReportKind::Annotated);
        const Read read(revised.opened->backend, made.report);
        const int s0 = made.plan.summarySheets;
        QString summary;
        for (int s = 0; s < s0; ++s) summary += read.sheetText(s);
        CHECK(summary.contains(bare(QStringLiteral("%1 differences").arg(result.differences.size()))));

        // NONE INVENTED: one mark per difference, all ours, on the newer pages' sheets.
        int ours = 0;
        for (int s = 0; s < static_cast<int>(read.text.size()); ++s)
            for (const core::Annotation* a : read.marksOn(s)) {
                CHECK(a->author == QStringLiteral("RawPage comparison"));
                CHECK(s >= s0);
                CHECK(a->hasAppearance);
                ++ours;
            }
        CHECK(ours == static_cast<int>(result.differences.size()));
        if (name == "identical") CHECK(ours == 0);

        // EVERY RECORD.
        for (const Record& r : records) {
            INFO("record " << r.kind.toStdString() << " base " << r.base << " revised " << r.revised);
            ++changes;
            const int sheet = r.revised >= 0 ? s0 + r.revised : -1;
            const QString before = joined(r.change.value(QStringLiteral("before")));
            const QString after = joined(r.change.value(QStringLiteral("after")));
            const auto highlightHolding = [&](int on, const QString& words) -> const core::Annotation* {
                for (const core::Annotation* a : read.marksOn(on))
                    if (a->subtype == AnnotationSubtype::Highlight && read.textInQuads(on, a->quadPoints).contains(bare(words))) return a;
                return nullptr;
            };
            const auto drawn = [&](int on, const core::Annotation& a, DifferenceKind kind) {
                const core::RasterImage image = read.raster(on);
                CHECK(tinted(image, read.backend.pages(made.report)->at(on)->displaySize().height, a.rect, core::text::comparisonColour(kind)));
            };
            if (r.kind == QStringLiteral("insert") || r.kind == QStringLiteral("replace") || r.kind == QStringLiteral("table-cell")
                || r.kind == QStringLiteral("move")) {
                const QString words = r.kind == QStringLiteral("move") ? joined(r.change.value(QStringLiteral("words"))) : after;
                // A ROW SHOWS ITS FIRST 60 WORDS (`ComparisonReportOptions::maxWords`) and the count of the rest.
                const QStringList all = words.split(QLatin1Char(' '), Qt::SkipEmptyParts);
                const QString shown = QStringList(all.mid(0, 60)).join(QLatin1Char(' '));
                CHECK(summary.contains(bare(shown)));
                // ... the rest counted: a move's row holds its words twice, before and after, as the pane's does.
                if (all.size() > 60) CHECK(summary.contains(QStringLiteral("morewords)")));
                if (!before.isEmpty()) CHECK(summary.contains(bare(before)));
                REQUIRE(sheet >= s0);
                const core::Annotation* a = highlightHolding(sheet, words);
                CHECK(a != nullptr);
                if (a == nullptr) continue;
                ++marks;
                drawn(sheet, *a, r.kind == QStringLiteral("insert") ? DifferenceKind::Insert
                                 : r.kind == QStringLiteral("move") ? DifferenceKind::Move
                                                                    : DifferenceKind::Replace);
                // THE LINK of the row that holds THESE words -- the row's own, as `words()` writes it -- lands on this sheet,
                // just above this mark.
                const QString row = before.isEmpty() ? words : before + QStringLiteral(" becomes ") + words;
                const QString rowStart = bare(QStringList(row.split(QLatin1Char(' '), Qt::SkipEmptyParts).mid(0, 12)).join(QLatin1Char(' ')));
                bool landed = false;
                for (const core::Annotation* link : read.links()) {
                    if (link->page >= s0) continue;
                    if (!read.textInQuads(link->page, {link->rect.left(), link->rect.top(), link->rect.right(), link->rect.top(), link->rect.left(),
                                                        link->rect.bottom(), link->rect.right(), link->rect.bottom()})
                             .contains(rowStart))
                        continue;
                    CHECK(link->action.kind == core::OutlineAction::Kind::GoTo);
                    CHECK(link->action.destination.pageIndex == sheet);
                    CHECK(link->action.destination.y >= a->rect.top() - 4.0);
                    CHECK(link->action.destination.y <= a->rect.top() + 30.0);
                    landed = true;
                }
                CHECK(landed);
                if (landed) ++followed;
            } else if (r.kind == QStringLiteral("delete")) {
                CHECK(summary.contains(bare(before)));
                REQUIRE(sheet >= s0);
                const core::Annotation* note = nullptr;
                for (const core::Annotation* a : read.marksOn(sheet))
                    if (a->subtype == AnnotationSubtype::Text && a->contents.contains(before)) note = a;
                REQUIRE(note != nullptr);
                ++marks;
                // WHERE THE WORDS STOOD: the newer text from the note's point on, after the deleted words, is in the OLDER page.
                const QString following = read.textFrom(sheet, core::PdfPoint{note->rect.left() + 10.0, note->rect.bottom() - 4.0});
                INFO("following " << following.toStdString());
                REQUIRE(following.size() >= 8);
                CHECK(base.pageText(r.base).contains(bare(before) + following.left(20)));
            } else if (r.kind == QStringLiteral("image-move")) {
                REQUIRE(sheet >= s0);
                // THE OLD AND THE NEW PLACE, which the comparer may report as two: every box on the sheet together spans the
                // image's width and the distance it moved, and its height (tst_comparecorpus's reading), each grown 2 pt.
                double left = 1e9, right = -1e9, bottom = 1e9, top = -1e9;
                int boxes = 0;
                for (const core::Annotation* a : read.marksOn(sheet)) {
                    // An APPEARANCE change's box: its subject is the kind's word (a layout shift is a box too).
                    if (a->subtype != AnnotationSubtype::Square || a->subject != QStringLiteral("kind%1").arg(static_cast<int>(DifferenceKind::Appearance)))
                        continue;
                    left = std::min(left, a->rect.left());
                    right = std::max(right, a->rect.right());
                    bottom = std::min(bottom, a->rect.bottom());
                    top = std::max(top, a->rect.top());
                    drawn(sheet, *a, DifferenceKind::Appearance);
                    ++boxes;
                }
                REQUIRE(boxes >= 1);
                ++marks;
                const double moved = std::abs(r.change.value(QStringLiteral("after")).toDouble() - r.change.value(QStringLiteral("before")).toDouble());
                CHECK(std::abs((right - left) - (kImageWidth + moved + 4.0)) < 12.0);
                CHECK(std::abs((top - bottom) - (kImageHeight + 4.0)) < 12.0);
            } else if (r.kind == QStringLiteral("page-insert")) {
                REQUIRE(sheet >= s0);
                const core::Annotation* box = nullptr;
                for (const core::Annotation* a : read.marksOn(sheet))
                    if (a->subtype == AnnotationSubtype::Square) box = a;
                REQUIRE(box != nullptr);
                ++marks;
                const core::PdfSize size = read.backend.pages(made.report)->at(sheet)->displaySize();
                CHECK(box->rect.size.width > size.width - 20.0);
                CHECK(box->rect.size.height > size.height - 20.0);
            } else if (r.kind == QStringLiteral("page-delete")) {
                // On the newer page that FOLLOWS where it was: the next older page that survived, where the LABELS put it.
                int following = -1;
                for (int b = r.base + 1; b < static_cast<int>(base.pages.size()) && following < 0; ++b) {
                    const auto it = std::find(order.begin(), order.end(), b);
                    if (it != order.end()) following = static_cast<int>(it - order.begin());
                }
                REQUIRE(following >= 0);
                const core::Annotation* note = nullptr;
                for (const core::Annotation* a : read.marksOn(s0 + following))
                    if (a->subtype == AnnotationSubtype::Text) note = a;
                CHECK(note != nullptr);
                if (note != nullptr) ++marks;
            } else if (r.kind == QStringLiteral("page-order")) {
                int notes = 0;
                for (int s = s0; s < static_cast<int>(read.text.size()); ++s)
                    for (const core::Annotation* a : read.marksOn(s))
                        if (a->subtype == AnnotationSubtype::Text) ++notes;
                CHECK(notes >= 1);
                if (notes >= 1) ++marks;
            } else if (r.kind == QStringLiteral("header") || r.kind == QStringLiteral("footer-date")) {
                // On every newer page THAT HAS A COUNTERPART (tst_comparecorpus's reading): a highlight over the added header
                // words, or the footer's new date. An inserted page has nothing to differ from.
                QString words = after;
                if (r.kind == QStringLiteral("header") && words.startsWith(before)) words = words.mid(before.size()).trimmed();
                for (int n = 0; n < static_cast<int>(revised.pages.size()); ++n) {
                    if (order[static_cast<std::size_t>(n)] < 0) continue;
                    INFO("newer page " << n);
                    CHECK(highlightHolding(s0 + n, words) != nullptr);
                }
                ++marks;
            } else if (r.kind == QStringLiteral("page-numbers")) {
                const int to = r.change.value(QStringLiteral("after")).toInt();
                for (int n = 0; n < static_cast<int>(revised.pages.size()); ++n) {
                    if (order[static_cast<std::size_t>(n)] < 0) continue;
                    INFO("newer page " << n);
                    CHECK(highlightHolding(s0 + n, QString::number(n + 1 + to)) != nullptr);
                }
                ++marks;
            } else if (r.kind == QStringLiteral("whitespace")) {
                const int doubled = static_cast<int>(r.change.value(QStringLiteral("doubleAfter")).toArray().size());
                int highlights = 0;
                for (const core::Annotation* a : read.marksOn(sheet))
                    if (a->subtype == AnnotationSubtype::Highlight) ++highlights;
                CHECK(highlights == doubled);
                ++marks;
            } else {
                FAIL("a record kind this case does not grade: " << r.kind.toStdString());
            }
        }
        (void)revised.opened->backend.close(made.report);
    }
    std::printf("A-99 comparison report: %d labelled changes, %d marked where the label says, %d rows linked to their mark\n", changes,
                marks, followed);
    CHECK(marks == changes);
}

TEST_CASE("comparison report a summary on its own links each row into the compared file", "[comparisonreportcorpus][A-99]")
{
    const Side base = load("compare/base.pdf");
    const Side revised = load("compare/page-deleted.pdf");
    CompareOptions options;
    options.ignorePageNumbers = true;
    const ComparisonResult result = DocumentComparer::compare(base.pages, revised.pages, options);
    REQUIRE_FALSE(result.differences.empty());
    const Made made = makeReport("page-deleted", base, revised, result, ComparisonReportKind::Summary);
    const Read read(revised.opened->backend, made.report);
    CHECK(static_cast<int>(read.text.size()) == made.plan.summarySheets);
    int remote = 0;
    for (const core::Annotation* link : read.links()) {
        CHECK(link->action.kind == core::OutlineAction::Kind::GoToRemote);
        // A page deleted lives only in the OLDER file: the link goes there, to that page.
        CHECK(QDir::cleanPath(link->action.file) == QDir::cleanPath(corpusPath("compare/base.pdf")));
        CHECK(link->action.destination.pageIndex == 1);
        ++remote;
    }
    CHECK(remote == static_cast<int>(result.differences.size()));
    for (int s = 0; s < static_cast<int>(read.text.size()); ++s) CHECK(read.marksOn(s).empty());
    (void)revised.opened->backend.close(made.report);
}

TEST_CASE("comparison report leaves both compared files as they were", "[comparisonreportcorpus][A-100]")
{
    // The bytes of both files before and after making both documents -- the window's half is `tst_comparisonreportproduct`.
    const auto bytesOf = [](const std::string& relative) {
        QFile file(corpusPath(relative));
        REQUIRE(file.open(QIODevice::ReadOnly));
        return file.readAll();
    };
    const QByteArray olderBefore = bytesOf("compare/report-v1.pdf");
    const QByteArray newerBefore = bytesOf("compare/report-v2.pdf");
    {
        const Side base = load("compare/report-v1.pdf");
        const Side revised = load("compare/report-v2.pdf");
        const ComparisonResult result = DocumentComparer::compare(base.pages, revised.pages, CompareOptions{});
        for (const ComparisonReportKind kind : {ComparisonReportKind::Annotated, ComparisonReportKind::Summary}) {
            const Made made = makeReport("report-v1-v2", base, revised, result, kind);
            (void)revised.opened->backend.close(made.report);
        }
    }
    CHECK(bytesOf("compare/report-v1.pdf") == olderBefore);
    CHECK(bytesOf("compare/report-v2.pdf") == newerBefore);
}

// =============================================================================================
// Stage 8c T8 -- a report in other scripts (guide `Stage8c-Scripts-Testing-Guide.md` §5.8)
// =============================================================================================

TEST_CASE("comparison report drawn in Greek and Arabic with faces lent", "[comparisonreportcorpus][8c-A-31]")
{
    // THE WORDS ARE SET ON THE COMPARER'S DIFFERENCES: `corpus/compare/` holds no pair in these scripts, so the pair whose
    // one word is replaced is compared and its words made Greek and Arabic. WHAT IT DOES NOT COVER (convention 19): the
    // comparer reading Greek or Arabic pages -- `tst_comparecorpus`' subject, in Latin only.
    const Side base = load("compare/base.pdf");
    const Side revised = load("compare/word-replaced.pdf");
    ComparisonResult result = DocumentComparer::compare(base.pages, revised.pages, CompareOptions{});
    REQUIRE_FALSE(result.differences.empty());
    const QString greek = QStringLiteral("Η πρόταση άλλαξε");
    const QString arabic = QStringLiteral("تم تغيير الجملة");
    for (Difference& d : result.differences) {
        d.before = greek;
        d.after = arabic;
    }
    core::text::ComparisonReportOptions options;
    options.olderPath = corpusPath(base.opened->file);
    options.newerPath = corpusPath(revised.opened->file);
    // THE CONTROL (convention 7): with no face lent, the plan replaces these words with their code points.
    auto unlent = core::text::planComparisonReport(result.differences, result.pages, base.shown, revised.shown, options, words());
    REQUIRE(unlent);
    CHECK(unlent.value().undrawable > 0);

    tests::LentWindowsFaces lent;
    auto plan = core::text::planComparisonReport(result.differences, result.pages, base.shown, revised.shown, options, words());
    REQUIRE(plan);
    CHECK(plan.value().undrawable == 0);
    const Made made = makeReport("8c-greek-arabic", base, revised, result, ComparisonReportKind::Annotated);
    const Read read(revised.opened->backend, made.report);
    QString summary;
    for (int s = 0; s < made.plan.summarySheets; ++s) summary += read.sheetText(s);
    CHECK_FALSE(summary.contains(QString::fromUtf8("\u2039U+")));
    CHECK(summary.contains(bare(greek)));
    CHECK(summary.contains(bare(arabic)));
    std::cout << "8c-A-31: " << result.differences.size() << " differences in Greek and Arabic, read back as written\n";
    (void)revised.opened->backend.close(made.report);
}
