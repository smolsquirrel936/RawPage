#include "ui/dialogs/OptimizerDialog.h"

#include "core/doc/SpaceAudit.h"
#include "ui/dialogs/ProfilePicker.h"
#include "ui/shell/Catalog.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QGridLayout>
#include <QGroupBox>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLocale>
#include <QPointer>
#include <QProgressBar>
#include <QPushButton>
#include <QScrollArea>
#include <QSpinBox>
#include <QTableWidget>
#include <QVBoxLayout>

namespace rawpage::ui {
namespace {

QString nameText(std::string_view name)
{
    return QString::fromLatin1(name.data(), static_cast<qsizetype>(name.size()));
}

QString sizeText(qint64 bytes)
{
    return QLocale().formattedDataSize(bytes, 1, QLocale::DataSizeTraditionalFormat);
}

constexpr int kColour = 0;
constexpr int kGrey = 1;
constexpr int kMonochrome = 2;
constexpr int kTotalRow = core::kSpaceCategories;

} // namespace

OptimizerDialog::OptimizerDialog(core::ProfileStore* profiles, const QString& profileSetting, core::PdfVersionTarget version,
                                 bool linearize, Runner runner, QWidget* parent)
    : QDialog(parent), profiles_(profiles), runner_(std::move(runner))
{
    setObjectName(QStringLiteral("optimizerDialog"));
    setWindowTitle(catalog::translate(catalog::key::OptimizeTitle));
    setModal(true);
    auto* columns = new QHBoxLayout(this);

    // ---- The options, scrolled: they outgrow a laptop's height ----
    auto* scroll = new QScrollArea(this);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    auto* page = new QWidget(scroll);
    auto* layout = new QVBoxLayout(page);
    scroll->setWidget(page);
    columns->addWidget(scroll, 3);

    auto* startRow = new QFormLayout();
    startFrom_ = new QComboBox(page);
    startFrom_->setObjectName(QStringLiteral("optimizeStartFrom"));
    for (const core::BuiltInProfile builtIn : core::kBuiltInProfiles)
        startFrom_->addItem(catalog::translate(QStringLiteral("optimize.profile.") + nameText(core::builtInProfileName(builtIn))),
                            static_cast<int>(builtIn));
    startRow->addRow(catalog::translate(catalog::key::OptimizeStartFrom), startFrom_);
    layout->addLayout(startRow);
    picker_ = new ProfilePicker(
        profiles, core::ProfileKind::Optimize,
        [this]() -> core::Result<QJsonObject> {
            core::Result<core::OptimizeProfile> current = profile();
            if (!current) return current.error();
            return core::profileToJson(current.value());
        },
        [this](const QString& name) { loadProfile(name); }, page);
    layout->addWidget(picker_);

    // ---- Images (D8-14) ----
    auto* imageBox = new QGroupBox(catalog::translate(catalog::key::OptimizeImagesGroup), page);
    auto* imageLayout = new QVBoxLayout(imageBox);
    images_ = new QCheckBox(catalog::translate(catalog::key::OptimizeImages), imageBox);
    images_->setObjectName(QStringLiteral("optimizeImages"));
    imageLayout->addWidget(images_);
    auto* grid = new QGridLayout();
    const QLatin1String classKeys[] = {catalog::key::OptimizeClassColour, catalog::key::OptimizeClassGrey, catalog::key::OptimizeClassMonochrome};
    for (int c = 0; c < 3; ++c) {
        ClassRow& row = classes_[static_cast<std::size_t>(c)];
        grid->addWidget(new QLabel(catalog::translate(classKeys[c]), imageBox), c * 2, 0, 1, 4);
        row.downsample = new QCheckBox(catalog::translate(catalog::key::OptimizeDownsample), imageBox);
        row.target = new QSpinBox(imageBox);
        row.threshold = new QSpinBox(imageBox);
        for (QSpinBox* spin : {row.target, row.threshold}) {
            spin->setRange(static_cast<int>(core::kMinProfilePpi), static_cast<int>(core::kMaxProfilePpi));
            spin->setSuffix(catalog::translate(catalog::key::OptimizePpiSuffix));
        }
        row.threshold->setRange(static_cast<int>(core::kMinProfilePpi), static_cast<int>(4 * core::kMaxProfilePpi));
        row.target->setObjectName(QStringLiteral("optimizeTarget%1").arg(c));
        row.threshold->setObjectName(QStringLiteral("optimizeThreshold%1").arg(c));
        auto* line = new QHBoxLayout();
        line->addWidget(row.downsample);
        line->addWidget(row.target);
        line->addWidget(new QLabel(catalog::translate(catalog::key::OptimizeAbove), imageBox));
        line->addWidget(row.threshold);
        line->addStretch(1);
        if (c != kMonochrome) {
            row.codec = new QComboBox(imageBox);
            row.codec->addItem(catalog::translate(catalog::key::OptimizeCodecLossless));
            row.codec->addItem(catalog::translate(catalog::key::OptimizeCodecJpeg));
            row.quality = new QSpinBox(imageBox);
            row.quality->setRange(1, 100);
            row.quality->setObjectName(QStringLiteral("optimizeQuality%1").arg(c));
            line->addWidget(row.codec);
            line->addWidget(new QLabel(catalog::translate(catalog::key::OptimizeQuality), imageBox));
            line->addWidget(row.quality);
        } else {
            line->addWidget(new QLabel(catalog::translate(catalog::key::OptimizeGroup4), imageBox));
        }
        grid->addLayout(line, c * 2 + 1, 0, 1, 4);
    }
    imageLayout->addLayout(grid);
    layout->addWidget(imageBox);

    // ---- Fonts (D8-15) ----
    auto* fontBox = new QGroupBox(catalog::translate(catalog::key::OptimizeFontsGroup), page);
    auto* fontLayout = new QVBoxLayout(fontBox);
    subset_ = new QCheckBox(catalog::translate(catalog::key::OptimizeSubset), fontBox);
    unembed_ = new QCheckBox(catalog::translate(catalog::key::OptimizeUnembed), fontBox);
    fontLayout->addWidget(subset_);
    fontLayout->addWidget(unembed_);
    layout->addWidget(fontBox);

    // ---- Discards (D8-16), and the sentence that they are not sanitizing ----
    auto* discardBox = new QGroupBox(catalog::translate(catalog::key::OptimizeDiscardGroup), page);
    auto* discardLayout = new QGridLayout(discardBox);
    for (std::size_t i = 0; i < std::size(core::kDiscards); ++i) {
        auto* box = new QCheckBox(catalog::translate(QStringLiteral("optimize.discard.") + nameText(core::discardName(core::kDiscards[i]))),
                                  discardBox);
        box->setObjectName(QStringLiteral("optimizeDiscard.") + nameText(core::discardName(core::kDiscards[i])));
        discards_[i] = box;
        discardLayout->addWidget(box, static_cast<int>(i / 2), static_cast<int>(i % 2));
    }
    notSanitizing_ = new QLabel(catalog::translate(catalog::key::OptimizeNotSanitizing), discardBox);
    notSanitizing_->setObjectName(QStringLiteral("optimizeNotSanitizing"));
    notSanitizing_->setWordWrap(true);
    discardLayout->addWidget(notSanitizing_, 6, 0, 1, 2);
    layout->addWidget(discardBox);

    // ---- Clean-up and output (D8-4, D8-5, D8-16) ----
    auto* cleanBox = new QGroupBox(catalog::translate(catalog::key::OptimizeCleanUpGroup), page);
    auto* cleanLayout = new QVBoxLayout(cleanBox);
    flate_ = new QCheckBox(catalog::translate(catalog::key::OptimizeFlateWasteful), cleanBox);
    balance_ = new QCheckBox(catalog::translate(catalog::key::OptimizeBalance), cleanBox);
    objectStreams_ = new QCheckBox(catalog::translate(catalog::key::OptimizeObjectStreams), cleanBox);
    renumber_ = new QCheckBox(catalog::translate(catalog::key::OptimizeRenumber), cleanBox);
    for (QCheckBox* box : {flate_, balance_, objectStreams_, renumber_}) cleanLayout->addWidget(box);
    layout->addWidget(cleanBox);

    auto* outputBox = new QGroupBox(catalog::translate(catalog::key::OptimizeOutputGroup), page);
    auto* outputLayout = new QFormLayout(outputBox);
    version_ = new QComboBox(outputBox);
    version_->setObjectName(QStringLiteral("optimizeVersion"));
    for (const core::PdfVersionTarget target : core::kPdfVersionTargets) {
        const int number = core::pdfVersionNumber(target);
        version_->addItem(catalog::translate(QStringLiteral("prefs.choice.pdfVersion.")
                                             + (number == 0 ? QStringLiteral("document") : QStringLiteral("v%1").arg(number))),
                          number);
    }
    version_->setCurrentIndex(version_->findData(core::pdfVersionNumber(version)));
    outputLayout->addRow(catalog::translate(catalog::key::OptimizeVersion), version_);
    linearize_ = new QCheckBox(catalog::translate(catalog::key::OptimizeLinearize), outputBox);
    linearize_->setChecked(linearize);
    outputLayout->addRow(linearize_);
    layout->addWidget(outputBox);
    layout->addStretch(1);

    // ---- Where the bytes are, now and in the estimate (D8-13, D8-17) ----
    auto* right = new QVBoxLayout();
    columns->addLayout(right, 2);
    table_ = new QTableWidget(kTotalRow + 1, 3, this);
    table_->setObjectName(QStringLiteral("optimizeAudit"));
    table_->setHorizontalHeaderLabels({catalog::translate(catalog::key::OptimizeAuditCategory),
                                       catalog::translate(catalog::key::OptimizeAuditNow),
                                       catalog::translate(catalog::key::OptimizeAuditEstimate)});
    table_->verticalHeader()->setVisible(false);
    table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table_->setSelectionMode(QAbstractItemView::NoSelection);
    for (int row = 0; row <= kTotalRow; ++row) {
        const QString label = row == kTotalRow
                                  ? catalog::translate(catalog::key::OptimizeAuditTotal)
                                  : catalog::translate(QStringLiteral("optimize.category.")
                                                       + nameText(core::spaceCategoryName(static_cast<core::SpaceCategory>(row))));
        table_->setItem(row, 0, new QTableWidgetItem(label));
        for (int column = 1; column < 3; ++column) {
            auto* item = new QTableWidgetItem();
            item->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
            table_->setItem(row, column, item);
        }
    }
    table_->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    right->addWidget(table_, 1);
    state_ = new QLabel(this);
    state_->setObjectName(QStringLiteral("optimizeState"));
    state_->setWordWrap(true);
    right->addWidget(state_);
    progress_ = new QProgressBar(this);
    progress_->setVisible(false);
    right->addWidget(progress_);
    auto* runRow = new QHBoxLayout();
    estimateButton_ = new QPushButton(catalog::translate(catalog::key::OptimizeEstimate), this);
    estimateButton_->setObjectName(QStringLiteral("optimizeEstimate"));
    stopButton_ = new QPushButton(catalog::translate(catalog::key::OptimizeStop), this);
    stopButton_->setObjectName(QStringLiteral("optimizeStop"));
    runRow->addWidget(estimateButton_);
    runRow->addWidget(stopButton_);
    runRow->addStretch(1);
    right->addLayout(runRow);
    notice_ = new QLabel(this);
    notice_->setObjectName(QStringLiteral("optimizeNotice"));
    notice_->setWordWrap(true);
    notice_->setVisible(false);
    right->addWidget(notice_);
    buttons_ = new QDialogButtonBox(QDialogButtonBox::Cancel, this);
    saveButton_ = buttons_->addButton(catalog::translate(catalog::key::OptimizeSave), QDialogButtonBox::AcceptRole);
    saveButton_->setObjectName(QStringLiteral("optimizeSave"));
    right->addWidget(buttons_);

    // ---- The fields as the setting names them ----
    const core::ResolvedProfile resolved = core::resolveProfile(profileSetting, profiles);
    fill(resolved.profile);
    if (const auto builtIn = core::builtInFromSetting(profileSetting)) {
        startFrom_->setCurrentIndex(startFrom_->findData(static_cast<int>(*builtIn)));
    } else {
        startFrom_->setCurrentIndex(startFrom_->findData(static_cast<int>(core::BuiltInProfile::Standard)));
        if (!resolved.fellBack) picker_->reload(profileSetting);
    }

    // ---- Every field marks an estimate stale ----
    connect(startFrom_, &QComboBox::activated, this, [this](int index) {
        loadBuiltIn(static_cast<core::BuiltInProfile>(startFrom_->itemData(index).toInt()));
    });
    for (QCheckBox* box : findChildren<QCheckBox*>()) connect(box, &QCheckBox::toggled, this, [this] { fieldChanged(); });
    for (QSpinBox* spin : findChildren<QSpinBox*>()) connect(spin, &QSpinBox::valueChanged, this, [this] { fieldChanged(); });
    for (QComboBox* box : findChildren<QComboBox*>()) {
        if (box == startFrom_ || box == picker_->box()) continue;
        connect(box, &QComboBox::currentIndexChanged, this, [this] { fieldChanged(); });
    }
    connect(estimateButton_, &QPushButton::clicked, this, [this] { estimate(); });
    connect(stopButton_, &QPushButton::clicked, this, [this] {
        if (running_ && runner_.cancel) runner_.cancel();
    });
    connect(buttons_, &QDialogButtonBox::accepted, this, [this] { tryAccept(); });
    connect(buttons_, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(this, &QDialog::rejected, this, [this] {
        if (running_ && runner_.cancel) runner_.cancel();
    });

    state_->setText(catalog::translate(catalog::key::OptimizeNotEstimated));
    refreshButtons();
    startAudit();
}

OptimizerDialog::~OptimizerDialog()
{
    // Convention 10: the children emit while `~QWidget` hides them, into lambdas reading this object's members.
    for (QObject* child : findChildren<QObject*>()) disconnect(child, nullptr, this, nullptr);
    if (running_ && runner_.cancel) runner_.cancel();
}

QCheckBox* OptimizerDialog::discardBox(core::Discard flag) const
{
    for (std::size_t i = 0; i < std::size(core::kDiscards); ++i) {
        if (core::kDiscards[i] == flag) return discards_[i];
    }
    return nullptr;
}

QSpinBox* OptimizerDialog::jpegQuality(int imageClass) const
{
    return imageClass >= 0 && imageClass < kMonochrome ? classes_[static_cast<std::size_t>(imageClass)].quality : nullptr;
}

QSpinBox* OptimizerDialog::targetPpi(int imageClass) const
{
    return imageClass >= 0 && imageClass <= kMonochrome ? classes_[static_cast<std::size_t>(imageClass)].target : nullptr;
}

void OptimizerDialog::fill(const core::OptimizeProfile& profile)
{
    filling_ = true;
    const core::OptimizeOptions& o = profile.optimize;
    images_->setChecked(o.images.enabled);
    const core::ImageClassOptions* sources[] = {&o.images.colour, &o.images.grey, &o.images.monochrome};
    for (int c = 0; c < 3; ++c) {
        const ClassRow& row = classes_[static_cast<std::size_t>(c)];
        const core::ImageClassOptions& options = *sources[c];
        const bool down = options.targetPpi > 0.0;
        // A class that does not resample shows what it would offer if ticked: its profile's, else 150 above 225.
        const double fallbackTarget = c == kMonochrome ? 300.0 : 150.0;
        row.downsample->setChecked(down);
        row.target->setValue(static_cast<int>(down ? options.targetPpi : fallbackTarget));
        row.threshold->setValue(static_cast<int>(down ? options.thresholdPpi : fallbackTarget * 1.5));
        if (row.codec) {
            row.codec->setCurrentIndex(options.jpegQuality > 0 ? 1 : 0);
            row.quality->setValue(options.jpegQuality > 0 ? options.jpegQuality : 80);
        }
    }
    subset_->setChecked(o.fonts.subset);
    unembed_->setChecked(o.fonts.unembedStandard);
    for (std::size_t i = 0; i < std::size(core::kDiscards); ++i) discards_[i]->setChecked((o.discard & core::kDiscards[i]) != 0u);
    flate_->setChecked(o.flateWasteful);
    balance_->setChecked(o.balancePageTree);
    objectStreams_->setChecked(profile.objectStreams);
    renumber_->setChecked(profile.renumber);
    filling_ = false;
    fieldChanged();
}

void OptimizerDialog::loadBuiltIn(core::BuiltInProfile builtIn)
{
    startFrom_->setCurrentIndex(startFrom_->findData(static_cast<int>(builtIn)));
    picker_->reload(QString());
    fill(core::builtInProfile(builtIn));
}

bool OptimizerDialog::loadProfile(const QString& name)
{
    notice_->setVisible(false);
    if (name.isEmpty() || profiles_ == nullptr) return false;
    core::Result<QJsonObject> json = profiles_->profile(core::ProfileKind::Optimize, name);
    if (!json) {
        say(json.error());
        return false;
    }
    // A profile this version cannot read whole is refused here, by the field, and the fields stay as they were.
    core::Result<core::OptimizeProfile> read = core::profileFromJson(json.value());
    if (!read) {
        say(read.error());
        return false;
    }
    fill(read.value());
    return true;
}

core::Result<core::OptimizeProfile> OptimizerDialog::profile() const
{
    core::OptimizeProfile out;
    core::OptimizeOptions& o = out.optimize;
    o.images.enabled = images_->isChecked();
    core::ImageClassOptions* into[] = {&o.images.colour, &o.images.grey, &o.images.monochrome};
    const char* names[] = {"colour", "grey", "monochrome"};
    for (int c = 0; c < 3; ++c) {
        const ClassRow& row = classes_[static_cast<std::size_t>(c)];
        core::ImageClassOptions& options = *into[c];
        if (row.downsample->isChecked()) {
            options.targetPpi = row.target->value();
            options.thresholdPpi = row.threshold->value();
            if (options.thresholdPpi < options.targetPpi)
                return core::Error{core::ErrorCode::InvalidArgument, QLatin1String("error.optimize.badProfile"),
                                   QStringLiteral("images.%1.thresholdPpi").arg(QLatin1String(names[c]))};
        }
        if (row.codec && row.codec->currentIndex() == 1) options.jpegQuality = row.quality->value();
    }
    o.fonts.subset = subset_->isChecked();
    o.fonts.unembedStandard = unembed_->isChecked();
    for (std::size_t i = 0; i < std::size(core::kDiscards); ++i) {
        if (discards_[i]->isChecked()) o.discard |= core::kDiscards[i];
    }
    o.flateWasteful = flate_->isChecked();
    o.balancePageTree = balance_->isChecked();
    out.objectStreams = objectStreams_->isChecked();
    out.renumber = renumber_->isChecked();
    return out;
}

core::Result<core::RewriteOptions> OptimizerDialog::options() const
{
    core::Result<core::OptimizeProfile> chosen = profile();
    if (!chosen) return chosen.error();
    core::PdfVersionTarget target = core::PdfVersionTarget::Document;
    for (const core::PdfVersionTarget t : core::kPdfVersionTargets) {
        if (core::pdfVersionNumber(t) == version_->currentData().toInt()) target = t;
    }
    return core::copyOptions(chosen.value(), target, linearize_->isChecked());
}

void OptimizerDialog::fieldChanged()
{
    if (filling_) return;
    for (const ClassRow& row : classes_) {
        const bool on = images_->isChecked();
        row.downsample->setEnabled(on);
        row.target->setEnabled(on && row.downsample->isChecked());
        row.threshold->setEnabled(on && row.downsample->isChecked());
        if (row.codec) {
            row.codec->setEnabled(on);
            row.quality->setEnabled(on && row.codec->currentIndex() == 1);
        }
    }
    notice_->setVisible(false);
    if (estimate_) {
        const core::Result<core::RewriteOptions> now = options();
        stale_ = !now || !(now.value() == estimate_->options);
        showEstimate();
    }
}

void OptimizerDialog::refreshButtons()
{
    estimateButton_->setEnabled(!running_ && static_cast<bool>(runner_.estimate));
    stopButton_->setEnabled(running_);
    saveButton_->setEnabled(!running_);
    progress_->setVisible(running_);
}

void OptimizerDialog::say(const core::Error& error)
{
    notice_->setText(catalog::translateError(QString(error.messageKey), error.context));
    notice_->setVisible(true);
}

void OptimizerDialog::startAudit()
{
    if (!runner_.audit) return;
    QPointer<OptimizerDialog> self(this);
    const core::Status started = runner_.audit([self](core::Result<core::RewriteSource::Audits> audits) {
        if (!self) return;
        self->running_ = false;
        if (audits) self->showAudit(audits.value());
        else self->say(audits.error());
        self->state_->setText(catalog::translate(catalog::key::OptimizeNotEstimated));
        self->refreshButtons();
    });
    if (!started) {
        say(started.error());
        return;
    }
    running_ = true;
    progress_->setRange(0, 0);
    state_->setText(catalog::translate(catalog::key::OptimizeReading));
    refreshButtons();
}

void OptimizerDialog::showAudit(const core::RewriteSource::Audits& audits)
{
    audits_ = audits;
    for (int row = 0; row < core::kSpaceCategories; ++row)
        table_->item(row, 1)->setText(sizeText(audits.asSaved.bytes[static_cast<std::size_t>(row)]));
    table_->item(kTotalRow, 1)->setText(sizeText(audits.asSaved.size));
}

void OptimizerDialog::showEstimate()
{
    if (!estimate_) return;
    const core::SpaceAudit& audit = estimate_->copy->audit;
    const QColor shade = palette().color(stale_ ? QPalette::Disabled : QPalette::Active, QPalette::Text);
    for (int row = 0; row <= kTotalRow; ++row) {
        QTableWidgetItem* item = table_->item(row, 2);
        item->setText(sizeText(row == kTotalRow ? audit.size : audit.bytes[static_cast<std::size_t>(row)]));
        item->setForeground(shade);
    }
    if (stale_) {
        state_->setText(catalog::translate(catalog::key::OptimizeStale));
        return;
    }
    const qint64 now = audits_ ? audits_->asSaved.size : 0;
    QString text = catalog::translate(catalog::key::OptimizeEstimated).arg(sizeText(estimate_->copy->report.bytes));
    if (now > 0) text += QLatin1Char(' ') + catalog::translate(catalog::key::OptimizeEstimatedShare)
                                                .arg(QLocale().toString(100.0 * static_cast<double>(estimate_->copy->report.bytes)
                                                                            / static_cast<double>(now), 'f', 1));
    state_->setText(text);
}

bool OptimizerDialog::estimate()
{
    if (running_ || !runner_.estimate) return false;
    core::Result<core::RewriteOptions> chosen = options();
    if (!chosen) {
        say(chosen.error());
        return false;
    }
    QPointer<OptimizerDialog> self(this);
    const core::Status started = runner_.estimate(
        chosen.value(),
        [self](int done, int total) {
            if (!self) return;
            self->progress_->setRange(0, total);
            self->progress_->setValue(done);
        },
        [self](core::Result<core::CopyEstimate> made) {
            if (!self) return;
            self->running_ = false;
            self->refreshButtons();
            if (!made) {
                self->say(made.error());
                self->state_->setText(self->estimate_ ? self->state_->text() : catalog::translate(catalog::key::OptimizeNotEstimated));
                return;
            }
            self->estimate_ = std::move(made).value();
            const core::Result<core::RewriteOptions> now = self->options();
            self->stale_ = !now || !(now.value() == self->estimate_->options);
            self->showEstimate();
        });
    if (!started) {
        say(started.error());
        return false;
    }
    running_ = true;
    notice_->setVisible(false);
    progress_->setRange(0, 0);   // busy until the pipeline's first step says how many it has
    state_->setText(catalog::translate(catalog::key::OptimizeEstimating));
    refreshButtons();
    return true;
}

bool OptimizerDialog::tryAccept()
{
    if (running_) return false;
    core::Result<core::RewriteOptions> chosen = options();
    if (!chosen) {
        say(chosen.error());
        return false;
    }
    choice_ = Choice{};
    choice_.options = chosen.value();
    if (estimate_ && !stale_ && estimate_->options == choice_.options) choice_.estimate = estimate_;
    // WHAT THE SETTING BECOMES: the person's profile shown, else the built-in the fields still equal; else unchanged.
    const core::Result<core::OptimizeProfile> fields = profile();
    if (!picker_->selected().isEmpty()) {
        choice_.profileSetting = picker_->selected();
    } else {
        for (const core::BuiltInProfile builtIn : core::kBuiltInProfiles) {
            if (fields && fields.value() == core::builtInProfile(builtIn)) choice_.profileSetting = core::builtInProfileSetting(builtIn);
        }
    }
    accept();
    return true;
}

bool OptimizerDialog::canAsk()
{
    return QGuiApplication::platformName() != QLatin1String("offscreen");
}

} // namespace rawpage::ui
