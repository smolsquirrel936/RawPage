// ui/dialogs/PrintDialog -- implementation. Stage 8 T13. The header says what it collects, how the preview is the plan, and
// who asks.

#include "ui/dialogs/PrintDialog.h"

#include "core/doc/PageTree.h"
#include "ui/print/PagePrinter.h"
#include "ui/shell/Catalog.h"

#include <QButtonGroup>
#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPixmap>
#include <QPushButton>
#include <QRadioButton>
#include <QSpinBox>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace rawpage::ui {
namespace {

// The preview's box: the sheet drawn as large as fits it, at a whole resolution.
constexpr int kPreviewWidth = 300;
constexpr int kPreviewHeight = 390;
constexpr int kMinPreviewDpi = 8;

// The layout combo's entries: one page a side, each n-up count, a booklet -- its data the count, 0 and -1.
constexpr int kLayoutPages = 0;
constexpr int kLayoutBooklet = -1;

QString commentsKey(core::PrintComments value)
{
    const std::string_view name = core::printCommentsName(value);
    return QStringLiteral("prefs.choice.printComments.") + QString::fromLatin1(name.data(), static_cast<qsizetype>(name.size()));
}

} // namespace

PrintDialog::PrintDialog(const Offer& offer, QWidget* parent) : QDialog(parent), offer_(offer)
{
    setObjectName(QStringLiteral("printDialog"));
    setWindowTitle(catalog::translate(catalog::key::PrintingTitle));
    const int pageCount = static_cast<int>(offer.document.shown.size());

    printer_ = new QComboBox(this);
    printer_->setObjectName(QStringLiteral("printPrinter"));
    int chosen = 0;
    for (std::size_t i = 0; i < offer.printers.size(); ++i) {
        printer_->addItem(offer.printers[i].name);
        if (offer.printers[i].isDefault) chosen = static_cast<int>(i);
    }
    printer_->setCurrentIndex(offer.printers.empty() ? -1 : chosen);
    tray_ = new QComboBox(this);
    tray_->setObjectName(QStringLiteral("printTray"));

    copies_ = new QSpinBox(this);
    copies_->setObjectName(QStringLiteral("printCopies"));
    copies_->setRange(1, core::kMaxPrintCopies);
    collate_ = new QCheckBox(catalog::translate(catalog::key::PrintingCollate), this);
    collate_->setObjectName(QStringLiteral("printCollate"));
    collate_->setChecked(true);

    all_ = new QRadioButton(catalog::translate(catalog::key::PrintingPagesAll).arg(pageCount), this);
    all_->setObjectName(QStringLiteral("printPagesAll"));
    current_ = new QRadioButton(catalog::translate(catalog::key::PrintingPagesCurrent).arg(offer.document.current + 1), this);
    current_->setObjectName(QStringLiteral("printPagesCurrent"));
    range_ = new QRadioButton(catalog::translate(catalog::key::PrintingPagesRange), this);
    range_->setObjectName(QStringLiteral("printPagesRange"));
    rangeText_ = new QLineEdit(this);
    rangeText_->setObjectName(QStringLiteral("printRange"));
    selected_ = new QRadioButton(catalog::translate(catalog::key::PrintingPagesSelected).arg(static_cast<int>(offer.document.selected.size())), this);
    selected_->setObjectName(QStringLiteral("printPagesSelected"));
    selected_->setVisible(offer.document.selected.size() > 1);
    auto* pageGroup = new QButtonGroup(this);
    for (QRadioButton* button : {all_, current_, range_, selected_}) pageGroup->addButton(button);
    all_->setChecked(true);
    parity_ = new QComboBox(this);
    parity_->setObjectName(QStringLiteral("printParity"));
    parity_->addItem(catalog::translate(catalog::key::PrintingSubsetAll), static_cast<int>(core::PageParity::Any));
    parity_->addItem(catalog::translate(catalog::key::PrintingSubsetOdd), static_cast<int>(core::PageParity::Odd));
    parity_->addItem(catalog::translate(catalog::key::PrintingSubsetEven), static_cast<int>(core::PageParity::Even));
    reversed_ = new QCheckBox(catalog::translate(catalog::key::PrintingReversed), this);
    reversed_->setObjectName(QStringLiteral("printReversed"));

    layout_ = new QComboBox(this);
    layout_->setObjectName(QStringLiteral("printLayout"));
    layout_->addItem(catalog::translate(catalog::key::PrintingLayoutPages), kLayoutPages);
    for (const int count : core::kNUpCounts) layout_->addItem(catalog::translate(catalog::key::PrintingLayoutNUp).arg(count), count);
    layout_->addItem(catalog::translate(catalog::key::PrintingLayoutBooklet), kLayoutBooklet);
    binding_ = new QComboBox(this);
    binding_->setObjectName(QStringLiteral("printBinding"));
    binding_->addItem(catalog::translate(catalog::key::PrintingBindingLeft), static_cast<int>(core::ImpositionBinding::Left));
    binding_->addItem(catalog::translate(catalog::key::PrintingBindingRight), static_cast<int>(core::ImpositionBinding::Right));

    scaling_ = new QComboBox(this);
    scaling_->setObjectName(QStringLiteral("printScaling"));
    scaling_->addItem(catalog::translate(catalog::key::PrintingScalingFit), static_cast<int>(core::PrintScaling::Fit));
    scaling_->addItem(catalog::translate(catalog::key::PrintingScalingShrink), static_cast<int>(core::PrintScaling::ShrinkOnly));
    scaling_->addItem(catalog::translate(catalog::key::PrintingScalingActual), static_cast<int>(core::PrintScaling::ActualSize));
    scaling_->addItem(catalog::translate(catalog::key::PrintingScalingPercent), static_cast<int>(core::PrintScaling::Percent));
    percent_ = new QDoubleSpinBox(this);
    percent_->setObjectName(QStringLiteral("printPercent"));
    percent_->setRange(core::kMinPrintPercent, core::kMaxPrintPercent);
    percent_->setDecimals(0);
    percent_->setValue(100.0);
    percent_->setSuffix(catalog::translate(catalog::key::PrintingPercentUnit));
    orientation_ = new QComboBox(this);
    orientation_->setObjectName(QStringLiteral("printOrientation"));
    orientation_->addItem(catalog::translate(catalog::key::PrintingOrientationAuto), static_cast<int>(core::SheetOrientation::Auto));
    orientation_->addItem(catalog::translate(catalog::key::PrintingOrientationPortrait), static_cast<int>(core::SheetOrientation::Portrait));
    orientation_->addItem(catalog::translate(catalog::key::PrintingOrientationLandscape), static_cast<int>(core::SheetOrientation::Landscape));
    centre_ = new QCheckBox(catalog::translate(catalog::key::PrintingCentre), this);
    centre_->setObjectName(QStringLiteral("printCentre"));
    centre_->setChecked(true);

    duplex_ = new QComboBox(this);
    duplex_->setObjectName(QStringLiteral("printDuplex"));
    duplex_->addItem(catalog::translate(catalog::key::PrintingDuplexNone), static_cast<int>(core::DuplexFlip::OneSided));
    duplex_->addItem(catalog::translate(catalog::key::PrintingDuplexLong), static_cast<int>(core::DuplexFlip::LongEdge));
    duplex_->addItem(catalog::translate(catalog::key::PrintingDuplexShort), static_cast<int>(core::DuplexFlip::ShortEdge));
    grey_ = new QCheckBox(catalog::translate(catalog::key::PrintingGrey), this);
    grey_->setObjectName(QStringLiteral("printGrey"));
    comments_ = new QComboBox(this);
    comments_->setObjectName(QStringLiteral("printComments"));
    for (const core::PrintComments value : {core::PrintComments::None, core::PrintComments::AsPrinted, core::PrintComments::Summary})
        if (value != core::PrintComments::Summary || !offer.summarySheets.empty())
            comments_->addItem(catalog::translate(commentsKey(value)), static_cast<int>(value));
    // The setting's -- and, where it asks for a summary there is nothing to make, the document's comments as it prints them.
    const int offered = comments_->findData(static_cast<int>(offer.comments));
    comments_->setCurrentIndex(offered >= 0 ? offered : std::max(0, comments_->findData(static_cast<int>(core::PrintComments::AsPrinted))));

    lowQuality_ = new QLabel(catalog::translate(catalog::key::PrintingLowQuality).arg(offer.dpiCap), this);
    lowQuality_->setObjectName(QStringLiteral("printLowQuality"));
    lowQuality_->setWordWrap(true);
    lowQuality_->setVisible(offer.dpiCap < core::kMaxPrintDpi);
    problem_ = new QLabel(this);
    problem_->setObjectName(QStringLiteral("printProblem"));
    problem_->setWordWrap(true);

    preview_ = new QLabel(this);
    preview_->setObjectName(QStringLiteral("printPreview"));
    preview_->setFixedSize(kPreviewWidth, kPreviewHeight);
    preview_->setAlignment(Qt::AlignCenter);
    sideLabel_ = new QLabel(this);
    sideLabel_->setObjectName(QStringLiteral("printSide"));
    previous_ = new QPushButton(catalog::translate(catalog::key::PrintingPrevious), this);
    previous_->setObjectName(QStringLiteral("printPrevious"));
    next_ = new QPushButton(catalog::translate(catalog::key::PrintingNext), this);
    next_->setObjectName(QStringLiteral("printNext"));

    auto* form = new QFormLayout;
    form->addRow(catalog::translate(catalog::key::PrintingPrinter), printer_);
    form->addRow(catalog::translate(catalog::key::PrintingTray), tray_);
    auto* copiesRow = new QHBoxLayout;
    copiesRow->addWidget(copies_);
    copiesRow->addWidget(collate_);
    copiesRow->addStretch(1);
    form->addRow(catalog::translate(catalog::key::PrintingCopies), copiesRow);
    auto* pages = new QVBoxLayout;
    pages->addWidget(all_);
    pages->addWidget(current_);
    auto* rangeRow = new QHBoxLayout;
    rangeRow->addWidget(range_);
    rangeRow->addWidget(rangeText_, 1);
    pages->addLayout(rangeRow);
    pages->addWidget(selected_);
    pages->addWidget(parity_);
    pages->addWidget(reversed_);
    form->addRow(catalog::translate(catalog::key::PrintingPages), pages);
    auto* layoutRow = new QHBoxLayout;
    layoutRow->addWidget(layout_, 1);
    layoutRow->addWidget(binding_);
    form->addRow(catalog::translate(catalog::key::PrintingLayout), layoutRow);
    auto* sizeRow = new QHBoxLayout;
    sizeRow->addWidget(scaling_, 1);
    sizeRow->addWidget(percent_);
    form->addRow(catalog::translate(catalog::key::PrintingScaling), sizeRow);
    form->addRow(catalog::translate(catalog::key::PrintingOrientation), orientation_);
    form->addRow(QString(), centre_);
    form->addRow(catalog::translate(catalog::key::PrintingDuplex), duplex_);
    form->addRow(QString(), grey_);
    form->addRow(catalog::translate(catalog::key::PrintingComments), comments_);

    auto* side = new QVBoxLayout;
    side->addWidget(preview_);
    auto* stepRow = new QHBoxLayout;
    stepRow->addWidget(previous_);
    stepRow->addWidget(sideLabel_, 1, Qt::AlignCenter);
    stepRow->addWidget(next_);
    side->addLayout(stepRow);
    side->addStretch(1);

    auto* columns = new QHBoxLayout;
    columns->addLayout(form, 1);
    columns->addLayout(side);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    print_ = buttons->button(QDialogButtonBox::Ok);
    print_->setText(catalog::translate(catalog::key::PrintingPrint));
    buttons->button(QDialogButtonBox::Cancel)->setText(catalog::translate(catalog::key::OptimizeCancel));
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);

    auto* layout = new QVBoxLayout(this);
    layout->addLayout(columns);
    layout->addWidget(lowQuality_);
    layout->addWidget(problem_);
    layout->addWidget(buttons);

    if (offer.backend != nullptr && offer.scheduler != nullptr) {
        printer_preview_ = std::make_unique<PagePrinter>(*offer.backend, *offer.scheduler);
    }
    connect(previous_, &QPushButton::clicked, this, [this] { showSide(previewSide_ - 1); });
    connect(next_, &QPushButton::clicked, this, [this] { showSide(previewSide_ + 1); });
    for (QComboBox* box : {printer_, tray_, parity_, layout_, binding_, scaling_, orientation_, duplex_, comments_})
        connect(box, &QComboBox::currentIndexChanged, this, [this] { follow(); });
    for (QCheckBox* box : {collate_, reversed_, centre_, grey_}) connect(box, &QCheckBox::toggled, this, [this] { follow(); });
    connect(copies_, &QSpinBox::valueChanged, this, [this] { follow(); });
    connect(percent_, &QDoubleSpinBox::valueChanged, this, [this] { follow(); });
    connect(pageGroup, &QButtonGroup::buttonToggled, this, [this] { follow(); });
    connect(rangeText_, &QLineEdit::textChanged, this, [this] { follow(); });
    follow();
}

