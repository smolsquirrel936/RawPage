# tests/unit -- the headless suite.
#
# THE STANDING PROOF: this target links rawpage_core, rawpage_cos and -- from Stage 3 T3 -- the
# portable rawpage_ops (D3-3), and NOTHING ELSE. If the
# full domain suite cannot pass without a display and without a PDF engine, the layer
# boundary has already leaked -- and it will have leaked quietly, months before anyone
# notices. Tech-Stack-Plan.md 9 names this as a verification step in its own right.
#
# It is asserted below rather than left as a convention, because a convention survives
# exactly until someone needs one widget class in a test.
#
# Stage 2 T1 moved the assertion itself into cmake/RawPageHeadless.cmake and added rawpage_pdfium
# to its forbidden list (D2-2). It is included rather than written here so that the gate fixture at
# tests/gates/fixtures/headless-assert/ exercises the REAL function -- a fixture carrying its own
# copy would prove that the copy fires.

find_package(Catch2 3 REQUIRED)

add_executable(rawpage_tests
    $<$<PLATFORM_ID:Windows>:../support/ThreadStorageCheck.cpp>   # Stage 8 guide I-15
    tst_workerthread.cpp          # Stage 8 guide I-15
    tst_result.cpp
    tst_units.cpp
    tst_geometry.cpp
    tst_log.cpp
    tst_actionregistry.cpp        # Stage 1 T3
    tst_actionalias.cpp           # Stage 2 T18 -- Stage 1 guide case A-26, finally run. The alias
                                  #   MECHANISM has had zero rows since T3, and the two cases in
                                  #   tst_actionregistry that were meant to cover it loop over an
                                  #   empty array. This drives the resolution algorithm with real
                                  #   rows from tests/unit/fixtures/ActionAliasFixture.def (D2-10).
    tst_keybindings.cpp           # Stage 1 T4
    tst_settings.cpp

    # S2 T15 -- the sixteen pageDisplay/ and performance/ rows. Separate from tst_settings.cpp
    # because that file tests the MECHANISM (typed get/set, clamping, migration, the codecs) and
    # every one of its cases would pass with an empty table; this one tests the TABLE, including
    # that the four defaults which used to live in C++ structs still agree with the rows that took
    # them over.
    tst_stage2settings.cpp        # Stage 2 T15 -- guide case A-63
    tst_recentfiles.cpp           # Stage 1 T5
    tst_comparepairs.cpp          # the Compare dialog's memory -- S5 guide A-126

    # S4 T3 -- session restore, the one Stage 4 feature that fails BETWEEN runs, and the only
    # stage-4 subject a headless suite can reach in full. tst_fingerprint.cpp is separate because
    # its subject is ARITHMETIC over synthetic MonitorInfo values -- the hash and the clamp -- and
    # every case in it would pass with an empty session file.
    tst_sessionstate.cpp
    tst_fingerprint.cpp

    # S4 T8 -- the snap resolver's arithmetic (D4-6) and the guide round trip. HEADLESS by design:
    # the plan puts tst_snap in this target precisely because the precedence and the device-pixel
    # threshold must be provable with no widget; the ruler, the drag and the repaint are
    # tests/ui/tst_rulers.cpp's half.
    tst_snap.cpp

    tst_annotation.cpp            # Stage 6 T2 -- guide A-20: the annotation model's invariants, read and JSON
    tst_annotstore.cpp            # Stage 6 T2 -- guide A-21, A-22 and the fuzz body's replay (A-23): threads,
                                  #   states, queries and hostile input, through pdf/ops/AnnotationReader
    tst_annotationops.cpp         # Stage 6 T3 -- guide A-24 … A-30: the write path, one type end to end --
                                  #   the content-stream builder and its re-read, a highlight's appearance,
                                  #   the sink's listings, save, undo, identity, preservation, verify
    tst_annotedit.cpp             # Stage 6 T5 -- guide A-26 through the command, A-28/A-29 for the four
                                  #   in-place commands, A-43's headless half (D6-27), D6-30's geometry
    tst_annotmarkup.cpp           # Stage 6 T6 -- what the markup tools and the note write: the appearances
                                  #   in each quadrilateral's own frame, references between created
                                  #   annotations across a save, and verify's reference check
    tst_stage6settings.cpp        # Stage 6 T6 -- the three identity/* rows (D6-13) and convention 11's grep
    tst_typedtext.cpp             # Stage 6 T7 -- typed text below the widgets: which face draws each
                                  #   character, what is refused by name, the lines, /DA, the free-text
                                  #   frame and its fitting (D6-7, D6-34; A-56's rule half)
    tst_annotfreetext.cpp         # Stage 6 T7 -- guide A-55 and A-57 below the tools: the three typed kinds
                                  #   made, edited and saved, no content stream changed, and the /AP
                                  #   decoded first-party to what was typed
    tst_drawnshapes.cpp           # Stage 6 T8 -- the drawing kinds' geometry: the ink curve read back from the
                                  #   builder's stream (A-59), the eraser (A-60), endings, clouds, Shift
    tst_annotdrawing.cpp          # Stage 6 T8 -- what the drawing tools write: every kind saved and read back
                                  #   (A-58, A-27, A-32), every appearance well-formed (A-66), blends (A-63),
                                  #   a file's shapes redrawn (A-26), an erase's command (A-60), A-29
    tst_annotthreads.cpp          # Stage 6 T9 -- the Comments pane below the widgets: group, sort and filter
                                  #   graded against the threads label (A-67), replies and statuses saved and
                                  #   read back (A-68, A-69), a thread deleted as one step (A-71), numbers (A-72)
    tst_stamps.cpp                # Stage 6 T10 -- what a stamp is and what the writer makes of it: Table 181,
                                  #   the baked dynamic lines (A-76), a JPEG byte for byte and pixels with their
                                  #   mask (A-77), one image written once (A-78), a resize carried and a turn
                                  #   redrawn (A-80), a foreign stamp refused, A-29's image line
    tst_profilestore.cpp          # Stage 6 T10 -- the custom-stamp library: two files a stamp, damage reported
                                  #   and the rest loaded (A-79), what is not an image refused
    tst_attachments.cpp           # Stage 6 T11 -- the files a document carries: the model and its policy hook,
                                  #   the reading against the label (A-82, A-84), add and delete saved and undone
                                  #   (A-83), a pushpin's /FS, and D6-23's side files (A-86)
    tst_sounddata.cpp             # Stage 6 T14 -- a Sound's samples: WAV in, ISO's big-endian PCM out and back, saved
                                  #   and read back byte for byte (A-101); a non-PCM WAV refused by its tag
    tst_redaction.cpp             # Stage 6 T14 -- a redaction mark: its two appearances, saved, every content stream
                                  #   byte-identical (A-100); its overlay edited; its exchange
    tst_measure.cpp               # Stage 6 T12 -- what a measurement measures: the arithmetic against hand values
                                  #   (A-87), /Measure written and read back and the corpus's read (A-88),
                                  #   calibration's ratio (A-90's arithmetic), the reading in /Contents and a
                                  #   dimension's leaders (A-92), a self-intersecting area refused by name
    tst_fdf.cpp                   # Stage 6 T13 -- comments as FDF and XFDF: the corpus round trip saved and
                                  #   reopened (A-93), the Acrobat-shaped files against their labels (A-94), the
                                  #   merge by /NM and its one undo (A-95), a filtered export (A-96), a hostile
                                  #   XFDF refused by key in bounded time (A-97)
    tst_migrate.cpp               # Stage 6 T13 -- comments carried to a revision over synthetic pages: markup by
                                  #   the words it covers, a note by its nearest line, a thread with its comment,
                                  #   and what cannot be placed reported and never placed (A-98, A-99 headless)

    # S4 T12 -- core/render/FitPolicy (D4-14), which closes Stage 2's I-28. HEADLESS for the same
    # reason tst_snap is: which rectangle a fit measures and what zoom satisfies it are arithmetic,
    # and the assertion is on the NUMBER rather than on the mode -- the whole of I-28's lesson. The
    # engine half, where a real page's objects are unioned, is tests/render/tst_contentbox.cpp.
    tst_fitpolicy.cpp

    # S4 T4 -- the read-only models VOCABULARY: counting a tree, finding a name, parsing a PDF
    # date. The claims about real documents are tests/render/tst_docmodels.cpp's, because they are
    # claims about a READER and this target may never link the engine.
    tst_outline.cpp
    tst_metadata.cpp
    tst_commandline.cpp           # Stage 1 T8
    tst_logbuffer.cpp             # Stage 1 T14
    tst_singleinstance.cpp        # Stage 1 T15 -- guide case A-61
    tst_backend.cpp               # Stage 2 T1  -- guide case A-46, the engine-interface census
    tst_cos_lexer.cpp             # Stage 2 T5  -- guide case A-15, and the fuzz body's
                                  #                only Windows caller (tests/fuzz)
    tst_cos_parser.cpp            # Stage 2 T6  -- guide cases A-16 and A-17
    tst_cos_filters.cpp           # Stage 2 T7  -- guide cases A-18 and A-19
    tst_xreftable.cpp             # Stage 2 T7  -- guide case A-20
    tst_xrefrepair.cpp            # Stage 2 T8  -- guide cases A-21 and A-22, the exit criterion
    tst_docvocabulary.cpp         # Stage 2 T8  -- core/doc/Revision and Scope (D2-5)
    tst_pagetree.cpp              # Stage 2 T9  -- core/doc/Page, PageTree, RenderRequest; Stage 7 T2 the page-order
                                  #   set operations on the tree and the annotation store (S7 guide A-17)
    tst_pagemap.cpp               # Stage 7 T2  -- core/doc/PageMap and the map beside a Scope (D7-3, S7 guide A-18)
    tst_reference_repair.cpp      # Stage 7 T2  -- the headless half of the page commands: what an update holds (A-24),
                                  #   what is refused by key (A-26), and the by-index references left alone (A-22)
    tst_remap.cpp                 # Stage 7 T3  -- D7-3's consumers in core/ over a fake engine with an ORDER: the
                                  #   cache, the disk tier that does not remap, the scheduler, the text index and
                                  #   its epoch, a search, a selection, the find bar's hits (S7 guide A-30, A-31, A-34)
    tst_copier.cpp                # Stage 7 T5  -- the copier's payload against its source, read first-party, and an
                                  #   insert and a replace saved, undone and redone (S7 guide A-39 ... A-43, A-45)
    tst_composememo.cpp           # Stage 7 T4  -- the compose that keeps what it composed writes what one from nothing
                                  #   writes, over every editable corpus file (S7 guide A-128), and the late refusal
                                  #   taken back through a real sink (A-36's headless half)
    tst_fullwriter.cpp            # Stage 7 T6  -- Save As that rewrites: one revision of what is reached, numbers kept,
                                  #   the file compacted, every undo after it bringing back what it dropped, the signed
                                  #   question's answers and Save a Copy (S7 guide A-122 ... A-126, headless halves);
                                  #   from Stage 8 T4 its OPTIONS, and Stage 7's bytes unchanged (S8 guide A-25, A-26)
    tst_linearize.cpp             # Stage 8 T4  -- every corpus file packed, renumbered, at 1.4 and linearized, held to
                                  #   its source object for object, each copy kept for qpdf (S8 guide A-24, A-27)
    tst_rewriter.cpp              # Stage 8 T4  -- D8-3's pipeline and core/doc/CopyRunner: every edited file copied each way
                                  #   and verified from its path; the tab unmoved; nothing half-written; signed, repaired
                                  #   and disagreeing documents; a version reported, not claimed (S8 guide A-24 ... A-30)
    tst_spaceaudit.cpp            # Stage 8 T7  -- where a file's bytes are: the sum over every corpus file, both readings,
                                  #   and each object's place against dead-weight's label and the files' own text (A-45, A-46)
    tst_optimize.cpp              # Stage 8 T7  -- the images each as its label says, the two encoders, JBIG2 and K > 0,
                                  #   each discard and nothing beside it (S8 guide A-47, A-49 ... A-51, headless halves)
    tst_optimizeprofile.cpp       # Stage 8 T9  -- profiles: the built-ins, JSON both ways and refused by field, the store's
                                  #   kind, the setting resolved; the estimate written to the byte (S8 guide A-57, A-58)
    tst_conformance.cpp           # Stage 8 T10 -- conformance: every rule fires on its bad file alone, the good files clean
    tst_conformancecopy.cpp       # Stage 8 T11 -- a conforming copy: repaired, checked, claimed only when its own file passes
    tst_imagewriter.cpp           # Stage 8 T12 -- the picture encoders read back by libpng, libtiff, libjpeg and a BMP reader:
                                  #   every format, colour and resolution, diffusion, multi-page TIFF, no file half-written (A-70, A-73)
    tst_exportplan.cpp            # Stage 8 T12 -- which pages into which files: names, a pattern that collides refused, the
                                  #   permission bits read (A-71, A-73, A-74 headless halves)
    tst_printplan.cpp             # Stage 8 T13 -- the print plan against hand tables: pages, sheets, sides, copies, scaling,
                                  #   orientation, the printable area and imposition at print time (A-76)
    tst_flowdocument.cpp          # Stage 8 T14 -- core/export/FlowDocument and its text, HTML and RTF writers (D8-26, A-83 ... A-86):
                                  #   headings, lists, ruled spans, placeholders, no script, seven-bit RTF, both text modes
    tst_docxwriter.cpp            # Stage 8 T15 -- core/export/OpcPackage and DocxWriter (D8-27, D8-28, A-87, A-91): a ZIP of
                                  #   sorted parts that inflates back, every part well formed, spans, lists, links, no date
    tst_officewriters.cpp         # Stage 8 T16 -- core/export/XlsxWriter and PptxWriter (D8-27, D8-28, A-91 ... A-93): numbers as
                                  #   numbers and text never a formula, spans merged, a slide per page, boxes placed and turned
    tst_exportops.cpp             # Stage 8 T12 -- a document's own images as they are, against the corpus labels' hashes (A-72)
                                  #   and what is not checked said, our verdicts written for veraPDF (S8 guide A-61 ... A-63)
    tst_fonts.cpp                 # Stage 8 T8  -- fonts: each face cut to its label's glyphs, what stays whole and why,
                                  #   unembedding by name and width, embedding a stand-in's face (S8 guide A-52 ... A-55)
    tst_merge.cpp                 # Stage 7 T10 -- merge: fields renamed or merged, layers unioned, inputs skipped by
                                  #   key, separators, the outline per file, cancel (S7 guide A-66 ... A-71, headless)
    tst_assembler.cpp             # Stage 7 T7  -- new documents: one revision, a fresh /ID, a balanced tree, the pages
                                  #   as they stand; the folder write refused whole on a collision and taken back on a
                                  #   failed verify (S7 guide A-47, A-48's control, A-50, headless halves)
    tst_pagesedit.cpp             # Stage 7 T8  -- rotation over a set and its filters, Stage 3's line replaying, the
                                  #   clipboard's payload, what each page carries, the snapshot's copy, defaultPageSize
                                  #   (S7 guide A-59, A-55's codec, A-57's data, A-45's key)
    tst_pageedits.cpp             # Stage 7 T9  -- boxes, crop, resize, renumber and thumbnails through the shipped sink,
                                  #   read back first-party; undone before and after a save (S7 guide A-58, A-60 ...
                                  #   A-63, headless halves)
    tst_outlineedit.cpp           # Stage 7 T11 -- the six bookmark commands through the shipped sink, read back
                                  #   first-party: what a rename writes, the hierarchy's links, every target kind, a page
                                  #   command's remap, hostile lines (S7 guide A-76 ... A-78, headless halves)
    tst_destinations.cpp          # Stage 7 T12 -- the three destination commands through the shipped sink, read back
                                  #   first-party: each entry in its table, the tree flat, a pair kept as written, links
                                  #   and bookmarks renamed and cleared with it, a page command's remap (S7 guide A-82)
    tst_links.cpp                 # Stage 7 T12 -- following, verifying and URL detection, pure; a link's fields through
                                  #   Stage 6's commands and the shipped sink (S7 guide A-84 ... A-88, headless halves)
    tst_headerfooter.cpp          # Stage 7 T14 -- the header/footer engine, pure: every field per page against hand values,
                                  #   the lines on the page as shown at each rotation, shrink, the spec's bounds, the Bates
                                  #   allocator (S7 guide A-92, A-93, A-95, A-96 headless halves)
    tst_decoration.cpp            # Stage 7 T14 -- headers, footers and Bates through the shipped sink, read back first-party:
                                  #   apply, save, remove, save leaves every page as it was over the corpus; another
                                  #   producer's untouched; undo after a save (S7 guide A-91, A-94, A-95's first-party half)
    tst_watermark.cpp             # Stage 7 T15 -- the watermark engine, pure: natural sizes, anchors, rotation, scale, tiling
                                  #   and the page as shown, against hand values; the spec's bounds and JSON (S7 guide A-99)
    tst_watermarksink.cpp         # Stage 7 T15 -- watermarks through the shipped sink: apply, save, remove the one chosen,
                                  #   remove all leaves pages and catalog as they were over the corpus; updates keeping a
                                  #   picture by reference; print/screen-only groups; an image as a page (A-100, A-101)
    tst_imposition.cpp            # Stage 7 T16 -- the imposition order and geometry, pure: every booklet at 1 ... 17 pages
                                  #   and every n-up against hand tables and a fold, duplex turns, creep, marks, the spec's
                                  #   bounds and JSON (S7 guide A-102)
    tst_tags.cpp                  # Stage 7 T18 -- the tag tree read first-party against its label and generator, bounded;
                                  #   the editing half, the overlay numbering, the three commands through the shipped sink,
                                  #   saved and read back, reversible; the export (S7 guide A-110 ... A-112, A-127)
    tst_flatten.cpp               # Stage 8 T6  -- FlattenContentCommand through the shipped sink: who goes and stays by the
                                  #   label, fields out of the form, refusals by name, undo, replay (S8 guide A-41 ... A-43)
    tst_xmp.cpp                   # Stage 8 T5  -- core/doc/XmpPacket: each meta-* packet against its label, an edit by span
                                  #   and nothing else, a property inserted, the forms, hostile packets (S8 guide A-32, A-34, A-39)
    tst_metadataedit.cpp          # Stage 8 T5  -- both halves read against the labels, EditMetadataCommand through the shipped
                                  #   sink and SaveCoordinator, saved and read back; the modification date (A-32 ... A-36, A-39)
    tst_layers.cpp                # Stage 7 T17 -- the layers read first-party against their label, bounded; the model's
                                  #   editing half and the view's rule; the four commands through the shipped sink, saved and
                                  #   read back, reversible over the corpus; a view no edit (S7 guide A-105 ... A-107)
    tst_commentsummary.cpp        # Stage 8 T17 -- the comments summary (D8-29): the pane's query and every thread, the four
                                  #   layouts planned, connectors on their rectangles, code points counted, the CSV and
                                  #   I-51's inert cells, the document read back first-party and kept (S8 guide A-94 ... A-97)
    tst_comparisonreport.cpp      # Stage 8 T18 -- the comparison's two documents planned (D8-30): every difference a row in
                                  #   order with the pane's words, each kind marked as decided, links to the marks or the files
    tst_impositionops.cpp         # Stage 7 T16 -- impositions through pdf/ops, read back first-party: one revision, one form
                                  #   per page and what they share once, the marks' resources, annotations counted, the
                                  #   corpus swept and kept for qpdf (S7 guide A-104's first-party half, A-47 re-run)
    tst_pagereconnect.cpp         # Stage 7 guide I-23 -- a page cut or copied and pasted back keeps its bookmarks, named
                                  #   destinations and links, through the shipped sink, saved and read back (D7-37)
    tst_splitplan.cpp             # Stage 7 T7  -- the six split rules and the page-range syntax, pure, against hand
                                  #   values and the split-blanks labels (S7 guide A-49's planning half)
    tst_dpipolicy.cpp             # Stage 2 T10 -- guide cases A-28, A-29, A-30
    tst_tilegrid.cpp              # Stage 2 T10 -- guide case A-31
    tst_presentation.cpp          # Stage 2 T10 -- guide cases A-32, A-33, A-34
    tst_rendercache.cpp           # Stage 2 T11 -- guide cases A-40, A-41
    tst_renderscheduler.cpp       # Stage 2 T11 -- guide cases A-36, A-37, A-38, A-39's core/ half;
                                  #   Stage 5 T2 adds the TEXT JOB's cases (D5-3): A-24's headless
                                  #   half and the strict-priority half of A-29
    tst_rasterjob.cpp             # Stage 8 T2  -- core/render/PageRasterJob over a fake engine, and the scheduler answering
                                  #   a consumer by its ticket (S8 guide A-18; I-13's regression)
    tst_contentstream.cpp         # Stage 8 T3  -- pdf/cos/ContentStreamParser against operators.pdf's label, an inline
                                  #   image's end in each encoding, what is damaged, and the fuzz body replayed (A-20, A-23)
    tst_contentwalker.cpp         # Stage 8 T3  -- pdf/ops/ContentWalker against the labels of what each page shows and how
                                  #   large, every place a glyph can hide, what "complete" means, and the bounds on its work
                                  #   (A-21's headless half, A-22); pdf/ops/CodeSpace
    tst_textmodel.cpp             # Stage 5 T2 -- core/text/PageTextModel (D5-2), headless: the
                                  #   unmapped rule, the font table, extractable-or-not
    tst_normalize.cpp             # Stage 5 T4 -- core/text/TextNormalizer (D5-5): guide A-32 ... A-36
    tst_layout.cpp                # Stage 5 T4 -- core/text/LayoutAnalyzer (D5-6) on synthetic
                                  #   geometry: guide A-37, A-39 and A-41, each rule with its control
    tst_selection.cpp             # Stage 5 T5 -- core/text/TextSelection (D5-8, D5-9) on synthetic
                                  #   geometry: the arithmetic halves of guide A-43 ... A-47, A-49, A-21's
                                  #   copy and A-41's selection clause; the INK is tst_selecttool's
    tst_compare.cpp               # Stage 5 T12 -- core/text/DocumentComparer (D5-17) on synthetic pages:
                                  #   Myers minimal and capped, a move and its control, an inserted page,
                                  #   the band over both documents, the run's threads -- the headless
                                  #   halves of A-97, A-98, A-100 ... A-102; the corpus is tst_comparecorpus
    tst_reflowtext.cpp            # Stage 5 T11 -- core/text/ReflowText (D5-16): blocks as paragraphs in
                                  #   reading order, the hyphen rule, unmapped glyphs, the block at the top
                                  #   of a page view -- A-92's and A-93's headless halves
    tst_search.cpp                # Stage 5 T6 -- core/text/SearchEngine's MATCH (D5-5) on synthetic pages:
                                  #   every flag with its control, invalid patterns, line vs block, CJK,
                                  #   unmapped glyphs -- guide A-56 ... A-60, A-21's find half, A-41
    tst_index.cpp                 # Stage 5 T6 -- core/text/DocumentIndex (D5-4) and the asynchronous run
                                  #   over the shipped scheduler with a fake extractor: laziness, the
                                  #   Scope, the budget, sharing, the bound, cancellation, the threads --
                                  #   guide A-61 ... A-67
    tst_stage5settings.cpp        # Stage 5 T6 -- the ten search/* rows (D5-20) and A-68's restart probes
    tst_searchresults.cpp         # Stage 5 T9 -- core/text/SearchResults (D5-13): snippets, the three sorts
                                  #   with relevance defined, the metadata filter, refine, the CSV's bytes
    tst_embeddedfiles.cpp         # Stage 5 T8 -- pdf/ops/EmbeddedFileReader (D5-12): each embedded file's
                                  #   /Desc, which PDFium's attachment API does not read; A-76's headless half
    tst_fontsubstitution.cpp      # Stage 2 T16 -- the headless half of guide case A-66: WHICH
                                  #   face substitutes, asserted with no engine and no Windows
    tst_objectallocator.cpp       # Stage 3 T2  -- guide case A-23
    tst_incrementalwriter.cpp     # Stage 3 T2  -- guide cases A-19 ... A-25, A-27, and A-28's
                                  #   writing half (the probe; OpenSSL's half is registered below)
    tst_pageops.cpp               # Stage 3 T3  -- guide cases A-29's headless half and A-30's PageOps half
    tst_mutationsink.cpp          # Stage 3 T3  -- guide cases A-30 ... A-33 and T3's two controls
    tst_document.cpp              # Stage 3 T4  -- guide cases A-34's headless half and A-35
    tst_permissions.cpp           # Stage 3 T4  -- guide case A-36's planted half (D3-7)
    tst_journal.cpp               # Stage 3 T5  -- guide cases A-38 ... A-41 (D3-10)
    tst_command_serialize.cpp     # Stage 3 T5  -- guide cases A-42 and A-45 (D3-12)
    tst_reversibility.cpp         # Stage 3 T5  -- guide cases A-43 and A-44, the property and its control
    tst_savecoordinator.cpp       # Stage 3 T8  -- guide case A-50, and A-60's coordinator half
    tst_mutationrender.cpp        # Stage 3 T8  -- guide case A-59: a journal rotation reaching the scheduler and cache
    tst_recovery.cpp              # Stage 3 T9  -- guide cases A-62 ... A-67's in-process halves and A-70 (D3-11)
    tst_stage3settings.cpp        # Stage 3 T12 -- guide case A-82's key half: documents/recoveryDir and warnOnRepairedSave (D3-9)

    # Stage 3 T8 -- THE ROUND TRIP, a source directory compiled in rather than a sixth target (D3-18):
    # it links exactly what this target may, and so it runs under portable-asan too.
    ../roundtrip/tst_roundtrip.cpp   # guide cases A-51 ... A-56

    tst_facelibrary.cpp           # Stage 8c T2 -- Stage 8c guide A-06, A-07, A-08 (D8c-3, D8c-3a): faces read and walked
    tst_textshaper.cpp            # Stage 8c T3 -- Stage 8c guide A-09 ... A-12 (D8c-4): order, runs, shapes, lines
    tst_fieldscript.cpp           # Stage 9 T2  -- Stage 9 guide A-08, A-09 (Q1, D9-13): the budgets and the walls
    tst_acroform.cpp              # Stage 9 T7  -- Stage 9 guide A-47 rows 1-17, A-48 (D9-15): the AF library, native
    tst_calc.cpp                  # Stage 9 T8  -- Stage 9 guide A-56 ... A-60, A-62 (D9-17, D9-18): the commit and the cascade
    tst_formfield.cpp             # Stage 9 T3  -- Stage 9 guide A-12, A-14 (D9-2): a field's kind, identity and comparable value
    tst_formmodel.cpp             # Stage 9 T3  -- Stage 9 guide A-12's doubles, A-13's bounds (D9-2): assess, and FormReader
    tst_formpipeline.cpp          # Stage 9 T3  -- Stage 9 guide A-16: fuzz_form_pipeline's body replayed, and its controls
    tst_formfill.cpp              # Stage 9 T5  -- Stage 9 guide A-28's COS half, A-29, A-31's walls, A-34's one step, A-36
    tst_formactions.cpp           # Stage 9 T9  -- Stage 9 guide A-63's reader and planner halves, A-66, A-67, A-68; D9-4's properties
    tst_formentry.cpp             # Stage 9 T6  -- Stage 9 guide A-43's core half, A-46's values (D9-11): auto-complete, input

    # THE PARSER ITSELF, compiled in rather than linked from the executable.
    #
    # app/CommandLine is a pure function from a QStringList to an intent -- no filesystem, no Qt
    # GUI type, no side effect -- which is the whole reason Stage1-AppShell-Plan.md 5.7 puts its
    # test in the HEADLESS suite even though the file lives in app/. Note what this does NOT do:
    # it adds no target_link_libraries entry, so rawpage_assert_headless() below still resolves to
    # rawpage_core + rawpage_cos and guide case A-64 still holds. The day this file needs
    # rawpage_ui or rawpage_platform to compile, configure fails -- and the finding is about the
    # parser, not about the test.
    ../../app/CommandLine.cpp

    # And app/LogFile, compiled in for exactly the same reason and under the same constraint: it
    # names QtCore and nothing else -- no widget, no Win32 -- so the rolling log file is testable
    # without the executable, and the day it needs more than QtCore, configure fails below and the
    # finding is about the log file rather than about the test.
    ../../app/LogFile.cpp

    # And app/SingleInstance, on the same terms and for guide case A-61 (T15). It names core/ and
    # platform/platform.h -- an INTERFACE header that includes no OS header, which is its own
    # layer-lint layer entry -- so the policy half of "does a second launch forward?" is testable
    # against a recording bus with no Win32 object created anywhere. It adds no
    # target_link_libraries entry, so rawpage_assert_headless() below still resolves to
    # rawpage_core + rawpage_cos and guide case A-83 is untouched.
    ../../app/SingleInstance.cpp
)

