#!/usr/bin/env python3
"""Generates Stage 8's corpus -- the fixtures in `export/` and their GROUND TRUTH in
`labels/export-*.json` (`Stage8-SaveExport-Plan.md` section 5.2, decision D8-34).

WHAT THESE FILES ARE FOR. Stage 8 gets documents OUT: smaller, to a standard, on paper, into another
program. Each of those can quietly lose something, so a fixture here carries the thing that would be
lost and its label says what it was -- the glyph shown only inside a tiling pattern, the image drawn
small on one page and full width on another, the byte count of a superseded revision, the XMP property
nobody's schema names, the sentence that was bold.

A LABEL IS WRITTEN BY THE CODE THAT DREW THE PAGE, never read back from the file: an image's entry holds
the samples it was made from, a font's the glyphs each place shows, a content stream's the operators it
was joined from. `fixturecheck.py`'s `check_export` then holds every claim to the bytes, and
`render.export labels ...` holds what only an engine can say -- what the JBIG2 streams decode to, which
glyphs are drawn, what text comes back (guide case A-15).

WHAT THE `conform/good-*` FILES CLAIM, AND WHO SAYS SO. Each is written to be PDF/A-1b, 2b or 3b, or
PDF/X-1a or X-4. The three PDF/A files are judged by veraPDF in CI (`tests/gates/check-verapdf.py`,
guide case A-16) and are to be believed only there. NOTHING but the standard's text has judged the two
PDF/X files: no free validator exists (the plan's P-5).

DETERMINISM. No clock, no `random`, no `zlib.compress`, no floating-point function beyond `math.sqrt`.

WHAT THIS DOES NOT CLAIM. These are documents we generated. The embedded fonts are 200 rectangle glyphs
without curves, hints or subroutines; the images are drawn by arithmetic; the report, the invoice and the
slides are what we imagine one to look like.

    python corpus/make-export.py             # write every file this generator owns
    python corpus/make-corpus.py --verify    # prove they regenerate byte-identically
"""

import hashlib
import importlib.util
import json
import math
import pathlib
import re
import sys
from xml.sax.saxutils import escape

ROOT = pathlib.Path(__file__).resolve().parent
sys.path.insert(0, str(ROOT))

import ccitt                                                          # noqa: E402
import cffenc                                                         # noqa: E402
import fontenc                                                        # noqa: E402
import iccenc                                                         # noqa: E402
import jbig2enc                                                       # noqa: E402
import jpegenc                                                        # noqa: E402
import jpxenc                                                         # noqa: E402
import pdfbuild as pb                                                 # noqa: E402


def _load(filename):
    spec = importlib.util.spec_from_file_location(
        "_export_" + filename.replace("-", "_").replace(".py", ""), ROOT / filename)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


_TEXT = _load("make-text.py")
_ANNOTS = _load("make-annots.py")
width = _TEXT.width
wrap = _TEXT.wrap

GENERATOR = "corpus/make-export.py"
A4 = pb.A4
FILES = {}


def generator(name):
    def register(function):
        FILES[name] = function
        return function
    return register


def label_name(fixture):
    """`conform/good-a1b.pdf` -> `labels/export-conform-good-a1b.json`."""
    return "labels/export-" + fixture.replace("/", "-").replace(".pdf", ".json")


def r3(value):
    return round(value, 3)


def sha(data):
    return hashlib.sha256(bytes(data)).hexdigest()


def label_bytes(name, body):
    out = {"file": "export/" + name, "generator": GENERATOR}
    out.update(body)
    return (json.dumps(out, ensure_ascii=False, indent=1) + "\n").encode("utf-8")


def text_op(x, y, size, text, font=b"/F1"):
    return pb.show_text(x, y, size, text, font)


class Doc:
    """One fixture under construction: two base-14 faces, pages in order, a catalog."""

    def __init__(self, version="1.7", base14=True):
        self.pdf = pb.Pdf(version)
        self.parent = self.pdf.reserve()
        self.pages = []
        self.faces = []
        # Stage 8 guide I-26: the page's /Resources written on the page tree's node instead, so the page inherits them.
        self.resources_on_parent = False
        self.inherited = None
        if base14:
            self.faces = [(b"/F1", pb.ref(pb.base14(self.pdf, "Helvetica"))),
                          (b"/F2", pb.ref(pb.base14(self.pdf, "Helvetica-Bold")))]

    def fonts(self, extra=()):
        return (b"/Font", pb.dictionary(self.faces + list(extra)))

    def contents(self, ops, compressed=True):
        return pb.content_stream(self.pdf, b"\n".join(ops) + b"\n", compressed)

    def page(self, ops, resources=(), fonts=(), media=A4, extra=(), number=None, contents=None):
        """`resources` are pairs beside /Font. Returns the page's object number."""
        number = number if number is not None else self.pdf.reserve()
        stream = contents if contents is not None else pb.ref(self.contents(ops))
        written = pb.dictionary([self.fonts(fonts)] + list(resources))
        if self.resources_on_parent:
            self.inherited = written
        pairs = [(b"/Type", b"/Page"), (b"/Parent", pb.ref(self.parent)),
                 (b"/MediaBox", pb.rect(0, 0, media[0], media[1]))] + \
                ([] if self.resources_on_parent else [(b"/Resources", written)]) + \
                [(b"/Contents", stream)] + list(extra)
        self.pdf.set(number, pb.dictionary(pairs))
        self.pages.append(number)
        return number

    def catalog(self, extra=()):
        self.pdf.set(self.parent, pb.dictionary([
            (b"/Type", b"/Pages"), (b"/Kids", pb.array([pb.ref(n) for n in self.pages])),
            (b"/Count", pb.num(len(self.pages)))] + ([(b"/Resources", self.inherited)] if self.inherited is not None else [])))
        return self.pdf.add(pb.dictionary(
            [(b"/Type", b"/Catalog"), (b"/Pages", pb.ref(self.parent))] + list(extra)))

    def form(self, bbox, ops, resources=(), extra=(), compressed=True):
        body = b"\n".join(ops) + b"\n" if isinstance(ops, list) else ops
        pairs = [(b"/Type", b"/XObject"), (b"/Subtype", b"/Form"), (b"/BBox", pb.rect(*bbox)),
                 (b"/Resources", pb.dictionary(list(resources)))] + list(extra)
        if compressed:
            body, filter_name = pb.flate(body)
            pairs.append((b"/Filter", filter_name))
        return self.pdf.add_stream(pairs, body)

    def finish(self, name, title, catalog_extra=(), label=None, **how):
        catalog = self.catalog(catalog_extra)
        data = self.pdf.serialize(catalog, pb.info_object(self.pdf, title), **how)
        return data, label_bytes(name, label or {})


# ---------------------------------------------------------------------------------------------
# Images (D8-14, D8-23)
# ---------------------------------------------------------------------------------------------

