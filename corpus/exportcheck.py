#!/usr/bin/env python3
"""Holds every `labels/export-*.json` claim to the bytes of the file it names. Stage 8 T1, guide case A-15
(`Stage8-SaveExport-Testing-Guide.md` section 5.3), run by `make-corpus.py --check-faults` through
`fixturecheck.check`.

WHY A MODULE OF ITS OWN. `fixturecheck.py` reads text, annotations and page trees; what Stage 8 claims is
about streams -- which codes a pattern shows, what a content stream's tokens are, which bytes nothing
reaches, what an XMP packet says. So this carries the readings those need: a content tokenizer, a
reachability walk, the codes each place shows.

IT SHARES NOTHING WITH `make-export.py` (fixturecheck's rule): no import of it, and no import of the
generator's drawing. It reads with regular expressions, `zlib.decompress`, `base64` and `xml.etree`. What it
CANNOT say -- what a JBIG2 stream decodes to, whether a glyph is drawn -- is `render.export labels ...`'s.
"""

import base64
import hashlib
import json
import re
import zlib
from xml.etree import ElementTree

import fixturecheck as fc

LABELS = 82   # 27 from Stage 8 T1, 43 conformance bad files from T10, 2 more from T11 (jpx, xmpSchema), 5 from guide I-26, 1 from I-47, 1 from I-57,
              # 3 from Stage 9 guide I-02 (widgetAction, buttonAppearance, xfa)

# ISO 32000-1 Table A.1, every content-stream operator.
OPERATORS = """b B b* B* BDC BI BMC BT BX c cm CS cs d d0 d1 Do DP EI EMC ET EX f F f* G g gs h i ID j J K k l m M
MP n q Q re RG rg ri s S SC sc SCN scn sh T* Tc Td TD Tf Tj TJ TL Tm Tr Ts Tw Tz v w W W* y ' \"""".split()


def sha(data):
    return hashlib.sha256(data).hexdigest()


def raw(body):
    """A stream object's bytes as stored."""
    return body.partition(b"\nstream\n")[2].rsplit(b"\nendstream", 1)[0]


def head(body):
    return body.partition(b"\nstream\n")[0]


def decode(body):
    """Through the filters Python's standard library can undo; None where another is named."""
    data = raw(body)
    names = re.search(rb"/Filter (\[[^\]]*\]|/\w+)", head(body))
    for name in re.findall(rb"/(\w+)", names.group(1)) if names else []:
        if name == b"FlateDecode":
            data = zlib.decompress(data)
        elif name == b"ASCIIHexDecode":
            data = bytes.fromhex(data.split(b">")[0].decode("ascii"))
        elif name == b"ASCII85Decode":
            data = base64.a85decode(data.split(b"~>")[0])
        else:
            return None
    return data


def refs(body):
    return [int(n) for n in re.findall(rb"(\d+) 0 R", head(body))]


def value_ref(body, key):
    found = re.search(rb"%s (\d+) 0 R" % re.escape(key), head(body))
    return int(found.group(1)) if found else None


def numbers(body, key):
    found = re.search(rb"%s \[ ([^\]]*) \]" % re.escape(key), head(body))
    return [float(v) for v in found.group(1).split()] if found else None


def close(a, b, by=0.002):
    return a is not None and b is not None and len(a) == len(b) and all(abs(x - y) <= by for x, y in zip(a, b))


# -------------------------------------------------------------------------------------------------
# A content tokenizer: operators with the operands before them, as written
# -------------------------------------------------------------------------------------------------

_SPACE = b"\x00\t\n\x0c\r "
_DELIMITERS = b"()<>[]{}/%"


def _item(data, at):
    """One operand or operator starting at `at` (no space before it): (text, end), or (None, end) for a string
    the data ends inside."""
    byte = data[at:at + 1]
    if byte == b"(":
        depth, end = 0, at
        while end < len(data):
            if data[end] == 0x5C:
                end += 2
                continue
            depth += {0x28: 1, 0x29: -1}.get(data[end], 0)
            end += 1
            if depth == 0:
                return data[at:end], end
        return None, len(data)
    if data[at:at + 2] == b"<<" or byte == b"[":
        closing = b">>" if byte == b"<" else b"]"
        end = at + len(closing)
        while True:
            while end < len(data) and data[end] in _SPACE:
                end += 1
            if end >= len(data):
                return None, end
            if data[end:end + len(closing)] == closing:
                return data[at:end + len(closing)], end + len(closing)
            _, end = _item(data, end)
    if byte == b"<":
        end = data.index(b">", at) + 1
        return data[at:end], end
    end = at + 1
    while end < len(data) and data[end] not in _SPACE and data[end] not in _DELIMITERS:
        end += 1
    return data[at:end], end


