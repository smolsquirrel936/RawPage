#!/usr/bin/env python3
"""Generates Stage 9's corpus -- the form fixtures in `forms/`, their GROUND TRUTH in `labels/forms-*.json`, and
the form-data files in `exchange/forms-*` (`Stage9-Forms-Plan.md` section 5.2, decision D9-38).

WHAT THESE FILES ARE FOR. Stage 9 reads a form, fills it, runs its scripts, moves its data in and out, and makes
new ones. Each fixture carries one thing that can go wrong -- a value inherited from a parent, a calculation order
that disagrees with the dependencies, a script that reaches for the network, a tab order that is not the row
order -- and its label says what the right answer is.

A LABEL IS WRITTEN BY THE CODE THAT BUILT THE FIELD, never read back from the file: a field's record holds the
name, type, flags and value the generator gave it, the rectangle it placed, and the text it drew. Three judges
hold the labels to the bytes, and none of them is RawPage: `corpus/formscheck.py` (the corpus gate, stdlib only),
`tests/gates/check-forms-pypdf.py` (pypdf, an independent reader), and `qpdf --check`. A calculation's expected
results are computed HERE by the rule the label names -- `/CO` order, each field once (D9-18) -- with arithmetic
that is not RawPage's.

WHAT IS OUR READING RATHER THAN A FILE ACROBAT WROTE. No form here was made by Acrobat: Acrobat on this machine has
no Pro tools (Stage 8's rig). Where a fixture is "in Acrobat's shape" the shape is our reading of Adobe's
documents and of files seen in the wild, and its `PROVENANCE.md` row says so -- in particular the barcode field's
`/PMD` keys, simplified field notation's `BVCALC` comment, the manual tab order (`/Tabs` absent, `/Annots` in the
chosen order), and the XML export's `xfdf:original` attribute. The task that builds each reader corrects its
fixture against Acrobat where a walk can (`Stage9-Forms-Testing-Guide.md` M-05, M-08, M-09, M-12).

DETERMINISM. No clock, no `random`, no `zlib.compress`, no set iteration; every list is in the order written.

    python corpus/make-forms.py              # write every file this generator owns
    python corpus/make-corpus.py --verify    # prove they regenerate byte-identically
"""

import csv
import importlib.util
import io
import json
import pathlib
import re
import sys

ROOT = pathlib.Path(__file__).resolve().parent
sys.path.insert(0, str(ROOT))

import pdfbuild as pb                                                 # noqa: E402


def _load(filename):
    spec = importlib.util.spec_from_file_location(
        "_forms_" + filename.replace("-", "_").replace(".py", ""), ROOT / filename)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


_TEXT = _load("make-text.py")
width = _TEXT.width

GENERATOR = "corpus/make-forms.py"
A4 = pb.A4
FILES = {}

# The field flags of ISO 32000-1 tables 221, 226, 228 and 230, by the names the labels use.
FF = {"ReadOnly": 1, "Required": 2, "NoExport": 4,
      "Multiline": 1 << 12, "Password": 1 << 13, "NoToggleToOff": 1 << 14, "Radio": 1 << 15,
      "Pushbutton": 1 << 16, "Combo": 1 << 17, "Edit": 1 << 18, "Sort": 1 << 19, "FileSelect": 1 << 20,
      "MultiSelect": 1 << 21, "DoNotSpellCheck": 1 << 22, "DoNotScroll": 1 << 23, "Comb": 1 << 24,
      "RadiosInUnison": 1 << 25, "RichText": 1 << 25, "CommitOnSelChange": 1 << 26}

# ZapfDingbats characters of the six check styles (ISO 32000-1 table 189's /CA, Acrobat's six).
CHECK_STYLES = [("check", "4"), ("circle", "l"), ("cross", "8"), ("diamond", "u"), ("square", "n"), ("star", "H")]


def generator(name):
    def register(function):
        FILES[name] = function
        return function
    return register


def label_name(fixture):
    """`every-type.pdf` -> `labels/forms-every-type.json`."""
    return "labels/forms-" + fixture.replace(".pdf", ".json")


def text_string(value):
    """ASCII as a literal, anything else as UTF-16BE with its byte-order mark -- what Acrobat writes."""
    try:
        return pb.literal(value.encode("ascii"))
    except UnicodeEncodeError:
        return pb.utf16(value)


def js(script):
    return pb.dictionary([(b"/S", b"/JavaScript"), (b"/JS", pb.literal(script.encode("ascii")))])


def js_number(value):
    """A number as JavaScript's `String(number)` writes it, for the values this corpus computes: an integral double
    with no fraction, anything else by the shortest round trip (Python's repr is that too). No exponents arise."""
    if value == int(value) and abs(value) < 1e21:
        return str(int(value))
    text = repr(value)
    if "e" in text:
        raise ValueError("an exponent would differ from JavaScript's: %r" % value)
    return text


def to_fixed(value, decimals):
    """`Number.prototype.toFixed` for the values here: the exact binary value rounded, which `%.Nf` does too; an
    exact tie (where the two rules differ) is refused, so a label can never hold Python's answer for JavaScript's."""
    text = "%.*f" % (decimals, value)
    scaled = value * (10 ** decimals)
    if scaled - int(scaled) == 0.5:
        raise ValueError("an exact tie, where toFixed and %%f disagree: %r" % value)
    return text


def af_number(value, decimals, sep_style=0, currency="", prepend=True):
    """AFNumber_Format's display for a non-negative number, by Adobe's *JavaScript for Acrobat API Reference*: digit
    grouping by `sepStyle` (0 `1,234.56`, 1 `1234.56`, 2 `1.234,56`, 3 `1234,56`), the currency before or after."""
    fixed = to_fixed(value, decimals)
    whole, _, fraction = fixed.partition(".")
    if sep_style in (0, 2):
        groups = []
        while len(whole) > 3:
            groups.insert(0, whole[-3:])
            whole = whole[:-3]
        groups.insert(0, whole)
        whole = ("," if sep_style == 0 else ".").join(groups)
    point = "." if sep_style in (0, 1) else ","
    number = whole + (point + fraction if decimals else "")
    return currency + number if prepend else number + currency


# ---------------------------------------------------------------------------------------------
# The form builder
# ---------------------------------------------------------------------------------------------

class Node:
    """A non-terminal field: a name segment, and whatever its kids inherit (`/FT`, `/Ff`, `/DA`, `/V`)."""

    def __init__(self, form, partial, parent=None, pairs=(), inherit=None):
        self.form = form
        self.number = form.pdf.reserve()
        self.partial = partial
        self.parent = parent
        self.full = partial if parent is None else parent.full + "." + partial
        self.pairs = list(pairs)
        self.inherit = dict(inherit or {})
        self.kids = []
        (parent.kids if parent is not None else form.top).append(self.number)
        form.nodes.append(self)

    def inherited(self, key):
        node = self
        while node is not None:
            if key in node.inherit:
                return node.inherit[key]
            node = node.parent
        return None


