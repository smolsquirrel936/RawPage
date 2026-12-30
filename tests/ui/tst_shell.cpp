// Stage 1 T9 -- ui/shell/{MainWindow,SidebarDock,StatusBar,Catalog}.
//
// Offscreen, so none of this judges appearance: whether the sidebar looks right docked at 280
// pixels, whether the placeholder surface reads well, and whether the auto-hide slide feels like
// anything are manual cases M-02 and M-09. What is asserted here is the structure underneath --
// that commands go through the registry, that the pane remembers its width, that the status bar
// tells the truth about having no document, and that D1-2's "no content sniffing" holds.

#include <catch2/catch_test_macros.hpp>

#include "app/Services.h"
#include "tests/ui/ShellFixture.h"
#include "core/cmd/ActionRegistry.h"
#include "core/LogBuffer.h"
#include "core/cmd/KeyBindingStore.h"
#include "core/settings/RecentFiles.h"
#include "core/settings/Settings.h"
#include "platform/platform.h"
#include "core/settings/SettingsSchema.h"
#include "ui/dialogs/PreferencesDialog.h"
#include "ui/shell/Catalog.h"
#include "ui/shell/MainWindow.h"
#include "ui/shell/QuickAccessToolbar.h"
#include "ui/shell/ActionFactory.h"
#include "ui/shell/RawPageAction.h"
#include "ui/shell/Ribbon.h"
#include "ui/shell/RibbonModel.h"
#include "ui/shell/SidebarDock.h"
#include "ui/shell/StatusBar.h"

#include <QApplication>
#include <QCoreApplication>
#include <QDir>
#include <QEnterEvent>
#include <QFile>
#include <QLabel>
#include <QLineEdit>
#include <QMouseEvent>
#include <QWheelEvent>
#include <QProgressBar>
#include <QTemporaryDir>
#include <QToolButton>

#include <set>

using namespace rawpage;

namespace {

// Everything a window needs, owned together so a case is four lines rather than fourteen. Note
// what is NOT here: no PDF engine and no OS bundle beyond an empty `Platform`, because that is the
// property flow A exists to produce -- MainWindow receives interfaces and could be built against
// mocks with no PDFium and no Win32.
struct Fixture : uitest::ShellFixture {
    // Every member and `services()` come from `tests/ui/ShellFixture.h` (S2 T13). They were seven
    // copies of the same eight fields until `app::Services` grew a render pipeline and the copies
    // became a seven-way edit; the header states what a fixture deliberately does NOT provide.
};

QString writeFile(const QTemporaryDir& directory, const QString& name, const QByteArray& contents)
{
    const QString path = QDir(directory.path()).filePath(name);
    QFile file(path);
    REQUIRE(file.open(QIODevice::WriteOnly));
    file.write(contents);
    file.close();
    return path;
}

} // namespace

