// The application frame.
//
// ---------------------------------------------------------------------------------------------
// WHAT THIS CLASS IS ALLOWED TO KNOW.
//
// It receives `app::Services` -- interfaces only -- and it holds NO document logic. Every command
// it offers resolves to an `ActionId` and goes through `ActionRegistry::dispatch`; nothing here is
// wired straight from a widget to a behaviour, because the headless batch runner (flow K, Stage 14)
// has to be able to reach every feature and it has no widgets to click.
//
// WHAT IT DOES NOT HAVE YET, and where each arrives. Saying so here is cheaper than a reader
// searching for a ribbon that is not missing so much as not yet built:
//
//   * a real page surface, which is Stage 2 -- a document tab is a stub under decision D1-2.
//
// Chord input arrived at T13 and is `ui/shell/ShortcutBinder`, one per window: it computes the
// §8 context from the focus chain, resolves the chord through `KeyBindingStore`, and dispatches
// through the same `ActionRegistry` call the ribbon makes. NOTHING here sets a `QAction`
// shortcut -- see `ShortcutBinder.h` for why Qt's own shortcut system cannot express §8's
// per-context bindings, and `showEvent` for the check that keeps it that way.
//
// ---------------------------------------------------------------------------------------------
// THERE CAN BE MORE THAN ONE OF THESE, AND THE ACTION LAYER HAD TO LEARN THAT AT T12.
//
// Tearing a tab out makes a second `MainWindow`, and `ActionRegistry` is one object shared by all
// of them: registration is not idempotent (property 3), so a second window cannot register
// `view.toggleSidebar` again -- and if the first window's handler had captured `this`, every window
// in the application would go on toggling the FIRST window's sidebar, including after that window
// was closed and its handler left pointing at freed memory.
//
// So the handlers below capture nothing. Each resolves `MainWindow::activeShell()` at DISPATCH time
// and acts on that window. Registration happens once per registry, whichever window gets there
// first, and every window afterwards finds the commands already present and leaves them alone.
// This is what makes a Global command mean "do it to the window I am looking at", which is what a
// Global command has always meant.
//
// The central widget is an explicit placeholder that says which of those is which. An empty grey
// rectangle reads as a broken build; a surface that names what is missing reads as a stage.
// ---------------------------------------------------------------------------------------------

#ifndef RAWPAGE_UI_SHELL_MAINWINDOW_H
#define RAWPAGE_UI_SHELL_MAINWINDOW_H

#include "app/Services.h"
#include "core/backend.h"
#include "core/cmd/RecoveryJournal.h"
#include "core/doc/Annotation.h"
#include "core/doc/Fdf.h"
#include "core/doc/LinkActions.h"
#include "core/doc/SaveCoordinator.h"
#include "core/text/SearchEngine.h"
#include "core/text/ComparisonReport.h"
#include "ui/dialogs/CompareDialog.h"
#include "ui/dialogs/CustomStampDialog.h"
#include "ui/dialogs/DocumentPropertiesDialog.h"
#include "ui/dialogs/ExchangeReportDialog.h"
#include "ui/dialogs/HeaderFooterDialog.h"
#include "ui/dialogs/WatermarkDialog.h"
#include "core/doc/Assembly.h"
#include "core/doc/Imposition.h"
#include "ui/dialogs/BookmarkDialogs.h"
#include "ui/dialogs/MergeDialog.h"
#include "ui/dialogs/ConformanceCopyDialog.h"
#include "ui/dialogs/ExportDialog.h"
#include "ui/dialogs/TextExportDialog.h"   // S8 T14
#include "ui/dialogs/ExportProgressDialog.h"   // S8 guide I-60
#include "core/export/ExportRunner.h"
#include "ui/dialogs/PrintDialog.h"   // S8 T13
#include "ui/dialogs/CommentSummaryDialog.h"   // S8 T17
#include "core/doc/CommentSummary.h"           // S8 T17
#include "ui/print/PagePrinter.h"     // S8 T13
#include "ui/dialogs/ConformanceReportDialog.h"
#include "ui/dialogs/OptimizerDialog.h"
#include "ui/dialogs/PageOpsDialogs.h"
#include "ui/dialogs/RotatePagesDialog.h"
#include "ui/dialogs/UnsavedChangesDialog.h"

#include <QImage>
#include <QMainWindow>
#include <QPoint>
#include <QPointer>
#include <QStringList>

#include <atomic>
#include <functional>
#include <memory>
#include <optional>
#include <vector>

class QCloseEvent;
class QStackedWidget;
class QToolButton;
class QVBoxLayout;

namespace rawpage::core {
class SplitRunner;
class PageWorkRunner;
class MergeRunner;
class CopyRunner;
}

namespace rawpage::ui {

class ActionFactory;
class DocumentTabBar;
class DocumentWindow;
class FlattenDialog;
class FullScreenController;
class AnnotationOverlay;
class BookmarksPane;
class AttachmentsPane;
class CommentsPane;
class CommentMigration;
class ComparisonView;
class DeferredMimeData;
class DestinationsPane;
class LayersPane;
class TagsPane;
class FieldsPane;
class LogPane;
class MeasurementScaleDialog;
class SearchPane;
class SoundPlayer;
class StampPalettePane;
class ThumbnailsPane;
class MessageBar;
class PageView;
class PreferencesDialog;
class QuickAccessToolbar;
class Ribbon;
class ShortcutBinder;
class SidebarDock;
class StatusBar;
class ThemeManager;
class ToolFinder;

class MainWindow : public QMainWindow {
    Q_OBJECT

public:
    explicit MainWindow(const app::Services& services, QWidget* parent = nullptr);
    ~MainWindow() override;

    // Flow B's landing point: a file list from the command line, or forwarded by a secondary
    // instance over `platform::ISingleInstanceBus`.
    //
    // DECISION D1-2 GOVERNS THIS FUNCTION. It checks that a path EXISTS and ends in `.pdf`, and it
    // does not read a single byte of the file. Deciding whether bytes are a PDF is
    // `IDocumentBackend`'s job at Stage 2, and pre-empting that boundary inside `ui/` is precisely
    // the violation this architecture exists to prevent -- guide case A-58 checks for it.
    void openFiles(const QStringList& paths);

    // ---------------------------------------------------------------------------------------
    // Documents -- S1 T12, and a real one since S2 T13: a handle, a page tree and a `PageView`.
    // ---------------------------------------------------------------------------------------
    // Adds a tab for a document the BACKEND HAS ALREADY OPENED, or focuses the one that already
    // has this path. The tab takes ownership of the handle and closes it (see `DocumentWindow`),
    // which is why the open happens in `openFiles()` and the handle is passed in rather than
    // acquired here: a function that both opened and might discard would have to close on one of
    // its two paths, and that is the leak.
    //
    // The same document twice in one window is not a feature anyone asked for, and the path is the
    // identity until `DocumentId` arrives with the rest of `core/doc/` at Stage 3.
    DocumentWindow* openDocument(const QString& absolutePath, core::DocumentHandle handle);

    int             documentCount() const;
    DocumentWindow* documentAt(int index) const;
    DocumentWindow* currentDocument() const;
    int             indexOfPath(const QString& absolutePath) const;

    void activateDocument(int index);

    // CLOSING A DIRTY DOCUMENT NEEDS A DISPOSITION (Stage 3 T10, D3-14). With none given, the user is
    // asked; where there is nobody to ask (convention 16) the close is REFUSED with `Unavailable` and the
    // document stays open and dirty -- never closed with its changes silently dropped, never blocked on a
    // dialog nobody can see. Cancel refuses with `Cancelled`; Discard removes the recovery directory and
    // closes; Save closes only once the save -- or the Save-As it turned into -- succeeded. A clean
    // document closes without a question, whatever is passed.
    core::Status closeDocument(int index, std::optional<CloseDisposition> disposition = std::nullopt);

    // Every document, first to last, STOPPING at the first refusal -- a Cancel on the second of three
    // leaves the second and the third open.
    core::Status closeAllDocuments();

    // ---------------------------------------------------------------------------------------
    // Recovery -- Stage 3 T11 (D3-11). `app/RecoveryPrompt` discovers and asks; this acts on one answer.
    // ---------------------------------------------------------------------------------------
    // Opens the candidate's source through the backend and replays its journal into a new tab: under the
    // source's own path when the source is still the file the changes were made to, and otherwise into an
    // UNTITLED document whose source is never written. The tab says what happened in a `Recovered` banner --
    // the steps restored, the step *k* that could not be and why, a last change that was still being made.
    // Once the document holds its steps the crashed session's directory is removed; a refusal -- a damaged
    // journal, a source that is gone, a journal that cannot be replayed at all, the same file already open
    // here -- opens nothing and KEEPS it, so nothing is lost by a recovery that did not happen.
    core::Result<DocumentWindow*> recoverDocument(const core::RecoveryCandidate& candidate);

    // ---------------------------------------------------------------------------------------
    // Mutation and save -- Stage 3 T10.
    // ---------------------------------------------------------------------------------------
    // Runs a Rotate Pages choice through the document's journal: one command, or one group (D3-13).
    core::Status rotatePages(DocumentWindow* document, const RotatePagesDialog::Choice& choice);

    // ---------------------------------------------------------------------------------------
    // NEW DOCUMENTS -- Stage 7 T7 (`Stage7-Assembly-Plan.md` D7-5, D7-30). Neither is a command.
    // ---------------------------------------------------------------------------------------
    // EXTRACT: the choice's pages of the document in front, as it stands, through the backend's snapshot -- as ONE
    // new document opened as an untitled tab (`DocumentWindow::Assembled`), or one file per page written into the
    // choice's folder (never over a file there: a name it holds refuses the whole extract before anything is written).
    // *Delete the extracted pages* runs ONE `DeletePagesCommand` through the document's journal -- one undo step -- and
    // only once the new document is made and verified (for files, written and read back): a refusal anywhere before
    // it leaves this document untouched. What happened, or why not, is said on the status bar.
    core::Status extractPages(DocumentWindow* document, const ExtractPagesDialog::Choice& choice);
    // SPLIT: the choice's rule over the document in front, through `core::SplitRunner` -- the files written into the
    // choice's folder, named from the document's own name. A rule with engine facts to read (blank pages) or text to
    // search (a pattern) finishes later, from the pumps; the outcome is said on the status bar either way. A second
    // split while one runs is refused; closing the document cancels it.
    core::Status splitDocument(DocumentWindow* document, const SplitDocumentDialog::Choice& choice);
    // Whether a split started here is still gathering its facts.
    bool isSplitting() const;

