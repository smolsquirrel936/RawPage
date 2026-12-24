// ui/dialogs/TextExportDialog -- implementation. Stage 8 T14. The header says what it collects and who asks.

#include "ui/dialogs/TextExportDialog.h"

#include "core/doc/PageRanges.h"
#include "core/export/HtmlWriter.h"
#include "ui/shell/Catalog.h"

#include <QButtonGroup>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QRadioButton>
#include <QVBoxLayout>

#include <algorithm>

namespace rawpage::ui {
namespace {

QString filterOf(core::FlowFormat format);

} // namespace

QString TextExportDialog::titleOf(core::FlowFormat format)
{
    switch (format) {
    case core::FlowFormat::Text: return catalog::translate(catalog::key::ExportsFlowTitleText);
    case core::FlowFormat::Html: return catalog::translate(catalog::key::ExportsFlowTitleHtml);
    case core::FlowFormat::Rtf: return catalog::translate(catalog::key::ExportsFlowTitleRtf);
    case core::FlowFormat::Docx: return catalog::translate(catalog::key::ExportsFlowTitleWord);
    case core::FlowFormat::Xlsx: return catalog::translate(catalog::key::ExportsFlowTitleExcel);
    case core::FlowFormat::Pptx: return catalog::translate(catalog::key::ExportsFlowTitlePowerPoint);
    }
    return QString();
}

namespace {

QString filterOf(core::FlowFormat format)
{
    switch (format) {
    case core::FlowFormat::Text: return catalog::translate(catalog::key::ExportsFilterText);
    case core::FlowFormat::Html: return catalog::translate(catalog::key::ExportsFilterHtml);
    case core::FlowFormat::Rtf: return catalog::translate(catalog::key::ExportsFilterRtf);
    case core::FlowFormat::Docx: return catalog::translate(catalog::key::ExportsFilterWord);
    case core::FlowFormat::Xlsx: return catalog::translate(catalog::key::ExportsFilterExcel);
    case core::FlowFormat::Pptx: return catalog::translate(catalog::key::ExportsFilterPowerPoint);
    }
    return QString();
}

} // namespace

TextExportDialog::TextExportDialog(const Offer& offer, QWidget* parent) : QDialog(parent), offer_(offer)
{
    setObjectName(QStringLiteral("textExportDialog"));
    setWindowTitle(titleOf(offer.format));

    all_ = new QRadioButton(catalog::translate(catalog::key::ExportsPagesAll).arg(offer.pageCount), this);
    all_->setObjectName(QStringLiteral("flowPagesAll"));
    current_ = new QRadioButton(catalog::translate(catalog::key::ExportsPagesCurrent).arg(offer.currentPage + 1), this);
    current_->setObjectName(QStringLiteral("flowPagesCurrent"));
    range_ = new QRadioButton(catalog::translate(catalog::key::ExportsPagesRange), this);
    range_->setObjectName(QStringLiteral("flowPagesRange"));
    rangeText_ = new QLineEdit(this);
    rangeText_->setObjectName(QStringLiteral("flowRange"));
    auto* pageGroup = new QButtonGroup(this);
    for (QRadioButton* button : {all_, current_, range_}) pageGroup->addButton(button);
    all_->setChecked(true);

    path_ = new QLineEdit(offer.path, this);
    path_->setObjectName(QStringLiteral("flowPath"));
    auto* browse = new QPushButton(catalog::translate(catalog::key::ExportsBrowse), this);
    browse->setObjectName(QStringLiteral("flowBrowse"));

    reading_ = new QRadioButton(catalog::translate(catalog::key::ExportsTextReading), this);
    reading_->setObjectName(QStringLiteral("flowTextReading"));
    layout_ = new QRadioButton(catalog::translate(catalog::key::ExportsTextLayout), this);
    layout_->setObjectName(QStringLiteral("flowTextLayout"));
    auto* modeGroup = new QButtonGroup(this);
    modeGroup->addButton(reading_);
    modeGroup->addButton(layout_);
    (offer.layoutPreserving ? layout_ : reading_)->setChecked(true);

    inside_ = new QRadioButton(catalog::translate(catalog::key::ExportsPicturesInside), this);
    inside_->setObjectName(QStringLiteral("flowPicturesInside"));
    beside_ = new QRadioButton(this);
    beside_->setObjectName(QStringLiteral("flowPicturesBeside"));
    auto* pictureGroup = new QButtonGroup(this);
    pictureGroup->addButton(inside_);
    pictureGroup->addButton(beside_);
    inside_->setChecked(true);

    firstParty_ = new QRadioButton(catalog::translate(catalog::key::ExportsEngineFirstParty), this);
    firstParty_->setObjectName(QStringLiteral("flowEngineFirstParty"));
    word_ = new QRadioButton(catalog::translate(offer.wordAvailable ? catalog::key::ExportsEngineWord : catalog::key::ExportsEngineWordAbsent), this);
    word_->setObjectName(QStringLiteral("flowEngineWord"));
    word_->setEnabled(offer.wordAvailable);
    auto* engineGroup = new QButtonGroup(this);
    engineGroup->addButton(firstParty_);
    engineGroup->addButton(word_);
    // Word only where Word is offered -- for Word and RTF -- and only where it is installed.
    const bool officeFormat = offer.format == core::FlowFormat::Docx || offer.format == core::FlowFormat::Rtf;
    (officeFormat && offer.wordAvailable && offer.engine == core::OfficeEngine::OfficeBridge ? word_ : firstParty_)->setChecked(true);

    perTable_ = new QRadioButton(catalog::translate(catalog::key::ExportsSheetsPerTable), this);
    perTable_->setObjectName(QStringLiteral("flowSheetsPerTable"));
    perPage_ = new QRadioButton(catalog::translate(catalog::key::ExportsSheetsPerPage), this);
    perPage_->setObjectName(QStringLiteral("flowSheetsPerPage"));
    auto* sheetGroup = new QButtonGroup(this);
    sheetGroup->addButton(perTable_);
    sheetGroup->addButton(perPage_);
    (offer.sheetPerPage ? perPage_ : perTable_)->setChecked(true);

    problem_ = new QLabel(this);
    problem_->setObjectName(QStringLiteral("flowProblem"));
    problem_->setWordWrap(true);

    auto* form = new QFormLayout;
    auto* pages = new QVBoxLayout;
    pages->addWidget(all_);
    pages->addWidget(current_);
    auto* range = new QHBoxLayout;
    range->addWidget(range_);
    range->addWidget(rangeText_, 1);
    pages->addLayout(range);
    form->addRow(catalog::translate(catalog::key::ExportsPages), pages);
    auto* fileRow = new QHBoxLayout;
    fileRow->addWidget(path_, 1);
    fileRow->addWidget(browse);
    form->addRow(catalog::translate(catalog::key::ExportsFile), fileRow);
    if (offer.format == core::FlowFormat::Text) {
        auto* mode = new QVBoxLayout;
        mode->addWidget(reading_);
        mode->addWidget(layout_);
        form->addRow(catalog::translate(catalog::key::ExportsTextMode), mode);
    } else {
        reading_->hide();
        layout_->hide();
    }
    if (offer.format == core::FlowFormat::Html) {
        auto* pictures = new QVBoxLayout;
        pictures->addWidget(inside_);
        pictures->addWidget(beside_);
        form->addRow(catalog::translate(catalog::key::ExportsPictures), pictures);
    } else {
        inside_->hide();
        beside_->hide();
    }
    if (offer.format == core::FlowFormat::Docx || offer.format == core::FlowFormat::Rtf) {
        auto* engine = new QVBoxLayout;
        engine->addWidget(firstParty_);
        engine->addWidget(word_);
        form->addRow(catalog::translate(catalog::key::ExportsEngine), engine);
    } else {
        firstParty_->hide();
        word_->hide();
    }
    if (offer.format == core::FlowFormat::Xlsx) {
        auto* sheets = new QVBoxLayout;
        sheets->addWidget(perTable_);
        sheets->addWidget(perPage_);
        form->addRow(catalog::translate(catalog::key::ExportsSheets), sheets);
    } else {
        perTable_->hide();
        perPage_->hide();
    }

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
    connect(pageGroup, &QButtonGroup::buttonToggled, this, [this] { follow(); });
    connect(engineGroup, &QButtonGroup::buttonToggled, this, [this] { follow(); });
    for (QLineEdit* edit : {rangeText_, path_}) connect(edit, &QLineEdit::textChanged, this, [this] { follow(); });
    follow();
}

void TextExportDialog::follow()
{
    // Word converts the whole document: the pages are all, and the other two are not offered.
    const bool whole = word_->isChecked();
    if (whole && !all_->isChecked()) all_->setChecked(true);
    current_->setEnabled(!whole);
    range_->setEnabled(!whole);
    rangeText_->setEnabled(range_->isChecked() && !whole);
    // THE FOLDER IT WOULD MAKE, named as the person will find it.
    beside_->setText(catalog::translate(catalog::key::ExportsPicturesBeside)
                         .arg(core::HtmlWriter::folderFor(QFileInfo(path_->text().trimmed()).completeBaseName())));
    const Choice now = choice();
    const auto pages = pagesOf(now, offer_);
    QString problem;
    if (!pages) problem = catalog::translateError(QString(pages.error().messageKey), pages.error().context);
    else if (now.path.isEmpty() || QFileInfo(now.path).fileName().isEmpty()) problem = catalog::translate(catalog::key::ExportsNoFile);
    problem_->setText(problem);
    problem_->setVisible(!problem.isEmpty());
    export_->setEnabled(problem.isEmpty());
}

void TextExportDialog::browse()
{
    const QString chosen = QFileDialog::getSaveFileName(this, catalog::translate(catalog::key::ExportsChooseFile), path_->text(),
                                                        filterOf(offer_.format), nullptr, QFileDialog::DontConfirmOverwrite);
    if (!chosen.isEmpty()) path_->setText(chosen);
}

TextExportDialog::Choice TextExportDialog::choice() const
{
    Choice out;
    out.pages = range_->isChecked() ? Pages::Range : current_->isChecked() ? Pages::Current : Pages::All;
    out.range = rangeText_->text();
    out.path = path_->text().trimmed();
    out.layoutPreserving = layout_->isChecked();
    out.picturesBeside = beside_->isChecked();
    out.engine = word_->isChecked() ? core::OfficeEngine::OfficeBridge : core::OfficeEngine::FirstParty;
    out.sheetPerPage = perPage_->isChecked();
    return out;
}

core::Result<std::vector<int>> TextExportDialog::pagesOf(const Choice& choice, const Offer& offer)
{
    switch (choice.pages) {
    case Pages::All: {
        std::vector<int> all(static_cast<std::size_t>(std::max(0, offer.pageCount)));
        for (int i = 0; i < offer.pageCount; ++i) all[static_cast<std::size_t>(i)] = i;
        return all;
    }
    case Pages::Current: return std::vector<int>{offer.currentPage};
    case Pages::Range: return core::parsePageRanges(choice.range, offer.pageCount);
    }
    return std::vector<int>{};
}

QString TextExportDialog::extensionOf(core::FlowFormat format)
{
    switch (format) {
    case core::FlowFormat::Text: return QStringLiteral(".txt");
    case core::FlowFormat::Html: return QStringLiteral(".html");
    case core::FlowFormat::Rtf: return QStringLiteral(".rtf");
    case core::FlowFormat::Docx: return QStringLiteral(".docx");
    case core::FlowFormat::Xlsx: return QStringLiteral(".xlsx");
    case core::FlowFormat::Pptx: return QStringLiteral(".pptx");
    }
    return QString();
}

QSize TextExportDialog::sizeHint() const
{
    return QDialog::sizeHint().expandedTo(openingSize());
}

void TextExportDialog::chooseAnotherName()
{
    // The name without its extension chosen, as a Save dialog chooses it.
    const QString text = path_->text();
    const QFileInfo file(text);
    const qsizetype start = text.size() - file.fileName().size();
    path_->setFocus(Qt::OtherFocusReason);
    path_->setSelection(static_cast<int>(start), static_cast<int>(file.completeBaseName().size()));
}

bool TextExportDialog::canAsk()
{
    return QGuiApplication::platformName() != QLatin1String("offscreen");
}

} // namespace rawpage::ui
