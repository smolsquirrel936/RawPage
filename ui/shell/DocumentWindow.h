// The unit a document tab represents.
//
// ---------------------------------------------------------------------------------------------
// THE STUB IS GONE (Stage 2 T13). WHAT IT WAS FOR, AND WHAT REPLACED IT.
//
// At Stage 1 this class held a path and two labels and nothing else -- decision D1-2, whose
// argument was that the shell's genuinely hard parts (tear-off, re-dock, reorder, close, overflow,
// the Explorer -> single-instance -> `openFiles` handoff) are STRUCTURAL, cheap to get right before
// a real document hangs off them and expensive to reshape afterwards. The risk it accepted in
// return was that the stub would calcify.
//
// It did not. This class now holds exactly what `Architecture-FileMap.md` §3.13 said it would grow:
// the open document's handle, its revision, and the viewer -- and, from Stage 3 T10, the document's
// `CommandJournal`, its `RecoveryJournal` and its `SaveCoordinator`. **From Stage 4 T9 it holds the
// split container too**, which is the last of the two things the paragraph above said it did not;
// the pane set is the window's rather than the tab's and stayed with `ui/shell/SidebarDock` at T5.
//
// ---------------------------------------------------------------------------------------------
// ONE DOCUMENT, N VIEWS (Stage 4 T9, D4-13).
//
// The page surface is a `ui/viewer/SplitViewContainer` rather than a bare `PageView`, and the
// container owns between one and four of them over this tab's ONE handle, ONE `Document`, ONE
// `CommandJournal` and ONE revision. What that costs this class is that three things which used to
// name a single view now fan out over `split_->views()` -- the two settings groups and every
// mutation's `modelChanged` -- and one thing narrows to the ACTIVE view: the rulers, which measure
// the pane a person is in.
//
// `view()` therefore means *the active view*, which is what kept every caller of it -- the status
// bar, the twenty-five §8 Viewer commands, `MainWindow::currentView()` -- working unchanged.
//
// ---------------------------------------------------------------------------------------------
// THE JOURNAL (Stage 3 T10, D3-10, D3-11, D3-15).
//
// It is the only holder of a mutable `Document`: `ui/` sees `journal()->document()` as a const
// reference and changes the document by handing the journal a `Command`. Every mutation does three
// things here, in order: tells `RenderScheduler` the scope and the new revision (so a tile rendered
// before it is dropped and the rest are re-keyed), lays the view out again from the MODEL's page tree
// -- geometry before pixels, Stage 1's I-36 -- and says so, so the window can re-ask every action.
// The view is handed the engine's tree as well, and each tile request carries the model's rotation
// minus the engine's as its delta (D3-15).
//
// A document the backend refuses to edit still gets a journal -- its permissions refuse every run by
// key -- and no recovery journal, because nothing it does needs recovering.
//
// ---------------------------------------------------------------------------------------------
// A RECOVERED DOCUMENT (Stage 3 T11, D3-11).
//
// The second constructor is the first one plus a replay: a crashed session's journal is replayed into the
// freshly hydrated journal BEFORE a recorder or a subscription is attached -- replay refuses a recording
// journal, and a view laid out once per replayed step would be work nobody sees -- and the new recovery
// journal is then SEEDED with the lines replay applied, so a second crash loses nothing the first did not.
//
// A document recovered into a NEW FILE (its source changed, or it never had a file of its own) is
// UNTITLED: its bytes came from `sourcePath()`, its `path()` is empty, Save goes to Save As, and its
// recovery meta says `untitled` until the first successful save gives it a file.
//
// ---------------------------------------------------------------------------------------------
// IT OWNS THE HANDLE, AND CLOSING IT IS A THREE-STEP PROTOCOL RATHER THAN A CALL.
//
// A `DocumentHandle` is the backend's; this class is what closes it, because the tab is what the
// user closes and a tab torn off into another window takes its document with it. The destructor
// must do three things in order, and the order is not decoration:
//
//   1. **Cancel this document's render jobs and wait for the scheduler to go idle.** A worker
//      inside `FPDF_RenderPageBitmap` on a document that is about to be destroyed is a
//      use-after-free in PDFium, and `IDocumentBackend::close()` says so at its declaration.
//   2. **Drop the document's tiles from the cache.** Nothing else can: `RenderScheduler` holds the
//      cache privately and has no "forget this document" of its own, so a closed 900-page file
//      would otherwise keep its megabytes for the life of the process.
//   3. **Close the handle.**
//
// Guide case A-39 is exactly this sequence -- *a `PageView` destroyed with tiles in flight* -- and
// its `core/` half was already green at T11 with the widget half owed here.

#ifndef RAWPAGE_UI_SHELL_DOCUMENTWINDOW_H
#define RAWPAGE_UI_SHELL_DOCUMENTWINDOW_H

#include "app/Services.h"
#include "core/backend.h"
#include "core/cmd/RecoveryJournal.h"
#include "core/doc/LayerTree.h"
#include "core/doc/TagTree.h"
#include "core/doc/PageReconnect.h"
#include "core/doc/Revision.h"
#include "core/doc/SaveCoordinator.h"
#include "core/doc/FormModel.h"
#include "core/forms/FieldScript.h"
#include "core/forms/ScriptThread.h"
#include "core/text/SearchEngine.h"

#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <vector>

#include <QByteArray>
#include <QList>
#include <QString>
#include <QWidget>

class QAbstractButton;

namespace rawpage::core {
class CommandJournal;
class PageWorkRunner;
}

