# Stage 9 — Forms · Testing Guide

> **Authoritative verification document for Stage 9.** Written from
> [`Stage9-Forms-Plan.md`](./Stage9-Forms-Plan.md) **before any Stage 9 code exists** — verification written afterwards
> only ever confirms whatever got built, including the parts built wrong.
>
> **Status:** 🟡 **IN PROGRESS — written 2026-12-27 from the plan's draft, before its §0 is answered and before any Stage 9
> code.** **The plan's §0 was answered 2026-12-27** (Q1, Q2, Q3, Q5, Q6, Q7 and Q8 as proposed; Q4: no split, one
> sign-off after T19) and every case was re-read against the answers the same day. **T1 done 2026-12-27, T2
> 2026-12-28, T3 2026-12-28, T4 2026-12-28, T5 2026-12-28, T6 2026-12-29, T7 and T8 2026-12-30, T9 2026-12-31: A-01 … A-68 carry a result** (A-03's, A-04's, A-07's and A-16's CI
> halves read green on CI run 52172984449, and T4's and T5's cases on CI run 52243939407 (`59173ec`); A-16's soak on scheduled run 52283663394, and red on scheduled run 52732536909 (I-06); T6's on CI run 52372269055 (`41da643`);
> A-14's created half T13's; A-15's typed half read at T6 with three of its plants GREEN, said at the case; A-24 measured, not
> graded; A-27's and A-28's pypdf and qpdf halves by hand; A-30's script half a later task's, said at its case (A-38's push button and A-42's
> blocked script read at T7, A-34's cascade at T8); A-33 read on the bench, its verdict the user's; A-67's pypdf half by hand; T9 has no manual case of its own); no other
> case does, but **A-123** (I-02's). **M-02** (T8's), **M-03** (T6's) and **M-07** (T7's) handed to the user, not walked. **I-01** (S3, T1's) fixed at T2, closed by the user 2026-12-28. **I-02** (S1, a false PDF/A claim CI found on the first push over T1's
> corpus) fixed 2026-12-28, green over CI run 52197079468 (`c8e5e6d`, read 2026-12-28), **closed by the user
> 2026-12-28**. **I-03** (S3, T2's: a script's event budget unseen across long native work, found at T7 by A-54's replay in
> `x64-debug`) fixed at T7 2026-12-30, open until the user closes it. **I-04** (S3, T1's: a corpus label computed by Python's
> compensated `sum()`, found at T8 by A-58's case) fixed in the generator at T8 2026-12-30, open until the user closes it.
> **I-05** (S3, T6's: a pane the split retired kept the window's form overlay and its destructor read freed memory, found at
> T8 by the whole `x64-debug` suite) fixed at T8 2026-12-30, open until the user closes it.
> **I-06** (S3, T3's: two direct fields took one identity, found by A-16's soak, scheduled run 52732536909) fixed
> 2026-12-31, open until the user closes it.
> **I-07** (S3, T7's: `core/forms/FieldScript.cpp` did not compile on Linux, CI run 52856553558 red on both portable
> jobs) fixed 2026-12-31, green over CI run 52880938685 (`545823a`), open until the user closes it.
> **I-08** (S3, T2's, I-03's fix incomplete: a native walk over a sparse array held the script thread past its budget,
> found by that run's `fuzz_field_script`) fixed 2026-12-31 by QuickJS-ng 0.19.0 and one engine patch (the user's
> decision, `tools/ports/quickjs-ng`); its push, CI run 52908482558 (`43b3a9d`), built the port on Linux and ran the ASan
> suite over it green, and its fuzzer met I-09 at 12,391 runs, before its minute; open until the user closes it.
> **I-09** (S3, T7's: a script's assignment to a method the table names, `this.getField = …`, was refused as a member the
> table lacks, and the fuzz body's invariant forbade A-49's own refusals, found by that run's `fuzz_field_script`) fixed
> 2026-12-31; its push, CI run 52938953656 (`909f63a`), green on every job, the target's minute clean at 208,807 runs;
> open until the user closes it.
> **I-10** (S3, T7's: a script's number cast to an integer past its range -- `util.printf`'s `%x`, a choice's
> `currentValueIndices` -- undefined behaviour, found by the scheduled soak 52950229592 on `909f63a`, UBSan in
> `fuzz_field_script` at 265,861 runs) fixed 2026-12-31; its push, CI run 52963248404 (`234b043`), Windows green and
> every fuzz target's minute clean (`fuzz_field_script` 223,877 runs), the soak dispatched on it (52963522577) clean on
> all eleven, and its ASan job red on I-11; open until the user closes it.
> **I-11** (S3, T7's: A-08's bomb case asserted the memory limit ends a bomb whatever the clock read, which I-03's fix
> had made untrue; the ASan job's third bomb was OverTime at 202 ms) fixed 2026-12-31 in the test only, not yet pushed,
> open until the user closes it.
>
> **123 automated** (A-01 … A-123; A-123 added with I-02) and **13 manual** (M-01 … M-13): one sign-off for the
> whole stage (plan Q4 ✅). Labels are this guide's own: *Stage 9 guide A-07*, never *A-07*.

---

## 1. Scope

What this guide proves: that a form is **read** as the file says (held to PDFium and to `pypdf`); that a value a person
commits is **drawn the same in every reader** and **undone, saved and recovered** like any other edit; that a form's
**scripts run inside a sandbox that reaches nothing outside the document**, and that what they may not do is refused
**and said**; that calculations, formats and validations behave as Adobe's reference and the document's own `/CO` say;
that form data leaves and returns in four formats other programs read; that a form RawPage **makes** is filled in other
readers; that recognition meets bars fixed before it was built; and that static XFA is normalized and dynamic XFA
reported.

What it does **not** prove: that every script of every real form runs — the host surface is a table, and a real form
that needs a member outside it is reported, not run (M-01, M-07 measure how often); that RawPage's appearances look
like Acrobat's — they are RawPage's own (plan Q2 ✅), judged legible and equal in text, not equal in pixels; anything
about sending a form anywhere (plan Q3 ✅); anything about dynamic XFA beyond its report (R4); recognition on forms
beyond the corpus and the walk's few.

### Rules for running it

1. **A read-back is the proof, not a write.** Every case that writes a field reads it back through PDFium **and**
   `pypdf` — never only through RawPage's own reader.
2. **Values are compared as the labels say**, which the generator wrote (`corpus/labels/forms-*.json`) — not as
   RawPage computed them the first time.
3. **A case grading a duration is `[run-serial]`** (convention 25); a bench writes to a FILE, runs alone, and its
   control column is read first (`Runbook.md` → *Measuring*).
4. **A script case runs with a watchdog**: a planted fault that removes a budget must turn the case red by timeout,
   never hang the suite.
5. **Every planted fault is red for the right reason** (convention 7) and its revert rebuilt and green — **touch a file
   restored from a copy** before rebuilding (Stage 8 guide I-65's lesson).
6. **A walk in Acrobat is made on a file RawPage wrote for that walk** (Stage 8c guide I-06: Acrobat answers differently
   for a file whose `/ID` it has seen).
7. **Both presets** at T12 and T19 (Stage 4's I-09 and I-28).

### Severity

| Sev | Meaning |
|---|---|
| **S1** | **A value lost or changed** — a committed value not saved, saved wrong, not recovered, or drawn as another; a password written to a file or the journal; **a script reaching anything outside the document**; a form RawPage writes that another reader cannot open or fill; **an output that existed before Stage 9 changed** without a decision |
| **S2** | A documented behaviour wrong in a way later work builds on — a calculation in the wrong order, a blocked call not reported, a field another reader draws empty, a format Acrobat cannot import, a tab order wrong, an undo that leaves part of a cascade |
| **S3** | A message unclear; a count misstated; a cost outside §3's bound |
| **S4** | Polish nobody outside the team would notice |

---

## 2. Build, launch, environment

```powershell
. .\scripts\env.ps1
cmake --preset x64-release            # after T2: vcpkg builds QuickJS-ng on the first configure
cmake --build --preset x64-release --target checks
cmake --build --preset x64-release
ctest --preset x64-release -R "form|field|acroform|calc|xfa|fieldscript"
.\build\x64-release\bin\rawpage_tests.exe "[9]"
.\build\x64-release\bin\rawpage_render_tests.exe "[9]"
.\build\x64-release\bin\rawpage_ui_tests.exe "[9]"
.\build\x64-release\bin\bench_pipeline.exe --stage9 > bench-stage9.txt   # alone, T5 and T12
python -m pip show pypdf               # in the user site (no -I)
```

**Every Stage 9 case is tagged `[9]` and its own `[9-A-nn]`.** The Linux half runs in CI's `portable-asan` and
`portable-fuzz` jobs and is read from their logs. `qpdf` 11.9.1 is the portable copy in the scratchpad (`Runbook.md`).

---

## 3. Verdicts this guide must produce

### 3.1 A2 at Stage 9 (plan D9-40)

| Verdict | Assembled from | Recorded in |
|---|---|---|
| Does the frame budget hold while a form is filled, and is a script's answer inside a frame? | **Bench (T5):** A-33. **Product (T12, T19):** A-84, A-118. **Judgement:** M-03 | [`Tech-Stack-Plan.md` §3.3](./Tech-Stack-Plan.md#33-assumptions-that-are-not-yet-verified), labelled **Stage 9's workload** |

The workload: `forms/fields-200.pdf` open in one pane, **a value committed every 250 ms** in tab order for 50 s (each
commit of an `invoice`-shaped field runs a cascade over the form's calculations), while **the other pane scrolls
`pages-900.pdf`** at Stage 4's D4-16 rate. Measured: (a) **the other pane's queued latency** — the quantity of Stage 2
T18 and Stages 4 to 8; (b) **a keystroke's script round trip** — an `AFNumber_Keystroke` event posted from the UI thread
to its answer applied; (c) **a cascade's time** — the commit posted to the script thread's last field answer, over a
form whose every one of 200 fields has a calculation (`forms/calc-200.pdf`, added at T1); (d) **commit-to-pixels** — the commit to the revision's first tile
on screen. The control column is the scroll alone, read first.

| Result | Means |
|---|---|
| **go** | (a) p95 inside **16.667 ms** and maximum **≤ 100 ms**; (b) p95 **≤ 16.667 ms**; (c) p95 **≤ 100 ms**. (d) is read and reported, **not graded** (`DW-4` owns it) |
| **go, with named custom work** | A figure leaves its bound under a named, reachable condition, and a change in this stage — a keystroke script that is one AF call run natively (plan §12), fewer reloads per cascade — brings it back. **The work is named in the verdict and done in the stage** |
| **no-go** | No change in this stage recovers it: D9-13 changes, a new decision recorded before T6 |

### 3.2 Appearances (plan D9-6, D9-7)

A field's appearance RawPage writes is judged **by what it shows, not by its bytes**:

1. **Text**: flattened (Stage 8's bake of the field's own appearance), PDFium's text of the field's rectangle **equals
   its display text** — the formatted value — character for character; every spacing glyph inked, no `.notdef`.
2. **Buttons**: `/AS` equals the value's state name; the `/On` appearance inks pixels inside the rectangle and `/Off`
   inks none beyond the border.
3. **Read by `pypdf`**: every widget RawPage changed has `/AP /N`; `/V` equals the label; **`qpdf --check` clean**.
4. **Elsewhere, by eye** (M-04, M-08): the value drawn in Acrobat and Firefox as in RawPage; Acrobat's or Firefox's
   regeneration on edit keeps the script of the value (plan Q2 ✅; plan §12's risk).

**`/NeedAppearances` is measured, not graded** (A-24): the pixels PDFium draws for a field RawPage did not change,
against RawPage's own appearance for the same value, reported per field type.

### 3.3 The script surface (plan D9-14, D9-15)

`tst_acroform` (portable) and `tst_fieldscript` hold every row; **T7 writes the whole table** from Adobe's *JavaScript
for Acrobat API Reference*, each row citing its section, and adds a row per member of `HostSurface.def`. **The rows this
guide fixes now:**

| # | Call (field value in) | Expect |
|---|---|---|
| 1 | `AFNumber_Format(2, 0, 0, 0, "", true)` on `1234.5` | `1,234.50` |
| 2 | `AFNumber_Format(2, 1, 0, 0, "", true)` on `1234.5` | `1234.50` |
| 3 | `AFNumber_Format(2, 2, 0, 0, "", true)` on `1234.5` | `1.234,50` |
| 4 | `AFNumber_Format(2, 0, 2, 0, "", true)` on `-3` | `(3.00)` |
| 5 | `AFNumber_Format(2, 0, 0, 0, "€", false)` on `5` | `5.00€` |
| 6 | `AFPercent_Format(1, 0)` on `0.256` | `25.6%` |
| 7 | `AFDate_FormatEx("yyyy-mm-dd")` on `December 27, 2026` | `2026-12-27` |
| 8 | `AFTime_Format(1)` on `14:05` | `2:05 pm` -- **amended at T7 from `2:05 PM`**: format 1 is printd's `h:MM tt`, and the reference's *util methods > printd* gives `tt` as *"am/pm indication"* with the example `am`, lowercase. `corpus/make-forms.py`'s row and `labels/forms-formats.json` follow (`make-corpus.py --verify`: 432 files byte-identical) |
| 9 | `AFSpecial_Format(1)` on `123456789` | `12345-6789` |
| 10 | `AFSpecial_Format(2)` on `5551234567` | `(555) 123-4567` |
| 11 | `AFSpecial_Format(3)` on `123456789` | `123-45-6789` |
| 12 | `AFRange_Validate(true, 0, true, 100)` on `101` | refused (`event.rc` false), the range in the message |
| 13 | `AFSimple_Calculate("SUM", ["a", "b"])`, `a` 2, `b` 3; and `"PRD"`, `"AVG"`, `"MIN"`, `"MAX"` | `5`; `6`, `2.5`, `2`, `3` |
| 14 | simplified field notation `a * (b + 1)`, `a` 2, `b` 3 | `8` |
| 15 | `util.printf("%.2f", 3.14159)`; `util.printd("yyyy-mm-dd", new Date(2026, 11, 27))` | `3.14`; `2026-12-27` |
| 16 | `AFNumber_Keystroke(2, 0, 0, 0, "", true)`: change `a` after `12`; change `.3` after `12` | refused; accepted |
| 17 | `AFSpecial_KeystrokeEx("999-AAA")`: `123-abc`; `12a-abc` | accepted; refused |
| 18 | `app.launchURL("https://example.com")`, `this.submitForm(…)`, `util.readFileIntoStream()`, `app.setTimeOut(…)`, `Net.HTTP` | each **blocked**: an exception in the script, and a report naming the member, the field and the trigger |
| 19 | `while (true) {}` | stopped within the event budget (≤ 200 ms + 100 ms), reported; the document's scripts stop |
| 20 | an array grown without bound; a function recursing without bound | stopped at the memory limit -- **or by the event's time, whichever comes first, inside row 19's bound** (amended at T7 with I-03) / the stack, reported, the process alive |
| 21 | `typeof std`, `typeof os`, `import("os")` | `undefined`, `undefined`, refused |

**T7's rows (2026-12-30).** Rows 1 … 17 are held TWICE: against the native library (`core/forms/AcroForm`,
`tst_acroform`), and by a script through the host (`tst_fieldscript`'s *the formats rows again as a script reaches them*,
22 calls) -- so a row green natively and wrong through the bridge is red. Rows 18 … 21 are `forms/scripts-hostile.pdf`'s
ten labels, run from the labels file (`tst_fieldscript`'s *every hostile script …*) and in the product (A-50). **A row
per member of `core/forms/HostSurface.def`: the 111 rows are the file's own**, each citing its section of Adobe's
*JavaScript for Acrobat API Reference* in its last column, and `tst_fieldscript`'s *every member of the table answers*
reads the `.def` itself (convention 17) and asserts its census, 111. They are not copied into this guide: a second copy is
the one that goes stale (`CLAUDE.md` → *How to write it*, rule 1). **The AF functions are not in Adobe's reference**
(searched at T7: it documents `app`, `util`, `event`, `field`, `color` and the rest, not `AForm.js`); their 21 rows say
so and cite the rows above, which fix their behaviour.

### 3.4 Recognition (plan D9-34)

Over every `forms/recognize-*.pdf`, against its labels: a proposal **matches** a labelled field when their rectangles'
intersection over union is ≥ 0.5 (each label matched once, greedily by IoU). **Precision ≥ 0.90** (matched proposals
over proposals), **recall ≥ 0.85** (matched labels over labels), **type right ≥ 0.90** of matched pairs. Reported per
fixture and pooled; graded on the pooled figures. **These bars are the plan's and are not moved after the measurement**;
a miss goes to the user (plan §12).

### 3.5 Form data (plan D9-21, D9-22)

For `every-type.pdf` and `invoice.pdf`, in each of FDF, XFDF, XML, CSV and TSV: **export, import into a fresh copy, and
the model's values equal the original's** (a password field excepted, D9-5); **our exports read by Python's own
parsers** (`xml.etree`, `csv`; FDF by the generator's reader) to the labels; **Acrobat-shaped files import** to the
labels; each malformed file **refused by name**, nothing changed.

### 3.6 Forms elsewhere (manual)

A form RawPage filled (M-04) and one it made (M-08) opened in **Acrobat and Firefox**: every value drawn as in RawPage;
filled there and saved; reopened in RawPage with those values. The exit criterion *"a RawPage-authored form fills
correctly in another reader"* is M-08.

### 3.7 XFA (plan D9-35)

`xfa-static.pdf` normalized: every bound field's AcroForm `/V` equals the datasets' value, `/XFA` absent, `pypdf` and
PDFium read the same fields; undo restores the file's form. `xfa-dynamic.pdf`: the report names every subform, field
and script by its path, and **no byte** of the document changes.

---

## 4. Traceability — plan → case

| Plan | Cases |
|---|---|
| T1 — the corpus (§5.2, D9-38) | A-01 … A-04 |
| T2 — the engine (Q1, D9-13) | A-05 … A-09 |
| T3 — the model (D9-2, D9-26, D9-37) | A-10 … A-17 |
| T4 — appearances (D9-6, D9-7, §3.2) | A-18 … A-27 |
| T5 — the write path, A2's bench (D9-1, D9-4, D9-5, D9-12, D9-40) | A-28 … A-36 |
| T6 — filling (Q2, D9-8 … D9-11) | A-37 … A-46, M-03 |
| T7 — the script host (Q1, D9-13 … D9-16, §3.3) | A-47 … A-55, M-07 |
| T8 — format, validate, calculate (Q8, D9-17 … D9-19) | A-56 … A-62, M-02 |
| T9 — actions (Q3, D9-20) | A-63 … A-68 |
| T10 — data (D9-21, D9-22, §3.5) | A-69 … A-76, M-05 |
| T11 — flatten, print, inserted pages (Q6, D9-23 … D9-25) | A-77 … A-83, M-06 |
| T12 — the filling half through the product | A-84 … A-88, M-01, M-04 |
| T13 — Design mode and tools (Q7, D9-27 … D9-29, D9-39) | A-89 … A-96, M-08 |
| T14 — properties (D9-30) | A-97 … A-101, M-09 |
| T15 — orders and the pane (D9-31) | A-102 … A-105, M-10 |
| T16 — signature and barcode fields (Q5, D9-32, D9-33) | A-106 … A-110, M-12 |
| T17 — recognition (D9-34, §3.4) | A-111 … A-113, M-11 |
| T18 — XFA (D9-35, §3.7) | A-114 … A-117, M-13 |
| T19 — whole stage | A-118 … A-122 |
| Issues found on the way (§8) | A-123 (I-02) |

---

## 5. Automated verification — I run this

Each case: **Steps** · **Expect** · **If it fails**. A case's result is written beneath it, with its date and task.

### 5.1 The forms corpus (T1)

**A-01 · The generator is deterministic**
**Steps** `python corpus/make-corpus.py --verify`, twice — it regenerates every generator's files twice in one process and compares them with the tree (amended at T1: `make-forms.py` has no `--verify` of its own, as no generator has). **Expect** Every file byte-identical to the tree's, both runs. **If it fails** S2.
**Result (T1, 2026-12-27):** ✅ *"424 files regenerate byte-identically"*, twice; no earlier corpus file moved (`git diff -- corpus/*/` empty). 68 of the 424 are T1's: 25 PDFs, 26 labels (one a PDF and one for the malformed exchange files) and 17 exchange files.

**A-02 · Every new fixture is a golden case or excluded with a reason**
**Steps** `golden-update --check-manifest`. **Expect** Clean; each `forms/` file a case or a row with its reason. **If it fails** S3.
**Result (T1, 2026-12-27):** ✅ *"235 corpus files, 177 with baselines and 58 excluded with a reason"* — every `forms/` file a case, none excluded; **78 baselines** (26 pages at three resolutions), every page looked at before it was kept, three files recaptured after looking (`golden/UPDATES.md`, four entries 2026-12-27). Measured, not graded: with `/NeedAppearances` true PDFium draws its OWN appearance for every field, those with an `/AP` too (`golden/manifest.json`'s note on `forms/needappearances.pdf`; A-24 is the case that measures it).

**A-03 · An independent reader agrees with the labels**
**Steps** `python tests/gates/check-forms-pypdf.py --self-test` — its four damaged labels first, each of which must be reported — reading each fixture with `pypdf` (names with inheritance, `/FT`, `/Ff`, `/V`, widgets, `/CO`, each page's `/Tabs`); and `make-corpus.py --check-faults`, whose `corpus/formscheck.py` holds the same claims and the actions to the bytes with the standard library. **Expect** Names, types, flags, values, defaults, options, `/CO` and `/Tabs` equal the labels — so the labels describe the files, not RawPage. **If it fails** S2 (the corpus is wrong).
**Result (T1, 2026-12-27, here):** ✅ *"check-forms-pypdf self-test: 4 of 4 controls fired"*, then *"(pypdf 6.16.1): 25 fixtures, 708 fields, 0 problem(s)"*; *"every Stage 5, 6, 7, 8 and 9 fixture carries what its row claims"*, and `make-corpus.py --self-test` *"32 of 32 controls fired"* (five of them T1's, each matched to the file it damaged). **CI (run 52172984449 on `27c6c98`, read 2026-12-28):** ✅ the step *Stage 9 A-03, A-04* in `portable-asan`: *"4 of 4 controls fired"*, *"(pypdf 6.16.1): 25 fixtures, 708 fields, 0 problem(s)"*.

**A-04 · The files are what they claim**
**Steps** `tests/gates/check-qpdf.py` over `forms/*.pdf`, its truncated-stream control first; `xml.etree` and `csv` over `exchange/forms-*` (in `formscheck.py`). **Expect** Good files clean; each malformed one failing as its label says. **If it fails** S3.
**Result (T1, 2026-12-27, here, qpdf 11.9.1):** ✅ *"25 file(s), 0 failed …; the truncated-stream control rejected"*; the ten good exchange files read by `xml.etree` and `csv` equal to their labels, the five `forms-malformed.*` files each refused and the two `forms-doctype.*` files each carrying their DOCTYPE (`formscheck.py`, inside `--check-faults`). **CI (run 52172984449):** ✅ *"qpdf check: 25 file(s), 0 failed"*, the truncated-stream control rejected.

### 5.2 The engine (T2) — plan Q1 ✅

**A-05 · Both presets build with QuickJS-ng** — **Steps** both presets `--clean-first`. **Expect** 0 warnings in our code; the port's build log names Qt's GCC 13.1.0 (P-1). **If it fails** S2; Q1 returns to the user.
**Result (T2, 2026-12-28):** ✅ the port's own configure log: *"The C compiler identification is GNU 13.1.0"*, `CMAKE_C_COMPILER` `C:/Qt/Tools/mingw1310_64/bin/x86_64-w64-mingw32-gcc.exe`, `QJS_BUILD_LIBC=OFF`, a static `libqjs.a`; `x64-release --clean-first` **0 `warning:` and 0 `error:` lines**, 717 C++ objects, 768 steps, 365 s; `x64-debug --clean-first` **0 and 0**, 717 objects, 768 steps, 2,189 s with its configure (the same QuickJS-ng ABI installed). Every `[9]` case green in both, and both whole suites 2789/2789.

**A-06 · The licence of what we now link** — **Steps** `checks`. **Expect** `license-audit` clean with `MIT AND Unicode-3.0` on the allowlist; the map's row equal to the installed port's own `vcpkg.spdx.json` — **the control**: the row read against the port before the allowlist changes, red. **If it fails** S2.
**Result (T2, 2026-12-28):** ✅ **the control first**: with the `quickjs-ng` row in `spdx-map.json` and the allowlist unchanged, `checks` stopped on *"BLOCKING quickjs-ng: licence 'MIT AND Unicode-3.0' is not on the allowlist"*; the row equals the installed `vcpkg.spdx.json` (`MIT AND Unicode-3.0`) and the copyright file is the two texts it names (MIT, then UNICODE LICENSE V3). With the whole expression on the allowlist: *"license-audit: clean -- 24 components"*, and `THIRD-PARTY.md` gained its row.

**A-07 · The Linux build links it into `core/`** — **Steps** CI's `portable-asan`, read from its log. **Expect** QuickJS-ng from vcpkg; every portable `[9]` case green; no sanitizer line. **If it fails** S2.
**Result (CI run 52172984449 on `27c6c98`, read 2026-12-28):** ✅ `quickjs-ng:x64-linux@0.16.1` built from vcpkg in both Linux jobs; `portable-asan` *"100% tests passed, 0 tests failed out of 1561"*, T2's nine `fieldscript` cases and T3's form-model cases among them; no sanitizer line. That job FAILED on its later veraPDF step -- Stage 9 guide I-02, not this case's.
**Amended with I-08 (2026-12-31):** the engine is 0.19.0 from the overlay port `tools/ports/quickjs-ng`, with one patch of ours. **Read from CI run 52908482558 (`43b3a9d`, I-08's push, 2026-12-31):** the overlay built in both portable jobs, and the ASan suite over it green, *"100% tests passed, 0 tests failed out of 1630"*.

**A-08 · The budgets hold** `[run-serial]` — **Steps** `tst_fieldscript "[9-A-08]"`: an endless loop, an allocation bomb, unbounded recursion, each in its own document's runtime, each under a 10 s watchdog. **Expect** each stopped inside D9-13's budget (≤ 300 ms for the loop; at 64 MiB; at the stack limit), reported; that document's later events not run and reported; **another document's runtime unaffected**. **Plants**: the interrupt handler removed (red by watchdog); the memory limit removed (red). **If it fails** S1.
**Result (T2, 2026-12-28, `x64-release`):** ✅ six cases tagged `[9-A-08]`, all green, in the whole run too (2789/2789). Four loops -- bare, inside `try`, a catastrophic regular expression, a promise's reaction -- each **OverTime at 200 ms**; three bombs **OverMemory at 41, 7 and 85 ms** (in `x64-debug`, whose libqjs is vcpkg's unoptimized build, the third at 206–217 ms -- the case's bound is therefore every run's, 200 ms + 100, not the event's alone), at most 66,535,624 bytes held of the 67,108,864 (two of them catch the engine's out-of-memory error and carry on, and are ended at the next poll all the same); recursion **OverStack** at once; a cascade's 50 ms deadline ends a loop under 150 ms; each stop names its script and turns the document's next event away (`NotRun`), another document's runtime untouched, *Run scripts again* a fresh runtime. **Measured, not chosen:** a string doubled without bound is a rope in QuickJS-ng -- it reaches the length limit holding 165 KB and is ended by the clock, not by memory. **Plants**, each built and run alone: the interrupt handler removed -- *"WATCHDOG: 'runaway' still running after 10 s"*, exit 124; the memory limit removed -- the first bomb **held 5.5 GB and was ended by the clock after 3,061 ms**, OverTime where OverMemory was expected, red. That second plant is also a finding about the budgets: the interrupt is polled between bytecodes, so native work (here a collector walking a 5 GB heap) runs past the clock, and **the two budgets hold only together** -- the memory limit is what keeps native work short.
**Amended with I-08 (2026-12-31, QuickJS-ng 0.19.0 and its patch, `x64-release`):** ✅ **seven** cases. The new one, *"a native walk over a sparse array is stopped inside the event budget"*, holds five native walks -- `new Array(100000).join('')` in a loop, `reverse` over `{length: 1e15}`, `sort` over `{length: 1e9}`, a join inside `try {} catch {}`, upstream's own `indexOf` -- each OverTime inside 200 + 100 ms (1.003 s for the five); its plant, the overlay built without the patch: the join loop 3,326 ms, then the watchdog on the reverse (exit 124). **The rope moved:** since 0.18 the length limit is an uncatchable InternalError, so `s += s` in `try {} catch {}` ends at 0 ms as the script's own exception (*"string too long"*, 179,041 bytes held), Threw, nothing stopped -- where 0.16 caught it and the clock ended the run; the case reads the new measurement. The two bombs that catch the out-of-memory error can no longer catch it and end at once, still OverMemory. The plants above are 0.16.1's and not re-run.
**Amended with I-11 (2026-12-31, `x64-release`):** ✅ the bomb case runs its three bombs **twice**. Under the decided budgets each must be stopped by the memory limit **or** the clock (whichever comes first, since I-03's fix), inside 200 + 100 ms and 64 MiB. Under a 2 s clock and the decided 64 MiB each must be **OverMemory**. Read: OverMemory at 36, 6 and 49 ms in both passes; `[fieldscript]` 27 cases, 1596 assertions. The plants are I-11's.

**A-09 · No door out of the sandbox** — **Steps** `tst_fieldscript "[9-A-09]"`; `vcpkg list quickjs-ng`. **Expect** §3.3 row 21; the installed port without its `libc` feature. **If it fails** S1.
**Result (T2, 2026-12-28):** ✅ `typeof std` and `typeof os` are `undefined`; `import("os")` rejected (*"refused: …"*), and a static `import` a SyntaxError; none of `print`, `console`, `scriptArgs`, `performance`, `atob`, `btoa`, timers, `require`, `process`, `fetch`, `XMLHttpRequest`, `WebAssembly`, `Worker`, `navigator`, `gc`, `bjson` on the global object. **Amended at T7 (2026-12-30):** `console` left the list -- it is a host object of the table now
(`HostSurface.def`'s *Console*, the reference's *console*), its output logged under `script`, never printed; the case
says so at the list. By hand: `vcpkg list quickjs-ng` names `quickjs-ng:x64-mingw-dynamic 0.16.1` and no `quickjs-ng[libc]`; `nm` over `libqjs.a` finds four objects (`quickjs`, `libregexp`, `libunicode`, `dtoa`) and no `quickjs-libc`.
**Re-read with I-08 (2026-12-31):** `vcpkg list quickjs-ng` names `quickjs-ng:x64-mingw-dynamic 0.19.0` (from the overlay port) and no `quickjs-ng[libc]`; `nm` over `libqjs.a` finds the same four objects (`quickjs`, `libregexp`, `libunicode`, `dtoa`) and no `quickjs-libc`; `[9-A-09]` green in the whole `x64-release` run.

### 5.3 The model (T3)

**A-10 · Every fixture reads as its labels** — **Steps** `rawpage_render_tests "[9-A-10]"`. **Expect** For each `forms/` fixture and `ordinary/forms-acroform.pdf`: every field's full name, type, flags, value, default, options, widgets (page, rectangle), actions by trigger, `/CO` and `/Tabs` equal the labels. **If it fails** S2.
**Result (T3, 2026-12-28, `x64-release`):** ✅ `tst_formreader "[9-A-10]"`: **25 labelled forms, 708 fields compared field by field** against `labels/forms-*.json` -- full name, type, `/FT`, flags, value, default, identity, `/MaxLen`, `/Q`, `/TU`, `/DA`, which keys were inherited, options, each widget's page, object, rectangle and on state, and every trigger with its script -- and each file's `/CO`, `/Tabs`, `/Annots` order and `/NeedAppearances`; a field read and not labelled, or labelled and not read, is named. `ordinary/forms-acroform.pdf` against its Stage 2 generator, transcribed: 9 fields. **The control**: one label field removed is reported INVENTED. A widget's `/AP` states are compared only where the label says it has an appearance (`needappearances.pdf`'s check box has none, so no states to read).

**A-11 · The model agrees with PDFium** — **Steps** the same, over every corpus file with an `/AcroForm` (`signed/` and `export/` included). **Expect** For every field: name, type, value, flags and widget count equal `FPDFAnnot_GetFormField*`'s; **0 disagreements**. **If it fails** S2.
**Result (T3, 2026-12-28):** ✅ **every corpus PDF with a form: 36 files, 758 fields, 779 widgets; 0 disagree** -- through the shipped backend, which holds `FormReader`'s model to `PdfiumDocument::formFacts` at open and refuses on the first difference. A button's value is compared as `/V` mapped through `/Opt`, not as the widgets show it -- which would make the comparison unable to see the very disagreement A-12 plants -- and not at all where a widget draws no on state (no `/AP`, where PDFium has nothing to state). **Plant** (built and run alone, then reverted): the reader made to drop an INHERITED `/Ff` -- red in both cases: A-10 on `hierarchy.pdf`'s labels, A-11 *"1 disagree: forms/hierarchy.pdf (error.form.readingsDisagree address.street: flags 0, the engine's 2)"*.

**A-12 · A disagreeing form is read-only and says so** — **Steps** a backend double that reads one value differently. **Expect** The form refuses fill and design, the message bar names the reason; **control**: the agreeing double leaves it editable. **If it fails** S2.
**Result (T3, 2026-12-28):** ✅ **Through the shipped backend, a planted FILE** -- a check box whose `/V` is `/Yes` and whose widget shows `/Off`, so the two readers state different values: refused `error.form.readingsDisagree`, context *"agree: the value"*, while page edits stay allowed; its twin with `/V /Off` fillable. **In `core/`, doubles** (`tst_formmodel`): eight facts planted one at a time -- name, type, flags, widget count, value, a widget the engine files under no field, one it does not list, two fields of one name -- each refused naming the field, **the agreeing double asserted first**. **On the message bar** (`tst_documentchrome`): `Kind::HasForm` with the catalog's words and the refusal's context; the control, the same model fillable, shows none, nor does one refused for a protected file's reason (its own banner says it). **Plant** (built and run alone, then reverted): `assess` blind to values -- red in both, the planted file opening fillable (`tst_formreader.cpp:438`) and the value double not refused (`tst_formmodel.cpp:82`). *Deviation:* the guide's *backend double* is a real file through the real backend, plus `core/` doubles; *refuses fill and design* is the refusal itself -- nothing fills or designs until T5 and T13, whose commands read it.
**Amended at T6 (2026-12-29):** a FILLABLE form now shows `Kind::HasForm` too (D9-10, the form's bar with *Highlight Fields*), so the message-bar control no longer asserts no bar: it asserts the fillable model's bar carries NOT the refusal's words (`tst_documentchrome "[9-A-12]"`); a protected file's form still shows none. (That a refused form's bar is shown whatever `forms/showFormBar` says is the code's rule, `ui/shell/MainWindowForms.cpp`, and no case asserts it.)

**A-13 · Names, inheritance, bounds** — **Steps** `hierarchy.pdf`; `malformed/` plus a `/Kids` loop and 100,001 fields. **Expect** Inherited `/FT`, `/DA`, `/Ff` resolved; a field with two widgets on two pages is one field; the loop ends; the walk stops at `kMaxFields` and says so. **If it fails** S2.
**Result (T3, 2026-12-28):** ✅ `hierarchy.pdf` (`tst_formreader`): `/FT`, `/Ff` and `/DA` inherited and said to be; `fieldsUnder("address")` its two; `total` one field with two widgets on pages 1 and 2; two required. **Bounds** (`tst_formmodel`, over forms built in the test): a `/Kids` loop ends, noted `NodeVisitedTwice`; a 40-level chain stops at the 32nd, noted `DepthLimit`, and is read-only by `error.form.truncated` -- **the control** at exactly 32 levels is read whole and fillable; **100,001 fields stop at 100,000**, noted `FieldLimit`, read-only, in 0.55 s; a direct field's identity, a grandparent's attributes, the form's `/DA` and `/Q`, a script in a stream and a `/Next` chain, a `/CO` entry that is no field. `malformed/` through A-16's replay.

**A-14 · Identity is not the name** — **Expect** A read field's identity is its object number and survives a rename; a created field's is its first widget's `/NM`, kept across save and reopen. **If it fails** S2.
**Result (T3, 2026-12-28):** 🟡 **the read half** ✅: every labelled field's identity is its label's object number, a direct field's its holder and position, each round-trips through its text; a rename through `mutableField` (the commands' door, T5's -- a back door until then, said at the case) keeps it. **The created half -- a field's `/NM` across save and reopen -- is T13's**: no field can be created before it.

**A-15 · An unsaved value is found** (D9-26) — **Steps** set a value, unsaved; `Ctrl+F` with *form fields* on; Advanced Search over a closed copy. **Expect** The open document's hit is the new value; the closed file's is its saved value; Stage 5's field-search cases unchanged by name. **If it fails** S2.
**Result (T3, 2026-12-28):** 🟡 **at the engine** ✅ (`tst_searchclasses "[9-A-15]"`, the shipped search assembly over `search-classes.pdf`): **the control first** -- the model's units find what the engine's find, the same field once at the same rectangle; a value the model holds and the file does not (`wombat`, the label's control word) is found from the model and not from the file, and the file's `walrus` from the engine alone; fields off, nothing; a password's value never a unit, its name still one. Stage 5's A-76 … A-79 green unchanged. **Through `Ctrl+F` after typing, T6's**: the find bar's field source is wired (`DocumentWindow`), but nothing types a value until the overlay; the value here is changed through `mutableField` (said at the case). **Plants** (each built and run alone, then reverted): a password's value made searchable -- red in `tst_formfield` and here; **the engine's field units kept beside the model's -- GREEN on its first plant**: with comments off a run never reads the engine's page part, so every search the case made passed the plant. Three assertions were added with comments on and no store comments, where the part IS read for its comments and carries the file's fields; re-planted, red at the first of them (`walrus` found from the file). Convention 22's lesson, met again.
**Result (T6, 2026-12-29, `x64-release`), the typed half:** ✅ (`tests/composition/tst_formfind.cpp`, the product's composition and the shipped engine): `every-type.pdf`'s `name` given the keyboard on the page, *Quokka Lin* typed into the overlay's editor key by key and committed with `Enter`, not saved -- the find bar (`Ctrl+F` from the page, `search/includeFields` on) finds it as ONE field hit; the value the file holds, *Ada Lovelace*, is no longer found; fields off, nothing. **What it does not cover** (said at the case, convention 19): WHICH reading found it. After a commit the engine's document is the composed revision, so the engine's own field units carry the typed value too -- **three plants of the find bar's field source stayed GREEN** (none at all; the model's units taken on the first search and kept; taken at open and kept), and the reason was read from the first: with no source the engine's reading found the value. That the model's units are searched and the engine's left out stays this case's T3 half, whose plant was red. Convention 22's lesson, met a third time.

**A-16 · `fuzz_form_pipeline`** — **Steps** the target's build; its body replayed by `tst_formpipeline` over its seeds, the `malformed/` files and 400 random inputs; `gates.fuzz_workflows`; `gates.fuzz_count`. **Expect** Builds; replay clean; in `ci.yml` and `fuzz-soak.yml`; **ten** targets. **If it fails** S2.
**Result (T3, 2026-12-28, Windows half):** ✅ `tst_formpipeline`: **236 corpus files** (226 walked, 758 fields and 779 widgets through the body) and **400 damaged forms** (fixed seed; 386 walked, 8,456 fields), clean; **the controls**: six faults planted in a clean reading of `hierarchy.pdf`, each named by its own invariant, and the agreement's facts shown not to be vacuous. `gates.fuzz_workflows.repository` reads **10 targets, each run by `ci.yml` and `fuzz-soak.yml`**, `gates.fuzz_count.*` green on its fixtures; `RAWPAGE_EXPECTED_FUZZ_TARGETS` is 10, asserted where `portable-fuzz` configures. **CI (run 52172984449 on `27c6c98`, read 2026-12-28):** ✅ `portable-fuzz` configured and *"all ten targets linked"*, `fuzz_form_pipeline: linked`; the step *S9 A-16 -- fuzz_form_pipeline* *"Done 7132 runs in 61 second(s)"*, no artifact. **The soak (scheduled run 52283663394 on `59173ec`, read 2026-12-29):** ✅ *"Done 24463 runs in 601 second(s)"*, 1,744 units added, peak 668 MB, no artifact, no watchdog line. **The soak of scheduled run 52732536909 on `41da643` (2026-12-30, read 2026-12-31):** ❌ aborted at 24,582 runs, *"two fields with one identity"*, its input kept as the run's artifact -- **I-06** (§8), fixed 2026-12-31; the other nine targets clean.

**A-17 · An encrypted form is not filled** — **Steps** `encrypted/` with a field added by the generator. **Expect** Fields read from the engine, shown, not fillable, the reason said (D2-6). **If it fails** S2.
**Result (T3, 2026-12-28):** ✅ a fixture added at T3, `encrypted/form.pdf` (`corpus/make-encrypted.py`, AES-128, its `/T`, `/V` and `/DA` encrypted strings; qpdf and pypdf read it with the password): one field, `name`, its value *Ada Lovelace*, on page 1, read from the engine, with no identity, refused `error.edit.encrypted`; the message bar's `Protected` banner is the reason said, and `HasForm` does not repeat it (A-12's control).

### 5.4 Appearances (T4)

**A-18 · Text drawn is the display text** — **Steps** each text field of `every-type.pdf` and `hierarchy.pdf` set to a labelled value, its appearance built, flattened. **Expect** §3.2 (1); left, centre and right quadding by the glyphs' boxes. **Plant**: the builder drops the last character → red. **If it fails** S1.
**Result (T4, 2026-12-28, `x64-release`):** ✅ `rawpage_render_tests "[A-18]"` (`tests/render/tst_fieldappearance.cpp`): every text field and combo box of `every-type.pdf` and `hierarchy.pdf` set to its label's value (an empty one to *typed <name>*), each widget's appearance built and written as an incremental update, the file flattened through the shipped bake (`FlattenContentCommand`, Save a Copy): **every-type 17 widgets, 16 with text read back; hierarchy 9 of 9** -- the seventeenth is `secret`, a password, which reads back no text (D9-5). PDFium's text of each rectangle equals the display text, spaces counted (shown, not generated), no U+FFFD; left, centre and right quadding by the glyphs' boxes within 1 pt (a comb is A-20's). **Plant** (built and run alone, then reverted): the last character dropped -- red, 25 assertions, *"withoutSpaces(got) == withoutSpaces(e.text)"*.

**A-19 · Multiline breaks where the layout breaks** — **Expect** The appearance's lines equal `layoutTypedText`'s at the field's width; Thai broken between words (Stage 8c). **If it fails** S2.
**Result (T4, 2026-12-28, `x64-release`):** ✅ Latin: `notes` given a value of 17 words, its lines read from the flattened page by baseline equal `layoutTypedText`'s at the field's inner width and size. Thai (`scripts-any.pdf`'s `thai-multiline`, Stage 8c's breaker): the appearance has one text matrix per laid-out line, each one leading below the last, and the text the flatten adds to the page equals the sample. **Measured on the way**: a cluster written inside `/ActualText` (Thai's, Hebrew's, Arabic's, Devanagari's -- D8c-5) is placed by PDFium's text in the FORM's own space, not the page's (Hebrew and Arabic within 25 pt of the page's origin), so Thai's lines are read from the stream and its text from the page, not from the field's rectangle. **Plant** (built and run alone, then reverted): multiline laid out unwrapped -- red, *"linesIn(...) == linesOf(layout.value())"*.

**A-20 · Comb** — **Expect** `/MaxLen` cells; one grapheme cluster per cell, each glyph's centre inside its cell. **If it fails** S2.
**Result (T4, 2026-12-28, `x64-release`):** ✅ `comb` (`/MaxLen` 8) with *AB12CD34* and with *AéBç3* (a combining mark and a precomposed letter): one grapheme cluster a cell, each glyph's centre inside its cell, compared in NFC; comb dividers in the border colour. **Plant** (built and run alone, then reverted): a comb drawn as one line -- red, *"cells.size() == clusters.size()"*.

**A-21 · Auto-size** — **Expect** The size is the largest that fits, within 0.5 pt (checked by laying out at +0.5 pt: overflows); a second build at the same geometry does not search (the cache's counter). **If it fails** S3.
**Result (T4, 2026-12-28, `x64-release`):** ✅ `autosize` (`/DA` size 0): *small* **13.3 pt**, a 61-character value **7.5 pt**, multiline twelve words **7.2 pt** -- each fits at its size and not at +0.5 pt by `layoutTypedText`; the second build of the same value and geometry searches nothing (`autoSizeSearches` moved by one, not two); `/DA` keeps its 0. **Plant** (built and run alone, then reverted): the cache never read -- red, *"autoSizeSearches() == before + 1"*.

**A-22 · Check boxes and radio buttons** — **Expect** Each of the six styles draws its ZapfDingbats glyph in `/On`, nothing in `/Off`; `/AS` follows the value; *in unison* buttons switch together. **If it fails** S2.
**Result (T4, 2026-12-28, `x64-release`):** ✅ the six styles (check, circle, cross, diamond, square, star: ZapfDingbats 4, l, 8, u, n, H) on and off: states `[Yes, Off]`, `/AS` the value's, `/ZaDb` and the style's code shown in `Yes`, no text in `Off`, `/DA` `/ZaDb`; rendered at 216 dpi, more than 40 inked pixels inside each box on, **0 off**. A radio group (`choice` set to B) `[Off, B, Off]`; `unison` (*in unison*) set to *same* -- both buttons of that state on; a circle-styled radio with a border drawn round (curves, no `re`). **Plant** (built and run alone, then reverted): `/AS` always Off -- red, 16 assertions.

**A-23 · Choice fields** — **Expect** A combo box draws its value; a list box its visible items, the chosen ones on a marked band (pixels inside each chosen row's rectangle). **If it fails** S2.
**Result (T4, 2026-12-28, `x64-release`):** ✅ combo boxes `country` (*Taiwan*, its `/Opt` display) and `city` (*Reykjavik*, an editable combo's own text) read back from the flattened page; list boxes `fruit` (chosen 1) and `tags` (chosen 0 and 2) rendered at 216 dpi: **more than 200 band-coloured pixels in each chosen row, 0 in each other**, measured in the row's right 40 pt -- the engine draws text with coloured fringes, 2 to 6 of which matched the band's colour in a row's text part on the first run. **Plant** (built and run alone, then reverted): no band behind a chosen row -- red, *"marked > 200"*.

**A-24 · `/NeedAppearances` measured** — **Steps** `needappearances.pdf`: what PDFium draws for each untouched field, against RawPage's appearance for the same value. **Expect** Read and recorded per field type, with figures — **not graded** (D9-6). **If it fails** —.
**Result (T4, 2026-12-28, `x64-release`) -- measured, not graded:** `needappearances.pdf`, each widget's rectangle at 144 dpi, three readings: the file **as is**; with **RawPage's appearance** built for every field's own value and `/NeedAppearances` **kept true**; the same with it **written false**. *Drawn* is any channel below 224, *dark* all three below 128; *differ* counts pixels unlike the file as is.

| Field | Type | In the file | As is: drawn / dark | Ours, flag kept: drawn / dark, differ | Ours, flag false: drawn / dark, differ |
|---|---|---|---|---|---|
| `text-a` | text | no `/AP` | 2547 / 1641 | 2547 / 1641, **0** | 2551 / 1641, 1190 |
| `text-b` | text | `/AP` | 2551 / 1632 | 2551 / 1632, **0** | 2555 / 1632, 1210 |
| `multi` | text, multiline | no `/AP` | 2573 / 1726 | 2573 / 1726, **0** | 2577 / 1725, 953 |
| `check-a` | check box | `/AP` | 354 / 283 | 354 / 283, **0** | 488 / 368, 223 |
| `check-b` | check box | no `/AP` | 354 / 284 | 354 / 284, **0** | 488 / 368, 223 |
| `radio`, first | radio, off | `/AP` | 0 / 0 | 0 / 0, 0 | 0 / 0, 0 |
| `radio`, second | radio, on | `/AP` | 167 / 154 | 167 / 154, **0** | 560 / 494, 462 |
| `combo` | combo box | no `/AP` | 2923 / 1730 | 2923 / 1730, **0** | 2210 / 1515, 1542 |
| `list` | list box | `/AP` | 12072 / 10939 | 12072 / 10939, **0** | 12553 / 1964, 10948 |

**What it shows: while `/NeedAppearances` is true, PDFium draws its OWN appearance for EVERY field** -- one with no `/AP`, one with the producer's, and one RawPage has just given its own: not one pixel of RawPage's reaches the screen. Written false, RawPage's are drawn. So in such a form the shipped viewer would show PDFium's generator for a field RawPage changed, as well as for one it did not -- wider than plan §12's risk row (*"for untouched fields"*). **D9-6 kept by the user's choice, 2026-12-28**: the flag is left as found, so such a form shows PDFium's drawing on screen; a flatten, a print and a copy use RawPage's appearances whatever the flag (D9-23).

**A-25 · Any script** — **Steps** a value in each script of Stage 8c's table in a text field. **Expect** Drawn with no `.notdef`, extracted equal; `/DA` names the face's `RP…` resource, which `/AcroForm /DR` holds with no font program; a Latin value names `/Helv`. **If it fails** S1 (a letter wrong) or S2.
**Result (T4, 2026-12-28, `x64-release`):** ✅ **14 scripts**, each `scripts-any.pdf` field given its label's sample: Latin, Greek, Cyrillic, Armenian, Georgian, Hebrew, Arabic, Devanagari, Thai, Simplified and Traditional Chinese, Japanese, Korean, CJK punctuation. Read back ONE FIELD AT A TIME: the text the flatten adds to the page equals the sample, spaces aside, no U+FFFD, nothing unmapped (A-19's note: `/ActualText` text lies in the form's space, so a rectangle cannot find it). `/DA` names `/Helv` for a Windows-1252 value (*plain Latin, café*) and the family's `RP…` resource otherwise; `/AcroForm /DR` holds each such resource as a Type0 font whose descriptor has no `/FontFile`, `/FontFile2` or `/FontFile3`. **Plant** (built and run alone, then reverted): `/DA` always `/Helv` -- red, 14 assertions, *"embeddedFamilyByResource(da->font).has_value()"*.

**A-26 · Push buttons** — **Expect** Each layout (label only, icon only, icon over label, and the rest) places caption and icon as labelled; *push* behaviour writes `/D`, rollover `/R`. **If it fails** S3.
**Result (T4, 2026-12-28, `x64-release`):** ✅ `icon-over` (caption *Both*, a form-XObject icon) built at each `/TP` 0 … 6 and rendered: label only, icon only, caption below, above, right of and left of the icon (within 1 pt -- a character's loose box reaches past its line), and caption over the icon; the icon placed by `/MK /IF`. `/H /P` (the fixture's): `/AP` has `N`, `R` and `D`, the down background `/MK /BG` at three quarters (*0.1875 0.3 0.5625 rg*); `/H /I` builds `N` alone. **Plant** (built and run alone, then reverted): the icon never placed -- red, *"icon.empty() == (layout == 0)"*.

**A-27 · Readers agree** — **Steps** every field written by A-18 … A-26, saved. **Expect** §3.2 (3); the conformance checker's `fieldAppearance` and `needAppearances` rules raise nothing for a form RawPage wrote. **If it fails** S2.
**Result (T4, 2026-12-28, `x64-release`):** ✅ every field of `every-type.pdf` RawPage draws, set to its label's value and saved: the shipped backend reopens it with `FormModel::status()` agreeing (A-11's check), every written value read back, every widget with an appearance, every button's `/AS` a state of its `/N`; `ConformanceChecker` raises neither `fieldAppearance` nor `needAppearances`, nor `fieldAppearance` on `needappearances.pdf` with every field built. **§3.2 (3), by hand on this machine** (`RAWPAGE_FIELD_AP_DUMP` writes the four files and the values written): pypdf 6.16.1 *"every-type-built.pdf: 31 fields, 35 widgets, 30 values compared, 0 problem(s)"*, hierarchy 7 fields 9 widgets, needappearances 8 and 9, scripts-any 15 and 15, **0 problems** -- its controls first: `needappearances.pdf` as generated, 4 widgets with no `/AP /N`, and one value altered, each reported; `check-qpdf.py` with qpdf 11.9.1 *"4 file(s), 0 failed"*, its truncated-stream control rejected. **Plant** (built and run alone, then reverted): `/AS` never written -- red, 13 assertions, *"agreed"* (the engine and the walk disagree).

### 5.5 The write path and A2's bench (T5)

**A-28 · A value saved incrementally** — **Expect** The original bytes the prefix of the saved file; `pypdf` and PDFium read the new `/V`; only the field, its widgets' appearances and the update's own objects appended. **If it fails** S1.
**Result (T5, 2026-12-28, `x64-release`):** ✅ **COS half** (`tests/unit/tst_formfill.cpp`): a text in two scripts, a check box and a list's choice set by one `SetFieldValuesCommand` on `every-type.pdf` -- the update a save would write holds the three fields' dictionaries and NEW objects only (no page, no other field); saved through `SaveCoordinator`, the original bytes are its prefix, the first-party reader reads each value and the box's `/AS`, the field carries `/AP /N` and no `/RV`, and the sink's delta is then empty. **Engine half** (`tests/render/tst_formwrite.cpp`): seven fields of every kind a person fills, saved through the real `WinDurableFiles` and reopened by the shipped backend -- its form agrees with PDFium's reading (A-11's check), each value read back, each button's `/AS` a state of its `/N`, an unfilled field as it was; undone and saved again, each reads as the file had it. **By hand, this machine** (`RAWPAGE_FORM_WRITE_DUMP`): pypdf 6.16.1 *"every-type-filled.pdf: 31 fields, 35 widgets, 7 values compared, 0 problem(s)"* and the signed form 2 fields 0 problems -- its control first, one value altered, reported; qpdf 11.9.1 `check-qpdf.py` *"2 file(s), 0 failed"*, its truncated-stream control rejected. **Plant** (built and run alone, then reverted): `/V` never written -- red, the save refused by `RevisionWriter::verify` (`reconcileFields`).

**A-29 · Serialize and revert** — **Steps** `[serialize:SetFieldValuesCommand]`, `[revert:SetFieldValuesCommand]`. **Expect** The round trip equal; revert restores the model hash and the composed bytes. **If it fails** S2.
**Result (T5, 2026-12-28, `x64-release`):** ✅ `[serialize:SetFieldValuesCommand]`: three samples round-trip through `CommandRegistry` (a display text, three value forms at once, a line carrying what each field held before), and fourteen hostile lines are refused by `Result` -- no fields, an empty set, fields not an array, an id missing, negative, not of the form `obj:n` or not a string, a value of no form, items not text, a value over 65,536 characters, a display not text, a `before` not an object, an unknown key. `[revert:SetFieldValuesCommand]`: undone before a save, the model hash as it was and the sink's delta EMPTY; undone after a save and saved, the field's `/V`, `/AP`, `/DA`, `/AS`, `/RV` and `/I` written back byte-equal to the file's own; done again, drawn again. Refusals change nothing and make no undo step: a field not in the form, a field twice, a signature, a push button, a check-box state no widget has, two choices of a single-choice list, a choice not offered, `/MaxLen` passed, a line recorded from another value (`error.form.valueMoved`), and a good field beside a bad one. The appearance is built once: a second compose of the same update made at most one build and replayed the rest. **Plants** (each built and run alone, then reverted): revert never tells the sink -- red, 5 assertions, and A-32's sweep with it; a journal line's `before` dropped -- red, the round trip unequal; the build cache never reused -- red, *"fieldBuildsMade() - made <= 1"*.

**A-30 · Recovery replays values, never scripts** — **Steps** commits on `invoice.pdf` (whose tax script reads the clock), the session killed, recovered. **Expect** Every recorded value and display text; **no script runs during replay** (the runtime's event counter 0). **Plant**: replay that runs the cascade → red. **If it fails** S1.
**Result (T5, 2026-12-28, `x64-release`):** ✅ `recovery.kill_stage9` (`tests/platform/tst_recoverykill.cpp`, `rawpage_killprobe stage9`, `killprobe/Stage9Steps.h`): **twenty kills** during Stage 9's cycle on `invoice.pdf` -- one field, five fields at once, the date with a display text unlike its value -- *"between apply and the flush: 13; inside the flush: 7"*, the last step replayed one field 8, five fields 6 and a display text 6 times, up to 11 steps. Every acknowledged command recovered and at most one more; the file never written; the replayed model's hash and the composed update's SHA-256 equal to the same steps run on a pristine copy; **`FieldScript::runsStarted()` where it was before every replay**. **What it does not yet cover**: there is no script host before T7 and no cascade before T8, so a script that COULD run during replay does not exist yet; the invoice's clock-reading tax script is T8's to replay against. **Plant** (built and run alone, then reverted): a command that runs a script when applied -- red, 20 assertions, *"runsStarted() == scriptsBefore"* in every run.

**A-31 · A password is never written** — **Steps** type into the password field; save; export; kill and recover. **Expect** The value in no file byte, no journal line, no export; bullets on screen; gone after close. **Plant**: the overlay commits it → red. **If it fails** S1.
**Result (T5, 2026-12-28, `x64-release`), the write path's half:** ✅ (`tst_formfill.cpp`) `every-type.pdf`'s `secret` refused by the command's own rule (`SetFieldValuesCommand::fits`, asked directly), by the journal (no undo step, the model unchanged), as a journal line replayed, and by the sink handed it directly -- three walls, and `FormFieldOps::valued` a fourth at compose; nothing to save, the file byte-identical. **Deviation**: typing, the bullets on screen and the overlay's session-only value are T6's (the overlay does not exist yet), and export T10's; the guide's plant -- *the overlay commits it* -- becomes at T5 the two below. **Plants** (each built and run alone, then reverted): the command accepts a password -- red, *"fits(secret, …) == passwordNotStored"*; the sink accepts one -- red, 2 assertions.
**Result (T6, 2026-12-29, `x64-release`), the overlay's half:** ✅ (`tests/ui/tst_formoverlay.cpp "[9-A-31]"`, `rawpage_ui_tests`, offscreen, layout driven): the password field's editor echoes as a password; *hunter* typed and `Tab` -- no command (nothing to undo), no value in the model, the backend's sink told nothing; the overlay alone holds it, and the frame draws six bullets over the widget; back into the field, the editor opens on what was typed; the document closed and opened again, the overlay holds no password. Export remains T10's. **Plant** (built and run alone, then reverted): the overlay commits a password as any text -- red, 3 assertions.

**A-32 · Reversibility** — **Steps** `tst_reversibility` with Stage 9's classes as they land. **Expect** Each reverts to an identical compose. **If it fails** S2.
**Result (T5, 2026-12-28, `x64-release`):** ✅ `tst_reversibility`'s generator `form.setValues` gives every fillable field with a widget on the page a new value in ONE command where the form may be filled: **15,190 combinations over 229 editable corpus files, 0 failures** (3 of 232 not opened for editing, as before); Stage 8's A-116 over a Save As that rewrote, `forms/every-type.pdf` added to its files: 663 combinations of 46 commands, each command with something to do. **Plant**: A-29's revert that never tells the sink -- the sweep red.

**A-33 · A2 on the bench** `[run-serial]` — **Steps** `bench_pipeline --stage9`, alone, to a file. **Expect** §3.1, read; the control first. **If it fails** §3.1's rows.
**Result (T5, 2026-12-28, `x64-release`, two runs alone to a file):** READ -- **every graded figure inside its bound of `go`**; the verdict is the user's. Control (scroll alone) p95 8.22 and 8.38 ms; **(a)** the other pane while `fields-200.pdf` is filled: p95 **8.12 and 7.86 ms**, max 13.18 and 12.76; **(b)** a keystroke's script round trip p95 **0.154 and 0.142 ms**; **(c)** a 200-field cascade p95 **1.46 and 1.09 ms**; **(d)** commit-to-pixels p95 7.35 and 7.32 ms, max 10.5 (not graded). 200 commits, none refused, no tile unchanged; `journal.run` p95 4.9 ms; 200 appearances built and 19,900 replayed. **(b) and (c) were stand-ins until T7 and T8** (**(b) re-read through the host at T7, 2026-12-30: p95 0.290 and 0.316 ms**; **(c) re-read through the product's commit at T8, 2026-12-30: p95 5.01 and 4.59 ms**, 200 fields calculated and formatted per cascade, every answer right -- every graded figure inside again) -- the whole reading, and what it does not claim, is `Tech-Stack-Plan.md` §3.3's *A2 at Stage 9*. CTest runs it short as `bench.render.a2_stage9`.

**A-34 · A cascade is one step** — **Expect** On `invoice.pdf` a quantity's commit changes five fields; one `Ctrl+Z` restores all five. **If it fails** S2.
**Result (T5, 2026-12-28, `x64-release`), the one-step half:** ✅ on `invoice.pdf`, qty1 and the four fields its calculation would change -- line1, subtotal, tax, total -- set by ONE command: one undo restores all five, the model hash as it was, no display text left, the sink's delta empty, nothing left to undo. **Deviation**: the calculation that finds those four values is T8's; here the case gives them -- **found by the product at T8** (A-56: `1250` typed into `qty1`, the five changed by one command one undo takes back). **Plant** (built and run alone, then reverted): revert restores the first field only -- red, 5 assertions.

**A-35 · A signed form stays signed** — **Steps** a field filled in `signed/approval.pdf` (the generator adds one) and saved. **Expect** OpenSSL: the flipped copies rejected, every signature verifies (A4's check, `render.a4_product`'s shape). **If it fails** S1.
**Result (T5, 2026-12-28, `x64-release`):** ✅ the generator adds **`signed/approval-form.pdf`** (`corpus/make-signed.py`: `approval.pdf`'s shape with an empty text field, *Reviewer*; the four files before it regenerate byte-identical) and the signature gates take it (*"10 of 10 controls rejected, 5 of 5 signatures verify"*, *"shape check ok: 5 files"*); the golden manifest excludes it with its reason (`approval.pdf`'s page is captured), and Stage 7's Save As baseline counts it apart as newer than the baseline. `render.a4_product.form.openssl`: the field filled through `SetFieldValuesCommand` and saved through the real `WinDurableFiles`, the original bytes its prefix, the engine reading the value back; then OpenSSL -- *"flipped byte 303 (first range): rejected"*, *"flipped byte 18323 (second range): rejected"*, *"verify … approval-form.pdf#1: verified -- CMS Verification successful"*, the signed range ending at byte 19,653 of the 21,801 saved. Acrobat's reading is the walks'.

**A-36 · A rich-text field filled plainly** (D9-12) — **Expect** `/V` written, `/RV` gone, the status bar says so. **If it fails** S3.
**Result (T5, 2026-12-28, `x64-release`), the write path's half:** ✅ `every-type.pdf`'s `rich` (it carries `/RV`) filled with plain text and saved: `/V` the text, `/RV` gone, the command counting one field filled plainly (`richTextDropped()`). **Deviation**: the status bar that says so is T6's. **Plant** (built and run alone, then reverted): `/RV` kept -- red, *"written.find("RV") == nullptr"*.
**Result (T6, 2026-12-29, `x64-release`), the status bar:** ✅ (`tst_formoverlay "[9-A-36]"`): `rich` filled by typing and `Enter`, and the status bar names the field (`forms.status.richTextDropped`, the key resolved in `en`); **the control**: a plain field's commit says nothing of formatting. The count is read from the command the overlay ran (`SetFieldValuesCommand::richTextDropped`), never inferred.

### 5.6 Filling (T6) — plan Q2 ✅

**A-37 · `FormsFill` exactly while a field has focus** — **Expect** `ShortcutBinder`'s context is `FormsFill` with an editor or button focused, the Viewer otherwise. **If it fails** S2.
**Result (T6, 2026-12-29, `x64-release`):** ✅ (`tst_formoverlay "[9-A-37]"`, `rawpage_ui_tests`, offscreen, layout driven, the context read from the focus chain as `ShortcutBinder` reads it): the Viewer before anything; a text field CLICKED -- its editor has the keyboard and the context is *Forms -- Fill*; a check box clicked -- no editor, the page keeps the keyboard, still *Forms -- Fill*; a press away from every field -- the field let go, the Viewer; a read-only field clicked takes nothing (the control); another tool armed lets the field go. **Plant** (built and run alone, then reverted): the page never declares *Forms -- Fill* -- red, 2 assertions.

**A-38 · Every *Forms — Fill* chord** — **Steps** `rawpage_ui_tests "[9-A-38]"`, offscreen, layout driven (convention 12). **Expect** `Tab`, `Shift+Tab`, `Space`, `↑`/`↓`, `Enter`, `Ctrl+Enter`, `Esc`, `F2`, `Ctrl+Alt+G`, `Ctrl+Shift+K` each do §8's command. **If it fails** S2.
**Result (T6, 2026-12-29, `x64-release`):** ✅ four cases (`tst_formoverlay "[9-A-38]"`, `rawpage_ui_tests`, offscreen, layout driven, each key sent as the binder meets it: `ShortcutOverride`, then the press): `Enter` commits ONE command and keeps the field; `Esc` after typing puts back the committed text, and `Esc` with nothing typed lets the field go; one `Ctrl+Z` undoes the value; `Tab` commits and moves on, `Shift+Tab` back (A-39's walk below); `Space` toggles a check box (and a click presses it), while in a text field it is a space -- the control; `F2` begins editing (nothing selected, the caret at the end); `Ctrl+Enter` breaks a line in a multiline field and `Enter` commits it; `↓` moves a list's current row and `Space` chooses it; a combo box's choice commits its EXPORT value; `Ctrl+Alt+G` toggles highlighting from the page (the Viewer row, Q7 (a)) and from a field (the Fill row); `Ctrl+Shift+K` shows the field's `/TU` (its name when it has none). **D9-39's fallback**: with a field focused a Viewer chord (`Ctrl+=`) still acts -- *Forms -- Fill* resolves through the Viewer (`core/cmd/KeyContext.h`; `tst_keybindings "[9-A-38]"` asserts the chain and that the Fill table's own rows win). **Deviation:** `Space` on a push button is T9's (its actions). **Plant** (built and run alone, then reverted): the editor keeps `Enter` instead of declining it in the handshake -- red, 10 assertions in 2 of the 4 cases.

**A-39 · Tab order** — **Expect** `fields-200.pdf` and the four `taborder-*` files visited in their labelled order; read-only and hidden skipped; onto the next page with `forms/tabAcrossPages`, wrapping at the end; off, stopping at the page's last. **If it fails** S2.
**Result (T6, 2026-12-29, `x64-release`):** ✅ (`tests/render/tst_formtaborder.cpp`, the shipped backend over the corpus, three cases, 502 assertions): each of the four `taborder-*` files (`/Tabs /R`, `/C`, `/S`, none) visited in its LABELLED order on every page -- forward, backward, onto the next page and round with `forms/tabAcrossPages`, and stopping at the page's last without it; the label's skipped fields (read-only, hidden) never a stop; `fields-200.pdf`'s order derived from its widgets' own rectangles and flags, with **the control** that on every one of its ten pages the `/Annots` order differs from the expected one, so a walk that ignored `/Tabs` could not pass. Through the overlay (`tst_formoverlay`'s Tab case): seven `Tab`s from `name` -- *notes, secret, agree, country, colours, rich, address.city* -- the read-only field skipped, onto page 2 and round to page 1's first; `Shift+Tab` back; the key off, `Tab` stays on the page's last. **Deviation:** a signature field is no tab stop until Stage 11 signs. **Plant** (built and run alone, then reverted): `/Tabs` ignored, `/Annots` order always -- red, 24 assertions in 2 of the 3 cases.

**A-40 · The editor sits on its widget** — **Expect** At 50, 100, 233 and 400 % and each page rotation and `/MK /R`, the editor's rectangle is the widget's on screen within 1 device pixel. **If it fails** S2.
**Result (T6, 2026-12-29, `x64-release`):** ✅ (`tst_formoverlay "[9-A-40]"`, `rawpage_ui_tests`, offscreen, layout driven): at 50, 100, 233 and 400 % in each of the view's four rotations, sixteen placements, the editor's left, top and width each within 1 device pixel of the widget's rectangle on screen (the editor's geometry is the widget's rounded, never truncated -- the first run read 1.4 px wide at 233 % from `toAlignedRect`, fixed before it was recorded). **Deviations:** (a) a line editor is never SHORTER than a line of its text -- at 50 % a field's own height is smaller than a legible line, so the editor is at least the widget's height and grows downward; (b) under a page `/Rotate` or a widget's `/MK /R`, the editor covers the widget's bounding rectangle with its text upright -- what is typed is the same value, and the appearance built at commit is drawn as the field turns.

**A-41 · Display settings** — **Expect** Highlight, required colour, focus rectangle and tooltip each follow their key, **in both themes** (convention 20). **If it fails** S3.
**Result (T6, 2026-12-29, `x64-release`):** ✅ (`tst_formoverlay "[9-A-41]"`, `rawpage_ui_tests`, offscreen, layout driven): highlighting on, eight widgets tinted (every one page 1 shows but the hidden) and the one required field bordered; off, none; `forms/highlightColour` and `forms/requiredFieldColour` the overlay's at once, and a value that is no colour keeps the default; the focus rectangle drawn and, its key off, not; a hover over `name` shows its `/TU` and the key off says the overlay shows none. **Both themes** (convention 20): the highlight is multiplied onto the PAGE, so a pixel inside a tinted field is the same in the light and the dark theme -- **the control**: highlighting off, that pixel differs.

**A-42 · The message bar** — **Expect** Shown on a form, not on a document without fields; *Highlight Fields* toggles; the read-only reason (A-12) and a blocked script (A-50) say theirs. **If it fails** S3.
**Result (T6, 2026-12-29, `x64-release`):** ✅ (`tst_formoverlay "[9-A-42]"`): a fillable form opens with the message bar (`Kind::HasForm`) saying so, its key resolved, and its *Highlight Fields* button turns `forms/highlightFields` off; with `forms/showFormBar` off the next form opens with no bar; **the control** -- a document without fields, no bar and nothing fillable. **The read-only reason** (A-12): Stage 9's A-12 case (`tst_documentchrome`) was amended, since a fillable form now shows the bar too -- the case asserts the bar WITHOUT the refusal text there, rather than no bar. **The blocked-script half** is T7's (A-50: there is no script host yet). **Read at T7 (2026-12-30):** A-50 -- a
blocked call on its own bar (`Kind::ScriptBlocked`, beside the form's), naming the document, the field, the trigger and
the member.

**A-43 · Auto-complete** — **Expect** Off by default and nothing recorded; on, committed text values suggested by prefix, never a password's or a file-select's; at most 500; *Clear* empties it. **If it fails** S2 (S1 if a password is recorded).
**Result (T6, 2026-12-29, `x64-release`):** ✅ the rule (`tests/unit/tst_formentry.cpp`, three cases) and the overlay (`tst_formoverlay "[9-A-43]"`): OFF by default and a commit records nothing; on, a committed text value is recorded, newest first and once, and offered by prefix with case ignored -- and the next text field's editor carries it in its completer; never a password's, a file select's or a combo box's; at most 500 (600 recorded keep the newest 500, and one recorded again moves to the front, counted once); the list survives the INI round trip through our own codecs; Preferences' *Forms* page *Clear* empties it and is then disabled. **Plant** (built and run alone, then reverted): a password recorded -- red, 6 assertions (S1 by the case's rule, caught).

**A-44 · No flash of the old value** (D9-8) — **Steps** the reload delayed by a test hook; the overlay's frames sampled. **Expect** From the commit to the new revision's tile, every frame shows the committed value. **Plant**: the overlay drops it at commit → red. **If it fails** S2.
**Result (T6, 2026-12-29, `x64-release`):** ✅ (`tst_formoverlay "[9-A-44]"`, the fixture's tiles held back until it pumps them -- the reload delayed): **the control first**, the page showing its revision and nothing waiting; *Lin* typed and committed with `Tab` -- five frames while the page's tiles are of the old revision, each draws the committed value over the widget; the new revision's tiles arrive and the overlay draws nothing more; an UNDO is a change too, drawn (empty) until its tiles arrive. What a frame shows is read from what the overlay drew (`lastDrawn`), the page asked through `TilePresenter::pageShows`. **Plant** (built and run alone, then reverted): the overlay drops the value at commit -- red, 6 assertions.

**A-45 · The Fields pane** — **Expect** `Ctrl+Shift+I` shows it; its tree equals the model; activating a row focuses the field and brings its page into view. **If it fails** S3.
**Result (T6, 2026-12-29, `x64-release`):** ✅ (`tst_formoverlay "[9-A-45]"`): `Ctrl+Shift+I` shows the *Fields* pane; its rows are the model's fields, `address.city` as `city` under `address`; activating `city` gives it the keyboard on page 2, the current page; a field focused on the page becomes the pane's current row; **the control** -- a read-only row activated focuses nothing and the status bar says why (`forms.status.notFillable`). The pane's chosen row is a wash, never the style's bar (convention 27). Stage 4's pane cases count eight panes now (`tst_panes`).

**A-46 · Headless** (flow K) — **Expect** A `SetFieldValuesCommand` built and run with no widget, its result equal to the overlay's. **If it fails** S2.
**Result (T6, 2026-12-29, `x64-release`):** ✅ the rule (`tst_formentry`: `typedValue`, `toggledValue` and `chosenValue` -- a combo's shown text to its export value, a box on and off, a radio button kept on under `NoToggleToOff`, a list's choices once each in option order) and the product (`tst_formoverlay "[9-A-46]"`): *Netherlands* chosen in the overlay and committed, undone, then the same value BUILT with no widget (`typedValue` and a `SetFieldValuesCommand`, as a batch would) -- the field equal to the overlay's in every member.

### 5.7 The script host (T7) — plan Q1 ✅

**A-47 · §3.3's table** — **Steps** `rawpage_tests "[9-A-47]"`. **Expect** Every row green — rows 1 … 17 fixed above, and T7's rows each citing Adobe's reference. **If it fails** S2.
**Result (T7, 2026-12-30, `x64-release`):** ✅ sixteen cases (`rawpage_tests "[9-A-47]"`): rows 1 … 17 natively (`tst_acroform`, twelve cases, with the other negative styles, a currency before the number, and the helpers a script calls -- `AFMakeNumber`, `AFExtractNums`, `AFMergeChange`, `AFParseDateEx`) and the same 22 calls through the host; rows 18 … 21 from `labels/forms-scripts-hostile.json`, each of the ten blocked with the member named, stopped with its budget named (the loop inside 200 + 100 ms), or reported, the process alive; fields read and written through the host (`getField`, `value`, `valueAsString`, `defaultValue`, the items of a choice, `isBoxChecked`, a field the form lacks `null`), and `event`, `app`, `util`, `color` and `console` (*util.printf*, *printd*, *printx* and *scand* against the reference's own examples; *color.convert*'s `["CMYK", 0, 1, 1, 0]`). **One defect fixed in T7's own code, by its own case:** `AFDate_FormatEx` on a value that is not a date left the value; AForm clears it. **Row 8 amended** (§3.3). **Row 20 amended with I-03**: `allocate` is held inside the event's bound (≤ 300 ms) and the heap inside its limit, by whichever budget comes first -- the plant of I-03's fix read it at 502 ms.
**Amended with I-10 (2026-12-31, `x64-release`):** `%x` past `long long`'s range is defined -- the whole part modulo 2^64, a negative one in two's complement, an infinity as `%d` writes it -- and asserted (`tst_acroform`: -1, ±1e19, 2^64, 3.99…e35, ±Infinity); the old cast planted back, red on the three new assertions.

**A-48 · Simplified field notation** — **Expect** Precedence and parentheses; dotted names; a name the form lacks reported. **If it fails** S2.
**Result (T7, 2026-12-30, `x64-release`):** ✅ three cases: §3.3 row 14; precedence and parentheses (`a + b * 2` 8, `(a + b) * 2` 10, left to right, division, unary minus), a name the form lacks read as nothing and said once, dotted and escaped names (`order.qty * unit\ price` 10), and what does not parse refused with its reason, never a partial answer (an open parenthesis, a trailing operator, nesting past 64); and a Calculate whose script carries `BVCALC … EVCALC` answered natively whatever the JavaScript after it says (`answer.native`), a missing name said.

**A-49 · Nothing outside the table** — **Steps** every member of `HostSurface.def` exercised; then a list of fifty common Acrobat members NOT in it. **Expect** The first all behave; **every one of the fifty blocked and reported by name**. **Plant**: a member added to a host object and not the table → the case red. **If it fails** S1.
**Result (T7, 2026-12-30, `x64-release`):** ✅ four cases: **every one of the 111 rows answers** -- read from `HostSurface.def` itself, the census asserted: a read row reads, a write row writes and reads back, a method runs -- **and fifty common Acrobat members outside it** (`app.launchURL`, `app.execMenuItem`, `this.submitForm`, `this.mailDoc`, `this.saveAs`, `util.readFileIntoStream`, `Net.HTTP`, `SOAP.request`, `ADBC.getDataSourceList`, a field's `setAction` and forty more) **each a TypeError and one `BlockedCall` naming it, its field and its trigger**; a member added, deleted, defined or a read-only one written -- each blocked and named, while what JavaScript asks of any object (`in`, a symbol, enumeration) answers without a report; the global object holds the table's names and the language's and nothing else. **Plants** (each alone, built and run, then reverted): a global defined outside the table -- red (the global census, 1 assertion); `app.launchURL` answered rather than blocked -- red (2 assertions).
**Amended with I-09 (2026-12-31, `x64-release`):** a refusal now says HOW the member was reached -- `BlockedCall::access`, a read, a write, a delete or a define (`core/forms/FieldScript.h`) -- since a member the table names IS refused, by a change: the case's seven attempts each assert their member AND their access, two added (`app.launchURL(...)`, a read; the input that found I-09, `this.getField = display.hidden`, a write of `Doc.getField`), and exactly one refusal each. **Plant** (the host's write refusal reported as a read, alone, built and run, then restored): this case red on its four write rows, *"CHECK( a.blocked.front().access == access )"*, and A-54's replay red on `hostile-assign-method.js`, *"a member the table names was refused a read: Doc.getField"*. Restored: `[fieldscript]` 27 cases, 1553 assertions.

**A-50 · Hostile scripts as a person meets them** — **Steps** `scripts-hostile.pdf` in the product. **Expect** Each blocked or stopped, the message bar and the log naming the document, field, trigger and member; RawPage responsive throughout. **If it fails** S1.
**Result (T7, 2026-12-30, `x64-release`):** ✅ `tests/composition/tst_formscriptsproduct` (148 assertions): `scripts-hostile.pdf` opened through the composition root and the engine, its document-level script run at open; **each of the ten buttons CLICKED on the page** -- the five blocked calls each on the bar (`Kind::ScriptBlocked`) and in the log by document, field, trigger and member; the loop, the allocation and the recursion each stopped, its budget named, a later press running nothing, and the bar's *Run Scripts Again* pressed each time (a fresh runtime, the bar cleared, the document-level script run again); the throw logged and stopping nothing; the escape's value (`undefined,undefined`) ONE command. **The window's event loop: its longest pause 12 ms** across all of it, graded against 250 ms. `tests/ui/tst_formscripts`: the bar's own setting, `javascript/warnBlockedScript` off -- the report kept, the bar silent. **Plant** (built and run alone, then reverted): the window drops what was blocked -- red. **Found by this case and fixed before it landed:** `core/settings/SettingsSchema.h`'s `kLogSubsystemCount` stayed 7 when `script` was added, so `logging/subsystems`' default left the new subsystem OUT of the product's log, its pane and Preferences -- now 8, `script` named in `logSubsystemFromName`, and a `static_assert` ties the count to the enum's last value. **Not covered** (said at the case): a click runs the button's scripts at the PRESS, not at the release Acrobat's *Mouse Up* names.

**A-51 · Document-level scripts** — **Expect** Run at open, before any field event; a field script calls their functions. **If it fails** S2.
**Result (T7, 2026-12-30, `x64-release`):** ✅ the reader (`tst_formmodel`): `/Names /JavaScript` taken in name order (`alpha`, `zeta`), a URI action in it not taken and a name tree looping back to itself walked once, then a JavaScript `/OpenAction` named `OpenAction` -- read with no `/AcroForm` at all; **control**: a destination `/OpenAction` and no `/Names`, none; the runtime (`tst_fieldscript`): `invoice.pdf`'s document script sets `taxRate`, a field's script reads it (6.5), and its total is 71.5 natively; the product (`tst_formscripts`, `tst_formscriptsproduct`): run at open before any press, and a button calling a document-level function, by a click and by `Space`, its value one command. **Not covered:** an ENCRYPTED document's form is read from the engine (`FormModel::fromEngine`), which has no document-level scripts -- none run for it.

**A-52 · Scripts off** — **Steps** `javascript/enableFormScripts` off. **Expect** An action that is exactly one AF call with literal arguments still honoured; every other script not run, and reported. **If it fails** S2.
**Result (T7, 2026-12-30, `x64-release`):** ✅ the runtime: with scripts off a script that is exactly one AF call with literal arguments is a declaration and honoured (`af::singleCall`: `AFNumber_Format(2, 0, 0, 0, "$", true);` gives `$1,234.50`, `AFSimple_Calculate("SUM", new Array ("a", "b"));` 5, and simplified notation 6), anything else -- an assignment, the same call followed by `app.alert` -- not run, reported and the value untouched, **no engine run at all** (`FieldScript::runsStarted` unmoved); a call with a variable argument, two statements or an `eval` is not a declaration (`tst_acroform`); the product: off, the document-level script at open and a button's script each not run and said, the value untouched; turned on in Preferences, the NEXT press runs (the setting read at each dispatch) -- **control**: on, the same press sets the value. **Plant** (built and run alone, then reverted): the setting not read -- red (6 assertions).

**A-53 · `app.alert`** — **Expect** A dialog in the window; the budget paused while it is open (a 2 s wait aborts nothing); headless, logged and answered *OK*. **If it fails** S3.
**Result (T7, 2026-12-30, `x64-release`):** ✅ the runtime: an alert answered after 2 s -- four times the event's budget of 200 ms -- stops nothing, the deadline extended by the wait; headless, logged and answered *OK* (1); a handle destroyed with an alert open frees the script thread. The product (`tst_formscripts`): a dialog in the window (`QMessageBox`, window-modal, its icon and buttons from `nIcon`/`nType`), the loop turning for 2 s while it is open, *Yes* giving 4 to the script; a window closed with it open leaves nothing waiting on the script thread.

**A-54 · `fuzz_field_script`** — **Expect** Builds; its body replayed by `tst_fieldscript` over seeds and 400 random inputs, under the budgets; in both workflows; **eleven** targets. **If it fails** S2.
**Result (T7, 2026-12-30, `x64-release`):** ✅ `tests/fuzz/fuzz_field_script.cpp` built on Linux only (portable-fuzz, CI) over `tests/fuzz/FieldScriptFuzzBody.h`: byte 0 chooses the event (Keystroke, Format, Validate, Calculate), scripts off and `willCommit`; the rest is the script, at most 4096 bytes, over a fixed five-field form with a 50 ms event budget; four invariants (the budget held, nothing outside the table reached, every change a field of the form, nothing run with scripts off but a declaration). **74 seeds** (`tests/fuzz/seeds/field-script/`, from the labels). Replayed by `tst_fieldscript` over the seeds, 200 random byte strings and 200 strings of script tokens -- 474 inputs. **In `x64-debug` it found I-03** (§8): `hostile-allocate.js` outlived its 50 ms budget by more than a second; fixed, and the case now says WHICH invariant failed in its own message (an `UNSCOPED_INFO` after the `CHECK` had attached to nothing). **Eleven targets**, in both workflows (`ci.yml`'s step *S9 A-54 -- fuzz_field_script*, `fuzz-soak.yml`'s matrix); `gates.fuzz_workflows.repository` reads *"11 target(s)"*. The Linux run is CI's, not read yet.
**CI run 52880938685 (`545823a`, read 2026-12-31), the first Linux run of the target:** ❌ *"a run outlived its budget by a second"* -- **I-08** (§8), fixed the same day; **77 seeds** since (the crashing input, `hostile-walk-join.js`, `hostile-walk-reverse.js`), the replay green over them in `x64-release` and red over them with the engine patch planted out. **CI run 52908482558 (`43b3a9d`, I-08's push, read 2026-12-31):** ❌ *"field script invariant violated: a member the table names was refused: Doc.getField"* at 12,391 runs, on `0var f = this.getField = display.hidden; this.getField('box').checkThisBox(0, true); …` (`crash-fd3a1a62e8c88755ab79e76f5d8f229cbafb11cd`) -- **I-09** (§8): no join or walk outlived its budget before it, and none had the minute to. **78 seeds** since (the crashing input as `hostile-assign-method.js`); the TABLE invariant now reads the refusal's access -- a named member is never refused a READ, a `Write` row never a WRITE -- and **the plant**, the old invariant restored in the body alone, red on that seed in `x64-release`, *"hostile-assign-method.js"* at `tst_fieldscript.cpp:1050`. **CI run 52938953656 (`909f63a`, I-09's push, read 2026-12-31):** ✅ *"Done 208807 runs in 61 second(s)"*, no invariant and no sanitizer report. **The scheduled soak 52950229592 on the same commit (600 s requested, read 2026-12-31):** ❌ at 265,861 runs, *"AcroForm.cpp:530:91: runtime error: 4e+35 is outside the range of representable values of type 'long long'"* (`crash-27f538a3aaa3429f2f5a0b0d5cb855c4dc27b184`, `util.printf("…%x…", 3.99…e35)`) -- **I-10** (§8); the other ten soak targets clean. **80 seeds** since (`hostile-printf-hex.js`, `hostile-choice-index.js`: the crash minimized to text, the raw input holding bytes `gates.text_bytes` refuses, and the sibling cast the fuzzer had not yet reached). The Linux run over I-10's fix is the next push's and the next soak's.

**A-55 · No script on the UI thread** — **Expect** `FieldScript` asserts its thread on every call; **Plant**: a call from the UI thread → red. **If it fails** S2.
**Result (T7, 2026-12-30, `x64-release`):** ✅ a `FieldScript` bound to the script thread refuses a call from any other -- `NotRun`, *"wrong thread"*, logged and counted (`wrongThreadCalls()`); a document's events run on the one script thread, in the order posted, and the UI thread never runs one. **Plant** (built and run alone, then reverted): the check removed -- red (3 assertions).

### 5.8 Format, validate, calculate (T8) — plan Q8 ✅

**A-56 · The invoice computes** — **Expect** For each of the label's ten input sets, every calculated field's value and display text equal the label. **If it fails** S1.
**Result (T8, 2026-12-30, `x64-release`):** ✅ the core (`tests/unit/tst_calc`, `core/forms/Calculation`): **every one of `invoice.pdf`'s ten input sets** applied to the file's saved values and `price3` committed through `runCommit` with the shipped host -- every calculated field's value AND its formatted display equal to the label, each field of `/CO` calculated once and in `/CO` order, every step completed and none blocked, the committed field first in the answer and formatted by its own script (`$1.10`); what a calculation reads, read from its script (`AFSimple_Calculate`'s list, simplified field notation's names, a literal `getField("…")`) and equal to the label's `reads`, and `/CO` and the dependency order equal to the label's; `calc-200.pdf`'s seed at 3 gives `c200` 600 in one cascade of 200, 201 values. **The product** (`tests/composition/tst_formcalcproduct`, the engine's document through the composition root): `invoice.pdf` opened, its document-level `taxRate` run at open, `1250` TYPED into `qty1` on the page and committed with `Tab` -- drawn as typed while the script thread answers -- then `line1` `$15,625.00`, `subtotal` `$15,665.00`, the script's `tax` `$1,566.50` and the notation's `total` `$17,231.50`, **ONE command**; one undo puts all five back as the file held them, values and display text, and a redo brings them again; the window's loop never paused 250 ms. The window over the fake backend (`tests/ui/tst_formcalc`): the same over a form written in the case, and **two commits typed faster than the script thread answers each calculate from the one before** (3 × 7, never 2 × 7: commits are queued, each snapshot taken after the one before is applied); **a field with no script of its own** whose value a calculation reads still runs the cascade. **Plants** (each built and run alone, then reverted): the cascade run in reverse `/CO` order -- red (`[calc]` 9 cases, `[formcalc]` 3); each field calculated twice -- red (`[calc]` 4 cases); the commit and its cascade split into two commands -- red (`[formcalc]` 2 cases, `[formcalcproduct]` both); **the window taking no commit for a field with no script of its own -- GREEN at first** (every field the cases committed carried a script), **red once the case above was added** (`[formcalc]` 1 case; `[formcalcproduct]` stays green -- the invoice's quantities have scripts of their own, said here). **Found by this case: I-04** (§8), the label of input set 2 of `invoice-cycle.pdf` wrong in the generator.

**A-57 · `/CO` is honoured, and its disagreement warned** — **Steps** `invoice-badorder.pdf`. **Expect** The values `/CO`'s order gives (the label's, computed by the generator by that rule); with `forms/warnCalcOrder`, a warning naming the field run too early and the one it reads. **If it fails** S2.
**Result (T8, 2026-12-30, `x64-release`):** ✅ `invoice-badorder.pdf`'s ten input sets computed as `/CO` runs them -- the label's values, which are NOT the ones the dependency order would give -- and the graph's early pairs (the field run too early, the field it reads) equal to the label's, field by field. In the window: a form run in an order that disagrees is said on the message bar (`Kind::FormCalculation`) naming both fields while `forms/warnCalcOrder` is on, and the order's line is gone when it is off while the cycle, the missing name and the unlisted field are still said; **control**: a form with nothing wrong shows no bar. `forms/warnCalcOrder` declared in `core/settings/SettingsKeys.def` (Forms page, default on).

**A-58 · A cycle** — **Expect** `invoice-cycle.pdf`: reported with every field of the cycle by name; each calculated once; no hang. **If it fails** S2.
**Result (T8, 2026-12-30, `x64-release`):** ✅ the graph names the cycle by its fields -- the label's `subtotal`, `total`, `tax` -- and the dependency order equals the label's; each of the ten input sets computes the label's values with every member of the cycle calculated ONCE, never iterated, ten commits in well under 2 s; a cascade given 300 ms whose scripts take 120 ms each is CUT at its budget, the values computed before it kept, the document's scripts stopped. The product: `invoice-cycle.pdf` opened -- the bar names the document and the three fields, no catalog key shows -- and a commit through it is one command, `subtotal` reading the total the file held, once; the loop never paused 250 ms. **Plant** (built and run alone, then reverted): the cycle not recorded -- red in all three suites (`[calc]`, `[formcalc]`, `[formcalcproduct]`, 1 case each).

**A-59 · A missing field** — **Expect** Reported by name; the rest calculated. **If it fails** S2.
**Result (T8, 2026-12-30, `x64-release`):** ✅ `invoice-missing.pdf`: `subtotal` reads `line4`, which the form lacks -- named, with the field that reads it, equal to the label -- and every input set's other values computed as labelled. A calculated field `/CO` does not list (`invoice-unlisted.pdf`'s `total`) is named and **never run**, as Acrobat leaves it. Both on the bar in the window (`forms.calc.missing`, `forms.calc.unlisted`).

**A-60 · A refused value** — **Expect** No command; the previous value kept; the message shown. **If it fails** S2.
**Result (T8, 2026-12-30, `x64-release`):** ✅ the core: `20000` into a quantity with `AFRange_Validate(true, 0, true, 10000)` refused BY THE VALIDATE step, `forms.script.rangeBetween` with `0` and `10000`, and no value in the answer; `abc` refused by the keystroke with `willCommit` (`forms.script.notNumber`), one step only, nothing validated after it; **control**: `3` accepted. The window: no command, the field and its calculation unchanged, the message in a window-modal box (`scriptRefusal`) with the range in it and no catalog key; the field given the keyboard again opens on the value kept; **control**: `9999` committed. **Plant** (built and run alone, then reverted): a validation refusal ignored -- red (`[calc]` 1 case, `[formcalc]` 1).

**A-61 · Keystrokes filtered live** — **Expect** §3.3 rows 16 and 17 through the overlay. **If it fails** S2.
**Result (T8, 2026-12-30, `x64-release`):** ✅ typed key by key into the field's editor on the page: row 16, `AFNumber_Keystroke(2, …)` -- `a` after `12` refused, `.3` after it taken (`12.3`); row 17, `AFSpecial_KeystrokeEx("999-AAA")` -- `123-abc` taken whole, `12a-abc` stopped at its `a` (`12`). A declaration like these is answered natively on the UI thread, as the key is pressed; a keystroke script that is a PROGRAM is posted to the script thread, the character taken meanwhile and **taken back when the script refuses it** (`event.rc = event.change != "x"`: `a` kept, `x` taken back, `b` kept). **Plant** (built and run alone, then reverted): the filter's refusal returned as acceptance -- red (`[formcalc]` 1 case). **Found by this case and fixed before it landed:** a `QValidator` is asked with the edit ALREADY in the line, so the editor read the text before from the line and saw no change in any keystroke; it keeps the text before itself now.

**A-62 · The order of events** — **Steps** an instrumented form logs each event. **Expect** Keystroke (`willCommit`), validate, calculate in `/CO` order, format — Acrobat's order. **If it fails** S2.
**Result (T8, 2026-12-30, `x64-release`):** ✅ an instrumented form whose every script appends its event to a log field: one commit of `a` logs `Keystroke a commit|Validate a|Calculate c2|Calculate c1|Format a|Format c2|Format c1` -- the keystroke with `willCommit`, the validation, the cascade in `/CO`'s order (`c2` before `c1`, as `/CO` lists them), then the format of every changed field, the committed one first -- and the values the cascade gives (`10`, `11`). In the window the commit's answer is one `SetFieldValuesCommand` carrying each field's formatted text (D9-4's `display`). **With scripts off** (`[9-A-52]`) a commit still calculates and formats its declarations (`AFSimple_Calculate`, `AFNumber_Format`), and a calculation that is a program is not run and said. **Plant**: the cascade reversed (A-56's) -- red here too.

### 5.9 Actions (T9) — plan Q3 ✅

**A-63 · Each action does what D9-20 says** — **Steps** `actions.pdf`. **Expect** GoTo navigates; URI by D7-35(h) (`https` followed, `file:` refused); JavaScript runs; ResetForm all and named; Hide toggles; **SubmitForm validates, offers *Export Data…*, sends nothing**; Named mapped and unmapped; ImportData, Launch, Sound, Movie, Rendition reported. **And** `objdump -p rawpage.exe` imports no `Qt6Network.dll`. **If it fails** S1 for anything sent or launched, else S2.
**Result (T9, 2026-12-31, `x64-release`):** ✅ **The reader** (`tests/unit/tst_formactions`): each of `actions.pdf`'s twenty buttons reads as its label's `action`; `goto` a GoTo to page 2 (index 1), the two URIs their addresses, `reset-named` `name` and `email` with `/Flags` 0, `hide` `email` hidden, each submit its URL and its flags (0, 32, 4, 256), the Named actions their names; `triggers` carries the six triggers. **The planner** (`core/forms/FormActions`): every kind decided as D9-20 says; the Named table (`NamedActions.def`) maps `NextPage`, `PrevPage`, `FirstPage`, `LastPage`, `Print` and `Find` and matches exactly (`nextpage` and `Quit` unmapped); a submit's format from its flags, its data the fields that hold something (no push button), `IncludeNoValueFields` adding the empty ones, and a required empty field stopping it. **The writers** (D9-21): a submit's data as FDF `/Fields` -- nested by name part, `/V` a name for a check box, an array for a list, none for no value -- and XFDF `<fields>`, escaped, `<annots>` and `/Annots` left out when there are no comments. **The product** (`tests/composition/tst_formactionsproduct`, `actions.pdf` opened through the composition root, each button pressed and released on the page): `goto` goes to page 2 (`follow:navigate`); `uri-https` asked about (`follow:openUri`) -- offscreen nobody answers and nothing opens; `uri-file` refused (`follow:refused`); `reset-named` empties `name` and `email` and leaves the rest, ONE command, undone; `javascript` runs; `reset-all` empties every field, the log too, ONE command, undone; `hide` sets `email`'s Hidden flag, one command; `submit-fdf` saves `.fdf` -- `%FDF-`, `/Fields`, `/T (email)`, its value, no `/Annots` -- `submit-xfdf` and `submit-html` `.xfdf` (`<field name="name">`, `<value>Ada</value>`, no `<annots>`), `submit-pdf` offers *Save a Copy*, **each through `MainWindow::setSubmitAnswerForTesting`, which stands for the person (convention 19)**; `named-next` runs `nav.nextPage`, `named-print` is refused (offscreen `file.print` is disabled, convention 16), `named-unmapped` is said, naming `AcroSendMail:SendMail`; `import`, `launch`, `sound`, `movie` and `rendition` each said by type, none run. **`objdump -p rawpage.exe`**: 29 imports, `Qt6Network.dll` not among them -- nothing in the product can send. **Plants**: thirteen, each applied alone to the source, built, its cases run, then reverted (by a runner script kept outside the repository; no plant left, read with `git diff` after) -- **all thirteen RED on their own assertions**: P1 the chain run over one snapshot (A-64); P2 Mouse Exit never emitted (A-65); P3 a `/Next` chain not read (the reader and A-64); P4 the open action never composed (A-67, unit and product); P5 the open action's old action dropped (A-67's kept case); P6 a property's `/F` not written (the properties case); P7 a submit's XFDF flag ignored (the planner and the product); P8 a reset's exclude flag ignored (the planner); P9 Hide not taken (the product); P10 FDF `/Fields` not written (the writer and the product); P11 the open action not run at open (A-67's product case); P12 a script's properties dropped (`tst_formscripts`); P13 a Named action matched without case (the planner). No plant was green.

**A-64 · Several actions on a trigger** — **Expect** Run in their order. **If it fails** S2.
**Result (T9, 2026-12-31, `x64-release`):** ✅ `chain`'s action and the two of its `/Next`, read in that order (`chained` 2, three steps), run ONE AFTER ANOTHER on the page -- each script dispatched when the one before has been answered and applied -- so `log` holds `first`, `second`, `third` (over one snapshot it would hold `third` alone); the window records `A:JavaScript` three times. **Plants**: the three run over one snapshot, and the chain not read -- each red (above).

**A-65 · The six triggers** — **Expect** Enter and exit on hover, down and up on the press, focus and blur on the focus, each once. **If it fails** S2.
**Result (T9, 2026-12-31, `x64-release`):** ✅ `triggers` in the product: the pointer moved onto it and off it, a click on it, a click off it -- `log` holds each of `E`, `X`, `D`, `U`, `Fo` and `Bl` exactly once, `E` before `X`, `D` before `U`, `Fo` before `Bl`. A push button's actions now run at the RELEASE over it (`U`, then `A`), not at the press T7 ran them at; a release elsewhere runs neither. **Plant**: Mouse Exit never emitted -- red.

**A-66 · Reset** — **Expect** All, or the chosen fields, as one command; undo restores. **If it fails** S2.
**Result (T9, 2026-12-31, `x64-release`):** ✅ `resetChanges` over `actions.pdf`: all -- `name` and `email`, each to its `/DV`; the one named; all but it; a field already at its default no change, a push button never. Run as ONE `SetFieldValuesCommand`, the journal one step further, undone to the model's hash as before; the product's two reset buttons the same (A-63). The Forms tab's *Data* group's **Reset** (`form.reset`) opens *Reset Form*, every field ticked (`showPlainRows`, convention 27), with a person, and resets all without one (convention 16). **Plant**: a reset's exclude flag ignored -- red.

**A-67 · Clear on open** — **Expect** `SetFormOpenActionCommand` writes a ResetForm open action (`pypdf`); opening runs it as an undoable command; serialize and revert. **If it fails** S2.
**Result (T9, 2026-12-31, `x64-release`):** ✅ `SetFormOpenActionCommand(true)` over `actions.pdf`: the model clears on open, asking again is refused (`error.form.openActionUnchanged`), an undo before a save leaves nothing to write; saved, the catalog's `/OpenAction` is `<< /Type /Action /S /ResetForm >>` with no `/Next` (the file opened with nothing) -- **pypdf 6.16.1 reads it so** (`RAWPAGE_FORM_WRITE_DUMP`, by hand: `/S /ResetForm`, `/Next` none, 24 fields); turned off and saved, no `/OpenAction`. Over `export/dead-weight.pdf`, the corpus's one form that opens with an action (JavaScript, indirect): on, its old action is the ResetForm's `/Next`, byte for byte, still read as a document script; off, the catalog's `/OpenAction` is the old one again, byte for byte. `clearingAction` and `withoutClearing` take a chain apart in the order it runs. **Opening runs it**: the product saves `actions.pdf` cleared on open, opens the saved bytes again, and finds `name` and `email` empty as ONE command at position 1 -- one undo gives `Ada` back. Serialize (`tst_command_serialize`, on and off) and revert over every editable corpus file with a form (`tst_reversibility`, `form.setOpenAction`). **Plants**: the open action never composed, its old action dropped, the open action not run at open -- each red.

**A-68 · Actions kept** — **Expect** After unrelated edits and a save, every action and script byte-identical to the fixture's (D9-3). **If it fails** S2.
**Result (T9, 2026-12-31, `x64-release`):** ✅ every field's and widget's `/A` and `/AA` of `actions.pdf` serialized before; then `triggers` filled (its dictionary rewritten -- the save writes it), `email` hidden and page 2 turned, and saved: every `/A` and `/AA` byte-identical, and the model reads every action back equal to the fixture's, field by field and widget by widget. **Its control is in the case**: the save is asserted to rewrite `triggers`' own dictionary, so the actions are kept through a write of the object that holds them, not merely left alone; a property's `/F` not written (plant P6) is red in the properties case and, rightly, not here.

### 5.10 Form data (T10)

**A-69 · Round trip, four formats** — **Expect** §3.5's round trip for FDF, XFDF, XML, CSV and TSV. **If it fails** S1.

**A-70 · Acrobat's shapes import** — **Expect** `exchange/forms-*` to the labels. **If it fails** S2.

**A-71 · Other parsers read ours** — **Expect** `xml.etree` and `csv` read our XFDF, XML, CSV and TSV to the labels; our FDF parses with the generator's reader. **If it fails** S2.

**A-72 · Malformed and hostile refused** — **Expect** Each malformed file refused by name, nothing changed; an XFDF or XML with a document type declaration refused, its external entity never read (a probe file's access time unchanged). **If it fails** S1 for an entity read, else S2.

**A-73 · Import's rules** (D9-22) — **Expect** Names the form lacks listed; a value a closed choice lacks refused by name; a read-only field set; one undo. **If it fails** S2.

**A-74 · Append** — **Expect** Rows appended under the same header; a different header refused by name. **If it fails** S2.

**A-75 · Merge** — **Expect** Three filled copies → one CSV, a row each, the file's name first; the `.xlsx` read by Python's `zipfile` and XML to the same cells. **If it fails** S2.

**A-76 · Cells a spreadsheet would run** — **Expect** Values starting `=`, `+`, `-`, `@` written by Stage 8 guide I-51's writer, defused. **If it fails** S1.

### 5.11 Flatten, print, inserted pages (T11)

**A-77 · A `/NeedAppearances` form flattens whole** — **Expect** `needappearances.pdf`: every field baked from RawPage's appearance, none left; the page's text includes each display text; a signature field kept; the report counts the scripts that left. **If it fails** S2.

**A-78 · Stage 8's flattening unchanged** — **Expect** Stage 8 guide A-40 … A-44 green by name; a field WITH its own appearance baked pixel-identically to before. **If it fails** S1.

**A-79 · Print: with, without, alone** — **Expect** The bands: *alone* — white outside the widgets' rectangles; *without* — no widget ink; *with* — as Stage 8; `forms/printFields` remembers. **If it fails** S2.

**A-80 · Inserted pages bring their fields** — plan Q6 ✅ — **Expect** Insert, replace, paste and a drag between windows: the payload's fields fill; a clashing name renamed by D7-16's rule; undo removes them from `/AcroForm`; recovery replays them; the *widget not copied* report gone. **If it fails** S2.

**A-81 · Serialize and revert with fields** — **Expect** `InsertPagesCommand` and `ReplacePagesCommand`'s cases extended with fields, green. **If it fails** S2.

**A-82 · Merge unchanged** — **Expect** Stage 7's merge cases green by name. **If it fails** S1.

**A-83 · A password prints as bullets** — **If it fails** S1.

### 5.12 The filling half, through the product (T12)

**A-84 · A2 through the shipped overlay** `[run-serial]` — **Expect** §3.1 read through the product. **If it fails** §3.1.

**A-85 · Both presets, every prior case by name** — **Steps** `x64-release` and `x64-debug` whole; every Catch2 name of `85f8015` present. **Expect** Green, six named skips; amended cases listed. **If it fails** S1.

**A-86 · The gates** — **Expect** `checks` clean; `mutation-lint` **47**; `gates` green. **If it fails** S2.

**A-87 · CI** — **Expect** Green on every job; ten fuzz targets in the libFuzzer job, then the soak. **If it fails** S2.

**A-88 · Corpus and goldens** — **Expect** `make-corpus.py --verify` byte-identical; every golden change with its `golden/UPDATES.md` row. **If it fails** S2.

### 5.13 Design mode and tools (T13) — plan Q7 ✅

**A-89 · `Ctrl+Alt+F`** — **Expect** From the Viewer enters Design mode; from *Forms — Design* leaves it; in Write mode still *Prevent Further Edits*; `Features.md` §8 re-parsed: **thirteen** Write-mode collisions. **If it fails** S2.

**A-90 · The fallback** — **Expect** In both forms contexts `Ctrl+=` zooms and `Page Down` pages; `H`, `V`, `Z`, `S` act in Design mode where no forms row takes them. **If it fails** S2.

**A-91 · The eight tools** — **Expect** Each makes its type by a drag and by a click; default names; a radio button placed on a group joins it. **If it fails** S2.

**A-92 · Create and delete** — **Expect** Serialize, revert and reversibility for `CreateFieldsCommand` and `DeleteFieldsCommand`. **If it fails** S2.

**A-93 · Geometry** — **Expect** Nudge 1 and 0.1 pt along the screen under each rotation; resize; align, distribute, match; each one command. **If it fails** S2.

**A-94 · Snap** — **Expect** To the grid with snapping on; to another field's edge within D4-6's threshold; not with it off. **If it fails** S3.

**A-95 · Copies** — **Expect** Copy and paste: a new field, the next free name; `Ctrl+D`: widgets of the SAME field on the chosen pages (`pypdf`: one field, N widgets, one value); a grid: `Name.0`, `Name.1` … under one parent, values independent. **If it fails** S2.

**A-96 · A form made from nothing reads everywhere** — **Expect** A page with one field of each type: `pypdf` and PDFium read every field; A-11's agreement holds; `qpdf` clean. **If it fails** S1.

### 5.14 Field properties (T14)

**A-97 · Every property round-trips** — **Expect** Each §6.3 property set through `EditFieldPropertiesCommand`, saved, read back by `pypdf` to the key and value Acrobat writes for it (a table). **If it fails** S2.

**A-98 · An edit keeps what it does not model** — **Expect** Unknown keys, actions and scripts byte-identical after another property's edit. **If it fails** S2.

**A-99 · Acrobat's own script strings** — **Expect** Format, Validate and Calculate tabs write exactly the strings `every-type.pdf`'s Acrobat-shaped fields carry. **If it fails** S2.

**A-100 · Several fields** — **Expect** Only common properties offered; one command. **If it fails** S3.

**A-101 · Locked** — **Expect** Every edit refused but *Locked* itself. **If it fails** S2.

### 5.15 Orders and the pane (T15)

**A-102 · Tab order, four ways** — **Expect** Row, column, structure, manual written as `/Tabs` (and `/Annots` order for manual), read by `pypdf`; *by structure* offered only where `TagTree` reaches. **If it fails** S2.

**A-103 · Dragging in the pane** — **Expect** Per page, one command, undone. **If it fails** S2.

**A-104 · *Order by dependencies*** — **Expect** The labelled topological `/CO`, stable. **If it fails** S2.

**A-105 · Badges** — **Expect** `Ctrl+Shift+T` numbers equal the tab order. **If it fails** S3.

### 5.16 Signature and barcode fields (T16) — plan Q5 ✅

**A-106 · zxing-cpp in `rawpage_ops` only** — **Expect** Builds (P-1), licence green, linked by `rawpage_ops` and nothing else (`objdump`). **If it fails** S2.

**A-107 · An empty signature field** — **Expect** `/FT /Sig`, no `/V`, `/Lock` with the keys Acrobat's fixture holds; `SignatureFields::count` 0. **If it fails** S2.

**A-108 · Every symbol decodes** — **Steps** PDF417, QR and Data Matrix at each error-correction level, PDFium's raster at 144 dpi, zxing-cpp's reader. **Expect** The decoded data equal the encoded. **Plant**: one module flipped → red. **If it fails** S1.

**A-109 · Data too large** — **Expect** Said; nothing drawn. **If it fails** S3.

**A-110 · The barcode's value** — **Expect** The calculate script Acrobat writes (tab-delimited fields) gives the value, through the sandbox. **If it fails** S2.

### 5.17 Recognition (T17)

**A-111 · The bars** — **Expect** §3.4, figures recorded per fixture and pooled. **If it fails** to the user (plan §12).

**A-112 · Reviewed before made** — **Expect** Accepted proposals only, retyped and renamed as reviewed, one `CreateFieldsCommand`. **If it fails** S2.

**A-113 · No form, no proposals** — **Expect** A text page and a picture page: none. **If it fails** S3.

### 5.18 XFA (T18)

**A-114 · Static or dynamic** — **Expect** `xfa-static` static; `xfa-dynamic` dynamic, each reason listed. **If it fails** S2.

**A-115 · Normalized** — **Expect** §3.7; serialize and revert. **If it fails** S2.

**A-116 · Dynamic reported, unchanged** — **Expect** §3.7: every part by path; the document's bytes equal. **If it fails** S2.

**A-117 · Hostile XFA** — **Expect** A document type declaration refused; nesting bounded; the fuzz branch clean. **If it fails** S1 for an entity read.

### 5.19 The whole stage (T19)

**A-118 · A2 again** `[run-serial]` — **Expect** §3.1 through the product with Design mode built. **If it fails** §3.1.

**A-119 · Both presets, every prior case by name** — as A-85, on T19's tree. **If it fails** S1.

**A-120 · The gates** — **Expect** `checks` clean; `mutation-lint` **54**; `i18n-lint` clean with the `forms.` and `fields.` families. **If it fails** S2.

**A-121 · CI and the soak** — **Expect** Every job green; **eleven** targets in the libFuzzer job and the soak. **If it fails** S2.

**A-122 · Lockstep** — **Expect** Plan §10's documents updated; `Features.md` §8 re-parsed to its stated counts. **If it fails** S3.

### 5.20 Issues found on the way

**A-123 · A form's conforming copy acts nowhere, gives each button its states and carries no XFA** (I-02) — **Steps** `rawpage_tests "[S9-I-02]"`; Stage 8 guide A-61's table walk and A-66's plants (`[A-61]`, `[A-66]`); veraPDF 1.30.4 over every claimed copy and every corpus file (`tests/gates/check-verapdf.py`, CI's A-63/A-65 step, here through a wrapper that hands it 25 files a call). **Expect** `forms/actions.pdf`, `scripts-hostile.pdf` and `xfa-dynamic.pdf` claimed at 1b, 2b and 3b, each copy's own file conforming; a widget's `/A` gone and a link's kept; a push button's one stream given as `/N << /Off … >>`, the same bytes, with `/AS /Off`; the three new rules each seen to fire alone on its `bad-<id>.pdf`, each with its control; actions as veraPDF's allowlist in every part; **veraPDF: 0 copies claim what they are not, and 0 corpus files we pass and it fails.** **If it fails** S1 (a false claim).
**Result (2026-12-28, I-02's fix):** ✅ `[S9-I-02],[A-66],[A-61],[conformance],[conformancecopy],[fullwriter]` -- *"All tests passed (138391 assertions in 58 test cases)"*; *"conformance copy a1b: 183 claimed, 54 not, 10 refused"*, a2b and a3b 198 claimed. **veraPDF 1.30.4 on this machine** (the CI step's script and arguments): *"6 of 6 controls rejected, 3 of 3 files compliant"*; *"agreement: 717 verdicts compared; veraPDF fails and ours passes: 0; ours fails and veraPDF passes: 1"* (`bad-jpx.pdf` at 1b, Stage 8 guide I-26's settled line); *"claims: 579 copies judged; 0 claim what they are not"* -- 183, 198 and 198. Before the fix, the same run here read *"570 copies judged; 8 claim what they are not"*, CI's eight exactly. Each new bad file judged alone: `bad-widgetAction.pdf` fails 6.6.1 at 1b (6.4.1 at 2b), `bad-buttonAppearance.pdf` 6.5.3 (6.3.3), `bad-xfa.pdf` 6.4.2 at 2b, and nothing else but the part-1 identification at 2b. **Five planted controls, each built and run alone, every one red on its own assertion:** Rendition admitted again (`tst_conformancecopy.cpp:1768`); `widgetAction` never reported (`:1739` and A-61's `tst_conformance.cpp:146`); a button's type not read up its `/Parent`s (`:1732`); `/NeedsRendering` not read (`:1748`); the button's state not chosen by `/AS` (`:1711`, `:1712`). A-66's three new seams are their own plants, green. `x64-release` 2822/2822 (709 s) and `x64-debug` 2822/2822 (1,153 s), the six named skips each, incremental builds with 0 warnings; `gates` 176/176; `checks` clean; `make-corpus.py --verify` *"431 files regenerate byte-identically"*, `--check-provenance` and `--check-faults` clean, `golden-update --check-manifest` *"239 corpus files, 177 with baselines and 62 excluded"*. **CI: green over CI run 52197079468 (`c8e5e6d`, read 2026-12-28)** -- the `portable-asan` job's veraPDF step *"verapdf check: 6 of 6 controls rejected, 3 of 3 files compliant"*, *"agreement: 717 verdicts compared; veraPDF fails and ours passes: 0; ours fails and veraPDF passes: 1"*, *"claims: 579 copies judged; 0 claim what they are not"*; Windows 2822/2822 (seven named skips), `Portable ASan + UBSan` 1562/1562 with no sanitizer line.

---

## 6. Manual verification — you run this

Thirteen cases, each on copies in `tests\manual\<case>\`, each a judgement no assertion makes. Walk each when its task
is done.

**M-01 · A real government form**
- **Goal** Whether RawPage fills a form nobody generated.
- **Pre** T12. P-3 in `tests\manual\M-01`.
- **Steps** Fill every field with made-up data, using only the keyboard where you can; note any message bar; save; reopen in RawPage, then in Acrobat and Firefox.
- **Expect** Every value as typed, formatted as the form intends, in all three; any blocked script named on the bar.
- **If it fails** Note the field and its type. A value lost is S1; a script the form needs blocked is S2 (plan §12).

**M-02 · An invoice with a deliberate cycle**
- **Goal** Whether the calculation reports read clearly to a person.
- **Pre** T8. Copies of `invoice.pdf` and `invoice-cycle.pdf`.
- **Steps** Fill the invoice; change a quantity; undo it. Open the cycle file; change a value.
- **Expect** Totals follow at once; one undo takes the whole change back; the cycle named by its fields, and nothing loops.
- **If it fails** S2; S3 for wording.

**M-03 · Tab through 200 fields**
- **Goal** Whether filling a long form feels right — focus, highlight, tooltips, speed.
- **Pre** T6. A copy of `fields-200.pdf`.
- **Steps** Tab through every field typing a value; `Shift+Tab` back ten; toggle highlighting; hover for tooltips; turn auto-complete on and fill five fields twice.
- **Expect** Focus always visible and on the next field in order, onto the next page; nothing reverts while the page catches up (D9-8); typing never lags.
- **If it fails** Note the field; S2, S3 for feel.

**M-04 · A filled form in other readers**
- **Goal** §3.2 (4), §3.6: what RawPage writes is what others show.
- **Pre** T12. P-2. A copy of `every-type.pdf` filled in RawPage, values including Arabic, Chinese and Thai.
- **Steps** Open in Acrobat and Firefox; compare each field; edit one text field in each and save; reopen in RawPage.
- **Expect** Each value drawn as in RawPage; after another reader's edit the value keeps its script.
- **If it fails** S1 for a value wrong; S2 for a script lost on another reader's redraw (plan §12).

**M-05 · Data with Acrobat**
- **Goal** Whether Acrobat and Excel take what RawPage exports, and RawPage what Acrobat exports.
- **Pre** T10. A copy of `invoice.pdf`.
- **Steps** Fill it in Acrobat; export FDF, XFDF and XML there; import each into a fresh copy in RawPage. Export all four from RawPage; import each into Acrobat. Merge three filled copies to CSV and open it in Excel.
- **Expect** Every value across, both ways; Excel's columns are the fields.
- **If it fails** S2.

**M-06 · Printing a form**
- **Goal** With, without and fields alone on paper (D9-24).
- **Pre** T11. Microsoft Print to PDF; **P-7 for the paper half**.
- **Steps** Print `every-type.pdf` filled, three times, one per choice; for *fields alone*, on paper over a printout of the empty form.
- **Expect** As chosen; on paper, values inside their boxes.
- **If it fails** S2.

**M-07 · A hostile form, as a person meets it**
- **Goal** Whether the blocked-script reports are clear and RawPage stays usable.
- **Pre** T7. A copy of `corpus\forms\scripts-hostile.pdf` in `tests\manual\M-07`; launched with `.\scripts\run.ps1`.
- **Steps** Click each of the ten buttons down the page's left (`launch-url` … `escape`); read each message on the bar
  above the page; after `loop`, `allocate` and `recurse`, press the bar's **Run Scripts Again**; `escape` writes into the
  `log` box -- `Ctrl+Z` takes it back. Then `Ctrl+K` (Preferences) → **JavaScript** → clear **Run the scripts in forms**,
  close the document and reopen it; press a button again.
- **Expect** Every message says what was blocked and where; the window never freezes past a moment.
- **If it fails** S1 for anything reaching outside, S3 for wording.

**M-08 · Make a form, fill it elsewhere** — the exit criterion
- **Goal** §3.6: a RawPage-authored form fills correctly in another reader.
- **Pre** T16. P-2. A blank page of `text-a4.pdf`.
- **Steps** Make one field of each type with Design mode, a calculated total and a number format; save; fill it in Acrobat and in Firefox; save there; reopen in RawPage.
- **Expect** Every field fillable in both, the total computed and formatted there; their values in RawPage.
- **If it fails** S1.

**M-09 · Properties in Acrobat's eyes**
- **Goal** Whether Acrobat's own dialogs recognize what RawPage writes (D9-30, D9-32).
- **Pre** T14, T16. M-08's file, before Acrobat filled it.
- **Steps** In Acrobat's Prepare Form (where this Acrobat offers it), open each field's properties: format, validate, calculate, actions, the signature field's lock.
- **Expect** Each shown as RawPage set it.
- **If it fails** S2. If this Acrobat has no Prepare Form, note it; the case is then read from Firefox and the file.

**M-10 · Tab order by hand**
- **Pre** T15. A copy of `taborder-manual.pdf`.
- **Steps** Show badges; reorder by dragging in the Fields pane; set *by row*, then *by structure*; Tab through each.
- **Expect** The badges and `Tab` agree with each choice.
- **If it fails** S2.

**M-11 · Recognition on real forms**
- **Goal** The exit criterion: *usable fields on a static PDF*.
- **Pre** T17. P-4.
- **Steps** *Recognize Fields* on each; review; accept; fill.
- **Expect** Most fields found and placed where you would type; what was missed or wrong noted per form.
- **If it fails** Record per form; whether to ship is the user's (plan §12).

**M-12 · A barcode scanned**
- **Pre** T16. P-6 optional; M-08's form with a barcode field.
- **Steps** Fill the fields it encodes; print to PDF and scan from the screen or paper with the phone; open in Acrobat.
- **Expect** The phone reads the encoded data; Acrobat draws the barcode.
- **If it fails** S1 for wrong data; S2 for Acrobat.

**M-13 · XFA from the wild**
- **Pre** T18. P-5 optional.
- **Steps** Open each; normalize the static one and fill it; read the dynamic one's report.
- **Expect** The static one filled as an AcroForm; the dynamic report says what could not be done.
- **If it fails** S2.

---

## 7. Known caveats — verify, do not assume broken

- **RawPage's appearances are its own** (plan Q2 ✅): a field filled in RawPage looks like RawPage's text, not
  Acrobat's, in every reader. Equal text and legibility are the bar (§3.2), not equal pixels.
- **A `/NeedAppearances` form's untouched fields** are drawn by PDFium's generator until RawPage writes them (D9-6, A-24).
- **A committed value reaches the page's pixels after a reload** of 161–201 ms on this machine (`DW-4`); the overlay draws
  it meanwhile (D9-8).
- **Submit sends nothing** (plan Q3 ✅): it offers *Export Data…*.
- **Acrobat on this machine has no Pro tools** (Stage 8's rig): whether its Prepare Form is offered is read at M-09.

---

## 8. Issue log

| ID | Sev | Issue | State |
|---|---|---|---|
| **I-11** | S3 | **A-08's allocation-bomb case asserted that the memory limit ends a bomb "whatever the clock read", which has not been the product's rule since I-03's fix** -- found by CI run 52963248404 on `234b043` (2026-12-31), the ASan job's *Run the headless suite under ASan+UBSan*, 1629/1630: *"fieldscript an allocation bomb is stopped at the memory limit"* red on the third bomb, `'y'.repeat(1 << 20) + k.length` inside `try {} catch {}`, *"over-time after 202 ms: InternalError: out of memory; 63103692 bytes held"* where OverMemory was expected. **Mechanism (the test's, T7's):** since I-03's fix the allocator keeps the deadline too and, past it, refuses a block of 64 KiB or more, so a bomb is ended by **whichever budget comes first** -- the product's rule, unchanged here. The case kept T2's assertion, which holds only while a bomb reaches 64 MiB inside 200 ms; the ASan build on CI's runner sits on that line (63.1 MB of the 67.1 at 202 ms here; green on CI run 52938953656 the same day), so the race decided the case. The product ended a 200 ms-budget run at 202 ms holding under its limit -- inside every bound D9-13 sets. **Why the suite missed it:** the bombs end at 6–49 ms in `x64-release`, and the slowest build read before I-03's fix (`x64-debug`, 206–217 ms) was read under T2's allocator, which did not keep the clock. **Fix (2026-12-31, the test only):** the case runs the three bombs twice. Under the decided budgets it holds what D9-13 promises there -- ended by the memory limit OR the clock, inside every run's bound (200 + 100 ms), the heap inside 64 MiB, the document's next event `NotRun` and its stop reported as the end it had. Under a 2 s clock and the decided 64 MiB (`REQUIRE`d equal to the default), each must be OverMemory inside the 2 s; 2 s is ten times the slowest reading. `FieldScript.h`'s note on `ScriptBudget` now says a test MOVES the budgets, not only narrows them. **Plants** (each alone, `x64-release`, built and run, then restored): the second pass's clock at 3 ms -- red on all three bombs (*"over-time after 3 ms"*), the first pass green, which is the CI fault forced; the memory limit removed in `admits` (A-08's own plant) -- red in both passes, the first on bytes held (*"398385624 bytes held"* at 200 ms), the second OverTime at 2,000 ms. Restored: `[fieldscript]` 27 cases, 1596 assertions; the bombs OverMemory at 36, 6 and 49 ms in both passes. **Not read here:** the ASan suite over the fix -- CI's, on the next push. | 🔧 **Fixed 2026-12-31**, not yet pushed; open until the user closes it |
| **I-10** | S3 | **A script's number was cast to an integer past the integer's range -- `util.printf`'s `%x` and a choice's `currentValueIndices` -- which is undefined behaviour** -- found by the scheduled fuzz soak, run 52950229592 on `909f63a` (2026-12-31, read the same day), *Fuzz soak (fuzz_field_script)*, at 265,861 runs: *"core/forms/AcroForm.cpp:530:91: runtime error: 4e+35 is outside the range of representable values of type 'long long'"* on a mutated Calculate script reaching `util.printf("…%x…", 3.99…e35)` (`crash-27f538a3aaa3429f2f5a0b0d5cb855c4dc27b184`); the other ten soak targets clean. **Mechanism (T7's):** `printf`'s `%x` (`core/forms/AcroForm.cpp`) truncated the number and cast it to `long long`; C++ leaves a value outside that type's range undefined, and a script passes any number. `Field.currentValueIndices` (`core/forms/FieldScript.cpp`) cast each index to `int` before range-checking it, the same fault the fuzzer had not yet reached. On Windows each conversion happens to give the type's minimum (x86's), so `%x` past the range wrote a wrong number and a far index chose nothing -- by the hardware's choice, not the code's; nothing reached outside the run. **Why the suite missed it:** A-47's cases print `%x` only of the reference's 314.159…; no seed passes `%x` or a choice index a number past 2^31; and the ASan suite (`portable-asan`) is GCC's, whose `-fsanitize=undefined` leaves out `float-cast-overflow` -- only the libFuzzer build is clang's, which includes it, so only a fuzzer could see it on Linux, and the CI minute did not reach it (208,807 runs on the same commit). **Fix (2026-12-31):** `%x` writes the whole part modulo 2^64, a negative one in two's complement (`std::fmod` is exact, so the remainder converts) -- every value inside `long long` printing as before (`-1` `FFFFFFFFFFFFFFFF`, 314.159… `13A`) -- and an infinity as `%d` writes it (`inf`, `-inf`); `currentValueIndices` range-checks the double before the cast, (-1, size), so -0.5 is option 0 as truncation chose before and 1e20 or NaN chooses nothing. **Regression:** A-47's case `tst_acroform` asserts `%x` of -1, ±1e19, 2^64, 3.99…e35 and ±Infinity; `tst_fieldscript`'s Field case `currentValueIndices` of 1e20, NaN, [1e300, -1e300, 0] and -0.5; two seeds, `hostile-printf-hex.js` and `hostile-choice-index.js` (**80**; the raw input holds bytes `gates.text_bytes` refuses, so it is minimized to text). **Plants** (each alone, built and run in `x64-release`, then restored): the old `%x` cast -- A-47 red on its three new assertions (`tst_acroform.cpp:264`, `265`, `266`); the old index cast -- **green**, as it must be here, x86 giving `INT_MIN`, which the old bound skipped: that half is UBSan's on Linux alone (convention 19). Restored: `[acroform],[fieldscript]` 41 cases, 1683 assertions. **`x64-release` 2944/2944** (950 s, the six named skips), no warning; `checks` clean (47 commands, 24 components, 13417 includes); `gates` 176/176; `layer-lint --explain` 15 escapes. **`x64-debug` not run** for this fix. **Not read here:** the fuzzer's minute and the next soak on Linux, CI's. **Not done:** `float-cast-overflow` added to `portable-asan`'s flags, the user's to decide. | 🔧 **Fixed 2026-12-31**; pushed in `234b043`, whose CI run 52963248404 ran Windows green (2944/2944, 1170 s) and every fuzz target's minute clean (`fuzz_field_script` 223,877 runs) and whose ASan job went red on I-11, and the soak dispatched on it (52963522577) clean on all eleven targets; open until the user closes it |
| **I-09** | S3 | **A script's change to a member the table names was reported as a member the table lacks, and the fuzz body forbade A-49's own refusals** -- found by CI run 52908482558 on `43b3a9d` (2026-12-31), the libFuzzer job's step *S9 A-54 -- fuzz_field_script*, at 12,391 runs: *"field script invariant violated: a member the table names was refused: Doc.getField"* on `0var f = this.getField = display.hidden; this.getField('box').checkThisBox(0, true); this.getField('choice').setItems([['A', 'a'], 'b']);` (`crash-fd3a1a62e8c88755ab79e76f5d8f229cbafb11cd`, one erasure of a seed). **Mechanism (T7's):** D9-14 makes a member the table does not name a blocked call; T7 also refused, as A-49 records and its case asserts, every change the table does not allow -- a read-only member written (`app.viewerType = …`), a named member deleted (`delete app.alert`), a method assigned (`this.getField = …`) -- and reported each as a `BlockedCall` that could not say which. The fuzz body's TABLE invariant, written the same day, held that a member the table names is NEVER refused, which contradicts A-49; so the first input to assign a named method stopped the target. The product refused what it was meant to, and the report could not tell *"Doc.getField is not available"* from *"Doc.getField cannot be assigned"*. Nothing reached outside; no field changed. **Why the suite missed it:** A-49's case asserts the member of each change refused and not how it was reached; three of its rows ARE changes to members the table names (`delete app.alert`, `app.viewerType = …`, `this.getField('t').name = …`), but they are A-49's case and not the body, so the invariant never met them; the seeds hold no such change, and `tst_fieldscript`'s 400 seeded inputs reach none. **Fix (2026-12-31):** `BlockedCall` carries `BlockedAccess` -- a read, a write, a delete or a define (`core/forms/FieldScript.h`) -- set by the host's three refusals (`core/forms/FieldScript.cpp`: `getProperty`, `setProperty`, and `deleteProperty` and `defineOwnProperty` through one helper); nothing the person sees changes (`ui/shell/DocumentWindowScripts.cpp` names the member as before), and a member refused twice in one answer is still reported once whatever the access (`blocked` compares the member, document, field and trigger, not the access, so the message bar never repeats a line). The TABLE invariant (`tests/fuzz/FieldScriptFuzzBody.h`) now reads it: a member the table names is never refused a READ, and a `Write` row never a WRITE, the census keeping each row's kind with an object's own row before an `Any` row, as the host's `findMember` takes it. **Regression:** A-49's case asserts each refusal's access (seven attempts, two added: a read of `app.launchURL`, and this input's assignment as a write of `Doc.getField`), and the crashing input is a seed, `hostile-assign-method.js` (**78**). **Plants** (each alone, built and run in `x64-release`, then restored): the body's old invariant restored -- the replay red on `hostile-assign-method.js`; the host's write refusal reported as a read -- A-49's case red on its four write rows and the replay red, *"a member the table names was refused a read: Doc.getField"*. Restored: `[fieldscript]` 27 cases, 1553 assertions. **`x64-release` 2944/2944** (835 s, the six named skips), no warning, over a clean relink; `checks` clean (47 commands, 24 components); `gates` 176/176. **`x64-debug` not run** for this fix. **Pushed in `909f63a`: CI run 52938953656 (read 2026-12-31) green on every job** -- the target's minute clean, *"Done 208807 runs in 61 second(s)"*; the ASan suite 1630/1630; Windows 2944/2944. | 🔧 **Fixed 2026-12-31**, green over CI run 52938953656; open until the user closes it |
| **I-08** | S3 | **A script's event budget went unseen across a native walk over a sparse array** -- found by CI run 52880938685 on `545823a` (2026-12-31), the libFuzzer job's step *S9 A-54 -- fuzz_field_script*: *"field script invariant violated: a run outlived its budget by a second"* on `var a = []; while (true) { a.push(new Array(050000).join("x")); }` (`crash-6fd0fbbe6735684b3af29c15abf6927cd472f8c5`, one mutation of `hostile-allocate.js`: `050000` is octal in sloppy mode, 20,480). **Mechanism (T2's, which I-03's fix narrowed and did not close):** QuickJS-ng asks the interrupt handler only at bytecode branches, calls and a few loops of its own; a native method walking a sparse array or an array-like -- `join`, `reverse`, `slice`, `sort`, `concat`, `with`, `toSpliced`, `Array.from`, `String.raw` -- reads index after index with no bytecode between, so the clock is not read for the whole call. I-03's fix had the allocator keep the clock too, refusing past the deadline only a block of 64 KiB or more (`kLateFloor`); this input's strings are 20 KB. **No allocator setting could close it**, measured before the fix (`x64-release`, the fuzz body's 50 ms budget, replayed by `tst_fieldscript` over three probe seeds): `while (true) { new Array(100000).join(""); }`, which allocates nothing, outlived its budget by more than a second, and `Array.prototype.reverse.call({length: 1e15})` never ends (the plant below). The window and the process untouched, nothing reached outside; the script thread held -- for ever, in the second shape. **Why the suite missed it:** A-08's loops are bytecode loops and its bombs allocate large; I-03's own input, the 100,000-element join, sits above the floor; `tst_fieldscript`'s 400 seeded inputs reach no octal literal; and this was the first CI run over T7 that built. **Fix (2026-12-31, the user's decision: QuickJS-ng 0.19.0 and one engine patch):** the overlay port `tools/ports/quickjs-ng` (vcpkg's registry stops at 0.16.2; `tools/ports/README.md` amended for it) builds upstream 0.19.0 -- whose own checks in six Array methods (upstream `ad874efb`: `every`, `reduce`, `includes`, `indexOf`, `lastIndexOf`, `find`) do NOT reach `join` or the others -- with `interrupt-on-indexed-reads.patch`: `JS_TryGetPropertyInt64` and `JS_GetPropertyInt64`, past their fast-array path, count the read toward the poll, through which every element-walking native reads. A named read (an error's `message`, which `ended` reads) polls as before. `FieldScript`'s handler takes the context (upstream #1802). CI's three Linux vcpkg cache keys now hash `tools/ports/**`, as the Windows key already did -- without it a Linux job restores 0.16.1's archives and rebuilds the port every run without saving it. **What else moved with 0.19.0** (upstream's notes read, 0.16.2 … 0.19.0; the header diffed for every engine symbol the host uses -- the handler's argument is the one change): an `InternalError` and the out-of-memory error are uncatchable since 0.18 (#1810, #1814). A-08's rope, `s += s` inside `try {} catch {}`, was ended by the clock at 200 ms (OverTime, the document's scripts stopped); it now ends at 0 ms on *"string too long"* as the script's own exception -- no budget passed, nothing stopped (D9-13), 179,041 bytes held -- and its case reads the new measurement. A-08's two bombs that catch the out-of-memory error now end at once rather than at the next poll, still OverMemory. Nothing else in either suite moved. **Regression:** A-08's case *"a native walk over a sparse array is stopped inside the event budget"* -- the join loop, the reverse, a `sort` over `{length: 1e9}`, a join inside `try {} catch {}`, and upstream's own `indexOf` held so a bump that loses it is red; each OverTime inside 200 + 100 ms, 1.003 s for the five in `x64-release` -- and three seeds (the crashing input as `hostile-allocate-small.js`, `hostile-walk-join.js`, `hostile-walk-reverse.js`; **77**). **Plant** (the overlay built without its patch, alone, then restored): the case red, *"while (true) { new Array(100000).join(''); } -> over-time after 3326 ms"*, then *"WATCHDOG: 'walk' still running after 10 s"*, exit 124, on the reverse; the seed replay red on `hostile-walk-join.js`, then the watchdog on `hostile-walk-reverse.js`. Restored: `[fieldscript]` 27 cases, 1538 assertions. **`x64-release` 2944/2944** (784 s, the six named skips), incremental build, no warning; **`x64-debug` 2944/2944** (1319 s, the same six skips), a full build of 2645 s, no warning; `checks` clean (24 components, `quickjs-ng` 0.19.0 in `THIRD-PARTY.md`); `gates` 176/176. **Not read here:** the overlay's Linux build, the ASan suite over it, and the fuzzer's next minute -- CI's, on the next push. | 🔧 **Fixed 2026-12-31**; pushed in `43b3a9d`, whose CI run 52908482558 built the overlay on Linux and ran the ASan suite over it green (1630/1630), and whose fuzzer stopped on I-09 at 12,391 runs, before its minute; open until the user closes it |
| **I-07** | S3 | **`core/forms/FieldScript.cpp` did not compile on Linux, so both portable jobs went red before a case ran** -- found by CI run 52856553558 on `418a599` (2026-12-30, read 2026-12-31), the first push over T7, T8, T9 and I-06's fix: `Portable ASan + UBSan` (GCC) and `Portable libFuzzer` (clang) each stopped in *Build*; Windows, `Gates` and *Coverage* green. Three faults, all T7's (`5a06090`): **(1)** line 1475 streamed `std::chrono::milliseconds::count()` into a `LogRecord` -- its `rep` is `long long` under MinGW (LLP64), which is `qint64`, and `long` on Linux (LP64), which matches none of `int`, `qint64` and `double` exactly, so both compilers called the `<<` ambiguous; **(2), (3)** lines 1247 and 1327 declared a local `double d` inside `FieldScript::Impl`, and clang's `-Wshadow` (an error under `-Werror`) names the enclosing class's `std::unique_ptr<Impl> d` -- GCC does not warn for a nested class. A second red followed from the first: the step *Stage 9 A-03, A-04* runs when the build failed (`!cancelled()`) and calls `qpdf`, which only the step *A-31* installs, and A-31 is skipped once the build fails -- *"No such file or directory: 'qpdf'"* after pypdf's half had passed (*"25 fixtures, 708 fields, 0 problem(s)"*). **Why the suite missed it:** no Windows build can see either fault -- `long` is a different type on the other platform, and the warning is clang's -- and T7, T8 and T9 went to CI only together with I-06's fix; T7's row records its CI half as not read. **Fixed 2026-12-31:** the count cast to `qint64`; the two locals renamed `numeric`; the A-03/A-04 step installs `qpdf` itself (`.github/workflows/ci.yml`). **Read here, as far as this machine can:** clang (Qt Creator's `clang-tidy`, clang's own diagnostics only, against `ninja -t compdb`'s database for `x64-release`, Windows target) over the 34 `.cpp` files changed since `41da643`: before the fix it names faults (2) and (3), CI's two exactly, and after it nothing in `core/` or `pdf/` (the pass's two older warnings -- an unused lambda capture in `tst_formmodel` since T3 and a missing `override` in `ui/viewer/PageView.h` -- are not `-Werror` anywhere CI builds them and were green on CI run 52372269055); every `RAWPAGE_LOG_*` in those files read for an integer wider than `int`: fault (1) is the only one. **Not read here:** the LP64 build itself -- the rest of T7 … T9's portable code that ninja never reached is CI's to judge on the next push. `x64-release` build incremental, no warning, and 2943/2943 (824 s, six named skips); `rawpage_tests "[9]"` 81 cases, 4200 assertions; `checks` clean; `gates` 176/176. | 🔧 **Fixed 2026-12-31, green over CI run 52880938685** (`545823a`, read 2026-12-31): both portable jobs built, the ASan suite and the step *Stage 9 A-03, A-04* passed, every fuzz target but `fuzz_field_script` clean -- that one red is I-08; open until the user closes it |
| **I-06** | S3 | **Two direct fields took one identity** -- found by the scheduled fuzz soak, run 52732536909 on `41da643` (2026-12-30, read 2026-12-31): `fuzz_form_pipeline` aborted at 24,582 runs on *"form pipeline invariant violated: two fields with one identity"* (`crash-d989f73dee2f1bb234110bd91975ba6ed16fdba4`, 7,624 bytes, a crossover of two corpus forms with a direct node inside the `/Kids` of object 23). Replayed on Windows over today's tree: `direct:23:24`, `:34`, `:39` and `:44` each named two fields. **Mechanism (T3's, `pdf/ops/FormReader.cpp`):** a direct field's `FieldId` was its holder -- the nearest indirect object above it -- and ONE index; a direct node has no number, so its kids kept its holder and took their index in ITS `/Kids`, the same pair a kid of the holder at that index took. `FormModel::find` takes the first match, so it answered the first of the two for both. No file could change through it: the sink refuses to write a direct field (`MutationSinkImpl`, `error.form.fieldNotWritable`). **Why the suite missed it at T3:** `tst_formmodel`'s direct case is a direct field in `/Fields` (one index, unique), the corpus replay never met two direct fields at one holder and index, and `tst_formpipeline`'s 400 damaged forms change bytes rather than the tree's shape; the soaks of 2026-12-28 (`59173ec`) and 2026-12-29 (`41da643`) passed it. **Fixed 2026-12-31:** the identity carries the PATH -- the index in the holder's `/Kids`, then in each direct node's below it (`FieldId::path`, text `direct:23:74.24`; one step reads as it always did, `direct:7:2`), at most `FieldId::kMaxPath` (33) steps, a longer or malformed path refused as text; the case *"a direct field inside a direct node takes an identity of its own"* (`tst_formmodel`) and the path's rows in `tst_formfield`'s round trip. **Plant:** the path not grown under a direct node -- the new case red on its two identities, the set's duplicate and `find` (3); reverted, the crashing input reads clean, 24 fields, each identity its own. `x64-release` 2943/2943 (830 s, six named skips), no build warning. **Soaked:** scheduled run 52950229592 on `909f63a` (read 2026-12-31), `fuzz_form_pipeline` its 600 s clean. | 🔧 **Fixed 2026-12-31**, soaked clean; open until the user closes it |
| **I-05** | S3 | **A pane the split retired kept the window's form overlay, and its destructor disconnected from freed memory** -- found at T8 by the whole `x64-debug` suite: `ui.synchronized scrolling is refused in a spreadsheet split` (Stage 4's `tests/ui/tst_split.cpp`) *SEGFAULT* in its fixture's teardown, then **13 runs of 20 alone in `x64-debug` and 19 of 20 in `x64-release`**, though the whole release suite had passed it; `gdb`: `QObject::disconnect` from `PageView::~PageView` (`if (forms_ != nullptr) disconnect(forms_, …)`), reached from the fixture's `sendPostedEvents(…, DeferredDelete)`. **Mechanism (T6's, `41da643`):** `SplitViewContainer::retire` unparents a pane and deletes it LATER; the window's `viewRetired` handler dropped the bound view and the pane's own connections but not the overlay, and the window's teardown lets go of the panes still in the split only -- so a pane retired and not yet deleted when its window went held a pointer to an overlay already deleted. Reached in the product only if a window goes before the event loop runs the pane's deferred delete, posted earlier; a test's fixture does exactly that. Whether it crashed was the heap's choice: T6's and T7's runs passed both presets, and T8 moved the heap enough to show it. **Why the suite missed it at T6:** no case asserted the pointer on a retired pane, and a read of freed memory is a crash only when the memory has been reused. **Fixed at T8:** the window's `viewRetired` handler gives the pane `setFormOverlay(nullptr)` (`ui/shell/DocumentWindow.cpp`), and the case *"a pane the split retires lets go of the window's form overlay"* (`tst_split`) asserts it on every retired pane while it is still alive, with each pane holding the overlay before as its control. **Plant:** the line removed -- the new case red on all three retired panes (`0x… == nullptr`); reverted, `[split]` 18 cases green and the case that crashed clean 20 runs of 20 alone in release. | 🔧 **Fixed at T8 2026-12-30**, open until the user closes it |
| **I-04** | S3 | **A label of T1's corpus was computed in a way JavaScript does not compute** -- found at T8 by A-58's case: `invoice-cycle.pdf`'s input set 2 labels `subtotal` `149.67` where the cascade gives `149.67000000000002`. `corpus/make-forms.py`'s `_evaluate` took `AFSimple_Calculate`'s SUM with Python's `sum()`, which **since Python 3.12 adds with compensated (Neumaier) summation**; AForm's SUM, like every JavaScript reader's, adds left to right in doubles, and the two differ in the last place for some inputs. **Why the suite missed it at T1**: nothing computed a label but the generator itself, until T8 ran the cascade -- which is A-56 … A-59's point. **Fixed in the generator**: SUM a left-to-right loop, citing this row; regenerated, only `corpus/labels/forms-invoice-cycle.json` moved (three values of input set 2); `make-corpus.py --verify` *"432 files regenerate byte-identically"*. | 🔧 **Fixed at T8 2026-12-30**, open until the user closes it |
| **I-03** | S3 | **A script's event budget went unseen across long native work** -- found at T7 by A-54's replay in `x64-debug` (*"hostile-allocate.js … a run outlived its budget by a second"*), the fuzz body's 50 ms budget overrun by more than 1,000 ms. `forms/scripts-hostile.pdf`'s `allocate` -- `a.push(new Array(100000).join("x"))` in a loop -- makes about 640 turns of a few bytecode operations each, every one a long native `join`, before the heap reaches 64 MiB; QuickJS-ng asks the interrupt handler only every 10,000 operations, so **the clock was never read** and the run ended at the memory limit whenever that came: **502 ms against the 200 ms budget in `x64-release`** (measured by the fix's plant), more in debug. The script thread was held, never the window (A-50's event loop paused at most 12 ms), and nothing reached outside -- a cost outside §3.3 row 19's bound. **Mechanism (T2's, `core/forms/FieldScript.cpp`):** the budget's two halves were kept apart -- the allocator counted bytes and the interrupt handler kept the clock. **Fix (T7, 2026-12-30):** the allocator keeps the deadline too and, past it, refuses a request for a block of **64 KiB or more** (`Accounts::late`, `kLateFloor`) -- the buffers native work grows, read on the block's NEW size, since a buffer grown by half each time never grows by 64 KiB in one step -- so the engine throws and the next poll, reached at once, ends the run as OverTime; `ended` disarms it before reading an ended run's text. **A small request is never refused for time**: a first shape refused every allocation past the deadline, and the engine could not build its own errors -- its uncatchable *interrupted* error became a catchable out-of-memory one that a `try {} catch {}` loop outlived (in release the watchdog's *runaway* at once; with a disarm added, T2's third bomb still past the 10 s watchdog in `x64-debug`, intermittently -- caught by the whole debug suite, and by `gdb` attached to it in the engine's out-of-memory path). `allocate`'s label now says *"stopped by a budget: the memory limit or the event's time, whichever comes first"* (its script and the PDF unchanged; `make-corpus.py --verify` 432 byte-identical), and A-47's row 20 holds it inside the event's bound and the heap inside its limit. **Plants** (each alone, built and run, then reverted): the allocator's clock removed -- A-47 red, *"488 ms <= 300 ms"* (502 ms at the first shape's plant); the floor read on the growth rather than the block -- A-47 red, *"510 ms <= 300 ms"*. **Why the suite missed it at T2:** A-08's three bombs each reach the limit fast (`fill`, a typed array, `repeat`: 7–85 ms in release, 217 ms in debug), and A-47's memory row asserted the end and not the time; only the fuzz body's shorter budget in the slower build made the gap visible. | ✅ fixed 2026-12-30 (T7) -- open until the user closes it |
| **I-02** | **S1** | **A conforming copy of a form claims PDF/A and is not** -- CI run 52172984449 on `27c6c98`, the first over T1's corpus: the `portable-asan` job's veraPDF step (Stage 8 guide A-63/A-65) read *"claims: 570 copies judged; 8 claim what they are not"*: `forms-actions.pdf` and `forms-scripts-hostile.pdf` at 1b, 2b and 3b, `forms-xfa-dynamic.pdf` at 2b and 3b. **Three readings the checker did not have:** a widget with an `/A` -- the repair kept an ADMITTED action (GoTo, URI) on a field's widget, which no part allows (ISO 19005-1 6.6.1 as veraPDF numbers it, -2 6.4.1); a button whose normal appearance is ONE stream, a push button's as most writers make it, where every part asks for a set of states (-1 6.5.3, -2 6.3.3); and in parts 2 and 3 `/AcroForm /XFA` and the catalog's `/NeedsRendering` (-2 6.4.2). **And one wrong:** part 1 admitted Rendition, SetOCGState, Trans and GoTo3DView, and every part an undefined type or an action with no `/S` -- veraPDF 1.30.4 refuses all of them in every part, measured on one-action probes of `good-a1b.pdf` (GoToE admitted in every part). **Why the suite missed it:** the checker is held to veraPDF only in CI, and no corpus file had a field with an action, a push button or XFA until T1; Stage 8 guide A-63 agreed on every corpus file because each such file failed both for other reasons -- only a COPY, repaired of those, had these left alone. | ✅ **Closed by the user 2026-12-28**, over the CI run below. **Fixed 2026-12-28**; **green over CI run 52197079468 (`c8e5e6d`, read 2026-12-28)**, veraPDF *"579 copies judged; 0 claim what they are not"* (§5.20): three rules, `widgetAction`, `buttonAppearance` and `xfa` (`pdf/ops/ConformanceRules.def`, 54 rules), each with its `bad-<id>.pdf`; the action types as veraPDF's allowlist; three repairs (`ConformanceRepair`: a widget's `/A` out whole, a button's stream given as a state of one with `/AS` choosing it, `/XFA` and `/NeedsRendering` out in parts 2 and 3), each a seam of A-66. A-123. Stage 8's D8-18 and D8-19 amended. |
| **I-01** | S3 | **T1's commit (`faa5724`) left `gates.text_bytes.tracked_tree` red**: `corpus/exchange/forms-every-type.csv` and `.tsv` hold the multiline field's value with its PDF line break, a LONE carriage return inside a quoted cell, and `tests/gates/check-text-bytes.py` refuses a lone CR in any tracked text file (Stage 4 guide I-22's rule). The CR is the data an import must read, not damage. **Why the suite missed it at T1**: the gate reads only what `git ls-files` lists, and T1's `gates` run (176/176) came before the files were committed -- the same way Stage 8c guide I-01 was missed. Not pushed, so CI never saw it. | ✅ **Closed by the user 2026-12-28**, over CI run 52197079468 (`c8e5e6d`): `gates.text_bytes.tracked_tree` and `gates.text_bytes.self_test` passed in the `Gates`, `Portable ASan + UBSan` and Windows jobs. **Fixed 2026-12-28 (T2)**: the gate allows a lone CR only in `corpus/exchange/*.csv` and `*.tsv`, every other control byte still refused there, and those files compared byte for byte by `make-corpus.py --verify`; `--self-test` 12 of 12 detections and 7 of 7 clean inputs (three and two new: the allowance planted as everywhere and as nowhere, each red); the gate clean over 1,638 tracked text files; `gates` 176/176. |

---

## 9. Sign-off criteria

Stage 9 is done when **all** of these hold — the plan's §13 as a checklist, **signed off once, after T19** (plan Q4 ✅).

| # | Criterion | State |
|---|---|---|
| 1 | §0 answered; T1 … T19 complete | ⚪ |
| 2 | `checks` clean; `license-audit` green with the script engine and zxing-cpp | ⚪ |
| 3 | Both presets green, every prior case by name, amended ones listed (A-85, A-119) | ⚪ |
| 4 | `portable-asan`, `portable-fuzz` and the soak clean on eleven targets (ten at T12) | ⚪ |
| 5 | Golden suite green; corpus verified (A-88) | ⚪ |
| 6 | §3's verdicts recorded: §3.1 (T12 and T19), §3.2 … §3.7; `DW-5` closed (T11) | ⚪ |
| 7 | Every automated case run green by me; **M-01 … M-13 walked and signed off by you** | ⚪ |
| 8 | No open S1 or S2 | ⚪ |
| 9 | `Architecture-FileMap.md` and `Implementation-Plan.md` updated with the code | ⚪ |
