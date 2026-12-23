#include "ui/viewer/tools/SelectTool.h"

#include "ui/viewer/SelectionOverlay.h"

#include <QGuiApplication>
#include <QStyleHints>

#include <algorithm>

namespace rawpage::ui {
namespace {

core::text::Granularity granularityFor(int clicks)
{
    // One click a caret, two a word, three a line, four a block -- and a fifth starts again at one, which
    // `PageView`'s click counter does by wrapping, so this never sees more than four.
    switch (std::clamp(clicks, 1, 4)) {
    case 2: return core::text::Granularity::Word;
    case 3: return core::text::Granularity::Line;
    case 4: return core::text::Granularity::Block;
    default: return core::text::Granularity::Character;
    }
}

int dragDistance()
{
    const QStyleHints* hints = QGuiApplication::styleHints();
    return hints != nullptr ? hints->startDragDistance() : 4;
}

} // namespace

void SelectTool::pressWith(ToolHost& host, QPoint pos, const PressContext& context)
{
    held_.reset();
    // S8 T19 (D8-31): A PLAIN PRESS INSIDE THE SELECTION IS HELD -- see the header. Anything else is Stage 5's press.
    const Qt::KeyboardModifiers held = context.modifiers & (Qt::ShiftModifier | Qt::AltModifier | Qt::ControlModifier);
    if (context.clicks == 1 && held == Qt::NoModifier) {
        const ToolHost::DragOffer offer = host.textDragAt(pos);
        if (offer != ToolHost::DragOffer::None) {
            held_ = HeldPress{pos, context, offer};
            return;
        }
    }
    begin(host, pos, context);
}

void SelectTool::begin(ToolHost& host, QPoint pos, const PressContext& context)
{
    SelectionOverlay* selection = host.selection();
    if (selection == nullptr) return;
    const PagePoint at = host.pagePointAt(pos);
    if (!at.isValid()) return;

    SelectionOverlay::PressOptions options;
    options.granularity = granularityFor(context.clicks);
    options.column = context.modifiers.testFlag(kColumnModifier);
    // A multi-click is a unit, never a column: `Alt`+double-click selects the word, as a plain one does.
    if (context.clicks > 1) options.column = false;
    selection->press(at.page, at.point, options);
    dragging_ = true;
}

void SelectTool::move(ToolHost& host, QPoint pos)
{
    if (held_) {
        // UNDER THE DRAG DISTANCE nothing has happened yet: neither a drag nor a selection.
        if ((pos - held_->origin).manhattanLength() < dragDistance()) return;
        const HeldPress press = *held_;
        held_.reset();
        if (press.offer == ToolHost::DragOffer::Offer) {
            (void)host.startTextDrag();   // modal; the release it ends with is the drag's, not this tool's
            host.requestRepaint();
            return;
        }
        // REFUSED -- the document forbids copying: said, and the gesture is the selection's from where it went down.
        host.refuseDrag();
        begin(host, press.origin, press.context);
    }
    if (!dragging_) return;
    SelectionOverlay* selection = host.selection();
    if (selection == nullptr) return;

    // A COLUMN STAYS ON ITS PAGE: the point is taken in that page's space wherever the pointer went.
    const int columnPage = selection->columnGesturePage();
    const PagePoint at = columnPage >= 0 ? host.pagePointOn(columnPage, pos) : host.pagePointAt(pos);
    if (!at.isValid()) return;
    selection->drag(at.page, at.point);
}

void SelectTool::release(ToolHost& host, QPoint pos)
{
    if (held_) {
        // RELEASED BEFORE IT WAS A DRAG: the press it was, played now at its own place -- Stage 5's click.
        const HeldPress press = *held_;
        held_.reset();
        begin(host, press.origin, press.context);
    }
    if (!dragging_) return;
    move(host, pos);
    dragging_ = false;
    if (SelectionOverlay* selection = host.selection()) selection->release();
}

void SelectTool::cancel(ToolHost& host)
{
    if (held_) {
        // NOTHING WAS DONE: the selection is as it was.
        held_.reset();
        host.requestRepaint();
        return;
    }
    if (!dragging_) return;
    dragging_ = false;
    if (SelectionOverlay* selection = host.selection()) selection->cancelGesture();
    host.requestRepaint();
}

void SelectTool::extendTo(ToolHost& host, QPoint pos)
{
    SelectionOverlay* selection = host.selection();
    if (selection == nullptr) return;
    const PagePoint at = host.pagePointAt(pos);
    if (!at.isValid()) return;

    SelectionOverlay::PressOptions options;
    options.extend = true;
    selection->press(at.page, at.point, options);
    selection->release();
}

} // namespace rawpage::ui
