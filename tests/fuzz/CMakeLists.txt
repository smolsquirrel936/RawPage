# tests/fuzz -- libFuzzer targets over the first-party COS reader (Stage 2 T5 and T6) and, from
# Stage 3 T13, over the reader and the writer together (fuzz_cos_roundtrip, D3-17).
#
# ONLY BUILT BY `portable-fuzz`. MinGW GCC has no libFuzzer, so these cannot be Windows targets;
# the root CMakeLists guards the add_subdirectory on RAWPAGE_BUILD_FUZZERS, which only that preset
# sets. See Tech-Stack-Plan.md 6.3 and risk R7 for why the sanitizer and fuzz gates live on Linux
# at all, and CLAUDE.md's convention 11 corollary for what a finding here obliges: reproduce it in
# x64-debug before calling it fixed.
#
# WHAT KEEPS THESE FROM ROTTING between Linux runs. The invariants are in tests/fuzz/*FuzzBody.h,
# and tests/unit replays corpus/malformed/ through the same functions on every Windows ctest run --
# and, for the round trip (RoundtripFuzzBody.h), tests/roundtrip/tst_roundtrip.cpp replays every corpus
# file, and tests/fuzz/seeds/ builds the seed writer on every preset.
# That is not fuzzing and does not pretend to be -- it is what makes a target that this machine
# cannot build still compile-checked and still reproducible here.
#
# A NOTE ON THE FLAGS. The preset passes -fsanitize=fuzzer-no-link to CMAKE_CXX_FLAGS, so every
# translation unit in the build gets coverage instrumentation (which is what makes the LIBRARY
# code -- pdf/cos/ -- discoverable by the fuzzer) while only these targets link the driver. That is
# why `fuzzer` appears below on the link line and `fuzzer-no-link` in the preset, and getting the
# two the wrong way round produces a link error in every unrelated executable.

function(rawpage_add_fuzz_target name source)
    add_executable(${name} ${source})
    target_include_directories(${name} PRIVATE "${CMAKE_SOURCE_DIR}")
    target_link_libraries(${name} PRIVATE ${ARGN} rawpage_cos rawpage_core)
    target_link_options(${name} PRIVATE -fsanitize=fuzzer)

    # `rawpage_common_flags` AND NOT `rawpage_strict`, and the difference is the whole of issue I-08.
    # These are drivers rather than product code, and the strict list turns the sanitizer's own
    # warnings into errors on some clang versions -- so `-Werror` stays off, which is what the
    # comment here has always said. What it did NOT say, and what nobody noticed, is that
    # `rawpage_common_flags` is also where `CXX_STANDARD 20` is set: skipping it to avoid `-Werror`
    # skipped the LANGUAGE, and these drivers had been compiled at clang's default standard since
    # Stage 2 T5. It built for as long as nothing they included needed C++20, and stopped the day
    # `core/backend.h` gained `core/Geometry.h`, whose `operator==() = default` does.
    #
    # `rawpage_assert_language_standard()` in the root CMakeLists now refuses to configure a target
    # that omits it, so the class is closed rather than this one instance
    # (`Stage4-ViewingSurface-Testing-Guide.md` §8, **I-08**). The LIBRARY under test is still strict.
    rawpage_common_flags(${name})
endfunction()

rawpage_add_fuzz_target(fuzz_cos_lexer fuzz_cos_lexer.cpp)
rawpage_add_fuzz_target(fuzz_cos_parser fuzz_cos_parser.cpp)   # T6, and the PRIMARY target (A-26)

# Stage 3 T13, decision D3-17: the reader and the writer against each other. It links rawpage_ops --
# the portable mutation library (D3-3) -- which is the reason that library builds on Linux at all.
rawpage_add_fuzz_target(fuzz_cos_roundtrip fuzz_cos_roundtrip.cpp rawpage_ops)

# Stage 5 T4, decision D5-21: core/text/ -- the layout analyzer and the normalizer -- over synthetic
# geometry decoded from the bytes, NaN and the infinities included. core/ only: no PDF, no engine.
rawpage_add_fuzz_target(fuzz_text_pipeline fuzz_text_pipeline.cpp)