    // MERGE -- Stage 7 T10 (`Stage7-Assembly-Plan.md` D7-16, D7-33; `ui/shell/MainWindowMerge.cpp`). The choice's files
    // merged by `core::MergeRunner` OFF the UI thread, a progress window whose Cancel stops it, and the result opened
    // as an untitled tab, read-only until Saved As (D7-30(b), as an extract's -- the user's choice at T10). What was
    // skipped, renamed or merged is said on the status bar and, where a person can read it, in a report. Refused while
    // a merge runs (`error.merge.busy`).
    core::Status mergeDocuments(const MergeDialog::Choice& choice);
    bool isMerging() const;
    void cancelMerge();

    // ---------------------------------------------------------------------------------------
    // THE BOOKMARKS' EDITS -- Stage 7 T11 (`Stage7-Assembly-Plan.md` D7-10, D7-11). `ui/shell/MainWindowBookmarks.cpp`.
    // ---------------------------------------------------------------------------------------
    // The Bookmarks pane handed `document`'s outline: the model's -- editable when the document is and the outline's two
    // readings agree -- or, for a tab with no journal, the backend's, read-only.
    void updateBookmarksPane(DocumentWindow* document);
    // EVERY BOOKMARK COMMAND A SURFACE RUNS GOES THROUGH HERE: what it did or why not on the status bar, and the pane
    // handed the model again with `select` selected.
    core::Status runBookmarkCommand(DocumentWindow* document, std::unique_ptr<core::Command> command,
                                    const core::OutlineItemId& select = {});
    // What *the current view* means as a destination: the page in front, the view's top-left on it, the zoom.
    std::optional<core::Destination> currentViewDestination(const DocumentWindow& document) const;
    // `Ctrl+B`: a bookmark to the current view after the selected one, titled by the text selected -- and, from the
    // pane, its title opened for typing when there was none.
    core::Status newBookmark(DocumentWindow* document, bool renameAfter);
    // A DOUBLE-CLICK on the bookmark `id` (`Stage7-Assembly-Plan.md` D7-40): it goes to `destination` -- unless it is the
    // bookmark the last double-click in this document went to, no other bookmark selected since, and going there again
    // moves the view not at all; then it RENAMES (the pane's editor, as `F2`), where the outline may be edited.
    void bookmarkDoubleClicked(const core::OutlineItemId& id, const core::Destination& destination);
    // The generators (`core::OutlineGenerator`): every page read on the render thread, then ONE `GenerateBookmarksCommand`
    // from the pump -- refused if a command ran meanwhile, or another page run is going.
    core::Status generateBookmarks(DocumentWindow* document, const core::OutlineGeneratorOptions& options);
    // A bookmark file read into ONE `GenerateBookmarksCommand` at the end of the tree; the tree written to one.
    core::Status importBookmarks(DocumentWindow* document, const QString& path);

    // ---------------------------------------------------------------------------------------
    // LINKS AND NAMED DESTINATIONS -- Stage 7 T12 (`Stage7-Assembly-Plan.md` D7-12, D7-35). `ui/shell/MainWindowLinks.cpp`.
    // ---------------------------------------------------------------------------------------
    // The Destinations pane handed `document`'s table: the model's where the tab has a journal, else the backend's.
    void updateDestinationsPane(DocumentWindow* document);

    // ---------------------------------------------------------------------------------------
    // LAYERS -- Stage 7 T17 (`Stage7-Assembly-Plan.md` D7-9). `ui/shell/MainWindowLayers.cpp`.
    // ---------------------------------------------------------------------------------------
    // The Layers pane handed `document`'s tree and what its screen hides.
    void updateLayersPane(DocumentWindow* document);
    // EVERY LAYER COMMAND A SURFACE RUNS GOES THROUGH HERE: what it did or why not on the status bar.
    core::Status runLayerCommand(DocumentWindow* document, std::unique_ptr<core::Command> command);
    // A layer shown or hidden on `document`'s screen -- VIEW STATE, no command -- and why not, on the status bar.
    core::Status setLayerShown(DocumentWindow* document, const core::LayerId& id, bool shown);

    // ---------------------------------------------------------------------------------------
    // TAGS -- Stage 7 T18 (`Stage7-Assembly-Plan.md` D7-10, D7-48). `ui/shell/MainWindowTags.cpp`.
    // ---------------------------------------------------------------------------------------
    // The Tags pane handed `document`'s tree.
    void updateTagsPane(DocumentWindow* document);
    // ---------------------------------------------------------------------------------------
    // FORMS -- Stage 9 T6 (`Stage9-Forms-Plan.md` D9-9, D9-10). `ui/shell/MainWindowForms.cpp`.
    // ---------------------------------------------------------------------------------------
    // The Fields pane handed `document`'s fields, the field with the keyboard current in it.
    void updateFieldsPane(DocumentWindow* document);
    // A Fields pane row activated: the field given the keyboard on the page in front, its page brought into view.
    void focusFieldFromPane(const core::FieldId& id);
    // The form's message bar (D9-10): a form to fill, with *Highlight Fields*, or why it cannot be filled (D9-2).
    void showFormBar(DocumentWindow* document);
    void showScriptBar(DocumentWindow* document);   // S9 T7 (D9-14): what a form's script was refused
    void showCalculationBar(DocumentWindow* document);   // S9 T8 (D9-18): what the form's calculations do wrong
    // S9 T9 (D9-20, `ui/shell/MainWindowFormActions.cpp`): an action step a form's widget ran that is the shell's -- a
    // destination or a web address followed as a link's is (`followAction`), a menu command run by
    // `core/forms/NamedActions.def`, a submit's data offered to save and NOTHING SENT (`submitForm`), every other kind
    // said, not run. `where` names the field. What each did is `lastFormActions()`.
    void takeFormAction(DocumentWindow* document, const core::FieldAction& action, const QString& where);
    core::Status submitForm(DocumentWindow* document, const core::FieldAction& action);
    // `form.reset` with a user: which fields (`ResetFormDialog`), every one ticked; else every field. One command.
    core::Status resetFormFields(DocumentWindow* document);
    struct FormActionTaken {
        QString type;      // `/S`
        QString outcome;   // followed, navigated, ran:<action>, saved:<path>, missing:<n>, declined, reported, refused:<key>
        bool operator==(const FormActionTaken&) const = default;
    };
    const std::vector<FormActionTaken>& lastFormActions() const noexcept { return lastFormActions_; }
    // A case's answer to a submit's save, in place of the box and the file dialog: the path to write, or none to cancel.
    static void setSubmitAnswerForTesting(std::function<std::optional<QString>(const QString& proposed)> answer);
    // EVERY TAG COMMAND A SURFACE RUNS GOES THROUGH HERE: what it did or why not on the status bar.
    core::Status runTagCommand(DocumentWindow* document, std::unique_ptr<core::Command> command);
    // The tag tree of `document` written to `path` (D7-25), and what was written or why not on the status bar.
    core::Status exportTags(DocumentWindow* document, const QString& path, core::TagExportFormat format);
    // EVERY LINK AND DESTINATION COMMAND A SURFACE RUNS GOES THROUGH HERE: what it did or why not on the status bar.
    core::Status runLinkCommand(DocumentWindow* document, std::unique_ptr<core::Command> command);
    // The Link tool's rectangle -- asked where it goes (`LinkPropertiesDialog`), then ONE `AddAnnotationCommand`.
    core::Status createLinkFromBox(DocumentWindow* document, int page, core::PdfRect box);
    // `link.create` with text selected: one link per line of it, asked once, one command.
    core::Status createLinksFromSelection(DocumentWindow* document);
    // `link.edit`: the selected link's target, border and highlight -- one `EditAnnotationCommand`.
    core::Status editLink(DocumentWindow* document);
    // A link clicked with the Hand tool, or `Enter` on a selected one: `core::followLink`'s step, asked where it opens
    // anything (`LinkOpenDialog`) and handed over. What it decided is `lastLinkFollow()`.
    core::Status followLink(DocumentWindow* document, const core::AnnotationId& id);
    // What `followLink` does with a link's action -- and, since S9 T9, a form button's GoTo, GoToR and URI.
    core::Status followAction(DocumentWindow* document, const core::OutlineAction& action);
    // `link.autoDetect`: every page's text read on the render thread, then ONE `AddAnnotationCommand` of the addresses no
    // link covers -- refused if a command ran meanwhile, or another page run is going.
    core::Status autoDetectLinks(DocumentWindow* document);
    // `link.verify`: every broken link in words (`core::verifyLinks`), on the status bar and in the report.
    QStringList verifyLinks(DocumentWindow* document);
    // What a case reads back.
    const std::optional<core::LinkFollow>& lastLinkFollow() const noexcept { return lastLinkFollow_; }
    const QStringList& lastLinkReport() const noexcept { return lastLinkReport_; }
    core::Status exportBookmarks(DocumentWindow* document, const QString& path, core::OutlineFormat format);
    // D7-11: the contents page, ONE `InsertPagesCommand` before the first page, through `runPageCommand`.
    core::Status insertTableOfContents(DocumentWindow* document);