namespace rawpage::ui {

class AnnotationOverlay;
class FormOverlay;
class PageView;
class PropertiesBar;
class ReflowView;
class RulerWidget;
class FindReplaceBar;
class SelectionOverlay;
class SnapTargets;
class SplitViewContainer;

class DocumentWindow : public QWidget {
    Q_OBJECT

public:
    // `handle` must be an OPEN document from `services.backend`; this class takes over closing it.
    // An invalid handle is legitimate and yields an empty viewer -- which is what a test that only
    // cares about the tab strip passes.
    // `Services` is taken BY VALUE, as `MainWindow` takes it. It is a bundle of references and
    // copying it costs nothing; holding a reference to one would dangle the moment a caller passed
    // a temporary, which every fixture in `tests/ui` does and which segfaulted the first run of
    // this class's own case.
    DocumentWindow(app::Services services, QString path, core::DocumentHandle handle,
                   QWidget* parent = nullptr);

    // Stage 3 T11. `handle` is `sourcePath` opened by the backend; `directory` is the crashed session's
    // recovery directory, which this class READS and never removes -- `MainWindow::recoverDocument` discards
    // it once the document holds its steps.
    struct Recovery {
        QString directory;
        QString sourcePath;
        bool untitled = false;     // recover into a new, untitled document rather than into the source
    };
    DocumentWindow(app::Services services, core::DocumentHandle handle, const Recovery& recovery,
                   QWidget* parent = nullptr);

    // ---------------------------------------------------------------------------------------
    // AN ATTACHED PDF, OPENED FROM ITS BYTES -- Stage 6 T11, D6-17.
    // ---------------------------------------------------------------------------------------
    // `handle` is what `IDocumentBackend::openBytes` returned for an attachment named `name`. The tab names no
    // file -- no file was written to open it -- and its document is NEVER EDITABLE: the backend refuses every
    // command by `error.edit.attachmentCopy`, so it has no recovery journal and is never dirty. A Save As writes
    // it, unchanged, to a file of its own -- the tab's one way to become editable, which `MainWindow` takes by
    // opening the saved file in its place.
    struct AttachmentCopy {
        QString name;
    };
    DocumentWindow(app::Services services, core::DocumentHandle handle, const AttachmentCopy& copy,
                   QWidget* parent = nullptr);

    // ---------------------------------------------------------------------------------------
    // A NEW DOCUMENT AN EXTRACT MADE -- Stage 7 T7, D7-5 and D7-30.
    // ---------------------------------------------------------------------------------------
    // `handle` is what `IDocumentBackend::openBytes(..., BytesOrigin::Assembly)` returned. UNTITLED: no file stands
    // behind it and nothing is on disk until it is saved. It is an attached PDF's tab in every way but two: it is
    // DIRTY from the start -- a document nobody has saved yet, so closing it asks first -- and Save goes to Save As,
    // proposing `suggestedPath`. Read-only until then (the backend refuses every command by
    // `error.edit.unsavedAssembly`), and `MainWindow` opens the saved file in its place, as it does an attachment's.
    struct Assembled {
        QString suggestedPath;
    };
    DocumentWindow(app::Services services, core::DocumentHandle handle, const Assembled& assembled,
                   QWidget* parent = nullptr);

    // ---------------------------------------------------------------------------------------
    // A SECOND VIEW OF ONE DOCUMENT, IN A SECOND WINDOW -- S4 T11, `window.new`, D4-13's exception.
    // ---------------------------------------------------------------------------------------
    // `handle` is the SAME FILE opened a second time, which is the one place a second
    // `DocumentHandle` is correct: a split shares one (D4-13) because one `DocumentWindow` owns the
    // three-step close protocol, and two windows are two `DocumentWindow`s, each of which would run
    // that protocol on the handle the other is still rendering from.
    //
    // WHAT A COMPANION DOES NOT HAVE, and it is the whole of the design: **no journal, no recovery
    // journal and no save coordinator.** Two journals over one file would be two undo stacks and
    // two Saves racing for the same bytes -- the "changed on disk since it was opened" path D3-16
    // exists to refuse, manufactured by the product itself. So a companion is not editable and is
    // never dirty, which `isEditable()` and `isDirty()` already answer correctly from a null
    // journal, and every mutation command is therefore refused in its window rather than handled.
    //
    // WHAT IT DOES SHARE is the only thing that makes it a view of the same document: it lays its
    // pages out from the LEADER'S model page tree, at the leader's revision, while rasterizing
    // through its OWN handle. That is D3-15's split -- the model decides geometry, the engine
    // supplies pixels, and the difference rides on each tile as `pageRotationDelta` -- so a
    // rotation in the leader appears here, unsaved, with no second copy of anything.
    //
    // WHEN THE LEADER CLOSES the companion DETACHES rather than following it, and that is correct
    // rather than a fallback: the leader's disposition has just been settled (saved, or discarded),
    // the model tree it was reading is gone, and the file on disk is what the companion's own
    // handle has always been rasterizing. It re-reads the engine's tree and goes on showing the file.
    DocumentWindow(app::Services services, QString path, core::DocumentHandle handle,
                   DocumentWindow* leader, QWidget* parent = nullptr);

    ~DocumentWindow() override;

    // The tab this one is a second view of, or null. Never points at another companion: a second
    // view of a second view is still a second view of the document, so `window.new` in a companion
    // window resolves to the leader (`ui/shell/WindowArranger`).
    DocumentWindow* leader() const noexcept { return leader_; }
    bool isCompanion() const noexcept { return leader_ != nullptr; }

    // The second views of THIS document, in the order they were opened. Empty for a companion.
    const QList<DocumentWindow*>& companions() const noexcept { return companions_; }

    // Whether this document's views in OTHER WINDOWS scroll with this one -- `Features.md` §1.1's
    // *synchronize scrolling between two views of the same document*. Kept on the LEADER, which is
    // the one object both views can name, and toggled by `window.syncScroll` when there is a
    // companion; the split's own switch is `SplitViewContainer::setSynchronizedScrolling` and the
    // two are deliberately separate values (one is about panes, the other about windows).
    //
    // Defaults to TRUE: `window.new` is asked for in order to look at two parts of one document,
    // and a pair that opened unlinked would make the feature something you have to find twice.
    bool synchronizedWithOtherWindows() const noexcept;
    void setSynchronizedWithOtherWindows(bool on);

