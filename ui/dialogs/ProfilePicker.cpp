// ui/dialogs/ProfilePicker -- see the header.

#include "ui/dialogs/ProfilePicker.h"

#include "ui/shell/Catalog.h"

#include <QComboBox>
#include <QDialogButtonBox>
#include <QGridLayout>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPushButton>
#include <QSignalBlocker>
#include <QVBoxLayout>

#include <initializer_list>
#include <utility>

namespace rawpage::ui {
namespace {

ProfilePicker::Drive& installedDrive()
{
    static ProfilePicker::Drive drive;
    return drive;
}

ProfileManagerDialog::Confirm& installedConfirm()
{
    static ProfileManagerDialog::Confirm confirm;
    return confirm;
}

bool aPersonCanAnswer()
{
    return QGuiApplication::platformName() != QLatin1String("offscreen");
}

} // namespace

// ==========================================================================================
// The picker
// ==========================================================================================

ProfilePicker::ProfilePicker(core::ProfileStore* store, core::ProfileKind kind, Current current, Load load, QWidget* parent)
    : QWidget(parent), store_(store), kind_(kind), current_(std::move(current)), load_(std::move(load))
{
    setObjectName(QStringLiteral("profilePicker"));
    auto* row = new QHBoxLayout(this);
    row->setContentsMargins(0, 0, 0, 0);
    row->addWidget(new QLabel(catalog::translate(catalog::key::DecorateProfile), this));
    box_ = new QComboBox(this);
    box_->setObjectName(QStringLiteral("profileBox"));
    row->addWidget(box_, 1);
    manage_ = new QPushButton(catalog::translate(catalog::key::DecorateProfileManage), this);
    manage_->setObjectName(QStringLiteral("manageProfilesButton"));
    row->addWidget(manage_);
    box_->setEnabled(store_ != nullptr);
    manage_->setEnabled(store_ != nullptr);

    connect(box_, &QComboBox::activated, this, [this](int index) {
        const QString name = box_->itemData(index).toString();
        if (!name.isEmpty() && load_) load_(name);
    });
    connect(manage_, &QPushButton::clicked, this, [this] { manage(); });
}

ProfilePicker::~ProfilePicker()
{
    // Convention 10: the children emit while `~QWidget` hides them, into lambdas reading this object's members.
    disconnect(box_, nullptr, this, nullptr);
    disconnect(manage_, nullptr, this, nullptr);
}

QString ProfilePicker::selected() const
{
    return box_->currentData().toString();
}

void ProfilePicker::reload(const QString& select)
{
    box_->clear();
    box_->addItem(catalog::translate(catalog::key::DecorateProfileNone), QString());
    if (store_ == nullptr) return;
    for (const QString& name : store_->profileNames(kind_)) box_->addItem(name, name);
    const int at = box_->findData(select);
    box_->setCurrentIndex(at < 0 ? 0 : at);
}

void ProfilePicker::manage()
{
    if (store_ == nullptr) return;
    ProfileManagerDialog manager(*store_, kind_, current_, selected(), window());
    if (installedDrive()) installedDrive()(manager);
    else if (aPersonCanAnswer()) manager.exec();
    else return;   // nobody to show it to: nothing changes
    reload(manager.shown());
}

void ProfilePicker::setManagerForTesting(Drive drive)
{
    installedDrive() = std::move(drive);
}

// ==========================================================================================
// The manager
// ==========================================================================================

ProfileManagerDialog::ProfileManagerDialog(core::ProfileStore& store, core::ProfileKind kind, ProfilePicker::Current current,
                                           const QString& selected, QWidget* parent)
    : QDialog(parent), store_(store), kind_(kind), current_(std::move(current)), shown_(selected)
{
    setObjectName(QStringLiteral("profileManagerDialog"));
    setWindowTitle(catalog::translate(catalog::key::DecorateProfileManageTitle));
    setModal(true);
    auto* column = new QVBoxLayout(this);
    column->setContentsMargins(16, 16, 16, 16);
    column->setSpacing(10);

    column->addWidget(new QLabel(catalog::translate(catalog::key::DecorateProfileSaved), this));
    auto* listRow = new QHBoxLayout();
    list_ = new QListWidget(this);
    list_->setObjectName(QStringLiteral("profileList"));
    list_->setSelectionMode(QAbstractItemView::SingleSelection);
    listRow->addWidget(list_, 1);
    auto* buttons = new QVBoxLayout();
    save_ = new QPushButton(catalog::translate(catalog::key::DecorateProfileSave), this);
    save_->setObjectName(QStringLiteral("saveProfileButton"));
    rename_ = new QPushButton(catalog::translate(catalog::key::DecorateProfileRename), this);
    rename_->setObjectName(QStringLiteral("renameProfileButton"));
    delete_ = new QPushButton(catalog::translate(catalog::key::DecorateProfileDelete), this);
    delete_->setObjectName(QStringLiteral("deleteProfileButton"));
    for (QPushButton* b : {save_, rename_, delete_}) {
        b->setAutoDefault(false);   // Enter in the name field must not press one the person did not mean
        buttons->addWidget(b);
    }
    buttons->addStretch(1);
    listRow->addLayout(buttons);
    column->addLayout(listRow, 1);

    auto* nameRow = new QHBoxLayout();
    nameRow->addWidget(new QLabel(catalog::translate(catalog::key::DecorateProfileName), this));
    name_ = new QLineEdit(this);
    name_->setObjectName(QStringLiteral("profileNameField"));
    name_->setMaxLength(core::ProfileStore::kMaxNameLength);
    nameRow->addWidget(name_, 1);
    column->addLayout(nameRow);

    refusal_ = new QLabel(this);
    refusal_->setObjectName(QStringLiteral("refusal"));
    refusal_->setWordWrap(true);
    refusal_->hide();
    column->addWidget(refusal_);

    auto* close = new QDialogButtonBox(QDialogButtonBox::Close, this);
    column->addWidget(close);
    connect(close, &QDialogButtonBox::rejected, this, &QDialog::reject);

    // Choosing a profile in the list puts its name in the field -- what *Rename* edits, and *Save* replaces if kept.
    connect(list_, &QListWidget::currentRowChanged, this, [this](int) {
        const QString chosen = chosenInList();
        if (!chosen.isEmpty()) name_->setText(chosen);
        refreshButtons();
    });
    connect(name_, &QLineEdit::textChanged, this, [this] { refreshButtons(); });
    connect(save_, &QPushButton::clicked, this, [this] { saveCurrent(); });
    connect(rename_, &QPushButton::clicked, this, [this] { renameChosen(); });
    connect(delete_, &QPushButton::clicked, this, [this] { deleteChosen(); });

    reloadList(selected);
    if (selected.isEmpty()) name_->clear();
    refreshButtons();
    resize(sizeHint().expandedTo(QSize(420, 300)));
}

ProfileManagerDialog::~ProfileManagerDialog()
{
    for (QObject* child : std::initializer_list<QObject*>{list_, name_, save_, rename_, delete_}) disconnect(child, nullptr, this, nullptr);
}

QString ProfileManagerDialog::refusal() const
{
    return refusal_->isHidden() ? QString() : refusal_->text();
}

QString ProfileManagerDialog::chosenInList() const
{
    const QListWidgetItem* item = list_->currentItem();
    return item != nullptr && item->isSelected() ? item->text() : QString();
}

void ProfileManagerDialog::reloadList(const QString& select)
{
    const QSignalBlocker quiet(list_);
    list_->clear();
    list_->addItems(store_.profileNames(kind_));
    const QList<QListWidgetItem*> found = list_->findItems(select, Qt::MatchExactly);
    if (!select.isEmpty() && !found.isEmpty()) {
        list_->setCurrentItem(found.front());
        name_->setText(select);
    } else {
        list_->setCurrentRow(-1);
        list_->clearSelection();
    }
    refreshButtons();
}

void ProfileManagerDialog::refreshButtons()
{
    const QString chosen = chosenInList();
    const QString typed = name_->text().trimmed();
    save_->setEnabled(!typed.isEmpty());
    rename_->setEnabled(!chosen.isEmpty() && !typed.isEmpty() && typed != chosen);
    delete_->setEnabled(!chosen.isEmpty());
}

void ProfileManagerDialog::refuse(const core::Error& error)
{
    refusal_->setText(catalog::translateError(QString(error.messageKey), error.context));
    refusal_->show();
}

bool ProfileManagerDialog::confirm(const QString& question)
{
    if (installedConfirm()) return installedConfirm()(question);
    if (!aPersonCanAnswer()) return false;   // nobody to ask: nothing replaced, nothing deleted
    return QMessageBox::question(this, windowTitle(), question, QMessageBox::Yes | QMessageBox::No, QMessageBox::No)
           == QMessageBox::Yes;
}

void ProfileManagerDialog::saveCurrent()
{
    refusal_->hide();
    const QString name = name_->text().trimmed();
    const core::Result<QJsonObject> spec = current_ ? current_() : core::Result<QJsonObject>(QJsonObject{});
    if (!spec) return refuse(spec.error());
    if (store_.profileNames(kind_).contains(name)
        && !confirm(catalog::translate(catalog::key::DecorateProfileReplaceQuestion).arg(name)))
        return;
    if (const core::Status saved = store_.saveProfile(kind_, name, spec.value()); !saved) return refuse(saved.error());
    shown_ = name;   // the fields ARE this profile now
    reloadList(name);
}

void ProfileManagerDialog::renameChosen()
{
    refusal_->hide();
    const QString from = chosenInList();
    const QString to = name_->text().trimmed();
    if (from.isEmpty()) return;
    if (const core::Status renamed = store_.renameProfile(kind_, from, to); !renamed) return refuse(renamed.error());
    if (shown_ == from) shown_ = to;
    reloadList(to);
}

void ProfileManagerDialog::deleteChosen()
{
    refusal_->hide();
    const QString name = chosenInList();
    if (name.isEmpty() || !confirm(catalog::translate(catalog::key::DecorateProfileDeleteQuestion).arg(name))) return;
    if (const core::Status removed = store_.removeProfile(kind_, name); !removed) return refuse(removed.error());
    if (shown_ == name) shown_.clear();
    name_->clear();
    reloadList(QString());
}

void ProfileManagerDialog::setConfirmForTesting(Confirm confirm)
{
    installedConfirm() = std::move(confirm);
}

} // namespace rawpage::ui
