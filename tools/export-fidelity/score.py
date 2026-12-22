#!/usr/bin/env python3
"""tools/export-fidelity/score.py -- an export read back and held to its label. Stage 8 T14 (`Stage8-SaveExport-Plan.md`
D8-26, D8-27; `Stage8-SaveExport-Testing-Guide.md` §3.2, A-83 ... A-86).

THE STANDARD LIBRARY ONLY, and no line shared with the writers (§3.2: "shares no code with either engine"). Each format
is read here by its own reader -- `html.parser` for HTML, a tokenizer of RTF's grammar written for this file, the flow
document's JSON dump, plain text by its blank lines and tabs -- into one shape: blocks, each a kind (heading and its
level, paragraph, list item, table and its cells, picture and its pixels) with its runs where the format carries them.
The label (`corpus/labels/<name>.json`) is read into the same shape, and §3.2's rows are measured between the two.

THE ROWS, as §3.2 words them, and how each is measured here:
  * TEXT: character F1 of the output's text against the label's, the label's in its reading order. Both NFC, every run
    of white space one space, page furniture (header and footer) out of the label's. Aligned by words first and by
    characters inside the words that differ, so 24,000 characters align in well under a second.
  * PARAGRAPHS: F1 of the block boundaries, a boundary of the output counted where the alignment puts it on one of
    the label's, a character either way.
  * READING ORDER: Kendall's tau-b between each labelled block's place in the label and where the alignment finds
    its first character in the output. A block not found is left out, and counted.
  * TABLES: labelled cells whose text, row, column and spans are all right (recall). Stage 5's labels name a table's
    rows, columns and lines but no cell: a labelled line is right there when it is one cell's text in a table of the
    labelled shape -- the most those labels can say.
  * RUNS: aligned characters whose weight, slant and size (within 0.5 pt) are right. Stage 5's labels say a line's
    size only, so there only the size is held. A format with no runs (plain text) has no figure.
  * HEADINGS AND LISTS: F1 over labelled headings (text and level -- Stage 5's `headline`, which has no level, by text)
    and labelled list items (text and membership).
  * PICTURES: labelled pictures present at their native pixels -- read from the picture's own bytes (a PNG's IHDR, a
    JPEG's SOF), never from what the writer says of it.

THE STRUCTURAL CHECKS that are not measurements, each a failure (A-84 ... A-86): HTML -- every element closed and
nested, no `<script>`, no event attribute, no `javascript:` address, every `src` and `href` resolving (a picture to a
file there, a link to a web, mail or FTP address); RTF -- seven-bit bytes, groups balanced, every `\\u` read back to the
character the label has; plain text -- UTF-8 that decodes, and, with the layout kept, each labelled column's left edge at
one character column.

Usage:
  score.py <dir>                the manifest `[A-83-files]` wrote; prints every figure and writes <dir>/scores.json.
                                Exit 0: every file read and every structural check held -- a figure below its bar is
                                RECORDED, not failed (A-83). Exit 1: a check failed. Exit 2: a file could not be read.
  score.py --self-test          the planted faults this judge must find, and a clean set it must pass (convention 7).
"""

import base64
import html.parser
import json
import math
import os
import re
import struct
import sys
import unicodedata
from difflib import SequenceMatcher

BARS = {"text": 0.99, "paragraphs": 0.90, "order": 0.98, "tables": 0.95, "runs": 0.95, "headings": 0.90, "pictures": 1.00}
ROWS = ["text", "paragraphs", "order", "tables", "runs", "headings", "pictures"]

HERE = os.path.dirname(os.path.abspath(__file__))
CORPUS = os.path.normpath(os.path.join(HERE, "..", "..", "corpus"))


# ----------------------------------------------------------------------------------------------------------------------
# The common shape
# ----------------------------------------------------------------------------------------------------------------------

def block(kind, text="", runs=None, level=0, cells=None, rows=0, columns=0, width=0, height=0, ordered=False):
    return {"kind": kind, "text": text, "runs": runs, "level": level, "cells": cells or [], "rows": rows,
            "columns": columns, "width": width, "height": height, "ordered": ordered}


def norm(text):
    return re.sub(r"\s+", " ", unicodedata.normalize("NFC", text)).strip()


def run(text, bold=None, italic=None, size=None):
    return {"text": text, "bold": bold, "italic": italic, "size": size}


# ----------------------------------------------------------------------------------------------------------------------
# Pictures' own sizes
# ----------------------------------------------------------------------------------------------------------------------

def picture_size(data):
    """(width, height) from a PNG's IHDR or a JPEG's SOF; None for anything else."""
    if data[:8] == b"\x89PNG\r\n\x1a\n" and data[12:16] == b"IHDR":
        return struct.unpack(">II", data[16:24])
    if data[:2] == b"\xff\xd8":
        at = 2
        while at + 4 <= len(data):
            if data[at] != 0xFF:
                at += 1
                continue
            marker = data[at + 1]
            if marker in (0xD8, 0x01) or 0xD0 <= marker <= 0xD7:
                at += 2
                continue
            length = struct.unpack(">H", data[at + 2:at + 4])[0]
            if marker in (0xC0, 0xC1, 0xC2, 0xC3, 0xC5, 0xC6, 0xC7, 0xC9, 0xCA, 0xCB, 0xCD, 0xCE, 0xCF):
                height, width = struct.unpack(">HH", data[at + 5:at + 9])
                return width, height
            at += 2 + length
    return None


# ----------------------------------------------------------------------------------------------------------------------
# Labels
# ----------------------------------------------------------------------------------------------------------------------

