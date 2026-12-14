// ui/dialogs/FlattenDialog -- what `save.flatten` asks: which pages, as on screen or as printed, comments, fields, and
// whether hidden ones go too. Stage 8 T6, decision D8-11 (`Stage8-SaveExport-Plan.md` §3.3).
//
// IT COLLECTS PARAMETERS AND CONSTRUCTS ONE COMMAND (`CLAUDE.md`'s standing rule): `command()` is the
// `FlattenContentCommand` *OK* makes -- the pages all, the current one, or a range parsed as the person typed it
// (`core::parsePageRanges`), refused in place where it does not parse. What the view's layers hide is handed in by the shell
// (`IDocumentBackend::annotationsOffScreen`, guide I-01's rule) and travels in the command, so a replay bakes the same.
// What a flatten bakes, leaves and refuses is the command's (`core/doc/Flatten`); this dialog decides none of it.
//
// ITS TWO BOXES OPEN ON `targets` -- the shell's `documents/flattenTargets` (D8-33, declared after Stage 8 guide M-05) --
// and `targets()` is what they say when OK is pressed, which the shell writes back. The dialog reads no setting itself.

#ifndef RAWPAGE_UI_DIALOGS_FLATTENDIALOG_H
#define RAWPAGE_UI_DIALOGS_FLATTENDIALOG_H

#include "core/Result.h"
#include "core/cmd/Command.h"
#include "core/doc/Flatten.h"
#include "core/doc/FlattenTargets.h"

#include <QDialog>

#include <memory>
#include <optional>
#include <vector>

class QCheckBox;
class QLabel;
class QLineEdit;
class QRadioButton;

namespace rawpage::ui {

class FlattenDialog : public QDialog {
    Q_OBJECT

public:
    FlattenDialog(int currentPage, int pageCount, std::vector<core::AnnotationId> hiddenByLayer,
                  core::FlattenTargets targets = core::FlattenTargets::Both, QWidget* parent = nullptr);
    ~FlattenDialog() override;

    QRadioButton* allPages() const { return all_; }
    QRadioButton* currentPage() const { return current_; }
    QRadioButton* rangeOfPages() const { return range_; }
    QLineEdit* rangeText() const { return rangeText_; }
    QRadioButton* asOnScreen() const { return screen_; }
    QRadioButton* asPrinted() const { return printed_; }
    QCheckBox* comments() const { return comments_; }
    QCheckBox* fields() const { return fields_; }
    QCheckBox* removeHidden() const { return removeHidden_; }
    QLabel* notice() const { return notice_; }

    // The options as the dialog stands, or why not -- a range that does not parse, nothing asked for -- by key.
    core::Result<core::FlattenOptions> options() const;
    // What OK does, callable without `exec()`: accepts with the command, or says why in place and stays open.
    bool tryAccept();
    std::unique_ptr<core::Command> takeCommand();
    // What the two boxes say -- comments, fields or both; none when neither is ticked, which OK refuses.
    std::optional<core::FlattenTargets> targets() const;

    static bool canAsk();

private:
    int currentPage_;
    int pageCount_;
    std::vector<core::AnnotationId> hiddenByLayer_;
    QRadioButton* all_ = nullptr;
    QRadioButton* current_ = nullptr;
    QRadioButton* range_ = nullptr;
    QLineEdit* rangeText_ = nullptr;
    QRadioButton* screen_ = nullptr;
    QRadioButton* printed_ = nullptr;
    QCheckBox* comments_ = nullptr;
    QCheckBox* fields_ = nullptr;
    QCheckBox* removeHidden_ = nullptr;
    QLabel* notice_ = nullptr;
    std::unique_ptr<core::Command> command_;
};

} // namespace rawpage::ui

#endif // RAWPAGE_UI_DIALOGS_FLATTENDIALOG_H
