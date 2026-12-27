#!/usr/bin/env python3
"""Holds Stage 9's form fixtures to their labels -- `labels/forms-*.json` against `forms/*.pdf` and
`exchange/forms-*` (`Stage9-Forms-Plan.md` D9-38, `Stage9-Forms-Testing-Guide.md` A-03 and A-04).

Called from `fixturecheck.check`, so `make-corpus.py --check-faults` and CTest's `gates.corpus.faults` run it.
STANDARD LIBRARY ONLY: the CI gates job has no pypdf, and this check must run there. The independent reader is
`tests/gates/check-forms-pypdf.py`; this file is the one that runs everywhere.

WHAT IT READS. Every object of the file through a small parser of PDF object syntax (below) -- the generator writes
a classic table and no object stream, and a fixture that started using one would make this file fail rather than
read less. It walks `/AcroForm /Fields` as a reader does: a kid with a `/T` is a field, one without is a widget;
`/FT`, `/Ff` and `/DA` are inherited. It never imports the generator: a label and a file that agree only because the
same code wrote both would prove nothing, so the claims are read back from the bytes.

WHAT IT DOES NOT SAY. That any reader draws the fields right (the golden suite's and T4's), that a script does what
its row says (the hand tables, T7 and T8), or anything about Acrobat.
"""

import csv
import io
import json
import re
import zlib
import xml.etree.ElementTree as ET


# ---------------------------------------------------------------------------------------------
# PDF object syntax, enough for a form
# ---------------------------------------------------------------------------------------------

class Name(str):
    pass


class Ref(int):
    pass


_DELIM = b"()<>[]{}/%"
_WS = b" \t\r\n\f\x00"


class _Parser:
    def __init__(self, data):
        self.data = data
        self.pos = 0

    def skip(self):
        data = self.data
        while self.pos < len(data):
            c = data[self.pos]
            if c in _WS:
                self.pos += 1
            elif c == 0x25:
                while self.pos < len(data) and data[self.pos] not in b"\r\n":
                    self.pos += 1
            else:
                break

    def value(self):
        self.skip()
        data, pos = self.data, self.pos
        if pos >= len(data):
            raise ValueError("end of data inside an object")
        c = data[pos]
        if data.startswith(b"<<", pos):
            self.pos += 2
            out = {}
            while True:
                self.skip()
                if self.data.startswith(b">>", self.pos):
                    self.pos += 2
                    return out
                key = self.value()
                if not isinstance(key, Name):
                    raise ValueError("a dictionary key that is not a name at %d" % self.pos)
                out[str(key)] = self.value()
        if c == 0x5B:
            self.pos += 1
            out = []
            while True:
                self.skip()
                if self.pos >= len(self.data):
                    raise ValueError("end of data inside an array")
                if self.data[self.pos] == 0x5D:
                    self.pos += 1
                    return out
                out.append(self.value())
        if c == 0x2F:
            end = pos + 1
            while end < len(data) and data[end] not in _WS and data[end] not in _DELIM:
                end += 1
            raw = data[pos + 1:end]
            self.pos = end
            return Name(re.sub(rb"#([0-9A-Fa-f]{2})", lambda m: bytes([int(m.group(1), 16)]), raw).decode("utf-8"))
        if c == 0x28:
            return self.literal()
        if c == 0x3C:
            end = data.index(b">", pos)
            self.pos = end + 1
            digits = re.sub(rb"\s", b"", data[pos + 1:end])
            if len(digits) % 2:
                digits += b"0"
            return bytes.fromhex(digits.decode("ascii"))
        match = re.compile(rb"(\d+)\s+(\d+)\s+R(?![A-Za-z])").match(data, pos)
        if match:
            self.pos = match.end()
            return Ref(int(match.group(1)))
        match = re.compile(rb"[+-]?(\d+\.?\d*|\.\d+)").match(data, pos)
        if match:
            self.pos = match.end()
            text = match.group(0)
            return float(text) if b"." in text else int(text)
        for word, result in ((b"true", True), (b"false", False), (b"null", None)):
            if data.startswith(word, pos):
                self.pos += len(word)
                return result
        raise ValueError("unreadable at %d: %r" % (pos, data[pos:pos + 20]))

    def literal(self):
        data = self.data
        self.pos += 1
        out = bytearray()
        depth = 1
        escapes = {ord("n"): b"\n", ord("r"): b"\r", ord("t"): b"\t", ord("b"): b"\b", ord("f"): b"\f"}
        while True:
            if self.pos >= len(data):
                raise ValueError("end of data inside a string")
            c = data[self.pos]
            if c == 0x5C:
                nxt = data[self.pos + 1]
                if nxt in escapes:
                    out += escapes[nxt]
                    self.pos += 2
                elif 0x30 <= nxt <= 0x37:
                    digits = re.match(rb"[0-7]{1,3}", data[self.pos + 1:self.pos + 4]).group(0)
                    out.append(int(digits, 8) & 0xFF)
                    self.pos += 1 + len(digits)
                elif nxt in b"\r\n":
                    self.pos += 2
                else:
                    out.append(nxt)
                    self.pos += 2
                continue
            if c == 0x28:
                depth += 1
            elif c == 0x29:
                depth -= 1
                if depth == 0:
                    self.pos += 1
                    return bytes(out)
            out.append(c)
            self.pos += 1


