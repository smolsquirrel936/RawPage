// ui/dialogs/PlainRows -- a chosen row shown as a plain wash, without the windows11 style's accent bar. Stage 6 guide
// I-46 (the custom-stamp dialog's file list, a table), moved here from `CustomStampDialog.cpp` for Stage 7 guide I-37
// (the Bates dialog's document list, a list).
//
// WHERE THE BAR IS PAINTED decides which of the two a view needs -- measured on the `windows` platform, Qt 6.11.1:
//   * a LIST (`QListView`, `QListWidget`) paints each item through its delegate alone, and the windows11 style draws
//     the bar inside the item's own panel (`CE_ItemViewItem` -> `PE_PanelItemViewItem`), at the item's left: the
//     DELEGATE reaches it (S7 guide I-37, 2026-11-29: the row 340 wide, the bar in columns 3 to 5, the check box from 9).
//   * a TABLE (`QTableView`) paints `PE_PanelItemViewRow` under every cell BEFORE any delegate runs, and the bar there
//     is the row's -- the STYLE is needed as well (S6 guide I-46, its second walk, 2026-10-27).
// Offscreen neither shows: Qt reads an Unknown colour scheme as high contrast, which draws no bar.
//
// The wash is the text colour, faint, so it reads in both themes (convention 20); the cell is then painted as
// unselected, in its own text colour.

#ifndef RAWPAGE_UI_DIALOGS_PLAINROWS_H
#define RAWPAGE_UI_DIALOGS_PLAINROWS_H

#include <QProxyStyle>
#include <QStyledItemDelegate>

namespace rawpage::ui {

class PlainRowDelegate : public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;
    void paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override;
};

// Passes a selected ROW panel on unselected and leaves every other element to the application's style. A widget's style
// is not owned by it: parent the instance to the view.
class PlainRowStyle final : public QProxyStyle {
public:
    using QProxyStyle::QProxyStyle;
    void drawPrimitive(PrimitiveElement element, const QStyleOption* option, QPainter* painter,
                       const QWidget* widget) const override;
};

} // namespace rawpage::ui

#endif // RAWPAGE_UI_DIALOGS_PLAINROWS_H
