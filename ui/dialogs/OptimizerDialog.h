// ui/dialogs/OptimizerDialog -- what `save.optimize` asks: a profile, the options it fills, where the document's bytes are
// now, and -- on *Estimate* -- the copy those options make, per category. Stage 8 T9, decision D8-17
// (`Stage8-SaveExport-Plan.md` §3.4, §5.3).
//
// IT COLLECTS PARAMETERS AND RUNS NOTHING ITSELF (`CLAUDE.md`'s standing rule): a copy is not a command (D8-1), so what
// *Save* hands back is a `Choice` -- the copy's options and, when the figure shown is of exactly those options, THE
// ESTIMATE ITSELF, whose bytes the window writes (D8-17: the estimate IS the result). The audit and the estimate are run
// by the window (`Runner`, `core::CopyRunner` on its thread); this dialog asks for them and shows what comes back.
//
// WHAT IT SHOWS:
//   * PROFILES -- *Start from* the three built in (`core/doc/OptimizeProfile`), and a person's own through the shared
//     `ProfilePicker` (D7-49): choosing one fills the fields; the manager saves the fields as a profile.
//   * THE OPTIONS -- images by class (downsampled to a resolution above a threshold; JPEG or lossless), fonts (subset,
//     standard programs removed), D8-16's eleven discards with the sentence that DISCARDING IS NOT SANITIZING, the
//     clean-up, and the output: a version and *Fast Web View*, starting from `documents/targetPdfVersion` and
//     `documents/linearizeOnSave` and not written back (those are Preferences').
//   * THE AUDIT, per category (D8-13): the document as a save would write it NOW, and beside it the estimate. A field
//     changed after an estimate MARKS IT STALE -- the column greyed and said so -- and *Save* then makes the copy again.
//
// Every connection to a child is to a lambda holding `this`, so the destructor disconnects them (convention 10); and the
// runner's answers reach the dialog through a `QPointer`, so one arriving after it closed changes nothing.

#ifndef RAWPAGE_UI_DIALOGS_OPTIMIZERDIALOG_H
#define RAWPAGE_UI_DIALOGS_OPTIMIZERDIALOG_H

#include "core/Result.h"
#include "core/doc/CopyRunner.h"
#include "core/doc/OptimizeProfile.h"
#include "core/doc/Rewrite.h"
#include "core/settings/ProfileStore.h"

#include <QDialog>
#include <QString>

#include <array>
#include <functional>
#include <optional>

class QCheckBox;
class QComboBox;
class QDialogButtonBox;
class QLabel;
class QProgressBar;
class QPushButton;
class QSpinBox;
class QTableWidget;

namespace rawpage::ui {

class ProfilePicker;

class OptimizerDialog : public QDialog {
    Q_OBJECT

public:
    using AuditDone = core::CopyRunner::AuditDone;
    using EstimateDone = core::CopyRunner::EstimateDone;
    using Progress = core::CopyRunner::Progress;
    // What the dialog asks the window to run. Each answers at once whether it started; `done` later, on this thread.
    struct Runner {
        std::function<core::Status(AuditDone done)> audit;
        std::function<core::Status(core::RewriteOptions options, Progress progress, EstimateDone done)> estimate;
        std::function<void()> cancel;
    };
    struct Choice {
        core::RewriteOptions options;
        std::optional<core::CopyEstimate> estimate;   // of exactly `options`; none: the copy is made again
        QString profileSetting;                        // what `documents/optimizeProfile` becomes; empty: unchanged
    };

    // `profiles` may be null (no person's profiles). `profileSetting` is `documents/optimizeProfile`'s value: the fields
    // start from the profile it names, *Standard* where it names none that reads.
    OptimizerDialog(core::ProfileStore* profiles, const QString& profileSetting, core::PdfVersionTarget version,
                    bool linearize, Runner runner, QWidget* parent = nullptr);
    ~OptimizerDialog() override;

