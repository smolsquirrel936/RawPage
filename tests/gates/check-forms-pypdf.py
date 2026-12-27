#!/usr/bin/env python3
"""An INDEPENDENT reader of Stage 9's form fixtures: pypdf holds every `forms/*.pdf` to its `labels/forms-*.json`
(`Stage9-Forms-Testing-Guide.md` A-03, `Stage9-Forms-Plan.md` D9-38).

    python tests/gates/check-forms-pypdf.py [--corpus corpus] [--self-test]

WHY A SECOND READER. `corpus/formscheck.py` runs in the corpus gate with the standard library alone, and it and the
generator were written by the same hand; a misreading both share -- a flag inherited the wrong way, a name joined
wrongly -- would pass it. pypdf is another project's reading of the same bytes. It is a VERIFICATION tool, as qpdf is
(D9-38): never imported by the product, run here and in CI's `portable-asan` job, pinned there by version.

WHAT IT COMPARES, for every field the label lists: the full name, `/FT` and `/Ff` with inheritance, `/V`, the
number of widgets with each one's `/Rect`, page and whether it has an `/AP`; and per document `/CO`, `/Tabs`,
`/NeedAppearances`, and that a recognition fixture has no form at all. Not the scripts, the appearances' pixels or
the exchange files (formscheck's and the golden suite's).

`--self-test` damages a label in memory in four ways and requires each to be reported (convention 7): a checker
that agrees with everything is the failure it exists to prevent.

Exit 0 when every fixture agrees, 1 when one does not, 2 when pypdf is missing or no fixture was read.
"""

import argparse
import copy
import json
import pathlib
import sys

try:
    import pypdf
    from pypdf.generic import ArrayObject, NameObject
except ImportError:                                   # pragma: no cover -- the message is the point
    print("check-forms-pypdf: pypdf is not installed (python -m pip install pypdf)")
    sys.exit(2)


def _text(value):
    if value is None:
        return None
    if isinstance(value, NameObject):
        return str(value)[1:]
    if isinstance(value, ArrayObject):
        return [_text(v) for v in value]
    return str(value)


def read(path):
    reader = pypdf.PdfReader(str(path))
    root = reader.trailer["/Root"]
    page_ids = [page.indirect_reference.idnum for page in reader.pages]
    out = {"pages": len(reader.pages), "fields": {}, "co": None, "need": False,
           "tabs": [(_text(p.get("/Tabs")) if "/Tabs" in p else None) for p in reader.pages], "form": "/AcroForm" in root}
    if not out["form"]:
        return out
    acroform = root["/AcroForm"].get_object()
    out["need"] = bool(acroform.get("/NeedAppearances", False))

    def walk(ref, prefix, ft, ff):
        node = ref.get_object()
        partial = node.get("/T")
        full = prefix if partial is None else (str(partial) if not prefix else prefix + "." + str(partial))
        ft = node.get("/FT", ft)
        ff = int(node.get("/Ff", ff))
        kids = list(node.get("/Kids", []))
        field_kids = [k for k in kids if "/T" in k.get_object()]
        if field_kids:
            for kid in field_kids:
                walk(kid, full, ft, ff)
            return
        widgets = []
        for widget in (kids if kids else [ref]):
            body = widget.get_object()
            widgets.append({"rect": [float(v) for v in body["/Rect"]],
                            "page": page_ids.index(body.raw_get("/P").idnum) if "/P" in body else None,
                            "appearance": "/AP" in body, "object": widget.idnum})
        out["fields"][full] = {"ft": str(ft)[1:] if ft is not None else None, "ff": ff, "v": _text(node.get("/V")),
                               "widgets": widgets, "object": ref.idnum}
    for top in acroform.get("/Fields", []):
        walk(top, "", None, 0)
    if "/CO" in acroform:
        by_object = {f["object"]: n for n, f in out["fields"].items()}
        out["co"] = [by_object.get(r.idnum) for r in acroform.raw_get("/CO").get_object()]
    return out


