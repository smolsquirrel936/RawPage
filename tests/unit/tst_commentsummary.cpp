// tst_commentsummary -- Stage 8 T17, decision D8-29 (`Stage8-SaveExport-Plan.md` §3.8): the comments summary's content, its
// four layouts and its CSV, pure, and the summary document built through `pdf/ops/ReportBuilder` and read back FIRST-PARTY
// -- guide cases A-94's planning half, A-95's geometry, A-96 and A-97's bytes (`Stage8-SaveExport-Testing-Guide.md` §5.19).
//
// The corpus is read as the product reads it (`AnnotationReader` over the walked pages), and the pane's query is the
// oracle for WHAT is in a summary; the labels -- `export-comments-many.json`, `annots-threads.json` -- are the oracle for
// the threads, the crowded page and the Cyrillic comment. Every summary built is kept in RAWPAGE_WRITTEN_DIR as
// `summary-*.pdf`, where `qpdf --check` reads it.
//
// WHAT IT DOES NOT COVER (convention 19): whether PDFium DRAWS the text, the lines and the placed pages where the plan put
// them -- `tst_summaryreport` (A-94's read-back, A-95's raster); the window's wiring and printing (`tst_summaryproduct`);
// what Excel does with the CSV (A-97's by-hand half, recorded in the guide).

#include <catch2/catch_test_macros.hpp>

#include "SaveSession.h"
#include "core/Csv.h"
#include "core/doc/AnnotationStore.h"
#include "core/doc/CommentSummary.h"
#include "core/doc/Report.h"
#include "core/settings/CommentingTypes.h"
#include "pdf/cos/FullWriter.h"
#include "pdf/cos/XrefRepair.h"
#include "pdf/cos/XrefTable.h"
#include "pdf/ops/AnnotationReader.h"
#include "pdf/ops/DocumentAssembler.h"
#include "pdf/ops/PageOps.h"

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>

#include <algorithm>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

using namespace rawpage;
using core::SummaryLayout;
using pdf::cos::CosObject;

namespace {

std::string bytesOf(const QByteArray& bytes) { return std::string(bytes.constData(), static_cast<std::size_t>(bytes.size())); }

// A corpus file as the product reads it: its pages, its comments.
struct Corpus {
    explicit Corpus(std::string_view relative) : bytes(bytesOf(tests::readAllBytes(tests::corpusFile(relative))))
    {
        auto opened = pdf::cos::openWithRepair(bytes);
        REQUIRE(opened);
        table.emplace(std::move(opened.value().table));
        auto walked = pdf::ops::PageOps::walk(*table);
        REQUIRE(walked);
        walk = std::move(walked).value();
        store = core::AnnotationStore::fromReading(pdf::ops::AnnotationReader::read(*table, walk));
        REQUIRE(store.status());
        for (const pdf::ops::PageEntry& entry : walk.pages) {
            const std::array<double, 4> box = entry.cropBox.value_or(entry.mediaBox.value_or(std::array<double, 4>{0, 0, 612, 792}));
            pages.push_back(core::SummaryPage{core::PdfRect{core::PdfPoint{std::min(box[0], box[2]), std::min(box[1], box[3])},
                                                            core::PdfSize{std::abs(box[2] - box[0]), std::abs(box[3] - box[1])}},
                                              entry.effectiveRotate()});
            rotations.push_back(entry.effectiveRotate());
        }
    }
    std::string bytes;
    std::optional<pdf::cos::XrefTable> table;
    pdf::ops::PageWalk walk;
    core::AnnotationStore store;
    std::vector<core::SummaryPage> pages;
    std::vector<int> rotations;
};

// Words a case can read back: every pattern a plain sentence with its arguments, no catalog.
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
    w.rowComment = QStringLiteral("comment");
    w.rowReply = QStringLiteral("reply");
    w.rowStatus = QStringLiteral("status");
    return w;
}

core::SummaryContent contentOf(const Corpus& corpus, const core::AnnotationStore::Filter& filter = {},
                               core::AnnotationStore::SortKey sort = core::AnnotationStore::SortKey::Page)
{
    return core::summaryContent(corpus.store, filter, sort, corpus.rotations, words());
}

core::SummaryPlan planOf(const Corpus& corpus, const core::SummaryContent& content, SummaryLayout layout)
{
    core::SummaryOptions options;
    options.layout = layout;
    auto plan = core::planSummary(content, corpus.pages, options, words());
    INFO((plan ? std::string() : std::string(plan.error().messageKey.data())));
    REQUIRE(plan);
    return std::move(plan).value();
}

// Whitespace of every kind made one space: a wrapped line break and a space read alike.
QString squeezed(const QString& text)
{
    static const QRegularExpression space(QStringLiteral("\\s+"));
    return QString(text).replace(space, QStringLiteral(" ")).trimmed();
}

// With no whitespace at all: a run of code points has no space, so a narrow column breaks it where it must, and a
// sentence wrapped there reads whole only so.
QString bare(const QString& text)
{
    static const QRegularExpression space(QStringLiteral("\\s+"));
    return QString(text).remove(space);
}

// Every text the plan draws on each sheet, joined -- lines with a space, so a wrapped sentence reads whole.
std::vector<QString> sheetTexts(const core::SummaryPlan& plan)
{
    std::vector<QString> out;
    for (const core::ReportSheet& sheet : plan.report.sheets) {
        QString joined;
        for (const core::ReportText& text : sheet.texts) joined += text.text + QLatin1Char(' ');
        out.push_back(squeezed(joined));
    }
    return out;
}

