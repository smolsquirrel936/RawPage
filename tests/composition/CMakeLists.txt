# tests/composition -- cases that need THE PRODUCT'S OWN COMPOSITION: app::CompositionRoot with the real
# engine and the real Windows bundle, a ui::MainWindow on it, and app/ code between them. Stage 3 T11.
#
# WHY A SIXTH TEST BINARY (Implementation-Plan.md §2.1's rule: a suite is a separate target when linking
# something would destroy a property another suite proves). Guide case A-74 replays a journal that
# rawpage_killprobe left behind, through the composition that ships. That needs the engine AND the widgets
# AND the OS bundle in one process -- and every existing target exists to keep one of those out:
#   * rawpage_ui_tests proves MainWindow needs no engine (FakeBackend);
#   * rawpage_render_tests and rawpage_golden_tests prove the engine needs no widgets and no display;
#   * rawpage_platform_tests is the OS layer on its own, with a QCoreApplication rather than a QApplication;
#   * rawpage_tests is headless by an assertion that fails configure.
# Folding A-74 into any of them would retire that target's property with every case still green. The
# benches that compose the product (tests/bench/bench_openclose_ui.cpp) report and never assert, so they are
# no home for a pass/fail case either.
#
# app/ IS AN EXECUTABLE, so its translation units are COMPILED IN, as the UI bench compiles them. The rule
# that only app/ names pdf::createBackend() and platform::createPlatform() still holds: the call sites are
# app/CompositionRoot.cpp, whichever binary it is compiled into.
#
# ITS CTEST PREFIX IS `ui.composition.`, INSIDE `ui.` ON PURPOSE -- the call rawpage_golden_tests made inside
# `render.`: CI's non-empty check reads prefixes, and a new one would have to be remembered there separately.
#
# WINDOWS ONLY, offscreen, and it never runs on portable-asan.

find_package(Catch2 3 REQUIRED)

