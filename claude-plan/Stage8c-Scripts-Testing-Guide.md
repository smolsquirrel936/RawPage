# Stage 8c — Every Script Drawn as Written · Testing Guide

> **Authoritative verification document for Stage 8c.** Written from
> [`Stage8c-Scripts-Plan.md`](./Stage8c-Scripts-Plan.md) **before any Stage 8c code exists** — verification written
> afterwards only ever confirms whatever got built, including the parts built wrong.
>
> **Status:** 🟡 **Written 2026-12-24, after the plan's §0 was answered (all four approved as proposed) and before any
> Stage 8c code. T1 (2026-12-24): A-01 and A-02 ✅; A-03 read at T6; A-04 owed to CI. T2 (2026-12-24): A-05, A-06
> (its face half) and A-07 ✅, A-08 on Windows ✅ and on Linux owed to CI. No other case carries a result.**
>
> **36 automated** (A-01 … A-36) and **4 manual** (M-01 … M-04). Labels are this guide's own: *Stage 8c guide A-07*,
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

**A-03 · The product carries ICU beside it** ☐ — *read at T6*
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

**A-04 · The Linux build links ICU into `core/`** ☐
**Steps** CI's `portable-asan` job, read from its log.
**Expect** `core/` configured and built with ICU and HarfBuzz from vcpkg; every `[8c]` portable case run and green under ASan and UBSan. **If it fails** S2.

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
**Result 2026-12-24 (T2).** Windows: the three walks as above, each with its control half (the first family present and lacking the character), U+1F970 given none, U+1F600 drawn by Segoe UI Symbol. Portable (`tests/unit/tst_facelibrary.cpp`): Segoe UI lent the Thai face, Arial the merged one — U+10D0 goes down to Arial; with nothing in its list, on to every face (Malgun Gothic, lent the merged face); U+1F970 none, every one of the fifteen families asked once. **Planted** (2026-12-24): the walk taking a family's face without asking its `cmap` turned all three portable walks and all five Windows checks red.

**A-07 · A face that forbids embedding is absent** ✅ 2026-12-24
**Steps** `rawpage_tests "[8c-A-07]"`.
**Expect** A test face whose `fsType` is planted to 0x0002 (restricted) and one to 0x0200 (bitmap only) are not used; the next family is. **If it fails** S1 — a font embedded against its licence.
**Result 2026-12-24 (T2).** The merged test face lent as Segoe UI with `OS/2.fsType` planted in its bytes: 0x0002,
0x0200, 0x0100 and 0x0108 absent (`FaceAbsence::Forbidden`, no bytes handed out) and U+0101 drawn by Arial; 0x0000,
0x0004, 0x0008 and 0x0006 (restricted beside preview-and-print: the least restrictive wins) used. The rule is
`pdf/ops/OptimizeOps`' for an embedded subset, word for word. **Planted** (2026-12-24): the rule answering "permitted"
for every value turned every refused value's four checks red.

**A-08 · The Linux stand-in resolves the same table** 🟡 2026-12-24 — Windows ✅, Linux owed to CI
**Steps** `rawpage_tests "[8c-A-08]"` on Linux (CI) and on Windows.
**Expect** With `tests/fonts/`'s faces lent under the table's family names, every script resolves; `tests/fonts/README.md` names each face's source and OFL-1.1, and `make-test-fonts.py --check` says the files are what it makes. **If it fails** S2.
**Result 2026-12-24 (T2), Windows.** Every character of `samples.txt` (over 300) given a face; each of a script of its
own drawn by that script's FIRST family (the stand-in lends seven: `tests/support/TestFaces.h`); the README names all
seven `.ttf` files and the OFL; `--check` ok at T1. **Also held, the reader itself** (`[8c-faces]`): glyph ids equal to
fontTools' for both `cmap` formats; damaged and empty bytes no face; a family asked of its source once for its
coverage and once more for its bytes, an absence remembered — **planted**: nothing remembered turned every count red.

### 5.3 The shaper (T3)

**A-09 · Bidi to the standard** ☐
**Steps** `rawpage_tests "[8c-A-09]"`.
**Expect** Every case of Unicode's `BidiCharacterTest.txt` for the ICU version linked: resolved levels and visual order equal. **The control**: L2 reordering skipped — the case red on every right-to-left line. **If it fails** S1.

