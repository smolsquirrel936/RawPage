#include "core/export/FlowDocument.h"

#include "core/doc/Annotation.h"

#include "core/text/LayoutAnalyzer.h"
#include "core/text/PageTextModel.h"
#include "core/text/TextSelection.h"

#include <QCryptographicHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>

#include <algorithm>
#include <cmath>
#include <map>
#include <optional>
#include <set>

namespace rawpage::core {
namespace {

using text::PageLayout;
using text::PageReading;
using text::PageTextModel;
using text::ReadingItem;
using text::Span;
using text::TextBlock;
using text::TextChar;
using text::TextLine;

constexpr char32_t kPlaceholder = text::kReplacementCharacter;
// Furniture by size alone is set at most this much of the body: a running head at 7.5 over a body of 12, never a
// headline at 11 over it.
constexpr double kFurnitureSize = 0.85;

QString scalarOf(char32_t cp)
{
    return QString::fromUcs4(&cp, 1);
}

double roundHalf(double size)
{
    return std::round(size * 2.0) / 2.0;
}

// Where a jump in the document lands, until `Builder::resolveAnchors` names the block there (Stage 8 guide I-58).
QString targetKey(const FlowLink& link)
{
    return QStringLiteral("@%1:%2").arg(link.page).arg(std::isfinite(link.top) ? QString::number(link.top, 'f', 2) : QStringLiteral("top"));
}

// The runs a span of the reading makes -- `ReflowText`'s rules (D5-5's hyphen, one space for a drawn one, a break inside
// a block a space) with what reflow leaves out kept: the face, the link, and an unmapped glyph as a PLACEHOLDER.
class RunBuilder {
public:
    RunBuilder(const PageReading& reading, const FlowPage& page) : reading_(reading), page_(page) {}

    std::vector<FlowRun> build(Span span)
    {
        runs_.clear();
        pendingSpace_ = false;
        lastHyphen_ = false;
        bool brokeLine = false;   // a line break since the last character written, the engine's own included
        for (int p = span.begin; p < span.end; ++p) {
            const ReadingItem::Kind before = p == span.begin ? ReadingItem::Kind::Char : reading_.breakBefore(p);
            if (before == ReadingItem::Kind::LineBreak || before == ReadingItem::Kind::BlockBreak) {
                brokeLine = true;
                if (!lastHyphen_) pendingSpace_ = true;
            } else if (before == ReadingItem::Kind::WordGap) {
                pendingSpace_ = true;
            }
            const TextChar& c = reading_.charAt(p);
            if (c.isGenerated() && (c.codepoint == U' ' || c.codepoint == U'\n' || c.codepoint == U'\r')) {
                if (c.codepoint != U' ') brokeLine = true;
                if (!(lastHyphen_ && brokeLine)) pendingSpace_ = true;
                continue;
            }
            const bool lineBreak = brokeLine;
            brokeLine = false;
            if (lastHyphen_ && lineBreak) {
                // `exam-` / `ple` joins; `North-` / `West` keeps its hyphen and takes no space (D5-5).
                if (!c.isUnmapped() && QChar::isLower(c.codepoint)) dropTrailingHyphen();
            }
            const FlowRun style = styleOf(c);
            // A WEB ADDRESS BROKEN OVER TWO LINES is one word (Stage 8 guide I-58): where the link goes on across the
            // break and the address holds its two halves joined, the break is no space.
            if (!(lastHyphen_ && lineBreak) && pendingSpace_ && !(lineBreak && continuesAddress(style, c))) appendSeparator();
            pendingSpace_ = false;
            if (c.isUnmapped()) {
                append(style, scalarOf(kPlaceholder));
                lastHyphen_ = false;
                continue;
            }
            append(style, scalarOf(c.codepoint));
            lastHyphen_ = c.isHyphen();
        }
        trimTail();
        return std::move(runs_);
    }

private:
    // `c`, after a line break, goes on with the address of the run before: same link, and the run's last word with `c`
    // joined to it is in the address.
    bool continuesAddress(const FlowRun& style, const TextChar& c) const
    {
        if (style.link.isEmpty() || c.isUnmapped() || runs_.empty() || runs_.back().link != style.link) return false;
        const QString& before = runs_.back().text;
        const qsizetype space = before.lastIndexOf(QLatin1Char(' '));
        const QString word = (space < 0 ? before : before.mid(space + 1)) + scalarOf(c.codepoint);
        return word.size() > 1 && style.link.contains(word);
    }

    FlowRun styleOf(const TextChar& c) const
    {
        FlowRun style;
        style.size = roundHalf(c.fontSize);
        style.colour = c.fill;
        if (const text::FontIdentity* font = reading_.model().fontOf(c)) {
            style.bold = font->isBold();
            style.italic = font->isItalic();
            style.face = FlowBuilder::faceOf(font->name);
        }
        const PdfPoint centre{c.box.left() + c.box.size.width / 2.0, c.box.bottom() + c.box.size.height / 2.0};
        for (const FlowLink& link : page_.links)
            if (link.rect.contains(centre)) {
                if (link.isInternal()) style.anchor = targetKey(link);
                else style.link = link.uri;
                break;
            }
        return style;
    }
    void append(const FlowRun& style, const QString& text)
    {
        if (text == QStringLiteral(" ") && (runs_.empty() || runs_.back().text.endsWith(QLatin1Char(' ')))) return;
        if (!runs_.empty() && runs_.back().sameStyle(style)) {
            runs_.back().text += text;
            return;
        }
        FlowRun run = style;
        run.text = text;
        runs_.push_back(std::move(run));
    }
    void appendSeparator()
    {
        if (runs_.empty()) return;
        QString& text = runs_.back().text;
        if (!text.endsWith(QLatin1Char(' '))) text += QLatin1Char(' ');
    }
    void dropTrailingHyphen()
    {
        if (runs_.empty()) return;
        QString& text = runs_.back().text;
        if (text.endsWith(QLatin1Char('-'))) text.chop(1);
    }
    void trimTail()
    {
        while (!runs_.empty()) {
            QString& tail = runs_.back().text;
            while (tail.endsWith(QLatin1Char(' '))) tail.chop(1);
            if (!tail.isEmpty()) break;
            runs_.pop_back();
        }
    }