    // The profile the fields stand for, or why not (a threshold below its target) by key.
    core::Result<core::OptimizeProfile> profile() const;
    core::Result<core::RewriteOptions> options() const;
    // *Estimate*: asks the runner for the copy of the options as they stand. False, and said in place, when it did not
    // start (the fields refused, the runner busy).
    bool estimate();
    // Whether a figure is shown and the fields have changed since it was made.
    bool isStale() const { return estimate_.has_value() && stale_; }
    bool isRunning() const { return running_; }
    const std::optional<core::CopyEstimate>& currentEstimate() const { return estimate_; }
    // What *Save* does, callable without `exec()`: accepts with the choice, or says why in place and stays open.
    bool tryAccept();
    const Choice& choice() const { return choice_; }
    // Fills the fields from a built-in profile, or from the person's profile `name`.
    void loadBuiltIn(core::BuiltInProfile profile);
    bool loadProfile(const QString& name);

    QComboBox* startFrom() const { return startFrom_; }
    ProfilePicker* picker() const { return picker_; }
    QCheckBox* images() const { return images_; }
    QCheckBox* subsetFonts() const { return subset_; }
    QCheckBox* unembedFonts() const { return unembed_; }
    QCheckBox* discardBox(core::Discard flag) const;
    QCheckBox* flateWasteful() const { return flate_; }
    QCheckBox* balancePageTree() const { return balance_; }
    QCheckBox* objectStreams() const { return objectStreams_; }
    QCheckBox* renumber() const { return renumber_; }
    QComboBox* version() const { return version_; }
    QCheckBox* linearize() const { return linearize_; }
    QSpinBox* jpegQuality(int imageClass) const;   // 0 colour, 1 grey
    QSpinBox* targetPpi(int imageClass) const;     // 0 colour, 1 grey, 2 monochrome
    QTableWidget* audit() const { return table_; }
    QLabel* state() const { return state_; }
    QLabel* notice() const { return notice_; }
    QPushButton* estimateButton() const { return estimateButton_; }
    QPushButton* stopButton() const { return stopButton_; }
    QPushButton* saveButton() const { return saveButton_; }
    QLabel* notSanitizing() const { return notSanitizing_; }

    static bool canAsk();

private:
    struct ClassRow {
        QCheckBox* downsample = nullptr;
        QSpinBox* target = nullptr;
        QSpinBox* threshold = nullptr;
        QComboBox* codec = nullptr;    // null for one-bit images: always Group 4
        QSpinBox* quality = nullptr;
    };
    void fill(const core::OptimizeProfile& profile);
    void fieldChanged();
    void refreshButtons();
    void showAudit(const core::RewriteSource::Audits& audits);
    void showEstimate();
    void say(const core::Error& error);
    void startAudit();

    core::ProfileStore* profiles_ = nullptr;
    Runner runner_;
    bool filling_ = false;
    bool running_ = false;
    bool stale_ = false;
    std::optional<core::CopyEstimate> estimate_;
    std::optional<core::RewriteSource::Audits> audits_;
    Choice choice_;

    QComboBox* startFrom_ = nullptr;
    ProfilePicker* picker_ = nullptr;
    QCheckBox* images_ = nullptr;
    std::array<ClassRow, 3> classes_{};
    QCheckBox* subset_ = nullptr;
    QCheckBox* unembed_ = nullptr;
    std::array<QCheckBox*, 11> discards_{};
    QLabel* notSanitizing_ = nullptr;
    QCheckBox* flate_ = nullptr;
    QCheckBox* balance_ = nullptr;
    QCheckBox* objectStreams_ = nullptr;
    QCheckBox* renumber_ = nullptr;
    QComboBox* version_ = nullptr;
    QCheckBox* linearize_ = nullptr;
    QTableWidget* table_ = nullptr;
    QLabel* state_ = nullptr;
    QProgressBar* progress_ = nullptr;
    QLabel* notice_ = nullptr;
    QPushButton* estimateButton_ = nullptr;
    QPushButton* stopButton_ = nullptr;
    QPushButton* saveButton_ = nullptr;
    QDialogButtonBox* buttons_ = nullptr;
};

} // namespace rawpage::ui

#endif // RAWPAGE_UI_DIALOGS_OPTIMIZERDIALOG_H
