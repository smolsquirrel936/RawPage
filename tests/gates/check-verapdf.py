#!/usr/bin/env python3
"""Judges files that claim to be PDF/A with veraPDF. Stage 8 T1, decisions D8-19 and D8-34, guide case A-16.

    check-verapdf.py --verapdf <program> [--prefix ARG]... LEVEL=FILE...      LEVEL: 1b, 2b or 3b
                     [--agreement VERDICTS --corpus DIR] [--claims CLAIMS --written DIR]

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

AGREEMENT (Stage 8 T10, guide case A-63, D8-18). With `--agreement`, after the controls and the files above, veraPDF
judges every file `tst_conformance` judged -- its `conformance-verdicts.tsv`: a corpus file, a level, our `pass`,
`fail` or `refused`, and the rules we found -- at each level, ONE veraPDF run per level over all of them, and the two
verdicts are set side by side (`Stage8-SaveExport-Testing-Guide.md` §3.6):
  * **veraPDF fails it and we pass it: the run FAILS**, with veraPDF's own words -- our checker said yes to a file
    that is not PDF/A, which is what a conformance claim must never rest on (S1);
  * **we fail it and veraPDF passes it**: each LISTED, with the rules we found -- a rule of ours stricter than veraPDF,
    or wrong, to be settled before Stage 8 T11 -- and the run passes;
  * a file veraPDF gives no verdict on counts as not compliant.
The controls above run first, so a veraPDF that agrees with everything never reaches the comparison.

CLAIMS (Stage 8 T11, guide case A-65, D8-19). With `--claims`, veraPDF judges every CONFORMING COPY the suite wrote that
claims a part -- `tst_conformancecopy`'s `conformance-claims.tsv`: a path under `--written` and the level it claims --
one run a level. **Every one must be compliant; one that is not fails the step**, with veraPDF's own words: a copy that
claims what it is not is the one thing a conforming copy must never be (S1). The count a level is printed. An empty list
fails: a step that judged nothing has said nothing.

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


def ask_many(program, prefix, level, paths):
    """{path: compliant or None} for many files in ONE run: veraPDF's batch report, one `<job>` per file."""
    command = [program] + prefix + ["--format", "xml", "--flavour", level] + [str(p) for p in paths]
    completed = subprocess.run(command, capture_output=True, text=True, encoding="utf-8", errors="replace")
    out = {}
    for job in re.findall(r"<job\b.*?</job>", completed.stdout or "", re.S):
        name = re.search(r"<name>(.*?)</name>", job, re.S)
        verdict = re.search(r"<validationReport\b[^>]*\bisCompliant=\"(true|false)\"", job)
        if name is None:
            continue
        key = str(pathlib.Path(name.group(1).strip()).resolve())
        out[key] = None if verdict is None else verdict.group(1) == "true"
    return {str(p): out.get(str(pathlib.Path(p).resolve())) for p in paths}


def agreement(arguments):
    """A-63: veraPDF's verdict beside ours on every file `tst_conformance` judged. 0 when veraPDF fails none we pass."""
    corpus = pathlib.Path(arguments.corpus)
    ours = {}
    for line in pathlib.Path(arguments.agreement).read_text(encoding="utf-8").splitlines():
        if not line.strip():
            continue
        relative, level, verdict, rules = (line.split("\t") + [""])[:4]
        if level not in ("1b", "2b", "3b") or verdict not in ("pass", "fail", "refused"):
            print("agreement: a line that is not FILE LEVEL VERDICT RULES: " + repr(line))
            return 1
        path = corpus / relative
        if not path.is_file():
            print("agreement: %s names no file under %s" % (relative, corpus))
            return 1
        ours.setdefault(level, []).append((relative, path, verdict, rules))
    if not ours:
        print("agreement: no verdict of ours to compare -- nothing was checked")
        return 1
    wrong, stricter, checked = [], [], 0
    for level in sorted(ours):
        rows = ours[level]
        theirs = ask_many(arguments.verapdf, arguments.prefix, level, [path for _, path, _, _ in rows])
        both_pass = both_fail = 0
        for relative, path, verdict, rules in rows:
            checked += 1
            compliant = theirs.get(str(path))
            if verdict == "pass" and not compliant:
                wrong.append((level, relative, path, compliant))
            elif verdict != "pass" and compliant:
                stricter.append((level, relative, verdict, rules))
            elif verdict == "pass":
                both_pass += 1
            else:
                both_fail += 1
        print("agreement PDF/A-%s: %d files -- both pass %d, both fail %d" % (level, len(rows), both_pass, both_fail))
    for level, relative, verdict, rules in stricter:
        print("stricter  %s as PDF/A-%s: veraPDF compliant, ours %s (%s)" % (relative, level, verdict, rules or "-"))
    for level, relative, path, compliant in wrong:
        print("WRONG     %s as PDF/A-%s: ours passes it and veraPDF says %s" % (relative, level,
                                                                          "NO VERDICT" if compliant is None else "NOT COMPLIANT"))
        _, report = ask(arguments.verapdf, arguments.prefix, level, path)
        print(failures(report))
    print("agreement: %d verdicts compared; veraPDF fails and ours passes: %d; ours fails and veraPDF passes: %d"
          % (checked, len(wrong), len(stricter)))
    return 1 if wrong else 0


