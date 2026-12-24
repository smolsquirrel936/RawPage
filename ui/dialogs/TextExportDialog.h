// ui/dialogs/TextExportDialog -- what a text, HTML, RTF, Word, Excel or PowerPoint export reads and where it writes.
// Stage 8 T14 (`Stage8-SaveExport-Plan.md` D8-26, D8-25; guide A-83 ... A-86); Word and the engine at T15 (D8-27;
// A-87 ... A-89); Excel and PowerPoint at T16 (D8-27; A-92, A-93). The flow half of the export dialog family; the
// pictures' half is `ExportDialog`.
//
// IT COLLECTS PARAMETERS AND RUNS NOTHING (the standing rule): `MainWindow::exportFlow` reads the chosen pages' text on
// the render thread and hands the request to the window's `core::CopyRunner`, which builds the flow document, writes the
// format and puts it on disk through `pdf/ops/`. Plain text opens on `convertFrom/textLayoutPreserving`, which the shell
// writes back; whether HTML keeps its pictures inside or beside it is asked each time and not remembered, as no setting
// of `Features.md` §9.1 names it.
//
// WHAT IT OFFERS:
//   * the pages: all, the current page, or a range typed as the page dialogs take one (`core::parsePageRanges`);
//   * the file, typed or chosen;
//   * for plain text, reading order or the layout kept by spaces (D8-26's one switch);
//   * for HTML, the pictures inside the file or in a folder beside it, `<name>_files` (`HtmlWriter::folderFor`);
//   * for Word and RTF, the ENGINE (`convertFrom/officeEngine`, which the shell writes back): RawPage's own writer, or
//     Microsoft Word's own conversion -- DISABLED, and said, where Word is not installed (D8-27). Word converts the whole
//     document, so choosing it sets the pages to all and disables the other two;
//   * for Excel, a sheet for each table or for each page (`convertFrom/excelSheetPerPage`, which the shell writes back).
//     PowerPoint asks nothing more: a slide is a page.
// A range that does not read, or no file, disables Export and says why under it.
//
// WHO CAN ASK: a person (convention 16) -- offscreen there is none, `canAsk` is false, and the actions are disabled; a
// case answers with `MainWindow::setFlowExportAnswerForTesting` instead.

#ifndef RAWPAGE_UI_DIALOGS_TEXTEXPORTDIALOG_H
#define RAWPAGE_UI_DIALOGS_TEXTEXPORTDIALOG_H

#include "core/Result.h"
#include "core/export/FlowExport.h"

#include <QDialog>
#include <QString>

#include <vector>

class QLabel;
class QLineEdit;
class QPushButton;
class QRadioButton;

namespace rawpage::ui {

class TextExportDialog : public QDialog {
    Q_OBJECT

public:
    enum class Pages { All, Current, Range };

    struct Offer {
        core::FlowFormat format = core::FlowFormat::Text;
        int pageCount = 0;
        int currentPage = 0;                       // 0-based
        QString path;                              // beside the document, its name and the format's extension
        bool layoutPreserving = false;             // `convertFrom/textLayoutPreserving`
        core::OfficeEngine engine = core::OfficeEngine::FirstParty;   // `convertFrom/officeEngine`, Word and RTF
        bool wordAvailable = false;                // `platform::IOfficeBridge::isAvailable(Word)`
        bool sheetPerPage = false;                 // `convertFrom/excelSheetPerPage`, Excel
    };

    struct Choice {
        Pages pages = Pages::All;
        QString range;
        QString path;
        bool layoutPreserving = false;
        bool picturesBeside = false;
        core::OfficeEngine engine = core::OfficeEngine::FirstParty;
        bool sheetPerPage = false;
    };

    TextExportDialog(const Offer& offer, QWidget* parent = nullptr);

    Choice choice() const;
    // The pages the choice reads, 0-based and in order; or the range's refusal (`error.pages.badRange`).
    static core::Result<std::vector<int>> pagesOf(const Choice& choice, const Offer& offer);
    // `.txt`, `.html`, `.rtf`, `.docx`, `.xlsx` or `.pptx`.
    static QString extensionOf(core::FlowFormat format);
    // "Export to Word" and the others: the dialog's title, and its progress window's (Stage 8 guide I-60).
    static QString titleOf(core::FlowFormat format);

    static bool canAsk();

    // Stage 8 guide I-54: the user's size on the 4K screen, in Qt's units as I-48's was -- 1125 x 675 device pixels at
    // 150 %. The window opens at its content's size where that is larger, capped to its screen (`DialogSizer`).
    static QSize openingSize() { return QSize(750, 450); }
    QSize sizeHint() const override;

    // Stage 8 guide I-55: shown again after a person declined to replace the file it names -- the same dialog, every choice
    // as it was left, the name to change chosen and focused.
    void chooseAnotherName();

private:
    void follow();
    void browse();

    Offer offer_;
    QRadioButton* all_ = nullptr;
    QRadioButton* current_ = nullptr;
    QRadioButton* range_ = nullptr;
    QLineEdit* rangeText_ = nullptr;
    QLineEdit* path_ = nullptr;
    QRadioButton* reading_ = nullptr;
    QRadioButton* layout_ = nullptr;
    QRadioButton* inside_ = nullptr;
    QRadioButton* beside_ = nullptr;
    QRadioButton* firstParty_ = nullptr;
    QRadioButton* word_ = nullptr;
    QRadioButton* perTable_ = nullptr;
    QRadioButton* perPage_ = nullptr;
    QLabel* problem_ = nullptr;
    QPushButton* export_ = nullptr;
};

} // namespace rawpage::ui

#endif // RAWPAGE_UI_DIALOGS_TEXTEXPORTDIALOG_H
