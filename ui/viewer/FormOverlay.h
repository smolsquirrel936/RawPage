// ui/viewer/FormOverlay -- filling a form on the page. Stage 9 T6 (`Stage9-Forms-Plan.md` Q2, D9-8 … D9-11); Design
// mode's selection, handles and badges are T13's.
//
// ===========================================================================================
// RAWPAGE'S OWN EDITOR, OVER THE PAGE (Q2)
// ===========================================================================================
// PDFium is never asked to change a field (D9-8): no `FORM_On*` call is made, and the engine's form handle stays
// read-only. A person types into ONE Qt editor placed over the focused widget (`FormFieldEditor`, below) -- a line for a
// text field, several for a multiline one, a combo for a combo box, a list for a list box, none for a check box, a radio
// button or a push button, which `Space` and a click press -- and every value they COMMIT is a `SetFieldValuesCommand`
// handed to the document's journal: undone by `Ctrl+Z`, replayed after a crash, written by Save. One editor, not one
// per field, so a two-hundred-field form is two hundred rectangles and one widget.
//
// ONE OVERLAY PER DOCUMENT WINDOW, as `AnnotationOverlay` is: every pane of a split draws it, and the field with the
// keyboard is the document's. The pane the field was focused FROM holds the editor (`host()`); Tab keeps it there.
//
// ===========================================================================================
// WHAT IS DRAWN, AND WHY OVER THE TILES (D9-8, D9-10)
// ===========================================================================================
//   * THE HIGHLIGHT -- each field widget tinted `forms/highlightColour` by MULTIPLYING it onto the page, so white paper
//     takes the colour and the field's own ink stays (the selection's argument, S5 guide I-15); a required field
//     bordered in `forms/requiredFieldColour`. The page's colours, not the theme's (convention 20): the same in both.
//   * THE FOCUS RECTANGLE round the widget with the keyboard (`forms/showFocusRect`).
//   * A COMMITTED VALUE THE PAGE DOES NOT SHOW YET. A commit, an undo or a redo changes a field's value at once, and the
//     page's pixels follow when the engine has drawn the new revision -- `DW-4`'s edit-to-pixels, a tenth of a second or
//     more. Until the page's tiles at that revision are ON SCREEN WHOLE (`TilePresenter::pageShows`, asked per pane),
//     the overlay draws the field's new value over the widget, so the old value never flashes back after `Tab`. A
//     value is drawn plainly -- the field's background, its text at its size -- and only for that interval.
//   * A PASSWORD'S BULLETS. D9-5: a password field's value is never written to the file or the journal; the overlay
//     keeps what was typed for the session, shows it as bullets, and forgets it when the document window closes.
// Nothing here is rasterized: a snapshot, a print and a saved file have none of it (D4-11).
//
// ===========================================================================================
// THE KEYS (Features.md §8, *Forms -- Fill*; D9-39)
// ===========================================================================================
// `KeyContext::FormsFill` is declared by the pane while a field has the keyboard there (`PageView::updateKeyContext`),
// and resolves through the Viewer. `Tab` and `Shift+Tab` are the focus chain's -- the editor and the pane hand them
// here (`PageView::focusNextPrevChild`) and the next stop is the model's (`FormModel::nextTabStop`, by each page's
// `/Tabs`). `Enter`, `Esc`, `F2`, `Ctrl+Enter`, `Space`, `Ctrl+Shift+K` and `Ctrl+Alt+G` are registered commands
// (`ui/shell/MainWindowForms.cpp`) that call the pane, so a ribbon button, the tool finder and a remapped chord reach
// the same code. The editor DECLINES those keys in Qt's `ShortcutOverride` handshake, so `ShortcutBinder` resolves them
// rather than the line edit swallowing `Enter` -- and CLAIMS the keys a combo's open list or a completer's pop-up needs.
//
// ===========================================================================================
// SCRIPTS (T8, D9-17): A COMMIT THE WINDOW TAKES, AND KEYSTROKES IT FILTERS
// ===========================================================================================
// A field whose commit runs scripts -- its own keystroke, validate or format, or any calculation of the form -- is
// committed THROUGH THE WINDOW (`setCommitter`): the overlay holds the typed value as PENDING and draws it over the
// widget, exactly as it draws a committed value the page does not show yet, until the script thread answers and the
// window either makes ONE `SetFieldValuesCommand` of everything the commit changed or says why nothing did
// (`settle`). A keystroke is offered to the window as it is typed (`setKeystroker`): refused, it never reaches the
// editor; a script that answers later may still take it back (`KeystrokeVerdict`, `later`).
//
// NOT HERE: a push button's other actions (T9); Design mode (T13).