constexpr std::array<SummaryLayout, 4> kLayouts{SummaryLayout::Connectors, SummaryLayout::Separate, SummaryLayout::CommentsOnly,
                                                SummaryLayout::PagesNumbered};

// A minimal RFC 4180 reader: a field quoted or not, a doubled quote inside quotes, CRLF between rows.
std::vector<QStringList> readCsv(const QByteArray& bytes)
{
    QString text = QString::fromUtf8(bytes);
    if (text.startsWith(QChar(0xFEFF))) text.remove(0, 1);
    std::vector<QStringList> rows;
    QStringList row;
    QString field;
    bool quoted = false;
    for (qsizetype i = 0; i < text.size(); ++i) {
        const QChar c = text.at(i);
        if (quoted) {
            if (c == QLatin1Char('"')) {
                if (i + 1 < text.size() && text.at(i + 1) == QLatin1Char('"')) {
                    field += c;
                    ++i;
                } else {
                    quoted = false;
                }
            } else {
                field += c;
            }
        } else if (c == QLatin1Char('"')) {
            quoted = true;
        } else if (c == QLatin1Char(',')) {
            row << field;
            field.clear();
        } else if (c == QLatin1Char('\r') && i + 1 < text.size() && text.at(i + 1) == QLatin1Char('\n')) {
            row << field;
            field.clear();
            rows.push_back(row);
            row.clear();
            ++i;
        } else {
            field += c;
        }
    }
    if (!field.isEmpty() || !row.isEmpty()) {
        row << field;
        rows.push_back(row);
    }
    return rows;
}

QJsonObject label(const QString& name)
{
    QFile file(tests::corpusFile(("labels/" + name).toStdString()));
    REQUIRE(file.open(QIODevice::ReadOnly));
    return QJsonDocument::fromJson(file.readAll()).object();
}

void keep(const QByteArray& bytes, const QString& name)
{
    const QString dir = QStringLiteral(RAWPAGE_WRITTEN_DIR);
    QDir().mkpath(dir);
    QFile file(QDir(dir).filePath(name));
    REQUIRE(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
    REQUIRE(file.write(bytes) == bytes.size());
}

} // namespace

// =============================================================================================
// A-97 -- the CSV's cells (`core/Csv`), and Stage 8 guide I-51
// =============================================================================================

TEST_CASE("csv a cell a spreadsheet would run gets an apostrophe first and nothing else does", "[commentsummary][A-97][I-51]")
{
    for (const char* runs : {"=HYPERLINK(\"http://x\")", "+1", "-2", "@SUM(A1)", "\tx", "\rx", "="}) {
        INFO(runs);
        CHECK(core::csvInert(QString::fromUtf8(runs)) == QLatin1Char('\'') + QString::fromUtf8(runs));
    }
    for (const char* plain : {"", "a=1", "1-2", " =x", "'=x", "Проверено", "中文"}) {
        INFO(plain);
        CHECK(core::csvInert(QString::fromUtf8(plain)) == QString::fromUtf8(plain));
    }
    // Quoted as RFC 4180 says, after the apostrophe.
    CHECK(core::csvField(QStringLiteral("=A1,\"B\"")) == QByteArray("\"'=A1,\"\"B\"\"\""));
    CHECK(core::csvField(QStringLiteral("two\nlines")) == QByteArray("\"two\nlines\""));
    CHECK(core::csvRow({QStringLiteral("a"), QString(), QStringLiteral("c")}) == QByteArray("a,,c\r\n"));
    CHECK(core::kCsvByteOrderMark == QByteArray("\xEF\xBB\xBF"));
}

// =============================================================================================
// A-96 -- what cannot be drawn
// =============================================================================================

TEST_CASE("drawable text writes each character no face shows as its code point and counts it", "[commentsummary][A-96]")
{
    int replaced = 0;
    CHECK(core::drawableText(u"Проверено: см. раздел 4", &replaced)
          == QString::fromUtf8("‹U+041F›‹U+0440›‹U+043E›‹U+0432›‹U+0435›‹U+0440›‹U+0435›‹U+043D›‹U+043E›: ‹U+0441›‹U+043C›. "
                               "‹U+0440›‹U+0430›‹U+0437›‹U+0434›‹U+0435›‹U+043B› 4"));
    CHECK(replaced == 17);
    // What the faces draw is untouched and uncounted: Latin-1, the WinAnsi extras, and CJK.
    replaced = 0;
    CHECK(core::drawableText(u"Zoë Müller – “quoted” €5", &replaced) == QString::fromUtf8("Zoë Müller – “quoted” €5"));
    CHECK(core::drawableText(u"中文の確認", &replaced) == QString::fromUtf8("中文の確認"));
    CHECK(replaced == 0);
    // A tab is a space; a character beyond the BMP is one code point, not two halves.
    CHECK(core::drawableText(u"a\tb") == QStringLiteral("a b"));
    replaced = 0;
    CHECK(core::drawableText(QString::fromUtf8("ok \xF0\x9F\x98\x80"), &replaced) == QString::fromUtf8("ok ‹U+1F600›"));
    CHECK(replaced == 1);
}

// =============================================================================================
// A-94 -- what is in it: the pane's query, every thread whole
// =============================================================================================