def tokens(data):
    """[{op, operands}] and what was left over: ("string", ...) for a string the stream ends inside, or
    operands no operator followed."""
    out, operands, at = [], [], 0
    while True:
        while at < len(data) and data[at] in _SPACE:
            at += 1
        if at >= len(data):
            return out, (["operands"] + operands if operands else None)
        text, end = _item(data, at)
        if text is None:
            return out, ["string", data[at:].decode("latin-1")]
        at = end
        if text == b"BI":
            pairs = []
            while True:
                while data[at] in _SPACE:
                    at += 1
                text, at = _item(data, at)
                if text == b"ID":
                    break
                pairs.append(text.decode("latin-1"))
            entries = dict(zip(pairs[0::2], pairs[1::2]))
            components = {"/G": 1, "/RGB": 3, "/CMYK": 4}[entries["/CS"]]
            at += 1                                        # the one white-space byte after ID
            if "/F" in entries:
                length = data.index(b">", at) + 1 - at
            else:
                length = (int(entries["/W"]) * int(entries["/BPC"]) * components + 7) // 8 * int(entries["/H"])
            body = data[at:at + length]
            at += length
            assert re.match(rb"\s*EI\b", data[at:]), "no EI after an inline image's counted data"
            at = data.index(b"EI", at) + 2
            out.append({"op": "BI", "operands": pairs, "dataLength": length, "dataSha256": sha(body)})
            continue
        if re.fullmatch(rb"[A-Za-z'\"][A-Za-z0-9*]*", text) and text not in (b"true", b"false", b"null"):
            out.append({"op": text.decode("latin-1"), "operands": operands})
            operands = []
        else:
            operands.append(text.decode("latin-1"))


def codes_shown(data, size):
    """The character codes of every hexadecimal string shown, `size` bytes each."""
    out = []
    for hexed in re.findall(rb"<([0-9A-F]+)> Tj", data):
        out += [int(hexed[i:i + 2 * size], 16) for i in range(0, len(hexed), 2 * size)]
    return out


def page_contents(bodies, page):
    return b"\n".join(decode(bodies[n]) or b"" for n in fc._refs_in(bodies[page], b"/Contents"))


# -------------------------------------------------------------------------------------------------
# One check per family
# -------------------------------------------------------------------------------------------------

def check_images(claim, name, label, data, bodies, pages):
    for entry in label["images"]:
        what = "image %s" % entry["name"]
        body = bodies.get(entry["object"], b"")
        claim(name, b"/Width %d /Height %d" % (entry["width"], entry["height"]) in head(body), what + " is another size")
        claim(name, sha(raw(body)) == entry["encodedSha256"], what + "'s stored bytes are not the label's")
        for named in entry["filter"]:
            claim(name, b"/" + named.split()[0].encode() in head(body), "%s has no %s" % (what, named))
            if " K=" in named:
                claim(name, b"/K %s " % named.split("=")[1].encode() in head(body), what + " has another /K")
        decoded = decode(body)
        if decoded is not None and entry["decodedSha256"] is not None:
            claim(name, sha(decoded) == entry["decodedSha256"], what + "'s samples are not the label's")
        claim(name, value_ref(body, b"/SMask") == entry["softMask"], what + "'s soft mask is not the label's")
        drawn = []
        for index, page in enumerate(pages):
            key = re.search(rb"/(\w+) %d 0 R" % entry["object"], head(bodies[page]))
            if key:
                for w, h in re.findall(rb"q ([\d.]+) 0 0 ([\d.]+) [\d.]+ [\d.]+ cm /%s Do" % key.group(1),
                                       page_contents(bodies, page)):
                    drawn.append((index, float(w), float(h)))
        wanted = [(p["page"], p["width"], p["height"]) for p in entry["placements"]]
        claim(name, len(drawn) == len(wanted) and all(a[0] == b[0] and close(a[1:], b[1:]) for a, b in zip(drawn, wanted)),
              "%s is drawn %s, the label says %s" % (what, drawn, wanted))
    for entry in label.get("inline", []):
        found = [t for t in tokens(page_contents(bodies, pages[entry["page"]]))[0] if t["op"] == "BI"]
        claim(name, len(found) == 1 and "/W" in found[0]["operands"], "no inline image on page %d" % entry["page"])
        text = re.search(rb" ID ([0-9a-f]+)> EI", page_contents(bodies, pages[entry["page"]]))
        claim(name, text is not None and sha(bytes.fromhex(text.group(1).decode())) == entry["decodedSha256"],
              "the inline image's samples are not the label's")
    if "sameBitmap" in label:
        claim(name, len({e["decodedSha256"] for e in label["images"]}) == 1 and head(bodies[label["images"][0]["object"]]).count(
            b"/JBIG2Decode") == 1, "the twins are not one bitmap in two codings")