    // S4 T11 -- A2's named work, fanned out to every pane. `true` when this tab's WINDOW is not the
    // one in front; `ui/viewer/TilePresenter::setBackground` is where the argument lives.
    void setBackgroundWindow(bool background);

    // The absolute path this tab stands for. A Save As moves it. EMPTY for an untitled document.
    const QString& path() const { return path_; }

    // The file the document's bytes came from: `path()`, except for an untitled recovered document, whose
    // bytes are its source's and whose `path()` is empty (Stage 3 T11).
    const QString& sourcePath() const { return sourcePath_; }
    bool isUntitled() const noexcept { return path_.isEmpty() && !sourcePath_.isEmpty(); }
    // Stage 6 T11: an attached PDF opened from its bytes, and not yet saved as a file of its own.
    bool isAttachmentCopy() const noexcept { return path_.isEmpty() && !attachmentName_.isEmpty(); }
    // Stage 7 T7: a new document an extract made, and not yet saved as a file.
    bool isAssembly() const noexcept { return path_.isEmpty() && assembly_; }

    // Where a Save As proposes to write: the path, or for an untitled document "<source name> (recovered).pdf"
    // beside its source -- never the source itself, which the user chose not to write into.
    QString suggestedSavePath() const;

    // What replaying the crashed session did (Stage 3 T11): a report -- steps applied, and where and why it
    // stopped -- or the error that kept it from starting. Both empty for a document that was not recovered.
    const std::optional<core::ReplayReport>& recoveryReport() const noexcept { return recoveryReport_; }
    const std::optional<core::Error>& recoveryFailure() const noexcept { return recoveryFailure_; }

    core::DocumentHandle handle() const noexcept { return handle_; }

    // The revision this tab's document is at: the journal's, which every run, undo and redo moves (Stage 3
    // T10). Every tile key carries it, so nothing rendered before a change can be shown after one (D2-12).
    core::Revision revision() const noexcept;

    // Stage 3 T10. Null only for an invalid handle.
    core::CommandJournal* journal() const noexcept { return journal_.get(); }
    core::RecoveryJournal* recovery() const noexcept { return recovery_.get(); }

    // THE LAYERS THIS TAB'S SCREEN HIDES -- Stage 7 T17, decision D7-9. VIEW STATE, never an edit: it begins as the
    // document opens them (`core::LayerView::atOpen`), changes only when a person shows or hides one, is kept across
    // commands, and dirties nothing. The tree it is read against: the model's where the tab has a journal, else the
    // backend's reading.
    const core::LayerTree* layerTree() const;
    // Each group's OWN state -- what its eye remembers.
    std::set<core::LayerId> hiddenLayers() const;
    // WHAT THE SCREEN HIDES: the own states with every group nested under a hidden one added (D7-47(m), Acrobat's rule,
    // `core::LayerView::withNested`) -- what the engine is handed and the tiles are keyed by.
    std::set<core::LayerId> drawnHiddenLayers() const;
    // One layer shown or hidden (`core::LayerView::setShown`: a radio group's others hidden, a locked one refused): the
    // scheduler keyed by the new view FIRST, the engine handed it, every pane of the split and the thumbnails asked
    // again (`layerViewChanged`). Refused, nothing changed, by the rule's key or the backend's.
    core::Status setLayerShown(const core::LayerId& id, bool shown);

    // THE TAG TREE AND ITS ORDER OVERLAY -- Stage 7 T18, decisions D7-10 and D7-48. The tree: the model's where the tab has
    // a journal, else the backend's reading. The overlay is VIEW STATE, as the layers' view is: off at open, turned on
    // and off only by a person (`tag.orderOverlay`), never saved, dirtying nothing. While it is on, every page the tree
    // names content on is measured ON THE RENDER THREAD (`IDocumentBackend::markedContentBoxes`, one engine task a page)
    // and each element's numbered box handed to every pane of the split (`PageView::setOrderBoxes`); measured again after
    // every command -- a move renumbers, a page command moves the pages -- and a run asked for while one is going waits
    // for it, then runs once.
    const core::TagTree* tagTree() const;
    bool orderOverlay() const noexcept { return orderOverlay_; }
    void setOrderOverlay(bool on);
    const std::vector<core::TagOrderBox>& orderBoxes() const noexcept { return orderBoxes_; }

    // Whether this build may change the document: a sink, and permissions that allow editing pages.
    bool isEditable() const;
    bool isDirty() const;

    // Through `SaveCoordinator` (D3-4). A Save As that succeeds makes `target` this tab's path. An untitled
    // document's Save is `SaveAsRequired` by `error.save.untitled`, before the coordinator is asked anything.
    // S7 T6 (D7-25): `options` -- whether Save rewrites, and who answers for a signed document.
    core::Result<core::SaveOutcome> save(const core::SaveOptions& options = {});
    core::Result<core::SaveOutcome> saveAs(const QString& target, const core::SaveOptions& options = {});
    // S7 T6: Save a Copy -- `target` written as Save As would write it; this tab keeps its path, title and changes.
    core::Result<core::SaveOutcome> saveACopy(const QString& target, const core::SaveOptions& options = {});
    // S7 T6 (guide A-126): whether there is a document here to write at all -- an encrypted one, which this build will
    // not edit, is still Saved As, as a copy of its bytes. A companion window has none of its own.
    bool canSaveAs() const noexcept { return journal_ && coordinator_; }

    // The user discarded the document's changes (D3-14): its recovery directory goes with them.
    void discardRecovery();