def parse(data):
    return _Parser(data).value()


def text(value):
    """A PDF text string as Python text: UTF-16BE with its mark, or (for what this corpus writes) ASCII."""
    if isinstance(value, bytes):
        if value.startswith(b"\xfe\xff"):
            return value[2:].decode("utf-16-be")
        return value.decode("latin-1")
    return value


class Document:
    """Every object of one file, parsed; streams as (dictionary, decoded data)."""

    def __init__(self, data):
        self.objects = {}
        for match in re.finditer(rb"(?m)^(\d+) 0 obj\n(.*?)\nendobj", data, re.S):
            body = match.group(2)
            if b"\nstream\n" in body:
                head, rest = body.split(b"\nstream\n", 1)
                stream = rest.rsplit(b"\nendstream", 1)[0]
                dictionary = parse(head)
                if dictionary.get("Filter") == "FlateDecode":
                    stream = zlib.decompress(stream)
                self.objects[int(match.group(1))] = (dictionary, stream)
            else:
                self.objects[int(match.group(1))] = parse(body)
        trailer = data[data.rindex(b"trailer"):]
        self.root = int(re.search(rb"/Root (\d+) 0 R", trailer).group(1))

    def get(self, value):
        while isinstance(value, Ref):
            value = self.objects[int(value)]
        return value

    def catalog(self):
        return self.get(Ref(self.root))

    def pages(self):
        out = []

        def walk(number):
            node = self.objects[number]
            if node.get("Type") == "Pages":
                for kid in node["Kids"]:
                    walk(int(kid))
            else:
                out.append(number)
        walk(int(self.catalog()["Pages"]))
        return out


def read_form(document):
    """{full name: field} for every terminal field, as a reader walks `/AcroForm /Fields`."""
    acroform = document.get(document.catalog().get("AcroForm"))
    fields = {}
    if acroform is None:
        return None, fields

    def walk(number, prefix, inherited):
        node = document.objects[number]
        partial = text(node["T"]) if "T" in node else None
        full = partial if not prefix else (prefix + "." + partial if partial is not None else prefix)
        mine = dict(inherited)
        for key in ("FT", "Ff", "DA", "V"):
            if key in node:
                mine[key] = node[key]
        kids = [int(k) for k in node.get("Kids", [])]
        field_kids = [k for k in kids if "T" in document.objects[k]]
        if field_kids:
            for kid in field_kids:
                walk(kid, full, mine)
            return
        widgets = kids if kids else [number]
        fields[full] = {"object": number, "ft": mine.get("FT"), "ff": mine.get("Ff", 0), "da": mine.get("DA"),
                        "v": node.get("V"), "widgets": widgets, "node": node}
    for top in acroform.get("Fields", []):
        walk(int(top), "", {})
    return acroform, fields


# ---------------------------------------------------------------------------------------------
# The checks
# ---------------------------------------------------------------------------------------------