def read_label(path):
    with open(path, encoding="utf-8") as f:
        label = json.load(f)
    blocks = []
    if "flow" in label:   # Stage 8's: the flow as written, its reading order named
        by_id = {item["id"]: item for item in label["flow"]}
        order = label.get("readingOrder") or [item["id"] for item in label["flow"]]
        for at in order:
            item = by_id[at]
            kind = item["kind"]
            if kind in ("header", "footer"):
                continue
            runs = [run(r["text"], r.get("bold"), r.get("italic"), r.get("size")) for r in item.get("runs", [])] or None
            if kind == "heading":
                blocks.append(block("heading", item["text"], runs, level=item.get("level", 1)))
            elif kind == "paragraph":
                blocks.append(block("paragraph", item["text"], runs))
            elif kind == "listItem":
                blocks.append(block("listItem", item["text"], runs, ordered=item.get("ordered", False)))
            elif kind == "table":
                cells = [{"row": c["row"], "column": c["column"], "rowSpan": c.get("rowSpan", 1),
                          "columnSpan": c.get("columnSpan", 1), "text": c["text"]} for c in item["cells"]]
                text = " ".join(c["text"] for c in sorted(cells, key=lambda c: (c["row"], c["column"])) if c["text"])
                blocks.append(block("table", text, cells=cells, rows=item["rows"], columns=item["columns"]))
            elif kind == "picture":
                blocks.append(block("picture", width=item["width"], height=item["height"]))
        return {"blocks": blocks, "stage5": False}
    # Stage 5's: lines, blocks by role, and the order of the blocks, page by page.
    for page in label["pages"]:
        lines = {line["id"]: line for line in page["lines"]}
        joins = {}
        for h in page.get("hyphenation", []):
            joins[h["lines"][0]] = h["joins"]
        by_id = {b["id"]: b for b in page["blocks"]}
        tables = list(page.get("tables", []))
        for at in page["order"]:
            b = by_id[at]
            role = b["role"]
            if role in ("header", "footer"):
                continue
            text = ""
            runs = []
            for index, line_id in enumerate(b["lines"]):
                line = lines[line_id]
                piece = line["text"]
                if index > 0:
                    previous = b["lines"][index - 1]
                    if joins.get(previous) is True and text.endswith("-"):
                        text = text[:-1]
                        runs[-1]["text"] = runs[-1]["text"][:-1]
                    elif joins.get(previous) is False:
                        pass
                    else:
                        text += " "
                        runs[-1]["text"] += " "
                text += piece
                runs.append(run(piece, None, None, line.get("size")))
            if role == "headline":
                blocks.append(block("heading", text, runs, level=0))
            elif role == "list-item":
                blocks.append(block("listItem", text, runs))
            elif role == "table":
                shape = tables.pop(0) if tables else {"rows": 0, "cols": 0}
                cells = [{"text": lines[i]["text"]} for i in b["lines"]]
                blocks.append(block("table", " ".join(c["text"] for c in cells), runs, cells=cells, rows=shape["rows"],
                                    columns=shape["cols"]))
            else:
                blocks.append(block("paragraph", text, runs))
    return {"blocks": blocks, "stage5": True}


# ----------------------------------------------------------------------------------------------------------------------
# Readers, one per format
# ----------------------------------------------------------------------------------------------------------------------

def read_flow(path, picture_files):
    with open(path, encoding="utf-8") as f:
        flow = json.load(f)
    blocks = []
    pictures = iter(picture_files)
    for b in flow["blocks"]:
        kind = b["kind"]
        runs = [run(r["text"], r["bold"], r["italic"], r["size"]) for r in b.get("runs", [])]
        text = "".join(r["text"] for r in runs)
        if kind == "heading":
            blocks.append(block("heading", text, runs, level=b["level"]))
        elif kind == "paragraph":
            blocks.append(block("paragraph", text, runs))
        elif kind == "listItem":
            blocks.append(block("listItem", text, runs, ordered=b.get("ordered", False)))
        elif kind == "table":
            cells = []
            for c in b["cells"]:
                cells.append({"row": c["row"], "column": c["column"], "rowSpan": c["rowSpan"], "columnSpan": c["columnSpan"],
                              "text": "".join(r["text"] for r in c["runs"]),
                              "runs": [run(r["text"], r["bold"], r["italic"], r["size"]) for r in c["runs"]]})
            blocks.append(table_block(cells, b["rows"], b["columns"]))
        elif kind == "picture":
            path_of = next(pictures, None)
            size = None
            if path_of is not None:
                with open(path_of, "rb") as f:
                    size = picture_size(f.read())
            blocks.append(block("picture", width=size[0] if size else 0, height=size[1] if size else 0))
    return blocks, []


def table_block(cells, rows, columns):
    ordered = sorted(cells, key=lambda c: (c["row"], c["column"]))
    runs = []
    for c in ordered:
        if not c.get("runs"):
            continue
        if runs:
            runs.append(run(" "))
        runs.extend(c["runs"])
    text = " ".join(c["text"] for c in ordered if c["text"])
    return block("table", text, runs or None, cells=ordered, rows=rows, columns=columns)


ORDERED_MARKER = re.compile(r"^(\d{1,3}|[a-zA-Z]|[ivxlc]{1,6})[.)]$")
ANY_MARKER = re.compile(r"^([\u2022\u2023\u25E6\u2043\u2219\u25AA\u25CF\u25CB\u2013\u2014*-]|\d{1,3}[.)]|[a-z][.)]|[A-Z]\)|[ivxlc]{1,6}[.)]) (.*)$",
                        re.S)


def read_text(path):
    raw = open(path, "rb").read()
    problems = []
    try:
        text = raw.decode("utf-8")
    except UnicodeDecodeError as error:
        return [], ["not UTF-8: %s" % error]
    if raw.startswith(b"\xef\xbb\xbf"):
        problems.append("a byte-order mark")
    blocks = []
    for chunk in re.split(r"(?:\r?\n){2,}", text.replace("\f", "\r\n\r\n")):
        chunk = chunk.strip("\r\n")
        if not chunk.strip():
            continue
        lines = chunk.split("\r\n") if "\r\n" in chunk else chunk.split("\n")
        if any("\t" in line for line in lines):
            cells = []
            for r, line in enumerate(lines):
                for c, cell in enumerate(line.split("\t")):
                    if cell:
                        cells.append({"row": r, "column": c, "rowSpan": 1, "columnSpan": 1, "text": cell})
            blocks.append(table_block(cells, len(lines), max(len(line.split("\t")) for line in lines)))
            continue
        one = " ".join(lines)
        marker = ANY_MARKER.match(one)
        if marker:
            blocks.append(block("listItem", marker.group(2), ordered=bool(ORDERED_MARKER.match(marker.group(1)))))
        else:
            blocks.append(block("paragraph", one))
    return blocks, problems