# D1-9: tst_keybindings PARSES Features.md 8 and asserts the store matches it row for row, so the
# document stays the single source of truth and a doc edit the code has not absorbed breaks the
# build. The path is a compile definition rather than a runtime lookup because a test that silently
# skips when it cannot find its input is a test that passes for the wrong reason.
target_compile_definitions(rawpage_tests PRIVATE
    RAWPAGE_FEATURES_MD="${CMAKE_SOURCE_DIR}/claude-plan/Features.md"
    # The corpus, by absolute source path, for tst_cos_lexer's replay of corpus/malformed/. Same
    # mechanism as the line above and for the same reason: a test that guessed a relative path
    # would pass or fail depending on the working directory CTest happened to use.
    RAWPAGE_CORPUS_DIR="${CMAKE_SOURCE_DIR}/corpus"
    # Guide case A-19 asserts that `CryptFilter` is ABSENT, which is a claim about the source tree
    # rather than about any compiled symbol -- so the directory has to be reachable at runtime, by
    # the same mechanism and for the same reason as the two paths above.
    RAWPAGE_FILTERS_DIR="${CMAKE_SOURCE_DIR}/pdf/cos/filters"
    # Stage 3 T2: where the A4 probe writes its four outputs. In the BUILD tree, never the source
    # tree -- they are measurements, regenerated every run, and a copy beside corpus/ would look like
    # a fixture somebody should commit.
    RAWPAGE_A4_PROBE_DIR="${CMAKE_BINARY_DIR}/a4-probe"
    # Stage 3 T5: the catalog SOURCES, for guide case A-42 -- every command's `name()` key is present
    # in both shipped locales. Read as text, the same way tools/i18n-lint reads them.
    RAWPAGE_I18N_DIR="${CMAKE_SOURCE_DIR}/i18n"
    # Stage 6 T3 (Q8, guide A-31): a copy of every file tst_annotationops saves, for `qpdf --check` --
    # an independent reader of what our writer wrote. The portable-asan CI job runs this suite and then
    # tests/gates/CheckQpdf.cmake over the directory; in the BUILD tree, regenerated every run.
    RAWPAGE_WRITTEN_DIR="${CMAKE_BINARY_DIR}/written"
    # Stage 8 T4 (guide A-25): checked-in baselines a case compares against, read at run time like the corpus.
    RAWPAGE_BASELINES_DIR="${CMAKE_SOURCE_DIR}/tests/baselines"
    # Stage 8c T2 (Q1): the OFL faces the stand-in lends under the table's family names (tests/support/TestFaces.h).
    RAWPAGE_TEST_FONTS_DIR="${CMAKE_SOURCE_DIR}/tests/fonts"
    # Stage 8c T3: UAX #9's conformance file as ICU ships it (tests/unicode/README.md).
    RAWPAGE_UNICODE_DIR="${CMAKE_SOURCE_DIR}/tests/unicode"
    # Stage 9 T7: fuzz_field_script's seeds, replayed by tst_fieldscript (guide A-54).
    RAWPAGE_FUZZ_SEEDS_DIR="${CMAKE_SOURCE_DIR}/tests/fuzz/seeds")

