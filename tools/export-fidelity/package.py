#!/usr/bin/env python3
"""tools/export-fidelity/package.py -- an Office Open XML package held to what a package is. Stage 8 T15
(`Stage8-SaveExport-Plan.md` D8-28; `Stage8-SaveExport-Testing-Guide.md` A-91). T16's `.xlsx` and `.pptx` are held to
the same.

THE STANDARD LIBRARY ONLY -- `zipfile` and `xml.etree` -- and no line shared with the writer (`core/export/OpcPackage`,
`DocxWriter`). What it checks, each a failure:
  * a ZIP that opens, every entry's CRC right (`ZipFile.testzip`), no name twice, no directory entry, no absolute name
    or `..`;
  * `[Content_Types].xml` there, and EVERY PART TYPED by it -- an `Override` for the part, or a `Default` for its
    extension;
  * every `.xml` and `.rels` part WELL FORMED;
  * every relationship RESOLVING: an internal target to a part in the package; an EXTERNAL target only a hyperlink, and
    only to a web, mail or FTP address -- D8-28's "no external relationship except a person's own hyperlinks";
  * NO MACRO: no `vbaProject` part, no macro-enabled content type, no ActiveX control.
What it cannot see: whether Office opens the package without a repair -- that is Word's own judgement (A-90, by hand).

Usage:
  package.py <file>...      each package checked; exit 0 when every one holds, 1 when one does not.
  package.py --self-test    the planted faults it must find, and a clean package it must pass (convention 7).
"""

import os
import re
import sys
import zipfile
import zlib
import xml.etree.ElementTree as ET

CT = "{http://schemas.openxmlformats.org/package/2006/content-types}"
REL = "{http://schemas.openxmlformats.org/package/2006/relationships}"
KEPT_SCHEMES = re.compile(r"^(https?|mailto|ftp):", re.I)


def rels_source(rels_name):
    """`word/_rels/document.xml.rels` -> `word/document.xml`; `_rels/.rels` -> `` (the package)."""
    folder, name = rels_name.rsplit("_rels/", 1)
    return folder + name[: -len(".rels")]


def resolve(source, target):
    if target.startswith("/"):
        parts = target.lstrip("/").split("/")
    else:
        folder = source.rsplit("/", 1)[0] if "/" in source else ""
        parts = (folder.split("/") if folder else []) + target.split("/")
    out = []
    for piece in parts:
        if piece == "..":
            if not out:
                return None
            out.pop()
        elif piece not in ("", "."):
            out.append(piece)
    return "/".join(out)