#ifndef RAWPAGE_UI_VIEWER_FORMOVERLAY_H
#define RAWPAGE_UI_VIEWER_FORMOVERLAY_H

#include "core/Result.h"
#include "core/doc/FormModel.h"
#include "core/doc/Revision.h"
#include "ui/viewer/AnnotationOverlay.h"

#include <QColor>
#include <QObject>
#include <QPointF>
#include <QPointer>
#include <QRectF>
#include <QString>
#include <QStringList>
#include <QWidget>

#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <vector>

class QPainter;

namespace rawpage::core {
class Command;
struct FieldValueChange;
}

namespace rawpage::ui {

class FormFieldEditor;

class FormOverlay : public QObject {
    Q_OBJECT

public:
    using Viewport = AnnotationOverlay::Viewport;
    using Runner = std::function<core::Status(std::unique_ptr<core::Command>)>;
    // Whether a pane shows `page` whole at `revision` -- its `TilePresenter::pageShows`.
    using PageShows = std::function<bool(int page, core::Revision revision)>;
    // The values offered as a person types into `field` (D9-11): nothing unless auto-complete is on.
    using Suggestions = std::function<QStringList(const core::FormField& field)>;
    // S9 T8: a commit of `value` (typed as `text`) into field `index` that runs scripts -- taken by the window, which
    // answers through `commitScriptValues` and `settle`. False: no script is concerned, and the overlay commits itself.
    using Committer = std::function<bool(std::size_t index, const core::FieldValue& value, const QString& text)>;
    // One keystroke into a text field, as Acrobat's event gives it: the text before, what was typed, what it replaced.
    struct Keystroke {
        QString value;
        QString change;
        int selStart = 0;
        int selEnd = 0;
    };
    struct KeystrokeVerdict {
        bool accepted = true;
        QString change;   // what goes in: a keystroke script may rewrite what was typed
    };
    // S9 T8: the window's answer to a keystroke into field `index`, now. `later` -- called at most once, on this
    // thread -- gives the text the editor should hold when a script answering after the fact refused or rewrote it.
    using Later = std::function<void(const QString& text)>;
    using Keystroker = std::function<KeystrokeVerdict(std::size_t index, const Keystroke& keystroke, Later later)>;

    // The `forms/` display keys, resolved (`DocumentWindow::applyFormSettings`). The defaults restate the table's for a
    // caller with no settings store, as `ViewSettings` does; the window always overwrites them.
    struct Display {
        bool highlight = true;
        QColor highlightColour{0xCC, 0xD7, 0xFF};
        QColor requiredColour{0xFF, 0x00, 0x00};
        bool focusRect = true;
        bool tooltips = true;
        bool tabAcrossPages = true;
        bool operator==(const Display&) const = default;
    };

    explicit FormOverlay(QObject* parent = nullptr);
    ~FormOverlay() override;

    // The document's form -- the journal's -- at `revision`; null: no document. Forgets the focus, every password typed
    // and every value waiting to be shown.
    void setForms(const core::FormModel* forms, core::Revision revision);
    const core::FormModel* forms() const noexcept { return forms_; }
    void setRunner(Runner runner) { runner_ = std::move(runner); }
    void setStructure(core::FormModel::StructureOrder structure) { structure_ = std::move(structure); }
    void setSuggestions(Suggestions suggestions) { suggestions_ = std::move(suggestions); }
    void setCommitter(Committer committer) { committer_ = std::move(committer); }
    void setKeystroker(Keystroker keystroker) { keystroker_ = std::move(keystroker); }
    // What the window says of a keystroke into the focused field -- accepted when no keystroker is set.
    KeystrokeVerdict keystroke(const Keystroke& keystroke, Later later);
    QStringList suggestionsFor(const core::FormField& field) const;

