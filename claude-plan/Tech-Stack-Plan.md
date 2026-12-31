# RawPage — Tech Stack, Architecture & Mutation Foundation Plan

## 1. Context

**RawPage** is the Windows-first desktop PDF editor whose full capability surface is catalogued in
[`Features.md`](./Features.md) — view/find, create/export, dual-mode editing, review & annotation,
assembly, forms, and security & signing. This document locks the decisions that are **expensive to
reverse** and must therefore be made before any code exists. It answers five specific questions:

1. **What is it built with?** — language, UI toolkit, PDF engine, build system.
2. **What is the license posture?** — what obligations we take on, and what we must never do.
3. **What is the layer shape?** — the directory layout and the one dependency direction.
4. **How does the document change?** — the single cross-cutting concern that shapes everything:
   *every mutation of a PDF must be a reversible, journalled command, and no UI or core code may
   touch the PDF's bytes directly.* Getting this wrong is unrecoverable at scale; a PDF editor that
   grows ad-hoc mutation paths cannot deliver reliable undo, incremental save, crash recovery, or
   signature-integrity guarantees.
5. **What do we build first?** — the thin vertical slice that retires the most architectural risk.

It deliberately does **not** produce a file-by-file map (that is
[`Architecture-FileMap.md`](./Architecture-FileMap.md)) or a build sequence (that is
[`Implementation-Plan.md`](./Implementation-Plan.md)).

---

## 2. Decisions (confirmed)

| # | Decision | Status |
|---|---|---|
| D1 | **Language:** C++20, **MinGW-w64 GCC 13.1.0** — the compiler Qt ships in `C:\Qt\Tools\mingw1310_64`, `x86_64-w64-mingw32`, **SEH** exceptions, **posix** threads, **msvcrt**-based. `-std=c++20 -Wall -Wextra -Wpedantic -Wshadow -Wnon-virtual-dtor`, x64 first, arm64 as a second target (see R8). Pinned exactly, not "13.x or newer" — §6.3. | ✅ Confirmed |
| D2 | **UI toolkit:** **Qt 6.11.1, Widgets** (not QML), **dynamically linked** under **LGPL-3.0**, from the official binary install at `C:\Qt\6.11.1\mingw_64`. | ✅ Confirmed |
| D3 | **PDF engine:** **PDFium** (BSD-3-Clause), used for parsing, rasterization, text extraction, and form-field rendering — wrapped behind our own facade, **plus a first-party COS object/write layer** for the mutations PDFium does not expose. | ✅ Confirmed |
| D4 | **License posture:** RawPage's own source is **proprietary and closed**. This is compatible only because Qt is dynamically linked under LGPL-3.0 and every other dependency is permissive (BSD/MIT/Apache-2.0). **No GPL or AGPL dependency may ever enter the tree** — this specifically rules out MuPDF, Ghostscript, Poppler-with-GPL-linkage, and Xpdf. | ✅ Confirmed |
| D5 | **Headline cross-cutting design:** **mutation-through-commands** — every change to a document is a `Command` object applied to `core::Document` through `core::CommandJournal`; nothing else may mutate a document, and no `ui/` or `core/` code may call the PDF engine's write APIs. Persistence is by **incremental save** (append a new cross-reference section) with full-rewrite Save-As as the compaction path. | ✅ Confirmed |
| D6 | **Secondary locked convention:** **strings-out-of-code** — no user-facing literal in source; all UI text goes through Qt's `tr()` into `.ts`/`.qm` catalogs, shipping `en`, `zh-TW`, `zh-CN`, and `ja` from the first release. Enforced by a CI lint, not by discipline. | ✅ Confirmed |
| D7 | **Build:** CMake ≥ 3.25 with presets, **vcpkg in manifest mode** (triplet `x64-mingw-dynamic`) for third-party dependencies, Ninja generator. Qt itself comes from its **official Windows MinGW binary build**, not from vcpkg. The Qt installation supplies the whole toolchain — compiler, CMake 3.30.5, Ninja 1.12.1, `windeployqt` — so a build machine needs nothing else. | ✅ Confirmed |
| D8 | **Packaging:** MSI (WiX v4) for administrative deployment, plus a per-user MSIX. Qt libraries deployed via `windeployqt` as **replaceable DLLs beside the executable** — never statically linked, never bundled in a way that prevents relinking. The **GCC runtime DLLs** (`libstdc++-6`, `libgcc_s_seh-1`, `libwinpthread-1`) ship beside them, also dynamically. | ✅ Confirmed |
| D9 | **Testing baseline:** Catch2 v3 for unit tests, a first-party golden-image harness for rendering, a corpus round-trip harness for save fidelity, and libFuzzer over the COS parser. **GCC has no libFuzzer and MinGW has no sanitizer runtime**, so the sanitizer and fuzz gates run on a portable non-Windows CI job over `core/` and `pdf/cos/` — §6.3, R7. | ✅ Confirmed |
| D10 | **Rendering model:** page content is rasterized **asynchronously into tiles** on a worker pool at the target monitor's physical DPI; the UI thread never parses or rasterizes. | ✅ Confirmed |

---

## 3. Evidence informing the choices

### 3.1 What the reference product tells us (documented, verifiable)

Right PDF Professional's own user manual ([S1, S2 in `Features.md`](./Features.md#sources)) is
strong evidence about the *shape* a shipping peer in this category needs, independent of its
implementation:

| Observation from the manual | What it implies for our stack |
|---|---|
| The product ships a **virtual PDF printer**, **Office add-ins** for five applications, **browser extensions**, **scanner acquisition**, **Windows certificate-store signing**, and **Azure Information Protection** support. | The OS-specific surface is large and unavoidable, but it is all *peripheral* — none of it is in the document-editing path. This is exactly the case for a thin, wide platform abstraction (§4.3) rather than a deep one. |
| It has a **dual-mode editing model** — a fixed-layout Review mode and a reflowable Write mode reached via *Convert to Writable*, with a one-way *Prevent Further Edits* finalization. | Two genuinely different document representations coexist. Our architecture must treat "the reflowable rendition" as a **separate model** with an explicit conversion at each boundary, not as a mode flag on one model. This directly shapes `core/` (§4.2). |
| It has a separate **Server** edition and an **SDK**. | Their engine is clearly usable headlessly, i.e. separated from their UI. We take the same constraint as a hard rule: `core/` and `pdf/` must build and run with no UI and no display. |
| It ships **batch processing**, a **command-line converter**, and **watched folders**. | Every document operation must be invocable without a window. A command/action layer that the UI merely *drives* is therefore not a nicety; it is required by the feature set. |
| It supports **OCR, portfolios, 3D (U3D/PRC), multimedia, and full-text catalog indexing**. | These are large, separable subsystems. They must be able to arrive late without reshaping the core — which argues for interface-mediated subsystems (`IOcrEngine`, `IIndexer`) declared early even when unimplemented. |

### 3.2 Why PDFium, specifically

| Candidate | License | Verdict |
|---|---|---|
| **PDFium** | BSD-3-Clause | **Chosen.** Permissive, so it imposes nothing on our source. It is the engine inside Chrome and Edge, which means its parser has absorbed more adversarial real-world input than any alternative — decisive for a product that must open damaged files without crashing. It gives us parsing, rasterization, text extraction with positions, and AcroForm rendering. |
| MuPDF | AGPL-3.0 or commercial | **Rejected on license (D4).** Excellent engine and a cleaner API, but AGPL would force RawPage's own source open. The commercial license is a viable alternative only if we ever revisit D4. |
| Poppler | GPL-2.0/3.0 | **Rejected on license (D4).** |
| Foxit / Apryse SDK | Commercial, per-seat royalty | **Rejected for now.** Would deliver far more out of the box (OCR, conversion, signing) but binds the architecture to a vendor object model and adds a recurring per-seat cost to every copy sold. Kept as a documented fallback for a specific subsystem (see §9 open risk R3). |
| Write our own parser | — | **Rejected as the primary engine.** Years before matching a browser engine's tolerance for malformed files. |

**Where PDFium is not enough, and what we do about it.** PDFium is a *viewer* engine. Its public
API can render, extract text, fill forms, and do coarse page manipulation, but it does **not** offer
what an editor needs: byte-preserving incremental save, arbitrary indirect-object editing,
annotation appearance-stream authoring, redaction of content-stream operators, encryption
re-keying, or cross-reference repair with a report. Therefore **D3 splits the engine in two**:

- `pdf/render/` — a thin facade over PDFium for **read and raster** only.
- `pdf/cos/` — our **own** COS (Carousel Object System) layer: lexer, object model, cross-reference
  table and stream parsing, filters, encryption, and an **incremental writer**. This is the part we
  own outright, and the part the fuzzer targets. **The object model as built is ONE variant type,
  `CosObject`, not a class per kind** — this sketch said `CosDict`/`CosArray`/`CosStream`/`CosRef`
  until Stage 2 T6 built it, and a hierarchy would have bought a vtable and an ownership question
  in exchange for nothing, since every kind is a value and none has behaviour of its own. `CosRef`
  and `CosStreamData` survive as plain structs inside it.

This split is the single most consequential technical decision in the document, so it is called out
explicitly: **we read through PDFium and write through our own code.** Both are hidden behind
interfaces that `core/` declares, so either half can be replaced.

### 3.3 Assumptions that are NOT yet verified

The following are *inferences*, not measurements. They are recorded here so they are not later
mistaken for evidence, and each has a concrete way to settle it. **Stage 0 owes this verification.**

