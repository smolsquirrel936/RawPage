# Stage 8 — Save, Export, and Optimize · Testing Guide

> **Authoritative verification document for Stage 8.** Written from
> [`Stage8-SaveExport-Plan.md`](./Stage8-SaveExport-Plan.md) and
> [`Implementation-Plan.md` § Stage 8](./Implementation-Plan.md#stage-8--save-export-and-optimize),
> **before any Stage 8 code exists** — which is the point: verification written afterwards only ever
> confirms whatever got built, including the parts built wrong.
>
> **Status:** ⚪ **Written 2026-12-03 from the plan's draft, before any Stage 8 code. The plan's §0 was ANSWERED the same
> day, all eight approved as proposed, and every case written against a proposal re-read against its answer: all stand as
> written**, and none was moved or struck. Two were sharpened by the re-reading: A-55 says where the face's bytes come
> from, and §3.2's rule 4 names the fallback Q7 keeps. **T1 (the corpus) done 2026-12-03: A-13 … A-16 carry their
> results, A-16's read from CI's log 2026-12-04 (run 47156593310). Nineteen issues: I-01 (S2), I-02 (S3) and I-03 (S2), closed the day they were found, with A-111 … A-114;
> I-05, and I-09 and I-10 found inside its fix (all S2, all older than the stage), closed 2026-12-04, with A-115 and A-116; I-04 (S2, older than the stage), closed 2026-12-04, with A-117 and A-118;
> I-06, I-07 and I-08 (S3, the suite's) closed 2026-12-04. **T2 (how a page leaves; A2 at Stage 8) done 2026-12-04: A-17 … A-19 carry their results,
> and A-17's bar was corrected with its measurement.** **T3 (reading content streams) done 2026-12-04: A-20 … A-23 carry their results, A-23's Linux half read from CI's log 2026-12-05 (run 47370208388); it raised nothing.** T2 raised **I-11 and I-12** (S3, older than the stage), **closed 2026-12-04 with A-120 and A-121**, **I-14 (S3, one stall on the bench), open**, and I-13 (S3, older), fixed in it with A-119. **I-11's fix raised I-15 (S3, older, in Qt), closed 2026-12-05 with A-122 and A-123. Trying 512-pixel tiles raised I-16 (S3, older), closed the same day with A-124 and A-125 (A-119 amended); the tiles were adopted the same day, the user's decision, and A-120 re-read at 512.** **T4 (the writer's options, and linearization) done 2026-12-05: A-24 … A-31 carry their results, A-27's and A-31's Linux halves read from CI's logs 2026-12-06 (runs 47654685808 and 47524922950); it raised I-17 (S1, older than the stage: a repaired file's document information dropped by every save), fixed in it on the user's instruction, with its regression case.** **`fuzz_rewrite`'s first soak raised I-18 (S3, the suite's: the corpus's densest file near libFuzzer's timeout, and a mutation of it past it), closed 2026-12-06 with A-126; the soak over the fix, run 47654686651, clean on all eight targets.** **Its soak of 2026-12-08, run 48079555005, raised I-19 (S3, introduced at T4: a sound plain copy refused as linearized because its first object mentioned the word), fixed 2026-12-09 with A-127, closed 2026-12-10 by the soak over the fix, run 48405734480.** **T5 (metadata, the modification date, Revert) done 2026-12-08: A-32 … A-39 carry their results; the date amended seven earlier cases, each listed at A-36, and A-25's comparison; 14 planted faults all caught; it raised nothing. M-01 not walked.** **T6 (flattening comments and fields) done 2026-12-09: A-40 … A-43 carry their results and A-44 its local half (`qpdf`'s at the push); A-40 with five differences NAMED as the engine's own, each with its figure (§3.5's rule, D8-11 amended); 14 planted faults all caught; it raised nothing. M-05 signed off by the user 2026-12-14.** **T7 (where the bytes are, and images) done 2026-12-09: A-45 … A-51 carry their results, A-51 but the dialog's words, which are T9's; Stage 2's I-06 CLOSED with A-50, by the engine's decoder; 22 planted faults all caught, three only after their cases were strengthened or added; the 4:4:4 JPEG and an Indexed image kept Indexed were found by A-48 and A-47 and are D8-14 as built. It raised I-20 (S3, from T4: a copy packed with its numbers kept gave its object stream a dangling reference's number), closed the same day with A-128.** **T8 (fonts) done 2026-12-09: A-52 … A-56 carry their results, A-55's face a stand-in's (the backend lends none before T11); 18 planted faults all caught, one only after a case was added (a CID-keyed CFF whose CIDs are not its glyphs: the corpus has none). It raised I-21 (S2, older than the stage, from Stage 2 T7: `license-audit` judged every port of a non-default feature as not built, so `codecs`' and `subsetting`'s licences could only warn), fixed in it with A-129. Its push, run 48301787466, raised I-22 (S3, the suite's, from T7: A-126's 1 s budget was this machine's, and CI's runner, 2.2 times slower, read `text-900.pdf` at 1,060 ms), closed the same day with the budget re-derived for CI's runner.** **T9 (the optimizer, as a person meets it) done 2026-12-10: A-57 … A-60 carry their results -- the estimate the file to the byte; A-60 run by hand -- and A-24's, A-27's, A-28's and A-51's surface halves; 17 planted faults all caught, two only after the product case was strengthened. A-60's first run raised I-23 (S2, from T4's pipeline: a copy of a 200 MB scan held the document three times over, 1,348 MB of live heap against 1,024), closed the same day with A-130. M-02 and M-03 not walked.** **T9's push, run 48365525419, was green on every job. The nightly soak of 2026-12-09, run 48349776033 on `e7e9bf1`, raised I-24 (S2, older than the stage, from Stage 2 T7: libjpeg's `longjmp` skipped the JPEG decoder's row buffer on every damaged image, and the rows kept were read from a local the jump left indeterminate), closed 2026-12-10 with A-131; its `fuzz_rewrite` stopped at 35 s, so it was not the soak I-19 closes on. The fix's push, run 48393390778 on `799e9a0`, was green on every job, A-131's Linux half with it; the soak over it, run 48405734480, ran all eight targets their 600 s clean and closed I-19.** **T10 (checking conformance) done 2026-12-10: A-61 … A-64 carry their results, A-63's veraPDF half read from its push, run 48481642289, green on every job -- all 600 verdicts agree; A-13 and A-14 run again; 18 planted faults, 17 caught at once and P4 after a case was added; it raised nothing.** **T11 (making a conforming copy) done 2026-12-10: A-66 … A-69 carry their results and A-65 its local half; **its push, run 48556631597, FAILED A-65 -- 31 claimed copies veraPDF says are not what they claim -- and raised I-26 (S1, from T10's table and T11's repair), fixed 2026-12-11 with A-132: veraPDF 1.30.4 on this machine passes all 482 claimed copies, **CLOSED 2026-12-11** by CI run 48633218652 on `cfc420d`, the fix's push, green on every job, its veraPDF step 482 of 482 too**; A-67's bar met for its mean and not for its pixels past 32, every one on an edge (D8-12 as built, the user's at 8a); A-13, A-14 and A-61 run again; 24 planted faults, 21 caught at once, P7 after a case was added, P23's check removed as one nothing reaches, P17 planted again and caught. It raised I-25 (S2, from T10: four things veraPDF requires the checker had not read -- a schema no extension describes, JPEG 2000 in part 1, Hide, SetState and NoOp in part 1, X-4's embedded profile), fixed in it.** **T12 (pictures out) done 2026-12-11: A-70 … A-75 carry their results and A-133 is new; §3.7's bar corrected with its measurement -- pixel for pixel for the encoder, A-17's bars for the product's banded files; 26 planted faults all caught, five only after the suite's whole-picture comparisons were made counts (a CHECK on two vectors of a million samples crashed Catch2's reporter) or a plant was made to compile, and P23 after the engine's spot colour was found grey; it raised I-27 (S2, older than the stage, from Stage 5 T5 and T10: the text copy and the snapshot ignored the permission to copy), fixed in it. M-08 signed off by the user 2026-12-14.** Cases that rest on an answer name it
> (**Q*n*** ✅). **P-3, a printer that prints on paper, is open**, and **P-5, a PDF/X validator that is not ours, has no
> owner** (the plan's §7).
> **T13 (printing) done 2026-12-12: A-76 … A-82 carry their results, and the 8a sweeps their T13 halves -- A-103's print half inside every bound of
> `go`; A-104 … A-106, A-108 and A-109 green; A-107 seven of eight, A-110 partly run (no kill during a copy, an export or a print).
> 21 planted faults, 19 caught, P16 and P17 green by design (each permission check alone), P7 only after A-82 was made to judge a turn
> by Stage 7's rule and not the plan's. Its first run found Qt's PDF engine storing bands as JPEG (now lossless) and `isPrinting` ending
> before the outcome was told, both fixed in it; it raised I-28 (S3, the suite's, older than T13: A-121's case floods nothing now and
> then), accepted and closed 2026-12-14. M-07 not walked -- P-3, a printer on paper, is still open.** **The push of T12 and T13 (run 48902344815) raised
> I-29 and I-30, two of T12's cases red on CI and nothing in the product, both fixed and closed 2026-12-12 (run 48914919033);
> the soak of 2026-12-11 raised I-31, `fuzz_assembly` hung past its budget with no log kept, open.**
> **M-01 (metadata and Revert) walked and signed off by the user 2026-12-12**, raising nothing of its own; at it the user raised
> **I-32** (S3, older than the stage: the ribbon draws nothing between its groups), open, to be fixed later with other issues.
> M-02's walk began 2026-12-12; at its step 1 the user raised **I-33** (S3: the *Optimize PDF* dialog opens far smaller than
> its content), and during it **I-34** (S3, older than the stage: the wheel changes a dropdown or a number box it passes over);
> reading back its copies found **I-35 (S2**: a copy keeps the original's `/Producer`, which D8-9 says a copy sets, and an
> unsaved edit's copy keeps the old date -- the date's rule decided by the user the same day). **All four fixed the same day
> at the user's word (A-134 … A-138; 27 planted faults, 25 red at once, P6 red once A-135 gained a check, S5 green and the flag it planted out removed): I-35 closed, I-32 … I-34 fixed, and
> closed 2026-12-13 when the user judged the look, the size and the wheel on the real desktop.** **M-02 signed off by the user 2026-12-12**, its
> *Fast Web View: No* on the smallest copy Acrobat's size and not the writer (M-02's record). **M-03 signed off by the user
> 2026-12-13**, on the generated scan and a presentation of the user's (no real scan; P-7 is optional), its step 2 reworded
> to the modal dialog; after it the user raised **I-37** (S3: a copy refused or failed was told on the status bar alone),
> **fixed the same day** -- a red banner in one slot for the last action (A-139, eleven planted faults red) -- and closed
> 2026-12-14, when the user judged it fixed on the real desktop. **M-05 signed off by the user 2026-12-14** (flattened
> comments and fields in Acrobat and Firefox; `flatten-annots.pdf` added for its replies; `documents/flattenTargets` found
> declared nowhere, not raised). **M-08 signed off by the user 2026-12-14** (reading `pages-900.pdf` while all of
> `text-900.pdf` exported to PNG at 600 dpi, cancelled at 133 of 900 pictures, 133 in the folder). M-04 (a PDF/A copy, walkable
> since T11) and M-07 (P-3), 8a's other walks, not walked. **CI over both (run 48979316337) raised I-36** (S3: A-71's snapshot band exported nothing
> once on CI's runner, 0 of 20 here, its cause not recorded by the case), open. **8a's questions answered by the user 2026-12-14:**
> A-110's missing half BUILT -- Stage 8's two commands in the kill rotation and kills while a copy, an export or a print
> runs, through the product's composition, both green, four planted faults red (one only after a hold on the copy's write
> was added); **I-28 accepted** and closed; the print command's 274 … 405 ms on the UI thread left as it is;
> `documents/flattenTargets` BUILT (A-140, four planted faults red).
> **140 automated** (A-01 … A-140) and **11 manual** (M-01 … M-11).
>
> **Two halves, per [`CLAUDE.md`](../CLAUDE.md): [§5 Automated](#5-automated-verification--i-run-this)**
> — I run it and report the actual output — and **[§6 Manual](#6-manual-verification--you-run-this)** —
> you walk it on real hardware, and **I never mark a manual case passed on your behalf.**
>
> **What the manual half is for at this stage.** Whether a copy lost something is arithmetic: every page is compared
> with its source. Whether a file is valid PDF/A is veraPDF's to say, and whether a package is well formed is
> Python's. What no assertion here answers is **whether a Word file is one you would edit**, **whether the printed
> sheet is right in your hand**, **whether a smaller scan still reads well**, and **what Acrobat and Firefox make of
> all of it**. **Anything in §6 that could have been automated is a defect in this guide — say so and I will move it.**
>
> **Label scoping.** `A-nn`, `M-nn` and `I-nn` here are **this guide's**; Stages 0 to 7 have their own,
> and this guide cites theirs with the stage named — *"Stage 2's I-06"*. `A2` (no hyphen) and `R3` are
> **risks** in `Tech-Stack-Plan.md` §3.3 and §10; `O1` is an open decision in `Implementation-Plan.md` §8.
> `T1`…`T20` are **Stage 8** tasks, `D8-n` Stage 8 decisions and `Q1`…`Q8` the plan's questions, answered 2026-12-03, all in
> `Stage8-SaveExport-Plan.md` (§6, §3 and §0).

---

## 1. Scope

### In scope — must pass for sign-off

- **A copy loses nothing it did not say it would lose** — packed, renumbered, linearized, optimized or converted
  (plan D8-3, D8-4, D8-14 … D8-16).
- **The open document is untouched by every output**: its file, its undo history and its unsaved state (D8-2, Q1 ✅).
- **Metadata is edited in both places it lives**, and what we do not understand survives (D8-8); **a save writes its
  date** (D8-9, Q8 ✅); **Revert** works (D8-10).
- **Flattening changes nothing visually**, and undoes exactly (D8-11).
- **The space audit's numbers match reality** (D8-13).
- **PDF/A output validates externally**, and no file claims what it is not (D8-18, D8-19, Q4 ✅).
- **Pages export as pictures, and embedded images as they are** (D8-22, D8-23).
- **The product prints**, with comments and with imposition (D8-24, Q5 ✅), and honours an encrypted file's print and
  copy permissions (D8-25).
- **Every Office, HTML, RTF and text export opens in its own program**, and **R3 has a recorded decision with its
  figures** (D8-26 … D8-28, Q7 ✅).
- **Comment summaries in all four layouts**, and the comparison's two documents (D8-29, D8-30).
- **The A2-at-Stage-8 verdict is recorded** (D8-21).
- **No regression** in any Stage 0 to 7 case, on **both** presets.

### Out of scope — do NOT file these as bugs

Planned absences, itemized in [`Stage8-SaveExport-Plan.md` §11](./Stage8-SaveExport-Plan.md#11-explicitly-out-of-scope).

| Not a bug this stage | Arrives at |
|---|---|
| **The tab stays on its own file after *Save As Optimized* or *Save As PDF/A*** (Q1 ✅) | by design (D8-2) |
| **Layers cannot be flattened, nor hidden layer content discarded** (Q2 ✅) | Stage 10 |
| **A field with no appearance cannot be flattened**; form data does not export | Stage 9 |
| **An encrypted document cannot be optimized, converted or flattened** — it prints and exports as it permits | Stage 10 |
| **A signature does not survive into a copy** — the copy says so and carries none (D8-35) | not planned |
| **A PDF/X copy of an RGB document is refused, with the list** (Q4 ✅) | not planned |
| **No CMYK pictures** (Q4 ✅) | not planned |
| **A PDF/A-1b copy of a page with transparency is a picture with hidden text** (D8-12) | by design |
| **Printing sends pixels; a page cannot be copied as a vector picture** (Q5 ✅) | `DW-2` |
| **Many files cannot be optimized at once** | Stage 14 |
| **Excel and PowerPoint exports never use the installed Office** (Q7 ✅) | they cannot open a PDF |
| **A Cyrillic letter in a summary is drawn as `‹U+0416›`** (D8-29) | `DW-3` |
| **No EPUB, no XML** | the roadmap's deferral |

### What this evidence cannot tell us

- **Every automated claim is about our own generated corpus.** Its scans are drawn, its fonts have 200 invented
  glyphs, its reports are ours. Real documents are met only in the walks, on what you bring (the plan's P-7).
- **A fidelity score is a score against our labels**, over seventeen pages and three
  documents. It ranks two engines; it does not say a
  person would be pleased. M-06 says that.
- **PDF/X is judged by our checker alone** (P-5). Wherever a PDF/X result is quoted, that is said with it.
- **One Word, one Excel, one PowerPoint** — 16.0.20625 — on one machine, and none in CI.
- **`ui/` and `platform/win/` are outside every sanitizer this project has** (O10): the dialogs, the printer and the
  Office bridge.
- **PDFium is not a sanitized dependency**, and HarfBuzz's own code is sanitized only on Linux.
- **The print path's automated half writes a PDF.** What a driver does to it, and the edge of the paper, are M-07's.

### Case anatomy

Every case is **ID · Goal · Steps · Expect · If it fails**, with a `☐` changed to ✅ or ❌. A case
either passes or yields a **specific** failure — "looks fine" is not a result.

### The rules this guide is written under

**Rule 1 — assert the EFFECT, not the intent** (Stage 2's I-28, convention 19). A pass that ran is not a smaller
file; a claim in XMP is not a conforming file; a `.docx` on disk is not one Word opens.

**Rule 2 — a repaired case is re-walked from step 1** (Stage 1's I-45).

**Rule 3 — a green tick is not a clean run** (Stage 2's I-38). Linux-only halves — `portable-asan`,
`portable-fuzz`, `qpdf`, veraPDF — are read from the CI job's **log**.

**Rule 4 — a widget case drives layout itself, and asserts a non-zero visible count first** (convention 12).

**Rule 5 — a new mechanism gets a control written from what must NOT happen** (convention 22). A default save must
not change; a font that a form names must not be subset; an image that would grow must not be rewritten; a violation
left must leave no claim; a cancel must leave no file; an export must not mark the document changed.

**Rule 6 — the oracle for GEOMETRY is the rendered ink** (Stage 4's I-10): a flattened appearance, a printed page's
place on its sheet, a summary's connector.

**Rule 7 — the oracle for a PAGE'S IDENTITY is what the page shows** (Stage 7's rule 7): printed sheets and copies
are graded on the assembly fixtures' identity text.

**Rule 8 — the oracle for an OUTPUT is never the code that wrote it** (plan D8-34): `qpdf`, veraPDF, PDFium's raster,
Python's `zipfile`, `xml.etree` and image reading, Word, Acrobat, Firefox. **A case that reads our output with our
reader says it proves agreement and nothing else.**

**Rule 9 — EVERY page, not page one.** A copy is compared on every page of the document. The glyph an optimizer
loses is on page 9, in a pattern.

**Rule 10 — both presets, and the UI binary whole** (Stage 4's I-09 and I-28).

### Severity

| Sev | Meaning |
|---|---|
| **S1** | **A copy has lost or changed something its report does not name** — a glyph, a mask, a page, a comment, a field value. **A file claims a conformance it does not have.** **The open document, its file or its undo history changed because something was exported, printed or optimized.** **A file was overwritten without being asked.** Metadata we did not understand was lost. A print or copy permission was ignored. A crash on a corpus file |
| **S2** | A documented behaviour is wrong in a way a later stage builds on — an Office file needing repair, a flattened comment a pixel off, a violation reported on the wrong page, an audit that does not add up, a page printed in the wrong place, the viewport outside its budget while exporting |
| **S3** | A message is unclear, a report misstates a count, an estimate is stale and does not say so |
| **S4** | Polish nobody outside the team would notice |

**The S1 that is new at this stage is *the file that is quietly less*.** Every earlier stage's faults showed on the
screen of the document being edited. This one's are in a second file, opened later, by somebody else.

---

## 2. Build, launch, environment

`cmake`, `ninja` and `g++` are **not on this machine's `PATH`**. Every command assumes
`scripts\env.ps1` has been dot-sourced first.

```powershell
. .\scripts\env.ps1
cmake --preset x64-release
cmake --build --preset x64-release --target checks      # four gates; mutation-lint names 45 commands at T20
cmake --build --preset x64-release
ctest --preset x64-release --output-on-failure
ctest --preset x64-release -R "contentstream|linearize|rewriter|xmp|flatten|optimize|fontsubset|conformance"
ctest --preset x64-release -R "export|print|flowdocument|office|summary|comparison_report"
.\build\x64-release\bin\rawpage_bench_pipeline.exe --stage8 > bench-stage8.txt   # T2's A2 figure — to a FILE
python corpus/make-scan.py --megabytes 200 tests\manual\M-03\scan-200.pdf        # never committed
.\scripts\run.ps1 tests\manual\M-03\scan-200.pdf       # a walk's launch: waits, so the log stays readable
```

The `-R` names are the plan's §5.4 suites; **a case's own test names are written into its result when it is run**,
because a name guessed here would select nothing and read as a pass (`CLAUDE.md` → *Traps → Planted controls*).

**Notes carried from `CLAUDE.md`** because they still cost time: launch a walk with `scripts\run.ps1`,
never `Start-Process -NoNewWindow`; PowerShell's pipeline captures none of `rawpage.exe`'s output; a
running `rawpage.exe` blocks the release link; a failing run's output survives only until the next run,
in `build\<preset>\Testing\Temporary\LastTest.log`; a bench whose pipeline is cut short keeps running. **New here:**
a `WINWORD.EXE` left behind by a failed bridge case holds its file open — look for one before re-running.

**Where things are written**, so a walker can look:

| What | Where |
|---|---|
| An optimized, conforming, versioned or linearized copy | Where you put it; **never over the open document's own file** (D8-2) |
| Exported pictures and embedded images | The folder you choose — for a walk, `tests\manual\<case>\out\` |
| An Office, HTML, RTF or text file | Where you put it; HTML's folder beside it when you choose that form |
| A comment summary, a comparison report | **An untitled tab** — nothing on disk until you Save As |
| Optimizer profiles | Beside Stage 7's, one kind (plan D8-17) |
| The Office bridge's scratch copy | A folder of its own under `%TEMP%`, removed afterwards |
| Settings | `%APPDATA%\RawPage\settings.ini` |
| A manual walk's own files | `tests\manual\<case>`, and nowhere else (`CLAUDE.md`) — a **copy** of the corpus file, never the corpus file itself |

### Settings keys that affect these cases

**Defaults are owned by `core/settings/SettingsKeys.def`** — **re-read the `.def` rather than this
table** (Stage 2's I-26). The twelve rows are plan D8-33's.

| Key | Affects |
|---|---|
| `documents/optimizeProfile`, `documents/targetPdfVersion`, `documents/linearizeOnSave` | A-26, A-27, A-57 … A-59, M-02, M-03 |
| `documents/conformanceTarget` | A-64, A-65, M-04 |
| `documents/flattenTargets` | A-41, M-05, A-140 -- declared 2026-12-14 after M-05 found it declared nowhere |
| `convertFrom/exportFormat`, `convertFrom/exportDpi`, `convertFrom/exportColourSpace` | A-70, M-08 |
| `convertFrom/textLayoutPreserving` | A-84 |
| `convertFrom/officeEngine` | A-88, A-89, M-06 |
| `commenting/summaryLayout`, `commenting/printComments` | A-78, A-94, A-98, M-07, M-09 |

### Test rig

| | |
|---|---|
| **Word, Excel, PowerPoint** | **P-1** ✅ **16.0.20625** (read 2026-12-03); activated and past first-run — confirm before T15. A-88 … A-93, M-06 |
| **Acrobat and Firefox** | **P-2** ✅ **26.3.22110** and **161.0** (read 2026-12-03). No Preflight. M-01 … M-05, M-09, M-10 |
| **A printer on paper** | **P-3** ❌ **OPEN** (`Get-Printer`, 2026-12-03: none). M-07 |
| **veraPDF, `qpdf`** | **P-4** ⚪ — CI's `portable-asan` job, not this machine. A-27, A-63, A-65 |
| **A PDF/X validator** | **P-5** ❌ none |
| **Corpus** | **130 PDFs before T1** (2026-12-03); T1 adds plan §5.2's fixtures, T10 the `bad-<rule>` set |

---

## 3. Verdicts this guide must produce

A stage that is green but has no verdict is not signed off. **Every scale below is fixed here, before
the measurement**, so nothing is graded against whatever it happened to achieve.

### 3.1 A2 at Stage 8

| Verdict | Assembled from | Recorded in |
|---|---|---|
| Does the frame budget hold while another document exports or prints (D8-20)? | **Bench (T2):** A-19. **Product (T13, T20):** A-103. **Judgement:** M-08 | [`Tech-Stack-Plan.md` §3.3](./Tech-Stack-Plan.md#33-assumptions-that-are-not-yet-verified), labelled **Stage 8's workload** |

The graded quantity is **the viewport's queued latency** — the same as Stage 2 T18's product figure and Stages 4 to 7.
The workload: a viewport scrolling at Stage 4's D4-16 rate on `pages-900.pdf`, then on `text-900.pdf`, while **another**
document (`image-dct-rgb.pdf` and `transparency-groups.pdf`, repeated) exports at **300 dpi**, then at **600 dpi**, 30 s
each. One band's engine time and the export's pages per minute, with the viewer idle and scrolling, are reported and
**not** graded.

| Result | Means |
|---|---|
| **go** | On both files and at both resolutions the viewport's p95 stays **inside 16.667 ms** at the shipped cache cap and its maximum **≤ 100 ms**, **and** the export is never stopped for more than **5 s** while the viewer scrolls |
| **go, with named custom work** | A figure leaves its bound only under a named, reachable condition, and a change to the band size, the lane or the number in flight brings it back. **The work is named in the verdict and done in the stage** |
| **no-go** | No scheduling change recovers it. **D8-20 changes** — a new decision recorded before T12 |

**Read at T2, 2026-12-04 (A-19): `go` on the bench, the user's decision the same day, with the figures below before them. The last graded set, three runs at 17:33, is inside every bound of
`go` on both files and at both resolutions** -- p95 10.3 … 10.9 ms and 14.1 … 14.6, maximum 19.3, the export never stopped for more than 21 ms.
**The three sets before it were not, on every run.** The machine read at two speeds that day, the viewer alone in both. At the faster one every p95 was inside, and one column
of the first set's twelve had a stall of 691 ms (I-14). At the slower one `pages-900.pdf` was inside, and `text-900.pdf` was outside **with nothing
exporting beside it** (17.9 … 18.8 ms alone; 17.8 … 19.7 with the export). Neither of the other two rows describes that: the export adds
little — at most 0.7 ms to a column's p95 at the faster speed, the stalled one's 1.5 apart, and at most 1.8 at the slower — and no band size, lane or number in
flight brings back a figure that is outside without it. The figures are in `Tech-Stack-Plan.md` §3.3. **D8-20's band size and margin
changed inside T2** for what it costs to export a page, not for this verdict. **I-11's fix, the same day, makes every tile of the viewer a little dearer**: at the machine's slower speed, old code and new in turn, three runs each, the viewer alone went from 13.3 … 13.7 ms to 14.1 … 14.4 on `pages-900.pdf` and from 18.2 … 18.5 to 19.1 … 19.5 on `text-900.pdf`, and what the export adds stayed under 1.6. `pages-900.pdf` is inside with the export beside it (15.7 at most); `text-900.pdf` is outside at that speed, as it was before (§3.3 of the stack plan). **The faster speed has not been read since the fix.**
**One condition outside the graded workload is named:** a page whose one picture takes longer than a frame to decode. While a
300 dpi colour scan exports, the viewport's p95 is 31 … 50 ms and its maximum 62: inside the 100 ms, outside the frame, and no band size
removes it (D8-20).

### 3.2 Office fidelity — R3 and O1 (D8-27, Q7 ✅)

**The files, fixed**: Stage 5's seventeen labelled text pages, and `report.pdf`, `invoice.pdf` and `slides.pdf`.
**The scorer, fixed**: `tools/export-fidelity/`, which reads the output package with Python's standard library and the
label, and shares no code with either engine. **Every engine is run on every file before any figure is looked at.**

| Quantity | How | Bar |
|---|---|---|
| **Text** | Character F1 of the output's text against the label's, in the label's order | **≥ 0.99** |
| **Paragraphs** | F1 of paragraph boundaries | **≥ 0.90** |
| **Reading order** | Kendall's τ over labelled blocks | **≥ 0.98** |
| **Tables** | Labelled cells whose text, row, column and span are all right | **≥ 0.95** |
| **Runs** | Characters whose weight, slant and size (± 0.5 pt) are right | **≥ 0.95** |
| **Headings and lists** | F1 of heading level and list membership | **≥ 0.90** |
| **Pictures** | Labelled pictures present at their native pixels | **1.00** |
| **Excel** *(its own)* | Labelled tables found, each grid exact, numbers stored as numbers | cells **≥ 0.98**, grids **≥ 0.95** |
| **PowerPoint** *(its own)* | Slide size equal; each text box within **3 pt** of its labelled line; text as above | **≥ 0.95** of boxes |

**The rule for choosing, per format, fixed now:**

1. A file either engine cannot open, cannot finish inside 60 s, or that its own program opens **with a repair
   prompt**, scores **0 on every row** for that file.
2. **The first-party writer is the default when it meets every bar.**
3. Otherwise the engine that meets **more** bars is; on a tie, the one with the higher mean over the rows.
4. If neither meets the *Text* bar, **that format ships off by default and says why**, and R3 stays open for it with
   the figures — a commercial component, `Tech-Stack-Plan.md`'s documented fallback, is then yours to consider (Q7 ✅).
5. The figures of **both** engines are recorded whichever is chosen. **Overturning the rule's answer is yours**, and
   is recorded as yours.

### 3.3 A copy loses nothing (D8-3, D8-4)

For **every editable corpus file**, copied packed, renumbered and linearized, alone and together, with no pass that
discards:

| Quantity | Pass bar |
|---|---|
| Every page against the source | **0 differing pixels** at 72 and 144 dpi, comments and fields drawn |
| Every reference | Graded as Stage 7's guide §3.2 |
| Bookmarks, destinations, labels, layers, tags, attachments, fields, metadata | Equal in value, read first-party and by PDFium where PDFium reads them |
| Opening it | PDFium with **no repair**; `qpdf --check` clean; linearized, `qpdf --check-linearization` clean — from the **log** |
| The open document | Its file's bytes, undo depth, dirty state and journal **unchanged** |

### 3.4 Optimizing: the numbers, and the pictures (D8-13, D8-14)

| Quantity | Pass bar |
|---|---|
| **The audit** | The sum of its categories **equals the file's size, to the byte**, for every corpus file; `dead-weight.pdf`'s categories equal its label's |
| ***Lossless*** | Every page of every editable file **0 differing pixels**; the size **≤ Stage 7's Save As rewrite** of the same file, or over it by at most 1 KB, printed |
| ***Standard*** | Every page at 96 dpi: mean absolute difference **≤ 3** per channel of 255, and **≤ 1 %** of pixels off by more than 32. Text and vector pages — those that draw no image — **0** |
| ***Smallest*** | The same, with **≤ 6** and **≤ 3 %** |
| **Order** | On every fixture that holds images: *Smallest* ≤ *Standard* ≤ *Lossless* ≤ source |
| **The estimate** | Equal to the written file's size, **to the byte** (D8-17) |

### 3.5 Flattening changes nothing visually (D8-11)

Every page of every annotated and form fixture, flattened *as on screen* and *as printed*, against the same page
unflattened drawn the same way: **0 differing pixels** at 72 and 144 dpi. Where the engine's own blending of an
annotation over the page cannot be reproduced by placing its appearance, **the case names the fixture and the figure,
the plan's D8-11 is amended, and the bar is not moved quietly**.

### 3.6 Conformance (D8-18, D8-19)

| Quantity | Pass bar |
|---|---|
| Each `bad-<rule>.pdf` | Its rule reported, on the labelled object and page — **and no other rule** |
| Each `good-*.pdf` | **0** violations |
| **Agreement with veraPDF** on every PDF/A fixture, and on every editable corpus file checked as each of 1b, 2b, 3b | veraPDF *fails* and ours *passes*: **0 files**. Ours *fails* and veraPDF *passes*: each one listed, with its rule, and settled before T11 |
| **Every file the suite writes that CLAIMS PDF/A** | **veraPDF: passes. 0 exceptions** |
| A copy with one violation left | **Carries no identifier** |
| PDF/X | Our fixtures alone; **no external tool** (P-5) |

### 3.7 Pictures (D8-22, D8-23)

PNG, TIFF and BMP, read back by Python: **pixel for pixel** the product's own raster of that page whole, at that
resolution; JPEG at quality 90: mean absolute difference **≤ 3**. The recorded resolution equal to the one asked.
Black-and-white by threshold equal to the threshold of the grey. An embedded JPEG: **byte for byte** the stream in the
file.

**Corrected at T12 with its measurement (2026-12-11), as A-17's bar was at T2.** *Pixel for pixel* holds for the ENCODER:
the page drawn whole and fed to it whole comes back with 0 differing pixels in every PNG, BMP and TIFF, every colour,
smoothed or not. The PRODUCT draws a page in bands (D8-20), and a band's clipped edges round a level or two from the whole
page's (A-17), so its files are held to A-17's two bars instead -- **at most 1 pixel in 10,000 more than 8 levels away**
(RGB and grey) -- and black and white, where one level can turn a pixel over, to **at most 1 in 1,000 different**. Measured:
**9 pixels past 8 levels of 17,348,617** at 600 dpi, the worst of 96 files; JPEG's worst mean 0.47. Grey is
(77 R + 150 G + 29 B + 128) >> 8 (`core::greyOf`), and Python derives it from the raster with the same formula.

### 3.8 A 200 MB scan

`make-scan.py`'s file, *Standard*, on this machine, `x64-release`:

| Quantity | Bound |
|---|---|
| Wall time, *Estimate* to its figure | **≤ 5 min** |
| Live-heap peak (Stage 4's measure, convention 23) | **≤ 1 GiB** |
| Cancel to stopped | **≤ 1 s**, no file left behind |
| The UI thread | No gap between processed events **> 100 ms** |

### 3.9 On the sheet (D8-24)

For every row of `tst_printplan`'s tables, printed by the product into a PDF: each page's identity inside its planned
rectangle on its planned side and sheet, upright or turned as planned, and its ink within **one pixel at the print
resolution** of where the plan puts it. **Paper is M-07.**

**Measured at T13 (2026-12-12, A-77):** every placement of every plan within the bar, at 96 dpi. A fresh engine REDRAWING a
printed sheet maps some rows half a pixel off, so the sheets are drawn with image smoothing off and the ink compared to the
pixel; what a page CARRIES is A-78's, read from the band images themselves, where the bar is 0 differing pixels and is met.

---

## 4. Traceability — exit criterion → case

| Exit criterion (`Implementation-Plan.md` § Stage 8) or plan decision | Cases |
|---|---|
| *Save-As produces a smaller, semantically identical file* (built at Stage 7; kept, and the copies) | A-24 … A-26, §3.3, M-02 |
| *Every export format opens correctly in its native application* | A-70, A-84 … A-86, A-90 … A-93, M-06 |
| *PDF/A output validates externally* | A-61 … A-69, §3.6, M-04 |
| *Flattening changes nothing visually* | A-40 … A-44, §3.5, M-05 |
| *Comment summaries generate in all four layouts* | A-94 … A-98, M-09 |
| *The space audit's numbers match reality* | A-45, A-46, §3.4 |
| *R3 has a recorded decision with fidelity measurements* | A-83, A-87 … A-93, §3.2, M-06 |
| D8-3, D8-32, D8-34, D8-35 — the one pipeline, its fuzz target, the corpus and its judges, what is refused | A-13 … A-16, A-29 … A-31 |
| D8-2 — the tab never moves (Q1 ✅) | A-28, A-59, M-02 |
| D8-5 — linearization | A-27 |
| D8-6 — reading content (Q2 ✅) | A-20 … A-23 |
| D8-8 … D8-10 — metadata, the date (Q8 ✅), revert | A-32 … A-39, M-01 |
| D8-14 … D8-17 — optimizing; **Stage 2's I-06** | A-47 … A-60, §3.4, §3.8, M-03 |
| D8-20, D8-21 — bands; **A2 at Stage 8** | A-17 … A-19, A-103, §3.1, M-08 |
| D8-22, D8-23 — pictures | A-70 … A-75, §3.7 |
| D8-24 — printing (Q5 ✅); Stage 7's print-time imposition; Stage 6's printing with comments | A-76 … A-82, A-98, §3.9, M-07 |
| D8-25 — print and copy permissions | A-74, A-80, A-133 (I-27) |
| D8-30 — the comparison's two documents | A-99, A-100, M-10 |
| D8-31 — dragging out | A-101, A-102, M-11 |
| `Stage7-Assembly-Plan.md` D7-47(n) -- a comment on a layer (I-01) | A-111, A-112 |
| `Stage7-Assembly-Plan.md` D7-47(d) -- a merge beside every other edit (I-02, I-03), and undone after a save (I-04) | A-113, A-114, A-117, A-118 |
| `Stage7-Assembly-Plan.md` D7-29 -- an undo after a save, of either form (I-05, I-09, I-10) | A-115, A-116 |
| A cancelled tile asked for again (I-13) | A-119 |
| The viewer's tiles meet without a seam (I-11) | A-120, A-17 |
| A comparison and a snapshot are always answered (I-12) | A-121 |
| A thread ends without touching what is gone (I-15) | A-122, A-123 |
| An edit reaches the screen while strokes outrun the tile (I-16) | A-124, A-125, A-119 |
| `fuzz_rewrite`'s bound on its work (I-18) | A-126, A-31 |
| A copy is linearized by a reader's test, not by a word (I-19) | A-127, A-31 |
| A dangling reference in a packed copy that keeps its numbers (I-20) | A-128, A-31 |
| D8-15 — fonts (Q3 ✅) | A-52 … A-56, A-31 |
| The licence gate judges what the build installs (I-21) | A-129 |
| A copy holds the document once (I-23) | A-130, A-60 |
| A JPEG libjpeg stops on loses nothing (I-24) | A-131, A-31 |
| What veraPDF found the claimed copies were not (I-26) | A-132, A-65, A-61, A-63, A-66 |
| *Cross-cutting*: reversibility, round trip, recovery for both commands | A-35, A-43, A-108 … A-110 |
| No regression | A-01 … A-12, A-104 … A-107 |

---

## 5. Automated verification — I run this

Every case names its command and its pass condition. I report the **actual** output; a failing case is
reported as failing, with that output, and is never declared fixed without a re-run. **When a case is
ticked it carries the evidence it was ticked on** (Stage 1's I-32). Every *"byte-unchanged"* diff below is taken
against **`37f67bc`**, the tree at Stage 7's sign-off. Each heading names the task that first runs the case; a case
run again by a later task says so in its result.

### 5.1 Build, boundary, environment

**A-01 · Configure and build, both presets, from clean** ☐ *T13, T20*
**Steps** `cmake --preset x64-debug`, `--preset x64-release`; `cmake --build --preset <p> --clean-first` for each, the log kept.
**Expect** Exit 0 on all four; **0 `warning:` and 0 `error:` lines in either log**, `ui/` included. Object counts re-derived from the logs. **If it fails** S1.

**A-02 · The `ui/` warning grace list is still empty** ☐ *T13, T20*
**Steps** Read `RAWPAGE_UI_WARNING_GRACE` in `cmake/RawPageWarnings.cmake`.
**Expect** Empty. **If it fails** S3, and the entry's reason is recorded in the status block.

**A-03 · The headless suite is still headless** ☐ *T2, T13, T20*
**Goal** The print plan, the export plan, the flow document and every Office writer are `core/`, which links no display and no engine.
**Steps** `ctest -R "gates.headless_assert"`; configure both presets.
**Expect** Every case as before, the negative controls still caught; `rawpage_tests` configures with every Stage 8 `core/` file in it. **If it fails** S1.
**Result at T2** ✅ *2026-12-04:* the seven `gates.headless_assert` cases green in both x64 runs; `rawpage_tests` configures with `core/render/PageRasterJob` in it.

**A-04 · `portable-asan` runs every Stage 8 suite in `core/`, `pdf/cos/` and `pdf/ops/`** ☐ *each task's push; whole at T20*
**Steps** The `portable-asan` CI job; **read the log, not the tick** (rule 3).
**Expect** Every case of the plan's §5.4 `rawpage_tests` row present **by name**; **0 `runtime error:`, 0 `ERROR: AddressSanitizer`, 0 `LeakSanitizer` lines** — HarfBuzz, libpng and libtiff reached through our calls included. **What it does not cover:** PDFium, the printer, Word, and every `ui/` surface. **If it fails** S1 for a sanitizer finding; S2 if a suite is absent.

**A-05 · The product starts, and every new key resolves** ☐ *T13, T20*
**Steps** `$env:QT_QPA_PLATFORM="offscreen"`; `rawpage.exe --dump-ui-strings`, `--lang zh-TW --dump-ui-strings` and `--list-actions`, **through `cmd` redirection**.
**Expect** Exit 0; every key of `exports.`, `optimize.`, `conformance.`, `printing.`, `flatten.` and every minted `action.*` resolves in `en` and `zh-TW` and **none to itself**; the log says the platform is **7 of 18** after T13 and **8 of 18** after T15. **If it fails** S2.

**A-06 · Stage 8's `core/` uses only the Qt the portable presets have** ☐ *each task's push*
**Goal** Convention 24: CI builds `core/`, `pdf/cos/` and `pdf/ops/` against Ubuntu's Qt **6.4**.
**Steps** The `portable-asan` job's build log.
**Expect** Every Stage 8 file of those layers listed in its build, the job green. **If it fails** S2.

**A-07 · What ships beside the executable, and what does not** ☐ *T8, T13*
**Steps** `objdump -p` on `rawpage.exe` and each DLL it loads; `license-audit`'s module line.
**Expect** `Qt6PrintSupport.dll` and HarfBuzz's subsetter present with what they need and **no FreeType, ICU or libiconv** brought in by them; **no `Qt6Charts`**; six Qt modules. **If it fails** S1 for a licence breach; S2 otherwise.

### 5.2 The gates — and the numbers that must and must not move

**A-08 · `checks` clean, and `mutation-lint` names exactly two commands more** ☐ *every task; whole at T20* *(Q1 ✅)*
**Steps** `cmake --build --preset x64-release --target checks`; `mutation-lint.exe --root . --explain`.
**Expect** Exit 0; four gates; **the 43 commands of Stage 7's sign-off and `EditMetadataCommand` and `FlattenContentCommand` — 45** — each with its row and its `[serialize:]` and `[revert:]` cases. **No `OptimizeDocument`, no `ConvertPdfVersion`.** **If it fails** S1 for an unlisted command; S2 for a missing test.
**Result at T2 and T3** ✅ *2026-12-04:* exit 0, four gates, the 43 commands; neither adds one.
**Result at T4** ✅ *2026-12-05:* exit 0, four gates, the same 43 commands: a copy is not a command (D8-1, Q1).
**Result at T7** ✅ *2026-12-09:* exit 0, four gates, **45 commands** (T5 and T6 added the two); T7 adds none -- an optimized copy is not a command (D8-1).

**A-09 · `layer-lint`: no new waiver, no new edge** ☐ *every task; whole at T20*
**Steps** `layer-lint.exe --root . --explain`.
**Expect** Clean; **15 escapes**, the same fifteen. **The control:** a planted `QFile::open(WriteOnly)` in `core/export/ExportRunner.cpp` is refused. **If it fails** S1 for an unwaived write; S2 for a new waiver.
**Result at T2** ✅ *2026-12-04:* clean, 859 files, 9,710 includes, the same 15 escapes. The control waits for its file (T12). **At T3** ✅ *2026-12-04:* clean, the same 15.
**At T4** ✅ *2026-12-05:* clean, 895 files, 10,076 includes, the same 15 escapes: every file a copy writes is written by `pdf/ops/DocumentRewriter`, and the replace by `IDurableFiles`.
**At T7** ✅ *2026-12-09:* clean, 928 files, 10,525 includes, the same 15 escapes: what a copy writes is still written by `pdf/ops/DocumentRewriter`; the engine's half of JBIG2 is in `pdf/render/`, and `pdf/ops/` names no engine.

**A-10 · `i18n-lint`: five families, none spelled like an action** ☐ *every task; whole at T20*
**Steps** `i18n-lint.exe --root . --explain`; `checks`.
**Expect** Clean, **0 literal waivers**; the five families in `en` and `zh-TW`; `wrong-context` clean; no family named `export` (the plan's §2). **If it fails** S2.
**Result at T2** ✅ *2026-12-04:* clean, 0 literal waivers; three keys in both catalogs, `error.render.busy`, `.cancelled` and `.pageChanged`. None of the five families exists yet.
**At T4** ✅ *2026-12-05:* clean, 558 files, 0 literal waivers; sixteen keys in both catalogs -- twelve `error.*` (`error.rewrite.*`, the linearizer's and the version's, `error.render.noFileVersion`) and four of a new `rewrite` context, the report's lines. None of the five families exists yet.
**At T7** ✅ *2026-12-09:* clean, 579 files, 0 literal waivers; seven keys in both catalogs -- the report's six in a new `optimize` context, one of the five families, and `error.render.imageNotDecoded`.

**A-11 · `license-audit` over the closure with HarfBuzz in it** ☐ *T8; whole at T20* *(Q3 ✅)*
**Steps** `checks`' `license-audit` line; the port's own licence file read and quoted in the result.
**Expect** Clean with `harfbuzz` mapped to **what its port says**, the allowlist widened only with a written reason if it must be; `lcms` absent. **The control:** the map's row removed fails the gate. **If it fails** S1.

**A-12 · The fuzz count is eight, and both new targets run** ✅ *T3 (seven) 2026-12-04, T4 (eight) 2026-12-05; each job's log at its push*
**Steps** `cmake --build --preset gates`; `ctest --preset gates -R "fuzz_count|fuzz_workflows"`.
**Expect** Green at each count with the target in **both** workflows (Stage 7's I-09); a case where one fewer fails configure. **If it fails** S2.
**Result at T3** seven: `gates.fuzz_count.seven_of_seven_with_a_helper`, `six_of_seven_fails`, and `gates.fuzz_workflows.repository` reading seven targets in both workflows.
**Result at T4** eight, `ctest --preset gates` 163/163 on a fresh build of the gates tree (2026-12-05): `gates.fuzz_count.eight_of_eight_with_a_helper`, `seven_of_eight_fails`, and `gates.fuzz_workflows.repository` reading eight targets, `fuzz_rewrite` in `ci.yml` and in `fuzz-soak.yml`. Whether `fuzz_rewrite` runs is A-31's job log, at the push.

### 5.3 The corpus this stage is judged on (T1)

**A-13 · The corpus regenerates byte-identically, and nothing old moved** ✅ *T1, 2026-12-03; again at T10 and T11, 2026-12-10*
**Steps** `python corpus/make-corpus.py --verify`; `git diff --stat 37f67bc -- corpus/` excluding the new files.
**Expect** Every file byte-identical; **every file that existed at `37f67bc` byte-unchanged**; `make-scan.py`'s output ignored by git. **If it fails** S1.
**Result (T1)** `--verify`: *"corpus check ok: 251 files regenerate byte-identically"* — 157 PDFs, 84 JSON, 8 FDF/XFDF, 2 images; 54 of them new. `git diff 37f67bc -- corpus/` names five scripts and `PROVENANCE.md` and **no data file**. `make-scan.py` refuses to write under `corpus/`, and `tests/manual/.gitignore` ignores what it writes there; 12 MB asked for gave 4 pages and 13.0 MB, read back by pypdf and looked at. 200 MB is written for M-03 and A-60.

**Result (T10)** `--verify`: *"corpus check ok: 337 files regenerate byte-identically"* -- the 43 `conform/bad-<rule>.pdf` files and their 43 labels new; `git status` names no earlier data file, only `make-export.py`, whose hooks (`conforming`'s and `Face`'s, each off by default) left every T1 fixture's bytes as they were.

**Result (I-26, 2026-12-11)** `--verify`: *"corpus check ok: 351 files regenerate byte-identically"* -- five bad files and their labels new (`pageTree`, `optionalContentConfig`, `pageResources`, `fontGlyphs`, `fieldAppearance`), `Doc` given a way to write a page's resources on its node, and no earlier file moved; `--check-provenance` 217 rows; `exportcheck.py`'s 77 labels.

**Result (T11)** `--verify`: *"corpus check ok: 341 files regenerate byte-identically"* -- `conform/bad-jpx.pdf` and `conform/bad-xmpSchema.pdf`, I-25's two rules' files, and their labels new; `git status` names no earlier data file, only `make-export.py`.

**A-14 · Provenance both ways, and the self-test fires** ✅ *T1, 2026-12-03; again at T10 and T11, 2026-12-10*
**Steps** `--check-provenance`; `--self-test`; `golden-update.exe --check-manifest`.
**Expect** A row for every file and a file for every row; each detection fires on its planted fault; every new file a golden case or excluded with a reason. **If it fails** S3.
**Result (T1)** *"167 PROVENANCE.md rows, one per file; 70 labels and 14 comparison records name files that exist"*; *"25 of 25 controls fired"*, the six new ones each matched to the file it damaged; `--check-manifest`: *"157 corpus files, 151 with baselines and 6 excluded with a reason"*. **135 baselines** (27 files, 45 pages, three resolutions) captured in one run filtered on `export/`, every page looked at in a scratch root first; no tracked PNG changed.

**Result (T10)** *"210 PROVENANCE.md rows, one per file; 113 labels and 14 comparison records name files that exist"*; `--self-test` *"27 of 27 controls fired"* -- T10's two: a bad file with no fault (its good twin's bytes under its name) and a label naming an object the file does not have, each matched to its file; `--check-faults` holds every bad file's label to its bytes and its twin's (`exportcheck.py`'s `check_conform_bad`: the pattern the fault left present here and not there, or absent here and there; the object in the file; the page in range) -- **its first run caught a pattern of mine that held by accident** (`/GTS_PDFX` is also the start of `/GTS_PDFXVersion`), tightened to `/S /GTS_PDFX`; `golden-update --check-manifest` *"200 corpus files, 151 with baselines and 49 excluded with a reason"* -- the bad files excluded, each naming its captured good twin.

**Result (T11)** *"212 PROVENANCE.md rows, one per file; 115 labels and 14 comparison records name files that exist"*; `--self-test` *"27 of 27 controls fired"*; `--check-faults` holds the two new bad files to their labels and their twin (`exportcheck.py`'s 72 labels); `golden-update --check-manifest` *"202 corpus files, 151 with baselines and 51 excluded with a reason"*.

**A-15 · Each fixture carries what its row claims** ✅ *T1, 2026-12-03*
**Goal** Every later oracle stands on these labels.
**Steps** `python corpus/make-corpus.py --check-faults` for the export fixtures; the render suite's label case over them.
**Expect** Read from the bytes: each image's kind, size and drawn size; each font's glyph count, and **the three glyphs shown only in a pattern, an appearance and a form**; the JBIG2 stream decoded by PDFium to the same pixels as its Group 4 twin; `dead-weight.pdf`'s objects of each category; each metadata file's agreement or disagreement. **The control:** a label with one wrong size fails. **If it fails** S2.
**Result (T1)** `--check-faults` clean over the 27 labels, read by `corpus/exportcheck.py`, which shares nothing with the generator: a content tokenizer, a reachability walk, the codes each place shows, the packets through `xml.etree`. **A throwaway probe planted 47 faults, one or more per family; all 47 were reported.** `render.export labels …`, six cases, 648 assertions: every fixture opens with no repair (68 pages); **both JBIG2 streams 0 pixels from their Group 4 twin at one sample a pixel**, and one sample changed in either fails its own line; the glyph hidden in a pattern, a form and an appearance drawn in each of the four font forms, and the appearance's gone with annotations off; every line of the report, the invoice and the slides given back; and what PDFium draws of each of `flatten-annots.pdf`'s first page — **which is how I-01 was found**. `unit.cos filters decode a mixed Group 3 image …`: our `K > 0` decoder gives the Group 4 bitmap, and with its reference line planted stale after a one-dimensional row it fails. **What it does not cover:** that the `conform/` files conform (A-16), and the images' samples through the engine one by one — the golden suite compares those as pictures.

**A-16 · The external judges judge** ✅ *T1 — the scripts 2026-12-03; the judges' own words 2026-12-04, from CI's log, run 47156593310* — **P-4**
**Steps** The `portable-asan` job's veraPDF and `qpdf --check-linearization` steps; **read the log**.
**Expect** veraPDF, its version printed, **passes** `good-a1b`, `good-a2b` and `good-a3b` each at its own level, and **fails** each with one byte-level fault planted; the same planted fault in a linearized file's hint table fails `qpdf`. **A judge that has not been seen to fail is not a judge** (convention 7). **If it fails** S2.
**Result (T1)** Read from the log of run **47156593310** on `6499126`, 2026-12-04. **veraPDF 1.30.4**: each of the three files with its output intent damaged and with its claimed part damaged was rejected, then `good-a1b` as PDF/A-1b, `good-a2b` as 2b and `good-a3b` as 3b **compliant** -- *"6 of 6 controls rejected, 3 of 3 files compliant"*. **`qpdf` 11.9.0**: an unlinearized file said to be so, its own linearized copy accepted, that copy with one hint bit changed refused (*"object count mismatch for page 0: hint table = 15; computed = 14"*); **no file of ours was judged**, none being linearized before T4. The two earlier pushes ended before a verdict (I-06, I-07).
**The scripts** veraPDF **1.30.4** is pinned by version and SHA-256 (its licence read: GPL-3.0-or-later or MPL-2.0-or-later). `tests/gates/check-verapdf.py` damages two bytes of each file and must see both copies refused before it judges the file; `check-linearization.py` must see an unlinearized file refused, `qpdf`'s own linearized copy accepted, and that copy with one hint bit changed (the lowest bit of the first count, I-07) refused — and **says that no file of ours was judged**, because none is linearized before T4. Eight `gates.judges.*` cases (the eighth I-07's) run both scripts against stand-ins that agree with everything, refuse everything, say nothing, or read only the damaged bytes: each is stopped or passes as it should. **What it claims:** the three files we generated conform, by a reader that is not ours; nothing about a PDF/A copy the product writes, which is T11's.

### 5.4 How a page leaves at 600 dpi — A2 at Stage 8 (T2)

**A-17 · Bands make the page** ✅ *T2, 2026-12-04* — **its bar corrected with the measurement**
**Steps** `ctest -R "raster bands"`: every golden corpus page at 144 dpi at each rotation, and upright at 300 and at 600. The other rotations at 300 and 600 by hand, `rawpage_render_tests.exe "[rasterbands-turned]"` (113 s).
**Expect** *As written on 2026-12-03: 0 differing pixels.* **The engine does not give that, and no margin of a few rows does.** It clips a path to the region before it fills it, so a clipped edge's coverage rounds a level or two differently; and it places a glyph by rounding half a pixel away from zero, so one lying exactly on a half stands a pixel higher or lower in a band that begins below its origin. So, against the same page rendered whole: **(1)** on an upright page, **no pixel on a band's first or last row more than 8 levels off** — where a person would see a line; 8 is the golden suite's own tolerance (D2-13); **(2)** anywhere, **at most 1 pixel in 10,000 more than 8 off**, and 1 in 5,000 on a turned page — a tenth and a fifth of what the golden suite allows. Where a page is over 200 million pixels, at 144 dpi; none is. **The controls:** a planted overlap of one row fails; drawn with no margin a glyph cut by a seam is out; with one pixel and not a pattern's cell a tiled page is. **If it fails** S1.
**Result** 201 pages a pass, read again 2026-12-04 with the rasterizer's own margin (I-11).

| | Pages exact | The most pixels of one page over 8 levels |
|---|---|---|
| 144 dpi, 0° / 90° / 180° / 270° | 182 / 175 / 170 / 160 | 0 / 0 / 0 / 108 (`export/report.pdf`, page 2) |
| 300 dpi, upright | 117 | 4 (`cjk-readable`) |
| 600 dpi, upright | 9 | 41 (`compare/report-v2.pdf`, page 1) |
| 300 dpi, 90° / 180° / 270° | 29 / 25 / 27 | 971 / 0 / 772 (`text-letter`) |
| 600 dpi, 90° / 180° / 270° | 4 / 4 / 4 | 336 / 97 / 1,344 (`export/operators.pdf`) |

No upright page has one at a seam; 20 of the 1,206 turned ones at 300 and 600 dpi do. **What was measured on the way, and is why a band has a margin** (D8-20(b)): cut exactly at its edge, a band's first and last rows are up to 142 levels off (`text-a4.pdf`, 300 dpi); and with one margin row alone `ordinary/tiling-pattern.pdf` has 77,570 pixels over 8 levels at 300 dpi, with a cell's height none.
**Re-read at I-11's fix, the same day:** the margin is `PdfiumRasterizer`'s now, for a band and a tile alike, and no caller gives one; every bar is met again, the turned half by hand (`[rasterbands-turned]`). **What it does not cover:** a page whose patterns nobody reads -- an encrypted file's, and one inserted since the document was opened (I-11). The viewer's tiles are A-120's.

**A-18 · A job is never longer than a band, and stops inside one** ✅ *T2, 2026-12-04*
**Steps** `ctest -R "raster job|render scheduler (answers a byp|answers both|tells|runs a call)"`: the job over a recording engine, and the scheduler answering its consumers.
**Expect** Every request at `Background` with `CachePolicy::Bypass`, none larger than the stated band; at most two in flight; a visible tile asked for mid-page goes **before** the next band; **0** insertions in the tile cache; after a cancel, at most the band in progress completes. **If it fails** S2.
**Result** 21 cases of `tst_rasterjob` (the 22nd is A-119), 662 assertions in all; the headless suite, so they run under `portable-asan` too. They ask more than the row does: every way a band can end — failed, changed, dropped by a full queue, its document closed, its consumer refusing — ends the page or is asked for again and never leaves it waiting. **Found by them, in T2's own code:** a consumer that refused a band was called with the next. **Controls:** 23 planted faults over the job and the scheduler. **Three stayed green at first** — bands with the consumer not counted (the case looked before there was time for one too many), a destructor that does not mark itself gone (nothing looked at the late call), and a guard that did nothing (the line was removed) — and the cases were strengthened until each is caught. The first batch's baseline was itself red on one line, so the reds that named only that line were run again.

**A-19 · A2 at Stage 8, the bench** ✅ *read at T2, 2026-12-04* — a **VERDICT**, §3.1: `go`, the user's decision the same day
**Steps** `rawpage_bench_pipeline.exe --stage8 > bench-stage8.txt`, three runs; read the dpi and viewport it reports first.
**Expect** §3.1's table decides; the figures in `Tech-Stack-Plan.md` §3.3 as *Stage 8's workload*. **If it fails** — a *no-go* is a result, not a failure: D8-20 changes before T12.
**Result** Twelve runs of the graded workload in four sets, 1920 × 1080 at 288 dpi, the control live on the first attempt each time; the table is in `Tech-Stack-Plan.md` §3.3. In all of them: 0 priority inversions, no band in the tile cache, every viewport tile delivered, the export never stopped for more than 32 ms but in the stalled column (622). **The runs that stand for the final code are the sets of 17:17 and 17:33**, taken with nothing else of ours running, the second with Process Lasso's ProBalance turned off by the user: the first at the machine's slower speed, the second at its faster one. The first set was taken on the code before the bench gained its slow-job line. **Beside them, not graded:** a screen every 100 ms instead of 400 (all inside, p95 ≤ 14.1 ms), the band at 65,536, 262,144 and 4,194,304 pixels (the last outside, p95 17.8 … 22.0 ms), and a scan exported. A short run is the `bench.render.a2_stage8` row of every suite.
**How to read a run:** the *viewer alone* column first. A run whose viewer is outside by itself says nothing about the export. On this machine it moves between two levels with no change to the code, as it did at Stage 7 T3.

### 5.5 Reading content streams (T3) — Q2 ✅

**A-20 · Every operator, every operand, every ugly corner** ✅ *T3, 2026-12-04*
**Steps** `ctest -R contentstream` over `operators.pdf` and the corpus.
**Expect** The token list equals the label's; operands split across two streams joined; the inline image whose data contains `EI` ended where it ends; unbalanced `Q`, a truncated string and an unknown operator reported, the rest still read. **If it fails** S1.
**Result** Five cases. The 73 operators of Table A.1, each operand compared **as written**, so that our own reading of a number is not in the comparison; the two cut streams joined, and read alone they are not that list. An inline image's end in each encoding a content stream may use, with ` EI ` and sixteen bytes of text inside the data: computed for all but CCITT's, which is looked for and noted. Over the corpus's pages (20 at most of a file), no byte between two operators but white space, and no note but in `operators.pdf`. **Found in the corpus, and left:** four appearance streams, one in `annots-mixed.pdf` and three in `forms-acroform.pdf`, hold `arc`, a PostScript word and no PDF operator, so the circles they were meant to draw are in no reader.

**A-21 · The walker's codes are the page's text** ✅ *T3, 2026-12-04*
**Goal** The subsetter believes this walk; PDFium is the independent reading.
**Steps** The walker suite in the render tests: every page of every corpus file; each shown code through the font's `/ToUnicode` or encoding, against PDFium's extraction as a multiset.
**Expect** Every character PDFium extracts is accounted for by a code the walker reported; codes PDFium drops (unmapped) are listed. `fonts-unused.pdf`'s three hidden glyphs reported. **The control:** following of tiling patterns planted out fails on that file and no other. **If it fails** S1.
**Result** 146 files, 796 pages (a 900-page file's first hundred), **1,861,341 characters PDFium extracted, every one accounted for by a code the walker saw on that page, as many times** -- but for page 3 of `assembly/inherit-resources.pdf`, whose words are in a font its inherited resources do not hold: PDFium shows them in Helvetica, and the walker says there is no font. Codes with no character: the 90 of `cjk-embedded.pdf`, whose font says nothing of what its glyphs mean, and a Type 3 font's two. **Every glyph `fonts-unused.pdf` hides is reported**, each in its place, and no other; with patterns not followed that case and the synthetic one for patterns fail and no corpus case else.
**Where no corpus file has it, small documents do:** a form in its caller's font, a font set by a graphics state, a soft mask's group, a Type 3 procedure, an appearance's down and rollover states, a font named where it is used, resources from the form, the page and its parent node. **What it does not cover:** a composite font whose codes are not all two bytes, in a real file -- the corpus has none. `CodeSpace`'s predefined ranges were compared with the code space blocks of Adobe's own CMap resources (read 2026-12-04): 29 of 30 were the same, and `CNS-EUC`'s, written as planes 1 to 7 where the file has 1 to 3, was corrected.
**Controls** 36 planted faults over the parser, the walker and the code spaces, all caught; **two stayed green at first** -- the largest size of an image taken for its last, and a form that draws itself followed twenty deep -- and their cases were strengthened. Four were caught by the headless cases and not by the engine's comparison -- a form that inherits no font, `Q` bringing nothing back, a form without resources, invisible text -- because no corpus page's words depend on them.

**A-22 · What a page draws, and how large** ✅ *T3, 2026-12-04*
**Steps** The same suite over `images-every-kind.pdf`, `transparent-page.pdf`, the shading and group fixtures.
**Expect** Each image's largest drawn size as labelled, within 0.1 %; colour spaces and transparency as labelled, and transparency agreeing with `FPDFPage_HasTransparency` page by page, each disagreement named; the form that draws itself stops. **If it fails** S1.
**Result** The 13 images drawn in `images-every-kind.pdf` and its inline one, each placement and the largest size within 0.1 %, its samples and its colour space as labelled; the soft mask's own picture is drawn by nothing and is not reported. `transparent-page.pdf`: the middle page alone. Every corpus page is read whole but one, whose content stream does not decode (`malformed/bad-flate-stream.pdf`).
**`FPDFPage_HasTransparency` is not what its name says.** Over 496 pages (20 at most of a file) it says yes of **one**, `transparency-groups.pdf`, and never where the walker says no. It says no of the **57** others the walker finds: 48 with a blend mode alone, a highlight's Multiply, 4 with a constant alpha, 2 with both, `transparent-page.pdf`'s second with a soft mask besides, and 2 with an image that has one. PDFium answers whether a page uses a blend mode past Multiply. So a yes from it is an answer and a no is not, and D8-12 rests on the walker.

**A-23 · `fuzz_content_stream`, replayed here and run on Linux** 🟡 *the replay at T3, 2026-12-04; the job's log 2026-12-05; the soak's at T20*
**Steps** The body over the corpus on Windows; the `portable-fuzz` job's log; the soak's.
**Expect** No crash, no hang beyond the body's bound; 60 s and ten minutes with no finding, from the **logs**. **If it fails** S1; each finding gets a regression case.
**Result, the replay** 1,651 inputs -- the corpus's content streams whole and cut, and its files as bytes -- in 0.2 s, no invariant broken. **And 75,000 mutated ones in a throwaway loop**, this machine having no libFuzzer: no invariant broken, but the first loop found inputs of 40 KB that took four seconds, because the bound on repeated work counted operators and one operator may be all of a stream. It counts their length now, and each stream entered again; the worst since is under a second.
**Result, the job's log** CI run 47370208388 on `344821e`, read 2026-12-05: 10,456 runs in 61 s, no finding.

### 5.6 The writer's options, and linearization (T4)

**A-24 · Packed, renumbered, linearized: nothing lost** ✅ *T4, 2026-12-05; the passes' copies at T7 and T8 (A-48, A-52), and through the surface at T9 (A-57, A-59)* — §3.3
**Steps** The rewriter suites over every editable corpus file, each option alone and together; `qpdf`'s log.
**Expect** §3.3's table, every row. **The control:** a planted packer that puts an object with a non-zero generation in a stream fails. **If it fails** S1.
**Result at T4** Every row of §3.3 but the open document's, which is A-28's. **First-party, by `tests/unit/CopyCheck.h`'s own walk and remap:** `unit.linearize every corpus file ...` -- 150 files, each written six ways (packed, renumbered, both, at 1.4, linearized, linearized and packed), **0 failures**: what each copy reaches is its source's reach renumbered, every object value for value, each packed object at the index its stream's own header gives it, every page reading each inherited attribute as before; refused only by key -- `malformed/truncated-mid-stream.pdf` (no root), and linearized, `pages-loop.pdf` and `objstm-corrupt.pdf` (`error.pdf.pageTreeDamaged`). `unit.rewriter every editable corpus file, edited, copies each way ...` -- 149 files with A-122's two edits, five ways, **743 copies on disk, each its own verify read back from its path, 0 failures**. **By PDFium:** `render.copy every page of every copy ...` -- 145 files, packed, renumbered, linearized and all three together: **580 copies, 19,950 renders, 0 pixels differ** at 72 and 144 dpi, comments and fields drawn; none needs a repair; the outline, named destinations, metadata, attachments, layers and every annotation read as the source's -- **which is how I-17 was found**. **`qpdf`, run here** (11.9.1, the portable Windows build in a scratch folder, the user's choice): `--check` over the 2,398 files the suite wrote, 0 failed, the failures a damaged source has too excused by name as CI excuses them. **The control** (convention 7): an object at generation 2 packed, and a signature dictionary packed, each fail `[fullwriter.options]`; 23 faults planted over the writers, the pipeline and the runner, **all caught, one only after its case was strengthened** -- a packed object's index one too high stayed green until `CopyCheck` read each stream's header itself, because our reader takes the index as a hint (`objstm-corrupt.pdf`) and PDFium does not. **What it does not cover:** a copy's bookmarks and tags as PDFium's structure API reads them, beyond the outline and the layers listed.

**A-25 · Stage 7's Save As is the same file it was** ✅ *T4, 2026-12-05* *(Q1 ✅)*
**Goal** Options that leak into the default writer would reopen a signed-off stage.
**Steps** Every editable corpus file through `FullWriter`'s default path at `37f67bc` (hashes captured **before** T4 touches the writer, checked in as a baseline) and at T4.
**Expect** **Every SHA-256 equal.** After T5 the same comparison with the clock fixed differs in the date's objects **only**, each listed (A-36). **If it fails** S1.
**Result** `tests/baselines/stage7-saveas-sha256.txt`, **captured BEFORE the writer was touched, by `37f67bc`'s own code** in a worktree with today's corpus, twice, identical: 304 rows -- every corpus file's `FullWriter::rewrite` and its A-122 Save As (an extract was left out: its `/ID` is seeded afresh by design, and 148 of 152 differed between the two captures). Today's code: **304 rows compared, 0 differ but guide I-17's 20** -- ten repaired files' rewrite and Save As, which now keep `/Info` -- **and those 20, with I-17's recovery switched off, are `37f67bc`'s bytes exactly**. Before I-17's fix the same case read 0 of 304 different. **The control:** `/Size` one higher in the default rewrite fails it (P22). **Amended at T5 (D8-9, listed at A-36):** the `saveas` rows are written with a clock that writes no date and still read `37f67bc`'s bytes but I-17's 20; the same Save As with the fixed clock is compared with them object by object -- **149 compared, 0 differ outside the date's objects** (the Info dictionary, 3 of them new, and 9 dated packets), a cross-reference stream's own object left out as the section it is.

**A-26 · A version target is true or is not written** ✅ *T4, 2026-12-05*
**Steps** The version cases: each corpus file to 1.4, 1.5, 1.6, 1.7.
**Expect** At 1.4 no object or cross-reference stream; a file using something later keeps its header, and the report names the object and what needs the version; PDFium reads back the header written. **If it fails** S2.
**Result** `unit.rewriter a version below what the document uses ...` -- every corpus file to 1.4, 1.5, 1.6 and 1.7: **575 written, 25 kept the file's own header**, each of those with the objects that need more named (`rewrite.versionNeeds`); no object or cross-reference stream in any file at 1.4, and packing said to be withheld. `export/images-every-kind.pdf` at 1.4 names `JPXDecode 1.5` and not its soft masks, which are 1.4's. `render.copy a version written is the one PDFium reads ...` -- **580 copies, the version `FPDF_GetFileVersion` reads is the header written in every one**. **The controls:** JPEG 2000 not listed, the target written though something needs more, and packing at 1.4 each fail it (P3 … P5). **What it does not cover:** a feature the table (`pdf/cos/WritePlan.h`) does not know, which is not listed; a 2.0 document is listed as needing 2.0 whatever it uses.

**A-27 · Linearized, by a judge that reads hints** ✅ *T4, here 2026-12-05; CI's log read 2026-12-06; a later `Ctrl+S` at T9, 2026-12-10 (A-59)*
**Steps** Every linearized output through `qpdf --check-linearization` in `portable-asan`; **read the log**.
**Expect** Clean for every file, the count re-derived; a one-page file, `pages-900.pdf` and a file whose `/PageMode` opens the outline among them; a later `Ctrl+S` on one appends normally. **If it fails** S2.
**Result here** `check-linearization.py` -- CI's own script, its three controls first -- with qpdf 11.9.1 over every linearized file the suite wrote: **592 files, 0 failed** -- the corpus linearized, packed and not, `pages-900.pdf`, a one-page file and `assembly/refs-every-kind.pdf`, whose `/PageMode` opens the outline, among them; and `tst_rewriter`'s edited copies. **The controls:** one hint count, the first shared object's number, `/E` and the outline table each planted wrong -- **each refused by qpdf while every test of ours stayed green** (P7 … P10), which is D8-5's reason. **Found by the judge before the code was done:** qpdf computes an outline hint table for every document with `/Outlines` and warns where there is none -- D8-5 is amended (its row). **CI's half:** `ci.yml` now hands the script every `copy-*linearized*` and `copy-edited-together-*` file. **Read 2026-12-06 from run 47654685808** on `ee91e21` (`Portable ASan + UBSan`, the first push after T4's code was read): *"linearization check: the 3 controls behaved; 592 file(s), 0 failed"* -- the same count as here. A later `Ctrl+S` on a linearized copy: owed to the surfaces (T9), which open one.

**A-28 · The tab stays where it was** ✅ *T4, 2026-12-05, headless; through the optimizer's surface at T9, 2026-12-10 (A-59); T11's to come* *(Q1 ✅)*
**Steps** A document with two unsaved commands and two undone; a copy made each way.
**Expect** Its path, title, dirty state, undo and redo depth, journal bytes and **file bytes** unchanged; every undo and redo afterwards as before; a copy aimed at its own file, or at a file another tab holds, **refused by key** with nothing written. **If it fails** S1.
**Result** `unit.rewriter a copy made each way leaves the tab's ...` -- `assembly/refs-every-kind.pdf` with four rotations and two of them undone, copied five ways through `core/doc/CopyRunner`: its path, dirty state, undo position and history, its file's SHA-256 and every byte of its recovery journal's folder **unchanged after each**; each copy holds the two rotations in force and not the two undone; every undo and redo afterwards as before. Refused by key with nothing written: its own file (`error.rewrite.ownFile`) and a file another tab holds, named in upper case with native separators (`error.rewrite.targetOpen`). **The controls:** either check removed, or the other tab's path compared as typed, fails it (P14, P15). **What it does not cover:** the bar that offers the new file, which is T9's surface.

**A-29 · Nothing half-written is left** ✅ *T4, 2026-12-05*
**Steps** A planted verify failure; a write refused by the file system; a cancel in each phase.
**Expect** The target as it was or absent, no temporary file, the reason by key. **If it fails** S1.
**Result** `unit.rewriter a verify that fails, a write the file system refuses ...` -- a planted fault (the copy's last 40 bytes cut) refused by `error.rewrite.verifyFailed`, over no file and over an existing one, which keeps its bytes; a folder that does not exist, `error.rewrite.writeFailed`; a replace the file system refuses, `error.file.inUse`, the target unchanged; a cancel at each of the pipeline's five asks and one through the runner, `error.rewrite.cancelled` and no file. **No temporary file in any of them.** **The controls:** no cancel asked before the verify, a refused replace that leaves its temporary file, and a verify that accepts whatever it read each fail it (P13, P16, P21). **What it does not cover:** the real replace -- `FakeDurableFiles` removes and renames; `WinDurableFiles` is `platform.durable`'s.

**A-30 · Signed, encrypted, repaired, disagreeing** ✅ *T4, 2026-12-05* *(D8-35)*
**Steps** A copy of each `corpus/signed/`, `corpus/encrypted/` and `corpus/malformed/` file, and one whose two readings disagree.
**Expect** Signed: the report names each signature, the copy holds **no** signature value and is not called signed by PDFium; encrypted: refused by key; repaired: copied from the repaired reading and opening clean; disagreeing: refused. **If it fails** S1.
**Result** **Signed:** each of `corpus/signed/`'s four files, five ways: every signature field's value removed and named (`rewrite.signatureRemoved`, its field's name), the catalog's `/Perms` with them where there was one (`certified-nochanges.pdf`), no `/ByteRange` left, `SignatureFields::count` 0; **by PDFium, `PdfiumDocument::signatureValues` 0 in the copy and the source's count in the source** -- PDFium lists a signature FIELD signed or not, so its count could not answer (D8-35's row). **Encrypted:** RC4-40, AES-256 and an empty user password, each opened with the corpus's password and refused by `error.pdf.encrypted`. **Repaired:** every editable file of `corpus/malformed/`, five ways, **108 copies, each opening through its own table with no repair**; `pages-loop.pdf` is not linearized (`error.pdf.pageTreeDamaged`), as its page tree is a loop. **Disagreeing:** a document whose two readings of a page's `/Annots` differ is refused (`error.rewrite.readingsDisagree`), and the same document read alike is copied; through the shipped backend, `pages-loop.pdf` is refused the same way (its page count). **The controls:** a signature's value carried over, an annotation disagreement let through, and an engine that reads no value anywhere each fail it (P12, P17, P19).

**A-31 · `fuzz_rewrite`, replayed here and run on Linux** 🟡 *T4, the replay 2026-12-05; the job's log at the push; extended at T7, T8; the soak's at T20*
**Steps** As A-23, the body composing, rewriting with every engine-free pass, and re-reading.
**Expect** As A-23, and **every output its own verify accepted re-reads clean**. **If it fails** S1.
**Result, the replay** `unit.rewriter fuzz_rewrite's body over the corpus ...` -- 785 inputs (every corpus file whole, cut at a quarter, a half and nine tenths, and with one byte changed), **2,104 copies made and verified, no invariant broken**. **And 100,000 mutated ones in a throwaway loop** (this machine has no libFuzzer): 457,966 copies, no finding, the slowest 32 ms. **The loops before it found five faults in T4's own code, each fixed:** the verify demanded a page tree that walks of a cut file whose copy was exact; the linearizer called a `/Type /Pages` with no `/Kids` a node where every reader calls it a page; it took inherited attributes down the `/Kids` path where readers take them through `/Parent`; it wrote what only a node's attribute had reached; and a catalog that is no dictionary was copied into a file only a repair can read -- now refused. **The job's half:** `fuzz_rewrite` is the eighth target, in `ci.yml` and `fuzz-soak.yml`. **Read 2026-12-06 from run 47524922950** on `8f468dd` (T4's push, `Portable libFuzzer`): *"Done 880 runs in 61 second(s)"*, no finding -- after 30 s spent loading its 87 seeds before `INITED`, the cost I-18 then met. **The first soak, 47645584252 the same day, timed out: I-18**, closed with A-126.
**Extended at T7, 2026-12-09:** the body copies each input **seven** ways (`kRewriteWays`) -- the *Smallest* profile with every discard, packed, and *Standard* alone, with no engine -- and holds the space audit to the input's size and each copy's (AUDIT). **The replay over the corpus, 785 inputs: 2,956 copies verified, no finding** -- **after I-20**, which its first run found (a cut file packed with its numbers kept, refused by its own verify; A-128). A-126's bound still admits `text-900.pdf`, its slowest at 755 ms against the 1 s budget (123 ms at T4: the two new ways walk every page and write its images). The job's and the soak's logs are owed to the push.
**Extended at T8, 2026-12-09:** the two profile ways now SUBSET FONTS too (every built-in profile does, `core::OptimizeOptions`), so HarfBuzz reads every font program a mutation leaves -- under ASan on Linux. **The replay over the corpus, 785 inputs: 2,956 copies verified, no finding**; `text-900.pdf` its slowest at 482 ms against A-126's 1 s budget. The job's and the soak's logs are owed to the push.

### 5.7 Metadata, the date, revert (T5)

**A-32 · Both halves read, and a disagreement shown** ✅ *T5, 2026-12-08*
**Steps** `ctest -R "metadata|xmp"` over the `meta-*` fixtures.
**Expect** Each field from `/Info`, from XMP, or both, exactly as labelled; where they differ, both shown and neither chosen. **If it fails** S2.
**Result** `unit.xmp: every metadata fixture's packet reads as its label says` -- the eight `meta-*` packets, each its label's SHA-256 and every field; the malformed and the hostile one malformed by key. `unit.metadata: every fixture reads both halves as labelled ...` -- through the shipped sink's reading, each Info field, each XMP field, the custom keys and the set of fields that disagree exactly as labelled (`meta-disagree.pdf`: title, author and modification date -- its dates compared as instants, so `meta-agree.pdf`'s `D:20260831000000Z` and `2026-08-31T00:00:00Z` agree), the Info half the dictionary's and the XMP half the packet's, **neither chosen**. **The engine's half** (`render.metadata the engine and the first-party reader ...`): over **146 corpus files, 143 with an Info dictionary, 0 fields differ** between PDFium's `FPDF_GetMetaText` and `MetadataOps::read` -- six files neither opens alike are named by the case (a non-PDF and five damaged files). The shipped backend reads both halves of `meta-disagree.pdf`, and `encrypted/aes-256.pdf` read-only by `error.edit.encrypted`, the engine's eight fields shown. The dialog shows both halves of a disagreeing row and starts its field empty (A-37).

**A-33 · An edit writes both, and only both** ✅ *T5, 2026-12-08*
**Steps** `EditMetadata` on each fixture; save; reopen; Python's XML parser reads the packet.
**Expect** The two agree; the update holds the `/Info` object, the metadata stream and nothing else (and what A-36 adds); a file without XMP gains none. **If it fails** S1.
**Result** `unit.metadata: an edit writes both halves, and the update holds them and nothing else` -- each of the eight fixtures, the title and author set: the update a save would write holds **the Info object and the packet's stream and nothing else** (one new object where the file had no Info dictionary), saved through `SaveCoordinator` and read back from the path: both halves the new values and agreeing, the date in both, the subject as it was; `meta-info-only.pdf` and `meta-custom-info.pdf` gain no packet; the malformed and hostile packets are byte for byte their labels'. **Through the shipped backend and the engine** (`render.metadata an edit saved ...`): PDFium reads the new title, keywords and the date written at +08:00 from three saved files, one of them with no Info dictionary before. **Python's XML parser** (`xml.etree` over the packet pypdf finds, the eight files the case keeps in `build/x64-release/written/`): **8 files, 0 failures** -- the four parsed packets read the new title and author and `2026-12-08T12:00:00Z`; the two files with no packet have none; the malformed and the hostile one Python refuses as before the edit (*mismatched tag*; *undefined entity &rawpageprobe;* -- it expands nothing either).

**A-34 · What we do not understand survives, byte for byte** ✅ *T5, 2026-12-08*
**Steps** The unknown-schema and custom-key fixtures: change the title; compare the packets.
**Expect** **Outside the spans of the changed elements the packet is identical**; custom `/Info` keys equal. **The control:** a planted writer that regenerates the packet from the model fails. **If it fails** S1.
**Result** `unit.xmp: an edit replaces the spans it names and not one other byte` -- the unknown schema's title edited: the packet is **exactly** the one before with the title's characters replaced, every `mustSurvive` string of its label present; all nine fields at once on `meta-agree.pdf`, every byte between them kept; a value equal to the packet's changes nothing. A property the packet lacks is inserted whole, the bytes before and after it the packet's (one insertion, its common prefix and suffix the whole packet), into a self-closing description's place as a new description. Attribute properties, an Alt with another language, several authors, a property with children of its own, CRLF line ends and a UTF-16 packet are each read and edited. **Saved** (`unit.metadata: what nobody here understands survives ...`): the saved packet is the one before with the title's and the two dates' spans replaced and nothing else; custom Info keys kept through a title edit, then changed, removed and added -- the file's order kept for the keys it had. **The control:** a `withValues` planted to regenerate the packet from its fields fails three cases (P1 of the fourteen at A-36).

**A-35 · Serialize, revert, reversibility for `EditMetadataCommand`** ✅ *T5, 2026-12-08*
**Steps** `[serialize:EditMetadataCommand]`, `[revert:EditMetadataCommand]`, `ctest -R reversibility`.
**Expect** Round-trips any Unicode; the structural hash restored over every editable file. **If it fails** S1.
**Result** `[serialize:EditMetadataCommand]` -- fields in Chinese, an emoji, quotes and a backslash, an emptied field, a custom key and a binary packet round-trip; seven hostile lines refused by `Result`. `[revert:EditMetadataCommand]` -- five refusals by key (a date, a packet that does not parse, a standard key as a custom one, a key twice, a control character), each leaving the model's hash as it was; apply and undo restore the hash and leave the delta empty; undone after a save, the title written back and the date written again; a packet typed as text with a field over it. `unit.reversibility of every registered command ...` sweeps `metadata.edit` -- fields and a custom key, and where the packet parses the packet typed -- over every editable corpus file: **10,399 combinations over 148 editable files, 0 failures**. `mutation-lint` clean, 44 commands.

**A-36 · A save writes its date, beside a change and never instead of one** ✅ *T5, 2026-12-08* *(Q8 ✅)*
**Steps** A save after a change with a fixed clock, with and without an XMP packet; `Ctrl+S` with nothing changed; a change undone before a save; the same through Save As and Save a Copy.
**Expect** `/ModDate`, and `xmp:ModifyDate` and `xmp:MetadataDate` where there is a packet, equal to the clock, in the one update; **nothing changed, or changed and undone: nothing written**; signed ranges intact under OpenSSL. **The result lists every earlier case whose expectation the date changed, by name, with what it now expects.** **If it fails** S1.
**Result** `unit.metadata: a save writes its date ...` -- the clock fixed at 2026-12-08 12:00 UTC: after a rotation `/ModDate` is `D:20261208120000Z` and `xmp:ModifyDate` and `xmp:MetadataDate` `2026-12-08T12:00:00Z` in the one update, `/CreationDate` and `/Producer` untouched; a file with no packet gains none; `meta-xmp-only.pdf` and `minimal.pdf` gain an Info dictionary holding the date alone. **Nothing changed: refused, nothing written. Changed and undone: the journal clean. Changed and changed back -- two rotations, the journal dirty: the update empty and the file byte for byte as it was, no date.** Save a Copy and Save As of a change are dated; a Save a Copy of nothing changed is not. Through the product (`[metadataproduct][A-36]`): a save from the window writes the moment it was made, both halves the same instant, and *Document Properties* says it. Signed ranges: `a4_product` and the A-15 OpenSSL check -- green: `render.a4_product.*.openssl`, four cases, in the run of 2026-12-08 -- each saves the signed corpus through the product, dated, and OpenSSL judges every signed range.<br>**THE EARLIER CASES THE DATE CHANGED, each amended to expect it -- none loosened:** (1) `unit.roundtrip over every editable corpus file saves the rotation ...` -- the update held the page alone; it now holds the page, the Info dictionary (or the one new object a file without one gains) and the packet where it parses, and the date reads back. (2) `unit.fullwriter every editable corpus file Saved As after a move and a highlight ...` (A-122) and (3) `unit.fullwriter.identity ...` (A-124) -- each compared the rewrite with the file composed before it; that file is now composed with the save's date, so the comparison stays object for object and covers the date. (4) `unit.fullwriter.default ...` (A-25) -- Stage 7's rows are written with a clock that writes no date and stay `37f67bc`'s bytes; the same Save As dated is compared with them object by object: **149 compared, 0 differ outside the date's objects**; 3 gained an Info dictionary and 9 a dated packet. (5) `unit.the update shown after every command is the update the save appends` (Stage 6 guide A-34) -- the screen is never shown a date, so the save it compares writes none; this case's dated save is A-33's. (6) `tst_composegrowth`'s *a tile and a save wait for the verify in flight* -- the same reason as (5). (7) `platform.recovery.kill_rewrite` -- the probe's Save As and the case's expected one, two processes, read one fixed clock (`killsteps::saveClock`). **Not the date's, and listed for completeness:** three cases that enumerate every command -- the registry's round trip (a sample), the reversibility control's list of type ids, and the catalog's command names -- each gained `metadata.edit`; the gate's command roster and two action counts (237 → 238, `file.revert`) moved with them.<br>**Controls** (convention 7), **14 planted faults, all caught, none green**: P1 a writer that regenerates the packet from the fields (A-34); P2 the date written instead of a change; P3 the date kept out of the packet; P4 a DOCTYPE accepted (A-39); P5 a title written wrong, caught by the verify (A-33); P6 the custom keys dropped; P7 Revert keeping the recovery files and P8 losing the zoom (A-38); P9 a command made when nothing changed and P10 a disagreement seeded with the Info half (A-37); P11 the coordinator handing no date; P12 an edit rewriting a malformed packet (A-39); P13 an Info dictionary written when nothing differs (A-35); P14 a new Info dictionary not named in the trailer.

**A-37 · *Document Properties* edits** ✅ *T5, 2026-12-08*
**Steps** The dialog's cases.
**Expect** Title, author, subject, keywords, custom keys and the packet as text; one `EditMetadata` for one *OK*, none when nothing changed; a packet that does not parse refused in place; read-only documents' fields read-only and saying why. **If it fails** S2.
**Result** `tst_metadatadialog`, five cases: nothing changed accepts with **no command**; the title and the keywords make **one** `EditMetadataCommand` naming those two alone; custom keys -- one changed, one added, a blank row ignored -- reach it whole; the packet as text reaches it; **a packet that does not parse is refused in place** (OK stays open, the reason under the text, no command) and corrected goes through; a custom key named `Title` is refused in place by the command's own check; a disagreement shows both halves and starts the field empty, which left empty changes nothing; a document that may not be edited has no field, a read-only packet and table, and says why; a malformed packet is read-only in an editable dialog, its title still a field; no packet, none to type into. `tst_properties`: the shell hands the dialog the MODEL's metadata -- an unsaved title among it, gone after its undo -- and `editable`, and a document the backend will not edit read-only with a reason. **What it does not cover:** the dialog is never `exec()`d offscreen; *OK*'s button reaching `tryAccept` is M-01's.

**A-38 · Revert** ✅ *T5, 2026-12-08, headless; M-01 walks it*
**Steps** `file.revert` after ten mixed commands; on an untitled tab; on a file changed on disk; on one deleted.
**Expect** Asked first; afterwards every page 0 px against a fresh open, no undo, no recovery files, page and zoom kept; untitled: disabled; changed or gone: said **before** the question. Answering *No* changes nothing. **If it fails** S1.
**Result** `[metadataproduct][A-38]`, through the product and the engine: `assembly/refs-every-kind.pdf` after ten commands of five kinds (rotations, moves, a duplicate, a delete, two metadata edits) at 150 % on page 4: **No** changes nothing -- the same tab, dirty, ten steps, its recovery files; **Yes** -- a new tab in its place, clean, no undo, every recovery file of the old one gone, **every one of 12 pages 0 pixels from a fresh open's**, the zoom and the page kept. A file changed on disk: said in the question's text, before the question, and what is there now loaded (9 pages). A file deleted: refused by `error.revert.gone`, nothing asked, the tab as it was. `tst_properties`: `file.revert` registered, disabled offscreen where nobody can be asked (convention 16), and `canRevert` false for no document. **What it does not cover:** the message box itself, and an untitled tab's disabled state beyond `canRevert`'s rule -- M-01.

**A-39 · Hostile XMP** ✅ *T5, 2026-12-08*
**Steps** The malformed and entity fixtures; a 50 MB packet.
**Expect** Entities never expanded and no file read (a planted entity names a scratch file); malformed shown as malformed and **not rewritten** by an edit; bounded. **If it fails** S1.
**Result** `unit.xmp: a hostile packet is malformed, expands nothing and is never rewritten` -- the corpus's entity refused by `error.xmp.dtd`, nothing read of it, no edit; an entity naming a **scratch file that exists**: its text appears nowhere, and **the control** -- the same packet without its DOCTYPE -- reads its keyword, so the reader is not blind; not well formed, not XMP, UTF-32, invalid UTF-8, each by its key; **50 MB refused unread**, and a 7 MB packet read -- the case's whole run under 5 s; a control character refused by key. Saved (`unit.metadata: a malformed or hostile packet is never rewritten ...`): the malformed and the entity fixtures, a typed packet refused, a title edit saved -- the Info title written, **the packet byte for byte as it was**.

### 5.8 Flattening (T6)

**A-40 · The same picture** ✅ *T6, 2026-12-09, with its named differences* — §3.5
**Steps** The flatten raster suite over every `annots-*`, `flatten-*` and form fixture, both readings.
**Expect** §3.5's bar. **The control:** the matrix planted as `/Rect`'s translation alone fails on the rotated and offset fixtures. **If it fails** S1.
**Result** `render.flatten every annotated and form fixture flattened ...` -- 14 fixtures (every `annots-*` but the 900-page one, the `flatten-*` set, `forms-acroform.pdf`, `comments-many.pdf`), each flattened through the shipped backend *on screen* and *as printed*, saved and redrawn by PDFium against the page unflattened: **28 flattenings, 184 renders, 0 pixels differ outside the named**; `flatten-need-appearances.pdf` refused by name both times (A-42). **THE NAMED DIFFERENCES, each the engine's own (§3.5's rule; the plan's D8-11 amended):** PDFium draws a WIDGET's text with options of its own -- smoothed, colour-fringed, whatever the page's render flags say; with `NoSmoothText` the page's text goes aliased and the widget's does not -- so the same appearance as page content differs in its glyphs, **every differing pixel inside a widget's rectangle**: `flatten-fields.pdf` 1,531 and 4,317 pixels at 72 and 144 dpi, `forms-acroform.pdf` 1,883 and 5,271, `annots-on-pages.pdf` 171 … 188 and 491 … 527 per page; a FreeText's smoothed text in `annots-every-type.pdf` two levels at most, 574 and 1,750 (**0 with text smoothing off**); one appearance of `annots-no-ap.pdf`, 7 pixels a level apart at 144 dpi -- the engine composes the matrix in another order. Each bound is the case's own, so a new difference fails it. **Found by this case in T6's own code, each fixed before it passed:** the placement written to four decimals moved a slanted stamp's antialiasing by a level (now nine), and a `NoRotate` note on a turned page was baked turned with it (now turned back, ISO 32000-1 §12.5.3). **The controls:** the matrix planted as `/Rect`'s move alone, the `NoRotate` turn dropped and a state chosen without `/AS` each fail it (P1 … P3).

**A-41 · Who goes, who stays, and what is said** ✅ *T6, 2026-12-09*
**Steps** Flag by flag over `flatten-annots.pdf`, for each target set and a page range.
**Expect** Shown ones baked and gone with their pop-ups and replies, **the replies counted in the report**; hidden ones untouched unless asked; links left; pages outside the range untouched. **If it fails** S1.
**Result** `unit.flatten: who goes, who stays and what is said ...` -- `flatten-annots.pdf`, comments, each reading with and without *also remove hidden*, the label's layer-off annotation named as the view's hidden one: page 1 lists after exactly what the label says stays -- the link, the shown one with no appearance, and each not shown in that reading unless hidden ones go; the note's pop-up goes with it; **the report counts 2 replies whose words left**, 1 pop-up, 1 link, 1 left for want of an appearance, 3 hidden removed when asked; saved, the page's `/Annots` is the same list and its content one `Flatten` decoration. A page range of page 2 alone leaves pages 1 and 3 as they were, in the model and in the file. An unsaved highlight is baked from the appearance RawPage draws for it. Nothing to flatten: `error.flatten.nothing`, the hash unchanged. **The controls:** a pop-up left behind, replies not counted, a hidden one baked and a link flattened each fail it (P4 … P7).

**A-42 · Fields** ✅ *T6, 2026-12-09*
**Steps** `flatten-fields.pdf`, and a form whose `/NeedAppearances` is true.
**Expect** Each field with an appearance baked and removed from `/Fields` and `/CO`; one without, and the whole form when `/NeedAppearances` is true, **refused by name** with nothing changed; the signature field left. **If it fails** S1.
**Result** `unit.flatten: fields baked ...` -- `flatten-fields.pdf`, fields: the nine widgets with an appearance baked (the unchecked box by its `/Off` state, which `/AS` chooses), **`bare` -- no appearance -- left and named in the report**, the signature field left; saved, `/Fields` holds those two alone, the radio group gone with its two kids, `/CO` empty; **undone after the save, `/Fields`, `/CO` and the page's `/Annots` are the original's again** (the sink's ledger). `flatten-need-appearances.pdf`: refused whole by `error.flatten.needAppearances` naming `name`, the hash and the delta as they were. **Deviation from the case's text:** a field without an appearance is refused BY NAME and the rest baked -- the label's `refuse` beside `bake` on one form -- rather than the whole refused (the plan's D8-11 as built). **The controls:** a signature field flattened, `/NeedAppearances` ignored, the fields left in the form and an undo that keeps them out each fail it (P8 … P11).

**A-43 · Undo, replay, revert** ✅ *T6, 2026-12-09*
**Steps** `[serialize:FlattenContentCommand]`, `[revert:FlattenContentCommand]`, `reversibility`; a kill and a recovery.
**Expect** Undo brings back every annotation with its identity, thread and status; the hash restored; the replay equal. **If it fails** S1.
**Result** `[serialize:FlattenContentCommand]` -- options and key round-trip; six hostile lines refused by `Result`. `[revert:FlattenContentCommand]` -- undone, the model's hash restored and the delta empty, the note's replies naming it and its pop-up again; **replayed from its journal line on a fresh open, the same update byte for byte**; **recovered** -- a flatten, its undo and its redo journaled, the owner dropped as a kill drops it, replayed: 3 steps, the same hash and the same update; undone after a save, every page's `/Annots` the original's and no decoration left. `unit.reversibility of every registered command ...` sweeps `content.flatten` over every editable file -- **10,437 combinations over 148 editable files, 0 failures** (38 more than T5's, `content.flatten`'s). **The control:** a revert that leaves the decoration fails it (P12).

**A-44 · Shown is saved, and others can read it** ✅ *T6, 2026-12-09 here; `qpdf`'s half read from CI's log 2026-12-09 (run 48224282843)*
**Steps** `ctest -R "composition"` with a flatten through its dialog; `qpdf`'s log.
**Expect** 0 px between the screen and the saved file reopened; clean. **If it fails** S1.
**Result** `[flattenproduct][A-44]`, through the product: `flatten-annots.pdf` and `flatten-fields.pdf`, a flatten made through `FlattenDialog` -- handed by the window what its view's layers hide, the label's layer-off annotation among it -- one step in the journal; **every page as the screen shows it, 0 pixels from the saved file reopened in a tab of its own**. `tst_flattendialog`: the defaults, the current page as printed, a range as typed, each one command; a range that does not parse and nothing chosen refused in place. `save.flatten` registered and disabled offscreen. **`qpdf`:** the unit cases keep five flattened files in `written/` (`flatten-*.pdf`), which `ci.yml`'s A-31 step judges: **run 48224282843 on `7d1f62b`, all five *"No syntax or stream encoding errors found"*** (`flatten-annots-print.pdf`, `-print-hidden`, `-screen`, `-screen-hidden`, `flatten-fields.pdf`), in a step of 2,393 files, 0 failed, 51 inherited. **The controls:** the dialog and the window each dropping what the layers hide fail it (P13, P14).

### 5.9 Where the bytes are, and images (T7)

**A-45 · The audit adds up** ✅ *T7, 2026-12-09* — §3.4
**Steps** `ctest -R spaceaudit` over every corpus file, the malformed ones included.
**Expect** The sum equals the file's size **to the byte**, each time. **If it fails** S2.
**Result** `unit.spaceaudit every corpus file's categories sum to its size, on disk and as a copy would write it` -- **157 files, 2,361,340 bytes, every one to the byte**; 151 opened by the reader, the six it cannot open every byte their structure (`opened` false). No two objects' bytes overlap and none passes the end. **Both readings** (`RewriteSource::audit`): 150 sources audited as a save would write them and as a plain copy -- each to the byte, and **no plain copy holds a superseded or unreachable byte**; not copied, each by key: `merge-not-a-pdf.pdf`, the five encrypted files, `truncated-mid-stream.pdf` (`error.pdf.writeNoRoot`). The sum is the audit's BY CONSTRUCTION -- what no object claims is the file's structure -- so this case says the audit ran on every file and A-46 says where the bytes went. **The control:** an image planted as *other* leaves this case green and fails A-46 (P1, P1b), as the case's text intended. **What it does not cover:** an encrypted file's object streams, whose bytes are its structure.

**A-46 · Each byte where it belongs** ✅ *T7, 2026-12-09*
**Steps** `dead-weight.pdf`, `objstm-xrefstream.pdf`, `incremental-3gen.pdf` against their labels.
**Expect** Each category equal; superseded revisions and unreachable objects counted as such. **The control:** one image planted as *other* fails the label and not the sum — which is why both cases exist. **If it fails** S2.
**Result** Four `unit.spaceaudit` cases. **`dead-weight.pdf` against its label, exact on the first run:** all **16 categories**' bytes, and **all 53 objects** -- each one's number, offset, length and category, in the file's order, the three definitions of the twice-reworded note among them (two *superseded*, the newest *annotations*). **The two older files have no label** (`make-ordinary.py` wrote none), so the oracle is this suite's own reading of their TEXT, sharing nothing with the audit's parser: `incremental-3gen.pdf`'s **4 earlier definitions, 841 bytes, are exactly the audit's *superseded***, nothing *unreachable*, every object at its text's offset and length; in `objstm-xrefstream.pdf` the objects the table packs are exactly the ones the audit shares out, **each object stream's shares sum to its own length**, the cross-reference stream's bytes are structure, nothing superseded or unreachable. **Deviation:** D8-13's last category, *superseded and unreachable*, is two here, as the label writes it (`core/doc/SpaceAudit.h`). **The controls:** an image planted as *other* (P1) fails the label and leaves A-45 green (P1b); an object stream's remainder not shared out (P2) fails the packed file's case and not the sum; an earlier revision counted as current (P3) fails it; **an ICC profile not followed through a DIRECT `[/ICCBased n 0 R]` stayed green at first** -- the corpus names its 2 reached profiles only through arrays that are objects of their own -- **so a fourth case was added**, `unit.spaceaudit every ICC profile the corpus holds is a colour profile ...`, holding every profile the corpus reaches and one made with its array direct, and P4 fails it.

**A-47 · Each image treated as its label says** ✅ *T7, 2026-12-09*
**Steps** `ctest -R optimize` over `images-every-kind.pdf` with each profile.
**Expect** Downsampled, recompressed, or left and **listed with its reason**, as labelled; the image drawn small and then full-page kept at the large size's resolution; masks matching their image; **none larger than it was**. **If it fails** S1 for a picture damaged; S2 otherwise.
**Result** `unit.optimize every image of images-every-kind is written, kept or left as its label says, under each profile`, against the LABEL's treatment and largest drawn size. **The two the label leaves are left and listed by why under every profile**, their bytes unchanged: `ColourKey` (`colourKey`) and `Separation` (`colourSpace Separation`). **Every other is written or kept, by one report line, and never larger:** *Lossless* writes 6 -- the Flate images with a predictor (`FlateRgb` 57,998 → 10,200 bytes), the Group 3 mixed one and the stencil in Group 4 -- keeps `Group4` (no smaller), and leaves the three JPEGs and the JPEG 2000 with no line, there being nothing lossless to do; *Standard* writes 10, *Smallest* 10. **Resampled exactly where the label's largest size is above the threshold, at the size the target gives:** the JPEGs drawn at 360 ppi to 100 × 75 and 64 × 48, `Group4` and `Group3Mixed` at 600 to 200 × 150 and 133 × 100, `Masked` at 180 only under *Smallest* (64 × 48) -- **its soft mask the same size every time** -- and **`FlateRgb`, small on page 1 and full width on page 3, kept at 240 × 180** (36 ppi). The stencil stays a stencil. **Found by this case, and the pass changed:** the palette image at 360 ppi was KEPT under *Standard* -- expanded to RGB to resample, it was larger than its 315 bytes -- so a resampled Indexed image is now also offered as Indexed, its indices by the nearest sample: 315 → 124 bytes (D8-14 as built). **The controls:** the first placement taken for the largest (P5), the masks not following (P6), an image written though larger (P7), a Separation image treated as grey (P8), a colour-key image not left (P9) and the threshold ignored (P21) each fail it.

**A-48 · And it still looks like itself** ✅ *T7, 2026-12-09* — §3.4
**Steps** Every page of every editable file, each profile, against the source.
**Expect** §3.4's bars, the worst page and its figure printed. **If it fails** S1.
**Result** `render.optimize every page of every copy under each profile meets its bar, and the sizes fall in order` -- every file the shipped backend opens copied through `rewriteSource` under each profile, packed: **145 files (32 holding images), 435 copies, 3,180 renders at 96 dpi, 0 failures.** *Lossless*: **0 differing pixels on every page**, and no copy more than 1 KB over Stage 7's Save As rewrite of its file. *Standard* and *Smallest*: every page inside its bar, **the worst a mean of 0.32 and 0.55 levels** (`export/images-every-kind.pdf` page 3), 0.0017 % of pixels more than 32 off at most; **every page that draws no image the copy wrote, 0 pixels**. **On all 32 files that hold an image, *Smallest* ≤ *Standard* ≤ *Lossless* ≤ the file.** **Found by this case, and the encoder changed:** at first `ordinary/image-dct-rgb.pdf`'s page failed *Standard* and *Smallest* -- a mean of 1.76 inside the bar, but **5.0 % of its pixels more than 32 off** against 1 %: a checker and a hard colour edge, 96 × 72 samples drawn at 16 ppi, lost their colour to libjpeg's default 4:2:0 chroma. JPEG is now written 4:4:4 (D8-14 as built), and the page is inside. **The control:** the chroma halved again fails it on that page (P20). **What it does not cover:** a file over 200 pages drawn at every ninth page; which pages draw a written image is the walker's answer, its first 256 placements; the corpus's images are generated, not scanned.

**A-49 · The two encoders** ✅ *T7, 2026-12-09*
**Steps** Group 4: random, blank, one-pixel-wide and the corpus's images through our encoder and Stage 2's decoder, and through **libtiff's** decoder; JPEG: read back by libjpeg-turbo and by PDFium.
**Expect** Group 4 exact by both; JPEG's size, components and quality as asked. **If it fails** S1.
**Result** **Group 4:** `unit.optimize the Group 4 encoder round-trips exactly through Stage 2's decoder and libtiff's` -- **43 bitmaps** (eight sizes from 1 × 1 and 1 pixel wide to 3,000 wide, past the 2,560 make-up, each as noise, all white, all black, a checker and long runs with specks; and the corpus's three one-bit images), **each under `/BlackIs1` false and true, exact by both decoders** -- libtiff's own fax decoder reading a one-strip TIFF around the stream (white is zero there, so its bits are ours inverted under `false`). Pixels are compared, not padding: Stage 2's decoder writes the bits past a row's last pixel white. **JPEG:** `unit.optimize the JPEG encoder writes the size, components and quality asked ...` -- 1, 3 and 4 components at 30, 60, 80 and 95: libjpeg-turbo reads back the size and components asked, no Adobe marker on CMYK, **the quality asked read from the luminance table's own values** (T.81 Annex K's table, scaled), the error under 12 levels and not growing with quality. **PDFium:** `render.optimize PDFium decodes every JPEG and Group 4 image the optimizer wrote as our own decoders do` -- the images `images-every-kind.pdf`'s *Standard* and *Smallest* copies wrote, each handed to the engine alone (`PdfiumDocument::imagePixels`): **10 JPEG and 4 Group 4**, the Group 4 ones pixel for pixel, the grey JPEGs within 2 levels of libjpeg-turbo's; the colour ones are drawn on their pages in A-48. **The controls:** two vertical codes swapped (P10) and the quality ignored (P11) each fail it.

**A-50 · JBIG2, and CCITT with `K > 0`** ✅ *T7, 2026-12-09* — **Stage 2's I-06, closed**
**Steps** `image-jbig2.pdf` and the `K > 0` image through the optimizer.
**Expect** JBIG2 decoded by the engine, its pixels equal to its twin's, **left as it is when Group 4 is larger**; `K > 0` decoded by our filter to the labelled pixels. Stage 2's I-06 closed in its own log with this result. **If it fails** S2.
**Result** **`K > 0`:** `unit.optimize a K > 0 image decodes to its label's samples ...` -- `Group3Mixed` decodes to the label's SHA-256, and *Lossless* writes it in Group 4 (4,114 → 2,820 bytes) holding exactly those samples. **JBIG2, by the engine:** `render.optimize JBIG2 is decoded by the engine to its twin's pixels ...` -- both JBIG2 streams and their Group 4 twin, each handed to PDFium alone: **0 pixels differ from the twin's samples, 400 × 300 each**; through the shipped backend's *Standard* copy **the MMR one is written in Group 4 (2,876 → 2,820 bytes) and the arithmetic one is KEPT, its 322 bytes beating Group 4's 2,820**, and all three pages draw as the source's at 72 and 144 dpi, 0 pixels. **Headless** (`unit.optimize a JBIG2 image is left without an engine ...`): with no engine both are left, `notDecoded`; with a stand-in that checks it was handed a one-page file holding the JBIG2 stream byte for byte and answers the twin's pixels, the same two outcomes, the written one decoding to the twin's samples. **Stage 2's I-06 is closed in its own log** (`Stage2-Rendering-Testing-Guide.md` §8). **The control:** the engine's grey read inverted (P12) fails it.

**A-51 · Each thing discarded, and nothing beside it** ✅ *T7, 2026-12-09; the dialog's words T9, 2026-12-10 (A-59)*
**Steps** `dead-weight.pdf`, one box at a time.
**Expect** That category absent from the output — searched for in its decoded objects — and **every other category equal in value**; every page 0 px unless the box names something drawn; no reference dangling; the dialog's words say this is not sanitizing. **If it fails** S1.
**Result** `unit.optimize each discard of dead-weight takes its own and nothing beside it ...` -- **each of the 11 boxes alone**: every object the label lists for it reached by nothing in the copy (for private data, `/PieceInfo` gone from the catalog and page 1; for metadata, no `/Info` in the trailer either); **what the copy reaches is EXACTLY what the source reaches with those objects taken away** -- this suite's own walk -- and **every object in it is its source's or NARROWER** (a dictionary's entries a subset, an array's items a subsequence, a stream's bytes equal); **no reference dangles**; the category the audit gives the box -- form fields, scripts, thumbnails, metadata, attachments, structure -- **0 bytes** in the copy; a line said. **The clean-up** (`... re-encodes the wasteful streams, balances the page tree ...`): the ASCII85-over-LZW image and the ASCIIHex content now Flate, decoding to the same bytes; the five-deep tree one node holding the five pages in order, each reading its boxes and turn as before, the old nodes dropped, the depth said (5); no superseded or unreachable byte. **Every page 0 px** (`render.optimize a discard that names nothing drawn ...`) at 72 and 144 dpi after each of the 8 boxes that name nothing drawn, with the clean-up. **Over the corpus** (`... every discard at once, every profile ...`): **450 copies, each verified, every page reading its boxes, turn and resources through whatever tree the clean-up left**, each kept in `written/` for `qpdf` (`optimize-<profile>-...`). **The controls:** a link's JavaScript left (P13), links taken with comments (P14), the Info dictionary kept by the pass (P15) or by the writer (P19), inherited attributes not put on a page (P16) each fail it; **a codec after a wasteful layer dropped (P18) stayed green at first** -- no corpus stream has an ASCII or LZW layer in front of an image codec -- **so a case was added** (`... undoes a wasteful layer before an image codec and keeps the codec`: a JPEG behind ASCIIHex comes out Flate then DCT, the JPEG's bytes as they were), and P18 fails it. **Not covered: the dialog's words** -- there is no dialog before T9, whose case carries them.

### 5.10 Fonts (T8) — Q3 ✅

**A-52 · No glyph lost** ✅ *T8, 2026-12-09*
**Steps** Every editable corpus file subset; every page at 72 and 144 dpi.
**Expect** **0 differing pixels on every page**, `fonts-unused.pdf`'s three hidden glyphs drawn; each font smaller and re-read by HarfBuzz and by PDFium; text extracted as before. **The control:** the walk of appearances planted out loses exactly the glyph hidden there. **If it fails** S1.
**Result** `ctest -R "unit.fonts|render.fonts"`. **The programs** (`unit.`): each of `fonts-unused.pdf`'s five faces -- TrueType, Type1C, CIDFontType2, CIDFontType0C, and the form's -- cut by HarfBuzz to its label's twelve glyphs draws EXACTLY those and `.notdef`, at their own numbers, and nothing else; each re-read by HarfBuzz, each smaller (stored, the four cut faces 3,863 → 743, 2,977 → 689, 3,867 → 754 and 2,023 → 647 bytes); the TrueType face's cmap reaching every glyph it did, the Type1C's names and the CID-keyed CFF's CIDs too. **The copy:** the four faces cut to exactly their label's glyphs -- the pattern's, the appearance's and the form's among them -- the subset tag on `/BaseFont`, the descendant and `/FontName` alike, `/ToUnicode` unchanged, the copy verified by its own pipeline; the form's font whole (A-53). **And a case the corpus cannot give:** the CID-keyed CFF with its charset moved to start at CID 1001, every code reaching the glyph its charset names, not the glyph its CID numbers -- added when plant P13 (the CID taken for the glyph) stayed green over the corpus, whose CIDs ARE its glyphs. **Every page** (`render.`): 145 corpus files copied through the shipped backend with fonts subset and nothing else; **20 fonts cut**, two kept whole (the form's, a Type 3); every page of the 13 files with a font cut drawn against its source at 72 and 144 dpi -- **92 renders, 0 differing pixels**. **The control, P1:** the walk of annotation appearances planted out -- each face lost EXACTLY the glyph hidden in its stamp's appearance, *"missing 25"*, *"84"*, *"151"*, *"199"*, the form's font unmoved, and the engine sweep failed on those pages. **Found on the way**, and fixed before any result: `ordinary/latin-embedded.pdf`'s font was kept whole because its space, code 32, reaches no glyph -- seven capitals and no space glyph; a TrueType code no way reaches draws `.notdef` in every reader, which is kept, so it no longer keeps a font whole (a Type1C name the font lacks still does: a reader may find the glyph by the name's Unicode). **What it does not cover** (convention 19): a real producer's font -- the corpus's are generated, the block face 200 rectilinear glyphs with no hint, no composite glyph and no shared CFF subroutine (`corpus/PROVENANCE.md`); a file of more than 200 pages is drawn at every ninth page.

**A-53 · Fonts that must stay whole do** ✅ *T8, 2026-12-09*
**Steps** A font named by `/DR`, one by a widget's `/DA`, a Type 3 font, one HarfBuzz refuses, one already subset.
**Expect** Byte-identical programs, each listed with its reason. **If it fails** S1.
**Result** `unit.fonts what must stay whole ...` and the face sweep, every program the copy's as the source's and each font's `optimize.fontKept` naming why: **`form`** -- `fonts-unused.pdf`'s fifth face, which `/AcroForm /DR` holds and the widget's `/DA` names; and with the form's `/DR` taken out, the same font still `form`, found through the widget's appearance's resources by the name its `/DA` gives -- **the control: with neither `/DR` nor the `/DA`, it is cut**. **`type3`** -- `export/operators.pdf`'s. **`refused`** -- a face's program made bytes HarfBuzz will not read, the other three faces cut all the same. **`notSmaller`** -- a copy subset a second time: every program byte-identical with the first. **`incomplete`** -- a page whose content does not decode: no font cut, each listed (D8-6(a)). **Controls P2, P3, P4, P7, P14** -- nothing taken for typed in, the appearance's resources not searched, a Type 3 not listed, a cut written though no smaller, fonts cut on a page not read whole -- each fails it.

**A-54 · Unembedding by name and by width** ✅ *T8, 2026-12-09*
**Steps** `fonts-standard.pdf`.
**Expect** Only the font with a standard name **and** that face's widths loses its program; the wrong-width one keeps it. **If it fails** S1.
**Result** `unit.fonts a standard name loses its program ...`, against the label's verdicts: the `Helvetica` with Helvetica's widths loses its `/FontFile2` (`optimize.fontUnembedded Helvetica`); the `Helvetica` with other widths keeps its program byte for byte (`optimize.fontStandardKept Helvetica widths`); `RawPageCorpusHelv`, Helvetica's widths under another name, is not considered; the font not embedded is not touched. **The control:** not asked, nothing is taken. **Controls P8, P9** -- the widths not compared, the name not asked -- each fails it. **What it does not cover:** every standard face but Helvetica and the Couriers keeps its program (`metrics`): their widths are not held here (D8-15(h)); and no built-in profile unembeds (D8-15(b)).

**A-55 · Embedding, when the face allows it** ✅ *T8, 2026-12-09, the stand-in's half; used at T11*
**Steps** `font-not-embedded.pdf`; a stand-in for the callback that hands `pdf/ops/` a face's bytes (plan §5.1), answering a face whose `fsType` forbids embedding, one whose advances differ, and none.
**Expect** Allowed and matching: embedded, subset, drawn within `golden/README.md`'s thresholds; each other: **refused by name, nothing embedded**. **If it fails** S1 for a forbidden face embedded.
**Result** `unit.fonts a face is embedded only where ...` and `render.fonts a face the pass embeds ...`. **The document:** `font-not-embedded.pdf` showing capitals and digits (its own words are lowercase, which the stand-in's face -- the corpus's block face -- does not have), its serif font's widths made the face's 600. **Allowed and matching:** the serif font embedded (`optimize.fontEmbedded`), asked for as `RawPageAbsentSerif`, serif, its subset tag dropped; the program written drawing exactly the glyphs shown; **drawn 0 differing pixels from the WHOLE face embedded by hand, at 72 and 144 dpi** -- stricter than the golden thresholds -- and differently from the substitute it replaced. The sans font, whose widths are not the face's, **refused by name, `widths`**, nothing embedded. **`fsType` 2 (restricted): both refused, `fsType`**; `0x0100` (no subsetting): refused; **the control, `0x0008` (editable): embedded**. **No face, and no source at all: both `none`.** **Controls P10, P11** -- `fsType` not read, advances not compared -- each fails it. **What it does not cover** (convention 19): a face `platform::IFontResolver` chose -- the backend lends no face source before T11, which asks; a composite font, or one with no descriptor -- refused `kind` (D8-15(i)).

**A-56 · Subset text is still text** ✅ *T8, 2026-12-09*
**Steps** Search, selection and copy over subset copies, against the source's.
**Expect** Equal, page by page. **If it fails** S1.
**Result** `render.fonts every page of every subset copy ...`: every page of the 13 files whose fonts were cut (23 pages) read back through the backend's extractor, **every character equal to the source's** -- its code point, box, origin, angle, size and flags, and its font by name (the subset tag aside), flags and weight. **Control P17** -- `/ToUnicode` dropped from a cut font -- fails it. **What it does not cover** (convention 19): search, selection and copy are not driven; each is computed from the page's text model (`core/text/`), so a model equal character by character gives equal answers -- that is the claim, and its bound.

### 5.11 The optimizer, as a person meets it (T9)

**A-57 · The estimate is the result** ✅ *T9, 2026-12-10* — §3.4
**Steps** Each profile over ten files: the figure shown, then the file written; then an option changed.
**Expect** Equal **to the byte**; after the change the figure is marked stale and *Save* runs again. **If it fails** S2.
**Result** `unit.rewriter the estimate is the file a save of it writes, to the byte, under every profile` -- ten files (every kind of picture, the fonts to cut, dead-weight, JBIG2 with no engine, a DCT page, references of every kind, fields, transparency, metadata, plain text), each with an unsaved rotation, under *Lossless*, *Standard* and *Smallest*, plain and linearized: **60 estimates, each written by `CopyRunner::commit`, each file its estimate's size AND its SHA-256**; each estimate's audit summing to its size; each copy holding the unsaved rotation and opening through its own table; nothing written before the commit. **Stale** (`... is not written for other options ...`): one JPEG quality changed and the estimate refused by `error.rewrite.staleEstimate`, nothing written; the own-file and another-tab refusals as A-28's; a verify that fails in memory refused before any file; `put` refuses a temporary path that exists and leaves it. Through the dialog (`tst_optimizerdialog`): a field changed after the figure marks it stale and says so, *Save* then carries no estimate, and changed back it is fresh again. **Through the product** (`[optimizeproduct][A-59]`): *Smallest* estimated by the window's own runner on `images-every-kind.pdf` and saved -- **the file the estimate's bytes, byte for byte**. **Controls** (T9's seventeen, all red; P1 … P17): `put` writing other bytes (P1), and with its read-back skipped too (P2); a stale estimate committed (P3); the estimate's audit not read (P15); **the window making the copy again instead of writing the estimate (P17) stayed green at first** -- the pipeline is deterministic, so the bytes made again were the estimate's -- **so the product case now edits the document between the estimate and the save**, and the file must not hold that edit. **What it does not cover** (convention 19): a stale estimate's second copy is `start`'s, A-24's; the engine's JBIG2 decoder is in the product case only.

**A-58 · Profiles** ✅ *T9, 2026-12-10*
**Steps** Save, rename, choose, delete; a second process.
**Expect** Every option round-trips; a case's profile root is a scratch directory; `documents/optimizeProfile` names the one *Reduce Size* uses. **If it fails** S2.
**Result** `tst_optimizeprofile`, six cases: the three built-ins are `OptimizeOptions`' own, packed and renumbered, discarding and embedding nothing; **every option round-trips through JSON as text** -- a profile unlike any built-in in every part, the three built-ins, each discard alone; **14 spoilings each refused by `error.optimize.badProfile` naming its field** (a key missing or unknown, a flag no bool, a target past either bound, a threshold below its target, a quality past 100 or fractional, JPEG for one-bit images, embedding asked for, a discard nobody knows), the unspoiled spec read as the control; the store's kind: saved, renamed, read by a fresh store over the root, a name starting with `:` refused saved and renamed (other kinds as before), such a file on disk counted damaged, deleted; the setting: `:smallest` a built-in, a person's name theirs, a name gone, a spec that does not read, `:medium` and nothing each *Standard* with `fellBack`; the three keys' defaults and a real INI (`targetPdfVersion=1.6`). **A second process:** `tst_profilestore`'s restart probe (`RunProfileRestart.cmake`) now writes an optimizer profile and a second process reads it back, every option. The dialog (`tst_optimizerdialog`): a profile saved from its fields through the manager, a built-in chosen, the person's chosen again -- every field back -- and *Save* naming it; one that does not read refused in place by its field. **Through the product:** *Reduce Size* writes `:lossless` when the setting names it, and the dialog's choice sets the setting (`:smallest`). Every case's root is a scratch directory.

**A-59 · The dialog and *Reduce Size*** ✅ *T9, 2026-12-10, headless; M-02 and M-03 walk it* *(Q1 ✅)*
**Steps** The UI cases, with a document holding unsaved changes.
**Expect** The audit shown per category before and after; progress and cancel; the copy holds the unsaved changes; **A-28's bar through the surface**; the bar offers the new file; with nobody to ask, disabled or refused by key. **If it fails** S1 for A-28's bar.
**Result** **The dialog** (`tst_optimizerdialog`, six cases, a fake runner): it opens on the profile the setting names with the version and *Fast Web View* given; asks for the audit at once and shows it per category and in total, in the catalog's words; while a run goes, *Save* and *Estimate* are off and *Stop* cancels; the estimate's column beside the audit; every field reaches the options; a threshold below its target refused in place with nothing asked of the runner; closed while a run goes, the run is cancelled and a late answer changes nothing. **A-51's words:** the sentence that discarding is not sanitizing is shown beside the boxes, from the catalog. **Through the product** (`[optimizeproduct][A-59]`, two cases, the shipped backend): `images-every-kind.pdf` with an unsaved rotation, the window's own runner auditing and estimating, *Save* answered by the case: **the tab's path, dirty state, undo position and history, and its file's SHA-256 unchanged** (A-28's bar); the copy linearized; the `CopyWritten` bar named the file and its button opened it in a new tab. *Reduce Size* on `dead-weight.pdf` (unsaved): the setting's profile with no dialog, smaller than the file, the tab unchanged; a name no profile carries -- *Standard*, and the status bar names it; cancelled at once -- no file and no temporary file; aimed at its own file -- refused, nothing written. **Nobody to ask:** `save.optimize` disabled offscreen, `save.reduceSize` disabled with no file's name to be had and enabled with one, both off while a copy runs. **A-27's last part, a later `Ctrl+S` on a linearized copy:** a rotation saved in the copy's tab APPENDED -- the copy's bytes first, unchanged -- and the product reopened it. **Controls:** a changed field not marking the figure stale (P4), *Save* handing back a stale estimate (P5), *Save* enabled while a run goes (P6), a fall-back not said (P12), no bar (P13), the chosen profile not written to the setting (P14) -- each red; **the window not naming the files other tabs hold (P16) stayed green at first**, nothing aiming a copy at one through the window, **so the *Reduce Size* case now aims at a second tab's file**: refused, the file unchanged, the status bar naming it. **What it does not cover** (convention 19): the dialog is never `exec()`d -- its *Estimate* and *Save* are called, and the choice handed to `saveOptimizedCopy`, which the action reaches; the file dialog is the case's answer; the progress window's look -- M-03.

**A-60 · 200 MB** ✅ *T9, 2026-12-10, after I-23's fix* — §3.8
**Steps** `make-scan.py`'s file through the shipped runner (`[run-serial]`), once on each push to this stage's close, not on every run.
**Expect** §3.8's bounds, each printed. **If it fails** S2.
**Result** `ui.composition` *"A-60: a 200 MB scan ..."* -- HIDDEN (`[.][A-60][run-serial]`), run by hand with `RAWPAGE_A60_SCAN` naming `tests\manual\M-03\scan-200.pdf` (62 pages, 193.3 MB, JPEG at 92), *Standard* through the window's own runner: **estimate 13.3 s** (bound 300); **live-heap peak 937 MB**, 468 MB before the run (bound 1,024); **the longest gap between two turns of the UI thread's loop 21 ms** (bound 100); **cancel to stopped 90 ms** (bound 1,000), two seconds into the image pass; the estimate 27,615,854 bytes and the file written the same; no temporary file. **Its first run failed the heap's bound -- 1,348 MB -- and raised I-23**; the 90 ms cancel is the pass's own stop, added for this case (before it a cancel waited for the whole image pass, unmeasured); **its control, P7 -- the stop never asked -- is red**. **What it does not cover** (convention 19): a real scan (P-7, M-03); the heap is sampled every 100 ms from a thread of the case's own, so a shorter peak can be missed; the dialog's audit of the same file, which reads a plain copy (two buffers of the file's size), is not bounded here.

### 5.12 Checking conformance (T10)

**A-61 · Every rule has been seen to fire, alone** ✅ *T10, 2026-12-10* — §3.6
**Steps** `ctest -R conformance` over the `bad-<rule>` set; a case that walks `ConformanceRules.def`.
**Expect** Each rule on its file, object and page, **and no other**; **a rule with no bad file fails the walk**. **If it fails** S2.
**Result** `unit.conformance every rule of the table fires on its own bad file ...`: **all 43 rules** (**45 since T11**: I-25 added `jpx` and `xmpSchema`, each with its bad file, each firing alone on its first run; **50 since I-26**: `pageTree`, `optionalContentConfig`, `pageResources`, `fontGlyphs` and `fieldAppearance`, the same, and veraPDF fails each of the five bad files for exactly its clause; and `[A-61]` in `tst_conformancecopy` holds I-25's third reading -- Hide, SetState and NoOp forbidden in every part, the moves a reader makes admitted), each `corpus/export/conform/bad-<id>.pdf` checked as its label's target -- the rule's set of rules found is exactly `{id}`, a violation of it on the label's object and page, its key `conformance.rule.<id>` and a clause; and the walk goes both ways: every row has a file, every `bad-` file a row. **It passed on its first run** -- the labels are the generator's (the object it put the fault in), never read back from the checker, and `exportcheck.py` holds each to the bytes (A-14). Beside it (`[A-61]`): the table whole (ids distinct, keys spelled from them, a clause for every part a row names; `fontNotEmbedded`'s four clauses); **a font shown only in render mode 3 is not one that must be embedded, and the same font drawn once is** (convention 22's other half, TinyPdf-built); an operator nobody defines found **inside `BX`/`EX`**, where the parser's own notes leave it out; 250 pages of device colour list 200 and count 50 as omitted. **What it does not cover** (convention 19): a rule's truth -- that is veraPDF's (A-63); PDF/X against anything but our reading (P-5).

**Controls** (T10's eighteen, P1 ... P17 and P4b): **every one red but P4, which stayed green**: P1 a font counted as drawn whatever its render mode; P2 unknown operators never captured; P3 the identification reported beside a missing packet; P4 every object's page the first; P5 no image box; P6 no cap a rule; P7 part 2's identification taking part 1; P8 the widths' slack a thousand units; P9 a page's group not read as a transparency group; P10 a row's box dropped; P11 a chosen target not said to the window; P12 the window showing page 1 for every row; P13 the agreement never WRONG; P14 `exportcheck.py`'s identical-twin check gone; P15 a rule row with no bad file; P16 every report claimed. **P4 stayed green** because every bad file is one page and the product case's violations are annotations, whose page the checker knows directly -- no case met a page that came from the reach walk -- **so the case *a violation's page is the first page whose own dictionary reaches its object* was added** (three pages: a font on page 3 alone, an image on pages 2 and 3, a link on page 1 POINTING at page 3): P4 again (P4b) is red there, and P17 -- a page's walk let through another page, the link's destination -- red too. 18 plants, 17 caught on their first run.

**A-62 · The good files are good, and what is not checked is said** ✅ *T10, 2026-12-10*
**Steps** The `good-*` set; the report over any file.
**Expect** 0 violations; the report lists what we do not check as *not checked*. **If it fails** S2.
**Result** `unit.conformance each good file has no violation at its own target ...`: the five `good-*` files, each **0 violations at its own target and `claimed`**, not repaired; every OTHER target refuses it and it claims none of them; each report's *not checked* list is exactly the table's UNCHECKED rows for its target, each with a clause and a `conformance.unchecked.` key, never empty. `good-a1b.pdf` checked as 2b and 3b breaks **only** `identification`; `good-a2b.pdf` checked as 1b breaks exactly what part 1 forbids -- object streams, the blend mode, constant alpha, the page's transparency group -- and its identification. Refused by name: an encrypted file (`error.pdf.encrypted`, the reader's own refusal passed through) and bytes that are no PDF (`error.conformance.unreadable`).

**A-63 · Agreement with veraPDF** ✅ *T10, 2026-12-10; veraPDF's verdicts read from the push's log, run 48481642289* — §3.6
**Steps** veraPDF over every fixture and editable corpus file at 1b, 2b and 3b in CI; our verdicts beside its.
**Expect** **0** files it fails and we pass; each of the other kind listed and settled. **If it fails** S1.
**Our half** `unit.conformance every corpus file is checked at every target ...`: **192 of the corpus's 200 files checked**, 8 refused -- the five encrypted ones by `error.pdf.encrypted`, and three with no page tree a walk can follow, each named by the case (`malformed/objstm-corrupt.pdf`, `malformed/truncated-mid-stream.pdf`: `error.pdf.noPageTree`; `assembly/merge-not-a-pdf.pdf`: unreadable); **what passes is exactly `good-a1b` at 1b, `good-a2b` at 2b and `good-a3b` at 3b**. The 600 verdicts (file, level, pass/fail/refused, the rules found) are written to `written/conformance-verdicts.tsv`. **The comparison** is `tests/gates/check-verapdf.py --agreement`, in `ci.yml`'s veraPDF step after A-16's controls: one veraPDF run a level over every listed file; **a file we pass and veraPDF does not FAILS the step**, one we fail and it passes is listed with our rules. Its controls, three `gates.judges.verapdf_agreement_*` cases on the stand-in that reads the controls' bytes: a file ours fails and the judge passes is listed and the run passes; a file ours passes and the judge does not stops it; no verdicts is a failure. **veraPDF's half, read from the push's log** (run 48481642289 on `9fe83db`, veraPDF 1.30.4, after A-16's six controls rejected): *"agreement PDF/A-1b: 200 files -- both pass 1, both fail 199"*, the same for 2b and 3b, and *"600 verdicts compared; veraPDF fails and ours passes: 0; ours fails and veraPDF passes: 0"* -- **no WRONG line and no stricter line, so nothing is left to settle before T11**. **T11's push** (run 48556631597): 606 verdicts, no WRONG line, **one stricter line, `bad-jpx.pdf` at 1b** -- veraPDF 1.30.4 passes JPEG 2000 in part 1. **Settled 2026-12-11 (I-26): kept stricter.** Part 1 is PDF 1.4's, whose filters have no JPXDecode, so a part-1 reader need not decode the image; the cost is a copy refused where veraPDF would pass it, never one claimed where it would not. After I-26's fix, on this machine: 621 verdicts, the same one line. The one file passed at each level is the same file on both sides, `good-a<n>b.pdf` at its own; every bad file, `bad-objectStreams.pdf` at 1b with them, and the 8 we refuse, veraPDF does not pass either. **What it does not cover** (convention 19): the comparison is of a FILE's verdict, not of its rules -- veraPDF failing a bad file says it fails, not that it fails for the rule we name -- so a rule of ours that misreads a file veraPDF fails for another reason is not seen here; and PDF/X is compared with nothing (P-5).

**A-64 · A violation leads to its place** ✅ *T10, 2026-12-10*
**Steps** The report dialog's cases.
**Expect** Choosing a row shows its page, and its box where it has one; the report copies as text; the five targets offered, `documents/conformanceTarget` first. **If it fails** S3.
**Result** `tst_conformancedialog`, five cases, a fake runner: the dialog opens on the target it is given, asks for the check at once and says so, *Check Again* off meanwhile; the five targets in order; each violation a row -- the rule's words, the detail, the clause, the page counted from 1 or *Document*, the object or *The file* -- and *and 7 more* for an omitted rule; the verdict counts the omitted and never says *conforms*; *not checked* listed; the PDF/X sentence on PDF/X alone. **A row chosen asks for its page and its box** (an annotation's rectangle), a page's row its page alone, a row of the file or an omitted rule nothing. Another target shows its report at once, with no second check, and is said to the window. *Copy Report* puts every row's clause and detail and every requirement not checked on the clipboard, read back. A refused check is said in place, *Check Again* asks again, an answer's refusal (an encrypted document) is said, and an answer after the dialog closed reaches nothing. **Through the product** (`[conformanceproduct]`, the shipped composition): `save.checkConformance` disabled with no document and enabled offscreen with one; `bad-annotationFlags.pdf` with an UNSAVED page duplicate, `documents/conformanceTarget` set to `a1b`: the report opens on PDF/A-1b, the window's own runner checks **the document as a save would write it** -- `annotationFlags` alone, on page 1 AND page 2, the second only the unsaved duplicate has; choosing the page-2 row takes the document's view from page 1 to page 2; choosing X-4 writes the setting; the file's SHA-256, the undo history and the unsaved state unchanged; asked again, one report. Box geometry from the checker (`[A-64]` in `tst_conformance`): an image's box where `DRAW_JPEG` draws it, an annotation's its `/Rect`, the file's own fault none. **What it does not cover** (convention 19): the table at 150 % and the reveal's look -- nobody's case: the table is text and `revealPageRect` is Stage 5's.

### 5.13 A conforming copy (T11) — Q4 ✅

**A-65 · Every claim validates** ✅ *T11, 2026-12-10: our half ✅; **its push's veraPDF half FAILED, 31 false claims -- I-26 (S1)**; fixed 2026-12-11, veraPDF on this machine 482 of 482; **CI run 48633218652, the fix's push, 482 of 482, 2026-12-11*** — §3.6
**Steps** Every editable corpus file to 1b, 2b and 3b; veraPDF over **every file that carries an identifier**.
**Expect** **All pass.** How many of the corpus reached each level is printed, with the reasons of those that did not. **If it fails** S1.
**Our half** `unit.conformancecopy every corpus file to 1b 2b and 3b claims exactly when its own file conforms`: every corpus file through `DocumentRewriter` with a conformance target, NO ENGINE -- a stand-in lends the faces (this machine's Arial, Times New Roman and Courier New; Linux's Liberation faces in CI, `fonts-liberation` added to the job) and a grey picture with a line of text for a flattened page, so what veraPDF judges of a flattened page is its STRUCTURE (the picture, the invisible font, its `/ToUnicode`); the engine's pictures are A-67's. **Of 192 files (8 refused by name, as T10's), 148 claim 1b, 165 claim 2b and 165 claim 3b.** Every claimed copy's own file conforms and claims; every unclaimed one claims NOTHING -- no part, no PDF/X -- and lists what is left, the case printing each level's reasons (1b: annotation alpha 4, blend mode 8, constant alpha 2, a device colour the sRGB intent does not match 10, a font with no face 7, widths 2, `jpx` 3, optional content 6, intents that differ 1, PostScript, a rendering intent, an external stream, a transfer function, a TrueType encoding 1 each, unknown operators 4, `xmpSchema` 2; 2b and 3b: annotations with no appearance 4 and the same less what part 2 admits). **Its first run found that a copy left with a fault carried the claim of the file it came from** -- a bad fixture's -- so every identification is now taken out first (`ConformanceRepair`'s header). Beside it (`[A-65]`): a part-1 file copied to part 2 claims part 2 alone, the claim the report's last entry; an X-1a file copied to PDF/A says no PDF/X; the embedded sRGB profile is `good-a1b.pdf`'s byte for byte; each bad file whose rule a repair answers -- 29 of them, at its own target -- claims it. The claimed copies are written to `written/conformance-copies/<level>/` and listed in `written/conformance-claims.tsv`; **`check-verapdf.py --claims`**, in `ci.yml`'s veraPDF step after A-63's comparison, has veraPDF judge each at its part, ONE run a part -- **a copy it does not pass FAILS the step** -- with three gate cases on the stand-in judge (a true claim passes; a false one fails, named; an empty list fails). **And `fuzz_rewrite`'s body makes an eighth copy, conforming to 2b, under a CLAIM invariant** (claimed: its bytes conform; not: it claims nothing) -- under the fuzzer's bound on inputs of at most 1,024 objects (A-126, re-read): the replay's 1,010 inputs, 4,110 copies, no finding. Through the window (`[conformanceproduct]`): `save.conformance` disabled offscreen with nobody to answer, enabled with the case's answers; `good-a2b.pdf` to 2b claimed and written, the bar offering it, the tab's file, path and state as they were. **veraPDF's half, read from the push's log** (run 48556631597 on `dcef6e4`): **FAILED** -- *"claims: 478 copies judged; 31 claim what they are not"*, nine mechanisms, **I-26** (§8). **After its fix** (2026-12-11), of the corpus's 207 files (8 refused): **150 claim 1b, 166 claim 2b, 166 claim 3b** -- the five new bad files among them where a repair answers their rule -- and **veraPDF 1.30.4 run on this machine** (the step's own script, its batches split in 25s for cmd's line limit) passes **all 482**; each level's reasons now also list `fontGlyphs` 2 and, at 1b, `fieldAppearance` 1 (a widget with a size and no appearance). **CI run 48633218652 on `cfc420d`, the fix's push, read 2026-12-11:** the `portable-asan` job's veraPDF step *"verapdf check: 6 of 6 controls rejected, 3 of 3 files compliant"*; *"claims PDF/A-1b: 150 copies claim it, 150 compliant"*, 2b 166 of 166, 3b 166 of 166; *"claims: 482 copies judged; 0 claim what they are not"* -- the same figures as this machine's, with Linux's Liberation faces embedded where it embeds Arial.

**A-66 · No claim with a violation left** ✅ *T11, 2026-12-10*
**Steps** A repair planted out in turn, for each repair.
**Expect** No identifier, the violation in the report; keeping it as an ordinary PDF writes a file that claims nothing. **If it fails** S1.
**Result** `unit.conformancecopy with any one repair planted out claims nothing ...`: nineteen plants (**twenty-four since I-26**: the page tree, a page's own resources, layer configurations, a field's appearance, the packet's properties -- `good-x4.pdf` to 2b with `pdf:Trapped` left) through `ConformanceRepair::setSkippedForTesting` and the engine's two halves -- metadata (twice), the intent, actions (twice), annotations (four times), attachments (three, one a part), images (twice), PDF/X's trapped, trim box and XMP identifiers, the face source, the page renderer -- each with its CONTROL first: the same file with every repair claims. With one out: **no claim, its rule in what is left, and the bytes kept as an ordinary PDF** (`Source::put`, read back from the file) **claim no target at all**. Through the window: `bad-optionalContent.pdf` to 1b, answered *Don't Keep*, writes nothing and says what is left; answered *Keep as Ordinary PDF*, writes a file that claims nothing.

**A-67 · A transparent page becomes a picture that still reads** ✅ *T11, 2026-12-10, **the bar met for its mean and not for its pixels past 32 -- every one on an edge, D8-12 as built*** *(Q4(d) ✅)*
**Steps** `transparent-page.pdf` to 1b at 300 dpi, and to 2b.
**Expect** 1b: page 2 within §3.4's *Standard* bar, its text **found by search at its place** and copied as before; pages 1 and 3 still vector and 0 px; the report names page 2. **2b: page 2 untouched.** **If it fails** S1.
**Result** `render.conformance a transparent page to 1b becomes a picture that still reads ...`, the product's own backend (its faces through `WinFontResolver`, its pictures through `PdfiumDocument::pagePicture`): both copies claim; the 1b copy's report names page 2 alone, at 300 dpi; the 2b copy flattens nothing. **Compared at 96 dpi with the 2b copy** -- the same faces, the vectors against the picture, since an embedded Arial is not the engine's own Helvetica and the source differs from both by that (*"2b against the source 22,539 px"* on page 2, the fonts alone, A-69's exception): **pages 1 and 3, 0 px**; **page 2, mean 0.79 levels (bar 3), 1.14 % of pixels more than 32 off (bar 1 %)** -- every one of those on an EDGE of the vector page (a 3x3 neighbourhood spanning more than 64 levels): glyph outlines, rectangle sides. Measured beside it: not the codec (Flate alone gives the same figures), not the printing flag (the screen's gives the same), not the resolution (150 dpi 1.37 %, 600 dpi 1.55 %). **§3.5's rule applied: the figure named, D8-12 amended (its row, (d)), and the bar NOT moved quietly** -- the case holds the mean at 3, the pixels past 32 at 1.5 %, and **no pixel past 32 off an edge**; the user's to accept or overturn at 8a. **Its text:** all 446 characters page 2 shows, read back by the engine's extraction in order, **the farthest 1.10 pt from where it was**; the copy draws one picture and one font only invisibly (render mode 3), and the page holds no transparency. **And the other half** (convention 22, `[A-67]` in `tst_conformancecopy`, added when its control P7 stayed green): `annots-every-type.pdf`, whose highlights multiply in their APPEARANCES over opaque page content, has no page drawn as a picture at 1b -- it would cost the page its vectors and leave the appearances as they were -- and is not claimed, `blendMode` left.

**A-68 · PDF/X** ✅ *T11, 2026-12-10* *(Q4(c) ✅; no external judge, P-5)*
**Steps** A CMYK document and an RGB one to X-1a and X-4.
**Expect** The first made, our checker clean; the second refused with each colour's object and page. **What this proves is agreement with our own rules.** **If it fails** S2.
**Result** `unit.conformancecopy to PDF/X is made from a CMYK or grey document and refused with each colour of an RGB one`: **made, the checker clean and the claim read back** -- `good-x1a.pdf` (CMYK and a spot ink) and `bad-trapped.pdf` to X-1a, `good-x4.pdf` (grey, its profile embedded) and `bad-xmpIdentifiers.pdf` to X-4. **No CMYK fixture reaches X-4**: the corpus's CMYK one names a registered condition with no profile, which X-4 does not admit -- refused for `outputIntentX`, and that reading is I-25's (X-4 embeds its profile). **Refused, each colour named:** `bad-colourNotCmyk.pdf` to X-1a -- `colourNotCmyk`, DeviceRGB, its object and page 1, nothing else left; `good-x4.pdf` with an RGB rectangle added (an update made in the case) to X-4 -- `deviceColourMismatch`, DeviceRGB, page 1. Through the window: the RGB document to X-1a, answered *Keep*, writes nothing -- **a PDF/X copy with a colour to rewrite is refused with the list, nothing offered** (D8-19). What this proves is agreement with our own rules (P-5).

**A-69 · Nothing else changed** ✅ *T11, 2026-12-10*
**Steps** Every converted file against its source: raster, text, links, bookmarks, comments.
**Expect** 0 px outside the pages the report names and the fonts it embedded; everything removed is in the report. **If it fails** S1.
**Result** `render.conformance every converted file differs from its source only on the pages its report names`, the product's backend: **190 files, 570 conforming copies (466 claimed); 2,420 pages compared to the pixel, every one identical; 100 pages named by their reports**; 4 refused by name (three that do not open, one whose readings disagree). **What each is compared with:** the same pipeline with fonts alone (`optimize.fonts.embedMissing`), since an embedded face is the exception the bar names -- 141 files embedded one -- and that copy is held to the SOURCE wherever it embedded nothing, 0 px. On every page not named: the pixels, the text the content shows (the engine's extraction), and the annotations, links among them, as many; the bookmarks as many in every copy. A page is named by its report through an entry's object: the page, or an annotation on it. Beside it: **an annotation shown nowhere is REMOVED, not made visible** (`bad-annotationFlags.pdf`'s square, printed AND hidden: gone, its link kept -- convention 22, since a repair that showed it would conform too), and the backend lends Helvetica's face as Arial's, a bold one its own, and nothing with no resolver installed. **What it does not cover** (convention 19): veraPDF's verdict on these copies -- CI's is on the headless suite's (A-65); and how a page named by its report looks, beyond being named.

**Controls** (T11's twenty-four, P1 ... P24): **21 red on their first run, P7 and P23 green and P17 not built**: P1 a source's claim left in the packet of a copy that claims nothing; P2 the claim written whatever the check of the written file says (red in its cases; green in the fuzz replay, rightly -- the check after the claim still refuses such a file); P3 the claim naming part 2 whatever the target; P4 a flattened page's text 5 pt above its place; P5 its text not written; P6 its picture 20 pt off its crop box; P8 an embedded standard font with no `/Encoding`; P9 an annotation shown nowhere made visible; P10 LZW written again only where smaller; P11 an element with child elements edited as text; P12 the claims judge passing every copy; P13 one byte of the embedded profile; P14 and P15 the two new rules never added; P16 X-4 admitting a registered condition with no profile; P18 a PDF/X colour offered to keep; P19 the resolution offered for every target; P20 the test seam ignored; P21 an X-1a claim left in the Info dictionary; P22 the window writing an unclaimed copy without asking; P24 Helvetica's face not asked for as Arial. **P7 stayed green** -- a page flattened whose only transparency is an annotation's appearance -- because no case met such a page, **so the case *a page whose only transparency is an annotation's appearance is not drawn as a picture* was added** (`annots-every-type.pdf` at 1b), and P7 again is red there. **P23 stayed green** -- the verify's own check of a claimed copy's claim taken out -- because no fault reaches it that the verify's object comparison does not refuse first: `make` checks those very bytes before it calls the copy claimed; **the check was REMOVED**, not kept as one nothing can reach. **P17** (an unclaimed copy written whatever the person answered) left a variable unused and did not build under `-Werror`; planted again keeping it used, red.

### 5.14 Pictures out (T12)

**A-70 · Every format, resolution and colour, read back by something else** ✅ *2026-12-11* — §3.7
**Steps** The image-writer suites; a gate case reading the files with Python. *As run:* `rawpage_tests "[imagewriter]"`
(`tst_imagewriter`, the encoders read back by libpng, libtiff and libjpeg and a BMP reader written from the format);
`ctest -R render.export.readback` (`RunExportReadback.cmake`: `check-image-export.py --self-test`, then
`rawpage_render_tests "[A-70-files]"` writes the files, then Pillow reads them); `rawpage_render_tests "[exportengine]"`.
**Expect** §3.7's bars for PNG, JPEG, BMP and TIFF at 72, 150, 300 and 600 dpi in sRGB, grey and black-and-white, anti-aliased and not; a multi-page TIFF of the right pages in order, its pages of different sizes. **If it fails** S2.
**Result** Passes. **Headless:** 48 files (4 formats x 3 colours x 4 resolutions) of a synthetic picture fed in unequal bands,
every one back at its size and resolution, PNG, BMP and TIFF pixel for pixel, JPEG within a mean of 3, black and white one
bit where the format holds one; any threshold equal to the grey's; diffusion keeping a grey of 77's average (30.2 % white)
and blind to the bands, its control all black; JPEG 4:4:4; a three-page TIFF of three sizes. **By Pillow 11.0.0,** the A5
page of `ordinary/mixed-page-sizes.pdf`: **96 product files** (every format, colour, resolution and smoothing through the
shipped runner) and **24 exact files** (the page whole into each encoder at 150 dpi), and a four-page TIFF of four sizes:
**0 failed** -- the exact PNG, BMP and TIFF 0 differing pixels, exact JPEG mean 0.359 at worst; the product's worst 9 of
17,348,617 pixels past 8 levels (black and white, 600 dpi, unsmoothed), 1,437 differing by a level or so in RGB and grey,
JPEG mean 0.473; every resolution read back as asked; the TIFF's four pages 0 differing. **The judge first** (convention 7):
six faults planted in Pillow's own files -- a pixel 30 levels off, a resolution of 151, black and white stored as grey, a
noisy JPEG, a page missing from the TIFF, a part file left -- each found, the clean set passed. **§3.7's bar corrected with
the measurement** (its paragraph). **What it does not cover** (convention 19): pages beyond the one read back at every
setting -- `tst_exportengine` holds four pages of four sizes to the same bars in C++; a viewer's reading of the files, M-08's.

**A-71 · The pages asked for, or the selection** ✅ *2026-12-11*
**Steps** `ctest -R exportplan`; the UI cases. *As run:* `rawpage_tests "[exportplan]"`, `rawpage_ui_tests "[exportdialog]"`,
`rawpage_render_tests "[exportengine]"`, `rawpage_composition_tests "[exportproduct]"`.
**Expect** A range, the selected thumbnails, the current page, a text selection's and a dragged rectangle's picture — each by identity (rule 7) and, for a rectangle, on the ink. **If it fails** S2.
**Result** Passes. Pages 4, 1 and 3 of `mixed-page-sizes.pdf` asked in that order: three files named in that order, **each
within A-17's bars of the page it names and outside them of each of the other three** (rule 7: the pages are four sizes,
and the comparison is made against all of them). A rectangle 2 x 1.5 inches from an inch in, at 150 dpi: 300 x 225 pixels,
the page drawn whole cut there, and not the same rectangle at the page's corner. An unsaved quarter-turn: the picture turned,
its sides swapped, within the bars of the page drawn with the turn. The dialog: the settings first; the thumbnails' set
offered and chosen first when it holds more than one page; the selection offered only when there is one; a range typed as
the page dialogs take one, a backwards one disabling Export and said. **Through the window:** the snapshot tool's band
exported as one BMP of its size at 144 dpi. **What it does not cover** (convention 19): a TEXT selection's box through the
window -- `PageView::exportRegion` reads it from the highlight rectangles the selection paints, and the product case draws
a snapshot band; the selected thumbnails through the window, which `selectedPagesOf` hands over unchanged.

**A-72 · Embedded images as they are** ✅ *2026-12-11* — §3.7
**Steps** `images-every-kind.pdf`, `image-jbig2.pdf`. *As run:* `rawpage_tests "[exportops]"`, `rawpage_render_tests
"[exportengine]"`, `rawpage_composition_tests "[exportproduct]"`.
**Expect** JPEG and JPEG 2000 byte for byte; the rest at native size as labelled, masks as alpha; each object **once**; the inline image included; what the engine decoded named. **If it fails** S2.
**Result** Passes, against the labels' SHA-256s: the RGB and grey JPEGs and the JPEG 2000 image **byte for byte**; FlateRgb,
IccRgb and ColourKey's PNG samples, Group 4's, Group 3 (K > 0)'s and the stencil's TIFF rows (the stencil's `/Decode [1 0]`
turned) **the label's decoded samples**; Masked's PNG RGBA, its colour the image's and its alpha the soft mask's; the palette
expanded; the CMYK JPEG with no Adobe marker as a CMYK TIFF; the inline image's samples; **13 objects and the inline image,
each once** -- FlateRgb, drawn on pages 1 and 3, written as page 1's -- the soft mask, drawn by nothing, not on its own.
**Through the engine:** both JBIG2 images' rows equal to their Group 4 twin's; the Separation image an RGB PNG (its IHDR
colour type read) -- **which that check found false at first**: `FPDFImageObj_GetBitmap` answers a one-component image's
TINT as grey, its colour space not applied, so the engine's answer is now the image as DRAWN
(`FPDFImageObj_GetRenderedBitmap`, on white), measured red before the change and planted back (P23, red on that check). Without an engine both JBIG2 images and the spot colour are left, `notDecoded`. Through the window: 14
written, and again with the folder holding them, asked and replaced. **What it does not cover** (convention 19): DeviceN
and Lab images (no fixture -- they take the spot colour's path); an inline image only the engine decodes (listed, not
written, by decision: D8-23 as built).

**A-73 · No file overwritten, no name lost** ✅ *2026-12-11*
**Steps** A folder holding one of the names; a pattern that gives two pages one name; a page label holding `/` and `:`; a cancel half-way.
*As run:* `rawpage_tests "[imagewriter],[exportplan],[exportops]"`, `rawpage_render_tests "[exportengine]"`,
`rawpage_composition_tests "[exportproduct]"`.
**Expect** Asked, or refused before anything is written; names legal on Windows and distinct; the files finished before a cancel kept and **counted in what is said**, none half-written. **If it fails** S1.
**Result** Passes. A folder holding `page-003.png`: the run refused by `error.export.exists` naming it, **the folder holding
that file alone**; asked to replace, all three written. Through the window: answered no -- nothing written, the file's bytes
unchanged; yes -- replaced. The document's own images likewise, the refusal before the first file. A pattern with no page
field, two labels a slash and a colon apart, two labels a case apart: each refused by `error.export.namesCollide` naming both
pages, the control (`{label}-{page}`) passing. Labels `A/1`, `CON` and none: `A_1.png`, `_CON.png`, `4.png`. A cancel after
page 3 of eight at 150 dpi: **3 files, counted, nothing else in the folder and no part file**; through the window, a cancel at
once counted in the status bar's words. An abandoned writer, and one destroyed unfinished: no file, no part file; a file
appearing while one is written is not replaced. **Found by this case before it passed:** a cancel from inside the progress
callback, when no band is in the engine, was deferred while the next page started -- and could have freed the writer under a
running job; fixed in the runner before the case first passed (`ExportRunner::onPageDone`), and planted back (P12, red).

**A-74 · *Copy not allowed* is honoured everywhere** ✅ *2026-12-11*
**Steps** Encrypted files opened with the user password, copy forbidden: every export; **Stage 5's copy and Stage 5's snapshot too**; then the owner password.
*As run:* `rawpage_tests "[exportplan]"`, `rawpage_render_tests "[exportengine]"`, `rawpage_composition_tests "[exportproduct]"`.
**Expect** Every export refused by key; with the owner password allowed. **If Stage 5's two ignore it, that is an issue raised here with its own severity, not an expectation bent.** **If it fails** S1.
**Result** Passes, after **I-27** (S2): **Stage 5's copy and snapshot both ignored it**, and were fixed in T12 (A-133).
`corpus/encrypted/no-copy.pdf` -- added at T12 -- opened with `user`: print allowed, high quality not, copy not; the picture
export refused by `error.export.copyForbidden`, nothing written; its own images declined by the first-party reader, as every
encrypted document's (D8-35). Opened with `owner`: every right, and the export writes. `owner-empty-user.pdf`, its user
password empty: copy and print refused (`error.print.forbidden`). Through the window, `owner-empty-user.pdf`: both exports,
the text copy and the snapshot refused by that key, the clipboard untouched; the control, a plain document, snapshotted.
**What it does not cover** (convention 19): the owner password through the window -- offscreen nobody is asked for one;
dragging out (T19's) and printing (T13's), which read the same `Permissions`.

**A-75 · 900 pages do not pile up in memory** ✅ *2026-12-11*
**Steps** `text-900.pdf` to a multi-page TIFF at 300 dpi; live heap sampled (`[run-serial]`). *As run:*
`rawpage_render_tests "[exportengine][A-75]"`, in the suite.
**Expect** The peak over the start **≤ 128 MiB**, and the same at page 100 as at page 800. **If it fails** S2.
**Result** Passes: **900 pages in 176.7 s, a 2,024 MiB TIFF; the live heap's peak 9.3 MiB over the start; page 800 less page
100: 0.05 MiB.** The live heap is `tests/bench/HeapCensus`' (convention 23), sampled every 100 ms from a thread of the case's
own, so a peak shorter than that can be missed. It is the suite's longest case.

### 5.15 Printing (T13) — Q5 ✅

**A-76 · Which page, where, on which side** ✅ *2026-12-12, T13*
**Steps** `ctest -R printplan`.
**Expect** Every combination in the hand-written tables: range, odd, even, reversed, copies collated and not, each scaling, portrait and landscape, centring, duplex on either edge, a page larger than the paper, mixed sizes. **If it fails** S2.
**Result** `tst_printplan` (`unit.print plan: …`, six cases, 390 assertions), headless, so it runs under `portable-asan` too. The pages chosen (all, current, a range, the thumbnails selected; odd, even; a range backwards and nothing left refused by key). **Sides, sheets and copies by hand**, nine rows of five pages with each side's page, sheet, face and copy: one-sided, reversed, either edge, long edge reversed -- the sheets last first, `(5, empty), (3, 4), (1, 2)` -- two copies collated and not, the empty back that lets the second copy start on a front, three one-sided not collated, two collated reversed. **Every scaling worked on paper** against a quarter inch of unprintable margin: A4 fitted (38.886, 18) 534.228 x 756; a small page fitted and shrink-only; A3 shrunk, fitted and at actual size overhanging every edge, centred and at the top left; 50 % and 150 %; each clip the page cut to the printable area; mixed sizes each to its own scale; the pixels at 300 and 600 dpi. **Orientation**: AUTO turning a landscape page `Clockwise270` and not a portrait or a square one; a landscape sheet's printable area turned; **asymmetric margins (10, 20, 30, 30) turned by hand**, and the same paper given wider than tall. **Imposed at print time**: 2-up of five, reversed, of a range, two-sided with its empty back, two cells placed by hand at (36, 73.059) 360 x 465.882, a booklet of five padded to eight with its blanks placed nowhere, short edge turning nothing and long edge every back `Half` -- its page landing right of 396 -- one-sided fed twice, reversed, two copies; a narrow printable area clipping a cell. Every refusal by key. **Controls (T13's, run by tag, each build's exit code read, every file restored and read back):** P1 two-sided with no empty back, P2 reversed turning a sheet's sides over, P3 not collated printed collated, P5 centring ignored, P6 the margins turned with the paper's height, P7u a turned back planned upright -- red in `tst_printplan`; P4 AUTO turning clockwise, P7 the same back through the window, P8 every band two rows low, P9 printed as the screen shows, P10 bands stored as JPEG, P11 no comments dropping the fields, P19 the printer's sheet left portrait -- red in `tst_printproduct`; P12 low quality at full resolution, P13 two-sided offered without it, P14 the preview drawn at another geometry, P15 `isPrinting` ending before the outcome is told, P20 neither the window nor the runner asking the permission -- red in `tst_printdialog`; P18 no default printer -- red in `tst_printing`. **P16 and P17 -- one of the two permission checks removed -- stayed green BY DESIGN**: each refuses alone, and P20, both, is red. **Two needed a second run:** P6 did not build at first (the plant removed `toLandscape`'s only call -- `-Werror`'s unused function), planted again as a real fault; **P7 STAYED GREEN first** -- A-82 judged a cell's turn against the plan's own turn, so a plan that forgot to turn a back agreed with itself; the case now holds every placement's turn to Stage 7's rule, independently of the plan, and P7 is red there and in the hand tables (P7u).

**A-77 · The sheet says what the plan said** ✅ *2026-12-12, T13* — §3.9
**Steps** The product's print path into a PDF, offscreen; the sheets' identities and ink read back.
*As run:* `rawpage_composition_tests "[printproduct]"` (`ui.composition.print through the window: …`).
**Expect** §3.9's bar; **the document not changed**; never above 600 dpi. **If it fails** S2.
**Result** Passes. `MainWindow::printDocument` with a case's answer naming a PDF, at 96 dpi on Letter; each printed page drawn by a FRESH engine. `assembly/odd-count-17.pdf` in six plans -- every page fitted; pages 2-4 two-sided, two collated copies, `(2, 3), (4, empty)` twice by hand; the odd pages reversed; actual size at the top left; 50 %; a landscape sheet -- and `ordinary/mixed-page-sizes.pdf` fitted, shrunk and at actual size with AUTO turning its landscape page: **on every side, every placement's ink box within one pixel of the planned page's own ink**, drawn by the engine at the plan's scale and turn where the plan puts it (§3.9), an empty back empty; and on `odd-count-17.pdf` **the planned page the LEAST different of all seventeen drawn into that cell**, and less than itself half-turned -- the identity by what the page shows (rule 7). The file's bytes, the undo history and the dirty state unchanged; the status bar names where the sides went; 1,200 dpi asked is planned at 600. **Measured:** a fresh engine redrawing the band images maps some rows half a pixel off (0.1 … 0.7 % of a page past 8 levels where the bands themselves differ in none -- A-78), which is why the sheets are drawn unsmoothed and graded to one pixel. **What it does not cover** (convention 19): a driver -- Qt's PDF engine takes the job -- and paper (M-07, P-3).

**A-78 · Printed content is what printing shows** ✅ *2026-12-12, T13*
**Steps** Print-only and screen-only watermarks; comments *none* and *as printed*; a hidden layer; greyscale; a form with and without its values.
*As run:* `rawpage_composition_tests "[printproduct]"`, its two A-78 cases.
**Expect** Each present or absent as its print usage says, 0 px against `RenderFlags::Printing`'s raster; the unsaved changes on the sheet. **If it fails** S2.
**Result** Passes, **0 differing pixels** on every row -- the bands the printed file holds, decoded by the first-party reader (never Qt, which wrote them, nor PDFium, which would draw them again), against the engine's raster of the page drawn with the printer's flags: `assembly/layers.pdf` page 2 (a print-only group drawn, the screen-only one and French, which the file turns off, not); `export/flatten-annots.pdf` page 1 as printed (its hidden, print-only, screen-only and no-view annotations) and with none; `ordinary/forms-acroform.pdf` with no comments and `export/flatten-fields.pdf` with them -- the form fields and their values on paper either way; `ordinary/image-dct-rgb.pdf` in grey, every pixel R = G = B. **Each row's control differs**: the page as the screen draws it, or with the other choice. `commenting/printComments` written back. **The unsaved turn of page 2 is on the sheet**, fitted landscape and identified, the edit still the person's. **Found by its first run, both fixed in T13:** Qt's PDF engine stored a band as JPEG wherever smaller -- 0.3 … 1.5 % of a page past 8 levels -- until `PrinterSheets` set `QPainter::LosslessImageRendering`; and its own first `layers` row named page 1, which has neither group: its control stayed green, which is how it was seen. **What it does not cover:** a watermark made by Stage 7's command -- its print-only group is the same `/Usage` this fixture's is.

**A-79 · The preview is the plan** ✅ *2026-12-12, T13*
**Steps** The dialog's cases.
*As run:* `rawpage_ui_tests "[printdialog]"` (`ui.printdialog …`).
**Expect** The preview's sheets drawn from **the same plan object** the printer gets, compared on the raster at a small scale; `commenting/printComments` first; printers, trays and duplex as `IPrinting` says, duplex disabled where the printer has none. **If it fails** S2.
**Result** Passes. The plan is `PrintDialog::planFor` -- the one function the window prints with, the dialog's `plan()` equal to it on the same choice. The preview, drawn through `PagePrinter` into an image at a small resolution over the fixture's engine (every page flat blue): one page a side, three sides, the page where the plan's clip is and white round it; 2-up, both cells; the next side, its empty cell white. The default printer chosen; its trays by the driver's names after the printer's own choice; two-sided offered on a printer that can and taken away, with grey fixed and no tray, on one that cannot; the plan on THAT printer's paper and resolution; the setting's comments first; a range backwards disabling Print and said; no printer said.

**A-80 · `Ctrl+P`, and when it must not** ✅ *2026-12-12, T13*
**Steps** The chord from the page, a pane and a text field; offscreen with nobody to ask; an encrypted file that forbids printing, and one that allows low quality.
*As run:* `rawpage_ui_tests "[printdialog]"`; `rawpage_composition_tests "[printproduct]"`.
**Expect** `file.print` registered and reached from each; disabled with nobody to ask (convention 16); refused by key; 150 dpi at most, and the dialog says so. **If it fails** S1 for a permission ignored.
**Result** Passes. `file.print` registered (246 registered); disabled with nothing open and, offscreen, with a document and no answer; with one, `Ctrl+P` from the page view, a widget of the sidebar and a line edit each printed three sides and said where. A document the fake engine says forbids printing, and through the window `corpus/encrypted/owner-empty-user.pdf`: refused by `error.print.forbidden` -- the action enabled, so a press is told why -- nothing written, the status bar saying so. Low quality only: the dialog says so and plans at 150 dpi; through `printOffer`, 600 asked is 150 planned. **Found by it:** `isPrinting` ended a pump turn before the outcome was told, so a second print could read the first's -- now true until the outcome is delivered. **What it does not cover:** `no-copy.pdf`'s low quality through the window -- offscreen nobody is asked for its user password; its bits are A-74's and `Permissions`' cases.

**A-81 · `IPrinting` against this machine** ✅ *2026-12-12, T13*
**Steps** `ctest -R "platform.*printing"`.
**Expect** Every installed printer listed as Windows lists it, with its default, duplex, colour, trays and unprintable margins; no job sent. **If it fails** S2.
**Result** Passes, 65 assertions over this machine's four -- Microsoft Print to PDF, Microsoft XPS Document Writer, OneNote (Desktop), Fax -- against Qt's own reading (`QPrinterInfo`, `QPrinter`): the same names, the default, two-sided and colour as Qt's modes say, each tray numbered, named and distinct, the resolution, the default paper within a point and its printable area inside it, its top-left margins Qt's minimum ones. About 180 ms a call (measured). **What it does not cover:** a printer on paper (P-3), so no duplex driver and one tray each; tray names have no second reader; *no job sent* is by construction -- no `StartDoc` in `WinPrinting.cpp` -- not observed.

**A-82 · Imposed at print time** ✅ *2026-12-12, T13* *(Stage 7's Q5(b))*
**Steps** 2-up, 4-up and a booklet of `odd-count-17.pdf` printed into a PDF.
**Expect** The cells of Stage 7's A-102 tables, by identity; no tab opened and no document made. **If it fails** S2.
**Result** Passes. 2-up (nine sides), 4-up (five) and the booklet padded to 20, left binding, on the short edge and on the long -- `(1), (2), (3), (4, 17), (16, 5), (6, 15), (14, 7), (8, 13), (12, 9), (10, 11)`, typed from A-102's rule -- each cell's page identified by what it shows and its ink within a pixel; **every placement's turn held to Stage 7's rule, not the plan's** (the long edge's backs half-turned, nothing else -- added when P7 stayed green); the tab count unchanged.

### 5.16 Text, HTML and RTF (T14)

**A-83 · The flow document against the labels** ☐ *T14* — §3.2's shared rows
**Steps** `ctest -R flowdocument`, and the scorer over its dump.
**Expect** Every figure recorded per file; a figure below its bar is **recorded, not tuned to its file**; an unmapped glyph is a counted placeholder. **If it fails** S2.

**A-84 · Plain text, both ways** ☐ *T14*
**Steps** Both modes over the labelled pages.
**Expect** Reading order as labelled; with layout kept, each labelled column's left edge at one character column; UTF-8, CJK and right-to-left text intact. **If it fails** S2.

**A-85 · HTML that stands by itself** ☐ *T14*
**Steps** Both forms, parsed by Python's `html.parser` and checked against its own links; a document whose text is `<script>`.
**Expect** Every tag closed, every picture and link resolving, no script, **the text shown as text**; opened in Firefox headless where CI has it, else at M-06. **If it fails** S1 for a script; S2 otherwise.

**A-86 · RTF** ☐ *T14; opened in Word at T15*
**Steps** The scorer over the RTF; a byte check.
**Expect** 7-bit, groups balanced, every non-ASCII character escaped and read back; scored as §3.2. **If it fails** S2.

### 5.17 Word — the verdict (T15) — Q7 ✅

**A-87 · The first-party `.docx`, scored** ☐ *T15* — §3.2
**Steps** Every fixed file through `DocxWriter`; `tools/export-fidelity/`.
**Expect** §3.2's rows, per file and in all. **If it fails** — a missed bar is a result.

**A-88 · Word's own conversion, scored the same way** ☐ *T15* — **by hand on this machine; skips by name in CI**
**Steps** The same files through `WinOfficeBridge`; the same scorer.
**Expect** The same rows; **the source PDF unchanged**; no `WINWORD.EXE` left after success, failure or the deadline; a planted hang ended by the deadline and reported by key. **If it fails** S1 for a source changed; S2 otherwise.

**A-89 · R3 and O1 for Word and RTF** ☐ *T15* — a **VERDICT**
**Steps** §3.2's rule, applied to A-86 … A-88's recorded figures.
**Expect** The choice, both engines' figures, and the rule that chose, in `Implementation-Plan.md` §8 (O1), `Tech-Stack-Plan.md` §10 (R3) and the status block; `convertFrom/officeEngine`'s default follows. **If it fails** — *neither meets the Text bar* is a result.

**A-90 · Real Word opens ours, and asks nothing** ☐ *T15* — **by hand on this machine**
**Steps** Every `.docx` and `.rtf` opened by COM in the real Word with repair refused; saved to PDF from there.
**Expect** **0** repairs, **0** that do not open; the page count against the source's printed, not graded. **If it fails** S2.

**A-91 · The package is exactly a package** ☐ *T15; T16*
**Steps** A `gates.` case in Python: `zipfile` and `xml.etree` over each `.docx`, `.xlsx`, `.pptx`.
**Expect** Every part typed and well formed, every relationship resolving, no macro, no external target but the document's own links; the same document exported twice byte-identical. **If it fails** S2.

### 5.18 Excel and PowerPoint (T16) — Q7 ✅

**A-92 · Tables as tables** ☐ *T16* — §3.2
**Steps** `invoice.pdf` and the table fixtures: one sheet per table, one per page; opened in the real Excel by COM.
**Expect** §3.2's Excel row; spans merged; numbers as numbers, **and `=1+1` in a cell shown, never evaluated**; opened with no repair. **If it fails** S1 for a formula run; S2 otherwise.

**A-93 · One slide per page** ☐ *T16* — §3.2
**Steps** `slides.pdf`, and a rotated and a mixed-size document; opened in the real PowerPoint by COM.
**Expect** §3.2's PowerPoint row; the picture behind holds **no text that a box also holds**; opened with no repair. **R3 and O1 then whole**, recorded as A-89. **If it fails** S2.

### 5.19 The comments summary (T17)

**A-94 · Four layouts, every comment** ☐ *T17*
**Steps** `ctest -R commentsummary` over `comments-many.pdf` and `annots-threads.pdf`, each layout, each filter.
**Expect** Every comment the pane shows under that filter and order, and no other, read back by PDFium; threads and statuses in order; pages placed by identity; the two reports' pages golden, **looked at** before kept. **If it fails** S1 for a comment missing; S2 otherwise.

**A-95 · A connector ends on its comment** ☐ *T17*
**Steps** The raster of the connector layout (rule 6); eight comments on one page; a rotated page.
**Expect** Each line from its row to its annotation's rectangle within 2 px at 144 dpi; none crossing another's text. **If it fails** S2.

**A-96 · What cannot be drawn is shown as what it is** ☐ *T17*
**Steps** The Cyrillic comment.
**Expect** Its other characters drawn, each undrawable one as its code point, counted on the summary's first page; nothing refused. **If it fails** S2.

**A-97 · The CSV** ☐ *T17*
**Steps** Read back by Python's `csv`; a comment beginning `=HYPERLINK(`; the search export with the same text.
**Expect** Every field equal, any script; **the formula shown as text by Excel, in both exports** (the plan's D8-29 — an issue is raised for the search export's half). **If it fails** S1 for a formula run.

**A-98 · Printed with its comments, or with the summary after** ☐ *T17*
**Steps** A-77's path with each value of `commenting/printComments`.
**Expect** As planned, sheet by sheet; the summary's layout from `commenting/summaryLayout`; no tab opened. **If it fails** S2.

### 5.20 The comparison's two documents (T18)

**A-99 · Every labelled change, on its page, in both** ☐ *T18*
**Steps** `ctest -R comparison_report` over every pair of `corpus/compare/`.
**Expect** Each labelled change in the summary with its kind, pages and words, and in the report as an annotation on the right page covering the change's ink; none invented; each link landing by identity; `qpdf` clean. **If it fails** S1 for a change missing.

**A-100 · Neither input is touched** ☐ *T18*
**Steps** Both files' hashes, tabs and undo before and after; `compare.showReport` from the comparison window.
**Expect** Unchanged; the report an untitled tab whose comments Stage 6's pane lists under *RawPage comparison*. **If it fails** S1.

### 5.21 Dragging out (T19)

**A-101 · What is dragged is what would be copied** ☐ *T19*
**Steps** The payload of a text, column, table, rectangle and thumbnails drag, against the clipboard's for the same selection.
**Expect** Equal flavour by flavour; the thumbnails' PDF made only when asked for, opening clean with the right identities; **a copy, never a move**; a document that forbids copying starts no drag. **If it fails** S1 for a document changed; S2 otherwise.

**A-102 · A selection is still a selection** ☐ *T19*
**Steps** Press inside a selection and release; press and move one pixel; press outside and move; a Shift+click.
**Expect** Stage 5's behaviour in each; a drag only past the platform's distance from inside a selection. **If it fails** S2.

### 5.22 The stage-wide sweeps (8a's at T13, the whole at T20)

**A-103 · A2 at Stage 8, through the shipped surfaces** ☐ *T13 (print), T20 (export)* — §3.1
**Steps** `rawpage_bench_surface.exe --stage8`: the real page view scrolling while the shipped export and print runners work on another tab, three 30-second runs each; read the dpi and viewport it reports first. **Stage 7's I-39 is read for in each run.**
**Expect** Graded on §3.1 and recorded beside A-19's. **If it fails** — a figure outside §3.1 is a result, reported with the verdict.
**Result, the print half (T13, 2026-12-12)** -- inside every bound of `go`, three runs at 05:34, 05:37 and 05:41, nothing else of ours running. `bench_surface --stage8` (its header): one window of three tabs, the page view scrolled a screen a round at D4-16's pace for 30 s, **288.0 dpi over 1920 x 1080 device pixels, read off each column**; the two other tabs printed in turn by `MainWindow::printDocument` -- 40 copies a command -- into PDFs. **Read the control first** (CLAUDE.md -> *Measuring*): the viewer ALONE p95 0.499 ... 0.516 ms on `pages-900.pdf` and 0.547 ... 0.661 on `text-900.pdf`, its maximum 2.3 and 6.8. **Printing at 300 dpi**: p95 0.577 ... 0.617 and 0.539 ... 0.696, maximum 3.5 and 7.1; 400 ... 413 sides in 30 s, about 800 a minute; the longest gap between two sides 360 ... 473 ms. **At 600 dpi**: p95 0.573 ... 0.619 and 0.571 ... 0.590, maximum 3.7 and 7.1; 117 ... 118 sides, about 233 a minute; the longest gap 529 ... 567 ms. The UI thread's longest stall while printing 10.0 ... 11.7 ms, none over the frame -- **the print COMMAND apart**, which holds it **274 ... 405 ms** (the printer list, about 180 ms -- A-81 -- and `QPrinter`'s set-up), reported beside and not graded -- **left as it is, the user's decision at 8a's questions (2026-12-14)**: the command answers in under half a second and the print then runs beside the reading. **Stage 7's I-39 read for:** no stall of the kind in any column. **What it does not cover:** a driver's own cost -- the job goes to Qt's PDF engine (M-07, M-08's judgement); the export's half, T20's. Its figures are in `Tech-Stack-Plan.md` §3.3 beside A-19's.

**A-104 · The census** ☐ *T13, T20*
**Steps** `rawpage.exe --list-actions` through `cmd`; the census cases.
**Expect** The plan §2's fourteen ids registered and each minted one; `export.epub`, `export.xml`, `form.flatten`, `layer.flatten` and `convert.*` **not**; the counts re-derived, the cases agreeing. **If it fails** S2.
**Result, 8a's half (T13, 2026-12-12):** *403 declared, 246 registered, 157 unregistered.* Of the fourteen, the seven 8a owns are registered -- `file.print` (T13), `file.revert`, `save.optimize`, `.reduceSize`, `.conformance`, `.flatten`, `export.image` -- and the two minted, `export.images` and `save.checkConformance`; the seven 8b owns are declared and not yet (`export.word`, `.excel`, `.powerPoint`, `.html`, `.text`, `comment.summarize`, `compare.showReport`); `export.epub`, `export.xml`, `form.flatten`, `layer.flatten`, `convert.batch` and `.profiles` not, by decision. `tst_shell` and `tst_documenttabs` assert 246; five cases that used `file.print` as their unregistered example moved to `export.epub` (the roadmap's deferral) or `file.new`.

**A-105 · The whole suite, both presets, every earlier case by name** ☐ *T13, T20*
**Steps** `ctest --preset x64-release`, `--preset x64-debug`, `--preset gates`; names compared with Stage 7's sign-off, whose list T1 checks in.
**Expect** Green; every Stage 0–7 case present by name, any rename said. **If it fails** S1.
**Result, 8a's half (T13, 2026-12-12):** `x64-release` **2589/2589** (764 s), the six named skips; `gates` **173/173**; **`x64-debug` 2588/2589** (1,264 s, no compiler warning), its one red **I-28** -- A-121's case, which floods nothing now and then (S3, open, older than T13). All **2,285** of Stage 7's sign-off names present (`tests/baselines/stage7-signoff-test-names.txt`), none renamed. +19 over T12: 6 `unit.`, 1 `platform.`, 6 `ui.`, 6 `ui.composition.`; amended -- the Commenting group's keys and rows, 2 to 3 (`tst_stage6settings`, `tst_drawtools`), the platform census 6 to 7 (`tst_platform`), and the registered count.

**A-106 · The golden suite, every existing baseline unchanged** ☐ *T13, T20*
**Steps** `ctest -R "render.golden"`; `git diff 37f67bc -- golden/`.
**Expect** Green; only additions. **If it fails** S1.
**Result, 8a's half (T13, 2026-12-12):** green in both runs; `git diff 37f67bc -- golden/`: 135 files added, none deleted, and the four modified the index files (`captured.json`, `manifest.json`, `README.md`, `UPDATES.md`) -- no baseline image changed. T13 touched nothing under `golden/`.

**A-107 · The UI binary whole** ☐ *T13, T20*
**Steps** `rawpage_ui_tests.exe` whole, eight times, each seed printed.
**Expect** Green eight times; `ProcessStateGuard` silent. **If it fails** S2, reproduced with its seed.
**Result, 8a's half (T13, 2026-12-12): NOT green eight times -- seven of eight.** 634 cases, 631 passed and 3 skipped in runs 1 and 3 ... 8 (seeds 4044401262, 1671256318, 3733871114, 3505714581, 1888566737, 3819276241, 3610821425); run 2 (seed 3543687665) red on one case, **I-28**'s, the same flake the debug suite met. `ProcessStateGuard` silent in all eight.

**A-108 · Reversibility** ☐ *T13, T20*
**Steps** `ctest -R reversibility`.
**Expect** All 45 commands swept over every corpus file they apply to; the hash restored. **If it fails** S1.
**Result, 8a's half (T13, 2026-12-12):** the five `reversibility` cases green in both presets; T13 adds no command (a print is not one, D8-1).

**A-109 · Open, change, save, reopen** ☐ *T13, T20*
**Steps** `ctest -R roundtrip`; then every kind of copy of the changed document.
**Expect** Each command present after a save and in each copy; untouched objects identical, the date apart. **If it fails** S1.
**Result, 8a's half (T13, 2026-12-12):** the 25 `roundtrip` cases green in both presets. A print leaves the document as it was (A-77).

**A-110 · Killed while working** ☐ *T13, T20*
**Steps** `ctest -R "platform.recovery.kill" -V` with both commands in the rotation, **and a `TerminateProcess` while a copy, an export and a print run**.
*As built (2026-12-14):* `ctest -R "platform.recovery.kill|ui.composition.recovery.kill_work" -V` -- `kill_stage8` the commands, `kill_work` (three cases) the copy, the export and the print.
**Expect** The replay equals the document before the kill; **the output absent or complete, never half a file under its final name**; the source file unchanged. Where each kill landed is printed. **If it fails** S1.
**Result, 8a's half (T13, 2026-12-12): PARTLY RUN.** The six `platform.recovery.kill` cases are green in both presets -- commands, saves, annotations, pages, a rewrite, annotation saves. **Not built: a kill while a copy, an export or a print runs**, nor Stage 8's two commands in the rotation -- `rawpage_killprobe` has no such mode, and a print needs `QtPrintSupport`, which the probe does not link. What stands meanwhile: a copy and an export write a part file renamed at the end (A-73's case); a print is the spooler's job, which `EndDoc` never reached. **The user's to decide**: build them now, or at T20. **Built now -- the user's answer, 2026-12-14** (the next paragraph).
**Result, the rest of 8a's half (2026-12-14): both parts built and green.** **(1) Stage 8's two commands in the rotation** -- `platform.recovery.kill_stage8` (`tests/platform/tst_recoverykill.cpp`; the cycle `killprobe/Stage8Steps.h`: a metadata edit of Title and Subject, a highlight, a flatten of its page), graded as A-28's page cycle is: the replayed model by `modelHash`, and the update a save would write by its bytes, each against the same steps run again on a pristine copy, and the source file unchanged. Twenty kills: 14 between apply and the flush, 6 inside it; the last step replayed a metadata edit 11 times, a highlight 4, a flatten 5; at most 13 steps. **Its first run was red on every run that replayed a flatten** -- and the CASE was wrong, not the product: a flatten's key names its decoration in the file and travels in its journal line, so the replay wrote the original's name and the case's own expected run, with fresh commands, a random one; the cycle now keys each flatten from its step. **(2) Kills while the work runs** -- three `ui.composition.recovery.kill_work` cases (`tests/composition/tst_workkill.cpp`), whose child `rawpage_workprobe` is the product's composition, offscreen: one unsaved page turn, then *Reduce Size* at *Standard* (`text-900.pdf`), the picture export (`assembly/odd-count-17.pdf`, 17 PNGs at 72 dpi) or *Print* (the same file at 150 dpi, into a PDF), over and over; twelve kills a case, from the first run's start within one and a half reference runs. In every run: **the source byte for byte**; **the journal offered, replaying the one turn** to the model that turn makes on a fresh reading; **every copy under its name** the reference copy's size, at most 64 bytes apart from it (30 measured: the date a copy of an unsaved document carries, and the `/ID`) and ending in `%%EOF`; **every picture under its name** the reference picture of that name, byte for byte; part files -- `.copy-<k>.pdf.rawpage-<pid>.tmp`, `<name>.rawpage-part` -- left and counted. The last run before the full suites: copy -- 12 of 12 while a run was going, **7 inside the copy's write**, 7 part files left; export -- 12 of 12, 11 part files; print -- 12 of 12. **The copy's first form proved nothing for the write:** a copy written IN PLACE, planted (P2), stayed green -- the bytes go to disk in one call, and no random kill lands in the microseconds a file is under its name and not whole. So the copy writer has a test-only observer, `pdf::ops::DocumentRewriter::setOpenedObserverForTesting`, called once a copy's file is open and empty, in `Source::write` and `Source::put`; the probe sleeps 40 ms there and every third run is killed inside it -- the killprobe's dwell, the product's code unchanged. **Controls** (`plants_a110.py`, each applied, built -- exit code read -- run and restored): pictures written in place (P1), a copy written in place (P2, after the hold; green before it), a replayed flatten given a fresh key (P3), a replayed metadata edit losing the end of its values (P4) -- each red. **What it does not cover** (convention 19): **a print's output** -- the probe prints into a PDF (`PrintDialog::Choice::outputFile`, a case's way, never offered), which Qt's PDF engine writes in place, so a print killed half-way leaves half a PDF under its name; in the product the job is the spooler's, and what a spooler does with a job whose `EndDoc` never came is the spooler's, which no case reaches (P-3) -- a print is graded on the source and the journal alone; a copy written from a fresh estimate (`Source::put`, the optimizer's *Save*) is not killed -- the hook is there, the probe runs *Reduce Size*; and a power loss, as everywhere in this harness.

### 5.23 A comment on a layer (I-01)

**A-111 · Each annotation is drawn as the page content on its layer is** ✅ *2026-12-03*
**Steps** `ctest -R "render.layers.annotations|unit.layers"`.
**Expect** Over a page holding, for each of sixteen memberships -- a group on, off, print-only and screen-only; every policy; `Not`, `And` and `Or`; four form fields -- a box of content and an annotation on the same one: **the annotation drawn exactly when its box is**, on screen and under the print flag, in the file's own view and in each of the sixteen views four groups can be given, with the annotations listed by reference, held inline and listed by two pages. The same after a duplicate, a merge, a delete, a save reopened and an insert into a document with no layers. No byte of the file or of what Save would write changes. **The oracle is PDFium's own verdict on the content**; no rule of ours is asked. A hostile expression -- through 5,000 objects, 200,000 terms wide, containing itself -- ends. **If it fails** S2.
**Result** Five `render.` cases and three `unit.` ones, 1,744 and 107 assertions. The first hostile case nested 5,000 levels in one object in memory, which no file can hand the reader (`cos::Parser::kMaxDepth`, 128) and which ended the debug test process; it goes through 5,000 objects now, as a file could. **What it does not cover:** a membership with no groups (the standard has it say nothing, PDFium hides content on it) and a group whose `/ViewState` no `/AS` applies (D7-47(b)), where the two rules differ by intent; the golden suite, which draws through the facade under the backend and so still pins the engine alone.

**A-112 · A hidden comment is not there to click** ✅ *2026-12-03*
**Steps** `ctest -R "a comment its layer hides"`.
**Expect** Through the product's composition: the comment on the layer the file hides is not drawn, a click on its edge selects nothing, and the Comments pane lists it as hidden; its layer shown, it is drawn, selected and listed plainly; hidden again while selected, the selection lets it go. After a page move the same comments are hidden; after a duplicate the copies are too, and after its undo are not. **If it fails** S2.
**Result** One `ui.composition.` case, 97 assertions. Without the duplicate it did not notice a window that never asked again after a command.

### 5.24 A layer merged beside other edits (I-02, I-03)

**A-113 · A merge leaves nothing on the merged layer, whatever else was done** ✅ *2026-12-03*
**Steps** `ctest -R "unit.layers.commands"` (the three cases tagged `[A-113]`).
**Expect** One layer merged into another, with each of ten other edits before it and after it -- a comment added, moved or deleted, on the merged layer or not; a page duplicated, turned or moved -- over a page that lists its comments by reference, holds them inline, holds them in an array of its own and in one it shares; saved by an append and whole. After each: what is shown is byte for byte what a compose from nothing writes; **in the saved file no object names the merged layer**, every comment that was on it is on the survivor, and each page's comments are the ones the model lists. The other edit undone and done again across the save: still none. A page brought back from before a whole save, then merged: the same. And the check that accepts a merge's update refuses the same update with an inline comment's text or layer changed. **If it fails** S2.
**Result** 168 arrangements, three cases, 19,490 assertions. **On the code before the fix** the first form of it (84, one save) failed 62 of the 63 arrangements with inline comments, and for comments that are objects the duplicates (I-03: silent) and the turn (refused). Where the MERGE is the last undone, each comment that was on the merged layer is on it again (since I-04's fix; all of it is A-117's). One arrangement was held as refused until I-05 was fixed (2026-12-04); it now asks what the others do.

**A-114 · The engine draws a merged layer's content as the survivor's** ✅ *2026-12-03*
**Steps** `ctest -R "render.layers.annotations"`.
**Expect** A-111's twins after a merge, however the second page holds its comments; and with a page duplicated and another turned, before the merge and after it: the copy draws what its source draws, content and comments, the survivor shown and hidden, and so does the saved file opened fresh. **If it fails** S2.
**Result** Two `render.` cases; the duplicate's fails without the fix's part for copies and without its part for pages.

### 5.25 An undo after a save (I-05, I-09, I-10)

**A-115 · A comment edited, then deleted, comes back from any save as it was edited** ✅ *2026-12-04*
**Steps** `ctest -R "comes back from any save"`.
**Expect** A note with a pop-up, its reply, a square two pages list, one written inline, a link, one of RawPage's own and two no save has written -- each left alone, moved, recoloured or (a link) given another target, that edit saved or not; then the comment, or its page, deleted; saved by an append, whole, and whole twice; the delete undone, with a further edit and an answer before the next save or without; then all of it undone, and all done again, **a save after every step**. Each saved file, read from its bytes, lists what the model lists: place, colour, text, target, thread and pop-up. **With everything undone each object of the original is as it was, at its own number and generation**, and in every saved file every reference names an object at the generation it has. **If it fails** S2.
**Result** 490 arrangements. **On the code before the fix** its first form (720 arrangements, no link, the pages at generation 0) recorded 460 failures: the undo refused after a whole save (I-05), an edit lost after ANY save (I-09). With I-05 and I-09 fixed and the pages at another generation, the references of I-10. The files of 54 arrangements are kept for CI's `qpdf --check`, which found no fault in any (run 47245141045). **What it does not cover:** the engine's drawing of a comment that came back -- it is handed the update the save writes, as for a page that came back (Stage 7's A-124).

**A-116 · Every command is undone and done again after a Save As that rewrote** ✅ *2026-12-04*
**Steps** `ctest -R "after a Save As that rewrote"`.
**Expect** Every registered command over seven corpus files, on the first page and the last: saved whole, undone, saved, done again, saved. No step refused; the model is the one it was each time; the file after the undo reads as the original does. Every command has something to do in one of the files. **Two differences are named in the case and are not losses**: a comment written inline is an object of its own once edited (D6-4), and a destination put back into a PDF 1.1 `/Dests` dictionary, which has no order, is its last key. **If it fails** S2.
**Result** 600 combinations of 43 commands. Run once over every sound corpus file under 60 KB (8,039 combinations, 222 s) on the fixed code: those two differences and no other. **What it does not cover:** where a layer's content is after a merge is undone: the model does not hold it, and A-117 asks.

### 5.26 A layer merge undone after a save (I-04)

**A-117 · Merges undone after any save put everything back on the layer it was on** ✅ *2026-12-04*
**Steps** `ctest -R "merges undone after any save|a long walk of merges"`.
**Expect** A file whose three layers are named from a page's `/Properties`, a membership's groups and expression, a form's `/OC` and its own resources, an alternate configuration and comments of every kind. **Every sequence** of a merge and another edit, and of two merges and another edit, in every order that is possible -- merges into a layer itself merged away later, into and out of one made this session, beside a comment moved or deleted, a page duplicated, deleted or turned, a layer deleted -- saved after each step or at the end, by an append or whole; then undone step by step, done again, and undone at once, with a save after each. And sixty walks of thirty commands, undos, redos and saves at random, from fixed seeds. **Each saved file puts on each layer exactly what a session that never saved puts there**, the form's bytes the same; what is shown between saves is byte for byte what a compose from nothing writes; and what a Save As dropped is written again only where something names it. **If it fails** S2.
**Result** 564 sequences, 4,516 files; the walks 229 files, 142 merges and 418 undos. **On the code before the fix** its first form (432 sequences, 3,438 files) had 1,896 files wrong. Twenty of the walks' files are kept for CI's `qpdf --check`: run 47262572748 judged 741 files against 721 before them, 0 failed, and both cases passed there under ASan and UBSan.

**A-118 · The engine draws every layer as it was before the merge** ✅ *2026-12-04*
**Steps** `ctest -R "a merge undone after a save draws"`.
**Expect** A-111's twins, however the second page holds its comments: the content and the comments of every page under four views, before the merge; after it, after a save of either form, after the undo, after the next save, and in that file opened fresh. The undone ones are as they were before the merge, and the merge done again is as it was first. **If it fails** S2.
**Result** One `render.` case, eight arrangements.

### 5.27 A tile asked for again while its cancelled twin is being drawn (I-13)

**A-119 · A tile cancelled in the engine and asked for again is delivered** ✅ *2026-12-04, T2*
**Steps** `ctest -R "delivers a tile asked for again"`.
**Expect** A tile in the engine, cancelled, and the same tile asked for before the engine returns: its tile is delivered -- since I-16 by the same job, taken back, and the engine asked once (before, a job of its own, twice). **If it fails** S3.
**Result** One `unit.` case. With the join put back it is red: the second ask never hears anything. Re-read at I-16: with the job left cancelled when taken back, red the same way; with the I-13 rule as it was, red on the engine's count.

### 5.28 The viewer's tiles meet without a seam (I-11)

**A-120 · Viewer tiles make the page** ✅ *2026-12-04*
**Steps** `ctest -R "viewer tiles|a region is drawn with a margin|long thin pattern|keeps the margin its pattern|declare a tiling pattern"`.
**Expect** Every golden page drawn in the viewer's own tiles (256 pixels until 2026-12-05, 512 since) against the same page drawn whole, at 144 and at 288 dpi: **at most 1 pixel in 10,000 more than 8 levels off**, A-17's bar for a band. A page with a pattern meets it turned every way, by its own `/Rotate` and by the view; so does a cell 57 points by 6, whose margin must be turned with it; and so does a patterned page after it was moved, whose pattern is its own and not that of the page that stood there when the file was opened. A page whose resources declare no tiling pattern paints with none, over the corpus. **The controls:** the same tiles drawn with no margin are far out, and so are they with one pixel and not the letter's width or the pattern's cell -- **drawn at 256 pixels** for the turned pages: at 512 their tiles already meet without the margin, and a control there proves nothing. **If it fails** S3.
**Result** Four cases of `tst_rasterbands`, one of `tst_remap` and one of `tst_contentwalker`. 201 pages a pass, the same pass before the fix beside it:

| | Pages exact | Pixels over 8 levels, in all | The most of one page | Pages with one at a seam |
|---|---|---|---|---|
| 144 dpi, before | 6 | 221,181 | 9,680 (`ordinary/tiling-pattern.pdf`) | 181 |
| **144 dpi, after** | **131** | **708** | **151** (`columns-two`, page 1) | **1** |
| 288 dpi, before | 5 | 1,055,036 | 43,886 (`ordinary/tiling-pattern.pdf`) | 177 |
| **288 dpi, after** | **27** | **2,973** | **442** (`assembly/merge-b.pdf`, page 1) | **5** |

**Re-read at 512-pixel tiles, 2026-12-05** (`Tech-Stack-Plan.md` §3.3, the user's decision), the same pass: at 144 dpi **144 pages exact, 259 pixels over, at most 71 of a page** (`signed/approval.pdf`), **1** with one at a seam; at 288 dpi **31 exact, 2,816, at most 442** (`assembly/merge-b.pdf`), **2** at a seam. The turned-pattern case checks the viewer's size and 256 both and draws its control at 256; **a margin of one pixel planted in it is caught at both sizes** (1,962 pixels over at 512, 4,223 at 256, against a bar of 100).

**What each part is for, measured on `text-a4.pdf` at 288 dpi:** with one pixel more each side 24,333 pixels are still over, with 16 on the left 1,415, with 32 or more 125. **What is left** is A-17's: a level or two where the engine rounds a clipped edge, and a letter lying on a half pixel. **Controls:** ten planted faults, nine caught. **One stays green**: a margin that runs past the page's bottom edge changes no pixel, and only wastes the rows. A cell not turned with its page was green too until the 57-point cell; the first such cell measured a whole number of pixels, at which PDFium's two layouts agree, so the tiles agreed with the margin or without it and the case's own control failed.
**What it does not cover:** an encrypted document and a page inserted since the file was opened, whose patterns nobody reads; and whether a person sees the difference, which nobody was asked.

### 5.29 A comparison and a snapshot are always answered (I-12)

**A-121 · A page that cannot be drawn ends the wait for it** ✅ *2026-12-04*
**Steps** `ctest -R "a comparison ends when|a comparison's page pushed out|a snapshot there will not be"`.
**Expect** **A comparison** at *appearance* with one page the engine cannot draw: it ends, not cancelled, that pair compared by its text, one raster counted missing and the status line saying so. Its page pushed out of a full queue: asked for again, none missing. **A snapshot** of a page that cannot be drawn: told once as failed, the clipboard untouched, and the next one ordinary. Of a page edited while it waits: the same. **While an edit lands on ANOTHER page: copied.** **If it fails** S3.
**Result** Two cases of `tst_comparison` and one of `tst_snapshot`, in three parts. **On the code before the fix all three were red**: the comparison never ended, a failed snapshot said nothing, and one waiting while another page was edited was lost (below, I-12). **Controls:** three planted faults, all caught.

### 5.30 A thread ends without touching what is gone (I-15)

**A-122 · No thread of the product, or of any case, reads its `thread_local` storage after it was given back** ✅ *2026-12-05*
**Steps** `ctest -R "WorkerThread|thread_local of our own"`, and every Windows suite whole, in both presets.
**Expect** `core/WorkerThread` keeps `std::thread`'s contract: runs elsewhere, joined, moved while it runs, its captures let go of when it ends. **25 `std::thread`s that asked Qt for their thread fault 25 times as they end, and 25 `WorkerThread`s none; the same of 25 that ran a regular expression.** A `thread_local` of our own with a destructor faults on either kind, and is caught (convention 26). **And no case of the six Windows suites leaves one:** `tests/support/ThreadStorageCheck` is compiled into each, writes over what libgcc frees, counts a faulting thread end, and fails the process naming the case. **If it fails** S3.
**Result** Every suite green with the check in it. **With `std::thread` put back under the same name, 101 cases failed:** 71 of `ui.composition.`, 14 `render.`, 14 `ui.`, one `platform.`, one `unit.` `bench_pipeline --stage5` under `gdb`, which died at once before, ended normally three times of three. **Controls:** five more planted faults, all caught -- captures kept until the join, a join that does not wait, the check made blind, a case's own fault not told to it, and **I-11's first form** (a `QByteArray` kept per thread in the rasterizer), which no test of ours could see the day before.
**What it does not see** a destructor that reads a freed number, which is wrong and faults nowhere; and a thread still ending when the process does.

**A-123 · `layer-lint` refuses a `std::thread` in a layer** ✅ *2026-12-05*
**Steps** `ctest --preset gates -R "std_thread|std_jthread|std_async"`.
**Expect** Refused: a member, a construction, a template argument, `std::jthread`, `std::async`. Clean: `std::thread::id`, `std::this_thread`, `hardware_concurrency` and the words in a comment. **If it fails** S3.
**Result** Six cases, and the tree clean.


### 5.31 An edit reaches the screen while strokes outrun the tile (I-16)

**A-124 · The scheduler keeps a tile a view cancels and asks for again, and hands on one an edit reached** ✅ *2026-12-05*
**Steps** `ctest -R "outdated subscribers alone"`.
**Expect** A tile in the engine that an edit reaches goes, once and under its own revision, to the outdated subscribers -- cancelled by its holder or not -- and to no ready subscriber and not into the cache. Cancelled with no edit: to nobody. Superseded by a PAGE COMMAND: to nobody. An edit that does not reach it, then its holder cancelling it and asking again at the new revision, as a view does at every revision: the same job, the engine asked once, delivered and kept. One an edit reached, asked for again: not taken back. **If it fails** S3.
**Result** One `unit.` case, seven sections.

**A-125 · The view shows an edit while the engine draws its page, and draws nothing twice** ✅ *2026-12-05*
**Steps** `ctest -R "an edit made while its page is drawn|an edit on another page while a page is drawn"`.
**Expect** The fake engine holds page 1's tiles (`tests/ui/ShellFixture.h`). An edit on page 1, its tile in the engine, and a second edit: the tile the engine was drawing is put up in place of the older one, painted, and replaced in its turn by the newest. An edit on page 2 while page 1's tile is in the engine: that tile is drawn once and shown, and nothing superseded of page 1 is left. **If it fails** S3.
**Result** Two `ui.` cases. **The measurement it stands for** is `bench_surface --stage6` (*A2 at Stage 6*, `Tech-Stack-Plan.md` §3.3): edit-to-pixels p95 **161 … 201 ms** against 9.9 … 11.3 s for the code before in the same hour.
**Controls:** nine planted faults, all caught -- the view not subscribed; the outdated tile dropped as before; a page command making it outdated; it handed to the ready subscribers too; a cancel with no edit making it outdated; no job taken back (the I-13 rule as it was); one an edit reached taken back; one taken back but left cancelled; one taken back and kept out of the cache though the asker would keep it.
**What it does not cover:** whether a person sees a difference; the real engine's timing, which the bench reads and no case does.

### 5.32 `fuzz_rewrite`'s bound on its work (I-18)

**A-126 · `fuzz_rewrite` skips the corpus's densest file, and every input it admits is bounded work** ✅ *2026-12-06*
**Steps** `ctest -R "object bound"` (`[S8-A-126]`, `[run-serial]`).
**Expect** `ordinary/annots-900.pdf`, whole and with its `startxref` broken so the reader repairs it (the soak's input needed a repair), is skipped by the target's bound (`kFuzzMaxRewriteObjects`, `tests/fuzz/RewriteFuzzBody.h`): no copy and no finding. **The control:** with the bound lifted, as the replay runs it, the same file makes every way's copy (`kRewriteWays`, seven since T7). Every other corpus file the bound admits -- `text-900.pdf` among them, with all its copies -- runs the body in under **2 s** in `x64-release` (1 s until I-22: that budget was this machine's, and the soak runs on CI's runner, 2.2 times slower; 2 s there is about 11 s in the soak, inside its 30 s `-timeout`); unoptimized (10 s) and under ASan (30 s) the case proves the run ends and grades no speed. **If it fails** S3.
**Result** One `unit.` case, two sections. `x64-release`: **156 corpus files admitted, the slowest `text-900.pdf` at 130 ms**; green in both full runs of 2026-12-06 (2405/2405 each), 21.8 s whole in `x64-debug`. **Controls:** three planted faults, each caught -- the object check removed (the skip fails, and the budget on `annots-900.pdf` at 2,104 ms); the bound at 20,000 (the budget, 2,097 ms); the replay's lift ignored (the control's five copies fail). **The replay alone stayed green under the third** (2,084 copies against its floor of 1,000), which is why this case carries the control. **Re-read 2026-12-09 (I-22):** T7's two profile ways each walk every page, and `text-900.pdf` through the body rose from 130 to 482 ms here; run 48301787466's Windows job read it at **1,060 ms**, red against 1 s. With the budget at 2 s: 458 ms here, green; **its control**, the budget planted at 400 ms, red at 474 ms. **Re-read 2026-12-10 (T11):** the body's eighth way, a conforming copy, walks every page three times and writes twice; with it on every admitted input `text-900.pdf` read **894 ms** here and **11,911 ms in `x64-debug`, red against its 10 s** in T11's first full run -- and 894 ms here is about 2 s on CI's runner. **Not a looser budget:** the conforming way has its own bound, `kFuzzMaxConformingObjects` (1,024), under which it runs (the replay, unbounded, still runs it on every file); after it, **448 ms here and 5,985 ms in `x64-debug`**, `text-900.pdf` admitted with the other seven ways.
**What it does not cover:** the soak's instrumentation, which only the soak has -- the budget is the shipped build's, chosen from the ratio `annots-900.pdf` measured (2.2 s here, 26 s there); and a mutation that is admitted and costs more than its seed per object (the soak's repaired input cost 1.4 times its seed there, and 1.2 times here).

### 5.33 What makes a copy linearized is a reader's test, not a word (I-19)

**A-127 · A copy whose first object only mentions `/Linearized` is not taken for a linearized one** ✅ *2026-12-09*
**Steps** `ctest -R "only mentions Linearized"` (`[S8-A-127]`).
**Expect** A hand-built document whose object 1, a font the page uses, holds `/Linearized` four ways -- as a name (`/Encoding /Linearized`, the soak's shape), as a key with no length, as a key whose `/L` is not the file's, inside a string -- is copied every one of `fuzz_rewrite`'s ways -- five at T4, seven from T7 (`kRewriteWays`) -- and each copy verified (`tests/fuzz/RewriteFuzzBody.h`). The case first proves the plain copy's first object IS that font and holds the word, or it would prove nothing. **The controls:** a linearized copy verified as a plain one, and a plain one as a linearized one, are each refused by `error.rewrite.verifyFailed` `linearization`; and a linearized copy one byte longer than its `/L` says is refused. **If it fails** S3.
**Result** One `unit.` case, two sections, 37 assertions. **Run red before the fix:** 12 assertions failed -- all four forms, three checks each -- and the controls held. **The soak's own input** (`crash-c7acd945…`, 5,364 bytes, from run 48079555005's artifact), replayed through the body in `x64-release` by a temporary case not kept: before the fix *"VERIFY: error.rewrite.verifyFailed linearization (packed 0, linearized 0, version 0)"*, the soak's message; after it, five copies verified. **A planted fault:** the verify's test with the `/L` comparison removed, so that a key alone makes a claim -- caught, 7 assertions: both key forms, three checks each, and the control one byte longer than its `/L`. Green in both full runs of 2026-12-09, on incremental builds: `x64-release` 2440/2440, `x64-debug` 2440/2440; and in CI, run 48224282843 on `7d1f62b`, under `portable-asan` (1348/1348, no sanitizer report) and on Windows (2440/2440).
**What it does not cover** (convention 19): what PDFium or any other reader makes of such a first object -- `tests/render/tst_copyengine.cpp` draws the corpus's copies, not these; and a first object that is a stream with a `/Linearized` key, which no case builds (the `/L` comparison refuses it as it refuses a dictionary).
### 5.34 A dangling reference in a packed copy that keeps its numbers (I-20)

**A-128 · No object a packed copy adds takes a number a dangling reference names** ✅ *2026-12-09*
**Steps** `ctest -R "dangling reference names"` (`[S8-A-128]`).
**Expect** Every corpus file, whole and cut at half and nine tenths, copied PACKED WITH ITS NUMBERS KEPT: each copy its own verify accepts, and every number the source names and does not define names nothing in the copy either. **If it fails** S3.
**Result** One `unit.` case: **274 copies, 8,723 dangling references met, 0 failures.** **Run red before the fix:** `fuzz_rewrite`'s replay found it (I-20) -- `minimal.pdf` and `a2-text-page.pdf` cut, refused by `reach` -- and the case's control is the skip undone (P22), which fails it. **What it does not cover** (convention 19): a linearized copy, always renumbered, which writes a dangling reference `null` (D8-4).

### 5.35 The licence gate judges what the build installs (I-21)

**A-129 · A port of a non-default feature is blocking when this build has it** ✅ *2026-12-09*
**Steps** `ctest -R "^gates\.license_audit\."` -- three cases over `manifest-feature-port.json`, which declares a GPL port only under a feature `extra`.
**Expect** **Blocking** when the installed tree holds it (`installed_feature_gpl`) and when the build names `extra` (`named_feature_gpl`); **a warning** when neither (`unbuilt_feature_gpl_warns`, the control: declared and not built is not a breach). And `checks` on this tree: *"clean -- 22 components"*, HarfBuzz one row, under `subsetting`, as `MIT-Modern-Variant AND MIT`. **If it fails** S2.
**Result** All three pass, and the gate's other thirteen with them; `checks` clean, 22 components. **Run red before the fix:** HarfBuzz planted as `GPL-3.0-only` in a copy of the map, with the installed tree, the old gate said *"clean -- 21 components"* with the planted licence a warning; the new one *"2 blocking"*. **Controls P15, P16** -- the installed tree not counted, the build's features not read -- each fail one case. **What it does not cover:** the CI `gates` job, which has no installed tree and is given no feature: there the map alone judges, as before, and a feature's port is a warning until a build installs it.

### 5.36 A copy holds the document once (I-23)

**A-130 · The snapshot shares the open file's buffer, and a pass's update makes one buffer of its size** ✅ *2026-12-10*
**Steps** `rawpage_tests "[S8-I-23]"` -- `export/images-every-kind.pdf` handed to `DocumentRewriter::Source::open` as a `QByteArray`; `make` under *Standard* and with no pass.
**Expect** The file's buffer NOT detached (the source holds a reference, not a copy); with a pass, what the writer read is the source and the update with its capacity equal to its size; with none, the source byte for byte. A-60 holds the bound itself. **If it fails** S2.
**Result** Passes. **Controls** -- T9's P8 (the source deep-copying what it is handed) and P9 (`prepared` grown by `+=` from a copy) -- each red; before the fix the case could not compile (no `QByteArray` source), and its capacity check is what `+=` fails. **What it does not cover:** the bound itself, A-60's, run by hand; libstdc++'s `reserve` giving exactly what is asked is what the capacity check leans on.

### 5.37 A JPEG libjpeg stops on loses nothing (I-24)

**A-131 · The rows a damaged JPEG decoded are kept, the stop is said, and nothing is lost to the jump** ✅ *2026-12-10*
**Steps** `rawpage_tests "[S8-A-131]"` -- the soak's input rebuilt from its seed, not committed: `ordinary/image-dct-rgb.pdf`'s JPEG with 43 bytes of 0xFF inserted 814 bytes in, cut at its length.
**Expect** The header still reads (`dctInspect`); the decode comes back with `DctInfo::stopped` -- libjpeg's `error_exit`, not a warning, or the case would prove nothing about the jump -- and every row, the first the undamaged image's and the whole not; the undamaged image decodes with no stop. **On Windows**, 2,000 decodes of it hold less than a tenth of 2,000 row buffers more live heap (convention 23); **under `portable-asan`** LeakSanitizer judges the process instead, and that half does not run. **If it fails** S2.
**Result** Passes; **0 bytes** of live heap over the 2,000 decodes. **Linux half:** green under `portable-asan` in run 48393390778 on `799e9a0` (0.18 s), with no `LeakSanitizer` line in the job's log. **Run red before the fix:** 576,000 bytes, 288 a decode. **Controls**, each red: the row buffer made in the `setjmp` frame again (P1, 576,000 bytes); a stop not said (P2); the rows kept before a stop dropped (P3). **What it does not cover** (convention 19): a stop before the last row -- this input's is in `jpeg_finish_decompress`, after every row (measured), so the kept-rows path is reached with all of them; and the encoder's jump, which no input reaches (it is given samples it checked), changed by the same rule.

---

### 5.38 What veraPDF found the claimed copies were not (I-26)

**A-132 · Each of I-26's nine readings, repaired where a repair can answer it and refused where none can** ✅ *2026-12-11*
**Steps** `rawpage_tests "[S8-I-26]"`, `"[A-61]"` and `"[A-66]"`; then A-65's sweep and `check-verapdf.py --claims` over its copies.
**Expect** A damaged page tree written again flat, the copy claimed and read with no fault, and a SOUND three-level tree keeping its seven nodes; a part-2 page given the resources it inherits, and part 1 -- which has no such rule -- and a page with its own left alone; a layer configuration's `/AS` out and its name kept; a signature's sizeless widget given an empty appearance at 1b and not at 2b, which exempts it; a FileAttachment's file listed in the catalog's `/AF`, and the same copy with every `/AF` misspelt reported as `embeddedFileRelation` `AF`; `pdf:Trapped` out of a 2b copy's packet and kept in an X-4 one; properties admitted by name (Trapped in no part, XMP 2005's Rating and InstanceID in parts 2 and 3 only) and by namespace elsewhere; JPEG 2000 data read as a JP2 file -- a sound one passes, each of eight faults named; `latin-embedded.pdf` refused for `fontGlyphs` alone at every part while its sibling `cjk-embedded.pdf` claims. veraPDF passes every claimed copy. **If it fails** S1.
**Result** Passes -- 9 cases under `[S8-I-26]`; A-61's 50 rows; A-66's 24 plants; the sweep 150, 166 and 166 claimed; veraPDF 1.30.4 on this machine *"claims: 482 copies judged; 0 claim what they are not"*. **Controls** (`i26_plants.py`, each one change, the unit binary rebuilt and its exit code read): **ten plants, nine red at once** -- each of the five new rules' `add` taken out (P1 … P5), part 2's JPEG 2000 reading (P6), the packet read by namespace again (P7), every attached file taken as associated (P8), a FileAttachment's file not listed (P9) -- and **P10, the layer `/Order` not completed, GREEN until a case was added** (a TinyPdf file whose `/Order` leaves a group out: the corpus has none), then red; the sources byte-identical after. The changed portable files compile under the sanitizer job's flags with `-Werror`. **What it does not cover** (convention 19): a rule's truth beyond veraPDF 1.30.4's reading of it; the Linux faces CI embeds (the local run embeds Windows' Arial) -- CI's read of the fix's push, run 48633218652, was the rest of A-65, and gave the same 482 of 482; a form XObject that inherits its page's resources (veraPDF passed every copy that has one; no rule reads it).

### 5.39 Stage 5's copy and snapshot read the permission to copy (I-27)

**A-133 · A document that does not permit copying gives the clipboard nothing** ✅ *2026-12-11*
**Steps** `rawpage_composition_tests "[S8-I-27]"`.
**Expect** `owner-empty-user.pdf`: `edit.copy` over the whole document and a snapshot band each refused by
`error.export.copyForbidden` in the status bar, the clipboard as it was; a document that permits copying snapshotted.
**Result** Passes. **Run red before the fix:** the copy reached the selection and the snapshot asked for its raster. Planted
back: the copy's check taken out (P14) and the snapshot's (P15), each red. **What it does not cover** (convention 19): a
comment copied to paste as a comment and pages copied between documents, allowed by decision (D8-25 as built).

### 5.40 What a copy says of itself (I-35)

**A-134 · A copy says RawPage made it, and is dated only when it holds changes its file does not** ✅ *2026-12-12*
**Steps** `rawpage_tests "[S8-I-35]"`; and A-65's sweep, whose copies now carry the producer.
**Expect** Through `CopyRunner` and the unit suite's backend, with a fixed clock, on `export/meta-disagree.pdf`: an unchanged
copy says `RawPage <version>` in `/Producer` and `pdf:Producer`, every date and every other field and custom key as the file
has them; an edit undone, not dated; an unsaved edit, the clock's second in `/ModDate`, `xmp:ModifyDate` and
`xmp:MetadataDate`; a clock answering an invalid time dates nothing; an empty producer writes none; a copy discarding the
metadata discards the producer with it and its verify accepts that; an estimate stamped as a copy is. `meta-xmp-only.pdf`
and `minimal.pdf` gain an Info dictionary holding the producer alone. Every claimed PDF/A copy says it in both halves.
**If it fails** S2 (a documented behaviour wrong, as I-35).
**Result** Passes -- 2 cases, 184 assertions; A-65's sweep **150, 166 and 166 claimed, as before the change**, each claimed copy's
producer checked in both halves (+482 assertions). **Run red before the fix:** every copy kept its source's `/Producer` and
date (M-02's five, read by pypdf). **Controls** (`i35.json`, each one change, the unit and render binaries rebuilt and their
exit codes read): **eleven, all red** -- `produce` writing no Info dictionary (P1), the wrong producer (P2: the copy's own
verify refuses it), the wrong producer with that verify blinded (P3: the cases catch it themselves), no packet (P4), the
runner's `start` and `estimate` handing no stamp (P7, P8), an invalid clock still dating (P9), the producer step moved after
the discard (P10: the ORDER planted, not a line removed), and an unchanged copy dated (P11, the half where it must not fire);
P5 and P6 are A-135's. P4 and P10 leave A-65 green -- a conforming copy's repair writes its packet from the Info dictionary,
and A-65 discards nothing -- and A-134 catches both. **What it does not cover** (convention 19): the shipped backend --
A-135; a document read by repair (its complete section was not read for the date).

**A-135 · The shipped backend composes the copy's date beside an unsaved edit only, and leaves none behind** ✅ *2026-12-12*
**Steps** `rawpage_render_tests "[S8-I-35]"`.
**Expect** `DocumentBackendImpl::rewriteSource` with a stamp, a real `CommandJournal`: unchanged, the producer -- read
first-party and by PDFium -- and the file's date; after a rotation, the stamp's date in `/ModDate` and `xmp:ModifyDate`; then a
compose through the very sink with no date set -- what an extract's snapshot and the screen's update are -- carries the file's
date, and so does a snapshot taken with no stamp.
**Result** Passes -- 31 assertions. **Controls:** the snapshot composed undated (P5) red; the date left on the sink after the
compose (P6) **GREEN first** -- the case's last check took a snapshot, which sets the sink's date itself -- so the check was
added that composes through the sink with no date set, and P6 was red. **What it does not cover:** the optimizer's surface
(`MainWindowOptimize`) -- the copy it makes is `CopyRunner`'s, A-134's.

### 5.41 The wheel and an unfocused control (I-34)

**A-136 · An unfocused dropdown or number box is not stepped by the wheel, and the column under it scrolls** ✅ *2026-12-12*
**Steps** `rawpage_ui_tests "[S8-I-34]"`.
**Expect** A column taller than its scroll area holding a combo box, a spin box and a decimal one: **the control** -- no guard
installed, each steps under a wheel it does not have the focus for, the defect; with `ui::WheelGuard` installed, none steps
and the column scrolls further at each; each has `Qt::StrongFocus`; a focused combo box and spin box still step and the
column stays; the guard gone with its object, Qt's wheel is back.
**Result** Passes -- 4 cases, 24 assertions. **Controls** (`ui3.json`): **four, all red** -- the guard taking no wheel (W1), taking
it and passing it to nobody (W2: the column did not scroll), taking a focused control's too (W3), the wheel still taking the
focus (W4). **What it does not cover** (convention 19): that the product installs it -- `app::Application`'s constructor does,
and no suite builds that application; a wheel from the window system -- these are sent, which is why the guard passes a wheel
on itself rather than leaving it to Qt (its header). The walk sees both.

### 5.42 A dialog's opening size (I-33)

**A-137 · A dialog of ours opens at its content's size, capped to its screen; one its code sized, and Qt's own, are left** ✅ *2026-12-12*
**Steps** `rawpage_ui_tests "[S8-I-33]"`.
**Expect** *Optimize PDF* and *Recovery* (nine documents): **the control** -- with no sizer each opens at Qt's size and
something in it scrolls; with `ui::DialogSizer`, each opens in each dimension at its content's size, or the cap -- the screen's
available area less the window's frame, **read by the case, not the sizer** -- where the content is larger, never below Qt's;
resized to its content size, nothing in it scrolls; shown again, the size it was left at. A dialog of ours that sized itself
keeps its size; Qt's message box is not covered.
**Result** Passes -- 3 cases, 18 assertions; offscreen, *Optimize PDF*'s content **2289×808** (its options needed 1,364 pixels
where the hint gave them 991: the dialog shares its width 3:2), *Recovery*'s 520×1299, the cap 796×796. **Controls:** six --
no resize (S1), the content from the hint alone (S2: the options still scrolled), Qt's dialogs covered (S3), a self-sized dialog
resized (S4), a cap of two thirds (S6) -- **red**; S6 was planted only after the case read its cap from the sizer itself and
would have agreed with it. **S5, a flag of the filter's own for "the first show", GREEN** -- the rule's own resize marks a
dialog sized (`Qt::WA_Resized`), which already keeps a second show alone -- **so the flag was taken out** as a check nothing
can see. **What it does not cover:** the product's install (`app::Application`); a size on `QT_QPA_PLATFORM=windows` at 150 %
-- offscreen metrics are about twice Windows' (`CLAUDE.md` -> *Traps*); the other 35 of the 37 dialogs opened one by one --
the rule covers each by its class name (`DialogSizer::covers`) and these two are the ones whose bodies scroll.

### 5.43 The line between the ribbon's groups (I-32)

**A-138 · A line between each two neighbouring groups and nowhere else, at 1 and 1.5, in both themes; captions bold** ✅ *2026-12-12*
**Steps** `rawpage_ui_tests "[S8-I-32]"`.
**Expect** The shipped ribbon, every tab, expanded and narrowed to 640 so groups collapse: one line per two neighbouring
groups, in the gap -- never in a group -- one logical pixel wide, inset four pixels from the top and down past the caption row;
rendered at 1 and 1.5 with each theme's `Border` colour, the line in that colour at its top, middle and bottom and none beside
the row's two ends; every caption bold, at its size and disabled as before.
**Result** Passes -- 2 cases, 1,731 assertions: 9 pages, 80 lines, 43 collapsed groups among them. **Controls:** six, all red --
no line painted (R1), one after the last group (R2), inside the right-hand group (R3), in `QPalette::Dark` (R4), captions
plain (R5), a line stopping above the caption row (R6). **What it does not cover:** the ribbon read by a person on
`QT_QPA_PLATFORM=windows` at 150 % -- the walk; the theme set process-wide (the cases set the page's own palette, so no later
case inherits one).

### 5.44 A copy that is not written is told in red, in the last action's slot (I-37)

**A-139 · A refused or failed copy, export or print raises the red banner at the top; a cancel does not; a copy written takes it down** ✅ *2026-12-13*
**Steps** `rawpage_ui_tests "[A-139]"`; `rawpage_composition_tests "[I-37],[exportproduct][A-74],[printproduct][A-80],[conformanceproduct][A-65]"`.
**Expect** The bar alone: conditions shown, then *copy written*, *copy not written*, *open failed* and *copy written* again -- each replacing the last action's banner and none of the conditions, always first; *copy not written* in the failure colour where a condition is the tint (both halves, convention 22); the slot kept by a tab switch's clear, and a condition shown twice replacing only itself. Through the product: *Reduce Size* aimed at a file another tab holds -- red, first, naming it, the status bar's same words, the *copy written* bar gone; a cancel -- nothing red; its own file -- red; a copy written -- red gone, *copy written* shown. An export refused for a document's permission (pictures, then images), a print refused for it, a PDF/X copy's colours and a conforming copy aimed at a held file -- each red with its words; a replace declined, an export cancelled and a conforming copy not kept -- none; an export written after a refusal takes it down.
**Result** Passes -- the bar's case (`tst_documentchrome`) and the optimizer's (`tst_optimizeproduct`), and the assertions added to A-74's export case, A-80's print case and A-65's conformance case (`[I-37]`). **Run red before the fix** in the sense that matters: the status bar's words were the only thing any case read. **Controls** (`i37_plants.py`, each applied, built -- exit code read -- run and restored): the red banner never shown (P1), a cancel painted red (P2), a copy written leaving the red banner (P3), no shared slot -- one banner per kind only (P4), the slot not on top (P5), *copy not written* in the condition tint (P6), the image export's refusal (P7), print's (P8) and a PDF/X copy's colours (P9) each on the status bar alone, *copy not written* not window-scoped (P10), an export written leaving the red banner (P11) -- **all eleven red**; P8 and P11 read back failing at the very assertion written for them. P7's first run did not build (the runner's own edit) and was re-run. **What it does not cover** (convention 19): a copy, an export or a print stopped part-way for a reason other than a cancel -- those branches call the same `tellCopyFailed`, and their cancel halves are graded; the banner's look on the real desktop at 150 %, in both themes -- the user's, on this issue's close.

---

### 5.45 The Flatten dialog remembers what it was asked to bake (M-05's observation)

**A-140 · `documents/flattenTargets` is declared, the dialog opens on it, and OK writes it back** ✅ *2026-12-14*
**Steps** `rawpage_tests "[A-140]"`; `rawpage_ui_tests "[A-140]"`; `rawpage_composition_tests "[A-140]"`; and the two census cases that name every Documents row, `ctest -R "Stage 3 keys are declared|Documents page's recovery folder"`.
**Expect** The key in the Documents group, `both` by default, kept in the file by name (`flattenTargets=fields`), read back after a reload, and a token no build wrote (`none`) read as the default -- never as nothing ticked; a Preferences choice of `both`, `comments`, `fields`, each with its own catalog key in both locales. The dialog's two boxes open on the targets it is handed and `targets()` says what they say, none when neither is ticked, which OK refuses. Through the window: opened on the key; OK refused with nothing ticked writes nothing and runs nothing; *Comments* alone, OK, writes `comments` and runs one flatten; the next dialog opens on it. **If it fails** S3.
**Result** Passes -- one `unit.` case (`tst_stage3settings`), one `ui.` case (`tst_flattendialog`, three sections), one `ui.composition.` case (`tst_flattenproduct`); the two census cases name the new row after `documents/conformanceTarget`. **Controls** (`plants_a110.py`, each applied, built -- exit code read -- run and restored): the shell not writing the targets back (P5), the dialog ticking both whatever it is handed -- through the dialog's case (P6) and through the window's (P6b), the key stored under another token (P7) -- each red. **What it does not cover** (convention 19): the dialog is never `exec()`d offscreen, so OK's button reaching `tryAccept` is A-44's bound and M-05's; the Preferences page drawing the row is the generated page's. **Walked by hand by the user 2026-12-14 and passed** (no M-case; steps handed over in the session): on the release build, a copy of `export/flatten-annots.pdf` -- the boxes opened on both, then on what the last OK said, across a restart; nothing ticked refused and not remembered; the Documents page's row read and changed, and the next dialog opened on it.

## 6. Manual verification — you run this

Eleven cases, **each on copies** in `tests\manual\<case>\`, each asking for a
judgement no assertion makes. **Walk each at the task that makes it walkable**, not at the end:

| Walk at | Cases |
|---|---|
| **T5** | M-01 |
| **T6** | M-05 |
| **T9** | M-02, M-03 |
| **T11** | M-04 |
| **T12** | M-08 |
| **T13** | M-07 (**P-3 open**) — **closes 8a** |
| **T15, T16** | M-06, the Word half first |
| **T17** | M-09 |
| **T18** | M-10 |
| **T19** | M-11 |

Three things about the state you will be walking, so a planned absence is not reported as a defect:

- **An optimized or PDF/A copy is a second file; your tab stays on the first** (Q1 ✅).
- **The steps name controls by what they do.** The labels are read from `res/ribbon.json` and the catalog and
  written in when a walk is handed over, not guessed here.
- **Bring your own files** where a case says so (P-7). They stay in `tests\manual\`, which is not in the history.
  **Before any walk that uses a chord, its chords are swept for system-wide hotkeys** (`CLAUDE.md` → *Traps*) —
  `Ctrl+P`, `Ctrl+D` and `Ctrl+Shift+S` here.

---

**M-01 · Metadata and Revert** ✅ *signed off by the user 2026-12-12*
- **Goal** What you type is what other programs show.
- **Pre** T5. Copies of `meta-disagree.pdf` and one of your own PDFs in `tests\manual\M-01`; P-2.
- **Steps**
  1. `Ctrl+D` on the first; read how the two disagreeing titles are shown. Change the title and the keywords; save.
  2. Open it in Acrobat (File › Properties) and look at Explorer's *Details*.
  3. On your own file, change the author only; save; compare in Acrobat everything else that was there.
  4. On a file of four pages or more -- your own, or a copy of `assembly/odd-count-17.pdf` -- move three pages, then revert.
- **Expect** The disagreement is plain before the edit and gone after it; Acrobat shows your values and a modification date of the save; nothing else in your file's properties changed; revert asks, and the pages are back where the file has them.
- **If it fails** Note the field and the program; a field lost from your own file is S1.
- **Walked 2026-12-12 by the user** on the release build of `7b0d4dc` (`rawpage` unchanged since T13's `cbf9db6`; ninja had
  no work), copies in `tests\manual\M-01`, its chords swept first with `RegisterHotKey` -- `Ctrl+D`, `Ctrl+S`, `Ctrl+Shift+U`
  and `Ctrl+Z` free, the sweep's control (`Ctrl+Shift+F12`, taken by the sweep itself first) reported held (1409). Every step
  as expected, the user's word. **Read back with pypdf:** `meta-disagree.pdf` saved incrementally, its title, author and
  keywords one value in both halves, `/ModDate` and `xmp:ModifyDate`/`xmp:MetadataDate` the save's second (16:31:32 +08:00),
  every other Info and XMP field as generated. **Deviation:** step 4 cannot be walked on a one-page file, so it was walked on
  a copy of `assembly/odd-count-17.pdf` -- three pages moved, reverted, the file on disk still `C17-0001` … `C17-0017` in
  order -- and step 3 first on that copy too (five Info keys, no packet), then **again on the user's own file**, a 22-page,
  55 MB Canva export with an XMP packet and a custom Info key (`/containsAiGeneratedContent`): its revision before the save,
  cut at its first `%%EOF`, against the file after -- Info changed in `/Author` and `/ModDate` alone, `/Trapped` and the
  custom key kept; the packet differing in `dc:creator` and the two dates alone, every other line byte for byte; 3,732 bytes
  appended. Step 4 named no file until this walk; it now names one of four pages or more.

**M-02 · The copies in other readers** ✅ *signed off by the user 2026-12-12*
- **Goal** D8-34's last oracle: files we packed, renumbered and linearized, in readers that are not PDFium.
- **Pre** T9. Copies of `refs-every-kind.pdf`, `merge-a.pdf`, `layers.pdf` and two of your own in `tests\manual\M-02`; P-2.
- **Steps**
  1. Save each optimized with *Lossless*, linearized; make one unsaved change first and undo it afterwards in the tab.
  2. Open each copy in **Acrobat** and **Firefox**; follow bookmarks and links, open the layers and fields.
  3. In Acrobat, look at *Fast Web View* in the properties.
- **Expect** No repair message anywhere; everything works as in the original; *Fast Web View: Yes*; the tab kept its name, its undo and its own file.
- **If it fails** Note the reader, the file and what is missing; anything missing is S1.
- **Walked 2026-12-12 by the user** on the release build of `7b0d4dc` (`rawpage` unchanged since T13), copies in
  `tests\manual\M-02`: `refs-every-kind.pdf`, `merge-a.pdf`, `layers.pdf` and two of the user's -- a 22-page Canva export
  (PDF 1.4) and a 79-page pdfTeX paper -- each given a page turn (`Ctrl+R`) left unsaved, then *Optimize* from *Lossless*,
  packed and renumbered, *Fast Web View* ticked, *Compatibility* PDF 1.7. Its chords swept first with `RegisterHotKey` --
  `Ctrl+R`, `Ctrl+Z`, `Ctrl+O`, `Ctrl+D` free, the sweep's control (`Ctrl+Shift+F12`, taken by the sweep itself first)
  reported held (1409). **Steps 1 and 2 as expected, the user's word** -- each copy in Acrobat 26.3 and Firefox with no repair
  message, bookmarks, links, page labels, fields and layers as the original, each tab its own name and `Ctrl+Z` turning its
  page back. **Step 3: *Fast Web View: Yes* on four, *No* on `layers (optimized).pdf`** -- **Acrobat's size, not the writer:**
  qpdf 11.9.1 finds all five linearized (`tests/gates/check-linearization.py`, its controls behaving), and of qpdf's own
  linearizations Acrobat said *No* to `layers.pdf`'s and *Yes* to `merge-a.pdf`'s; of four further controls of `layers.pdf`
  -- passed through the controls' script unchanged, padded past 6 KB, without its `/AS`, without `/OCProperties` -- only the
  padded one read *Yes*. Every linearized file of 3,864 bytes or less read *No* in this Acrobat, of 4,694 or more *Yes*; our
  copy is 2,946 bytes (2,951 made again after I-35's fix). **Read back:** `qpdf --check` no error in any copy, each packed
  (2 … 89 object streams), each holding the unsaved turn; the three corpus originals byte-identical to the corpus, the
  user's not modified. **Raised:** I-33 and I-34 by the user, I-35 by the read-back -- all three fixed the same day
  (`08dcd2b`, A-134 … A-137); `layers (optimized).pdf` made again at 21:16 on that build says *RawPage 0.1.0* and the
  second it was made.

**M-03 · A 200 MB scan made smaller** ✅ *signed off by the user 2026-12-13*
- **Goal** The roadmap's emphasis: whether what is left is still worth reading.
- **Pre** T9. `make-scan.py`'s file **and a real scan of yours** in `tests\manual\M-03`.
- **Steps**
  1. Look at the audit; does it say what you would have guessed?
  2. Estimate with each profile; stop one estimate with *Stop*. **The dialog is modal and stays in front while it
     estimates, so no other tab can be reached then**: work in another tab while a copy is WRITTEN instead -- *Reduce Size*,
     or *Save As…* with no fresh estimate, shows the non-modal *Writing the copy…* window, whose *Cancel* stops it.
  3. Save *Standard* and *Smallest*; read a page of each at 100 % and 200 % beside the original.
- **Expect** The estimate is the size you get; the window never stalls; *Standard* reads as the original does at 100 %; *Smallest* is visibly softer and still legible.
- **If it fails** Note the page and the profile; a page that no longer reads at *Standard* is S2.
- **Walked 2026-12-13 by the user** on the release build of `3441af6` (ninja had no work), in `tests\manual\M-03`, its
  chords swept first with `RegisterHotKey` -- `Ctrl+O`, `Ctrl+Tab`, `Ctrl+1`, `Ctrl+M`, `Ctrl+=`, `Ctrl+-`, `Ctrl+0`,
  `Ctrl+W` free, the sweep's control (`Ctrl+Shift+F12`, taken by the sweep itself first) reported held (1409). **Every step
  as expected, the user's word**, walked twice, the second time with a file of the user's. **`scan-200.pdf`** (`make-scan.py
  --megabytes 200`: 62 pages, 202,712,571 bytes, 47 grey and 15 colour JPEGs at 2480 × 3508): the audit in 0.5 s; estimates
  *Lossless* 202,700,530 bytes (0.5 s), *Standard* 27,615,902 (13.1 and 13.4 s), *Smallest* 8,355,954 (8.2 and 8.5 s); a
  *Standard* estimate stopped by *Stop* 11.8 s in (`error.rewrite.cancelled`). The copies saved were each made again rather
  than written from the estimate (`copy: made for`), each its estimate's size: *Standard* 27,615,902 -- A-60's, before I-35's
  fix gave a copy its own `/Producer`, was 27,615,854 -- with its pictures at 1240 × 1754 (150 ppi), *Smallest* 8,355,954 at 794 × 1123 (96 ppi), every
  picture still JPEG; *Reduce Size* after *Smallest* was saved wrote a file SHA-256-identical to it, and before, with the
  setting M-02's saves left (*Lossless*), 202,700,530 bytes in 0.6 s. **The user's file:** a 22-page Canva presentation, 55,568,536
  bytes, PDF 1.4, 119 pictures (96 Flate, 23 JPEG) -- **not a scan** (P-7 is optional): estimates *Smallest* 30,374,813 (18.0 s),
  *Lossless* 54,794,659 (9.2 s), *Standard* 41,497,234 (20.4 s); *Standard* saved from its estimate (`copy: wrote the
  estimate`, 55 ms), the other two made again, each its estimate's size. **Refused as it should be:** twice a copy aimed at
  `scan-200 (optimized).pdf` while a tab held it (`error.rewrite.targetOpen`), nothing written. **Read back with pypdf:** every
  copy 62 or 22 pages, PDF 1.7 or 1.5, `/Producer` *RawPage 0.1.0*. **Deviation:** step 2 had asked for work in another tab
  WHILE an estimate ran, which the modal dialog does not allow (`ui/shell/MainWindowOptimize.cpp`, `dialog.exec()`); the
  user confirmed it and the step was reworded to the build the same day. The copies' *Cancel* was not pressed (no `copy:
  cancel asked` in the log) -- the cancel walked is the dialog's *Stop*; A-60 graded the copy's cancel (90 ms).

**M-04 · A PDF/A copy** ☐
- **Goal** What an archive's reader says of it, and whether the report is one you could act on.
- **Pre** T11. Copies of `report.pdf`, `transparent-page.pdf` and two of your own in `tests\manual\M-04`; P-2. **If you can reach Acrobat Pro or another validator, its Preflight is step 4** (P-5).
- **Steps**
  1. Check each against PDF/A-2b; choose violations in the list.
  2. Save each as PDF/A-2b and as 1b; read what each report says it changed.
  3. Open the copies in Acrobat; look for its notice that the file claims PDF/A.
  4. *(With a validator)* Validate the PDF/A copies, and an X-1a copy of a CMYK document.
- **Expect** Each violation takes you to its place and says what is wrong in words; a copy with a claim is recognized by Acrobat; a file that could not be made conforming says why and claims nothing; the page of `transparent-page.pdf` turned into a picture is named, reads well and can be searched.
- **If it fails** Note the file and the rule; a claim a validator rejects is S1.

**M-05 · Flattened comments and fields** ✅ *signed off by the user 2026-12-14*
- **Goal** That a flattened page is the same page, in readers that draw comments their own way.
- **Pre** T6. Copies of `annots-mixed.pdf`, `flatten-fields.pdf`, `flatten-annots.pdf` (the one fixture with replies) and a commented file of yours in `tests\manual\M-05`, with untouched copies in `before\` to compare against -- a save appends over the walked copy; P-2.
- **Steps**
  1. Open each in Acrobat first, unflattened, and look. Close them in Acrobat before step 2 -- a file it holds open fails the save.
  2. Flatten the comments in RawPage (Create › Optimize › *Flatten*, *Form fields* unticked); undo; redo; flatten the fields (*Comments* unticked); save. **The tab must end flattened**: a save of a tab its undo left unchanged writes nothing.
  3. Open in Acrobat and Firefox: is it the picture from step 1? Does the comment list show none?
- **Expect** The same picture; nothing left to click but links; undo brought every comment and its replies back; the report said how many replies went.
- **If it fails** Note the comment and the reader; one that vanished instead of being baked is S1.
- **Walked 2026-12-14 by the user** on the release build of `91fb266` (ninja had no work), copies in `tests\manual\M-05`, the
  corpus three byte-identical to the corpus when copied, its chords swept first with `RegisterHotKey` -- `Ctrl+O`, `Ctrl+S`,
  `Ctrl+Z`, `Ctrl+Y`, `Ctrl+Shift+Z`, `Ctrl+W`, `Ctrl+Tab` free, the sweep's control (`Ctrl+Shift+F12`, taken by the sweep
  itself first) reported held (1409). Four files: `annots-mixed.pdf`, `flatten-fields.pdf`, **`flatten-annots.pdf`, added**
  (below), and the user's 22-page Canva presentation given two notes and a reply in Acrobat (saved by it at 16:08). Each
  flattened *As shown on screen*, all pages, nothing hidden removed. **Every step as expected, the user's word** -- the
  pictures the same in Acrobat 26.3 and Firefox, nothing left in Acrobat's comment list. **The reports** (the product's log,
  `flatten: baked …`): `annots-mixed.pdf` baked 8, 0 replies; `flatten-annots.pdf` baked 20, **2 replies**, the label's
  layer-off square handed to the command as hidden by its layer; the user's file baked 3, **1 reply**; `flatten-fields.pdf`
  baked 9; each pass with nothing to flatten refused by `error.flatten.nothing`. **Read back with pypdf:** every save
  appended, the bytes before it the corpus file's or the user's 16:08 file's to the byte, each flattened page one content
  stream more; left on the pages -- `annots-mixed.pdf` the link alone, still to page 2; `flatten-annots.pdf` exactly the
  label's five on page 1 (`hidden`, `no-view`, `layer-off`, `no-appearance`, the link) and none on pages 2 … 4, the three
  notes' words in no part of the new revision; `flatten-fields.pdf` `bare` and `approval` alone in `/Fields`, `/CO` empty;
  the user's file none on any page. The pictures were judged by eye; A-40 holds the pixels. On `flatten-annots.pdf` an undo
  after the save went back past it (*"an undo went back past the last save -- the document checkpointed"*) and the redo
  returned the tab to the file. **Deviations:** (1) `flatten-annots.pdf` added -- `annots-mixed.pdf` has no reply, so
  *"the report said how many replies went"* had no file to be seen on; the case's *Pre* now names it. (2) **The first pass
  ended three files on an undo** and saved none of them (`Ctrl+S` on an unchanged tab writes nothing), so their first step 3
  looked at the originals; the read-back caught it from the recovery journals, the user finished step 2 the same afternoon
  and walked step 3 again on the saved files. Step 2 now says the tab must end flattened. **Observed, not raised:**
  `documents/flattenTargets` (D8-33, §4's table) is declared by no `SettingsKeys.def` row and read by nothing --
  `ui/dialogs/FlattenDialog.cpp` opens with both *Comments* and *Form fields* ticked every time; the user's at 8a.

**M-06 · In Word, Excel and PowerPoint** ☐ — the judgement half of §3.2
- **Goal** Whether you would rather edit this than retype it.
- **Pre** T15 for Word, T16 for the rest. `report.pdf`, `invoice.pdf`, `slides.pdf` and **two real documents of yours** in `tests\manual\M-06`; P-1.
- **Steps**
  1. Export each to Word with each engine; open both; edit a paragraph, add a row to a table, change a heading's style.
  2. Export the invoice to Excel; sum a column.
  3. Export the slides to PowerPoint; move and retype a text box.
  4. Export one to HTML and open it in Firefox; one to RTF and open it in Word.
- **Expect** No program offers a repair; text flows when you edit it; tables are tables; the column sums; no doubled text behind a moved box. **Say which Word engine you would choose for each file, before I tell you the scores.**
- **If it fails** Note the file, the engine and the program; a repair prompt is S2.

**M-07 · On paper** ☐ — **needs P-3**
- **Goal** The roadmap's *print to a physical printer*.
- **Pre** T13 (step 5 after T17); **a printer, duplex if possible (P-3)**. Copies of `refs-every-kind.pdf`, `boxes.pdf`, `odd-count-17.pdf` and a commented file in `tests\manual\M-07`.
- **Steps**
  1. `Ctrl+P`; print pages 2 to 4, *actual size*; measure something on the sheet with a ruler.
  2. Print *fit* and *shrink only* of a page larger than the paper; look at the edges.
  3. Duplex, both edges; a tray other than the default.
  4. Print `odd-count-17.pdf` as a booklet at print time; fold it. **If it is duplex, walk Stage 7's M-04 with the same paper.**
  5. Print with comments; with the summary after.
- **Expect** The ruler agrees within 1 mm; nothing cut off at *fit*; the sides turn the right way; the booklet reads in order; what came out is what the preview showed; the text is as sharp as you expect from this printer.
- **If it fails** Photograph the sheet beside the preview; a wrong order or side is S2.

**M-08 · Reading while it exports** ✅ *signed off by the user 2026-12-14* — the judgement half of §3.1
- **Goal** A2 at Stage 8 judged by the person scrolling.
- **Pre** T12. `text-900.pdf` and `pages-900.pdf` in `tests\manual\M-08`; the 150 % monitor.
- **Steps**
  1. Export all of `text-900.pdf` to PNG at 600 dpi; meanwhile scroll, zoom and search `pages-900.pdf`.
  2. Cancel; look in the folder.
- **Expect** Scrolling feels as it does with nothing running; the progress keeps moving; cancel is immediate and says how many files it made.
- **If it fails** Note when it stalled; A-103's figures are recorded beside your judgement.
- **Walked 2026-12-14 by the user** on the release build of `3cd701a` (ninja had no work; the commits after the binary's
  build changed documents only), copies in `tests\manual\M-08`, each SHA-256-identical to the corpus when copied, the
  pictures into an empty `out\`. Chords swept first with `RegisterHotKey`: `Ctrl+O`, `Ctrl+Tab`, `Ctrl+F`, `Ctrl+G`,
  `Ctrl+=`, `Ctrl+-`, `Ctrl+0`, `Ctrl+1`, `Ctrl+2`, `Esc` free; **`F3` and `Shift+F3` held by another program (1409)**, so the
  walk stepped through hits with `Ctrl+G`; the sweep's control (`Ctrl+Shift+F12`, taken by the sweep itself first) reported
  held. Create › Export › *Image*: PNG, 600 dpi, *All pages (900)*, `{name}-{page}`; while it ran, `pages-900.pdf` in the
  other tab scrolled with the wheel, zoomed (`Ctrl+=`, `Ctrl+-`, `Ctrl+0`, `Ctrl+2`) and searched (`glyph`, `Ctrl+G`).
  **Every step as expected, the user's word.** **From the product's log:** the run started 16:37:32.755 (*"900 page(s)
  into 900 file(s) at 600 dpi"*) and ended 16:38:49.939 (*"133 file(s) written, 133 of 900 page(s) -- cancelled"*), 0.43 s
  after the last file's write time -- the click itself is not logged, so how soon after it the run stopped is the user's
  judgement alone. **Read back with Pillow:** 133 files, `text-900-001.png` … `text-900-133.png`, contiguous, every one
  decoding whole, RGB, 4961 × 7016 at 600 ppi (an A4 page at 600 dpi), 4.47 … 4.56 MB, 133 distinct; no partial file;
  about 1.7 pages a second. The two PDFs unchanged after the walk. The settings left: `convertFrom/exportFormat=png`,
  `exportColourSpace=rgb`, `exportDpi=600`. Nothing raised.

**M-09 · The comments summary** ☐
- **Goal** Whether you could send it to someone.
- **Pre** T17. `comments-many.pdf` and a reviewed file of yours in `tests\manual\M-09`; P-2.
- **Steps**
  1. Filter the Comments pane to one author; make each of the four layouts.
  2. Follow ten connector lines by eye. Read the crowded page.
  3. Save one; open in Acrobat. Open the CSV in Excel.
- **Expect** The filter is respected; each line leads to its comment; the crowded page is still readable; Acrobat shows it the same; the CSV's rows are whole.
- **If it fails** Note the layout and the page; a comment missing is S1.

**M-10 · The comparison report** ☐
- **Goal** Whether the report tells someone who did not run the comparison what changed.
- **Pre** T18. The report pair of `corpus/compare/` and two versions of a document of yours in `tests\manual\M-10`; P-2.
- **Steps**
  1. Compare; make the summary page and the annotated report; follow five links.
  2. Save the report; open it in Acrobat; look at its comment list.
- **Expect** Each change is where the report says, in words you would have used; Acrobat lists them as comments by *RawPage comparison*; neither input changed.
- **If it fails** Note the change; one missed on the corpus pair is S1.

**M-11 · Dragging out** ☐
- **Goal** Dropping into other programs, which the harness cannot do.
- **Pre** T19. `table-ruled.pdf` and `text-a4.pdf` in `tests\manual\M-11`; P-1.
- **Steps**
  1. Select a paragraph; drag it into Word. Select the table; drag it into Excel.
  2. Drag a snapshot rectangle into PowerPoint. Drag three thumbnails onto the desktop's folder `tests\manual\M-11\out`.
  3. Select text by dragging, ten times, starting inside an old selection and outside one.
- **Expect** Formatted text, cells, a picture, and a PDF of three pages; the document never asks to be saved; selecting never turns into dragging when you did not mean it.
- **If it fails** Note the program; a document changed is S1.

---

## 7. Known caveats — verify, do not assume broken

Behaviours that look like defects and are not. **A wrong row here is worse than a missing one.**

| Looks broken | Is |
|---|---|
| **The tab still shows the old file after *Save As Optimized*** | Correct — D8-2 (Q1 ✅) |
| **`Ctrl+S` makes a file slightly larger than the change** | Correct: the date (D8-9, Q8 ✅), and Save appends unless `documents/saveMode` is `full` |
| **An optimized copy of a small file is hardly smaller** | Correct — nothing to take; the audit says where its bytes are |
| **An image was left alone although it is large** | Read the report's reason: its colour space, or it would have grown (D8-14) |
| **A font kept its full program** | A form names it, and somebody may type in that form (D8-15) |
| **A PDF/A-1b page cannot be zoomed sharply** | Correct — that page used transparency, and the report names it (D8-12) |
| **A file is refused a PDF/A claim over one font** | Correct — its licence forbids embedding, or no installed face matches (D8-15) |
| **The signed contract's copy has no signature** | Correct — no rewrite can keep one (D8-35) |
| **Word's conversion differs from run to run or is not offered** | It is Word's; and it needs Word installed |
| **Printing a 900-page document takes a while to reach the printer** | Correct — it is pixels (Q5 ✅), sent as they are made |
| **Chrome and Edge show the copies exactly as RawPage does** | Not evidence — both are PDFium |
| **`Ctrl+P` does nothing** | Another program may hold it as a system-wide hotkey (Stage 5's I-17) — try `RegisterHotKey` on it |

---

## 8. Issue log

Numbered `I-nn`, **this stage's own namespace**. Each entry carries its mechanism, why the suite
missed it, and the control that was run red before the fix — the shape every earlier stage's log uses.

| # | Sev | Title | State |
|---|---|---|---|
| **I-01** | S2 | **A comment on a hidden layer was still drawn.** An annotation may name an optional-content group or membership in `/OC`, and is not to be shown when that is off (ISO 32000-1 12.5.2). PDFium 153 never reads the key and no API of its lets a caller say it, so hiding a layer in the Layers pane (Stage 7 T17, D7-9) hid its page content and left its comments, and a layer the file itself hides did the same from the first tile. **Why the suite missed it:** no corpus file had an annotation with `/OC` before Stage 8 T1; `assembly/layers.pdf`'s layers hold page content alone. **How it was found:** looking at `flatten-annots.pdf`'s first render before keeping it. **The fix** (`Stage7-Assembly-Plan.md` D7-47(n)): the view-only section the engine is handed, which Save never writes, also writes each annotation whose layer is off with `NoView`, and each whose layer is off in print without `Print` -- the one thing PDFium does read. The window then treats it as a comment its flags hide (D6-27): not clicked, no pop-up, not erased, let go if it was selected, and listed in the Comments pane as hidden. **Found inside the fix:** PDFium's form layer judges a FIELD by its screen flag even when printing, so a field on a print-only layer, which printed before, would have gone from paper; `PdfiumRasterizer` now lets each field's print flag decide while a page is drawn for paper. **Cost:** none in a document with no annotation on a layer. In one with any, every command and every show or hide walks each page's annotations on the UI thread: **82 ... 93 ms at 900 pages and 9,000 comments** (measured once, a build of `annots-900.pdf` with 1,000 of them on a hidden layer), against 1.2 ms for the section without the walk. Recorded, not fixed: no real document of that shape is known here. **Bounds:** an encrypted document is read by PDFium alone (D2-6), so its comments are drawn whatever their layer, as its layers cannot be shown or hidden either; what Acrobat does has not been looked at | ✅ **Closed 2026-12-03**, the day it was found -- the user's instruction. A-111, A-112; 15 planted faults, all caught, one only after its case was strengthened |
| **I-02** | S3 | **Merging a layer was refused when an annotation written INLINE in its page's `/Annots` was on it** -- `error.save.verifyFailed`, `annotations:<page>`, the document untouched and the person told. The merge repoints every reference to the merged group, the inline annotation's `/OC` with them (D7-47(d)), and the verify compared that page's listing with the entries as they were READ; an entry held by value is then another value. **And where another edit of that page's comments came before the merge it was accepted, and wrong:** the listing was written again from the values as read, so the comment went back onto the layer merged away, and the same comparison passed it. Older than the stage (Stage 7 T17). **Why the suite missed it:** no corpus file with layers has an annotation on one, and T17's merge case ran no other command beside the merge. **Found by** A-111's first run, whose second page holds its annotations inline. **The fix:** the merge is composed LAST, over everything the compose writes (I-03), what the annotation commands write themselves goes through the same map, and `MutationSinkImpl::reconcile` reads an inline entry through it too, so it still refuses any other difference | ✅ **Closed 2026-12-03**, the day it was found -- the user's instruction. A-113, A-114; 14 planted faults, all caught, one (a check that accepts any inline entry) only after A-113 gained its third case |
| **I-03** | S2 | **A page duplicated in the same session as a merge kept its content AND its comments on the layer merged away, and nothing said so**; a page turned in that session, with its `/Properties` written in the page, had the second of the two commands refused (`error.edit.notShown`). No list names a merged group any more, so what stayed on one is drawn always and follows no layer. **Mechanism:** `composeLayerEdits` repointed the file's objects FIRST, and each later step started from the disk's value -- a duplicate's page and its comments are copies of it, and a rotation is written only where nothing is pending, so it was dropped and the verify refused. Either order of the two commands did it, the document being composed whole each time. Older than the stage (Stage 7 T17), and needing no inline annotation. **Why the suite missed it:** as I-02. **Found by** A-113's first run, on the code before the fix: the rows whose comments are ordinary objects | ✅ **Closed 2026-12-03** with I-02, by the same change. A-113, A-114 |
| **I-04** | S2 | **A merge undone AFTER A SAVE brings the layer back empty.** The layer is listed again under its name and everything that was on it -- page content and comments -- stays on the layer it was merged into, on screen and in the next save; nothing says so. Undone before a save it is exact. **Mechanism:** the merge is the model's list of merges applied to the disk's objects; a save writes them, the undo empties the list, and nothing remembers which references the merge had moved -- the survivor's own content names it the same way. Seen in every arrangement A-113 ran across a save, and left out of that case by name. Older than the stage (Stage 7 T17). **The fix:** a save that has a merge in force composes its state once more with none, and the sink keeps what each object the merges changed would be without them (`MutationSinkImpl::withoutMerges`) and READS it as that (`XrefTable::readAs`). Everything then starts from what was on which layer, as before any save, and the merges in force go over it last (I-02's order); an undo is a smaller set of merges, and writes back what it no longer moves -- an object a Save As dropped, when its own undo brings it back. **Cost:** one more compose at a save that has a merge of this session in force, not measured; none otherwise. **Bound:** as any undo, it ends with the session -- the file itself does not say what was merged | ✅ **Closed 2026-12-04** -- A-117, A-118 |
| **I-05** | S2 | **A comment deleted, the file saved whole (Save As), and the delete undone: the undo is refused.** The comment does not come back, and undo being in order, nothing before it can be undone either. `Stage7-Assembly-Plan.md` D7-29 says such an undo brings back what the rewrite dropped, and for a page it does. Only a comment that was an object of its own in the file: one written inline in its page comes back. No layer is involved. **Mechanism:** `MutationSinkImpl::insertAnnotations` asks whether the number is in use in the file as saved, where the rewrite left it free, and never the file kept from before. **Why the suite missed it:** Stage 7's A-124 undoes a page delete and an added highlight, not a comment's delete. Found by A-113, which held the refusal until the fix. Older than the stage (Stage 7 T6). **The fix:** `MutationSinkImpl::generationHeld` -- the generation of an object the file holds, or one a rewrite dropped -- is what an insert and an edit of a comment ask, and what every reference the sink writes to an object the document already had is at. **No other command had it:** A-116 runs all 43 | ✅ **Closed 2026-12-04** -- A-115, A-116 |
| **I-06** | S3 | **CI's `qpdf` step refused two files the suite wrote from `corpus/export/operators.pdf`**, and so stopped the job before A-16's two steps: `assembly-063.pdf` and `rewrite-63.pdf`, *"content, offset 194: EOF while reading token"* -- 667 files, 2 failed, 5 inherited, run **47120248035** on `2128541`. **Nothing in the product:** that fixture's second page ends inside a string on purpose, and both files hold that stream byte for byte. `check-qpdf.py` accepts a damaged source's damage only in a file NAMED after its source (Stage 7 guide I-13), and the two suites named only `corpus/malformed/`'s so. **Why it was missed:** T1 added a damaged page outside `malformed/`, and the judge runs only in CI. **The fix:** `tst_fullwriter` and `tst_assembler` name `corpus/export/`'s outputs after their source too, and `ci.yml` says where the sources are; a failure counts still unless `qpdf` refuses the source as well. Checked here against a stand-in, which is not `qpdf` | ✅ **Closed 2026-12-04** -- the same step **succeeded** in run **47132383513** on `c23b76f`, and the script fails its step on one file `qpdf` refuses and its source does not explain. Read from the step's conclusion: that job's log, with the count of files, was lost with its runner (I-07) |
| **I-07** | S3 | **CI's runner was lost inside A-16's linearization step, and the job's log with it**: run **47132383513** on `c23b76f`, *"The hosted runner lost communication with the server"*, the step begun at 15:22:11 and the job ended at 16:08 -- the first time the step had run. **Nothing in the product: the script's own control.** `check-linearization.py` promised *one hint bit changed* and tried the FIRST byte of the hint stream first. That is the high byte of a 32-bit count, so the changed copy said 16,777,216 objects more in each of its 12 pages; `qpdf` 11.9's `checkHPageOffset` uses the table's count and not its own, and `lengthNextN` looks every one up and keeps a warning for each that is not there. **Established by reading `qpdf`'s source, not by a reproduction** -- there is no `qpdf` here, and the lost runner said nothing. **Why it was missed:** the two stand-ins accept everything or refuse everything, so nothing here ever read the number the control wrote (convention 7). **The fix:** the copy is written with uncompressed streams and the LOWEST bit of that count is changed, one object more or less; the step runs under a 4 GB memory limit and five minutes, because a wrong table of OURS could do the same from T4 on; and A-16's two steps each run whatever the judge before them said. `gates.judges.linearization_control_is_off_by_one` hands the script a stand-in that reads the count; three plants -- the high byte again, the stream left compressed, no change at all -- each turn it red | ✅ **Closed 2026-12-04** -- run **47156593310** on `6499126`: the three controls behaved in under a second (A-16) |
| **I-08** | S3 | **I-06's fix stopped five of the suite's files from reaching `qpdf`, and the step stayed green over it.** CI judged **662** files in run 47156593310 against 667 in 47120248035, and the five missing are the Save As rewrites of `corpus/export/conform/`'s files. `tst_fullwriter` took a path's FIRST folder, so `export/conform/good-a1b.pdf` was to be kept as `rewrite-export-conform/good-a1b.pdf`, in a folder that does not exist, and its `keep` ignored the copy that failed. `tst_assembler` compares the whole folder and lost none. **Nothing in the product:** run 47120248035 judged all five sound and no product code has changed since. **Found by** comparing the two logs' file lists, not by a red. **The fix:** the whole folder is compared, and `keep` fails the case when its copy does: with the old name it names the five files, with the new one 147 rewrites are kept against 142 | ✅ **Closed 2026-12-04** -- run **47245141045** on `3c4bda4`: *"721 file(s), 0 failed, 7 inherited"*, the 667 and A-115's 54 |
| **I-09** | S2 | **A comment edited, then deleted, or its page deleted, then SAVED -- a plain Save too -- and the delete undone: it came back without the edit, and nothing said so.** The window showed it moved or recoloured; the file had it as it was before, and the next edit of it could have its save refused (`error.save.verifyFailed`). Only where the edit had not been saved before the delete. A link's new target went the same way. **Mechanism:** a save writes an edit only where a page lists the comment, and `MutationSinkImpl::adopt` then dropped EVERY edit as written. **Why the suite missed it:** every undo across a save was of one command, and its file was judged by what the sink composes -- no case read the file against the model. Found inside I-05's fix, which would have put such comments back wrong rather than refused them. Older than the stage (Stage 6 T5; a page's, Stage 7 T2). **The fix:** a save drops only the edits and targets of comments some page lists; and the dictionary an edit starts from is found for one listed again and not yet saved | ✅ **Closed 2026-12-04** -- A-115 |
| **I-10** | S2 | **A page command on a file whose pages are not at generation 0 wrote `/Kids`, a page's `/Parent` and an article's ring naming them at generation 0**, where a reader that holds to ISO 32000-1 §7.3.10 finds no object: the pages. PDFium reads by number and shows nothing wrong, and so does our own reader. What Acrobat does was not looked at. Such files come from writers that reused a freed number; **no corpus file is one**. **Why the suite missed it:** both readers it has ignore the generation, and `qpdf` was never given such a file. Found by A-115's check that every reference is at its object's generation. Older than the stage (Stage 7 T2). **The fix:** the sink writes each at the generation the object has, and `ReferenceRepair` closes a ring with the references that were in it | ✅ **Closed 2026-12-04** -- A-115 |
| **I-11** | S3 | **On screen, a page with a tiling pattern shows it out of step along the edges of the viewer's tiles, and some glyphs on a tile's edge are cut or stand a pixel off.** Nothing that is saved is wrong. Each 256-pixel tile of a page against the same page drawn whole: at 288 dpi `ordinary/tiling-pattern.pdf` has 43,886 pixels over 8 levels (the most 255) and `text-a4.pdf` 24,738 (137); at 144 dpi 9,680 and 4,362. **Mechanism:** PDFium lays a tiling pattern's cells out in one of two ways, by whether a cell fits the part of the object the region cuts, and the two do not line up; and what is drawn at a region's very edge is drawn without its neighbours. Both are the engine's, met again by T2's bands, which were drawn with a margin for it (D8-20(b)); the viewer's tiles had none. **Why the suite missed it:** the golden suite draws each page whole, and the tile cases use a drawn stand-in for the engine or pages with no pattern. Older than the stage (Stage 2 T10). **Found by** A-17's first run, then measured on the viewer's own grid. **The mechanism was half of it:** PDFium stamps a letter of up to 50 pixels as a picture, and one whose origin lies LEFT of the region lands a pixel from where it lands in the page, so every tile that cut a word drew its first columns wrong; one pixel of margin left 24,333 of `text-a4.pdf`'s 24,738 at 288 dpi. **The fix, on the user's instruction:** `PdfiumRasterizer` draws every region -- a tile, a band, a snapshot -- with a margin and gives back what was asked for: one pixel each side, 50 on the left, and the size of the page's largest pattern cell where it has one (`pdf/render/PatternCells`, which asks `ContentWalker`). Never past the page, so a page drawn whole is as it was and no golden baseline moved. **The export's own margin is gone with it** (D8-20(b)). **Cost:** 5 to 9 % a tile (`Tech-Stack-Plan.md` §3.3). **Found inside it, in the fix's own first form:** the buffer it draws into was a `thread_local` with a destructor, which this toolchain runs after the storage has been freed; `bench.render.a2_stage5` crashed on it once in `x64-debug`, and a debugger then every time (convention 26, `Implementation-Plan.md` §1.5). **What is left:** an encrypted document (Stage 10's), a page inserted since the file was opened, until it is opened again, and a cell over 512 pixels in a region that is no tile | ✅ **Closed 2026-12-04** -- A-120, A-17 |
| **I-12** | S3 | **A comparison whose page cannot be drawn waits for ever, and a snapshot's failure is never told.** `ComparisonView`'s `RasterBridge::fetch` waits on the comparison's thread for a raster's delivery, and the scheduler delivered only rasters that were drawn: one that failed, was dropped by a full queue or was superseded by an edit was answered by nothing. So `rastersMissing`, and the status line that names it, are never reached that way, and cancelling is the only way out. `LoupeRaster`'s snapshot has the same shape: `failed()` is emitted for an invalid raster, which the scheduler does not deliver, though its header says a failed raster is DELIVERED. Read in the code while T2's job met the same silence, **and reproduced 2026-12-04**: the comparison never ended. **A third fault was beside them**: a snapshot waiting while an edit landed on ANOTHER page was lost, because the scheduler moves its request to the new revision and the snapshot knew it by its old one. **Why the suite missed it:** no case made an engine fail under either. Older than the stage (Stage 5 T13, T10). **The fix, on the user's instruction:** both listen for their own ticket's answer (`RenderScheduler::subscribeConsumed`, D8-20(d)), which comes whatever became of it; one dropped by a full queue is asked for again. **Left as it was:** the loupe and the comparison's overlay, which keep their tiles and are told of none that failed -- a page that cannot be drawn stays blank there | ✅ **Closed 2026-12-04** -- A-121 |
| **I-13** | S3 | **A tile cancelled while the engine was drawing it, and asked for again before it finished, was never delivered**: the second ask joined the cancelled job and was dropped with it, and its place stayed as it was until something else asked. Scrolling away and straight back is the shape of it. **Mechanism:** `RenderScheduler::enqueue` joined any job with the same request, a cancelled one still running among them. Text jobs had been kept from it since Stage 7 T3; tiles had not. **Why the suite missed it:** each of the cases cancels a tile, or joins one, and none does both to one in the engine. Older than the stage (Stage 2 T11). Found by reading the scheduler for T2's cancel. **The fix:** a cancelled job in the engine is not joined. **Amended by I-16 (2026-12-05):** it is taken back, and delivered; one an edit reached is still not | ✅ **Closed 2026-12-04**, in T2 -- A-119, red with the join put back |
| **I-14** | S3 | **One column of `bench_pipeline --stage8` stalled for 691 ms, once, and its cause is not established.** A-19's first set, run 3, `pages-900.pdf` beside the 300 dpi export: viewport max 690.9 ms, the export stopped for 621.7, one band 118.8 ms, and viewport tiles that take 0.27 ms in the engine took up to 116. The p95 of the same column was 12.0. **What was looked at:** everything in the engine was slow at once, which looks like the render thread not running rather than one long job; the Windows event log has nothing; Process Lasso, which runs on this machine and lowers the priority of every bench a second after it starts, did nothing else in that minute. **The bench was then given a line for it** -- the slowest engine job, how long its thread ran of it, and how many jobs took over 50 ms -- and **none of the 84 columns of the same workload run since has a job over 50 ms** (36 of 30 s, 8 of 10 s, 40 of 4 s; 12 of the first and all of the last with ProBalance off). The shape is Stage 7 guide I-39's, in another program. **Caught once since, 2026-12-04, 23:45, in the code as it was before I-11's fix**: `text-900.pdf` beside the 300 dpi export, viewport maximum 414 ms, the export stopped for 418, three engine jobs over 50 ms, the slowest 179.8 **with its thread running 0.0 of them**. So the engine was not computing: the render thread was not on the processor, or was waiting. Nothing else in the bench enters the engine, and the pump was late in the same moment (5.3 ms against 0.1), which points at the machine; what did it is not established. Process Lasso's log has no line after 17:32, and the event log has nothing | ☐ **Open** -- the user's to close on that reading; read for in each later run of A-19 and at T13 and T20 (A-103) |
| **I-15** | S3 | **Every thread the product started for itself, and that had used Qt, ended in a fault nobody could see.** A `std::thread` that has asked Qt for anything of its thread (`QThread::currentThread()` is enough, and a queued call asks), or run a regular expression, is looked after by `thread_local` objects inside `Qt6Core.dll`. With this toolchain such a thread is winpthreads', and winpthreads gives back its `thread_local` storage BEFORE Windows tells the DLLs that the thread is ending; Qt then looks for what it kept, is handed new and empty storage, and follows a null pointer. **Measured 2026-12-05: 300 threads of 300, with nothing done to the heap**; a regular expression's stack is read where it was freed, and faults only once that has been written over. **Corrected from the day before**, which said it needed the heap to have written there and so had not been met outside a debugger: it was met by every such thread, every day, and Windows runs those destructors inside an exception guard of its own, where the fault ends with whatever Qt had left to destroy. `gdb` stops on it because a debugger is told first. **What it did to a person:** nothing known. **Why the suite missed it:** nothing in the process is told. **Fixed, 2026-12-05, on the user's instruction:** `core/WorkerThread` -- `std::thread`'s interface, its captures let go of as it ends, made on a `QThread`, which is a thread Windows starts and whose storage goes last, with a dispatcher that does nothing in place of Qt's -- in place of all nine (the render worker, the export's consumer, the search workers, the folder search, the index's releaser, the comparison, the merge, a save's check, the single-instance server); `layer-lint` refuses another (A-123); and `tests/support/ThreadStorageCheck` makes every Windows suite fail on one (A-122), which also sees I-11's first crash. **Not cured, and not curable so: a `thread_local` object of our own** (convention 26). Older than the stage (Stage 1, the single-instance server; Stage 2 T11, the render worker). Found 2026-12-04 in I-11's fix | ✅ **Closed 2026-12-05** |
| **I-16** | S3 | **Drawn fast on a page that already carries hundreds of drawings, a stroke is seen many seconds late.** `bench_surface --stage6` -- a pencil stroke every 100 ms for 30 s on page 450 of `pages-900.pdf`, through the shipped panes -- reads edit-to-pixels **p95 9.0 … 11.2 s, max 11.2 … 13.6 s**, in ten runs with tiles of 256 and of 512, before I-11's fix, after it and after I-15's. **The recorded figure was 201 … 505 ms (2026-10-20) and had not been re-read.** Stage 6's last commit, `db09265`, reads 0.63 and 0.77 s (max 5.3 and 6.2) on the same machine in the same hour, its UI thread held 130 … 136 ms by each stroke against 13 now. Older than the stage. Found 2026-12-05, trying 512-pixel tiles. **Mechanism, traced per edit:** for the first 15 s every edit is seen within the second; the edited row's tile costs more as the strokes pile into it, and once it passes the 100 ms between two strokes only every fifth edit is seen, each half a second late, and the rest wait for the strokes to stop. Each edit, one tile entered the engine and ended **cancelled**. `TilePresenter::setDocument` cancels every tile the view waits for at each revision and asks again at once -- the tile in the engine among them, which the edit did not reach and which `RenderScheduler::documentChanged` had just re-keyed to the new revision to keep (Stage 6 T4). Since I-13's fix the ask did not join a cancelled job in the engine: the tile was finished for nobody and drawn again from the start, so no tile of the edited row ever finished. Stage 7 T4 took the check off the UI thread, and the strokes came at their full ten a second; the annotated page's tile cost (`DW-4`'s first cause, `Deferred-Work.md`) is what they outran. **A second, smaller part:** a tile an edit DID reach while it was drawn was dropped, though it shows the edit before -- newer than anything on screen. **Why the suite missed it:** each case cancels a tile or edits under one, and none does both; the bench's figure had not been read since Stage 6. **The fix, on the user's instruction:** (1) an ask for a job cancelled in the engine takes it back -- delivered, drawn once -- unless an edit reached it (`RenderScheduler::enqueue`, `Stats::revived`), which amends I-13's fix; (2) a tile an edit reached while it was drawn goes, once and under its own revision, to the new **outdated** subscribers alone (`subscribeOutdated`) -- never as a tile, never into the cache -- and the view puts it up in place of an older one where it still waits for that place. Not for a page command, whose engine cannot be named. **After it:** **p95 161 … 201 ms, max 0.60 … 1.11 s** in three runs; (1) alone, 231 … 234. Still outside the guide's 100 and 250 -- what is left is the tile's cost | ✅ **Closed 2026-12-05**, on the user's instruction -- A-124, A-125, A-119 amended |
| **I-17** | S1 | **A file whose cross-reference table had to be rebuilt lost its document information in every save** -- title, author, dates -- in D3-6's forced Save As, in Stage 7's rewrite and in a Stage 8 copy, while the screen showed it: ten of `corpus/malformed/`'s files, `xref-missing.pdf`, `junk-before-header.pdf`, `startxref-past-eof.pdf` and seven more. Every page drew as before. The guide's S1 because a copy lost something its report does not name. **Mechanism:** `pdf/cos/XrefRepair` rebuilt a lost trailer with `/Root` and `/Size` alone; PDFium's own repair reads the file's `trailer` dictionaries and kept `/Info`, so the two readers disagreed on the document information and only the engine's was shown. **Why the suite missed it:** every earlier check of a rewrite of such a file compares pixels (Stage 7 guide A-122, I-13), and `/Info` draws nothing; the first test to compare what the backend READS of a copy with its source was T4's (`tst_copyengine`, A-24's third row). **How it was found:** that test, its first run: 28 copies of 7 files with metadata empty. **The fix:** a rebuilt trailer takes `/Info` and `/ID` from the file's last readable `trailer` dictionary (`XrefRepair.h`); the repair report is unchanged. **The control:** `setTrailerRecoveryForTesting(false)` gives the trailer of before, and the regression case `[S8-I-17]` then fails; A-25 proves with it that I-17 is the ONLY change to Stage 7's bytes. | ✅ **Closed 2026-12-05**, on the user's instruction to fix it inside T4 -- `unit.xref repair a rebuilt trailer keeps the Info and ID ...` (`[S8-I-17]`), A-24, A-25 |
| **I-18** | S3 | **The first soak of `fuzz_rewrite` timed out on a mutation of the corpus's own `annots-900.pdf`, and nothing in the product was wrong.** Run **47645584252** (the nightly `fuzz-soak.yml`, 2026-12-06, on `8f468dd`): *"libFuzzer: timeout after 36 seconds"* against `-timeout=30`. The input was that file with one object's header renumbered and some 2,800 bytes of its last streams, the cross-reference stream among them, changed, so the reader repaired it. The run's slow unit, 26 s, was the seed itself, byte for byte (SHA-1 `29c9d1a0…`). The other seven targets ran their 600 s clean, and no sanitizer reported. The stack ended in `DocumentRewriter::verify` → `comparable` → `without`: where the time was when the alarm rang, not a loop. **Mechanism:** the body's one bound was 1 MiB of INPUT, and its work is linear in the OBJECTS the reader finds. `annots-900.pdf` packs 10,824 objects into 682 KB of object streams, and each of the five ways writes about 3.5 MB, reopens it three times, walks it and compares every object. Measured in `x64-release` through the body: 2.2 s for the seed, 2.7 s for the soak's input. The same generator at 100, 225, 450 and 900 pages gave each verify 21, 58, 107 and 216 ms, and each make 12, 29, 56 and 112 ms: linear, so no algorithm of the pipeline's is at fault. The soak's ASan, UBSan and coverage multiply it by about twelve. **Why it was missed:** the replay runs the body over the corpus with no instrumentation and grades no time. The per-push job passes no `-timeout` (libFuzzer's default is 1,200 s), and its log of T4's push, run 47524922950, shows the cost without remarking on it: 30 s to load 87 seeds, then 880 inputs in 61 s. **The fix:** a second bound, on the objects the reader finds (`kFuzzMaxRewriteObjects`, 2,048, `tests/fuzz/RewriteFuzzBody.h`). An input over it is skipped, which is `annots-900.pdf` alone of the corpus; `text-900.pdf` and `pages-900.pdf`, 1,848 objects each, still run. The replay lifts the bound and runs every corpus file whole, as before: 785 inputs, 2,104 copies. **The controls:** three planted faults, each run red (A-126). **The soak over the fix**, run **47654686651** on `ee91e21` (dispatched, 600 s): all eight targets clean, `fuzz_rewrite` *"Done 7714 runs in 601 second(s)"*, its slowest unit 0 s and peak RSS 900 MB, against the red run's 803 runs before its timeout and 26 s; no configure retry fired. CI's 60 s job on the same commit, run 47654685808: 1,341 runs against 880. | ✅ **Closed 2026-12-06** -- A-126 (`[S8-I-18]`) |
| **I-19** | S3 | **A sound plain copy was refused as linearized because its first object MENTIONED `/Linearized`.** Run **48079555005** (the nightly `fuzz-soak.yml`, 2026-12-08, on `ee91e21`): `fuzz_rewrite` aborted, *"rewrite invariant violated: VERIFY: error.rewrite.verifyFailed linearization (packed 0, linearized 0, version 0)"*, after 5,409 runs; the other seven targets ran their 600 s clean and no sanitizer reported. The input, 5,364 bytes, was a four-page document whose object 1, a font, the mutation had given `/Encoding /Linearized/WinAnsiEncoding` (libFuzzer's *"CMP- DE: "/Linearized""*). **Mechanism:** `DocumentRewriter::verify` decided whether a copy claims linearization by searching the TEXT of its first object, from `obj` to `endobj`, for `/Linearized`; the plain copy writes objects in number order (`pdf/cos/FullWriter`), so the font came first and the word in it was read as a claim. Any mention did it: a name, a key, a string, a stream's bytes. **In the product** a Stage 8 copy (`core/doc/CopyRunner`) of such a document -- object 1 an uncompressed stream holding the word, an embedded linearized PDF for one -- was refused by that key and no file written; nothing was lost. Introduced at T4. **Why the suite missed it:** every first object the corpus's copies write is a catalog, a page tree or the linearizer's own dictionary; the replay (A-31) mutates one byte, not a word. **The fix:** the verify asks what a reader asks (ISO 32000-1 Annex F): the first object, PARSED, is a dictionary with a `/Linearized` entry whose `/L` is the file's own length. A copy asked for linearization must be that, and state its page count, as before; any other must not be. **The controls:** A-127 run red before the fix, 12 assertions over its four forms; the soak's own input replayed through the body, red before and five copies after; one planted fault, the `/L` comparison removed, caught by 7 assertions (the two key forms and the stale-length control). | ✅ **Closed 2026-12-10** -- fixed 2026-12-09, A-127 (`[S8-I-19]`); the soak over the fix, run 48405734480 on `799e9a0`, ran `fuzz_rewrite` its 600 s clean (5,631 runs) and the other seven too. Run 48349776033 had not counted: its `fuzz_rewrite` stopped at 35 s on I-24 |
| **I-20** | S3 | **A copy PACKED WITH ITS NUMBERS KEPT gave its object stream a number a dangling reference named, and its own verify refused it.** Found 2026-12-09 at T7 by `fuzz_rewrite`'s replay (A-31), the first way of the body that packs without renumbering -- T4's five packed only with renumbering, which writes a dangling reference `null` (D8-4). A file cut short still names an object the cut removed (`minimal.pdf` cut at half names object 5; its `/Size` is 5); `FullWriter` numbered the object stream it added from `/Size`, so the dangling `5 0 R` -- null to every reader -- now named the object stream, and the copy reached an object the source did not: *"VERIFY: error.rewrite.verifyFailed reach (packed 1, linearized 0, version 0)"*, every box of the *Smallest* way, the passes changing nothing. **Nothing reached a person**: no surface makes a packed copy before T9, and the verify refused the file by key with nothing written. **Older than the stage's T7, from T4**; A-24's packed way ran over the corpus, which holds no dangling reference past `/Size`. **The fix** (`pdf/cos/FullWriter.cpp`): with numbers kept, a new object stream or cross-reference stream takes no number a written object names -- skipped, not raised past, so a hostile reference near the largest number allowed does not push them out of it. **+1 case**, A-128; the replay's 785 inputs make 2,956 copies after it, no finding. | ✅ **Closed 2026-12-09**, with A-128 |
| **I-21** | S2 | **`license-audit` judged every port of a NON-DEFAULT vcpkg feature as not built, so its licence could only WARN -- in the very build that linked it.** Found 2026-12-09 at T8, re-reading HarfBuzz's licence before linking it (the plan's §2): with `subsetting` on and HarfBuzz planted as `GPL-3.0-only` in a copy of the map, the gate said *"clean"*, the planted licence one of its warnings *"[declared but not built by this configuration -- becomes blocking when its feature is enabled]"*. **Mechanism:** the gate takes the active features from `--feature`, else from `vcpkg.json`'s `default-features` -- `tests` alone -- and `cmake/RawPageChecks.cmake` never passed one; a DECLARED port found in the installed tree took its verdict from its feature regardless (only an undeclared one, Stage 2 guide I-02's closure loop, was counted as built). **So every `codecs` port since Stage 2 T7** -- zlib, libjpeg-turbo, OpenJPEG, libtiff, libpng -- **and now HarfBuzz was judged by the default feature only. No licence was breached**: each is permissive, and the map's rows say so; the gate that `CLAUDE.md` and `Tech-Stack-Plan.md` §8.2 call the mechanical enforcement of D4 was not enforcing it for them. **Why the suite missed it:** every gate fixture declares its ports at top level or not at all; none declares one under a feature. **Older than the stage**, from Stage 2 T7. **The fix** (`tools/license-audit/Inventory.cpp`, `cmake/RawPageChecks.cmake`): a declared port the installed tree holds is built, whatever its feature; `checks` passes the build's `VCPKG_MANIFEST_FEATURES` as `--feature`, added to the defaults as vcpkg adds them; a port two features declare is one row, under the feature built. **+1 case (three gate cases)**, A-129. | ✅ **Closed 2026-12-09**, with A-129 |
| **I-22** | S3 | **A-126's budget was THIS machine's, and CI's runner read `text-900.pdf` over it.** Run **48301787466** (T8's push, `7cf6a72`, which carried T7's `a56f0ff`: neither had run on CI before): the Windows job red in one case of 2,470, `unit.rewriter fuzz_rewrite's object bound ...` -- *"156 corpus files admitted, the slowest ordinary/text-900.pdf at 1060 ms"*, `CHECK( slowest < 1000 )`. Every other job green, the libFuzzer job's `fuzz_rewrite` among them (402 runs in 61 s, no finding). **Nothing in the product was wrong. Mechanism:** T7 added two ways to the body, the *Smallest* and *Standard* profiles, and each walks every page's content for the image pass -- about 130 ms each on `text-900.pdf`'s 900 dense pages, against 8 ms for a plain copy -- so the body on that file rose from 130 ms (I-18's fix) to 482 ms here. T8's font pass adds nothing there (measured: 141 against 139 ms with subsetting off; the file embeds no program). CI's runner is 2.2 times slower than this machine on the same code, and the 1 s budget, derived from the soak's ratio to THIS machine's release build, had a twofold margin here and none there. **Why it was missed:** T7 and T8 were measured here only; T7 was never pushed alone. **The fix** (`tests/unit/tst_rewriter.cpp`): the budget is 2 s, the soak's ratio taken to CI's runner (about 5.4 times its release build), so 2 s there is about 11 s in the soak -- and this machine reads it leniently, which the comment says. **No product change.** Green here at 458 ms; **the control**, the budget planted at 400 ms, red at 474 ms (A-126). | ✅ **Closed 2026-12-09** -- A-126 (`[S8-A-126]`), re-read |
| **I-23** | S2 | **A copy of a 200 MB scan held the document three times over: 1,348 MB of live heap at its peak, against §3.8's 1,024.** Found 2026-12-10 at T9 by A-60's first run (*Standard*, `make-scan.py`'s 193 MB file, 468 MB live before the run); every other bound held. **Older than the task: from T4's pipeline, met by T7's passes.** **Mechanism, by arithmetic and then by the fix's figure:** `DocumentBackendImpl::rewriteSource` copied the open file's `QByteArray` into a new `std::string` for the snapshot (+193 MB); `DocumentRewriter::make` copied that into `prepared` before any pass had run (+193 MB); and the optimizing pass's update was appended to `prepared` by `+=`, which reallocated with libstdc++'s doubling while the old buffer was alive (+~390 MB transient). About 880 MB over the baseline, the peak measured. **Why the suite missed it:** no case measured memory on a file of any size before A-60, whose file is never committed; the corpus's largest is under 1 MB. **The fix** (`pdf/ops/DocumentRewriter`, `pdf/DocumentBackendImpl.cpp`): `Source::open` takes the backend's `QByteArray` and SHARES it; `make` reads the source in place until a pass appends, and then builds `prepared` once, reserved at the source's size and the update's. **Measured after:** A-60's peak **937 MB**, every other figure as before (13.3 s, 21 ms, 90 ms, the file its estimate's bytes). **+1 case**, A-130 (`[S8-I-23]`); A-60 is the bound's. **What is left:** the dialog's AUDIT of such a file reads a plain copy -- the source and a writer's output of its size -- which A-60 does not bound. | ✅ **Closed 2026-12-10**, found and fixed inside T9 -- A-130 (`[S8-I-23]`), A-60 re-read |
| **I-24** | S2 | **libjpeg's `longjmp` skipped the JPEG decoder's row buffer on every damaged image, and the rows kept were read from a local the jump had left indeterminate.** Found by the nightly soak, run **48349776033** (2026-12-09, `fuzz-soak.yml` on `e7e9bf1`): `fuzz_rewrite` stopped after 210 inputs, about 35 s, on *"LeakSanitizer: detected memory leaks ... 576 byte(s) leaked in 2 allocation(s)"*, allocated at `pdf/cos/filters/DctFilter.cpp:104` and reached through T7's image pass (`OptimizeOps.cpp:623`), two of the body's ways decoding the image once each. The input (`leak-70da96f4...`, 2,848 bytes, from the run's artifact) is the corpus's own `ordinary/image-dct-rgb.pdf` with 43 bytes of 0xFF inserted 814 bytes into its JPEG and `/Length` unchanged. **Older than the stage: from Stage 2 T7's decoder**, met by T7's optimizer, the first thing to decode damaged JPEGs under the fuzzer. **Mechanism:** libjpeg reports a fatal error through `error_exit`, which the decoder turns into a `longjmp` back to its `setjmp`; a jump runs no destructor, and the row buffer was a `std::vector` made AFTER the `setjmp` in the same frame, so each stop lost it (288 bytes for this 96-pixel RGB image). And the samples kept on that path were read from `out`, an automatic of the `setjmp` caller changed after it, which C11 7.13.2.1 leaves indeterminate. **Measured on this machine before the fix:** this platform's `longjmp` skips the destructor too -- 2,000 decodes of the input held **576,000 bytes** more live heap, 288 each; libjpeg stops in `jpeg_finish_decompress`, reading the marker the 0xFF run made, after every row has come out. **Why the suite missed it:** no case decoded a JPEG libjpeg STOPS on -- the filter suite's nonsense inputs fail in the header, before the buffer exists -- and the soak is the only run that judges leaks over the optimizer's path. **The fix** (`pdf/cos/filters/DctFilter.{h,cpp}`): `decodeRows` and `encodeRows` are the frames libjpeg may jump into, and hold nothing with a destructor and no local read after the jump -- the samples, the row buffer, the encoder's output buffer and the libjpeg structures are the caller's, made before and destroyed after, whichever way it returns; `DctInfo::stopped` says the decode ended on an error and the samples are the rows produced before it. **Changed with it:** the rows kept from an Adobe CMYK JPEG are now inverted like a whole one's; before, the kept path returned before the inversion. **Measured after:** the same 2,000 decodes, **0 bytes**. **+1 case**, A-131 (`[S8-I-24]`); its three controls each red. **Read at the push:** run 48393390778 on `799e9a0`, green on every job, A-131 passing under `portable-asan` with no LeakSanitizer line; the soak over the fix, run 48405734480, clean on all eight targets, `fuzz_rewrite` 5,631 runs in 601 s -- the soak I-19 closed on. | ✅ **Closed 2026-12-10** -- A-131 (`[S8-A-131]`); its Linux half green in run 48393390778 |
| **I-25** | S2 | **The conformance checker said yes to four things veraPDF says no to -- so T11's copies could have CLAIMED what they are not.** Found 2026-12-10 at T11, before the copies' first push, by reading what the checker does not read against what the conforming copies would meet: (1) an XMP property of a schema neither predefined nor described by an extension schema (ISO 19005-1 6.7.8, -2 6.6.2.3) -- `meta-unknown-schema.pdf`'s `zoo:Animal`, which T5's edit by span keeps on purpose (D8-8), was CLAIMED at all three parts by the copy's first sweep; (2) a JPEG 2000 image in part 1, PDF 1.4's, whose filters do not include JPXDecode -- `image-jpx.pdf` claimed 1b; (3) the Hide, SetState and NoOp actions, which part 1 forbids too; (4) PDF/X-4's output profile, which X-4 EMBEDS -- a registered condition with none is X-1a's way alone. **Nothing reached a person**: the report (T10) shows no claim of its own, and no copy had been written. **Older than T11, from T10's table.** **Why the suite missed it:** A-63 compares whole-file verdicts, and every corpus file that showed one of the four failed for something else too; the table's `xmpSchemas` row SAID the schemas were not checked, and a claim made over an unchecked row is exactly what A-65 exists to catch -- at the push. **The fix** (`pdf/ops/ConformanceRules.def`, `ConformanceChecker.cpp`, `core/doc/XmpPacket`'s `propertyNamespaces` and `describedNamespaces`): two rules, **`xmpSchema`** and **`jpx`**, each with its bad file (`make-export.py`, A-61 walking 45 rows); Hide, SetState and NoOp forbidden in every part; X-4's `outputIntentX` without a profile. A rule of ours stricter than veraPDF shows as a *stricter* line in A-63's comparison at the push, to be settled then. **A scan of the claimed copies for the rest of what the checker lists as not checked** -- implementation limits, the packet's wrapper, a `Crypt` filter -- found nothing (a rough reading, not a validator: veraPDF's is A-65's). | ✅ **Closed 2026-12-10**, found and fixed inside T11 -- A-61's two rows, A-68's X-4 half |
| **I-27** | S2 | **Stage 5's copy and snapshot ignored a document's permission to copy** -- `Ctrl+C` put an encrypted document's text on the clipboard, and the snapshot tool its pictures, where its `/P` forbids copying. Found 2026-12-11 by T12, as A-74 asked: *"If Stage 5's two ignore it, that is an issue raised here"*. **Older than the stage:** from Stage 5 T5 (the copy) and T10 (the snapshot); nothing read the permission bits before T12 -- `FPDF_GetDocPermissions` was called by nothing (D8-25). **Mechanism:** both read the selection and the page, and nothing between them and the clipboard asked the document. **Why the suite missed it:** no case had a document that forbids copying in front of either; the corpus's one such file, `owner-empty-user.pdf`, was recorded as denying printing alone (its generator's comment said *the rest allowed*, and was wrong: `/P -3904` denies copying too -- corrected at T12). **The fix:** `edit.copy` asks `Permissions::mayExport` and refuses by key; a pane of such a document asks for no snapshot and says `snapshotRefused` (`PageView::setCopyPermitted`, set by its tab). **+1 case**, A-133 (`[S8-I-27]`), red before the fix. | ✅ 2026-12-11 -- **fixed in T12** |
| **I-26** | S1 | **Thirty-one conforming copies CLAIMED a PDF/A part veraPDF says they are not -- A-65 failed at the push.** Found 2026-12-10 by T11's push, run 48556631597 on `dcef6e4`: the `portable-asan` job's veraPDF step, *"claims: 478 copies judged; 31 claim what they are not"* (148 claimed 1b and 141 compliant; 165 and 154 at 2b; 165 and 152 at 3b). **No copy reached a person** -- T11 was pushed, not released -- but a claim is what an archive acts on, and this one was false. Nine mechanisms, each seen in veraPDF's own report of the copy, read on this machine with veraPDF 1.30.4 (installed in the scratchpad on the user's instruction, 2026-12-11), which also showed WHICH object -- the log's clause alone had not: (1) a page tree with a loop or a `/Count` that lies (`malformed/pages-loop.pdf`, `pages-count-wrong.pdf`, three parts each), copied as it was -- veraPDF gives NO VERDICT; (2) a code a simple font draws with no glyph (`ordinary/latin-embedded.pdf` draws O and P in a face of seven glyphs; three parts) -- T10's width check skipped every code that maps to `.notdef`; (3) a signature's widget of no size with no appearance, which part 1's form rule does not exempt (`signed/*`, four at 1b); (4) pages whose resources are inherited -- ISO 19005-2 6.2.2 counts only a page's own (`assembly/inherit-resources.pdf`, 2b and 3b); (5) a layer configuration with `/AS` (`assembly/layers.pdf`) and (6) one with no `/Name` (`bad-optionalContent.pdf`'s copy), parts 2 and 3; (7) JPEG 2000 data that is a bare codestream, not a JP2 file (`ordinary/image-jpx.pdf`, `bad-jpx.pdf`; 2b and 3b) -- T11 read JPEG 2000 in part 1 only; (8) `pdf:Trapped` in the packet of an X-4 source (`good-x4.pdf`, `bad-trimBox.pdf`, `bad-xmpIdentifiers.pdf`; 2b and 3b) -- I-25's `xmpSchema` read schemas by NAMESPACE, and the Adobe PDF schema has no Trapped; (9) a FileAttachment annotation's file not listed by any `/AF` array (`ordinary/attachments.pdf`, `annots-every-type.pdf`; 3b). **From T10's table and T11's repair.** **Why the suite missed it:** A-65's local half holds a claim to OUR checker, and each of the nine was a requirement the checker did not read -- five never in its table, two read too narrowly (`jpx`, `xmpSchema`), two read and not repaired. A-63 could not see them: every corpus file carrying one failed veraPDF for something else as well. **The fix** (`pdf/ops/ConformanceRules.def`, `ConformanceChecker`, `ConformanceRepair`, `core/doc/XmpPacket::properties`): five rules, each with its bad file (`make-export.py`; A-61 walking 50 rows) -- **`pageTree`**, **`optionalContentConfig`**, **`pageResources`**, **`fontGlyphs`**, **`fieldAppearance`**; `jpx` read in parts 2 and 3 as a JP2 file; `xmpSchema` by PROPERTY in the schemas whose properties are listed; `embeddedFileRelation` asking that some `/AF` list each file. Five repairs: the page tree written again flat, each page holding what it inherited; a page given its inherited resources (2b, 3b); each layer configuration named and its `/AS` taken out, its `/Order` completed; a sizeless widget given an empty appearance (1b); `pdf:Trapped` taken out of a PDF/A copy's packet; a FileAttachment's file listed in the catalog's `/AF`. A font with no glyph and JPEG 2000 data are refused, as no repair can answer them. **veraPDF on this machine, after the fix:** all 482 claimed copies compliant (150 at 1b, 166 at 2b, 166 at 3b); A-63's 621 verdicts, no WRONG line, one stricter line (`bad-jpx.pdf` at 1b, settled at A-63). `check-verapdf.py` now prints each failed rule's first two contexts. | ✅ **Closed 2026-12-11** -- A-132; CI run 48633218652 on `cfc420d`, the fix's push, green on all five jobs: the veraPDF step *"claims: 482 copies judged; 0 claim what they are not"*, A-63's *"621 verdicts compared; veraPDF fails and ours passes: 0; ours fails and veraPDF passes: 1"* (`bad-jpx.pdf` at 1b, settled KEPT) |
| **I-28** | S3 | **A-121's case fails now and then in `x64-debug`: it floods nothing.** `ui.a comparison's page pushed out of a full queue is asked for again` (`tests/ui/tst_comparison.cpp`, Stage 8 guide I-12's regression case, T2) failed once in T13's full `x64-debug` run, 2026-12-12 -- `CHECK( flooded > 0 )`, `0 > 0` -- and **1 run in 10** when run alone in that build; every `x64-release` run of the day passed it, and T12's `x64-debug` run had too. **Nothing in the product is shown wrong**: the case's precondition -- a comparison raster seen waiting in a paused scheduler, so the queue can be flooded past it -- was not met, and the comparison then finished with no raster missing. **Older than T13**: nothing T13 changed is on its path (the fixture's engine is the fake one, and the scheduler and the comparison are as T2 left them). **Mechanism not established.** The case holds the scheduler paused for a 5 ms slice of every ~400 ms and floods only when a bypassing raster is pending in that slice. Two changes to the case were tried and measured, and neither helped: pausing before the comparison starts, **4 of 30** failed; the resumed window shortened to 2 ms until it had flooded, **3 of 30** -- so the comparison's rasters are not simply drawn in the long window; both were reverted. **Seen in release too**, in A-107's runs of `rawpage_ui_tests.exe` whole the same day: once in eight (seed 3543687665), the only red. **Why the suite misses it:** `ctest` runs each case once, and alone the release build passes it. | ✅ **Closed 2026-12-14 as accepted** -- the user's decision at 8a's questions, between a deterministic flood (a hook in the scheduler, or the fake engine holding the comparison's first raster) and accepting it: **accepted**. Nothing is built; a red on this case alone, in `x64-debug` or a whole UI run, is re-run, and each run is still read for it (rule 3) -- a second case failing beside it, or this one failing twice in a row, is not this flake |
| **I-29** | S3 | **A JPEG case of T12's read libjpeg's memory after libjpeg had freed it -- in the TEST, not the product.** Run **48902344815** (`cbf9db6`, the push of T12 and T13 and T12's first CI run): the `portable-asan` job red on one case of 1,443, `unit.imagewriter a JPEG is written 4:4:4 at the quality asked`, *"AddressSanitizer: heap-use-after-free ... tst_imagewriter.cpp:209 in readJpeg"*, a 4-byte read 32 bytes into a region libjpeg's `free_pool` had given back; so the job's `qpdf` and veraPDF steps after the suite did not run, and T12's and T13's files are not yet judged by them. **Mechanism:** the case's reader asked `comp_info[0].h_samp_factor` -- the sampling it grades -- after `jpeg_finish_decompress`, which frees the image's pool and `comp_info` with it. On Windows the freed bytes still held the value, so the case passed and graded the right thing. **Nothing in the product:** `ImageWriter` and `DctFilter` set `comp_info` before compressing and never read it after. **Why it was missed:** the read is undefined, not wrong, and nothing on this machine detects it (MinGW has no ASan, `CLAUDE.md`); T12 was not pushed until T13. **The fix** (`tests/unit/tst_imagewriter.cpp`): the sampling read before `jpeg_finish_decompress`. Its control is CI's ASan, which named the line; nothing here can run it red. | ✅ **Closed 2026-12-12** -- run **48914919033** on `b8565f1` (its second attempt; the first stopped installing its tools, *"403 Forbidden"* from `packages.microsoft.com`): the case green under ASan, 1443/1443, and the steps it had stopped -- `qpdf` *"3693 file(s), 0 failed, 66 inherited"*, the linearization controls, veraPDF *"claims: 482 copies judged; 0 claim what they are not"* and *"624 verdicts compared; veraPDF fails and ours passes: 0; ours fails and veraPDF passes: 1"* (`bad-jpx.pdf` at 1b, settled at A-63) -- now judging T12's and T13's files |
| **I-30** | S3 | **A-70's read-back ran under another Python than the one CI installed Pillow and numpy into.** The same run: the Windows job red on one case of 2,589, `render.export.readback`, *"check-image-export: needs Pillow and numpy -- No module named 'numpy'"*, though the step before had installed them into the runner's default `python`, 3.12 (*"Successfully installed numpy-2.1.3 pillow-11.0.0"*). Every other case green, T13's among them. **Mechanism:** `tests/render/CMakeLists.txt`'s `find_package(Python3)` is QUIET and chose another of the runner's interpreters -- which, the log does not say; `ci.yml`'s comment said it was the default one, and nothing had checked. **Nothing in the product, and the case did what it says:** a missing judge FAILS it. **Why it was missed:** this machine has one Python; T12 was not pushed until T13. **The fix:** the pip step finds its interpreter, imports both in it, and hands it to Configure as `Python3_EXECUTABLE` (`ci.yml`); the checker and `RunExportReadback.cmake` name the interpreter when they fail -- checked here with `python -S`, which names it. | ✅ **Closed 2026-12-12** -- run **48914919033** on `b8565f1`: the pip step *"C:/hostedtoolcache/windows/Python/3.12.10/x64/python.exe 3.12.10 numpy 2.1.3 Pillow 11.0.0"* (its separators turned here), handed to Configure; `render.export.readback` green, the job 2589/2589 with seven named skips |
| **I-31** | S3 | **The nightly soak's `fuzz_assembly` ran 40 minutes past its 600 s, was stopped by the job's limit, and left no log and no input.** Run **48857835188** (`fuzz-soak.yml`, scheduled 2026-12-11, on `cfc420d`): the soak step began at 19:29:05 and was still running at the job's 45 minutes (*"The job has exceeded the maximum execution time of 45m0s"*, recorded as *cancelled*); the job ended at 20:19:29. The other seven targets ran their 600 s clean with no sanitizer line, the slowest input 0 s but `fuzz_rewrite`'s 14 s (I-18's cost). **Neither `-max_total_time` nor the 30 s `-timeout` ended it**, as either would have ended a merely slow input; a deadlock or a runner out of memory fits better, and nothing tells them apart: GitHub kept no log of the job (*BlobNotFound*, and absent from the run's downloaded archive), and its upload step never ran -- a job's limit skips every later step. **Mechanism not established.** The code it ran was the last clean soak's: between `dcef6e4` and `cfc420d` only `core/doc/XmpPacket` changed under its build, in a function the assembly path does not call, and its seeds did not change. In the four soaks before (2026-12-04 … 12-10) it ran 34,710 … 51,881 inputs, the slowest under a second, peak RSS 648 … 705 MB. **Why nothing caught it:** `-timeout` was the soak's only bound, and a hang it misses ends the job and its evidence with it. **The change** (`fuzz-soak.yml`): the soak runs under `timeout --signal=ABRT --kill-after=30`, its seconds plus ten minutes, so the step ends inside the job and the log and `soak/artifacts/` are kept; libFuzzer takes an abort as a crash and writes the input it was running. **The soak over the change**, run **48914927965** on `b8565f1` (dispatched, 600 s): all eight targets clean, `fuzz_assembly` *"Done 53361 runs in 601 second(s)"*, its slowest input 0 s and peak RSS 696 MB; `fuzz_rewrite`'s slowest 10 s. No hang, so the bound itself has not yet fired. **The scheduled soak of 2026-12-12**, run **49007343251** on `6d23bf1` (600 s, read 2026-12-13): all eight targets clean, `fuzz_assembly` *"Done 51984 runs in 601 second(s)"*, its slowest input 0 s and peak RSS 720 MB; `fuzz_rewrite`'s slowest 15 s (half of `-timeout=30`), peak RSS 1,032 MB. No hang again. | ☐ **Open** -- read for in every soak (`CLAUDE.md` rule 3); the user's to close on the soaks that follow |
| **I-32** | S3 | **The ribbon draws nothing between its groups, so a person cannot tell which command belongs to which group.** Raised by the user on 2026-12-12, at M-01's walk and unrelated to it; **older than the stage** -- the ribbon is Stage 1 T10's (`ui/shell/Ribbon.cpp`). Every tab's body (four to eight groups; `res/ribbon.json`, re-read 2026-12-12) lays its `RibbonGroup`s side by side through `RibbonPageLayout` with a **2-pixel gap and no line**, and each group's name sits beneath it in a caption at 85 % of the font, **drawn disabled** (`caption_->setEnabled(false)`), so the captions read as one muted row and the buttons as one run. **No document ever decided a divider:** neither Stage 1's criteria R-1 … R-9 (`Stage1-AppShell-Plan.md` §5.3), whose R-1 judges alignment to a baseline grid, nor any case asks where one group ends. **What the user chose, 2026-12-12:** a **vertical line between neighbouring groups** (not after the last), **full height and inset** -- from a few pixels below the body's top to its bottom, past the caption row, so a caption belongs to the group on its left -- on a collapsed group's popup button as on an expanded group; and **the captions in bold**, their size and colour unchanged. **What a change meets, measured or recorded before it:** `RibbonPageLayout` takes every item for a `RibbonGroup` and the tab order is rebuilt on every change of the collapsed set (Stage 1 guide I-05), so a separator WIDGET is an item in both; a line or a bolder caption that takes width moves every collapse threshold (`expandedWidth()` measures the caption through its own font) and the ribbon cases that count widths; a hairline on a half device pixel vanishes at this machine's 150 % while scale 1 shows it (Stage 5 guide A-123, `CLAUDE.md` → *Traps*); the colour is judged in both themes (convention 20) and read from what the native style paints with (convention 21). **Why the suite missed it:** nothing grades how a group is bounded, and every walk so far named a control by its group without having to find the group by eye. **Fixed 2026-12-12**, with I-33 to I-35 at the user's word: `ui/shell/RibbonPage` (in `Ribbon.{h,cpp}`) paints the line in the layout's gap, the captions bold -- A-138, its six controls red. | ✅ **Closed 2026-12-13** -- fixed 2026-12-12 (A-138); **the user judged it fixed** on the real desktop |
| **I-33** | S3 | **The *Optimize PDF* dialog opens far smaller than what it holds, so its options scroll and a person must enlarge it by hand.** Raised by the user on 2026-12-12 at M-02's step 1, on the 4K screen (MAG 272URDF, 3840×2160 at 150 %, `--print-screen-metrics`); the size the user wanted it to open at, **2175×1470 device pixels -- 1450×980 in Qt's units there**. The dialog is T9's (`ui/dialogs/OptimizerDialog.cpp`, `f3f6e19`). **Mechanism, read from the code, not measured:** the dialog never sets its size, so Qt opens it at its layout's size hint, and the whole options column is a `QScrollArea` (`widgetResizable`), whose hint Qt bounds well below its widget's -- so the window starts smaller than its content and the options scroll on any screen. **None of the product's dialogs sets its own window size** (some give a table or a preview a minimum) -- **37 `QDialog` classes in `ui/`**, re-counted at the fix (the 22 first written here counted `ui/dialogs/*Dialog.cpp` files); the only other one whose body is a scroll area is Stage 3 T11's `RecoveryDialog` (its list of documents), not walked for this. **What the user chose, 2026-12-12:** a dialog **opens at the size that shows its whole content without scrolling -- the options and *Where the bytes are* alike -- capped to the available area of the screen it opens on**, and scrolls only where that screen is too small; **no remembered size** (every open follows the rule, no new settings key); and **every dialog is covered** -- *Optimize PDF* and *Recovery* changed, and a case opening each that holds it to the rule. **What a change meets:** offscreen font metrics are about twice Windows' (`CLAUDE.md` → *Traps*, S5 guide I-10), so a size is claimed on `QT_QPA_PLATFORM=windows`; a fixed pixel size fits one screen, and a translated catalog changes every width. **Why the suite missed it:** no case reads a dialog's opening size against its content, and T9's cases drive the dialog's fields, never its window. **Fixed 2026-12-12**: `ui/dialogs/DialogSizer`, installed by `app::Application`, applies the rule to every `rawpage::` dialog as it is shown -- A-137. **Deviation from the choice:** the case measures *Optimize PDF* and *Recovery*, the two whose bodies scroll, not each of the 37 one by one; the rest are covered by their class name. **Found at the fix:** a content size from size hints alone undercounts where a layout shares room by stretch -- *Optimize PDF*'s options got 991 of their 1,364 pixels -- so the sizer lays the dialog out and grows it. | ✅ **Closed 2026-12-13** -- fixed 2026-12-12 (A-137); **the user judged it fixed** on this machine's 4K screen |
| **I-34** | S3 | **The mouse wheel changes a dropdown or a number box it merely passes over, so scrolling a dialog can change a setting unnoticed.** Raised by the user on 2026-12-12 during M-02's walk; **older than the stage** -- every such control since Stage 1's settings pages. Qt's `QComboBox`, `QSpinBox` and `QDoubleSpinBox` take a wheel event whenever the pointer is over them, focused or not (a combo box's focus policy takes focus from the wheel), and **nothing in `ui/` intercepts it** (no wheel filter on any of them, read 2026-12-12). `ui/` constructs them at **122** sites in **30** files -- 80 `new QComboBox`, 29 `new QSpinBox`, 13 `new QDoubleSpinBox` (`grep -rE "new (QComboBox|QSpinBox|QDoubleSpinBox)[ (]" ui`, 2026-12-12). **The worst exposure is *Optimize PDF*** (I-33's dialog): its options are a scrolled column, so the wheel turned to scroll it changes the profile, a class's ppi or the JPEG quality under the pointer; the print, export and settings dialogs and the properties bar are exposed the same way. **Not S2:** the change shows in its control, the open document is untouched, and an optimized copy's report names what it did -- but a copy made with a setting nobody chose is the risk. **What the user chose, 2026-12-12:** **a combo box and a spin box take the wheel only while they have focus**; unfocused, the wheel passes to what is under them, so the page or list scrolls instead -- clicking, the keyboard and a focused control's wheel unchanged. **What a change meets:** those 122 sites, and every control a later stage adds; both halves graded (convention 22) -- an unfocused control left unchanged **and** its scroll area moved, a focused one still changed by the wheel. **Why the suite missed it:** every widget case sets a control's value directly or by key, and none sends a wheel to a control it did not focus. **Fixed 2026-12-12**: `ui/shell/WheelGuard`, installed by `app::Application` -- A-136, its four controls red. | ✅ **Closed 2026-12-13** -- fixed 2026-12-12 (A-136); **the user judged it fixed** |
| **I-36** | S3 | **A-71's snapshot band exported NOTHING once, on CI's Windows runner only, and the case lost why.** CI run **48979316337** (`6d23bf1`, the push of I-32 … I-35's fixes and M-02's sign-off, read 2026-12-12): `ui.composition.export through the window: the snapshot's band is the selection, drawn as one picture` (`tests/composition/tst_exportproduct.cpp:159`) -- the export ran and finished in under a second, and its outcome's `written` was empty where `cut.bmp` was asked; every other job green and the Windows job's other 2,600 cases. **Not reproduced:** **0 of 20** runs of `"[A-71]"` alone here on the same commit's release build, and green in both of this machine's whole suites the same day and in CI's previous run (48914919033). **Mechanism not established** -- and not establishable from this run: the outcome carries why a run stopped (`PictureOutcome::failed`, an error key), and the case asserts the files written without naming it first. Nothing the push changed is on the path (the region export is `ExportRunner`'s; the wheel guard and the dialog sizer are not installed in a composition case). **Why the suite missed it:** an intermittent failure on a slower runner, and the case's first assertion on the outcome is the one that loses its cause. **The case changed the same day:** it names the outcome's error key, the pages drawn and whether it was cancelled, and checks `failed` empty, BEFORE it checks the files written -- its control, a planted wrong file name, printed *"failed no, pages drawn 1 of 1, cancelled 0"* and was restored. **The failed job's re-run (attempt 2, the same commit `6d23bf1`, the case unchanged) was green:** the case passed in 1.26 s and the job read *"100% tests passed, 0 tests failed out of 2601"* -- so an intermittent failure, not a broken path; its cause is still unknown, and the next red prints it. **Read again in CI run 49090755424** (`d857d79`, I-37's fix, read 2026-12-13): green at attempt 1, the case in 1.14 s, the job *"100% tests passed, 0 tests failed out of 2603"*. | ☐ **Open** -- read for in every CI run (`CLAUDE.md` rule 3) |
| **I-35** | S2 | **A copy keeps the original's `/Producer`, which D8-9 says a copy sets -- and a copy holding an unsaved edit keeps the file's old modification date.** Found 2026-12-12 reading back M-02's five optimized copies (pypdf; Acrobat's *Document Properties* on `layers (optimized).pdf` the same): each holds the walk's unsaved page turn, and each has the original's `/ModDate` (`D:20260831000000Z` on the three corpus copies; the two of the user's, the dates their files carry) and the original's `/Producer` (*RawPage corpus generator* on the corpus copies, *Canva* and *pdfTeX-1.40.29* on the user's). **The first half departs from a written decision:** D8-9 (`Stage8-SaveExport-Plan.md` §3) says *"a copy (D8-3) sets `/Producer`"*, and **nothing writes it** -- no `/Producer` in `pdf/ops/` or `core/doc/` outside the conformance checker's list of XMP names, read 2026-12-12 -- **and no case asks**, which is why a decision approved at Q8 reached 8a's walks unbuilt (T4 built the pipeline, T5 the date for saves; neither row names the copy's producer). **The second half is a gap in the decision**, which spoke of saves; **the user decided it 2026-12-12** -- a copy holding changes the file on disk does not have is dated, an unchanged one keeps the document's date -- recorded in D8-9's row, with what it leaves undecided (whether a copy's own passes count). **Read on the optimized copies only**: the conforming copy (T11) and the version and linearized copies run the same pipeline (D8-3) and were not read for this. **Why S2:** a documented behaviour is wrong, and every copy a later stage makes inherits it. **Fixed 2026-12-12** as D8-9's row now records it built: the producer `RawPage <version>` (the user's choice) written first by `MetadataOps::produce` and held by the copy's verify; the date composed into the snapshot through the save's own sink by a `CopyStamp` from `CopyRunner`; a copy's own passes not a change (the user's answer). A-134 and A-135, eleven controls red, P6 only after A-135 gained a check. **Read on the optimized copies, the fix applies to every copy the pipeline makes** -- the PDF/A ones held to it by A-65. | ✅ **Closed 2026-12-12** (A-134, A-135) |
| **I-37** | S3 | **A copy, an export or a print that was refused or failed said so on the status bar ALONE, so a person could take it for done.** Raised by the user on 2026-12-13 after M-03's walk: *Save As…* in *Optimize PDF* aimed at `scan-200 (optimized).pdf`, which a tab held, was refused (`error.rewrite.targetOpen`, twice in the walk's log, 14:42:14 and 14:42:32) -- correctly, nothing written -- and the only word of it was the status bar's line, bottom-left, where the yellow *copy written* bar appears at the top on success. **Mechanism:** every Stage 8 path that writes a file beside the document reported a refusal or a failure with `status_->setMessage` and nothing else -- the optimizer and *Reduce Size* (`MainWindow::writeCopy`'s refusal, `finishCopy`'s failure), the conforming copy (its estimate refused or failed, a PDF/X copy's colours, D8-19), the picture and image exports (refused, or stopped part-way), and printing (refused, or stopped part-way) -- read 2026-12-13; only the document's own save (`SaveFailed`) and a refused open (`OpenFailed`) had a red banner. **Not S2:** the copy is refused before a byte is written and the tab and its file are untouched -- what is lost is the person's knowing. **What the user chose, 2026-12-13:** a **red banner**, not a pop-up; for **every Stage 8 copy**; and, asked how it sits beside banners already shown, **one banner for the LAST ACTION** -- the latest of a file not opened, a copy written and a copy not written, success or failure, each replacing the others -- at the top, with the document's own conditions (repaired, protected, signed, a failed save, recovery unavailable …) stacked beneath it as before and never replaced by it, because a condition is a fact about the file in front and some are shown once (A-80). A person's own cancel, or a conforming copy they chose not to keep, is not painted. **Why the suite missed it:** every case asserted the status bar's words, and the bar's only for success; no case asked where a refusal is seen. **Fixed 2026-12-13:** `MessageBar::Kind::CopyFailed` in the failure colours, the slot (`isActionOutcome`, `displayRank` -- the enum keeps its values, which a document's conditions are stored by), and `MainWindow::tellCopyFailed` / `tellCopyDone`, the one route each of those paths now reports through -- A-139, its eleven planted faults all red. **Deviation:** no case induces a copy failing part-way for a reason other than a cancel (`finishCopy`'s and the exports' and print's *stopped* branches); they call the same helper, and their cancel halves are graded. **On CI** (run 49090755424, `d857d79`, green at attempt 1): both A-139 cases passed on the Windows runner. **Judged on the real desktop:** the walk handed over 2026-12-14 -- three tabs (`text-900.pdf`, `scan-200 (smallest).pdf`, `scan-200.pdf`); *Save As…* in *Optimize PDF* aimed at the held file red at the top, kept across a tab switch, one banner when shown twice, replaced by the yellow *copy written* after *Reduce Size* and replacing it in turn, a cancel in *Writing the copy…* not red, the ✕ closing it; steps 1, 4 and 5 again in Dark. | ✅ **Closed** 2026-12-14 -- the user judged it fixed on the real desktop |

---

## 9. Sign-off criteria

Stage 8 is done when **all** of these hold — [`Stage8-SaveExport-Plan.md` §13](./Stage8-SaveExport-Plan.md#13-definition-of-done-for-stage-8)
restated as a checklist. **Q6 was approved on 2026-12-03, so the same list is applied twice**: to T1 … T13 and the cases and walks they
own (**Stage 8a**, after which Stages 9 and 10 may start), then to the rest (**Stage 8b**).

1. ✅ **2026-12-03.** The plan's §0 answered — all eight approved as proposed — and every case written against a
   proposal re-read against its answer: all stand as written.
2. ☐ Every automated case carries a result, recorded against it rather than summarized (Stage 1's
   I-32), the Linux halves read from the job's **log**, the by-hand halves (A-88, A-90, A-92, A-93) run on this machine.
3. ☐ M-01 … M-11 walked and signed off **by you** (M-07 once P-3 is cleared). I do not mark a manual case.
4. ☐ `checks` clean — `mutation-lint` naming 45 commands (A-08), **15** waivers (A-09), the licence closure with
   HarfBuzz in it (A-11).
5. ☐ `ctest` green on **both** presets and the `gates` preset, every earlier case present by name
   (A-105); the UI binary green whole (A-107).
6. ☐ `portable-asan` clean over every Stage 8 suite (A-04); `portable-fuzz` and the soak clean on
   **eight** targets (A-23, A-31); `qpdf --check`, `--check-linearization` and veraPDF clean (A-24, A-27, A-65).
7. ☐ The golden suite green with every existing baseline unchanged (A-106).
8. ☐ **A2 at Stage 8** recorded, bench and product (A-19, A-103); **R3 and O1** recorded with both engines' figures
   (A-89, A-93); **Stage 2's I-06** closed (A-50).
9. ☐ No open S1 or S2 in §8.
10. ☐ `Architecture-FileMap.md` rows flipped with their files; the plan's §10 debt paid;
    `Implementation-Plan.md`'s Stage 8 block updated to reality, deviations included.