    // THE DOCUMENT'S OWN BANNERS (Stage 3 T10), by `MessageBar::Kind` value: a failed save, a forced
    // Save-As's explanation, recovery unavailable. Kept HERE so they survive a tab switch -- the window
    // clears every document banner when the tab in front changes and shows the new tab's from this.
    void setCondition(int kind, const QString& text) { conditions_[kind] = text; }
    void clearCondition(int kind) { conditions_.erase(kind); }
    const std::map<int, QString>& conditions() const noexcept { return conditions_; }

    // WHETHER THIS DOCUMENT HAS BEEN WARNED THAT IT IS SIGNED (D7-20), kept APART from its `Signed` condition (Stage 7
    // guide I-29). The condition is what a tab switch shows again; this is what keeps a later page command from warning
    // twice. A person who CLOSES the warning has read it, so the window drops the condition and keeps this -- until then
    // the two were one, and the only way to stop a second warning was to keep showing the first.
    void markSignedWarned() noexcept { signedWarned_ = true; }
    bool signedWarned() const noexcept { return signedWarned_; }

    // WHAT NAMED THE PAGES LAST COPIED OUT OF THIS DOCUMENT (Stage 7 guide I-23, D7-37), with the SHA-256 of the
    // clipboard payload they were copied as. Kept HERE because the record means something only to this document's model
    // in this process (`core/doc/PageReconnect`): a paste into this document of that same payload is offered it, and
    // nothing else is -- another document, another payload, another process each paste plainly. A newer copy replaces it.
    void setCopiedReferences(QByteArray payloadDigest, core::CopiedPageReferences references)
    {
        copiedDigest_ = std::move(payloadDigest);
        copiedReferences_ = std::move(references);
    }
    const core::CopiedPageReferences* copiedReferencesFor(const QByteArray& payloadDigest) const
    {
        return !copiedDigest_.isEmpty() && copiedDigest_ == payloadDigest ? &copiedReferences_ : nullptr;
    }

    int pageCount() const;

    // Whether a password was asked for on the way in. Set by `MainWindow::openFiles()`, which is
    // the only thing that knows: the backend does not report encryption separately and does not
    // need to -- the callback was invoked, so the file was protected. `MessageBar` reads this, and
    // Stage 10's `core/doc/Permissions` is what replaces it with something that can say WHAT the
    // protection allows rather than only that there was some.
    bool isProtected() const noexcept { return protected_; }
    void setProtected(bool value) noexcept { protected_ = value; }

    // THE ACTIVE VIEW (S4 T9), which is the only view there is until someone splits the window.
    // Every §8 Viewer command reaches the pane a person is in through this and nothing else.
    PageView* view() const noexcept;

    // The split itself: its mode, its panes and whether they scroll together. `MainWindow`'s five
    // `window.*` split commands are the only product caller.
    SplitViewContainer* split() const noexcept { return split_; }

    // THE TEXT SELECTION (S5 T5, D5-8): ONE per document window, handed to every pane the split makes,
    // so a selection made in one half of a split shows in the other. `edit.copy` and `edit.selectAll`
    // reach it through this. Never null after `build()`.
    SelectionOverlay* selection() const noexcept { return selection_; }

    // THIS DOCUMENT'S ENTRY IN THE TEXT INDEX (S5 T6, D5-4) -- the leader's and every companion's are the
    // same entry when the backend states the file's identity. 0 for an invalid handle. What a search of
    // this tab searches (the find bar, T7).
    std::uint64_t indexEntry() const noexcept { return indexEntry_; }

    // ---- REFLOW VIEW (S5 T11, D5-16) -----------------------------------------------------------------------
    // `Ctrl+4`, per document window: the page surface (the split and its rulers) gives way to a read-only
    // text surface of the analyzer's blocks, and back. ENTERING reads the block at the top of the active
    // pane and shows the reflow there; LEAVING puts the block at the top of the reflow at the top of that
    // pane. A find hit, or a bookmark hit, leaves reflow first (D5-16: find does not run inside it).
    bool isReflowing() const noexcept;
    void setReflowing(bool on);
    ReflowView* reflow() const noexcept { return reflow_; }

    // ---- THE ANNOTATIONS (S6 T5, D6-9) -----------------------------------------------------------------
    // ONE overlay per document window, handed to every pane as the text selection is: the selected
    // annotations, the drag, the nudge, delete and the pop-ups. Its store is the JOURNAL's document, and its
    // every change is a command run through the journal -- so a refusal comes back by key, and is said in
    // the status bar (`annotationRefused`). A companion window has none to change (no journal): inert.
    AnnotationOverlay* annotations() const noexcept { return annotations_; }
    // ---- THE FORM (S9 T6, D9-8 … D9-11) ---------------------------------------------------------------------------
    // ONE overlay per document window, as the annotations': the field with the keyboard, its editor's pane, the
    // highlight, and the values a pane's tiles do not show yet. Its model is the JOURNAL's form; every value is a
    // command run through the journal. A companion window has none to fill (no journal): inert.
    FormOverlay* formOverlay() const noexcept { return forms_; }
    // The pane whose field has the keyboard, or null -- what the *Forms -- Fill* commands act on.
    PageView* formPane() const;
    // The eight `forms/` display keys onto the overlay (D9-10). Public, as `applyViewSettings` is, for a case.
    void applyFormSettings();

    // ---- THE FORM'S SCRIPTS (S9 T7, D9-13 … D9-16; `ui/shell/DocumentWindowScripts.cpp`) -------------------------------
    // The document's runtime on the ONE script thread (`app::Services::scripts`): made at open, when the document has a
    // field or a document-level script, its document-level scripts run then, in name order, before any field event
    // (D9-16); a push button's Mouse Up and activation scripts run when it is pressed. Every answer comes back to this
    // thread: its values ONE command (D9-4), what was blocked, stopped or not run SAID (`scriptReported`). Null with no
    // script thread, in a companion window, and for a document with no form and no document-level script.
    bool hasScripts() const noexcept { return scripts_ != nullptr; }
    // The last report, in words; empty when nothing was refused. `scriptsStopped` -- a script passed a budget and this
    // document's scripts are paused: the bar offers *Run Scripts Again*.
    const QString& scriptReport() const noexcept { return scriptReport_; }
    bool scriptsStopped() const noexcept { return scriptsStopped_; }
    // A fresh runtime, the report cleared, and the document-level scripts run again (D9-13, the bar's button).
    void runScriptsAgain();

