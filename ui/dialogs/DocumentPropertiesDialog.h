// ui/dialogs/DocumentPropertiesDialog -- what `Ctrl+D` opens: what the document says about itself, and since Stage 8 T5
// what a person may change of it. Stage 4 T12, decision **D4-4** (`Stage4-ViewingSurface-Plan.md` §3); editable at
// Stage 8 T5, decision **D8-8** (`Stage8-SaveExport-Plan.md` §3.3).
//
// ---------------------------------------------------------------------------------------------
// IT COLLECTS PARAMETERS AND CONSTRUCTS ONE COMMAND (D8-8)
// ---------------------------------------------------------------------------------------------
// The standing rule -- *every dialog collects parameters and constructs a `Command`* (`CLAUDE.md`). For a document whose
// metadata may be edited (`Properties::editable`) the title, author, subject and keywords are fields, the custom Info keys
// a table, and the XMP packet text; *OK* constructs ONE `core::EditMetadataCommand` naming only what changed, and none
// when nothing did (`takeCommand`). What it writes -- both halves, the packet by span -- is the command's
// (`core/cmd/commands/MetadataCommands.h`), and nothing here touches a document.
//
// **A packet that does not parse is refused IN PLACE**: *OK* leaves the dialog open with the reason under the text, and so
// does any refusal `EditMetadataCommand::applied` would make (a custom key named like a standard one, one written twice).
//
// A document that may not be edited -- encrypted, read-only, a companion window, no journal -- shows every value as a
// `QLabel` with the reason above them (`Properties::readOnlyReason`), and a *Close* button: the Stage 4 dialog, with the
// packet and the custom keys shown read-only besides. Not a read-only `QLineEdit`, which looks like a field somebody forgot
// to enable.
//
// ---------------------------------------------------------------------------------------------
// A DISAGREEMENT IS SHOWN, AND NEITHER HALF IS CHOSEN (D8-8)
// ---------------------------------------------------------------------------------------------
// Where the Info dictionary and the packet say different things of a field, the row says both and which reader shows which
// (`Field`'s note, `disagreement(field)`); an editable field then starts EMPTY, its placeholder saying the two differ --
// typing in it sets both, leaving it empty changes neither. Pre-filling either value would be choosing it.
//
// ---------------------------------------------------------------------------------------------
// IT HOLDS A STRUCT, NOT A BACKEND
// ---------------------------------------------------------------------------------------------
// `Properties` is assembled by `ui/shell/MainWindow` from the places the facts actually live -- the model's
// `Document::metadata()` (the backend's reading for a tab with no journal), `documentId()`, `repairReport()` and the
// `PageTree` -- and handed here as values, which is what makes this widget drivable by a case with no document, no engine
// and no window. The file size and the path are `DocumentId`'s, the identity taken at open (D3-16).
//
// A stored date is shown as it was stored when it cannot be parsed (Stage 4 guide A-28's rule).

#ifndef RAWPAGE_UI_DIALOGS_DOCUMENTPROPERTIESDIALOG_H
#define RAWPAGE_UI_DIALOGS_DOCUMENTPROPERTIESDIALOG_H

#include "core/Geometry.h"
#include "core/cmd/Command.h"
#include "core/cmd/commands/MetadataCommands.h"
#include "core/doc/Metadata.h"

#include <QDialog>
#include <QString>

#include <map>
#include <memory>

class QFormLayout;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QTableWidget;

namespace rawpage::ui {

class DocumentPropertiesDialog : public QDialog {
    Q_OBJECT

public:
    // Every fact the dialog shows, as values. Assembled by the shell; see the header.
    struct Properties {
        core::Metadata info;

        QString path;
        qint64  fileSize = -1;      // bytes, from the identity taken at open; -1 means unknown

        int pageCount = 0;
        int currentPage = 0;        // ZERO-BASED, as everything in `core/` is
        QString currentPageLabel;   // empty when the document has no `/PageLabels`
        core::PdfSize currentPageSize;   // PDF points, after the page's own `/Rotate`

        bool repaired = false;      // its cross-reference table had to be reconstructed
        bool encrypted = false;     // a password was asked for on the way in

        // S8 T5 (D8-8): whether OK may construct a command -- the tab has a journal and the command is permitted -- and,
        // when it may not, why, as a sentence (empty: nobody said). False by default: a dialog given only facts edits none.
        bool editable = false;
        QString readOnlyReason;
    };

    // The rows, in the order they are shown. The enum exists so a case can look one up without
    // matching on a translated string -- a test that read the label text would pass in English and
    // fail under `--lang zh-TW`, which is exactly the shape of coverage this project does not want.
    enum class Field {
        Title, Author, Subject, Keywords, Creator, Producer, Created, Modified,
        Version, Pages, PageSize, Security, Repaired, Path, FileSize,
    };

    explicit DocumentPropertiesDialog(const Properties& properties, QWidget* parent = nullptr);
    ~DocumentPropertiesDialog() override;

    // The VALUE label for one row -- null for a row that is a field (`editor`).
    QLabel* valueLabel(Field field) const;
    // S8 T5: the field for Title, Author, Subject or Keywords in an editable dialog; null otherwise.
    QLineEdit* editor(Field field) const;
    // S8 T5: the note saying both halves of a disagreeing field; null where they agree.
    QLabel* disagreement(Field field) const;
    QTableWidget* customKeys() const { return custom_; }
    QPlainTextEdit* packetText() const { return packet_; }
    // What is said under the packet -- absent, malformed and why, or why OK refused what was typed.
    QLabel* packetNote() const { return packetNote_; }
    // A refusal OK met that is not the packet's, or why the document is read-only.
    QLabel* notice() const { return notice_; }

    // The text one row shows, which is what a case asserts on: a label's text, or a field's.
    QString value(Field field) const;

    // S8 T5: what *OK* does, callable without `exec()`: builds the edit from what changed, checks it as the command would,
    // and accepts -- or says why IN PLACE and stays open (returns false). With nothing changed it accepts with no command.
    bool tryAccept();
    // The command *OK* built; null before it, when nothing changed, or once taken.
    std::unique_ptr<core::Command> takeCommand();

    // Whether anyone can be shown a modal dialog: a person on a real platform, or a test that has
    // asked for the dialog to be suppressed. Convention 16 and Stage 1's I-23 -- a modal `exec()`
    // under the offscreen platform is shown to nobody and never returns, which stopped a whole
    // `ctest` run dead with no failure and no output.
    static bool canAsk();

private:
    void addRow(QFormLayout* form, Field field, QLatin1String labelKey, const QString& text);
    void addEditableRow(QFormLayout* form, Field field, QLatin1String labelKey, core::Metadata::Field metadataField);
    void addDisagreement(QFormLayout* form, Field field, core::Metadata::Field metadataField);
    QWidget* buildCustom();
    QWidget* buildPacket();
    core::MetadataEdit collect() const;

    Properties properties_;
    std::map<Field, QLabel*> values_;
    std::map<Field, QLineEdit*> editors_;
    std::map<Field, QLabel*> disagreements_;
    std::map<Field, QString> seeds_;   // what each field held when it was shown
    QTableWidget* custom_ = nullptr;
    QPlainTextEdit* packet_ = nullptr;
    QString packetSeed_;
    QLabel* packetNote_ = nullptr;
    QLabel* notice_ = nullptr;
    std::unique_ptr<core::Command> command_;
};

} // namespace rawpage::ui

#endif // RAWPAGE_UI_DIALOGS_DOCUMENTPROPERTIESDIALOG_H
