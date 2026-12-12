// ui/shell/WheelGuard -- the mouse wheel changes a dropdown or a number box only while it has the focus.
// Stage 8 guide I-34 (`Stage8-SaveExport-Testing-Guide.md` §8), the rule the user chose 2026-12-12.
//
// THE DEFECT IT ENDS. Qt hands a wheel to a `QComboBox` or a `QAbstractSpinBox` whenever the pointer is over it --
// and both take the focus FROM the wheel (`Qt::WheelFocus`) -- so a person scrolling a dialog's column changed the
// profile, a ppi or a quality the pointer happened to pass over (*Optimize PDF* the worst: its options scroll).
//
// WHAT IT DOES, application-wide, for every such control in the process, however it was made and whenever:
//   * on its POLISH (before its first show) a control whose focus policy takes focus from the wheel is given
//     `Qt::StrongFocus` -- a click and `Tab` still focus it, a wheel no longer does;
//   * a WHEEL on one WITHOUT the focus is not its: it goes, as a copy at the same place, to the parents in turn -- as
//     Qt itself passes on a wheel nobody took -- until one takes it or a window is reached, so the column under it
//     scrolls. The original is then taken, so Qt does not pass it on a second time.
// A focused one keeps Qt's wheel: it steps, as it always has. Clicking, the keyboard and an open drop-down list (its
// own widget, which this never touches) are unchanged.
//
// WHY IT PASSES THE WHEEL ON ITSELF rather than ignoring it and letting Qt do it: Qt passes an ignored wheel to the
// parent only when it came from the window system (`QApplication::notify`'s spontaneous path), so a case could not
// drive the rule without Qt's private test hooks -- and the passing on is half the rule (a column that does not
// scroll under the pointer is the other complaint).
//
// INSTALLED ONCE by `app::Application` (the product) -- or by a case that tests it (`tests/ui/tst_wheelguard.cpp`). The
// filter sees every event in the process, so the type test comes first and is a comparison.

#ifndef RAWPAGE_UI_SHELL_WHEELGUARD_H
#define RAWPAGE_UI_SHELL_WHEELGUARD_H

#include <QObject>

class QCoreApplication;
class QWidget;

namespace rawpage::ui {

class WheelGuard : public QObject {
    Q_OBJECT

public:
    explicit WheelGuard(QObject* parent = nullptr);
    ~WheelGuard() override;

    // Filters every event of `application` from now on, until this is destroyed.
    void install(QCoreApplication& application);

    // A control the rule covers: a combo box or a spin box of any kind (`QAbstractSpinBox`: integer, decimal, date).
    static bool guards(const QWidget* widget);

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    QCoreApplication* installed_ = nullptr;
};

} // namespace rawpage::ui

#endif // RAWPAGE_UI_SHELL_WHEELGUARD_H