    // ---- THE FORM'S ACTIONS (S9 T9, D9-20; `ui/shell/DocumentWindowActions.cpp`) -------------------------------------
    // `trigger` of the widget `ref` -- `E`, `X`, `D`, `U`, `A`, `Fo`, `Bl` -- runs its action and the action's `/Next`
    // chain, queued behind any steps still running, ONE STEP AT A TIME: a script step's answer is taken before the next
    // begins. ResetForm and Hide are one command each here; a destination, a web address, a submit, a menu command and
    // the kinds only reported are `formAction`, `MainWindow`'s.
    void runWidgetTrigger(const core::WidgetRef& ref, const QString& trigger);
    // Reset every field, or those `names` names (`exclude`: all but them) -- ONE command; nothing to reset makes none.
    core::Status resetForm(const QStringList& names = {}, bool exclude = false);
    // What the steps were, in the order run, `<trigger>:<type>` -- what a case reads; and whether none is waiting.
    const QStringList& actionsRun() const noexcept { return actionsRun_; }
    // Lines about an action not run, said as a script's refusal is (`scriptReported`, `javascript/warnBlockedScript`).
    void noteFormReport(const QStringList& lines) { sayReport(lines, false); }
    bool actionsIdle() const noexcept { return actionQueue_.empty() && !actionRunning_; }
    // How many script answers this window has taken back, in this process -- a case waits on it.
    int scriptAnswersTaken() const noexcept { return scriptAnswersTaken_; }
    // S9 T8 (D9-17, D9-18): a COMMIT that runs scripts -- the field's own keystroke, validate or format, or any
    // calculation of the form -- goes to the script thread whole, one at a time in the order made, each over the model
    // the one before it left; its answer is ONE command of everything it changed, or a refusal said. The form's
    // calculations are judged at open: a cycle, a name it lacks, a field /CO never runs, and (`forms/warnCalcOrder`) a
    // field run before one it reads -- `calculationReport`, shown on the message bar.
    const QString& calculationReport() const noexcept { return calculationReport_; }
    std::size_t commitsInFlight() const noexcept { return commits_.size() + (committing_ ? 1 : 0); }
    // The properties bar. Since Stage 7 D7-42 it SHOWS ITSELF -- while an annotation is selected, or an annotation
    // tool is armed with nothing selected -- and hides when neither holds; `Ctrl+E` no longer toggles it. It FLOATS
    // over the top of the page area, so showing it never moves the page under a press.
    PropertiesBar* propertiesBar() const noexcept { return propertiesBar_; }
    bool propertiesBarShown() const;
    // Shows what is in front of the person -- the selection, else the armed tool's defaults -- and shows or hides
    // the bar to match.
    void refreshPropertiesBar();
    // S6 T12: a reading made in a pane, into the session's history and on to the shell.
    void recordMeasurement(const QString& reading);

    // THE FIND BAR (S5 T7, D5-14): one per tab, hidden until `Ctrl+F`. The `find.*` commands reach it
    // through this. Never null after `build()`.
    FindReplaceBar* findBar() const noexcept { return findBar_; }
    // AN ADVANCED SEARCH RESULT SHOWN HERE (S5 T9): the hits a folder search found in this file, in this
    // tab's find bar under `pattern`, `current` revealed and highlighted -- the find bar's own presentation,
    // so `F3` steps on from it. Spans are reading positions, which one file's text gives alike to every
    // handle over it.
    void presentSearchHits(const QString& pattern, const std::vector<core::text::SearchHit>& hits, int current);

    // ---- THE SPLIT AS ONE OPAQUE STRING (S4 T13, D4-9) ---------------------------------------
    // What `core::SessionDocument::splitState` holds. Encoded here for the reason
    // `MainWindow::paneLayoutState()` is encoded there: `SplitViewContainer::Mode` is a widget's
    // enum, and `core/` carrying its four spellings would be a `ui/` vocabulary in the domain layer
    // to hold a value that layer never reads.
    //
    // **The NAME, never the enumerator's number** -- the rule `SessionState`'s layout mode already
    // follows: an integer written into a file breaks the day somebody inserts a value into the
    // middle of the enum, and an unknown name is ignored rather than guessed at.
    QString splitState() const;
    void    applySplitState(const QString& state);

    // Reads the preferences a VIEW obeys and hands them to it. Public because it is what a case
    // drives after changing a setting, and because a settings change and a document open take the
    // same path rather than two that could differ (S2 T15).
    //
    // **TWO GROUPS, NOT ONE.** The eleven `pageDisplay/` keys, plus `performance/prefetchPages` --
    // which is a `performance/` key by its own nature and is read by the viewer all the same. The
    // first version of this subscribed to `PageDisplay` alone and the prefetch preference reached
    // nothing; the case that found it is `ui.performance/prefetchPages asks for pages beyond the
    // viewport`, which is why it asserts a HELD PAGE COUNT rather than that the value was stored.
    void applyViewSettings();

    // The ten `units/*` keys (S4 T8): the rulers' visibility and unit, the grid's appearance, and
    // the two snap switches. A second method rather than a tenth of `applyViewSettings`, because
    // the two groups are subscribed to separately and a `pageDisplay/` change must not repaint a
    // grid it did not move.
    void applyGuideSettings();
    // S6 T8: `commenting/stickyTool` onto every pane's tools and `commenting/popupBehaviour` onto the overlay.
    void applyCommentingSettings();

