#!/usr/bin/env python3
"""ICC profiles the corpus may embed: an sRGB display profile and a grey printer profile. Stage 8 T1.

WHY. PDF/A needs an output intent with an ICC profile in it, and every profile lying about on a machine
is somebody's copyright (`Stage8-SaveExport-Plan.md` D8-34, D2-11). An sRGB profile is three chromatic
primaries, a white point and a curve -- published numbers -- so it is written here, and Stage 8 embeds
the same construction in a person's file.

WHAT THEY ARE. Version 2.1 profiles, the newest PDF/A-1 admits. `srgb()` is a three-component
matrix/TRC display profile (class `mntr`, RGB, PCS XYZ) whose D50-adapted primaries are those of the
sRGB specification's ICC form and whose curve is IEC 61966-2-1's, sampled at 1024 points. `grey()` is a
monochrome OUTPUT profile (class `prtr`, GRAY) of gamma 2.2: `conform/good-x4.pdf`'s printing
condition, because PDF/X asks for an output profile and a CMYK one is tables of measured ink.

DETERMINISM. The curve is `((x + 0.055) / 1.055) ** 2.4`, and `pow` is a libm's. The exponent is 12/5,
so each sample is found in integers -- the largest v with v**5 no more than the twelfth power says --
and no floating point is involved.
"""

D50 = (0xF6D6, 0x10000, 0xD32D)          # 0.9642, 1.0, 0.8249 as s15Fixed16
CURVE_POINTS = 1024


def _s15(value):
    """A decimal string as s15Fixed16, rounded half up in integers."""
    negative = value.startswith("-")
    whole, _, fraction = value.lstrip("-").partition(".")
    scaled = int(whole + fraction) * 65536 * 2
    unit = 10 ** len(fraction)
    out = (scaled + unit) // (2 * unit)
    return -out if negative else out


def _xyz(*values):
    return b"XYZ \x00\x00\x00\x00" + b"".join((v & 0xFFFFFFFF).to_bytes(4, "big") for v in values)


def _text(text):
    return b"text\x00\x00\x00\x00" + text.encode("ascii") + b"\x00"


def _description(text):
    """textDescriptionType, version 2's: the ASCII form, then empty Unicode and ScriptCode forms."""
    ascii_form = text.encode("ascii") + b"\x00"
    return (b"desc\x00\x00\x00\x00" + len(ascii_form).to_bytes(4, "big") + ascii_form
            + bytes(4) + bytes(4) + bytes(2) + bytes(1) + bytes(67))


def _srgb_sample(index):
    """65535 times the linear value of code index / (CURVE_POINTS - 1), rounded, in integers."""
    top = CURVE_POINTS - 1
    if index * 100000 <= 4045 * top:                      # the linear segment: x / 12.92
        return (2 * 65535 * index * 100 + 1292 * top) // (2 * 1292 * top)
    # ((x + 0.055) / 1.055) ** (12/5) = (p / q) ** (12/5) with p = 1000 * index + 55 * top.
    p = 1000 * index + 55 * top
    q = 1055 * top
    target = (2 * 65535) ** 5 * p ** 12                   # compare (2v) ** 5 * q ** 12 against this
    low, high = 0, 2 * 65535
    while low < high:
        middle = (low + high + 1) // 2
        if middle ** 5 * q ** 12 <= target:
            low = middle
        else:
            high = middle - 1
    return (low + 1) // 2


def _curve(samples):
    return (b"curv\x00\x00\x00\x00" + len(samples).to_bytes(4, "big")
            + b"".join(v.to_bytes(2, "big") for v in samples))


def _profile(device_class, colour_space, tags):
    """Header, tag table, tag data. A tag whose data an earlier one wrote shares its offset."""
    table = len(tags).to_bytes(4, "big")
    at = 128 + 4 + 12 * len(tags)
    data = b""
    placed = {}
    for signature, body in tags:
        if body not in placed:
            placed[body] = (at + len(data), len(body))
            data += body + bytes(-len(body) % 4)
        offset, size = placed[body]
        table += signature + offset.to_bytes(4, "big") + size.to_bytes(4, "big")
    size = at + len(data)
    header = (size.to_bytes(4, "big") + bytes(4) + b"\x02\x10\x00\x00" + device_class + colour_space
              + b"XYZ "
              + b"".join(v.to_bytes(2, "big") for v in (2026, 8, 31, 0, 0, 0))   # the corpus's fixed instant
              + b"acsp" + bytes(4) + bytes(4) + bytes(4) + bytes(4) + bytes(8) + bytes(4)
              + b"".join(v.to_bytes(4, "big") for v in D50) + bytes(4) + bytes(44))
    assert len(header) == 128
    return header + table + data


def srgb():
    """The sRGB display profile."""
    curve = _curve([_srgb_sample(index) for index in range(CURVE_POINTS)])
    return _profile(b"mntr", b"RGB ", [
        (b"desc", _description("RawPage sRGB")), (b"cprt", _text("Public domain")),
        (b"wtpt", _xyz(*D50)),
        (b"rXYZ", _xyz(_s15("0.4360747"), _s15("0.2225045"), _s15("0.0139322"))),
        (b"gXYZ", _xyz(_s15("0.3850649"), _s15("0.7168786"), _s15("0.0971045"))),
        (b"bXYZ", _xyz(_s15("0.1430804"), _s15("0.0606169"), _s15("0.7141733"))),
        (b"rTRC", curve), (b"gTRC", curve), (b"bTRC", curve)])


def grey():
    """A monochrome output profile, gamma 2.2."""
    return _profile(b"prtr", b"GRAY", [
        (b"desc", _description("RawPage corpus grey print")), (b"cprt", _text("Public domain")),
        (b"wtpt", _xyz(*D50)),
        (b"kTRC", b"curv\x00\x00\x00\x00" + (1).to_bytes(4, "big") + (0x0233).to_bytes(2, "big"))])


def selfcheck(profile, mode):
    """Open the profile with Pillow's LittleCMS when it is there, and for sRGB convert a grey ramp
    through it to LittleCMS's own sRGB: a profile that says what it means changes nothing."""
    try:
        from io import BytesIO

        from PIL import Image, ImageCms
    except ImportError:
        return "icc self-check SKIPPED (Pillow's ImageCms not importable)"
    opened = ImageCms.getOpenProfile(BytesIO(profile))
    if mode == "L":
        return "icc self-check ok (LittleCMS opened %r)" % ImageCms.getProfileDescription(opened).strip()
    ramp = Image.frombytes("RGB", (256, 3), bytes(
        value for row in range(3) for x in range(256)
        for value in ((x, x, x) if row == 0 else (x, 255 - x, 128) if row == 1 else (255, x, 0))))
    converted = ImageCms.profileToProfile(ramp, opened, ImageCms.createProfile("sRGB"))
    worst = max(abs(a - b) for a, b in zip(ramp.tobytes(), converted.tobytes()))
    if worst > 1:
        raise AssertionError("converting through the profile moved a sample by %d" % worst)
    return "icc self-check ok (through LittleCMS to its sRGB: worst sample off by %d)" % worst


if __name__ == "__main__":
    for maker, mode in ((srgb, "RGB"), (grey, "L")):
        data = maker()
        assert data == maker()
        print("%-5s %5d bytes; %s" % (maker.__name__, len(data), selfcheck(data, mode)))