add_executable(rawpage_composition_tests
    ../support/ThreadStorageCheck.cpp   # Stage 8 guide I-15: no thread of any case may read its storage after it is freed
    main.cpp

    # Stage 3 T11 -- guide case A-74: a journal written by rawpage_killprobe and killed with TerminateProcess,
    # offered and replayed by the product's composition.
    tst_recoveryproduct.cpp

    # Stage 4 T13 -- guide cases A-75 ... A-79: quit, relaunch, and get the session back, through the same
    # composition. It needs `app/Application.cpp` compiled in for `app::SessionShell`; the `Application`
    # class beside it is a QApplication subclass this binary never instantiates, and compiling it costs one
    # translation unit rather than a second file to keep the session half in.
    tst_restore.cpp

    # Stage 5 T5 -- guide cases A-42 ... A-48: a selection made with the mouse, graded against the
    # generator's labels for its text and against the RENDERED INK for its highlight (rule 6). Here and
    # not in rawpage_ui_tests because the ink needs the engine, which that target links none of.
    tst_selectionink.cpp

    # Stage 5 T10 -- guide cases A-90 and A-114's pixel halves: a snapshot against a FRESH RENDER of the page
    # this file asks for itself, within golden/manifest.json's thresholds; the overlays absent, the rotation
    # present, and 300 dpi a re-rasterization rather than an enlargement. Here for tst_selectionink's reason.
    tst_snapshotink.cpp

    # Stage 5 T11 -- guide cases A-92 and A-93 over a REAL page: Reflow view over columns-two.pdf against the
    # generator's labelled blocks, and the place both ways at a block mid-page. Here for tst_selectionink's reason.
    tst_reflowink.cpp

    # Stage 5 T13 -- guide cases A-104 ... A-107 over REAL pages: side by side by aligned page over
    # corpus/compare/'s inserted pages, the overlay judged on its raster, Ctrl+] and Ctrl+[ through the report
    # pair, and both files byte-identical after a comparison at appearance. Here for tst_selectionink's reason.
    tst_comparisonink.cpp

    # Stage 6 T5 -- guide cases A-41 and A-48 and D6-2's hold: an annotation hit where its RENDERED INK is and
    # not three pixels beside it, at two device scales and an odd offset; a selection's handles absent from a
    # snapshot; an edit's superseded tiles shown until their replacements arrive. Here for tst_selectionink's reason.
    tst_annotink.cpp

    # Stage 6 T6 -- guide cases A-49 ... A-53 and A-34/A-35 through the TOOLS: text markup, the two text edits
    # and the sticky note made with mouse and key events, graded against the RENDERED INK and against the saved
    # file reopened fresh. `AnnotProduct.h` is the fixture it shares with tst_annotink.
    tst_markupink.cpp

    # Stage 6 T7 -- guide A-55 and A-56 through the TOOLS, and A-34/A-35's typed halves: the text box, the callout
    # and the typewriter made with mouse and key events, edited in place, a refused character, a turned page,
    # graded against the engine's pixels and the saved file reopened fresh.
    tst_typedink.cpp
    # S6 T8 -- guide A-34/A-35's drawing halves and A-63 in pixels: the shapes, the cloud and a pencil stroke
    # made with mouse and key events, saved and reopened fresh, undone to the page; a highlight's multiply.
    tst_drawink.cpp
    # S6 T9 -- guide A-73 (the pane over annots-900.pdf's 9,000 comments, timed, its store's live heap), A-74
    # through the REAL find bar (an unsaved comment found from the store, and selected), A-72's tile half.
    tst_commentscale.cpp
    # S6 T10 -- guide A-34/A-35 through the stamp tool, A-77's ink (each image against its source at one pixel a
    # pixel, on the golden thresholds) and A-80's (a resized and turned stamp's ink inside its rectangle).
    tst_stampink.cpp
    # S6 T11 -- guide A-85 (an attached PDF opened from its bytes, a text file asked first and landing in the session
    # folder, an executable refused, the folder emptied at the clean quit), A-83 through the pane and the pushpin
    # tool, A-74's attachment clause through the REAL find bar.
    tst_attachmentproduct.cpp
    # S7 T7 -- guide A-51 (an extract opens untitled and unsaved, closing asks, Ctrl+S is a Save As and the saved file
    # takes the tab's place), A-48's product half and its control (extract and delete in one undo step, and a planted
    # write failure that leaves the source untouched and no file), A-49 reached from page.split through the pumps.
    tst_assemblyproduct.cpp
    # S7 T10 -- guide A-72, the guide's §3.5: a 30-way merge through the product, wall time, live-heap peak, the UI
    # thread's gaps and cancel, graded as A-47 and A-66 grade (D7-16).
    tst_mergeproduct.cpp
    # S7 T8 -- guide A-54's and A-55's identity halves (pages dropped from another window, copied, cut and pasted, each
    # showing its identity through the live engine), A-57 from a real file, a delete's report, A-27's warning half on the
    # signed corpus, and `[D7-13]`: pages pasted by a SECOND process, by hand on the `windows` platform.
    tst_pagesproduct.cpp
    tst_printproduct.cpp        # S8 T13 -- printing through the window into a PDF a fresh engine reads: ink and identity where
                                #   the plan puts them, what printing shows, imposed at print time, refused by permission (A-77, A-78, A-80, A-82)
    tst_dragout.cpp             # S8 T19 -- dragging the selection out: a copy's flavours, the thumbnails' PDF made when
                                #   asked, refused by permission, and a press inside a selection still Stage 5's (A-101, A-102)
    tst_comparisonreportproduct.cpp   # S8 T18 -- compare.showReport from the comparison's bar: an untitled tab of our
                                #   comments under RawPage comparison, the summary alone, both files and tabs unchanged (A-100)
    tst_summaryproduct.cpp      # S8 T17 -- comment.summarize through the window: an untitled tab, the pane's filter, the CSV
                                #   replaced only when asked; printed with the summary after, no tab (A-94, A-97, A-98)
    tst_wordexportproduct.cpp   # S8 T15 -- Word out through the window: RawPage's docx, Word's own conversion of a copy (a
                                #   stand-in), the engine written back; hidden by hand: the real Word over §3.2's files (A-87, A-88)
    tst_flowexportproduct.cpp   # S8 T14 -- text, HTML and RTF out through the window: each format, the switch written back,
                                #   a replace asked, a command between refusing it, copy not allowed (A-83 ... A-86)
    tst_exportproduct.cpp       # S8 T12 -- pictures out through the window: files, settings, replace, cancel, the selection,
                                #   the document's own images, copy not allowed -- Stage 5's copy and snapshot too (A-71 ... A-74)
    tst_conformanceproduct.cpp  # S8 T10 -- the report through the window: the unsaved document checked, a row to its page (A-64)
    tst_optimizeproduct.cpp     # S8 T9 -- an optimized copy through the window: the estimate is the file, the tab unmoved (A-59)
    tst_flattenproduct.cpp      # S8 T6 -- a flatten through its dialog: the screen shows what the saved file draws (A-44)
    tst_metadataproduct.cpp     # S8 T5 -- Revert through the product, every page against a fresh open; a dated save (A-38, A-36)
    # S7 T12 -- guide A-83 (a link from selected text, one per line over its glyphs; the Link tool's border on the raster),
    # A-84's engine half (addresses in a page's text as PDFium extracts it, one command), A-85 (a link followed with the
    # Hand tool and with Enter -- to the page it shows; a URL and a file asked, a program refused, a script never run, the
    # shell a recorder) and A-87 through the window.
    tst_linkproduct.cpp
    # S6 T12 -- guide A-89 (a drag started three device pixels from each of the generator's points on
    # measure-scale.pdf lands exactly on it, through the engine's paths, at 100 and 400 percent), A-90 (calibration
    # through the product) and A-88's product half (the measurements saved and reopened fresh).
    tst_measureproduct.cpp
    # S6 T13 -- guide A-94 and A-96 through the product (an Acrobat-shaped XFDF imported and saved as shown, a
    # filtered export read back), A-98 and A-99 (a migration from annots-report-v1.pdf graded on §3.5 from the saved
    # file), and A-81's paste across documents saved and reopened fresh.
    tst_exchangeproduct.cpp
    # S6 T14 -- guide A-100 through the tool (a phrase and an area marked with Ctrl+Alt+K, the overlay set on the bar,
    # saved: every content stream byte-identical, the phrase still extracted by a fresh engine) and A-34 for the marks.
    tst_redactink.cpp
    # S6 T14 -- guide A-101's product half: a WAV attached and a recording made through the two sound tools, saved and
    # read back byte for byte, played as their samples; a non-PCM WAV refused; and a by-hand recording on `windows`.
    tst_audioproduct.cpp
    # S6 T15 -- guide A-108, the stage-wide sweep of A-34 over what no suite above compared in pixels: an erase, a
    # paste, the pushpin and a sound beside a pencil stroke, made with their tools, saved and reopened fresh.
    tst_shownsaved.cpp
    # Stage 7 T3 -- guide A-29 (D6-2 through page commands: every page live against the saved file reopened, three
    # views, after each of T2's commands and after every undo) and A-31's composed half: the panes, the history, the
    # thumbnails, the selection and the find bar follow their pages through a move and a delete (D7-3).
    tst_assemblyshown.cpp
    # Stage 8 guide I-01 -- A-112: a comment on a hidden layer is not drawn, not clicked, and listed as hidden.
    tst_layerannotproduct.cpp
    # Stage 6 guide I-35 -- a REAL console Ctrl+C, sent by rawpage_ctrlcprobe (below) to itself in a console of its own:
    # the windows close, a refused close leaves the process for the next one, a second while the first waits ends it.
    tst_consoleinterrupt.cpp
    # Stage 8 guide A-110 -- TerminateProcess while a copy, an export or a print runs in rawpage_workprobe (below), the
    # product's composition: the source unchanged, the unsaved edit replayed, no half a file under a final name.
    tst_workkill.cpp
    # Stage 9 T6 -- guide A-15's typed half: a value typed into a field on the page through the overlay's editor,
    # committed with Enter and not saved, found by the REAL find bar from the form model (D9-26).
    tst_formfind.cpp
    # Stage 9 T7 -- guide A-50 and A-51's open: scripts-hostile.pdf through the composition root's script thread, each
    # button clicked on the page, each refusal and stop on the bar and in the log, Run Scripts Again, the loop turning.
    tst_formscriptsproduct.cpp
    # Stage 9 T8 -- guide A-56 and A-58's product halves: invoice.pdf filled on the page, its cascade one command one
    # undo takes back; invoice-cycle.pdf's cycle named on the bar.
    tst_formcalcproduct.cpp
    # Stage 9 T9 -- guide A-63, A-64, A-65 and A-67's open: actions.pdf's buttons clicked on the page, the chain in its
    # order, the six triggers once each, a form cleared at open as one undoable command.
    tst_formactionsproduct.cpp
    ${CMAKE_SOURCE_DIR}/tests/bench/HeapCensus.cpp

    ${CMAKE_SOURCE_DIR}/app/Application.cpp
    ${CMAKE_SOURCE_DIR}/app/CompositionRoot.cpp
    ${CMAKE_SOURCE_DIR}/app/CrashHandler.cpp
    ${CMAKE_SOURCE_DIR}/app/LogFile.cpp
    ${CMAKE_SOURCE_DIR}/app/RecoveryPrompt.cpp
)

