# tests/unicode — Unicode's own conformance data, and recorded shapings

Read by `tests/unit/tst_textshaper.cpp` (Stage 8c T3, `claude-plan/Stage8c-Scripts-Plan.md` D8c-4). **Test data,
never shipped**: nothing under `app/`, `core/`, `pdf/`, `platform/` or `ui/` names this folder.

| File | What | From | Licence |
|---|---|---|---|
| `BidiCharacterTest.txt.gz` | UAX #9's conformance test: 91,670 lines, each a string, its paragraph direction, the resolved paragraph level, each character's resolved level and the display order (Stage 8c guide A-09) | **The copy ICU 78.3 tests itself against**: `icu4c/source/test/testdata/BidiCharacterTest.txt` of the `icu4c-78.3-sources.tgz` vcpkg built (its own header reads `BidiCharacterTest-6.3.0.txt`; ICU keeps the file current with its Unicode version and the header was not updated) — the reference for "the ICU version linked", which the guide asks for. SHA-256 of the uncompressed file begins `43d471a2632385d4` | Unicode License V3 (`Unicode-3.0`), the file's own header |
| `shaper-seeds/` | `fuzz_text_shaper`'s seeds (Stage 8c guide A-13): each line of `tests/fonts/samples.txt`, and all of them, behind one option byte (`tests/fuzz/TextShaperFuzzBody.h` says what it means; a printable one, so each seed stays a text file). The replay in `tst_textshaper.cpp` counts fifteen | Written for Stage 8c T3 from `samples.txt` | As `samples.txt` |
| `record-hb-shape.py` | Records A-11's reference shapings with HarfBuzz's own Python binding, `uharfbuzz`, installed for the purpose outside the user's site; its output is pasted into `tst_textshaper.cpp` with the versions it printed | Written for Stage 8c T3 | RawPage's |

`BidiCharacterTest.txt.gz` is `gzip -9 -n` (no name, no time), so the same text gives the same bytes. To replace it with
another ICU's copy, re-run that over the new file and update the SHA-256 above.