def _value_of(field):
    value = field["v"]
    if value is None:
        return None
    if isinstance(value, Name):
        return str(value)
    if isinstance(value, list):
        return [text(v) for v in value]
    return text(value)


def _same_value(expected, found, kind):
    if kind in ("checkbox", "radio"):
        return (expected or "Off") == (found or "Off")
    if expected in ("", None):
        return found in ("", None)
    return expected == found


def check_fixture(path, data, label, problems):
    def claim(condition, what):
        if not condition:
            problems.append("FAULT     %s -- %s" % (path, what))
        return condition

    try:
        document = Document(data)
    except (ValueError, KeyError, AttributeError, zlib.error) as error:
        problems.append("FAULT     %s -- unreadable by formscheck: %s" % (path, error))
        return
    pages = document.pages()
    claim(len(pages) == label["pages"], "%d pages, the label says %d" % (len(pages), label["pages"]))
    acroform, fields = read_form(document)
    if "recognize" in label:
        claim(acroform is None, "a recognition fixture with an /AcroForm")
        return
    if not claim(acroform is not None, "no /AcroForm"):
        return
    names_by_object = {f["object"]: n for n, f in fields.items()}
    claim(sorted(fields) == sorted(r["name"] for r in label["fields"]),
          "its fields are %s, the label's %s" % (sorted(fields)[:6], sorted(r["name"] for r in label["fields"])[:6]))
    for record in label["fields"]:
        found = fields.get(record["name"])
        if found is None:
            continue
        name = record["name"]
        claim(found["object"] == record["object"], "%s is object %d, labelled %d" % (name, found["object"], record["object"]))
        claim(found["ft"] == record["ft"], "%s's /FT is %s, labelled %s" % (name, found["ft"], record["ft"]))
        claim(found["ff"] == record["flags"], "%s's /Ff is %s, labelled %s" % (name, found["ff"], record["flags"]))
        claim(_same_value(record["value"], _value_of(found), record["type"]),
              "%s's /V is %r, labelled %r" % (name, _value_of(found), record["value"]))
        if "da" in record:
            claim(text(found["da"]) == record["da"], "%s's inherited /DA is %r" % (name, found["da"]))
        for key in record.get("inherited", []):
            claim(key not in found["node"], "%s carries its own /%s, labelled inherited" % (name, key))
        claim([w["object"] for w in record["widgets"]] == found["widgets"],
              "%s's widgets are %s, labelled %s" % (name, found["widgets"], [w["object"] for w in record["widgets"]]))
        for widget in record["widgets"]:
            body = document.objects.get(widget["object"])
            if not claim(isinstance(body, dict) and body.get("Subtype") == "Widget",
                         "%s's widget %d is not a widget" % (name, widget["object"])):
                continue
            rect = [float(v) for v in body["Rect"]]
            claim(all(abs(a - b) < 0.002 for a, b in zip(rect, widget["rect"])),
                  "%s's widget rectangle is %s, labelled %s" % (name, rect, widget["rect"]))
            claim(int(body["P"]) == pages[widget["page"]], "%s's widget is not on page %d" % (name, widget["page"]))
            claim(("AP" in body) == widget["appearance"],
                  "%s's widget %s an /AP, labelled otherwise" % (name, "has" if "AP" in body else "lacks"))
            if "state" in widget:
                claim(body.get("AS") == widget["state"], "%s's /AS is %s, labelled %s" % (name, body.get("AS"), widget["state"]))
            claim(int(body.get("F", 0)) == widget.get("annotationFlags", 4),
                  "%s's annotation flags are %s" % (name, body.get("F")))
            page = document.get(Ref(pages[widget["page"]]))
            claim(widget["object"] in [int(r) for r in page.get("Annots", [])],
                  "%s's widget is not in its page's /Annots" % name)
        node = found["node"]
        actions = document.get(node.get("AA")) or {}
        if found["widgets"] != [found["object"]]:
            actions = dict(actions)
            for w in found["widgets"]:
                actions.update(document.get(document.objects[w].get("AA")) or {})
        for trigger, script in record["actions"].items():
            if trigger == "A":
                widget = document.objects[found["widgets"][0]]
                claim("A" in widget, "%s has no /A, labelled with one" % name)
                continue
            action = document.get(actions.get(trigger))
            if not claim(isinstance(action, dict), "%s has no /AA /%s" % (name, trigger)):
                continue
            if script != "(an action)":
                claim(action.get("S") == "JavaScript" and text(action.get("JS")) == script,
                      "%s's /AA /%s script differs from its label" % (name, trigger))
    co = acroform.get("CO")
    co_names = [names_by_object.get(int(r)) for r in co] if co is not None else None
    claim(co_names == label["co"], "its /CO is %s, labelled %s" % (co_names, label["co"]))
    claim(bool(acroform.get("NeedAppearances", False)) == label["needAppearances"], "/NeedAppearances differs")
    for index, number in enumerate(pages):
        page = document.objects[number]
        tabs = page.get("Tabs")
        claim((str(tabs) if tabs is not None else None) == label["tabs"][index],
              "page %d's /Tabs is %s, labelled %s" % (index, tabs, label["tabs"][index]))
        order = [names_by_object.get(int(r)) or _owner(fields, int(r)) for r in page.get("Annots", [])]
        claim(order == label["annotsOrder"][index], "page %d's /Annots order differs from its label" % index)
    _specific(path, document, acroform, fields, label, claim)