    const PageReading& reading_;
    const FlowPage& page_;
    std::vector<FlowRun> runs_;
    bool pendingSpace_ = false;
    bool lastHyphen_ = false;
};

QString textOf(const std::vector<FlowRun>& runs)
{
    QString out;
    for (const FlowRun& run : runs) out += run.text;
    return out;
}

// A list marker standing alone: a line, or a table cell, that is nothing else.
const QRegularExpression& loneMarker()
{
    static const QRegularExpression pattern(QStringLiteral(
        "^(?:[\\x{2022}\\x{2023}\\x{25E6}\\x{2043}\\x{2219}\\x{25AA}\\x{25CF}\\x{25CB}\\x{2013}\\x{2014}*\\-]|\\d{1,3}[.)]|[a-z][.)]|[A-Z]\\)|[ivxlc]{1,6}[.)])$"));
    return pattern;
}

// A list marker at the start of a block, the space after it included: a bullet or dash, `12.`, `a)`, `iv.`, `B)`.
const QRegularExpression& markerPattern()
{
    static const QRegularExpression pattern(QStringLiteral(
        "^\\s*((?:[\\x{2022}\\x{2023}\\x{25E6}\\x{2043}\\x{2219}\\x{25AA}\\x{25CF}\\x{25CB}\\x{2013}\\x{2014}*\\-])|(?:\\d{1,3}[.)])|(?:[a-z][.)])|(?:[A-Z]\\))|"
        "(?:[ivxlc]{1,6}[.)]))\\s+(?=\\S)"));
    return pattern;
}

bool countsMarker(const QString& marker)
{
    return !marker.isEmpty() && marker.back() != QChar(0x2022) && (marker.endsWith(QLatin1Char('.')) || marker.endsWith(QLatin1Char(')')));
}

// The marker taken off the front of the runs: `length` characters, the space after it included.
void dropFront(std::vector<FlowRun>& runs, int length)
{
    while (length > 0 && !runs.empty()) {
        QString& text = runs.front().text;
        const int taken = std::min<int>(length, static_cast<int>(text.size()));
        text.remove(0, taken);
        length -= taken;
        if (text.isEmpty()) runs.erase(runs.begin());
    }
}

// What a furniture block is matched on across pages: its text, digits as one sign, case and spaces aside.
QString furnitureKey(const QString& text)
{
    static const QRegularExpression digits(QStringLiteral("\\d+"));
    QString key = text.simplified().toLower();
    key.replace(digits, QStringLiteral("#"));
    return key;
}

double medianLineSize(const PageLayout& layout, const TextBlock& block)
{
    std::vector<double> sizes;
    for (const int line : block.lines) sizes.push_back(layout.lines[static_cast<std::size_t>(line)].fontSize);
    if (sizes.empty()) return 0.0;
    std::nth_element(sizes.begin(), sizes.begin() + static_cast<std::ptrdiff_t>(sizes.size() / 2), sizes.end());
    return sizes[sizes.size() / 2];
}

// Edges along one axis, near ones made one.
std::vector<double> mergedEdges(std::vector<double> edges, double near)
{
    std::sort(edges.begin(), edges.end());
    std::vector<double> out;
    for (const double edge : edges)
        if (out.empty() || edge - out.back() > near) out.push_back(edge);
        else out.back() = (out.back() + edge) / 2.0;
    return out;
}

int intervalOf(const std::vector<double>& edges, double at)
{
    for (std::size_t i = 0; i + 1 < edges.size(); ++i)
        if (at >= edges[i] && at <= edges[i + 1]) return static_cast<int>(i);
    return -1;
}

struct PageWork {
    const FlowPage* in = nullptr;
    std::shared_ptr<const PageReading> reading;
    std::set<int> furniture;     // block indices
};

class Builder {
public:
    explicit Builder(const std::vector<FlowPage>& pages) : pages_(pages) {}

    FlowDocument run(const QString& title)
    {
        flow_.title = title;
        flow_.pages = static_cast<int>(pages_.size());
        for (const FlowPage& page : pages_) {
            PageWork work;
            work.in = &page;
            if (page.model) {
                const std::shared_ptr<const PageTextModel> model = page.figures.empty() ? page.model : withoutFigures(*page.model, page.figures);
                work.reading = PageReading::build(model);
                flow_.unmapped += static_cast<int>(model->unmappedCount());
            } else {
                ++flow_.pagesUnread;
            }
            if (!page.headings.empty()) tagged_ = true;
            work_.push_back(std::move(work));
        }
        flow_.bodySize = bodySize();
        findFurniture();
        headingSizes();
        for (PageWork& work : work_) {
            emitLayout(work);
            emitPage(work);
        }
        resolveAnchors();
        return std::move(flow_);
    }

private:
    // THE PAGE WITHOUT ITS FIGURES' TEXT (Stage 8 guide I-62): every character whose centre stands in a figure placed as
    // a picture is the picture's. The fonts keep their indices -- each is added in order, and they are distinct already.
    static std::shared_ptr<const PageTextModel> withoutFigures(const PageTextModel& model, const std::vector<PdfRect>& figures)
    {
        auto out = std::make_shared<PageTextModel>(model.pageIndex());
        for (const text::FontIdentity& font : model.fonts()) (void)out->addFont(font);
        for (const TextChar& c : model.chars()) {
            const PdfPoint centre{c.box.left() + c.box.size.width / 2.0, c.box.bottom() + c.box.size.height / 2.0};
            if (std::none_of(figures.begin(), figures.end(), [&](const PdfRect& figure) { return figure.contains(centre); }))
                out->append(c);
        }
        for (const PdfRect& rule : model.rules()) out->addRule(rule);
        for (const text::PageFill& fill : model.fills()) out->addFill(fill);
        return out;
    }

    // THE JUMPS IN THE DOCUMENT (Stage 8 guide I-58): each place a run jumps to is given to the block that stands there --
    // the nearest whose top is at or below the place, on its page; the page's first when the place is its top or above
    // every block -- and named; a place on a page not exported is no jump.
    void resolveAnchors()
    {
        std::map<QString, QString> names;   // target key -> block anchor, empty for none
        const auto nameOf = [&](const QString& key) -> QString {
            if (const auto known = names.find(key); known != names.end()) return known->second;
            const qsizetype colon = key.indexOf(QLatin1Char(':'));
            const int page = key.mid(1, colon - 1).toInt();
            bool finiteTop = false;
            const double top = key.mid(colon + 1).toDouble(&finiteTop);
            FlowBlock* first = nullptr;
            FlowBlock* best = nullptr;
            for (FlowBlock& block : flow_.blocks) {
                if (block.page != page || block.kind == FlowKind::PageBreak) continue;
                if (first == nullptr) first = &block;
                if (finiteTop && block.box.top() <= top + 1.0 && (best == nullptr || block.box.top() > best->box.top())) best = &block;
            }
            FlowBlock* target = best != nullptr ? best : first;
            QString name;
            if (target != nullptr) {
                if (target->anchor.isEmpty()) target->anchor = QStringLiteral("_RawPage%1").arg(++anchors_);
                name = target->anchor;
            }
            names.emplace(key, name);
            return name;
        };
        const auto resolve = [&](std::vector<FlowRun>& runs) {
            for (FlowRun& run : runs)
                if (run.anchor.startsWith(QLatin1Char('@'))) run.anchor = nameOf(run.anchor);
        };
        for (std::size_t b = 0; b < flow_.blocks.size(); ++b) {
            resolve(flow_.blocks[b].runs);
            for (FlowCell& cell : flow_.blocks[b].cells) resolve(cell.runs);
        }
    }

    // THE FILL A BLOCK STANDS ON (Stage 8 guide I-61): the smallest filled rectangle holding nine tenths of its box.
    static std::optional<std::uint32_t> shadingOf(const PageTextModel& model, const PdfRect& box)
    {
        const double area = box.size.width * box.size.height;
        if (!(area > 0.0)) return std::nullopt;
        const text::PageFill* best = nullptr;
        for (const text::PageFill& fill : model.fills()) {
            const double w = std::min(box.right(), fill.box.right()) - std::max(box.left(), fill.box.left());
            const double h = std::min(box.top(), fill.box.top()) - std::max(box.bottom(), fill.box.bottom());
            if (w <= 0.0 || h <= 0.0 || w * h < 0.9 * area) continue;
            if (best == nullptr || fill.box.size.width * fill.box.size.height < best->box.size.width * best->box.size.height) best = &fill;
        }
        if (best == nullptr) return std::nullopt;
        return best->argb | 0xFF000000u;
    }