class HtmlReader(html.parser.HTMLParser):
    VOID = {"meta", "img", "br", "hr", "link", "input", "col", "area", "base", "wbr", "source"}
    EVENT = re.compile(r"^on[a-z]+$")

    def __init__(self, folder):
        super().__init__(convert_charrefs=True)
        self.folder = folder
        self.stack = []
        self.problems = []
        self.blocks = []
        self.current = None       # the block being read
        self.styles = []          # (bold, italic, size) for each open inline or block element
        self.table = None
        self.cell = None
        self.row = -1
        self.occupied = set()
        self.in_title = False
        self.in_style = False

    def style(self):
        bold = any(s[0] for s in self.styles)
        italic = any(s[1] for s in self.styles)
        size = None
        for s in self.styles:
            if s[2] is not None:
                size = s[2]
        return bold, italic, size

    def handle_starttag(self, tag, attrs):
        attrs = dict(attrs)
        if tag == "script":
            self.problems.append("a <script> element")
        for name, value in attrs.items():
            if self.EVENT.match(name):
                self.problems.append("an event attribute %s" % name)
            if name in ("href", "src") and value is not None and value.strip().lower().startswith(("javascript:", "vbscript:")):
                self.problems.append("a script address in %s" % name)
        if tag == "a" and "href" in attrs and not re.match(r"^(https?://|mailto:|ftp://)", attrs["href"] or "", re.I):
            self.problems.append("a link that does not resolve: %r" % attrs["href"])
        if tag not in self.VOID:
            self.stack.append(tag)
        size = None
        m = re.search(r"font-size:\s*([0-9.]+)pt", attrs.get("style") or "")
        if m:
            size = float(m.group(1))
        bold = tag in ("b", "strong")
        italic = tag in ("i", "em")
        if tag not in self.VOID:
            self.styles.append((bold, italic, size))
        if tag == "title":
            self.in_title = True
        if tag == "style":
            self.in_style = True
        if tag in ("h1", "h2", "h3", "h4", "h5", "h6"):
            self.current = block("heading", "", [], level=int(tag[1]))
        elif tag == "p":
            self.current = block("paragraph", "", [])
        elif tag == "li":
            self.current = block("listItem", "", [], ordered=self.stack[-2:-1] == ["ol"])
        elif tag == "table":
            self.table = {"cells": [], "rows": 0, "columns": 0}
            self.row = -1
            self.occupied = set()
        elif tag == "tr" and self.table is not None:
            self.row += 1
        elif tag == "td" and self.table is not None:
            column = 0
            while (self.row, column) in self.occupied:
                column += 1
            across = int(attrs.get("colspan") or 1)
            down = int(attrs.get("rowspan") or 1)
            for r in range(down):
                for c in range(across):
                    self.occupied.add((self.row + r, column + c))
            self.cell = {"row": self.row, "column": column, "rowSpan": down, "columnSpan": across, "text": "", "runs": []}
            self.current = self.cell
        elif tag == "img":
            src = attrs.get("src") or ""
            data = None
            if src.startswith("data:"):
                head, _, payload = src.partition(",")
                if ";base64" in head:
                    data = base64.b64decode(payload)
            elif re.match(r"^[a-z]+:", src, re.I):
                self.problems.append("a picture not in the file or beside it: %r" % src)
            else:
                from urllib.parse import unquote
                path = os.path.join(self.folder, unquote(src))
                if not os.path.isfile(path):
                    self.problems.append("a picture that does not resolve: %r" % src)
                else:
                    data = open(path, "rb").read()
            size = picture_size(data) if data else None
            self.blocks.append(block("picture", width=size[0] if size else 0, height=size[1] if size else 0))

    def handle_endtag(self, tag):
        if tag in self.VOID:
            return
        if not self.stack or self.stack[-1] != tag:
            self.problems.append("</%s> closes %s" % (tag, "<%s>" % self.stack[-1] if self.stack else "nothing"))
            if tag in self.stack:
                while self.stack and self.stack[-1] != tag:
                    self.stack.pop()
                    self.styles.pop()
            else:
                return
        self.stack.pop()
        self.styles.pop()
        if tag == "title":
            self.in_title = False
        if tag == "style":
            self.in_style = False
        if tag in ("h1", "h2", "h3", "h4", "h5", "h6", "p", "li") and self.current is not None and self.cell is None:
            self.blocks.append(self.current)
            self.current = None
        elif tag == "td" and self.cell is not None:
            self.table["cells"].append(self.cell)
            self.cell = None
            self.current = None
        elif tag == "table" and self.table is not None:
            cells = self.table["cells"]
            rows = max((c["row"] + c["rowSpan"] for c in cells), default=0)
            columns = max((c["column"] + c["columnSpan"] for c in cells), default=0)
            self.blocks.append(table_block(cells, rows, columns))
            self.table = None

    def handle_data(self, data):
        if self.in_title or self.in_style or self.current is None:
            return
        bold, italic, size = self.style()
        data = re.sub(r"\s+", " ", data)
        self.current["text"] += data
        self.current["runs"].append(run(data, bold, italic, size))

    def close(self):
        super().close()
        for tag in self.stack:
            self.problems.append("<%s> never closed" % tag)


def read_html(path):
    raw = open(path, "rb").read()
    try:
        text = raw.decode("utf-8")
    except UnicodeDecodeError as error:
        return [], ["not UTF-8: %s" % error]
    reader = HtmlReader(os.path.dirname(path))
    reader.feed(text)
    reader.close()
    problems = list(reader.problems)
    if not text.lstrip().lower().startswith("<!doctype html>"):
        problems.append("no <!DOCTYPE html>")
    if '<meta charset="utf-8">' not in text.lower():
        problems.append("no UTF-8 charset said")
    return reader.blocks, problems