target_include_directories(rawpage_tests PRIVATE "${CMAKE_SOURCE_DIR}")

# Stage 8 T7 (guide A-49): two ORACLES for the encoders, linked by the tests alone -- libtiff's own CCITT decoder reads
# every Group 4 stream ours writes, and libjpeg's tables say what quality a JPEG of ours was written at. Both are in the
# vcpkg `codecs` feature on the Windows and Linux presets; pdf/ links libjpeg itself and nothing links libtiff before T12.
find_package(TIFF REQUIRED)
find_package(JPEG REQUIRED)
# Stage 8 T12 (guide A-70): libpng's decoder reads every PNG the picture export writes.
find_package(PNG REQUIRED)

# Stage 8c T3 (guide A-09, A-12): zlib reads the gzipped conformance file; ICU's WORD iterator is the reference the
# shaper's Thai line breaks are held to -- the test's own link, not core/'s PRIVATE one.
find_package(ZLIB REQUIRED)
find_package(ICU REQUIRED COMPONENTS uc data)

target_link_libraries(rawpage_tests PRIVATE
    ZLIB::ZLIB
    ICU::uc
    ICU::data
    rawpage_core
    rawpage_cos
    rawpage_ops        # Stage 3 T3 (D3-3): portable, no engine -- gates.headless_assert.ops_* prove it
    TIFF::TIFF
    JPEG::JPEG
    PNG::PNG
    Catch2::Catch2WithMain
)