def check_fonts(claim, name, label, data, bodies, pages):
    for entry in label["faces"]:
        what = "font %d (%s)" % (entry["font"], entry["baseFont"])
        size = 2 if entry["form"].startswith("CIDFont") else 1
        program = decode(bodies[entry["program"]])
        claim(name, sha(program) == entry["programSha256"] and len(program) == entry["programBytes"],
              what + "'s program is not the label's")
        if entry["form"] in ("TrueType", "CIDFontType2"):
            at = program.index(b"maxp")
            offset = int.from_bytes(program[at + 8:at + 12], "big")
            claim(name, int.from_bytes(program[offset + 4:offset + 6], "big") == entry["glyphsInProgram"],
                  what + " holds another number of glyphs")
        page = pages[entry.get("pageIndex", 0)]
        body = bodies[page]
        key = re.search(rb"/(Fb\d*) %d 0 R" % entry["font"], head(body))
        shown = {}
        if key:
            content = page_contents(bodies, page)
            runs = b"".join(re.findall(rb"BT /%s [^\n]*?Tj ET" % key.group(1), content))
            shown["page"] = codes_shown(runs, size)
        pattern = value_ref(body, b"/Pt")
        if pattern is not None:
            shown["pattern"] = codes_shown(decode(bodies[pattern]), size)
            shown["form"] = codes_shown(decode(bodies[value_ref(body, b"/Fx")]), size)
        for annot in fc._refs_in(body, b"/Annots"):
            if b"/AP " in bodies[annot]:
                place = "widget" if b"/Subtype /Widget" in bodies[annot] else "appearance"
                shown[place] = codes_shown(decode(bodies[value_ref(bodies[annot], b"/N")]), size)
        wanted = {place: [g["code"] for g in glyphs] for place, glyphs in entry["shown"].items()}
        claim(name, shown == wanted, "%s shows %s, the label says %s" % (what, shown, wanted))
        if "pattern" in wanted:
            hidden = [wanted[p][0] for p in ("pattern", "appearance", "form")]
            claim(name, len(set(hidden)) == 3 and not set(hidden) & set(shown["page"]),
                  what + " shows a hidden glyph somewhere else too")
        if "keepWhole" in entry:
            claim(name, re.search(rb"/DR << /Font << /\w+ %d 0 R" % entry["font"], data) is not None,
                  what + " is not in the form's /DR")
        if "widthsAreHelvetica" in entry:
            widths = [int(v) for v in re.search(rb"/Widths \[ ([^\]]*) \]", bodies[entry["font"]]).group(1).split()]
            first = int(re.search(rb"/FirstChar (\d+)", bodies[entry["font"]]).group(1))
            # A few of Helvetica's advances, as common knowledge has them rather than as the generator does.
            known = {"A": 667, "D": 722, "N": 722, "R": 722, "S": 667, "T": 611}
            same = all(widths[ord(c) - first] == w for c, w in known.items())
            claim(name, same == entry["widthsAreHelvetica"], what + "'s widths are not what the label says")
            standard = entry["baseFont"] == "Helvetica"
            claim(name, (entry["verdict"] == "unembed") == (same and standard), what + "'s verdict is not the rule's")


def check_operators(claim, name, label, data, bodies, pages):
    first, damaged, _ = label["pages"]
    parts = [decode(bodies[n]) for n in first["streams"]]
    claim(name, fc._refs_in(bodies[pages[0]], b"/Contents") == first["streams"], "page 1's /Contents is another list")
    _, left = tokens(parts[0])
    claim(name, left is not None and left[0] == "operands" and len(left) > 1, "the split is not between one operator's operands")
    got, left = tokens(b"".join(parts))
    claim(name, got == first["tokens"] and left is None, "page 1's tokens are not the label's")
    claim(name, b" EI " in b"".join(parts) and any(t["op"] == "BI" for t in got), "the inline image's data holds no EI")
    got, left = tokens(decode(bodies[damaged["streams"][0]]))
    claim(name, got == damaged["tokens"], "page 2's tokens are not the label's")
    claim(name, left is not None and left[0] == "string", "page 2 does not end inside a string")
    balance = low = 0
    for token in got:
        balance += {"q": 1, "Q": -1}.get(token["op"], 0)
        low = min(low, balance)
    claim(name, -low == damaged["damage"][0]["count"], "page 2 is unbalanced by %d" % -low)
    claim(name, damaged["damage"][1]["op"] not in OPERATORS and any(t["op"] == damaged["damage"][1]["op"] for t in got),
          "page 2 has no unknown operator")
    streams = [(f["object"], f["tokens"]) for f in label["forms"]] + [(p["object"], p["tokens"]) for p in label["type3"]["procs"]]
    seen = {t["op"] for t in first["tokens"]} | {"ID", "EI"}
    for number, wanted in streams:
        got, left = tokens(decode(bodies[number]))
        claim(name, got == wanted and left is None, "object %d's tokens are not the label's" % number)
        seen |= {t["op"] for t in got}
    claim(name, sorted(seen) == sorted(OPERATORS) == label["operatorsCovered"],
          "operators missing: %s" % sorted(set(OPERATORS) - seen))
    loop = label["pages"][2]["selfDrawing"][0]
    claim(name, value_ref(bodies[loop], b"/Me") == loop, "the self-drawing form draws something else")
    a, b = label["pages"][2]["mutual"]
    claim(name, value_ref(bodies[a], b"/Other") == b and value_ref(bodies[b], b"/Other") == a, "the pair do not draw each other")


