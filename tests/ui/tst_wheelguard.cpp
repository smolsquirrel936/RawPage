// tst_wheelguard -- Stage 8 guide I-34 (`Stage8-SaveExport-Testing-Guide.md` §8, case A-136): the mouse wheel steps a
// dropdown or a number box only while it has the focus; without it, the column under the pointer scrolls instead.
//
// BOTH HALVES (convention 22): an unfocused control left as it was AND its scroll area moved; a focused one still
// stepped and the column left where it was. And the CONTROL: with no guard installed, the same wheel sent the same way
// DOES step an unfocused control -- so the wheel these cases send reaches a control as Qt delivers one, and a green
// below is the guard's doing.
//
// WHAT IT DOES NOT COVER (convention 19): that the PRODUCT installs the guard -- `app::Application`'s constructor does,
// and no suite builds that application (a process has one `QApplication`, and this suite's is its own); the walk sees
// it. And a wheel from the window system: these are sent with `sendEvent`, which is why the guard passes a wheel on
// itself rather than leaving it to Qt (its header says so).

#include <catch2/catch_test_macros.hpp>

#include "ui/shell/WheelGuard.h"

#include <QApplication>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QSpinBox>
#include <QVBoxLayout>
#include <QWheelEvent>

#include <memory>

using namespace rawpage;

namespace {

// A column taller than its scroll area, holding a combo box, a spin box and a decimal one, and a button to hold the
// focus elsewhere -- the shape of *Optimize PDF*'s options.
struct Column {
    QWidget window;
    QScrollArea* scroll = nullptr;
    QComboBox* combo = nullptr;
    QSpinBox* spin = nullptr;
    QDoubleSpinBox* decimal = nullptr;
    QPushButton* elsewhere = nullptr;

    Column()
    {
        auto* outer = new QVBoxLayout(&window);
        elsewhere = new QPushButton(QStringLiteral("elsewhere"), &window);
        outer->addWidget(elsewhere);
        scroll = new QScrollArea(&window);
        scroll->setWidgetResizable(true);
        outer->addWidget(scroll);
        auto* page = new QWidget;
        auto* column = new QVBoxLayout(page);
        combo = new QComboBox(page);
        for (int i = 0; i < 5; ++i) combo->addItem(QStringLiteral("item %1").arg(i));
        combo->setCurrentIndex(2);
        spin = new QSpinBox(page);
        spin->setRange(0, 1000);
        spin->setValue(150);
        decimal = new QDoubleSpinBox(page);
        decimal->setRange(0.0, 100.0);
        decimal->setValue(50.0);
        column->addWidget(combo);
        column->addWidget(spin);
        column->addWidget(decimal);
        column->addSpacing(2000);
        scroll->setWidget(page);
        window.resize(320, 240);
        window.show();
        window.activateWindow();
        elsewhere->setFocus();
        QApplication::processEvents();
    }

    int scrolled() const { return scroll->verticalScrollBar()->value(); }
};

// One notch DOWN at the middle of `target`, sent as `QWheelEvent`s are delivered to a widget.
void wheelOn(QWidget* target)
{
    const QPointF at(target->width() / 2.0, target->height() / 2.0);
    QWheelEvent event(at, target->mapToGlobal(at), QPoint(0, 0), QPoint(0, -120), Qt::NoButton, Qt::NoModifier,
                      Qt::NoScrollPhase, false);
    QApplication::sendEvent(target, &event);
    QApplication::processEvents();
}

} // namespace

TEST_CASE("wheel guard the control a wheel steps an unfocused combo box and spin box when no guard is installed",
          "[wheelguard][A-136][S8-I-34]")
{
    Column column;
    REQUIRE_FALSE(column.combo->hasFocus());
    wheelOn(column.combo);
    wheelOn(column.spin);
    wheelOn(column.decimal);
    // Without the guard, the defect I-34 names: each stepped, and the column did not move.
    CHECK(column.combo->currentIndex() != 2);
    CHECK(column.spin->value() != 150);
    CHECK(column.decimal->value() != 50.0);
    CHECK(column.scrolled() == 0);
}

TEST_CASE("wheel guard an unfocused combo box or spin box is not stepped and the column under it scrolls",
          "[wheelguard][A-136][S8-I-34]")
{
    ui::WheelGuard guard;
    guard.install(*qApp);
    Column column;
    REQUIRE_FALSE(column.combo->hasFocus());

    wheelOn(column.combo);
    CHECK(column.combo->currentIndex() == 2);
    const int afterCombo = column.scrolled();
    CHECK(afterCombo > 0);

    wheelOn(column.spin);
    CHECK(column.spin->value() == 150);
    const int afterSpin = column.scrolled();
    CHECK(afterSpin > afterCombo);

    wheelOn(column.decimal);
    CHECK(column.decimal->value() == 50.0);
    CHECK(column.scrolled() > afterSpin);

    // The wheel no longer TAKES the focus: a click and `Tab` still do (`Qt::StrongFocus`).
    CHECK(column.combo->focusPolicy() == Qt::StrongFocus);
    CHECK(column.spin->focusPolicy() == Qt::StrongFocus);
    CHECK(column.decimal->focusPolicy() == Qt::StrongFocus);
    CHECK_FALSE(column.combo->hasFocus());
}

TEST_CASE("wheel guard a focused combo box or spin box still steps and the column stays",
          "[wheelguard][A-136][S8-I-34]")
{
    ui::WheelGuard guard;
    guard.install(*qApp);
    Column column;

    column.combo->setFocus();
    QApplication::processEvents();
    REQUIRE(column.combo->hasFocus());
    wheelOn(column.combo);
    CHECK(column.combo->currentIndex() == 3);
    CHECK(column.scrolled() == 0);

    column.spin->setFocus();
    QApplication::processEvents();
    REQUIRE(column.spin->hasFocus());
    wheelOn(column.spin);
    CHECK(column.spin->value() == 149);
    CHECK(column.scrolled() == 0);
}

TEST_CASE("wheel guard removed with its object leaves Qt's wheel as it was", "[wheelguard][A-136][S8-I-34]")
{
    {
        ui::WheelGuard guard;
        guard.install(*qApp);
    }
    Column column;
    REQUIRE_FALSE(column.spin->hasFocus());
    wheelOn(column.spin);
    CHECK(column.spin->value() != 150);
}
