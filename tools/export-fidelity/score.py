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

EXCEL AND POWERPOINT (Stage 8 T16, A-91 ... A-93) have their own rows of §3.2, read from the package by this file's own
readers (`zipfile`, `xml.etree`) and reported beside the others, "met" by the mean over the files that have a figure:
  * EXCEL, each `.xlsx` -- a sheet per table, and a sheet per page: CELLS, labelled cells right (their text as Excel
    would show it, their number formats read here; place; spans merged; a labelled number stored as a number and
    nothing else so), and GRIDS, labelled tables found whole with nothing else inside them. A FORMULA anywhere is a
    check failed. What the real Excel read (`office-open.ps1`, by hand), when read after the file was written: each
    cell's value and kind, no formula, the merges -- each difference a check failed.
  * POWERPOINT, each `.pptx`: SLIDE, its size the source's first page's as shown; BOXES, labelled lines a box holds at
    their left edge (right, read right to left) within 3 pt and with their baseline inside it; DRAWN, the same 3 pt
    where the real PowerPoint drew each line (the hidden `[A-93-drawn]`, by hand), when measured after the file was
    written; TEXT, the slides' words against every labelled line's.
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
            "listtext", "pntext", "themedata", "colorschememapping", "latentstyles", "datastore", "xmlnstbl", "rsidtbl",
            # Word's fallback copy of each picture (a WMF): a reader that understands `\\*\\shppict` ignores it, by the spec.
            "nonshppict"}
# A `\\*` destination this reader DOES understand, and so reads rather than skips: Word's picture wrapper.
RTF_STARRED_READ = {"shppict"}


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
    starred = False     # a `\\*` just read: the group's first word decides whether it is read (RTF_STARRED_READ)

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
                try:
                    data = bytes.fromhex(re.sub(rb"\s+", b"", pict["hex"]).decode("ascii"))
                except ValueError:      # refused by name, never a traceback (the scorer crashed so on Word's RTF, T15)
                    problems.append("a picture's data is not hexadecimal")
                    data = b""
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
            # The picture's data is the text DIRECTLY inside `\\pict`; a nested group -- Word's `{\\*\\picprop{\\sp{\\sn
            # shapeType}...}}` or `{\\*\\blipuid ...}` -- is not (found when the reader first met Word's RTF, T15).
            if len(stack) == pict["depth"]:
                pict["hex"] += text
            continue
        if word is not None:
            word = word.decode("ascii")
            value = int(number) if number is not None else None
            if first_in_group and word in RTF_SKIP:
                state["skip"] = True
            if first_in_group and starred and word in RTF_STARRED_READ:
                state["skip"] = False
            first_in_group = False
            starred = False
            if word == "pict":
                if not state["skip"]:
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
                # The definition restarts; the row's CELLS do not -- they end at `\\row` alone. Word writes each row's
                # cells and then its definition AGAIN, `{\\trowd ... \\cellx ... \\row}`, as the spec allows; emptying the
                # cells here threw Word's away (found when the reader first met Word's RTF, T15).
                row_defs = []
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
                starred = True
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


# --- Word: .docx ------------------------------------------------------------------------------------------------------
#
# Read as WORD SHOWS IT, by `zipfile` and `xml.etree` alone, so the same reader is fair to both engines (§3.2) -- RawPage's
# writer and Word's own conversion, which writes styles, text boxes and fields that ours never does:
#   * A run's weight, slant and size RESOLVED as Word resolves them: the document defaults, then the paragraph's style and
#     those it is based on, then the run's character style and its bases, then the run's own properties. A size no one
#     names is 10 pt, Word's.
#   * A HEADING is a paragraph with an outline level 0 ... 8, its own or its style's -- level + 1. A style's name says
#     nothing by itself (`Title` has no outline level, and Word's navigation pane does not list it).
#   * A LIST ITEM is a paragraph numbered by `w:numPr`, its own or its style's, with a number other than 0 -- ordered
#     when its level's format is not `bullet` or `none` -- or a paragraph whose text starts with a marker FOLLOWED BY A
#     TAB, as a list typed by hand is; the marker is not its text, as Word's numbers are not.
#   * A TABLE's cells on its grid: `w:gridBefore` skipped, `w:gridSpan` across, `w:vMerge` down -- a continued cell adds
#     a row to the one above it in the same column. A table inside a cell is that cell's text.
#   * TEXT: `w:t`, a TAB, a line break as a space, a non-breaking hyphen. Not read: deleted text, field codes, a moved-from
#     copy, headers and footers (the page's furniture, as the labels leave it out), footnotes, comments. A TEXT BOX's
#     paragraphs are blocks after the paragraph that anchors it; of `mc:AlternateContent` only the first choice is read,
#     so a box Word writes twice (DrawingML and VML) is read once.
#   * A PICTURE: each `a:blip` and VML `v:imagedata` embedded, at the pixels its own bytes say.

W = "{http://schemas.openxmlformats.org/wordprocessingml/2006/main}"
R = "{http://schemas.openxmlformats.org/officeDocument/2006/relationships}"
MC = "{http://schemas.openxmlformats.org/markup-compatibility/2006}"
A_NS = "{http://schemas.openxmlformats.org/drawingml/2006/main}"
V_NS = "{urn:schemas-microsoft-com:vml}"
PKG_REL = "{http://schemas.openxmlformats.org/package/2006/relationships}"
TAB_MARKER = re.compile(r"^([\u2022\u2023\u25E6\u2043\u2219\u25AA\u25CF\u25CB\u2013\u2014*\-\uF0B7\uF0A7]|\d{1,3}[.)]|[a-zA-Z][.)]|[ivxlcIVXLC]{1,6}[.)])\t+(.*)$", re.S)


def on_off(element, name):
    """A toggle property: None when the element says nothing of it."""
    if element is None:
        return None
    found = element.find(W + name)
    if found is None:
        return None
    return found.get(W + "val", "true").lower() not in ("0", "false", "off")


def part_path(source, target):
    """A relationship's target as a part name, from the part whose relationships name it."""
    if target.startswith("/"):
        return target.lstrip("/")
    folder = source.rsplit("/", 1)[0] if "/" in source else ""
    parts = (folder.split("/") if folder else []) + target.split("#", 1)[0].split("/")
    out = []
    for piece in parts:
        if piece == "..":
            if out:
                out.pop()
        elif piece not in ("", "."):
            out.append(piece)
    return "/".join(out)


def relationships_of(zf, part):
    folder, name = (part.rsplit("/", 1) if "/" in part else ("", part))
    rels = (folder + "/" if folder else "") + "_rels/" + name + ".rels"
    if rels not in zf.namelist():
        return {}
    import xml.etree.ElementTree as ET
    root = ET.fromstring(zf.read(rels))
    out = {}
    for rel in root.iter(PKG_REL + "Relationship"):
        out[rel.get("Id")] = (rel.get("Type", ""), rel.get("Target", ""), rel.get("TargetMode", ""))
    return out