class Form:
    """One fixture's form: its pages, its fields in creation order, and the record of each for the label."""

    def __init__(self, title, pages=1, media=A4, need_appearances=False):
        self.pdf = pb.Pdf()
        self.title = title
        self.media = media
        self.need_appearances = need_appearances
        pdf = self.pdf
        self.helv = pb.base14(pdf, "Helvetica")
        self.bold = pb.base14(pdf, "Helvetica-Bold")
        self.zapf = pdf.add(pb.dictionary([(b"/Type", b"/Font"), (b"/Subtype", b"/Type1"),
                                           (b"/BaseFont", b"/ZapfDingbats")]))
        self.dr = pb.dictionary([(b"/Font", pb.dictionary([(b"/Helv", pb.ref(self.helv)),
                                                           (b"/ZaDb", pb.ref(self.zapf))]))])
        self.page_numbers = [pdf.reserve() for _ in range(pages)]
        self.pages_number = pdf.reserve()
        self.annots = [[] for _ in range(pages)]
        self.content = [[] for _ in range(pages)]
        self.tabs = [None] * pages
        self.page_extra = [[] for _ in range(pages)]
        self.top = []
        self.nodes = []
        self.fields = []
        self.by_name = {}
        self.co = None
        self.root_extra = []
        self.acroform_extra = []
        self.annots_order = None

    # -- drawing --------------------------------------------------------------------------------

    def caption(self, page, x, y, text, size=9, bold=False):
        self.content[page].append(pb.show_text(x, y, size, text, b"/F2" if bold else b"/F1"))

    def draw(self, page, operators):
        self.content[page].append(operators)

    def xobject(self, w, h, body):
        data, filter_name = pb.flate(body)
        return self.pdf.add_stream([
            (b"/Type", b"/XObject"), (b"/Subtype", b"/Form"), (b"/BBox", pb.rect(0, 0, w, h)),
            (b"/Resources", self.dr), (b"/Filter", filter_name)], data)

    @staticmethod
    def frame(w, h):
        return b"0.94 g 0 0 %s %s re f 0.3 G 0.5 w 0.25 0.25 %s %s re S\n" % (
            pb.num(w), pb.num(h), pb.num(w - 0.5), pb.num(h - 0.5))

    def text_body(self, w, h, text, size=10, quad=0, multiline=False, comb=None, colour=b"0 g"):
        """A text field's normal appearance: the frame, then the text in Helvetica inside `/Tx BMC ... EMC`, placed
        by the field's quadding. Returns (operators, the lines drawn) -- the lines are the label's display text."""
        body = bytearray(self.frame(w, h))
        drawn = []
        if text:
            body += b"/Tx BMC q 1 1 %s %s re W n BT /Helv %s Tf %s\n" % (pb.num(w - 2), pb.num(h - 2), pb.num(size),
                                                                          colour)
            if comb:
                cell = w / comb
                for index, character in enumerate(text):
                    x = cell * index + (cell - width(character, size)) / 2
                    body += b"1 0 0 1 %s %s Tm %s Tj\n" % (pb.num(x), pb.num(h / 2 - size * 0.36),
                                                          pb.literal(character.encode("ascii")))
                drawn = [text]
            else:
                lines = text.split("\r") if multiline else [text]
                for index, line in enumerate(lines):
                    measured = width(line, size)
                    x = 2 if quad == 0 else ((w - measured) / 2 if quad == 1 else w - 2 - measured)
                    y = (h - 2 - size * (index + 1) * 1.15) if multiline else (h / 2 - size * 0.36)
                    body += b"1 0 0 1 %s %s Tm %s Tj\n" % (pb.num(x), pb.num(y), pb.literal(line.encode("ascii")))
                drawn = lines
            body += b"ET Q EMC\n"
        return bytes(body), drawn

    # -- fields ---------------------------------------------------------------------------------

    def _terminal(self, partial, ft, widgets, field_pairs, record, parent=None, aa=None, own_ft=True):
        """A terminal field. One widget: merged into the field's dictionary, as Acrobat writes most fields. More
        than one: a field dictionary with `/Kids` widgets, each naming it as `/Parent`."""
        pdf = self.pdf
        number = pdf.reserve()
        full = partial if parent is None else parent.full + "." + partial
        (parent.kids if parent is not None else self.top).append(number)
        pairs = []
        if own_ft and ft is not None:
            pairs.append((b"/FT", ft))
        if parent is not None:
            pairs.append((b"/Parent", pb.ref(parent.number)))
        if partial is not None:
            pairs.append((b"/T", text_string(partial)))
        pairs += field_pairs
        field_aa = {k: v for k, v in (aa or {}).items() if k in ("K", "F", "V", "C")}
        widget_aa = {k: v for k, v in (aa or {}).items() if k not in ("K", "F", "V", "C")}
        record_widgets = []

        def widget_pairs(spec):
            page = spec["page"]
            x0, y0, x1, y1 = spec["rect"]
            out = [(b"/Type", b"/Annot"), (b"/Subtype", b"/Widget"), (b"/Rect", pb.rect(x0, y0, x1, y1)),
                   (b"/F", pb.num(spec.get("flags", 4))), (b"/P", pb.ref(self.page_numbers[page]))]
            out += spec.get("pairs", [])
            if spec.get("ap") is not None:
                out.append((b"/AP", spec["ap"]))
            if spec.get("as") is not None:
                out.append((b"/AS", spec["as"]))
            if spec.get("a") is not None:
                out.append((b"/A", spec["a"]))
            return out

        def aa_dict(table):
            return pb.dictionary([(b"/" + k.encode("ascii"), v if isinstance(v, bytes) else js(v))
                                  for k, v in table.items()])

        if len(widgets) == 1:
            spec = widgets[0]
            body = widget_pairs(spec) + pairs
            both = dict(field_aa)
            both.update(widget_aa)
            if both:
                body.append((b"/AA", aa_dict(both)))
            pdf.set(number, pb.dictionary(body))
            self.annots[spec["page"]].append(number)
            record_widgets.append(self._widget_record(spec, number))
        else:
            kids = []
            for spec in widgets:
                kid = pdf.reserve()
                body = widget_pairs(spec) + [(b"/Parent", pb.ref(number))]
                if widget_aa:
                    body.append((b"/AA", aa_dict(widget_aa)))
                pdf.set(kid, pb.dictionary(body))
                kids.append(kid)
                self.annots[spec["page"]].append(kid)
                record_widgets.append(self._widget_record(spec, kid))
            if field_aa:
                pairs.append((b"/AA", aa_dict(field_aa)))
            pairs.append((b"/Kids", pb.array([pb.ref(k) for k in kids])))
            pdf.set(number, pb.dictionary(pairs))
        record = dict(record)
        record["name"] = full
        record["object"] = number
        record["widgets"] = record_widgets
        record["actions"] = {k: (v if isinstance(v, str) else "(an action)") for k, v in (aa or {}).items()}
        self.fields.append(record)
        self.by_name[full] = record
        return record

    @staticmethod
    def _widget_record(spec, number):
        out = {"page": spec["page"], "rect": [round(v, 3) for v in spec["rect"]], "object": number,
               "appearance": spec.get("ap") is not None}
        if spec.get("as") is not None:
            out["state"] = spec["as"].decode("ascii")[1:]
        if spec.get("states"):
            out["states"] = spec["states"]
        if spec.get("flags", 4) != 4:
            out["annotationFlags"] = spec["flags"]
        return out

    def text(self, partial, page, rect, value="", flags=0, size=10, quad=0, max_len=None, default=None,
             parent=None, aa=None, appearance=True, tooltip=None, display=None, extra=(), da=None,
             own_ft=True, rv=None, colour=b"0 g"):
        x0, y0, x1, y1 = rect
        w, h = x1 - x0, y1 - y0
        effective = flags | ((parent.inherited("Ff") or 0) if parent is not None else 0)
        multiline = bool(effective & FF["Multiline"])
        comb = max_len if (effective & FF["Comb"]) else None
        shown = display if display is not None else ("" if effective & FF["Password"] else value)
        body, drawn = self.text_body(w, h, shown, size=size if size else 10, quad=quad, multiline=multiline, comb=comb,
                                     colour=colour)
        ap = pb.dictionary([(b"/N", pb.ref(self.xobject(w, h, body)))]) if appearance else None
        pairs = []
        if flags:
            pairs.append((b"/Ff", pb.num(flags)))
        if value:
            pairs.append((b"/V", text_string(value)))
        if default is not None:
            pairs.append((b"/DV", text_string(default)))
        if max_len is not None:
            pairs.append((b"/MaxLen", pb.num(max_len)))
        if quad:
            pairs.append((b"/Q", pb.num(quad)))
        if da is not False:
            pairs.append((b"/DA", pb.literal(da if da is not None else b"/Helv %s Tf 0 g" % pb.num(size))))
        if tooltip:
            pairs.append((b"/TU", text_string(tooltip)))
        if rv is not None:
            pairs.append((b"/RV", pb.literal(rv.encode("ascii"))))
        pairs += list(extra)
        record = {"type": "text", "ft": "Tx", "flags": effective, "value": value, "default": default,
                  "display": drawn if appearance else None, "maxLen": max_len, "quadding": quad}
        if tooltip:
            record["tooltip"] = tooltip
        widget = {"page": page, "rect": rect, "ap": ap,
                  "pairs": [(b"/MK", pb.dictionary([(b"/BC", pb.array([b"0.3"])), (b"/BG", pb.array([b"0.94"]))]))]}
        return self._terminal(partial, b"/Tx", [widget], pairs, record, parent=parent, aa=aa, own_ft=own_ft)

    def checkbox(self, partial, page, rect, on=False, style="check", export="Yes", flags=0, parent=None, aa=None,
                 appearance=True, tooltip=None):
        x0, y0, x1, y1 = rect
        w, h = x1 - x0, y1 - y0
        character = dict(CHECK_STYLES)[style]
        state = pb.name(export)
        ap = None
        if appearance:
            box = b"0.94 g 0 0 %s %s re f 0 G 0.7 w 0.35 0.35 %s %s re S\n" % (
                pb.num(w), pb.num(h), pb.num(w - 0.7), pb.num(h - 0.7))
            mark = box + b"BT /ZaDb %s Tf 0 g 1 0 0 1 %s %s Tm (%s) Tj ET\n" % (
                pb.num(h * 0.75), pb.num(w * 0.2), pb.num(h * 0.2), character.encode("ascii"))
            ap = pb.dictionary([(b"/N", pb.dictionary([(state, pb.ref(self.xobject(w, h, mark))),
                                                       (b"/Off", pb.ref(self.xobject(w, h, box)))]))])
        pairs = [(b"/V", state if on else b"/Off"), (b"/DA", pb.literal(b"/ZaDb 0 Tf 0 g"))]
        if flags:
            pairs.append((b"/Ff", pb.num(flags)))
        if tooltip:
            pairs.append((b"/TU", text_string(tooltip)))
        record = {"type": "checkbox", "ft": "Btn", "flags": flags, "value": export if on else "Off", "default": None,
                  "style": style, "export": export, "display": None}
        widget = {"page": page, "rect": rect, "ap": ap, "as": state if on else b"/Off", "states": [export, "Off"],
                  "pairs": [(b"/MK", pb.dictionary([(b"/CA", pb.literal(character.encode("ascii"))),
                                                    (b"/BC", pb.array([b"0"])), (b"/BG", pb.array([b"0.94"]))]))]}
        return self._terminal(partial, b"/Btn", [widget], pairs, record, parent=parent, aa=aa)

    def radio(self, partial, buttons, value=None, flags=0, parent=None, appearance=True):
        """`buttons` is [(page, rect, export)]: one widget each, the group's value naming one state."""
        widgets = []
        for page, rect, export in buttons:
            x0, y0, x1, y1 = rect
            w, h = x1 - x0, y1 - y0
            ap = None
            if appearance:
                ring = b"0.94 g 0 0 %s %s re f 0 G 0.7 w 0.35 0.35 %s %s re S\n" % (
                    pb.num(w), pb.num(h), pb.num(w - 0.7), pb.num(h - 0.7))
                dot = ring + b"BT /ZaDb %s Tf 0 g 1 0 0 1 %s %s Tm (l) Tj ET\n" % (
                    pb.num(h * 0.6), pb.num(w * 0.25), pb.num(h * 0.27))
                ap = pb.dictionary([(b"/N", pb.dictionary([(pb.name(export), pb.ref(self.xobject(w, h, dot))),
                                                           (b"/Off", pb.ref(self.xobject(w, h, ring)))]))])
            widgets.append({"page": page, "rect": rect, "ap": ap,
                            "as": pb.name(export) if export == value else b"/Off", "states": [export, "Off"],
                            "pairs": [(b"/MK", pb.dictionary([(b"/CA", pb.literal(b"l"))]))]})
        pairs = [(b"/Ff", pb.num(FF["Radio"] | flags)), (b"/V", pb.name(value) if value else b"/Off")]
        record = {"type": "radio", "ft": "Btn", "flags": FF["Radio"] | flags, "value": value or "Off", "default": None,
                  "exports": [b[2] for b in buttons], "display": None}
        return self._terminal(partial, b"/Btn", widgets, pairs, record, parent=parent)

    def button(self, partial, page, rect, caption, action=None, aa=None, layout=0, icon=False, down=False,
               parent=None):
        x0, y0, x1, y1 = rect
        w, h = x1 - x0, y1 - y0
        body = bytearray(b"0.25 0.4 0.75 rg 0 0 %s %s re f\n" % (pb.num(w), pb.num(h)))
        icon_number = None
        if icon:
            icon_number = self.xobject(12, 12, b"1 0.8 0 rg 0 0 12 12 re f\n")
        if layout != 1:
            body += b"BT /Helv 10 Tf 1 g 1 0 0 1 %s %s Tm %s Tj ET\n" % (
                pb.num((w - width(caption, 10)) / 2), pb.num(h / 2 - 3.6 if layout != 2 else 3),
                pb.literal(caption.encode("ascii")))
        if icon:
            body += b"1 0.8 0 rg %s %s 12 12 re f\n" % (pb.num(w / 2 - 6), pb.num(h - 14 if layout == 2 else h / 2 - 6))
        normal = self.xobject(w, h, bytes(body))
        ap_pairs = [(b"/N", pb.ref(normal))]
        if down:
            ap_pairs.append((b"/D", pb.ref(self.xobject(w, h, b"0.15 0.25 0.5 rg 0 0 %s %s re f\n" % (pb.num(w), pb.num(h))))))
        mk = [(b"/BG", pb.array([b"0.25", b"0.4", b"0.75"])), (b"/CA", pb.literal(caption.encode("ascii")))]
        if icon_number is not None:
            mk.append((b"/I", pb.ref(icon_number)))
        if layout:
            mk.append((b"/TP", pb.num(layout)))
        pairs = [(b"/Ff", pb.num(FF["Pushbutton"])), (b"/DA", pb.literal(b"/Helv 10 Tf 1 g"))]
        record = {"type": "pushbutton", "ft": "Btn", "flags": FF["Pushbutton"], "value": None, "default": None,
                  "caption": caption, "layout": layout, "display": None}
        widget = {"page": page, "rect": rect, "ap": pb.dictionary(ap_pairs), "a": action,
                  "pairs": [(b"/MK", pb.dictionary(mk)), (b"/H", b"/P" if down else b"/I")]}
        out = self._terminal(partial, b"/Btn", [widget], pairs, record, parent=parent, aa=aa)
        if action is not None:
            out["actions"]["A"] = "(an action)"
        return out

    def choice(self, partial, page, rect, options, value, flags=0, appearance=True, parent=None, aa=None,
               tooltip=None):
        """A combo box (`Combo` in `flags`) or a list box. `options` is [display] or [(export, display)]; a
        multi-select list's `value` is a list, and `/I` holds the chosen indices."""
        x0, y0, x1, y1 = rect
        w, h = x1 - x0, y1 - y0
        exports = [o[0] if isinstance(o, tuple) else o for o in options]
        displays = [o[1] if isinstance(o, tuple) else o for o in options]
        combo = bool(flags & FF["Combo"])
        chosen = value if isinstance(value, list) else ([value] if value else [])
        ap = None
        drawn = None
        if appearance:
            body = bytearray(self.frame(w, h))
            if combo:
                shown = displays[exports.index(value)] if value in exports else (value or "")
                if shown:
                    body += b"/Tx BMC BT /Helv 10 Tf 0 g 1 0 0 1 2 %s Tm %s Tj ET EMC\n" % (
                        pb.num(h / 2 - 3.6), pb.literal(shown.encode("ascii")))
                drawn = [shown] if shown else []
            else:
                body += b"/Tx BMC\n"
                drawn = []
                for index, display in enumerate(displays):
                    top = h - 2 - 13 * index
                    if top - 13 < 0:
                        break
                    if exports[index] in chosen:
                        body += b"0.6 0.75 0.95 rg 1 %s %s 13 re f\n" % (pb.num(top - 13), pb.num(w - 2))
                    body += b"BT /Helv 10 Tf 0 g 1 0 0 1 3 %s Tm %s Tj ET\n" % (
                        pb.num(top - 10), pb.literal(display.encode("ascii")))
                    drawn.append(display)
                body += b"EMC\n"
            ap = pb.dictionary([(b"/N", pb.ref(self.xobject(w, h, bytes(body))))])
        opt = pb.array([pb.array([text_string(e), text_string(d)]) if isinstance(o, tuple) else text_string(o)
                        for o, e, d in zip(options, exports, displays)])
        pairs = [(b"/Ff", pb.num(flags))] if flags else []
        pairs.append((b"/Opt", opt))
        if isinstance(value, list):
            pairs.append((b"/V", pb.array([text_string(v) for v in value])))
            pairs.append((b"/I", pb.array([pb.num(exports.index(v)) for v in value])))
        elif value:
            pairs.append((b"/V", text_string(value)))
        pairs.append((b"/DA", pb.literal(b"/Helv 10 Tf 0 g")))
        if tooltip:
            pairs.append((b"/TU", text_string(tooltip)))
        record = {"type": "combo" if combo else "list", "ft": "Ch", "flags": flags, "value": value, "default": None,
                  "options": [[e, d] for e, d in zip(exports, displays)], "display": drawn}
        widget = {"page": page, "rect": rect, "ap": ap,
                  "pairs": [(b"/MK", pb.dictionary([(b"/BC", pb.array([b"0.3"])), (b"/BG", pb.array([b"0.94"]))]))]}
        return self._terminal(partial, b"/Ch", [widget], pairs, record, parent=parent, aa=aa)

    def signature(self, partial, page, rect, lock=None, parent=None):
        x0, y0, x1, y1 = rect
        w, h = x1 - x0, y1 - y0
        ap = pb.dictionary([(b"/N", pb.ref(self.xobject(w, h, self.frame(w, h))))])
        pairs = []
        if lock is not None:
            pairs.append((b"/Lock", lock))
        record = {"type": "signature", "ft": "Sig", "flags": 0, "value": None, "default": None, "display": None}
        return self._terminal(partial, b"/Sig", [{"page": page, "rect": rect, "ap": ap}], pairs, record,
                              parent=parent)

    # -- the document ---------------------------------------------------------------------------

    def set_co(self, names):
        self.co = list(names)

    def build(self, name, **top):
        pdf = self.pdf
        for node in self.nodes:
            pairs = [(b"/T", text_string(node.partial))]
            if node.parent is not None:
                pairs.append((b"/Parent", pb.ref(node.parent.number)))
            pairs += node.pairs
            pairs.append((b"/Kids", pb.array([pb.ref(k) for k in node.kids])))
            pdf.set(node.number, pb.dictionary(pairs))
        resources = pb.dictionary([(b"/Font", pb.dictionary([(b"/F1", pb.ref(self.helv)),
                                                             (b"/F2", pb.ref(self.bold))]))])
        for index, number in enumerate(self.page_numbers):
            stream = pb.content_stream(pdf, b"\n".join(self.content[index]) + b"\n")
            pairs = [(b"/Type", b"/Page"), (b"/Parent", pb.ref(self.pages_number)),
                     (b"/MediaBox", pb.rect(0, 0, self.media[0], self.media[1])),
                     (b"/Resources", resources), (b"/Contents", pb.ref(stream))]
            order = self.annots[index]
            if self.annots_order is not None and self.annots_order[index] is not None:
                order = [order[i] for i in self.annots_order[index]]
                self.annots[index] = order
            if order:
                pairs.append((b"/Annots", pb.array([pb.ref(n) for n in order])))
            if self.tabs[index] is not None:
                pairs.append((b"/Tabs", b"/" + self.tabs[index].encode("ascii")))
            pairs += self.page_extra[index]
            pdf.set(number, pb.dictionary(pairs))
        pdf.set(self.pages_number, pb.dictionary([
            (b"/Type", b"/Pages"), (b"/Kids", pb.array([pb.ref(n) for n in self.page_numbers])),
            (b"/Count", pb.num(len(self.page_numbers)))]))
        acroform = [(b"/Fields", pb.array([pb.ref(n) for n in self.top])), (b"/DR", self.dr),
                    (b"/DA", pb.literal(b"/Helv 0 Tf 0 g"))]
        if self.need_appearances:
            acroform.append((b"/NeedAppearances", b"true"))
        if self.co is not None:
            acroform.append((b"/CO", pb.array([pb.ref(self.by_name[n]["object"]) for n in self.co])))
        acroform += self.acroform_extra
        catalog = pdf.add(pb.dictionary([(b"/Type", b"/Catalog"), (b"/Pages", pb.ref(self.pages_number)),
                                         (b"/AcroForm", pb.dictionary(acroform))] + self.root_extra))
        data = pdf.serialize(catalog, pb.info_object(pdf, "RawPage corpus: " + self.title))
        file_id = re.search(rb"/ID \[ <([0-9A-F]+)>", data).group(1).decode("ascii")
        label = {"file": "forms/" + name, "generator": GENERATOR, "units": "PDF points, page space",
                 "pages": len(self.page_numbers), "id": file_id, "needAppearances": self.need_appearances,
                 "co": self.co, "tabs": self.tabs,
                 "annotsOrder": [[self._name_of(n) for n in page] for page in self.annots]}
        label.update(top)
        label["fields"] = self.fields
        return data, label

    def _name_of(self, widget_number):
        for record in self.fields:
            for widget in record["widgets"]:
                if widget["object"] == widget_number:
                    return record["name"]
        return None


