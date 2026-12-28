# Runbook — running RawPage, and the traps in running it

**This file owns how to run something and the traps in running it** (`CLAUDE.md` → *Where does this
fact go?*). It was `CLAUDE.md`'s *Commands* and *Traps* sections until 2026-12-23, moved here word for
word when that file had grown to 97 KB (the user's request); `CLAUDE.md` keeps the every-session
commands and a one-line index of the traps, and points here. **Read the section for what you are
about to run before you run it** — each trap below cost a session once. Labels are cited with their
homes as in `CLAUDE.md` → *Citing a label*; conventions are `CLAUDE.md`'s numbered list.

**Contents.** [Commands](#commands): [Build and test](#build-and-test) ·
[Test targets](#test-targets-and-running-one-suite) · [The gates](#the-gates-one-at-a-time) ·
[The product's own diagnostics](#the-products-own-diagnostics) · [The corpus](#the-corpus) ·
[Golden baselines](#golden-baselines) · [Benchmarks](#benchmarks) ·
[Fuzzing](#fuzzing-linux-ci-only) — [Traps](#traps--each-one-cost-a-session): [Building](#building) ·
[Running the suites](#running-the-suites) ·
[Writing a case that composes the product](#writing-a-case-that-composes-the-product) ·
[Planted controls](#planted-controls) · [Running `rawpage.exe` from PowerShell](#running-rawpageexe-from-powershell) ·
[The real desktop](#the-real-desktop) · [Measuring](#measuring)

## Commands

**`cmake`, `ninja` and `g++` are not on this machine's `PATH`.** Dot-source the environment first;
a command that works only *without* it is itself a finding.

### Build and test

```powershell
. .\scripts\env.ps1
cmake --preset x64-release
cmake --build --preset x64-release --target checks    # the live gates; CI runs this BEFORE compiling
cmake --build --preset x64-release
ctest --preset x64-release --output-on-failure        # 2026-12-23 (S8 T16): 2674/2674 release, 6 skipped, 726 s
                                                      #   at -j 8 from the preset (convention 25); `-j 1` for one at a time
```

**Presets:** `gates` (tools + gate fixtures only, **no Qt and no vcpkg** — what CI runs first),
`x64-debug`, `x64-release`, `arm64-release` (a placeholder that refuses to configure — open decision
O6), plus the two Linux ones, `portable-asan` and `portable-fuzz` (*Fuzzing*, below). Each preset owns
its own tree under `build/<preset>`.

### Test targets, and running one suite

**Six test targets and eight benchmark targets** (re-derived from the `CMakeLists.txt` files
2026-12-23, unmoved since S6 T10; one of the eight is `rawpage_bench_openclose_ui_classicheap`, the
manifest CONTROL for `_openclose_ui` rather than a measurement of its own), and the split is
load-bearing rather than organizational — a suite is a separate target when linking something would
destroy a property another suite proves:

| Target | CTest prefix | Why it is separate |
|---|---|---|
| `rawpage_tests` | `unit.` | links no display and no engine, which `rawpage_assert_headless()` **fails configure** to enforce |
| `rawpage_platform_tests` | `platform.` | the OS layer |
| `rawpage_ui_tests` | `ui.` | widgets, offscreen |
| `rawpage_render_tests` | `render.` | links the engine |
| `rawpage_golden_tests` | `render.golden.` | links QtGui for the PNG codec |
| `rawpage_composition_tests` | `ui.composition.` | S3 T11 — the only one linking the engine, the widgets and the OS bundle together, with `app/`'s composition compiled in |
| *(no binary)* | `gates.` | drives the gate executables and `cmake -P`, which is what lets the `gates` preset run with no Qt and no vcpkg |

**Why each target is separate, row by row — and what merging it would destroy — is
[`Implementation-Plan.md` §2.1](claude-plan/Implementation-Plan.md); live counts are in that file's
stage status blocks.** A benchmark reports a figure and its exit code is about whether the
measurement was *possible*, never whether the machine was fast.

Catch2 v3 binaries registered with CTest by **name** (the test's sentence, not its file), selected by
regex:

```powershell
.\build\x64-debug\bin\rawpage_tests.exe "[settings]"   # one FILE's cases (tst_settings.cpp) by its TAG -- a -R names no file
ctest --preset x64-release -R "^platform\."      # the OS layer's suite (59 cases, re-counted 2026-12-27)
ctest --preset x64-release -R "^gates\."         # the gates against deliberately bad input
ctest --preset x64-release -R "unit.settings.compile"   # the negative-COMPILE fixtures (A-41)
ctest --preset x64-release -R reversibility     # apply+revert restores the structural hash (S3)
ctest --preset x64-release -R roundtrip         # open, rotate, save, reopen over the corpus (S3 T8)
ctest --preset x64-release -R "roundtrip (fuzz body|I-12)" -V   # A-83: fuzz_cos_roundtrip's body over the corpus, its controls, and I-12's four regressions (S3 T13)
ctest --preset x64-release -R "instant" -V      # S5 A-63: text-900.pdf's second search, graded on the guide's 3.3 (~40 s)
ctest --preset x64-release -R "search_settings.restart" -V   # S5 A-68: the search/* keys across TWO processes
ctest --preset x64-release -R "every labelled change" -V      # S5 A-95: the comparer graded against corpus/compare/'s records
ctest --preset x64-release -R "unrelated documents finish" -V # S5 A-97: the bound -- seconds, live-heap peak, and the cap's control
ctest --preset x64-release -R render.export.readback -V   # S8 A-70: the product's pictures read back by PILLOW and numpy --
                                                #   python -m pip install pillow numpy; missing, the case FAILS (exit 2)
ctest --preset x64-release -R render.flowexport.score -V   # S8 A-83, A-87, A-92, A-93: the product's text, HTML, RTF, .docx, .xlsx and .pptx read back and scored
                                                #   against the labels by tools/export-fidelity/score.py (standard library only); a figure
                                                #   below its bar is recorded in scores.json, a structural check failing fails it.
                                                #   Word's own conversions are scored beside them only where build/<preset>/word-export/
                                                #   word.json exists -- written BY HAND, with Word installed and past its first run.
pwsh -NoProfile -File tools/export-fidelity/office-ready.ps1 -Out build/x64-release/office-ready   # FIRST, before anything that
                                                #   starts Office: Word, Excel, PowerPoint each saved and read back in a bounded
                                                #   child (HUNG = a dialog nobody sees); an open program is SKIPPED, never touched
.\build\x64-release\bin\rawpage_composition_tests.exe "[A-88-word]"   # S8 A-88 (hidden): STARTS WORD, 26 conversions, ~4 min;
                                                #   "[A-88-hang]" the deadline. A-90: pwsh -NoProfile -File tools/export-fidelity/word-open.ps1
                                                #   -Out build/x64-release/word-open <our .docx and .rtf> -- Word opens each, repair refused
pwsh -NoProfile -File tools/export-fidelity/office-open.ps1 -Out build/x64-release/office-open <our .xlsx and .pptx>   # S8 A-92,
                                                #   A-93: Excel and PowerPoint open each (a child per file, 60 s); what Excel read is
                                                #   compared cell for cell by the NEXT score.py run, PowerPoint saves each deck as PDF for:
.\build\x64-release\bin\rawpage_render_tests.exe "[A-93-drawn]"   # S8 A-93 (hidden): where PowerPoint DREW each labelled line,
                                                #   within 3 pt. A damaged file's control shows Office's repair prompt ON THE DESKTOP
                                                #   until its bound ends it -- tell the user before running one
.\build\x64-release\bin\rawpage_render_tests.exe "[annotdisplay]"   # S6 T4: the live engine draws what the saved file draws (A-34 ... A-39) -- a TAG; no CTest name holds the word
ctest --preset x64-release -R a4_product -V     # A-57: the product saves the signed corpus, OpenSSL judges (S3 T8);
                                                #   and S6 guide A-33, a HIGHLIGHT saved instead (S6 T3), into a4-product-annot
ctest --preset x64-release -R "platform.recovery.kill" -V   # A-68, A-69: TerminateProcess x20 during commands and saves, and where each kill landed (S3 T9)
ctest --preset x64-release -R "ui.composition" -V          # A-74: a killed probe's journal offered and replayed by CompositionRoot + MainWindow (S3 T11)
ctest --preset gates -R fuzz_count                         # A-83(a): the fuzz target count assertion refuses 2 of 3, 0, and a helper standing in
.\build\x64-release\bin\rawpage_tests.exe "[keybindings]"  # a binary directly, by TAG -- see Traps -> Planted controls
```

**Stage 8c guide A-15's `qpdf --check` half is by hand.** `tst_embeddedfont` keeps the file it writes when
`RAWPAGE_EMBEDDED_FONT_OUT` names an existing folder (outside the repository: the scratchpad); then run qpdf over it. qpdf
is not on this machine: the official zip goes in the session scratchpad, as Stage 8 T4 first did (11.9.1, the version
CI's Ubuntu has).

```powershell
$env:RAWPAGE_EMBEDDED_FONT_OUT = '<a scratch folder>'; .\build\x64-release\bin\rawpage_render_tests.exe "[8c-A-14]"
Remove-Item Env:RAWPAGE_EMBEDDED_FONT_OUT
<qpdf.exe> --check '<a scratch folder>\8c-A-14-scripts.pdf'   # "No syntax or stream encoding errors found"
```

**The real-desktop cases SKIP under `ctest`** and have their real run on `QT_QPA_PLATFORM=windows`.
Run only these there, and ask the user to keep their hands off the desktop while they run (*Traps →
The real desktop*):

```powershell
$env:QT_QPA_PLATFORM='windows'; .\build\x64-release\bin\rawpage_ui_tests.exe "[I-14]"   # S4 A-85: two monitors at different scales
$env:QT_QPA_PLATFORM='windows'; .\build\x64-release\bin\rawpage_ui_tests.exe "[I-23]"   # S4 A-94: three windows tile and cascade on the
                                                           #   primary for a few seconds (no frame offscreen); A-95 [I-24] and A-96 [I-25] likewise
$env:QT_QPA_PLATFORM='windows'; .\build\x64-release\bin\rawpage_ui_tests.exe "[D5-10]"  # S5 A-50: REPLACES the system clipboard's contents
$env:QT_QPA_PLATFORM='windows'; .\build\x64-release\bin\rawpage_composition_tests.exe "[D7-13]"  # S7 A-55: REPLACES the system
                                                           #   clipboard and runs this binary again as a second process
                                                           #   ([.][D7-13-child], hidden)
$env:QT_QPA_PLATFORM='windows'; .\build\x64-release\bin\rawpage_ui_tests.exe "[corner-fit]"  # S5 A-115: the ruler corner's
                                                           #   ink half -- offscreen runs only its size-hint half
```

### The gates, one at a time

`layer-lint` and `i18n-lint` have an `--explain` that prints their rules and their live waivers —
that census is how anyone notices waivers creeping from a handful to a hundred — and
`mutation-lint`'s prints its rules, what it cannot see, and every command with its row and tagged
tests:

```powershell
.\build\x64-release\bin\layer-lint.exe    --root . --explain   # includes, rules, live waivers (15 on 2026-11-23)
.\build\x64-release\bin\i18n-lint.exe     --root . --explain   # locales, shipped flags, unfinished count
.\build\x64-release\bin\mutation-lint.exe --root . --explain   # rules, blind spots, each command's row and tags
.\build\x64-release\bin\license-audit.exe --manifest vcpkg.json --spdx-map tools\license-audit\spdx-map.json `
    --qt-modules build\x64-release\qt-modules.txt --compiler-plugins build\x64-release\compiler-plugins.txt
    # license-audit has NO --explain and NO --help: an unknown or missing argument prints its usage and
    #   exits 2 (measured 2026-09-14). --target checks passes it these arguments, plus
    #   --vcpkg-installed when an installed tree exists -- cmake/RawPageChecks.cmake is the invocation
.\build\x64-release\bin\ribbon-validate.exe --explain             # NOT a gate -- a build step (D1-8)
.\build\x64-release\bin\ribbon-validate.exe res/ribbon.json       # its verdict and census: tabs, groups, controls
```

### The product's own diagnostics

All usable under `QT_QPA_PLATFORM=offscreen`. `rawpage.exe` is a GUI-subsystem binary, so read its
output through `cmd` redirection and launch it for a walk with `scripts\run.ps1` (*Traps → Running
`rawpage.exe` from PowerShell*):

```powershell
.\build\x64-release\bin\rawpage.exe --version              # name, build id, Qt version
.\build\x64-release\bin\rawpage.exe --print-dpi-awareness  # expect PerMonitorAwareV2
.\build\x64-release\bin\rawpage.exe --print-args <paths>   # the D1-3 argv-vs-Qt measurement
.\build\x64-debug\bin\rawpage.exe   --crash-test           # debug only; writes a minidump
.\scripts\symbolize.ps1 -Dump <path.dmp>                   # resolves the faulting frame
.\build\x64-release\bin\rawpage.exe --dump-ui-strings      # every shell key + action label, resolved
.\build\x64-release\bin\rawpage.exe --list-actions         # 404 declared / 252 registered / 152 not (2026-12-23, S8 T16), + effective chords (A-72)
.\build\x64-release\bin\rawpage.exe --print-screen-metrics # the QScreen-to-MonitorInfo join, and which source won (I-20)
.\build\x64-release\bin\rawpage.exe --lang zh-TW --dump-ui-strings   # guide case A-72
.\build\x64-release\bin\rawpage.exe --help                 # the parser's own vocabulary; exit 2 on a usage error
.\scripts\run.ps1 <args>                                   # launch and WAIT; -Preset x64-debug for the debug build
.\scripts\check-single-instance.ps1                        # A-61's two-process half, with its `true` control
```

`check-single-instance.ps1` **edits `%APPDATA%\RawPage\settings.ini` and restores it in a `finally`**,
which is exactly why it is not a CTest case: a suite that rewrote the settings of whoever ran it would
be a worse defect than the one it checks. It has to, because Qt resolves `AppDataLocation` through
`SHGetKnownFolderPath` — measured at Stage 1 T15 — so overriding `APPDATA` for a child process does
*not* redirect the file.

### The corpus

The corpus is data, but it is **checked** like code — and the checks need Python, which is a
verification dependency and deliberately **not** a build one (`cmake --build` never calls it). They
run as `gates.corpus.*` in the `gates` preset; by hand:

```powershell
python corpus/make-corpus.py                     # REWRITES every generated file (424 at S9 T1, as --verify counts them)
python corpus/make-corpus.py --verify            # they regenerate BYTE-IDENTICALLY (D2-11, S2 T4); only reads
python corpus/make-corpus.py --check-provenance  # every file has a PROVENANCE.md row, and vice versa
python corpus/make-corpus.py --self-test         # the negative control: each detection must fire
python corpus/make-corpus.py --check-faults      # S5 … S9: each fixture carries what its row and its label claim
python corpus/make-compare.py --self-test        # S5: every comparison record re-derives its pair (A-15)
python corpus/make-annots.py                     # S6: writes ONLY the annotation fixtures, labels, exchange/ and stamps/
python corpus/make-assembly.py                   # S7: writes ONLY assembly/ and labels/assembly-*.json -- every page a
                                                 #   reference case uses prints its identity, graded through PDFium by
                                                 #   `ctest -R "assembly labels"` (Stage 7 guide A-15)
python corpus/make-export.py                     # S8: writes ONLY export/ and labels/export-*.json; the engine's half is
                                                 #   `ctest -R "export labels"` (Stage 8 guide A-15)
python corpus/make-forms.py                      # S9: writes ONLY forms/, labels/forms-*.json and exchange/forms-*;
                                                 #   corpus/formscheck.py is its standard-library judge (--check-faults)
python tests/gates/check-forms-pypdf.py --self-test   # S9: pypdf reads every form label back, four damaged labels first
                                                 #   (pypdf is in the user site: no `python -I`); CI's portable-asan
python corpus/make-scan.py --megabytes 200 tests/manual/M-03/scan-200.pdf   # S8: a scan on demand, NEVER into the corpus
python tools/cjk-coverage/make-cjk-coverage.py   # S6 T7: REWRITES core/doc/CjkCoverage.inc, the CJK characters a typed
                                                 #   comment can show; --verify and --self-test are its two gate cases.
                                                 #   Narrow it in its EXCLUDED table, never by hand -- and only on the
                                                 #   evidence of `ctest -R "coverage table claims"` (render.)
```

`make-corpus.py` with no flag **rewrites every file**; run a single `make-*.py` when only one family
changed, and `--verify` to learn whether anything needed writing.

**`corpus/signed/` is judged by OpenSSL, never by our reader** (D3-2, `Stage3-Mutation-Plan.md` §3),
with one byte flipped in each signed range **first** — a control that verifies stops the run. The same
script is Stage 3 T2's A4 probe instrument (guide case A-28), so it takes any signed file:

```powershell
cmake -P tests/gates/ResolveOpenSSL.cmake                                  # which OpenSSL: path, how found, version
cmake -P tests/gates/CheckSignatures.cmake                                 # A-15 as CI's log step runs it, output shown
python tests/gates/check-signatures.py --openssl <exe> <signed.pdf>...     # the same over any files
ctest --preset x64-release -R a4_probe -V                                  # A-28: the writer writes, then OpenSSL
                                                                           #   judges; outputs in build\x64-release\a4-probe
python tests/gates/check-signatures.py --shapes corpus/signed/*.pdf        # A-16: the structure PROVENANCE.md claims
```

### Golden baselines

Like the corpus they are **checked** like code — but unlike the corpus they are **produced** by a tool
rather than by a generator, and that tool refuses to run without a stated reason (D2-3).
`golden/README.md` owns the details:

```powershell
.\build\x64-release\bin\golden-update.exe --explain          # thresholds, census, paths, the machine-dependent cases
.\build\x64-release\bin\golden-update.exe --check-manifest    # every corpus file is a case or an excluded row, both ways
.\build\x64-release\bin\golden-update.exe --survey            # open every corpus file, print a measured manifest skeleton
.\build\x64-release\bin\golden-update.exe --reason "why the baselines moved"   # WITHOUT THIS IT REFUSES, exit 2
.\build\x64-release\bin\golden-update.exe --appearance --reason "..."   # S6 T8: golden/appearance/, our builder's streams
                                                                         #   (tests/golden/AppearanceCases); --filter <name>
```

**Regenerating baselines is not a routine step and must never be the fix for a red suite.** A golden
baseline is a claim about one rasterizer; re-capturing it from the code that changed it turns a
rendering regression into a new reference and the diff then shows nothing but binary files. Read the
diff image `<build>/golden-failures/` holds first.

### Benchmarks

Neither a `ctest` case nor a gate (the `bench.*` CTest rows are short runs of some of these). **Each
bench's flags, columns and workloads are its own header comment** in `tests/bench/`; what to know
before running one:

```powershell
.\build\x64-release\bin\rawpage_bench_ribbon.exe     # A-85 / R-9, the one A3 criterion that is a number
.\build\x64-release\bin\rawpage_bench_render.exe     # A2's PROBE figure (S2 T3), raw PDFium below the facade.
                                                      #   `8 --unsafe-parallel` reproduces Stage 2 I-05 -- EXPECTED to crash
.\build\x64-release\bin\rawpage_bench_pipeline.exe   # A2's PRODUCT figure (S2 T18), through the shipped scheduler and
                                                      #   cache; `--stage4` … `--stage8` and `--stage9` are each stage's A2 workload,
                                                      #   `--seconds N` a short run. READ IT WITH THE PROBE, NEVER INSTEAD OF IT
.\build\x64-release\bin\rawpage_bench_surface.exe    # A2 through the SHIPPED PANES (S4 T14, D4-16) -- NOT a flag on
                                                      #   bench_pipeline, on purpose (D2-1); `--stage4` … `--stage8`
.\build\x64-release\bin\rawpage_bench_save.exe       # D3-4's and D3-16's cost (S3 T8). Reports; never fails on speed
.\build\x64-release\bin\rawpage_bench_openclose.exe --bridge 50   # Stage 2 I-35's reproducer, NO window: LIVE heap per round
.\build\x64-release\bin\rawpage_bench_openclose_ui.exe 30 --native --with-encrypted --bus --quiet-log
                                                      # guide case A-92: the product's own composition, a real window.
                                                      #   Read liveHeapMB, NEVER privateMB alone -- it swings 180 MB on
                                                      #   retention. `_classicheap` is the same WITHOUT the product's
                                                      #   manifest: the fragmentation control (I-35)
```

Write a bench's output to a FILE, and run one at a time (*Traps → Measuring*).

### Fuzzing (Linux CI only)

`portable-fuzz` needs clang and libFuzzer, neither of which is on this machine, so it runs only on
Linux CI, in two places: `ci.yml`'s `portable-fuzz` job runs each target for 60 s on every push, and
**`.github/workflows/fuzz-soak.yml` is the ten-minute soak** (Stage 2 guide cases A-25 and A-26),
daily and by hand, never on push: `gh workflow run fuzz-soak.yml -f seconds=600`. What each soak found
is in the guide whose issue it raised (Stage 3 I-13, Stage 5 I-23, Stage 6 I-17 and I-22, Stage 7 I-26, Stage 8 I-18 and I-19).
**A soak's `-timeout=30` grades each input under ASan, UBSan and coverage, about twelve times the release build**, so a
body over whole documents bounds the work it admits, not only the bytes (Stage 8 guide I-18: a 682 KB seed of 10,824 objects
took 26 s).

**Eight targets:** `fuzz_cos_lexer` (S2 T5), `fuzz_cos_parser` (S2 T6, the primary one),
`fuzz_cos_roundtrip` (S3 T13, the reader and the writer against each other, seeded also from
`rawpage_fuzz_seeds`' output — a helper built on every preset, `tests/fuzz/seeds/`),
`fuzz_text_pipeline` (S5 T4, D5-21, `core/text/`'s analyzer and normalizer over synthetic hostile
geometry), `fuzz_annot_pipeline` (S6 T2, D6-29, the annotation reader and store; since S6 T3 the
appearance builder and a composed update its own verify must accept), `fuzz_assembly` (S7 T5,
D7-23, the copier, the payload re-read and the sink's insert and replace, composed and verified; since
S7 T10 a merge of its input with itself), `fuzz_content_stream` (S8 T3, D8-32, the content-stream
parser and walker over synthetic resources) and `fuzz_rewrite` (S8 T4, D8-32, the copy pipeline eight ways since T11 -- Stage 7's
rewrite, packed and renumbered, at 1.4, linearized, linearized and packed, two optimizing profiles, which since T8
subset fonts through HarfBuzz, and a conforming copy to PDF/A-2b -- each copy verified and re-read, a conforming one's claim
held to its bytes).

Three rules, each enforced by a gate because each was once broken:

- **`tests/fuzz/CMakeLists.txt` fails configure when its target count is wrong** — asserted by
  `cmake/RawPageFuzzTargets.cmake`, whose `gates.fuzz_count.*` cases prove it fires — because "ten
  minutes with no crashes" is passed trivially by a target that builds nothing.
- **A target added to `tests/fuzz/CMakeLists.txt` is added to BOTH workflows by hand** — `ci.yml`'s
  linked loop and a 60 s step, and `fuzz-soak.yml`'s matrix — and `gates.fuzz_workflows.repository`
  (`tests/gates/CheckFuzzWorkflows.cmake`) refuses a target either omits: `fuzz_assembly` was built,
  counted and fuzzed by nothing from Stage 7 T5 until that gate (Stage 7 guide I-09).
- **A run's FIRST directory is where libFuzzer WRITES**, so it is scratch (`fuzz-work/<target>`) and
  the checked-in seeds follow it; the same gate refuses a run whose first directory is under
  `corpus/` — `ci.yml`'s lexer and parser steps wrote into `corpus/malformed/` on every push until
  Stage 7 guide I-12. A failed fuzz job uploads `fuzz-artifacts/`, its crashing inputs.

A fuzz finding in the round trip is reproduced on Windows by adding its bytes to a
`roundtrip I-12`-style case in `tests/roundtrip/tst_roundtrip.cpp`, which runs here and under `portable-asan`
(S3 T13).

---

## Traps — each one cost a session

These are about **running** things, which is what this file owns; the defects behind them are in the
stage guides' §8 logs. They survive their stage, so they live here rather than in a status block.
`CLAUDE.md` → *Traps* lists the ones that bite every session in a line each.

### Building

- **An `x64-debug` rebuild that touches a layer library spends minutes in ONE link.** GNU ld took
  **269 s** to link `rawpage_ui_tests.exe` at `-O0` against 24 s for the same executable in
  release (2026-10-28) -- and about 26 minutes on 2026-12-23, Stage 8 T16's debug build, nothing else
  building -- and 152 s against 2 s with debug info stripped at link — so what separates
  the presets is the symbol count of unoptimized objects (22,878 in `tst_shell.cpp.obj` against
  1,444), and every test and bench executable relinks. While iterating, build only the target being
  tested (`cmake --build --preset x64-debug --target rawpage_tests`).
- **A warning census from an incremental build is inherited, not measured** — a built tree compiles
  nothing and prints *"ninja: no work to do"*. Use `--clean-first` when the claim is about warnings
  (S3 guide A-01). The object count grows every task — 514 C++ objects on each preset at Stage 7a's
  closing run (2026-11-22) — so re-derive it from the clean build's log rather than quote it.
- **A target that does not call `rawpage_common_flags` is not compiling this project's language, and
  it will build until the day it does not.** Four targets had been compiled at the compiler's default
  standard — `rawpage_fuzz_seeds` since Stage 3 T13, the three first `tests/fuzz` drivers since Stage
  2 T5, those three because they skip `rawpage_strict()` to avoid `-Werror` and lost the standard with
  it. **`rawpage_assert_language_standard(20)` now refuses to configure such a target**, so this is a
  gate rather than a thing to remember (S4 guide **I-08**). Two bounds: it checks the standard alone,
  and it walks only the graph the current preset configures — the fuzz drivers exist only under
  `RAWPAGE_BUILD_FUZZERS`, so a Windows configure walks **36** targets (the configure's own
  `targets walked` line, read from CI run 51210576797's Windows job 2026-12-23), while `portable-fuzz` on Linux,
  its eight drivers and only the portable layers, walks 18 and `portable-asan` 10. The `gates` preset
  walks 5.
- **The `portable-asan` job's `-Werror` build can be reproduced here, though its sanitizers cannot.**
  MinGW's GCC 13.1 COMPILES with `-fsanitize=address,undefined` (it cannot link it), and the sanitizer
  flags change what `-O2` warns about — a one-element initializer list read as out of bounds (S6 guide
  **I-11**), `<regex>` before it (S3 guide I-08). Take an object's command from
  `ninja -C build/x64-release -t commands rawpage_tests`, replace `-O3` with `-O2`, add
  `-fsanitize=address,undefined -Werror`, and compile it before pushing a change to `core/`,
  `pdf/cos/` or `pdf/ops/`. **A large object stops in the ASSEMBLER, not the compiler** — *"too many
  sections"*, *"file too big"*: the instrumented `pdf/ops/MutationSinkImpl.cpp` passes COFF's section
  limit (measured at S6 T14), which ELF on CI's Linux runner does not have — so add `-Wa,-mbig-obj`
  for that file and read the compiler's own verdict.
- **A running `rawpage.exe` blocks the release LINK and skips a case.** A window left open holds
  `bin\rawpage.exe` (ninja fails with *"cannot open output file … Permission denied"*, and every
  test binary still links) and holds the single-instance bus, which makes
  `ui.diagnostics_ignore_the_bus` **skip** rather than fail — a second named skip beside the battery
  case. Close the window rather than killing it: a `TerminateProcess` leaves a recovery journal and
  the next launch offers a recovery that never happened (S4 · 2026-09-24, during I-10's fix).

### Running the suites

- **The x64 test presets run ctest at `-j 8`, so a case that grades a duration must be tagged
  `[run-serial]`** (convention 25), or it measures seven neighbours as well as itself. The
  `bench.*` rows are serial without a tag. A suspected race is reproduced with `-j 1` — and the
  parallel run's `LastTest.log` interleaves cases, so read a failure by its test number. **Two
  tests writing one fixed build-tree path race too**, and no tag finds that: the three `*.openssl`
  script tests are `RUN_SERIAL` for it. Measured 2026-10-28: about 7 min serially, 193 s in parallel.
- **`ctest --preset gates` runs `build/gates` as it was last BUILT, and nothing else builds that tree.** A gate case
  whose expectation is configured from the source -- `gates.mutation_lint.clean_tree`'s command roster -- then
  checks an old expectation against today's gate, and fails for the wrong reason: at Stage 7 T19 it still expected
  Stage 7a's 30 commands against the tree's 43, while the same case passed in both x64 runs. `cmake --build --preset
  gates` before `ctest --preset gates`.
- **A failing `ctest` run's output survives only until the NEXT run**: it is in
  `build\<preset>\Testing\Temporary\LastTest.log`, which every run overwrites. Copy that file before
  re-running anything, or an intermittent failure becomes a failure nobody can explain —
  `platform.durable replace control` failed once on 2026-09-27 — its second unexplained red, the first
  at Stage 3 T10 on 2026-09-15 — was re-run, and its cause could not be recovered (S4 guide §9 item 4).
  The case now prints the failing Win32 call and its `GetLastError`, so keep that output.
- **Every UI case shares ONE `QApplication` when `rawpage_ui_tests.exe` runs whole — and `ctest`,
  one process per case, hides anything a case leaves behind.** Until 2026-09-27 the whole binary died
  (an access violation, `std::bad_alloc`, or no output) in a different case every run: a closed tab's
  pending `deleteLater()` ran in a later case against a destroyed fixture, and two cases leaked the
  application font (S4 guide **I-28**). **Catch2 v3 SHUFFLES by default**, so reproduce a whole-run
  failure with the `Randomness seeded to:` value it printed — `--order rand --rng-seed <n>` — and
  bisect: a subset keeps its relative order under one seed. `tests/ui/main.cpp`'s
  `ProcessStateGuard` (guide A-103) now fails the leaking case itself under `ctest` when a widget
  survives or the application font or font database changes; **what it does not check — the palette,
  the style, translators — can still leak**, so a case that changes one restores it. And **a name
  holding a comma cannot be selected by that name** (convention 2): escape it `\,` or use a wildcard.
- **A DEBUG binary run directly, in a shell that has not dot-sourced `scripts\env.ps1`, prints nothing and
  exits `-1073741515` (0xC0000135, a DLL not found)** — the Qt debug DLLs are not beside it — which reads
  like a crash of the suite and is not a test result at all; the release binaries happened to start (S5 T8,
  running `rawpage_ui_tests.exe` whole). Source the environment first.
- **A suite that passes every case and exits 1 saying *THREAD STORAGE READ AFTER IT WAS FREED*** has a thread that faulted as it
  ended (Stage 8 guide **I-15**, convention 26): a `std::thread` that used Qt, in a test as in the product, or a `thread_local`
  with a destructor. Windows swallows such a fault, so only `tests/support/ThreadStorageCheck` and `gdb` ever show one. Before
  2026-12-05 the product's own threads did it, and a binary of then stops under `gdb` in `Qt6Core.dll`.
- **A `Qt::UniqueConnection` on a LAMBDA slot is a debug-only fail-fast and a release-only
  silence** — `x64-debug` catches what `x64-release` reports green over, which is one reason the
  two presets are not interchangeable (S4 guide **I-09**).
- **A failed Catch2 `CHECK` on two `QByteArray`s crashes the reporter** while it prints them — compare
  SHA-256 hex strings instead (S3 guide I-09). **So does one on two large `std::vector`s** — a picture's million samples
  (S8 T12's planted controls: the log stopped at 29 KB with no summary line, and the plant read as *no case ran*); compare
  a COUNT of differing elements.
- **A file held open by a viewer breaks a writer part-way.** A probe output open in a PDF viewer makes
  the A4 probe's write fail — close `build\<preset>\a4-probe\` files before running the suite (S3
  T3) — and a corpus PDF held open makes `make-corpus.py` stop with `PermissionError` (S3 T1).

### Writing a case that composes the product

- **Point `Options::recoveryRoot` AND the session root at scratch directories**, or the suite writes
  into — and is offered — the recoveries of whoever runs it (S3 T11), and a quit inside the suite
  writes their session (S4 guide A-79).
- **A widget case that closes a document must flush `QEvent::DeferredDelete` before its fixture goes.**
  The tab's destructor closes its handle on whatever backend is at that address (S3 T10).

### Planted controls

- **A plant on a `ui/` file rebuilt through one test target leaves the other binaries that link
  `rawpage_ui` stale.** Rebuild everything before a full run (S3 T11).
- **A plant restored by moving a backup back leaves ninja's build stale** — touch the restored file
  (S3 T5). And `--target checks` rebuilds no test binary, so a control restored before a `ctest` run
  is still in the binaries until a real build (measured 2026-09-18).
- **A plant that does not COMPILE leaves the previous binary in place, and the case passes over it.**
  `-Werror` turns a plant's unused function or variable into a failed build; a script that greps the
  build's last lines for an error word misses it, runs the old binary and records *stayed green*. Read
  the build's exit code (S5 T12: three of the first batch's plants did this, and the batch was
  re-run). And a plant script that is KILLED skips its own restore — check `git diff` after one.
- **A Catch2 filter that matches NO case exits non-zero, which a plant runner reads as *fired*.** A
  test name holding `[` (read as a tag) or `'`, handed to the binary through Windows' argument quoting,
  matched nothing and printed *"No test cases matched"* — five of S5 T13's first plants "fired" that way.
  Filter by tag or by a `*wildcard*`, and refuse a run whose output has neither a `test cases:` line nor
  `All tests passed (... test cases)` — an ALL-GREEN run prints only the second, so a runner that
  requires the first reports a plant that stayed green as *no case ran* (S6 T11's P7).
- **A gate case that repeats `EXPECT_MATCH` or `EXPECT_NOT_MATCH` asserts every one of them only since
  S5 T13** (S5 guide I-09): before, `cmake_parse_arguments` kept the last and two cases had each been
  checking one of two clauses. A plant that fails `clean_tree` and not the case written for it is the sign.
- **Never run plants while another preset builds** — the other build may compile the planted source.
  At Stage 7 T11 (2026-11-10) an `x64-debug` build and suite ran beside the release plants, and ninja's
  dry run afterwards showed the debug objects of every planted file older than the restored sources,
  so that suite's green could not be trusted and both were re-run whole. After plants, run `ninja -C
  build/<preset> -n` for each preset and re-run any suite whose build overlapped them.

### Running `rawpage.exe` from PowerShell

- **PowerShell does not wait on a GUI-subsystem binary**, so `$LASTEXITCODE` after `& .\rawpage.exe`
  reads the *previous* command's — use `Start-Process -Wait -PassThru` and read `.ExitCode`.
- **The same missing wait garbles the terminal**: the prompt is drawn before the product's log, and
  PSReadLine redraws it on the next key at the line it remembers, so the log is overwritten in place —
  launch a walk's build with `.\scripts\run.ps1 <args>` (`-Preset x64-debug` for the debug one), which
  waits (Stage 6 guide **I-35**) and reports a non-zero exit code even when a Ctrl+C ended it
  (**I-51**). **Never with `Start-Process -NoNewWindow`**: that hands the child the console's handles,
  so `app/main.cpp` never calls `AttachConsole` and a Ctrl+C never reaches it (measured 2026-10-22). A
  Ctrl+C in the console asks the product to close its windows; a second while the first waits ends it
  (`app/ConsoleInterrupt.h`).
- **PowerShell's pipeline captures none of its output**: `$out = & .\rawpage.exe` captures nothing;
  read a diagnostic through `cmd` redirection (S4 guide A-05, at T14).
- **An ordinary launch runs an event loop and does not return**; `--dump-ui-strings` is the switch
  that composes everything and exits. The three switches that compose the product —
  `--dump-ui-strings`, `--print-screen-metrics`, `--list-actions` — **do not claim the single-instance
  bus**, so they answer whether or not a window is open (`Intent::composesAndExits()`, S2 issue
  **I-27**); before 2026-09-13 they forwarded and printed nothing, and a walker with the product open
  got an empty answer and an exit code of 0. **Their effective chords include the user's own
  overrides** (*"shortcuts: N of N user overrides applied"* in the log), so `--list-actions` is not a
  clean read of the defaults — `tst_keybindings` holds `Features.md` §8 against
  `KeyBindingDefaults.def`.

### The real desktop

- **Run ONLY the tagged real-desktop cases on `QT_QPA_PLATFORM=windows`, and ask the user to keep
  their hands off the desktop while they run** (*Commands → Test targets*). Stage 5's A-50 `[D5-10]`
  and Stage 7's A-55 `[D7-13]` **own the SYSTEM clipboard** — each replaces what the user had copied,
  and a copy made elsewhere while it runs is what it would read. An offscreen suite such as `[shell]`
  run there **opens a real *Open PDF* dialog and waits** — offscreen the product refuses to prompt, on a
  real platform it prompts — and these cases create real windows, so a pointer passing over them
  changes what they see. Both happened on 2026-09-27: a moving mouse dismissed the dialog and failed an
  assertion, and the next run hung until its test process was stopped (S4 guide A-96's run).
- **A chord another program holds as a system-wide hotkey never reaches the product**, and the
  suite cannot see it. Every widget case sends its `QKeyEvent` straight to the widget, below Windows'
  input queue. On this machine the NVIDIA App's overlay held `Alt+R`, so the find bar's regex toggle
  acted as a bare `Alt` in M-06's walk (S5 guide **I-17**, 2026-10-03); it held `Ctrl+Alt+M` too, the
  sticky note's chord, and other programs held other `Ctrl+Alt` chords at times (S6 guide **I-23**,
  2026-10-20). **Sweep a walk's chords before handing it over**, not after a dead key. When a walker
  reports a chord that does nothing, try `RegisterHotKey` on it first: `ERROR_HOTKEY_ALREADY_REGISTERED`
  (1409) means another program owns it. A real-input reproduction is `SendInput` into a window on the
  `windows` platform, with the user's hands off the desktop.
- **A paint checked at a whole scale says nothing about this machine's screens, which run at 150 %.**
  A widget whose edge falls between device pixels (logical x 793 → device 1189.5) loses a hairline
  drawn on that edge to clipping, while a grab of the widget alone, `ctest`'s offscreen scale of 1, a
  `windows`-platform test process (not per-monitor DPI-aware, so also 1) and `QT_SCALE_FACTOR=1.5`
  (which landed on a whole pixel) all show it (S5 guide **A-123**, 2026-10-03). Reproduce the product's
  scale with `QT_QPA_PLATFORM=windows:dpiawareness=2`, or render into an image at 1.5 at an odd
  logical offset, as A-123's case does.
- **Offscreen font metrics are about twice the `windows` platform's** (an average character 12 px
  against 6, measured at S5 T14), and **a program that composes the product without
  `app::Application::loadTranslators` lays its widgets out in catalog KEYS** — so a width measured
  offscreen is not Windows' width. Both put the find bar's minimum at thousands of pixels in
  `bench_surface` before the real defect under them, S5 guide **I-10**, was measured on
  `QT_QPA_PLATFORM=windows`. Claim a size from that platform.
- **A probe edited from a walk's PDF keeps that file's `/ID`, and Acrobat answers otherwise for it.**
  Acrobat's search gave 0 for a page it found in the same file with a new `/ID`, and 0 for a found
  Edge file once given the walk file's `/ID` (Stage 8c guide **I-06**, 2026-12-27); why is not known.
  Every probe made from the walk's file over three days was void for it, and the first twelve
  pointed the search away from the cause. **Give every reader probe a new `/ID`** (pypdf: set the
  writer's `_ID` before writing) and its file name as `/Title`, so Acrobat's tab names it.

### Measuring

- **A bench that measures the product must print the dpi and the viewport it actually reached** —
  `bench_surface` took the wrong measurement twice before the right one (S4 guide A-72).
- **This machine reads at two speeds, and moves between them by itself** -- the same binary's viewer on `text-900.pdf`
  p95 14.0 ms and 18.0 ms an hour apart, and once within one run (Stage 8 T2; Stage 7 T3 met the same two). So every graded
  column needs its control beside it, **read the control first**, and a figure from another hour is compared only through it. The cause is
  not established; it is not the process's priority, the half of the processor it runs on, or the clock (tried 2026-12-04). Process
  Lasso's ProBalance lowered each test and bench process's priority until the user turned it off that day; its log is
  `%ProgramData%\ProcessLasso\logs`.
- **Write a bench's output to a FILE, and run one at a time**: a pipeline cut short by
  `Select-Object -First` leaves the bench RUNNING, and two at once skew each other's figures (S5 T3).
- **A hidden window's page views still ask for tiles.** A hidden comparison window's panes held 65
  tiles each (S5 T14), so hiding a window is not a way to keep its requests out of a measurement.
