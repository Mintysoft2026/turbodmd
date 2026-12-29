#!/usr/bin/env python3
"""Writes the licences file that goes with every firmware release, to standard output.

THIRD-PARTY.md, then the full licence texts, taken from the libraries installed for this very build
(arduino-cli's folders), the fonts' own licence files, and the GPL that TurboDMD itself is under.
Stops with an error if a library or its licence text is missing, so no release goes out without them.
"""
import glob
import os
import subprocess
import sys

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..")
FONTS = os.path.join(ROOT, "firmware", "TurboDMD", "assets", "fonts")
LIBRARIES = ["ESP32 HUB75 LED MATRIX PANEL DMA Display", "Adafruit GFX Library", "Adafruit BusIO", "ArduinoJson", "PubSubClient"]


def folder(key):
    return subprocess.run(["arduino-cli", "config", "get", key], capture_output=True, text=True, check=True).stdout.strip()


def library_folders():
    """{name in library.properties: folder}"""
    found = {}
    for p in glob.glob(os.path.join(folder("directories.user"), "libraries", "*", "library.properties")):
        for line in open(p, encoding="utf-8", errors="replace"):
            if line.startswith("name="):
                found[line[5:].strip()] = os.path.dirname(p)
    return found


def licence_in(where):
    names = [f for f in sorted(os.listdir(where)) if f.lower().startswith(("license", "licence", "copying"))]
    if not names:
        sys.exit("No licence text found in " + where)
    return "\n\n".join(open(os.path.join(where, f), encoding="utf-8", errors="replace").read().strip() for f in names)


def main():
    read = lambda *p: open(os.path.join(*p), encoding="utf-8").read().strip()
    libs = library_folders()
    parts = [("", read(ROOT, "THIRD-PARTY.md"))]
    for name in LIBRARIES:
        if name not in libs:
            sys.exit("Library not installed: " + name)
        parts.append((name, licence_in(libs[name])))
    core = glob.glob(os.path.join(folder("directories.data"), "packages", "esp32", "hardware", "esp32", "*"))
    if len(core) != 1:
        sys.exit("Expected one ESP32 core, found %d" % len(core))
    parts.append(("Arduino core for the ESP32", licence_in(core[0])))
    for f in sorted(glob.glob(os.path.join(FONTS, "OFL-*.txt"))):
        parts.append((os.path.basename(f), read(f)))
    parts.append(("TurboDMD itself. Copyright (C) 2026 Paul Rubens (Mfresh). GPL-3.0-or-later", read(ROOT, "LICENSE")))
    parts.append(("The TurboDMD names and logos", read(ROOT, "BRANDING.md")))
    print("\n\n".join(("=" * 78 + "\n" + t + "\n" + "=" * 78 + "\n\n" if t else "") + body for t, body in parts))


if __name__ == "__main__":
    main()
