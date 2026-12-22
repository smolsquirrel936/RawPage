// ui/dialogs/ConformanceReportDialog -- implementation. Stage 8 T10, D8-18. The header says what it shows and why.

#include "ui/dialogs/ConformanceReportDialog.h"
#include "ui/dialogs/PlainRows.h"

#include "ui/shell/Catalog.h"

#include <QApplication>
#include <QClipboard>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QListWidget>
#include <QPointer>
#include <QPushButton>
#include <QTableWidget>
#include <QVBoxLayout>

namespace rawpage::ui {
namespace {

enum Column { Rule, Detail, Clause, Page, Object, kColumns };

QString targetKey(core::ConformanceTarget target)
{
    const std::string_view name = core::conformanceTargetName(target);
    // A namespace reference, `conformance.target.`: the key's last segment is the target's token.
    return QStringLiteral("conformance.target.") + QString::fromLatin1(name.data(), static_cast<qsizetype>(name.size()));
}

QString pageText(int page)
{
    return page < 0 ? catalog::translate(catalog::key::ConformanceDocument) : QString::number(page + 1);
}

QString objectText(long long object)
{
    return object < 0 ? catalog::translate(catalog::key::ConformanceFile) : QString::number(object);
}

} // namespace

ConformanceReportDialog::ConformanceReportDialog(core::ConformanceTarget target, Runner runner, QWidget* parent)
    : QDialog(parent), runner_(std::move(runner)), target_(target)
{
    setObjectName(QStringLiteral("conformanceReport"));
    setWindowTitle(catalog::translate(catalog::key::ConformanceTitle));
    setModal(false);
    auto* layout = new QVBoxLayout(this);

    auto* top = new QHBoxLayout;
    auto* label = new QLabel(catalog::translate(catalog::key::ConformanceTargetLabel), this);
    targets_ = new QComboBox(this);
    targets_->setObjectName(QStringLiteral("conformanceTargets"));
    for (const core::ConformanceTarget each : core::kConformanceTargets)
        targets_->addItem(catalog::translate(targetKey(each)), static_cast<int>(each));
    targets_->setCurrentIndex(static_cast<int>(target_));
    label->setBuddy(targets_);
    top->addWidget(label);
    top->addWidget(targets_, 1);
    layout->addLayout(top);

    state_ = new QLabel(this);
    state_->setObjectName(QStringLiteral("conformanceState"));
    state_->setWordWrap(true);
    layout->addWidget(state_);
    bound_ = new QLabel(catalog::translate(catalog::key::ConformancePdfxBound), this);
    bound_->setObjectName(QStringLiteral("conformancePdfxBound"));
    bound_->setWordWrap(true);
    layout->addWidget(bound_);

    table_ = new QTableWidget(0, kColumns, this);
    table_->setObjectName(QStringLiteral("conformanceViolations"));
    table_->setHorizontalHeaderLabels({catalog::translate(catalog::key::ConformanceColumnRule),
                                       catalog::translate(catalog::key::ConformanceColumnDetail),
                                       catalog::translate(catalog::key::ConformanceColumnClause),
                                       catalog::translate(catalog::key::ConformanceColumnPage),
                                       catalog::translate(catalog::key::ConformanceColumnObject)});
    table_->setSelectionBehavior(QAbstractItemView::SelectRows);
    table_->setSelectionMode(QAbstractItemView::SingleSelection);
    table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table_->verticalHeader()->hide();
    table_->horizontalHeader()->setSectionResizeMode(Rule, QHeaderView::Stretch);
    table_->setMinimumSize(640, 240);
    showPlainRows(*table_);   // no accent bar over each cell's first letter (Stage 8 guide I-43)
    layout->addWidget(table_, 3);

    auto* uncheckedLabel = new QLabel(catalog::translate(catalog::key::ConformanceNotChecked), this);
    uncheckedLabel->setWordWrap(true);
    layout->addWidget(uncheckedLabel);
    notChecked_ = new QListWidget(this);
    notChecked_->setObjectName(QStringLiteral("conformanceNotChecked"));
    notChecked_->setSelectionMode(QAbstractItemView::NoSelection);
    uncheckedLabel->setBuddy(notChecked_);
    layout->addWidget(notChecked_, 1);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
    again_ = buttons->addButton(catalog::translate(catalog::key::ConformanceAgain), QDialogButtonBox::ActionRole);
    copy_ = buttons->addButton(catalog::translate(catalog::key::ConformanceCopy), QDialogButtonBox::ActionRole);
    again_->setObjectName(QStringLiteral("conformanceAgain"));
    copy_->setObjectName(QStringLiteral("conformanceCopy"));
    layout->addWidget(buttons);

    connect(targets_, &QComboBox::currentIndexChanged, this, [this](int index) {
        if (index < 0) return;
        target_ = static_cast<core::ConformanceTarget>(targets_->itemData(index).toInt());
        if (runner_.chose) runner_.chose(target_);
        fill();
    });
    connect(table_, &QTableWidget::currentCellChanged, this, [this](int row, int, int, int) { rowChosen(row); });
    connect(again_, &QPushButton::clicked, this, [this] { (void)check(); });
    connect(copy_, &QPushButton::clicked, this, [this] {
        if (QClipboard* clipboard = QApplication::clipboard()) clipboard->setText(reportText());
        state_->setText(state_->text() + QLatin1Char(' ') + catalog::translate(catalog::key::ConformanceCopied));
    });
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);

