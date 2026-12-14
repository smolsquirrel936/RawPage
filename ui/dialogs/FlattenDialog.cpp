#include "ui/dialogs/FlattenDialog.h"

#include "core/cmd/commands/FlattenCommands.h"
#include "core/doc/PageRanges.h"
#include "ui/shell/Catalog.h"

#include <QButtonGroup>
#include <QCheckBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QGuiApplication>
#include <QLabel>
#include <QLineEdit>
#include <QRadioButton>
#include <QVBoxLayout>

namespace rawpage::ui {

FlattenDialog::FlattenDialog(int currentPage, int pageCount, std::vector<core::AnnotationId> hiddenByLayer,
                             core::FlattenTargets targets, QWidget* parent)
    : QDialog(parent), currentPage_(currentPage), pageCount_(pageCount), hiddenByLayer_(std::move(hiddenByLayer))
{
    setObjectName(QStringLiteral("flattenDialog"));
    setWindowTitle(catalog::translate(catalog::key::FlattenTitle));
    auto* layout = new QVBoxLayout(this);

    auto* pages = new QGroupBox(catalog::translate(catalog::key::FlattenPages), this);
    auto* pagesLayout = new QVBoxLayout(pages);
    all_ = new QRadioButton(catalog::translate(catalog::key::FlattenAllPages), pages);
    current_ = new QRadioButton(catalog::translate(catalog::key::FlattenCurrentPage), pages);
    range_ = new QRadioButton(catalog::translate(catalog::key::FlattenRange), pages);
    rangeText_ = new QLineEdit(pages);
    rangeText_->setObjectName(QStringLiteral("flattenRange"));
    all_->setChecked(true);
    for (QWidget* w : std::initializer_list<QWidget*>{all_, current_, range_, rangeText_}) pagesLayout->addWidget(w);
    layout->addWidget(pages);

    auto* reading = new QGroupBox(catalog::translate(catalog::key::FlattenReading), this);
    auto* readingLayout = new QVBoxLayout(reading);
    screen_ = new QRadioButton(catalog::translate(catalog::key::FlattenOnScreen), reading);
    printed_ = new QRadioButton(catalog::translate(catalog::key::FlattenAsPrinted), reading);
    screen_->setChecked(true);
    readingLayout->addWidget(screen_);
    readingLayout->addWidget(printed_);
    layout->addWidget(reading);

    comments_ = new QCheckBox(catalog::translate(catalog::key::FlattenComments), this);
    fields_ = new QCheckBox(catalog::translate(catalog::key::FlattenFields), this);
    removeHidden_ = new QCheckBox(catalog::translate(catalog::key::FlattenRemoveHidden), this);
    comments_->setChecked(core::flattensComments(targets));
    fields_->setChecked(core::flattensFields(targets));
    layout->addWidget(comments_);
    layout->addWidget(fields_);
    layout->addWidget(removeHidden_);

    notice_ = new QLabel(this);
    notice_->setObjectName(QStringLiteral("flattenNotice"));
    notice_->setWordWrap(true);
    notice_->setVisible(false);
    layout->addWidget(notice_);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    connect(buttons, &QDialogButtonBox::accepted, this, [this] { tryAccept(); });
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    layout->addWidget(buttons);
}

FlattenDialog::~FlattenDialog() = default;

core::Result<core::FlattenOptions> FlattenDialog::options() const
{
    core::FlattenOptions out;
    if (current_->isChecked()) {
        out.pages = {currentPage_};
    } else if (range_->isChecked()) {
        core::Result<std::vector<int>> parsed = core::parsePageRanges(rangeText_->text(), pageCount_);
        if (!parsed) return parsed.error();
        out.pages = std::move(parsed).value();
    }
    out.reading = printed_->isChecked() ? core::FlattenReading::Print : core::FlattenReading::Screen;
    out.comments = comments_->isChecked();
    out.fields = fields_->isChecked();
    out.removeHidden = removeHidden_->isChecked();
    out.hiddenByLayer = hiddenByLayer_;
    if (!out.comments && !out.fields)
        return core::Error{core::ErrorCode::InvalidArgument, QLatin1String("error.flatten.nothingAsked"), QString()};
    return out;
}

bool FlattenDialog::tryAccept()
{
    core::Result<core::FlattenOptions> chosen = options();
    if (!chosen) {
        notice_->setText(catalog::translateError(QString(chosen.error().messageKey), chosen.error().context));
        notice_->setVisible(true);
        return false;
    }
    command_ = std::make_unique<core::FlattenContentCommand>(std::move(chosen).value());
    accept();
    return true;
}

std::unique_ptr<core::Command> FlattenDialog::takeCommand()
{
    return std::move(command_);
}

std::optional<core::FlattenTargets> FlattenDialog::targets() const
{
    return core::flattenTargetsOf(comments_->isChecked(), fields_->isChecked());
}

bool FlattenDialog::canAsk()
{
    return QGuiApplication::platformName() != QLatin1String("offscreen");
}

} // namespace rawpage::ui
