#!/usr/bin/env python3
"""Judges files that claim to be PDF/A with veraPDF. Stage 8 T1, decisions D8-19 and D8-34, guide case A-16.

    check-verapdf.py --verapdf <program> [--prefix ARG]... LEVEL=FILE...      LEVEL: 1b, 2b or 3b

WHY VERAPDF. A conformance claim is what an archive acts on, and `pdf/ops/ConformanceChecker` (Stage 8 T10) is
written beside the writer it judges. veraPDF is the industry's validator and shares nothing with either. It is a
VERIFICATION tool: run in CI, never linked, never shipped, as `qpdf` is (`Tech-Stack-Plan.md` section 9).

WHAT IT CHECKS, AND IN WHAT ORDER -- `check-qpdf.py`'s, for `check-qpdf.py`'s reason (Stage 2 I-41: an instrument
is shown a known answer before its reading means anything):

  1. **The version**, printed, so a log says which veraPDF judged.
  2. **The controls, first**, two per file, each ONE BYTE of a copy changed, length and offsets kept:
       * `/OutputIntents` misspelt in the catalog -- every colour in the file loses its meaning;
       * the packet's `pdfaid:part` digit changed -- the file claims a part it is not checked as.
     Each must be called NOT compliant. A control that passes stops the run with nothing judged.
     `good-a2b.pdf` keeps its catalog loose, so the byte is reachable there too (`pdfbuild.py`).
  3. **Every file**, at the level named for it: compliant, or the run fails with veraPDF's own words.

THE VERDICT is read from the machine-readable report, never from the exit code, whose meaning has varied between
versions: exactly one `validationReport`, its `isCompliant` read. A report without one is a failure to judge.

`--prefix` arguments go before veraPDF's own, for the two cases in tests/gates/CMakeLists.txt that hand this script a
stand-in that always agrees and one that never does: the first must be stopped at its first control, the second
must fail the real check. Without them "2 controls rejected" is equally satisfied by a script that asked nobody.
"""

import argparse
import pathlib
import re
import subprocess
import sys
import tempfile

CONTROLS = [("output intent", re.compile(rb"/OutputIntents "), rb"/OutputIntentz "),
            ("claimed part", re.compile(rb"<pdfaid:part>([123])"), None)]


def ask(program, prefix, level, path):
    """(compliant or None, the report)."""
    command = [program] + prefix + ["--format", "xml", "--flavour", level, str(path)]
    completed = subprocess.run(command, capture_output=True, text=True, encoding="utf-8", errors="replace")
    report = completed.stdout or ""
    verdicts = re.findall(r"<validationReport\b[^>]*\bisCompliant=\"(true|false)\"", report)
    if len(verdicts) != 1:
        return None, "exit %d\n%s%s" % (completed.returncode, report, completed.stderr or "")
    return verdicts[0] == "true", report


def damaged(data, name):
    _, pattern, replacement = next(c for c in CONTROLS if c[0] == name)
    found = pattern.search(data)
    if found is None:
        return None
    if replacement is None:
        digit = found.group(1)
        replacement = found.group(0)[:-1] + (b"2" if digit == b"1" else b"1")
    return data[:found.start()] + replacement + data[found.end():]


def failures(report):
    """What veraPDF says is wrong, shortly."""
    out = []
    for clause, description in re.findall(r"<rule [^>]*clause=\"([^\"]*)\"[^>]*status=\"failed\".*?<description>(.*?)</description>",
                                          report, re.S):
        out.append("  %s: %s" % (clause, re.sub(r"\s+", " ", description).strip()))
    return "\n".join(out) or report.strip()[-2000:]


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--verapdf", required=True)
    parser.add_argument("--prefix", action="append", default=[])
    parser.add_argument("files", nargs="*", metavar="LEVEL=FILE")
    arguments = parser.parse_args()

    jobs = []
    for item in arguments.files:
        level, separator, path = item.partition("=")
        if not separator or level not in ("1b", "2b", "3b"):
            print("check-verapdf: wants LEVEL=FILE with LEVEL 1b, 2b or 3b, got " + repr(item))
            return 1
        jobs.append((level, pathlib.Path(path)))
    if not jobs:
        print("check-verapdf: no files to judge -- nothing was checked")
        return 1

    version = subprocess.run([arguments.verapdf] + arguments.prefix + ["--version"], capture_output=True, text=True,
                             encoding="utf-8", errors="replace")
    lines = [line for line in ((version.stdout or "") + (version.stderr or "")).splitlines() if line.strip()]
    print("validator: " + (lines[0] if lines else "(no version output)"))

    rejected = 0
    with tempfile.TemporaryDirectory() as scratch:
        for level, path in jobs:
            data = path.read_bytes()
            for name, _, _ in CONTROLS:
                copy = damaged(data, name)
                if copy is None or len(copy) != len(data):
                    print("control   %s: its %s could not be damaged; nothing it says would count" % (path.name, name))
                    return 1
                target = pathlib.Path(scratch) / ("control-%s-%s" % (name.replace(" ", "-"), path.name))
                target.write_bytes(copy)
                verdict, report = ask(arguments.verapdf, arguments.prefix, level, target)
                if verdict is None:
                    print("control   %s, %s damaged: NO VERDICT" % (path.name, name))
                    print(report.rstrip())
                    return 1
                if verdict:
                    print("control   %s, %s damaged: CALLED COMPLIANT -- nothing this validator says counts" % (path.name, name))
                    return 1
                print("control   %s, %s damaged: rejected" % (path.name, name))
                rejected += 1

    failed = 0
    for level, path in jobs:
        verdict, report = ask(arguments.verapdf, arguments.prefix, level, path)
        if verdict:
            print("judge     %s as PDF/A-%s: compliant" % (path.name, level))
            continue
        failed += 1
        print("judge     %s as PDF/A-%s: %s" % (path.name, level, "NO VERDICT" if verdict is None else "NOT COMPLIANT"))
        print(failures(report))
    print("verapdf check: %d of %d controls rejected, %d of %d files compliant"
          % (rejected, rejected, len(jobs) - failed, len(jobs)))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