    // ---------------------------------------------------------------------------------------
    // THE THUMBNAILS PANE'S EDITS -- Stage 7 T8 (`Stage7-Assembly-Plan.md` D7-13, D7-20). `ui/shell/MainWindowPages.cpp`.
    // ---------------------------------------------------------------------------------------
    // THE PAGES A COMMAND MEANS: the thumbnails' set when the pane shows `document`, else the page the view counts as
    // current. One reading, for every page action and every dialog's starting range.
    std::vector<int> selectedPagesOf(const DocumentWindow& document) const;
    // EVERY PAGE COMMAND A SURFACE RUNS GOES THROUGH HERE: before the first on a document that carries a signature, the
    // message bar says what a change will mean to a signature validator (D7-20, once per document) and the command
    // runs; what it did to references (D7-2, `PageCommandReport`) or why it was refused is said on the status bar.
    core::Status runPageCommand(DocumentWindow* document, std::unique_ptr<core::Command> command);
    // `Delete`: the pages, one `DeletePagesCommand`. `Alt+Up` / `Alt+Down`: the set one place earlier or later, one
    // `MovePagesCommand`. `Ctrl+Shift+D`: one `DuplicatePagesCommand`.
    core::Status deletePages(DocumentWindow* document, const std::vector<int>& pages);
    core::Status stepPages(DocumentWindow* document, const std::vector<int>& pages, int step);
    core::Status duplicatePages(DocumentWindow* document, const std::vector<int>& pages);
    // A DRAG: `pages` dropped before page `insertionIndex` of the same document -- one move, or nothing where they
    // already are -- or `source`'s pages dropped into `document` from another window: copied out of `source` as it stands
    // (`AssemblySource::copy`) and inserted, one `InsertPagesCommand`, `source` unchanged.
    core::Status movePagesTo(DocumentWindow* document, const std::vector<int>& pages, int insertionIndex);
    core::Status dropPages(DocumentWindow* document, core::DocumentHandle source, const std::vector<int>& pages, int insertionIndex);
    // S8 T19 (D8-31): what a drag of `document`'s thumbnails offers OUTSIDE the pane, added to `offered` DEFERRED -- made the
    // first time a target asks: `core::kPagesMimeType`, the bytes `copyPages` puts on the clipboard; and `text/uri-list`,
    // a PDF of the pages (`AssemblySource::write`, verified, `page.extract`'s name) in a folder of its own in this
    // session's folder (`Services::attachmentRoot`, emptied at a clean quit) -- not offered with no session folder, nor
    // for a document that does not permit copying (D8-25: dragging out is held to it; copying pages between documents is
    // not). Nothing in the document changes, whatever a target does with either.
    void outgoingPages(DeferredMimeData& offered, core::DocumentHandle document, const std::vector<int>& pages);
    // COPY, CUT, PASTE PAGES (D7-13): the copied graph on the system clipboard under `core::kPagesMimeType`; a cut is
    // that and ONE `DeletePagesCommand`; a paste inserts the clipboard's pages AFTER the set's last page -- from this
    // process or another.
    core::Status copyPages(DocumentWindow* document, const std::vector<int>& pages);
    core::Status cutPages(DocumentWindow* document, const std::vector<int>& pages);
    core::Status pastePages(DocumentWindow* document, int at);
    // The page count the clipboard holds under `core::kPagesMimeType`, 0 when it holds none.
    static int clipboardPageCount();
    // The insert, delete and replace dialogs' answers, as commands.
    core::Status insertPages(DocumentWindow* document, const InsertPagesDialog::Choice& choice);
    core::Status replacePages(DocumentWindow* document, const ReplacePagesDialog::Choice& choice);

    // ---------------------------------------------------------------------------------------
    // BOXES, CROP, RESIZE, RENUMBER, THUMBNAILS -- Stage 7 T9 (`Stage7-Assembly-Plan.md` D7-15, D7-32).
    // `ui/shell/MainWindowPages.cpp`, through `runPageCommand` like every page command.
    // ---------------------------------------------------------------------------------------
    // The Crop Pages dialog's answer as ONE `CropPagesCommand`: each page's box inset from ITS OWN MediaBox, removed, or
    // -- *remove white margins* -- its content box padded, which the ENGINE measures page by page on the render thread
    // (`core::PageWorkRunner`), so the command runs later, from the pump; a page with no content keeps its box.
    core::Status cropPages(DocumentWindow* document, const CropPagesDialog::Choice& choice);
    // The Crop tool's box on page `page`: the dialog with the box filled in, or with nobody to ask, ONE crop of that page.
    core::Status cropToBox(DocumentWindow* document, int page, core::PdfRect box);
    core::Status resizePages(DocumentWindow* document, const ResizePagesDialog::Choice& choice);
    core::Status renumberPages(DocumentWindow* document, const RenumberPagesDialog::Choice& choice);
    // `page.embedThumbnails`: every page drawn at `core::kThumbnailEdge` on the render thread, then ONE
    // `SetEmbeddedThumbnailsCommand`; `page.removeThumbnails`: one taking every page's away.
    core::Status embedThumbnails(DocumentWindow* document);
    core::Status removeThumbnails(DocumentWindow* document);
    // Whether a white-margin crop or a thumbnail embedding started here is still drawing its pages.
    bool isMeasuringPages() const;

    // ---------------------------------------------------------------------------------------
    // Stage 7 T14 (D7-7, D7-14, D7-44) -- `ui/shell/MainWindowDecorate.cpp`. A header and footer added or, with `replace`,
    // updated -- every RawPage header and footer taken off first, in the same step -- and removed; Bates numbers across
    // the open documents chosen, ONE command per document, each in its own journal, and the run's report.
    core::Status applyHeaderFooter(DocumentWindow* document, const core::HeaderFooterSpec& spec, bool replace);
    core::Status removeDecorations(DocumentWindow* document, core::DecorationKind kind);
    std::vector<BatesReportLine> applyBates(const std::vector<DocumentWindow*>& order, const core::HeaderFooterSpec& spec);
    // The fields a command made now is fixed with: the date and time, the document's file name and path.
    core::FieldValues fieldValuesOf(const DocumentWindow& document) const;
    // The last header and footer applied in this session, which *Update* starts from; and the last Bates run's report.
    const std::optional<core::HeaderFooterSpec>& lastHeaderFooter() const noexcept { return lastHeaderFooter_; }
    const QString& lastBatesReport() const noexcept { return lastBatesReport_; }

    // Stage 7 T15 (D7-45) -- `ui/shell/MainWindowDecorate.cpp`. A watermark added, or -- with `replace` naming the ones
    // chosen -- an update of them in one step; watermarks removed, the ones chosen or (none named) every one; and the
    // watermarks the document lists now, which *Update* and *Remove* choose from.
    core::Status applyWatermark(DocumentWindow* document, const core::WatermarkSpec& spec, const std::vector<QString>& replace);
    core::Status removeWatermarks(DocumentWindow* document, const std::vector<QString>& ids);
    std::vector<core::DecorationEntry> watermarksOf(const DocumentWindow& document) const;
    WatermarkDialog::PageReader watermarkPageReader();
    // The last watermark added in this session, which *Add* starts from.
    const std::optional<core::WatermarkSpec>& lastWatermark() const noexcept { return lastWatermark_; }

    // Stage 7 T16 (D7-8, D7-46) -- `ui/shell/MainWindowImpose.cpp`. The document in front, as it stands, imposed by `spec`
    // and opened as an untitled tab (Q1) -- no command, nothing journalled; the status bar says how many pages went on how
    // many sheets, and how many annotations are not drawn. The words its sheet labels use, from the catalog.
    core::Status imposeDocument(DocumentWindow* document, const core::ImpositionSpec& spec);
    core::ImpositionText impositionTextFor(const DocumentWindow& document) const;
    // The last imposition made in this session, which *Booklet* and *N-up* start from.
    const std::optional<core::ImpositionSpec>& lastImposition() const noexcept { return lastImposition_; }

    // Save in place, through `SaveCoordinator`. A document that must be saved as a new file -- repaired,
    // changed on disk since it was opened, or refused by the file system (read-only, held by another
    // process, a directory that cannot hold the temporary file) -- first shows WHY, as a `SaveAsRequired`
    // banner, and then goes to `saveDocumentAs` (D3-6, D3-16; the last of the three since Stage 3 guide
    // I-15). A failure no other path could answer is a `SaveFailed` banner as well as the result.
    core::Status saveDocument(DocumentWindow* document);
    core::Status saveDocumentAs(DocumentWindow* document);
    // S7 T6 (D7-25): Save a Copy -- asked where as Save As asks, and the tab left where it was.
    core::Status saveDocumentACopy(DocumentWindow* document);

    // THE QUESTION BEFORE A REWRITE BREAKS A SIGNATURE (S7 T6, D7-25), and its parameterized twin for a headless case.
    // Asked by Save As, Save a Copy, and Save under `documents/saveMode = full`, with the signature count; with no
    // answer installed and nobody to ask, nothing is asked and the signatures are kept (convention 16).
    using SignedRewriteAnswer = std::function<core::SignedRewriteAnswer(int signatures)>;
    static void setSignedRewriteAnswerForTesting(SignedRewriteAnswer answer);

    // WHERE A SAVE AS GOES, and the parameterized twin a headless case drives (convention 16). The
    // answer is handed the path the dialog would propose -- the document's own, or for an untitled document
    // `DocumentWindow::suggestedSavePath()`; nothing means the user cancelled. `canAskSavePath()`
    // is false offscreen unless an answer is installed, and `file.saveAs` is then disabled.
    using SaveAsAnswer = std::function<std::optional<QString>(const QString& currentPath)>;
    static void setSaveAsAnswerForTesting(SaveAsAnswer answer);
    static bool canAskSavePath();
    // S7 T6: how a save of `document` writes -- `documents/saveMode`, and who answers for a signed document.
    core::SaveOptions saveOptionsFor(DocumentWindow* document);

    // `Ctrl+Tab` / `Ctrl+Shift+Tab` once T13 wires the chords. Wraps at both ends, which is what
    // every tab strip does and what makes the chord usable without looking.
    void stepDocument(int delta);

    // ---------------------------------------------------------------------------------------
    // Tear-off and re-dock -- the structural behaviour D1-2 exists to let us build now.
    // ---------------------------------------------------------------------------------------
    // Takes the document OUT without destroying it. The caller owns it until it is adopted, which
    // is what makes moving one between windows a move rather than a close and a re-open -- the tab
    // keeps its identity, and at Stage 2 it will keep its journal and its scroll position with it.
    DocumentWindow* releaseDocument(int index);
    void            adoptDocument(DocumentWindow* document, int index = -1);

    // Release into a brand-new window, positioned near where the drag ended. Returns it.
    MainWindow* detachDocument(int index, const QPoint& globalPos = QPoint());

