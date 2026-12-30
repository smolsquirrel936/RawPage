# core/ -- the domain layer.
#
# Depends on NOTHING but the standard library, QtCore (a deliberate, documented
# exception for QString/containers/signals), a short allowlist of portable
# pure-computation libraries, and its own two interface headers. It never includes
# ui/, pdf/, platform/win/, QtWidgets, QtGui, PDFium, or any OS header.
#
# The load-bearing consequence: this library and its full test suite must build and
# pass with NO DISPLAY AND NO PDF ENGINE LINKED. That is not an aspiration -- the
# portable-asan preset builds exactly this on Linux, so a leak in the boundary shows
# up as a build failure on a machine that has neither.

add_library(rawpage_core STATIC
    # CoreModule.cpp -- Stage 0's placeholder translation unit -- was DELETED at Stage 1 T15, as
    # its own comment instructed and as Stage1-AppShell-Plan.md 10 had been carrying since T7. It
    # existed so this archive was non-empty and the link order was exercised from the first commit;
    # core/ has had real translation units since T3 and nothing has called its anchor since T1
    # rewrote main.cpp. A placeholder that outlives its purpose becomes a mystery.
    Result.h
    Log.h
    Geometry.h
    Units.h

    # The one kind of thread the product starts (Stage 8 guide I-15): a std::thread ends badly under this toolchain.
    # tests/unit/tst_workerthread.cpp, tests/platform/tst_threadstorage.cpp.
    WorkerThread.h
    WorkerThread.cpp

    # The snap resolver -- S4 T8, D4-6. Page space in, page space out, with a scale so the ONE
    # threshold can be stated in device pixels; no widget and no painter, which is what lets
    # tests/unit/tst_snap.cpp exercise the whole precedence with no display. ui/viewer/GridGuideLayer
    # holds the guides and the drag and calls this for the sums.
    Snap.h
    Snap.cpp

    # S6 T12, D6-14: what a measurement measures -- units, the scale and its /Measure, lengths, areas (a
    # self-intersecting polygon refused by name), calibration, and where a dimension's leaders and caption are
    # drawn, shared by the builder, the hit test and the tools. tests/unit/tst_measure.cpp.
    Measure.h
    Measure.cpp

    # S8 T17, D8-29: one CSV row as every export writes it -- RFC 4180, and a cell a spreadsheet would run written so it
    # shows it (Stage 8 guide I-51). The search export and the comments summary both. tests/unit/tst_commentsummary.cpp.
    Csv.h
    Csv.cpp

    # The ENGINE boundary (Stage 2 T1, decision D2-7). The second of the two interface headers this
    # architecture rests on -- header-only, like platform/platform.h, and constrained by its own
    # tools/layer-lint entry because core/, pdf/, ui/ and app/ all include it.
    backend.h

    # The in-memory tail of the log, so that ui/panes/LogPane has something to show (Stage 1 T14).
    # It is here rather than in ui/ because core/Log.h has ONE sink and setLogSink replaces it: a
    # pane that chained the installed sink would be dropped the next time app/CompositionRoot
    # re-applies the logging settings, which is the very thing T14's Preferences page does.
    LogBuffer.h
    LogBuffer.cpp

    # cmd/ -- the action layer (Stage 1 T3). ActionId.def is listed so it appears in an IDE's
    # project tree and so that editing it re-runs the build; it is #included, never compiled.
    cmd/ActionId.def
    cmd/ActionId.h
    cmd/KeyContext.h
    cmd/ActionRegistry.h
    cmd/ActionRegistry.cpp

    # T4 -- key bindings, seeded from Features.md 8
    cmd/Chord.h
    cmd/Chord.cpp
    cmd/KeyBindingDefaults.def
    cmd/KeyBindingStore.h
    cmd/KeyBindingStore.cpp

    # Stage 3 T5 -- mutation through commands (D3-10, D3-12). Commands.def is the command TABLE:
    # CommandRegistry is generated from it and tools/mutation-lint (T6) reads it as text.
    cmd/Command.h
    cmd/Command.cpp
    cmd/Commands.def
    cmd/CommandRegistry.h
    cmd/CommandRegistry.cpp
    cmd/CommandJournal.h
    cmd/CommandJournal.cpp
    cmd/commands/PageCommands.h
    cmd/commands/PageCommands.cpp
    # S6 T3 (D6-1): commands over a SET of annotations -- AddAnnotationCommand and DeleteAnnotationCommand
    # first; the rest of the eleven arrive with the tasks that need them (Stage6-Annotations-Plan.md §4).
    cmd/commands/AnnotationCommands.h
    cmd/commands/AnnotationCommands.cpp
    cmd/commands/AttachmentCommands.h
    cmd/commands/AttachmentCommands.cpp
    # S7 T11 (D7-10): the outline's six commands, each handing the sink the whole outline after it.
    cmd/commands/BookmarkCommands.h
    cmd/commands/BookmarkCommands.cpp
    cmd/commands/DestinationCommands.h
    cmd/commands/DestinationCommands.cpp
    cmd/commands/DecorationCommands.h      # Stage 7 T14 (D7-7, D7-14, D7-44)
    cmd/commands/DecorationCommands.cpp
    cmd/commands/StructureCommands.h       # Stage 7 T17 (D7-9): the layers' four commands; T18 the tags' three
    cmd/commands/StructureCommands.cpp
    cmd/commands/MetadataCommands.h        # Stage 8 T5 (D8-8): EditMetadataCommand
    cmd/commands/MetadataCommands.cpp
    cmd/commands/FlattenCommands.h         # Stage 8 T6 (D8-11): FlattenContentCommand
    cmd/commands/FlattenCommands.cpp
    cmd/commands/FormCommands.h            # Stage 9 T5 (D9-1, D9-4): SetFieldValuesCommand
    cmd/commands/FormCommands.cpp

    # Stage 3 T9 (D3-11): what the journal tells a durable recorder, and the recorder -- the recovery
    # directory, one flushed line per operation, discovery and replay by undo step.
    cmd/OperationRecorder.h
    cmd/RecoveryJournal.h
    cmd/RecoveryJournal.cpp

    # settings/ -- the typed settings store (Stage 1 T5). SettingsKeys.def is listed for the same
    # reason ActionId.def is: it belongs in an IDE's project tree and editing it must re-run the
    # build. It is #included, never compiled.
    settings/SettingsKeys.def
    settings/SettingsSchema.h
    settings/SettingsSchema.cpp
    settings/Settings.h
    settings/Settings.cpp
    # Stage 6 T8 (D6-13): the Commenting vocabulary and the `commenting/default<Property>.<tool>` family --
    # two tables, #included, never compiled -- and the key that cannot name a pair they do not declare.
    settings/CommentingTools.def
    settings/ToolDefaults.def
    settings/CommentingTypes.h
    settings/CommentingTypes.cpp
    settings/RecentFiles.h
    settings/RecentFiles.cpp

    # The Compare dialog's memory of each older file's newer one (the user's request, S5 guide A-126).
    settings/ComparePairs.h
    settings/ComparePairs.cpp
    settings/AutoCompleteHistory.h       # S9 T6, D9-11
    settings/AutoCompleteHistory.cpp

    # Stage 6 T10 (D6-16): the custom-stamp library -- one file per stamp under the stamps root, so a damaged
    # one loses only itself. In core/settings/ because it WRITES files, that directory's one added privilege.
    settings/ProfileStore.h
    settings/ProfileStore.cpp

    # S4 T3 -- session state: the open-document set, per-arrangement window geometry, and guides.
    # In core/settings/ because it WRITES a file, which is that directory's one added privilege.
    settings/SessionState.h
    settings/SessionState.cpp

    # doc/ -- the document VOCABULARY, and the first thing in core/doc/ (Stage 2 T8).
    #
    # Revision and Scope are BROUGHT FORWARD FROM STAGE 3 by decision D2-5, because Stage 2 already
    # names them: `RenderCache::invalidate(Scope, Revision)` is a Stage 2 signature and D2-12 makes
    # the Revision inside a RenderRequest mandatory rather than defaulted. Building them at Stage 3
    # would force Stage 2 to invent a parallel type and then delete it.
    #
    # RepairReport is natively Stage 2's: `pdf/cos/XrefRepair` populates it and Stage 3 reads it to
    # decide whether a document's first save is forced to Save-As. Revision.h has no .cpp on
    # purpose -- it is constexpr and header-only, exactly as Architecture-FileMap.md 3.2 lists it.
    #
    # CLAUDE.md's Stage 2 note says a FIFTH type appearing in core/doc/ during this stage is a
    # finding. These are three of the four D2-5 names; Page and PageTree are T9's.
    doc/Revision.h
    doc/Scope.h
    doc/Scope.cpp
    doc/RepairReport.h
    doc/RepairReport.cpp

    # T9 completes D2-5's four: Page and a READ-ONLY PageTree. Stage 3 T4 adds PageTree's ROTATION;
    # insert/move/remove/duplicate are Stage 7's, with the commands that call them (D3-8).
    doc/Page.h
    doc/Page.cpp
    doc/PageTree.h
    doc/PageTree.cpp
    doc/PageMap.h                 # Stage 7 T2 -- where every page went (D7-3), and what a page command found (D7-2)
    doc/PageMap.cpp
    doc/CopiedPages.h             # Stage 7 T5 -- pages copied out of another document, as a command carries them
    doc/CopiedPages.cpp           # Stage 7 T8 -- and as the clipboard carries them (D7-13)
    doc/PageReconnect.h           # Stage 7 guide I-23 (D7-37) -- pages pasted back keep what pointed at them
    doc/PageReconnect.cpp
    doc/PaperSize.h               # Stage 7 T8 -- `documents/defaultPageSize`'s sizes (guide A-45)
    # Stage 7 T7 (D7-5, D7-30) -- new documents from an open one: the snapshot extract and split make them from, a page
    # set as a person types it, the six splits' rules over facts, and the run that gathers those facts and writes.
    doc/Assembly.h
    doc/PageRanges.h
    doc/PageRanges.cpp
    doc/SplitPlan.h
    doc/SplitPlan.cpp
    doc/SplitRunner.h
    doc/SplitRunner.cpp
    doc/PageWorkRunner.cpp
    # Stage 7 T10 (D7-16) -- many files made one: what is asked and answered, the setting's enum, and the run off the
    # UI thread.
    doc/Merge.h
    doc/MergeBookmarks.h
    doc/MergeRunner.h
    doc/MergeRunner.cpp
    # Stage 8 T4 (D8-2, D8-3) -- a COPY written again, packed, renumbered, linearized or at a version: what is asked and
    # answered, and the run off the UI thread that puts it in place as a save does.
    doc/Rewrite.h
    doc/CopyRunner.h
    doc/CopyRunner.cpp
    # Stage 8 T9 (D8-17) -- an optimizer profile: the three built in, a person's as JSON, the one a setting names; and
    # the version a copy is written as, which the settings table names.
    doc/OptimizeProfile.h
    doc/OptimizeProfile.cpp
    doc/PdfVersionTarget.h
    # Stage 8 T7 (D8-13) -- where a file's bytes are: the sixteen categories, every byte in one.
    doc/SpaceAudit.h
    doc/SpaceAudit.cpp
    # Stage 8 T10 (D8-18) -- what a conformance check answers: each violation's rule, object and page, and what is not
    # checked; and the five targets, which the settings table names.
    doc/Conformance.h
    doc/Conformance.cpp
    doc/ConformanceTarget.h
    # Stage 8 T12 (D8-22, D8-23) -- pictures out: what a picture is written as and the writer the backend lends; which
    # pages, which names, and the run that draws them in bands and writes them.
    export/ImageExport.h
    export/ExportPlan.h
    export/ExportPlan.cpp
    export/ExportRunner.h
    export/ExportRunner.cpp
    # Stage 8 T14 (D8-26) -- the document as a person reads it, the one model every text-bearing export is written from,
    # and the three formats written from it here: plain text, HTML and RTF.
    export/FlowDocument.h
    export/FlowDocument.cpp
    export/TextWriter.h
    export/TextWriter.cpp
    export/HtmlWriter.h
    export/HtmlWriter.cpp
    export/RtfWriter.h
    export/RtfWriter.cpp
    export/OfficeEngine.h
    export/OpcPackage.h
    export/OpcPackage.cpp
    export/DocxWriter.h
    export/DocxWriter.cpp
    export/XlsxWriter.h
    export/XlsxWriter.cpp
    export/PptxWriter.h
    export/PptxWriter.cpp
    export/FlowExport.h
    export/FlowExport.cpp
    # Stage 8 T13 (D8-24) -- printing as a PLAN: which page goes where on which side of which sheet, in what order, how
    # many times -- the print dialog's preview and the printer both drawing the one plan.
    print/PrintPlan.h
    print/PrintPlan.cpp
    # Stage 7 T14 (D7-7, D7-14, D7-44) -- a header, a footer or a Bates number: its fields expanded and its lines placed
    # per page as shown, and one Bates number line shared by several documents.
    doc/HeaderFooter.h
    doc/HeaderFooter.cpp
    # Stage 7 T15 (D7-45) -- a watermark: its source, its natural size, and every copy of it placed on the page as shown.
    doc/Watermark.h
    doc/Watermark.cpp
    # Stage 7 T16 (D7-8, D7-46) -- imposition: which page goes where on which side of which sheet, n-up and booklet.
    doc/Imposition.h
    doc/Imposition.cpp
    # S8 T17, D8-29: a report drawn from a description (shared with T18), and the comments summary planned onto one.
    doc/Report.h
    doc/Report.cpp
    doc/CommentSummary.h
    doc/CommentSummary.cpp
    doc/BatesAllocator.h
    doc/BatesAllocator.cpp

    # Stage 3 T4 -- the rest of D3-8's list, and no more: a type with no Stage 3 caller is tested only
    # against its own idea of what a caller wants. Document is the model CommandJournal (T5) will be
    # the only holder of a mutable reference to; DocumentId is header-only; Permissions is the
    # PRE-FLIGHT half of a Stage 10 file (D3-7).
    doc/Document.h
    doc/Document.cpp
    doc/DocumentId.h
    doc/Permissions.h
    doc/Permissions.cpp
    # Stage 6 T2 (D6-3, D6-4, D6-12): the annotation model and its store -- read side, threads,
    # states and queries. Pure; pdf/ops/AnnotationReader fills the store's reading.
    doc/Annotation.h
    doc/Annotation.cpp
    doc/AnnotationStore.h
    doc/AnnotationStore.cpp
    # Stage 6 T5 (D6-27, D6-30): a move or resize carrying every point with the rectangle, and the hit
    # test that finds an annotation where it is drawn. Pure.
    doc/AnnotationGeometry.h
    doc/AnnotationGeometry.cpp
    # Stage 6 T7 (D6-7, D6-34): typed text -- the five faces, the characters none can show, the lines and
    # the free-text box. CjkCoverage.inc is GENERATED by tools/cjk-coverage/make-cjk-coverage.py.
    doc/TypedText.h
    doc/TypedText.cpp
    doc/CjkCoverage.inc
    # Stage 6 T8 (D6-15, D6-35): line endings, a cloud's bumps, an ink stroke's curve, the eraser and each
    # drawn shape's rectangle -- read by the builder, the hit test and the tools alike. Pure.
    doc/DrawnShapes.h
    doc/DrawnShapes.cpp
    # Stage 6 T10 (D6-16, D6-37): what a stamp is -- its kind, its words, its natural size and turn, a dynamic
    # stamp's baked lines and an image stamp's pixels. Pure; pdf/ops/AppearanceStreamBuilder draws it.
    doc/Stamps.h
    doc/Stamps.cpp
    doc/Attachments.h
    doc/Attachments.cpp
    # Stage 6 T13 (D6-20, D6-21): the exchange model and its merge, XFDF (QtCore's QXmlStreamReader, no DTD ever),
    # and the migration of comments to a revised document over Stage 5's alignment. Pure; FDF is pdf/ops/FdfCodec's.
    doc/Fdf.h
    doc/Fdf.cpp
    doc/XfdfCodec.h
    doc/XfdfCodec.cpp
    doc/CommentMigrator.h
    doc/CommentMigrator.cpp
    # Stage 6 T14 (D6-18): a Sound's samples -- WAV in, ISO's big-endian PCM out, and back. Pure.
    doc/SoundData.h
    doc/SoundData.cpp
    # Stage 6 T14 (D6-25): a redaction mark as a tool makes one -- over a selection or an area, its overlay text readable
    # on its fill -- and a sound comment's icon. Pure; nothing here reads or writes a page's content.
    doc/Redaction.h
    doc/Redaction.cpp

    # Stage 3 T8 (D3-4, D3-6, D3-16): the order of a save, and every decision in it. It writes no byte:
    # the backend writes and re-reads, platform::IDurableFiles flushes and replaces.
    doc/SaveCoordinator.h
    doc/SaveCoordinator.cpp
    # Stage 7 T6 (D7-25): how Save writes -- `documents/saveMode`'s two tokens.
    doc/SaveMode.h

    # S4 T4 (D4-3, D4-4) -- the READ-ONLY halves of what a document says about itself. Hydrated
    # through the PDFium facade at open; the editing halves are Stage 7's and Stage 8's, and they
    # arrive with a first-party writer rather than with a second reader.
    doc/Outline.h
    doc/Outline.cpp
    doc/Destinations.h
    doc/Destinations.cpp
    # S7 T17 (D7-9): the layers -- read first-party, the only reading -- and what the screen draws of them.
    doc/LayerTree.h
    doc/LayerTree.cpp
    # S7 T18 (D7-10, D7-48): the tag tree -- read first-party -- its three edits, the order overlay's boxes and the export.
    doc/TagTree.h
    doc/TagTree.cpp
    # S7 T12 (D7-12): what following a link does, what verifying finds, and which runs of text are web addresses.
    doc/LinkActions.h
    doc/LinkActions.cpp
    # S7 T11 (D7-10, D7-11): bookmarks made from the pages, the tree as a file of its own, a contents page's request.
    doc/OutlineGenerator.h
    doc/OutlineGenerator.cpp
    doc/OutlineExchange.h
    doc/OutlineExchange.cpp
    doc/TableOfContents.h
    doc/TableOfContents.cpp
    doc/Metadata.h
    doc/Metadata.cpp
    # S8 T5 (D8-8): an XMP packet read, and edited in place by span.
    doc/XmpPacket.h
    doc/XmpPacket.cpp
    # S8 T6 (D8-11): what a flatten bakes, removes and leaves, planned on the model.
    doc/Flatten.h
    doc/Flatten.cpp
    # S9 T3 (D9-2): the form -- each terminal field, its widgets and actions, /CO and each page's /Tabs -- read first-party
    # by pdf/ops/FormReader and held to the engine's reading by FormModel::assess.
    doc/FormField.h
    doc/FormField.cpp
    doc/FormModel.h
    doc/FormModel.cpp

    # S4 T10 (D4-12) -- the document's own presentation instructions. The model is here like the
    # three above; what is NOT like them is where it is hydrated from, because PDFium has no
    # /Trans call at all and pdf/ops/TransitionReader reads it first-party. Transition.h is the
    # enum, beside core/Units.h, because fullScreen/transition is a settings key and
    # SettingsKeys.def may only name core/ types.
    Transition.h
    doc/PageTransitions.h
    doc/PageTransitions.cpp

    # render/ -- the rendering POLICY layer. RenderRequest was T10's by the plan and was built at T9
    # because IPageRasterizer::raster() takes one and T9's exit criterion is a rasterized page;
    # core/backend.h has carried a forward declaration of it since T1.
    #
    # NO RASTERIZATION HAPPENS HERE (Architecture-FileMap.md 3.4's own heading). These files decide
    # what to rasterize, at what resolution, where to put the result and what to throw away; the
    # pixels are pdf/render/'s. That is what keeps the whole policy layer testable with no display
    # and no engine, which is the property rawpage_assert_headless() exists to hold.
    render/RenderRequest.h

    # T10 -- the arithmetic. All three are pure and all three are tested headless.
    render/DpiPolicy.h
    render/DpiPolicy.cpp
    render/TileGrid.h
    render/TileGrid.cpp
    render/PagePresentation.h
    render/PagePresentation.cpp

    # S4 T12 -- WHICH RECTANGLE A FIT MEASURES (D4-14), and the zoom that satisfies it. It is here
    # rather than in ui/viewer/PageLayoutEngine, where it lived, because the observable I-28 names
    # is a number read off a real file and only rawpage_render_tests can open one -- and that target
    # links no widgets. The file's own header argues it.
    render/FitPolicy.h
    render/FitPolicy.cpp

    # T11 -- the cache and the scheduler. RenderCache is pure and single-threaded by construction
    # (only the pumping thread touches it); RenderScheduler owns the worker threads, and its header
    # is where issue I-05 is closed -- ONE render thread with a queue, chosen on T3's measurement.
    #
    # DiskTileStore is a file the plan's 4 manifest does not list, and it is here because D2-14
    # requires the disk tier to exist behind the same interface as the memory tier. It is the ONLY
    # file in core/render/ that writes to disk and it carries two layer-lint waivers for it.
    render/RenderCache.h
    render/RenderCache.cpp
    render/DiskTileStore.h
    render/DiskTileStore.cpp
    render/RenderScheduler.h
    render/RenderScheduler.cpp

    # S8 T2 (D8-20) -- a page drawn in bands for a consumer on a thread of its own: an exporter, a printer. It owns
    # no engine and no encoder; what it decides is how large one engine job may be, and what is thrown away of it.
    render/PageRasterJob.h
    render/PageRasterJob.cpp

    # T16: WHICH face stands in for a font a document names and does not embed. It is in core/ and
    # not in platform/win/ because platform/ makes no policy decisions and this is nothing but
    # policy -- an ordered list of families, the same judgement on every operating system. The
    # consequence is that guide case A-66's claim ("our policy, not the engine's") is asserted by
    # tests/unit with no display, no Windows and no PDFium linked.
    render/FontSubstitution.h
    render/FontSubstitution.cpp

    # text/ -- Stage 5. PageTextModel is T2's (D5-2): characters with geometry, filled by
    # pdf/render/PdfiumTextExtractor through core/backend.h's ITextExtractor, and nothing in it names
    # an engine -- which is what lets the headless suite and fuzz_text_pipeline (D5-21) build it.
    text/PageTextModel.h
    text/PageTextModel.cpp
    # T4 (D5-5, D5-6): one normalizer for find, search and compare, and the analyzer every reading
    # order comes from -- geometry only, measured against corpus/labels/ (D5-7).
    text/TextNormalizer.h
    text/TextNormalizer.cpp
    text/LayoutAnalyzer.h
    text/LayoutAnalyzer.cpp
    # T5 (D5-8, D5-9): a selection as a range over the reading order, or a column; its hit-testing and
    # its copy as plain text, HTML and a table. Pure -- the clipboard is ui/viewer/SelectionOverlay's.
    text/TextSelection.h
    text/TextSelection.cpp
    # T11 (D5-16): a page as Reflow view shows it -- the analyzer's blocks as paragraphs, each knowing its
    # page and block, and the block at the top of a page view. Pure; the surface is ui/viewer/ReflowView.
    text/ReflowText.h
    text/ReflowText.cpp
    # T12 (D5-17): two documents compared in three layers -- pages aligned, words diffed (Myers, linear
    # space, under a cap), pixels compared outside what the words claimed. Pure; its thread is its own.
    text/DocumentComparer.h
    text/DocumentComparer.cpp
    text/ComparisonReport.h
    text/ComparisonReport.cpp
    # T6 (D5-4, D5-5): where extracted text LIVES -- one entry per document identity, shared by every
    # window over it, with its own budget -- and the search over it, matched on a worker of its own.
    text/DocumentIndex.h
    text/DocumentIndex.cpp
    text/SearchQuery.h
    text/SearchEngine.h
    text/SearchEngine.cpp
    # T8 (D5-12): the four other content classes as plain search units, read by one facade reader.
    text/SearchUnit.h
    # T9 (D5-13): Advanced Search -- the results (sort, filter, refine, snippets, the CSV's bytes) and the
    # folder run, each file opened in pieces on the render thread and its helper, never the UI thread.
    text/SearchResults.h
    text/SearchResults.cpp
    text/FolderSearch.h
    text/FolderSearch.cpp
    # Stage 8c T2 (Stage8c-Scripts-Plan.md D8c-3, D8c-3a): the faces drawn text is set in, as bytes the host lends, and
    # the table of script to families; ScriptFaces is ICU's first caller (`uscript`).
    text/FaceLibrary.h
    text/FaceLibrary.cpp
    text/ScriptFaces.h
    text/ScriptFaces.cpp
    # Stage 8c T3 (D8c-4, D8c-4a): order, itemize, shape and break -- ICU and HarfBuzz.
    text/TextShaper.h
    text/TextShaper.cpp
    # Stage 9 T2 (Stage9-Forms-Plan.md Q1, D9-13): the engine a form's JavaScript runs in, one runtime per document,
    # inside its budgets -- QuickJS-ng, below.
    forms/AcroForm.h
    forms/AcroForm.cpp
    # Stage 9 T8 (D9-17, D9-18): one commit in Acrobat's order, and the calculation graph.
    forms/Calculation.h
    forms/Calculation.cpp
    # Stage 9 T9 (D9-20): what a form's action does, and the Named actions it may run.
    forms/FormActions.h
    forms/FormActions.cpp
    forms/FieldScript.h
    forms/FieldScript.cpp
    forms/HostSurface.def
    forms/NamedActions.def
    forms/ScriptThread.h
    forms/ScriptThread.cpp
)

