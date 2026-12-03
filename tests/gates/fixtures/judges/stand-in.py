"""Stand-ins for veraPDF and qpdf, for the controls on check-verapdf.py and check-linearization.py (Stage 8 T1).

    stand-in.py MODE ARGUMENTS...

  verapdf-yes    every file is compliant            verapdf-no     no file is
  verapdf-reads  compliant when the bytes the script's controls damage are whole -- the output intent spelt right and
                 the claimed part the one asked for. NOT a validator: it exists so that the script's path from a damaged
                 copy to a verdict is run where there is no Java
  silent         prints nothing and exits 0
  qpdf-yes       everything is soundly linearized   qpdf-no        nothing is, its own output included

None of these says anything about a PDF; the real judges run in ci.yml's portable-asan job.
"""

import re
import shutil
import sys

mode, arguments = sys.argv[1], sys.argv[2:]

if mode == "silent":
    sys.exit(0)

if "--version" in arguments:
    print("a stand-in, not a validator (%s)" % mode)
    sys.exit(0)

if mode.startswith("verapdf-"):
    level = arguments[arguments.index("--flavour") + 1]
    compliant = mode == "verapdf-yes"
    if mode == "verapdf-reads":
        data = open(arguments[-1], "rb").read()
        part = re.search(rb"<pdfaid:part>(\d)", data)
        compliant = b"/OutputIntents " in data and part is not None and part.group(1).decode() == level[0]
    print('<report><jobs><job><validationReport jobEndStatus="normal" profileName="stand-in" isCompliant="%s"/></job></jobs></report>'
          % ("true" if compliant else "false"))
    sys.exit(0 if compliant else 1)

if mode in ("qpdf-yes", "qpdf-no"):
    if "--linearize" in arguments:
        shutil.copyfile(arguments[-2], arguments[-1])
        sys.exit(0)
    if mode == "qpdf-yes":
        print(arguments[-1] + ": no linearization errors")
        sys.exit(0)
    print(arguments[-1] + " is not linearized")
    sys.exit(2)

sys.exit("unknown mode " + mode)