TEST_CASE("summary content is the pane's query in its order with every thread whole", "[commentsummary][A-94]")
{
    Corpus corpus("ordinary/annots-threads.pdf");
    const QJsonObject truth = label(QStringLiteral("annots-threads.json"));
    const core::SummaryContent content = contentOf(corpus);
    // The items are exactly the pane's top-level comments, in its order.
    const std::vector<std::size_t> listed = corpus.store.query({}, core::AnnotationStore::SortKey::Page);
    REQUIRE(content.items.size() == listed.size());
    for (std::size_t i = 0; i < listed.size(); ++i) CHECK(content.items[i].index == listed[i]);

    const auto objectOf = [&corpus](std::size_t index) { return corpus.store.at(index).id.object; };
    // Object 6's thread, by its label: replies depth first and oldest first (8, its reply 9, then 10), then its review
    // statuses oldest first -- Accepted, Rejected, Completed -- and no Marked state, which is personal. Its reply 25 is on
    // page 2, and a reply on another page than its parent is the pane's TOP-LEVEL item (D6-12) -- so it is the summary's.
    const auto six = std::find_if(content.items.begin(), content.items.end(), [&](const core::SummaryItem& it) { return objectOf(it.index) == 6; });
    REQUIRE(six != content.items.end());
    std::vector<long long> objects;
    std::vector<int> depths;
    for (const core::SummaryEntry& entry : six->entries) {
        objects.push_back(objectOf(entry.index));
        depths.push_back(entry.depth);
    }
    REQUIRE(objects == std::vector<long long>{6, 8, 9, 10, 11, 12, 13});
    REQUIRE(depths == std::vector<int>{0, 1, 2, 1, 1, 1, 1});
    CHECK(six->entries[4].state == QStringLiteral("Accepted"));
    CHECK(six->entries[5].state == QStringLiteral("Rejected"));
    CHECK(six->entries[6].state == QStringLiteral("Completed"));
    CHECK(six->entries[6].author == QStringLiteral("Ben Okafor"));
    CHECK(std::any_of(content.items.begin(), content.items.end(), [&](const core::SummaryItem& it) { return objectOf(it.index) == 25; }));
    CHECK(six->entries.front().state == QStringLiteral("Completed"));   // its status now
    // The label's replies map, every parent the pane lists: each reply under exactly the item its parent is in.
    const QJsonObject replies = truth.value(QStringLiteral("replies")).toObject();
    std::map<long long, long long> itemOf;   // object -> the listed item's object
    for (const core::SummaryItem& item : content.items)
        for (const core::SummaryEntry& entry : item.entries)
            if (entry.kind != core::SummaryEntry::Kind::State) itemOf[objectOf(entry.index)] = objectOf(item.index);
    for (auto it = replies.begin(); it != replies.end(); ++it) {
        const long long parent = it.key().toLongLong();
        if (!itemOf.count(parent)) continue;   // the cycle: both are top-level, neither under the other twice
        for (const QJsonValue child : it.value().toArray()) {
            INFO(parent << " -> " << child.toInteger());
            CHECK(itemOf.count(child.toInteger()) == 1);
        }
    }
    // The group member (21) is its parent's one item, never listed again.
    CHECK(std::none_of(content.items.begin(), content.items.end(), [&](const core::SummaryItem& it) { return objectOf(it.index) == 21; }));
    // Each item names where it is in its page's /Annots, so the report can draw its appearance.
    for (const core::SummaryItem& item : content.items) CHECK(item.listing >= 0);
}

TEST_CASE("summary content takes the pane's filter and its order", "[commentsummary][A-94]")
{
    Corpus corpus("export/comments-many.pdf");
    const QJsonObject truth = label(QStringLiteral("export-comments-many.json"));
    const core::SummaryContent all = contentOf(corpus);
    CHECK(all.items.size() == 64);
    CHECK(all.pages == 15);
    std::size_t entries = 0;
    for (const core::SummaryItem& item : all.items) {
        entries += item.entries.size();
        CHECK(item.number > 0);
    }
    // 120 comments: 64 of their own and 56 replies, statuses beside them.
    std::size_t comments = 0;
    for (const core::SummaryItem& item : all.items)
        for (const core::SummaryEntry& entry : item.entries) comments += entry.kind != core::SummaryEntry::Kind::State ? 1 : 0;
    CHECK(comments == 120);

    core::AnnotationStore::Filter one;
    one.authors = {QStringLiteral("Zoë Müller")};
    for (const auto sort : {core::AnnotationStore::SortKey::Page, core::AnnotationStore::SortKey::Date, core::AnnotationStore::SortKey::Author}) {
        const core::SummaryContent filtered = contentOf(corpus, one, sort);
        const std::vector<std::size_t> listed = corpus.store.query(one, sort);
        REQUIRE(filtered.items.size() == listed.size());
        CHECK(!listed.empty());
        for (std::size_t i = 0; i < listed.size(); ++i) {
            CHECK(filtered.items[i].index == listed[i]);
            CHECK(corpus.store.at(filtered.items[i].index).author == QStringLiteral("Zoë Müller"));
        }
    }
    // The control: a filter nobody matches holds nothing, and a summary of nothing is refused by key.
    core::AnnotationStore::Filter nobody;
    nobody.authors = {QStringLiteral("Nobody")};
    const core::SummaryContent none = contentOf(corpus, nobody);
    CHECK(none.items.empty());
    auto refused = core::planSummary(none, corpus.pages, {}, words());
    REQUIRE(!refused);
    CHECK(QLatin1String(refused.error().messageKey) == QLatin1String("error.summary.noComments"));
    CHECK(truth.value(QStringLiteral("comments")).toObject().value(QStringLiteral("topLevel")).toInt() == 64);
}

