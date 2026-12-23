// core/doc/CommentSummary -- implementation. The header says what a summary holds, how each layout lays it out, and why a
// character no face can draw is shown as its code point.

#include "core/doc/CommentSummary.h"

#include "core/Csv.h"

#include <QLatin1String>

#include <algorithm>
#include <cmath>
#include <functional>
#include <map>
#include <set>
#include <utility>

namespace rawpage::core {
namespace {

Error summaryError(const char* key, const QString& context = QString())
{
    return Error{ErrorCode::InvalidArgument, QLatin1String(key), context};
}

// A catalog sentence with its arguments; with none given (a case's words), the arguments joined -- never English here.
QString worded(const QString& pattern, const QStringList& args)
{
    if (pattern.isEmpty()) return args.join(QStringLiteral(" \u00B7 "));
    QString out = pattern;
    for (const QString& arg : args) out = out.arg(arg);
    return out;
}

QString authorOf(const Annotation& a, const SummaryWords& words)
{
    return a.author.trimmed().isEmpty() ? words.noAuthor : a.author;
}

// The instant an item is dated by -- `/M`, else `/CreationDate`, as the pane dates it -- in the host's words.
QString dateOf(const Annotation& a, const SummaryWords& words)
{
    const PdfDate& date = a.modified.utcSeconds ? a.modified : a.created;
    const QString shown = words.date ? words.date(date) : date.utcIso();
    return shown.isEmpty() ? words.noDate : shown;
}

QString kindOf(const Annotation& a, const SummaryWords& words)
{
    if (words.kind) return words.kind(a);
    return a.subtype == AnnotationSubtype::Unknown ? a.subtypeName : QString(annotationSubtypeName(a.subtype));
}

QString stateOf(const QString& state, const SummaryWords& words)
{
    return words.state ? words.state(state) : state;
}

} // namespace

// ---- The content ---------------------------------------------------------------------------------------------------------

SummaryContent summaryContent(const AnnotationStore& store, const AnnotationStore::Filter& filter, AnnotationStore::SortKey sort,
                              const std::vector<int>& rotations, const SummaryWords& words)
{
    SummaryContent out;
    if (!store.status()) return out;
    const std::vector<int> numbers = store.sequenceNumbers(rotations);
    std::set<int> pages;
    for (const std::size_t index : store.query(filter, sort)) {
        const Annotation& a = store.at(index);
        SummaryItem item;
        item.index = index;
        item.id = a.id;
        item.page = a.page;
        item.number = index < numbers.size() ? numbers[index] : 0;
        for (const AnnotationPlacement& placement : store.placementsOf(a.id))
            if (placement.page == a.page) {
                item.listing = placement.position;
                break;
            }
        item.rect = a.rect;
        item.rectFinite = a.rectFinite;
        pages.insert(a.page);

        SummaryEntry comment;
        comment.kind = SummaryEntry::Kind::Comment;
        comment.index = index;
        comment.row = words.rowComment;
        comment.kindWord = kindOf(a, words);
        comment.author = authorOf(a, words);
        comment.date = dateOf(a, words);
        comment.text = a.contents;
        const QString status = store.reviewStatus(index);
        if (status != QLatin1String("None")) comment.state = stateOf(status, words);
        comment.heading = worded(words.item, {QString::number(item.number), comment.kindWord, comment.author, comment.date});
        if (!comment.state.isEmpty()) comment.heading += QStringLiteral("  ") + worded(words.status, {comment.state});
        item.entries.push_back(std::move(comment));

        // THE REPLIES, depth first and oldest first -- iteratively, so a 10,000-deep thread is a loop (guide A-22's rule).
        std::vector<std::pair<std::size_t, int>> stack;
        const std::vector<std::size_t> top = store.replies(index);
        for (auto it = top.rbegin(); it != top.rend(); ++it) stack.emplace_back(*it, 1);
        std::set<std::size_t> seen{index};
        while (!stack.empty()) {
            const auto [at, depth] = stack.back();
            stack.pop_back();
            if (!seen.insert(at).second) continue;
            const Annotation& r = store.at(at);
            SummaryEntry reply;
            reply.kind = SummaryEntry::Kind::Reply;
            reply.depth = depth;
            reply.row = words.rowReply;
            reply.index = at;
            reply.kindWord = kindOf(r, words);
            reply.author = authorOf(r, words);
            reply.date = dateOf(r, words);
            reply.text = r.contents;
            reply.heading = worded(words.reply, {reply.author, reply.date});
            item.entries.push_back(std::move(reply));
            const std::vector<std::size_t> under = store.replies(at);
            for (auto it = under.rbegin(); it != under.rend(); ++it) stack.emplace_back(*it, depth + 1);
        }
        // THE STATUSES, oldest first.
        for (const AnnotationStateChange& change : store.reviewHistory(index)) {
            SummaryEntry set;
            set.kind = SummaryEntry::Kind::State;
            set.depth = 1;
            set.row = words.rowStatus;
            set.index = change.reply;
            set.author = change.author.trimmed().isEmpty() ? words.noAuthor : change.author;
            const QString when = words.date ? words.date(change.date) : change.date.utcIso();
            set.date = when.isEmpty() ? words.noDate : when;
            set.state = stateOf(change.state, words);
            set.kindWord = item.entries.front().kindWord;
            set.heading = worded(words.statusChange, {set.author, set.state, set.date});
            item.entries.push_back(std::move(set));
        }
        out.items.push_back(std::move(item));
    }
    out.pages = static_cast<int>(pages.size());
    return out;
}

// ---- The layout ------------------------------------------------------------------------------------------------------------

namespace {

double lineHeight(double size)
{
    return size * kTypedLeading;
}

double textWidth(const QString& text, double size, TypedFont han);

// A WORD WIDER THAN THE LINE that holds code points (`‹U+0416›‹U+0430›`, which has no break opportunity) cut BETWEEN WHOLE
// TOKENS onto lines of its own -- left to the layout's emergency break it was cut anywhere, `‹U+` on one line and `0416›`
// on the next, and a code point split in two is not "shown as what it is" (T17, seen on the summary's golden sheet).
QString tokensKeptWhole(const QString& text, double size, double width, TypedFont han)
{
    if (!text.contains(QChar(0x2039))) return text;
    QString out;
    const QStringList paragraphs = text.split(QLatin1Char('\n'));
    for (qsizetype p = 0; p < paragraphs.size(); ++p) {
        if (p > 0) out += QLatin1Char('\n');
        const QStringList words = paragraphs[p].split(QLatin1Char(' '));
        for (qsizetype w = 0; w < words.size(); ++w) {
            if (w > 0) out += QLatin1Char(' ');
            const QString& word = words[w];
            if (!word.contains(QChar(0x203A)) || textWidth(word, size, han) <= width) {
                out += word;
                continue;
            }
            // Pieces that end after a `›`, greedily as many as fit; a piece wider than the line alone is left to the layout.
            QString line;
            qsizetype start = 0;
            for (qsizetype at = 0; at <= word.size(); ++at) {
                const bool cut = at == word.size() || (at > 0 && word.at(at - 1) == QChar(0x203A));
                if (!cut || at == start) continue;
                const QString piece = word.mid(start, at - start);
                if (!line.isEmpty() && textWidth(line + piece, size, han) > width) {
                    out += line + QLatin1Char('\n');
                    line.clear();
                }
                line += piece;
                start = at;
            }
            out += line;
        }
    }
    return out;
}

// `text` (drawable) broken into lines at most `width` points wide at `size` -- `layoutTypedText`'s breaks, each line's runs
// joined. A paragraph break is a line of its own; nothing is ever dropped.
std::vector<QString> wrapped(const QString& source, double size, double width, TypedFont han)
{
    const QString text = tokensKeptWhole(source, size, std::max(width, size * 2.0), han);
    auto laid = layoutTypedText(text, size, std::max(width, size * 2.0), han);
    std::vector<QString> out;
    if (!laid) {
        out.push_back(text);
        return out;
    }
    for (const TypedLine& line : laid.value().lines) {
        QString joined;
        for (const TypedRun& run : line.runs) joined += run.text;
        out.push_back(joined);
    }
    return out;
}

double textWidth(const QString& text, double size, TypedFont han)
{
    auto laid = layoutTypedText(text, size, std::nullopt, han);
    return laid ? laid.value().width : size * 0.6 * static_cast<double>(text.size());
}

// One line a flow places.
struct FlowLine {
    QString text;
    double size = kSummaryBodySize;
    ReportColour colour = kReportBlack;
    double indent = 0.0;
    double gap = 0.0;        // above it, inside its block
};

struct Column {
    int sheet = -1;
    double left = 0.0;
    double width = 0.0;
    double top = 0.0;
    double bottom = 0.0;
    double y = 0.0;          // where the next block starts
    bool empty = true;
};

PdfRect rectFrom(double left, double bottom, double right, double top)
{
    return PdfRect{PdfPoint{left, bottom}, PdfSize{std::max(0.0, right - left), std::max(0.0, top - bottom)}};
}

PdfRect intersected(const PdfRect& a, const PdfRect& b)
{
    return rectFrom(std::max(a.left(), b.left()), std::max(a.bottom(), b.bottom()), std::min(a.right(), b.right()),
                    std::min(a.top(), b.top()));
}

// The largest rectangle of `shown`'s shape inside `area`, centred across and at its top.
PdfRect fitted(PdfSize shown, const PdfRect& area)
{
    if (!(shown.width > 0.0) || !(shown.height > 0.0)) return area;
    const double scale = std::min(area.size.width / shown.width, area.size.height / shown.height);
    const double w = shown.width * scale;
    const double h = shown.height * scale;
    return PdfRect{PdfPoint{area.left() + (area.size.width - w) / 2.0, area.top() - h}, PdfSize{w, h}};
}

PdfSize shownSize(const SummaryPage& page)
{
    const bool turned = page.rotate == 90 || page.rotate == 270;
    return turned ? PdfSize{page.cropBox.size.height, page.cropBox.size.width} : page.cropBox.size;
}

class Planner {
public:
    Planner(const SummaryContent& content, const std::vector<SummaryPage>& pages, const SummaryOptions& options, const SummaryWords& words)
        : content_(content), pages_(pages), options_(options), words_(words)
    {
    }

