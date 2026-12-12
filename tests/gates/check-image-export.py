#!/usr/bin/env python3
"""Stage 8 T12, guide case A-70 (`Stage8-SaveExport-Testing-Guide.md` section 5.14, section 3.7): the pictures the PRODUCT
exported, read back by a program that is not ours -- Pillow, whose PNG, JPEG, BMP and TIFF readers share no line with
`pdf/ops/ImageWriter` (its TIFF reader is libtiff's, its JPEG reader its own build of libjpeg-turbo).

`tests/render/tst_exportengine.cpp`'s hidden case `[A-70-files]` writes the files and `manifest.json` beside them: each
file, the page it must hold drawn WHOLE as raw RGB, its format, colour and resolution. Every file is held to:

  * its size, and its resolution read back equal to the one asked;
  * its colour: RGB as drawn; grey as (77 R + 150 G + 29 B + 128) >> 8 (`core::greyOf`); black and white as that grey
    at or above 128 -- one bit where the format holds one bit;
  * its pixels. An EXACT file -- the page fed whole to the encoder -- pixel for pixel, JPEG within a mean difference of
    3 (section 3.7). A PRODUCT file -- the page drawn in bands, as an export draws it (D8-20) -- to guide A-17's bars,
    because a band's clipped edges round a level or two from the whole page's: at most 1 pixel in 10,000 more than 8
    levels away; JPEG within a mean of 3 likewise; and black and white, where one level decides a pixel, at most 1 in
    1,000 pixels different.
  * the multi-page TIFF: its pages in order, each its own size, each to the product bar.
And no part file left beside them. Exit 0 when every file holds; 1 when one does not; 2 when Pillow or numpy is missing --
a missing judge is a failure, never a skip (tests/gates/CMakeLists.txt's rule since Stage 1's I-30).

    python tests/gates/check-image-export.py build/x64-release/export-readback
    python tests/gates/check-image-export.py --self-test     # six planted faults, each found, and a clean set passed
"""

import json
import pathlib
import sys

try:
    import numpy as np
    from PIL import Image
except ImportError as missing:   # pragma: no cover - the judge's own absence
    # The interpreter named, so a judge run by another Python than the one they were installed into says so (Stage 8 guide I-30).
    print("check-image-export: needs Pillow and numpy -- %s (in %s)" % (missing, sys.executable))
    sys.exit(2)


def grey_of(rgb):
    r = rgb[..., 0].astype(np.uint32)
    g = rgb[..., 1].astype(np.uint32)
    b = rgb[..., 2].astype(np.uint32)
    return ((r * 77 + g * 150 + b * 29 + 128) >> 8).astype(np.uint8)


def expected(reference, colour):
    if colour == "rgb":
        return reference
    grey = grey_of(reference)
    if colour == "grey":
        return grey
    return np.where(grey >= 128, 255, 0).astype(np.uint8)


def pixels(image, colour):
    if colour == "rgb":
        return np.asarray(image.convert("RGB"))
    return np.asarray(image.convert("L"))


def judge(got, want, colour, jpeg, kind):
    """(passes, what it measured)"""
    if got.shape != want.shape:
        return False, "shape %s, not %s" % (got.shape, want.shape)
    difference = np.abs(got.astype(np.int16) - want.astype(np.int16))
    if difference.ndim == 3:
        difference = difference.max(axis=2)
    count = difference.size
    mean = float(np.abs(got.astype(np.int16) - want.astype(np.int16)).mean())
    differing = int(np.count_nonzero(difference))
    over = int(np.count_nonzero(difference > 8))
    measured = (mean, differing, over, count)
    if jpeg:
        return mean <= 3.0, measured
    if kind == "exact":
        return differing == 0, measured
    if colour == "bw":
        return differing <= count // 1000, measured
    return over <= count // 10000, measured


def worded(measured):
    return "mean %.3f, %d differ, %d past 8 levels, of %d" % measured


def reference_of(folder, name, width, height):
    data = np.fromfile(str(folder / name), dtype=np.uint8)
    if data.size != width * height * 3:
        return None
    return data.reshape((height, width, 3))


