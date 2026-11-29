// tests/ui/PaneMenuDriver.h -- a right-click on a pane's row delivered the way Qt delivers it, and one row of the menu
// that opens chosen. Stage 7 guide I-38 (`Stage7-Assembly-Testing-Guide.md` §8): the Layers and Tags panes looked up the
// row under a MOUSE right-click as if its point were in the tree's coordinates, and every command on the menu acted on
// the row above the one clicked. Every case before had chosen its row with `selectLayer`/`selectElement` and dispatched
// the action, so none of them had ever gone through the right-click.
//
// HOW IT IS DELIVERED. A mouse right-click is sent to the pane's VIEWPORT, at a point in the viewport's coordinates, as
// Windows' input reaches it: `QAbstractScrollArea`'s filter on its viewport hands the event, unchanged, to the pane's
// `contextMenuEvent`. The menu key's event is sent to the PANE ITSELF at a point in the pane's coordinates, as Qt sends a
// keyboard context menu to the focus widget.
//
// WHAT IT DOES NOT COVER (convention 19): the event is made here, not by Windows from a real pointer, so where Windows
// says the pointer is and which widget it hits are Qt's and not seen; nor where on screen the menu opens.
//
// The panes `exec` their menu, so a nested event loop runs while it is open: a zero timer finds the open menu, calls
// `whileOpen`, closes the menu and then triggers the row whose label starts with `label` -- in that order, as a click on
// a menu row closes the menu before the action fires. An empty label only closes it. A second timer closes any popup
// still open after five seconds, so a case that never finds the menu fails rather than hangs.

#pragma once

#include <QAbstractScrollArea>
#include <QAction>
#include <QApplication>
#include <QContextMenuEvent>
#include <QMenu>
#include <QString>
#include <QTimer>
#include <QWidget>

#include <functional>
#include <memory>

namespace rawpage::uitest {

struct MenuPick {
    bool menuShown = false;   // a menu was open when the zero timer fired
    bool rowFound = false;    // a row with the label was on it
    bool rowEnabled = false;  // ... and enabled, so the trigger reached the action
};

inline MenuPick rightClickPane(QAbstractScrollArea* pane, QPoint at, QContextMenuEvent::Reason reason, const QString& label,
                               const std::function<void()>& whileOpen = {})
{
    // SHARED, not a local captured by reference: if no menu opens, the timer fires after this function has returned.
    const auto shared = std::make_shared<MenuPick>();
    QTimer::singleShot(0, pane, [pane, label, whileOpen, shared] {
        MenuPick& pick = *shared;
        QMenu* menu = qobject_cast<QMenu*>(QApplication::activePopupWidget());
        if (menu == nullptr) menu = pane->findChild<QMenu*>();
        if (menu == nullptr || !menu->isVisible()) return;
        pick.menuShown = true;
        if (whileOpen) whileOpen();
        QAction* chosen = nullptr;
        if (!label.isEmpty()) {
            for (QAction* action : menu->actions()) {
                if (!action->isSeparator() && action->text().startsWith(label)) {
                    chosen = action;
                    break;
                }
            }
        }
        pick.rowFound = chosen != nullptr;
        pick.rowEnabled = chosen != nullptr && chosen->isEnabled();
        menu->close();
        if (pick.rowEnabled) chosen->trigger();
    });
    QTimer::singleShot(5000, pane, [] {
        if (QWidget* popup = QApplication::activePopupWidget()) popup->close();
    });
    QWidget* target = reason == QContextMenuEvent::Mouse ? pane->viewport() : static_cast<QWidget*>(pane);
    QContextMenuEvent event(reason, at, target->mapToGlobal(at));
    QCoreApplication::sendEvent(target, &event);
    return *shared;
}

} // namespace rawpage::uitest
