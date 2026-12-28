# pdf/ops/ -- rawpage_ops, the engine-side realization of each mutation. Stage 3 T3, decision D3-3
# (claude-plan/Stage3-Mutation-Plan.md section 3).
#
# A PORTABLE library of its own, linking rawpage_cos and NO ENGINE -- and that is the decision, not
# a tidy-up. The page-object walk and the desired-state sink are the memory-unsafe code Stage 3 adds
# above the writer: offsets, object numbers from a damaged file, a tree that may loop. portable-asan
# and portable-fuzz are the only sanitizer coverage this project has (O10, Implementation-Plan.md
# section 8), so this library is added BEFORE pdf/CMakeLists.txt's portable-subset return and builds
# on Linux.
#
# The path of least resistance would have been to put pdf/ops/ beside pdf/DocumentBackendImpl in
# rawpage_pdfium, which is where the backend lives. That would have put Stage 3's riskiest code
# exactly where ASan cannot reach it. DocumentBackendImpl DELEGATES to this library instead (T4, T8).
#
# rawpage_tests links it under rawpage_assert_headless(), whose forbidden list is unchanged: the
# gate case gates.headless_assert.ops_carrying_pdfium_is_caught proves an engine arriving through
# this library would still be refused (guide case A-03). And tools/layer-lint's `pdf-cos` entry keeps
# the dependency one-way: pdf/cos/ may not include pdf/ops/ (guide case A-05).

add_library(rawpage_ops STATIC
    PageOps.h
    PageOps.cpp
    MutationSinkImpl.h
    MutationSinkImpl.cpp

    # Stage 3 T8 (D3-4): compose, write, re-read from the path, verify, adopt -- shared by both backends.
    RevisionWriter.h
    RevisionWriter.cpp

    # S7 T2 (D7-2): what names a page, and what a page command does to it -- the deleted page's references
    # cleared, removed or unlinked, the by-index ones reported, and the ledger that makes an undo after a save exact.
    ReferenceRepair.h
    ReferenceRepair.cpp

    # S7 T5 (D7-4, D7-6): pages out of one document with everything they reach, each object once, inheritance made
    # each page's own, the page tree left behind -- written as the payload an insert or a replace carries.
    ObjectGraphCopier.h
    ObjectGraphCopier.cpp

    # S7 T7 (D7-5 as amended by D7-25, D7-30): a NEW document from copied pages -- the tree balanced, the /ID fresh,
    # written by pdf/cos/FullWriter and read back before it counts -- and the folder a split writes into.
    DocumentAssembler.h
    DocumentAssembler.cpp
    # S7 T10 (D7-16): many files as one new document -- each input's pages, outline, fields and layers joined, and
    # built and verified by the assembler.
    DocumentMerger.h
    DocumentMerger.cpp
    # S8 T4 (D8-3): every COPY through one pipeline -- the passes, pdf/cos/FullWriter's options or pdf/cos/Linearizer,
    # the file read back from its path and verified.
    DocumentRewriter.h
    DocumentRewriter.cpp
    # S8 T7 (D8-13, D8-14, D8-16): where a file's bytes are; and a copy's passes -- the discards, the images written
    # again at the size they are drawn, the clean-up.
    SpaceAudit.h
    SpaceAudit.cpp
    # S8 T10 (D8-18): PDF/A-1b, 2b, 3b, PDF/X-1a and X-4 checked by a TABLE of rules, each violation by rule, object and
    # page -- one read and one walk for all five.
    ConformanceChecker.h
    ConformanceChecker.cpp
    ConformanceRepair.h
    ConformanceRepair.cpp
    SrgbProfile.inc
    ConformanceRules.def
    OptimizeOps.h
    OptimizeOps.cpp
    # S8 T8 (D8-15, Q3): a font program cut to the glyphs shown, glyph ids kept, by HarfBuzz's subsetter -- and which
    # glyphs a font's codes reach.
    FontSubsetter.h
    FontSubsetter.cpp
    # Stage 8c T4 (D8c-5): one face embedded as a Type0 font over a CIDFontType2, Identity-H, its subset, `/W` and
    # `/ToUnicode` -- and a shaped run shown in it, `/ActualText` where its glyphs cannot carry its text.
    EmbeddedFontWriter.h
    EmbeddedFontWriter.cpp
    # Stage 8c T5: the ONE emitter of laid-out typed text -- every writer above and below that draws text goes through it.
    TypedTextWriter.h
    TypedTextWriter.cpp
    # S7 T16 (D7-8, D7-46): every page made one form, drawn onto sheets n-up or as a booklet as core/doc/Imposition plans
    # them, with the marks -- built and verified by the assembler.
    ImpositionOps.h
    ImpositionOps.cpp
    # Stage 8 T17 (D8-29) -- a report drawn from `core/doc/Report.h`'s description: the comments summary, and T18's two.
    ReportBuilder.h
    ReportBuilder.cpp
    # S7 T17 (D7-9): the layers read first-party, composed from the model whole, a merged group repointed, and the
    # view-only section the screen's hidden groups are handed to the engine in.
    LayerOps.h
    LayerOps.cpp
    # S7 T18 (D7-10, D7-48): the structure tree read first-party, composed from the model where a command changed it, and
    # its export written.
    StructureOps.h
    StructureOps.cpp

    # S8 T5 (D8-8, D8-9): the Info dictionary and the XMP packet read first-party, an edit composed into both, and the
    # modification date a save writes.
    MetadataOps.h
    MetadataOps.cpp

    # S8 T6 (D8-11): a flatten's placement by ISO 32000-1 12.5.5, its drawing, and a form's fields taken out with their widgets.
    FlattenOps.h
    FlattenOps.cpp

    # S7 T6 (D7-20's reading, D7-25): how many signatures a document carries -- what Save As that rewrites asks about.
    SignatureFields.h
    SignatureFields.cpp

    # S7 T14 (D7-7, D7-44): a decoration's streams and marks, and the page's resources while it is decorated.
    DecorationOps.h
    DecorationOps.cpp

    # S4 T10 (D4-12). A READER in a directory named for operations, and the reason is that /Trans
    # is document semantics rather than object model: PageOps sits on the same line. It exists at
    # all because PDFium's C API exposes page transitions nowhere, which makes it the first read
    # in the project that D4-3's "read through PDFium" cannot cover.
    TransitionReader.h
    TransitionReader.cpp

    # S5 T8 (D5-12). The second such reader: an embedded file's /Desc, which PDFium's attachment API
    # does not read (it reads the embedded file's params dictionary instead). Names only to match.
    EmbeddedFileReader.h
    EmbeddedFileReader.cpp
    AttachmentFiles.h
    AttachmentFiles.cpp

    # S6 T2 (D6-3). The third: every page's /Annots, read first-party because editing needs each
    # annotation's object number and its dictionary as written, which PDFium's API does not give.
    AnnotationReader.h
    AnnotationReader.cpp

    # S6 T3 (D6-4, D6-5, D6-6): what an annotation intent means as COS objects -- a created
    # annotation's dictionary, an edited one's keys over the dictionary on disk, a page's /Annots --
    # and the /AP normal appearance RawPage draws for every type it creates (Highlight first).
    AnnotationOps.h
    AnnotationOps.cpp
    AppearanceStreamBuilder.h
    AppearanceStreamBuilder.cpp
    # S7 T13 (D7-36): a PDF page as a stamp's picture -- read once from the copier's payload, and drawn as one form
    # XObject whose graph a save writes once however many times it is placed.
    PageStamp.h
    PageStamp.cpp

    # S6 T13 (D6-20): FDF, which is PDF syntax and so read with pdf/cos/'s repair scan and AnnotationReader's own
    # dictionary parse -- and the one read and one write of an exchange FILE, either syntax (XFDF is core/doc/'s).
    FdfCodec.h
    FdfCodec.cpp

    # S9 T3 (D9-2): /AcroForm read first-party into core::FormModel -- held to agree with PDFium's reading, field by field.
    FormReader.h
    FormReader.cpp

    # S9 T4 (D9-7): every appearance RawPage writes for a widget is its own -- text in any script through
    # TypedTextWriter, ZapfDingbats states, choices, push buttons with their icons.
    FieldAppearanceBuilder.h
    FieldAppearanceBuilder.cpp

    # S9 T5 (D9-3, D9-4, D9-12): what a value owns on a field's and a widget's dictionaries -- /V, /I, /RV, /DA, /AP,
    # /AS -- written, or put back as the file had them; /AcroForm /DR /Font gaining what a /DA names.
    FormFieldOps.h
    FormFieldOps.cpp

    # S7 T11 (D7-10). The fourth first-party reader: the outline, because editing an item needs its object and its
    # dictionary as written -- held to agree with PDFium's reading -- and what an edited item's dictionary becomes.
    OutlineReader.h
    OutlineReader.cpp
    OutlineOps.h
    OutlineOps.cpp
    OutlineFiles.h
    OutlineFiles.cpp

    # S7 T12 (D7-10, D7-35). The fifth: the named destinations -- which table each name is in and what its value was
    # written as, held to agree with PDFium's reading -- so a rename keeps its table and a pair not changed its bytes.
    DestinationReader.h
    DestinationReader.cpp

    # S8 T3 (D8-6): what a document's pages show -- codes by font, images by size, colour spaces, transparency, pattern
    # cells -- for the optimizer, the subsetter, the conformance checker and the picture export; and how a composite
    # font's strings divide into codes.
    CodeSpace.h
    CodeSpace.cpp
    ContentWalker.h
    ContentWalker.cpp

    # S8 T12 (D8-22, D8-23): a picture written as PNG, JPEG, BMP or TIFF a row at a time, and a document's own images
    # exported as they are.
    ImageWriter.h
    ImageWriter.cpp
    ExportOps.h
    ExportOps.cpp
)