**A-10 · Runs break where script, level and face change** ☐
**Steps** `rawpage_tests "[8c-A-10]"`.
**Expect** Fixed strings — `Ali said: مرحبا`, `Цена: 25 €`, `क्षत्रिय (Kshatriya)`, `日本語とEnglish` — split into exactly the expected runs; digits, punctuation and combining marks in the run they sit in; `€` (WinAnsi) in Helvetica. **If it fails** S2.

**A-11 · Shaping equals HarfBuzz's own** ☐
**Steps** `rawpage_tests "[8c-A-11]"`.
**Expect** For Arabic joining (`مرحبا`), a Devanagari conjunct (`क्ष`), Thai with marks (`น้ำ`) and pointed Hebrew (`שָׁלוֹם`) on `tests/fonts/`'s faces: glyph ids, advances and clusters equal those recorded from `hb-shape` over the same face (recorded once at T3, the tool's version written beside). **The control**: the run shaped LTR — Arabic's glyphs differ. **If it fails** S1.

**A-12 · Lines break where the script allows** ☐
**Steps** `rawpage_tests "[8c-A-12]"`.
**Expect** A Thai sentence wrapped at 60 pt breaks only at ICU's word boundaries, never inside a word; Latin at spaces and CJK between characters exactly as before (Stage 6's breaking cases unchanged); a right-to-left paragraph's lines each reordered on their own. **If it fails** S2.

**A-13 · The shaper fuzzed** ☐
**Steps** CI's `portable-fuzz` and the soak; `ctest --preset gates -R fuzz_count`.
**Expect** `fuzz_text_shaper` builds and runs clean; the count assertion names **nine** targets and refuses eight (its control). **If it fails** S1 for a crash, S2 otherwise.

### 5.4 The embedded font (T4)

**A-14 · Each script drawn and read back** ☐
**Steps** `rawpage_render_tests "[8c-A-14]"`.
**Expect** A page written by `EmbeddedFontWriter` for each script's sample: PDFium's extracted text equals the sample in logical order; every glyph's box holds ink; no glyph is `.notdef` (its id 0 never written). **If it fails** S1.

**A-15 · The font is what D8c-5 says** ☐
**Steps** `rawpage_render_tests "[8c-A-15]"`; `qpdf --check` on the written files.
**Expect** `Type0`, `/Identity-H`, `CIDFontType2`, `/CIDToGIDMap /Identity`, `/W` equal to the face's advances for the glyphs used, a six-letter subset tag, a `/ToUnicode` CMap; the `FontFile2` reads as an sfnt whose glyph count ends at the highest glyph kept; `qpdf --check` clean. **If it fails** S2.

**A-16 · `/ActualText` where a glyph cannot carry its text** ☐
**Steps** `rawpage_render_tests "[8c-A-16]"`.
**Expect** A right-to-left run and a run with a many-glyph cluster are each wrapped in a `/Span` with `/ActualText` holding their characters in logical order; a one-to-one left-to-right run is not wrapped. **If it fails** S2.

**A-17 · The subset holds exactly what is shown** ☐
**Steps** `rawpage_render_tests "[8c-A-17]"`.
**Expect** The glyphs in the program are those shown plus `.notdef`. **Planted**: one shown glyph dropped from the cut — A-14's read-back of that page red. **If it fails** S1.

### 5.5 One emitter, nothing changed (T5)

**A-18 · Every writer's output byte for byte as before** ☐
**Steps** `rawpage_render_tests "[8c-A-18]"`.
**Expect** Recorded BEFORE T5's change and compared after: the content streams and resources each of the five writers produces over its corpus fixtures (annotated, decorated, imposed, a comments summary, a comparison report) identical. **If it fails** S1 (D8c-1).

**A-19 · Nothing before 8c moved** ☐
**Steps** The whole suite on both presets; the golden suite; `python corpus/make-corpus.py --verify`.
**Expect** Every prior case present by name and green; every golden baseline unchanged; the corpus byte-identical. **If it fails** S1.

### 5.6 Typed comments (T6)

**A-20 · A comment in each script** ☐
**Steps** `rawpage_render_tests "[8c-A-20]"`.
**Expect** A text box, a callout, a typewriter and a dynamic stamp whose author is `Зоя Мюллер`, each in each script: the appearance drawn (ink in every glyph box) and its text extracted equal to the comment's `/Contents`. **If it fails** S1.

