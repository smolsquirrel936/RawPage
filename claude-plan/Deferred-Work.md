# RawPage — Deferred Work Register

**Work that a stage deliberately did not do, and that no later stage's plan has yet taken in.** Created
2026-09-27, when `Stage4-ViewingSurface-Testing-Guide.md` §8's **I-07** was found to name Stage 8 as its
owner while Stage 8's plan in [`Implementation-Plan.md`](./Implementation-Plan.md) §4 said nothing about
it. A deferral that only the deferring stage records is a sentence nobody downstream reads
(`CLAUDE.md` → *How to write it*, rule 4) — this file is where such an item waits, visibly, until a stage
takes it.

## What this file owns, and what it does not

| Owns | Does not own |
|---|---|
| Each deferred item's **state of ownership**: *unassigned*, or *taken by Stage N* with where | **What the capability is** — `Features.md`, which keeps the line in scope |
| **What exists today** and **what is absent**, as facts checked on a named date | **The defect or finding itself** — the raising stage's guide §8 (`I-nn`) keeps the mechanism and the history |
| Why it was deferred, in one paragraph | **How it will be built** — a repair written by someone who did not build it is a guess (rule 4); the stage that takes it decides |
| | **Anything removed from scope** — `Features.md` → *Removed from scope* is that record |

## The rules

1. **An entry is added when a stage defers work and no later stage's plan names it.** A deferral that
   a later stage's plan *already* lists does not belong here — that plan is its owner.
2. **An entry leaves *unassigned* only when a stage's plan takes it in** — its §4 block in
   `Implementation-Plan.md` or its `Stage<N>-*-Plan.md` — and the entry then records **which stage and
   where**. When that stage builds it, the entry records the commit or the task, and is marked done.
3. **Rows are never deleted.** A finished or withdrawn entry keeps its row with its outcome, as a
   `⤵` breadcrumb does in `Architecture-FileMap.md`.
4. **Labels are `DW-n`**, numbered in order and never reused. Cite one as *`DW-1` (`Deferred-Work.md`)*
   on first use, per `CLAUDE.md` → *Citing a label*.
5. **Re-check the *What exists* column before relying on it** — it is dated because code moves.

## Register

