# RawPage — Design Document Set

Upfront design for **RawPage**, a Windows-first desktop PDF editor modeled on
[Right PDF Professional](https://www.rightpdf.com/zh-TW/helpcontent/Right-PDF-Pro/20933-About-this-User-Manual).
Produced with the [`design-pipeline`](./skills-specs-generation/SKILL.md) skill set, in dependency
order.

> **This file is an index only.** It owns no facts. Every statement about the product lives in
> exactly one of the documents below, and the others cross-reference it rather than restating it.

## Read in this order

| # | Document | Owns (single source of truth for…) |
|---|---|---|
| ① | **[Features.md](./Features.md)** | The complete capability catalog, and the **authoritative key-binding tables**. No stack choice, no scope cut. |
| ② | **[Tech-Stack-Plan.md](./Tech-Stack-Plan.md)** | The locked stack and license posture, the directory layout and **inward-only dependency rule**, the **mutation-through-commands** cross-cutting design, and the risk-reducing first milestone. |
| ③ | **[Architecture-FileMap.md](./Architecture-FileMap.md)** | What **every file** does and what it interacts with, plus the primary call-trace flows. |
| ④ | **[Implementation-Plan.md](./Implementation-Plan.md)** | **Stage ordering and live status**, the shared conventions, the testing strategy and Definition of Done, milestones, and traceability. |
| ⑤ | `Stage<N>-<Area>-Plan.md` — **written for [Stage 0](./Stage0-Toolchain-Plan.md), [Stage 1](./Stage1-AppShell-Plan.md), [Stage 2](./Stage2-Rendering-Plan.md), [Stage 3](./Stage3-Mutation-Plan.md), [Stage 4](./Stage4-ViewingSurface-Plan.md), [Stage 5](./Stage5-TextSearch-Plan.md), [Stage 6](./Stage6-Annotations-Plan.md), [Stage 7](./Stage7-Assembly-Plan.md) (§0 answered 2026-10-29) and [Stage 8](./Stage8-SaveExport-Plan.md) (§0 answered 2026-12-03)** | *Optional per stage.* One stage's **task-level execution order** and its **stage-local design choices** — the detail that would swamp ④. Owns no product facts; ④ keeps the objectives, exit criteria, and live status. |
| ⑥ | `Stage<N>-<Area>-Testing-Guide.md` — **written for [Stage 0](./Stage0-Toolchain-Testing-Guide.md), [Stage 1](./Stage1-AppShell-Testing-Guide.md), [Stage 2](./Stage2-Rendering-Testing-Guide.md), [Stage 3](./Stage3-Mutation-Testing-Guide.md), [Stage 4](./Stage4-ViewingSurface-Testing-Guide.md), [Stage 5](./Stage5-TextSearch-Testing-Guide.md), [Stage 6](./Stage6-Annotations-Testing-Guide.md), [Stage 7](./Stage7-Assembly-Testing-Guide.md) and [Stage 8](./Stage8-SaveExport-Testing-Guide.md)** | How one stage is verified: an **automated** section (exact commands and pass conditions, run by the implementer) and a **manual** section (numbered cases for what cannot run headless, walked by a person). |
| ⑦ | **[Deferred-Work.md](./Deferred-Work.md)** | Work a stage deliberately did not do and that **no later stage's plan has taken in** (`DW-n`) — each item's ownership state, what exists today and what is absent. Not the capability (①) and not the finding (the raising ⑥'s §8). |
| ⑧ | **[Shipped-Surface.md](./Shipped-Surface.md)** | A reader's overview of **what the built product lets a person do** today, stage by stage, and what is **deliberately absent** so it is not reported as a defect. Moved out of `CLAUDE.md` 2026-10-16. Not the catalog (①), not per-task status (④). |

**⑤ and ⑥ are forms, not a full set of existing files.** One guide per stage, written **immediately
after that stage's plan and before its first line of code** — the sequence is
**④'s stage entry → ⑤ (where a stage warrants one) → ⑥ → implement → run the guide.** Writing the
guide from the plan keeps verification independent of the implementation; written afterwards it only
confirms whatever got built, including the parts built wrong. The schedule is
[the roadmap's §5](./Implementation-Plan.md#5-per-stage-testing-guides), and both of ⑥'s sections
passing is part of that stage's Definition of Done.

**Stages 0 to 4 have both** — Stage 4's pair written on 2026-09-18, the day Stage 3 was signed off and
before any Stage 4 code — **and Stage 5's pair** (2026-09-29, before any Stage 5 code, its plan's §0
answered the same day), **and Stage 6's pair** (2026-10-04, before any Stage 6 code, its plan's §0
answered the same day), **and Stage 7's pair** (2026-10-28, before any Stage 7 code, its plan's §0 answered 2026-10-29), **and
Stage 8's pair** (2026-12-03, before any Stage 8 code, its plan's §0 answered the same day). Every later stage has neither yet, and that absence is the correct
state rather than a gap — those files are written when their stage comes up, not in advance.

