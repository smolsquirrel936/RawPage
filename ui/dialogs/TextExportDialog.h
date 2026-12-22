// ui/dialogs/TextExportDialog -- what a text, HTML or RTF export reads and where it writes. Stage 8 T14
// (`Stage8-SaveExport-Plan.md` D8-26, D8-25; guide A-83 ... A-86). The text half of the export dialog family; the
// pictures' half is `ExportDialog`, the Office half T15's and T16's.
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
//   * for HTML, the pictures inside the file or in a folder beside it, `<name>_files` (`HtmlWriter::folderFor`).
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
    };

    struct Choice {
        Pages pages = Pages::All;
        QString range;
        QString path;
        bool layoutPreserving = false;
        bool picturesBeside = false;
    };

    TextExportDialog(const Offer& offer, QWidget* parent = nullptr);

    Choice choice() const;
    // The pages the choice reads, 0-based and in order; or the range's refusal (`error.pages.badRange`).
    static core::Result<std::vector<int>> pagesOf(const Choice& choice, const Offer& offer);
    // `.txt`, `.html` or `.rtf`.
    static QString extensionOf(core::FlowFormat format);

    static bool canAsk();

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
    QLabel* problem_ = nullptr;
    QPushButton* export_ = nullptr;
};

} // namespace rawpage::ui

#endif // RAWPAGE_UI_DIALOGS_TEXTEXPORTDIALOG_H