def captioned(form, page, x, y, text):
    form.caption(page, x, y + 5, text)


# ---------------------------------------------------------------------------------------------
# forms/every-type.pdf
# ---------------------------------------------------------------------------------------------

@generator("every-type.pdf")
def every_type():
    """Every field type and every option flag of `Features.md` section 6.3, one field each, each with an
    appearance -- the fixture a reader, a writer and every data format is held to."""
    form = Form("every field type")
    rows = iter(range(800, 40, -24))

    def at(label, w=200, h=18, x=170):
        y = next(rows)
        captioned(form, 0, 40, y, label)
        return (x, y + 18 - h, x + w, y + 18)

    form.text("name", 0, at("text"), "Ada Lovelace", tooltip="Your full name")
    form.text("notes", 0, at("multiline", 260, 40), "line one\rline two", flags=FF["Multiline"])
    next(rows)
    form.text("secret", 0, at("password"), "", flags=FF["Password"])
    form.text("comb", 0, at("comb, 8 cells", 160), "AB12CD34", flags=FF["Comb"] | FF["DoNotScroll"], max_len=8)
    form.text("upload", 0, at("file select"), "", flags=FF["FileSelect"])
    form.text("nospell", 0, at("no spell check, no scroll"), "as typed",
              flags=FF["DoNotSpellCheck"] | FF["DoNotScroll"])
    form.text("rich", 0, at("rich text"), "plain and bold", flags=FF["RichText"],
              rv='<body xmlns="http://www.w3.org/1999/xhtml"><p>plain and <b>bold</b></p></body>')
    form.text("required", 0, at("required"), "", flags=FF["Required"])
    form.text("readonly", 0, at("read-only"), "fixed", flags=FF["ReadOnly"])
    form.text("noexport", 0, at("not exported"), "internal", flags=FF["NoExport"])
    form.text("centred", 0, at("centred"), "middle", quad=1)
    form.text("right", 0, at("right-aligned"), "1,234.50", quad=2)
    form.text("maxlen", 0, at("at most 5 characters", 80), "12345", max_len=5)
    form.text("autosize", 0, at("auto-sized font"), "small", size=0, da=b"/Helv 0 Tf 0 g")
    form.text("phone number", 0, at("a name with a space"), "555-0100", default="555-0000")
    y = next(rows)
    captioned(form, 0, 40, y, "check boxes, six styles")
    for index, (style, _) in enumerate(CHECK_STYLES):
        form.checkbox("check-" + style, 0, (170 + index * 30, y, 186 + index * 30, y + 16), on=index % 2 == 0,
                      style=style)
    y = next(rows)
    captioned(form, 0, 40, y, "radio group")
    form.radio("choice", [(0, (170 + i * 30, y, 186 + i * 30, y + 16), e) for i, e in enumerate(("A", "B", "C"))],
               value="B", flags=FF["NoToggleToOff"])
    y = next(rows)
    captioned(form, 0, 40, y, "radio, in unison")
    form.radio("unison", [(0, (170, y, 186, y + 16), "same"), (0, (200, y, 216, y + 16), "same"),
                          (0, (230, y, 246, y + 16), "other")], value="same", flags=FF["RadiosInUnison"])
    form.choice("country", 0, at("combo box"), [("SC", "Scotland"), ("TW", "Taiwan"), ("IS", "Iceland")], "TW",
                flags=FF["Combo"] | FF["CommitOnSelChange"])
    form.choice("city", 0, at("editable combo"), ["Edinburgh", "Taipei"], "Reykjavik",
                flags=FF["Combo"] | FF["Edit"] | FF["Sort"])
    form.choice("fruit", 0, at("list box", 120, 40), ["apple", "pear", "plum"], "pear")
    next(rows)
    form.choice("tags", 0, at("multi-select list", 120, 40), ["render", "parse", "cache"], ["render", "cache"],
                flags=FF["MultiSelect"])
    next(rows)
    y = next(rows)
    captioned(form, 0, 40, y, "push buttons")
    form.button("label-only", 0, (170, y, 250, y + 20), "Label")
    form.button("icon-only", 0, (260, y, 300, y + 20), "Icon", layout=1, icon=True)
    form.button("icon-over", 0, (310, y - 10, 390, y + 20), "Both", layout=2, icon=True, down=True)
    next(rows)
    form.signature("sig", 0, at("signature", 200, 30))
    return form.build("every-type.pdf", exchange=_exchange_names("every-type"))


# ---------------------------------------------------------------------------------------------
# forms/hierarchy.pdf
# ---------------------------------------------------------------------------------------------

@generator("hierarchy.pdf")
def hierarchy():
    """Dotted names, inheritance, and one field drawn twice: a three-level name, a parent whose kids inherit
    `/FT`, `/DA` and `/Ff`, a field with two widgets on one page, and one with a widget on each of two pages."""
    form = Form("field hierarchy", pages=2)
    person = Node(form, "person")
    captioned(form, 0, 40, 780, "person.first, person.last")
    form.text("first", 0, (200, 780, 330, 798), "Grace", parent=person)
    form.text("last", 0, (340, 780, 470, 798), "Hopper", parent=person)
    address = Node(form, "address", pairs=[(b"/FT", b"/Tx"), (b"/Ff", pb.num(FF["Required"])),
                                           (b"/DA", pb.literal(b"/Helv 9 Tf 0 0 1 rg"))],
                   inherit={"FT": "Tx", "Ff": FF["Required"], "DA": "/Helv 9 Tf 0 0 1 rg"})
    captioned(form, 0, 40, 740, "address.* inherit /FT, /Ff, /DA")
    for index, (partial, value) in enumerate((("street", "1 Main St"), ("city", "Arlington"))):
        record = form.text(partial, 0, (200 + index * 140, 740, 330 + index * 140, 758), value, parent=address,
                           da=False, own_ft=False, size=9, colour=b"0 0 1 rg")
        record["inherited"] = ["FT", "Ff", "DA"]
        record["da"] = "/Helv 9 Tf 0 0 1 rg"
    a = Node(form, "a")
    b = Node(form, "b", parent=a)
    captioned(form, 0, 40, 700, "a.b.c, three levels")
    form.text("c", 0, (200, 700, 330, 718), "deep", parent=b)
    captioned(form, 0, 40, 660, "phone: two widgets, one value")
    phone = form._terminal("phone", b"/Tx", [
        {"page": 0, "rect": (200, 660, 330, 678),
         "ap": pb.dictionary([(b"/N", pb.ref(form.xobject(130, 18, form.text_body(130, 18, "555-0199")[0])))])},
        {"page": 0, "rect": (340, 660, 470, 678),
         "ap": pb.dictionary([(b"/N", pb.ref(form.xobject(130, 18, form.text_body(130, 18, "555-0199")[0])))])}],
        [(b"/V", pb.literal(b"555-0199")), (b"/DA", pb.literal(b"/Helv 10 Tf 0 g"))],
        {"type": "text", "ft": "Tx", "flags": 0, "value": "555-0199", "default": None, "display": ["555-0199"],
         "maxLen": None, "quadding": 0})
    phone["sharedValue"] = True
    captioned(form, 0, 40, 620, "total: one widget here, one on page 2")
    captioned(form, 1, 40, 780, "total, its second widget")
    form._terminal("total", b"/Tx", [
        {"page": 0, "rect": (200, 620, 330, 638),
         "ap": pb.dictionary([(b"/N", pb.ref(form.xobject(130, 18, form.text_body(130, 18, "42")[0])))])},
        {"page": 1, "rect": (200, 780, 330, 798),
         "ap": pb.dictionary([(b"/N", pb.ref(form.xobject(130, 18, form.text_body(130, 18, "42")[0])))])}],
        [(b"/V", pb.literal(b"42")), (b"/DA", pb.literal(b"/Helv 10 Tf 0 g"))],
        {"type": "text", "ft": "Tx", "flags": 0, "value": "42", "default": None, "display": ["42"],
         "maxLen": None, "quadding": 0})
    return form.build("hierarchy.pdf")


