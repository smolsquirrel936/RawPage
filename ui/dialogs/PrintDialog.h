// ui/dialogs/PrintDialog -- what to print, on what, how; and the plan PREVIEWED by drawing it. Stage 8 T13
// (`Stage8-SaveExport-Plan.md` D8-24, D8-25, Q5; guide A-79, A-80, M-07).
//
// IT COLLECTS PARAMETERS AND PRINTS NOTHING (the standing rule): `MainWindow::printDocument` builds the printer and runs
// `ui/print/PagePrinter`. What it offers, every value a field of `core::PrintSpec` or of the job:
//   * the printer -- the ones `platform::IPrinting` lists, the default first chosen -- and its paper source, by the
//     driver's own names; TWO-SIDED is offered only where the driver says it can print both sides, and colour where it
//     can print colour (grey is then fixed);
//   * copies, and collated or not;
//   * the pages -- all, the current page, a range as the page dialogs take one, the thumbnails selected when more than
//     one is -- then odd or even, and the order reversed;
//   * the LAYOUT: one page a side, 2, 4, 6, 8, 9 or 16 a side, or a booklet with its binding -- imposed at print time
//     through Stage 7's arithmetic (D7-8), no document made;
//   * one page a side: fit, shrink oversized pages, actual size or a percentage; centred or at the top left;
//   * the orientation: auto (a page turned to the paper), portrait or landscape;
//   * grey; and the comments -- none, as the document prints them, or (Stage 8 T17, D8-29) as it prints them with the
//     comments summary after -- opened on `commenting/printComments`. The summary is offered where the shell planned one
//     (`Offer::summarySheets`): its sheets are part of the plan -- placed, two-sided, copied with the rest -- and the
//     preview shows each as a blank sheet, because the summary is made only when the person prints.
// A document that permits printing at low quality only says so, and its pages are drawn at 150 dpi at most (D8-25).
//
// THE PREVIEW IS THE PLAN (guide A-79): every change makes `plan()` -- `planFor(choice(), offer)`, the one function the
// shell prints with -- and draws its side through `PagePrinter` into an image at a small resolution, the same bands of the
// same pages the printer will be sent. A plan that cannot be made disables Print and says why under the preview.
//
// WHO CAN ASK: a person (convention 16) -- offscreen there is none, `canAsk` is false, and `file.print` is disabled; a case
// answers with `MainWindow::setPrintAnswerForTesting` instead.

#ifndef RAWPAGE_UI_DIALOGS_PRINTDIALOG_H
#define RAWPAGE_UI_DIALOGS_PRINTDIALOG_H

#include "core/Result.h"
#include "core/backend.h"
#include "core/doc/Revision.h"
#include "core/print/PrintPlan.h"
#include "core/render/RenderScheduler.h"
#include "core/settings/CommentingTypes.h"
#include "platform/platform.h"

#include <QDialog>
#include <QImage>
#include <QString>

#include <memory>
#include <optional>
#include <vector>

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QRadioButton;
class QSpinBox;

namespace rawpage::core {
class PageTree;
}

namespace rawpage::ui {

class PagePrinter;
class PictureSheets;

class PrintDialog : public QDialog {
    Q_OBJECT

public:
    // What the document and the machine offer the dialog.
    struct Offer {
        std::vector<platform::PrinterInfo> printers;
        core::PrintDocument document;                  // each page as it shows, the current page, the selection
        core::PrintComments comments = core::PrintComments::AsPrinted;   // the setting's
        // S8 T17: the comments summary's sheets, as `commenting/summaryLayout` lays it out -- empty where there is nothing to
        // summarize, when the summary is not offered.
        std::vector<core::PdfSize> summarySheets;
        int dpiCap = core::kMaxPrintDpi;               // D8-25: 150 where the document permits low quality only
        // What the preview draws from. Null: no preview -- a plan only.
        core::IDocumentBackend* backend = nullptr;
        core::render::RenderScheduler* scheduler = nullptr;
        core::DocumentHandle handle;
        const core::PageTree* model = nullptr;
        core::Revision revision;
    };

    struct Choice {
        QString printer;                               // a name the offer lists
        int tray = 0;                                  // the driver's bin number; 0: the printer's own choice
        core::PrintSpec spec;
        bool grey = false;
        core::PrintComments comments = core::PrintComments::AsPrinted;
        // A PDF written in place of a printer -- a case's way to read what was printed (guide A-77); never offered.
        QString outputFile;
        core::PdfSize outputPaper{612.0, 792.0};
        int outputDpi = 300;
    };

    PrintDialog(const Offer& offer, QWidget* parent = nullptr);
    ~PrintDialog() override;

    Choice choice() const;
    // The plan the preview draws and the printer gets.
    core::Result<core::PrintPlan> plan() const { return planFor(choice(), offer_); }

    // THE ONE FUNCTION a plan is made with, for the dialog and for a case's answer alike: the paper and resolution of the
    // chosen printer (`paperFor`) and the choice's spec.
    static core::Result<core::PrintPlan> planFor(const Choice& choice, const Offer& offer);
    // The chosen printer's default paper, its printable area and its resolution -- capped at 600 dpi and at the
    // document's permission (D8-25); a PDF in place of a printer has the whole paper and `outputDpi`.
    static core::PrintPaper paperFor(const Choice& choice, const Offer& offer);
    static const platform::PrinterInfo* printerOf(const Choice& choice, const Offer& offer);
    static bool canAsk();

    // The preview: the side shown, how many the plan has, and the side as drawn -- empty until it has been.
    int previewSide() const noexcept { return previewSide_; }
    int previewSides() const noexcept { return previewSides_; }
    const QImage& previewImage() const noexcept { return previewImage_; }
    bool isPreviewing() const noexcept;
    int previewDpi() const noexcept { return previewDpi_; }
    void showSide(int side);

private:
    void follow();
    void refreshPreview();

    Offer offer_;
    QComboBox* printer_ = nullptr;
    QComboBox* tray_ = nullptr;
    QSpinBox* copies_ = nullptr;
    QCheckBox* collate_ = nullptr;
    QRadioButton* all_ = nullptr;
    QRadioButton* current_ = nullptr;
    QRadioButton* range_ = nullptr;
    QLineEdit* rangeText_ = nullptr;
    QRadioButton* selected_ = nullptr;
    QComboBox* parity_ = nullptr;
    QCheckBox* reversed_ = nullptr;
    QComboBox* layout_ = nullptr;
    QComboBox* binding_ = nullptr;
    QComboBox* scaling_ = nullptr;
    QDoubleSpinBox* percent_ = nullptr;
    QComboBox* orientation_ = nullptr;
    QCheckBox* centre_ = nullptr;
    QComboBox* duplex_ = nullptr;
    QCheckBox* grey_ = nullptr;
    QComboBox* comments_ = nullptr;
    QLabel* lowQuality_ = nullptr;
    QLabel* problem_ = nullptr;
    QLabel* preview_ = nullptr;
    QLabel* sideLabel_ = nullptr;
    QPushButton* previous_ = nullptr;
    QPushButton* next_ = nullptr;
    QPushButton* print_ = nullptr;

    std::unique_ptr<PictureSheets> sheets_;
    std::unique_ptr<PagePrinter> printer_preview_;   // AFTER the sheets: destroyed first, it lets go of them
    int previewSide_ = 0;
    int previewSides_ = 0;
    int previewDpi_ = 0;
    bool previewAgain_ = false;
    bool previewing_ = false;
    QImage previewImage_;
};

} // namespace rawpage::ui

#endif // RAWPAGE_UI_DIALOGS_PRINTDIALOG_H