class DocxStyles:
    def __init__(self, zf, styles_part, numbering_part):
        import xml.etree.ElementTree as ET
        self.styles = {}
        self.default_paragraph = None
        self.default_run = {"bold": None, "italic": None, "size": None}
        if styles_part:
            root = ET.fromstring(zf.read(styles_part))
            defaults = root.find(W + "docDefaults/" + W + "rPrDefault/" + W + "rPr")
            self.default_run = self.run_properties(defaults)
            for style in root.iter(W + "style"):
                sid = style.get(W + "styleId")
                based = style.find(W + "basedOn")
                ppr = style.find(W + "pPr")
                outline = ppr.find(W + "outlineLvl") if ppr is not None else None
                numpr = ppr.find(W + "numPr") if ppr is not None else None
                self.styles[sid] = {
                    "type": style.get(W + "type"),
                    "based": based.get(W + "val") if based is not None else None,
                    "outline": int(outline.get(W + "val")) if outline is not None and outline.get(W + "val", "").isdigit() else None,
                    "num": self.num_of(numpr),
                    "run": self.run_properties(style.find(W + "rPr")),
                }
                if style.get(W + "type") == "paragraph" and style.get(W + "default", "0") in ("1", "true", "on"):
                    self.default_paragraph = sid
        self.formats = {}   # numId -> {ilvl: numFmt}
        if numbering_part:
            root = ET.fromstring(zf.read(numbering_part))
            abstract = {}
            for a in root.iter(W + "abstractNum"):
                levels = {}
                for lvl in a.iter(W + "lvl"):
                    fmt = lvl.find(W + "numFmt")
                    levels[lvl.get(W + "ilvl", "0")] = fmt.get(W + "val", "decimal") if fmt is not None else "decimal"
                abstract[a.get(W + "abstractNumId")] = levels
            for num in root.iter(W + "num"):
                ref = num.find(W + "abstractNumId")
                if ref is not None:
                    self.formats[num.get(W + "numId")] = abstract.get(ref.get(W + "val"), {})

    @staticmethod
    def run_properties(rpr):
        out = {"bold": on_off(rpr, "b"), "italic": on_off(rpr, "i"), "size": None}
        if rpr is not None:
            sz = rpr.find(W + "sz")
            if sz is not None and sz.get(W + "val", "").isdigit():
                out["size"] = int(sz.get(W + "val")) / 2.0
        return out

    @staticmethod
    def num_of(numpr):
        if numpr is None:
            return None
        num = numpr.find(W + "numId")
        lvl = numpr.find(W + "ilvl")
        return (num.get(W + "val") if num is not None else None, lvl.get(W + "val", "0") if lvl is not None else None)

    def chain(self, sid):
        seen = []
        while sid is not None and sid in self.styles and sid not in seen:
            seen.append(sid)
            sid = self.styles[sid]["based"]
        return seen   # the style first, its bases after

    def paragraph(self, ppr):
        """(outline level or None, (numId, ilvl) or None, the style chain) of a paragraph."""
        style = None
        outline = None
        num = None
        if ppr is not None:
            ps = ppr.find(W + "pStyle")
            style = ps.get(W + "val") if ps is not None else None
            o = ppr.find(W + "outlineLvl")
            if o is not None and o.get(W + "val", "").isdigit():
                outline = int(o.get(W + "val"))
            num = self.num_of(ppr.find(W + "numPr"))
        chain = self.chain(style if style is not None else self.default_paragraph)
        for sid in chain:
            if outline is None and self.styles[sid]["outline"] is not None:
                outline = self.styles[sid]["outline"]
        if num is None or num[0] is None:
            for sid in chain:
                n = self.styles[sid]["num"]
                if n is not None and n[0] is not None:
                    num = (n[0], num[1] if num is not None and num[1] is not None else n[1])
                    break
        return outline, num, chain

    def resolve(self, paragraph_chain, rpr):
        out = dict(self.default_run)
        layers = [self.styles[sid]["run"] for sid in reversed(paragraph_chain)]
        if rpr is not None:
            rs = rpr.find(W + "rStyle")
            if rs is not None:
                layers.extend(self.styles[sid]["run"] for sid in reversed(self.chain(rs.get(W + "val"))))
            layers.append(self.run_properties(rpr))
        for layer in layers:
            for key in ("bold", "italic", "size"):
                if layer[key] is not None:
                    out[key] = layer[key]
        return {"bold": bool(out["bold"]), "italic": bool(out["italic"]), "size": out["size"] if out["size"] is not None else 10.0}


def read_docx(path):
    import xml.etree.ElementTree as ET
    import zipfile
    try:
        zf = zipfile.ZipFile(path)
    except (OSError, zipfile.BadZipFile) as error:
        return [], ["not a ZIP: %s" % error]
    with zf:
        names = set(zf.namelist())
        main = None
        for kind, target, _ in relationships_of(zf, "").values():
            if kind.endswith("/officeDocument"):
                main = part_path("", target)
        if main is None or main not in names:
            return [], ["no main document part"]
        rels = relationships_of(zf, main)
        styles_part = numbering_part = None
        for kind, target, mode in rels.values():
            if kind.endswith("/styles"):
                styles_part = part_path(main, target)
            elif kind.endswith("/numbering"):
                numbering_part = part_path(main, target)
        try:
            styles = DocxStyles(zf, styles_part if styles_part in names else None, numbering_part if numbering_part in names else None)
            body = ET.fromstring(zf.read(main)).find(W + "body")
        except ET.ParseError as error:
            return [], ["not XML: %s" % error]
        if body is None:
            return [], ["no body"]

        def picture(rid):
            rel = rels.get(rid)
            if rel is None or rel[2] == "External":
                return None
            target = part_path(main, rel[1])
            if target not in names:
                return None
            size = picture_size(zf.read(target))
            return block("picture", width=size[0] if size else 0, height=size[1] if size else 0)

        def walk(container, out):
            """Block-level content: paragraphs, tables, and what wraps them."""
            for child in container:
                tag = child.tag
                if tag == W + "p":
                    paragraph(child, out)
                elif tag == W + "tbl":
                    out.append(table(child))
                elif tag in (W + "sdt",):
                    content = child.find(W + "sdtContent")
                    if content is not None:
                        walk(content, out)
                elif tag in (W + "customXml", W + "ins", W + "moveTo"):
                    walk(child, out)
                elif tag == MC + "AlternateContent":
                    first = child.find(MC + "Choice")
                    if first is None:
                        first = child.find(MC + "Fallback")
                    if first is not None:
                        walk(first, out)

        def paragraph(p, out):
            ppr = p.find(W + "pPr")
            outline, num, chain = styles.paragraph(ppr)
            runs = []
            after = []    # pictures and text boxes, in the order met

            def inline(element):
                for child in element:
                    tag = child.tag
                    if tag == W + "r":
                        props = styles.resolve(chain, child.find(W + "rPr"))
                        text = []
                        for piece in child:
                            t = piece.tag
                            if t == W + "t":
                                text.append(piece.text or "")
                            elif t == W + "tab":
                                text.append("\t")
                            elif t in (W + "br", W + "cr"):
                                if piece.get(W + "type") not in ("page", "column"):
                                    text.append(" ")
                            elif t == W + "noBreakHyphen":
                                text.append("-")
                            elif t in (W + "drawing", W + "pict", W + "object", MC + "AlternateContent"):
                                drawn(piece)
                        if text:
                            runs.append(run("".join(text), props["bold"], props["italic"], props["size"]))
                    elif tag in (W + "hyperlink", W + "smartTag", W + "ins", W + "moveTo", W + "fldSimple", W + "customXml",
                                 W + "bdo", W + "dir"):
                        inline(child)
                    elif tag == W + "sdt":
                        content = child.find(W + "sdtContent")
                        if content is not None:
                            inline(content)
                    elif tag == MC + "AlternateContent":
                        first = child.find(MC + "Choice")
                        if first is None:
                            first = child.find(MC + "Fallback")
                        if first is not None:
                            inline(first)

            def drawn(element):
                if element.tag == MC + "AlternateContent":
                    first = element.find(MC + "Choice")
                    if first is None:
                        first = element.find(MC + "Fallback")
                    if first is not None:
                        for child in first:
                            drawn(child)
                    return
                # Depth first, in document order: a picture where its blip is, a text box where its content is.
                stack = [element]
                order = []
                while stack:
                    node = stack.pop()
                    order.append(node)
                    stack.extend(reversed(list(node)))
                skip = set()
                for node in order:
                    if id(node) in skip:
                        continue
                    if node.tag == W + "txbxContent":
                        box = []
                        walk(node, box)
                        after.extend(box)
                        for inner in node.iter():
                            skip.add(id(inner))
                    elif node.tag == MC + "AlternateContent":
                        choices = list(node)
                        for later in choices[1:]:
                            for inner in later.iter():
                                skip.add(id(inner))
                    elif node.tag == A_NS + "blip" and node.get(R + "embed"):
                        found = picture(node.get(R + "embed"))
                        if found:
                            after.append(found)
                    elif node.tag == V_NS + "imagedata" and node.get(R + "id"):
                        found = picture(node.get(R + "id"))
                        if found:
                            after.append(found)

            inline(p)
            text = "".join(r["text"] for r in runs)
            pictures_first = [b for b in after if b["kind"] == "picture"]
            boxes = [b for b in after if b["kind"] != "picture"]
            out.extend(pictures_first)
            if text.strip():
                if outline is not None and outline <= 8:
                    out.append(block("heading", text, runs, level=outline + 1))
                elif num is not None and num[0] not in (None, "0"):
                    fmt = styles.formats.get(num[0], {}).get(num[1] or "0", "decimal")
                    out.append(block("listItem", text, runs, ordered=fmt not in ("bullet", "none")))
                else:
                    typed = TAB_MARKER.match(text.lstrip(" "))
                    if typed:
                        marker = typed.group(1)
                        cut = len(text) - len(typed.group(2))
                        kept = []
                        dropped = 0
                        for r in runs:
                            if dropped + len(r["text"]) <= cut:
                                dropped += len(r["text"])
                                continue
                            kept.append(dict(r, text=r["text"][max(0, cut - dropped):]))
                            dropped = cut
                        out.append(block("listItem", typed.group(2), kept, ordered=bool(ORDERED_MARKER.match(marker))))
                    else:
                        out.append(block("paragraph", text, runs))
            out.extend(boxes)

        def table(tbl):
            grid = tbl.find(W + "tblGrid")
            columns = len(grid.findall(W + "gridCol")) if grid is not None else 0
            cells = []
            open_down = {}   # grid column -> the cell a vMerge continues
            rows = 0
            ordered_rows = []
            for child in tbl:   # a row, or rows wrapped in a content control, in the order written
                if child.tag == W + "tr":
                    ordered_rows.append(child)
                elif child.tag in (W + "sdt", W + "customXml"):
                    ordered_rows.extend(tr for tr in child.iter(W + "tr"))
            for tr in ordered_rows:
                r = rows
                rows += 1
                trpr = tr.find(W + "trPr")
                at = 0
                if trpr is not None:
                    before = trpr.find(W + "gridBefore")
                    if before is not None and before.get(W + "val", "").isdigit():
                        at = int(before.get(W + "val"))
                for tc in [child for child in tr if child.tag == W + "tc"]:
                    tcpr = tc.find(W + "tcPr")
                    span = 1
                    merge = None
                    if tcpr is not None:
                        gs = tcpr.find(W + "gridSpan")
                        if gs is not None and gs.get(W + "val", "").isdigit():
                            span = max(1, int(gs.get(W + "val")))
                        vm = tcpr.find(W + "vMerge")
                        if vm is not None:
                            merge = vm.get(W + "val", "continue")
                    inner = []
                    walk(tc, inner)
                    text = " ".join(b["text"] for b in inner if b["text"])
                    cell_runs = []
                    for b in inner:
                        if b.get("runs"):
                            if cell_runs:
                                cell_runs.append(run(" "))
                            cell_runs.extend(b["runs"])
                    if merge == "continue" and at in open_down:
                        owner = open_down[at]
                        owner["rowSpan"] = r - owner["row"] + 1
                        if text:
                            owner["text"] = (owner["text"] + " " + text).strip()
                    else:
                        cell = {"row": r, "column": at, "rowSpan": 1, "columnSpan": span, "text": text, "runs": cell_runs}
                        cells.append(cell)
                        if merge == "restart":
                            open_down[at] = cell
                        else:
                            open_down.pop(at, None)
                    at += span
                columns = max(columns, at)
            return table_block(cells, rows, columns)

        blocks = []
        walk(body, blocks)
    return blocks, []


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
        notes = {}
        for fmt, reader, has_runs in FORMATS:
            if fmt not in entry:
                continue
            path = entry[fmt]
            if fmt == "flow":
                blocks, problems = read_flow(path, entry.get("pictures", []))
            elif fmt in WORD_FORMATS and not os.path.exists(path):
                blocks, problems = [], ["not written"]
            else:
                blocks, problems = reader(path)
            if fmt in WORD_FORMATS:
                # Word's own conversion: what it could not do is its score (§3.2's rule 1), not a check of ours.
                if problems:
                    notes[fmt] = problems
                per_format[fmt] = zero_scores() if problems else score(label, blocks, has_runs)
                continue
            for p in problems:
                failures.append("%s %s: %s" % (name, fmt, p))
            per_format[fmt] = score(label, blocks, has_runs, plain=fmt == "text")
        # The layout text: its text F1 against the label and its columns.
        layout_blocks, problems = read_text(entry["layout"])
        failures.extend("%s layout: %s" % (name, p) for p in problems)
        failures.extend("%s layout: %s" % (name, p) for p in layout_columns(label_path, entry["layout"]))
        layout_text = norm(open(entry["layout"], "rb").read().decode("utf-8"))
        per_format["layout"] = {"text": layout_f1(label_path, layout_text)}
        # Excel's and PowerPoint's own rows (T16).
        for fmt in ("xlsx", "xlsxPages"):
            if fmt not in entry:
                continue
            sheets, problems = read_xlsx(entry[fmt])
            failures.extend("%s %s: %s" % (name, fmt, p) for p in problems)
            per_format[fmt] = xlsx_scores(label_path, sheets)
            excel = excel_reading(folder, os.path.basename(entry[fmt]), sheets)
            if excel is not None:
                notes.setdefault("excel", {})[fmt] = "read by Excel: %d difference(s)" % len(excel)
                failures.extend("%s %s, Excel's reading: %s" % (name, fmt, p) for p in excel)
        if "pptx" in entry:
            deck, problems = read_pptx(entry["pptx"])
            failures.extend("%s pptx: %s" % (name, p) for p in problems)
            if deck is not None:
                with open(label_path, encoding="utf-8") as f:
                    source = os.path.join(CORPUS, json.load(f)["file"])
                drawn = None
                drawn_path = os.path.join(folder, "..", "office-open", "powerpoint-drawn.json")
                if fresh(drawn_path, entry["pptx"]):
                    with open(drawn_path, encoding="utf-8") as f:
                        drawn = json.load(f).get(name, {}).get("share")
                per_format["pptx"] = pptx_scores(label_path, deck, source_page(source), drawn)
        result = {"label": name, "scores": per_format}
        if notes:
            result["notes"] = notes
        results.append(result)
    return results, failures