    RulerWidget* horizontalRuler() const noexcept { return horizontalRuler_; }
    RulerWidget* verticalRuler() const noexcept { return verticalRuler_; }
    QAbstractButton* rulerUnitButton() const noexcept { return rulerCorner_; }

    // The tab's text and the window title's `%1`: the file's name, derived rather than stored, so
    // there is no second copy to disagree with the path after a rename.
    QString title() const;

signals:
    // S6 T11 (D6-11): the find bar made an attachment hit current -- the window selects the file in its pane.
    void attachmentHitActivated(const QString& name);
    // A right-click on a ruler (`guideIndex` -1) or on a guide. `MainWindow` builds the menu; the
    // TARGET is already recorded on the view's `GridGuideLayer`, so the commands in it need no
    // argument -- see `GridGuideLayer::setContextGuide`.
    void guideMenuRequested(int guideIndex, QPoint global);

    // The split's focused pane changed, or a split was made or removed (S4 T9). `MainWindow`
    // re-points the status bar's `viewChanged` connection at it, because the chrome reports on the
    // view a person is in and a connection to a retired pane would report on nothing.
    void activeViewChanged(PageView* view);
    // S7 T17: the layers the screen hides changed -- the thumbnails and the Layers pane follow.
    void layerViewChanged();
    // The annotations the layers' view hides are others than they were (S8 guide I-01).
    void offScreenAnnotationsChanged();
    // S7 T18: the order overlay was turned on or off, or its boxes measured again.
    void orderOverlayChanged();

    // A pane of this tab was scrolled by the person rather than by a mirror (S4 T11). Forwarded
    // from `SplitViewContainer::scrolled`; `ui/shell/WindowArranger` is the only consumer, and it
    // mirrors onto the second view of this document in another window.
    void scrolled(PageView* leader);

    // A command, an undo or a redo changed the model; the revision has moved.
    void mutated();
    // S7 T3 (D7-3): a page command moved pages -- emitted BEFORE `mutated`, so a pane holding page indices
    // (the thumbnails' selection) carries them before it lays out the new order. `map` is valid for the call.
    void pagesRemapped(const core::PageMap& map);
    void dirtyChanged(bool dirty);
    // The recovery journal stopped recording -- said ONCE, the first time it is noticed (A-80).
    void recoveryUnavailable(const QString& reason);
    // S9 T7 (D9-14): a script was blocked, stopped or not run -- or, `text` empty, the report was cleared. `MainWindow`
    // shows it on the message bar while this tab is in front, under `javascript/warnBlockedScript`.
    void scriptReported(const QString& text, bool stopped);
    // S9 T7: a script's answer was taken back and applied (a case's wait).
    void scriptAnswered();
    // S9 T8: the form's calculations were judged at open (`calculationReport`).
    void calculationsReported();
    // S9 T9 (D9-20): an action step that is `MainWindow`'s -- a destination, a web address, a submit, a menu command, or
    // one only reported. `where`: the field it belongs to, or the document's title for its open action.
    void formAction(const core::FieldAction& action, const QString& where);
    // S9 T9: every queued action step has run.
    void actionsDone();

    // S5 T5 -- the selection's copy, forwarded from `SelectionOverlay` so that the one
    // `disconnect(document, …)` `MainWindow` makes when a tab leaves it covers these too. The shell
    // words them; `ui/viewer/` holds no catalog key.
    void selectionCopyProgress(int done, int total);
    void selectionCopied(int characters, int unmappedSkipped);
    void selectionNotExtractable(int unmappedSkipped);
    void selectionCopyCancelled();
    void selectionPresenceChanged(bool hasSelection);

    // S5 T11 -- Reflow view shown or left, so the chrome re-asks `view.reflow`'s checked state.
    void reflowChanged(bool reflowing);

    // S6 T5 -- an annotation change was refused (a lock, a page that cannot be edited, a kind this build
    // cannot draw), in the person's words; the selection or the properties bar changed, so the chrome
    // re-asks the commands that depend on them. S7 T4: and ANY edit taken back after it returned, because the
    // verify off the UI thread refused it (`CommandJournal::settle`).
    void annotationRefused(const QString& reason);
    // S6 T12 (D6-14): a measurement made in any pane, reading `reading` (the history has it already); a distance
    // measured to CALIBRATE, `points` long -- the shell asks what it is and sets the scale; and something the
    // measuring tools want said in the status bar (a page with too many paths to snap to), in the person's words.
    void measurementMade(const QString& reading);
    void calibrationMeasured(double points);
    void measureNotice(const QString& message);
    void annotationStateChanged();
    // S9 T6 (D9-12): something filling a field wants said in the status bar -- a rich-text field filled as plain text,
    // a value refused -- in the person's words. And the field with the keyboard changed, so the chrome re-asks.
    void formNotice(const QString& message);
    void formFocusChanged();