# --- RTF -------------------------------------------------------------------------------------------------------------

RTF_TOKEN = re.compile(rb"\\([a-zA-Z]+)(-?\d+)? ?|\\'([0-9a-fA-F]{2})|\\([^a-zA-Z])|([{}])|([\r\n]+)|([^\\{}\r\n]+)")
RTF_SKIP = {"fonttbl", "colortbl", "stylesheet", "info", "listtable", "listoverridetable", "generator", "fldinst",
            "listtext", "pntext", "themedata", "colorschememapping", "latentstyles", "datastore", "xmlnstbl", "rsidtbl"}


def read_rtf(path):
    raw = open(path, "rb").read()
    problems = []
    if any(b > 0x7F for b in raw):
        problems.append("a byte past seven bits")
    depth = 0
    blocks = []
    state = {"b": False, "i": False, "fs": 24, "skip": False, "uc": 1, "outline": None, "list": False, "intbl": False}
    stack = []
    para = {"text": "", "runs": []}
    pict = None
    skip_next = 0
    table = None        # {"rows": [...]} while rows are read
    row_cells = []      # the current row's cell texts and runs
    row_defs = []       # the current row's \\cellx with their merges
    pending_def = {}
    first_in_group = False

    def flush_paragraph(kind_override=None):
        nonlocal para
        text = para["text"]
        if state["intbl"]:
            return
        if text.strip() or kind_override:
            if state["outline"] is not None:
                blocks.append(block("heading", text, para["runs"], level=state["outline"] + 1))
            elif state["list"]:
                blocks.append(block("listItem", text, para["runs"]))
            else:
                blocks.append(block("paragraph", text, para["runs"]))
        para = {"text": "", "runs": []}

    def add_text(text):
        if state["skip"] or pict is not None:
            return
        para["text"] += text
        para["runs"].append(run(text, state["b"], state["i"], state["fs"] / 2.0))

    def end_table():
        nonlocal table
        if table is None:
            return
        cells = []
        open_down = {}
        for r, row in enumerate(table["rows"]):
            c = 0
            for definition, content in row:
                merge_across = definition.get("clmrg")
                merge_down = definition.get("clvmrg")
                if merge_across:
                    if cells:
                        cells[-1]["columnSpan"] += 1
                    c += 1
                    continue
                if merge_down:
                    owner = open_down.get(c)
                    if owner is not None:
                        owner["rowSpan"] += 1
                    c += 1
                    continue
                cell = {"row": r, "column": c, "rowSpan": 1, "columnSpan": 1, "text": content["text"], "runs": content["runs"]}
                cells.append(cell)
                if definition.get("clvmgf"):
                    open_down[c] = cell
                c += 1
        rows = len(table["rows"])
        columns = max((len(row) for row in table["rows"]), default=0)
        blocks.append(table_block(cells, rows, columns))
        table = None

    for m in RTF_TOKEN.finditer(raw):
        word, number, hexbyte, symbol, brace, newline, text = m.groups()
        if brace == b"{":
            stack.append(dict(state))
            depth += 1
            first_in_group = True
            continue
        if brace == b"}":
            depth -= 1
            if depth < 0:
                problems.append("a group closed that was never opened")
                depth = 0
            if pict is not None and len(stack) == pict["depth"]:
                data = bytes.fromhex(re.sub(rb"\s+", b"", pict["hex"]).decode("ascii"))
                size = picture_size(data)
                blocks.append(block("picture", width=size[0] if size else 0, height=size[1] if size else 0))
                pict = None
            if stack:
                state = stack.pop()
            first_in_group = False
            continue
        if newline is not None:
            continue
        if pict is not None and text is not None:
            pict["hex"] += text
            continue
        if word is not None:
            word = word.decode("ascii")
            value = int(number) if number is not None else None
            if first_in_group and word in RTF_SKIP:
                state["skip"] = True
            first_in_group = False
            if word == "pict":
                pict = {"hex": b"", "depth": len(stack)}
                continue
            if word == "u":
                code = value if value >= 0 else value + 65536
                add_text(chr(code) if not 0xD800 <= code <= 0xDFFF else ("\0" + chr(code)))
                skip_next = state["uc"]
                continue
            if word == "uc":
                state["uc"] = value
            elif word == "b":
                state["b"] = value != 0
            elif word == "i":
                state["i"] = value != 0
            elif word == "fs":
                state["fs"] = value
            elif word == "plain":
                state["b"] = False
                state["i"] = False
                state["fs"] = 24
            elif word == "pard":
                state["outline"] = None
                state["list"] = False
                state["intbl"] = False
            elif word == "outlinelevel":
                state["outline"] = value
            elif word == "ls":
                state["list"] = True
            elif word == "intbl":
                state["intbl"] = True
            elif word == "par":
                if table is not None and not state["intbl"]:
                    end_table()
                flush_paragraph()
            elif word == "line":
                add_text(" ")
            elif word == "tab":
                add_text("\t")
            elif word == "page":
                pass
            elif word == "trowd":
                if table is None:
                    table = {"rows": []}
                row_defs = []
                row_cells = []
                pending_def = {}
            elif word in ("clmgf", "clmrg", "clvmgf", "clvmrg"):
                pending_def[word] = True
            elif word == "cellx":
                row_defs.append(pending_def)
                pending_def = {}
            elif word == "cell":
                row_cells.append(para)
                para = {"text": "", "runs": []}
            elif word == "row":
                table["rows"].append(list(zip(row_defs, row_cells + [{"text": "", "runs": []}] * (len(row_defs) - len(row_cells)))))
                row_cells = []
            continue
        if hexbyte is not None:
            if skip_next:
                skip_next -= 1
                continue
            add_text(bytes([int(hexbyte, 16)]).decode("cp1252", errors="replace"))
            continue
        if symbol is not None:
            ch = symbol.decode("latin-1")
            if ch in "\\{}":
                if skip_next:
                    skip_next -= 1
                    continue
                add_text(ch)
            elif ch == "*":
                state["skip"] = True
            elif ch == "~":
                add_text("\u00a0")
            continue
        if text is not None:
            t = text.decode("latin-1")
            if skip_next:
                taken = min(skip_next, len(t))
                t = t[taken:]
                skip_next -= taken
            add_text(t)
    if depth != 0:
        problems.append("groups unbalanced: %d left open" % depth)
    if table is not None:
        end_table()
    flush_paragraph()
    # Surrogate halves, each marked with a NUL by `\\u`, joined back.
    for b in blocks:
        for holder in [b] + b["cells"]:
            holder["text"] = join_surrogates(holder["text"])
            for r in holder.get("runs") or []:
                r["text"] = join_surrogates(r["text"])
    return blocks, problems


