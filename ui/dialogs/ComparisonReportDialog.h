// ui/dialogs/ComparisonReportDialog -- what `compare.showReport` asks: the comparison as a SUMMARY page, or as the ANNOTATED
// report -- that summary in front of the newer document's pages, each difference marked. Stage 8 T18, decision D8-30
// (`Stage8-SaveExport-Plan.md` §3.8); guide cases A-99, A-100, M-10.
//
// IT COLLECTS ONE CHOICE AND DECIDES NOTHING: what is in the report is the comparison window's result
// (`core/text/ComparisonReport`), which the dialog only counts for the person. It opens on the annotated report -- the one of
// the two that holds the other -- reads no setting and writes nothing.

#ifndef RAWPAGE_UI_DIALOGS_COMPARISONREPORTDIALOG_H
#define RAWPAGE_UI_DIALOGS_COMPARISONREPORTDIALOG_H

#include "core/text/ComparisonReport.h"

#include <QDialog>

class QLabel;
class QRadioButton;

namespace rawpage::ui {

class ComparisonReportDialog : public QDialog {
    Q_OBJECT

public:
    // `differences` the comparison found.
    explicit ComparisonReportDialog(int differences, QWidget* parent = nullptr);
    ~ComparisonReportDialog() override;

    QRadioButton* summaryButton() const { return summary_; }
    QRadioButton* annotatedButton() const { return annotated_; }
    QLabel* count() const { return count_; }

    core::text::ComparisonReportKind choice() const;

    static bool canAsk();

private:
    QLabel* count_ = nullptr;
    QRadioButton* summary_ = nullptr;
    QRadioButton* annotated_ = nullptr;
};

} // namespace rawpage::ui

#endif // RAWPAGE_UI_DIALOGS_COMPARISONREPORTDIALOG_H