PrintDialog::~PrintDialog()
{
    // The preview's printer first: it may be drawing into the sheets.
    printer_preview_.reset();
    sheets_.reset();
}

const platform::PrinterInfo* PrintDialog::printerOf(const Choice& choice, const Offer& offer)
{
    for (const platform::PrinterInfo& info : offer.printers)
        if (info.name == choice.printer) return &info;
    return nullptr;
}

core::PrintPaper PrintDialog::paperFor(const Choice& choice, const Offer& offer)
{
    const int cap = std::clamp(offer.dpiCap, core::kMinPrintDpi, core::kMaxPrintDpi);
    core::PrintPaper paper;
    if (!choice.outputFile.isEmpty()) {
        paper.size = choice.outputPaper;
        paper.dpi = std::clamp(choice.outputDpi, core::kMinPrintDpi, cap);
        return paper;
    }
    const platform::PrinterInfo* info = printerOf(choice, offer);
    // A driver that said nothing of its paper is planned on Letter at 600 dpi, the whole sheet: what it then does with
    // the margins is its own, and M-07's to see.
    paper.dpi = std::clamp(info != nullptr && info->dpi > 0 ? info->dpi : core::kMaxPrintDpi, core::kMinPrintDpi, cap);
    if (info != nullptr && info->paperWidth > 0.0 && info->paperHeight > 0.0) {
        paper.size = core::PdfSize{info->paperWidth, info->paperHeight};
        paper.printable = core::SheetRect{info->printableX, info->printableY, info->printableWidth, info->printableHeight};
    }
    return paper;
}