def check(path):
    problems = []
    try:
        zf = zipfile.ZipFile(path)
    except (OSError, zipfile.BadZipFile) as error:
        return ["not a ZIP: %s" % error]
    with zf:
        infos = zf.infolist()
        names = [i.filename for i in infos]
        if len(set(names)) != len(names):
            problems.append("a part named twice")
        for name in names:
            if name.endswith("/"):
                problems.append("a directory entry: %s" % name)
            if name.startswith("/") or ".." in name.split("/"):
                problems.append("a name outside the package: %s" % name)
        # A part that does not READ -- its deflate stream broken, its header unreadable -- is refused by name, never
        # a traceback (found by T15's plant P14: one byte of a deflated part changed made `read` raise past testzip).
        unreadable = set()
        for info in infos:
            try:
                zf.read(info.filename)
            except (zipfile.BadZipFile, zlib.error, EOFError, OSError, NotImplementedError) as error:
                unreadable.add(info.filename)
                problems.append("a part that does not read: %s: %s" % (info.filename, error))
        parts = set(names)
        if "[Content_Types].xml" not in parts:
            return problems + ["no [Content_Types].xml"]

        parsed = {}
        for name in names:
            if (name.endswith(".xml") or name.endswith(".rels")) and name not in unreadable:
                try:
                    parsed[name] = ET.fromstring(zf.read(name))
                except ET.ParseError as error:
                    problems.append("not well formed: %s: %s" % (name, error))

        types = parsed.get("[Content_Types].xml")
        defaults = {}
        overrides = {}
        if types is not None:
            for d in types.iter(CT + "Default"):
                defaults[d.get("Extension", "").lower()] = d.get("ContentType", "")
            for o in types.iter(CT + "Override"):
                overrides[o.get("PartName", "").lstrip("/")] = o.get("ContentType", "")
        for name in names:
            if name == "[Content_Types].xml" or name.endswith("/"):
                continue
            extension = name.rsplit(".", 1)[-1].lower() if "." in name.rsplit("/", 1)[-1] else ""
            kind = overrides.get(name, defaults.get(extension))
            if not kind:
                problems.append("a part no content type names: %s" % name)
            elif "macroEnabled" in kind or "vbaProject" in kind or "activeX" in kind.lower():
                problems.append("a macro or control: %s (%s)" % (name, kind))
            if "vbaproject" in name.lower() or "activex" in name.lower():
                problems.append("a macro or control part: %s" % name)
        for name in overrides:
            if name not in parts:
                problems.append("a content type for a part that is not there: /%s" % name)

        for name, root in parsed.items():
            if not name.endswith(".rels"):
                continue
            source = rels_source(name)
            if source and source not in parts:
                problems.append("relationships of a part that is not there: %s" % name)
            for rel in root.iter(REL + "Relationship"):
                target = rel.get("Target", "")
                kind = rel.get("Type", "")
                if rel.get("TargetMode") == "External":
                    if not kind.endswith("/hyperlink"):
                        problems.append("an external %s relationship: %s" % (kind.rsplit("/", 1)[-1], target))
                    elif not KEPT_SCHEMES.match(target):
                        problems.append("a link to an address a person may not follow: %s" % target)
                    continue
                resolved = resolve(source, target.split("#", 1)[0])
                if resolved is None or resolved not in parts:
                    problems.append("a relationship to a part that is not there: %s -> %s" % (name, target))
    return problems