# ----------------------------------------------------------------------------------------------------------------------
# Excel and PowerPoint (Stage 8 T16, guide A-91 ... A-93): their own rows of §3.2
# ----------------------------------------------------------------------------------------------------------------------

# §3.2's Excel row -- "labelled tables found, each grid exact, numbers stored as numbers" -- and its PowerPoint row --
# "slide size equal; each text box within 3 pt of its labelled line; text as above", the text bar being the text row's.
XLSX_BARS = {"cells": 0.98, "grids": 0.95}
XLSX_ROWS = ["cells", "grids"]
PPTX_BARS = {"slide": 1.00, "boxes": 0.95, "drawn": 0.95, "text": 0.99}
PPTX_ROWS = ["slide", "boxes", "drawn", "text"]

SS = "{http://schemas.openxmlformats.org/spreadsheetml/2006/main}"
P_NS = "{http://schemas.openxmlformats.org/presentationml/2006/main}"
R_ID = "{http://schemas.openxmlformats.org/officeDocument/2006/relationships}id"
EMU = 12700.0
# The guide's rule for a labelled number (§5.18): a number is digits, grouped by commas or not, with a fraction or not.
NUMBER = re.compile(r"^-?[0-9][0-9,]*(\.[0-9]+)?$")
CELL_REF = re.compile(r"^([A-Z]+)([0-9]+)$")
BUILTIN_FORMATS = {0: "General", 1: "0", 2: "0.00", 3: "#,##0", 4: "#,##0.00", 49: "@"}


def cell_place(ref):
    """`B3` as (row, column), both from 0."""
    m = CELL_REF.match(ref or "")
    if not m:
        return None
    column = 0
    for ch in m.group(1):
        column = column * 26 + (ord(ch) - 64)
    return int(m.group(2)) - 1, column - 1


def shown_number(value, code):
    """A number as Excel shows it in this format; None for a format this reader does not know."""
    if code in ("General", ""):
        if value == int(value) and abs(value) < 1e15:
            return str(int(value))
        return ("%.10g" % value)
    m = re.fullmatch(r"(#,##)?0(\.(0+))?", code)
    if not m:
        return None
    decimals = len(m.group(3) or "")
    return ("{:,.%df}" % decimals if m.group(1) else "{:.%df}" % decimals).format(value)


def read_xlsx(path):
    """(sheets, problems): each sheet {name, cells {(row, column): cell}, merges [(r0, c0, r1, c1)]}, a cell
    {kind: number|text|other, value, text (as shown), formula}. A problem: a part that will not read, a shared string
    or style named and absent, a number format unknown here, and ANY formula -- the writer is never to write one
    (A-92: a formula run is S1)."""
    import xml.etree.ElementTree as ET
    import zipfile
    try:
        zf = zipfile.ZipFile(path)
    except (OSError, zipfile.BadZipFile) as error:
        return [], ["not a ZIP: %s" % error]
    problems = []
    sheets = []
    with zf:
        names = set(zf.namelist())
        main = None
        for kind, target, _ in relationships_of(zf, "").values():
            if kind.endswith("/officeDocument"):
                main = part_path("", target)
        if main is None or main not in names:
            return [], ["no workbook part"]
        rels = relationships_of(zf, main)
        shared = []
        formats = dict(BUILTIN_FORMATS)
        xfs = []
        for kind, target, _ in rels.values():
            part = part_path(main, target)
            if kind.endswith("/sharedStrings") and part in names:
                for si in ET.fromstring(zf.read(part)).iter(SS + "si"):
                    shared.append("".join(t.text or "" for t in si.iter(SS + "t")))
            elif kind.endswith("/styles") and part in names:
                styles = ET.fromstring(zf.read(part))
                for fmt in styles.iter(SS + "numFmt"):
                    formats[int(fmt.get("numFmtId"))] = fmt.get("formatCode", "")
                xf_list = styles.find(SS + "cellXfs")
                for xf in (xf_list if xf_list is not None else []):
                    xfs.append({"format": int(xf.get("numFmtId", "0")), "quote": xf.get("quotePrefix") in ("1", "true")})
        workbook = ET.fromstring(zf.read(main))
        for sheet in workbook.iter(SS + "sheet"):
            rel = rels.get(sheet.get(R_ID))
            part = part_path(main, rel[1]) if rel else None
            if part not in names:
                problems.append("sheet %r: no part" % sheet.get("name"))
                continue
            root = ET.fromstring(zf.read(part))
            cells = {}
            for c in root.iter(SS + "c"):
                place = cell_place(c.get("r"))
                if place is None:
                    problems.append("%s: a cell with no reference" % part)
                    continue
                if c.find(SS + "f") is not None:
                    problems.append("%s %s: a FORMULA written" % (sheet.get("name"), c.get("r")))
                kind = c.get("t", "n")
                v = c.find(SS + "v")
                style = int(c.get("s", "0"))
                xf = xfs[style] if style < len(xfs) else None
                if xf is None and style:
                    problems.append("%s %s: style %d absent" % (sheet.get("name"), c.get("r"), style))
                cell = {"kind": "other", "value": None, "text": "", "quote": bool(xf and xf["quote"])}
                if kind == "s" and v is not None:
                    index = int(v.text)
                    if index >= len(shared):
                        problems.append("%s %s: shared string %d absent" % (sheet.get("name"), c.get("r"), index))
                        continue
                    cell.update(kind="text", value=shared[index], text=shared[index])
                elif kind == "inlineStr":
                    text = "".join(t.text or "" for t in c.iter(SS + "t"))
                    cell.update(kind="text", value=text, text=text)
                elif kind == "str":
                    cell.update(kind="text", value=v.text if v is not None else "", text=v.text if v is not None else "")
                elif kind == "n" and v is not None:
                    value = float(v.text)
                    code = formats.get(xf["format"] if xf else 0)
                    shown = shown_number(value, code) if code is not None else None
                    if shown is None:
                        problems.append("%s %s: number format %r unknown here" % (sheet.get("name"), c.get("r"), code))
                        shown = str(value)
                    cell.update(kind="number", value=value, text=shown)
                elif v is None and kind in ("n", "s"):
                    pass   # an empty cell, a border's
                else:
                    cell.update(kind="other", value=v.text if v is not None else None, text=v.text if v is not None else "")
                cells[place] = cell
            merges = []
            for m in root.iter(SS + "mergeCell"):
                ends = (m.get("ref") or "").split(":")
                a, b = (cell_place(ends[0]), cell_place(ends[-1])) if ends else (None, None)
                if a is None or b is None:
                    problems.append("%s: a merge %r that does not read" % (sheet.get("name"), m.get("ref")))
                    continue
                merges.append((a[0], a[1], b[0], b[1]))
            sheets.append({"name": sheet.get("name"), "cells": cells, "merges": merges})
    return sheets, problems