// =============================================================================================
// A-94 / A-95 / A-96 -- the four layouts, planned
// =============================================================================================

TEST_CASE("summary every layout lays out every comment and its whole thread", "[commentsummary][A-94]")
{
    for (const char* file : {"export/comments-many.pdf", "ordinary/annots-threads.pdf"}) {
        Corpus corpus(file);
        const core::SummaryContent content = contentOf(corpus);
        for (const SummaryLayout layout : kLayouts) {
            INFO(file << " " << core::summaryLayoutName(layout));
            const core::SummaryPlan plan = planOf(corpus, content, layout);
            REQUIRE(!plan.report.sheets.empty());
            const std::vector<QString> texts = sheetTexts(plan);
            // The first sheet says how many comments on how many pages.
            CHECK(texts.front().contains(QStringLiteral("%1 comments on %2 pages").arg(content.items.size()).arg(content.pages)));
            // Every page placed is a page with a listed comment, and every such page is placed.
            std::set<int> placed, wanted;
            for (const core::ReportSheet& sheet : plan.report.sheets)
                for (const core::ReportPlacedPage& page : sheet.pages) placed.insert(page.page);
            for (const core::SummaryItem& item : content.items) wanted.insert(item.page);
            if (layout == SummaryLayout::CommentsOnly) CHECK(placed.empty());
            else CHECK(placed == wanted);

            if (layout == SummaryLayout::PagesNumbered) {
                // No text but numbers: each comment found by its number, tagged on its page's sheet.
                CHECK(plan.rows.empty());
                std::set<std::size_t> tagged;
                for (const core::SummaryPlan::Tag& tag : plan.tags) {
                    tagged.insert(tag.item);
                    const core::ReportSheet& sheet = plan.report.sheets[static_cast<std::size_t>(tag.sheet)];
                    CHECK(std::any_of(sheet.pages.begin(), sheet.pages.end(), [&](const core::ReportPlacedPage& p) { return p.page == content.items[tag.item].page; }));
                    CHECK(std::any_of(sheet.texts.begin(), sheet.texts.end(), [&](const core::ReportText& t) { return t.text == QString::number(content.items[tag.item].number); }));
                }
                for (std::size_t item = 0; item < content.items.size(); ++item)
                    if (content.items[item].rectFinite) CHECK(tagged.count(item) == 1);
                continue;
            }
            // Every comment has its row, in the pane's order sheet by sheet, and every line of its thread is drawn.
            REQUIRE(plan.rows.size() == content.items.size());
            int lastSheet = -1;
            for (const core::SummaryPlan::Row& row : plan.rows) {
                const core::SummaryItem& item = content.items[row.item];
                if (layout == SummaryLayout::CommentsOnly) {
                    CHECK(row.sheet >= lastSheet);
                    lastSheet = row.sheet;
                }
                // Its whole thread on its sheet and the ones after (a long thread runs on).
                QString drawn;
                for (std::size_t s = static_cast<std::size_t>(row.sheet); s < std::min(texts.size(), static_cast<std::size_t>(row.sheet) + 3); ++s)
                    drawn += bare(texts[s]);
                for (const core::SummaryEntry& entry : item.entries) {
                    INFO("item " << item.number << " entry " << entry.text.toStdString());
                    CHECK(drawn.contains(bare(core::drawableText(entry.heading))));
                    if (!entry.text.isEmpty()) CHECK(drawn.contains(bare(core::drawableText(entry.text))));
                }
            }
            // Nothing drawn off its sheet.
            for (const core::ReportSheet& sheet : plan.report.sheets)
                for (const core::ReportBox& box : sheet.boxes) {
                    CHECK(box.rect.left() >= -0.01);
                    CHECK(box.rect.bottom() >= -0.01);
                    CHECK(box.rect.right() <= sheet.size.width + 0.01);
                    CHECK(box.rect.top() <= sheet.size.height + 0.01);
                }
        }
    }
}