core::Result<core::PrintPlan> PrintDialog::planFor(const Choice& choice, const Offer& offer)
{
    if (choice.outputFile.isEmpty() && printerOf(choice, offer) == nullptr)
        return core::Error{core::ErrorCode::Unavailable, QLatin1String("error.print.noPrinter"), choice.printer};
    if (choice.comments == core::PrintComments::Summary && !offer.summarySheets.empty()) {
        core::PrintDocument withSummary = offer.document;
        withSummary.appended = offer.summarySheets;
        return core::planPrint(choice.spec, paperFor(choice, offer), withSummary);
    }
    return core::planPrint(choice.spec, paperFor(choice, offer), offer.document);
}

PrintDialog::Choice PrintDialog::choice() const
{
    Choice out;
    out.printer = printer_->currentText();
    out.tray = tray_->currentData().toInt();
    core::PrintSpec& spec = out.spec;
    spec.pages = selected_->isChecked() ? core::PrintPageSet::Selected
                 : range_->isChecked()  ? core::PrintPageSet::Range
                 : current_->isChecked() ? core::PrintPageSet::Current
                                         : core::PrintPageSet::All;
    spec.range = rangeText_->text();
    spec.parity = static_cast<core::PageParity>(parity_->currentData().toInt());
    spec.reversed = reversed_->isChecked();
    spec.copies = copies_->value();
    spec.collate = collate_->isChecked();
    const int layout = layout_->currentData().toInt();
    spec.layout = layout == kLayoutPages ? core::PrintLayout::Pages : layout == kLayoutBooklet ? core::PrintLayout::Booklet : core::PrintLayout::NUp;
    if (spec.layout == core::PrintLayout::NUp) spec.imposition.perSheet = layout;
    spec.imposition.binding = static_cast<core::ImpositionBinding>(binding_->currentData().toInt());
    spec.scaling = static_cast<core::PrintScaling>(scaling_->currentData().toInt());
    spec.percent = percent_->value();
    spec.orientation = static_cast<core::SheetOrientation>(orientation_->currentData().toInt());
    spec.centre = centre_->isChecked();
    spec.duplex = duplex_->isEnabled() ? static_cast<core::DuplexFlip>(duplex_->currentData().toInt()) : core::DuplexFlip::OneSided;
    out.grey = grey_->isChecked();
    out.comments = static_cast<core::PrintComments>(comments_->currentData().toInt());
    return out;
}

