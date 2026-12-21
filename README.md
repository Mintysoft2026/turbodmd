# TurboDMD

*by [Mintysoft.co.uk](https://mintysoft.co.uk)*

Firmware for the **TurboDMD**: an ESP32 that drives two 64×32 red/green HUB08 LED panels
as a clock, a message board (also in the style of a Vestaboard) and an animation player.

## Install

**First time (USB):** open the web installer at
**https://mintysoft2026.github.io/turbodmd/** in Chrome or Edge, plug in the ESP32 and click **Install**.
No Arduino software needed.

**Updates (Wi-Fi):** open `http://turbodmd.local`, sign in and press **Check for updates**.
Or download `turbodmd-vX.Y-update.bin` from the [latest release](https://github.com/Mintysoft2026/turbodmd/releases/latest)
and upload it at `http://turbodmd.local/update` (the emergency address: no page links to it).

## Which file is which

Each [release](https://github.com/Mintysoft2026/turbodmd/releases) has:

| File | Use it for |
|---|---|
| `turbodmd-vX.Y-full.bin` | First install over USB at address `0x0` (bootloader, partitions and app in one file). Erases settings. |
| `turbodmd-vX.Y-update.bin` | Wi-Fi update through `http://turbodmd.local/update` or **Check for updates**. |
| `turbodmd-vX.Y-bootloader.bin`, `-partitions.bin`, `-boot_app0.bin` | The separate parts for esptool: 0x1000, 0x8000, 0xe000, with the update file at 0x10000. Keeps Wi-Fi and settings. |
| `SHA256SUMS.txt` | Checksums of both files. |

## For the maintainer: making a release

1. Change `FW_VERSION` in `firmware/TurboDMD/TurboDMD.ino` (for example `"2.0.1"`). TurboDMD and TurboDMD Colour share
   the first two numbers; the third is each product's own.
2. Add `release-notes/v2.0.1.md` with a short bullet list of what changed.
3. If the logo, `family.css` or a font in `assets/fonts` changed, run `python3 tools/make_assets.py`.
4. Push to `main`. GitHub Actions runs the PC tests, builds the firmware, creates release **v2.0.1** with the `.bin` files,
   and updates the installer page and `latest.json`. Every board then sees the update.
5. A release installs by itself (overnight) **30 days after it comes out, or as soon as its number is added to
   `release-notes/confirmed.txt`**, whichever comes first, unless the owner turned automatic updates off.
   From 2.7.0 a board looks for updates every hour. A number listed in `release-notes/urgent.txt` installs on every
   board within the hour, at any time of day, once (never while it is also in `hold.txt`). Boards also send their board
   ID, product and version once a day to the address in `release-notes/checkin-url.txt` (the service itself is in the
   turbodmd-colour repository, `service/checkin/`).
6. A number listed in `release-notes/hold.txt` never installs by itself, whatever else is set. People can still install it
   by hand, and **Switch back** goes to the previous version. Until the first TurboDMD has been built and tried, every
   release goes in `hold.txt`.

The update file the TurboDMDs read is https://mintysoft2026.github.io/turbodmd/latest.json:

```json
{ "product": "turbodmd", "version": "2.0.1", "date": "2027-01-20", "notes": "…",
  "bin": "https://mintysoft2026.github.io/turbodmd/firmware/turbodmd-ota.bin",
  "md5": "…", "sha256": "…", "auto_install_after": "2027-02-19",
  "release_url": "https://github.com/Mintysoft2026/turbodmd/releases/tag/v2.0.1" }
```

A board refuses a file whose `product` is not `turbodmd`, or whose SHA-256 does not match.

The build refuses to publish firmware with a real Wi-Fi password in it. Wi-Fi is set up on the device.

## Building it yourself

The PC tests are in `firmware/test` (see the workflow file for the two commands that build and run them).

See [firmware/TurboDMD/README.md](firmware/TurboDMD/README.md) for wiring, libraries and Arduino IDE settings.
The animations come from your own Run-DMD SD card and are not included here.