## Where to look for a given question

| Question | Document |
|---|---|
| Does the product do X? | ① |
| What does `Ctrl+K` do, and why does it mean two things? | ① §8 |
| Why PDFium and not MuPDF? | ② §3.2 |
| What am I allowed to `#include` from here? | ② §4.2, restated file-specifically in ③ §1 |
| How does a change to a document actually reach the disk? | ② §5, traced in ③ §5 flow D |
| What does this file do? | ③ §3 |
| What are we building next, and when is it done? | ④ §3–§4 |
| Which stage implements catalog section §N? | ④ §7 |
| What is still undecided? | ② §10 (risks) and ④ §8 (open decisions) |
| What was deferred that no stage has picked up? | ⑦ |
| What can the built product do today, and what is absent on purpose? | ⑧ |
| What are the concrete tasks for the stage we are on? | ⑤ where it exists; ④'s *Components* otherwise |
| What must I set up before work can start? | ⑤ §7 — the precondition checklist (Stage 1's is P-1…P-4; Stage 2's is P-1…P-4 too, with P-2 withdrawn and none open; Stage 3's is P-1…P-5, with P-4 replaced by automation; **Stage 4's is P-1…P-4, all cleared — its P-2, a way to remove a monitor while the product runs, was answered on 2026-09-19 as `Win`+`P` → *PC screen only***) |
| How do I verify stage N by hand? | ④'s *Testing → Manual* line now; ⑥ once stage N is under way |

## Current state

**This section deliberately carries no counts.** It once quoted test totals, gate figures, issue
tallies and case states, and every one of them went stale while the documents that own them moved on —
two of its own paragraphs ended up disagreeing about how many commands were registered. So it says
where the work is and points at the owner; the numbers live there and are re-measured there.