    // The size most mapped, shown characters are set in, every page counted.
    double bodySize() const
    {
        std::map<double, long long> count;
        for (const PageWork& work : work_) {
            if (!work.reading) continue;
            for (const TextChar& c : work.reading->model().chars())
                if (!c.isGenerated() && !c.isUnmapped() && c.fontSize > 0.0 && !QChar::isSpace(c.codepoint)) ++count[roundHalf(c.fontSize)];
        }
        double best = 0.0;
        long long most = -1;
        for (const auto& [size, n] : count)
            if (n > most) {
                most = n;
                best = size;
            }
        return best;
    }

    bool inMargin(const FlowPage& page, const PdfRect& box) const
    {
        const double margin = page.box.size.height * FlowBuilder::kFurnitureMargin;
        return box.bottom() >= page.box.top() - margin || box.top() <= page.box.bottom() + margin;
    }

    QString blockText(const PageWork& work, int block) const
    {
        RunBuilder runs(*work.reading, *work.in);
        return textOf(runs.build(work.reading->blockSpan(block))).simplified();
    }

    // A block of one line in a margin, set smaller than the body or repeated in that margin of another page.
    void findFurniture()
    {
        std::map<QString, std::set<int>> pagesOf;
        std::vector<std::vector<std::pair<int, QString>>> candidates(work_.size());
        for (std::size_t w = 0; w < work_.size(); ++w) {
            const PageWork& work = work_[w];
            if (!work.reading) continue;
            const PageLayout& layout = work.reading->layout();
            for (const int block : layout.order) {
                const TextBlock& b = layout.blocks[static_cast<std::size_t>(block)];
                if (b.kind != text::BlockKind::Text || b.lines.size() != 1 || !inMargin(*work.in, b.box)) continue;
                const QString key = furnitureKey(blockText(work, block));
                if (key.isEmpty()) continue;
                candidates[w].emplace_back(block, key);
                pagesOf[key].insert(static_cast<int>(w));
            }
        }
        for (std::size_t w = 0; w < work_.size(); ++w) {
            PageWork& work = work_[w];
            for (const auto& [block, key] : candidates[w]) {
                const double size = medianLineSize(work.reading->layout(), work.reading->layout().blocks[static_cast<std::size_t>(block)]);
                const bool smaller = flow_.bodySize > 0.0 && size <= flow_.bodySize * kFurnitureSize;
                if (smaller || pagesOf[key].size() > 1) {
                    work.furniture.insert(block);
                    ++flow_.furnitureLeftOut;
                }
            }
        }
    }

    // Whether a block reads as a heading by its geometry, and its size if so.
    std::optional<double> headingSize(const PageWork& work, int block, const QString& text) const
    {
        const PageLayout& layout = work.reading->layout();
        const TextBlock& b = layout.blocks[static_cast<std::size_t>(block)];
        if (b.kind != text::BlockKind::Text || static_cast<int>(b.lines.size()) > FlowBuilder::kMaxHeadingLines) return std::nullopt;
        if (text.isEmpty() || text.size() > 200 || markerPattern().match(text).hasMatch()) return std::nullopt;
        // Writing set top to bottom is a page's body, as `cjk-vertical.pdf` sets it: a heading here is read across.
        for (const int line : b.lines)
            if (layout.lines[static_cast<std::size_t>(line)].direction == text::WritingDirection::TopToBottom) return std::nullopt;
        const double size = roundHalf(medianLineSize(layout, b));
        if (flow_.bodySize <= 0.0) return std::nullopt;
        // LARGER than the body: a heading where it opens its page, or where what follows it is set smaller -- text set
        // large throughout, as a page of CJK beside a small Latin headline is, is the page's body, not its headings.
        if (size >= flow_.bodySize * 1.12) {
            const std::vector<int>& order = layout.order;
            const auto at = std::find(order.begin(), order.end(), block);
            const auto opens = std::find_if(order.begin(), order.end(), [&](int other) { return work.furniture.count(other) == 0U; });
            if (opens != order.end() && *opens == block) return size;
            for (auto next = at == order.end() ? at : at + 1; next != order.end(); ++next) {
                if (work.furniture.count(*next) != 0U) continue;
                const double after = roundHalf(medianLineSize(layout, layout.blocks[static_cast<std::size_t>(*next)]));
                if (after < size - 0.25) return size;
                break;
            }
            return std::nullopt;
        }
        // Bold throughout, a line or two -- one when set smaller than the body, though never as small as furniture --
        // and no sentence ended.
        if (size <= flow_.bodySize * kFurnitureSize || b.lines.size() > 2) return std::nullopt;
        if (size < flow_.bodySize - 0.25 && b.lines.size() > 1) return std::nullopt;
        const QChar last = text.back();
        if (last == QLatin1Char('.') || last == QLatin1Char(',') || last == QLatin1Char(';') || last == QLatin1Char(':')) return std::nullopt;
        const Span span = work.reading->blockSpan(block);
        int mapped = 0;
        for (int p = span.begin; p < span.end; ++p) {
            const TextChar& c = work.reading->charAt(p);
            if (c.isGenerated() || c.isUnmapped() || QChar::isSpace(c.codepoint)) continue;
            const text::FontIdentity* font = work.reading->model().fontOf(c);
            if (font == nullptr || !font->isBold()) return std::nullopt;
            ++mapped;
        }
        if (mapped == 0) return std::nullopt;
        return size;
    }

    void headingSizes()
    {
        if (tagged_) return;
        std::set<double, std::greater<>> sizes;
        for (const PageWork& work : work_) {
            if (!work.reading) continue;
            for (const int block : work.reading->layout().order) {
                if (work.furniture.count(block) != 0U) continue;
                if (const std::optional<double> size = headingSize(work, block, blockText(work, block))) sizes.insert(*size);
            }
        }
        int level = 0;
        for (const double size : sizes) levels_[size] = std::min(6, ++level);
    }

    std::optional<int> taggedLevel(const FlowPage& page, const TextBlock& block) const
    {
        for (const FlowHeadingHint& hint : page.headings) {
            const bool across = hint.at.x >= block.box.left() - 2.0 && hint.at.x <= block.box.right();
            const bool down = hint.at.y >= block.box.bottom() && hint.at.y <= block.box.top() + 2.0;
            if (across && down) return std::clamp(hint.level, 1, 6);
        }
        return std::nullopt;
    }

