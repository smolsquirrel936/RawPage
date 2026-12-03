#!/usr/bin/env python3
"""A JBIG2 encoder for one bitmap as one generic region, for the corpus's /JBIG2Decode streams. Stage 8 T1.

WHY. `/JBIG2Decode` is declared by `pdf/cos/filters/` and decodes nothing -- the one usable open decoder
is AGPL (Stage 2 guide I-06) -- and Stage 8 answers it with PDFium's decoder rather than one of ours
(`Stage8-SaveExport-Plan.md` D8-14). That needs a JBIG2 stream, and D2-11 says every corpus byte is
ours.

WHAT IT WRITES. The EMBEDDED form a PDF carries (ITU-T T.88 Annex D.3): no file header, no end-of-page
or end-of-file segment, two segments -- page information, and one immediate lossless generic region
covering the page -- coded either way a generic region may be:

  * `mmr=True`  -- the T.6 coding of `corpus/ccitt.py`, which T.88 takes over unchanged;
  * `mmr=False` -- the arithmetic coding real encoders use: template 0 with its four nominal adaptive
                   pixels, over `jpxenc.py`'s MQ coder, which JPEG 2000 took from JBIG2.

WHAT IT DOES NOT. No symbol dictionaries, no text or halftone regions, no refinement: a scanner that
compresses by matching letters writes those, and nothing here reaches them.

NO SELF-CHECK, and that is said rather than skipped: there is no second JBIG2 decoder a developer's
Python has. The check is `render.export labels ...`, where PDFium decodes both streams and the pixels are
compared with the same bitmap in Group 4 -- and with its control.
"""

import ccitt
import jpxenc

# T.88 figure 3: template 0's fixed pixels, then its four adaptive ones at their nominal places, as
# (dx, dy). The order only numbers the contexts, which all start alike, so it does not reach the bytes.
_TEMPLATE_0 = [(-1, -2), (0, -2), (1, -2), (-2, -1), (-1, -1), (0, -1), (1, -1), (2, -1),
               (-4, 0), (-3, 0), (-2, 0), (-1, 0), (3, -1), (-3, -1), (2, -2), (-2, -2)]
_ADAPTIVE = [(3, -1), (-3, -1), (2, -2), (-2, -2)]


def _segment(number, kind, data):
    """A segment header on page 1 referring to no other segment, and its data."""
    return number.to_bytes(4, "big") + bytes([kind, 0x00, 0x01]) + len(data).to_bytes(4, "big") + data


def _arithmetic(bitmap, width, height):
    encoder = jpxenc.MQEncoder(context_count=1 << 16)
    encoder.contexts = [(0, 0)] * (1 << 16)               # JPEG 2000's three odd initial states are not JBIG2's
    for y in range(height):
        for x in range(width):
            context = 0
            for dx, dy in _TEMPLATE_0:
                px, py = x + dx, y + dy
                bit = bitmap[py * width + px] if 0 <= px < width and py >= 0 else 0
                context = (context << 1) | bit
            encoder.encode(context, bitmap[y * width + x])
    return encoder.finish() + b"\xff\xac"


def encode(bitmap, width, height, mmr):
    """`bitmap` is a flat row-major list of 0 (white) and 1 (black)."""
    if len(bitmap) != width * height:
        raise ValueError("bitmap is %d pixels, expected %d" % (len(bitmap), width * height))
    page = (width.to_bytes(4, "big") + height.to_bytes(4, "big") + bytes(8)
            + bytes([0x01]) + bytes(2))                   # no resolution; lossless; not striped
    region = width.to_bytes(4, "big") + height.to_bytes(4, "big") + bytes(8) + bytes([0x00])
    if mmr:
        region += bytes([0x01]) + ccitt.encode(bitmap, width, height, k=-1)
    else:
        region += bytes([0x00]) + b"".join(
            bytes([dx & 0xFF, dy & 0xFF]) for dx, dy in _ADAPTIVE) + _arithmetic(bitmap, width, height)
    return _segment(0, 48, page) + _segment(1, 39, region)


if __name__ == "__main__":
    W, H = 48, 32
    bits = [1 if (x // 5 + y // 4) % 2 and 4 < x < 40 else 0 for y in range(H) for x in range(W)]
    for mmr in (True, False):
        blob = encode(bits, W, H, mmr)
        assert blob == encode(bits, W, H, mmr)
        print("%-10s %4d bytes for %dx%d" % ("MMR" if mmr else "arithmetic", len(blob), W, H))