TEST_CASE("summary connectors end on their comment's rectangle and cross no comment's text", "[commentsummary][A-95]")
{
    Corpus corpus("export/comments-many.pdf");
    const QJsonObject truth = label(QStringLiteral("export-comments-many.json"));
    const int crowded = truth.value(QStringLiteral("comments")).toObject().value(QStringLiteral("crowdedPage")).toInt();
    const core::SummaryContent content = contentOf(corpus);
    const core::SummaryPlan plan = planOf(corpus, content, SummaryLayout::Connectors);
    REQUIRE(plan.connectors.size() == content.items.size());
    int onCrowded = 0;
    for (const core::SummaryPlan::Connector& line : plan.connectors) {
        const core::SummaryItem& item = content.items[line.item];
        const core::ReportSheet& sheet = plan.report.sheets[static_cast<std::size_t>(line.sheet)];
        // Its target is the annotation's rectangle as the page is placed on THIS sheet -- mapped here, by hand, from the
        // label's rectangle, never from the plan's own arithmetic.
        const auto placedHere = std::find_if(sheet.pages.begin(), sheet.pages.end(), [&](const core::ReportPlacedPage& p) { return p.page == item.page; });
        REQUIRE(placedHere != sheet.pages.end());
        const QJsonArray annots = truth.value(QStringLiteral("pages")).toArray().at(item.page).toObject().value(QStringLiteral("annots")).toArray();
        const QJsonArray rect = std::find_if(annots.begin(), annots.end(), [&](const QJsonValue& a) {
                                    return a.toObject().value(QStringLiteral("object")).toInteger() == corpus.store.at(item.index).id.object;
                                })->toObject().value(QStringLiteral("rect")).toArray();
        const QJsonArray media = truth.value(QStringLiteral("pages")).toArray().at(item.page).toObject().value(QStringLiteral("mediaBox")).toArray();
        const double scale = placedHere->placed.size.width / media.at(2).toDouble();
        const double left = placedHere->placed.left() + rect.at(0).toDouble() * scale;
        const double bottom = placedHere->placed.bottom() + rect.at(1).toDouble() * scale;
        const double right = placedHere->placed.left() + rect.at(2).toDouble() * scale;
        const double top = placedHere->placed.bottom() + rect.at(3).toDouble() * scale;
        CHECK(std::abs(line.target.left() - left) < 0.01);
        CHECK(std::abs(line.target.top() - top) < 0.01);
        // The line ENDS on the rectangle (A-95: within 2 px at 144 dpi is 1 pt; here exactly).
        CHECK(line.to.x >= left - 0.01);
        CHECK(line.to.x <= right + 0.01);
        CHECK(line.to.y >= bottom - 0.01);
        CHECK(line.to.y <= top + 0.01);
        // It is drawn on that sheet, from the column's edge leftward -- every row's box is right of its start, so no line
        // crosses a comment's text.
        CHECK(std::any_of(sheet.lines.begin(), sheet.lines.end(), [&](const core::ReportLine& l) {
            return std::abs(l.from.x - line.from.x) < 1e-9 && std::abs(l.to.y - line.to.y) < 1e-9;
        }));
        for (const core::SummaryPlan::Row& row : plan.rows)
            if (row.sheet == line.sheet) CHECK(row.box.left() >= line.from.x - 1e-9);
        CHECK(line.to.x <= line.from.x);
        // And it starts level with its own row's heading.
        const auto own = std::find_if(plan.rows.begin(), plan.rows.end(), [&](const core::SummaryPlan::Row& r) { return r.item == line.item; });
        REQUIRE(own != plan.rows.end());
        CHECK(own->sheet == line.sheet);
        CHECK(line.from.y <= own->box.top());
        CHECK(line.from.y >= own->box.top() - 20.0);
        if (item.page == crowded) ++onCrowded;   // the label's page INDEX, from 0: its pages[7] holds eight
    }
    // The crowded page: eight comments, eight lines.
    CHECK(onCrowded == 8);
}

TEST_CASE("summary connectors on a turned page end on the rectangle as the page is shown", "[commentsummary][A-95]")
{
    Corpus corpus("export/comments-many.pdf");
    const core::SummaryContent content = contentOf(corpus);
    for (const int turn : {90, 180, 270}) {
        INFO("turned " << turn);
        std::vector<core::SummaryPage> pages = corpus.pages;
        for (core::SummaryPage& page : pages) page.rotate = turn;
        core::SummaryOptions options;
        auto made = core::planSummary(content, pages, options, words());
        REQUIRE(made);
        for (const core::SummaryPlan::Connector& line : made.value().connectors) {
            const core::SummaryItem& item = content.items[line.item];
            const core::ReportSheet& sheet = made.value().report.sheets[static_cast<std::size_t>(line.sheet)];
            const core::ReportPlacedPage& placed = *std::find_if(sheet.pages.begin(), sheet.pages.end(),
                                                                 [&](const core::ReportPlacedPage& p) { return p.page == item.page; });
            // A page turned 90 is shown landscape: its placed box has the page's sides swapped.
            const core::PdfRect crop = pages[static_cast<std::size_t>(item.page)].cropBox;
            if (turn != 180) CHECK(std::abs(placed.placed.size.width / placed.placed.size.height - crop.size.height / crop.size.width) < 1e-6);
            // The rectangle's centre, turned by hand: clockwise by `turn` in a page shown with its lower-left at the origin.
            const double s = placed.placed.size.width / (turn == 180 ? crop.size.width : crop.size.height);
            const double cx = (item.rect.left() + item.rect.right()) / 2.0 - crop.left();
            const double cy = (item.rect.bottom() + item.rect.top()) / 2.0 - crop.bottom();
            double x = cx, y = cy;
            if (turn == 90) { x = cy; y = crop.size.width - cx; }
            if (turn == 180) { x = crop.size.width - cx; y = crop.size.height - cy; }
            if (turn == 270) { x = crop.size.height - cy; y = cx; }
            const double tx = placed.placed.left() + x * s, ty = placed.placed.bottom() + y * s;
            CHECK(std::abs((line.target.left() + line.target.right()) / 2.0 - tx) < 0.01);
            CHECK(std::abs((line.target.bottom() + line.target.top()) / 2.0 - ty) < 0.01);
            CHECK(line.to.x >= line.target.left() - 1e-9);
            CHECK(line.to.x <= line.target.right() + 1e-9);
            CHECK(line.to.y >= line.target.bottom() - 1e-9);
            CHECK(line.to.y <= line.target.top() + 1e-9);
        }
    }
}

