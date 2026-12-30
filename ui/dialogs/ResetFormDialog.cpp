// ui/dialogs/ResetFormDialog -- implementation. Stage 9 T9. The header says what it asks.

#include "ui/dialogs/ResetFormDialog.h"

#include "ui/dialogs/PlainRows.h"
#include "ui/shell/Catalog.h"

#include <QDialogButtonBox>
#include <QHeaderView>
#include <QLabel>
#include <QTableWidget>
#include <QVBoxLayout>

namespace rawpage::ui {

ResetFormDialog::ResetFormDialog(const core::FormModel& forms, QWidget* parent)
    : QDialog(parent)
{
    setObjectName(QStringLiteral("resetFormDialog"));
    setWindowTitle(catalog::translate(catalog::key::FormsResetTitle));
    auto* layout = new QVBoxLayout(this);
    auto* prompt = new QLabel(catalog::translate(catalog::key::FormsResetPrompt), this);
    prompt->setWordWrap(true);
    layout->addWidget(prompt);

    table_ = new QTableWidget(this);
    table_->setObjectName(QStringLiteral("resetFormFields"));
    table_->setColumnCount(1);
    table_->setHorizontalHeaderLabels({catalog::translate(catalog::key::FormsResetColumn)});
    table_->horizontalHeader()->setStretchLastSection(true);
    table_->verticalHeader()->hide();
    table_->setSelectionBehavior(QAbstractItemView::SelectRows);
    table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    for (const core::FormField& field : forms.fields()) {
        if (field.type == core::FieldType::PushButton || field.type == core::FieldType::Signature
            || field.type == core::FieldType::Unknown || field.isPassword())
            continue;
        const int row = table_->rowCount();
        table_->insertRow(row);
        auto* item = new QTableWidgetItem(field.name);
        item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsUserCheckable);
        item->setCheckState(Qt::Checked);
        table_->setItem(row, 0, item);
    }
    showPlainRows(*table_);   // convention 27
    layout->addWidget(table_);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    layout->addWidget(buttons);
}

QStringList ResetFormDialog::chosen() const
{
    QStringList out;
    for (int row = 0; row < table_->rowCount(); ++row) {
        const QTableWidgetItem* item = table_->item(row, 0);
        if (item != nullptr && item->checkState() == Qt::Checked) out << item->text();
    }
    return out;
}

bool ResetFormDialog::allChosen() const
{
    return chosen().size() == table_->rowCount();
}

} // namespace rawpage::ui