def labelled_tables(label_path):
    """Each labelled table: Stage 8's with its cells -- row, column, spans, text, number -- and Stage 5's with its
    lines' texts and its shape alone (`cells` then carry no place)."""
    with open(label_path, encoding="utf-8") as f:
        label = json.load(f)
    tables = []
    if "flow" in label:
        for item in label["flow"]:
            if item["kind"] == "table":
                tables.append({"rows": item["rows"], "columns": item["columns"], "placed": True,
                               "cells": [{"row": c["row"], "column": c["column"], "rowSpan": c.get("rowSpan", 1),
                                          "columnSpan": c.get("columnSpan", 1), "text": norm(c["text"]),
                                          "number": c.get("number")} for c in item["cells"]]})
        return tables
    for page in label["pages"]:
        lines = {line["id"]: line for line in page["lines"]}
        shapes = list(page.get("tables", []))
        for b in page["blocks"]:
            if b["role"] != "table":
                continue
            shape = shapes.pop(0) if shapes else {"rows": 0, "cols": 0}
            texts = [norm(lines[i]["text"]) for i in b["lines"]]
            tables.append({"rows": shape["rows"], "columns": shape["cols"], "placed": False,
                           "cells": [{"text": t, "number": float(t.replace(",", "")) if NUMBER.match(t) else None}
                                     for t in texts]})
    return tables


def number_right(cell, want):
    """`want` a labelled number or None: the cell stores a number equal to it, or -- None -- stores no number."""
    if want is None:
        return cell is None or cell["kind"] != "number"
    return cell is not None and cell["kind"] == "number" and abs(cell["value"] - want) <= 1e-9 * max(1.0, abs(want))


def placed_table(sheet, table, r0, c0):
    """(cells right, grid exact) for a Stage 8 table anchored at (r0, c0) of the sheet."""
    right = 0
    owned = set()
    merges = set(sheet["merges"])
    for cell in table["cells"]:
        r, c = r0 + cell["row"], c0 + cell["column"]
        rs, cs = cell["rowSpan"], cell["columnSpan"]
        for dr in range(rs):
            for dc in range(cs):
                owned.add((r + dr, c + dc))
        got = sheet["cells"].get((r, c))
        text = norm(got["text"]) if got else ""
        spanned = (r, c, r + rs - 1, c + cs - 1) in merges if (rs > 1 or cs > 1) else \
            not any(m[0] == r and m[1] == c for m in merges)
        if text == cell["text"] and number_right(got, cell["number"]) and spanned:
            right += 1
    stray = [p for p, got in sheet["cells"].items()
             if r0 <= p[0] < r0 + table["rows"] and c0 <= p[1] < c0 + table["columns"] and got["text"].strip()
             and p not in {(r0 + c["row"], c0 + c["column"]) for c in table["cells"]}]
    return right, right == len(table["cells"]) and not stray


def shape_table(sheet, table, r0, c0):
    """(lines right, grid exact) for a Stage 5 table -- lines and a shape, no places -- anchored at (r0, c0): each
    labelled line one cell's text inside the rows by columns there, a number stored as a number."""
    from collections import Counter
    inside = {}
    for p, got in sheet["cells"].items():
        if r0 <= p[0] < r0 + table["rows"] and c0 <= p[1] < c0 + table["columns"] and got["text"].strip():
            inside.setdefault(norm(got["text"]), []).append(got)
    right = 0
    for cell in table["cells"]:
        candidates = inside.get(cell["text"], [])
        for i, got in enumerate(candidates):
            if number_right(got, cell["number"]):
                del candidates[i]
                right += 1
                break
    total_inside = sum(1 for p, got in sheet["cells"].items()
                       if r0 <= p[0] < r0 + table["rows"] and c0 <= p[1] < c0 + table["columns"] and got["text"].strip())
    return right, right == len(table["cells"]) and total_inside == len(table["cells"])


def xlsx_scores(label_path, sheets):
    """§3.2's Excel row: CELLS, the labelled cells right (text as shown, place, spans, a number stored as one) over
    every labelled cell; GRIDS, the labelled tables found whole and nothing else inside them. Each table is taken
    where on any sheet it scores best. None for a file with no labelled table."""
    tables = labelled_tables(label_path)
    if not tables:
        return {"cells": None, "grids": None}
    cells_right = cells_total = grids = 0
    for table in tables:
        best = (0, False)
        first = next((c for c in table["cells"] if c["text"]), None)
        for sheet in sheets:
            anchors = set()
            for p, got in sheet["cells"].items():
                if first is not None and norm(got["text"]) == first["text"]:
                    anchors.add((p[0] - first.get("row", 0), p[1] - first.get("column", 0)))
            for r0, c0 in anchors:
                got = (placed_table if table["placed"] else shape_table)(sheet, table, r0, c0)
                if got > best:
                    best = got
        cells_right += best[0]
        cells_total += len(table["cells"])
        grids += 1 if best[1] else 0
    return {"cells": cells_right / cells_total if cells_total else None, "grids": grids / len(tables)}


def source_page(pdf_path):
    """The corpus file's first page size as shown, (width, height): its first `/MediaBox` and `/Rotate`, read from its
    bytes and from inside its compressed streams. Bounded to the corpus's labelled files -- every page one size, none
    turned, a page tree no deeper than these generators write."""
    import zlib
    data = open(pdf_path, "rb").read()
    texts = [data]
    for m in re.finditer(rb"stream\r?\n", data):
        try:
            texts.append(zlib.decompressobj().decompress(data[m.end():m.end() + 4_000_000]))
        except zlib.error:
            pass
    box = rotate = None
    for text in texts:
        if box is None:
            m = re.search(rb"/MediaBox\s*\[\s*([-0-9.]+)\s+([-0-9.]+)\s+([-0-9.]+)\s+([-0-9.]+)\s*\]", text)
            if m:
                box = [float(x) for x in m.groups()]
        if rotate is None:
            m = re.search(rb"/Rotate\s+(-?\d+)", text)
            if m:
                rotate = int(m.group(1))
    if box is None:
        return None
    width, height = abs(box[2] - box[0]), abs(box[3] - box[1])
    return (height, width) if (rotate or 0) % 180 else (width, height)


