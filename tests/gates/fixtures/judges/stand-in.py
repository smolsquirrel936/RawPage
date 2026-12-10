"""Stand-ins for veraPDF and qpdf, for the controls on check-verapdf.py and check-linearization.py (Stage 8 T1).

    stand-in.py MODE ARGUMENTS...

  verapdf-yes    every file is compliant            verapdf-no     no file is
  verapdf-reads  compliant when the bytes the script's controls damage are whole -- the output intent spelt right and
                 the claimed part the one asked for. NOT a validator: it exists so that the script's path from a damaged
                 copy to a verdict is run where there is no Java
  silent         prints nothing and exits 0
  qpdf-yes       everything is soundly linearized   qpdf-no        nothing is, its own output included
  qpdf-reads     writes a small linearized file shaped as qpdf 11.9 shapes one, and judges it by the one number the
                 script's control changes, in qpdf's words. It says how far off the number is, because a control that
                 moves it by millions makes the real qpdf use up the machine (Stage 8 guide I-07)

None of these says anything about a PDF; the real judges run in ci.yml's portable-asan job.
"""

import re
import shutil
import struct
import sys
import zlib

mode, arguments = sys.argv[1], sys.argv[2:]

if mode == "silent":
    sys.exit(0)

if "--version" in arguments:
    print("a stand-in, not a validator (%s)" % mode)
    sys.exit(0)

if mode.startswith("verapdf-"):
    # One `<job>` per file named after `--flavour LEVEL`, as veraPDF's batch report has (Stage 8 T10's agreement).
    at = arguments.index("--flavour")
    level, files = arguments[at + 1], arguments[at + 2:]
    jobs, every = [], True
    for name in files:
        compliant = mode == "verapdf-yes"
        if mode == "verapdf-reads":
            data = open(name, "rb").read()
            part = re.search(rb"<pdfaid:part>(\d)", data)
            compliant = b"/OutputIntents " in data and part is not None and part.group(1).decode() == level[0]
        every = every and compliant
        jobs.append('<job><item><name>%s</name></item><validationReport jobEndStatus="normal" profileName="stand-in" '
                    'isCompliant="%s"/></job>' % (name, "true" if compliant else "false"))
    print("<report><jobs>%s</jobs></report>" % "".join(jobs))
    sys.exit(0 if every else 1)

if mode in ("qpdf-yes", "qpdf-no"):
    if "--linearize" in arguments:
        shutil.copyfile(arguments[-2], arguments[-1])
        sys.exit(0)
    if mode == "qpdf-yes":
        print(arguments[-1] + ": no linearization errors")
        sys.exit(0)
    print(arguments[-1] + " is not linearized")
    sys.exit(2)

if mode == "qpdf-reads":
    OBJECTS = 3
    if "--linearize" in arguments:
        hints = struct.pack(">II", OBJECTS, 700) + bytes(28)
        filtered = b""
        if "--compress-streams=n" not in arguments:
            hints, filtered = zlib.compress(hints), b"/Filter /FlateDecode "
        head = b"%%PDF-1.7\n1 0 obj\n<< /Linearized 1 /L 9999 /H [ %03d %03d ] /O 3 /E 900 /N 12 /T 9000 >>\nendobj\n"
        start = len(head % (0, 0))
        stream = b"2 0 obj\n<< %s/S 36 /Length %d >>\nstream\n%s\nendstream\nendobj\n" % (filtered, len(hints), hints)
        open(arguments[-1], "wb").write(head % (start, len(stream)) + stream + b"%%EOF\n")
        sys.exit(0)
    data = open(arguments[-1], "rb").read()
    if b"/Linearized 1" not in data:
        print(arguments[-1] + " is not linearized")
        sys.exit(0)
    body = data[data.index(b"stream\n") + 7:]
    if b"/FlateDecode" in data:
        body = zlib.decompressobj().decompress(body)
    said = struct.unpack(">I", body[:4])[0]
    if said == OBJECTS:
        print(arguments[-1] + ": no linearization errors")
        sys.exit(0)
    print("WARNING: object count mismatch for page 0: hint table = %d; computed = %d" % (said, OBJECTS))
    sys.exit(3)

sys.exit("unknown mode " + mode)