    void emitLayout(const PageWork& work)
    {
        FlowLayoutPage page;
        page.page = work.in->page;
        page.box = work.in->box;
        page.quarters = work.in->quarters;
        page.backdrop = work.in->backdrop;
        if (work.reading) {
            const PageLayout& layout = work.reading->layout();
            for (std::size_t l = 0; l < layout.lines.size(); ++l) {
                const TextLine& line = layout.lines[l];
                const Span span = work.reading->lineSpan(static_cast<int>(l));
                QString text;
                const TextChar* styled = nullptr;   // the first character the content drew
                // The pieces (Stage 8 T16): the same text, cut where two drawn characters stand far apart.
                const bool vertical = line.direction == text::WritingDirection::TopToBottom;
                std::vector<FlowPiece> pieces;
                FlowPiece piece;
                bool placed = false;
                const TextChar* previous = nullptr;
                const auto closePiece = [&] {
                    piece.text = piece.text.trimmed();
                    if (placed && !piece.text.isEmpty()) pieces.push_back(piece);
                    piece = FlowPiece{};
                    placed = false;
                };
                const auto space = [&] {
                    if (!text.endsWith(QLatin1Char(' '))) text += QLatin1Char(' ');
                    if (!piece.text.isEmpty() && !piece.text.endsWith(QLatin1Char(' '))) piece.text += QLatin1Char(' ');
                };
                for (int p = span.begin; p < span.end; ++p) {
                    const TextChar& c = work.reading->charAt(p);
                    if (styled == nullptr && !c.isGenerated()) styled = &c;
                    if (!c.isGenerated() && previous != nullptr && !vertical) {
                        const double gap = std::max(c.box.left() - previous->box.right(), previous->box.left() - c.box.right());
                        if (gap > FlowBuilder::kPieceGap * line.fontSize) closePiece();
                    }
                    if (p > span.begin && work.reading->breakBefore(p) == ReadingItem::Kind::WordGap) space();
                    if (c.isGenerated() && QChar::isSpace(c.codepoint)) {
                        space();
                        continue;
                    }
                    const QString glyph = scalarOf(c.isUnmapped() ? kPlaceholder : c.codepoint);
                    text += glyph;
                    piece.text += glyph;
                    if (!c.isGenerated()) {
                        piece.left = placed ? std::min(piece.left, c.box.left()) : c.box.left();
                        piece.right = placed ? std::max(piece.right, c.box.right()) : c.box.right();
                        if (!placed) piece.colour = c.fill;
                        piece.invisible = placed ? piece.invisible && c.isInvisible() : c.isInvisible();
                        placed = true;
                        previous = &c;
                    }
                }
                closePiece();
                text = text.trimmed();
                if (text.isEmpty()) continue;
                FlowLine out;
                out.text = text;
                out.left = line.box.left();
                out.right = line.box.right();
                out.baseline = line.baseline;
                out.size = line.fontSize;
                out.bottom = line.box.bottom();
                out.top = line.box.top();
                out.vertical = vertical;
                out.pieces = std::move(pieces);
                if (styled != nullptr)
                    if (const text::FontIdentity* font = work.reading->model().fontOf(*styled)) {
                        out.face = FlowBuilder::faceOf(font->name);
                        out.bold = font->isBold();
                        out.italic = font->isItalic();
                    }
                page.lines.push_back(std::move(out));
            }
            std::stable_sort(page.lines.begin(), page.lines.end(), [](const FlowLine& a, const FlowLine& b) {
                const double near = std::max(1.0, std::min(a.size, b.size) * 0.5);
                if (std::abs(a.baseline - b.baseline) > near) return a.baseline > b.baseline;
                return a.left < b.left;
            });
        }
        flow_.layout.push_back(std::move(page));
    }

    // MARKERS SET APART: a block whose every line is a lone list marker -- bullets or numbers in a column of their own,
    // set far enough left of their text that the layout reads them as a column -- paired, line by line, with the line
    // on the same baseline just to its right. Answers the marker of each paired text line, by line index.
    std::map<int, QString> pairedMarkers(const PageWork& work, std::set<int>& consumed) const
    {
        const QRegularExpression& lone = loneMarker();
        const PageLayout& layout = work.reading->layout();
        std::map<int, QString> markers;   // marker line -> its text
        for (const int block : layout.order) {
            const TextBlock& b = layout.blocks[static_cast<std::size_t>(block)];
            if (b.kind != text::BlockKind::Text || work.furniture.count(block) != 0U || b.lines.empty()) continue;
            std::map<int, QString> here;
            for (const int line : b.lines) {
                const QString text = lineText(work, line).simplified();
                if (!lone.match(text).hasMatch()) {
                    here.clear();
                    break;
                }
                here[line] = text;
            }
            markers.insert(here.begin(), here.end());
        }
        std::map<int, QString> paired;
        if (markers.empty()) return paired;
        for (const int block : layout.order) {
            const TextBlock& b = layout.blocks[static_cast<std::size_t>(block)];
            if (b.kind != text::BlockKind::Text || work.furniture.count(block) != 0U) continue;
            for (const int line : b.lines) {
                if (markers.count(line) != 0U) continue;
                const TextLine& l = layout.lines[static_cast<std::size_t>(line)];
                for (const auto& [markerLine, text] : markers) {
                    if (consumed.count(markerLine) != 0U) continue;
                    const TextLine& m = layout.lines[static_cast<std::size_t>(markerLine)];
                    const double near = std::max(1.0, std::min(l.fontSize, m.fontSize) * 0.5);
                    const double gap = l.box.left() - m.box.right();
                    if (std::abs(l.baseline - m.baseline) <= near && gap > 0.0 && gap <= std::max(l.fontSize, m.fontSize) * 4.0) {
                        paired[line] = text;
                        consumed.insert(markerLine);
                        break;
                    }
                }
            }
        }
        return paired;
    }

    // AN UNRULED TABLE THE LAYOUT READ AS COLUMNS: blocks next to one another in reading order, each of two or more
    // short lines and no list marker, side by side, every line of each on a baseline of the first's. Its numbers set
    // flush right, such a table has no common left edges for `LayoutAnalyzer`'s unruled rule, and each column comes out
    // a block of its own. Answers each such run of blocks, the first block first.
    std::vector<std::vector<int>> columnTables(const PageWork& work) const
    {
        const PageLayout& layout = work.reading->layout();
        const auto shortCells = [&](int block) {
            const TextBlock& b = layout.blocks[static_cast<std::size_t>(block)];
            if (b.kind != text::BlockKind::Text || b.lines.size() < 2 || work.furniture.count(block) != 0U) return false;
            for (const int line : b.lines) {
                const QString text = lineText(work, line).simplified();
                if (text.isEmpty() || text.size() > 24 || text.count(QLatin1Char(' ')) > 2 || markerPattern().match(text + QStringLiteral(" x")).hasMatch())
                    return false;
            }
            return true;
        };
        const auto onBaselines = [&](int block, int first) {
            for (const int line : layout.blocks[static_cast<std::size_t>(block)].lines) {
                const TextLine& l = layout.lines[static_cast<std::size_t>(line)];
                bool found = false;
                for (const int other : layout.blocks[static_cast<std::size_t>(first)].lines) {
                    const TextLine& o = layout.lines[static_cast<std::size_t>(other)];
                    if (std::abs(o.baseline - l.baseline) <= std::max(1.0, std::min(o.fontSize, l.fontSize) * 0.5)) found = true;
                }
                if (!found) return false;
            }
            return true;
        };
        std::vector<std::vector<int>> out;
        const std::vector<int>& order = layout.order;
        for (std::size_t i = 0; i < order.size();) {
            if (!shortCells(order[i])) {
                ++i;
                continue;
            }
            std::vector<int> run{order[i]};
            std::size_t j = i + 1;
            while (j < order.size() && shortCells(order[j])) {
                const PdfRect& previous = layout.blocks[static_cast<std::size_t>(run.back())].box;
                const PdfRect& box = layout.blocks[static_cast<std::size_t>(order[j])].box;
                const bool beside = box.left() >= previous.right() - 1.0 && box.bottom() < previous.top() && box.top() > previous.bottom();
                if (!beside || !onBaselines(order[j], run.front())) break;
                run.push_back(order[j]);
                ++j;
            }
            if (run.size() >= 2) out.push_back(run);
            i = std::max(j, i + 1);
        }
        return out;
    }