TEST_CASE("the window registers exactly the actions it can service", "[shell]")
{
    Fixture fixture;
    ui::MainWindow window(fixture.services());

    // EIGHTY-SEVEN, and named. 371 ids are declared -- **361 until Stage 4 T7 added `tool.loupe`
    // and `view.autoScroll`, 363 until T8 added the three guide commands, 366 until T9 added the
    // four split ids, and 370 until T10 added `present.start`** (see their rows in
    // `ActionId.def`). An id that is declared and UNREGISTERED renders as a visible, disabled
    // control saying it is not built yet, which is the honest state; registering a stub handler
    // for the other 284 would make every one of them look available.
    //
    // Nineteen at Stage 1 T14. Three joined on 2026-08-31, each because a manual walk reached for
    // something the shell could do and could not be asked to do: `app.ribbonKeyTips` (I-42),
    // `ui.qatMoveLeft` / `ui.qatMoveRight` (I-43), and `ui.qatLock`, which arrived with
    // drag-to-reorder. Those three are the only ids Stage 1 ADDED to the 358 the plan declared.
    // **Twenty-five more at Stage 2 T14**: the §8 Viewer subset `Implementation-Plan.md` § Stage 2
    // lists, and not one id beyond it -- the rest of that table belongs to Stages 3 to 13 and stays
    // unregistered, which is asserted below rather than assumed. **Five more at Stage 3 T10**: `edit.undo`,
    // `edit.redo`, `page.rotate`, `file.save` and `file.saveAs` (`Stage3-Mutation-Plan.md` §6).
    // **Four more at Stage 4 T5**: `pane.thumbnails`, `page.goToSelected`, `page.thumbnailsLarger`
    // and `page.thumbnailsSmaller` -- the Thumbnails pane and the three §8 Page Thumbnails rows it
    // services. `page.rotate` is in that table too and is NOT a fifth: the pane reaches Stage 3's
    // registration by declaring its context, which is D4-1's claim made structural.
    // **Seven more at Stage 4 T6**: `pane.bookmarks` and `pane.destinations`, plus the five §8
    // Bookmarks rows that are NAVIGATION -- `bookmark.goTo`, `expand`, `collapse`, `expandAll`,
    // `collapseAll`. The other eight rows in that table are the EDITING ones and each needs a
    // `Command`, so they are Stage 7's and stay unregistered.
    // **Two more at Stage 4 T7**: `tool.loupe` and `view.autoScroll`, the stage's only two new
    // ids. `tool.hand`, `tool.select` and `tool.marqueeZoom` were already registered at Stage 2
    // T14 and T7 re-points them at `ToolController` rather than registering them again.
    // **`edit.cancel` is NOT among them** and that is deliberate -- it is §8's `Common` row, four
    // unbuilt contexts override it, and a registered-but-disabled command consumes the key.
    //
    // **Eight more at Stage 4 T8**: the three §8 chords that toggle a `units/*` row
    // (`view.toggleRulers`, `view.toggleGrid`, `view.toggleSnapToGrid`), `view.toggleGuides` and
    // `view.invertColors` -- both declared since Stage 1 and chordless -- and the three ids T8
    // declares, `view.lockGuide`, `view.deleteGuide` and `view.clearGuides`, because a menu item
    // is a command or it is a lambda the batch runner cannot reach (D1-7(a)).
    // **`view.pageBackground` is NOT among them**: substituting a page colour needs a colour pair
    // no declared key holds, so the id stays declared and unregistered and consumes nothing.
    //
    // **Five more at Stage 4 T9**: the three split modes (`window.split` is the HORIZONTAL one and
    // has been declared since Stage 1), `window.removeSplit` and `window.syncScroll`. Four of the
    // five are ids T9 declares, for the reason T7's two were declared -- `Features.md` §1.2 lists
    // the capability and a menu item that is a lambda is one the batch runner cannot reach. **None
    // of the five takes a §8 chord**, so no key changed hands.
    //
    // **Eight more at Stage 4 T10**: the WHOLE of `Features.md` §8's Full Screen table --
    // `present.exit`, `blankBlack`, `blankWhite`, `laserPointer`, `toggleCursor`, `autoAdvance`
    // and `nextMonitor`, every one of them declared at Stage 1 WITH ITS CHORD and registered by
    // nothing until now, so the table resolved `NotFound` and left its keys unconsumed -- plus
    // `present.start`, the one id T10 declares, because the seven all resolve in the `FullScreen`
    // context and nothing could otherwise enter it.
    //
    // **Two more at Stage 5 T5**: `edit.copy` and `edit.selectAll`, §8's COMMON rows for `Ctrl+C` and
    // `Ctrl+A`, declared since Stage 1 with their chords and registered by nothing until the text
    // selection existed to copy and to select (D5-9). No id is minted: one copy writes every flavour.
    //
    // **Eight more at Stage 5 T7**: the whole of `Features.md` §8's Find / Search table -- `find.find`
    // (also §8's Common `Ctrl+F`), `find.next`, `find.previous`, `find.jumpToResult`, `find.close` and the
    // three toggles -- every one declared at Stage 1 with its chord and registered by nothing until the
    // find bar existed (D5-14). No id is minted. `find.advancedSearch` was NOT among them: its pane is T9's.
    //
    // **One more at Stage 5 T9**: `find.advancedSearch`, §8's Global `Ctrl+Shift+F` (D5-15), declared at Stage 1
    // and registered once the Advanced Search pane existed to show (D5-13). No id is minted.
    //
    // **One more at Stage 5 T10**: `tool.snapshot`, §8's Viewer `S` (D5-11), declared at Stage 1 and asserted
    // ABSENT below from Stage 4 (D4-15) until the tool existed. No id is minted.
    //
    // **One more at Stage 5 T11**: `view.reflow`, §8's Viewer `Ctrl+4` (D5-16), declared at Stage 1 and asserted
    // ABSENT below -- as Stage 13's, until D4-15 moved it to Stage 5 -- until the reflow existed. No id is minted.
    //
    // **Three more at Stage 5 T13**: `compare.documents`, `nav.nextDifference` and `nav.prevDifference`, §8's
    // Viewer `Ctrl+Alt+C`, `Ctrl+]` and `Ctrl+[` (D5-18), declared at Stage 1 and registered once the comparison
    // existed to open and step through. No id is minted; `compare.showReport` stayed unregistered -- a report was
    // Stage 8's (D5-17, Q4) -- until Stage 8 T18 registered it (D8-30).
    //
    // **One more on 2026-10-03, on the user's request**: `view.cycleRulerUnit`, the rulers' corner box
    // pressed. MINTED, chordless -- the id exists so the tool finder and the batch runner reach what the
    // box does (D1-7(a)); 374 ids are declared.
    //
    // **Eighteen more at Stage 6 T5** (D6-9): the fourteen annotation-tool arming chords, §8's Viewer
    // `Ctrl+Alt+M` … `Ctrl+Alt+K` since Q1; `annot.keepToolSelected` (`K`) and `annot.deleteSelected`
    // (`Delete`) in Annotation tools; and `Ctrl+E` twice -- `view.togglePropertiesBar` in the Viewer and
    // `annot.properties` in Annotation tools, one bar -- both UNREGISTERED again at Stage 7 D7-42 (2026-11-22), when the
    // bar began to show itself and `Ctrl+E` was withdrawn from §8. No id is minted. `annot.finishShape` and
    // `annot.setToolDefault` stay unregistered (T8), as `edit.cancel` does (Stage 4's I-06).
    //
    // **Three more at Stage 6 T6** (D6-12): `annot.squiggly`, declared at Stage 1, and the two text edits
    // MINTED chordless -- `annot.replaceText` and `annot.insertText` -- the three tools no §8 chord arms;
    // 376 ids are declared.
    //
    // **Two more at Stage 6 T7** (D6-8): `annot.callout`, declared at Stage 1, and the typewriter MINTED
    // chordless -- `annot.typewriter` -- the two typed kinds beside the text box; 377 ids are declared.
    //
    // **Six more at Stage 6 T8** (D6-13, D6-35): `annot.arrow`, `annot.polyline` and `annot.eraser`, declared
    // at Stage 1, and the cloud MINTED chordless -- `annot.cloud` -- the four tools no §8 chord arms; and the
    // two Annotation tools rows T5 left for T8, `annot.finishShape` (`Enter`) and `annot.setToolDefault`
    // (`Ctrl+Alt+Enter`); 378 ids are declared.
    //
    // **Fifteen more at Stage 6 T9** (D6-12): the Comments pane -- `pane.comments` (`Ctrl+Shift+C`), the eight
    // Comments pane rows (`comment.openEditor`, `comment.editInPlace`, `comment.reply`, `comment.delete`,
    // `comment.toggleCheckmark`, `comment.setStatus`, `find.inComments`), `nav.nextComment` and
    // `nav.prevComment` (Viewer and Comments rows), `comment.deleteAll`, `comment.filter`, `comment.sort`, and the
    // two MINTED chordless -- `comment.deleteMatching` and `comment.numbering`; 380 ids are declared.
    //
    // **Two more at Stage 6 T10** (D6-16, D6-22): `annot.customStamp` -- the custom-stamp dialog, declared at
    // Stage 1 -- and `edit.paste`, §8's Common `Ctrl+V`, an image on the clipboard placed as an image stamp (its
    // annotation half T13's); nothing minted, 380 ids are declared.
    //
    // **Six more at Stage 6 T11** (D6-17): `pane.attachments` -- §8's Global `Ctrl+Shift+A` -- `annot.attachFile`,
    // both declared at Stage 1, and the Attachments pane's four MINTED chordless -- `attachment.open`,
    // `attachment.extract`, `attachment.add` and `attachment.delete`; 384 ids are declared.
    //
    // **Four more at Stage 6 T12** (D6-14): `annot.measurePerimeter` and `annot.measurementScale`, both declared at
    // Stage 1, and two MINTED chordless -- `annot.dimension` (a dimension callout) and `annot.measureCalibrate`; 386
    // ids are declared.
    //
    // **Four more at Stage 6 T13** (D6-20, D6-21, D6-22): `comment.import` and `comment.export`, declared at Stage
    // 1, `edit.cut` -- §8's Common `Ctrl+X`, annotations cut -- and the migration MINTED chordless,
    // `comment.migrate`; 387 ids are declared.
    //
    // **Two more at Stage 6 T14** (D6-18): the sound tools, both MINTED chordless -- `annot.recordAudio` and
    // `annot.attachAudio`; `redact.mark` arms the redaction tool it has armed since T5, which now makes marks. 389 ids are
    // declared.
    //
    // **One more at Stage 7 T6** (D7-25): `file.saveACopy`, declared since Stage 1, registered with the rewrite it
    // writes. 389 ids are declared.
    //
    // **Two more at Stage 7 T7** (D7-5, D7-30): `page.extract` and `page.split`, both declared since Stage 1, each
    // opening its dialog in `ui/dialogs/PageOpsDialogs`. Neither is a command. 389 ids are declared.
    //
    // **Ten more at Stage 7 T8** (D7-13): `page.selectAll`, `.delete`, `.cut`, `.copy`, `.paste`, `.moveEarlier`,
    // `.moveLater`, `.duplicate`, `.insert` and `.replace`, all declared since Stage 1 (`MainWindowPages.cpp`). 389 ids
    // are declared.
    //
    // **Six more at Stage 7 T9** (D7-15, D7-32): `page.crop` (the crop tool), `page.resize` and `page.renumber`, declared
    // since Stage 1, and the three it MINTED -- `page.setBoxes`, `page.embedThumbnails` and `page.removeThumbnails`
    // (`Stage7-Assembly-Plan.md` §4's *minted where a surface needs one*). 392 ids are declared.
    //
    // **One more at Stage 7 T10** (D7-16): `merge.documents`, declared since Stage 1, a Global command that opens
    // `ui/dialogs/MergeDialog` and needs no document (`MainWindowMerge.cpp`). Not a command. 392 ids are declared.
    // **Thirteen more at Stage 7 T11** (D7-10, D7-11, `MainWindowBookmarks.cpp`): the eight editing rows of §8's
    // Bookmarks table, `bookmark.generate`, and the minted `.properties`, `.import`, `.export` and `.tableOfContents`.
    // **Eight more at Stage 7 T12** (D7-12, D7-35, `MainWindowLinks.cpp`): `link.create`, `.edit`, `.delete`,
    // `.autoDetect` and the minted `.verify`, and `destination.create`, `.rename` and `.delete`. **Nine more at Stage 7
    // T17** (D7-9, `MainWindowLayers.cpp`): `pane.layers`, `layer.show`, `.hide`, `.lock`, `.merge`, `.properties` and the
    // minted `.create`, `.delete` and `.rename` -- `layer.flatten` stays unregistered (Q2). **Six more at Stage 7 T18**
    // (D7-48, `MainWindowTags.cpp`): `pane.tags`, `tag.retype`, `.move`, `.setLanguage`, `.orderOverlay` and the minted
    // `.export` -- `tag.autoTag` and `tag.markArtifact` stay unregistered (Q2). 405 ids are declared (re-counted from `core/cmd/ActionId.def` at Stage 9 T9; 401 was stale by then).
    //
    // The count is asserted as well as the names on purpose: a name-only check stays green when a
    // forty-ninth registration is added by accident, and "the window registers exactly what it can
    // service" is a claim about the whole set rather than about four members of it.
    CHECK(fixture.actions.registeredCount() == 264);   // 214 until S7 D7-42 unregistered the two `Ctrl+E` toggles;
                                                       // +2 at S9 T9 (`MainWindowFormActions.cpp`: `form.reset`, declared since
                                                       //   Stage 1, and the minted `form.clearOnOpen`, D9-20);
                                                       // +8 at S9 T6 (`MainWindowForms.cpp`: the six *Forms -- Fill*
                                                       //   commands, `form.highlightFields` and `pane.fields`, D9-9, D9-10);
                                                       // +1 at S8 T18 (`compare.showReport`, declared since Stage 1 -- the comparison's report, D8-30);
                                                       // +1 at S8 T17 (`comment.summarize`, declared since Stage 1 -- the comments summary, D8-29);
                                                       // +2 at S8 T16 (`export.excel` and `export.powerPoint`, declared since
                                                       //   Stage 1 -- Excel and PowerPoint out, D8-27);
                                                       // +1 at S8 T15 (`export.word`, declared since Stage 1 -- Word out, D8-27);
                                                       // +3 at S8 T14 (`export.text` and `export.html`, declared since
                                                       //   Stage 1, and the minted `export.rtf` -- text out, D8-26);
                                                       // +1 at S8 T13 (`file.print`, declared since Stage 1, D8-24);
                                                       // +1 at S8 T10 (`save.checkConformance`, the conformance report);
                                                       // +1 at S8 T11 (`save.conformance`, a conforming copy);
                                                       // +2 at S8 T12 (`export.image`, declared since Stage 1, and the
                                                       //   minted `export.images` -- pictures out, D8-22, D8-23);
                                                       // +5 at S7 T14 (`headerFooter.add/update/remove`, `bates.add/remove`);
                                                       // +3 at S7 T15 (`watermark.add/update/remove`);
                                                       // +2 at S7 T16 (`imposition.booklet`, `imposition.nUp`);
                                                       // +9 at S7 T17 (`pane.layers` and eight `layer.*`);
                                                       // +6 at S7 T18 (`pane.tags` and five `tag.*`)
                                                       // +1 at S8 T5 (`file.revert`, D8-10)
                                                       // +1 at S8 T6 (`save.flatten`, D8-11)
                                                       // +2 at S8 T9 (`save.optimize`, `save.reduceSize`, D8-17)
    CHECK(fixture.actions.isRegistered(core::ActionId::ImpositionBooklet));      // S7 T16
    CHECK(fixture.actions.isRegistered(core::ActionId::ImpositionNUp));          // S7 T16
    CHECK(fixture.actions.isRegistered(core::ActionId::WatermarkRemove));        // S7 T15
    CHECK(fixture.actions.isRegistered(core::ActionId::LinkVerify));             // S7 T12, minted
    CHECK(fixture.actions.isRegistered(core::ActionId::DestinationRename));      // S7 T12
    CHECK(fixture.actions.isRegistered(core::ActionId::MergeDocuments));         // S7 T10
    CHECK(fixture.actions.isRegistered(core::ActionId::PageCrop));               // S7 T9
    CHECK(fixture.actions.isRegistered(core::ActionId::PageSetBoxes));           // S7 T9, minted
    CHECK(fixture.actions.isRegistered(core::ActionId::PageEmbedThumbnails));    // S7 T9, minted
    CHECK(fixture.actions.isRegistered(core::ActionId::PageDelete));             // S7 T8
    CHECK(fixture.actions.isRegistered(core::ActionId::PageReplace));            // S7 T8
    CHECK(fixture.actions.isRegistered(core::ActionId::PageExtract));            // S7 T7
    CHECK(fixture.actions.isRegistered(core::ActionId::PageSplit));              // S7 T7
    CHECK(fixture.actions.isRegistered(core::ActionId::FileSaveACopy));          // S7 T6
    CHECK(fixture.actions.isRegistered(core::ActionId::AnnotRecordAudio));       // S6 T14
    CHECK(fixture.actions.isRegistered(core::ActionId::AnnotAttachAudio));       // S6 T14
    CHECK(fixture.actions.isRegistered(core::ActionId::RedactMark));             // S6 T5, makes marks since T14
    CHECK(fixture.actions.isRegistered(core::ActionId::CommentImport));          // S6 T13
    CHECK(fixture.actions.isRegistered(core::ActionId::CommentExport));          // S6 T13
    CHECK(fixture.actions.isRegistered(core::ActionId::CommentMigrate));         // S6 T13
    CHECK(fixture.actions.isRegistered(core::ActionId::EditCut));                // S6 T13
    CHECK(fixture.actions.isRegistered(core::ActionId::AnnotMeasurePerimeter));  // S6 T12
    CHECK(fixture.actions.isRegistered(core::ActionId::AnnotMeasurementScale));  // S6 T12
    CHECK(fixture.actions.isRegistered(core::ActionId::AnnotDimension));         // S6 T12
    CHECK(fixture.actions.isRegistered(core::ActionId::AnnotMeasureCalibrate));  // S6 T12
    CHECK(fixture.actions.isRegistered(core::ActionId::PaneAttachments));        // S6 T11
    CHECK(fixture.actions.isRegistered(core::ActionId::AnnotAttachFile));        // S6 T11
    CHECK(fixture.actions.isRegistered(core::ActionId::AttachmentOpen));         // S6 T11
    CHECK(fixture.actions.isRegistered(core::ActionId::AttachmentExtract));      // S6 T11
    CHECK(fixture.actions.isRegistered(core::ActionId::AttachmentAdd));          // S6 T11
    CHECK(fixture.actions.isRegistered(core::ActionId::AttachmentDelete));       // S6 T11
    CHECK(fixture.actions.isRegistered(core::ActionId::AnnotCustomStamp));       // S6 T10
    CHECK(fixture.actions.isRegistered(core::ActionId::EditPaste));              // S6 T10
    CHECK(fixture.actions.isRegistered(core::ActionId::AnnotArrow));             // S6 T8
    CHECK(fixture.actions.isRegistered(core::ActionId::AnnotPolyline));          // S6 T8
    CHECK(fixture.actions.isRegistered(core::ActionId::AnnotCloud));             // S6 T8
    CHECK(fixture.actions.isRegistered(core::ActionId::AnnotEraser));            // S6 T8
    CHECK(fixture.actions.isRegistered(core::ActionId::AnnotCallout));           // S6 T7
    CHECK(fixture.actions.isRegistered(core::ActionId::AnnotTypewriter));        // S6 T7
    CHECK(fixture.actions.isRegistered(core::ActionId::AnnotSquiggly));          // S6 T6
    CHECK(fixture.actions.isRegistered(core::ActionId::AnnotReplaceText));       // S6 T6
    CHECK(fixture.actions.isRegistered(core::ActionId::AnnotInsertText));        // S6 T6
    CHECK(fixture.actions.isRegistered(core::ActionId::AnnotHighlight));         // S6 T5
    CHECK(fixture.actions.isRegistered(core::ActionId::RedactMark));             // S6 T5
    CHECK_FALSE(fixture.actions.isRegistered(core::ActionId::ViewTogglePropertiesBar)); // S6 T5; gone at S7 D7-42
    CHECK_FALSE(fixture.actions.isRegistered(core::ActionId::AnnotProperties));        // S6 T5; gone at S7 D7-42
    CHECK(fixture.actions.isRegistered(core::ActionId::AnnotDeleteSelected));    // S6 T5
    CHECK(fixture.actions.isRegistered(core::ActionId::AnnotKeepToolSelected));  // S6 T5
    CHECK(fixture.actions.isRegistered(core::ActionId::AnnotFinishShape));       // S6 T8
    CHECK(fixture.actions.isRegistered(core::ActionId::AnnotSetToolDefault));    // S6 T8
    CHECK(fixture.actions.isRegistered(core::ActionId::ViewCycleRulerUnit));  // 2026-10-03
    CHECK(fixture.actions.isRegistered(core::ActionId::CompareDocuments));    // S5 T13
    CHECK(fixture.actions.isRegistered(core::ActionId::NavNextDifference));   // S5 T13
    CHECK(fixture.actions.isRegistered(core::ActionId::NavPrevDifference));   // S5 T13
    CHECK(fixture.actions.isRegistered(core::ActionId::CompareShowReport));   // S8 T18
    CHECK(fixture.actions.isRegistered(core::ActionId::EditCopy));        // S5 T5
    CHECK(fixture.actions.isRegistered(core::ActionId::FindFind));        // S5 T7
    CHECK(fixture.actions.isRegistered(core::ActionId::FindClose));       // S5 T7
    CHECK(fixture.actions.isRegistered(core::ActionId::FindToggleRegex)); // S5 T7
    CHECK(fixture.actions.isRegistered(core::ActionId::FindAdvancedSearch));   // S5 T9
    CHECK(fixture.actions.isRegistered(core::ActionId::EditSelectAll));   // S5 T5
    CHECK(fixture.actions.isRegistered(core::ActionId::ViewToggleSidebar));
    CHECK(fixture.actions.isRegistered(core::ActionId::ViewFullScreen));
    CHECK(fixture.actions.isRegistered(core::ActionId::FileQuit));
    CHECK(fixture.actions.isRegistered(core::ActionId::ViewToggleRibbon));   // T10

    // T11's five. `ui.customize` is NOT among them and that is the point of checking the count as
    // well as the names: the customization dialog is T14, and its menu item is offered disabled
    // rather than wired to a handler that opens nothing.
    CHECK(fixture.actions.isRegistered(core::ActionId::AppToolFinder));
    CHECK(fixture.actions.isRegistered(core::ActionId::UiQatAdd));
    CHECK(fixture.actions.isRegistered(core::ActionId::UiQatRemove));
    CHECK(fixture.actions.isRegistered(core::ActionId::UiQatPlacement));
    CHECK(fixture.actions.isRegistered(core::ActionId::UiResetCustomization));
    CHECK_FALSE(fixture.actions.isRegistered(core::ActionId::UiCustomize));

    // T12's eight: the documents and the windows.
    CHECK(fixture.actions.isRegistered(core::ActionId::FileOpen));
    CHECK(fixture.actions.isRegistered(core::ActionId::FileClose));
    CHECK(fixture.actions.isRegistered(core::ActionId::FileCloseAll));
    CHECK(fixture.actions.isRegistered(core::ActionId::WindowNextTab));
    CHECK(fixture.actions.isRegistered(core::ActionId::WindowPrevTab));
    CHECK(fixture.actions.isRegistered(core::ActionId::WindowNext));
    CHECK(fixture.actions.isRegistered(core::ActionId::WindowPrev));
    CHECK(fixture.actions.isRegistered(core::ActionId::WindowNew));

    // S4 T9's five -- the split, which is panes inside ONE window and is a different thing from
    // arranging windows (D4-13).
    CHECK(fixture.actions.isRegistered(core::ActionId::WindowSplit));
    CHECK(fixture.actions.isRegistered(core::ActionId::WindowSplitVertical));
    CHECK(fixture.actions.isRegistered(core::ActionId::WindowSpreadsheetSplit));
    CHECK(fixture.actions.isRegistered(core::ActionId::WindowRemoveSplit));
    CHECK(fixture.actions.isRegistered(core::ActionId::WindowSyncScroll));
    // S4 T11's five. `window.tileHorizontal`, `window.tileVertical` and `window.cascade` were
    // DECLARED from Stage 1 and registered by nothing until now -- this case asserted their absence
    // for three stages, which is what kept somebody from completing the ribbon group with a handler
    // that arranged nothing. `window.merge` and `window.list` are the two ids T11 mints.
    CHECK(fixture.actions.isRegistered(core::ActionId::WindowTileHorizontal));
    CHECK(fixture.actions.isRegistered(core::ActionId::WindowTileVertical));
    CHECK(fixture.actions.isRegistered(core::ActionId::WindowCascade));
    CHECK(fixture.actions.isRegistered(core::ActionId::WindowMerge));
    CHECK(fixture.actions.isRegistered(core::ActionId::WindowList));

    // S4 T10's eight, and **T12's two beneath them**. `view.readingMode` was the absence this block
    // asserted from T10 until T12 built it -- it is in the same ribbon group as `view.fullScreen`,
    // which is exactly the neighbourly pressure the count keeps honest -- and the absence has now
    // become a presence in the same change as the registration, which is what that comment was for.
    CHECK(fixture.actions.isRegistered(core::ActionId::PresentStart));
    CHECK(fixture.actions.isRegistered(core::ActionId::PresentExit));
    CHECK(fixture.actions.isRegistered(core::ActionId::PresentBlankBlack));
    CHECK(fixture.actions.isRegistered(core::ActionId::PresentLaserPointer));
    CHECK(fixture.actions.isRegistered(core::ActionId::PresentNextMonitor));
    CHECK(fixture.actions.isRegistered(core::ActionId::ViewReadingMode));             // T12
    CHECK(fixture.actions.isRegistered(core::ActionId::FileDocumentProperties));      // T12

    // T14's two: the Preferences dialog and the log pane. `log.openFolder` is deliberately NOT
    // among them -- the folder belongs to `app/LogFile` and `ui/` looks outward to exactly two
    // files, so opening it would have widened that list for a convenience. Checking the count as
    // well as the names is what makes that absence an assertion rather than a comment.
    CHECK(fixture.actions.isRegistered(core::ActionId::FilePreferences));
    CHECK(fixture.actions.isRegistered(core::ActionId::PaneLog));
    CHECK_FALSE(fixture.actions.isRegistered(core::ActionId::LogOpenFolder));

    // S2 T14's twenty-five: the §8 Viewer subset. Spot-checked across all four groups it covers --
    // zoom, navigation, the view's own rotation, the layout modes and the three tools -- rather
    // than listed in full, because the COUNT above is what makes the set exact and a second copy of
    // the list here would be a copy of `registerViewerActions()` rather than a check on it.
    CHECK(fixture.actions.isRegistered(core::ActionId::ViewZoomIn));
    CHECK(fixture.actions.isRegistered(core::ActionId::ViewFitWidth));
    CHECK(fixture.actions.isRegistered(core::ActionId::ViewActualSize));
    CHECK(fixture.actions.isRegistered(core::ActionId::NavNextPage));
    CHECK(fixture.actions.isRegistered(core::ActionId::NavGoToPage));
    CHECK(fixture.actions.isRegistered(core::ActionId::ViewRotateViewCw));
    CHECK(fixture.actions.isRegistered(core::ActionId::ViewTwoUp));
    CHECK(fixture.actions.isRegistered(core::ActionId::ToolHand));

    // AND THE REST OF THE §8 VIEWER TABLE IS NOT REGISTERED, which is the half that keeps the
    // subset honest. `Stage2-Rendering-Plan.md` §10 names these as Stages 3 to 13's, and a stage
    // that implements MOST of a context's table invites someone to complete it -- so the absence is
    // an assertion rather than a note.
    CHECK(fixture.actions.isRegistered(core::ActionId::ViewReflow));              // S5 T11 (D5-16), once S13's
    CHECK(fixture.actions.isRegistered(core::ActionId::PageRotate));              // S3 T10 -- see below
    CHECK(fixture.actions.isRegistered(core::ActionId::EditUndo));
    CHECK(fixture.actions.isRegistered(core::ActionId::EditRedo));
    CHECK(fixture.actions.isRegistered(core::ActionId::FileSave));
    CHECK(fixture.actions.isRegistered(core::ActionId::FileSaveAs));
    CHECK(fixture.actions.isRegistered(core::ActionId::ToolSnapshot));            // S5 T10 (D5-11)
    CHECK(fixture.actions.isRegistered(core::ActionId::NavNextComment));          // S6 T9 (D6-12)
    CHECK(fixture.actions.isRegistered(core::ActionId::CommentSummarize));        // S8 T17 (D8-29)
    CHECK_FALSE(fixture.actions.isRegistered(core::ActionId::EditConvertToWritable));  // Write mode, S13

    // S4 T5's FOUR: the Thumbnails pane and the three §8 Page Thumbnails rows it services. The
    // other nine rows in that table needed a `Command` and were Stage 7's: `page.extract` at T7 and
    // the other eight at T8, so the two Stage 4 checked are registered now (`tst_thumbnailsedit`).
    CHECK(fixture.actions.isRegistered(core::ActionId::PaneThumbnails));
    CHECK(fixture.actions.isRegistered(core::ActionId::PageGoToSelected));
    CHECK(fixture.actions.isRegistered(core::ActionId::PageThumbnailsLarger));
    CHECK(fixture.actions.isRegistered(core::ActionId::PageThumbnailsSmaller));
    CHECK(fixture.actions.isRegistered(core::ActionId::PageSelectAll));           // S7 T8
    CHECK(fixture.actions.isRegistered(core::ActionId::PageDelete));              // S7 T8

    // And the five panes whose MODELS do not exist are not registered either (D4-2): a pane
    // cannot precede its model, and a chord that opened an empty dock would be indistinguishable
    // from a pane that is broken. `pane.bookmarks` and `pane.destinations` arrive at T6, `pane.comments`
    // at Stage 6 T9, `pane.attachments` at T11.
    CHECK(fixture.actions.isRegistered(core::ActionId::PaneComments));            // S6 T9
    CHECK(fixture.actions.isRegistered(core::ActionId::PaneAttachments));         // S6 T11
    CHECK_FALSE(fixture.actions.isRegistered(core::ActionId::PaneSignatures));    // S11
    CHECK(fixture.actions.isRegistered(core::ActionId::PaneLayers));              // S7 T17 (D7-9)
    CHECK_FALSE(fixture.actions.isRegistered(core::ActionId::LayerFlatten));      // Stage 10's (Q2)
    CHECK(fixture.actions.isRegistered(core::ActionId::PaneTags));                // S7 T18 (D7-48)
    CHECK(fixture.actions.isRegistered(core::ActionId::TagExport));               // S7 T18, minted
    CHECK_FALSE(fixture.actions.isRegistered(core::ActionId::TagAutoTag));        // Stage 10's (Q2)
    CHECK_FALSE(fixture.actions.isRegistered(core::ActionId::TagMarkArtifact));   // Stage 10's (Q2)

    // S4 T6's SEVEN: the two navigation panes and the five §8 Bookmarks rows that navigate.
    CHECK(fixture.actions.isRegistered(core::ActionId::PaneBookmarks));
    CHECK(fixture.actions.isRegistered(core::ActionId::PaneDestinations));
    CHECK(fixture.actions.isRegistered(core::ActionId::BookmarkGoTo));
    CHECK(fixture.actions.isRegistered(core::ActionId::BookmarkExpand));
    CHECK(fixture.actions.isRegistered(core::ActionId::BookmarkCollapse));
    CHECK(fixture.actions.isRegistered(core::ActionId::BookmarkExpandAll));
    CHECK(fixture.actions.isRegistered(core::ActionId::BookmarkCollapseAll));

    // And since Stage 7 T11 the eight EDITING rows of the same table too, each a bookmark command (D7-10) --
    // `tst_bookmarksedit` presses every one; `tst_panes` presses them on a document that may not be edited.
    CHECK(fixture.actions.isRegistered(core::ActionId::BookmarkRename));    // S7 T11
    CHECK(fixture.actions.isRegistered(core::ActionId::BookmarkDelete));    // S7 T11
    CHECK(fixture.actions.isRegistered(core::ActionId::BookmarkNew));       // S7 T11

    // S4 T7's two, and the one that must stay absent.
    CHECK(fixture.actions.isRegistered(core::ActionId::ToolLoupe));
    CHECK(fixture.actions.isRegistered(core::ActionId::ViewAutoScroll));
    CHECK(fixture.actions.isRegistered(core::ActionId::ToolHand));        // S2 T14, re-pointed
    CHECK_FALSE(fixture.actions.isRegistered(core::ActionId::EditCancel));
    CHECK(fixture.actions.isRegistered(core::ActionId::ToolSnapshot));   // S5 T10 -- absent from S4 (D4-15) until here

    // The distinction A-22 pinned down at T3, seen from the shell: a command that has not arrived
    // yet is NotFound, not a silent no-op. `export.epub` is declared and unregistered by decision -- EPUB is the
    // roadmap's deferral (`Stage8-SaveExport-Plan.md` §11); it used to be `file.open`, which T12 registered, then
    // `file.save`, which Stage 3 T10 did, then `file.print`, which Stage 8 T13 did.
    const core::Result<void> notYet =
        fixture.actions.dispatch(core::ActionId::ExportEpub, core::KeyContext::Global);
    REQUIRE_FALSE(notYet);
    CHECK(notYet.error().code == core::ErrorCode::NotFound);

    // AND THE OTHER HALF OF THAT DISTINCTION, which T12 made load-bearing rather than academic.
    // `file.open` exists and raises a modal file picker, and there is nobody to look at one under
    // `offscreen` -- so it is registered, disabled, and refused with `Unavailable`. Without that
    // predicate this very dispatch hung the suite for ten minutes (issue I-23); with it, a headless
    // caller gets an answer it can tell apart from a typo.
    const core::Result<void> noUser =
        fixture.actions.dispatch(core::ActionId::FileOpen, core::KeyContext::Global);
    REQUIRE_FALSE(noUser);
    CHECK(noUser.error().code == core::ErrorCode::Unavailable);
}

