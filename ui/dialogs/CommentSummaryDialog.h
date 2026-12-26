// ui/dialogs/CommentSummaryDialog -- what `comment.summarize` asks: which of the four layouts, and whether the summary is a
// new document or a CSV file, and where that goes. Stage 8 T17, decision D8-29 (`Stage8-SaveExport-Plan.md` §3.8); guide
// cases A-94, A-97, M-09.
//
// IT COLLECTS PARAMETERS AND DECIDES NOTHING: what is in a summary is the Comments pane's query (`core/doc/CommentSummary`),
// which the dialog only counts for the person -- *n comments, as the Comments pane lists them* -- so nobody is surprised that
// a filter they forgot is in force. The layout opens on `layout` -- the shell's `commenting/summaryLayout` -- and `choice()`
// is what the dialog says when OK is pressed, which the shell writes back. Since Stage 8 guide I-66 (`Deferred-Work.md`
// DW-7) it also asks whether the pages with no comment are placed -- opened on `commenting/summaryAllPages` -- a question
// only the three layouts that place pages ask, so it is greyed for *Comments only* and for a CSV. A CSV needs a file: OK with none is refused in
// place (`error.summary.noFile`). The dialog reads no setting and writes no file itself.

#ifndef RAWPAGE_UI_DIALOGS_COMMENTSUMMARYDIALOG_H
#define RAWPAGE_UI_DIALOGS_COMMENTSUMMARYDIALOG_H

#include "core/Result.h"
#include "core/settings/CommentingTypes.h"

#include <QDialog>
#include <QString>

#include <array>
#include <optional>

class QCheckBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QRadioButton;

namespace rawpage::ui {

class CommentSummaryDialog : public QDialog {
    Q_OBJECT

public:
    struct Choice {
        core::SummaryLayout layout = core::SummaryLayout::Connectors;
        bool allPages = false;      // the pages with no comment placed too
        bool csv = false;           // a CSV file at `path`, else a new document in an untitled tab
        QString path;
    };

    // `comments` the pane lists, `proposedCsv` the file a CSV is proposed as.
    CommentSummaryDialog(int comments, core::SummaryLayout layout, bool allPages, QString proposedCsv, QWidget* parent = nullptr);
    ~CommentSummaryDialog() override;

    QRadioButton* layoutButton(core::SummaryLayout layout) const { return layouts_[static_cast<std::size_t>(layout)]; }
    QCheckBox* allPages() const { return allPages_; }
    QRadioButton* asDocument() const { return document_; }
    QRadioButton* asCsv() const { return csv_; }
    QLineEdit* path() const { return path_; }
    QLabel* notice() const { return notice_; }
    QLabel* count() const { return count_; }

    // What the dialog says now, or why not -- a CSV with no file -- by key.
    core::Result<Choice> choice() const;
    // What OK does, callable without `exec()`: accepts, or says why in place and stays open.
    bool tryAccept();

    static bool canAsk();

private:
    void follow();

    std::array<QRadioButton*, core::kSummaryLayoutCount> layouts_{};
    QCheckBox* allPages_ = nullptr;
    QRadioButton* document_ = nullptr;
    QRadioButton* csv_ = nullptr;
    QLineEdit* path_ = nullptr;
    QPushButton* browse_ = nullptr;
    QLabel* notice_ = nullptr;
    QLabel* count_ = nullptr;
};

} // namespace rawpage::ui

#endif // RAWPAGE_UI_DIALOGS_COMMENTSUMMARYDIALOG_H
