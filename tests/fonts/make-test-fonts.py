"""tests/fonts -- the faces the LINUX suites shape and embed with. Stage 8c T1 (Stage8c-Scripts-Plan.md Q1).

The product draws with Windows' own faces (Q1); a Linux job has none of them, so `core/text/`'s portable cases lend
these instead, under the families of the plan's table (D8c-3a). A TEST's faces, never the product's.

Every face is Noto, under the SIL Open Font License 1.1 (OFL.txt beside this file). Reproducible from upstream:

    python tests/fonts/make-test-fonts.py <download-dir>          # fetch, cut, write here
    python tests/fonts/make-test-fonts.py <download-dir> --check  # the files here equal what the script makes

  * Devanagari and Thai are copied WHOLE and unmodified (notofonts.github.io, hinted TTF).
  * Latin, Greek, Cyrillic, Armenian, Georgian, Hebrew and Arabic are MERGED into one face, `RawPage Test Sans`, its
    hinting taken out (five fonts' programs do not merge): the plan's table gives all seven to ONE Windows family, Segoe
    UI, and the stand-in lends this face under that name, so the table is exercised as it is written.
  * The four CJK faces (google/fonts, variable TrueType) are fixed at weight 400, cut to `samples.txt`'s characters and
    printable ASCII, and RENAMED `RawPage Test CJK <region>`: their copyright line reserves the font name 'Source', and
    OFL's condition 3 keeps a modified version from carrying a reserved name -- these carry no Noto or Source name.

A case that shapes on Linux may use only characters `samples.txt` holds for the CJK faces; any character for the others.
`--check` holds for fontTools' version that wrote them; another version may write other bytes.
Needs fontTools (4.61.1 when written); downloads with urllib from the URLs below.
"""

import hashlib
import io
import os
import sys
import urllib.request

from fontTools import subset
from fontTools.merge import Merger
from fontTools.merge import Options as MergeOptions
from fontTools.ttLib import TTFont
from fontTools.varLib import instancer

HERE = os.path.dirname(os.path.abspath(__file__))
NOTO = "https://raw.githubusercontent.com/notofonts/notofonts.github.io/main/fonts/{0}/hinted/ttf/{0}-Regular.ttf"
GOOGLE = "https://raw.githubusercontent.com/google/fonts/main/ofl/{0}/{1}%5Bwght%5D.ttf"

WHOLE = ["NotoSansDevanagari", "NotoSansThai"]
MERGED = ["NotoSans", "NotoSansArmenian", "NotoSansGeorgian", "NotoSansHebrew", "NotoSansArabic"]
CJK = {"SC": ("notosanssc", "NotoSansSC"), "TC": ("notosanstc", "NotoSansTC"), "JP": ("notosansjp", "NotoSansJP"),
       "KR": ("notosanskr", "NotoSansKR")}


def fetch(url, path):
    if not os.path.exists(path):
        with urllib.request.urlopen(url) as response, open(path, "wb") as out:
            out.write(response.read())
    with open(path, "rb") as f:
        return f.read()


def sample_characters():
    with open(os.path.join(HERE, "samples.txt"), encoding="utf-8") as f:
        text = f.read()
    return sorted({c for c in text if not c.isspace()} | {chr(c) for c in range(0x20, 0x7F)})


def rename(font, family):
    """Every name a reader shows, made ours; the copyright (0) and licence (13, 14) records are kept."""
    names = {1: family, 3: family + ";RawPage test cut", 4: family, 6: family.replace(" ", ""), 16: family, 17: "Regular"}
    table = font["name"]
    for record in list(table.names):
        if record.nameID in names or record.nameID in (2,):
            table.removeNames(nameID=record.nameID)
    for name_id, value in names.items():
        table.setName(value, name_id, 3, 1, 0x409)
    table.setName("Regular", 2, 3, 1, 0x409)