target_include_directories(rawpage_composition_tests PRIVATE "${CMAKE_SOURCE_DIR}")

target_compile_definitions(rawpage_composition_tests PRIVATE
    RAWPAGE_CORPUS_DIR="${CMAKE_SOURCE_DIR}/corpus"
    RAWPAGE_GOLDEN_MANIFEST="${CMAKE_SOURCE_DIR}/golden/manifest.json"
    RAWPAGE_KILLPROBE_PATH="$<TARGET_FILE:rawpage_killprobe>"
    RAWPAGE_CTRLCPROBE_PATH="$<TARGET_FILE:rawpage_ctrlcprobe>"
    RAWPAGE_WORKPROBE_PATH="$<TARGET_FILE:rawpage_workprobe>"
    # Stage 8 T15 (guide A-88): Word's own conversions of §3.2's files, written by hand ("[A-88-word]") for the scorer.
    RAWPAGE_WORD_EXPORT_DIR="${CMAKE_BINARY_DIR}/word-export"
    RAWPAGE_VERSION="${PROJECT_VERSION}")

target_link_libraries(rawpage_composition_tests PRIVATE
    rawpage_core
    rawpage_cos
    rawpage_ops
    rawpage_pdfium
    rawpage_platform
    rawpage_ui
    Catch2::Catch2
    shell32     # app/CrashHandler.cpp: SHGetFolderPathW
)

