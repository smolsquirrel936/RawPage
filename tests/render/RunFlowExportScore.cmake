# Stage 8 T14, guide case A-83 (claude-plan/Stage8-SaveExport-Testing-Guide.md §5.16): the product exports, the scorer grades.
#
# tst_flowexport's hidden case `[A-83-files]` exports every labelled corpus file -- Stage 5's ten and Stage 8's three --
# through the shipped builder and writers into OUT_DIR, each as its flow dump, plain text both ways, HTML both ways and
# RTF, with a manifest; then tools/export-fidelity/score.py, the standard library only and sharing no line with the
# writers, reads each FILE back and scores it against its label on the guide's §3.2 rows, writing OUT_DIR/scores.json.
# A figure below its bar is RECORDED, not failed (A-83); a structural check that fails -- an unbalanced RTF, a script in
# HTML, a layout column out of line -- fails the test. A missing Python fails it, never skips it.
#
# Stage 8 T15 (A-87, A-91): and Word, `.docx` by RawPage's own writer, scored the same way -- and every `.docx` held to
# what a package is by tools/export-fidelity/package.py (its own self-test first, as the scorer's). Word's OWN
# conversions, where the composition suite's by-hand "[A-88-word]" left them, are scored beside ours and checked by
# nothing: they are Word's.
#
# Stage 8 T16 (A-91 ... A-93): and Excel and PowerPoint -- `.xlsx` a sheet per table and a sheet per page, `.pptx` a
# slide per page -- each held to package.py beside the `.docx`, and scored on §3.2's Excel and PowerPoint rows. What the
# real Excel and PowerPoint read of them (tools/export-fidelity/office-open.ps1 and the hidden "[A-93-drawn]", by hand)
# is compared only when it was read after this run wrote the file -- so never here, where every file is written anew.
#
# Required: -DTEST_BINARY=<rawpage_render_tests> -DOUT_DIR=<dir> -DSCORER=<score.py> -DPACKAGE=<package.py> -DPYTHON=<python>

foreach(required TEST_BINARY OUT_DIR SCORER PACKAGE PYTHON)
    if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
        message(FATAL_ERROR "RunFlowExportScore.cmake: ${required} is required (a Python 3 interpreter was not found at configure?)")
    endif()
endforeach()

# THE JUDGE FIRST (convention 7): its planted faults -- a block dropped, two swapped, a span lost, a run's weight, a
# column moved, a script let through -- each of which it must find.
execute_process(COMMAND "${PYTHON}" "${SCORER}" --self-test RESULT_VARIABLE judged)
if(NOT judged EQUAL 0)
    message(FATAL_ERROR "score.py --self-test under ${PYTHON}: exit ${judged} -- the scorer does not find what it must; nothing was scored")
endif()

file(REMOVE_RECURSE "${OUT_DIR}")
execute_process(COMMAND "${TEST_BINARY}" "[A-83-files]" RESULT_VARIABLE rc)
if(NOT rc EQUAL 0)
    message(FATAL_ERROR "the export case that writes A-83's files failed (exit ${rc}); nothing was scored")
endif()
if(NOT EXISTS "${OUT_DIR}/manifest.json")
    message(FATAL_ERROR "the export case wrote no ${OUT_DIR}/manifest.json; nothing was scored")
endif()
execute_process(COMMAND "${PYTHON}" "${PACKAGE}" --self-test RESULT_VARIABLE judged)
if(NOT judged EQUAL 0)
    message(FATAL_ERROR "package.py --self-test: exit ${judged} -- the package judge does not find what it must")
endif()
set(packages "")
foreach(extension docx xlsx pptx)
    file(GLOB written "${OUT_DIR}/*.${extension}")
    list(LENGTH written count)
    if(count EQUAL 0)
        message(FATAL_ERROR "the export case wrote no .${extension} into ${OUT_DIR}; nothing was checked")
    endif()
    list(APPEND packages ${written})
endforeach()
execute_process(COMMAND "${PYTHON}" "${PACKAGE}" ${packages} RESULT_VARIABLE packaged)
if(NOT packaged EQUAL 0)
    message(FATAL_ERROR "package.py: exit ${packaged} -- a package is not what a package is; see its lines above")
endif()
execute_process(COMMAND "${PYTHON}" "${SCORER}" "${OUT_DIR}" RESULT_VARIABLE scored)
if(NOT scored EQUAL 0)
    message(FATAL_ERROR "score.py: exit ${scored} -- see its lines above")
endif()
