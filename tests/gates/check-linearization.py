#!/usr/bin/env python3
"""Judges linearized files with `qpdf --check-linearization`. Stage 8 T1, decision D8-5, guide cases A-16 and A-27.

    check-linearization.py --qpdf <exe> --control SOURCE [FILE...]

WHY A SCRIPT OF ITS OWN. A linearized file's hint tables say where each page's objects are, and every reader that
has the whole file ignores them -- RawPage's and PDFium's included. So tables of zeros pass every test of ours, and
`check-qpdf.py`'s `--check` too. Only a reader that recomputes them can say (D8-5).

THE CONTROL, first, made from SOURCE -- any sound, unlinearized PDF of several pages:

  1. SOURCE itself must be called NOT linearized, so a judge that says "no errors" of anything is stopped here.
  2. `qpdf --linearize` writes a copy, and the judge must accept it: a judge that refuses everything is stopped.
  3. That copy with ONE hint bit changed -- the hint stream's first data byte, which holds the least number of objects
     a page has -- must be refused. The stream is written uncompressed for it (`--stream-data=uncompress` leaves
     the hint stream qpdf's own, so the byte is found by inflating, changing and storing it again at its length).

`--interpreter PY --mode MODE` run the judge as `PY <qpdf> MODE ...`, for the two cases in tests/gates/CMakeLists.txt
that hand this script a stand-in which accepts everything and one which accepts nothing.

Then every FILE. With none, the controls alone are run and that is SAID: at Stage 8 T1 nothing of ours writes a
linearized file yet (T4's does), and a run that judged nothing must not read as one that did.
"""

import argparse
import pathlib
import re
import subprocess
import sys
import tempfile
import zlib


def judge(qpdf, path):
    """(sound, output). Sound is exit 0 and the words for a linearized file with nothing wrong."""
    completed = subprocess.run(qpdf + ["--check-linearization", str(path)], capture_output=True, text=True, errors="replace")
    output = (completed.stdout or "") + (completed.stderr or "")
    return completed.returncode == 0 and "no linearization errors" in output, output.strip()


def damage_hints(data):
    """`data` with one hint value changed and every offset kept, or None where the stream cannot be found."""
    place = re.search(rb"/Linearized 1[^>]*?/H \[ ?(\d+) (\d+)", data) or re.search(rb"/H \[ ?(\d+) (\d+)", data[:2048])
    if place is None:
        return None
    start, length = int(place.group(1)), int(place.group(2))
    chunk = data[start:start + length]
    opened = re.search(rb"stream\r?\n", chunk)
    closed = chunk.rfind(b"endstream")
    if opened is None or closed < 0:
        return None
    begin, end = opened.end(), closed
    body = chunk[begin:end].rstrip(b"\r\n") if b"/FlateDecode" not in chunk[:begin] else chunk[begin:end]
    if b"/FlateDecode" in chunk[:begin]:
        unpacker = zlib.decompressobj()
        hints = bytearray(unpacker.decompress(body))
        used = len(body) - len(unpacker.unused_data)
        for level in (9, 6, 1):
            for at in range(4):                            # the least number of objects in a page, then its offset
                changed = bytearray(hints)
                changed[at] ^= 0x01
                packed = zlib.compress(bytes(changed), level)
                if len(packed) <= used:
                    # Pad inside the stream: a decoder stops at the end of the deflate data.
                    return data[:start + begin] + packed + bytes(used - len(packed)) + data[start + begin + used:]
        return None
    changed = bytearray(data)
    changed[start + begin + 3] ^= 0x01
    return bytes(changed)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--qpdf", required=True)
    parser.add_argument("--control", required=True, type=pathlib.Path)
    parser.add_argument("--interpreter")
    parser.add_argument("--mode")
    parser.add_argument("files", nargs="*", type=pathlib.Path)
    arguments = parser.parse_args()
    qpdf = ([arguments.interpreter] if arguments.interpreter else []) + [arguments.qpdf] + (
        [arguments.mode] if arguments.mode else [])

    version = subprocess.run(qpdf + ["--version"], capture_output=True, text=True, errors="replace")
    print("qpdf: " + ((version.stdout or version.stderr or "").splitlines() or ["(no version output)"])[0])

    sound, output = judge(qpdf, arguments.control)
    if sound:
        print("control   %s is not linearized, and was CALLED SOUND" % arguments.control.name)
        return 1
    print("control   %s: not linearized, and said so" % arguments.control.name)
    with tempfile.TemporaryDirectory() as scratch:
        good = pathlib.Path(scratch) / "linearized.pdf"
        made = subprocess.run(qpdf + ["--linearize", "--object-streams=disable", str(arguments.control), str(good)],
                              capture_output=True, text=True, errors="replace")
        sound, output = judge(qpdf, good) if good.is_file() else (False, made.stdout + made.stderr)
        if not sound:
            print("control   qpdf's own linearized copy was REFUSED")
            print(output)
            return 1
        print("control   qpdf's own linearized copy: accepted")
        bad_bytes = damage_hints(good.read_bytes())
        if bad_bytes is None or len(bad_bytes) != good.stat().st_size:
            print("control   the hint stream could not be damaged; nothing it says would count")
            return 1
        bad = pathlib.Path(scratch) / "hints-damaged.pdf"
        bad.write_bytes(bad_bytes)
        sound, output = judge(qpdf, bad)
        if sound:
            print("control   one hint bit changed, and it was ACCEPTED -- nothing this judge says counts")
            return 1
        print("control   one hint bit changed: refused (%s)" % (output.splitlines() or ["no words"])[-1][:120])

    failed = 0
    for path in sorted(arguments.files):
        sound, output = judge(qpdf, path)
        print("judge     %s: %s" % (path.name, "no linearization errors" if sound else "FAILED"))
        if not sound:
            failed += 1
            print(output)
    if not arguments.files:
        print("linearization check: the 3 controls behaved; NO FILE WAS JUDGED (none was given)")
    else:
        print("linearization check: the 3 controls behaved; %d file(s), %d failed" % (len(arguments.files), failed))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
