// ui/dialogs/ProfilePicker -- the profile row of the header/footer, watermark and imposition dialogs: ONE picker and ONE
// *Manage Profiles…* button, the saving, renaming and deleting in a window of their own. Stage 7 guide I-36, decision
// D7-49 (`Stage7-Assembly-Plan.md` §3), the user's request after M-07 -- until then each dialog carried a picker, a
// *Save as* field, *Save Profile* and *Delete Profile* in one row (D7-22, T14 to T16).
//
// WHAT EACH PART DECIDES:
//   * the PICKER lists the kind's profiles under *(none)*; choosing one hands its name to the dialog's `Load`, which fills
//     the fields (and refuses, in the dialog, a profile it cannot read). It never writes.
//   * the MANAGER writes: *Save Current Settings* keeps the dialog's fields -- `Current`'s answer, or its refusal shown in
//     the manager -- under the name typed, asking first when that name is a profile already; *Rename* renames the profile
//     chosen in its list (`core::ProfileStore::renameProfile`, a taken name refused); *Delete* asks, then deletes it.
//     Each acts on the store at once, as the old row's buttons did; there is no cancelling a manager's changes.
//   * WHAT THE PICKER SHOWS when the manager closes follows what was done to ITS profile -- the one saved shows (the
//     fields are what was saved), the one it showed renamed shows under its new name, the one it showed deleted gives
//     *(none)* -- never merely the row last clicked in the manager, which would name a profile the fields are not.
//
// Every connection to a child is to a lambda holding `this`, so each widget disconnects its children in its destructor
// (convention 10). Two test seams: the manager handed to a test instead of shown, and the question's answer.

#ifndef RAWPAGE_UI_DIALOGS_PROFILEPICKER_H
#define RAWPAGE_UI_DIALOGS_PROFILEPICKER_H

#include "core/Result.h"
#include "core/settings/ProfileStore.h"

#include <QDialog>
#include <QJsonObject>
#include <QString>
#include <QWidget>

#include <functional>

class QComboBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;

namespace rawpage::ui {

class ProfileManagerDialog;

class ProfilePicker : public QWidget {
    Q_OBJECT
public:
    // The dialog's fields as a profile's spec, or why they cannot be one (a watermark's picture kept from the document,
    // an imposition the plan refuses).
    using Current = std::function<core::Result<QJsonObject>()>;
    // A profile chosen in the picker: the dialog fills its fields from it.
    using Load = std::function<void(const QString& name)>;

    // `store` may be null: the picker and its button are then disabled.
    ProfilePicker(core::ProfileStore* store, core::ProfileKind kind, Current current, Load load, QWidget* parent = nullptr);
    ~ProfilePicker() override;

    // The profile shown; empty for *(none)*.
    QString selected() const;
    // The kind's profiles listed again, `select` shown when it is one of them, else *(none)*.
    void reload(const QString& select);
    // *Manage Profiles…*: the manager, then the picker shown as the manager's work leaves it.
    void manage();

    QComboBox* box() const { return box_; }
    QPushButton* manageButton() const { return manage_; }

    // Test seam: the manager handed to `drive` in place of being shown, and then read as closed.
    using Drive = std::function<void(ProfileManagerDialog&)>;
    static void setManagerForTesting(Drive drive);

private:
    core::ProfileStore* store_ = nullptr;
    core::ProfileKind kind_;
    Current current_;
    Load load_;
    QComboBox* box_ = nullptr;
    QPushButton* manage_ = nullptr;
};

class ProfileManagerDialog : public QDialog {
    Q_OBJECT
public:
    // `selected` is the profile the picker shows (empty for none): chosen in the list when the manager opens.
    ProfileManagerDialog(core::ProfileStore& store, core::ProfileKind kind, ProfilePicker::Current current,
                         const QString& selected, QWidget* parent = nullptr);
    ~ProfileManagerDialog() override;

    // The profile the picker shows once this closes -- see the header.
    QString shown() const { return shown_; }

    QListWidget* list() const { return list_; }
    QLineEdit* nameField() const { return name_; }
    QPushButton* saveButton() const { return save_; }
    QPushButton* renameButton() const { return rename_; }
    QPushButton* deleteButton() const { return delete_; }
    // The last refusal's sentence; empty when the last action was not refused.
    QString refusal() const;

    // Test seam: the answer to *replace?* and *delete?*, handed the question as it would be shown.
    using Confirm = std::function<bool(const QString& question)>;
    static void setConfirmForTesting(Confirm confirm);

private:
    void reloadList(const QString& select);
    void refreshButtons();
    void refuse(const core::Error& error);
    bool confirm(const QString& question);
    QString chosenInList() const;
    void saveCurrent();
    void renameChosen();
    void deleteChosen();

    core::ProfileStore& store_;
    core::ProfileKind kind_;
    ProfilePicker::Current current_;
    QString shown_;
    QListWidget* list_ = nullptr;
    QLineEdit* name_ = nullptr;
    QPushButton* save_ = nullptr;
    QPushButton* rename_ = nullptr;
    QPushButton* delete_ = nullptr;
    QLabel* refusal_ = nullptr;
};

} // namespace rawpage::ui

#endif // RAWPAGE_UI_DIALOGS_PROFILEPICKER_H