def check_dead_weight(claim, name, label, data, bodies, pages):
    claim(name, label["size"] == len(data) == sum(label["categories"].values()), "the categories do not add up to the file")
    totals = {}
    covered = 0
    latest = {}
    for entry in label["objects"]:
        at, length = entry["offset"], entry["length"]
        chunk = data[at:at + length]
        claim(name, chunk.startswith(b"%d 0 obj\n" % entry["object"]) and chunk.endswith(b"\nendobj\n")
              and chunk.count(b"\nendobj\n") == 1, "object %d is not at %d for %d bytes" % (entry["object"], at, length))
        totals[entry["category"]] = totals.get(entry["category"], 0) + length
        covered += length
        latest[entry["object"]] = entry
    totals["structureOfTheFile"] = len(data) - covered
    claim(name, totals == label["categories"], "the objects' categories do not add up to the label's")
    claim(name, data.count(b"startxref") == label["revisions"], "another number of revisions")
    superseded = [e for e in label["objects"] if e["category"] == "superseded"]
    claim(name, len(superseded) == label["cleanUp"]["superseded"]["count"]
          and all(latest[e["object"]]["offset"] > e["offset"] for e in superseded), "a superseded object is the newest")
    # Reachability, from the newest trailer down every reference.
    trailer = data[data.rindex(b"trailer"):]
    stack = [int(n) for n in re.findall(rb"/(?:Root|Info) (\d+) 0 R", trailer)]
    root = stack[0]
    reached = set()
    while stack:
        number = stack.pop()
        if number not in reached and number in bodies:
            reached.add(number)
            stack += refs(bodies[number])
    claim(name, set(bodies) - reached == set(label["cleanUp"]["unreachable"]),
          "unreachable are %s" % sorted(set(bodies) - reached))
    deepest = max(_depth(bodies, page) for page in pages)
    claim(name, deepest == label["cleanUp"]["pageTree"]["depth"], "the page tree is %d deep" % deepest)
    catalog = bodies[root]
    discard = label["discard"]
    for key, marker in (("bookmarks", b"/Outlines "), ("structureTree", b"/StructTreeRoot "), ("metadata", b"/Metadata "),
                        ("formFields", b"/AcroForm "), ("scripts", b"/OpenAction "), ("attachments", b"/EmbeddedFiles ")):
        claim(name, marker in catalog, "the catalog has no %s for %s" % (marker.decode().strip(), key))
    claim(name, sum(b"/JavaScript" in bodies[n] for n in discard["scripts"]) == 5, "five actions are not scripts")
    claim(name, all(b"/Thumb %d 0 R" % discard["thumbnails"][0] in bodies[p] for p in pages), "a page has no /Thumb")
    claim(name, any(b"/Alternates" in b and b"/Image %d 0 R" % discard["alternateImages"][0] in b for b in bodies.values()),
          "no image names the alternate")
    claim(name, all(b"/Subtype /Link" in bodies[n] for n in discard["links"]), "a link is not one")
    claim(name, all(b"/Subtype /Text" in bodies[n] for n in discard["comments"]), "a comment is not one")
    claim(name, b"/PieceInfo" in catalog and all(b"/PieceInfo" in bodies[n] for n in discard["privateData"]["pages"]),
          "no private data")
    for entry in label["cleanUp"]["wastefulStreams"]:
        names = [n.decode() for n in re.findall(rb"/(\w+Decode)", head(bodies[entry["object"]]))]
        claim(name, names == entry["filters"], "object %d is stored through %s" % (entry["object"], names))


def _depth(bodies, number):
    depth = 0
    while True:
        parent = value_ref(bodies[number], b"/Parent")
        if parent is None:
            return depth
        number, depth = parent, depth + 1


def check_annots(claim, name, label, data, bodies, pages):
    listed = {}
    for index, page in enumerate(pages):
        for number in fc._refs_in(bodies[page], b"/Annots"):
            listed[number] = index
    claim(name, listed == {e["object"]: e["page"] for e in label["annots"]}, "the pages list other annotations")
    for entry in label["annots"]:
        if entry["subtype"] == "Popup":
            claim(name, value_ref(bodies[entry["object"]], b"/Parent") == entry["parent"], "a pop-up of another note")
            continue
        body = bodies[entry["object"]]
        what = "annotation %s" % entry["name"]
        claim(name, b"/Subtype /%s " % entry["subtype"].encode() in body and fc._flags(body) == entry["flags"]
              and close(numbers(body, b"/Rect"), entry["rect"], 0.0001), what + " is not the label's")
        claim(name, (b"/AP " in body) == entry["hasAppearance"], what + "'s appearance is not the label's")
        # /F as the standard reads it: 2 Hidden, 4 Print, 32 NoView; and the layer.
        if entry["hasAppearance"]:
            off = value_ref(body, b"/OC") == label["layerOff"]
            hidden = bool(entry["flags"] & 2) or off
            claim(name, entry["onScreen"] == (not hidden and not entry["flags"] & 32)
                  and entry["printed"] == (not hidden and bool(entry["flags"] & 4)), what + "'s visibility is not its flags'")
            form = bodies[entry["appearance"]]
            claim(name, value_ref(body, b"/N") == entry["appearance"] and close(numbers(form, b"/BBox"), entry["bbox"], 0.0001),
                  what + " draws another form")
            matrix = numbers(form, b"/Matrix") or [1, 0, 0, 1, 0, 0]
            claim(name, close(matrix, entry["matrix"], 0.0001), what + " has another /Matrix")
            # 12.5.5: whatever the matrix, the form's corners under it must exactly fill the /Rect.
            m = entry["drawnUnder"]
            corners = [(m[0] * x + m[2] * y + m[4], m[1] * x + m[3] * y + m[5])
                       for x in (entry["bbox"][0], entry["bbox"][2]) for y in (entry["bbox"][1], entry["bbox"][3])]
            filled = [min(x for x, _ in corners), min(y for _, y in corners), max(x for x, _ in corners), max(y for _, y in corners)]
            claim(name, close(filled, entry["rect"], 0.2), "%s would fill %s" % (what, filled))
    replies = [n for n in listed if b"/IRT " in bodies[n]]
    claim(name, len(replies) == label["repliesTo"]["note"], "%d replies" % len(replies))