    void setDisplay(const Display& display);
    const Display& display() const noexcept { return display_; }

    // Whether the form may be filled at all -- it has fields and its model allows it (D9-2).
    bool isFillable() const;

    // ---- The field with the keyboard --------------------------------------------------------------------------------
    const std::optional<core::WidgetRef>& focused() const noexcept { return focused_; }
    bool hasFocus() const noexcept { return focused_.has_value(); }
    // The pane that holds the editor, as an opaque key -- never dereferenced here.
    const void* host() const noexcept { return host_; }
    const core::FormField* focusedField() const;
    int focusedPage() const;
    std::optional<core::PdfRect> focusedRect() const;

    // Gives `ref` the keyboard in `host`. False -- nothing changed -- when Tab would not stop there (`isTabStop`).
    bool focus(const core::WidgetRef& ref, const void* host);
    void clearFocus();
    // The next (or previous) stop in tab order from the focused one -- or from the start of `startPage` -- within
    // `forms/tabAcrossPages`. False when there is none: the focus stays where it is.
    bool advance(bool forward, int startPage, const void* host);

    // The topmost field widget under `position` (viewport logical pixels) on a page `view` shows, hidden widgets apart.
    std::optional<core::WidgetRef> widgetAt(const Viewport& view, QPointF position) const;
    // A widget's rectangle in the viewport, logical pixels.
    std::optional<QRectF> widgetRect(const Viewport& view, const core::WidgetRef& ref) const;
    // The pixel size of a widget's text in `view` -- its `/DA` size, else (auto) seven tenths of its height -- for the
    // editor over it.
    double textPixels(const Viewport& view, const core::WidgetRef& ref) const;
    // Where the field's first widget Tab would stop at is (or its first widget), for the Fields pane: nullopt for none.
    std::optional<core::WidgetRef> firstWidgetOf(const core::FieldId& id) const;

    // ---- S9 T9 (D9-20): THE MOUSE'S TRIGGERS, said as `widgetTriggered` -- run by the window -------------------------
    // The pointer is over `ref` now, or over no widget: Mouse Exit (`X`) of the one it left, then Mouse Enter (`E`) of
    // the one it entered, each once. Any pane may say it: one pointer, one widget under it.
    void hover(const std::optional<core::WidgetRef>& ref);
    const std::optional<core::WidgetRef>& hovered() const noexcept { return hovered_; }
    // The button went down on `ref` (`D`); and came up -- over `ref`, or over nothing: Mouse Up (`U`) and the widget's
    // activation (`A`), each once, only over the widget it went down on. True when a press was the overlay's.
    void press(const core::WidgetRef& ref);
    bool release(const std::optional<core::WidgetRef>& ref);

    // ---- Commits: each one SetFieldValuesCommand through the runner (D9-4) -------------------------------------------
    // Text into the focused text field or combo box; the choices of the focused list box; a press of a check box or
    // radio button widget. A value equal to the field's makes no command and succeeds. A PASSWORD is kept here for the
    // session and makes none (D9-5). A refusal is emitted as `refused` and returned.
    core::Status commitText(const QString& text);
    core::Status commitChoices(std::vector<int> indices);
    core::Status toggle(const core::WidgetRef& ref);
    // S9 T7 (D9-4, D9-14): a SCRIPT's values -- every field it changed -- as ONE command; a field no longer in the model
    // is left out, and so is one whose value and text are already what it holds. Nothing to change makes no command
    // and succeeds. Since T8 each carries the text its format script gave (`display`).
    core::Status commitScriptValues(std::vector<core::FieldValueChange> changes);
    // S9 T8: the commit of `id` the window took is answered -- committed or refused: the overlay stops drawing its
    // pending value (`valueSettled`).
    void settle(const core::FieldId& id);
    bool isPending(const core::FieldId& id) const { return pending_.count(id) != 0; }
    std::size_t pendingCount() const noexcept { return pending_.size(); }
    // What the focused field holds for its editor: a password's session text, else its own text of its value.
    QString editorText() const;
    QString passwordText(const core::FieldId& id) const;
    std::size_t passwordCount() const noexcept { return passwords_.size(); }

