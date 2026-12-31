# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

**This file is a ROUTING document.** It holds what binds every session — the locked stack, the
architecture, the machine-enforced rules, the every-session commands and traps — and points at the
document that owns everything else; how to run anything further, and the traps in running it, are
[`claude-plan/Runbook.md`](claude-plan/Runbook.md). It deliberately does **not** carry per-task history, per-file descriptions or live
status beyond the one table below; those have owners (*The document set*, below), and a second copy
here is how a number goes stale. When something changes, **fix the owning document**; never re-decide
a fact here.

**Contents.** [Where the work is](#where-the-work-is-right-now--read-this-first) ·
[The shape of the project](#the-shape-of-the-project) ·
[Rules when writing code](#rules-when-writing-code) ·
[The document set](#the-document-set--who-owns-which-facts) ·
[How a stage is worked](#how-a-stage-is-worked) · [Commands](#commands) ·
[Traps](#traps--each-one-cost-a-session)

## What this repository is

**RawPage** — a Windows-first desktop PDF editor modeled on Right PDF Professional. The design lives
under `claude-plan/`. What the built product lets a person do — and what it deliberately does not, so
an absence is not reported as a defect — is
[`claude-plan/Shipped-Surface.md`](claude-plan/Shipped-Surface.md); read it when a task needs that
overview, not by default. `claude-plan/skills-specs-generation/` is a **vendored third-party skill
set** (its own nested git repo, MIT-ish LICENSE) that generated the design documents; don't edit it as
part of product work.

### Where the work is right now — read this first

This table is the entry point a new session resumes from, and it holds the **current** state only.
**Each row is replaced when it changes, never appended to** (rule 11 of *How to write it*, below): the
figure it supersedes already lives in its owner — the task's row in `Implementation-Plan.md` §4, the
guide's status line.

| | |
|---|---|
| **Stage** | **Stages 0–8 and 8c are complete and signed off** — Stage 7b with its M-04 (a booklet printed duplex) left open until P-3, a duplex printer (`Stage7-Assembly-Testing-Guide.md` §9). **Stage 8, save, export and optimize:** **8a (T1 … T13) SIGNED OFF by the user 2026-12-22** with M-07 (printing on paper) left open until P-3; **8b (T14 … T20) SIGNED OFF by the user 2026-12-27**, M-07 still open, A2 at Stage 8 through the shipped export path `go` (`Tech-Stack-Plan.md` §3.3); its tasks done 2026-12-22 … 2026-12-24 — O1 decided for export and R3 closed for all four Office formats (RawPage's own writers, `Implementation-Plan.md` §8, `Tech-Stack-Plan.md` §10); **T20 read A2 at Stage 8 inside `go` through the shipped export path** and every whole-stage case (`Stage8-SaveExport-Testing-Guide.md` §5.22). **Stage 9, forms: T1 (the forms corpus) done 2026-12-27, T2 (QuickJS-ng in the tree, D9-13's budgets) T3 (the form model, read first-party and held to PDFium, D9-2; fields searched from it, D9-26), T4 (every field's appearance, RawPage's own, D9-7) and T5 (a field's value written, undone and recovered, D9-4; A2 at Stage 9 read on the bench, inside every bound of `go`) 2026-12-28, T6 (a form filled on the page: the overlay, tab order, the Fill chords, the Fields pane, D9-8 … D9-11) 2026-12-29, its M-03 handed to the user, T7 (the script host: `HostSurface.def`, the AF library, document-level scripts, blocked calls reported, `fuzz_field_script`, D9-13 … D9-16) and T8 (format, validate, calculate: `core/forms/Calculation`, a commit and its cascade one command, keystrokes filtered as typed, the calculations judged on the bar, D9-17 … D9-19) 2026-12-30, their M-07 and M-02 handed to the user and their CI halves not yet read, and T9 (actions and buttons: the six triggers, each action of D9-20, Submit saving the data and sending nothing, *Clear Form on Open*; D9-4's properties written, closing T7's open deviation by the user's decision of 2026-12-31) 2026-12-31, its CI half not yet read; Stage 9 guide I-03 (S3, T2's: a script's event budget unseen across long native work) found and fixed at T7 and I-04 (S3, T1's: a corpus label computed by Python's compensated `sum()`) and I-05 (S3, T6's: a pane the split retired kept the window's form overlay) found and fixed at T8, I-06 (S3, T3's: two direct fields took one identity) found by the soak of 2026-12-30 and fixed 2026-12-31, I-07 (S3, T7's: `core/forms/FieldScript.cpp` did not compile on Linux) found by CI run 52856553558, fixed 2026-12-31 and green over CI run 52880938685, and I-08 (S3, T2's: a native walk over a sparse array held the script thread past its budget) found by that run's `fuzz_field_script` and fixed 2026-12-31 by QuickJS-ng 0.19.0 and one engine patch of ours (the user's decision; the overlay port `tools/ports/quickjs-ng`), pushed and its fuzzer stopped by I-09 (S3, T7's: a script's change to a member the table names reported as a member the table lacks, and the fuzz body forbidding A-49's own refusals) found by CI run 52908482558 and fixed 2026-12-31, all seven open until the user closes them** — T1 … T3's Linux and CI halves green on CI run 52172984449, T4 and T5 on CI run 52243939407, T6 on CI run 52372269055; Stage 9 guide I-01 (S3, T1's commit turned `gates.text_bytes` red) fixed at T2 and closed by the user 2026-12-28; **Stage 9 guide I-02 (S1, that run's veraPDF step: eight PDF/A copies of T1's forms claimed falsely) fixed 2026-12-28 and closed by the user the same day, green over CI run 52197079468** (`Implementation-Plan.md` §4's Stage 9 block, `Stage9-Forms-Testing-Guide.md` §5.1 … §5.4, §5.20 and §8); Stage 10 may start beside it. **M-06 walked by the user 2026-12-24: I-54 … I-63 raised, fixed and closed by the user's re-walk the same day** (A-150 … A-159, `Stage8-SaveExport-Testing-Guide.md` §5.55 and §8); **M-06 signed off by the user 2026-12-24; M-09 (the comments summary), M-10 (the comparison report) and M-11 (dragging out) 2026-12-27 -- every 8b walk signed off.** **Stage 8 guide I-64 and I-66 fixed and closed by the user 2026-12-27** (`DW-6` and `DW-7` done, `Deferred-Work.md`: Word's converter ended with an export's Cancel; a comments summary that can place every page -- and does by default, the user's decision the same day). **Stage 8c, every script drawn as written, SIGNED OFF by the user 2026-12-25** (T1 … T9, 2026-12-24 … 2026-12-25; every item of `Stage8c-Scripts-Testing-Guide.md` §9 met) — **`DW-3` closed with it** (`Deferred-Work.md`). **Stage 8c guide I-06 (S3, Acrobat's search and Thai) fixed and closed by the user 2026-12-27** on M-02's re-walk (in Thai, Lao, Khmer and Myanmar an `/ActualText` round each cluster that needs one; D8c-5 (h), `Stage8c-Scripts-Plan.md` §3.4). **Stage 8 guide I-40 (S3) closed by the user 2026-12-27** (a killed print probe's below-normal JScript thread starved on a busy runner; the harness now raises a killed probe above normal, green over CI run 52046741868). **Open issues:** Stage 9 guide **I-03**, **I-04**, **I-05**, **I-06**, **I-07**, **I-08** and **I-09** (S3, fixed, the user's to close); Stage 8 guide **I-14, I-31** (S3) and **I-67** (S3, A-126's release budget out of margin on CI's runner, re-derived to 3 s 2026-12-31, the user's decision; fixed, the user's to close); Stage 7 guide **I-19, I-39** (S3); Stage 4 guide **I-07** (S4, deferred as `DW-1`, `Deferred-Work.md`). Every task's row, deviation and issue: `Implementation-Plan.md` §4's Stage 8 block; decisions `Stage8-SaveExport-Plan.md` §3; cases and the issue log `Stage8-SaveExport-Testing-Guide.md`; what a person can do `Shipped-Surface.md`. |
| **Next action** | **Stage 9 T10, form data** (`Stage9-Forms-Plan.md` §6: the *Form Data* dialog, import, export, append and merge, on the FDF and XFDF field writers T9 built), and **the user's walks M-02 (T8), M-03 (T6) and M-07 (T7)** (`Stage9-Forms-Testing-Guide.md` §6; **A2 at Stage 9's bench verdict is the user's**: every graded figure inside `go`'s bounds, `Tech-Stack-Plan.md` §3.3; §0 answered 2026-12-27: Q1 QuickJS-ng, Q4 no split, one sign-off after T19). Stage 10 may start beside it (`Implementation-Plan.md` §4) and has no plan yet. Stage 8 guide M-07 when a printer is to hand -- **a duplex printer closes Stage 7's M-04 the same afternoon**. Before any run that starts Office, `tools/export-fidelity/office-ready.ps1`. **Still the user's from Stage 7:** the unsaved-decoration compose cost (`DW-4`), the recovery journal's flush, D7-46 … D7-48's choices. **Read for at each later run (rule 3):** I-14 in `bench_pipeline --stage8` (a `STALL` block), CI's step *I-40 -- killed probes slow to end* (I-40 closed: a slow end there is a new finding), Stage 7's I-39 in `bench_surface --stage7`, I-28 (accepted: a red on that case alone is re-run; T20 read it red 4 of 20 alone in release) in every `x64-debug` and whole UI run, I-31 at each soak (exit 124 and `stacks.txt`); Stage 7's I-19 closes when a soak logs a configure retry that recovered. |
| **Owed** | **A2** (`Tech-Stack-Plan.md` §3.3 owns every figure). **At Stage 6, `go, with named custom work`** (the user's choice, kept 2026-10-20), **still outside the guide's §3.1 through the shipped surfaces** — since Stage 8 guide I-16's fix (2026-12-05, 512-pixel tiles) the scrolling pane is inside (p95 1.41–1.55 ms) and edit-to-pixels is not (161–201 ms); its causes are `DW-4`, whose move and bookmark halves were read at Stage 7 T5 and T11 and NOT TAKEN — no plan owns that work. **At Stage 7, `go, with named custom work`** (2026-10-30), inside §3.1 on the bench and through the shipped thumbnails pane. **At Stage 8, `go` on the bench** (2026-12-04), and inside every bound through the shipped print path (T13) and the shipped export path (T20, 2026-12-24), **`go` -- the user's verdict at 8b's sign-off, 2026-12-27**. **At Stage 9, READ on the bench at T5 (2026-12-28), every graded figure inside `go`'s bounds -- the verdict the user's**; its keystroke (b) re-read through the host at T7 (2026-12-30, p95 0.29–0.32 ms) and its cascade (c) through the product's commit at T8 (2026-12-30, p95 4.59–5.01 ms against 100), the shipped overlay's reading T12's. **The viewer's tiles are 512 pixels since 2026-12-05** (the user's decision, for up to 37 % more memory at 288 dpi). |
| **Latest tests** | **2026-12-31, at Stage 9 guide I-09's and Stage 8 guide I-67's fixes: `x64-release` 2944/2944 (835 s, over a clean relink), six named skips, no warning; `x64-debug` not run for them (2944/2944 at I-08's fix); `gates` 176/176; `checks` clean, 47 commands, 15 waivers.** Each task's figures, plants and by-hand runs: its row in `Implementation-Plan.md` §4. |
| **Latest CI read** | Run **52908482558** on `43b3a9d` (Stage 9 guide I-08's fix), read 2026-12-31: **RED on two steps.** The libFuzzer job's *S9 A-54 -- fuzz_field_script* at 12,391 runs, *"a member the table names was refused: Doc.getField"*, on a script assigning `this.getField`: **Stage 9 guide I-09**. The Windows job's *Test*, one case of 2,944, Stage 8 guide A-126's *"the slowest ordinary/text-900.pdf at 2311 ms"* against 2 s, on a runner twice as slow as the two runs before it: **Stage 8 guide I-67**. Both fixed 2026-12-31 and not yet pushed, so their Linux and Windows halves are CI's on the next push. The ASan suite passed over QuickJS-ng 0.19.0 (1630/1630) and the overlay port built in both portable jobs (I-08's Linux halves); every other fuzz target was clean, and `Gates` was green. **The last soak read**, scheduled run 52732536909 on `41da643` (2026-12-30), read 2026-12-31: **RED on `fuzz_form_pipeline`** at 24,582 runs, *"two fields with one identity"* -- Stage 9 guide **I-06**, fixed 2026-12-31 in `418a599`, not yet soaked; the other nine targets clean. |
| **Authority for status** | The stage status blocks in [`Implementation-Plan.md`](claude-plan/Implementation-Plan.md) §4 — task by task and deviation by deviation, with every issue — and each stage's testing guide, which owns its cases, results and issue log. **Read them rather than trusting a figure remembered from here.** |

---

## The shape of the project

### Locked decisions (expensive to reverse — do not relitigate in passing)

- **C++20 / MinGW-w64 GCC 13.1.0** — *Qt's own bundled compiler* at `C:\Qt\Tools\mingw1310_64`
  (`x86_64-w64-mingw32`, SEH, posix threads, **msvcrt** — not UCRT). `-std=c++20 -Wall -Wextra
  -Wpedantic -Wshadow -Wnon-virtual-dtor`, x64 first. `cmake/toolchain-mingw.cmake` asserts version,
  triple, and CRT and **fails configure on a mismatch**: an MSYS2 UCRT64 or newer MinGW GCC against
  this Qt is a libstdc++/CRT ABI skew, i.e. a week-long crash hunt. Upgrading Qt moves the compiler
  in the same change.
- **Qt 6.11.1 Widgets** (not QML), at `C:\Qt\6.11.1\mingw_64`, **dynamically linked under LGPL-3.0**,
  from the official binary install (not vcpkg). Never `-static` Qt; never anti-tamper the Qt DLLs —
  user-replaceability is an LGPL obligation that is release-gate tested. **Qt Charts is installed on
  this machine and is GPL-3.0-only: on disk is fine, linking it breaches D4.**
- **The Qt install is the build environment**: CMake 3.30.5, Ninja 1.12.1, `windeployqt`, and the
  binutils (`gendef`, `dlltool`, `objdump`, `gdb`, `addr2line`) all come from `C:\Qt\Tools`. A build
  box needs Qt and vcpkg, nothing else.
- **PDFium (BSD-3) for read/raster only**, linked as a **DLL through its `FPDF_*` C API** so the
  compiler that built it does not matter, behind our own facade, **plus a first-party COS layer for
  every write**. The rule in one line: *we read through PDFium and write through our own code.*
  Nothing but buffers and callbacks crosses the PDFium boundary — no C++ object, exception, or heap
  ownership.
- **No GPL or AGPL dependency may ever enter the tree** (rules out MuPDF, Poppler, Ghostscript,
  Xpdf, Qt Charts/DataVisualization, Xapian). RawPage's own source is proprietary. **One named
  exception:** the GCC runtime (`libstdc++`, `libgcc`) is `GPL-3.0-or-later WITH GCC-exception-3.1`,
  which permits proprietary distribution **only while we compile with stock GCC** — adding a
  non-free GCC plugin voids the exception and would relicense our own source. `license-audit` matches
  whole SPDX expressions, never a `GPL` substring, and ships the runtime DLLs dynamically.
- **CMake ≥ 3.25 + presets + vcpkg manifest mode (`x64-mingw-dynamic`) + Ninja**; Catch2 v3;
  MSI (WiX v4) + MSIX, shipping the GCC runtime DLLs beside the Qt ones.
- **Sanitizers and fuzzing do not run on Windows.** MinGW GCC has no ASan/UBSan runtime and no
  libFuzzer, so the `portable-asan` / `portable-fuzz` presets build `core/`, `pdf/cos/` and — since
  Stage 3 T3 (D3-3) — `pdf/ops/`, the layers that are portable by rule, on Linux instead. A finding
  there is reproduced in `x64-debug` before it counts as fixed. Debug info is DWARF, not PDB: crash
  dumps symbolize against archived unstripped binaries.
- **Async tiled rendering** at physical DPI on a worker pool; the UI thread never parses or rasterizes.

### Architecture

Layers are separate static libraries (`rawpage_core`, `rawpage_cos`, `rawpage_ops` — portable, from
Stage 3 T3 — `rawpage_pdfium` — from Stage 2 T2 — `rawpage_platform`, `rawpage_ui`) linked by one
`rawpage` executable, so the linker itself catches some violations. **Dependencies point inward
only:**

- `app/` — composition root. The **only** translation units naming `pdf::createBackend()` or
  `platform::createPlatform()`. No domain logic.
- `ui/` — Qt Widgets only. May never include `pdf/` or `platform/win/`, and may never mutate a
  `Document`; its entire mutation vocabulary is *construct a `Command`, hand it to `CommandJournal`*.
- `core/` — domain. std + `QtCore` (documented exception) + a short pure-computation allowlist (ICU,
  HarfBuzz, Hunspell, QuickJS-ng) + its two interface headers (`core/backend.h`, `platform/platform.h`). Must
  build and pass its full test suite with **no display and no PDF engine linked**.
- `pdf/` — the only layer that may emit PDF bytes or call `FPDF_*`. `pdf/cos/` is first-party
  (lexer, object model, xref, filters, crypt, incremental writer) and **links zlib, libjpeg-turbo
  and openjpeg from S2 · T7, all PRIVATE** so no `pdf/cos/` header names them; `pdf/render/` is the
  PDFium facade; `pdf/ops/` realizes each mutation.
- `platform/win/` — the only OS-specific code; implements the 18 `platform/platform.h` interfaces
  (eight of them so far — the product logs its own census at startup, and a missing one is a null
  member, convention 6) and makes no policy decisions.
- `i18n/`, `res/`, `corpus/`, `golden/` are **data, not code**.

**Mutation-through-commands — the load-bearing design.** Every document change is a `Command`
(`name/scope/apply/revert/serialize`) run through `CommandJournal`. `apply()` expresses **intent** to
a `MutationSink` interface (`setPageRotation(3, 90)`) — it never touches bytes; `pdf/ops/` decides how
intent becomes COS objects. Read flow D in `Architecture-FileMap.md` §5 before writing any mutating
code; every mutation in the product, from a highlight to Write-mode typing, has exactly that shape.
Consequences that fall out of it: undo/redo, an fsync-per-command recovery journal
(`%LOCALAPPDATA%\RawPage\recovery\<docid>-<pid>-<n>\`, one flushed line per operation — Stage 3 T9),
precise `Scope`-keyed invalidation, and incremental save (append a new xref section; Save-As is the
full-rewrite compaction path).

**The action layer.** Every user action is a named `ActionId`. Ribbon, QAT, context menus, chords,
tool finder, CLI, and batch all resolve to one and call
`ActionRegistry::dispatch(ActionId, KeyContext)`. **Nothing is wired directly to a widget slot.** `KeyContext` is computed from the focus
chain by `ui/shell/ShortcutBinder`, which is also the only path from a key press to a command — **no
`QAction` carries a shortcut** (convention 15). This is what makes the same chord mean different
things per context (twelve deliberate Write-mode collisions are specified in `Features.md` §8 —
thirteen from 2026-10-04, when Stage 6's Q1 made `Ctrl+Alt+M` a Viewer chord, until 2026-11-22, when
Stage 7 D7-42 withdrew the Viewer's `Ctrl+E`) and what makes the headless batch runner and CLI
possible without a second implementation.

### Measured facts to know before quoting a number

**A2 = `go` on both of D2-1's measurements** — probe p95 **0.532 ms** of engine service time, product
p95 **13.03–13.20 ms** of queued latency against a 16.667 ms frame budget, **about 1.27× headroom**
(re-measured 2026-09-14 behind a latency control; T18's 14.18 ms and 1.18× were an upper bound,
Stage 2 **I-41**; **since Stage 8 guide I-11, 2026-12-04, the same bench reads 13.1–14.1 ms, 1.18–1.27×**, against
12.3–12.5 for the code before it in the same quarter of an hour; **since the viewer's tiles became 512 pixels, 2026-12-05,
9.27–9.53 ms, 1.75–1.80×**). Those are different quantities and the pair is the answer; quoting the probe's
*31× headroom* as the product's is the exact error D2-1 exists to prevent.

**The golden suite's green is a narrower claim than it looks**: *the product rasterizes our own
generated corpus the same way it did at capture* — never *correctly*, and nothing at all about
real-world PDFs (`golden/README.md` owns that wording, and every place that quotes it repeats the
bound).

**PDFium cannot be called from two threads at once**, measured at Stage 2 T3: eight workers, each
with its own `FPDF_DOCUMENT`, corrupt the heap, because what PDFium shares is process-global rather
than per-document. **Stage 2 T11 settled it** — one render thread with a queue, `workerCount`
defaulting to **1** — on the measurement that eight workers buy 5 % while the engine is already far
inside the frame budget. Reproduce with `rawpage_bench_render.exe 8 --unsafe-parallel`; it is
*expected* to crash. Stage 2 **I-05 is closed**; the engine lock in `PdfiumInit` stays — and **since
Stage 5 T3 it is a first-come, first-served ticket lock that records its owner**: `std::mutex` let a
thread taking it in pieces starve the render worker (S5 guide I-02), and every engine call — at open
too, which S5 guide **I-01** found unlocked since Stage 4 T4 — is made under it, counted by
`requireEngineLock()`.

### Open risks and decisions to respect

**A3 is SETTLED** (2026-08-23, Stage 1 T2): **`go, with named custom work`** — Qt Widgets host a real
ribbon, and the fallback (a first-party ribbon widget, *not* a toolkit change) is not in play. The
named work Stage 1 T10 inherited is a collapse `QLayout` (~60 lines, because stock layouts distribute
*space* whereas collapse changes what a child *is*), a chevron tab overflow over `QTabBar` (~30), and
an explicit tab-order pass on every change of the collapsed set (~15, and the only one that was not
predicted). Recorded per criterion in `Tech-Stack-Plan.md` §3.3 — **including that the verdict rests
on eight criteria, not nine, because R-8 was withdrawn rather than cleared.**

**A2 is SETTLED** (Stage 2 T3 and T18): **`go`** on both of D2-1's measurements, and re-measured on
2026-09-14 under the segment heap, which moved it further in its favour; each later stage that adds
engine work carries its own *A2 at Stage N* row. **A4** (does a signature survive a later unrelated
incremental save) is **SETTLED `go`** on its probe (Stage 3) and through the product (Stage 6's M-03,
2026-10-20), both over RawPage's generated signatures only. **A5**, **A6** and **A7** were settled in
Stage 0 — we build with Qt's own bundled GCC 13.1.0 and `toolchain-mingw.cmake` keeps it that way.
Still open: **A1** (Write mode is a first-party reflow engine). All in `Tech-Stack-Plan.md` §3.3.

Risks **R5** and **R6** are retired with A2 and A3. Larger unknowns carried forward
(`Tech-Stack-Plan.md` §10): the Write-mode reflow engine (R1), a first-party full-text index since
Xapian is GPL (R2), dynamic XFA (R4), the sanitizer/PDB capability loss from the GCC toolchain (R7),
and the MSVC-shaped corners of the Windows integration surface — print driver, Office add-ins, arm64
(R8). **R3 (Office export fidelity) is closed for every format Stage 8 exports** (Stage 8 T15 and T16,
2026-12-23: RawPage's own writers), its import direction Stage 12's. Open decisions are **O1, O3, O4,
O5, O6, O8 and O11** (O2, O7, O9 and O10 are resolved) — **O1 decided for the export direction** at the
same tasks and left open for Stage 12 to confirm for import — listed with their owning stages in
`Implementation-Plan.md` §8 — if work forces one, record the resolution there rather than deciding it
inline. *(States re-read from the owning tables on 2026-12-27; read them there.)*

### Accessibility is OUT OF SCOPE (2026-08-23)

Removed from the product entirely on the user's instruction — **not deferred**. The single record is
[`Features.md` → *Removed from scope*](claude-plan/Features.md); every other document
cross-references it. Gone: screen-reader names/roles, high-contrast deference (**D1-15** withdrawn),
Read Aloud with `platform::ISpeech`, the accessibility checker, alt text, and **PDF/UA**. Stage 1's
criterion **R-8**, manual case **M-08** and precondition **P-2** were withdrawn with it.

**Deliberately kept, and not to be removed as collateral:** full keyboard operability and focus
visibility (core architecture, and a power-user feature); `core/doc/TagTree` and
`core/text/LayoutAnalyzer` (Write mode's structure under decision **O2** — Stage 13 infrastructure
that also happened to serve accessibility, not the reverse); Reflow view; and the ISO 32000
accessibility *permission bit*, which any conforming reader must round-trip.

---

## Rules when writing code

### The four gates — machine-enforced, not review discipline

**Four are specified, and all four are live** — the fourth, `mutation-lint`, from Stage 3 T6.
`checks` runs four and says four; a count it names that disagrees with the commands it runs is the
bug.

| Gate | State | Fails on |
|---|---|---|
| `tools/layer-lint` | ✅ **live** | an outward include; **`FPDF_` outside `pdf/render/`** — narrowed from `pdf/` at S2 T2 (D2-9), because `pdf/cos/` is first-party by rule and is half of what the portable presets build on Linux — and, as a companion rule, **a PDFium HANDLE named outside `pdf/render/`**, which catches `ScopedFPDFDocument` and the deleter family that contain no underscore after `FPDF` and slip past the first rule entirely; a filesystem write outside `pdf/`, `core/settings/`, `tools/` and `tests/` — the last two because a gate and a test fixture write by definition; **a `std::thread` in any layer** (non-escapable; `core/WorkerThread.h` is what is started, Stage 8 guide I-15); a path read out of `argv` outside `app/main.cpp`; **a `QAction` constructed outside `ui/shell/ActionFactory.cpp`** (and `RawPageAction.h`, which is the type the factory returns) (D1-7, four spellings, non-escapable); **an OS header in `platform/platform.h`** and **an engine or QtGui include in `core/backend.h`**, each its own layer entry because those files are included by three or four layers apiece |
| `tools/license-audit` | ✅ **live** | any dependency SPDX identifier outside the allowlist — **a port judged BUILT when the installed tree holds it or `checks` names its feature (since S8 · T8, Stage 8 guide I-21: before, only vcpkg.json's default feature counted, and a `codecs` port's licence could only warn)** — **and from S2 · T7 it audits the RESOLVED CLOSURE**, enumerating every `share/*/vcpkg.spdx.json` in the installed tree rather than only what `vcpkg.json` declares (issue I-02). An installed tree *is* the closure, so this reads what we ship instead of keeping a second hand-maintained list; with **no** installed tree the enumeration is inert and the map still enforces the rule, which is what keeps the CI `gates` job honest. Two fixtures with a control prove it fires and does not simply fail on every tree |
| `tools/i18n-lint` | ✅ **live** | a literal reaching a user-facing sink and not wrapped in `tr()` (escapable, `// i18n-lint: allow-literal(reason)`); a key missing from a shipped locale; an `ActionId` with no `action.*` catalog entry. `orphan-key` is S3 — reported, never blocking, and a quoted key reference **ending in a dot** is a namespace reference covering every key beneath it, because several catalog families are built from a table at runtime and appear whole in no source (T14, issue I-27). **An action's string id is not a key** — on an `ActionId.def` row only the label column is, and a ribbon `"action"` names a command (S5 guide I-08, when the `compare.` family met the action `compare.documents`). **`wrong-context`** (S5 T7, blocking): a catalog entry outside the `<context>` its key's first segment names is compiled and found by nothing, so the product shows the key (S5 guide I-05). Stage 1 ships `en` and `zh-TW` only; `zh-CN` and `ja` are declared `"shipped": false` (D1-14) |
| `tools/mutation-lint` | ✅ **live** (S3 · T6) | a class deriving from `Command` under `core/cmd/commands/` with **no `core/cmd/Commands.def` row**, **no Catch2 test case tagged `[serialize:Class]`** or **no test case tagged `[revert:Class]`** under `tests/` (`tests/gates/` excluded); and a table row whose header column does not declare its class — a column the compiler never reads. Read as text with the standard library only (D3-12). **It proves a test exists, not that it tests anything**: a revert that lies is `tst_reversibility`'s to catch (Stage 3 guide A-44), and `--explain` lists what the gate cannot see |

**Two rules are escapable**, both with an inline marker **on the same line as the match** — not the
line above — and both censused by that gate's `--explain`:
`// layer-lint: allow-filesystem-write(reason)` and `// i18n-lint: allow-literal(reason)`.
**Fifteen filesystem-write waivers are live and no literal waiver is** (re-derived 2026-12-27,
`layer-lint --explain`'s *15 escapes*, unmoved since Stage 5 T9; why each later task added none is its
row in `Implementation-Plan.md` §4): three in `app/CrashHandler.cpp`, two in `app/LogFile.cpp`, two in
`core/render/DiskTileStore.cpp` (one write and one delete — every deletion there goes through one
helper to keep the census at two), one on the named-pipe `CreateFileW` in
`platform/win/WinSingleInstanceBus.cpp`, four in `platform/win/WinDurableFiles.cpp` (one per call
spelling: `CreateFileW`, `MoveFileExW`, `DeleteFileW` and `SetFileInformationByHandle`, since S4 guide
I-31 replaced `ReplaceFileW` with one atomic rename), two in `core/cmd/RecoveryJournal.cpp` (the
journal's append and its whole-file write), and D5-13's one in `ui/panes/SearchPane.cpp` (the Advanced
Search list's CSV export). **Run `--explain` rather than trusting that list**: it is the census, and it
distinguishes a waiver that **silenced something** from one that did not, which is Stage 0's I-20
written into the tool rather than remembered. A waiver count creeping from a handful to a hundred is
what that census exists to make visible.

### Standing rules

- **A new `Command` ships with its inverse and its tests, or it does not ship.**
- **Every dialog collects parameters and constructs a `Command`.** Document logic in a dialog is a
  rejection, not a style note.
- **No feature that the headless batch path (flow K) cannot reach.** Reachable only from a widget
  means unfinished.
- Every settings key is declared once in `SettingsSchema`; an undeclared key is a compile error.
- `Result<T>` at boundaries — no exception crosses a layer.
- Warnings are errors in `core/` and `pdf/`; `ui/` has a grace list that may only shrink.
- Partial application is a bug: `apply()` returning false must leave the document untouched.
- A repaired (reconstructed-xref) document's first save is forced to Save-As.

### Conventions discovered while building — these bind all later work

**Twenty-seven of them, and the full text with the measurement behind each is
[`Implementation-Plan.md` §1.5](claude-plan/Implementation-Plan.md).** Most were written the day a
defect got past a green test suite, so the reasoning is the load-bearing part and it lives there
rather than here. **The numbers are stable and are cited across the document set** — several guides
say *"convention 19 (`CLAUDE.md`)"* — so append to this list, never renumber it. The titles, so you
know when to go and read one:

1. **Nothing may read a path out of `argv`.**
2. **Catch2 test names are ASCII — and contain no comma.**
3. **`core/` may not name a Qt GUI type.**
4. **`settings.ini` is read through our own codecs, never through `QVariant`'s conversions.**
5. **The catalog key is the `<source>`, and `en` is a real catalog rather than the identity.**
6. **An unimplemented `platform/` interface is a null member, never a stub.**
7. **Every negative control must actually exercise the thing.**
8. **A gate reads the files the compiler reads, `.def` tables included.**
9. **`ui/` looks outward to exactly two files, and each is constrained by its own layer entry.**
10. **A widget that connects a child's signal to a lambda holding `this` must disconnect in its destructor.**
11. **`core/` may not let the *host* decide a domain rule.**
12. **A widget test must drive layout itself, and `resize()` alone is not driving it.**
13. **A self-check meets its real subject once, and that is when it gets corrected.**
14. **A command handler may not capture the window that registered it.**
15. **A chord never becomes a `QAction` shortcut or a `QShortcut`.**
16. **A command that needs a user is DISABLED where there is none — it does not block.**
17. **A surface generated from a declarative table reads the TABLE, not a runtime description of it.**
18. **`core/Log.h` has ONE sink and `setLogSink` REPLACES it — so nothing chains it.**
19. **A test that reaches a behaviour through a back door must say what it therefore does NOT cover.**
20. **A colour is judged in BOTH themes, or it is judged in neither.**
21. **A palette is not a theme: the native style paints from the COLOUR SCHEME, and it wins.**
22. **A case proving a mechanism FIRES is half of proving it fires WHEN IT SHOULD — and the criterion will not ask for the other half.**
23. **A button that shows a command is an `ActionToolButton`, never a stock `QToolButton` with a default action — and anything retained per document is measured as LIVE heap, never as private bytes.**
24. **`core/`, `pdf/cos/` and `pdf/ops/` may use only Qt APIs the DISTRO Qt has** — CI builds them against Ubuntu's Qt **6.4**, not the pinned 6.11.1, and the Windows suite cannot catch the difference.
25. **A Catch2 case that grades a duration carries the tag `[run-serial]`** — the x64 test presets run ctest at `-j 8`, and a timing case sharing the machine measures its neighbours.
26. **A `thread_local` object has no destructor, and a layer starts a `core::WorkerThread`, never a `std::thread`** — this toolchain frees a thread's storage first and runs the destructors after, and Windows hides the fault.
27. **A table whose rows can be chosen calls `showPlainRows`** (`ui/dialogs/PlainRows.h`) — the windows11 style's default draws a blue bar over every cell's first letter, offscreen never shows it, and the user has asked for its removal three times.

**Three are cited often enough to state in full here**, because they are the ones a new change
breaks:

- **7 · Every negative control must actually exercise the thing.** A control that does not fail for
  the right reason is worse than none. Two of Stage 1 T3's probes appended rows *after* an `#undef`
  and proved nothing.
- **19 · A test that reaches a behaviour through a back door must name what it therefore does NOT
  cover** — at the assertion, so the next reader subtracts it instead of adding it. Re-dock was
  green in CI and unreachable by hand for six days (**I-34**, `Stage1-AppShell-Testing-Guide.md` §8).
- **22 · A case proving a mechanism FIRES is half of proving it fires WHEN IT SHOULD**, and the
  criterion will not ask for the other half. Stage 2 T16's *control* — not its case — caught the
  product substituting Segoe UI for Helvetica on every page of every document (**I-13**).

---

## The document set — who owns which facts

Each document is the single source of truth for its own subject; the others cross-reference rather
than restate. **When something changes, fix the owning document; never re-decide a fact locally.**

| Document | Owns |
|---|---|
| `claude-plan/Features.md` | The capability catalog and the **authoritative key-binding tables** (§8). No stack choices. |
| `claude-plan/Tech-Stack-Plan.md` | Locked stack, license posture, directory layout, the inward-only dependency rule, mutation-through-commands, the first milestone, the verdicts `A1`…`A7` (§3.3) and the risks `R1`…`R8` (§10). |
| `claude-plan/Architecture-FileMap.md` | What every planned file does, plus the call-trace flows A–K. |
| `claude-plan/Implementation-Plan.md` | Stage ordering, **live status**, shared conventions, testing strategy, Definition of Done, traceability. |
| `claude-plan/Stage<N>-<Area>-Plan.md` | *Optional per stage.* One stage's task-level execution order, its stage-local design decisions (`D<N>-n`) and its blocking preconditions. **Eleven exist**, Stages 0 to 9 and 8c, each written before that stage's code (`claude-plan/README.md` lists them with their dates). **A stage plan owns no product facts and no live status** — those stay in the four documents above. |
| `claude-plan/Stage<N>-<Area>-Testing-Guide.md` | How one stage is verified — **both** the automated pass I run and the manual pass you walk, plus that stage's **issue log** (§8). **Eleven exist**, one for each of Stages 0 to 9 and 8c, each written from its plan **before that stage's code**. **Each guide owns its own case counts, results, manual walks and issue states — its status line says which cases carry a result; read them there rather than from a figure quoted elsewhere.** Every guide has its own `A-nn`/`M-nn`/`I-nn` namespace, so a bare `I-34` means nothing until its stage is named. Some cases are Linux jobs this machine cannot run (sanitizers, fuzzing) and are recorded as such rather than as pending. Do not write one for a stage that is not next; do not treat its absence as a gap. |
| `claude-plan/Shipped-Surface.md` | A reader's overview of **what the built product lets a person do** today, and what is **deliberately absent** so it is not reported as a defect. Read on demand. No per-task status and no test figures. |
| `claude-plan/Deferred-Work.md` | **Work a stage deliberately did not do and that no later stage's plan has taken in** (`DW-n`, created 2026-09-27): each item's ownership state, what exists today and what is absent. Not the capability (`Features.md`), not the finding (the raising guide's §8), not the repair. **When a stage's plan takes an item, record it there and mark the entry taken — never delete a row.** Seven entries, `DW-1` … `DW-7`: one taken in part (`DW-4`), one taken (`DW-5`, by Stage 9, 2026-12-27) and three done -- `DW-3` (by Stage 8c, closed 2026-12-25), and `DW-6` and `DW-7` (by Stage 8 guide I-64 and I-66's fixes, closed by the user 2026-12-27); the register's own table says which. |

| `claude-plan/Runbook.md` | **How to run** the build, the suites, the gates, the product's diagnostics, the corpus and golden tools, the benches and the fuzzers — **and the traps in running them**, each with the incident that taught it. Moved out of this file 2026-12-23. Read the section before running that thing. |

`claude-plan/README.md` is an index only and owns no facts.

**Both `Architecture-FileMap.md` and `Implementation-Plan.md` carry live status and must be updated
in the same change as the code they describe** — a file's ○ → ✅ row flip is part of that file's
definition of done. A folded-away file keeps its row as a ⤵ breadcrumb; rows are never deleted.

### Where does this fact go? — the routing table

The table above says what each document **owns**. This is the inverse lookup, which is the one
actually needed mid-task: *I have just learned, decided or measured something — where does it get
written?* **Find the row for the kind of fact, write it there, and cross-reference from anywhere
else that needs it.** If a fact seems to belong in two rows, it belongs in the more specific one and
the other cites it.

| The kind of fact you have | Goes in | Not in |
|---|---|---|
| A **capability** the product should have; what a feature does for a user | `Features.md`, in the matching §1–§10 catalog section | a stage plan — a stage *implements* a capability, it does not define one |
| A **key binding** or chord | `Features.md` **§8**, the authoritative tables | anywhere else; every other mention cites §8 |
| A feature **removed from scope** | `Features.md` → *Removed from scope* — the single record | an issue log; removal is not a defect |
| A **stack, library or licence** choice; the directory layout; the dependency rule | `Tech-Stack-Plan.md` §2 (decisions `D1`…`D9`), §6 (dependencies), §8 (licensing) | CLAUDE.md, which summarizes the locked set and owns none of it |
| A **go/no-go verdict** or assumption (`A1`…`A7`), with its measured figure | `Tech-Stack-Plan.md` **§3.3** | a stage status block — quote it there, own it here |
| A **project-level risk** carried across stages (`R1`…`R8`) | `Tech-Stack-Plan.md` **§10** | a stage plan |
| **What a file does**, and its ○/🟡/✅/⤵ status | `Architecture-FileMap.md` §3, as that file's row | anywhere else; a planned file with no row is the gap |
| A **call trace** across layers (flows `A`…`K`) | `Architecture-FileMap.md` **§5** | prose in a stage plan |
| **Stage ordering**, and **live per-task status and deviations** | `Implementation-Plan.md` **§4**, that stage's status block | CLAUDE.md — it points at these blocks and must not copy them |
| A **convention that binds all later work** | `Implementation-Plan.md` **§1.5**, appended and never renumbered | a stage plan, where a cross-cutting rule would be invisible to later stages |
| The **testing strategy**, and why a test target is separate | `Implementation-Plan.md` **§2** and **§2.1** | a testing guide, which covers one stage only |
| Work a stage **defers** that **no later stage's plan names** | `Deferred-Work.md`, as a `DW-n` entry — and the raising guide's §8 points at it | a sentence in the deferring stage's guide naming an owner whose plan never heard of it |
| An **open decision** nobody has settled (`O1`…`O11`) | `Implementation-Plan.md` **§8** — and record the resolution there when work forces one | an inline choice in the code that nothing records |
| One stage's **task order** and **stage-local design decisions** (`D<N>-n`) | that stage's `Stage<N>-*-Plan.md` §3 and §6 | `Implementation-Plan.md`, which owns ordering *between* stages |
| A **blocking precondition** that is the user's to clear (`P-n` / `V-n`) | that stage's `Stage<N>-*-Plan.md` §7 | a testing guide |
| A **test case**, automated (`A-nn`) or manual (`M-nn`) | that stage's `Stage<N>-*-Testing-Guide.md` §5 / §6 | the plan; the plan says what is built, the guide says how we know |
| A **defect, its mechanism, and why the suite missed it** (`I-nn`) | that stage's `Stage<N>-*-Testing-Guide.md` **§8** | a commit message alone — the log outlives the fix |
| **Design reasoning about one file** — why this class, this order, this trap | that file's **own header comment** | a plan document, which no one reads while editing the file |
| What a **golden baseline** claims, and why one was regenerated | `golden/README.md`, `golden/manifest.json`, `golden/UPDATES.md` | a stage plan |
| Where a **corpus file** came from and what fault it carries | `corpus/PROVENANCE.md`, one row per file | a test case comment |
| A **toolchain or engine pin** assertion (`TA-n`, `PA-n`) | the `cmake/*.cmake` file that enforces it | prose anywhere; the assertion is the record |
| **How to run something**, and the traps in running it | `claude-plan/Runbook.md` → *Commands* and *Traps*; this file's own *Commands* and *Traps* keep only the every-session few, a line each | a stage plan |
| What a shipped task lets a **person do**, as an overview; an absence **decided** rather than pending | `Shipped-Surface.md` §1 / §2 | `CLAUDE.md`, which points at it and stays narrow |
| The **current** stage, next action, owed work and latest figures | `CLAUDE.md` → *Where the work is right now*, each row **replaced** | a *"Before that, …"* chain — the superseded figure is already in `Implementation-Plan.md` §4 |

**What belongs in `CLAUDE.md` itself is narrow**: what binds every session regardless of task — the
locked stack in summary, the architecture, the machine-enforced gates, the every-session commands and
traps (the rest are `Runbook.md`'s), the convention index, and this routing. **Per-task history, per-file description and live status have
owners above and must not be copied here.** When in doubt, this file gets the pointer and the owner
gets the fact.

### Citing a label — always name the file it lives in

This document set identifies almost everything by a short label — `O7`, `D1-16`, `TA-2`, `A-31`,
`M-05`, `P-1`, `R1`, `I-01`. They are compact and unambiguous *inside* their own document and
completely opaque outside it.

**Whenever you write one of these labels in a reply, in a commit message, or in a document, give its
home on first use in that reply:** the file, and the section when the file is large.

> `O7` (`Implementation-Plan.md` §8) · `D1-16` (`Stage1-AppShell-Plan.md` §3) ·
> `A-31` (`Stage1-AppShell-Testing-Guide.md` §5.4) · `TA-2` (`cmake/ToolchainAssert.cmake`)

Repeating the label later in the same reply needs no repeat citation. A bare label with no home is a
defect in the reply, not something for the reader to go and look up.

| Label | Means | Lives in |
|---|---|---|
| `D1`…`D9` | Locked stack decisions | `Tech-Stack-Plan.md` §2 |
| `A1`…`A7` | Assumptions / go-no-go verdicts | `Tech-Stack-Plan.md` §3.3 |
| `R1`…`R8` | Open risks carried forward | `Tech-Stack-Plan.md` §10 |
| `O1`…`O11` | Open decisions carried forward | `Implementation-Plan.md` §8 |
| Flows `A`…`K` | Call traces | `Architecture-FileMap.md` §5 |
| `D<N>-n` (`D0-n` … `D8-n`, and `D8c-n`) | Stage-local design decisions | that stage's `Stage<N>-*-Plan.md` §3 |
| `T1`…`Tn` (up to `T20` at Stage 8; Stage 8c's are its own, `T1` … `T9`) | Stage tasks | that stage's `Stage<N>-*-Plan.md` §6 |
| `Q1`…`Qn` | A stage plan's open questions, answered before its code | that stage's `Stage<N>-*-Plan.md` §0 |
| `V-n` (S0) / `P-n` (S1 on) | Blocking preconditions, yours | that stage's `Stage<N>-*-Plan.md` §7 |
| `R-1`…`R-9` | The A3 ribbon acceptance criteria | `Stage1-AppShell-Plan.md` §5.3 |
| `A-nn` | Automated test cases | that stage's `Stage<N>-*-Testing-Guide.md` §5 |
| `M-nn` | Manual test cases | that stage's `Stage<N>-*-Testing-Guide.md` §6 |
| `I-nn` | Issue-log entries | that stage's `Stage<N>-*-Testing-Guide.md` §8 |
| `S1`…`S4` | Severities | that stage's `Stage<N>-*-Testing-Guide.md` §1 |
| `DW-n` | Deferred work no stage has taken | `Deferred-Work.md` |
| `TA-1`…`TA-9` | Toolchain pin assertions | `cmake/ToolchainAssert.cmake`; described in `Stage0-Toolchain-Plan.md` §5.1 |
| `WC-1`…`WC-6` | Wrong-compiler fixtures | `tests/gates/fixtures/wrong-compiler/` |

**Several namespaces genuinely collide and must always carry their scope, never just the file:**

- **Task and question numbers (`T1`, `Q1`) exist in *every* stage plan** and mean different things.
  Always "Stage 1 T2", never "T2".
- **`A-nn`, `M-nn` and `I-nn` exist in every testing guide** — "Stage 7 guide I-11", never "I-11".
- **`R-1`…`R-9`** (ribbon criteria) versus **`R1`…`R8`** (project risks) — one hyphen apart.
- **`A-nn`** (test cases) versus **`A1`…`A7`** (assumptions) — likewise. `A-31` and `A3` are unrelated.
- **`S1`…`S4`** (severities) versus **S1, S2 …** as shorthand for *Stage 1, Stage 2* — spell the stage
  out when both could be meant.

### How to write it, once you know where it goes

Each rule below cost this project a defect or a wrong decision; the incident is named.

1. **Fix the owning document; never re-decide a fact locally.** A second copy is a future
   contradiction — one gets updated and nothing says which. *(This file carried a 749-line duplicate
   of `Implementation-Plan.md` §4 until 2026-09-06; the copy was already the staler one.)*
2. **Re-measure rather than remember.** Every count — tests, cases, files, includes, waivers,
   catalog keys — is re-derived from the tool or the tree in the same change that quotes it. Prefer
   naming the command over pasting its output. *(The catalog, target, waiver and include censuses
   have each drifted; on 2026-11-22 the ribbon's group count had been quoted from a tool line that
   was itself wrong, Stage 7 guide I-33.)*
3. **A figure from a named run is history, not status.** *"Run 32785493072: 334/334"*, never *"the
   suite is 334"*.
4. **Do not write a forward-looking sentence that nothing re-derives.** *"Next action: T15"*,
   *"blocked on golden baselines"*, *"the mechanism already exists"* — each reads as settled long
   after it stops being true. **A deferral's note about how it will be fixed is a guess by someone
   who did not build it**: record what is absent and who owns it, not the repair. *(Stage 2 I-10;
   Stage 2 T17 found three such claims stale at once.)*
5. **State what a green result actually claims, wherever it is quoted** — *"rasterizes our own
   generated corpus the same way it did at capture"*, never *"rendering is correct"*. *(D2-11.)*
6. **Record the measurement and the reasoning, not just the conclusion.** *"`workerCount` is 1"* is
   unactionable; *"1, because eight workers buy 5 % while p95 does not improve"* survives the next person
   who wants to raise it.
7. **Verify a doc change by reading the thing it was meant to change** — the rendered diff, the
   regenerated file, the tool's output — never by re-reading your own edit. *(Stage 2 I-16: a
   `.gitattributes` fix whose own comment claimed in the present tense that it worked never had, for
   four days.)*
8. **Cite every label with its home on first use** (*Citing a label*, above), and **correct a stale
   claim in place** rather than appending a newer sentence beneath it.
9. **Documentation of a message names its catalog key, never the English string** — `core/` holds no
   user-facing English. *(Convention 5.)*
10. **Never put a backslash through a shell here-document.** The agent's Bash tool collapses `\\`
    to `\` on the way in, so a script that escaped a Windows path correctly writes BACKSPACE, CARRIAGE
    RETURN, BELL or VERTICAL TAB into the file, and a terminal shows nothing wrong. Edit with the
    Edit/Write tools, or build the backslash as `chr(92)` in a script written with Write.
    `gates.text_bytes.*` refuses the result. *(Stage 4 guide I-22: four paths, five weeks.)*
11. **The status table at the top of this file is REPLACED, never appended to.** When a row changes,
    the figure it held is already in its owner (the task's row in `Implementation-Plan.md` §4, the
    guide's status line); write the new one in its place, with no *"Before that, …"* chain and no
    re-derivation history in parentheses, and no per-task description — the *Stage* row names the
    stage, its sign-offs and its open issues, and points. A new capability goes to
    `Shipped-Surface.md`, not here. *(By 2026-10-16 the Tests cell alone held 32 KB of superseded runs
    and this file had reached 158 KB, half of it the status and history it says it does not carry;
    by 2026-11-22 the Stage cell had regrown to 6 KB of per-task history and was cut back.)*

---

## How a stage is worked

### Plan → testing guide → code

**As soon as a stage's plan exists in `Implementation-Plan.md`, write that stage's
`Stage<N>-<Area>-Testing-Guide.md` — before any of the stage's code.** The plan says what gets built;
the guide says how we will know it works. Writing it first is what keeps verification from being
reverse-engineered out of whatever happened to get implemented. Use the vendored `testing-guide`
skill for the shape. One file per stage, holding **both** of these:

| Part | Who runs it | What goes in it |
|---|---|---|
| **Automated — I run it** | Claude, in-session | Everything I can execute and read the result of: the `checks` target, the stage's new `ctest` suites *and every prior stage's*, golden-image and round-trip suites, `portable-asan` / `portable-fuzz` where they apply, and `tests/bench` figures where the stage carries a measurement (A2). Each case names the exact command and its pass condition, so a run either passes or yields a specific failure — never "looks fine". |
| **Manual — you run it** | The user, on real hardware | Only what genuinely cannot run headless: window/ribbon behaviour, multi-monitor and mixed-DPI, input devices, shell integration, printing, scanning, physical tokens. Numbered cases with ID · Goal · Pre · Steps · Expect · If-it-fails, so a result is reproducible and a failure is reportable without a conversation. |

- **If it can be automated, it belongs in the automated part.** The manual part is the residue, and
  it should shrink as the harness grows; a manual case that could have been a test is a defect in the
  guide, not a fact about the product.
- I run the automated part and report **actual** output. A failing suite is reported as failing, with
  the output — never smoothed over, never declared fixed without a re-run.
- I hand you the manual part and **never mark a manual case passed on your behalf.** "Automated green,
  manual not yet walked" is a legitimate and useful state to report; "done" is not, until you say so.
- The guide is written from the plan and corrected in the same change as any later design shift, like
  every other live document here.

Verification specifics live in `Tech-Stack-Plan.md` §9; the five-layer test strategy (unit, golden
image, corpus round-trip, fuzz, manual guides) plus `tests/bench/` is in `Implementation-Plan.md` §2.

### Manual walks

Stage 0's three S1s all came from manual cases no automated run could reach, and Stage 1 repeated the
lesson from both directions: the user's **M-01** walk found `Tab` visiting the ribbon groups in
collapse-priority order rather than visual order — invisible to a green offscreen run — and that
finding was then *automated*. **Write the manual half for what the harness structurally cannot see;
when a manual finding turns out to be measurable, move it.** Every manual case in this project was
walked and signed off by the user: **I do not mark a manual case.** Before handing a walk over, sweep
its chords for system-wide hotkeys (`Runbook.md` → *Traps → The real desktop*).

**A manual walk works inside `tests/`, and nowhere else.** Every `M-nn` case's working folder is
`tests\manual\<case>` under the repository root
(`D:\Users\squirrel\Documents\SideProject\RawPage\tests` on this machine) — the copy of the
corpus file being edited, what the product saves over it, and anything read back afterwards. Not the
Desktop, not `Documents`, not `%TEMP%`: a walk that scatters its files leaves nothing for the next
person to re-read when a result is disputed, and a walk must never edit the corpus file itself, which
is generated and checked byte-for-byte. `tests\manual\.gitignore` keeps the artifacts out of the
history while the folder stays tracked. **This binds the manual half only** — CTest's working
directory and the scratch directories tests create for themselves are unchanged. Launch a walk's
build with `.\scripts\run.ps1` (`Runbook.md` → *Commands → The product's own diagnostics*).

### Definition of Done for any stage

Code complete · `checks` clean · `ctest` green including all prior stages · golden and round-trip
suites green · the stage's testing guide **written from its plan before the code**, its automated
half run green by me and its manual half walked and signed off by you · no open S1/S2 issue ·
`Architecture-FileMap.md` rows flipped ○ → ✅ in the same change · `Implementation-Plan.md` status
block updated to reality, deviations included.

### Commit messages

**Adopted 2026-10-01**, from [joelparkerhenderson/git-commit-message](https://github.com/joelparkerhenderson/git-commit-message/).
Until then every commit here put its whole message on the summary line, so `git log --oneline`
printed a paragraph per commit (`33152c4` is the last of them). Earlier commits are not rewritten.

- **The summary line: at most 50 characters, capitalized, starting with an imperative present-tense
  verb, and with no closing period.** Write `Add the text index and search`, not
  `added text index.` and not `Stage 5 T6, 2026-10-01: SearchQuery, SearchEngine and …`.
- **The verb says what kind of change it is.** Use one of these:
  - **Add** / **Drop**: create or delete a capability (a feature, a test, a dependency).
  - **Fix**: fix an issue (a bug, a typo, a misstatement).
  - **Bump**: raise a version.
  - **Make**: change the build, the tools or the infrastructure.
  - **Start** / **Stop**: begin or end doing something (a toggle, a flag).
  - The **pure** verbs are a promise that the commit does nothing else:
    - **Optimize**: performance only.
    - **Document**: documentation only.
    - **Refactor**, **Reformat**, **Rearrange**, **Redraw**, **Reword**, **Revise**: only that kind of change.
    - **Refresh**: test data, keys and the like.

  A commit that touches behaviour is not `Document` however much of it is prose.
- **No tags in the summary.** No `docs:`, no `[bug]`, no issue or task label. The stage task, its
  date and its home go on the **first line of the body**, for example
  `Stage 5 T6 (Stage5-TextSearch-Plan.md §6), 2026-10-01.`, so `git log --grep "Stage 5 T6"` still finds it.
- **A blank line, then the body, wrapped at 72 columns.** Atypical text is left unbroken and may run
  longer: a test name, a path, a command, measured output, a URL.
- **The body says what changed and why**, and carries what this project's commits always have:
  - what was measured, with its figures;
  - the test counts, as a figure from a named run (rule 3 of *How to write it*);
  - the planted controls, and any that stayed green;
  - the deviations;
  - which documents were updated.

  It summarizes and points. The facts stay with the documents that own them (the routing table),
  and every label cites its home (*Citing a label*).
- **No trailers unless the user asks for them**: no `Co-authored-by`, no attribution lines. A reference
  to anything outside the repository is a fully qualified URL in the body (`See: https://…`).
- **Check the summary's length before committing:** `git log -1 --format=%s` after
  the commit, or count it before. Amend only a commit that has not been pushed.

---

## Commands

**`cmake`, `ninja` and `g++` are not on this machine's `PATH`.** Dot-source the environment first;
a command that works only *without* it is itself a finding.

```powershell
. .\scripts\env.ps1
cmake --preset x64-release
cmake --build --preset x64-release --target checks    # the four gates; CI runs this BEFORE compiling
cmake --build --preset x64-release
ctest --preset x64-release --output-on-failure        # the whole suite, -j 8 from the preset (convention 25)
ctest --preset x64-release -R "^platform\."          # one suite, by its CTest NAME (regex), never its file
.\build\x64-release\bin\rawpage_tests.exe "[keybindings]"   # one binary, by TAG
cmake --build --preset gates; ctest --preset gates   # build the gates tree FIRST: nothing else builds it
.\scripts\run.ps1 <args>                              # launch the product and WAIT; -Preset x64-debug for debug
```

**Presets:** `gates` (tools + gate fixtures only, **no Qt and no vcpkg** — what CI runs first),
`x64-debug`, `x64-release`, `arm64-release` (a placeholder that refuses to configure — open decision
O6), plus the two Linux ones, `portable-asan` and `portable-fuzz`. Each preset owns its own tree
under `build/<preset>`.

**Everything else is [`claude-plan/Runbook.md`](claude-plan/Runbook.md) → *Commands*** — the six test
targets and why each is separate, the named single suites and the real-desktop cases, the gates one
at a time, the product's own diagnostics, the corpus, golden baselines, benchmarks and fuzzing. Read
its section before running one of those.

## Traps — each one cost a session

**The traps are [`claude-plan/Runbook.md`](claude-plan/Runbook.md) → *Traps***, by subject: building,
running the suites, writing a case that composes the product, planted controls, running `rawpage.exe`
from PowerShell, the real desktop, measuring. **Read the subject's section before doing that thing.**
The ones that bite every session, a line each:

- **A debug binary run without `scripts\env.ps1` prints nothing and exits `-1073741515`** — a DLL not
  found, not a test result.
- **A failing run's output survives only until the NEXT run**, in
  `build\<preset>\Testing\Temporary\LastTest.log` — copy it before re-running anything.
- **An `x64-debug` relink spends minutes in one link** (`rawpage_ui_tests.exe`: 269 s on 2026-10-28,
  about 26 minutes on 2026-12-23) — while iterating, build only the target being tested.
- **A warning census needs `--clean-first`**; an incremental build's is inherited.
- **A `rawpage.exe` left open blocks the release link and makes a case SKIP** — close the window,
  never kill it (a kill leaves a recovery journal).
- **Planted controls:** never while another preset builds; a plant that does not COMPILE leaves the
  old binary passing; a Catch2 filter that matches nothing exits non-zero and reads as *fired*.
- **The real desktop:** run only the tagged cases on `QT_QPA_PLATFORM=windows`, with the user's hands
  off the desktop — two replace the system clipboard; sweep a walk's chords for system-wide hotkeys
  before handing it over.
- **PowerShell neither waits on `rawpage.exe` nor captures its output** — launch with
  `scripts\run.ps1`, read a diagnostic through `cmd` redirection.
- **Measuring:** a case grading a duration is `[run-serial]` (convention 25); a bench writes to a
  FILE, runs alone, and its control column is read first — this machine reads at two speeds.
- **A case composing the product points its recovery, session, stamp and profile roots at scratch
  directories**, or it writes into — and is offered — the runner's own.