def _owner(fields, widget):
    for name, field in fields.items():
        if widget in field["widgets"]:
            return name
    return None


def _specific(path, document, acroform, fields, label, claim):
    catalog = document.catalog()
    for key, script in label.get("documentScripts", {}).items():
        tree = document.get(document.get(catalog.get("Names", {})).get("JavaScript"))
        pairs = tree.get("Names", []) if tree else []
        found = {text(pairs[i]): document.get(pairs[i + 1]) for i in range(0, len(pairs), 2)}
        claim(key in found and text(found[key].get("JS")) == script, "no document-level script %s as labelled" % key)
    for button in label.get("hostile", []):
        widget = document.objects[fields[button["field"]]["widgets"][0]]
        action = document.get(widget.get("A"))
        claim(action and text(action.get("JS")) == button["script"], "%s's script differs" % button["field"])
    if "calculations" in label and "reads" in label["calculations"]:
        for name, reads in label["calculations"]["reads"].items():
            if name not in fields:
                continue
            action = document.get((document.get(fields[name]["node"].get("AA")) or {}).get("C"))
            script = text(action.get("JS")) if action else ""
            claim(all('"%s"' % r in script or "(%s" % r in script or ("getField(\"%s\")" % r) in script
                      or r in script for r in reads), "%s's calculation does not read %s" % (name, reads))
    for record in label["fields"]:
        if "lock" in record:
            lock = document.get(fields[record["name"]]["node"].get("Lock"))
            claim(lock is not None and lock.get("Action") == record["lock"]["action"]
                  and [text(v) for v in lock.get("Fields", [])] == record["lock"]["fields"], "/Lock differs")
        if "pmd" in record:
            pmd = document.get(fields[record["name"]]["node"].get("PMD")) or {}
            claim({k: str(v) for k, v in pmd.items()} == record["pmd"], "/PMD differs from its label")
    if "sigFlags" in label:
        claim(acroform.get("SigFlags") == label["sigFlags"], "/SigFlags differs")
    if "xfa" in label:
        xfa = acroform.get("XFA")
        if claim(isinstance(xfa, list), "no /XFA array"):
            parts = {text(xfa[i]): document.objects[int(xfa[i + 1])][1] for i in range(0, len(xfa), 2)}
            template = parts.get("template", b"")
            ET.fromstring(template)
            dynamic = b'layout="tb"' in template or b"<occur" in template
            claim(dynamic == (label["xfa"]["kind"] == "dynamic"), "the template is %s" % ("dynamic" if dynamic else "static"))
            claim((catalog.get("NeedsRendering") is True) == (label["xfa"]["kind"] == "dynamic"), "/NeedsRendering differs")
            data = ET.fromstring(parts.get("datasets", b"<x/>"))
            for path_name, binding in label["xfa"].get("bindings", {}).items():
                leaf = path_name.split(".")[-1].split("[")[0]
                found = [e.text for e in data.iter() if e.tag == leaf]
                claim(found == [binding["datasets"]], "the dataset's %s is %s" % (leaf, found))
                claim(_value_of(fields[path_name]) in (binding["acroform"],) or
                      (binding["acroform"] == "Off" and _value_of(fields[path_name]) in (None, "Off")),
                      "the AcroForm's %s differs" % path_name)