    // ---- D9-8 ----------------------------------------------------------------------------------------------------
    // The document moved to `revision`: every field whose value or text changed is drawn by the overlay until each
    // pane shows its page at that revision. Drops a focus the model no longer holds.
    void modelChanged(core::Revision revision);
    std::size_t waitingCount() const noexcept { return waiting_.size(); }

    // Paints the highlight, the required borders, the focus rectangle, the values the page does not show yet and the
    // passwords' bullets, over the tiles of the pane `view` belongs to. `editorShown`: the focused widget is covered by
    // this pane's editor, which draws its own value.
    void paint(QPainter& painter, const Viewport& view, const PageShows& shows, bool editorShown) const;

    // What the last paint drew as a value -- a value waiting for its page, or a password's bullets: what a case asserts
    // rather than a screenshot.
    struct Drawn {
        core::FieldId id;
        int widget = 0;
        QString text;
        bool operator==(const Drawn&) const = default;
    };
    const std::vector<Drawn>& lastDrawn() const noexcept { return lastDrawn_; }
    // How many field widgets the last paint highlighted, and how many it bordered as required.
    int lastHighlighted() const noexcept { return lastHighlighted_; }
    int lastRequiredBordered() const noexcept { return lastRequired_; }
    bool lastFocusRectDrawn() const noexcept { return lastFocusRect_; }

    // The tooltip for the focused field (`Ctrl+Shift+K`) or for `ref`: its `/TU`, else its full name.
    QString tooltipFor(const core::WidgetRef& ref) const;

signals:
    void changed();                 // repaint every pane
    // The keyboard is about to leave the focused widget -- emitted while `focused()` is still the old one, so the pane
    // holding its editor commits what was typed there before the focus moves to another pane or field.
    void aboutToMoveFocus();
    void focusChanged();            // another widget, or none, has the keyboard
    void refused(const core::Error& why);
    void richTextDropped(const QString& fieldName);   // D9-12: a rich-text field filled as plain text
    void committedText(const core::FormField& field, const QString& text);   // D9-11: what auto-complete may record
    // S9 T8: a commit the window took was answered: an editor still on the field opens on what it now holds.
    void valueSettled(const core::FieldId& id);
    // S9 T7: a push button was pressed with `Space`. What it runs (its Mouse Up and activation actions) is the window's:
    // the overlay neither holds nor runs a script. A CLICK is `widgetTriggered`'s since T9.
    void buttonPressed(const core::WidgetRef& ref);
    // S9 T9 (D9-20): a widget's trigger -- `E`, `X`, `D`, `U` or `A` -- for the window to run its actions.
    void widgetTriggered(const core::WidgetRef& ref, const QString& trigger);

private:
    core::Status run(std::size_t field, core::FieldValue value);
    // The commit through the window when it takes it (`committer_`); nullopt when the overlay commits itself.
    std::optional<core::Status> offer(std::size_t field, const core::FieldValue& value, const QString& shown);
    QString shownKey(const core::FormField& field) const;
    void snapshot();

