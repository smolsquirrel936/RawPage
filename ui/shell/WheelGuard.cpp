// ui/shell/WheelGuard -- implementation. Stage 8 guide I-34; the header says what and why.

#include "ui/shell/WheelGuard.h"

#include <QAbstractSpinBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QWheelEvent>
#include <QWidget>

namespace rawpage::ui {

WheelGuard::WheelGuard(QObject* parent) : QObject(parent) {}

WheelGuard::~WheelGuard()
{
    if (installed_ != nullptr) installed_->removeEventFilter(this);
}

void WheelGuard::install(QCoreApplication& application)
{
    if (installed_ != nullptr) return;
    installed_ = &application;
    application.installEventFilter(this);
}

bool WheelGuard::guards(const QWidget* widget)
{
    return qobject_cast<const QComboBox*>(widget) != nullptr || qobject_cast<const QAbstractSpinBox*>(widget) != nullptr;
}

bool WheelGuard::eventFilter(QObject* watched, QEvent* event)
{
    // NOT a cast first: this sees every event in the process, and the type test is a comparison.
    const QEvent::Type type = event->type();
    if (type != QEvent::Wheel && type != QEvent::Polish) return false;
    auto* widget = qobject_cast<QWidget*>(watched);
    if (widget == nullptr || !guards(widget)) return false;

    if (type == QEvent::Polish) {
        // A click and `Tab` focus it; the wheel no longer does.
        if ((widget->focusPolicy() & Qt::WheelFocus) == Qt::WheelFocus) widget->setFocusPolicy(Qt::StrongFocus);
        return false;
    }

    if (widget->hasFocus()) return false;   // focused: Qt's own wheel, a step
    auto* wheel = static_cast<QWheelEvent*>(event);
    QPointF at = wheel->position();
    for (QWidget* parent = widget; !parent->isWindow() && !parent->testAttribute(Qt::WA_NoMousePropagation);) {
        at = parent->mapToParent(at);
        parent = parent->parentWidget();
        if (parent == nullptr) break;
        QWheelEvent copy(at, wheel->globalPosition(), wheel->pixelDelta(), wheel->angleDelta(), wheel->buttons(),
                         wheel->modifiers(), wheel->phase(), wheel->inverted(), wheel->source());
        copy.setTimestamp(wheel->timestamp());
        copy.accept();
        QCoreApplication::sendEvent(parent, &copy);
        if (copy.isAccepted()) break;
    }
    // Taken: the control never steps, and Qt does not pass the original on a second time.
    event->accept();
    return true;
}

} // namespace rawpage::ui