void PrintDialog::follow()
{
    // The printer's own abilities: its trays, two-sided only where it can, grey fixed where it prints no colour.
    const Choice before = choice();
    const platform::PrinterInfo* info = printerOf(before, offer_);
    const int tray = tray_->currentData().toInt();
    {
        const QSignalBlocker hold(tray_);
        tray_->clear();
        tray_->addItem(catalog::translate(catalog::key::PrintingTrayAuto), 0);
        if (info != nullptr)
            for (const platform::PrinterTray& each : info->trays) tray_->addItem(each.name, each.id);
        tray_->setCurrentIndex(std::max(0, tray_->findData(tray)));
    }
    tray_->setEnabled(info != nullptr && !info->trays.empty());
    const bool twoSided = info != nullptr && info->supportsDuplex;
    duplex_->setEnabled(twoSided);
    if (!twoSided) {
        const QSignalBlocker hold(duplex_);
        duplex_->setCurrentIndex(0);
    }
    const bool colour = info == nullptr || info->supportsColor;
    if (!colour) {
        const QSignalBlocker hold(grey_);
        grey_->setChecked(true);
    }
    grey_->setEnabled(colour);
    rangeText_->setEnabled(range_->isChecked());
    const int layout = layout_->currentData().toInt();
    binding_->setEnabled(layout == kLayoutBooklet);
    scaling_->setEnabled(layout == kLayoutPages);
    centre_->setEnabled(layout == kLayoutPages);
    percent_->setEnabled(layout == kLayoutPages && static_cast<core::PrintScaling>(scaling_->currentData().toInt()) == core::PrintScaling::Percent);
    collate_->setEnabled(copies_->value() > 1);

    const core::Result<core::PrintPlan> made = plan();
    QString problem;
    if (offer_.printers.empty()) problem = catalog::translate(catalog::key::PrintingNoPrinter);
    else if (!made) problem = catalog::translateError(QString(made.error().messageKey), made.error().context);
    problem_->setText(problem);
    problem_->setVisible(!problem.isEmpty());
    print_->setEnabled(problem.isEmpty());
    previewSides_ = made ? static_cast<int>(made.value().sides.size()) : 0;
    previewSide_ = std::clamp(previewSide_, 0, std::max(0, previewSides_ - 1));
    refreshPreview();
}