def read_pptx(path):
    """(deck, problems): the slide size in points and each slide's text boxes -- left, top, width, height in points,
    turn, text (its paragraphs by newlines), whether right to left or vertical -- and its pictures, in the order the
    presentation names its slides."""
    import xml.etree.ElementTree as ET
    import zipfile
    try:
        zf = zipfile.ZipFile(path)
    except (OSError, zipfile.BadZipFile) as error:
        return None, ["not a ZIP: %s" % error]
    problems = []
    with zf:
        names = set(zf.namelist())
        main = None
        for kind, target, _ in relationships_of(zf, "").values():
            if kind.endswith("/officeDocument"):
                main = part_path("", target)
        if main is None or main not in names:
            return None, ["no presentation part"]
        root = ET.fromstring(zf.read(main))
        size = root.find(P_NS + "sldSz")
        if size is None:
            return None, ["no slide size"]
        deck = {"width": int(size.get("cx")) / EMU, "height": int(size.get("cy")) / EMU, "slides": []}
        rels = relationships_of(zf, main)
        for sid in root.iter(P_NS + "sldId"):
            rel = rels.get(sid.get(R_ID))
            part = part_path(main, rel[1]) if rel else None
            if part not in names:
                problems.append("slide %s: no part" % sid.get("id"))
                continue
            slide = ET.fromstring(zf.read(part))
            boxes = []
            for sp in slide.iter(P_NS + "sp"):
                xfrm = sp.find(P_NS + "spPr/" + A_NS + "xfrm")
                body = sp.find(P_NS + "txBody")
                if xfrm is None or body is None:
                    continue
                off, ext = xfrm.find(A_NS + "off"), xfrm.find(A_NS + "ext")
                paragraphs = ["".join(t.text or "" for t in p.iter(A_NS + "t")) for p in body.iter(A_NS + "p")]
                ppr = body.find(A_NS + "p/" + A_NS + "pPr")
                bodypr = body.find(A_NS + "bodyPr")
                boxes.append({"left": int(off.get("x")) / EMU, "top": int(off.get("y")) / EMU,
                              "width": int(ext.get("cx")) / EMU, "height": int(ext.get("cy")) / EMU,
                              "turn": int(xfrm.get("rot", "0")) / 60000.0, "text": "\n".join(paragraphs),
                              "rtl": ppr is not None and ppr.get("rtl") in ("1", "true"),
                              "vertical": bodypr is not None and bodypr.get("vert", "horz") != "horz"})
            pictures = sum(1 for _ in slide.iter(P_NS + "pic"))
            deck["slides"].append({"boxes": boxes, "pictures": pictures})
    return deck, problems


def nfkd(text):
    return re.sub(r"\s+", " ", unicodedata.normalize("NFKD", text)).strip()


def pptx_scores(label_path, deck, shown, drawn_share):
    """§3.2's PowerPoint row: SLIDE, the slide's size the source's first page's as shown (within half a point); BOXES,
    the labelled horizontal lines a box on their page's slide holds -- its text found in the box's, or a line in
    pieces found word by word in boxes beside each other -- the box's left edge within 3 pt of the line's (its right
    edge for right to left) and the line's baseline inside the box, the box mapped back through the slide's fit;
    DRAWN, the same 3 pt held to where the real PowerPoint DREW each line (`[A-93-drawn]`, by hand), None until it has
    measured THIS file;
    TEXT, the slides' words against every labelled line's, as the layout text is scored. BOXES reads the package: it
    holds a box's edge to the line's, and the baseline only to the box's height -- where a box's baseline falls is
    PowerPoint's to decide, and DRAWN is what measures it."""
    with open(label_path, encoding="utf-8") as f:
        label = json.load(f)
    slide = None
    if shown is not None:
        slide = 1.0 if abs(deck["width"] - shown[0]) <= 0.5 and abs(deck["height"] - shown[1]) <= 0.5 else 0.0
    total = placed = 0
    page_w, page_h = shown if shown is not None else (deck["width"], deck["height"])
    scale = min(deck["width"] / page_w, deck["height"] / page_h)
    off_x = (deck["width"] - page_w * scale) / 2.0
    off_y = (deck["height"] - page_h * scale) / 2.0
    for k, page in enumerate(label["pages"]):
        boxes = deck["slides"][k]["boxes"] if k < len(deck["slides"]) else []
        mapped = [{"left": (b["left"] - off_x) / scale, "right": (b["left"] + b["width"] - off_x) / scale,
                   "top": (b["top"] - off_y) / scale, "bottom": (b["top"] + b["height"] - off_y) / scale,
                   "text": nfkd(b["text"])} for b in boxes if not b["vertical"] and abs(b["turn"]) < 0.01]
        for line in page["lines"]:
            if line.get("direction") == "ttb" or not line["text"].strip():
                continue
            total += 1
            want = nfkd(line["text"])
            rtl = line.get("direction") == "rtl"
            down = page_h - line["baseline"]
            edge = line["x1"] if rtl else line["x0"]
            on_line = [b for b in mapped if b["top"] - 0.01 <= down <= b["bottom"] + 0.01]

            def near(found):
                x = max(b["right"] for b in found) if rtl else min(b["left"] for b in found)
                return abs(x - edge) <= 3.0

            if any(want in b["text"] and near([b]) for b in on_line):
                placed += 1
                continue
            words = want.split(" ")
            holding = [b for b in on_line if any(w in b["text"].split(" ") for w in words)]
            if holding and all(any(w in b["text"].split(" ") for b in holding) for w in words) and near(holding):
                placed += 1
    text = " ".join(b["text"] for s in deck["slides"] for b in s["boxes"])
    return {"slide": slide, "boxes": placed / total if total else None, "drawn": drawn_share,
            "text": layout_f1(label_path, norm(text))}


def fresh(reading, written):
    """A reading by Office made AFTER the file it read was written: one from an earlier run reads another file."""
    return os.path.exists(reading) and os.path.exists(written) and os.path.getmtime(reading) >= os.path.getmtime(written)


def office_report(results):
    lines = []
    for fmt, rows, bars in (("xlsx", XLSX_ROWS, XLSX_BARS), ("xlsxPages", XLSX_ROWS, XLSX_BARS),
                            ("pptx", PPTX_ROWS, PPTX_BARS)):
        if not any(fmt in r["scores"] for r in results):
            continue
        lines.append("== %s" % fmt)
        lines.append("%-16s " % "file" + " ".join("%10s" % r for r in rows))
        sums = {r: [] for r in rows}
        for result in results:
            if fmt not in result["scores"]:
                continue
            cells = []
            for r in rows:
                value = result["scores"][fmt].get(r)
                if value is None:
                    cells.append("%10s" % "-")
                    continue
                sums[r].append(value)
                cells.append("%10s" % ("%.4f%s" % (value, "" if value >= bars[r] - 1e-9 else "*")))
            lines.append("%-16s " % result["label"][:16] + " ".join(cells))
        lines.append("%-16s " % "mean" + " ".join("%10s" % ("%.4f" % (sum(v) / len(v)) if v else "-") for v in sums.values()))
        lines.append("%-16s " % "bar" + " ".join("%10s" % ("%.2f" % bars[r]) for r in rows))
        met = [r for r in rows if sums[r] and sum(sums[r]) / len(sums[r]) >= bars[r] - 1e-9]
        lines.append("bars met by the mean: %s" % (", ".join(met) or "none"))
    return "\n".join(lines)


def excel_reading(folder, name, sheets):
    """What the real Excel read of our file (`office-open.ps1`, by hand), held to what this reader reads of it: each
    cell's value and kind -- a number Excel's Double of the same value, text its String of the same text, NO cell a
    formula -- and the merges. None when Excel has not read THIS file -- no reading, or one older than the file, which
    `render.flowexport.score` writes anew each run; else the differences, each a check failed (A-92)."""
    path = os.path.join(folder, "..", "office-open", name + ".json")
    if not fresh(path, os.path.join(folder, name)):
        return None
    with open(path, encoding="utf-8-sig") as f:
        excel = json.load(f)
    problems = []
    by_name = {s["name"]: s for s in sheets}
    for sheet in excel.get("sheets", []):
        ours = by_name.get(sheet["name"])
        if ours is None:
            problems.append("Excel read a sheet %r we did not write" % sheet["name"])
            continue
        seen = set()
        for cell in sheet.get("cells", []):
            place = (cell["row"] - 1, cell["column"] - 1)
            if cell.get("formula"):
                problems.append("%s R%dC%d: Excel reads a FORMULA" % (sheet["name"], cell["row"], cell["column"]))
            mine = ours["cells"].get(place)
            value = cell.get("value")
            if value in (None, ""):
                continue
            seen.add(place)
            if mine is None:
                problems.append("%s R%dC%d: Excel reads %r where we wrote nothing" % (sheet["name"], cell["row"], cell["column"], value))
            elif mine["kind"] == "number":
                if cell.get("type") != "Double" or abs(float(value) - mine["value"]) > 1e-9 * max(1.0, abs(mine["value"])):
                    problems.append("%s R%dC%d: our number %r read by Excel as %s %r" % (sheet["name"], cell["row"], cell["column"], mine["value"], cell.get("type"), value))
                elif norm(cell.get("text", "")) != norm(mine["text"]) and "#" not in cell.get("text", ""):
                    problems.append("%s R%dC%d: our number shown %r, by Excel %r" % (sheet["name"], cell["row"], cell["column"], mine["text"], cell.get("text")))
            elif cell.get("type") != "String" or value != mine["value"]:
                problems.append("%s R%dC%d: our text %r read by Excel as %s %r" % (sheet["name"], cell["row"], cell["column"], mine["value"], cell.get("type"), value))
        for place, mine in ours["cells"].items():
            if mine["text"] and place not in seen:
                problems.append("%s %r: written, not read by Excel" % (sheet["name"], mine["text"]))
        excel_merges = sorted(tuple(cell_place(end) for end in m.split(":")) for m in sheet.get("merges", []))
        our_merges = sorted(((a, b), (c, d)) for a, b, c, d in ours["merges"])
        if excel_merges != our_merges:
            problems.append("%s: merges %s, Excel's %s" % (sheet["name"], our_merges, excel_merges))
    return problems