def join_surrogates(text):
    if "\0" not in text:
        return text
    out = []
    chars = list(text)
    i = 0
    while i < len(chars):
        if chars[i] == "\0" and i + 1 < len(chars):
            unit = ord(chars[i + 1])
            if 0xD800 <= unit <= 0xDBFF and i + 3 < len(chars) and chars[i + 2] == "\0":
                low = ord(chars[i + 3])
                out.append(chr(0x10000 + ((unit - 0xD800) << 10) + (low - 0xDC00)))
                i += 4
                continue
            out.append("\ufffd")
            i += 2
            continue
        out.append(chars[i])
        i += 1
    return "".join(out)


# ----------------------------------------------------------------------------------------------------------------------
# Measuring
# ----------------------------------------------------------------------------------------------------------------------

def flatten(blocks):
    """The blocks' text as one string, each block's start, and for each character the run it came from (or None)."""
    text = []
    starts = []
    styles = []
    for b in blocks:
        if b["kind"] == "picture":
            continue
        content = norm(b["text"])
        if not content:
            continue
        if text:
            text.append(" ")
            styles.append(None)
        starts.append(len(text))
        runs = b["runs"]
        if runs:
            # Each character of the normalized text paired with its run: walk the runs' own characters in step, both
            # DECOMPOSED -- an accent in a run of its own (`e` then U+0301, as RTF may write it) composes across two.
            flat = []
            for r in runs:
                for ch in unicodedata.normalize("NFD", r["text"]):
                    flat.append((ch, r))
            k = 0
            for ch in content:
                parts = unicodedata.normalize("NFD", ch)
                look = k
                while look < len(flat) and look < k + 8 and flat[look][0] != parts[0] and not (ch == " " and flat[look][0].isspace()):
                    look += 1
                if look < len(flat) and look < k + 8:
                    styles.append(flat[look][1])
                    k = look + len(parts)
                else:
                    styles.append(flat[k][1] if k < len(flat) else None)
        else:
            styles.extend([None] * len(content))
        text.extend(content)
    return "".join(text), starts, styles


def align(expected, got):
    """For each character of `expected`, the index of the character of `got` it is aligned with, or -1. Words first,
    then characters inside each stretch of words that differ."""
    mapping = [-1] * len(expected)

    def words(s):
        return [(m.start(), m.end()) for m in re.finditer(r"\S+", s)]
    ew, gw = words(expected), words(got)
    matcher = SequenceMatcher(None, [expected[a:b] for a, b in ew], [got[a:b] for a, b in gw], autojunk=False)
    for tag, i1, i2, j1, j2 in matcher.get_opcodes():
        if tag == "equal":
            for k in range(i2 - i1):
                ea, eb = ew[i1 + k]
                ga, _ = gw[j1 + k]
                for d in range(eb - ea):
                    mapping[ea + d] = ga + d
                # the space after a word, when both have one
                if eb < len(expected) and ga + (eb - ea) < len(got) and expected[eb] == " " and got[ga + (eb - ea)] == " ":
                    mapping[eb] = ga + (eb - ea)
        elif tag == "replace":
            ea, eb = ew[i1][0], ew[i2 - 1][1]
            ga, gb = gw[j1][0], gw[j2 - 1][1]
            if (eb - ea) * (gb - ga) > 4_000_000:
                continue
            inner = SequenceMatcher(None, expected[ea:eb], got[ga:gb], autojunk=False)
            for a, b, size in inner.get_matching_blocks():
                for d in range(size):
                    mapping[ea + a + d] = ga + b + d
    return mapping


def f1(tp, expected, got):
    if expected == 0 and got == 0:
        return 1.0
    precision = tp / got if got else 0.0
    recall = tp / expected if expected else 0.0
    return 0.0 if precision + recall == 0 else 2 * precision * recall / (precision + recall)


def kendall(xs, ys):
    """Kendall's tau-b of two lists."""
    n = len(xs)
    if n < 2:
        return 1.0
    concordant = discordant = tx = ty = 0
    for i in range(n):
        for j in range(i + 1, n):
            dx = xs[i] - xs[j]
            dy = ys[i] - ys[j]
            if dx == 0 and dy == 0:
                continue
            if dx == 0:
                tx += 1
            elif dy == 0:
                ty += 1
            elif (dx > 0) == (dy > 0):
                concordant += 1
            else:
                discordant += 1
    denominator = math.sqrt((concordant + discordant + tx) * (concordant + discordant + ty))
    return 1.0 if denominator == 0 else (concordant - discordant) / denominator


def similar(a, b):
    a, b = norm(a), norm(b)
    if a == b:
        return True
    if not a or not b:
        return False
    return SequenceMatcher(None, a, b, autojunk=False).ratio() >= 0.9