def photo(w, h):
    """Smooth gradients, a soft disc and a hard-edged frame, as RGB samples."""
    out = bytearray()
    cx, cy, radius = w * 2 // 3, h // 2, h // 4
    for y in range(h):
        for x in range(w):
            if x < 3 or y < 3 or x >= w - 3 or y >= h - 3:
                out += b"\x18\x28\x50"
                continue
            d = (x - cx) ** 2 + (y - cy) ** 2
            glow = max(0, 255 - d * 255 // (radius * radius * 2))
            out += bytes([min(255, 40 + x * 150 // w + glow // 3), min(255, 70 + y * 120 // h + glow // 4),
                          min(255, 160 - x * 60 // w + glow // 5)])
    return bytes(out)


def drawing(w, h):
    """A one-bit drawing: a frame, diagonals, bars of every width. 1 is black."""
    out = []
    for y in range(h):
        for x in range(w):
            frame = x < 2 or y < 2 or x >= w - 2 or y >= h - 2
            bars = h // 8 <= y < h // 3 and (x * x // w) % 9 < 4
            diagonal = y > h // 2 and (x + y) % 23 < 3
            block = h * 3 // 8 <= y < h // 2 and w // 8 <= x < w * 5 // 8
            out.append(1 if frame or bars or diagonal or block else 0)
    return out


def pack_bits(bits, w, invert=False):
    out = bytearray()
    for start in range(0, len(bits), w):
        row = bits[start:start + w] + [0] * (-w % 8)
        if invert:
            row = [1 - b for b in bits[start:start + w]] + [0] * (-w % 8)
        for at in range(0, len(row), 8):
            value = 0
            for bit in row[at:at + 8]:
                value = value * 2 + bit
            out.append(value)
    return bytes(out)


def grey_of(rgb):
    return bytes((299 * rgb[i] + 587 * rgb[i + 1] + 114 * rgb[i + 2]) // 1000
                 for i in range(0, len(rgb), 3))


class Images:
    """The images of one document: each object, what it was made from, and where it is drawn."""

    def __init__(self, doc):
        self.doc = doc
        self.entries = []
        self.by_name = {}

    def add(self, name, w, h, data, pairs, kind, space, bits, filters, decoded, treat, why,
            mask=None, **more):
        """`decoded` is what the filter chain yields, or None where a lossy codec decides. `treat` is
        "recompress" or "leave" -- what D8-14 says an optimizer may do, before any resolution is asked."""
        number = self.doc.pdf.add_stream(
            [(b"/Type", b"/XObject"), (b"/Subtype", b"/Image"), (b"/Width", pb.num(w)),
             (b"/Height", pb.num(h))] + pairs, data)
        entry = {"name": name, "object": number, "width": w, "height": h, "class": kind,
                 "colourSpace": space, "bitsPerComponent": bits, "filter": filters,
                 "encodedSha256": sha(data), "decodedSha256": sha(decoded) if decoded is not None else None,
                 "treatment": treat, "why": why, "softMask": mask, "placements": []}
        entry.update(more)
        self.entries.append(entry)
        self.by_name[name] = entry
        return number

    def draw(self, name, page, x, y, w, h):
        entry = self.by_name[name]
        entry["placements"].append({"page": page, "width": r3(w), "height": r3(h)})
        return b"q %s 0 0 %s %s %s cm /%s Do Q" % (pb.num(w), pb.num(h), pb.num(x), pb.num(y),
                                                   name.encode("ascii"))

    def resources(self, names):
        return (b"/XObject", pb.dictionary([(b"/" + n.encode("ascii"), pb.ref(self.by_name[n]["object"]))
                                            for n in names]))

    def label(self):
        """Adds, per image, the largest it is drawn anywhere: the size D8-14 judges its resolution at."""
        for entry in self.entries:
            if entry["placements"]:
                largest = max(entry["placements"], key=lambda p: p["width"] * p["height"])
                entry["largest"] = dict(largest, pixelsPerInch=r3(entry["width"] / (largest["width"] / 72)))
        return self.entries


def icc_space(pdf):
    """An /ICCBased sRGB colour space object."""
    data, filter_name = pb.flate(iccenc.srgb())
    profile = pdf.add_stream([(b"/N", b"3"), (b"/Alternate", b"/DeviceRGB"), (b"/Filter", filter_name)],
                             data)
    return pdf.add(pb.array([b"/ICCBased", pb.ref(profile)])), profile


@generator("images-every-kind.pdf")
def images_every_kind():
    doc = Doc()
    pdf = doc.pdf
    images = Images(doc)
    w, h = 240, 180
    rgb = photo(w, h)
    grey = grey_of(rgb)
    device = [(b"/ColorSpace", b"/DeviceRGB"), (b"/BitsPerComponent", b"8")]

    blob = jpegenc.encode(w, h, list(rgb), 3)
    jpegenc.selfcheck(w, h, list(rgb), 3, blob, tolerance=110)   # the hard frame rings
    images.add("DctRgb", w, h, blob, device + [(b"/Filter", b"/DCTDecode")], "colour", "DeviceRGB", 8,
               ["DCTDecode"], None, "recompress", "a colour JPEG")
    blob = jpegenc.encode(w, h, list(grey), 1)
    images.add("DctGrey", w, h, blob, [(b"/ColorSpace", b"/DeviceGray"), (b"/BitsPerComponent", b"8"),
                                       (b"/Filter", b"/DCTDecode")], "grey", "DeviceGray", 8,
               ["DCTDecode"], None, "recompress", "a greyscale JPEG")
    cmyk = bytearray()
    for i in range(0, len(rgb), 3):
        c, m, y = 255 - rgb[i], 255 - rgb[i + 1], 255 - rgb[i + 2]
        k = min(c, m, y) // 2
        cmyk += bytes([c - k, m - k, y - k, k])
    blob = jpegenc.encode(w, h, list(cmyk), 4)
    jpegenc.selfcheck(w, h, list(cmyk), 4, blob, tolerance=110)   # the hard frame rings
    images.add("DctCmyk", w, h, blob, [(b"/ColorSpace", b"/DeviceCMYK"), (b"/BitsPerComponent", b"8"),
                                       (b"/Filter", b"/DCTDecode")], "colour", "DeviceCMYK", 8,
               ["DCTDecode"], None, "recompress",
               "a CMYK JPEG with no Adobe marker, its samples as given")

    data, flate = pb.flate(rgb)
    images.add("FlateRgb", w, h, data, device + [(b"/Filter", flate)], "colour", "DeviceRGB", 8,
               ["FlateDecode"], rgb, "recompress", "uncompressed colour behind Flate; drawn small on "
               "page 1 and full width on page 3, so judged at the larger")

    palette = bytes([20, 30, 60, 230, 200, 60, 60, 160, 120, 245, 245, 245])
    indices = bytes(((x // 20) + (y // 20)) % 4 for y in range(h) for x in range(w))
    data, flate = pb.flate(indices)
    images.add("Indexed", w, h, data, [
        (b"/ColorSpace", pb.array([b"/Indexed", b"/DeviceRGB", b"3", pb.hexstring(palette)])),
        (b"/BitsPerComponent", b"8"), (b"/Filter", flate)], "colour", "Indexed/DeviceRGB", 8,
        ["FlateDecode"], indices, "recompress", "a palette over a device space")

    space, _ = icc_space(pdf)
    small = photo(120, 90)
    data, flate = pb.flate(small)
    images.add("IccRgb", 120, 90, data, [(b"/ColorSpace", pb.ref(space)), (b"/BitsPerComponent", b"8"),
                                         (b"/Filter", flate)], "colour", "ICCBased", 8, ["FlateDecode"],
               small, "recompress", "a colour image whose space is an embedded profile")

    rings = [0 if 14 * 14 <= (x - 32) ** 2 + (y - 32) ** 2 <= 24 * 24 else 255
             for y in range(64) for x in range(64)]
    blob = jpxenc.encode(64, 64, rings, 1)
    images.add("Jpx", 64, 64, blob, [(b"/Filter", b"/JPXDecode")], "grey", "from the codestream", 8,
               ["JPXDecode"], None, "recompress", "JPEG 2000, one coding pass (corpus/jpxenc.py)")

    bw, bh = 400, 300
    bits = drawing(bw, bh)
    fax = [(b"/ColorSpace", b"/DeviceGray"), (b"/BitsPerComponent", b"1"),
           (b"/Filter", b"/CCITTFaxDecode")]

    def parms(k, extra=()):
        return [(b"/DecodeParms", pb.dictionary([(b"/K", pb.num(k)), (b"/Columns", pb.num(bw)),
                                                 (b"/Rows", pb.num(bh))] + list(extra)))]
    packed = pack_bits(bits, bw, invert=True)              # /BlackIs1 false: black decodes to 0
    for k in (-1, 4):
        ccitt.selfcheck(ccitt.encode(bits, bw, bh, k=k), bits, bw, bh, k)
    images.add("Group4", bw, bh, ccitt.encode(bits, bw, bh, k=-1), fax + parms(-1), "monochrome",
               "DeviceGray", 1, ["CCITTFaxDecode K=-1"], packed, "recompress", "Group 4 already")
    images.add("Group3Mixed", bw, bh, ccitt.encode(bits, bw, bh, k=4),
               fax + parms(4, [(b"/EndOfLine", b"true")]), "monochrome", "DeviceGray", 1,
               ["CCITTFaxDecode K=4"], packed, "recompress",
               "Group 3 two-dimensional, K > 0: the coding Stage 2's I-06 found no fixture for")

    stencil = [1 if abs(x - 48) + abs(y - 48) < 40 else 0 for y in range(96) for x in range(96)]
    raw = pack_bits(stencil, 96)
    data, flate = pb.flate(raw)
    images.add("Stencil", 96, 96, data, [(b"/ImageMask", b"true"), (b"/Decode", b"[ 1 0 ]"),
                                         (b"/Filter", flate)], "monochrome", "none (a stencil)", 1,
               ["FlateDecode"], raw, "recompress", "a stencil stays a stencil")

    alpha = bytes(min(255, x * 255 // 119) for _ in range(90) for x in range(120))
    data, flate = pb.flate(alpha)
    images.add("SoftMask", 120, 90, data, [(b"/ColorSpace", b"/DeviceGray"), (b"/BitsPerComponent", b"8"),
                                           (b"/Filter", flate)], "grey", "DeviceGray", 8, ["FlateDecode"],
               alpha, "recompress", "the soft mask of Masked: follows its image, drawn by nothing itself")
    data, flate = pb.flate(small)
    images.add("Masked", 120, 90, data, device + [
        (b"/SMask", pb.ref(images.by_name["SoftMask"]["object"])), (b"/Filter", flate)], "colour",
        "DeviceRGB", 8, ["FlateDecode"], small, "recompress", "its soft mask must stay its size",
        mask=images.by_name["SoftMask"]["object"])

    key = bytearray(small)
    for y in range(20, 60):
        for x in range(20, 100):
            key[(y * 120 + x) * 3:(y * 120 + x) * 3 + 3] = b"\xff\x00\xff"
    data, flate = pb.flate(bytes(key))
    images.add("ColourKey", 120, 90, data, device + [(b"/Mask", b"[ 255 255 0 0 255 255 ]"),
                                                     (b"/Filter", flate)], "colour", "DeviceRGB", 8,
               ["FlateDecode"], bytes(key), "leave",
               "a colour-key mask: a lossy codec would move the keyed samples off the key")

    tint = pb.dictionary([(b"/FunctionType", b"2"), (b"/Domain", b"[ 0 1 ]"), (b"/C0", b"[ 0 0 0 0 ]"),
                          (b"/C1", b"[ 1 0 0.2 0.1 ]"), (b"/N", b"1")])
    separation = pdf.add(pb.array([b"/Separation", b"/RawPageTeal", b"/DeviceCMYK", tint]))
    ramp = grey_of(small)
    data, flate = pb.flate(ramp)
    images.add("Separation", 120, 90, data, [(b"/ColorSpace", pb.ref(separation)),
                                             (b"/BitsPerComponent", b"8"), (b"/Filter", flate)],
               "colour", "Separation", 8, ["FlateDecode"], ramp, "leave",
               "a spot colour: its samples are ink, not a device colour")

    inline = photo(24, 18)
    inline_op = (b"q 48 0 0 36 396 300 cm BI /W 24 /H 18 /CS /RGB /BPC 8 /F /AHx ID "
                 + inline.hex().encode("ascii") + b"> EI Q")

    def grid(page, names, top):
        ops = []
        for at, name in enumerate(names):
            x = 48 + (at % 4) * 130
            y = top - (at // 4) * 130
            entry = images.by_name[name]
            draw_w = 48.0
            draw_h = draw_w * entry["height"] / entry["width"]
            if name == "Masked" or name == "ColourKey":
                ops.append(b"0.2 0.2 0.2 rg %s %s 60 10 re f" % (pb.num(x - 6), pb.num(y + 12)))
            if name == "Stencil":
                ops.append(b"0.8 0.2 0.1 rg")
            ops.append(images.draw(name, page, x, y, draw_w, draw_h))
            ops.append(b"0 g " + text_op(x, y - 12, 8, name))
        return ops

    first = ["DctRgb", "DctGrey", "DctCmyk", "FlateRgb", "Indexed", "IccRgb", "Jpx", "Group4"]
    second = ["Group3Mixed", "Stencil", "Masked", "ColourKey", "Separation"]
    title = b"0 g " + text_op(48, 780, 13, "images-every-kind.pdf", b"/F2")
    doc.page([title, text_op(48, 762, 9, "one image of each kind, every one drawn 48 points wide")]
             + grid(0, first, 640), [images.resources(first)])
    doc.page([title, text_op(48, 762, 9, "masks, a spot colour, and an inline image at the right")]
             + grid(1, second, 640) + [inline_op, text_op(396, 288, 8, "inline")],
             [images.resources(second)])
    doc.page([title, text_op(48, 762, 9, "FlateRgb again, 480 points wide: 36 pixels an inch"),
              images.draw("FlateRgb", 2, 48, 360, 480, 360)], [images.resources(["FlateRgb"])])
    return doc.finish("images-every-kind.pdf", "Stage 8 corpus: one image of every kind", label={
        "images": images.label(),
        "inline": [{"page": 1, "width": 24, "height": 18, "colourSpace": "DeviceRGB",
                    "filter": ["ASCIIHexDecode"], "decodedSha256": sha(inline),
                    "drawn": {"width": 48.0, "height": 36.0}}]})


@generator("image-jbig2.pdf")
def image_jbig2():
    """The same drawing three times: JBIG2 coded both ways, and Group 4 as the control PDFium must
    draw alike -- `jbig2enc.py` has no decoder of its own to check itself with. A page each and the same
    place on it: on one page PDFium set the first of them 301 rows high and the others 300, a rounding of
    where they lay, and a comparison of pixels measured that instead of the decoding."""
    doc = Doc()
    images = Images(doc)
    w, h = 400, 300
    bits = drawing(w, h)
    packed = pack_bits(bits, w, invert=True)
    mono = [(b"/ColorSpace", b"/DeviceGray"), (b"/BitsPerComponent", b"1")]
    for name, data, pairs, filters, why in (
            ("Jbig2Mmr", jbig2enc.encode(bits, w, h, True), [(b"/Filter", b"/JBIG2Decode")],
             ["JBIG2Decode"], "a generic region coded as Group 4 is"),
            ("Jbig2Arith", jbig2enc.encode(bits, w, h, False), [(b"/Filter", b"/JBIG2Decode")],
             ["JBIG2Decode"], "a generic region arithmetic-coded, as scanners write one"),
            ("Group4Twin", ccitt.encode(bits, w, h, k=-1), [
                (b"/Filter", b"/CCITTFaxDecode"),
                (b"/DecodeParms", pb.dictionary([(b"/K", b"-1"), (b"/Columns", pb.num(w)),
                                                 (b"/Rows", pb.num(h))]))],
             ["CCITTFaxDecode K=-1"], "the control: the same bitmap in Group 4")):
        images.add(name, w, h, data, mono + pairs, "monochrome", "DeviceGray", 1, filters, packed,
                   "recompress", why)
    names = ["Jbig2Mmr", "Jbig2Arith", "Group4Twin"]
    for at, name in enumerate(names):
        doc.page([text_op(48, 780, 13, "image-jbig2.pdf - %s" % name, b"/F2"), text_op(48, 762, 9, images.by_name[name]["why"]),
                  images.draw(name, at, 48, 540, 240, 180)], [images.resources([name])])
    return doc.finish("image-jbig2.pdf", "Stage 8 corpus: JBIG2 both ways, and its twin",
                      label={"images": images.label(), "sameBitmap": names})


# ---------------------------------------------------------------------------------------------
# Fonts (D8-15)
# ---------------------------------------------------------------------------------------------

BLOCK = {character: glyph for glyph, character in enumerate(fontenc.BLOCK_CHARACTERS, 1)}


def glyph_text(glyph):
    """What a glyph of the block face means: its character, or the number it draws."""
    if glyph <= len(fontenc.BLOCK_CHARACTERS):
        return fontenc.BLOCK_CHARACTERS[glyph - 1]
    return "%03d" % glyph


def descriptor(pdf, ps_name, flags, file_key, program, extra=(), bbox=(0, 0, 600, 700)):
    data, filter_name = pb.flate(program)
    number = pdf.add_stream(list(extra) + [(b"/Filter", filter_name)], data)
    return pdf.add(pb.dictionary([
        (b"/Type", b"/FontDescriptor"), (b"/FontName", pb.name(ps_name)), (b"/Flags", pb.num(flags)),
        (b"/FontBBox", pb.rect(*bbox)), (b"/ItalicAngle", b"0"), (b"/Ascent", b"700"),
        (b"/Descent", b"0"), (b"/CapHeight", b"700"), (b"/StemV", b"100"),
        (file_key, pb.ref(number))])), number


class Face:
    """One embedded form of the block face: its font object, its program, and how a glyph is coded."""

    def __init__(self, pdf, ps_name, form, advances=None, encoded=None, width_shift=None, encoding_written=True):
        """`width_shift` (code, units) and `encoding_written` are the conformance set's (Stage 8 T10): one /Widths entry
        off by that much from the program's advance, and a TrueType font with no /Encoding."""
        self.ps_name = ps_name
        self.form = form
        advances = advances or [fontenc.BLOCK_ADVANCE] * fontenc.BLOCK_GLYPHS
        self.codes = {}
        if form in ("TrueType", "Type1C"):
            if form == "TrueType":
                program = fontenc.block_font(ps_name, advances)[0]
                desc, self.program = descriptor(pdf, ps_name, 32, b"/FontFile2", program,
                                                [(b"/Length1", pb.num(len(program)))])
                self.codes = {glyph: ord(character) for character, glyph in BLOCK.items()}
                encoding = b"/WinAnsiEncoding"
            else:
                program = cffenc.block_font(ps_name, False, advances)
                desc, self.program = descriptor(pdf, ps_name, 32, b"/FontFile3", program,
                                                [(b"/Subtype", b"/Type1C")])
                # A code that is NOT the glyph number and not the character either, for the number
                # glyphs: 161 is glyph 43. A subsetter that takes a code for a glyph is caught here.
                self.codes = {glyph: ord(character) for character, glyph in BLOCK.items()}
                first = len(BLOCK) + 1
                self.codes.update({glyph: 161 + glyph - first for glyph in range(first, first + 90)})
                names = {code: cffenc.glyph_name(glyph, glyph_text(glyph) if glyph < first else "")
                         for glyph, code in self.codes.items()}
                differences = []
                last = None
                for code in sorted(names):
                    if last is None or code != last + 1:
                        differences.append(pb.num(code))
                    differences.append(pb.name(names[code]))
                    last = code
                encoding = pb.dictionary([(b"/Type", b"/Encoding"), (b"/BaseEncoding", b"/WinAnsiEncoding"),
                                          (b"/Differences", pb.array(differences))])
            low, high = min(self.codes.values()), max(self.codes.values())
            by_code = {code: glyph for glyph, code in self.codes.items()}
            widths = [pb.num(advances[by_code[code] - 1] + (width_shift[1] if width_shift and width_shift[0] == code else 0))
                      if code in by_code else b"0" for code in range(low, high + 1)]
            self.object = pdf.add(pb.dictionary([
                (b"/Type", b"/Font"),
                (b"/Subtype", b"/TrueType" if form == "TrueType" else b"/Type1"),
                (b"/BaseFont", pb.name(ps_name)), (b"/FirstChar", pb.num(low)),
                (b"/LastChar", pb.num(high)), (b"/Widths", pb.array(widths))]
                + ([(b"/Encoding", encoding)] if encoding_written else []) + [
                (b"/FontDescriptor", pb.ref(desc)),
                (b"/ToUnicode", pb.ref(_TEXT.tounicode(
                    pdf, [(code, glyph_text(glyph)) for glyph, code in self.codes.items()], 1)))]))
            self.bytes = 1
        else:
            if form == "CIDFontType2":
                program = fontenc.block_font(ps_name, advances)[0]
                desc, self.program = descriptor(pdf, ps_name, 4, b"/FontFile2", program,
                                                [(b"/Length1", pb.num(len(program)))])
                extra = [(b"/CIDToGIDMap", b"/Identity")]
            else:
                program = cffenc.block_font(ps_name, True, advances)
                desc, self.program = descriptor(pdf, ps_name, 4, b"/FontFile3", program,
                                                [(b"/Subtype", b"/CIDFontType0C")])
                extra = []
            self.codes = {glyph: glyph for glyph in range(1, fontenc.BLOCK_GLYPHS + 1)}
            descendant = pdf.add(pb.dictionary([
                (b"/Type", b"/Font"), (b"/Subtype", pb.name(form)), (b"/BaseFont", pb.name(ps_name)),
                (b"/CIDSystemInfo", pb.dictionary([(b"/Registry", b"(Adobe)"), (b"/Ordering", b"(Identity)"),
                                                   (b"/Supplement", b"0")])),
                (b"/FontDescriptor", pb.ref(desc)), (b"/DW", pb.num(fontenc.BLOCK_ADVANCE))] + extra))
            self.object = pdf.add(pb.dictionary([
                (b"/Type", b"/Font"), (b"/Subtype", b"/Type0"), (b"/BaseFont", pb.name(ps_name)),
                (b"/Encoding", b"/Identity-H"), (b"/DescendantFonts", pb.array([pb.ref(descendant)])),
                (b"/ToUnicode", pb.ref(_TEXT.tounicode(
                    pdf, [(glyph, glyph_text(glyph)) for glyph in self.codes], 2)))]))
            self.bytes = 2
        self.program_bytes = len(program)
        self.program_sha = sha(program)

    def show(self, x, y, size, glyphs, key=b"/Fb"):
        codes = b"".join(b"%0*X" % (self.bytes * 2, self.codes[g]) for g in glyphs)
        return b"BT %s %s Tf 1 0 0 1 %s %s Tm <%s> Tj ET" % (key, pb.num(size), pb.num(x), pb.num(y), codes)

    def label(self, shown, keep=None):
        glyphs = sorted({g for where in shown.values() for g in where})
        out = {"font": self.object, "program": self.program, "baseFont": self.ps_name, "form": self.form,
               "programBytes": self.program_bytes, "programSha256": self.program_sha,
               "glyphsInProgram": fontenc.BLOCK_GLYPHS + 1,
               "shown": {where: [{"glyph": g, "code": self.codes[g], "text": glyph_text(g)} for g in gs]
                         for where, gs in shown.items()},
               "glyphsShown": glyphs}
        if keep:
            out["keepWhole"] = keep
        return out


@generator("fonts-unused.pdf")
def fonts_unused():
    """Four forms of a 200-glyph face, each showing twelve: nine on its page, and one each ONLY inside a
    tiling pattern, ONLY inside an annotation's appearance and ONLY inside a form XObject. A fifth, whole,
    that a form field's /DA and the form's /DR name."""
    doc = Doc()
    pdf = doc.pdf
    faces = []
    widgets = []
    first_number = len(BLOCK) + 1
    cases = [
        ("RawPageCorpusBlockTT", "TrueType", [BLOCK[c] for c in "ABCDEFGHI"], BLOCK["X"], BLOCK["Y"],
         BLOCK["Z"]),
        ("RawPageCorpusBlockC", "Type1C", [BLOCK[c] for c in "JKLMNO"] + [first_number + n for n in (0, 1, 2)],
         first_number + 40, first_number + 41, first_number + 42),
        ("RawPageCorpusBlockCidTT", "CIDFontType2", list(range(101, 110)), 150, 151, 152),
        ("RawPageCorpusBlockCidC", "CIDFontType0", list(range(181, 190)), 198, 199, 200)]
    for index, (ps_name, form, on_page, in_pattern, in_appearance, in_form) in enumerate(cases):
        face = Face(pdf, ps_name, form)
        font = (b"/Font", pb.dictionary([(b"/Fb", pb.ref(face.object))]))
        data, filter_name = pb.flate(face.show(6, 12, 24, [in_pattern]) + b"\n")
        pattern = pdf.add_stream([
            (b"/Type", b"/Pattern"), (b"/PatternType", b"1"), (b"/PaintType", b"1"), (b"/TilingType", b"1"),
            (b"/BBox", pb.rect(0, 0, 60, 40)), (b"/XStep", b"60"), (b"/YStep", b"40"),
            (b"/Resources", pb.dictionary([font])), (b"/Filter", filter_name)], data)
        form_x = doc.form((0, 0, 60, 40), [face.show(6, 12, 24, [in_form])], [font])
        page = pdf.reserve()
        ap = doc.form((0, 0, 60, 40), [b"0.9 0.95 1 rg 0 0 60 40 re f 0 g", face.show(6, 12, 24, [in_appearance])],
                      [font])
        stamp = pdf.add(pb.dictionary([
            (b"/Type", b"/Annot"), (b"/Subtype", b"/Stamp"), (b"/Rect", pb.rect(48, 340, 108, 380)),
            (b"/F", b"4"), (b"/P", pb.ref(page)), (b"/NM", pb.literal("fonts-unused-%d" % index)),
            (b"/Contents", pb.literal("the glyph shown only in an appearance")),
            (b"/AP", pb.dictionary([(b"/N", pb.ref(ap))]))]))
        ops = [text_op(48, 780, 13, "fonts-unused.pdf - %s, %s" % (form, ps_name), b"/F2"),
               text_op(48, 700, 9, "nine glyphs on the page:"), face.show(48, 660, 24, on_page),
               text_op(48, 620, 9, "one glyph, in a tiling pattern and nowhere else:"),
               b"q /Pattern cs /Pt scn 48 530 180 80 re f Q",
               text_op(48, 500, 9, "one glyph, in a form XObject and nowhere else:"),
               b"q 1 0 0 1 48 440 cm /Fx Do Q",
               text_op(48, 400, 9, "one glyph, in an annotation's appearance and nowhere else:")]
        doc.page(ops, [(b"/Pattern", pb.dictionary([(b"/Pt", pb.ref(pattern))])),
                       (b"/XObject", pb.dictionary([(b"/Fx", pb.ref(form_x))]))],
                 fonts=[(b"/Fb", pb.ref(face.object))], number=page,
                 extra=[(b"/Annots", pb.array([pb.ref(stamp)]))])
        entry = face.label({"page": on_page, "pattern": [in_pattern], "appearance": [in_appearance],
                            "form": [in_form]})
        entry["pageIndex"] = index
        faces.append(entry)

    face = Face(pdf, "RawPageCorpusBlockForm", "TrueType")
    page = pdf.reserve()
    dr = pb.dictionary([(b"/Font", pb.dictionary([(b"/Blk", pb.ref(face.object))]))])
    shown = [BLOCK[c] for c in "FIELD"]
    ap = doc.form((0, 0, 260, 30), [b"0.94 g 0 0 260 30 re f /Tx BMC q 0 g",
                                    face.show(6, 8, 16, shown, b"/Blk"), b"Q EMC"],
                  [(b"/Font", pb.dictionary([(b"/Blk", pb.ref(face.object))]))])
    widgets.append(pdf.add(pb.dictionary([
        (b"/Type", b"/Annot"), (b"/Subtype", b"/Widget"), (b"/FT", b"/Tx"), (b"/T", pb.literal("typed")),
        (b"/V", pb.literal("FIELD")), (b"/Rect", pb.rect(48, 640, 308, 670)), (b"/F", b"4"),
        (b"/P", pb.ref(page)), (b"/DA", pb.literal("/Blk 16 Tf 0 g")),
        (b"/AP", pb.dictionary([(b"/N", pb.ref(ap))]))])))
    doc.page([text_op(48, 780, 13, "fonts-unused.pdf - a font somebody will type in", b"/F2"),
              text_op(48, 700, 9, "named by the form's /DR and this field's /DA: its other 195 glyphs are wanted")],
             number=page, extra=[(b"/Annots", pb.array([pb.ref(widgets[0])]))])
    entry = face.label({"widget": shown}, keep="named by /AcroForm /DR and by a widget's /DA")
    entry["pageIndex"] = 4
    faces.append(entry)
    acroform = pb.dictionary([(b"/Fields", pb.array([pb.ref(widgets[0])])), (b"/DR", dr),
                              (b"/DA", pb.literal("/Blk 16 Tf 0 g"))])
    return doc.finish("fonts-unused.pdf", "Stage 8 corpus: fonts mostly unused",
                      [(b"/AcroForm", acroform)], {"faces": faces})


@generator("fonts-standard.pdf")
def fonts_standard():
    """Four embedded programs and one absent one, for unembedding (D8-15): the rule is the standard
    NAME and that face's WIDTHS, and each row breaks one half of it."""
    doc = Doc()
    pdf = doc.pdf

    def helvetica_advances(extra):
        out = []
        for glyph in range(1, fontenc.BLOCK_GLYPHS + 1):
            text = glyph_text(glyph)
            out.append(_TEXT.HELVETICA[ord(text) - 32] + extra if len(text) == 1 else 600)
        return out

    shown = [BLOCK[c] for c in "STANDARD"]
    rows = [("Helvetica", 0, "unembed", "a standard name and that face's widths"),
            ("Helvetica", 60, "keep", "a standard name with other widths: the text would set differently"),
            ("RawPageCorpusHelv", 0, "keep", "Helvetica's widths under a name no reader carries")]
    ops = [text_op(48, 780, 13, "fonts-standard.pdf", b"/F2")]
    fonts = []
    faces = []
    for at, (ps_name, extra, verdict, why) in enumerate(rows):
        face = Face(pdf, ps_name, "TrueType", helvetica_advances(extra))
        key = b"/Fb%d" % at
        fonts.append((key, pb.ref(face.object)))
        y = 700 - at * 90
        ops += [text_op(48, y, 9, "%s, embedded: %s" % (ps_name, why)), face.show(48, y - 40, 28, shown, key)]
        entry = face.label({"page": shown})
        entry.update({"verdict": verdict, "why": why, "widthsAreHelvetica": extra == 0})
        faces.append(entry)
    ops += [text_op(48, 430, 9, "Helvetica, not embedded: nothing to take away"),
            text_op(48, 390, 28, "STANDARD")]
    doc.page(ops, fonts=fonts)
    return doc.finish("fonts-standard.pdf", "Stage 8 corpus: standard names, embedded", label={
        "faces": faces, "notEmbedded": [{"font": int(doc.faces[0][1].split()[0]), "baseFont": "Helvetica"}]})


# ---------------------------------------------------------------------------------------------
# Content operators (D8-6)
# ---------------------------------------------------------------------------------------------

class Ops:
    """A content stream as the list it was joined from: the label is the list, the bytes are its join."""

    def __init__(self):
        self.tokens = []

    def __call__(self, operator, *operands):
        self.tokens.append({"op": operator, "operands": [o.decode("latin-1") if isinstance(o, bytes) else o
                                                         for o in operands]})
        return self

    def inline(self, pairs, data):
        self.tokens.append({"op": "BI", "operands": [p.decode("latin-1") for p in pairs],
                            "dataLength": len(data), "dataSha256": sha(data), "data": data})
        return self

    def bytes_of(self, token):
        if token["op"] == "BI":
            return (b"BI " + " ".join(token["operands"]).encode("latin-1") + b" ID " + token["data"]
                    + b"\nEI")
        return " ".join(token["operands"] + [token["op"]]).encode("latin-1")

    def stream(self):
        return b"\n".join(self.bytes_of(t) for t in self.tokens) + b"\n"

    def label(self):
        return [{k: v for k, v in token.items() if k != "data"} for token in self.tokens]


@generator("operators.pdf")
def operators():
    """Page 1: every operator of ISO 32000-1 Table A.1, the operands of one split across two content
    streams, and an inline image whose data contains `EI`. Page 2: damage a reader gets past. Page 3: a form
    that draws itself, and two that draw each other."""
    doc = Doc()
    pdf = doc.pdf
    c = Ops()
    c("q")("w", "1.5")("J", "1")("j", "1")("M", "4")("d", "[ 6 3 ]", "0")("ri", "/Perceptual")("i", "1")
    c("gs", "/Gs0")("m", "48", "700")("l", "140", "740")("c", "160", "760", "200", "760", "220", "700")
    c("v", "260", "740", "300", "700")("y", "320", "660", "340", "700")("h")("S")("Q")
    c("q")("cm", "1", "0", "0", "1", "0", "-70")
    c("RG", "0.1", "0.3", "0.7")("rg", "0.9", "0.8", "0.2")("re", "48", "700", "40", "30")("B")
    c("G", "0.2")("g", "0.7")("re", "100", "700", "40", "30")("B*")
    c("K", "0", "1", "1", "0")("k", "1", "0", "0", "0")("m", "152", "700")("l", "192", "700")
    c("l", "172", "730")("b")("m", "204", "700")("l", "244", "700")("l", "224", "730")("b*")
    c("re", "256", "700", "40", "30")("f")("re", "308", "700", "40", "30")("F")
    c("re", "360", "700", "40", "30")("re", "370", "708", "20", "14")("f*")
    c("m", "412", "700")("l", "452", "700")("l", "432", "730")("s")("Q")
    c("q")("re", "48", "560", "120", "40")("W")("n")("sh", "/Sh0")("Q")
    c("q")("re", "180", "560", "60", "40")("re", "190", "568", "40", "24")("W*")("n")
    c("CS", "/Cs0")("SC", "0.1", "0.6", "0.4")("cs", "/Cs0")("sc", "0.2", "0.4", "0.8")
    c("re", "180", "560", "60", "40")("f")("Q")
    c("q")("CS", "/Pattern")("SCN", "/Pt0")("cs", "/Pattern")("scn", "/Pt0")
    c("re", "252", "560", "80", "40")("B")("Q")
    c("BT")("Tf", "/F1", "12")("Tc", "0.2")("Tw", "1")("Tz", "95")("TL", "15")("Ts", "0")("Tr", "0")
    c("Td", "48", "520")("Tj", "(Tj with an escaped \\) and \\101)")("TD", "0", "-16")
    c("TJ", "[ (T) -120 (J) 60 ( kerned) ]")("T*")("'", "(quote)")("\"", "2", "0.1", "(double quote)")
    c("Tm", "1", "0", "0.2", "1", "48", "420")("Tj", "<48657820737472696E67>")("ET")
    c("BMC", "/Span")("EMC")("BDC", "/Span", "<< /Lang (en-GB) >>")("EMC")("BDC", "/Span", "/Pr0")("EMC")
    c("MP", "/Mark")("DP", "/Mark", "<< /N 1 >>")
    c("BX")("EX")
    c("q")("cm", "60", "0", "0", "60", "360", "540")("Do", "/Im0")("Q")
    c("q")("cm", "1", "0", "0", "1", "440", "540")("Do", "/Fx0")("Q")
    # An 8 x 4 grey image, 32 bytes of data, whose bytes hold " EI " -- a delimiter to anyone who
    # searches for one instead of counting what /W /H /BPC say.
    trap = b"\x10\x30\x50\x70 EI \x90\xb0\xd0\xf0" + bytes(range(0, 200, 10))
    c("q")("cm", "60", "0", "0", "30", "360", "480")
    c.inline([b"/W", b"8", b"/H", b"4", b"/CS", b"/G", b"/BPC", b"8"], trap)
    c("Q")
    c("BT")("Tf", "/T3", "30")("Td", "48", "370")("Tj", "(ab)")("ET")

    whole = c.stream()
    # Cut between two operands of the first `c`: the streams are one sequence of tokens (7.8.2).
    marker = b"160 760 200 760 220 700 c"
    cut = whole.index(marker) + len(b"160 760 200 ")
    parts = [pdf.add_stream([], whole[:cut]), pdf.add_stream([], whole[cut:])]

    shading = pdf.add(pb.dictionary([
        (b"/ShadingType", b"2"), (b"/ColorSpace", b"/DeviceRGB"), (b"/Coords", b"[ 48 0 168 0 ]"),
        (b"/Function", b"<< /FunctionType 2 /Domain [ 0 1 ] /C0 [ 0.9 0.3 0.1 ] /C1 [ 0.1 0.3 0.9 ] /N 1 >>")]))
    data = b"0.8 0.3 0.1 rg 0 0 5 5 re f 0.1 0.3 0.8 rg 5 5 5 5 re f\n"
    pattern = pdf.add_stream([
        (b"/Type", b"/Pattern"), (b"/PatternType", b"1"), (b"/PaintType", b"1"), (b"/TilingType", b"1"),
        (b"/BBox", b"[ 0 0 10 10 ]"), (b"/XStep", b"10"), (b"/YStep", b"10"), (b"/Resources", b"<< >>")], data)
    image = pdf.add_stream([(b"/Type", b"/XObject"), (b"/Subtype", b"/Image"), (b"/Width", b"2"),
                            (b"/Height", b"2"), (b"/ColorSpace", b"/DeviceGray"),
                            (b"/BitsPerComponent", b"8")], bytes([0, 255, 160, 80]))
    f = Ops()
    f("q")("rg", "0.3", "0.7", "0.3")("re", "0", "0", "60", "60")("f")("Q")
    form = doc.form((0, 0, 60, 60), f.stream(), compressed=False)
    d0, d1 = Ops(), Ops()
    d0("d0", "800", "0")("rg", "0.8", "0.1", "0.1")("re", "0", "0", "600", "700")("f")
    d1("d1", "800", "0", "0", "0", "600", "700")("re", "0", "0", "600", "350")("f")
    procs = [pdf.add_stream([], d0.stream()), pdf.add_stream([], d1.stream())]
    type3 = pdf.add(pb.dictionary([
        (b"/Type", b"/Font"), (b"/Subtype", b"/Type3"), (b"/FontBBox", b"[ 0 0 600 700 ]"),
        (b"/FontMatrix", b"[ 0.001 0 0 0.001 0 0 ]"),
        (b"/CharProcs", pb.dictionary([(b"/red", pb.ref(procs[0])), (b"/half", pb.ref(procs[1]))])),
        (b"/Encoding", b"<< /Type /Encoding /Differences [ 97 /red /half ] >>"), (b"/FirstChar", b"97"),
        (b"/LastChar", b"98"), (b"/Widths", b"[ 800 800 ]"), (b"/Resources", b"<< >>")]))
    resources = [
        (b"/ExtGState", b"<< /Gs0 << /Type /ExtGState /LW 2 >> >>"), (b"/ColorSpace", b"<< /Cs0 [ /CalRGB << /WhitePoint [ 0.9505 1 1.089 ] >> ] >>"),
        (b"/Pattern", pb.dictionary([(b"/Pt0", pb.ref(pattern))])),
        (b"/Shading", pb.dictionary([(b"/Sh0", pb.ref(shading))])),
        (b"/XObject", pb.dictionary([(b"/Im0", pb.ref(image)), (b"/Fx0", pb.ref(form))])),
        (b"/Properties", b"<< /Pr0 << /Lang (en) >> >>")]
    doc.page([], resources, [(b"/T3", pb.ref(type3))],
             contents=pb.array([pb.ref(n) for n in parts]))

    d = Ops()
    d("Q")("Q")("q")("rg", "0.2", "0.5", "0.8")("re", "48", "700", "100", "40")("f")("Q")
    d("xyzzy", "1", "(two)", "/three")("re", "160", "700", "100", "40")("f")
    d("rg", "0.5")("re", "272", "700", "100", "40")("f")
    d("BT")("Tf", "/F1", "12")("Td", "48", "660")("Tj", "(read on past the damage above)")("ET")
    d("BT")("Tf", "/F1", "12")("Td", "48", "640")
    damaged = d.stream() + b"(a string the stream ends inside"
    number = pdf.add_stream([], damaged)
    doc.page([], contents=pb.ref(number))

    loop = pdf.reserve()
    body = b"0.2 0.6 0.9 rg 0 0 80 80 re f /Me Do\n"
    pdf.set(loop, pb.Stream([
        (b"/Type", b"/XObject"), (b"/Subtype", b"/Form"), (b"/BBox", b"[ 0 0 80 80 ]"),
        (b"/Resources", pb.dictionary([(b"/XObject", pb.dictionary([(b"/Me", pb.ref(loop))]))]))], body))
    ping, pong = pdf.reserve(), pdf.reserve()
    for me, other, colour in ((ping, pong, b"0.9 0.5 0.1"), (pong, ping, b"0.5 0.1 0.6")):
        pdf.set(me, pb.Stream([
            (b"/Type", b"/XObject"), (b"/Subtype", b"/Form"), (b"/BBox", b"[ 0 0 80 80 ]"),
            (b"/Resources", pb.dictionary([(b"/XObject", pb.dictionary([(b"/Other", pb.ref(other))]))]))],
            colour + b" rg 10 10 60 60 re f q 0.5 0 0 0.5 20 20 cm /Other Do Q\n"))
    e = Ops()
    e("BT")("Tf", "/F1", "9")("Td", "48", "760")("Tj", "(a form that draws itself, and two that draw each other)")
    e("ET")("q")("cm", "1", "0", "0", "1", "48", "640")("Do", "/Loop")("Q")
    e("q")("cm", "1", "0", "0", "1", "160", "640")("Do", "/Ping")("Q")
    doc.page([], [(b"/XObject", pb.dictionary([(b"/Loop", pb.ref(loop)), (b"/Ping", pb.ref(ping))]))],
             contents=pb.ref(pdf.add_stream([], e.stream())))

    every = sorted({t["op"] for ops in (c, f, d0, d1) for t in ops.tokens} | {"ID", "EI"})
    return doc.finish("operators.pdf", "Stage 8 corpus: every content operator", label={
        "pages": [
            {"index": 0, "streams": parts, "splitInsideOperandsOf": "c", "tokens": c.label()},
            {"index": 1, "streams": [number], "tokens": d.label(), "damage": [
                {"kind": "unbalancedQ", "count": 2}, {"kind": "unknownOperator", "op": "xyzzy"},
                {"kind": "tooFewOperands", "op": "rg"}, {"kind": "unterminatedString"}]},
            {"index": 2, "tokens": e.label(), "selfDrawing": [loop], "mutual": [ping, pong]}],
        "forms": [{"object": form, "tokens": f.label()}],
        "type3": {"font": type3, "procs": [{"object": procs[0], "code": 97, "tokens": d0.label()},
                                           {"object": procs[1], "code": 98, "tokens": d1.label()}]},
        "operatorsCovered": every})


# ---------------------------------------------------------------------------------------------
# Where the bytes are (D8-13, D8-16)
# ---------------------------------------------------------------------------------------------

@generator("dead-weight.pdf")
def dead_weight():
    """One of everything D8-16 discards, two superseded revisions, unreachable objects of known size, an
    unbalanced page tree and two streams stored wastefully -- every byte of the file given to one of
    D8-13's categories by the code that wrote it."""
    pdf = pb.Pdf()
    category = {}

    def put(kind, number):
        category[number] = kind
        return number

    def add(kind, body):
        return put(kind, pdf.add(body))

    def stream(kind, pairs, data):
        return put(kind, pdf.add_stream(pairs, data))

    helv = put("fonts", pb.base14(pdf, "Helvetica"))
    face_at = pdf.count()
    face = Face(pdf, "RawPageCorpusBlockTT", "TrueType")
    for number in range(face_at, pdf.count()):
        category[number] = "fonts"
    space, profile = icc_space(pdf)
    put("colourProfiles", space)
    put("colourProfiles", profile)

    small = photo(48, 36)
    alternate = stream("images", [(b"/Type", b"/XObject"), (b"/Subtype", b"/Image"), (b"/Width", b"12"),
                                  (b"/Height", b"9"), (b"/ColorSpace", b"/DeviceRGB"),
                                  (b"/BitsPerComponent", b"8")], photo(12, 9))
    lzw, _ = pb.lzw(small)
    wasteful, _ = pb.ascii85(lzw)
    image = stream("images", [
        (b"/Type", b"/XObject"), (b"/Subtype", b"/Image"), (b"/Width", b"48"), (b"/Height", b"36"),
        (b"/ColorSpace", pb.ref(space)), (b"/BitsPerComponent", b"8"),
        (b"/Alternates", pb.array([pb.dictionary([(b"/Image", pb.ref(alternate)),
                                                  (b"/DefaultForPrinting", b"false")])])),
        (b"/Filter", b"[ /ASCII85Decode /LZWDecode ]")], wasteful)

    root = pdf.reserve()
    pages = [pdf.reserve() for _ in range(5)]
    nodes = [pdf.reserve() for _ in range(5)]
    struct_root, struct_doc = pdf.reserve(), pdf.reserve()
    for number in pages + nodes + [root]:
        category[number] = "other"

    script = stream("scripts", [], b"app.alert('document script');\n")
    open_action = add("scripts", pb.dictionary([(b"/S", b"/JavaScript"), (b"/JS", b"(app.alert\\('open'\\);)")]))
    page_action = add("scripts", pb.dictionary([(b"/S", b"/JavaScript"), (b"/JS", b"(app.alert\\('page'\\);)")]))
    field_action = add("scripts", pb.dictionary([(b"/S", b"/JavaScript"), (b"/JS", b"(app.alert\\('field'\\);)")]))
    link_action = add("scripts", pb.dictionary([(b"/S", b"/JavaScript"), (b"/JS", b"(app.alert\\('link'\\);)")]))

    paragraph = [text_op(48, 700 - 14 * n, 10, line) for n, line in enumerate(
        wrap(pb.words_for(8101, 90), 10, 480))]
    contents = []
    for index in range(5):
        ops = [text_op(48, 780, 13, "dead-weight.pdf - page %d of 5" % (index + 1))]
        if index == 0:
            ops = [b"/P << /MCID 0 >> BDC"] + ops + [b"EMC"]
            ops += paragraph + [b"q 144 0 0 108 48 420 cm /Im0 Do Q", face.show(48, 380, 18, [BLOCK[c] for c in "WEIGHT"])]
        body = b"\n".join(ops) + b"\n"
        if index == 1:
            hexed, hex_name = pb.asciihex(body)
            contents.append(stream("pageContent", [(b"/Filter", hex_name)], hexed))
        else:
            data, flate = pb.flate(body)
            contents.append(stream("pageContent", [(b"/Filter", flate)], data))

    thumb = stream("thumbnails", [(b"/Width", b"20"), (b"/Height", b"28"), (b"/ColorSpace", b"/DeviceGray"),
                                  (b"/BitsPerComponent", b"8")], bytes((x * 12 + y * 4) % 256 for y in range(28)
                                                                        for x in range(20)))
    note_ap = stream("annotations", [(b"/Type", b"/XObject"), (b"/Subtype", b"/Form"), (b"/BBox", b"[ 0 0 20 20 ]"),
                                     (b"/Resources", b"<< >>")], b"1 0.85 0.3 rg 0 0 20 20 re f\n")
    note = add("annotations", pb.dictionary([
        (b"/Type", b"/Annot"), (b"/Subtype", b"/Text"), (b"/Rect", pb.rect(540, 760, 560, 780)), (b"/F", b"28"),
        (b"/P", pb.ref(pages[0])), (b"/T", b"(Ana Lima)"), (b"/Contents", b"(A comment to discard)"),
        (b"/NM", b"(dead-weight-note)"), (b"/AP", pb.dictionary([(b"/N", pb.ref(note_ap))]))]))
    link = add("annotations", pb.dictionary([
        (b"/Type", b"/Annot"), (b"/Subtype", b"/Link"), (b"/Rect", pb.rect(48, 776, 200, 792)), (b"/F", b"4"),
        (b"/P", pb.ref(pages[0])), (b"/Border", b"[ 0 0 1 ]"), (b"/A", pb.ref(link_action))]))
    link_page = add("annotations", pb.dictionary([
        (b"/Type", b"/Annot"), (b"/Subtype", b"/Link"), (b"/Rect", pb.rect(220, 776, 300, 792)), (b"/F", b"4"),
        (b"/P", pb.ref(pages[0])), (b"/Border", b"[ 0 0 1 ]"), (b"/Dest", pb.array([pb.ref(pages[3]), b"/Fit"]))]))
    widget_ap = stream("formFields", [(b"/Type", b"/XObject"), (b"/Subtype", b"/Form"), (b"/BBox", b"[ 0 0 200 20 ]"),
                                      (b"/Resources", pb.dictionary([(b"/Font", pb.dictionary([(b"/Helv", pb.ref(helv))]))]))],
                       b"0.94 g 0 0 200 20 re f /Tx BMC BT /Helv 10 Tf 0 g 4 6 Td (a value) Tj ET EMC\n")
    widget = add("formFields", pb.dictionary([
        (b"/Type", b"/Annot"), (b"/Subtype", b"/Widget"), (b"/FT", b"/Tx"), (b"/T", b"(field)"), (b"/V", b"(a value)"),
        (b"/Rect", pb.rect(48, 330, 248, 350)), (b"/F", b"4"), (b"/P", pb.ref(pages[0])), (b"/DA", b"(/Helv 10 Tf 0 g)"),
        (b"/AA", pb.dictionary([(b"/K", pb.ref(field_action))])),
        (b"/AP", pb.dictionary([(b"/N", pb.ref(widget_ap))]))]))
    acroform = add("formFields", pb.dictionary([
        (b"/Fields", pb.array([pb.ref(widget)])),
        (b"/DR", pb.dictionary([(b"/Font", pb.dictionary([(b"/Helv", pb.ref(helv))]))])), (b"/DA", b"(/Helv 10 Tf 0 g)")]))

    # Unbalanced on purpose: page 5 is five nodes down, page 1 one.
    for index in range(5):
        kids = [pages[index]] + ([nodes[index + 1]] if index < 4 else [])
        pairs = [(b"/Type", b"/Pages"), (b"/Kids", pb.array([pb.ref(k) for k in kids])), (b"/Count", pb.num(5 - index))]
        if index:
            pairs.insert(1, (b"/Parent", pb.ref(nodes[index - 1])))
        pdf.set(nodes[index], pb.dictionary(pairs))
        extra = []
        if index == 0:
            extra = [(b"/Annots", pb.array([pb.ref(n) for n in (note, link, link_page, widget)])), (b"/StructParents", b"0"),
                     (b"/AA", pb.dictionary([(b"/O", pb.ref(page_action))])),
                     (b"/PieceInfo", b"<< /RawPageCorpusApp << /LastModified (D:20260831000000Z) /Private (private application data) >> >>"),
                     (b"/LastModified", b"(D:20260831000000Z)")]
        pdf.set(pages[index], pb.dictionary([
            (b"/Type", b"/Page"), (b"/Parent", pb.ref(nodes[index])), (b"/MediaBox", pb.rect(0, 0, A4[0], A4[1])),
            (b"/Resources", pb.dictionary([
                (b"/Font", pb.dictionary([(b"/F1", pb.ref(helv)), (b"/Fb", pb.ref(face.object))])),
                (b"/XObject", pb.dictionary([(b"/Im0", pb.ref(image))]))])),
            (b"/Contents", pb.ref(contents[index])), (b"/Thumb", pb.ref(thumb))] + extra))

    item = pdf.reserve()
    outlines = add("navigation", pb.dictionary([(b"/Type", b"/Outlines"), (b"/First", pb.ref(item)),
                                                (b"/Last", pb.ref(item)), (b"/Count", b"1")]))
    pdf.set(put("navigation", item), pb.dictionary([(b"/Title", b"(A bookmark)"), (b"/Parent", pb.ref(outlines)),
                                                    (b"/Dest", pb.array([pb.ref(pages[2]), b"/Fit"]))]))
    labels = add("navigation", b"<< /Nums [ 0 << /S /D >> ] >>")
    pdf.set(put("structure", struct_doc), pb.dictionary([
        (b"/Type", b"/StructElem"), (b"/S", b"/P"), (b"/P", pb.ref(struct_root)), (b"/Pg", pb.ref(pages[0])), (b"/K", b"0")]))
    parents = add("structure", pb.dictionary([(b"/Nums", pb.array([b"0", pb.array([pb.ref(struct_doc)])]))]))
    pdf.set(put("structure", struct_root), pb.dictionary([
        (b"/Type", b"/StructTreeRoot"), (b"/K", pb.ref(struct_doc)), (b"/ParentTree", pb.ref(parents))]))
    metadata = stream("metadata", [(b"/Type", b"/Metadata"), (b"/Subtype", b"/XML")],
                      xmp(title="Dead weight", producer=pb.PRODUCER.decode(), created="2026-08-31T00:00:00Z",
                          modified="2026-08-31T00:00:00Z"))
    payload = b"An attachment nobody opened.\n" * 8
    embedded = stream("attachments", [(b"/Type", b"/EmbeddedFile"), (b"/Subtype", b"/text#2Fplain"),
                                      (b"/Params", pb.dictionary([(b"/Size", pb.num(len(payload)))]))], payload)
    spec = add("attachments", pb.dictionary([(b"/Type", b"/Filespec"), (b"/F", b"(notes.txt)"), (b"/UF", b"(notes.txt)"),
                                             (b"/EF", pb.dictionary([(b"/F", pb.ref(embedded))]))]))
    js_entry = add("scripts", pb.dictionary([(b"/S", b"/JavaScript"), (b"/JS", pb.ref(script))]))
    names = pb.dictionary([
        (b"/JavaScript", pb.dictionary([(b"/Names", pb.array([b"(hello)", pb.ref(js_entry)]))])),
        (b"/EmbeddedFiles", pb.dictionary([(b"/Names", pb.array([b"(notes.txt)", pb.ref(spec)]))]))])
    orphan_stream = stream("unreachable", [], b"% content no page draws any more\n" * 30)
    orphan = add("unreachable", pb.dictionary([(b"/Note", b"(reached by nothing)"), (b"/Was", pb.ref(orphan_stream))]))
    catalog_pairs = [
        (b"/Type", b"/Catalog"), (b"/Pages", pb.ref(nodes[0])), (b"/Outlines", pb.ref(outlines)),
        (b"/PageLabels", pb.ref(labels)), (b"/AcroForm", pb.ref(acroform)), (b"/Names", names),
        (b"/OpenAction", pb.ref(open_action)), (b"/Metadata", pb.ref(metadata)),
        (b"/StructTreeRoot", pb.ref(struct_root)), (b"/MarkInfo", b"<< /Marked true >>"),
        (b"/PieceInfo", b"<< /RawPageCorpusApp << /LastModified (D:20260831000000Z) /Private (document private data) >> >>"),
        (b"/LastModified", b"(D:20260831000000Z)")]
    pdf.set(root, pb.dictionary(catalog_pairs))
    info = put("metadata", pb.info_object(pdf, "Stage 8 corpus: dead weight"))
    base = pdf.serialize(root, info)

    # Two revisions on top: the note reworded twice, so two earlier notes are superseded.
    data = base
    for wording in (b"(A comment, reworded once)", b"(A comment, reworded twice)"):
        body = pdf._bodies[note].replace(b"(A comment to discard)", wording)      # noqa: SLF001 -- same author
        data = pb.incremental_update(data, [(note, body)], root=root, info=info, size=pdf.count())

    # The census: every object's bytes, the newest of each number in its category, earlier ones
    # superseded, and everything that is no object the file's structure.
    spans = []
    for match in re.finditer(rb"(?m)^(\d+) 0 obj\n", data):
        end = data.index(b"\nendobj\n", match.start()) + len(b"\nendobj\n")
        spans.append((int(match.group(1)), match.start(), end - match.start()))
    newest = {number: at for number, at, _ in spans}
    objects = []
    totals = {}
    for number, at, length in spans:
        kind = category[number] if newest[number] == at else "superseded"
        objects.append({"object": number, "offset": at, "length": length, "category": kind})
        totals[kind] = totals.get(kind, 0) + length
    totals["structureOfTheFile"] = len(data) - sum(length for _, _, length in spans)
    label = {
        "size": len(data), "rule": "an object is its bytes from `N G obj` to the line end after `endobj`; "
        "every other byte is the file's structure; the sum is the file's size",
        "categories": dict(sorted(totals.items())), "objects": objects, "revisions": 3,
        "discard": {
            "formFields": [widget, acroform], "scripts": [script, js_entry, open_action, page_action, field_action,
                                                          link_action],
            "thumbnails": [thumb], "alternateImages": [alternate], "links": [link, link_page], "comments": [note],
            "bookmarks": [outlines, item], "metadata": [metadata, info], "attachments": [embedded, spec],
            "privateData": {"pages": [pages[0]], "catalog": root}, "structureTree": [struct_root, struct_doc, parents]},
        "cleanUp": {"unreachable": [orphan_stream, orphan], "superseded": {"object": note, "count": 2},
                    "pageTree": {"depth": 5, "nodes": nodes, "pages": pages},
                    "wastefulStreams": [{"object": image, "filters": ["ASCII85Decode", "LZWDecode"]},
                                        {"object": contents[1], "filters": ["ASCIIHexDecode"]}]}}
    return data, label_bytes("dead-weight.pdf", label)


# ---------------------------------------------------------------------------------------------
# Flattening (D8-11, D8-12)
# ---------------------------------------------------------------------------------------------

def concat(m, n):
    """m followed by n, as PDF writes matrices."""
    return [m[0] * n[0] + m[1] * n[2], m[0] * n[1] + m[1] * n[3],
            m[2] * n[0] + m[3] * n[2], m[2] * n[1] + m[3] * n[3],
            m[4] * n[0] + m[5] * n[2] + n[4], m[4] * n[1] + m[5] * n[3] + n[5]]


def placement(bbox, matrix, rect):
    """ISO 32000-1 12.5.5's algorithm: the matrix an appearance is drawn under."""
    xs, ys = [], []
    for x in (bbox[0], bbox[2]):
        for y in (bbox[1], bbox[3]):
            xs.append(matrix[0] * x + matrix[2] * y + matrix[4])
            ys.append(matrix[1] * x + matrix[3] * y + matrix[5])
    sx = (rect[2] - rect[0]) / (max(xs) - min(xs))
    sy = (rect[3] - rect[1]) / (max(ys) - min(ys))
    a = [sx, 0, 0, sy, rect[0] - min(xs) * sx, rect[1] - min(ys) * sy]
    return [r3(v) for v in concat(matrix, a)]


IDENTITY = [1, 0, 0, 1, 0, 0]


@generator("flatten-annots.pdf")
def flatten_annots():
    doc = Doc()
    pdf = doc.pdf
    layer = pdf.add(pb.dictionary([(b"/Type", b"/OCG"), (b"/Name", b"(Hidden notes)")]))
    labels = []
    multiply = [(b"/ExtGState", b"<< /Gm << /Type /ExtGState /BM /Multiply >> >>")]
    arrow = b"0.85 0.2 0.1 rg 10 20 m 110 20 l 60 70 l h f 0.1 0.2 0.6 rg 10 20 30 12 re f\n"

    def annot(page, name, subtype, rect, flags, bbox=None, matrix=IDENTITY, ops=None, resources=(), extra=(),
              shown=True, printed=True, role=None, engine=None):
        pairs = [(b"/Type", b"/Annot"), (b"/Subtype", pb.name(subtype)), (b"/Rect", pb.rect(*rect)),
                 (b"/F", pb.num(flags)), (b"/P", pb.ref(page["number"])), (b"/NM", pb.literal("fa-" + name)),
                 (b"/T", b"(Ana Lima)")] + list(extra)
        entry = {"name": name, "subtype": subtype, "rect": list(rect), "flags": flags,
                 "onScreen": shown and ops is not None, "printed": printed and ops is not None,
                 "hasAppearance": ops is not None, "role": role}
        # What PDFium 153 draws where that is not what the standard says (measured, 2026-12-03, and
        # held by `render.export labels ...`): it draws a Square that has no appearance
        # from its /C. (PDFium never asks an annotation's /OC; the backend's view does, guide I-01.)
        entry["engineOnScreen"], entry["enginePrinted"] = engine or (entry["onScreen"], entry["printed"])
        if ops is not None:
            more = [(b"/Matrix", pb.array([pb.num(v) for v in matrix]))] if matrix != IDENTITY else []
            ap = doc.form(bbox, ops, resources, more)
            pairs.append((b"/AP", pb.dictionary([(b"/N", pb.ref(ap))])))
            entry.update({"appearance": ap, "bbox": list(bbox), "matrix": matrix,
                          "drawnUnder": placement(bbox, matrix, rect)})
        entry["object"] = pdf.add(pb.dictionary(pairs))
        page["annots"].append(entry["object"])
        labels.append(dict(entry, page=page["index"]))
        return entry["object"]

    for index, rotate in enumerate((0, 90, 180, 270)):
        page = {"number": pdf.reserve(), "index": index, "annots": []}
        tag = "r%d-" % rotate
        line = "words a highlight is multiplied over"
        ops = [text_op(48, 780, 13, "flatten-annots.pdf - /Rotate %d" % rotate, b"/F2"), text_op(60, 700, 14, line),
               b"0.75 0.85 0.95 rg 40 540 420 100 re f 0 g"]
        annot(page, tag + "highlight", "Highlight", (60, 696, 60 + width(line, 14), 712), 4,
              (0, 0, 100, 16), ops=b"/Gm gs 1 0.92 0.2 rg 0 0 100 16 re f\n", resources=multiply,
              extra=[(b"/QuadPoints", pb.array([pb.num(r3(v)) for v in (60, 712, 60 + width(line, 14), 712, 60, 696,
                                                                        60 + width(line, 14), 696)]))],
              role="a multiply blend over text, its /BBox stretched to its /Rect")
        annot(page, tag + "offset", "Stamp", (60, 560, 160, 610), 4, (10, 20, 110, 70), ops=arrow,
              role="a /BBox that does not start at the origin")
        annot(page, tag + "turned", "Stamp", (200, 550, 250, 650), 4, (10, 20, 110, 70), [0, 1, -1, 0, 0, 0], arrow,
              role="a /Matrix that turns it a quarter")
        half = r3(math.sqrt(0.5))
        annot(page, tag + "slanted", "Stamp", (300, 550, 420, 650), 4, (10, 20, 110, 70), [half, half, -half, half, 5, -7],
              arrow, role="a /Matrix that turns it 45 degrees and moves it, fitted to a /Rect of another shape")
        if rotate == 0:
            box = b"0.3 0.6 0.3 rg 0 0 40 40 re f\n"
            square = (0, 0, 40, 40)
            annot(page, "hidden", "Square", (60, 460, 100, 500), 4 | 2, square, ops=box, shown=False, printed=False,
                  role="/F Hidden: drawn nowhere, removed only when asked")
            annot(page, "no-view", "Square", (120, 460, 160, 500), 4 | 32, square, ops=box, shown=False,
                  role="/F NoView and Print: on paper only")
            annot(page, "no-print", "Square", (180, 460, 220, 500), 0, square, ops=box, printed=False,
                  role="/F without Print: on screen only")
            annot(page, "layer-off", "Square", (240, 460, 280, 500), 4, square, ops=box, shown=False, printed=False,
                  extra=[(b"/OC", pb.ref(layer))], role="/OC a layer that is off: drawn nowhere")
            annot(page, "no-appearance", "Square", (300, 460, 340, 500), 4, shown=False, printed=False,
                  extra=[(b"/C", b"[ 1 0 0 ]")], engine=(True, True),
                  role="no /AP: nothing of its own to bake; what a reader draws for it is the reader's")
            annot(page, "link", "Link", (60, 400, 200, 416), 4, shown=False, printed=False,
                  extra=[(b"/Border", b"[ 0 0 1 ]"), (b"/A", b"<< /S /URI /URI (https://example.org/) >>")],
                  role="a link stays a link")
            ops.append(text_op(60, 404, 11, "a link that stays a link"))
            icon = b"1 0.85 0.3 rg 0 0 20 20 re f 0 G 4 6 m 16 6 l 4 12 m 16 12 l S\n"
            note = annot(page, "note", "Text", (480, 700, 500, 720), 28, (0, 0, 20, 20), ops=icon,
                         extra=[(b"/Contents", b"(The note itself)")], role="a note with a pop-up and two replies")
            popup = pdf.add(pb.dictionary([(b"/Type", b"/Annot"), (b"/Subtype", b"/Popup"), (b"/Rect", pb.rect(400, 600, 560, 690)),
                                           (b"/F", b"28"), (b"/P", pb.ref(page["number"])), (b"/Parent", pb.ref(note))]))
            pdf.set(note, pdf._bodies[note][:-3] + b" /Popup " + pb.ref(popup) + b" >>")     # noqa: SLF001
            page["annots"].append(popup)
            labels.append({"name": "note-popup", "object": popup, "subtype": "Popup", "page": 0, "parent": note,
                           "onScreen": False, "printed": False, "hasAppearance": False, "role": "goes with its note"})
            first = annot(page, "reply-1", "Text", (480, 700, 500, 720), 28, (0, 0, 20, 20), ops=icon,
                          extra=[(b"/IRT", pb.ref(note)), (b"/RT", b"/R"), (b"/Contents", b"(The first reply)")],
                          role="a reply: its words leave the document when its note is flattened")
            annot(page, "reply-2", "Text", (480, 700, 500, 720), 28, (0, 0, 20, 20), ops=icon,
                  extra=[(b"/IRT", pb.ref(first)), (b"/RT", b"/R"), (b"/Contents", b"(A reply to the reply)")],
                  role="a reply to the reply")
        doc.page(ops, number=page["number"],
                 extra=([(b"/Rotate", pb.num(rotate))] if rotate else [])
                 + [(b"/Annots", pb.array([pb.ref(n) for n in page["annots"]]))])
    oc = pb.dictionary([(b"/OCGs", pb.array([pb.ref(layer)])),
                        (b"/D", pb.dictionary([(b"/Name", b"(Default)"), (b"/Order", pb.array([pb.ref(layer)])),
                                               (b"/OFF", pb.array([pb.ref(layer)]))]))])
    return doc.finish("flatten-annots.pdf", "Stage 8 corpus: annotations to flatten", [(b"/OCProperties", oc)],
                      {"annots": labels, "repliesTo": {"note": 2}, "layerOff": layer})


def fields_document(name, need_appearances):
    """Every field type with an appearance; in the first file also one without, and a signature field."""
    doc = Doc()
    pdf = doc.pdf
    helv = int(doc.faces[0][1].split()[0])
    zapf = pdf.add(b"<< /Type /Font /Subtype /Type1 /BaseFont /ZapfDingbats >>")
    dr = pb.dictionary([(b"/Font", pb.dictionary([(b"/Helv", pb.ref(helv)), (b"/ZaDb", pb.ref(zapf))]))])
    font = [(b"/Font", pb.dictionary([(b"/Helv", pb.ref(helv)), (b"/ZaDb", pb.ref(zapf))]))]
    page = pdf.reserve()
    fields, widgets, labels = [], [], []

    def frame(w, h):
        return b"0.94 g 0 0 %s %s re f 0.3 G 0.5 0.5 %s %s re S 0 g\n" % (pb.num(w), pb.num(h), pb.num(w - 1), pb.num(h - 1))

    def widget(field, kind, y, w, h, pairs, states, state=None, parent=None, note=None, x=200):
        """`states` is {None: ops} for one appearance, {name: ops} for a button's, {} for none."""
        entry = [(b"/Type", b"/Annot"), (b"/Subtype", b"/Widget"), (b"/Rect", pb.rect(x, y, x + w, y + h)),
                 (b"/F", b"4"), (b"/P", pb.ref(page))]
        if parent is None:
            entry.append((b"/T", pb.literal(field)))
        else:
            entry.append((b"/Parent", pb.ref(parent)))
        entry += pairs
        streams = {key: doc.form((0, 0, w, h), frame(w, h) + ops + b"\n", font) for key, ops in states.items()}
        if None in streams:
            entry.append((b"/AP", pb.dictionary([(b"/N", pb.ref(streams[None]))])))
        elif streams:
            entry += [(b"/AS", pb.name(state)), (b"/AP", pb.dictionary([(b"/N", pb.dictionary(
                [(pb.name(key), pb.ref(stream)) for key, stream in streams.items()]))]))]
        number = pdf.add(pb.dictionary(entry))
        widgets.append(number)
        if parent is None:
            fields.append(number)
        labels.append({"field": field, "kind": kind, "widget": number, "rect": [x, y, x + w, y + h],
                       "appearance": streams.get(state if None not in streams else None),
                       "flatten": ("refuse" if need_appearances or not streams else
                                   "leave" if kind == "signature" else "bake"), "note": note})
        return number

    def tx(text):
        return b"/Tx BMC BT /Helv 11 Tf 4 7 Td %s Tj ET EMC" % pb.literal(text)

    da = (b"/DA", b"(/Helv 11 Tf 0 g)")
    widget("name", "text", 700, 220, 22, [(b"/FT", b"/Tx"), (b"/V", b"(Ana Lima)"), da], {None: tx("Ana Lima")})
    widget("country", "combo box", 660, 220, 22,
           [(b"/FT", b"/Ch"), (b"/Ff", b"131072"), (b"/Opt", b"[ (Portugal) (Taiwan) ]"), (b"/V", b"(Taiwan)"), da],
           {None: tx("Taiwan")})
    widget("days", "list box", 590, 220, 56,
           [(b"/FT", b"/Ch"), (b"/Opt", b"[ (Monday) (Tuesday) (Friday) ]"), (b"/V", b"(Tuesday)"), (b"/I", b"[ 1 ]"), da],
           {None: b"0.75 0.85 1 rg 1 20 218 16 re f 0 g BT /Helv 11 Tf 4 41 Td (Monday) Tj 0 -16 Td (Tuesday) Tj "
                  b"0 -16 Td (Friday) Tj ET"})
    tick = b"BT /ZaDb 13 Tf 3.5 4 Td (4) Tj ET"
    widget("agree", "check box", 550, 18, 18, [(b"/FT", b"/Btn"), (b"/V", b"/Yes")], {"Yes": tick, "Off": b""}, "Yes")
    widget("news", "check box", 550, 18, 18, [(b"/FT", b"/Btn"), (b"/V", b"/Off")], {"Yes": tick, "Off": b""}, "Off", x=260,
           note="off: its /Off appearance is what is baked")
    radio = pdf.reserve()
    kids = [widget("pay", "radio button", 510, 18, 18, [], {value: b"BT /ZaDb 13 Tf 4 4 Td (l) Tj ET", "Off": b""},
                   value if value == "card" else "Off", radio, x=200 + 60 * at)
            for at, value in enumerate(("card", "cash"))]
    pdf.set(radio, pb.dictionary([(b"/FT", b"/Btn"), (b"/Ff", b"49152"), (b"/T", b"(pay)"), (b"/V", b"/card"),
                                  (b"/Kids", pb.array([pb.ref(k) for k in kids]))]))
    fields.append(radio)
    widget("send", "push button", 470, 90, 22, [(b"/FT", b"/Btn"), (b"/Ff", b"65536")],
           {None: b"BT /Helv 11 Tf 28 7 Td (Send) Tj ET"})
    total = widget("total", "text", 430, 120, 22,
                   [(b"/FT", b"/Tx"), (b"/V", b"(42)"), da, (b"/AA", b"<< /C << /S /JavaScript /JS (event.value = 42;) >> >>")],
                   {None: tx("42")}, note="in /CO: its calculation leaves with it")
    if not need_appearances:
        widget("bare", "text", 390, 220, 22, [(b"/FT", b"/Tx"), (b"/V", b"(no appearance)"), da], {},
               note="no /AP: refused by name until Stage 9 builds appearances")
        widget("approval", "signature", 330, 220, 44, [(b"/FT", b"/Sig")], {None: b"BT /Helv 9 Tf 4 18 Td (sign here) Tj ET"},
               note="never flattened (D8-11)")
    ops = [text_op(48, 780, 13, name, b"/F2")]
    for entry in labels:
        if entry["rect"][0] == 200:
            ops.append(text_op(48, entry["rect"][1] + 7, 10, "%s (%s)" % (entry["field"], entry["kind"])))
    doc.page(ops, number=page, extra=[(b"/Annots", pb.array([pb.ref(w) for w in widgets]))])
    acroform = [(b"/Fields", pb.array([pb.ref(f) for f in fields])), (b"/CO", pb.array([pb.ref(total)])), (b"/DR", dr),
                (b"/DA", b"(/Helv 11 Tf 0 g)")]
    if need_appearances:
        acroform.append((b"/NeedAppearances", b"true"))
    return doc.finish(name, "Stage 8 corpus: fields to flatten", [(b"/AcroForm", pb.dictionary(acroform))], {
        "fields": labels, "needAppearances": need_appearances, "calculationOrder": [total], "radioParent": radio})


@generator("flatten-fields.pdf")
def flatten_fields():
    return fields_document("flatten-fields.pdf", False)


@generator("flatten-need-appearances.pdf")
def flatten_need_appearances():
    return fields_document("flatten-need-appearances.pdf", True)


@generator("transparent-page.pdf")
def transparent_page():
    doc = Doc()
    pdf = doc.pdf
    lines = [[], [], []]

    def line(page, y, size, text, font=b"/F1"):
        lines[page].append({"text": text, "x": 48, "baseline": y, "size": size})
        return text_op(48, y, size, text, font)

    def prose(page, seed, top):
        return [line(page, top - 16 * at, 11, text) for at, text in enumerate(wrap(pb.words_for(seed, 60), 11, 480))]

    doc.page([line(0, 780, 13, "Page one draws nothing transparent", b"/F2")] + prose(0, 8201, 740)
             + [b"0.2 0.4 0.7 rg 48 400 200 120 re f"])
    mask = doc.form((0, 0, 400, 200), b"0 g 0 0 400 200 re f 1 g 20 20 360 160 re f 0.4 g 120 60 160 80 re f\n",
                    extra=[(b"/Group", b"<< /S /Transparency /CS /DeviceGray >>")])
    states = pb.dictionary([
        (b"/Gm", pb.dictionary([(b"/Type", b"/ExtGState"), (b"/SMask", pb.dictionary([
            (b"/S", b"/Luminosity"), (b"/G", pb.ref(mask))]))])),
        (b"/Gx", b"<< /Type /ExtGState /BM /Multiply /ca 0.8 >>")])
    doc.page([line(1, 780, 13, "Page two multiplies and masks over its words", b"/F2")] + prose(1, 8202, 740)
             + [b"q /Gx gs 0.95 0.8 0.3 rg 40 660 300 90 re f Q",
                b"q 1 0 0 1 80 420 cm /Gm gs 0.1 0.6 0.4 rg 0 0 400 200 re f Q"],
             [(b"/ExtGState", states)], extra=[(b"/Group", b"<< /S /Transparency /CS /DeviceRGB >>")])
    doc.page([line(2, 780, 13, "Page three draws nothing transparent either", b"/F2")] + prose(2, 8203, 740)
             + [b"0.7 0.3 0.2 rg 48 400 200 120 re f"])
    return doc.finish("transparent-page.pdf", "Stage 8 corpus: one transparent page of three", label={
        "pages": [{"index": i, "usesTransparency": i == 1, "lines": lines[i]} for i in range(3)]})


# ---------------------------------------------------------------------------------------------
# Metadata (D8-8)
# ---------------------------------------------------------------------------------------------

def xmp(title=None, author=None, subject=None, keywords=None, creator=None, producer=None, created=None,
        modified=None, extra_ns="", extra="", prologue=""):
    """An XMP packet as bytes, uncompressed, with the padding a writer in place may use."""
    ns = 'xmlns:dc="http://purl.org/dc/elements/1.1/" xmlns:xmp="http://ns.adobe.com/xap/1.0/" ' \
         'xmlns:pdf="http://ns.adobe.com/pdf/1.3/"'
    out = []
    if title is not None:
        out.append('   <dc:title><rdf:Alt><rdf:li xml:lang="x-default">%s</rdf:li></rdf:Alt></dc:title>' % escape(title))
    if author is not None:
        out.append("   <dc:creator><rdf:Seq><rdf:li>%s</rdf:li></rdf:Seq></dc:creator>" % escape(author))
    if subject is not None:
        out.append('   <dc:description><rdf:Alt><rdf:li xml:lang="x-default">%s</rdf:li></rdf:Alt></dc:description>'
                   % escape(subject))
    for tag, value in (("pdf:Keywords", keywords), ("xmp:CreatorTool", creator), ("pdf:Producer", producer),
                       ("xmp:CreateDate", created), ("xmp:ModifyDate", modified), ("xmp:MetadataDate", modified)):
        if value is not None:
            out.append("   <%s>%s</%s>" % (tag, escape(value), tag))
    body = "\n".join(out)
    text = ('<?xpacket begin="﻿" id="W5M0MpCehiHzreSzNTczkc9d"?>\n' + prologue
            + '<x:xmpmeta xmlns:x="adobe:ns:meta/">\n <rdf:RDF xmlns:rdf="http://www.w3.org/1999/02/22-rdf-syntax-ns#">\n'
            + '  <rdf:Description rdf:about="" %s%s>\n%s\n%s  </rdf:Description>\n </rdf:RDF>\n</x:xmpmeta>\n'
            % (ns, extra_ns, body, extra)
            + (" " * 79 + "\n") * 4 + '<?xpacket end="w"?>')
    return text.encode("utf-8")


INFO_KEYS = [("title", b"/Title"), ("author", b"/Author"), ("subject", b"/Subject"), ("keywords", b"/Keywords"),
             ("creator", b"/Creator"), ("producer", b"/Producer"), ("creationDate", b"/CreationDate"),
             ("modificationDate", b"/ModDate")]


def metadata_document(name, info, packet, note, custom=(), label=None):
    doc = Doc()
    pdf = doc.pdf
    doc.page([text_op(48, 780, 13, name, b"/F2")]
             + [text_op(48, 750 - 14 * at, 10, line) for at, line in enumerate(wrap(note.split(), 10, 480))])
    extra = []
    metadata = None
    if packet is not None:
        metadata = pdf.add_stream([(b"/Type", b"/Metadata"), (b"/Subtype", b"/XML")], packet)
        extra = [(b"/Metadata", pb.ref(metadata))]
    catalog = doc.catalog(extra)
    info_number = None
    if info is not None:
        pairs = [(key, _ANNOTS.text_string(info[field])) for field, key in INFO_KEYS if field in info]
        info_number = pdf.add(pb.dictionary(pairs + [(pb.name(k), _ANNOTS.text_string(v)) for k, v in custom]))
    data = pdf.serialize(catalog, info_number)
    body = {"note": note, "infoObject": info_number, "metadataObject": metadata, "info": info,
            "customInfo": dict(custom), "packetSha256": sha(packet) if packet is not None else None}
    body.update(label or {})
    return data, label_bytes(name, body)


DATE = "D:20260831000000Z"
BOTH = {"title": "Métadonnées", "author": "Ana Lima", "subject": "What a reader is told", "keywords": "corpus, metadata",
        "creator": "RawPage corpus", "producer": "RawPage corpus generator", "creationDate": DATE, "modificationDate": DATE}
XMP_BOTH = dict(title=BOTH["title"], author=BOTH["author"], subject=BOTH["subject"], keywords=BOTH["keywords"],
                creator=BOTH["creator"], producer=BOTH["producer"], created="2026-08-31T00:00:00Z",
                modified="2026-08-31T00:00:00Z")


def xmp_fields(values):
    """The label's view of a packet: the same field names as /Info's."""
    names = {"created": "creationDate", "modified": "modificationDate"}
    return {names.get(key, key): value for key, value in values.items() if value is not None}


@generator("meta-info-only.pdf")
def meta_info_only():
    return metadata_document("meta-info-only.pdf", BOTH, None, "An Info dictionary and no XMP packet: a save must not invent one.",
                             label={"xmp": None, "disagree": []})


@generator("meta-xmp-only.pdf")
def meta_xmp_only():
    return metadata_document("meta-xmp-only.pdf", None, xmp(**XMP_BOTH), "An XMP packet and no Info dictionary.",
                             label={"xmp": xmp_fields(XMP_BOTH), "disagree": []})


@generator("meta-agree.pdf")
def meta_agree():
    return metadata_document("meta-agree.pdf", BOTH, xmp(**XMP_BOTH), "Both, saying the same.",
                             label={"xmp": xmp_fields(XMP_BOTH), "disagree": []})


@generator("meta-disagree.pdf")
def meta_disagree():
    other = dict(XMP_BOTH, title="Another title, in XMP", author="Ben Okafor", modified="2026-09-15T08:30:00+02:00")
    return metadata_document("meta-disagree.pdf", BOTH, xmp(**other), "Both, and they disagree in the title, the author and the "
                             "modification date: what a reader shows depends on which it reads.",
                             label={"xmp": xmp_fields(other), "disagree": ["title", "author", "modificationDate"]})


@generator("meta-unknown-schema.pdf")
def meta_unknown_schema():
    """Properties no schema of ours names, an attribute form, a comment, and a packet whose whitespace is
    its own: an edit of the title must leave every byte outside the title's element as it was."""
    extra = ('   <!-- a photographer wrote this -->\n   <zoo:Enclosure rdf:parseType="Resource"><zoo:Species>Okapia johnstoni'
             '</zoo:Species>\n\t<zoo:Count>2</zoo:Count></zoo:Enclosure>\n   <zoo:Keeper>Zoë Müller</zoo:Keeper>\n')
    packet = xmp(extra_ns=' xmlns:zoo="http://example.org/ns/zoo/1.0/" zoo:Ticket="A-17"', extra=extra, **XMP_BOTH)
    survive = ["http://example.org/ns/zoo/1.0/", 'zoo:Ticket="A-17"', extra.strip("\n").strip()]
    return metadata_document("meta-unknown-schema.pdf", BOTH, packet, "Both agree, and the packet carries a schema nobody knows.",
                             label={"xmp": xmp_fields(XMP_BOTH), "disagree": [], "mustSurvive": survive})


@generator("meta-custom-info.pdf")
def meta_custom_info():
    return metadata_document("meta-custom-info.pdf", BOTH, None, "Custom keys in the Info dictionary, one of them not ASCII.",
                             custom=[("Department", "Records"), ("Case number", "2026/0831"), ("Référence", "é-17")],
                             label={"xmp": None, "disagree": []})


@generator("meta-malformed.pdf")
def meta_malformed():
    packet = xmp(**XMP_BOTH).replace(b"</dc:title>", b"</dc:titel>", 1)
    return metadata_document("meta-malformed.pdf", BOTH, packet, "An XMP packet that does not parse: shown as malformed and never "
                             "rewritten by an edit.", label={"xmp": None, "malformed": True, "disagree": []})


@generator("meta-entity.pdf")
def meta_entity():
    """A document type declaration with an entity naming a file, used in the title. It must never be
    expanded and nothing read; the path is a file the test makes and watches, so it exists on no machine."""
    packet = xmp(prologue='<!DOCTYPE x [ <!ENTITY rawpageprobe SYSTEM "file:///rawpage-corpus-probe.txt"> ]>\n',
                 **XMP_BOTH).replace(escape(BOTH["title"]).encode("utf-8"), b"&rawpageprobe;", 1)
    return metadata_document("meta-entity.pdf", BOTH, packet, "An XMP packet that declares an external entity and uses it.",
                             label={"xmp": None, "malformed": True, "entity": "rawpageprobe", "disagree": []})


# ---------------------------------------------------------------------------------------------
# Conformance (D8-18, D8-19) -- the good files. The bad ones are Stage 8 T10's, one per rule.
# ---------------------------------------------------------------------------------------------

def conforming(name, version, title, words, packet_of, profile, intent, page_extra=(), ops_extra=(), resources=(),
               catalog_extra=None, info_extra=(), annots=None, objstm=False, fill=b"0.1 0.2 0.5 rg", images=None,
               no_intent=False, more_intents=(), face_options=None, fonts_extra=(), info_override=None,
               resources_on_parent=False):
    """One A4 page in the block face, embedded, with a metadata packet and an output intent.

    The conformance set's hooks (Stage 8 T10), each off by default so the good files are as T1 wrote them:
    `no_intent` writes no /OutputIntents; `more_intents` adds intents (callables: pdf -> object); `face_options` goes to
    `Face`; `fonts_extra` adds fonts to the page's resources (callables: doc -> (key, ref)); `info_override` changes
    the document information's fields AFTER the packet was made of them; `resources_on_parent` (Stage 8 guide I-26)
    writes the page's resources on its page tree node. The objects a label names are left on `doc`:
    `root`, `info`, `intents`, `metadata`, `face`."""
    doc = Doc(version, base14=False)
    doc.resources_on_parent = resources_on_parent
    pdf = doc.pdf
    face = Face(pdf, "RawPageCorpusBlockTT", "TrueType", **(face_options or {}))
    doc.face = face
    ops = [fill]
    for at, line in enumerate([title] + words):
        ops.append(face.show(48, 760 - 34 * at, 18 if at else 24, [BLOCK[c] for c in line]))
    ops += list(ops_extra)
    page = pdf.reserve()
    extra = list(page_extra)
    if annots:
        extra.append((b"/Annots", pb.array([pb.ref(n) for n in annots(doc, page)])))
    if callable(resources):
        resources = resources(doc)
    doc.page(ops, resources, [(b"/Fb", pb.ref(face.object))] + [make(doc) for make in fonts_extra], number=page, extra=extra)
    info = {"title": title.title(), "creator": "RawPage corpus", "producer": "RawPage corpus generator",
            "creationDate": DATE, "modificationDate": DATE}
    packet = packet_of(dict(title=info["title"], creator=info["creator"], producer=info["producer"],
                            created="2026-08-31T00:00:00Z", modified="2026-08-31T00:00:00Z"))
    metadata = pdf.add_stream([(b"/Type", b"/Metadata"), (b"/Subtype", b"/XML")], packet) if packet else None
    doc.metadata = metadata
    if info_override:
        info.update(info_override)
    doc.intents = []
    if not no_intent:
        pairs = [(b"/Type", b"/OutputIntent")] + intent
        if profile is not None:
            components, body = profile
            data, filter_name = pb.flate(body)
            pairs.append((b"/DestOutputProfile", pb.ref(pdf.add_stream(
                [(b"/N", pb.num(components)), (b"/Filter", filter_name)], data))))
        doc.intents.append(pdf.add(pb.dictionary(pairs)))
    doc.intents += [make(pdf) for make in more_intents]
    catalog_pairs = [(b"/OutputIntents", pb.array([pb.ref(n) for n in doc.intents]))] if doc.intents else []
    if metadata is not None:
        catalog_pairs.append((b"/Metadata", pb.ref(metadata)))
    if catalog_extra:
        catalog_pairs += catalog_extra(doc)
    catalog = doc.catalog(catalog_pairs)
    info_number = pdf.add(pb.dictionary(
        [(key, _ANNOTS.text_string(info[field])) for field, key in INFO_KEYS if field in info] + list(info_extra)))
    doc.root, doc.info = catalog, info_number
    data = pdf.serialize(catalog, info_number, objstm=objstm)
    return data, doc


SRGB_INTENT = [(b"/S", b"/GTS_PDFA1"), (b"/OutputConditionIdentifier", b"(sRGB)"), (b"/Info", b"(sRGB, written by the corpus)")]


def pdfa_packet(part):
    return lambda fields: xmp(extra_ns=' xmlns:pdfaid="http://www.aiim.org/pdfa/ns/id/"',
                              extra="   <pdfaid:part>%d</pdfaid:part>\n   <pdfaid:conformance>B</pdfaid:conformance>\n" % part,
                              **fields)


def printed_square(doc, page):
    """An annotation PDF/A admits: printed, not hidden, one normal appearance."""
    ap = doc.form((0, 0, 80, 40), b"0.8 0.2 0.2 RG 2 w 1 1 78 38 re S\n")
    square = doc.pdf.add(pb.dictionary([
        (b"/Type", b"/Annot"), (b"/Subtype", b"/Square"), (b"/Rect", pb.rect(400, 560, 480, 600)), (b"/F", b"4"),
        (b"/P", pb.ref(page)), (b"/C", b"[ 0.8 0.2 0.2 ]"), (b"/Contents", b"(a square)"),
        (b"/AP", pb.dictionary([(b"/N", pb.ref(ap))]))]))
    link = doc.pdf.add(pb.dictionary([
        (b"/Type", b"/Annot"), (b"/Subtype", b"/Link"), (b"/Rect", pb.rect(48, 750, 200, 784)), (b"/F", b"4"),
        (b"/P", pb.ref(page)), (b"/Border", b"[ 0 0 0 ]"), (b"/A", b"<< /S /URI /URI (https://example.org/) >>")]))
    return [square, link]


def jpeg_resource(doc):
    w, h = 64, 48
    blob = jpegenc.encode(w, h, list(photo(w, h)), 3)
    number = doc.pdf.add_stream([(b"/Type", b"/XObject"), (b"/Subtype", b"/Image"), (b"/Width", pb.num(w)),
                                 (b"/Height", pb.num(h)), (b"/ColorSpace", b"/DeviceRGB"), (b"/BitsPerComponent", b"8"),
                                 (b"/Filter", b"/DCTDecode")], blob)
    return (b"/XObject", pb.dictionary([(b"/Im0", pb.ref(number))]))


DRAW_JPEG = b"q 160 0 0 120 48 420 cm /Im0 Do Q"


@generator("conform/good-a1b.pdf")
def good_a1b():
    data, _ = conforming("conform/good-a1b.pdf", "1.4", "ARCHIVE ONE", ["PDF/A-1B, ONE PAGE", "EVERY FONT EMBEDDED",
                                                                       "COLOUR BY AN OUTPUT INTENT"],
                         pdfa_packet(1), (3, iccenc.srgb()), SRGB_INTENT, ops_extra=[DRAW_JPEG],
                         resources=lambda doc: [jpeg_resource(doc)], annots=printed_square)
    return data, label_bytes("conform/good-a1b.pdf", {"target": "PDF/A-1b", "violations": [], "judge": "veraPDF, in CI"})


@generator("conform/good-a2b.pdf")
def good_a2b():
    """What part 1 forbids and part 2 admits: object streams, a blend mode and constant alpha."""
    data, _ = conforming("conform/good-a2b.pdf", "1.7", "ARCHIVE TWO", ["PDF/A-2B, ONE PAGE", "OBJECT STREAMS", "TRANSPARENCY"],
                         pdfa_packet(2), (3, iccenc.srgb()), SRGB_INTENT,
                         ops_extra=[DRAW_JPEG, b"q /Gx gs 0.9 0.7 0.1 rg 120 440 160 60 re f Q"],
                         resources=lambda doc: [jpeg_resource(doc), (b"/ExtGState",
                                                                     b"<< /Gx << /Type /ExtGState /BM /Multiply /ca 0.7 >> >>")],
                         page_extra=[(b"/Group", b"<< /S /Transparency /CS /DeviceRGB >>")], annots=printed_square, objstm=True)
    return data, label_bytes("conform/good-a2b.pdf", {"target": "PDF/A-2b", "violations": [], "judge": "veraPDF, in CI"})


@generator("conform/good-a3b.pdf")
def good_a3b():
    """Part 3's own freedom: an attachment of any type, with its relationship to the document."""
    def attached(doc):
        payload = b"item,quantity\npaper,500\ntoner,2\n"
        embedded = doc.pdf.add_stream([
            (b"/Type", b"/EmbeddedFile"), (b"/Subtype", b"/text#2Fcsv"),
            (b"/Params", pb.dictionary([(b"/ModDate", pb.literal(DATE)), (b"/Size", pb.num(len(payload)))]))], payload)
        spec = doc.pdf.add(pb.dictionary([
            (b"/Type", b"/Filespec"), (b"/F", b"(items.csv)"), (b"/UF", b"(items.csv)"), (b"/Desc", b"(The items as data)"),
            (b"/AFRelationship", b"/Data"), (b"/EF", pb.dictionary([(b"/F", pb.ref(embedded)), (b"/UF", pb.ref(embedded))]))]))
        return [(b"/AF", pb.array([pb.ref(spec)])), (b"/Names", pb.dictionary([
            (b"/EmbeddedFiles", pb.dictionary([(b"/Names", pb.array([b"(items.csv)", pb.ref(spec)]))]))]))]
    data, _ = conforming("conform/good-a3b.pdf", "1.7", "ARCHIVE THREE", ["PDF/A-3B, ONE PAGE", "AND ITS DATA ATTACHED"],
                         pdfa_packet(3), (3, iccenc.srgb()), SRGB_INTENT, catalog_extra=attached)
    return data, label_bytes("conform/good-a3b.pdf", {"target": "PDF/A-3b", "violations": [], "judge": "veraPDF, in CI",
                                                      "attachment": "items.csv"})


def trimmed():
    return [(b"/TrimBox", pb.rect(20, 20, A4[0] - 20, A4[1] - 20)), (b"/BleedBox", pb.rect(10, 10, A4[0] - 10, A4[1] - 10))]


NO_JUDGE = "nothing: no free PDF/X validator exists (Stage8-SaveExport-Plan.md P-5)"


@generator("conform/good-x1a.pdf")
def good_x1a():
    """CMYK and a spot ink, a registered printing condition named and not embedded, no transparency."""
    spot = b"[ /Separation /RawPageTeal /DeviceCMYK << /FunctionType 2 /Domain [ 0 1 ] /C0 [ 0 0 0 0 ] /C1 [ 1 0 0.2 0.1 ] /N 1 >> ]"
    data, _ = conforming("conform/good-x1a.pdf", "1.4", "PRINT ONE", ["PDF/X-1A, CMYK AND A SPOT INK"], lambda fields: b"", None,
                         [(b"/S", b"/GTS_PDFX"), (b"/OutputConditionIdentifier", b"(CGATS TR 001)"),
                          (b"/RegistryName", b"(http://www.color.org)"), (b"/Info", b"(SWOP, a registered printing condition)")],
                         page_extra=trimmed(), fill=b"0 0 0 1 k",
                         ops_extra=[b"0.8 0.3 0 0 k 48 520 120 80 re f", b"/Cs0 cs 0.7 scn 200 520 120 80 re f"],
                         resources=[(b"/ColorSpace", b"<< /Cs0 " + spot + b" >>")],
                         info_extra=[(b"/GTS_PDFXVersion", b"(PDF/X-1a:2003)"), (b"/Trapped", b"/False")])
    return data, label_bytes("conform/good-x1a.pdf", {"target": "PDF/X-1a", "violations": [], "judge": NO_JUDGE})


@generator("conform/good-x4.pdf")
def good_x4():
    """Live transparency, and a GREY printing condition whose output profile is ours: every CMYK one is
    somebody's measurement (corpus/iccenc.py)."""
    def packet(fields):
        return xmp(extra_ns=' xmlns:pdfxid="http://www.npes.org/pdfx/ns/id/" xmlns:xmpMM="http://ns.adobe.com/xap/1.0/mm/"',
                   extra="   <pdfxid:GTS_PDFXVersion>PDF/X-4</pdfxid:GTS_PDFXVersion>\n   <pdf:Trapped>False</pdf:Trapped>\n"
                         "   <xmpMM:DocumentID>uuid:8a5e6c1e-0831-4f1a-9c1b-000000000004</xmpMM:DocumentID>\n"
                         "   <xmpMM:RenditionClass>default</xmpMM:RenditionClass>\n   <xmpMM:VersionID>1</xmpMM:VersionID>\n",
                   **fields)
    data, _ = conforming("conform/good-x4.pdf", "1.6", "PRINT FOUR", ["PDF/X-4, GREY", "TRANSPARENCY LEFT LIVE"], packet,
                         (1, iccenc.grey()), [(b"/S", b"/GTS_PDFX"), (b"/OutputConditionIdentifier", b"(RawPage grey)"),
                                              (b"/Info", b"(A grey printing condition written by the corpus)")],
                         page_extra=trimmed() + [(b"/Group", b"<< /S /Transparency /CS /DeviceGray >>")], fill=b"0 g",
                         ops_extra=[b"0.6 g 48 480 160 100 re f", b"q /Gx gs 0.3 g 120 440 160 100 re f Q"],
                         resources=[(b"/ExtGState", b"<< /Gx << /Type /ExtGState /ca 0.5 >> >>")],
                         info_extra=[(b"/Trapped", b"/False")])
    return data, label_bytes("conform/good-x4.pdf", {"target": "PDF/X-4", "violations": [], "judge": NO_JUDGE})


# ---------------------------------------------------------------------------------------------
# Conformance (D8-18) -- the BAD files, Stage 8 T10's: one per rule of pdf/ops/ConformanceRules.def, each its good
# file with ONE fault. A label names the rule, the target it is checked as, the object at fault and its page (-1: the
# file itself, or the document), and a byte pattern the fault left -- `present` in this file and not its good twin, or
# `absent` from it and in the twin -- which corpus/exportcheck.py holds to the bytes without asking the checker.
# The order is the table's; `tst_conformance` (guide A-61) fails a rule with no file here, a file that does not fire its
# rule, and one that fires any other. The PDF/A ones are also handed to veraPDF in CI (guide A-63); the PDF/X ones
# to nobody (P-5).
# ---------------------------------------------------------------------------------------------

BAD = []
GOOD_OF = {"PDF/A-1b": "conform/good-a1b.pdf", "PDF/A-2b": "conform/good-a2b.pdf", "PDF/A-3b": "conform/good-a3b.pdf",
           "PDF/X-1a": "conform/good-x1a.pdf", "PDF/X-4": "conform/good-x4.pdf"}


def bad(rule, target, fault):
    """Registers `conform/bad-<rule>.pdf`. The builder returns (data, object, page, present, absent)."""
    def register(function):
        name = "conform/bad-%s.pdf" % rule

        def build():
            data, culprit, page, present, absent = function(name)
            body = {"target": target, "rule": rule, "object": culprit, "page": page, "fault": fault,
                    "base": "export/" + GOOD_OF[target], "present": present, "absent": absent,
                    "judge": "our checker; veraPDF in CI" if target.startswith("PDF/A") else NO_JUDGE}
            return data, label_bytes(name, body)
        FILES[name] = build
        BAD.append((rule, target, fault))
        return function
    return register


def words_of(name):
    """The file's own line: its rule in the block face's letters, `fontWidths` -> `BAD: FONT WIDTHS`."""
    rule = name.replace("conform/bad-", "").replace(".pdf", "")
    return "BAD: " + re.sub(r"([a-z])([A-Z])", r"\1 \2", rule).upper()


def a1(name, **over):
    args = dict(page_extra=(), ops_extra=[DRAW_JPEG], resources=lambda doc: [jpeg_resource(doc)], annots=printed_square)
    packet = over.pop("packet_of", pdfa_packet(1))
    args.update(over)
    return conforming(name, "1.4", "ARCHIVE ONE", ["PDF/A-1B, ONE PAGE", words_of(name)], packet, (3, iccenc.srgb()),
                      SRGB_INTENT, **args)


def a2(name, **over):
    args = dict(ops_extra=[DRAW_JPEG, b"q /Gx gs 0.9 0.7 0.1 rg 120 440 160 60 re f Q"],
                resources=lambda doc: [jpeg_resource(doc), (b"/ExtGState", b"<< /Gx << /Type /ExtGState /BM /Multiply /ca 0.7 >> >>")],
                page_extra=[(b"/Group", b"<< /S /Transparency /CS /DeviceRGB >>")], annots=printed_square, objstm=True)
    args.update(over)
    return conforming(name, "1.7", "ARCHIVE TWO", ["PDF/A-2B, ONE PAGE", words_of(name)], pdfa_packet(2), (3, iccenc.srgb()),
                      SRGB_INTENT, **args)


def csv_attachment(doc, relationship=True, record=None):
    payload = b"item,quantity\npaper,500\ntoner,2\n"
    embedded = doc.pdf.add_stream([
        (b"/Type", b"/EmbeddedFile"), (b"/Subtype", b"/text#2Fcsv"),
        (b"/Params", pb.dictionary([(b"/ModDate", pb.literal(DATE)), (b"/Size", pb.num(len(payload)))]))], payload)
    spec = doc.pdf.add(pb.dictionary(
        [(b"/Type", b"/Filespec"), (b"/F", b"(items.csv)"), (b"/UF", b"(items.csv)"), (b"/Desc", b"(The items as data)")]
        + ([(b"/AFRelationship", b"/Data")] if relationship else [])
        + [(b"/EF", pb.dictionary([(b"/F", pb.ref(embedded)), (b"/UF", pb.ref(embedded))]))]))
    if record is not None:
        record["spec"] = spec
    return [(b"/AF", pb.array([pb.ref(spec)])), (b"/Names", pb.dictionary([
        (b"/EmbeddedFiles", pb.dictionary([(b"/Names", pb.array([b"(items.csv)", pb.ref(spec)]))]))]))]


def jpeg_image(doc, extra=(), w=64, h=48):
    blob = jpegenc.encode(w, h, list(photo(w, h)), 3)
    return doc.pdf.add_stream([(b"/Type", b"/XObject"), (b"/Subtype", b"/Image"), (b"/Width", pb.num(w)),
                               (b"/Height", pb.num(h)), (b"/ColorSpace", b"/DeviceRGB"), (b"/BitsPerComponent", b"8"),
                               (b"/Filter", b"/DCTDecode")] + list(extra), blob)


def with_xobjects(record, image_extra=(), more=()):
    """The page's /XObject: the JPEG (`Im0`, with `image_extra`) and `more` (callables: doc -> (name, number))."""
    def make(doc):
        extra = image_extra(doc) if callable(image_extra) else image_extra
        record["image"] = jpeg_image(doc, extra)
        pairs = [(b"/Im0", pb.ref(record["image"]))]
        for one in more:
            key, number = one(doc)
            record[key.decode("ascii")] = number
            pairs.append((key, pb.ref(number)))
        return [(b"/XObject", pb.dictionary(pairs))]
    return make


def with_state(record, state):
    """The page's resources: the JPEG and one INDIRECT graphics state `Gs`."""
    def make(doc):
        record["state"] = doc.pdf.add(state(doc) if callable(state) else state)
        return [jpeg_resource(doc), (b"/ExtGState", pb.dictionary([(b"/Gs", pb.ref(record["state"]))]))]
    return make


def square_with(record, flags=b"4", extra=(), appearance=True, more_appearances=False):
    """`printed_square`'s pair with the square changed, and the square's number recorded."""
    def annots(doc, page):
        ap = doc.form((0, 0, 80, 40), b"0.8 0.2 0.2 RG 2 w 1 1 78 38 re S\n")
        pairs = [(b"/Type", b"/Annot"), (b"/Subtype", b"/Square"), (b"/Rect", pb.rect(400, 560, 480, 600)), (b"/F", flags),
                 (b"/P", pb.ref(page)), (b"/C", b"[ 0.8 0.2 0.2 ]"), (b"/Contents", b"(a square)")] + list(extra)
        if appearance:
            states = [(b"/N", pb.ref(ap))] + ([(b"/D", pb.ref(ap))] if more_appearances else [])
            pairs.append((b"/AP", pb.dictionary(states)))
        record["square"] = doc.pdf.add(pb.dictionary(pairs))
        link = doc.pdf.add(pb.dictionary([
            (b"/Type", b"/Annot"), (b"/Subtype", b"/Link"), (b"/Rect", pb.rect(48, 750, 200, 784)), (b"/F", b"4"),
            (b"/P", pb.ref(page)), (b"/Border", b"[ 0 0 0 ]"), (b"/A", b"<< /S /URI /URI (https://example.org/) >>")]))
        return [record["square"], link]
    return annots


def objstm_number(data):
    found = re.search(rb"(\d+) 0 obj\s*<<[^>]*?/Type /ObjStm", data)
    return int(found.group(1))


@bad("fileHeader", "PDF/A-1b", "The header's comment line is four ASCII letters, not four bytes above 127.")
def bad_file_header(name):
    data, _ = a1(name)
    assert data.count(b"%\xe2\xe3\xcf\xd3\n") == 1
    return data.replace(b"%\xe2\xe3\xcf\xd3\n", b"%RAWP\n"), -1, -1, "%RAWP", None


@bad("trailerId", "PDF/A-1b", "The trailer has no /ID: it is blanked to spaces of the same length.")
def bad_trailer_id(name):
    data, _ = a1(name)
    found = re.search(rb"/ID \[ <[0-9A-Fa-f]+> <[0-9A-Fa-f]+> \]", data)
    return data[:found.start()] + b" " * (found.end() - found.start()) + data[found.end():], -1, -1, None, "/ID ["


@bad("afterEof", "PDF/A-1b", "A comment line follows the last %%EOF.")
def bad_after_eof(name):
    data, _ = a1(name)
    return data + b"% written after the end\n", -1, -1, "written after the end", None


@bad("streamExternal", "PDF/A-1b", "The JPEG image's stream dictionary has an /FDecodeParms entry.")
def bad_stream_external(name):
    record = {}
    data, doc = a1(name, resources=with_xobjects(record, [(b"/FDecodeParms", b"<< >>")]))
    return data, record["image"], 0, "/FDecodeParms", None


@bad("lzw", "PDF/A-1b", "A form XObject drawn on the page is compressed with LZWDecode.")
def bad_lzw(name):
    record = {}

    def form(doc):
        body, filter_name = pb.lzw(b"0.2 0.6 0.3 rg 300 300 60 40 re f\n")
        return b"/Fz", doc.pdf.add_stream([(b"/Type", b"/XObject"), (b"/Subtype", b"/Form"), (b"/BBox", pb.rect(0, 0, 595, 842)),
                                           (b"/Resources", b"<< >>"), (b"/Filter", filter_name)], body)
    data, _ = a1(name, resources=with_xobjects(record, more=[form]), ops_extra=[DRAW_JPEG, b"/Fz Do"])
    return data, record["/Fz"], 0, "/LZWDecode", None


@bad("objectStreams", "PDF/A-1b", "The objects are packed in an object stream, with a cross-reference stream.")
def bad_object_streams(name):
    data, _ = a1(name, objstm=True)
    return data, objstm_number(data), -1, "/ObjStm", None


@bad("jpx", "PDF/A-1b", "The image is JPEG 2000, a filter PDF 1.4 -- which part 1 is -- does not have.")
def bad_jpx(name):
    record = {}

    def resources(doc):
        rings = [0 if 14 * 14 <= (x - 32) ** 2 + (y - 32) ** 2 <= 24 * 24 else 255 for y in range(64) for x in range(64)]
        record["image"] = doc.pdf.add_stream([(b"/Type", b"/XObject"), (b"/Subtype", b"/Image"), (b"/Width", pb.num(64)),
                                              (b"/Height", pb.num(64)), (b"/ColorSpace", b"/DeviceGray"),
                                              (b"/BitsPerComponent", b"8"), (b"/Filter", b"/JPXDecode")],
                                             jpxenc.encode(64, 64, rings, 1))
        return [(b"/XObject", pb.dictionary([(b"/Im0", pb.ref(record["image"]))]))]
    data, _ = a1(name, resources=resources)
    return data, record["image"], 0, "/JPXDecode", None


@bad("pageTree", "PDF/A-1b", "The page tree's node says /Count 2 over its one page (guide I-26).")
def bad_page_tree(name):
    data, doc = a1(name)
    assert data.count(b"/Count 1 ") == 1
    return data.replace(b"/Count 1 ", b"/Count 2 "), doc.parent, -1, "/Count 2 ", None


@bad("embeddedFile", "PDF/A-1b", "A CSV file is embedded, which part 1 does not allow at all.")
def bad_embedded_file(name):
    record = {}
    data, _ = a1(name, catalog_extra=lambda doc: csv_attachment(doc, record=record))
    return data, record["spec"], -1, "/EmbeddedFiles", None


@bad("embeddedFileNotPdfA", "PDF/A-2b", "A CSV file is embedded; part 2 embeds only PDF/A-1 or -2 files.")
def bad_embedded_not_pdfa(name):
    record = {}
    data, _ = a2(name, catalog_extra=lambda doc: csv_attachment(doc, record=record))
    return data, record["spec"], -1, "/EmbeddedFiles", None


@bad("embeddedFileRelation", "PDF/A-3b", "The attachment's file specification has no /AFRelationship.")
def bad_embedded_relation(name):
    record = {}
    data, _ = conforming(name, "1.7", "ARCHIVE THREE", ["PDF/A-3B, ONE PAGE", words_of(name)], pdfa_packet(3), (3, iccenc.srgb()),
                         SRGB_INTENT, catalog_extra=lambda doc: csv_attachment(doc, relationship=False, record=record))
    return data, record["spec"], -1, None, "/AFRelationship"


@bad("optionalContent", "PDF/A-1b", "The catalog has /OCProperties: a layer, which part 1 does not have.")
def bad_optional_content(name):
    def layers(doc):
        group = doc.pdf.add(b"<< /Type /OCG /Name (Notes) >>")
        return [(b"/OCProperties", pb.dictionary([(b"/OCGs", pb.array([pb.ref(group)])), (b"/D", pb.dictionary([
            (b"/Order", pb.array([pb.ref(group)])), (b"/ON", pb.array([pb.ref(group)]))]))]))]
    data, doc = a1(name, catalog_extra=layers)
    return data, doc.root, -1, "/OCProperties", None


@bad("optionalContentConfig", "PDF/A-2b", "A layer, and its default configuration /D has no /Name (guide I-26).")
def bad_optional_content_config(name):
    def layers(doc):
        group = doc.pdf.add(b"<< /Type /OCG /Name (Notes) >>")
        return [(b"/OCProperties", pb.dictionary([(b"/OCGs", pb.array([pb.ref(group)])), (b"/D", pb.dictionary([
            (b"/Order", pb.array([pb.ref(group)])), (b"/ON", pb.array([pb.ref(group)]))]))]))]
    data, doc = a2(name, catalog_extra=layers)
    return data, doc.root, -1, "/OCProperties", None


def transparent_state(rule, fault, state, present):
    @bad(rule, "PDF/A-1b", fault)
    def build(name):
        record = {}
        data, _ = a1(name, resources=with_state(record, state), ops_extra=[DRAW_JPEG, b"q /Gs gs 0.9 0.5 0.1 rg 300 600 80 60 re f Q"])
        return data, record["state"], 0, present, None
    return build


def mask_state(doc):
    group = doc.pdf.add_stream([(b"/Type", b"/XObject"), (b"/Subtype", b"/Form"), (b"/BBox", pb.rect(0, 0, 595, 842)),
                                (b"/Group", b"<< /S /Transparency /CS /DeviceGray >>"), (b"/Resources", b"<< >>")],
                               b"0.5 g 0 0 595 842 re f\n")
    return pb.dictionary([(b"/Type", b"/ExtGState"), (b"/SMask", pb.dictionary([
        (b"/Type", b"/Mask"), (b"/S", b"/Luminosity"), (b"/G", pb.ref(group))]))])


transparent_state("softMask", "A graphics state with a luminosity soft mask paints a rectangle.", mask_state, "/S /Luminosity")
transparent_state("blendMode", "A graphics state with /BM /Multiply paints a rectangle.",
                  b"<< /Type /ExtGState /BM /Multiply >>", "/BM /Multiply")
transparent_state("constantAlpha", "A graphics state with /ca 0.5 paints a rectangle.", b"<< /Type /ExtGState /ca 0.5 >>", "/ca 0.5")


@bad("imageSoftMask", "PDF/A-1b", "The JPEG image has a soft mask, a grey image.")
def bad_image_soft_mask(name):
    record = {}

    def mask(doc):
        samples = bytes((x * 255 // 7) for _ in range(8) for x in range(8))
        body, filter_name = pb.flate(samples)
        smask = doc.pdf.add_stream([(b"/Type", b"/XObject"), (b"/Subtype", b"/Image"), (b"/Width", b"8"), (b"/Height", b"8"),
                                    (b"/ColorSpace", b"/DeviceGray"), (b"/BitsPerComponent", b"8"), (b"/Filter", filter_name)], body)
        return [(b"/SMask", pb.ref(smask))]
    data, _ = a1(name, resources=with_xobjects(record, mask))
    return data, record["image"], 0, "/SMask", None


@bad("transparencyGroup", "PDF/A-1b", "A form XObject drawn on the page is a transparency group.")
def bad_transparency_group(name):
    record = {}

    def form(doc):
        return b"/Fg", doc.pdf.add_stream([(b"/Type", b"/XObject"), (b"/Subtype", b"/Form"), (b"/BBox", pb.rect(0, 0, 595, 842)),
                                           (b"/Group", b"<< /S /Transparency >>"), (b"/Resources", b"<< >>")],
                                          b"0.3 0.3 0.8 rg 100 100 50 50 re f\n")
    data, _ = a1(name, resources=with_xobjects(record, more=[form]), ops_extra=[DRAW_JPEG, b"/Fg Do"])
    return data, record["/Fg"], 0, "/S /Transparency", None


@bad("deviceColourNoIntent", "PDF/A-1b", "There is no output intent, and the page paints in DeviceRGB.")
def bad_device_no_intent(name):
    data, doc = a1(name, no_intent=True)
    return data, doc.pages[0], 0, None, "/OutputIntents"


@bad("deviceColourMismatch", "PDF/A-1b", "A rectangle is filled in DeviceCMYK under an RGB output intent.")
def bad_device_mismatch(name):
    data, doc = a1(name, ops_extra=[DRAW_JPEG, b"0 0 0 1 k 400 300 50 50 re f"])
    return data, doc.pages[0], 0, "0 0 0 1 k", None


@bad("outputIntentsDiffer", "PDF/A-1b", "A second output intent names a second, separate copy of the profile.")
def bad_intents_differ(name):
    def second(pdf):
        body, filter_name = pb.flate(iccenc.srgb())
        profile = pdf.add_stream([(b"/N", b"3"), (b"/Filter", filter_name)], body)
        return pdf.add(pb.dictionary([(b"/Type", b"/OutputIntent"), (b"/S", b"/GTS_PDFX"),
                                      (b"/OutputConditionIdentifier", b"(sRGB)"), (b"/DestOutputProfile", pb.ref(profile))]))
    data, doc = a1(name, more_intents=[second])
    return data, doc.intents[1], -1, "/GTS_PDFX", None


@bad("imageInterpolate", "PDF/A-1b", "The JPEG image asks for /Interpolate true.")
def bad_image_interpolate(name):
    record = {}
    data, _ = a1(name, resources=with_xobjects(record, [(b"/Interpolate", b"true")]))
    return data, record["image"], 0, "/Interpolate true", None


@bad("imageAlternates", "PDF/A-1b", "The JPEG image has /Alternates: a second image for printing.")
def bad_image_alternates(name):
    record = {}

    def alternates(doc):
        other = jpeg_image(doc, w=32, h=24)
        return [(b"/Alternates", pb.array([pb.dictionary([(b"/Image", pb.ref(other)), (b"/DefaultForPrinting", b"true")])]))]
    data, _ = a1(name, resources=with_xobjects(record, alternates))
    return data, record["image"], 0, "/Alternates", None


@bad("postScript", "PDF/A-1b", "A PostScript XObject is painted on the page.")
def bad_postscript(name):
    record = {}

    def postscript(doc):
        return b"/Ps", doc.pdf.add_stream([(b"/Type", b"/XObject"), (b"/Subtype", b"/PS")], b"% RawPage corpus\n0 0 moveto\n")
    data, _ = a1(name, resources=with_xobjects(record, more=[postscript]), ops_extra=[DRAW_JPEG, b"/Ps Do"])
    return data, record["/Ps"], 0, "/Subtype /PS", None


@bad("transferFunction", "PDF/A-1b", "A graphics state with a transfer function, /TR /Identity, paints a rectangle.")
def bad_transfer(name):
    record = {}
    data, _ = a1(name, resources=with_state(record, b"<< /Type /ExtGState /TR /Identity >>"),
                 ops_extra=[DRAW_JPEG, b"q /Gs gs 0.9 0.5 0.1 rg 300 600 80 60 re f Q"])
    return data, record["state"], 0, "/TR /Identity", None


@bad("renderingIntent", "PDF/A-1b", "The content names a rendering intent nobody defines: /RawPageIntent ri.")
def bad_rendering_intent(name):
    data, doc = a1(name, ops_extra=[DRAW_JPEG, b"/RawPageIntent ri"])
    return data, doc.pages[0], 0, "/RawPageIntent ri", None


@bad("unknownOperator", "PDF/A-1b", "The content holds an operator nobody defines: rawpageop.")
def bad_unknown_operator(name):
    data, doc = a1(name, ops_extra=[DRAW_JPEG, b"rawpageop"])
    return data, doc.pages[0], 0, "rawpageop", None


@bad("pageResources", "PDF/A-2b", "The page has no /Resources of its own: its page tree node holds them (guide I-26).")
def bad_page_resources(name):
    data, doc = a2(name, resources_on_parent=True)
    return data, doc.pages[0], 0, "/Count 1 /Resources", None


@bad("fontNotEmbedded", "PDF/A-1b", "A line is shown in Helvetica, which the file does not embed.")
def bad_font_not_embedded(name):
    record = {}

    def helvetica(doc):
        record["font"] = pb.base14(doc.pdf, "Helvetica")
        return b"/Fh", pb.ref(record["font"])
    data, _ = a1(name, fonts_extra=[helvetica], ops_extra=[DRAW_JPEG, b"BT /Fh 12 Tf 48 300 Td (Not embedded) Tj ET"])
    return data, record["font"], 0, "/BaseFont /Helvetica", None


@bad("fontWidths", "PDF/A-1b", "The /Widths entry of the code for A is 150 units wider than the program's advance.")
def bad_font_widths(name):
    data, doc = a1(name, face_options={"width_shift": (ord("A"), 150)})
    return data, doc.face.object, 0, None, None


@bad("fontGlyphs", "PDF/A-1b", "The block face draws a lower-case q, a code its program has no glyph for (guide I-26).")
def bad_font_glyphs(name):
    data, doc = a1(name, ops_extra=[DRAW_JPEG, b"BT /Fb 18 Tf 1 0 0 1 48 400 Tm (q) Tj ET"])
    return data, doc.face.object, 0, "(q) Tj", None


def type1_program(name, glyphs):
    """A Type 1 font program (Adobe Type 1 Font Format): its clear part, its eexec part and its trailer, binary. `glyphs`
    are (name, width, box or None) -- a box drawn as one filled rectangle, in Type 1 charstring operators."""
    def number(v):
        if -107 <= v <= 107:
            return bytes([v + 139])
        if 108 <= v <= 1131:
            v -= 108
            return bytes([v // 256 + 247, v % 256])
        v = -v - 108
        return bytes([v // 256 + 251, v % 256])

    def encrypt(data, r, lead=4):
        out = bytearray()
        for c in bytes(lead) + data:
            x = c ^ (r >> 8)
            out.append(x)
            r = ((x + r) * 52845 + 22719) & 0xFFFF
        return bytes(out)

    def charstring(width, box):
        body = number(0) + number(width) + b"\x0d"                            # hsbw
        if box:
            x0, y0, x1, y1 = box
            body += (number(x0) + number(y0) + b"\x15" + number(x1 - x0) + b"\x05" + number(y1 - y0) + b"\x07"
                     + number(x0 - x1) + b"\x06" + b"\x09")                    # rmoveto, rlineto, vlineto, hlineto, closepath
        return encrypt(body + b"\x0e", 4330)                                  # endchar

    clear = (b"%!PS-AdobeFont-1.0: " + name + b" 001.000\n11 dict begin\n/FontName /" + name + b" def\n"
             b"/Encoding StandardEncoding def\n/PaintType 0 def\n/FontType 1 def\n/FontMatrix [0.001 0 0 0.001 0 0] readonly def\n"
             b"/FontBBox {0 0 600 700} readonly def\ncurrentdict end\ncurrentfile eexec\n")
    strings = b"".join(b"/" + g + b" %d RD " % len(cs) + cs + b" ND\n" for g, cs in ((g, charstring(w, box)) for g, w, box in glyphs))
    private = (b"dup /Private 8 dict dup begin\n/RD{string currentfile exch readstring pop}executeonly def\n"
               b"/ND{noaccess def}executeonly def\n/NP{noaccess put}executeonly def\n/BlueValues [] def\n/MinFeature{16 16} def\n"
               b"/password 5839 def\n2 index /CharStrings %d dict dup begin\n" % len(glyphs) + strings +
               b"end\nend\nreadonly put\nnoaccess put\ndup /FontName get exch definefont pop\nmark currentfile closefile\n")
    return clear, encrypt(private, 55665), (b"0" * 64 + b"\n") * 8 + b"cleartomark\n"


def subset_type1(record, charset, referenced_names=False):
    """A subset Type 1 font, `/Ft`, of three glyphs (.notdef, a, b) and the `/CharSet` given (guide I-47). With
    `referenced_names` its `/BaseFont` and `/FontName` are each an object of their own, `400 0 R`, as pdfTeX writes the
    fonts of a figure it includes (guide I-50)."""
    def make(doc):
        clear, private, trailer = type1_program(b"RawPageCorpusType1", [
            (b".notdef", 250, None), (b"a", 500, (50, 0, 450, 500)), (b"b", 500, (50, 0, 450, 700))])
        program = doc.pdf.add_stream([(b"/Length1", pb.num(len(clear))), (b"/Length2", pb.num(len(private))),
                                      (b"/Length3", pb.num(len(trailer)))], clear + private + trailer)
        name = b"/RPCTYA+RawPageCorpusType1"
        font_name = pb.ref(doc.pdf.add(name)) if referenced_names else name
        base_font = pb.ref(doc.pdf.add(name)) if referenced_names else name
        descriptor = doc.pdf.add(pb.dictionary([
            (b"/Type", b"/FontDescriptor"), (b"/FontName", font_name), (b"/Flags", b"32"),
            (b"/FontBBox", b"[ 0 0 600 700 ]"), (b"/ItalicAngle", b"0"), (b"/Ascent", b"700"), (b"/Descent", b"0"),
            (b"/CapHeight", b"700"), (b"/StemV", b"80"), (b"/CharSet", b"(" + charset + b")"), (b"/FontFile", pb.ref(program))]))
        record["font"] = doc.pdf.add(pb.dictionary([
            (b"/Type", b"/Font"), (b"/Subtype", b"/Type1"), (b"/BaseFont", base_font), (b"/FirstChar", b"97"),
            (b"/LastChar", b"98"), (b"/Widths", b"[ 500 500 ]"), (b"/Encoding", b"/WinAnsiEncoding"),
            (b"/FontDescriptor", pb.ref(descriptor))]))
        return (b"/Ft", pb.ref(record["font"]))
    return make


@bad("fontCharSet", "PDF/A-1b", "A subset Type 1 font's /CharSet lists /a, and its program holds /b too (guide I-47); "
     "the font is drawn in a form, its /BaseFont and /FontName each a reference, as pdfTeX writes a figure's (guide I-50).")
def bad_font_charset(name):
    record = {}
    font = subset_type1(record, b"/a", referenced_names=True)

    def form(doc):
        key, ref = font(doc)
        return b"/Fz", doc.pdf.add_stream([(b"/Type", b"/XObject"), (b"/Subtype", b"/Form"), (b"/BBox", pb.rect(0, 0, 595, 842)),
                                           (b"/Resources", pb.dictionary([(b"/Font", pb.dictionary([(key, ref)]))]))],
                                          b"BT /Ft 24 Tf 1 0 0 1 48 300 Tm (ab) Tj ET\n")
    data, _ = a1(name, resources=with_xobjects(record, more=[form]), ops_extra=[DRAW_JPEG, b"/Fz Do"])
    return data, record["font"], 0, "/CharSet (/a)", None


@bad("trueTypeEncoding", "PDF/A-1b", "The non-symbolic TrueType font has no /Encoding.")
def bad_truetype_encoding(name):
    data, doc = a1(name, face_options={"encoding_written": False})
    return data, doc.face.object, 0, None, "/WinAnsiEncoding"


@bad("annotationType", "PDF/A-1b", "A Sound annotation, printed and with its appearance, is on the page.")
def bad_annotation_type(name):
    record = {}

    def annots(doc, page):
        sound = doc.pdf.add_stream([(b"/Type", b"/Sound"), (b"/R", b"8000"), (b"/C", b"1"), (b"/B", b"8"), (b"/E", b"/Raw")],
                                   bytes(range(0, 256, 8)))
        ap = doc.form((0, 0, 20, 20), b"0.2 0.2 0.8 RG 1 w 1 1 18 18 re S\n")
        record["sound"] = doc.pdf.add(pb.dictionary([
            (b"/Type", b"/Annot"), (b"/Subtype", b"/Sound"), (b"/Rect", pb.rect(500, 700, 520, 720)), (b"/F", b"4"),
            (b"/P", pb.ref(page)), (b"/Sound", pb.ref(sound)), (b"/AP", pb.dictionary([(b"/N", pb.ref(ap))]))]))
        return printed_square(doc, page) + [record["sound"]]
    data, _ = a1(name, annots=annots)
    return data, record["sound"], 0, "/Subtype /Sound", None


@bad("annotationFlags", "PDF/A-1b", "The square annotation's flags are 6: printed AND hidden.")
def bad_annotation_flags(name):
    record = {}
    data, _ = a1(name, annots=square_with(record, flags=b"6"))
    return data, record["square"], 0, "/F 6", None


@bad("annotationAlpha", "PDF/A-1b", "The square annotation has /CA 0.5.")
def bad_annotation_alpha(name):
    record = {}
    data, _ = a1(name, annots=square_with(record, extra=[(b"/CA", b"0.5")]))
    return data, record["square"], 0, "/CA 0.5", None


@bad("appearanceKeys", "PDF/A-1b", "The square annotation's appearance dictionary has a /D state beside /N.")
def bad_appearance_keys(name):
    record = {}
    data, _ = a1(name, annots=square_with(record, more_appearances=True))
    return data, record["square"], 0, "/D ", None


@bad("appearanceMissing", "PDF/A-2b", "The square annotation has no appearance.")
def bad_appearance_missing(name):
    record = {}
    data, _ = a2(name, annots=square_with(record, appearance=False))
    return data, record["square"], 0, None, "/AP"


@bad("fieldAppearance", "PDF/A-1b", "A signature field's widget, of no size, has no appearance (guide I-26).")
def bad_field_appearance(name):
    record = {}

    def annots(doc, page):
        record["widget"] = doc.pdf.add(pb.dictionary([
            (b"/Type", b"/Annot"), (b"/Subtype", b"/Widget"), (b"/FT", b"/Sig"), (b"/T", b"(Signature1)"),
            (b"/Rect", pb.rect(0, 0, 0, 0)), (b"/F", b"132"), (b"/P", pb.ref(page))]))
        return printed_square(doc, page) + [record["widget"]]
    data, _ = a1(name, annots=annots, catalog_extra=lambda doc: [(b"/AcroForm", pb.dictionary([
        (b"/Fields", pb.array([pb.ref(record["widget"])])), (b"/SigFlags", b"1")]))])
    return data, record["widget"], 0, "/FT /Sig", None


@bad("forbiddenAction", "PDF/A-1b", "The link runs JavaScript.")
def bad_forbidden_action(name):
    record = {}

    def annots(doc, page):
        square = printed_square(doc, page)[0]
        record["link"] = doc.pdf.add(pb.dictionary([
            (b"/Type", b"/Annot"), (b"/Subtype", b"/Link"), (b"/Rect", pb.rect(48, 750, 200, 784)), (b"/F", b"4"),
            (b"/P", pb.ref(page)), (b"/Border", b"[ 0 0 0 ]"), (b"/A", b"<< /S /JavaScript /JS (app.alert\\(1\\)) >>")]))
        return [square, record["link"]]
    data, _ = a1(name, annots=annots)
    return data, record["link"], 0, "/S /JavaScript", None


@bad("additionalActions", "PDF/A-1b", "The catalog has /AA: an action when the document closes (itself an allowed one).")
def bad_additional_actions(name):
    data, doc = a1(name, catalog_extra=lambda doc: [(b"/AA", b"<< /WC << /S /Named /N /FirstPage >> >>")])
    return data, doc.root, -1, "/AA <<", None


@bad("needAppearances", "PDF/A-1b", "The interactive form says /NeedAppearances true.")
def bad_need_appearances(name):
    data, doc = a1(name, catalog_extra=lambda doc: [(b"/AcroForm", b"<< /Fields [ ] /NeedAppearances true >>")])
    return data, doc.root, -1, "/NeedAppearances true", None


def form_widget(record, pairs, appearance):
    """`printed_square`'s pair and one printed widget, `pairs` its own entries, `appearance` its normal one's content;
    the widget is the form's one field (Stage 9 guide I-02)."""
    def annots(doc, page):
        ap = doc.form((0, 0, 120, 24), appearance)
        record["widget"] = doc.pdf.add(pb.dictionary([
            (b"/Type", b"/Annot"), (b"/Subtype", b"/Widget"), (b"/Rect", pb.rect(48, 640, 168, 664)), (b"/F", b"4"),
            (b"/P", pb.ref(page))] + list(pairs) + [(b"/AP", pb.dictionary([(b"/N", pb.ref(ap))]))]))
        return printed_square(doc, page) + [record["widget"]]
    return annots, lambda doc: [(b"/AcroForm", pb.dictionary([(b"/Fields", pb.array([pb.ref(record["widget"])]))]))]


@bad("widgetAction", "PDF/A-1b", "A text field's widget opens a web address when used -- an action every part admits "
                                 "elsewhere (Stage 9 guide I-02).")
def bad_widget_action(name):
    record = {}
    annots, form = form_widget(record, [(b"/FT", b"/Tx"), (b"/T", b"(site)"), (b"/V", b"(example.org)"),
                                        (b"/A", b"<< /S /URI /URI (https://example.org/) >>")],
                               b"0.5 g 0.5 0.5 119 23 re S\n")
    data, _ = a1(name, annots=annots, catalog_extra=form)
    return data, record["widget"], 0, "/V (example.org) /A <<", None


@bad("buttonAppearance", "PDF/A-1b", "A push button's normal appearance is one stream, not a set of states "
                                     "(Stage 9 guide I-02).")
def bad_button_appearance(name):
    record = {}
    annots, form = form_widget(record, [(b"/FT", b"/Btn"), (b"/Ff", b"65536"), (b"/T", b"(go)")],
                               b"0.8 g 0 0 120 24 re f 0.3 g 1 1 118 22 re S\n")
    data, _ = a1(name, annots=annots, catalog_extra=form)
    return data, record["widget"], 0, "/Ff 65536", None


@bad("xfa", "PDF/A-2b", "The interactive form carries an XFA stream beside its fields (Stage 9 guide I-02).")
def bad_xfa(name):
    record = {}

    def form(doc):
        record["xfa"] = doc.pdf.add_stream([], b'<xdp:xdp xmlns:xdp="http://ns.adobe.com/xdp/"><template '
                                                b'xmlns="http://www.xfa.org/schema/xfa-template/3.3/"/></xdp:xdp>\n')
        return [(b"/AcroForm", pb.dictionary([(b"/Fields", b"[ ]"), (b"/XFA", pb.ref(record["xfa"]))]))]
    data, doc = a2(name, catalog_extra=form)
    return data, doc.root, -1, "/XFA ", None


@bad("metadataMissing", "PDF/A-1b", "The catalog has no /Metadata: no packet at all.")
def bad_metadata_missing(name):
    data, doc = a1(name, packet_of=lambda fields: b"")
    return data, doc.root, -1, None, "/Metadata"


@bad("identification", "PDF/A-1b", "The packet claims part 1 at conformance level Q, which does not exist.")
def bad_identification(name):
    packet = lambda fields: pdfa_packet(1)(fields).replace(b"<pdfaid:conformance>B<", b"<pdfaid:conformance>Q<")
    data, doc = a1(name, packet_of=packet)
    return data, doc.metadata, -1, "<pdfaid:conformance>Q<", None


@bad("infoMatchesXmp", "PDF/A-1b", "The document information's /Title is not the packet's dc:title.")
def bad_info_matches(name):
    data, doc = a1(name, info_override={"title": "Another Title"})
    return data, doc.info, -1, "Another Title", None


@bad("xmpSchema", "PDF/A-1b", "The packet holds zoo:Animal, a property of a schema neither predefined nor described.")
def bad_xmp_schema(name):
    packet = lambda fields: xmp(extra_ns=' xmlns:pdfaid="http://www.aiim.org/pdfa/ns/id/" xmlns:zoo="http://example.org/ns/zoo/1.0/"',
                                extra="   <pdfaid:part>1</pdfaid:part>\n   <pdfaid:conformance>B</pdfaid:conformance>\n"
                                      "   <zoo:Animal>Lynx</zoo:Animal>\n", **fields)
    data, doc = a1(name, packet_of=packet)
    return data, doc.metadata, -1, "<zoo:Animal>Lynx<", None


def x1a(name, **over):
    spot = b"[ /Separation /RawPageTeal /DeviceCMYK << /FunctionType 2 /Domain [ 0 1 ] /C0 [ 0 0 0 0 ] /C1 [ 1 0 0.2 0.1 ] /N 1 >> ]"
    args = dict(page_extra=trimmed(), fill=b"0 0 0 1 k",
                ops_extra=[b"0.8 0.3 0 0 k 48 520 120 80 re f", b"/Cs0 cs 0.7 scn 200 520 120 80 re f"],
                resources=[(b"/ColorSpace", b"<< /Cs0 " + spot + b" >>")],
                info_extra=[(b"/GTS_PDFXVersion", b"(PDF/X-1a:2003)"), (b"/Trapped", b"/False")])
    args.update(over)
    return conforming(name, "1.4", "PRINT ONE", ["PDF/X-1A, CMYK AND A SPOT INK", words_of(name)], lambda fields: b"", None,
                      [(b"/S", b"/GTS_PDFX"), (b"/OutputConditionIdentifier", b"(CGATS TR 001)"),
                       (b"/RegistryName", b"(http://www.color.org)"), (b"/Info", b"(SWOP, a registered printing condition)")],
                      **args)


def x4_packet(document_id=True):
    def packet(fields):
        return xmp(extra_ns=' xmlns:pdfxid="http://www.npes.org/pdfx/ns/id/" xmlns:xmpMM="http://ns.adobe.com/xap/1.0/mm/"',
                   extra="   <pdfxid:GTS_PDFXVersion>PDF/X-4</pdfxid:GTS_PDFXVersion>\n   <pdf:Trapped>False</pdf:Trapped>\n"
                         + ("   <xmpMM:DocumentID>uuid:8a5e6c1e-0831-4f1a-9c1b-000000000004</xmpMM:DocumentID>\n" if document_id else "")
                         + "   <xmpMM:RenditionClass>default</xmpMM:RenditionClass>\n   <xmpMM:VersionID>1</xmpMM:VersionID>\n",
                   **fields)
    return packet


def x4(name, page_extra=None, packet_of=None):
    return conforming(name, "1.6", "PRINT FOUR", ["PDF/X-4, GREY", words_of(name)], packet_of or x4_packet(),
                      (1, iccenc.grey()), [(b"/S", b"/GTS_PDFX"), (b"/OutputConditionIdentifier", b"(RawPage grey)"),
                                           (b"/Info", b"(A grey printing condition written by the corpus)")],
                      page_extra=page_extra if page_extra is not None else trimmed() + [(b"/Group", b"<< /S /Transparency /CS /DeviceGray >>")],
                      fill=b"0 g", ops_extra=[b"0.6 g 48 480 160 100 re f", b"q /Gx gs 0.3 g 120 440 160 100 re f Q"],
                      resources=[(b"/ExtGState", b"<< /Gx << /Type /ExtGState /ca 0.5 >> >>")], info_extra=[(b"/Trapped", b"/False")])


@bad("colourNotCmyk", "PDF/X-1a", "A rectangle is filled in DeviceRGB.")
def bad_colour_not_cmyk(name):
    data, doc = x1a(name, ops_extra=[b"0.8 0.3 0 0 k 48 520 120 80 re f", b"/Cs0 cs 0.7 scn 200 520 120 80 re f",
                                     b"0.2 0.4 0.6 rg 360 520 60 60 re f"])
    return data, doc.pages[0], 0, "0.2 0.4 0.6 rg", None


@bad("outputIntentX", "PDF/X-1a", "There is no output intent: no printing condition is named.")
def bad_output_intent_x(name):
    data, doc = x1a(name, no_intent=True)
    return data, doc.root, -1, None, "/S /GTS_PDFX"


@bad("trimBox", "PDF/X-4", "The page has a bleed box and neither a trim box nor an art box.")
def bad_trim_box(name):
    data, doc = x4(name, page_extra=[(b"/BleedBox", pb.rect(10, 10, A4[0] - 10, A4[1] - 10)),
                                     (b"/Group", b"<< /S /Transparency /CS /DeviceGray >>")])
    return data, doc.pages[0], 0, None, "/TrimBox"


@bad("trapped", "PDF/X-1a", "The document information has no /Trapped.")
def bad_trapped(name):
    data, doc = x1a(name, info_extra=[(b"/GTS_PDFXVersion", b"(PDF/X-1a:2003)")])
    return data, doc.info, -1, None, "/Trapped"


@bad("xmpIdentifiers", "PDF/X-4", "The packet has no xmpMM:DocumentID.")
def bad_xmp_identifiers(name):
    data, doc = x4(name, packet_of=x4_packet(document_id=False))
    return data, doc.metadata, -1, None, "xmpMM:DocumentID"


# ---------------------------------------------------------------------------------------------
# What Office export is scored on (D8-26, D8-27)
# ---------------------------------------------------------------------------------------------

class Flow:
    """A document as a person reads it -- headings, paragraphs with runs, lists, tables, pictures, links --
    laid out on pages by this code, and the label that list. Faces are Helvetica's four, whose advances
    are `make-text.py`'s tables (an oblique has its upright's)."""

    FONTS = {(False, False): b"/F1", (True, False): b"/F2", (False, True): b"/F3", (True, True): b"/F4"}

    def __init__(self, media=A4):
        self.doc = Doc()
        pdf = self.doc.pdf
        self.doc.faces += [(b"/F3", pb.ref(pb.base14(pdf, "Helvetica-Oblique"))),
                           (b"/F4", pb.ref(pb.base14(pdf, "Helvetica-BoldOblique")))]
        self.media = media
        self.images = Images(self.doc)
        self.items = []
        self.pages = []

    def page(self, background=None):
        self.ops = [background] if background else []
        self.lines = []
        self.used = []
        self.links = []
        self.pages.append((self.ops, self.lines, self.used, self.links))
        return len(self.pages) - 1

    def line(self, x, y, size, runs, item=None):
        """`runs` is [(text, bold, italic)]. Returns the x it ends at."""
        start = x
        for text, bold, italic in runs:
            self.ops.append(text_op(x, y, size, text, self.FONTS[(bold, italic)]))
            x += width(text, size, bold)
        self.lines.append({"text": "".join(t for t, _, _ in runs), "x0": r3(start), "x1": r3(x), "baseline": r3(y),
                           "size": size, "item": item})
        return x

    def item(self, kind, **fields):
        self.items.append(dict({"id": len(self.items), "kind": kind, "page": len(self.pages) - 1}, **fields))
        return self.items[-1]

    def flowed(self, kind, x, y, limit, size, runs, leading, **fields):
        """Runs wrapped by measured width. Returns the next baseline."""
        entry = self.item(kind, text="".join(t for t, _, _ in runs), size=size,
                          runs=[{"text": t, "bold": b, "italic": i, "size": size} for t, b, i in runs], **fields)
        words = []                                        # (text, bold, italic), a word or the space before one
        for text, bold, italic in runs:
            for piece in re.findall(r" +|[^ ]+", text):
                words.append((piece, bold, italic))
        current, used = [], 0.0
        for piece, bold, italic in words:
            w = width(piece, size, bold)
            if current and piece.strip() and used + w > limit:
                while current and not current[-1][0].strip():
                    current.pop()
                self.line(x, y, size, current, entry["id"])
                y -= leading
                current, used = [], 0.0
            if not current and not piece.strip():
                continue
            current.append((piece, bold, italic))
            used += w
        if current:
            self.line(x, y, size, current, entry["id"])
            y -= leading
        return y

    def heading(self, level, x, y, text):
        size = {1: 20, 2: 15, 3: 12}[level]
        self.line(x, y, size, [(text, True, False)], len(self.items))
        self.item("heading", level=level, text=text, size=size, runs=[{"text": text, "bold": True, "italic": False, "size": size}])
        return y - size - 8

    def paragraph(self, x, y, limit, runs, size=10.5):
        if isinstance(runs, str):
            runs = [(runs, False, False)]
        return self.flowed("paragraph", x, y, limit, size, runs, size + 3.5) - 6

    def bullets(self, x, y, limit, texts, ordered=False, size=10.5):
        for at, text in enumerate(texts):
            marker = "%d." % (at + 1) if ordered else "-"
            self.line(x, y, size, [(marker, False, False)], len(self.items))
            y = self.flowed("listItem", x + 18, y, limit - 18, size, [(text, False, False)], size + 3.5, ordered=ordered,
                            marker=marker, position=at)
        return y - 6

    def table(self, x, top, columns, rows, ruled=True, row_height=18.0, size=9.5, header=True):
        """`rows` is rows of cells, a cell a string or (string, columns spanned, rows spanned); a place a span
        covers is None. Returns the bottom."""
        xs = [x]
        for w in columns:
            xs.append(xs[-1] + w)
        entry = self.item("table", ruled=ruled, rows=len(rows), columns=len(columns),
                          box=[r3(x), r3(top - row_height * len(rows)), r3(xs[-1]), r3(top)], cells=[])
        rules = []

        def is_number(cell):
            return isinstance(cell, str) and bool(re.fullmatch(r"-?[0-9][0-9,]*(\.[0-9]+)?", cell))
        for at, row in enumerate(rows):
            for column, cell in enumerate(row):
                if cell is None:
                    continue
                text, across, down = cell if isinstance(cell, tuple) else (cell, 1, 1)
                bold = header and at == 0
                numeric = is_number(cell)
                # A heading over a column of numbers is set over them, at the right.
                to_the_right = numeric or (bold and across == 1 and is_number(rows[-1][column]))
                baseline = top - row_height * at - row_height * down / 2 - size * 0.35
                right = xs[column + across] - 5
                at_x = right - width(text, size, bold) if to_the_right else xs[column] + 5
                if text:
                    self.line(at_x, baseline, size, [(text, bold, False)], entry["id"])
                entry["cells"].append({"row": at, "column": column, "rowSpan": down, "columnSpan": across, "text": text,
                                       "bold": bold, "number": float(text.replace(",", "")) if numeric else None})
                if ruled:
                    rules.append(b"%s %s %s %s re" % (pb.num(r3(xs[column])), pb.num(r3(top - row_height * (at + down))),
                                                      pb.num(r3(xs[column + across] - xs[column])), pb.num(r3(row_height * down))))
        if ruled:
            self.ops.append(b"q 0.5 w 0.3 G " + b" ".join(rules) + b" S Q")
        return top - row_height * len(rows)

    def picture(self, name, w, h, data, pairs, x, y, draw_w, alt):
        self.images.add(name, w, h, data, pairs, "colour", "DeviceRGB", 8, ["DCTDecode"], None, "recompress", alt)
        draw_h = draw_w * h / w
        self.ops.append(self.images.draw(name, len(self.pages) - 1, x, y - draw_h, draw_w, draw_h))
        self.used.append(name)
        self.item("picture", name=name, object=self.images.by_name[name]["object"], width=w, height=h,
                  encodedSha256=sha(data), box=[r3(x), r3(y - draw_h), r3(x + draw_w), r3(y)])
        return y - draw_h - 12

    def link(self, x, y, size, text, uri):
        """A run in blue with a URI link over it; the x it ends at."""
        self.ops.append(b"0.1 0.3 0.8 rg")
        end = self.line(x, y, size, [(text, False, False)], len(self.items))
        self.ops.append(b"0 g")
        self.item("paragraph", text=text, size=size, runs=[{"text": text, "bold": False, "italic": False, "size": size}],
                  link=uri)
        self.links.append(((x, y - 3, end, y + size), uri))
        return end

    def furniture(self, kind, x, y, text):
        """A header or footer: on the page, in no reading order."""
        self.line(x, y, 8, [(text, False, False)], len(self.items))
        self.item(kind, text=text, size=8)

    def goto(self, rect, page, left, top):
        """A jump to a place in this document (Stage 8 guide I-58): `page` 0-based, `left` and `top` its /XYZ."""
        self.links.append((rect, ("goto", page, left, top)))

    def finish(self, name, title, **label):
        # A document with a jump in it names pages not yet written, so ITS page objects are reserved first; one without
        # keeps the order every earlier fixture was generated in, byte for byte.
        jumps = any(isinstance(uri, tuple) for _, _, _, links in self.pages for _, uri in links)
        numbers = [self.doc.pdf.reserve() for _ in self.pages] if jumps else None

        def action(uri):
            if isinstance(uri, tuple):
                _, target, left, top = uri
                return pb.dictionary([(b"/S", b"/GoTo"), (b"/D", b"[%s /XYZ %s %s null]" % (pb.ref(numbers[target]), pb.num(left), pb.num(top)))])
            return pb.dictionary([(b"/S", b"/URI"), (b"/URI", pb.literal(uri))])
        for at, (ops, _, used, links) in enumerate(self.pages):
            page = numbers[at] if numbers else self.doc.pdf.reserve()
            annots = [self.doc.pdf.add(pb.dictionary([
                (b"/Type", b"/Annot"), (b"/Subtype", b"/Link"), (b"/Rect", pb.rect(*[r3(v) for v in rect])), (b"/F", b"4"),
                (b"/P", pb.ref(page)), (b"/Border", b"[ 0 0 0 ]"),
                (b"/A", action(uri))])) for rect, uri in links]
            self.doc.page(ops, [self.images.resources(used)] if used else [], media=self.media, number=page,
                          extra=[(b"/Annots", pb.array([pb.ref(a) for a in annots]))] if annots else [])
        body = {"units": "PDF points, page space", "media": [r3(v) for v in self.media],
                "pages": [{"index": at, "lines": lines} for at, (_, lines, _, _) in enumerate(self.pages)],
                "flow": self.items, "readingOrder": [i["id"] for i in self.items if i["kind"] not in ("header", "footer")]}
        body.update(label)
        return self.doc.finish(name, title, label=body)


def prose(seed, count):
    words = pb.words_for(seed, count)
    return " ".join(words).capitalize() + "."


def jpeg(w, h):
    samples = list(photo(w, h))
    return jpegenc.encode(w, h, samples, 3)


JPEG_PAIRS = [(b"/ColorSpace", b"/DeviceRGB"), (b"/BitsPerComponent", b"8"), (b"/Filter", b"/DCTDecode")]


@generator("report.pdf")
def report():
    f = Flow()
    left, full = 56, 480
    f.page()
    f.furniture("header", left, 812, "Quarterly report - internal")
    y = f.heading(1, left, 770, "A report of ordinary shape")
    y = f.paragraph(left, y, full, [("This paragraph mixes ", False, False), ("bold words", True, False), (", ", False, False),
                                    ("words in italics", False, True), (" and ", False, False), ("both at once", True, True),
                                    (" inside one sentence that is long enough to wrap onto a second line of the page.", False, False)])
    y = f.heading(2, left, y - 4, "Findings")
    y = f.paragraph(left, y, full, prose(8301, 55))
    y = f.bullets(left, y, full, ["The first finding is short.", prose(8302, 24), "The third closes the list."])
    y = f.heading(3, left, y - 4, "What to do next")
    y = f.bullets(left, y, full, ["Read the second page.", "Compare its two columns.", prose(8303, 20)], ordered=True)
    y = f.picture("Chart", 160, 120, jpeg(160, 120), JPEG_PAIRS, left, y, 200, "a generated picture")
    f.link(left, y - 4, 10.5, "The source of these figures", "https://example.org/figures")
    f.furniture("footer", left, 30, "Page 1 of 2")

    f.page()
    f.furniture("header", left, 812, "Quarterly report - internal")
    f.heading(2, left, 770, "Two columns")
    column = 228
    y = 744
    for seed in (8311, 8312, 8313):
        y = f.paragraph(left, y, column, prose(seed, 34))
    y = 744
    for seed in (8314, 8315):
        y = f.paragraph(left + column + 24, y, column, prose(seed, 40))
    f.heading(2, left, 400, "A small table")
    f.table(left, 382, [150, 90, 90], [["Quarter", "Planned", "Actual"], ["First", "1,200", "1,180"], ["Second", "1,350", "1,402.5"],
                                       ["Third", "1,500", "-12"]])
    f.furniture("footer", left, 30, "Page 2 of 2")
    return f.finish("report.pdf", "Stage 8 corpus: a report")


@generator("invoice.pdf")
def invoice():
    """Tables with spans, numbers, an unruled table, and a cell that would be a formula if typed into a
    spreadsheet (guide A-92)."""
    f = Flow()
    left = 56
    f.page()
    y = f.heading(1, left, 770, "Invoice 2026-0831")
    f.table(left, y, [90, 180], [["Issued", "31 August 2026"], ["Due", "30 September 2026"], ["Customer", "Example and Sons"]],
            ruled=False, row_height=15, header=False)
    y = f.heading(2, left, 660, "Items")
    bottom = f.table(left, y, [60, 190, 70, 80, 90], [
        ["Code", "Description", "Quantity", ("Price", 2, 1), None],
        ["", "", "", "each", "total"],
        ["P-100", "Paper, white, A4", "500", "0.02", "10.00"],
        ["T-200", "Toner, black", "2", "64.50", "129.00"],
        [("Services", 1, 2), "Installation", "1", "80.00", "80.00"],
        [None, "Training, =1+1 days", "2", "120.00", "240.00"],
        ["F-1", "=1+1", "1", "0.00", "0.00"],
        [("Total", 4, 1), None, None, None, "459.00"]])
    f.paragraph(left, bottom - 24, 480, "Payment by transfer. A cell above reads like a formula and is a product name.")
    y = f.heading(2, left, bottom - 70, "Hours by month, set without rules")
    f.table(left, y, [110, 80, 80, 80], [["Month", "Design", "Build", "Review"], ["June", "12", "40", "8"], ["July", "6", "55.5", "10"],
                                        ["August", "2", "61", "14"]], ruled=False, row_height=16)
    return f.finish("invoice.pdf", "Stage 8 corpus: an invoice")


@generator("slides.pdf")
def slides():
    media = (720, 405)                                    # 10 x 5.625 inches, a 16:9 slide
    f = Flow(media)
    titles = ["Getting documents out", "Why files grow", "What an archive wants", "Printing is arithmetic", "A picture slide",
              "Numbers", "Two columns", "Questions"]
    for at, title in enumerate(titles):
        f.page(b"q 0.12 0.2 0.38 rg 0 345 720 60 re f Q")
        f.ops.append(b"1 g")
        f.line(40, 366, 26, [(title, True, False)], len(f.items))
        f.item("heading", level=1, text=title, size=26, runs=[{"text": title, "bold": True, "italic": False, "size": 26}])
        f.ops.append(b"0 g")
        if title == "A picture slide":
            f.picture("Slide", 200, 150, jpeg(200, 150), JPEG_PAIRS, 220, 320, 280, "a generated picture")
        elif title == "Numbers":
            f.table(60, 310, [200, 130, 130], [["Output", "Before", "After"], ["Scan", "200", "41"], ["Report", "3.4", "1.1"]],
                    row_height=34, size=18)
        elif title == "Two columns":
            f.bullets(40, 310, 300, ["Left one", "Left two", "Left three"], size=18)
            f.bullets(380, 310, 300, ["Right one", "Right two"], size=18)
        else:
            f.bullets(40, 310, 620, [prose(8400 + at * 10 + n, 7) for n in range(4)], size=18)
        f.furniture("footer", 40, 18, "Slide %d of 8" % (at + 1))
    return f.finish("slides.pdf", "Stage 8 corpus: eight slides", slideSize=list(media))


@generator("paper.pdf")
def paper():
    """Stage 8 guide I-57, I-58, I-62 and I-63 (M-06, 2026-12-24): what a typeset paper did to the exports, each in
    the smallest form that does it. Lines ten points on twelve with one glyph from a face declaring a descent of -960
    (a math face's, CMSY10's), whose loose box reaches into the line beneath; a jump to a heading two pages on; a web
    address broken over two lines, a link over each half; a figure drawn as a form of paths with its own words in it;
    and a scanned picture with the words read from it set invisibly (`3 Tr`) over it."""
    f = Flow()
    pdf = f.doc.pdf
    left = 56
    # The tall-descent face: Helvetica's glyphs, a descriptor declaring CMSY10's descent. One glyph, the multiplication
    # sign, at WinAnsi 0xD7.
    deep = pdf.add(pb.dictionary([(b"/Type", b"/FontDescriptor"), (b"/FontName", b"/Helvetica"), (b"/Flags", b"32"),
                                  (b"/FontBBox", b"[ -30 -960 1100 750 ]"), (b"/ItalicAngle", b"0"), (b"/Ascent", b"750"),
                                  (b"/Descent", b"-960"), (b"/CapHeight", b"683"), (b"/StemV", b"40")]))
    f.doc.faces.append((b"/F9", pb.ref(pdf.add(pb.dictionary([
        (b"/Type", b"/Font"), (b"/Subtype", b"/Type1"), (b"/BaseFont", b"/Helvetica"), (b"/Encoding", b"/WinAnsiEncoding"),
        (b"/FirstChar", b"215"), (b"/LastChar", b"215"), (b"/Widths", b"[ 584 ]"), (b"/FontDescriptor", pb.ref(deep))])))))

    # PAGE 0: the abstract, set tight; a jump; an address over two lines.
    f.page()
    y = f.heading(1, left, 770, "A paper of awkward shape")
    y = f.heading(3, left, y, "Abstract")
    tight = ["We measure how a reader sees lines set close together, as a paper sets its",
             ("abstract: ten points on twelve, with a symbol such as ", "\u00d7", " from a face whose"),
             "declared descent reaches almost a whole size below the line it sits on, so a",
             "box drawn from it overlaps the line beneath and the two lines can be mixed."]
    entry = f.item("paragraph", text=" ".join(t if isinstance(t, str) else "".join(t) for t in tight), size=10,
                   runs=[{"text": " ".join(t if isinstance(t, str) else "".join(t) for t in tight), "bold": False, "italic": False,
                          "size": 10}])
    texts = []
    for line in tight:
        if isinstance(line, str):
            f.line(left, y, 10, [(line, False, False)], entry["id"])
            texts.append(line)
        else:
            before, symbol, after = line
            x = f.line(left, y, 10, [(before, False, False)], entry["id"])
            f.ops.append(pb.show_text(x, y, 10, b"\xd7", b"/F9"))
            f.lines.append({"text": symbol, "x0": r3(x), "x1": r3(x + 5.84), "baseline": r3(y), "size": 10, "item": entry["id"],
                            "face": "F9"})
            f.line(x + 5.84, y, 10, [(after, False, False)], entry["id"])
            texts.append(before + symbol + after)
        y -= 12
    y -= 14
    before = "The results are in "
    x = f.line(left, y, 10.5, [(before, False, False)], len(f.items))
    f.ops.append(b"0.1 0.3 0.8 rg")
    end = f.line(x, y, 10.5, [("Section 3", False, False)], len(f.items))
    f.ops.append(b"0 g")
    after = " on the third page."
    f.line(end, y, 10.5, [(after, False, False)], len(f.items))
    jump = {"page": 0, "rect": [r3(x), r3(y - 3), r3(end), r3(y + 10.5)], "text": "Section 3", "target": {"page": 2, "left": left, "top": 792}}
    f.item("paragraph", text=before + "Section 3" + after, size=10.5,
           runs=[{"text": before + "Section 3" + after, "bold": False, "italic": False, "size": 10.5}], jump=jump)
    f.goto((x, y - 3, end, y + 10.5), 2, left, 792)
    y -= 24
    address = "https://github.com/example/paper-tools"
    first, second = ("The tools are published at ", "https://github."), ("com/example/paper-tools", " for anyone to read.")
    item = len(f.items)
    x = f.line(left, y, 10.5, [(first[0], False, False)], item)
    f.ops.append(b"0.1 0.3 0.8 rg")
    end = f.line(x, y, 10.5, [(first[1], False, False)], item)
    f.links.append(((x, y - 3, end, y + 10.5), address))
    halves = [[r3(x), r3(y - 3), r3(end), r3(y + 10.5)]]
    y -= 14
    end = f.line(left, y, 10.5, [(second[0], False, False)], item)
    f.ops.append(b"0 g")
    f.links.append(((left, y - 3, end, y + 10.5), address))
    halves.append([r3(left), r3(y - 3), r3(end), r3(y + 10.5)])
    f.line(end, y, 10.5, [(second[1], False, False)], item)
    f.item("paragraph", text="".join(first) + "".join(second), size=10.5,
           runs=[{"text": "".join(first) + "".join(second), "bold": False, "italic": False, "size": 10.5}],
           address={"uri": address, "halves": halves})

    # PAGE 1: a figure of paths, its own words inside it.
    f.page()
    y = f.heading(2, left, 770, "2 Method")
    y = f.paragraph(left, y, 480, prose(8501, 40))
    box = (96, 330, 496, 590)                             # 400 by 260, in page space
    w, h = box[2] - box[0], box[3] - box[1]
    bars = [(40 + 60 * n, 20, 30, 40 + 35 * n) for n in range(5)]
    figure_ops = [b"0.2 G 1 w 30 20 m 30 250 l S", b"30 20 m 390 20 l S"] + \
                 [b"0.3 0.5 0.8 rg %s %s %s %s re f" % tuple(pb.num(v) for v in bar) for bar in bars] + \
                 [b"0.8 0.2 0.2 RG 2 w 30 30 m 120 200 200 120 380 230 c S"]
    words = ["Accuracy", "Epoch", "0", "50", "100"]
    figure_ops += [b"0 g", pb.show_text(4, 130, 9, "Accuracy"), pb.show_text(190, 6, 9, "Epoch"), pb.show_text(20, 8, 7, "0"),
                   pb.show_text(14, 130, 7, "50"), pb.show_text(10, 245, 7, "100")]
    form = f.doc.form((0, 0, w, h), figure_ops, resources=[f.doc.fonts()])
    f.images.by_name["Figure"] = {"object": form}
    f.used.append("Figure")
    f.ops.append(b"q 1 0 0 1 %s %s cm /Figure Do Q" % (pb.num(box[0]), pb.num(box[1])))
    figure = {"page": 1, "box": [r3(v) for v in box], "paths": 2 + len(bars) + 1, "words": words}
    y = f.paragraph(left, box[1] - 20, 480, "Figure 1: accuracy by epoch, drawn as lines and bars rather than a picture.")

    # PAGE 2: the jump's heading, and a scan with its words set invisibly over it.
    f.page()
    y = f.heading(2, left, 770, "3 Results")
    y = f.paragraph(left, y, 480, prose(8502, 50))
    f.picture("Scan", 300, 120, jpeg(300, 120), JPEG_PAIRS, left, y, 300, "a generated scan")
    read = "Words a scanner read from the picture"
    f.ops += [b"3 Tr", pb.show_text(left + 10, y - 60, 12, read), b"0 Tr"]
    invisible = {"page": 2, "text": read, "baseline": r3(y - 60), "size": 12}
    return f.finish("paper.pdf", "Stage 8 corpus: a paper", tight={"page": 0, "lines": texts, "leading": 12, "size": 10,
                                                                    "descent": -960},
                    figure=figure, invisible=invisible)


# ---------------------------------------------------------------------------------------------
# The comments summary (D8-29)
# ---------------------------------------------------------------------------------------------

REVIEWERS = ["Ana Lima", "Ben Okafor", "Zoë Müller", "Tomas Varga"]
CYRILLIC = "Проверено: см. раздел 4"


@generator("comments-many.pdf")
def comments_many():
    """Fifteen pages and 120 comments by four people: four threads of one reply a page, but for the eighth
    page, which has eight comments of its own and no replies. One comment is in Cyrillic, which D6-7's fonts
    cannot draw; one page has a comment at each corner."""
    f = _ANNOTS.Fixture("comments-many.pdf", "Stage 8 corpus: many comments", "Ana Lima", "A document under review",
                        b"D:20260930180000Z")
    f.claims = ["120 comments, state replies not counted: 64 of their own and 56 replies"]
    Date = _ANNOTS.Date
    count = 0
    tops = []
    for index in range(15):
        page = f.page()
        _ANNOTS.heading(page, "comments-many.pdf - page %d of 15" % (index + 1))
        baselines = []
        for line_at, line in enumerate(wrap(pb.words_for(8500 + index, 150), 11, 440)):
            y = 740 - 22 * line_at
            page.text(48, y, 11, line)
            baselines.append((y, line))
        crowded = index == 7
        for at in range(8 if crowded else 4):
            author = REVIEWERS[(index + at) % 4]
            y, line = baselines[min(at * (1 if crowded else 2), len(baselines) - 1)]
            stamp = Date(1 + index, 8 + at, at * 5, (1, 0))
            words = "Comment %d on page %d: %s" % (at + 1, index + 1, " ".join(pb.words_for(8600 + index * 10 + at, 9)))
            if index == 3 and at == 2:
                words = CYRILLIC
            kind = ("Highlight", "Text", "Square", "Text")[at % 4]
            common = dict(author=author, contents=words, created=stamp, modified=stamp)
            if kind == "Highlight":
                word = line.split()[1]
                start = 48 + width(line.split()[0] + " ", 11)
                box = (start, y - 3, start + width(word, 11), y + 9)
                spec = f.annot(page, kind, box, quads=_ANNOTS.quad(*box), color=_ANNOTS.YELLOW, subject="Highlight", **common)
            elif kind == "Square":
                spec = f.annot(page, kind, (44, y - 5, 200, y + 12), color=_ANNOTS.RED, border=1, subject="Rectangle", **common)
            else:
                spec = f.annot(page, kind, (510, y - 6, 530, y + 14), icon="Comment", color=_ANNOTS.NOTE_YELLOW,
                               subject="Sticky Note", **common)
            count += 1
            tops.append(spec)
            if not crowded:
                replier = REVIEWERS[(index + at + 1) % 4]
                when = Date(2 + index, 8 + at, at * 5, (1, 0))
                x0, y0 = (510, y - 6)
                f.annot(page, "Text", (x0, y0, x0 + 20, y0 + 20), icon="Comment", color=_ANNOTS.NOTE_YELLOW, author=replier,
                        contents="Reply %d on page %d: agreed." % (at + 1, index + 1), created=when, modified=when, irt=spec,
                        rt="R", subject="Sticky Note")
                count += 1
        if index % 5 == 0:
            when = Date(20, 9, index, (1, 0))
            f.annot(page, "Text", (510, 600, 530, 620), icon="Comment", author=REVIEWERS[0], contents="Accepted set by Ana Lima",
                    created=when, modified=when, irt=tops[-1], state_model="Review", state="Accepted",
                    flags=_ANNOTS.HIDDEN_STATE, subject="Sticky Note", ap=False)
    assert count == 120 and len(tops) == 64
    data = f.build()
    label = json.loads(f.label().decode("utf-8"))
    label["file"] = "export/comments-many.pdf"
    label["generator"] = GENERATOR
    label["comments"] = {"total": count, "topLevel": len(tops), "replies": count - len(tops), "authors": sorted(REVIEWERS),
                         "byAuthor": {a: sum(1 for s in f.specs if s.get("author") == a and "state_model" not in s)
                                      for a in sorted(REVIEWERS)},
                         "crowdedPage": 7, "undrawable": {"text": CYRILLIC, "page": 3}}
    return data, (json.dumps(label, ensure_ascii=False, indent=1) + "\n").encode("utf-8")


def generate():
    out = {}
    for name, builder in FILES.items():
        data, label = builder()
        out["export/" + name] = data
        out[label_name(name)] = label
    return out


if __name__ == "__main__":
    for relative, content in generate().items():
        target = ROOT / relative
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_bytes(content)
        print("wrote %-44s %9d bytes" % (relative, len(content)))