def cut_cjk(data, family):
    font = TTFont(io.BytesIO(data))
    font = instancer.instantiateVariableFont(font, {"wght": 400})
    options = subset.Options()
    options.layout_features = ["*"]
    options.name_IDs = ["*"]  # type: ignore[assignment] -- fontTools reads "*" as every name record
    options.notdef_outline = True
    options.hinting = False
    sub = subset.Subsetter(options)
    sub.populate(unicodes=[ord(c) for c in sample_characters()])
    sub.subset(font)
    rename(font, family)
    # The same bytes on every run: fontTools stamps `head.modified` with the time of the save unless told not to, which
    # the first --check found. The upstream file's own stamp is kept.
    font.recalcTimestamp = False
    out = io.BytesIO()
    font.save(out, reorderTables=True)
    return out.getvalue()


def saved(font):
    font.recalcTimestamp = False
    out = io.BytesIO()
    font.save(out, reorderTables=True)
    return out.getvalue()


def merged(paths, family):
    font = Merger(options=MergeOptions(drop_tables=["vhea", "vmtx", "DSIG"])).merge(paths)
    # The merger stamps `head.created` and `head.modified` with the time of the merge (the second --check found
    # `created`); the first input's stamps are kept instead.
    first = TTFont(paths[0], lazy=True)["head"]
    font["head"].created = first.created
    font["head"].modified = first.modified
    font = TTFont(io.BytesIO(saved(font)))
    options = subset.Options()
    options.layout_features = ["*"]
    options.name_IDs = ["*"]  # type: ignore[assignment] -- fontTools reads "*" as every name record
    options.notdef_outline = True
    options.hinting = False
    options.glyph_names = True
    sub = subset.Subsetter(options)
    sub.populate(unicodes=list(font.getBestCmap().keys()))
    sub.subset(font)
    rename(font, family)
    return saved(font)


def made(download_dir):
    files = {}
    for name in WHOLE:
        files[name + "-Regular.ttf"] = fetch(NOTO.format(name), os.path.join(download_dir, name + "-Regular.ttf"))
    paths = []
    for name in MERGED:
        fetch(NOTO.format(name), os.path.join(download_dir, name + "-Regular.ttf"))
        paths.append(os.path.join(download_dir, name + "-Regular.ttf"))
    files["RawPageTestSans-Regular.ttf"] = merged(paths, "RawPage Test Sans")
    for region, (folder, stem) in CJK.items():
        data = fetch(GOOGLE.format(folder, stem), os.path.join(download_dir, stem + "-VF.ttf"))
        files["RawPageTestCJK" + region + "-Regular.ttf"] = cut_cjk(data, "RawPage Test CJK " + region)
    return files


def main():
    # ONE hash seed, or the merger's set iteration -- and so its glyph order -- differs between runs: the first --check
    # of the merged face read two different files from one input.
    if os.environ.get("PYTHONHASHSEED") != "0":
        import subprocess
        return subprocess.call([sys.executable] + sys.argv, env=dict(os.environ, PYTHONHASHSEED="0"))
    if len(sys.argv) < 2:
        print(__doc__)
        return 2
    download_dir = sys.argv[1]
    os.makedirs(download_dir, exist_ok=True)
    files = made(download_dir)
    if "--check" in sys.argv[2:]:
        bad = []
        for name, data in files.items():
            path = os.path.join(HERE, name)
            if not os.path.exists(path) or open(path, "rb").read() != data:
                bad.append(name)
        print("test fonts:", "MISMATCH " + ", ".join(bad) if bad else "ok, %d files equal what the script makes" % len(files))
        return 1 if bad else 0
    for name, data in files.items():
        with open(os.path.join(HERE, name), "wb") as f:
            f.write(data)
        print("%-34s %9d bytes  sha256 %s" % (name, len(data), hashlib.sha256(data).hexdigest()[:16]))
    return 0


if __name__ == "__main__":
    sys.exit(main())