| # | Unverified assumption | How to settle it |
|---|---|---|
| A1 | Right PDF's Write mode is a first-party reflow engine rather than an embedded third-party word processor. | Inspect an installed copy's binaries and dependency list; check for a known word-processing engine's DLLs. |
| ~~A2~~ | **PDFium's `FPDF_RenderPageBitmap` throughput is sufficient for smooth 60 Hz scrolling of a text-heavy A4 page at 200% on a 150 %-scaled 4K monitor with an 8-worker pool.** | ✅ **SETTLED — `go`, on BOTH measurements D2-1 required.** Probe 2026-09-01 (T3): p95 **0.532 ms** of engine service time per tile, 25–31× headroom — and it found the pool is not eight threads. **Product 2026-09-06 (T18)**: through the shipped scheduler and cache, a 1920×1080 viewport at A2's own 288 dpi has a p95 **queued latency of 14.18 ms against 16.667 ms — 1.18× headroom**, at a per-tile cost of **0.356 ms**. **Corrected 2026-09-14:** that latency went through a benchmark pump that delivered only on a ~15.6 ms timer tick, so it was an upper bound (I-41 (`Stage2-Rendering-Testing-Guide.md` §8)). Behind the benchmark's new latency control it is p95 **13.03–13.20 ms, about 1.27×**, at 0.343–0.347 ms a tile. The verdict is unchanged. Both figures are below; **they measure different quantities and the gap between 31× and 1.18× is the whole reason D2-1 asked for two.** **Re-asked at Stage 4 T2 (2026-09-19) for the workload that stage creates — `go, with named custom work`:** with a split view and a thumbnails pane streaming at `Speculative` on the same worker and cache, the viewport's p95 is **10.59–10.74 ms, about 1.55×**, and the named work is T11's, not the pane's. **Built 2026-09-21 at T11 and MEASURED 2026-09-23 at T14, through the shipped panes: `go`, plainly.** Over the real `ThumbnailsPane`, `SplitViewContainer` and `TilePresenter` the viewport's p95 is **7.03–8.56 ms, about 1.95–2.37×**, and the two-window column that cost T2 its plain verdict — 18.91–19.33 ms then — is **4.01–4.75 ms** now that a background window queues at `Prefetch`. The section below holds both, and it keeps them apart: **the bench figure and the product figure are D2-1's pair one level up, and the product's is lower for a structural reason rather than a comfortable one.** **`platform::IAcceleratedSurface` is answered there: not built.** **A2 AT STAGE 6 (Stage 6 T4, 2026-10-05): `go, with named custom work`** -- the user's choice: an annotation edit makes the engine reload the composed revision (D6-2), and the reload is cheap (p95 2-4 ms), but redrawing a page that carries hundreds of annotations is not; the named work was built in T4 and **the figures are still outside that guide's §3.1** -- and **re-read through the shipped surfaces at T15 (2026-10-20), still outside**: the scrolling pane p95 21.9–29.4 ms beside the shipped pencil, edit-to-pixels p95 201–505 ms. The verdict stays, the user's choice again, and the two remaining causes are `DW-4` (`Deferred-Work.md`) -- the section below. |
| ~~A3~~ | **Qt Widgets can deliver a ribbon, tear-off document tabs, and dockable auto-hiding panes without a commercial ribbon library.** | ✅ **Settled 2026-08-23 — `go, with named custom work`. See below.** Every remaining criterion is met: R-1…R-7 and R-9. R-8 was **withdrawn**, not failed, when accessibility was removed from the product. The fallback (a first-party ribbon widget) is not in play. |
| ~~A4~~ | **Incremental save can preserve the original bytes closely enough that a signature applied before an unrelated later edit still validates.** | ✅ **SETTLED 2026-10-20 — `go`, on both the probe and the product, over RawPage's generated signatures only.** The product's integrity half is Stage 3 T13's and Stage 6 T3's, its Acrobat half Stage 3's M-03 product walk (the rotation control) and Stage 6's M-03 (the permitted edit and the certification control), each below. **Measured twice** (`Stage3-Mutation-Plan.md` D3-1): a probe over `pdf/cos/IncrementalWriter` alone at Stage 3 T2, and the product's own Save at T13, each over the four generated files in `corpus/signed/` judged by OpenSSL for integrity and Acrobat for policy (D3-2). **The edit Acrobat grades is a comment** — a change these signatures' policy permits — because Acrobat rejects a page rotation after them from any writer (Stage 3 guide I-06, decided by the user 2026-09-14); the rotation is kept as a control, and OpenSSL judges integrity after both. Graded on the scale fixed before measurement in `Stage3-Mutation-Testing-Guide.md` §3, and bounded to **RawPage's generated signatures**. **PROBE, 2026-09-14 — `go`.** Over all eight outputs (a comment and a rotation into each of the four files), read back from disk: every byte of each original is unchanged at the start of the written file, so every signed range is; each edit re-reads through `pdf/cos/`; and `openssl cms -verify` rejected **16 of 16** flipped-byte copies and then verified **8 of 8** signatures (`unit.a4_probe.openssl`; OpenSSL 3.5.6 here, 3.0.13 and 3.5.4 in CI run 34834009577 for the rotation set). Those are the guide §3 criteria (1) and (2). **What Acrobat has already said (the first walk, I-06):** the ROTATION is *"INVALID … altered or corrupted"* from our writer and from an unrelated one alike, and our writer's update adding a COMMENT to `approval.pdf` leaves *"the revision … covered by this signature … not altered; however, there have been subsequent changes"*. **Criteria (3) and (4), from the user's M-03 probe re-walk the same day:** `comment\approval.pdf`, `comment\approval-xrefstream.pdf` and `comment\approval-then-update.pdf`, each after **Validate Signature**: *"The revision of the document that was covered by this signature has not been altered; however, there have been subsequent changes to the document"* (validity UNKNOWN, identity unknown — the self-signed test certificate, as expected). `comment\certified-nochanges.pdf`: *"Document certification is INVALID. The document has been altered or corrupted since the Certification was applied … no changes are allowed"*. All four in `rotate\`: *"Signature is INVALID … altered or corrupted"* (the certified one as *"Document certification is INVALID"*). So every approval signature's signed revision is unaltered after a permitted edit written by `IncrementalWriter`, over a classic table, an xref stream with the page lifted out of an object stream, and a file that already had an unsigned revision — and both controls were flagged, so that was a judgement. **The append model stands, over RawPage's generated signatures** (one signer, RSA-2048, PKCS#1 v1.5, SHA-256, self-signed, no timestamp or PAdES profile): it says nothing about signatures from other producers. **And the probe's edit was hand-built**: which object an edit changes is `pdf/ops/`' decision from T3, and the claim about RawPage's own Save is T13's. **PRODUCT (T13), 2026-09-17 — PARTIAL, in these words: criteria (1) and (2) are MET through the product; the rotation half of criterion (4) is MET by the user's M-03 product walk (2026-09-17); criterion (3) through the product is Stage 6's.** `render.a4_product.openssl` (guide A-57): each of the four `corpus/signed/` files opened by the shipped backend, page 1 rotated by `RotatePageCommand` through `CommandJournal` and `MutationSinkImpl`, and saved by `SaveCoordinator` through `RevisionWriter` and the real `WinDurableFiles` into `build\x64-release\a4-product\`; the opened bytes asserted to be the prefix of the file read back from disk; then OpenSSL 3.5.6 over the four files on disk: *"all 8 flipped copies rejected"*, *"signature check ok: 8 of 8 controls rejected, 4 of 4 signatures verify"*. **Measured after Stage 3 guide issue I-12's writer change** — `IncrementalWriter::protectOriginal`, which runs before every append — so it is a figure about the writer that ships, not the one T8 measured. **The product's Acrobat grading, M-03's product walk (the user's, 2026-09-17):** copies of the four `corpus/signed/` files, each opened in `rawpage.exe`, page 1 rotated 90° with `Ctrl+R`, saved with `Ctrl+S`; Acrobat reported every one *"Signature is INVALID"*, as it did the probe's `rotate\` set. **Read afterwards from the saved files:** each original an unchanged prefix; OpenSSL 3.5.6 *"8 of 8 controls rejected, 4 of 4 signatures verify"*; and **each appended update byte-identical to the probe's `a4-probe\rotate\` update for the same file** (337, 420, 337 and 337 bytes) — so what `IncrementalWriter` wrote by hand at T2 is what RawPage's Save writes. A rotation is what Acrobat rejects after these signatures from any writer (I-06), so this is a control, not a verdict on the append model; a permitted edit through the product is Stage 6's first annotation command. The bound is the probe's: RawPage's generated signatures only. **THE PERMITTED EDIT THROUGH THE PRODUCT, AUTOMATED HALF (Stage 6 T3, 2026-10-05) — criteria (1) and (2) MET.** `render.a4_product.annotation.openssl` (`Stage6-Annotations-Testing-Guide.md` A-33): each of the four `corpus/signed/` files opened by the shipped backend, a highlight added on page 1 by `AddAnnotationCommand` through `CommandJournal` and `MutationSinkImpl`, its `/AP` drawn by `AppearanceStreamBuilder`, saved by `SaveCoordinator` and the real `WinDurableFiles` into `build\x64-release\a4-product-annot\`; each opened file the prefix of the file read back from disk, and each reopened FRESH by the shipped backend with the engine and the first-party reader agreeing on every page's `/Annots` and the highlight in the store by its `/NM`; then OpenSSL 3.5.6: *"all 8 flipped copies rejected"*, *"signature check ok: 8 of 8 controls rejected, 4 of 4 signatures verify"*. The bound is unchanged: RawPage's generated signatures only. **ACROBAT HALF, the user's walk of `Stage6-Annotations-Testing-Guide.md` M-03 (2026-10-20) — criterion (3) and the certification half of (4) MET through the product, so the PRODUCT verdict is `go`.** Copies of the four `corpus/signed/` files, each opened in `rawpage.exe`, a sticky note added on page 1 with `Ctrl+Alt+M` (`AddAnnotationCommand`, as A-33's highlight), saved with `Ctrl+S`; Acrobat 26.2.21931 after **Validate Signature**: `approval.pdf`, `approval-xrefstream.pdf` and `approval-then-update.pdf` each *"The revision of the document that was covered by this signature has not been altered; however, there have been subsequent changes to the document"*, the change listed as *Annotations Created*, *"Text annot on page 1"*, and *View Signed Version* without the note; `certified-nochanges.pdf` *"Document certification is INVALID. The document has been altered or corrupted since the Certification was applied"* — the control flagged, so the three were a judgement. Read afterwards: each original an unchanged prefix of its output. The bound is the probe's: RawPage's generated signatures only, nothing about other producers'. |
| ~~A5~~ | vcpkg has serviceable ports for every dependency in §6 at the versions we want, **on the `x64-mingw-dynamic` triplet**. | ✅ **Resolution settled 2026-08-18 — see below.** Build fidelity remains partly open. |
| ~~A6~~ | **PDFium can be consumed from a GCC-built binary.** ✅ **Settled 2026-08-18 — see below.** ~~ The `FPDF_*` surface is a **C** API and x64 Windows has a single calling convention, so a PDFium **DLL** — however it was compiled — is linkable from `g++`; only C++ objects, exceptions, and CRT handles crossing the boundary would break, and the facade in `pdf/render/` passes none of them.~~ | Stage 0: link a trivial `FPDF_InitLibrary`/`FPDF_LoadDocument` program against a prebuilt `pdfium.dll` (generating a `.dll.a` with `gendef` + `dlltool` if no import library is shipped) and open a corpus file. **If a DLL build cannot be obtained or built, the fallback is to build PDFium from source with its own clang toolchain and emit a DLL — not to switch the engine.** A static MSVC `pdfium.lib` is *not* an option. |
| ~~A7~~ | **Our GCC and Qt's GCC are ABI-compatible.** | ✅ **Settled 2026-08-17 — see below.** |

**A3, measured and walked 2026-08-23, Stage 1 task T2 — EIGHT AND A HALF OF NINE.** The throwaway
`tools/spike-ribbon/` (**deleted at T10**, its techniques now `ui/shell/Ribbon`) builds a ribbon out of plain `QWidget` composition plus **one custom `QLayout`**
and runs the four criteria that have a defined right answer. The verdict scale is
[`Stage1-AppShell-Plan.md` §5.3](./Stage1-AppShell-Plan.md#53-the-a3-spike--criteria-fixed-before-it-starts):
*go* · *go with named custom work* · *no-go*.

| # | Criterion | Judged by | Result |
|---|---|---|---|
| **R-1** | Large / split / small-button-rows / gallery / combo on one baseline grid | Person, vs. a reference (P-4) | ✅ **Met.** Signed off by the user 2026-08-23 against the P-4 reference (M-01) |
| **R-2** | A group collapses to a popup button and re-expands, 20 crossings, no thrash | Machine | ✅ **Met, with named custom work.** 20 identical sweeps; collapse count 0 → 4, monotone in each direction; ribbon height constant at 122 px |
| **R-3** | Tabs overflow to a chevron | Person | ✅ **Met, with named custom work.** Signed off 2026-08-23 (M-01) |
| **R-4** | A contextual tab appears and disappears without changing ribbon height or flickering the strip | Machine (height), person (flicker) | ✅ **Met.** Machine: 60 show/hide cycles, constant 122 px, active tab kept. Flicker at 60 Hz signed off by the user 2026-08-23 (M-01) |
| **R-5** | `Alt` key tips two levels deep, `Esc` dismisses | Person, keyboard-only | ✅ **Met — and re-judged against the SHIPPED ribbon on 2026-08-31, which is the reading that counts.** Signed off 2026-08-23 (M-01) over the **T2 spike**, whose own `Alt` handler the shipped ribbon never inherited: `Ribbon` drew key tips from T10 and nothing raised them, because `AppRibbonKeyTips` was bound to `Alt` and never registered — so from T10 until 2026-08-31 **the product could not do what this row claimed**, and the claim was true only of a tool that had been deleted (**I-42**, `Stage1-AppShell-Testing-Guide.md` §8). Registered, letters moved out of the tab titles and into the catalog so they are typable in `zh-TW` as well, and walked by the user on the shipped ribbon. **The A3 verdict is unaffected**: the criterion asks whether Qt Widgets *can* host two-level key tips, and the spike answered that — what was wrong was this row's description of the product, which is the same correction T15 made for R-9 |
| **R-6** | Correct at 100 / 150 / 200 %, **including a per-monitor change while running** | Person, two monitors | ✅ **Met, and now on both halves.** Signed off 2026-08-23 (M-02) for the ribbon, including the live per-monitor scale change, and **completed 2026-08-30** when M-02 was re-walked in full against the shipped shell — sidebar, floating pane and Preferences across two monitors, all four steps, no findings. The scope note this row used to carry is discharged rather than still pending |
| **R-7** | `F9` collapses to the tab strip and restores, preserving the active tab | Machine, confirmed by hand | ✅ **Met.** 122 px → 26 px → 122 px, active tab preserved; also walked 2026-08-23 (M-01) |
| ~~**R-8**~~ | ~~Every control `Tab`/arrow reachable and announced with a name and a role~~ | — | ⤵ **Withdrawn 2026-08-23** when accessibility was removed from the product (see [`Features.md` → *Removed from scope*](./Features.md#removed-from-scope--accessibility-2026-08-23)). The *announced with a name and a role* half is gone with it. The `Tab`-reachability half survives as **keyboard operability**, which is retained and is asserted by the spike's focus-order self-test — see the third item under *named custom work* below |
| **R-9** | A tab switch inside one 60 Hz frame | Machine, measured | ✅ **Met with room to spare, and measured twice against two different subjects.** At **T2**, over the throwaway spike: p50 **0.13 ms** · p95 **0.28 ms** · max **0.63 ms**. At **T15**, over the **shipped** ribbon — 9 tabs, 49 groups, **192 controls** — through `tests/bench/bench_ribbon`: p50 **0.442 ms** · p95 **0.471 ms** · max **0.504 ms**, against a 16.667 ms budget, i.e. **35× headroom**. The second figure is the load-bearing one: a spike's ribbon is as small as the spike's author made it, and this criterion is a claim about the product. The T15 run splits the cost — switch 0.330 ms, layout **0.000 ms**, paint 0.143 ms at p95 — and carries a control (20 resizes across the collapse threshold, 0.783 ms p95) proving that the zero is a fact about the ribbon rather than a dead instrument: **collapse is decided on resize, not on tab switch**, which is exactly what makes a switch cheap. Both figures are offscreen, so both are floors: no compositor, no swap chain |

**The named custom work, so the eventual verdict is not a surprise.** Two of the nine need code Qt
does not ship, and both are *ordinary Qt* rather than a fallback:

1. **R-2 needs a custom `QLayout`** (`RibbonPageLayout`). No stock Qt layout can do this, and the
   reason is structural rather than a gap: `QHBoxLayout` distributes *space* among children, whereas
   collapse changes *what a child is*, decided from the space available. A stock layout has no way to
   ask a child to become smaller **in kind** rather than in degree. Roughly 60 lines.
2. **R-3 needs a custom overflow.** `QTabBar`'s own overflow is a pair of scroll arrows; a ribbon
   uses a chevron with a menu of the hidden tabs. Roughly 30 lines over `QTabBar`.
3. **Keyboard operability needs an explicit tab-order pass**, because (1) is implemented by
   re-parenting. Roughly 15 lines, and it must run on every change of the collapsed set. See the
   finding below — this one was not predicted, and it is the kind of cost that only shows up once
   something is running. *(Originally found under R-8. R-8 was withdrawn with the accessibility
   removal, but this cost was never an accessibility cost: a ribbon whose `Tab` order is scrambled is
   broken for every keyboard user, and keyboard operability is retained.)*

**The finding that came the other way — from the user's eyes, not the harness.** Walking M-01 on
2026-08-23 the user reported that `Tab` ran **Clipboard → View → Tools**, skipping Tools and Styles
until last, while the groups read Clipboard, Tools, Styles, View. Measured rather than guessed at, via
a new `--print-tab-order` dump: the focus order was **exactly the groups' collapse priority**. Collapse
is implemented by re-parenting the content between the group body and a popup; re-parenting appends
the moved subtree to the **end** of the window's focus chain; every group collapses during the first
layout, before the window has its real width, and re-expands in priority order. So Tab order was a
fossil of the order the groups happened to change in.

**This is a durable constraint on T10, not a spike bug.** *Any* collapse mechanism built on
re-parenting has it. It is silent, it only manifests under the collapse sequence that actually
occurred, and no amount of looking at a static window reveals it. The fix is a `setTabOrder` pass over
the groups in visual order whenever the collapsed set changes (`RibbonPageLayout::restoreTabOrder()`),
verified by negative control. It does **not** change the A3 verdict — it is one more piece of named
custom work, and it is the third.

**One finding the self-test caught that eye-judgement would have missed**, and it is the reason R-2
and R-7 were automated rather than left to M-01: hysteresis is not a polish detail. Without a band
between the width at which a group collapses and the width at which it re-expands, those are the same
width, so a slow drag across the threshold oscillates once per frame. The first implementation had no
band and the 20-sweep check failed by disagreeing with itself — the collapse state depended on resize
*history*. A person dragging a window would have called that "a bit flickery" and moved on.

**THE VERDICT: `go, with named custom work`** — the middle rung of the
[§5.3 scale](./Stage1-AppShell-Plan.md#53-the-a3-spike--criteria-fixed-before-it-starts), which is a
**pass**. Qt Widgets host a real ribbon. A custom `QLayout` inside Qt Widgets is ordinary Qt, not a
fallback, and the fallback — a first-party ribbon widget — is not in play. The named work is the three
items above: a collapse layout (~60 lines), a chevron overflow (~30), and a tab-order pass (~15).

**How it was reached, and the one thing to be honest about.** R-2, R-7 and R-9 were machine-measured;
the user walked **M-01** and **M-02** on 2026-08-23 and signed off **R-1, R-3, R-4's flicker, R-5, R-6
and R-7**. The ninth criterion, **R-8, was never walked** — it was *withdrawn* on the same day when
accessibility was removed from the product ([`Features.md` → *Removed from scope*](./Features.md#removed-from-scope--accessibility-2026-08-23)), so the verdict rests on eight criteria rather than
nine. That is a smaller evidence base than the criteria list was designed to demand, and a reader
comparing this verdict to §5.3 should know which rung was removed rather than cleared.

**One scope note that must not be lost — and it is now discharged.** M-02 was first walked against the
spike, which has a ribbon and nothing else, so its non-ribbon half — *"the sidebar, a floating pane,
and Preferences"* at mixed DPI — went untested: `SidebarDock`/`ThemeManager` arrive at T9 and
`LogPane`/`PreferencesDialog` at T14. R-6 was settled *for the ribbon*, which is what A3 asks about,
and the rest was recorded in the guide as a scheduled item rather than an assumption. **The user
re-walked M-02 in full on 2026-08-30** — all four steps against the shipped shell, no findings — so
R-6 now rests on both halves. The note is kept because the shape of it is the point: the verdict said
plainly what it had not seen, and that is what made the debt collectable.

**A2, measured 2026-09-01, Stage 2 task T3 — the PROBE half of D2-1. Verdict: `go`, with one
structural finding that is not about speed.**

`tests/bench/bench_render` over **raw `FPDF_RenderPageBitmap`** — no `RenderScheduler`, no
`RenderCache`, no `TileGrid`, which is the point of measuring early. Input: `corpus/a2-text-page.pdf`,
generated by `corpus/make-a2-text-page.py` — a dense A4 page, 62 text runs and **6,650 glyphs** of
9 pt Helvetica. Device resolution computed from A2's own wording: 200 % zoom on the 150 %-scaled
monitor = **4.00 device pixels per PDF point**, so the page is **2381 × 3368 px**, tiled 512 × 512
into **35 tiles**. 20 timed passes after 3 warm-up passes.

**The machine:** the P-1 rig — 16 cores / 32 threads, a 4K panel at 150 % (3840×2160 physical,
2560×1440 logical) beside a 2560×1440 at 100 %; `x64-release`, PDFium 153.0.8009.0 with V8 and XFA
off.

| Configuration | p50 | p95 | max | throughput |
|---|---|---|---|---|
| 1 worker | 0.433 ms | **0.688 ms** | 0.911 ms | 1,769 tiles/s |
| 8 workers, behind one engine lock | 0.405 ms | **0.532 ms** | 0.885 ms | 1,849 tiles/s |

**Against a 16.667 ms frame budget that is 25–31× headroom per tile**, so on the criterion A2
actually states — is the engine fast enough — the answer is **`go`, with room to spare**, and D10's
tiling policy is not reopened. A whole page is ~18.6 ms of engine time across its 35 tiles, which is
more than one frame and is exactly why tiles stream rather than pages: no viewport shows 35 tiles.

**THE FINDING, AND IT IS THE REASON THIS PROBE WAS WORTH TAKING EARLY: PDFium cannot be called from
two threads at once, and per-document confinement does not help.** Eight workers, each with its
**own `FPDF_DOCUMENT` and its own `FPDF_PAGE`** — precisely the thread-confinement `Stage2-Rendering-Plan.md`
**D2-9** specifies — crash. Measured by walking the worker count: **1 exits 0; 2, 4 and 8 all die
with `STATUS_HEAP_CORRUPTION` (0xC0000374)** inside the render call, and before the pages were
preloaded they died inside `FPDF_LoadPage` instead. What PDFium shares between threads is
process-global — its font mapper and glyph caches — not per-document, so confining a document to a
worker confines the wrong thing. `--unsafe-parallel` on the benchmark reproduces it on demand,
because a finding that needs a source edit to reproduce is one that gets re-litigated.

The consequence is a **throughput ceiling, not a latency one**: eight workers behind one engine lock
retire **1.05×** the tiles per second that one worker does. The engine is fast; it is simply not
parallel. Two arrangements preserve everything D10 actually promises — *the UI thread never parses or
rasterizes* — and neither is chosen here: **one render thread with a queue**, or **N workers
serialized on one engine lock**. That choice belongs to **T11**, where `RenderScheduler` is built,
and it is carried as an open issue in the Stage 2 guide's §8 rather than settled in passing.

**What this figure is NOT.** It is one page, one page shape, and a **non-embedded** base-14 font, so
it measures PDFium's system-font path rather than an embedded subset; there are no images, no
shading, no transparency and no annotations in it. The corpus-wide figure through the shipped
pipeline is **T18's**, and that one is the claim about the product — this one is the claim about the
engine. The distinction is D2-1's whole reason for measuring twice, and Stage 1's R-9 is why it was
written down in advance.

**A2, measured 2026-09-06, Stage 2 task T18 — the PRODUCT half of D2-1. Verdict: `go`.**

`tests/bench/bench_pipeline` drives the assembly the product runs — `pdf::createBackend()` →
`app::BackendRasterizer` → `core::render::RenderScheduler` → `core::render::RenderCache`, with
`TileGrid` choosing the tiles and `DpiPolicy` the resolution — and **it does not link raw PDFium**,
so it cannot reach past the facade even by accident. `bench_render` (T3) still exists and still links
the engine directly: the probe's figure has to stay reproducible, and `--unsafe-parallel` is I-05's
reproducer.

**A2's own configuration**, 200 % zoom on a 150 %-scaled monitor = 288 dpi, over a 1920×1080
viewport (40 tiles of 256²), `corpus/a2-text-page.pdf`:

| Workers | latency p50 | latency **p95** | cost per tile |
|---|---|---|---|
| **1 (shipped, I-05's answer)** | 10.48 ms | **14.18 ms** | 0.356 ms |
| 2 | 11.05 ms | 13.88 ms | 0.348 ms |
| 4 | 11.92 ms | 14.02 ms | 0.351 ms |
| 8 | 12.62 ms | 13.39 ms | 0.336 ms |

**`go`** — and **the margin is 1.18×, not the probe's 31×**. Nothing regressed between the two
measurements; they are different quantities, and reading the probe's as the product's is the mistake
D2-1 exists to prevent:

- the **probe** starts its timer *after* taking the engine lock, so each sample is the **service
  time** of one `FPDF_RenderPageBitmap` call — what the engine costs;
- the **product** figure is **queued latency**, `enqueue()` to delivery, over a real viewport served
  by one worker. The comparable pair is the probe's 0.532 ms p95 and this run's **0.356 ms cost per
  tile**, and those agree: the engine did not get slower, the queue got counted.

**Corrected 2026-09-14: every latency in this section is an UPPER BOUND except the two tables re-measured behind the latency control.** The benchmark
pumped deliveries between `waitForIdle(1)` calls. That 1 ms condition-variable wait rounds up to the ~15.6 ms
Windows timer tick on this toolchain, so a tile was handed over only at a tick or when its batch went idle.
Guide case **A-69** asked for a control with a known cost, and when one was added (`bench_pipeline` phase 0,
a rasterizer costing 2.0 ms a tile) its first tile read 15.7 ms. That is Stage 2 **I-41** (`Stage2-Rendering-Testing-Guide.md` §8). Through
a yielding pump, with the control green, three runs on 2026-09-14:

| Workers | latency p50 | latency **p95** | cost per tile |
|---|---|---|---|
| **1 (shipped)** | 6.73–6.89 ms | **13.03–13.20 ms** | 0.343–0.347 ms |
| 2 | 6.30–6.66 ms | 13.11–13.52 ms | 0.347–0.357 ms |
| 4 | 6.37–6.47 ms | 13.39–13.92 ms | 0.354–0.367 ms |
| 8 | 6.42–7.10 ms | 13.94–14.25 ms | 0.369–0.376 ms |

The p95 barely moves, because the p95 tile finishes near the end of its batch either way, and cost is wall
time over tiles, which the pump does not touch. **The p50s moved most, and the conclusion drawn from them
below is withdrawn.** T18's rows do not show p50 equal to p95, so its pump woke partway through a batch some
of the time. Why is not established: a `waitForIdle` able to return in the hand-off gap before Stage 2
**I-37** would explain it, but that was not measured. The segment-heap comparison below went through the
same coarse pump on both sides, so it stands as a comparison but not as absolute latencies.

**Re-measured 2026-09-14 under the segment heap, which `rawpage.exe` has carried since then** (its
manifest, `app/rawpage.manifest` — Stage 2 issue I-35, where the classic heap fragmented on the tile
workload). Same machine, same session, three runs each of `rawpage_bench_pipeline` with and without
the manifest: **p95 13.69 / 13.75 / 14.00 ms under the segment heap against 14.53 / 15.06 / 15.32 ms
under the classic heap**, and cost per tile 0.345–0.351 ms against 0.364–0.384 ms. **The allocator
change moved A2 in its favour, not against it.** The classic-heap runs read higher than the 14.18 ms
above on the same code, which is run-to-run variance on this machine and is why the comparison is
within one session rather than against the recorded figure. `rawpage_bench_pipeline` now embeds the
product's manifest, so its figure describes the allocator the product runs on.

**Walking the worker count changes almost nothing, which re-confirms I-05 through the shipped
pipeline rather than through the probe.** p95 moves from 14.18 ms to 13.39 ms between one worker and
eight — 5 % — because every worker still serializes on `PdfiumInit`'s engine lock, and p50 gets
*worse* (10.5 → 12.6 ms) as the queue reorders. **Corrected 2026-09-14 (I-41):** the p50 half of that
was the pump. Through the controlled instrument, p50 is 6.3–7.1 ms at every worker count, and p95 is
13.03–13.20 ms at one worker against 13.94–14.25 ms at eight, so eight still buy nothing. `RenderScheduler::Config::workerCount` stays at **1**,
and the sweep is a command-line argument rather than a rebuild precisely so this is checkable.

**Over the whole corpus** — 56 of 61 files (the other five are refused by design), page 0 of each:

| Resolution | latency p50 | latency p95 | worst | cost per tile |
|---|---|---|---|---|
| 96 dpi | 3.02 ms | 6.59 ms | 14.45 ms | 0.307 ms |
| 144 dpi | 4.32 ms | 8.51 ms | 25.49 ms | 0.299 ms |
| 192 dpi | 5.64 ms | 10.06 ms | 34.41 ms | 0.251 ms |

Those rows are T18's, through the coarse pump. **Re-measured 2026-09-14 behind the latency control (I-41)**, three runs:

| Resolution | latency p50 | latency p95 | worst | cost per tile |
|---|---|---|---|---|
| 96 dpi | 1.89–1.95 ms | 5.12–5.22 ms | 14.06–14.15 ms | 0.316–0.321 ms |
| 144 dpi | 2.11–2.13 ms | 5.89–6.07 ms | 25.44–26.21 ms | 0.297–0.301 ms |
| 192 dpi | 2.20–2.26 ms | 7.27–7.52 ms | 34.87–35.59 ms | 0.250–0.252 ms |

**What this figure is NOT, stated as plainly as the probe's was.** A **whole page** at 288 dpi is 140
tiles and takes **43.9 ms** — nearly three frames — which `--whole-page` reports. That is not a
failure of A2 and it is not hidden: no viewport shows 140 tiles, which is exactly why tiles stream
rather than pages, and it is the number that makes prefetch a Stage 4 subject rather than an
optimization. The corpus is entirely generated (D2-11), so a real-world page with heavy transparency
or a large scanned image is outside this evidence; **M-04** is where a person scrolls 900 pages and
says whether it *feels* smooth, which no percentile can.

**M-04 WAS WALKED 2026-09-12 and passed** — all five steps, at `renderWorkers` of 8, 1 and 16
(`Stage2-Rendering-Testing-Guide.md` §6 holds the record). So A2's third answer agrees with its two
numbers: the scroll does not stutter, and a p95 under budget with a juddering scroll — which would
have been a finding about the **scheduler** rather than about PDFium — did not happen. **It is still
one rig and one generated 900-page document**, so the bound above is unchanged by it. The walk cost
two product fixes (**I-23**, **I-24**), and neither touches this verdict: both were gestures around
the scroll rather than anything about tiles or latency.

**A2 AT STAGE 4 — STAGE 4's WORKLOAD, and the decision on `platform::IAcceleratedSurface`.
Measured twice, as D4-16 requires: at T2 (2026-09-19) through a synthetic request pattern before any
pane existed, and at T14 (2026-09-23) through the shipped panes. FINAL VERDICT: `go`.**

D2-1's product figure was measured with **one** viewport. Stage 4 puts three consumers on one
scheduler, one worker and one 256 MiB cache — a viewer, a split view's second pane, and a thumbnails
pane over a 900-page document — so **D4-16** (`Stage4-ViewingSurface-Plan.md` §3) requires the
question asked again of that workload, **at T2, before any pane is built**, because a no-go reshapes
the pane rather than the stage. `tests/bench/bench_pipeline --stage4` issues that request pattern
through the shipped assembly over `ordinary/pages-900.pdf` and `ordinary/mixed-page-sizes.pdf`, with
**one cache between the two documents**, and reports the **viewport's** queued latency — the same
quantity as the T18 figure above, so the two subtract.

Three runs, shipped 256 MiB cap, p95 of the viewport's tiles (the thumbnails' own latencies are
reported separately and are **not** graded — a thumbnail arriving late is a thumbnail; a tile
arriving late is a stutter):

| Column | What it is | viewport **p95** | Δ |
|---|---|---|---|
| `viewer` | one 1920×1080 viewport at A2's configuration — T18's subject, in this harness | **9.78–9.82 ms** | — |
| `+ split` | the SAME window divided in two, each pane 1920×540 on a different page (D4-13) | **9.91–9.99 ms** | +0.09…+0.19 |
| **`+ pane`** | **that split, plus 30 thumbnails a round at `Speculative` (D4-10) — the workload D4-16 names** | **10.59–10.74 ms** | **+0.62…+0.74** |
| `two windows` | two FULL 1920×1080 viewports plus the pane — `window.new` on the P-1 rig's two monitors (D4-17) | **18.91–19.33 ms** | +8.25…+8.60 |

**The thumbnails pane costs +0.62 to +0.74 ms of the viewport's p95, and the split costs under
0.2 ms.** D4-10's design — strict `Speculative` priority, a viewport-bounded request stream, the one
shared cache — is therefore carrying its own weight: the pane is very nearly free to the page.
**Cross-document evictions are 0** at the shipped cap in every column, which is the second half of
the guide's `go` criterion; at a deliberately small 24 MiB cap the same workload is still inside
budget at **9.98 ms**, with 109 cross-document evictions.

**Why the verdict is not a plain `go`.** The last column leaves the budget. Two full-screen windows
on two monitors, both invalidated at once, is a workload **this stage builds** (T11's `window.new`,
arranged by `WindowArranger`), and at 18.91–19.33 ms it is outside the 16.667 ms frame budget. The
guide's scale (`Stage4-ViewingSurface-Testing-Guide.md` §3) has a row for exactly this: the figure
leaves the budget only under a named, reachable condition and a change in `ui/` brings it back.

**The named work, which is T11's and is written here so T11 inherits it rather than rediscovers
it:** *a window that does not have focus enqueues its viewport at `Prefetch`, not `Visible`.* Both
windows in that column asked for their tiles at `Visible` simultaneously, which is what doubles the
visible queue; strict priority then has nothing to sort by. With only the focused window's tiles at
`Visible`, the window a person is actually looking at returns to the `+ pane` column's figure, and
the other window's tiles fill in behind it — which is what `Prefetch` is for.

**BUILT 2026-09-21, Stage 4 T11.** `ui/viewer/TilePresenter::setBackground(bool)` chooses the lane
and `ui/shell/MainWindow::refreshWindowFocusState()` drives it from `MainWindow::activeShell()` —
not from `isActiveWindow()`, because under `offscreen` the activation event never arrives and the
headless suite could then judge nothing. With one window it is a no-op by construction, so nothing
in the product changes until there are two. **The change is invisible from outside** — the same
tiles are asked for, they arrive, and the picture is identical — so `RenderScheduler::Stats` gained
`enqueuedVisible`, `enqueuedPrefetch` and `enqueuedSpeculative`, and guide case **A-66(a)**
(`Stage4-ViewingSurface-Testing-Guide.md` §5.12) asserts on those with the control convention 22
asks for: the same gesture in the same window, once it is in front, moves the `Visible` counter.
**What T11 did NOT do is re-measure the two-window column** — a case can say which queue a tile
waited in and cannot say what that buys. **T14 re-read it on 2026-09-23 and it is 4.01–4.75 ms**, in
the section below; the `two windows` row in the table above stands as T2 measured it, which is what
the change was measured against.

**`platform::IAcceleratedSurface` IS NOT BUILT, and the reason is structural rather than a
comfortable number.** Its `Architecture-FileMap.md` row has deferred to *"Stage 4, if A2 says it is
needed"* since Stage 2 T16; this is the measurement it was waiting for. An accelerated surface
**presents finished pixels** — it does not rasterize them, and every millisecond above is PDFium
rasterizing behind our own engine lock. Re-measured the same day on the pre-existing worker sweep,
`bench_pipeline 8`: p95 **13.199 ms at 1 worker, 14.078 at 2, 14.093 at 4, 13.808 at 8** — more
threads buy nothing, because **I-05**'s lock serializes them (`Stage2-Rendering-Testing-Guide.md`
§8). A GPU path would move the one part of this pipeline that is not the bottleneck. The row is
therefore answered with this measurement rather than deferred again.

**What the T2 figure does NOT claim.** It is one rig, one generated corpus (D2-11), and a synthetic
request pattern issued before any pane exists — which is the whole point of measuring at T2, and also
its bound. **T14 re-read the same quantity through the shipped panes**, below, and that is where the
figure becomes the product's; **M-06** is where a person says whether a 900-page thumbnails pane
*feels* smooth, which no percentile can.

---

**A2 AT STAGE 4, THE PRODUCT'S OWN FIGURE — measured 2026-09-23, Stage 4 task T14, through the
shipped panes. `tests/bench/bench_surface`, four runs. VERDICT: `go`.**

D4-16 asks for the question twice and says why: *a bench figure quoted as the product's is the exact
error D2-1 exists to prevent*. `tests/bench/bench_surface` composes `app::CompositionRoot` and
`ui::MainWindow` as `app/main.cpp` does, opens `ordinary/pages-900.pdf`, and lets
`ui/panes/ThumbnailsPane`, `ui/viewer/SplitViewContainer` and `ui/viewer/TilePresenter` issue every
request — **nothing in the harness decides which tile is asked for, at what priority, or when.**
`RenderScheduler` grew a `setLatencyProbe` hook for it (S4 T14), because T2 could stamp its own
enqueues and T14's whole subject is that it cannot.

At A2's own configuration — **288 dpi over a 1920×1080 device-pixel viewport** — p95 of the
**`Visible`** lane, which is the window a person is actually looking at:

| Column | product, T14 | bench, T2 | against the 16.667 ms budget |
|---|---|---|---|
| `viewer` | **3.99–5.72 ms** | 9.78–9.82 | 2.9–4.2× |
| `+ split` | **5.27–5.95 ms** | 9.91–9.99 | 2.8–3.2× |
| **`+ pane`** — D4-16's workload | **7.03–8.56 ms** | 10.59–10.74 | **1.95–2.37×** |
| `two windows`, the second in the background | **4.01–4.75 ms** | 18.91–19.33 | 3.5–4.2× |

**THE LAST ROW IS THE VERDICT.** T2's plain `go` was withheld for that column alone, and the named
work it named — *a window that does not have focus enqueues its viewport at `Prefetch`* — was built
at T11 and could not be graded there, because a case can say which queue a tile waited in and cannot
say what that buys. It buys the budget: 18.91–19.33 ms became 4.01–4.75 ms, and the lane counters say
why — of 11,532 viewport enqueues in that column, **10,108 went to `Prefetch`** and 1,424 to
`Visible`. Without the T11 change every one of them would have been `Visible`. **A2 at Stage 4 is
therefore `go`, with nothing named and nothing owed.**

**AND THE LOUPE'S SHARP LENS DID NOT MOVE IT** — decision **D4-20** (`Stage4-ViewingSurface-Plan.md`
§3), measured on 2026-09-27 before it was accepted, as `ui/viewer/tools/LoupeTool.h` had said a
re-rasterizing loupe would have to be (guide case **A-100**). A `+ loupe` column — the `viewer`
column's workload with the Loupe armed and its lens stopped twice a round, so its magnified
re-rasterizations wait in the graded `Visible` lane — read **4.435–4.607 ms**, beside the same runs'
`viewer` column at **4.398–4.920 ms**: a difference inside the noise, 24 lens requests a run, and
every column of both runs inside the budget (3.04–4.92 ms). Those runs' `viewer` figures are lower
than T14's table above on the same machine; **the table is T14's record and is not re-derived here**
— the claim is the column-against-column difference within one run, which is the only comparison the
two runs support.

**WHY THE PRODUCT'S NUMBERS ARE LOWER THAN THE BENCH'S, WHICH IS NOT GOOD NEWS BY ITSELF.** T2
enqueued a whole viewport at `Visible` each round and drained it, so every tile waited behind every
other tile of the same viewport. **The product does not ask that way.** `TilePresenter` asks for the
tiles actually under the viewport at `Visible` and a much larger margin at `Prefetch` — in the
`viewer` column, 224 visible against 841 prefetch — and strict priority serves the visible ones ahead
of that backlog. So the bench measured *a viewport's worth of work, all of it urgent*, and the product
measures *the urgent part of a larger mix*. Both are the same quantity, honestly; they are different
workloads, and **neither number may be quoted as the other** — which is D2-1's lesson arriving one
level up, exactly as D4-16 predicted it would.

**The columns are not a monotone ladder, and the reason is worth knowing.** `two windows` is lower
than `+ pane` although it is a superset of it. With one worker a job already running cannot be
preempted (`FPDF_RenderPageBitmap` has no cancellation), so the graded lane's p95 is dominated by
*what happened to be rasterizing when a visible tile arrived* rather than by total load. A ladder
would have been the comfortable result; this is the measured one.

**ONE FINDING, RECORDED RATHER THAN SMOOTHED.** The `two windows` column shows **1,369
cross-document evictions** at the shipped 256 MiB cap, where every other column shows **0**.
`window.new` gives the second view its own `DocumentHandle` by necessity (D4-17), so **one file
becomes two documents to the cache**, and 900 pages at 288 dpi in two sets do not fit. It costs
nothing today — the graded figure is 4 ms — and it is exactly the evidence **O7**'s row says Stage 5
will want when it adds the next cache consumer. It is not reopened here.

**What the T14 figure does NOT claim.** It is offscreen, on one rig, over one generated corpus
(D2-11), and nothing in it draws to a 60 Hz display: it measures the pipeline's latency, not whether
a person perceives a stutter. **M-06 answered that on 2026-09-26, and it agrees with the figure**:
the user walked a 900-page thumbnails pane on the P-1 rig — scrolling the pane fast both ways, scrolling
the page view and paging with `Ctrl+Page Down` while the pane was still filling, then jumping to page
900 from the pane's end — and reported every behaviour as expected: the page view stayed responsive
while the pane worked, thumbnails filled progressively, nothing froze and memory did not climb. That
is a person's judgement on one rig, recorded as such (`Stage4-ViewingSurface-Testing-Guide.md` M-06),
not a measurement; it is the half of the verdict no percentile could give.

**A2 AT STAGE 5 — STAGE 5's WORKLOAD: text extraction on the one engine thread. Measured 2026-09-30,
Stage 5 task T3, `rawpage_bench_pipeline --stage5`, two full runs. VERDICT: `go, with named custom
work`** — graded on `Stage5-TextSearch-Testing-Guide.md` §3.1, the scale fixed before the run, and the
verdict the user chose on 2026-09-30. **Re-graded `go` by the user on 2026-10-02, from T14's
measurement below**; this block stays T3's record.

D5-3 (`Stage5-TextSearch-Plan.md` §3) puts extracting a page's text on the render thread as a job of
its own, in a fourth lane, `Background`; strict priority is not preemption, so a text job inside
PDFium makes a visible tile wait for its whole length. D5-22 asked for that to be measured before any
surface queues text. The bench drives the shipped scheduler, the shipped backend adapters and a
1920×1080 viewport at **288 dpi** on a fresh page of `ordinary/text-900.pdf` each round, with 50 ms of
reading between scrolls during which the background works, fed 32 jobs at a time. The quantity is the
**viewport's p95 queued latency**, the same as every A2 product figure above:

| Column (shipped 256 MiB cap) | viewport p95 | worst tile | background |
|---|---|---|---|
| `viewer` — nothing behind it | **13.02–13.07 ms** | 15.9–16.4 ms | — |
| `+ index build` — all 900 pages of `text-900.pdf`, three runs × two | **14.05–14.26 ms** | 15.8–18.1 ms | 900 of 900 extracted in 1.7 s |
| `+ comparison` — `text-900.pdf` against a second handle of itself, every page's text and a 72-dpi raster | **13.67–13.76 ms** | 17.6–18.5 ms | 3,600 of 3,600 |
| **`+ folder search`** — a scratch copy of the corpus, 88 files opened one by one off the pump | **17.68–17.93 ms** | 23.5–24.8 ms | 2,095 of 2,095 pages |

At a 24 MiB cap the same columns read 12.69–12.83, 13.22–13.43, 13.52–13.59 and **17.75–18.28 ms**.
**One page's extraction** (guide A-28) is p50 1.43, p95 1.70–1.73 and **max 2.50–2.65 ms** on
`text-900.pdf` and max 1.70–1.73 ms on `a2-text-page.pdf`, against a viewport tile's p95 of 0.41 ms:
**the longest a visible tile can wait behind a text job is about 2.6 ms, inside the budget by 6×.**
Priority inversions — a background job STARTED while a viewport tile waited — **0 in every column at
both caps**; the queue never overflowed; **text work inserted nothing into the tile cache** (insertions
exactly equal the viewport tiles rendered, lookups the viewport tiles asked for, cross-document
evictions 0), and the comparison's 1,800 rasters went through `CachePolicy::Bypass`, built at T3 for
D5-4.

**THE FOLDER SEARCH IS THE NAMED CONDITION, and it is not text extraction — it is OPENING.**
`PdfiumDocument::open` loads every page to read its boxes: **~145 ms of engine time for a 900-page
file** (measured by timing the open's parts). The first runs, with the engine lock as it was, read the
folder column at 14.2–21.4 ms p95 and a **worst tile of 131–260 ms**: the open released the lock and
took it back before the waiting render worker could, because `std::mutex` is not fair on this
toolchain — per-page release and a `yield()` changed nothing. **T3 made the engine lock a first-come,
first-served ticket lock and the page walk take it per page** (`pdf/render/PdfiumInit`,
`PdfiumDocument`; Stage 5 guide I-02), which took the worst tile to **23.5–24.8 ms** and left the p95
at **17.7–17.9 ms**: each viewport tile now waits behind at most one page of an open. **The work that
brings it inside is named, and it is T9's**: a folder search opens each file on the engine thread at
`Background` **in pieces no longer than one page's extraction**, so strict priority keeps the viewport
ahead of it as it does for text (D5-13, amended the same day). The folder column is re-graded at T14.

**THE NAMED WORK, BUILT AT T9 AND MEASURED 2026-10-01 -- AND WHAT IT DID NOT SETTLE.** The folder column now
drives the shipped `core/text/FolderSearch`: each file opened in pieces (`IDocumentBackend::beginOpen` /
`continueOpen`), each ENGINE piece a task at `Background` -- the page walk stopping once 1 ms has passed --
and the rest off the render thread. Measured the same hour on the same machine, the T8 commit's bench
against T9's (`bench_pipeline --stage5`, viewport p95 at 256 MiB): **viewer 15.09 / 15.53 ms; index build
18.73-18.89 / 19.31-19.90 ms; folder search 21.05 / 19.41 ms** (at 24 MiB 22.26 / 19.24 ms); the folder
column's worst tile **32.7-33.5 / 24.4-25.5 ms**; the longest the engine was held by an open **884-949 ms**
(the whole of `text-900.pdf`'s, then as one job off the pump) / **8.9-9.9 ms** (one piece); inversions 0.
**So the folder search is no longer the outlier**: it costs what an index build costs, +3.9 ms over the
viewer where the T8 binary gave +6.0. **But it is not inside §3.1's 16.667 ms, and neither is any column
with work behind it**: on this machine on 2026-10-01 the viewer ALONE reads 15.1-15.9 ms and the index
build 18.7-19.9 ms on both binaries -- T3 measured 13.02-13.07 and 14.05-14.26 on 2026-09-30 -- so the
whole scale has moved by ~2.5-5 ms with the code that ran at T3 included, which this measurement does not
explain. **The longest engine piece is one page's LOAD**, which PDFium cannot split: a page drawn with a
non-embedded font resolves it through the OS's font path on its first load -- `cjk-readable.pdf` 9.7-15.6 ms,
`font-not-embedded.pdf` 8.2-8.9 ms, `malformed/bad-name-hex-escape.pdf` 30.0 ms cold and 4.3 ms warm,
`encrypted/aes-256.pdf`'s load 3.8 ms -- per document, and the same cost a tab's open pays today on the UI
thread. `text-900.pdf` and `pages-900.pdf`'s open, T9's named subject, holds the engine at most 2.76-2.92 ms
against a longest page extraction of 3.31-3.59 ms in the same runs (`tests/render/tst_foldersearch.cpp`).
**Not graded here**: whether the budget is missed because of the machine or something else is open, and is
the user's to decide with T14's re-reading through the shipped surfaces.

**Found on the way, and fixed: Stage 5 guide I-01.** The same open had read the outline, the named
destinations and the Info dictionary through PDFium **without the engine lock** since Stage 4 T4 — on
the UI thread, beside a render worker inside the engine, which I-05 measured corrupting the heap. The
lock now records its owner and a test asserts no reader enters the engine without it.

**What this does NOT claim.** It is the bench's own request pattern (a whole viewport at `Visible` each
round), not the shipped surfaces', which T14 re-reads; one rig; our own generated corpus (D2-11,
D5-23). The folder search's opener is a helper thread standing in for T9's engine-thread open.

**A2 AT STAGE 5, RE-READ THROUGH THE SHIPPED SURFACES — Stage 5 T14, 2026-10-02, guide case A-112.**
`rawpage_bench_surface`'s Stage 5 columns compose `CompositionRoot` and `MainWindow` as `app/main.cpp` does,
open `ordinary/text-900.pdf` at A2's **288 dpi over a 1920×1080 viewport (reached and printed in every
column)**, scroll a page-sized step every 400 ms, and start the work **through the surface**: the find bar's
field typed into key by key, the Advanced Search pane's own `search()` over a scratch copy of the corpus (97
PDFs), and `MainWindow::compareDocuments` over the file against itself at *appearance*. Nothing in the bench
queues a tile or a text job. **A work column is graded on the visible tiles delivered while its work ran**,
three repetitions pooled, and is printed beside **the viewer alone over the same rounds** — the control,
because a column's p95 depends on how many rounds it covers. Two full runs:

| Column (shipped 256 MiB cap) | product p95, T14 | the viewer alone, same rounds | the work took | bench, T3 |
|---|---|---|---|---|
| `text viewer` — nothing behind it | **1.92–2.18 ms** | — | — | 13.02–13.07 |
| `+ find` — the find bar's FIRST search, the index built | **9.16–9.21 ms** | 8.78–8.96 | 1.6 s | index build 14.05–14.26 |
| `+ folder search` — the search pane | **7.86–10.33 ms** | 7.76–7.99 | 3.1–3.5 s | 17.68–17.93 (T9: 19.24–19.41) |
| `+ comparison` — at *appearance*, after its window's first fill | **4.24–4.72 ms** | 4.10–4.30 | 8.5–8.6 s | 13.67–13.76 |

**Every column is inside 16.667 ms, and what the work adds over the viewer alone is −0.06 to +2.33 ms.**
**Cross-document evictions 0** in every Stage 5 column, and the comparison's 1,800 rasters bypass the cache
(the Stage 4 columns' two windows still show their 1,356, the finding recorded above). On §3.1's scale **each
column grades `go`**. **A2 AT STAGE 5 IS `go` — re-graded by the user on 2026-10-02 from this measurement**,
over T3's `go, with named custom work`: its named work — a folder search opening each file in pieces on the
engine thread — was built at T9 and is inside the budget here and in T3's own bench below. **Recorded with
two caveats:** that bench's two priority inversions a run, where T3 counted none -- **since explained and
corrected, Stage 5 guide I-12: none was a priority inversion**, and the scheduler's own count reads 0 -- and its
worst single tiles reach 14.7–23.8 ms, where the scale grades the p95.

**The bench took the wrong measurement four times before the right one, and each is recorded in the bench's
header rather than smoothed.** *(1)* It had no catalog loaded, so every widget label was its KEY, and the find
bar's keys made its minimum width 2,966 logical pixels: the `+ find` viewport reached 4,428 device pixels, not
A2's 1,920. *(2)* With the catalog loaded it still reached 2,574 — and that was the PRODUCT: the find bar's
minimum was its whole row, so `Ctrl+F` widened the window (Stage 5 guide **I-10**, fixed in T14; offscreen
font metrics, about twice the `windows` platform's, made it visible here first). *(3)* The comparison read
~23–26 ms: its window was WIDENING under its own growing progress line, re-fitting and re-rasterizing both
pages five times (guide **I-11**, fixed in T14), and its first fill was inside the grade; filtering the fill
out of a running scroll then dropped the main window's first-round tiles with it, and the column graded below
the viewer alone — so the bench now waits for the fill with the main window still. *(4)* Columns of different
lengths were compared directly until the same-rounds control was added.

**Recorded, not graded.** The comparison window's first fill, before the scroll: 51–54 ms, 91–92 tiles of
its own two panes, p95 21–22 ms, worst 23–25 ms. **During the folder search the UI thread stalled 45–48 ms
twice in every run** (the gap between two slices of the event loop), where the other columns' longest stall
was 11–12 ms — latency the engine did not cause, and nothing in A2's quantity sees it. **Found and fixed the
same day as Stage 5 guide I-13**: dropping a 900-page document's index entry freed its text on the UI thread
(36–51 ms, once each for `pages-900.pdf` and `text-900.pdf`); the index now frees it on a thread of its own,
and the longest stall during a folder search reads **10.8–11.8 ms**, with the viewport figures unchanged. `+ find`'s whole column reads 12.4–15.6 ms, beside its graded 9.2 ms: the rounds after its 1.6 s
search follow the find bar taking the view to its one hit, on page 900, and are not part of the grade; the
difference is not attributed here.

**AND T3's OWN BENCH, RE-READ THE SAME DAY ON THE T14 BINARY** (`bench_pipeline --stage5`, two runs, nothing else
running) — the item T9 left open, *the folder column NOT inside §3.1's budget on a day the viewer alone read
15.1–15.9 ms*: **the viewer alone 13.20–13.25 ms** at 256 MiB (13.03–13.25 at 24 MiB), back in T3's own range;
**index build 14.04–14.41** (13.08–13.16); **folder search 13.99–14.38** (13.60–13.72), **inside the budget**;
**comparison 13.65–13.72** (13.51–13.68). One page's extraction p95 1.71 ms, max 2.29–2.63; the longest engine
piece of an open 9.40–10.60 ms; cross-document evictions 0 in every column; worst single tiles 14.7–23.8 ms.
**Priority inversions 2 in each run, where T3 recorded 0 in every column** — run 1's two in the 24 MiB index
build, run 2's in the 256 MiB index build and folder search. **Explained the same day (Stage 5 guide I-12): none
was an inversion.** The count was inferred from start stamps the timing wrappers take AFTER the pick, and a
throwaway probe of pick ordinals showed every counted one, over four runs, to be a column's FIRST job, picked
before the first tile was queued and stamped 0.2–0.5 µs after its `enqueue()` returned. The count is now the
scheduler's own (`Stats::startedWhileMoreUrgentWaited`, taken at the pick): **0 in every column at both caps,
two runs**, with the viewport figures unchanged (viewer 13.24–13.40 ms, folder search 14.24–14.28). **So on this day the whole T3 scale reads where T3 put it, with no change since T9's
commit to `core/render/`, `pdf/render/`, `core/text/FolderSearch`, `DocumentIndex` or the bench itself**
(`git log eb7540f..HEAD` over those paths is empty) — consistent with T9's note that the scale had moved with the
machine, which this measurement does not prove either.

**What the T14 figure does NOT claim.** It is offscreen, one rig, our own generated corpus (D2-11, D5-23),
and the main window goes on scrolling while a comparison runs, which a person looking at the comparison would
not be doing. Whether scrolling *feels* smooth while a first search indexes 900 pages is **M-06**'s, and
**M-06 answered it on 2026-10-03, agreeing with the figure.** On `text-900.pdf`, the user scrolled the page view
fast, paged with `Ctrl+Page Down` and zoomed while the first search was still indexing, and the page kept
drawing. The second search answered at once. The user reported every step as passed. This is a person's
judgement on one rig, recorded as such (`Stage5-TextSearch-Testing-Guide.md` M-06), not a measurement. Its one
finding, I-17 in that guide's §8, was the machine's: the NVIDIA App's overlay held `Alt+R`.

**A2 AT STAGE 6 — STAGE 6's WORKLOAD: every annotation edit reloads the engine (D6-2). Measured
2026-10-05, Stage 6 task T4, `rawpage_bench_pipeline --stage6`. VERDICT: `go, with named custom work`** —
the user's choice on 2026-10-05, from the first measurement below and its breakdown; **the named work was
built in T4; after it the figures are still NOT inside `Stage6-Annotations-Testing-Guide.md` §3.1**, and
what remains is named for T15's re-reading through the shipped surfaces (guide A-104). The scale was fixed
before the run.

`Stage6-Annotations-Plan.md` D6-2 draws an unsaved edit by having the engine RELOAD the composed revision:
after every command, undo and redo the journal's show step composes the update Save would write and
verifies it as Save does (on the UI thread, inside `CommandJournal::run`), and the next engine call for
the document swaps `original ⧺ update` in through `FPDF_LoadCustomDocument` -- under the engine lock,
between jobs, on the render thread, the original shared and not copied (guide A-37: 78 bytes of live heap
a reload). The workload: an `AddAnnotation` every 100 ms for 30 s on page 450 of `pages-900.pdf` and
`text-900.pdf` (page 1 of `objstm-xrefstream.pdf`), its page's 1920×1080 viewport at **288 dpi** asked for
again after each, and half a period later a scroll to another page's viewport -- **the scroll's p95 queued
latency** is D2-1's quantity, as at every earlier stage. *Deviation:* each edit is a highlight of 50
quadrilaterals (400 coordinates, a 200-sample ink stroke's count): the sink writes Highlight alone until
T8. The annotations ACCUMULATE, 300 on the page by the end.

**The first measurement (two runs), and what it found.** Viewport p95 **112.5–114.7 ms** on the 900-page
files against **9.1–13.2 ms** with no edits; edit-to-pixels p95 **14.7–15.4 s**. Every viewport tile's wait
was split into queued, in the engine and waiting for the pump: queued p95 112 ms, the engine and the pump
unchanged from the viewer alone. **The reload was not the cost** -- p95 1.9-2.0 ms on the render thread.
**The render thread spent 23 of 30 s redrawing the edited page's 40 viewport tiles**, each of which grew
heavier as highlights accumulated (p95 6.1, max 43 ms -- PDFium draws every annotation of a page in every
tile), and **every revision cancelled every queued tile of the document** whatever its page -- 9,051 in a
run, asked for again at the back of the queue (`Stage6-Annotations-Testing-Guide.md` **I-06**). The mirror
D6-2 names for a no-go would have shared both, so the user chose **`go, with named custom work`**, the work
in T4: **an annotation edit's scope carries each changed annotation's rectangle and only the tiles it reaches
are dropped** (`core/render/tileTouchedBy`, through the engine's page tree; D6-10 extended), **and a
revision re-keys every queued, running or finished tile it does not reach**.

**After it (three runs):**

| | `pages-900.pdf` | `text-900.pdf` | `objstm-xrefstream.pdf` (3 pages) |
|---|---|---|---|
| viewport p95, with edits | **49.6 / 96.4 / 105.7 ms** | **99.5 / 99.6 / 107.6 ms** | 0.05 / 0.56 / **53.4 ms** |
| viewport p95, the viewer alone | 9.2 / 9.3 / 11.9 ms | 13.1 / 13.3 / 17.7 ms | 0.08 ms |
| edit-to-pixels p95 | 47 / 49 / **301 ms** | **109 / 154 / 301 ms** | 43 / **246 / 243 ms** |
| edit-to-pixels max | **301–324 ms** | **307–326 ms** | **337–360 ms** |
| the reload, p95 | 3.2–3.8 ms | 3.2–3.7 ms | 2.4–3.1 ms |
| compose + verify (UI thread), p95 | 45–63 ms | 46–66 ms | 56–67 ms |

The edited page's redrawn tiles fell from ~7,400 a run to **528–586**, its engine time from 23 s to
7.1–10.4 s; 300 reloads a run, none failed. Run 3's viewer-alone column itself read slower (11.9 / 17.7
ms), the machine that hour. **Outside §3.1's viewport bound in every reading of the 900-page files, and its
edit-to-pixels bounds in six of nine p95 readings and every maximum.**

**What remains, named.** (1) **A tile of a page carrying hundreds of annotations costs p95 38–50 ms, max
40–63 ms, by itself** -- PDFium draws every annotation of the page in every tile it renders, so the
scrolled tiles still queue behind the one or two the edit reaches: §3.1's *"a page whose re-render alone
exceeds the budget"*. (2) **Compose and verify on the UI thread grow with the unsaved annotations** --
every compose re-serializes every created annotation and every verify re-reads the whole file -- to
`journal.run` p95 47–68 ms by 300, which with the engine freed now shows as the pump's leg (p95 up to 40,
max 54 ms); named at T4 and not built: each created annotation's objects serialized once. **T15 re-reads
the figure through the shipped surfaces (guide A-104), and M-12 is a person's judgement of an edit burst.**

**What this does NOT claim.** One rig; our own generated corpus (D2-11, D6-26); the bench's own request
pattern -- two viewports at `Visible`, the edited page's and a scrolled one, every 100 ms -- not the
shipped surfaces'; and a burst of 300 annotations on one page at ten a second, which is the scale §3.1
fixed, not a person's rate.

**RE-READ AT STAGE 6 T15, 2026-10-20 -- THROUGH THE SHIPPED SURFACES (guide A-104) AND WITH §3.1's OWN EDIT. Still
NOT inside §3.1; the verdict stays `go, with named custom work`, the user's choice on 2026-10-20, and what remains is
deferred as `DW-4` (`Deferred-Work.md`).** Two readings, the product's and the bench's, each against the same scale.

*The product's figure* -- `rawpage_bench_surface --stage6`, three 30-second runs on the T15 binary, nothing else
running: `app::CompositionRoot` and `ui::MainWindow` as `app/main.cpp` builds them, over `pages-900.pdf` at **288
dpi**, the window split in two (the scroll NOT synchronized) and divided as Stage 4 measured a split -- **two panes of
1920×540, together A2's viewport** -- the top pane parked on page 450 with **the shipped pencil** (`annot.pencil`,
kept armed with `annot.keepToolSelected`) drawing a stroke of ~200 samples every 100 ms, the bottom pane scrolled a
screen every 400 ms (D4-16's pace). Every tile is the product's, at the lane the product chose; the graded figure is
the SCROLLING pane's Visible p95, D2-1's quantity, split from the drawing pane's by pairing the latency probe with a
ready subscriber.

| T15, three sets of three runs | the scrolling pane, nothing drawn | the scrolling pane, the pencil drawing | both panes | edit-to-pixels p95 / max | the release (stroke made, command run), p95 |
|---|---|---|---|---|---|
| set 1 (around midnight, 2026-10-19 to 20) | 1.41–1.54 ms | **26.9–28.2 ms** | 36.8–37.1 ms | **201–202 ms / 1.1–4.2 s** | 88–90 ms |
| set 2 (after A-01's clean build) | 1.38–1.49 ms | **23.8–29.4 ms** | 38.1–40.7 ms | **357–429 ms / 0.87–1.40 s** | 135–143 ms |
| set 3 (nothing else running) | 1.44–1.61 ms | **21.9–28.1 ms** | 37.5–41.6 ms | **364–505 ms / 1.44–2.27 s** | 135–143 ms |

300 strokes and 300 commands a run, every edit seen in the pixels (set 1's bench read one to three edits' rectangles
from a page layout the release had rebuilt and so never saw them -- fixed before sets 2 and 3, which saw all 300).
**Sets 2 and 3 read slower than set 1 and the machine moved, not the code**: one more `bench_pipeline --stage6` run
beside set 3 read its viewer-alone column 11.1 / 16.8 ms against the first session's 9.2 / 13.1 -- a column that runs no
annotation code -- and its `journal.run` p95 128–133 ms against 90–92; the power plan was *High performance* and the
CPU at its 4.3 GHz, and no cause was found. *The bench's figure*, T4's
`bench_pipeline --stage6` re-run with §3.1's real edit -- **an INK stroke of 200 samples**, T4's deviation (a
50-quadrilateral highlight) gone -- and with the edit column now also reading each scrolled page's path geometry
(D6-14) as a measuring tool would: viewport p95 **107.1–110.7 ms** on all three files in the first session's three runs (viewer alone 9.2–13.1 ms;
one run's `pages-900` viewer column read 198.6 ms, the machine that minute) and **128.9–272.8 ms** in the second
session's one; edit-to-pixels p95 **307–363 ms**, max
**353–467 ms** (342–414 and 434–526 in the second); `journal.run` p95 **90–108 ms** (128–133), its verify alone 41–43 ms; the reload p95 **2.2–3.0 ms**; a tile of
the edited page p95 **50–51 ms** (66–70), 11.8 s of the engine's 30; a page's path geometry p95 **0.11–0.30 ms** (these
generated pages carry no path, so that column is a floor, not a cost). **Both readings name T4's two causes and no
third**: a tile of a page carrying ~300 annotations costs ~50 ms by itself, and the show step's compose and verify on
the UI thread grow with the unsaved annotations. The ink edit is heavier than T4's highlight on both counts, which is
why the bench reads worse than at T4.

**Offered three ways to settle it** -- record and defer, build a compose that stops growing with the unsaved
annotations inside T15 (which would shorten the UI thread's stall and leave the viewport outside, since the tile cost
is PDFium's), or re-grade it `no-go` (D6-2 to the mirror, which T4 measured would share both costs) -- **the user chose
to record and defer**: the verdict stays `go, with named custom work`, the named work done (T4's rectangles and
re-keying), and the two remaining causes are `DW-4`. **What this does NOT claim:** offscreen, one rig, our own
generated corpus; a burst of 300 strokes on one page at ten a second, §3.1's scale and not a person's rate --
whether a person's drawing feels immediate is **M-12**'s, not walked on this date -- walked 2026-10-28 and passed, the user judging 64 strokes on page 450 and three highlights immediate and smooth (`Stage6-Annotations-Testing-Guide.md` §6), A-104's figures unchanged by it. **`DW-4`'s second
cause, the show step, was BUILT at Stage 7 T4 (2026-10-31, `Stage7-Assembly-Plan.md` D7-26 and D7-27)** -- the compose
writes again what is unchanged, and the verify runs off the UI thread with the engine waiting for it; its verdict is
`Stage7-Assembly-Testing-Guide.md` §3.7, read at T5 and T11. **This verdict's figures were not re-read**: A-104's are
Stage 6's, and the tile cost of an annotated page, the first cause, is untouched.

**A2 AT STAGE 7 — STAGE 7's WORKLOAD: page commands reload the engine with the pages in a new order and remap
every index (D7-3). Measured 2026-10-30, Stage 7 task T3, `rawpage_bench_pipeline --stage7`. VERDICT: `go, with named
custom work`** — the user's choice on 2026-10-30, from the first measurement below and its breakdown; **the named work
was built in T3, and after it every figure is inside `Stage7-Assembly-Testing-Guide.md` §3.1** on the three graded runs.
The scale was fixed before the run.

The workload (`Stage7-Assembly-Plan.md` D7-19): on `pages-900.pdf` and `text-900.pdf`, a `MovePagesCommand` of a
ten-page range one place down every 100 ms for 30 s -- a held `Alt+↓`, from pages 101 … 110 -- and half a period later
a scroll to another page's 1920×1080 viewport at **288 dpi** at `Visible`; after each command the moved range's first
page asked for at its new index, as the page view that follows its page asks. Then one INSERT of 100 pages -- **a
stand-in**, a `DuplicatePagesCommand` of pages 601 … 700, `InsertPagesCommand` being T5's. Graded: the scroll's p95
queued latency (D2-1's quantity) beside a no-command column over the same file, and **command-to-pixels**, from
`CommandJournal::run` returning to the moved page's top-left tile delivered SHOWING THAT PAGE -- its pixels the same
tile captured before the first command -- with any tile at that index showing another page counted as WRONG.

**The first measurement (three runs), and what it found.** Command-to-pixels p95 **0.04 ms**, max 2.2–3.3 ms -- a
moved page's tiles are the cache's, carried to its new index (D7-3) -- and **0 wrong-identity tiles in 1,800
commands**. But the viewport p95 read **17.6–18.0 ms on `pages-900.pdf`** against **11.2–11.5** with no command, and
**21.9–22.3 on `text-900.pdf`** against **17.2–17.4** -- that file's no-command baseline itself outside the budget on
this rig that hour (Stage 6 read the same column at 13.1–17.7). A fourth run split each scrolled tile's wait: **all of
the increase is QUEUED time**; the engine's per-tile p95 is unchanged (0.53 against 0.43 ms) and its MAXIMUM 8.8 ms
against 1.4 -- **the first tile drawn from each freshly reloaded document pays PDFium's cold start** (the load itself,
1.0–1.3 ms, plus the first page's parse), and the scroll's forty tiles wait it out. `journal.run` p95 8.6–9.0 ms, its
compose and verify 7.0–7.4, the remap (cache and queue) p95 0.36–0.38 ms. An experiment that asked for one tile of
page 1 at `Background` after each command brought `pages-900.pdf` back inside (15.3 ms) and not `text-900.pdf`
(20.8) -- part of the cold cost is per document and part per page.

**The named work, built in T3** (the user's choice): **after every page command the scheduler asks for one pixel of
the first page the command moved, at `Background`, bypassing the cache** (`RenderScheduler::documentChanged`,
`Stats::warmed`), so the reload and the reloaded document's cold first page are paid while the engine is idle -- a page
command's own tiles are cache hits, so the engine usually IS idle. Two faults in the bench's own instrument were found
in its first runs with the warm-up and fixed before the graded ones: it counted the warm-up's one pixel as a
wrong-identity tile once, and it read the reload record (which takes the engine lock) from its delivery callback.

**After it (three runs on the final code, nothing else running):**

| | `pages-900.pdf` | `text-900.pdf` |
|---|---|---|
| viewport p95, with commands | **10.6 / 10.7 / 10.6 ms** | **14.3 / 14.3 / 14.3 ms** |
| viewport p95, no commands | 9.2 / 9.2 / 9.2 ms | 13.1 / 13.1 / 13.1 ms |
| command-to-pixels p95 / max | 0.04–0.05 / ≤ 0.70 ms | 0.05–0.06 / ≤ 0.78 ms |
| wrong-identity tiles | 0 | 0 |
| the stand-in insert, run / to the pixels | 6.4–7.1 / 4.1–5.3 ms | 6.4–7.1 / 4.0–4.5 ms |
| `journal.run` p95 (compose + verify) | 6.5–6.6 (5.1–5.2) ms | 6.7–6.9 (5.4–5.5) ms |
| the remap p95 / the reload p95 | 0.33–0.34 / 1.4–1.5 ms | 0.33–0.44 / 1.3–1.6 ms |
| the engine's per-tile max, with / without | 3.5–4.2 / 0.8–1.5 ms | 3.8–4.5 / 1.3–1.6 ms |

**Inside every §3.1 bound on both files.** The machine read faster that hour than the first -- its no-command columns
9.2 / 13.1 against 11.2–12.4 / 17.2–17.5 hours earlier, with no change to the code they run -- so the comparable figure is
what page commands ADD: **+6.1–6.7 / +4.6–5.0 ms before the warm-up, +1.4 / +1.2 after**.

**What this does NOT claim.** One rig; our own generated corpus (D2-11); the bench's request pattern, not the shipped
thumbnails pane's -- that reading is T19's `bench_surface --stage7` (guide A-114, below); a burst of ten moves a second, §3.1's
scale and not a person's -- whether moving pages by hand feels immediate is M-12's.

**Re-read at T5 (2026-10-31) with the real insert** -- `InsertPagesCommand` of 100 pages (601 … 700, copied by `copyPages`
before the clock from the file the column runs on: §3.1's `text-900.pdf` on that file, `pages-900.pdf` itself on the other),
three runs, nothing else running: viewport p95 **11.17–11.30 ms on `pages-900.pdf`** (viewer alone 9.63–9.76) and
**14.86–15.14 on `text-900.pdf`** (13.52–13.76); command-to-pixels p95 **0.069–0.083 ms**, max ≤ 0.19; 0 wrong-identity
tiles; the insert's `journal.run` **4.5–5.1 ms** and its first page **to the pixels in 8.5–10.7 ms**. **Every §3.1 bound inside
on both files; the verdict stands.** (`Stage7-Assembly-Testing-Guide.md` A-33.)

**RE-READ AT STAGE 7 T19, 2026-11-29 -- THROUGH THE SHIPPED SURFACES (guide A-114). Every §3.1 bound inside on both files
on the three graded runs; the verdict stands, `go, with named custom work`.** *The product's figure* --
`rawpage_bench_surface --stage7`, three runs on the T19 binary, nothing else running: `app::CompositionRoot` and
`ui::MainWindow` as `app/main.cpp` builds them, at **288 dpi**, the window split in two (the scroll not synchronized) into
**two panes of 1920×540, together A2's viewport**, with the **Page Thumbnails pane** open. The top pane parked on page 101,
the bottom scrolled a screen every 400 ms (D4-16's pace), and every 100 ms the ten selected pages **dropped one place down
in the shipped thumbnails pane** -- its own `dropEvent`, `MainWindow`'s `MovePagesCommand`, the show step, the remap and
the views following their pages (the parked one shown moving, D7-39) -- then `page.insert` dispatched with its dialog
answered: pages 601 … 700 of the same file after page 601. Graded: the SCROLLING pane's Visible p95 (D2-1's quantity),
split from the parked pane's by page, beside a column with nothing moved; **drop-to-pixels**, from the drop returning to a
tile of the parked page at its new index whose pixels equal that tile captured before the first drop -- only a tile that
differs from the same tile of the next page is compared.

| T19, three runs | `pages-900.pdf` | `text-900.pdf` |
|---|---|---|
| the scrolling pane p95, the set dragged beside it | **7.36 / 7.36 / 7.67 ms** | **10.22 / 10.22 / 10.69 ms** |
| the scrolling pane p95, nothing moved | 1.75 / 1.78 / 1.79 ms | 1.80 / 1.80 / 1.86 ms |
| drop-to-pixels p95 / max | **0.44–0.46 / ≤ 12.5 ms** | **0.44–0.47 / ≤ 0.74 ms** |
| wrong-identity tiles | 0 of 900 compared | 0 of 900 compared |
| the drop's handling (request, command, compose) p95 / max | 5.9–8.6 / ≤ 18.8 ms | 5.9–6.4 / ≤ 9.5 ms |
| `page.insert` (copy + command) / its first page's thumbnail | 14.0–14.5 / 5.9–6.9 ms | 15.3–17.1 / 6.0–7.3 ms |
| the UI thread's longest stall over the drops | 19.0–29.4 ms | 17.2–18.8 ms |

300 drops and 300 commands a run, every drop's page seen. **The scrolling pane delivers ~15 times the tiles with drags
beside it** (8,811 against 585): each page command is a new revision and the pane asks for its visible tiles again, most of
them the cache's -- the product's own behaviour, as Stage 6's pencil column had it. **Beside these figures, and not in
them:** a first set of six runs, on an instrument whose identity check was then found to prove nothing (two of its planted
controls green; corrected, all four red -- the guide's A-114), read the same viewport and p95 figures, and in two of its
twelve drag columns ONE drop each stalled the UI thread -- 390 ms (683 ms between event-loop slices) and 76 ms -- putting
that column's drop-to-pixels maximum at 321 and 274 ms, outside §3.1's 250. 1,800 further drops with a breakdown armed and
the 1,800 graded ones met none (`Stage7-Assembly-Testing-Guide.md` **I-39**, open, mechanism not established; re-read 2026-11-30:
5,400 more drops met one stall, 56 ms, with no engine-lock wait and little of it on the CPU, and the recovery journal's
per-command flush, `RecoveryJournal::appendLine`, measured apart at a 33.8 ms maximum under heavy disk load). **What this does NOT claim:** offscreen, one
rig, our own generated corpus; the drag's source half (`QDrag::exec`) not driven, the set selected and the column scrolled by
the bench (counted); a drop every 100 ms, a held key's rate and not a hand's -- M-12 judged it by hand.

**A2 AT STAGE 8 — STAGE 8's WORKLOAD: another document leaves as pixels while a person reads (D8-20). Measured 2026-12-04,
Stage 8 task T2, `rawpage_bench_pipeline --stage8`. VERDICT: `go`** — the user's decision the same day, on these figures: the last graded set is inside every bound of
`Stage8-SaveExport-Testing-Guide.md` §3.1, and the three before it were not on every run, for reasons that are not the export's. The scale was fixed
before the run.

The workload (`Stage8-SaveExport-Plan.md` D8-21): a 1920×1080 viewport at **288 dpi** scrolled a screen every 400 ms at
`Visible` over `pages-900.pdf`, then `text-900.pdf`, while `image-dct-rgb.pdf` and `transparency-groups.pdf` are drawn in turn,
again and again, by the shipped `core/render/PageRasterJob` -- bands of at most 1,048,576 pixels, at `Background`, past the cache --
at **300 dpi** and then at **600**, 30 s each; beside the viewer alone and the export alone, 10 s each. Graded: the viewport's p95 queued
latency (D2-1's quantity) and its maximum, and the longest the export stopped.

| Viewport p95, ms (three runs a set) | `pages-900.pdf`: alone / + 300 / + 600 dpi | `text-900.pdf`: alone / + 300 / + 600 dpi | Maximum |
|---|---|---|---|
| **14:26**, the code before the bench's slow-job line | 10.5–10.6 / 10.7–12.0 / 10.9–11.1 | 13.9–14.1 / 14.1–14.2 / 14.4–14.6 | 19.5, and **691 in one column** |
| **15:31**, the final code, a game running on the machine | 13.0–13.1 / 12.9–13.7 / 14.0–14.7 | **17.9–18.2 / 18.4–19.5 / 18.7–19.6** | 31.0 |
| **17:17**, the final code, nothing else of ours running | 13.3–13.7 / 13.9–14.4 / 13.6–15.0 | **17.9–18.8 / 17.8–19.1 / 14.1–19.7** | 25.7 |
| **17:33**, the same, Process Lasso's ProBalance off | 10.4–10.5 / 10.3–10.8 / 10.5–10.9 | 14.1–14.3 / 14.3–14.6 / 14.1–14.5 | 19.3 |

**The machine has two speeds, and they are not the export's.** The *alone* columns read 10.5 and 14.0 ms in the first and the last set and 13 and 18 in
the two between, and **the last run of the 17:17 set went from the slower to the faster between two columns**, with the same binary. Stage 7 T3 met the same two
levels on the same files (9.2 and 13.1 ms against 11.2–12.4 and 17.2–17.5, above). Looked at and not the cause: the game, which was closed for the
third set; which half of the processor the bench runs on; the processor's clock; the bench's own new line; **and the bench's priority**, which ProBalance had lowered in the first three sets:
ten short runs after the last one, at normal and below-normal priority in turn, began fast, went slow part-way through one at NORMAL priority, and stayed slow at both. Nothing that started or
worked hard on the machine at that moment was found. **At the slower
speed A2's own quantity is outside the budget on `text-900.pdf` with nothing exporting**, so the comparable figure is what the export ADDS:
**at most +0.7 ms of p95 at the faster speed** but in the column that stalled (+1.5), and **at most +1.8 at the slower**, over the 30 s columns above; shorter columns at the slower speed read more, up to +3.4 over 10 s and +5.2 over 4 s.

**The stall** -- one column of the first set's twelve, viewport maximum 690.9 ms and the export stopped for 621.7 -- is
`Stage8-SaveExport-Testing-Guide.md` I-14, open, its cause not established. None of the 84 columns of this workload run since had an engine job over 50 ms.

Everywhere else: the export never stopped for more than 32 ms against 5 s allowed; the longest band 10.3 ms; 0 priority inversions; no band in the
tile cache. The export beside the reader: 5,470–7,310 pages a minute at 300 dpi and 1,390–1,870 at 600.

**Why a band is 1,048,576 pixels** (D8-20, amended at T2): a scanned A4 page at 600 dpi took 11.7 s in tile-sized bands, 0.85 s in these and 0.13 s whole. At 262,144
the viewport read about the same and a scan costs four times the bands; at 4,194,304 it was outside (17.8–22.0 ms).

**One condition is named, outside the graded workload: a page whose one picture takes longer than a frame to decode.** With a 12-page colour
scan exported (A4, 300 dpi, JPEG) the viewport's p95 was **31–50 ms** and its maximum **62**: the engine decodes the picture again for every band, 22–36 ms
whatever the band's size, and keeping the page loaded between bands gained nothing. A person opening such a page pays the same for each of its tiles.

**WHAT GUIDE I-11's FIX COSTS A2 (2026-12-04, the same day, after the verdict).** Every tile is now drawn with a margin that is thrown away, so that tiles meet without a seam
(`Stage8-SaveExport-Testing-Guide.md` I-11): 50 pixels more on the left of a tile that does not begin at the page's, one on the other sides. The code before it and after it, in turn, on one machine in one hour:

| | Before | After |
|---|---|---|
| **A2's own bench** (`rawpage_bench_pipeline`, one viewport at 288 dpi), four runs each: p95 | 12.3–12.5 ms | **13.1–14.1 ms** |
| the same: cost a tile | 0.324–0.334 ms | 0.346–0.371 ms |
| the whole corpus at 144 dpi: cost a tile | 0.479–0.488 ms | 0.527–0.531 ms |
| **Stage 8's workload**, three runs each: p95 on `pages-900.pdf`, alone / + 300 / + 600 dpi | 13.3–13.7 / 13.2–14.0 / 14.6–15.0 | 14.1–14.4 / 14.4–14.5 / 14.8–15.7 |
| on `text-900.pdf` | 18.2–18.5 / 18.2–19.5 / 19.0–19.4 | 19.1–19.5 / 19.4–19.5 / 20.1–20.7 |

**A2's headroom is 1.18 to 1.27 times the frame budget**, against 1.33 to 1.36 for the code before it that hour. Stage 8's rows were read at the machine's SLOWER speed, at which `text-900.pdf` was outside with nothing exporting before
the fix too; the export adds no more than it did (1.6 ms at most in both). **Its faster speed, at which the verdict's last set stood, has not been read since the fix.**
**The lead that followed, 512-pixel tiles, was tried 2026-12-05 and adopted the same day (below).**
**And I-14's stall was met again, in the code BEFORE the fix**: one column's viewport maximum 414 ms and the export stopped for 418, its slowest engine job 179.8 ms long **with its thread running 0.0 of them**.

**512-PIXEL TILES, TRIED AND MEASURED 2026-12-05, ADOPTED THE SAME DAY: the user's decision.** `TileGrid::Config::tileSize` was 256 and is 512 (read again on the adopted build, after the tables). For the trial an experiment build took the size from the environment, so that one binary read both, in turn,
three runs each unless said, on the machine's slower speed. A probe of its own, for the rows that name no bench, drove the shipped grid, scheduler, cache and backend and was not kept.

| **What it gains** | 256 | 512 |
|---|---|---|
| A2's own bench, p95 (one viewport at 288 dpi), five runs | 13.3–14.1 ms | **9.2–9.8 ms** |
| Stage 8's workload, `pages-900.pdf`: viewer alone / + 300 / + 600 dpi | 14.1–14.9 / 14.7–15.4 / 14.6–15.7 | **10.5–10.6 / 10.4–11.3 / 11.5–11.7** |
| the same, `text-900.pdf` (outside the budget at this speed since before the margin) | 19.5–20.1 / 19.5–20.3 / 20.4–21.3 | **12.8–13.5 / 13.0–13.7 / 13.9–14.1, inside** |
| A screen of `text-900.pdf` whole, median: 144 dpi / 288 dpi / 288 dpi at 3840x2160 | 10.7 / 16.4 / 39.6 ms | **7.1 / 10.5 / 18.0 ms** |
| A screen of a 300 dpi scan (a JPEG a page, decoded again for every tile), one run: 144 / 288 dpi | 659 / 1,170 ms | **210 / 401 ms** |
| Every tile of 312 corpus pages, one run: 144 / 288 dpi | 2,624 / 10,001 ms | **1,274 / 3,755 ms** |
| Scrolling `text-900.pdf` at 60 frames a second, 400 px a frame, 288 dpi at 3840x2160: the engine busy; frames not whole | 2,231 ms of 5,000; 1.4–2.0 % | **1,129 ms; none** |
| Through the shipped panes, two runs: two windows (`--stage4`); the scrolling pane beside the pencil (`--stage6`) | 4.5–4.8; 7.1–7.3 ms | 2.6–2.7; 1.4–1.5 ms |

| **What it costs** | 256 | 512 |
|---|---|---|
| The first pixels of a screen, median | 0.34–0.58 ms | 0.62–0.91 ms |
| The longest single job over the corpus, which nothing can interrupt: 144 / 288 dpi (p99 the same, 2.9–3.1 ms) | 5.9 / 6.2 ms | 6.4 / 7.5 ms |
| A tile of a page carrying up to 300 ink drawings, median / p95 (`bench_pipeline --stage6`) | 32 / 80 ms | 47 / 80 ms |
| An edit to its pixels there, p95: the two 900-page files; `objstm-xrefstream.pdf` | 630–1,270; 349–354 ms | 523–543; **469–520 ms** |
| The wait for that page's own tiles through the shipped panes, p95 (`bench_surface --stage6`, one run) | 35.7 ms | **66.7 ms** |
| Memory, a 1920x1080 screen of A4 and its ring: 96 / 144 / 288 dpi; 3840x2160 at 288 | 3.4 / 7.2 / 15.6; 25.5 MiB | 3.4 / 7.7 / **21.3**; 29.0 MiB |
| Such screens a 256 MiB cache holds at 288 dpi | 16.4 | 12.0 |

384 pixels lay between the two in every row it was read for. **The suites at 512:** 2,212 of 2,214 (without the gates and the benches), the two being the experiment's own `getenv` in `core/`, and the CONTROL of A-120's turned pages,
where tiles of 512 already agree without the margin; pixels over 8 levels off at 288 dpi 2,816 against 2,973. **What adopting it took:** the constant and `PdfiumRasterizer`'s `kTile` beside it (its kept buffer 4 MiB to 10, for a
tile of 512 with the widest margin, 1,542 pixels square); that control drawn at 256, where it still fails, beside a check at the viewer's own size (Stage 8 guide A-120); `tst_remap` reading the
viewer's size rather than naming one; and `bench_surface`'s viewer-alone columns, which at 512 find every tile of the next screen already drawn: they print the tiles *drawn ahead* in another lane, and refuse
only a pane given no tile at all. **One `bench_surface --stage7` run of the two at 512 stalled its UI thread
for 588 and 1,087 ms, the first while nothing was being moved**; the other did not, nor did either at 256 -- Stage 7 guide I-39's shape.

**READ AGAIN ON THE ADOPTED BUILD, 2026-12-05**, the binary committed, one bench at a time, with no 256 column beside it, so the speed is read through the trial's 512 column and the
bench's own control (*known cost* p95 22.11–22.16 ms): **A2's own bench, p95 9.27–9.53 ms in three runs, 1.75 to 1.80 times inside the budget**, the trial's 9.2–9.8. **Stage 8's workload,
two runs, every column inside:** `pages-900.pdf` viewer alone / + 300 / + 600 dpi **9.6–10.0 / 10.2–10.4 / 10.6–10.7 ms**, `text-900.pdf` **12.4–12.6 / 12.8–12.9 / 13.0–13.8**; the
export's longest stop 12.4 to 20.7 ms. **Through the shipped panes, one run each:** two windows 2.70 ms (`--stage4`); the scrolling pane beside the pencil 1.40 (`--stage6`), its
viewer-alone column every tile drawn ahead (915) and none waited for; beside the drag 0.79 on `pages-900.pdf` and 0.83 on `text-900.pdf`, drop to pixels p95 0.15 and 0.14 (`--stage7`),
**with no stall** this time (the UI thread's longest 15.0 ms). *A2 at Stage 6*'s edit-to-pixels reads 10.4 s, I-16's, below.

**READ THROUGH THE SHIPPED PRINT PATH, Stage 8 T13, 2026-12-12 (guide A-103, the print half)** -- `bench_surface --stage8`, three runs at
05:34, 05:37 and 05:41, 288.0 dpi over 1920 x 1080 device pixels: the page view scrolled while `MainWindow::printDocument` printed the
window's two other tabs, 40 copies a command, into PDFs. **Every column inside every bound of `go`** (the guide's §3.1). The control
first -- the viewer ALONE: p95 **0.50–0.52 ms** on `pages-900.pdf` and **0.55–0.66** on `text-900.pdf`. **Printing at 300 dpi: 0.58–0.62
and 0.54–0.70 ms; at 600: 0.57–0.62 and 0.57–0.59**; the maximum 7.1 ms at most; the print never more than **567 ms** between two sides
(§3.1's 5 s), about 800 sides a minute at 300 dpi and 233 at 600. Sub-millisecond because at this bench's pace the 512-pixel ring holds
the next screen already drawn (the note above); what printing adds is under 0.2 ms of p95. **Beside it, not graded: the print COMMAND
holds the UI thread 274–405 ms** -- the printer list (`WinPrinting`, about 180 ms over this machine's four printers) and `QPrinter`'s
set-up -- once per print, before the first band; while it prints the UI thread's longest stall is 10.0–11.7 ms. The verdict the user's at 8a.

**READ THROUGH THE SHIPPED EXPORT PATH, Stage 8 T20, 2026-12-24 (guide A-103, the export half)** -- `bench_surface --stage8`, three runs at
03:20, 03:26 and 03:32, 288.0 dpi over 1920 x 1080 device pixels: the page view scrolled while `MainWindow::exportPictures` exported every
page of the window's two other tabs as PNG, one export after another, into a scratch folder. **Every column inside every bound of `go`**
(the guide's §3.1). Its own control first -- the viewer ALONE: p95 **0.57–1.61 ms** on `pages-900.pdf` (1.61 the first run's control alone)
and **0.57–0.61** on `text-900.pdf`. **Exporting at 300 dpi: 0.50–0.62 and 0.55–0.61 ms; at 600: 0.53–0.60 and 0.51–0.61**; the maximum
7.0 ms at most; the export never more than **622 ms** between two pages (§3.1's 5 s), 505–519 pages a minute at 300 dpi and 132–134 at 600.
The export command holds the UI thread **10.9–17.7 ms** -- it asks for no printer -- and the UI thread's longest stall while exporting is
11.9–15.7 ms, none over the frame. **Unlike T2's bench, these pages are ENCODED AND WRITTEN** (PNG, on the band's own thread) -- what a
person's export does. **The print half read again in the same runs:** p95 0.54–1.07 ms in every column, the longest gap between two sides
675 ms -- inside, as at T13 -- **and the print command 357–617 ms on the UI thread, against T13's 274–405**, recorded, not graded. The
**VERDICT: `go`** -- the user's, at Stage 8b's sign-off, 2026-12-27. **What it does not claim:** offscreen, one rig, our own generated corpus; the export's dialog and its
folder question answered by the bench; this machine's disk.

**FOUND BESIDE IT (Stage 8 guide I-16): *A2 at Stage 6*'s edit-to-pixels, not re-read since 2026-10-20, is now p95 9.0–11.2 s** through the shipped panes (`bench_surface --stage6`, ten runs, whatever the tile's size and with
or without I-11's and I-15's fixes), where Stage 6's last commit reads 0.63–0.77 s on the same machine in the same hour. The scrolling pane beside it is better: 6.7–7.5 ms against 24.5–28.4.
**Fixed the same day (the guide's I-16):** a view cancels and asks again for every tile at each revision, and the tile in the engine an edit did not reach was thrown away and drawn again, so once the
edited row's tile cost more than the 100 ms between strokes it never finished. **After the fix, at 512-pixel tiles, three runs: edit-to-pixels p95 161–201 ms, max 0.60–1.11 s**, against 9.9–11.3 s
(two runs, the code before) in the same hour; the scrolling pane 1.41–1.55 ms; both panes 56–61 ms against 35–38, page 450's own tiles 89–101 against 65–67 -- they are now finished. **Still outside
§3.1's 100 and 250**, where it stood at Stage 6: what is left is the annotated page's tile cost, `DW-4`'s first cause.

**What this does NOT claim.** One rig; our own generated corpus (D2-11); the bench's request pattern and a consumer that only counts rows,
not an encoder or a printer -- that reading is T13's and T20's (the guide's A-103); whether reading beside an export feels immediate is M-08's -- **judged so by the user, 2026-12-14** (scrolling, zooming
and searching `pages-900.pdf` while all of `text-900.pdf` exported to PNG at 600 dpi; the guide's M-08).

**A2 AT STAGE 9 — STAGE 9's WORKLOAD: a form filled four commits a second while the other pane is read (D9-40). Read ON THE BENCH
2026-12-28, Stage 9 task T5, `rawpage_bench_pipeline --stage9`; its (b) again through the host at T7, and its (c) through the product's commit at T8, both 2026-12-30. No verdict yet**: the bench half of `Stage9-Forms-Testing-Guide.md` §3.1,
whose product half is T12's (the guide's A-84) and whose verdict is the user's. The scale was fixed before the run.

The workload (the guide's §3.1): ONE backend -- one engine, one render thread -- with `forms/fields-200.pdf` filled, one
`SetFieldValuesCommand` every 250 ms in tab order for 50 s (200 commits, every field once: a text, a check box toggled, a radio
button moved on, a combo's next choice), each composed, verified and reloaded as the product's journal does (D6-2), the
committed field's tile asked for after each; while `ordinary/pages-900.pdf` -- the other pane -- scrolls a 1920×1080 viewport at
**288 dpi** every 400 ms (D4-16). Its control, the scroll alone for 10 s, is read first. Two runs, alone, to a file:

| | Run 1 | Run 2 | Bound |
|---|---|---|---|
| CONTROL: the other pane's viewport, scroll alone, p95 / max (ms) | 8.22 / 8.95 | 8.38 / 13.04 | -- |
| **(a) the other pane's viewport while the form is filled**, p95 / max | **8.12 / 13.18** | **7.86 / 12.76** | p95 < 16.667, max ≤ 100 |
| **(b) a keystroke's script round trip**, p95 / max | **0.154 / 0.851** | **0.142 / 1.127** | p95 ≤ 16.667 |
| **(c) a 200-field cascade**, p95 / max (20 cascades) | **1.46 / 1.88** | **1.09 / 1.98** | p95 ≤ 100 |
| (d) commit-to-pixels, p50 / p95 / max | 5.00 / 7.35 / 10.52 | 4.97 / 7.32 / 10.24 | read, not graded (`DW-4`) |
| `journal.run` per commit, p50 / p95 / max | 3.16 / 4.90 / 5.50 | 3.16 / 4.78 / 7.38 | -- |
| of which the compose, p95 / max | 3.72 / 4.34 | 3.81 / 5.97 | -- |
| the reload, p95 | 0.89 | 0.92 | -- |
| calc-200's 200 answers committed as ONE command, `journal.run` | 38.9 | 30.7 | -- |

**Every graded figure inside its bound of `go`, in both runs**; the filled column's viewport reads the same as its control. 200 commits,
none refused, every committed field's tile delivered showing a change (rule 7: none came back unchanged); the last unsaved update held
482 objects -- 200 fields' dictionaries, their appearances and the update's own. **A field's appearance is built once per value**: the
compose after each commit re-composes every unsaved field (D6-2), and of 20,100 builds asked for, 200 were made and 19,900 replayed
(`MutationSinkImpl::fieldAppearances`) -- the reason (d) does not grow with the form.

**(b) RE-READ AT STAGE 9 T7 (2026-12-30), through the host** -- two runs, alone, to a file, the control live on its first attempt
(12 tiles at 2.02 ms): the keystroke is now `AFNumber_Keystroke(2, 0, 0, 0, "", true);` dispatched by the PRODUCT's
`core::forms::ScriptThread` and `DocumentScripts` over a `ScriptForm` snapshot taken on the UI thread per keystroke -- the host
objects, the AF bridge and the snapshot all inside the figure -- and its answer carried back as the window carries it.

| | Run 1 | Run 2 | Bound |
|---|---|---|---|
| CONTROL: scroll alone, p95 / max (ms) | 8.07 / 8.81 | 8.02 / 9.00 | -- |
| **(a) the other pane while the form is filled**, p95 / max | **7.60 / 11.93** | **7.46 / 12.26** | p95 < 16.667, max ≤ 100 |
| **(b) a keystroke through the host**, p50 / p95 / max (500 keystrokes) | 0.219 / **0.290** / 0.584 | 0.228 / **0.316** / 0.544 | p95 ≤ 16.667 |
| **(c) a 200-field cascade** (still the stand-in), p95 / max | **1.14 / 2.31** | **1.15 / 2.10** | p95 ≤ 100 |
| (d) commit-to-pixels, p50 / p95 / max | 4.86 / 7.00 / 9.39 | 5.08 / 8.12 / 9.48 | read, not graded |

**Every graded figure inside its bound of `go` again**; (b) through the host costs about twice T5's stand-in (p95 0.29–0.32 against
0.14–0.15 ms) and is still 53× inside a frame. 200 commits, none refused, no tile unchanged, no script failure.

**(c) RE-READ AT STAGE 9 T8 (2026-12-30), through the product's commit** -- two runs, alone, to a file, the control live on its first
attempt (12 tiles at 2.01 ms): `calc-200.pdf`'s `seed` committed 20 times through the PRODUCT's `DocumentScripts::commit` --
`core/forms/Calculation`'s `runCommit` with the host and the AF library: the keystroke and validation, the cascade of 200 calculate
scripts in `/CO` order, then the format of every changed field -- from the `ScriptForm` snapshot taken on the bench's UI thread to the
answer taken back there; each answer then committed as ONE `SetFieldValuesCommand` (201 values with their display text), so the next
snapshot holds it. The bench's miniature thread and its stand-in JavaScript are gone.

| | Run 1 | Run 2 | Bound |
|---|---|---|---|
| CONTROL: scroll alone, p95 / max (ms) | 10.03 / 11.33 | 9.92 / 11.82 | -- |
| **(a) the other pane while the form is filled**, p95 / max | **9.92 / 16.64** | **9.98 / 16.86** | p95 < 16.667, max ≤ 100 |
| **(b) a keystroke through the host**, p50 / p95 / max | 0.228 / **0.280** / 0.711 | 0.227 / **0.291** / 0.677 | p95 ≤ 16.667 |
| **(c) a 200-field commit through the product**, p50 / p95 / max (20 commits) | 4.35 / **5.01** / 8.99 | 4.18 / **4.59** / 10.37 | p95 ≤ 100 |
| its answer as one command, `journal.run` p50 / p95 / max | 10.65 / 13.70 / 29.83 | 9.43 / 13.87 / 33.95 | -- |
| (d) commit-to-pixels, p50 / p95 / max | 5.87 / 8.81 / 14.15 | 5.82 / 9.15 / 13.17 | read, not graded |

**Every graded figure inside its bound of `go` again.** (c) through the host costs about four times the stand-in (p95 4.6–5.0 against
1.1–1.5 ms: the host objects, the AF bridge, the snapshot and 201 format scripts are now inside it) and is still 20× inside its bound.
200 fields calculated and 201 values in every answer, no step failed, none refused or cut, and every answer right -- the last field
200 × the seed (`4200` at the last). **This run read the machine at its slower speed** (the control's p95 10.0 and 9.9 ms against 8.0–8.4
at T5 and T7; `Runbook.md` → *Traps → Measuring*): (a) moved with its control, as it has at every stage.

**What this does NOT claim.** (b) is one keystroke's script, not the overlay's live filtering -- whose declarations are answered on
the UI thread with no round trip at all since T8. One rig; our own generated corpus (D2-11); the bench's request pattern, not the shipped overlay's -- that
reading is T12's (the guide's A-84), through the product.

**A6, measured on the build machine (2026-08-18), Stage 0 task T12.** A prebuilt PDFium DLL
links from `g++` and works. Pinned: **PDFium 153.0.8009.0**, `pdfium-win-x64.tgz` from release
`chromium/8009`, SHA-256 `c78a8cd51b48ab…`, acquired by `scripts/fetch-pdfium.ps1`.

| Step | Result |
|---|---|
| `gendef` over the DLL export table | 472 symbols |
| `dlltool` → `libpdfium.dll.a` | 379 KB GNU import library (upstream ships MSVC-format `.lib` only) |
| `g++ -std=c++20 … -lpdfium` | links, no warnings |
| `FPDF_InitLibraryWithConfig` → `FPDF_LoadDocument` → `FPDF_GetPageCount` | `pages=1`, `page0=ok 595.276 x 841.890 pt` |
| `objdump -p spike.exe` | `KERNEL32.dll`, **`msvcrt.dll`**, `pdfium.dll` — **no `ucrtbase.dll`** |

**The result is stronger than the assumption.** A6 worried about a C runtime arriving with
PDFium and mixing with ours. It cannot: `pdfium.dll` imports **no CRT at all** — only
`KERNEL32`, `ADVAPI32`, `GDI32`, `USER32` — because it statically links its own. There is
therefore no shared-CRT surface between us and PDFium in either direction.

That has one consequence which is now a rule rather than a preference: **memory allocated by
PDFium must be released by PDFium**, through the matching `FPDF_*` call. Calling our `free()`
on a PDFium pointer hands it to a different allocator's heap. The `pdf/render/` facade already
passes nothing but buffers and callbacks; this measurement is the concrete reason why.

**One obligation found and carried forward.** The prebuilt archive's `LICENSE` is the
*packager's* MIT licence covering the build scripts — **PDFium's own BSD-3-Clause text and its
third-party notices are not in it**. §8.1 requires retaining and shipping them, so fetching
those into `res/licenses/` is owed by Stage 15's release gate.

**A5, measured on the build machine (2026-08-18), Stage 0 task T6.** Every §6.2 dependency that comes
from vcpkg **resolves** on `x64-mingw-dynamic` at the pinned baseline `94a5411977…`. No port is
MSVC-only, and **no vendored overlay is needed** — `tools/ports/` stays empty, which was the outcome
this assumption existed to check.

| Feature group | Resolved versions |
|---|---|
| `tests` (default) | catch2 3.15.3 |
| `codecs` | zlib 1.3.2#2 · libjpeg-turbo 3.2.0 · libpng 1.6.58 · openjpeg 2.5.4 · tiff 4.7.2 |
| ~~`text`~~ → **`fonts`** | freetype 2.14.3 (pulls brotli 1.2.0, bzip2 1.0.8, libpng) |
| **`shaping`** | harfbuzz 14.3.1 · icu 78.3#2 |
| **`spelling`** | hunspell 1.7.3 (**pulls libiconv 1.19** — its only parent) |
| `crypto` | openssl 3.6.3 |
| `ocr` | leptonica 1.87.0 · tesseract 5.5.2 |

**What is proven, and what is not.** Resolution is not compilation. `--dry-run` proves the dependency
graph closes and a version exists for the triplet; only the default set was actually **built**
(catch2 → `libCatch2.a`, installed and consumed through the preset). ICU and OpenSSL are the two with
a reputation for failing under MinGW, and neither has been compiled here. Each remaining group is
built when its stage switches the feature on — Stage 2 for `codecs`, Stage 5 for `fonts` and
`shaping`, Stage 10 for `crypto`, Stage 13 for `spelling`, Stage 16 for `ocr` — and **that** is when
A5 is fully closed for it. Recording this as a flat pass would be the overclaim A5 exists to prevent.

**`text` BECAME THREE FEATURES AT STAGE 2 T16**, and the split is a licensing decision rather than a
tidy-up. One group spanning *“Stages 2, 5, 13”* meant that the first stage to need a font would build
**hunspell**, which is `libiconv`'s only parent — and the libiconv port installs a **GPL `iconv.exe`**
into `installed/<triplet>/tools/`. That is not a breach and nothing is packaged before Stage 15, but
it would have put a GPL binary in the tree eleven stages before anything linked the library, waiting
for a packaging step that sweeps `tools/`. Split, `fonts` + `shaping` pull **neither hunspell nor
libiconv** — measured with a dry-run, not reasoned from the graph — and all three resolve clean on
`x64-mingw-dynamic`.
**Stage 2 turns on none of the three**, which is where the row above changed from what the Stage 2
plan's T16 clause asked for: PDFium bundles its own FreeType and T16's font substitution reaches the
OS through DirectWrite, handing the engine the face's bytes, so nothing in Stage 2 links freetype
either. `objdump -p` on the built `rawpage.exe` names eighteen DLLs and not one of them comes from
these ports. This table already said **Stage 5 for `text`**, and it was right.

Two operational facts fell out of the measurement and are load-bearing for CI:

- vcpkg's `x64-mingw-dynamic` triplet runs a `detect_compiler` probe that invokes the pinned `g++`.
  **Without `C:\Qt\Tools\mingw1310_64\bin` on `PATH`, that probe fails** (`cc1plus` cannot load its
  own DLLs, `0xC0000135`) and vcpkg reports *"unable to detect the active compiler's information"* —
  indistinguishable from a broken triplet. This produced a false-negative A5 reading before the cause
  was found.
- **`VCPKG_HOST_TRIPLET` must be set to `x64-mingw-dynamic`.** At its default, vcpkg builds host tools
  for `x64-windows` and resolves MSVC — present on the current dev machine, absent by design on the
  clean machine of manual case M-01.

vcpkg also emits, for every port: *"community triplets are not built in the curated registry and are
thus less likely to succeed"*. That is the risk this assumption named, stated by the tool itself.

**A7, settled by inspection of the installed toolchain (2026-08-17).** The question dissolves rather
than being answered: **we build with the compiler Qt ships**, so there is no second toolchain to
match. Measured on the build machine:

| Fact | Value | How it was established |
|---|---|---|
| Qt | **6.11.1**, `C:\Qt\6.11.1\mingw_64`, qmake spec `win32-g++` | `qmake -query QT_VERSION` |
| Compiler | **GCC 13.1.0**, `C:\Qt\Tools\mingw1310_64` | `g++ --version` |
| Target triple | `x86_64-w64-mingw32` | `g++ -dumpmachine` |
| Exception / thread model | **SEH** / **posix** | `g++ -v` banner (`x86_64-posix-seh-rev1`) |
| **CRT flavour** | **msvcrt**, *not* UCRT | GCC's configure sysroot `…-posix-seh-msvcrt-rt_v11-rev1`, corroborated by `Qt6Core.dll` importing `msvcrt.dll` |
| Runtime DLLs Qt itself imports | `libstdc++-6.dll`, `libgcc_s_seh-1.dll`, `libwinpthread-1.dll` | `objdump -p Qt6Core.dll` |

The msvcrt row is the one that bites: **an MSYS2 UCRT64 toolchain is not a substitute**, however
current its GCC. Same for any newer MinGW-Builds release — a different libstdc++ against this Qt is
the week-long crash hunt this pin exists to prevent. If Qt is ever upgraded, the compiler moves with
it, in the same change.

---

## 4. Target architecture

### 4.1 Directory layout

```
rawpage/
  app/                   # COMPOSITION ROOT — the only layer that knows concretes exist
                         #   main(), single-instance bus, CLI parsing, DI wiring, crash handler
  ui/                    # PRESENTATION — Qt Widgets only. No document mutation, no engine calls.
    shell/               #   main window, ribbon, QAT, document tab bar, status bar
    viewer/              #   page view widget, tile presenter, selection & tool overlays
    panes/               #   thumbnails, bookmarks, comments, fields, layers, tags, signatures, search
    dialogs/             #   properties, security, preferences, batch, export…
    write/               #   the Write-mode editing surface (reflow canvas, ruler, style gallery)
  core/                  # PLATFORM- AND UI-AGNOSTIC DOMAIN. Builds and tests headless.
    doc/                 #   Document, Page, Annotation, FormField, Bookmark, Outline, Layer, Tag
    cmd/                 #   Command, CommandJournal, ActionRegistry, KeyContext, dispatch
    reflow/              #   the Write-mode document model + the fixed↔reflow conversion
    text/                #   extraction, layout analysis, selection model, search, indexing
    security/            #   permissions, encryption policy, signature build/validate LOGIC
    render/              #   tile geometry, DPI policy, render request scheduling & cache policy
    batch/               #   action sequences, runners, reports
    settings/            #   typed settings store
    backend.h            #   ↙ INTERFACES core needs from the engine (see 4.2)
  pdf/                   # PDF ENGINE — the only code that may include PDFium or write PDF bytes
    cos/                 #   first-party: lexer, object model, xref, filters, crypt, incremental writer
    render/              #   PDFium facade: open, page tree, rasterize, extract text
    ops/                 #   engine-side realization of each mutation (annots, pages, fields, redact)
  platform/              # OS ABSTRACTION
    platform.h           #   interfaces only (see 4.3)
    win/                 #   the Windows backend — the only OS-specific code
  i18n/                  # .ts / .qm string catalogs (DATA)
  res/                   # icons, cursors, stamp templates, default profiles (DATA)
  corpus/                # test PDFs incl. malformed, encrypted, signed, XFA (DATA)
  golden/                # reference page rasters for the render tests (DATA)
  tools/                 # layer-lint, i18n-lint, license-audit, golden-update, vcpkg ports
  tests/                 # unit, golden, roundtrip, fuzz targets
  cmake/                 # toolchain-mingw.cmake (the pinned GCC), warning flags, deploy helpers
  CMakeLists.txt  CMakePresets.json  vcpkg.json
```

### 4.2 The dependency direction — inward only, stated once

```
                    app/            (composition root: creates every concrete, wires nothing else)
                      │ owns & injects
        ┌─────────────┴─────────────┐
        ▼                           ▼
      ui/ ──────uses──────▶      core/ ──────uses──────▶  core/backend.h   (interfaces)
                                    │                     platform/platform.h  (interfaces)
                                    │                              ▲            ▲
                                    │                    implements│            │implements
                                    ▼                              │            │
                              (nothing outward)                  pdf/     platform/win/
```

**The rule, in full:**

- `core/` depends on **nothing** but the standard library, `QtCore` (for `QString`, containers, and
  signals — a deliberate, documented exception), a short allowlist of **portable pure-computation
  libraries** (ICU, HarfBuzz, Hunspell, QuickJS-ng — headless, no OS or UI surface; the reflow and
  text engines genuinely need them and putting shaping behind an interface would buy nothing), and
  its own two interface headers. **Since Stage 8c (2026-12-24) ICU and HarfBuzz are linked into `rawpage_core`,
  PRIVATE**, for `core/text/TextShaper` -- the first use of this allowlist. **Since Stage 9 T2 (2026-12-28) QuickJS-ng
  is too** (`Stage9-Forms-Plan.md` Q1), for `core/forms/FieldScript`: a form's scripts are not deterministic computation
  of ours, so it enters WITHOUT its `libc` feature, behind D9-13's budgets -- its only surface is the host objects
  `core/` itself hands a script. It **never** includes `ui/`, `pdf/`, `platform/win/`, `QtWidgets`,
  `QtGui`, PDFium, or any OS header. `tools/layer-lint` enforces the allowlist, so extending it is a
  deliberate act, not a drift.
- `core/` reaches the PDF engine only through `core/backend.h`, which declares **seven** interfaces
  (Stage 2 T1, decision D2-7): `IDocumentBackend`, `IPageRasterizer`, `ITextExtractor`,
  **`MutationSink`**, `ISigner`, `IOcrEngine`, `IIndexer`. This list read six until it was checked
  against the header at Stage 2 T16 — `MutationSink` is the one every mutating stage from Stage 3
  onward is built on, and it is the one that was missing. An unimplemented interface returns an
  `Unsupported` `Result` naming itself and the method, never a silent success; **two of the seven
  are implemented** as of Stage 2.
- `core/` reaches the OS only through `platform/platform.h`.
- `pdf/` implements `core/backend.h`. It is the **only** place a `FPDF_*` symbol or a PDF byte write
  may appear. It does not know `ui/` or `core/`'s concrete classes exist beyond the interface header.
  **`pdf/ops/` may link HarfBuzz's subsetter, PRIVATE** (the user's answer to `Stage8-SaveExport-Plan.md` Q3, 2026-12-03; built
  at its T8): making a font smaller writes PDF bytes, which is this layer's alone.
- `ui/` may use `core/` and the interface headers. It may **never** include `pdf/` or
  `platform/win/`, and it may **never** mutate a document except by constructing a `Command` and
  handing it to the journal.
- `platform/win/` implements `platform/platform.h` and nothing else.
- `app/` is the **only** translation unit that names a concrete backend or a concrete platform
  implementation.
- `i18n/`, `res/`, `corpus/`, `golden/` are **data, not code**. Nothing links them; they are loaded
  at runtime or by tests.

This is machine-checked, not trusted: `tools/layer-lint` fails CI on any include that crosses a
boundary the wrong way; on a PDFium call **or handle** named outside **`pdf/render/`** — narrowed
from `pdf/` at Stage 2 T2, because `pdf/cos/` is first-party by rule; on a filesystem write outside
`pdf/`, `core/settings/`, `tools/` and `tests/`; on a path read out of `argv` outside
`app/main.cpp`; and on a `QAction` constructed outside `ui/shell/ActionFactory.cpp`. **One narrowing
of the rule above is real and cannot be read off this diagram**: `pdf/render/` may include
`platform/platform.h` and the rest of `pdf/` may not (Stage 2 T16), because PDFium's font mapper is
a process-global hook and that file is where the two boundaries meet.
[`tools/layer-lint/rules.json`](../tools/layer-lint/rules.json) is the executable form of all of it
and is the copy that cannot go stale.

### 4.3 What Qt gives us for free, versus what needs platform code

The abstraction in `platform/` is derived from the right-hand column of this table and from
[`Features.md` §10](./Features.md#10-portability-note-windows-first-portable-design) — **not** from
speculation. If Qt already does something cross-platform, it does **not** get an interface.

**Qt already provides, cross-platform — so these do NOT go behind `platform/`:**
windows, dialogs, docking, tabs, menus, and toolbars · event loop and signals · file I/O and
watching · settings files · text layout and font rendering for *UI* text · basic clipboard
(text/image) · drag-and-drop · network (for updates, timestamp servers, OCSP, LDAP over TCP) ·
XML and JSON · threading and thread pools · `QPrinter`/`QPrintDialog` for *ordinary* printing ·
image codecs for UI assets · translation loading · per-monitor DPI handling for *widgets* ·
process launching · SVG icon rendering · high-precision timers.

**Needs platform code — this list *is* the justification for `platform/`:**

| Interface | Why Qt cannot do it |
|---|---|
| `IShellIntegration` | File-type registration, context-menu verbs, thumbnail provider, preview handler, and a content-index filter are COM server registrations. |
| `IPrinterDriverService` | Installing and servicing a **virtual PDF printer** is a print-monitor/driver task, entirely outside Qt. |
| `IScanner` | Qt has no imaging-device API. |
| `ICertificateStore` / `ICryptoProvider` | Signing must use the OS store, smart cards, and HSMs through the platform's crypto provider; Qt exposes no such surface. |
| `ISecretStore` | Qt has no OS-key-protected secret storage. |
| `IFontResolver` | Resolving a *fallback for a missing embedded document font* requires the platform's font-matching engine; Qt's font DB serves UI text, not document glyph substitution. |
| `IAcceleratedSurface` | Presenting rendered tiles through the platform's accelerated 2D API, with a software fallback. |
| `IRichClipboard` | Vector-metafile and HTML clipboard flavours beyond `QClipboard`'s text/image. *(Corrected 2026-10-01: the HTML half is NOT beyond Qt — Qt's Windows platform publishes `text/html` as CF_HTML, measured by reading it back through Win32 at Stage 5 T5, `Stage5-TextSearch-Testing-Guide.md` A-50. The reason that remains is the vector metafile, which needs PDFium's HDC path and is `DW-2` in `Deferred-Work.md`; `WinRichClipboard` is Stage 12's paste path — `Stage5-TextSearch-Plan.md` D5-10.)* |
| `ISingleInstanceBus` | Qt's local-socket trick works, but the file-open handoff and activation-to-foreground are OS behaviours worth isolating. |
| `IOfficeBridge` | Driving the installed office suite and hosting its add-ins is COM automation. |
| `IBrowserBridge` | The browser extensions' native-messaging host is an OS registration. |
| `IRightsManagement` | Enterprise information-protection labels come from a platform SDK. |
| `IProcessSandbox` | Launching a restricted child process for protected view uses OS job/token APIs. |
| `IPowerSession` | Sleep/resume, battery-saver render throttling, and session lock notifications. |
| `IDisplayTopology` | Monitor enumeration with per-monitor DPI and topology-change notification, beyond what `QScreen` reports. |
| `IDurableFiles` | Forcing a file's data to stable storage, and replacing a file while keeping its creation time, security descriptor and alternate data streams — the `Zone.Identifier` stream that marks a download among them. `QSaveFile` renames over its target, which gives the result the temporary file's identity, and Qt has no public flush-to-disk. **Added 2026-09-15 at Stage 3 T7** by `Stage3-Mutation-Plan.md` D3-4, whose Save writes a new file and replaces the target with it; T8 added removing a temporary file and asking whether its writer process still exists, which Qt also cannot answer. |
| `IPrinting` | Tray selection by name, the printer's real duplex and colour capabilities, and submitting a job with a page range the driver understands. **Added 2026-08-23 at Stage 1 T7** — `platform/win/WinPrinting` has had a row in [`Architecture-FileMap.md` §3.12](./Architecture-FileMap.md#312-platform--the-os-abstraction) since the map was written, and `platform/win/` may hold nothing that does not implement a declared interface, so this row was missing rather than the file being wrong. *Ordinary* printing stays with `QPrinter` and is **not** behind it. |

**Eighteen interfaces, in seventeen rows** — `ICertificateStore` and `ICryptoProvider` share one. The
eighteenth, `IDurableFiles`, was added at Stage 3 T7; the rest of this paragraph is the Stage 1 T7
measurement that set the figure at seventeen.
The count is stated as interfaces rather than rows because it was previously counted as rows and
came out one short: the accessibility removal recorded the figure going "sixteen to fifteen" when
what actually changed was sixteen rows to fifteen, and `IPrinting` had never been written down at
all. Measured at Stage 1 T7 against `platform/platform.h` and `Architecture-FileMap.md` §3.12,
which then agreed at seventeen and agree at eighteen since Stage 3 T7; `tests/platform/`'s census case
asserts the count against the header.

Seventeen sounds like a lot until you notice the shape: it is **wide and shallow**. Most are three
to six methods and none of them is in the document-editing path. That is the correct trade for this
product — the OS surface is broad because the *feature set* is broad, but the document engine stays
entirely platform-free and therefore entirely unit-testable.

---

## 5. The headline cross-cutting concern, designed end-to-end: mutation-through-commands

### 5.1 The problem it solves

A PDF editor has dozens of mutation entry points — the ribbon, panes, page-view tools, form filling,
batch sequences, the command line, form JavaScript, and Write-mode typing. If each is allowed to
change the document its own way, then undo becomes partial, crash recovery becomes impossible,
incremental save cannot know what changed, a signature can be silently invalidated, and no test can
assert that an operation is reversible. Every one of those failures is architectural, not
incidental. So the mutation path is designed **now**, once.

### 5.2 The rule

> **Every change to a document is a `Command`, applied through the `CommandJournal`. There is no
> other way to change a document. No code in `ui/` or `core/` may write PDF bytes.**

### 5.3 Runtime component and API

```cpp
// core/cmd/Command.h
class Command {
public:
    virtual ~Command() = default;
    virtual CatalogText name() const = 0;       // for the undo menu: {catalog key, arguments}, never a
                                                //   sentence -- core/ has no tr(); ui/ resolves it
                                                //   (convention 5; Stage 3 guide I-01)
    virtual Scope    scope() const = 0;           // which pages/objects it touches
    virtual bool     apply (Document&, MutationSink&) = 0;   // forward
    virtual bool     revert(Document&, MutationSink&) = 0;   // exact inverse
    virtual QJsonObject serialize() const = 0;    // for the recovery journal & batch replay
    static  std::unique_ptr<Command> deserialize(const QJsonObject&);
};

// core/cmd/CommandJournal.h
class CommandJournal {
public:
    bool  run(std::unique_ptr<Command>);   // apply + push onto undo, clear redo, append to recovery
    bool  undo();
    bool  redo();
    void  beginGroup(const QString& name); // compound ops (e.g. "Insert 12 pages") undo as one
    void  endGroup();
    bool  isDirty() const;
    Revision revision() const;             // monotonic; render caches key off this
    void  markSaved(Revision);
signals:
    void  mutated(Scope);                  // renderers/panes invalidate exactly what changed
    void  dirtyChanged(bool);              // dirty = history position != saved position, NOT revision
};
```

`MutationSink` is the *only* channel from a command to the engine. It is an interface declared in
`core/backend.h` and implemented in `pdf/ops/` — so a command expresses **intent**
(`setPageRotation(3, 90)`), and the engine decides how that becomes objects and bytes. A command
can be unit-tested against a mock sink with no PDF at all.

### 5.4 On-disk format

Two artifacts, deliberately separate:

**The document.** Saving appends an **incremental update** to the existing file: the changed
indirect objects, a new cross-reference section, and a trailer whose `/Prev` points at the previous
one. The original bytes are never **re-serialized**: since Stage 3 (`Stage3-Mutation-Plan.md` D3-4,
the user's decision) a save writes them, **copied verbatim**, followed by the update, to a new file
beside the target, re-reads it, and atomically replaces the target — so the bytes a signature covers
are identical on disk (§3.3 A4) and no instant leaves a torn file. The update is kilobytes; the save's
I/O is the whole file, measured at Stage 3 T8 at 1.6 s for a 200 MB file on a local SSD.
`Save As` wrote through the same incremental path at Stage 3, and **since Stage 7 T6 is the full rewrite** (`Stage7-Assembly-Plan.md` D7-25):
compacted, every surviving object keeping its number, the only path that discards the open document's revision history. Outputs that
**renumber** — optimized, linearized, conforming — are **copies** the open document never moves onto (`Stage8-SaveExport-Plan.md` Q1). A document opened read-only or with insufficient permissions
refuses `run()` before a command is constructed, not after.

**The recovery journal.** `%LOCALAPPDATA%\RawPage\recovery\<docid>-<pid>-<n>\` holds a lock, `meta.json` (source
path, size, mtime, hash) and `journal.ndjson` — one operation per line (run, undo, redo, group begin
and end; built at Stage 3 T9, `Stage3-Mutation-Plan.md` D3-11), appended and `fsync`ed before the
operation returns, and truncated when the document is saved. On launch, any journal whose `meta.json` still matches
its source file is offered for replay; each command deserializes and re-applies in order. A journal
whose source no longer matches is offered as "recover to a new file" instead of silently replaying
onto changed content.

### 5.5 Fallback behaviour

- A command whose `apply()` returns false leaves the document untouched and is not journalled —
  partial application is a bug, and a debug build asserts on it.
- A command that cannot be serialized (`serialize()` returns an empty object) still works for
  undo/redo but marks the journal **non-recoverable** from that point, and the UI says so.
- Replay of a recovery journal that fails at command *k* stops there, keeps the first *k-1*, and
  reports which command failed rather than discarding the whole recovery.
- A malformed source PDF is repaired on open into a *reconstructed* object model; the repair report
  is attached to the `Document` and shown in the message bar, and the first save is forced to
  `Save As` so a damaged original is never appended to.
- If the recovery directory is unwritable, editing still works — the journal degrades to
  in-memory-only and the UI warns once.

### 5.6 How it stays enforced

Four independent gates, because a convention that depends on reviewer attention will not survive
a hundred stages. **All four are live**: `mutation-lint` arrived at Stage 3 T6, the task after the
`Command` registry it checks — and until then the `checks` target said *three* rather than four,
which is what kept an unbuilt gate from reading as a passing one.

1. **`tools/layer-lint`** (CI, blocking) — fails on: a PDFium call **or handle** named outside
   **`pdf/render/`** (narrowed from `pdf/` at Stage 2 T2, because `pdf/cos/` is first-party by rule
   and is half of what the portable presets build on Linux); any
   `QFile`/`std::ofstream`/`CreateFile` write outside `pdf/`, `core/settings/`, `tools/` and
   `tests/` — the last two because a gate and a test fixture write by definition; a path read out of
   `argv` outside `app/main.cpp`; a `QAction` constructed outside `ui/shell/ActionFactory.cpp`; an
   OS header in `platform/platform.h`; an engine or QtGui include in `core/backend.h`; any
   `#include` of `ui/` from `core/` or `pdf/`; and any `#include` of `pdf/` or `platform/win/` from
   `ui/` or `core/`. **[`tools/layer-lint/rules.json`](../tools/layer-lint/rules.json) is the
   executable form and the copy that cannot go stale** — this list is a summary and has already
   drifted from it once (corrected at Stage 2 T16).
2. **`tools/mutation-lint`** (CI, blocking) — **Stage 3.** Every `Command` subclass must be listed in
   `core/cmd/CommandRegistry.cpp`; every registered command must have a round-trip
   serialize/deserialize test and a revert test. A new command with no test fails the build.
3. **A reversibility property test** (unit) — for each registered command, over the corpus:
   `apply` then `revert` must restore a structural hash of the document exactly.
4. **A save-fidelity round-trip test** — open → run a command → incremental save → reopen →
   assert the mutation is present, the untouched objects are byte-identical, and any pre-existing
   signature still validates.

### 5.7 Build-time check

`cmake --build --target checks` runs the gates that exist — **`layer-lint`, `license-audit` (§8) and
`i18n-lint` (D6), and it prints *three*** — and gains `mutation-lint` at Stage 3. A target that
claimed four while running three would be the exact failure these gates exist to prevent, one level
up. CI runs `checks` **before** compiling, so a layering violation fails in seconds rather than
after a full build.

---

## 6. Dependencies & build

### 6.1 Qt 6.11.1 modules

`QtCore` · `QtGui` · `QtWidgets` · `QtNetwork` (updates, timestamp/OCSP/LDAP) · `QtSvg` (icons) ·
`QtPrintSupport` · `QtConcurrent` · `QtMultimedia` (audio comments, video annotations) ·
`QtLinguistTools` (build-time only). **All nine are present in the installed prefix** — verified
2026-08-17 against `C:\Qt\6.11.1\mingw_64\lib\cmake`, so no module gap blocks any stage.

**`QtMultimedia` ships its Windows Media Foundation backend ONLY** — decided 2026-10-04 by the user's
answer to `Stage6-Annotations-Plan.md` Q5 (D6-18), when Stage 6's audio comments became its first
user. The installed prefix carries two Windows backends: `plugins\multimedia\windowsmediaplugin.dll`
(Media Foundation, the operating system's) and `plugins\multimedia\ffmpegmediaplugin.dll`, which
brings `avcodec-61`, `avformat-61`, `avutil-59`, `swresample-5` and `swscale-8` with it (read from
`C:\Qt\6.11.1\mingw_64` on 2026-10-04). **The FFmpeg plugin and those five DLLs are never deployed**:
Stage 6's `Sound` annotations carry raw PCM, so no codec is involved, and FFmpeg would add five DLLs
and a licence review of its own build configuration for nothing the product needs. Stage 6's guide
case A-07 checks the deployment. `QtMultimedia` links into `ui/` only — never `core/`. **Built at Stage 6 T14
(2026-10-16, `Stage6-Annotations-Plan.md` D6-41(j))**: `ui/CMakeLists.txt` deploys `Qt6Multimedia.dll` and
`multimedia\windowsmediaplugin.dll` beside the executable — windeployqt's layout, an application library path
Qt searches — and never the FFmpeg plugin; and because Qt 6 PREFERS FFmpeg wherever its plugin can be found,
and a developer's PATH reaches the Qt prefix whose `plugins\multimedia` holds both, the product sets
`QT_MEDIA_BACKEND=windows` before any multimedia object exists (`ui::useMediaFoundation`) unless the environment
already names one. Measured the same day: a test process loads
`build\x64-release\bin\multimedia\windowsmediaplugin.dll` and no `ffmpegmediaplugin.dll`, and `license-audit` reads
five Qt modules with Multimedia among them.

**`QtPrintSupport` is the SIXTH linked module, since Stage 8 T13 (2026-12-12, `Stage8-SaveExport-Plan.md` D8-24)**:
`QPrinter` for `ui/print/PagePrinter` and `ui/dialogs/PrintDialog`, linked into `ui/` only (and the platform suite, whose
A-81 oracle is `QPrinterInfo`) -- never `core/`, whose `core/print/PrintPlan` decides what is printed and names no printer.
LGPL-3.0 like the rest, dynamically linked. It brings no plugin: Qt 6's Windows print support is inside the module, so
nothing is deployed beyond `Qt6PrintSupport.dll`, found as `Qt6Widgets.dll` is. `license-audit` read **six Qt modules**
the same day.

**Explicitly not taken:** `QtWebEngine` (enormous, and we render PDFs ourselves), `QtCharts` and
`QtDataVisualization` (**GPL-3.0 only under the open-source license — taking either would breach
D4**), `QtQuick`/QML (D2).

⚠️ **`QtCharts` is installed on this machine** (`qt.qt6.6111.addons.qtcharts`), sitting in the same
prefix as everything we do use. Having it on disk breaches nothing — only *linking* it would — but it
means the D4 trap is one `find_package(Qt6 COMPONENTS Charts)` away rather than an install step away.
`tools/license-audit`'s Qt-module allowlist is therefore load-bearing from Stage 0, not a formality
for later, and its fixture set must include "a build that links Qt Charts" as a case that fails.

### 6.2 Third-party libraries

| Library | License | Purpose |
|---|---|---|
| **PDFium** | BSD-3-Clause | PDF parsing, rasterization, text extraction, AcroForm rendering (D3) |
| zlib | zlib | `FlateDecode` |
| libjpeg-turbo | BSD-3 / IJG | `DCTDecode` |
| OpenJPEG | BSD-2 | `JPXDecode` |
| libtiff | libtiff (BSD-like) | TIFF import/export |
| libpng | libpng | PNG import/export |
| FreeType | FTL or GPL-2 → **take FTL** | Document glyph rasterization for embedded fonts |
| HarfBuzz | `MIT-Modern-Variant AND MIT` *(settled with its text at Stage 8 T8, 2026-12-09, before anything linked it: the "Old MIT" text and Microsoft's MIT for the shaping data; §8.2)* | Font subsetting in `pdf/ops/` (Stage 8, `Stage8-SaveExport-Plan.md` Q3); **shaping for drawn text, linked PRIVATE into `rawpage_core` since Stage 8c T3** (`core/text/TextShaper`, 2026-12-24) -- every typed comment, decoration, label and report in a script that needs it; the reflow engine (Stage 13) will reuse it |
| ICU | `Unicode-3.0` *(settled with its text at Stage 8c T1, 2026-12-24, the first time anything built it: ICU 78's Unicode License V3, the successor of Unicode-DFS-2016; §8.2)* | Bidirectional order, script and line breaks for drawn text, **linked PRIVATE into `rawpage_core` since Stage 8c T1 to T3** (`core/text/ScriptFaces`, `TextShaper`; `icuuc78.dll` and `icudt78.dll` ship beside the product, Stage 8c guide A-03); later collation, boundary analysis, transliteration, encoding conversion |
| QuickJS-ng 0.19.0 *(0.16.1 from Stage 9 T2; 0.19.0 since 2026-12-31, the user's decision at Stage 9 guide I-08, from the overlay port `tools/ports/quickjs-ng` with ONE patch of ours -- an interrupt poll at each indexed read, without which a native loop over a sparse array held the script thread past every budget)* | `MIT AND Unicode-3.0` *(settled with its text at Stage 9 T2, 2026-12-28, the first time anything built it; §8.2; both texts unchanged at 0.19.0)* | **The engine of a form's JavaScript** (`Stage9-Forms-Plan.md` Q1, the user's choice 2026-12-27), **linked statically and PRIVATE into `rawpage_core` since Stage 9 T2** behind `core/forms/FieldScript` -- **without its `libc` feature**, so no `std` or `os` module exists to reach; one runtime per document with a memory limit and an interrupt budget (D9-13) |
| Hunspell | **LGPL-3.0** — upstream is `MPL-1.1 OR LGPL-2.1-or-later OR GPL-2.0-or-later`; **we elect the LGPL branch, taken as 3.0** (see note) | Spell checking in Write mode and in comments |
| OpenSSL 3.x | Apache-2.0 | PDF encryption primitives, PKCS#7/CMS signatures, OCSP, timestamps |
| Tesseract + Leptonica | Apache-2.0 / BSD-2 | OCR (a later stage; interface declared early) |
| Xapian | **GPL-2.0 → REJECTED** | — full-text index; use a first-party inverted index instead (see R2) |
| Catch2 v3 | BSL-1.0 | Unit tests |
| WiX Toolset v4 | MS-RL | MSI authoring |
| **libstdc++ / libgcc** (GCC runtime, shipped as DLLs) | **GPL-3.0-or-later WITH GCC-exception-3.1** | The C++ standard library and unwinder our binaries link against (D1) |
| **mingw-w64 runtime** (`libwinpthread`, CRT import libs, Win32 headers) | Permissive mix — public domain / ZPL-2.1 / MIT / BSD-2, recorded per component | Win32 API headers, import libraries, and threading runtime |

**Hunspell's licence, corrected 2026-08-18 (Stage 0, task T8).** This table previously said
"MPL-2.0", which upstream does not offer. Verified against
[`license.hunspell`](https://github.com/hunspell/hunspell) and vcpkg's port manifest, the grant is
**`MPL-1.1 OR LGPL-2.1-or-later OR GPL-2.0-or-later`**. We elect the **LGPL** branch, and because that
grant reads *"or later"* we take it specifically as **LGPL-3.0** — the identifier §8.2 already
allows, and precisely Qt's licence. One obligation model therefore covers both libraries: dynamic
linking, user-replaceable binaries, and a corresponding-source offer, all of which the release gate
already tests for Qt. MPL-1.1 would have been the lighter election (file-level copyleft, no relinking
obligation), and was declined because a second, differently-shaped obligation set costs more to
comply with than the stricter licence does. **§8.2's allowlist needs no change** — which is the point:
the gate was not satisfied by widening it.

**Every entry above is permissive except Qt, Hunspell (both LGPL-3.0), and the GCC runtime, which is
GPL-3.0 *with the Runtime Library Exception* — and that exception is the whole reason it is allowed
here.** See §8.1; this is
the one place D4's flat "no GPL in the tree" rule needs a named, reasoned carve-out rather than a
substring match. The two genuine GPL-family traps found while assembling this list — Qt
Charts/DataVisualization and Xapian — are recorded explicitly so nobody adds them later believing
they were merely overlooked.

### 6.3 Build and dependency management

- **CMake ≥ 3.25**, one `CMakeLists.txt` per layer, layers as separate static libraries
  (`rawpage_core`, `rawpage_pdf`, `rawpage_platform`, `rawpage_ui`) linked by one `rawpage` executable.
  Making them separate targets is what lets the linker itself catch some layering violations.
- **Toolchain, pinned (D1, A7).** `cmake/toolchain-mingw.cmake` points at
  `C:\Qt\Tools\mingw1310_64` — **GCC 13.1.0, `x86_64-w64-mingw32`, SEH, posix threads, msvcrt** — and
  asserts version, triple, and CRT at configure time. **The pin is Qt's own bundled compiler**, so
  "does our toolchain match Qt's" is true by construction rather than by discipline. A developer who
  substitutes an MSYS2 UCRT64 or newer MinGW-Builds GCC gets a configure failure, which is the whole
  point. The prefix path itself is a cache variable with that default, not a hard-coded string.
- **The Qt install is the build environment.** CMake **3.30.5** (`C:\Qt\Tools\CMake_64`) and Ninja
  **1.12.1** (`C:\Qt\Tools\Ninja`) ship with it and satisfy D7's ≥ 3.25; `windeployqt` is at
  `C:\Qt\6.11.1\mingw_64\bin`. A build machine needs Qt and vcpkg, nothing more. The bundled
  binutils cover the two toolchain-specific jobs this plan depends on: `gendef` + `dlltool` for
  PDFium's import library (A6), and `gdb` + `addr2line` for DWARF symbolization.
- **`CMakePresets.json`**: `x64-debug`, `x64-release`, `arm64-release`, plus two presets that do not
  run on Windows — `portable-asan` and `portable-fuzz` (see *Sanitizers and fuzzing* below).
- **Flag set** — the intent-by-intent translation is tabulated at the end of this section.
- **vcpkg manifest mode** (`vcpkg.json` with a pinned baseline commit) on **`x64-mingw-dynamic`**, so
  builds are reproducible. Any dependency vcpkg lacks — or lacks *on that triplet* (A5) — gets a
  vendored port in `tools/ports/`.
- **Qt is not built by vcpkg.** It comes from Qt's official Windows MinGW distribution, both because
  vcpkg's Qt-on-MinGW path is fragile and because D8 requires us to ship a Qt the user can rebuild
  and drop in — an upstream binary is the easiest such build to reproduce.
- **PDFium is consumed as a DLL through its C API** (A6). No C++ object, exception, `FILE*`, or
  heap pointer ownership crosses that boundary — a rule the `pdf/render/` facade already enforces
  for design reasons and that now also carries an ABI reason.
- **Warnings are errors** (`-Werror`) in CI for `core/` and `pdf/`; `ui/` gets a grace list that must
  shrink. Note that a GCC upgrade can introduce new warnings where MSVC would not have — the
  toolchain pin above is what keeps `-Werror` from turning into a random build break.
- **Sanitizers and fuzzing — the one real capability loss.** MinGW-w64 GCC ships **no** ASan, UBSan,
  or TSan runtime, and GCC has no libFuzzer. Confirmed on the pinned toolchain, not assumed: a
  recursive search of `C:\Qt\Tools\mingw1310_64` finds no `*asan*` or `*ubsan*` runtime at all. Coverage is preserved by moving those gates to code
  that is portable *by rule*: `core/` must already build with no display and no PDF engine, and
  `pdf/cos/` is first-party portable C++. So `portable-asan` and `portable-fuzz` build **`core/` +
  `pdf/cos/` + their unit and fuzz targets on Linux** (GCC/clang) with ASan+UBSan and libFuzzer.
  This costs a CI job and buys back both gates — and it mechanically proves the portability the
  architecture already claims. For Windows-only code (`platform/win/`, `ui/`) the substitutes are
  Application Verifier, Dr. Memory, `_GLIBCXX_ASSERTIONS`, and `-fstack-protector-strong`. An
  `x64-clang-asan` preset over LLVM-MinGW (whose ASan *does* work on Windows) is the documented
  escape hatch if a leak is ever localized to Windows-only code. **Open decision O10.**
- **Debug info is DWARF, not PDB.** Nothing in the toolchain writes a `.pdb`, so a minidump is not
  symbolized by the usual Windows tooling out of the box: release builds keep their unstripped
  binaries in a build-ID-keyed symbol archive, and `app/CrashHandler`'s reports are symbolized from
  DWARF. Budget this at Stage 1 when the crash handler is written, not at Stage 15 when the first
  field crash arrives.
- **Packaging**: `windeployqt` copies the Qt DLLs beside `rawpage.exe` (`--compiler-runtime` brings the
  GCC runtime DLLs with them); WiX packages that tree; a separate MSIX target wraps it for per-user
  install. The virtual printer driver and the shell extensions are separate MSI features,
  individually installable — see R8 for the parts of that surface a GCC toolchain does not reach.

**Flag translation** from the MSVC formulation this plan previously carried, so that nothing is
silently dropped in the move:

| Intent | Was (MSVC) | Now (g++) |
|---|---|---|
| Warning level | `/W4` | `-Wall -Wextra -Wpedantic -Wshadow -Wnon-virtual-dtor` |
| Standards conformance | `/permissive-` | g++'s default (conforming lookup, no MS extensions); keep `-fno-ms-extensions` explicit so nobody turns it back on |
| Language version | `/std:c++20` | `-std=c++20` — **not** `gnu++20` |
| Source / execution charset | `/utf-8` | `-finput-charset=UTF-8 -fexec-charset=UTF-8` |
| Large object files | `/bigobj` | `-Wa,-mbig-obj`, which debug builds of template-heavy TUs will need |
| Unicode entry point | `/ENTRY:wWinMainCRTStartup` | `-municode` |
| GUI subsystem, no console window | `/SUBSYSTEM:WINDOWS` | `-mwindows` |
| Dead-code stripping | `/OPT:REF` | `-ffunction-sections -fdata-sections -Wl,--gc-sections` |
| Static analysis | `/analyze` | ~~`-fanalyzer` on `core/` and `pdf/cos/`~~ **— not viable, see below** — **clang-tidy** is the route |
| Debug symbols | `/Zi` → `.pdb` | `-g` → DWARF in the binary, in **every** configuration including Release; see the symbol-archive note above |

**`-fanalyzer` measured and dropped, 2026-08-18 (Stage 0, task T2).** GCC's analyzer is built for C.
On the pinned GCC 13.1.0 it false-positives on the simplest possible C++:

```
int main() { std::string s = "x"; return s.size(); }
warning: leak of 's.…basic_string<char>::_M_dataplus.…_M_p' [-Wanalyzer-malloc-leak]
```

Since this table puts it on `core/` and `pdf/cos/` — precisely the two layers that carry `-Werror` —
enabling it would fail the build on any file that touches `std::string`. Suppressing the noise with
`-Wno-analyzer-*` would leave a flag that looks like static analysis and performs none, which is worse
than not having it. **clang-tidy, already named in the same row, is the static-analysis route**; it is
scheduled with the first real `core/` code. `cmake/RawPageWarnings.cmake` records this at the point
where a reader would otherwise wonder why the flag is missing.

---

## 7. Recommended first milestone (foundation vertical slice)

Chosen for **risk retirement, not feature count**. It is a deliberately unimpressive product — you
can open a PDF, look at it, rotate one page, undo that, and save — but it drives a signal through
**every** architecturally dangerous seam at once, so that if any of the five big decisions is wrong
we learn it in the first weeks, when it is still cheap.

1. **App shell.** `main()` → composition root → main window with a ribbon, a document tab bar, and
   a status bar. One typed settings store. The action layer with `KeyContext` dispatch. String
   catalogs wired with a non-English locale actually loaded.
   → *Proves D2, D6, A3, and the composition-root discipline.*
2. **Open and render.** `pdf/render/` opens a file through the PDFium facade; `core/render/`
   computes tile geometry at the active monitor's physical DPI; a worker pool rasterizes; the viewer
   presents tiles. Scroll, zoom, and page-layout modes work; the window is dragged between two
   monitors at different scaling and re-renders correctly.
   → *Proves D3's read half, D10, A2, and the per-monitor DPI story — the single most likely place
   to discover the design is wrong.*
3. **One real mutation, reversibly.** `RotatePageCommand` runs through the journal:
   `ui/` constructs it, `core/` applies it, `pdf/ops/` realizes it, the viewer invalidates only the
   affected page, `Ctrl+Z` puts it back.
   → *Proves D5's runtime half, the `MutationSink` boundary, and that `ui/` can cause a change
   without touching the engine.*
4. **Incremental save, and get the bytes back.** Save writes an incremental update through
   `pdf/cos/`'s writer; reopening shows the rotation; a diff shows the original bytes are intact;
   a pre-signed corpus file still validates its signature after an unrelated incremental edit.
   → *Proves D3's write half — our own COS layer, the riskiest first-party code in the project —
   plus A4.*
5. **Crash and recover.** The recovery journal is written as the command runs; the process is
   killed; the next launch offers and replays the rotation.
   → *Proves §5.4's journal and §5.5's fallbacks.*
6. **One platform seam.** Double-clicking a `.pdf` in Explorer opens it in the already-running
   instance via `ISingleInstanceBus`, with `platform/win/` the only OS-aware code involved.
   → *Proves the `platform/` boundary is real and that `app/` is the only integrator.*

**What this slice deliberately does not include:** any annotation, any form, any text editing, Write
mode, security, or export. None of those carry architectural risk once 1–6 hold; all of them carry a
lot of *work*. Ordering work before risk is how architectures get discovered to be wrong in month
nine.

**Go/no-go gates on the slice.** If (2) cannot hold p95 tile latency under ~16 ms at the target DPI,
revisit D10's tiling policy before building anything on it. If (4) cannot preserve a signature,
revisit the incremental-writer design before a single annotation is written.

---

## 8. Licensing & compliance

### 8.1 Obligation → concrete action

**Qt 6.11.1 under LGPL-3.0** — the only copyleft-family license in the tree apart from the GCC
runtime's exception below, and the whole reason D8 exists:

| Obligation | Concrete action |
|---|---|
| The library must be **replaceable** by the user with a modified version. | Ship Qt as **DLLs beside `rawpage.exe`**, deployed by `windeployqt`. **Never** `-static`. Never sign-lock, checksum-verify, or otherwise anti-tamper the Qt DLLs. A CI check asserts no Qt symbol is statically linked into `rawpage.exe`. |
| Convey the LGPL-3.0 and GPL-3.0 license texts. | `res/licenses/LGPL-3.0.txt` and `GPL-3.0.txt` installed to `<installdir>\licenses\`, listed in the MSI manifest. |
| State that Qt is used and under which license. | Help → About → **Third-Party Notices**, generated at build time from `tools/license-audit`'s output — so a new dependency cannot ship without appearing there. |
| Offer the corresponding source of the Qt version we ship, including any patch we apply. | Host the exact Qt source tarball and any patch series at a stable URL; the About dialog links it; the URL and the Qt commit hash are recorded in `THIRD-PARTY.md` per release. **If we ever patch Qt, that patch must be published.** |
| Do not use Qt modules whose only open-source license is GPL-3.0. | `tools/license-audit` fails the build on any link against Qt Charts, Qt Data Visualization, Qt Virtual Keyboard, or any module its allowlist does not name. |
| Allow reverse-engineering for the purpose of debugging modifications to the library. | Do not add an EULA clause forbidding it. **Legal review owns this clause.** |

**PDFium, zlib, libjpeg-turbo, OpenJPEG, libtiff, libpng, HarfBuzz, ICU, OpenSSL, Tesseract,
Leptonica, Catch2 (BSD/MIT/Apache-2.0/zlib/BSL family)** — retain each copyright notice and license
text in `res/licenses/`, reproduce them in the Third-Party Notices dialog and in the installed
`licenses\` folder. Apache-2.0 additionally requires shipping any `NOTICE` file verbatim — the audit
tool checks for one per dependency.

**FreeType (dual FTL / GPL-2.0)** — record the FTL election explicitly in `THIRD-PARTY.md`; FTL
requires a credit in the documentation, which the Notices dialog provides.

**The GCC runtime (libstdc++, libgcc) — GPL-3.0 *with* the Runtime Library Exception.** D1 puts a
GPL-3.0-licensed library into every binary we ship, so this needs to be stated precisely rather than
discovered by an auditor:

| Obligation / condition | Concrete action |
|---|---|
| The Runtime Library Exception permits distributing a program under **any** license, including proprietary, provided the program was produced by an **Eligible Compilation Process**. | Compile only with stock GCC. **Never add a non-free GCC plugin to the build** — a proprietary plugin voids the exception and would retroactively make our own source GPL-3.0. This is a one-line rule with an unbounded downside, so `tools/license-audit` also asserts the compiler's plugin list is empty. |
| Record which runtime version we ship and under which terms. | The GCC runtime DLLs are listed in `THIRD-PARTY.md` with their exact version, the `GPL-3.0-or-later WITH GCC-exception-3.1` identifier, and the exception text in `res/licenses/GCC-exception-3.1.txt`. |
| Do not let the audit tool's no-GPL rule reject it — or, worse, let someone "fix" the rejection by dropping the entry. | The allowlist in §8.2 names the identifier **with its exception** explicitly. `tools/license-audit` must match whole SPDX expressions, **never a `GPL` substring**, or it will both false-positive here and false-negative on `LGPL-3.0`. |
| Keep the runtime replaceable, as for Qt. | Ship `libstdc++-6.dll`, `libgcc_s_seh-1.dll`, and `libwinpthread-1.dll` beside the executable. **Never `-static-libstdc++` or `-static-libgcc`**: besides the replaceability argument, a statically linked libstdc++ alongside a dynamically linked Qt built against the shared one is an ABI hazard in its own right. |

**RawPage's own source** — proprietary. No file in `core/`, `pdf/`, `ui/`, `app/`, or `platform/` may
be copied from a copyleft project. Any code arriving from outside the team needs a recorded
provenance line in `THIRD-PARTY.md` before it merges.

### 8.2 Third-party license register

`THIRD-PARTY.md` is generated, not hand-written: `tools/license-audit` walks the resolved vcpkg
manifest plus the Qt module list and emits, per dependency, its **name, exact version, license
SPDX identifier, upstream URL, source-offer URL where required, and whether a NOTICE file exists**.

**When the source-offer URL is expected to exist.** Not before there is a release to host a tarball
against. Until then each LGPL-3.0 component — currently **Qt** and **Hunspell**, the latter by our
own election (§8.1) — carries its obligation in `spdx-map.json` as a `TODO-BEFORE-RELEASE` string
naming what must be hosted and where it must be linked from, and `THIRD-PARTY.md` reproduces it
verbatim under *Source offers*. That is the required state for every stage before 15: the obligation
**stated, attached to its component, and visible in the generated file**. An obligation that has
silently disappeared from the register is a defect at any stage; one that is written down and
unfinished is not. §8.3 is where it stops being acceptable — the release gate below turns each entry
into a URL that must resolve and serve the exact shipped version.
The build fails if a dependency's SPDX identifier is not on the allowlist
(`BSD-2-Clause, BSD-3-Clause, MIT, 0BSD, bzip2-1.0.6, MIT-Modern-Variant AND MIT, Apache-2.0, Zlib, BSL-1.0, Unicode-DFS-2016,
Unicode-3.0, MIT AND Unicode-3.0, FTL, LGPL-3.0, libpng-2.0, libtiff, IJG, MS-RL, ZPL-2.1, GPL-3.0-or-later WITH
GCC-exception-3.1`) — which is what mechanically enforces D4. **`MIT AND Unicode-3.0` was added at Stage 9 T2** (2026-12-28) with
QuickJS-ng, the whole expression its port declares (`Stage9-Forms-Plan.md` Q1, the user's choice 2026-12-27): the engine's
MIT and the Unicode License V3 of its Unicode tables, each already on this list alone; the row alone was first read red
(`Stage9-Forms-Testing-Guide.md` A-06). **`Unicode-3.0` was added at Stage 8c T1** (2026-12-24, the user's approval) with ICU 78, whose licence text it is: the
Unicode License V3, the permissive successor of `Unicode-DFS-2016` — the notice kept, no copyleft. **`0BSD` was added at Stage 2 T7** with
`liblzma`, which arrives transitively with `tiff` under the `codecs` feature; it is BSD-2-Clause with
the attribution requirement removed, so it is strictly more permissive than two entries already here.
That same task made the gate audit the **resolved closure** rather than the declared manifest (issue
**I-02**), so a transitively-installed port can no longer reach the tree without a verdict.
**`bzip2-1.0.6` was added at Stage 2 T16**, with rows for `brotli`, `bzip2` and `libiconv` — the three
ports the `text` feature would have pulled — even though **Stage 2 links none of them**, which
`objdump -p` on the built executable measured rather than assumed. The rows are here so that the first
run after Stage 5 turns `fonts` on is a pass rather than a discovery. The identifier is named after
bzip2 1.0.6 while the port is 1.0.8, and that mismatch is SPDX's convention rather than an error.
**`MIT-Modern-Variant AND MIT` was added at Stage 8 T8** (2026-12-09), the whole expression HarfBuzz's port declares,
before anything linked it (`Stage8-SaveExport-Plan.md` Q3): the map had said `MIT`, and the installed copyright file
holds HarfBuzz's own "Old MIT" text -- SPDX's `MIT-Modern-Variant`, permission without fee with the notice and
disclaimers kept -- beside Microsoft's MIT for the shaping data; neither is copyleft. **The same task found the gate
judging only the default feature** (`Stage8-SaveExport-Testing-Guide.md` I-21): nothing told it which features a build
installs, so every port of `codecs` and `subsetting` had been a non-blocking warning; a port found in the installed tree
is now built, and `checks` passes the build's features.
The last entry is the GCC runtime and is allowed **only** in that exact
expression: bare `GPL-3.0-or-later` is a build failure, so dropping the exception (by adding a
non-free compiler plugin, or by pulling a differently-licensed runtime) fails the audit rather than
passing silently. Matching is on the whole expression — see §8.1's note on substrings.

### 8.3 Release gate (must all be ticked)

- [ ] `tools/license-audit` passes; no SPDX identifier outside the allowlist appears anywhere.
- [ ] No GPL or AGPL dependency is present, transitively included, or dynamically loaded — the GCC
      runtime under its Runtime Library Exception (§8.1) being the one named, reasoned exception.
- [ ] The build used stock GCC with **no non-free compiler plugin**, so the Runtime Library
      Exception holds. Recorded per release with the compiler version.
- [ ] Qt is linked **dynamically**; `objdump -p rawpage.exe | grep "DLL Name"` shows `Qt6Core.dll` etc.
      as imports.
- [ ] The GCC runtime DLLs are shipped beside the executable, not statically linked
      (`objdump -p` lists `libstdc++-6.dll`, `libgcc_s_seh-1.dll`, `libwinpthread-1.dll`).
- [ ] **No `Qt6Charts.dll` / `Qt6DataVisualization.dll` among the imports or in the shipped tree.**
      Both are GPL-3.0-only and Charts *is installed in our Qt prefix*, so this is a real hazard
      rather than a theoretical one.
- [ ] Qt DLLs ship beside the executable, unsigned-by-us and replaceable; swapping in a
      user-rebuilt `Qt6Widgets.dll` of the same version still launches the app. **This is tested,
      not assumed.**
- [ ] LGPL-3.0 + GPL-3.0 texts and every third-party license and NOTICE file are installed.
- [ ] The About → Third-Party Notices dialog matches the generated `THIRD-PARTY.md` exactly.
- [ ] **Every LGPL-3.0 component's** source-offer URL resolves and serves the exact shipped version,
      and any patch we carry is published there. That is **Qt and Hunspell** as of Stage 0 — Hunspell
      because §8.1 elects its LGPL branch — and any component a later stage adds under that licence.
      Until this gate, each is carried as a `TODO-BEFORE-RELEASE` entry in `spdx-map.json` (§8.2).
- [ ] `THIRD-PARTY.md` for this release is committed and tagged.
- [ ] The EULA has no clause forbidding reverse-engineering for LGPL debugging purposes.
- [ ] No bundled font, icon, stamp template, or corpus file lacks a recorded license.
- [ ] The corpus and golden directories contain no customer or third-party confidential document.

---

## 9. Verification

**Build.**
```
cmake --preset x64-release
cmake --build --preset x64-release --target checks      # layer-lint, mutation-lint, i18n-lint, license-audit
cmake --build --preset x64-release
ctest --preset x64-release --output-on-failure
```
`checks` must pass before compilation; a layering violation fails in seconds.

**Toolchain (D1, A7).** `cmake --preset x64-release` fails at configure time on anything but
GCC 13.1.0 from `C:\Qt\Tools\mingw1310_64`. `g++ -v` output is recorded in the build log per release.

**Stack (D2, D8).** `objdump -p build/x64-release/bin/rawpage.exe | grep "DLL Name"` (CI's step *Verify linkage*) lists `Qt6*.dll`,
`libstdc++-6.dll`, `libgcc_s_seh-1.dll`, `libwinpthread-1.dll`, and **`msvcrt.dll` — never
`ucrtbase.dll`**, which is the cheapest possible check that the CRT still matches Qt's. No
unexpected DLL, and no `Qt6Charts.dll` (D4). Replace `Qt6Widgets.dll` with an independently built
one of the same version → the app still launches.

**Read path (D3, D10, A2).** Open each file in `corpus/` → every page renders with no crash, and the
`portable-asan` job reports no leak over the same corpus in `core/` and `pdf/cos/`.
`rawpage_bench_render.exe` (`tests/bench/bench_render.cpp`) reports p50/p95 per-tile milliseconds at 96/144/192 DPI;
p95 < 16 ms on the reference machine is the gate. Drag the window between a 100 %- and a
150 %-scaled monitor → text stays crisp, layout does not jump.

**Mutation and undo (D5).** `ctest -R reversibility` — every registered command, over the corpus,
`apply`+`revert` restores the structural hash. `ctest -R roundtrip` — open → command →
incremental save → reopen: the mutation is present, untouched objects are byte-identical, and
every file of `corpus/signed/` still validates.

**Recovery (§5.4, §5.5).** Run a command, kill the process with the debugger, relaunch → the
recovery prompt appears and replaying reproduces the change. Corrupt `journal.ndjson` mid-file →
replay stops cleanly at the last good command and reports it. Make the recovery directory read-only
→ editing still works and warns exactly once.

**Damaged input (§5.5).** Every file in `corpus/malformed/` opens with a repair report, never a
crash, and its first save is forced to `Save As`. The libFuzzer targets of `tests/fuzz/` (nine, `fuzz_cos_lexer` … `fuzz_text_shaper`) — built by the `portable-fuzz`
preset, since GCC cannot produce them — each run 10 minutes with no new crash before each release. A crash
it finds is reproduced on Windows through the ordinary `x64-debug` build before it is called fixed.

**What we write, judged by tools that are not ours (D3-2, `Stage6-Annotations-Plan.md` D6-6).** A
signature in a file we saved is judged by the **OpenSSL** command line, never by our own reader
(Stage 3). From Stage 6, **every file the suite writes is also passed to `qpdf --check`**
(Apache-2.0) in CI's Ubuntu `portable-asan` job, which must report *"No syntax or stream encoding errors
found"* for each — decided 2026-10-04 by the user's answer to `Stage6-Annotations-Plan.md` Q8.
Both are verification tools only: installed on the CI runner, never linked, never shipped, and not
needed on a developer machine. **From Stage 8 T12 the pictures the product exports are read back by Pillow**
(HPND) **with numpy** (BSD-3-Clause) -- `tests/gates/check-image-export.py`, run by `render.export.readback` on the Windows
job, pinned there by `pip` (`Stage8-SaveExport-Plan.md` D8-34's *for image files Python reading them back*). Verification
tools likewise: never linked, never shipped; a developer machine running the suite needs them, and a missing one fails
the case rather than skipping it.

**Layering (§4.2).** `tools/layer-lint --explain` prints the include graph; assert no edge points
outward. Deliberately add `#include "pdf/cos/CosObject.h"` to a `core/` file → CI fails.

**i18n (D6).** Launch with `--lang zh-TW` → the UI is translated; `tools/i18n-lint` reports zero
untranslated user-facing literals and zero missing catalog keys.

**Platform boundary.** Build `rawpage_core`, `rawpage_cos` and `rawpage_ops` alone (what the `portable-asan` preset builds), link the test binary without
`rawpage_platform` and without `rawpage_ui`, and run the full headless suite → it must pass. If it
cannot, the boundary has already leaked.

---

## 10. Open risks carried forward

| # | Risk | Carried to |
|---|---|---|
| R1 | Write mode's reflow engine (`core/reflow/`) is the largest single unknown in the product: reconstructing a semantic paragraph/table model from fixed positioned glyphs is genuinely hard, and A1 does not tell us how the reference product does it. | A dedicated late stage, with a spike before it is committed to. **Evidence, 2026-09-30 (Stage 5 T4, D5-7) — the LAYOUT BASELINE Stage 13 inherits:** `core/text/LayoutAnalyzer`, geometry only, over the 17 labelled pages of `corpus/labels/`, graded on `Stage5-TextSearch-Testing-Guide.md` §3.2's targets fixed before it ran: line F1 **1.000** (620 of 620), block F1 **1.000** (104 of 104), columns **17 of 17 pages**, reading order **1.000** (87 of 87 pairs), tables precision and recall **1.00** (2 of 2, none invented from the list that looks like one), grids **2 of 2**. **Read it with its two bounds, both of which matter more than the figures.** (1) **On our own generated corpus** (D5-7, D5-23): regular layouts, base-14 Helvetica and rectangle glyphs, and no real document met — so this says nothing about real reading order. (2) **It is not an out-of-sample figure**: the analyzer's thresholds were chosen while reading the generator that made these pages, so a perfect score here is the analyzer agreeing with the corpus it was built beside. Stage 13's spike is where a real document first meets it. **And at Stage 5 T12 (2026-10-02) the baseline met a page it had no label for:** the comparison corpus's unbalanced two-column report was read in two pieces -- the long column's top, the short column, the long column's tail -- because horizontal-first XY-cut cut at every paragraph break below the short column's end (`Stage5-TextSearch-Testing-Guide.md` **I-07**, S2, fixed: a band under one column continues it). A-38 re-run after the fix: **every figure unchanged**, which is the lesson for Stage 13 -- the labelled pages could not show this defect, and a second consumer of the same text found it. **Stage 8c (2026-12-24 … 2026-12-25) built half of what Write mode will need to SET text, and none of what it needs to READ it**: `core/text/TextShaper` -- ICU's bidi, scripts and Thai-family breaks, HarfBuzz's shaping, a face per cluster from this machine's (`ScriptFaces`) -- and `pdf/ops/EmbeddedFontWriter`'s subsets, graded on UAX #9's 91,670 cases and HarfBuzz's own shapings (`Stage8c-Scripts-Testing-Guide.md` A-09, A-11). **Not built, and Stage 13's:** justification, vertical writing, hyphenation, editing text inside the page, and recovering paragraphs from positioned glyphs, which is this risk. R1 stays open. |
| R2 | Full-text catalog indexing needs an inverted index, and the obvious library (Xapian) is GPL. A first-party index is more work than expected. | Its own stage; interface `IIndexer` declared early so the choice stays open. |
| R3 | Export fidelity to Office formats is a product-defining quality bar and we have no engine for it. Options: first-party writers, `IOfficeBridge` round-tripping through the installed suite, or a commercial component for this subsystem only. | Decided at the export stage, on measured fidelity — not now. **Stage 8 measures the first two, per format, by a rule fixed beforehand** (`Stage8-SaveExport-Plan.md` Q7, 2026-12-03; `Stage8-SaveExport-Testing-Guide.md` §3.2); the third stays the fallback where neither is good enough. **CLOSED FOR WORD AND RTF, 2026-12-23 (Stage 8 T15, guide A-89): first-party writers**, meeting all seven of §3.2's bars over the thirteen labelled files (each row's mean -- the user's reading of the rule; text 0.9988, every other row 1.0000) where Word's own conversion meets none (text 0.8273 as `.docx`, headings and lists 0.4454, and `text-900.pdf` past the 60 s deadline); both engines' figures and the rule are `Implementation-Plan.md` §8, O1. **The figures are in-sample** (guide A-83): the flow's rules were written reading these files. **CLOSED FOR EXCEL AND POWERPOINT, 2026-12-23 (Stage 8 T16, guide A-93): first-party writers, the only engine** -- Office opens no PDF -- meeting every bar of §3.2's Excel row (cells and grids 1.0000 over the files with tables) and PowerPoint row (slide size and boxes 1.0000; every one of 828 labelled lines drawn by the real PowerPoint within 1.22 pt of the page's baseline and 0.83 pt of its edge, against 3; text 0.9989); both open in the real programs with no repair. **R3 is closed for every Office format Stage 8 exports**, in-sample as above; the import direction is Stage 12's. |
| R4 | Dynamic XFA is effectively a second document format. `Features.md` promises normalization of *static* XFA and honest reporting for dynamic; whether we ever do more is undecided. | Deferred; the honest-reporting path is the committed behaviour. |
| ~~R5~~ | ~~A2 (render throughput) is unmeasured and gates D10.~~ | ✅ **Retired 2026-09-01, Stage 2 T3; CLOSED OUT 2026-09-06 at T18.** The probe measured p95 **0.532 ms** per tile against a 16.667 ms budget — see A2 in §3.3 — so D10's tiling policy stands. It is retired rather than deleted because the measurement replaced it with a **different** constraint that is now tracked where it belongs: PDFium is not callable from two threads at once, so the worker pool became a scheduling decision at **T11** (I-05: one render thread with a queue). **T18 supplied the product's own figure — p95 14.18 ms of queued latency against 16.667 ms, 1.18× headroom — and it is the one that is a claim about the product.** (An upper bound, corrected 2026-09-14 by Stage 2 I-41 to 13.03–13.20 ms, about 1.27×; see A2 in §3.3.) The margin is real rather than comfortable, which is worth knowing before Stage 6 starts drawing annotations on top of these tiles. |
| ~~R6~~ | ~~Qt Widgets' ability to host a real ribbon (A3) is unproven.~~ | ✅ **Retired 2026-08-23, Stage 1 T2**, when **A3** settled **`go, with named custom work`** (§3.3, per criterion): Qt Widgets host a real ribbon, and the first-party ribbon widget fallback is not in play. Struck through rather than deleted, as R5 was when A2 settled. *(Recorded 2026-09-14: the verdict was recorded in §3.3 the day it was reached and this row was not updated with it.)* |
| R7 | **The GCC toolchain (D1) has no ASan/UBSan on Windows and no libFuzzer at all**, and it emits DWARF rather than PDB. Two documented quality gates and the crash-symbolization story all depend on tooling MSVC gave for free. | Mitigated, not eliminated: §6.3's `portable-asan`/`portable-fuzz` jobs recover both gates for `core/`, `pdf/cos/` and — since Stage 3 T3 — `pdf/ops/` — which is most of the memory-unsafe surface — leaving `platform/win/` and `ui/` covered only by Application Verifier and Dr. Memory. DWARF symbolization is Stage 1 work on `app/CrashHandler`. **O10** records which sanitizer route we settle on. |
| R8 | **Parts of the Windows integration surface are MSVC-shaped.** The virtual printer driver (WDK), Office add-ins, and the shell extensions lean on ATL/WRL, `#import` type libraries, and WDK build rules that MinGW does not provide; arm64 support in MinGW-w64 GCC is immature where LLVM-MinGW is not. | None of it is in the editing path, and `platform/platform.h` already isolates all of it behind 16 interfaces. If a component genuinely cannot be built with GCC, it becomes a **separately built satellite DLL or EXE** talking to us across the C/COM boundary the platform layer already imposes — the architecture pays for that isolation precisely here. arm64 (O6) most likely means LLVM-MinGW rather than GCC. Settle each at its own stage (15, 16), not now. |
