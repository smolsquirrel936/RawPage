# Stage 8c — Every Script Drawn as Written · Testing Guide

> **Authoritative verification document for Stage 8c.** Written from
> [`Stage8c-Scripts-Plan.md`](./Stage8c-Scripts-Plan.md) **before any Stage 8c code exists** — verification written
> afterwards only ever confirms whatever got built, including the parts built wrong.
>
> **Status:** ✅ **Stage 8c SIGNED OFF by the user 2026-12-25** on §9, every item met; I-06 (S3) fixed and closed by the user 2026-12-27, on M-02's re-walk; `DW-3` closed.
> **Written 2026-12-24, after the plan's §0 was answered (all four approved as proposed) and before any
> Stage 8c code. T1 (2026-12-24): A-01 and A-02 ✅; A-03 read at T6; A-04 owed to CI. T2 (2026-12-24): A-05, A-06
> (its face half) and A-07 ✅, A-08 on Windows ✅ and on Linux owed to CI. T3 and T4 (2026-12-24): A-09 … A-12 and
> A-14 … A-17 ✅; A-13 on Windows (its replay and the gates) ✅, its libFuzzer runs owed to CI. T5 and T6 (2026-12-24):
> A-18, A-20 … A-26 ✅; A-19 read on `x64-release` (its `x64-debug` half, the golden suite's and the corpus's readings at
> T9); A-03 ✅ 2026-12-25, once the product could be relinked. T7 and T8 (2026-12-25): A-27 … A-32 ✅. T9 (2026-12-25): A-19, A-33, A-35, A-36 ✅; A-34 read from CI below. CI run 51659180999 (on `40a9305`, 2026-12-24) was red on two cases, I-02 and I-03 (§8), both fixed 2026-12-25 (`x64-release` 2773/2773 after); its libFuzzer job ran nine targets clean. CI run 51706798157 on `3357cf1` (the fix, read 2026-12-25): green on every job, I-02 and I-03 closed; A-04 and A-08 ✅, A-13 and A-34 all but the soak. **The soak, run 51769786312 on `0defc60`** (scheduled 2026-12-25, read the same day): nine targets clean at 600 s; **A-13 and A-34 ✅**. CI run 51740559102 on the same commit (I-04's fix, read 2026-12-25): green on every job, Windows 2774/2774 with A-37. M-01 walked 2026-12-25: step 2 passed in every reader, step 3 failed (I-04, S2) -- fixed the same day with A-37, re-walked, I-05 raised and closed as Acrobat's; **M-01 signed off by the user 2026-12-25**; **M-02 walked and signed off by the user 2026-12-25, its copying half not walked; I-06 raised there, S3**; **M-03 walked and signed off by the user 2026-12-25**; **M-04 walked and signed off by the user 2026-12-25**. Every manual case is signed off.**
>
> **37 automated** (A-01 … A-37; A-37 added 2026-12-25 for I-04) and **4 manual** (M-01 … M-04). Labels are this guide's own: *Stage 8c guide A-07*,
> never *A-07*.

---

## 1. Scope

What this guide proves: that every surface RawPage draws text on — typed comments, dynamic stamps, headers, footers,
Bates numbers, watermarks, the table-of-contents page, imposition labels, the comments summary, the comparison report —
**draws any character a face on this machine covers, as written, and gives it back as text**; that **nothing drawn
before Stage 8c changed** (D8c-1, D8c-2); and that what is still refused is refused by name.

What it does **not** prove: that a shaping is *linguistically* right beyond HarfBuzz's own — HarfBuzz is the reference
engine and the cases hold us to it, not to a native reader's eye (M-03 and P-4 are that eye); that any face beyond
§3.2 of the plan is used; anything about reading text back IN (R1).

### Rules for running it

1. **A read-back is the proof, not a write.** Every case that writes text reads it back through PDFium — its glyphs
   drawn (pixels) and its text extracted — never only the bytes we wrote.
2. **No case hashes an embedded font's bytes**: a Windows update changes a face (plan §12). Cases read text, glyph
   counts, structure and pixels.
3. **The Linux half reads `tests/fonts/` only; the Windows half reads Windows' faces.** A portable case that passes
   only with Windows' faces is in the wrong target.
4. **Every planted fault is red for the right reason** (convention 7) and its revert rebuilt and green — **touch a file
   restored from a copy** before rebuilding (Stage 8 guide I-65's lesson: a restored timestamp is not rebuilt).
5. **Both presets** at T9 (Stage 4's I-09 and I-28).

### Severity

| Sev | Meaning |
|---|---|
| **S1** | **Text is drawn other than as typed** — a letter wrong, missing or out of order; a glyph drawn as `.notdef`; **text that cannot be extracted back**; **an output that existed before Stage 8c changed** (D8c-1); a comment lost |
| **S2** | A documented behaviour wrong in a way later work builds on — a run in the wrong face, a line broken mid-word in Thai, an embedded font another reader cannot draw, a font object shared where D8c-6 says it is not |
| **S3** | A message unclear; a count misstated; a cost outside §3's bound |
| **S4** | Polish nobody outside the team would notice |

---

## 2. Build, launch, environment

```powershell
. .\scripts\env.ps1
cmake --preset x64-release            # after T1: vcpkg builds ICU on the first configure -- long
cmake --build --preset x64-release --target checks
cmake --build --preset x64-release
ctest --preset x64-release -R "typedtext|textshaper|facelibrary|scriptfaces|embeddedfont|typedtextwriter"
.\build\x64-release\bin\rawpage_tests.exe "[8c]"
.\build\x64-release\bin\rawpage_render_tests.exe "[8c]"
```

**Every Stage 8c case is tagged `[8c]` and its own `[8c-A-nn]`.** The Linux half runs in CI's `portable-asan` job and
is read from its log.

---

## 3. Verdicts this guide must produce

### 3.1 A typed comment's cost (plan §8)

Read with `bench_pipeline --stage8c` (T6): a 200-character comment's appearance rebuilt after one keystroke, 200 times
per script, p95. **Bound: ≤ 20 ms** in each script. The control column is the same comment in Latin (Helvetica, the
pre-8c path), read first; a run whose control is off by more than 25 % from its previous reading is re-run (this machine
reads at two speeds, `Runbook.md` → *Measuring*).

### 3.2 Size (plan §8)

The bytes an embedded subset adds: per comment of 200 characters, per script; per page of a decoration with a 30-character
header. Reported with the largest named; **not graded**.

---

## 4. Traceability — plan → case

| Plan | Cases |
|---|---|
| Q3 / T1 — ICU in the tree | A-01 … A-04 |
| D8c-3, D8c-3a / T2 — faces | A-05 … A-08 |
| D8c-4 / T3 — the shaper | A-09 … A-13 |
| D8c-5 / T4 — the embedded font | A-14 … A-17 |
| T5 — one emitter, nothing changed (D8c-1) | A-18, A-19 |
| T6 — typed comments, Q2, D8c-2, D8c-7, D8c-8, D8c-9 | A-20 … A-26, M-01 … M-03 |
| D8c-6 / T7 — drawn text | A-27 … A-29, M-04 |
| T8 — the summary and the report | A-30 … A-32, M-04 |
| T9 — whole stage | A-33 … A-36 |
| I-04 — free text's colours as Acrobat reads them (M-01's first walk) | A-37, M-01 step 3 |

---

## 5. Automated verification — I run this

### 5.1 ICU in the tree (T1)

**A-01 · Both presets build clean with ICU** ✅ 2026-12-24
**Steps** `cmake --build --preset x64-release --clean-first`, the same for `x64-debug`.
**Expect** 0 warnings; `vcpkg_installed/x64-mingw-dynamic` holds ICU built by Qt's GCC 13.1.0 (P-1). **If it fails** S2 — Q3 returns to the user.
**Result 2026-12-24 (T1).** vcpkg built `icu[core,tools]:x64-mingw-dynamic@78.3#2` with
`C:/Qt/Tools/mingw1310_64/bin/x86_64-w64-mingw32-g++.exe`, version 13.1.0 (the port's `cmake-get-vars` log), debug and
release. FindICU: *"Found ICU … (found version "78.3") found components: uc data"* in both presets. `x64-release
--clean-first`: 755/755, **0 warnings**; `x64-debug --clean-first`: 755/755, **0 warnings**. Whole `x64-release` suite
after the link: **2739/2739** (716 s), six named skips.

**A-02 · The licence of what we now link** ✅ 2026-12-24
**Steps** `cmake --build --preset x64-release --target checks`.
**Expect** `license-audit` clean over the closure with ICU in it; ICU's row in `spdx-map.json` equal to the installed port's own `vcpkg.spdx.json` expression — **the control**: the row's old `Unicode-DFS-2016` read against the port, which may say `Unicode-3.0` (ICU 74 and later) — whichever it says is the row. HarfBuzz still with no FreeType. **If it fails** S2.
**Result 2026-12-24 (T1).** **The control fired**: with ICU first in the closure `license-audit` went **blocking** twice —
on `vcpkg-make` (`LicenseRef-vcpkg-null`, ICU's host build helper, which vcpkg cannot conclude because the port is split:
its CMake scripts MIT, four GNU Automake wrapper scripts GPL-2.0-or-later) — and, once that row existed, would have on
ICU had the old row been kept: the installed ICU 78.3's copyright file opens with the Unicode License V3 and its own line
`SPDX-License-Identifier: Unicode-3.0` (vcpkg's SBOM concludes `ICU`, the port manifest's field). **The user decided
2026-12-24**: `Unicode-3.0` added to the allowlist (`LicenseAudit.cpp`, `Tech-Stack-Plan.md` §8.2, the map's `icu` row,
in one change) and `vcpkg-make` recorded `MIT` as a build-only tool, never linked or shipped. Then `checks` clean:
*"license-audit: clean -- 23 components, 6 Qt modules, 2 warning(s)"* (the two are openssl's and tesseract's NOTICE
warnings, unbuilt, as before); `THIRD-PARTY.md` regenerated with `icu 78.3#2 Unicode-3.0` and `vcpkg-make`. `gates`
174/174. HarfBuzz: `harfbuzz:x64-mingw-dynamic@14.3.1`, core only, no `freetype` in the installed tree.

**A-03 · The product carries ICU beside it** ✅ 2026-12-25
**Steps** `objdump -p build\x64-release\bin\rawpage.exe`; the DLLs beside it.
**Expect** ICU's common library is imported (by `rawpage_core`'s code) and its DLLs, the data DLL among them, are beside the executable; their sizes recorded. **If it fails** S2.
**At T1 (2026-12-24), not yet readable, and why**: `rawpage_core` links `ICU::uc ICU::data` PRIVATE, but no code calls
ICU until T2's script lookup, and this GCC takes from an import library only the members something references — so
`objdump -p build\x64-release\bin\rawpage.exe` names no ICU DLL (28 imports, HarfBuzz's two among them),
`nm -u librawpage_core.a` holds no ICU symbol, and vcpkg's deployment copies none beside the executable. Adding a call
only to turn this case green would prove nothing. **At T2 (2026-12-24)**: `rawpage_tests.exe` and
`rawpage_render_tests.exe` import `icuuc78.dll` (T2's `ScriptFaces` is ICU's first caller), and `icuuc78.dll` and
`icudt78.dll` are deployed into `bin\`; `rawpage.exe` still imports none — the product's T2 code is `FaceLibrary`,
which has no ICU, and its first caller of `ScriptFaces` is the layout of typed text: **read at T6**. The installed DLLs, for the size census: `icudt78.dll`
33,143,632 bytes, `icuuc78.dll` 2,708,819, `icuin78.dll` 5,097,823 (not linked: `i18n`), `icuio78.dll` and `icutu78.dll`
(the `tools` feature, the host build's, not linked).
**Result 2026-12-25 (after T6; the product's link had waited on a window of it left open).** `objdump -p rawpage.exe`
names `icuuc78.dll` among its 29 imports (beside `libharfbuzz-0.dll` and `libharfbuzz-subset-0.dll`), and `icuuc78.dll`
imports `icudt78.dll`, the data; both are beside the executable — `icuuc78.dll` 2,708,819 bytes, `icudt78.dll`
33,143,632 — and no other ICU DLL is. `rawpage.exe --version` runs (exit 0), and the cases that launch the product
(`ui.screen_metrics_invariant`, `ui.diagnostics_ignore_the_bus`, the manifest's) re-run green on the relinked binary.

**A-04 · The Linux build links ICU into `core/`** ✅ 2026-12-25 (CI run 51706798157 on `3357cf1`)
**Steps** CI's `portable-asan` job, read from its log.
**Expect** `core/` configured and built with ICU and HarfBuzz from vcpkg; every `[8c]` portable case run and green under ASan and UBSan. **If it fails** S2.
**Result 2026-12-25, CI run 51706798157 on `3357cf1`** (`Portable ASan + UBSan`). vcpkg installed `icu[core,tools]:x64-linux@78.3#2` and `harfbuzz:x64-linux@14.3.1`. The suite ran 1525/1525 (1,759 s), and the log holds no `runtime error`, `AddressSanitizer` or `LeakSanitizer` line. All 13 `[8c]` cases under `tests/unit/` are in it by name, all green. The run before it, 51659180999 on `40a9305`, had been red on one of them (I-02).

### 5.2 Faces (T2)

**A-05 · Every script finds its face on this machine** ✅ 2026-12-24
**Steps** `rawpage_render_tests "[8c-A-05]"`.
**Expect** For one sample character of each script in the plan's D8c-3a, `FaceLibrary` through the backend's source returns the table's FIRST family, its bytes non-empty, its `fsType` permitting embedding. **If it fails** S2.
**Result 2026-12-24 (T2).** `tests/render/tst_scriptfaces.cpp`, through `DocumentBackendImpl::fontSource` over the
installed `WinFontResolver`: all thirty samples (twenty-five scripts; Han in three languages; kana, Hangul, Bopomofo)
drawn by the table's first family, every one `fsType` 8 (editable). The faces read: Segoe UI 960,076 bytes, `cmap`
format 4, 3,998 characters; Nirmala UI 1,525,908 / 12 / 1,516; Leelawadee UI 390,004 / 4 / 714 (Thai, Lao and Khmer);
Ebrima 1,022,716 / 12 / 2,104; Myanmar Text 336,912 / 12 / 484; Microsoft Himalaya 572,776 / 4 / 466; Microsoft YaHei
19,583,608 / 12 / 29,905; Microsoft JhengHei 21,341,848 / 4 / 29,593; Yu Gothic 13,452,840 / 12 / 16,536; Malgun Gothic
13,459,196 / 4 / 27,133. **The control**: a family not installed is absent to the table (its substitute refused,
`FontFaceRequest::exactFamily`), and the same ask without the flag is answered with the substitute's bytes, as a
conforming copy takes it. **Planted** (2026-12-24): the backend taking a substitute for an exact ask turned the control
red (the absent family came back a face).

**A-06 · A character goes down the list, and one in no face is named** ✅ 2026-12-24 (the face half; the refusal by key at T6)
**Steps** `rawpage_tests "[8c-A-06]"`; `rawpage_render_tests "[8c-A-06]"`.
**Expect** A character the first face lacks drawn by the next family that holds it; **the control** a character in no face of the table given NO face — which the typed text refuses with `error.edit.typedCharacterRefused` naming it (A-23, T6). *Corrected at T2 from the measurement (fontTools over `C:\Windows\Fonts`, 2026-12-24): the guide named U+1C90 as absent from Segoe UI and U+1F600 as in no face; **Segoe UI draws U+1C90 — it covers every letter of its seven scripts that Arial, Tahoma or Sylfaen does — and Segoe UI Symbol draws U+1F600.** The walk on Windows is therefore shown on U+2714 in a Japanese run (Yu Gothic lacks it, Meiryo draws it), U+263A in a run of symbols (Segoe UI lacks it, Segoe UI Symbol draws it) and U+2B50 in a Latin run (no Western family has it: the walk goes on to every face, Segoe UI Symbol); the character in no face is U+1F970.* **If it fails** S1 (drawn as `.notdef`) or S2.
**Result 2026-12-24 (T2).** Windows: the three walks as above, each with its control half (the first family present and lacking the character), U+1F970 given none, U+1F600 drawn by Segoe UI Symbol. Portable (`tests/unit/tst_facelibrary.cpp`): Segoe UI lent the Thai face, Arial the merged one — U+10D0 goes down to Arial; with nothing in its list, on to every face (Malgun Gothic, lent the merged face); U+1F970 none, every one of the fifteen families asked once. **Planted** (2026-12-24): the walk taking a family's face without asking its `cmap` turned all three portable walks and all five Windows checks red. **Amended 2026-12-25 (I-03)**: on a machine without Meiryo (CI's runner) U+2714 is expected from Segoe UI Symbol; this machine still reads Meiryo.

**A-07 · A face that forbids embedding is absent** ✅ 2026-12-24
**Steps** `rawpage_tests "[8c-A-07]"`.
**Expect** A test face whose `fsType` is planted to 0x0002 (restricted) and one to 0x0200 (bitmap only) are not used; the next family is. **If it fails** S1 — a font embedded against its licence.
**Result 2026-12-24 (T2).** The merged test face lent as Segoe UI with `OS/2.fsType` planted in its bytes: 0x0002,
0x0200, 0x0100 and 0x0108 absent (`FaceAbsence::Forbidden`, no bytes handed out) and U+0101 drawn by Arial; 0x0000,
0x0004, 0x0008 and 0x0006 (restricted beside preview-and-print: the least restrictive wins) used. The rule is
`pdf/ops/OptimizeOps`' for an embedded subset, word for word. **Planted** (2026-12-24): the rule answering "permitted"
for every value turned every refused value's four checks red.

**A-08 · The Linux stand-in resolves the same table** ✅ 2026-12-25 — Windows 2026-12-24, Linux CI run 51706798157 on `3357cf1`
**Steps** `rawpage_tests "[8c-A-08]"` on Linux (CI) and on Windows.
**Expect** With `tests/fonts/`'s faces lent under the table's family names, every script resolves; `tests/fonts/README.md` names each face's source and OFL-1.1, and `make-test-fonts.py --check` says the files are what it makes. **If it fails** S2.
**Result 2026-12-24 (T2), Windows.** Every character of `samples.txt` (over 300) given a face; each of a script of its
own drawn by that script's FIRST family (the stand-in lends seven: `tests/support/TestFaces.h`); the README names all
seven `.ttf` files and the OFL; `--check` ok at T1. **Also held, the reader itself** (`[8c-faces]`): glyph ids equal to
fontTools' for both `cmap` formats; damaged and empty bytes no face; a family asked of its source once for its
coverage and once more for its bytes, an absence remembered — **planted**: nothing remembered turned every count red.
**Result 2026-12-25, Linux** (CI run 51706798157 on `3357cf1`, `Portable ASan + UBSan`): `unit.the stand-in resolves every script of the samples to its first family` green, with the rest of `[8c-A-08]`.

### 5.3 The shaper (T3)

**A-09 · Bidi to the standard** ✅ 2026-12-24
**Steps** `rawpage_tests "[8c-A-09]"`.
**Expect** Every case of Unicode's `BidiCharacterTest.txt` for the ICU version linked: resolved levels and visual order equal. **The control**: L2 reordering skipped — the case red on every right-to-left line. **If it fails** S1.
**Result 2026-12-24 (T3).** All **91,670** cases of the copy ICU 78.3 tests itself against (`tests/unicode/BidiCharacterTest.txt.gz`, its provenance `tests/unicode/README.md`; 81,810 of them with a right-to-left level): the paragraph level, every level and the display order equal — **one** case's levels excused under ICU's documented shortcut, exactly as ICU's own conformance test excuses it (`icu4c/source/test/intltest/bidiconf.cpp`, `checkLevels`): `a LRE b PDF ␠ 1 ␠ 2`, all even, is returned with every level the paragraph's (`b` 0, not 2), which reorders identically; excused only when the expected and the actual levels have the same direction bits, counted, and held under ten. **Planted**: L2 skipped — A-09's order red, and A-12's right-to-left paragraph red.

**A-10 · Runs break where script, level and face change** ✅ 2026-12-24
**Steps** `rawpage_tests "[8c-A-10]"`.
**Expect** Fixed strings — `Ali said: مرحبا`, `Цена: 25 €`, `क्षत्रिय (Kshatriya)`, `日本語とEnglish` — split into exactly the expected runs; digits, punctuation and combining marks in the run they sit in; `€` (WinAnsi) in Helvetica. *Corrected at T3: `日本語とEnglish` is `日本語のEnglish` — `tests/fonts/`' Japanese face holds `samples.txt`'s characters, and `と` is not one; `の` is. "Digits and punctuation in the run they sit in" holds for their SCRIPT (a Common character takes its neighbour's, a bracket its partner's); their FACE is D8c-1's — a Windows-1252 one is Helvetica wherever it sits, so `Цена: 25 €` is `Цена` in Segoe UI and `: 25 €` in Helvetica.* **If it fails** S2.
**Result 2026-12-24 (T3).** The four strings, plus `Price: 25 €` (one Helvetica run), `café` with U+0301 (the cluster `é` embedded: a mark never leaves its letter), `◌॑` (Segoe UI draws the circle and not the stress sign, so the cluster is Nirmala UI's), `ok 🥰` (U+1F970 its own uncovered run), each split exactly as expected; and in `שלום (א)` the Helvetica `(` at level 1 is drawn as `)` and its run's glyphs are in display order (UAX #9 L4). **Planted**: a cluster's face chosen by its first character alone stayed GREEN first — `café`'s `e` and mark are both in Segoe UI, so the case did not exercise the rule (convention 7); `◌॑` was added and the plant then went red. Helvetica decided by a cluster's first character — red (`café` one Helvetica run); the mirroring removed — red.

**A-11 · Shaping equals HarfBuzz's own** ✅ 2026-12-24
**Steps** `rawpage_tests "[8c-A-11]"`.
**Expect** For Arabic joining (`مرحبا`), a Devanagari conjunct (`क्ष`), Thai with marks (`น้ำ`) and pointed Hebrew (`שָׁלוֹם`) on `tests/fonts/`'s faces: glyph ids, advances and clusters equal those recorded from `hb-shape` over the same face (recorded once at T3, the tool's version written beside). **The control**: the run shaped LTR — Arabic's glyphs differ. **If it fails** S1.
**Result 2026-12-24 (T3).** Recorded by `tests/unicode/record-hb-shape.py` with **uharfbuzz 0.57.0, HarfBuzz 15.0.0** (RawPage links 14.3.1 through vcpkg), the same faces, direction and script and no language: for all four, every glyph id, cluster, advance and both offsets equal — six glyphs for `مرحبا` (a mark at an offset), one for `क्ष`, four for `น้ำ` in one cluster, seven for `שָׁלוֹם`. **Planted**: every run shaped LTR — A-11 red on ids, clusters, advances and offsets, and A-13's replay red on its cluster-order invariant.

**A-12 · Lines break where the script allows** ✅ 2026-12-24
**Steps** `rawpage_tests "[8c-A-12]"`.
**Expect** A Thai sentence wrapped at 60 pt breaks only at ICU's word boundaries, never inside a word; Latin at spaces and CJK between characters exactly as before (Stage 6's breaking cases unchanged); a right-to-left paragraph's lines each reordered on their own. **If it fails** S2.
**Result 2026-12-24 (T3).** Six Latin and CJK strings (leading and trailing spaces, a word wider than the line, quotes and dashes, CJK beside Latin) break into the same lines as Stage 6's `layoutTypedText`, and every all-Helvetica line is the same width to 1e-6 pt; `ภาษาไทยไม่มีการเว้นวรรคระหว่างคำ` wrapped at 60 pt (12 pt) makes at least three lines, each starting at a boundary of ICU's WORD iterator — another iterator than the breaker's — each in Leelawadee UI, and, the control, one line with no width; an Arabic paragraph holding Latin words, wrapped, has each line's runs in display order, its first logical run at the right end. **Deviation (D8c-4, amended)**: where a line may break is Stage 6's rule wherever Stage 6 could lay text out, and UAX #14 only inside Thai, Lao, Khmer and Myanmar — UAX #14 everywhere breaks after a hyphen and refuses a break before `。`, which would move lines Stage 6 laid out. **Planted**: ICU's breaks inside Thai removed — red (lines starting inside words).

**A-13 · The shaper fuzzed** ✅ 2026-12-25 — Windows ✅, CI's `portable-fuzz` ✅, the soak ✅
**Steps** CI's `portable-fuzz` and the soak; `ctest --preset gates -R fuzz_count`.
**Expect** `fuzz_text_shaper` builds and runs clean; the count assertion names **nine** targets and refuses eight (its control). **If it fails** S1 for a crash, S2 otherwise.
**Result 2026-12-24 (T3), Windows.** `gates.fuzz_count.nine_of_nine_with_a_helper` and `eight_of_nine_fails` green; `gates.fuzz_workflows.repository` reads nine targets, each run by `ci.yml` and `fuzz-soak.yml` (seeds `tests/unicode/shaper-seeds/`, `samples.txt`'s lines behind an option byte). The body's replay in `rawpage_tests "[8c-A-13]"` — the 15 seeds, 14 hostile strings (lone surrogates, runs of bidi controls, marks with no base, joiners between scripts) each four ways, a 4,096-unit paragraph of alternating directions and scripts, 400 seeded random inputs — green. **Planted**: each line's last run dropped — the body red, *"a line's runs end before its ink"*. **Result 2026-12-25, CI run 51706798157 on `3357cf1`** (`Portable libFuzzer`): `fuzz_text_shaper` built and ran clean, 48,857 runs in 61 s, beside the other eight targets, which were all clean too. No `ERROR: libFuzzer` and no sanitizer `SUMMARY` line in the job. **Result 2026-12-25, the soak, run 51769786312 on `0defc60`** (scheduled, the first over the shaper, read from its log the same day): `fuzz_text_shaper` *"Done 606341 runs in 601 second(s)"*, its slowest input 0 s, peak RSS 501 MB, *"no sanitizer line in fuzz_text_shaper's log"*, no watchdog line.

### 5.4 The embedded font (T4)

**A-14 · Each script drawn and read back** ✅ 2026-12-24
**Steps** `rawpage_render_tests "[8c-A-14]"`.
**Expect** A page written by `EmbeddedFontWriter` for each script's sample: PDFium's extracted text equals the sample in logical order; every glyph's box holds ink; no glyph is `.notdef` (its id 0 never written). **If it fails** S1.
**Result 2026-12-24 (T4).** The 14 lines of `samples.txt`, shaped over THIS machine's faces with no Helvetica — every character embedded, its spaces too — one page each, seven faces: the engine's characters equal each sample's (white space aside: the engine supplies its own), every glyph with an advance and a character that is not a space has ink, `<0000>` never written. **Found and fixed at T4**: `مرحبا بالعالم ع Ali said: مرحبا` read back as `مرحبا: Ali saidمرحبا بالعالم ع` — the engine extracts runs in the order they are drawn, so a line displayed out of its logical order is wrapped WHOLE in `/ActualText` (D8c-5, amended). **Planted**: one shown glyph dropped from the cut — the ink half red on four pages (the text still read back: `/ToUnicode` maps the code, which is why the case has an ink half); `/ToUnicode` emptied — every page's text red.

**A-15 · The font is what D8c-5 says** ✅ 2026-12-24
**Steps** `rawpage_render_tests "[8c-A-15]"`; `qpdf --check` on the written files.
**Expect** `Type0`, `/Identity-H`, `CIDFontType2`, `/CIDToGIDMap /Identity`, `/W` equal to the face's advances for the glyphs used, a six-letter subset tag, a `/ToUnicode` CMap; the `FontFile2` reads as an sfnt whose glyph count ends at the highest glyph kept; `qpdf --check` clean. **If it fails** S2.
**Result 2026-12-24 (T4).** For each of the seven faces A-14 writes: every field above; `/W` lists exactly the glyphs shown, each equal to the face's `hmtx` advance in thousandths of an em; `/Length1` the program's size; the program's glyph count ends at the highest glyph KEPT — the glyphs shown and the components of a composite among them, which HarfBuzz keeps and the case reads from `glyf` independently. `qpdf --check` (qpdf 11.9.1, the official Windows zip in the scratchpad, as CI's Ubuntu has) over the 394,940-byte file A-14 wrote: no syntax or stream encoding errors. **Planted**: the dropped glyph of A-17 — the glyph count red on all seven faces.

**A-16 · `/ActualText` where a glyph cannot carry its text** ✅ 2026-12-24
**Steps** `rawpage_render_tests "[8c-A-16]"`.
**Expect** A right-to-left run is wrapped WHOLE in a `/Span` with `/ActualText` holding its characters in logical order. A left-to-right run needs a span where a cluster is drawn by several glyphs, or a glyph's mapping an earlier use set otherwise: in a script written without spaces (Thai, Lao, Khmer, Myanmar) ONLY those clusters are wrapped, each in its own span, and the rest of the run is not; in any other script the whole run is. A one-to-one left-to-right run is not wrapped. *Amended 2026-12-27 (I-06): until then every left-to-right run that needed a span was wrapped whole.* **If it fails** S2.
**Result 2026-12-24 (T4).** `שלום` and `مرحبا` (right to left) and `น้ำ` (four glyphs, one cluster) each wrapped, their characters in logical order; `Привет` and `გამარჯობა` not. Added with D8c-5's amendment: `مرحبا Ali بالعالم`, a line displayed out of logical order, wrapped ONCE, whole, and none of its runs wrapped inside it.
**Result 2026-12-27 (I-06's fix, the rule by script as the user chose it).** ✅ `rawpage_render_tests "[8c-A-14],[8c-A-15],[8c-A-16],[8c-A-17]"`: 1036 assertions in 4 cases. Added: `ตาราง น้ำ` -- ONE span, `น้ำ`'s, `ตาราง`'s glyphs shown before it, and SARA AA's glyph (left with no mapping by `น้ำ` before it, half of SARA AM) mapped to า; M-01's `कृपया तालिका जाँचें` -- ONE span, the whole run; `a-b‐c` -- HYPHEN-MINUS and HYPHEN are one glyph in Segoe UI -- a span for the second's mapping, round the whole Latin run; all three read back by PDFium as typed (`8c-A-16-clusters.pdf`). **Planted, each red, then taken out**: every run wrapped whole -- the Thai line's three checks red; every run wrapped by cluster -- the Hindi and hyphen lines' red; and, on the first build (by cluster in every script), a use that fills an empty mapping wrapped -- two spans where one. **A-14 stayed GREEN under every plant**: PDFium reads every shape alike, which is why the suite missed I-06. **What it does not cover** (convention 19): Acrobat, whose search is what I-06 is about -- M-02's re-walks (§6). **On CI**, run 52046741868 on `f713867` (read 2026-12-27): the four cases green in the Windows job.

**A-17 · The subset holds exactly what is shown** ✅ 2026-12-24
**Steps** `rawpage_render_tests "[8c-A-17]"`.
**Expect** The glyphs in the program are those shown plus `.notdef`. **Planted**: one shown glyph dropped from the cut — A-14's read-back of that page red. *Corrected at T4: and the components a composite glyph among them draws with — a composite cut without its parts draws nothing, and HarfBuzz keeps them (Segoe UI: 28 such glyphs for A-14's samples, Nirmala UI 2).* **If it fails** S1.
**Result 2026-12-24 (T4).** For each of the seven faces: every glyph that draws anything in the cut is shown, `.notdef` or such a component, and every one of those that draws in the face draws in the cut. **Planted**: the highest shown glyph dropped — A-14 red (above) and A-17 red on all seven faces. *A-17's first form walked only to the cut's end, so a dropped HIGHEST glyph was past it and the plant turned it red on one face of seven; it walks every glyph shown since.*

### 5.5 One emitter, nothing changed (T5)

**A-18 · Every writer's output byte for byte as before** ✅ 2026-12-24
**Steps** `rawpage_render_tests "[8c-A-18]"`.
**Expect** Recorded BEFORE T5's change and compared after: the content streams and resources each of the five writers produces over its corpus fixtures (annotated, decorated, imposed, a comments summary, a comparison report) identical. **If it fails** S1 (D8c-1).
**Result 2026-12-24 (T5, T6).** 65 fixtures recorded from the code BEFORE T5 (`tests/render/typed-text-a18.txt`; two records taken in a row equal), each a whole written file's SHA-256 with its `/ID` blanked: every golden appearance case and each typed one again with CJK in it, a header and footer, Bates, a watermark plain and with CJK, an imposition's labels in English and Chinese, the comments summary in its four layouts and a hand-made sheet in two languages, the contents page plain and in Korean. Equal after T5, and after T6 — which leaves Embedded mode Stage 6's when no faces are lent (D8c-4 (g)), as here. Through **eight emitters in five files, not five writers** (D8c-5's file row). The comparison report is reached as a report sheet, not through `planComparisonReport` (convention 19, at the case). **Planted, each red for its reason**: the ByFace order ignored (2 fixtures), a run's width not advanced (5), the first-use order reversed (6), a report's fill dropped (6), `Tf` written only for a line's first run (7). A `Select` option T5 had first given the emitter was **removed**: its plant stayed GREEN, because a layout starts a run only where the face changes.
**Re-recorded 2026-12-25 for I-04's fix -- six of the 65, and only by the change it makes.** `appearance/freetext-box`, `callout-diamond` and `typewriter`, each with and without CJK, moved 5 or 6 bytes: their dictionaries now hold `/C` only for a fill and the line colour as `/DA`'s stroke colour. **Shown before re-recording**: each new file dumped (`RAWPAGE_A18_DUMP`), the old form put back by hand -- `/C` the line colour, the fill as `/IC`, the stroke colour taken out of `/DA`, the cross-reference offsets after it and `startxref` moved by the difference -- and all six hashed EQUAL to their old records, so nothing else in them moved, their appearance streams included; the other 59 hashed equal as they stood. Re-recorded with `RAWPAGE_A18_RECORD`: `git diff` six lines, the case green.

**A-19 · Nothing before 8c moved** ✅ 2026-12-25
**Steps** The whole suite on both presets; the golden suite; `python corpus/make-corpus.py --verify`.
**Expect** Every prior case present by name and green; every golden baseline unchanged; the corpus byte-identical. **If it fails** S1.
**Reading 2026-12-24 (T6), not yet the result.** `x64-release` whole, 2766/2767 (869 s), six named skips: the one red the Stage 6 case D8c-8 changed (A-22's amendment), its binary re-run 167/167 after. `rawpage.exe` was NOT relinked — a window of it was open — so a case launching the product ran T4's; relinked 2026-12-25 and those cases re-run green (A-03). The golden suite is in that run, green. The `x64-debug` half and `make-corpus.py --verify` are T9's.
**Result 2026-12-25 (T9).** Both presets whole on T7 and T8's tree: `x64-release` 2773/2773 (780 s) and **`x64-debug` 2773/2773 (1,365 s)**, the six named skips in each, no compiler warning in the debug build (incremental, so not a warning census). **By name**: every Catch2 case name in `tests/` at `f6a3d10`, the tree before Stage 8c's first commit, still in the tree — 2,552 then, 2,583 now, none gone; every name of Stage 7's sign-off (`tests/baselines/stage7-signoff-test-names.txt`) registered but Stage 8 T15's known rename (`platform.census: … six of eighteen` now `… eight of eighteen`). The goldens and the corpus: A-36. **Amended, and noted in their own guides**: Stage 6 guide A-56's composition case (`tst_typedink.cpp`, at T6) and Stage 8 guide A-94/A-96's window case (`tst_summaryproduct.cpp`, at T8).

### 5.6 Typed comments (T6)

**A-20 · A comment in each script** ✅ 2026-12-24
**Steps** `rawpage_render_tests "[8c-A-20]"`.
**Expect** A text box, a callout, a typewriter and a dynamic stamp whose author is `Зоя Мюллер`, each in each script: the appearance drawn (ink in every glyph box) and its text extracted equal to the comment's `/Contents`. **If it fails** S1.
**Result 2026-12-24 (T6).** `tests/render/tst_typedcomments.cpp`, this machine's faces lent as the composition root lends them: the 14 lines of `samples.txt` as a box, a callout and a typewriter, and each as a dynamic stamp's last line under `Зоя Мюллер`'s name — each appearance drawn onto a page as a form, mapped onto its rectangle as ISO 32000-1 12.5.5 maps it (PDFium extracts no annotation's text); the engine's text equal to the comment's (white space aside), 936 glyph boxes each with ink, no predefined collection written. Not covered (convention 19, at the case): how a reader shows an annotation's appearance rather than a page's form. **Planted**: a line drawn out of its order not wrapped in `/ActualText` — red on the right-to-left samples' text.

**A-21 · A mixed line keeps Latin in Helvetica and orders the rest** ✅ 2026-12-24
**Steps** `rawpage_render_tests "[8c-A-21]"`.
**Expect** `Ali said: مرحبا`: `Ali said: ` in `/Helv`, not embedded; the Arabic in the embedded face; its glyphs' x positions decreasing in logical order. **If it fails** S1.
**Result 2026-12-24 (T6).** `/Helv 14 Tf` and `<416C6920736169643A20> Tj`, then `/RPSegoeUI 14 Tf` and a `TJ` array; one Helvetica with no descriptor, one Type0 over Segoe UI; the Arabic run's glyphs in drawing order have DEcreasing clusters (the same statement as x decreasing in logical order); the engine's text equal.

**A-22 · Chinese, Japanese and Korean embedded** (Q2) ✅ 2026-12-24
**Steps** `rawpage_render_tests "[8c-A-22]"`; Stage 6's typed-text cases.
**Expect** No predefined CJK collection written by a new appearance; kana drawn in the Japanese face, Hangul in Korean, an ideograph in the language rule's face (D6-34 kept); **each Stage 6 case amended for Q2 listed here by name** with what changed. **If it fails** S2.
**Result 2026-12-24 (T6).** Engine half (`[8c-A-22]`, render): `漢字` in YaHei, JhengHei, Yu Gothic or Malgun Gothic by the person's language; `かな` Yu Gothic under Simplified, `한글` Malgun Gothic under Traditional, `日本語のテキスト` all Yu Gothic; none writes a predefined collection; each read back. File half (`[8c-A-22]`, unit, `tests/fonts`' faces): `/DA` names `RPMicrosoftJhengHei`, `RPMicrosoftYaHei`, `RPYuGothic`, `RPMalgunGothic`; the language read back from the family; every non-Helvetica font a Type0 over a CIDFontType2 with `FontFile2` and `ToUnicode`. **Stage 6 cases amended — ONE**, by D8c-8 rather than Q2: `ui.composition.a character no face can show is refused as it is typed and named` (`tests/composition/tst_typedink.cpp`), whose Omega the product now draws (Segoe UI) — it types U+1F970 for the refusal and keeps Omega in the text; its CJK half unchanged and now embedded. Its helper `type()` sends a surrogate pair as one key, as Qt's Windows plugin does, and its refusals outlive the product (a failed `REQUIRE` had segfaulted in teardown). **Every other Stage 6 case stands unamended**: with no faces lent, Embedded is Stage 6's (D8c-4 (g)) — which means their CJK cases now cover the path a host lending no faces takes, and the product's is this case's (convention 19, written at `tst_annotfreetext.cpp`'s A-56 case). **Planted**: Embedded treated as Standard — red in every T6 case; `/DA` naming Stage 6's resource — red here and in A-26.

**A-23 · The refusal is narrowed, not gone** ✅ 2026-12-24
**Steps** `rawpage_ui_tests "[8c-A-23]"`; `rawpage_tests "[8c-A-23]"`.
**Expect** The comment editor accepts Cyrillic, Arabic, Devanagari and Thai typed, pasted and committed by an input method; **the control** U+1F970 still refused by name in all three ways (U+1F600 is drawn: Segoe UI Symbol has it, measured at T2). **If it fails** S2.
**Result 2026-12-24 (T6).** UI half (`tests/ui/tst_annottools.cpp`, `tests/fonts`' faces lent): each script's first letter typed, the next two committed, the rest pasted — all in, none refused; U+1F970 refused by each way, three refusals, the text unchanged. Unit half: the four scripts and CJK pass `firstRefusedCharacter` and `fittedFreeText`; U+1F970 refused by key and named in a box and in a dynamic stamp's author, which `Зоя Мюллер` passes. Through the product (`tst_typedink`, A-22's amendment): Omega drawn, U+1F970 refused. Not covered: Windows' own input methods and clipboard. **Planted**: the editor judging by Stage 6's rule — red.

**A-24 · Undo, redo, recovery and the round trip** ✅ 2026-12-24
**Steps** `rawpage_tests "[8c-A-24]"`; the reversibility and round-trip suites.
**Expect** A Cyrillic comment added, undone, redone and replayed from the recovery journal draws the same appearance (its text and glyph count); saved and reopened, read back equal. **If it fails** S1.
**Result 2026-12-24 (T6).** `Привет, мир — комментарий в рамке`: the appearance's `TJ` glyphs equal the shaper's (at least the 26 letters), in `RPSegoeUI`; the revision composed after undo equal to before the add, after redo equal to after it, and replayed from the recovery journal into a fresh copy equal again (SHA-256); saved and read back, `/Contents` and `/DA` equal, the font a Type0. The reversibility and round-trip suites green in the whole run.

**A-25 · The cost of a keystroke** ✅ 2026-12-24
**Steps** `bench_pipeline --stage8c`, alone, to a file.
**Expect** §3.1's bound in each script; the control column read first. **If it fails** S3.
**Result 2026-12-24 (T6), `bench_pipeline --stage8c` alone, to a file (phase 10, new).** Control 0.022 ms p95; every script inside — Latin to Thai 0.51–0.87 ms, Chinese, Japanese, Korean and CJK punctuation 1.51–2.07 ms (Traditional the most). **Found and fixed before it was graded**: the first reading had Traditional Chinese at 20.6 and Japanese at 25.4 ms p95, OUTSIDE. The fitting was under 0.4 ms everywhere; a probe in `EmbeddedFont::write` found compressing the cut face 12 ms of Japanese's cost — Yu Gothic cut to 25 glyphs was 313 KB, its `cmap` kept whole for Stage 8's optimizer — and the rest copying the 20 MB face and its `glyf` table per appearance. The cut now keeps outlines and metrics only, the face is read in place (D8c-5 (f), (g)). §3.2 (not graded), stream bytes per 200-character comment: 613 in the control, 8,630 (Armenian) to 18,013 (Traditional Chinese, the largest).

**A-26 · An old appearance is left alone** ✅ 2026-12-24
**Steps** `rawpage_render_tests "[8c-A-26]"`.
**Expect** `corpus/annotations/` files with CJK typed comments opened, a different page rotated and saved: the comments' appearance streams byte-identical (D8c-2); the comment edited: regenerated, embedded. **If it fails** S1.
**Result 2026-12-24 (T6).** **No corpus file holds a typed CJK comment, and `corpus/annotations/` does not exist**: the case writes one from Stage 6's own pieces — a free text in STSong-Light and Helvetica, not embedded, its `/DA` `/STSong` — on the first of two pages. The second page turned and saved: the file before is a byte-for-byte prefix of the file after, and what the save appended holds neither the annotation nor its form. Edited and saved: the appended revision holds the free text, `FontFile2`, `Identity-H` and `RPMicrosoftYaHei`, and no `STSong` (D8c-7 as amended). The edit half is the untouched half's positive control: the same reader sees a rewrite. **Planted**: Embedded as Standard, and `/DA` kept on Stage 6's resource — both red.

### 5.7 Drawn text (T7)

**A-27 · Headers, footers and Bates in every script** ✅ 2026-12-25
**Steps** `rawpage_render_tests "[8c-A-27]"`.
**Expect** A header in Cyrillic, a footer in Arabic, a Bates prefix in Devanagari on all pages of a ten-page file: each page draws and extracts them; **one font object per face** for the whole operation (D8c-6). **If it fails** S1 or S2.
**Result 2026-12-25 (T7), `tst_decorationengine.cpp`, this machine's faces lent (`tests/render/WindowsFaces.h`): 127 assertions.** **The corpus has no ten-page file**: `assembly/refs-none.pdf`'s twelve pages, with page labels appended in-test (`Введение-1` … `Введение-6`, `Глава-1` … `Глава-6`) and the header `<<label>> — Отчёт`. Every page extracts its header, its footer `صفحة <<page>> من <<count>>` in logical order and its Bates number `मामला-000001` …; the first page's bands differ from the page undecorated; two decorations, every font name in each ONE object across the twelve pages, two of them embedded Type0 / Identity-H. **Why the labels**: a page number is drawn in Helvetica (D8c-1), so a header whose script text is the same on every page has one subset written once by its digest whoever writes it — the planted writer-per-page stayed GREEN on `Глава <<page>>` and is red on the labels (`/RPSegoeUI` two objects). **Planted, red**: a writer per page; the header laid out in Stage 6's faces (with A-29).

**A-28 · Watermark, table of contents, imposition label** ✅ 2026-12-25
**Steps** `rawpage_render_tests "[8c-A-28]"`.
**Expect** A Thai watermark, a table-of-contents page of Greek bookmark titles, an imposition label in Hebrew: drawn and read back. **If it fails** S1.
**Result 2026-12-25 (T7): 51 assertions.** `ฉบับร่าง ห้ามเผยแพร่` on `text-letter.pdf` extracted from every page, an embedded face in the file; `refs-every-kind.pdf`'s contents page headed `Περιεχόμενα`, three entries retitled in Greek, each extracted from the inserted page; `odd-count-9.pdf` imposed with `גיליון %1 מתוך %2`, every side's label extracted in logical order, one embedded face for all of them. **What it does not grade**: one object per face for the label — every label's Hebrew is the same letters, so it holds by digest too; A-27 grades the writer. **Planted, red**: the labels laid out in Stage 6's faces (`error.edit.typedCharacterRefused`, U+05D2).

**A-29 · Removing a decoration removes its fonts' use** ✅ 2026-12-25
**Steps** `rawpage_render_tests "[8c-A-29]"`.
**Expect** Removing the header leaves no page referencing its font; Save As's rewrite does not carry the font object. **If it fails** S3.
**Result 2026-12-25 (T7): 53 assertions.** A Cyrillic header on `refs-none.pdf`, saved: its embedded font objects reached from the trailer (the control, convention 22). Removed and saved: no decoration form left, none of those objects reached from the trailer, the font still in the file's bytes (an incremental save appends). Save As: neither `/FontFile2` nor `SegoeUI` in the rewrite.

### 5.8 The summary and the report (T8)

**A-30 · A multilingual review summarized as written** ✅ 2026-12-25
**Steps** `rawpage_render_tests "[8c-A-30]"`.
**Expect** `export/comments-many.pdf`'s summary, in all four layouts: its Cyrillic comment drawn and extracted as written; **no `‹U+` anywhere and no code-point count** on the first sheet; **the control**, a comment holding U+1F970 — drawn as `‹U+1F970›` and counted (U+1F600 is drawn: Segoe UI Symbol has it, measured at T2). **If it fails** S1.
**Result 2026-12-25 (T8), `tst_summaryreport.cpp`: 207 assertions.** Every layout: nothing replaced, no `‹U+` on any sheet, no count on the first; `Проверено: см. раздел 4` extracted as written in the three that list text (*Pages numbered* lists none). The control, the first comment's text set to `Smile 😀 and 🥰 end` before the plan: one replaced, extracted as `Smile 😀 and ‹U+1F970› end`, the first sheet saying `1 characters shown as code points`. **Amended with it**: Stage 8 guide A-94's window case (`tst_summaryproduct.cpp`), which counted 17 code points with the product lending its faces — now none, and nothing told. The render cases of Stage 8 (A-94, A-96) lend no faces and still read Stage 8's code points (D8c-4 (g)). **Planted, red**: the summary judging by Stage 6's faces.

**A-31 · A comparison report in other scripts** ✅ 2026-12-25
**Steps** `rawpage_render_tests "[8c-A-31]"`.
**Expect** Two versions differing in Greek and Arabic words: the report's sheets draw and extract the changed words. **If it fails** S1.
**Result 2026-12-25 (T8), `tst_comparisonreport.cpp`: 52 assertions.** **`corpus/compare/` holds no pair in these scripts**: `base.pdf` and `word-replaced.pdf` compared, and the difference's words set to `Η πρόταση άλλαξε` and `تم تغيير الجملة` before the plan — the comparer reading Greek or Arabic pages is not covered (convention 19). With no face lent the plan replaces them (the control); lent, nothing replaced, both extracted from the summary sheet as written, no `‹U+`. **Planted, red**: `reportLines` joining a shaped line's runs (display order — the Arabic read backwards); the report judging by Stage 6's faces.

**A-32 · The CSV is unchanged** ✅ 2026-12-25
**Steps** Stage 8's summary CSV cases.
**Expect** Byte-identical to before for the same comments. **If it fails** S2.
**Result 2026-12-25 (T8).** Stage 8 guide A-97 green unchanged in the whole suite, and `[8c-A-32]` (`tst_summaryreport.cpp`, 14 assertions): `comments-many.pdf`'s CSV the same bytes with this machine's faces lent as without, the Cyrillic in it, and, lent, the summary drawing it (convention 7).

### 5.9 The whole stage (T9)

**A-33 · Both presets, whole** ✅ 2026-12-25 — every target, every prior case by name, the gates preset.
**Result 2026-12-25 (T9).** `x64-release` 2773/2773 (780 s), `x64-debug` 2773/2773 (1,365 s), six named skips in each (`platform.powersession`, the CF_HTML copy, the arranged window, the presentation moved, the real recording, the second process's paste); `gates` 176/176; `checks` clean — layer-lint 1,084 files, `license-audit` clean over 23 components with ICU's `Unicode-3.0`, i18n-lint, mutation-lint 45 commands. Every prior case by name, and the two amendments: A-19. The `bench.*` rows re-run on release after T9's bench change, 10/10.
**A-34 · Linux** ✅ 2026-12-25 — `portable-asan` with every `[8c]` portable case; `portable-fuzz` and the soak on nine targets, read from their logs; this machine cannot run either.
**Result 2026-12-25, CI run 51706798157 on `3357cf1`** (the fix of I-02 and I-03): `portable-asan` 1525/1525, every `[8c]` portable case green (A-04); `portable-fuzz` nine targets for about 61 s each, all clean: lexer 114,968 runs, parser 98,727, roundtrip 3,085, text 6,343, annot 6,375, assembly 3,796, content 10,377, rewrite 304 (67 s), shaper 48,857. **Result 2026-12-25, the soak, run 51769786312 on `0defc60`** (scheduled, the first over Stage 8c, read from its log the same day): **nine targets clean at 600 s** -- lexer 2,713,078 runs, parser 1,124,467, roundtrip 20,035, text 33,037, annot 17,420, assembly 44,835, content 77,080, rewrite 3,698, shaper 606,341; every target's slowest input 0 s, the largest peak RSS 1,169 MB (annot); each step *"no sanitizer line in … log"*, no watchdog line and no `stacks.txt` (Stage 8 guide I-31), no configure retry (Stage 7 guide I-19). CI run 51740559102 on the same commit: `portable-asan` 1526/1526, `portable-fuzz` nine targets clean.
**A-35 · The size census** ✅ 2026-12-25 — §3.2's figures recorded.
**Result 2026-12-25 (T9), `bench_pipeline --stage8c` alone, to a file** (phase 10, its decoration half added at T9; the control 0.022 ms p95 as at T6, so the same speed; every script inside §3.1 again, 0.47–2.13 ms p95). **Per comment** of 200 characters, the appearance's streams with its embedded programs: 613 bytes in the control (Helvetica), 8,630 (Armenian) to **18,013 (Traditional Chinese, the largest)**. **Per decorated page**, a 30-character header on all twelve pages of `assembly/refs-none.pdf`, applied by the shipped command and saved by the shipped coordinator, what the save appends: 18,890 bytes in the control (1,574 a page); every other script 27,044 (Latin, +8,154) to **39,118 (Traditional Chinese, the largest: +20,228 over the control, 3,260 a page)** — Greek +13,932, Cyrillic +11,567, Arabic +11,733, Hebrew +12,441, Devanagari +12,442, Thai +15,520, Japanese +15,100, Korean +12,422. The face's share is one object for the twelve pages (D8c-6), so it falls per page as the pages grow. Not graded.
**A-36 · The corpus and the goldens** ✅ 2026-12-25 — `make-corpus.py --verify` byte-identical; the golden suite unchanged.
**Result 2026-12-25 (T9).** `python corpus/make-corpus.py --verify`: *356 files regenerate byte-identically*; `--check-provenance` 220 rows. `git diff f6a3d10 -- golden/ corpus/` (the tree before Stage 8c's first commit): empty — no baseline and no corpus file changed. The golden suite's 17 cases green in T7 and T8's whole `x64-release` run, against the same baselines. What that green claims is `golden/README.md`'s: the product rasterizes our own generated corpus the same way it did at capture.

### 5.10 From the walks

**A-37 · Free text's colours as Acrobat reads them (I-04)** ✅ 2026-12-25
**Steps** `rawpage_tests "[8c-A-37]"`; with A-26 of Stage 6's guide and every `[fdf]`, `[exchange]`, `[annotops]` and `[annotfreetext]` case.
**Expect** A text box, a filled box, a callout and a typewriter, saved: `/C` only for the fill, never `/IC`, the line colour as `/DA`'s stroke colour and the text's still its fill colour; each read back with the model's line colour, fill and `/DA`. Acrobat's own form (`0 G 0 0 0 rg … /Helv 12 Tf`, `/C` its fill) read as Acrobat means it. **The control**: a comment written before, with no stroke colour in `/DA`, keeps `/C` as its line colour and no fill. An edit of one written before rewrites it in Acrobat's form (its stale `/C` gone), and an edit that changes nothing leaves it as it was (D6-5). XFDF's `color` the fill too, read back whole. **If it fails** S2.
**Result 2026-12-25.** 78 assertions green. **Planted**, each alone, `rawpage_tests` rebuilt between them: P1, the writer keeping `/C` as the line colour -- RED, 9 failures from *`CHECK_FALSE( d.has("C") )`*; P2, the reader not mapping the file form back -- RED, 9, *`back->color == a->color`*; P3, a `/DA` with no stroke colour read as the new form -- RED, 4, the control's *`asRead.color == before.color`*; P4, an edit leaving the colour keys it did not change -- RED, 2, *`CHECK_FALSE( edited.has("C") )`*. Restored, rebuilt. **Whole `x64-release` at the fix: 2773/2774**, six named skips; the one red A-18, six recordings moved by exactly this change, shown so and re-recorded (§5.5), then green; `checks` clean. **Amended, in its own guide**: Stage 6 guide A-26's recolour half, for free text only. **What it does NOT cover** (convention 19): Acrobat. Whether it draws what these keys say is M-01 step 3's re-walk.

---

## 6. Manual verification — you run this

Four cases, each on copies in `tests\manual\<case>\`, each asking for a judgement no assertion makes. Walk each when
its task is done.

**M-01 · Comments in other readers** ✅ signed off by the user 2026-12-25
- **Goal** Whether what RawPage writes is drawn the same everywhere — and survives a reader that redraws it.
- **Pre** T6. P-2. A copy of `text-a4.pdf` in `tests\manual\M-01`.
- **Steps**
  1. In RawPage add a text box, a callout and a typewriter comment in each of: Russian, Greek, Hebrew, Arabic, Hindi, Thai, Chinese, Japanese, Korean — and one line mixing English and Arabic. Save.
  2. Open the file in Acrobat, Firefox and SumatraPDF; compare each comment with RawPage.
  3. In Acrobat, edit one comment's text (a letter added) and save; reopen in RawPage.
- **Expect** Every comment drawn the same in all four, Arabic joined and right to left, Hindi's conjuncts formed, Thai's marks placed; after Acrobat's edit the comment still draws in its script (D8c-7).
- **If it fails** Note the reader, the script and the comment; a letter wrong or missing is S1, Acrobat's redraw losing the script is S2 (plan §12's risk).
- **First walk, 2026-12-25 -- steps 2 and 3 walked, step 3 FAILED, not signed off.** **Step 1 was generated, not placed by hand**, at the user's request: the 28 comments (nine scripts × text box, callout and typewriter, and one text box mixing English and Arabic, the lines of `tests\manual\M-01\samples.txt`) were built as `AnnotationOverlay::addFreeText` builds them -- the tools' defaults, a 180-point box, fitted -- one `AddAnnotationCommand` each, with this machine's faces lent, and saved incrementally through `SaveCoordinator`, by a temporary case in `rawpage_render_tests` that was removed after one run. What that leaves unwalked is the tools' gestures by hand. The file: 28 `FreeText`s, each script in an embedded subset with a `/ToUnicode` (Segoe UI, Nirmala UI, Leelawadee UI, Microsoft YaHei, Yu Gothic, Malgun Gothic); the corpus file's bytes its prefix; qpdf 11.9.1 *no syntax or stream encoding errors*. **Step 2, the user: every comment passed in Acrobat, Firefox and SumatraPDF.** **Step 3: FAILED, I-04 (§8).** The user added a Chinese character (測) inside the Arabic text box in Acrobat; the box turned solid black at once, and stayed black after the save and in RawPage.
- **Re-walk of step 3, 2026-12-25, on a file written by I-04's fix -- not signed off, I-05 (§8).** The same 28 comments generated again the same way into a fresh copy (no `FreeText` holds `/C` or `/IC`; qpdf clean). The user added 測 inside the Arabic text box in Acrobat and saved (`tests\manual\M-01\text-a4-rewalk.pdf`). **The box is not black**: Acrobat's new appearance strokes the border (`0 G ... re S`) and fills nothing, and its `/C` is absent. **The Arabic letters kept their script**, joined, but in an Arial subset Acrobat embedded, not the Segoe UI RawPage wrote. **The 測 is drawn as glyph 0** (`<0000>`, `.notdef`), as a placeholder, in Acrobat and in RawPage alike; the user saw it drawn correctly while typing, and again when editing the text once more. What the file shows Acrobat did: it wrote `/DS` (`font: Helvetica,sans-serif 12.0pt`) and `/RC` naming Helvetica, and a `/DA` of `... /Helv 12 Tf`, so it did not resolve the face RawPage's `/DA` names (`/RPSegoeUI`, which is in the appearance's resources and deliberately not in `/AcroForm /DR`, D8c-7), took Helvetica, drew it in Arial, and wrote no fallback for a letter Arial lacks. RawPage draws that appearance as Acrobat wrote it, because it draws an appearance it did not write as it stands (Stage 6's D6-5); RawPage's own edit redraws the box with its own faces. **Acrobat also wrote `/DS` and `/RC` into every other free text in the file**, none of whose appearances it changed. **The user's control, the same day**: Acrobat's own text box, the same text typed, draws the same placeholder -- I-05 closed as Acrobat's behaviour; I-04 closed by the user. **Step 3's expectation, the comment still drawn in its script, held. M-01 SIGNED OFF by the user, 2026-12-25.**

**M-02 · Copying text back out** ✅ signed off by the user 2026-12-25, its copying half not walked
- **Goal** Whether the text can be found and copied in other readers (`/ToUnicode`, `/ActualText`).
- **Pre** M-01's file.
- **Steps** In each reader, search for one word of each script, and copy each comment's appearance text (where the reader allows selecting it) into Notepad.
- **Expect** Each word found; each paste equal to what was typed, in logical order.
- **If it fails** Note the reader and the script; S2.
- **First walk, 2026-12-25 -- searching walked, copying NOT walked (the user's choice). SIGNED OFF by the user the same day, with I-06 at S3 and the copying half unwalked.** **Material** (`tests\manual\M-02\`): `comments.pdf`, M-01's file as RawPage wrote it; **`flattened.pdf`, the same with its 28 comments flattened** through `FlattenContentCommand` with the dialog's defaults (28 baked, saved incrementally; a temporary case in `rawpage_render_tests`, removed after one run) -- **added to the case**, because a reader searches a comment by its `/Contents`, if at all, and selects none of its drawn text, so only page text puts `/ToUnicode` and `/ActualText` to a reader; and **`control.pdf`, a control**: the same lines printed to PDF by Microsoft Edge (Skia/PDF m159, which also writes `/ActualText`). In `flattened.pdf` every Hebrew, Arabic and Thai line, and each Hindi run whose glyphs cannot carry their text, is in an `/ActualText` holding the typed text in logical order (D8c-5); four Hindi glyphs have no `/ToUnicode` entry by that rule. **`comments.pdf`**: Firefox and SumatraPDF found nothing, the Latin control included -- they do not search comments; Acrobat (*Include Comments*) found every comment by its text, and most a second time, apparently in its appearance, but not Hebrew, Arabic or Thai. **`flattened.pdf`, hits of those expected** (Latin, Russian, Greek, Chinese, Japanese, Korean found in full by all three):

  | Script | Acrobat | Firefox | SumatraPDF | Edge's control: Acrobat / Firefox / SumatraPDF, of 1 (Arabic 2) |
  |---|---|---|---|---|
  | Hebrew | 1 of 3 | 3 of 3 | **0 of 3** | 0 / 0 / **1** |
  | Arabic | 4 of 4 | 4 of 4 | 0 of 4 | 0 / 0 / 0 (its `/ToUnicode` gives presentation forms) |
  | Hindi | 3 of 3 | 0 of 3 | 0 of 3 | 1 / 0 / 0 |
  | Thai | **0 of 3** | 3 of 3 | 3 of 3 | **1 / 1 / 1** (read again with the word spelled right) |

  **Read against the control, RawPage's file is found as often as Edge's or more in every reader and script read, but one: SumatraPDF finds Edge's Hebrew and not RawPage's.** Edge marks its right-to-left runs `/ReversedChars` (ISO 32000-1 14.8.2.3.3) and RawPage writes `/ActualText` alone. The other misses are each reader's with Edge's file too: Firefox and SumatraPDF read no `/ActualText` for Hindi, Acrobat finds Hebrew poorly in both. **And Acrobat finds Edge's Thai and not RawPage's** -- I-06 (§8), lowered to S3 by the user; its cause, found 2026-12-27, RawPage's one `/ActualText` round the whole Thai line; fixed 2026-12-27 and closed by the user on this case's re-walk 2, below. **Copying out (the case's second half) not walked, the user's choice**: no paste was compared with what was typed.
  **A probe, the same day** (`flattened-probe.pdf`: `flattened.pdf` edited by hand, its drawing untouched, pypdf's text of every page equal): (1) each wholly Hebrew or Arabic `/ActualText` run, eight, wrapped in `/ReversedChars`; (2) the Thai line's one whole-line `/ActualText` split as Edge writes it, around its three clusters of several glyphs (รุ, ที่, น้) only. Hits, Hebrew / Arabic / Thai: **Acrobat 0 / 0 / 0 -- void, read 2026-12-27: this file keeps `flattened.pdf`'s `/ID`, for which Acrobat answers otherwise (I-06, §8) -- Firefox 0 / 0 / 3, SumatraPDF 3 / 3 / 3** (Arabic's fourth is the mixed line, left unwrapped). **`/ReversedChars` is out**: SumatraPDF gains every right-to-left run and Firefox loses every one (Acrobat's loss is void) -- the split Edge's control showed for Hebrew -- so SumatraPDF's misses are recorded as its own, and RawPage keeps the readers that read `/ActualText`. *Splitting Thai's `/ActualText` changes nothing in Acrobat* was read here, and is void with the count it rests on: the split, read again on a new `/ID`, finds all three (`probe-thai-by.pdf`, I-06). Read then as pointing elsewhere: Edge drew its Thai in Tahoma and RawPage in Leelawadee UI, and `control-thai.pdf` (Edge, the Thai line in Leelawadee UI) is the next control. **Acrobat finds it (1 of 1)**: the face is not the cause, and Acrobat's Thai miss is RawPage's -- **I-06 (§8)**.
- **Re-walks for I-06, 2026-12-27.** **Re-walk 1, on the fix's first build (a span per cluster in every left-to-right run)**: M-01's Thai and Hindi lines (`rewalk-lines.txt`) typed afresh in two text boxes on a blank page with its own `/ID` (`rewalk-blank.pdf`, `make_rewalk.py`), flattened and saved over it. *(The flatten first refused, `error.flatten.nothing`: its dialog opened on `documents/flattenTargets` = fields, left by an earlier walk, and the page has no field -- as built, Stage 8 guide A-140.)* **ตาราง: Acrobat 1**, Firefox 1, SumatraPDF 1. **तालिका: Acrobat 0**, Firefox 1, SumatraPDF 0. Acrobat found กรุณา and หน้า too (1 each), Thai words holding a span of their own. **Controls the same day, तालिका**: Edge's `control.pdf`, whose Hindi is wrapped cluster by cluster as the build wrote it -- Acrobat 0, Firefox 1, SumatraPDF 0; `flattened.pdf` (the run wrapped whole) Acrobat 3. So Acrobat finds Thai wrapped by cluster and not whole, and Hindi whole and not by cluster -- **the user chose the span BY SCRIPT** (D8c-5 (h), I-06). `rewalk-flattened.pdf`, written by Save As at 08:18 after the flatten had been saved into `rewalk-blank.pdf` at 08:17, holds the comments UNFLATTENED -- the flatten apparently undone before it; a headless replay of add, save, flatten, save, Save As keeps the flatten -- so its counts are not the case's. Seen opening it: Acrobat's *Cannot extract the embedded font 'SWKOKD+LeelawadeeUI'*; for re-walk 2's flattened page Acrobat did not say it (the user, 2026-12-27), so it came with the comments left in that file. **Re-walk 2, on the build by script, walked by the user the same day**: the same two lines typed into `rewalk2-thai-hindi.pdf` (`make_rewalk.py`, its own `/ID`), flattened and saved over it -- read back: no comment left, the Thai line's spans its three clusters (รุ, ที่, น้), the Hindi line's its six WORDS, since the product's layout ends a run at each space. **ตาราง: Acrobat 1, Firefox 1, SumatraPDF 1. तालिका: Acrobat 1, Firefox 1, SumatraPDF 0.** Acrobat marks only the Hindi word's first glyph as found -- the span gives its text and not which glyph draws which letter, as Edge's tagged probe `control-thai-t.pdf` showed for Thai. **Against the first walk's `flattened.pdf`**: Thai gained in Acrobat (0 of 3 then) and lost nowhere; Hindi as found then in Acrobat and SumatraPDF, and found now by Firefox (0 then -- which Hindi word the first walk searched is not recorded).

**M-03 · Typing in the comment box** ✅ signed off by the user 2026-12-25
- **Goal** Whether typing other scripts in RawPage feels right — caret, selection, input methods, line breaks.
- **Pre** T6. Windows' input methods for Arabic, Hindi and Thai added (Settings → Time & language → Language), or paste from a file of yours (P-4).
- **Steps** In a text box: type Arabic, move the caret with arrow keys, select a word, delete; type Hindi with the input method; paste a long Thai paragraph into a narrow box; type your own Chinese text.
- **Expect** The caret and selection behave as in Notepad; the box's lines break between Thai words; what is committed draws as it showed while typing.
- **If it fails** Note the script and the step; S2.
- **First walk, 2026-12-25 -- walked and SIGNED OFF by the user the same day.** **Material** (`tests\manual\M-03\`): a fresh `text-a4.pdf`; `paste.txt`, the Arabic and Hindi lines and a Thai paragraph for pasting (P-4: this machine has English and Chinese (Traditional) input only), the paragraph segmented by hand into words -- checked against the product's own line breaker (`TextShaper`, a temporary case in `rawpage_render_tests`, removed after one run) at eight widths from 4 to 12 ems, every line it made ending at a hand boundary; below a word's width it breaks inside that word, the fallback. **The user: the caret and selection behave as in Notepad in Arabic; Hindi forms as typed and Backspace removes a keystroke's worth; the Chinese input method's candidates sit at the caret; every box, committed, draws as it showed while typing.** **Read back from the saved file** (two incremental saves): five `FreeText`s, each in its embedded face (Segoe UI, Nirmala UI, Leelawadee UI, Microsoft JhengHei), no glyph 0 drawn. **Thai, two boxes, every line ending at a word boundary of the hand segmentation, none at a space**: page 1, 369 points wide, three lines (เขียว|สดใส, ร้าน|อาหาร), its `/Contents` ending in the newline copied with it, an empty last line; page 2, 205 points wide, five lines (ที่สวน|สาธารณะ, เขียว|สดใส, กิ่ง|ไม้, ริม|แม่น้ำ). **Hindi** holds `ता लिका` and `जाँचे` where `paste.txt` has `तालिका` and `जाँचें`: typed on the keyboard, the space entered by the user. **Arabic** was pasted whole; the user found selecting and deleting in it fine, and the saved box holds the whole sentence.

**M-04 · Drawn text and the summary** ✅ signed off by the user 2026-12-25
- **Goal** Whether headers, a watermark and a summary of a multilingual review read as written.
- **Pre** T7, T8. A copy of `export/comments-many.pdf` in `tests\manual\M-04`; P-2.
- **Steps**
  1. Add a header in Russian, a footer in Arabic, a watermark in Thai; save; open in Acrobat.
  2. Make the comments summary in each layout; read the Cyrillic comment on page 4's sheet; save one and open it in Acrobat.
- **Expect** Each drawn as typed in RawPage and Acrobat; the summary shows `Проверено: см. раздел 4` as written, and no `‹U+` note on its first sheet.
- **If it fails** Note the surface, the layout and the page; S1 for text drawn other than as typed.
- **First walk, 2026-12-25 -- walked and SIGNED OFF by the user the same day.** **Material** (`tests\manual\M-04\`): a copy of `export/comments-many.pdf`; `texts.txt`, a Russian header (`Отчёт о проверке документа`, *Top centre*), an Arabic footer (`سري — للاستخدام الداخلي فقط`, *Bottom centre*) and a Thai watermark (`ฉบับร่าง`). **The user: each drawn as typed in RawPage and Acrobat; every summary shows `Проверено: см. раздел 4` as written, and none a `‹U+` note.** **Read back**: the marked file (one incremental save) carries all three on pages 1, 8 and 15, Russian and Arabic in an embedded Segoe UI and Thai in Leelawadee UI, no glyph 0 drawn; **a summary saved in each of the four layouts** -- *joined by lines* 15 sheets, the comment on sheet 4; *on the sheets after them* 30 sheets, on sheet 8; *Comments only* 6 sheets, on sheet 2; *with sequence numbers* 15 sheets, no comment text, as that layout has none -- each with no glyph 0 drawn and no code-point note on its first sheet; the page layouts carry the page marks with their pages.

---

## 7. Known caveats — verify, do not assume broken

- **Acrobat may substitute its own face when it redraws a free text** (D8c-7) — M-01 step 3 is the measurement.
- **Text extraction order in other readers for right-to-left text varies** with their honouring of `/ActualText`; RawPage's own extraction is A-14's.
- **A machine without one of the plan's §3.2 faces** draws the next family or refuses by name; this machine has them all (P-3).

---

## 8. Issue log

| ID | Sev | Issue | State |
|---|---|---|---|
| **I-01** | S3 | **T1's commit (`0c6d2ac`) left `gates.text_bytes.tracked_tree` red**: the seven `.ttf` faces under `tests/fonts/` were read as TEXT by `tests/gates/check-text-bytes.py`, whose list of binary types is by extension and did not hold `.ttf` (`.gitattributes` did, `*.ttf binary`, so git stored them byte for byte — each blob re-hashed equal to its file). **Why the suite missed it at T1**: the gate reads only what `git ls-files` lists, and T1's whole-suite run (2739/2739) came before the faces were added to the index; T2's was the first run over a tree that tracked them (2745/2746, the one red). Not pushed, so CI never saw it. | ✅ Fixed 2026-12-24 (T2): `.ttf` added to the gate's list; the gate clean over 1,555 tracked text files, both cases re-run green, `gates` 174/174. |
| **I-02** | S3 | **CI run 51659180999 (on `40a9305`) went red on `Portable ASan + UBSan`**: `unit.free text in Chinese Japanese and Korean is set in an embedded face that /DA names and no predefined collection is written` failed on *`pdf/ops/EmbeddedFontWriter.cpp:141:43: runtime error: signed integer overflow: 6748247010826109790 * 131 cannot be represented in type 'long long int'`*. `EmbeddedFont::baseFont` hashed the family's name into a `long long` (`seed * 131 + c`), which overflows from the ninth character on: `MicrosoftYaHei`, the name with its space taken out, overflows it. That is undefined behaviour, but GCC and clang wrap it in practice, so every tag the product wrote was the wrapped value. **Why the suite missed it on Windows**: MinGW GCC has no UBSan runtime, so only the Linux job can see it. 1524 of the 1525 cases were green. | ✅ Fixed 2026-12-25: the hash is a `std::uint64_t` handed to `subsetTag` as `long long`, so it wraps by definition and gives the same bits. **Reproduced on Windows** with a standalone copy of the loop (`-fsanitize=signed-integer-overflow -fsanitize-undefined-trap-on-error`): on `MicrosoftYaHei` the old loop trapped (`-1073741795`) and the new one returned `-4338191663131908674`, the same value as the old loop built with `-fwrapv`. So no subset tag changes. **Closed 2026-12-25**: CI run 51706798157 on `3357cf1` read the ASan job 1525/1525 with no sanitizer line. |
| **I-03** | S3 | **The same run's Windows job went red on `render.a character this machine's first family lacks goes down the list`** (A-06, `tests/render/tst_scriptfaces.cpp`): U+2714 in a Japanese run was expected from Meiryo, and the `windows-2025` runner drew it from a 15-character family. That fits Segoe UI Symbol, where the walk goes once the Japanese list is exhausted. **Meiryo is one of Windows' Japanese supplemental fonts, and the walk ran as if the runner did not have it.** The log shows only the length of the family's name, because Catch2 cannot print a `QString`; the case now prints the family. The product walked correctly; the case had written this machine's fonts in as the expectation, which the case's own header says it does not cover. 2772 of the 2773 cases were green. | ✅ Fixed 2026-12-25: each walk names where it goes on to when its expected family is not installed (`elseBy`; only U+2714's may be missing), and prints which family drew it. Here, U+2714 is drawn by Meiryo as before. On the runner the Japanese-list step is not shown; the portable stand-in (`tests/unit/tst_facelibrary.cpp`) shows it. `core/text/ScriptFaces.h`'s header claim that every family is installed with Windows is qualified for Meiryo. **Closed 2026-12-25**: CI run 51706798157 on `3357cf1` read the Windows job 2773/2773. A passing case's output reaches no CI log, so which family drew U+2714 on the runner is not read. |
| **I-04** | S2 | **A typed comment edited in Acrobat becomes a solid black box** (M-01's first walk, step 3, 2026-12-25). Acrobat redraws a free text it edits from the dictionary, and reads `/C` on a `FreeText` as the box's FILL: its new appearance begins `0 g 0 G 40.5 765.7 179 33.8 re B`, a fill and a stroke in black, with the text drawn in black over it. RawPage writes `/C` as the box's border and text colour (`/C [0 0 0]` here, the text box's default) and a fill, when there is one, as `/IC` (`pdf/ops/AnnotationOps.cpp`); nothing in this box asks for a fill. RawPage then shows the black box because it draws the appearance Acrobat saved. **Not Stage 8c's code**: free text's `/C` has been written this way since Stage 6 T7, so any typed comment of any script edited in Acrobat would do the same -- a red callout would fill red; this walk is the first to edit one in Acrobat. Library practice agrees that `/C` is a free text's background (pypdf's FreeText, Apryse's `FreeTextAnnot`), and Acrobat's own rewrite puts the border's colour in `/DA` as a stroke colour (`0 G`) beside the text's (`0 0 0 rg`). **Why the suite missed it**: every case reads RawPage's appearance through PDFium or our own reader, and neither redraws a free text from its dictionary. **Also seen in the same appearance, to be judged after the fix**: Acrobat replaced the embedded Segoe UI with an Arial subset and `/Helv`, and drew the 測 as glyph 0 (`.notdef`), since Arial has no Han. | ✅ **Closed by the user 2026-12-25**, on M-01 step 3's re-walk: the box stays white, its appearance unfilled and its `/C` absent. Fixed the same day with option A as the user chose (keep older files as they look): `core::freeTextInFileForm` / `freeTextFromFileForm` (`core/doc/TypedText`), called by `pdf/ops/AnnotationOps` (written and edited), `AnnotationReader` (and so FDF) and `XfdfCodec`. A file now holds `/C` only for a fill and the line colour as `/DA`'s stroke colour; a `/DA` with a stroke colour is read that way, one without, as before. A comment written before is rewritten in the new form when RawPage next edits it. Case A-37 (§5.10), its four plants red; Stage 6 guide A-26 amended for free text. |
| **I-05** | S2 | **Acrobat's redraw of an edited comment draws a letter its face lacks as a placeholder** (M-01's re-walk of step 3, 2026-12-25): 測 added to the Arabic text box is drawn as glyph 0 in the appearance Acrobat writes, and so in RawPage too. **The risk plan §12 names**: Acrobat redraws a free text from `/DA`, does not find the face it names (`/RPSegoeUI`, in the appearance's own `/Resources`, not in `/AcroForm /DR`, D8c-7), takes Helvetica (it writes `/DS` and `/RC` saying so), draws in an Arial subset, and falls back to no other face for a letter Arial does not have. The Arabic letters keep their script, in Arial. **Why the suite missed it**: no case runs Acrobat; this is what M-01 step 3 exists for. **Whose it is is not yet known**: if Acrobat draws the same placeholder for a text box it made itself, typed with the same text, it is Acrobat's redraw, not something RAWPAGE wrote, and nothing RawPage writes changes it; if Acrobat's own box draws 測, something in RawPage's file sends Acrobat to Helvetica, and §12's choice -- whether the face goes into `/DR` -- is the user's. | ✅ **Closed 2026-12-25 as Acrobat's behaviour, not RawPage's**, on the user's control: a text box made by Acrobat itself, with the same Arabic and 測 typed in, draws the same placeholder once Acrobat redraws it. The control was looked at in Acrobat, not saved, so no file of it is kept. **What it settles of plan §12's risk**: a letter the redrawing face lacks is lost by Acrobat's redraw whatever the file says, so putting the face into `/AcroForm /DR` would not keep it, and D8c-7 stands; what Acrobat does with a comment's own script is step 3's expectation, and held (Arabic redrawn, joined, in Arial). |
| **I-06** | S3 (raised S2; lowered by the user 2026-12-25) | **Acrobat does not find a Thai word in RawPage's drawn text, and finds it in Edge's in the same face** (M-02's first walk, 2026-12-25): ตาราง in the three Thai comments, flattened, 0 of 3 in Acrobat; Firefox and SumatraPDF 3 of 3; Edge's print of the same line in Leelawadee UI, 1 of 1. **CAUSE FOUND 2026-12-27: RawPage's one `/ActualText` round the whole Thai line.** `EmbeddedFont::show` (`pdf/ops/EmbeddedFontWriter.cpp`, D8c-5) wraps a whole RUN in one span when any of its clusters is drawn by several glyphs, and this Thai line is one run; Edge wraps only those clusters (รุ, ที่, น้) and lets `/ToUnicode` give the rest. In a document that does not say it is tagged, Acrobat's search finds no word inside such a span; Firefox, SumatraPDF and pypdf do. **Read on RawPage's own file**, each probe given a new `/ID` (below): `flattened.pdf` otherwise unchanged 0 of 3 (`probe-thai-bx.pdf`); its three Thai spans split as Edge's **3 of 3** (`-by`); taken away, `/ToUnicode` alone, 3 of 3 (`-bz` -- which loses the tone mark's text, since RawPage gives that glyph, one of several in its cluster, no `/ToUnicode` entry). **And on Edge's page, untagged** (`control-thai-av.pdf`, Edge's file with RawPage's line in place of its own, 0): Edge's own line 1 (`control-thai-ba.pdf`), Edge's line in RawPage's font 1 (`-bb`), RawPage's line in Edge's font 0 (`-bc`), RawPage's line without its span 1 (`-bd`), split as Edge's 1 (`-be`) -- not the font, the span. **In a document that says it is TAGGED the whole-line span is found** (`control-thai-t.pdf`, Edge's tagged file with RawPage's line, which no structure element names: 2 hits, the second a faint mark on the line's first letter; the same made untagged, `-av`, 0) -- which is why Edge's files holding RawPage's font or program (`control-thai-d.pdf`, `-g`) were found. **WHY TWELVE EARLIER PROBES SAID NOTHING: Acrobat answers otherwise for a file whose `/ID` is `flattened.pdf`'s.** Every probe made by editing or cloning `flattened.pdf` kept its `/ID`; Edge's files carry none. Edge's line on a bare page of such a clone 0 (`probe-thai-bf.pdf`), the same with a new `/ID` 1 (`-br`); Edge's bare page found in its own file (`control-thai-bq.pdf`) and not once given `flattened.pdf`'s `/ID` (`-bv`); the document information and `/ProcSet` are not it (`-bs`, `-bt`, `-bw`). Why Acrobat does this is not known (`Runbook.md` → *Traps → The real desktop*). **So every Acrobat count read on a file holding that `/ID` is void**: `probe-thai-a` … `-r` -- the *ruled out* list this entry carried until 2026-12-27 (the span's split, `/ToUnicode`, the drawing, the font program, the whole font, `/Lang (th)`, the clip, `/GS0`, 16 points, forms, the page's text, the other comments) -- and `-s`, `-u`, `-v`, `-w`, `-aa`, `-ab`, `-ae` … `-am`, `-ao`, `-ap`, `-bs`, `-bt`, and `flattened-probe.pdf`'s Acrobat counts (M-02, above). The controls stand (Edge's files), and so does the walk's 0 of 3, read again on a new `/ID` (`-bx`). **Why the suite missed it**: no case runs Acrobat, and PDFium, pypdf, Firefox and SumatraPDF all find the word. | ✅ **Closed by the user 2026-12-27**, on M-02's re-walk 2 (§6): ตาราง found by Acrobat, Firefox and SumatraPDF, तालिका by Acrobat and Firefox. **Fixed the same day** (ordered by the user; its rule the user's after re-walk 1). **Lowered to S3 by the user, 2026-12-25**: Acrobat's search alone misses it, and what Acrobat shows is right. **The fix**, D8c-5 amended (h) and (i) (`Stage8c-Scripts-Plan.md` §3.4), in `EmbeddedFont::show`: in a left-to-right run of a script written without spaces (`spansByCluster`: Thai, Lao, Khmer, Myanmar) only a cluster whose glyphs cannot carry its text is wrapped, each in its own span, the rest read through `/ToUnicode` -- Edge's shape, and `-by`'s; every other script's run is wrapped whole, as before. **Built first by cluster in EVERY script; M-02's re-walk 1 (§6) found Acrobat losing Hindi with it** (तालिका 0, as in Edge's file, which is wrapped so; 3 wrapped whole), so the user chose the rule by script. And a glyph's first use that carried nothing (one of several in a cluster) no longer makes a later plain use of it a mismatch: `น้ำ` draws half of SARA AM with า's glyph, which would have wrapped every later า. **Not read**: Lao, Khmer and Myanmar in any reader -- they follow Thai as written without spaces; a right-to-left run and a line out of logical order (`lineDisplayedOutOfOrder`), still wrapped whole, in Acrobat. A-16 (§5) holds both halves, its plants red; A-14 stayed green under each; `x64-release` 2780/2780 on the fix (851 s, six named skips), `checks` clean; **CI run 52046741868 on `f713867` (read 2026-12-27)**, green on every job: A-14 … A-17 passed in the Windows job's 2780/2780, ASan + UBSan 1530/1530 with no sanitizer line (no case there reaches `EmbeddedFont::show`; the four are `rawpage_render_tests`, Windows only), qpdf *"3739 file(s), 0 failed"*. **Re-walk 2** (`tests\manual\M-02\rewalk2-thai-hindi.pdf`, M-01's Thai and Hindi lines typed in this build, flattened, saved): ตาราง Acrobat 1, Firefox 1, SumatraPDF 1; तालिका Acrobat 1, Firefox 1, SumatraPDF 0 -- the Hindi line's spans are its words, the product's layout ending a run at each space. The probes, the scripts that made them (`make_*.py`, `where.py`, `retitle.py`) and every count: `tests\manual\M-02\`, not tracked. |

---

## 9. Sign-off criteria

Stage 8c is done when **all** of these hold — the plan's §13 as a checklist:

| # | Criterion | State |
|---|---|---|
| 1 | T1 … T9 complete | ✅ 2026-12-25 — T9's Linux reading (A-34) with the soak, run 51769786312 |
| 2 | `checks` clean; `license-audit` green with ICU | ✅ 2026-12-25 (A-33) |
| 3 | Both presets green, every prior case by name, amended ones listed (A-22) | ✅ 2026-12-25 (A-19, A-33) |
| 4 | `portable-asan`, `portable-fuzz` and the soak clean on nine targets | ✅ 2026-12-25 — `portable-asan` and `portable-fuzz` (CI run 51706798157 on `3357cf1`, again 51740559102 on `0defc60`); the soak, run 51769786312 on `0defc60`, nine targets clean at 600 s (A-34) |
| 5 | Golden suite and corpus unchanged (A-19, A-36) | ✅ 2026-12-25 |
| 6 | §3's readings recorded; `DW-3` closed or narrowed | ✅ 2026-12-25 — §3.1 (A-25), §3.2 (A-35); `DW-3` built, and closed at this sign-off |
| 7 | Every automated case run green by me; **M-01 … M-04 walked and signed off by you** | ✅ 2026-12-25 — the automated half green, the soak read the same day (A-34); **M-01 … M-04 signed off by the user 2026-12-25** (M-02's copying half not walked) |
| 8 | No open S1 or S2 | ✅ 2026-12-25 — **I-06, raised S2 at M-02, lowered to S3 by the user and open**; I-04 (S2) closed by the user on M-01 step 3's re-walk; I-05 (S2) closed as Acrobat's behaviour on the user's control; I-01 … I-03 (S3) closed |
| 9 | `Architecture-FileMap.md` and `Implementation-Plan.md` updated with the code | ✅ 2026-12-25 |

**Stage 8c SIGNED OFF by the user 2026-12-25**, every item above met. Carried past it, as the user chose: **I-06** (S3,
Acrobat's search and Thai -- fixed and closed by the user 2026-12-27, on M-02's re-walk) and M-02's copying half, not walked.
`DW-3` (`Deferred-Work.md`) is closed with it. Next, by the user's plan of 2026-12-24: the re-walk of Stage 8's M-09.
