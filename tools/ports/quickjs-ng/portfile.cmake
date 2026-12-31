# quickjs-ng 0.19.0 -- an overlay of vcpkg's own `quickjs-ng` port (ports/quickjs-ng at the pinned baseline 94a5411,
# version 0.16.1), for Stage 9 guide I-08 (Stage9-Forms-Testing-Guide.md §8), the user's decision of 2026-12-31.
#
# WHAT IS CHANGED from the baseline's port, and nothing else:
#   * the version, 0.16.1 -> 0.19.0, and its SHA512. vcpkg's registry stops at 0.16.2; 0.17 ... 0.19 are upstream's
#     releases of 2026-09-18, 2026-11-01 and 2026-12-23. Upstream's own interrupt checks in six Array methods (every,
#     reduce, includes, indexOf, lastIndexOf, find -- commit ad874efb) come with it.
#   * PATCHES interrupt-on-indexed-reads.patch: two hunks in quickjs.c. JS_TryGetPropertyInt64 and JS_GetPropertyInt64,
#     past their fast-array path, count the read toward the interrupt poll (js_poll_interrupts) and fail with the
#     engine's exception when the embedder's handler ends the run.
#
# WHY. RawPage ends a form's runaway script through the interrupt handler (D9-13, core/forms/FieldScript.cpp), and
# the engine asks that handler only at bytecode branches, calls, and a few loops of its own. A native loop over a
# sparse array or an array-like -- `new Array(1e5).join("")`, `Array.prototype.reverse.call({length: 1e15})`, slice,
# sort, with, from, String.raw -- runs no bytecode between two reads, so it held the script thread for seconds, or
# for ever, with the clock never read (fuzz_field_script on CI run 52880938685). Every such loop reads its elements
# through one of those two functions, which is why the patch is there and not in each method.
#
# WHO REMOVES IT. Whoever finds upstream polling in those two functions (or in every element-walking native) drops
# the patch; whoever finds vcpkg's registry at 0.19.0 or later, with the patch gone, drops this overlay. Until then
# a version bump here re-reads the patch against the new quickjs.c (`git apply --check`) and re-runs
# tst_fieldscript's [9-A-08] cases, the patch's own controls.

if(VCPKG_TARGET_IS_WINDOWS)
    vcpkg_check_linkage(ONLY_STATIC_LIBRARY)
endif()

vcpkg_from_github(
    OUT_SOURCE_PATH SOURCE_PATH
    REPO quickjs-ng/quickjs
    REF v${VERSION}
    SHA512 a2903cbdb484468f7784e8afa7e59d3d8af263735ca3c9c77f3cf593c0ec40e36ebbf87aa28cfba8839ed33cc3ef0ede5103e0255d920b5b6b7190c759127a33
    HEAD_REF master
    PATCHES
        interrupt-on-indexed-reads.patch
)

vcpkg_check_features(OUT_FEATURE_OPTIONS FEATURE_OPTIONS
    FEATURES
        libc          QJS_BUILD_LIBC
)

vcpkg_cmake_configure(
    SOURCE_PATH "${SOURCE_PATH}"
    OPTIONS
        ${FEATURE_OPTIONS}
)

vcpkg_cmake_install()

vcpkg_cmake_config_fixup(CONFIG_PATH lib/cmake/qjs PACKAGE_NAME qjs)

vcpkg_copy_tools(
    TOOL_NAMES qjs qjsc
    AUTO_CLEAN
)

file(REMOVE_RECURSE "${CURRENT_PACKAGES_DIR}/debug/include")
file(REMOVE_RECURSE "${CURRENT_PACKAGES_DIR}/debug/share")

file(INSTALL "${CMAKE_CURRENT_LIST_DIR}/usage" DESTINATION "${CURRENT_PACKAGES_DIR}/share/${PORT}")
vcpkg_install_copyright(FILE_LIST
    "${SOURCE_PATH}/LICENSE"
    "${SOURCE_PATH}/libunicode-table.h"
)
