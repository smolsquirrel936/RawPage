// ui/dialogs/ExportDialog -- implementation. Stage 8 T12. The header says what it collects and who asks.

#include "ui/dialogs/ExportDialog.h"

#include "core/doc/PageRanges.h"
#include "ui/shell/Catalog.h"

#include <QButtonGroup>
#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFormLayout>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QRadioButton>
#include <QSpinBox>
#include <QVBoxLayout>

#include <algorithm>

namespace rawpage::ui {
namespace {

// A namespace reference each: the key's last segment is the token (`prefs.choice.imageFormat.png`).
QString formatKey(core::ImageFormat format)
{
    const std::string_view name = core::imageFormatName(format);
    return QStringLiteral("prefs.choice.imageFormat.") + QString::fromLatin1(name.data(), static_cast<qsizetype>(name.size()));
}
QString colourKey(core::ImageColour colour)
{
    const std::string_view name = core::imageColourName(colour);
    return QStringLiteral("prefs.choice.imageColour.") + QString::fromLatin1(name.data(), static_cast<qsizetype>(name.size()));
}

} // namespace

ExportDialog::ExportDialog(const Offer& offer, QWidget* parent) : QDialog(parent), offer_(offer)
{
    setObjectName(QStringLiteral("exportDialog"));
    setWindowTitle(catalog::translate(catalog::key::ExportsTitle));

    format_ = new QComboBox(this);
    format_->setObjectName(QStringLiteral("exportFormat"));
    for (const core::ImageFormat each : core::kImageFormats) format_->addItem(catalog::translate(formatKey(each)), static_cast<int>(each));
    format_->setCurrentIndex(std::max(0, format_->findData(static_cast<int>(offer.encoding.format))));

    dpi_ = new QSpinBox(this);
    dpi_->setObjectName(QStringLiteral("exportDpi"));
    dpi_->setRange(core::kMinExportDpi, core::kMaxExportDpi);
    dpi_->setValue(std::clamp(offer.encoding.dpi, core::kMinExportDpi, core::kMaxExportDpi));
    dpi_->setSuffix(catalog::translate(catalog::key::ExportsDpiUnit));

    colour_ = new QComboBox(this);
    colour_->setObjectName(QStringLiteral("exportColour"));
    for (const core::ImageColour each : core::kImageColours) colour_->addItem(catalog::translate(colourKey(each)), static_cast<int>(each));
    colour_->setCurrentIndex(std::max(0, colour_->findData(static_cast<int>(offer.encoding.colour))));

    monochrome_ = new QComboBox(this);
    monochrome_->setObjectName(QStringLiteral("exportMonochrome"));
    monochrome_->addItem(catalog::translate(catalog::key::ExportsThreshold), static_cast<int>(core::Monochrome::Threshold));
    monochrome_->addItem(catalog::translate(catalog::key::ExportsDiffusion), static_cast<int>(core::Monochrome::Diffusion));
    threshold_ = new QSpinBox(this);
    threshold_->setObjectName(QStringLiteral("exportThreshold"));
    threshold_->setRange(1, 255);
    threshold_->setValue(offer.encoding.threshold);

    antialias_ = new QCheckBox(catalog::translate(catalog::key::ExportsAntialias), this);
    antialias_->setObjectName(QStringLiteral("exportAntialias"));
    antialias_->setChecked(true);

    all_ = new QRadioButton(catalog::translate(catalog::key::ExportsPagesAll).arg(offer.pageCount), this);
    all_->setObjectName(QStringLiteral("exportPagesAll"));
    current_ = new QRadioButton(catalog::translate(catalog::key::ExportsPagesCurrent).arg(offer.currentPage + 1), this);
    current_->setObjectName(QStringLiteral("exportPagesCurrent"));
    range_ = new QRadioButton(catalog::translate(catalog::key::ExportsPagesRange), this);
    range_->setObjectName(QStringLiteral("exportPagesRange"));
    rangeText_ = new QLineEdit(this);
    rangeText_->setObjectName(QStringLiteral("exportRange"));
    selected_ = new QRadioButton(catalog::translate(catalog::key::ExportsPagesSelected).arg(static_cast<int>(offer.selectedPages.size())), this);
    selected_->setObjectName(QStringLiteral("exportPagesSelected"));
    selected_->setVisible(offer.selectedPages.size() > 1);
    region_ = new QRadioButton(catalog::translate(catalog::key::ExportsPagesRegion).arg(offer.regionPage.value_or(0) + 1), this);
    region_->setObjectName(QStringLiteral("exportPagesRegion"));
    region_->setVisible(offer.regionPage.has_value());
    auto* pageGroup = new QButtonGroup(this);
    for (QRadioButton* button : {all_, current_, range_, selected_, region_}) pageGroup->addButton(button);
    (offer.selectedPages.size() > 1 ? selected_ : all_)->setChecked(true);

    multiPage_ = new QCheckBox(catalog::translate(catalog::key::ExportsMultiPage), this);
    multiPage_->setObjectName(QStringLiteral("exportMultiPage"));

    folder_ = new QLineEdit(offer.folder, this);
    folder_->setObjectName(QStringLiteral("exportFolder"));
    auto* browse = new QPushButton(catalog::translate(catalog::key::ExportsBrowse), this);
    browse->setObjectName(QStringLiteral("exportBrowse"));
    pattern_ = new QLineEdit(offer.namePattern, this);
    pattern_->setObjectName(QStringLiteral("exportPattern"));
    auto* hint = new QLabel(catalog::translate(catalog::key::ExportsNameHint), this);
    hint->setWordWrap(true);
    problem_ = new QLabel(this);
    problem_->setObjectName(QStringLiteral("exportProblem"));
    problem_->setWordWrap(true);

    auto* form = new QFormLayout;
    form->addRow(catalog::translate(catalog::key::ExportsFormat), format_);
    form->addRow(catalog::translate(catalog::key::ExportsResolution), dpi_);
    form->addRow(catalog::translate(catalog::key::ExportsColour), colour_);
    auto* mono = new QHBoxLayout;
    mono->addWidget(monochrome_, 1);
    mono->addWidget(threshold_);
    form->addRow(catalog::translate(catalog::key::ExportsMonochrome), mono);
    form->addRow(QString(), antialias_);
    auto* pages = new QVBoxLayout;
    pages->addWidget(all_);
    pages->addWidget(current_);
    auto* range = new QHBoxLayout;
    range->addWidget(range_);
    range->addWidget(rangeText_, 1);
    pages->addLayout(range);
    pages->addWidget(selected_);
    pages->addWidget(region_);
    pages->addWidget(multiPage_);
    form->addRow(catalog::translate(catalog::key::ExportsPages), pages);
    auto* folderRow = new QHBoxLayout;
    folderRow->addWidget(folder_, 1);
    folderRow->addWidget(browse);
    form->addRow(catalog::translate(catalog::key::ExportsFolder), folderRow);
    form->addRow(catalog::translate(catalog::key::ExportsNamePattern), pattern_);
    form->addRow(QString(), hint);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    export_ = buttons->button(QDialogButtonBox::Ok);
    export_->setText(catalog::translate(catalog::key::ExportsExport));
    buttons->button(QDialogButtonBox::Cancel)->setText(catalog::translate(catalog::key::OptimizeCancel));
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);

