#!/usr/bin/env python3
"""Makes the files the firmware compiles in from the files people edit.

  firmware/TurboDMD/family.css            -> family_css.h   (the shared TurboDMD Family page style)
  firmware/TurboDMD/tabs.js              -> tabs_js.h      (changes tabs without loading the whole page; shared too)
  firmware/TurboDMD/assets/branding/logo-480x120.png  -> logo.h         (the logo at the top of every web page)
  firmware/TurboDMD/assets/branding/by-mintysoft-480.png -> logo.h      ("by MintySoft" on the splash screen of the web pages)
  firmware/TurboDMD/assets/branding/splash-128x32.png -> logo.h         (the logo on the LED panel at start-up)
  firmware/TurboDMD/assets/branding/mintysoft-128x32.png -> goodbye.h   (the MintySoft logo on the LED panel before Restart or Shut down)
  firmware/TurboDMD/assets/branding/icon-180.png      -> icons.h        (home-screen icon, iPhone)
  firmware/TurboDMD/assets/branding/icon-192.png      -> icons.h        (home-screen icon, Android)
  firmware/TurboDMD/assets/fonts/*.ttf       -> fonts.h        (the message fonts Arcade, Silkscreen and Terminal)
  firmware/TurboDMD/assets/fonts/Run-*.txt, Bold-*.txt -> fonts.h  (the clock fonts Run and Bold, 18 and 15)

Run it from the top of the repository after changing any of those files:

  python3 tools/make_assets.py          writes the .h files
  python3 tools/make_assets.py --check  exits 1 if a .h file is out of date (used by the tests)

Needs Python 3 with Pillow (pip install pillow).
"""
import gzip
import hashlib
import os
import re
import sys

from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))
SKETCH = os.path.join(HERE, "..", "firmware", "TurboDMD")


def c_bytes(data):
    rows = []
    for i in range(0, len(data), 24):
        rows.append("  " + ",".join(str(b) for b in data[i:i + 24]) + ",")
    return "\n".join(rows)


def packed(name, text):
    """Text stored compressed (gzip), as it is sent to the browser."""
    data = gzip.compress(text.encode("utf-8"), 9, mtime=0)
    return ("// gzip, %d bytes when unpacked\nconst unsigned int %s_LEN = %d;\nconst uint8_t %s[] PROGMEM = {\n%s\n};\n"
            % (len(text.encode("utf-8")), name, len(data), name, c_bytes(data)))


def unpacked(header):
    """The header with its compressed text unpacked: another gzip may pack the same text a little differently."""
    if "\n// gzip," not in header:
        return header
    top, _, body = header.partition("PROGMEM = {")
    top = re.sub(r"_LEN = \d+", "_LEN", top)
    try:
        return top + gzip.decompress(bytes(int(n) for n in re.findall(r"\d+", body))).decode("utf-8")
    except (OSError, ValueError, EOFError):
        return ""


def family_css_h():
    css = open(os.path.join(SKETCH, "family.css"), "rb").read()
    text = css.decode("utf-8")
    # comments are for people; the board doesn't need to store or send them
    small = re.sub(r"/\*.*?\*/\s*", "", text, flags=re.S)
    return ("// Made by tools/make_assets.py from family.css. Do not edit by hand.\n"
            "// SHA-256 of family.css: %s\n"
            "%s" % (hashlib.sha256(css).hexdigest(), packed("FAMILY_CSS", small)))


def tabs_js_h():
    js = open(os.path.join(SKETCH, "tabs.js"), "rb").read()
    small = re.sub(r"/\*.*?\*/\s*", "", js.decode("utf-8"), flags=re.S)
    return ("// Made by tools/make_assets.py from tabs.js. Do not edit by hand.\n"
            "%s" % packed("TABS_JS", "\n".join(ln.strip() for ln in small.splitlines() if ln.strip()) + "\n"))


