// ui/dialogs/ComparisonReportDialog -- implementation. Stage 8 T18 (D8-30). The header says what it collects.

#include "ui/dialogs/ComparisonReportDialog.h"

#include "ui/shell/Catalog.h"

#include <QDialogButtonBox>
#include <QGuiApplication>
#include <QLabel>
#include <QPushButton>
#include <QRadioButton>
#include <QVBoxLayout>

namespace rawpage::ui {

ComparisonReportDialog::ComparisonReportDialog(int differences, QWidget* parent) : QDialog(parent)
{
    setObjectName(QStringLiteral("comparisonReportDialog"));
    setWindowTitle(catalog::translate(catalog::key::CompareReportTitle));
    auto* column = new QVBoxLayout(this);

    count_ = new QLabel(catalog::translate(catalog::key::CompareReportCount).arg(differences), this);
    count_->setObjectName(QStringLiteral("comparisonReportCount"));
    count_->setWordWrap(true);
    column->addWidget(count_);

    annotated_ = new QRadioButton(catalog::translate(catalog::key::CompareReportAnnotated), this);
    annotated_->setObjectName(QStringLiteral("comparisonReportAnnotated"));
    summary_ = new QRadioButton(catalog::translate(catalog::key::CompareReportSummary), this);
    summary_->setObjectName(QStringLiteral("comparisonReportSummary"));
    annotated_->setChecked(true);
    column->addWidget(annotated_);
    column->addWidget(summary_);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    buttons->button(QDialogButtonBox::Ok)->setText(catalog::translate(catalog::key::CompareReportMake));
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    column->addWidget(buttons);
}

ComparisonReportDialog::~ComparisonReportDialog() = default;

core::text::ComparisonReportKind ComparisonReportDialog::choice() const
{
    return summary_->isChecked() ? core::text::ComparisonReportKind::Summary : core::text::ComparisonReportKind::Annotated;
}

bool ComparisonReportDialog::canAsk()
{
    return QGuiApplication::platformName() != QLatin1String("offscreen");
}

} // namespace rawpage::ui
