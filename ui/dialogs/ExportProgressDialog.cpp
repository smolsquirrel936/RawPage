// ui/dialogs/ExportProgressDialog -- see the header (Stage 8 guide I-60).

#include "ui/dialogs/ExportProgressDialog.h"

#include "ui/shell/Catalog.h"

#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QProgressBar>
#include <QPushButton>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>

namespace rawpage::ui {

namespace {

// "0:07", "1:05", "12:40": minutes and seconds, as a person reads a stopwatch.
QString clockOf(qint64 ms)
{
    const qint64 seconds = std::max<qint64>(0, ms / 1000);
    return QStringLiteral("%1:%2").arg(seconds / 60).arg(seconds % 60, 2, 10, QLatin1Char('0'));
}

} // namespace

ExportProgressDialog::ExportProgressDialog(const QString& title, QWidget* parent) : QDialog(parent)
{
    setObjectName(QStringLiteral("flowProgress"));
    setWindowTitle(title);
    setWindowModality(Qt::NonModal);
    setAttribute(Qt::WA_DeleteOnClose);

    step_ = new QLabel(this);
    step_->setObjectName(QStringLiteral("flowProgressStep"));
    step_->setWordWrap(true);
    step_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    hint_ = new QLabel(this);
    hint_->setObjectName(QStringLiteral("flowProgressHint"));
    hint_->setWordWrap(true);
    hint_->hide();
    bar_ = new QProgressBar(this);
    bar_->setObjectName(QStringLiteral("flowProgressBar"));
    bar_->setRange(0, 0);
    bar_->setTextVisible(false);
    elapsed_ = new QLabel(this);
    elapsed_->setObjectName(QStringLiteral("flowProgressElapsed"));

    cancel_ = new QPushButton(catalog::translate(catalog::key::OptimizeCancel), this);
    cancel_->setObjectName(QStringLiteral("flowProgressCancel"));
    openFile_ = new QPushButton(catalog::translate(catalog::key::ExportsProgressOpenFile), this);
    openFile_->setObjectName(QStringLiteral("flowProgressOpenFile"));
    openFolder_ = new QPushButton(catalog::translate(catalog::key::ExportsProgressOpenFolder), this);
    openFolder_->setObjectName(QStringLiteral("flowProgressOpenFolder"));
    close_ = new QPushButton(catalog::translate(catalog::key::ExportsProgressClose), this);
    close_->setObjectName(QStringLiteral("flowProgressClose"));
    openFile_->hide();
    openFolder_->hide();
    close_->hide();
    cancel_->setDefault(true);
    connect(cancel_, &QPushButton::clicked, this, &ExportProgressDialog::pressCancel);
    connect(openFile_, &QPushButton::clicked, this, &ExportProgressDialog::pressOpenFile);
    connect(openFolder_, &QPushButton::clicked, this, &ExportProgressDialog::pressOpenFolder);
    connect(close_, &QPushButton::clicked, this, &QDialog::close);

    auto* buttons = new QHBoxLayout;
    buttons->addWidget(elapsed_);
    buttons->addStretch(1);
    buttons->addWidget(openFile_);
    buttons->addWidget(openFolder_);
    buttons->addWidget(close_);
    buttons->addWidget(cancel_);
    auto* layout = new QVBoxLayout(this);
    layout->addWidget(step_);
    layout->addWidget(hint_);
    layout->addWidget(bar_);
    layout->addStretch(1);
    layout->addLayout(buttons);

    clock_.start();
    timer_ = new QTimer(this);
    timer_->setInterval(250);
    connect(timer_, &QTimer::timeout, this, &ExportProgressDialog::tick);
    timer_->start();
    tick();
}

ExportProgressDialog::~ExportProgressDialog()
{
    // Convention 10's shape: nothing outlives this that could call into it -- the timer is a child, and the step's
    // counter is the caller's, read only from `tick`.
    timer_->stop();
    counted_ = {};
}

void ExportProgressDialog::setStep(const QString& text, int total, std::function<int()> counted, const QString& hint)
{
    if (state_ != State::Working) return;
    step_->setText(text);
    hint_->setText(hint);
    hint_->setVisible(!hint.isEmpty());
    total_ = total;
    counted_ = std::move(counted);
    if (total_ > 0) bar_->setRange(0, total_);
    else bar_->setRange(0, 0);
    tick();
}

void ExportProgressDialog::finish(const QString& text, const QString& path)
{
    state_ = State::Done;
    path_ = path;
    timer_->stop();
    tick();
    step_->setText(text);
    hint_->hide();
    bar_->setRange(0, 1);
    bar_->setValue(1);
    cancel_->hide();
    const bool there = !path.isEmpty() && QFileInfo::exists(path);
    openFile_->setVisible(there);
    openFolder_->setVisible(there);
    close_->show();
    close_->setDefault(true);
    close_->setFocus(Qt::OtherFocusReason);
}

void ExportProgressDialog::fail(const QString& text)
{
    state_ = State::Failed;
    timer_->stop();
    tick();
    step_->setText(text);
    hint_->hide();
    bar_->hide();
    cancel_->hide();
    openFile_->hide();
    openFolder_->hide();
    close_->show();
    close_->setDefault(true);
    close_->setFocus(Qt::OtherFocusReason);
}

void ExportProgressDialog::dismiss()
{
    timer_->stop();
    cancel_->setEnabled(false);   // so `reject` sends no Cancel of its own
    reject();
}

QString ExportProgressDialog::stepText() const
{
    return state_ == State::Working ? step_->text() : QString();
}

QString ExportProgressDialog::outcomeText() const
{
    return state_ == State::Working ? QString() : step_->text();
}

QSize ExportProgressDialog::sizeHint() const
{
    return QDialog::sizeHint().expandedTo(openingSize());
}

void ExportProgressDialog::tick()
{
    elapsed_->setText(catalog::translate(catalog::key::ExportsProgressElapsed).arg(clockOf(clock_.elapsed())));
    if (state_ == State::Working && total_ > 0 && counted_) bar_->setValue(std::clamp(counted_(), 0, total_));
}

void ExportProgressDialog::pressCancel()
{
    if (state_ != State::Working) return;
    cancel_->setEnabled(false);
    step_->setText(catalog::translate(catalog::key::ExportsProgressStopping));
    emit cancelRequested();
}

void ExportProgressDialog::pressOpenFile()
{
    emit openFileRequested(path_);
}

void ExportProgressDialog::pressOpenFolder()
{
    emit openFolderRequested(QFileInfo(path_).absolutePath());
}

void ExportProgressDialog::reject()
{
    // Closed while it works -- the title bar's cross, Escape -- is a Cancel: a window that disappears and leaves the run
    // going was I-60's complaint in the other direction.
    if (state_ == State::Working && cancel_->isEnabled()) pressCancel();
    QDialog::reject();
}

} // namespace rawpage::ui