def check_fields(claim, name, label, data, bodies, pages):
    form = re.search(rb"/AcroForm << .*", data).group(0)
    claim(name, (b"/NeedAppearances true" in form) == label["needAppearances"], "/NeedAppearances is not the label's")
    fields = [int(n) for n in re.findall(rb"(\d+) 0 R", re.search(rb"/Fields \[([^\]]*)\]", form).group(1))]
    claim(name, b"/CO [ %d 0 R ]" % label["calculationOrder"][0] in form, "/CO names another field")
    for entry in label["fields"]:
        body = bodies[entry["widget"]]
        what = "field %s" % entry["field"]
        parent = value_ref(body, b"/Parent")
        claim(name, (entry["widget"] if parent is None else parent) in fields, what + " is in no /Fields")
        ap = value_ref(body, b"/N")
        if ap is None and b"/AP " in body:
            state = re.search(rb"/AS /(\w+)", body).group(1)
            ap = int(re.search(rb"/N << .*?/%s (\d+) 0 R" % state, body).group(1))
        claim(name, ap == entry["appearance"], what + " shows another appearance")
        verdict = ("refuse" if label["needAppearances"] or ap is None else "leave" if b"/FT /Sig" in body else "bake")
        claim(name, verdict == entry["flatten"], "%s should be %s" % (what, verdict))


def check_transparent(claim, name, label, data, bodies, pages):
    for entry in label["pages"]:
        body = bodies[pages[entry["index"]]]
        claim(name, (b"/SMask" in body or b"/BM /Multiply" in body) == entry["usesTransparency"],
              "page %d's use of transparency is not the label's" % entry["index"])
        shown = fc._shown_strings(bodies, body)
        claim(name, [s.decode("latin-1") for s in shown] == [line["text"] for line in entry["lines"]],
              "page %d shows other lines" % entry["index"])


_NS = {"dc": "http://purl.org/dc/elements/1.1/", "xmp": "http://ns.adobe.com/xap/1.0/", "pdf": "http://ns.adobe.com/pdf/1.3/",
       "rdf": "http://www.w3.org/1999/02/22-rdf-syntax-ns#"}
_XMP = {"title": "dc:title//rdf:li", "author": "dc:creator//rdf:li", "subject": "dc:description//rdf:li",
        "keywords": "pdf:Keywords", "creator": "xmp:CreatorTool", "producer": "pdf:Producer",
        "creationDate": "xmp:CreateDate", "modificationDate": "xmp:ModifyDate"}
_INFO = {"title": b"/Title", "author": b"/Author", "subject": b"/Subject", "keywords": b"/Keywords", "creator": b"/Creator",
         "producer": b"/Producer", "creationDate": b"/CreationDate", "modificationDate": b"/ModDate"}


def packet_fields(packet):
    root = ElementTree.fromstring(packet.partition(b"?>\n")[2].rpartition(b"<?xpacket")[0].strip())
    out = {}
    for field, path in _XMP.items():
        found = root.find(".//" + path, _NS)
        if found is not None:
            out[field] = found.text
    return out, root


def info_value(body, key):
    """A string value of a dictionary: PDFDocEncoding for ASCII, or UTF-16 with its mark."""
    found = re.search(rb"%s \(((?:[^()\\]|\\.)*)\)" % re.escape(key), body, re.S)
    if not found:
        return None
    text = re.sub(rb"\\([0-7]{3}|.)", lambda m: bytes([int(m.group(1), 8)]) if len(m.group(1)) == 3 else
                  (b"\r" if m.group(1) == b"r" else m.group(1)), found.group(1), flags=re.S)
    return text[2:].decode("utf-16-be") if text.startswith(b"\xfe\xff") else text.decode("ascii")