    const core::FormModel* forms_ = nullptr;
    Runner runner_;
    core::FormModel::StructureOrder structure_;
    Suggestions suggestions_;
    Committer committer_;
    Keystroker keystroker_;
    Display display_;
    std::optional<core::WidgetRef> focused_;
    std::optional<core::WidgetRef> hovered_;   // S9 T9
    std::optional<core::WidgetRef> pressed_;   // S9 T9
    const void* host_ = nullptr;
    core::Revision revision_;
    std::map<core::FieldId, QString> passwords_;   // D9-5: this session's, never written
    std::map<core::FieldId, QString> shown_;       // each field's value and text at `revision_`
    std::map<core::FieldId, core::Revision> waiting_;   // D9-8: drawn until each pane shows its page at the revision
    std::map<core::FieldId, QString> pending_;          // S9 T8: committed to the window, its scripts not yet answered
    mutable std::vector<Drawn> lastDrawn_;
    mutable int lastHighlighted_ = 0;
    mutable int lastRequired_ = 0;
    mutable bool lastFocusRect_ = false;
};

// ---------------------------------------------------------------------------------------------------------------------
// THE ONE EDITOR -- a frameless holder over the focused widget, with the Qt editor the field's kind needs inside it.
// ---------------------------------------------------------------------------------------------------------------------
class FormFieldEditor : public QWidget {
    Q_OBJECT

public:
    enum class Kind { Line, Lines, Combo, List };

    // An editor for `field`, or null for a kind with none (a check box, a radio button, a push button). `initial` is
    // what it opens on (`FormOverlay::editorText`); `suggestions` what auto-complete offers (D9-11).
    static FormFieldEditor* create(const core::FormField& field, const QString& initial, const QStringList& suggestions,
                                   QWidget* parent);
    ~FormFieldEditor() override;

    Kind kind() const noexcept { return kind_; }
    bool isPassword() const noexcept { return password_; }
    QWidget* editor() const noexcept { return editor_; }

    // What it holds now: the text (Line, Lines, Combo), the chosen options' indices (List).
    QString text() const;
    std::vector<int> choices() const;
    // Whether it differs from what it opened on (or was last given by `reset`).
    bool isChanged() const;
    // Back to what it opened on (`Esc`), or to `text` -- the committed value -- after a commit.
    void reset();
    void reset(const QString& text, const std::vector<int>& choices);

    // `F2`: the caret to the end of the text, nothing selected -- or the combo's list opened.
    void beginEdit();
    // `Ctrl+Enter` in a multiline field. False for any other kind.
    bool insertNewLine();
    // `Space` on a combo box (its list opened) or a list box (the current row chosen or not). False for others.
    bool pressSpace();
    // The keyboard to the editor, selecting its text as Tab into a field does.
    void takeFocus(bool selectAll);
    // The rectangle on the page, in the parent's coordinates, and the field's text size there.
    void place(const QRect& rect, double fontPixels);
    QStringList completions() const;

    // Whether a pop-up of the editor's own -- a combo's list, a completer's -- is open, and owns the keys.
    bool popupOpen() const;

    // S9 T8: every keystroke into a line (or an editable combo's line) offered to `filter` before it is taken --
    // refused, the text stays as it was. Not for a password (D9-5: what is typed there reaches nothing) nor several
    // lines, whose keystrokes are checked at the commit only (`event.willCommit`).
    using Filter = std::function<FormOverlay::KeystrokeVerdict(const FormOverlay::Keystroke&, FormOverlay::Later)>;
    void setKeystrokeFilter(Filter filter);

signals:
    // A choice made where the field asks to commit on every change (`/Ff CommitOnSelChange`).
    void selectionCommitted();
    // The keyboard went somewhere outside the editor and outside its pop-ups -- the person left the field.
    void left();
    // `Tab` (forward) or `Shift+Tab` pressed in the editor, no pop-up open: the pane moves through the form. Taken HERE,
    // not from Qt's focus chain, because Qt also walks the chain when a focused widget is hidden -- and a walk that
    // was not a key press must not move the person to another field.
    void tabbed(bool forward);

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    FormFieldEditor(Kind kind, QWidget* parent);
    void watch(QWidget* widget);

    Kind kind_ = Kind::Line;
    bool password_ = false;
    QWidget* editor_ = nullptr;
    QString initialText_;
    std::vector<int> initialChoices_;
    Filter filter_;
};

} // namespace rawpage::ui

#endif // RAWPAGE_UI_VIEWER_FORMOVERLAY_H