TEST_CASE("summary a long thread runs onto a sheet of its own and its page is placed again", "[commentsummary][A-95]")
{
    Corpus corpus("ordinary/annots-threads.pdf");
    core::SummaryContent content = contentOf(corpus);
    // One comment's text made forty paragraphs long: its block outruns a column.
    QString longText;
    for (int i = 0; i < 40; ++i) longText += QStringLiteral("Paragraph %1 of a very long comment that a reviewer wrote at length.\n").arg(i + 1);
    content.items.front().entries.front().text = longText;
    const core::SummaryPlan plan = planOf(corpus, content, SummaryLayout::Connectors);
    const int page = content.items.front().page;
    int sheetsWithPage = 0;
    for (const core::ReportSheet& sheet : plan.report.sheets)
        sheetsWithPage += static_cast<int>(std::count_if(sheet.pages.begin(), sheet.pages.end(), [&](const core::ReportPlacedPage& p) { return p.page == page; }));
    CHECK(sheetsWithPage >= 2);
    CHECK(plan.pagesPlaced > content.pages);
    const std::vector<QString> texts = sheetTexts(plan);
    QString all;
    for (const QString& t : texts) all += t + QLatin1Char(' ');
    for (int i = 0; i < 40; ++i) CHECK(all.contains(QStringLiteral("Paragraph %1 of a very long comment").arg(i + 1)));
    CHECK(all.contains(QStringLiteral("Page %1 continued").arg(page + 1)));
}

TEST_CASE("summary the Cyrillic comment is drawn as code points and counted on the first sheet", "[commentsummary][A-96]")
{
    Corpus corpus("export/comments-many.pdf");
    const QJsonObject undrawable = label(QStringLiteral("export-comments-many.json")).value(QStringLiteral("comments")).toObject().value(QStringLiteral("undrawable")).toObject();
    const QString cyrillic = undrawable.value(QStringLiteral("text")).toString();
    const core::SummaryContent content = contentOf(corpus);
    for (const SummaryLayout layout : {SummaryLayout::Connectors, SummaryLayout::Separate, SummaryLayout::CommentsOnly}) {
        INFO(core::summaryLayoutName(layout));
        const core::SummaryPlan plan = planOf(corpus, content, layout);
        CHECK(plan.undrawable == 17);
        const std::vector<QString> texts = sheetTexts(plan);
        CHECK(texts.front().contains(QStringLiteral("17 characters shown as code points")));
        QString all;
        for (const QString& t : texts) all += bare(t);
        CHECK(all.contains(bare(core::drawableText(cyrillic))));
        CHECK(!all.contains(QStringLiteral("Проверено")));
        // No drawn line holds part of a code point: the run is cut between whole tokens, never inside one (T17's golden
        // sheet showed `‹U+` and `043E›` on two lines before).
        for (const core::ReportSheet& sheet : plan.report.sheets)
            for (const core::ReportText& text : sheet.texts) {
                INFO(text.text.toStdString());
                CHECK(text.text.count(QChar(0x2039)) == text.text.count(QChar(0x203A)));
                CHECK(!text.text.endsWith(QStringLiteral("U+")));
            }
    }
    // The control: with that comment's page filtered out, nothing is a code point and the first sheet does not say so.
    core::AnnotationStore::Filter latin;
    latin.pages = {0};
    const core::SummaryContent some = contentOf(corpus, latin);
    REQUIRE(!some.items.empty());
    const core::SummaryPlan plain = planOf(corpus, some, SummaryLayout::CommentsOnly);
    CHECK(plain.undrawable == 0);
    CHECK(!sheetTexts(plain).front().contains(QStringLiteral("code points")));
}

TEST_CASE("summary refuses a paper too small and a page the document does not have", "[commentsummary]")
{
    Corpus corpus("ordinary/annots-threads.pdf");
    const core::SummaryContent content = contentOf(corpus);
    core::SummaryOptions tiny;
    tiny.paper = core::PdfSize{100.0, 100.0};
    auto refused = core::planSummary(content, corpus.pages, tiny, words());
    REQUIRE(!refused);
    CHECK(QLatin1String(refused.error().messageKey) == QLatin1String("error.summary.badPaper"));
    std::vector<core::SummaryPage> fewer(corpus.pages.begin(), corpus.pages.begin() + 1);
    auto missing = core::planSummary(content, fewer, {}, words());
    REQUIRE(!missing);
    CHECK(QLatin1String(missing.error().messageKey) == QLatin1String("error.summary.badPage"));
    // Letter, A3 and A5 all lay out.
    for (const core::PdfSize paper : {core::PdfSize{612, 792}, core::PdfSize{841.89, 1190.55}, core::PdfSize{419.53, 595.28}}) {
        core::SummaryOptions options;
        options.paper = paper;
        for (const SummaryLayout layout : kLayouts) {
            options.layout = layout;
            CHECK(core::planSummary(content, corpus.pages, options, words()));
        }
    }
}

// =============================================================================================
// A-97 -- the CSV
// =============================================================================================

