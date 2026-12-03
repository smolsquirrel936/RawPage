#!/usr/bin/env python3
"""A synthetic CFF (Compact Font Format) builder, for the corpus's /FontFile3 fonts. Stage 8 T1.

WHY. Stage 8 subsets embedded fonts (`Stage8-SaveExport-Plan.md` D8-15), and half of what a real
document embeds is CFF: a name-keyed program as /Type1C, a CID-keyed one as /CIDFontType0C. No corpus
file held either, and D2-11 says every corpus byte is ours -- so the two forms are built here, over the
same rectangle outlines `fontenc.py` draws with.

WHAT IS EXERCISED. The header, the five INDEX structures, a Top DICT with every offset it needs, a
predefined-or-own charset, Type 2 charstrings (`rmoveto`, `hlineto`, `endchar`, widths against
`defaultWidthX`), a Private DICT; and, in the CID-keyed form, /ROS, an /FDArray of one font DICT and an
/FDSelect of one range.

WHAT IS DELIBERATELY CRUDE. No curves, no hints, no subroutines -- a subsetter that mishandles a shared
subroutine is not caught by these fonts, and `corpus/PROVENANCE.md` says so.

DETERMINISM. Integers only; every offset is written in the five-byte form, so no offset's size depends
on its value and the layout is fixed in one pass.
"""

import fontenc

# The standard strings (Adobe Technical Note 5176, Appendix A) the block face's glyph names use.
_STANDARD_SID = {" ": 1, ",": 13, "-": 14, ".": 15, "/": 16, ":": 27}
_STANDARD_SID.update({str(digit): 17 + digit for digit in range(10)})
_STANDARD_SID.update({chr(65 + index): 34 + index for index in range(26)})
_STANDARD_NAME = {" ": "space", ",": "comma", "-": "hyphen", ".": "period", "/": "slash", ":": "colon",
                  "0": "zero", "1": "one", "2": "two", "3": "three", "4": "four", "5": "five",
                  "6": "six", "7": "seven", "8": "eight", "9": "nine"}
_FIRST_OWN_SID = 391


def glyph_name(glyph, character):
    """What /Differences calls glyph `glyph`: the standard name, or `g` and its number."""
    if character in _STANDARD_NAME:
        return _STANDARD_NAME[character]
    if len(character) == 1 and "A" <= character <= "Z":
        return character
    return "g%03d" % glyph


def _index(items):
    """An INDEX: count, offset size, offsets from 1, data. Empty is the two-byte count alone."""
    if not items:
        return b"\x00\x00"
    offsets = [1]
    for item in items:
        offsets.append(offsets[-1] + len(item))
    size = 1 if offsets[-1] < 0x100 else (2 if offsets[-1] < 0x10000 else 3)
    out = len(items).to_bytes(2, "big") + bytes([size])
    out += b"".join(offset.to_bytes(size, "big") for offset in offsets)
    return out + b"".join(items)


def _dict_int(value):
    """An integer operand in its five-byte form, whatever its value (module docstring)."""
    return bytes([29]) + (value & 0xFFFFFFFF).to_bytes(4, "big")


def _charstring_number(value):
    if -107 <= value <= 107:
        return bytes([value + 139])
    if 108 <= value <= 1131:
        value -= 108
        return bytes([247 + (value >> 8), value & 0xFF])
    if -1131 <= value <= -108:
        value = -value - 108
        return bytes([251 + (value >> 8), value & 0xFF])
    return bytes([28]) + (value & 0xFFFF).to_bytes(2, "big")


def _charstring(rectangles, advance, default_width):
    """One glyph. A width is written before the first operator only when it is not the default."""
    out = bytearray()
    if advance != default_width:
        out += _charstring_number(advance)                # nominalWidthX is 0
    x = y = 0
    for x0, y0, x1, y1 in rectangles:
        out += _charstring_number(x0 - x) + _charstring_number(y0 - y) + bytes([21])   # rmoveto
        # right, up, left: counter-clockwise, the direction a PostScript outline fills in.
        out += (_charstring_number(x1 - x0) + _charstring_number(y1 - y0)
                + _charstring_number(x0 - x1) + bytes([6]))                            # hlineto
        x, y = x0, y1
    out.append(14)                                        # endchar
    return bytes(out)