    fill();
    (void)check();
}

ConformanceReportDialog::~ConformanceReportDialog()
{
    disconnect(targets_, nullptr, this, nullptr);
    disconnect(table_, nullptr, this, nullptr);
    disconnect(again_, nullptr, this, nullptr);
    disconnect(copy_, nullptr, this, nullptr);
}

QSize ConformanceReportDialog::sizeHint() const
{
    return QDialog::sizeHint().expandedTo(openingSize());
}

bool ConformanceReportDialog::check()
{
    if (checking_ || !runner_.check) return false;
    QPointer<ConformanceReportDialog> self(this);
    const core::Status started = runner_.check([self](core::Result<core::ConformanceReports> answer) {
        if (self) self->showReports(std::move(answer));
    });
    if (!started) {
        state_->setText(catalog::translate(catalog::key::ConformanceRefused)
                            .arg(catalog::translateError(QString(started.error().messageKey), started.error().context)));
        return false;
    }
    checking_ = true;
    again_->setEnabled(false);
    fill();
    return true;
}

void ConformanceReportDialog::showReports(core::Result<core::ConformanceReports> reports)
{
    checking_ = false;
    again_->setEnabled(true);
    if (reports) {
        reports_ = std::move(reports).value();
        refusal_.reset();
    } else {
        reports_.reset();
        refusal_ = reports.error();
    }
    fill();
}

void ConformanceReportDialog::setTarget(core::ConformanceTarget target)
{
    targets_->setCurrentIndex(static_cast<int>(target));
}

const core::ConformanceReport* ConformanceReportDialog::current() const
{
    return reports_ ? reports_->of(target_) : nullptr;
}

