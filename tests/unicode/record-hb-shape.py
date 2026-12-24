"""Records Stage 8c guide A-11's reference shapings: four strings shaped by HarfBuzz's own Python binding
(uharfbuzz), on tests/fonts/' faces, with the direction and script `core/text/TextShaper` sets and no language.

    python tests/unicode/record-hb-shape.py <folder holding uharfbuzz>

Prints C++ rows for tests/unit/tst_textshaper.cpp: glyph id, cluster (UTF-16 index; every string is in the BMP),
x advance, x offset and y offset in font units, in HarfBuzz's output order (display order for right to left).
The versions it ran with are printed first; tst_textshaper.cpp quotes them beside the table.
"""
import os
import sys

sys.path.insert(0, sys.argv[1])
import uharfbuzz as hb  # noqa: E402

FONTS = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "fonts")
CASES = [
    ("arabic", "RawPageTestSans-Regular.ttf", "\u0645\u0631\u062d\u0628\u0627", "rtl", "Arab"),
    ("devanagari", "NotoSansDevanagari-Regular.ttf", "\u0915\u094d\u0937", "ltr", "Deva"),
    ("thai", "NotoSansThai-Regular.ttf", "\u0e19\u0e49\u0e33", "ltr", "Thai"),
    ("hebrew", "RawPageTestSans-Regular.ttf", "\u05e9\u05b8\u05c1\u05dc\u05d5\u05b9\u05dd", "rtl", "Hebr"),
]
print("// uharfbuzz", hb.__version__, "-- HarfBuzz", hb.version_string())
for name, file, text, direction, script in CASES:
    with open(os.path.join(FONTS, file), "rb") as f:
        face = hb.Face(f.read())
    font = hb.Font(face)
    upem = face.upem
    font.scale = (upem, upem)
    buf = hb.Buffer()
    buf.add_str(text)
    buf.direction = direction
    buf.script = script
    hb.shape(font, buf)
    print("// %s: %s, %s, %s, upem %d" % (name, file, direction, script, upem))
    for info, pos in zip(buf.glyph_infos, buf.glyph_positions):
        print("    {%d, %d, %d, %d, %d}," % (info.codepoint, info.cluster, pos.x_advance, pos.x_offset, pos.y_offset))
