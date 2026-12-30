// ui/dialogs/ResetFormDialog -- what `form.reset` asks: which fields go back to their default values. Stage 9 T9
// (`Stage9-Forms-Plan.md` D9-20, *reset all or some*; guide A-66).
//
// IT COLLECTS PARAMETERS (`CLAUDE.md`'s standing rule): one row per field a reset can change -- not a push button, a
// signature or a password, which hold nothing to reset -- every one ticked, and `chosen()` the full names ticked when OK
// is pressed. What a reset sets each to, and the ONE command it is, are `core/forms/FormActions`' and the window's
// (`DocumentWindow::resetForm`); this dialog decides none of it. Its rows are chosen, so the table calls `showPlainRows`
// (convention 27).
#ifndef RAWPAGE_UI_DIALOGS_RESETFORMDIALOG_H
#define RAWPAGE_UI_DIALOGS_RESETFORMDIALOG_H

#include "core/doc/FormModel.h"

#include <QDialog>
#include <QStringList>

class QTableWidget;

namespace rawpage::ui {

class ResetFormDialog : public QDialog {
    Q_OBJECT
public:
    explicit ResetFormDialog(const core::FormModel& forms, QWidget* parent = nullptr);

    QTableWidget* table() const { return table_; }
    // The full names ticked; and whether every row is -- a reset of the whole form.
    QStringList chosen() const;
    bool allChosen() const;

private:
    QTableWidget* table_ = nullptr;
};

} // namespace rawpage::ui

#endif // RAWPAGE_UI_DIALOGS_RESETFORMDIALOG_H