rawpage_common_flags(rawpage_tests)

# --- The boundary assertion ---------------------------------------------------------
# Defined in cmake/RawPageHeadless.cmake, for the reason that file's header gives: the gate fixture
# that proves it fires has to exercise the real one. Forbidden today: rawpage_ui, rawpage_platform
# and -- since Stage 2 T1 -- rawpage_pdfium.
include(RawPageHeadless)

rawpage_assert_headless(rawpage_tests)

# catch_discover_tests registers each TEST_CASE with CTest by name, so `ctest -R tst_journal`
# selects a suite exactly as CLAUDE.md and Tech-Stack-Plan.md 9 document it.
include(Catch)
catch_discover_tests(rawpage_tests
    TEST_PREFIX "unit."
    # The built binaries are dynamically linked against libstdc++ and libgcc, so the
    # toolchain bin directory has to be reachable or every test fails to LAUNCH with
    # 0xC0000135 -- a failure that looks nothing like a test failure.
    DL_PATHS "${RAWPAGE_MINGW_ROOT}/bin"
)
# A case tagged [run-serial] grades a duration and runs alone under ctest -j (cmake/RawPageSerialTests.cmake).
rawpage_serial_tests(rawpage_tests PREFIX "unit." DL_PATHS "${RAWPAGE_MINGW_ROOT}/bin")