def panel_picture(name):
    im = Image.open(os.path.join(SKETCH, "assets", "branding", name)).convert("RGB")
    assert im.size == (128, 32), "the panel logo must be exactly 128 x 32"
    # The panels have red and green LEDs only. One byte per pixel: red level in the high
    # four bits, green level in the low four bits (0-15 each). Blue is dropped.
    return bytes(((r + 8) // 17) << 4 | ((g + 8) // 17) for r, g, _b in zip(*[iter(im.tobytes())] * 3))


def goodbye_h():
    return ("// Made by tools/make_assets.py from assets/branding/mintysoft-128x32.png. Do not edit by hand.\n"
            "// The MintySoft logo. Copyright (C) 2026 Paul Rubens (Mfresh). NOT under the GPL: see BRANDING.md.\n"
            "// 128 x 32, row by row: red level << 4 | green level\n"
            "const uint8_t GOODBYE_PANEL[4096] PROGMEM = {\n%s\n};\n" % c_bytes(panel_picture("mintysoft-128x32.png")))


def logo_h():
    png = open(os.path.join(SKETCH, "assets", "branding", "logo-480x120.png"), "rb").read()
    by = open(os.path.join(SKETCH, "assets", "branding", "by-mintysoft-480.png"), "rb").read()
    splash = panel_picture("splash-128x32.png")
    return ("// Made by tools/make_assets.py from assets/branding/logo-480x120.png, assets/branding/by-mintysoft-480.png and assets/branding/splash-128x32.png.\n"
            "// Do not edit by hand.\n"
            "// The TurboDMD and MintySoft logos. Copyright (C) 2026 Paul Rubens (Mfresh). NOT under the GPL: see BRANDING.md.\n"
            "const unsigned int LOGO_PNG_LEN = %d;\n"
            "const uint8_t LOGO_PNG[] PROGMEM = {\n%s\n};\n"
            "const unsigned int BY_PNG_LEN = %d;\n"
            "const uint8_t BY_PNG[] PROGMEM = {\n%s\n};\n"
            "// 128 x 32, row by row: red level << 4 | green level\n"
            "const uint8_t LOGO_PANEL[4096] PROGMEM = {\n%s\n};\n" % (len(png), c_bytes(png), len(by), c_bytes(by), c_bytes(splash)))


def icons_h():
    out = "// Made by tools/make_assets.py from assets/branding/icon-180.png and assets/branding/icon-192.png.\n// Do not edit by hand.\n"
    out += "// The TurboDMD logo. Copyright (C) 2026 Paul Rubens (Mfresh). NOT under the GPL: see BRANDING.md.\n"
    for size in (180, 192):
        path = os.path.join(SKETCH, "assets", "branding", "icon-%d.png" % size)
        assert Image.open(path).size == (size, size), "icon-%d.png must be exactly %d x %d" % (size, size, size)
        png = open(path, "rb").read()
        out += ("const unsigned int ICON%d_PNG_LEN = %d;\nconst uint8_t ICON%d_PNG[] PROGMEM = {\n%s\n};\n"
                % (size, len(png), size, c_bytes(png)))
    return out


# ---- fonts for messages and the clock (2.3.0) ----
# The three open-licence fonts are drawn once here, at their natural sizes, into tables the board
# can copy lights from: Arcade (Press Start 2P, 8 high), Silkscreen (8 high) and Terminal (VT323,
# 16 and 24 high). The board doubles or trebles them for the larger sizes. The clock font Run 18
# comes ready-drawn in assets/fonts/Run-18.txt (digits, a colon, and small A, P and M).
MSG_FONTS = (("ARCADE", "PressStart2P-Regular.ttf", 8), ("SILK", "Silkscreen-Regular.ttf", 8),
             ("TERM16", "VT323-Regular.ttf", 16), ("TERM24", "VT323-Regular.ttf", 24))


def font_table(name, ttf, px):
    from PIL import ImageDraw, ImageFont
    font = ImageFont.truetype(os.path.join(SKETCH, "assets", "fonts", ttf), px)
    box = font.getbbox("Ag")
    top, line_h = box[1], box[3] - box[1]
    widths, rows = [], []
    for code in range(32, 127):
        ch = chr(code)
        w = int(font.getlength(ch))
        assert 0 < w <= 16, "%s: character %r is %d wide" % (name, ch, w)
        im = Image.new("L", (w, line_h), 0)
        d = ImageDraw.Draw(im)
        d.fontmode = "1"
        d.text((0, -top), ch, font=font, fill=255)
        px_ = im.load()
        widths.append(w)
        for y in range(line_h):
            rows.append(sum(1 << (15 - x) for x in range(w) if px_[x, y]))
    out = "const uint8_t F_%s_W[95] PROGMEM = {%s};\n" % (name, ",".join(str(w) for w in widths))
    out += "const uint16_t F_%s_R[%d] PROGMEM = {\n" % (name, len(rows))
    for i in range(0, len(rows), line_h):
        out += "  " + ",".join(str(r) for r in rows[i:i + line_h]) + ",\n"
    out += "};\nconst MFont F_%s = {%d, F_%s_W, F_%s_R};\n" % (name, line_h, name, name)
    return out


def read_clock_font(path):
    """{character: rows of '#' and '.'} from a CHAR ... SIZE ... file."""
    glyphs, cur = {}, None
    for line in open(path).read().splitlines():
        line = line.strip()
        if line.startswith("CHAR "):
            cur = glyphs.setdefault(line.split()[1], [])
        elif not line:
            cur = None
        elif cur is not None:
            assert set(line) <= set("#."), "odd line in %s: %r" % (path, line)
            cur.append(line)
    return glyphs


# The clock fonts Run and Bold, each 18 and 15 lights high (2.5.0; before that only Run 18).
CLOCK_FONTS = (("RUN18", "Run-18.txt", 18), ("RUN15", "Run-15.txt", 15), ("BOLD18", "Bold-18.txt", 18), ("BOLD15", "Bold-15.txt", 15))


def clock_table(name, file, height):
    g = read_clock_font(os.path.join(SKETCH, "assets", "fonts", file))
    order = "0123456789:APM"
    nice = name[:-2].capitalize() + " " + name[-2:]
    out = "// %s, in the order %s. Rows from the top, the left light in bit 31; A, P and M sit on the bottom line.\n" % (nice, order)
    widths, rows = [], []
    for ch in order:
        r = g[ch]
        w = len(r[0])
        assert all(len(x) == w for x in r) and w <= 32 and len(r) <= height, "%s: character %s" % (file, ch)
        r = ["." * w] * (height - len(r)) + r
        widths.append(w)
        rows.append([sum(1 << (31 - x) for x in range(w) if line[x] == "#") for line in r])
    out += "const uint8_t %s_W[14] PROGMEM = {%s};\n" % (name, ",".join(str(w) for w in widths))
    out += "const uint32_t %s_R[14][%d] PROGMEM = {\n" % (name, height)
    for r in rows:
        out += "  {" + ",".join("0x%08X" % v for v in r) + "},\n"
    return out + "};\n"


def clock_tables():
    out = "".join(clock_table(*f) for f in CLOCK_FONTS)
    out += ("// The four of them for the Clock page: Run 18, Run 15, Bold 18, Bold 15.\n"
            "struct CFont { uint8_t h; const uint8_t* w; const uint32_t* rows; };\n"
            "const CFont CLOCK_FONTS[4] = {%s};\n" % ", ".join("{%d, %s_W, &%s_R[0][0]}" % (h, n, n) for n, _f, h in CLOCK_FONTS))
    return out


def fonts_h():
    out = ("// Made by tools/make_assets.py from the fonts in assets/fonts. Do not edit by hand.\n"
           "// Press Start 2P, Silkscreen and VT323 are under the SIL Open Font License (assets/fonts/OFL-*.txt).\n"
           "// One table per font: the width of each character from space (32) to ~ (126), then its rows from\n"
           "// the top, the left light in bit 15.\n"
           "struct MFont { uint8_t h; const uint8_t* w; const uint16_t* rows; };\n")
    for name, ttf, px in MSG_FONTS:
        out += font_table(name, ttf, px)
    return out + clock_tables()


# family.css and tabs.js are shared with TurboDMD Colour and must be the same files, byte for byte, in both
# repositories. When one changes, change it in both and put the new SHA-256 here and in
# turbodmd-colour/tests/test_family.py.
FAMILY_CSS_SHA256 = "b250499371a98084d8f50094bfa00ea5251c17000ae810b593f6ee5446521e9d"

TABS_JS_SHA256 = "a779c9e998d3ece4c5cb78486d4a03bc0fb3f939f947f6f8ed2f7355bf4d5ac7"


def main():
    check = "--check" in sys.argv
    bad = 0
    import hashlib
    for name, sha in (("family.css", FAMILY_CSS_SHA256), ("tabs.js", TABS_JS_SHA256)):
        got = hashlib.sha256(open(os.path.join(SKETCH, name), "rb").read()).hexdigest()
        if got != sha:
            print("%s: NOT the shared family file (SHA-256 %s)" % (name, got))
            bad = 1
        else:
            print("%s: same as the shared family file" % name)
    for name, make in (("family_css.h", family_css_h), ("tabs_js.h", tabs_js_h), ("logo.h", logo_h), ("goodbye.h", goodbye_h), ("icons.h", icons_h), ("fonts.h", fonts_h)):
        path = os.path.join(SKETCH, name)
        want = make()
        have = open(path).read() if os.path.exists(path) else ""
        if have == want or unpacked(have) == unpacked(want):
            print(name + ": up to date")
        elif check:
            print(name + ": OUT OF DATE, run python3 tools/make_assets.py")
            bad = 1
        else:
            open(path, "w").write(want)
            print(name + ": written")
    sys.exit(bad)


if __name__ == "__main__":
    main()