TEST_CASE("the real window, shown, has no action that bypasses the registry", "[shell]")
{
    // D1-7(b) against the ACTUAL subject rather than a fixture. tst_actionwiring plants violations
    // to prove the check can fail; this proves the product passes it -- and the two together are
    // the pair, because either alone is satisfiable by a check that always answers the same way.
    //
    // show() matters. The self-check runs from MainWindow::showEvent, so a suite that never showed
    // the window would leave the assertion in the product untested no matter how many actions it
    // built. In a debug build the Q_ASSERT_X inside that handler fires here first; this CHECK is
    // what makes the release build report it too.
    Fixture fixture;
    ui::MainWindow window(fixture.services());
    window.show();

    const QList<QString> complaints = ui::ActionFactory::wiringComplaints(&window);
    for (const QString& complaint : complaints) UNSCOPED_INFO(complaint.toStdString());
    CHECK(complaints.isEmpty());

    // And the ribbon really is on the window rather than merely constructed -- 197 controls (S4 T9
    // added four to the View tab's window group and T10 one more), every
    // one of them a RawPageAction, which is what makes the check above a meaningful sample. Since
    // T11 the Quick Access Toolbar's buttons carry actions too, so the figure is the ribbon's
    // controls PLUS the toolbar's commands: naming both is what keeps this a census rather than a
    // number somebody adjusted until it matched.
    REQUIRE(window.ribbon() != nullptr);
    REQUIRE(window.quickAccessToolbar() != nullptr);
    CHECK(window.findChildren<ui::RawPageAction*>().size()
          == ui::ribbon::shipped().spec.controlCount()
                 + static_cast<qsizetype>(window.quickAccessToolbar()->commands().size()));
}