def same_moment(info_date, xmp_date):
    """Two dates as instants: `D:20260831000000Z` and `2026-08-31T00:00:00Z`."""
    import datetime
    digits = re.match(r"D:(\d{14})Z$", info_date).group(1)
    ours = datetime.datetime.strptime(digits, "%Y%m%d%H%M%S").replace(tzinfo=datetime.timezone.utc)
    return ours == datetime.datetime.fromisoformat(xmp_date.replace("Z", "+00:00"))


def check_metadata(claim, name, label, data, bodies, pages):
    trailer = data[data.rindex(b"trailer"):]
    claim(name, value_ref(trailer, b"/Info") == label["infoObject"], "/Info is not the label's")
    info = {}
    if label["infoObject"] is not None:
        body = bodies[label["infoObject"]]
        info = {field: info_value(body, key) for field, key in _INFO.items() if info_value(body, key) is not None}
        import pdfbuild
        for key, value in label["customInfo"].items():
            claim(name, info_value(body, pdfbuild.name(key)) == value, "custom key %r is not %r" % (key, value))
    claim(name, info == (label["info"] or {}), "/Info says %s" % info)
    catalog = bodies[int(re.search(rb"/Root (\d+) 0 R", trailer).group(1))]
    claim(name, value_ref(catalog, b"/Metadata") == label["metadataObject"], "/Metadata is not the label's")
    if label["metadataObject"] is None:
        return
    packet = raw(bodies[label["metadataObject"]])
    claim(name, sha(packet) == label["packetSha256"] and b"/Filter" not in head(bodies[label["metadataObject"]]),
          "the packet is not the label's, stored plainly")
    if label.get("malformed"):
        try:
            packet_fields(packet)
            claim(name, False, "its packet parses -- it exists not to")
        except (ElementTree.ParseError, ValueError):
            pass
        if "entity" in label:
            claim(name, b"<!ENTITY %s SYSTEM" % label["entity"].encode() in packet
                  and b"&%s;" % label["entity"].encode() in packet, "no entity declared and used")
        return
    fields, _ = packet_fields(packet)
    claim(name, fields == label["xmp"], "the packet says %s" % fields)
    differ = [f for f in _INFO if f in info and f in fields
              and not (same_moment(info[f], fields[f]) if f.endswith("Date") else info[f] == fields[f])]
    claim(name, differ == label["disagree"], "they disagree in %s" % differ)
    for text in label.get("mustSurvive", []):
        claim(name, text.encode("utf-8") in packet, "%r is not in the packet" % text[:40])


def check_conform(claim, name, label, data, bodies, pages):
    everything = fc.decoded(data)
    target = label["target"]
    fonts = [b for b in bodies.values() if b"/Type /Font " in b]
    claim(name, bool(fonts) and all(b"/FontDescriptor " in b for b in fonts)
          and everything.count(b"/Type /FontDescriptor") == everything.count(b"/FontFile2 "), "a font is not embedded")
    claim(name, data[8:10] == b"\n%" and min(data[10:14]) > 127, "no binary comment after the header")
    claim(name, b"/ID [ <" in data and b"/Encrypt" not in data, "no /ID, or encrypted")
    claim(name, b"/JavaScript" not in everything and b"/OutputIntents " in everything, "a script, or no output intent")
    if target.startswith("PDF/A"):
        part = target[6]
        claim(name, b"<pdfaid:part>%s</pdfaid:part>" % part.encode() in data
              and b"<pdfaid:conformance>B</pdfaid:conformance>" in data, "its packet claims another part")
        claim(name, b"/DestOutputProfile " in everything and b"/S /GTS_PDFA1" in everything, "no PDF/A output profile")
        packet = raw(next(b for b in bodies.values() if b"/Type /Metadata" in b))
        fields, _ = packet_fields(packet)
        info = next(b for b in bodies.values() if b"/CreationDate" in b and b"/Producer" in b)
        claim(name, all(same_moment(info_value(info, _INFO[f]), v) if f.endswith("Date") else info_value(info, _INFO[f]) == v
                        for f, v in fields.items()), "its two halves of metadata disagree")
        if part == "1":
            claim(name, data.startswith(b"%PDF-1.4") and not re.search(rb"/ObjStm|/SMask|/ca |/CA |/BM |/Group|/EmbeddedFiles|/XRef",
                                                                      everything), "something part 1 forbids")
        elif part == "2":
            claim(name, b"/Type /ObjStm" in data and b"/BM /Multiply" in everything and b"/ca 0.7" in everything,
                  "not what part 2 adds")
        else:
            claim(name, b"/AFRelationship /Data" in data and b"/AF [" in data and b"(items.csv)" in data, "no attached data")
    else:
        claim(name, all(b"/TrimBox" in bodies[p] for p in pages) and b"/S /GTS_PDFX" in everything, "no /TrimBox or PDF/X intent")
        content = page_contents(bodies, pages[0])
        ops = {t["op"] for t in tokens(content)[0]}
        claim(name, not ops & {"rg", "RG"}, "it paints in RGB")
        if target == "PDF/X-1a":
            claim(name, b"/GTS_PDFXVersion (PDF/X-1a:2003)" in data and b"/RegistryName" in data and {"k", "scn"} <= ops
                  and not re.search(rb"/ca |/SMask|/Group", everything), "not PDF/X-1a's shape")
        else:
            claim(name, b"<pdfxid:GTS_PDFXVersion>PDF/X-4</pdfxid:GTS_PDFXVersion>" in data and b"/DestOutputProfile " in data
                  and b"/ca 0.5" in data, "not PDF/X-4's shape")