def claims(arguments):
    """A-65: every copy the suite wrote that claims a part, judged at that part. 0 when every one is compliant."""
    written = pathlib.Path(arguments.written)
    by_level = {}
    for line in pathlib.Path(arguments.claims).read_text(encoding="utf-8").splitlines():
        if not line.strip():
            continue
        relative, _, claimed = line.partition("\t")
        level = {"a1b": "1b", "a2b": "2b", "a3b": "3b"}.get(claimed.strip())
        if level is None:
            print("claims: a line that is not PATH LEVEL (a1b, a2b or a3b): " + repr(line))
            return 1
        path = written / relative
        if not path.is_file():
            print("claims: %s names no file under %s" % (relative, written))
            return 1
        by_level.setdefault(level, []).append((relative, path))
    if not by_level:
        print("claims: no copy claims anything -- nothing was checked")
        return 1
    bad, total = [], 0
    for level in sorted(by_level):
        rows = by_level[level]
        theirs = ask_many(arguments.verapdf, arguments.prefix, level, [path for _, path in rows])
        compliant = 0
        for relative, path in rows:
            total += 1
            if theirs.get(str(path)):
                compliant += 1
            else:
                bad.append((level, relative, path, theirs.get(str(path))))
        print("claims PDF/A-%s: %d copies claim it, %d compliant" % (level, len(rows), compliant))
    for level, relative, path, verdict in bad:
        print("FALSE     %s claims PDF/A-%s and veraPDF says %s" % (relative, level, "NO VERDICT" if verdict is None else "NOT COMPLIANT"))
        _, report = ask(arguments.verapdf, arguments.prefix, level, path)
        print(failures(report))
    print("claims: %d copies judged; %d claim what they are not" % (total, len(bad)))
    return 1 if bad else 0


def failures(report):
    """What veraPDF says is wrong, shortly -- and WHERE: each failed rule's first two checks, their context (the object
    path veraPDF walked) and message. Stage 8 guide I-26: a clause alone did not say which of three fonts was at fault."""
    out = []
    for rule in re.findall(r"<rule [^>]*status=\"failed\".*?</rule>", report, re.S):
        clause = re.search(r"clause=\"([^\"]*)\"", rule)
        description = re.search(r"<description>(.*?)</description>", rule, re.S)
        out.append("  %s: %s" % (clause.group(1) if clause else "?",
                                 re.sub(r"\s+", " ", description.group(1)).strip() if description else ""))
        for check in re.findall(r"<check [^>]*status=\"failed\".*?</check>", rule, re.S)[:2]:
            context = re.search(r"<context>(.*?)</context>", check, re.S)
            message = re.search(r"<errorMessage>(.*?)</errorMessage>", check, re.S)
            out.append("      at %s%s" % (context.group(1).strip() if context else "?",
                                        (" -- " + re.sub(r"\s+", " ", message.group(1)).strip()) if message else ""))
    return "\n".join(out) or report.strip()[-2000:]


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--verapdf", required=True)
    parser.add_argument("--prefix", action="append", default=[])
    parser.add_argument("files", nargs="*", metavar="LEVEL=FILE")
    parser.add_argument("--agreement", help="tst_conformance's conformance-verdicts.tsv (guide A-63)")
    parser.add_argument("--corpus", help="the directory its file names are relative to")
    parser.add_argument("--claims", help="tst_conformancecopy's conformance-claims.tsv (guide A-65)")
    parser.add_argument("--written", help="the directory its paths are relative to")
    arguments = parser.parse_args()
    if arguments.agreement and not arguments.corpus:
        print("check-verapdf: --agreement needs --corpus")
        return 1
    if arguments.claims and not arguments.written:
        print("check-verapdf: --claims needs --written")
        return 1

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
    if failed:
        return 1
    if arguments.agreement and agreement(arguments) != 0:
        return 1
    return claims(arguments) if arguments.claims else 0


if __name__ == "__main__":
    sys.exit(main())