TEST_CASE("toggling the sidebar goes through the registry and keeps its width", "[shell]")
{
    Fixture fixture;
    ui::MainWindow window(fixture.services());
    ui::SidebarDock* sidebar = window.sidebar();
    REQUIRE(sidebar != nullptr);

    sidebar->setRememberedWidth(317);
    REQUIRE(sidebar->isVisible() == false);   // nothing is shown until show(); the state is what matters

    // Dispatched, not called. If this ever becomes `window.toggleSidebar()`, the ribbon (T10), the
    // chord (T13) and the batch runner (Stage 14) each need their own path to the same behaviour.
    REQUIRE(fixture.actions.dispatch(core::ActionId::ViewToggleSidebar, core::KeyContext::Global));
    REQUIRE(fixture.actions.dispatch(core::ActionId::ViewToggleSidebar, core::KeyContext::Global));

    // The width survived the round trip. Losing it is the defect people notice within a minute and
    // report as "the sidebar keeps resizing itself".
    CHECK(sidebar->rememberedWidth() == 317);
}

TEST_CASE("a width of zero is never remembered", "[shell]")
{
    Fixture fixture;
    ui::MainWindow window(fixture.services());
    ui::SidebarDock* sidebar = window.sidebar();

    const int before = sidebar->rememberedWidth();
    sidebar->setRememberedWidth(0);
    sidebar->setRememberedWidth(-40);

    // Zero and negative are what a collapsing splitter reports on its way out. Recording either
    // means the pane comes back invisible, and an invisible pane reads as a broken build.
    CHECK(sidebar->rememberedWidth() == before);
}

