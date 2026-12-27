# Stage 8c — Every Script Drawn as Written · Execution Plan

> **What this document owns.** The **execution order** of Stage 8c and the **Stage-8c-local design choices** that no
> other document decides. It owns no product facts. Every stack, layering and verification fact is cross-referenced to
> its owner and never restated as a new decision:
>
> | For… | Read |
> |---|---|
> | What is deferred and why: the capability, its history, what existed on 2026-12-24 | [`Deferred-Work.md` → DW-3](./Deferred-Work.md) |
> | The capabilities: typed comments (§4.1), headers, footers and Bates (§5.7), watermarks (§5.8), imposition (§5.9), the comments summary (§4.2), the comparison report (§1.5) | [`Features.md`](./Features.md) |
> | The refusal and the five faces this stage replaces | [`Stage6-Annotations-Plan.md` §0 Q3, D6-7, D6-34](./Stage6-Annotations-Plan.md); [`Stage7-Assembly-Plan.md` §0 Q5(e)](./Stage7-Assembly-Plan.md) |
> | The subsetter, the font licence check, and how a face's bytes reach `pdf/` | [`Stage8-SaveExport-Plan.md` Q3, D8-15, D8-19](./Stage8-SaveExport-Plan.md) |
> | The code-point fallback of the summary and the comparison report | [`Stage8-SaveExport-Plan.md` D8-29, D8-30](./Stage8-SaveExport-Plan.md) |
> | The layering rule, the licence allowlist, A2, R1 | [`Tech-Stack-Plan.md` §3.3, §4.2, §8.2, §10](./Tech-Stack-Plan.md) |
> | How Stage 8c is verified | [`Stage8c-Scripts-Testing-Guide.md`](./Stage8c-Scripts-Testing-Guide.md) — written from this plan, **before** the code |
>
> **Status:** ✅ **SIGNED OFF by the user 2026-12-25** — T1 … T9 done 2026-12-24 … 2026-12-25, every item of
> [`Stage8c-Scripts-Testing-Guide.md`](./Stage8c-Scripts-Testing-Guide.md) §9 met (that guide's I-06, S3, open then -- fixed 2026-12-27, D8c-5 (h), and closed by the user the same day), and
> `DW-3` closed in `Deferred-Work.md` (§8's last row). **Written 2026-12-24, before any Stage 8c code.** §0's four
> questions were put to the user as a proposal the same day and **approved as proposed** (*"Approve and commit, and then
> start the fix"*), so this is the plan. Stage 8b's sign-off is still owed and is not this stage's: Stage 8c touches no
> Stage 8b case's code path but the comments summary's (T8), and a 8b walk (M-09) that meets T8's change reads the newer
> behaviour.

---

## 0. Decisions this stage needed from you before T1 — four, all answered 2026-12-24

| # | Question | Answer (✅ approved as proposed, 2026-12-24) |
|---|---|---|
| **Q1** | Where do the fonts come from? (a) the faces Windows installs, or (b) Noto, bundled | **(a) Windows' own faces** — no larger installer. Every candidate measured 2026-12-24 (fontTools 4.61.1 over `C:\Windows\Fonts`) carries `OS/2.fsType` **0x0008, editable embedding**, which permits embedding a subset. **A small set of OFL-1.1 faces is kept under `tests/`** for the Linux suites, which have no Windows fonts — a TEST's faces, never the product's (as Stage 8 T11's `fonts-liberation`) |
| **Q2** | Chinese, Japanese and Korean: keep the four non-embedded Adobe collections, or embed subsets too? | **Embed them too — one path for every script.** Acrobat without Adobe's optional font pack draws none of today's CJK typed comments (`Stage6-Annotations-Testing-Guide.md` I-47, accepted then); an embedded subset draws everywhere |
| **Q3** | Right-to-left ordering and line breaking for scripts without spaces: ICU, or a first-party bidi algorithm? | **ICU** — already on the licence allowlist (`tools/license-audit/spdx-map.json`'s `icu` row) and declared by `vcpkg.json`'s `shaping` feature, which no preset has turned on (`Stage5-TextSearch-Plan.md` D5-5) |
| **Q4** | Where does the work live? | **Its own plan and testing guide, written before the code** — this file and [`Stage8c-Scripts-Testing-Guide.md`](./Stage8c-Scripts-Testing-Guide.md) — taking `DW-3` by the register's rule 2. Named *8c* after Stage 8a and 8b; its labels are its own (**Stage 8c T*n***, **D8c-*n***, **Stage 8c guide A-*nn***), never Stage 8's |

---

## 1. What Stage 8c is actually for

Today RawPage draws text it writes into a PDF — a typed comment's appearance, a header, a footer, a watermark, a Bates
number, a table-of-contents page, an imposition label, the comments summary, the comparison report — in **five faces
that are never embedded**: base-14 Helvetica for Windows-1252's characters and the four Adobe CJK collections. Every
other character is **refused at input by name** (typed comments, Stage 7's drawn text) or **drawn as its code point,
`‹U+0416›`** (the summary and the report). A reviewer writing in Russian, Greek, Hebrew, Arabic, Hindi or Thai cannot
leave a comment; a summary of their comments shows numbers.

Stage 8c makes every one of those surfaces draw **any character a face on this machine covers, as written**: shaped
(Arabic joins, Devanagari forms its conjuncts), in right-to-left order where the text is, broken into lines where the
script allows, and **embedded as a subset** so every reader draws it the same — and so its text can be searched and
copied back out. The refusal and the code-point fallback remain, narrowed to characters **no installed face covers**.

What a person sees afterwards: a comment typed in any of the scripts §3.2's table lists appears as typed, in Acrobat,
Firefox and SumatraPDF as in RawPage; the summary of a multilingual review reads as the review; a header in Cyrillic is
a header.

---

## 2. Inherited ledger — what exists on 2026-12-24

| Piece | Where | What Stage 8c does with it |
|---|---|---|
| `layoutTypedText` — the ONE layout every surface uses (typed comments, stamps, headers and footers, watermarks, Bates, the report pages, imposition labels) | `core/doc/TypedText` (S6 T7, D6-7, D6-34) | Becomes the shaped layout's front door (D8c-4); its WinAnsi half is unchanged |
| `firstRefusedCharacter`, `describeCharacter`, `error.edit.typedCharacterRefused` | `core/doc/TypedText` | Narrowed to characters no face covers (D8c-8) |
| The code-point fallback, counted on the first sheet and the status bar | `core/doc/Report` (S8 T17, D8-29) | Narrowed the same way (T8) |
| Five emitters of `TypedRun`s — appearances, decorations, imposition labels, report pages, dynamic stamps | `pdf/ops/AppearanceStreamBuilder`, `DecorationOps`, `ImpositionOps`, `ReportBuilder` | Brought under one emitter first, unchanged (T5), then given embedded runs |
| `FontSubsetter` — HarfBuzz's subsetter, glyph ids kept; `OS/2.fsType` checked | `pdf/ops/FontSubsetter` (S8 T8, D8-15) | Cuts each embedded face (D8c-5) |
| A face's BYTES from the platform, through the backend | `core::EngineFontSource`, `pdf/render/FontResolverBridge` → `platform::IFontResolver` (S2 T16, S8 T11) | The source `core::FaceLibrary` is filled from (D8c-3) |
| HarfBuzz, linked PRIVATE into `rawpage_ops`, no default features | `vcpkg.json` `subsetting`; `pdf/ops/CMakeLists.txt` | Its shaper also linked into `rawpage_core` (D8c-4) |
| ICU, declared, never built | `vcpkg.json` `shaping`; `spdx-map.json` `icu` | Built and linked PRIVATE into `rawpage_core` (P-1, T1) |
| `CjkCoverage.inc` and its generator | `core/doc/`, `tools/cjk-coverage/` | ~~Retired by T6 when CJK goes embedded (Q2); kept as a ⤵ breadcrumb~~ **Kept, not retired (found at T9, 2026-12-25):** D8c-4 (g) made `Embedded` fall back to Stage 6's faces where no faces are lent -- a host that lends none, the portable suites, every case that lends none -- and this table is that path's CJK coverage; every product caller asks for `Embedded` with faces lent, so the table no longer decides what the product draws |

---

## 3. Stage-8c-local decisions

### 3.1 What changes and what does not

| # | Decision |
|---|---|
| **D8c-1** | **A character Windows-1252 holds stays in base-14 Helvetica, not embedded, exactly as today.** Only characters outside it take an embedded face. So every existing output of Latin text — every golden baseline, every byte-compared corpus result — is unchanged, and a Latin-only comment costs no font program. A line mixing Latin and another script switches faces per run, as a CJK line does today. ***Made exact at T3 (2026-12-24):*** *decided per grapheme CLUSTER — a cluster is Helvetica when every character of it is in Windows-1252, so a combining mark outside it takes its letter into the embedded face (`café` with U+0301), and the rule holds wherever the cluster sits: in `Цена: 25 €`, `: 25 €` is Helvetica. A Helvetica character at an odd bidi level with a mirrored form is drawn as that form (UAX #9 L4: `(` in right-to-left text as `)`) — no shaper does it for a run it does not shape* |
| **D8c-2** | **An appearance or a page already written is never rewritten by this stage.** A comment written before 8c keeps its appearance until something regenerates it (an edit, a move, a restyle), which then goes through the new path. No migration pass |

### 3.2 Which face draws a character

| # | Decision |
|---|---|
| **D8c-3** | **Faces reach `core/` as BYTES through one `core::FaceLibrary`**: a cache, one load per face per process, filled by a source the composition root builds from the backend's `EngineFontSource` (the same path Stage 8 T11 embeds a missing font by). `core/` never names a platform font API; the Linux suites hand it a stand-in reading `tests/fonts/` (Q1). A face whose `fsType` forbids embedding or subsetting is treated as absent. ***Amended at T2 (2026-12-24), from the measurement:*** *a family is asked EXACTLY (`FontFaceRequest::exactFamily`) — the resolver's substitute for an absent family is no answer, or the walk would end on a face that draws nothing of the script; and the library keeps each face's `cmap`, but its BYTES only once something is drawn in it (asked of the source a second time, then kept). A character no face draws sends the walk through all fifteen families — the CJK collections 13 to 21 MB each (A-05) — and kept whole one typed emoji would hold them all for the life of the process* |
| **D8c-3a** | **The face TABLE — script → ordered families — is a `core/` rule** (convention 11: the host lends bytes, never the choice). From the 2026-12-24 measurement: Latin beyond 1252, Greek, Cyrillic, Armenian, Georgian, Hebrew, Arabic, Vietnamese → **Segoe UI**, then Arial, Tahoma, Sylfaen; Devanagari, Bengali, Gurmukhi, Gujarati, Oriya, Tamil, Telugu, Kannada, Malayalam, Sinhala → **Nirmala UI**; Thai, Lao, Khmer → **Leelawadee UI**, then Tahoma (Thai); Ethiopic → **Ebrima**; Myanmar → **Myanmar Text**; Tibetan → **Microsoft Himalaya**; Han, kana and Hangul by D6-34's language rule, kept → Simplified **Microsoft YaHei**, Traditional **Microsoft JhengHei**, Japanese **Yu Gothic**, then Meiryo, Korean **Malgun Gothic**; symbols → **Segoe UI Symbol**. **Each character is checked against the chosen face's own `cmap`**; one it lacks goes down the list, then to every face in the table; none covers it → D8c-8. Common and inherited characters (digits, punctuation, combining marks) take the face of the run they sit in. ***Amended at T2 (2026-12-24):*** *the last-resort walk puts Segoe UI Symbol straight after the four Western families — in table order a check mark in a Latin comment (U+2714) was drawn by Meiryo, after four CJK collections were read to reach it; and Common and Inherited runs have their own list, Segoe UI, Segoe UI Symbol, Arial, Tahoma, Sylfaen. Measured the same day: every first family is installed here with `fsType` 8; Segoe UI covers every letter of its seven scripts that Arial, Tahoma or Sylfaen does; Segoe UI Symbol draws U+1F600, so the character in no face is U+1F970* |

### 3.3 Shaping, order and lines

| # | Decision |
|---|---|
| **D8c-4** | **`layoutTypedText` itemizes, orders, shapes and breaks — in `core/`, through ICU and HarfBuzz, both PRIVATE to `rawpage_core`** (the allowlist `Tech-Stack-Plan.md` §4.2 names): ICU's bidi (`ubidi`) gives each character its level, the paragraph's direction from its first strong character (UAX #9 P2–P3); runs are split by script (`uscript`), level and face; **HarfBuzz shapes each run** (script, direction and language set), giving glyphs, advances and clusters; ICU's line-break iterator (UAX #14) gives where a line may break — which is how Thai breaks without spaces; lines are broken on the logical text and **each line reordered for display** (UAX #9 L1–L2). A WinAnsi run keeps Helvetica's widths, unshaped and unkerned, as today (D8c-1). ***Amended at T3 (2026-12-24):*** *the four steps are `core/text/TextShaper`, which `layoutTypedText` calls from T6, one paragraph at a time. (a) A Common or Inherited character takes the script before it, except at the paragraph's start and from an opening bracket on, where it takes the script after it, and a closing bracket its partner's (ICU's paired-bracket property). (b) A face is chosen per grapheme cluster (`ScriptFaces::faceFor` over the whole cluster). (c) **Where a line may break is Stage 6's rule wherever Stage 6 could lay text out — after spaces, around each CJK character — and UAX #14 only INSIDE Thai, Lao, Khmer and Myanmar**: UAX #14 everywhere breaks after a hyphen and refuses a break before `。`, which would move lines Stage 6 laid out (A-12 holds the two equal). (d) Each line is shaped again on its own text, so nothing joins across a break, with the whole line as HarfBuzz's context; language is set for Han only. (e) ICU's levels for unidirectional text are its documented shortcut, every level the paragraph's — which reorders identically (A-09)* ***Amended at T6 (2026-12-24):*** *(f) **the faces are LENT**: one `core::text::FaceLibrary` per process, which the composition root installs with `core::setTypedTextFaces` and removes before it is destroyed. A caller asks for `TypedFaces::Embedded` — the fitting, the appearance builder, the editor, the overlay, the dynamic stamp — or `Standard`, Stage 6's five faces. (g) **With NO library lent, Embedded is Standard**: Stage 6's faces, the four predefined collections, its refusals. Measured at T6: refusing CJK there instead turned every Stage 6 case of typed CJK red for a host the product never is; A-18 holds those cases to T5's bytes, A-22 the product's path with faces lent* |
| **D8c-4a** | **A run's layout is a list of positioned GLYPHS with their clusters, not a string**, and that is what the emitter writes. The old `TypedRun::text` stays for the WinAnsi runs |

### 3.4 What is written into the file

| # | Decision |
|---|---|
| **D8c-5** | **One embedded font is a Type0 font, `/Encoding /Identity-H`, over a `CIDFontType2` with `/CIDToGIDMap /Identity`**: its `FontFile2` the face cut by `FontSubsetter` to the glyphs shown, glyph ids kept; `/W` from the face's `hmtx` for those glyphs; a descriptor from `head`, `hhea` and `OS/2`; a six-letter subset tag. **Text comes back out** through a `/ToUnicode` mapping each glyph to its cluster's characters, and — where a glyph cannot carry its text alone (one cluster drawn by several glyphs, or a right-to-left run, whose glyphs are drawn in visual order) — a marked-content `/Span` with `/ActualText` around the run, holding the run's characters in logical order. ***Amended at T4 (2026-12-24):*** *(a) **a LINE displayed out of its logical order is wrapped WHOLE** in one `/ActualText`, its runs then not wrapped: PDFium extracts runs in the order they are drawn, and read `مرحبا بالعالم ع Ali said: مرحبا` as `مرحبا: Ali saidمرحبا بالعالم ع` with each run wrapped alone (A-14). The line's emitter applies it (`TypedTextWriter`, T5); `EmbeddedFontWriter` says when. (b) A run is also wrapped where a glyph's `/ToUnicode` entry, set by its first use, differs from what it carries here. (c) The cut keeps the components of a composite glyph shown, as it must, so "glyphs shown and `.notdef`" is those and their components (A-15, A-17). (d) A face with no `glyf` is refused (`error.font.refused`, context `cff`): no face of D8c-3a's table is one. (e) How a run is shown in the font — one `TJ` array in the shaper's order, numbers putting each glyph at HarfBuzz's offset and the pen at its advance, a text rise (`Ts`) for a y offset — is `EmbeddedFont::show`'s* ***Amended at T6 (2026-12-24):*** *(f) **the cut keeps outlines and metrics only** — no `cmap`, no names, no layout, vertical, bitmap or colour tables (`FontProgram::Keep::Outlines`): the code is the glyph, and ISO 32000-1 9.9 names what a reader uses then. Stage 8's optimizer keeps its own cut (`Keep::ForReaders`). (g) **The face is read in place**, its bytes shared with the library, not copied. Both measured by A-25: a keystroke in a 200-character Japanese comment was p95 25.4 ms, 12 ms of it compressing Yu Gothic's 313 KB cut (its `cmap` whole) and most of the rest copying the face; after, every script p95 ≤ 2 ms and Yu Gothic's cut 37 KB* ***Amended 2026-12-27 (Stage 8c guide I-06; the rule the user's after M-02's re-walk):*** *(h) **a left-to-right run of a script written without spaces (Thai, Lao, Khmer, Myanmar) wraps only the CLUSTERS that need it** -- one drawn by several glyphs, or a glyph whose mapping an earlier use set otherwise -- each in its own span, the rest of the run read through `/ToUnicode`; **any other script's run is wrapped whole**, as are a right-to-left run and (a)'s line. Read in Acrobat's search, in a file that does not say it is tagged: a Thai line wrapped whole (it is one run) gives no word inside it, wrapped by cluster (Edge's shape) every word read; a Hindi run wrapped whole gives its words, wrapped by cluster none -- nor in Edge's file. Only Thai and Devanagari were read. (i) A use that fills a mapping an earlier use left EMPTY is not a mismatch: `น้ำ` draws half of SARA AM with า's glyph. A-16* |
| **D8c-6** | **A font object serves one appearance stream, or one operation's pages** — an annotation's appearance carries its own subsets, so an edit never rewrites another annotation's font and undo stays the appearance's own; a header, a watermark, a Bates run or a report shares one object per face across the pages it writes. Merging subsets across annotations is a Save As or optimize matter and is not this stage's (§11). T9 measures what it costs. **As built at T7 (2026-12-25):** the sink gives each header, footer or Bates run ONE writer a compose (`MutationSinkImpl::composedText`), handed every page's lines of it before its fonts are written; an imposition, a contents page and a report have one writer for the operation. **Found while planting**: a page number is drawn in Helvetica (D8c-1), so a header whose script text is the same on every page has the same subset on every page and is written once by its digest whatever writes it -- a writer per page is visible only where the script text differs by page, which Stage 8c guide A-27 makes with Cyrillic page labels |
| **D8c-7** | **A free text's `/DA` names the resource of its primary face** — embedded or `Helv` — and that resource is in its appearance's own `/Resources`. It is **not** added to `/AcroForm /DR`: a free text is not a field. Whether a reader that regenerates a free text from `/DA` (Acrobat, on edit) finds the face is measured at M-01, not assumed (§12) ***Amended at T6 (2026-12-24):*** *the embedded face's resource is `RP` and its family's letters and digits (`RPSegoeUI`, `RPMicrosoftYaHei`; `core::embeddedFontResource`), and the language of Han comes back from the family (`hanOfFamily`), so a redraw keeps its forms. A comment whose `/DA` names a predefined collection (Stage 6's `/STSong`), when redrawn through the new path, names the embedded face and the old font is not written* |

### 3.5 What is still refused, and what is out

| # | Decision |
|---|---|
| **D8c-8** | **The refusal and the code-point fallback remain, for a character no face on this machine covers** — typed input refuses it by name, the summary and the report show `‹U+…›` and count it, a decoration refuses as today. Emoji are among them: colour faces (Segoe UI Emoji) are not in the table. **As built at T8 (2026-12-25):** `drawableText` asks the whole text first and goes character by character only where something is refused; `reportLines` gives a shaped line back as its paragraph's text in LOGICAL order -- its runs, joined, are in display order, and a right-to-left line laid out again from them reads backwards (T8's planted control turned Stage 8c guide A-31 red on exactly that) |
| **D8c-9** | **The comment editor accepts what the layout can draw.** It is Qt's text editing, which already displays and edits right-to-left and complex text; the editor's own refusal calls the narrowed check. Nothing else in `ui/` changes |

---

## 4. File manifest

| File | Status | What |
|---|---|---|
| `core/text/FaceLibrary.{h,cpp}` | **new** | D8c-3: faces as bytes, cached, from a source the host supplies; `fsType` read |
| `core/text/ScriptFaces.{h,cpp}` | **new** | D8c-3a: the table, and per-character coverage against a face's `cmap` |
| `core/text/TextShaper.{h,cpp}` | **new** | D8c-4: itemize, bidi, shape, line-break opportunities — ICU and HarfBuzz PRIVATE |
| `core/doc/TypedText.{h,cpp}` | changed | `layoutTypedText` through the shaper; the glyph runs; the narrowed refusal |
| `core/doc/CjkCoverage.inc`, `tools/cjk-coverage/` | ~~⤵ at T6~~ ✅ kept | **Kept, not retired (found at T9, 2026-12-25):** D8c-4 (g) made `Embedded` fall back to Stage 6's faces where no faces are lent -- a host that lends none, the portable suites, every case that lends none -- and this table is that path's CJK coverage; every product caller asks for `Embedded` with faces lent, so the table no longer decides what the product draws |
| `pdf/ops/EmbeddedFontWriter.{h,cpp}` | **new** | D8c-5: the Type0 font, its subset, `/W`, `/ToUnicode` |
| `pdf/ops/TypedTextWriter.{h,cpp}` | **new** | The ONE emitter of laid-out text into content and resources, `/ActualText` included — the five writers call it. *T5: eight emitters in those five files — a free text, a dynamic stamp, a redaction's overlay, a header and footer (and Bates), a watermark, an imposition label, a report sheet, the table-of-contents page (`ObjectGraphCopier`)* |
| `pdf/ops/AppearanceStreamBuilder`, `DecorationOps`, `ImpositionOps`, `ReportBuilder` | changed | Through `TypedTextWriter` (T5) |
| `core/doc/Report.cpp`, `core/doc/CommentSummary.cpp`, `core/text/ComparisonReport.cpp` | changed | The narrowed fallback (T8) |
| `app/CompositionRoot.cpp` | changed | Builds `FaceLibrary`'s source from the backend |
| `core/backend.h`, `pdf/DocumentBackendImpl.{h,cpp}`, `core/doc/Rewrite.h`, `app/Services.h` | changed (T2) | `IDocumentBackend::fontSource` (an empty default for every double); `FontFaceRequest::exactFamily`, a substitute refused; `Services::faces`, one library per process |
| `tests/support/TestFaces.h`, `tests/unit/tst_facelibrary.cpp`, `tests/render/tst_scriptfaces.cpp` | **new** (T2) | The stand-in source over `tests/fonts/`; the portable cases (A-06, A-07, A-08, the reader); the table on this machine (A-05, A-06) |
| `tests/fonts/` — the faces, `make-test-fonts.py`, `samples.txt`, `README.md` (their provenance), `OFL.txt` | **new** | Q1's OFL faces for the Linux suites. Their provenance is the folder's own `README.md`, not `corpus/PROVENANCE.md`, which records what the corpus generators make (T1, 2026-12-24) |
| `tests/fuzz/fuzz_text_shaper.cpp` | **new** | The shaper under libFuzzer — the ninth target; its body `tests/fuzz/TextShaperFuzzBody.h`, replayed by `tst_textshaper` (T3) |
| `tests/unit/tst_textshaper.cpp`, `tests/unicode/` (UAX #9's `BidiCharacterTest.txt` as ICU 78.3 ships it, the shaper's seeds, `record-hb-shape.py`), `tests/render/tst_embeddedfont.cpp` | **new** (T3, T4) | The shaper's portable cases (A-09 … A-13); the embedded font drawn and read back over this machine's faces (A-14 … A-17) |
| `vcpkg.json`, `CMakePresets.json`, `ci.yml`, `fuzz-soak.yml` | changed | `shaping` on in every preset; the caches; the target count |

---

## 5. Component design

### 5.1 One comment typed in Arabic and English, as it will run

1. The editor hands `Ali said: مرحبا بالعالم` to `layoutTypedText` (size 12, wrap 180 pt).
2. ICU bidi: paragraph LTR (first strong character `A`); the Arabic run at level 1.
3. Itemize: `Ali said: ` — Latin, WinAnsi → a Helvetica run (D8c-1); `مرحبا بالعالم` — Arabic → Segoe UI (D8c-3a), its `cmap` holds every character.
4. HarfBuzz shapes the Arabic run RTL with Segoe UI's bytes: joined forms, glyphs in visual order, clusters back to the characters.
5. Line breaks (UAX #14) on the logical text; the line fits; L2 reorders it — the Arabic glyphs right to left within the run.
6. `TypedTextWriter` writes `/Helv` and a Type0 `/F1` into the appearance's resources; `EmbeddedFontWriter` cuts Segoe UI to the run's glyphs, writes `/W` and `/ToUnicode`; the Arabic run is wrapped in `/Span << /ActualText (…) >> BDC … EMC`.
7. PDFium draws it, and its text extraction gives back the characters typed (guide A-cases).

### 5.2 Test targets after Stage 8c

No new target. `core/text/`'s cases join `rawpage_tests` (portable, built on Linux with `tests/fonts/`); the engine
read-backs join `rawpage_render_tests`, against Windows' faces; the editor's join `rawpage_ui_tests`.

---

## 6. Task breakdown

Ordering is risk-first: **ICU must build under the pinned toolchain before anything rests on it (T1)**; the emitter is
unified with **no change of output** (T5) before any surface takes the new path.

| # | Task | Depends on | Content | Done when |
|---|---|---|---|---|
| **T1** | **ICU in the tree, and the test faces** (Q3, Q1) | §0 | `shaping` on in every preset, HarfBuzz with no FreeType; ICU's licence row re-read against the port's own SPDX; CI caches; `tests/fonts/` with OFL faces covering §3.2's scripts, their provenance in the folder's `README.md` | P-1 met on both presets and on Linux; `license-audit` green over the closure with ICU in it; `objdump -p` names ICU's DLLs beside the product — **read at T6**, the first task whose PRODUCT code calls ICU (T1's deviation, moved again at T2: this GCC writes no import for a library nothing references, and T2's caller, `ScriptFaces`, is linked by the tests alone until the layout of typed text calls it) |
| **T2** | **Faces: the library and the table** | T1 | `FaceLibrary`, `ScriptFaces`; the composition root's source | Every script of §3.2 finds its face on this machine; a character in none is named; `fsType` refusing embedding is absent (planted) |
| **T3** | **The shaper** | T2 | `TextShaper`: bidi, itemize, shape, break | UAX #9's `BidiCharacterTest.txt` cases pass (the levels and the order); known shapings (Arabic joining, a Devanagari conjunct, Thai breaks) equal HarfBuzz's own `hb-shape`; `fuzz_text_shaper` clean |
| **T4** | **The embedded font** | T2 | `EmbeddedFontWriter` | For every script: PDFium draws non-empty glyphs and extracts the characters written; `qpdf --check` clean; a glyph missing from the subset is caught (planted) |
| **T5** | **One emitter, nothing changed** | — | `TypedTextWriter`; the five writers through it | **Every prior case green and every golden baseline unchanged**; the content streams byte-identical to before on the corpus's decorated, annotated and report fixtures |
| **T6** | **Typed comments in every script** | T3, T4, T5 | `layoutTypedText` shaped; the refusal narrowed; CJK embedded (Q2); the editor | A comment in each script written, drawn and read back; Stage 6's typed-text cases amended where Q2 changed their expectation, each listed; the edit's cost read (§8) |
| **T7** | **Drawn text in every script** | T6 | Headers, footers, watermarks, Bates, the table-of-contents page, imposition labels | Each in each script, drawn and read back; one font object per face per operation |
| **T8** | **The summary and the report** | T6 | The narrowed fallback | A summary of a review in every script shows its text; `‹U+…›` only for a character no face covers (an emoji, planted) |
| **T9** | **The re-measurement, the census, CI, lockstep** — closes 8c's tasks | T1 … T8 | §8's readings; the size census; CI and the soak over nine fuzz targets; §10's documents | Every guide case carries its result; CI green on every job |

---

## 7. Blocking preconditions — setup checklist

| # | Precondition | Why | State |
|---|---|---|---|
| **P-1** | **ICU builds under the pinned toolchain** (Qt's MinGW GCC 13.1.0, `x64-mingw-dynamic`) and on `x64-linux` — owner: **me** | Q3 rests on it; `cmake/toolchain-mingw.cmake` fails a mismatched compiler, so vcpkg must build ICU with this one | 🟡 **Met on Windows 2026-12-24** (T1): vcpkg built ICU 78.3 with `C:/Qt/Tools/mingw1310_64` GCC 13.1.0 (its `cmake-get-vars` log), debug and release, about six minutes; FindICU 78.3 found `uc` and `data`. **On `x64-linux` owed to CI's `portable-asan` job** (Stage 8c guide A-04) — the port runs ICU's shipped `configure`, no `autoreconf`, so no system autotools are asked for |
| **P-2** | **Acrobat, Firefox and SumatraPDF** — owner: **you** | M-01 … M-03: whether other readers draw, copy and regenerate what we embed | ✅ Acrobat 26.3.22110 and Firefox 161.0 as Stage 8's P-2; SumatraPDF as Stage 6's M-06 |
| **P-3** | **Windows' faces of §3.2 installed** | D8c-3a | ✅ Measured 2026-12-24 — each found under `C:\Windows\Fonts`, each `fsType` 0x0008 |
| **P-4** | **Text of yours in scripts you read** — owner: **you**, optional | Whether the result reads as the language, which no assertion judges | ⚪ Optional; Chinese at least, in `tests\manual\` |

---

## 8. Verdict ledger — what Stage 8c owes

| Owed | Bound | Read at |
|---|---|---|
| **A typed comment's cost** | A keystroke's appearance rebuilt in ≤ **20 ms** p95 for a 200-character comment in each script, against today's Helvetica figure read the same way; edit-to-pixels is `DW-4`'s and is read, not graded | T6, T9 |
| **Size** | The bytes an embedded subset adds per comment and per decorated page, by script — reported, with the largest named | T9 |
| **R1** (`Tech-Stack-Plan.md` §10, Write mode's reflow) | Not closed: this stage builds the shaping and bidi Write mode will need, and records what it does not (justification, vertical text, editing in the page) | T9 |
| **DW-3** | Marked **done** in `Deferred-Work.md` with the commit, or what remains named | T9 |

---

## 9. CI changes

- **Every job that builds `core/`** builds ICU and HarfBuzz from vcpkg: the first run after T1 is long, and the
  caches' keys change. The Linux jobs install nothing new from apt (vcpkg builds both).
- **`portable-fuzz` and the soak gain `fuzz_text_shaper`: nine targets**, and the count assertion (Stage 3 guide A-83)
  moves with them.
- The Linux suites run `core/text/`'s cases against `tests/fonts/` only.

---

## 10. Lockstep debt this stage creates

| Document | What changes |
|---|---|
| `Deferred-Work.md` | `DW-3` **taken by Stage 8c** (this change); done or narrowed at T9 |
| `Implementation-Plan.md` | §4 gains Stage 8c's block (this change), its rows as tasks finish; §5's guide schedule |
| `Architecture-FileMap.md` | §4's new files as rows, flipped as built; `TypedText`, the five writers, `CjkCoverage.inc` ⤵ |
| `Tech-Stack-Plan.md` | §6: ICU and HarfBuzz's shaper linked into `core/`; §10 R1's note |
| `Features.md` | §4.1 and Stage 7's surfaces: any script a face covers |
| `Shipped-Surface.md` | §1 and §2: what is drawn and what is still refused |
| `Stage6-Annotations-Testing-Guide.md`, `Stage7-Assembly-Testing-Guide.md`, `Stage8-SaveExport-Testing-Guide.md` | Each case whose expectation changes is amended in place and listed in Stage 8c's guide (A-cases that assert a refusal now drawn) |
| `README.md`, `CLAUDE.md` | The index line; the status table |

---

## 11. Explicitly out of scope

- **Vertical writing** in typed text; **justification**; **a person choosing a font, a weight or a slant** for typed
  text (`/RC` rich text stays unwritten).
- **Colour fonts and emoji** (D8c-8).
- **Merging subsets across annotations**, and re-cutting a document's embedded subsets on Save As.
- **Reading text back in** — the import direction (Write mode, R1) is Stage 13's.
- Scripts no face of §3.2 covers — they stay refused by name.

---

## 12. Risks inside Stage 8c

| Risk | What would show it | If it happens |
|---|---|---|
| ICU does not build under the pinned GCC 13.1 / msvcrt | P-1 | Q3 back to you: a first-party bidi and break (UAX #9, #14) |
| A reader regenerates a free text from `/DA` and cannot find the embedded face | M-01, editing a comment in Acrobat | Record the reader's behaviour; decide with you whether `/DR` gets the face |
| PDFium or a reader mishandles a glyph-id-kept TrueType subset in a CIDFontType2 | T4's read-backs; M-01 in three readers | Write the subset without kept ids (a `/CIDToGIDMap` stream) |
| `/ActualText` around right-to-left runs is not honoured by a reader's copy | M-02, copy and paste out of each reader | Record per reader; the text is still searchable in RawPage |
| Windows updates change a face, so the bytes of a file differ between machines | Any case comparing bytes | No case hashes an embedded font's bytes; cases read text and pixels back |
| HarfBuzz and ICU raise `core/`'s build and binary size | T1's `objdump -p` and sizes | Recorded; both are PRIVATE, no header names them |

---

## 13. Definition of Done for Stage 8c

1. §0 answered (✅ 2026-12-24) and T1 … T9 complete.
2. `checks` clean — four gates; `license-audit` green over the closure with ICU in it.
3. `ctest` green on Windows across all six targets and the `gates` preset, **on both presets**, every prior case present
   **by name**, each amended one listed.
4. `portable-asan` green including `core/text/`'s new suites; `portable-fuzz` and the soak clean on **nine** targets.
5. **Golden suite green with every existing baseline unchanged** (D8c-1).
6. §8's readings recorded; `DW-3` closed or narrowed in `Deferred-Work.md`.
7. [`Stage8c-Scripts-Testing-Guide.md`](./Stage8c-Scripts-Testing-Guide.md) — written from this plan before the code,
   its automated half run green by me with **actual** output, its manual half walked and signed off **by you**.
8. No open S1 or S2 in its issue log.
9. `Architecture-FileMap.md` and `Implementation-Plan.md` updated in the same changes as the code.