def score(label, blocks, has_runs, plain=False):
    """`plain`: plain text, which carries no heading and no picture -- those rows are not measured, and a heading is
    not asked of it; its list items still are."""
    expected_text, expected_starts, expected_styles = flatten(label["blocks"])
    got_text, got_starts, got_styles = flatten(blocks)
    mapping = align(expected_text, got_text)
    matched = sum(1 for m in mapping if m >= 0)
    out = {}
    out["text"] = f1(matched, len(expected_text), len(got_text))

    # Paragraph boundaries: a got start counts where some expected start is aligned within a character of it.
    expected_at = set()
    for s in expected_starts:
        for d in (0, 1, -1, 2):
            if 0 <= s + d < len(mapping) and mapping[s + d] >= 0:
                expected_at.add(mapping[s + d] - d)
                break
    got_set = set(got_starts)
    tp = sum(1 for s in expected_at if any(abs(s - g) <= 1 for g in got_set))
    out["paragraphs"] = f1(tp, len(expected_starts), len(got_starts))

    # Reading order: where each expected block is in the output -- found by its own opening words, which a block moved
    # elsewhere still has, and only failing that by where the alignment put its first character.
    places = []
    missing = 0
    bounds = expected_starts + [len(expected_text)]
    for index in range(len(expected_starts)):
        piece = expected_text[bounds[index]:bounds[index + 1]].strip()
        first = -1
        if len(piece) >= 3:
            # Its opening words, as words, where they stand ONCE in the output -- twice says nothing of where it went.
            found = [m.start() for m in re.finditer(r"(?<!\S)" + re.escape(piece[:40]) + (r"(?!\S)" if len(piece) <= 40 else ""), got_text)]
            if len(found) == 1:
                first = found[0]
        if first < 0:
            first = next((mapping[k] for k in range(bounds[index], bounds[index + 1]) if mapping[k] >= 0), -1)
        if first < 0:
            missing += 1
        else:
            places.append((index, first))
    out["order"] = kendall([p[0] for p in places], [p[1] for p in places])
    out["orderMissing"] = missing

    # Tables.
    expected_tables = [b for b in label["blocks"] if b["kind"] == "table"]
    got_tables = [b for b in blocks if b["kind"] == "table"]
    if expected_tables:
        right = total = 0
        for t in expected_tables:
            total += len(t["cells"])
            if label["stage5"]:
                candidates = [g for g in got_tables if g["rows"] == t["rows"] and g["columns"] == t["columns"]]
                texts = [norm(c["text"]) for g in candidates for c in g["cells"]]
                for c in t["cells"]:
                    if norm(c["text"]) in texts:
                        texts.remove(norm(c["text"]))
                        right += 1
            else:
                wanted = {(c["row"], c["column"], c["rowSpan"], c["columnSpan"], norm(c["text"])) for c in t["cells"]}
                best = 0
                for g in got_tables:
                    have = {(c["row"], c["column"], c["rowSpan"], c["columnSpan"], norm(c["text"])) for c in g["cells"]}
                    best = max(best, len(wanted & have))
                right += best
        out["tables"] = right / total if total else 1.0
    else:
        out["tables"] = None

    # Runs.
    if has_runs:
        aligned = correct = 0
        for k, m in enumerate(mapping):
            want = expected_styles[k]
            if m < 0 or want is None or expected_text[k] == " ":
                continue
            have = got_styles[m] if m < len(got_styles) else None
            aligned += 1
            if have is None:
                continue
            ok = True
            if want["size"] is not None and (have["size"] is None or abs(have["size"] - want["size"]) > 0.5):
                ok = False
            if want["bold"] is not None and bool(have["bold"]) != bool(want["bold"]):
                ok = False
            if want["italic"] is not None and bool(have["italic"]) != bool(want["italic"]):
                ok = False
            correct += 1 if ok else 0
        out["runs"] = correct / aligned if aligned else None
    else:
        out["runs"] = None

    # Headings and lists.
    marked = ("listItem",) if plain else ("heading", "listItem")
    expected_marks = [(b["kind"], b["level"], b["text"]) for b in label["blocks"] if b["kind"] in marked]
    got_marks = [(b["kind"], b["level"], b["text"]) for b in blocks if b["kind"] in marked]
    if expected_marks or got_marks:
        unused = list(got_marks)
        tp = 0
        for kind, level, text in expected_marks:
            for g in unused:
                if g[0] == kind and (kind != "heading" or level == 0 or g[1] == level) and similar(g[2], text):
                    unused.remove(g)
                    tp += 1
                    break
        out["headings"] = f1(tp, len(expected_marks), len(got_marks))
    else:
        out["headings"] = None

    # Pictures.
    expected_pictures = [(b["width"], b["height"]) for b in label["blocks"] if b["kind"] == "picture"]
    if expected_pictures and not plain:
        have = [(b["width"], b["height"]) for b in blocks if b["kind"] == "picture"]
        right = 0
        for p in expected_pictures:
            if p in have:
                have.remove(p)
                right += 1
        out["pictures"] = right / len(expected_pictures)
    else:
        out["pictures"] = None
    return out


# ----------------------------------------------------------------------------------------------------------------------
# A-84's layout check: each labelled column's left edge at one character column
# ----------------------------------------------------------------------------------------------------------------------

def layout_columns(label_path, layout_path):
    """Problems: a labelled column whose lines start at more than one character column in the layout text."""
    with open(label_path, encoding="utf-8") as f:
        label = json.load(f)
    raw = open(layout_path, "rb").read().decode("utf-8")
    pages = raw.split("\f")
    problems = []
    if "flow" in label:
        return problems   # Stage 8's labels name no columns
    for at, page in enumerate(label["pages"]):
        if at >= len(pages):
            problems.append("page %d missing from the layout text" % at)
            continue
        lines = page["lines"]
        text_lines = pages[at].split("\r\n")
        # Each labelled line found by its text where it stands once on the page, as words; its column the place it
        # starts. A short or repeated line says nothing of where it is, and is not read.
        lefts = {}
        for line in lines:
            want = line["text"].strip()
            if line.get("direction") == "ttb" or len(want) < 6:
                continue
            pattern = re.compile(r"(?<!\S)" + re.escape(want) + r"(?!\S)")
            found = [(row, m.start()) for row in text_lines for m in pattern.finditer(row)]
            if len(found) == 1:
                lefts.setdefault(round(line["x0"]), set()).add(found[0][1])
        for x0, places in sorted(lefts.items()):
            if len(places) > 1:
                problems.append("page %d: the lines at x %d start at character columns %s" % (at, x0, sorted(places)))
    return problems