# Every format a manifest may name: RawPage's (checked) and, where A-88 wrote them, Word's own conversion's (scored).
FORMATS = (("flow", None, True), ("html", read_html, True), ("htmlBeside", read_html, True), ("rtf", read_rtf, True),
           ("docx", read_docx, True), ("text", read_text, False), ("wordDocx", read_docx, True), ("wordRtf", read_rtf, True))
WORD_FORMATS = ("wordDocx", "wordRtf")


def zero_scores():
    """§3.2's rule 1: a file the engine could not open, finish or write scores 0 on every row."""
    return {r: 0.0 for r in ROWS}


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
    present = [fmt for fmt, _, _ in FORMATS if any(fmt in r["scores"] for r in results)] + ["layout"]
    for fmt in present:
        lines.append("== %s" % fmt)
        lines.append("%-16s " % "file" + " ".join("%10s" % r for r in ROWS))
        sums = {r: [] for r in ROWS}
        for result in results:
            if fmt not in result["scores"]:
                continue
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

def office_self_test(folder):
    """T16's planted faults: a workbook and a presentation built here, clean and then each with one fault."""
    import time
    import zipfile
    failures = []

    def package(path, parts):
        with zipfile.ZipFile(path, "w") as zf:
            for name, text in parts.items():
                zf.writestr(name, text)

    rels_head = '<Relationships xmlns="http://schemas.openxmlformats.org/package/2006/relationships">'
    rel_kind = "http://schemas.openxmlformats.org/officeDocument/2006/relationships/"

    def workbook(path, cells, merges=(), formula=None):
        """cells: {ref: ("s", text) | ("n", value, style)}; style 1 is #,##0.0, 0 General."""
        strings = []
        rows = {}
        for ref, cell in cells.items():
            row = int(re.sub(r"[A-Z]", "", ref))
            if cell[0] == "s":
                strings.append(cell[1])
                xml = '<c r="%s" t="s"><v>%d</v></c>' % (ref, len(strings) - 1)
            else:
                xml = '<c r="%s" s="%d"><v>%s</v></c>' % (ref, cell[2], cell[1])
            if ref == formula:
                xml = xml.replace("<v>", "<f>1+1</f><v>")
            rows.setdefault(row, []).append(xml)
        sheet = ('<worksheet xmlns="http://schemas.openxmlformats.org/spreadsheetml/2006/main"><sheetData>'
                 + "".join('<row r="%d">%s</row>' % (r, "".join(rows[r])) for r in sorted(rows)) + "</sheetData>"
                 + ('<mergeCells count="%d">%s</mergeCells>' % (len(merges), "".join('<mergeCell ref="%s"/>' % m for m in merges))
                    if merges else "") + "</worksheet>")
        ns = 'xmlns="http://schemas.openxmlformats.org/spreadsheetml/2006/main"'
        package(path, {
            "_rels/.rels": rels_head + '<Relationship Id="rId1" Type="%sofficeDocument" Target="xl/workbook.xml"/></Relationships>' % rel_kind,
            "xl/workbook.xml": '<workbook %s xmlns:r="http://schemas.openxmlformats.org/officeDocument/2006/relationships"><sheets>'
                               '<sheet name="Table 1" sheetId="1" r:id="rId1"/></sheets></workbook>' % ns,
            "xl/_rels/workbook.xml.rels": rels_head + '<Relationship Id="rId1" Type="%sworksheet" Target="worksheets/sheet1.xml"/>'
                                         '<Relationship Id="rId2" Type="%ssharedStrings" Target="sharedStrings.xml"/>'
                                         '<Relationship Id="rId3" Type="%sstyles" Target="styles.xml"/></Relationships>'
                                         % (rel_kind, rel_kind, rel_kind),
            "xl/worksheets/sheet1.xml": sheet,
            "xl/sharedStrings.xml": "<sst %s>%s</sst>" % (ns, "".join("<si><t>%s</t></si>" % s for s in strings)),
            "xl/styles.xml": '<styleSheet %s><numFmts count="1"><numFmt numFmtId="164" formatCode="#,##0.0"/></numFmts>'
                             '<cellXfs count="2"><xf numFmtId="0"/><xf numFmtId="164"/></cellXfs></styleSheet>' % ns})

    # A Stage 8 label: a heading cell spanning two columns, a number grouped with one decimal, `=1+1` as text.
    label8 = os.path.join(folder, "excel-label.json")
    json.dump({"flow": [{"id": 0, "kind": "table", "rows": 3, "columns": 2, "cells": [
        {"row": 0, "column": 0, "rowSpan": 1, "columnSpan": 2, "text": "Totals", "number": None},
        {"row": 1, "column": 0, "text": "Pens", "number": None}, {"row": 1, "column": 1, "text": "1,402.5", "number": 1402.5},
        {"row": 2, "column": 0, "text": "=1+1", "number": None}, {"row": 2, "column": 1, "text": "12", "number": 12}]}],
        "pages": []}, open(label8, "w", encoding="utf-8"))
    clean = {"A1": ("s", "Totals"), "A2": ("s", "Pens"), "B2": ("n", "1402.5", 1), "A3": ("s", "=1+1"), "B3": ("n", "12", 0)}
    book = os.path.join(folder, "book.xlsx")
    workbook(book, clean, merges=["A1:B1"])
    sheets, problems = read_xlsx(book)
    got = xlsx_scores(label8, sheets)
    if problems or got != {"cells": 1.0, "grids": 1.0}:
        failures.append("a clean workbook was refused: %s %s" % (problems, got))
    plants = [
        ("a number stored as text", dict(clean, B2=("s", "1,402.5")), ["A1:B1"], None, "cells"),
        ("a span not merged", clean, [], None, "cells"),
        ("a cell a column out", {k: v for k, v in dict(clean, C3=("n", "12", 0)).items() if k != "B3"}, ["A1:B1"], None, "cells"),
        ("a stray cell inside the grid", dict(clean, B1=("s", "stray")), ["A1:B1"], None, "grids"),
        ("a number shown in the wrong format", dict(clean, B2=("n", "1402.5", 0)), ["A1:B1"], None, "cells"),
    ]
    for what, cells, merges, formula, row in plants:
        workbook(book, cells, merges=merges, formula=formula)
        sheets, problems = read_xlsx(book)
        if xlsx_scores(label8, sheets)[row] >= XLSX_BARS[row]:
            failures.append("Excel: %s was not found" % what)
    workbook(book, clean, merges=["A1:B1"], formula="B3")
    if not any("FORMULA" in p for p in read_xlsx(book)[1]):
        failures.append("Excel: a formula written was not found")
    # A Stage 5 label: lines and a shape alone.
    label5 = os.path.join(folder, "excel-label5.json")
    json.dump({"pages": [{"lines": [{"id": i, "text": t} for i, t in enumerate(["Part", "12", "Bolt", "7"])],
                          "blocks": [{"id": 0, "role": "table", "lines": [0, 1, 2, 3]}], "tables": [{"rows": 2, "cols": 2}]}]},
              open(label5, "w", encoding="utf-8"))
    workbook(book, {"A1": ("s", "Part"), "B1": ("n", "12", 0), "A2": ("s", "Bolt"), "B2": ("n", "7", 0)})
    if xlsx_scores(label5, read_xlsx(book)[0]) != {"cells": 1.0, "grids": 1.0}:
        failures.append("a clean Stage 5 table was refused")
    workbook(book, {"A1": ("s", "Part"), "B1": ("s", "12"), "A2": ("s", "Bolt"), "B2": ("n", "7", 0)})
    if xlsx_scores(label5, read_xlsx(book)[0])["cells"] >= XLSX_BARS["cells"]:
        failures.append("Excel: a Stage 5 number stored as text was not found")
    # What Excel read: compared only when read after the file was written; then each difference found.
    workbook(book, clean, merges=["A1:B1"])
    sheets = read_xlsx(book)[0]
    reading_folder = os.path.join(folder, "office-open")
    os.makedirs(reading_folder, exist_ok=True)
    reading = os.path.join(reading_folder, "book.xlsx.json")
    written = os.path.join(folder, "written")
    os.makedirs(written, exist_ok=True)
    import shutil
    shutil.copy(book, os.path.join(written, "book.xlsx"))

    def excel_says(cells, merges):
        json.dump({"sheets": [{"name": "Table 1", "cells": cells, "merges": merges}]}, open(reading, "w", encoding="utf-8"))
        later = time.time() + 5
        os.utime(reading, (later, later))
        return excel_reading(written, "book.xlsx", sheets)

    right = [{"row": 1, "column": 1, "value": "Totals", "type": "String", "text": "Totals", "formula": False},
             {"row": 2, "column": 1, "value": "Pens", "type": "String", "text": "Pens", "formula": False},
             {"row": 2, "column": 2, "value": 1402.5, "type": "Double", "text": "1,402.5", "formula": False},
             {"row": 3, "column": 1, "value": "=1+1", "type": "String", "text": "=1+1", "formula": False},
             {"row": 3, "column": 2, "value": 12.0, "type": "Double", "text": "12", "formula": False}]
    if excel_says(right, ["A1:B1"]) != []:
        failures.append("Excel's clean reading was refused: %s" % excel_says(right, ["A1:B1"]))
    evaluated = [dict(c, value=2.0, type="Double", text="2", formula=True) if c["value"] == "=1+1" else c for c in right]
    if not excel_says(evaluated, ["A1:B1"]):
        failures.append("Excel: a formula run was not found")
    flagged = [dict(c, formula=True) if c["value"] == "=1+1" else c for c in right]   # the formula alone, nothing shown
    if not any("FORMULA" in p for p in excel_says(flagged, ["A1:B1"])):
        failures.append("Excel: a cell Excel holds as a formula was not found")
    as_text = [dict(c, type="String", value="1402.5") if c["value"] == 1402.5 else c for c in right]
    if not excel_says(as_text, ["A1:B1"]):
        failures.append("Excel: a number read as text was not found")
    if not excel_says(right, []):
        failures.append("Excel: a merge Excel did not read was not found")
    old = time.time() - 3600
    os.utime(reading, (old, old))
    if excel_reading(written, "book.xlsx", sheets) is not None:
        failures.append("Excel: a reading older than the file was compared")

    # PowerPoint: a 720 by 405 slide; a title, a right-to-left line, a line in two pieces.
    label_p = os.path.join(folder, "slides-label.json")
    json.dump({"pages": [{"lines": [
        {"text": "Getting documents out", "x0": 40, "x1": 324, "baseline": 366, "size": 26},
        {"text": "\u05e9\u05dc\u05d5\u05dd \u05d1\u05d9\u05ea", "x0": 427, "x1": 520, "baseline": 300, "size": 20, "direction": "rtl"},
        {"text": "- Facade tiles", "x0": 40, "x1": 160, "baseline": 250, "size": 18}]}]}, open(label_p, "w", encoding="utf-8"))

    def box(text, left, baseline, size, width, rtl=False):
        return {"text": text, "left": left, "top": 405 - baseline - 0.8 * size, "width": width, "height": size, "rtl": rtl}

    clean_boxes = [box("Getting documents out", 40, 366, 26, 284),
                   # set from the right: its left edge not the line's, its right edge on the line's `x1`
                   box("\u05e9\u05dc\u05d5\u05dd \u05d1\u05d9\u05ea", 400, 300, 20, 120, rtl=True),
                   box("-", 40, 250, 18, 18), box("Facade tiles", 58, 250, 18, 102)]

    def presentation(path, width, height, boxes):
        shapes = "".join(
            '<p:sp><p:spPr><a:xfrm><a:off x="%d" y="%d"/><a:ext cx="%d" cy="%d"/></a:xfrm></p:spPr><p:txBody><a:bodyPr/>'
            '<a:p><a:pPr%s/><a:r><a:t>%s</a:t></a:r></a:p></p:txBody></p:sp>'
            % (round(b["left"] * EMU), round(b["top"] * EMU), round(b["width"] * EMU), round(b["height"] * EMU),
               ' rtl="1"' if b["rtl"] else "", b["text"]) for b in boxes)
        ns = ('xmlns:p="http://schemas.openxmlformats.org/presentationml/2006/main" '
              'xmlns:a="http://schemas.openxmlformats.org/drawingml/2006/main" '
              'xmlns:r="http://schemas.openxmlformats.org/officeDocument/2006/relationships"')
        package(path, {
            "_rels/.rels": rels_head + '<Relationship Id="rId1" Type="%sofficeDocument" Target="ppt/presentation.xml"/></Relationships>' % rel_kind,
            "ppt/presentation.xml": '<p:presentation %s><p:sldIdLst><p:sldId id="256" r:id="rId1"/></p:sldIdLst>'
                                    '<p:sldSz cx="%d" cy="%d"/></p:presentation>' % (ns, round(width * EMU), round(height * EMU)),
            "ppt/_rels/presentation.xml.rels": rels_head + '<Relationship Id="rId1" Type="%sslide" Target="slides/slide1.xml"/>'
                                               '</Relationships>' % rel_kind,
            "ppt/slides/slide1.xml": "<p:sld %s><p:cSld><p:spTree>%s</p:spTree></p:cSld></p:sld>" % (ns, shapes)})

    deck_path = os.path.join(folder, "deck.pptx")
    presentation(deck_path, 720, 405, clean_boxes)
    deck, problems = read_pptx(deck_path)
    got = pptx_scores(label_p, deck, (720, 405), None) if deck else None
    if problems or got is None or got["slide"] != 1.0 or got["boxes"] != 1.0 or got["text"] < PPTX_BARS["text"]:
        failures.append("a clean presentation was refused: %s %s" % (problems, got))
    plants = [
        ("a slide of another size", 720, 540, clean_boxes, "slide"),
        ("a box 4 pt right of its line", 720, 405, [dict(clean_boxes[0], left=44)] + clean_boxes[1:], "boxes"),
        ("a box off its baseline", 720, 405, [dict(clean_boxes[0], top=clean_boxes[0]["top"] + 30)] + clean_boxes[1:], "boxes"),
        ("a right-to-left box off its right edge", 720, 405,
         clean_boxes[:1] + [dict(clean_boxes[1], left=396)] + clean_boxes[2:], "boxes"),
        ("a piece missing", 720, 405, clean_boxes[:3], "boxes"),
        ("text lost", 720, 405, [dict(clean_boxes[0], text="Getting out")] + clean_boxes[1:], "text"),
    ]
    for what, width, height, boxes, row in plants:
        presentation(deck_path, width, height, boxes)
        deck = read_pptx(deck_path)[0]
        if pptx_scores(label_p, deck, (720, 405), None)[row] >= PPTX_BARS[row]:
            failures.append("PowerPoint: %s was not found" % what)
    # The source's page as shown: its /MediaBox, turned by /Rotate, and found inside a compressed stream.
    import zlib
    pdf = os.path.join(folder, "page.pdf")
    open(pdf, "wb").write(b"%PDF-1.7\n1 0 obj\n<< /Type /Page /MediaBox [0 0 612 792] /Rotate 90 >>\nendobj\n")
    if source_page(pdf) != (792.0, 612.0):
        failures.append("a turned page's size was read as %s" % (source_page(pdf),))
    packed = zlib.compress(b"<< /Type /Page /MediaBox [0 0 595.276 841.89] >>")
    open(pdf, "wb").write(b"%PDF-1.7\n1 0 obj\n<< /Length " + str(len(packed)).encode() + b" /Filter /FlateDecode >>\nstream\n"
                          + packed + b"\nendstream\nendobj\n")
    if source_page(pdf) != (595.276, 841.89):
        failures.append("a page size inside a compressed stream was read as %s" % (source_page(pdf),))
    return failures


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
        # A picture in WORD's shape: `{\*\shppict{\pict{\*\picprop{\sp{\sn shapeType}{\sv 75}}}{\*\blipuid ...}\pngblip
        # <hex>}}` and its fallback `{\nonshppict{\pict\wmetafile8 <hex>}}` -- exactly ONE picture, of the PNG's size.
        png = b"\x89PNG\r\n\x1a\n" + struct.pack(">I", 13) + b"IHDR" + struct.pack(">II", 37, 23) + b"\x08\x02\x00\x00\x00"
        word_pict = (b"{\\*\\shppict{\\pict{\\*\\picprop\\shplid1025{\\sp{\\sn shapeType}{\\sv 75}}{\\sp{\\sn wzName}"
                     b"{\\sv Picture 1}}}\\picw979\\pich608{\\*\\blipuid 0123456789abcdef0123456789abcdef}\\pngblip\n"
                     + png.hex().encode("ascii") + b"}}{\\nonshppict{\\pict\\wmetafile8\\picw979\\pich608\n"
                     + b"0100090000" + b"}}")
        word_blocks, word_problems = rtf_of(good_rtf[:-1] + b"\\pard\\plain " + word_pict + b"\\par\n}")
        pictures = [b for b in word_blocks if b["kind"] == "picture"]
        if word_problems or [(b["width"], b["height"]) for b in pictures] != [(37, 23)]:
            failures.append("a picture in Word's RTF shape read as %s, not one of 37 x 23 (%s)"
                            % ([(b["width"], b["height"]) for b in pictures], word_problems))
        # A table in WORD's row form -- the cells, then the definition again in a group ending `\row` -- reads exactly
        # as the same table written with the definition first alone.
        word_rows = (good_rtf
                     .replace(b"b\\cell\\row", b"b\\cell{\\trowd\\cellx100\\cellx200\\row}")
                     .replace(b"\\pard\\intbl \\cell\\row", b"\\pard\\intbl \\cell{\\trowd\\clmgf\\cellx100\\clmrg\\cellx200\\row}"))
        if word_rows == good_rtf or rtf_of(word_rows) != rtf_of(good_rtf):
            failures.append("a table in Word's RTF row form did not read as the same table")
        # Word: clean, then planted. The heading's level and weight come from its STYLE alone, so the reader must
        # resolve styles to pass; the table's lower cell spans two columns.
        import zipfile

        def docx_of(document, styles_xml, numbering_xml=None, extra=None):
            path = os.path.join(folder, "x.docx")
            w = 'xmlns:w="http://schemas.openxmlformats.org/wordprocessingml/2006/main"'
            r = 'xmlns:r="http://schemas.openxmlformats.org/officeDocument/2006/relationships"'
            rel = '<Relationship Id="%s" Type="http://schemas.openxmlformats.org/officeDocument/2006/relationships/%s" Target="%s"/>'
            with zipfile.ZipFile(path, "w") as zf:
                zf.writestr("[Content_Types].xml", "<Types/>")
                zf.writestr("_rels/.rels", '<Relationships xmlns="http://schemas.openxmlformats.org/package/2006/relationships">'
                            + rel.replace("relationships/%s", "relationships/officeDocument") % ("rId1", "word/document.xml") + "</Relationships>")
                rels = rel % ("rId1", "styles", "styles.xml") + (rel % ("rId2", "numbering", "numbering.xml") if numbering_xml else "")
                for name, data in (extra or {}).items():
                    zf.writestr("word/" + name, data)
                    rels += rel % ("rIdX", "image", name)
                zf.writestr("word/_rels/document.xml.rels",
                            '<Relationships xmlns="http://schemas.openxmlformats.org/package/2006/relationships">' + rels + "</Relationships>")
                zf.writestr("word/document.xml", "<w:document %s %s><w:body>%s</w:body></w:document>" % (w, r, document))
                zf.writestr("word/styles.xml", "<w:styles %s>%s</w:styles>" % (w, styles_xml))
                if numbering_xml:
                    zf.writestr("word/numbering.xml", "<w:numbering %s>%s</w:numbering>" % (w, numbering_xml))
            return read_docx(path)

        good_styles = ('<w:docDefaults><w:rPrDefault><w:rPr><w:sz w:val="20"/></w:rPr></w:rPrDefault></w:docDefaults>'
                       '<w:style w:type="paragraph" w:default="1" w:styleId="Normal"><w:name w:val="Normal"/></w:style>'
                       '<w:style w:type="paragraph" w:styleId="Big"><w:name w:val="Big"/><w:basedOn w:val="Normal"/>'
                       '<w:pPr><w:outlineLvl w:val="0"/></w:pPr><w:rPr><w:b/><w:sz w:val="40"/></w:rPr></w:style>')
        cell = '<w:tc>%s<w:p><w:r><w:t>%s</w:t></w:r></w:p></w:tc>'
        good_docx = ('<w:p><w:pPr><w:pStyle w:val="Big"/></w:pPr><w:r><w:t>A title</w:t></w:r></w:p>'
                     '<w:p><w:r><w:t xml:space="preserve">Some text in a </w:t></w:r><w:r><w:t>paragraph.</w:t></w:r></w:p>'
                     '<w:tbl><w:tblGrid><w:gridCol/><w:gridCol/></w:tblGrid><w:tr>' + cell % ("", "a") + cell % ("", "b") + '</w:tr>'
                     '<w:tr>' + cell % ('<w:tcPr><w:gridSpan w:val="2"/></w:tcPr>', "c d") + '</w:tr></w:tbl>'
                     '<w:p><w:del><w:r><w:delText>deleted</w:delText></w:r></w:del>'
                     '<w:r><w:fldChar w:fldCharType="begin"/></w:r><w:r><w:instrText>PAGE</w:instrText></w:r></w:p>')
        blocks, problems = docx_of(good_docx, good_styles)
        s = score(label, blocks, True)
        if problems or any(s[r] is not None and s[r] < BARS[r] for r in ROWS):
            failures.append("the clean Word document did not pass: %s %s %s" % (problems, s, blocks))
        measured = {
            "text": (good_docx.replace("Some text in a ", "Other words entirely "), good_styles),
            "tables": (good_docx.replace('<w:gridSpan w:val="2"/>', ""), good_styles),
            "runs": (good_docx, good_styles.replace("<w:b/>", "")),
            "headings": (good_docx, good_styles.replace('<w:outlineLvl w:val="0"/>', "")),
        }
        for row, (document, styles_xml) in measured.items():
            got = score(label, docx_of(document, styles_xml)[0], True)
            if got[row] is None or got[row] >= BARS[row]:
                failures.append("a planted fault in the Word document's %s scored %s" % (row, got[row]))
        if docx_of(good_docx, good_styles)[1] or not read_docx(os.path.join(folder, "x.html"))[1]:
            failures.append("a file that is not a ZIP was read as a Word document")
        # Down: a vMerge continued adds a row to the cell above; numbered and typed list items; a text box read once.
        down = ('<w:tbl><w:tblGrid><w:gridCol/><w:gridCol/></w:tblGrid>'
                '<w:tr>' + cell % ('<w:tcPr><w:vMerge w:val="restart"/></w:tcPr>', "tall") + cell % ("", "x") + '</w:tr>'
                '<w:tr>' + cell % ('<w:tcPr><w:vMerge/></w:tcPr>', "") + cell % ("", "y") + '</w:tr></w:tbl>')
        tall = [c for c in docx_of(down, good_styles)[0][0]["cells"] if c["text"] == "tall"]
        if len(tall) != 1 or tall[0]["rowSpan"] != 2:
            failures.append("a cell merged down two rows was not read as one: %s" % tall)
        numbering = ('<w:abstractNum w:abstractNumId="0"><w:lvl w:ilvl="0"><w:numFmt w:val="bullet"/></w:lvl></w:abstractNum>'
                     '<w:abstractNum w:abstractNumId="1"><w:lvl w:ilvl="0"><w:numFmt w:val="decimal"/></w:lvl></w:abstractNum>'
                     '<w:num w:numId="1"><w:abstractNumId w:val="0"/></w:num><w:num w:numId="2"><w:abstractNumId w:val="1"/></w:num>')
        listed = ('<w:p><w:pPr><w:numPr><w:ilvl w:val="0"/><w:numId w:val="1"/></w:numPr></w:pPr><w:r><w:t>bulleted</w:t></w:r></w:p>'
                  '<w:p><w:pPr><w:numPr><w:ilvl w:val="0"/><w:numId w:val="2"/></w:numPr></w:pPr><w:r><w:t>counted</w:t></w:r></w:p>'
                  '<w:p><w:r><w:t>2.</w:t></w:r><w:r><w:tab/><w:t>typed</w:t></w:r></w:p>'
                  '<w:p><w:r><w:t xml:space="preserve">2. not a list</w:t></w:r></w:p>')
        items = [(b["kind"], b["text"], b["ordered"]) for b in docx_of(listed, good_styles, numbering)[0]]
        if items != [("listItem", "bulleted", False), ("listItem", "counted", True), ("listItem", "typed", True),
                     ("paragraph", "2. not a list", False)]:
            failures.append("lists were misread: %s" % items)
        mc = 'xmlns:mc="http://schemas.openxmlformats.org/markup-compatibility/2006"'
        boxed = ('<w:p><w:r><mc:AlternateContent %s><mc:Choice Requires="wps"><w:drawing><w:txbxContent><w:p><w:r><w:t>in a box</w:t>'
                 '</w:r></w:p></w:txbxContent></w:drawing></mc:Choice><mc:Fallback><w:pict><w:txbxContent><w:p><w:r><w:t>in a box</w:t>'
                 '</w:r></w:p></w:txbxContent></w:pict></mc:Fallback></mc:AlternateContent></w:r><w:r><w:t>anchor</w:t></w:r></w:p>') % mc
        got = [b["text"] for b in docx_of(boxed, good_styles)[0]]
        if got != ["anchor", "in a box"]:
            failures.append("a text box was not read once, after its anchor: %s" % got)
        png = b"\x89PNG\r\n\x1a\n\x00\x00\x00\rIHDR" + struct.pack(">II", 7, 5) + b"\x08\x02\x00\x00\x00"
        a = 'xmlns:a="http://schemas.openxmlformats.org/drawingml/2006/main"'
        drawn = '<w:p><w:r><w:drawing><a:blip %s r:embed="rIdX"/></w:drawing></w:r></w:p>' % a
        pictures = [(b["width"], b["height"]) for b in docx_of(drawn, good_styles, extra={"media/p.png": png})[0] if b["kind"] == "picture"]
        if pictures != [(7, 5)]:
            failures.append("a Word document's picture was not read at its pixels: %s" % pictures)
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
        # ---- Excel and PowerPoint (T16) ----
        failures.extend(office_self_test(folder))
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
    office = office_report(results)
    if office:
        print(office)
    with open(os.path.join(folder, "scores.json"), "w", encoding="utf-8") as f:
        json.dump({"bars": BARS, "excelBars": XLSX_BARS, "powerPointBars": PPTX_BARS, "results": results,
                   "failures": failures}, f, indent=1)
    for failure in failures:
        print("CHECK FAILED:", failure)
    print("%d file(s) scored; %d check(s) failed" % (len(results), len(failures)))
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
