// ui/dialogs/ConformanceCopyDialog -- what a CONFORMING COPY is made to: the target, and the resolution a page whose
// transparency PDF/A-1b forbids is drawn at. Stage 8 T11 (`Stage8-SaveExport-Plan.md` D8-19, D8-12; guide A-65 ... A-69).
//
// IT COLLECTS PARAMETERS AND RUNS NOTHING (the standing rule): `MainWindow::conformingCopy` asks for the file's name and
// makes the copy through `core::CopyRunner` -- repaired, checked, claimed only when its own file passes. Opens on
// `documents/conformanceTarget` (T10's key, which choosing here writes, as the report does). The resolution is offered
// for PDF/A-1b alone: no other target flattens a page.
//
// WHO CAN ASK: a person (convention 16) -- offscreen there is none, `canAsk` is false, and the action is disabled; a case
// answers with `MainWindow::setConformanceAnswerForTesting` instead.

#ifndef RAWPAGE_UI_DIALOGS_CONFORMANCECOPYDIALOG_H
#define RAWPAGE_UI_DIALOGS_CONFORMANCECOPYDIALOG_H

#include "core/doc/ConformanceTarget.h"

#include <QDialog>

class QComboBox;
class QLabel;
class QSpinBox;

namespace rawpage::ui {

class ConformanceCopyDialog : public QDialog {
    Q_OBJECT

public:
    struct Choice {
        core::ConformanceTarget target = core::ConformanceTarget::PdfA2b;
        int dpi = 300;
        bool operator==(const Choice&) const = default;
    };
    static constexpr int kMinimumDpi = 72;
    static constexpr int kMaximumDpi = 600;

    ConformanceCopyDialog(core::ConformanceTarget initial, QWidget* parent = nullptr);

    Choice choice() const;
    // The resolution row follows the target: enabled for PDF/A-1b alone.
    bool resolutionOffered() const;

    static bool canAsk();

private:
    void follow();

    QComboBox* target_ = nullptr;
    QLabel* dpiLabel_ = nullptr;
    QSpinBox* dpi_ = nullptr;
};

} // namespace rawpage::ui

#endif // RAWPAGE_UI_DIALOGS_CONFORMANCECOPYDIALOG_H