TEST_CASE("auto-hide and pin round trip and peeking is not a state change", "[shell]")
{
    Fixture fixture;
    ui::MainWindow window(fixture.services());
    ui::SidebarDock* sidebar = window.sidebar();
    window.show();

    REQUIRE_FALSE(sidebar->isAutoHidden());

    sidebar->setAutoHidden(true);
    CHECK(sidebar->isAutoHidden());
    CHECK_FALSE(sidebar->isVisible());

    // Peeking reveals it WITHOUT pinning it. Conflating the two is why a pane you glanced at stays
    // open for the rest of the session.
    sidebar->peek();
    CHECK(sidebar->isPeeking());
    CHECK(sidebar->isAutoHidden());

    sidebar->unpeek();
    CHECK_FALSE(sidebar->isPeeking());
    CHECK_FALSE(sidebar->isVisible());

    sidebar->setAutoHidden(false);
    CHECK_FALSE(sidebar->isAutoHidden());
    CHECK(sidebar->isVisible());

    // Idempotent both ways, because the strip, the title-bar button and (from T10) the ribbon all
    // set it and none of them knows what the others just did.
    sidebar->setAutoHidden(false);
    CHECK(sidebar->isVisible());
}

TEST_CASE("the edge strip appears only on the side the pane is docked to", "[shell]")
{
    Fixture fixture;
    ui::MainWindow window(fixture.services());
    window.show();

    auto* left = window.findChild<QToolButton*>(QStringLiteral("sidebarStripLeft"));
    auto* right = window.findChild<QToolButton*>(QStringLiteral("sidebarStripRight"));
    REQUIRE(left != nullptr);
    REQUIRE(right != nullptr);

    CHECK_FALSE(left->isVisible());
    CHECK_FALSE(right->isVisible());

    window.sidebar()->setAutoHidden(true);
    CHECK(left->isVisible());
    CHECK_FALSE(right->isVisible());

    window.addDockWidget(Qt::RightDockWidgetArea, window.sidebar());
    CHECK_FALSE(left->isVisible());
    CHECK(right->isVisible());
}

TEST_CASE("hovering the edge strip peeks the auto-hidden pane", "[shell]")
{
    // M-04, decided 2026-08-30: reaching for the edge is the gesture that reveals an auto-hidden
    // pane, and until that day the strip answered only to a click -- so the case's own Expect line
    // described a product we did not have. Offscreen there is no pointer to move, so the Enter the
    // window manager would send is sent by hand; what that DOES cover is the wiring from the strip
    // to `peek()`, which is the half that was missing. Whether a real pointer crossing a 24-pixel
    // strip feels right is M-04's to say and always was.
    Fixture fixture;
    ui::MainWindow window(fixture.services());
    window.show();

    auto* left = window.findChild<QToolButton*>(QStringLiteral("sidebarStripLeft"));
    REQUIRE(left != nullptr);

    // Pinned: the strip is not even up, and a stray Enter must not open anything.
    QEnterEvent stray(QPointF(1, 1), QPointF(1, 1), QPointF(1, 1));
    QCoreApplication::sendEvent(left, &stray);
    CHECK_FALSE(window.sidebar()->isPeeking());

    window.sidebar()->setAutoHidden(true);
    REQUIRE(left->isVisible());
    REQUIRE_FALSE(window.sidebar()->isPeeking());

    QEnterEvent arrive(QPointF(1, 1), QPointF(1, 1), QPointF(1, 1));
    QCoreApplication::sendEvent(left, &arrive);

    // Revealed, and still auto-hidden: a peek is a look, not a pin.
    CHECK(window.sidebar()->isPeeking());
    CHECK(window.sidebar()->isAutoHidden());

    // AND THE STRIP IS GONE WHILE THE PANE IS OUT (issue I-39). The strip stands in for the pane;
    // the two of them on screen together is a bar sitting beside the pane it exists to summon.
    CHECK_FALSE(left->isVisible());

    // And leaving the pane puts it away again -- the half that already worked, asserted here so the
    // round trip is one case rather than two halves nobody joins up.
    QEvent leave(QEvent::Leave);
    QCoreApplication::sendEvent(window.sidebar(), &leave);
    CHECK_FALSE(window.sidebar()->isPeeking());

    // The pane is away again, so the strip is back -- otherwise there would be nothing left to
    // reach for and the pane would be unreachable by pointer for the rest of the session.
    CHECK(left->isVisible());
}