    // S5 T10 -- a snapshot from any pane of this tab reached the clipboard, or its raster failed;
    // forwarded from `PageView` for the same reason as the five above.
    void snapshotCopied(int width, int height, int dpi, bool reduced, int askedDpi);
    void snapshotFailed();
    void snapshotRefused();   // S8 T12 (D8-25): forwarded from every pane
    // S7 T9: a crop box dragged in any of this window's panes (`PageView::cropAsked`).
    void cropAsked(int page, core::PdfRect box);
    // S7 T12: a link's rectangle dragged, and a link clicked with the hand, in any of this window's panes.
    void linkAsked(int page, core::PdfRect box);
    void linkClicked(core::AnnotationId link);

protected:
    // S7 D7-42: the floating properties bar follows the page area's place and its own height.
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void build(const Recovery* recovery);
    // S7 D7-42: the properties bar laid over the top edge of the split, the split's width and its own height.
    void placePropertiesBar();
    void afterMutation();
    // Hands the engine `drawnHiddenLayers()` when it differs from what the engine draws now (D7-47(m)): at open, and after
    // every command, undo and redo -- a command can hide a parent (its default or its usage) or move a group under one.
    // Returns whether the view changed.
    bool refreshLayerView();
    // S8 guide I-01: the overlay told which annotations the view the engine was last handed hides.
    void refreshOffScreenAnnotations();
    core::Status handLayerView(const std::set<core::LayerId>& drawn);
    // S7 T3 (D7-3): every page index this window holds, carried through a page command's map.
    void remapPages(const core::PageMap& map, bool wasSearching);
    // Stage 6 T4 (D6-2): the journal's show step -- `IDocumentBackend::showEdits` for this tab's handle
    // and every companion's, so each engine draws the bytes Save would write.
    core::Status showEdits();

    // ---- The split (S4 T9) -------------------------------------------------------------------
    // A pane the container has just built: it is handed the document, both settings groups, and
    // the place its source pane is looking at. Splitting a window must show the same page twice,
    // and `PageView::setDocument` deliberately starts at page 1 -- so a pane that was adopted and
    // not positioned would send the person back to the top of the document.
    void adoptView(PageView* view);

    // The MODEL's pages for layout and the ENGINE's for each tile's rotation delta (D3-15), to one
    // pane. One function because a document reaches a pane from two places -- `build()` and
    // `adoptView()` -- and two spellings of D3-15 is two readings of it to keep in agreement.
    void handDocumentTo(PageView* view);

    // The rulers, the cursor readout and the guide menu follow ONE pane. Bound to the active view
    // and rebound when it changes; `unbindActiveView` is convention 10, because every one of those
    // connections is a lambda holding `this` on a child that outlives neither.
    void bindActiveView(PageView* view);
    void unbindActiveView();

    // Copies one pane's guides onto the others -- the active pane's, or since I-19 a frozen pane's
    // of a spreadsheet split, which is never active. A guide is a PAGE fact in PDF points (D4-7), so
    // it belongs to the document and shows in every pane; what is per-view is the DRAG, which is why
    // each `PageView` has a `GridGuideLayer` of its own in the first place.
    void mirrorGuides(PageView* source);

    // ---- The rulers (S4 T8) ----------------------------------------------------------------
    // Recomputes both mappings from the page in front of the person. Called on every `viewChanged`
    // -- which a scroll emits as well as a zoom, because `scrollContentsBy` writes the controller
    // and the controller's `changed` reaches `refresh()`.
    void updateRulerMappings();

    // The offset of the ACTIVE view's viewport within the split container -- which is what the two
    // rulers are aligned to in the grid. A scroll area draws a frame, so the two differ by a pixel
    // or two even with one pane, and a ruler out by two pixels reads the wrong number at exactly
    // the edge a person measures to. **With a split it is also the pane's own position** (S4 T9):
    // the bottom pane of a horizontal split starts partway down the vertical ruler, and that is
    // the number the ruler must use.
    QPoint viewportOffset() const;

    // A right-click on a ruler or on a guide, turned into `guideMenuRequested`. The MENU is
    // `MainWindow`'s: every item in it is an `ActionId` through `ActionFactory` (D1-7(a)), and the
    // factory belongs to the window rather than to a tab.
    void raiseGuideMenu(int guideIndex, QPoint global);

    // S4 T11. Points at the tab this one is a second view of, and is null in the tab that owns the
    // journal. `attachCompanion`/`detachCompanion` keep the two directions in step, and the leader's
    // destructor detaches every companion BEFORE its own `Document` goes -- a companion lays out
    // from that tree, and a pointer into a destroyed page tree is a paint away from a crash.
    void attachCompanion(DocumentWindow* companion);

    // Bookkeeping only -- the two directions of the link, undone. `detachFromLeader` is that plus
    // the re-read onto this tab's own handle, and the destructor wants only the first half.
    void unlinkFromLeader();
    void detachFromLeader();

    // The model page tree a pane lays out from: the leader's when this is a companion, this tab's
    // own otherwise, and null when there is no document. One function, because "which tree" is a
    // question `handDocumentTo` and `afterMutation` would otherwise each answer.
    const core::PageTree* modelPages() const;

    app::Services services_;
    QString path_;
    QString sourcePath_;
    QString attachmentName_;   // S6 T11: the attachment an attachment copy was opened from
    bool assembly_ = false;          // S7 T7: an extract's new document, until it is saved
    QString assembledSuggestion_;    // ... and where its Save As proposes to write
    core::DocumentHandle handle_;
    core::Revision revision_ = core::Revision::initial();
    bool protected_ = false;

    // S4 T11 -- `window.new`. Exactly one of these is ever non-empty.
    DocumentWindow*         leader_ = nullptr;
    QList<DocumentWindow*>  companions_;
    bool                    syncWithOtherWindows_ = true;

    // S4 T9. The page surface: one view, or up to four over the same document. Never null after
    // `build()`, and `view()` is its active pane.
    SplitViewContainer* split_ = nullptr;
    // S7 T17: each group's own state on this tab's screen -- set as the document opens (D7-47(a)), then by a person alone.
    std::optional<std::set<core::LayerId>> hiddenLayers_;
    // What the engine was last handed (D7-47(m)): none while it draws by the file's own rule.
    std::optional<std::set<core::LayerId>> handedLayers_;
    // S7 T18 (D7-48): the order overlay -- see `setOrderOverlay`.
    void refreshOrderOverlay();
    void applyOrderBoxes(std::vector<core::TagOrderBox> boxes);
    bool orderOverlay_ = false;
    bool orderStale_ = false;
    std::vector<core::TagOrderBox> orderBoxes_;
    std::unique_ptr<core::PageWorkRunner> orderRunner_;