# The .def files are header-shaped includes, not translation units. Without this the generator
# tries to compile them and fails on the first macro invocation.
set_source_files_properties(cmd/ActionId.def cmd/KeyBindingDefaults.def cmd/Commands.def settings/SettingsKeys.def
    PROPERTIES HEADER_FILE_ONLY ON)

target_include_directories(rawpage_core PUBLIC "${CMAKE_SOURCE_DIR}")

rawpage_link_qt(rawpage_core Core)
# Stage 8 guide I-35: a copy says what made it (`CopyRunner::defaultProducer`, D8-9) -- the version `--version` prints.
target_compile_definitions(rawpage_core PRIVATE RAWPAGE_VERSION="${PROJECT_VERSION}")
# ICU (Stage 8c T1, Stage8c-Scripts-Plan.md D8c-4 and Q3): bidirectional order (`ubidi`), a character's script
# (`uscript`) and where a line may break (`ubrk`, UAX #14) -- all three in ICU's COMMON library, whose rules and
# dictionaries live in its DATA library, so both are linked; `i18n` (collation, formatting) is not. PRIVATE, so no
# core/ header names ICU and nothing above this library reaches it. The C API only: U_SHOW_CPLUSPLUS_API=0 keeps ICU's
# C++ classes, and so any C++ ABI across the DLL boundary, out of every translation unit here. ICU ships no CMake
# package, so this is CMake's own FindICU over the vcpkg tree (the `shaping` feature). Licence:
# tools/license-audit/spdx-map.json's `icu` row, Unicode-3.0. Its first caller is text/ScriptFaces (T2); this GCC takes
# from an import library only what code references, so an executable imports ICU only once it links a caller.
find_package(ICU REQUIRED COMPONENTS uc data)
target_link_libraries(rawpage_core PRIVATE ICU::uc ICU::data)
target_compile_definitions(rawpage_core PRIVATE U_SHOW_CPLUSPLUS_API=0)
# HarfBuzz's shaper (Stage 8c T3, D8c-4): PRIVATE, like ICU, for text/TextShaper -- the same library pdf/ops links for its
# subsetter (Stage 8 T8), built with no default features (no FreeType, no ICU of its own: HarfBuzz's own Unicode data).
find_package(harfbuzz CONFIG REQUIRED)
target_link_libraries(rawpage_core PRIVATE harfbuzz::harfbuzz)
# QuickJS-ng (Stage 9 T2, Stage9-Forms-Plan.md Q1, the user's choice 2026-12-27): the engine of a form's JavaScript,
# for forms/FieldScript alone. PRIVATE, so no core/ header names it and nothing above this library reaches it; a STATIC
# library (the port builds no other on Windows), so it ships inside rawpage_core and no DLL joins the product. Built
# WITHOUT its `libc` feature (vcpkg.json's `forms`): the `std` and `os` modules are not in the library at all. Licence:
# tools/license-audit/spdx-map.json's `quickjs-ng` row, MIT AND Unicode-3.0.
find_package(qjs CONFIG REQUIRED)
target_link_libraries(rawpage_core PRIVATE qjs)

rawpage_strict(rawpage_core)          # -Werror: no warning survives in core/