def build(glyphs, ps_name, advances, cid=False):
    """Assemble a CFF font set of one font over [(character, rectangles)], glyph 0 .notdef added here.
    `cid` makes it CID-keyed with CID = glyph number. Returns the bytes."""
    default = max(set(advances), key=advances.count)
    entries = [("", [(60, 0, 140, 700), (60, 620, 560, 700), (480, 0, 560, 700), (60, 0, 560, 80)],
                default)]
    entries += [(character, rects, advance) for (character, rects), advance in zip(glyphs, advances)]
    charstrings = _index([_charstring(rects, advance, default) for _, rects, advance in entries])

    boxes = [rect for _, rects, _ in entries for rect in rects]
    bbox = (min(r[0] for r in boxes), min(r[1] for r in boxes),
            max(r[2] for r in boxes), max(r[3] for r in boxes))

    strings = []
    if cid:
        strings = [b"Adobe", b"Identity"]
        # Format 2: one range, CID 1 ... count-1, each glyph's CID its own number.
        charset = bytes([2]) + (1).to_bytes(2, "big") + (len(entries) - 2).to_bytes(2, "big")
    else:
        charset = bytearray([0])
        for glyph, (character, _, _) in enumerate(entries):
            if glyph == 0:
                continue
            if character in _STANDARD_SID:
                sid = _STANDARD_SID[character]
            else:
                sid = _FIRST_OWN_SID + len(strings)
                strings.append(glyph_name(glyph, character).encode("ascii"))
            charset += sid.to_bytes(2, "big")
        charset = bytes(charset)

    private = _dict_int(default) + bytes([20]) + _dict_int(0) + bytes([21])
    head = b"\x01\x00\x04\x04" + _index([ps_name.encode("ascii")])
    tail = _index(strings) + _index([])                   # strings, then no global subroutines

    def top(charset_at, charstrings_at, private_at, fdarray_at, fdselect_at):
        out = b""
        if cid:
            out += _dict_int(_FIRST_OWN_SID) + _dict_int(_FIRST_OWN_SID + 1) + _dict_int(0) + b"\x0c\x1e"
        out += b"".join(_dict_int(v) for v in bbox) + bytes([5])
        out += _dict_int(charset_at) + bytes([15]) + _dict_int(charstrings_at) + bytes([17])
        if cid:
            out += _dict_int(len(entries)) + b"\x0c\x22"                         # CIDCount
            out += _dict_int(fdarray_at) + b"\x0c\x24" + _dict_int(fdselect_at) + b"\x0c\x25"
        else:
            out += _dict_int(len(private)) + _dict_int(private_at) + bytes([18])
        return out

    base = len(head) + len(_index([top(0, 0, 0, 0, 0)])) + len(tail)
    charset_at = base
    charstrings_at = charset_at + len(charset)
    private_at = charstrings_at + len(charstrings)
    fdselect = bytes([3]) + (1).to_bytes(2, "big") + (0).to_bytes(2, "big") + bytes([0]) \
        + len(entries).to_bytes(2, "big")
    fdselect_at = private_at + len(private)
    fdarray_at = fdselect_at + len(fdselect)
    out = head + _index([top(charset_at, charstrings_at, private_at, fdarray_at, fdselect_at)]) + tail
    out += charset + charstrings + private
    if cid:
        font_dict = _dict_int(len(private)) + _dict_int(private_at) + bytes([18])
        out += fdselect + _index([font_dict])
    return out


def block_font(ps_name, cid=False, advances=None):
    """`fontenc.block_font`'s 200 glyphs as CFF."""
    glyphs = fontenc.block_glyphs()
    return build(glyphs, ps_name, advances or [fontenc.BLOCK_ADVANCE] * len(glyphs), cid)


def selfcheck(font, cid):
    """Read the font back with fontTools when it is importable -- another implementation's reading of
    every structure above -- and say so when it is not (CLAUDE.md convention 7)."""
    try:
        from io import BytesIO

        from fontTools.cffLib import CFFFontSet
        from fontTools.pens.boundsPen import BoundsPen
    except ImportError:
        return "cff self-check SKIPPED (fontTools not importable)"
    fonts = CFFFontSet()
    fonts.decompile(BytesIO(font), None)
    top = fonts[0]
    strings = top.CharStrings
    order = top.charset
    if len(order) != fontenc.BLOCK_GLYPHS + 1 or hasattr(top, "ROS") != cid:
        raise AssertionError("fontTools reads %d glyphs, ROS %s" % (len(order), hasattr(top, "ROS")))
    for glyph, (_, rectangles) in enumerate(fontenc.block_glyphs(), 1):
        pen = BoundsPen(None)
        charstring = strings[order[glyph]]
        charstring.draw(pen)
        wanted = (min(r[0] for r in rectangles), min(r[1] for r in rectangles),
                  max(r[2] for r in rectangles), max(r[3] for r in rectangles)) if rectangles else None
        if pen.bounds != wanted:
            raise AssertionError("glyph %d is drawn at %r, not %r" % (glyph, pen.bounds, wanted))
    return "cff self-check ok (fontTools drew all %d glyphs where they were written)" % (len(order) - 1)


if __name__ == "__main__":
    for is_cid in (False, True):
        data = block_font("RawPageCorpusBlockCFF", is_cid)
        assert data == block_font("RawPageCorpusBlockCFF", is_cid), "not deterministic"
        print("%-9s %6d bytes; %s" % ("CID-keyed" if is_cid else "by name", len(data),
                                      selfcheck(data, is_cid)))