def check_flow(claim, name, label, data, bodies, pages):
    claim(name, len(pages) == len(label["pages"]), "%d pages" % len(pages))
    by_item = {}
    for entry in label["pages"]:
        shown = fc._shown_strings(bodies, bodies[pages[entry["index"]]])
        text = re.sub(r"\\(.)", r"\1", "".join(s.decode("latin-1") for s in shown))
        claim(name, text == "".join(line["text"] for line in entry["lines"]), "page %d shows other text" % entry["index"])
        for line in entry["lines"]:
            by_item.setdefault(line["item"], []).append(line["text"])
    for item in label["flow"]:
        lines = by_item.get(item["id"], [])
        if item["kind"] == "table":
            claim(name, lines == [c["text"] for c in item["cells"] if c["text"]], "table %d's cells are not drawn" % item["id"])
            places = [(r, c) for cell in item["cells"] for r in range(cell["row"], cell["row"] + cell["rowSpan"])
                      for c in range(cell["column"], cell["column"] + cell["columnSpan"])]
            claim(name, sorted(places) == [(r, c) for r in range(item["rows"]) for c in range(item["columns"])],
                  "table %d's spans do not tile its grid" % item["id"])
        elif item["kind"] == "picture":
            claim(name, sha(raw(bodies[item["object"]])) == item["encodedSha256"], "picture %s is another" % item["name"])
        else:
            if item["kind"] == "listItem":
                claim(name, lines[:1] == [item["marker"]], "a list item has another marker")
                lines = lines[1:]
            claim(name, " ".join(lines) == item["text"] and "".join(r["text"] for r in item["runs"]) == item["text"]
                  if "runs" in item else lines == [item["text"]], "item %d is drawn as %r" % (item["id"], " ".join(lines)[:60]))
            if "link" in item:
                claim(name, b"/URI (%s)" % item["link"].encode() in data, "no link to %s" % item["link"])


def check_paper(claim, name, label, data, bodies, pages):
    """Stage 8 guide I-57, I-58, I-62, I-63: each of the paper's faults is in the bytes where its label says -- read
    from the file, never from the generator."""
    claim(name, len(pages) == len(label["pages"]) == 3, "%d pages" % len(pages))
    contents = [page_contents(bodies, page) for page in pages]
    # I-57: one glyph shown in a face whose descriptor declares a descent of -960, on the tight page.
    tight = label["tight"]
    deep = [n for n, b in bodies.items() if b"/FontDescriptor" in head(b) and b"/Descent %d" % tight["descent"] in head(b)]
    claim(name, len(deep) == 1, "%d descriptors declare a descent of %d" % (len(deep), tight["descent"]))
    claim(name, b"/F9 10 Tf" in contents[tight["page"]] and b"\\327" in contents[tight["page"]], "no glyph in the deep face")
    claim(name, len(tight["lines"]) == 4, "%d tight lines" % len(tight["lines"]))
    # I-58: a jump, its destination the third page's object; and two links over the halves of one address.
    links = {n: b for n, b in fc.annotation_bodies(data).items() if b"/Subtype /Link" in b}
    jumps = [b for b in links.values() if b"/S /GoTo" in b]
    jump = [i["jump"] for i in label["flow"] if "jump" in i][0]
    claim(name, len(jumps) == 1 and b"/D [%d 0 R /XYZ" % pages[jump["target"]["page"]] in jumps[0], "the jump does not land on its page")
    address = [i["address"] for i in label["flow"] if "address" in i][0]
    halves = [b for b in links.values() if b"/URI (%s)" % address["uri"].encode() in b]
    claim(name, len(halves) == len(address["halves"]) == 2, "%d links to the address" % len(halves))
    # I-62: a form drawn on its page, holding the paths and the words its label lists.
    figure = label["figure"]
    forms = [n for n, b in bodies.items() if b"/Subtype /Form" in head(b)]
    claim(name, len(forms) == 1 and b"/Figure Do" in contents[figure["page"]], "%d forms" % len(forms))
    if forms:
        drawn = decode(bodies[forms[0]]) or b""
        paths = len(re.findall(rb"(?:\bre f|\bl S|\bc S)\b", drawn))
        claim(name, paths == figure["paths"], "the form draws %d paths" % paths)
        claim(name, all(b"(%s) Tj" % w.encode() in drawn for w in figure["words"]), "the form lacks its words")
    # I-63: the read words, invisible, over the scan.
    invisible = label["invisible"]
    claim(name, b"3 Tr" in contents[invisible["page"]] and b"(%s) Tj" % invisible["text"].encode() in contents[invisible["page"]],
          "the read words are not set invisibly")