    // The table such a run of blocks is: a column for each block, a row for each of the first block's lines.
    FlowBlock columnTable(const PageWork& work, const std::vector<int>& run) const
    {
        const PageLayout& layout = work.reading->layout();
        RunBuilder builder(*work.reading, *work.in);
        FlowBlock out;
        out.kind = FlowKind::Table;
        out.page = work.in->page;
        const TextBlock& first = layout.blocks[static_cast<std::size_t>(run.front())];
        std::vector<double> baselines;
        for (const int line : first.lines) baselines.push_back(layout.lines[static_cast<std::size_t>(line)].baseline);
        std::sort(baselines.begin(), baselines.end(), std::greater<>());
        out.rows = static_cast<int>(baselines.size());
        out.columns = static_cast<int>(run.size());
        double left = first.box.left(), bottom = first.box.bottom(), right = first.box.right(), top = first.box.top();
        std::map<std::pair<int, int>, FlowCell> cells;
        for (std::size_t c = 0; c < run.size(); ++c) {
            const TextBlock& b = layout.blocks[static_cast<std::size_t>(run[c])];
            left = std::min(left, b.box.left());
            bottom = std::min(bottom, b.box.bottom());
            right = std::max(right, b.box.right());
            top = std::max(top, b.box.top());
            for (const int line : b.lines) {
                const TextLine& l = layout.lines[static_cast<std::size_t>(line)];
                int row = 0;
                for (std::size_t r = 1; r < baselines.size(); ++r)
                    if (std::abs(baselines[r] - l.baseline) < std::abs(baselines[static_cast<std::size_t>(row)] - l.baseline)) row = static_cast<int>(r);
                FlowCell& cell = cells[{row, static_cast<int>(c)}];
                cell.row = row;
                cell.column = static_cast<int>(c);
                for (FlowRun& piece : builder.build(work.reading->lineSpan(line))) cell.runs.push_back(std::move(piece));
            }
        }
        for (int r = 0; r < out.rows; ++r)
            for (int c = 0; c < out.columns; ++c) {
                FlowCell& cell = cells[{r, c}];
                cell.row = r;
                cell.column = c;
            }
        for (auto& [at, cell] : cells) out.cells.push_back(std::move(cell));
        out.box = PdfRect{{left, bottom}, {right - left, top - bottom}};
        return out;
    }

    QString lineText(const PageWork& work, int line) const
    {
        RunBuilder runs(*work.reading, *work.in);
        return textOf(runs.build(work.reading->lineSpan(line)));
    }

    void emitPage(const PageWork& work)
    {
        std::vector<FlowBlock> blocks;
        if (work.reading) {
            const PageLayout& layout = work.reading->layout();
            RunBuilder builder(*work.reading, *work.in);
            std::set<int> consumed;   // marker lines paired with their text
            const std::map<int, QString> paired = pairedMarkers(work, consumed);
            std::map<int, std::vector<int>> columnRuns;   // by their first block
            std::set<int> inColumnRun;
            for (std::vector<int>& run : columnTables(work)) {
                inColumnRun.insert(run.begin(), run.end());
                columnRuns[run.front()] = std::move(run);
            }
            // One stretch of a block's lines [first, last], as a list item when `marker` is given.
            const auto emitLines = [&](int block, std::size_t first, std::size_t last, const QString* marker) {
                const TextBlock& b = layout.blocks[static_cast<std::size_t>(block)];
                const bool whole = first == 0 && last + 1 == b.lines.size();
                FlowBlock out;
                out.page = work.in->page;
                const TextLine& head = layout.lines[static_cast<std::size_t>(b.lines[first])];
                out.box = head.box;
                for (std::size_t i = first; i <= last; ++i) {
                    const PdfRect& box = layout.lines[static_cast<std::size_t>(b.lines[i])].box;
                    const double left = std::min(out.box.left(), box.left()), bottom = std::min(out.box.bottom(), box.bottom());
                    const double right = std::max(out.box.right(), box.right()), top = std::max(out.box.top(), box.top());
                    out.box = PdfRect{{left, bottom}, {right - left, top - bottom}};
                }
                out.rightToLeft = head.direction == text::WritingDirection::RightToLeft;
                out.runs = builder.build(Span{work.reading->lineSpan(b.lines[first]).begin, work.reading->lineSpan(b.lines[last]).end});
                if (out.runs.empty()) return;
                const QString text = textOf(out.runs);
                const QRegularExpressionMatch match = markerPattern().match(text);
                if (marker != nullptr) {
                    out.kind = FlowKind::ListItem;
                    out.marker = *marker;
                    out.ordered = countsMarker(out.marker);
                } else if (match.hasMatch()) {
                    out.kind = FlowKind::ListItem;
                    out.marker = match.captured(1);
                    out.ordered = countsMarker(out.marker);
                    dropFront(out.runs, static_cast<int>(match.capturedLength(0)));
                } else if (tagged_) {
                    if (const std::optional<int> level = taggedLevel(*work.in, b)) {
                        out.kind = FlowKind::Heading;
                        out.level = *level;
                    }
                } else if (whole) {
                    if (const std::optional<double> size = headingSize(work, block, text.simplified())) {
                        out.kind = FlowKind::Heading;
                        out.level = levels_.count(*size) != 0U ? levels_.at(*size) : 6;
                    }
                }
                blocks.push_back(std::move(out));
            };
            for (const int block : layout.order) {
                if (work.furniture.count(block) != 0U) continue;
                if (const auto run = columnRuns.find(block); run != columnRuns.end()) {
                    blocks.push_back(columnTable(work, run->second));
                    continue;
                }
                if (inColumnRun.count(block) != 0U) continue;
                const TextBlock& b = layout.blocks[static_cast<std::size_t>(block)];
                if (b.kind == text::BlockKind::Table) {
                    std::optional<FlowBlock> table = tableOf(work, block);
                    if (!table) continue;
                    // A "table" of two columns whose first holds nothing but list markers is a LIST, its markers set
                    // apart: an item for each row.
                    bool list = table->columns == 2 && !table->ruled;
                    for (const FlowCell& cell : table->cells)
                        if (cell.column == 0 && !loneMarker().match(cell.text().simplified()).hasMatch()) list = false;
                    if (!list) {
                        blocks.push_back(std::move(*table));
                        continue;
                    }
                    for (int row = 0; row < table->rows; ++row) {
                        FlowBlock item;
                        item.kind = FlowKind::ListItem;
                        item.page = table->page;
                        item.box = table->box;
                        for (const FlowCell& cell : table->cells) {
                            if (cell.row != row) continue;
                            if (cell.column == 0) item.marker = cell.text().simplified();
                            else item.runs = cell.runs;
                        }
                        if (item.runs.empty()) continue;
                        item.ordered = countsMarker(item.marker);
                        blocks.push_back(std::move(item));
                    }
                    continue;
                }
                if (b.lines.empty()) continue;
                // A block of markers every one of which found its text is said with that text.
                if (std::all_of(b.lines.begin(), b.lines.end(), [&](int line) { return consumed.count(line) != 0U; })) continue;
                // A block cut at each line a marker was paired with -- and, in a block that opens with a marker of its
                // own, at each later line that opens with one: a list the layout read as one block.
                const bool opensList = b.lines.size() > 1 && paired.count(b.lines.front()) == 0U
                                       && markerPattern().match(lineText(work, b.lines.front())).hasMatch();
                std::size_t start = 0;
                const QString* marker = nullptr;
                for (std::size_t i = 0; i < b.lines.size(); ++i) {
                    const auto found = paired.find(b.lines[i]);
                    const bool cut = found != paired.end()
                                     || (opensList && i > 0 && markerPattern().match(lineText(work, b.lines[i])).hasMatch());
                    if (!cut) continue;
                    if (i > start) emitLines(block, start, i - 1, marker);
                    start = i;
                    marker = found != paired.end() ? &found->second : nullptr;
                }
                emitLines(block, start, b.lines.size() - 1, marker);
            }
        }
        // Stage 8 guide I-61: a block set on a filled rectangle keeps the fill.
        if (work.reading && !work.reading->model().fills().empty())
            for (FlowBlock& block : blocks)
                if (block.kind == FlowKind::Heading || block.kind == FlowKind::Paragraph || block.kind == FlowKind::ListItem)
                    block.shading = shadingOf(work.reading->model(), block.box);
        // Pictures, each before the first block that starts below its top.
        for (const FlowPicture& picture : work.in->pictures) {
            FlowBlock out;
            out.kind = FlowKind::Picture;
            out.page = work.in->page;
            out.box = picture.box;
            out.picture = static_cast<int>(flow_.pictures.size());
            flow_.pictures.push_back(picture);
            auto at = std::find_if(blocks.begin(), blocks.end(), [&](const FlowBlock& b) {
                return b.kind != FlowKind::Picture && b.box.top() < picture.box.top() - 1.0;
            });
            blocks.insert(at, std::move(out));
        }
        if (blocks.empty()) return;
        if (!flow_.blocks.empty()) {
            FlowBlock pageBreak;
            pageBreak.kind = FlowKind::PageBreak;
            pageBreak.page = work.in->page;
            flow_.blocks.push_back(std::move(pageBreak));
        }
        for (FlowBlock& block : blocks) flow_.blocks.push_back(std::move(block));
    }

