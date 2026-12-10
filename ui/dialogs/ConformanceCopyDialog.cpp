// ui/dialogs/ConformanceCopyDialog -- implementation. Stage 8 T11. The header says what it collects and who asks.

#include "ui/dialogs/ConformanceCopyDialog.h"

#include "ui/shell/Catalog.h"

#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QGuiApplication>
#include <QLabel>
#include <QPushButton>
#include <QSpinBox>
#include <QVBoxLayout>

namespace rawpage::ui {
namespace {

QString targetKey(core::ConformanceTarget target)
{
    const std::string_view name = core::conformanceTargetName(target);
    // A namespace reference, `conformance.target.`: the key's last segment is the target's token (T10's report too).
    return QStringLiteral("conformance.target.") + QString::fromLatin1(name.data(), static_cast<qsizetype>(name.size()));
}

} // namespace

ConformanceCopyDialog::ConformanceCopyDialog(core::ConformanceTarget initial, QWidget* parent) : QDialog(parent)
{
    setObjectName(QStringLiteral("conformanceCopyDialog"));
    setWindowTitle(catalog::translate(catalog::key::ConformanceCopyTitle));

    target_ = new QComboBox(this);
    target_->setObjectName(QStringLiteral("conformanceCopyTarget"));
    for (const core::ConformanceTarget each : core::kConformanceTargets)
        target_->addItem(catalog::translate(targetKey(each)), static_cast<int>(each));
    target_->setCurrentIndex(static_cast<int>(initial));

    dpi_ = new QSpinBox(this);
    dpi_->setObjectName(QStringLiteral("conformanceCopyDpi"));
    dpi_->setRange(kMinimumDpi, kMaximumDpi);
    dpi_->setValue(300);
    dpi_->setSuffix(catalog::translate(catalog::key::ConformanceCopyDpiUnit));
    dpiLabel_ = new QLabel(catalog::translate(catalog::key::ConformanceCopyDpi), this);
    dpiLabel_->setBuddy(dpi_);

    auto* form = new QFormLayout;
    form->addRow(catalog::translate(catalog::key::ConformanceCopyTarget), target_);
    form->addRow(dpiLabel_, dpi_);
    auto* note = new QLabel(catalog::translate(catalog::key::ConformanceCopyNote), this);
    note->setObjectName(QStringLiteral("conformanceCopyNote"));
    note->setWordWrap(true);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    buttons->button(QDialogButtonBox::Ok)->setText(catalog::translate(catalog::key::ConformanceCopySave));
    buttons->button(QDialogButtonBox::Cancel)->setText(catalog::translate(catalog::key::OptimizeCancel));
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);

    auto* layout = new QVBoxLayout(this);
    layout->addLayout(form);
    layout->addWidget(note);
    layout->addWidget(buttons);

    connect(target_, &QComboBox::currentIndexChanged, this, [this] { follow(); });
    follow();
}

void ConformanceCopyDialog::follow()
{
    const bool flattens = resolutionOffered();
    dpi_->setEnabled(flattens);
    dpiLabel_->setEnabled(flattens);
}

bool ConformanceCopyDialog::resolutionOffered() const
{
    return static_cast<core::ConformanceTarget>(target_->currentData().toInt()) == core::ConformanceTarget::PdfA1b;
}

ConformanceCopyDialog::Choice ConformanceCopyDialog::choice() const
{
    return Choice{static_cast<core::ConformanceTarget>(target_->currentData().toInt()), dpi_->value()};
}

bool ConformanceCopyDialog::canAsk()
{
    return QGuiApplication::platformName() != QLatin1String("offscreen");
}

} // namespace rawpage::ui