# ----------------------------------------------------------------------------------------------------------------------
# The run
# ----------------------------------------------------------------------------------------------------------------------

def score_directory(folder):
    with open(os.path.join(folder, "manifest.json"), encoding="utf-8") as f:
        manifest = json.load(f)
    results = []
    failures = []
    for entry in manifest:
        name = entry["label"]
        label_path = os.path.join(CORPUS, "labels", name + ".json")
        label = read_label(label_path)
        per_format = {}
        for fmt, reader, has_runs in (("flow", None, True), ("html", read_html, True), ("htmlBeside", read_html, True),
                                      ("rtf", read_rtf, True), ("text", read_text, False)):
            path = entry[fmt]
            if fmt == "flow":
                blocks, problems = read_flow(path, entry.get("pictures", []))
            else:
                blocks, problems = reader(path)
            for p in problems:
                failures.append("%s %s: %s" % (name, fmt, p))
            per_format[fmt] = score(label, blocks, has_runs, plain=fmt == "text")
        # The layout text: its text F1 against the label and its columns.
        layout_blocks, problems = read_text(entry["layout"])
        failures.extend("%s layout: %s" % (name, p) for p in problems)
        failures.extend("%s layout: %s" % (name, p) for p in layout_columns(label_path, entry["layout"]))
        layout_text = norm(open(entry["layout"], "rb").read().decode("utf-8"))
        per_format["layout"] = {"text": layout_f1(label_path, layout_text)}
        results.append({"label": name, "scores": per_format})
    return results, failures


def layout_f1(label_path, text):
    """Character F1 of the layout text as a bag of words against EVERY labelled line, furniture included: its order is
    the page's, not reading, and the page as it stands keeps its running heads."""
    from collections import Counter
    with open(label_path, encoding="utf-8") as f:
        label = json.load(f)
    want = Counter(norm(" ".join(line["text"] for page in label["pages"] for line in page["lines"])).split())
    have = Counter(text.split())
    tp = sum(min(want[w], have[w]) * len(w) for w in want)
    return f1(tp, sum(len(w) * n for w, n in want.items()), sum(len(w) * n for w, n in have.items()))


def report(results):
    lines = []
    for fmt in ("flow", "html", "htmlBeside", "rtf", "text", "layout"):
        lines.append("== %s" % fmt)
        lines.append("%-16s " % "file" + " ".join("%10s" % r for r in ROWS))
        sums = {r: [] for r in ROWS}
        for result in results:
            scores = result["scores"][fmt]
            cells = []
            for r in ROWS:
                value = scores.get(r)
                if value is None:
                    cells.append("%10s" % "-")
                    continue
                sums[r].append(value)
                mark = "" if value >= BARS[r] - 1e-9 else "*"
                cells.append("%10s" % ("%.4f%s" % (value, mark)))
            lines.append("%-16s " % result["label"][:16] + " ".join(cells))
        lines.append("%-16s " % "mean" + " ".join("%10s" % ("%.4f" % (sum(v) / len(v)) if v else "-") for v in sums.values()))
        lines.append("%-16s " % "bar" + " ".join("%10s" % ("%.2f" % BARS[r]) for r in ROWS))
        met = [r for r in ROWS if sums[r] and all(v >= BARS[r] - 1e-9 for v in sums[r])]
        lines.append("bars met on every file: %s" % (", ".join(met) or "none"))
    return "\n".join(lines)


# ----------------------------------------------------------------------------------------------------------------------
# Self-test: planted faults the judge must find (convention 7)
# ----------------------------------------------------------------------------------------------------------------------