    // A table block: a cell for each line, rows by baseline, columns by the rules or the lines' edges.
    std::optional<FlowBlock> tableOf(const PageWork& work, int block)
    {
        const PageLayout& layout = work.reading->layout();
        const TextBlock& b = layout.blocks[static_cast<std::size_t>(block)];
        const text::TableGrid* grid = nullptr;
        for (const text::TableGrid& g : layout.tables)
            if (g.block == block) grid = &g;
        FlowBlock out;
        out.kind = FlowKind::Table;
        out.page = work.in->page;
        out.box = grid != nullptr ? grid->box : b.box;
        out.ruled = grid != nullptr && grid->ruled;

        struct Piece {
            int line = 0;
            PdfRect box;
            double baseline = 0.0;
            double size = 0.0;
        };
        std::vector<Piece> pieces;
        for (const int line : b.lines) {
            const TextLine& l = layout.lines[static_cast<std::size_t>(line)];
            pieces.push_back(Piece{line, l.box, l.baseline, l.fontSize});
        }
        if (pieces.empty()) return std::nullopt;

        // The rules inside the grid, when the page drew them as rules.
        std::vector<double> xs, ys;
        std::vector<PdfRect> verticals, horizontals;
        if (out.ruled) {
            for (const PdfRect& rule : work.reading->model().rules()) {
                const bool vertical = rule.size.height > rule.size.width;
                const PdfRect grown{{out.box.left() - 2.0, out.box.bottom() - 2.0}, {out.box.size.width + 4.0, out.box.size.height + 4.0}};
                const PdfPoint mid{rule.left() + rule.size.width / 2.0, rule.bottom() + rule.size.height / 2.0};
                if (!grown.contains(mid)) continue;
                if (vertical) {
                    verticals.push_back(rule);
                    xs.push_back(mid.x);
                } else {
                    horizontals.push_back(rule);
                    ys.push_back(mid.y);
                }
            }
        }
        xs = mergedEdges(std::move(xs), 2.0);
        ys = mergedEdges(std::move(ys), 2.0);
        const bool byRules = xs.size() >= 2 && ys.size() >= 2;

        std::vector<double> columnEdges;   // left to right
        std::vector<double> rowEdges;      // TOP to bottom
        if (byRules) {
            columnEdges = xs;
            rowEdges.assign(ys.rbegin(), ys.rend());
        } else {
            // Columns: the lines' extents where they overlap made one, the gaps between them the edges.
            std::vector<std::pair<double, double>> spans;
            for (const Piece& piece : pieces) spans.emplace_back(piece.box.left(), piece.box.right());
            std::sort(spans.begin(), spans.end());
            std::vector<std::pair<double, double>> merged;
            for (const auto& span : spans)
                if (merged.empty() || span.first > merged.back().second + 1.0) merged.push_back(span);
                else merged.back().second = std::max(merged.back().second, span.second);
            columnEdges.push_back(merged.front().first - 1.0);
            for (std::size_t i = 1; i < merged.size(); ++i) columnEdges.push_back((merged[i - 1].second + merged[i].first) / 2.0);
            columnEdges.push_back(merged.back().second + 1.0);
            // Rows: the lines' baselines, near ones made one, top to bottom.
            std::vector<double> baselines;
            for (const Piece& piece : pieces) baselines.push_back(piece.baseline);
            const double near = std::max(1.0, flow_.bodySize > 0.0 ? flow_.bodySize * 0.5 : 4.0);
            std::vector<double> rows = mergedEdges(std::move(baselines), near);
            std::reverse(rows.begin(), rows.end());
            rowEdges.push_back(rows.front() + near * 4.0);
            for (std::size_t i = 1; i < rows.size(); ++i) rowEdges.push_back((rows[i - 1] + rows[i]) / 2.0);
            rowEdges.push_back(rows.back() - near * 4.0);
        }
        out.columns = std::max(1, static_cast<int>(columnEdges.size()) - 1);
        out.rows = std::max(1, static_cast<int>(rowEdges.size()) - 1);

        // Whether the rule between columns c and c + 1 crosses row r (and so ends a span), and the rule between rows.
        const auto columnRule = [&](int r, int c) {
            if (!byRules) return true;
            const double x = columnEdges[static_cast<std::size_t>(c + 1)];
            const double mid = (rowEdges[static_cast<std::size_t>(r)] + rowEdges[static_cast<std::size_t>(r + 1)]) / 2.0;
            for (const PdfRect& rule : verticals)
                if (std::abs(rule.left() + rule.size.width / 2.0 - x) <= 2.0 && mid >= rule.bottom() - 1.0 && mid <= rule.top() + 1.0) return true;
            return false;
        };
        const auto rowRule = [&](int r, int c) {
            if (!byRules) return true;
            const double y = rowEdges[static_cast<std::size_t>(r + 1)];
            const double mid = (columnEdges[static_cast<std::size_t>(c)] + columnEdges[static_cast<std::size_t>(c + 1)]) / 2.0;
            for (const PdfRect& rule : horizontals)
                if (std::abs(rule.bottom() + rule.size.height / 2.0 - y) <= 2.0 && mid >= rule.left() - 1.0 && mid <= rule.right() + 1.0) return true;
            return false;
        };

        RunBuilder builder(*work.reading, *work.in);
        // THE REGIONS the rules close: grid places no rule parts, joined -- each a cell, its spans its extent. Unruled,
        // every place is its own region.
        const int rows = out.rows, columns = out.columns;
        std::vector<int> root(static_cast<std::size_t>(rows * columns));
        for (std::size_t i = 0; i < root.size(); ++i) root[i] = static_cast<int>(i);
        const auto find = [&root](int i) {
            while (root[static_cast<std::size_t>(i)] != i) i = root[static_cast<std::size_t>(i)] = root[static_cast<std::size_t>(root[static_cast<std::size_t>(i)])];
            return i;
        };
        const auto join = [&](int one, int other) {
            one = find(one);
            other = find(other);
            if (one != other) root[static_cast<std::size_t>(std::max(one, other))] = std::min(one, other);
        };
        for (int r = 0; r < rows; ++r)
            for (int c = 0; c < columns; ++c) {
                if (c + 1 < columns && !columnRule(r, c)) join(r * columns + c, r * columns + c + 1);
                if (r + 1 < rows && !rowRule(r, c)) join(r * columns + c, (r + 1) * columns + c);
            }
        struct Extent {
            int top = 1 << 30, left = 1 << 30, bottom = -1, right = -1;
        };
        std::map<int, Extent> extents;
        for (int r = 0; r < rows; ++r)
            for (int c = 0; c < columns; ++c) {
                Extent& e = extents[find(r * columns + c)];
                e.top = std::min(e.top, r);
                e.left = std::min(e.left, c);
                e.bottom = std::max(e.bottom, r);
                e.right = std::max(e.right, c);
            }

        std::map<int, FlowCell> cells;   // by region
        for (const Piece& piece : pieces) {
            const double cx = piece.box.left() + piece.box.size.width / 2.0;
            const double cy = byRules ? piece.box.bottom() + piece.box.size.height / 2.0 : piece.baseline;
            int column = intervalOf(columnEdges, byRules ? cx : piece.box.left() + 0.5);
            if (column < 0) column = intervalOf(columnEdges, cx);
            int row = -1;
            for (std::size_t i = 0; i + 1 < rowEdges.size() && row < 0; ++i)
                if (cy <= rowEdges[i] && cy >= rowEdges[i + 1]) row = static_cast<int>(i);
            if (column < 0 || row < 0) continue;
            const int region = find(row * columns + column);
            const Extent& extent = extents[region];
            FlowCell& cell = cells[region];
            cell.row = extent.top;
            cell.column = extent.left;
            cell.rowSpan = extent.bottom - extent.top + 1;
            cell.columnSpan = extent.right - extent.left + 1;
            std::vector<FlowRun> runs = builder.build(work.reading->lineSpan(piece.line));
            if (!cell.runs.empty() && !runs.empty() && !cell.runs.back().text.endsWith(QLatin1Char(' '))) cell.runs.back().text += QLatin1Char(' ');
            for (FlowRun& run : runs) cell.runs.push_back(std::move(run));
        }
        // A region no text stands in is an EMPTY cell, there all the same: a writer's row would otherwise close up.
        for (const auto& [region, extent] : extents)
            if (cells.count(region) == 0U) {
                FlowCell& empty = cells[region];
                empty.row = extent.top;
                empty.column = extent.left;
                empty.rowSpan = extent.bottom - extent.top + 1;
                empty.columnSpan = extent.right - extent.left + 1;
            }
        for (auto& [region, cell] : cells) out.cells.push_back(std::move(cell));
        std::sort(out.cells.begin(), out.cells.end(), [](const FlowCell& one, const FlowCell& other) {
            return std::make_pair(one.row, one.column) < std::make_pair(other.row, other.column);
        });
        if (out.cells.empty()) return std::nullopt;
        return out;
    }