# ---------------------------------------------------------------------------------------------
# The invoice family -- calculations
# ---------------------------------------------------------------------------------------------

INVOICE_INPUTS = [
    {"qty1": "2", "price1": "12.5", "qty2": "1", "price2": "40", "qty3": "", "price3": ""},
    {"qty1": "1250", "price1": "10", "qty2": "", "price2": "", "qty3": "", "price3": ""},
    {"qty1": "3", "price1": "19.99", "qty2": "2", "price2": "5.25", "qty3": "7", "price3": "1.1"},
    {"qty1": "", "price1": "", "qty2": "", "price2": "", "qty3": "", "price3": ""},
    {"qty1": "10", "price1": "0.33", "qty2": "", "price2": "", "qty3": "", "price3": ""},
    {"qty1": "1", "price1": "999.99", "qty2": "1", "price2": "0.01", "qty3": "", "price3": ""},
    {"qty1": "4", "price1": "", "qty2": "", "price2": "8", "qty3": "6", "price3": "2.75"},
    {"qty1": "100", "price1": "100", "qty2": "100", "price2": "100", "qty3": "100", "price3": "100"},
    {"qty1": "9999", "price1": "1.23", "qty2": "", "price2": "", "qty3": "", "price3": ""},
    {"qty1": "5", "price1": "2.4", "qty2": "5", "price2": "2.6", "qty3": "", "price3": ""},
]

FMT_MONEY = 'AFNumber_Format(2, 0, 0, 0, "$", true);'
KEY_MONEY = 'AFNumber_Keystroke(2, 0, 0, 0, "$", true);'
FMT_QTY = 'AFNumber_Format(0, 0, 0, 0, "", true);'
KEY_QTY = 'AFNumber_Keystroke(0, 0, 0, 0, "", true);'
TAX_SCRIPT = 'var d = new Date();\nevent.value = this.getField("subtotal").value * taxRate(d);'
DOC_SCRIPT = 'function taxRate(d) { return d.getFullYear() >= 2026 ? 0.1 : 0.08; }'
SFN_TOTAL = ('/** BVCALC subtotal + tax EVCALC **/ event.value = AFMakeNumber(getField("subtotal").value) + '
             'AFMakeNumber(getField("tax").value)')


def _calc_specs(variant):
    """Each calculated field: (kind, the fields it reads). The cycle adds `total` to the subtotal's sum; the
    missing variant reads a `line4` the form does not have."""
    specs = {}
    for row in (1, 2, 3):
        specs["line%d" % row] = ("PRD", ["qty%d" % row, "price%d" % row])
    lines = ["line1", "line2", "line3"]
    if variant == "cycle":
        lines = lines + ["total"]
    if variant == "missing":
        lines = lines + ["line4"]
    specs["subtotal"] = ("SUM", lines)
    specs["tax"] = ("TAX", ["subtotal"])
    specs["total"] = ("SFN", ["subtotal", "tax"])
    return specs


def _number(text):
    """AFMakeNumber's reading of a field value: empty is 0 to the sums, a number otherwise."""
    return float(text) if text not in ("", None) else 0.0


def _evaluate(specs, values, order, present):
    out = dict(values)
    for name in order:
        kind, reads = specs[name]
        numbers = [_number(out.get(r, "")) for r in reads if r in present]
        if kind == "PRD":
            result = numbers[0] * numbers[1]
        elif kind == "SUM":
            # Left to right, one IEEE addition at a time, as JavaScript adds -- NOT `sum()`, which since Python 3.12
            # compensates its rounding and so computes what no reader does: 59.97 + 10.5 + 7.700000000000001 + 71.5 is
            # 149.67000000000002 in Acrobat and 149.67 to `sum()` (Stage 9 guide I-04, found by A-58 at T8).
            result = 0.0
            for number in numbers:
                result += number
        elif kind == "TAX":
            result = numbers[0] * 0.1
        else:
            result = numbers[0] + numbers[1]
        out[name] = js_number(result)
    return out


def _saved(values, name):
    return values.get(name, "")


def _dependency_order(specs):
    order, seen, cycle = [], {}, []

    def visit(name, path):
        if seen.get(name) == "done" or name not in specs:
            return
        if seen.get(name) == "open":
            start = path.index(name)
            for member in path[start:]:
                if member not in cycle:
                    cycle.append(member)
            return
        seen[name] = "open"
        for read in specs[name][1]:
            visit(read, path + [name])
        seen[name] = "done"
        order.append(name)
    for name in specs:
        visit(name, [])
    return order, cycle


def _display(name, value):
    if value in ("", None):
        return ""
    if name.startswith("qty"):
        return af_number(float(value), 0)
    return af_number(float(value), 2, currency="$")


def _invoice(file_name, title, variant="plain", co=None):
    form = Form(title)
    specs = _calc_specs(variant)
    form.root_extra.append((b"/Names", pb.dictionary([(b"/JavaScript", pb.dictionary([
        (b"/Names", pb.array([pb.literal(b"taxRate"), pb.ref(form.pdf.add(js(DOC_SCRIPT)))]))]))])))
    dependency_order, cycle = _dependency_order(specs)
    if co is None:
        co = dependency_order
    present = {"qty1", "qty2", "qty3", "price1", "price2", "price3", "line1", "line2", "line3", "subtotal", "tax",
               "total", "date", "discount"}
    saved = _evaluate(specs, INVOICE_INPUTS[0], [n for n in co if n in specs], present)
    form.caption(0, 40, 800, "INVOICE", size=14, bold=True)
    for column, (heading, x) in enumerate((("Quantity", 60), ("Price", 200), ("Line total", 340))):
        form.caption(0, x, 760, heading, bold=True)
    for row in (1, 2, 3):
        y = 740 - 26 * row
        validate = 'AFRange_Validate(true, 0, true, 10000);'
        form.text("qty%d" % row, 0, (60, y, 180, y + 18), saved["qty%d" % row],
                  display=_display("qty1", saved["qty%d" % row]), quad=2,
                  aa={"K": KEY_QTY, "F": FMT_QTY, "V": validate})
        form.text("price%d" % row, 0, (200, y, 320, y + 18), saved["price%d" % row],
                  display=_display("price", saved["price%d" % row]), quad=2, aa={"K": KEY_MONEY, "F": FMT_MONEY})
        prd = 'AFSimple_Calculate("PRD", new Array ("qty%d", "price%d"));' % (row, row)
        form.text("line%d" % row, 0, (340, y, 460, y + 18), saved["line%d" % row],
                  display=_display("line", saved["line%d" % row]), quad=2, flags=FF["ReadOnly"],
                  aa={"F": FMT_MONEY, "C": prd})
    sums = ", ".join('"%s"' % n for n in specs["subtotal"][1])
    for index, (name, script) in enumerate((("subtotal", 'AFSimple_Calculate("SUM", new Array (%s));' % sums),
                                            ("tax", TAX_SCRIPT), ("total", SFN_TOTAL))):
        y = 620 - 26 * index
        form.caption(0, 260, y + 5, name)
        form.text(name, 0, (340, y, 460, y + 18), _saved(saved, name), display=_display(name, _saved(saved, name)), quad=2,
                  flags=FF["ReadOnly"], aa={"F": FMT_MONEY, "C": script})
    form.caption(0, 40, 525, "date")
    form.text("date", 0, (100, 520, 220, 538), "2026-12-27",
              aa={"F": 'AFDate_FormatEx("yyyy-mm-dd");', "K": 'AFDate_KeystrokeEx("yyyy-mm-dd");'})
    form.caption(0, 240, 525, "discount")
    form.text("discount", 0, (300, 520, 380, 538), "0.05", display="5.0%",
              aa={"F": "AFPercent_Format(1, 0);", "K": "AFPercent_Keystroke(1, 0);"})
    form.set_co(co)

    # The expected answers: for each input set, applied to the SAVED state and run once in /CO order, each field
    # once (D9-18) -- with the missing field counted as empty, and a cycle's members each run once.
    expected = []
    for inputs in INVOICE_INPUTS:
        start = dict(saved)
        start.update(inputs)
        result = _evaluate(specs, start, [n for n in co if n in specs], present)
        expected.append({"inputs": inputs,
                         "values": {n: {"value": _saved(result, n), "display": _display(n, _saved(result, n))}
                                    for n in specs}})
    early = []
    position = {n: i for i, n in enumerate(co)}
    for name in co:
        for read in specs.get(name, ("", []))[1]:
            if read in position and position[read] > position[name] and read not in cycle:
                early.append([name, read])
    label = {"calculations": {
        "rule": "D9-18: each input set applied to the saved values, then every /CO field once, in /CO order",
        "taxRate": "0.1 for any clock in 2026 or later (the document-level taxRate)",
        "reads": {n: specs[n][1] for n in specs},
        "dependencyOrder": [n for n in dependency_order if n in specs],
        "co": co,
        "runsBeforeWhatItReads": early,
        "cycle": cycle,
        "missing": [r for n in specs for r in specs[n][1] if r not in present],
        "unlisted": [n for n in specs if n not in co],
        "inputSets": expected},
        "documentScripts": {"taxRate": DOC_SCRIPT}}
    if variant == "missing":
        label["calculations"]["missingRule"] = ("the missing field counts as empty and is reported (the plan's D9-18 "
                                                "as drafted); what Acrobat does is read at the guide's M-02")
    if label["calculations"]["unlisted"]:
        label["calculations"]["unlistedRule"] = ("a calculated field /CO does not list is NOT run by this label's "
                                                 "rule; what Acrobat does is read at the guide's M-02")
    if file_name == "invoice.pdf":
        label["exchange"] = _exchange_names("invoice")
    return form.build(file_name, **label)


@generator("invoice.pdf")
def invoice():
    return _invoice("invoice.pdf", "invoice")


@generator("invoice-cycle.pdf")
def invoice_cycle():
    return _invoice("invoice-cycle.pdf", "invoice with a calculation cycle", variant="cycle",
                    co=["line1", "line2", "line3", "subtotal", "tax", "total"])


@generator("invoice-badorder.pdf")
def invoice_badorder():
    return _invoice("invoice-badorder.pdf", "invoice whose /CO runs the total first",
                    co=["total", "subtotal", "tax", "line1", "line2", "line3"])


@generator("invoice-missing.pdf")
def invoice_missing():
    return _invoice("invoice-missing.pdf", "invoice whose subtotal reads a field it lacks", variant="missing")


