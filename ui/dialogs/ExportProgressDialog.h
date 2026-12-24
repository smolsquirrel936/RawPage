// ui/dialogs/ExportProgressDialog -- what an export to Word, Excel, PowerPoint, HTML, RTF or text is doing, and what it
// did. Stage 8 guide I-60 (M-06, 2026-12-24): until then such an export said itself on the STATUS BAR alone -- "Reading
// the text of 79 page(s)...", then the result -- and a person who did not watch the status bar did not know it had
// started, was still working, or had finished; and nothing stopped it, so Word's own conversion of a large deck could only
// be waited out (I-59).
//
// WHAT IT SHOWS: the step (reading the pages, counted; writing; Word converting), the time since it began, and Cancel.
// Then, in the same window, the outcome -- the text the status bar says, with *Open File*, *Open Folder* and *Close* -- or
// the failure, with *Close*. A person's own Cancel closes it: their no is said on the status bar, never painted red
// (Stage 8 guide I-37).
//
// NON-MODAL, as the picture export's and the optimizer's progress windows are (M-08): the person reads on while it runs.
// It COLLECTS NOTHING AND RUNS NOTHING (the standing rule): Cancel, Open File and Open Folder are signals; `MainWindow`
// stops the run and hands the file or its folder to the shell (`Services::openExternally`).
//
// IT IS NOT a `QProgressDialog`: that one has no place for an outcome, and it closes itself or resets when its value
// reaches its end, which a run of unknown length (Word's) never has.

#ifndef RAWPAGE_UI_DIALOGS_EXPORTPROGRESSDIALOG_H
#define RAWPAGE_UI_DIALOGS_EXPORTPROGRESSDIALOG_H

#include <QDialog>
#include <QElapsedTimer>
#include <QString>

#include <functional>

class QLabel;
class QProgressBar;
class QPushButton;
class QTimer;

namespace rawpage::ui {

class ExportProgressDialog : public QDialog {
    Q_OBJECT

public:
    enum class State { Working, Done, Failed };

    ExportProgressDialog(const QString& title, QWidget* parent = nullptr);
    ~ExportProgressDialog() override;

    // The step under way. `total` > 0 shows a bar of `counted()` out of `total`, read at each tick; otherwise the bar
    // only says it is busy. `hint`, when not empty, is a second line (Word's: how long it can take).
    void setStep(const QString& text, int total = 0, std::function<int()> counted = {}, const QString& hint = QString());
    // The outcome: the text, and the file it wrote, which Open File and Open Folder hand to the shell.
    void finish(const QString& text, const QString& path);
    void fail(const QString& text);
    // Closed by its owner -- the run was cancelled, or its document closed -- with no Cancel of its own sent.
    void dismiss();

    State state() const { return state_; }
    QString stepText() const;
    QString outcomeText() const;
    QString path() const { return path_; }
    qint64 elapsedMs() const { return clock_.elapsed(); }

    // Wide enough for a path on one line; not the export dialogs' 750 x 450 (I-54), because it holds three lines.
    static QSize openingSize() { return QSize(600, 180); }
    QSize sizeHint() const override;

    // Escape, the title bar's cross and Close all reach it (`QDialog::closeEvent` calls it); while it works, that is a
    // Cancel. It then closes as a dialog does -- it does NOT call `close()`, which from inside a close is refused and
    // left the window open.
    void reject() override;

signals:
    void cancelRequested();
    void openFileRequested(const QString& path);
    void openFolderRequested(const QString& folder);

private:
    void tick();
    void pressCancel();
    void pressOpenFile();
    void pressOpenFolder();

    State state_ = State::Working;
    QString path_;
    int total_ = 0;
    std::function<int()> counted_;
    QElapsedTimer clock_;
    QTimer* timer_ = nullptr;
    QLabel* step_ = nullptr;
    QLabel* hint_ = nullptr;
    QLabel* elapsed_ = nullptr;
    QProgressBar* bar_ = nullptr;
    QPushButton* cancel_ = nullptr;
    QPushButton* openFile_ = nullptr;
    QPushButton* openFolder_ = nullptr;
    QPushButton* close_ = nullptr;
};

} // namespace rawpage::ui

#endif // RAWPAGE_UI_DIALOGS_EXPORTPROGRESSDIALOG_H
