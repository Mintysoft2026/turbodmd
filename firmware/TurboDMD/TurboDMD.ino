/*
  Copyright (C) 2026 Paul Rubens (Mfresh)
  SPDX-License-Identifier: GPL-3.0-or-later

  This program is free software: you can redistribute it and/or modify it under the terms of the
  GNU General Public License as published by the Free Software Foundation, either version 3 of the
  License, or (at your option) any later version. It comes WITHOUT ANY WARRANTY. See LICENSE.

  The names and logos (logo.h, goodbye.h, icons.h, assets/branding) are not covered by it: see BRANDING.md.

  Additional permission under GNU GPL version 3 section 7: if you modify this program, or any covered
  work, by linking or combining it with the ESP32 libraries that Espressif Systems supplies in compiled
  form only (such as those for Wi-Fi, Bluetooth and the radio), or modified versions of them, the
  licensors of this program grant you additional permission to convey the resulting work. The source
  code of those libraries need not be part of its Corresponding Source.
*/
/*
  TurboDMD (called "Runboard" until v2.0.0)  -  turns the Run-DMD's two 64x32 red/green HUB08 LED panels into a
  "digital Vestaboard Note" for Mintyserver, plus a clock and the original
  Run-DMD pinball animations.

  Built to "Mintyboard display spec: one Vestaboard Note contract for all boards"
  (Dec 12, 2026). vesta_emu.py from the RPI2DMD project is the reference.

  Until 2.6.0 Mintyserver sent Vestaboard messages to a Local API on port 7000. By the owner's
  decision (20 Dec 2026, shared contract v0.8) the board no longer takes them: it takes the
  data feed only, and that service and its key are gone. A message in the style of a
  Vestaboard can still be sent from the board's own Display a message page.

  Display behaviour (spec "Display behaviour"):
    - Normal display = clock (NTP, UK GMT/BST) with random Run-DMD animations from microSD.
    - A message switches to the Note at once (with its transition) and holds it for
      the hold time (10 min default, settings page). Each message restarts the timer.
      Hold 0 = show the Note permanently. When the hold ends: back to the clock,
      the last message is kept for GET. After a reboot: clock, blank last message.
  Drawing (spec "Drawing on LED panels"): 8x10 cells, 4 px spare each side and
  1 px top/bottom, 5x7 font centred, colour tiles with a 1 px gap, red/green colour column.

  Web pages: http://turbodmd.local   Firmware upload: http://turbodmd.local/update

  Board: "ESP32 Dev Module" (ESP32-WROOM-32), esp32 boards package 2.x or 3.x.
  Libraries (Arduino Library Manager):
    - "ESP32 HUB75 LED MATRIX PANEL DMA Display" by mrcodetastic (v3.x)
    - "Adafruit GFX Library" (+ "Adafruit BusIO" which it asks for)
    - "ArduinoJson" by Benoit Blanchon (v7.x)
  Wiring: see README.md next to this file (unchanged from the build guide).
*/

#include <WiFi.h>
#include <WebServer.h>
#include <HTTPUpdateServer.h>
#include <ESPmDNS.h>
#include <Preferences.h>
#include <SPI.h>
#include <SD.h>
#include "sd_diskio.h"   // raw block reads for original Run-DMD cards (no file system)
#include <time.h>
#include <vector>
#include <ArduinoJson.h>
#include <Adafruit_GFX.h>
#include <ESP32-HUB75-MatrixPanel-I2S-DMA.h>
#include <HTTPClient.h>
#include <WiFiClientSecure.h>
#include <DNSServer.h>
#include <Update.h>
#include <PubSubClient.h>
#include <algorithm>
#include <atomic>
#include "mbedtls/sha256.h"
#include "esp_ota_ops.h"
#include "roots.h"
#include "family_css.h"
#include "tabs_js.h"   // the page style shared with TurboDMD Colour (made by tools/make_assets.py)
#include "logo.h"         // the logo for the web pages and for the panel (made by tools/make_assets.py)
#include "icons.h"        // the home-screen icons for phones (made by tools/make_assets.py)
#include "fonts.h"        // the message fonts and the clock font Run 18 (made by tools/make_assets.py)

// ======================= EDIT THESE (optional) ================
// Wi-Fi is set up on the board itself: the "TurboDMD-Setup" hotspot or the browser
// installer asks for it. Fill these in only if you build it yourself and want to skip that.
const char* WIFI_SSID     = "";
const char* WIFI_PASSWORD = "";

// Username for the web pages. The password starts as ADMIN_PASS and is changed in the
// setup hotspot or on the Wi-Fi settings pages (it is then stored on the board).
const char* ADMIN_USER = "admin";
const char* ADMIN_PASS = "turbodmd";   // the starting password: the Home page nags until it is changed
// Where "Check for updates" looks (can be changed on the Updates page)
#define DEFAULT_UPDATE_URL "https://mintysoft2026.github.io/turbodmd/latest.json"
#define OLD_UPDATE_URL "https://mintysoft2026.github.io/runboard/latest.json"   // dead since the repo was renamed (15 Dec 2026)
// Where Diagnostics > "Send report by email" sends to
#define SUPPORT_EMAIL "support@mintysoft.co.uk"
// ==============================================================

// ---- Pins (ESP32 GPIO numbers). Panel signals go through the 74AHCT125s. ----
// Real HUB08 pinout (checked with a meter 2026-12-13): odd pins 1,3,5,13,15 are GND.
#define PIN_R1   26   // box header pin 9
#define PIN_G1   25   // pin 10
#define PIN_R2   14   // pin 11
#define PIN_G2   27   // pin 12
#define PIN_A    32   // pin 2
#define PIN_B    33   // pin 4
#define PIN_C    21   // pin 6
#define PIN_D    15   // pin 8
#define PIN_LAT   4   // pin 14
#define PIN_OE   22   // pin 7
#define PIN_CLK  16   // pin 16
#define PIN_B1_UNUSED  2    // HUB08 has no blue; the driver still wants a pin. Leave unconnected.
#define PIN_B2_UNUSED 12    // leave unconnected
// microSD module (SPI)
#define PIN_SD_SCK  18
#define PIN_SD_MISO 19
#define PIN_SD_MOSI 23
#define PIN_SD_CS   13

// Firmware version: goes up by one with every release (shown at start-up and on the settings page).
// History: 1.0 = first Wi-Fi release, 1.1 = colour test, colour modes, start-up screen,
// 1.2 = scorekeeper, timers, live info, Home Assistant, Wi-Fi setup hotspot, web updates,
// 1.2.1 = Diagnostics page (status, problems, event log, report, guided panel tests),
// 1.2.2 = live info, scoreboard, timer and message letters follow the clock colour,
// 1.2.3 = brightness schedule (time periods with brightness %, 0% = dark time),
// 1.2.4 = plays an original Run-DMD card directly (read-only), as well as TurboDMD /anim cards;
//         update address moved to mintysoft2026.github.io/turbodmd (old /runboard/ one changed automatically),
// 2.0.0 = "Family 2.0": renamed TurboDMD (turbodmd.local, TurboDMD-Setup, TD- board IDs), same menu and
//         page style as TurboDMD Colour, logo, Files and Info pages, own sign-in page, scorekeeper removed,
//         updates checked for the right product and by SHA-256. The settings store is still called
//         "runboard" and the Home Assistant ids still start runboard_ so nothing saved is lost.
// 2.1.0 = MQTT data feed (pieces as a live info page in green, amber and red, with bars), progress bar on
//         the web page while an update installs, home-screen icons for phones.
// 2.3.0 = splash screen, Settings tab, new Home (panel picture, two rows), Send a message in four fonts,
//         three sizes and four colours with scrolling and up to five scheduled messages, the clock in
//         Run 18 with no date, and the 24 squares that show how many readings are chosen.
// 2.5.0 = Display tab: one brightness and a dark period (two times between which the screen is off)
//         instead of the schedule, no Colours panel; a Clock page (show it or not, 12h or 24h, six
//         colours, Run, Bold, Arcade, Silkscreen or Terminal at the sizes they draw cleanly at); every
//         drop-down shows a down arrow; a reading the board has not met arrives switched off.
// 2.2.0 = the Features page became the Feeds pages (a stacked menu, every page fits one phone screen),
//         readings switched by group and one by one, every switched-on feed shown each time,
//         request limits for the built-in feeds, Timers removed.
// 2.4.0 = Sign out is on the Diagnostics page only (it was at the foot of every page).
// 2.7.0 = the Display order page (up to six steps of clock, animations and feeds, each for a set time,
//         round and round) replaces "What plays" and the Feed display schedule; Show what's playing
//         (Spotify, from the data feed); Display panel hardware is a page under Settings; the MQTT
//         topics start turbodmd/ (the old runboard/ ones are still listened to); updates are looked
//         for hourly, an "urgent" one installs at once, and the board checks in once a day.
// 2.8.0 = two tabs, Home and Settings, and every other page a row on one of them; Diagnostics and
//         Wi-Fi settings as short pages; the Display order is the only switch for animations; the
//         panel shows the Wi-Fi set-up one step at a time and then the address to open.
// 2.9.0 = four tabs at the bottom of the screen (Home, Settings, Firmware update, About); Clock setup and
//         Board setup under Settings, the dark period on the Board setup page; the clock has no off switch;
//         up to eight steps in the Display order; Revert on the hidden /revert page.
// 2.10.0 = Stock market and live Football (UK trains went), one switch for all the built-in feeds, Home
//         Assistant's readings read directly from its address with an access token (it no longer controls
//         the board), Mini clock setup under Settings, the feeds always in mixed colours, and a Firmware
//         update page that looks for a new version by itself.
// 2.10.1 = Premier League scores with a button on Home; ON/OFF buttons change the moment they are touched; the stock market feed went (no dependable source);
//         Spotify only by its button on Home; fuller names beside the mini clock; no counter on the news.
// 2.11.0 = a feed that is switched on joins the Display order; a Schedule button; Home says when the panel is paused, dark or not answering; Undo after a bin;
//          leaving a page with changes on it asks first; the way back is easier to hit
// 2.12.0 = larger controls in the Display order; "Saved" after Save; plain errors; the same Save button everywhere; icons of their own
// 2.17.0 = four Display tests an owner can judge, with how to fix what they show and the panel timing beside them; panels fitted upside down;
//          What's new always on the Firmware update page; no switch for all the built-in feeds together
// 2.18.0 = Diagnostics, Export all settings: the whole list to copy, and what was changed by email to support; the web address on the About page
// 2.19.0 = Spotify asked directly, with the owner's own Spotify app, for boards without Mintyserver or Home Assistant
// 2.20.0 = Custom..., any mix of the red and green lights, at the end of every colour drop-down
// 2.21.0 = Spotify Now Playing: the steps and a picture on its page, a Time bar switch, Disconnect; a custom colour shows in the picture at once
// 2.22.0 = Mini clock size Adaptive; text colours for the mini clock, News, Countdown and Spotify, with a picture on their pages; no colour too dark to see
// 2.23.0 = the MintySoft screen before Restart and the new Shut down; the .local address as bright as the IP address; every setting in the Status report; the splash screen always shows
// 2.23.1 = takes the Wi-Fi network from a card made with the TurboDMD card maker (/wifi.txt); red and green animations (RDA2)
#define FW_VERSION "2.23.1"
// What the Firmware update page lists under the version that is running: the "## Summary" of its release
// notes, word for word (a test compares them), so the page needs no internet for it.
const char* const WHATS_NEW[] = {"Wi-Fi details can come from the memory card", "Plays animations in red and green"};
#define PRODUCT "turbodmd"            // the update feed must carry this name (or none), so a TurboDMD Colour package is refused
#define PRODUCT_NAME "TurboDMD"
#define DEFAULT_HOSTNAME "turbodmd"   // turbodmd.local (TurboDMD Colour is turbodmd-colour.local)

// microSD card kinds and one Run-DMD card directory entry (declared early for the Arduino prototypes)
enum CardKind : uint8_t { KIND_NONE, KIND_TURBO, KIND_RUNDMD };
struct RdEntry { uint16_t index; bool enabled; uint8_t frames, steps; uint32_t start; char name[44]; };

String hostName = DEFAULT_HOSTNAME;      // name on the network, changed on the Wi-Fi page
// A message font at one size (f = nullptr is Classic, the 5 x 7 letters), and a message waiting to be shown.
struct WFace { const MFont* f; uint8_t scale, gap; };
struct WSched { uint32_t id, at, holdS; String text; uint8_t font, size; int col;      // a colour: its place in the list, or CUSTOM_COL and more
                uint8_t as = 0, flap = 0, strat = 0; int vcol = 0; };   // 2.6.0: as 1 = sent as a Vestaboard, with its flap flips, transition and colour
struct Place { String name, about, lat, lon; };                      // one answer to "Find" on the weather's page (2.13.0)
struct WLayout { bool scroll = false; std::vector<String> lines; String line; int stripW = 0; };
// Time zones offered on the Clock setup page (same names as TurboDMD Colour) and their clock-change rules
// One piece of the data feed (see "data feed" further down). It is defined here, before the first
// function, because the Arduino builder lists every function at that point and they must know the type.
struct FeedPiece {
  String id, label, shortName, text;
  uint8_t level;            // 0 none, 1 ok, 2 warn, 3 alert
  long order;
  int bar;                  // 0..100 = how full the bar is, -1 = no bar
  double ts, staleAfter;    // time of the reading (Unix seconds) and its limit; 0 = not given
  char src;                 // 'm' sent by Mintyserver, 'h' read from Home Assistant
  String full;              // Home Assistant's own name for it, for the pages
};
// What the last bin removed (2.11.0): 'w' a waiting message, 'h' something of Home Assistant's, 0 nothing
struct Undo { char kind = 0; unsigned long at = 0; String what, back; WSched msg = {};
              String gone, kindsGone; int haKind = 0, count = 0; std::vector<FeedPiece> pieces; };      // pieces: the readings that were on
// A request's options: whether the certificate is checked, whether a redirect is followed, how long to wait
struct GetOpts { bool verify = false, redirect = true; int timeoutMs = 8000; };
// A reply read through a small buffer, so a long list can be taken one entry at a time (see eachObject)
struct NetReader {
  HTTPClient& h; Stream& s; long left; uint8_t buf[256]; int at = 0, n = 0;
  NetReader(HTTPClient& hc) : h(hc), s(hc.getStream()), left(hc.getSize()) {}
  int read() {
    if (at >= n) {
      at = n = 0;
      if (left == 0) return -1;
      unsigned long t0 = millis(); int got;
      while ((got = s.available()) <= 0) { if (!h.connected() || millis() - t0 > 5000) return -1; delay(2); }
      n = (int)s.readBytes(buf, min(got, (int)sizeof(buf)));
      if (n <= 0) { n = 0; return -1; }
      if (left > 0) left -= n;
    }
    return buf[at++];
  }
  size_t readBytes(char* b, size_t want) { size_t k = 0; int c; while (k < want && (c = read()) >= 0) b[k++] = (char)c; return k; }
};
// One football match. state: u to come, l being played, h half time, f finished (ended: when that was seen)
struct Match { uint32_t id = 0, ko = 0, hid = 0, ended = 0; char state = 'u'; char h[5] = "", a[5] = ""; uint8_t hs = 0, as = 0, hr = 0, ar = 0; };
struct Goal { bool red; Match m; bool home; };
// One Home Assistant state, as the panel shows it
struct HaItem { String id, full, text; int kind = -1; bool hasValue = false; double value = 0; String unit; uint8_t level = 0; };
struct HaRow { String id, name, text; };
// What is playing on Spotify, as one source last told it (2.7.0)
struct Spot {
  bool have = false, playing = false, paused = false;
  String track, artist;
  double pos = -1, len = 0;   // seconds into the track when told, and its length; -1 = not known
  double ts = 0, stale = 0, pts = 0; unsigned long pat = 0;
};
// One question to Spotify itself (2.19.0). It is asked in a task of its own, so that the panel keeps moving meanwhile: the
// task touches nothing but this, and says done last of all
struct SpotJob {
  String id, token, access;               // what it is asked with
  int result = 0, rest = 0;               // SJ_...; how many seconds Spotify told the board to wait
  bool renewed = false; String newToken; long lasts = 0;      // a new pass came, for so many seconds
  String problem; Spot now;
  std::atomic<bool> done{false};
};
struct TzZone { const char* name; const char* label; const char* posix; };
const TzZone TZ_ZONES[] = {
  {"Europe/London",       "UK (London)",                 "GMT0BST,M3.5.0/1,M10.5.0"},
  {"Europe/Dublin",       "Ireland (Dublin)",            "IST-1GMT0,M10.5.0,M3.5.0/1"},
  {"Europe/Lisbon",       "Portugal (Lisbon)",           "WET0WEST,M3.5.0/1,M10.5.0"},
  {"Europe/Paris",        "Central Europe (Paris, Berlin, Madrid, Rome)", "CET-1CEST,M3.5.0,M10.5.0/3"},
  {"Europe/Athens",       "Eastern Europe (Athens, Helsinki)", "EET-2EEST,M3.5.0/3,M10.5.0/4"},
  {"America/New_York",    "US Eastern (New York)",       "EST5EDT,M3.2.0,M11.1.0"},
  {"America/Chicago",     "US Central (Chicago)",        "CST6CDT,M3.2.0,M11.1.0"},
  {"America/Denver",      "US Mountain (Denver)",        "MST7MDT,M3.2.0,M11.1.0"},
  {"America/Los_Angeles", "US Pacific (Los Angeles)",    "PST8PDT,M3.2.0,M11.1.0"},
  {"Australia/Sydney",    "Australia (Sydney)",          "AEST-10AEDT,M10.1.0,M4.1.0/3"},
  {"Pacific/Auckland",    "New Zealand (Auckland)",      "NZST-12NZDT,M9.5.0,M4.1.0/3"},
  {"UTC",                 "UTC (no clock changes)",      "UTC0"},
};
const int TZ_N = sizeof(TZ_ZONES) / sizeof(TZ_ZONES[0]);
String tzName = "Europe/London";
const int W = 128, H = 32;
const int ROWS = 3, COLS = 15;            // Vestaboard Note
const int CW = 8, CH = 10;                // cell size in pixels
const int OX = (W - CW * COLS) / 2;       // 4 px spare each side
const int OY = (H - CH * ROWS) / 2;       // 1 px spare top and bottom

MatrixPanel_I2S_DMA* dma = nullptr;
GFXcanvas8 canvas(W, H);   // clock/animations: shade 0..15.  Note: colour index into NOTE_PAL.
WebServer server(80);
HTTPUpdateServer httpUpdater;
Preferences prefs;

// ---------------- settings ----------------
int  holdMin;         // minutes the Note stays up after a message (0 = permanent)
int  brightness;      // 0..255 panel brightness
int  redGain, greenGain;  // 0..100 %, colour of the clock and animations (red only = 100/0, amber = 100/100)
int  colourMode;      // 0 = one colour (redGain/greenGain), 1 = fire (dim red -> bright yellow), 2 = red -> amber -> green by brightness
bool invertData;      // some HUB08 panels light on a LOW data line
bool swapPanels;      // if the left and right halves come out swapped
int  panelPic = 0;    // panels fitted upside down: 0 none, 1 both, 2 the left one, 3 the right one, as you look at them
int  animEveryMin;    // random animation every N minutes while the clock shows (0 = off)
int  animSpeedPct;    // always 100 since 2.7.0 (the Speed setting went): durations as stored on the card
// ---- Display order (2.7.0): what the panel shows when nothing else owns it. Up to eight steps, each one
// thing for a set time, round and round, never the same thing twice running (the last and the first
// count as neighbours). Stored as text, one letter and the seconds for each step: "c45,a45,b45".
//   c clock   a animations   b built-in feeds   m Mintyserver feeds   h Home Assistant feeds
// animEveryMin above 0 = animations allowed. Nothing on the pages switches it by itself any more (2.8.0):
// saving a Display order with Animations in it turns it on.
const int ORD_MAX = 8, ORD_SECS_N = 7, ORD_DEFAULT_SECS = 45;
const int ORD_SECS[ORD_SECS_N] = {20, 30, 45, 60, 120, 180, 300};
const char* const ORD_KINDS = "cabmh";
const char* const ORD_NAMES[5] = {"Clock", "Animations", "Built-in feeds", "Mintyserver feeds", "Home Assistant feeds"};
char ordKind[ORD_MAX]; int ordSecs[ORD_MAX]; int ordN = 0;
int ordKindIndex(char k) { const char* p = k ? strchr(ORD_KINDS, k) : nullptr; return p ? (int)(p - ORD_KINDS) : -1; }
String ordSecsName(int v) { return v < 60 ? String(v) + " seconds" : v == 60 ? String("1 minute") : String(v / 60) + " minutes"; }
// The list as it may be stored: known things, offered times, eight at most, no neighbours the same.
void ordParse(const String& text) {
  ordN = 0;
  int at = 0;
  while (at < (int)text.length() && ordN < ORD_MAX) {
    int end = text.indexOf(',', at); if (end < 0) end = text.length();
    String st = text.substring(at, end); st.trim(); at = end + 1;
    if (!st.length() || ordKindIndex(st[0]) < 0) continue;
    if (ordN && ordKind[ordN - 1] == st[0]) continue;
    int want = st.substring(1).toInt(), best = ORD_SECS[0];
    for (int i = 0; i < ORD_SECS_N; i++) if (abs(ORD_SECS[i] - want) < abs(best - want)) best = ORD_SECS[i];
    ordKind[ordN] = st[0]; ordSecs[ordN] = best; ordN++;
  }
  while (ordN > 1 && ordKind[ordN - 1] == ordKind[0]) ordN--;
  if (!ordN) { ordKind[0] = 'c'; ordSecs[0] = ORD_DEFAULT_SECS; ordN = 1; }
}
String ordText() { String t; for (int i = 0; i < ordN; i++) { if (i) t += ","; t += ordKind[i]; t += String(ordSecs[i]); } return t; }
String ordSummary() { String t; for (int i = 0; i < ordN; i++) { if (i) t += " &middot; "; t += ORD_NAMES[ordKindIndex(ordKind[i])]; } return t; }
// 2.8.0: animations are on when the list has them, so a board that had them switched off loses the step
void orderDropAnimations() {
  String t;
  for (int i = 0; i < ordN; i++) if (ordKind[i] != 'a') { if (t.length()) t += ","; t += ordKind[i]; t += String(ordSecs[i]); }
  ordParse(t);
}
bool orderHas(char kind);
bool orderHasAnimations() { return orderHas('a'); }
bool orderHas(char kind) { for (int i = 0; i < ordN; i++) if (ordKind[i] == kind) return true; return false; }
// The first of these feeds was switched on ('b', 'm' or 'h'): the list gets a step for them if there is room
bool orderAdd(char kind) {
  if (orderHas(kind) || ordN >= ORD_MAX) return false;
  ordKind[ordN] = kind; ordSecs[ordN] = ORD_DEFAULT_SECS; ordN++;
  return true;
}
void orderChanged();
// ---- Show what's playing (2.7.0) ----
int playFor = 0;          // the Home drop-down: 0 until the music stops, 1 30 minutes, 2 1 hour, 3 2 hours, 4 until I stop it
// ---- urgent updates (2.7.0) ----
String urgentDone;        // the version an "urgent" mark was last obeyed for: it is forced once only
bool clock24;
// 2.5.0: the Clock page and the dark period
int  clockFont = 0;       // 0 Run, 1 Bold, 2 Arcade, 3 Silkscreen, 4 Terminal
int  clockSize = 18;      // lights high: Run and Bold 15 or 18; Arcade and Silkscreen 8, 16 or 24; Terminal 16 or 32
int colSane(int c, int n);
int  clockCol = 0;        // 0 Red, 1 Green, 2 Amber, 3 Fire, 4 Traffic lights, 5 Meadow, or CUSTOM_COL and more
bool darkOn = false;      // the screen is off from darkFrom to darkTo (minutes after midnight)
int  darkFrom = 0, darkTo = 480;
int  feedLearn = 0;       // -1 = a board upgraded to 2.5.0: the readings it already shows are learnt, not switched off
// The brightness schedule 2.4.0 offered when nothing had been set (Paul's example). Only read now, to turn it into a dark period.
const char* const SCHED_EXAMPLE = "480-840=100@0;840-1020=50@0;1020-1320=100@0;1320-1440=30@0;0-480=0@0;";
bool flipEffect;      // flap flips for messages sent without a "strategy"
int  flipMs;          // time per flap step
int  flipSteps;       // most flaps a character goes through
// Panel signal timing (changing any of these restarts the board)
int  clkMHz;          // 8, 10, 16 or 20: speed of the CLK line (lower = more tolerant of long wires)
bool clkPhase;       // true = data changes on the falling clock edge (library default)
int  latBlank;        // 1..8 clock pulses of blanking around each latch (more = fewer stray dots)
bool restartPending = false; unsigned long restartAt = 0;
bool displayPaused = false;   // Home > Pause display: panel dark until Resume or a restart (not saved)
bool noteFollow = true; // message letters in the clock colour instead of the spec's amber

// (Functions start here. Arduino puts its list of functions just above the first one, so every
// constant and type they mention must be declared before this point.)
const char* tzPosix() { for (int i = 0; i < TZ_N; i++) if (tzName == TZ_ZONES[i].name) return TZ_ZONES[i].posix; return TZ_ZONES[0].posix; }
void applyTimezone() { configTzTime(tzPosix(), "pool.ntp.org", "time.google.com"); }

int clockNearestSize(int font, int size);
void upgradeTo25(bool oldSchedOn, const String& oldPeriods, bool usedFeed);
void saveSettings();
void loadSettings() {
  prefs.begin("runboard", true);
  holdMin      = prefs.getInt("holdmin", 10);
  brightness   = prefs.getInt("bright", 204);      // 80 %
  redGain      = prefs.getInt("rgain", 100);
  greenGain    = prefs.getInt("ggain", 0);
  colourMode   = prefs.getInt("cmode", 0);
  invertData   = prefs.getBool("invert", false);
  swapPanels   = prefs.getBool("swap", false);
  panelPic     = constrain(prefs.getInt("panelPic", 0), 0, 3);
  animEveryMin = prefs.getInt("animevery", 5);
  animSpeedPct = 100;                              // 2.7.0: animations always play at the speed stored on the card
  playFor      = constrain(prefs.getInt("playFor", 0), 0, 4);
  urgentDone   = prefs.getString("urgDone", "");
  clock24      = prefs.getBool("clock24", true);
  flipEffect   = prefs.getBool("flip2", false);   // off by default: plain messages just appear, as in the spec
  flipMs       = prefs.getInt("flipms", 60);
  flipSteps    = prefs.getInt("flipsteps", 12);
  clkMHz       = prefs.getInt("clkmhz", 8);
  clkPhase     = prefs.getBool("clkphase", true);
  latBlank     = prefs.getInt("latblank", 4);
  clockFont    = constrain(prefs.getInt("clkFont", 0), 0, 4);
  clockSize    = prefs.getInt("clkSize", 18);
  clockCol     = colSane(prefs.getInt("clkCol", 0), 6);
  darkOn       = prefs.getBool("darkOn", false);
  darkFrom     = constrain(prefs.getInt("darkFrom", 0), 0, 1439);
  darkTo       = constrain(prefs.getInt("darkTo", 480), 0, 1439);
  // Settings saved by 2.4.0 or older carry no "setv": they are brought up to 2.5.0 once.
  int setv = prefs.getInt("setv", 0);
  bool old = setv < 25;
  ordParse(prefs.getString("order", ""));
  if (setv < 27) {   // 2.7.0: the Display order starts as Clock, Animations, then each feed in use, 45 seconds each
    String o = "c45,a45";
    if (prefs.getBool("fWx", false) || prefs.getBool("fNews", false) || prefs.getBool("fFoot", false) || prefs.getBool("fTrain", false) || prefs.getBool("fCount", false)) o += ",b45";
    bool feedOn = prefs.getBool("fFeed", false), mq = prefs.getBool("fMqtt", false); int h = prefs.getInt("useHa", -1);
    if (feedOn) o += ",m45";
    if (h < 0 ? (mq && !feedOn) : h > 0) o += ",h45";
    ordParse(o);
  }
  if (setv < 28 && animEveryMin <= 0) orderDropAnimations();
  bool oldSchedOn = prefs.getBool("schedOn", false); String oldPeriods = prefs.getString("sched", SCHED_EXAMPLE);
  int ha = prefs.getInt("useHa", -1);
  bool usedFeed = prefs.getBool("fFeed", false) || ha > 0 || (ha < 0 && prefs.getBool("fMqtt", false));
  if (prefs.getInt("fdLearn", 0) == -1) feedLearn = -1;
  bool oldKey = prefs.isKey("key"), oldClk = prefs.isKey("clkOn");
  prefs.end();
  if (oldKey) { prefs.begin("runboard", false); prefs.remove("key"); prefs.end(); }   // the Local API key: the service was removed in 2.6.0
  if (oldClk) { prefs.begin("runboard", false); prefs.remove("clkOn"); prefs.end(); }   // Show clock: the Display order alone decides since 2.9.0
  clockSize = clockNearestSize(clockFont, clockSize);
  if (old) upgradeTo25(oldSchedOn, oldPeriods, usedFeed);
  else if (setv < 29) saveSettings();
}
void saveSettings() {
  prefs.begin("runboard", false);
  prefs.putInt("holdmin", holdMin);
  prefs.putInt("bright", brightness);
  prefs.putInt("rgain", redGain);
  prefs.putInt("ggain", greenGain);
  prefs.putInt("cmode", colourMode);
  prefs.putBool("invert", invertData);
  prefs.putBool("swap", swapPanels);
  prefs.putInt("panelPic", panelPic);
  prefs.putInt("animevery", animEveryMin);
  prefs.putInt("animspeed", animSpeedPct);
  prefs.putBool("clock24", clock24);
  prefs.putBool("flip2", flipEffect);
  prefs.putInt("flipms", flipMs);
  prefs.putInt("flipsteps", flipSteps);
  prefs.putInt("clkmhz", clkMHz);
  prefs.putBool("clkphase", clkPhase);
  prefs.putInt("latblank", latBlank);
  prefs.putInt("clkFont", clockFont); prefs.putInt("clkSize", clockSize); prefs.putInt("clkCol", clockCol);
  prefs.putBool("darkOn", darkOn); prefs.putInt("darkFrom", darkFrom); prefs.putInt("darkTo", darkTo);
  prefs.putString("order", ordText()); prefs.putInt("playFor", playFor);
  prefs.putInt("setv", 29); prefs.putInt("fdLearn", feedLearn);
  prefs.end();
}

// ---------------- display output ----------------
// Clock and animations: 16 shades -> 8-bit LED level, coloured with redGain/greenGain
const uint8_t LEVEL[16] = {0, 2, 4, 7, 11, 16, 23, 32, 43, 56, 72, 91, 113, 145, 190, 255};

// Note colours on red/green panels (spec table, "Red/green-only panels" column). {red, green}
enum { P_OFF, P_TEXT, P_RED, P_ORANGE, P_YELLOW, P_GREEN, P_DIMGREEN, P_DIMRED, P_WHITE, P_COUNT, P_CUSTOM = P_COUNT };
const uint8_t NOTE_PAL[P_COUNT][2] = {
  {0, 0},       // off (also empty tiles and code 70 black)
  {255, 255},   // letters: amber = red + green
  {255, 0},     // 63 red
  {255, 128},   // 64 orange = red + half green
  {255, 255},   // 65 yellow = red + green
  {0, 255},     // 66 green
  {0, 90},      // 67 blue   = dim green, checkerboard
  {90, 0},      // 68 violet = dim red, checkerboard
  {255, 255},   // 69 white, 71 filled = full red + green
};

// ---- Custom... (2.20.0) ----
// The last choice of each colour drop-down: any mix of the red and the green lights. A colour setting is its place in
// that list, or CUSTOM_COL + red level * 256 + green level. In a form and an address it is written "#rrgg00".
const int CUSTOM_COL = 0x10000;
uint8_t customR = 255, customG = 128;             // the levels of P_CUSTOM, for the message on the panel
bool colCustom(int c) { return c >= CUSTOM_COL; }
// 2.22.0 (Paul): a colour too dark to see looks like a broken board, so the stronger of the two lights is never below 60 %, whatever
// was picked or saved before. The colour square in tabs.js stops at the same limit.
const int COL_LEAST = 153;
int colSane(int c, int n) {
  if (!colCustom(c)) return constrain(c, 0, n - 1);
  int r = c >> 8 & 255, g = c & 255, m = max(r, g);
  if (!m) r = g = COL_LEAST;
  else if (m < COL_LEAST) { r = (r * COL_LEAST + m / 2) / m; g = (g * COL_LEAST + m / 2) / m; }
  return CUSTOM_COL | r << 8 | g;
}
int colRead(const String& v, const char* const* keys, int n, int fallback) {
  for (int i = 0; i < n; i++) if (v == keys[i]) return i;
  if (v.length() != 7 || v[0] != '#') return fallback;
  for (int i = 1; i < 7; i++) if (!isxdigit((unsigned char)v[i])) return fallback;
  return colSane(CUSTOM_COL | (int)(strtoul(v.substring(1).c_str(), nullptr, 16) >> 8), n);
}
String colHex(int r, int g) { char b[8]; snprintf(b, sizeof(b), "#%02x%02x00", r & 255, g & 255); return b; }
String colKey(int c, const char* const* keys) { return colCustom(c) ? colHex(c >> 8, c) : String(keys[c]); }
String colCss(int c, const char* const* css) { return colCustom(c) ? colHex(c >> 8, (c & 255) * 4 / 5) : String(css[c]); }   // as the pictures show it
String colName(int c, const char* const* names) { return colCustom(c) ? String("Custom") : String(names[c]); }
String colExport(int c, const char* const* keys, const char* const* names) { return colCustom(c) ? "Custom " + colKey(c, keys) : String(names[c]); }
void colLevels(int c, const uint8_t* pal, uint8_t& r, uint8_t& g) {
  if (colCustom(c)) { r = c >> 8 & 255; g = c & 255; } else { r = NOTE_PAL[pal[c]][0]; g = NOTE_PAL[pal[c]][1]; }
}
uint8_t colPal(int c, const uint8_t* pal) { if (!colCustom(c)) return pal[c]; customR = c >> 8 & 255; customG = c & 255; return P_CUSTOM; }
// A drop-down of colours: the choice now, the list, and Custom... at its end (tabs.js opens the colour square)
String colSelect(const char* field, const char* button, const char* menu, int c, int n, const char* const* keys, const char* const* names, const char* const* css, const char* cls = "cmenu") {
  String own = colCustom(c) ? colKey(c, keys) : String("#ff8000"), ownCss = colCustom(c) ? colCss(c, css) : String("#ff6600");
  String h = "<div class=csel><input type=hidden name=" + String(field) + " value=" + colKey(c, keys) + "><button type=button class=cbtn id=" + button +
             " aria-haspopup=listbox><i style='background:" + colCss(c, css) + "'></i><span>" + colName(c, names) + (colCustom(c) ? "&hellip;" : "") + "</span><b></b></button><div class='" + cls + "' id=" + menu + " hidden>";
  for (int i = 0; i < n; i++) h += String("<button type=button data-v=") + keys[i] + " data-c='" + css[i] + "'><i style='background:" + css[i] + "'></i>" + names[i] + "</button>";
  return h + "<button type=button class=cust data-rg data-v='" + own + "' data-c='" + ownCss + "'><i" + (colCustom(c) ? " style='background:" + ownCss + "'" : String("")) + "></i>Custom&hellip;</button></div></div>";
}

// One shade (0..15) of the clock or an animation -> red and green levels, per the colour setting
void shadeColour(uint8_t s, uint8_t& r, uint8_t& g) {
  uint16_t l = LEVEL[s & 15];
  if (colourMode == 1) {            // fire: faint parts red, bright parts orange then yellow
    r = l; g = (uint16_t)l * (s * s) / 225;
  } else if (colourMode == 2) {     // red -> amber -> green as the shade gets brighter
    uint16_t h = s * 2;             // 0..30
    r = l * (h < 15 ? 15 : 30 - h) / 15; g = l * (h > 15 ? 15 : h) / 15;
  } else { r = l * redGain / 100; g = l * greenGain / 100; }
}

// ---------------- the always-on clock (2.2.0) ----------------
// "The product is fundamentally a clock": while a feed or an animation shows, a small red clock
// stays at the top right, like the time at the top of a phone. Feeds keep that corner clear for
// it; an animation has it laid on top. It is never shown over a message.
bool alwaysClock = true, clockLarge = false;
bool clockAdapt = false;                      // 2.22.0, Adaptive: clockLarge, but the small one on a screen whose top line would have to be cut short beside it
int miniCol = 0; uint8_t cornerR = 255, cornerG = 0;      // its colour (WM_COL_KEY) and the levels of that
extern const uint8_t WM_COL_PAL[4];
bool timeValid();
int cornerW = 0, cornerH = 0;                 // the corner a feed keeps clear while this frame is drawn: the clock and the gap to its left (0 = none)
int cornerBox = 0;                            // the part of it that is the clock itself, on black: all that covers an animation
uint8_t cornerBits[8][44];
const uint8_t SMALL_DIGITS[13][5] = {         // 3 x 5: 0-9, A, P, M
  {7,5,5,5,7},{2,6,2,2,7},{7,1,7,4,7},{7,1,7,1,7},{5,5,7,1,1},{7,4,7,1,7},{7,4,7,5,7},{7,1,1,1,1},{7,5,7,5,7},{7,5,7,1,7},
  {7,5,7,5,5},{7,5,7,4,4},{5,7,7,5,5}};
const uint8_t LARGE_DIGITS[13][7] = {         // 5 x 7: 0-9, A, P, M
  {14,17,19,21,25,17,14},{4,12,4,4,4,4,14},{14,17,1,2,4,8,31},{31,2,4,2,1,17,14},{2,6,10,18,31,2,2},{31,16,30,1,1,17,14},
  {6,8,16,30,17,17,14},{31,1,2,4,8,8,8},{14,17,17,14,17,17,14},{14,17,17,15,1,2,12},
  {14,17,17,31,17,17,17},{30,17,17,30,16,16,16},{17,27,21,21,17,17,17}};
// 15:54, or 3:54PM when the clock is set to 12 hours
String cornerText() {
  time_t now = time(nullptr); struct tm t; localtime_r(&now, &t);
  char b[10];
  if (clock24) snprintf(b, sizeof(b), "%02d:%02d", t.tm_hour, t.tm_min);
  else snprintf(b, sizeof(b), "%d:%02d%s", (t.tm_hour + 11) % 12 + 1, t.tm_min, t.tm_hour >= 12 ? "PM" : "AM");
  return String(b);
}
// Call before drawing a feed or an animation frame: works out the clock and the corner it needs
// The lights left for the top line beside the large clock. Between the two stay 7 dark ones: a whole empty character, as a typed space leaves
const int LARGE_GAP = 7;
int largeRoom() { return W - LARGE_GAP - ((int)cornerText().length() * 6 - 5); }
void cornerPrepare(bool sure = false, bool fits = true) {        // sure = for the picture on its page: also while it is off. fits = the top line fits in largeRoom()
  cornerW = cornerH = cornerBox = 0;
  if (!sure && (!alwaysClock || !timeValid())) return;
  colLevels(miniCol, WM_COL_PAL, cornerR, cornerG);
  String txt = cornerText();
  bool large = clockLarge && (fits || !clockAdapt);
  int cw = large ? 5 : 3, rows = large ? 7 : 5, w = 0;
  for (size_t i = 0; i < txt.length(); i++) w += txt[i] == ':' ? 2 : cw + 1;
  w += 1;                                      // (one clear line on the left; the last letter's gap is dropped)
  if (w > 44) return;
  memset(cornerBits, 0, sizeof(cornerBits));
  int x = 2;
  for (size_t i = 0; i < txt.length(); i++) {
    char ch = txt[i];
    if (ch == ':') { cornerBits[large ? 2 : 1][x] = 1; cornerBits[large ? 4 : 3][x] = 1; x += 2; continue; }
    int gi = ch >= '0' && ch <= '9' ? ch - '0' : ch == 'A' ? 10 : ch == 'P' ? 11 : 12;
    for (int r = 0; r < rows; r++) {
      uint8_t bits = large ? LARGE_DIGITS[gi][r] : SMALL_DIGITS[gi][r];
      for (int q = 0; q < cw; q++) if (bits >> (cw - 1 - q) & 1) cornerBits[r][x + q] = 1;
    }
    x += cw + 1;
  }
  cornerBox = w; cornerW = large ? w - 2 + LARGE_GAP : w; cornerH = rows + 1;
}
void cornerOff() { cornerW = cornerH = cornerBox = 0; }
// true = this light belongs to the clock's corner: its colour for the clock, dark around it
inline bool cornerAt(int x, int y, uint8_t& r, uint8_t& g) {
  if (!cornerBox || y >= cornerH || x < W - cornerBox) return false;
  bool on = cornerBits[y][x - (W - cornerBox)]; r = on ? cornerR : 0; g = on ? cornerG : 0;
  return true;
}

uint8_t shadow[128 * 32];   // what the panel shows, for the picture on the Home page: red level << 4 | green level
uint8_t* shot = nullptr;    // set while a picture for a web page is drawn: the lights go there, and the panel keeps what it shows
void flipPanel() { if (!shot) dma->flipDMABuffer(); }
void putPixel(int x, int y, uint8_t r, uint8_t g) {
  if (shot) { shot[y * W + x] = (r & 0xF0) | (g >> 4); return; }
  shadow[y * W + x] = (r & 0xF0) | (g >> 4);
  if (invertData) { r = 255 - r; g = 255 - g; }
  // only what goes to the panels is turned: the picture on the web pages stays the right way up
  if (panelPic == 1) { x = W - 1 - x; y = H - 1 - y; }
  else if (panelPic && (x >= 64) == (panelPic == 3)) { x = (x & 64) + 63 - (x & 63); y = H - 1 - y; }
  dma->drawPixelRGB888(swapPanels ? (x + 64) % W : x, y, r, g, 0);
}

void shadeColour(uint8_t s, uint8_t& r, uint8_t& g);
// The clock's colour: main = its brightest shade (big digits), else a dimmer shade (headings)
void clockColour(bool main, uint8_t& r, uint8_t& g) { shadeColour(main ? 15 : 12, r, g); if (!r && !g) { r = main ? 255 : 113; } }
bool rgFrame = false;                             // the canvas holds red * 16 + green: a frame of an RDA2 animation
void present(bool note, bool info = false) {      // info = a feed or the timer: its colours as drawn (mixed, the only choice since 2.10.0)
  uint8_t* buf = canvas.getBuffer();
  for (int y = 0; y < H; y++) {
    for (int x = 0; x < W; x++) {
      uint8_t v = buf[y * W + x], r, g;
      if (note && v == P_CUSTOM) { r = customR; g = customG; }
      else if (note) { v = v < P_COUNT ? v : 0; r = NOTE_PAL[v][0]; g = NOTE_PAL[v][1]; if (!info && noteFollow && v == P_TEXT) clockColour(true, r, g); }
      else if (rgFrame) { r = (v >> 4) * 17; g = (v & 15) * 17; }
      else shadeColour(v & 15, r, g);
      cornerAt(x, y, r, g);
      putPixel(x, y, r, g);
    }
  }
  flipPanel();
}

// ---------------- Vestaboard characters ----------------
// 5x7 glyphs for codes 0..62, column-major, bit 0 = top row. Same font table as
// vesta_emu.py (classic GLCD font). Unused codes 43,45,51,57,58,61 are blank; 62 = heart.
const uint8_t GLYPH[63][5] = {
  {0x00,0x00,0x00,0x00,0x00},  // 0  
  {0x7C,0x12,0x11,0x12,0x7C},  // 1 A
  {0x7F,0x49,0x49,0x49,0x36},  // 2 B
  {0x3E,0x41,0x41,0x41,0x22},  // 3 C
  {0x7F,0x41,0x41,0x41,0x3E},  // 4 D
  {0x7F,0x49,0x49,0x49,0x41},  // 5 E
  {0x7F,0x09,0x09,0x09,0x01},  // 6 F
  {0x3E,0x41,0x41,0x51,0x73},  // 7 G
  {0x7F,0x08,0x08,0x08,0x7F},  // 8 H
  {0x00,0x41,0x7F,0x41,0x00},  // 9 I
  {0x20,0x40,0x41,0x3F,0x01},  // 10 J
  {0x7F,0x08,0x14,0x22,0x41},  // 11 K
  {0x7F,0x40,0x40,0x40,0x40},  // 12 L
  {0x7F,0x02,0x1C,0x02,0x7F},  // 13 M
  {0x7F,0x04,0x08,0x10,0x7F},  // 14 N
  {0x3E,0x41,0x41,0x41,0x3E},  // 15 O
  {0x7F,0x09,0x09,0x09,0x06},  // 16 P
  {0x3E,0x41,0x51,0x21,0x5E},  // 17 Q
  {0x7F,0x09,0x19,0x29,0x46},  // 18 R
  {0x26,0x49,0x49,0x49,0x32},  // 19 S
  {0x03,0x01,0x7F,0x01,0x03},  // 20 T
  {0x3F,0x40,0x40,0x40,0x3F},  // 21 U
  {0x1F,0x20,0x40,0x20,0x1F},  // 22 V
  {0x3F,0x40,0x38,0x40,0x3F},  // 23 W
  {0x63,0x14,0x08,0x14,0x63},  // 24 X
  {0x03,0x04,0x78,0x04,0x03},  // 25 Y
  {0x61,0x59,0x49,0x4D,0x43},  // 26 Z
  {0x00,0x42,0x7F,0x40,0x00},  // 27 1
  {0x72,0x49,0x49,0x49,0x46},  // 28 2
  {0x21,0x41,0x49,0x4D,0x33},  // 29 3
  {0x18,0x14,0x12,0x7F,0x10},  // 30 4
  {0x27,0x45,0x45,0x45,0x39},  // 31 5
  {0x3C,0x4A,0x49,0x49,0x31},  // 32 6
  {0x41,0x21,0x11,0x09,0x07},  // 33 7
  {0x36,0x49,0x49,0x49,0x36},  // 34 8
  {0x46,0x49,0x49,0x29,0x1E},  // 35 9
  {0x3E,0x51,0x49,0x45,0x3E},  // 36 0
  {0x00,0x00,0x5F,0x00,0x00},  // 37 !
  {0x3E,0x41,0x5D,0x59,0x4E},  // 38 @
  {0x14,0x7F,0x14,0x7F,0x14},  // 39 #
  {0x24,0x2A,0x7F,0x2A,0x12},  // 40 $
  {0x00,0x1C,0x22,0x41,0x00},  // 41 (
  {0x00,0x41,0x22,0x1C,0x00},  // 42 )
  {0x00,0x00,0x00,0x00,0x00},  // 43 (unused)
  {0x08,0x08,0x08,0x08,0x08},  // 44 -
  {0x00,0x00,0x00,0x00,0x00},  // 45 (unused)
  {0x08,0x08,0x3E,0x08,0x08},  // 46 +
  {0x36,0x49,0x56,0x20,0x50},  // 47 &
  {0x14,0x14,0x14,0x14,0x14},  // 48 =
  {0x00,0x56,0x36,0x00,0x00},  // 49 ;
  {0x00,0x36,0x36,0x00,0x00},  // 50 :
  {0x00,0x00,0x00,0x00,0x00},  // 51 (unused)
  {0x00,0x00,0x03,0x00,0x00},  // 52 '
  {0x00,0x07,0x00,0x07,0x00},  // 53 "
  {0x23,0x13,0x08,0x64,0x62},  // 54 %
  {0x00,0x50,0x30,0x00,0x00},  // 55 ,
  {0x00,0x60,0x60,0x00,0x00},  // 56 .
  {0x00,0x00,0x00,0x00,0x00},  // 57 (unused)
  {0x00,0x00,0x00,0x00,0x00},  // 58 (unused)
  {0x20,0x10,0x08,0x04,0x02},  // 59 /
  {0x02,0x01,0x59,0x09,0x06},  // 60 ?
  {0x00,0x00,0x00,0x00,0x00},  // 61 (unused)
  {0x0C,0x1E,0x3C,0x1E,0x0C},  // 62 HEART
};

uint8_t charToCode(char ch) {
  if (ch >= 'a' && ch <= 'z') ch -= 32;
  if (ch >= 'A' && ch <= 'Z') return ch - 'A' + 1;
  if (ch >= '1' && ch <= '9') return ch - '1' + 27;
  switch (ch) {
    case '0': return 36; case '!': return 37; case '@': return 38; case '#': return 39;
    case '$': return 40; case '(': return 41; case ')': return 42; case '-': return 44;
    case '+': return 46; case '&': return 47; case '=': return 48; case ';': return 49;
    case ':': return 50; case '\'': return 52; case '"': return 53; case '%': return 54;
    case ',': return 55; case '.': return 56; case '/': return 59; case '?': return 60;
  }
  return 0;
}
char codeToText(uint8_t k) {     // for the settings page preview only
  if (k >= 1 && k <= 26) return 'A' + k - 1;
  if (k >= 27 && k <= 35) return '1' + k - 27;
  if (k >= 63) return '#';
  const char* tbl = "0!@#$()_-_+&=;:_'\"%,.__/?_o";   // codes 36..62, _ = unused code
  if (k >= 36 && k <= 62) { char c = tbl[k - 36]; return c == '_' ? ' ' : c; }
  return ' ';
}

// ---------------- the Note ----------------
uint8_t board[ROWS][COLS];   // last message received (what GET returns)
uint8_t shown[ROWS][COLS];   // what is drawn (differs from board during a transition)
bool seam[ROWS][COLS];       // cells that flipped on this step: drawn with a dark "flap" line
bool noteMode = false;
bool holdArmed = false;
unsigned long holdStart = 0, holdMs = 0;

bool noteOnTop();
bool wmOn = false;           // the last message came from the Send a message page (drawn in its own font, not on tiles)
uint8_t noteTextPal = 1;     // the colour of the letters on the tiles: P_TEXT, or the one chosen for a message sent as a Vestaboard
void drawWebMsg();
void drawNote() {
  if (!noteOnTop()) return;   // a scoreboard, timer or alarm has the screen
  if (wmOn) { drawWebMsg(); return; }
  canvas.fillScreen(P_OFF);
  for (int r = 0; r < ROWS; r++) {
    for (int c = 0; c < COLS; c++) {
      uint8_t code = shown[r][c];
      int x0 = OX + c * CW, y0 = OY + r * CH;
      if (code >= 63 && code <= 71) {                 // colour tile: fills the cell, 1 px gap
        uint8_t p = P_OFF; bool checker = false;
        switch (code) {
          case 63: p = P_RED; break;     case 64: p = P_ORANGE; break; case 65: p = P_YELLOW; break;
          case 66: p = P_GREEN; break;   case 67: p = P_DIMGREEN; checker = true; break;
          case 68: p = P_DIMRED; checker = true; break;
          case 69: case 71: p = P_WHITE; break;   // 70 black stays off
        }
        for (int y = 0; y < CH - 1; y++)
          for (int x = 0; x < CW - 1; x++)
            if (!checker || ((x + y) & 1) == 0) canvas.drawPixel(x0 + x, y0 + y, p);
      } else {                                         // letter (empty tiles are off on red/green panels)
        const uint8_t* g = GLYPH[code < 63 ? code : 0];
        int gx = x0 + (CW - 1 - 5) / 2, gy = y0 + (CH - 1 - 7) / 2;
        for (int col = 0; col < 5; col++)
          for (int row = 0; row < 7; row++)
            if (g[col] >> row & 1) canvas.drawPixel(gx + col, gy + row, noteTextPal);
      }
      if (seam[r][c]) canvas.drawFastHLine(x0, y0 + (CH - 1) / 2, CW - 1, P_OFF);
    }
  }
  present(true);
}

// ---- transitions ("strategy") ----
bool revealing = false;
uint8_t groupOf[ROWS][COLS];
int nGroups = 0, revealed = 0, revealStepMs = 60, revealStepSize = 1;
unsigned long nextReveal = 0;

bool setupStrategy(const String& s) {
  if (s == "column")              { for (int r = 0; r < ROWS; r++) for (int c = 0; c < COLS; c++) groupOf[r][c] = c; nGroups = COLS; }
  else if (s == "reverse-column") { for (int r = 0; r < ROWS; r++) for (int c = 0; c < COLS; c++) groupOf[r][c] = COLS - 1 - c; nGroups = COLS; }
  else if (s == "edges-to-center") {   // columns 0,14,1,13,2,12... one at a time (same order as vesta_emu.py)
    for (int c = 0; c < COLS; c++) { int k = min(c, COLS - 1 - c); int g = 2 * k + (c > COLS - 1 - c ? 1 : 0);
      for (int r = 0; r < ROWS; r++) groupOf[r][c] = g; }
    nGroups = COLS;
  }
  else if (s == "row")      { for (int r = 0; r < ROWS; r++) for (int c = 0; c < COLS; c++) groupOf[r][c] = r; nGroups = ROWS; }
  else if (s == "diagonal") { for (int r = 0; r < ROWS; r++) for (int c = 0; c < COLS; c++) groupOf[r][c] = r + c; nGroups = ROWS + COLS - 1; }
  else if (s == "random") {
    uint8_t order[ROWS * COLS];
    for (int i = 0; i < ROWS * COLS; i++) order[i] = i;
    for (int i = ROWS * COLS - 1; i > 0; i--) { int j = esp_random() % (i + 1); uint8_t t = order[i]; order[i] = order[j]; order[j] = t; }
    for (int i = 0; i < ROWS * COLS; i++) groupOf[order[i] / COLS][order[i] % COLS] = i;
    nGroups = ROWS * COLS;
  }
  else return false;
  return true;
}

void serviceReveal() {
  if (!revealing || (long)(millis() - nextReveal) < 0) return;
  nextReveal = millis() + revealStepMs;
  revealed += revealStepSize;
  for (int r = 0; r < ROWS; r++) for (int c = 0; c < COLS; c++)
    if (groupOf[r][c] < revealed) shown[r][c] = board[r][c];
  if (revealed >= nGroups) revealing = false;
  drawNote();
}

// ---- flap flips (TurboDMD option, for messages without a strategy) ----
const uint8_t DRUM[] = {0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,
                        27,28,29,30,31,32,33,34,35,36,37,38,39,40,41,42,44,46,47,48,49,50,52,53,54,55,56,59,60,62,
                        63,64,65,66,67,68,69,70,71};
const int DRUM_N = sizeof(DRUM);
int drumPos(uint8_t code) { for (int i = 0; i < DRUM_N; i++) if (DRUM[i] == code) return i; return -1; }

bool flipping = false;
int8_t flipDelay[ROWS][COLS];
unsigned long nextFlip = 0;

void startFlips() {
  for (int r = 0; r < ROWS; r++) for (int c = 0; c < COLS; c++) {
    seam[r][c] = false;
    if (shown[r][c] == board[r][c]) continue;
    int from = drumPos(shown[r][c]), to = drumPos(board[r][c]);
    if (to < 0) to = 0;              // unused codes are drawn blank: flip to blank, then swap in
    if (from < 0) { from = 0; shown[r][c] = 0; }
    int dist = (to - from + DRUM_N) % DRUM_N;
    if (dist > flipSteps) shown[r][c] = DRUM[(to - flipSteps + DRUM_N) % DRUM_N];   // skip ahead: keep it brisk
    flipDelay[r][c] = c + (esp_random() % 3);   // ripple from left to right
  }
  flipping = true; nextFlip = millis();
}

void serviceFlips() {
  if (!flipping || (long)(millis() - nextFlip) < 0) return;
  nextFlip = millis() + flipMs;
  bool busy = false;
  for (int r = 0; r < ROWS; r++) for (int c = 0; c < COLS; c++) {
    seam[r][c] = false;
    if (shown[r][c] == board[r][c]) continue;
    busy = true;
    if (flipDelay[r][c] > 0) { flipDelay[r][c]--; continue; }
    int to = drumPos(board[r][c]), at = drumPos(shown[r][c]);
    if (to < 0 && at == 0) { shown[r][c] = board[r][c]; continue; }   // blank reached: unused code, done
    shown[r][c] = DRUM[(max(at, 0) + 1) % DRUM_N];
    seam[r][c] = shown[r][c] != board[r][c];
  }
  if (!busy) flipping = false;
  drawNote();
}

// ---------------- clock ----------------
bool timeValid() { return time(nullptr) > 1700000000; }

// The clock is drawn in Run 18: ready-drawn digits 18 lights high, a colon, and small A, P and M
// that sit on the bottom line. Two dark columns between characters. No date (2.3.0).
int run18Index(char c) { return c >= '0' && c <= '9' ? c - '0' : c == ':' ? 10 : c == 'A' ? 11 : c == 'P' ? 12 : c == 'M' ? 13 : -1; }
int run18Width(const char* s) {
  int w = 0;
  for (; *s; s++) { int i = run18Index(*s); if (i >= 0) w += pgm_read_byte(&RUN18_W[i]) + 2; }
  return max(0, w - 2);
}
void run18Draw(const char* s, int x, int y, uint8_t shade, bool hideColon) {
  for (; *s; s++) {
    int i = run18Index(*s); if (i < 0) continue;
    int w = pgm_read_byte(&RUN18_W[i]);
    if (!(i == 10 && hideColon))
      for (int r = 0; r < 18; r++) {
        uint32_t bits = pgm_read_dword(&RUN18_R[i][r]);
        for (int c = 0; c < w; c++) if (bits >> (31 - c) & 1) canvas.drawPixel(x + c, y + r, shade);
      }
    x += w + 2;
  }
}
// ---- the Clock page's choices (2.5.0) ----
// Font: Run and Bold are ready-drawn at 15 and 18 lights. Arcade, Silkscreen and Terminal are the message
// fonts, offered only at the sizes that land on the lights (their own size, doubled or trebled), so
// nothing is ever smoothed. A time too wide for the panel at the size picked is drawn one size down.
const int CLOCK_FONT_N = 5, CLOCK_COL_N = 6;
const char* const CLOCK_FONT_KEY[CLOCK_FONT_N]  = {"run", "bold", "arcade", "silkscreen", "terminal"};
const char* const CLOCK_FONT_NAME[CLOCK_FONT_N] = {"Run", "Bold", "Arcade", "Silkscreen", "Terminal"};
const uint8_t CLOCK_SIZES[CLOCK_FONT_N][3]      = {{15, 18, 0}, {15, 18, 0}, {8, 16, 24}, {8, 16, 24}, {16, 32, 0}};
const char* const CLOCK_COL_KEY[CLOCK_COL_N]    = {"red", "green", "amber", "fire", "traffic", "meadow"};
const char* const CLOCK_COL_NAME[CLOCK_COL_N]   = {"Red", "Green", "Amber", "Fire", "Traffic lights", "Meadow"};
const char* const CLOCK_COL_CSS[CLOCK_COL_N]    = {"#ff0000", "#00cc00", "#ffcc00", "linear-gradient(0deg,#c00000,#ff6600,#ffcc00)",   // as the web page shows them
                                                   "linear-gradient(90deg,#ff0000,#ffcc00,#00cc00)", "linear-gradient(0deg,#00cc00,#b4e600)"};
int clockNearestSize(int font, int size) {
  font = constrain(font, 0, CLOCK_FONT_N - 1);
  int best = CLOCK_SIZES[font][0];
  for (int i = 0; i < 3; i++) { int v = CLOCK_SIZES[font][i]; if (v && abs(v - size) < abs(best - size)) best = v; }
  return best;
}
// One light of the clock, counted from the left and the top of the digits (w wide, h high) -> its colour
void clockRG(int col, int i, int j, int w, int h, uint8_t& r, uint8_t& g) {
  if (colCustom(col)) { r = col >> 8 & 255; g = col & 255; return; }
  int up = h > 1 ? (h - 1 - j) * 255 / (h - 1) : 255, across = w > 1 ? i * 510 / (w - 1) : 0;    // 0..255 bottom to top, 0..510 left to right
  switch (col) {
    case 1:  r = 0; g = 255; break;                                                            // green
    case 2:  r = 255; g = 255; break;                                                          // amber: red and green together
    case 3:  r = 200 + up * 55 / 255; g = up; break;                                           // fire: red at the bottom, amber at the top
    case 4:  r = across <= 255 ? 255 : 510 - across; g = across <= 255 ? across : 255; break;  // traffic lights: red, amber, green
    case 5:  r = up * 180 / 255; g = 255; break;                                               // meadow: green at the bottom, yellow-green at the top
    default: r = 255; g = 0;                                                                   // red
  }
}
struct WFace; WFace wmFace(int font, int size); int wmTextW(const WFace& f, const String& s); int wmCharW(const WFace& f, char c);
void wmDrawLine(const WFace& f, const String& s, int x, int y, int clipW);
typedef void (*WmPlotFn)(int x, int y); extern WmPlotFn wmPlot;
uint8_t clockMask[32][16];                    // the time, one bit a light, drawn from the top left
void clockPlot(int x, int y) { if (x >= 0 && x < 128 && y >= 0 && y < 32) clockMask[y][x >> 3] |= 0x80 >> (x & 7); }
void clockMaskText(const char* s, int font, int size, bool hideColon) {
  memset(clockMask, 0, sizeof(clockMask));
  if (font <= 1) {
    const CFont& f = CLOCK_FONTS[font * 2 + (size == 15 ? 1 : 0)];
    int x = 0;
    for (; *s; s++) {
      int i = run18Index(*s); if (i < 0) continue;
      int w = pgm_read_byte(&f.w[i]);
      if (!(i == 10 && hideColon))
        for (int r = 0; r < f.h; r++) {
          uint32_t bits = pgm_read_dword(&f.rows[i * f.h + r]);
          for (int c = 0; c < w; c++) if (bits >> (31 - c) & 1) clockPlot(x + c, r);
        }
      x += w + 2;
    }
    return;
  }
  int scale = font == 4 ? size / 16 : size / 8;
  WFace f = {font == 2 ? &F_ARCADE : font == 3 ? &F_SILK : &F_TERM16, (uint8_t)constrain(scale, 1, 3), 1};
  String t = s;
  while (f.scale > 1 && wmTextW(f, t) > 128) f.scale--;                    // 12:00PM in a wide font: one size down
  if (hideColon && wmCharW(f, ':') == wmCharW(f, ' ')) t.replace(":", " ");
  WmPlotFn was = wmPlot; wmPlot = clockPlot;
  wmDrawLine(f, t, 0, 0, 128);
  wmPlot = was;
}
// The clock as the panel shows it: the time in the middle, in its colour, on black.
// out = 4096 bytes (red level << 4 | green level) for the web page's picture, or nullptr to light the panel.
void clockPaint(uint8_t* out, const char* text, int font, int size, int col, bool hideColon) {
  size = clockNearestSize(font, size);
  clockMaskText(text, font, size, false);
  int x0 = 128, x1 = -1, y0 = 32, y1 = -1;                                 // where the digits are (measured with the colon lit, so a blink moves nothing)
  for (int y = 0; y < 32; y++) for (int x = 0; x < 128; x++) if (clockMask[y][x >> 3] & (0x80 >> (x & 7))) { x0 = min(x0, x); x1 = max(x1, x); y0 = min(y0, y); y1 = max(y1, y); }
  if (hideColon) clockMaskText(text, font, size, true);
  int w = x1 - x0 + 1, h = y1 - y0 + 1, ox = (128 - w) / 2, oy = (32 - h) / 2;
  for (int y = 0; y < 32; y++) for (int x = 0; x < 128; x++) {
    int i = x - ox, j = y - oy; uint8_t r = 0, g = 0;
    if (x1 >= 0 && i >= 0 && i < w && j >= 0 && j < h && (clockMask[y0 + j][(x0 + i) >> 3] & (0x80 >> ((x0 + i) & 7)))) clockRG(col, i, j, w, h, r, g);
    if (out) out[y * 128 + x] = (r & 0xF0) | (g >> 4); else putPixel(x, y, r, g);
  }
  if (!out) dma->flipDMABuffer();
}
String clockText(bool h24) {              // 21:36, or 9:36PM
  time_t now = time(nullptr); struct tm t; localtime_r(&now, &t);
  char hm[10]; snprintf(hm, sizeof(hm), h24 ? "%02d:%02d" : "%d:%02d", h24 ? t.tm_hour : ((t.tm_hour + 11) % 12 + 1), t.tm_min);
  if (!h24) strcat(hm, t.tm_hour < 12 ? "AM" : "PM");
  return String(hm);
}
void drawClock() {
  canvas.fillScreen(0);
  if (!timeValid()) {
    canvas.setTextSize(1); canvas.setCursor(40, 12); canvas.setTextColor(15); canvas.print("TURBODMD");
    canvas.setCursor(19, 22); canvas.setTextColor(6);
    canvas.print(WiFi.isConnected() ? "GETTING TIME..." : "WIFI...");
    present(false); return;
  }
  clockPaint(nullptr, clockText(clock24).c_str(), clockFont, clockSize, clockCol, time(nullptr) % 2);   // the colon blinks, keeping its place
}

// ---------------- animations from microSD ----------------
// Two kinds of card work:
//  - a TurboDMD card: FAT32 with /anim/names.txt and /anim/NNNN.rda (made by the TurboDMD card maker or rundmd_card.py):
//      RDA1, from a Run-DMD card: 16 shades, drawn in the clock's colour
//      RDA2 (2.23.1), from TurboDMD Colour: "RDA2", frames (2 bytes, low first), 2 spare; then for each frame its time in
//      ms (2 bytes) and 4096 lights, left to right and down, each red * 16 + green (0 to 15). Always in its own colours.
//  - an original Run-DMD card, used as it is. It has no file system, so it is read block by block:
//      sector 0      "DGD" header, image version at byte 0x1EF (e.g. "B134")
//      sector 100+n  directory entry n: [0:2] index (big-endian), [2] enabled, [3] frames,
//                    [4:8] start sector (big-endian), [8] playlist steps, [20:] name
//      start sector  playlist (frame number 1-based, duration) pairs; frame k at start+1+4k (2048 bytes)
// The Run-DMD card is only ever READ (no write call anywhere), so it still works in the old board.
CardKind cardKind = KIND_NONE;
bool sdOk = false;                    // a card with animations we can play (either kind)
std::vector<uint16_t> enabledAnims;   // indexes allowed in the random rotation
int animTotal = 0;
uint8_t rawDrv = 0xFF;                // disk number while reading a Run-DMD card
uint32_t rawSectors = 0;              // card size in 512-byte sectors
String cardVersion;                   // Run-DMD card version, e.g. "B237|CUSTOM"
const uint32_t RD_DIR = 100;          // first directory sector on a Run-DMD card
const int RD_MAX_ANIMS = 8000;        // safety limit for the directory scan
uint8_t secBuf[512];

struct Player {
  bool active = false;
  bool raw = false;                   // playing from a Run-DMD card
  bool rg = false;                    // an RDA2 file, with red and green of its own
  File f;
  uint32_t rawStart = 0;              // playlist sector (frames follow it)
  uint16_t frames = 0, steps = 0, step = 0;
  uint8_t list[512];
  unsigned long nextAt = 0;
  String name;
} player;

bool rawRead(uint32_t sector, uint8_t* buf) {
  if (rawDrv == 0xFF || (rawSectors && sector >= rawSectors)) return false;
  return sd_read_raw(rawDrv, buf, sector);
}

// Read directory entry at position pos. False at the end of the directory or on a read error.
bool rdEntry(uint32_t pos, RdEntry& e) {
  if (!rawRead(RD_DIR + pos, secBuf)) return false;
  bool any = false;
  for (int i = 0; i < 64; i++) if (secBuf[i]) { any = true; break; }
  if (!any) return false;
  e.index = (secBuf[0] << 8) | secBuf[1];
  e.enabled = secBuf[2] != 0;
  e.frames = secBuf[3];
  e.start = ((uint32_t)secBuf[4] << 24) | ((uint32_t)secBuf[5] << 16) | ((uint32_t)secBuf[6] << 8) | secBuf[7];
  e.steps = secBuf[8];
  int n = 0;
  while (n < 43 && secBuf[20 + n] >= 32 && secBuf[20 + n] < 127) { e.name[n] = secBuf[20 + n]; n++; }
  e.name[n] = 0;
  return true;
}

// Does the entry point at real animation data inside the card?
bool rdValid(const RdEntry& e, uint32_t pos) {
  return e.index > 0 && e.frames > 0 && e.steps > 0 && e.start > RD_DIR + pos &&
         (!rawSectors || e.start + 1 + (uint32_t)e.frames * 4 <= rawSectors);
}

// Is the card in the slot an original Run-DMD card? Called after SD.begin() failed
// (a Run-DMD card has no file system, so SD.begin() can't mount it).
bool openRunDmdCard() {
  rawDrv = sdcard_init(PIN_SD_CS, &SPI, 20000000);
  if (rawDrv == 0xFF) return false;
  rawSectors = sdcard_num_sectors(rawDrv);
  if (sd_read_raw(rawDrv, secBuf, 0) && memcmp(secBuf, "DGD", 3) == 0) {
    char v[17]; int n = 0;
    while (n < 16 && secBuf[0x1EF + n] >= 32 && secBuf[0x1EF + n] < 127) { v[n] = secBuf[0x1EF + n]; n++; }
    while (n > 0 && (v[n - 1] == '|' || v[n - 1] == ' ')) n--;   // "B237|CUSTOM|" -> "B237|CUSTOM"
    v[n] = 0; cardVersion = v;
    return true;
  }
  sdcard_uninit(rawDrv); rawDrv = 0xFF; rawSectors = 0;
  return false;
}

void loadRunDmdIndex() {
  enabledAnims.clear(); animTotal = 0;
  uint32_t firstData = 0xFFFFFFFF;    // the directory ends before the first animation's data
  RdEntry e;
  for (uint32_t pos = 0; pos < RD_MAX_ANIMS && RD_DIR + pos < firstData; pos++) {
    if (!rdEntry(pos, e)) break;
    if ((pos & 255) == 255) delay(1);
    if (!rdValid(e, pos)) continue;
    animTotal++;
    if (e.start < firstData) firstData = e.start;
    if (e.enabled) enabledAnims.push_back(e.index);
  }
}

// Find the directory entry for an animation index (normally at position index-1)
bool rdFind(int index, RdEntry& e) {
  if (index < 1) return false;
  if (rdEntry(index - 1, e) && e.index == index && rdValid(e, index - 1)) return true;
  for (uint32_t pos = 0; pos < RD_MAX_ANIMS; pos++) {
    if (!rdEntry(pos, e)) return false;
    if (e.index == index) return rdValid(e, pos);
  }
  return false;
}

void loadAnimIndex() {
  if (cardKind == KIND_RUNDMD) { loadRunDmdIndex(); return; }
  enabledAnims.clear(); animTotal = 0;
  File n = SD.open("/anim/names.txt");
  if (!n) return;
  while (n.available()) {
    String l = n.readStringUntil('\n');
    int c1 = l.indexOf(','), c2 = l.indexOf(',', c1 + 1);
    if (c1 < 0 || c2 < 0) continue;
    animTotal++;
    if (l.substring(c1 + 1, c2).toInt()) enabledAnims.push_back(l.substring(0, c1).toInt());
  }
  n.close();
}

int findAnimByName(const String& want) {
  String w = want; w.trim(); w.toUpperCase();
  int found = -1;
  if (cardKind == KIND_RUNDMD) {
    RdEntry e;
    for (uint32_t pos = 0; pos < RD_MAX_ANIMS; pos++) {
      if (!rdEntry(pos, e)) break;
      if ((pos & 255) == 255) delay(1);
      if (!rdValid(e, pos)) continue;
      String nm = e.name; nm.toUpperCase();
      if (nm == w) return e.index;
      if (found < 0 && nm.startsWith(w)) found = e.index;   // first prefix match as fallback
    }
    return found;
  }
  File n = SD.open("/anim/names.txt");
  if (!n) return -1;
  while (n.available()) {
    String l = n.readStringUntil('\n'); l.trim();
    int c1 = l.indexOf(','), c2 = l.indexOf(',', c1 + 1);
    if (c2 < 0) continue;
    String nm = l.substring(c2 + 1); nm.toUpperCase();
    if (nm == w) { found = l.substring(0, c1).toInt(); break; }
    if (found < 0 && nm.startsWith(w)) found = l.substring(0, c1).toInt();   // first prefix match as fallback
  }
  n.close();
  return found;
}

void stopAnimation() { if (player.f) player.f.close(); player.active = false; player.raw = false; player.rg = false; }

bool startAnimation(int index) {
  if (!sdOk) return false;
  stopAnimation();
  if (cardKind == KIND_RUNDMD) {
    RdEntry e;
    if (!rdFind(index, e) || !rawRead(e.start, player.list)) return false;
    player.raw = true; player.rawStart = e.start;
    player.frames = e.frames; player.steps = e.steps;   // at most 255 steps = 510 bytes, fits the sector read
    player.step = 0; player.nextAt = millis(); player.active = true;
    player.name = e.name;
    return true;
  }
  char path[24]; snprintf(path, sizeof(path), "/anim/%04d.rda", index);
  File f = SD.open(path);
  if (!f) return false;
  uint8_t hdr[8];
  if (f.read(hdr, 8) != 8 || (memcmp(hdr, "RDA1", 4) && memcmp(hdr, "RDA2", 4))) { f.close(); return false; }
  if (hdr[3] == '2') {
    player.frames = player.steps = hdr[4] | (hdr[5] << 8); player.rg = true;
    player.f = f; player.step = 0; player.nextAt = millis(); player.active = true; player.name = String(index);
    return true;
  }
  player.frames = hdr[4] | (hdr[5] << 8);
  player.steps  = min((int)(hdr[6] | (hdr[7] << 8)), 256);
  f.read(player.list, player.steps * 2);
  player.f = f; player.step = 0; player.nextAt = millis(); player.active = true;
  player.name = String(index);
  return true;
}

String cardText() {
  if (cardKind == KIND_RUNDMD) return "Run-DMD card" + (cardVersion.length() ? " " + cardVersion : String(""));
  if (cardKind == KIND_TURBO) return "TurboDMD card";
  return "not found";
}

uint8_t frameBuf[2048];
void showCurrent();

void serviceAnimation() {
  if (!player.active || (long)(millis() - player.nextAt) < 0) return;
  if (player.step >= player.steps) { stopAnimation(); showCurrent(); return; }
  if (player.rg) {                                  // the lights go straight into the canvas, one byte each
    uint8_t t[2];
    if (player.f.read(t, 2) != 2 || player.f.read(canvas.getBuffer(), W * H) != W * H) { stopAnimation(); showCurrent(); return; }
    cornerPrepare(); rgFrame = true; present(false); rgFrame = false; cornerOff();
    player.nextAt = millis() + (unsigned long)max(t[0] | t[1] << 8, 15) * 100 / max(animSpeedPct, 10);
    player.step++;
    return;
  }
  uint8_t fno = player.list[player.step * 2], dur = player.list[player.step * 2 + 1];
  if (fno >= 1 && fno <= player.frames && player.raw) {
    uint32_t sec = player.rawStart + 1 + (uint32_t)(fno - 1) * 4;
    for (int k = 0; k < 4; k++)
      if (!rawRead(sec + k, frameBuf + 512 * k)) { stopAnimation(); showCurrent(); return; }
    uint8_t* buf = canvas.getBuffer();
    for (int i = 0; i < 2048; i++) { buf[2 * i] = frameBuf[i] >> 4; buf[2 * i + 1] = frameBuf[i] & 15; }
    cornerPrepare(); present(false); cornerOff();
  } else if (fno >= 1 && fno <= player.frames) {
    // file layout: 8-byte header, 2*steps playlist bytes, then frames of 2048 bytes
    uint32_t hdrSteps = player.f.size() - (uint32_t)player.frames * 2048 - 8;   // real playlist length in bytes
    player.f.seek(8 + hdrSteps + (uint32_t)(fno - 1) * 2048);
    player.f.read(frameBuf, 2048);
    uint8_t* buf = canvas.getBuffer();
    for (int i = 0; i < 2048; i++) { buf[2 * i] = frameBuf[i] >> 4; buf[2 * i + 1] = frameBuf[i] & 15; }
    cornerPrepare(); present(false); cornerOff();
  }
  unsigned long ms = (unsigned long)max((int)dur, 15) * 100 / max(animSpeedPct, 10);
  player.nextAt = millis() + ms;
  player.step++;
}

// ---------------- what is on screen ----------------
// Priority: test pattern > animation > Note > clock
unsigned long lastClockDraw = 0, lastRandomAnim = 0, testUntil = 0, lastOverlayDraw = 0;
bool testActive = false, overlayWas = false;
bool serviceInfo(); void drawInfo(); void endInfo(); bool infoShowing(); void redirectHome();
// =====================================================================
//  v1.2 features: timers, live info, Wi-Fi setup, updates
// =====================================================================

// ---------------- event log (Diagnostics page) ----------------
const int LOG_MAX = 40; String logLines[LOG_MAX]; int logStart = 0, logCount = 0;
void logEvent(const String& s) {
  char ts[24];
  time_t n = time(nullptr);
  if (n > 1700000000) { struct tm t; localtime_r(&n, &t); strftime(ts, sizeof(ts), "%d %b %H:%M:%S", &t); }
  else snprintf(ts, sizeof(ts), "+%lus", millis() / 1000);
  String line = String(ts) + "  " + s;
  Serial.println(line);
  if (logCount < LOG_MAX) logLines[(logStart + logCount++) % LOG_MAX] = line;
  else { logLines[logStart] = line; logStart = (logStart + 1) % LOG_MAX; }
}

// ---------------- small helpers ----------------
String upperAscii(const String& in, size_t maxLen) {   // panel font: plain ASCII, upper case
  String o;
  for (size_t i = 0; i < in.length() && o.length() < maxLen; i++) {
    char c = in[i];
    if (c >= 'a' && c <= 'z') c -= 32;
    if (c >= 32 && c < 127) o += c;
  }
  return o;
}
String jsonEsc(const String& s) { String o = s; o.replace("\\", "\\\\"); o.replace("\"", "\\\""); return o; }
// Text in the info palette, size 1 (6 px per character). align: 0 left, 1 centre, 2 right
void infoText(const String& s, int x, int y, uint8_t colour, int align = 0, int size = 1) {
  int w = (int)s.length() * 6 * size - size;
  if (align == 1) x = (W - w) / 2; else if (align == 2) x = W - w - x - (y < cornerH ? cornerW : 0);   // stops short of the always-on clock
  canvas.setTextSize(size); canvas.setTextColor(colour); canvas.setCursor(x, y); canvas.print(s);
}

// ---------------- feature switches ----------------
bool featTimer, featWeather, featNews, featFootball, featCountdown, featSpotify;
bool featFeed;            // data feed pieces over MQTT (shared-contract.md section 3)
bool useHa = false;       // the Home Assistant feeds are switched on (their own page has the switch)
String feedSeen = "\n";         // 2.5.0: every reading the board has met ("\nm:lexus.battery\n"); one it has not met arrives switched off
unsigned long feedLearnEnd = 0; bool feedLearnSet = false;   // an upgraded board learns the readings it already shows for ten minutes
String feedGroupsOff = "\n", feedItemsOff = "\n";   // readings switched off on the Feeds pages: "\nm:lexus\n", "\nm:lexus.odometer\n"
String feedPrefix;        // the topic the pieces are read from: <feedPrefix>/<item id>
#define FEED_DEFAULT_PREFIX "mintyserver/feed/turbodmd"
// Send a message (2.3.0): the choices last used
int wmSetFont = 1, wmSetSize = 1, wmSetCol = 2;   // Arcade, Medium, amber
int wmHoldN = 30, wmHoldUnit = 0;                 // "Display message for": a number and 0 minutes, 1 hours, 2 until I change it
// Send as (2.6.0): 0 DMD, 1 Vestaboard. For Vestaboard: its transition and text colour as last chosen.
// (Virtual flip flaps is flipEffect and the minutes are holdMin.)
int wmSetAs = 0, vbSetStrat = 0, vbSetCol = 0;
bool setupDone = false;                           // 2.8.0: a home Wi-Fi network was picked in the setup: say so once it is joined (kept over the restart)
// Live info settings
String wxLat, wxLon, wxPlace;
String newsUrl;
int newsCol = 2, cdCol = 2, spotCol = 2;      // 2.22.0: the colours of the feeds' text (WM_COL_KEY), chosen on their pages
String fbKey; bool fbOn = false;                  // football-data.org key; fbOn: the football button on Home was pressed (2.10.1)
String cdName, cdDate;    // countdown to a date (YYYY-MM-DD)
// The broker Mintyserver sends its readings to (MQTT)
String mqHost, mqUser, mqPass; int mqPort;
bool mqttWanted() { return featFeed && mqHost.length() > 0; }
// Home Assistant, read over the home network (2.10.0)
String haUrl, haToken; bool haLinked = false;
bool spotBar = true;                     // Now playing: with the time bar? (the switch on the Spotify page)
bool spotM = true, spotH = false;        // the Spotify row on the Mintyserver and Home Assistant pages: is its button on Home? (2.10.1)
// Spotify asked directly (2.19.0): the Client ID of the owner's own Spotify app, the sign-in, and when it was given
String spotId, spotToken; uint32_t spotAt = 0;
String haOn = "\n";                    // the readings switched on: "\nsensor.hall_temperature\n"
String haNames = "\n";                 // names typed for the panel: "\nsensor.hall_temperature=HALL\n"
String haGone = "\n", haKindsGone = "\n";   // taken off the list with the bin: short codes of the readings, and groups by name
bool haReady() { return useHa && haLinked && haUrl.length() && haToken.length(); }
// Updates
String updateUrl; bool updateVerify;
extern bool autoUpdate;
// Board password + Wi-Fi (set in the setup hotspot)
String adminPass, wifiSsid, wifiPass;

void saveFeatures();
void upgradeTo210();
void loadFeatures() {
  prefs.begin("runboard", true);
  featTimer    = false;                               // Timers went in 2.2.0
  featWeather  = prefs.getBool("fWx", false);
  featNews     = prefs.getBool("fNews", false);
  featFootball = prefs.getBool("fFoot", false);
  bool before210 = !prefs.isKey("bltOn");             // saved by 2.9.1 or older (or never)
  bool allOff  = !prefs.getBool("bltOn", true);       // 2.10.0 to 2.16.0 had one switch for all the built-in feeds together
  featCountdown= prefs.getBool("fCount", false);
  featFeed     = prefs.getBool("fFeed", false);
  feedPrefix   = prefs.getString("feedPfx", FEED_DEFAULT_PREFIX);
  alwaysClock = prefs.getBool("aClock", true); clockLarge = prefs.getBool("cLarge", false); clockAdapt = prefs.getBool("cAdapt", false);
  miniCol = colSane(prefs.getInt("miniCol", 0), 4); newsCol = colSane(prefs.getInt("newsCol", 2), 4); cdCol = colSane(prefs.getInt("cdCol", 2), 4); spotCol = colSane(prefs.getInt("spotCol", 2), 4);
  { int h = prefs.getInt("useHa", -1); useHa = h < 0 ? (prefs.getBool("fMqtt", false) && !featFeed) : h > 0; }   // before 2.2.0: a broker without the Mintyserver feed meant Home Assistant
  haUrl = prefs.getString("haUrl", ""); haToken = prefs.getString("haToken", ""); haLinked = prefs.getBool("haLinked", false);
  spotBar = prefs.getBool("spotBar", true); spotM = prefs.getBool("spotM", true); spotH = prefs.getBool("spotH", haLinked);      // 2.10.0 had the button without a switch
  haOn = prefs.getString("haOn", "\n"); haNames = prefs.getString("haNames", "\n"); haGone = prefs.getString("haGone", "\n"); haKindsGone = prefs.getString("haGGone", "\n");
  for (String* l : {&haOn, &haNames, &haGone, &haKindsGone}) if (!l->startsWith("\n")) *l = "\n";
  feedGroupsOff = prefs.getString("fdGOff", "\n"); feedItemsOff = prefs.getString("fdIOff", "\n");
  feedSeen = prefs.getString("fdSeen", "\n"); if (!feedSeen.startsWith("\n")) feedSeen = "\n";
  if (!feedGroupsOff.startsWith("\n")) feedGroupsOff = "\n"; if (!feedItemsOff.startsWith("\n")) feedItemsOff = "\n";
  wmSetFont = constrain(prefs.getInt("wmFont", 1), 0, 3); wmSetSize = constrain(prefs.getInt("wmSize", 1), 0, 2);
  wmSetCol = colSane(prefs.getInt("wmCol", 2), 4);
  wmHoldN = constrain(prefs.getInt("wmHoldN", 30), 1, 999); wmHoldUnit = constrain(prefs.getInt("wmHoldU", 0), 0, 2);
  wmSetAs = constrain(prefs.getInt("wmAs", 0), 0, 1); vbSetStrat = constrain(prefs.getInt("vbStrat", 0), 0, 5); vbSetCol = colSane(prefs.getInt("vbCol", 0), 3);
  noteFollow   = prefs.getBool("nfollow", true);
  wxLat        = prefs.getString("wxLat", "51.51");
  wxLon        = prefs.getString("wxLon", "-0.13");
  wxPlace      = prefs.getString("wxPlace", "LONDON");
  newsUrl      = prefs.getString("newsUrl", "https://feeds.bbci.co.uk/news/rss.xml");
  fbKey        = prefs.getString("fbKey", "");
  featSpotify = prefs.getBool("fSpot", false); spotId = prefs.getString("spotId", ""); spotToken = prefs.getString("spotTok", ""); spotAt = (uint32_t)prefs.getInt("spotAt", 0);
  fbOn         = prefs.getBool("fbOn", false);
  cdName       = prefs.getString("cdName", "CHRISTMAS");
  cdDate       = prefs.getString("cdDate", "2027-12-25");
  mqHost       = prefs.getString("mqHost", "");
  mqPort       = prefs.getInt("mqPort", 1883);
  mqUser       = prefs.getString("mqUser", "");
  mqPass       = prefs.getString("mqPass", "");
  updateUrl    = prefs.getString("updUrl", DEFAULT_UPDATE_URL);
  bool movedUrl = updateUrl == OLD_UPDATE_URL;
  if (movedUrl) updateUrl = DEFAULT_UPDATE_URL;                      // move boards off the old address
  hostName     = prefs.getString("host", DEFAULT_HOSTNAME);
  tzName       = prefs.getString("tz", "Europe/London");
  updateVerify = prefs.getBool("updVerify", true);
  autoUpdate   = prefs.getBool("autoUpd", true);
  adminPass    = prefs.getString("apass", ADMIN_PASS);
  wifiSsid     = prefs.getString("wssid", ""); setupDone = prefs.getBool("wnew", false);
  wifiPass     = prefs.getString("wpass", "");
  static const char* const GONE[] = {"fStock", "stIdx", "stShr", "fbComps", "fbTeams", "fbOnly", "fbGoals",      // 2.10.0 only: the stock market, and choosing competitions and teams
                                     "wmRecent",                                                               // 2.13.0 and 2.14.0: recent messages
                                     "splOn", "splSecs"};                                                      // 2.3.0 to 2.22.0: the splash screen off, or for another length
  bool hadGone = false; for (auto k : GONE) hadGone |= prefs.isKey(k);
  prefs.end();
  if (!hostName.length()) hostName = DEFAULT_HOSTNAME;
  if (hadGone) {
    prefs.begin("runboard", false);
    for (auto k : GONE) if (prefs.isKey(k)) prefs.remove(k);
    prefs.end();
  }
  if (before210) upgradeTo210();
  if (allOff) { featWeather = featNews = featFootball = featCountdown = fbOn = false; saveFeatures(); }     // it was OFF and none of them showed: each of them is OFF now
  if (movedUrl) saveFeatures();     // store the new address too (1.2.4 only changed it in memory, every start)
}
// 2.10.0: no UK trains, one fixed set of feed colours, and Home Assistant read directly (it has to be linked again). Does nothing to a new board.
void upgradeTo210() {
  if (mqHost == "homeassistant.local" && !featFeed) mqHost = "";       // the old starting value, never filled in
  for (String* l : {&feedGroupsOff, &feedItemsOff, &feedSeen}) {       // what Home Assistant used to send has gone
    int at;
    while ((at = l->indexOf("\nh:")) >= 0) { int e = l->indexOf('\n', at + 1); *l = l->substring(0, at) + (e < 0 ? String("\n") : l->substring(e)); }
  }
  prefs.begin("runboard", false);
  for (const char* k : {"fTrain", "trKey", "trFrom", "trTo", "trBase", "fbTeam", "imono", "icol", "colUp", "fMqtt", "fTimer"}) if (prefs.isKey(k)) prefs.remove(k);
  prefs.end();
  saveFeatures();
}
void saveFeatures() {
  prefs.begin("runboard", false);
  prefs.putBool("bltOn", true);                       // still written: it tells 2.10.0 and later from what came before, and an older version put back looks at it
  prefs.putBool("fWx", featWeather);    prefs.putBool("fNews", featNews);
  prefs.putBool("fFoot", featFootball); prefs.putBool("fCount", featCountdown);
  prefs.putBool("fFeed", featFeed); prefs.putString("feedPfx", feedPrefix);
  prefs.putBool("aClock", alwaysClock); prefs.putBool("cLarge", clockLarge); prefs.putBool("cAdapt", clockAdapt);
  prefs.putInt("miniCol", miniCol); prefs.putInt("newsCol", newsCol); prefs.putInt("cdCol", cdCol); prefs.putInt("spotCol", spotCol);
  prefs.putInt("useHa", useHa ? 1 : 0); prefs.putString("fdGOff", feedGroupsOff); prefs.putString("fdIOff", feedItemsOff);
  prefs.putString("fdSeen", feedSeen); prefs.putInt("fdLearn", feedLearn);
  prefs.putString("haUrl", haUrl); prefs.putString("haToken", haToken); prefs.putBool("haLinked", haLinked); prefs.putBool("spotBar", spotBar); prefs.putBool("spotM", spotM); prefs.putBool("spotH", spotH);
  prefs.putString("haOn", haOn); prefs.putString("haNames", haNames); prefs.putString("haGone", haGone); prefs.putString("haGGone", haKindsGone);
  prefs.putBool("nfollow", noteFollow);
  prefs.putInt("wmFont", wmSetFont); prefs.putInt("wmSize", wmSetSize); prefs.putInt("wmCol", wmSetCol);
  prefs.putInt("wmHoldN", wmHoldN); prefs.putInt("wmHoldU", wmHoldUnit);
  prefs.putInt("wmAs", wmSetAs); prefs.putInt("vbStrat", vbSetStrat); prefs.putInt("vbCol", vbSetCol);
  prefs.putString("wxLat", wxLat); prefs.putString("wxLon", wxLon); prefs.putString("wxPlace", wxPlace);
  prefs.putString("newsUrl", newsUrl);
  prefs.putString("fbKey", fbKey); prefs.putBool("fbOn", fbOn);
  prefs.putBool("fSpot", featSpotify); prefs.putString("spotId", spotId); prefs.putString("spotTok", spotToken); prefs.putInt("spotAt", (int)spotAt);
  prefs.putString("cdName", cdName); prefs.putString("cdDate", cdDate);
  prefs.putString("mqHost", mqHost); prefs.putInt("mqPort", mqPort); prefs.putString("mqUser", mqUser); prefs.putString("mqPass", mqPass);
  prefs.putString("updUrl", updateUrl); prefs.putBool("updVerify", updateVerify);
  prefs.putBool("autoUpd", autoUpdate);
  prefs.putString("host", hostName); prefs.putString("tz", tzName);
  prefs.end();
}
void saveCredentials() {
  prefs.begin("runboard", false);
  prefs.putString("apass", adminPass); prefs.putString("wssid", wifiSsid); prefs.putString("wpass", wifiPass);
  prefs.end();
}

// ---------------- what owns the screen ----------------
// Priority: test > timer alarm > animation > running timer > Note > live info > clock.
// A message that arrives while a timer is showing pops up for POPUP_MS.
const unsigned long POPUP_MS = 15000;
unsigned long popupUntil = 0; bool popupOn = false;
bool popupActive() { return popupOn && (long)(millis() - popupUntil) < 0; }
bool timerOnScreen();
bool timerAlarmOn();
bool overlayActive() { return timerOnScreen(); }
bool noteOnTop() { return !timerAlarmOn() && (!overlayActive() || popupActive()); }
void wakeScreen(); bool screenDark(); String scheduleStatus(); void applyBrightness(bool force = false);

// ---------------- timers ----------------
struct Timer { bool running = false, paused = false; unsigned long endAt = 0, left = 0; String label; } timer;
unsigned long alarmUntil = 0; bool alarmOn = false; String alarmLabel;
const unsigned long ALARM_MS = 30000;
bool timerOnScreen() { return featTimer && timer.running; }
bool timerAlarmOn() { return alarmOn && (long)(millis() - alarmUntil) < 0; }
unsigned long timerLeftMs() {
  if (!timer.running) return 0;
  if (timer.paused) return timer.left;
  long l = (long)(timer.endAt - millis()); return l > 0 ? l : 0;
}
// "5" = 5 min, "5:30" = 5 min 30 s, "1:00:00" = 1 hour. Returns seconds, 0 if not understood.
long parseDuration(const String& s) {
  long parts[3] = {0, 0, 0}; int n = 0; bool any = false;
  for (size_t i = 0; i < s.length(); i++) {
    char c = s[i];
    if (c >= '0' && c <= '9') { parts[n] = parts[n] * 10 + (c - '0'); any = true; if (parts[n] > 100000) return 0; }
    else if (c == ':' || c == '.') { if (++n > 2) return 0; }
    else if (c != ' ') return 0;
  }
  if (!any) return 0;
  long t = n == 0 ? parts[0] * 60 : n == 1 ? parts[0] * 60 + parts[1] : parts[0] * 3600 + parts[1] * 60 + parts[2];
  return min(t, 24L * 3600);
}
String fmtClock(unsigned long secs) {
  char b[12]; unsigned long h = secs / 3600, m = secs / 60 % 60, s = secs % 60;
  if (h) snprintf(b, sizeof(b), "%lu:%02lu:%02lu", h, m, s); else snprintf(b, sizeof(b), "%lu:%02lu", m, s);
  return b;
}
void startTimer(long secs, const String& label) {
  if (secs <= 0) return;
  timer.running = true; timer.paused = false; timer.endAt = millis() + secs * 1000UL; timer.label = upperAscii(label, 21);
  alarmOn = false; stopAnimation(); testActive = false;
}
void stopTimer() { timer.running = false; alarmOn = false; }
void pauseTimer() {
  if (!timer.running) return;
  if (timer.paused) { timer.paused = false; timer.endAt = millis() + timer.left; }
  else { timer.left = timerLeftMs(); timer.paused = true; }
}
void drawTimer() {
  canvas.fillScreen(0);
  unsigned long secs = (timerLeftMs() + 999) / 1000;
  String t = fmtClock(secs);
  bool small = t.length() > 7;
  int size = small ? 2 : 3;
  bool blinkOff = timer.paused && (millis() / 500) % 2;
  if (!blinkOff) infoText(t, 0, timer.label.length() ? 0 : 4, secs <= 10 ? P_RED : P_TEXT, 1, size);
  if (timer.label.length()) infoText(timer.label, 0, 24, P_ORANGE, 1);
  present(true, true);
}
void drawAlarm() {
  canvas.fillScreen(0);
  bool on = (millis() / 400) % 2;
  if (on) { canvas.fillRect(0, 0, W, H, P_RED); }
  infoText("TIME'S UP", 0, 4, on ? P_OFF : P_TEXT, 1, 2);
  infoText(alarmLabel.length() ? alarmLabel : String(""), 0, 23, on ? P_OFF : P_ORANGE, 1);
  present(true, true);
}
void serviceTimer() {
  if (timer.running && !timer.paused && timerLeftMs() == 0) {
    timer.running = false; alarmOn = true; alarmUntil = millis() + ALARM_MS; alarmLabel = timer.label;
    stopAnimation();
  }
}

// ---------------- live info ----------------
struct Weather { bool ok = false; float temp = 0, hi = 0, lo = 0, wind = 0; int code = 0, rain = 0; } wx;
std::vector<String> headlines;
String errWx, errNews, errFoot;    // last problem, shown on the feed's row
unsigned long nextWx = 0, nextNews = 0;
long daysFromCivil(int y, int m, int d);
String urlEncode(const String& v);

const char* wmoText(int c) {
  if (c == 0) return "CLEAR";
  if (c <= 2) return "PARTLY CLOUDY";
  if (c == 3) return "CLOUDY";
  if (c == 45 || c == 48) return "FOG";
  if (c >= 51 && c <= 57) return "DRIZZLE";
  if (c >= 61 && c <= 67) return c >= 65 ? "HEAVY RAIN" : "RAIN";
  if (c >= 71 && c <= 77) return "SNOW";
  if (c >= 80 && c <= 82) return "SHOWERS";
  if (c == 85 || c == 86) return "SNOW SHOWERS";
  if (c >= 95) return "THUNDER";
  return "";
}
// Open-Meteo forecast JSON -> wx
bool parseWeather(JsonDocument& d) {
  if (!d["current"].is<JsonObject>()) return false;
  wx.temp = d["current"]["temperature_2m"] | 0.0f;
  wx.code = d["current"]["weather_code"] | 0;
  wx.wind = d["current"]["wind_speed_10m"] | 0.0f;
  wx.hi   = d["daily"]["temperature_2m_max"][0] | 0.0f;
  wx.lo   = d["daily"]["temperature_2m_min"][0] | 0.0f;
  wx.rain = d["daily"]["precipitation_probability_max"][0] | 0;
  wx.ok = true; return true;
}
// "2026-12-20T15:00:00Z" or "2026-12-20T15:00:00.123+01:00" -> Unix time, 0 if it is not a time
uint32_t isoTime(const char* iso) {
  if (!iso || strlen(iso) < 16 || iso[4] != '-' || iso[7] != '-' || (iso[10] != 'T' && iso[10] != ' ') || iso[13] != ':') return 0;
  int y = atoi(iso), mo = atoi(iso + 5), d = atoi(iso + 8);
  if (y < 1971 || mo < 1 || mo > 12 || d < 1 || d > 31) return 0;
  long t = daysFromCivil(y, mo, d) * 86400L + atoi(iso + 11) * 3600L + atoi(iso + 14) * 60L;
  const char* p = iso + 16;
  if (*p == ':') { t += atoi(p + 1); p += 3; if (*p == '.') { p++; while (isdigit((unsigned char)*p)) p++; } }
  if ((*p == '+' || *p == '-') && strlen(p) >= 6) t -= (*p == '+' ? 1 : -1) * (atoi(p + 1) * 3600L + atoi(p + 4) * 60L);
  return (uint32_t)t;
}
String localText(uint32_t at, const char* fmt) {       // "SAT 15:00"
  time_t n = at; struct tm l; localtime_r(&n, &l);
  char b[24]; strftime(b, sizeof(b), fmt, &l);
  for (char* p = b; *p; p++) *p = toupper(*p);
  return b;
}

// ---- reading a long JSON list one entry at a time ----
// The whole reply would not fit in the board's memory. findText moves past the given text; eachObject
// then expects "[{...},{...}]" and hands over each entry, with only the parts the filter names.
bool findText(NetReader& r, const char* text) {
  size_t want = strlen(text), k = 0; int c;
  while (k < want) {
    if ((c = r.read()) < 0) return false;
    if (c == ' ' || c == '\n' || c == '\r' || c == '\t') continue;
    if (c == text[k]) k++; else k = c == text[0] ? 1 : 0;
  }
  return true;
}
int nextMark(NetReader& r) { int c; do c = r.read(); while (c == ' ' || c == '\n' || c == '\r' || c == '\t'); return c; }
template <class F> bool eachObject(NetReader& r, JsonDocument& filter, F fn) {
  if (!findText(r, "[")) return false;
  JsonDocument d; int c; long n = 0;
  while (true) {
    c = nextMark(r);
    if (c == ']' && !n) return true;                       // an empty list
    if (c != '{') return false;
    struct Again { NetReader& r; bool first = true;        // the "{" just read, then the rest
      int read() { if (first) { first = false; return '{'; } return r.read(); }
      size_t readBytes(char* b, size_t want) { size_t k = 0; int ch; while (k < want && (ch = read()) >= 0) b[k++] = (char)ch; return k; } } again{r};
    if (deserializeJson(d, again, DeserializationOption::Filter(filter))) return false;
    fn(d); n++;
    if ((n & 31) == 0) delay(1);                           // let the Wi-Fi run
    c = nextMark(r);
    if (c == ']') return true;
    if (c != ',') return false;
  }
}

// ---------------- Premier League scores (2.10.1, as Mintyserver shows them) ----------------
// football-data.org, version 4, with the owner's own free key. A button on Home switches the scores on
// and off. While a match is being played they take the panel over; otherwise the board carries on as
// usual. Most of this is about not asking: while a match is on, or one should have started, the scores
// are read every 100 seconds. Otherwise nothing is asked until the daily look at the fixture list (10 in
// the morning), a quarter of an hour before the next kick-off and a minute after it. How late the scores
// are depends on the owner's football-data.org plan, and red cards come only with a paid one.
const int FB_KEEP = 64, FB_ROWS = 3;
const uint32_t FB_LIVE_S = 100, FB_OVERDUE_S = 3 * 3600, FB_RESULTS_S = 1800, FB_DIM_S = 600, FB_DROP_S = 1800;
const unsigned long FB_PAGE_MS = 10000;
std::vector<Match> matches;              // by kick-off time
std::vector<Goal> goals;                 // goals and red cards waiting to be shown
uint32_t fbNext = 0, fbAt = 0;           // when to ask next, and when it last answered (Unix time)
String fbWide;                           // the day the week ahead was last read ("" = read it next time)
extern int playMode;
bool footReady() { return featFootball && fbKey.length() > 0; }     // switched on in Built-in feeds: the button is on Home
bool footOn() { return fbOn && footReady(); }
bool footPlaying(const Match& m) { return m.state == 'l' || m.state == 'h'; }
bool sameDay(uint32_t a, uint32_t b) { return localText(a, "%Y%j") == localText(b, "%Y%j"); }
void footCode(JsonVariantConst t, char* out) {              // "ARS": the short code, or the start of the name
  String s = t["tla"] | (t["name"] | "?");
  s = upperAscii(s, t["tla"].is<const char*>() ? 4 : 3); if (!s.length()) s = "?";
  strncpy(out, s.c_str(), 4); out[4] = 0;
}
// One match of the reply, put in its place by kick-off time
void footTake(JsonDocument& d, std::vector<Match>& got) {
  String st = d["status"] | "";
  Match m;
  if (st == "IN_PLAY") m.state = 'l'; else if (st == "PAUSED") m.state = 'h'; else if (st == "FINISHED") m.state = 'f';
  else if (st == "SCHEDULED" || st == "TIMED") m.state = 'u'; else return;          // postponed, cancelled, suspended
  m.ko = isoTime(d["utcDate"] | (const char*)nullptr);
  if (!m.ko) return;
  m.id = d["id"] | 0UL; m.hid = d["homeTeam"]["id"] | 0UL;
  footCode(d["homeTeam"], m.h); footCode(d["awayTeam"], m.a);
  m.hs = d["score"]["fullTime"]["home"] | 0; m.as = d["score"]["fullTime"]["away"] | 0;
  for (JsonVariantConst b : d["bookings"].as<JsonArrayConst>()) if (strstr(b["card"] | "", "RED")) { if ((b["team"]["id"] | 0UL) == m.hid) m.hr++; else m.ar++; }
  size_t at = 0; while (at < got.size() && (got[at].ko < m.ko || (got[at].ko == m.ko && got[at].id <= m.id))) at++;
  got.insert(got.begin() + at, m);
  if ((int)got.size() > FB_KEEP) got.pop_back();
}
// The matches being played. When none is, today's results for half an hour after the last one ended. An empty
// list leaves the panel to everything else. old: the scores have stopped arriving (dimmer, then gone).
std::vector<const Match*> footPanel(uint32_t now, bool& old) {
  std::vector<const Match*> out; old = false;
  if (!footOn()) return out;
  for (auto& m : matches) if (footPlaying(m) && now - m.ko < 6 * 3600) out.push_back(&m);
  if (out.size()) { old = now - fbAt > FB_DIM_S; if (now - fbAt > FB_DROP_S) out.clear(); return out; }
  bool recent = false; for (auto& m : matches) if (m.ended && now - m.ended < FB_RESULTS_S) recent = true;
  if (recent) for (auto& m : matches) if (m.state == 'f' && ((m.ended && now - m.ended < FB_RESULTS_S) || sameDay(m.ko, now))) out.push_back(&m);
  return out;
}
uint32_t footNextAsk(uint32_t now) {
  for (auto& m : matches) if (footPlaying(m) || (m.state == 'u' && now >= m.ko && now - m.ko < FB_OVERDUE_S)) return now + FB_LIVE_S;
  time_t n = now; struct tm t; localtime_r(&n, &t);
  if (t.tm_hour >= 10) t.tm_mday++;
  t.tm_hour = 10; t.tm_min = t.tm_sec = 0; t.tm_isdst = -1;
  uint32_t at = (uint32_t)mktime(&t);
  for (auto& m : matches) if (m.state == 'u' && m.ko > now) at = min(at, m.ko - 900 > now + 60 ? m.ko - 900 : m.ko + 60);
  return at;
}
// Goals and red cards since the last reading of the same matches. A message sent by hand and Spotify are
// never interrupted: goals behind them are dropped.
void footNews(const std::vector<Match>& old, const std::vector<Match>& now) {
  for (auto& m : now) for (auto& o : old) {
    if (o.id != m.id || o.state == 'f') continue;
    auto add = [&](bool red, bool home) { if (!noteMode && !playMode && goals.size() < 10) goals.push_back({red, m, home}); };
    if (m.hs > o.hs) add(false, true); if (m.as > o.as) add(false, false);
    if (m.hr > o.hr) add(true, true); if (m.ar > o.ar) add(true, false);
  }
}

// RSS: collect the <title> of each <item>. readByte() returns -1 at the end.
String decodeEntities(String s) {
  s.replace("<![CDATA[", ""); s.replace("]]>", "");
  s.replace("&amp;", "&"); s.replace("&quot;", "\""); s.replace("&#39;", "'"); s.replace("&apos;", "'");
  s.replace("&lt;", "<"); s.replace("&gt;", ">");
  // common UTF-8 punctuation -> ASCII
  s.replace("\xE2\x80\x98", "'"); s.replace("\xE2\x80\x99", "'"); s.replace("\xE2\x80\x9C", "\""); s.replace("\xE2\x80\x9D", "\"");
  s.replace("\xE2\x80\x93", "-"); s.replace("\xE2\x80\x94", "-"); s.replace("\xC2\xA3", "L"); s.replace("\xE2\x80\xA6", "...");
  return upperAscii(s, 200);
}
template <class F> void parseRss(F readByte, std::vector<String>& out, size_t maxItems) {
  out.clear();
  String tag; bool inItem = false, inTitle = false; String title;
  int c; long guard = 0;
  while ((c = readByte()) >= 0 && out.size() < maxItems && guard++ < 400000) {
    if (c == '<') {
      // read the tag name up to '>' (CDATA sections are kept as text)
      String t = "<"; int d;
      while ((d = readByte()) >= 0) { t += (char)d; if (d == '>' && !(t.startsWith("<![CDATA[") && !t.endsWith("]]>"))) break; if (t.length() > 2000) break; }
      if (t.startsWith("<![CDATA[")) { if (inTitle) title += t; continue; }
      if (t.startsWith("<item")) inItem = true;
      else if (t.startsWith("</item")) inItem = false;
      else if (inItem && t.startsWith("<title")) { inTitle = true; title = ""; }
      else if (inItem && t.startsWith("</title")) { inTitle = false; String h = decodeEntities(title); h.trim(); if (h.length()) out.push_back(h); }
    } else if (inTitle && title.length() < 400) title += (char)c;
  }
}

void drawPlaying(); extern int playMode;
void drawGoal(); extern bool goalOn; bool serviceGoal();
void drawFootball(); extern bool footShow; bool serviceFootball();
void showCurrent() {
  if (timerAlarmOn()) drawAlarm();
  else if (overlayActive() && !popupActive()) drawTimer();
  else if (noteMode) drawNote();
  else if (goalOn && goals.size()) drawGoal();
  else if (playMode) drawPlaying();
  else if (footShow) drawFootball();
  else if (infoShowing()) drawInfo();
  else { lastClockDraw = millis(); drawClock(); }
}

void armHold() {           // (re)start the hold timer; hold 0 = stay on the Note
  holdArmed = holdMin > 0; holdStart = millis(); holdMs = (unsigned long)holdMin * 60000UL;
}
void enterNote() {         // like vesta_emu.py enter_note(): show the last message, timer untouched
  if (noteMode) return;
  noteMode = true; stopAnimation(); testActive = false;
  revealing = flipping = false; memset(seam, 0, sizeof(seam));
  memcpy(shown, board, sizeof(shown));
  drawNote();
}
void exitNote() {          // back to the normal display (clock + animations), last message kept
  holdArmed = false;
  if (!noteMode) return;
  noteMode = false; revealing = flipping = false;
  lastRandomAnim = millis();
  if (!player.active && !testActive) showCurrent();
}
void toggleNote() { if (noteMode) exitNote(); else { enterNote(); armHold(); } }

// A new message: switch to the Note, run the transition, restart the hold timer
void showMessage(const uint8_t msg[ROWS][COLS], const String& strategy, int stepMs, int stepSize) {
  bool wasNote = noteMode && !wmOn;
  wmOn = false; noteTextPal = P_TEXT;
  memcpy(board, msg, sizeof(board));
  stopAnimation(); testActive = false;
  noteMode = true;
  if (!wasNote) memset(shown, 0, sizeof(shown));      // coming from the clock: build up from blank tiles
  revealing = flipping = false; memset(seam, 0, sizeof(seam));
  if (strategy.length() && setupStrategy(strategy)) {
    revealing = true; revealed = 0;
    revealStepMs = max(stepMs, 40); revealStepSize = max(stepSize, 1);
    nextReveal = millis();
  } else if (strategy.length() == 0 && flipEffect) {
    startFlips();
  } else {
    memcpy(shown, board, sizeof(shown));
  }
  armHold();
  if (overlayActive()) { popupOn = true; popupUntil = millis() + POPUP_MS; }   // pops up over a running timer
  wakeScreen(); applyBrightness();
  if (infoShowing()) endInfo();
  drawNote();
}

// ---------------- messages from the Send a message page (2.3.0) ----------------
// Ordinary text in one of four fonts, three sizes and four colours. A message that fits the panel
// is shown still, on as many lines as it needs. One that does not fit scrolls along a single line.
// Classic is the 5 x 7 letter font (capitals); Arcade, Silkscreen and Terminal are drawn from the
// tables in fonts.h, doubled or trebled for the larger sizes.
const int WM_FONTS = 4, WM_SIZES = 3, WM_COLS = 4, WM_MAX_TEXT = 255, WM_MAX_WAITING = 5, WM_SCROLL_PX_S = 60, WM_STRIP_MAX = 1600;
const char* const WM_FONT_KEY[WM_FONTS]  = {"classic", "arcade", "silkscreen", "terminal"};
const char* const WM_FONT_NAME[WM_FONTS] = {"Classic", "Arcade", "Silkscreen", "Terminal"};
const char* const WM_SIZE_KEY[WM_SIZES]  = {"small", "medium", "large"};
const char* const WM_SIZE_NAME[WM_SIZES] = {"Small", "Medium", "Large"};
const char* const WM_COL_KEY[WM_COLS]    = {"red", "green", "amber", "orange"};
const char* const WM_COL_NAME[WM_COLS]   = {"Red", "Green", "Amber", "Orange"};
const char* const WM_COL_HEX[WM_COLS]    = {"#ff0000", "#00cc00", "#ffcc00", "#ff6600"};   // as the picture on the web page shows them
extern const uint8_t WM_COL_PAL[WM_COLS] = {P_RED, P_GREEN, P_YELLOW, P_ORANGE};
int wmIndex(const String& v, const char* const* keys, int n, int fallback) { for (int i = 0; i < n; i++) if (v == keys[i]) return i; return fallback; }

WFace wmFace(int font, int size) {
  size = constrain(size, 0, 2);
  WFace none = {nullptr, (uint8_t)(size + 1), (uint8_t)(size + 1)};
  if (font == 1) { WFace f = {&F_ARCADE, (uint8_t)(size + 1), (uint8_t)(size == 2 ? 2 : 1)}; return f; }
  if (font == 2) { WFace f = {&F_SILK, (uint8_t)(size + 1), (uint8_t)(size == 2 ? 2 : 1)}; return f; }
  if (font == 3) { WFace f = {size == 1 ? &F_TERM24 : &F_TERM16, (uint8_t)(size == 2 ? 2 : 1), (uint8_t)(size == 0 ? 1 : 2)}; return f; }
  return none;
}
int wmLineH(const WFace& f) { return (f.f ? f.f->h : 7) * f.scale; }
int wmCharW(const WFace& f, char c) {
  if (!f.f) return 6 * f.scale;
  return (c >= 32 && c < 127 ? pgm_read_byte(&f.f->w[c - 32]) : 0) * f.scale;
}
int wmTextW(const WFace& f, const String& s) {
  int w = 0; for (size_t i = 0; i < s.length(); i++) w += wmCharW(f, s[i]);
  return f.f ? w : max(0, w - f.scale);
}
// Text a font can draw: plain ASCII (Classic: capitals), with | or a new line starting a new line
String wmPrepare(const String& in, bool classic) {
  String o;
  for (size_t i = 0; i < in.length() && (int)o.length() < WM_MAX_TEXT; i++) {
    unsigned char c = (unsigned char)in[i];
    if (c == '\n') o += '|';
    else if (c >= 32 && c < 127) o += classic ? (char)toupper(c) : (char)c;
  }
  o.trim();
  return o;
}
// Lines that fit the panel's width. false when a single word is too wide.
bool wmWrap(const String& text, const WFace& f, std::vector<String>& lines) {
  String cur, word;
  for (size_t i = 0; i <= text.length(); i++) {
    char c = i < text.length() ? text[i] : '|';
    if (c != ' ' && c != '|') { word += c; continue; }
    if (word.length()) {
      String t = cur.length() ? cur + " " + word : word;
      if (wmTextW(f, t) <= W) cur = t;
      else {
        if (wmTextW(f, word) > W) return false;
        if (cur.length()) lines.push_back(cur);
        cur = word;
      }
      word = "";
    }
    if (c == '|' && cur.length()) { lines.push_back(cur); cur = ""; }
  }
  return lines.size() > 0;
}
WLayout wmLayout(const String& raw, int font, int size) {
  WFace f = wmFace(font, size);
  WLayout l;
  String text = wmPrepare(raw, !f.f);
  if (wmWrap(text, f, l.lines) && (int)l.lines.size() * wmLineH(f) + ((int)l.lines.size() - 1) * f.gap <= H) return l;
  l.lines.clear(); l.scroll = true;
  bool space = false;
  for (size_t i = 0; i < text.length(); i++) {       // one line: new lines and runs of spaces become one space
    char c = text[i];
    if (c == ' ' || c == '|') { space = l.line.length() > 0; continue; }
    if (space) { l.line += ' '; space = false; }
    l.line += c;
  }
  if (!l.line.length()) l.line = " ";
  l.stripW = max(1, wmTextW(f, l.line));
  return l;
}
// Drawing goes through wmPlot, so the same code lights the panel and makes the picture for the web page.
typedef void (*WmPlotFn)(int x, int y);
WmPlotFn wmPlot = nullptr;
uint8_t wmPal = P_YELLOW;
void wmPlotCanvas(int x, int y) { canvas.drawPixel(x, y, wmPal); }
uint8_t* wmBits = nullptr; int wmBitsW = 0, wmBitsStride = 0;
void wmPlotBits(int x, int y) { if (x >= 0 && x < wmBitsW && y >= 0 && y < H) wmBits[y * wmBitsStride + x / 8] |= 0x80 >> (x & 7); }
void wmDrawLine(const WFace& f, const String& s, int x, int y, int clipW) {
  int sc = f.scale, h = f.f ? f.f->h : 7;
  for (size_t i = 0; i < s.length(); i++) {
    char c = s[i]; int cw = wmCharW(f, c);
    if (x + cw > 0 && x < clipW && c != ' ') {
      const uint8_t* g = f.f ? nullptr : GLYPH[charToCode(c) < 63 ? charToCode(c) : 0];
      int cols = f.f ? cw / sc : 5;
      for (int r = 0; r < h; r++) {
        uint16_t bits = f.f ? pgm_read_word(&f.f->rows[(c - 32) * h + r]) : 0;
        for (int col = 0; col < cols; col++) {
          if (!(f.f ? bits >> (15 - col) & 1 : g[col] >> r & 1)) continue;
          for (int dy = 0; dy < sc; dy++) for (int dx = 0; dx < sc; dx++) wmPlot(x + col * sc + dx, y + r * sc + dy);
        }
      }
    }
    x += cw;
  }
}
void wmDraw(const WLayout& l, int font, int size, int xoff, int clipW) {
  WFace f = wmFace(font, size);
  if (l.scroll) { wmDrawLine(f, l.line, xoff, max(0, (H - wmLineH(f)) / 2), clipW); return; }
  int total = (int)l.lines.size() * wmLineH(f) + ((int)l.lines.size() - 1) * f.gap, y = (H - total) / 2;
  for (auto& ln : l.lines) { wmDrawLine(f, ln, (W - wmTextW(f, ln)) / 2, y, clipW); y += wmLineH(f) + f.gap; }
}
// the message on the panel now
String wmText; int wmFont = 1, wmSize = 1, wmCol = 2;
WLayout wmLay; unsigned long wmStart = 0, wmLastDraw = 0;
void drawWebMsg() {
  canvas.fillScreen(P_OFF);
  wmPlot = wmPlotCanvas; wmPal = colPal(wmCol, WM_COL_PAL);
  int x = 0;
  if (wmLay.scroll) {
    unsigned long pass = (unsigned long)(W + wmLay.stripW) * 1000UL / WM_SCROLL_PX_S;
    x = W - (int)(((millis() - wmStart) % pass) * WM_SCROLL_PX_S / 1000UL);
  }
  wmDraw(wmLay, wmFont, wmSize, x, W);
  present(true);
}
void serviceWebMsg() { if (wmLay.scroll && millis() - wmLastDraw >= 33) { wmLastDraw = millis(); drawNote(); } }
// Show a message now. holdS = how long it stays, 0 = until it is changed.
void showWebMessage(const String& text, int font, int size, int col, uint32_t holdS) {
  wmFont = constrain(font, 0, WM_FONTS - 1); wmSize = constrain(size, 0, WM_SIZES - 1); wmCol = colSane(col, WM_COLS);
  wmText = wmPrepare(text, false);
  wmLay = wmLayout(text, wmFont, wmSize);
  stopAnimation(); testActive = false;
  wmOn = true; noteMode = true; revealing = flipping = false; memset(seam, 0, sizeof(seam));
  wmStart = wmLastDraw = millis();
  holdArmed = holdS > 0; holdStart = millis(); holdMs = (unsigned long)holdS * 1000UL;
  if (overlayActive()) { popupOn = true; popupUntil = millis() + POPUP_MS; }
  wakeScreen(); applyBrightness();
  if (infoShowing()) endInfo();
  drawNote();
}
// ---- sent as a Vestaboard (2.6.0) ----
// The same message on the 3 x 15 tiles: with or without flap flips, arriving in one of the
// Vestaboard's own six transitions, in green, red or amber, for a number of minutes.
const int VB_STRATS = 6, VB_COLS = 3;
const char* const VB_STRAT_KEY[VB_STRATS]  = {"column", "reverse-column", "edges-to-center", "row", "diagonal", "random"};
const char* const VB_STRAT_NAME[VB_STRATS] = {"Column", "Reverse column", "Edges to centre", "Row", "Diagonal", "Random"};
const char* const VB_COL_KEY[VB_COLS]      = {"green", "red", "amber"};
const char* const VB_COL_NAME[VB_COLS]     = {"Green", "Red", "Amber"};
const char* const VB_COL_HEX[VB_COLS]      = {"#00cc00", "#ff0000", "#ffcc00"};
const uint8_t VB_COL_PAL[VB_COLS]          = {P_GREEN, P_RED, P_YELLOW};
int textToBoard(const String& text, uint8_t out[ROWS][COLS]);
bool vbFits(const String& text) { uint8_t b[ROWS][COLS]; return textToBoard(text, b) <= ROWS; }
void showVestaMessage(const String& text, bool flap, int strat, int col, uint32_t holdS) {
  uint8_t msg[ROWS][COLS]; textToBoard(text, msg);
  strat = constrain(strat, 0, VB_STRATS - 1); col = colSane(col, VB_COLS);
  if (flap) {
    bool was = flipEffect; flipEffect = true;
    showMessage(msg, "", 0, 1);                         // every tile flaps through the drum to its letter...
    flipEffect = was;
    if (setupStrategy(VB_STRAT_KEY[strat]))             // ...starting in the order of the transition
      for (int r = 0; r < ROWS; r++) for (int c = 0; c < COLS; c++) flipDelay[r][c] = (int8_t)(groupOf[r][c] * 14 / max(1, nGroups - 1));
  } else showMessage(msg, VB_STRAT_KEY[strat], 60, 1);  // no flaps: the letters appear group by group
  noteTextPal = colPal(col, VB_COL_PAL);
  holdArmed = holdS > 0; holdStart = millis(); holdMs = (unsigned long)holdS * 1000UL;
  drawNote();
}
// --- messages waiting to be shown (kept through a restart) ---
std::vector<WSched> wmWaiting; unsigned long wmSchedCheck = 0; uint32_t wmSeq = 0;
void saveMessages(const char* key, const std::vector<WSched>& list) {
  JsonDocument d; JsonArray a = d.to<JsonArray>();
  for (auto& m : list) { JsonObject o = a.add<JsonObject>(); o["id"] = m.id; o["at"] = m.at; o["hold"] = m.holdS; o["t"] = m.text; o["f"] = m.font; o["z"] = m.size; o["c"] = m.col;
    if (m.as) { o["as"] = 1; o["fl"] = m.flap; o["st"] = m.strat; o["vc"] = m.vcol; } }
  String out; serializeJson(d, out);
  prefs.begin("runboard", false); prefs.putString(key, out); prefs.end();
}
void saveWaiting() { saveMessages("wmSched", wmWaiting); }
void loadMessages(const char* key, std::vector<WSched>& list) {
  prefs.begin("runboard", true); String in = prefs.getString(key, "[]"); prefs.end();
  list.clear();
  JsonDocument d;
  if (deserializeJson(d, in) || !d.is<JsonArray>()) return;
  for (JsonObjectConst o : d.as<JsonArrayConst>()) {
    if ((int)list.size() >= WM_MAX_WAITING || !o["t"].is<const char*>()) continue;
    WSched m; m.id = o["id"] | 0u; m.at = o["at"] | 0u; m.holdS = o["hold"] | 0u; m.text = o["t"].as<const char*>();
    m.font = constrain((int)(o["f"] | 1), 0, WM_FONTS - 1); m.size = constrain((int)(o["z"] | 1), 0, WM_SIZES - 1); m.col = colSane(o["c"] | 2, WM_COLS);
    m.as = (o["as"] | 0) ? 1 : 0; m.flap = (o["fl"] | 0) ? 1 : 0; m.strat = constrain((int)(o["st"] | 0), 0, VB_STRATS - 1); m.vcol = colSane(o["vc"] | 0, VB_COLS);
    list.push_back(m);
  }
}
void loadWaiting() { loadMessages("wmSched", wmWaiting); }
Undo undo;
void undoForget() { if (undo.kind && millis() - undo.at > 60000UL) undo = Undo(); }        // its memory is needed for other things
int waitingIndex(uint32_t id) { for (size_t i = 0; i < wmWaiting.size(); i++) if (wmWaiting[i].id == id) return i; return -1; }
void cancelWaiting(uint32_t id) { int i = waitingIndex(id); if (i >= 0) { wmWaiting.erase(wmWaiting.begin() + i); saveWaiting(); } }
void putWaiting(const WSched& m) {
  size_t pos = 0; while (pos < wmWaiting.size() && wmWaiting[pos].at <= m.at) pos++;       // kept in the order they will be shown
  wmWaiting.insert(wmWaiting.begin() + pos, m);
  saveWaiting();
}
// false when five are already waiting. replaceId = the waiting message this one takes the place of.
bool addWaiting(const String& text, int font, int size, int col, uint32_t holdS, uint32_t at, uint32_t replaceId = 0, const WSched* vesta = nullptr) {
  int i = replaceId ? waitingIndex(replaceId) : -1;
  if (i < 0 && (int)wmWaiting.size() >= WM_MAX_WAITING) return false;
  if (i >= 0) wmWaiting.erase(wmWaiting.begin() + i);
  WSched m; m.id = (uint32_t)time(nullptr) * 8u + (wmSeq++ & 7u); m.at = at; m.holdS = holdS; m.text = text.substring(0, WM_MAX_TEXT);
  m.font = font; m.size = size; m.col = col;
  if (vesta) { m.as = 1; m.flap = vesta->flap; m.strat = vesta->strat; m.vcol = vesta->vcol; }
  putWaiting(m);
  return true;
}
void serviceWaiting() {            // show the messages whose time has come (the latest wins if two are due together)
  if (millis() - wmSchedCheck < 1000) return;
  wmSchedCheck = millis();
  undoForget();
  if (!wmWaiting.size() || !timeValid()) return;
  uint32_t now = (uint32_t)time(nullptr); int due = -1;
  for (size_t i = 0; i < wmWaiting.size(); i++) if (wmWaiting[i].at <= now) due = i;
  if (due < 0) return;
  WSched m = wmWaiting[due];
  wmWaiting.erase(wmWaiting.begin(), wmWaiting.begin() + due + 1);
  saveWaiting();
  logEvent("Scheduled message shown");
  if (m.as) showVestaMessage(m.text, m.flap, m.strat, m.vcol, m.holdS);
  else showWebMessage(m.text, m.font, m.size, m.col, m.holdS);
}

bool servicePlaying(); void serviceOrder(); bool serviceInfo(); void drawPlaying();
extern int playMode;
void serviceDisplay() {
  if (testActive) { if ((long)(millis() - testUntil) < 0) return; testActive = false; showCurrent(); }
  serviceTimer();
  if (timerAlarmOn()) { if (millis() - lastOverlayDraw >= 100) { lastOverlayDraw = millis(); drawAlarm(); } return; }
  if (alarmOn) { alarmOn = false; showCurrent(); }                 // alarm just finished
  if (noteMode && holdArmed && millis() - holdStart >= holdMs) exitNote();
  if (player.active) return;
  if (popupOn && !popupActive()) { popupOn = false; showCurrent(); }
  bool ov = overlayActive();
  if (overlayWas && !ov) { overlayWas = false; showCurrent(); }
  overlayWas = ov;
  if (ov && !popupActive()) {
    if (infoShowing()) endInfo();
    if (millis() - lastOverlayDraw >= 200) { lastOverlayDraw = millis(); drawTimer(); }
    return;
  }
  if (noteMode) { goals.clear(); goalOn = false; if (wmOn) serviceWebMsg(); else { serviceReveal(); serviceFlips(); } return; }
  if (serviceGoal()) return;          // a goal or a red card
  if (servicePlaying()) return;       // "Show what's playing" keeps the panel until it is over
  if (serviceFootball()) return;      // matches are on: everything below waits
  if (serviceInfo()) return;
  serviceOrder();                     // the Display order
}

// ---------------- text on the 3 x 15 tiles ----------------
// Text -> 3 x 15 codes (word wrap, '|' or newline = new line, centred). A word longer than a
// row is broken. Returns how many rows the text needs (more than ROWS = it does not all fit).
int textToBoard(const String& text, uint8_t out[ROWS][COLS]) {
  memset(out, 0, ROWS * COLS);
  std::vector<String> lines; String line = "", word = "";
  auto flushWord = [&]() {
    if (!word.length()) return;
    while (word.length() > (size_t)COLS) {
      if (line.length()) { lines.push_back(line); line = ""; }
      lines.push_back(word.substring(0, COLS)); word = word.substring(COLS);
    }
    if (!word.length()) return;
    if (line.length() && line.length() + 1 + word.length() > (size_t)COLS) { lines.push_back(line); line = ""; }
    if (line.length()) line += ' ';
    line += word; word = "";
  };
  for (size_t i = 0; i <= text.length(); i++) {
    char ch = i < text.length() ? text[i] : '\n';
    if (ch == '\n' || ch == '|') { flushWord(); lines.push_back(line); line = ""; }
    else if (ch == ' ') flushWord();
    else if (ch != '\r') word += ch;
  }
  while (lines.size() && !lines.back().length()) lines.pop_back();
  int n = min((int)lines.size(), ROWS), top = (ROWS - n) / 2;
  for (int r = 0; r < n; r++) {
    String& L = lines[r]; int len = min((int)L.length(), COLS), left = (COLS - len) / 2;
    for (int c = 0; c < len; c++) out[top + r][left + c] = charToCode(L[c]);
  }
  return (int)lines.size();
}

// ---------------- web page helpers ----------------
bool adminOk();
String esc(const String& s) { String o = s; o.replace("&", "&amp;"); o.replace("<", "&lt;"); o.replace("\"", "&quot;"); return o; }

String cmodeOpt(int m, const char* label) { return "<option value=" + String(m) + (colourMode == m ? " selected" : "") + ">" + label + "</option>"; }
String mhzOpt(int m) { return "<option value=" + String(m) + (clkMHz == m ? " selected" : "") + ">" + String(m) + " MHz</option>"; }
String blankOpts() { String o; for (int i = 1; i <= 8; i++) o += "<option value=" + String(i) + (latBlank == i ? " selected" : "") + ">" + String(i) + "</option>"; return o; }

// ---------------- fetching from the internet ----------------
// HTTP/1.0 so the body is never "chunked" and can be streamed straight into the parsers.
template <class F> int httpGet(const String& url, F body, const char* hName = nullptr, const String& hVal = "", bool verify = false, const GetOpts& o = GetOpts()) {
  HTTPClient http;
  WiFiClient plain; WiFiClientSecure tls;
  bool isTls = url.startsWith("https://");
  if (isTls) { if (verify || o.verify) tls.setCACert(UPDATE_ROOT_CAS); else tls.setInsecure(); }
  http.setTimeout(o.timeoutMs);
  if (o.timeoutMs < 8000) http.setConnectTimeout(o.timeoutMs / 2);
  http.useHTTP10(true);
  http.setFollowRedirects(o.redirect ? HTTPC_STRICT_FOLLOW_REDIRECTS : HTTPC_DISABLE_FOLLOW_REDIRECTS);
  bool ok = isTls ? http.begin(tls, url) : http.begin(plain, url);
  if (!ok) return -100;
  http.setUserAgent(PRODUCT_NAME "/" FW_VERSION);
  if (hName) http.addHeader(hName, hVal);
  int code = http.GET();
  if (code == 200) body(http);
  http.end();
  return code;
}
String httpErr(int code) {
  if (code == -100) return "bad address";
  if (code < 0) return "no connection (" + String(code) + ")";
  if (code == 401 || code == 403) return "key refused (HTTP " + String(code) + ")";
  return "HTTP " + String(code);
}
String nowText() { time_t n = time(nullptr); struct tm t; localtime_r(&n, &t); char b[12]; strftime(b, sizeof(b), "%H:%M", &t); return b; }

void fetchWeather() {
  String tzUrl = tzName; tzUrl.replace("/", "%2F");
  String url = "https://api.open-meteo.com/v1/forecast?latitude=" + wxLat + "&longitude=" + wxLon +
               "&current=temperature_2m,weather_code,wind_speed_10m&daily=temperature_2m_max,temperature_2m_min,precipitation_probability_max"
               "&timezone=" + tzUrl + "&forecast_days=1&wind_speed_unit=mph";
  bool parsed = false;
  int code = httpGet(url, [&](HTTPClient& h) { JsonDocument d; if (!deserializeJson(d, h.getStream())) parsed = parseWeather(d); });
  errWx = code == 200 ? (parsed ? "" : "unexpected reply") : httpErr(code);
  if (errWx.length() == 0) errWx = "ok at " + nowText();
}
// ---- a place by its name (2.13.0) ----
String urlEncode(const String& v);
String degrees4(JsonVariantConst v) { char b[16]; snprintf(b, sizeof(b), "%.4f", v.as<double>()); return b; }
// Up to five places for what was typed: a town anywhere in the world (a country may follow after a comma)
// or a postcode. Returns the answer's code.
int findPlaces(String q, std::vector<Place>& out) {
  q.trim(); out.clear();
  String pc; bool odd = false; int digits = 0;
  for (size_t i = 0; i < q.length(); i++) { char c = toupper(q[i]); if (c == ' ') continue; if (!isalnum((unsigned char)c)) odd = true; if (isDigit(c)) digits++; pc += c; }
  size_t n = pc.length();
  if (!odd && digits && n >= 2 && n <= 7 && isalpha((unsigned char)pc[0])) {              // a UK postcode, or the first half of one
    bool whole = n >= 5 && isDigit(pc[n - 3]) && isalpha((unsigned char)pc[n - 2]) && isalpha((unsigned char)pc[n - 1]); JsonDocument d, f;
    for (const char* k : {"latitude", "longitude", "admin_district"}) f["result"][k] = true;
    int code = httpGet(String("https://api.postcodes.io/") + (whole ? "postcodes/" : "outcodes/") + pc, [&](HTTPClient& h) { deserializeJson(d, h.getStream(), DeserializationOption::Filter(f)); });
    if (code < 0) return code;
    JsonVariantConst r = d["result"];
    if (r["latitude"].is<double>()) {
      const char* name = whole ? r["admin_district"] | (const char*)nullptr : r["admin_district"][0] | (const char*)nullptr;
      out.push_back({name ? String(name) : pc, pc, degrees4(r["latitude"]), degrees4(r["longitude"])});
      return 200;
    }
  }
  String low = q; low.toLowerCase(); low.replace(" ", "");                                 // the look-up knows the two-letter codes
  if (low.endsWith(",uk")) q = q.substring(0, q.lastIndexOf(',')) + ", GB"; else if (low.endsWith(",usa")) q = q.substring(0, q.lastIndexOf(',')) + ", US";
  JsonDocument d, f; bool ok = false;
  for (const char* k : {"name", "admin1", "admin2", "country", "latitude", "longitude"}) f["results"][0][k] = true;
  int code = httpGet("https://geocoding-api.open-meteo.com/v1/search?count=5&language=en&format=json&name=" + urlEncode(q), [&](HTTPClient& h) {
    ok = !deserializeJson(d, h.getStream(), DeserializationOption::Filter(f)); });
  if (code != 200) return code;
  if (!ok) return 500;
  for (JsonObjectConst r : d["results"].as<JsonArrayConst>()) {
    Place p; p.name = r["name"] | ""; String last = p.name;
    if (!p.name.length() || !r["latitude"].is<double>()) continue;
    for (const char* k : {"admin2", "admin1", "country"}) { String v = r[k] | ""; if (v.length() && v != last && v != p.name) { p.about += (p.about.length() ? ", " : "") + v; last = v; } }
    p.lat = degrees4(r["latitude"]); p.lon = degrees4(r["longitude"]);
    out.push_back(p);
  }
  return 200;
}
// A place's name as the panel shows it: capitals without accents, at most 12 characters, whole words where it can
String panelPlace(const String& name) {
  static const char FOLD[] = "AAAAAAACEEEEIIIIDNOOOOO OUUUUYTSAAAAAAACEEEEIIIIDNOOOOO OUUUUYTYAAAAAACCCCCCCCDDDDEEEEEEEEEEGGGGGGGGHHHHIIIIIIIIIIIIJJKKKLLLLLLLLLLNNNNNNNNNOOOOOOOORRRRRRSSSSSSSSTTTTTTUUUUUUUUUUUUWWYYYZZZZZZS";      // U+00C0 to U+017F
  String s;
  for (size_t i = 0; i < name.length(); i++) {
    unsigned char c = name[i], next = i + 1 < name.length() ? name[i + 1] : 0;
    if (c < 128) s += (char)toupper(c);
    else if (c >= 0xC3 && c <= 0xC5) { int u = (c & 31) << 6 | (next & 63); s += u >= 0xC0 && u < 0x180 ? FOLD[u - 0xC0] : ' '; i++; }
  }
  if (s.length() <= 12) return s;
  String w = s;
  while (true) {
    int cut = max(w.lastIndexOf(' '), w.lastIndexOf('-'));
    if (cut < 0) break;
    String end = w.substring(cut + 1);
    if (w.length() <= 12 && end != "ON" && end != "UPON" && end != "IN" && end != "LE" && end != "THE" && end != "OF" && end != "UNDER" && end != "NEXT" && end != "BY") break;
    w = w.substring(0, cut);
  }
  if (w.length() >= 5 && w.length() <= 12) return w;
  s = s.substring(0, 12); s.trim(); return s;
}
void fetchNews() {
  int code = httpGet(newsUrl, [&](HTTPClient& h) {
    Stream& s = h.getStream(); s.setTimeout(4000);
    parseRss([&]() -> int { uint8_t c; return s.readBytes(&c, 1) == 1 ? (int)c : -1; }, headlines, 8);
  });
  errNews = code == 200 ? (headlines.size() ? "ok at " + nowText() : String("no headlines found")) : httpErr(code);
}
// Today and tomorrow, and once a day (or after a change of the settings) the week ahead.
bool fetchFootball(uint32_t now) {
  String today = localText(now, "%Y%j");
  bool wide = fbWide != today, late = false;
  for (auto& m : matches) if (footPlaying(m) && m.ko / 86400 < now / 86400) late = true;      // one still on after midnight
  auto day = [&](int n) { time_t t = (time_t)now + n * 86400L; struct tm u; gmtime_r(&t, &u); char b[12]; strftime(b, sizeof(b), "%Y-%m-%d", &u); return String(b); };
  String url = "https://api.football-data.org/v4/matches?dateFrom=" + day(late ? -1 : 0) + "&dateTo=" + day(wide ? 6 : 1) + "&competitions=PL";
  JsonDocument f;
  for (const char* k : {"id", "status", "utcDate"}) f[k] = true;
  f["score"]["fullTime"] = true;
  f["bookings"][0]["card"] = true; f["bookings"][0]["team"]["id"] = true;
  for (const char* t : {"homeTeam", "awayTeam"}) for (const char* k : {"id", "tla", "name"}) f[t][k] = true;
  std::vector<Match> got; bool ok = false;
  int code = httpGet(url, [&](HTTPClient& h) { NetReader r(h); ok = findText(r, "\"matches\":") && eachObject(r, f, [&](JsonDocument& d) { footTake(d, got); }); }, "X-Auth-Token", fbKey);
  errFoot = code == 200 ? (ok ? "ok at " + nowText() : String("unexpected reply")) : code == 429 ? String("asked to wait: showing saved scores") : httpErr(code);
  if (!ok) return false;
  if (!wide) for (auto& m : matches) if (m.ko > now + 86400) {              // the days further ahead stay as the morning's look found them
    bool there = false; for (auto& g : got) if (g.id == m.id) there = true;
    if (!there) got.push_back(m);
  }
  if (now - fbAt < 600) footNews(matches, got);                             // never a goal from before a restart
  for (auto& g : got) for (auto& m : matches) if (g.id == m.id && g.state == 'f') g.ended = m.ended ? m.ended : footPlaying(m) && now - g.ko < 4 * 3600 ? now : 0;
  matches.swap(got); fbWide = today; fbAt = now;
  return true;
}
// Countdown: days from today (UK date) to cdDate, -1 if not set or passed
long daysFromCivil(int y, int m, int d) {   // days since 1970-01-01
  y -= m <= 2; long era = (y >= 0 ? y : y - 399) / 400; long yoe = y - era * 400;
  long doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1; long doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  return era * 146097 + doe - 719468;
}
long countdownDays() {
  if (cdDate.length() < 10 || !timeValid()) return -1;
  int y = cdDate.substring(0, 4).toInt(), m = cdDate.substring(5, 7).toInt(), d = cdDate.substring(8, 10).toInt();
  if (y < 2000 || m < 1 || m > 12 || d < 1 || d > 31) return -1;
  time_t n = time(nullptr); struct tm t; localtime_r(&n, &t);
  long diff = daysFromCivil(y, m, d) - daysFromCivil(t.tm_year + 1900, t.tm_mon + 1, t.tm_mday);
  return diff >= 0 ? diff : -1;
}

bool wifiUp() { return WiFi.isConnected(); }
bool liveBusyScreen(); bool spotBusy();
// Request limits no setting can get round, so a source never restricts or locks out the board's
// owner: the shortest time between two requests to a source, and the most requests in one day.
// When a limit is reached nothing is asked and the board keeps showing the data it already has.
// 0 weather, 1 news, 2 football, which chooses its own times (footNextAsk).
const unsigned long ASK_GAP_S[3] = {300, 300, 60};
const int ASK_DAY_MAX[3] = {150, 100, 700};
unsigned long askLast[3] = {0, 0, 0}; bool askedYet[3] = {false, false, false};
int askDay[3] = {-1, -1, -1}, askCount[3] = {0, 0, 0};
int askToday() { time_t now = time(nullptr); struct tm t; localtime_r(&now, &t); return t.tm_year * 400 + t.tm_yday; }
bool mayAsk(int i) {
  int day = askToday();
  if (askDay[i] != day) { askDay[i] = day; askCount[i] = 0; }
  if (askCount[i] >= ASK_DAY_MAX[i]) return false;
  return !askedYet[i] || millis() - askLast[i] >= ASK_GAP_S[i] * 1000UL;
}
void countAsk(int i) { askLast[i] = millis(); askedYet[i] = true; askCount[i]++; }
void serviceLiveFetch() {
  if (!wifiUp() || !timeValid() || liveBusyScreen() || spotBusy()) return;
  unsigned long now = millis();
  // one fetch per pass so the web pages stay responsive
  auto note = [](const char* n, const String& e) { if (!e.startsWith("ok")) logEvent(String(n) + ": " + e); };
  if (featWeather && (long)(now - nextWx) >= 0 && mayAsk(0))        { countAsk(0); fetchWeather();  note("Weather", errWx);    nextWx    = millis() + (wx.ok ? 15UL : 5UL) * 60000UL; return; }
  if (featNews && (long)(now - nextNews) >= 0 && mayAsk(1))         { countAsk(1); fetchNews();     note("News", errNews);     nextNews  = millis() + (headlines.size() ? 20UL : 5UL) * 60000UL; return; }
  uint32_t utc = (uint32_t)time(nullptr);
  if (footOn() && utc >= fbNext && mayAsk(2)) {
    countAsk(2); String was = errFoot;
    fbNext = fetchFootball(utc) ? footNextAsk(utc) : utc + (errFoot.startsWith("asked") ? 900 : 300);
    if (errFoot != was) note("Football", errFoot);
  }
}
void refetchAllSoon() { nextWx = nextNews = millis(); fbNext = 0; }

// ---------------- live info screens ----------------
enum { IP_WEATHER, IP_NEWS, IP_COUNTDOWN, IP_FEED, IP_N };
const char* IP_NAMES[IP_N] = {"weather", "news", "countdown", "data feed"};
int infoPage = -1;              // page on screen, -1 = none
int infoNext = 0;               // next page in the rotation
int infoQueue = 0;              // pages still to show after a "show now" request
unsigned long infoStart = 0, lastInfoEnd = 0, lastInfoDraw = 0;
unsigned long infoPageMs = 10000;  // how long one screen of a feed stays up: ten seconds when asked for, a share of the step in the Display order
unsigned long infoBegan = 0;       // when this page came up (the news restarts infoStart for every headline)
bool infoOrdered = false;          // the page on screen belongs to a step of the Display order
char feedOnly = 0;                 // 'm' or 'h' while a step shows the readings of one source only, 0 = both
int newsIdx = 0, newsShown = 0;

// ---------------- data feed (shared-contract.md v0.3, section 3) ----------------
// Ready-made pieces from Mintyserver arrive over MQTT (Home Assistant's are read by the board itself,
// see "Home Assistant" further down) and are shown with the other feeds, three to a page, lowest "order" first.
// 2.3.0: the board lists up to 48 readings and shows the 24 that are switched on (the 24 squares on
// the Feeds pages). A reading that arrives when all 24 are taken starts switched off. When the list
// is full, a reading that is switched on is never dropped: the one with the highest order that is
// switched off makes way for one with a lower order.
//   Topic   <feed prefix>/<item id>     retained, one piece per message, at most 300 bytes
//   Piece   {"label":"LEXUS BATTERY","short":"LEX","text":"67%","value":67,"unit":"%","level":"ok",
//            "order":10,"min":0,"max":100,"ts":1797540000,"stale_after_s":28800}
//   Remove  an empty retained message on the piece's topic
//   Status  mintyserver/status = online | offline (ignored until something is published there)
// The board only listens. It never asks anything for a reading, and it has no stale limit of its
// own: a piece is stale when its reading is older than the piece's own stale_after_s, or while
// Mintyserver says it is offline. Until the board has the time, nothing is marked stale.
const int FEED_MAX = 48;                 // readings listed from Mintyserver
const int FEED_SHOWN_MAX = 24;           // readings switched on at once, Mintyserver and Home Assistant together
const unsigned FEED_MAX_BYTES = 300;
const char* FEED_STATUS_TOPIC = "mintyserver/status";
// (struct FeedPiece is near the top of the file, with the other types the Arduino builder must see first)
std::vector<FeedPiece> feedPieces;       // kept in display order
Spot spot[4];                            // what's playing: [0] from Mintyserver, [1] from Home Assistant, [2] from Spotify itself, [3] made up, for the picture on its page
void spotTake(const String& id, JsonDocument& d); void spotForget(char src);
int feedServer = -1;                     // -1 never said, 1 online, 0 offline
unsigned feedIgnored = 0;
String feedActive;                       // the prefix subscribed to now ("" = none)
bool feedWarnedFull = false;

// The feed topic as typed, made safe to subscribe to ("" = not usable)
String feedCleanPrefix(String p) {
  p.trim();
  while (p.endsWith("/")) p = p.substring(0, p.length() - 1);
  while (p.startsWith("/")) p = p.substring(1);
  if (!p.length() || p.length() > 120) return "";
  for (size_t i = 0; i < p.length(); i++) { char ch = p[i]; if (ch == '+' || ch == '#' || ch == ' ' || (unsigned char)ch < 33) return ""; }
  return p;
}
// Capitals and Vestaboard characters only; anything else is shown as a blank
String feedClean(const char* in, size_t maxLen) {
  String o;
  if (!in) return o;
  for (const unsigned char* p = (const unsigned char*)in; *p; p++) {
    if ((*p & 0xC0) == 0x80) continue;                      // the rest of a character outside plain ASCII
    char ch = (char)*p;
    if (*p < 128 && ch != ' ' && charToCode(ch)) o += (char)toupper(ch);
    else o += ' ';
  }
  o.trim();
  if (o.length() > maxLen) { o = o.substring(0, maxLen); o.trim(); }
  return o;
}
bool feedNumber(JsonVariantConst v, double& out) {
  if (v.isNull() || v.is<bool>() || !v.is<double>()) return false;
  out = v.as<double>(); return out == out;
}
bool feedStale(const FeedPiece& p) {
  if (feedServer == 0 && p.src != 'h') return true;
  if (p.ts <= 0 || p.staleAfter <= 0 || !timeValid()) return false;
  return (double)time(nullptr) - p.ts > p.staleAfter;
}
void feedRemove(const String& id, char src = 'm') {
  for (size_t i = 0; i < feedPieces.size(); i++) if (feedPieces[i].id == id && feedPieces[i].src == src) { feedPieces.erase(feedPieces.begin() + i); return; }
}
void feedClearSrc(char src) { spotForget(src); if (src == 'm') feedServer = -1; for (size_t i = feedPieces.size(); i-- > 0;) if (feedPieces[i].src == src) feedPieces.erase(feedPieces.begin() + i); }
extern const char* const HA_KIND[][2];
// Readings are switched on and off together by the first part of their name: lexus.battery -> "m:lexus".
// Home Assistant's are grouped by what they measure: "h:temperature"
String feedItemKey(const FeedPiece& p) { return String(p.src) + ":" + p.id; }
String feedGroupKey(const FeedPiece& p) {
  if (p.src == 'h') return String("h:") + HA_KIND[p.order][0];
  int dot = p.id.indexOf('.'); String g = dot > 0 ? p.id.substring(0, dot) : p.id; g.toLowerCase();
  return String(p.src) + ":" + g;
}
String feedGroupName(const String& key) {          // "m:home_battery" -> "Home battery"
  String n = key.substring(2); n.replace("_", " "); n.replace("-", " ");
  if (n.length()) n.setCharAt(0, toupper(n[0]));
  return n.length() ? n : String("Other");
}
bool feedListHas(const String& list, const String& key) { return list.indexOf(("\n" + key + "\n").c_str()) >= 0; }
void feedListFlip(String& list, const String& key) {
  String k = "\n" + key + "\n";
  if (list.indexOf(k.c_str()) >= 0) list.replace(k.c_str(), "\n");
  else if (list.length() + key.length() < 3000) list += key + "\n";
}
bool feedSourceOn(char src) { return src == 'h' ? useHa : featFeed; }
// The reading's own switch: Mintyserver's are on unless switched off, Home Assistant's off unless switched on
bool feedPicked(const FeedPiece& p) { return p.src == 'h' ? feedListHas(haOn, p.id) : !feedListHas(feedItemsOff, feedItemKey(p)); }
// Switched on by the owner: its source, its group and the reading itself
bool feedIsOn(const FeedPiece& p) { return feedSourceOn(p.src) && !feedListHas(feedGroupsOff, feedGroupKey(p)) && feedPicked(p); }
int feedShownCount() { int n = 0; for (auto& p : feedPieces) if (feedIsOn(p)) n++; return min(n, FEED_SHOWN_MAX); }
// true if switching this group ('g', "m:lexus") or reading ('i', "m:lexus.odometer") on still fits in the 24 squares
bool feedRoomFor(char kind, const String& key) {
  int on = 0, add = 0;
  for (auto& p : feedPieces) {
    if (feedIsOn(p)) { on++; continue; }
    if (!feedSourceOn(p.src)) continue;
    if (kind == 'g' ? feedGroupKey(p) == key && feedPicked(p)
                    : feedItemKey(p) == key && !feedListHas(feedGroupsOff, feedGroupKey(p))) add++;
  }
  return on + add <= FEED_SHOWN_MAX;
}
// The n-th reading the panel shows (only the ones switched on), or nullptr
const FeedPiece* feedShownAt(int n) { if (n >= FEED_SHOWN_MAX) return nullptr; for (auto& p : feedPieces) if (feedIsOn(p) && n-- == 0) return &p; return nullptr; }
// The same for the panel, where a step of the Display order may show one source only (feedOnly)
int feedDrawCount() { int n = 0, all = 0; for (auto& p : feedPieces) if (feedIsOn(p)) { if (all++ >= FEED_SHOWN_MAX) break; if ((!feedOnly || p.src == feedOnly)) n++; } return n; }
const FeedPiece* feedDrawAt(int n) { int all = 0; for (auto& p : feedPieces) if (feedIsOn(p)) { if (all++ >= FEED_SHOWN_MAX) break; if ((!feedOnly || p.src == feedOnly) && n-- == 0) return &p; } return nullptr; }
// Mintyserver's first, each source lowest "order" first
void feedInsert(const FeedPiece& p) {
  size_t at = 0;
  auto before = [&](const FeedPiece& q) {
    if (q.src != p.src) return p.src == 'h';
    if (q.order != p.order) return q.order < p.order;
    int c = strcasecmp(q.full.c_str(), p.full.c_str());
    return c ? c < 0 : q.id < p.id;
  };
  while (at < feedPieces.size() && before(feedPieces[at])) at++;
  feedPieces.insert(feedPieces.begin() + at, p);
}
int feedCount(char src) { int n = 0; for (auto& p : feedPieces) if (p.src == src) n++; return n; }
void feedUpdate(const String& id, const uint8_t* payload, unsigned len) {
  bool blank = true; for (unsigned i = 0; i < len; i++) if (payload[i] > ' ') { blank = false; break; }
  if (blank) { if (id == "spotify.playing") spotForget('m'); feedRemove(id, 'm'); return; }
  if (len > FEED_MAX_BYTES) { feedIgnored++; return; }
  JsonDocument d;
  if (deserializeJson(d, payload, len) || !d.is<JsonObject>()) { feedIgnored++; return; }
  if (id.startsWith("spotify.")) { spotTake(id, d); return; }      // never a reading: Spotify shows only when its button on Home is pressed
  bool known = false; for (auto& q : feedPieces) if (q.id == id && q.src == 'm') known = true;
  FeedPiece p;
  p.id = id; p.src = 'm';
  p.text = feedClean(d["text"].is<const char*>() ? d["text"].as<const char*>() : "", 15); if (!p.text.length()) p.text = "--";
  p.label = feedClean(d["label"].is<const char*>() ? d["label"].as<const char*>() : "", 15);
  p.shortName = feedClean(d["short"].is<const char*>() ? d["short"].as<const char*>() : "", 4);
  if (!p.label.length()) p.label = p.shortName.length() ? p.shortName : feedClean(id.c_str(), 15);
  if (!p.shortName.length()) p.shortName = p.label.substring(0, 4);
  String lv = d["level"].is<const char*>() ? String(d["level"].as<const char*>()) : String("");
  p.level = lv == "ok" ? 1 : lv == "warn" ? 2 : lv == "alert" ? 3 : 0;
  double n;
  p.order = feedNumber(d["order"], n) ? (long)n : 1000000L;
  p.ts = feedNumber(d["ts"], n) ? n : 0;
  p.staleAfter = feedNumber(d["stale_after_s"], n) && n > 0 ? n : 0;
  p.bar = -1;
  double v, lo, hi;
  if (feedNumber(d["value"], v)) {
    bool hasLo = feedNumber(d["min"], lo), hasHi = feedNumber(d["max"], hi);
    String unit = d["unit"].is<const char*>() ? String(d["unit"].as<const char*>()) : String(""); unit.trim();
    if (!hasLo && !hasHi && unit == "%") { lo = 0; hi = 100; hasLo = hasHi = true; }   // a percentage needs no range
    if (hasLo && hasHi && hi > lo) p.bar = constrain((int)lround((v - lo) * 100.0 / (hi - lo)), 0, 100);
  }
  if (!known && feedCount('m') >= FEED_MAX) {      // the list is full: a switched-off reading with a higher order makes way
    int drop = -1;
    for (int i = (int)feedPieces.size() - 1; i >= 0 && drop < 0; i--) if (feedPieces[i].src == 'm' && !feedIsOn(feedPieces[i]) && feedPieces[i].order > p.order) drop = i;
    if (drop < 0) {
      feedIgnored++;
      if (!feedWarnedFull) { feedWarnedFull = true; logEvent("Data feed: more than " + String(FEED_MAX) + " readings, the extra ones are ignored"); }
      return;
    }
    feedPieces.erase(feedPieces.begin() + drop);
  }
  // 2.5.0: a reading the board has not met before arrives switched off, so the 24 squares only ever fill
  // with readings the owner picked. One it has met keeps the state it was left in. A board upgraded from
  // an older version first learns the readings it already shows: for ten minutes from the first one they
  // are met without being switched off (unless all 24 squares are taken).
  if (!known && !feedListHas(feedSeen, feedItemKey(p))) {
    String key = feedItemKey(p);
    while (feedSeen.length() + key.length() > 3000) { int cutAt = feedSeen.indexOf('\n', 1); if (cutAt < 0) break; feedSeen = feedSeen.substring(cutAt); }   // the oldest make way
    feedSeen += key + "\n";
    bool learning = false;
    if (feedLearn == -1) {
      if (!feedLearnSet) { feedLearnSet = true; feedLearnEnd = millis() + 600000UL; }
      learning = (long)(millis() - feedLearnEnd) < 0;
      if (!learning) feedLearn = 0;
    }
    int on = 0; for (auto& q : feedPieces) if (feedIsOn(q)) on++;
    if ((!learning || on >= FEED_SHOWN_MAX) && !feedListHas(feedItemsOff, key)) feedListFlip(feedItemsOff, key);
    saveFeatures();
  }
  feedRemove(id, 'm');
  feedInsert(p);
}
// One MQTT message. true = it belonged to the feed.
bool feedMessage(const String& topic, const uint8_t* payload, unsigned len) {
  if (!feedActive.length()) return false;
  if (topic == FEED_STATUS_TOPIC) {
    String v; for (unsigned i = 0; i < len && i < 16; i++) v += (char)tolower(payload[i]);
    v.trim();
    feedServer = v == "online" ? 1 : v == "offline" ? 0 : -1;
    return true;
  }
  if (!topic.startsWith(feedActive + "/")) return false;
  String item = topic.substring(feedActive.length() + 1);
  if (!item.length() || item.length() > 60 || item.indexOf('/') >= 0 || item.indexOf(' ') >= 0) return true;
  feedUpdate(item, payload, len);
  return true;
}
const int FEED_ROWS = 3, FEED_PITCH = 11, FEED_COLS = 21;
int feedPages() { return max(1, (feedDrawCount() + FEED_ROWS - 1) / FEED_ROWS); }
// Canvas values on this page: 1 name, 2 reading with no level, 3 ok, 4 warn, 5 alert;
// +8 = stale (dimmer), +16 = the unfilled part of a bar.
// 6 and 7: a song's track and artist, in the colour chosen for them
uint8_t songR = 255, songG = 255, artistR = 255, artistG = 128;
void songColours(int c) {
  colLevels(c, WM_COL_PAL, songR, songG);
  if (c == 2) { artistR = 255; artistG = 128; return; }          // amber, as it always was: the artist in orange
  int a = colSane(CUSTOM_COL | (songR * 6 / 10) << 8 | (songG * 6 / 10), 4);      // else a darker shade of the track's colour
  artistR = a >> 8 & 255; artistG = a & 255;
}
void feedColour(uint8_t v, uint8_t& r, uint8_t& g) {
  r = g = 0;
  switch (v & 7) {
    case 1: r = 255; g = 128; break;        // names: orange
    case 2: r = 255; g = 255; break;        // readings with no level
    case 3: g = 255; break;                 // ok: green
    case 4: r = 255; g = 150; break;        // warn: amber
    case 5: r = 255; break;                 // alert: red
    case 6: r = songR; g = songG; break;
    case 7: r = artistR; g = artistG; break;
    default: return;
  }
  if (v & 8)  { r = (uint16_t)r * 35 / 100; g = (uint16_t)g * 35 / 100; }
  if (v & 16) { r = (uint16_t)r * 22 / 100; g = (uint16_t)g * 22 / 100; }
}
void presentFeed() {                        // the canvas in the feed's colours, with the mini clock in its corner
  uint8_t* buf = canvas.getBuffer();
  for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) { uint8_t r, g; feedColour(buf[y * W + x], r, g); cornerAt(x, y, r, g); putPixel(x, y, r, g); }
  dma->flipDMABuffer();
}
// A reading's name in at most room letters. The sender's short form has four letters at most (LEXUS becomes
// LEXU), so it is used only where no more than that fits.
String fitName(const String& label, const String& brief, int room) {
  if ((int)label.length() <= room) return label;
  if (room <= 4) return brief.substring(0, max(0, room));
  String s = label.substring(0, room); int gap = s.lastIndexOf(' ');
  if (gap > 0 && room - gap - 1 < 3 && label[room] != ' ') s = s.substring(0, gap);      // one or two letters of a word say nothing
  s.trim(); return s;
}
// The readings on the panel now, and the height the first one starts at. Returns how many
int feedRows(const FeedPiece** row, int& top) {
  int page = min(feedPages() - 1, (int)((millis() - infoStart) / max(1UL, infoPageMs))), n = 0;
  while (n < FEED_ROWS && (row[n] = feedDrawAt(page * FEED_ROWS + n))) n++;
  top = n ? max(0, (H - (FEED_PITCH * (n - 1) + (row[n - 1]->bar >= 0 ? 10 : 7))) / 2) : 0;
  return n;
}
int feedRoom(const FeedPiece& p, int lost) { return max(0, (W - lost - ((int)p.text.length() * 6 - 1) - 2) / 6); }      // for its name: a letter and its gap are six lights
bool feedTopFits() {
  const FeedPiece* row[FEED_ROWS]; int top;
  return !feedRows(row, top) || top >= 8 || (int)row[0]->label.length() <= feedRoom(*row[0], W - largeRoom());
}
void drawFeed() {
  canvas.fillScreen(0);
  const FeedPiece* row[FEED_ROWS]; int top, n = feedRows(row, top);
  if (n > 0) {
    canvas.setTextSize(1);
    for (int i = 0; i < n; i++) {
      const FeedPiece& p = *row[i];
      int y = top + i * FEED_PITCH;
      uint8_t dimmer = feedStale(p) ? 8 : 0;
      uint8_t col = (p.level ? 2 + p.level : 2) | dimmer;
      int lost = y < cornerH ? cornerW : 0;                 // the always-on clock takes the end of this row
      String name = fitName(p.label, p.shortName, feedRoom(p, lost));
      if (name.length()) { canvas.setTextColor(1 | dimmer); canvas.setCursor(0, y); canvas.print(name); }
      canvas.setTextColor(col); canvas.setCursor(W - lost - ((int)p.text.length() * 6 - 1), y); canvas.print(p.text);
      if (p.bar >= 0 && y + 9 < H) {
        int full = (p.bar * W + 50) / 100;
        canvas.fillRect(0, y + 8, W, 2, col | 16);
        if (full > 0) canvas.fillRect(0, y + 8, full, 2, col);
      }
    }
  }
  presentFeed();
}
String feedStatus() {
  if (!featFeed) return "off";
  if (!mqHost.length()) return "on, but it has no broker address";
  String pfx = feedCleanPrefix(feedPrefix);
  if (!pfx.length()) return "on, but the feed topic is not usable";
  int stale = 0, all = 0; for (auto& p : feedPieces) if (p.src == 'm') { all++; if (feedStale(p)) stale++; }
  String r = String(all) + (all == 1 ? " piece (" : " pieces (") + String(stale) + " stale) on " + pfx + ", " +
             (feedServer == 1 ? "Mintyserver online" : feedServer == 0 ? "Mintyserver offline" : "no Mintyserver status seen");
  if (feedIgnored) r += ", " + String(feedIgnored) + " ignored";
  return r;
}

bool infoShowing() { return infoPage >= 0; }
bool infoAvailable(int p) {
  switch (p) {
    case IP_WEATHER:   return featWeather && wx.ok;
    case IP_NEWS:      return featNews && headlines.size();
    case IP_COUNTDOWN: return featCountdown && countdownDays() >= 0;
    case IP_FEED:      return feedDrawCount() > 0;
  }
  return false;
}
bool liveBusyScreen() { return infoPage == IP_NEWS || timerOnScreen() || timerAlarmOn(); }

int weatherTop(const String& town) { return 8 * 6 + (int)town.length() * 6 - 1; }      // how wide WEATHER and the town are
void drawWeather() {
  canvas.fillScreen(0);
  String town = upperAscii(wxPlace, 12);
  if (weatherTop(town) <= W - cornerW) infoText("WEATHER", 0, 0, P_ORANGE);      // no room for both: the town alone
  infoText(town, 0, 0, P_DIMRED, 2);
  String t = String((int)lroundf(wx.temp)) + (char)248 + "C";
  infoText(t, 0, 9, P_TEXT, 0, 2);
  String cond = wmoText(wx.code);
  infoText(cond.length() > 12 ? cond.substring(0, 12) : cond, 54, 9, P_TEXT);
  infoText("HI " + String((int)lroundf(wx.hi)) + " LO " + String((int)lroundf(wx.lo)), 54, 17, P_ORANGE);
  infoText("RAIN " + String(wx.rain) + "%  WIND " + String((int)lroundf(wx.wind)) + "MPH", 0, 25, P_ORANGE, 1);
  present(true, true);
}
// A feed whose text has a colour of its own: big is drawn in it, and the picture goes to the panel
void presentText(const String& big, int x, int y, int align, int size, int c) {
  uint8_t r = customR, g = customG;                              // these belong to a message
  infoText(big, x, y, colPal(c, WM_COL_PAL), align, size);
  present(true, true);
  customR = r; customG = g;
}
void paintNews(const String& h, int x, int c) {
  canvas.fillScreen(0);
  infoText("NEWS", 0, 0, P_ORANGE);
  presentText(h, x, 12, 0, 2, c);
}
void drawNews() {
  if (!headlines.size()) { canvas.fillScreen(0); present(true, true); return; }
  String& h = headlines[newsIdx % headlines.size()];
  long px = (long)(millis() - infoStart) * 60 / 1000;           // 60 pixels a second
  int x = W - (int)px;
  paintNews(h, x, newsCol);
  if (x + (int)h.length() * 12 < 0) {                            // this headline has gone past
    newsIdx++; newsShown++; infoStart = millis();
  }
}
// "ARS 2-1 CHE" from x: the teams in red, the score green while it is being played (colours as in feedColour).
// Returns where the next word goes.
int drawScore(const Match& m, int x, int y, bool playing, uint8_t dim = 0) {
  String score = String((int)m.hs) + "-" + String((int)m.as);
  auto put = [&](const String& w, uint8_t c) { infoText(w, x, y, c | dim); x += ((int)w.length() + 1) * 6; };
  put(m.h, 5); put(score, playing ? 3 : 2); put(m.a, 5);
  return x;
}
int scoreWidth(const Match& m) { return ((int)strlen(m.h) + (int)strlen(m.a) + (int)(String((int)m.hs) + String((int)m.as)).length() + 3) * 6 - 1; }
int footWidth(const Match& m) { return scoreWidth(m) + (m.state == 'l' ? 0 : 18); }      // with its HT or FT
// Every match being played, three at a time and round again; after the last one, the results
bool footShow = false; unsigned long footStart = 0, footDraw = 0;
void drawFootball() {
  footDraw = millis();
  bool old; auto rows = footPanel(time(nullptr), old);
  int n = rows.size(), page = n ? (int)((millis() - footStart) / FB_PAGE_MS % (unsigned long)((n + FB_ROWS - 1) / FB_ROWS)) : 0;
  int top = max(0, (H - (FEED_PITCH * (min(FB_ROWS, n) - 1) + 7)) / 2);          // the last page starts at the same height
  cornerPrepare(false, !n || top >= 8 || footWidth(*rows[page * FB_ROWS]) <= largeRoom()); canvas.fillScreen(0);
  for (int i = page * FB_ROWS; i < n && i < (page + 1) * FB_ROWS; i++) {
    const Match& m = *rows[i]; int y = top + (i - page * FB_ROWS) * FEED_PITCH; uint8_t dim = old ? 8 : 0;
    int x = drawScore(m, 0, y, footPlaying(m), dim);
    if (m.state != 'l' && (y >= cornerH || footWidth(m) <= W - cornerW)) infoText(m.state == 'h' ? "HT" : "FT", x, y, 1 | dim);
  }
  presentFeed(); cornerOff();
}
bool serviceFootball() {     // true while the scores own the panel
  if (footShow && millis() - footDraw < 500) return true;
  bool old, any = footPanel(time(nullptr), old).size() > 0;
  if (!any) { if (footShow) { footShow = false; lastClockDraw = 0; } return false; }
  if (!footShow) { if (infoShowing()) endInfo(); footShow = true; footStart = millis(); }
  drawFootball();
  return true;
}
void showFootball(bool on) {  // the button on Home; it stays as left until it is pressed again
  fbOn = on; saveFeatures();
  goals.clear(); goalOn = false; footShow = false; lastClockDraw = 0;
  if (on) { fbNext = 0; fbWide = ""; stopAnimation(); if (!noteMode && !testActive && !playMode) serviceFootball(); }
  if (!noteMode && !player.active && !testActive) showCurrent();
}
// GOAL! (or RED CARD) above the score for half a minute, one after another, with a coloured tile beside the
// side it belongs to. It shows over the scores.
const unsigned long GOAL_MS = 30000;
bool goalOn = false; unsigned long goalStart = 0, goalDraw = 0;
void drawGoal() {
  goalDraw = millis();
  const Goal& g = goals[0]; unsigned long ms = millis() - goalStart; uint8_t col = g.red ? 5 : 3;
  const char* big = g.red ? "RED CARD" : "GOAL!"; int bw = (int)strlen(big) * 12 - 2;
  cornerPrepare(false, bw <= largeRoom()); canvas.fillScreen(0);
  bool under = bw > W - cornerW;                       // too wide to stand beside a large mini clock: just below it
  if (g.red || ms > 4000 || (ms / 400) % 2 == 0) infoText(big, max(0, min((W - bw) / 2, W - cornerW - bw)), under ? cornerH : 2, col, 0, 2);    // GOAL! flashes for the first four seconds
  int w = scoreWidth(g.m), x = (W - w) / 2, y = under ? 24 : 22;
  drawScore(g.m, x, y, false);
  canvas.fillRect(g.home ? x - 11 : x + w + 4, y, 7, 7, col);
  presentFeed(); cornerOff();
}
bool serviceGoal() {         // true while a goal owns the panel
  if (!goals.size()) return false;
  if (!goalOn) { if (infoShowing()) endInfo(); goalOn = true; goalStart = millis(); drawGoal(); return true; }
  if (millis() - goalStart >= GOAL_MS) { goals.erase(goals.begin()); goalOn = false; lastClockDraw = 0; footDraw = millis() - 500; return goals.size() ? serviceGoal() : false; }
  if (millis() - goalDraw >= 200) drawGoal();
  return true;
}
void drawCountdown() {
  canvas.fillScreen(0);
  long d = countdownDays();
  String name = upperAscii(cdName, min(21, (W - cornerW + 1) / 6)); name.trim();
  int nw = (int)name.length() * 6 - 1;
  infoText(name, min((W - nw) / 2, W - cornerW - nw), 2, P_ORANGE);      // in the middle, or as near as the mini clock lets it
  String big = d == 0 ? String("TODAY!") : d == 1 ? String("TOMORROW") : d < 0 ? String("-- DAYS") : String(d) + " DAYS";      // -- only in the picture on its page
  presentText(big, 0, 14, 1, big.length() <= 10 ? 2 : 1, cdCol);
}
// Does the feed's top line, uncut, fit beside the large mini clock?
bool infoTopFits(int p) {
  if (p == IP_WEATHER) return weatherTop(upperAscii(wxPlace, 12)) <= largeRoom();
  if (p == IP_COUNTDOWN) return (int)upperAscii(cdName, 21).length() * 6 - 1 <= largeRoom();
  return p != IP_FEED || feedTopFits();
}
void drawInfo() {
  lastInfoDraw = millis();
  cornerPrepare(false, !clockAdapt || infoTopFits(infoPage));
  switch (infoPage) {
    case IP_WEATHER: drawWeather(); break;
    case IP_NEWS: drawNews(); break;
    case IP_COUNTDOWN: drawCountdown(); break;
    case IP_FEED: drawFeed(); break;
  }
  cornerOff();
}
bool startNextInfo() {        // picks the next available page; false if none
  infoOrdered = false; feedOnly = 0; infoPageMs = 10000;
  for (int i = 0; i < IP_N; i++) {
    int p = (infoNext + i) % IP_N;
    if (infoAvailable(p)) {
      infoPage = p; infoNext = (p + 1) % IP_N; infoStart = infoBegan = millis(); newsShown = 0;
      drawInfo(); return true;
    }
  }
  return false;
}
void showInfoNow() {          // run through every available page once
  int n = 0; for (int p = 0; p < IP_N; p++) if (infoAvailable(p)) n++;
  if (!n) return;
  if (noteMode) exitNote();
  stopAnimation(); infoQueue = n - 1; infoNext = 0;
  startNextInfo();
}
void endInfo() { infoPage = -1; lastInfoEnd = millis(); infoQueue = 0; infoOrdered = false; feedOnly = 0; }
// Called from serviceDisplay. true = a feed page is on screen.
bool serviceInfo() {
  if (infoPage < 0) return false;
  if (!infoAvailable(infoPage)) { endInfo(); return false; }
  bool done = infoPage == IP_FEED ? millis() - infoStart >= infoPageMs * feedPages()                  // every page of readings gets its turn
              : infoOrdered ? millis() - infoBegan >= infoPageMs
              : infoPage == IP_NEWS ? (newsShown >= (infoQueue ? 1 : 2) || millis() - infoStart > 60000UL && newsShown > 0)
                                    : millis() - infoStart >= infoPageMs;
  if (done) {
    if (!infoOrdered && infoQueue > 0) { infoQueue--; if (startNextInfo()) return true; }
    endInfo(); return false;
  }
  if (infoPage == IP_NEWS ? millis() - lastInfoDraw >= 30 : millis() - lastInfoDraw >= 1000) drawInfo();
  return true;
}

// ---------------- the Display order (2.7.0) ----------------
// The steps the owner listed, one after another, round and round. Inside an Animations step
// animations follow each other until the step's time is up, and the one playing then is allowed to
// finish. A feeds step shares its time equally between its screens. A step with nothing to show
// (switched off, no card, no readings) is passed over. A message, a test or "Show what's playing"
// interrupts; the order carries on afterwards.
int ordIdx = -1; char ordNow = 0; unsigned long ordStart = 0, ordMs = 0, ordTried = 0;
int ordPages[IP_N]; int ordPageN = 0, ordPageI = 0; unsigned long ordPageMs = 0; char ordSrc = 0;
void orderChanged() { ordIdx = -1; ordNow = 0; ordPageN = ordPageI = 0; ordTried = 0; if (infoOrdered) endInfo(); }
bool ordStartAnim() {
  if (animEveryMin <= 0 || !sdOk || !enabledAnims.size() || screenDark()) return false;
  return startAnimation(enabledAnims[esp_random() % enabledAnims.size()]);
}
bool ordStartPage() {         // the next screen of a feeds step; false when there are no more
  while (ordPageI < ordPageN) {
    int p = ordPages[ordPageI++];
    feedOnly = ordSrc;
    if (!infoAvailable(p)) { feedOnly = 0; continue; }
    infoPage = p; infoStart = infoBegan = millis(); newsShown = 0; infoQueue = 0; infoOrdered = true;
    infoPageMs = p == IP_FEED ? max(1000UL, ordMs / (unsigned long)feedPages()) : ordPageMs;
    drawInfo();
    return true;
  }
  return false;
}
bool ordBegin(int i) {
  char k = ordKind[i];
  ordMs = (unsigned long)ordSecs[i] * 1000UL; ordStart = millis(); ordPageN = ordPageI = 0; ordSrc = 0;
  if (k == 'c') { lastClockDraw = millis(); drawClock(); }
  else if (k == 'a') { if (!ordStartAnim()) return false; }
  else if (k == 'b') {
    for (int p = 0; p < IP_FEED; p++) if (infoAvailable(p)) ordPages[ordPageN++] = p;
    if (!ordPageN) return false;
    ordPageMs = max(1000UL, ordMs / (unsigned long)ordPageN);
    if (!ordStartPage()) return false;
  } else {
    if (!feedSourceOn(k)) return false;
    ordSrc = k; ordPages[0] = IP_FEED; ordPageN = 1;
    if (!ordStartPage()) return false;
  }
  ordNow = k;
  return true;
}
void serviceOrder() {
  unsigned long now = millis();
  if (ordNow == 'c' && now - ordStart < ordMs) { if (now - lastClockDraw >= 500) { lastClockDraw = now; drawClock(); } return; }
  if (ordNow == 'a' && now - ordStart < ordMs && ordStartAnim()) return;          // time left: another animation
  if ((ordNow == 'b' || ordNow == 'm' || ordNow == 'h') && ordStartPage()) return;
  if (!ordNow && ordTried && now - ordTried < 500) {                              // nothing could show a moment ago: the clock
    if (now - lastClockDraw >= 500) { lastClockDraw = now; drawClock(); }
    return;
  }
  ordNow = 0;
  for (int i = 0; i < ordN; i++) { ordIdx = (ordIdx + 1) % ordN; if (ordBegin(ordIdx)) { ordTried = 0; return; } }
  ordTried = now ? now : 1;
  if (now - lastClockDraw >= 500) { lastClockDraw = now; drawClock(); }
}

// ---------------- Show what's playing (2.7.0) ----------------
// The track playing on Spotify, from the five "spotify" pieces of the data feed (shared-contract.md
// v0.9): spotify.track, .artist, .playing, .progress and .art, or from Home Assistant's Spotify player
// (haReadMusic). The board uses them whether or not they are switched on as
// readings, and only listens. This board has no picture: spotify.art is not used.
const char* const PLAY_NAMES[5] = {"Until the music stops", "30 minutes", "1 hour", "2 hours", "Until I stop it"};
const unsigned long PLAY_QUIET_MS = 120000UL;   // "Until the music stops": this long with nothing playing
int playMode = 0;             // 0 off, 1 until the music stops, 2 for a set time, 3 until the owner stops it
unsigned long playUntil = 0, playQuietAt = 0, lastPlayDraw = 0, playT0 = 0; bool playQuiet = false, playScroll = false;
bool spotDirect(); void spotAskNow();
int spotSrc() { if (featFeed && spotM && spot[0].have) return 0; if (haReady() && spotH && spot[1].have) return 1; return spotDirect() ? 2 : -1; }   // Mintyserver first, then Home Assistant, then Spotify itself
bool spotAvailable() { return spotSrc() >= 0; }
bool spotStale(const Spot& s) { return s.stale > 0 && s.ts > 0 && timeValid() && (double)time(nullptr) - s.ts > s.stale; }
bool spotPlaying() { int i = spotSrc(); return i >= 0 && spot[i].playing && !spotStale(spot[i]); }
// Where the track has got to, in seconds: the board counts forward itself, never past the end. -1 = not known
double spotPos(const Spot& s) {
  if (s.pos < 0 || s.len <= 0) return -1;
  double p = s.pos;
  if (s.playing && !spotStale(s)) p += timeValid() && s.pts > 0 ? (double)time(nullptr) - s.pts : (millis() - s.pat) / 1000.0;
  return p < 0 ? 0 : p > s.len ? s.len : p;
}
String spotClock(double secs) { int v = secs < 0 ? 0 : (int)secs; char b[12]; snprintf(b, sizeof(b), "%d:%02d", v / 60, v % 60); return b; }
void spotTake(const String& id, JsonDocument& d) {
  Spot& s = spot[0];
  String n = id.substring(8); double v;
  String text = feedClean(d["text"].is<const char*>() ? d["text"].as<const char*>() : "", 60);
  if (text == "--") text = "";
  if (n == "track") s.track = text;
  else if (n == "artist") s.artist = text;
  else if (n == "playing") {
    s.have = true; s.playing = feedNumber(d["value"], v) && v == 1; s.paused = !s.playing && text == "PAUSED";
    s.ts = feedNumber(d["ts"], v) ? v : 0; s.stale = feedNumber(d["stale_after_s"], v) && v > 0 ? v : 0;
  } else if (n == "progress") {
    s.pos = feedNumber(d["value"], v) ? v : -1; s.len = feedNumber(d["max"], v) ? v : 0; s.pts = feedNumber(d["ts"], v) ? v : 0; s.pat = millis();
  }
}
void spotForget(char src) { spot[src == 'h' ? 1 : src == 'd' ? 2 : 0] = Spot(); }
void playLine(const String& t, int y, uint8_t col) {         // one line of text; a long one moves along after two seconds
  int w = (int)t.length() * 6;
  canvas.setTextColor(col);
  if (w <= W) { canvas.setCursor(0, y); canvas.print(t); return; }
  playScroll = true;
  long el = (long)(millis() - playT0) - 2000;
  int span = w + 30, off = el <= 0 ? 0 : (int)((el * 30 / 1000) % span);
  canvas.setCursor(-off, y); canvas.print(t);
  if (span - off < W) { canvas.setCursor(span - off, y); canvas.print(t); }
}
void paintPlaying(int i, bool bar, int c) {                  // i: whose song, as spotSrc() says it; 3 is the made-up one
  canvas.fillScreen(0); canvas.setTextSize(1); canvas.setTextWrap(false);
  songColours(c);
  if (i < 0 || (!spot[i].track.length() && !spot[i].artist.length())) {
    const char* w = i == 2 && !spot[2].have ? "SPOTIFY" : "NOTHING PLAYING";      // Spotify has not answered yet
    canvas.setTextColor(1); canvas.setCursor((W - (int)strlen(w) * 6) / 2, 12); canvas.print(w);
  } else {
    const Spot& s = spot[i];
    bool live = s.playing && !spotStale(s);
    int top = bar ? 1 : 7;                                  // without the time bar the names are in the middle
    playLine(s.track, top, 6);
    playLine(s.artist, top + 10, 7);
    double pos = spotPos(s);
    if (!bar) {}
    else if (pos >= 0) {                                             // the bar along the bottom, the song's length at its right
      String len = spotClock(s.len);
      int tw = (int)len.length() * 6 - 1, bw = W - tw - 4;
      int full = (int)(pos * bw / s.len + 0.5);
      uint8_t col = live ? 3 : (3 | 8);
      canvas.fillRect(0, 26, bw, 3, col | 16);
      if (full > 0) canvas.fillRect(0, 26, full, 3, col);
      canvas.setTextColor(1); canvas.setCursor(W - tw, 24); canvas.print(len);
    } else if (!live) {
      canvas.setTextColor(1 | 8); canvas.setCursor(0, 24); canvas.print(s.paused ? "PAUSED" : "STOPPED");
    }
  }
  uint8_t* buf = canvas.getBuffer();
  for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) { uint8_t r, g; feedColour(buf[y * W + x], r, g); putPixel(x, y, r, g); }
  flipPanel();
}
void drawPlaying() {
  lastPlayDraw = millis(); playScroll = false;
  paintPlaying(spotSrc(), spotBar, spotCol);
}
// how: 0 until the music stops, 1 30 minutes, 2 1 hour, 3 2 hours, 4 until I stop it
bool showPlaying(int how) {
  if (!spotAvailable()) return false;
  how = constrain(how, 0, 4);
  if (!playMode) spotAskNow();
  playMode = how == 0 ? 1 : how == 4 ? 3 : 2;
  playUntil = millis() + (how == 1 ? 30UL : how == 2 ? 60UL : 120UL) * 60000UL;
  playQuiet = false; playT0 = millis(); goals.clear(); goalOn = false;
  if (infoShowing()) endInfo();
  stopAnimation(); wakeScreen();
  if (!noteMode && !testActive) drawPlaying();
  return true;
}
void stopPlaying() {
  if (!playMode) return;
  playMode = 0; lastClockDraw = 0;
  if (!noteMode && !player.active && !testActive) showCurrent();
}
bool servicePlaying() {       // true while what's playing owns the panel
  if (!playMode) return false;
  bool over = !spotAvailable();
  if (playMode == 2 && (long)(millis() - playUntil) >= 0) over = true;
  if (playMode == 1) {
    if (spotPlaying()) playQuiet = false;
    else if (!playQuiet) { playQuiet = true; playQuietAt = millis(); }
    else if (millis() - playQuietAt >= PLAY_QUIET_MS) over = true;               // a pause does not end it, two minutes of nothing does
  }
  if (over) { playMode = 0; lastClockDraw = 0; return false; }
  if (millis() - lastPlayDraw >= (playScroll ? 50UL : 500UL)) drawPlaying();
  return true;
}

// ---------------- Spotify asked directly (2.19.0) ----------------
// For owners with neither Mintyserver nor Home Assistant. Each owner has Spotify Premium, makes an app of their own at Spotify and
// types that app's Client ID here. Signing in is Spotify's "Authorization Code with PKCE": the board makes a secret for each attempt
// and keeps it, so no client secret is needed and the code that comes back is worth nothing to anyone else. Spotify returns people
// only to an https address, so they come back by way of a small page on the update website of TurboDMD Colour (docs/spotify there),
// which passes the code on to this board. The board's address travels in "state", after a random part that is good for one go.
// Spotify is asked only while the panel shows what is playing. A sign-in lasts six months, whatever the board does.
#define SPOT_RETURN "https://mintysoft2026.github.io/turbodmd-colour/spotify/"
#define SPOT_TOKEN_URL "https://accounts.spotify.com/api/token"
#define SPOT_NOW_URL "https://api.spotify.com/v1/me/player/currently-playing?additional_types=track,episode"
const uint32_t SPOT_LASTS = 180UL * 86400UL, SPOT_SOON = 14UL * 86400UL;
enum { SJ_OK, SJ_REFUSED, SJ_PROBLEM, SJ_WAIT };
String spotError, spotAccess;                                      // what is wrong, in plain words; the pass for an hour
unsigned long spotAccessUntil = 0, spotNext = 0, spotRestUntil = 0, spotQuietAt = 0; bool spotResting = false, spotQuiet = false;
SpotJob* spotJob = nullptr; extern bool installing;
String spotTryState, spotTryVerifier, spotTryId; unsigned long spotTryAt = 0;      // the attempt to sign in
uint32_t spotEnds() { return spotAt + SPOT_LASTS; }
bool spotSignedIn() { return spotToken.length() && spotId.length() && (!timeValid() || (uint32_t)time(nullptr) < spotEnds()); }
bool spotRanOut() { return spotAt && !spotSignedIn(); }            // signed in once, and not any more
bool spotSoon() { return spotSignedIn() && timeValid() && spotEnds() - (uint32_t)time(nullptr) < SPOT_SOON; }
bool spotDirect() { return featSpotify && spotSignedIn(); }
String spotDay(uint32_t at) { time_t n = at; struct tm t; localtime_r(&n, &t); char b[32]; strftime(b, sizeof(b), "%B %Y", &t); return String((int)t.tm_mday) + " " + b; }
String spotStatus() {
  if (!spotSignedIn()) return spotRanOut() ? "the sign-in has run out" : "not signed in";
  return String(featSpotify ? "on" : "off") + ", signed in until " + spotDay(spotEnds()) + (spotError.length() ? " (" + spotError + ")" : String(""));
}
// One request to Spotify. The certificate is always checked. rest: the seconds Spotify says to wait (429)
int spotHttp(const char* url, const String& bearer, const String& form, String& body, int& rest) {
  HTTPClient http; WiFiClientSecure tls;
  tls.setCACert(UPDATE_ROOT_CAS);
  http.setTimeout(8000); http.setConnectTimeout(6000); http.setFollowRedirects(HTTPC_DISABLE_FOLLOW_REDIRECTS);
  if (!http.begin(tls, url)) return -100;
  http.setUserAgent(PRODUCT_NAME "/" FW_VERSION);
  const char* keep[] = {"Retry-After"}; http.collectHeaders(keep, 1);
  int code;
  if (form.length()) { http.addHeader("Content-Type", "application/x-www-form-urlencoded"); code = http.POST(form); }
  else { http.addHeader("Authorization", "Bearer " + bearer); code = http.GET(); }
  if (code == 429) { rest = http.header("Retry-After").toInt(); if (rest <= 0) rest = 60; rest = min(rest, 86400); }
  else if (code != 204 && code > 0 && http.getSize() < 60000) body = http.getString();
  http.end();
  return code;
}
// A pass for an hour, from a code or from the sign-in. Fills in j.access, j.lasts and j.newToken
int spotPass(SpotJob& j, const String& form) {
  String body; int code = spotHttp(SPOT_TOKEN_URL, "", form, body, j.rest);
  if (code == 429) return SJ_WAIT;
  JsonDocument d; bool ok = !deserializeJson(d, body.c_str());
  if (code == 200 && ok && d["access_token"].is<const char*>()) {
    j.access = d["access_token"].as<const char*>(); j.newToken = d["refresh_token"] | ""; j.lasts = d["expires_in"] | 3600L; j.renewed = true;
    return SJ_OK;
  }
  String e; if (ok) e = d["error"] | "";
  if ((code == 400 || code == 401) && (e == "invalid_grant" || e == "invalid_client" || e == "unauthorized_client")) return SJ_REFUSED;
  j.problem = code < 0 ? "No connection" : "Spotify is not working at the moment";
  return SJ_PROBLEM;
}
int spotAsk(SpotJob& j) {                  // what is playing, into j.now
  String body; int code = 0; double t0 = 0;
  for (int go = 0; go < 2; go++) {
    if (!j.access.length()) {
      int r = spotPass(j, "grant_type=refresh_token&refresh_token=" + urlEncode(j.newToken.length() ? j.newToken : j.token) + "&client_id=" + urlEncode(j.id));
      if (r != SJ_OK) return r;
    }
    t0 = (double)time(nullptr); body = "";
    code = spotHttp(SPOT_NOW_URL, j.access, "", body, j.rest);
    if (code != 401) break;
    j.access = "";
  }
  if (code == 429) return SJ_WAIT;
  if (code == 403) { j.problem = "Spotify refused. Check that the account has Premium"; return SJ_PROBLEM; }
  JsonDocument d, f;
  f["is_playing"] = true; f["progress_ms"] = true;
  f["item"]["name"] = true; f["item"]["duration_ms"] = true; f["item"]["artists"][0]["name"] = true; f["item"]["show"]["name"] = true;
  if (code != 204 && (code != 200 || (body.length() && deserializeJson(d, body.c_str(), DeserializationOption::Filter(f))))) {
    j.problem = code < 0 ? "No connection" : "Spotify is not working at the moment"; return SJ_PROBLEM; }
  JsonVariantConst it = d["item"]; Spot& s = j.now;
  s.have = true; s.playing = d["is_playing"] | false; s.paused = !s.playing && !it.isNull();
  s.track = feedClean(it["name"] | "", 60);
  String who; for (JsonVariantConst a : it["artists"].as<JsonArrayConst>()) { if (who.length()) who += ", "; who += a["name"] | ""; }
  if (!who.length()) who = it["show"]["name"] | "";
  s.artist = feedClean(who.c_str(), 60);
  s.len = (it["duration_ms"] | 0.0) / 1000; s.pos = s.len > 0 ? (d["progress_ms"] | -1000.0) / 1000 : -1;
  s.ts = s.pts = t0; s.stale = 60; s.pat = millis();
  return SJ_OK;
}
void spotTask(void* p) { SpotJob* j = (SpotJob*)p; j->result = spotAsk(*j); j->done = true; vTaskDelete(nullptr); }
void spotKeepPass(const SpotJob& j) {
  if (!j.renewed || !j.access.length()) return;
  spotAccess = j.access; spotAccessUntil = millis() + (unsigned long)max(60L, j.lasts - 60) * 1000UL;
}
void spotEnd() { spotAccess = ""; spotToken = ""; spotError = ""; spotForget('d'); }
void spotAskNow() {                        // the button on Home was pressed: an old song must not flash past
  if (spot[2].have && spotStale(spot[2])) spotForget('d');
  spotNext = millis(); spotQuiet = false;
}
void spotAnswer(SpotJob& j) {
  if (j.token != spotToken || j.id != spotId) return;             // signed out, or in again, meanwhile
  unsigned long now = millis();
  spotKeepPass(j);
  if (!j.access.length()) spotAccess = "";
  if (j.newToken.length() && j.newToken != spotToken) {           // the old one stops working
    spotToken = j.newToken; prefs.begin("runboard", false); prefs.putString("spotTok", spotToken); prefs.end();
  }
  if (j.result == SJ_REFUSED) {
    spotEnd(); saveFeatures();
    logEvent("Spotify: the sign-in has ended. Sign in again under Feeds, Built-in feeds, Spotify");
    return;
  }
  if (j.result == SJ_WAIT) { spotResting = true; spotRestUntil = now + (unsigned long)max(5, j.rest) * 1000UL; j.problem = "Spotify asked the board to wait"; }
  if (j.result != SJ_OK) {
    if (spotError != j.problem) logEvent("Spotify: " + j.problem);
    spotError = j.problem; spotNext = now + 30000UL; return;
  }
  spotError = ""; spot[2] = j.now; spotNext = now + 10000UL;
  if (j.now.playing) {
    spotQuiet = false;
    if (j.now.len > 0 && j.now.pos >= 0) { double left = max(2.0, j.now.len - j.now.pos + 1); if (left < 10) spotNext = now + (unsigned long)(left * 1000); }      // the next song, as soon as it starts
  } else if (!spotQuiet) { spotQuiet = true; spotQuietAt = now; }
  else if (now - spotQuietAt > 180000UL) spotNext = now + 30000UL;
}
void serviceSpotify() {
  if (spotJob) {
    if (!spotJob->done) return;
    spotAnswer(*spotJob); delete spotJob; spotJob = nullptr;
  }
  if (!playMode || spotSrc() != 2 || !wifiUp() || !timeValid() || installing) return;
  unsigned long now = millis();
  if (spotResting && (long)(now - spotRestUntil) >= 0) spotResting = false;
  if (spotResting || (long)(now - spotNext) < 0) return;
  spotNext = now + 10000UL;
  spotJob = new SpotJob; spotJob->id = spotId; spotJob->token = spotToken;
  if (spotAccess.length() && (long)(now - spotAccessUntil) < 0) spotJob->access = spotAccess;
  if (xTaskCreatePinnedToCore(spotTask, "spotify", 10240, spotJob, 1, nullptr, 0) != pdPASS) { delete spotJob; spotJob = nullptr; spotNext = now + 30000UL; }
}
bool spotBusy() { return spotJob != nullptr; }      // the board's other questions to the internet wait: two secure connections at once take a lot of memory
// ---- signing in ----
// A Host header, if it is an address on a home network: "192.168.1.20", "turbodmd.local"
String homeAddress(String h) {
  h.toLowerCase(); int colon = h.indexOf(':'); String name = colon >= 0 ? h.substring(0, colon) : h;
  if (colon >= 0) { String port = h.substring(colon + 1); if (!port.length() || port.length() > 5) return ""; for (size_t i = 0; i < port.length(); i++) if (!isDigit(port[i])) return ""; }
  int a, b, c, d; char more;
  if (sscanf(name.c_str(), "%3d.%3d.%3d.%3d%c", &a, &b, &c, &d, &more) == 4 && a >= 0 && b >= 0 && b < 256 && c >= 0 && c < 256 && d >= 0 && d < 256)
    return a == 10 || a == 127 || (a == 192 && b == 168) || (a == 172 && b > 15 && b < 32) || (a == 169 && b == 254) || (a == 100 && b > 63 && b < 128) ? h : String("");
  if (!name.endsWith(".local") || name.length() < 7 || name.length() > 70) return "";
  for (size_t i = 0; i + 6 < name.length(); i++) if (!isalnum((unsigned char)name[i]) && name[i] != '-') return "";
  return h;
}
String randomHex(int words) { String s; char b[12]; for (int i = 0; i < words; i++) { snprintf(b, sizeof(b), "%08x", (unsigned)esp_random()); s += b; } return s; }
String spotChallenge(const String& verifier) {      // SHA-256 in base64url, without padding
  static const char* A = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
  uint8_t h[33] = {0}; mbedtls_sha256((const unsigned char*)verifier.c_str(), verifier.length(), h, 0);
  String o; for (int i = 0; i < 33; i += 3) { uint32_t v = (uint32_t)h[i] << 16 | h[i + 1] << 8 | h[i + 2]; for (int k = 18; k >= 0; k -= 6) o += A[v >> k & 63]; }
  return o.substring(0, 43);
}
// "" and the address at Spotify to send the owner to, or what is wrong
String spotBegin(const String& typed, const String& host, String& to) {
  String id; for (size_t i = 0; i < typed.length(); i++) if ((unsigned char)typed[i] > ' ') id += typed[i];
  if (!id.length()) id = spotId;
  if (!id.length()) return "Type the Client ID";
  bool ok = id.length() >= 16 && id.length() <= 64; for (size_t i = 0; i < id.length(); i++) if (!isalnum((unsigned char)id[i])) ok = false;
  if (!ok) return "That is not a Client ID. It is 32 letters and numbers";
  String back = homeAddress(host); if (!back.length()) back = homeAddress(WiFi.localIP().toString());
  if (!back.length()) return "Open this page at the board's home address first";
  spotTryId = id; spotTryVerifier = randomHex(8); spotTryState = randomHex(4) + "~" + back; spotTryAt = millis();
  to = "https://accounts.spotify.com/authorize?response_type=code&scope=user-read-currently-playing&code_challenge_method=S256&show_dialog=true&client_id=" + id +
       "&redirect_uri=" + urlEncode(SPOT_RETURN) + "&state=" + urlEncode(spotTryState) + "&code_challenge=" + spotChallenge(spotTryVerifier);
  return "";
}
// Back from Spotify: "" when signed in, or what went wrong
String spotFinish(const String& code, const String& state, const String& error) {
  if (!spotTryState.length() || millis() - spotTryAt > 900000UL || state != spotTryState) return "That sign-in is too old. Please try again";
  spotTryState = "";                                              // good for one go only
  if (error.length() || !code.length()) return error == "access_denied" ? "You did not agree on Spotify's page" : "Spotify did not accept the sign-in";
  if (!timeValid()) return "The board does not know the time yet. Please try again";
  SpotJob j; int r = spotPass(j, "grant_type=authorization_code&code=" + urlEncode(code) + "&redirect_uri=" + urlEncode(SPOT_RETURN) + "&client_id=" + spotTryId + "&code_verifier=" + spotTryVerifier);
  if (r == SJ_WAIT) return "Spotify asked the board to wait";
  if (r == SJ_PROBLEM) return j.problem;
  if (r != SJ_OK || !j.newToken.length()) return "Spotify did not accept the sign-in";
  spotEnd(); spotId = spotTryId; spotTryId = ""; spotToken = j.newToken; spotAt = (uint32_t)time(nullptr); spotResting = false; spotNext = millis();
  spotKeepPass(j); saveFeatures();                                // featSpotify stays as it is: off until the owner says ON
  logEvent("Spotify: signed in until " + spotDay(spotEnds()));
  return "";
}

// ---------------- Home Assistant feeds (2.10.0) ----------------
// The board reads the owner's Home Assistant over the home network. The owner gives two things: its
// address and a long-lived access token. The board only reads (GET /api/, /api/states and
// /api/states/<entity>), so the token's user needs no administrator rights. Every reading starts
// switched off. The board keeps only the readings that are switched on: the whole list is read one
// entry at a time and counted, when its pages are opened and once an hour, and the readings that are
// on take turns, each about every half minute.
#define HA_DEFAULT_URL "http://homeassistant.local:8123"
const int HA_KINDS = 13, HA_ROWS_MAX = 80, HA_PICK_MAX = 40, HA_ID_MAX = 80;
extern const char* const HA_KIND[][2] = {{"temperature", "Temperatures"}, {"energy", "Energy"}, {"battery", "Batteries"}, {"weather", "Weather"},
  {"heating", "Heating"}, {"doors", "Doors"}, {"motion", "Motion"}, {"humidity", "Humidity"}, {"air", "Air quality"}, {"people", "People"},
  {"music", "Music"}, {"switches", "Lights and switches"}, {"other", "Other"}};
enum { HK_TEMP, HK_ENERGY, HK_BATT, HK_WX, HK_HEAT, HK_DOORS, HK_MOTION, HK_HUM, HK_AIR, HK_PEOPLE, HK_MUSIC, HK_SWITCH, HK_OTHER };
const struct { const char* name; int8_t kind; } HA_CLASS[] = {       // a sensor's device class
  {"temperature", HK_TEMP}, {"humidity", HK_HUM}, {"moisture", HK_HUM}, {"battery", HK_BATT}, {"power", HK_ENERGY}, {"energy", HK_ENERGY},
  {"energy_storage", HK_ENERGY}, {"current", HK_ENERGY}, {"voltage", HK_ENERGY}, {"apparent_power", HK_ENERGY}, {"gas", HK_ENERGY}, {"water", HK_ENERGY},
  {"monetary", HK_ENERGY}, {"door", HK_DOORS}, {"window", HK_DOORS}, {"garage_door", HK_DOORS}, {"garage", HK_DOORS}, {"opening", HK_DOORS}, {"lock", HK_DOORS},
  {"motion", HK_MOTION}, {"occupancy", HK_MOTION}, {"presence", HK_MOTION}, {"aqi", HK_AIR}, {"carbon_dioxide", HK_AIR}, {"carbon_monoxide", HK_AIR},
  {"pm25", HK_AIR}, {"pm10", HK_AIR}, {"pm1", HK_AIR}, {"volatile_organic_compounds", HK_AIR}, {"smoke", HK_AIR}, {"atmospheric_pressure", HK_WX},
  {"precipitation", HK_WX}, {"precipitation_intensity", HK_WX}, {"wind_speed", HK_WX}},
  HA_DOMAIN[] = {                                                    // the first part of an entity's name
  {"sensor", HK_OTHER}, {"binary_sensor", HK_OTHER}, {"weather", HK_WX}, {"climate", HK_HEAT}, {"water_heater", HK_HEAT}, {"lock", HK_DOORS}, {"cover", HK_DOORS},
  {"person", HK_PEOPLE}, {"device_tracker", HK_PEOPLE}, {"media_player", HK_MUSIC}, {"switch", HK_SWITCH}, {"light", HK_SWITCH}, {"fan", HK_SWITCH},
  {"counter", HK_OTHER}, {"input_number", HK_OTHER}, {"input_boolean", HK_SWITCH}, {"input_select", HK_OTHER}, {"input_text", HK_OTHER}};
String haError;                          // what is wrong, in plain words ("" = nothing)
bool haConnected = false, haListed = false, haWant = false;
int haCount[HA_KINDS];                   // how many readings each group has, without the removed ones
std::vector<HaRow> haRows; int haRowsKind = -1, haRowsAll = 0; String haRowsFind; unsigned long haRowsAt = 0;   // the group page last opened
unsigned long haListAt = 0, haRetryAt = 0, haValueAt = 0, haMusicAt = 0;
String haMusic;                          // the Spotify player, if there is one

// The address as typed, made whole: "homeassistant.local" -> "http://homeassistant.local:8123" ("" = not usable)
String haCleanUrl(String v) {
  v.trim(); while (v.endsWith("/")) v = v.substring(0, v.length() - 1);
  bool tls = v.startsWith("https://");
  if (tls || v.startsWith("http://")) v = v.substring(tls ? 8 : 7); else if (v.indexOf("://") >= 0) return "";
  int cut = v.indexOf('/'); if (cut >= 0) v = v.substring(0, cut);
  for (size_t i = 0; i < v.length(); i++) { char c = v[i]; if (!isalnum((unsigned char)c) && !strchr(".-_:[]", c)) return ""; }
  int colon = v.lastIndexOf(':'), port = 0;
  if (v.startsWith("[") ? colon > v.lastIndexOf(']') : colon >= 0) {
    port = v.substring(colon + 1).toInt(); if (port < 1 || port > 65535) return "";
    v = v.substring(0, colon);
  }
  if (!v.length() || v.length() > 100) return "";
  return String(tls ? "https://" : "http://") + v + (port || !tls ? ":" + String(port ? port : 8123) : String(""));
}
// Names ending in .local are looked up the way phones do it; the answer is kept for ten minutes, or until it stops working
String haFoundAt;
String haResolve(const String& url) {
  static String forHost; static unsigned long at = 0; String& found = haFoundAt;
  int from = url.indexOf("://") + 3, to = url.indexOf(':', from); if (to < 0) to = url.length();
  String host = url.substring(from, to);
  if (!host.endsWith(".local") || url.startsWith("https")) return url;
  if (host != forHost || !found.length() || millis() - at > 600000UL) {
    forHost = host; at = millis();
    found = MDNS.queryHost(host.substring(0, host.length() - 6).c_str(), 1500).toString();
    if (found == "0.0.0.0") found = "";
  }
  return found.length() ? url.substring(0, from) + found + url.substring(to) : url;
}
// One question. The token never follows a redirect to another address.
template <class F> int haAsk(const String& url, const String& token, const String& path, F body) {
  GetOpts o; o.verify = true; o.redirect = false; o.timeoutMs = 4000;
  int code = httpGet(haResolve(url) + path, [&](HTTPClient& h) { NetReader r(h); body(r); }, "Authorization", "Bearer " + token, false, o);
  if (code < 0) haFoundAt = "";
  return code;
}
String haProblem(int code, const String& url) {
  if (code == 401 || code == 403) return "Home Assistant refused the access token";
  if (code < 0) return url.startsWith("https") ? "Can't connect securely to that address: use Home Assistant's http address" : "Can't reach Home Assistant at that address";
  return "That address answered, but not as Home Assistant" + (code == 200 ? String("") : " (error " + String(code) + ")");
}
extern bool installing;
void haFailed(const String& why) {
  if (haConnected || haError != why) logEvent("Home Assistant: " + why);
  haConnected = false; haError = why; haRetryAt = millis() + 60000UL; haWant = false;
}
void haOk() { if (!haConnected) logEvent("Home Assistant: connected"); haConnected = true; haError = ""; }

String haHash(const String& id) {        // eight characters stand for a removed reading, so a long list of them fits in the settings
  uint32_t h = 2166136261UL; for (size_t i = 0; i < id.length(); i++) { h ^= (uint8_t)id[i]; h *= 16777619UL; }
  char b[10]; snprintf(b, sizeof(b), "%08lx", (unsigned long)h); return b;
}
int haListLen(const String& l) { int n = 0; for (size_t i = 1; i < l.length(); i++) if (l[i] == '\n') n++; return n; }
void haListAdd(String& l, const String& v, int room) {       // the oldest make way
  if (feedListHas(l, v)) return;
  while (l.length() > 1 && (int)(l.length() + v.length()) + 1 > room) { int e = l.indexOf('\n', 1); if (e < 0) { l = "\n"; break; } l = l.substring(e); }
  l += v + "\n";
}
String haNameFor(const String& id) {
  int at = haNames.indexOf(("\n" + id + "=").c_str()); if (at < 0) return "";
  at += id.length() + 2; return haNames.substring(at, haNames.indexOf('\n', at));
}
void haSetName(const String& id, const String& name) {
  String was = haNameFor(id);
  if (was.length()) haNames.replace(("\n" + id + "=" + was + "\n").c_str(), "\n");
  if (name.length()) haListAdd(haNames, id + "=" + name, 1000);
}
bool haRemoved(const String& id, int kind) { return feedListHas(haKindsGone, HA_KIND[kind][0]) || (haGone.length() > 1 && feedListHas(haGone, haHash(id))); }

// The parts of a state the board needs
void haFilter(JsonDocument& f) {
  f["entity_id"] = true; f["state"] = true;
  for (const char* k : {"friendly_name", "device_class", "unit_of_measurement", "current_temperature", "temperature", "temperature_unit"}) f["attributes"][k] = true;
}
// The number a text holds, all of it ("21.5"), or false
bool wholeNumber(const char* s, double& v) {
  if (!s || !*s || !(isdigit((unsigned char)*s) || ((*s == '-' || *s == '+' || *s == '.') && isdigit((unsigned char)s[1])))) return false;
  if (strpbrk(s, "xXnN")) return false;
  char* e; v = strtod(s, &e); return *e == 0 && fabs(v) < 1e15;
}
// A Home Assistant state as the panel shows it. false = not one the panel can show
bool haItem(JsonDocument& d, HaItem& it) {
  const char* id = d["entity_id"] | "";
  const char* dot = strchr(id, '.');
  if (!dot || strchr(dot + 1, '.') || !dot[1] || strlen(id) > (size_t)HA_ID_MAX) return false;
  for (const char* p = id; *p; p++) if (!islower((unsigned char)*p) && !isdigit((unsigned char)*p) && *p != '_' && *p != '.') return false;
  JsonVariantConst a = d["attributes"];
  if (!a.is<JsonObjectConst>()) return false;
  String domain = String(id).substring(0, dot - id), cls = a["device_class"] | "";
  it = HaItem(); it.id = id;
  for (auto& x : HA_DOMAIN) if (domain == x.name) it.kind = x.kind;
  if (it.kind < 0) return false;
  if (domain == "sensor" || domain == "binary_sensor") for (auto& x : HA_CLASS) if (cls == x.name) it.kind = x.kind;
  // its name, with single spaces, 60 letters at most
  String full = a["friendly_name"] | ""; if (!full.length()) { full = dot + 1; full.replace("_", " "); }
  bool gap = false;
  for (size_t i = 0; i < full.length(); i++) {
    char c = full[i]; if ((unsigned char)c <= ' ') { gap = it.full.length() > 0; continue; }
    if (it.full.length() >= 60 && ((unsigned char)c & 0xC0) != 0x80) break;
    if (gap) { it.full += ' '; gap = false; }
    it.full += c;
  }
  // what it says
  const char* st = d["state"] | ""; String unit = a["unit_of_measurement"] | "";
  it.text = "--";
  if (!*st || !strcmp(st, "unavailable") || !strcmp(st, "unknown") || !strcmp(st, "None")) return true;
  if (domain == "binary_sensor") {
    bool on = !strcmp(st, "on"), open = cls == "door" || cls == "window" || cls == "garage_door" || cls == "garage" || cls == "opening";
    it.text = open ? (on ? "OPEN" : "CLOSED") : cls == "lock" ? (on ? "UNLOCKED" : "LOCKED") : (on ? "YES" : "NO");
    return true;
  }
  double v; bool num = false;
  if (domain == "climate" && a["current_temperature"].is<double>()) { v = a["current_temperature"]; num = true; unit = "C"; }
  else if (domain == "weather" && a["temperature"].is<double>()) { v = a["temperature"]; num = true; unit = a["temperature_unit"] | "C"; }
  else num = wholeNumber(st, v);
  if (!num) {
    String t = st; t.replace("_", " ");
    uint32_t at = strlen(st) >= 16 ? isoTime(st) : 0;
    if (at) t = localText(at, "%d %b %H:%M");
    t = feedClean(t.c_str(), 15); if (t.length()) it.text = t;
    return true;
  }
  char b[24];
  if (fabs(v) >= 100 || v == floor(v)) snprintf(b, sizeof(b), "%ld", lround(v)); else snprintf(b, sizeof(b), fabs(v) < 1 ? "%.2f" : "%.1f", v);
  for (auto& x : {std::pair<const char*, const char*>{"\xC2\xB0", ""}, {"\xC2\xB3", "3"}, {"\xC2\xB2", "2"}, {"\xC2\xB5", "U"}, {"\xCE\xBC", "U"}}) unit.replace(x.first, x.second);
  it.unit = unit; it.hasValue = true; it.value = v;
  String u = feedClean(unit.c_str(), 6);
  it.text = b; if (u.length()) it.text += (u == "%" || u == "C" || u == "F" ? "" : " ") + u;
  if (it.text.length() > 15) it.text = it.text.substring(0, 15);
  if (cls == "battery" && unit == "%") it.level = v <= 15 ? 3 : v <= 30 ? 2 : 1;
  return true;
}
// A reading that is switched on, or was until its group was switched off, goes on the panel's list
void haPut(const HaItem& it, double ts) {
  FeedPiece p;
  p.id = it.id; p.src = 'h'; p.full = it.full; p.text = it.text; p.level = it.level; p.order = it.kind; p.ts = ts; p.staleAfter = 300;
  p.label = haNameFor(it.id); if (!p.label.length()) p.label = feedClean(it.full.c_str(), 15); if (!p.label.length()) p.label = "READING";
  p.shortName = p.label.substring(0, 4);
  p.bar = it.hasValue && it.unit == "%" ? constrain((int)lround(it.value), 0, 100) : -1;
  feedRemove(it.id, 'h'); feedInsert(p);
}
// Reads every state Home Assistant has: counts the groups, takes new values for the readings that are
// on, finds the Spotify player, and with a group (kind >= 0) lists its readings whose name has "find".
bool haList(int kind = -1, const String& find = "") {
  JsonDocument f; haFilter(f);
  std::vector<HaRow> rows; std::vector<String> seen; int all = 0, count[HA_KINDS] = {0}; bool ok = false; String player, low = find;
  low.toLowerCase();
  double now = (double)time(nullptr);
  int code = haAsk(haUrl, haToken, "/api/states", [&](NetReader& r) { ok = eachObject(r, f, [&](JsonDocument& d) {
    HaItem it;
    if (!haItem(d, it)) return;
    if (it.id.startsWith("media_player.") && it.id.indexOf("spotify") > 0 && (!player.length() || it.id < player)) player = it.id;
    if (it.id.startsWith("media_player.") && it.id.indexOf("spotify") > 0) return;      // not a reading, see feedUpdate
    if (haRemoved(it.id, it.kind)) return;
    count[it.kind]++;
    if (feedListHas(haOn, it.id)) { haPut(it, now); seen.push_back(it.id); }
    if (it.kind != kind) return;
    if (low.length()) { String n = it.full; n.toLowerCase(); if (n.indexOf(low.c_str()) < 0) return; }
    all++;
    // in order of name, with those that are on in front while they are gathered, so that the limit never leaves one out
    auto before = [&](const String& id, const String& name) { bool a = feedListHas(haOn, id), b = feedListHas(haOn, it.id); return a != b ? a : strcasecmp(name.c_str(), it.full.c_str()) <= 0; };
    size_t at = 0; while (at < rows.size() && before(rows[at].id, rows[at].name)) at++;
    if (at >= (size_t)HA_ROWS_MAX) return;
    rows.insert(rows.begin() + at, HaRow{it.id, it.full, it.text});
    if (rows.size() > (size_t)HA_ROWS_MAX) rows.pop_back();
  }); });
  if (!ok) { haFailed(haProblem(code, haUrl)); return false; }
  for (size_t i = feedPieces.size(); i-- > 0;) if (feedPieces[i].src == 'h' && std::find(seen.begin(), seen.end(), feedPieces[i].id) == seen.end()) feedPieces.erase(feedPieces.begin() + i);
  memcpy(haCount, count, sizeof(haCount)); haMusic = player; if (!player.length()) spotForget('h');
  std::stable_sort(rows.begin(), rows.end(), [](const HaRow& a, const HaRow& b) { return strcasecmp(a.name.c_str(), b.name.c_str()) < 0; });
  if (kind >= 0) { haRows.swap(rows); haRowsKind = kind; haRowsFind = find; haRowsAll = all; haRowsAt = millis(); }
  haListed = true; haWant = false; haListAt = haValueAt = millis(); haOk();
  return true;
}
// One reading's new value
void haReadOne(const String& id) {
  JsonDocument f, d; haFilter(f); HaItem it; bool ok = false;
  int code = haAsk(haUrl, haToken, "/api/states/" + id, [&](NetReader& r) { ok = !deserializeJson(d, r, DeserializationOption::Filter(f)) && haItem(d, it) && it.id == id; });
  if (code == 404) feedRemove(id, 'h');                      // the reading is gone
  else if (ok) haPut(it, (double)time(nullptr));
  else { haFailed(haProblem(code, haUrl)); return; }
  haOk();
}
void haReadMusic() {                       // what the Spotify player is doing, for "Show what's playing"
  JsonDocument f, d; bool ok = false; f["state"] = true;
  for (const char* k : {"media_title", "media_artist", "media_duration", "media_position", "media_position_updated_at"}) f["attributes"][k] = true;
  int code = haAsk(haUrl, haToken, "/api/states/" + haMusic, [&](NetReader& r) { ok = !deserializeJson(d, r, DeserializationOption::Filter(f)); });
  if (!ok) { if (code == 404) { haMusic = ""; spotForget('h'); } else haFailed(haProblem(code, haUrl)); return; }
  Spot& s = spot[1]; String st = d["state"] | ""; JsonVariantConst a = d["attributes"];
  bool going = st == "playing" || st == "paused";
  s.have = true; s.playing = st == "playing"; s.paused = st == "paused"; s.ts = (double)time(nullptr); s.stale = 120;
  s.track = going ? feedClean(a["media_title"] | "", 60) : String(""); s.artist = going ? feedClean(a["media_artist"] | "", 60) : String("");
  s.len = going ? (a["media_duration"] | 0.0) : 0; s.pos = going && s.len > 0 ? (a["media_position"] | -1.0) : -1;
  uint32_t at = isoTime(a["media_position_updated_at"] | (const char*)nullptr); s.pts = at ? at : s.ts; s.pat = millis();
}
// Tries an address and a token. "" when they work (and are stored), or what is wrong
String haLink(const String& typed, const String& typedToken) {
  String url = haCleanUrl(typed), token;
  for (size_t i = 0; i < typedToken.length(); i++) if ((unsigned char)typedToken[i] > ' ') token += typedToken[i];
  if (!url.length()) return "Type the address of Home Assistant, such as " HA_DEFAULT_URL;
  if (!token.length()) return "Paste an access token";
  for (size_t i = 0; i < token.length(); i++) if ((unsigned char)token[i] > 126) return "Home Assistant refused the access token";
  if (token.length() > 500) return "Home Assistant refused the access token";
  bool ok = false; JsonDocument d;
  int code = haAsk(url, token, "/api/", [&](NetReader& r) { ok = !deserializeJson(d, r) && d["message"].is<const char*>(); });
  if (!ok) return haProblem(code, url);
  haUrl = url; haToken = token; haLinked = true; saveFeatures();
  logEvent("Home Assistant: linked to " + url);
  feedClearSrc('h'); haRowsKind = -1; haListed = false; haRetryAt = millis();
  haList();
  return "";
}
void haForget() { feedClearSrc('h'); haListed = haConnected = haWant = false; haError = ""; haRowsKind = -1; haRows.clear(); haRows.shrink_to_fit(); haMusic = ""; memset(haCount, 0, sizeof(haCount)); }
void serviceHa() {                         // one question at a time, so the panel keeps moving
  if (!haReady()) { if (haListed || haConnected || haError.length()) haForget(); return; }
  if (!wifiUp() || !timeValid() || installing || liveBusyScreen() || spotBusy()) return;
  unsigned long now = millis();
  if (haRows.size() && now - haRowsAt > 300000UL) { haRowsKind = -1; haRows.clear(); haRows.shrink_to_fit(); }     // a page left open long ago
  if ((haError.length() || !haListed) && (long)(now - haRetryAt) < 0) return;
  if (haWant || !haListed || now - haListAt >= 3600000UL) { haList(); return; }
  if (spotH && haMusic.length() && now - haMusicAt >= 10000) { haMusicAt = now; haReadMusic(); return; }
  int on = 0; const FeedPiece* next = nullptr;
  for (auto& p : feedPieces) if (p.src == 'h' && feedIsOn(p)) { on++; if (!next || p.ts < next->ts) next = &p; }
  if (!on) { if (haError.length()) haWant = true; return; }                       // nothing is on: the list says if it is back
  if (next->ts > 0 && now - haValueAt < max(1000UL, 30000UL / (unsigned long)on)) return;
  haValueAt = now; String id = next->id; haReadOne(id);
  if (infoPage == IP_FEED && infoAvailable(IP_FEED)) drawFeed();
}
String haStatus() {
  if (!useHa) return "off";
  if (!haReady()) return "on, not linked yet";
  return haConnected ? "linked to " + haUrl : "linked, not connected" + (haError.length() ? " (" + haError + ")" : String(""));
}

// ---------------- the broker (MQTT) ----------------
// Mintyserver sends its readings to a broker (shared-contract.md). The board listens on <feed topic>/+ and
// mintyserver/status, and says what it can do on <base>/capabilities. Until 2.10.0 this connection also
// made the board a device in Home Assistant, which could then control it. That is gone; what the older
// versions left on the broker is cleared on connecting.
WiFiClient mqttNet;
PubSubClient mqtt(mqttNet);
String devId, mqBase, mqOldBase;   // 2.7.0: topics start turbodmd/<id>, before that runboard/<id>
unsigned long mqttRetryAt = 0;
bool mqttReconnect = false;   // set when the data feed is switched or its topic changes: subscribe again
const char* COLOUR_NAMES[3] = {"One colour", "Fire", "Red to amber to green"};
void mqttClearOld() {
  for (const char* gone : {"/status", "/capabilities", "/state"}) mqtt.publish((mqOldBase + gone).c_str(), "", true);
  mqtt.publish((mqBase + "/state").c_str(), "", true);
  for (const char* e : {"text/%/message", "text/%/animation", "text/%/timer", "number/%/brightness", "select/%/colour", "select/%/display", "button/%/random_anim",
                        "button/%/timer_stop", "sensor/%/showing", "sensor/%/last_message", "sensor/%/timer_left", "switch/%/f_scorekeeper", "switch/%/f_timers",
                        "switch/%/f_weather", "switch/%/f_news", "switch/%/f_football", "switch/%/f_trains", "switch/%/f_countdown", "switch/%/f_animations",
                        "switch/%/f_schedule", "switch/%/f_feed"}) {
    String t = e; t.replace("%", devId.c_str()); mqtt.publish(("homeassistant/" + t + "/config").c_str(), "", true);
  }
}
void mqttCallback(char* topic, byte* payload, unsigned int len) {
  if (feedMessage(String(topic), payload, len) && infoPage == IP_FEED && infoAvailable(IP_FEED)) drawFeed();
}
// What this board can do with the data feed (shared-contract.md, "Abilities")
String capabilitiesJson() {
  JsonDocument d;
  d["product"] = PRODUCT; d["version"] = FW_VERSION; d["feed"] = 1; d["feed_on"] = feedActive.length() > 0;
  d["feed_prefix"] = feedCleanPrefix(feedPrefix); d["cols"] = 15; d["rows"] = 3; d["scroll"] = false;
  d["colours"] = "rg"; d["bars"] = true; d["max_pieces"] = FEED_MAX;
  String out; serializeJson(d, out); return out;
}
void serviceMqtt() {
  if (!mqttWanted() || !wifiUp()) { if (mqtt.connected()) mqtt.disconnect(); if (feedCount('m') || feedActive.length()) { feedClearSrc('m'); feedActive = ""; } return; }
  if (mqttReconnect) { mqttReconnect = false; if (mqtt.connected()) mqtt.disconnect(); mqttRetryAt = millis(); }
  if (!mqtt.connected()) {
    if ((long)(millis() - mqttRetryAt) < 0) return;
    mqttRetryAt = millis() + 15000;
    mqtt.setServer(mqHost.c_str(), mqPort);
    mqtt.setBufferSize(1024);
    mqtt.setSocketTimeout(2);
    mqtt.setCallback(mqttCallback);
    String will = mqBase + "/status";
    bool ok = mqUser.length() ? mqtt.connect(devId.c_str(), mqUser.c_str(), mqPass.c_str(), will.c_str(), 0, true, "offline")
                              : mqtt.connect(devId.c_str(), will.c_str(), 0, true, "offline");
    static int lastFail = 999;
    if (!ok) { if (mqtt.state() != lastFail) { lastFail = mqtt.state(); logEvent("Broker: can't connect to " + mqHost + " (state " + String(lastFail) + ")"); } return; }
    lastFail = 999; logEvent("Broker: connected to " + mqHost);
    mqttClearOld();
    feedClearSrc('m');                                         // the broker sends every retained piece again
    feedActive = featFeed ? feedCleanPrefix(feedPrefix) : String("");
    if (feedActive.length()) { mqtt.subscribe((feedActive + "/+").c_str()); mqtt.subscribe(FEED_STATUS_TOPIC); }
    mqtt.publish((mqBase + "/capabilities").c_str(), capabilitiesJson().c_str(), true);
    mqtt.publish(will.c_str(), "online", true);
  }
  mqtt.loop();
}
String mqttStatus() {
  if (!mqttWanted()) return "off";
  if (mqtt.connected()) return "connected to " + mqHost;
  return "not connected (state " + String(mqtt.state()) + ")";
}

// ---------------- Wi-Fi setup hotspot + Improv (browser installer) ----------------
DNSServer dns;
String diagTestKey;                    // the panel test on the panel, "" for anything else
bool startupInfoPending = false;       // the logo is up and the start-up information follows it
bool apMode = false;
unsigned long staLostAt = 0, apConnectedSince = 0, bootHeldSince = 0;
const char* AP_NAME = "TurboDMD-Setup";
// One line in the middle; where it is a little too wide the gaps between its words get narrower
void infoClose(const String& t, int y, uint8_t colour) {
  int spaces = 0; for (size_t i = 0; i < t.length(); i++) if (t[i] == ' ') spaces++;
  int gap = 6, w = (int)t.length() * 6 - 1;
  while (w > W && gap > 3) { gap--; w -= spaces; }
  int x = (W - w) / 2, from = 0;
  while (from <= (int)t.length()) {
    int e = t.indexOf(' ', from); if (e < 0) e = t.length();
    infoText(t.substring(from, e), x, y, colour);
    x += (e - from) * 6 + gap; from = e + 1;
  }
}
// One line 14 lights high: twice the size where that fits (a full stop takes less room), otherwise twice the height
void infoTall(const String& t, int y, uint8_t colour) {
  int w = -2; for (size_t i = 0; i < t.length(); i++) w += t[i] == '.' ? 8 : 12;
  bool big = w <= W;
  if (!big) w = (int)t.length() * 6 - 1;
  int x = (W - w) / 2;
  canvas.setTextSize(big ? 2 : 1, 2); canvas.setTextColor(colour);
  for (size_t i = 0; i < t.length(); i++) {
    bool dot = big && t[i] == '.';
    canvas.setCursor(dot ? x - 2 : x, y); canvas.print(t.substring(i, i + 1));
    x += big ? (dot ? 8 : 12) : 6;
  }
}
// 2.8.0: while the hotspot is open the panel shows what to do, one step at a time, round and round
const unsigned long SETUP_STEP_MS = 5000, SETUP_KEEP_MS = 600000UL;
unsigned long setupStepAt = 0, setupUntil = 0; int setupStep = 0;
bool setupByHand = false;                 // opened from the Network page: give the owner time to join it
void drawSetupStep(int n) {
  static const char* const TOP[4]  = {"ON YOUR PHONE", "JOIN THIS NETWORK", "PICK YOUR", "NO PAGE? GO TO"};
  static const char* const FOOT[4] = {"", "", "ON THE PAGE THAT OPENS", "IN YOUR WEB BROWSER"};
  const char* big = n == 0 ? "OPEN WI-FI SETTINGS" : n == 1 ? AP_NAME : n == 2 ? "HOME WI-FI NETWORK" : "192.168.4.1";
  int y = *FOOT[n] ? 0 : 4, x = (W - ((int)strlen(TOP[n]) * 6 + 11)) / 2;
  canvas.fillScreen(0); diagTestKey = ""; cornerOff();
  infoText(String(n + 1), x, y, P_YELLOW); infoText(TOP[n], x + 12, y, P_RED);     // amber and red whatever colour the clock is
  infoTall(big, y + 9, P_YELLOW);
  if (*FOOT[n]) infoClose(FOOT[n], y + 25, P_RED);
  present(true);
}
void showSetupScreen() {
  setupStep = 0; setupStepAt = millis(); drawSetupStep(0);
  testActive = true; testUntil = setupUntil = millis() + SETUP_KEEP_MS;
}
void serviceSetupScreen() {
  if (!testActive || testUntil != setupUntil) {      // something else was put on the panel, or the ten minutes are over
    if (!testActive && !wifiSsid.length() && !wifiUp() && !startupInfoPending) showSetupScreen();   // a board with no Wi-Fi yet has nothing better to show
    return;
  }
  if (millis() - setupStepAt < SETUP_STEP_MS) return;
  setupStepAt = millis(); setupStep = (setupStep + 1) % 4; drawSetupStep(setupStep);
}
void setSetupDone(bool on) {
  if (setupDone == on) return;
  setupDone = on; prefs.begin("runboard", false); prefs.putBool("wnew", on); prefs.end();
}
// Straight after joining the home Wi-Fi network: the address to open, for a minute
void showConnected() {
  setSetupDone(false);
  String ip = WiFi.localIP().toString(), name = hostName + ".local";
  bool fits = name.length() <= 21;
  canvas.fillScreen(0); diagTestKey = ""; cornerOff();
  infoText("CONNECTED! NOW OPEN", 0, 0, P_RED, 1);
  infoTall(fits ? name : ip, 9, P_YELLOW);
  if (fits) infoClose("OR " + ip, 25, P_RED);
  present(true);
  testActive = true; testUntil = millis() + 60000UL;
}
void startSetupAP() {
  if (apMode) return;
  WiFi.mode(WIFI_AP_STA);
  WiFi.softAP(AP_NAME);
  dns.start(53, "*", WiFi.softAPIP());
  apMode = true; apConnectedSince = 0;
  logEvent("Setup hotspot TurboDMD-Setup opened (http://192.168.4.1)");
  showSetupScreen();
}
void stopSetupAP() {
  if (!apMode) return;
  dns.stop(); WiFi.softAPdisconnect(true); WiFi.mode(WIFI_STA); apMode = false; setupByHand = false;
  logEvent("Setup hotspot closed");
  if (testActive && testUntil == setupUntil) { testActive = false; showCurrent(); }
}
void connectSaved() {
  if (wifiSsid.length()) WiFi.begin(wifiSsid.c_str(), wifiPass.c_str());
  else if (strlen(WIFI_SSID)) WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  else WiFi.begin();            // whatever this ESP32 remembered from older firmware
}
// 2.23.1: a card made with the TurboDMD card maker has /wifi.txt on it, with the Wi-Fi network this board is to use:
//   name=MyNetwork / password=secret / made=20270104-101500   (one to a line; lines without one of these words are skipped)
// It is used once. After that the board keeps its own Wi-Fi settings, so a network chosen on the web pages stays chosen, and
// a board whose Wi-Fi was reset opens its hotspot. A newly made or changed card is used again. The card is never written to.
bool wifiFromCard(const String& text) {
  String name, pass, made;
  for (int at = 0; at < (int)text.length();) {
    int e = text.indexOf('\n', at); if (e < 0) e = text.length();
    String l = text.substring(at, e); at = e + 1;
    if (l.endsWith("\r")) l = l.substring(0, l.length() - 1);
    if (l.startsWith("name=")) name = l.substring(5);
    else if (l.startsWith("password=")) pass = l.substring(9);
    else if (l.startsWith("made=")) made = l.substring(5);
  }
  if (!name.length() || name.length() > 32 || (pass.length() && pass.length() < 8) || pass.length() > 64) {
    logEvent("The Wi-Fi details on the card can't be used"); return false;
  }
  String mark = made + "\n" + name + "\n" + pass;
  prefs.begin("runboard", true); bool used = prefs.getString("cardWifi", "") == mark; prefs.end();
  if (used) return false;
  wifiSsid = name; wifiPass = pass; saveCredentials();
  prefs.begin("runboard", false); prefs.putString("cardWifi", mark); prefs.end();
  setSetupDone(true);                                 // serviceWifi shows the address on the panel once it has joined
  logEvent("Wi-Fi details for " + name + " taken from the card");
  return true;
}
void readCardWifi() {
  if (cardKind != KIND_TURBO) return;
  File f = SD.open("/wifi.txt"); if (!f) return;
  String t; while (f.available() && t.length() < 1000) t += (char)f.read();
  f.close();
  wifiFromCard(t);
}
void forgetWifi() {
  wifiSsid = ""; wifiPass = ""; saveCredentials();
  WiFi.disconnect(true, true);  // also wipe what the Wi-Fi chip remembers
}
void serviceWifi() {
  static int was = -1;
  int up = wifiUp();
  if (up != was) { if (was != -1 || up) logEvent(up ? "Wi-Fi connected to " + WiFi.SSID() + " (" + String(WiFi.RSSI()) + " dBm), IP " + WiFi.localIP().toString() : String("Wi-Fi lost")); was = up; }
  static bool timeLogged = false;
  if (!timeLogged && timeValid()) { timeLogged = true; logEvent("Time set from the internet"); }
  if (apMode) {
    dns.processNextRequest();
    serviceSetupScreen();
    if (wifiUp()) {                                   // home Wi-Fi back: close the hotspot after a minute
      if (!apConnectedSince) apConnectedSince = millis();
      if (millis() - apConnectedSince > (setupByHand ? SETUP_KEEP_MS : 60000UL) && WiFi.softAPgetStationNum() == 0) stopSetupAP();
    } else apConnectedSince = 0;
  } else if (!wifiUp()) {
    if (!staLostAt) staLostAt = millis();
    if (millis() - staLostAt > 180000UL) startSetupAP();     // 3 min without Wi-Fi: open the hotspot too
  } else staLostAt = 0;
  if (up && setupDone && !startupInfoPending) showConnected();
  // BOOT button held for 5 s: forget Wi-Fi and restart into the setup hotspot
  if (digitalRead(0) == LOW) {
    if (!bootHeldSince) bootHeldSince = millis();
    if (millis() - bootHeldSince > 5000UL) {
      canvas.fillScreen(0); infoText("WIFI RESET", 0, 12, P_RED, 1); present(true, true);
      forgetWifi(); delay(500); ESP.restart();
    }
  } else bootHeldSince = 0;
}

// Improv Wi-Fi over serial (https://www.improv-wifi.com/serial/): lets the browser installer set Wi-Fi.
uint8_t impBuf[160]; size_t impLen = 0;
void improvSend(uint8_t type, const uint8_t* data, uint8_t len) {
  uint8_t pkt[200]; size_t n = 0;
  memcpy(pkt, "IMPROV", 6); n = 6; pkt[n++] = 1; pkt[n++] = type; pkt[n++] = len;
  memcpy(pkt + n, data, len); n += len;
  uint8_t sum = 0; for (size_t i = 0; i < n; i++) sum += pkt[i];
  pkt[n++] = sum; pkt[n++] = '\n';
  Serial.write(pkt, n);
}
void improvState(uint8_t s) { improvSend(0x01, &s, 1); }
void improvError(uint8_t e) { improvSend(0x02, &e, 1); }
void improvResult(uint8_t cmd, const std::vector<String>& strs) {
  uint8_t d[180]; size_t n = 2;
  for (auto& s : strs) { size_t l = min((size_t)s.length(), (size_t)60); if (n + 1 + l > sizeof(d)) break; d[n++] = l; memcpy(d + n, s.c_str(), l); n += l; }
  d[0] = cmd; d[1] = n - 2;
  improvSend(0x04, d, n);
}
String myUrl() { return "http://" + WiFi.localIP().toString() + "/"; }
void improvHandle(const uint8_t* p, uint8_t len) {
  if (len < 2) { improvError(0x01); return; }
  uint8_t cmd = p[0];
  if (cmd == 0x01) {                                  // Wi-Fi settings
    uint8_t sl = p[2]; String ssid, pass;
    for (int i = 0; i < sl; i++) ssid += (char)p[3 + i];
    uint8_t pl = p[3 + sl]; for (int i = 0; i < pl; i++) pass += (char)p[4 + sl + i];
    improvState(0x03);
    WiFi.begin(ssid.c_str(), pass.c_str());
    unsigned long t0 = millis();
    while (!wifiUp() && millis() - t0 < 15000) delay(100);
    if (!wifiUp()) { improvError(0x03); improvState(0x02); connectSaved(); return; }
    wifiSsid = ssid; wifiPass = pass; saveCredentials();
    improvState(0x04);
    improvResult(0x01, {myUrl()});
    if (apMode) stopSetupAP();
    setSetupDone(true);                               // serviceWifi then shows the address on the panel
  } else if (cmd == 0x02) {                           // current state
    improvState(wifiUp() ? 0x04 : 0x02);
    if (wifiUp()) improvResult(0x02, {myUrl()});
  } else if (cmd == 0x03) {                           // device info
    improvResult(0x03, {PRODUCT_NAME, FW_VERSION, "ESP32", PRODUCT_NAME});
  } else if (cmd == 0x04) {                           // scan
    int n = WiFi.scanNetworks();
    for (int i = 0; i < n && i < 20; i++) improvResult(0x04, {WiFi.SSID(i), String(WiFi.RSSI(i)), WiFi.encryptionType(i) == WIFI_AUTH_OPEN ? "NO" : "YES"});
    improvResult(0x04, {});
  } else improvError(0x02);
}
void serviceImprov() {
  while (Serial.available()) {
    uint8_t c = Serial.read();
    if (impLen < 6) { if (c == (uint8_t)"IMPROV"[impLen]) impBuf[impLen++] = c; else impLen = (c == 'I') ? (impBuf[0] = c, 1) : 0; continue; }
    impBuf[impLen++] = c;
    if (impLen >= 9) {
      uint8_t len = impBuf[8];
      if (impLen == (size_t)9 + len + 1) {
        uint8_t sum = 0; for (size_t i = 0; i < impLen - 1; i++) sum += impBuf[i];
        if (sum == impBuf[impLen - 1] && impBuf[7] == 0x03) improvHandle(impBuf + 9, len);
        impLen = 0;
      }
    }
    if (impLen >= sizeof(impBuf)) impLen = 0;
  }
}

// ---------------- updates from the web ----------------
String updLatest, updNotes, updBin, updMd5, updSha, updErr, updDate, updAutoAfter, updRefused; bool updAvail = false;
bool autoUpdate = true;   // install a release by itself once the date in "auto_install_after" has passed
struct OldRelease { String version, bin, md5, sha; };
std::vector<OldRelease> previousReleases;   // from the manifest's "previous" list (newest first)
String skipVer;           // a version the user rolled back from: never auto-installed again
String fwPrev;            // the version that ran before this one (the other OTA slot, if still there)
bool otaPending = false;  // this version was just installed over the air and isn't confirmed yet
unsigned long nextUpdCheck = 30000;
int cmpVersion(const String& a, const String& b) {      // dotted numbers: 1.10 > 1.9
  int i = 0, j = 0;
  while (i < (int)a.length() || j < (int)b.length()) {
    long x = 0, y = 0;
    while (i < (int)a.length() && a[i] != '.') { if (isDigit(a[i])) x = x * 10 + (a[i] - '0'); i++; }
    while (j < (int)b.length() && b[j] != '.') { if (isDigit(b[j])) y = y * 10 + (b[j] - '0'); j++; }
    if (x != y) return x < y ? -1 : 1;
    i++; j++;
  }
  return 0;
}
// SHA-256 (FIPS 180-4), small and self-contained so the PC tests check the very code the board runs.
struct Sha256 {
  uint32_t h[8]; uint8_t buf[64]; uint64_t len = 0; size_t n = 0;
  Sha256() { static const uint32_t init[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19}; memcpy(h, init, sizeof(h)); }
  static uint32_t rotr(uint32_t x, int k) { return (x >> k) | (x << (32 - k)); }
  void block(const uint8_t* p) {
    static const uint32_t K[64] = {
      0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
      0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da, 0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
      0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85, 0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
      0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};
    uint32_t w[64];
    for (int i = 0; i < 16; i++) w[i] = ((uint32_t)p[i * 4] << 24) | ((uint32_t)p[i * 4 + 1] << 16) | ((uint32_t)p[i * 4 + 2] << 8) | p[i * 4 + 3];
    for (int i = 16; i < 64; i++) {
      uint32_t s0 = rotr(w[i - 15], 7) ^ rotr(w[i - 15], 18) ^ (w[i - 15] >> 3), s1 = rotr(w[i - 2], 17) ^ rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
      w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4], f = h[5], g = h[6], hh = h[7];
    for (int i = 0; i < 64; i++) {
      uint32_t t1 = hh + (rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25)) + ((e & f) ^ (~e & g)) + K[i] + w[i];
      uint32_t t2 = (rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22)) + ((a & b) ^ (a & c) ^ (b & c));
      hh = g; g = f; f = e; e = d + t1; d = c; c = b; b = a; a = t1 + t2;
    }
    h[0] += a; h[1] += b; h[2] += c; h[3] += d; h[4] += e; h[5] += f; h[6] += g; h[7] += hh;
  }
  void update(const uint8_t* p, size_t k) {
    len += k;
    while (k) { size_t take = 64 - n < k ? 64 - n : k; memcpy(buf + n, p, take); n += take; p += take; k -= take; if (n == 64) { block(buf); n = 0; } }
  }
  String hex() {                       // finishes the sum: call once
    uint64_t bits = len * 8; uint8_t pad = 0x80, zero = 0, tail[8];
    update(&pad, 1); while (n != 56) update(&zero, 1);
    for (int i = 0; i < 8; i++) tail[i] = (uint8_t)(bits >> (56 - 8 * i));
    update(tail, 8);
    char o[65]; for (int i = 0; i < 8; i++) snprintf(o + i * 8, 9, "%08x", (unsigned)h[i]);
    return String(o);
  }
};
bool updUrgent = false; String updCheckin;
bool parseManifest(JsonDocument& d) {
  updRefused = "";
  if (!d["version"].is<const char*>() || !d["bin"].is<const char*>()) return false;
  // Feeds made before 2.0.0 carry no product name and are accepted. One that names another
  // product (TurboDMD Colour's, say) is refused, so its file can never be installed here.
  if (d["product"].is<const char*>() && String(d["product"].as<const char*>()) != PRODUCT) {
    updRefused = "that address is for a different product (" + String(d["product"].as<const char*>()) + "), not " PRODUCT;
    updLatest = ""; updBin = ""; updAvail = false; previousReleases.clear();
    return false;
  }
  updLatest = d["version"].as<const char*>(); updBin = d["bin"].as<const char*>();
  updNotes = d["notes"] | ""; updMd5 = d["md5"] | ""; updSha = d["sha256"] | ""; updDate = d["date"] | "";
  updAutoAfter = d["auto_install_after"] | "";   // missing or null = never install by itself (release on hold)
  updUrgent = d["urgent"].is<bool>() && d["urgent"].as<bool>();     // 2.7.0: install it as soon as it is seen
  updCheckin = d["checkin"] | "";                                   // where the daily check-in goes ("" = nowhere)
  previousReleases.clear();
  for (JsonVariant p : d["previous"].as<JsonArray>()) {
    OldRelease r; r.version = p["version"] | ""; r.bin = p["bin"] | ""; r.md5 = p["md5"] | ""; r.sha = p["sha256"] | "";
    if (p["product"].is<const char*>() && String(p["product"].as<const char*>()) != PRODUCT) continue;
    if (r.version.length() && r.bin.length() && r.version != FW_VERSION) previousReleases.push_back(r);
  }
  updAvail = cmpVersion(updLatest, FW_VERSION) > 0;
  return true;
}
unsigned long updAskedAt = 0; bool updAsked = false;
bool checkForUpdate() {
  updErr = ""; updAskedAt = millis(); updAsked = true;
  if (!updateUrl.length()) { updErr = "no update address set"; return false; }
  if (!wifiUp()) { updErr = "no Wi-Fi"; return false; }
  bool parsed = false;
  int code = httpGet(updateUrl, [&](HTTPClient& h) { JsonDocument d; if (!deserializeJson(d, h.getStream())) parsed = parseManifest(d); }, nullptr, "", updateVerify);
  if (code != 200) updErr = "could not read " + updateUrl + ": " + httpErr(code);
  else if (!parsed) updErr = updRefused.length() ? updRefused : String("the update file is not in the expected format");
  logEvent(updErr.length() ? "Update check: " + updErr : "Update check: latest is v" + updLatest);
  return code == 200 && parsed;
}
void drawProgress(int pct, const char* msg) {
  canvas.fillScreen(0);
  infoText(msg, 0, 4, P_ORANGE, 1);
  canvas.drawRect(4, 18, W - 8, 8, P_TEXT);
  canvas.fillRect(6, 20, (W - 12) * constrain(pct, 0, 100) / 100, 4, P_GREEN);
  present(true, true);
}
bool installPending = false; unsigned long installAt = 0;
// For the web page's progress bar. While "installing" is true the download loop lets the web
// server answer between percent steps, so the page can ask how far it has got (/api/update).
bool installing = false; int installPct = 0; const char* installStep = "";
void noteProgress(int pct, const char* step) {
  installPct = pct; installStep = step;
  drawProgress(pct, step);
  if (installing) server.handleClient();
}
bool installFrom(const String& bin, const String& md5, const String& sha);
bool installUpdate() { return installFrom(updBin, updMd5, updSha); }
// Downloads a firmware file into the spare slot. It is only made the one to start from if it
// arrived whole and its checksums match (MD5 by the ESP32's updater, SHA-256 here).
bool installFrom(const String& bin, const String& md5, const String& sha) {
  updErr = "";
  if (!bin.length()) { updErr = "check for updates first"; return false; }
  stopAnimation(); diagTestKey = ""; testActive = true; testUntil = millis() + 600000UL;
  installing = true;
  noteProgress(0, "UPDATING...");
  bool done = false;
  int code = httpGet(bin, [&](HTTPClient& h) {
    int size = h.getSize();
    if (!Update.begin(size > 0 ? size : UPDATE_SIZE_UNKNOWN)) { updErr = String("not enough room: ") + Update.errorString(); return; }
    if (md5.length() == 32) Update.setMD5(md5.c_str());
    Sha256 sum; static uint8_t chunk[1024]; size_t got = 0; int lastPct = -1; unsigned long idleSince = millis();
    Stream& st = h.getStream();
    while (size <= 0 || got < (size_t)size) {
      size_t want = sizeof(chunk);
      if (size > 0 && (size_t)size - got < want) want = (size_t)size - got;
      size_t n = st.readBytes(chunk, want);              // waits up to the stream's own timeout for data
      if (!n) { if (!h.connected() || millis() - idleSince > 20000UL) break; delay(1); continue; }
      idleSince = millis();
      if (Update.write(chunk, n) != n) { updErr = String("update failed: ") + Update.errorString(); Update.abort(); return; }
      sum.update(chunk, n); got += n;
      if (size > 0) { int pct = (int)((uint64_t)got * 100 / (uint64_t)size); if (pct != lastPct) { lastPct = pct; noteProgress(pct, "UPDATING..."); } }
    }
    if (size > 0 && got != (size_t)size) { updErr = "the download was cut short"; Update.abort(); return; }
    if (sha.length() == 64) {
      String want = sha; want.toLowerCase();
      if (sum.hex() != want) { updErr = "the download is damaged (checksum doesn't match)"; Update.abort(); return; }
    }
    if (!Update.end(true)) { updErr = String("update failed: ") + Update.errorString(); return; }
    done = true;
  }, nullptr, "", updateVerify);
  if (code != 200 && !updErr.length()) updErr = "download failed: " + httpErr(code);
  logEvent(done ? "Update downloaded from " + bin : "Update failed: " + updErr);
  if (!done) { installing = false; testActive = false; showCurrent(); return false; }
  noteProgress(100, "RESTARTING");
  installing = false;
  return true;
}
// Days until the manifest's "auto_install_after" date (0 or less = due), 9999 if none (on hold)
long autoInstallInDays() {
  if (updAutoAfter.length() < 10 || !timeValid()) return 9999;
  int y = updAutoAfter.substring(0, 4).toInt(), m = updAutoAfter.substring(5, 7).toInt(), d = updAutoAfter.substring(8, 10).toInt();
  if (y < 2020 || m < 1 || m > 12 || d < 1 || d > 31) return 9999;
  time_t n = time(nullptr); struct tm t; gmtime_r(&n, &t);
  return daysFromCivil(y, m, d) - daysFromCivil(t.tm_year + 1900, t.tm_mon + 1, t.tm_mday);
}
// true when a waiting update should install by itself now
bool autoUpdateDue() {
  if (!autoUpdate || !updAvail || !updBin.length()) return false;
  if (autoInstallInDays() > 0 || updLatest == skipVer) return false;
  if (noteMode && holdArmed) return false;                                // not while a message is being held
  time_t n = time(nullptr); struct tm t; localtime_r(&n, &t);
  if (t.tm_hour < 3 || t.tm_hour >= 5) return false;                     // only between 3 and 5 am
  return !timer.running && !player.active && !testActive && !installPending;
}
// An "urgent" release (release-notes/urgent.txt) is installed as soon as it is seen: at any hour,
// whatever the automatic-update choice, and even if this version was reverted from before. It is
// forced once only: a Revert afterwards sticks. A version on hold is never marked urgent.
bool urgentDue() {
  if (!updAvail || !updUrgent || !updBin.length() || updLatest == urgentDone) return false;
  return !installPending && !otaPending && !testActive;
}
// Once a day: this board's ID, product, version and whether Home Assistant is in use, sent to the address the update feed gives.
// Nothing else is sent, and a failure changes nothing.
String boardId();
bool checkIn() {
  if (!updCheckin.startsWith("https://") || !wifiUp()) return false;
  HTTPClient http; WiFiClientSecure tls;
  tls.setInsecure();
  http.setTimeout(8000);
  if (!http.begin(tls, updCheckin)) return false;
  http.setUserAgent(PRODUCT_NAME "/" FW_VERSION);
  http.addHeader("Content-Type", "application/json");
  int code = http.POST("{\"id\":\"" + boardId() + "\",\"product\":\"" PRODUCT "\",\"version\":\"" FW_VERSION "\",\"ha\":" + (haReady() ? "true" : "false") + "}");
  http.end();
  return code >= 200 && code < 300;
}
unsigned long nextCheckin = 90000;
void serviceUpdateCheck() {   // every hour: note a waiting update, install it once it is old enough, or at once if it is urgent
  if (!updateUrl.length() || !wifiUp() || liveBusyScreen() || spotBusy()) return;
  if ((long)(millis() - nextUpdCheck) >= 0) { nextUpdCheck = millis() + 3600UL * 1000UL; checkForUpdate(); }
  if (updLatest.length() && (long)(millis() - nextCheckin) >= 0) { nextCheckin = millis() + 24UL * 3600UL * 1000UL; checkIn(); }
  if (urgentDue()) {
    urgentDone = updLatest; prefs.begin("runboard", false); prefs.putString("urgDone", urgentDone); prefs.end();
    logEvent("Urgent update to v" + updLatest);
    if (installUpdate()) { delay(500); ESP.restart(); }
    return;
  }
  static unsigned long lastTry = 0;
  if (autoUpdateDue() && (lastTry == 0 || millis() - lastTry > 3600000UL)) {
    lastTry = millis();
    Serial.printf("Auto-update to %s (released %s)\n", updLatest.c_str(), updDate.c_str());
    if (installUpdate()) { delay(500); ESP.restart(); }
  }
}

// ---------------- rollback ----------------
// The ESP32 keeps the previous version in its other app slot. A version installed over the air
// starts "on trial": if it crashes or restarts before it is confirmed, the ESP32 goes back by itself.
// (verifyRollbackLater, which tells the core we confirm new versions ourselves, is the last line of the file)
void setSkipVer(const String& v) { skipVer = v; prefs.begin("runboard", false); prefs.putString("skipVer", v); prefs.end(); }
void checkOtaState() {
  const esp_partition_t* run = esp_ota_get_running_partition();
  esp_ota_img_states_t st;
  otaPending = run && esp_ota_get_state_partition(run, &st) == ESP_OK && st == ESP_OTA_IMG_PENDING_VERIFY;
  prefs.begin("runboard", false);
  String cur = prefs.getString("fwCur", "");
  fwPrev = prefs.getString("fwPrev", "");
  skipVer = prefs.getString("skipVer", "");
  if (cur != FW_VERSION) { fwPrev = cur; prefs.putString("fwPrev", fwPrev); prefs.putString("fwCur", FW_VERSION); }
  prefs.end();
  if (otaPending) Serial.println("New version on trial: confirmed once it has run for a minute with Wi-Fi");
}
void serviceOtaConfirm() {
  if (!otaPending) return;
  if (millis() > 60000UL && wifiUp()) { esp_ota_mark_app_valid_cancel_rollback(); otaPending = false; logEvent("New version v" FW_VERSION " confirmed"); }
  else if (millis() > 300000UL && !wifiUp()) {      // no Wi-Fi for 5 minutes on a brand new version: go back
    logEvent("New version can't get on Wi-Fi: going back to the previous one");
    esp_ota_mark_app_invalid_rollback_and_reboot();
  }
}
bool canSwitchBack() { return !otaPending && Update.canRollBack(); }
bool switchBack() {                                // boot the other installed version
  if (!Update.rollBack()) { updErr = "the previous version is no longer on the board"; return false; }
  setSkipVer(FW_VERSION);                          // don't let auto-update bring this one straight back
  return true;
}

// ---------------- what the panel shows, in words ----------------
String showingText() {
  if (apMode && !wifiUp()) return "Wi-Fi setup";
  if (displayPaused) return "paused (panel dark)";
  if (timerAlarmOn()) return "timer alarm";
  if (testActive) return "test pattern";
  if (player.active) return "animation " + player.name;
  if (popupActive()) return "message";
  if (timerOnScreen()) return "timer";
  if (noteMode) return "message";
  if (goalOn) return "goal";
  if (footShow && !playMode) return "football";
  if (infoPage >= 0) return IP_NAMES[infoPage];
  return "clock";
}

String pendingBin, pendingMd5, pendingSha;
void serviceInstall() {
  if (!installPending || (long)(millis() - installAt) < 0) return;
  installPending = false;
  if (installFrom(pendingBin, pendingMd5, pendingSha)) { delay(500); ESP.restart(); }
}

// ---------------- diagnostics ----------------
// /diag: status, event log, report download and guided panel tests that point at a wire.
const char* resetReasonText() {
  switch (esp_reset_reason()) {
    case ESP_RST_POWERON:  return "power on";
    case ESP_RST_SW:       return "restarted by the firmware (settings change or update)";
    case ESP_RST_PANIC:    return "CRASH (firmware error)";
    case ESP_RST_INT_WDT:
    case ESP_RST_TASK_WDT:
    case ESP_RST_WDT:      return "CRASH (watchdog: the firmware got stuck)";
    case ESP_RST_BROWNOUT: return "POWER DIP (brownout: the 5 V supply sagged)";
    case ESP_RST_EXT:      return "reset button";
    case ESP_RST_DEEPSLEEP:return "wake from sleep";
    default:               return "unknown";
  }
}
String uptimeText() {
  unsigned long s = millis() / 1000; char b[32];
  snprintf(b, sizeof(b), "%lud %luh %lum %lus", s / 86400, s / 3600 % 24, s / 60 % 60, s % 60);
  return b;
}
String wifiQuality(int rssi) {
  if (rssi >= -60) return "good"; if (rssi >= -70) return "fair"; if (rssi >= -80) return "weak"; return "very weak (move the router or the board)";
}

// Diagnostics > Display tests (2.17.0): four tests an owner can judge without knowing the wiring. The words are Paul's.
// Drawn in raw red and green (the colour settings are ignored), on the panel and as the picture on the page.
struct DisplayTest { const char* key; const char* name; const char* detects; };
const DisplayTest DISPLAY_TESTS[] = {
  {"colours", "Colours", "Detects dead pixels, a missing colour, or a weak power supply"},
  {"slanted", "Slanted lines", "Detects missing, doubled, or muddled rows"},
  {"vertical", "Vertical lines", "Detects a smeared or wobbly display"},
  {"shades", "Shades", "Detects missing dim areas or flickering"},
};
const int DISPLAY_TEST_N = sizeof(DISPLAY_TESTS) / sizeof(DISPLAY_TESTS[0]);
const unsigned long TEST_MS = 30000, TEST_STEP_MS = TEST_MS / 3;      // Colours: red, green, both, ten seconds each
int testStep = 0;
int displayTestIndex(const String& key) { for (int i = 0; i < DISPLAY_TEST_N; i++) if (key == DISPLAY_TESTS[i].key) return i; return -1; }
void testDot(int test, int step, int x, int y, uint8_t& r, uint8_t& g) {
  static const uint8_t SHADE[8] = {8, 16, 32, 56, 90, 140, 200, 255};
  r = g = 0;
  if (test == 0) { r = step == 1 ? 0 : 255; g = step ? 255 : 0; }
  else if (test == 1) r = x / 8 == y % 16 ? 255 : 0;                  // the top and bottom half share their row wires: a line in each uses all 16
  else if (test == 2) r = x % 8 ? 0 : 255;
  else if (y < 30 && y % 10 < 9 && x % 16 < 15) { uint8_t v = SHADE[x / 16]; if (y / 10 != 1) r = v; if (y / 10) g = v; }
}
void drawDisplayTest() {
  int test = displayTestIndex(diagTestKey); uint8_t r, g;
  for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) { testDot(test, testStep, x, y, r, g); putPixel(x, y, r, g); }
  dma->flipDMABuffer();
}
void startDisplayTest(int i) {
  stopAnimation(); startupInfoPending = false;
  diagTestKey = DISPLAY_TESTS[i].key; testStep = 0;
  testActive = true; testUntil = millis() + TEST_MS;
  drawDisplayTest();
  logEvent("Display test: " + diagTestKey);
}
// How long the display test on the panel still runs, 0 = there is none (other things use testActive too: they clear diagTestKey)
unsigned long displayTestLeft() { long left = testActive && diagTestKey.length() ? (long)(testUntil - millis()) : 0; return left > 0 ? left : 0; }
void serviceDisplayTest() {   // only the colours take turns
  unsigned long left = displayTestLeft();
  if (!left || diagTestKey != DISPLAY_TESTS[0].key) return;
  int step = constrain((int)((TEST_MS - left) / TEST_STEP_MS), 0, 2);
  if (step != testStep) { testStep = step; drawDisplayTest(); }
}

const char* const PANEL_PIC[4] = {"Normal", "Upside down", "Left panel upside down", "Right panel upside down"};
int brightnessPct();
String boardId() { String s = devId.substring(9); s.toUpperCase(); return "TD-" + s; }   // from the ESP32's factory MAC, e.g. TD-A1B2C3 (TurboDMD Colour boards are TC-)
String diagReport() {
  String r = PRODUCT_NAME " diagnostics\n";
  r += "Board ID: " + boardId() + "\n";
  time_t now = time(nullptr); char ts[32]; struct tm t; localtime_r(&now, &t); strftime(ts, sizeof(ts), "%Y-%m-%d %H:%M:%S", &t);
  r += "Version: v" FW_VERSION "\n";
  r += "Network name: " + hostName + ".local\n";
  r += "Time: " + String(timeValid() ? ts : "NOT SET (no internet time yet)") + "\n";
  r += "Up for: " + uptimeText() + "\n";
  r += "Last restart: " + String(resetReasonText()) + "\n";
  r += "Update trial: " + String(otaPending ? "this version is new and not yet confirmed" : "confirmed") + "\n";
  r += "Previous version: " + (fwPrev.length() ? fwPrev : String("unknown")) + "\n";
  r += "Wi-Fi: " + (wifiUp() ? WiFi.SSID() + ", signal " + String(WiFi.RSSI()) + " dBm (" + wifiQuality(WiFi.RSSI()) + "), IP " + WiFi.localIP().toString() : String("NOT CONNECTED")) + "\n";
  r += "Setup hotspot: " + String(apMode ? "OPEN (TurboDMD-Setup)" : "off") + "\n";
  r += "Memory: " + String(ESP.getFreeHeap() / 1024) + " KB free, lowest " + String(ESP.getMinFreeHeap() / 1024) + " KB, biggest block " + String(ESP.getMaxAllocHeap() / 1024) + " KB\n";
  r += "SD card: " + (sdOk ? cardText() + ", " + String(animTotal) + " animations (" + String((int)enabledAnims.size()) + " in rotation)" : String("NOT FOUND (check the card and the SD module wires)")) + "\n";
  r += "Showing: " + showingText() + "\n";
  r += "Panel: " + String(clkMHz) + " MHz, clock phase " + (clkPhase ? "ticked" : "unticked") + ", latch blanking " + String(latBlank) +
       ", brightness " + String(brightnessPct()) + "%, colour " + COLOUR_NAMES[constrain(colourMode, 0, 2)] + " (red " + String(redGain) + "% green " + String(greenGain) + "%)" +
       (invertData ? ", inverted" : "") + (swapPanels ? ", panels swapped" : "") + (panelPic ? String(", ") + PANEL_PIC[panelPic] : String("")) + "\n";
  r += "Brightness: " + scheduleStatus() + "\n";
  r += "Home Assistant: " + haStatus() + "\n";
  r += "Broker: " + mqttStatus() + "\n";
  r += "Data feed: " + feedStatus() + "\n";
  auto feat = [&](const char* n, bool on, const String& e) { r += String(n) + ": " + (on ? (e.length() ? e : String("waiting for first fetch")) : String("off")) + "\n"; };
  feat("Weather", featWeather, errWx); feat("News", featNews, errNews); feat("Football", featFootball, errFoot);
  r += "Countdown: " + String(featCountdown ? cdName + " " + cdDate : String("off")) + "\n";
  r += "Spotify: " + spotStatus() + "\n";
  r += "Updates: " + updateUrl + (autoUpdate ? " (automatic on)" : " (automatic off)") + "\n";
  r += "Last update check: " + (updErr.length() ? updErr : updLatest.length() ? "ok, latest is v" + updLatest + (updAvail ? " (available)" : " (up to date)") : String("not checked yet")) + "\n";
  r += "\nRecent events (newest last):\n";
  for (int i = 0; i < logCount; i++) r += logLines[(logStart + i) % LOG_MAX] + "\n";
  return r;
}
// Every setting, for the end of the Status report (a page of its own until 2.22.0). The settings live in the chip's own memory, so the list is built here, with TurboDMD
// Colour's names where both boards have the setting. No password and no key is in it. A new setting needs a line here (a test says so).
String exportAddress(const String& u) {           // an address without the parts that could hold a password or a key
  int s = u.indexOf("://"); if (s < 0) return u;
  String o = u; int e = o.length();
  for (int i = s + 3; i < (int)o.length(); i++) if (o[i] == '/' || o[i] == '?' || o[i] == '#') { e = i; break; }
  int at = -1; for (int i = s + 3; i < e; i++) if (o[i] == '@') at = i;
  if (at >= 0) o = o.substring(0, s + 3) + "(hidden)" + o.substring(at);
  for (int i = s + 3; i < (int)o.length(); i++) if (o[i] == '?' || o[i] == '#') return o.substring(0, i) + "?(hidden)";
  return o;
}
const int EMAIL_VALUE = 150, EMAIL_PROBLEMS = 500, EMAIL_ALL = 1700;      // characters: some email apps cut a long message short
String shortened(const String& v, int most) {
  if ((int)v.length() <= most) return v;
  int cut = most; while (cut > 0 && ((uint8_t)v[cut] & 0xC0) == 0x80) cut--;      // never half a letter
  return v.substring(0, cut) + "... (shortened)";
}
String exportSettings(int room = -1) {                 // room (for the email): only what is not as it came, in that many characters. -1: every setting
  const bool email = room >= 0;
  String r = email ? "Settings that have been changed:\n" : "All settings:\n";
  int size = 0, left = 0;
  auto row = [&](const char* name, const String& value, const String& came) {
    if (email && value == came) return;
    String v = value; v.replace("\n", " "); v.trim(); if (!v.length()) v = "(empty)";
    if (email) v = shortened(v, EMAIL_VALUE);
    String line = String(name) + ": " + v + "\n";
    if (email && size + (int)line.length() > room) { left++; return; }
    size += line.length(); r += line;
  };
  auto num = [&](const char* name, long value, long came) { row(name, String(value), String(came)); };
  auto yes = [&](const char* name, bool value, bool came) { row(name, value ? "on" : "off", came ? "on" : "off"); };
  auto secret = [&](const char* name, const String& value) { row(name, value.length() ? "(set, hidden)" : "(not set)", "(not set)"); };
  auto hm = [](int m) { char b[12]; snprintf(b, sizeof(b), "%02d:%02d", m / 60, m % 60); return String(b); };
  if (!email || adminPass != ADMIN_PASS) secret("admin_password", adminPass);
  yes("always_clock", alwaysClock, true); num("anim_every_min", animEveryMin, 5); num("anim_speed_pct", animSpeedPct, 100);
  yes("auto_update", autoUpdate, true); num("brightness", brightnessPct(), 80);
  yes("clock_24h", clock24, true); row("clock_colour", colExport(clockCol, CLOCK_COL_KEY, CLOCK_COL_NAME), CLOCK_COL_NAME[0]); row("clock_font", CLOCK_FONT_NAME[clockFont], CLOCK_FONT_NAME[0]); num("clock_size", clockSize, 18);
  row("colour_mode", COLOUR_NAMES[constrain(colourMode, 0, 2)], COLOUR_NAMES[0]); num("colour_red_pct", redGain, 100); num("colour_green_pct", greenGain, 0);
  row("corner_clock_size", !clockLarge ? "regular" : clockAdapt ? "adaptive" : "large", "regular"); row("countdown_date", cdDate, "2027-12-25"); row("countdown_name", cdName, "CHRISTMAS");
  row("countdown_text_colour", colExport(cdCol, WM_COL_KEY, WM_COL_NAME), WM_COL_NAME[2]); row("mini_clock_colour", colExport(miniCol, WM_COL_KEY, WM_COL_NAME), WM_COL_NAME[0]);
  row("news_text_colour", colExport(newsCol, WM_COL_KEY, WM_COL_NAME), WM_COL_NAME[2]); row("spotify_text_colour", colExport(spotCol, WM_COL_KEY, WM_COL_NAME), WM_COL_NAME[2]);
  row("dark_from", hm(darkFrom), "00:00"); yes("dark_on", darkOn, false); row("dark_to", hm(darkTo), "08:00");
  yes("feat_countdown", featCountdown, false); yes("feat_feed", featFeed, false); yes("feat_football", featFootball, false); yes("feat_news", featNews, false); yes("feat_spotify", featSpotify, false); yes("feat_weather", featWeather, false);
  row("feed_groups_off", feedGroupsOff, "\n"); row("feed_items_off", feedItemsOff, "\n"); if (!email) row("feed_items_seen", feedSeen, "\n"); row("feed_prefix", feedPrefix, FEED_DEFAULT_PREFIX);
  yes("flip_effect", flipEffect, false); num("flip_ms", flipMs, 60); num("flip_steps", flipSteps, 12);
  secret("football_key", fbKey); yes("football_on", fbOn, false);
  row("ha_groups_removed", haKindsGone, "\n"); yes("ha_linked", haLinked, false); row("ha_names", haNames, "\n"); row("ha_on", haOn, "\n"); row("ha_removed", haGone, "\n"); secret("ha_token", haToken); row("ha_url", exportAddress(haUrl), "");
  num("hold_min", holdMin, 10); row("hostname", hostName, DEFAULT_HOSTNAME);
  static const char* const UNIT[3] = {"minutes", "hours", "forever"};
  row("msg_as", wmSetAs ? "vestaboard" : "dmd", "dmd"); row("msg_colour", colExport(wmSetCol, WM_COL_KEY, WM_COL_NAME), WM_COL_NAME[2]); row("msg_font", WM_FONT_NAME[wmSetFont], WM_FONT_NAME[1]);
  num("msg_hold_n", wmHoldN, 30); row("msg_hold_unit", UNIT[wmHoldUnit], UNIT[0]); row("msg_size", WM_SIZE_NAME[wmSetSize], WM_SIZE_NAME[1]);
  row("msg_vestaboard_colour", colExport(vbSetCol, VB_COL_KEY, VB_COL_NAME), VB_COL_NAME[0]); row("msg_vestaboard_strategy", VB_STRAT_NAME[vbSetStrat], VB_STRAT_NAME[0]);
  row("mqtt_host", mqHost, ""); secret("mqtt_password", mqPass); num("mqtt_port", mqPort, 1883); row("mqtt_user", mqUser, "");
  row("news_url", exportAddress(newsUrl), "https://feeds.bbci.co.uk/news/rss.xml"); yes("note_follow", noteFollow, true);
  { String o; for (int i = 0; i < ordN; i++) { if (i) o += ", "; o += ORD_NAMES[ordKindIndex(ordKind[i])]; o += " "; o += String(ordSecs[i]); } row("order", o, "Clock 45, Animations 45"); }
  yes("panel_inverted", invertData, false); num("panel_latch_blanking", latBlank, 4); row("panel_picture", PANEL_PIC[panelPic], PANEL_PIC[0]); yes("panel_swap", swapPanels, false); num("panel_signal_speed_mhz", clkMHz, 8); yes("panel_signal_timing", clkPhase, true);
  row("playing_for", PLAY_NAMES[playFor], PLAY_NAMES[0]); row("skip_version", skipVer, ""); num("spotify_at", (long)spotAt, 0); yes("spotify_bar", spotBar, true); yes("spotify_h", spotH, false); row("spotify_id", spotId, ""); yes("spotify_m", spotM, true); secret("spotify_token", spotToken);
  row("timezone", tzName, "Europe/London"); row("update_url", exportAddress(updateUrl), DEFAULT_UPDATE_URL); yes("update_verify", updateVerify, true); yes("use_ha", useHa, false);
  row("weather_lat", wxLat, "51.51"); row("weather_lon", wxLon, "-0.13"); row("weather_place", wxPlace, "LONDON"); row("wifi_name", wifiSsid, ""); secret("wifi_password", wifiPass);
  if (email && !size && !left) r += "(none)\n";
  if (left) r += "(" + String(left) + " more left out)\n";
  return r;
}
// The report cut down for an email: the problems, the main readings, and as many of the changed settings as fit
String emailReport(const std::vector<String>& probs) {
  static const char* const LINES[] = {"Board ID: ", "Version: ", "Up for: ", "Last restart: ", "Wi-Fi: ", "Memory: ", "SD card: ", "Panel: ", "Home Assistant: ", "Broker: ", "Last update check: "};
  String r = probs.empty() ? "No problems found\n" : "Problems found:\n"; int size = 0;
  for (auto& p : probs) {
    if (size + (int)p.length() > EMAIL_PROBLEMS) { r += "- (more on the page)\n"; break; }
    size += p.length(); r += "- " + p + "\n";
  }
  r += "\n";
  String d = diagReport(); int stop = d.indexOf("\n\nRecent events");
  for (int a = 0, z; a < stop; a = z + 1) {
    z = d.indexOf("\n", a);
    String line = d.substring(a, z);
    for (auto w : LINES) if (line.startsWith(w)) { r += shortened(line, EMAIL_VALUE) + "\n"; break; }
  }
  r += "\n";
  const char* end = "\n(This is a short version. Download on the Status report page has everything.)\n";
  int room = EMAIL_ALL - (int)r.length() - (int)strlen(end) - 60;
  return r + exportSettings(room > 0 ? room : 0) + end;
}
// Plain-language problems found, for the top of the page
std::vector<String> diagProblems() {
  std::vector<String> p;
  if (!wifiUp()) p.push_back("Not on Wi-Fi. Check the router, or open Wi-Fi settings (or join the TurboDMD-Setup hotspot) to set it again.");
  else if (WiFi.RSSI() < -80) p.push_back("The Wi-Fi signal is very weak (" + String(WiFi.RSSI()) + " dBm). Move the board or the router closer.");
  if (!timeValid()) p.push_back("The clock hasn't got the time from the internet yet. It needs Wi-Fi with internet access.");
  if (!sdOk) p.push_back("No microSD card found, so there are no animations. Check the card is in, and the SD module wires (SCK 18, MISO 19, MOSI 23, CS 13).");
  else if (animTotal == 0) p.push_back(cardKind == KIND_TURBO ? String("The microSD card has no animations. A TurboDMD card needs the /anim folder (names.txt and the .rda files), or use your original Run-DMD card as it is.")
                                                              : String("The Run-DMD card was found but no animations could be read from it."));
  esp_reset_reason_t rr = esp_reset_reason();
  if (rr == ESP_RST_BROWNOUT) p.push_back("The last restart was a power dip. Use a 5 V supply of at least 4 A and thick wires to the panels.");
  if (rr == ESP_RST_PANIC || rr == ESP_RST_INT_WDT || rr == ESP_RST_TASK_WDT || rr == ESP_RST_WDT) p.push_back("The last restart was a crash. Download the report below and send it to the firmware author.");
  if (ESP.getMinFreeHeap() < 20000) p.push_back("Memory got low (" + String(ESP.getMinFreeHeap() / 1024) + " KB). Turning off some feeds may help.");
  if (mqttWanted() && !mqtt.connected()) p.push_back("Not connected to the broker Mintyserver sends to. Check Feeds, Mintyserver feeds, Connection information.");
  if (featFeed && !mqHost.length()) p.push_back("Mintyserver feeds have no broker address yet. Add it under Feeds, Mintyserver feeds, Connection information.");
  if (haReady() && haError.length()) p.push_back("Home Assistant feeds: " + haError + ". Check Feeds, Home Assistant feeds, Connection information.");
  auto bad = [&](bool on, const String& e, const char* n) { if (on && e.length() && !e.startsWith("ok")) p.push_back(String(n) + ": " + e); };
  bad(featWeather, errWx, "Weather"); bad(featNews, errNews, "News"); bad(featFootball, errFoot, "Football");
  if (updErr.length()) p.push_back("Updates: " + updErr);
  if (adminPass == ADMIN_PASS) p.push_back("The board password is still the starting one. Change it under Settings, Board password.");
  return p;
}
// ---------------- brightness and the dark period (2.5.0) ----------------
// One brightness for whenever the screen is on, and an optional dark period: two times of day
// between which the panels are off. Messages, timers and tests wake a
// dark screen for a minute. (2.4.0 and before had up to six periods, each a percentage, on chosen
// days. What is left of that here only reads those old settings, to turn them into a dark period.)
struct SchedPeriod { int from = -1, to = -1, pct = 100, days = 0; };   // minutes since midnight; days 0 = every day, 1 = Mon-Fri, 2 = Sat-Sun
const int SCHED_N = 6;
SchedPeriod sched[SCHED_N];
const int WAKE_PCT = 40;                 // a woken screen is at least this bright
const unsigned long WAKE_MS = 60000;     // how long a message keeps a dark screen awake
unsigned long wakeUntil = 0; bool wakeSet = false;
int appliedBrightness = -1; int schedPct = 100;

int parseHHMM(const String& s) {          // "8", "08:00", "8.30", "24:00" -> minutes, -1 if bad
  String t = s; t.trim(); if (!t.length()) return -1;
  int c = t.indexOf(':'); if (c < 0) c = t.indexOf('.');
  int h = (c < 0 ? t : t.substring(0, c)).toInt(), m = c < 0 ? 0 : t.substring(c + 1).toInt();
  if (h < 0 || h > 24 || m < 0 || m > 59 || (h == 24 && m)) return -1;
  for (size_t i = 0; i < t.length(); i++) if (!isDigit(t[i]) && t[i] != ':' && t[i] != '.') return -1;
  return h * 60 + m;
}
String fmtHHMM(int m) { if (m < 0) return ""; char b[8]; snprintf(b, sizeof(b), "%02d:%02d", m / 60, m % 60); return b; }
void schedFromString(const String& s) {   // "480-840=100@0;..." as 2.4.0 stored it
  for (int i = 0; i < SCHED_N; i++) sched[i] = SchedPeriod();
  int i = 0, p = 0;
  while (i < SCHED_N && p < (int)s.length()) {
    int e = s.indexOf(';', p); if (e < 0) e = s.length();
    String it = s.substring(p, e); p = e + 1;
    int d = it.indexOf('-'), q = it.indexOf('='), a = it.indexOf('@');
    if (d < 0 || q < 0 || a < 0) continue;
    sched[i].from = it.substring(0, d).toInt(); sched[i].to = it.substring(d + 1, q).toInt();
    sched[i].pct = constrain((int)it.substring(q + 1, a).toInt(), 0, 100); sched[i].days = constrain((int)it.substring(a + 1).toInt(), 0, 2);
    i++;
  }
}
// The panel driver wants 0-255; people get 0-100 %. Going there and back never changes the number.
int brightnessPct() { return (brightness * 100 + 127) / 255; }
int pctToBrightness(int pct) { return (constrain(pct, 0, 100) * 255 + 50) / 100; }
// Once, on a board that 2.4.0 or older set up: brightness 80 %, the longest time its schedule had the
// panels off every day becomes the dark period, and the clock starts as Run 18 in red.
void upgradeTo25(bool oldSchedOn, const String& oldPeriods, bool usedFeed) {
  brightness = pctToBrightness(80);
  darkOn = false; darkFrom = 0; darkTo = 480;
  if (oldSchedOn) {
    schedFromString(oldPeriods);
    int best = 0;
    for (int i = 0; i < SCHED_N; i++) {
      const SchedPeriod& p = sched[i];
      if (p.from < 0 || p.to < 0 || p.pct != 0 || p.days != 0) continue;
      int a = ((p.from + 15) / 30 * 30) % 1440, b = ((p.to + 15) / 30 * 30) % 1440, len = (p.to - p.from + 1440) % 1440;
      if (a != b && len > best) { best = len; darkOn = true; darkFrom = a; darkTo = b; }
    }
  }
  clockFont = 0; clockSize = 18; clockCol = 0;
  if (usedFeed) feedLearn = -1;          // the readings it already shows stay as they are
  saveSettings();
}
bool darkNow() {
  if (!darkOn || darkFrom == darkTo || !timeValid()) return false;
  time_t n = time(nullptr); struct tm t; localtime_r(&n, &t);
  int m = t.tm_hour * 60 + t.tm_min;
  return darkFrom < darkTo ? (m >= darkFrom && m < darkTo) : (m >= darkFrom || m < darkTo);   // may cross midnight
}
void wakeScreen() { wakeSet = true; wakeUntil = millis() + WAKE_MS; }
int currentPercent() {
  schedPct = darkNow() ? 0 : 100;
  if (displayPaused) return 0;
  int pct = schedPct;
  bool awake = (wakeSet && (long)(millis() - wakeUntil) < 0) || timerAlarmOn() || timerOnScreen() || testActive || apMode;
  if (awake && pct < WAKE_PCT) pct = WAKE_PCT;
  return pct;
}
bool screenDark() { return currentPercent() == 0; }
void applyBrightness(bool force) {
  int b = brightness * currentPercent() / 100;
  if (force || b != appliedBrightness) { appliedBrightness = b; dma->setBrightness8(b); }
}
void serviceBrightness() {
  static unsigned long last = 0;
  if (millis() - last < 1000) return;
  last = millis();
  applyBrightness();
}
String scheduleStatus() {
  String s = String(brightnessPct()) + "%, ";
  if (!darkOn) return s + "screen on all the time";
  int pct = currentPercent();
  s += "screen off from " + fmtHHMM(darkFrom) + " to " + fmtHHMM(darkTo);
  if (schedPct == 0) s += pct ? " (dark now, woken up)" : " (dark now)";
  return s;
}

// The logo on the panel. One byte per pixel (red level, green level, 0-15 each), through the
// same brightness curve as the animations.
unsigned long logoShownAt = 0;
void drawLogo() {
  for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) {
    uint8_t v = pgm_read_byte(&LOGO_PANEL[y * W + x]);
    putPixel(x, y, LEVEL[v >> 4], LEVEL[v & 15]);
  }
  dma->flipDMABuffer();
  logoShownAt = millis();
}
// The panel's last picture before the Restart and Shut down buttons do their work: the MintySoft logo for 3 seconds,
// then its lights go out one by one, in random order, over 3 more. Nothing else runs meanwhile. Restarts the board does
// itself (an update, a changed setting) have none of this. Easy to take out if room is ever short: this part, goodbye.h
// and its picture, and the other lines with "goodbye" in them.
#include "goodbye.h"      // the picture, 4 KB (made by tools/make_assets.py)
const unsigned long GOODBYE_LOGO_MS = 3000, GOODBYE_FADE_MS = 3000;
bool goodbyePending = false;
void drawGoodbye(unsigned long ms, uint32_t seed) {     // ms since it began; the same seed all through
  uint32_t gone = ms <= GOODBYE_LOGO_MS ? 0 : min(65536UL, (ms - GOODBYE_LOGO_MS) * 65536UL / GOODBYE_FADE_MS);
  for (int i = 0; i < W * H; i++) {
    uint32_t n = ((uint32_t)i + seed) * 2654435761UL;    // each light's own moment to go out, 0 to 65535: no list to keep
    n ^= n >> 15; n *= 2246822519UL; n ^= n >> 13;
    uint8_t v = (n & 0xFFFF) < gone ? 0 : pgm_read_byte(&GOODBYE_PANEL[i]);
    putPixel(i % W, i / W, LEVEL[v >> 4], LEVEL[v & 15]);
  }
  flipPanel();
}
void playGoodbye() {
  goodbyePending = false;
  displayPaused = false; testActive = true; applyBrightness(true);      // seen even when paused or in the dark period
  uint32_t seed = esp_random(); unsigned long t0 = millis(), ms;
  while ((ms = millis() - t0) < GOODBYE_LOGO_MS + GOODBYE_FADE_MS) { drawGoodbye(ms, seed); delay(20); }
  drawGoodbye(ms, seed);                                 // all dark
  delay(300);
}
// Shut down: this board can't cut its own power, so it turns Wi-Fi off and does nothing more until the power is switched
// off and on. The panel driver is left sending a dark picture on purpose: in the chip's sleep the panel's wires would be
// left loose, and lights could stay lit.
bool shutDownAsked = false, isShutDown = false;
void shutDown() {
  player.active = false;
  canvas.fillScreen(0); cornerOff(); present(false); dma->setBrightness8(0);
  WiFi.disconnect(true);
  isShutDown = true;
}
// Start-up: the logo for 5 s (drawn as soon as the panel starts), then version, IP address and name for 10 s
void drawStartupInfo() {
  canvas.fillScreen(0);
  canvas.setTextSize(1);
  String l1 = "TURBODMD v" FW_VERSION;
  String l2 = WiFi.isConnected() ? WiFi.localIP().toString() : String("NO WIFI");
  String l3 = hostName + ".local";
  if (l3.length() > 21) l3 = hostName;                  // 21 characters fit across the panel
  String lines[3] = {l1, l2, l3};
  canvas.setTextColor(15);                              // all three as bright: the name is the address people type
  for (int i = 0; i < 3; i++) {
    canvas.setCursor((W - (int)lines[i].length() * 6 + 1) / 2, 1 + i * 11);
    canvas.print(lines[i]);
  }
  present(false);
  diagTestKey = ""; testActive = true; testUntil = millis() + 10000;
}
void showStartupScreen() { startupInfoPending = true; diagTestKey = ""; testActive = true; testUntil = millis() + 20000; }
void serviceStartup() {
  if (!startupInfoPending || millis() - logoShownAt < 5000) return;
  startupInfoPending = false;
  if (setupDone && wifiUp()) showConnected(); else drawStartupInfo();
}

// =====================================================================
//  Web pages (port 80). Same menu, page names, order and wording as TurboDMD Colour.
//  The look comes from family.css, which both products share; this product adds only
//  its own logo and accent colour.
// =====================================================================
// 2.9.0: four tabs at the bottom of the screen; everything else is a row on Home or Settings
struct NavItem { const char* href; const char* name; };
const NavItem NAV[] = {{"/", "Home"}, {"/settings", "Settings"}, {"/updates", "Firmware<br>update"}, {"/info", "About"}};
extern const char* const IC_HOME; extern const char* const IC_COG; extern const char* const IC_DOWN; extern const char* const IC_INFO;
String svgIcon(const char* paths);
// Black, the logo across nine tenths of the screen, "by MintySoft" and the version at the bottom, for three seconds. Always shown, once each time
// the web app is opened (the browser remembers it until the app is closed), not from page to page.
String splashHtml() {
  if (apMode) return "";
  return "<div id=splash><img src='/logo.png?v=" FW_VERSION "' width=480 height=120 style='height:auto;aspect-ratio:4/1' alt=''><img class=by src='/by.png?v=" FW_VERSION "' width=480 height=91 alt='by MintySoft'><div>Version " FW_VERSION "</div></div>"
         "<script>(function(){var s=document.getElementById('splash');try{if(sessionStorage.getItem('splash')){s.remove();return}"
         "sessionStorage.setItem('splash','1')}catch(e){}setTimeout(function(){s.remove()},3000)})()</script>";
}

String pageHead(const char* title, const char* active = "", bool menu = true, const String& extraHead = "", bool one = false, bool heading = true) {
  String h = F("<!doctype html><html lang=en><head><meta charset=utf-8><meta name=viewport content='width=device-width,initial-scale=1'>"
               "<meta name=theme-color content='#08090c'><meta name=apple-mobile-web-app-capable content=yes>"
               "<link rel=apple-touch-icon href=/apple-touch-icon.png><link rel=icon type=image/png sizes=192x192 href=/icon-192.png>"
               "<link rel=manifest href=/manifest.webmanifest><link rel=stylesheet href='/family.css?v=" FW_VERSION "'><script src='/tabs.js?v=" FW_VERSION "'></script><style>:root{--accent:#ffb300}</style>");
  h += extraHead;
  h += "<title>" + String(title) + " &middot; " PRODUCT_NAME "</title></head><body" + String(one ? " class=one" : "") + ">" + splashHtml() + "<header><a class=brand href=/><img src='/logo.png?v=" FW_VERSION "' width=480 height=120 style='aspect-ratio:4/1' alt='" PRODUCT_NAME "'></a></header>";
  if (menu) {
    const char* const icons[] = {IC_HOME, IC_COG, IC_DOWN, IC_INFO}; int i = 0;
    h += "<nav>";
    for (auto& n : NAV) h += String("<a href=") + n.href + (strcmp(n.href, active) ? "" : " class=on") + ">" + svgIcon(icons[i++]) + "<span>" + n.name + "</span></a>";
    h += "</nav>";
  }
  h += "<main>";
  if (heading) h += "<h1>" + String(title) + "</h1>";
  return h;
}
String pageFoot(bool signOut = true) {          // 2.4.0: Sign out is on the Diagnostics page only
  return "<footer>" PRODUCT_NAME " v" FW_VERSION " &middot; " + boardId() + "</footer></main></body></html>";
}
// A short page with a message, for "saved", "restarting" and mistakes
void sendMsg(const char* title, const String& body, int refreshSecs = 0, const char* url = "/") {
  String extra;
  if (refreshSecs) extra = "<meta http-equiv=refresh content='" + String(refreshSecs) + ";url=" + url + "'>";
  server.send(200, "text/html", pageHead(title, "", !apMode, extra) + body + pageFoot(!apMode));
}
void redirectTo(const char* where) { server.sendHeader("Location", where); server.send(303); }
void redirectHome() { redirectTo("/"); }

// ---------------- form pieces ----------------
String chk(const char* name, bool on, const String& label) {
  return String("<label><input type=checkbox name=") + name + " value=1" + (on ? " checked" : "") + "> " + label + "</label>";
}
// A password box with a Show button beside it (the "eye")
String pwField(const char* name, const char* label, const char* autocomplete, int size = 16, const char* placeholder = "") {
  return String("<label class=pw>") + label + " <span><input type=password name=" + name + " size=" + String(size) + " autocomplete=" + autocomplete + " placeholder=\"" + placeholder + "\">"
         "<button type=button class=alt onclick=\"var i=this.previousElementSibling;i.type=i.type=='password'?'text':'password';this.textContent=i.type=='password'?'Show':'Hide'\">Show</button></span></label>";
}
// A saved key or password is never sent back to the browser: its box shows ***** and leaving it alone
// keeps what is saved. The "clear" tick box removes it (fKey).
void readSecret(const char* name, String& dst) {
  String clr = String(name) + "__clear";
  if (server.hasArg(clr.c_str())) { dst = ""; return; }
  String v = server.arg(name); v.trim();
  if (v.length() && v != "*****") dst = v;
}
String kv(const char* k, const String& v) { return String("<div class=kv><span>") + k + "</span><span>" + v + "</span></div>"; }
// What is wrong with a new password ("" = nothing). The same rules and words as TurboDMD Colour.
String passwordProblem(const String& p1, const String& p2) {
  String t = p1; t.trim();
  if (t != p1) return "NOT changed: the board password has a space at the start or the end. Type it again without the space.";
  if (p1.length() < 6) return "NOT changed: the board password needs at least 6 characters.";
  if (p1 != p2) return "NOT changed: the two board passwords don't match.";
  return "";
}

// ---------------- signing in ----------------
// The board's own sign-in page instead of the browser's pop-up box: it can show what you type,
// says when the password is wrong, and a phone can save the password (with Face ID or a fingerprint).
// "Keep me signed in" leaves a one-year pass on that device. Up to SESS_N devices are remembered;
// changing the password forgets them all. Programs can still sign in the old way (HTTP Basic).
const int SESS_N = 5;
String sessions[SESS_N];
int loginFails = 0; unsigned long loginLockUntil = 0;
void loadSessions() {
  prefs.begin("runboard", true); String all = prefs.getString("sess", ""); prefs.end();
  int k = 0, p = 0;
  while (k < SESS_N && p < (int)all.length()) {
    int e = all.indexOf(',', p); if (e < 0) e = all.length();
    String t = all.substring(p, e); p = e + 1;
    if (t.length() == 32) sessions[k++] = t;
  }
}
void saveSessions() {
  String all;
  for (int i = 0; i < SESS_N; i++) if (sessions[i].length()) { if (all.length()) all += ","; all += sessions[i]; }
  prefs.begin("runboard", false); prefs.putString("sess", all); prefs.end();
}
void forgetSessions() { for (int i = 0; i < SESS_N; i++) sessions[i] = ""; saveSessions(); }
String cookieToken() {
  String c = server.header("Cookie");
  int from = 0;
  while (true) {
    int i = c.indexOf("td=", from);
    if (i < 0) return "";
    if (i == 0 || c[i - 1] == ' ' || c[i - 1] == ';') {
      int e = c.indexOf(';', i);
      String t = c.substring(i + 3, e < 0 ? (int)c.length() : e); t.trim();
      return t;
    }
    from = i + 3;
  }
}
bool sessionOk() {
  String t = cookieToken();
  if (t.length() != 32) return false;
  for (int i = 0; i < SESS_N; i++) if (sessions[i] == t) return true;
  return false;
}
// Every page but the sign-in page, the style, the logo and (while the hotspot is open) setup calls this first
bool adminOk() {
  // While an update downloads, only the progress bar is answered: a full page now could run the board out of memory.
  if (installing) { server.send(503, "text/plain", "The board is installing an update. Try again in a minute."); return false; }
  if (sessionOk()) return true;
  if (server.authenticate(ADMIN_USER, adminPass.c_str())) return true;
  // A person opening a page goes to the sign-in page. A form sent after the pass ran out, or a
  // program without the password, gets a plain "not signed in" answer (never the browser's pop-up box).
  if (server.method() == HTTP_GET) redirectTo("/login");
  else server.send(401, "text/html", pageHead("Sign in first", "", false) + "<p>You are not signed in. <a href=/login>Sign in</a></p>" + pageFoot(false));
  return false;
}
void sendLogin(const String& msg) {
  String h = pageHead("Sign in", "", false);
  if (msg.length()) h += "<div class='banner warn'><b>" + msg + "</b></div>";
  h += F("<form method=post action=/login class=card>"
         "<label>User name <input name=username value=admin autocomplete=username readonly size=12></label><br>");
  h += pwField("password", "Board password", "current-password") + "<br>" + chk("keep", true, "Keep me signed in on this device") +
       "<br><button class=big>Sign in</button></form>"
       "<p><small>Forgotten the board password? Hold the BOOT button on the ESP32 for 5 seconds. The board forgets its Wi-Fi and opens the "
       "<b>TurboDMD-Setup</b> hotspot, where you set the Wi-Fi and a new board password. Nothing else is lost.</small></p>";
  server.send(200, "text/html", h + pageFoot(false));
}
void handleLoginPage() { if (sessionOk()) { redirectHome(); return; } sendLogin(""); }
void handleLoginDo() {
  if ((long)(millis() - loginLockUntil) < 0) { sendLogin("Too many wrong tries. Wait a minute, then try again."); return; }
  if (server.arg("password") != adminPass) {
    if (++loginFails >= 5) { loginFails = 0; loginLockUntil = millis() + 60000UL; }
    logEvent("Wrong board password on the sign-in page");
    sendLogin("Wrong board password. Capital letters matter.");
    return;
  }
  loginFails = 0;
  char tok[33];
  snprintf(tok, sizeof(tok), "%08x%08x%08x%08x", (unsigned)esp_random(), (unsigned)esp_random(), (unsigned)esp_random(), (unsigned)esp_random());
  int n = 0;                                                               // close any gaps, oldest first
  for (int i = 0; i < SESS_N; i++) if (sessions[i].length()) { String t = sessions[i]; sessions[i] = ""; sessions[n++] = t; }
  if (n == SESS_N) { for (int i = 0; i < SESS_N - 1; i++) sessions[i] = sessions[i + 1]; n = SESS_N - 1; }   // full: the oldest device drops off
  sessions[n] = tok;
  saveSessions();
  String ck = String("td=") + tok + "; Path=/; HttpOnly; SameSite=Lax";
  if (server.hasArg("keep")) ck += "; Max-Age=31536000";                   // a year; without it, until the browser closes
  server.sendHeader("Set-Cookie", ck.c_str());
  logEvent("Signed in on the web pages");
  redirectHome();
}
void handleLogout() {
  String t = cookieToken();
  for (int i = 0; i < SESS_N; i++) if (t.length() && sessions[i] == t) sessions[i] = "";
  saveSessions();
  server.sendHeader("Set-Cookie", "td=; Path=/; HttpOnly; SameSite=Lax; Max-Age=0");
  redirectTo("/login");
}

// ---------------- style and logo (no password: the sign-in and setup pages need them) ----------------
// The pages ask for these three with the version in the address (?v=), so a phone keeps them until the next update
void keepOnPhone() { server.sendHeader("Cache-Control", server.hasArg("v") ? "max-age=31536000, immutable" : "max-age=3600"); }
void handleTabsJs() { keepOnPhone(); server.sendHeader("Content-Encoding", "gzip"); server.send_P(200, "application/javascript", (const char*)TABS_JS, TABS_JS_LEN); }   // stored compressed; every browser unpacks it
void handleCss() { keepOnPhone(); server.sendHeader("Content-Encoding", "gzip"); server.send_P(200, "text/css", (const char*)FAMILY_CSS, FAMILY_CSS_LEN); }
void handleLogoPng() { keepOnPhone(); server.send_P(200, "image/png", (const char*)LOGO_PNG, LOGO_PNG_LEN); }
void handleByPng() { keepOnPhone(); server.send_P(200, "image/png", (const char*)BY_PNG, BY_PNG_LEN); }
// Home-screen icons: a phone asks for these without signing in
void handleIcon180() { server.sendHeader("Cache-Control", "max-age=86400"); server.send_P(200, "image/png", (const char*)ICON180_PNG, ICON180_PNG_LEN); }
void handleIcon192() { server.sendHeader("Cache-Control", "max-age=86400"); server.send_P(200, "image/png", (const char*)ICON192_PNG, ICON192_PNG_LEN); }
void handleManifest() {
  server.sendHeader("Cache-Control", "max-age=3600");
  server.send(200, "application/manifest+json", F("{\"name\":\"" PRODUCT_NAME "\",\"short_name\":\"" PRODUCT_NAME "\",\"start_url\":\"/\",\"scope\":\"/\","
    "\"display\":\"standalone\",\"background_color\":\"#000000\",\"theme_color\":\"#08090c\","
    "\"icons\":[{\"src\":\"/icon-192.png\",\"sizes\":\"192x192\",\"type\":\"image/png\"}]}"));
}
// How far an install has got, for the progress bar on the web page (answered even while it downloads)
void handleApiUpdate() {
  if (!sessionOk() && !server.authenticate(ADMIN_USER, adminPass.c_str())) { server.send(401, "application/json", "{\"error\":\"not signed in\"}"); return; }
  bool busy = installing || installPending;
  JsonDocument d;
  d["version"] = FW_VERSION; d["busy"] = busy;
  if (installing) d["pct"] = installPct; else d["pct"] = nullptr;
  d["step"] = installing ? installStep : "";
  d["error"] = busy ? String("") : updErr;
  String out; serializeJson(d, out);
  server.sendHeader("Cache-Control", "no-store");
  server.send(200, "application/json", out);
}
// The page shown while a version installs: a bar that follows the board through its restart
void sendInstalling(const String& version) {
  String v;                                     // goes into the page's script, so letters, digits, dots and dashes only
  for (size_t i = 0; i < version.length() && v.length() < 20; i++) { char ch = version[i]; if (isalnum((unsigned char)ch) || ch == '.' || ch == '-') v += ch; }
  String b = "<p id=ust>Installing version " + v + "...</p><progress id=ubar max=100 value=0 style='width:100%;height:1.6em'></progress>"
    "<p><small id=uhint>The panel shows the same progress. The board restarts by itself when the new version is in place, and this page then says so. Leave it open.</small></p>"
    "<noscript><p>Open the <a href=/updates>Firmware update page</a> again in a minute.</p></noscript>"
    "<script>(function(){var from='" FW_VERSION "',v='" + v + "',st=document.getElementById('ust'),bar=document.getElementById('ubar'),gone=false,stop=false;"
    "function end(t,c){stop=true;st.textContent=t;st.className=c;bar.value=100;setTimeout(function(){location='/updates'},4000)}"
    "function tick(){if(stop)return;"
    "fetch('/api/update',{cache:'no-store'}).then(function(r){if(r.status==401){location='/updates';stop=true;throw 0}if(!r.ok)throw 1;return r.json()}).then(function(d){"
    "if(d.version!=from)return end('Version '+d.version+' is installed and running.','ok');"
    "if(gone&&!d.busy)return end('The board restarted and is still on version '+d.version+'. The Firmware update page says why.','bad-t');"
    "if(d.busy){if(d.pct!=null)bar.value=d.pct;st.textContent=d.step=='RESTARTING'?'Restarting...':'Downloading version '+v+': '+(d.pct||0)+'%'}"
    "else if(d.error){stop=true;st.textContent='The update did not install: '+d.error;st.className='bad-t';bar.value=0;"
    "document.getElementById('uhint').innerHTML='Nothing has changed on the board. <a href=/updates>Back to Firmware update</a>'}"
    "}).catch(function(e){if(stop||e===1)return;gone=true;bar.removeAttribute('value');st.textContent='Restarting. This takes about half a minute...'})}"
    "setInterval(tick,1000);tick()})()</script>";
  server.send(200, "text/html", pageHead("Installing", "/updates", !apMode) + b + pageFoot(!apMode));
}

// ---------------- Home ----------------
String homeMsg; bool homeMsgBad = false;
String banners() {
  String h;
  if (adminPass == ADMIN_PASS) h += F("<div class='banner warn'><a href=/settings/password><b>Change the board password</b></a></div>");
  if (updAvail && !otaPending) h += "<div class='banner uup'><a href=/updates><b>Version " + esc(updLatest) + " is available</b></a></div>";
  return h;
}
// Buttons on the Settings pages come back to the page they are on
void redirectBack() {
  String back = server.arg("back");
  if (back.startsWith("/settings") && back.indexOf("//") < 0 && back.indexOf('\n') < 0 && back.indexOf('\r') < 0) redirectTo(back.c_str());
  else redirectHome();
}
void handleText() {
  if (!adminOk()) return;
  uint8_t msg[ROWS][COLS]; textToBoard(server.arg("t"), msg);
  showMessage(msg, "", 0, 1);
  if (server.hasArg("js")) server.send(200, "text/plain", "ok"); else redirectHome();
}
void handleMode() {
  if (!adminOk()) return;
  if (server.arg("m") == "note") { enterNote(); armHold(); } else exitNote();
  redirectHome();
}
void handleInfoNow() { if (!adminOk()) return; showInfoNow(); redirectHome(); }
void handlePlay() {
  if (!adminOk()) return;
  String a = server.arg("a"); a.trim(); int idx = -1;
  bool random = server.hasArg("random") || a == "random";
  if (random) { if (enabledAnims.size()) idx = enabledAnims[esp_random() % enabledAnims.size()]; }
  else if (a.length() && isDigit(a[0])) idx = a.toInt();
  else if (a.length()) idx = findAnimByName(a);
  // 1.2.4 did nothing, and said nothing, when the name was not on the card
  if (!sdOk) { homeMsg = "No animation played: no card with animations was found."; homeMsgBad = true; }
  else if (!random && !a.length()) { homeMsg = "Type an animation's name or number first."; homeMsgBad = true; }
  else if (idx < 1 || !startAnimation(idx)) {
    homeMsg = random ? String("No animation played: none on the card are switched on.") : "No animation called \"" + a + "\" was found on the card.";
    homeMsgBad = true;
  }
  String back = server.arg("back");
  if (back.startsWith("/files")) { if (homeMsgBad) homeMsg = ""; homeMsgBad = false; redirectTo(back.c_str()); } else redirectHome();
}
void handleSystem() {
  if (!adminOk()) return;
  String a = server.arg("a");
  if (a == "pause" || a == "resume") {
    displayPaused = a == "pause";
    logEvent(displayPaused ? "Display paused from the web page" : "Display resumed from the web page");
    applyBrightness(true);
  } else if (a == "restart") {
    logEvent("Restart from the web page");
    sendMsg("Restarting", "<p>Restarting: back in about 30 seconds. This page reloads by itself.</p>", 30, "/settings/system");
    goodbyePending = true; restartPending = true; restartAt = millis() + 1000;
    return;
  } else if (a == "shutdown") {
    logEvent("Shut down from the web page");
    sendMsg("Bye for now", "<p>Shutting down: wait 10 seconds before switching off. This page can be closed.</p>");
    goodbyePending = true; shutDownAsked = true; restartAt = millis() + 1000;
    return;
  }
  redirectBack();
}

// ---------------- Display ----------------
extern const char* const IC_CLOCK;
extern const char* const IC_MOON;
String navRow(const char* icon, const String& name, const String& st, const String& href, const char* cls, bool grey);
String timeSelect(const char* name, int cur) {       // every half hour of the day
  String h = String("<select form=bs name=") + name + ">";      // its Save button is at the foot of the page
  for (int m = 0; m < 1440; m += 30) h += "<option" + String(m == cur / 30 * 30 ? " selected>" : ">") + fmtHHMM(m) + "</option>";
  return h + "</select>";
}
extern const char* const IC_LIST; extern const char* const IC_BIN; extern const char* const IC_CHIP;
String oneHead(const String& title, const char* active, const char* backHref = nullptr, const String& backName = "", const String& msg = "", bool heading = true);
String clockSummary() {
  String zone = tzName.substring(tzName.lastIndexOf('/') + 1); zone.replace("_", " ");
  return String(CLOCK_FONT_NAME[clockFont]) + " " + String(clockNearestSize(clockFont, clockSize)) + " &middot; " + colName(clockCol, CLOCK_COL_NAME) + " &middot; " + (clock24 ? "24h" : "12h") + " &middot; " + zone;
}
void handleDisplayPage() {       // Settings > Board setup: brightness and the dark period
  if (!adminOk()) return;
  String h = oneHead("Board setup", "/settings", "/settings", "Settings") + "<div class=dform><div class=drow><b>Display brightness</b><select name=bright form=bs>";
  { int cur = brightnessPct();
    if (cur <= 0) h += "<option value=0 selected>Off</option>";
    for (int v = 1; v <= 100; v++) if (v % 10 == 0 || v == cur) h += "<option value=" + String(v) + (v == cur ? " selected>" : ">") + String(v) + "%</option>"; }
  h += "</select></div><div class=drow><b>Dark period</b><form method=post action=/display><input type=hidden name=k value=dark><button class='oo " + String(darkOn ? "on'>ON" : "off'>OFF") + "</button></form></div>"
       "<div class=dnote id=dk0>Screen stays on all the time</div>"
       "<div id=dk1><div class=dnote>Turn off the screen between these times</div><div class=dtimes>" + timeSelect("dark_from", darkFrom) + "<span>and</span>" + timeSelect("dark_to", darkTo) + "</div></div></div><form method=post action=/display id=bs><div class=actbar><button class='send sv'>Save</button></div></form>";
  server.send(200, "text/html", h + pageFoot());
}
bool already(int now);
void handleDisplaySave() {         // the Dark period button counts at once and comes by itself; Save sends the rest
  if (!adminOk()) return;
  if (server.arg("k") == "dark" && !already(darkOn)) darkOn = !darkOn;
  if (server.hasArg("bright")) brightness = pctToBrightness((int)server.arg("bright").toInt());
  int a = parseHHMM(server.arg("dark_from")), b = parseHHMM(server.arg("dark_to"));
  if (a >= 0 && a < 1440 && a % 30 == 0) darkFrom = a;
  if (b >= 0 && b < 1440 && b % 30 == 0) darkTo = b;
  saveSettings();
  applyBrightness(true);
  if (!player.active && !testActive) showCurrent();
  redirectTo("/display");
}

// ---------------- Feeds (2.2.0) ----------------
// One rule for every page here: it fits a single phone screen with no scrolling. So the pages are
// short stacks of rows, and anything longer is split into sub-pages. A row is either a way in
// (name, one status line, an arrow) or a feed (name, status, a cog for its settings, and an ON/OFF
// button that never changes size: green ON, grey OFF, a darker OFF that can't be pressed until the feed is fully set up).
//   /feeds                    the menu
//   /feeds/builtin            the board's own feeds, with one switch for them all
//   /feeds/set?f=0..4         one feed's settings
//   /feeds/source?src=m|h     readings from Mintyserver / Home Assistant, by group. For Home Assistant it
//                             is also the switch and the set-up, until it is linked
//   /feeds/readings?src=&g=   the single readings of one group
//   /feeds/reading?i=         one Home Assistant reading: its name on the panel
//   /feeds/connection?src=m|h Connection information: the broker, or Home Assistant's address
//   /mintyserver              private, linked from nowhere: switches the Mintyserver feed on
const char* const IC_GRID   = "<rect x=3 y=3 width=7 height=7 rx=1 /><rect x=14 y=3 width=7 height=7 rx=1 /><rect x=3 y=14 width=7 height=7 rx=1 /><rect x=14 y=14 width=7 height=7 rx=1 />";
const char* const IC_SERVER = "<rect x=3 y=4 width=18 height=7 rx=2 /><rect x=3 y=13 width=18 height=7 rx=2 /><path d='M7 7.5h.01M7 16.5h.01'/>";
const char* const IC_HOME   = "<path d='M3 11l9-8 9 8'/><path d='M5 10v10h14V10'/><path d='M10 20v-6h4v6'/>";
const char* const IC_MINI = "<rect x=2 y=5 width=20 height=14 rx=2 /><circle cx=15.5 cy=11 r=3.2 /><path d='M15.5 9.6V11l1 .6'/>";
const char* const IC_SLIDE = "<path d='M3 8h8M17 8h4M3 16h4M13 16h8'/><circle cx=14 cy=8 r=3 /><circle cx=10 cy=16 r=3 />";
const char* const IC_HAHOME = "<path d='M12 3l9 8v9H3v-9z'/><path d='M12 20v-9M12 17l-4-3M12 14.5l4-3'/>";
const char* const IC_GLOBE = "<circle cx=12 cy=12 r=9 /><path d='M3 12h18M12 3a14 14 0 0 1 0 18M12 3a14 14 0 0 0 0 18'/>";
const char* const IC_MOON   = "<path d='M20 14.5A8.5 8.5 0 0 1 9.5 4 8.5 8.5 0 1 0 20 14.5z'/>";
const char* const IC_CLOCK  = "<circle cx=12 cy=12 r=9 /><path d='M12 7v5l3 2'/>";
const char* const IC_LINK   = "<path d='M5 12a7 7 0 0 1 14 0'/><path d='M8.5 15a3.5 3.5 0 0 1 7 0'/><path d='M12 18h.01'/><path d='M2 9a10 10 0 0 1 20 0'/>";
const char* const IC_SUN    = "<circle cx=12 cy=12 r=4 /><path d='M12 2v2M12 20v2M2 12h2M20 12h2M5 5l1.5 1.5M17.5 17.5L19 19M5 19l1.5-1.5M17.5 6.5L19 5'/>";
const char* const IC_NEWS   = "<rect x=3 y=4 width=18 height=16 rx=2 /><path d='M7 8h10M7 12h10M7 16h6'/>";
const char* const IC_BALL   = "<circle cx=12 cy=12 r=9 /><path d='M12 7.5l4 3-1.5 4.5h-5L8 10.5z'/>";
const char* const IC_CAL    = "<rect x=3 y=5 width=18 height=16 rx=2 /><path d='M3 10h18M8 3v4M16 3v4'/>";
const char* const IC_LIST   = "<path d='M9 6h11M9 12h11M9 18h11'/><circle cx=4.5 cy=6 r=1.2 /><circle cx=4.5 cy=12 r=1.2 /><circle cx=4.5 cy=18 r=1.2 />";
const char* const IC_BIN    = "<path d='M4 7h16M10 11v6M14 11v6M6 7l1 13h10l1-13M9 7V4h6v3'/>";
const char* const IC_CHIP   = "<rect x=6 y=6 width=12 height=12 rx=2 /><path d='M9 2v4M15 2v4M9 18v4M15 18v4M2 9h4M2 15h4M18 9h4M18 15h4'/>";
const char* const IC_DOWN   = "<path d='M12 4v12M7 11l5 5 5-5M4 20h16'/>";
const char* const IC_FILM   = "<rect x=3 y=5 width=18 height=14 rx=2 /><path d='M8 5v14M16 5v14M3 12h18'/>";
const char* const IC_PULSE  = "<path d='M3 12h4l3-8 4 16 3-8h4'/>";
const char* const IC_INFO   = "<circle cx=12 cy=12 r=9 /><path d='M12 11v6M12 7.5h.01'/>";
const char* const IC_POWER  = "<path d='M12 3v9M6.5 6.5a8 8 0 1 0 11 0'/>";
const char* const IC_DOC    = "<path d='M6 3h8l4 4v14H6zM9 12h6M9 16h6'/>";
const char* const IC_LOCK   = "<rect x=5 y=11 width=14 height=9 rx=2 /><path d='M8 11V8a4 4 0 0 1 8 0v3'/>";
const char* const IC_FONT   = "<path d='M4 20L10 4h2l6 16M6.5 14h9'/>";
const char* const IC_DOT    = "<circle cx=12 cy=12 r=3 />";
// a toothed cog wheel (2.5.0; the first one, a ring with spokes, read as a sun)
const char* const IC_COG    = "<path d='M9.9 4.9L10 2.2L14 2.2L14.1 4.9L15.5 5.5L17.6 3.7L20.3 6.4L18.5 8.5L19.1 9.9L21.8 10L21.8 14L19.1 14.1L18.5 15.5L20.3 17.6L17.6 20.3L15.5 18.5L14.1 19.1L14 21.8L10 21.8L9.9 19.1L8.5 18.5L6.4 20.3L3.7 17.6L5.5 15.5L4.9 14.1L2.2 14L2.2 10L4.9 9.9L5.5 8.5L3.7 6.4L6.4 3.7L8.5 5.5z'/><circle cx=12 cy=12 r=3 />";
String svgIcon(const char* paths) {
  return String("<svg viewBox='0 0 24 24' width=22 height=22 fill=none stroke=currentColor stroke-width=2 stroke-linecap=round stroke-linejoin=round aria-hidden=true>") + paths + "</svg>";
}
const char* const IC_TEMP   = "<path d='M10 4a2 2 0 0 1 4 0v9a4 4 0 1 1-4 0z'/>";
const char* const IC_DROP   = "<path d='M12 3s6 7 6 11a6 6 0 0 1-12 0c0-4 6-11 6-11z'/>";
const char* const IC_BATT   = "<rect x=2 y=7 width=17 height=10 rx=2 /><path d='M22 11v2M6 10v4M10 10v4'/>";
const char* const IC_DOOR   = "<path d='M6 21V3h12v18M3 21h18M14 12h.01'/>";
const char* const IC_PERSON = "<circle cx=12 cy=8 r=4 /><path d='M4 21a8 8 0 0 1 16 0'/>";
const char* const IC_BULB   = "<path d='M9 18h6M10 21h4M12 3a6 6 0 0 0-3.5 10.9V15h7v-1.1A6 6 0 0 0 12 3z'/>";
const char* const IC_MUSIC  = "<path d='M9 18V5l11-2v13'/><circle cx=6 cy=18 r=3 /><circle cx=17 cy=16 r=3 />";
const char* const IC_BOLT   = "<path d='M13 2L4 14h7l-1 8 9-12h-7z'/>";
const int GAUGE_PER_PAGE = 5;            // rows of readings on a phone screen that also shows the 24 squares
const int BUTTON_PER_PAGE = 4;           // and with a button or a search box as well
const int GROUPS_PER_PAGE = 6;           // Mintyserver's groups, in lower rows: seven fit when there is no Previous and Next
const int SEARCH_FROM = 12;              // a group with more readings than this gets a search box
// The board's own feeds, in the order they are listed
const int BI_N = 5;
enum { BI_WEATHER, BI_NEWS, BI_FOOT, BI_COUNT, BI_SPOT };
const char* const BI_NAME[BI_N]  = {"Weather", "News", "Football", "Countdown", "Spotify Now Playing"};
const char* const BI_ICON[BI_N]  = {IC_SUN, IC_NEWS, IC_BALL, IC_CAL, IC_MUSIC};
bool* featPtr(int i) { bool* f[BI_N] = {&featWeather, &featNews, &featFootball, &featCountdown, &featSpotify}; return f[i]; }
// "" when the feed is fully set up, otherwise the few words shown beside its grey OFF
String biNeeds(int i) {
  switch (i) {
    case BI_WEATHER: if (!wxLat.length() || !wxLon.length()) return "Needs a place"; break;
    case BI_NEWS: if (!newsUrl.startsWith("http://") && !newsUrl.startsWith("https://")) return "Needs a feed address"; break;
    case BI_FOOT: if (!fbKey.length()) return "Needs a football-data.org key"; break;
    case BI_COUNT: if (countdownDays() < 0) return "Needs a date"; break;
    case BI_SPOT: if (!spotSignedIn()) return spotRanOut() ? "Sign in again" : "Needs signing in"; break;
  }
  return "";
}
// 0 off, 1 on, 2 grey OFF (needs setting up)
int biState(int i) { return biNeeds(i).length() ? 2 : *featPtr(i) ? 1 : 0; }
// The status line of a built-in feed; bad = shown in red
String biStatus(int i, bool& bad) {
  bad = false;
  String need = biNeeds(i);
  if (need.length()) { bad = i == BI_SPOT && spotRanOut(); return need; }
  if (i == BI_SPOT) {
    if (spotSoon()) { bad = true; return "Sign in again by " + spotDay(spotEnds()); }
    if (featSpotify && spotError.length()) { bad = true; return spotError; }
    return featSpotify ? "Button on Home" : "No button on Home";
  }
  const String* err[3] = {&errWx, &errNews, &errFoot};
  if (i < 3 && *featPtr(i)) {
    bool failing = err[i]->length() && !err[i]->startsWith("ok");
    if (failing) {
      bad = i == BI_WEATHER ? !wx.ok : i == BI_NEWS ? !headlines.size() : !fbAt;
      String e = *err[i]; int code = e.indexOf(" ("); if (code > 0) e = e.substring(0, code);      // the number is for the status report
      if (e.startsWith("HTTP") || e == "unexpected reply") return "Not working at the moment";
      e.setCharAt(0, toupper(e[0])); return e;
    }
  }
  switch (i) {
    case BI_WEATHER: return wxPlace.length() ? wxPlace : wxLat + ", " + wxLon;
    case BI_NEWS: { String h = newsUrl.substring(newsUrl.indexOf("//") + 2); int e = h.indexOf('/'); return newsUrl.indexOf("bbc") >= 0 ? String("BBC News") : e > 0 ? h.substring(0, e) : h; }
    case BI_FOOT: return featFootball ? "Button on Home" : "No button on Home";
    default: return cdName + " · " + cdDate;
  }
}
String feedsHead(const String& title, const char* backHref = nullptr, const String& backName = "", const String& msg = "") {
  String h = pageHead(title.c_str(), "/", true, "", true);
  if (backHref) h += String("<a class=back href=\"") + backHref + "\">&lsaquo; " + backName + "</a>";
  h += "<div class=title>" + title + "</div>";
  if (msg.length()) h += "<div class='banner warn'>" + esc(msg) + "</div>";
  return h;
}
String navRow(const char* icon, const String& name, const String& st, const String& href, const char* cls = "", bool grey = false) {
  return String("<a class='srow") + (grey ? " grey" : "") + "' href=\"" + href + "\"><span class=ic>" + svgIcon(icon) + "</span><span class=tx><b>" + name + "</b><span class='" + cls + "'>" + st +
         "</span></span><span class=go>&rsaquo;</span></a>";
}
String onOff(int state, const String& key, const String& back) {
  if (state >= 2) return String("<button class='oo na' disabled>") + (state == 1 ? "ON" : "OFF") + "</button>";
  return "<form method=post action=/feeds/toggle><input type=hidden name=k value=\"" + esc(key) + "\"><input type=hidden name=back value=\"" + esc(back) +
         "\"><button class='oo " + String(state ? "on'>ON" : "off'>OFF") + "</button></form>";
}
// name and st are already safe to put in a page. bin = Home Assistant's readings can be taken off the list
String feedRow(const char* icon, const String& name, const String& st, const String& cog, int state, const String& key, const String& back,
               const char* cls = "", bool bin = false) {
  String h = "<div class=srow>";
  if (icon) h += "<span class=ic>" + svgIcon(icon) + "</span>";
  h += "<span class=tx><b>" + name + "</b><span class='" + cls + "'>" + st + "</span></span>";
  if (cog.length()) h += "<a class=cogb href=\"" + cog + "\" title=Settings>" + svgIcon(IC_COG) + "</a>";
  h += onOff(state, key, back);
  if (bin) h += "<form method=post action=/feeds/remove><input type=hidden name=k value=\"" + esc(key) + "\"><input type=hidden name=back value=\"" + esc(back) +
                "\"><button class='cogb binb' title=Remove aria-label='Remove'>" + svgIcon(IC_BIN) + "</button></form>";
  return h + "</div>";
}
// The round "i": everything that explains is hidden until it is pressed
String infoI(const String& html) { return "<details class=inf><summary aria-label='More information'>i</summary><div>" + html + "</div></details>"; }
String fField(const String& label, const char* name, const String& value, const char* typ = "text", const char* extra = "") {
  return "<label><span>" + label + "</span><input type=" + typ + " name=" + name + " value=\"" + esc(value) + "\" " + extra + "></label>";
}
// A saved password or key shows as five asterisks, with a tick box to clear it
String fKey(const String& label, const char* name, bool isSet, const String& about = "") {
  String h = "<label><span>" + label;
  if (isSet) h += String(" &nbsp;<label class=clr><input type=checkbox name=") + name + "__clear value=1> clear</label>";
  return h + (about.length() ? infoI(about) : String("")) + "</span><input type=password name=" + name + " autocomplete=new-password placeholder='" + (isSet ? "*****" : "") + "'></label>";
}
String urlEncode(const String& v) {
  static const char* HEX_DIGITS = "0123456789ABCDEF"; String o;
  for (size_t i = 0; i < v.length(); i++) {
    unsigned char c = (unsigned char)v[i];
    if (isalnum(c) || c == '-' || c == '_' || c == '.') o += (char)c;
    else { o += '%'; o += HEX_DIGITS[c >> 4]; o += HEX_DIGITS[c & 15]; }
  }
  return o;
}
String sendButton(const char* label = "Save") { return String("<div class=actbar><button class='send") + (strcmp(label, "Save") ? "" : " sv") + "'>" + label + "</button></div>"; }
String feedsFoot() { return pageFoot(); }

// ---- /feeds ----
String whoSends(char src) { return src == 'h' ? "Home Assistant" : "Mintyserver"; }
const char* const NOT_LISTED = "Not in Display order";
String undoBar(char kind);
String sourceStatus(char src, const char*& cls) {
  int on = 0, all = 0; for (auto& p : feedPieces) if (p.src == src) { all++; if (feedIsOn(p)) on++; }
  if (src == 'h') { all = 0; for (int n : haCount) all += n; }
  String t = all ? String(on) + " of " + String(all) + " on" : String("No readings yet");       // readings, not groups (2.5.0)
  if (on && !orderHas(src)) t += String(" &middot; ") + NOT_LISTED;
  cls = "st-bad";
  if (src == 'h') {
    if (!useHa) return "Switched off";
    if (!haReady()) return "Not linked yet";
    if (haError.length()) return "Not connected";
    cls = haConnected ? "st-ok" : ""; return (haConnected ? "Linked &middot; " : "") + t;
  }
  if (!mqtt.connected()) return mqHost.length() ? "Not connected" : "No broker address yet";
  if (feedServer == 0) return "Mintyserver offline &middot; " + t;
  cls = feedServer == 1 ? "st-ok" : ""; return (feedServer == 1 ? "Mintyserver online &middot; " : "") + t;
}
void handleFeeds() {
  if (!adminOk()) return;
  int on = 0; for (int i = 0; i < BI_N; i++) if (biState(i) == 1) on++;
  const char* cls = "";
  String h = feedsHead("Feeds", "/", "Home") + "<div class=stack>";
  h += navRow(IC_GRID, "Built-in feeds", String(on) + " of " + String(BI_N) + " switched on", "/feeds/builtin");
  if (featFeed) { String st = sourceStatus('m', cls); h += navRow(IC_SERVER, "Mintyserver feeds", st, "/feeds/source?src=m", cls); }
  String st = sourceStatus('h', cls); h += navRow(IC_HAHOME, "Home Assistant feeds", st, "/feeds/source?src=h", cls, !useHa);
  server.send(200, "text/html", h + "</div>" + feedsFoot());
}
// ---- built-in feeds ----
bool builtinUsed() { return featWeather || featNews || featCountdown; }      // football has its own button instead
void handleFeedsBuiltin() {
  if (!adminOk()) return;
  const String here = "/feeds/builtin";
  String h = feedsHead("Built-in feeds", "/feeds", "Feeds") + "<style>.srow .tx b{white-space:normal}</style><div class=stack>";
  for (int i = 0; i < BI_N; i++) {
    bool bad; String st = biStatus(i, bad);
    if (!bad && i != BI_FOOT && i != BI_SPOT && *featPtr(i) && !orderHas('b')) { st = NOT_LISTED; bad = true; }      // it is on, and the panel still never shows it
    h += feedRow(BI_ICON[i], BI_NAME[i], esc(st), "/feeds/set?f=" + String(i), biState(i), "b:" + String(i), here, bad ? "st-bad" : "");
  }
  server.send(200, "text/html", h + "</div>" + feedsFoot());
}
String findBox(const String& q) {
  return "<form method=get action=/feeds/set class=find><input type=hidden name=f value=0><input type=search name=town value=\"" + esc(q) + "\" placeholder='Town or postcode' required><button class=alt>Find</button></form>";
}
void sendPlaces(const String& q) {          // the places called that: a tap on one fills in the weather's place
  std::vector<Place> found; int code = findPlaces(q, found);
  String h = feedsHead("Weather place", "/feeds/set?f=0", "Weather") + findBox(q);
  if (found.empty()) h += String("<div class=note>") + (code == 200 ? "Nothing found. Check the spelling." : "No connection") + "</div>";
  else {
    h += "<div class=stack>";
    for (auto& p : found)
      h += "<form method=post action='/feeds/set?f=0'><input type=hidden name=wxPlace value=\"" + esc(panelPlace(p.name)) + "\"><input type=hidden name=wxLat value=\"" + p.lat + "\"><input type=hidden name=wxLon value=\"" + p.lon +
           "\"><button class='srow rowbtn'><span class=tx><b>" + esc(p.name) + "</b><span>" + esc(p.about) + "</span></span><span class=go>&rsaquo;</span></button></form>";
    h += "</div>";
    if (found.size() > 4) h += "<div class=note>Not there? Add the country, such as Newport, Wales.</div>";
  }
  server.send(200, "text/html", h + feedsFoot());
}
// ---- 2.22.0: the text colours of the mini clock and the feeds ----
// The panel's picture on their pages, k: mini, news, countdown or spotify. With the choices of the page before they are saved (colDrop).
String panelPic1(const char* k) {
  String u = String("/feeds/preview.bmp?k=") + k;
  return "<div class='mled pv' style='aspect-ratio:128/32'><img src='" + u + "' data-u='" + u + "' alt='What the panel shows'></div>";
}
// The mini clock's picture. Adaptive has two, with both of its sizes, and says which is which; they appear when it is chosen
String miniPics() {
  return String(F("<style>.duo .cap{margin:0 0 3px;line-height:1.2}.duo .pv{margin-bottom:8px}.sheet .duo .mled{margin:0 0 6px;max-height:11vh;max-height:11dvh}@media(max-height:720px){.duo>div{display:flex;align-items:center;gap:10px;margin:0 0 4px}.duo .cap{flex:0 0 58px;font-size:12px;margin:0}.duo .pv,.sheet .duo .mled{flex:1;margin:0}}@media(max-height:620px){.duo .pv,.sheet .duo .mled{flex:0 1 180px;margin:0 auto}.f:has([name=size])>label{display:flex;align-items:center;gap:10px}.f:has([name=size])>label>span{flex:0 0 92px;margin:0}.f:has([name=size])>label>:last-child{flex:1;min-width:0}}body:not(:has([name=size] [value=\"2\"]:checked)) .duo .ad{display:none}</style><div class=duo><div><p class='cap ad'>Short top line</p>")) +
    panelPic1("mini") + "</div><div class=ad><p class=cap>Long top line</p>" + panelPic1("mini&amp;line=long") + "</div></div>";
}
void sendLevelsBmp(const uint8_t* levels);
void miniSize(const String& v) { clockAdapt = v == "2"; clockLarge = clockAdapt || v == "1"; }      // 0 Regular, 1 Large, 2 Adaptive
void handleFeedPreview() {
  if (!adminOk()) return;
  String k = server.arg("k"); uint8_t* buf = canvas.getBuffer();
  std::vector<uint8_t> levels(W * H, 0), was(buf, buf + W * H);            // the canvas may hold half of what comes next on the panel
  auto col = [&](int now) { return colRead(server.arg("c"), WM_COL_KEY, WM_COLS, now); };
  bool scroll = playScroll;
  shot = levels.data(); cornerOff();
  if (k == "spotify") {
    Spot& s = spot[3]; s.track = "MIDNIGHT DRIVE"; s.artist = "NEON HARBOUR"; s.playing = false; s.pos = 98; s.len = 222;
    s.playing = true; s.pts = 0; s.pat = millis();
    paintPlaying(3, server.arg("v") == "b", col(spotCol));
  } else if (k == "news") paintNews(headlines.size() ? headlines[newsIdx % headlines.size()] : String("HEADLINES GO HERE"), 0, col(newsCol));
  else {
    String name = cdName, date = cdDate; int c = cdCol, m = miniCol; bool large = clockLarge, adapt = clockAdapt;
    if (k == "mini") {
      miniCol = col(m); if (server.hasArg("size")) miniSize(server.arg("size"));
      if (clockAdapt) {                      // a line that fits beside the large clock, and one that doesn't
        cdName = server.arg("line") == "long" ? "GRANDMAS BIRTHDAY" : "BIRTHDAY";
        time_t n = time(nullptr) + 45 * 86400; struct tm t; localtime_r(&n, &t); char b[12]; strftime(b, sizeof(b), "%Y-%m-%d", &t); cdDate = b;
      }
      cornerPrepare(true, infoTopFits(IP_COUNTDOWN));
    } else {
      cdCol = col(c); if (server.hasArg("cdName")) cdName = server.arg("cdName"); if (server.hasArg("cdDate")) cdDate = server.arg("cdDate");
    }
    drawCountdown();
    cdName = name; cdDate = date; cdCol = c; miniCol = m; clockLarge = large; clockAdapt = adapt;
  }
  shot = nullptr; cornerOff(); playScroll = scroll;
  std::copy(was.begin(), was.end(), buf);
  sendLevelsBmp(levels.data());
}
// The drop-down of colours. also: the other boxes that change the picture, as a list for the script
String colDrop(const char* field, const char* label, int c, const char* also) {
  return String("<label><span>") + label + "</span>" + colSelect(field, "cb", "cm", c, WM_COLS, WM_COL_KEY, WM_COL_NAME, WM_COL_HEX, "cmenu up") +
    "</label><script>(function(){var cb=document.getElementById('cb'),cm=document.getElementById('cm'),wc=cb.previousElementSibling,e=wc.form.elements,also=[" + also + "],t;" +
    F("function draw(){var q='&c='+encodeURIComponent(wc.value);also.forEach(function(n){q+='&'+n+'='+encodeURIComponent(e[n].value)});"
      "[].forEach.call(document.querySelectorAll('.pv img'),function(i){i.src=i.dataset.u+q})}"
      "also.forEach(function(n){e[n].oninput=function(){clearTimeout(t);t=setTimeout(draw,250)}});cb.onclick=function(){cm.hidden=!cm.hidden};"
      "[].forEach.call(cm.children,function(o){o.onclick=function(){wc.value=o.dataset.v;"
      "cb.children[0].style.background=o.dataset.c;cb.children[1].textContent=o.textContent;cm.hidden=true;draw()}})})()</script>");
}
void sendFeedSet(int i, const String& msg) {
  String h = feedsHead(BI_NAME[i], "/feeds/builtin", "Built-in feeds", msg) + (i == BI_NEWS ? panelPic1("news") : i == BI_COUNT ? panelPic1("countdown") : String("")) + (i == BI_WEATHER ? findBox("") : String(""));
  h += "<form method=post action=\"/feeds/set?f=" + String(i) + "\" class=f>";
  switch (i) {
    case BI_WEATHER: h += fField("Location displayed on panel", "wxPlace", wxPlace, "text", "maxlength=12") +          // the position is not shown (2.16.0): Find fills it in, and Save leaves it alone
                 "<style>.wxc{text-align:center;font-size:13px;color:var(--dim);margin:14px 0 0}</style><p class=wxc>Weather data from <a href=https://open-meteo.com/>Open-Meteo.com</a> (<a href=https://creativecommons.org/licenses/by/4.0/>licence</a>)</p>"; break;      // Open-Meteo asks for this wherever its data is used
    case BI_NEWS: h += fField("Feed address" + infoI("Any RSS feed. The board starts with BBC News."), "newsUrl", newsUrl, "url") + colDrop("newsCol", "Text colour", newsCol, ""); break;
    case BI_FOOT: h += fKey("football-data.org key", "fbKey", fbKey.length() > 0, "Free from football-data.org. Scores may be late, and red cards need a paid plan."); break;
    default: h += fField("Counting down to", "cdName", cdName, "text", "maxlength=16") + "<div class=two>" + fField("Date", "cdDate", cdDate, "date") + colDrop("cdCol", "Text colour", cdCol, "'cdName','cdDate'") + "</div>"; break;
  }
  server.send(200, "text/html", h + sendButton() + "</form>" + feedsFoot());
}
// ---- Spotify, asked directly (2.19.0) ----
void feedsChanged(); bool sessionOk();
// The page behind the cog. Before the sign-in it has the steps, after it the switch. An owner whose Spotify comes from Mintyserver
// or Home Assistant needs no sign-in: the switch, and a button to the steps (setup=1).
void sendSpotify(const String& msg, const String& typed) {
  char from = server.arg("from") == "m" ? 'm' : server.arg("from") == "h" ? 'h' : 0;
  bool in = spotSignedIn(), out = spotRanOut(), asked = server.arg("setup") == "1" || server.method() == HTTP_POST;
  const char* sender = featFeed && spot[0].have ? "Mintyserver" : haReady() && haMusic.length() ? "Home Assistant" : "";
  bool sent = *sender && !in && !out && !asked, sw = in || out || sent;
  String here = "/feeds/set?f=4"; if (from) here += String("&from=") + from;
  String h = from ? feedsHead("Spotify Now Playing", from == 'm' ? "/feeds/source?src=m" : "/feeds/source?src=h", from == 'm' ? "Mintyserver feeds" : "Home Assistant feeds", msg)
                  : feedsHead("Spotify Now Playing", "/feeds/builtin", "Built-in feeds", msg);
  // with the switch there is a picture for each way it can stand, and the style shows the one that fits the moment it is pressed
  h += F("<style>.pv .ex{width:100%}body:has(#ob .on) .ex:not(.b),body:has(#ob .off) .ex.b{display:none}</style><div class='mled pv' style='aspect-ratio:4/1'><img class='ex b' src='/feeds/preview.bmp?k=spotify&amp;v=b' data-u='/feeds/preview.bmp?k=spotify&amp;v=b' alt='The panel showing a song'>");
  if (sw) h += F("<img class=ex src='/feeds/preview.bmp?k=spotify' data-u='/feeds/preview.bmp?k=spotify' alt='The panel showing a song'>");
  h += "</div>";
  if (in) {
    bool err = featSpotify && spotError.length();
    h += String("<p class=pillrow><span class='pill ") + (err || spotSoon() ? "bad" : "ok") + "'>" + (err ? spotError : "Signed in until " + spotDay(spotEnds())) + "</span></p>";
  } else if (out) h += F("<p class=pillrow><span class='pill bad'>Spotify needs a sign-in every six months</span></p>");
  else if (sent) h += String("<p class=pillrow><span class='pill ok'>") + sender + " sends what is playing</span></p>";
  if (sw) h += "<div class=stack><div class=drow id=ob><b>Time bar</b>" + onOff(spotBar ? 1 : 0, "o:bar", here) + "</div></div>";
  bool fields = !in && !out && !sent;     // an owner whose six months are over has done all this: only the sign-in again
  if (in || sent)                           // one button at the bottom: Save, or the sign-in where nothing can play without it
    h += "<form method=post action='" + esc(here) + "' class='f songf'><input type=hidden name=a value=colour>" + colDrop("spotCol", "Text colour", spotCol, "") + sendButton() + "</form>";
  if (fields || out) {
    h += "<form method=post action='" + esc(here) + "' class=f data-whole>";
    if (fields) {
      h += F("<style>#how{font-size:13px;line-height:1.45;color:var(--dim);margin:0 0 14px}#cp{margin:0}@media(max-height:700px){.f label{display:flex;align-items:center;gap:10px}.f label>span{flex:0 0 58px;margin:0}.f label>:last-child{flex:1;min-width:0}}@media(max-height:620px){#how{font-size:12.5px;line-height:1.27;margin:0 0 4px}.f label{margin:4px 0}}@media(max-height:620px) and (max-width:350px){#how{font-size:11.5px;line-height:1.25}}</style>"   // a short phone: smaller, and the boxes beside their names, so that no step is behind the button
             "<div id=how><b>How to set up Spotify Now Playing</b><br>You need Spotify Premium. You only do this once.<br>1. Press <b>Copy</b> below.<br>2. Open <a href=https://developer.spotify.com/dashboard target=_blank rel=noopener>developer.spotify.com/dashboard</a> and log in.<br>"
             "3. Press <b>Create app</b>. Any name and description will do.<br>4. Paste into <b>Redirect URI</b>, tick <b>Web API</b> and save.<br>"
             "5. Copy the app's <b>Client ID</b> and paste it in the box below.<br>6. Press <b>Sign in to Spotify</b>.</div>");
      h += F("<label><span>Redirect URI</span><div style='display:flex;gap:8px'><input id=ru readonly value='" SPOT_RETURN "' style='flex:1;min-width:0'><button type=button class=alt id=cp style='flex:none'>Copy</button></div></label>");
      h += fField("Client ID", "spotId", typed.length() ? typed.substring(0, 80) : spotTryId.length() ? spotTryId : spotId, "text", "autocapitalize=off autocorrect=off autocomplete=off spellcheck=false maxlength=80");
    }
    h += sendButton(out ? "Sign in again" : "Sign in to Spotify") + "</form>";
  }
  if (in || out) h += "<div class=side>";
  if (in && spotSoon()) h += "<form method=post action='" + esc(here) + "' data-whole><button class=lineb>Sign in again</button></form>";
  if (in || out)
    h += String(F("<button type=button class=lineb id=dx>Disconnect Spotify</button></div><div class=shade id=ds hidden></div><div class='sheet ask' id=dq hidden><div class=title>Disconnect Spotify?</div>"
           "<p>The board forgets your sign-in and your Client ID.</p><p>To connect a different account, first log out of the old one at <a href=https://www.spotify.com target=_blank rel=noopener>spotify.com</a>.</p>"
           "<form method=post action='")) + esc(here) + F("'><input type=hidden name=a value=out><button class=send>Disconnect</button></form><button type=button class=wide id=dn>Cancel</button></div>"
           "<script>(function(){function E(i){return document.getElementById(i)}function s(h){E('ds').hidden=E('dq').hidden=h}E('dx').onclick=function(){s(false)};E('dn').onclick=E('ds').onclick=function(){s(true)}})()</script>");
  else if (sent) h += "<div class=side><a class=lineb href='" + esc(here) + "&amp;setup=1'>Set up Spotify sign-in</a></div>";
  if (fields) h += F("<script>document.getElementById('cp').onclick=function(){var r=document.getElementById('ru'),b=this;r.focus();r.select();r.setSelectionRange(0,999);"
              "var ok=false;try{ok=document.execCommand('copy')}catch(x){}b.textContent=ok?'Copied':'Copy';setTimeout(function(){b.textContent='Copy'},2000)}</script>");
  server.send(200, "text/html", h + feedsFoot());
}
void spotifySave() {
  String f = server.arg("from"), back = "/feeds/set?f=4"; if (f == "m" || f == "h") back += "&from=" + f;
  if (server.arg("a") == "colour") { spotCol = colRead(server.arg("spotCol"), WM_COL_KEY, WM_COLS, spotCol); feedsChanged(); redirectTo(back.c_str()); return; }
  if (server.arg("a") == "out") {
    // as it was before it was set up: off, and nothing of the account or of the owner's Spotify app is left on the board
    spotEnd(); spotAt = 0; spotId = ""; spotTryId = ""; spotTryState = ""; featSpotify = false; logEvent("Spotify: disconnected");
    feedsChanged(); redirectTo((back + "&setup=1").c_str()); return;
  }
  String to, msg = spotBegin(server.arg("spotId"), server.hostHeader(), to);
  if (msg.length()) sendSpotify(msg, server.arg("spotId")); else redirectTo(to.c_str());
}
// Back from Spotify, by way of the page on the update website. Anyone may open this address: it does nothing without the random
// "state" of a sign-in started on this board. The browser that comes back may not be the one that is signed in here (a board on an
// iPhone's Home Screen opens Spotify in Safari), so it gets a page that needs no board password.
void handleSpotifyBack() {
  if (installing) { server.send(503, "text/plain", "The board is installing an update. Try again in a minute."); return; }
  String msg = spotFinish(server.arg("code").substring(0, 2000), server.arg("state").substring(0, 300), server.arg("error").substring(0, 60));
  if (!msg.length() && sessionOk()) { redirectTo("/feeds/builtin"); return; }                  // where its ON/OFF button is
  server.send(200, "text/html", pageHead("Spotify Now Playing", "", false) + "<p>" + (msg.length() ? esc(msg) + "." : String("You are signed in. Now switch Spotify on under Built-in feeds.")) +
              "</p><p><a href='" + (msg.length() ? "/feeds/set?f=4" : "/feeds/builtin") + "'>Back to " PRODUCT_NAME "</a></p>" + pageFoot(false));
}
int feedSetIndex() { String f = server.arg("f"); int i = f.length() == 1 ? f[0] - '0' : -1; return i >= 0 && i < BI_N ? i : -1; }
void handleFeedSetPage() {
  if (!adminOk()) return;
  int i = feedSetIndex();
  if (i < 0) { redirectTo("/feeds/builtin"); return; }
  String town = server.arg("town").substring(0, 60); town.trim();
  if (i == BI_WEATHER && town.length()) { sendPlaces(town); return; }
  if (i == BI_SPOT) { sendSpotify("", ""); return; }
  sendFeedSet(i, "");
}
void feedsChanged() {
  saveFeatures(); if (!footOn()) { goals.clear(); goalOn = footShow = false; }
  if (infoPage >= 0 && !infoAvailable(infoPage)) endInfo();
  if (!player.active && !testActive) showCurrent();
}
void askSoon(int i) {          // that source again, as soon as its limits allow
  if (i == BI_WEATHER) nextWx = millis(); else if (i == BI_NEWS) nextNews = millis();
  else if (i == BI_FOOT) { fbNext = 0; fbWide = ""; }
}
void handleFeedSetSave() {
  if (!adminOk()) return;
  int i = feedSetIndex();
  if (i < 0) { redirectTo("/feeds/builtin"); return; }
  if (i == BI_SPOT) { spotifySave(); return; }
  auto s = [&](const char* n, String& dst) { if (server.hasArg(n)) { dst = server.arg(n); dst.trim(); } };
  switch (i) {
    case BI_WEATHER: s("wxLat", wxLat); s("wxLon", wxLon); s("wxPlace", wxPlace); wxPlace.toUpperCase(); break;
    case BI_NEWS: s("newsUrl", newsUrl); newsCol = colRead(server.arg("newsCol"), WM_COL_KEY, WM_COLS, newsCol); break;
    case BI_FOOT: readSecret("fbKey", fbKey); break;
    default: s("cdName", cdName); s("cdDate", cdDate); cdName.toUpperCase(); cdCol = colRead(server.arg("cdCol"), WM_COL_KEY, WM_COLS, cdCol); break;
  }
  askSoon(i);
  if (biNeeds(i).length()) *featPtr(i) = false;          // no longer fully set up: back to a grey OFF
  feedsChanged();
  redirectTo(("/feeds/set?f=" + String(i)).c_str());
}
// Previous, "Page 2 of 5", Next: the last row of every list that runs over pages. base ends in ? or &
String pager(const String& base, int p, int last) {
  auto go = [&](int to, const char* name) {
    return to >= 0 && to <= last ? "<a class='btn alt' href=\"" + base + "p=" + String(to) + "\">" + name + "</a>" : String("<span class='btn none'>") + name + "</span>"; };
  return "<div class=pager>" + go(p - 1, "Previous") + "<small>Page " + String(p + 1) + " of " + String(last + 1) + "</small>" + go(p + 1, "Next") + "</div>";
}
// What is on comes first, worked out when the list is opened: pressing a button, turning a page or Undo
// (keep=1) never moves a row. ids and on belong to the rows, one each.
String openedList; std::vector<String> openedOrder;
void onFirst(const String& base, std::vector<String>& rows, const std::vector<String>& ids, const std::vector<bool>& on) {
  bool keep = server.hasArg("keep") && openedList == base;
  std::vector<std::pair<int, int>> at;
  for (size_t i = 0; i < rows.size(); i++)
    at.push_back({keep ? (int)(std::find(openedOrder.begin(), openedOrder.end(), ids[i]) - openedOrder.begin()) : on[i] ? 0 : 1, (int)i});
  std::sort(at.begin(), at.end());
  std::vector<String> out; for (auto& a : at) out.push_back(std::move(rows[a.second]));
  rows.swap(out);
  if (!keep) { openedList = base; openedOrder.clear(); for (auto& a : at) openedOrder.push_back(ids[a.second]); }
}
// Rows that would run off the screen are split over pages. A short last page is filled up with empty
// rows, so that Previous and Next stay where they are.
String feedsPaged(const std::vector<String>& rows, const String& base, int per) {
  int n = rows.size(), p = max(0, (int)server.arg("p").toInt());
  String h;
  if (n <= per + 1) { for (auto& r : rows) h += r; return h; }
  int last = (n - 1) / per;
  p = min(p, last);
  for (int i = p * per; i < (p + 1) * per; i++) h += i < n ? rows[i] : String("<div class='srow pad'></div>");
  return h + pager(base + "&", p, last);
}
// Two rows of twelve squares: one fills for each reading switched on
int feedPickedIn(const String& group);
String feedsGauge(char src, bool up = false) {
  int n = feedShownCount(); bool full = n >= FEED_SHOWN_MAX;
  String h = String("<div class='gauge") + (up ? " up" : "") + "'>";
  if (server.hasArg("full")) h += F("<style>.srow{min-height:50px;padding:2px 0}</style><div class=fullmsg>No more space. Switch off one or more readings before trying to add more.</div>");
  h += "<div class=gcap>" + (src == 'h' && haError.length() ? "<span class=st-bad>" + esc(haError) + "</span>" : server.hasArg("pick") && !feedPickedIn(String(src) + ":" + server.arg("g")) ? String("<b>Choose at least one reading</b>") : "<b>" + String(n) + " of " + String(FEED_SHOWN_MAX) + "</b> readings chosen") + "</div><div class=gsq>";
  for (int i = 0; i < FEED_SHOWN_MAX; i++) h += i < n ? (full ? "<i class='f full'></i>" : "<i class=f></i>") : "<i></i>";
  return h + "</div></div>";
}
String pageArg() { return String(max(0, (int)server.arg("p").toInt())); }
char srcArg() { return server.arg("src") == "h" ? 'h' : 'm'; }
// ---- readings from Mintyserver and Home Assistant ----
String haSwitch(const String& back) {
  const char* cls = "st-bad"; String st;
  if (useHa) { if (!haReady()) st = "Not linked yet"; else if (haError.length()) st = "Not connected"; else { st = "Linked"; cls = "st-ok"; } }
  return "<div class=stack>" + feedRow(IC_HAHOME, "Use Home Assistant", st, "", useHa ? 1 : 0, "ha", back, cls) + "</div>";
}
// Home Assistant feeds until it is linked: the switch, then the address and the token. A token is shown
// only once by Home Assistant, so one that did not work stays in its box.
void sendHaLink(const String& url, const String& token, const String& msg) {
  String h = feedsHead("Home Assistant feeds", "/feeds", "Feeds", msg) + haSwitch("/feeds/source?src=h");
  if (useHa) h += "<form method=post action=\"/feeds/source?src=h\" class=f>" + fField("Home Assistant address", "haUrl", url, "text", "autocapitalize=off autocorrect=off") +
      fField("Access token" + infoI("<b>How to get an access token</b><br>1. Open Home Assistant and click your name, bottom left.<br>2. Open the Security tab.<br>"
             "3. Under Long-lived access tokens press Create token and call it " PRODUCT_NAME ".<br>4. Copy the whole token and paste it here."), "haToken", token, "password", "autocomplete=off") +
      sendButton("Link") + "</form>";
  server.send(200, "text/html", h + feedsFoot());
}
void handleHaLink() {
  if (!adminOk()) return;
  if (useHa && !haReady()) {
    String url = server.arg("haUrl"), token = server.arg("haToken"); url.trim(); token.trim();
    String msg = haLink(url, token);
    if (msg.length()) { sendHaLink(url, token, msg); return; }
    feedsChanged();
  }
  redirectTo("/feeds/source?src=h");
}
const char* haIcon(int kind) {
  static const char* const I[HA_KINDS] = {IC_TEMP, IC_BOLT, IC_BATT, IC_SUN, IC_TEMP, IC_DOOR, IC_PULSE, IC_DROP, IC_MOON, IC_PERSON, IC_MUSIC, IC_BULB, IC_DOT};
  return I[kind];
}
int haKindOf(const String& key) { for (int k = 0; k < HA_KINDS; k++) if (key == HA_KIND[k][0]) return k; return -1; }
int feedPickedIn(const String& group) { int n = 0; for (auto& p : feedPieces) if (feedGroupKey(p) == group && feedPicked(p)) n++; return n; }
void handleFeedsSource() {
  if (!adminOk()) return;
  char src = srcArg();
  if (src == 'h') {
    if (!haReady()) { sendHaLink(haUrl.length() ? haUrl : String(HA_DEFAULT_URL), "", ""); return; }
    if (!haListed && !haError.length() && wifiUp()) haList(); else if (millis() - haListAt > 600000UL) haWant = true;
  } else if (!featFeed) { redirectTo("/feeds"); return; }
  String base = String("/feeds/source?src=") + src;
  std::vector<String> rows;
  auto add = [&](const char* icon, const String& name, const String& g, int shown, int all) {
    bool on = !feedListHas(feedGroupsOff, g) && (shown || src == 'm');
    rows.push_back(feedRow(icon, name, String(shown) + " of " + String(all) + (src == 'h' ? " shown" : all == 1 ? " reading shown" : " readings shown"),
                           "/feeds/readings?src=" + String(src) + "&g=" + urlEncode(g.substring(2)), on ? 1 : 0, "g:" + g, base + "&p=" + pageArg(), "", src == 'h'));
  };
  if (src == 'h' ? haMusic.length() > 0 : spot[0].have) {        // not a reading: it decides whether Home has the Spotify button
    bool on = src == 'h' ? spotH : spotM;
    rows.push_back(feedRow(IC_MUSIC, "Spotify Now Playing", on ? "Button on Home" : "No button on Home", String("/feeds/set?f=4&from=") + src, on ? 1 : 0, String("s:") + src, base + "&p=" + pageArg()));
  }
  if (src == 'h') { for (int k = 0; k < HA_KINDS; k++) if (haCount[k]) { String g = String("h:") + HA_KIND[k][0]; add(haIcon(k), HA_KIND[k][1], g, feedPickedIn(g), haCount[k]); } }
  else {
    std::vector<String> groups;
    for (auto& p : feedPieces) if (p.src == 'm' && std::find(groups.begin(), groups.end(), feedGroupKey(p)) == groups.end()) groups.push_back(feedGroupKey(p));
    for (auto& g : groups) { int all = 0; for (auto& p : feedPieces) if (feedGroupKey(p) == g) all++; add(IC_DOT, esc(feedGroupName(g)), g, feedPickedIn(g), all); }
  }
  String h = feedsHead(whoSends(src) + " feeds", "/feeds", "Feeds");
  bool tight = src == 'm' && rows.size() > 5;
  h += rows.size() ? String("<div class='stack") + (tight ? " tight" : "") + "'>" + feedsPaged(rows, base, tight ? GROUPS_PER_PAGE : BUTTON_PER_PAGE) + "</div>" : "<p class=note>No readings have arrived from " + whoSends(src) + " yet.</p>";
  h += feedsGauge(src, true) + "<div class=actbar><a class=lineb href=\"/feeds/connection?src=" + String(src) + "\">Connection information</a></div>";
  server.send(200, "text/html", h + undoBar('h') + feedsFoot());
}
void handleFeedsReadings() {
  if (!adminOk()) return;
  char src = srcArg();
  String gname = server.arg("g"); gname.toLowerCase();
  String g = String(src) + ":" + gname, q = server.arg("q"), parent = String("/feeds/source?src=") + src; q.trim(); q = q.substring(0, min((int)q.length(), 30));
  String base = "/feeds/readings?src=" + String(src) + "&g=" + urlEncode(gname) + (q.length() ? "&q=" + urlEncode(q) : String("")), title;
  std::vector<String> rows, ids; std::vector<bool> on; int all = 0;
  if (src == 'h') {
    int k = haKindOf(gname);
    if (k < 0 || !haReady() || (haListed && !haCount[k])) { redirectTo(parent.c_str()); return; }
    if ((haRowsKind != k || haRowsFind != q || millis() - haRowsAt > 120000UL) && wifiUp()) haList(k, q);
    title = HA_KIND[k][1]; all = haCount[k];
    if (haRowsKind == k && haRowsFind == q) for (auto& r : haRows) {
      const FeedPiece* p = nullptr; for (auto& x : feedPieces) if (x.src == 'h' && x.id == r.id) p = &x;      // one that is on has the newest value
      ids.push_back(r.id); on.push_back(feedListHas(haOn, r.id));
      rows.push_back(feedRow(nullptr, esc(r.name), esc(p ? p->text : r.text) + (p && feedStale(*p) ? " &middot; old reading" : ""), "/feeds/reading?i=" + urlEncode(r.id),
                             feedListHas(haOn, r.id) ? 1 : 0, "i:h:" + r.id, base + "&keep=1&p=" + pageArg(), "", true));
    }
  } else {
    if (!featFeed) { redirectTo("/feeds"); return; }
    String low = q; low.toLowerCase(); title = esc(feedGroupName(g));
    for (auto& p : feedPieces) {
      if (feedGroupKey(p) != g) continue;
      all++; String n = p.label; n.toLowerCase();
      if (low.length() && n.indexOf(low.c_str()) < 0) continue;
      ids.push_back(p.id); on.push_back(feedPicked(p));
      rows.push_back(feedRow(nullptr, esc(p.label), esc(p.text) + (feedStale(p) ? " &middot; old reading" : ""), "", feedPicked(p) ? 1 : 0, "i:" + feedItemKey(p), base + "&keep=1&p=" + pageArg()));
    }
    if (!all) { redirectTo(parent.c_str()); return; }
  }
  bool find = all > SEARCH_FROM;
  onFirst(base, rows, ids, on);
  String h = feedsHead(title, parent.c_str(), whoSends(src) + " feeds");
  if (find) h += "<form method=get action=/feeds/readings class=find><input type=hidden name=src value=" + String(src) + "><input type=hidden name=g value=\"" + esc(gname) + "\"><input type=search name=q value=\"" + esc(q) +
                 "\" placeholder=\"Search" + (src == 'h' && all > HA_ROWS_MAX ? " all " + String(all) : String("")) + "\" autocapitalize=off><button class=alt>Search</button></form>";
  h += "<div class=stack>" + (rows.size() ? feedsPaged(rows, base + "&keep=1", find ? BUTTON_PER_PAGE : GAUGE_PER_PAGE) : String("<div class=note>Nothing found</div>")) + "</div>";
  server.send(200, "text/html", h + feedsGauge(src) + undoBar('h') + feedsFoot());
}
// One Home Assistant reading: the name the panel shows for it
void handleFeedsReading() {
  if (!adminOk()) return;
  String id = server.arg("i"), full, text; int kind = -1;
  for (auto& p : feedPieces) if (p.src == 'h' && p.id == id) { full = p.full; text = p.text; kind = p.order; }
  if (kind < 0) for (auto& r : haRows) if (r.id == id) { full = r.name; kind = haRowsKind; }
  if (kind < 0) { redirectTo("/feeds/source?src=h"); return; }
  String back = String("/feeds/readings?src=h&g=") + HA_KIND[kind][0], own = feedClean(full.c_str(), 15);
  if (server.hasArg("name")) {
    String name = feedClean(server.arg("name").c_str(), 15);
    haSetName(id, name == own ? String("") : name);
    for (auto& p : feedPieces) if (p.src == 'h' && p.id == id) { p.label = name.length() ? name : own.length() ? own : String("READING"); p.shortName = p.label.substring(0, 4); }
    feedsChanged();
    redirectTo(("/feeds/reading?i=" + urlEncode(id)).c_str()); return;
  }
  String name = haNameFor(id);
  String h = feedsHead(esc(full), back.c_str(), HA_KIND[kind][1]) + "<form method=post action=\"/feeds/reading?i=" + urlEncode(id) + "\" class=f>" +
             fField("Name on the panel", "name", name.length() ? name : own, "text", "maxlength=15 autocapitalize=characters") + sendButton() + "</form>";
  server.send(200, "text/html", h + feedsFoot());
}
// ---- ON/OFF buttons and bins ----
String safeBack() {
  String back = server.arg("back");
  if ((!back.startsWith("/feeds") && !back.startsWith("/mintyserver")) || back.indexOf("//") >= 0 || back.indexOf('\\') >= 0 || back.indexOf('\n') >= 0 || back.indexOf('\r') >= 0) back = "/feeds";
  return back;
}
// A Home Assistant group ('g', "h:temperature") or reading ('i', "h:sensor.hall"). Returns "full" when no
// square is left, the page to go to, or "" to go back.
String haFlip(char what, const String& key) {
  if (what == 'g') {
    if (haKindOf(key.substring(2)) < 0) return "";
    bool off = feedListHas(feedGroupsOff, key);
    if (!feedPickedIn(key)) { if (off) feedListFlip(feedGroupsOff, key); return "/feeds/readings?src=h&g=" + key.substring(2) + "&pick=1"; }      // choose some first
    if (off && !feedRoomFor('g', key)) return "full";
    feedListFlip(feedGroupsOff, key);
    return "";
  }
  String id = key.substring(2);
  if (feedListHas(haOn, id)) { feedListFlip(haOn, id); feedRemove(id, 'h'); return ""; }
  const HaRow* row = nullptr; for (auto& r : haRows) if (r.id == id) row = &r;
  if (!row || haRowsKind < 0) return "";
  String group = String("h:") + HA_KIND[haRowsKind][0]; bool wasOff = feedListHas(feedGroupsOff, group);      // switching a reading on switches its group on too
  if (feedShownCount() + 1 + (wasOff ? feedPickedIn(group) : 0) > FEED_SHOWN_MAX || haListLen(haOn) >= HA_PICK_MAX) return "full";
  if (wasOff) feedListFlip(feedGroupsOff, group);
  feedListFlip(haOn, id);
  HaItem it; it.id = id; it.full = row->name; it.text = row->text; it.kind = haRowsKind; haPut(it, 0);          // its value is read next
  if (orderAdd('h')) { saveSettings(); orderChanged(); }
  return "";
}
// How an ON/OFF button on the Feeds pages shows now: 1, 0, or -1 for one that isn't known
int feedStands(const String& k) {
  if (k == "ha") return useHa;
  if (k == "mintyserver") return featFeed;
  if (k == "s:m") return spotM;
  if (k == "s:h") return spotH;
  if (k == "o:bar") return spotBar;
  if (k.startsWith("b:") && k.length() == 3 && k[2] >= '0' && k[2] < '0' + BI_N) return biState(k[2] - '0') == 1;
  if (k.startsWith("g:h:")) return !feedListHas(feedGroupsOff, k.substring(2)) && feedPickedIn(k.substring(2)) > 0;
  if (k.startsWith("i:h:")) return feedListHas(haOn, k.substring(4));
  if (k.startsWith("g:m:")) return !feedListHas(feedGroupsOff, k.substring(2, 82));
  if (k.startsWith("i:m:")) return !feedListHas(feedItemsOff, k.substring(2, 82));
  return -1;
}
// The page says how the button should stand, so a press that arrives twice changes nothing
bool already(int now) { return server.hasArg("on") && now == (server.arg("on") == "1" ? 1 : 0); }
void handleFeedsToggle() {
  if (!adminOk()) return;
  String k = server.arg("k"), back = safeBack(), full = back + (back.indexOf('?') >= 0 ? "&" : "?") + "full=1";
  if (k == "ha") back = "/feeds/source?src=h";
  if (already(feedStands(k))) { redirectTo(back.c_str()); return; }
  bool used = builtinUsed(), sent = featFeed;
  if (k == "s:m") spotM = !spotM;
  else if (k == "o:bar") spotBar = !spotBar;
  else if (k == "s:h") { spotH = !spotH; spotForget('h'); haMusicAt = millis() - 10000; }        // read at once
  else if (k.startsWith("b:") && k.length() == 3 && k[2] >= '0' && k[2] < '0' + BI_N) {
    int i = k[2] - '0';
    if (biState(i) < 2) { *featPtr(i) = !*featPtr(i); if (*featPtr(i)) askSoon(i); }
  }
  else if (k.startsWith("g:h:") || k.startsWith("i:h:")) {
    String r = haReady() ? haFlip(k[0], k.substring(2, 2 + HA_ID_MAX + 2)) : String("");
    if (r == "full") { redirectTo(full.c_str()); return; }
    if (r.length()) back = r;
  }
  else if (k.startsWith("g:m:") || k.startsWith("i:m:")) {
    String key = k.substring(2, 82); String& list = k[0] == 'g' ? feedGroupsOff : feedItemsOff;
    if (feedListHas(list, key) && !feedRoomFor(k[0], key)) { redirectTo(full.c_str()); return; }          // switching on, and the 24 squares are taken
    feedListFlip(list, key);
  }
  else if (k == "ha") { useHa = !useHa; if (!useHa) haForget(); else haRetryAt = millis(); }
  else if (k == "mintyserver") { featFeed = !featFeed; mqttReconnect = true; }
  bool step = !used && builtinUsed() && orderAdd('b');                   // the first one: what is switched on should show
  if (!sent && featFeed && orderAdd('m')) step = true;
  if (step) { saveSettings(); orderChanged(); }
  feedsChanged();
  redirectTo(back.c_str());
}
// ---- Undo (2.11.0): the last thing a bin removed can be put back. The strip shows for ten seconds; a press a little later still counts ----
void undoSet(char kind, const String& what, const String& back) { undo = Undo(); undo.kind = kind; undo.what = what; undo.back = back; undo.at = millis(); }
String undoBar(char kind) {
  long left = 10000L - (long)(millis() - undo.at);
  if (undo.kind != kind || left <= 0) return "";
  return "<div class=undo id=un><b>" + esc(undo.what) + " removed</b><form method=post action=/undo><button>Undo</button></form></div>"
         "<script>setTimeout(function(){var u=document.getElementById('un');if(u)u.remove()}," + String(left) + ")</script>";
}
void handleUndo() {
  if (!adminOk()) return;
  undoForget();
  Undo u = undo; undo = Undo();
  if (u.kind == 'w') { if (wmWaiting.size() < (size_t)WM_MAX_WAITING) putWaiting(u.msg); }
  else if (u.kind == 'h' && haReady()) {
    haGone = u.gone; haKindsGone = u.kindsGone; haCount[u.haKind] += u.count; haRowsKind = -1;       // the list is read again when it is opened
    for (auto& p : u.pieces) {
      feedRemove(p.id, 'h'); feedInsert(p);
      if (!feedListHas(haOn, p.id) && feedShownCount() < FEED_SHOWN_MAX && haListLen(haOn) < HA_PICK_MAX) feedListFlip(haOn, p.id);
    }
    feedsChanged();
  }
  redirectTo(u.kind ? u.back.c_str() : "/");
}
// The bin: a Home Assistant group or reading leaves the list until it is brought back
void handleFeedsRemove() {
  if (!adminOk()) return;
  String k = server.arg("k"), back = safeBack();
  if (k.startsWith("g:h:")) {
    int kind = haKindOf(k.substring(4));
    if (kind >= 0) {
      undoSet('h', HA_KIND[kind][1], back); undo.gone = haGone; undo.kindsGone = haKindsGone; undo.haKind = kind; undo.count = haCount[kind];
      for (auto& p : feedPieces) if (p.src == 'h' && p.order == kind && feedListHas(haOn, p.id)) undo.pieces.push_back(p);
      haListAdd(haKindsGone, HA_KIND[kind][0], 200); haCount[kind] = 0;
      for (size_t i = feedPieces.size(); i-- > 0;) if (feedPieces[i].src == 'h' && feedPieces[i].order == kind) { if (feedListHas(haOn, feedPieces[i].id)) feedListFlip(haOn, feedPieces[i].id); feedPieces.erase(feedPieces.begin() + i); }
      if (haRowsKind == kind) { haRowsKind = -1; haRows.clear(); }
    }
  } else if (k.startsWith("i:h:")) {
    String id = k.substring(4);
    for (size_t i = 0; i < haRows.size(); i++) if (haRows[i].id == id) {
      undoSet('h', haRows[i].name, back); undo.gone = haGone; undo.kindsGone = haKindsGone; undo.haKind = haRowsKind; undo.count = haCount[haRowsKind] > 0 ? 1 : 0;
      for (auto& p : feedPieces) if (p.src == 'h' && p.id == id && feedListHas(haOn, id)) undo.pieces.push_back(p);
      haListAdd(haGone, haHash(id), 1600);
      if (feedListHas(haOn, id)) feedListFlip(haOn, id);
      feedRemove(id, 'h'); haRows.erase(haRows.begin() + i); haRowsAll--;
      if (haCount[haRowsKind] > 0) haCount[haRowsKind]--;
      break;
    }
  }
  feedsChanged();
  redirectTo(back.c_str());
}
// ---- Connection information ----
void sendHaConnection(const String& url, const String& msg) {
  const String here = "/feeds/connection?src=h";
  String h = feedsHead("Connection information", "/feeds/source?src=h", "Home Assistant feeds", msg) + haSwitch(here) + "<form method=post action=\"" + here + "\" class=f>" +
             fField("Home Assistant address", "haUrl", url, "text", "autocapitalize=off autocorrect=off") + fKey("Access token", "haToken", true) + sendButton() + "</form>";
  int gone = haListLen(haGone) + haListLen(haKindsGone);
  if (gone) h += "<form method=post action=\"" + here + "\"><input type=hidden name=a value=restore><button class=lineb>Bring back removed feeds (" + String(gone) + ")</button></form>";
  server.send(200, "text/html", h + feedsFoot());
}
void handleFeedsConnectionPage() {
  if (!adminOk()) return;
  if (srcArg() == 'h') { if (haReady()) sendHaConnection(haUrl, ""); else redirectTo("/feeds/source?src=h"); return; }
  if (!featFeed) { redirectTo("/feeds"); return; }
  bool ok = mqtt.connected(); String st = ok ? "Connected to " + esc(mqHost) : String("Not connected"); int why = mqtt.state();        // PubSubClient's reason for the last failure
  if (!ok && mqHost.length()) st += why == -2 || why == -4 ? ": nothing answers at " + esc(mqHost) : why == 4 || why == 5 ? String(": broker user name or password refused") : why == -3 ? String(": the connection was lost") : String("");
  String h = feedsHead("Connection information", "/feeds/source?src=m", "Mintyserver feeds") + "<p class=pillrow><span class='pill " + (ok ? "ok" : "bad") + "'>" + st + "</span></p>"
       "<form method=post action=\"/feeds/connection?src=m\" class=f><div class=two><label style='flex:2'><span>Broker address</span><input name=mqHost value=\"" + esc(mqHost) +
       "\" autocapitalize=off autocorrect=off></label>" + fField("Port", "mqPort", String(mqPort), "number", "min=1 max=65535") + "</div><div class=two>" +
       fField("Broker user name", "mqUser", mqUser, "text", "autocapitalize=off autocomplete=off") + fKey("Broker password", "mqPass", mqPass.length() > 0) + "</div>" + sendButton() + "</form>"
       // connecting takes a moment: the line that says how the broker is doing keeps itself up to date
       "<script>setInterval(function(){fetch(location.href,{cache:'no-store'}).then(function(r){return r.text()}).then(function(t){var n=new DOMParser().parseFromString(t,'text/html').querySelector('.pillrow'),o=document.querySelector('.pillrow');if(n&&o&&n.innerHTML!=o.innerHTML)o.replaceWith(n)}).catch(function(){})},4000)</script>";
  server.send(200, "text/html", h + feedsFoot());
}
void handleFeedsConnectionSave() {
  if (!adminOk()) return;
  if (srcArg() == 'h') {
    const char* back = "/feeds/source?src=h";
    if (!haReady()) { redirectTo(back); return; }
    if (server.arg("a") == "restore") { haGone = haKindsGone = "\n"; haRowsKind = -1; saveFeatures(); haList(); redirectTo(back); return; }
    String token = haToken, url = server.arg("haUrl"); url.trim(); readSecret("haToken", token);
    if (!token.length()) { haToken = ""; haLinked = false; haForget(); feedsChanged(); redirectTo(back); return; }        // cleared: back to setting it up
    if (token != haToken || haCleanUrl(url) != haUrl) { String msg = haLink(url, token); if (msg.length()) { sendHaConnection(url, msg); return; } }
    feedsChanged(); redirectTo("/feeds/connection?src=h"); return;
  }
  auto s = [&](const char* n, String& dst) { if (server.hasArg(n)) { dst = server.arg(n); dst.trim(); } };
  s("mqHost", mqHost); s("mqUser", mqUser); readSecret("mqPass", mqPass);
  if (server.hasArg("mqPort")) mqPort = constrain((int)server.arg("mqPort").toInt(), 1, 65535);
  mqttReconnect = true;
  feedsChanged();
  redirectTo("/feeds/connection?src=m");
}
void handleMintyserverPage() {
  if (!adminOk()) return;
  String h = feedsHead("Mintyserver", "/feeds", "Feeds");
  h += F("<div class='banner warn skull'><b>Caution - Do not activate MintyServer! Doing so could cause irreparable damage to your screen. Don't say you weren't warned!!</b>"
         "<div class=flag>&#x1F3F4;&#x200D;&#x2620;&#xFE0F;</div></div><div class=stack>");
  h += feedRow(IC_SERVER, "Mintyserver", "Readings sent by Mintyserver", "", featFeed ? 1 : 0, "mintyserver", "/mintyserver");
  h += "</div><form method=post action=/mintyserver class=f>" + fField("Feed topic", "feedPfx", feedPrefix, "text", "autocapitalize=off") + sendButton() + "</form>";
  server.send(200, "text/html", h + feedsFoot());
}
void handleMintyserverSave() {
  if (!adminOk()) return;
  String was = feedPrefix;
  feedPrefix = feedCleanPrefix(server.arg("feedPfx")); if (!feedPrefix.length()) feedPrefix = FEED_DEFAULT_PREFIX;
  if (was != feedPrefix) mqttReconnect = true;
  feedsChanged();
  redirectTo("/mintyserver");
}

// ---------------- Files (read-only: the board never writes to the card) ----------------
// Calls fn(number, inRotation, name) for each animation on the card, in card order, until fn returns false.
template <class Fn> void eachAnimation(Fn fn) {
  if (cardKind == KIND_RUNDMD) {
    RdEntry e; uint32_t firstData = 0xFFFFFFFF;
    for (uint32_t pos = 0; pos < RD_MAX_ANIMS && RD_DIR + pos < firstData; pos++) {
      if (!rdEntry(pos, e)) break;
      if ((pos & 255) == 255) delay(1);
      if (!rdValid(e, pos)) continue;
      if (e.start < firstData) firstData = e.start;
      if (!fn((int)e.index, e.enabled, String(e.name))) return;
    }
    return;
  }
  File n = SD.open("/anim/names.txt");
  if (!n) return;
  while (n.available()) {
    String l = n.readStringUntil('\n'); l.trim();
    int c1 = l.indexOf(','), c2 = l.indexOf(',', c1 + 1);
    if (c1 < 0 || c2 < 0) continue;
    if (!fn((int)l.substring(0, c1).toInt(), l.substring(c1 + 1, c2).toInt() != 0, l.substring(c2 + 1))) break;
  }
  n.close();
}
// ---------------- Home, Send a message, Settings (2.3.0; since 2.8.0 every page is a row on Home or Settings) ----------------
// Like the Feeds pages, each one fits a phone screen with no scrolling, and the button that finishes
// a page sits at the bottom of the screen.
//   /                     the panel's picture; Display order, Feeds, Display a message   /preview.bmp   that picture
//   /message              Display a message (?edit=<id> changes a waiting one)   /message/preview.bmp
//   /message/scheduled    the messages waiting, each with Edit and Cancel
//   /settings             Clock setup, Board setup, Animation and font manager, Wi-Fi settings, Diagnostics, Board password
//   /display/clock        Clock setup        /display   Board setup: brightness and the dark period
//   /settings/password    the board password (for signing in to these pages), and Sign out
//   /files  /files/animations  /files/fonts      /wifi  /wifi/network  /wifi/name
//   /diag   /settings/tests  /diag/report  /settings/panel  /settings/system
String oneHead(const String& title, const char* active, const char* backHref, const String& backName, const String& msg, bool heading) {
  String h = pageHead(title.c_str(), active, true, "", true);
  if (backHref) h += String("<a class=back href=\"") + backHref + "\">&lsaquo; " + backName + "</a>";
  if (heading) h += "<div class=title>" + title + "</div>";
  if (msg.length()) h += "<div class='banner warn'>" + esc(msg) + "</div>";
  return h;
}
String wrapRow(const char* icon, const String& name, const String& st, const char* href) {
  return String("<a class='srow wrap' href=\"") + href + "\"><span class=ic>" + svgIcon(icon) + "</span><span class=tx><b>" + name + "</b><span>" + st +
         "</span></span><span class=go>&rsaquo;</span></a>";
}
String switchRow(const String& name, const char* action, const char* key, bool on, const char* icon = nullptr) {
  String h = "<div class=srow>";
  if (icon) h += "<span class=ic>" + svgIcon(icon) + "</span>";
  return h + "<span class=tx><b>" + name + "</b></span><form method=post action=" + action + "><input type=hidden name=k value=" + key +
         "><button class='oo " + (on ? "on'>ON" : "off'>OFF") + "</button></form></div>";
}
// A Windows picture file (BMP), the simplest thing a browser shows and the board can make.
// bits = one bit per light, row by row from the top; the lit colour is r, g.
void sendBmp1(const uint8_t* bits, int w, int stride, uint8_t r, uint8_t g) {
  int row = ((w + 31) / 32) * 4; uint32_t size = 62 + (uint32_t)row * H;
  std::vector<uint8_t> b(size, 0);
  b[0] = 'B'; b[1] = 'M'; memcpy(&b[2], &size, 4); b[10] = 62; b[14] = 40;
  int32_t ww = w, hh = H; memcpy(&b[18], &ww, 4); memcpy(&b[22], &hh, 4);
  b[26] = 1; b[28] = 1; b[46] = 2;
  b[58] = 0; b[59] = (uint8_t)(g * 4 / 5); b[60] = r;                 // colour 1 (colour 0 stays black); stored blue, green, red
  for (int y = 0; y < H; y++) memcpy(&b[62 + (H - 1 - y) * row], bits + y * stride, (w + 7) / 8);   // a BMP starts at the bottom row
  server.sendHeader("Cache-Control", "no-store");
  server.send_P(200, "image/bmp", (const char*)b.data(), b.size());
}
void sendLevelsBmp(const uint8_t* levels) {       // 128 x 32 bytes, each red level << 4 | green level
  const uint32_t size = 54 + 1024 + W * H;
  std::vector<uint8_t> b(size, 0);
  b[0] = 'B'; b[1] = 'M'; memcpy(&b[2], &size, 4); b[10] = 0x36; b[11] = 0x04; b[14] = 40;
  int32_t ww = W, hh = H; memcpy(&b[18], &ww, 4); memcpy(&b[22], &hh, 4);
  b[26] = 1; b[28] = 8;
  for (int i = 0; i < 256; i++) { b[54 + i * 4 + 1] = (uint8_t)((i & 15) * 17 * 4 / 5); b[54 + i * 4 + 2] = (uint8_t)((i >> 4) * 17); }
  for (int y = 0; y < H; y++) memcpy(&b[54 + 1024 + (H - 1 - y) * W], levels + y * W, W);
  server.sendHeader("Cache-Control", "no-store");
  server.send_P(200, "image/bmp", (const char*)b.data(), b.size());
}
void handlePreviewBmp() {       // the panel as it is now, at full brightness whatever the panel's brightness is
  if (!adminOk()) return;
  uint32_t sum = 2166136261UL;          // ?seen=<X-Picture of the picture the page has>: 204 and no picture while it is still the same one
  for (int i = 0; i < W * H; i++) sum = (sum ^ shadow[i]) * 16777619UL;
  String sign = String((unsigned long)sum);
  server.sendHeader("X-Picture", sign.c_str());
  if (server.arg("seen") == sign) { server.send(204); return; }
  sendLevelsBmp(shadow);
}
// Keeps the picture of the panel (id=pv) up to date: a new one is sent only when it has changed, and is not asked for before the last answer.
String livePicture() {
  return F("<script>(function(){var i=document.getElementById('pv'),seen='',busy=false;"
           "setInterval(function(){if(busy||document.hidden)return;busy=true;var c=new AbortController(),t=setTimeout(function(){c.abort()},5000);"
           "fetch('/preview.bmp?seen='+seen,{cache:'no-store',credentials:'same-origin',signal:c.signal}).then(function(r){if(r.status!=200)return;"
           "return r.blob().then(function(b){var u=URL.createObjectURL(b);i.onload=i.onerror=function(){URL.revokeObjectURL(u)};i.src=u;seen=r.headers.get('X-Picture')||''})})"
           ".catch(function(){}).then(function(){clearTimeout(t);busy=false})},1000)})()</script>");
}
String selOpts(const char* name, const char* const* keys, const char* const* names, int n, int cur);
// ---- Clock setup (2.5.0): Settings > Clock setup. One screen, the picture follows the choices, Save at the bottom ----
void handleClockPage() {
  if (!adminOk()) return;
  int size = clockNearestSize(clockFont, clockSize);
  String h = oneHead("Clock setup", "/settings", "/settings", "Settings");
  h += "<form method=post action=/display/clock class='f cform' id=cf>"
       "<div class=mled style='aspect-ratio:128/32'><img id=cp alt='The clock as it is set up'></div>"
       "<div class=cap>Time format</div><div class=rad><label><input type=radio name=h24 value=0" + String(clock24 ? "" : " checked") + "> 12h clock</label>"
       "<label><input type=radio name=h24 value=1" + String(clock24 ? " checked" : "") + "> 24h clock</label></div>"
       "<label><span>Clock digits colour</span>" + colSelect("colour", "cb", "cm", clockCol, CLOCK_COL_N, CLOCK_COL_KEY, CLOCK_COL_NAME, CLOCK_COL_CSS) + "</label><div class=two><label><span>Font</span>" + selOpts("font", CLOCK_FONT_KEY, CLOCK_FONT_NAME, CLOCK_FONT_N, clockFont) + "</label><label><span>Size</span><select name=size>";
  for (int i = 0; i < 3; i++) { int v = CLOCK_SIZES[clockFont][i]; if (v) h += "<option" + String(v == size ? " selected>" : ">") + String(v) + "</option>"; }
  h += "</select></label></div><label><span>Time zone</span><select name=tz>";
  for (int i = 0; i < TZ_N; i++) h += String("<option value=\"") + TZ_ZONES[i].name + "\"" + (tzName == TZ_ZONES[i].name ? " selected" : "") + ">" + TZ_ZONES[i].label + "</option>";
  h += "</select></label><div class=actbar><button class='send sv'>Save</button></div></form>";
  h += F("<script>(function(){var f=document.getElementById('cf'),img=document.getElementById('cp'),\nsizes={");
  for (int k = 0; k < CLOCK_FONT_N; k++) {
    h += String(k ? "," : "") + CLOCK_FONT_KEY[k] + ":[";
    for (int i = 0; i < 3; i++) if (CLOCK_SIZES[k][i]) h += String(i ? "," : "") + String(CLOCK_SIZES[k][i]);
    h += "]";
  }
  h += F("},fs=f.elements.font,zs=f.elements.size,cb=document.getElementById('cb'),cm=document.getElementById('cm');"
         "function q(n){return encodeURIComponent(f.elements[n].value)}"
         "function draw(){img.src='/display/clock/preview.bmp?h='+q('h24')+'&c='+q('colour')+'&f='+q('font')+'&z='+q('size')+'&t='+Date.now()}"
         "function fill(){var want=+zs.value,l=sizes[fs.value]||[18],best=l[0];zs.innerHTML='';"
         "l.forEach(function(v){var o=document.createElement('option');o.value=v;o.textContent=v;zs.appendChild(o);"
         "if(Math.abs(v-want)<Math.abs(best-want))best=v});zs.value=best}"
         "fs.onchange=function(){fill();draw()};zs.onchange=draw;"
         "Array.prototype.forEach.call(f.elements.h24,function(r){r.onchange=draw});"
         "cb.onclick=function(){cm.hidden=!cm.hidden};"
         "Array.prototype.forEach.call(cm.children,function(o){o.onclick=function(){f.elements.colour.value=o.dataset.v;"
         "cb.children[0].style.background=o.dataset.c;cb.children[1].textContent=o.textContent;cm.hidden=true;draw()}});"
         "setInterval(function(){if(!document.hidden)draw()},10000);draw()})()</script>");
  server.send(200, "text/html", h + pageFoot());
}
void handleClockSave() {
  if (!adminOk()) return;
  if (server.hasArg("h24")) {
    clock24 = server.arg("h24") == "1";
    clockCol = colRead(server.arg("colour"), CLOCK_COL_KEY, CLOCK_COL_N, clockCol);
    int font = wmIndex(server.arg("font"), CLOCK_FONT_KEY, CLOCK_FONT_N, -1);
    if (font >= 0) { clockFont = font; clockSize = clockNearestSize(font, server.hasArg("size") ? (int)server.arg("size").toInt() : clockSize); }
  }
  saveSettings();
  String z = server.arg("tz");
  for (int i = 0; i < TZ_N; i++) if (z == TZ_ZONES[i].name && z != tzName) { tzName = z; saveFeatures(); applyTimezone(); logEvent("Time zone set to " + tzName); refetchAllSoon(); }
  if (!player.active && !testActive) showCurrent();
  redirectTo("/display/clock");
}
void handleClockPreview() {       // the clock with the choices on the page, before they are saved
  if (!adminOk()) return;
  int font = wmIndex(server.arg("f"), CLOCK_FONT_KEY, CLOCK_FONT_N, 0), col = colRead(server.arg("c"), CLOCK_COL_KEY, CLOCK_COL_N, 0);
  int size = clockNearestSize(font, server.hasArg("z") && server.arg("z").toInt() > 0 ? (int)server.arg("z").toInt() : 18);
  std::vector<uint8_t> levels(W * H, 0);
  clockPaint(levels.data(), clockText(server.arg("h") != "0").c_str(), font, size, col, false);
  sendLevelsBmp(levels.data());
}
// ---- Home ----
// ---- Display order (2.7.0): /display/order ----
// A list you add to: what shows, for how long, a bin to take a step out, "+ Add another", and at the
// foot "Repeat". A drop-down never offers what the step before or after shows. A feed
// source that is not in use is not listed, and Built-in feeds is greyed out while none is switched on.
void handleOrderPage() {
  if (!adminOk()) return;
  bool listed[5] = {true, true, true, featFeed, useHa}, usable[5] = {true, true, builtinUsed(), featFeed, useHa};
  for (int i = 0; i < ordN; i++) listed[ordKindIndex(ordKind[i])] = true;          // a step already in the list stays visible
  String h = pageHead("Display order", "/", true, "", true);
  h += "<a class=back href=/>&lsaquo; Home</a><div class=title>Display order</div>"
       "<form method=post action=/display/order class='f cform oform' id=of>";
  for (int i = 0; i < ORD_MAX; i++) {
    char kind = i < ordN ? ordKind[i] : 0; int secs = i < ordN ? ordSecs[i] : ORD_DEFAULT_SECS; String n = String(i + 1);
    h += "<div class=ostp><span class=n>" + n + "</span><select class=k name=k" + n + " aria-label='Step " + n + " shows'><option value=''></option>";
    for (int k = 0; k < 5; k++) if (listed[k]) { const char letter[2] = {ORD_KINDS[k], 0};
      h += String("<option value=") + letter + (kind == ORD_KINDS[k] ? " selected" : "") + (usable[k] ? "" : " data-off=1") + ">" + ORD_NAMES[k] + "</option>"; }
    h += "</select><select class=t name=t" + n + " aria-label='Step " + n + " time'>";
    for (int t = 0; t < ORD_SECS_N; t++) h += "<option value=" + String(ORD_SECS[t]) + (ORD_SECS[t] == secs ? " selected>" : ">") + ordSecsName(ORD_SECS[t]) + "</option>";
    h += "</select><button type=button class=bin title=Remove aria-label='Remove step " + n + "'>" + svgIcon(IC_BIN) + "</button></div>";
  }
  h += "<button type=button class=oadd id=oa>+ Add another</button><div class=oagain>&#8635; Repeat</div>"
       "<div class=actbar><button class='send sv'>Save</button></div></form>"
       "<script>(function(){var rows=[].slice.call(document.querySelectorAll('.ostp')),n=" + String(ordN) + ",add=document.getElementById('oa');"
       "function K(i){return rows[i].querySelector('.k')}function T(i){return rows[i].querySelector('.t')}"
       "function usable(o){return o.value&&o.dataset.off!='1'}"
       "function free(){var a=K(n-1).value,b=K(0).value;return [].filter.call(K(0).options,function(o){return usable(o)&&o.value!=a&&o.value!=b})[0]}"
       "function paint(){rows.forEach(function(r,i){r.hidden=i>=n;if(i>=n){K(i).options[0].disabled=false;K(i).value=''}r.querySelector('.bin').style.visibility=n>1?'':'hidden'});"
       "for(var i=0;i<n;i++){var k=K(i),p=n>1?K((i+n-1)%n).value:'',x=n>1?K((i+1)%n).value:'';"
       "[].forEach.call(k.options,function(o){o.hidden=!o.value;o.disabled=o.value!=k.value&&(!usable(o)||o.value==p||o.value==x)})}"
       "add.hidden=n>=" + String(ORD_MAX) + "||!free();var c=add.form.classList,d=document.documentElement;c.toggle('roomy',n<=5);if(d.scrollHeight>innerHeight)c.remove('roomy')}"
       "function tidy(){for(var i=n-1;i>=0&&n>1;i--){if(K(i).value==K((i+n-1)%n).value)drop(i)}}"
       "function drop(i){for(var j=i;j<n-1;j++){K(j).value=K(j+1).value;T(j).value=T(j+1).value}n--;K(n).value=''}"
       "rows.forEach(function(r,i){r.querySelector('.bin').onclick=function(){if(n>1){drop(i);tidy();paint()}};K(i).onchange=paint});"
       "add.onclick=function(){var o=free();if(!o||n>=" + String(ORD_MAX) + ")return;K(n).value=o.value;T(n).value='" + String(ORD_DEFAULT_SECS) + "';n++;paint()};paint()})()</script>";
  server.send(200, "text/html", h + pageFoot());
}
void handleOrderSave() {
  if (!adminOk()) return;
  String o;
  for (int i = 1; i <= ORD_MAX; i++) {
    String kn = "k" + String(i), tn = "t" + String(i);
    String k = server.arg(kn.c_str());
    if (k.length() != 1) continue;
    if (o.length()) o += ",";
    o += k + String(server.hasArg(tn.c_str()) ? (int)server.arg(tn.c_str()).toInt() : ORD_DEFAULT_SECS);
  }
  ordParse(o);
  if (orderHasAnimations() && animEveryMin <= 0) animEveryMin = 5;     // listed here = on
  saveSettings();
  orderChanged();
  redirectTo("/display/order");
}
// ---- Display panel hardware (2.7.0): /settings/panel, a row of Diagnostics ----
String panelSelect(const char* label, const char* name, const String& opts) {
  return String("<label><span>") + label + "</span><select name=" + name + ">" + opts + "</select></label>";
}
String speedSelect() { return panelSelect("Signal speed", "clkmhz", mhzOpt(8) + mhzOpt(10) + mhzOpt(16) + mhzOpt(20)); }
String timingSelect();
String twoOpts(bool second, const char* a, const char* b) {
  return String("<option value=0") + (second ? ">" : " selected>") + a + "</option><option value=1" + (second ? " selected>" : ">") + b + "</option>";
}
String timingSelect() { return panelSelect("Signal timing", "clkphase", twoOpts(!clkPhase, "Normal", "Early")); }
String pictureSelect() {
  String o; for (int i = 0; i < 4; i++) o += "<option value=" + String(i) + (i == panelPic ? " selected>" : ">") + PANEL_PIC[i] + "</option>";
  return panelSelect("Picture", "pic", o);
}
void handlePanelPage() {
  if (!adminOk()) return;
  String h = pageHead("Display panel hardware", "/settings", true, "", true);
  h += "<a class=back href=/diag>&lsaquo; Diagnostics</a><div class=title>Display panel hardware</div>"
       "<p class=dnote>Only change these if you have fitted different panels.</p>"
       "<style>.cform .two label{margin:4px 0}@media(max-height:600px){.cform .two label{margin:1px 0}}</style>"
       "<form method=post action=/settings/panel class='f cform pform'><div class=two>" +
       panelSelect("Lit and unlit dots", "invert", twoOpts(invertData, "Normal", "Swapped over")) +
       panelSelect("Left and right panels", "swap", twoOpts(swapPanels, "Normal", "Swapped over")) + "</div><div class=two>" +
       pictureSelect() + speedSelect() + "</div><div class=two>" + timingSelect() +
       panelSelect("Stray dot guard", "latblank", blankOpts()) +
       "</div><div class=actbar><button class='send sv'>Save</button></div></form>";
  server.send(200, "text/html", h + pageFoot());
}
// The timing choices in the form that was sent. True if one of them changed: the panel driver only takes these at start-up.
bool takeTiming() {
  int  newMHz   = server.arg("clkmhz").toInt();
  if (newMHz != 8 && newMHz != 10 && newMHz != 16 && newMHz != 20) newMHz = clkMHz;
  bool newPhase = server.hasArg("clkphase") ? server.arg("clkphase") != "1" : clkPhase;
  int  newBlank = server.hasArg("latblank") ? constrain((int)server.arg("latblank").toInt(), 1, 8) : latBlank;
  bool timingChanged = newMHz != clkMHz || newPhase != clkPhase || newBlank != latBlank;
  clkMHz = newMHz; clkPhase = newPhase; latBlank = newBlank;
  return timingChanged;
}
void handlePanelSave() {
  if (!adminOk()) return;
  invertData = server.arg("invert") == "1";
  swapPanels = server.arg("swap") == "1";
  if (server.hasArg("pic")) panelPic = constrain((int)server.arg("pic").toInt(), 0, 3);
  bool timingChanged = takeTiming();
  saveSettings();        // before the restart below: 1.2.4 lost changes saved together with a timing change
  if (timingChanged) {
    sendMsg("Restarting", "<p>Saved. Restarting with the new panel settings. This page goes back in 15 seconds.</p>", 15, "/settings/panel");
    restartPending = true; restartAt = millis() + 1000;
    return;
  }
  if (!player.active && !testActive) showCurrent();
  redirectTo("/settings/panel");
}
// ---- Show what's playing: the Home button and its Stop button ----
void handlePlaying() {
  if (!adminOk()) return;
  if (server.arg("a") == "stop") stopPlaying();
  else if (server.arg("a") == "show" || (server.arg("a") == "how" && playMode)) {     // the button always starts as "Until the music stops"
    int how = server.arg("a") == "show" ? 0 : constrain((int)server.arg("how").toInt(), 0, 4);
    if (how != playFor) { playFor = how; saveSettings(); }
    showPlaying(how);
  }
  redirectHome();
}
const char* footButton() { return !footReady() ? "" : fbOn ? "on" : "off"; }       // what the football button on Home stands at, "" = no button
void handleFootball() {
  if (!adminOk()) return;
  if (footReady()) showFootball(server.arg("on") == "1");
  redirectHome();
}
// What the panel is doing that its picture does not tell
const char* panelState() { return displayPaused ? "paused" : darkNow() && screenDark() ? "dark" : ""; }
void handleApiPlaying() {       // Home asks every few seconds, so its Spotify and football buttons follow the panel
  if (!adminOk()) return;
  server.sendHeader("Cache-Control", "no-store");
  server.send(200, "application/json", String("{\"on\":") + (playMode ? "true" : "false") + ",\"can\":" + (spotAvailable() ? "true" : "false") + ",\"fb\":\"" + footButton() + "\",\"st\":\"" + panelState() + "\"}");
}
String feedsSummary() {
  int on = 0; for (int i = 0; i < BI_N; i++) if (biState(i) == 1) on++;
  String t = on ? String(on) + " built-in on" : String("");
  for (char src : {'m', 'h'}) {
    if (!(src == 'm' ? featFeed : haReady())) continue;
    int n = 0, all = 0; for (auto& p : feedPieces) if (p.src == src) { all++; if (feedIsOn(p)) n++; }
    if (src == 'h') { all = 0; for (int c : haCount) all += c; }
    if (t.length()) t += " &middot; ";
    t += String(src == 'm' ? "Mintyserver " : "Home Assistant ") + String(n) + " of " + String(all) + " on";
  }
  return t.length() ? t : String("None on");
}
void handleHome() {
  if (!adminOk()) return;
  String h = oneHead("Home", "/", nullptr, "", "", false) + "<style>.one main{padding-bottom:78px}.banner{margin:6px 0;padding:7px 14px}.banner~.stack .srow{min-height:52px;padding:4px 0}</style>";
  if (homeMsg.length()) { h += String("<div class='banner") + (homeMsgBad ? " warn" : "") + "'><b>" + esc(homeMsg) + "</b></div>"; homeMsg = ""; }
  h += banners();
  h += "<img id=pv class=hpv style='aspect-ratio:128/32' src=/preview.bmp alt='What the panel shows'>" + livePicture();
  h += F("<div class='hst off' id=off hidden><b>Can't reach the board</b><span>Trying again</span></div>");
  String st = panelState();              // why the panel is dark; the line above shows while the board does not answer
  if (st == "paused") h += F("<div class=hst id=hst><b>The display is paused</b><form method=post action=/system><input type=hidden name=a value=resume><button>Resume</button></form></div>");
  else if (st == "dark") h += "<div class=hst id=hst><b>Dark period until " + fmtHHMM(darkTo) + "</b></div>";
  h += "<div class=stack>";
  h += wrapRow(IC_LIST, "Display order", ordSummary(), "/display/order");
  h += wrapRow(IC_GRID, "Feeds", feedsSummary(), "/feeds");
  h += wrapRow(IC_NEWS, "Display a message", wmWaiting.size() ? String((int)wmWaiting.size()) + " waiting" : String(""), "/message");
  h += "</div>";
  if (noteMode) h += F("<form method=post action=/mode class=acts><input type=hidden name=m value=dmd><button>Remove message now</button></form>");   // a command, so a button
  bool can = spotAvailable();          // only when Mintyserver or Home Assistant sends what is playing
  if (playMode) {                      // the drop-down is there only while the panel shows Spotify; a choice counts at once
    h += F("<div class=hplay><form method=post action=/playing><input type=hidden name=a value=stop><button class=alt>Stop Spotify &ldquo;Now Playing&rdquo;</button></form>"
           "<form method=post action=/playing><input type=hidden name=a value=how><label for=how>Show it</label><select name=how id=how onchange='this.form.requestSubmit?this.form.requestSubmit():this.form.submit()'>");
    for (int i = 0; i < 5; i++) h += "<option value=" + String(i) + (i == playFor ? " selected>" : ">") + PLAY_NAMES[i] + "</option>";
    h += F("</select></form></div>");
  } else if (can) h += F("<form method=post action=/playing class=hplay><input type=hidden name=a value=show><button>Show Spotify &ldquo;Now Playing&rdquo;</button></form>");
  if (footReady()) h += String("<form method=post action=/football class=hplay><input type=hidden name=on value=") + (fbOn ? "0><button class=alt>Stop" : "1><button class=fb>Show") + " football scores</button></form>";
  // three questions without an answer (twelve seconds) and the page says so; a single one is only weak Wi-Fi
  h += F("<script>(function(){var miss=0;function E(i){return document.getElementById(i)}"
         "function heard(ok){if(!E('pv'))return;miss=ok?0:miss+1;var away=miss>2;E('off').hidden=!away;if(E('hst'))E('hst').hidden=away;E('pv').style.opacity=away?.35:''}"
         "setInterval(function(){if(document.hidden)return;var c=new AbortController(),t=setTimeout(function(){c.abort()},3500);"
         "fetch('/api/playing',{cache:'no-store',signal:c.signal}).then(function(r){clearTimeout(t);heard(true);if(r.status==401){location.reload();return}"
         "return r.json().then(function(d){if(E('pv')&&(d.on!=");
  h += String(playMode ? "true" : "false") + "||d.can!=" + (can ? "true" : "false") + "||d.fb!='" + footButton() + "'||d.st!='" + st + "'";
  h += F("))location.reload()})},function(){heard(false)}).catch(function(){})},4000)})()</script>");
  server.send(200, "text/html", h + pageFoot());
}
// ---- Display a message ----
String selOpts(const char* name, const char* const* keys, const char* const* names, int n, int cur) {
  String h = String("<select name=") + name + ">";
  for (int i = 0; i < n; i++) h += String("<option value=") + keys[i] + (i == cur ? " selected>" : ">") + names[i] + "</option>";
  return h + "</select>";
}
String selNumber(const char* name, int cur) {     // the numbers offered for minutes and hours, plus the one in use
  std::vector<int> v = {1, 2, 3, 4, 5, 10, 15, 20, 30, 45};
  if (std::find(v.begin(), v.end(), cur) == v.end()) { v.push_back(cur); std::sort(v.begin(), v.end()); }
  String h = String("<select name=") + name + ">";
  for (int n : v) h += String("<option") + (n == cur ? " selected>" : ">") + String(n) + "</option>";
  return h + "</select>";
}
String selMinutes(const char* name, int cur) {    // the same numbers, as minutes only
  std::vector<int> v = {1, 2, 3, 4, 5, 10, 15, 20, 30, 45};
  if (std::find(v.begin(), v.end(), cur) == v.end()) { v.push_back(cur); std::sort(v.begin(), v.end()); }
  String h = String("<select name=") + name + ">";
  for (int n : v) h += String("<option value=") + String(n) + (n == cur ? " selected>" : ">") + String(n) + (n == 1 ? " minute" : " minutes") + "</option>";
  return h + "</select>";
}
// A minute of the day, today (days = 0) or that many days on, by the board's own clock
time_t dayTime(int days, int minute) {
  time_t n = time(nullptr); struct tm t; localtime_r(&n, &t);
  t.tm_mday += days; t.tm_hour = minute / 60; t.tm_min = minute % 60; t.tm_sec = 0; t.tm_isdst = -1;
  return mktime(&t);
}
// When a scheduled message is due: in so many minutes or hours, or at a time today or tomorrow
uint32_t sendTime() {
  int m = server.arg("when") == "at" ? parseHHMM(server.arg("at_t")) : -1;
  if (m >= 0 && m < 1440) {
    time_t at = dayTime(server.arg("at_day") == "1" ? 1 : 0, m);
    return at > time(nullptr) ? at : dayTime(1, m);                    // a time that has passed today means tomorrow
  }
  return (uint32_t)time(nullptr) + (uint32_t)constrain((int)server.arg("in_n").toInt(), 1, 999) * (server.arg("in_unit") == "hours" ? 3600UL : 60UL);
}
void handleMessagePage() {
  if (!adminOk()) return;
  int font = wmSetFont, size = wmSetSize, col = wmSetCol, holdN = wmHoldN, holdU = wmHoldUnit, inN = 15, inU = 0;
  bool vesta = wmSetAs == 1, flap = flipEffect; int strat = vbSetStrat, vcol = vbSetCol, vmin = holdMin > 0 ? holdMin : 10;
  String text, editId;
  int e = server.hasArg("edit") ? waitingIndex(strtoul(server.arg("edit").c_str(), nullptr, 10)) : -1;
  time_t now = time(nullptr), half = now + 1800 - now % 1800;                     // "At" starts at the next half hour
  struct tm tn, th; localtime_r(&now, &tn); localtime_r(&half, &th);
  int when = 0, atMin = th.tm_hour * 60 + th.tm_min, atDay = th.tm_mday != tn.tm_mday;
  if (e >= 0) {
    const WSched& m = wmWaiting[e];
    editId = String(m.id);
    text = m.text; font = m.font; size = m.size; col = m.col;
    vesta = m.as == 1;
    if (vesta) { flap = m.flap; strat = m.strat; vcol = m.vcol; vmin = max(1, (int)(m.holdS / 60)); }
    else if (m.holdS == 0) { holdN = 30; holdU = 2; } else if (m.holdS % 3600 == 0) { holdN = m.holdS / 3600; holdU = 1; } else { holdN = max(1, (int)(m.holdS / 60)); holdU = 0; }
    long left = max(60L, (long)m.at - (long)now);
    if (left >= 5400) { inN = max(1L, (left + 1800) / 3600); inU = 1; } else inN = max(1L, (left + 30) / 60);
    for (int d = 0; d < 2; d++) if (dayTime(d, 0) <= (time_t)m.at && (time_t)m.at < dayTime(d + 1, 0)) {      // today or tomorrow: the exact time it is waiting for
      time_t at = m.at; localtime_r(&at, &th); when = 1; atMin = th.tm_hour * 60 + th.tm_min; atDay = d; }
  }
  static const char* const HU_KEY[3] = {"minutes", "hours", "forever"}; static const char* const HU_NAME[3] = {"minutes", "hours", "Until I change it"};
  static const char* const WHEN_KEY[3] = {"in", "at", "now"}; static const char* const WHEN_NAME[3] = {"In", "At", "Now"};
  static const char* const DAY_KEY[2] = {"0", "1"}; static const char* const DAY_NAME[2] = {"Today", "Tomorrow"};
  String msg = server.hasArg("full") ? "Five messages are already waiting" : server.hasArg("clock") ? "The board does not have the time yet" : "";
  String h = oneHead("Display a message", "/", "/", "Home", msg);
  h += "<style>.mform:has([value=vesta]:checked) textarea{height:46px}#vb .drow{min-height:36px;padding:0}#vb .oo{height:36px;min-height:36px}</style>"      // the Vestaboard choices have a row more
       "<form method=post action=/message class='f mform' id=mf data-ask='Leave without sending?'><input type=hidden name=edit value='" + editId + "'>"
       "<textarea name=text id=mt rows=2 maxlength=255 required>" + esc(text) + "</textarea>"
       "<div class=rad><span>Send as</span><label><input type=radio name=as value=dmd" + (vesta ? "" : " checked") + "> DMD</label>"
       "<label><input type=radio name=as value=vesta" + (vesta ? " checked" : "") + "> Vestaboard</label><button type=button class=ibtn id=hi aria-label='About DMD and Vestaboard'>" + svgIcon(IC_INFO) + "</button></div>"
       "<div id=dmd><div class=two><label><span>Font</span>" + selOpts("font", WM_FONT_KEY, WM_FONT_NAME, WM_FONTS, font) + "</label><label><span>Text size</span>" +
       selOpts("size", WM_SIZE_KEY, WM_SIZE_NAME, WM_SIZES, size) + "</label></div><div class=two><label><span>Colour</span>" + colSelect("colour", "cb", "cm", col, WM_COLS, WM_COL_KEY, WM_COL_NAME, WM_COL_HEX) +
       "</label><label><span>Display message for</span><span class=pair>" + selNumber("hold_n", holdN) + selOpts("hold_unit", HU_KEY, HU_NAME, 3, holdU) + "</span></label></div></div>"
       "<div id=vb hidden><div class=drow><b>Virtual flip flaps</b><input type=hidden name=flap value=" + (flap ? "1><button type=button class='oo on'>ON" : "0><button type=button class='oo off'>OFF") + "</button></div>"
       "<div class=two><label><span>Transition</span>" + selOpts("strategy", VB_STRAT_KEY, VB_STRAT_NAME, VB_STRATS, strat) + "</label>"
       "<label><span>Show a message for</span>" + selMinutes("vmin", vmin) + "</label></div>"
       "<label><span>Text colour</span>" + colSelect("vcolour", "vcb", "vcm", vcol, VB_COLS, VB_COL_KEY, VB_COL_NAME, VB_COL_HEX) + "</label></div>"
       "<div class=mled id=ml style='aspect-ratio:128/32'><img id=mp alt=Preview></div>"
       "<div class=actbar><a class=slim href=/message/scheduled>Scheduled messages &middot; " + String((int)wmWaiting.size()) + " of " + String(WM_MAX_WAITING) + " waiting &rsaquo;</a>"
       "<div class=two2><button type=button class='send sec' id=sl>Schedule</button><button type=button class=send id=sb>Send now</button></div></div>"
       "<div class=shade id=sh hidden></div><div class=sheet id=st hidden><div class=title>When to send</div>"
       "<div class=two><label><span>Send</span>" + selOpts("when", WHEN_KEY, WHEN_NAME, 3, when) + "</label><label class=w-in><span>&nbsp;</span>" + selNumber("in_n", inN) +
       "</label><label class=w-in><span>&nbsp;</span>" + selOpts("in_unit", HU_KEY, HU_NAME, 2, inU) +
       "</label><label class=w-at><span>&nbsp;</span><input type=time name=at_t value='" + fmtHHMM(atMin) + "'></label><label class=w-at><span>&nbsp;</span>" + selOpts("at_day", DAY_KEY, DAY_NAME, 2, atDay) + "</label></div><button class=send>Schedule</button></div>"
       "<div class=sheet id=hs hidden><div class=title>DMD or Vestaboard</div>"
       "<p><b>DMD</b> shows a message of up to " + String(WM_MAX_TEXT) + " characters in the colour you choose. A long one scrolls.</p>"
       "<p><b>Vestaboard</b> shows a message on a virtual flip-flap board, up to 3 rows of 15 characters.</p>"
       "<button type=button class=wide id=hc>Close</button></div></form>";
  // The page's own script: the picture follows the choices, the colour list opens and closes, and
  // holding the button for half a second turns Send now into Schedule, as before 2.11.0 had a button for it.
  h += F("<script>(function(){var f=document.getElementById('mf'),b=document.getElementById('sb'),sheet=document.getElementById('st'),"
         "shade=document.getElementById('sh'),img=document.getElementById('mp'),box=document.getElementById('ml'),t,held=false,d,pw=128,ph=32,ta=f.elements.text,good=ta.value;"
         "function q(n){return encodeURIComponent(f.elements[n].value)}"
         "function vesta(){return f.elements.as.value=='vesta'}"
         "function vfit(s){var L=[];s.replace(/\\|/g,'\\n').split('\\n').forEach(function(p){var cur='';"
         "p.split(/\\s+/).filter(Boolean).forEach(function(w){while(w.length>15){if(cur){L.push(cur);cur=''}L.push(w.slice(0,15));w=w.slice(15)}"
         "if(cur&&cur.length+1+w.length>15){L.push(cur);cur=''}cur=cur?cur+' '+w:w});L.push(cur)});"
         "while(L.length&&!L[L.length-1])L.pop();return L.length<=3}"
         "function draw(){img.src=vesta()?'/message/preview.bmp?as=vesta&t='+q('text')+'&c='+q('vcolour'):"
         "'/message/preview.bmp?t='+q('text')+'&f='+q('font')+'&z='+q('size')+'&c='+q('colour')}"
         "img.onload=function(){var long=!vesta()&&img.naturalWidth/img.naturalHeight>pw/ph+0.01;box.className=long?'mled sc':'mled';"
         "if(long){box.style.setProperty('--w',box.clientWidth+'px');box.style.setProperty('--d',((pw+img.naturalWidth)/60)+'s')}};"
         "function later(){clearTimeout(d);d=setTimeout(draw,400)}"
         "function mode(){var v=vesta();document.getElementById('dmd').hidden=v;document.getElementById('vb').hidden=!v;"
         "if(v){while(ta.value&&!vfit(ta.value))ta.value=ta.value.slice(0,-1);good=ta.value}draw()}"
         "ta.oninput=function(){if(vesta()){if(vfit(ta.value))good=ta.value;else ta.value=good}later()};"
         "f.elements.font.onchange=draw;f.elements.size.onchange=draw;"
         "Array.prototype.forEach.call(f.elements.as,function(r){r.onchange=mode});"
         "function csel(b,m,n){var cb=document.getElementById(b),cm=document.getElementById(m);"
         "cb.onclick=function(){cm.hidden=!cm.hidden};"
         "Array.prototype.forEach.call(cm.children,function(o){o.onclick=function(){f.elements[n].value=o.dataset.v;"
         "cb.children[0].style.background=o.dataset.c;cb.children[1].textContent=o.textContent;cm.hidden=true;draw()}})}"
         "csel('cb','cm','colour');csel('vcb','vcm','vcolour');"
         // the board's own clock, in minutes after midnight, so that a time that has passed today means tomorrow
         "var clock=");
  h += String(tn.tm_hour * 60 + tn.tm_min);
  h += F(",t0=Date.now(),wh=f.elements.when,at=f.elements.at_t,day=f.elements.at_day;"
         "function past(){var m=/^(\\d+):(\\d+)/.exec(at.value);return m&&m[1]*60+ +m[2]<=clock+(Date.now()-t0)/60000}"
         "function when(){[].forEach.call(f.querySelectorAll('.w-in,.w-at'),function(l){l.classList.toggle('hide',l.className.indexOf('w-'+wh.value)<0)});"
         "at.required=wh.value=='at';if(day.value=='0'&&past())day.value='1'}"
         "wh.onchange=day.onchange=when;at.onchange=function(){day.value=past()?'1':'0'};when();"
         "function open(){if(!f.reportValidity())return;when();sheet.hidden=false;shade.hidden=false}"
         "function now(){if(!f.reportValidity())return;f.elements.when.value='now';f.requestSubmit?f.requestSubmit():f.submit()}"
         "b.onpointerdown=function(){held=false;clearTimeout(t);t=setTimeout(function(){held=true;b.textContent='Schedule'},500)};"
         "b.onpointerup=function(){clearTimeout(t);if(held){held=false;b.textContent='Send now';open()}else now()};document.getElementById('sl').onclick=open;"
         "b.onpointerleave=b.onpointercancel=function(){clearTimeout(t);held=false;b.textContent='Send now'};"
         "b.oncontextmenu=function(){return false};"
         "b.onkeydown=function(e){if(e.key=='Enter'||e.key==' '){e.preventDefault();now()}};"
         "var help=document.getElementById('hs');"
         "document.getElementById('hi').onclick=function(){help.hidden=false;shade.hidden=false};"
         "document.getElementById('hc').onclick=shade.onclick=function(){sheet.hidden=help.hidden=shade.hidden=true};"
         "mode()})()</script>");
  server.send(200, "text/html", h + pageFoot());
}
void handleMessageSend() {
  if (!adminOk()) return;
  String text = server.arg("text"); text.trim(); text = text.substring(0, WM_MAX_TEXT);
  if (!wmPrepare(text, false).length()) { redirectTo("/message"); return; }
  uint32_t editId = strtoul(server.arg("edit").c_str(), nullptr, 10);
  bool later = server.arg("when") == "in" || server.arg("when") == "at";
  if (later && !timeValid()) { redirectTo("/message?clock=1"); return; }      // a time to send it at cannot be worked out yet
  uint32_t at = sendTime();
  if (server.arg("as") == "vesta") {             // as a Vestaboard (2.6.0)
    if (!vbFits(text)) { redirectTo("/message"); return; }
    WSched v; v.flap = server.arg("flap") == "1"; v.strat = wmIndex(server.arg("strategy"), VB_STRAT_KEY, VB_STRATS, 0); v.vcol = colRead(server.arg("vcolour"), VB_COL_KEY, VB_COLS, 0);
    int vmin = constrain((int)server.arg("vmin").toInt(), 1, 999);
    wmSetAs = 1; flipEffect = v.flap; vbSetStrat = v.strat; vbSetCol = v.vcol; holdMin = vmin; saveSettings(); saveFeatures();
    v.id = v.at = 0; v.holdS = (uint32_t)vmin * 60UL; v.text = text; v.font = wmSetFont; v.size = wmSetSize; v.col = wmSetCol; v.as = 1;
    if (later) {
      if (!addWaiting(text, wmSetFont, wmSetSize, wmSetCol, (uint32_t)vmin * 60UL, at, editId, &v)) { redirectTo("/message?full=1"); return; }
      redirectTo("/message/scheduled"); return;
    }
    if (editId) cancelWaiting(editId);
    logEvent("Message from the web page (as Vestaboard)");
    showVestaMessage(text, v.flap, v.strat, v.vcol, (uint32_t)vmin * 60UL);
    redirectHome(); return;
  }
  int font = wmIndex(server.arg("font"), WM_FONT_KEY, WM_FONTS, 1), size = wmIndex(server.arg("size"), WM_SIZE_KEY, WM_SIZES, 1), col = colRead(server.arg("colour"), WM_COL_KEY, WM_COLS, 2);
  String unit = server.arg("hold_unit");
  int holdU = unit == "hours" ? 1 : unit == "forever" ? 2 : 0, n = constrain((int)server.arg("hold_n").toInt(), 1, 999);
  uint32_t holdS = holdU == 2 ? 0 : (uint32_t)n * (holdU == 1 ? 3600UL : 60UL);
  wmSetAs = 0; wmSetFont = font; wmSetSize = size; wmSetCol = col; wmHoldN = n; wmHoldUnit = holdU; saveFeatures();
  if (later) {
    if (!addWaiting(text, font, size, col, holdS, at, editId)) { redirectTo("/message?full=1"); return; }
    redirectTo("/message/scheduled"); return;
  }
  if (editId) cancelWaiting(editId);
  logEvent("Message from the web page");
  showWebMessage(text, font, size, col, holdS);
  redirectHome();
}
void handleMessagePreview() {        // still: the panel itself. Scrolling: the whole line (crop=1: only its start)
  if (!adminOk()) return;
  if (server.arg("as") == "vesta") {           // the 3 x 15 tiles as the panel will show them
    uint8_t b[ROWS][COLS]; textToBoard(server.arg("t").substring(0, WM_MAX_TEXT), b);
    int vcol = colRead(server.arg("c"), VB_COL_KEY, VB_COLS, 0), stride = (W + 7) / 8;
    std::vector<uint8_t> bits(stride * H, 0);
    for (int r = 0; r < ROWS; r++) for (int c = 0; c < COLS; c++) {
      uint8_t code = b[r][c]; const uint8_t* g = GLYPH[code < 63 ? code : 0];
      int gx = OX + c * CW + (CW - 1 - 5) / 2, gy = OY + r * CH + (CH - 1 - 7) / 2;
      for (int col = 0; col < 5; col++) for (int row = 0; row < 7; row++)
        if (g[col] >> row & 1) bits[(gy + row) * stride + (gx + col) / 8] |= 0x80 >> ((gx + col) & 7);
    }
    uint8_t red, green; colLevels(vcol, VB_COL_PAL, red, green);
    sendBmp1(bits.data(), W, stride, red, green);
    return;
  }
  int font = wmIndex(server.arg("f"), WM_FONT_KEY, WM_FONTS, 1), size = wmIndex(server.arg("z"), WM_SIZE_KEY, WM_SIZES, 1), col = colRead(server.arg("c"), WM_COL_KEY, WM_COLS, 2);
  WLayout l = wmLayout(server.arg("t").substring(0, WM_MAX_TEXT), font, size);
  int w = l.scroll && !server.hasArg("crop") ? constrain(l.stripW, W, WM_STRIP_MAX) : W, stride = (w + 7) / 8;
  std::vector<uint8_t> bits(stride * H, 0);
  wmBits = bits.data(); wmBitsW = w; wmBitsStride = stride; wmPlot = wmPlotBits;
  wmDraw(l, font, size, 0, w);
  wmBits = nullptr;
  uint8_t red, green; colLevels(col, WM_COL_PAL, red, green);
  sendBmp1(bits.data(), w, stride, red, green);
}
String whenText(uint32_t at) {
  time_t a = at, n = time(nullptr), tm_ = n + 86400; struct tm ta, tn, tt; localtime_r(&a, &ta); localtime_r(&n, &tn); localtime_r(&tm_, &tt);
  char day[8], hm[8]; strftime(day, sizeof(day), "%a", &ta); strftime(hm, sizeof(hm), "%H:%M", &ta);
  bool today = ta.tm_yday == tn.tm_yday && ta.tm_year == tn.tm_year, tomorrow = ta.tm_yday == tt.tm_yday && ta.tm_year == tt.tm_year;
  return String(today ? "Today" : tomorrow ? "Tomorrow" : day) + " " + hm;
}
String holdText(uint32_t holdS) {
  if (!holdS) return "until changed";
  if (holdS % 3600 == 0) return "for " + String(holdS / 3600) + (holdS == 3600 ? " hour" : " hours");
  return "for " + String(holdS / 60) + (holdS == 60 ? " minute" : " minutes");
}
void handleScheduledPage() {
  if (!adminOk()) return;
  String h = oneHead("Scheduled messages", "/", "/message", "Display a message");
  for (auto& m : wmWaiting) {
    String q = m.as ? "as=vesta&t=" + urlEncode(m.text) + "&c=" + urlEncode(colKey(m.vcol, VB_COL_KEY))
                    : "t=" + urlEncode(m.text) + "&f=" + WM_FONT_KEY[m.font] + "&z=" + WM_SIZE_KEY[m.size] + "&c=" + urlEncode(colKey(m.col, WM_COL_KEY)) + "&crop=1";
    h += "<div class=sched><div class=l><img style='aspect-ratio:128/32' src='/message/preview.bmp?" + q + "' alt=\"" + esc(m.text) + "\"><small>" + whenText(m.at) +
         " &middot; " + holdText(m.holdS) + "</small></div><a class='btn alt' href='/message?edit=" + String(m.id) + "'>Edit</a>"
         "<form method=post action=/message/cancel><input type=hidden name=id value=" + String(m.id) + "><button class=bad>Remove</button></form></div>";
  }
  if (!wmWaiting.size()) h += F("<div class=note>None waiting</div>");
  server.send(200, "text/html", h + undoBar('w') + pageFoot());
}
void handleMessageCancel() {
  if (!adminOk()) return;
  uint32_t id = strtoul(server.arg("id").c_str(), nullptr, 10); int i = waitingIndex(id);
  if (i >= 0) { undoSet('w', "Message", "/message/scheduled"); undo.msg = wmWaiting[i]; cancelWaiting(id); }
  redirectTo("/message/scheduled");
}
// ---- Settings ----
String thingsToLookAt(int n) { return n ? String(n) + (n == 1 ? " thing" : " things") + " to look at" : String("No problems found"); }
const int INST_FONT_N = 6;
void handleSettingsPage() {
  if (!adminOk()) return;
  String h = oneHead("Settings", "/settings") + "<div class='stack eight'>" +
             wrapRow(IC_CLOCK, "Clock setup", clockSummary(), "/display/clock") +
             wrapRow(IC_MINI, "Mini clock setup", alwaysClock ? (!clockLarge ? "Regular" : clockAdapt ? "Adaptive" : "Large") : "Off", "/settings/miniclock") +
             wrapRow(IC_SLIDE, "Board setup", "Brightness " + String(brightnessPct()) + "% &middot; Dark period " + (darkOn ? fmtHHMM(darkFrom) + " to " + fmtHHMM(darkTo) : String("off")), "/display") +
             wrapRow(IC_FILM, "Animation and font manager", String(animTotal) + " animations &middot; " + String(INST_FONT_N) + " fonts", "/files") +
             wrapRow(IC_LINK, "Wi-Fi settings", wifiUp() ? "Connected" : "Not connected", "/wifi") +
             wrapRow(IC_PULSE, "Diagnostics", displayPaused ? String("Paused") : thingsToLookAt(diagProblems().size()), "/diag") +
             navRow(IC_LOCK, "Board password", adminPass == ADMIN_PASS ? "Still the starting one" : "Set", "/settings/password", adminPass == ADMIN_PASS ? "st-bad" : "") + "</div>";
  server.send(200, "text/html", h + pageFoot());
}
// The small clock at the top right of feeds and animations
void handleMiniClockPage() {
  if (!adminOk()) return;
  String h = oneHead("Mini clock setup", "/settings", "/settings", "Settings", "", false) + "<div class=title>Mini clock setup <button type=button class=ibtn id=hi aria-label='About the mini clock'>" + svgIcon(IC_INFO) + "</button></div>" + miniPics() + "<div class=stack>" + switchRow("Show mini clock", "/settings/miniclock", "clock", alwaysClock, IC_MINI) +
             "</div><form method=post action=/settings/miniclock class=f><label><span>Mini clock size</span><select name=size><option value=0>Regular</option><option value=1" +
             (clockLarge && !clockAdapt ? " selected" : "") + ">Large</option><option value=2" + (clockAdapt ? " selected" : "") + ">Adaptive</option></select></label>" + colDrop("miniCol", "Mini clock colour", miniCol, "'size'") + sendButton() + "</form>";
  h += F("<div class=shade id=sh hidden></div><div class=sheet id=hs hidden><p>The mini clock is a small clock in the top right corner of the display. It keeps the time in view while feeds and animations are showing.</p>"
         "<p>Adaptive shows it large, and changes to regular on any screen where the top line would not fit beside it.</p>"
         "<button type=button class=wide id=hc>Close</button></div>"
         "<script>(function(){var d=document,s=d.getElementById('sh'),h=d.getElementById('hs');d.getElementById('hi').onclick=function(){s.hidden=h.hidden=false};"
         "d.getElementById('hc').onclick=s.onclick=function(){s.hidden=h.hidden=true}})()</script>");
  server.send(200, "text/html", h + pageFoot());
}
void handleMiniClockSave() {
  if (!adminOk()) return;
  bool flip = server.arg("k") == "clock";
  if (flip && already(alwaysClock)) { redirectTo("/settings/miniclock"); return; }
  if (flip) alwaysClock = !alwaysClock; else if (server.hasArg("size")) { miniSize(server.arg("size")); miniCol = colRead(server.arg("miniCol"), WM_COL_KEY, WM_COLS, miniCol); }
  feedsChanged();
  redirectTo("/settings/miniclock");
}
// ---- Diagnostics > Display tests: pick one, see what it should look like and how to fix a fault, start it ----
#define FIX_RIBBON "switch off, then push the ribbon cables fully in at both ends."
String testsAddress(int i) { return String("/settings/tests?t=") + DISPLAY_TESTS[i].key; }
void handleTestsPage() {
  if (!adminOk()) return;
  int cur = max(0, displayTestIndex(server.arg("t"))); unsigned long left = displayTestLeft();
  String h = oneHead("Display tests", "/settings", "/diag", "Diagnostics");
  h += "<img id=pv class=hpv style='aspect-ratio:128/32' src='/settings/tests/picture?t=" + String(DISPLAY_TESTS[cur].key) + "' alt='What the panel should show'>"
       "<div class=f><select name=t id=tt form=tf aria-label=Test>";
  for (int i = 0; i < DISPLAY_TEST_N; i++) h += String("<option value=") + DISPLAY_TESTS[i].key + (i == cur ? " selected>" : ">") + DISPLAY_TESTS[i].name + "</option>";
  h += "</select></div>";
  for (int i = 0; i < DISPLAY_TEST_N; i++) {
    String at = String(" data-t=") + DISPLAY_TESTS[i].key + (i == cur ? ">" : " hidden>");
    h += "<div class=tdet" + at + DISPLAY_TESTS[i].detects + "</div><div class=tfix" + at;
    if (i == 0) h += F("To fix: switch off, push the ribbon cables fully in at both ends, and check the power leads. Dead pixels can only be fixed by replacing the panel.");
    else if (i == 1) h += F("To fix: " FIX_RIBBON " If that doesn't help, try a new ribbon cable.");
    else if (i == 2) h += String(F("To fix: " FIX_RIBBON " If that doesn't help, try the other Signal timing, then the lowest Signal speed."
                            "<form method=post action=/settings/tests data-whole class=tset><input type=hidden name=a value=set><input type=hidden name=t value=vertical><div class=tline>")) +
                          timingSelect() + speedSelect() + F("<button class='send sv'>Save</button></div></form><div class=tsm>Save restarts the board (about 20 seconds).</div>");
    else h += F("To fix missing dim areas: " FIX_RIBBON "<div class=tnx>To fix flickering: check the power leads and the power supply.</div>");
    h += "</div>";
  }
  h += String("<form method=post action=/settings/tests id=tf><div class=actbar><button class='send") + (left ? " run' id=go name=a value=stop>Stop" : "' id=go name=a value=start>Start") + " test</button></div></form>";
  h += F("<style>.tdet{margin:8px 0 0}.tfix{color:var(--dim);margin:10px 0 0}.tfix[hidden],.tdet[hidden]{display:none}.tset{margin:12px 0 0}"
         ".tline{display:flex;gap:8px;align-items:flex-end}.tline label{flex:1;min-width:0;margin:0}.tline label span{display:block;font-size:13px}"
         ".tline select{width:100%;height:44px;color:var(--text)}.tline button.send{flex:0 0 84px;width:auto;height:44px;min-height:44px;padding:0;font-size:17px;border-radius:8px}"
         ".tsm{font-size:14px;margin-top:8px}.tnx{margin-top:8px}#tt{width:100%;min-height:44px}"
         "#pv{width:min(95vw,60dvh);margin-left:50%;margin-right:0;transform:translateX(-50%)}#go{background:#1f8a3b;color:#fff}#go.run{background:#b3261e}"
         "@media(max-height:680px){.tdet{margin-top:6px}.tfix{margin-top:8px}.tset{margin-top:8px}}"
         "@media(max-height:640px){.one main{padding-top:2px}#pv{width:56vw;margin-top:2px;margin-bottom:6px}.tdet,.tfix{font-size:14px;line-height:1.3;margin-top:5px}.tset{margin-top:5px}"
         ".tsm{font-size:13px;margin-top:4px}.tline select,.tline button.send,#tt{height:40px;min-height:40px}}</style>");
  h += "<script>(function(){var tt=document.getElementById('tt'),pv=document.getElementById('pv'),go=document.getElementById('go'),run='" + (left ? diagTestKey : String("")) + "',end=Date.now()+" + String(left) + ",was='';";
  h += "function show(){var k=tt.value,left=end-Date.now();if(run&&left<=0){run='';go.className='send';go.value='start';go.textContent='Start test'}"
       "var u='/settings/tests/picture?t='+k+(run==k&&k=='colours'?'&n='+Math.floor((" + String(TEST_MS) + "-left)/" + String(TEST_STEP_MS) + "):'');if(u!=was){if(was||run)pv.src=u;was=u}";
  h += F("[].forEach.call(document.querySelectorAll('[data-t]'),function(e){e.hidden=e.dataset.t!=k})}"
         "tt.onchange=show;show();if(run)setInterval(show,250)})()</script>");
  server.send(200, "text/html", h + pageFoot());
}
void handleTestsPicture() {      // what a test should look like; n: which of the colours
  if (!adminOk()) return;
  int i = displayTestIndex(server.arg("t")), n = constrain((int)server.arg("n").toInt(), 0, 2);
  if (i < 0) { server.send(404, "text/plain", ""); return; }
  std::vector<uint8_t> dots(W * H); uint8_t r, g;
  for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) { testDot(i, n, x, y, r, g); dots[y * W + x] = (r & 0xF0) | (g >> 4); }
  sendLevelsBmp(dots.data());
}
void handleTestsDo() {
  if (!adminOk()) return;
  int i = displayTestIndex(server.arg("t")); String a = server.arg("a"), here = testsAddress(max(0, i));
  if (a == "stop") { if (displayTestLeft()) { testActive = false; diagTestKey = ""; showCurrent(); } }
  else if (a == "start" && i >= 0) startDisplayTest(i);
  else if (a == "set" && i == 2 && takeTiming()) {
    saveSettings();
    server.send(200, "text/html", pageHead("Restarting", "/settings", true, "<meta http-equiv=refresh content='20;url=" + here + "'>", true) +
                                  "<div class=title>Restarting</div><p>Restarting with the new setting(s)</p>" + pageFoot());
    restartPending = true; restartAt = millis() + 1000;
    return;
  }
  redirectTo(here.c_str());
}
void handleSystemPage() {
  if (!adminOk()) return;
  String h = oneHead("Pause, restart or shut down", "/settings", "/diag", "Diagnostics") + "<form method=post action=/system class=acts data-whole><input type=hidden name=back value=/settings/system>";
  h += displayPaused ? "<button class=alt name=a value=resume>Resume display</button>" : "<button class=alt name=a value=pause>Pause display</button>";
  h += F("<button class=alt name=a value=restart onclick=\"return confirm('Restart the board?')\">Restart</button>"
         "<button class=bad name=a value=shutdown onclick=\"return confirm('Shut down? Switch the power off and on to start it again.')\">Shut down</button></form>");
  server.send(200, "text/html", h + pageFoot());
}

// ---------------- Animation and font manager ----------------
// This board never writes its card, so there is nothing to add or delete here: what is on it, and the fonts.
const int ANIMS_PER_PAGE = 6;
void handleFilesPage() {
  if (!adminOk()) return;
  String h = oneHead("Animation and font manager", "/settings", "/settings", "Settings") + "<div class=stack>" +
             navRow(IC_FILM, "Installed animations", sdOk ? String(animTotal) + (animTotal == 1 ? " animation" : " animations") : String("No card found"), "/files/animations", sdOk ? "" : "st-bad") +
             navRow(IC_FONT, "Installed fonts", String(INST_FONT_N) + " fonts", "/files/fonts") + "</div>";
  server.send(200, "text/html", h + pageFoot());
}
void handleAnimationsPage() {
  if (!adminOk()) return;
  String q;                                         // search words: letters, digits, space, _ and - only
  { String raw = server.arg("q"); for (size_t i = 0; i < raw.length() && q.length() < 30; i++) { char c = raw[i]; if (c >= 'a' && c <= 'z') c -= 32; if ((c >= 'A' && c <= 'Z') || isDigit(c) || c == ' ' || c == '_' || c == '-') q += c; } q.trim(); }
  int page = constrain((int)server.arg("p").toInt(), 0, 9999);
  String qUrl = q; qUrl.replace(" ", "%20");
  String h = oneHead("Installed animations", "/settings", "/files", "Animation and font manager");
  if (!sdOk) h += F("<p>No card with animations was found.</p>");
  else {
    String rows; int matches = 0;
    eachAnimation([&](int index, bool on, const String& name) {
      String up = name; up.toUpperCase();
      if (q.length() && up.indexOf(q.c_str()) < 0) return true;
      if (matches >= page * ANIMS_PER_PAGE && matches < (page + 1) * ANIMS_PER_PAGE)
        rows += "<div class=srow style='min-height:52px;padding:3px 0'><span class=tx><b>" + esc(name) + "</b><span>No. " + String(index) + (on ? "" : " &middot; switched off on the card") + "</span></span>"
                "<form method=post action=/play><input type=hidden name=a value=" + String(index) + "><input type=hidden name=back value=\"/files/animations?p=" + String(page) + "&amp;q=" + qUrl +
                "\"><button class=alt style='margin:0'>Play</button></form></div>";
      matches++;
      return true;
    });
    int pages = (matches + ANIMS_PER_PAGE - 1) / ANIMS_PER_PAGE;
    if (matches && page >= pages) { redirectTo(("/files/animations?p=" + String(pages - 1) + "&q=" + qUrl).c_str()); return; }
    h += "<style>.one main{padding-bottom:78px}</style><form method=get action=/files/animations class=row style='flex-wrap:nowrap;margin-bottom:6px'><input name=q placeholder='Part of a name' value=\"" + esc(q) + "\" style='flex:1 1 auto;min-width:0'>"
         "<button class=alt style='margin:0'>Search</button></form>";
    if (!matches) h += q.length() ? "<p>No animation has \"" + esc(q) + "\" in its name.</p>" : String("<p>No animations could be read from the card.</p>");
    else {
      if (pages > 1) {
        for (int i = matches; i < (page + 1) * ANIMS_PER_PAGE; i++) rows += "<div class='srow pad' style='min-height:52px;padding:3px 0'></div>";
        rows += pager("/files/animations?q=" + qUrl + "&amp;", page, pages - 1);
      }
      h += "<div class=stack>" + rows + "</div>";
    }
  }
  server.send(200, "text/html", h + pageFoot());
}
void handleFontsPage() {           // the fonts for the clock and for messages, once each, by name
  if (!adminOk()) return;
  static const char* const ROW[INST_FONT_N][2] = {
    {"Run", "/display/clock/preview.bmp?f=run&amp;z=18&amp;c=amber&amp;h=1"}, {"Bold", "/display/clock/preview.bmp?f=bold&amp;z=18&amp;c=amber&amp;h=1"},
    {"Classic", "/message/preview.bmp?t=CLASSIC&amp;f=classic&amp;z=medium&amp;c=amber"}, {"Arcade", "/message/preview.bmp?t=Arcade&amp;f=arcade&amp;z=medium&amp;c=amber"},
    {"Silkscreen", "/message/preview.bmp?t=Silkscreen&amp;f=silkscreen&amp;z=medium&amp;c=amber"}, {"Terminal", "/message/preview.bmp?t=Terminal&amp;f=terminal&amp;z=medium&amp;c=amber"}};
  String h = oneHead("Installed fonts", "/settings", "/files", "Animation and font manager") + "<div class=stack>";
  for (auto& r : ROW) h += String("<div class=srow><span class=tx><b>") + r[0] + "</b></span><img src=\"" + r[1] + "\" alt='' width=192 height=48 style='image-rendering:pixelated;background:#000;border:1px solid var(--line);border-radius:4px'></div>";
  server.send(200, "text/html", h + "</div>" + pageFoot());
}

// ---------------- Wi-Fi ----------------
String cleanHost(const String& in) {        // letters, digits and hyphens, as a network name must be
  String o;
  for (size_t i = 0; i < in.length() && o.length() < 30; i++) {
    char c = in[i]; if (c >= 'A' && c <= 'Z') c += 32;
    if ((c >= 'a' && c <= 'z') || isDigit(c) || (c == '-' && o.length())) o += c;
  }
  while (o.length() && o[o.length() - 1] == '-') o = o.substring(0, o.length() - 1);
  return o.length() ? o : String(DEFAULT_HOSTNAME);
}
// 2.8.0: a menu of short pages. They all send their form to /wifi. Only about Wi-Fi since 2.13.0.
void handleWifiPage() {
  if (!adminOk()) return;
  String h = oneHead("Wi-Fi settings", "/settings", "/settings", "Settings") + "<div class=stack>" +
             navRow(IC_LINK, "Network", wifiUp() ? esc(WiFi.SSID()) : String("Not connected"), "/wifi/network", wifiUp() ? "" : "st-bad") +
             navRow(IC_SERVER, "Name on the network", esc(hostName) + ".local", "/wifi/name") + "</div>";
  server.send(200, "text/html", h + pageFoot());
}
String wifiHead(const char* title) { return oneHead(title, "/settings", "/wifi", "Wi-Fi settings"); }
const char* const WIFI_FORM = "<form method=post action=/wifi class=wform>";
String wifiSave(const char* a, const char* label) { return String("<div class=actbar><button class='send") + (strcmp(label, "Save") ? "" : " sv") + "' name=a value=" + a + ">" + label + "</button></div></form>"; }
void handleWifiNetwork() {
  if (!adminOk()) return;
  String h = wifiHead("Network");
  h += kv("Wi-Fi", wifiUp() ? esc(WiFi.SSID()) : String("<span class=bad-t>Not connected</span>"));
  if (wifiUp()) h += kv("Signal", String(WiFi.RSSI()) + " dBm");
  h += kv("IP address", WiFi.localIP().toString()) + kv("Name", esc(hostName) + ".local");
  h += String("<div class=note>To join a different Wi-Fi, open the setup hotspot<details class=inf><summary aria-label='More information'>i</summary><div>"
              "The board keeps its Wi-Fi until you pick a new one. The hotspot also opens by itself if the Wi-Fi is missing for 3 minutes, or when the BOOT button on the ESP32 "
              "is held for 5 seconds (that also forgets the Wi-Fi).</div></details></div>") + WIFI_FORM;
  h += "<div class=actbar><button class=send name=a value=hotspot onclick=\"return confirm('Open the setup hotspot? Join it from a phone to pick a new Wi-Fi network.')\">Open the setup hotspot</button></div></form>";
  server.send(200, "text/html", h + pageFoot());
}
void sendPasswordPage(const String& msg) {
  String h = oneHead("Board password", "/settings", "/settings", "Settings");
  if (msg.length()) h += "<div class='banner warn'><b>" + esc(msg) + "</b></div>";
  h += "<p>For signing in to these pages. It is not your Wi&#8209;Fi password.</p><p>User name: <b>admin</b></p><form method=post action=/settings/password class=wform>" +
       pwField("p1", "New board password", "new-password", 14) + pwField("p2", "Type it again", "new-password", 14) +
       "<div class=note>At least 6 characters. Changing it signs out every device and restarts the board.</div>"
       "<div class=actbar><button class=wide form=sout>Sign out</button><button class=send>Change board password</button></div></form>"
       "<form method=post action=/logout id=sout></form>";
  server.send(200, "text/html", h + pageFoot());
}
void handlePasswordPage() { if (!adminOk()) return; sendPasswordPage(""); }
void handlePasswordSave() {
  if (!adminOk()) return;
  String bad = passwordProblem(server.arg("p1"), server.arg("p2"));
  if (bad.length()) { sendPasswordPage(bad); return; }
  adminPass = server.arg("p1"); saveCredentials(); forgetSessions();
  logEvent("Board password changed");
  sendMsg("Board password changed", "<p><b>Board password changed.</b> The board is restarting. You will be asked to sign in again: user name admin and the new board password.</p>", 12, "/login");
  restartPending = true; restartAt = millis() + 1000;
}
void handleWifiName() {
  if (!adminOk()) return;
  String h = wifiHead("Name on the network") + WIFI_FORM + "<p><input name=host size=16 value=\"" + esc(hostName) + "\"> <b>.local</b></p><div class=note>The board restarts to take the new name.</div>" + wifiSave("host", "Save");
  server.send(200, "text/html", h + pageFoot());
}
void handleWifiSave() {
  if (!adminOk()) return;
  String a = server.arg("a");
  if (a == "hotspot") {
    setupByHand = true; startSetupAP();
    sendMsg("Wi-Fi setup", "<p>The setup hotspot <b>TurboDMD-Setup</b> is open. Join that network on your phone and the setup page opens (or go to http://192.168.4.1).</p>");
    return;
  }
  if (a == "host") {
    String name = cleanHost(server.arg("host"));
    if (name != hostName) {
      hostName = name; saveFeatures(); logEvent("Network name changed to " + hostName + ".local");
      sendMsg("Name changed", "<p>The name is now <b>" + esc(hostName) + ".local</b>. The board is restarting. Its IP address has not changed.</p>", 20, "/wifi");
      restartPending = true; restartAt = millis() + 1000; return;
    }
  }
  redirectTo("/wifi");
}

// Setup hotspot pages (only while the hotspot is open, no board password: nobody could sign in yet)
String networkOptions() {
  String o; int n = WiFi.scanNetworks();
  std::vector<String> seen;
  for (int i = 0; i < n; i++) {
    String s = WiFi.SSID(i); if (!s.length() || std::find(seen.begin(), seen.end(), s) != seen.end()) continue;
    seen.push_back(s); o += "<option value=\"" + esc(s) + "\">" + esc(s) + " (" + String(WiFi.RSSI(i)) + " dBm)</option>";
  }
  return o;
}
void sendSetup(const String& msg) {
  String h = pageHead("Wi-Fi setup", "", false);
  if (msg.length()) h += "<div class='banner warn'><b>" + esc(msg) + "</b></div>";
  h += "<form method=post action=/setup class=card><label>Your home Wi-Fi network <select name=ssid><option value=''>choose...</option>" + networkOptions() + "</select></label><br>"
       "<label>or type its name <input name=ssid2 size=20></label><br>" + pwField("pass", "Wi-Fi password", "off", 20) + "<br>";
  if (wifiSsid.length()) h += pwField("cur", "Current board password", "current-password") + "<br><small>Needed because this board is already set up.</small><br>";
  h += pwField("apass", "New board password", "new-password", 16) +
       " <small>(at least 6 characters; user name admin; leave empty to keep the current one)</small><br><button class=big>Join</button></form>";
  server.send(200, "text/html", h + pageFoot(false));
}
void handleSetup() { if (!apMode) { redirectHome(); return; } sendSetup(""); }
void handleSetupSave() {
  if (!apMode) { redirectHome(); return; }
  if (wifiSsid.length() && server.arg("cur") != adminPass) { sendSetup("Wrong board password."); return; }
  String ssid = server.arg("ssid2"); ssid.trim(); if (!ssid.length()) ssid = server.arg("ssid");
  if (!ssid.length()) { sendSetup("Pick a network first."); return; }
  String np = server.arg("apass");
  if (np.length()) {
    String bad = passwordProblem(np, np);
    if (bad.length()) { sendSetup(bad); return; }
  }
  wifiSsid = ssid; wifiPass = server.arg("pass");
  if (np.length()) { adminPass = np; forgetSessions(); }
  saveCredentials(); setSetupDone(true);
  sendMsg("Joining", "<p>Saved. The board restarts and joins <b>" + esc(ssid) + "</b>. Reconnect your phone to your home Wi-Fi network, then open the address the panel shows: <b>http://" + esc(hostName) +
                     ".local</b>. If it can't join, the TurboDMD-Setup hotspot comes back after a few minutes: try once more.</p>");
  restartPending = true; restartAt = millis() + 1500;
}
void handleNotFound() {
  if (apMode) { server.sendHeader("Location", "http://192.168.4.1/setup"); server.send(302); return; }   // captive portal
  if (!adminOk()) return;
  server.send(404, "text/html", pageHead("Not found") + "<p>No page here. <a href=/>Home</a></p>" + pageFoot());
}

// ---------------- Updates ----------------
// The page asks the board to look for a new version when it opens and every 30 seconds while it stays
// open (/api/firmware). Updates still install by themselves as before; a .bin file can still be
// uploaded by hand at /update (linked only from /revert).
// What the page lists for a release: the feed gives one line per change.
bool updSummary(const String& notes, std::vector<String>& lines) {
  bool more = false; lines.clear();
  String n = notes; n.replace("\r", "");
  int start = 0;
  while (start <= (int)n.length()) {
    int e = n.indexOf('\n', start); if (e < 0) e = n.length();
    String ln = n.substring(start, e); ln.trim();
    if (ln.startsWith("- ") || ln.startsWith("* ")) { ln = ln.substring(2); ln.trim(); }
    String low = ln; low.toLowerCase(); if (low.endsWith(".")) low = low.substring(0, low.length() - 1);
    if (low == "and other changes") more = true; else if (ln.length()) lines.push_back(ln);
    start = e + 1;
  }
  if (lines.size() == 1 && lines[0].length() > 60) {           // a feed from before 2.6.0: one long line
    String one = lines[0]; lines.clear(); int s = 0;
    while (s <= (int)one.length()) { int e = one.indexOf(';', s); if (e < 0) e = one.length(); String x = one.substring(s, e); x.trim(); if (x.length()) lines.push_back(x); s = e + 1; }
  }
  if (lines.size() > 4) { more = true; lines.resize(4); }
  for (auto& ln : lines) if (ln.length() > 60) { ln = ln.substring(0, 57); int sp = ln.lastIndexOf(' '); if (sp > 20) ln = ln.substring(0, sp); ln += "..."; }
  return more;
}
void handleUpdatesPage() {
  if (!adminOk()) return;
  String h = pageHead("Firmware update", "/updates", true, "", true, false);
  h += F("<div class=title>Firmware update</div><div class=urow>Firmware version <b>" FW_VERSION "</b> installed</div>"
         "<style>.wnew{color:var(--dim);font-size:14px;margin-top:-10px}.wnew+.ulist{margin:4px 0 16px;font-size:15px;line-height:1.5}#fw>.ucheck,#fw>.uok{margin-top:0}"
         "@media(max-height:660px){.wnew{font-size:13px}.wnew+.ulist{margin:2px 0 6px;font-size:13px;line-height:1.3}#fw .ulist{font-size:13px;line-height:1.3;margin-top:5px;margin-bottom:0}#fw .uup{padding:6px 12px;font-size:15px}#fw .umore{font-size:13px;line-height:1.3;margin-top:0}}</style>"
         "<div class=wnew>What's new</div><ul class=ulist>");
  for (auto w : WHATS_NEW) h += String("<li>") + w + "</li>";
  h += F("</ul><div id=fw><div class=ucheck>Checking for updates... please wait</div></div>"
         "<form method=post action=/updates class=actbar id=fwb hidden><button class=send name=a value=install>Update now</button></form>"
         "<script>(function(){var box=document.getElementById('fw'),btn=document.getElementById('fwb'),last='',wait=false;"
         "function el(tag,cls,text){var e=document.createElement(tag);if(cls)e.className=cls;if(text)e.textContent=text;return e}"
         "function show(d){var k=JSON.stringify(d);if(k==last)return;last=k;box.textContent='';btn.hidden=!d.available;"
         "if(d.available){var l=el('div','uup','Firmware version ');l.appendChild(el('b','',d.available));l.appendChild(document.createTextNode(' available - please update now'));box.appendChild(l);"
         "if(d.lines.length){var u=el('ul','ulist');d.lines.forEach(function(t){u.appendChild(el('li','',t))});box.appendChild(u)}"
         "if(d.more)box.appendChild(el('div','umore','and other changes'));"
         "if(d.earlier)box.appendChild(el('div','umore','Also includes all earlier updates'))}"
         "else if(d.error)box.appendChild(el('div','uok st-bad',d.error));"
         "else box.appendChild(el('div','uok','Your board is running the latest firmware version'))}"
         "function ask(){if(wait||document.hidden)return;wait=true;fetch('/api/firmware',{cache:'no-store'}).then(function(r){if(!r.ok)throw 0;return r.json()})"
         ".then(function(d){wait=false;show(d)}).catch(function(){wait=false;if(!last)show({available:'',error:'Could not check for updates'});last=''})}"
         "ask();setInterval(ask,30000)})()</script>");
  server.send(200, "text/html", h + pageFoot());
}
// True when the newest version is not the only one this board has missed. Counted from the releases the
// feed lists, because a version number can be skipped. The newest holds them all.
bool updMissedEarlier() {
  if (!updAvail) return false;
  for (auto& r : previousReleases) if (cmpVersion(r.version, FW_VERSION) > 0 && cmpVersion(r.version, updLatest) < 0) return true;
  return false;
}
// Looks for a new version now (once for several open pages) and says what there is
void handleApiFirmware() {
  if (!adminOk()) return;
  if (!updAsked || millis() - updAskedAt >= 20000UL) checkForUpdate();
  JsonDocument d; bool avail = updLatest.length() && updAvail;
  d["installed"] = FW_VERSION; d["available"] = avail ? updLatest.c_str() : "";
  JsonArray l = d["lines"].to<JsonArray>(); bool more = false;
  if (avail) { std::vector<String> lines; more = updSummary(updNotes, lines); for (auto& ln : lines) l.add(ln.c_str()); }
  d["more"] = more; d["earlier"] = avail && updMissedEarlier(); d["error"] = updErr.length() ? "Could not check for updates" : "";
  String out; serializeJson(d, out);
  server.sendHeader("Cache-Control", "no-store");
  server.send(200, "application/json", out);
}
void handleUpdatesDo() {
  if (!adminOk()) return;
  if (server.arg("a") == "install" && updAvail) {
    sendInstalling(updLatest);
    pendingBin = updBin; pendingMd5 = updMd5; pendingSha = updSha; if (skipVer == updLatest) setSkipVer("");
    installPending = true; installAt = millis() + 500; return;
  }
  redirectTo("/updates");
}

// ---------------- Go back to earlier software: /revert ----------------
// Linked from nowhere; the website's help gives the address. The other version is still on the board.
void handleRevertPage() {
  if (!adminOk()) return;
  String h = oneHead("Go back to earlier software", "") + "<form method=post action=/revert class='card rcard'><b>Previous version</b>";
  if (canSwitchBack()) {
    String prev = fwPrev.length() ? "version " + esc(fwPrev) : String("the previous version");
    h += "<div class=dim>Keeps your settings.</div><button class=bad name=a value=rollback onclick=\"return confirm('Revert to " + prev + " and restart?')\">Revert to " + prev + "</button>";
  } else h += otaPending ? "<div class=dim>This version has only just been installed. Try again in a minute.</div>" : "<div class=dim>There is no previous version on this board</div>";
  h += "</form><div class='card rcard'><b>Install a file by hand</b><div class=dim>For when an update can't be reached the usual way.</div><a class='btn alt' href=/update>Choose an update file</a></div>";
  server.send(200, "text/html", h + pageFoot());
}
void handleRevertDo() {
  if (!adminOk()) return;
  if (server.arg("a") == "rollback" && canSwitchBack() && switchBack()) {
    sendMsg("Reverting", "<p>Going back to the previous version and restarting...</p>", 20, "/updates");
    restartPending = true; restartAt = millis() + 1000; return;
  }
  redirectTo("/revert");
}

// ---------------- Diagnostics ----------------
void handleDiagPage() {
  if (!adminOk()) return;
  int n = diagProblems().size();
  String h = oneHead("Diagnostics", "/settings", "/settings", "Settings") + "<div class=stack>" +
             navRow(IC_GRID, "Display tests", "", "/settings/tests") +
             navRow(IC_DOC, "Status report", thingsToLookAt(n), "/diag/report", n ? "st-bad" : "") +
             navRow(IC_CHIP, "Display panel hardware", "128 x 32 &middot; 2 panels", "/settings/panel") +
             navRow(IC_POWER, "Pause, restart or shut down", displayPaused ? "Paused" : "", "/settings/system") + "</div>";
  server.send(200, "text/html", h + pageFoot());
}
// The box has everything. The email, which can't be long, has the problems, the main readings and the changed settings.
void handleReportPage() {
  if (!adminOk()) return;
  String h = oneHead("Status report", "/settings", "/diag", "Diagnostics") + "<style>.rnote{font-size:13px;line-height:1.35;flex:none}@media(max-height:640px){.rnote{font-size:12px;line-height:1.25}.rpage .plist{max-height:25%}}"
             "@media(min-width:600px){.rpage{height:calc(100dvh - 350px)}}</style><div class=rpage>";
  std::vector<String> probs = diagProblems();
  if (probs.empty()) h += "<p class=ok><b>No problems found</b></p>";
  else { h += "<ul class='problems plist'>"; for (auto& p : probs) h += "<li>" + esc(p) + "</li>"; h += "</ul>"; }
  h += "<textarea id=rep class=mono readonly aria-label='Status report'>";
  h += esc(diagReport());
  h += "\n";
  h += esc(exportSettings());
  h += "</textarea><div class='dim rnote'>Your Wi-Fi, board and broker passwords and your private keys are hidden. Your Wi-Fi name and location are included.</div>"
       "<div class=row><a class='btn alt' href=/diag.txt download=turbodmd-report.txt>Download</a>"
       "<button class=alt type=button onclick=\"rep.select();document.execCommand('copy')\">Copy</button></div></div><textarea id=short hidden readonly>";
  h += esc(emailReport(probs));
  h += "</textarea><div class=actbar><button class=send type=button onclick=sendRep()>Send report by email</button></div>"
       "<script>var rep=document.getElementById('rep');function sendRep(){location.href='mailto:" SUPPORT_EMAIL "?subject='+encodeURIComponent('" PRODUCT_NAME " ";
  h += boardId();
  h += " v" FW_VERSION "')+'&body='+encodeURIComponent('Describe the problem:\\n\\n\\n\\n---- report ----\\n'+document.getElementById('short').value)}</script>";
  server.send(200, "text/html", h + pageFoot());
}
void handleDiagTxt() {
  if (!adminOk()) return;
  server.sendHeader("Content-Disposition", "attachment; filename=turbodmd-report.txt");
  String r = diagReport(); r += "\n"; r += exportSettings();
  server.send(200, "text/plain", r);
}

// ---------------- About (Info before 2.8.0) ----------------
// The wording and the design are Paul's (2.16.0). Open-Meteo and Football-Data.org require their lines. The picture is the
// one from the splash screen; the page hides its "by" (the first 74 of its 480 dots).
void handleInfoPage() {
  if (!adminOk()) return;
  String h = oneHead("About", "/info", nullptr, "", "", false);
  h += F("<style>body{display:flex;flex-direction:column;min-height:100vh;min-height:100dvh}main{flex:1;width:100%;display:flex;flex-direction:column}.abt{text-align:center;font-size:14px;line-height:1.38}.abt p{margin:0 0 9px}.abt .n{font-size:20px;font-weight:800;margin:0}.abt .m{font-size:16px}.abt .h{color:var(--dim);font-size:12px;font-weight:700;letter-spacing:.08em;margin:12px 0 3px}.abt .c{font-size:13.5px}.abt b{margin-right:4px}.abt .v{font-size:12px;color:var(--dim);margin:1px 0}.abt .q{margin:52px 0 0}.mint{display:block;width:30vw;max-width:150px;margin:auto auto 0;padding-top:8px}.mint span{display:block;overflow:hidden}.mint img{display:block;width:118%;height:auto;margin-left:-18%;mix-blend-mode:lighten}.ver{text-align:center;font-size:12px;line-height:1.2;color:var(--dim);margin:5px 0 2px}@media(max-height:600px){.abt{line-height:1.3}.abt p{margin-bottom:6px}.abt .h{margin-top:7px}.abt .q{margin-top:22px}}@media(max-width:340px){.abt,.abt .c{font-size:12.5px}.abt .v,.ver{font-size:11px}}"
         // 2.17.0: the logo is four fifths of the page wide, or as wide as the text below leaves room for (496px is what
         // the page needs without it, and it is 4 times as wide as high); the text is spread down the page
         ":root{--lw:calc((100dvh - 496px)*4)}@media(max-height:600px){:root{--lw:46vw}}"
         ".one header .brand img{width:min(80vw,var(--lw));max-width:560px}.abt{flex:1;display:flex;flex-direction:column}.abt p{margin:0}"
         ".abt .n,.abt .m+p,.abt .m+p+p,.abt .h,.abt .h+.c+.c,.abt .q{margin-top:auto}.abt .m+p,.abt .m+p+p,.abt .h,.abt .h+.c+.c{padding-top:7px}.abt .h{padding-bottom:3px}"
         ".abt .q{padding-top:16px;margin-bottom:auto}.mint{margin-top:0;padding-top:6px}</style>"
         "<div class=abt><p class=n>TurboDMD</p><p class=v>Version " FW_VERSION "</p><p class=m><a href=https://www.mintysoft.co.uk/turbodmd>www.mintysoft.co.uk/turbodmd</a></p>"
         "<p>Developed by Paul Rubens (Mfresh)<br>with a little help from Claude</p>"
         "<p>Open source software under the <a href=https://github.com/Mintysoft2026/turbodmd/blob/main/LICENSE>GPL-3.0 licence</a></p>"
         "<p class=h>ACKNOWLEDGEMENTS</p><p class=c><b>CodeMan38</b> Press Start 2P font<br><b>Jason Kottke</b> Silkscreen font<br><b>Peter Hull</b> VT323 font</p>"
         "<p class=c>Weather data from <a href=https://open-meteo.com/>Open-Meteo.com</a> (<a href=https://creativecommons.org/licenses/by/4.0/>licence</a>)<br>Football data provided by the Football-Data.org API</p>"
         "<p class=q>For all enquiries and support contact<br><a href=mailto:" SUPPORT_EMAIL ">" SUPPORT_EMAIL "</a></p></div>"
         "<a class=mint href=https://www.mintysoft.co.uk><span><img src='/by.png?v=" FW_VERSION "' width=480 height=91 alt=MintySoft></span></a><div class=ver>&copy; 2026 Paul Rubens (Mfresh). Names and logos are <a href=https://github.com/Mintysoft2026/turbodmd/blob/main/BRANDING.md>protected</a>.</div>");
  server.send(200, "text/html", h + pageFoot());
}

// ---------------- setup / loop ----------------
void setup() {
  Serial.begin(115200);
  Serial.println(PRODUCT_NAME " v" FW_VERSION);
  loadSettings();
  loadFeatures();
  loadWaiting();
  checkOtaState();
  memset(board, 0, sizeof(board)); memset(shown, 0, sizeof(shown)); memset(seam, 0, sizeof(seam));

  HUB75_I2S_CFG::i2s_pins pins = {PIN_R1, PIN_G1, PIN_B1_UNUSED, PIN_R2, PIN_G2, PIN_B2_UNUSED,
                                  PIN_A, PIN_B, PIN_C, PIN_D, -1 /*E*/, PIN_LAT, PIN_OE, PIN_CLK};
  HUB75_I2S_CFG cfg(64, 32, 2, pins);
  cfg.double_buff = true;
  cfg.i2sspeed = (HUB75_I2S_CFG::clk_speed)(clkMHz * 1000000);
  cfg.clkphase = clkPhase;
  cfg.latch_blanking = latBlank;
  Serial.printf("Panel timing: %d MHz, clkphase %d, latch blanking %d\n", clkMHz, (int)clkPhase, latBlank);
  dma = new MatrixPanel_I2S_DMA(cfg);
  if (!dma->begin()) Serial.println("Panel driver failed to start");
  dma->setBrightness8(brightness);
  canvas.cp437(true);
  canvas.setTextWrap(false);
  drawLogo();

  SPI.begin(PIN_SD_SCK, PIN_SD_MISO, PIN_SD_MOSI, PIN_SD_CS);
  if (SD.begin(PIN_SD_CS, SPI, 20000000)) cardKind = KIND_TURBO;      // FAT card (never formatted by us)
  else if (openRunDmdCard()) cardKind = KIND_RUNDMD;                 // original Run-DMD card, read-only
  sdOk = cardKind != KIND_NONE;
  if (sdOk) loadAnimIndex();
  Serial.printf("SD %s, %d animations\n", cardText().c_str(), animTotal);

  pinMode(0, INPUT_PULLUP);   // BOOT button: hold 5 s to forget the Wi-Fi
  WiFi.mode(WIFI_STA);
  WiFi.setHostname(hostName.c_str());
  readCardWifi();
  connectSaved();
  applyTimezone();
  unsigned long t0 = millis();
  while (!WiFi.isConnected() && millis() - t0 < 20000) { delay(100); serviceImprov(); if (millis() - logoShownAt >= 5000 && millis() % 500 < 100) drawClock(); }
  if (WiFi.isConnected() && !wifiSsid.length()) {   // carried over from older firmware: remember it
    wifiSsid = WiFi.SSID(); wifiPass = WiFi.psk(); saveCredentials();
  }
  logEvent("Started v" FW_VERSION ", last restart: " + String(resetReasonText()));
  if (!WiFi.isConnected()) logEvent("Wi-Fi not connected after 20 s");
  { uint8_t mac[6]; WiFi.macAddress(mac); char id[20]; snprintf(id, sizeof(id), "runboard_%02x%02x%02x", mac[3], mac[4], mac[5]);
    devId = id; mqBase = String("turbodmd/") + (id + 9); mqOldBase = String("runboard/") + (id + 9); }
  MDNS.begin(hostName.c_str());
  MDNS.addService("http", "tcp", 80);

  loadSessions();
  const char* webHdrs[] = {"Cookie"};
  server.collectHeaders(webHdrs, 1);
  server.on("/family.css", HTTP_GET, handleCss);
  server.on("/logo.png", HTTP_GET, handleLogoPng);
  server.on("/by.png", HTTP_GET, handleByPng);
  server.on("/tabs.js", HTTP_GET, handleTabsJs);
  server.on("/apple-touch-icon.png", HTTP_GET, handleIcon180);
  server.on("/apple-touch-icon-precomposed.png", HTTP_GET, handleIcon180);
  server.on("/icon-192.png", HTTP_GET, handleIcon192);
  server.on("/manifest.webmanifest", HTTP_GET, handleManifest);
  server.on("/api/update", HTTP_GET, handleApiUpdate);
  server.on("/api/firmware", HTTP_GET, handleApiFirmware);
  server.on("/login", HTTP_GET, handleLoginPage);
  server.on("/login", HTTP_POST, handleLoginDo);
  server.on("/logout", HTTP_POST, handleLogout);
  server.on("/", HTTP_GET, handleHome);
  server.on("/display", HTTP_GET, handleDisplayPage);
  server.on("/display", HTTP_POST, handleDisplaySave);
  server.on("/display/dark", HTTP_GET, []() { redirectTo("/display"); });      // on Board setup since 2.9.0
  server.on("/display/clock", HTTP_GET, handleClockPage);
  server.on("/display/clock", HTTP_POST, handleClockSave);
  server.on("/feeds/preview.bmp", HTTP_GET, handleFeedPreview);
  server.on("/display/clock/preview.bmp", HTTP_GET, handleClockPreview);
  server.on("/preview.bmp", HTTP_GET, handlePreviewBmp);
  server.on("/what", HTTP_GET, []() { redirectTo("/display/order"); });        // What to display, before 2.8.0
  server.on("/message", HTTP_GET, handleMessagePage);
  server.on("/message", HTTP_POST, handleMessageSend);
  server.on("/message/preview.bmp", HTTP_GET, handleMessagePreview);
  server.on("/message/scheduled", HTTP_GET, handleScheduledPage);
  server.on("/message/cancel", HTTP_POST, handleMessageCancel);
  server.on("/settings", HTTP_GET, handleSettingsPage);
  server.on("/settings/miniclock", HTTP_GET, handleMiniClockPage);
  server.on("/settings/miniclock", HTTP_POST, handleMiniClockSave);
  server.on("/settings/splash", HTTP_GET, []() { redirectTo("/settings"); });      // its page in 2.3.0 to 2.22.0
  server.on("/settings/tests", HTTP_GET, handleTestsPage);
  server.on("/settings/tests", HTTP_POST, handleTestsDo);
  server.on("/settings/tests/picture", HTTP_GET, handleTestsPicture);
  server.on("/settings/system", HTTP_GET, handleSystemPage);
  server.on("/features", HTTP_GET, []() { server.sendHeader("Location", "/feeds"); server.send(303); });   // its name before 2.2.0
  server.on("/feeds", HTTP_GET, handleFeeds);
  server.on("/feeds/builtin", HTTP_GET, handleFeedsBuiltin);
  server.on("/feeds/group", HTTP_GET, []() { redirectTo("/feeds/builtin"); });      // Sport and Travel, before 2.10.0
  server.on("/feeds/set", HTTP_GET, handleFeedSetPage);
  server.on("/feeds/set", HTTP_POST, handleFeedSetSave);
  server.on("/spotify", HTTP_GET, handleSpotifyBack);
  server.on("/feeds/source", HTTP_GET, handleFeedsSource);
  server.on("/feeds/source", HTTP_POST, handleHaLink);
  server.on("/feeds/readings", HTTP_GET, handleFeedsReadings);
  server.on("/feeds/reading", HTTP_GET, handleFeedsReading);
  server.on("/feeds/reading", HTTP_POST, handleFeedsReading);
  server.on("/feeds/remove", HTTP_POST, handleFeedsRemove);
  server.on("/undo", HTTP_POST, handleUndo);
  server.on("/feeds/toggle", HTTP_POST, handleFeedsToggle);
  server.on("/display/order", HTTP_GET, handleOrderPage);
  server.on("/display/order", HTTP_POST, handleOrderSave);
  server.on("/settings/panel", HTTP_GET, handlePanelPage);
  server.on("/settings/panel", HTTP_POST, handlePanelSave);
  server.on("/playing", HTTP_POST, handlePlaying);
  server.on("/football", HTTP_POST, handleFootball);
  server.on("/api/playing", HTTP_GET, handleApiPlaying);
  server.on("/feeds/setup", HTTP_GET, []() { redirectTo("/settings/miniclock"); });      // its name before 2.10.0
  server.on("/feeds/connection", HTTP_GET, handleFeedsConnectionPage);
  server.on("/feeds/connection", HTTP_POST, handleFeedsConnectionSave);
  server.on("/mintyserver", HTTP_GET, handleMintyserverPage);
  server.on("/mintyserver", HTTP_POST, handleMintyserverSave);
  server.on("/files", HTTP_GET, handleFilesPage);
  server.on("/files/animations", HTTP_GET, handleAnimationsPage);
  server.on("/files/fonts", HTTP_GET, handleFontsPage);
  server.on("/wifi", HTTP_GET, handleWifiPage);
  server.on("/wifi", HTTP_POST, handleWifiSave);
  server.on("/wifi/network", HTTP_GET, handleWifiNetwork);
  server.on("/settings/password", HTTP_GET, handlePasswordPage);
  server.on("/settings/password", HTTP_POST, handlePasswordSave);
  server.on("/wifi/password", HTTP_GET, []() { redirectTo("/settings/password"); });      // their places before 2.13.0
  server.on("/wifi/name", HTTP_GET, handleWifiName);
  server.on("/wifi/timezone", HTTP_GET, []() { redirectTo("/display/clock"); });
  server.on("/setup", HTTP_GET, handleSetup);
  server.on("/setup", HTTP_POST, handleSetupSave);
  server.on("/updates", HTTP_GET, handleUpdatesPage);
  server.on("/updates", HTTP_POST, handleUpdatesDo);
  server.on("/revert", HTTP_GET, handleRevertPage);
  server.on("/revert", HTTP_POST, handleRevertDo);
  server.on("/diag", HTTP_GET, handleDiagPage);
  server.on("/diag/report", HTTP_GET, handleReportPage);
  server.on("/diag/export", HTTP_GET, []() { if (adminOk()) redirectTo("/diag/report"); });      // its page in 2.18.0 to 2.22.0
  server.on("/diag.txt", HTTP_GET, handleDiagTxt);
  server.on("/info", HTTP_GET, handleInfoPage);
  server.onNotFound(handleNotFound);
  server.on("/text", HTTP_POST, handleText);
  server.on("/mode", HTTP_POST, handleMode);
  server.on("/infonow", HTTP_POST, handleInfoNow);
  server.on("/play", HTTP_POST, handlePlay);
  server.on("/system", HTTP_POST, handleSystem);
  httpUpdater.setup(&server, "/update", ADMIN_USER, adminPass.c_str());
  server.begin();
  if (WiFi.isConnected()) showStartupScreen(); else startSetupAP();

  lastRandomAnim = millis();   // after a reboot: clock, blank last message
}

void loop() {
  if (isShutDown) { delay(100); return; }
  if ((restartPending || shutDownAsked) && (long)(millis() - restartAt) >= 0) {
    if (goodbyePending) playGoodbye();
    if (shutDownAsked) { shutDown(); return; }
    ESP.restart();
  }
  server.handleClient();
  serviceAnimation();
  serviceStartup();
  serviceDisplay();
  serviceImprov();
  serviceWifi();
  serviceMqtt();
  serviceSpotify();
  serviceHa();
  serviceLiveFetch();
  serviceUpdateCheck();
  serviceInstall();
  serviceOtaConfirm();
  serviceDisplayTest();
  serviceBrightness();
  serviceWaiting();
  static unsigned long lastWifi = 0;
  if (!WiFi.isConnected() && millis() - lastWifi > 30000) { lastWifi = millis(); WiFi.reconnect(); }
}
// Keep this last: the Arduino builder takes every function after such a line for a C function.
extern "C" bool verifyRollbackLater() { return true; }   // tells the core we confirm new versions ourselves
