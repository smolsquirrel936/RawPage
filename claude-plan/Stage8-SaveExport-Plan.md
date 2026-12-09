# Stage 8 — Save, Export, and Optimize · Execution Plan

> **What this document owns.** The **execution order** of Stage 8 and the **Stage-8-local design
> choices** that no other document decides. It owns no product facts. Every stack, layering,
> key-binding and verification fact is cross-referenced to its owner and never restated as a new
> decision:
>
> | For… | Read |
> |---|---|
> | The Stage 8 objectives, components, key bindings handled, settings keys, exit criteria and deferrals | [`Implementation-Plan.md` § Stage 8](./Implementation-Plan.md#stage-8--save-export-and-optimize) |
> | The layering rule, mutation-through-commands, the licence allowlist, risks **A2** and **R3** | [`Tech-Stack-Plan.md` §3.3, §4.2, §5, §8.2, §10](./Tech-Stack-Plan.md) |
> | What each file is for, and flows **D** (a mutation) and **F** (save and recovery) | [`Architecture-FileMap.md` §3, §5](./Architecture-FileMap.md) |
> | The authoritative key bindings — the Global rows `Ctrl+P`, `Ctrl+D` and `Ctrl+Shift+S` | [`Features.md` §8](./Features.md#8-key-bindings-authoritative-reference); the capabilities in §2.5, §1.5's two PDF outputs, §4.2's summary and printing, §5.9's *impose only at print time* |
> | How Stage 8 is verified | [`Stage8-SaveExport-Testing-Guide.md`](./Stage8-SaveExport-Testing-Guide.md) — written from this plan, **before** the code |
>
> **Status:** ⚪ **Written 2026-12-03, after Stage 7's sign-off (2026-11-30) and before any Stage 8 code, as a draft;
> §0 ANSWERED the same day, all eight — Q1 … Q8 approved as proposed — so this is now the plan. The next action is T1.**
> §0 is kept as the record of what was asked, and a row or a task that rests on an answer names it (**Q*n*** ✅).
> **T1 was done the same day**; what it built and where it deviated is its row in the roadmap's Stage 8 block, and §5.2 below is as built.
> **T2 was done 2026-12-04**, and **D8-20 was amended by what it measured** (its row, §3.6); T3, T12 and T13 (§6) carry what follows from it.
> **T3 was done 2026-12-04** too; D8-6's row says what it added to the decision, and D8-12's what it measured.
> **T4 was done 2026-12-05**, and **D8-5 was amended by what qpdf's check requires** (its row); D8-3's, D8-4's and D8-35's rows say what
> it settled that they left open.
> **T7 was done 2026-12-09**; D8-13's, D8-14's and D8-16's rows say what it built that they left open, and D8-14's two
> changes made by its measurement (4:4:4 JPEG; an Indexed image resampled stays Indexed).
> **T8 was done 2026-12-09**; D8-15's row says what it built that the decision left open -- a cut program ENDS at its last
> glyph kept, every built-in profile subsets and none unembeds, the standard widths held are Helvetica's and the Couriers' --
> and §2's `harfbuzz` row and §10's T8 debts are paid.
> This file is a plan, not a progress log:
> Stage 8's live status, task by task and deviation by deviation, will be the **Stage 8 status block in
> [`Implementation-Plan.md`](./Implementation-Plan.md#stage-8--save-export-and-optimize)**, which is the
> authority.
>
> **Label scoping, because five namespaces collide across stages.** `T1`…`T20` here are **Stage 8**
> tasks and are unrelated to any earlier stage's; this document writes "Stage 8 T4" wherever the
> stage is not already obvious. `D8-n` are this stage's decisions, distinct from `Tech-Stack-Plan.md`'s
> `D1`…`D10` and from `D2-n` … `D7-n`. `A1`…`A7` are **risks** (`Tech-Stack-Plan.md` §3.3) and `R3` is a
> project risk (its §10); `A-nn` are **test cases** (`Stage8-SaveExport-Testing-Guide.md` §5). `O1` is an open
> decision (`Implementation-Plan.md` §8). `Q1`…`Q8` are this plan's §0 questions. An `I-nn` or an earlier `Q` is
> always cited here with its stage.

---

## 0. Decisions this draft needed from you before T1 — eight, all answered 2026-12-03

Each is argued in §3. None can be settled from the documents alone: each moves a capability or a component
between stages, adds a dependency, or fixes something a person will see. A later stage would inherit whatever
this plan wrote down, so it was asked rather than decided here.

| # | The question | This draft proposed | Why it is yours |
|---|---|---|---|
| **Q1** ✅ | **What happens to the open document after a save that RENUMBERS its objects?** Linearization and dense renumbering give every object a new number. Annotation identities (D6-4), recovery journal lines (D7-24) and the undo history all name objects by number, which is why Stage 7's Save As keeps them (D7-25, D7-29). A tab that moved onto a renumbered file would lose its undo history and its identities | **Renumbering outputs are COPIES, and the open document never moves onto one.** *Save As Optimized*, *Save As PDF/A* (or PDF/X), a target version and linearization each write a **new file**, verify it, leave the tab on its own file with its undo history, and offer to open the new one. **`Ctrl+Shift+S` is unchanged from Stage 7**: it rewrites, keeps numbers, and the tab moves. Consequences: **`OptimizeDocument` and `ConvertPdfVersion` stop being commands** — they change no open document — so the roadmap's list loses them, and `documents/linearizeOnSave` governs the copies (**D8-2**). **Approved by the user 2026-12-03** | Changes what the roadmap says Save As does (*"renumbers objects … packs object streams"*), removes two commands it lists, and differs from Acrobat, whose tab moves to the optimized file. The alternative is to move the tab and end its undo history, said before the save |
| **Q2** ✅ | **Four things in this stage must read content streams, and the content-stream parser is Stage 10's.** Subsetting a font needs the glyphs each page shows. Downsampling an image needs the size it is drawn at. The conformance checker needs the colour operators and the fonts actually used. The space audit needs none, but the optimizer does. PDFium cannot answer: it exposes no character codes and no COS object number for an image. And two §2.5 capabilities **rewrite** content: *flatten layers into a single visible layer*, *discard hidden layer content* | **Bring the READING half of `pdf/cos/ContentStreamParser` forward to T3** — operators, operands, inline images, graphics-state tracking — with its fuzz target, as one walker the four consumers share (**D8-6**). **The rewriting half stays Stage 10's**, and **the two layer capabilities move to Stage 10** beside the layer work Stage 7's Q2 already sent there (**D8-7**). **Approved by the user 2026-12-03** | Moves half a component out of Stage 10 and two capabilities into it. The roadmap already says, in § Stage 8's status, that the two layer items cannot be built before Stage 10 and that this plan must settle them |
| **Q3** ✅ | **Subsetting needs a font engine, and embedding needs a licence rule.** Subsetting a TrueType font is a few hundred lines; subsetting CFF is a second, harder program over hostile bytes | **Take HarfBuzz's subsetter (`hb-subset`)**, through a new vcpkg feature `subsetting` (HarfBuzz with no default features, so no FreeType and no ICU), linked **PRIVATE into `rawpage_ops`**. Glyph ids are kept, so no content stream changes. **PDF/A needs fonts embedded that the file does not carry**: the face comes from `IFontResolver` (Stage 2 T16), and **a face whose `OS/2.fsType` forbids embedding is never embedded** — the page is reported instead (**D8-15**). **`DW-3` is not taken**: drawing new scripts also needs shaping and changes Stage 6's and 7's editors; its entry gains the note that a subsetter exists. **Approved by the user 2026-12-03** | A new linked dependency before the stage the stack table gives it (13), and a layer rule widened (`pdf/ops` gains a library `Tech-Stack-Plan.md` §4.2 lists for `core/` alone). The alternative is a first-party TrueType-only subsetter, with CFF fonts left whole |
| **Q4** ✅ | **How far conformance CONVERSION goes.** PDF/A needs object-level repairs, which we can do. PDF/X-1a forbids RGB: converting it rewrites colour operators (Stage 10's parser half) and needs a colour-management library and a licensed CMYK profile, and no free tool validates PDF/X | **(a)** **Validate all five targets** (PDF/A-1b, 2b, 3b, PDF/X-1a, PDF/X-4), every violation with its object and page. **(b)** **Convert to PDF/A-1b, 2b and 3b.** **(c)** **Convert to PDF/X-1a and X-4 only where no colour needs rewriting**; otherwise the report says what stops it. **(d)** **A page whose transparency a target forbids becomes a picture of itself** at a chosen resolution with its text kept invisibly, so it still searches; the report lists those pages. **(e)** **No colour-management library**: export offers sRGB, greyscale and black-and-white, **not CMYK**. **(f)** **No output carries a conformance claim while one violation is left** (**D8-12**, **D8-19**, **D8-22**). **Approved by the user 2026-12-03** | Narrows `Features.md` §2.5's *"Save As a conformance target … PDF/X-1a, PDF/X-4"* and *"choose … colour space"*, and turns some vector pages into pixels |
| **Q5** ✅ | **RawPage prints PIXELS.** PDFium's vector print call takes a Windows device context, which may not cross into `pdf/render/`; `DW-2` (`Deferred-Work.md`) is that constraint already, for the snapshot. And *copy a page as a vector image* (`Features.md` §2.5) is the same missing producer | **Print through `QPrinter` as bands of pixels at the printer's own resolution** (up to 600 dpi), with print-only content, comments, scaling, duplex, trays and print-time imposition (**D8-24**). **`DW-2` is widened** to vector printing and *copy a page as a vector image*, still unassigned. **Approved by the user 2026-12-03** | Accepts larger spool files and device fonts unused, and leaves one §2.5 capability out of the stage. The alternative is to take `DW-2` here: a sanctioned place for an `HDC` call and its measurement |
| **Q6** ✅ | **The stage is large and two stages wait on it** (`Implementation-Plan.md` §3: 9 and 10 depend on 8). What they need is the parser, flattening, optimizing and printing — not the Office formats or the two reports | **One plan, one guide, twenty tasks, and a SIGN-OFF CHECKPOINT after T13**: T1 … T13 (writer, metadata, flatten, optimize, conformance, image export, printing) signed off as **Stage 8a**, after which **Stages 9 and 10 may start**; T14 … T20 (text, HTML, RTF and Office export, the two reports, dragging out, the re-measurement) as **Stage 8b**, which may run beside them; **Stage 12 depends on 8b** for the Office bridge. **Approved by the user 2026-12-03** | Changes the dependency graph, as Stage 7's Q3 did |
| **Q7** ✅ | **O1 and R3: which engine writes Office files.** The candidates are first-party writers, the installed Office driven by COM, and a commercial component | **Measure TWO, choose per format, by a rule fixed before the measurement** (the guide's §3.2). **First-party writers for all four** (Word, Excel, PowerPoint, RTF); **Word's own PDF conversion through `IOfficeBridge`** as the second candidate for Word and RTF — Excel and PowerPoint do not open PDFs, so they have no bridge candidate. **No commercial component is evaluated in this stage**: it would bring a per-seat royalty, which is why one was rejected as the engine. `Tech-Stack-Plan.md` keeps it as *"a documented fallback for a specific subsystem"*, R3 by name, and **it stays that fallback** for a format where neither candidate meets the guide's *Text* bar (**D8-27**). **Approved by the user 2026-12-03** | O1 lists three options and this measures two. R3 is *"a product-defining quality bar"* |
| **Q8** ✅ | **Does a save change the document's modification date?** Stage 3's D3-5 left `/ModDate` alone on purpose and named *"Stage 4 or Stage 8, when a metadata model can decide"*. Stage 8 builds that model | **Yes: every save that writes something writes `/Info /ModDate`, and `xmp:ModifyDate` when the file has an XMP packet**, in the same update. A save with nothing to write still writes nothing. Every earlier case that counts what an update holds is amended and listed (**D8-9**). **Approved by the user 2026-12-03** | Changes the bytes of every save from here on, and what *Document Properties* shows afterwards. The alternative is to write the date only when a person edits the metadata |

**All eight answered on 2026-12-03, approved as proposed**; their edits are made, and §10 records where.

**Not asked, because the documents already decide it:** *export form data as FDF, XFDF, XML or CSV* is listed in
§2.5 and again in §6.5, and **Stage 9 builds it** (`tst_formdata`, `Implementation-Plan.md` § Stage 9), so it is
not built twice; *apply an optimization profile in batch* is Stage 14's, like every batch; EPUB and PDF/X profiles
beyond X-1a and X-4 are this stage's own roadmap deferrals; an encrypted document is not edited or rewritten until
Stage 10 (D2-6, D3-7); Save As's rewrite, Save a Copy and the bookmark and tag-tree exports are built (Stage 7
D7-25); copying text with its formatting, a table as cells, and a snapshot as a bitmap are built (Stage 5).

---

## 1. What Stage 8 is actually for

Stages 3 to 7 changed documents. **Stage 8 gets them OUT**: smaller, to a standard, on paper, or into another
program. It completes milestone **M2** (`Implementation-Plan.md` §6), and it is the first stage whose output is
judged by **programs that are not PDF readers**.

Six things get permanently harder if this stage gets them wrong.

1. **"Smaller" must not mean "missing something".** An optimizer that drops a glyph, a mask or an object it thought
   unused produces a file that looks fine on the page a person checked. → **D8-3**'s one pipeline, its passes graded
   by the raster of **every** page (guide §3.3, §3.4).
2. **A renumbered file is not the same file to the session that wrote it.** → **D8-2**, Q1.
3. **A conformance claim is a promise to an archive.** A file that says it is PDF/A-2b and is not is worse than one
   that says nothing. → **D8-18**, **D8-19**, judged by **veraPDF**, never by our own checker.
4. **An export of 900 pages shares one engine thread with the person still reading.** A page at 600 dpi is 35
   million pixels; one such job holds the engine for as long as every tile on the screen. → **D8-20**, measured at
   **T2** before any export or print path is built.
5. **Office fidelity is judged in Office.** A `.docx` our own reader reads back proves nothing. → **D8-27**, scored
   from the package by independent code and opened in the real Word, Excel and PowerPoint.
6. **Six stages of "a save writes exactly what changed" meet a stage that rewrites everything.** → the ordinary
   Save and Save As keep their Stage 3 and Stage 7 contracts, byte for byte, except for D8-9's date.

**What Stage 7 should change about how this stage is built.** Its lessons that apply here with more force
(`Stage7-Assembly-Testing-Guide.md` §8):

- **An oracle that is our own code agrees with itself.** Every family of output here has an oracle that is not
  RawPage: `qpdf`, veraPDF, Python's own `zipfile` and XML parser, Word, Acrobat, Firefox (**D8-34**).
- **A fuzz target that no workflow runs finds nothing** (Stage 7 guide I-09): `gates.fuzz_workflows.repository`
  now refuses that, and both new targets go into both workflows in the task that adds them.
- **A walk stopped by a missing rig stays open for weeks** (Stage 7's M-04). P-3 below is asked now, not at T13.
- **Walk early**: each manual case is scheduled at the task that makes it walkable (guide §6).
- **A decision made during a walk gets a `D8-n` row the day it is made.**
- **Both presets, the UI binary whole**, and no planted control beside another preset's build.

---

## 2. Inherited ledger — what Stage 7 hands over

Each figure was **re-measured on 2026-12-03** on `37f67bc` unless it says otherwise.

| Fact | State at the end of Stage 7 | Consequence for Stage 8 |
|---|---|---|
| The suite | **2285/2285** on `x64-release` and `x64-debug`, six named skips (the named runs of 2026-11-30, `CLAUDE.md`); CI run **46329096050** on `13b44a4`, all five jobs green, read from its logs. The tree since is documents only | Stage 8 adds to a green suite |
| `mutation-lint` | *"clean -- 43 command(s) … 43 table row(s); 286 test file(s) scanned"* | **D8-1**: 45 at T20 |
| `layer-lint` | *"clean -- 851 files, 9587 includes"*; 15 escapes (`--explain`, 2026-11-30's run) | **No new waiver planned**: every file Stage 8 writes is written by `pdf/`, by the Windows spooler or by Word itself |
| `i18n-lint` | *"clean -- 537 files, 2 catalog(s), 0 waiver(s)"* | Five families (§4). **The roadmap's `export.*` family is spelled like the `export.word` … `export.xml` action ids**, so the family is `exports` (Stage 5 guide I-08's rule) |
| `ActionRegistry` | **401 declared, 237 registered, 164 unregistered** (`--list-actions`). Declared and registered by nothing: `file.print` (`Ctrl+P`), `file.revert`, `save.optimize`, `save.reduceSize`, `save.conformance`, `save.flatten`, `export.word`, `.excel`, `.powerPoint`, `.html`, `.text`, `.image`, `.epub`, `.xml`, `comment.summarize`, `compare.showReport`, `form.flatten`, `layer.flatten`, `convert.batch`, `convert.profiles` | Stage 8 registers **fourteen**: `file.print`, `file.revert`, the four `save.*`, the six `export.*` that are not EPUB or XML, `comment.summarize` and `compare.showReport`; mints what a surface needs (§4). `form.flatten` is Stage 9's, `layer.flatten` Stage 10's, `convert.*` Stage 14's |
| `Ctrl+D`, `Ctrl+Shift+S` | Registered (Stage 4 T12, Stage 3 T10) | **`Ctrl+P` is the one chord this stage adds**; `Ctrl+D`'s dialog becomes editable at T5 |
| `pdf/cos/FullWriter` | One classic revision of what the trailer reaches, every number kept; no object streams, no version change (Stage 7 T6, its header) | **T4** adds packing, versions and renumbering as **options**; the default path's bytes do not change (guide A-25) |
| `pdf/ops/DocumentAssembler::Source` | The open document with its unsaved update, composed in memory as one file and walked once (Stage 7 T7) | The copies' source (**D8-3**) |
| `core/doc/Metadata` | Reads `/Info` only; XMP deliberately not read (D4-4); nothing writes either | **T5** |
| Filters | Nine decoders; **encoders for Flate, LZW, ASCII85, ASCIIHex and RunLength only** (`Filter.h`); `/JBIG2Decode` decodes nothing and CCITT `K > 0` has no fixture — **Stage 2 guide I-06, open by decision, and its own entry says it becomes S2 at Stage 8** | **D8-14**, **D8-23**: both are answered at T7 |
| `vcpkg` `codecs` | zlib, libjpeg-turbo, OpenJPEG, **libtiff and libpng** installed on both the Windows and the Linux presets; `pdf/CMakeLists.txt` links the first three | T12 links the last two, PRIVATE. `license-audit` already reads both |
| `harfbuzz` | Declared in the `shaping` feature, which is off; `tools/license-audit/spdx-map.json` maps it to `MIT`, while the port's manifest reads *"MIT-Modern-Variant AND MIT"* | **Q3**; T8 re-reads the port's licence and corrects the map or the allowlist **with its reason**, before anything links it. **Done at T8 (2026-12-09)**: the installed copyright file holds HarfBuzz's "Old MIT" text -- SPDX's `MIT-Modern-Variant` -- and Microsoft's MIT for the shaping data; the map says `MIT-Modern-Variant AND MIT` and the allowlist gained that whole expression (`Tech-Stack-Plan.md` §8.2). **Re-reading it found the gate judging only the default feature** (`Stage8-SaveExport-Testing-Guide.md` I-21), fixed in T8 |
| `lcms` | Not declared. Its vcpkg port's `fastfloat` and `threaded` features are **GPL-3.0-or-later** | Recorded here so nobody adds them later; Q4(e) takes no colour library at all |
| `QtPrintSupport` | In the installed prefix; not linked — five Qt modules (`qt-modules.txt`: Core, Gui, Multimedia, Svg, Widgets) | T13 links the sixth |
| `platform::IPrinting` | Declared: `printers()` and `submit(filePath, options)`. Implemented by nothing; the census is **6 of 18** | **D8-24**: `submit` is the wrong shape for what we print, and goes |
| `platform::IOfficeBridge` | Declared: `isAvailable`, `convertToPdf`, `convertFromPdf`. Implemented by nothing | T15 (`convertFromPdf` for Word); `convertToPdf` stays Stage 12's |
| `core/doc/Permissions` | `Operation` is six EDITING operations; **the print and copy permission bits are modelled nowhere** | **D8-25** |
| `core/render/RenderScheduler` | Four lanes, `Visible` to `Background`; `CachePolicy::Bypass` (Stage 5); `RenderFlags::Printing`, `Grayscale` and `NoSmoothText` declared and reached by cases only | **D8-20** uses all of them |
| `core/settings` | **92** rows (70 `RAWPAGE_SETTING`, 22 `_RANGED`); none of this stage's twelve keys is declared | **D8-33** |
| `corpus/` | **130 PDFs**; `golden-update --check-manifest`: *"124 with baselines and 6 excluded with a reason"*. Fixtures that touch this stage: the `image-*` set, `transparency-groups`, `objstm-xrefstream`, `hybrid-xrefstm`, `font-not-embedded`, `latin-embedded`, `cjk-embedded`, `cjk-readable`, the `annots-*` set, `forms-acroform`, `columns-two`, `columns-three`, `table-ruled`, `compare/`, `signed/`, `encrypted/`. **None carries an XMP packet to edit, an output intent, a JBIG2 image or a font with unused glyphs worth subsetting** | **T1** (§5.2) |
| Fuzz targets | **Six** | **D8-32**: eight |
| The rig | **Word, Excel and PowerPoint 16.0.20625**; **Acrobat 26.3.22110**, without the Pro tools (Stage 7's M-11 found no Tags panel), so **no Preflight**; **Firefox 161.0**; Python 3.13.9; **no Java, no `qpdf` and no veraPDF on this machine**; **no physical printer** — `Get-Printer` lists OneNote, Microsoft XPS Document Writer, Microsoft Print to PDF and Fax | §7: P-3 is open |
| Open issues carried | Stage 7's **M-04** (a duplex printer), **I-19** and **I-39** (both S3); Stage 4's **I-07** (`DW-1`); Stage 2's **I-06** and **I-11**; `DW-2`, `DW-3`, `DW-4`, `DW-5` | **Stage 2's I-06 is this stage's** (T7). None other is, except where Q3 and Q5 widen an entry. Stage 8 starts with no open S1 or S2 |

---

## 3. Stage-8-local decisions

Choices this plan makes because nothing upstream decides them. **Rows marked ✅ rest on a §0
answer** (2026-12-03) and read as it was approved.

### 3.1 Commands, copies and the writer

| # | Decision | Why | Revisit |
|---|---|---|---|
| **D8-1** | **Stage 8 adds exactly TWO commands: `EditMetadataCommand` and `FlattenContentCommand`.** Each ships with its `Commands.def` row, a `[serialize:Class]` case, a `[revert:Class]` case and a `tst_reversibility` sweep. **Nothing else here changes the open document**: every export, optimized copy, conformance copy, report and print reads it. `file.revert` is not a command either — it discards the session's changes rather than adding one (D8-10). | D3-1's journal is the only path for a change (`Stage3-Mutation-Plan.md` §3). An output that is a command would be an undo step that undoes nothing. | — |
| **D8-2** ✅ *(Q1, approved by the user 2026-12-03)* | **An output that renumbers is a COPY; the tab stays where it is.** *Save As Optimized*, *Save As* a conformance target, a target version and linearization write a new file through D8-3, verify it, and leave the tab on its own path, dirty state, undo history and journal. A bar offers *Open the new file*. **Writing a copy over the open document's own file is refused by key**, as is writing over any file another tab holds. `Ctrl+S` and `Ctrl+Shift+S` keep Stage 3's and Stage 7's contracts. | Every identity the session holds is an object number (D6-4, D7-24, D7-29). Remapping them would be a second numbering held beside the first for the rest of the session, for a saving a copy gives without it. | If you want the tab to move: the undo history must then end, said before the save |
| **D8-3** | **Every copy is made by ONE pipeline, `pdf/ops/DocumentRewriter` (⚠️).** Source: the open document as a save would write it, in memory (`DocumentAssembler::Source`'s composition). Then an ordered list of **passes** over its objects — discard, images, fonts, transparency pages, conformance repairs, page-tree balancing — then `FullWriter` or `Linearizer`, then **verify from the written temporary file**, then the same durable replace a save uses (D3-4). A pass states what it changed as entries of one `RewriteReport`. **It runs on a worker** with progress and cancel (`MergeRunner`'s shape, Stage 7 T10); cancelled or refused, no file is left. **Verify**: opens with no repair; the planned version, packing and linearization; the page count; every reachable object present; and the report's claims hold in the bytes.<br>**As built at T4 (2026-12-05).** **(a)** The passes run in ONE `ObjectDelta` composed onto the source as a complete section, so the writer reads one plain file; T4's one pass is D8-35's (signature values). **(b)** The verify, beside the decision's list, holds every object the writer was given to its copy value for value under the renumbering, each page's inherited attributes as before (`Linearizer` moves them), and a page tree that does not walk to fail the same way in the copy. **(c)** A catalog that is no dictionary is refused by `error.pdf.writeNoRoot` before anything is written. **(d)** The replace is `core/doc/CopyRunner`'s (`pdf/ops/` names no platform), as a save's is `SaveCoordinator`'s; it refuses the document's own file and another tab's by key (D8-2). **(e)** Cancel is asked between the four steps (passes, writer, file, verify) and before the replace. | Optimizing, converting and linearizing compose: a person asks for a linearized PDF/A with smaller images. Four writers that each do half would each need the same verify. | — |
| **D8-4** ✅ *(Q1, approved by the user 2026-12-03)* | **`FullWriter` gains OPTIONS, and its default output does not change by a byte.** `WriteOptions`: object streams (with a cross-reference stream), dense renumbering in page order, and a header version. **Never packed**: streams, the encryption dictionary, an object whose generation is not 0, a signature dictionary, and — in a linearized file — what Annex F keeps out of them. **A target version below what the document uses is REPORTED, not silently claimed**: 1.4 means no object or cross-reference streams, and JPEG 2000, optional content or a 1.7 annotation is listed with its object; the header is lowered only when nothing is left to list.<br>**As built at T4.** `WriteOptions{}` calls Stage 7's rewrite and nothing else -- **guide A-25 holds its bytes to `37f67bc`'s**, 304 rows, the ones that differ being guide I-17's alone. The option code and `Linearizer` share `pdf/cos/WritePlan` (not in §4 before the code). What "uses" means is a TABLE (`WritePlan.h`): JPEG 2000 and `Crypt` (1.5), JBIG2 (1.4), optional content (1.5), transparency (1.4), the annotation types of 1.5, 1.6 and 1.7, an XMP stream (1.4), a collection and a Unicode file name (1.7), and a 2.0 document, whose features the table does not know. A target written drops a catalog `/Version`, which would override the header. Object streams hold at most 100 objects; a renumbered dangling reference is written `null`, which every reader made of it. | Stage 7's rewrite is shipped and its cases compare bytes; an option whose default moved them would reopen a signed-off stage. | — |
| **D8-5** *(as built at T4, 2026-12-05; one point amended by what the judge requires)* | **`pdf/cos/Linearizer` writes ISO 32000-1 Annex F and is judged by `qpdf --check-linearization`** in CI, over every file it writes. Two passes over a planned object order (the first page's section, the remaining pages in order, shared objects, the rest), real page-offset and shared-object hint tables, ~~the outline hint only when `/PageMode` opens the outline~~. `documents/linearizeOnSave` applies to the copies (D8-2).<br>**(a) Amended: the outline hint table is written whenever the catalog has `/Outlines`.** qpdf's check computes one for every document with outlines, in the first page's part or the last, and warns *incorrect object count in outline hints table* where the file has none -- measured with qpdf 11.9.1, which writes one for `corpus/assembly/merge-a.pdf`, whose `/PageMode` says nothing.<br>**(b) Added: the parts and the numbering are qpdf's** (`QPDF::calculateLinearizationData`): its check rebuilds them from the written file and counts a page's objects as CONSECUTIVE NUMBERS from its page object, so a layout that is Annex F's in another order fails it. **(c) Added: inherited `/MediaBox`, `/CropBox`, `/Resources` and `/Rotate` are written on the pages and taken off the nodes**, read through each page's `/Parent` chain as PDFium reads them: the check refuses a tree node that still holds one. Pages and nodes are typed, and what only a node's attribute reached is not written. **(d) Added: refused** -- no page, a page tree that does not walk, a direct `/Outlines`, a page used as a catalog key. **(e)** Packed together with linearization, objects go into streams by part, never the catalog or a page, and the first-page section's cross-reference stream is uncompressed so its length is known before the offsets.<br>**`documents/linearizeOnSave` is not declared at T4**: nothing reads it until a copy surface does (T9, D8-33's rule). | A hint table our own reader ignores could be all zeros and every test of ours would pass. | — |

### 3.2 Reading content

| # | Decision | Why | Revisit |
|---|---|---|---|
| **D8-6** ✅ *(Q2, approved by the user 2026-12-03)* | **`pdf/cos/ContentStreamParser`'s READING half is built at T3, and one walker, `pdf/ops/ContentWalker` (⚠️), serves every consumer.** The parser turns a page's concatenated `/Contents` into operators with operands, inline images included, and never throws. The walker tracks the graphics state (`q`/`Q`, `cm`, text matrices, `Tf`, `Tr`, colour spaces, `gs`), follows form XObjects, tiling patterns, Type 3 glyph procedures, soft-mask groups and annotation appearances — each with a depth bound and a visited set — and reports: **fonts and the character codes shown with each**, **images with the matrix each is drawn under**, **colour spaces used for painting**, **transparency used**. Malformed content is reported and the walk goes on, as PDFium does.<br>**As built at T3 (2026-12-04), what the decision left open.** **(a) A page says whether it was read WHOLE** (`PageUse::complete`): a stream that does not decode, or one past the depth or the work allowed, makes it false, and **then nothing may be taken for unused** (T7, T8). **(b) Work is bounded**: a form is walked again each time it is drawn, for what it inherits, up to a limit; then only where that could say something new; then not at all, and the page is not whole. **(c) A composite font's strings divide into codes by its CMap**, so `pdf/ops/CodeSpace` reads embedded ones and knows the predefined ones by name (ISO 32000-1 Table 118); a font whose CMap says nothing has `codesKnown` false. **(d) An inline image's end is computed**, from its size or its encoding, and looked for only where neither says. **(e) The largest extents of a page's tiling-pattern cells are in the answer** (`PageUse::cellWidth`, `cellHeight`; D8-20(b)). **(f) What it reads is a FILE**, not a session's unsaved edits, **and not an encrypted one**, whose streams `pdf/cos/` cannot read before Stage 10. | Four consumers asking four walkers the same question would disagree about the corner cases (a glyph shown only in a pattern in an appearance). The walker's reading is held against PDFium's extraction (guide A-21). | Stage 10 adds the rewriting half |
| **D8-7** ✅ *(Q2, approved by the user 2026-12-03)* | **Flattening layers and discarding hidden-layer content are Stage 10's.** Both must delete marked content from inside streams somebody else wrote. The optimizer's *hidden layer content* box is absent, not disabled. | § Stage 8's status records it: *"as listed here they cannot be built before Stage 10"*. | Stage 10 |

### 3.3 Metadata, revert, flatten

| # | Decision | Why | Revisit |
|---|---|---|---|
| **D8-8** | **`Metadata` becomes one editable model over `/Info` and XMP, and it never hides a disagreement.** Reading: the eight `/Info` fields as today, and from the catalog's `/Metadata` packet their XMP counterparts. Where both exist and differ, *Document Properties* shows **both and says which reader shows which**. Editing writes **both**, so they agree afterwards. **An XMP packet is edited in place by SPAN**: only the bytes of the property elements that changed are replaced, so every schema we do not understand survives byte for byte; a malformed packet is shown as malformed and is **not** rewritten by an edit (the `/Info` half is, and the bar says so). Custom `/Info` keys are listed, edited and preserved, and **the packet can be edited as text** (`Features.md` §3.2, *edit XMP metadata directly*), accepted only when it parses. **These are §3.2's two metadata lines**, which `Implementation-Plan.md` §7 gave to Stage 3 and D3-8 and D4-4 passed on. `QXmlStreamReader` with entity declarations refused (D6-20's rule). A whole-packet `/Metadata` that is encrypted or filtered is decoded and written as a plain stream, as PDF/A requires.<br>**As built at T5.** `core/doc/XmpPacket` finds each property's characters by walking `QXmlStreamReader`'s tokens -- a tag's start found from its END, because after text the reader's offset is one character into the next tag (measured by the suite's first run) -- and reads the nine properties `core::Metadata` maps; a property in a form it does not edit in place is replaced whole only when it is the one changed. A packet over 8 MB is not parsed. The Info half is read and written by **`pdf/ops/MetadataOps`** (not in §4's manifest), and **read first-party wherever there is a sink** -- the engine's reading, read-only and saying why, where there is none; over the corpus the two agree on every field (guide A-32). An edit writes a field into the packet only where it parses; a document with none gets none, and **a packet typed as text is refused for a document that has none** -- creating one is not this decision's. The dialog's field for a disagreeing value **starts empty** (typing sets both). `EditMetadataCommand` also takes the creator, which the dialog does not offer; the producer and the dates it refuses. | D4-4 and D3-5 both left the policy to *"the writer that has to keep both consistent"*. Regenerating XMP from our model would drop a photographer's IPTC block the first time somebody fixed a title. | Stage 10 (`sanitize` removes both) |
| **D8-9** ✅ *(Q8, approved by the user 2026-12-03)* | **A save that writes something writes the modification date.** `/Info /ModDate`, and `xmp:ModifyDate` and `xmp:MetadataDate` when there is a packet, in the **same** update as the change. A document with no `/Info` gets one holding `/ModDate`; a document with no XMP packet gets none. The clock is injected at the coordinator, so a suite's output is reproducible. **Not marked changed by it**: a document whose only difference would be the date is clean, and its `Ctrl+S` writes nothing. `/CreationDate` and `/Producer` are never touched by a save; a **copy** (D8-3) sets `/Producer`.<br>**As built at T5.** `SaveCoordinator::setClock`; the backend writes the date as the update's LAST step (`MutationSinkImpl::delta`, `MetadataOps::compose`), so whether anything else is written is known; the screen's composes carry no date. A new Info dictionary is named in the trailer through `ObjectDelta::setInfo`. **A clock that answers an invalid time writes none** -- the seam two amended cases use (guide A-36 lists them). After a save the model's metadata is read again from the file, so *Document Properties* shows the date written; the two dates are not in `modelHash`. | Every other reader does it, PDF/A requires the two dates to agree, and a *modified* date that never moves after an edit is a false statement in *Document Properties*. | — |
| **D8-10** | **Revert reloads the newest revision on disk into the same tab**, after asking, with the view's page and zoom kept where they still exist. The journal, its recovery files and the undo history end; a file that changed on disk or vanished is said so **before** the question. An untitled document has nothing to revert to: disabled (convention 16).<br>**As built at T5** (`ui/shell/MainWindowMetadata.cpp`): the file opened again through the backend and a new `DocumentWindow` put in the old one's place -- a refusal leaves the tab as it was. A file gone is said and NOTHING is asked; a file changed is said in the question's own text. **No ribbon control**: like Save a Copy, `file.revert` is reached from the tool finder. | `file.revert` is declared since Stage 1 and §2.5 lists it. Undoing to the last save already exists as undo; this is the version that also works after the undo history's base moved. | — |
| **D8-11** | **`FlattenContentCommand` bakes annotations and fields into page content by placing their OWN appearance, exactly as the engine does.** Each flattened annotation's normal appearance becomes a form XObject drawn by a marked stream of its own appended to `/Contents` (Stage 7 D7-7's shape, so undo removes exactly it), under ISO 32000-1 12.5.5's matrix (`/BBox` through `/Matrix` onto `/Rect`). The annotation, its pop-up and its replies leave the page; **the report says how many replies' text is thereby no longer in the document**. **What shows is what is baked**: *as on screen* or *as printed*, the flags and the annotation's layer read accordingly (the layer by `LayerOps::shows`, the rule the screen is drawn by since guide I-01); a hidden one is neither drawn nor removed unless the person ticks *also remove hidden*. **Links stay links.** **A field is flattened from the appearance it has**: one with none, or a form whose `/NeedAppearances` is true, is refused by name until Stage 9 can build appearances, and a **signature field is never flattened** here. One command over any page set is one undo step.<br>**As built at T6, and AMENDED by its measurement (guide §3.5's rule).** The plan's *0 pixels* holds for every annotated and form fixture but four, each NAMED in guide A-40 with its figure: **PDFium draws a widget's text with options of its own** -- smoothed, with colour fringes, whatever the page's render flags say -- so the same appearance drawn as page content differs in its glyphs (`flatten-fields.pdf` 1,531 and 4,317 pixels at 72 and 144 dpi, `forms-acroform.pdf` 1,883 and 5,271, `annots-on-pages.pdf` up to 188 and 527), every differing pixel inside a widget's rectangle; **a FreeText's smoothed text** differs by two levels at most (`annots-every-type.pdf` 574 and 1,750, 0 with text smoothing off); and one appearance of `annots-no-ap.pdf` rounds 7 pixels a level apart at 144 dpi. No other pixel differs. A `NoRotate` annotation is baked turned back by its page's turn at the flatten, upright as the reader drew it, and fixed from then on. **A field with no appearance is LEFT and named in the report**, not a refusal of the whole -- the label's `flatten: refuse` beside fields that bake; the whole is refused only when `/NeedAppearances` is true. A comment shown with no appearance of its own is left. Which annotations the view's layers hide is the CALLER's (`FlattenOptions::hiddenByLayer`, `annotationsOffScreen`), carried in the command, for both readings. The planner is `core/doc/Flatten` (not in §4's manifest); the bake is a decoration of a fourth kind, `Flatten`, through Stage 7's `addPageDecorations`; the fields leave `/AcroForm` against a ledger the sink keeps of the tree before any flatten, so an undo after a save puts them back. A field's `/AA` and its calculation script are not read: a field in `/CO` leaves it with its widget. | Placing the existing appearance means the result is the same picture by construction (guide §3.5: 0 pixels). Redrawing from our own model would redraw Acrobat's annotations in our style. | Stage 9 (`FlattenForm`), Stage 11 (signatures) |
| **D8-12** ✅ *(Q4(d), approved by the user 2026-12-03)* | **Transparency is flattened by the PAGE, in copies only.** A page that uses transparency — the walker's answer and `FPDFPage_HasTransparency` agreeing, or the page is treated as using it *(read at T3: **PDFium says yes only of a blend mode past Multiply**, one page of the corpus where the walker finds 58, so a no from it says nothing and the walker's answer decides; guide A-22)* — becomes an image of itself at the chosen resolution (default 300 dpi), rendered through D8-20 **as printed without annotations**, with its text drawn over it in invisible mode (`3 Tr`) from `PageTextModel`, so search, selection and copy still find it. Its links, comments and fields stay. Pages without transparency are untouched. The report lists every page it did this to. | Flattening region by region needs the compositing of everything beneath each transparent object, which is a renderer. A page either keeps its vectors or it does not, and the person is told which. It is not a command because its payload is megabytes of pixels per page that undo would have to keep. | If a region-level flattener is ever wanted, it is its own decision |

### 3.4 Optimizing

| # | Decision | Why | Revisit |
|---|---|---|---|
| **D8-13** | **The space audit attributes EVERY byte to exactly one category, and the sum equals the file's size.** Images · fonts · page content · annotations and appearances · form fields · structure tree · bookmarks, destinations and labels · metadata · attachments · colour profiles · embedded thumbnails · scripts · other reachable objects · **cross-reference and file structure** · **superseded and unreachable**. An object in an object stream is charged its share of the stream's compressed length. An object two categories reach goes to the first in that order. It reads the file **as it would be copied** and, separately, the file on disk.<br>**As built at T7 (2026-12-09), `pdf/ops/SpaceAudit` and `core/doc/SpaceAudit.h`.** **(a) SIXTEEN categories**: *superseded* and *unreachable* are two, as `dead-weight.pdf`'s label writes them -- an earlier revision's object and an object no trailer reaches are different news. **(b) An object's bytes are found in the FILE**, not only its table: every `N G obj` at a line's start that parses and every offset the table names, claimed in file order to the line end after `endobj` -- so no byte is counted twice, and the sum is the size by construction; what is tested is each object's PLACE (guide A-46). **(c) Which category is decided by how an object is reached**: the catalog, the page tree and the Info dictionary are fixed, and every annotation a page lists; a reference to one of those from anywhere else gives it nothing (a pointer, not ownership); every other object takes what reaches it, unless the reference says what it is -- an image, a font, an `/ICCBased` array, a JavaScript action, a page's `/Contents` (the full table is the file's header). What only a pointer reaches takes the category of what pointed. **(d) A linearization dictionary, its hint stream and a cross-reference stream are the file's structure.** **(e) "As it would be copied" is the source's plain copy** (`RewriteSource::audit`, `asCopied`), beside the source as a save would write it (`asSaved`). | The roadmap: *"attributes every byte to a category, which is what makes size reduction predictable rather than a lottery"*. A sum that must match is a check the audit cannot pass by accident. | — |
| **D8-14** | **Images are recompressed by what they are, at the size they are DRAWN.** Three classes — colour, greyscale, monochrome — each with a target resolution, a threshold above which it applies, and a codec: JPEG at a quality, Flate with a predictor, or CCITT Group 4 (a first-party encoder, held to an exact round trip with Stage 2's decoder). The effective resolution is judged at the **largest size** the image is drawn at anywhere in the document (D8-6). Soft masks and colour-key masks follow their image; a stencil stays a stencil. **An image is written only if it got smaller**, and **left as it was, and listed, when its colour space is not device, calibrated, ICC or indexed over those** (Separation, DeviceN, Lab), when it carries `/Alternates` being kept, or when it does not decode. **JBIG2 is decoded by the engine** — PDFium's decoder, through its C API on the render thread — and re-encoded as Group 4 only if that is smaller, which is rare; **so Stage 2's I-06 is closed by using the engine, not by writing a decoder**, and a CCITT `K > 0` fixture arrives at T1.<br>**As built at T7 (2026-12-09), `pdf/ops/OptimizeOps`.** **(a) The three built-in profiles' numbers** (`core::OptimizeOptions`; T9 makes them a `ProfileStore` kind): *Lossless* resamples nothing and uses no lossy codec, a JPEG or JPEG 2000 image left as it is; *Standard* colour and grey to 150 ppi above 225, JPEG at 80; *Smallest* 96 above 144, JPEG at 60; one-bit images to 300 above 450 and to 200 above 300. Each also cleans up (D8-16) and discards nothing. **(b) Candidates, the smallest kept**: for grey and colour, Flate with the PNG predictor beside JPEG, so a flat drawing stays lossless; an **Indexed** image resampled stays Indexed, its indices by the nearest sample (a mean of indices means nothing) -- found when the expanded one was larger than the palette image. **(c) JPEG is written 4:4:4**: libjpeg's default 4:2:0 put 5 % of a page's pixels more than 32 levels off on `ordinary/image-dct-rgb.pdf`, a checker drawn at 16 ppi (guide A-48). **(d) Resampled only where EVERY page was read whole** (D8-6(a)): a placement nobody saw could be larger. **(e) Left and listed**, beside the decision's list: a colour-key mask, an Indexed image with `/Decode`, a CMYK JPEG stored inverted, a JPEG 2000 image carrying its own mask. **(f) The engine's half is `PdfiumDocument::imagePixels`**: the pass hands the backend a one-page PDF drawing the image alone (`OptimizeOps::onePagePdf`) and reads back grey, through `core::EngineImageDecoder`; without one, a JBIG2 image is left (`notDecoded`). | The only usable open-source JBIG2 decoder is AGPL (Stage 2 guide I-06). Downsampling by an image's *first* placement ruins a logo that is small on page 1 and full-page on page 9. | — |
| **D8-15** ✅ *(Q3, approved by the user 2026-12-03)* | **Fonts are subset by HarfBuzz with glyph ids kept, and only where every use is known.** The codes shown come from D8-6's walk of every page, pattern, appearance and Type 3 procedure, mapped to glyphs by the font's own encoding. Subset: TrueType, CFF and CID fonts, the subset tag added to `/BaseFont`; the `/Widths`, `/W`, `/CIDToGIDMap` and `/ToUnicode` kept. **Never subset**: a font an `/AcroForm /DR` or a widget's `/DA` names (a person will type more letters), a Type 3 font, a font whose program HarfBuzz refuses, and a font already subset to what is used. **Unembedding** removes a program only from a font that is one of the standard 14 by name **and** whose `/Widths` equal that face's. **Embedding** (PDF/A) takes the face `IFontResolver` resolves — **as bytes the backend hands it**, because only `pdf/render/` may include `platform/platform.h` (Stage 2 T16) and the subsetter is in `pdf/ops/` — checks `OS/2.fsType`, checks that its advances match the document's `/Widths` within a tolerance PDF/A allows, subsets it, and otherwise **refuses that font by name**. | `/ToUnicode` and the content are keyed by codes, not glyphs; keeping glyph ids is what lets both stay untouched. A glyph dropped because it was shown only inside a pattern is an S1 that no page-one check finds. <br>**As built at T8 (2026-12-09), `pdf/ops/FontSubsetter` and `OptimizeOps`' font pass.** **(a) A cut program ENDS at its last glyph kept**: HarfBuzz keeps each number where it was (`RETAIN_GIDS`), and the flag that would keep the count too is its experimental API, which the vcpkg port does not build -- a glyph past the last kept was shown by nothing. The cmap is kept WHOLE (no Unicode is asked for), glyph names, `.notdef`'s outline and unknown tables kept, no layout closure. **(b) Every built-in profile subsets, and none unembeds or embeds** (`core::FontOptions`): subsetting changes no pixel; a reader's Helvetica is not the program a file carried, so unembedding is a person's choice (T9's dialog), and embedding a conforming copy's (T11). **(c) Every way a reader could pick a glyph is kept** -- a TrueType code by its name's Unicode through (3,1), (3,10) and (0,*), by `post`, through (3,0) at `0xF000` and the rest, through (1,0), the code itself with no cmap; a code nothing reaches draws `.notdef`, which is kept -- and a code whose way cannot be told here (a name with no Unicode known and no glyph by it; a high code under MacRoman or Standard with no `/Differences`; a Type1C name the font lacks; another predefined CMap) leaves the font whole. **(d) "A font already subset" is one no smaller**: cut again, it is not written (`notSmaller`). **(e) What a person types in** is every font `/AcroForm /DR` holds and every font a `/DA` names through the form's `/DR`, the annotation's own and its appearance's resources. **(f) A page not read whole cuts no font**, each listed (`incomplete`). **(g) `/CIDSet` and a Type1C's `/CharSet` are rewritten** to what the subset holds. **(h) Unembedding** needs WinAnsi with no `/Differences` and `/Widths` within a unit of the face's for every code; the widths held are Helvetica's (`core/doc/TypedText`) and the four Couriers': every other standard face keeps its program (`metrics`). **(i) Embedding** takes a simple font with a descriptor, a face with `glyf` outlines written as `/FontFile2` (a `/Type1` becomes `/TrueType`); refused by name for an `fsType` that restricts or forbids subsetting, advances off the widths by more than a unit, no face, or a composite font; **the backend lends no face yet** -- T11's, through `core::RewriteEngine::fonts`, beside T7's decoder. **(j) HarfBuzz 14.3.1**, `MIT-Modern-Variant AND MIT`, two DLLs that import nothing but the GCC runtime and `msvcrt`. | `DW-3` may use the subsetter |
| **D8-16** | **What can be discarded is a closed list, each with a stated meaning**: form fields (flattened first, or removed), scripts (document, page, field and link JavaScript), embedded thumbnails, alternate images, links, comments, bookmarks, metadata (XMP and document info), attachments, private application data (`/PieceInfo`), the structure tree; and clean-up: unreferenced objects, the page tree balanced (`DocumentAssembler`'s), streams stored with ASCII or LZW filters re-encoded as Flate, object streams. **Hidden layer content is absent** (D8-7). Discarding for size is **not** sanitizing: the dialog says so, and the security claim is Stage 10's.<br>**As built at T7 (2026-12-09), `pdf/ops/OptimizeOps`; each box's meaning is its header.** **(a) Form fields are REMOVED** -- `/AcroForm` and every widget; to keep their look a person flattens first, with T6's `content.flatten`, which is a command on the open document -- so the copy's pipeline does not flatten. **(b) A JavaScript link stays**, going nowhere: the box is *scripts*, and the link is not one. **(c) Metadata includes the trailer's Info dictionary**, which a delta now drops (`ObjectDelta::dropInfo`). **(d) The page tree is balanced only when its pages are at different depths or a node holds more than 32**, as `DocumentAssembler` builds one, every page given what it inherited. **(e) Clean-up re-encodes a stream with Flate only where that is not larger**, leading ASCII and LZW layers undone and an image codec after them kept. **(f) Unreferenced objects and superseded revisions need no pass**: the writer writes what the trailer reaches. The dialog's sentence is T9's, with the dialog. | §2.5's list. A person who reads *discard comments* as *this file is now safe to publish* has been misled. | Stage 10 |
| **D8-17** | **The estimate IS the result.** *Compare estimated output size* runs the whole pipeline on the worker into memory and shows the size it produced, per category against the audit. Accepting writes **those bytes**. A changed option marks the figure stale. `save.reduceSize` is the same pipeline with the profile in `documents/optimizeProfile` and no dialog beyond the file's name. Profiles — three built in (*Lossless*, *Standard*, *Smallest*) and the person's own — are a `ProfileStore` kind beside Stage 7's.<br>**As built at T9 (2026-12-10).** **(a) The estimate is built in memory and VERIFIED there** (`RewriteSource::build`: the passes, the writer and the same verify, with no file), with the audit of its bytes; **accepting writes THOSE bytes** (`RewriteSource::put`, read back from the temporary file and refused unless byte for byte the same; `core/doc/CopyRunner::commit`), so the figure is the file to the byte by construction (guide A-57: 60 estimates over ten files, each file its estimate's SHA-256). An estimate is of the document as it stood when asked; **a changed option marks it stale and *Save* then makes the copy again** (`start`), as does *Reduce Size*, which has no estimate. **(b) A profile is the passes and the packing**, not the version or linearization: those are `documents/targetPdfVersion` and `/linearizeOnSave` (both declared at T9, D8-33; both for COPIES), which the dialog offers and does not write back. Every built-in profile packs and renumbers. `documents/optimizeProfile` names a built-in as `:lossless`, `:standard` (the default) or `:smallest`, else a person's profile by name -- a person's may not start with `:` -- and a name that reads as none falls back to *Standard*, said (`core/doc/OptimizeProfile`). **(c) The dialog runs nothing**: the window's runner audits, estimates and cancels; *Save* hands back the options and, when fresh, the estimate. A copy written puts up a window-scoped bar, `MessageBar::Kind::CopyWritten`, whose button opens it. **(d) A cancel reaches inside the optimizing pass**, per image and per font program (guide A-60: 90 ms on a 200 MB scan). **(e) The copy's pipeline holds the document once** (guide I-23): the snapshot SHARES the backend's buffer and the writer's input is made only when a pass appends, at its size -- a 200 MB scan's estimate peaked at 1,348 MB of live heap before, 937 after. | A predicted size that is wrong by a factor is the lottery the roadmap names. | — |

### 3.5 Conformance

| # | Decision | Why | Revisit |
|---|---|---|---|
| **D8-18** | **`ConformanceChecker` is a TABLE of rules, and a violation names its rule, its object and its page.** Each rule: a stable id, the standard's clause, the targets it applies to, and a catalog key. Input: the first-party reader and D8-6's walk. Page attribution is the first page that reaches the object, or *document*. **The corpus carries one bad file per rule** with exactly one fault, so *every rule has been seen to fire, and to fire alone* (guide §3.6). What a rule needs that we cannot check is listed by `--explain`-style text in the report as **not checked**, never as passed. | *"This file is not PDF/A" without a location is not actionable* (the roadmap). A checker with a rule nobody has seen fire is a checker that says yes. | — |
| **D8-19** ✅ *(Q4, approved by the user 2026-12-03)* | **A conformance copy is: repair, then check the RESULT, and claim only what passes.** Repairs: XMP written and made to agree with `/Info`; an sRGB output intent (D8-34's profile); fonts embedded (D8-15); JavaScript, forbidden actions and forbidden annotation kinds removed; encryption refused; LZW re-encoded; annotation flags and appearances made legal; transparency pages flattened where the part forbids it (D8-12); attachments dropped for 1b, kept for 2b only when they are PDF/A themselves, kept for 3b with their relationship; object streams off for 1b. **The checker then runs over the written file. One violation left: no identifier is written**, the report lists what is left, and the person may keep the copy **as an ordinary PDF** or not. **PDF/X-1a and X-4** run the same way with the repairs they share; a document that needs a colour rewritten is refused with the list. | The claim is what an archive acts on. The identifier being the **last** thing written is what makes a false one impossible by construction. | Stage 10 could rewrite colours |

### 3.6 Pixels out: export and print

| # | Decision | Why | Revisit |
|---|---|---|---|
| **D8-20** *(as built at T2, 2026-12-04; two points amended by its measurements)* | **A page leaves as BANDS, on the `Background` lane, past the cache.** `core/render/PageRasterJob` divides a page at any resolution into bands of whole rows, asks for them one after another at `Background` with `CachePolicy::Bypass`, keeps at most two in hand — asked for, or with the consumer — and hands each to a consumer on a thread of its own. A page is never held whole: a 600 dpi A3 page is 140 MB of pixels. Cancel takes effect within one band.<br>**(a) Amended: a band is at most 1,048,576 pixels, not a tile's 65,536.** The engine does a page's fixed work again for every region — parsing, annotation appearances, decoding each picture — so a scanned A4 page at 600 dpi took 11.7 s in 540 tile-sized bands, 0.85 s in 34 of these and 0.13 s whole. An ordinary page costs what it costs whole, and the longest band of the pages A2 is read on is 10 ms.<br>**(b) Added: every band is drawn with a MARGIN, which is thrown away.** A pixel each side always: cut exactly at its edge, a band's first and last rows are up to 142 levels from the same page drawn whole. And **on a page with tiling patterns, the size of its largest pattern cell as it is drawn**, or the engine lays the pattern out of step from one band to the next. **Since guide I-11's fix, 2026-12-04, the RASTERIZER draws it, round every region and the viewer's tiles too** (`pdf/render/PdfiumRasterizer`, with `PatternCells` asking T3's walker), and neither the job nor its caller knows of it. **It does not know every page's patterns**: not an encrypted document's, which prints and exports as it permits and whose streams `pdf/cos/` cannot read before Stage 10, nor those of a page inserted since the file was opened, nor all of a page it could not read whole. Such a page's bands have the pixel and not the cell.<br>**(c) Added: a page is drawn at ONE revision.** Where the document, or the layers on screen, change while it goes, it ends with `error.render.pageChanged` and the caller asks again.<br>**(d) The scheduler now answers every `Bypass` ticket its holder did not cancel, exactly once** (`RenderScheduler::subscribeConsumed`): drawn, failed, changed or dropped. It reported only the first, and an export would have waited for ever for the others.<br>**The bands' seams are compared with the same page rendered whole** (guide A-17, whose bar was corrected with the measurement: the engine does not give 0 differing pixels). | One engine thread serves the export and the reader (Stage 2 T11). The lanes exist; what has to be bounded is the length of one job. Stage 5's folder search taught the same lesson (Stage 5 guide I-02). | A page whose one picture takes longer than a frame to decode — a 300 dpi colour scan, ~30 ms a band whatever its size — holds the reader for that long, as it does when the reader opens it. Only keeping the decoded picture would change it, and the engine does not |
| **D8-21** | **A2 is re-measured at T2, before any export or print surface exists**, and re-read at T13 and T20 through them. `bench_pipeline --stage8`: the viewport scrolling at D4-16's rate on `pages-900.pdf` and `text-900.pdf` while another document exports at 300 dpi and then at 600 dpi. Reported: the viewport's p95 (D2-1's quantity), one band's engine time, and the export's own pages per minute. Graded on the guide's §3.1. **Built at T2 as the bench's phase 9**, with the same viewport and no export beside it as its control, the export alone, and `--export <pdf>`, `--pace-ms`, `--band-pixels` for readings that are not the graded one. | Stage 6 and Stage 7 each found their most consequential fact by measuring before the surfaces. | T2's verdict |
| **D8-22** ✅ *(Q4(e), approved by the user 2026-12-03)* | **Image export writes PNG, JPEG, BMP and TIFF through encoders in `pdf/ops/ImageWriter` (⚠️)** — libpng, libjpeg-turbo, libtiff, and BMP by hand — row by row from D8-20's bands, with the resolution recorded in the file. Colour: sRGB, greyscale, black-and-white (a threshold, or error diffusion). Anti-aliasing on or off. One file per page, or **one multi-page TIFF**. **A page range, the selected thumbnails, or the selection**: a text selection's or snapshot's rectangle, as one picture. Existing files are never overwritten without being asked, and a name pattern that collides with itself is refused before anything is written (Stage 7 D7-5's rule). | `ui/` has Qt's encoders, but `ui/` may not write files and a batch run (flow K) has no `ui/`. | CMYK needs a colour library |
| **D8-23** | **Embedded images are exported as they ARE.** A JPEG or JPEG 2000 whose colour space a plain file can state is written **byte for byte**; everything else is decoded at its native size to PNG, or TIFF for one-bit images, its soft mask as alpha; JBIG2 and any stream our decoders refuse come from the engine (`FPDFImageObj_GetBitmap`), the report saying which. Each object once, however many times it is drawn, named by page and order. Inline images included, through D8-6. | *"At its native resolution"*. Re-encoding a JPEG to export it loses quality for nothing. | — |
| **D8-24** ✅ *(Q5, approved by the user 2026-12-03)* | **Printing is a pure PLAN, then pixels.** `core/print/PrintPlan` (⚠️), headless: pages (all, current, range, selected, odd, even, reversed), scaling (fit, shrink only, actual size, a percentage), orientation, centring, copies and collation, duplex, and imposition through Stage 7's `core/doc/Imposition` (n-up, booklet) — answering which page goes where on which side of which sheet, in device units of the printable area. `ui/print/PagePrinter` (⚠️) drives `QPrinter`, one sheet at a time, each page through D8-20 with `RenderFlags::Printing` at the printer's resolution up to **600 dpi**. **Comments**: none, the document's as printed, or the summary appended (T17 adds it) — `commenting/printComments`. The dialog previews the plan's sheets from the same plan. **`platform::IPrinting` answers what Qt does not** — trays by name, real duplex and colour ability, the unprintable margins — and **its `submit(filePath, …)` is REMOVED**: nothing hands a spooler a file. `Ctrl+P` with nobody to ask is disabled (convention 16). | The order and the placement are what go wrong on paper and they are arithmetic. The interface was declared at Stage 1 for a design nobody had. | `DW-2`, as widened |
| **D8-25** | **The document's print and copy permissions are honoured.** `core/doc/Permissions` gains the facts an encrypted document's `/P` states — print, print at full quality, copy — read through the engine (`FPDF_GetDocPermissions`, which answers everything allowed once the owner password opened the file — **not** `FPDF_GetDocUserPermissions`, which answers the user's permissions even then). Nothing calls either today. *Print not allowed*: `Ctrl+P` refuses by key. *Low quality only*: 150 dpi at most, said in the dialog. *Copy not allowed*: every export of text or images, and dragging out, refuse by key. **Stage 5's and Stage 4's copy and snapshot are read against the same fact at T12**, and any that ignores it is raised as an issue of this stage, not assumed. | An encrypted file opened with its user password is the one thing this stage can read and the file says not to print. Stage 10 enforces editing permissions through the same class. | Stage 10 |

### 3.7 Meaning out: text, HTML, RTF, Office

| # | Decision | Why | Revisit |
|---|---|---|---|
| **D8-26** | **One model feeds every text-bearing format: `core/export/FlowDocument` (⚠️).** Built from `PageTextModel`, `LayoutAnalyzer` (reading order, columns, tables, lists), the tag tree when the document is tagged (headings), the links, and the images: sections, paragraphs with runs (face, size, weight, slant, colour), headings, lists, tables with cells and spans, pictures, links, page breaks. Headless and portable. Text it could not map is a counted placeholder, never dropped silently. Plain text has two modes, one switch (`convertFrom/textLayoutPreserving`): reading order, or columns kept by spaces. HTML is one file with its pictures inside it or one with a folder beside it, valid, with no script and every string escaped. | Four writers over four private readings of the page would each lose something different. | Stage 12 and 13 read the same model |
| **D8-27** ✅ *(Q7, approved by the user 2026-12-03)* | **O1 is decided PER FORMAT, on the guide's §3.2, at T15 (Word, RTF) and T16 (Excel, PowerPoint).** First-party writers: `core/export/` `DocxWriter`, `RtfWriter`, `XlsxWriter`, `PptxWriter` over one `OpcPackage` zip writer, producing **bytes**; `pdf/ops/ExportOps` writes them to disk. **Excel**: one sheet per detected table, or one per page. **PowerPoint**: one slide per page at the page's size, text in placed boxes over the page's picture without text. `platform/win/WinOfficeBridge` drives Word by late-bound COM in its own process, hidden, prompts off, with a deadline after which it is ended, on a **copy** in a scratch folder. `convertFrom/officeEngine` (`firstParty` \| `officeBridge`) has the measured default; the bridge choice is disabled where Word is not installed. | The roadmap: *"chosen per format, not globally"*. An automated Word can hang on a dialog nobody sees, which is why it has a deadline. | Stage 12 (the import direction) |
| **D8-28** | **A package is deterministic and minimal.** Fixed timestamps, sorted parts, no macro, no external relationship except a person's own hyperlinks. The score and the structure are read back by Python's `zipfile` and `xml.etree`, sharing nothing with the writer, in CI; **opening in the real Office with no repair prompt is checked here**, by COM with alerts on, and by you (M-06). | Office's *"we found a problem with some content"* is the failure our own reader cannot have. | — |

### 3.8 The two reports, and dragging out

| # | Decision | Why | Revisit |
|---|---|---|---|
| **D8-29** | **A comments summary is a NEW PDF in an untitled tab, or a CSV file.** It reads `AnnotationStore::query` — the pane's own filter and order (D6-12). Four layouts: pages with comments beside them joined by connector lines; pages and comments on separate pages; comments only; pages only with sequence numbers. The page is placed through `ObjectGraphCopier` as Stage 7's imposition places it, at a scale that leaves room; rows flow over as many pages as they need, a thread kept in order with its statuses. A connector ends on its annotation's rectangle (guide rule 6). **A comment holding a character D6-7's fonts cannot draw is NOT dropped and does not stop the summary**: the character is drawn as `‹U+0416›` and counted — a reader must see that something was there. The CSV is the search export's shape (UTF-8 with a byte-order mark, RFC 4180), with one addition: a cell beginning with `=`, `+`, `-` or `@` is written so that a spreadsheet shows it instead of running it, because a comment is somebody else's text. **Stage 5's search export does not do that** (`core/text/SearchResults.h` states its quoting, and this is not in it); T17 raises it as an issue and fixes both with one function. `commenting/summaryLayout`. | Stage 6's Q4. Refusing a whole summary because one reviewer wrote a Cyrillic name would make the feature useless exactly where several people reviewed. | `DW-3` |
| **D8-30** | **The comparison's two outputs are new PDFs from Stage 5's difference set, and neither compared document changes.** *Summary page*: counts by kind, then every difference in document order with its page in each file and its words — each line a link to its place in the report. *Annotated report*: the newer document's pages with each difference as a real annotation RawPage made (a highlight for an insertion, a strikeout-style note at a deletion's place, a box for an appearance change), authored *RawPage comparison*, the summary in front. `compare.showReport`. | Stage 5's Q4 and D5-17. Real annotations mean the report opens in Acrobat's comment list. | — |
| **D8-31** | **Dragging the selection out of the window offers what copying offers**: text, HTML and tab-separated cells for a text selection, a picture for a snapshot rectangle, and a thumbnails selection as **a PDF file made when the drop asks for it**. The drag starts inside an existing selection, after the platform's drag distance, and never from a pointer that is still selecting. The document is not changed by a drop elsewhere: always a copy. | §2.5's *"drag selected content directly into another application"*. The clipboard's `QMimeData` is already built (Stage 5 D5-10); a drag is the second way to hand it over. | — |

### 3.9 Cross-cutting

| # | Decision | Why | Revisit |
|---|---|---|---|
| **D8-32** | **Two new fuzz targets: `fuzz_content_stream`** (bytes → the parser and the walker, with synthetic resources) **and `fuzz_rewrite`** (bytes → `pdf/cos/` → every pass of D8-3 except the engine's, packed, renumbered and linearized → re-read and verified; the subsetter reached through the corpus's font programs). The count assertion moves **6 → 8**, and both join `ci.yml` and `fuzz-soak.yml` in their own tasks. | Both consume untrusted graphs, and the subsetter is third-party code reading a hostile font. | — |
| **D8-33** | **Twelve settings keys and one Preferences page.** The roadmap's ten — `convertFrom/exportFormat`, `/exportDpi`, `/exportColourSpace`, `/textLayoutPreserving`, `/officeEngine`, `documents/optimizeProfile`, `/targetPdfVersion`, `/conformanceTarget`, `/linearizeOnSave`, `/flattenTargets` — and Stage 6's two, `commenting/summaryLayout` and `/printComments`. The `convertFrom` group ships the **Convert From PDF** page of `Features.md` §9.1. **A key is declared by the task that reads it**, never earlier (Stage 2's I-11). | — | — |
| **D8-34** | **The corpus is generated, and every oracle is somebody else's.** Structure: `qpdf --check` and `--check-linearization`. PDF/A: **veraPDF** (P-4). Pictures: PDFium's raster of the original against the copy, and for image files Python reading them back. Packages: Python's standard library, then Office. Print: the PDF the print path itself produces, re-read by identity text. Other readers: Acrobat and Firefox, by you. **The sRGB output-intent profile is generated by us** (a matrix profile with a sampled curve, 2.5 KB; `corpus/iccenc.py`), so no vendor's profile is embedded in a person's file. **veraPDF and `qpdf` are verification tools: run in CI, never linked, never shipped.** Fixtures: §5.2. | D2-11's rule that every byte of the corpus is ours, and D7-18's that the oracle is not. | — |
| **D8-35** | **What is refused, and what is asked.** An **encrypted** document: exported and printed as its permissions allow (D8-25), never copied through D8-3 — the first-party reader declines it (D2-6). A **signed** document: a copy says which signatures it will not carry over and **removes their values** rather than writing broken ones; flattening asks first, as a page command does (D7-20). A **repaired** document: every output works, from the repaired reading. A document whose two readings **disagree** (`Permissions`): copies refused, pictures and print allowed, because those are PDFium's reading alone. | Each is an existing rule meeting a new output.<br>**As built at T4.** A signed document's copy loses every signature field's `/V` and the catalog's `/Perms`, each named in the report; the empty fields stay. **"Not called signed by PDFium" is read as no signature VALUE**: PDFium lists a signature FIELD whether or not anyone signed it, so its count says nothing (`PdfiumDocument::signatureValues`). Readings that disagree include a page's `/Annots` (`Permissions::readingsDisagree`). | Stage 10, Stage 11 |

---

## 4. File manifest

Every file Stage 8 creates or turns from ○, with the [`Architecture-FileMap.md`](./Architecture-FileMap.md)
row it must flip **in the same change**. Rows marked ⚠️ have **no FileMap row** and are lockstep debt
(§10), paid with the file. A row a §0 answer moves out of the stage says so.

| File | FileMap row | Task |
|---|---|---|
| `corpus/make-export.py`, §5.2's fixtures, `corpus/labels/export-*.json`; `corpus/make-scan.py` (its output never committed) | **None** — data; one `corpus/PROVENANCE.md` row per file, `golden/manifest.json` rows | T1 |
| `tests/baselines/stage7-signoff-test-names.txt` | ⚠️ (as Stage 6's list has) | T1 |
| `core/render/PageRasterJob.{h,cpp}` — D8-20 | its row, ✅ (2026-12-04) | T2 |
| `core/render/RenderScheduler` — the consumers answered (D8-20(d)); guide I-13 | its row | T2 |
| `tests/bench/bench_pipeline` — `--stage8` (D8-21) | its row | T2 |
| `pdf/render/PatternCells.{h,cpp}` — D8-20(b), guide I-11; not listed before the code | its row, ✅ (2026-12-04) | guide I-11 |
| `pdf/cos/ContentStreamParser.{h,cpp}` — the reading half (Q2 ✅) | its row, 🟡 (2026-12-04; S10 rewriting) | T3 |
| `pdf/ops/ContentWalker.{h,cpp}` — D8-6 | its row, ✅ (2026-12-04) | T3 |
| `pdf/ops/CodeSpace.{h,cpp}` — D8-6(c); not listed before the code | its row, ✅ (2026-12-04) | T3 |
| `pdf/render/PdfiumDocument` — `hasTransparency`, for D8-12 | its row | T3 |
| `tests/fuzz/fuzz_content_stream.cpp`, `fuzz_rewrite.cpp` and their body headers | `tests/fuzz/`'s row | T3, T4 |
| `pdf/cos/FullWriter.{h,cpp}` — packing, versions, renumbering as options | its row: → ✅ whole (2026-12-05) | T4 |
| `pdf/cos/WritePlan.{h,cpp}` — what the option code and the linearizer share; not listed before the code | its row, ✅ (2026-12-05) | T4 |
| `pdf/cos/Linearizer.{h,cpp}` | its row: ○ (S8) → ✅ (2026-12-05) | T4 |
| `pdf/ops/DocumentRewriter.{h,cpp}` — D8-3 | its row, 🟡 (2026-12-05; T7, T8, T11 the passes) | T4, then each pass's task |
| `core/doc/Rewrite.h`, `core/doc/CopyRunner.{h,cpp}` — what a copy asks and answers; the run that puts it in place; not listed before the code | their rows, ✅ (2026-12-05) | T4 |
| `core/doc/Metadata.{h,cpp}` — XMP and editing; `core/doc/XmpPacket.{h,cpp}` — the span editor (D8-8) | Metadata's row: 🟡 → ✅; XmpPacket ⚠️ | T5 |
| `core/cmd/commands/MetadataCommands.{h,cpp}` — `EditMetadata` | ⚠️ (check the map's `MetadataCommands`-like row at T5 before adding one) | T5 |
| `core/doc/SaveCoordinator.{h,cpp}` — the modification date (Q8 ✅), revert | its row | T5 |
| `ui/dialogs/DocumentPropertiesDialog.{h,cpp}` — editable | its row | T5 |
| `pdf/ops/FlattenOps.{h,cpp}` | its row: ○ (S8) → 🟡 at T6, ✅ at T11 (layers are Stage 10's, Q2 ✅) | T6, T11 |
| `core/cmd/commands/FlattenCommands.{h,cpp}` — `FlattenContent`; `ui/dialogs/FlattenDialog` | ⚠️; the dialog family row | T6 |
| `pdf/ops/SpaceAudit.{h,cpp}` (D8-13); `core/doc/SpaceAudit.{h,cpp}` -- the categories, not listed before the code | their rows, ✅ (2026-12-09) | T7 |
| `pdf/ops/OptimizeOps.{h,cpp}` — images, discards, clean-up; fonts | its row: ○ (S8) → 🟡 at T7 (2026-12-09), ✅ at T8 (2026-12-09) | T7, T8 |
| `pdf/cos/filters/CcittFilter` — the Group 4 encoder; `DctFilter` — the JPEG encoder; `Filter` -- the PNG predictor applied | their row (2026-12-09) | T7 |
| `pdf/render/PdfiumDocument` -- `imagePixels`, the engine's JBIG2 pixels; `pdf/cos/IncrementalWriter` -- `ObjectDelta::dropInfo`; not listed before the code | their rows (2026-12-09) | T7 |
| `pdf/ops/FontSubsetter.{h,cpp}` (D8-15, Q3 ✅) | its row, ✅ (2026-12-09) | T8 |
| `core/doc/Rewrite.h` -- `FontOptions`, `EngineFontSource`, `RewriteEngine`; `tools/license-audit` -- the build's features (guide I-21); not listed before the code | their rows (2026-12-09) | T8 |
| `core/doc/OptimizeProfile.{h,cpp}`; `ui/dialogs/OptimizerDialog.{h,cpp}`; `core/settings/ProfileStore` — one kind | its row, ✅ (2026-12-10); the dialog family row; its row | T9 |
| `core/doc/PdfVersionTarget.h`, `ui/shell/MainWindowOptimize.cpp`; `RewriteSource::build` and `put`, `CopyRunner`'s `audit`, `estimate` and `commit`, `MessageBar::Kind::CopyWritten`, `OptimizeOps::run`'s stop -- not listed before the code | their rows (2026-12-10) | T9 |
| `pdf/ops/ConformanceChecker.{h,cpp}`, `ConformanceRules.def` | its row: ○ (S8) → ✅; the table ⚠️ | T10 |
| `ui/dialogs/ConformanceReportDialog.{h,cpp}` | the dialog family row | T10 |
| `pdf/ops/ConformanceRepair.{h,cpp}` (D8-19) | ⚠️ | T11 |
| `pdf/ops/ImageWriter.{h,cpp}` (D8-22), `pdf/ops/ExportOps.{h,cpp}` — pictures, embedded images | ⚠️; its row: ○ (S8) → 🟡 | T12 |
| `core/export/ExportPlan.{h,cpp}`, `ExportRunner.{h,cpp}` — pages, names, collisions; the worker | ⚠️ | T12 |
| `core/doc/Permissions.{h,cpp}` — print and copy (D8-25) | its row | T12 |
| `ui/dialogs/ExportDialog.{h,cpp}` | the dialog family row | T12, T14 … T16 |
| `core/print/PrintPlan.{h,cpp}`, `ui/print/PagePrinter.{h,cpp}`, `ui/dialogs/PrintDialog.{h,cpp}` | ⚠️, ⚠️; the dialog family row | T13 |
| `platform/win/WinPrinting.{h,cpp}`; `platform/platform.h` — `submit` removed | its row: ○ (S8) → ✅; §3.12's row | T13 |
| `core/export/FlowDocument.{h,cpp}`, `TextWriter`, `HtmlWriter`, `RtfWriter` | ⚠️ each | T14 |
| `core/export/OpcPackage.{h,cpp}`, `DocxWriter`; `platform/win/WinOfficeBridge.{h,cpp}` — Word, PDF to Word | ⚠️ each; its row: ○ → 🟡 (S8 export) | T15 |
| `tools/export-fidelity/` — the scorer, Python, standard library only | ⚠️ | T14, T15 |
| `core/export/XlsxWriter`, `PptxWriter` | ⚠️ each | T16 |
| `pdf/ops/ReportBuilder.{h,cpp}` — text, rows, connectors, placed pages: the two reports' shared drawing; `core/doc/CommentSummary.{h,cpp}`; `ui/dialogs/CommentSummaryDialog` | ⚠️, ⚠️; the dialog family row | T17 |
| `core/text/ComparisonReport.{h,cpp}` | ⚠️ | T18 |
| `ui/viewer/SelectionDrag.{h,cpp}` (D8-31) | ⚠️ | T19 |
| `core/backend.h` — the rewrite, export, audit and check calls, each a virtual with its implementation in the same change | §3.8's row | as each lands |
| `core/settings/SettingsKeys.def` — D8-33's twelve | `SettingsSchema`'s row | as each feature lands |
| `core/cmd/ActionId.def` — the ids §8 and the ribbon name are declared; **minted** where a surface needs one: `export.rtf`, `export.images` (embedded images), `save.auditSpace`, `save.checkConformance` — **the final list is re-derived at T20**, not predicted here | `ActionId`'s row | as each surface lands |
| `res/ribbon.json` — the Convert and File surfaces | its row | as each surface lands |
| `i18n/` — new families `exports`, `optimize`, `conformance`, `printing`, `flatten` — **each a namespace no command or action id spells**; the roadmap's `export` is spelled by `export.word` and is not used | the catalog rows | every task |
| `vcpkg.json` — the `subsetting` feature (Q3 ✅), on in the Windows and Linux presets; `tools/license-audit/spdx-map.json`; `CMakeLists.txt` — `PrintSupport` | — (T8's three done 2026-12-09) | T8, T13 |

**Not built, by decision:** `OptimizeDocument` and `ConvertPdfVersion` as commands (Q1 ✅); flattening layers and
discarding hidden-layer content (Q2 ✅ — Stage 10); form-data export (Stage 9); `export.epub` and `export.xml`, which
stay declared and unregistered; a JBIG2 decoder (D8-14).

---

## 5. Component design

### 5.1 The library graph after Stage 8

`rawpage_cos` gains the content parser, the linearizer and two encoders, and links nothing new.
**`rawpage_ops` links HarfBuzz's subsetter, libpng and libtiff, all PRIVATE**, so no `pdf/ops/` header names
them. `rawpage_core` gains `core/export/`, `core/print/` and the raster job — QtCore only, so
`rawpage_assert_headless()` is unchanged and everything from the print plan to a finished `.docx` is provable with
no display and no engine. `rawpage_platform` gains two interfaces' implementations (**8 of 18** after T15).
`rawpage_ui` links `QtPrintSupport`. **`pdf/` and `core/` name no printer and no Office.** **`pdf/ops/` names no engine and no platform**: what a pass needs from either — a JBIG2 image's pixels, a page's bands, a face's bytes — reaches `DocumentRewriter` as callbacks the backend fills, so the pipeline runs whole under `portable-asan` with a stand-in for each.

### 5.2 The corpus this stage is judged on (T1)

Generated by `corpus/make-export.py`, byte-identical on regeneration; each fixture writes its ground truth to
`corpus/labels/export-<name>.json`.

| Fixture | Carries | Its control |
|---|---|---|
| `export/images-every-kind.pdf` | One image per row of D8-14's and D8-23's tables: JPEG (RGB, grey, CMYK), Flate (RGB, indexed, ICC), JPEG 2000, Group 4, Group 3 with **`K > 0`**, stencil, soft mask, colour-key mask, Separation, inline; **one drawn small on page 1 and full-page on page 3** | The label: native size, largest drawn size, and what each pass must do to it |
| `export/image-jbig2.pdf` | One picture as a generic region coded by the Group 4 method JBIG2 also allows, **and arithmetic-coded, as scanners write one** (`corpus/jbig2enc.py`) | The same picture as a Group 4 image, a page each at the same place: the engine must draw all three alike |
| `export/fonts-unused.pdf` | TrueType, CFF, CID TrueType and CID CFF programs of 200 generated glyphs with 12 shown — **one shown only in a tiling pattern, one only in an annotation's appearance, one only in a form XObject** | A font named by `/AcroForm /DR`, which must stay whole |
| `export/fonts-standard.pdf` | Standard-14 names embedded with the right widths, embedded with wrong widths, and not embedded | — |
| `export/operators.pdf` | Every content operator, operands split across two `/Contents` streams, an inline image whose data contains `EI`, unbalanced `Q`, a form XObject that draws itself | The label: the token list |
| `export/dead-weight.pdf` | Everything D8-16 discards, one of each; two superseded revisions; unreachable objects of known size; an unbalanced page tree | The label: bytes per category |
| `export/flatten-annots.pdf`, `flatten-fields.pdf`, **`flatten-need-appearances.pdf`** (added at T1 for guide A-42) | Appearances with a `/Matrix`, a non-zero `/BBox` origin, a multiply blend, on rotated pages; hidden, no-view and print-only ones; a link; a thread; every field type with an appearance, one without, and a signature field | `annots-no-ap.pdf` (existing) |
| `export/transparent-page.pdf` | Three pages, the middle one using a soft mask and a blend mode over text | Pages 1 and 3, which must come out untouched |
| `export/meta-*.pdf` | `/Info` only; XMP only; both agreeing; both disagreeing; an XMP schema nobody knows; custom `/Info` keys; malformed XMP; a packet with an entity declaration | — |
| `export/conform/good-*.pdf` | One file per target, each clean | **`good-a1b`, `-a2b` and `-a3b` are judged by veraPDF before they are believed** |
| `export/conform/bad-<rule>.pdf` | One per rule of `ConformanceRules.def`, exactly one fault each; the list is fixed at T10 and generated there | The matching good file |
| `export/report.pdf`, `invoice.pdf`, `slides.pdf` | What Office export is scored on: headings, lists, two columns, a ruled and an unruled table with spans, pictures, links, bold and italic runs, a header; eight slides | Stage 5's labelled text fixtures, reused |
| `export/comments-many.pdf` | 120 comments in threads by four authors, one holding Cyrillic, eight on one page | `annots-threads.pdf` |

**As built at T1 (2026-12-03): 27 files, 27 labels.** Two facts the fixtures settled, for the tasks that meet them: PDFium draws an annotation whose `/OC` layer is off -- corrected the same day in the backend's view (guide I-01, `Stage7-Assembly-Plan.md` D7-47(n)), whose `LayerOps::shows` is what T6 asks -- and a Square with no appearance, and it draws every fixture's recursion without harm. `ccitt.py` gained Group 3 two-dimensional, which answers half of Stage 2's I-06: a fixture exists and our decoder reads it.

**`corpus/make-scan.py` writes a 200 MB scanned document on demand** into `tests\manual\`, for the roadmap's walk
and the guide's §3.8; it is never committed. Its pages are generated pictures of text with noise, **not a real
scan**, and the guide says so.

### 5.3 One optimized copy, as it will actually run

```
save.optimize ─▶ OptimizerDialog (audit shown) ─▶ profile + options
  └─ worker ─▶ DocumentRewriter{source = newest revision ⧺ unsaved update, in memory}          (D8-3)
       ├─ ContentWalker: codes per font, drawn size per image, colours, transparency            (D8-6)
       ├─ discard ─▶ images (JBIG2 and transparent pages ask the engine, Background, bands) ─▶ fonts
       ├─ FullWriter{packed, renumbered, version} or Linearizer                                  (D8-4, D8-5)
       └─ verify in memory ─▶ size shown, per category: THE result, not a guess                  (D8-17)
Save ─▶ those bytes to a temporary file ─▶ verify from its path ─▶ durable replace
  └─ the tab: same file, same undo history; a bar offers the new one                            (D8-2)
```

### 5.4 Test targets after Stage 8

| Target | Stage 8 suites | Runs where |
|---|---|---|
| `rawpage_tests` | `tst_rasterjob` (T2), `tst_contentstream`, `tst_contentwalker`, `tst_fullwriter` (the options), `tst_linearize`, `tst_rewriter`, `tst_xmp`, `tst_metadata`, `tst_flatten`, `tst_spaceaudit`, `tst_optimize`, `tst_fontsubset`, `tst_ccitt` (the encoder), `tst_conformance`, `tst_imagewriter`, `tst_exportplan`, `tst_printplan`, `tst_flowdocument`, `tst_officewriters`, `tst_commentsummary`, `tst_comparisonreport`; the two commands' `[serialize:]` and `[revert:]` | Windows + `portable-asan` |
| `rawpage_render_tests` | Every copy compared with its source by raster; bands against whole pages (`tst_rasterbands`, T2); JBIG2 through the engine; transparent pages; the walker against PDFium's text | Windows |
| `rawpage_golden_tests` | The two reports' pages | Windows |
| `rawpage_ui_tests` | The six dialogs, `Ctrl+P` and `Ctrl+D`, the print preview against its plan, revert, the drag's payload | Windows, offscreen; the drag on `windows` by hand |
| `rawpage_platform_tests` | `WinPrinting` against this machine's printers; `WinOfficeBridge` — **skips by name where Word is not installed**, which is CI | Windows |
| `rawpage_composition_tests` | A flattened document shown is saved; an encrypted document's print and copy refusals | Windows |
| `portable-fuzz` | `fuzz_content_stream`, `fuzz_rewrite` | Linux CI |
| `gates.` | The corpus files; `fuzz_count` at eight; the package checks in Python | `gates` preset and CI |

**A case that writes a file writes it in a scratch directory it made**; a case that composes the product points
its recovery, session, stamp and profile roots at scratch directories (`CLAUDE.md` → *Traps*). **No case prints to
a printer**: the print path's automated half writes a PDF.

---

## 6. Task breakdown

Ordering is risk-first. **T2 is the A2 measurement**, before anything exports. **T3 and T4 — the parser and the
writer — stand under T7 to T11.** **T10 comes before T11** so the checker is proved on files it did not help make.
**T13 closes Stage 8a** (Q6 ✅). In 8b the Office verdict is first possible at T15, and T14 exists to feed it.

| # | Task | Depends on | Content | Done when |
|---|---|---|---|---|
| **T1** | **The corpus this stage can be judged on** | §0 | §5.2's fixtures and labels, but the `bad-<rule>` set; `PROVENANCE.md` and golden rows; `make-scan.py`; veraPDF and `qpdf --check-linearization` runnable in CI (P-4); `tests/baselines/stage7-signoff-test-names.txt`, the names guide A-105 checks | `--verify`, `--check-provenance`, `--self-test` green; every existing file byte-unchanged; each fixture carries what its row claims, read from the bytes; **veraPDF passes the three good PDF/A files and fails a planted fault** |
| **T2** | **How a page leaves at 600 dpi — A2 at Stage 8** | T1 | D8-20's bands; `bench_pipeline --stage8` (D8-21) | Bands equal the whole page (guide A-17); the bench graded on the guide's §3.1 and recorded in `Tech-Stack-Plan.md` §3.3 as *A2 at Stage 8*; **a no-go changes D8-20 before T12** |
| **T3** | **Reading content streams** (Q2 ✅) | T1 | The parser's reading half; `ContentWalker`; `fuzz_content_stream`; **the height of a page's tallest tiling-pattern cell as it is drawn** (D8-20(b), added by T2) | Every operator of `operators.pdf` as labelled; the walker's codes decode to PDFium's text over every corpus page; **bands drawn with that height as their margin meet guide A-17's bars on every corpus page that has a pattern, in place of the heights its case holds by hand** (since guide I-11 the rasterizer draws it); the fuzz count at 7 and the target in both workflows |
| **T4** | **The writer's options, and linearization** | T1 | `WriteOptions`; `Linearizer`; `DocumentRewriter` with no passes; version targets; `fuzz_rewrite` | Every editable corpus file packed, renumbered and linearized: 0 px, references as Stage 7's §3.2, `qpdf --check` and `--check-linearization` clean; **Stage 7's Save As output unchanged byte for byte**; the fuzz count at 8 |
| **T5** | **Metadata, the modification date, and Revert** | T1 | D8-8, D8-9 (Q8 ✅), D8-10; `EditMetadata`; *Document Properties* editable | Both halves agree after an edit; an unknown schema survives byte for byte; a save's date in both places; every earlier case the date changed amended and listed; revert leaves the tab as a fresh open would |
| **T6** | **Flattening comments and fields** | T4 | D8-11; `FlattenContent`; the dialog | 0 px against the unflattened page, on screen and as printed; undo exact; shown is saved; refusals by name |
| **T7** | **Where the bytes are, and images** | T3, T4 | D8-13, D8-14, D8-16; two encoders; **Stage 2's I-06 closed** | The audit's sum equals the size of every corpus file; each labelled image treated as its label says; guide §3.4's bars |
| **T8** | **Fonts** (Q3 ✅) | T3, T7 | D8-15; HarfBuzz in; `license-audit` green with the port's real licence | Every page 0 px after subsetting; the pattern-only glyph present; the form's font whole; unembedding by name **and** width |
| **T9** | **The optimizer, as a person meets it** | T7, T8 | D8-17; the dialog, profiles, *Reduce Size*; `documents/optimizeProfile`, `/targetPdfVersion`, `/linearizeOnSave` | The estimate equals the written size to the byte; the tab and its undo untouched; cancel leaves nothing |
| **T10** | **Checking conformance** | T3, T5 | D8-18; `ConformanceRules.def`; the `bad-<rule>` set; the report dialog, each row going to its page | Every rule fires on its file and on no other; the good files clean; agreement with veraPDF (guide §3.6) |
| **T11** | **Making a conforming copy** (Q4 ✅) | T8, T9, T10 | D8-12, D8-19 | Every editable corpus file to 1b, 2b and 3b: **veraPDF passes every file that carries a claim**, and every other carries none; 0 px outside the flattened pages |
| **T12** | **Pictures out** | T2, T3 | D8-22, D8-23, D8-25; the export dialog's picture half | Python reads every format back: size, resolution, pixels as guide §3.7; a JPEG exported byte for byte; no file overwritten; refusals by permission |
| **T13** | **Printing — closes Stage 8a** (Q6 ✅) | T2, T3, T6 | D8-24 (Q5 ✅); `Ctrl+P`; `WinPrinting`; imposition at print time; comments printed | The print plan's tables; the printed PDF's identities in the planned places; the preview from the same plan; A2 re-read while printing; the 8a sign-off checklist (guide §9) |
| **T14** | **Text, HTML and RTF** | T3 | D8-26; the three writers; the scorer | The labels scored (guide §3.2's shared rows); HTML valid and self-contained; text in both modes |
| **T15** | **Word — and the verdict on R3 for it** (Q7 ✅) | T14 | D8-27, D8-28; `DocxWriter`, `WinOfficeBridge` | Both candidates scored on the same files by the same scorer; **O1 and R3 recorded for Word and RTF**; the real Word opens ours with no repair |
| **T16** | **Excel and PowerPoint** | T15 | The two writers; O1 for both | Tables cell for cell; one slide per page; both open in the real programs with no repair; O1 resolved whole |
| **T17** | **The comments summary** | T6, T13 | D8-29; four layouts and the CSV; printed with the document | Every comment in every layout, by text; connectors on their annotations; the undrawable character shown as its code point |
| **T18** | **The comparison's two documents** | T17 | D8-30 | Every labelled change of `corpus/compare/` in both, on its page; neither input changed |
| **T19** | **Dragging out** | T12 | D8-31 | The payload equals a copy's; a thumbnails drop makes a valid PDF; no drag starts while selecting |
| **T20** | **The re-measurement, the census, CI, lockstep** | all | D8-21's reading through the shipped surfaces; `--list-actions`; §9; §10 | Figures recorded as the product's; the censuses agree; `Implementation-Plan.md`'s Stage 8 block reflects reality, deviations included |

---

## 7. Blocking preconditions — setup checklist

| # | Precondition | Why | State |
|---|---|---|---|
| **P-1** | **Microsoft Word, Excel and PowerPoint** — owner: **you** | The roadmap's *"export to Word and open in real Word"*; D8-27's second candidate | ✅ **16.0.20625.20142**, all three, under `C:\Program Files\Microsoft Office\root\Office16\` (read 2026-12-03). **They must be activated and past their first-run prompts**, or automation hangs — confirm before T15 |
| **P-2** | **Acrobat, and a reader that is not PDFium** — owner: **you** | What other readers do with flattened, optimized, linearized and PDF/A files (M-02 … M-05) | ✅ **Acrobat 26.3.22110** and **Firefox 161.0** (read 2026-12-03). **This Acrobat has no Preflight**, so it is not a PDF/A or PDF/X validator |
| **P-3** | **A printer that prints on paper** — owner: **you**; **duplex wanted** | The roadmap's *"print to a physical printer"* (M-07). Duplex also closes **Stage 7's M-04** the same afternoon | ❌ **OPEN** — `Get-Printer` (2026-12-03) lists OneNote, Microsoft XPS Document Writer, Microsoft Print to PDF and Fax. Needed by **T13**, and 8a cannot be signed off with M-07 met until one is reachable from this machine; a network printer serves |
| **P-4** | **veraPDF in CI** — owner: **me** | The roadmap's *"PDF/A output validates externally"* | 🟡 **In `ci.yml` since T1 (2026-12-03) and not yet run**: veraPDF **1.30.4**, pinned by version and SHA-256, in `portable-asan` beside `qpdf`, on the runner's own Java. Licensed GPL-3.0-or-later **or** MPL-2.0-or-later (its repository's README, read 2026-12-03): a verification tool either way, never linked or shipped, as `qpdf` is. ✅ when its first log is read (guide A-16) |
| **P-5** | **A PDF/X validator** — owner: **nobody** | X-1a and X-4 judged by a tool that is not ours | ❌ **None free is known and Acrobat Pro's Preflight is not installed.** The bound is stated wherever a PDF/X result is quoted: *our checker over our own files*. If you have Acrobat Pro anywhere, M-04 gains a step |
| **P-6** | **Python 3** on every job that runs the corpus, package and score checks | T1, T12, T14 | ✅ As Stage 7; the scorer uses the standard library only |
| **P-7** | **A real scanned file, real reports and a real spreadsheet-like PDF of yours** — owner: **you**, optional | Everything automated is judged on generated files; M-03 and M-06 are worth most on yours | ⚪ Optional; they stay in `tests\manual\`, which is not in the history |

---

## 8. Verdict ledger — what Stage 8 owes

| Verdict | Produced by | Recorded in |
|---|---|---|
| **A2 at Stage 8** — does the frame budget hold while another document exports or prints? | **T2** (bench: **`go`**, the user's decision 2026-12-04 — the guide's §3.1), **T13** and **T20** (through the shipped surfaces) — D8-21 | [`Tech-Stack-Plan.md` §3.3](./Tech-Stack-Plan.md#33-assumptions-that-are-not-yet-verified), labelled **Stage 8's workload** |
| **R3 and O1** — which engine writes each Office format, with the fidelity figures | **T15** and **T16** — D8-27, on the guide's §3.2 | `Implementation-Plan.md` §8's O1 row (resolved), `Tech-Stack-Plan.md` §10's R3 row, and the Stage 8 status block |
| **PDF/A output validates externally** | **T11**, veraPDF, read from the CI log | The guide's §3.6 |
| **The audit's numbers match reality** | **T7** | The guide's §3.4 |
| **Stage 2's I-06** — JBIG2, and CCITT `K > 0` | **T7** | `Stage2-Rendering-Testing-Guide.md` §8, closed there |

**A stage that is green but has no verdict is not signed off.**

---

## 9. CI changes

| Job | Before | After |
|---|---|---|
| `gates` (ubuntu, no Qt) | 131 cases (run 46329096050) | The new corpus files and labels; `gates.fuzz_count.*` at **eight**; the package checks |
| `windows` | 2285 cases (run 46329096050) | Plus every Stage 8 suite; the Office bridge cases skip by name (no Word on the runner); the `subsetting` feature in the vcpkg cache key |
| `portable-asan` (ubuntu) | `core/`, `pdf/cos/`, `pdf/ops/`; `qpdf --check` over 586 files | Plus every Stage 8 suite in those layers; `qpdf --check` over every copy and report; **`qpdf --check-linearization`** over every linearized one; **veraPDF** over every file that claims PDF/A, and over a planted false claim first. Results read from the **log** |
| `portable-fuzz`, `fuzz-soak.yml` | Six targets | **Eight** |

---

## 10. Lockstep debt this stage creates

**Paid in the same change as this draft:**

- **`Implementation-Plan.md`**: § Stage 8's status line (a draft plan and a guide exist, §0 open, no code); §5's
  guide row, its prose and the list of stage plans.
- **`CLAUDE.md`**: *Where the work is right now* — the next action is your §0 answers, then T1 — and the
  document-set and label rows (nine stage plans, nine testing guides, `D8-n`, `T20`).
- **`claude-plan/README.md`**: ⑤'s and ⑥'s lists, the prose beneath them, and Stage 8's row in *Current state*.

**Owed on your §0 answers — all eight given 2026-12-03, each approved as proposed, and paid the same day:**

- ✅ **Q1** → `Implementation-Plan.md` § Stage 8: `OptimizeDocument` and `ConvertPdfVersion` struck from
  *Cross-cutting* with the reason, the Save-As note and `FullWriter`'s bullet corrected, `documents/linearizeOnSave`
  said to govern the copies, *Save-As produces a smaller … file* annotated. `Features.md` §2.5 unchanged: the tab does not move.
- ✅ **Q2** → § Stage 10: the parser's bullet is its rewriting half, and §2.5's two layer items join the layer work Stage
  7's Q2 sent there; § Stage 8's *Objectives*, *Components* and status; §7's §2.5 and §5.6 rows; the FileMap's
  `ContentStreamParser` and `FlattenOps` rows re-tagged (no row added or re-classed, so the census does not move);
  `Stage5-TextSearch-Plan.md` D5-19's *Revisit* pointed here.
- ✅ **Q3** → `Tech-Stack-Plan.md` §4.2 (`pdf/ops/` may link HarfBuzz's subsetter) and §6.2 (its two uses);
  the FileMap's §1 `pdf/` row. **Owed with the code, at T8:** `vcpkg.json`'s `subsetting` feature, the presets,
  `spdx-map.json`, `tools/layer-lint/rules.json` if it needs a rule, and `DW-3`'s note that a subsetter exists. **Paid at
  T8, 2026-12-09** -- `layer-lint` needs no rule: HarfBuzz's include path is `rawpage_ops`' alone (PRIVATE), so no other
  layer can name `hb.h` and compile.
- ✅ **Q4** → `Features.md` §2.5's conformance and colour-space lines, narrowed; § Stage 8's *Deferrals*.
- ✅ **Q5** → `Deferred-Work.md`'s `DW-2` widened to vector printing and to a page copied as a vector image, its *What
  exists* re-checked; § Stage 8's `WinPrinting` bullet and *Deferrals*.
- ✅ **Q6** → `Implementation-Plan.md` §3's graph and its notes gain 8a and 8b; the status lines of §§ Stage 8, 9, 10, 11
  and 12; the guide's §9 applied twice.
- ✅ **Q7** → `Implementation-Plan.md` §8's O1 row and `Tech-Stack-Plan.md` §10's R3 row name the two candidates, where
  the rule is, and the fallback. **O1 stays open** until T15 and T16 measure.
- ✅ **Q8** → `Stage3-Mutation-Plan.md` D3-5's *Revisit* pointed here; § Stage 8's *Cross-cutting*. **Owed with the code,
  at T5:** `core/doc/Metadata.h`'s header.

**Owed with the code:**

- Every ⚠️ row in §4, with its file, and the census re-counted by script.
- **Flow F** (`Architecture-FileMap.md` §5) gains the copy path at T4 and the date at T5; a new flow for
  **export and print** at T12 and T13.
- `Tech-Stack-Plan.md` §3.3 (*A2 at Stage 8*), §6.1 (the sixth Qt module, linked at T13), §9 (veraPDF beside
  `qpdf`), §10 (R3).
- `platform/platform.h`'s `IPrinting` comment and §4.3's row, when `submit` goes.
- `pdf/cos/filters/Filter.h`, `CcittFilter.h` and `DctFilter.h`, whose headers say they encode nothing, and
  `core/doc/TypedText.h`, which says subsetting is Stage 8's and means a thing this stage does not do.
- **`Shipped-Surface.md`** §1 and §2, and `CLAUDE.md`'s status table, re-derived at T13 (8a's close) and T20 from
  the product, none predicted here.

---

## 11. Explicitly out of scope

| Not in Stage 8 | Arrives at |
|---|---|
| **Flattening layers, and discarding hidden-layer content** (Q2 ✅) | Stage 10 |
| **Form data exported**, `FlattenForm`, and a field flattened that has no appearance (D8-11) | Stage 9 |
| **Removing sensitive content** — discarding for size is not sanitizing (D8-16) | Stage 10 |
| **Optimizing or converting many files at once**; `convert.batch`, `convert.profiles` | Stage 14 |
| **Importing Office files** — `IOfficeBridge::convertToPdf` | Stage 12 |
| **Optimizing, converting or flattening an encrypted document** | Stage 10 |
| **Keeping a signature valid in an optimized or converted copy** — it cannot be (D8-35) | not planned |
| **Colours converted to CMYK, in a PDF/X copy or an exported picture** (Q4 ✅) | not planned; needs a colour library and a decision |
| **PDF/X beyond X-1a and X-4; PDF/A-2u, 2a, 4 and every accessible level** | not planned; accessibility is out of scope (`Features.md` → *Removed from scope*) |
| **EPUB and XML export** | the roadmap's deferral |
| **Vector printing; a page copied as a vector image** (Q5 ✅) | `DW-2`, widened |
| **New scripts in typed comments and headers** (Q3 ✅) | `DW-3` |
| **Form fields with pages inserted from another file** | `DW-5`, untouched |

---

## 12. Risks inside Stage 8

| Risk | Shape | Mitigation |
|---|---|---|
| **An optimized file has lost a glyph or a mask** | A subsetter or a discard that walked pages and not patterns, appearances and forms, or that took a page not read to its end for one that shows no more | D8-6's one walker and its `complete`, `fonts-unused.pdf`'s three hidden glyphs, and **every page** of every corpus file compared, not page 1 |
| **A copy claims PDF/A and is not** | The claim written before the check, or our checker agreeing with our writer | D8-19 writes it last and only when clean; veraPDF over every claiming file |
| **Exporting freezes the reader** | A whole page rendered as one engine job | D8-20's bands, measured at T2 before any export exists — a scan's decode excepted (D8-20's last column) |
| **An exported or printed pattern has a step in it at every band** | The engine lays a tiling pattern out by what the region cuts, and nobody reads that page's patterns: an encrypted document's, or a page inserted since the file was opened | D8-20(b): the rasterizer draws the margin for every caller (guide I-11, A-17, A-120); those two kinds of page are what is left |
| **The undo history names objects that moved** | A tab moved onto a renumbered file | D8-2: it never moves (Q1 ✅) |
| **A linearized file's hints are wrong and nobody notices** | Our own reader ignores them | `qpdf --check-linearization` |
| **The modification date breaks an earlier promise** | Cases that count what a save writes | D8-9: the date only beside a real change; each amended case listed at T5, none silently loosened |
| **A 200 MB scan exhausts memory** | Source, decoded images and output all held | Images one at a time; the guide's §3.8 bound is live heap, measured |
| **Word hangs behind a dialog nobody sees** | COM automation | Its own process, a deadline, a copy in a scratch folder; P-1 confirmed before T15 |
| **The Office verdict is argued from examples** | Two engines, each better on the file somebody remembers | The scorer, the files and the rule fixed in the guide's §3.2 before either engine is run |
| **A `.docx` opens here and needs repair on another Office version** | One version on one machine | Stated as a bound; the package kept minimal and checked against its own relationships |
| **HarfBuzz meets a hostile font** | Third-party code over untrusted bytes | `fuzz_rewrite`, ASan on Linux, and a refused font left as it was |
| **Printed output is right in the preview and wrong on paper** | Preview and print computed separately; unprintable margins | One `PrintPlan` for both; M-07 — **P-3 open** |
| **Six stages of "a save writes what changed" are weakened by accident** | Options leaking into the default writer | T4's done-when: Stage 7's Save As bytes unchanged |

---

## 13. Definition of Done for Stage 8

[`Implementation-Plan.md` §2's Definition of Done](./Implementation-Plan.md#definition-of-done--every-stage-no-exceptions),
made concrete:

1. §0 answered, and T1…T20 complete; the
   [exit criteria](./Implementation-Plan.md#stage-8--save-export-and-optimize) met, as amended by the answers.
2. `cmake --build --preset x64-release --target checks` clean — four gates, **`mutation-lint` naming 45 commands**,
   the two of D8-1 added, and `layer-lint` at **15** escapes; `license-audit` green over the closure with HarfBuzz in it.
3. `ctest` green on Windows across all six targets and the `gates` preset, **on both presets**, every
   Stage 0–7 case present **by name**, each amended one listed.
4. `portable-asan` green including every Stage 8 suite in `core/`, `pdf/cos/` and `pdf/ops/`, read from the job's
   **log**; `portable-fuzz` and the soak clean on **eight** targets; `qpdf --check`, `qpdf --check-linearization` and
   **veraPDF** clean in that log.
5. **Golden suite green with every existing baseline unchanged.**
6. **A2 at Stage 8** recorded, bench and product; **R3 and O1** recorded with their figures; **Stage 2's I-06 closed**.
7. [`Stage8-SaveExport-Testing-Guide.md`](./Stage8-SaveExport-Testing-Guide.md) — written from this
   plan before the code, its automated half run green by me with **actual** output, its manual half
   walked and signed off **by you**. I do not mark a manual case.
8. No open S1 or S2 in the guide's issue log.
9. `Architecture-FileMap.md` rows flipped and §10's debt paid, in the same changes as the code.
10. `Implementation-Plan.md`'s Stage 8 status block updated to reality, deviations included.
