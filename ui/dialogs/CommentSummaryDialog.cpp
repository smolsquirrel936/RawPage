// ui/dialogs/CommentSummaryDialog -- implementation. Stage 8 T17 (D8-29). The header says what it collects.

#include "ui/dialogs/CommentSummaryDialog.h"

#include "ui/shell/Catalog.h"

#include <QCheckBox>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QGroupBox>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QRadioButton>
#include <QVBoxLayout>

#include <string>

namespace rawpage::ui {

namespace {

QString layoutKey(core::SummaryLayout layout)
{
    const std::string_view name = core::summaryLayoutName(layout);
    return QStringLiteral("summary.layout.") + QString::fromLatin1(name.data(), static_cast<qsizetype>(name.size()));
}

} // namespace

CommentSummaryDialog::CommentSummaryDialog(int comments, core::SummaryLayout layout, bool allPages, QString proposedCsv, QWidget* parent)
    : QDialog(parent)
{
    setObjectName(QStringLiteral("commentSummaryDialog"));
    setWindowTitle(catalog::translate(catalog::key::SummaryTitle));
    auto* column = new QVBoxLayout(this);

    count_ = new QLabel(catalog::translate(catalog::key::SummaryCount).arg(comments), this);
    count_->setObjectName(QStringLiteral("summaryCount"));
    count_->setWordWrap(true);
    column->addWidget(count_);

    auto* layouts = new QGroupBox(catalog::translate(catalog::key::SummaryLayout), this);
    auto* layoutsColumn = new QVBoxLayout(layouts);
    for (int at = 0; at < core::kSummaryLayoutCount; ++at) {
        const auto value = static_cast<core::SummaryLayout>(at);
        auto* button = new QRadioButton(catalog::translate(layoutKey(value)), layouts);
        const std::string_view name = core::summaryLayoutName(value);
        button->setObjectName(QStringLiteral("summaryLayout_") + QString::fromLatin1(name.data(), static_cast<qsizetype>(name.size())));
        button->setChecked(value == layout);
        layoutsColumn->addWidget(button);
        layouts_[static_cast<std::size_t>(at)] = button;
    }
    // I-66: under the layouts it belongs to.
    allPages_ = new QCheckBox(catalog::translate(catalog::key::SummaryAllPages), layouts);
    allPages_->setObjectName(QStringLiteral("summaryAllPages"));
    allPages_->setChecked(allPages);
    layoutsColumn->addWidget(allPages_);
    column->addWidget(layouts);

    auto* make = new QGroupBox(catalog::translate(catalog::key::SummaryMake), this);
    auto* makeColumn = new QVBoxLayout(make);
    document_ = new QRadioButton(catalog::translate(catalog::key::SummaryAsDocument), make);
    document_->setObjectName(QStringLiteral("summaryAsDocument"));
    csv_ = new QRadioButton(catalog::translate(catalog::key::SummaryAsCsv), make);
    csv_->setObjectName(QStringLiteral("summaryAsCsv"));
    document_->setChecked(true);
    auto* fileRow = new QHBoxLayout;
    path_ = new QLineEdit(proposedCsv, make);
    path_->setObjectName(QStringLiteral("summaryCsvPath"));
    browse_ = new QPushButton(catalog::translate(catalog::key::SummaryBrowse), make);
    fileRow->addWidget(path_, 1);
    fileRow->addWidget(browse_);
    makeColumn->addWidget(document_);
    makeColumn->addWidget(csv_);
    makeColumn->addLayout(fileRow);
    column->addWidget(make);

    notice_ = new QLabel(this);
    notice_->setObjectName(QStringLiteral("summaryNotice"));
    notice_->setWordWrap(true);
    notice_->setVisible(false);
    column->addWidget(notice_);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    connect(buttons, &QDialogButtonBox::accepted, this, [this] { tryAccept(); });
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    column->addWidget(buttons);

    connect(csv_, &QRadioButton::toggled, this, [this] { follow(); });
    for (QRadioButton* button : layouts_) connect(button, &QRadioButton::toggled, this, [this] { follow(); });
    connect(browse_, &QPushButton::clicked, this, [this] {
        const QString chosen = QFileDialog::getSaveFileName(this, catalog::translate(catalog::key::SummaryChooseFile), path_->text(),
                                                            catalog::translate(catalog::key::SummaryCsvFilter));
        if (!chosen.isEmpty()) path_->setText(chosen);
    });
    follow();
}

CommentSummaryDialog::~CommentSummaryDialog() = default;

void CommentSummaryDialog::follow()
{
    // A CSV holds the text and no page: the layout means nothing to it.
    const bool csv = csv_->isChecked();
    path_->setEnabled(csv);
    browse_->setEnabled(csv);
    for (QRadioButton* button : layouts_) button->setEnabled(!csv);
    // Whether the pages with no comment are placed: a question only a layout that places pages asks (I-66).
    allPages_->setEnabled(!csv && !layouts_[static_cast<std::size_t>(core::SummaryLayout::CommentsOnly)]->isChecked());
    notice_->setVisible(false);
}

core::Result<CommentSummaryDialog::Choice> CommentSummaryDialog::choice() const
{
    Choice out;
    for (int at = 0; at < core::kSummaryLayoutCount; ++at)
        if (layouts_[static_cast<std::size_t>(at)]->isChecked()) out.layout = static_cast<core::SummaryLayout>(at);
    out.allPages = allPages_->isChecked();
    out.csv = csv_->isChecked();
    out.path = path_->text().trimmed();
    if (out.csv && out.path.isEmpty())
        return core::Error{core::ErrorCode::InvalidArgument, QLatin1String("error.summary.noFile"), QString()};
    return out;
}

bool CommentSummaryDialog::tryAccept()
{
    core::Result<Choice> chosen = choice();
    if (!chosen) {
        notice_->setText(catalog::translateError(QString(chosen.error().messageKey), chosen.error().context));
        notice_->setVisible(true);
        return false;
    }
    accept();
    return true;
}

bool CommentSummaryDialog::canAsk()
{
    return QGuiApplication::platformName() != QLatin1String("offscreen");
}

} // namespace rawpage::ui