def check(folder, quiet=False):
    """Every failure found in `folder`, which holds `manifest.json` and the files it names."""
    manifest = json.loads((folder / "manifest.json").read_text(encoding="utf-8"))
    failures = []
    worst = {}
    references = {}
    for entry in manifest["files"]:
        key = (entry["reference"], entry["width"], entry["height"])
        if key not in references:
            references[key] = reference_of(folder, *key)
        reference = references[key]
        name = entry["file"]
        if reference is None:
            failures.append("%s: its reference %s is not %d x %d" % (name, entry["reference"], entry["width"], entry["height"]))
            continue
        with Image.open(folder / name) as image:
            image.load()
            fmt = image.format
            mode = image.mode
            dpi = image.info.get("dpi")
            got = pixels(image, entry["colour"])
        want = expected(reference, entry["colour"])
        jpeg = entry["format"] == "jpeg"
        wanted_format = {"png": "PNG", "jpeg": "JPEG", "bmp": "BMP", "tiff": "TIFF"}[entry["format"]]
        if fmt != wanted_format:
            failures.append("%s: Pillow reads it as %s" % (name, fmt))
        if dpi is None or round(float(dpi[0])) != entry["dpi"] or round(float(dpi[1])) != entry["dpi"]:
            failures.append("%s: resolution %s, not %d" % (name, dpi, entry["dpi"]))
        if entry["colour"] == "bw" and not jpeg and mode != "1":
            failures.append("%s: black and white stored as mode %s, not one bit" % (name, mode))
        if entry["colour"] == "grey" and mode != "L":
            failures.append("%s: grey stored as mode %s" % (name, mode))
        passes, measured = judge(got, want, entry["colour"], jpeg, entry["kind"])
        if not passes:
            failures.append("%s: %s" % (name, worded(measured)))
        bucket = "%s %s %s" % (entry["kind"], entry["format"], entry["colour"])
        worst.setdefault(bucket, []).append((measured[0] if jpeg else measured[1] / measured[3], name, measured))
    multi = manifest["multiPage"]
    with Image.open(folder / multi["file"]) as image:
        frames = getattr(image, "n_frames", 1)
        if frames != len(multi["pages"]):
            failures.append("%s: %d pages, not %d" % (multi["file"], frames, len(multi["pages"])))
        for index, page in enumerate(multi["pages"][:frames]):
            image.seek(index)
            image.load()
            reference = reference_of(folder, page["reference"], page["width"], page["height"])
            if image.size != (page["width"], page["height"]):
                failures.append("%s page %d: %s, not %d x %d" % (multi["file"], index + 1, image.size, page["width"], page["height"]))
                continue
            dpi = image.info.get("dpi")
            if dpi is None or round(float(dpi[0])) != multi["dpi"]:
                failures.append("%s page %d: resolution %s" % (multi["file"], index + 1, dpi))
            passes, measured = judge(np.asarray(image.convert("RGB")), reference, "rgb", False, "product")
            if not quiet:
                print("%-24s page %d of %s: %s" % ("multi-page tiff rgb", index + 1, multi["file"], worded(measured)))
            if not passes:
                failures.append("%s page %d: %s" % (multi["file"], index + 1, worded(measured)))
    leftovers = sorted(p.name for p in folder.iterdir() if p.name.endswith(".rawpage-part"))
    if leftovers:
        failures.append("part files left: %s" % ", ".join(leftovers))
    if not quiet:
        for bucket in sorted(worst):
            _, name, measured = max(worst[bucket])
            print("%-24s %3d files; the worst, %s: %s" % (bucket, len(worst[bucket]), name, worded(measured)))
        print("check-image-export: %d files and a %d-page TIFF read back by Pillow %s; %d failed"
              % (len(manifest["files"]), len(multi["pages"]), Image.__version__, len(failures)))
        for failure in failures:
            print("  FAIL %s" % failure)
    return failures