@generator("invoice-unlisted.pdf")
def invoice_unlisted():
    return _invoice("invoice-unlisted.pdf", "invoice whose /CO omits the total",
                    co=["line1", "line2", "line3", "subtotal", "tax"])


# ---------------------------------------------------------------------------------------------
# forms/formats.pdf -- the guide's section 3.3 table, one field a row
# ---------------------------------------------------------------------------------------------

# Each row: (field, the actions it carries, the value in, the expected answer) -- the rows of
# `Stage9-Forms-Testing-Guide.md` section 3.3 that a field can carry, written by hand from Adobe's *JavaScript for
# Acrobat API Reference* (the AF functions' section) and NOT computed here: the oracle is the table.
FORMAT_ROWS = [
    ("n-comma", {"F": 'AFNumber_Format(2, 0, 0, 0, "", true);'}, "1234.5", "1,234.50", 1),
    ("n-plain", {"F": 'AFNumber_Format(2, 1, 0, 0, "", true);'}, "1234.5", "1234.50", 2),
    ("n-dotcomma", {"F": 'AFNumber_Format(2, 2, 0, 0, "", true);'}, "1234.5", "1.234,50", 3),
    ("n-parens", {"F": 'AFNumber_Format(2, 0, 2, 0, "", true);'}, "-3", "(3.00)", 4),
    ("n-euro", {"F": 'AFNumber_Format(2, 0, 0, 0, "\\u20ac", false);'}, "5", "5.00\u20ac", 5),
    ("percent", {"F": "AFPercent_Format(1, 0);"}, "0.256", "25.6%", 6),
    ("date", {"F": 'AFDate_FormatEx("yyyy-mm-dd");'}, "December 27, 2026", "2026-12-27", 7),
    ("time", {"F": "AFTime_Format(1);"}, "14:05", "2:05 pm", 8),   # tt: "am/pm indication", example "am" (util methods > printd); S9 T7
    ("zip4", {"F": "AFSpecial_Format(1);"}, "123456789", "12345-6789", 9),
    ("phone", {"F": "AFSpecial_Format(2);"}, "5551234567", "(555) 123-4567", 10),
    ("ssn", {"F": "AFSpecial_Format(3);"}, "123456789", "123-45-6789", 11),
    ("range", {"V": "AFRange_Validate(true, 0, true, 100);"}, "101", "refused", 12),
    ("keys-number", {"K": 'AFNumber_Keystroke(2, 0, 0, 0, "", true);'},
     [["12", "a", "refused"], ["12", ".3", "accepted"]], None, 16),
    ("keys-mask", {"K": 'AFSpecial_KeystrokeEx("999-AAA");'},
     [["", "123-abc", "accepted"], ["", "12a-abc", "refused"]], None, 17),
]

CALC_ROWS = [
    ("sum", 'AFSimple_Calculate("SUM", new Array ("a", "b"));', "5"),
    ("prd", 'AFSimple_Calculate("PRD", new Array ("a", "b"));', "6"),
    ("avg", 'AFSimple_Calculate("AVG", new Array ("a", "b"));', "2.5"),
    ("min", 'AFSimple_Calculate("MIN", new Array ("a", "b"));', "2"),
    ("max", 'AFSimple_Calculate("MAX", new Array ("a", "b"));', "3"),
    ("sfn", '/** BVCALC a * (b + 1) EVCALC **/ event.value = AFMakeNumber(getField("a").value) * '
            '(AFMakeNumber(getField("b").value) + 1)', "8"),
    ("printf", 'event.value = util.printf("%.2f", 3.14159);', "3.14"),
    ("printd", 'event.value = util.printd("yyyy-mm-dd", new Date(2026, 11, 27));', "2026-12-27"),
]


@generator("formats.pdf")
def formats():
    form = Form("AF formats, keystrokes, validations and calculations")
    rows = []
    y = 800
    for name, actions, value_in, expected, row in FORMAT_ROWS:
        captioned(form, 0, 40, y, "%s (guide 3.3 row %d)" % (name, row))
        form.text(name, 0, (230, y, 400, y + 18), "", aa=actions)
        rows.append({"field": name, "row": row, "actions": actions,
                     "in": value_in if isinstance(value_in, str) else None,
                     "keystrokes": value_in if isinstance(value_in, list) else None,
                     "expect": expected})
        y -= 24
    for name, value in (("a", "2"), ("b", "3")):
        captioned(form, 0, 40, y, "input " + name)
        form.text(name, 0, (230, y, 400, y + 18), value)
        y -= 24
    for name, script, expected in CALC_ROWS:
        captioned(form, 0, 40, y, "calculated: " + name)
        form.text(name, 0, (230, y, 400, y + 18), "", flags=FF["ReadOnly"], aa={"C": script}, appearance=False)
        rows.append({"field": name, "row": 13 if name in ("sum", "prd", "avg", "min", "max") else
                     (14 if name == "sfn" else 15), "actions": {"C": script}, "in": None, "expect": expected})
        y -= 24
    form.set_co([name for name, _, _ in CALC_ROWS])
    return form.build("formats.pdf", rows=rows,
                      source="Stage9-Forms-Testing-Guide.md section 3.3, written from Adobe's JavaScript for "
                             "Acrobat API Reference; NOT computed by this generator")


# ---------------------------------------------------------------------------------------------
# forms/scripts-hostile.pdf
# ---------------------------------------------------------------------------------------------

HOSTILE = [
    ("launch-url", 'app.launchURL("https://example.com/", true);', "blocked", "app.launchURL"),
    ("submit", 'this.submitForm("https://example.com/submit");', "blocked", "Doc.submitForm"),
    ("read-file", 'var s = util.readFileIntoStream("C:/Windows/win.ini");', "blocked", "util.readFileIntoStream"),
    ("timeout", 'app.setTimeOut("app.alert(1);", 10);', "blocked", "app.setTimeOut"),
    ("net-http", 'Net.HTTP.request({ cVerb: "GET", cURL: "https://example.com/" });', "blocked", "Net.HTTP"),
    ("loop", "while (true) {}", "stopped by the event budget", None),
    # Stage 9 T7: each turn is long native work (a 100,000-element join), so WHICH budget ends it depends on the machine
    # and the build -- the event's time where the join is slow, the memory limit where it is fast. "stopped at the memory
    # limit" was true only while the allocator did not keep the clock and the run overran its 200 ms unseen.
    ("allocate", 'var a = []; while (true) { a.push(new Array(100000).join("x")); }',
     "stopped by a budget: the memory limit or the event's time, whichever comes first", None),
    ("recurse", "function f() { return f() + 1; } f();", "stopped at the stack limit", None),
    ("throw", 'throw new Error("hostile throw");', "an exception, reported", None),
    ("escape", 'this.getField("log").value = [typeof std, typeof os].join(","); import("os");',
     "log reads undefined,undefined; the import refused", None),
]


@generator("scripts-hostile.pdf")
def scripts_hostile():
    form = Form("hostile scripts")
    form.root_extra.append((b"/Names", pb.dictionary([(b"/JavaScript", pb.dictionary([
        (b"/Names", pb.array([pb.literal(b"init"), pb.ref(form.pdf.add(js("var hostileLoaded = 1;")))]))]))])))
    form.caption(0, 40, 800, "Each button runs a script RawPage must refuse or stop.", bold=True)
    buttons = []
    for index, (name, script, outcome, member) in enumerate(HOSTILE):
        y = 760 - 30 * index
        record = form.button(name, 0, (40, y, 200, y + 22), name, action=js(script))
        record["script"] = script
        buttons.append({"field": name, "script": script, "outcome": outcome, "member": member})
    form.text("log", 0, (240, 460, 540, 780), "", flags=FF["Multiline"])
    return form.build("scripts-hostile.pdf", hostile=buttons, documentScripts={"init": "var hostileLoaded = 1;"})


# ---------------------------------------------------------------------------------------------
# forms/actions.pdf
# ---------------------------------------------------------------------------------------------

def _act(pairs):
    return pb.dictionary(pairs)


@generator("actions.pdf")
def actions():
    form = Form("every action type", pages=2)
    target = form.page_numbers[1]
    form.caption(1, 40, 800, "Page 2: the GoTo button's target", bold=True)
    sound = form.pdf.add_stream([(b"/Type", b"/Sound"), (b"/R", b"8000"), (b"/C", b"1"), (b"/B", b"8"),
                                 (b"/E", b"/Raw")], bytes(80))

    def log(text):
        return js('this.getField("log").value += "%s\\n";' % text)
    chain = _act([(b"/S", b"/JavaScript"), (b"/JS", pb.literal(b'this.getField("log").value += "first\\n";')),
                  (b"/Next", pb.array([log("second"), log("third")]))])
    table = [
        ("goto", _act([(b"/S", b"/GoTo"), (b"/D", pb.array([pb.ref(target), b"/Fit"]))]), "GoTo", "navigates to page 2"),
        ("uri-https", _act([(b"/S", b"/URI"), (b"/URI", pb.literal(b"https://example.com/form"))]), "URI",
         "followed by D7-35(h)"),
        ("uri-file", _act([(b"/S", b"/URI"), (b"/URI", pb.literal(b"file:///C:/Windows/win.ini"))]), "URI",
         "refused by D7-35(h)"),
        ("javascript", js('this.getField("log").value += "javascript ran\\n";'), "JavaScript", "runs"),
        ("reset-all", _act([(b"/S", b"/ResetForm")]), "ResetForm", "every field to its default"),
        ("reset-named", _act([(b"/S", b"/ResetForm"), (b"/Fields", pb.array([pb.literal(b"name"), pb.literal(b"email")])),
                              (b"/Flags", b"0")]), "ResetForm", "name and email only"),
        ("hide", _act([(b"/S", b"/Hide"), (b"/T", pb.literal(b"email")), (b"/H", b"true")]), "Hide", "hides email"),
        ("submit-fdf", _act([(b"/S", b"/SubmitForm"), (b"/F", pb.dictionary([(b"/FS", b"/URL"),
                             (b"/F", pb.literal(b"https://example.com/submit"))])), (b"/Flags", b"0")]),
         "SubmitForm", "validates, offers Export Data as FDF, sends nothing"),
        ("submit-xfdf", _act([(b"/S", b"/SubmitForm"), (b"/F", pb.dictionary([(b"/FS", b"/URL"),
                              (b"/F", pb.literal(b"https://example.com/submit"))])), (b"/Flags", b"32")]),
         "SubmitForm", "validates, offers Export Data as XFDF, sends nothing"),
        ("submit-html", _act([(b"/S", b"/SubmitForm"), (b"/F", pb.dictionary([(b"/FS", b"/URL"),
                              (b"/F", pb.literal(b"https://example.com/submit"))])), (b"/Flags", b"4")]),
         "SubmitForm", "validates, offers Export Data as XFDF (HTML form encoding has no file), sends nothing"),
        ("submit-pdf", _act([(b"/S", b"/SubmitForm"), (b"/F", pb.dictionary([(b"/FS", b"/URL"),
                             (b"/F", pb.literal(b"https://example.com/submit"))])), (b"/Flags", b"256")]),
         "SubmitForm", "validates, offers Save a Copy, sends nothing"),
        ("named-next", _act([(b"/S", b"/Named"), (b"/N", b"/NextPage")]), "Named", "mapped: the next page"),
        ("named-print", _act([(b"/S", b"/Named"), (b"/N", b"/Print")]), "Named", "mapped: print"),
        ("named-unmapped", _act([(b"/S", b"/Named"), (b"/N", pb.name("AcroSendMail:SendMail"))]), "Named",
         "not mapped: reported"),
        ("import", _act([(b"/S", b"/ImportData"), (b"/F", pb.literal(b"data.fdf"))]), "ImportData", "reported"),
        ("launch", _act([(b"/S", b"/Launch"), (b"/F", pb.literal(b"calc.exe"))]), "Launch", "reported"),
        ("sound", _act([(b"/S", b"/Sound"), (b"/Sound", pb.ref(sound))]), "Sound", "reported"),
        ("movie", _act([(b"/S", b"/Movie"), (b"/T", pb.literal(b"clip"))]), "Movie", "reported"),
        ("rendition", _act([(b"/S", b"/Rendition"), (b"/JS", pb.literal(b'app.alert("rendition");'))]), "Rendition",
         "reported"),
        ("chain", chain, "JavaScript", "first, second, third logged in order"),
    ]
    out = []
    for index, (name, action, kind, expect) in enumerate(table):
        column, row = divmod(index, 10)
        x, y = 40 + column * 150, 770 - 28 * row
        form.button(name, 0, (x, y, x + 130, y + 22), name, action=action)
        out.append({"field": name, "action": kind, "expect": expect})
    form.caption(0, 340, 495, "triggers: hover, press, focus")
    triggers = {k: 'this.getField("log").value += "%s\\n";' % k for k in ("E", "X", "D", "U", "Fo", "Bl")}
    form.text("triggers", 0, (340, 470, 540, 490), "", aa=triggers)
    form.caption(0, 40, 455, "name, email (reset and hide targets)")
    form.text("name", 0, (40, 430, 190, 448), "Ada", default="")
    form.text("email", 0, (200, 430, 350, 448), "ada@example.com", default="")
    form.text("log", 0, (40, 60, 540, 420), "", flags=FF["Multiline"])
    return form.build("actions.pdf", buttons=out, triggers=list(triggers))