    Result<SummaryPlan> run();

private:
    // A sheet, with its running head -- and, the first one, the front matter. Answers the top of what it holds.
    double newSheet(PdfSize size);
    // The page heading at `top`, answered the top below it.
    double heading(int sheet, double top, const QString& text);
    // Page `page` placed in `area` of `sheet`, the appearances of its listed comments over it.
    PdfRect placePage(int sheet, int page, const PdfRect& area);
    // A number's tag on `target`, inside `placed`.
    void tag(std::size_t item, int sheet, const PdfRect& target, const PdfRect& placed);
    // A block of lines in the column, onto as many columns as it needs. Answers its first part's box and sheet.
    std::pair<int, PdfRect> place(const std::vector<FlowLine>& lines, bool boxed);
    std::vector<FlowLine> blockOf(const SummaryItem& item, double width) const;

    void connectors();
    void separate();
    void commentsOnly();
    void pagesNumbered();

    const SummaryContent& content_;
    const std::vector<SummaryPage>& pages_;
    const SummaryOptions& options_;
    const SummaryWords& words_;
    SummaryPlan plan_;

    QString title_;                                     // drawable
    std::vector<std::vector<std::pair<QString, QString>>> drawn_;   // per item, per entry: heading and text, drawable
    std::map<int, std::vector<std::size_t>> byPage_;    // page -> items, the pane's order
    Column column_;
    std::function<void()> next_;                        // the next column, as the layout makes one
    bool tooMany_ = false;
};

double Planner::newSheet(PdfSize size)
{
    if (plan_.report.sheets.size() >= static_cast<std::size_t>(kMaxReportSheets)) {
        tooMany_ = true;
    }
    ReportSheet sheet;
    sheet.size = size;
    const bool first = plan_.report.sheets.empty();
    sheet.texts.push_back(ReportText{PdfPoint{kSummaryMargin, size.height - 22.0}, kSummaryHeadSize, title_, kSummaryGrey});
    double top = size.height - kSummaryMargin;
    if (first) {
        // THE FRONT MATTER: the title, how many comments on how many pages, and how many characters are code points.
        const double width = size.width - 2.0 * kSummaryMargin;
        top -= kSummaryTitleSize * kTypedAscent;
        sheet.texts.push_back(ReportText{PdfPoint{kSummaryMargin, top}, kSummaryTitleSize, title_, kReportBlack});
        top -= lineHeight(kSummaryTitleSize) - kSummaryTitleSize * kTypedAscent;
        std::vector<QString> front = wrapped(
            drawableText(worded(words_.counts, {QString::number(content_.items.size()), QString::number(content_.pages)})),
            kSummaryBodySize, width, options_.han);
        if (plan_.undrawable > 0) {
            const std::vector<QString> note =
                wrapped(drawableText(worded(words_.undrawable, {QString::number(plan_.undrawable)})), kSummaryBodySize, width, options_.han);
            front.insert(front.end(), note.begin(), note.end());
        }
        for (const QString& line : front) {
            sheet.texts.push_back(ReportText{PdfPoint{kSummaryMargin, top - kSummaryBodySize * kTypedAscent}, kSummaryBodySize, line, kReportBlack});
            top -= lineHeight(kSummaryBodySize);
        }
        top -= 10.0;
    }
    plan_.report.sheets.push_back(std::move(sheet));
    return top;
}

double Planner::heading(int sheet, double top, const QString& text)
{
    ReportSheet& s = plan_.report.sheets[static_cast<std::size_t>(sheet)];
    s.texts.push_back(ReportText{PdfPoint{kSummaryMargin, top - kSummaryPageHeadingSize * kTypedAscent}, kSummaryPageHeadingSize,
                                 drawableText(text), kReportBlack});
    return top - lineHeight(kSummaryPageHeadingSize) - 4.0;
}

PdfRect Planner::placePage(int sheet, int page, const PdfRect& area)
{
    const SummaryPage& source = pages_[static_cast<std::size_t>(page)];
    const PdfRect placed = fitted(shownSize(source), area);
    ReportPlacedPage placement;
    placement.page = page;
    placement.placed = placed;
    for (const std::size_t item : byPage_[page])
        if (content_.items[item].listing >= 0) placement.appearances.push_back(content_.items[item].listing);
    plan_.report.sheets[static_cast<std::size_t>(sheet)].pages.push_back(std::move(placement));
    plan_.pagesPlaced += 1;
    return placed;
}

void Planner::tag(std::size_t item, int sheet, const PdfRect& target, const PdfRect& placed)
{
    ReportSheet& s = plan_.report.sheets[static_cast<std::size_t>(sheet)];
    s.boxes.push_back(ReportBox{target, std::nullopt, kSummaryInk, 0.75});
    const int number = content_.items[item].number;
    if (number <= 0) return;
    const QString text = QString::number(number);
    const double w = textWidth(text, kSummaryTagSize, options_.han) + 4.0;
    const double h = lineHeight(kSummaryTagSize) + 1.0;
    double x = target.left();
    double y = target.top();
    if (y + h > placed.top()) y = target.top() - h;                  // inside the rectangle's top, not past the page
    if (x + w > placed.right()) x = placed.right() - w;
    if (x < placed.left()) x = placed.left();
    if (y < placed.bottom()) y = placed.bottom();
    const PdfRect box{PdfPoint{x, y}, PdfSize{w, h}};
    s.boxes.push_back(ReportBox{box, kSummaryInk, std::nullopt, 0.0});
    s.texts.push_back(ReportText{PdfPoint{x + 2.0, y + (h - kSummaryTagSize) / 2.0 + kSummaryTagSize * 0.15}, kSummaryTagSize, text, kReportWhite});
    plan_.tags.push_back(SummaryPlan::Tag{item, sheet, box, target});
}

std::vector<FlowLine> Planner::blockOf(const SummaryItem& item, double width) const
{
    const std::size_t at = static_cast<std::size_t>(&item - content_.items.data());
    std::vector<FlowLine> out;
    for (std::size_t e = 0; e < item.entries.size(); ++e) {
        const SummaryEntry& entry = item.entries[e];
        const double indent = std::min(kSummaryIndent * entry.depth, std::max(0.0, width - 2.0 * kSummaryPad - 72.0));
        const double room = width - 2.0 * kSummaryPad - indent;
        const auto& [heading, text] = drawn_[at][e];
        bool first = true;
        for (const QString& line : wrapped(heading, kSummaryHeadingSize, room, options_.han)) {
            out.push_back(FlowLine{line, kSummaryHeadingSize, kSummaryGrey, indent, (first && e > 0) ? 3.0 : 0.0});
            first = false;
        }
        if (!text.isEmpty())
            for (const QString& line : wrapped(text, kSummaryBodySize, room, options_.han))
                out.push_back(FlowLine{line, kSummaryBodySize, kReportBlack, indent, 0.0});
    }
    return out;
}

std::pair<int, PdfRect> Planner::place(const std::vector<FlowLine>& lines, bool boxed)
{
    const double pad = boxed ? kSummaryPad : 0.0;
    double height = 2.0 * pad;
    for (const FlowLine& line : lines) height += line.gap + lineHeight(line.size);
    if (!column_.empty && column_.y - height < column_.bottom) next_();

    std::pair<int, PdfRect> first{-1, PdfRect{}};
    double partTop = column_.y;
    bool partEmpty = true;
    const auto close = [&] {
        const double bottom = column_.y - pad;
        const PdfRect box = rectFrom(column_.left, bottom, column_.left + column_.width, partTop);
        if (boxed)
            plan_.report.sheets[static_cast<std::size_t>(column_.sheet)].boxes.push_back(ReportBox{box, kSummaryFill, kSummaryRule, 0.5});
        if (first.first < 0) first = {column_.sheet, box};
        column_.y = bottom - (boxed ? kSummaryGap : 2.0);
        column_.empty = false;
    };
    for (const FlowLine& line : lines) {
        const double need = (partEmpty ? pad : line.gap) + lineHeight(line.size);
        if (!partEmpty && column_.y - need < column_.bottom + pad) {
            close();
            next_();
            partTop = column_.y;
            partEmpty = true;
        }
        column_.y -= partEmpty ? pad : line.gap;
        ReportSheet& sheet = plan_.report.sheets[static_cast<std::size_t>(column_.sheet)];
        sheet.texts.push_back(ReportText{PdfPoint{column_.left + pad + line.indent, column_.y - line.size * kTypedAscent}, line.size,
                                         line.text, line.colour});
        column_.y -= lineHeight(line.size);
        partEmpty = false;
    }
    if (!partEmpty) close();
    return first;
}

void Planner::connectors()
{
    const PdfSize sheet{std::max(options_.paper.width, options_.paper.height), std::min(options_.paper.width, options_.paper.height)};
    const double inner = sheet.width - 2.0 * kSummaryMargin;
    const double columnWidth = inner * kSummaryColumnShare;
    const double columnLeft = sheet.width - kSummaryMargin - columnWidth;
    for (const auto& [page, items] : byPage_) {
        std::map<int, PdfRect> placedOn;   // sheet -> where the page is on it
        const auto open = [&, page = page](bool continued) {
            double top = newSheet(sheet);
            const int at = static_cast<int>(plan_.report.sheets.size()) - 1;
            top = heading(at, top, worded(continued ? words_.pageContinued : words_.page, {QString::number(page + 1)}));
            const PdfRect area = rectFrom(kSummaryMargin, kSummaryMargin, columnLeft - kSummaryGutter, top);
            placedOn[at] = placePage(at, page, area);
            column_ = Column{at, columnLeft, columnWidth, top, kSummaryMargin, top, true};
        };
        next_ = [&] { open(true); };
        open(false);
        for (const std::size_t item : items) {
            const SummaryItem& it = content_.items[item];
            const auto [at, box] = place(blockOf(it, columnWidth), true);
            plan_.rows.push_back(SummaryPlan::Row{item, at, box});
            if (!it.rectFinite) continue;
            const SummaryPage& source = pages_[static_cast<std::size_t>(page)];
            const PdfRect placed = placedOn[at];
            const PdfRect target = intersected(mapRect(placedPageMatrix(source.cropBox, source.rotate, placed), it.rect), placed);
            if (!(target.size.width > 0.0 || target.size.height > 0.0)) continue;   // off the page: no line to draw
            // FROM the column's edge, level with the heading's middle; TO the rectangle's nearest point (guide A-95).
            const PdfPoint from{columnLeft, box.top() - kSummaryPad - kSummaryHeadingSize * 0.5};
            const PdfPoint to{std::clamp(from.x, target.left(), target.right()), std::clamp(from.y, target.bottom(), target.top())};
            ReportSheet& s = plan_.report.sheets[static_cast<std::size_t>(at)];
            s.boxes.push_back(ReportBox{target, std::nullopt, kSummaryInk, 0.75});
            s.lines.push_back(ReportLine{from, to, 0.75, kSummaryInk});
            s.boxes.push_back(ReportBox{rectFrom(to.x - 1.5, to.y - 1.5, to.x + 1.5, to.y + 1.5), kSummaryInk, std::nullopt, 0.0});
            plan_.connectors.push_back(SummaryPlan::Connector{item, at, from, to, target});
        }
    }
}

void Planner::separate()
{
    const PdfSize sheet{std::min(options_.paper.width, options_.paper.height), std::max(options_.paper.width, options_.paper.height)};
    const double width = sheet.width - 2.0 * kSummaryMargin;
    for (const auto& [page, items] : byPage_) {
        double top = newSheet(sheet);
        int at = static_cast<int>(plan_.report.sheets.size()) - 1;
        top = heading(at, top, worded(words_.page, {QString::number(page + 1)}));
        const PdfRect placed = placePage(at, page, rectFrom(kSummaryMargin, kSummaryMargin, sheet.width - kSummaryMargin, top));
        const SummaryPage& source = pages_[static_cast<std::size_t>(page)];
        const std::array<double, 6> m = placedPageMatrix(source.cropBox, source.rotate, placed);
        for (const std::size_t item : items) {
            const SummaryItem& it = content_.items[item];
            if (!it.rectFinite) continue;
            const PdfRect target = intersected(mapRect(m, it.rect), placed);
            if (target.size.width > 0.0 || target.size.height > 0.0) tag(item, at, target, placed);
        }
        const auto open = [&, page = page] {
            double listTop = newSheet(sheet);
            const int list = static_cast<int>(plan_.report.sheets.size()) - 1;
            listTop = heading(list, listTop, worded(words_.pageContinued, {QString::number(page + 1)}));
            column_ = Column{list, kSummaryMargin, width, listTop, kSummaryMargin, listTop, true};
        };
        next_ = open;
        open();
        for (const std::size_t item : items) {
            const auto [row, box] = place(blockOf(content_.items[item], width), true);
            plan_.rows.push_back(SummaryPlan::Row{item, row, box});
        }
    }
}

void Planner::commentsOnly()
{
    const PdfSize sheet{std::min(options_.paper.width, options_.paper.height), std::max(options_.paper.width, options_.paper.height)};
    const double width = sheet.width - 2.0 * kSummaryMargin;
    const auto open = [&] {
        const double top = newSheet(sheet);
        const int at = static_cast<int>(plan_.report.sheets.size()) - 1;
        column_ = Column{at, kSummaryMargin, width, top, kSummaryMargin, top, true};
    };
    next_ = open;
    open();
    int lastPage = -1;
    for (std::size_t item = 0; item < content_.items.size(); ++item) {
        const SummaryItem& it = content_.items[item];
        if (it.page != lastPage) {
            // The page's heading -- kept with the comment after it: both placed as one block when the column has room.
            std::vector<FlowLine> block{FlowLine{drawableText(worded(words_.page, {QString::number(it.page + 1)})), kSummaryPageHeadingSize,
                                                 kReportBlack, 0.0, 0.0}};
            double need = lineHeight(kSummaryPageHeadingSize) + 2.0 + 2.0 * kSummaryPad + lineHeight(kSummaryHeadingSize);
            if (!column_.empty && column_.y - need < column_.bottom) next_();
            place(block, false);
            lastPage = it.page;
        }
        const auto [at, box] = place(blockOf(it, width), true);
        plan_.rows.push_back(SummaryPlan::Row{item, at, box});
    }
}

void Planner::pagesNumbered()
{
    const PdfSize sheet{std::min(options_.paper.width, options_.paper.height), std::max(options_.paper.width, options_.paper.height)};
    for (const auto& [page, items] : byPage_) {
        double top = newSheet(sheet);
        const int at = static_cast<int>(plan_.report.sheets.size()) - 1;
        top = heading(at, top, worded(words_.page, {QString::number(page + 1)}));
        const PdfRect placed = placePage(at, page, rectFrom(kSummaryMargin, kSummaryMargin, sheet.width - kSummaryMargin, top));
        const SummaryPage& source = pages_[static_cast<std::size_t>(page)];
        const std::array<double, 6> m = placedPageMatrix(source.cropBox, source.rotate, placed);
        for (const std::size_t item : items) {
            const SummaryItem& it = content_.items[item];
            if (!it.rectFinite) continue;
            const PdfRect target = intersected(mapRect(m, it.rect), placed);
            if (target.size.width > 0.0 || target.size.height > 0.0) tag(item, at, target, placed);
        }
    }
}

Result<SummaryPlan> Planner::run()
{
    if (content_.items.empty()) return summaryError("error.summary.noComments");
    if (content_.items.size() > static_cast<std::size_t>(kMaxSummaryComments))
        return summaryError("error.summary.tooMany", QString::number(content_.items.size()));
    const double shortSide = std::min(options_.paper.width, options_.paper.height);
    if (!std::isfinite(options_.paper.width) || !std::isfinite(options_.paper.height) || shortSide < 4.0 * kSummaryMargin + 72.0
        || std::max(options_.paper.width, options_.paper.height) > 14400.0)
        return summaryError("error.summary.badPaper");
    for (std::size_t item = 0; item < content_.items.size(); ++item) {
        const int page = content_.items[item].page;
        if (page < 0 || page >= static_cast<int>(pages_.size())) return summaryError("error.summary.badPage", QString::number(page + 1));
        byPage_[page].push_back(item);
    }
    // EVERY STRING MADE DRAWABLE FIRST, so the first sheet can say how many characters are code points.
    title_ = drawableText(words_.title, &plan_.undrawable);
    drawn_.resize(content_.items.size());
    for (std::size_t item = 0; item < content_.items.size(); ++item)
        for (const SummaryEntry& entry : content_.items[item].entries)
            drawn_[item].emplace_back(drawableText(entry.heading, &plan_.undrawable), drawableText(entry.text, &plan_.undrawable));
    plan_.report.han = options_.han;

    switch (options_.layout) {
    case SummaryLayout::Connectors: connectors(); break;
    case SummaryLayout::Separate: separate(); break;
    case SummaryLayout::CommentsOnly: commentsOnly(); break;
    case SummaryLayout::PagesNumbered: pagesNumbered(); break;
    }
    if (tooMany_ || plan_.report.sheets.size() > static_cast<std::size_t>(kMaxReportSheets))
        return summaryError("error.summary.tooMany", QString::number(plan_.report.sheets.size()));
    return std::move(plan_);
}

} // namespace

Result<SummaryPlan> planSummary(const SummaryContent& content, const std::vector<SummaryPage>& pages, const SummaryOptions& options,
                                const SummaryWords& words)
{
    Planner planner(content, pages, options, words);
    return planner.run();
}

// ---- The CSV ---------------------------------------------------------------------------------------------------------------

QByteArray summaryCsv(const SummaryContent& content, const QStringList& headings)
{
    QByteArray out(kCsvByteOrderMark);
    out += csvRow(headings);
    for (const SummaryItem& item : content.items) {
        for (const SummaryEntry& entry : item.entries) {
            // Number, page, row, kind, author, date, status, text -- the text AS WRITTEN, any script: a CSV needs no face.
            out += csvRow({item.number > 0 ? QString::number(item.number) : QString(), QString::number(item.page + 1), entry.row,
                           entry.kindWord, entry.author, entry.date, entry.state, entry.text});
        }
    }
    return out;
}

} // namespace rawpage::core
