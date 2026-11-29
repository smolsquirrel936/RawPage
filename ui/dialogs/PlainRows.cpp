// ui/dialogs/PlainRows -- see the header.

#include "ui/dialogs/PlainRows.h"

#include <QPainter>

namespace rawpage::ui {

void PlainRowDelegate::paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const
{
    QStyleOptionViewItem plain(option);
    if (plain.state.testFlag(QStyle::State_Selected)) {
        QColor wash = option.palette.color(QPalette::Text);
        wash.setAlpha(28);
        painter->fillRect(option.rect, wash);
        plain.state.setFlag(QStyle::State_Selected, false);
    }
    QStyledItemDelegate::paint(painter, plain, index);
}

void PlainRowStyle::drawPrimitive(PrimitiveElement element, const QStyleOption* option, QPainter* painter,
                                  const QWidget* widget) const
{
    if (element == PE_PanelItemViewRow && option->state.testFlag(State_Selected)) {
        if (const auto* row = qstyleoption_cast<const QStyleOptionViewItem*>(option)) {
            QStyleOptionViewItem plain(*row);
            plain.state.setFlag(State_Selected, false);
            QProxyStyle::drawPrimitive(element, &plain, painter, widget);
            return;
        }
    }
    QProxyStyle::drawPrimitive(element, option, painter, widget);
}

} // namespace rawpage::ui