    // A window emptied by a MOVE has done its job and goes (issue I-35). Called after a document is
    // adopted away by another window -- a tear-off drop, and since S4 T11 *Merge All Windows* --
    // and only then: a window emptied by a CLOSE stays, because the user is still standing in it.
    // **Only a window that owns itself can go**; the rule and its reason are at the definition, and
    // `ui/shell/WindowArranger` calls this rather than repeating it.
    void closeIfEmptied();

    // ---------------------------------------------------------------------------------------
    // A SECOND VIEW OF ONE DOCUMENT -- S4 T11, `window.new`, D4-13's exception.
    // ---------------------------------------------------------------------------------------
    // Opens the tab in front A SECOND TIME, through the backend, into a brand-new window whose tab
    // is a COMPANION of this one: its own `DocumentHandle` -- which two windows need, because each
    // runs the three-step close protocol -- and no journal, so there is one undo stack and one
    // Save for the file. `DocumentWindow`'s companion constructor argues both halves.
    //
    // Refused, with the reason, for a document that has no file of its own (an untitled recovered
    // one has nothing to re-open) or that the backend will not open a second time. **With no
    // document in front it opens an EMPTY window**, which is what `window.new` did from Stage 1 T12
    // to Stage 4 T10 and is still the right answer when there is nothing to make a view of.
    core::Result<MainWindow*> openSecondView();

    DocumentTabBar* documentTabs() const { return tabs_; }

    // ---------------------------------------------------------------------------------------
    // The window set -- T12.
    // ---------------------------------------------------------------------------------------
    // In creation order. `Ctrl+F6` walks it; a Global command dispatches into `activeShell()`.
    static const QList<MainWindow*>& shellWindows();

    // The window a Global command applies to: the last one activated, falling back to the last one
    // created. Never a window that has been destroyed -- the destructor takes it out of the set,
    // which is the whole reason the set exists rather than a raw `QApplication::activeWindow()`
    // cast, since that answers null whenever the application is in the background.
    static MainWindow* activeShell();

    static void stepWindow(int delta);

    // S4 T11 -- A2's named work (`Tech-Stack-Plan.md` §3.3, *A2 at Stage 4*). Tells every window
    // whether it is the one in front, which decides the lane its viewport queues in
    // (`ui/viewer/TilePresenter::setBackground`). Driven from `activeShell()` rather than from
    // `isActiveWindow()`, and the reason is the same one `raiseToForeground` records: under
    // `offscreen` the activation event never arrives, so a rule read from the platform would make
    // every window a background window and the headless suite could not judge the behaviour at all.
    //
    // WITH ONE WINDOW IT IS A NO-OP by construction: `activeShell()` is that window. So nothing in
    // the product changes until there are two, which is exactly when the measurement said it must.
    static void refreshWindowFocusState();

    // Called by the primary instance when a secondary hands off. Separate from `openFiles()`
    // because raising is a window operation and opening is not, and Stage 4's window set will need
    // to choose WHICH window to raise.
    void raiseToForeground();

    // WHAT A HANDOFF DOES: raise, THEN open. The order is the whole of this method (Stage 2 guide
    // issue I-30). Opening an encrypted file blocks inside a modal password prompt, so raising
    // AFTER the open left the prompt to be shown by a background process -- which Windows does not
    // bring forward -- and the window came up only once somebody had found the prompt and answered
    // it. A method rather than two lines in `app/main.cpp`'s listener so the order has a case.
    void openHandoff(const QStringList& files);

    // The window's keyboard. `activeContext()` is what attributes every dispatch -- a ribbon
    // click's as much as a chord's -- to the §8 context the focus is actually in.
    ShortcutBinder*     shortcutBinder() const { return shortcuts_.get(); }

    Ribbon*             ribbon() const { return ribbon_; }
    QuickAccessToolbar* quickAccessToolbar() const { return qat_; }
    ToolFinder*         toolFinder() const { return toolFinder_; }
    SidebarDock*        sidebar() const { return sidebar_; }

    // The log pane -- T14. Built with the window and HIDDEN, because a shell that opens with a
    // log pane showing is a shell that looks like it is in trouble. `pane.log` toggles it.
    LogPane*            logPane() const { return logPane_; }
    // S5 T9 (D5-13): Advanced Search, its own dock along the right; `Ctrl+Shift+F` shows it.
    SearchPane*         searchPane() const { return searchPane_; }

    // ---- STAMPS (S6 T10, D6-16) ---------------------------------------------------------------------
    // The stamp palette, its own dock along the right; `Ctrl+Alt+S` arms the stamp tool and shows it.
    StampPalettePane*   stampPalette() const { return stampPalette_; }
    void showStampPalette();
    // A custom stamp, as the dialog made it, added to the library -- marked a favourite when asked -- listed,
    // chosen and its tool armed. `error.stamps.noLibrary` in a window composed with none.
    core::Status addCustomStamp(const CustomStampDialog::Made& made);
    // Several at once, as the dialog makes them from several images (S6 guide I-43): each added, the palette
    // re-listed, and NONE chosen or armed unless there is exactly one. One the library refuses -- or whose category
    // is a built-in heading's name (I-42) -- is skipped, the rest made, and the first refusal returned.
    core::Status addCustomStamps(const std::vector<CustomStampDialog::Made>& made);
    // Stage 7 T13 (D7-36): a page stamp's PICTURE for the palette -- the library's page opened in the engine from its
    // bytes, drawn ONCE on the render thread (`core::PageWorkRunner`), kept beside the page (`ProfileStore::setPreview`)
    // and the palette re-listed; the page closed again. False, and nothing drawn, when the runner is busy or the page
    // does not open: the palette then shows a page glyph, and nothing draws the picture later (D7-36(e)).
    // `addCustomStamps` calls it for each page it adds.
    bool drawStampPicture(const QString& id);
    // D6-22's image half: `image` placed as an image stamp at the middle of what the tab in front shows -- ONE
    // command. What `edit.paste` does with an image on the clipboard.
    core::Status pasteImage(const QImage& image);
    // An Advanced Search result, shown: its file opened through `openFiles` -- or its tab brought forward,
    // so a file already open is not opened twice (guide A-87) -- and its hits shown in that tab's find bar,
    // this one current and revealed.
    void openSearchResult(const QString& path, const QString& pattern,
                          const std::vector<core::text::SearchHit>& hits, int current);

    // ---------------------------------------------------------------------------------------
    // THE COMPARISON -- S5 T13, D5-18. `compare.documents` asks `CompareDialog` and lands here.
    // ---------------------------------------------------------------------------------------
    // Writes the choice's four options to their settings -- the keys ARE the options (D5-14's rule) -- then
    // opens BOTH files through the backend, each a handle of the comparison's own (a file open in a tab is
    // opened again, as `window.new` does, so its journal is never reached), and shows a `ComparisonView`
    // owned by this window, replacing any comparison already open. A file the backend refuses opens nothing
    // and is said, with the engine's reason, on the status bar and the message bar.
    core::Result<ComparisonView*> compareDocuments(const CompareDialog::Choice& choice);
    // The open comparison, or null. One per window; it closes itself, and with this window.
    ComparisonView* comparison() const;

    // The document panes the sidebar hosts -- Stage 4 T5. ONE PER WINDOW, re-pointed at the tab in
    // front by `updateDocumentPanes()`; see the construction comment for why it is not one per
    // document. Null only before `buildCentralSurface()` has run.
    ThumbnailsPane*     thumbnailsPane() const { return thumbnails_; }

    // S4 T10 (D4-12). ONE per window, built with it, and the only thing that knows whether this
    // window is at level 1, level 2 or neither. Never null.
    FullScreenController* fullScreen() const noexcept { return fullScreen_.get(); }
    BookmarksPane*      bookmarksPane() const { return bookmarks_; }
    DestinationsPane*   destinationsPane() const { return destinations_; }
    LayersPane*         layersPane() const { return layers_; }   // S7 T17
    TagsPane*           tagsPane() const { return tags_; }       // S7 T18
    FieldsPane*         fieldsPane() const { return fields_; }   // S9 T6
    // S6 T9 (D6-12): the Comments pane, one per window like the others, over the store of the tab in front.
    CommentsPane*       commentsPane() const { return comments_; }

    // ---- ATTACHMENTS (S6 T11, D6-17) ------------------------------------------------------------------
    // The Attachments pane, in the sidebar; `Ctrl+Shift+A` (`pane.attachments`) shows it. Its four commands are
    // these, over the tab in front -- each reachable from the pane, the tool finder and a case alike.
    AttachmentsPane*    attachmentsPane() const { return attachments_; }
    // OPEN: an attached PDF in a tab of its own, from its bytes, read-only (no file written); an EXECUTABLE type
    // refused before anything is read or written (`core::isExecutableName`, the policy hook Stage 10's TrustPolicy
    // replaces); anything else ASKED FIRST, then written into this session's folder and handed to the shell.
    core::Status openAttachment(const core::AttachmentRef& attachment);
    // EXTRACT: where the person chooses, through the backend's write -- an executable too, which is saved, not run.
    core::Status extractAttachment(const core::AttachmentRef& attachment);
    // ADD: the file the person chooses (or `path`), attached to the document as a whole -- ONE command.
    core::Status addAttachment();
    core::Status addAttachmentFrom(const QString& path, const QString& description = {});
    // DELETE: a document's file by `DeleteAttachmentCommand`; a pushpin as the annotation it is, with its pop-up.
    core::Status deleteAttachment(const core::AttachmentRef& attachment);
    // What a headless case answers in place of the three questions (convention 16): which file to attach, where to
    // extract one, and whether to open a file that is not a PDF. An empty member asks the person -- or, with
    // nobody to ask, answers nothing.
    struct AttachmentAnswers {
        std::function<std::optional<QString>()> attachPath;
        std::function<std::optional<QString>(const QString& proposed)> extractPath;
        std::function<bool(const QString& name)> confirmOpen;
    };
    static void setAttachmentAnswersForTesting(AttachmentAnswers answers);