TEST_CASE("summary csv holds every line of every thread with each field as written", "[commentsummary][A-97]")
{
    Corpus corpus("export/comments-many.pdf");
    core::SummaryContent content = contentOf(corpus);
    // A comment beginning `=HYPERLINK(` -- written so a spreadsheet shows it (I-51's rule, through the same `core/Csv`).
    content.items[3].entries.front().text = QStringLiteral("=HYPERLINK(\"http://example.invalid\",\"click\")");
    const QStringList headings{QStringLiteral("Number"), QStringLiteral("Page"), QStringLiteral("Row"), QStringLiteral("Type"),
                               QStringLiteral("Author"), QStringLiteral("Date"), QStringLiteral("Status"), QStringLiteral("Text")};
    const QByteArray csv = core::summaryCsv(content, headings);
    REQUIRE(csv.startsWith("\xEF\xBB\xBF"));
    keep(csv, QStringLiteral("summary-comments-many.csv"));
    const std::vector<QStringList> rows = readCsv(csv);
    std::size_t entries = 0;
    for (const core::SummaryItem& item : content.items) entries += item.entries.size();
    REQUIRE(rows.size() == entries + 1);
    CHECK(rows.front() == headings);
    std::size_t at = 1;
    bool sawCyrillic = false, sawFormula = false;
    for (const core::SummaryItem& item : content.items) {
        for (const core::SummaryEntry& entry : item.entries) {
            const QStringList& row = rows[at++];
            REQUIRE(row.size() == 8);
            CHECK(row[0] == QString::number(item.number));
            CHECK(row[1] == QString::number(item.page + 1));
            CHECK(row[2] == entry.row);
            CHECK(row[4] == core::csvInert(entry.author));
            CHECK(row[6] == entry.state);
            CHECK(row[7] == core::csvInert(entry.text));
            sawCyrillic = sawCyrillic || row[7].contains(QStringLiteral("Проверено"));
            if (entry.text.startsWith(QLatin1Char('='))) {
                CHECK(row[7] == QLatin1Char('\'') + entry.text);
                sawFormula = true;
            }
        }
    }
    CHECK(sawCyrillic);   // a CSV needs no face: every character as written
    CHECK(sawFormula);
    CHECK(csv.endsWith("\r\n"));
}

// =============================================================================================
// A-94 -- the document built (`pdf/ops/ReportBuilder`), read back first-party
// =============================================================================================

TEST_CASE("summary documents read back with one page a sheet and the listed comments' appearances", "[commentsummary][A-94]")
{
    for (const char* file : {"export/comments-many.pdf", "ordinary/annots-threads.pdf"}) {
        Corpus corpus(file);
        const core::SummaryContent content = contentOf(corpus);
        for (const SummaryLayout layout : kLayouts) {
            INFO(file << " " << core::summaryLayoutName(layout));
            const core::SummaryPlan plan = planOf(corpus, content, layout);
            auto source = pdf::ops::DocumentAssembler::Source::open(corpus.bytes);
            REQUIRE(source);
            auto made = source.value()->report(plan.report);
            INFO((made ? std::string() : std::string(made.error().messageKey.data()) + " " + made.error().context.toStdString()));
            REQUIRE(made);
            const core::ReportDocument& report = made.value();
            CHECK(report.pageCount == static_cast<int>(plan.report.sheets.size()));
            CHECK(report.pagesPlaced == plan.pagesPlaced);
            int named = 0;
            for (const core::ReportSheet& sheet : plan.report.sheets)
                for (const core::ReportPlacedPage& page : sheet.pages) named += static_cast<int>(page.appearances.size());
            CHECK(report.appearancesDrawn + report.appearancesMissing == named);
            CHECK(report.appearancesMissing == 0);   // every comment in both files has a normal appearance (their labels)

            const std::string bytes = bytesOf(report.bytes);
            auto opened = pdf::cos::openWithRepair(bytes);
            REQUIRE(opened);
            CHECK(opened.value().usedOriginalXref);
            CHECK(!opened.value().report.requiresSaveAs());
            pdf::cos::XrefTable& table = opened.value().table;
            CHECK(table.sections().size() == 1);
            auto walked = pdf::ops::PageOps::walk(table);
            REQUIRE(walked);
            REQUIRE(walked.value().pages.size() == plan.report.sheets.size());
            std::vector<long long> held;
            for (const auto& [number, entry] : table.entries())
                if (number > 0 && entry.type != pdf::cos::XrefEntryType::Free) held.push_back(number);
            CHECK(pdf::cos::FullWriter::reachable(table) == held);
            for (std::size_t s = 0; s < plan.report.sheets.size(); ++s) {
                const pdf::ops::PageEntry& page = walked.value().pages[s];
                REQUIRE(page.mediaBox);
                CHECK(std::abs((*page.mediaBox)[2] - plan.report.sheets[s].size.width) < 0.01);
                CHECK(std::abs((*page.mediaBox)[3] - plan.report.sheets[s].size.height) < 0.01);
                auto dict = table.fetch(page.number);
                REQUIRE(dict);
                CHECK(!dict.value().object.has("Annots"));   // a summary is a document to read: nothing on it is a live comment
            }
            QString name = QString::fromLatin1(file).section(QLatin1Char('/'), -1).chopped(4);
            keep(report.bytes, QStringLiteral("summary-%1-%2.pdf").arg(name, QString::fromLatin1(core::summaryLayoutName(layout).data())));
        }
    }
}

// =============================================================================================
// Stage 8 guide I-66 (`Deferred-Work.md` DW-7) -- A-162: the pages with no comment, placed when asked
// =============================================================================================