def self_test():
    import tempfile
    failures = []
    label = {"blocks": [block("heading", "A title", [run("A title", True, False, 20)], level=1),
                        block("paragraph", "Some text in a paragraph.", [run("Some text in a paragraph.", False, False, 10)]),
                        block("table", "a b c d", cells=[{"row": 0, "column": 0, "rowSpan": 1, "columnSpan": 1, "text": "a"},
                                                         {"row": 0, "column": 1, "rowSpan": 1, "columnSpan": 1, "text": "b"},
                                                         {"row": 1, "column": 0, "rowSpan": 1, "columnSpan": 2, "text": "c d"}],
                              rows=2, columns=2)],
             "stage5": False}
    good_html = ('<!DOCTYPE html>\n<html><head><meta charset="utf-8"><title>t</title></head><body>'
                 '<h1 style="font-size:20pt"><b>A title</b></h1><p style="font-size:10pt">Some text in a paragraph.</p>'
                 '<table><tr><td>a</td><td>b</td></tr><tr><td colspan="2">c d</td></tr></table></body></html>')
    with tempfile.TemporaryDirectory() as folder:
        def html_of(text):
            path = os.path.join(folder, "x.html")
            open(path, "w", encoding="utf-8", newline="").write(text)
            return read_html(path)

        blocks, problems = html_of(good_html)
        s = score(label, blocks, True)
        if problems or any(s[r] is not None and s[r] < BARS[r] for r in ROWS):
            failures.append("the clean HTML did not pass: %s %s" % (problems, s))
        plants = {
            "a script": good_html.replace("</body>", "<script>x()</script></body>"),
            "an event attribute": good_html.replace("<p ", '<p onclick="x()" '),
            "a javascript link": good_html.replace("Some text", '<a href="javascript:x()">Some</a> text'),
            "an unclosed element": good_html.replace("</p>", ""),
            "a missing picture": good_html.replace("</body>", '<img src="gone.png"></body>'),
        }
        for what, text in plants.items():
            if not html_of(text)[1]:
                failures.append("HTML with %s was not refused" % what)
        # Measurements that must fall.
        measured = {
            "text": good_html.replace("Some text in a paragraph.", "Other words entirely here."),
            "tables": good_html.replace('colspan="2"', ""),
            "runs": good_html.replace("<b>A title</b>", "A title"),
            "headings": good_html.replace("<h1", "<p").replace("</h1>", "</p>"),
        }
        for row, text in measured.items():
            s = score(label, html_of(text)[0], True)
            if s[row] is None or s[row] >= BARS[row]:
                failures.append("a planted fault in %s scored %s" % (row, s[row]))
        # Order: two blocks swapped.
        swapped = good_html.replace('<h1 style="font-size:20pt"><b>A title</b></h1><p style="font-size:10pt">Some text in a paragraph.</p>',
                                    '<p style="font-size:10pt">Some text in a paragraph.</p><h1 style="font-size:20pt"><b>A title</b></h1>')
        if score(label, html_of(swapped)[0], True)["order"] >= BARS["order"]:
            failures.append("blocks out of order were not found")
        # RTF: clean, then planted.
        good_rtf = (b"{\\rtf1\\ansi\\uc1{\\fonttbl{\\f0 Arial;}}\\pard\\plain\\outlinelevel0{\\fs40\\b A title}\\par\n"
                    b"\\pard\\plain{\\fs20 Some text in a paragraph.}\\par\n"
                    b"\\trowd\\cellx100\\cellx200\n\\pard\\intbl a\\cell\\pard\\intbl b\\cell\\row\n"
                    b"\\trowd\\clmgf\\cellx100\\clmrg\\cellx200\n\\pard\\intbl c d\\cell\\pard\\intbl \\cell\\row\n\\pard\\plain\n}")

        def rtf_of(data):
            path = os.path.join(folder, "x.rtf")
            open(path, "wb").write(data)
            return read_rtf(path)
        blocks, problems = rtf_of(good_rtf)
        s = score(label, blocks, True)
        if problems or any(s[r] is not None and s[r] < BARS[r] for r in ROWS):
            failures.append("the clean RTF did not pass: %s %s" % (problems, s))
        if not rtf_of(good_rtf + b"{")[1]:
            failures.append("unbalanced RTF groups were not found")
        if not rtf_of(good_rtf.replace(b"Some", "Söme".encode("latin-1")))[1]:
            failures.append("an eight-bit RTF byte was not found")
        escaped = rtf_of(good_rtf.replace(b"Some", b"S\\u246?me"))[0]
        if "Söme" not in "".join(b["text"] for b in escaped):
            failures.append("a \\u escape was not read back")
        # Pictures: a PNG's own size.
        png = b"\x89PNG\r\n\x1a\n\x00\x00\x00\rIHDR" + struct.pack(">II", 7, 5) + b"\x08\x02\x00\x00\x00"
        if picture_size(png) != (7, 5):
            failures.append("a PNG's size was not read")
        jpeg = b"\xff\xd8\xff\xe0\x00\x04ab\xff\xc0\x00\x0b\x08" + struct.pack(">HH", 3, 9) + b"\x01\x01\x11\x00"
        if picture_size(jpeg) != (9, 3):
            failures.append("a JPEG's size was not read")
        # A decomposed accent in a run of its own -- as RTF may write e and U+0301 -- is the run it belongs to, and a weight
        # changed on it is still found.
        accented = {"blocks": [block("paragraph", "caf\u00e9 au lait", [run("caf\u00e9 au lait", False, False, 10)])], "stage5": False}
        split = [block("paragraph", "cafe\u0301 au lait", [run("cafe", False, False, 10), run("\u0301", False, False, 10),
                                                            run(" au lait", False, False, 10)])]
        if score(accented, split, True)["runs"] < 1.0:
            failures.append("a decomposed accent in its own run was read as a change of style")
        split[0]["runs"][2] = run(" au lait", True, False, 10)
        if score(accented, split, True)["runs"] >= BARS["runs"]:
            failures.append("a weight changed beside a decomposed accent was not found")
        # Layout: a labelled column's lines at two character columns.
        label_path = os.path.join(folder, "columns.json")
        json.dump({"pages": [{"lines": [{"text": "left column first", "x0": 50}, {"text": "right column first", "x0": 300},
                                        {"text": "left column second", "x0": 50}, {"text": "right column second", "x0": 300}]}]},
                  open(label_path, "w", encoding="utf-8"))
        kept = os.path.join(folder, "kept.txt")
        open(kept, "wb").write("left column first     right column first\r\nleft column second    right column second\r\n".encode("utf-8"))
        if layout_columns(label_path, kept):
            failures.append("a layout whose columns line up was refused: %s" % layout_columns(label_path, kept))
        open(kept, "wb").write("left column first     right column first\r\nleft column second  right column second\r\n".encode("utf-8"))
        if not layout_columns(label_path, kept):
            failures.append("a layout column moved was not found")
        # Kendall.
        if kendall([0, 1, 2, 3], [0, 1, 2, 3]) != 1.0 or kendall([0, 1, 2, 3], [3, 2, 1, 0]) != -1.0:
            failures.append("Kendall's tau is wrong")
    for f in failures:
        print("SELF-TEST FAILED:", f)
    print("self-test: %d planted fault(s) missed" % len(failures))
    return 1 if failures else 0


def main(argv):
    if len(argv) == 2 and argv[1] == "--self-test":
        return self_test()
    if len(argv) != 2:
        print(__doc__)
        return 2
    folder = argv[1]
    try:
        results, failures = score_directory(folder)
    except (OSError, ValueError, KeyError) as error:
        print("score.py: could not read %s: %s" % (folder, error))
        return 2
    print(report(results))
    with open(os.path.join(folder, "scores.json"), "w", encoding="utf-8") as f:
        json.dump({"bars": BARS, "results": results, "failures": failures}, f, indent=1)
    for failure in failures:
        print("CHECK FAILED:", failure)
    print("%d file(s) scored; %d check(s) failed" % (len(results), len(failures)))
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
