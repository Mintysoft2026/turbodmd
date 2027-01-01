# TurboDMD: build and setup guide

> **Building it? Use the beginner PDF instead:** the TurboDMD Build Guide PDF. It has the stripboard layout, the track cuts, and the parts actually used (3 × 74AHCT125, a 16-pin box header on the small dotted board that comes with the sockets, and jumper wires to the ESP32). This README is the technical reference.

The TurboDMD replaces the Run-DMD controller with an ESP32. It drives your two red/green HUB08 panels and gives you:
- a **Vestaboard Note** (from 2.6.0 sent from the board's own Send a message page, no longer by Mintyserver), built to the shared spec *"Mintyboard display spec: one Vestaboard Note contract for all boards"* (12 Dec 2026), with `vesta_emu.py` (RPI2DMD) as the reference: 3 rows × 15 tiles, the same character codes, and the same layout and red/green colours,
- a **clock** (internet time, switches between GMT and BST automatically) as its normal display,
- the **original Run-DMD animations** from a microSD card, played at random while the clock is showing, or on request.

When a message arrives the TurboDMD switches to the Note at once and holds it for **10 minutes** (settable, 0 = always show the Note). Each new message restarts the timer. Then it goes back to the clock. After a reboot it starts on the clock with a blank last message.

The Run-DMD board isn't modified. Unplug its ribbon and power leads and keep it, so you can put it back at any time.

## 1. Parts

| Part | Notes |
|---|---|
| ESP32 DevKit (ESP32-WROOM-32, 30 or 38 pin) | Paul already has ESP32-DevKitC V1 boards. Wire by the GPIO ("IO") numbers printed beside the pins. "ESP32 Dev Module" in the Arduino IDE |
| 3 × 74AHCT125 (DIP-14) + 3 × 14-pin IC sockets | These raise the ESP32's 3.3 V signals to 5 V for the panels. (74HCT245 also works but needs different wiring from the tables below) |
| 1 × 16-pin (2×8) shrouded box header, 2.54 mm | Your existing ribbon plugs into this |
| microSD card module (SPI, with 5 V regulator) | The common blue "Micro SD Card Adapter" module |
| microSD card, 1 GB or more | Either a copy of the Run-DMD card, or a TurboDMD card (about 100 MB of animations) |
| Stripboard, hook-up wire, 2-way screw terminal, DC socket (5.5/2.5 mm, centre positive) | |
| Your existing 5 V power supply | Paul's is 5 V 10 A, centre positive: plenty. The Run-DMD manual gives its plug as 5.5/2.5 mm, so match the DC socket to that |

## 2. The panel connector (HUB08)

Pin 1 is next to the ▲ mark, where the red stripe of the ribbon goes. This is the standard HUB08 pinout, confirmed on Paul's panels with a meter (13 Dec 2026): pins 1, 3, 5, 13 and 15 (the row nearest the ▲) are ground. Guide versions before 13 Dec 2026 had the two columns swapped.

| Pin | Signal | Pin | Signal |
|---|---|---|---|
| 1 | GND | 2 | A |
| 3 | GND | 4 | B |
| 5 | GND | 6 | C |
| 7 | OE | 8 | D |
| 9 | R1 | 10 | G1 |
| 11 | R2 | 12 | G2 |
| 13 | GND | 14 | LAT |
| 15 | GND | 16 | CLK |

Fit the box header on the stripboard the same way round as on the Run-DMD board, so the ribbon goes in with the red stripe on pin 1.

## 3. Wiring

Each 74AHCT125 has 4 buffers. Buffer *n* has an input *nA*, an output *nY* and an enable pin *nOE*, which must go to GND for the buffer to work.

74AHCT125 pins (notch at the top, pin 1 top-left, counting down the left side then up the right):

| Pin | Use | Pin | Use |
|---|---|---|---|
| 1 | 1OE → GND | 14 | VCC → 5 V |
| 2 | 1A (input) | 13 | 4OE → GND |
| 3 | 1Y (output) | 12 | 4A (input) |
| 4 | 2OE → GND | 11 | 4Y (output) |
| 5 | 2A (input) | 10 | 3OE → GND |
| 6 | 2Y (output) | 9 | 3A (input) |
| 7 | GND | 8 | 3Y (output) |

**On all 3 chips:** pin 14 to 5 V; pins 7, 1, 4, 10 and 13 to GND.

| ESP32 GPIO | Chip | Input pin → output pin | Box header pin |
|---|---|---|---|
| 25 (G1) | 1 | 2 → 3 | 10 |
| 26 (R1) | 1 | 5 → 6 | 9 |
| 27 (G2) | 1 | 9 → 8 | 12 |
| 14 (R2) | 1 | 12 → 11 | 11 |
| 16 (CLK) | 2 | 2 → 3 | 16 |
| 4 (LAT) | 2 | 5 → 6 | 14 |
| 15 (D) | 2 | 9 → 8 | 8 |
| 32 (A) | 2 | 12 → 11 | 2 |
| 33 (B) | 3 | 2 → 3 | 4 |
| 21 (C) | 3 | 5 → 6 | 6 |
| 22 (OE) | 3 | 9 → 8 | 7 |
| (unused) | 3 | 12 → GND, leave 11 unconnected | |

Connect box header pin 15 to GND (pins 1, 3, 5, 13 and 15 are joined to ground inside the panel).

**microSD module:** VCC to 5 V, GND to GND, SCK to GPIO 18, MISO to GPIO 19, MOSI to GPIO 23, CS to GPIO 13.

**Power:** PSU into the DC socket, which feeds the screw terminal. From the terminal:
- the panels' red/black power leads (move them from the Run-DMD's terminal),
- the ESP32 **VIN/5V** pin,
- 5 V and GND for the three chips and the SD module.