def check_comments(claim, name, label, data, bodies, pages):
    import pdfbuild
    comments = {n: b for n, b in fc.annotation_bodies(data).items() if b"/T (" in b and b"/StateModel" not in b}
    replies = [n for n, b in comments.items() if b"/IRT " in b]
    wanted = label["comments"]
    claim(name, (len(comments), len(replies), len(comments) - len(replies)) == (wanted["total"], wanted["replies"], wanted["topLevel"]),
          "%d comments, %d of them replies" % (len(comments), len(replies)))
    by = {}
    for body in comments.values():
        author = info_value(body, b"/T")
        by[author] = by.get(author, 0) + 1
    claim(name, by == wanted["byAuthor"], "by author: %s" % by)
    crowded = [n for n in fc._refs_in(bodies[pages[wanted["crowdedPage"]]], b"/Annots") if n in comments]
    claim(name, len(crowded) == 8 and not set(crowded) & set(replies), "the crowded page has %d" % len(crowded))
    undrawable = [n for n, b in comments.items() if pdfbuild.utf16(wanted["undrawable"]["text"]) in b]
    claim(name, len(undrawable) == 1 and undrawable[0] in fc._refs_in(bodies[pages[wanted["undrawable"]["page"]]], b"/Annots"),
          "the Cyrillic comment is not on its page")


def check_conform_bad(claim, name, label, data, bodies, pages, base):
    """Stage 8 T10: a bad file is its good twin with ONE fault, and its label says where -- the object, its page, and a
    byte pattern the fault left. Each claim read from the two files' bytes, never from the checker or the generator."""
    rule = name.replace("export/conform/bad-", "").replace(".pdf", "")
    claim(name, label.get("rule") == rule, "its label names rule %r" % label.get("rule"))
    claim(name, label.get("target") in ("PDF/A-1b", "PDF/A-2b", "PDF/A-3b", "PDF/X-1a", "PDF/X-4"), "no target")
    if base is None:
        claim(name, False, "its good twin %s is missing" % label.get("base"))
        return
    claim(name, data != base, "it is byte for byte its good twin")
    everything, twin = fc.decoded(data), fc.decoded(base)
    present, absent = label.get("present"), label.get("absent")
    if present:
        claim(name, present.encode("latin-1") in everything and present.encode("latin-1") not in twin,
              "%r is not something it has and its twin does not" % present)
    if absent:
        claim(name, absent.encode("latin-1") not in everything and absent.encode("latin-1") in twin,
              "%r is not something its twin has and it does not" % absent)
    culprit, page = label.get("object"), label.get("page")
    claim(name, culprit == -1 or culprit in bodies, "object %r is not in the file" % culprit)
    claim(name, page == -1 or 0 <= page < len(pages), "page %r is not in the file" % page)
    if not present and not absent:
        # The fault is IN the object: it differs from the twin's object of that number.
        twins = fc.objects(base)
        claim(name, culprit in bodies and bodies[culprit] != twins.get(culprit), "object %r is its twin's" % culprit)


def family(name):
    name = name.replace("export/", "")
    if name.startswith("conform/bad-"):
        return check_conform_bad
    if name.startswith("conform/"):
        return check_conform
    if name.startswith("meta-"):
        return check_metadata
    if name.startswith("fonts-"):
        return check_fonts
    return {"images-every-kind.pdf": check_images, "image-jbig2.pdf": check_images, "operators.pdf": check_operators,
            "dead-weight.pdf": check_dead_weight, "flatten-annots.pdf": check_annots, "flatten-fields.pdf": check_fields,
            "flatten-need-appearances.pdf": check_fields, "transparent-page.pdf": check_transparent, "report.pdf": check_flow,
            "invoice.pdf": check_flow, "slides.pdf": check_flow, "comments-many.pdf": check_comments, "paper.pdf": check_paper}[name]


def check(files):
    """{relative path: bytes} -> problems, one "FAULT" line each."""
    problems = []

    def claim(name, condition, what):
        if not condition:
            problems.append("FAULT     %s -- %s" % (name, what))

    labels = {k: json.loads(v.decode("utf-8")) for k, v in files.items() if k.startswith("labels/export-")}
    claim("labels/", len(labels) == LABELS, "%d export labels, expected %d" % (len(labels), LABELS))
    for _, label in sorted(labels.items()):
        name = label["file"]
        data = files.get(name)
        if data is None:
            claim(name, False, "the fixture is missing")
            continue
        try:
            bodies = fc.objects(data)
            _, pages = fc._page_tree(bodies, data)
            if name.startswith("export/conform/bad-"):
                check_conform_bad(claim, name, label, data, bodies, pages, files.get(label.get("base", "")))
            else:
                family(name)(claim, name, label, data, bodies, pages)
        except (KeyError, ValueError, AttributeError, IndexError, TypeError, AssertionError, zlib.error) as error:
            claim(name, False, "could not be read as its label describes it: %s: %s" % (type(error).__name__, error))
    return problems
