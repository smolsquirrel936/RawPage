// ui/dialogs/ExportDialog -- what a picture export draws and how it writes it. Stage 8 T12 (`Stage8-SaveExport-Plan.md`
// D8-22, D8-25; guide A-70, A-71, A-73, M-08). The text and Office halves of the export dialog family are T14 ... T16's.
//
// IT COLLECTS PARAMETERS AND RUNS NOTHING (the standing rule): `MainWindow::exportPictures` checks the names against the
// folder, asks about any it holds, and runs `core::ExportRunner`, which draws in bands and writes through `pdf/ops/`'s
// encoders. It opens on `convertFrom/exportFormat`, `/exportDpi` and `/exportColourSpace`, which the shell writes back.
//
// WHAT IT OFFERS:
//   * the format -- PNG, JPEG, BMP, TIFF -- and, for TIFF with more than one page, every page in ONE file;
//   * the resolution, 72 ... 600 dpi (`core::kMinExportDpi`, `kMaxExportDpi`);
//   * colour, greyscale, or black and white by a threshold or by error diffusion;
//   * smoothing of text, images and line art, on or off;
//   * the pages: all, the current page, a range typed as the page dialogs take one (`core::parsePageRanges`), the
//     thumbnails selected when more than one is, or THE SELECTION -- the text selected or the last snapshot band, as one
//     picture -- when the view has one (`PageView::exportRegion`);
//   * the folder, and the file names' pattern -- `{name}`, `{page}`, `{label}` -- refused before anything is written
//     where it would give two pages one name (`core/export/ExportPlan`).
// A range that does not read disables Export and says why under it.
//
// WHO CAN ASK: a person (convention 16) -- offscreen there is none, `canAsk` is false, and the action is disabled; a case
// answers with `MainWindow::setExportAnswerForTesting` instead.

#ifndef RAWPAGE_UI_DIALOGS_EXPORTDIALOG_H
#define RAWPAGE_UI_DIALOGS_EXPORTDIALOG_H

#include "core/export/ExportPlan.h"
#include "core/export/ImageExport.h"

#include <QDialog>
#include <QString>

#include <optional>
#include <vector>

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QRadioButton;
class QSpinBox;

namespace rawpage::ui {

class ExportDialog : public QDialog {
    Q_OBJECT

public:
    enum class Pages { All, Current, Range, Selected, Region };

    // What the document offers the dialog.
    struct Offer {
        int pageCount = 0;
        int currentPage = 0;                       // 0-based
        std::vector<int> selectedPages;            // the thumbnails' set; offered when it holds more than one page
        std::optional<int> regionPage;             // the page of the selection, when there is one
        core::ImageEncoding encoding;              // the settings' format, colour and resolution
        QString folder;                            // where the document is, or the last export went
        QString namePattern;                       // the catalog's default
    };

    struct Choice {
        Pages pages = Pages::All;
        QString range;                             // `Pages::Range`'s text
        core::ImageEncoding encoding;
        bool antialias = true;
        bool multiPage = false;
        QString folder;
        QString namePattern;
    };

    ExportDialog(const Offer& offer, QWidget* parent = nullptr);

    Choice choice() const;
    // The pages the choice draws, 0-based and in order; or the range's refusal (`error.pages.badRange`).
    static core::Result<std::vector<int>> pagesOf(const Choice& choice, const Offer& offer);

    static bool canAsk();

    // Stage 8 guide I-54: the user's size on the 4K screen, in Qt's units as I-48's was -- 1125 x 675 device pixels at
    // 150 %. The window opens at its content's size where that is larger, capped to its screen (`DialogSizer`).
    static QSize openingSize() { return QSize(750, 450); }
    QSize sizeHint() const override;

    // Stage 8 guide I-55: shown again after a person declined to replace files the names would write over -- the same dialog, every choice
    // as it was left, the name to change chosen and focused.
    void chooseAnotherName();

private:
    void follow();
    void browse();

    Offer offer_;
    QComboBox* format_ = nullptr;
    QSpinBox* dpi_ = nullptr;
    QComboBox* colour_ = nullptr;
    QComboBox* monochrome_ = nullptr;
    QSpinBox* threshold_ = nullptr;
    QCheckBox* antialias_ = nullptr;
    QRadioButton* all_ = nullptr;
    QRadioButton* current_ = nullptr;
    QRadioButton* range_ = nullptr;
    QLineEdit* rangeText_ = nullptr;
    QRadioButton* selected_ = nullptr;
    QRadioButton* region_ = nullptr;
    QCheckBox* multiPage_ = nullptr;
    QLineEdit* folder_ = nullptr;
    QLineEdit* pattern_ = nullptr;
    QLabel* problem_ = nullptr;
    QPushButton* export_ = nullptr;
};

} // namespace rawpage::ui

#endif // RAWPAGE_UI_DIALOGS_EXPORTDIALOG_H