TEST_CASE("Alt key tips are reachable through the registry", "[shell]")
{
    // ISSUE I-42. The ribbon has drawn key tips since T10 and NOTHING EVER ASKED IT TO: `Alt` is
    // bound to `AppRibbonKeyTips` in `KeyBindingDefaults.def`, `ShortcutBinder` forms that chord and
    // `tst_context` asserts that it does -- and the id was never registered, so `dispatch` answered
    // `NotFound`, left the key unconsumed, and pressing Alt did nothing in any locale. Every link
    // was tested and the CHAIN was not, which is why this dispatches through the registry rather
    // than calling `showKeyTips()`. R-5 had been recorded as met against the T2 spike, which had a
    // handler of its own that the shipped ribbon never inherited.
    Fixture fixture;
    ui::MainWindow window(fixture.services());
    window.show();

    ui::Ribbon* ribbon = window.ribbon();
    REQUIRE(ribbon != nullptr);
    REQUIRE_FALSE(ribbon->keyTipsVisible());

    REQUIRE(fixture.actions.dispatch(core::ActionId::AppRibbonKeyTips, core::KeyContext::Global));
    CHECK(ribbon->keyTipsVisible());

    // A letter chooses its tab and opens level two; Esc walks back out, one level at a time.
    const QString letter = ribbon->accessKeyOfPage(1);
    REQUIRE(letter.size() == 1);
    CHECK(ribbon->handleKeyTip(letter.at(0).unicode()));
    CHECK(ribbon->currentPage() == 1);
    CHECK(ribbon->keyTipsVisible());

    CHECK(ribbon->handleKeyTip(Qt::Key_Escape));
    CHECK(ribbon->keyTipsVisible());              // back to level one, not gone
    CHECK(ribbon->handleKeyTip(Qt::Key_Escape));
    CHECK_FALSE(ribbon->keyTipsVisible());

    // Alt again is a toggle, which is what Alt does in every ribbon.
    REQUIRE(fixture.actions.dispatch(core::ActionId::AppRibbonKeyTips, core::KeyContext::Global));
    CHECK(ribbon->keyTipsVisible());
    REQUIRE(fixture.actions.dispatch(core::ActionId::AppRibbonKeyTips, core::KeyContext::Global));
    CHECK_FALSE(ribbon->keyTipsVisible());
}

TEST_CASE("the key tips go when the focus leaves the ribbon or the mouse is pressed", "[shell][I-16]")
{
    // S5 guide I-16. The tips were dismissed only by `Esc`, a finished sequence or `Alt` again -- so after
    // a click or a focus change they stayed on screen while the letters they show went to the widget
    // that now had the focus, the page's own `H` among them, and the next `Alt` HID them and put the
    // focus back where it was before they appeared.
    Fixture fixture;
    ui::MainWindow window(fixture.services());
    window.show();
    window.activateWindow();
    QCoreApplication::processEvents();

    ui::Ribbon* ribbon = window.ribbon();
    REQUIRE(ribbon != nullptr);
    std::vector<QWidget*> focusable;
    for (QWidget* widget : window.findChildren<QWidget*>())
        if (widget->isVisible() && widget->isEnabled() && (widget->focusPolicy() & Qt::ClickFocus) &&
            !ribbon->isAncestorOf(widget) && widget != ribbon)
            focusable.push_back(widget);
    REQUIRE(focusable.size() >= 2);
    QWidget* before = focusable.front();
    QWidget* elsewhere = focusable.back();
    const auto showTips = [&] {
        before->setFocus(Qt::OtherFocusReason);
        QCoreApplication::processEvents();
        REQUIRE(QApplication::focusWidget() == before);
        REQUIRE(fixture.actions.dispatch(core::ActionId::AppRibbonKeyTips, core::KeyContext::Global));
        REQUIRE(ribbon->keyTipsVisible());
        REQUIRE(QApplication::focusWidget() == ribbon);
    };

    // (1) THE FOCUS MOVED ELSEWHERE: the tips go, and the focus STAYS where it was put.
    showTips();
    elsewhere->setFocus(Qt::MouseFocusReason);
    QCoreApplication::processEvents();
    CHECK_FALSE(ribbon->keyTipsVisible());
    CHECK(QApplication::focusWidget() == elsewhere);

    // ... and `Alt` after that SHOWS them -- it is not left toggling off a set nobody could see act.
    REQUIRE(fixture.actions.dispatch(core::ActionId::AppRibbonKeyTips, core::KeyContext::Global));
    CHECK(ribbon->keyTipsVisible());
    REQUIRE(fixture.actions.dispatch(core::ActionId::AppRibbonKeyTips, core::KeyContext::Global));
    REQUIRE_FALSE(ribbon->keyTipsVisible());

    // (2) A MOUSE PRESS ON SOMETHING THAT TAKES NO FOCUS: the tips go, and the focus is given back to
    // where it was before them -- not left on a ribbon nothing can type into.
    showTips();
    QWidget* status = window.statusBar();
    REQUIRE(status != nullptr);
    REQUIRE_FALSE(status->focusPolicy() & Qt::ClickFocus);
    {
        const QPointF at(4, 4);
        QMouseEvent press(QEvent::MouseButtonPress, at, status->mapToGlobal(at), Qt::LeftButton, Qt::LeftButton,
                          Qt::NoModifier);
        QCoreApplication::sendEvent(status, &press);
        QMouseEvent release(QEvent::MouseButtonRelease, at, status->mapToGlobal(at), Qt::LeftButton, Qt::NoButton,
                            Qt::NoModifier);
        QCoreApplication::sendEvent(status, &release);
        QCoreApplication::processEvents();
    }
    CHECK_FALSE(ribbon->keyTipsVisible());
    CHECK(QApplication::focusWidget() == before);

    // THE CONTROL (convention 22): what is part of the sequence keeps them -- a letter no tip shows, and
    // the step from the tabs' tips to the groups'.
    showTips();
    CHECK_FALSE(ribbon->handleKeyTip(Qt::Key_F12));
    CHECK(ribbon->keyTipsVisible());
    const QString letter = ribbon->accessKeyOfPage(1);
    REQUIRE(letter.size() == 1);
    CHECK(ribbon->handleKeyTip(letter.at(0).unicode()));
    QCoreApplication::processEvents();
    CHECK(ribbon->keyTipsVisible());
    CHECK(QApplication::focusWidget() == ribbon);
    CHECK(ribbon->handleKeyTip(Qt::Key_Escape));
    CHECK(ribbon->handleKeyTip(Qt::Key_Escape));
    CHECK_FALSE(ribbon->keyTipsVisible());
    CHECK(QApplication::focusWidget() == before);
}

TEST_CASE("the status bar says there is no document rather than showing a made-up one", "[shell]")
{
    Fixture fixture;
    ui::MainWindow window(fixture.services());
    ui::StatusBar* status = window.statusBar();
    REQUIRE(status != nullptr);

    // Present and disabled, not absent. "1 of 1 at 100 %" with nothing open would be a lie that is
    // very hard to notice once there IS a document to compare against.
    CHECK_FALSE(status->pageBox()->isEnabled());
    CHECK_FALSE(status->zoomLabel()->isEnabled());
    CHECK(status->pageBox()->text().isEmpty());

    // Idle means hidden. A progress bar that is always there is one people stop looking at.
    status->clearTaskProgress();
    CHECK(status->taskProgress()->isHidden());
}

TEST_CASE("opening a file checks the name and never reads the bytes", "[shell]")
{
    Fixture fixture;
    ui::MainWindow window(fixture.services());

    // Guide case A-58: a .pdf whose contents are plain text. Deciding whether bytes are a PDF is
    // IDocumentBackend's job at Stage 2, and pre-empting that boundary inside ui/ is exactly the
    // violation the architecture exists to prevent -- so this is ACCEPTED here.
    const QString textInPdfClothing =
        writeFile(fixture.directory, QStringLiteral("not-really.pdf"),
                  QByteArrayLiteral("this is plain text, not a PDF at all\n"));

    window.openFiles({textInPdfClothing});
    REQUIRE(fixture.recentFiles.entries().size() == 1);
    CHECK(fixture.recentFiles.entries().front().path.endsWith(QStringLiteral("not-really.pdf")));
}

TEST_CASE("a path that does not exist and one the backend refuses are both refused", "[shell]")
{
    // **REWRITTEN AT T9.** It used to assert that a file not named `.pdf` was refused, which was
    // Stage 1's D1-2 and is no longer true: guide case A-47 moved that decision to the backend, and
    // the suffix is not consulted. The two refusals that REMAIN are the ones worth keeping, and
    // they are refused by two different parties for two different reasons.
    Fixture fixture;
    ui::MainWindow window(fixture.services());

    // The shell's own: existence. "There is no such file" is a different message from "that is not
    // a PDF", and asking the engine about a path that is not there would turn the first into the
    // second.
    const QString missing = QDir(fixture.directory.path()).filePath(QStringLiteral("absent.pdf"));

    // The backend's: these bytes are not a document.
    const QString refused = writeFile(fixture.directory, QStringLiteral("notes.txt"),
                                      QByteArrayLiteral("notes\n"));
    fixture.backend.accepts = [&refused](const QString& path) { return path != refused; };

    window.openFiles({missing, refused});

    // Neither reached the recent list. A recent list that accumulates files nobody could open is
    // one people clear and stop using.
    CHECK(fixture.recentFiles.entries().empty());

    // The missing one was never handed to the backend -- the shell answered it -- and the other
    // one was. Without this the case cannot tell which party refused what.
    REQUIRE(fixture.backend.asked.size() == 1);
    CHECK(fixture.backend.asked.front() == refused);
}

