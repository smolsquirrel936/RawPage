// ui/dialogs/DialogSizer -- implementation. Stage 8 guide I-33; the header says what and why.

#include "ui/dialogs/DialogSizer.h"

#include <QAbstractItemView>
#include <QCoreApplication>
#include <QDialog>
#include <QLayout>
#include <QScreen>
#include <QScrollArea>
#include <QStyle>
#include <QWindow>

#include <algorithm>
#include <utility>
#include <vector>

namespace rawpage::ui {
namespace {

// The frame a window adds around its size -- a title bar and borders -- which the screen's area has to hold too. Read
// from the window where it exists and says; before the first show it does not, so the style's title bar and a border.
QMargins frameOf(QDialog& dialog)
{
    if (const QWindow* window = dialog.windowHandle()) {
        const QMargins margins = window->frameMargins();
        if (!margins.isNull()) return margins;
    }
    const int title = dialog.style()->pixelMetric(QStyle::PM_TitleBarHeight, nullptr, &dialog);
    constexpr int border = 8;
    return QMargins(border, title + border, border, border);
}

} // namespace

DialogSizer::DialogSizer(QObject* parent) : QObject(parent) {}

DialogSizer::~DialogSizer()
{
    if (installed_ != nullptr) installed_->removeEventFilter(this);
}

void DialogSizer::install(QCoreApplication& application)
{
    if (installed_ != nullptr) return;
    installed_ = &application;
    application.installEventFilter(this);
}

bool DialogSizer::covers(const QDialog& dialog)
{
    return QByteArray(dialog.metaObject()->className()).startsWith("rawpage::");
}

QSize DialogSizer::contentSize(QDialog& dialog)
{
    // Each scrolled part of the dialog asks, for this one measurement, for all it holds: a scroll area its widget's
    // whole hint, a list or table its rows' and columns' (`AdjustToContents`). Text editors keep their own hint -- a
    // packet or a log is read by scrolling, and is not a part of the dialog that was cut off.
    struct Held {
        QAbstractScrollArea* area;
        QSize minimum;
        QAbstractScrollArea::SizeAdjustPolicy policy;
    };
    std::vector<Held> held;
    for (QAbstractScrollArea* area : dialog.findChildren<QAbstractScrollArea*>()) {
        if (area->window() != &dialog) continue;   // a combo box's list is a popup of its own
        QSize whole;
        if (auto* scroll = qobject_cast<QScrollArea*>(area)) {
            if (scroll->widget() == nullptr) continue;
            whole = scroll->widget()->sizeHint().expandedTo(scroll->widget()->minimumSizeHint());
            const int frame = 2 * scroll->frameWidth();
            whole += QSize(frame, frame);
            held.push_back({area, area->minimumSize(), area->sizeAdjustPolicy()});
        } else if (qobject_cast<QAbstractItemView*>(area) != nullptr) {
            held.push_back({area, area->minimumSize(), area->sizeAdjustPolicy()});
            area->setSizeAdjustPolicy(QAbstractScrollArea::AdjustToContents);
            whole = area->sizeHint();
        } else {
            continue;
        }
        area->setMinimumSize(held.back().minimum.expandedTo(whole));
    }
    const auto relayout = [&dialog] {
        if (QLayout* layout = dialog.layout()) {
            layout->invalidate();
            layout->activate();
        }
    };
    relayout();
    QSize wanted = dialog.sizeHint().expandedTo(dialog.minimumSizeHint());
    std::vector<std::pair<QAbstractScrollArea*, QSize>> wholes;
    for (const Held& h : held) wholes.emplace_back(h.area, h.area->minimumSize());
    for (const Held& h : held) {
        h.area->setMinimumSize(h.minimum);
        h.area->setSizeAdjustPolicy(h.policy);
    }
    relayout();

    // THE HINT IS NOT THE ANSWER where a layout shares extra room by STRETCH: *Optimize PDF*'s two columns split its
    // width 3:2 whatever each asks, so at the hint's width its options got 991 of their 1,364 pixels (measured at the
    // fix). So the dialog is laid out at the candidate and grown by what each scrolled part still lacks, scaled by the
    // share of the dialog that part was given, until nothing lacks -- a few rounds; the size and the
    // sized-by-its-own-code flag left as they were.
    const QSize original = dialog.size();
    const bool resized = dialog.testAttribute(Qt::WA_Resized);
    for (int round = 0; round < 8; ++round) {
        dialog.resize(wanted);
        relayout();
        int addWidth = 0;
        int addHeight = 0;
        for (const auto& [area, whole] : wholes) {
            const QSize has = area->size();
            if (has.width() > 0 && whole.width() > has.width())
                addWidth = std::max(addWidth, (whole.width() - has.width()) * wanted.width() / has.width() + 1);
            if (has.height() > 0 && whole.height() > has.height())
                addHeight = std::max(addHeight, (whole.height() - has.height()) * wanted.height() / has.height() + 1);
        }
        if (addWidth == 0 && addHeight == 0) break;
        wanted += QSize(addWidth, addHeight);
    }
    dialog.resize(original);
    relayout();
    dialog.setAttribute(Qt::WA_Resized, resized);
    return wanted;
}

QSize DialogSizer::sizeFor(QDialog& dialog, const QSize& available)
{
    return contentSize(dialog).boundedTo(available);
}

QSize DialogSizer::availableFor(QDialog& dialog)
{
    QScreen* screen = dialog.parentWidget() != nullptr ? dialog.parentWidget()->screen() : dialog.screen();
    if (screen == nullptr) return QSize();
    return screen->availableGeometry().marginsRemoved(frameOf(dialog)).size();
}

bool DialogSizer::apply(QDialog& dialog)
{
    if (dialog.testAttribute(Qt::WA_Resized)) return false;   // its own code sized it
    const QSize available = availableFor(dialog);
    if (available.isEmpty()) return false;
    const QSize target = sizeFor(dialog, available).expandedTo(dialog.size()).boundedTo(available);
    if (target == dialog.size()) return false;
    dialog.resize(target);
    return true;
}

bool DialogSizer::eventFilter(QObject* watched, QEvent* event)
{
    // NOT a cast first: this sees every event in the process, and the type test is a comparison.
    if (event->type() != QEvent::Show || event->spontaneous()) return false;
    auto* dialog = qobject_cast<QDialog*>(watched);
    if (dialog == nullptr || !covers(*dialog)) return false;
    // A dialog shown again keeps the size it was left at with no flag of this filter's: the rule's own resize, as any,
    // marks it sized (`Qt::WA_Resized`), which `apply` leaves alone (a planted flag of its own stayed green, I-33's S5).
    apply(*dialog);
    return false;
}

} // namespace rawpage::ui