    const std::vector<FlowPage>& pages_;
    std::vector<PageWork> work_;
    FlowDocument flow_;
    std::map<double, int> levels_;
    bool tagged_ = false;
    int anchors_ = 0;
};

QJsonArray boxJson(const PdfRect& box)
{
    return QJsonArray{box.left(), box.bottom(), box.right(), box.top()};
}

QJsonArray runsJson(const std::vector<FlowRun>& runs)
{
    QJsonArray out;
    for (const FlowRun& run : runs) {
        QJsonObject one{{QStringLiteral("text"), run.text}, {QStringLiteral("size"), run.size}, {QStringLiteral("bold"), run.bold},
                        {QStringLiteral("italic"), run.italic}, {QStringLiteral("face"), run.face}};
        if (!run.link.isEmpty()) one.insert(QStringLiteral("link"), run.link);
        if (!run.anchor.isEmpty()) one.insert(QStringLiteral("anchor"), run.anchor);
        out.append(one);
    }
    return out;
}

const char* kindName(FlowKind kind)
{
    switch (kind) {
    case FlowKind::Heading: return "heading";
    case FlowKind::Paragraph: return "paragraph";
    case FlowKind::ListItem: return "listItem";
    case FlowKind::Table: return "table";
    case FlowKind::Picture: return "picture";
    case FlowKind::PageBreak: return "pageBreak";
    }
    return "paragraph";
}

} // namespace

QString FlowCell::text() const
{
    return textOf(runs);
}

QString FlowBlock::text() const
{
    if (kind != FlowKind::Table) return textOf(runs);
    QString out;
    int row = -1;
    for (const FlowCell& cell : cells) {
        if (row >= 0) out += cell.row != row ? QStringLiteral("\n") : QStringLiteral("\t");
        out += cell.text();
        row = cell.row;
    }
    return out;
}

FlowDocument FlowBuilder::build(const std::vector<FlowPage>& pages, const QString& title)
{
    Builder builder(pages);
    return builder.run(title);
}

std::vector<PdfRect> FlowBuilder::figuresOf(const FlowPage& page)
{
    std::vector<PdfRect> out;
    if (!page.model) return out;
    const double pageArea = page.box.size.width * page.box.size.height;
    for (const text::PageDrawing& drawing : page.model->drawings()) {
        // Inside the page: what a drawing reaches past the crop box is not shown.
        const double left = std::max(drawing.box.left(), page.box.left()), right = std::min(drawing.box.right(), page.box.right());
        const double bottom = std::max(drawing.box.bottom(), page.box.bottom()), top = std::min(drawing.box.top(), page.box.top());
        if (drawing.paths < kFigureMinPaths || right - left < kFigureMinSide || top - bottom < kFigureMinSide) continue;
        const PdfRect box{{left, bottom}, {right - left, top - bottom}};
        const double area = box.size.width * box.size.height;
        if (pageArea > 0.0 && area > kFigureMaxShare * pageArea) continue;
        // How much of it text covers: a chart's labels, not prose.
        double inked = 0.0;
        for (const TextChar& c : page.model->chars()) {
            if (c.isGenerated()) continue;
            const PdfPoint centre{c.box.left() + c.box.size.width / 2.0, c.box.bottom() + c.box.size.height / 2.0};
            if (box.contains(centre)) inked += c.box.size.width * c.box.size.height;
        }
        if (inked > kFigureMaxText * area) continue;
        out.push_back(box);
    }
    // Overlapping figures made one, until none overlaps another.
    for (bool merged = true; merged;) {
        merged = false;
        for (std::size_t i = 0; i < out.size() && !merged; ++i)
            for (std::size_t j = i + 1; j < out.size() && !merged; ++j) {
                const PdfRect& a = out[i];
                const PdfRect& b = out[j];
                if (a.right() <= b.left() || b.right() <= a.left() || a.top() <= b.bottom() || b.top() <= a.bottom()) continue;
                const double left = std::min(a.left(), b.left()), bottom = std::min(a.bottom(), b.bottom());
                const double right = std::max(a.right(), b.right()), top = std::max(a.top(), b.top());
                out[i] = PdfRect{{left, bottom}, {right - left, top - bottom}};
                out.erase(out.begin() + static_cast<std::ptrdiff_t>(j));
                merged = true;
            }
    }
    return out;
}

std::optional<FlowLink> FlowBuilder::linkOf(const Annotation& annotation)
{
    if (annotation.subtype != AnnotationSubtype::Link) return std::nullopt;
    if (annotation.action.kind == OutlineAction::Kind::Uri) return FlowLink{annotation.rect, annotation.action.uri};
    if ((annotation.action.kind == OutlineAction::Kind::GoTo || annotation.action.kind == OutlineAction::Kind::GoToNamed)
        && annotation.action.destination.isResolved()) {
        FlowLink link;
        link.rect = annotation.rect;
        link.page = annotation.action.destination.pageIndex;
        if (annotation.action.destination.hasY) link.top = annotation.action.destination.y;
        return link;
    }
    return std::nullopt;
}

bool FlowBuilder::isKeptAddress(const QString& uri)
{
    static const QRegularExpression kept(QStringLiteral("^(?:https?://|mailto:|ftp://)[^\\s\\x00-\\x1f\\x7f]+$"),
                                         QRegularExpression::CaseInsensitiveOption);
    return kept.match(uri.trimmed()).hasMatch();
}

QString FlowBuilder::faceOf(const QString& engineName)
{
    if (engineName.size() > 7 && engineName.at(6) == QLatin1Char('+')) {
        bool tag = true;
        for (int i = 0; i < 6; ++i)
            if (engineName.at(i) < QLatin1Char('A') || engineName.at(i) > QLatin1Char('Z')) tag = false;
        if (tag) return engineName.mid(7);
    }
    return engineName;
}

namespace {

int listRomanValue(const QString& text)
{
    static const std::map<QChar, int> values{{QLatin1Char('i'), 1}, {QLatin1Char('v'), 5}, {QLatin1Char('x'), 10},
                                             {QLatin1Char('l'), 50}, {QLatin1Char('c'), 100}};
    int total = 0;
    for (int i = 0; i < text.size(); ++i) {
        const auto at = values.find(text.at(i));
        if (at == values.end()) return 0;
        const auto next = i + 1 < text.size() ? values.find(text.at(i + 1)) : values.end();
        total += next != values.end() && next->second > at->second ? -at->second : at->second;
    }
    return total;
}

} // namespace

FlowListStyle FlowListStyle::of(const FlowBlock& item)
{
    FlowListStyle style;
    QString marker = item.marker.trimmed();
    if (!item.ordered || marker.isEmpty()) {
        style.bullet = marker.isEmpty() ? QString(QChar(0x2022)) : marker;
        return style;
    }
    style.suffix = marker.right(1);
    marker.chop(1);
    bool number = false;
    const int value = marker.toInt(&number);
    if (number) {
        style.numbering = Numbering::Decimal;
        style.start = std::max(1, value);
    } else if (marker.size() == 1 && marker.at(0).isUpper()) {
        style.numbering = Numbering::UpperLetter;
        style.start = marker.at(0).unicode() - 'A' + 1;
    } else if (listRomanValue(marker) > 0 && (marker.size() > 1 || marker == QLatin1String("i"))) {
        style.numbering = Numbering::LowerRoman;
        style.start = listRomanValue(marker);
    } else {
        style.numbering = Numbering::LowerLetter;
        style.start = marker.isEmpty() ? 1 : marker.at(0).unicode() - 'a' + 1;
    }
    return style;
}

QByteArray flowJson(const FlowDocument& flow)
{
    QJsonArray blocks;
    for (const FlowBlock& block : flow.blocks) {
        QJsonObject one{{QStringLiteral("kind"), QLatin1String(kindName(block.kind))}, {QStringLiteral("page"), block.page}};
        if (block.kind != FlowKind::PageBreak) one.insert(QStringLiteral("box"), boxJson(block.box));
        if (block.rightToLeft) one.insert(QStringLiteral("rtl"), true);
        if (!block.anchor.isEmpty()) one.insert(QStringLiteral("anchor"), block.anchor);   // Stage 8 guide I-58
        if (block.shading) one.insert(QStringLiteral("shading"), QString::number(*block.shading & 0xFFFFFFu, 16).rightJustified(6, QLatin1Char('0')));
        switch (block.kind) {
        case FlowKind::Heading:
            one.insert(QStringLiteral("level"), block.level);
            one.insert(QStringLiteral("runs"), runsJson(block.runs));
            break;
        case FlowKind::ListItem:
            one.insert(QStringLiteral("ordered"), block.ordered);
            one.insert(QStringLiteral("marker"), block.marker);
            one.insert(QStringLiteral("runs"), runsJson(block.runs));
            break;
        case FlowKind::Paragraph: one.insert(QStringLiteral("runs"), runsJson(block.runs)); break;
        case FlowKind::Table: {
            one.insert(QStringLiteral("rows"), block.rows);
            one.insert(QStringLiteral("columns"), block.columns);
            one.insert(QStringLiteral("ruled"), block.ruled);
            QJsonArray cells;
            for (const FlowCell& cell : block.cells)
                cells.append(QJsonObject{{QStringLiteral("row"), cell.row}, {QStringLiteral("column"), cell.column},
                                         {QStringLiteral("rowSpan"), cell.rowSpan}, {QStringLiteral("columnSpan"), cell.columnSpan},
                                         {QStringLiteral("runs"), runsJson(cell.runs)}});
            one.insert(QStringLiteral("cells"), cells);
            break;
        }
        case FlowKind::Picture: {
            const FlowPicture& picture = flow.pictures[static_cast<std::size_t>(block.picture)];
            one.insert(QStringLiteral("width"), picture.width);
            one.insert(QStringLiteral("height"), picture.height);
            one.insert(QStringLiteral("mime"), picture.mime);
            one.insert(QStringLiteral("bytes"), static_cast<qint64>(picture.bytes.size()));
            const QByteArray bytes = QByteArray::fromRawData(picture.bytes.data(), static_cast<qsizetype>(picture.bytes.size()));
            one.insert(QStringLiteral("sha256"), QString::fromLatin1(QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex()));
            break;
        }
        case FlowKind::PageBreak: break;
        }
        blocks.append(one);
    }
    QJsonObject root{{QStringLiteral("title"), flow.title},           {QStringLiteral("pages"), flow.pages},
                     {QStringLiteral("bodySize"), flow.bodySize},     {QStringLiteral("unmapped"), flow.unmapped},
                     {QStringLiteral("furnitureLeftOut"), flow.furnitureLeftOut}, {QStringLiteral("picturesLeft"), flow.picturesLeft},
                     {QStringLiteral("pagesUnread"), flow.pagesUnread}, {QStringLiteral("blocks"), blocks}};
    return QJsonDocument(root).toJson(QJsonDocument::Indented);
}

} // namespace rawpage::core