# ------------------------------------------------------------------------------------------------------------------
# THE NEGATIVE CONTROL (convention 7): synthetic files Pillow writes, each with ONE fault the checker must find, beside
# the clean set it must pass. Run first by `render.export.readback`, so a checker that passes everything stops the run.
# ------------------------------------------------------------------------------------------------------------------
def self_test():
    import tempfile
    rng = np.random.default_rng(7)
    width, height = 64, 48
    # A page-like reference: white with a few dark strokes, smooth enough for JPEG at 90.
    reference = np.full((height, width, 3), 255, dtype=np.uint8)
    reference[10:14, 5:60] = (20, 40, 200)
    reference[30:33, 8:50] = (0, 0, 0)

    def build(folder, plant):
        reference.tofile(str(folder / "ref.rgb"))
        grey = grey_of(reference)
        files = []
        for fmt, suffix, pil in (("png", ".png", "PNG"), ("bmp", ".bmp", "BMP"), ("tiff", ".tif", "TIFF"), ("jpeg", ".jpg", "JPEG")):
            for colour in ("rgb", "grey", "bw"):
                name = "%s-%s%s" % (fmt, colour, suffix)
                if colour == "rgb":
                    image = Image.fromarray(reference.copy(), "RGB")
                elif colour == "grey":
                    image = Image.fromarray(grey.copy(), "L")
                else:
                    image = Image.fromarray(np.where(grey >= 128, 255, 0).astype(np.uint8), "L")
                    if fmt != "jpeg" and plant != "bwAsGrey":
                        image = image.convert("1")
                if plant == "pixel" and name == "png-rgb.png":
                    data = np.asarray(image).copy()
                    data[5, 5] = (data[5, 5].astype(np.int16) - 30).clip(0, 255)
                    image = Image.fromarray(data.astype(np.uint8), "RGB")
                if plant == "jpegNoise" and name == "jpeg-rgb.jpg":
                    noisy = (reference.astype(np.int16) + rng.integers(-40, 40, reference.shape)).clip(0, 255).astype(np.uint8)
                    image = Image.fromarray(noisy, "RGB")
                dpi = 151 if plant == "dpi" and name == "tiff-grey.tif" else 150
                options = {"dpi": (dpi, dpi)}
                if pil == "JPEG":
                    options["quality"] = 95
                image.save(str(folder / name), pil, **options)
                files.append({"file": name, "reference": "ref.rgb", "kind": "exact", "format": fmt, "colour": colour, "dpi": 150,
                              "width": width, "height": height})
        frames = [Image.fromarray(reference.copy(), "RGB") for _ in range(2 if plant == "pages" else 3)]
        frames[0].save(str(folder / "multi.tif"), "TIFF", save_all=True, append_images=frames[1:], dpi=(72, 72))
        pages = [{"reference": "ref.rgb", "width": width, "height": height}] * 3
        if plant == "part":
            (folder / "png-rgb.png.rawpage-part").write_bytes(b"x")
        (folder / "manifest.json").write_text(json.dumps({"files": files, "multiPage": {"file": "multi.tif", "dpi": 72, "pages": pages}}),
                                               encoding="utf-8")

    fired = 0
    plants = ("pixel", "dpi", "bwAsGrey", "jpegNoise", "pages", "part")
    with tempfile.TemporaryDirectory() as root:
        clean = pathlib.Path(root) / "clean"
        clean.mkdir()
        build(clean, None)
        found = check(clean, quiet=True)
        if found:
            print("check-image-export self-test: the CLEAN set fails -- %s" % found)
            return 1
        for plant in plants:
            folder = pathlib.Path(root) / plant
            folder.mkdir()
            build(folder, plant)
            found = check(folder, quiet=True)
            print("  %-10s %s" % (plant, "detected <- " + found[0] if found else "NOT DETECTED"))
            fired += 1 if found else 0
    print("check-image-export self-test: %d of %d controls fired, the clean set passed" % (fired, len(plants)))
    return 0 if fired == len(plants) else 1


def main():
    if len(sys.argv) == 2 and sys.argv[1] == "--self-test":
        return self_test()
    if len(sys.argv) != 2:
        print(__doc__)
        return 2
    return 1 if check(pathlib.Path(sys.argv[1])) else 0


if __name__ == "__main__":
    sys.exit(main())