def compare(label, found):
    problems = []

    def claim(condition, what):
        if not condition:
            problems.append("%s -- %s" % (label["file"], what))
    claim(found["pages"] == label["pages"], "pypdf reads %d pages, labelled %d" % (found["pages"], label["pages"]))
    if "recognize" in label:
        claim(not found["form"], "pypdf finds an /AcroForm on a recognition fixture")
        return problems
    claim(sorted(found["fields"]) == sorted(r["name"] for r in label["fields"]),
          "pypdf's fields differ from the label's: %s" % sorted(set(found["fields"]) ^ {r["name"] for r in label["fields"]})[:5])
    for record in label["fields"]:
        field = found["fields"].get(record["name"])
        if field is None:
            continue
        name = record["name"]
        claim(field["ft"] == record["ft"], "%s: /FT %s, labelled %s" % (name, field["ft"], record["ft"]))
        claim(field["ff"] == record["flags"], "%s: /Ff %s, labelled %s" % (name, field["ff"], record["flags"]))
        expected, value = record["value"], field["v"]
        if record["type"] in ("checkbox", "radio"):
            same = (expected or "Off") == (value or "Off")
        elif expected in ("", None):
            same = value in ("", None)
        else:
            same = expected == value
        claim(same, "%s: /V %r, labelled %r" % (name, value, expected))
        claim(len(field["widgets"]) == len(record["widgets"]), "%s: %d widgets, labelled %d"
              % (name, len(field["widgets"]), len(record["widgets"])))
        for mine, theirs in zip(record["widgets"], field["widgets"]):
            claim(all(abs(a - b) < 0.002 for a, b in zip(mine["rect"], theirs["rect"])),
                  "%s: /Rect %s, labelled %s" % (name, theirs["rect"], mine["rect"]))
            claim(theirs["page"] == mine["page"], "%s: on page %s, labelled %s" % (name, theirs["page"], mine["page"]))
            claim(theirs["appearance"] == mine["appearance"], "%s: /AP presence differs" % name)
    claim(found["co"] == label["co"], "/CO %s, labelled %s" % (found["co"], label["co"]))
    claim(found["need"] == label["needAppearances"], "/NeedAppearances differs")
    claim(found["tabs"] == label["tabs"], "/Tabs %s, labelled %s" % (found["tabs"], label["tabs"]))
    return problems


def labels(corpus):
    out = []
    for path in sorted((corpus / "labels").glob("forms-*.json")):
        body = json.loads(path.read_text(encoding="utf-8"))
        if "pages" in body:
            out.append(body)
    return out


def self_test(corpus):
    """Four damaged labels, each of which must be reported."""
    every = json.loads((corpus / "labels" / "forms-every-type.json").read_text(encoding="utf-8"))
    invoice = json.loads((corpus / "labels" / "forms-invoice.json").read_text(encoding="utf-8"))
    rows = json.loads((corpus / "labels" / "forms-taborder-rows.json").read_text(encoding="utf-8"))
    hierarchy = json.loads((corpus / "labels" / "forms-hierarchy.json").read_text(encoding="utf-8"))
    damages = []
    d = copy.deepcopy(every)
    d["fields"][0]["value"] = "Grace"
    damages.append(("a wrong value", d, "/V"))
    d = copy.deepcopy(invoice)
    d["co"] = list(reversed(d["co"]))
    damages.append(("a /CO reversed", d, "/CO"))
    d = copy.deepcopy(rows)
    d["tabs"][0] = "C"
    damages.append(("a /Tabs changed", d, "/Tabs"))
    d = copy.deepcopy(hierarchy)
    for record in d["fields"]:
        if record["name"] == "address.city":
            record["flags"] = 0
    damages.append(("an inherited /Ff ignored", d, "/Ff"))
    failed = 0
    for name, damaged, marker in damages:
        problems = compare(damaged, read(corpus.parent / "corpus" / damaged["file"]))
        fired = any(marker in p for p in problems)
        print("  %-28s %s" % (name, ("detected  <- " + problems[0]) if fired else "NOT DETECTED"))
        failed += 0 if fired else 1
    return failed


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--corpus", default=str(pathlib.Path(__file__).resolve().parents[2] / "corpus"))
    parser.add_argument("--self-test", action="store_true")
    arguments = parser.parse_args()
    corpus = pathlib.Path(arguments.corpus)
    if arguments.self_test:
        failed = self_test(corpus)
        print("check-forms-pypdf self-test: %s" % ("FAILED" if failed else "4 of 4 controls fired"))
        if failed:
            return 1
    found = labels(corpus)
    if not found:
        print("check-forms-pypdf: no labels/forms-*.json under %s -- nothing was checked" % corpus)
        return 2
    problems = []
    fields = 0
    for label in found:
        problems += compare(label, read(corpus / label["file"]))
        fields += len(label["fields"])
    for problem in problems:
        print("DIFFERS   " + problem)
    print("check-forms-pypdf (pypdf %s): %d fixtures, %d fields, %d problem(s)"
          % (pypdf.__version__, len(found), fields, len(problems)))
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