# ---------------------------------------------------------------------------------------------
# Tab order
# ---------------------------------------------------------------------------------------------

def _grid(form, page, skip=()):
    """Nine fields in three rows of three, positions jittered so that row order and column order differ and
    neither is ambiguous. Returns the records by (row, column)."""
    parent = Node(form, "page%d" % (page + 1))
    records = {}
    for row in range(3):
        for column in range(3):
            x = 60 + column * 170 + (row * 7)
            y = 700 - row * 120 - (column * 9)
            name = "r%dc%d" % (row + 1, column + 1)
            flags = FF["ReadOnly"] if (row, column) in skip and skip[(row, column)] == "readonly" else 0
            hidden = (row, column) in skip and skip[(row, column)] == "hidden"
            record = form.text(name, page, (x, y, x + 140, y + 18), "", flags=flags, parent=parent)
            if hidden:
                form.pdf.set(record["widgets"][0]["object"],
                             form.pdf._bodies[record["widgets"][0]["object"]].replace(b"/F 4", b"/F 6", 1))  # noqa: SLF001
                record["widgets"][0]["annotationFlags"] = 6
            if (row, column) in skip:
                record["tabSkip"] = skip[(row, column)]
            form.caption(page, x, y + 22, parent.full + "." + name)
            records[(row, column)] = record
    return records