**A-21 · A mixed line keeps Latin in Helvetica and orders the rest** ☐
**Steps** `rawpage_render_tests "[8c-A-21]"`.
**Expect** `Ali said: مرحبا`: `Ali said: ` in `/Helv`, not embedded; the Arabic in the embedded face; its glyphs' x positions decreasing in logical order. **If it fails** S1.

**A-22 · Chinese, Japanese and Korean embedded** (Q2) ☐
**Steps** `rawpage_render_tests "[8c-A-22]"`; Stage 6's typed-text cases.
**Expect** No predefined CJK collection written by a new appearance; kana drawn in the Japanese face, Hangul in Korean, an ideograph in the language rule's face (D6-34 kept); **each Stage 6 case amended for Q2 listed here by name** with what changed. **If it fails** S2.

**A-23 · The refusal is narrowed, not gone** ☐
**Steps** `rawpage_ui_tests "[8c-A-23]"`; `rawpage_tests "[8c-A-23]"`.
**Expect** The comment editor accepts Cyrillic, Arabic, Devanagari and Thai typed, pasted and committed by an input method; **the control** U+1F970 still refused by name in all three ways (U+1F600 is drawn: Segoe UI Symbol has it, measured at T2). **If it fails** S2.

**A-24 · Undo, redo, recovery and the round trip** ☐
**Steps** `rawpage_tests "[8c-A-24]"`; the reversibility and round-trip suites.
**Expect** A Cyrillic comment added, undone, redone and replayed from the recovery journal draws the same appearance (its text and glyph count); saved and reopened, read back equal. **If it fails** S1.

**A-25 · The cost of a keystroke** ☐
**Steps** `bench_pipeline --stage8c`, alone, to a file.
**Expect** §3.1's bound in each script; the control column read first. **If it fails** S3.

**A-26 · An old appearance is left alone** ☐
**Steps** `rawpage_render_tests "[8c-A-26]"`.
**Expect** `corpus/annotations/` files with CJK typed comments opened, a different page rotated and saved: the comments' appearance streams byte-identical (D8c-2); the comment edited: regenerated, embedded. **If it fails** S1.

### 5.7 Drawn text (T7)

**A-27 · Headers, footers and Bates in every script** ☐
**Steps** `rawpage_render_tests "[8c-A-27]"`.
**Expect** A header in Cyrillic, a footer in Arabic, a Bates prefix in Devanagari on all pages of a ten-page file: each page draws and extracts them; **one font object per face** for the whole operation (D8c-6). **If it fails** S1 or S2.

**A-28 · Watermark, table of contents, imposition label** ☐
**Steps** `rawpage_render_tests "[8c-A-28]"`.
**Expect** A Thai watermark, a table-of-contents page of Greek bookmark titles, an imposition label in Hebrew: drawn and read back. **If it fails** S1.

**A-29 · Removing a decoration removes its fonts' use** ☐
**Steps** `rawpage_render_tests "[8c-A-29]"`.
**Expect** Removing the header leaves no page referencing its font; Save As's rewrite does not carry the font object. **If it fails** S3.

### 5.8 The summary and the report (T8)

**A-30 · A multilingual review summarized as written** ☐
**Steps** `rawpage_render_tests "[8c-A-30]"`.
**Expect** `export/comments-many.pdf`'s summary, in all four layouts: its Cyrillic comment drawn and extracted as written; **no `‹U+` anywhere and no code-point count** on the first sheet; **the control**, a comment holding U+1F970 — drawn as `‹U+1F970›` and counted (U+1F600 is drawn: Segoe UI Symbol has it, measured at T2). **If it fails** S1.

**A-31 · A comparison report in other scripts** ☐
**Steps** `rawpage_render_tests "[8c-A-31]"`.
**Expect** Two versions differing in Greek and Arabic words: the report's sheets draw and extract the changed words. **If it fails** S1.

**A-32 · The CSV is unchanged** ☐
**Steps** Stage 8's summary CSV cases.
**Expect** Byte-identical to before for the same comments. **If it fails** S2.

### 5.9 The whole stage (T9)