TEST_CASE("the string dump covers every shell key and every action label", "[shell]")
{
    // A-72 compares an `en` run against a `--lang zh-TW` run, and that comparison is worth
    // something only if the dump covers everything the shell can put on screen. Counting the rows
    // here is what stops a key being added to the UI and not to the dump.
    const QStringList lines = ui::catalog::dumpStrings();

    std::set<QString> keys;
    for (const QString& line : lines) keys.insert(line.section(QLatin1Char('\t'), 0, 0));

    std::size_t shellKeyCount = 0;
#define RAWPAGE_SHELL_STRING(Enumerator, Key)                     \
    ++shellKeyCount;                                              \
    INFO("shell key " Key);                                       \
    CHECK(keys.count(QStringLiteral(Key)) == 1);
#include "ui/shell/ShellKeys.def"

    for (const core::ActionDescriptor& descriptor : core::kActions) {
        const QString key = QString::fromUtf8(descriptor.labelKey.data(),
                                              static_cast<qsizetype>(descriptor.labelKey.size()));
        INFO("action label " << key.toStdString());
        CHECK(keys.count(key) == 1);
    }

    // And every ribbon tab and group title, which live in res/ribbon.json rather than in a .def --
    // 58 names, a fifth of the shell's visible text. Read from the shipped spec here for the same
    // reason dumpStrings() reads it there: a second hand-maintained list of the same names is the
    // drift D1-6 exists to prevent.
    const ui::ribbon::Spec& spec = ui::ribbon::shipped().spec;
    const QStringList ribbonKeys = spec.catalogKeys();
    REQUIRE_FALSE(ribbonKeys.isEmpty());
    for (const QString& key : ribbonKeys) {
        INFO("ribbon key " << key.toStdString());
        CHECK(keys.count(key) == 1);
    }

    // T14's three generated families, which appear whole in no source at all: one label per
    // declared settings key plus one per member of its choice set, one name per shipped preference
    // group, one per KeyContext. They are checked against the SCHEMA rather than against a list
    // here, for the same reason the ribbon keys are read from the shipped spec -- a second copy of
    // `SettingsKeys.def` in a test is the drift D1-6 exists to prevent.
    std::set<QString> generated;
    for (const core::SettingsKeyInfo& info : core::SettingsSchema::allKeys()) {
        if (info.group == core::SettingsGroup::Internal) continue;
        generated.insert(QString::fromStdString(info.labelKey));
        for (const core::SettingsChoice& choice : info.choices)
            generated.insert(QString::fromStdString(choice.labelKey));
    }
    for (const core::SettingsGroup group : ui::PreferencesDialog::shippedPages())
        generated.insert(ui::catalog::settingsGroupKey(group));
    for (std::size_t i = 0; i < core::kKeyContextCount; ++i)
        generated.insert(ui::catalog::keyContextKey(static_cast<core::KeyContext>(i)));

    for (const QString& key : generated) {
        INFO("generated key " << key.toStdString());
        CHECK(keys.count(key) == 1);
    }

    // A SET rather than a sum, because the two families OVERLAP: `general/theme`'s choice labels
    // are the shell's own `shell.theme.*` keys, which `ShellKeys.def` already counted. Adding the
    // sizes would have produced a number three too large and sent the next reader looking for three
    // missing keys.
    std::set<QString> expected;
    for (const QString& key : generated) expected.insert(key);
#define RAWPAGE_SHELL_STRING(Enumerator, Key) expected.insert(QStringLiteral(Key));
#include "ui/shell/ShellKeys.def"
    for (const core::ActionDescriptor& descriptor : core::kActions) {
        expected.insert(QString::fromUtf8(descriptor.labelKey.data(),
                                          static_cast<qsizetype>(descriptor.labelKey.size())));
    }
    for (const QString& key : ribbonKeys) expected.insert(key);

    CHECK(shellKeyCount > 0);
    CHECK(keys.size() == expected.size());
}

TEST_CASE("every key the shell can put on screen resolves to text and not to itself", "[shell]")
{
    // THE CASE ABOVE PROVES EVERY KEY IS LISTED, and that is not the same as every key RESOLVING: a
    // catalog entry written into the wrong `<context>` -- the context is the key's family, the part
    // before the first dot -- is in the .qm and is found by nothing, so the product shows the KEY. Stage
    // 5 T7 put the find bar's sixteen `search.*` entries inside the `prefs` context, and both locales,
    // `i18n-lint` and the case above all stayed green while the bar read `search.bar.count` (S5 guide
    // I-05). So: every line of the dump, through the source catalog main.cpp installs, must be TEXT.
    const QStringList lines = ui::catalog::dumpStrings();
    REQUIRE(lines.size() > 100);
    int unresolved = 0;
    for (const QString& line : lines) {
        if (line.startsWith(QLatin1Char('#'))) continue;
        const QString key = line.section(QLatin1Char('\t'), 0, 0);
        const QString text = line.section(QLatin1Char('\t'), 1);
        INFO("key " << key.toStdString());
        if (text == key || text.isEmpty()) ++unresolved;
        CHECK(text != key);
        CHECK_FALSE(text.isEmpty());
    }
    CHECK(unresolved == 0);
}

TEST_CASE("a well-formed key resolves through the catalog and a bare word does not", "[shell]")
{
    // The context is the part of the key before the first dot -- `shell`, `action`, `error` -- and
    // NOT the enclosing class name, which is what lets the same label resolve identically from the
    // ribbon, the tool finder and a test. Resolving to something other than the key is the whole
    // of the mechanism working: the .ts context name, the lrelease step, and the split all agree.
    const QString ready = ui::catalog::translate(QStringLiteral("shell.status.ready"));
    INFO("shell.status.ready resolved to: " << ready.toStdString());
    CHECK(ready != QStringLiteral("shell.status.ready"));
    CHECK_FALSE(ready.isEmpty());

    // Action labels come through the same door, from ActionId.def's fourth column.
    const QString open = ui::catalog::translateAction(core::ActionId::FileOpen);
    CHECK(open != QStringLiteral("action.file.open"));

    // A key with no namespace cannot be looked up at all. Returning it verbatim puts the mistake on
    // screen, where it is noticed on the first run rather than in a zh-TW screenshot three stages
    // later.
    CHECK(ui::catalog::translate(QStringLiteral("nodots")) == QStringLiteral("nodots"));
}

// =============================================================================================
// S4 guide A-95 -- a floated sidebar re-docks INTO the window (I-24)
// =============================================================================================