    auto* layout = new QVBoxLayout(this);
    layout->addLayout(form);
    layout->addWidget(problem_);
    layout->addWidget(buttons);

    connect(browse, &QPushButton::clicked, this, [this] { this->browse(); });
    for (QComboBox* box : {format_, colour_, monochrome_}) connect(box, &QComboBox::currentIndexChanged, this, [this] { follow(); });
    connect(pageGroup, &QButtonGroup::buttonToggled, this, [this] { follow(); });
    for (QLineEdit* edit : {rangeText_, folder_, pattern_}) connect(edit, &QLineEdit::textChanged, this, [this] { follow(); });
    follow();
}

void ExportDialog::follow()
{
    const bool mono = static_cast<core::ImageColour>(colour_->currentData().toInt()) == core::ImageColour::BlackWhite;
    monochrome_->setEnabled(mono);
    threshold_->setEnabled(mono && static_cast<core::Monochrome>(monochrome_->currentData().toInt()) == core::Monochrome::Threshold);
    rangeText_->setEnabled(range_->isChecked());
    const Choice now = choice();
    const auto pages = pagesOf(now, offer_);
    const bool tiff = now.encoding.format == core::ImageFormat::Tiff;
    multiPage_->setEnabled(tiff && !region_->isChecked() && pages && pages.value().size() > 1);
    QString problem;
    if (!pages) problem = catalog::translateError(QString(pages.error().messageKey), pages.error().context);
    else if (now.folder.trimmed().isEmpty()) problem = catalog::translate(catalog::key::ExportsNoFolder);
    else if (now.namePattern.trimmed().isEmpty()) problem = catalog::translateError(QStringLiteral("error.export.emptyPattern"), QString());
    problem_->setText(problem);
    problem_->setVisible(!problem.isEmpty());
    export_->setEnabled(problem.isEmpty());
}