target_include_directories(rawpage_ops PUBLIC "${CMAKE_SOURCE_DIR}")
target_link_libraries(rawpage_ops PUBLIC rawpage_core rawpage_cos)

# HarfBuzz's subsetter (Stage 8 T8, Stage8-SaveExport-Plan.md Q3; Tech-Stack-Plan.md 4.2): PRIVATE, so no pdf/ops/
# header names it and nothing above this library links against it by accident. vcpkg's `subsetting` feature builds it
# with no default features -- no FreeType, no ICU. Licence: tools/license-audit/spdx-map.json's `harfbuzz` row.
find_package(harfbuzz CONFIG REQUIRED)
target_link_libraries(rawpage_ops PRIVATE harfbuzz::harfbuzz-subset harfbuzz::harfbuzz)

# The picture encoders (Stage 8 T12, D8-22): libpng, libtiff and libjpeg-turbo, all three in vcpkg's `codecs` feature on the
# Windows and Linux presets (Stage8-SaveExport-Plan.md 2's row) and already audited by tools/license-audit, which reads the
# installed tree. PRIVATE, as HarfBuzz is: no pdf/ops/ header names one (pdf/ops/ImageWriter.h holds none).
find_package(PNG REQUIRED)
find_package(TIFF REQUIRED)
find_package(JPEG REQUIRED)
target_link_libraries(rawpage_ops PRIVATE PNG::PNG TIFF::TIFF JPEG::JPEG)

rawpage_strict(rawpage_ops)           # -Werror, like the rest of pdf/