All grounds must be joined. GPIO 2 and 12 are left unconnected. The display driver needs them, but they carry nothing useful.

## 4. The microSD card

From v1.2.4 the board plays two kinds of card. It works out which one is in the slot when it starts:

- **An original Run-DMD card, used as it is.** The firmware reads the Run-DMD's own layout directly and never writes to the card, so it still works in the old Run-DMD board. The Run-DMD uses a full-size SD card, so copy it onto a microSD first (below).
- **A TurboDMD card**: a FAT32 microSD with a folder `anim` holding `names.txt` and one `.rda` file per animation. Write the ready-made image `turbodmd/sd-card/TurboDMD-anim-card-B237-512MB.zip` (2,379 animations, B237) to any microSD of 512 MB or more. Or unzip `runboard-sd-card-anim-B237.zip` to the root of a FAT32 microSD. From 2.23.1 a file `wifi.txt` beside `anim` gives the board its Wi-Fi network: one line `name=MyNetwork`, one line `password=MyPassword`. The TurboDMD card maker, a Windows program, makes the whole card. The board uses the details once, until the file changes, and never writes to the card. Anybody who reads the card can read the password.

**Copying a full-size Run-DMD card to a microSD** (Windows, free Win32 Disk Imager):
1. Put the Run-DMD card in the PC's card reader. In Win32 Disk Imager, type a file name such as `C:\RunDMD-card.img`, pick the card's drive letter, and press **Read**. This only reads the card.
2. Swap in a microSD that is **the same size or bigger** than the Run-DMD card (check the size printed on it). Pick the microSD's drive letter (check it carefully: everything on that drive is replaced) and press **Write**.
3. Windows may say the microSD needs formatting. Press **Cancel**: the card is fine, Windows just can't read the Run-DMD layout.
4. Put the microSD in the TurboDMD. The settings page shows "SD: Run-DMD card B237, 2379 animations" (or your card's version).

**Restoring a corrupted TurboDMD card**: unzip `TurboDMD-anim-card-B237-512MB.zip`, then write the `.img` to the microSD with Win32 Disk Imager (**Write**), Rufus or balenaEtcher. The same Cancel note applies if Windows asks to format.

## 5. Install the firmware

**From version 1.2 the firmware needs the bigger app slot** ("Minimal SPIFFS" partition scheme, 1.9 MB app with over-the-air updates). A board on 1.1 or earlier must be installed once by USB. After that, updates come over Wi-Fi.

### Ready-made files (no Arduino needed)
Every release has two files:
- `turbodmd-vX.Y-update.bin`: the over-the-air update. Use it with **Updates > Check for updates**, or upload it at `http://turbodmd.local/update`.
- `turbodmd-vX.Y-full.bin`: a complete image for a brand-new ESP32. Flash it at address 0x0 with the browser installer. **It wipes the saved settings.**

### Building it yourself (Arduino IDE)
1. Board package **esp32 by Espressif** (built and tested with 3.0.7). Libraries from the Library Manager: **ESP32 HUB75 LED MATRIX PANEL DMA Display** (mrcodetastic), **Adafruit GFX Library**, **ArduinoJson** (Benoit Blanchon, v7) and **PubSubClient** (Nick O'Leary).
2. Keep `roots.h` in the same folder as `TurboDMD.ino`.
3. Tools: Board **ESP32 Dev Module**, **Partition Scheme: Minimal SPIFFS (1.9MB APP with OTA/190KB SPIFFS)**, then pick the port and press **Upload**. A USB upload keeps the saved settings and Wi-Fi.
4. With arduino-cli the board is `esp32:esp32:esp32:PartitionScheme=min_spiffs`.

### First start
- If it already knows a Wi-Fi network (from older firmware or an earlier setup), it joins it and shows its version, IP address and turbodmd.local for 10 seconds.
- Otherwise the panel shows what to do, one step at a time: open the Wi-Fi settings on your phone, join the network **TurboDMD-Setup**, and pick your home Wi-Fi network on the page that opens (or go to http://192.168.4.1). Once the board has joined, the panel says CONNECTED and shows the address to open. On the setup page, choose your Wi-Fi, type its password, and set an admin password (the username is **admin**, and the password starts as `turbodmd`, and Home shows a warning until you change it).
- The browser installer can also set the Wi-Fi straight after flashing (Improv Wi-Fi).
- To change Wi-Fi later, go to **Settings > Wi-Fi settings > Network > Open the setup hotspot**, or hold the ESP32's **BOOT** button for 5 seconds. That forgets the Wi-Fi and opens the hotspot.
- If the saved Wi-Fi is missing for 3 minutes, the hotspot opens as well, and it closes again once the Wi-Fi is back.

## Version

The firmware version is in `FW_VERSION` near the top of `TurboDMD.ino` and goes up with every release. It shows on the start-up screen and the web pages.

- **1.1**: Colour test button. Colour modes (one colour, Fire, Red to amber to green) with quick picks. 10-second start-up screen.
- **1.2**: Pinball scorekeeper with high scores. Timers. Live info (weather, news, football, trains, countdown). Home Assistant. Wi-Fi setup hotspot. Check for updates, automatic updates after 30 days, and going back to an earlier version. Needs the Minimal SPIFFS partition scheme.
- **1.2.1**: Diagnostics page: problems list, guided panel wire tests, event log, and a report you can download or email (with a board ID).
- **1.2.2**: Live info, the scoreboard, timers and message letters follow the clock colour by default. On the Features page you can pick *Same as the clock*, *Mixed* or *Red only*, and tick or untick *Message letters in the clock colour*. Warnings (late trains, the last 10 seconds of a timer) stay red.
- **1.2.3**: Brightness schedule on the Display page. Up to 6 periods, each with a start time, an end time, a brightness % and which days (every day, Mon-Fri or Sat-Sun). 0% switches the panels off, like the Run-DMD's dark time. Periods can cross midnight. Messages and Home Assistant wake a dark screen to 40% for a minute, and timers, games and tests stay visible. There's also a Home Assistant switch for the schedule.
- **1.2.4**: Plays an original Run-DMD card directly (copied onto a microSD), read-only, as well as TurboDMD `anim` cards. The board detects which kind is in the slot at start-up. The Home page and Diagnostics show the card type and version, and Diagnostics warns if a card has no animations. The update address moves to `mintysoft2026.github.io/turbodmd` (boards on the old `/runboard/` address are switched automatically).
- **2.0.0**: The first "Family" release, shared with TurboDMD Colour: the same menu (Home, Display, Features, Files, Wi-Fi, Updates, Diagnostics, Info), wording and look. The board is called TurboDMD everywhere (it was Runboard): `turbodmd.local`, the `TurboDMD-Setup` hotspot and `TD-` board IDs. The pinball scorekeeper is removed. Its own sign-in page with a Show button and *Keep me signed in*. Brightness in percent. A Files page that lists the card (read-only). Time zone and network name settings. The TurboDMD logo at start-up. Updates are checked with SHA-256 and must be for TurboDMD. Versions before 2.0.0 were published as "Runboard".
- **2.1.0**: Data feed: readings sent over MQTT by Mintyserver or a Home Assistant automation are shown as a live info screen, in green, amber or red, with bars, and dimmer when out of date. A progress bar on the Updates page while a new version installs, which follows the board through its restart. Home-screen icons for iPhone and Android phones. Not yet tried on a real board.
- **2.2.0**: The Features page became the **Feeds** pages: a short menu where every page fits one phone screen. Each built-in feed has a cog for its settings and an ON/OFF button (green ON, red OFF, grey OFF until it is set up). Readings sent by Mintyserver or Home Assistant are switched on and off by group and one by one. Every switched-on feed is shown each time the feeds are due. Each built-in feed has a shortest gap and a daily allowance for its requests that no setting can get round (trains are asked every 10 minutes). Timers were removed. A small red clock can stay at the top right while feeds and animations show (*Feeds setup*: Always show clock, Clock size).
- **2.3.0**: A splash screen when the web app opens, and a new **Settings** tab for its options, the panel tests and the system buttons. **Home** is a bright picture of the panel and two rows. **Send a message** has four fonts (Classic, Arcade, Silkscreen, Terminal), three sizes and four colours, shows the message before it is sent, scrolls a message that does not fit, and can schedule up to five messages. The clock is drawn in **Run 18** and the date is gone. The readings pages show 24 squares, one for each reading switched on; the board lists up to 48 readings.
- **2.8.0**: Two tabs, **Home** and **Settings**, with every other page a row on one of them. The Display order is the only switch for animations. Diagnostics and Wi-Fi settings are short pages. The panel shows the Wi-Fi set-up one step at a time and then the address to open. Not yet tried on a real board.
- **2.9.0**: Four tabs at the bottom of the screen: **Home**, **Settings**, **Firmware update** and **About**. Clock setup and Board setup moved to Settings, with the dark period on the Board setup page. The clock has no switch of its own: the Display order, now up to eight steps, decides. One button on Home shows what's playing on Spotify. Revert moved to `/revert`. Not yet tried on a real board.
- **2.9.1**: A tab or a row changes only the content of the page (`tabs.js`, shared with TurboDMD Colour), the phone keeps the logo, style and script until the next version, and the logo's space is there from the start. The "on trial" message is gone; the check behind it is not. Not yet tried on a real board.
- **2.11.0**: The first five changes of the usability review. The first built-in feed that is switched on, and Mintyserver, get a step in the Display order; Schedule has a button; Home says when the panel is paused, dark or not answering; the way back is easier to hit; unsaved changes are asked about (`tabs.js`) and the last bin can be undone. Not yet tried on a real board.
- **2.12.0**: Five more changes of the usability review. Larger controls in the Display order (up to five steps), "Saved" after Save (`tabs.js`), errors in plain words, one kind of Save button, and an icon of its own for each row. Not yet tried on a real board.
- **2.13.0**: The rest of the usability review, except phone sizes and four smaller points. Recent messages, a message for an exact time, the weather's place by town or postcode, Previous and Next on every long list with what is on first, a clearer grey OFF that a scrolling finger can't press, choices kept without a Save on three pages, and a **Board password** page apart from Wi-Fi settings. Not yet tried on a real board.
- **2.14.0**: Speed. The style, the script and the pictures are stored smaller (35 KB less), the preview is sent only when it has changed, and Save and Send are sent behind the scenes: the button dims at once and until the board has answered (`tabs.js`). Not yet tried on a real board.
- **2.15.0**: **Save** is on every page that has choices, also Board setup, Mini clock setup and Splash screen: grey while there is nothing to save, coloured once something differs, and the page stays where it is afterwards (`tabs.js`). ON/OFF buttons still count at once. "by MintySoft" on the splash screen (`assets/branding/by-mintysoft-480.png`), "Repeat" on Display order, an i that explains the mini clock, and the Recent messages of 2.13.0 are gone. Not yet tried on real hardware.
- **2.16.0**: The licence (GPL-3.0 or later), rules for the names and logos (`BRANDING.md`), and credits for other people's work (`THIRD-PARTY.md`). The logos moved to `assets/branding`. Reports by email go to support@mintysoft.co.uk (it was .com). A new About page. Not yet tried on real hardware.

## The web pages (http://turbodmd.local)
Every page has the same four tabs at the bottom, **Home**, **Settings**, **Firmware update** and **About**, and fits one phone screen. The first page opened always shows the logo and the version for three seconds (the splash screen). The footer shows the version and the board ID.

- **Signing in**: the board has its own sign-in page. The user name is **admin**. **Show** lets you see what you type, and a wrong board password says so. With *Keep me signed in on this device* ticked, that phone or computer is remembered for a year (up to 5 devices). A phone can save the password and fill it in with Face ID or a fingerprint. Changing the board password (Settings, Board password) signs every device out; Sign out is on the same page. Five wrong tries mean a minute's wait. Programs can still sign in with HTTP Basic.
- **Home**: a picture of what the panel shows (always at full brightness), then **Display order**, **Feeds** and **Display a message**. While a message shows there is also a **Remove message now** button. While music plays on Spotify, **Show what's playing on Spotify now** shows it until the music stops; a drop-down then offers a set time, and **Stop showing Spotify** ends it. It warns while the starting board password is still in use and when a new version is available.
- **Display a message**: type the message, choose the font, text size, colour and how long it stays (minutes, hours, or until you change it), and press **Send now** at the bottom, or **Schedule** to choose when: in so many minutes or hours, or at a time today or tomorrow. The picture shows it as the panel will; a message too long for the panel scrolls along one line. **Scheduled messages** lists up to five waiting, each with Edit and Remove.
- **Settings**: Clock setup, Board setup, Animation and font manager, Wi-Fi settings, Diagnostics and Board password.
- **Display order**: up to eight steps (clock, animations, feeds), each for a set time, round and round. Take Clock or Animations out of the list to stop them. If nothing in the list has anything to show, the clock shows.
- **Clock setup**: font, size, colour, 12 or 24 hours, and the time zone.
- **Board setup**: Display brightness and, below it, the Dark period.
- **Feeds**: a short menu. *Built-in feeds* lists each feed with a cog for its settings and an ON/OFF button; *Feeds setup* holds Always show clock, Clock size and the colour of the feeds; the last row is the connection to Home Assistant.
  - *Weather*: Open-Meteo, no key needed. Type your town or postcode, press Find and tap the place.
  - *News*: any RSS feed. It starts on BBC News.
  - *Football*: needs a free key from football-data.org and your team's number.
  - *Trains*: needs a free key from raildata.org.uk ("Live Departure Board") and a station code.
  - *Countdown*: a name and a date.
  - Live screens show on the clock every few minutes, one at a time.
  - *Colours*: the live screens and timer follow the clock colour by default, with dimmer headings. You can also choose *Mixed* (amber, orange, green, red) or *Red only*.
  - *Home Assistant*: enter your MQTT broker (the Mosquitto add-on), broker user name and broker password. The TurboDMD appears as a device with a message box, a timer, brightness, colour, display mode, animations, an on/off switch for each feature, and a few sensors.
- **Animation and font manager**: *Installed animations* is what is on the SD card, with a search box and a Play button; *Installed fonts* shows the fonts. The board only reads the card and never changes it.
- **Wi-Fi settings**: a page each for the network (and the setup hotspot) and the name on the network (`turbodmd` to start with).
- **Diagnostics** (`/diag`):
  - *Status report* lists problems in plain words: no Wi-Fi, weak signal, no internet time, no SD card, last restart was a crash or a power dip, low memory, Home Assistant not connected, live info errors, update errors.
  - *Display tests* run for 30 s each: Colours, Slanted lines, Vertical lines and Shades. Pick one and the page shows what it should look like, what it detects and how to fix it. Signal timing and Signal speed can be changed beside Vertical lines.
  - The full status, the last 40 events and every setting can be downloaded or copied. A short version (the problems, the main readings and the settings that were changed) goes by email with **Send report by email**. That opens the phone's email app addressed to support@mintysoft.co.uk (`SUPPORT_EMAIL` in the code), with the subject "TurboDMD TD-xxxxxx vX.Y.Z" and the short report in the body. No password or key is in either.
  - *Display panel hardware* holds the panel settings, *Pause, restart or shut down* the system buttons, and **Sign out** is at the bottom.
- **About**: who made it, the licence, acknowledgements, the address for enquiries and the version. The board ID (TD- plus the last 6 digits of the ESP32's MAC address) is in Diagnostics.
- **Firmware update**: the version installed, and whether it is the latest.
  - **Check for updates** reads the update address. It starts on `https://mintysoft2026.github.io/turbodmd/latest.json` and you can change it. (From v1.2.4, a board still set to the old `/runboard/` address is moved to the new one automatically.)
  - **Install** downloads the new version with a progress bar on the panel. The download is checked (SHA-256) before the board switches to it, and a file made for a different product is refused.
  - With *Install updates automatically* ticked (the default), a release installs by itself once its `auto_install_after` date has passed (30 days after release, or sooner once the release has been confirmed as good). It installs between 3 and 5 am, and never during a timer or a held message. A release that is on hold never installs by itself.
  - **Revert** is on its own page, `http://turbodmd.local/revert`, which no menu shows. It boots the previous version, which is still in the other app slot, so nothing is downloaded. The board then won't auto-install the version you left.
  - **Or download** installs any earlier release listed on the update site.
  - A new version starts on trial. If it restarts before it has run for a minute with Wi-Fi, or can't get on Wi-Fi within 5 minutes, the ESP32 goes back to the previous version by itself.

## 6. First checks (settings page)

- Under **Settings, Diagnostics, Display tests** run the four tests.
  - Whole background lit, with dark lines: set **Lit and unlit dots** to Swapped over under **Display panel hardware**.
  - Pictures with their halves swapped or upside down: **Left and right panels** and **Picture** on the same page.
  - Garbled or flickering: the page of the test says how to fix it.
  - **Colours** shows red, green and both together. If the second is dark and the third looks the same as the first, the green LEDs aren't being driven: check the G1/G2 wires (box header pins 10 and 12, ESP32 GPIO 25 and 27) through the 74AHCT125.
- **Clock and animation colour**: choose *One colour* and set red % / green % (or use *Quick pick*: Red, Red-orange, Orange, Amber, Yellow-green, Green), or a two-colour blend: *Fire* (faint parts red, bright parts orange to yellow) or *Red to amber to green* (faint parts red, brightest green). **Red 100 / Green 0** is the Run-DMD's original red. Note messages always use the spec's colours: amber letters (red + green), and colour tiles in red, green or a mix. If letters come out red rather than amber, the green LEDs or the G1/G2 wires aren't working.
- Press **Random** under Play animation to try the SD card.

## 7. Connect Mintyserver

From 2.6.0 the TurboDMD takes only the **data feed** from Mintyserver (readings over MQTT, set up on the Feeds tab). It no longer takes Vestaboard messages: the Local API on port 7000 and its key are gone, so there is nothing to add to Mintyserver's board list.

A message in the style of a Vestaboard is sent from the board's own page: **Home → Display a message**, **Send as Vestaboard**. It is drawn as before: 8 × 10 pixel tiles (3 rows of 15), the same 5 × 7 font as `vesta_emu.py`, in green, red or amber, with optional flap flips and the transitions `column`, `reverse-column`, `edges-to-center`, `row`, `diagonal` and `random`.

## Stray dots or a fuzzy picture

The settings page has a **Panel timing** section. Saving a change there restarts the TurboDMD, because the panel driver only reads these at start-up. The defaults are 8 MHz, clock phase ticked and latch blanking 4. Try them in this order:
1. Raise **Latch blanking** to 8.
2. Untick **Clock phase**, Save, and compare. (Firmware before 13 Dec 2026 ran at 10 MHz with it unticked, which gave stray dots.) Put it back if that was worse.
3. Check the wiring: one ground wire is carrying the return current for all 11 signals. Add a second wire from the stripboard ground rail (row R or E) to box header leg **13** or **1**, and keep the CLK wire short and close to a ground wire.
4. Hardware fix if it is still noisy: a 47 to 100 ohm resistor in series with the CLK wire (at the stripboard end) damps ringing on the clock line.

The library can't go slower than 8 MHz.

## Not yet verified

- **2.0.0, 2.1.0, 2.2.0 and 2.3.0 have not run on a real board yet** (no TurboDMD hardware exists at the time of writing). It passes the PC tests only. The start-up logo, the sign-in page on a phone and the new download check are untested on hardware.
- From 1.2, every release is compiled for the ESP32 with arduino-cli (esp32 core 3.0.7) and checked with host tests. The tests cover the message, drawing, timer, sign-in, web pages, live-info parsers, Home Assistant, Improv, update and rollback logic. Live internet sources (Open-Meteo, BBC RSS, football-data.org, Rail Data) were tested against sample replies, not live calls.
- Frame timing: the card's duration values are assumed to be milliseconds. If animations run too fast or too slow, change **Animation speed %**.
- Whether these HUB08 panels need inverted data. The display tests will show this.
- **2.17.0**: Four *Display tests* with how to fix what they show, and the panel timing beside Vertical lines. *Picture* under Display panel hardware for panels fitted upside down. What's new always on the Firmware update page. No switch for all the built-in feeds together (a board that had it OFF starts with each of them OFF). A bigger logo on the About page. Not yet tried on real hardware.
- **2.18.0**: *Export all settings* under Diagnostics: the whole list to copy, and an email to support with the settings that were changed (passwords and private keys hidden). The web address on the About page. Not yet tried on real hardware.