    // ---- DELETING A COMMENT ASKS FIRST (S6 guide I-32) ---------------------------------------------------
    // Every delete of comments -- the Comments pane's `Delete` and its menu's, *Delete All*, *Delete the Filtered
    // Comments*, and `Delete` on what the page has selected -- asks `question` and goes ahead only on a yes. Where
    // nobody can be asked and no answer is installed, each is DISABLED (convention 16); the pane's and the overlay's
    // own methods are the twins that ask nobody.
    bool confirmDelete(const QString& question);
    bool canAskToDelete() const;
    // What a case answers in the dialog's place, per window: given the question, whether to delete. Empty: asked.
    using DeleteAnswer = std::function<bool(const QString& question)>;
    void setDeleteAnswerForTesting(DeleteAnswer answer) { deleteAnswer_ = std::move(answer); }

    // ---- MEASUREMENT (S6 T12, D6-14) --------------------------------------------------------------------
    // The scale dialog asked -- from two lengths, or (`measuredPoints`) to CALIBRATE from a length measured on the
    // page -- and the three `measuring/*` keys written from what it chose. False when nothing was chosen.
    bool askMeasurementScale(std::optional<double> measuredPoints);
    // What a headless case answers in the dialog's place: it fills the fields as a person would and says whether it
    // pressed OK. Empty: the person is asked -- or, with nobody to ask, nothing is.
    using MeasurementScaleAnswer = std::function<bool(MeasurementScaleDialog&)>;
    static void setMeasurementScaleAnswerForTesting(MeasurementScaleAnswer answer);

    // ---- COMMENTS IN AND OUT (S6 T13, D6-20, D6-21, D6-22) -------------------------------------------------
    // Defined in `ui/shell/MainWindowExchange.cpp`. Each over the tab in front, each reachable from the ribbon, the tool
    // finder and a case alike, each a command where it changes the document -- and none asks a person where nobody can
    // be asked (convention 16).
    //
    // IMPORT: the FDF or XFDF chosen (or `path`), merged into the tab by `/NM` (`AnnotationStore::importFdf`) as ONE
    // `ImportAnnotationsCommand` -- the counts on the status bar, and the report shown when anything was not brought
    // over. A file the backend refuses imports nothing and is said, by key.
    core::Result<core::MergeResult> importComments();
    core::Result<core::MergeResult> importCommentsFrom(const QString& path);
    // EXPORT: what the Comments pane lists -- everything, unless the pane is filtered (D6-20's *export only the
    // filtered*) -- with each one's thread, to the file chosen, its format by its suffix, written by the backend.
    core::Status exportComments();
    core::Status exportCommentsTo(const QString& path);
    // MIGRATE: the older revision chosen (or `olderPath`) opened, both documents' text read and aligned off the UI
    // thread (`CommentMigration`), and what lands merged into the tab as ONE `ImportAnnotationsCommand`, the report
    // shown. Returns once the run has STARTED; `migrationFinished` says when it is done.
    core::Status migrateComments();
    core::Status migrateCommentsFrom(const QString& olderPath);
    CommentMigration* migration() const;
    // COPY, CUT, PASTE ANNOTATIONS (D6-22): the selected annotations -- with their pop-ups -- on the clipboard under
    // `kAnnotationsMimeType`, and their words as text; a cut is that and ONE `DeleteAnnotationCommand`; a paste adds them
    // to the page in front, where they were when the page is the size theirs was, else round the middle of what is
    // shown -- each a new `/NM`, everything else as copied -- as ONE `AddAnnotationCommand`.
    static constexpr const char* kAnnotationsMimeType = "application/x-rawpage-annotations";
    core::Status copyAnnotations();
    core::Status cutAnnotations();
    core::Status pasteAnnotations(const QByteArray& payload);
    // What the last import or migration reported, for a case; the dialog shows it where a person can see it.
    const std::optional<ExchangeReport>& lastExchangeReport() const noexcept { return lastExchangeReport_; }

    // ---- A SOUND COMMENT (S6 T14, D6-18) -- defined in `ui/shell/MainWindowAudio.cpp` ---------------------------
    // The recorder asked (`ui/viewer/AudioRecorder`) and what it recorded; the WAV `annot.attachAudio` is to read. Each
    // answers nothing where nobody can be asked (convention 16) or the person stopped short.
    std::optional<core::SoundData> askRecording();
    std::optional<QString> askSoundPath();
    // Sound `id` of the tab in front PLAYED -- its samples carried, or read from the document. Changes no byte.
    core::Status playSound(const core::AnnotationId& id);
    // The sound last handed to the player, its samples read -- for a case, where the player may have no device.
    const std::optional<core::SoundData>& lastPlayed() const noexcept { return lastPlayed_; }
    // What a headless case answers in place of the recorder and the WAV question. Empty: the person is asked.
    struct AudioAnswers {
        std::function<std::optional<core::SoundData>()> recording;
        std::function<std::optional<QString>()> soundPath;
    };
    static void setAudioAnswersForTesting(AudioAnswers answers);
    // What a headless case answers in place of the three file questions. An empty member asks the person -- or, with
    // nobody to ask, answers nothing.
    struct ExchangeAnswers {
        std::function<std::optional<QString>()> importPath;
        std::function<std::optional<QString>(const QString& proposed)> exportPath;
        std::function<std::optional<QString>()> migratePath;
    };
    static void setExchangeAnswersForTesting(ExchangeAnswers answers);

    // ---- THE SIDEBAR AS ONE OPAQUE STRING (S4 T13, D4-9) -------------------------------------
    // What `core::SessionWindow::paneLayout` holds, encoded and decoded HERE because it is a Qt
    // fact about widgets -- which dock edge, how wide, which pane in front -- and `core/` is not
    // taught a dock vocabulary to carry a value it never reads (`core/settings/SessionState.h`
    // says the same thing from the other side).
    //
    // **An EMPTY string is a layout, not an absence**: it means *no panes*, and applying it closes
    // the sidebar. That is what `general/rememberPaneLayout` off restores, and the reason it is
    // stated rather than left to the constructor's default -- a window is built with the sidebar
    // open, so "do nothing" and "remember nothing" would be two visibly different results from one
    // switch being off.
    QString paneLayoutState() const;
    void    applyPaneLayoutState(const QString& state);

    // The Preferences dialog, built on first use and kept. Null until `file.preferences` has been
    // dispatched once. Modeless, so this is not a blocking call's return value -- see
    // `ui/dialogs/PreferencesDialog.h` for why modeless is the load-bearing choice.
    PreferencesDialog*  preferences() const { return preferences_; }
    PreferencesDialog*  showPreferences();

    // READING MODE -- S4 T12, `Ctrl+L`, `Features.md` §1.2. The chrome goes and the WINDOW stays: a
    // title bar, a border and a taskbar button, unlike `F11`, which is the window state and is
    // `FullScreenController`'s level 1 (D4-12). The two are independent and compose -- a person may
    // read full-screen with no ribbon, and leaving one does not leave the other.
    //
    // **IT RESTORES WHAT IT HID, NOT A DEFAULT.** Which panes were open, how wide the sidebar was
    // and which edge it was docked to are recorded on the way in; a second press that put the
    // sidebar back at its default width on the left would be a reading mode that rearranges the
    // window, which is what guide case A-70 asserts against.
    void setReadingMode(bool on);
    void toggleReadingMode() { setReadingMode(!readingMode_); }
    bool isReadingMode() const noexcept { return readingMode_; }

    // Document Properties (`Ctrl+D`, D4-4). Public so a case can compose the facts without going
    // through a modal dialog, which under the offscreen platform is shown to nobody and never
    // returns (convention 16, Stage 1's I-23).
    DocumentPropertiesDialog::Properties documentProperties() const;
    void showDocumentProperties();