# Stage 6 T2 (D6-29): bytes -> the backend's first-party walk -> pdf/ops/AnnotationReader ->
# core::AnnotationStore, under AnnotPipelineFuzzBody.h's invariants. T3 adds the appearance builder and
# T13 the XFDF branch to the same body.
rawpage_add_fuzz_target(fuzz_annot_pipeline fuzz_annot_pipeline.cpp rawpage_ops)

# Stage 7 T5 (D7-23): bytes -> the page walk -> pdf/ops/ObjectGraphCopier -> the payload re-read -> the sink's insert
# and replace into a fixed target, composed and verified, under AssemblyFuzzBody.h's invariants. T7 adds the assembler,
# T11 the outline reader and T17 the layer tree to the same body.
rawpage_add_fuzz_target(fuzz_assembly fuzz_assembly.cpp rawpage_ops)

# Stage 8 T3 (D8-32): bytes as a content stream -> pdf/cos/ContentStreamParser -> pdf/ops/ContentWalker over synthetic
# resources whose own streams are halves of the same bytes, under ContentStreamFuzzBody.h's invariants.
rawpage_add_fuzz_target(fuzz_content_stream fuzz_content_stream.cpp rawpage_ops)

# Stage 8 T4 (D8-32): bytes as a whole file -> pdf/ops/DocumentRewriter, five ways (packed, renumbered, at 1.4,
# linearized) -> each copy re-read and verified, under RewriteFuzzBody.h's invariants. T7 and T8 add their passes.
rawpage_add_fuzz_target(fuzz_rewrite fuzz_rewrite.cpp rawpage_ops)

# Stage 8c T3 (D8c-4, Stage 8c guide A-13): bytes as text -> core/text/TextShaper -- ICU's bidi and breaks, HarfBuzz's
# shaping -- over tests/fonts/' OFL faces lent under the table's families, under TextShaperFuzzBody.h's invariants.
rawpage_add_fuzz_target(fuzz_text_shaper fuzz_text_shaper.cpp)
target_compile_definitions(fuzz_text_shaper PRIVATE RAWPAGE_TEST_FONTS_DIR="${CMAKE_SOURCE_DIR}/tests/fonts")

# Stage 9 T3 (D9-2, Stage 9 guide A-16): bytes -> the backend's first-party walk -> pdf/ops/FormReader ->
# core::FormModel, its lookups, its own facts assessed and its search units, under FormPipelineFuzzBody.h's invariants.
# The reading half: T4 and T5 add the appearances and the fill commands to the same body.
rawpage_add_fuzz_target(fuzz_form_pipeline fuzz_form_pipeline.cpp rawpage_ops)

# Stage 9 T7 (D9-13, D9-14, D9-15, Stage 9 guide A-54): bytes as a form's script -> core/forms/FieldScript's host over a
# fixed form, or with scripts off the native path alone, under FieldScriptFuzzBody.h's invariants.
rawpage_add_fuzz_target(fuzz_field_script fuzz_field_script.cpp)

# Guide case A-27 (Stage 2) and A-83(a) (Stage 3): "Expect exactly N fuzz targets. ZERO IS A FAILURE,
# NOT A PASS." That case exists because A-25 and A-26 -- "no crashes in ten minutes" -- are passed
# trivially by a target that builds nothing. The count is asserted here, at configure time, so the
# build graph cannot quietly become empty between now and the Linux run.
#
# It was 1 at Stage 2 T5, 2 from T6, 3 from Stage 3 T13 with fuzz_cos_roundtrip, 4 from Stage 5 T4
# with fuzz_text_pipeline, 5 from Stage 6 T2 with fuzz_annot_pipeline, 6 from Stage 7 T5 with fuzz_assembly, 7 from Stage 8 T3 with fuzz_content_stream, 8 from Stage 8 T4 with fuzz_rewrite, 9 from Stage 8c T3 with fuzz_text_shaper, 10 from Stage 9 T3 with fuzz_form_pipeline, and 11 from Stage 9 T7 with fuzz_field_script. The next task to add or remove a target changes this number in the same commit. The assertion itself is
# cmake/RawPageFuzzTargets.cmake, where the gates.fuzz_count.* cases can prove it fires.
set(RAWPAGE_EXPECTED_FUZZ_TARGETS 11)
include("${CMAKE_SOURCE_DIR}/cmake/RawPageFuzzTargets.cmake")
rawpage_assert_fuzz_target_count(${RAWPAGE_EXPECTED_FUZZ_TARGETS})