# -- the exchange files ------------------------------------------------------------------------

def read_fdf(data):
    if not data.startswith(b"%FDF-"):
        raise ValueError("no %FDF header")
    match = re.search(rb"1 0 obj\n(.*?)\nendobj\ntrailer", data, re.S)
    if match is None:
        raise ValueError("no catalog object and trailer")
    out = {}
    for entry in parse(match.group(1))["FDF"]["Fields"]:
        value = entry.get("V")
        out[text(entry["T"])] = (str(value) if isinstance(value, Name) else
                                 [text(v) for v in value] if isinstance(value, list) else text(value))
    return out


def read_xfdf(data):
    root = ET.fromstring(data)
    ns = "{http://ns.adobe.com/xfdf/}"
    out = {}
    for field in root.iter(ns + "field"):
        values = [v.text or "" for v in field.findall(ns + "value")]
        out[field.get("name")] = values if len(values) > 1 else (values[0] if values else "")
    return out


def read_xml(data):
    root = ET.fromstring(data)
    original = "{http://ns.adobe.com/xfdf-transition/}original"
    return {child.get(original, child.tag): child.text or "" for child in root}


def read_delimited(data, delimiter):
    rows = list(csv.reader(io.StringIO(data.decode("utf-8"), newline=""), delimiter=delimiter))
    if len(rows) != 2 or len(rows[0]) != len(rows[1]):
        raise ValueError("expected a header and one row of the same length, found %s" % [len(r) for r in rows])
    return dict(zip(rows[0], rows[1]))


READERS = {"fdf": read_fdf, "xfdf": read_xfdf, "xml": read_xml,
           "csv": lambda d: read_delimited(d, ","), "tsv": lambda d: read_delimited(d, "\t")}


def _normal(value):
    return value.replace("\r\n", "\r") if isinstance(value, str) else value


def check_exchange(files, label, problems):
    for path, expected in label.get("exchange", {}).items():
        if path not in files:
            problems.append("FAULT     %s -- the exchange file is missing" % path)
            continue
        try:
            found = READERS[path.rsplit(".", 1)[1]](files[path])
        except (ValueError, ET.ParseError, KeyError) as error:
            problems.append("FAULT     %s -- unreadable: %s" % (path, error))
            continue
        found = {k: _normal(v) for k, v in found.items()}
        expected = {k: _normal(v) for k, v in expected.items()}
        if found != expected:
            wrong = sorted(k for k in set(found) | set(expected) if found.get(k) != expected.get(k))
            problems.append("FAULT     %s -- differs from its label in %s" % (path, wrong[:5]))


def check_bad_exchange(files, label, problems):
    for path, entry in label["files"].items():
        data = files.get(path)
        if data is None:
            problems.append("FAULT     %s -- the bad exchange file is missing" % path)
            continue
        if "document type" in entry["fault"]:
            ok = b"<!DOCTYPE" in data and b"SYSTEM" in data and label["probe"].encode() in data
        else:
            try:
                READERS[path.rsplit(".", 1)[1]](data)
                ok = False
            except (ValueError, ET.ParseError, KeyError, IndexError):
                ok = True
        if not ok:
            problems.append("FAULT     %s -- does not carry its fault (%s)" % (path, entry["fault"]))


def check(files):
    problems = []
    labels = sorted(k for k in files if k.startswith("labels/forms-"))
    if not labels:
        return ["FAULT     labels/forms-*.json -- none: Stage 9's fixtures are missing"]
    for path in labels:
        label = json.loads(files[path].decode("utf-8"))
        if path == "labels/forms-exchange-bad.json":
            check_bad_exchange(files, label, problems)
            continue
        if label["file"] not in files:
            problems.append("FAULT     %s -- the fixture is missing" % label["file"])
            continue
        check_fixture(label["file"], files[label["file"]], label, problems)
        check_exchange(files, label, problems)
    return problems