def self_test():
    import tempfile
    failures = []
    w = "http://schemas.openxmlformats.org/wordprocessingml/2006/main"
    rels = '<Relationships xmlns="http://schemas.openxmlformats.org/package/2006/relationships">%s</Relationships>'
    rel = '<Relationship Id="%s" Type="http://schemas.openxmlformats.org/officeDocument/2006/relationships/%s" Target="%s"%s/>'
    types = ('<Types xmlns="http://schemas.openxmlformats.org/package/2006/content-types">'
             '<Default Extension="rels" ContentType="application/vnd.openxmlformats-package.relationships+xml"/>'
             '<Default Extension="xml" ContentType="application/xml"/><Default Extension="png" ContentType="image/png"/>'
             '<Override PartName="/word/document.xml" ContentType="application/vnd.openxmlformats-officedocument.wordprocessingml.document.main+xml"/>'
             '</Types>')
    clean = {
        "[Content_Types].xml": types,
        "_rels/.rels": rels % (rel % ("rId1", "officeDocument", "word/document.xml", "")),
        "word/document.xml": '<w:document xmlns:w="%s"><w:body/></w:document>' % w,
        "word/media/image1.png": "png bytes",
        "word/_rels/document.xml.rels": rels % (rel % ("rId1", "image", "media/image1.png", "")
                                               + rel % ("rId2", "hyperlink", "https://example.com/", ' TargetMode="External"')),
    }
    with tempfile.TemporaryDirectory() as folder:
        def package_of(parts, directory=False):
            path = os.path.join(folder, "x.docx")
            with zipfile.ZipFile(path, "w") as zf:
                if directory:
                    zf.writestr("word/", "")
                for name, data in parts.items():
                    zf.writestr(name, data)
            return check(path)

        if package_of(clean):
            failures.append("the clean package was refused: %s" % package_of(clean))
        plants = {
            "an untyped part": dict(clean, **{"word/media/image2.gif": "gif"}),
            "a part not well formed": dict(clean, **{"word/document.xml": "<w:document>"}),
            "a relationship to nothing": dict(clean, **{"word/_rels/document.xml.rels": rels % rel % ("rId1", "image", "media/gone.png", "")}),
            "an external picture": dict(clean, **{"word/_rels/document.xml.rels":
                                                  rels % rel % ("rId1", "image", "http://example.com/p.png", ' TargetMode="External"')}),
            "a script link": dict(clean, **{"word/_rels/document.xml.rels":
                                            rels % rel % ("rId1", "hyperlink", "javascript:alert(1)", ' TargetMode="External"')}),
            "a file link": dict(clean, **{"word/_rels/document.xml.rels":
                                          rels % rel % ("rId1", "hyperlink", "file:///C:/secret.txt", ' TargetMode="External"')}),
            "a macro": dict(clean, **{"[Content_Types].xml": types.replace("</Types>", '<Default Extension="bin" ContentType='
                                                                           '"application/vnd.ms-office.vbaProject"/></Types>'),
                                      "word/vbaProject.bin": "macro"}),
            "no content types": {k: v for k, v in clean.items() if k != "[Content_Types].xml"},
            "a type for a part not there": dict(clean, **{"[Content_Types].xml": types.replace(
                "</Types>", '<Override PartName="/word/gone.xml" ContentType="application/xml"/></Types>')}),
            "a name outside the package": dict(clean, **{"../escape.xml": "<x/>"}),
        }
        for what, parts in plants.items():
            if not package_of(parts):
                failures.append("a package with %s was not refused" % what)
        if not package_of(clean, directory=True):
            failures.append("a directory entry was not refused")
        # A CRC that does not hold: one byte of a stored part changed after it was written.
        path = os.path.join(folder, "x.docx")
        with zipfile.ZipFile(path, "w", zipfile.ZIP_STORED) as zf:
            for name, data in clean.items():
                zf.writestr(name, data)
        raw = bytearray(open(path, "rb").read())
        at = raw.find(b"png bytes")
        raw[at] ^= 0x20
        open(path, "wb").write(bytes(raw))
        if not check(path):
            failures.append("a CRC that does not hold was not found")
        # A deflated part's stream broken in its middle: refused by name, not a traceback.
        with zipfile.ZipFile(path, "w", zipfile.ZIP_DEFLATED) as zf:
            for name, data in clean.items():
                zf.writestr(name, data * (40 if name == "word/document.xml" else 1))
        raw = bytearray(open(path, "rb").read())
        info = zipfile.ZipFile(path).getinfo("word/document.xml")
        start = info.header_offset + 30 + len(info.filename.encode()) + len(info.extra)
        raw[start + info.compress_size // 2] ^= 0x5A
        open(path, "wb").write(bytes(raw))
        try:
            refused = check(path)
        except Exception as error:  # the fault this control exists for
            refused = []
            failures.append("a broken deflate stream raised %s instead of being refused" % type(error).__name__)
        if not refused or not any("does not read" in r or "CRC" in r for r in refused):
            failures.append("a broken deflate stream was not refused by name")
        open(path, "wb").write(b"not a zip")
        if not check(path):
            failures.append("a file that is not a ZIP was not refused")
    for f in failures:
        print("SELF-TEST FAILED:", f)
    print("self-test: %d planted fault(s) missed" % len(failures))
    return 1 if failures else 0


def main(argv):
    if len(argv) == 2 and argv[1] == "--self-test":
        return self_test()
    if len(argv) < 2:
        print(__doc__)
        return 2
    failed = 0
    for path in argv[1:]:
        problems = check(path)
        for p in problems:
            print("PACKAGE FAILED: %s: %s" % (path, p))
        failed += 1 if problems else 0
    print("%d package(s) checked; %d refused" % (len(argv) - 1, failed))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