    // ---------------------------------------------------------------------------------------
    // METADATA AND REVERT -- Stage 8 T5 (`Stage8-SaveExport-Plan.md` D8-8, D8-10). `ui/shell/MainWindowMetadata.cpp`.
    // ---------------------------------------------------------------------------------------
    // The command Document Properties made, run on `document`'s journal: what it did or why not on the status bar.
    core::Status runMetadataCommand(DocumentWindow* document, std::unique_ptr<core::Command> command);
    // REVERT (D8-10): `document` loaded again from its file, in the same tab, after asking -- what is said before the
    // question (a file changed on disk) handed to `ask` with it, which answers yes, no, or nothing (nobody to ask). A file
    // gone is said and nothing is asked. The page and zoom are kept where they still exist; the journal, its recovery files
    // and the undo history end. Empty `ask`: a message box where somebody can be asked, else refused by key.
    using RevertAsk = std::function<std::optional<bool>(const QString& text)>;
    core::Status revertDocument(DocumentWindow* document, const RevertAsk& ask = {});
    // Whether `document` has a file to revert to: a tab of its own with a path, not untitled, a copy or a companion.
    static bool canRevert(const DocumentWindow* document);
    // FLATTEN (Stage 8 T6, D8-11): the dialog, handed what the view's layers hide; its command run on `document`, and what
    // it baked, removed and refused said on the status bar -- the replies whose words left the document among it.
    // `flattenDocument` is `flattenDialogFor` -- the dialog, its boxes opened on `documents/flattenTargets` (D8-33) -- then
    // `exec()`, then `acceptFlatten`: what the boxes say written back to that key, and the dialog's command run.
    core::Status flattenDocument(DocumentWindow* document);
    std::unique_ptr<FlattenDialog> flattenDialogFor(DocumentWindow* document);
    core::Status acceptFlatten(DocumentWindow* document, FlattenDialog& dialog);
    core::Status runFlattenCommand(DocumentWindow* document, std::unique_ptr<core::Command> command);
    // OPTIMIZING (Stage 8 T9, D8-2, D8-17; `ui/shell/MainWindowOptimize.cpp`). A COPY, never a command: the tab stays
    // where it is. `optimizeDocument`: the dialog, then `saveOptimizedCopy` with its choice -- the file's name asked
    // (`setSaveAsAnswerForTesting` answers it in a case), then the estimate's bytes written when the choice carries
    // one, else the copy made as it is written; `documents/optimizeProfile` set to the profile chosen. `reduceSize`:
    // the same with the profile that setting names and no dialog beyond the file's name. Each refused at once by key
    // while a copy runs (`error.rewrite.busy`); what was written said on the status bar and a bar that offers the new
    // file (`MessageBar::Kind::CopyWritten`).
    core::Status optimizeDocument(DocumentWindow* document);
    core::Status saveOptimizedCopy(DocumentWindow* document, const OptimizerDialog::Choice& choice);
    core::Status reduceSize(DocumentWindow* document);
    // What the dialog runs through this window's `core::CopyRunner`: the audit, the estimate, the cancel.
    OptimizerDialog::Runner optimizerRunner(DocumentWindow* document);
    bool isCopying() const;
    void cancelCopy();
    // The file the last copy wrote; empty before one.
    const QString& lastCopyPath() const { return lastCopyPath_; }
    // The annotations the view of `document` hides by their layer, by identity (guide I-01's rule).
    std::vector<core::AnnotationId> hiddenByLayer(const DocumentWindow* document) const;
    // CHECKING CONFORMANCE (Stage 8 T10, D8-18; `ui/shell/MainWindowConformance.cpp`): the report for `document`, opened
    // on `documents/conformanceTarget`, NOT modal -- one per window, raised and checked again when asked again. Its
    // check runs on this window's `core::CopyRunner` (refused while a copy runs); a row chosen shows its page in the
    // document's view and reveals its box; a target chosen is written to the setting. Nothing is changed or written.
    core::Status checkConformance(DocumentWindow* document);
    ConformanceReportDialog::Runner conformanceRunner(DocumentWindow* document);
    ConformanceReportDialog* conformanceReport() const { return conformanceReport_.data(); }
    // A CONFORMING COPY (Stage 8 T11, D8-19 and D8-12; `ui/shell/MainWindowConformance.cpp`): the target and the
    // flattening resolution from `ConformanceCopyDialog` (or a case's answer), the file's name from the Save As question,
    // and the copy made on this window's `core::CopyRunner` IN MEMORY -- repaired, written, checked, its claim written last
    // and checked again (`CopyRunner::estimate`). Claimed: those bytes written (`commit`), the bar offering the file, the
    // report of every repair. Not claimed: what is left said, and the person asked whether to keep the copy AS AN
    // ORDINARY PDF -- which claims nothing -- except a PDF/X copy left with a colour to rewrite, which is refused with the
    // list (D8-19). `documents/conformanceTarget` set to the target chosen. Refused at once while a copy runs.
    core::Status conformingCopy(DocumentWindow* document);
    // A case's answers to the two questions (convention 16): the dialog's choice, and whether an unclaimed copy is kept.
    // Unset: the dialog and the question are asked of a person -- offscreen, nobody, and the action is disabled.
    static void setConformanceAnswerForTesting(std::optional<ConformanceCopyDialog::Choice> choice, std::optional<bool> keepUnclaimed);
    // The last conforming copy's report, as the window received it: what it repaired and what was left.
    const std::optional<core::RewriteReport>& lastConformanceReport() const { return lastConformanceReport_; }
    // PICTURES OUT (Stage 8 T12, D8-22, D8-23, D8-25; `ui/shell/MainWindowExport.cpp` says the order). `exportPictures`:
    // copy not allowed refuses it by key; `ExportDialog` (or a case's answer) chooses; the names a folder holds are asked
    // about; `core::ExportRunner` draws in bands and writes, a non-modal window's Cancel stopping it within a band; the
    // status bar says how many files went where. `exportImages`: the same refusal, a folder, and the document's own
    // images through this window's `core::CopyRunner`, one run at a time with a copy. Neither changes the document.
    core::Status exportPictures(DocumentWindow* document);
    core::Status exportImages(DocumentWindow* document);
    // True from a started run until its outcome is in `lastPictureOutcome` -- not only while the runner holds it: the runner
    // lets its run go and THEN queues the outcome through the pump (Stage 8 guide I-38).
    bool isExporting() const;
    void cancelExport();
    // A case's answers (convention 16): the dialog's choice, whether to replace files a folder holds, and the folder the
    // images go to. Unset: a person is asked -- offscreen, nobody, and the action is disabled.
    static void setExportAnswerForTesting(std::optional<ExportDialog::Choice> choice, std::optional<bool> replace,
                                          std::optional<QString> imagesFolder);
    const std::optional<core::PictureOutcome>& lastPictureOutcome() const { return lastPictureOutcome_; }
    const std::optional<core::EmbeddedImagesReport>& lastImagesReport() const { return lastImagesReport_; }
    // TEXT, HTML AND RTF OUT (Stage 8 T14, D8-26, D8-25; `ui/shell/MainWindowExport.cpp` says the order). Copy not allowed
    // refuses it by key; `TextExportDialog` (or a case's answer) chooses; the pages' text is read on the render thread, a
    // command meanwhile refusing it; the window's `core::CopyRunner` builds, writes and puts the file in place, a name there
    // asked about. It changes nothing in the document.
    core::Status exportFlow(DocumentWindow* document, core::FlowFormat format);
    // True from a started export -- its pages being read, or its file being written -- until its outcome is in.
    bool isExportingFlow() const;
    // A case's answers (convention 16): the dialog's choice and whether to replace a file there. Unset: a person is asked.
    static void setFlowExportAnswerForTesting(std::optional<TextExportDialog::Choice> choice, std::optional<bool> replace);
    const std::optional<core::FlowExportReport>& lastFlowReport() const { return lastFlowReport_; }
    // Stage 8 guide I-60: what the export's own window says and does -- Cancel while its pages are read, while its file is
    // written, or while Word converts (I-59) stops it, and nothing is written. Null when no export window is open.
    ExportProgressDialog* flowProgress() const { return flowProgress_.data(); }
    void cancelFlowExport();
    // PRINTING (Stage 8 T13, D8-24, D8-25; `ui/shell/MainWindowPrint.cpp` says the order). Print not allowed refuses it by
    // key; `PrintDialog` (or a case's answer) chooses and previews the plan; `ui/print/PagePrinter` draws it side by side
    // in bands onto the printer, a non-modal window's Cancel aborting the job within a band; the status bar says how many
    // sides went where. It changes nothing in the document.
    core::Status printDocument(DocumentWindow* document);
    // What the print dialog is opened on for `document`: this machine's printers, each page as it shows, the current page
    // and the selection, `commenting/printComments`, the document's resolution cap (D8-25), and what the preview draws from.
    core::Result<PrintDialog::Offer> printOffer(DocumentWindow* document) const;
    bool isPrinting() const;
    void cancelPrint();
    // A case's answer (convention 16): the dialog's choice -- a PDF file in place of a printer among them. Unset: a person
    // is asked; offscreen, nobody, and `file.print` is disabled.
    static void setPrintAnswerForTesting(std::optional<PrintDialog::Choice> choice);
    const std::optional<PrintOutcome>& lastPrintOutcome() const { return lastPrintOutcome_; }

    // THE COMMENTS SUMMARY (Stage 8 T17, D8-29; `ui/shell/MainWindowSummary.cpp` says the order). What the Comments pane
    // lists -- its filter and its order -- with every thread, laid out in one of four layouts as a NEW document in an
    // untitled tab, or written as a CSV file. Not a command: it changes nothing in the document.
    struct SummaryMade {
        core::SummaryContent content;
        core::SummaryPlan plan;
    };
    // The summary of `document` -- which must be the one the Comments pane shows, whose filter and order it takes -- laid
    // out in `layout`, with every page when `allPages` (Stage 8 guide I-66). Refused by `core::planSummary`'s keys, and
    // `error.command.noSink` for a document with no model.
    core::Result<SummaryMade> summaryOf(DocumentWindow* document, core::SummaryLayout layout, bool allPages) const;
    core::SummaryWords summaryWordsFor(const DocumentWindow& document) const;
    core::Status summarizeComments(DocumentWindow* document, const CommentSummaryDialog::Choice& choice);
    // A case's answers (convention 16): the dialog's choice, and whether to replace a CSV file there. Unset: a person is
    // asked; offscreen, nobody, and `comment.summarize` is disabled.
    static void setSummaryAnswerForTesting(std::optional<CommentSummaryDialog::Choice> choice, std::optional<bool> replace = std::nullopt);
    // What the last summary made: its sheets and the characters drawn as code points (a CSV: no sheets).
    struct SummaryOutcome {
        int comments = 0;
        int sheets = 0;
        int undrawable = 0;
        QString csv;
    };
    const std::optional<SummaryOutcome>& lastSummary() const { return lastSummary_; }

    // THE COMPARISON'S TWO DOCUMENTS (Stage 8 T18, D8-30; `ui/shell/MainWindowComparisonReport.cpp` says the order). The open
    // comparison's differences, as its Differences pane lists them, as a NEW document in an untitled tab: a summary, or the
    // annotated report. Not a command: neither compared document is touched, and nothing is journalled.
    core::Status showComparisonReport(ComparisonView* comparison, core::text::ComparisonReportKind kind);
    // A case's answer (convention 16). Unset: a person is asked; offscreen, nobody, and `compare.showReport` is disabled.
    static void setComparisonReportAnswerForTesting(std::optional<core::text::ComparisonReportKind> kind);
    // What the last report made.
    struct ComparisonReportOutcome {
        int differences = 0;
        int sheets = 0;
        int summarySheets = 0;
        int annotations = 0;
        int links = 0;
        int undrawable = 0;
        core::DocumentHandle handle;
    };
    const std::optional<ComparisonReportOutcome>& lastComparisonReport() const { return lastComparisonReport_; }

    StatusBar*          statusBar() const { return status_; }
    MessageBar*         messageBar() const { return messageBar_; }

    // The one place a `QAction` is constructed (D1-7). Exposed for the suite, which needs an action
    // the FACTORY built in order to assert what `refresh()` does to it -- a hand-made `QAction`
    // could not be built anyway, because `layer-lint`'s `bare-qaction` rule is non-escapable.
    ActionFactory*      actionFactory() const { return actionFactory_.get(); }

    // The ruler's and the guide's context menu (S4 T8). It lives here rather than on
    // `DocumentWindow` because every item in it is an `ActionId` through `ActionFactory`
    // (D1-7(a)), and the factory belongs to the window. `guideIndex` < 0 is a right-click on a
    // ruler, which offers the same commands minus the two that need a guide.
    void showGuideMenu(int guideIndex, QPoint global);

