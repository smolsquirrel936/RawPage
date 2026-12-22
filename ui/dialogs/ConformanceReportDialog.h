// ui/dialogs/ConformanceReportDialog -- what `save.checkConformance` shows: the document checked against PDF/A-1b, 2b,
// 3b, PDF/X-1a and X-4, every violation with its rule, its clause, its page and its object, and what is NOT checked.
// Stage 8 T10, decision D8-18 (`Stage8-SaveExport-Plan.md` §3.5; guide A-64).
//
// IT RUNS NOTHING ITSELF AND CHANGES NOTHING (`CLAUDE.md`'s standing rule; a report is not a command, D8-1): the check
// is the window's (`Runner::check`, `core::CopyRunner::check` on its thread), of the document AS A SAVE WOULD WRITE IT
// NOW -- unsaved edits in it, so an object number is the one the session holds. One check answers all five targets;
// choosing another target shows its report at once, and says so to the window (`Runner::chose`), which keeps it in
// `documents/conformanceTarget`.
//
// A ROW LEADS TO ITS PLACE (A-64): choosing one asks the window to show its page and, where it has one, its box -- an
// annotation's rectangle, the first place an image is drawn (`Runner::show`). A row of the file or the document has no
// page and moves nothing. *Copy Report* puts the whole report on the clipboard as text: the target, the verdict, every
// row, and every requirement not checked.
//
// WHAT A CLEAN REPORT SAYS: *none of the rules RawPage checks is broken* -- never *conforms* -- with the list of what
// is not checked beside it (D8-18). A PDF/X report also says that no validator but ours has judged those rules (P-5).
//
// NOT MODAL: the person reads the report and the page together. Every connection to a child is to a lambda holding
// `this`, disconnected in the destructor (convention 10); an answer arriving after the dialog closed reaches nothing
// (the window holds it by `QPointer`).

#ifndef RAWPAGE_UI_DIALOGS_CONFORMANCEREPORTDIALOG_H
#define RAWPAGE_UI_DIALOGS_CONFORMANCEREPORTDIALOG_H

#include "core/Geometry.h"
#include "core/Result.h"
#include "core/doc/Conformance.h"
#include "core/doc/CopyRunner.h"

#include <QDialog>
#include <QSize>
#include <QString>

#include <functional>
#include <optional>

class QComboBox;
class QLabel;
class QListWidget;
class QPushButton;
class QTableWidget;

namespace rawpage::ui {

class ConformanceReportDialog : public QDialog {
    Q_OBJECT

public:
    using CheckDone = core::CopyRunner::CheckDone;
    struct Runner {
        std::function<core::Status(CheckDone done)> check;                         // answers at once whether it started
        std::function<void(int page, std::optional<core::PdfRect> box)> show;      // a row was chosen
        std::function<void(core::ConformanceTarget target)> chose;                 // another target was chosen
    };

    // Asks for the check at once.
    ConformanceReportDialog(core::ConformanceTarget target, Runner runner, QWidget* parent = nullptr);
    ~ConformanceReportDialog() override;

    // Stage 8 guide I-48, the user's size: the window opens at 1250 by 650 (Qt's units; 1875 by 975 pixels on a screen at
    // 150 %), or its content's size where that is larger -- `ui::DialogSizer` opens it at this hint, capped to its screen.
    static QSize openingSize() { return QSize(1250, 650); }
    QSize sizeHint() const override;

    // *Check Again*: false, and said in place, when the runner did not start.
    bool check();
    // The answer, as the window's runner posts it.
    void showReports(core::Result<core::ConformanceReports> reports);
    void setTarget(core::ConformanceTarget target);
    core::ConformanceTarget target() const noexcept { return target_; }
    // One violation in one line, `<rule>: <context> -- Page <n>`, each part only where there is one: what a conforming
    // copy lists as left. The rule's words hold no placeholder (Stage 8 guide I-42).
    static QString lineFor(const core::ConformanceViolation& violation);
    // The report shown, as text: what *Copy Report* puts on the clipboard.
    QString reportText() const;
    // Chooses row `row` of the table, as a click does.
    void chooseRow(int row);
    const core::ConformanceReport* current() const;
    bool isChecking() const noexcept { return checking_; }

    QComboBox* targets() const { return targets_; }
    QTableWidget* table() const { return table_; }
    QListWidget* notChecked() const { return notChecked_; }
    QLabel* state() const { return state_; }
    QLabel* bound() const { return bound_; }
    QPushButton* againButton() const { return again_; }
    QPushButton* copyButton() const { return copy_; }

private:
    void fill();
    void rowChosen(int row);

    Runner runner_;
    core::ConformanceTarget target_;
    bool checking_ = false;
    std::optional<core::ConformanceReports> reports_;
    std::optional<core::Error> refusal_;
    // The violation each table row shows; -1 for an *and N more* row.
    std::vector<int> rows_;

    QComboBox* targets_ = nullptr;
    QLabel* state_ = nullptr;
    QLabel* bound_ = nullptr;
    QTableWidget* table_ = nullptr;
    QListWidget* notChecked_ = nullptr;
    QPushButton* again_ = nullptr;
    QPushButton* copy_ = nullptr;
};

} // namespace rawpage::ui

#endif // RAWPAGE_UI_DIALOGS_CONFORMANCEREPORTDIALOG_H