    // S5 T5. A child, but deleted EXPLICITLY in the destructor -- after every pane has let go of it and
    // before the handle closes, because it holds text tickets on this document's handle.
    SelectionOverlay* selection_ = nullptr;
    SnapTargets* snapTargets_ = nullptr;     // S6 T12: the pages' paths the measuring tools snap to
    QStringList measurementHistory_;         // S6 T12: this session's readings, newest first, never written
public:
    // S6 T12: the readings measured in this tab this session, newest first -- the properties bar's history.
    const QStringList& measurementHistory() const noexcept { return measurementHistory_; }
    SnapTargets* snapTargets() const noexcept { return snapTargets_; }
private:

    // S5 T6. `core::text::DocumentIndex::EntryId`, attached in `build()` and detached in the destructor.
    std::uint64_t indexEntry_ = 0;

    // S5 T7. A child, deleted EXPLICITLY in the destructor before the selection overlay it paints through.
    FindReplaceBar* findBar_ = nullptr;

    // S6 T5. Both children, deleted EXPLICITLY in the destructor before the journal whose store the overlay reads.
    AnnotationOverlay* annotations_ = nullptr;
    FormOverlay* forms_ = nullptr;   // S9 T6
    // S9 T7 (`ui/shell/DocumentWindowScripts.cpp`): reset in the destructor BEFORE the overlay and the journal, so no
    // answer arrives for them; one still queued finds this window gone (a QPointer) and is dropped.
    std::unique_ptr<core::forms::DocumentScripts> scripts_;
    QString scriptReport_;
    bool scriptsStopped_ = false;
    int scriptAnswersTaken_ = 0;
    void startScripts();
    void runDocumentScripts();
    void pressButton(const core::WidgetRef& ref);
    // S9 T9 (`ui/shell/DocumentWindowActions.cpp`).
    struct ActionStep {
        core::FieldAction action;              // one step: its chain is in the queue after it
        std::optional<core::WidgetRef> ref;    // none: the document's open action
        QString trigger;
        QString where;
    };
    std::deque<ActionStep> actionQueue_;
    bool actionRunning_ = false;
    QStringList actionsRun_;
    std::optional<core::WidgetRef> lastFocused_;
    void runNextAction();
    void runOpenAction();
    void trackFormFocus();
    void dispatchScript(core::forms::ScriptEvent event, const QString& source, const QString& where,
                        std::function<void(const core::forms::ScriptAnswer&)> then = {});
    void takeScriptAnswer(const core::forms::ScriptAnswer& answer, const QString& where, const QString& trigger);
    // What one answer refused, into `lines`; true when it stopped the document's scripts. Its values are not taken.
    bool reportAnswer(const core::forms::ScriptAnswer& answer, const QString& where, const QString& trigger, QStringList& lines);
    void sayReport(const QStringList& lines, bool stopped);
    // S9 T8.
    struct QueuedCommit {
        core::FieldId id;
        core::FieldValue value;
        QString text;
    };
    std::deque<QueuedCommit> commits_;
    bool committing_ = false;
    bool calculates_ = false;
    QString calculationReport_;
    void startCalculations();
    bool takeCommit(std::size_t index, const core::FieldValue& value, const QString& text);
    void postNextCommit();
    void takeCommitAnswer(const core::FieldId& id, const core::forms::CommitAnswer& answer);
    void showCommitRefusal(const QString& text);
    void showScriptAlert(const core::forms::ScriptAlert& alert, std::function<void(int)> answer);
    PropertiesBar* propertiesBar_ = nullptr;
    bool placingPropertiesBar_ = false;   // S7 D7-42: a placement's own resize does not place again

    // S5 T11. The page surface -- the split and its rulers -- and the reflow that takes its place. The reflow
    // is a child, deleted EXPLICITLY in the destructor before the handle leaves the index: it holds text
    // requests on this document's entry.
    QWidget*    surface_ = nullptr;
    ReflowView* reflow_ = nullptr;

    // The pane the rulers and the cursor readout are connected to. A raw pointer to a child, kept
    // only so the connections can be undone -- which is the whole of convention 10.
    PageView* boundView_ = nullptr;

    // True while `mirrorGuides` is writing the followers. Since I-19 more than one pane's guides
    // are listened to, so a follower's own `changed` would otherwise mirror straight back.
    bool mirroringGuides_ = false;

    // S4 T8. Always constructed, shown only while `units/showRulers` is on: a ruler that is built
    // when the preference is turned on would have no mapping until the next view change, so the
    // first thing a person saw after `Ctrl+U` would be two blank strips.
    RulerWidget* horizontalRuler_ = nullptr;
    RulerWidget* verticalRuler_ = nullptr;
    QAbstractButton* rulerCorner_ = nullptr;

    // The `Settings` subscription, released in the destructor. Convention 10: a subscriber that
    // outlives the object it was installed for is a call into freed memory, and `Settings` outlives
    // every tab by construction -- it belongs to the composition root.
    int settingsSubscription_ = 0;

    // Stage 3 T10. Declared AFTER the view so they are destroyed BEFORE it: the journal's subscriptions
    // call into the view, and a journal outliving it would call into a destroyed widget.
    std::unique_ptr<core::CommandJournal> journal_;
    std::unique_ptr<core::RecoveryJournal> recovery_;
    std::unique_ptr<core::SaveCoordinator> coordinator_;
    bool recoveryReported_ = false;
    std::map<int, QString> conditions_;
    bool signedWarned_ = false;
    QByteArray copiedDigest_;
    core::CopiedPageReferences copiedReferences_;
    std::optional<core::ReplayReport> recoveryReport_;
    std::optional<core::Error> recoveryFailure_;
};

} // namespace rawpage::ui

#endif // RAWPAGE_UI_SHELL_DOCUMENTWINDOW_H
