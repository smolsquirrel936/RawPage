#!/usr/bin/env python3
"""Writes a scanned document of any size, ON DEMAND and never into the corpus. Stage 8 T1
(`Stage8-SaveExport-Plan.md` section 5.2), for manual case M-03 and the guide's section 3.8.

    python corpus/make-scan.py --megabytes 200 tests/manual/M-03/scan-200.pdf

NOT A CORPUS FILE, and `make-corpus.py` does not call it: 200 MB cannot be committed, and what is here need
not regenerate byte-identically on another machine -- it uses `zlib` or Pillow, whichever is there. It is
repeatable on one machine, which is what a timing needs.

WHAT IT DRAWS. A4 pages at 300 dots an inch, each ONE IMAGE and nothing else, as a scanner writes them: block
capitals in lines of words, on paper whose every sample carries noise -- noise being what makes a scan large
and what an optimizer gains most by smoothing. Every fourth page is in colour with a stamp on it, the others
grey. JPEG at quality 92 when Pillow is importable, the form scanners use; otherwise Flate, and it says which.
NOT a real scan: no skew, no shadow at the spine, no show-through. The plan's P-7 is yours for that.

The noise is SHAKE-256's output through a 256-entry table, because a byte at a time in Python would take an
hour; the letters are copied in row by row over it.
"""

import argparse
import hashlib
import pathlib
import sys
import zlib

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))

import fontenc                                                        # noqa: E402
import pdfbuild as pb                                                 # noqa: E402

DPI = 300
WIDTH, HEIGHT = 2480, 3508                                # A4 at 300 dpi
CELL = 6                                                  # a letter's grid cell in samples: letters 42 high, 10 pt
PAPER = bytes(228 + value % 24 for value in range(256))
INK = bytes(24 + value % 40 for value in range(256))


def noise(seed, length):
    return hashlib.shake_256(seed.encode("ascii")).digest(length)


def letter_rows(character):
    return [row for row in fontenc._BLOCK_5X7[character].split()]      # noqa: SLF001 -- same corpus


def page_samples(index, colour):
    """The page's samples, grey or RGB."""
    channels = 3 if colour else 1
    stride = WIDTH * channels
    texture = noise("page %d" % index, stride * HEIGHT)
    page = bytearray(texture.translate(PAPER))
    ink = texture.translate(INK)
    words = pb.words_for(index + 1, 420)
    x, y = 300, 320
    for word in words:
        if x + len(word) * 6 * CELL > WIDTH - 300:
            x, y = 300, y + 84
            if y > HEIGHT - 400:
                break
        for character in word.upper():
            for row, bits in enumerate(letter_rows(character)):
                for column, bit in enumerate(bits):
                    if bit == "1":
                        start = (x + column * CELL) * channels
                        for line in range(y + row * CELL, y + (row + 1) * CELL):
                            at = line * stride + start
                            page[at:at + CELL * channels] = ink[at:at + CELL * channels]
            x += 6 * CELL
        x += 4 * CELL
    if colour:
        # A round red stamp: green and blue pulled down where it lies.
        dark = bytes(value * 5 // 16 for value in range(256))
        cx, cy, radius = WIDTH - 620, HEIGHT - 700, 260
        for line in range(cy - radius, cy + radius):
            half = int(max(0, radius * radius - (line - cy) ** 2) ** 0.5)
            start = line * stride + (cx - half) * 3
            for channel in (1, 2):
                at = slice(start + channel, start + half * 6, 3)
                page[at] = bytes(page[at]).translate(dark)
    return bytes(page)


def encoded(samples, colour, use_jpeg):
    if not use_jpeg:
        return zlib.compress(samples, 1), b"/FlateDecode"
    import io

    from PIL import Image
    out = io.BytesIO()
    Image.frombytes("RGB" if colour else "L", (WIDTH, HEIGHT), samples).save(out, "JPEG", quality=92, dpi=(DPI, DPI))
    return out.getvalue(), b"/DCTDecode"


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--megabytes", type=int, default=200, help="stop at the page that reaches this size")
    parser.add_argument("--flate", action="store_true", help="Flate even where Pillow could write JPEG")
    parser.add_argument("output", type=pathlib.Path)
    arguments = parser.parse_args()
    if pathlib.Path(__file__).resolve().parent in arguments.output.resolve().parents:
        parser.error("not into corpus/: this file is never committed")
    try:
        import PIL.Image                                  # noqa: F401
        use_jpeg = not arguments.flate
    except ImportError:
        use_jpeg = False
    print("pages as %s" % ("JPEG, quality 92" if use_jpeg else "Flate (%s)" % (
        "asked for" if arguments.flate else "Pillow is not importable")))

    arguments.output.parent.mkdir(parents=True, exist_ok=True)
    wanted = arguments.megabytes * 1000 * 1000
    offsets = {}
    with arguments.output.open("wb") as out:
        out.write(b"%PDF-1.7\n%\xe2\xe3\xcf\xd3\n")

        def put(number, body):
            offsets[number] = out.tell()
            out.write(b"%d 0 obj\n" % number + body + b"\nendobj\n")

        pages = 0
        while out.tell() < wanted:
            colour = pages % 4 == 3
            data, name = encoded(page_samples(pages, colour), colour, use_jpeg)
            image, contents, page = 3 + pages * 3, 4 + pages * 3, 5 + pages * 3
            put(image, pb.dictionary([
                (b"/Type", b"/XObject"), (b"/Subtype", b"/Image"), (b"/Width", pb.num(WIDTH)), (b"/Height", pb.num(HEIGHT)),
                (b"/ColorSpace", b"/DeviceRGB" if colour else b"/DeviceGray"), (b"/BitsPerComponent", b"8"),
                (b"/Filter", name), (b"/Length", pb.num(len(data)))]) + b"\nstream\n" + data + b"\nendstream")
            draw = b"q %s 0 0 %s 0 0 cm /Im0 Do Q\n" % (pb.num(pb.A4[0]), pb.num(pb.A4[1]))
            put(contents, b"<< /Length %d >>\nstream\n" % len(draw) + draw + b"\nendstream")
            put(page, pb.dictionary([
                (b"/Type", b"/Page"), (b"/Parent", b"2 0 R"), (b"/MediaBox", pb.rect(0, 0, *pb.A4)),
                (b"/Resources", pb.dictionary([(b"/XObject", pb.dictionary([(b"/Im0", pb.ref(image))]))])),
                (b"/Contents", pb.ref(contents))]))
            pages += 1
        put(1, b"<< /Type /Catalog /Pages 2 0 R >>")
        put(2, pb.dictionary([(b"/Type", b"/Pages"), (b"/Count", pb.num(pages)),
                              (b"/Kids", pb.array([pb.ref(5 + at * 3) for at in range(pages)]))]))
        start = out.tell()
        size = 3 + pages * 3
        out.write(b"xref\n0 %d\n0000000000 65535 f \n" % size
                  + b"".join(b"%010d 00000 n \n" % offsets[n] for n in range(1, size)))
        identity = pb.hexstring(hashlib.sha256(b"scan %d %d" % (pages, start)).digest()[:16])
        out.write(b"trailer\n" + pb.dictionary([(b"/Size", pb.num(size)), (b"/Root", b"1 0 R"),
                                                (b"/ID", pb.array([identity, identity]))])
                  + b"\nstartxref\n%d\n%%%%EOF\n" % start)
        total = out.tell()
    print("wrote %s: %d pages, %.1f MB" % (arguments.output, pages, total / 1e6))
    return 0


if __name__ == "__main__":
    sys.exit(main())