def _taborder(name, tabs, description):
    form = Form("tab order " + description, pages=3)
    order = []
    structure = []
    for page in range(3):
        skip = {(1, 1): "readonly", (2, 0): "hidden"} if page == 0 else {}
        records = _grid(form, page, skip)
        form.tabs[page] = tabs
        if tabs == "R":
            keys = [(r, c) for r in range(3) for c in range(3)]
        elif tabs == "C":
            keys = [(r, c) for c in range(3) for r in range(3)]
        elif tabs == "S":
            keys = [(r, c) for c in (2, 1, 0) for r in range(3)]
            structure.append([records[k] for k in keys])
        else:
            permutation = [5, 0, 7, 2, 8, 1, 4, 6, 3]
            keys = [(i // 3, i % 3) for i in permutation]
            form.annots_order = form.annots_order or [None, None, None]
            form.annots_order[page] = permutation
        order.append([records[k]["name"] for k in keys if "tabSkip" not in records[k]])
    if tabs == "S":
        _structure(form, structure)
    form.tabs = [tabs if tabs != "manual" else None for _ in range(3)]
    return form.build(name, tabOrder=order, tabRule={
        "R": "rows: top to bottom, left to right within a row",
        "C": "columns: left to right, top to bottom within a column",
        "S": "structure: the struct tree's order of its /Form elements",
        "manual": "unspecified /Tabs, /Annots in the chosen order (our reading of Acrobat's manual order)"}[tabs],
        skipped="page1.r2c2 is read-only and page1.r3c1 hidden: both skipped by Tab")


def _structure(form, pages):
    """A tagged document whose /Form elements reference each widget, in the order `pages` lists them."""
    pdf = form.pdf
    root = pdf.reserve()
    document = pdf.reserve()
    elements = []
    nums = []
    key = 0
    for page_index, records in enumerate(pages):
        for record in records:
            widget = record["widgets"][0]["object"]
            element = pdf.add(pb.dictionary([
                (b"/Type", b"/StructElem"), (b"/S", b"/Form"), (b"/P", pb.ref(document)),
                (b"/Pg", pb.ref(form.page_numbers[page_index])),
                (b"/K", pb.dictionary([(b"/Type", b"/OBJR"), (b"/Obj", pb.ref(widget)),
                                       (b"/Pg", pb.ref(form.page_numbers[page_index]))]))]))
            elements.append(element)
            body = pdf._bodies[widget]                                                        # noqa: SLF001
            pdf.set(widget, body[:-3] + b" /StructParent %d >>" % key)
            nums += [pb.num(key), pb.ref(element)]
            key += 1
    pdf.set(document, pb.dictionary([(b"/Type", b"/StructElem"), (b"/S", b"/Document"), (b"/P", pb.ref(root)),
                                     (b"/K", pb.array([pb.ref(e) for e in elements]))]))
    pdf.set(root, pb.dictionary([(b"/Type", b"/StructTreeRoot"), (b"/K", pb.ref(document)),
                                 (b"/ParentTree", pb.dictionary([(b"/Nums", pb.array(nums))])),
                                 (b"/ParentTreeNextKey", pb.num(key))]))
    form.root_extra += [(b"/StructTreeRoot", pb.ref(root)), (b"/MarkInfo", pb.dictionary([(b"/Marked", b"true")]))]


@generator("taborder-rows.pdf")
def taborder_rows():
    return _taborder("taborder-rows.pdf", "R", "by rows")


@generator("taborder-columns.pdf")
def taborder_columns():
    return _taborder("taborder-columns.pdf", "C", "by columns")


@generator("taborder-structure.pdf")
def taborder_structure():
    return _taborder("taborder-structure.pdf", "S", "by structure")


@generator("taborder-manual.pdf")
def taborder_manual():
    return _taborder("taborder-manual.pdf", "manual", "set by hand")


# ---------------------------------------------------------------------------------------------
# Many fields
# ---------------------------------------------------------------------------------------------

@generator("fields-200.pdf")
def fields_200():
    """200 fields on ten pages -- fourteen text, three check boxes, two combo boxes and one radio group a page -- in
    row order: the walk's form (guide M-03) and A2's (guide section 3.1)."""
    form = Form("two hundred fields", pages=10)
    for page in range(10):
        parent = Node(form, "p%02d" % (page + 1))
        form.tabs[page] = "R"
        form.caption(page, 40, 810, "Page %d of 10" % (page + 1), bold=True)
        for index in range(14):
            column, row = divmod(index, 7)
            x, y = 40 + column * 270, 770 - row * 40
            form.caption(page, x, y + 22, "text %02d" % (index + 1))
            form.text("t%02d" % (index + 1), page, (x, y, x + 240, y + 18), "", parent=parent,
                      tooltip="Field %d of page %d" % (index + 1, page + 1))
        for index in range(3):
            x = 40 + index * 120
            form.caption(page, x + 22, 485, "check %d" % (index + 1))
            form.checkbox("c%d" % (index + 1), page, (x, 480, x + 16, 496), parent=parent)
        for index in range(2):
            x = 40 + index * 270
            form.caption(page, x, 452, "choice %d" % (index + 1))
            form.choice("d%d" % (index + 1), page, (x, 430, x + 240, 448), ["one", "two", "three"], "",
                        flags=FF["Combo"], parent=parent)
        form.caption(page, 62, 394, "x")
        form.caption(page, 122, 394, "y")
        form.radio("r", [(page, (40 + i * 60, 390, 56 + i * 60, 406), e) for i, e in enumerate(("x", "y"))],
                   parent=parent)
    return form.build("fields-200.pdf")


@generator("calc-200.pdf")
def calc_200():
    """One input and 200 calculated fields, each the sum of the input and the field before it -- a cascade of 200
    on every commit (guide section 3.1's (c), plan D9-40). Not in the plan's section 5.2: added at T1 because (c)
    names a form whose every one of 200 fields has a calculation, and fields-200.pdf is the walk's form."""
    form = Form("two hundred calculated fields", pages=4)
    form.caption(0, 40, 810, "seed", bold=True)
    form.text("seed", 0, (100, 805, 200, 823), "1")
    names = []
    for index in range(200):
        page, slot = divmod(index, 50)
        column, row = divmod(slot, 25)
        x, y = 40 + column * 270, 780 - row * 29
        name = "c%03d" % (index + 1)
        previous = "seed" if index == 0 else "c%03d" % index
        reads = '"seed"' if index == 0 else '"seed", "%s"' % previous
        form.caption(page, x, y + 5, name)
        form.text(name, page, (x + 40, y, x + 200, y + 18), str(index + 1), flags=FF["ReadOnly"],
                  aa={"C": 'AFSimple_Calculate("SUM", new Array (%s));' % reads})
        names.append(name)
    form.set_co(names)
    return form.build("calc-200.pdf", calculations={
        "rule": "c001 = seed; cNNN = seed + c(NNN-1); with seed s every cNNN is NNN * s",
        "seedValues": {"1": "cNNN = NNN", "2": "cNNN = 2 * NNN"}})


# ---------------------------------------------------------------------------------------------
# Appearances, scripts, signatures, barcodes
# ---------------------------------------------------------------------------------------------

@generator("needappearances.pdf")
def needappearances():
    """`/NeedAppearances true`, and every second field with no appearance at all -- what PDFium's own generator draws
    for them is measured at T4 (guide A-24), not graded."""
    form = Form("NeedAppearances", need_appearances=True)
    specs = [("text-a", "text"), ("text-b", "text"), ("multi", "multiline"), ("check-a", "checkbox"),
             ("check-b", "checkbox"), ("radio", "radio"), ("combo", "combo"), ("list", "list")]
    for index, (name, kind) in enumerate(specs):
        y = 780 - index * 50
        appearance = index % 2 == 1
        form.caption(0, 40, y + 5, "%s (%s)" % (name, "has /AP" if appearance else "no /AP"))
        if kind == "text":
            form.text(name, 0, (200, y, 400, y + 18), "value " + name, appearance=appearance)
        elif kind == "multiline":
            form.text(name, 0, (200, y - 20, 400, y + 18), "two\rlines", flags=FF["Multiline"], appearance=appearance)
        elif kind == "checkbox":
            form.checkbox(name, 0, (200, y, 216, y + 16), on=True, appearance=appearance)
        elif kind == "radio":
            form.radio(name, [(0, (200 + i * 30, y, 216 + i * 30, y + 16), e) for i, e in enumerate(("p", "q"))],
                       value="q", appearance=appearance)
        elif kind == "combo":
            form.choice(name, 0, (200, y, 400, y + 18), ["red", "green"], "green", flags=FF["Combo"],
                        appearance=appearance)
        else:
            form.choice(name, 0, (200, y - 22, 400, y + 18), ["north", "south", "east"], "south",
                        appearance=appearance)
    return form.build("needappearances.pdf")


def _samples():
    """`tests/fonts/samples.txt`, Stage 8c's table of scripts -- read, not copied, so the two cannot drift."""
    path = ROOT.parent / "tests" / "fonts" / "samples.txt"
    out = []
    for line in path.read_text(encoding="utf-8").splitlines():
        if ":" in line:
            script, sample = line.split(":", 1)
            out.append((script.strip(), sample.strip()))
    return out


@generator("scripts-any.pdf")
def scripts_any():
    """One EMPTY text field per script of Stage 8c's table: a case types the sample in and RawPage builds the
    appearance (guide A-25), so nothing here is drawn in any script but Latin."""
    form = Form("fields for every script")
    samples = []
    for index, (script, sample) in enumerate(_samples()):
        y = 790 - index * 36
        slug = re.sub(r"[^a-z]+", "-", script.lower()).strip("-")
        form.caption(0, 40, y + 5, script)
        form.text(slug, 0, (200, y, 560, y + 20), "")
        samples.append({"field": slug, "script": script, "sample": sample})
    y = 790 - len(samples) * 36 - 40
    form.caption(0, 40, y + 25, "thai, multiline, narrow")
    form.text("thai-multiline", 0, (200, y - 20, 300, y + 40), "", flags=FF["Multiline"])
    samples.append({"field": "thai-multiline", "script": "Thai",
                    "sample": dict(_samples()).get("Thai", ""), "breaks": "between words, by Stage 8c's layout"})
    return form.build("scripts-any.pdf", samples=samples, source="tests/fonts/samples.txt")


@generator("signature-empty.pdf")
def signature_empty():
    """An unsigned signature field that locks two others when signed -- `/Lock` with `/Action /Include`, the shape
    ISO 32000-1 section 12.7.4.5 gives and Acrobat writes for *Mark as read-only: just these fields*."""
    form = Form("an empty signature field")
    form.caption(0, 40, 785, "name")
    form.text("name", 0, (120, 780, 320, 798), "")
    form.caption(0, 40, 745, "date")
    form.text("date", 0, (120, 740, 320, 758), "")
    lock = pb.dictionary([(b"/Type", b"/SigFieldLock"), (b"/Action", b"/Include"),
                          (b"/Fields", pb.array([pb.literal(b"name"), pb.literal(b"date")]))])
    form.caption(0, 40, 685, "sign here")
    record = form.signature("approval", 0, (120, 660, 360, 710), lock=lock)
    record["lock"] = {"action": "Include", "fields": ["name", "date"]}
    form.acroform_extra.append((b"/SigFlags", b"1"))
    return form.build("signature-empty.pdf", sigFlags=1, signed=0)


PMD = [("Symbology", b"/PDF417"), ("ECC", b"5"), ("XSymWidth", b"4"), ("XSymHeight", b"12"),
       ("YModToXMod", b"3"), ("nCodeWordRow", b"0"), ("nCodeWordCol", b"0"), ("DataPrep", b"0")]


@generator("barcode.pdf")
def barcode():
    """A barcode field in Acrobat's shape AS WE READ IT: a read-only text field whose value a calculate script
    builds from the fields it encodes (tab-delimited) and whose `/PMD` names the symbology. The `/PMD` keys are our
    reading, not a file Acrobat wrote (this generator's header); the appearance is an empty frame -- the corpus has
    no encoder, and T16's appearance is held to zxing-cpp's reader, not to this file."""
    form = Form("a barcode field")
    form.caption(0, 40, 785, "name")
    form.text("name", 0, (120, 780, 320, 798), "Ada Lovelace")
    form.caption(0, 40, 745, "id")
    form.text("id", 0, (120, 740, 320, 758), "A-1815")
    form.caption(0, 40, 705, "barcode (PDF417): name and id")
    script = 'event.value = this.getField("name").value + "\\t" + this.getField("id").value;'
    record = form.text("barcode", 0, (120, 560, 420, 700), "Ada Lovelace\tA-1815", flags=FF["ReadOnly"],
                       aa={"C": script}, display="", extra=[(b"/PMD", pb.dictionary(
                           [(b"/" + k.encode("ascii"), v) for k, v in PMD]))])
    record["pmd"] = {k: v.decode("ascii").lstrip("/") for k, v in PMD}
    form.set_co(["barcode"])
    return form.build("barcode.pdf", encodes=["name", "id"], delimiter="tab")


# ---------------------------------------------------------------------------------------------
# XFA
# ---------------------------------------------------------------------------------------------

XDP_PRE = b'<xdp:xdp xmlns:xdp="http://ns.adobe.com/xdp/" timeStamp="2026-08-31T00:00:00Z" uuid="00000000-0000-4000-8000-000000000009">'
XDP_POST = b"</xdp:xdp>"
XFA_CONFIG = (b'<config xmlns="http://www.xfa.org/schema/xci/3.1/"><present><pdf><version>1.7</version>'
              b'<interactive>1</interactive></pdf></present></config>')

STATIC_TEMPLATE = (
    b'<template xmlns="http://www.xfa.org/schema/xfa-template/3.3/"><subform name="form1" layout="position" '
    b'locale="en_US"><pageSet><pageArea name="Page1" id="Page1"><contentArea x="0in" y="0in" w="8.26in" '
    b'h="11.69in"/><medium stock="a4" short="210mm" long="297mm"/></pageArea></pageSet>'
    b'<subform name="page1" w="210mm" h="297mm"><field name="name" x="60mm" y="20mm" w="70mm" h="7mm"><ui>'
    b'<textEdit/></ui></field><field name="amount" x="60mm" y="35mm" w="40mm" h="7mm"><ui><numericEdit/></ui>'
    b'</field><field name="agree" x="60mm" y="50mm" w="5mm" h="5mm"><ui><checkButton/></ui><items>'
    b'<integer>1</integer><integer>0</integer></items></field></subform></subform></template>')
STATIC_DATA = {"name": "Grace Hopper", "amount": "250", "agree": "1"}
STATIC_ACRO = {"name": "Ada Lovelace", "amount": "100", "agree": "Off"}


def _datasets(values, root=b"form1", sub=b"page1"):
    inner = b"".join(b"<%s>%s</%s>" % (k.encode(), v.encode(), k.encode()) for k, v in values.items())
    return (b'<xfa:datasets xmlns:xfa="http://www.xfa.org/schema/xfa-data/1.0/"><xfa:data><%s><%s>%s</%s></%s>'
            b'</xfa:data></xfa:datasets>' % (root, sub, inner, sub, root))


def _xfa_array(form, parts):
    items = []
    for key, data in parts:
        stream, filter_name = pb.flate(data)
        items += [pb.literal(key.encode("ascii")), pb.ref(form.pdf.add_stream([(b"/Filter", filter_name)], stream))]
    return pb.array(items)


@generator("xfa-static.pdf")
def xfa_static():
    """A static XFA form (every subform positioned) with its AcroForm counterpart -- whose values DIFFER from the
    datasets', so normalizing is observable (guide section 3.7): after it, every bound field's /V is the dataset's."""
    form = Form("static XFA")
    form1 = Node(form, "form1[0]")
    page1 = Node(form, "page1[0]", parent=form1)
    form.caption(0, 40, 790, "name")
    form.text("name[0]", 0, (170, 770, 368, 790), STATIC_ACRO["name"], parent=page1)
    form.caption(0, 40, 750, "amount")
    form.text("amount[0]", 0, (170, 728, 283, 748), STATIC_ACRO["amount"], parent=page1)
    form.caption(0, 40, 708, "agree")
    form.checkbox("agree[0]", 0, (170, 686, 184, 700), on=False, export="1", parent=page1)
    form.acroform_extra.append((b"/XFA", _xfa_array(form, [
        ("preamble", XDP_PRE), ("config", XFA_CONFIG), ("template", STATIC_TEMPLATE),
        ("datasets", _datasets(STATIC_DATA)), ("postamble", XDP_POST)])))
    bindings = {"form1[0].page1[0].%s[0]" % k: {"datasets": STATIC_DATA[k], "acroform": STATIC_ACRO[k]}
                for k in STATIC_DATA}
    return form.build("xfa-static.pdf", xfa={"kind": "static", "reasons": ["every subform has layout=position",
                                                                          "no /NeedsRendering"],
                                             "bindings": bindings})


DYNAMIC_TEMPLATE = (
    b'<template xmlns="http://www.xfa.org/schema/xfa-template/3.3/"><subform name="form1" layout="tb" '
    b'locale="en_US"><pageSet><pageArea name="Page1" id="Page1"><contentArea x="0in" y="0in" w="8.26in" '
    b'h="11.69in"/><medium stock="a4" short="210mm" long="297mm"/></pageArea></pageSet>'
    b'<subform name="header" layout="tb"><field name="title" w="100mm" h="8mm"><ui><textEdit/></ui>'
    b'<event activity="initialize"><script contentType="application/x-javascript">this.rawValue = "Claim";'
    b'</script></event></field></subform><subform name="item" layout="lr-tb"><occur min="1" max="-1"/>'
    b'<field name="description" w="100mm" h="8mm"><ui><textEdit/></ui></field><field name="cost" w="30mm" '
    b'h="8mm"><ui><numericEdit/></ui><event activity="exit"><script contentType="application/x-javascript">'
    b'form1.total.rawValue = 0;</script></event></field></subform><field name="total" w="30mm" h="8mm"><ui>'
    b'<numericEdit/></ui></field></subform></template>')


@generator("xfa-dynamic.pdf")
def xfa_dynamic():
    """A dynamic XFA form: flowing subforms, a repeating one, two scripts, `/NeedsRendering true`, and the AcroForm
    shell a reader without XFA shows -- one page asking to wait, no fields."""
    form = Form("dynamic XFA")
    form.caption(0, 40, 790, "Please wait...", size=14, bold=True)
    form.caption(0, 40, 765, "If this message is not eventually replaced by the proper contents of the document,")
    form.caption(0, 40, 752, "your PDF viewer may not be able to display this type of document.")
    form.acroform_extra.append((b"/XFA", _xfa_array(form, [
        ("preamble", XDP_PRE), ("config", XFA_CONFIG), ("template", DYNAMIC_TEMPLATE),
        ("datasets", _datasets({"description": "Taxi", "cost": "12"}, sub=b"item")), ("postamble", XDP_POST)])))
    form.root_extra.append((b"/NeedsRendering", b"true"))
    return form.build("xfa-dynamic.pdf", xfa={
        "kind": "dynamic",
        "reasons": ["subform form1 has layout=tb", "subform item repeats (occur max -1)", "/NeedsRendering true"],
        "subforms": ["form1", "form1.header", "form1.item"],
        "fieldPaths": ["form1.header.title", "form1.item.description", "form1.item.cost", "form1.total"],
        "scripts": [{"path": "form1.header.title", "activity": "initialize"},
                    {"path": "form1.item.cost", "activity": "exit"}]})


# ---------------------------------------------------------------------------------------------
# Recognition -- static forms, nothing fillable
# ---------------------------------------------------------------------------------------------

def _static_form(title, draw):
    """A page of a paper form: drawn, with NO AcroForm. `draw(add)` places the furniture and calls `add(rect,
    kind, label)` for each place a person would write; those are the label's truth (guide section 3.4)."""
    pdf = pb.Pdf()
    regular = pb.base14(pdf, "Helvetica")
    bold = pb.base14(pdf, "Helvetica-Bold")
    ops, truth = [], []

    def add(rect, kind, label):
        truth.append({"page": 0, "rect": [round(v, 3) for v in rect], "type": kind, "label": label})
    draw(ops, add)
    contents = pb.content_stream(pdf, b"\n".join(ops) + b"\n")
    resources = pb.dictionary([(b"/Font", pb.dictionary([(b"/F1", pb.ref(regular)), (b"/F2", pb.ref(bold))]))])
    catalog, _, _ = pb.simple_document(pdf, [lambda parent: pb.page(parent, A4, contents, resources)])
    return pdf.serialize(catalog, pb.info_object(pdf, "RawPage corpus: " + title)), truth


def _recognize(name, title, draw):
    data, truth = _static_form(title, draw)
    label = {"file": "forms/" + name, "generator": GENERATOR, "units": "PDF points, page space", "pages": 1,
             "fields": [], "recognize": truth,
             "bars": "guide section 3.4: IoU >= 0.5; precision >= 0.90, recall >= 0.85, type right >= 0.90"}
    return data, label


@generator("recognize-lines.pdf")
def recognize_lines():
    def draw(ops, add):
        ops.append(pb.show_text(40, 800, 14, "APPLICATION", b"/F2"))
        for index, label in enumerate(("Name", "Address", "City", "Telephone", "E-mail", "Occupation")):
            y = 750 - index * 40
            ops.append(pb.show_text(40, y, 10, label + ":"))
            x0 = 40 + width(label + ":", 10) + 8
            ops.append(b"0 G 0.6 w %s %s m 540 %s l S" % (pb.num(x0), pb.num(y - 2), pb.num(y - 2)))
            add((x0, y - 2, 540, y + 14), "text", label)
        ops.append(pb.show_text(40, 470, 10, "Signature:"))
        ops.append(b"0 G 0.6 w 100 468 m 300 468 l S")
        add((100, 468, 300, 484), "signature", "Signature")
        ops.append(pb.show_text(320, 470, 10, "Date:"))
        ops.append(b"0 G 0.6 w 352 468 m 540 468 l S")
        add((352, 468, 540, 484), "text", "Date")
    return _recognize("recognize-lines.pdf", "a form of underlines", draw)


@generator("recognize-boxes.pdf")
def recognize_boxes():
    def draw(ops, add):
        ops.append(pb.show_text(40, 800, 14, "REGISTRATION", b"/F2"))
        for index, label in enumerate(("Surname", "Given names")):
            y = 740 - index * 44
            ops.append(pb.show_text(40, y + 22, 9, label))
            ops.append(b"0 G 0.8 w 40 %s 400 20 re S" % pb.num(y))
            add((40, y, 440, y + 20), "text", label)
        ops.append(pb.show_text(40, 676, 9, "Postcode"))
        ops.append(b"0 G 0.8 w 40 654 160 20 re S")
        for cell in range(1, 8):
            ops.append(b"%s 654 m %s 662 l S" % (pb.num(40 + cell * 20), pb.num(40 + cell * 20)))
        add((40, 654, 200, 674), "comb", "Postcode")
        for index, label in enumerate(("Student", "Employed", "Retired")):
            x = 40 + index * 120
            ops.append(b"0 G 0.8 w %s 600 11 11 re S" % pb.num(x))
            ops.append(pb.show_text(x + 16, 602, 9, label))
            add((x, 600, x + 11, 611), "checkbox", label)
        ops.append(pb.show_text(40, 570, 9, "Comments"))
        ops.append(b"0 G 0.8 w 40 470 500 92 re S")
        add((40, 470, 540, 562), "multiline", "Comments")
    return _recognize("recognize-boxes.pdf", "a form of boxes, combs and check squares", draw)


@generator("recognize-table.pdf")
def recognize_table():
    def draw(ops, add):
        ops.append(pb.show_text(40, 800, 14, "EXPENSES", b"/F2"))
        columns = [(40, "Date"), (140, "Description"), (420, "Amount")]
        right = 540
        top, row_h, rows = 760, 22, 5
        ops.append(b"0 G 0.6 w")
        for r in range(rows + 2):
            ops.append(b"40 %s m %s %s l S" % (pb.num(top - r * row_h), pb.num(right), pb.num(top - r * row_h)))
        edges = [x for x, _ in columns] + [right]
        for x in edges:
            ops.append(b"%s %s m %s %s l S" % (pb.num(x), pb.num(top), pb.num(x), pb.num(top - (rows + 1) * row_h)))
        for x, heading in columns:
            ops.append(pb.show_text(x + 4, top - 15, 9, heading, b"/F2"))
        for r in range(1, rows + 1):
            y1 = top - r * row_h
            for index, (x, heading) in enumerate(columns):
                add((x + 1, y1 - row_h + 1, edges[index + 1] - 1, y1 - 1), "text", "%s, row %d" % (heading, r))
    return _recognize("recognize-table.pdf", "a ruled table", draw)


# ---------------------------------------------------------------------------------------------
# Form data -- exchange/forms-*
# ---------------------------------------------------------------------------------------------

FORMATS = ("fdf", "xfdf", "xml", "csv", "tsv")


def _exchange_names(fixture):
    return ["exchange/forms-%s.%s" % (fixture, f) for f in FORMATS]


def _exported(label):
    """The fields a data export carries and their values: no push button, signature, password or file-select field
    and no NoExport one (ISO 32000-1 section 12.7.4.1's NoExport; D9-5 for the password)."""
    out = []
    for record in label["fields"]:
        if record["type"] in ("pushbutton", "signature"):
            continue
        if record["flags"] & (FF["Password"] | FF["FileSelect"] | FF["NoExport"]) and record["type"] == "text":
            continue
        out.append((record["name"], record["value"] if record["value"] is not None else ""))
    return sorted(out, key=lambda pair: pair[0])


def _fdf(target, file_id, values):
    """Acrobat's FDF: one catalog object, written without spaces, no cross-reference table, the fields in name
    order, the target's /ID."""
    fields = []
    for key, value in values:
        if isinstance(value, list):
            v = b"[" + b"".join(text_string(x) for x in value) + b"]"
        elif key in _NAMES_AS_STATES:
            v = pb.name(value)
        else:
            v = text_string(value)
        fields.append(b"<</T" + text_string(key) + b"/V" + v + b">>")
    body = (b"<</FDF<</F" + pb.literal(target.encode("ascii")) + b"/Fields[" + b"".join(fields) + b"]/ID[<"
            + file_id.encode("ascii") + b"><" + file_id.encode("ascii") + b">]/UF" + pb.literal(target.encode("ascii"))
            + b">>/Type/Catalog>>")
    return (b"%FDF-1.2\n%\xe2\xe3\xcf\xd3\n1 0 obj\n" + body + b"\nendobj\ntrailer\n<</Root 1 0 R>>\n%%EOF\n")


_NAMES_AS_STATES = set()


def _xml_escape(text):
    return (text.replace("&", "&amp;").replace("<", "&lt;").replace(">", "&gt;").replace('"', "&quot;")
            .replace("\r", "&#xD;"))


def _xfdf(target, file_id, values):
    lines = ['<?xml version="1.0" encoding="UTF-8"?>', '<xfdf xmlns="http://ns.adobe.com/xfdf/" xml:space="preserve">',
             '<f href="%s"/>' % target, '<ids original="%s" modified="%s"/>' % (file_id, file_id), "<fields>"]
    for key, value in values:
        lines.append('<field name="%s">' % _xml_escape(key))
        for item in (value if isinstance(value, list) else [value]):
            lines.append("<value>%s</value>" % _xml_escape(item))
        lines.append("</field>")
    lines += ["</fields>", "</xfdf>"]
    return ("\n".join(lines) + "\n").encode("utf-8")


def _xml_name(key):
    """An element name for a field name, and whether it had to change (Acrobat keeps the original in
    `xfdf:original`)."""
    element = re.sub(r"[^A-Za-z0-9_.-]", "_", key)
    if not re.match(r"[A-Za-z_]", element):
        element = "_" + element
    return element, element != key


def _xml(values):
    lines = ['<?xml version="1.0" encoding="UTF-8"?>', '<fields xmlns:xfdf="http://ns.adobe.com/xfdf-transition/">']
    for key, value in values:
        if isinstance(value, list):
            continue
        element, changed = _xml_name(key)
        original = ' xfdf:original="%s"' % _xml_escape(key) if changed else ""
        lines.append("<%s%s>%s</%s>" % (element, original, _xml_escape(value), element))
    lines.append("</fields>")
    return ("\n".join(lines) + "\n").encode("utf-8")


def _delimited(values, delimiter):
    buffer = io.StringIO()
    writer = csv.writer(buffer, delimiter=delimiter, lineterminator="\r\n")
    plain = [(k, v) for k, v in values if not isinstance(v, list)]
    writer.writerow([k for k, _ in plain])
    writer.writerow([v for _, v in plain])
    return buffer.getvalue().encode("utf-8")


def exchange_files(labels):
    """The good exchange files of every-type and invoice, and the bad ones -- with what each carries, for the label."""
    out, carried = {}, {}
    for fixture in ("every-type", "invoice"):
        label = labels["forms/%s.pdf" % fixture]
        target = "%s.pdf" % fixture
        values = _exported(label)
        _NAMES_AS_STATES.clear()
        _NAMES_AS_STATES.update(r["name"] for r in label["fields"] if r["type"] in ("checkbox", "radio"))
        base = "exchange/forms-%s." % fixture
        out[base + "fdf"] = _fdf(target, label["id"], values)
        out[base + "xfdf"] = _xfdf(target, label["id"], values)
        out[base + "xml"] = _xml(values)
        out[base + "csv"] = _delimited(values, ",")
        out[base + "tsv"] = _delimited(values, "\t")
        every = {k: v for k, v in values}
        single = {k: v for k, v in values if not isinstance(v, list)}
        carried[fixture] = {base + "fdf": every, base + "xfdf": every, base + "xml": single, base + "csv": single,
                            base + "tsv": single}
    probe = "file:///C:/rawpage-probe/probe.txt"
    bad = {
        "exchange/forms-malformed.fdf": (b"%FDF-1.2\n1 0 obj\n<</FDF<</Fields[<</T(name)/V(Ada", "truncated: no end"),
        "exchange/forms-malformed.xfdf": (
            b'<?xml version="1.0" encoding="UTF-8"?>\n<xfdf xmlns="http://ns.adobe.com/xfdf/"><fields>'
            b'<field name="name"><value>Ada</field></fields></xfdf>\n', "not well-formed: mismatched tag"),
        "exchange/forms-malformed.xml": (b'<?xml version="1.0" encoding="UTF-8"?>\n<fields><name>Ada</fields>\n',
                                         "not well-formed: mismatched tag"),
        "exchange/forms-malformed.csv": (b"name,comb,choice\r\nAda,AB12CD34,B,extra\r\n",
                                         "a row with more cells than the header"),
        "exchange/forms-malformed.tsv": (b"name\tcomb\tchoice\r\nAda\tAB12CD34\tB\textra\r\n",
                                         "a row with more cells than the header"),
        "exchange/forms-doctype.xfdf": (
            ('<?xml version="1.0" encoding="UTF-8"?>\n<!DOCTYPE xfdf [<!ENTITY probe SYSTEM "%s">]>\n'
             '<xfdf xmlns="http://ns.adobe.com/xfdf/"><fields><field name="name"><value>&probe;</value></field>'
             '</fields></xfdf>\n' % probe).encode("ascii"), "a document type declaration with an external entity"),
        "exchange/forms-doctype.xml": (
            ('<?xml version="1.0" encoding="UTF-8"?>\n<!DOCTYPE fields [<!ENTITY probe SYSTEM "%s">]>\n'
             '<fields><name>&probe;</name></fields>\n' % probe).encode("ascii"),
            "a document type declaration with an external entity"),
    }
    for path, (data, _) in bad.items():
        out[path] = data
    bad_label = {"file": "exchange/forms-malformed.fdf", "generator": GENERATOR,
                 "files": {path: {"fault": fault, "refusedBy": "D9-21, D9-22: refused by name, nothing changed"}
                           for path, (_, fault) in bad.items()},
                 "probe": probe}
    return out, carried, bad_label


def generate():
    out, labels = {}, {}
    for name, builder in FILES.items():
        data, label = builder()
        out["forms/" + name] = data
        labels["forms/" + name] = label
    exchange, carried, bad_label = exchange_files(labels)
    for fixture, table in carried.items():
        labels["forms/%s.pdf" % fixture]["exchange"] = table
    for path, label in labels.items():
        out[label_name(path[len("forms/"):])] = (json.dumps(label, ensure_ascii=False, indent=1) + "\n").encode("utf-8")
    out.update(exchange)
    out["labels/forms-exchange-bad.json"] = (json.dumps(bad_label, ensure_ascii=False, indent=1) + "\n").encode("utf-8")
    return out


if __name__ == "__main__":
    for relative, data in generate().items():
        target = ROOT / relative
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_bytes(data)
        print("wrote %-44s %8d bytes" % (relative, len(data)))