void ConformanceReportDialog::fill()
{
    const QString title = QString::fromLatin1(core::conformanceTargetTitle(target_).data(),
                                              static_cast<qsizetype>(core::conformanceTargetTitle(target_).size()));
    bound_->setVisible(!core::isPdfA(target_));
    table_->setRowCount(0);
    notChecked_->clear();
    rows_.clear();
    copy_->setEnabled(current() != nullptr);
    if (checking_) {
        state_->setText(catalog::translate(catalog::key::ConformanceChecking));
        return;
    }
    if (refusal_) {
        state_->setText(catalog::translate(catalog::key::ConformanceRefused)
                            .arg(catalog::translateError(QString(refusal_->messageKey), refusal_->context)));
        return;
    }
    const core::ConformanceReport* report = current();
    if (report == nullptr) {
        state_->clear();
        return;
    }
    QStringList said;
    long long total = static_cast<long long>(report->violations.size());
    for (const auto& [rule, more] : report->omitted) total += more;
    said << (report->conforms() ? catalog::translate(catalog::key::ConformanceClean).arg(title)
                                : catalog::translate(catalog::key::ConformanceViolations).arg(total).arg(title));
    said << (report->claimed ? catalog::translate(catalog::key::ConformanceClaimed).arg(title)
                             : catalog::translate(catalog::key::ConformanceNotClaimed).arg(title));
    if (report->repaired) said << catalog::translate(catalog::key::ConformanceRepaired);
    state_->setText(said.join(QLatin1Char(' ')));

    const auto addRow = [this](const QStringList& cells, int violation) {
        const int row = table_->rowCount();
        table_->insertRow(row);
        for (int c = 0; c < kColumns; ++c) table_->setItem(row, c, new QTableWidgetItem(cells.value(c)));
        rows_.push_back(violation);
    };
    for (std::size_t i = 0; i < report->violations.size(); ++i) {
        const core::ConformanceViolation& v = report->violations[i];
        addRow({catalog::translate(v.key), v.context, v.clause, pageText(v.page), objectText(v.object)}, static_cast<int>(i));
    }
    for (const auto& [rule, more] : report->omitted) {
        const QString key = QStringLiteral("conformance.rule.") + rule;
        addRow({catalog::translate(key), catalog::translate(catalog::key::ConformanceOmitted).arg(more), QString(), QString(), QString()}, -1);
    }
    table_->resizeColumnsToContents();
    for (const core::ConformanceUnchecked& u : report->notChecked)
        notChecked_->addItem(catalog::translate(u.key) + QStringLiteral(" -- ") + u.clause);
}

void ConformanceReportDialog::rowChosen(int row)
{
    const core::ConformanceReport* report = current();
    if (report == nullptr || row < 0 || row >= static_cast<int>(rows_.size())) return;
    const int index = rows_[static_cast<std::size_t>(row)];
    if (index < 0) return;
    const core::ConformanceViolation& v = report->violations[static_cast<std::size_t>(index)];
    if (v.page >= 0 && runner_.show) runner_.show(v.page, v.box);
}

void ConformanceReportDialog::chooseRow(int row)
{
    table_->setCurrentCell(row, 0);
}

QString ConformanceReportDialog::lineFor(const core::ConformanceViolation& violation)
{
    QString line = catalog::translate(violation.key);
    if (!violation.context.isEmpty()) line += QStringLiteral(": ") + violation.context;
    if (violation.page >= 0)
        line += QStringLiteral(" -- ") + catalog::translate(catalog::key::ConformanceColumnPage) + QLatin1Char(' ') + pageText(violation.page);
    return line;
}

QString ConformanceReportDialog::reportText() const
{
    const core::ConformanceReport* report = current();
    if (report == nullptr) return {};
    QStringList lines;
    lines << windowTitle() << state_->text();
    if (!core::isPdfA(target_)) lines << bound_->text();
    lines << QString();
    for (const core::ConformanceViolation& v : report->violations) {
        lines << QStringLiteral("%1\t%2\t%3\t%4\t%5").arg(catalog::translate(v.key), v.context, v.clause, pageText(v.page),
                                                           objectText(v.object));
    }
    for (const auto& [rule, more] : report->omitted)
        lines << catalog::translate(QStringLiteral("conformance.rule.") + rule) + QLatin1Char('\t')
                     + catalog::translate(catalog::key::ConformanceOmitted).arg(more);
    lines << QString() << catalog::translate(catalog::key::ConformanceNotChecked);
    for (const core::ConformanceUnchecked& u : report->notChecked) lines << catalog::translate(u.key) + QLatin1Char('\t') + u.clause;
    return lines.join(QLatin1Char('\n'));
}

} // namespace rawpage::ui
