# Stage 8 T12, guide case A-70 (claude-plan/Stage8-SaveExport-Testing-Guide.md §5.14): the product exports, Pillow reads.
#
# tst_exportengine's hidden case `[A-70-files]` writes every format, colour, resolution and smoothing of one page through
# the shipped runner and encoders into OUT_DIR, with the page drawn whole beside each and a manifest; then
# tests/gates/check-image-export.py reads every file back with Pillow -- a program sharing no line with our encoders --
# and holds it to §3.7. A missing Python, Pillow or numpy FAILS it (exit 2 from the checker), never skips it.
#
# Required: -DTEST_BINARY=<rawpage_render_tests> -DOUT_DIR=<dir> -DCHECKER=<check-image-export.py> -DPYTHON=<python>

foreach(required TEST_BINARY OUT_DIR CHECKER PYTHON)
    if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
        message(FATAL_ERROR "RunExportReadback.cmake: ${required} is required (a Python 3 interpreter was not found at configure?)")
    endif()
endforeach()

# THE JUDGE FIRST (convention 7): six planted faults in Pillow's own files, each of which it must find, and a clean set.
execute_process(COMMAND "${PYTHON}" "${CHECKER}" --self-test RESULT_VARIABLE judged)
if(NOT judged EQUAL 0)
    message(FATAL_ERROR "check-image-export.py --self-test under ${PYTHON}: exit ${judged} -- the judge does not find what it must; nothing was read back")
endif()

execute_process(COMMAND "${TEST_BINARY}" "[A-70-files]" RESULT_VARIABLE rc)
if(NOT rc EQUAL 0)
    message(FATAL_ERROR "the export case that writes A-70's files failed (exit ${rc}); nothing was read back")
endif()
if(NOT EXISTS "${OUT_DIR}/manifest.json")
    message(FATAL_ERROR "the export case wrote no ${OUT_DIR}/manifest.json; nothing was read back")
endif()
execute_process(COMMAND "${PYTHON}" "${CHECKER}" "${OUT_DIR}" RESULT_VARIABLE checked)
if(NOT checked EQUAL 0)
    message(FATAL_ERROR "check-image-export.py: exit ${checked} -- see its lines above")
endif()
