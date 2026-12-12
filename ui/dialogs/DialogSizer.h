// ui/dialogs/DialogSizer -- a dialog opens at the size that shows its whole content, capped to its screen.
// Stage 8 guide I-33 (`Stage8-SaveExport-Testing-Guide.md` §8), the rule the user chose 2026-12-12.
//
// THE DEFECT IT ENDS. No dialog sets its own size, so Qt opens one at its layout's size hint -- and a `QScrollArea`'s
// hint is bounded well below what it holds, so *Optimize PDF*, whose options column is one, opened far smaller than its
// content and scrolled even on a 4K screen. And Qt caps any window it sizes itself at TWO THIRDS of the screen
// (`QWidget::adjustSize`), which would still have cut the height the user asked for (980 of 1440 on the 4K at 150 %).
//
// THE RULE, applied when a dialog is shown and nothing has sized it yet, to every `QDialog` of the product's own (its
// class in `rawpage::`) --
// so a dialog a later stage adds is covered without being named:
//   * its CONTENT size: the layout's size hint with every scroll area asking for its widget's whole hint (and its
//     frame), so nothing in it scrolls;
//   * capped to the AVAILABLE area of the screen it opens on, less its frame; and never below the size Qt chose;
//   * a dialog its own code sized before showing it (`Qt::WA_Resized`) is left as it was -- and so is one shown again,
//     which the rule's own resize marked sized;
//   * no size is remembered: every new dialog follows the rule (the user's choice, no settings key).
// It runs before `QDialog::showEvent` centres the dialog over its parent, so the dialog is centred at its new size.
// A dialog whose content outgrows the screen still scrolls -- that is what its scroll area is for.
//
// INSTALLED ONCE by `app::Application` (the product) -- or by the case that tests it (`tests/ui/tst_dialogsizer.cpp`).

#ifndef RAWPAGE_UI_DIALOGS_DIALOGSIZER_H
#define RAWPAGE_UI_DIALOGS_DIALOGSIZER_H

#include <QObject>
#include <QSize>

class QCoreApplication;
class QDialog;

namespace rawpage::ui {

class DialogSizer : public QObject {
    Q_OBJECT

public:
    explicit DialogSizer(QObject* parent = nullptr);
    ~DialogSizer() override;

    // Filters every event of `application` from now on, until this is destroyed.
    void install(QCoreApplication& application);

    // What the rule asks of `dialog`, laid out but not yet shown: its content size, capped to `available` (the screen's
    // available size, less the frame). Exposed for the case that holds every dialog to it.
    static QSize contentSize(QDialog& dialog);
    static QSize sizeFor(QDialog& dialog, const QSize& available);
    // The area the rule caps `dialog` to: its screen's available area (its parent's screen, else its own), less its
    // frame. Empty where there is no screen.
    static QSize availableFor(QDialog& dialog);
    // The rule applied: `dialog` resized to `sizeFor` its screen, unless its own code sized it. True when it was.
    static bool apply(QDialog& dialog);
    // A dialog the rule covers: the product's own, not Qt's message boxes and pickers.
    static bool covers(const QDialog& dialog);

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    QCoreApplication* installed_ = nullptr;
};

} // namespace rawpage::ui

#endif // RAWPAGE_UI_DIALOGS_DIALOGSIZER_H