set_target_properties(rawpage_composition_tests PROPERTIES AUTOMOC ON)

# The catalogs and the ribbon beside the binary, as rawpage.exe has them; the probe, because A-74 runs it.
add_dependencies(rawpage_composition_tests rawpage_translations rawpage_resources rawpage_killprobe
    rawpage_ctrlcprobe rawpage_workprobe)

rawpage_common_flags(rawpage_composition_tests)

# rawpage_ctrlcprobe -- Stage 6 guide I-35: a HELPER EXECUTABLE, not a test target, as rawpage_killprobe is. A console
# program with one window that sends itself a Ctrl+C, with app/ConsoleInterrupt.cpp compiled in as rawpage.exe has it;
# tst_consoleinterrupt reads its exit code.
add_executable(rawpage_ctrlcprobe ctrlcprobe/main.cpp ${CMAKE_SOURCE_DIR}/app/ConsoleInterrupt.cpp)
target_include_directories(rawpage_ctrlcprobe PRIVATE "${CMAKE_SOURCE_DIR}")
target_link_libraries(rawpage_ctrlcprobe PRIVATE rawpage_core)
rawpage_link_qt(rawpage_ctrlcprobe Widgets)
rawpage_common_flags(rawpage_ctrlcprobe)

# rawpage_workprobe -- Stage 8 guide A-110: a HELPER EXECUTABLE, not a test target, as rawpage_killprobe is. The product's
# composition -- app/ compiled in, as above -- copying, exporting or printing forever, offscreen, so tst_workkill can kill it
# while the work runs.
add_executable(rawpage_workprobe workprobe/main.cpp
    ${CMAKE_SOURCE_DIR}/app/Application.cpp
    ${CMAKE_SOURCE_DIR}/app/CompositionRoot.cpp
    ${CMAKE_SOURCE_DIR}/app/CrashHandler.cpp
    ${CMAKE_SOURCE_DIR}/app/LogFile.cpp
    ${CMAKE_SOURCE_DIR}/app/RecoveryPrompt.cpp)
target_include_directories(rawpage_workprobe PRIVATE "${CMAKE_SOURCE_DIR}")
target_compile_definitions(rawpage_workprobe PRIVATE RAWPAGE_VERSION="${PROJECT_VERSION}")
target_link_libraries(rawpage_workprobe PRIVATE rawpage_core rawpage_cos rawpage_ops rawpage_pdfium rawpage_platform rawpage_ui
    shell32)
set_target_properties(rawpage_workprobe PROPERTIES AUTOMOC ON)
add_dependencies(rawpage_workprobe rawpage_translations rawpage_resources)
rawpage_common_flags(rawpage_workprobe)

include(Catch)
catch_discover_tests(rawpage_composition_tests
    TEST_PREFIX "ui.composition."
    PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
    DL_PATHS "${RAWPAGE_MINGW_ROOT}/bin" "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}"
)
rawpage_serial_tests(rawpage_composition_tests PREFIX "ui.composition."
    DL_PATHS "${RAWPAGE_MINGW_ROOT}/bin" "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}")