    // The viewer of the tab in front, or null when there is no document. Every §8 Viewer command
    // resolves through here at DISPATCH time -- convention 14: a handler that captured a view
    // would act for a tab that has since been closed or torn off into another window.
    PageView*           currentView() const;
    ThemeManager*       theme() const { return theme_.get(); }

signals:
    // S6 T13: a migration started by `migrateCommentsFrom` has ended -- merged, refused or cancelled. What it did is
    // `lastExchangeReport()` and the status bar.
    void migrationFinished();

protected:
    // Activation is what `activeShell()` follows. Offscreen it may never arrive, which is why
    // `raiseToForeground()` sets the same state directly -- a test that raises a window must get
    // the same answer a desktop does.
    void changeEvent(QEvent* event) override;

    // EVERY WAY A WINDOW CLOSES -- its close box, `file.quit`, a torn-off window's close -- asks about each
    // dirty document through `closeDocument` (D3-14, guide case A-78), and a refusal keeps the window.
    // Clean documents stay in the window as they always did; only a dirty one needs a disposition.
    void closeEvent(QCloseEvent* event) override;

    // The debug half of D1-7, in both of its forms -- no direct connection, and no QAction that
    // resolves its own key. Runs at SHOW time rather than at construction because an action can
    // be added to the window after the constructor -- a dialog's, a pane's -- and the check is worth
    // having on the tree as the user actually sees it.
    void showEvent(QShowEvent* event) override;

    // REACHING FOR AN AUTO-HIDDEN PANE IS A HOVER, and the edge strips are the only widgets this
    // filters. A strip is a `QToolButton` and a button has no "pointer arrived" signal, so the
    // window watches the two of them for `QEvent::Enter` -- see `buildAutoHideStrips()` for why the
    // filter is removed in the destructor rather than left to Qt.
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void buildHeader();
    void buildCentralSurface();
    void buildAutoHideStrips();
    void registerActions();
    // S6 T9: the Comments pane's half of `registerActions` and of the document wiring.
    void registerCommentActions();
    // S6 T11: the Attachments pane's.
    void registerAttachmentActions();
    std::optional<QString> askAttachPath();
    // S6 T13: import, export, migrate, and the annotations' half of cut, copy and paste.
    void registerExchangeActions();
    void onMigrationFinished();
    void showExchangeReport(ExchangeReport report);
    void updateCommentNumbers();
    void revealComment(const core::AnnotationId& id, int page, const core::PdfRect& rect);
    // S6 guide I-34: the pop-up a click opened goes when the person presses, or moves the focus, anywhere in this
    // window but the page -- whose own presses decide -- and a row of the Comments list. `target` is the widget that
    // received the press (or the focus); `pos` the press in its coordinates, none for a focus change.
    void dismissCommentPopup(QWidget* target, std::optional<QPoint> pos);
    // S6 guide I-32: the question a delete of `items` comments asks -- one, one with replies, or many.
    static QString deleteQuestion(std::size_t items, bool replies);
    void updateAutoHideStrips();

    // The Quick Access Toolbar's two placements (`Features.md` §1.1) are two positions in the
    // header's column, above the ribbon or below it. Re-inserting the same widget is what makes the
    // placement a property of the toolbar rather than two toolbars.
    void applyQatPlacement();

    // The QAT half of the UI customization, in both directions. Kept here rather than inside
    // `QuickAccessToolbar` because a widget that reads and writes `Settings` on its own behalf is a
    // widget that cannot be tested without one -- and because the window is what knows that a
    // change is worth persisting at all.
    void loadUiCustomization();
    void saveUiCustomization();

    // Tab strip visibility, the body's current page, the window title and the status bar all follow
    // from the document set. One function, called after every change to it: four call sites each
    // updating three of the four is how a title bar ends up naming a closed document.
    void updateDocumentChrome();

    // Points the sidebar's panes at the document in front -- Stage 4 T5. Called from
    // `updateDocumentChrome()`, so a tab switch, an open and a close all take one path.
    void updateDocumentPanes();

    // The tab texts and the window title, with the dirty marker (Stage 3 T10). Separate from
    // `updateDocumentChrome()` because a mutation moves the marker and must NOT re-raise the document's
    // banners: one the user dismissed would come back with every command (guide case A-80).
    void updateDocumentTitles();

    // Pushes the current view's page number and zoom into the status bar, and re-asks
    // `ActionFactory` for every action's enabled state and tooltip (I-53). One function, because
    // the three move together: a page changes, the Next Page button greys out, and its tooltip has
    // to stop saying "not available for this document" and start saying why.
    void updateViewChrome();

    // THE CHROME FOLLOWS THE TOOL (S6 guide I-24): a tool can change with no command run -- an annotation tool goes
    // back to the Selection tool after its use (`PageView::annotationToolUsed`), `Esc` puts one away -- and until
    // then the ribbon went on showing the tool put away as armed. `view`'s `toolChanged` re-asks every action, as a
    // command does; disconnected first, as `viewChanged` is, because a lambda cannot be a unique connection.
    void followTool(PageView* view);

    // Raises the banners a document's own condition earns -- repaired, protected. Called on every
    // tab change, because the condition belongs to the tab and not to the window.
    void showDocumentConditions(DocumentWindow* document);

    // The five `window.*` arranging commands -- S4 T11, D4-17. A separate function from
    // `registerActions()` for the reason `registerViewerActions` is: that one was already 250 lines,
    // and the mechanism -- once per registry, nothing captured, the window resolved at dispatch
    // (convention 14) -- is identical and argued there.
    void registerArrangeActions();

    // `window.list`'s popup -- S4 T11. Every item is NAVIGATION rather than a command and goes
    // through `ActionFactory::addNonCommandMenuItem`, on the ribbon overflow's precedent: a window
    // has no `ActionId` and there is nothing for `ActionRegistry` to route. The command is opening
    // the list.
    void showWindowList();

    // The §8 Viewer commands. Separate from `registerActions()` only because that function was
    // already 250 lines: the registration mechanism, the once-per-registry guard and the
    // resolve-at-dispatch rule are all identical and all argued there.
    void registerViewerActions();
    // S6 T5 (D6-9): the fourteen arming chords, `K`, `Delete` and both `Ctrl+E` rows.
    void registerAnnotationActions();

    // S4 T10 (D4-12). The seven §8 Full Screen rows, every one of them DECLARED at Stage 1 with a
    // chord and registered by nothing until now -- so that whole table resolved `NotFound` and
    // left its keys unconsumed. A separate function from `registerViewerActions` because they
    // resolve in a different `KeyContext` and act on a different object.
    void registerPresentationActions();

    // `edit.undo`, `edit.redo`, `page.rotate`, `file.save` and `file.saveAs` -- Stage 3 T10.
    void registerMutationActions();
    void registerPageActions();      // S7 T8 -- `ui/shell/MainWindowPages.cpp`
    void registerMergeActions();     // S7 T10 -- `ui/shell/MainWindowMerge.cpp`
    void registerBookmarkActions();  // S7 T11 -- `ui/shell/MainWindowBookmarks.cpp`
    void registerLinkActions();      // S7 T12 -- `ui/shell/MainWindowLinks.cpp`
    void registerDecorationActions();   // S7 T14 -- `ui/shell/MainWindowDecorate.cpp`
    void registerImpositionActions();   // S7 T16 -- `ui/shell/MainWindowImpose.cpp`
    void registerLayerActions();        // S7 T17 -- `ui/shell/MainWindowLayers.cpp`
    void registerTagActions();          // S7 T18 -- `ui/shell/MainWindowTags.cpp`
    void registerFormActions();         // S9 T6 -- `ui/shell/MainWindowForms.cpp`
    void registerFormActionCommands();  // S9 T9 -- `ui/shell/MainWindowFormActions.cpp`
    void registerOptimizeActions();     // S8 T9 -- `ui/shell/MainWindowOptimize.cpp`
    void registerConformanceActions();  // S8 T10 -- `ui/shell/MainWindowConformance.cpp`
    void registerExportActions();       // S8 T12 -- `ui/shell/MainWindowExport.cpp`
    void registerPrintActions();        // S8 T13 -- `ui/shell/MainWindowPrint.cpp`
    void registerSummaryActions();      // S8 T17 -- `ui/shell/MainWindowSummary.cpp`
    void registerComparisonReportActions();   // S8 T18 -- `ui/shell/MainWindowComparisonReport.cpp`
    core::Status runImagesExport(DocumentWindow* document, core::EmbeddedImagesRequest request);   // S8 T12
    core::Status runFlowExport(DocumentWindow* document, core::FlowExportRequest request);         // S8 T14
    // S8 T9: the copy's runner, made on first use; the files other tabs hold; where a copy is proposed and asked for.
    core::CopyRunner& copyRunner();
    std::vector<QString> pathsHeldByTabs() const;
    QString proposedCopyPath(const DocumentWindow* document) const;
    std::optional<QString> askCopyPath(const DocumentWindow* document);
    core::Status writeCopy(DocumentWindow* document, const QString& target, const core::RewriteOptions& options,
                           const std::optional<core::CopyEstimate>& estimate);
    void finishCopy(core::Result<core::CopiedDocument> copied, const QString& title);
    // WHAT A COPY, AN EXPORT OR A PRINT ENDED IN, told (Stage 8 guide I-37): every one of them -- the optimizer and
    // *Reduce Size*, the conforming copy, the picture and image exports, printing -- reports through these two, so none
    // says a failure on the status bar alone. `tellCopyFailed`: the status bar AND the red `MessageBar::Kind::CopyFailed`
    // banner, in the last action's slot; never for the person's own cancel (`error.code == Cancelled`), which is said on
    // the status bar only. `tellCopyDone`: the status bar, and the red banner of an earlier failure taken down.
    void tellCopyFailed(const QString& text, const core::Error& error);
    void tellCopyFailed(const QString& text);   // a refusal that is no `core::Error` (a PDF/X copy's colours, D8-19)
    void tellCopyDone(const QString& text);
    // S8 T11: a conforming copy made in memory -- written when it claims, else asked about (`conformingCopy`).
    void finishConformingCopy(QPointer<DocumentWindow> tab, const QString& path, const core::RewriteOptions& options,
                              core::Result<core::CopyEstimate> made);
    // The Save As answer a case installed (`setSaveAsAnswerForTesting`), for a surface in another translation unit.
    static bool hasSaveAsAnswer();
    static std::optional<QString> answerSaveAs(const QString& proposed);
    void finishMerge(core::Result<core::MergedDocument> merged, const std::vector<QString>& paths);
    void updatePageBadges();         // S7 T8 -- the thumbnails' badges from the document in front's store