| Stage | State | Where the detail is |
|---|---|---|
| 0 — Toolchain | ✅ complete, signed off 2026-08-19 | [⑥ Stage 0](./Stage0-Toolchain-Testing-Guide.md) |
| 1 — App shell | ✅ complete, signed off 2026-08-31 | [④'s Stage 1 block](./Implementation-Plan.md#stage-1--app-shell-action-layer-settings-and-single-instance), [⑥ Stage 1](./Stage1-AppShell-Testing-Guide.md) |
| 2 — Engine boundary and tiled rendering | ✅ complete, signed off 2026-09-14 | [④'s Stage 2 block](./Implementation-Plan.md#stage-2--pdf-engine-boundary-and-tiled-rendering), [⑥ Stage 2](./Stage2-Rendering-Testing-Guide.md) — §6 carries each manual case's ✅ or ☐, §8 the issue log |
| 3 — Document model, command journal, incremental save | ✅ complete, signed off 2026-09-18 | [⑤ Stage 3](./Stage3-Mutation-Plan.md), [⑥ Stage 3](./Stage3-Mutation-Testing-Guide.md), [④'s Stage 3 block](./Implementation-Plan.md#stage-3--document-model-command-journal-incremental-save) |
| 4 — Viewing and navigation surface | ✅ complete, signed off 2026-09-27 | [⑤ Stage 4](./Stage4-ViewingSurface-Plan.md), [⑥ Stage 4](./Stage4-ViewingSurface-Testing-Guide.md), [④'s Stage 4 entry](./Implementation-Plan.md#stage-4--viewing-and-navigation-surface) |
| 5 — Text layer: extraction, selection, find, search, comparison | ✅ complete, signed off 2026-10-04 — plan and guide written 2026-09-29, §0 answered; **T1 done 2026-09-29, T2, T3 and T4 2026-09-30, T5, T6, T7, T8, T9 and T10 2026-10-01, T11, T12, T13 and T14 2026-10-02** (A2 at Stage 5: `go, with named custom work` at T3, re-graded `go` at T14; the layout baseline meets every target; selection and copy, CF_HTML measured through Win32; the text index and search, the second search of a 900-page file instant at p95 13.2 ms; the find bar; comments, form fields, bookmarks and attachments searched only with their switches on; Advanced Search over a folder, the UI thread opening nothing -- its bench column, outside the budget on T9's day, inside it on T14's; the Snapshot, the region re-rendered at `pageDisplay/snapshotDpi` and equal to a fresh render of the page, none of the overlays in it; Reflow view, `columns-two.pdf` read as the generator's 16 blocks in order and the place kept both ways; `DocumentComparer`, every labelled change of `corpus/compare/` found with its kind and nothing else at text only; the comparison surface, side by side by aligned page, the overlay in two tints, `Ctrl+]` and `Ctrl+[` through both views, and neither document changed; T14, A2 re-read through the shipped surfaces with every column inside the budget -- A2 at Stage 5 re-graded `go` -- and two windows that widened themselves fixed, the find bar's and the comparison's, guide I-10 and I-11), every automated case ticked (CI run 36998382841 on the T14 tree, green); the user's requests during the walk added A-115 … A-129, each ticked; **all nine manual cases walked and passed, M-09 the last on 2026-10-04, and the stage signed off by the user that day** | [⑤ Stage 5](./Stage5-TextSearch-Plan.md), [⑥ Stage 5](./Stage5-TextSearch-Testing-Guide.md) |
| 6 — Annotations and review | ✅ complete, signed off 2026-10-28 — plan and guide written 2026-10-04, before any code, **§0 answered the same day** (Q7 moved the PDF-page stamp to Stage 7); **T1 (the corpus), T2 (the model and its first-party reading), T3 (the write path, Highlight end to end), T4 (how an edit reaches the pixels; *A2 at Stage 6* `go, with named custom work`) T5 (the overlay, the context chain, the properties bar) and T6 (text markup, notes and Identity) done 2026-10-05, T7 (free text, callout, typewriter) done 2026-10-07, T8 (drawing, ink, the eraser, the tool defaults and the Commenting page; 31 appearance baselines; PDFium's generation as a control) and T9 (the Comments pane: group, sort, filter, search, replies, statuses, checkmarks, numbers; comments searched from the store) done 2026-10-08, T10 (stamps: standard, dynamic and image, the palette, the custom-stamp library and dialog, a turn from the properties bar, an image pasted) done 2026-10-09, T11 (attachments: the Attachments pane, add, delete, extract and open -- an attached PDF from its bytes, an executable refused -- a pushpin's file, and the recovery journal's side files) done 2026-10-12, T12 (measurement: distance, perimeter, area and the dimension callout, `/Measure` written and read, point snapping to a page's paths, calibration and the Measuring page) done 2026-10-14, T13 (exchange: FDF and XFDF imported and exported, merged by `/NM` as one command, a document type declaration refused; comments migrated to a revision by their words; annotations copied, cut and pasted) and T14 (redaction marks over text or an area, every content stream left byte-identical; audio comments recorded or taken from a WAV, PCM round-tripping exactly, through Qt Multimedia's Media Foundation backend alone) done 2026-10-16, and T15 (the re-measurement through the shipped pencil -- *A2 at Stage 6* still outside its scale, kept `go, with named custom work` and the rest deferred as `DW-4` -- killed sessions recovering their annotations, the census and the lockstep) done 2026-10-20 -- the stage's code is complete; **all thirteen manual cases walked and signed off by the user** (M-01 … M-04 2026-10-20, M-05 2026-10-22, M-07 2026-10-27, M-06 and M-08 … M-13 2026-10-28) and every item of the guide's §9 met -- **and the stage signed off by the user that day** | [⑤ Stage 6](./Stage6-Annotations-Plan.md), [⑥ Stage 6](./Stage6-Annotations-Testing-Guide.md), [④'s Stage 6 entry](./Implementation-Plan.md#stage-6--annotations-and-review) |
| 7 — Document assembly | ✅ complete, signed off 2026-11-30 (7a 2026-11-22, 7b 2026-11-30; M-04 left open by the user, waiting for a duplex printer) — plan and guide **drafted 2026-10-28**, before any code; **§0 answered 2026-10-29**, all five (signed off as 7a and 7b; Save As's rewrite brought in from Stage 8; `DW-4`'s second cause taken as T4); **T1 (the corpus) done 2026-10-29**, raising and closing guide I-01 (S2, a page's inherited boxes); **T2 (moving pages without breaking what points at them) and T3 (how a moved page reaches the screen; A2 at Stage 7 `go, with named custom work`) done 2026-10-30**; **T4 (the compose stops growing -- `DW-4`'s second cause built; the guide's §3.7 read at T5 and T11) done 2026-10-31**, raising and closing guide I-03 (S2, a moved link whose page is deleted); **T5 (pages from another document -- the copier, insert and replace, a sixth fuzz target; §3.7's move half NOT TAKEN) done 2026-10-31**, raising and closing guide I-06 (S3, the parser) and I-07 (S2, an inserted page's hidden layers); **T6 (Save As that rewrites -- `FullWriter`, Save a Copy, `documents/saveMode`, the signed question; D7-29, an undo after a rewrite brings back what it dropped) done 2026-11-04**, raising I-09 (S3, a fuzz target run by no workflow; fixed, with a gate), I-10 (S2, a page an undo put back after a save drawn wrong; closed) and I-11 (S2, recovery stops at an undo after a save of a page delete; fixed as D7-43 and closed 2026-11-22); **T7 (new documents: extract and split -- `DocumentAssembler`, the six splits, an extract's untitled tab; D7-30) done 2026-11-05**, raising no issue; **T8 (the thumbnails pane edits -- sets, drag, pages on the clipboard, the insert, delete and replace dialogs, rotate's ranges; D7-31) done 2026-11-07**, raising no issue, its manual walks M-01, M-12 and M-13 since walked and signed off; **T9 (boxes, crop, resize, renumber and embedded thumbnails; the crop tool; D7-32) done 2026-11-08**, raising guide I-16 (S3, a stroked path's white margin, the user's) and I-17 (S3, composition cases that crashed tearing a window down -- older than T9; fixed and closed 2026-11-15), its manual walk M-08 since walked and signed off; **T10 (merge: many files as one new document, its outlines, fields and layers; D7-33) done 2026-11-09**, raising and closing guide I-18 (S3, a test case's selection under keyboard modifiers an earlier case left held), form fields for an INSERT deferred as `DW-5` by the user's choice, its manual walks M-02 and M-03 since walked and signed off; **T11 (bookmarks: a first-party outline reader held to agree with PDFium's, six commands, the pane's editing rows and `Ctrl+B`, properties, the generators, import and export, a contents page; D7-34; the guide's §3.7 bookmark half read NOT TAKEN, as the move half was) done 2026-11-10**, raising no issue, its manual walk M-05 since walked and signed off; **T12 (links and named destinations: a first-party destination reader held to agree with PDFium's, three destination commands, a link's target and appearance through Stage 6's commands, the Link tool, links from text and from the text's addresses, following, *Verify Links*; D7-35) done 2026-11-12**, raising and closing guide I-20 (S2, a bookmark to the first page made before a save written with no destination -- older than T12), its manual walk M-06 since walked and signed off; **T13 (a custom stamp from a PDF page: the page drawn as one form XObject written once a save, the library's page and its picture, the dialog's *PDF Page* tab; D7-36) done 2026-11-13**, raising guide I-21 (S3, PDFium places a stamp's large text a device row from the page's own; **open**, A-89 graded registered by the user's choice), its manual walk M-14 since walked and signed off -- **T13 closes Stage 7a's tasks**; **7a's closing run 2026-11-22** read the guide's §9 ✅ for 7a, raising guide I-32 (S3, two warnings in a test file since T13; fixed, closed by CI run 45029686401) -- **Stage 7a signed off by the user 2026-11-22**; **T14 (headers, footers and Bates numbers: the header/footer engine, the Bates allocator across the open documents, four commands, decorations as marked streams of their own removed exactly, the dialogs with a preview and profiles; D7-44) done 2026-11-23**, Stage 7b's first, raising and closing guide I-34 (S3, a resize's wrapper taken out of an indirect `/Contents` array wrote it back direct -- older than T14), its manual walk M-07's steps 1 to 4 walked and signed off by the user 2026-11-29 (steps 5 and 6, for the user's requests I-36 and I-37 fixed the same day, signed off the same day); **T15 (watermarks: text, image and PDF-page sources placed, tiled, behind or in front, print- or screen-only in a group of their own; update and remove on the ones chosen; an image on the clipboard pasted as a page; D7-45) done 2026-11-23**, raising no issue, its manual walk M-09 signed off by the user 2026-11-29; **T16 (imposition: n-up and booklets onto sheets -- the order and geometry pure arithmetic held by hand tables, each page one form, crop and registration marks, a colour bar, labels, frames, creep and the duplex turn; the result a new untitled document; D7-46) done 2026-11-23**, raising no issue, its manual walk M-04 written as built and waiting on **P-3, a duplex printer, open** (the user has none to hand, 2026-11-29: M-04 is not walked until one is); **T17 (layers: the tree read first-party, the Layers pane, showing and hiding a VIEW the engine is handed in a section Save never writes, create, rename, lock, merge -- every reference repointed -- delete with the content orphaned, and properties; D7-47) done 2026-11-24**, raising no issue, its manual walk M-10 written as built -- begun 2026-11-29 and stopped by guide I-38 (S2, a right-click in the Layers or Tags pane acting on the row above; fixed the same day) and walked again the same day on the fix, signed off by the user -- then D7-47(m), a layer under a hidden layer hidden too as Acrobat does, the user's choice built the same day, M-10 step 6 for it signed off by the user the same day; **T18 (tags: the tag tree read first-party, the Tags pane, retype, move and a language on an element or the document, the order overlay a view, the export, the bookmarks' heading source; D7-48) done 2026-11-28**, raising no issue, its manual walk M-11 written as built and signed off by the user 2026-11-29, Acrobat Pro's Tags panel and Reading Order not walked; **T19 (the re-measurement, the census, CI and lockstep) done 2026-11-29** -- A2 at Stage 7 through the shipped thumbnails pane inside every bound of the guide's §3.1, the verdict standing; guide I-39 raised (S3, open); the whole-stage cases read whole -- **every Stage 7 task done**, the guide's §9 reading ✅ but M-04, which waits for a duplex printer -- **and Stage 7b signed off by the user 2026-11-30 with M-04 left open** | [⑤ Stage 7](./Stage7-Assembly-Plan.md), [⑥ Stage 7](./Stage7-Assembly-Testing-Guide.md), [④'s Stage 7 entry](./Implementation-Plan.md#stage-7--document-assembly) |
| 8 — Save, export, and optimize | ⚪ not started — plan and guide written 2026-12-03, before any code; **§0 answered the same day**, all eight (signed off as 8a and 8b; outputs that renumber are copies); next is T1, the corpus | [⑤ Stage 8](./Stage8-SaveExport-Plan.md), [⑥ Stage 8](./Stage8-SaveExport-Testing-Guide.md), [④'s Stage 8 entry](./Implementation-Plan.md#stage-8--save-export-and-optimize) |
| 9 – 16 | ⚪ not started | [④ §3–§4](./Implementation-Plan.md) |

**What is live, in one sentence each, with the owner of every figure:**

- **The product reads, draws, reads text, annotates, assembles and saves.** `rawpage.exe` opens PDFs
  into tabs, renders them through the pinned PDFium behind our own facade with a first-party COS
  reader beneath, navigates and lays them out (Stage 4), selects, finds, searches, reflows and compares
  their text (Stage 5), makes and manages annotations through journalled commands (Stage 6), moves,
  copies, extracts, splits and merges pages and edits bookmarks and links without breaking what points
  at them (Stage 7a), saves incrementally through our own writer or rewrites the file on Save As, and
  offers what was unsaved after a crash. What each file does is ③; how far each stage got is ④; what
  a person can do, as an overview, is ⑧.
- **Verdicts** A2 to A7 are recorded in ② §3.3 (A1 is open), each with its measurement and its bound.
  **A2 is re-measured at each stage that adds engine work** -- Stage 4's measurement decided
  `platform::IAcceleratedSurface`: not built, and Stages 5, 6 and 7 each carry their own row (② §3.3).
- **Test counts, gate figures and waivers** are quoted, re-measured, in [`CLAUDE.md`](../CLAUDE.md) →
  *Where the work is* and *Commands*, and per stage in ⑥.
- **Accessibility was removed from the product on 2026-08-23**, entirely and not deferred. The single
  record is ① → *Removed from scope*; every other document cross-references it.
## Keeping the set in lockstep

- ③ and ④ carry **live status** and must track the code. A file's ③ row is part of that file's
  definition of done; a stage's ④ status block is edited continuously, deviations included.
- **Cross-reference, never re-decide.** If the roadmap seems to need a new key binding, fix ①.
- A ④ *Components* entry must resolve to a ③ file row; a ③ flow must use ① features.
- **⑤ and ⑥ own no product facts.** A per-stage plan owns only that stage's task order and its
  stage-local choices; a testing guide owns only how that stage is verified. Both cross-reference
  ①–④ and are corrected in the same change as any design shift, like everything else here. A ⑤ that
  names a file still owes that file a ③ row.
- When a planned file is folded into another, its ③ row stays as a ⤵ breadcrumb rather than being
  deleted.
- **Not sure which document a fact belongs in?** The inverse of the ownership table — *I have just
  learned, decided or measured X, where does it get written?* — is
  [`CLAUDE.md` → *Where does this fact go?*](../CLAUDE.md), one row per kind of fact, with the
  house rules for writing it beneath. This index owns no facts, that file owns the routing, and
  neither restates the other.