// Until the side drawn is SHOWN -- the runner lets go a pump turn before its `done` is delivered.
bool PrintDialog::isPreviewing() const noexcept
{
    return previewing_;
}

void PrintDialog::showSide(int side)
{
    if (previewSides_ <= 0) return;
    previewSide_ = std::clamp(side, 0, previewSides_ - 1);
    refreshPreview();
}

void PrintDialog::refreshPreview()
{
    previous_->setEnabled(previewSide_ > 0);
    next_->setEnabled(previewSide_ + 1 < previewSides_);
    sideLabel_->setText(previewSides_ > 0 ? catalog::translate(catalog::key::PrintingSideOf).arg(previewSide_ + 1).arg(previewSides_) : QString());
    if (!printer_preview_ || offer_.model == nullptr) return;
    // ONE DRAWING AT A TIME: a change while one draws cancels it and asks again when it has let go.
    if (printer_preview_->isRunning()) {
        previewAgain_ = true;
        printer_preview_->cancel();
        return;
    }
    previewAgain_ = false;
    previewing_ = false;
    const core::Result<core::PrintPlan> made = plan();
    if (!made || made.value().sides.empty()) {
        previewImage_ = QImage();
        preview_->clear();
        return;
    }
    const core::PrintPlan& drawn = made.value();
    previewDpi_ = std::max(kMinPreviewDpi, static_cast<int>(std::floor(72.0 * std::min(kPreviewWidth / drawn.sheet.width, kPreviewHeight / drawn.sheet.height))));
    const core::PixelRect sheet = core::toPixels(core::SheetRect{0.0, 0.0, drawn.sheet.width, drawn.sheet.height}, previewDpi_);
    sheets_ = std::make_unique<PictureSheets>(QSize(sheet.width, sheet.height));
    PagePrinter::Options options;
    const Choice now = choice();
    options.flags = PagePrinter::flagsFor(now.comments != core::PrintComments::None, now.grey);
    options.dpi = previewDpi_;
    options.firstSide = previewSide_;
    options.sideCount = 1;
    const core::Status started = printer_preview_->start(offer_.handle, *offer_.model, offer_.revision, drawn, options, *sheets_, {},
                                                         [this](PrintOutcome outcome) {
                                                             previewing_ = false;
                                                             if (previewAgain_) {
                                                                 refreshPreview();
                                                                 return;
                                                             }
                                                             if (outcome.failed || outcome.cancelled || !sheets_ || sheets_->sides().empty()) return;
                                                             previewImage_ = sheets_->sides().front();
                                                             preview_->setPixmap(QPixmap::fromImage(previewImage_));
                                                         });
    if (!started) previewImage_ = QImage();
    else previewing_ = true;
}

bool PrintDialog::canAsk()
{
    return QGuiApplication::platformName() != QLatin1String("offscreen");
}

} // namespace rawpage::ui