namespace {

// The pages each sheet places, in sheet order, a page placed again on a continuation sheet counted once.
std::vector<int> pagesInOrder(const core::SummaryPlan& plan)
{
    std::vector<int> out;
    for (const core::ReportSheet& sheet : plan.report.sheets)
        for (const core::ReportPlacedPage& page : sheet.pages)
            if (out.empty() || out.back() != page.page) out.push_back(page.page);
    return out;
}

core::SummaryPlan planWith(const std::vector<core::SummaryPage>& pages, const core::SummaryContent& content, SummaryLayout layout,
                           bool allPages)
{
    core::SummaryOptions options;
    options.layout = layout;
    options.allPages = allPages;
    auto plan = core::planSummary(content, pages, options, words());
    INFO((plan ? std::string() : std::string(plan.error().messageKey.data())));
    REQUIRE(plan);
    return std::move(plan).value();
}

} // namespace

TEST_CASE("summary with every page places the pages with no listed comment too, in page order", "[commentsummary][A-162][S8-I-66]")
{
    // comments-many's 15 pages all carry comments; the pane's filter leaves three listed (`Filter::pages`), so the other
    // twelve are pages with no listed comment -- "no comment" in the pane's sense, as the header says.
    Corpus corpus("export/comments-many.pdf");
    REQUIRE(corpus.pages.size() == 15);
    core::AnnotationStore::Filter three;
    three.pages = {2, 7, 11};
    const core::SummaryContent content = contentOf(corpus, three);
    std::set<int> listed;
    for (const core::SummaryItem& item : content.items) listed.insert(item.page);
    REQUIRE(listed == std::set<int>{2, 7, 11});
    std::vector<int> every(15);
    for (int p = 0; p < 15; ++p) every[static_cast<std::size_t>(p)] = p;

    for (const SummaryLayout layout : kLayouts) {
        INFO(core::summaryLayoutName(layout));
        const core::SummaryPlan off = planWith(corpus.pages, content, layout, false);
        const core::SummaryPlan on = planWith(corpus.pages, content, layout, true);
        // The same comments, rows, tags and lines either way: the option adds pages, never a comment.
        CHECK(on.rows.size() == off.rows.size());
        CHECK(on.tags.size() == off.tags.size());
        CHECK(on.connectors.size() == off.connectors.size());
        const std::vector<QString> onTexts = sheetTexts(on);
        CHECK(onTexts.front().contains(QStringLiteral("%1 comments on %2 pages").arg(content.items.size()).arg(3)));
        if (layout == SummaryLayout::CommentsOnly) {
            // Places no page, and the option asks nothing of it.
            CHECK(pagesInOrder(on).empty());
            CHECK(on.report.sheets.size() == off.report.sheets.size());
            CHECK(sheetTexts(on) == sheetTexts(off));
            continue;
        }
        // THE CONTROL: off, D8-29 as T17 built it -- the three pages and no other.
        CHECK(pagesInOrder(off) == std::vector<int>{2, 7, 11});
        // On: every page, in page order, each on ONE sheet of its own more than off (Separate lists nothing after it).
        CHECK(pagesInOrder(on) == every);
        CHECK(on.report.sheets.size() == off.report.sheets.size() + 12);
        CHECK(on.pagesPlaced == off.pagesPlaced + 12);
        for (std::size_t s = 0; s < on.report.sheets.size(); ++s) {
            const core::ReportSheet& sheet = on.report.sheets[s];
            if (sheet.pages.empty()) continue;
            const int page = sheet.pages.front().page;
            if (listed.count(page) != 0U) continue;
            INFO("sheet " << s + 1 << ", page " << page + 1);
            // A page with no listed comment: its heading, the page, and nothing of comments -- no appearance, no outline,
            // no tag, no line, no row.
            CHECK(onTexts[s].contains(QStringLiteral("Page %1").arg(page + 1)));
            CHECK(sheet.pages.front().appearances.empty());
            CHECK(sheet.boxes.empty());
            CHECK(sheet.lines.empty());
            for (const core::SummaryPlan::Row& row : on.rows) CHECK(row.sheet != static_cast<int>(s));
            for (const core::SummaryPlan::Tag& tag : on.tags) CHECK(tag.sheet != static_cast<int>(s));
        }
    }

    // At a document's scale: annots-900 lists comments on three pages of 900 under a filter (every page carries ten).
    Corpus large("ordinary/annots-900.pdf");
    REQUIRE(large.pages.size() == 900);
    core::AnnotationStore::Filter ends;
    ends.pages = {0, 1, 899};
    const core::SummaryContent its = contentOf(large, ends);
    const core::SummaryPlan few = planWith(large.pages, its, SummaryLayout::PagesNumbered, false);
    const core::SummaryPlan all = planWith(large.pages, its, SummaryLayout::PagesNumbered, true);
    CHECK(pagesInOrder(few) == std::vector<int>{0, 1, 899});
    CHECK(all.report.sheets.size() == 900);
    CHECK(pagesInOrder(all).size() == 900);

    // Built and read back first-party: one sheet a page as planned, every page placed.
    const core::SummaryPlan separate = planWith(corpus.pages, content, SummaryLayout::Separate, true);
    auto source = pdf::ops::DocumentAssembler::Source::open(corpus.bytes);
    REQUIRE(source);
    auto made = source.value()->report(separate.report);
    REQUIRE(made);
    CHECK(made.value().pageCount == static_cast<int>(separate.report.sheets.size()));
    CHECK(made.value().pagesPlaced == separate.pagesPlaced);
    keep(made.value().bytes, QStringLiteral("summary-comments-many-separate-every-page.pdf"));
}