| # | Item | Raised by | State | Owner |
|---|---|---|---|---|
| **DW-1** | **Substitute page colours** — the second half of `Features.md` §1.2's *"invert / substitute page colors for high-contrast reading"* | `Stage4-ViewingSurface-Testing-Guide.md` §8 **I-07** (S4), Stage 4 T8, 2026-09-21 | ⚪ **Deferred** by the user, 2026-09-27 | **Unassigned** — no stage's plan names it |
| **DW-2** | **Page content as VECTORS for Windows** — a vector snapshot: `Features.md` §8's `S` (*"copy a dragged region as an image"*) as a vector metafile that stays sharp when scaled, rather than a bitmap; **and, since 2026-12-03, §2.5's *copy a page as a vector image*, and printing a page as vectors rather than pixels** (`Stage8-SaveExport-Plan.md` §0 **Q5**) | `Stage5-TextSearch-Plan.md` §0 **Q3** and **D5-10**, written 2026-09-29 before any Stage 5 code | ⚪ **Deferred** by the user, 2026-09-29 (option B of three); **widened** by the user, 2026-12-03 | **Unassigned** — no stage's plan names it |
| **DW-3** | **Typed comments in scripts outside WinAnsi and the four CJK collections** — `Features.md` §4.1's text box, callout, typewriter and dynamic stamp showing Cyrillic, Greek, Hebrew, Arabic, Thai, Devanagari and every other script a font must be embedded for — **and, since 2026-10-29, the text Stage 7 draws on pages**: headers, footers, watermarks, Bates prefixes and suffixes, the table-of-contents page (`Stage7-Assembly-Plan.md` §0 **Q5(e)**) — **and, since 2026-12-24, the comments summary's text** (`Stage8-SaveExport-Plan.md` **D8-29**), drawn as the reviewer wrote it rather than as code points | `Stage6-Annotations-Plan.md` §0 **Q3** and **D6-7**, written 2026-10-04 before any Stage 6 code | ⚪ **Deferred** by the user, 2026-10-04 (Q3 approved as proposed); **widened** by the user, 2026-12-24 (Stage 8's M-09); **taken** 2026-12-24; **built** 2026-12-25 (Stage 8c T1 … T9); ✅ **Done — closed 2026-12-25 at Stage 8c's sign-off by the user** | **Stage 8c** — [`Stage8c-Scripts-Plan.md`](./Stage8c-Scripts-Plan.md), the whole entry (the user's *"the full DW-3"*) |
| **DW-4** | **An annotation burst inside A2's frame budget** -- `Stage6-Annotations-Testing-Guide.md` §3.1's scale for *A2 at Stage 6*, which neither T4's bench nor T15's product reading met | `Stage6-Annotations-Plan.md` **D6-24**, Stage 6 T4 (2026-10-05) and T15 (guide **A-104**), 2026-10-20 | ⚪ **Deferred** by the user, 2026-10-20 (the first of three options); **split 2026-10-29** | **Cause (2), the show step: taken by Stage 7** -- `Stage7-Assembly-Plan.md` §0 **Q4**, task **T4** (approved by the user 2026-10-29); **BUILT at T4, 2026-10-31** (D7-26, D7-27), its verdict -- `Stage7-Assembly-Testing-Guide.md` §3.7 -- read at T5 and T11 by the user's choice -- **both halves NOT TAKEN**: T5's (2026-10-31: +20.9 … +23.8 ms after ~3,600 copied objects) and T11's (2026-11-10: a bookmark rename +16.8 … +18.5 ms), one cause, the inserted pages' dictionaries built again by every compose -- no plan owns that work. **Read again at Stage 7 T14 (2026-11-23), the same cause for decorations** (`Stage7-Assembly-Plan.md` D7-44(j)): with a header on all 900 pages of `pages-900.pdf` NOT yet saved, a rotation's run and compose 16.5 … 18.1 ms against 0.77 with none, the decorations built again by every compose; once saved, 0.78 ms -- a save lets go of every page whose layers the file lists. Measured headless, by a probe not kept. **And at T15 (2026-11-23), for watermarks** (`Stage7-Assembly-Plan.md` D7-45(k)): a text watermark on all 900 pages NOT yet saved, 18.4 … 19.0 ms a later rotation's run and compose, the same cause; saved, 0.85 ms (always shown) and 0.78 ms (print-only) -- the latter after the task read each saved page's watermark groups once a revision instead of every compose (11.84 ms before). Measured headless, by a probe not kept. **Cause (1), the annotated page's tile: unassigned** -- no stage's plan names it |
| **DW-5** | **Form fields with pages inserted into an open document** -- `Features.md` §5.2's insert and replace, and §5.3's *preserve form fields* for every page command that brings pages from another file, not only a merge | `Stage7-Assembly-Plan.md` **D7-4** as amended at T5 (*the fields come with D7-16 at T10, for merge and insert together*), Stage 7 T10, 2026-11-09 | ⚪ **Deferred** by the user, 2026-11-09 (*merge only*, the first of two options); **taken** 2026-12-27 (Stage 9's Q6 approved as proposed) | **Stage 9** -- [`Stage9-Forms-Plan.md`](./Stage9-Forms-Plan.md) T11, D9-25 |
| **DW-6** | **Word's PDF converter ended with Word** -- after a Cancel or the backstop, no `PDFREFLOW.EXE` left running and RawPage's scratch copy of the document removed from `%TEMP%` | `Stage8-SaveExport-Testing-Guide.md` §8 **I-64** (S3), M-06's re-walk, 2026-12-24 | ⚪ **Deferred** by the user, 2026-12-24 -- to be fixed beside some later change to the same code; **taken and built** 2026-12-27 (the user's *"Start DW-6 and DW-7 in one go"*); ✅ **Done — closed 2026-12-27** with I-64, by the user's look (*"Both are passed."*) | **Stage 8 guide I-64's fix** -- `Stage8-SaveExport-Testing-Guide.md` §8 and §5.57 (A-161) |
| **DW-7** | **A comments summary that includes the pages with no comments** -- `Features.md` §4.2's *choose whether the summary includes the pages that have no comments*, for the layouts that place pages | `Stage8-SaveExport-Testing-Guide.md` §8 **I-66** (S3), M-09's walk, 2026-12-26 | ⚪ **Deferred** by the user, 2026-12-26 -- *"Record it only, don't build now"*; **taken and built** 2026-12-27 (the user's *"Start DW-6 and DW-7 in one go"*); ✅ **Done — closed 2026-12-27** with I-66, by the user's look (*"Both are passed."*) | **Stage 8 guide I-66's fix** -- `Stage8-SaveExport-Testing-Guide.md` §8 and §5.57 (A-162) |

---

### DW-1 · Substitute page colours

**The capability.** `Features.md` §1.2, *View transforms*: *"Invert / substitute page colors for
high-contrast reading"* and *"Set a custom page background color"*. The **invert** half is built; the
**substitute** half — a chosen page colour and text colour in place of the document's — is not.

**Why it was deferred.** Substitution needs a colour pair that persists, and at Stage 4 T8 no declared
settings key held one; minting one then would have been a key no plan asked for, chosen by the task
that happened to notice (I-07's write-up). I-07 named **Stage 8's colour work** as the owner. **Checked
2026-09-27, that was not true**: Stage 8's plan (*Save, export, and optimize*) carries export colour
space only, `Implementation-Plan.md` §7 maps `Features.md` §1.2 to Stages 2 and 4 alone, and Stage 14's
*"complete Preferences set"* surfaces declared keys rather than declaring this one. Offered three ways
to settle it — build it inside Stage 4, assign it to a later stage's plan, or remove it from scope —
**the user chose to defer it** and record it here.

**What exists today** (checked 2026-09-27, commit `6c4a9b6`):

- `core/cmd/ActionId.def` declares **`view.pageBackground`** (`ViewPageBackground`, context `Viewer`,
  catalog key `action.view.pageBackground`); **it is registered by nothing**, and
  `ui/shell/MainWindow.cpp` says why at the `view.invertColors` registration.
- **Two cases assert that absence**: `tests/ui/tst_rulers.cpp` (guide case **A-52**, recorded 🟡 for
  this half) and `tests/ui/tst_shell.cpp`. Either fails the day the id is registered, which is
  deliberate — whoever takes this item updates them in the same change.
- **`view.invertColors`** is registered: a per-VIEW toggle with no chord and no settings key, painted
  in `ui/viewer/PageView::paintContent` over the tiles the scheduler returned, one page sheet at a time,
  with the grid and guides drawn over it — a paint, not a render flag (D4-11,
  `Stage4-ViewingSurface-Plan.md` §3). Toggling it re-renders nothing.
- **Precedent for a stored colour**: `core/settings/SettingsKeys.def` holds `units/gridColour` as a
  `QString` (`"#6699CC"`), parsed in `ui/viewer/GridGuideLayer`, because `core/` may not name
  `QColor` (convention 3).

**What is absent:** a settings key (or pair) holding a page colour and a text colour; any Preferences
control for them; a registration for `view.pageBackground`; and a paint of substituted colours. No
design decision exists for whether substitution is per view like the inversion or persistent like
the grid colour, or how it combines with the inversion — the stage that takes this decides.

**Taken by:** —

---

### DW-2 · A vector snapshot

**The capability.** The Snapshot tool (`S`, `Features.md` §8's Viewer table) copies a dragged region to the
clipboard. As a **bitmap** it is Stage 5's; as a **vector metafile** — which Word and PowerPoint keep sharp at
any size and print from — it is this entry. `Architecture-FileMap.md`'s `WinRichClipboard` row once promised
it among *"bitmap, vector-metafile, and HTML clipboard flavours"*. **Widened 2026-12-03** by the user's answer to
`Stage8-SaveExport-Plan.md` Q5 to the two other things that need the same missing producer: **a whole page copied as a
vector image** (`Features.md` §2.5), and **vector printing** — Stage 8 prints pixels, at up to 600 dpi (its D8-24).

**Why it was deferred.** Qt already publishes plain text, HTML (as CF_HTML) and bitmaps to the Windows
clipboard, which is everything Stage 5's copy and snapshot need. What Qt cannot do is turn **PDF content**
into vector drawing commands, and the one engine call that can — PDFium's `FPDF_RenderPage(HDC, …)` — takes a
Windows device context: `pdf/render/` may not be OS code, only buffers and callbacks may cross
`core/backend.h`, and PDFium may be called only from the render thread. Offered three ways on 2026-09-29 — a
bitmap at the view's scale (A), that plus a resolution setting (B), or build the vector path now (C) — **the
user chose B**, which removes most of the practical cost, a blurry print, with one settings key
(`pageDisplay/snapshotDpi`, `Stage5-TextSearch-Plan.md` D5-11), and leaves the vector flavour here.

**What exists today** (checked 2026-09-29, before any Stage 5 code; **re-checked 2026-10-01 after Stage 5
T5** — every line below still holds, and text copy now goes through `QClipboard` with its HTML measured
reaching Windows as CF_HTML, `Stage5-TextSearch-Testing-Guide.md` A-50; **re-checked 2026-12-03** — nothing under `pdf/`,
`platform/`, `core/` or `ui/` calls `FPDF_RenderPage`, and no file under `platform/win/` implements `IRichClipboard`):

- `platform/platform.h` declares **`IRichClipboard`** — `setVectorMetafile`, `setHtml`, `vectorMetafile()`,
  `html()` — and **nothing implements it**; the platform census is **6 of 18**.
- The pinned PDFium DLL **exports `FPDF_RenderPage`** (`third_party/pdfium/pdfium.def`), declared under
  `_WIN32` in `third_party/pdfium/include/fpdfview.h`, and nothing calls it.
- `Implementation-Plan.md` § Stage 12 lists `platform/win/WinRichClipboard` for its **paste** path —
  *reading* the clipboard to create a PDF. That is not this item, and does not make Stage 12 its owner.
- Stage 5's snapshot is **built** (its T10, 2026-10-01), a bitmap at `pageDisplay/snapshotDpi`.

**What is absent:** any producer of vector page content for the clipboard; a sanctioned place for an
engine call that takes a Windows device context; and any measurement of what PDFium's `HDC` path emits for
transparency, soft masks and shadings — a print path may turn those into bitmaps inside the metafile, which
would make the *vector* snapshot partly a bitmap anyway. The stage that takes this decides.

**Taken by:** —

---

### DW-3 · Typed comments outside WinAnsi and CJK

**The capability.** `Features.md` §4.1's typed annotations — *Text callout*, *Free text box*,
*Typewriter-style free text* and the *dynamic stamp* that fills in the author — showing whatever a person
types. Stage 6 shows **Latin in WinAnsi** (base-14 Helvetica) and **Chinese, Japanese and Korean** (the four
predefined Adobe CID collections, not embedded). Every other script is this entry. **Widened 2026-10-29** by the
user's answer to `Stage7-Assembly-Plan.md` Q5(e): the text Stage 7 DRAWS into page content — headers, footers,
a watermark's text, Bates prefixes and suffixes, a table-of-contents page — follows the same fonts and the same
refusal by name, for the same reason. Text Stage 7 only STORES (bookmark titles, layer and destination names)
is not drawn and is not this entry. **Widened again 2026-12-24** by the user, preparing Stage 8's M-09
(`Stage8-SaveExport-Testing-Guide.md` §6): the comments summary (`Stage8-SaveExport-Plan.md` D8-29) showing a
comment, a reply or an author's name in those scripts as written, where today it shows each character as its code
point, `‹U+041F›`. The CSV half of the summary is not this entry: it is UTF-8 text and carries every script now.

**Why it was deferred.** A typed annotation's appearance stream needs a font that every reader can draw.
Base-14 fonts cover WinAnsi alone, and the predefined CID fonts cover the four CJK collections because
readers carry or substitute faces for them. Anything else needs a font **embedded** in the document, and
embedding one sensibly means **subsetting** it — a whole system face is megabytes per document, tens for
CJK. Subsetting is not built: `pdf/ops/OptimizeOps` (Stage 8) names font subsetting for optimization, and
HarfBuzz arrives with Stage 13's `shaping` feature. Offered on 2026-10-04 with the alternative of
embedding whole fonts, **the user approved the proposal**: refuse such characters at input, by name, and
record the gap here (`Stage6-Annotations-Plan.md` D6-7).

**What exists today** (checked 2026-10-04, before any Stage 6 code; **re-checked 2026-10-07 at Stage 6 T7**):

- **Since Stage 6 T7, typed annotations exist and the refusal is built** (`Stage6-Annotations-Plan.md`
  D6-34): `core/doc/TypedText`'s `firstRefusedCharacter` names the first character no face can show, the
  editor refuses it at input -- a key, an input method's commit, a paste, a drop -- and the builder refuses
  an appearance holding one (`error.edit.typedCharacterRefused`). Which CJK characters are shown is a
  generated table (`core/doc/CjkCoverage.inc`) restricted to CJK scripts -- GB 2312's Greek is refused all
  the same -- and held to PDFium character by character (`tests/render/tst_typedtext.cpp`). The editor's
  refusal is what a person meets of this entry.
- Stage 5 T1 measured PDFium drawing a non-embedded `STSong-Light` through `UniGB-UCS2-H` with this
  machine's face (`STSong -> SimSun`, `corpus/ordinary/cjk-readable.pdf`) — the path D6-7 relies on for
  CJK.
- Stage 6's M-06 measured that path's bound in Acrobat, 2026-10-28 (`Stage6-Annotations-Testing-Guide.md`
  I-47): Acrobat DC without Adobe's optional font pack lacks the predefined CJK CMaps and draws none of
  RawPage's CJK typed comments; Firefox and SumatraPDF draw them. The user accepted it rather than embed —
  so the non-embedded CJK faces, too, are what an embedded subset would replace.
- `vcpkg.json`'s `shaping` feature (HarfBuzz and ICU) is **off** (`Stage5-TextSearch-Plan.md` D5-5). **Since
  Stage 8 T8 (2026-12-09) HarfBuzz is linked all the same, by the `subsetting` feature, its subsetter alone** (no
  FreeType, no ICU), PRIVATE to `rawpage_ops` (`Stage8-SaveExport-Plan.md` Q3; it does not take this entry).
- **Since Stage 8 T8 a SUBSETTER exists** -- `pdf/ops/FontSubsetter`, HarfBuzz's `hb-subset` with glyph ids kept -- and
  a copy's font pass (`pdf/ops/OptimizeOps`, D8-15) can EMBED a face the backend hands it: it checks
  `OS/2.fsType` and the face's advances against the document's `/Widths`, cuts it to the glyphs shown and refuses
  the font by name otherwise. What it embeds is a simple font's face in place of one the file names and does not
  carry; it writes no `/ToUnicode` and no new font, and the backend lends it no face yet (T11's). Typed comments
  and Stage 7's drawn text still embed nothing: Stage 6 T7 writes font DICTIONARIES naming the base-14 Helvetica and
  the four CJK collections, and no program.
- **Since Stage 8 T17 (2026-12-23) a third answer exists beside refusal**, for text RawPage draws from what OTHERS
  wrote: the comments summary (`Stage8-SaveExport-Plan.md` D8-29) draws each character the D6-7 faces cannot show
  as its code point, `‹U+0416›`, and counts it on the summary's first sheet and the status bar -- a reviewer's
  Cyrillic name neither refuses the summary nor disappears from it. It embeds nothing and does not take this entry;
  since 2026-12-24 the summary is inside it (above).
- **Borrowing the SOURCE document's font for the summary was asked about and not chosen** (2026-12-24). On
  `corpus/export/comments-many.pdf` there is nothing to borrow: its pages and its comments' appearances name only
  base-14 `Helvetica` and `Helvetica-Bold` in WinAnsi, none embedded, and its Cyrillic comment (page 4, a Square) is
  text in `/Contents` alone, its appearance an outline (read with pypdf, 2026-12-24). In general an embedded font is
  a subset of the glyphs its pages show, not of what a reviewer typed; its codes may have no reliable map to Unicode;
  and its `OS/2.fsType` may forbid reuse. A summary so made would show a comment in one document and code points in
  another, by what the source's producer happened to embed.

**What is absent:** a policy for choosing a system face per SCRIPT; shaping, for the scripts that need it;
`/ToUnicode` generation for an embedded subset; a font written for typed text, drawn text or a comments summary
at all; and any measurement of how Acrobat and Firefox draw a subset RawPage embeds. (A subsetter and an
`OS/2.fsType` check exist since Stage 8 T8, above.) The stage that takes this decides.

**Taken by:** **Stage 8c, the whole entry** (2026-12-24, the user's *"the full DW-3"*) — [`Stage8c-Scripts-Plan.md`](./Stage8c-Scripts-Plan.md), its §0 answered the same day: Windows' own faces (Q1), Chinese, Japanese and Korean embedded too (Q2), ICU for order and line breaks (Q3). **Built on Windows** (`Implementation-Plan.md` §4, Stage 8c): typed comments and dynamic stamps at T6 (2026-12-24); headers, footers, Bates, watermarks, the contents page and imposition labels at T7, and the comments summary and the comparison report at T8 (2026-12-25). **Read at T9 (2026-12-25): built, not narrowed** — every surface the entry names draws any script a face on the machine covers, embedded and extractable (`Stage8c-Scripts-Testing-Guide.md` A-20 … A-32), and what it costs is recorded (§3.1, §3.2). **Done: closed 2026-12-25, when the user signed off Stage 8c** (`Stage8c-Scripts-Testing-Guide.md` §9), after the walks M-01 … M-04 in Acrobat and the other readers and CI's Linux halves (A-04, A-08, A-13, A-34; the soak, run 51769786312). Carried in that guide, not here: **I-06** (S3, open), Acrobat's search finding no Thai word in RawPage's drawn text. **Outside it, decided in `Stage8c-Scripts-Plan.md` §11 rather than deferred here**: a character no face covers (an emoji such as U+1F970 — still refused by name in typed text and decorations, a code point in the summary and the report), colour fonts, vertical writing, justification, a chosen font for typed text, and merging subsets across annotations.

---

### DW-4 · An annotation burst inside A2's frame budget

**The capability.** `Stage6-Annotations-Testing-Guide.md` §3.1's scale for *A2 at Stage 6*: while annotation edits
arrive -- one every 100 ms for 30 s on page 450 of `pages-900.pdf` -- the scrolled viewport's p95 queued latency
inside **16.667 ms**, and an edit's time to the pixels **≤ 100 ms** at p95 and **≤ 250 ms** at most. Not a
`Features.md` line: a performance bound on every annotation tool (`Tech-Stack-Plan.md` §3.3, *A2 at Stage 6*).

**Why it was deferred.** *A2 at Stage 6* was measured twice, by `Stage6-Annotations-Plan.md` D6-24. At T4
(`bench_pipeline --stage6`) the user chose **`go, with named custom work`** and the work was built in the task -- an
annotation edit drops only the tiles its rectangle reaches, and a revision re-keys every tile it does not reach
(guide **I-06**) -- and the figures were still outside §3.1. At T15 the figure was re-read through the shipped
surfaces (`bench_surface --stage6`, guide **A-104**: the real pencil drawing in one pane of a split window while the
other scrolls) and through T4's bench with §3.1's real edit, an ink stroke of 200 samples. **Both are still outside
§3.1.** Offered on 2026-10-20 a choice of recording it, building a compose that stops growing with the unsaved
annotations inside T15, or re-grading the verdict as `no-go` (which changes D6-2 to a mirror that T4 measured would
share both costs), **the user chose to keep the verdict, record the figures, and defer the rest here.**

**What exists today** (measured 2026-10-20, Stage 6 T15):

- **The product's figure** (`rawpage_bench_surface --stage6`, nine 30-second runs in three sets, offscreen, 288 dpi
  over a 1920x1080 viewport divided between the two panes): the scrolling pane's Visible p95 **21.9-29.4 ms**
  against **1.38-1.61 ms** with nothing drawn; edit-to-pixels p95 **201-505 ms**, max **0.87-4.2 s**; the release --
  the stroke made and its command run on the UI thread -- p95 **88-143 ms**; 300 strokes and 300 commands a run. The
  first set read faster than the other two (release p95 88-90 against 135-143 ms) and the machine, not the code, moved:
  the bench's viewer-alone column, which runs no annotation code, read 20-28 % slower in the later session too.
- **The bench's figure** (`rawpage_bench_pipeline --stage6`, four runs over two sessions, the edit an ink stroke of
  200 samples): viewport p95 **107-273 ms** on the three files against **9.2-16.8 ms** with no edits; edit-to-pixels
  p95 **307-414 ms**, max **353-526 ms**; `journal.run` p95 **90-133 ms** (compose and verify, the verify alone p95
  41-43 ms on the 900-page files in the first session); the reload p95 **2.2-3.0 ms**; a tile of the edited page p95
  **50-70 ms**, 11.8 s of the engine's 30; the path geometry of a page p95 **0.11-0.30 ms** (these pages hold no
  paths).
- **Re-read 2026-12-05 through the shipped panes, and the edit's half is WORSE** (Stage 8 guide **I-16**): the scrolling
  pane's p95 is 6.7-7.5 ms, inside §3.1, and the release 13 ms; **edit-to-pixels p95 is 9.0-11.2 s**, max 11.2-13.6 s.
  Stage 6's last commit reads 24.5-28.4 ms, 130-136 ms and 0.63-0.77 s in the same hour. A stroke's command no longer holds
  the UI thread, so the strokes arrive at their full ten a second, and cause (1) is what they outrun. At 512-pixel tiles,
  adopted the same day, one run: the scrolling pane 1.40 ms and edit-to-pixels 10.4 s. **I-16 fixed the same day**: the
  view threw away, at each edit, the tile in the engine the edit had not reached, so the edited row never finished once its
  tile cost more than 100 ms. After it, p95 161-201 ms, max 0.60-1.11 s (three runs) -- outside §3.1 still, on cause (1).
- **Two causes, measured, neither one the reload:** (1) **a tile of a page carrying hundreds of annotations
  costs ~50 ms by itself** -- PDFium draws every annotation of the page into every tile it renders -- so the
  scrolled pane's tiles queue behind the edited page's; (2) **the journal's show step composes and verifies the
  whole update on the UI thread on every edit**, re-serializing every unsaved annotation and re-reading the
  file, so `journal.run` grows with the unsaved annotations (p95 88-143 ms by 300 strokes, over both sessions) and the pump waits
  behind it.
- **Manual case M-12** (`Stage6-Annotations-Testing-Guide.md` §6) is a person's judgement of twenty strokes and
  a scroll on the same file; not walked on this date -- walked 2026-10-28 and passed (64 strokes on page 450 and
  three highlights judged immediate and smooth); A-104's figures above are unchanged by it.

**What is absent:** a show step whose cost does not grow with the unsaved annotations; a re-render of an
annotated page whose per-tile cost does not grow with the page's annotations; and a figure for a person's rate
of drawing rather than §3.1's burst. The stage that takes this decides how.

**Taken by:** **cause (2), the show step that grows with the unsaved update -- Stage 7, task T4**
(`Stage7-Assembly-Plan.md` §0 **Q4**, approved by the user 2026-10-29; graded by
`Stage7-Assembly-Testing-Guide.md` §3.7). Stage 7 took it because its commands make the unsaved update large in
one gesture -- an insert of copied pages, a header on every page -- where Stage 6 needed hundreds of strokes.
**Built at Stage 7 T4, 2026-10-31** (`Stage7-Assembly-Plan.md` D7-26, D7-27): the compose writes again, as it
wrote them, the objects whose inputs are what they were, numbered by name across composes; and the verify runs on
a thread of its own, the engine waiting for it. **Measured there on a STAND-IN** -- unsaved highlights on
`text-900.pdf`, not §3.7's copied pages: what a one-page move and a rotation build is 2 objects at 0, 300 and 3,000
unsaved objects (guide A-35); `journal.run`'s p95 for the move fell from 49.8 ms after 3,701 unsaved objects (a
probe before the change; 5.95 ms with none) to 7.55–9.34 ms after 3,000 (2.32–2.82 with none), the verify's
19–20 ms now off the UI thread. **That is still +5–6.5 ms of growth, past §3.7's 2 ms bar on the stand-in** --
writing what is reused, the block's names, the copy to the engine -- and A-35 says so.
**§3.7's verdict is read at T5 (inserts) and T11 (a bookmark rename)**, the user's choice of 2026-10-31: until then
cause (2) is built, not done. **T5's half, read 2026-10-31: NOT TAKEN** -- a one-page move's `journal.run` p95 was 2.0–2.6 ms
with nothing unsaved and 23.5–25.8 ms after ~3,600 unsaved copied objects (two inserts of `text-900.pdf`), +20.9 … +23.8 ms
against §3.7's 2 ms (`Stage7-Assembly-Testing-Guide.md` A-35). What grows is named: a move builds every INSERTED page's
dictionary again (1,803 objects at that size), because T4's units cover annotations, listings and shared objects and
not a new page. **T11's half, read 2026-11-10: NOT TAKEN** -- a bookmark rename's p95 was 1.78–1.80 ms with nothing unsaved and 18.61–20.34 ms after 3,624 unsaved copied objects, +16.8 … +18.5 ms, the same cause (a rename builds 1,805 objects at that size). **So §3.7's verdict is *not taken*, both halves**, and cause (2) stays open: what would take it -- an inserted page made a unit the compose keeps -- is no plan's. **Cause (1), a tile of a page carrying hundreds of annotations: unassigned.** The
entry stays open until both are done.

---

### DW-5 · Form fields with pages inserted into an open document

**The capability.** A page brought from another file by *Insert Pages*, *Replace Pages*, a paste or a drag
between windows (`InsertPagesCommand`, `ReplacePagesCommand`) arriving WITH its form fields: its widgets kept,
their fields joined to the open document's `/AcroForm`, a top-level name the document already uses renamed or
merged as a merge does (D7-16), and every one of those taken out again by the command's undo.

**Why it was deferred.** At T5 the copier was made to leave widgets behind (PDFium draws a widget only through
its field's form, so a widget without its field draws nothing), with *the fields come with D7-16 at T10, for
merge and insert together* written into D7-4. A merge makes a NEW document, so its field union is built once
by `pdf/ops/DocumentMerger`; an insert changes an OPEN one, whose field union would be the sink's at every
compose -- added while a page drawing from the payload is in the document, taken out when none is, renamed
against the document's own fields, and undone with the command -- `MutationSinkImpl::composeLayers`' shape a
second time, with its own serialize, revert and reversibility cases. Offered on 2026-11-09 as merge only, or
both at T10, **the user chose merge only**.

**What exists today** (checked 2026-11-22, after Stage 7a's sign-off; first checked 2026-11-09, Stage 7 T10):

- `pdf/ops/ObjectGraphCopier::Options::fields` copies the pages' widgets, the field nodes above them narrowed
  to what was copied, and an `/AcroForm` into the payload's catalog -- **set only where the result is a NEW
  document**: by `DocumentMerger`, and since 2026-11-17 by `DocumentAssembler::Source::make`, an extract's and a
  split's (`Stage7-Assembly-Plan.md` D7-38, Stage 7 guide I-25). Neither is an insert, and D7-38(d) left inserts
  and pastes as they were.
- `IDocumentBackend::copyPages`, `AssemblySource::copy` and `blankPages` -- every payload an insert or a replace
  carries -- copy with the option OFF (`DocumentAssembler::Source::copy`, the engine's `AssemblySource`, passes the
  copier's default options): each widget left behind is reported (`PageReference::Kind::WidgetNotCopied`)
  and said on the status bar with the command's other references (D7-31(f)).
- `DocumentMerger`'s rename and merge-on-purpose rules (D7-16, D7-33(d)) work on a document being BUILT, not on
  one with a sink.

**What is absent:** any union of a payload's `/AcroForm` into an open document's, its undo, and its recovery
replay; the sink's knowledge of which fields a payload added; a rename that does not change the target
document's own field names. The stage that takes this decides.

**Taken by:** **Stage 9, the whole entry** (2026-12-27, its plan's Q6 approved as proposed) -- [`Stage9-Forms-Plan.md`](./Stage9-Forms-Plan.md) T11 and D9-25: *Insert Pages*, *Replace Pages*, a paste and a drag between windows bring their pages' fields, a clashing name renamed by D7-16's rule, the command's undo taking them out; verified by `Stage9-Forms-Testing-Guide.md` A-80 and A-81. Not yet built.

### DW-6 · Word's PDF converter ended with Word

**The capability.** When RawPage ends a conversion through Word -- a person's Cancel, or the 600 s backstop
(`Stage8-SaveExport-Plan.md` D8-27 as amended by Stage 8 guide I-59) -- nothing Word started for it is left
running, and the scratch folder holding RawPage's copy of the document is removed.

**Why it was deferred.** Found after the user's Cancel during M-06's re-walk, 2026-12-24 (Stage 8 guide **I-64**):
a person sees nothing wrong -- the export ends, nothing is written, the status bar says so -- while a converter
process and 53 MB stay behind for each stalled conversion. Offered as a fix then or later, **the user chose
later**: *"fix it when you're fixing something else in the future"* -- that is, beside the next change to the same
code, with no stage of its own.

**What exists today** (checked 2026-12-24):

- `platform/win/WinOfficeBridge.cpp` takes a Toolhelp snapshot of `WINWORD.EXE` processes before the run
  (`wordProcesses`) and ends those that appeared since (`appearedSince`), on the deadline and on `stopped()`.
  It matches one image name.
- Word converts a PDF through `PDFREFLOW.EXE -Embedding`, a COM server the system starts, not Word's child;
  measured 2026-12-24, one from 05:31 still running at 09:20 after its Word was ended.
- `pdf/ops/ExportOps.cpp`'s `convertThroughOffice` copies the document into a `QTemporaryDir` named
  `RawPage-office-XXXXXX`, whose removal fails silently while a file in it is held open.
- No case reads what is left after a conversion is ended: the stand-in Word starts no converter.

**What is absent:** ending the converter a run caused, and a case -- by hand, with Word -- that finds no
`PDFREFLOW.EXE` from the run and no `RawPage-office-*` folder after a Cancel. The cause of the small
`RawPage-office-*` folders seen beside the two large ones (0 … 0.3 MB) was not read.

**Taken by:** **Stage 8 guide I-64's fix**, 2026-12-27, on the user's *"Start DW-6 and DW-7 in one go"* -- not beside another change to the same code, as deferred, but on its own (`Stage8-SaveExport-Testing-Guide.md` §8 I-64, §5.57 A-161). **Built:** `WinOfficeBridge` lists `PDFREFLOW.EXE` before and after the run as it lists Word, ends every converter that appeared since the run began on a Cancel or the deadline, and after any run ends one still there 5 s after Word is gone; `ExportOps::convertThroughOffice` logs a scratch folder it cannot remove, and each conversion first sweeps the `RawPage-office-*` folders last changed more than an hour ago (`sweepOfficeScratch`). **Read by hand with Word:** a Cancel while the converter works leaves no converter and no folder; a run Word finishes leaves no converter even without the fix -- only a Word that is ended does. The small folders' cause stays unread; the sweep removed the five that were here. **Done: closed 2026-12-27**, when the user judged I-64 fixed (*"Both are passed."*) -- three Word exports cancelled while Word converted, each ending its Word and its converter, nothing left in `%TEMP%`.

### DW-7 · A comments summary with the pages that have no comments

**The capability.** `Features.md` §4.2: whoever makes a comments summary chooses whether it includes the pages that
have no comments -- in the layouts that place pages (*Pages with their comments beside them, joined by lines*;
*Pages, then their comments on the sheets after them*; *Pages only, with sequence numbers*). *Comments only* places
no page and is not this entry.

**Why it was deferred.** Raised by the user at Stage 8's M-09, 2026-12-26 (Stage 8 guide **I-66**): the summary of
their 22-page presentation, whose three comments are all on page 1, held page 1 alone. That is what
`Stage8-SaveExport-Plan.md` **D8-29** specified and T17 built, so it is not a defect in the build. **The user decided the option
should exist, and that it is recorded, not built**: *"Add the include-pages-with-no-comments option. Record it
only, don't build now."*

**What exists today** (checked 2026-12-26):

- `core/doc/CommentSummary`'s `planSummary` places, in each of the three layouts, **a page that has a listed
  comment** and no other -- "listed" meaning under the Comments pane's filter, so a page whose comments the filter
  hides is left out too.
- `ui/dialogs/CommentSummaryDialog` asks the layout and *A new document* or *A CSV file*, and nothing about pages.
- `commenting/summaryLayout` is the summary's one setting; a print with the summary after
  (`commenting/printComments`, `summary`) draws the same plan.
- The CSV has a row per comment, reply and status, so a page with none has no row; this entry does not concern it.

**What is absent:** the choice itself, wherever a summary is made -- the dialog and a print with the summary after
-- and the case that reads the sheets of a page with no comment.

**Taken by:** **Stage 8 guide I-66's fix**, 2026-12-27, on the user's *"Start DW-6 and DW-7 in one go"* (`Stage8-SaveExport-Testing-Guide.md` §8 I-66, §5.57 A-162; `Stage8-SaveExport-Plan.md` D8-29 as amended). **Built:** `SummaryOptions::allPages` places every page in the three layouts that place pages, a page with no listed comment on a sheet of its own with nothing of comments on it; `commenting/summaryAllPages` keeps the choice -- on by default, by the user's decision the same day; the dialog's *Include the pages that have no comments* opens on it and writes it back, greyed for *Comments only* and a CSV; a print with the summary after reads it. **Done: closed 2026-12-27**, when the user judged I-66 fixed (*"Both are passed."*) -- the HOYA deck's summaries 22 and 23 sheets with every page, 1 without.