# --- A-28: risk A4's probe, judged by OpenSSL (Stage 3 T2, decision D3-1) --------------------
# The writing case is also discovered above and runs on its own; this one runs it FIRST and then
# asks OpenSSL, through tests/gates/CheckSignatures.cmake -- the same resolver, extractor and
# flipped-byte controls as guide case A-15. A missing OpenSSL or Python FAILS it, never skips it.
# Not WIN32-only: portable-asan runs it too, which is the writer under ASan on the probe's inputs.
add_test(NAME unit.a4_probe.openssl
    COMMAND ${CMAKE_COMMAND}
            "-DTEST_BINARY=$<TARGET_FILE:rawpage_tests>"
            "-DPROBE_DIR=${CMAKE_BINARY_DIR}/a4-probe"
            "-DCHECKS_DIR=${CMAKE_SOURCE_DIR}/tests/gates"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/RunA4Probe.cmake")
if(WIN32)
    set_tests_properties(unit.a4_probe.openssl PROPERTIES
        ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${RAWPAGE_MINGW_ROOT}/bin")
endif()
# Alone under ctest -j: this re-runs the probe's own Catch2 case, which ctest also runs as a test of
# its own, and both write the same four files in a4-probe/ -- one could delete or rewrite a file while
# OpenSSL reads the other's (cmake/RawPageSerialTests.cmake).
set_tests_properties(unit.a4_probe.openssl PROPERTIES RUN_SERIAL TRUE)
# The verdict is the EXIT CODE: CheckSignatures.cmake fails unless every control is rejected and
# every signature verifies. No PASS_REGULAR_EXPRESSION, which would make CTest ignore the exit code
# -- tests/gates/RunGateCase.cmake's header records why that is a trap.

# --- A-41: an undeclared settings key does not compile --------------------------------
# D1-10's guarantee is a COMPILE-TIME one, so it cannot be asserted from inside a binary that by
# definition compiled. Each case drives the compiler at the fixture directly and checks the exit
# code AND the diagnostic -- a rejection for an unrelated reason is not the rejection we claim.
#
# Four fixtures, three spellings of the mistake plus a positive control, because I-15's finding was
# that a rule tested against one spelling catches one spelling.
# Stage 5 T6 -- guide case A-68: the ten search/* values survive a RESTART, as two processes (Stage 4's
# I-15 survived every in-process reload). The scratch file is in the BUILD tree.
add_test(NAME unit.search_settings.restart
    COMMAND ${CMAKE_COMMAND}
            "-DTEST_BINARY=$<TARGET_FILE:rawpage_tests>"
            "-DINI=${CMAKE_BINARY_DIR}/settings-restart/settings.ini"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/RunSettingsRestart.cmake")
if(WIN32)
    set_tests_properties(unit.search_settings.restart PROPERTIES
        ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${RAWPAGE_MINGW_ROOT}/bin")
endif()

# Stage 6 T10 -- guide case A-79: the stamp library survives a RESTART, as two processes, with an empty-root
# control. The scratch root is in the BUILD tree, never the tester's %APPDATA%.
add_test(NAME unit.profile_store.restart
    COMMAND ${CMAKE_COMMAND}
            "-DTEST_BINARY=$<TARGET_FILE:rawpage_tests>"
            "-DROOT=${CMAKE_BINARY_DIR}/profile-restart/stamps"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/RunProfileRestart.cmake")
if(WIN32)
    set_tests_properties(unit.profile_store.restart PROPERTIES
        ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${RAWPAGE_MINGW_ROOT}/bin")
endif()

set(COMPILE_RUNNER "${CMAKE_CURRENT_SOURCE_DIR}/RunCompileCase.cmake")
set(COMPILE_FIXTURES "${CMAKE_CURRENT_SOURCE_DIR}/compile")

# Qt's own include directories, from the variable find_package set rather than from a target
# property: a property would arrive as a generator expression that `cmake -P` cannot evaluate.
list(JOIN Qt6Core_INCLUDE_DIRS "|" RAWPAGE_QTCORE_INCLUDES)

function(rawpage_add_compile_case)
    cmake_parse_arguments(ARG "" "NAME;SOURCE;EXPECT_FAIL;EXPECT_MATCH" "" ${ARGN})
    add_test(NAME ${ARG_NAME}
        COMMAND ${CMAKE_COMMAND}
                "-DCXX=${CMAKE_CXX_COMPILER}"
                "-DSOURCE=${COMPILE_FIXTURES}/${ARG_SOURCE}"
                "-DROOT=${CMAKE_SOURCE_DIR}"
                "-DINCLUDES=${RAWPAGE_QTCORE_INCLUDES}"
                "-DEXPECT_FAIL=${ARG_EXPECT_FAIL}"
                "-DEXPECT_MATCH=${ARG_EXPECT_MATCH}"
                -P "${COMPILE_RUNNER}")
endfunction()

rawpage_add_compile_case(NAME unit.settings.compile.undeclared_key
    SOURCE undeclared-key.cpp EXPECT_FAIL 1 EXPECT_MATCH "uiFontScal")

rawpage_add_compile_case(NAME unit.settings.compile.string_key
    SOURCE string-key.cpp EXPECT_FAIL 1 EXPECT_MATCH "get")

rawpage_add_compile_case(NAME unit.settings.compile.wrong_type
    SOURCE wrong-type.cpp EXPECT_FAIL 1 EXPECT_MATCH "set")

# S6 T8 (D6-13, guide A-61): a (tool, property) pair `core/settings/ToolDefaults.def` does not declare is a
# name that does not exist -- the static_assert in `ToolDefaultKey::of` refuses it. The control below names a
# declared one.
rawpage_add_compile_case(NAME unit.settings.compile.undeclared_tool_default
    SOURCE undeclared-tool-default.cpp EXPECT_FAIL 1 EXPECT_MATCH "ToolDefaults.def")

# THE CONTROL. Without it every case above is satisfied by a header nobody can include.
rawpage_add_compile_case(NAME unit.settings.compile.declared_key_control
    SOURCE declared-key.cpp EXPECT_FAIL 0)

# --- I-04: the command-line parser cannot be handed argv ------------------------------------
# Structural, because the runtime failure -- a path silently transcoded through the ANSI code page
# -- produces a perfectly valid QString that no assertion can tell from a correct one. The other
# half of the rule is tools/layer-lint's non-escapable `argv-path-read` token rule.
rawpage_add_compile_case(NAME unit.commandline.compile.argv_overload
    SOURCE argv-overload.cpp EXPECT_FAIL 1 EXPECT_MATCH "parse")

# --- Stage 2 T5: the fuzz entry point still compiles ----------------------------------------
# `fuzz_cos_lexer` is built only by `portable-fuzz` -- clang, Linux, libFuzzer -- so nothing on
# this machine or in the Windows CI job would notice it breaking. This case compiles that exact
# translation unit with `-fsyntax-only`; it cannot link, because there is no libFuzzer here to
# supply main(), and linking is not what is at risk. What IS at risk is a signature in
# pdf/cos/Lexer.h changing under an entry point nobody builds, and waiting for a Linux run to
# find out. Guide case A-27's concern, one layer earlier.
rawpage_add_compile_case(NAME unit.cos.compile.fuzz_entrypoint
    SOURCE fuzz-entrypoint.cpp EXPECT_FAIL 0)

# The same for T6's target, which is the PRIMARY one: `fuzz_cos_parser` covers the layer that
# recurses, that sizes containers from the input and that trusts a producer-written `/Length`.
rawpage_add_compile_case(NAME unit.cos.compile.fuzz_entrypoint_parser
    SOURCE fuzz-entrypoint-parser.cpp EXPECT_FAIL 0)

# And Stage 3 T13's (D3-17): `fuzz_cos_roundtrip` reaches into pdf/ops/ as well, so a signature change
# in the sink or RevisionWriter is one more way for an entry point nobody builds here to break.
rawpage_add_compile_case(NAME unit.cos.compile.fuzz_entrypoint_roundtrip
    SOURCE fuzz-entrypoint-roundtrip.cpp EXPECT_FAIL 0)

rawpage_add_compile_case(NAME unit.commandline.compile.arguments_list_control
    SOURCE arguments-list.cpp EXPECT_FAIL 0)