**A-33 · Both presets, whole** ☐ — every target, every prior case by name, the gates preset.
**A-34 · Linux** ☐ — `portable-asan` with every `[8c]` portable case; `portable-fuzz` and the soak on nine targets, read from their logs.
**A-35 · The size census** ☐ — §3.2's figures recorded.
**A-36 · The corpus and the goldens** ☐ — `make-corpus.py --verify` byte-identical; the golden suite unchanged.

---

## 6. Manual verification — you run this

Four cases, each on copies in `tests\manual\<case>\`, each asking for a judgement no assertion makes. Walk each when
its task is done.

**M-01 · Comments in other readers** ☐
- **Goal** Whether what RawPage writes is drawn the same everywhere — and survives a reader that redraws it.
- **Pre** T6. P-2. A copy of `text-a4.pdf` in `tests\manual\M-01`.
- **Steps**
  1. In RawPage add a text box, a callout and a typewriter comment in each of: Russian, Greek, Hebrew, Arabic, Hindi, Thai, Chinese, Japanese, Korean — and one line mixing English and Arabic. Save.
  2. Open the file in Acrobat, Firefox and SumatraPDF; compare each comment with RawPage.
  3. In Acrobat, edit one comment's text (a letter added) and save; reopen in RawPage.
- **Expect** Every comment drawn the same in all four, Arabic joined and right to left, Hindi's conjuncts formed, Thai's marks placed; after Acrobat's edit the comment still draws in its script (D8c-7).
- **If it fails** Note the reader, the script and the comment; a letter wrong or missing is S1, Acrobat's redraw losing the script is S2 (plan §12's risk).

**M-02 · Copying text back out** ☐
- **Goal** Whether the text can be found and copied in other readers (`/ToUnicode`, `/ActualText`).
- **Pre** M-01's file.
- **Steps** In each reader, search for one word of each script, and copy each comment's appearance text (where the reader allows selecting it) into Notepad.
- **Expect** Each word found; each paste equal to what was typed, in logical order.
- **If it fails** Note the reader and the script; S2.

**M-03 · Typing in the comment box** ☐
- **Goal** Whether typing other scripts in RawPage feels right — caret, selection, input methods, line breaks.
- **Pre** T6. Windows' input methods for Arabic, Hindi and Thai added (Settings → Time & language → Language), or paste from a file of yours (P-4).
- **Steps** In a text box: type Arabic, move the caret with arrow keys, select a word, delete; type Hindi with the input method; paste a long Thai paragraph into a narrow box; type your own Chinese text.
- **Expect** The caret and selection behave as in Notepad; the box's lines break between Thai words; what is committed draws as it showed while typing.
- **If it fails** Note the script and the step; S2.

**M-04 · Drawn text and the summary** ☐
- **Goal** Whether headers, a watermark and a summary of a multilingual review read as written.
- **Pre** T7, T8. A copy of `export/comments-many.pdf` in `tests\manual\M-04`; P-2.
- **Steps**
  1. Add a header in Russian, a footer in Arabic, a watermark in Thai; save; open in Acrobat.
  2. Make the comments summary in each layout; read the Cyrillic comment on page 4's sheet; save one and open it in Acrobat.
- **Expect** Each drawn as typed in RawPage and Acrobat; the summary shows `Проверено: см. раздел 4` as written, and no `‹U+` note on its first sheet.
- **If it fails** Note the surface, the layout and the page; S1 for text drawn other than as typed.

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

---

## 9. Sign-off criteria

Stage 8c is done when **all** of these hold — the plan's §13 as a checklist:

| # | Criterion | State |
|---|---|---|
| 1 | T1 … T9 complete | ☐ |
| 2 | `checks` clean; `license-audit` green with ICU | ☐ |
| 3 | Both presets green, every prior case by name, amended ones listed (A-22) | ☐ |
| 4 | `portable-asan`, `portable-fuzz` and the soak clean on nine targets | ☐ |
| 5 | Golden suite and corpus unchanged (A-19, A-36) | ☐ |
| 6 | §3's readings recorded; `DW-3` closed or narrowed | ☐ |
| 7 | Every automated case run green by me; **M-01 … M-04 walked and signed off by you** | ☐ |
| 8 | No open S1 or S2 | ☐ |
| 9 | `Architecture-FileMap.md` and `Implementation-Plan.md` updated with the code | ☐ |