    // A failed save, as a banner the document keeps (Stage 3 T10).
    void reportSaveFailure(DocumentWindow* document, const core::Error& error);

    // The two Viewer commands that ask the user a question. Both are refused where there is no one
    // to ask (convention 16, Stage 1's I-23), and both end in the same `PageView` call a chord or
    // the status bar's page box would take -- one behaviour, three routes.
    void promptForZoom();
    void promptForPage();

    // `file.open`'s dialog. A modal file picker is the one place Stage 1 asks the user a question,
    // and it collects a parameter and calls `openFiles` -- no document logic, per the standing rule
    // about dialogs.
    void promptForFiles();

    void toggleSidebar();

    // S4 T10: `view.fullScreen` now reaches `FullScreenController` level 1. It was *"the WINDOW
    // STATE ONLY"* from Stage 1 to Stage 4 T9 and said so at its definition; what it reaches is
    // now the controller, and the `ActionId` is unchanged (D4-12).
    void toggleFullScreen();

    void toggleRibbon();

    app::Services services_;

    // Constructed before the action factory, because the factory's context provider asks it which
    // §8 context a dispatch happened in, and destroyed first, because it filters the application's
    // events and must stop doing so before the window it answers for comes apart (I-12's lesson,
    // reached through a different door).
    std::unique_ptr<ShortcutBinder> shortcuts_;

    // Constructed before the ribbon and destroyed after it: every RawPageAction the ribbon shows
    // was made here, and the lambda each one carries holds this factory by reference.
    std::unique_ptr<ActionFactory> actionFactory_;

    // S7 T7: the split in progress, if any -- made on the first split, one per window.
    std::unique_ptr<core::SplitRunner> splitRunner_;
    // S7 T9: a white-margin crop's or a thumbnail embedding's pages being read by the engine -- one at a time, per window.
    std::unique_ptr<core::PageWorkRunner> pageWork_;
    std::optional<core::LinkFollow> lastLinkFollow_;   // S7 T12
    std::vector<FormActionTaken> lastFormActions_;      // S9 T9
    QStringList lastLinkReport_;                       // S7 T12
    // S7 T10: the merge in progress, if any, and the window that shows it -- one at a time, per window.
    std::unique_ptr<core::MergeRunner> mergeRunner_;
    QPointer<QWidget> mergeProgress_;
    // S8 T9: the copy in progress, if any, the window that shows it, what is said beside its result, and its file.
    std::unique_ptr<core::CopyRunner> copyRunner_;
    QPointer<QWidget> copyProgress_;
    QString copyNote_;
    QString lastCopyPath_;
    // S8 T10: the conformance report this window shows, if any.
    QPointer<ConformanceReportDialog> conformanceReport_;
    // S8 T11: the last conforming copy's report (`lastConformanceReport`).
    std::optional<core::RewriteReport> lastConformanceReport_;
    // S8 T12: the picture export in progress, if any -- made on first use, one per window -- the window that shows it, and
    // what the last of each kind of export answered.
    std::unique_ptr<core::ExportRunner> exportRunner_;
    QPointer<QWidget> exportProgress_;
    bool exportOutcomePending_ = false;   // a run started whose outcome has not come back (`isExporting`)
    std::optional<core::PictureOutcome> lastPictureOutcome_;
    std::optional<core::EmbeddedImagesReport> lastImagesReport_;
    // S8 T14: a text, HTML or RTF export reading its pages, or writing; and what the last one answered.
    bool flowReading_ = false;
    bool flowPending_ = false;
    std::optional<core::FlowExportReport> lastFlowReport_;
    // Stage 8 guide I-60, I-59: the export's window, and the stop its Cancel sets -- read by the page reading, the writer
    // and Word's wait. A new one per export, so a stop from a finished export cannot reach the next.
    QPointer<ExportProgressDialog> flowProgress_;
    std::shared_ptr<std::atomic<bool>> flowStop_ = std::make_shared<std::atomic<bool>>(false);
    std::shared_ptr<std::atomic<int>> flowPagesRead_ = std::make_shared<std::atomic<int>>(0);
    void openFlowProgress(core::FlowFormat format);
    void endFlowProgress(const core::Error& error);
    // S8 T13: the print in progress, if any -- its printer, sheets and runner -- the window that shows it, and what the
    // last print answered.
    std::unique_ptr<PrinterJob> printJob_;
    QPointer<QWidget> printProgress_;
    std::optional<PrintOutcome> lastPrintOutcome_;
    // S8 T17: the comments summary a print appends, open in no tab until the print lets go of it; and the last summary made.
    core::DocumentHandle printSummary_;
    std::optional<SummaryOutcome> lastSummary_;
    std::optional<ComparisonReportOutcome> lastComparisonReport_;   // S8 T18

    Ribbon*             ribbon_ = nullptr;
    QuickAccessToolbar* qat_ = nullptr;
    ToolFinder*         toolFinder_ = nullptr;

    // The menu-widget slot holds a COLUMN, not the ribbon directly: the QAT sits above or below the
    // ribbon and both have to be in the one slot QMainWindow puts above the dock areas, or a docked
    // pane can land between them.
    QWidget*      header_ = nullptr;
    QVBoxLayout*  headerColumn_ = nullptr;

    // True only while `loadUiCustomization()` is restoring. Without it the restore would write the
    // factory defaults back as though the user had chosen them, and "never customized" would stop
    // being distinguishable from "customized to look exactly like the default".
    bool suppressCustomizationSave_ = false;

    // The central area: an edge strip, the document column, an edge strip. The column is the tab
    // strip over a two-page stack -- the "no documents" placeholder, and the documents themselves.
    DocumentTabBar* tabs_ = nullptr;
    QStackedWidget* body_ = nullptr;        // page 0: the placeholder. page 1: documents_
    QStackedWidget* documents_ = nullptr;
    QWidget*        placeholder_ = nullptr;

    SidebarDock*      sidebar_ = nullptr;
    ThumbnailsPane*   thumbnails_ = nullptr;
    BookmarksPane*    bookmarks_ = nullptr;
    // D7-40: the bookmark the last double-click went to, and in which document -- forgotten when another is selected.
    struct BookmarkJump {
        core::DocumentHandle document;
        core::OutlineItemId id;
    };
    BookmarkJump lastBookmarkJump_;
    DestinationsPane* destinations_ = nullptr;
    LayersPane* layers_ = nullptr;   // S7 T17 (D7-9)
    TagsPane* tags_ = nullptr;       // S7 T18 (D7-48)
    FieldsPane* fields_ = nullptr;   // S9 T6
    CommentsPane*     comments_ = nullptr;
    AttachmentsPane*  attachments_ = nullptr;   // S6 T11
    // S6 T9: the overlay the pane's sequence numbers were last given -- cleared when the tab in front changes.
    QPointer<AnnotationOverlay> numberedOverlay_;
    // S6 guide I-32 and I-34: a case's answer to the delete question, and what watches the application's presses.
    DeleteAnswer deleteAnswer_;
    QObject* pressWatcher_ = nullptr;
    LogPane*          logPane_ = nullptr;
    SearchPane*       searchPane_ = nullptr;
    StampPalettePane* stampPalette_ = nullptr;   // S6 T10
    // S5 T13: an owned window, deleted on close -- so a guarded pointer, never a raw one.
    QPointer<ComparisonView> comparison_;
    // S6 T13: the migration in flight, and the tab it lands in; the last import's or migration's report.
    QPointer<CommentMigration> migration_;
    QPointer<DocumentWindow> migrationTarget_;
    std::optional<ExchangeReport> lastExchangeReport_;
    std::optional<core::HeaderFooterSpec> lastHeaderFooter_;   // S7 T14: what *Update* starts from
    QString lastBatesReport_;                                 // S7 T14: the last run's report, as shown
    std::optional<core::WatermarkSpec> lastWatermark_;        // S7 T15: what *Add* starts from
    std::optional<core::ImpositionSpec> lastImposition_;      // S7 T16: what *Booklet* and *N-up* start from
    // S6 T14: the one player, made on the first sound played, and what it was last given.
    SoundPlayer* player_ = nullptr;
    std::optional<core::SoundData> lastPlayed_;
    StatusBar*   status_ = nullptr;
    MessageBar*  messageBar_ = nullptr;

    // Created on first use rather than with the window: three quarters of sessions never open it,
    // and building three pages and a 248-row table for every window that might be torn off is a
    // cost nobody asked for. Parented to this window, so it dies with it.
    PreferencesDialog* preferences_ = nullptr;
    std::unique_ptr<ThemeManager> theme_;

    // S4 T10 (D4-12). Declared AFTER the widgets it points at so it is destroyed BEFORE them: its
    // destructor is the last exit path and it tears down a presentation surface that holds a
    // `PageView` over this window's document.
    std::unique_ptr<FullScreenController> fullScreen_;

    // The edge strip an auto-hidden pane collapses into. It belongs to the WINDOW rather than to
    // the dock: a dock widget that placed a sibling in its parent's layout would be a class that
    // cannot be constructed without that parent, and therefore one that cannot be tested alone.
    // S4 T12. What reading mode hid, so leaving it puts back the same window rather than a default
    // one. `active` is what distinguishes *nothing was recorded* from *everything was hidden*.
    struct ChromeState {
        bool active = false;
        bool header = true;
        bool sidebar = false;
        bool sidebarFloating = false;
        Qt::DockWidgetArea sidebarArea = Qt::LeftDockWidgetArea;
        int  sidebarWidth = 0;
        bool logPane = false;
        bool statusBar = true;
    };
    bool readingMode_ = false;
    ChromeState beforeReading_;

    QToolButton* leftStrip_ = nullptr;
    QToolButton* rightStrip_ = nullptr;
};

} // namespace rawpage::ui

#endif // RAWPAGE_UI_SHELL_MAINWINDOW_H