void ExportDialog::browse()
{
    const QString chosen = QFileDialog::getExistingDirectory(this, catalog::translate(catalog::key::ExportsChooseFolder), folder_->text());
    if (!chosen.isEmpty()) folder_->setText(chosen);
}

ExportDialog::Choice ExportDialog::choice() const
{
    Choice out;
    out.pages = region_->isChecked() ? Pages::Region : selected_->isChecked() ? Pages::Selected : range_->isChecked() ? Pages::Range
                : current_->isChecked() ? Pages::Current : Pages::All;
    out.range = rangeText_->text();
    out.encoding.format = static_cast<core::ImageFormat>(format_->currentData().toInt());
    out.encoding.colour = static_cast<core::ImageColour>(colour_->currentData().toInt());
    out.encoding.monochrome = static_cast<core::Monochrome>(monochrome_->currentData().toInt());
    out.encoding.threshold = threshold_->value();
    out.encoding.dpi = dpi_->value();
    out.antialias = antialias_->isChecked();
    out.multiPage = multiPage_->isEnabled() && multiPage_->isChecked();
    out.folder = folder_->text().trimmed();
    out.namePattern = pattern_->text();
    return out;
}

core::Result<std::vector<int>> ExportDialog::pagesOf(const Choice& choice, const Offer& offer)
{
    switch (choice.pages) {
    case Pages::All: {
        std::vector<int> all(static_cast<std::size_t>(std::max(0, offer.pageCount)));
        for (int i = 0; i < offer.pageCount; ++i) all[static_cast<std::size_t>(i)] = i;
        return all;
    }
    case Pages::Current: return std::vector<int>{offer.currentPage};
    case Pages::Range: return core::parsePageRanges(choice.range, offer.pageCount);
    case Pages::Selected: return offer.selectedPages;
    case Pages::Region: return std::vector<int>{offer.regionPage.value_or(offer.currentPage)};
    }
    return std::vector<int>{};
}

QSize ExportDialog::sizeHint() const
{
    return QDialog::sizeHint().expandedTo(openingSize());
}

void ExportDialog::chooseAnotherName()
{
    // The names' pattern is what makes the names; the folder is beside it.
    pattern_->setFocus(Qt::OtherFocusReason);
    pattern_->selectAll();
}

bool ExportDialog::canAsk()
{
    return QGuiApplication::platformName() != QLatin1String("offscreen");
}

} // namespace rawpage::ui
