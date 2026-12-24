# tests/fonts — the faces the Linux suites draw with

Stage 8c T1 (`claude-plan/Stage8c-Scripts-Plan.md`, Q1 and D8c-3). **The product draws with Windows' own faces**; a
Linux job has none, so `core/text/`'s portable cases lend these under the families of the plan's table (D8c-3a).
**A test's faces, never the product's**: nothing under `app/`, `core/`, `pdf/`, `platform/` or `ui/` names this folder.

Every face is **Noto, under the SIL Open Font License 1.1** — [`OFL.txt`](./OFL.txt), copied from
`google/fonts`'s `ofl/notosans/OFL.txt`. Each file's own copyright and licence records are kept.

| File | Script | From | Changed |
|---|---|---|---|
| `RawPageTestSans-Regular.ttf` | Latin, Greek, Cyrillic, Armenian, Georgian, Hebrew, Arabic — lent as **Segoe UI** | `notofonts.github.io`, `fonts/<family>/hinted/ttf/`: `NotoSans`, `NotoSansArmenian`, `NotoSansGeorgian`, `NotoSansHebrew`, `NotoSansArabic` | **Merged** into one face, hinting taken out (five fonts' programs do not merge), **renamed** |
| `NotoSansDevanagari-Regular.ttf` | Devanagari — lent as **Nirmala UI** | the same, `NotoSansDevanagari` | No — whole, as published |
| `NotoSansThai-Regular.ttf` | Thai — lent as **Leelawadee UI** | the same, `NotoSansThai` | No |
| `RawPageTestCJKSC-Regular.ttf` | Simplified Chinese — lent as **Microsoft YaHei** | `google/fonts`, `ofl/notosanssc/NotoSansSC[wght].ttf` | Fixed at weight 400, cut to `samples.txt` and ASCII, **renamed** |
| `RawPageTestCJKTC-Regular.ttf` | Traditional Chinese — lent as **Microsoft JhengHei** | the same, `notosanstc` | The same |
| `RawPageTestCJKJP-Regular.ttf` | Japanese — lent as **Yu Gothic** | the same, `notosansjp` | The same |
| `RawPageTestCJKKR-Regular.ttf` | Korean — lent as **Malgun Gothic** | the same, `notosanskr` | The same |

**Why one merged face**: the plan's table gives seven scripts to one Windows family, Segoe UI, which covers them all in
one face; the stand-in lends this face under that name, so a Linux case exercises the table as written.

**Why the modified faces are renamed**: the CJK faces' copyright line reserves the font name *Source* (Adobe's), and
OFL's condition 3 keeps a modified version from carrying a reserved name. Every merged or cut file is a modified
version, so it carries neither *Noto* nor *Source* — `RawPage Test Sans`, `RawPage Test CJK <region>`.

**What a case may draw**: any character the merged face and the two whole faces hold; for the CJK faces, **only `samples.txt`'s characters
and printable ASCII** — anything else is `.notdef`. Measured 2026-12-24: each line of `samples.txt` is covered whole by
its script's face.

**Reproducing them**: `python tests/fonts/make-test-fonts.py <download-dir>` fetches and writes; with `--check` it
asserts the files here are what it makes (*"test fonts: ok, 7 files equal what the script makes"*, twice, 2026-12-24,
fontTools 4.61.1 — after three fixes for bytes that moved between runs: the save time, the merger's two stamps, and
Python's per-run hash seed, which the script now fixes at 0). Upstream moves, so `--check` against a later download may differ; the files here are the record.