TEST_CASE("a floated sidebar re-docks into its place by the float button and by double-click",
          "[shell][I-24]")
{
    // M-10's walk, 2026-09-27: float the sidebar, press the float button again, and the pane was
    // left OUT of the window's layout -- flagged docked, drawn as a stray block at the position it
    // had floated to, the dock area zero wide. Qt 6.11.1's `setFloating(false)` does that on a bare
    // `QMainWindow` too; `SidebarDock` now re-plugs through `restoreDockWidget`. The claim is the
    // GEOMETRY: back where it was docked, at the same size, and the central widget beside it.
    Fixture fixture;
    ui::MainWindow window(fixture.services());
    window.resize(1400, 900);
    window.show();
    const auto settle = [] {
        for (int i = 0; i < 30; ++i) QCoreApplication::processEvents();
    };
    settle();

    ui::SidebarDock* sidebar = window.sidebar();
    auto* floatButton = sidebar->findChild<QToolButton*>(QStringLiteral("sidebarFloatButton"));
    auto* title = sidebar->findChild<QLabel*>(QStringLiteral("sidebarTitleLabel"));
    REQUIRE(floatButton != nullptr);
    REQUIRE(title != nullptr);
    REQUIRE_FALSE(sidebar->isFloating());

    const QRect docked = sidebar->geometry();
    INFO("docked at " << docked.x() << "," << docked.y() << " " << docked.width() << "x" << docked.height());
    REQUIRE(docked.width() > 0);

    const auto checkDockedAgain = [&](const char* how) {
        settle();
        const QRect now = sidebar->geometry();
        INFO(how << ": now " << now.x() << "," << now.y() << " " << now.width() << "x" << now.height()
                 << ", floating " << sidebar->isFloating());
        CHECK_FALSE(sidebar->isFloating());
        CHECK(sidebar->isVisible());
        CHECK(window.dockWidgetArea(sidebar) == Qt::LeftDockWidgetArea);
        CHECK(now.topLeft() == docked.topLeft());
        CHECK(now.height() == docked.height());
        // AND THE PAGE AREA MAKES ROOM FOR IT, which is what a stray child widget does not get.
        CHECK(window.centralWidget()->geometry().left() >= now.right());
    };

    // THE FLOAT BUTTON, both ways -- the gesture M-10 found it by.
    floatButton->click();
    settle();
    REQUIRE(sidebar->isFloating());
    floatButton->click();
    checkDockedAgain("float button");

    // A DOUBLE-CLICK ON THE TITLE, both ways -- Qt's own toggle, and the same defect by another road.
    // The title label ignores the event and it reaches the dock, as it does from a real mouse.
    const auto doubleClick = [&] {
        const QPointF at(5, 5);
        QMouseEvent event(QEvent::MouseButtonDblClick, at, title->mapToGlobal(at), Qt::LeftButton,
                          Qt::LeftButton, Qt::NoModifier);
        QCoreApplication::sendEvent(title, &event);
    };
    doubleClick();
    settle();
    REQUIRE(sidebar->isFloating());
    doubleClick();
    checkDockedAgain("double-click");

    // AFTER THE FLOATING PANE HAS BEEN MOVED -- the re-walk's finding, the same day. Dragging a
    // floating pane anywhere but an edge left the window's layout frozen, so the first fix
    // (`restoreDockWidget` alone) re-docked an UNMOVED pane and stranded a moved one exactly as
    // before. The drag is sent the way a hand makes it: a press on the title, moves past the drag
    // distance to whichever widget holds the mouse, and a release.
    const auto drag = [&](QPoint by) {
        const QPoint start(10, 8);
        const QPoint global = title->mapToGlobal(start);
        QMouseEvent press(QEvent::MouseButtonPress, QPointF(start), QPointF(global), Qt::LeftButton,
                          Qt::LeftButton, Qt::NoModifier);
        QCoreApplication::sendEvent(title, &press);
        for (int i = 1; i <= 10; ++i) {
            const QPoint to = global + by * i / 10;
            QWidget* target = QWidget::mouseGrabber() != nullptr ? QWidget::mouseGrabber() : title;
            QMouseEvent move(QEvent::MouseMove, QPointF(target->mapFromGlobal(to)), QPointF(to),
                             Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
            QCoreApplication::sendEvent(target, &move);
            settle();
        }
        const QPoint end = global + by;
        QWidget* target = QWidget::mouseGrabber() != nullptr ? QWidget::mouseGrabber() : title;
        QMouseEvent release(QEvent::MouseButtonRelease, QPointF(target->mapFromGlobal(end)),
                            QPointF(end), Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
        QCoreApplication::sendEvent(target, &release);
        settle();
    };

    floatButton->click();
    settle();
    REQUIRE(sidebar->isFloating());
    const QRect floated = sidebar->geometry();
    drag(QPoint(300, 200));
    REQUIRE(sidebar->isFloating());
    REQUIRE(sidebar->geometry().topLeft() != floated.topLeft());   // it really moved
    floatButton->click();
    checkDockedAgain("float button after a move");

    floatButton->click();
    settle();
    drag(QPoint(-200, 150));
    doubleClick();
    checkDockedAgain("double-click after a move");

    // AND A PANE DOCKED ON THE RIGHT GOES BACK TO THE RIGHT, not to a default side.
    window.addDockWidget(Qt::RightDockWidgetArea, sidebar);
    settle();
    const QRect onRight = sidebar->geometry();
    REQUIRE(window.dockWidgetArea(sidebar) == Qt::RightDockWidgetArea);
    floatButton->click();
    settle();
    drag(QPoint(-300, 100));
    floatButton->click();
    settle();
    const QRect back = sidebar->geometry();
    INFO("right side: was " << onRight.x() << "," << onRight.y() << ", now " << back.x() << "," << back.y());
    CHECK_FALSE(sidebar->isFloating());
    CHECK(window.dockWidgetArea(sidebar) == Qt::RightDockWidgetArea);
    CHECK(back.topLeft() == onRight.topLeft());
    CHECK(window.centralWidget()->geometry().right() <= back.left());
}

// =============================================================================================
// S4 guide A-96 -- the edge strip of a CLOSED sidebar opens it (I-25)
// =============================================================================================

TEST_CASE("clicking the edge strip of a closed sidebar opens it and of an auto-hidden one peeks",
          "[shell][I-25]")
{
    // From Stage 1 T9 the strip stood in for a closed pane as well as an auto-hidden one, and both
    // only PEEKED -- which does nothing to a pane that is not auto-hidden. So the strip M-10's walk
    // was left with, tooltip *Show the sidebar*, showed nothing to a click or a hover.
    Fixture fixture;
    ui::MainWindow window(fixture.services());
    window.show();
    QCoreApplication::processEvents();

    ui::SidebarDock* sidebar = window.sidebar();
    auto* left = window.findChild<QToolButton*>(QStringLiteral("sidebarStripLeft"));
    REQUIRE(left != nullptr);
    REQUIRE(fixture.actions.isRegistered(core::ActionId::ViewToggleSidebar));

    // CLOSED -- the `F4` state. The strip is up, and a click on it brings the pane back PINNED.
    REQUIRE(fixture.actions.dispatch(core::ActionId::ViewToggleSidebar, core::KeyContext::Global));
    REQUIRE_FALSE(sidebar->isVisible());
    REQUIRE_FALSE(sidebar->isAutoHidden());
    REQUIRE(left->isVisible());

    left->click();
    CHECK(sidebar->isVisible());
    CHECK_FALSE(sidebar->isAutoHidden());
    CHECK_FALSE(sidebar->isPeeking());
    CHECK_FALSE(left->isVisible());

    // A HOVER OVER A CLOSED PANE'S STRIP OPENS NOTHING -- the half the fix must not add. Opening a
    // pinned pane because the pointer crossed the edge would be the pane moving under a person.
    REQUIRE(fixture.actions.dispatch(core::ActionId::ViewToggleSidebar, core::KeyContext::Global));
    REQUIRE(left->isVisible());
    QEnterEvent arrive(QPointF(1, 1), QPointF(1, 1), QPointF(1, 1));
    QCoreApplication::sendEvent(left, &arrive);
    CHECK_FALSE(sidebar->isVisible());

    // AUTO-HIDDEN -- the click is still a PEEK, not a pin, exactly as before (I-37).
    left->click();
    REQUIRE(sidebar->isVisible());
    sidebar->setAutoHidden(true);
    REQUIRE(left->isVisible());
    left->click();
    CHECK(sidebar->isPeeking());
    CHECK(sidebar->isAutoHidden());
}

// =============================================================================================
// S4 guide A-102 -- the ribbon's key tips show on Alt's release and never after Alt and the wheel
// =============================================================================================

TEST_CASE("the ribbon's key tips show on Alt's release and never after Alt and the wheel",
          "[shell][D4-22]")
{
    // Decision D4-22. A lone Alt is Features.md section 8's key-tips row, and it was answered on the
    // key going DOWN -- so reaching for Alt+wheel on the Loupe popped the key tips and took the
    // page's focus. Now it is answered on the RELEASE, and only when nothing else happened while Alt
    // was held. The events are SENT, so they pass through `ShortcutBinder`'s application filter as a
    // keyboard's would.
    Fixture fixture;
    ui::MainWindow window(fixture.services());
    window.show();
    QCoreApplication::processEvents();

    ui::Ribbon* ribbon = window.ribbon();
    REQUIRE(ribbon != nullptr);
    QWidget* target = window.centralWidget();
    REQUIRE(target != nullptr);

    const auto key = [&](QEvent::Type type, int code, Qt::KeyboardModifiers modifiers) {
        QKeyEvent event(type, code, modifiers);
        QCoreApplication::sendEvent(target, &event);
        QCoreApplication::processEvents();
    };
    const auto altDown = [&] { key(QEvent::KeyPress, Qt::Key_Alt, Qt::AltModifier); };
    const auto altUp = [&] { key(QEvent::KeyRelease, Qt::Key_Alt, Qt::NoModifier); };

    // (1) DOWN ALONE SHOWS NOTHING, and (2) THE RELEASE SHOWS THEM.
    REQUIRE_FALSE(ribbon->keyTipsVisible());
    altDown();
    CHECK_FALSE(ribbon->keyTipsVisible());
    altUp();
    CHECK(ribbon->keyTipsVisible());

    // (6) A LONE Alt WITH THEM SHOWING HIDES THEM, as it always did.
    altDown();
    altUp();
    CHECK_FALSE(ribbon->keyTipsVisible());

    // (3) Alt, A WHEEL NOTCH, Alt up: none -- the case D4-22 exists for.
    altDown();
    {
        QWheelEvent event(QPointF(10, 10), QPointF(target->mapToGlobal(QPoint(10, 10))), QPoint(),
                          QPoint(0, 120), Qt::NoButton, Qt::AltModifier, Qt::NoScrollPhase, false);
        QCoreApplication::sendEvent(target, &event);
        QCoreApplication::processEvents();
    }
    altUp();
    CHECK_FALSE(ribbon->keyTipsVisible());

    // (4) Alt, ANOTHER KEY, Alt up: none -- Alt was a modifier.
    altDown();
    key(QEvent::KeyPress, Qt::Key_Q, Qt::AltModifier);
    key(QEvent::KeyRelease, Qt::Key_Q, Qt::AltModifier);
    altUp();
    CHECK_FALSE(ribbon->keyTipsVisible());

    // (5) Alt, A MOUSE PRESS, Alt up: none.
    altDown();
    {
        QMouseEvent press(QEvent::MouseButtonPress, QPointF(10, 10), QPointF(target->mapToGlobal(QPoint(10, 10))),
                          Qt::LeftButton, Qt::LeftButton, Qt::AltModifier);
        QCoreApplication::sendEvent(target, &press);
        QMouseEvent release(QEvent::MouseButtonRelease, QPointF(10, 10),
                            QPointF(target->mapToGlobal(QPoint(10, 10))), Qt::LeftButton,
                            Qt::NoButton, Qt::AltModifier);
        QCoreApplication::sendEvent(target, &release);
        QCoreApplication::processEvents();
    }
    altUp();
    CHECK_FALSE(ribbon->keyTipsVisible());

    // AND A PLAIN PRESS-AND-RELEASE AFTER ALL THAT STILL WORKS -- nothing was left half-held.
    altDown();
    altUp();
    CHECK(ribbon->keyTipsVisible());
}
