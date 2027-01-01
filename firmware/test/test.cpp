#define ARDUINOJSON_ENABLE_ARDUINO_STRING 1
#define ARDUINOJSON_ENABLE_STD_STRING 0
#define ARDUINOJSON_ENABLE_ARDUINO_STREAM 1
#define ARDUINOJSON_ENABLE_ARDUINO_PRINT 0
#include "Arduino.h"
unsigned long g_millis = 1000; SerialT Serial; WiFiT WiFi; MDNST MDNS; SPIT SPI; SDT SD;
#include "TurboDMD.ino"
#include <cassert>
#include <fstream>
#include <iostream>
int fails = 0;
const char* g_rawImgPath = nullptr; int g_rawReads = 0; int g_rawWrites = 0;
#define CHECK(c) do { if (!(c)) { fails++; std::cout << "FAIL line " << __LINE__ << ": " #c "  [" << server.lastCode << " " << server.lastBody.substr(0, 60) << "]\n"; } } while (0)
// 2.6.0: the Local API on port 7000 is gone. A message for the 3 x 15 tiles now comes from Home Assistant's
// "message" command (noteText) or from the Send a message page; the tests of the tiles call the firmware directly.
void noteText(const char* s) { uint8_t m[ROWS][COLS]; textToBoard(s, m); showMessage(m, "", 100, 1); }
String boardText() {   // the message on the panel as plain text
  if (wmOn) return wmText;
  String s;
  for (int r = 0; r < ROWS; r++) { String line; for (int c = 0; c < COLS; c++) line += codeToText(board[r][c]); line.trim(); if (line.length()) { if (s.length()) s += " / "; s += line; } }
  return s;
}
const char* srcCls = "";
void feedClear() { feedClearSrc('m'); feedClearSrc('h'); }
void msgCodes(int base, const char* strategy = "", int stepMs = 0, int stepSize = 1) {      // tile r,c holds (base + r*15 + c) % 72
  uint8_t m[ROWS][COLS]; for (int r = 0; r < ROWS; r++) for (int c = 0; c < COLS; c++) m[r][c] = (base + r * 15 + c) % 72;
  showMessage(m, strategy, stepMs, stepSize);
}
void msgAll(int code, const char* strategy = "", int stepMs = 0, int stepSize = 1) { uint8_t m[ROWS][COLS]; memset(m, code, sizeof(m)); showMessage(m, strategy, stepMs, stepSize); }
bool boardIs(int base) { for (int r = 0; r < ROWS; r++) for (int c = 0; c < COLS; c++) if (board[r][c] != (base + r * 15 + c) % 72) return false; return true; }
std::string row(std::vector<int> v) { std::string s = "["; for (size_t i = 0; i < v.size(); i++) { if (i) s += ","; s += std::to_string(v[i]); } return s + "]"; }
std::string boardStr(int base) { std::string s = "["; for (int r = 0; r < 3; r++) { std::vector<int> v; for (int c = 0; c < 15; c++) v.push_back((base + r * 15 + c) % 72); if (r) s += ","; s += row(v); } return s + "]"; }
void dump(const char* fn) { FILE* f = fopen(fn, "w"); for (int y = 0; y < 32; y++) for (int x = 0; x < 128; x++) fprintf(f, "%d %d\n", dma->R[y][x], dma->G[y][x]); fclose(f); }
void tick(int ms) { for (int i = 0; i < ms; i += 10) { g_millis += 10; loop(); } }
// ---------------- v1.2 tests ----------------
int litPixels();
void familytests();
int litPixels() { int n = 0; for (int y = 0; y < 32; y++) for (int x = 0; x < 128; x++) if (dma->R[y][x] || dma->G[y][x]) n++; return n; }
void v12tests() {
  invertData = false; swapPanels = false; exitNote(); tick(100);
  // helpers
  CHECK(parseDuration("5") == 300); CHECK(parseDuration("4:30") == 270); CHECK(parseDuration("1:00:00") == 3600); CHECK(parseDuration("abc") == 0); CHECK(parseDuration("") == 0);
  CHECK(cmpVersion("1.2", "1.1") > 0); CHECK(cmpVersion("1.10", "1.9") > 0); CHECK(cmpVersion("1.2", "1.2") == 0); CHECK(cmpVersion("1.2", "1.2.3") < 0);
  // the scorekeeper was removed in 2.0.0: no page, no switch, nothing in Home Assistant
  CHECK(!server.routes.count("GET /score") && !server.routes.count("POST /score/do") && !server.routes.count("GET /score/state"));
  // Timers went in 2.2.0: no page, no box on Home, no command, and its controls are removed from Home Assistant
  CHECK(!server.routes.count("POST /timer") && !featTimer);
  // weather
  featWeather = true;
  g_web["https://api.open-meteo.com/v1/forecast?latitude=51.51&longitude=-0.13&current=temperature_2m,weather_code,wind_speed_10m&daily=temperature_2m_max,temperature_2m_min,precipitation_probability_max&timezone=Europe%2FLondon&forecast_days=1&wind_speed_unit=mph"] =
    {200, "{\"current\":{\"temperature_2m\":7.6,\"weather_code\":61,\"wind_speed_10m\":12.4},\"daily\":{\"temperature_2m_max\":[9.1],\"temperature_2m_min\":[3.2],\"precipitation_probability_max\":[80]}}"};
  fetchWeather(); CHECK(wx.ok && (int)lroundf(wx.temp) == 8 && wx.code == 61 && wx.rain == 80 && errWx.startsWith("ok"));
  // news (RSS with CDATA and entities)
  featNews = true;
  g_web[newsUrl.s] = {200, "<?xml version=\"1.0\"?><rss><channel><title>BBC News</title><item><title><![CDATA[Storm \xE2\x80\x98" "Darragh\xE2\x80\x99" " hits UK]]></title><link>x</link></item>"
                             "<item><title>Fish &amp; chips price up</title></item><item><title><![CDATA[Third <b>one</b>]]></title></item></channel></rss>"};
  fetchNews(); CHECK(headlines.size() == 3); if (headlines.size() == 3) { std::cout << "news0: " << headlines[0].s << "\n"; CHECK(headlines[0] == "STORM 'DARRAGH' HITS UK"); CHECK(headlines[1] == "FISH & CHIPS PRICE UP"); CHECK(headlines[2] == "THIRD <B>ONE</B>"); }
  // countdown
  featCountdown = true;
  { time_t n = time(nullptr) + 3 * 86400; struct tm t; localtime_r(&n, &t); char b[12]; strftime(b, sizeof(b), "%Y-%m-%d", &t); cdDate = b; }
  CHECK(countdownDays() == 3); cdDate = "2001-01-01"; CHECK(countdownDays() == -1); cdDate = "2099-12-25"; CHECK(countdownDays() > 0);
  // rotation: every page once via "show now", each on screen
  ordParse("c45"); orderChanged();
  showInfoNow(); CHECK(infoPage == IP_WEATHER); tick(200); CHECK(litPixels() > 20);
  tick(10100); CHECK(infoPage == IP_NEWS);
  for (int i = 0; i < 200 && infoPage == IP_NEWS; i++) tick(1000);
  CHECK(infoPage == IP_COUNTDOWN); tick(10100); CHECK(infoPage == -1 && showingText() == "clock");
  // the feeds come round by themselves as a step of the Display order (2.7.0)
  ordParse("c20,b30"); orderChanged(); tick(21000); CHECK(infoPage >= 0 && infoOrdered);
  ordParse("c45"); orderChanged(); endInfo(); tick(1000);
  // Improv: device info request
  { std::string pkt = "IMPROV"; pkt += (char)1; pkt += (char)0x03; pkt += (char)2; pkt += (char)0x03; pkt += (char)0;
    uint8_t sum = 0; for (char c : pkt) sum += (uint8_t)c; pkt += (char)sum;
    Serial.out.clear(); Serial.in = pkt; serviceImprov();
    CHECK(Serial.out.rfind("IMPROV", 0) == 0 && (uint8_t)Serial.out[7] == 0x04 && Serial.out.find("TurboDMD") != std::string::npos && Serial.out.find(FW_VERSION) != std::string::npos && Serial.out.find("Runboard") == std::string::npos); }
  // updates
  g_web[updateUrl.s] = {200, "{\"version\":\"9.6\",\"notes\":\"New stuff\",\"bin\":\"https://example.org/r.bin\",\"md5\":\"\"}"};
  CHECK(checkForUpdate() && updAvail && updLatest == "9.6");
  g_web["https://example.org/r.bin"] = {200, "BINARY"};
  CHECK(installUpdate() && Update.got == "BINARY");
  testActive = false;
  // automatic install: only once auto_install_after has passed, only 3-5 am, never when null
  { time_t n = time(nullptr); struct tm t; gmtime_r(&n, &t); char today[12]; strftime(today, sizeof(today), "%Y-%m-%d", &t);
    g_web[updateUrl.s] = {200, std::string("{\"version\":\"9.6\",\"bin\":\"https://example.org/r.bin\",\"auto_install_after\":\"") + today + "\"}"};
    checkForUpdate(); CHECK(autoInstallInDays() == 0);
    struct tm l; localtime_r(&n, &l); bool night = l.tm_hour >= 3 && l.tm_hour < 5; CHECK(autoUpdateDue() == night);
    g_web[updateUrl.s] = {200, "{\"version\":\"9.6\",\"bin\":\"https://example.org/r.bin\",\"auto_install_after\":null}"};
    checkForUpdate(); CHECK(updAvail && autoInstallInDays() == 9999 && !autoUpdateDue());
    g_web[updateUrl.s] = {200, "{\"version\":\"9.6\",\"bin\":\"https://example.org/r.bin\",\"auto_install_after\":\"2099-01-01\"}"};
    checkForUpdate(); CHECK(autoInstallInDays() > 1000 && !autoUpdateDue()); }
  g_web[updateUrl.s] = {200, "{\"version\":\"" FW_VERSION "\",\"bin\":\"x\"}"}; CHECK(checkForUpdate() && !updAvail);
  g_web[updateUrl.s] = {404, ""}; CHECK(!checkForUpdate() && updErr.length());
  // rollback
  CHECK(!otaPending && canSwitchBack());
  server.args = {}; server.routes["GET /revert"](); CHECK(server.lastBody.find("Revert to the previous version") != std::string::npos);
  restartPending = false; server.args = {{"a","rollback"}}; server.routes["POST /revert"](); CHECK(Update.rolled == 1 && restartPending && skipVer == FW_VERSION);
  restartPending = false; setSkipVer("");
  g_web[updateUrl.s] = {200, "{\"version\":\"9.6\",\"bin\":\"https://example.org/r.bin\",\"previous\":[{\"version\":\"1.1\",\"bin\":\"https://example.org/old.bin\"},{\"version\":\"" FW_VERSION "\",\"bin\":\"x\"}]}"};
  CHECK(checkForUpdate() && previousReleases.size() == 1 && previousReleases[0].version == "1.1");
  // 2.6.0: Revert goes back one version only, so an older release can no longer be picked and installed from the page
  g_web["https://example.org/old.bin"] = {200, "OLD"}; Update.got = "";
  server.args = {{"a","older"},{"ver","1.1"}}; server.routes["POST /updates"](); CHECK(!installPending && skipVer == "");
  tick(1000); CHECK(Update.got != "OLD"); testActive = false; setSkipVer("");
  // a version on trial is confirmed after a minute with Wi-Fi, or rolled back after 5 min without
  otaPending = true; serviceOtaConfirm(); CHECK(otaPending || millis() > 60000);
  g_millis += 61000; serviceOtaConfirm(); CHECK(!otaPending && g_otaMarked == 1);
  otaPending = true; WiFi.connected = false; g_millis += 300000; serviceOtaConfirm(); CHECK(g_otaRolledBack == 1); WiFi.connected = true; otaPending = false;
  // Wi-Fi setup hotspot
  WiFi.connected = false; staLostAt = 0; tick(1000); CHECK(!apMode); g_millis += 181000; loop(); CHECK(apMode && WiFi.apOn);
  server.args = {}; server.routes["GET /setup"](); CHECK(server.lastBody.find("HomeNet") != std::string::npos);
  wifiSsid = "Old";
  server.args = {{"ssid","HomeNet"},{"pass","secret"},{"cur","wrong"}}; server.routes["POST /setup"](); CHECK(wifiSsid == "Old");
  server.args = {{"ssid","HomeNet"},{"pass","secret"},{"cur","turbodmd"},{"apass","newpass"}}; server.routes["POST /setup"]();
  CHECK(wifiSsid == "HomeNet" && wifiPass == "secret" && adminPass == "newpass");
  WiFi.connected = true; restartPending = false; tick(61000); CHECK(!apMode);
  // BOOT held 5 s -> forget Wi-Fi + restart
  { int r0 = ESP.restarts; g_pin0 = LOW; tick(5200); g_pin0 = HIGH; CHECK(ESP.restarts > r0 && wifiSsid == ""); }
  // features page renders and saves
  server.args = {}; server.routes["GET /feeds"](); CHECK(server.lastBody.find("Home Assistant") != std::string::npos);
  server.args = {{"f","3"},{"cdName","Birthday"},{"cdDate","2099-01-01"}}; server.routes["POST /feeds/set"]();
  featWeather = featNews = featFootball = false;
  CHECK(!featTimer && cdName == "BIRTHDAY");
  server.args = {}; server.routes["GET /updates"](); CHECK(server.lastBody.find("version <b>" FW_VERSION "</b>") != std::string::npos);
  server.args = {}; server.routes["GET /wifi/network"](); CHECK(server.lastBody.find("BOOT") != std::string::npos);
  // colours follow the clock: green clock -> green info screens and message letters
  { alwaysClock = false; colourMode = 0; redGain = 0; greenGain = 100; noteFollow = true; featWeather = true; wx.ok = true;
    infoPage = IP_WEATHER; drawInfo();
    int red = 0, green = 0; for (int y = 0; y < 32; y++) for (int x = 0; x < 128; x++) { if (dma->R[y][x]) red++; if (dma->G[y][x]) green++; }
    CHECK(green > 50);                                                       // since 2.10.0 the feeds have their own fixed colours
    endInfo(); alwaysClock = true;
    uint8_t r = 9, g = 9; clockColour(true, r, g); CHECK(r == 0 && g == 255);
    { bool fe = flipEffect; flipEffect = false; noteText("HI"); flipEffect = fe; }
    red = 0; green = 0; for (int y = 0; y < 32; y++) for (int x = 0; x < 128; x++) { if (dma->R[y][x]) red++; if (dma->G[y][x]) green++; }
    CHECK(green > 10 && red == 0);
    noteFollow = false; drawNote(); red = 0; for (int y = 0; y < 32; y++) for (int x = 0; x < 128; x++) if (dma->R[y][x]) red++; CHECK(red > 10);
    noteFollow = true; exitNote(); redGain = 100; greenGain = 0; }
  // the dark period (2.5.0; before that a brightness schedule with six periods)
  { CHECK(parseHHMM("8") == 480 && parseHHMM("08:30") == 510 && parseHHMM("24:00") == 1440 && parseHHMM("25:00") == -1 && parseHHMM("x") == -1 && parseHHMM("") == -1);
    // the form on the Board setup page: brightness and the dark period
    auto post = [&](std::map<std::string, std::string> a) { a["k"] = "dark"; a["bright"] = "50"; server.args = a; server.routes["POST /display"](); };
    std::map<std::string, std::string> bd = {{"holdmin","10"},{"bright","50"},{"animevery","5"},{"animspeed","100"},{"flipms","60"},{"flipsteps","12"},{"clkmhz",std::to_string(clkMHz)},{"latblank",std::to_string(latBlank)}};
    if (clkPhase) bd["clkphase"] = "1";
    server.args = bd; server.routes["POST /display"]();
    std::map<std::string, std::string> bs;
    bs["on"] = "1"; bs["dark_from"] = "22:00"; bs["dark_to"] = "07:00";
    post(bs); CHECK(darkOn && darkFrom == 1320 && darkTo == 420 && brightnessPct() == 50);
    bs["dark_from"] = "22:10"; bs["dark_to"] = "nonsense"; post(bs); CHECK(darkOn && darkFrom == 1320 && darkTo == 420);      // only the half hours offered
    server.request("GET", "/display", "", ""); CHECK(server.lastBody.find("Dark period") != std::string::npos && server.lastBody.find("Use a schedule") == std::string::npos);
    server.request("GET", "/display", "", ""); CHECK(server.lastBody.find("<option selected>22:00") != std::string::npos && server.lastBody.find("class='oo on'>ON") != std::string::npos);
    // the dark period blanks the screen; a message wakes it to 40 %
    time_t nowT = time(nullptr); struct tm nt; localtime_r(&nowT, &nt); int m = nt.tm_hour * 60 + nt.tm_min;
    brightness = 200; darkOn = true; darkFrom = m; darkTo = (m + 120) % 1440; wakeSet = false; tick(1100);
    CHECK(dma->bright == 0 && screenDark());
    noteText("WAKE"); CHECK(dma->bright == 80);
    tick(61000); CHECK(dma->bright == 0);
    darkFrom = (m + 120) % 1440; darkTo = (m + 240) % 1440; tick(1100); CHECK(dma->bright == 200 && !screenDark());            // outside the two times: on
    darkFrom = m; darkTo = m; tick(1100); CHECK(dma->bright == 200);                                                           // the same time twice: never dark
    darkFrom = m; darkTo = (m + 120) % 1440; tick(1100); CHECK(dma->bright == 0);
    bs["on"] = "0"; post(bs); CHECK(!darkOn);
    server.request("GET", "/display", "", ""); CHECK(server.lastBody.find("Screen stays on all the time") != std::string::npos);
    exitNote(); brightness = 128; darkFrom = 0; darkTo = 480; applyBrightness(true); }
  // diagnostics
  server.args = {}; server.routes["GET /diag/report"]();
  CHECK(server.lastBody.find("TD-A3A4A5") != std::string::npos && server.lastBody.find("mailto:support@mintysoft.co.uk") != std::string::npos);
  { std::string rep = diagReport().s; std::cout << rep.substr(0, 400) << "...\n";
    CHECK(rep.find("Board ID: TD-A3A4A5") != std::string::npos && rep.find("Version: v" FW_VERSION) != std::string::npos && rep.find("Recent events") != std::string::npos);
    CHECK(rep.find(wifiPass.s.size() ? wifiPass.s : "@@none@@") == std::string::npos && rep.find("newpass") == std::string::npos); }
  testActive = false;
  g_resetReason = ESP_RST_BROWNOUT; { bool found = false; for (auto& p : diagProblems()) if (p.indexOf("power dip") >= 0) found = true; CHECK(found); } g_resetReason = ESP_RST_POWERON;
  server.args = {}; server.routes["GET /diag.txt"](); CHECK(server.lastBody.find("TurboDMD diagnostics") == 0 && server.sent["Content-Disposition"].find("turbodmd-report.txt") != std::string::npos);
}


// ---------------- v1.2.4: original Run-DMD card read directly ----------------
void insertCard(const char* path) {   // like a restart with this card in the slot
  stopAnimation(); if (rawDrv != 0xFF) { sdcard_uninit(rawDrv); rawDrv = 0xFF; }
  cardKind = KIND_NONE; cardVersion = ""; g_rawImgPath = path;
  if (openRunDmdCard()) cardKind = KIND_RUNDMD;
  sdOk = cardKind != KIND_NONE; animTotal = 0; enabledAnims.clear();
  if (sdOk) loadAnimIndex();
}
void rawtests() {
  const char* img = getenv("RD_IMG"); const char* exp = getenv("RD_EXP");
  if (!img || !exp) { std::cout << "raw card tests SKIPPED (set RD_IMG and RD_EXP)\n"; return; }
  // a card that isn't a Run-DMD card (blank) is not used, and the disk is released
  insertCard((std::string(exp) + "/blank.img").c_str());
  CHECK(!sdOk && cardKind == KIND_NONE && rawDrv == 0xFF && cardText() == "not found");
  insertCard(img);
  CHECK(sdOk && cardKind == KIND_RUNDMD);
  CHECK(animTotal == atoi(getenv("RD_TOTAL"))); CHECK((int)enabledAnims.size() == atoi(getenv("RD_ENABLED")));
  CHECK(cardText() == std::string("Run-DMD card ") + getenv("RD_VER"));
  std::cout << "card: " << cardText().c_str() << ", " << animTotal << " animations, " << enabledAnims.size() << " enabled, " << g_rawReads << " block reads\n";
  // every listed animation plays frame-for-frame the same as the PC decoder (rundmd_card.py)
  FILE* L = fopen((std::string(exp) + "/list.txt").c_str(), "r"); int idx, n, en; char name[64];
  while (fscanf(L, "%d %d %d %63s", &idx, &n, &en, name) == 4) {
    CHECK(findAnimByName(name) == idx);
    CHECK((std::find(enabledAnims.begin(), enabledAnims.end(), idx) != enabledAnims.end()) == (en == 1));
    std::vector<uint8_t> want(4096 * n);
    FILE* E = fopen((std::string(exp) + "/" + std::to_string(idx) + ".bin").c_str(), "rb"); CHECK(fread(want.data(), 1, want.size(), E) == want.size()); fclose(E);
    CHECK(startAnimation(idx)); CHECK(player.active && player.raw && player.name == name);
    int shown = 0, bad = 0;
    while (player.active) {
      int before = player.step; player.nextAt = millis(); serviceAnimation();
      if (!player.active) break;
      if (player.step == before + 1) { if (memcmp(canvas.getBuffer(), want.data() + 4096 * shown, 4096)) bad++; shown++; }
    }
    CHECK(shown == n); CHECK(bad == 0);
    if (bad || shown != n) std::cout << "  anim " << idx << " " << name << ": shown " << shown << "/" << n << ", wrong frames " << bad << "\n";
  }
  fclose(L);
  CHECK(findAnimByName("x-men_06") > 0);              // case-insensitive prefix match
  CHECK(findAnimByName("NO_SUCH_ANIMATION") == -1);
  CHECK(!startAnimation(0)); CHECK(!startAnimation(60000));
  // an animation found by name plays from the Run-DMD card
  CHECK(startAnimation(findAnimByName("HURRICANE_017")));
  CHECK(showingText() == "animation HURRICANE_017");
  tick(60000); CHECK(!player.active);
  server.request("GET", "/", "", ""); CHECK(server.lastBody.find("Run-DMD card") != std::string::npos);
  CHECK(g_rawWrites == 0);                            // the card is never written
}

// ---------------- 2.0.0 "Family 2.0" ----------------
// The shared style and script are sent compressed, so what they say is checked in the files they are made from.
std::string sourceFile(const char* name) { std::ifstream f(std::string("../TurboDMD/") + name); return std::string(std::istreambuf_iterator<char>(f), {}); }
bool has(const std::string& hay, const char* needle) { return hay.find(needle) != std::string::npos; }
bool has(const std::string& hay, const std::string& needle) { return hay.find(needle) != std::string::npos; }
// A tiny made-up Run-DMD card (the format in the comment above openRunDmdCard): 4 animations, one switched off
void makeSynthCard(const char* path) {
  std::vector<uint8_t> img(512 * 400, 0);
  memcpy(img.data(), "DGD", 3); memcpy(img.data() + 0x1EF, "T001|TEST|", 10);
  const char* names[4] = {"ATTACK_FROM_MARS_001", "ATTACK_FROM_MARS_002", "MEDIEVAL_MADNESS_012", "TWILIGHT_ZONE_003"};
  for (int i = 0; i < 4; i++) {
    uint8_t* e = img.data() + 512 * (100 + i); uint32_t start = 200 + i * 10;
    e[0] = 0; e[1] = i + 1; e[2] = i != 1; e[3] = 1; e[4] = start >> 24; e[5] = start >> 16; e[6] = start >> 8; e[7] = start; e[8] = 1;
    strcpy((char*)e + 20, names[i]);
    uint8_t* pl = img.data() + 512 * start; pl[0] = 1; pl[1] = 5;
  }
  FILE* f = fopen(path, "wb"); fwrite(img.data(), 1, img.size(), f); fclose(f);
}
void familytests() {
  // every page, and the tab it belongs to (2.9.0: four tabs)
  const std::vector<const char*> PAGES = {"/", "/message", "/message/scheduled", "/display", "/display/order", "/display/clock", "/feeds", "/feeds/builtin", "/feeds/set?f=0", "/feeds/set?f=2", "/feeds/set?f=3", "/feeds/source?src=h",
    "/settings", "/settings/miniclock", "/settings/panel", "/settings/tests", "/settings/system", "/files", "/files/animations", "/files/fonts",
    "/wifi", "/wifi/network", "/settings/password", "/wifi/name", "/updates", "/diag", "/diag/report", "/info"};
  auto tabOf = [](const std::string& p) -> std::string { return p == "/" || p.rfind("/message", 0) == 0 || p == "/display/order" || p.rfind("/feeds", 0) == 0 ? "/" : p == "/updates" || p == "/info" ? p : "/settings"; };
  exitNote(); endInfo(); testActive = false; stopTimer(); tick(100);
  // --- names ---
  CHECK(String(FW_VERSION) == "2.23.1" && String(PRODUCT) == "turbodmd" && hostName == "turbodmd" && String(AP_NAME) == "TurboDMD-Setup" && boardId() == "TD-A3A4A5");
  CHECK(devId == "runboard_a3a4a5" && mqBase == "turbodmd/a3a4a5");      // Home Assistant ids are kept
  // --- every page: same menu in the same order, shared style, footer, and the old name nowhere ---
  for (auto p : PAGES) {
    server.page("GET", p); const std::string& b = server.lastBody;
    CHECK(server.lastCode == 200);
    size_t a = b.find("<nav>"), z = b.find("</nav>"); CHECK(a != std::string::npos && z != std::string::npos);
    std::string names, lit; if (a != std::string::npos) { std::string nav = b.substr(a, z - a); size_t q = 0;
      while ((q = nav.find("<span>", q)) != std::string::npos) { size_t e = nav.find("</span></a>", q); names += nav.substr(q + 6, e - q - 6) + "|"; q = e; }
      size_t on = nav.find(" class=on>"); if (on != std::string::npos) { size_t h = nav.rfind("href=", on); lit = nav.substr(h + 5, on - h - 5); } CHECK(nav.find(" class=on", on + 1) == std::string::npos); }
    CHECK(names == "Home|Settings|Firmware<br>update|About|" && lit == tabOf(p));
    if (names != "Home|Settings|Firmware<br>update|About|" || lit != tabOf(p)) std::cout << "  menu on " << p << ": " << names << " " << lit << "\n";
    CHECK(has(b, "href='/family.css?v=" FW_VERSION "'") && has(b, "src='/tabs.js?v=" FW_VERSION "'") && has(b, "<a class=brand href=/><img src='/logo.png?v=" FW_VERSION "' width=480 height=120 style='aspect-ratio:4/1'") && has(b, "<footer>TurboDMD v" FW_VERSION " &middot; TD-A3A4A5") && has(b, "Sign out") == (std::string(p) == "/settings/password"));   // 2.13.0: Sign out with the board password only
    CHECK(has(b, "<body class=one>"));
    CHECK(!has(b, "Runboard") && !has(b, "runboard") && !has(b, "RUNBOARD") && !has(b, "coreboard") && !has(b, "corekeeper"));
    if (has(b, "unboard")) std::cout << "  old name on " << p << "\n";
  }
  CHECK(!has(diagReport().s, "unboard") && !has(diagReport().s, "Score"));
  server.page("GET", "/family.css"); CHECK(server.lastCode == 200 && server.lastBody.size() == FAMILY_CSS_LEN && server.lastBody.compare(0, 2, "\x1f\x8b") == 0 && server.sent["Content-Encoding"] == "gzip");   // stored compressed; tools/make_assets.py --check looks inside
  server.page("GET", "/tabs.js"); CHECK(server.lastCode == 200 && server.lastBody.size() == TABS_JS_LEN && server.sent["Content-Encoding"] == "gzip");
  server.page("GET", "/logo.png"); CHECK(server.lastCode == 200 && server.lastBody.size() == LOGO_PNG_LEN && server.lastBody.compare(1, 3, "PNG") == 0);
  server.page("GET", "/settings"); CHECK(server.lastCode == 200 && has(server.lastBody, "Board password"));   // 2.4.0: the Settings tab (before 2.0.0 this was the Display page's address)
  // --- keys and passwords are never sent back to the browser ---
  fbKey = "FOOTBALL-SECRET"; haToken = "HA-SECRET"; mqPass = "MQTT-SECRET"; adminPass = "ADMIN-SECRET"; wifiPass = "WIFI-SECRET";
  for (auto p : PAGES) { server.page("GET", p); for (auto sec : {"FOOTBALL-SECRET", "HA-SECRET", "MQTT-SECRET", "ADMIN-SECRET", "WIFI-SECRET"}) CHECK(!has(server.lastBody, sec)); }
  server.page("GET", "/diag.txt"); for (auto sec : {"FOOTBALL-SECRET", "HA-SECRET", "MQTT-SECRET", "ADMIN-SECRET", "WIFI-SECRET"}) CHECK(!has(server.lastBody, sec));
  std::map<std::string, std::string> d = {{"holdmin","10"},{"bright","50"},{"rgain","100"},{"ggain","0"},{"animevery","5"},{"animspeed","100"},{"flipms","60"},{"flipsteps","12"},{"clock24","1"},{"clkmhz",std::to_string(clkMHz)},{"latblank",std::to_string(latBlank)},{"key",""}};
  if (clkPhase) d["clkphase"] = "1";
  restartPending = false;
  server.page("POST", "/display", d); CHECK(!restartPending);
  server.page("POST", "/feeds/set", {{"f","2"},{"fbKey",""}}); server.page("POST", "/feeds/set", {{"f","2"},{"fbKey","*****"}});
  featFeed = true; mqHost = "broker"; server.page("POST", "/feeds/connection", {{"src","m"},{"mqPass__clear","1"}}); featFeed = false; haToken = "";
  CHECK(fbKey == "FOOTBALL-SECRET" && mqPass == "" && !featTimer);
  // --- brightness is a percentage for people, 0-255 for the panel driver; there and back is exact ---
  { bool same = true; for (int p = 0; p <= 100; p++) { brightness = pctToBrightness(p); if (brightnessPct() != p) same = false; } CHECK(same); CHECK(pctToBrightness(100) == 255 && pctToBrightness(0) == 0 && pctToBrightness(250) == 255); }
  { auto d2 = d; d2["bright"] = "30"; server.page("POST", "/display", d2); CHECK(brightness == 77 && brightnessPct() == 30);
    server.page("GET", "/display"); CHECK(has(server.lastBody, "<option value=30 selected>30%</option>")); }
  // --- 1.2.4 bug: a change saved together with a panel timing change was lost ---
  { restartPending = false;
    server.page("POST", "/settings/panel", {{"invert","1"},{"swap","0"},{"clkmhz",clkMHz == 16 ? "20" : "16"},{"clkphase","0"},{"latblank",std::to_string(latBlank)}});
    CHECK(restartPending && server.lastCode == 200 && has(server.lastBody, "Restarting"));
    CHECK(invertData && prefPutInt()["invert"] == 1);                  // saved together with the timing change
    restartPending = false; invertData = false; saveSettings(); applyBrightness(true); }
  // --- 1.2.4 bug: an animation name that isn't on the card did nothing and said nothing ---
  server.page("POST", "/play", {{"a","NO_SUCH_THING"}}); CHECK(server.lastCode == 303);
  server.page("GET", "/"); CHECK(has(server.lastBody, "No animation played") || has(server.lastBody, "No animation called"));
  server.page("GET", "/"); CHECK(!has(server.lastBody, "No animation"));                               // said once
  // --- Home: warning until the starting password is changed, update banner, pause and restart ---
  adminPass = ADMIN_PASS; updAvail = false; otaPending = false;
  server.page("GET", "/"); CHECK(has(server.lastBody, "Change the board password") && !has(server.lastBody, "is available"));
  { bool found = false; for (auto& p : diagProblems()) if (p.indexOf("still the starting one") >= 0) found = true; CHECK(found); }
  adminPass = "something-else"; updAvail = true; updLatest = "2.6";
  server.page("GET", "/"); CHECK(!has(server.lastBody, "Change the board password") && has(server.lastBody, "Version 2.6 is available"));
  otaPending = true; server.page("GET", "/"); CHECK(!has(server.lastBody, "trial") && !has(server.lastBody, "is available")); otaPending = false; updAvail = false; updLatest = "";
  brightness = 128; applyBrightness(true); CHECK(dma->bright == 128);
  server.page("POST", "/system", {{"a","pause"}}); CHECK(displayPaused && dma->bright == 0 && showingText() == "paused (panel dark)");
  noteText("STILL DARK"); tick(1500); CHECK(dma->bright == 0);                    // a message doesn't light a paused panel
  server.page("GET", "/settings/system"); CHECK(has(server.lastBody, "Resume display"));
  server.page("POST", "/system", {{"a","resume"}}); CHECK(!displayPaused && dma->bright > 0); exitNote(); tick(61000);
  { int r0 = ESP.restarts; restartPending = false; server.page("POST", "/system", {{"a","restart"}}); CHECK(restartPending && has(server.lastBody, "Restarting")); tick(900); CHECK(ESP.restarts == r0); tick(300); CHECK(ESP.restarts > r0); restartPending = false; }
  // --- Show logo ---
  { // the MintySoft logo before that restart: whole for 3 s, then fewer and fewer lights, none comes back, all dark at 6 s
    CHECK(has(server.lastBody, "about 30 seconds") && !goodbyePending);       // it ran just now
    auto lit = []() { std::set<int> s; for (int i = 0; i < 4096; i++) if (dma->R[i / 128][i % 128] || dma->G[i / 128][i % 128]) s.insert(i); return s; };
    drawGoodbye(0, 7); auto all = lit(), was = all; CHECK(all.size() > 1000 && all.size() < 2500);
    { int same = 0; for (int i = 0; i < 4096; i++) { uint8_t v = GOODBYE_PANEL[i]; if (dma->R[i / 128][i % 128] == LEVEL[v >> 4] && dma->G[i / 128][i % 128] == LEVEL[v & 15]) same++; } CHECK(same == 4096); }
    drawGoodbye(3000, 7); CHECK(lit() == all);
    for (int ms : {3750, 4500, 5250, 5900}) {
      drawGoodbye(ms, 7); auto now = lit(); double share = now.size() / (double)all.size(), want = (6000 - ms) / 3000.0;
      CHECK(now.size() < was.size() && std::includes(was.begin(), was.end(), now.begin(), now.end()) && share > want - 0.05 && share < want + 0.05);
      if (ms == 4500) { int l = 0, la = 0; for (int i : now) l += i % 128 < 64; for (int i : all) la += i % 128 < 64; CHECK(l > la * 0.4 && l < la * 0.6); }   // all over, not from one side
      was = now;
    }
    drawGoodbye(6000, 7); CHECK(litPixels() == 0);
    // seen while paused; only the Restart button has it; it lasts a little over 6 s and ends with one restart
    int r0 = ESP.restarts; unsigned long t0 = millis(); displayPaused = true; applyBrightness(true); goodbyePending = restartPending = true; restartAt = millis(); loop();
    CHECK(ESP.restarts == r0 + 1 && millis() - t0 >= 6300 && millis() - t0 < 6500 && appliedBrightness > 0 && !displayPaused);
    t0 = millis(); restartAt = millis(); loop(); CHECK(ESP.restarts == r0 + 2 && millis() - t0 < 100);
    restartPending = false;
    // Shut down: the same screen, then dark with Wi-Fi off, and nothing but the power switch brings it back
    CHECK((server.page("GET", "/settings/system"), has(server.lastBody, ">Shut down</button>")));
    r0 = ESP.restarts; server.page("POST", "/system", {{"a","shutdown"}}); CHECK(has(server.lastBody, "wait 10 seconds before switching off") && shutDownAsked && goodbyePending && !isShutDown);
    tick(900); CHECK(!isShutDown); t0 = millis(); tick(200); CHECK(isShutDown && millis() - t0 >= 6300 && litPixels() == 0 && dma->bright == 0 && !WiFi.isConnected());
    { int f = dma->flips; tick(120000); CHECK(ESP.restarts == r0 && dma->flips == f && litPixels() == 0 && dma->bright == 0 && !WiFi.isConnected()); }
    isShutDown = shutDownAsked = false; WiFi.connected = true; testActive = false; applyBrightness(true); }
  drawLogo(); CHECK(litPixels() > 500);
  { int same = 0; for (int i = 0; i < 4096; i++) { uint8_t v = LOGO_PANEL[i]; if (dma->R[i / 128][i % 128] == LEVEL[v >> 4] && dma->G[i / 128][i % 128] == LEVEL[v & 15]) same++; } CHECK(same == 4096); }
  server.page("POST", "/settings/tests", {{"t","slanted"},{"a","start"}}); CHECK(testActive && !startupInfoPending && server.sent["Location"] == "/settings/tests?t=slanted");
  tick(29000); CHECK(testActive); tick(2000); CHECK(!testActive);
  server.page("POST", "/settings/tests", {{"t","nonsense"},{"a","start"}}); CHECK(!testActive && server.sent["Location"] == "/settings/tests?t=colours");
  // --- SHA-256: the published test vectors, and a longer one checked against Python's hashlib ---
  { Sha256 a; CHECK(a.hex() == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    Sha256 b; b.update((const uint8_t*)"abc", 3); CHECK(b.hex() == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    Sha256 c; std::string k(1000, 'a'); for (size_t i = 0; i < k.size(); i += 7) c.update((const uint8_t*)k.data() + i, std::min<size_t>(7, k.size() - i));
    CHECK(c.hex() == "41edece42d63e8d9bf515a9ba6932e1c20cbc9f5a5d134645adb5db1b9737ea3"); }
  // --- updates: checked by SHA-256, refused for another product, nothing kept from a bad download ---
  { std::string fw; for (int i = 0; i < 200; i++) fw += "FIRMWARE-IMAGE-";
    const char* good = "88912b64c6dd312921b3b0e041a356c63b74aad431f3bf63ca7ed3b42bf57a93";
    g_web["https://example.org/fw.bin"] = {200, fw};
    g_web[updateUrl.s] = {200, std::string("{\"product\":\"turbodmd\",\"version\":\"9.6\",\"bin\":\"https://example.org/fw.bin\",\"sha256\":\"") + good + "\"}"};
    CHECK(checkForUpdate() && updAvail && updSha == good);
    int e0 = Update.ended, a0 = Update.aborted;
    CHECK(installUpdate() && Update.got == fw && Update.ended == e0 + 1 && Update.aborted == a0); testActive = false;
    g_httpNoSize = true; CHECK(installUpdate() && Update.got == fw && Update.ended == e0 + 2); g_httpNoSize = false; testActive = false;   // a server that doesn't say the size
    { std::string up = good; for (auto& ch : up) ch = toupper(ch); CHECK(installFrom("https://example.org/fw.bin", "", up.c_str())); testActive = false; }   // capitals in the feed are fine
    g_web["https://example.org/fw.bin"] = {200, fw + "X"};                                            // one byte different
    CHECK(!installUpdate() && has(updErr.s, "checksum") && Update.aborted == a0 + 1 && Update.ended == e0 + 3 && Update.got.empty() && !testActive);
    g_web[updateUrl.s] = {200, "{\"product\":\"turbodmd-colour\",\"version\":\"9.9.9\",\"bin\":\"https://example.org/fw.bin\"}"};
    CHECK(!checkForUpdate() && !updAvail && has(updErr.s, "different product") && updBin == "" && !autoUpdateDue());
    server.page("POST", "/updates", {{"a","install"}}); CHECK(!installPending);
    g_web[updateUrl.s] = {200, "{\"version\":\"9.6\",\"bin\":\"https://example.org/fw.bin\",\"previous\":[{\"product\":\"turbodmd-colour\",\"version\":\"1.1.0\",\"bin\":\"x\"},{\"version\":\"1.2.4\",\"bin\":\"y\",\"sha256\":\"abc\"}]}"};
    CHECK(checkForUpdate() && updAvail && previousReleases.size() == 1 && previousReleases[0].version == "1.2.4" && previousReleases[0].sha == "abc");   // no product name = a feed from before 2.0.0
    g_web[updateUrl.s] = {404, ""}; updAvail = false; updLatest = ""; updErr = ""; previousReleases.clear(); }
  // --- 2.2.0: home-screen icons, and a progress bar on the web page while a version installs ---
  { server.authOk = false; forgetSessions();                                       // a phone fetches icons without signing in
    server.page("GET", "/apple-touch-icon.png"); CHECK(server.lastCode == 200 && server.lastBody.size() == ICON180_PNG_LEN && server.lastBody.compare(1, 3, "PNG") == 0);
    server.page("GET", "/icon-192.png"); CHECK(server.lastCode == 200 && server.lastBody.size() == ICON192_PNG_LEN && server.lastBody.compare(1, 3, "PNG") == 0);
    server.page("GET", "/manifest.webmanifest");
    { JsonDocument m; CHECK(server.lastCode == 200 && !deserializeJson(m, server.lastBody) && String(m["name"].as<const char*>()) == "TurboDMD" && String(m["icons"][0]["src"].as<const char*>()) == "/icon-192.png" && String(m["display"].as<const char*>()) == "standalone"); }
    server.page("GET", "/login"); CHECK(has(server.lastBody, "rel=manifest href=/manifest.webmanifest") && has(server.lastBody, "rel=apple-touch-icon"));
    server.page("GET", "/api/update"); CHECK(server.lastCode == 401);               // the progress needs a sign-in, and says so plainly (no redirect)
    server.authOk = true;
    updErr = ""; server.page("GET", "/api/update"); CHECK(server.lastCode == 200 && server.lastBody == "{\"version\":\"" FW_VERSION "\",\"busy\":false,\"pct\":null,\"step\":\"\",\"error\":\"\"}");
    std::string fw; for (int i = 0; i < 400; i++) fw += "FIRMWARE-IMAGE-";
    g_web["https://example.org/fw2.bin"] = {200, fw};
    g_web[updateUrl.s] = {200, "{\"product\":\"turbodmd\",\"version\":\"9.6'<x>\",\"bin\":\"https://example.org/fw2.bin\"}"};
    CHECK(checkForUpdate() && updAvail);
    server.page("POST", "/updates", {{"a","install"}});
    CHECK(installPending && server.lastCode == 200 && has(server.lastBody, "<progress id=ubar") && has(server.lastBody, "/api/update") && has(server.lastBody, "from='" FW_VERSION "',v='9.6x'") && !has(server.lastBody, "http-equiv=refresh"));
    server.page("GET", "/api/update"); CHECK(has(server.lastBody, "\"busy\":true") && has(server.lastBody, "\"pct\":null"));
    // while it downloads, the page's questions are answered between percent steps, and nothing else is
    std::vector<int> pcts; int others = 0; bool sawRestart = false;
    server.onHandle = [&]() {
      server.page("GET", "/api/update"); JsonDocument d; deserializeJson(d, server.lastBody);
      if (server.lastCode == 200 && d["busy"].as<bool>()) { pcts.push_back(d["pct"].as<int>()); if (String(d["step"].as<const char*>()) == "RESTARTING") sawRestart = true; }
      server.page("GET", "/"); if (server.lastCode != 503) others++;
      server.page("POST", "/system", {{"a","restart"}}); if (server.lastCode != 503 || restartPending) others++;
    };
    int e0 = Update.ended;
    installPending = false; CHECK(installFrom(updBin, updMd5, updSha) && Update.ended == e0 + 1 && Update.got == fw);
    server.onHandle = nullptr; testActive = false;
    CHECK(pcts.size() >= 5 && pcts.front() == 0 && pcts.back() == 100 && std::is_sorted(pcts.begin(), pcts.end()) && sawRestart && others == 0 && !installing);
    server.page("GET", "/"); CHECK(server.lastCode == 200);                         // pages are back afterwards
    // a download that fails: the page is told why, and the board is not left "installing"
    g_web["https://example.org/fw2.bin"] = {404, ""};
    CHECK(!installFrom(updBin, updMd5, updSha) && !installing);
    server.page("GET", "/api/update"); CHECK(has(server.lastBody, "\"busy\":false") && has(server.lastBody, "\"error\":\"download failed"));
    g_web[updateUrl.s] = {404, ""}; updAvail = false; updLatest = ""; updErr = ""; updBin = ""; previousReleases.clear(); }
  // --- 2.2.0: the data feed (shared-contract.md v0.3): pieces over MQTT, shown with the other feeds ---
  { const std::string P = "mintyserver/feed/turbodmd/";
    auto piece = [](const std::string& extra) { return std::string("{\"label\":\"LEXUS BATTERY\",\"short\":\"LEX\",\"text\":\"67%\",\"value\":67,\"unit\":\"%\",\"level\":\"ok\",\"order\":10") + extra + "}"; };
    long now = (long)time(nullptr);
    server.authOk = true; exitNote(); endInfo(); testActive = false;
    featWeather = featNews = featFootball = featCountdown = false;
    CHECK(feedPrefix == "mintyserver/feed/turbodmd" && !featFeed);                    // off until the owner turns it on
    mqHost = "broker"; mqtt.disconnect(); mqtt.subs.clear(); mqttRetryAt = 0; tick(100);
    CHECK(!mqtt.connected() && mqtt.subs.empty());                                   // no Mintyserver feed: no broker
    { JsonDocument c; deserializeJson(c, capabilitiesJson().s);
      CHECK(String(c["product"].as<const char*>()) == "turbodmd" && c["feed"] == 1 && c["feed_on"] == false && String(c["colours"].as<const char*>()) == "rg" && c["scroll"] == false && c["bars"] == true && c["max_pieces"] == 48 && c["cols"] == 15); }
    mqtt.inject(P + "x", piece("")); CHECK(feedPieces.empty());                       // feed off: nothing is taken
    // turning it on (the private Mintyserver page) subscribes and says so
    server.page("GET", "/feeds"); CHECK(!has(server.lastBody, "Mintyserver") && !has(server.lastBody, "/mintyserver"));     // nothing leads to it
    server.page("GET", "/mintyserver"); CHECK(has(server.lastBody, "Caution - Do not activate MintyServer! Doing so could cause irreparable damage to your screen. Don't say you weren't warned!!") && has(server.lastBody, "name=feedPfx"));
    server.page("POST", "/mintyserver", {{"feedPfx"," mintyserver/feed/turbodmd/ "}});
    server.page("POST", "/feeds/toggle", {{"k","mintyserver"},{"back","/mintyserver"}}); CHECK(server.sent["Location"] == "/mintyserver");
    server.page("POST", "/feeds/connection", {{"src","m"},{"mqHost","broker"},{"mqPort","1883"}}); mqtt.subs.clear(); tick(100);
    CHECK(featFeed && feedPrefix == "mintyserver/feed/turbodmd" && mqtt.connected() && std::count(mqtt.subs.begin(), mqtt.subs.end(), "mintyserver/feed/turbodmd/+") == 1 && std::count(mqtt.subs.begin(), mqtt.subs.end(), "mintyserver/status") == 1);
    CHECK(has(mqtt.pub["turbodmd/a3a4a5/capabilities"], "\"feed_on\":true") && mqtt.pub["turbodmd/a3a4a5/state"] == "");
    server.page("GET", "/feeds"); CHECK(has(server.lastBody, "Mintyserver feeds") && !has(server.lastBody, "Mintyserver connection") && has(server.lastBody, "Home Assistant feeds"));
    server.page("GET", "/feeds/connection", {{"src","m"}}); CHECK(has(server.lastBody, "pill ok") && has(server.lastBody, "Connected to broker") && !has(server.lastBody, "Home Assistant"));
    // the contract's own example
    mqtt.inject(P + "lexus.battery", "{\"id\":\"lexus.battery\",\"label\":\"LEXUS BATTERY\",\"short\":\"LEX\",\"text\":\"67%\",\"value\":67,\"unit\":\"%\",\"level\":\"ok\",\"order\":10,\"min\":0,\"max\":100,\"ts\":1797540000,\"stale_after_s\":28800}");
    CHECK(feedPieces.size() == 1 && feedPieces[0].label == "LEXUS BATTERY" && feedPieces[0].shortName == "LEX" && feedPieces[0].text == "67%" && feedPieces[0].level == 1 && feedPieces[0].order == 10 && feedPieces[0].bar == 67 && feedPieces[0].staleAfter == 28800);
    CHECK(!noteMode && boardText() != "67%");                                         // never a message, no hold time
    // order, update in place, removal by an empty message, other topics left alone
    mqtt.inject(P + "z", "{\"text\":\"Z\",\"order\":1}"); mqtt.inject(P + "m", "{\"text\":\"x\"}");
    mqtt.inject(P + "lexus.battery", "{\"label\":\"LEXUS BATTERY\",\"text\":\"70%\",\"order\":10}");
    CHECK(feedPieces.size() == 3 && feedPieces[0].id == "z" && feedPieces[1].id == "lexus.battery" && feedPieces[1].text == "70%" && feedPieces[1].bar == -1 && feedPieces[2].id == "m" && feedPieces[2].text == "X");
    mqtt.inject(P + "z", ""); CHECK(feedPieces.size() == 2);
    mqtt.inject(P + "a/b", piece("")); mqtt.inject("mintyserver/feed/turbodmd_colour/q", piece("")); mqtt.inject(P + "bad", "not json"); mqtt.inject(P + "big", piece(",\"pad\":\"" + std::string(300, 'x') + "\""));
    CHECK(feedPieces.size() == 2 && feedIgnored == 2);
    // text is limited, other characters are blanks, a percentage needs no range, a range gives a bar
    feedClear(); feedActive = "mintyserver/feed/turbodmd";
    mqtt.inject(P + "t", "{\"text\":\"12\xC2\xB0" "c outside and far too long\",\"label\":\"living room temperature\",\"short\":\"LIVING\",\"value\":2.5,\"unit\":\"KW\",\"min\":0,\"max\":5}");
    CHECK(feedPieces[0].text == "12 C OUTSIDE AN" && feedPieces[0].label == "LIVING ROOM TEM" && feedPieces[0].shortName == "LIVI" && feedPieces[0].bar == 50);
    mqtt.inject(P + "u", "{\"text\":null,\"value\":null}"); CHECK(feedPieces.size() == 2 && feedPieces[1].text == "--" && feedPieces[1].bar == -1 && feedPieces[1].label == "U");
    mqtt.inject(P + "v", "{\"text\":\"4C\",\"value\":4,\"unit\":\"C\"}"); CHECK(feedPieces[2].bar == -1);
    // at most 48 listed and 24 switched on (2.3.0), but pieces already held still update
    feedItemsOff = "\n"; feedClear(); for (int i = 0; i < 60; i++) { char id[8]; snprintf(id, sizeof(id), "p%02d", i); mqtt.inject(P + id, piece(",\"order\":" + std::to_string(i))); }
    CHECK(feedPieces.size() == 48 && feedShownCount() == 24); mqtt.inject(P + "p03", "{\"text\":\"NEW\",\"order\":3}"); CHECK(feedPieces.size() == 48 && feedPieces[3].text == "NEW");
    feedItemsOff = "\n";
    // stale: only from the piece's own limit, or while Mintyserver says it is offline
    feedClear();
    mqtt.inject(P + "old", piece(",\"ts\":" + std::to_string(now - 7 * 3600) + ",\"stale_after_s\":28800"));
    mqtt.inject(P + "older", piece(",\"order\":11,\"ts\":" + std::to_string(now - 9 * 3600) + ",\"stale_after_s\":28800"));
    mqtt.inject(P + "nolimit", piece(",\"order\":12,\"ts\":1000"));
    CHECK(!feedStale(feedPieces[0]) && feedStale(feedPieces[1]) && !feedStale(feedPieces[2]) && feedServer == -1);
    mqtt.inject("mintyserver/status", "offline"); CHECK(feedStale(feedPieces[0]) && has(feedStatus().s, "Mintyserver offline"));
    mqtt.inject("mintyserver/status", "online"); CHECK(!feedStale(feedPieces[0]) && has(feedStatus().s, "3 pieces (1 stale) on mintyserver/feed/turbodmd, Mintyserver online"));
    server.page("GET", "/diag.txt"); CHECK(has(server.lastBody, "Data feed: 3 pieces (1 stale)"));
    // the page: three to a page, name left, reading right in the level's colour, stale dimmer, a bar under a range
    feedClear(); colourMode = 0; redGain = 100; greenGain = 0;
    mqtt.inject(P + "a", "{\"label\":\"LEXUS BATTERY\",\"short\":\"LEX\",\"text\":\"50%\",\"value\":50,\"unit\":\"%\",\"level\":\"ok\",\"order\":1}");
    mqtt.inject(P + "b", "{\"label\":\"POWERWALL\",\"text\":\"12%\",\"level\":\"alert\",\"order\":2}");
    mqtt.inject(P + "c", "{\"label\":\"FIAT BATTERY\",\"text\":\"40%\",\"value\":40,\"unit\":\"%\",\"level\":\"warn\",\"order\":3,\"ts\":" + std::to_string(now - 9 * 3600) + ",\"stale_after_s\":28800}");
    mqtt.inject(P + "d", "{\"label\":\"OUTSIDE\",\"text\":\"4C\",\"order\":4}");
    CHECK(infoAvailable(IP_FEED) && feedPages() == 2);
    alwaysClock = false;
    showInfoNow(); CHECK(infoPage == IP_FEED && showingText() == "data feed" && !noteMode);
    auto px = [&](int x, int y) { return std::make_pair((int)dma->R[y][x], (int)dma->G[y][x]); };
    CHECK(px(127, 0) == std::make_pair(0, 255) && px(0, 0) == std::make_pair(255, 128));      // row 1: green reading, name in orange
    CHECK(px(0, 8) == std::make_pair(0, 255) && px(63, 9) == std::make_pair(0, 255) && px(64, 8) == std::make_pair(0, 56) && px(127, 9) == std::make_pair(0, 56));   // its bar: half full
    CHECK(px(127, 11) == std::make_pair(255, 0) && px(0, 19) == std::make_pair(0, 0));               // row 2: red, no bar
    CHECK(px(127, 22) == std::make_pair(89, 52) && px(0, 30) == std::make_pair(89, 52) && px(127, 31) == std::make_pair(19, 11));   // row 3: stale amber is dimmer, and so is its bar
    tick(10200); CHECK(infoPage == IP_FEED && px(127, 12).first > 0 && px(127, 0) == std::make_pair(0, 0));   // page 2: one piece, centred
    tick(10200); CHECK(infoPage < 0);                                                  // both pages shown, back to the clock
    // 2.2.0: the small clock at the top right. Red, never the reading's colour, and the reading moves left of it
    { alwaysClock = true; clockLarge = false; bool was24 = clock24;
      clock24 = true; CHECK(cornerText().length() == 5 && cornerText()[2] == ':');
      clock24 = false; { String t = cornerText(); CHECK(t.endsWith("AM") || t.endsWith("PM")); }
      clock24 = true; infoPage = IP_FEED; infoStart = millis(); drawInfo();
      int red = 0, green = 0; for (int y = 0; y < 6; y++) for (int x = 128 - 19; x < 128; x++) { if (dma->R[y][x]) red++; if (dma->G[y][x]) green++; }
      CHECK(red > 20 && green == 0);                                   // only the red clock in its corner
      int left = 0; for (int y = 0; y < 7; y++) for (int x = 90; x < 128 - 19; x++) if (dma->G[y][x]) left++;
      CHECK(left > 0);                                                  // the green reading sits beside it, not under it
      CHECK(px(127, 11) == std::make_pair(255, 0));                     // rows below the clock still reach the edge
      clockLarge = true; drawInfo(); red = 0; for (int y = 0; y < 8; y++) for (int x = 128 - 31; x < 128 - 19; x++) if (dma->R[y][x] && !dma->G[y][x]) red++;
      CHECK(red > 5 && cornerW == 0);                                   // Large is wider, and the corner is released after the frame
      clockLarge = false; endInfo();
      alwaysClock = false; cornerPrepare(); CHECK(cornerW == 0); alwaysClock = true; cornerPrepare(); CHECK(cornerW == 19 && cornerH == 6); cornerOff();
      // the Mini clock setup page: the switch and the size
      server.authOk = true;
      server.page("GET", "/settings"); CHECK(has(server.lastBody, "Mini clock setup") && has(server.lastBody, "href=\"/settings/miniclock\""));
      server.page("GET", "/settings/miniclock"); CHECK(has(server.lastBody, "<body class=one>") && has(server.lastBody, "Show mini clock") && has(server.lastBody, "Mini clock size") && has(server.lastBody, "Mini clock colour"));
      server.page("POST", "/settings/miniclock", {{"size","1"}}); CHECK(alwaysClock && clockLarge && server.sent["Location"] == "/settings/miniclock");
      server.page("POST", "/settings/miniclock", {{"size","0"}}); CHECK(alwaysClock && !clockLarge);
      server.page("POST", "/settings/miniclock", {{"k","clock"}}); CHECK(!alwaysClock && !clockLarge && server.sent["Location"] == "/settings/miniclock"); server.page("POST", "/settings/miniclock", {{"k","clock"}}); CHECK(alwaysClock);
      server.page("GET", "/feeds/setup"); CHECK(server.sent["Location"] == "/settings/miniclock");
      clock24 = was24; alwaysClock = false; }
    // switched off: the board leaves the broker, and the pieces go
    server.page("POST", "/feeds/toggle", {{"k","mintyserver"},{"back","/mintyserver"}}); mqtt.subs.clear(); tick(100);
    CHECK(!featFeed && feedPieces.empty() && !infoAvailable(IP_FEED) && mqtt.subs.empty() && !mqtt.connected() && has(feedStatus().s, "off"));
    featFeed = true; mqHost = ""; server.page("POST", "/mintyserver", {{"feedPfx","bad/#"}}); CHECK(feedPrefix == "mintyserver/feed/turbodmd"); std::cout << "  no broker: " << feedStatus().s << "\n";
    featFeed = false; saveFeatures(); tick(100); feedIgnored = 0; redGain = 100; greenGain = 0; }
  // --- 2.2.0: the Feeds pages ---
  { server.authOk = true; exitNote(); endInfo(); testActive = false;
    featWeather = featNews = featFootball = featCountdown = featFeed = useHa = false;
    feedGroupsOff = "\n"; feedItemsOff = "\n"; fbKey = ""; cdDate = ""; wxLat = "51.5"; wxLon = "-0.1"; saveFeatures();
    // the menu: built-in feeds, the schedule and Home Assistant; nothing about Mintyserver; the words "live info" nowhere
    server.page("GET", "/feeds"); { const std::string& b = server.lastBody;
      CHECK(has(b, "<body class=one>") && has(b, "Built-in feeds") && has(b, "0 of 5 switched on") && !has(b, "Feed display schedule") && has(b, "Switched off") && has(b, "Home Assistant feeds") && !has(b, "ive info")); }
    server.page("GET", "/features"); CHECK(server.lastCode == 303 && server.sent["Location"] == "/feeds");
    server.page("GET", "/"); CHECK(!has(server.lastBody, "ive info") && !has(server.lastBody, "Timer") && has(server.lastBody, "Display order") && !has(server.lastBody, "Show the feeds now"));
    // built-in feeds: red OFF when ready, grey OFF that cannot be pressed until set up, green ON when on. One size for all three.
    server.page("GET", "/feeds/builtin"); { const std::string& b = server.lastBody;
      CHECK(has(b, "class='oo off'>OFF") && has(b, "class='oo na' disabled>OFF") && has(b, "Needs a date") && has(b, "/feeds/set?f=0") && !has(b, "Stock market") && has(b, "Football") && !has(b, "UK trains") && b.find("class='oo on'") == b.rfind("class='oo on'")); }
    server.page("POST", "/feeds/toggle", {{"k","b:0"},{"back","/feeds/builtin"}}); CHECK(featWeather && server.sent["Location"] == "/feeds/builtin");
    server.page("GET", "/feeds/builtin"); CHECK(has(server.lastBody, "class='oo on'>ON"));
    server.page("POST", "/feeds/toggle", {{"k","b:0"},{"back","/feeds/builtin"}}); CHECK(!featWeather);
    server.page("GET", "/feeds/builtin"); CHECK(has(server.lastBody, "Needs a football-data.org key") && has(server.lastBody, "class='oo na' disabled"));
    server.page("POST", "/feeds/toggle", {{"k","b:2"},{"back","/feeds/builtin"}}); CHECK(!featFootball);                    // whatever is posted
    server.page("GET", "/feeds/set", {{"f","2"}}); CHECK(has(server.lastBody, "class=actbar") && has(server.lastBody, "&lsaquo; Built-in feeds") && has(server.lastBody, "name=fbKey"));
    server.page("POST", "/feeds/set", {{"f","2"},{"fbKey","KEY-ABC"}}); CHECK(fbKey == "KEY-ABC" && server.sent["Location"] == "/feeds/set?f=2");
    server.page("GET", "/feeds/builtin"); CHECK(has(server.lastBody, "class='oo off'>OFF") && !has(server.lastBody, "KEY-ABC"));
    server.page("GET", "/feeds/set", {{"f","2"}}); CHECK(!has(server.lastBody, "KEY-ABC") && has(server.lastBody, "fbKey__clear") && has(server.lastBody, "*****"));
    server.page("POST", "/feeds/toggle", {{"k","b:2"},{"back","/feeds/builtin"}}); CHECK(featFootball);
    server.page("POST", "/feeds/set", {{"f","2"},{"fbKey__clear","1"}}); CHECK(!featFootball && fbKey == "");                     // key removed: grey OFF again
    server.page("POST", "/feeds/toggle", {{"k","x"},{"back","//evil.example/"}}); CHECK(server.sent["Location"] == "/feeds");      // never sends the browser elsewhere
    server.page("POST", "/feeds/toggle", {{"k","x"},{"back","https://evil.example/"}}); CHECK(server.sent["Location"] == "/feeds");
    // schedule
    CHECK(!server.routes.count("GET /feeds/schedule") && !server.routes.count("POST /feeds/schedule"));      // 2.7.0: the Display order page decides
    // readings: by group and one by one. Mintyserver's on its topic, Home Assistant's on the board's own.
    const std::string P = "mintyserver/feed/turbodmd/";
    auto piece = [](const char* label, const char* text, int order) { return std::string("{\"label\":\"") + label + "\",\"text\":\"" + text + "\",\"order\":" + std::to_string(order) + "}"; };
    featFeed = true; mqHost = "broker"; mqtt.disconnect(); mqtt.subs.clear(); mqttRetryAt = 0; tick(100);
    CHECK(mqtt.connected() && std::count(mqtt.subs.begin(), mqtt.subs.end(), "turbodmd/a3a4a5/feed/+") == 0);
    mqtt.inject(P + "lexus.range", piece("RANGE", "212 MI", 1)); mqtt.inject(P + "lexus.odometer", piece("ODOMETER", "18204 MI", 2)); mqtt.inject(P + "powerwall.battery", piece("POWERWALL", "60%", 3));
    CHECK(feedPieces.size() == 3);
    CHECK(feedShownCount() == 3 && infoAvailable(IP_FEED));
    server.page("GET", "/feeds/source", {{"src","m"}}); CHECK(has(server.lastBody, "<b>Lexus</b>") && has(server.lastBody, "<b>Powerwall</b>") && has(server.lastBody, "2 of 2 readings shown") && has(server.lastBody, "/feeds/readings?src=m&g=lexus"));
    server.page("GET", "/feeds/readings", {{"src","m"},{"g","lexus"}}); CHECK(has(server.lastBody, "<b>ODOMETER</b>") && has(server.lastBody, "18204 MI") && has(server.lastBody, "&lsaquo; Mintyserver feeds"));
    server.page("POST", "/feeds/toggle", {{"k","i:m:lexus.odometer"},{"back","/feeds/readings?src=m&g=lexus"}});
    CHECK(feedShownCount() == 2 && feedShownAt(0)->id == "lexus.range" && feedShownAt(1)->id == "powerwall.battery" && feedPages() == 1);
    server.page("GET", "/feeds/source", {{"src","m"}}); CHECK(has(server.lastBody, "1 of 2 readings shown"));
    server.page("POST", "/feeds/toggle", {{"k","g:m:lexus"},{"back","/feeds/source?src=m"}}); CHECK(feedShownCount() == 1 && feedShownAt(0)->id == "powerwall.battery");
    { int f0 = prefPut().count("fdGOff"); CHECK(f0 == 1); }                                                                         // remembered through a restart
    server.page("POST", "/feeds/toggle", {{"k","g:m:lexus"},{"back","/feeds/source?src=m"}}); server.page("POST", "/feeds/toggle", {{"k","i:m:lexus.odometer"},{"back","/feeds"}});
    CHECK(feedShownCount() == 3 && feedGroupsOff == "\n" && feedItemsOff == "\n");
    // long lists are split over pages, never scrolled
    for (int i = 0; i < 20; i++) { char id[24]; snprintf(id, sizeof(id), "house.r%02d", i); char lb[8]; snprintf(lb, sizeof(lb), "R%02d", i); mqtt.inject(P + id, piece(lb, "X", 10 + i)); }
    server.page("GET", "/feeds/readings", {{"src","m"},{"g","house"}}); CHECK(has(server.lastBody, "Page 1 of ") && has(server.lastBody, "<b>R00</b>") && !has(server.lastBody, "<b>R19</b>"));
    server.page("GET", "/feeds/readings", {{"src","m"},{"g","house"},{"p","1"}}); CHECK(!has(server.lastBody, "<b>R00</b>") && has(server.lastBody, "Page 2 of "));
    // when the feeds are due, every switched-on feed is shown, one after another
    feedClear(); mqtt.inject(P + "lexus.range", piece("RANGE", "212 MI", 1));
    featCountdown = true; cdDate = "2099-01-01"; exitNote(); stopAnimation(); endInfo();
    ordParse("b20,m20,c20"); orderChanged(); tick(300);
    CHECK(infoPage == IP_COUNTDOWN && infoOrdered);
    tick(20100); CHECK(infoPage == IP_FEED);
    tick(20100); CHECK(infoPage < 0);
    ordParse("c45"); orderChanged();
    // request limits: a shortest gap and a daily allowance for each source, whatever the settings say
    { for (int i = 0; i < 3; i++) { askedYet[i] = false; askCount[i] = 0; askDay[i] = -1; }
      CHECK(mayAsk(0)); countAsk(0); CHECK(!mayAsk(0));
      for (int n = 0; n < 50; n++) { refetchAllSoon(); tick(1000); CHECK(!mayAsk(0) || n * 1000UL + 1000 >= ASK_GAP_S[0] * 1000UL); }
      tick((ASK_GAP_S[0] + 1) * 1000UL); CHECK(mayAsk(0));
      askCount[2] = ASK_DAY_MAX[2]; askDay[2] = askToday(); askedYet[2] = false; CHECK(!mayAsk(2));          // today's allowance is used
      askDay[2] = askToday() - 1; CHECK(mayAsk(2) && askCount[2] == 0);                                        // a new day
      for (int i = 0; i < 3; i++) { askedYet[i] = false; askCount[i] = 0; } }
    // a board that used the broker before 2.2.0, without the Mintyserver feed, is a Home Assistant board
    { loadFeatures(); CHECK(!useHa && !featTimer && feedGroupsOff == "\n"); }       // a new board: no Home Assistant, no Timers
    feedClear(); featFeed = featCountdown = false; useHa = false; cdDate = "2026-12-25"; mqHost = ""; saveFeatures(); endInfo(); tick(100); }
  // --- signing in: own page, wrong password said plainly, "keep me signed in", sign out ---
  { server.authOk = false; adminPass = "open sesame"; forgetSessions(); loginFails = 0; loginLockUntil = 0;
    for (auto p : PAGES) { server.headers.clear(); server.page("GET", p); CHECK(server.lastCode == 303 && server.sent["Location"] == "/login"); }
    for (auto p : {"/text", "/mode", "/play", "/system", "/display", "/feeds/toggle", "/feeds/set", "/feeds/source", "/feeds/remove", "/feeds/reading", "/settings/miniclock", "/display/order", "/settings/panel", "/playing", "/feeds/connection", "/mintyserver", "/wifi", "/updates", "/settings/tests", "/infonow"}) { server.page("POST", p, {{"a","restart"}}); CHECK(server.lastCode == 401 && !restartPending); }
    server.page("GET", "/diag.txt"); CHECK(server.lastCode == 303);
    server.page("GET", "/family.css"); CHECK(server.lastCode == 200); server.page("GET", "/logo.png"); CHECK(server.lastCode == 200);
    server.page("GET", "/login"); CHECK(server.lastCode == 200 && has(server.lastBody, "Keep me signed in") && has(server.lastBody, ">Show</button>") && has(server.lastBody, "autocomplete=current-password") && !has(server.lastBody, "<nav>"));
    server.page("POST", "/login", {{"password","Open Sesame"},{"keep","1"}}); CHECK(server.lastCode == 200 && has(server.lastBody, "Wrong board password") && !server.sent.count("Set-Cookie"));
    server.page("POST", "/login", {{"password","open sesame"},{"keep","1"}});
    std::string ck = server.sent["Set-Cookie"]; CHECK(server.lastCode == 303 && server.sent["Location"] == "/" && ck.rfind("td=", 0) == 0 && has(ck, "Max-Age=31536000") && has(ck, "HttpOnly"));
    std::string tok = ck.substr(3, 32); CHECK(tok.find(';') == std::string::npos);
    server.headers["Cookie"] = "other=1; td=" + tok; server.page("GET", "/"); CHECK(server.lastCode == 200 && has(server.lastBody, "Display order"));
    server.page("GET", "/login"); CHECK(server.lastCode == 303);                                        // already in: straight to Home
    server.headers["Cookie"] = "xtd=" + tok; server.page("GET", "/"); CHECK(server.lastCode == 303);   // not our cookie
    server.headers["Cookie"] = "td=00000000000000000000000000000000"; server.page("GET", "/"); CHECK(server.lastCode == 303);
    server.headers["Cookie"] = "td="; server.page("GET", "/"); CHECK(server.lastCode == 303);
    server.page("POST", "/system", {{"a","pause"}}); CHECK(server.lastCode == 401 && !displayPaused && has(server.lastBody, "not signed in"));
    // remembered across a restart (stored), up to 5 devices
    CHECK(has(prefPut()["sess"], tok.c_str())); prefStrOverride()["sess"] = prefPut()["sess"]; for (auto& x : sessions) x = ""; loadSessions(); prefStrOverride().erase("sess");
    server.headers["Cookie"] = "td=" + tok; server.page("GET", "/wifi"); CHECK(server.lastCode == 200);
    // without the tick box the pass lasts only until the browser closes
    server.headers.clear(); server.page("POST", "/login", {{"password","open sesame"}}); CHECK(server.lastCode == 303 && !has(server.sent["Set-Cookie"], "Max-Age"));
    // sign out forgets this device only
    std::string tok2 = server.sent["Set-Cookie"].substr(3, 32);
    server.headers["Cookie"] = "td=" + tok2; server.page("POST", "/logout"); CHECK(server.lastCode == 303 && has(server.sent["Set-Cookie"], "Max-Age=0"));
    server.page("GET", "/"); CHECK(server.lastCode == 303);
    server.headers["Cookie"] = "td=" + tok; server.page("GET", "/"); CHECK(server.lastCode == 200);
    // five wrong tries: a minute's wait, even with the right password
    server.headers.clear(); for (int i = 0; i < 5; i++) server.page("POST", "/login", {{"password","guess"}});
    server.page("POST", "/login", {{"password","open sesame"}}); CHECK(server.lastCode == 200 && has(server.lastBody, "Too many wrong tries"));
    g_millis += 61000; server.page("POST", "/login", {{"password","open sesame"}}); CHECK(server.lastCode == 303);
    // a sixth device pushes the oldest one off; the newest five stay
    { std::string first = tok, last; server.headers.clear();
      for (int i = 0; i < 5; i++) { server.page("POST", "/login", {{"password","open sesame"},{"keep","1"}}); last = server.sent["Set-Cookie"].substr(3, 32); }
      server.headers["Cookie"] = "td=" + first; server.page("GET", "/"); CHECK(server.lastCode == 303);
      server.headers["Cookie"] = "td=" + last; server.page("GET", "/"); CHECK(server.lastCode == 200);
      tok = last; }
    // changing the password signs every device out
    server.headers["Cookie"] = "td=" + tok;
    server.page("POST", "/settings/password", {{"p1","secret1 "},{"p2","secret1 "}}); CHECK(has(server.lastBody, "NOT changed: the board password has a space") && adminPass == "open sesame");
    server.page("POST", "/settings/password", {{"p1","secret1"},{"p2","secret2"}}); CHECK(has(server.lastBody, "NOT changed: the two board passwords") && adminPass == "open sesame");
    server.page("POST", "/settings/password", {{"p1","abc"},{"p2","abc"}}); CHECK(has(server.lastBody, "NOT changed: the board password needs at least 6") && adminPass == "open sesame" && !restartPending);
    server.page("POST", "/settings/password", {{"p1","secret1"},{"p2","secret1"}}); CHECK(has(server.lastBody, "Board password changed") && adminPass == "secret1" && restartPending);
    restartPending = false; server.page("GET", "/"); CHECK(server.lastCode == 303);
    server.headers.clear(); server.authOk = true; }
  // --- Wi-Fi page: name on the network and time zone ---
  CHECK(cleanHost("Games Room!") == "gamesroom" && cleanHost("-my--board-") == "my--board" && cleanHost("") == "turbodmd" && cleanHost("TURBODMD-2") == "turbodmd-2" && cleanHost(String(std::string(50, 'a'))).length() == 30);
  restartPending = false; prefPut().clear();
  server.page("POST", "/wifi", {{"a","host"},{"host","turbodmd"}}); CHECK(!restartPending && server.lastCode == 303);            // no change, no restart
  server.page("POST", "/wifi", {{"a","host"},{"host","Games Room"}}); CHECK(hostName == "gamesroom" && restartPending && prefPut()["host"] == "gamesroom" && has(server.lastBody, "gamesroom.local"));
  restartPending = false; drawStartupInfo();
  { int top = 0, low = 0; for (int y = 0; y < 32; y++) for (int x = 0; x < 128; x++) { int v = max(dma->R[y][x], dma->G[y][x]); if (y < 21) top = max(top, v); else low = max(low, v); }
    CHECK(top > 0 && low == top); }                         // the .local address is as bright as the IP address
  testActive = false; server.page("GET", "/wifi/name"); CHECK(has(server.lastBody, "value=\"gamesroom\"")); server.page("GET", "/wifi"); CHECK(has(server.lastBody, "gamesroom.local"));
  hostName = "turbodmd"; saveFeatures();
  CHECK(tzName == "Europe/London" && String(tzPosix()) == "GMT0BST,M3.5.0/1,M10.5.0");
  server.page("POST", "/display/clock", {{"tz","America/New_York"}}); CHECK(tzName == "America/New_York" && String(tzPosix()) == "EST5EDT,M3.2.0,M11.1.0" && prefPut()["tz"] == "America/New_York");
  server.page("POST", "/display/clock", {{"tz","Mars/Olympus"}}); CHECK(tzName == "America/New_York");
  server.page("GET", "/display/clock"); CHECK(has(server.lastBody, "value=\"America/New_York\" selected"));
  tzName = "Europe/London"; saveFeatures();
  // --- setup hotspot page: no menu, clear messages ---
  apMode = true; wifiSsid = "";
  server.page("GET", "/setup"); CHECK(server.lastCode == 200 && !has(server.lastBody, "<nav>") && !has(server.lastBody, "Sign out") && has(server.lastBody, "HomeNet") && !has(server.lastBody, "Current admin password"));
  server.page("POST", "/setup", {{"ssid",""}}); CHECK(has(server.lastBody, "Pick a network first"));
  server.page("POST", "/setup", {{"ssid","HomeNet"},{"pass","pw"},{"apass","abc"}}); CHECK(has(server.lastBody, "NOT changed") && wifiSsid == "" && !restartPending);
  server.page("POST", "/setup", {{"ssid","HomeNet"},{"pass","pw"},{"apass","better-pass"}}); CHECK(wifiSsid == "HomeNet" && adminPass == "better-pass" && restartPending && has(server.lastBody, "turbodmd.local"));
  restartPending = false; apMode = false; testActive = false;
  // --- Home Assistant: the scorekeeper switch is removed, the rest keep their ids ---
  // --- Files page: reads the card, never writes it ---
  server.page("GET", "/files"); CHECK(server.lastCode == 200 && has(server.lastBody, "No card found") && has(server.lastBody, "Installed animations") && has(server.lastBody, "Installed fonts") && !has(server.lastBody, "Add "));
  server.page("GET", "/files/animations"); CHECK(server.lastCode == 200 && has(server.lastBody, "No card with animations") && !has(server.lastBody, "Search"));
  makeSynthCard("/tmp/rb/synth.img"); g_rawWrites = 0;
  insertCard("/tmp/rb/synth.img"); CHECK(sdOk && cardKind == KIND_RUNDMD && animTotal == 4 && enabledAnims.size() == 3 && cardText() == "Run-DMD card T001|TEST");
  server.page("GET", "/files"); CHECK(has(server.lastBody, "4 animations"));
  server.page("GET", "/files/animations"); { const std::string& b = server.lastBody;
    CHECK(has(b, "ATTACK_FROM_MARS_001") && has(b, "TWILIGHT_ZONE_003") && !has(b, "Page 1"));
    CHECK(has(b, "<b>ATTACK_FROM_MARS_002</b><span>No. 2 &middot; switched off on the card</span>") && has(b, "<b>MEDIEVAL_MADNESS_012</b><span>No. 3</span>")); }
  server.page("GET", "/files/animations", {{"q","<script>alert(1)</script>"}}); CHECK(!has(server.lastBody, "<script>alert"));
  server.page("GET", "/files/animations", {{"q","mars"}}); CHECK(has(server.lastBody, "ATTACK_FROM_MARS_002") && !has(server.lastBody, "TWILIGHT") && !has(server.lastBody, "<script>alert"));
  server.page("GET", "/files/animations", {{"q","zzz"}}); CHECK(has(server.lastBody, "No animation has"));
  server.page("POST", "/play", {{"a","3"},{"back","/files/animations?p=0&q=MED"}}); CHECK(server.lastCode == 303 && server.sent["Location"] == "/files/animations?p=0&q=MED" && player.active && player.name == "MEDIEVAL_MADNESS_012");
  stopAnimation();
  server.page("GET", "/files/animations", {{"p","7"}}); CHECK(server.lastCode == 303 && server.sent["Location"] == "/files/animations?p=0&q=");
  server.page("POST", "/play", {{"a","twilight"}}); CHECK(player.active && player.name == "TWILIGHT_ZONE_003"); stopAnimation();
  server.page("POST", "/play", {{"a","NOPE"},{"back","http://evil.example/"}}); CHECK(server.sent["Location"] == "/" && !player.active);
  server.page("GET", "/"); CHECK(has(server.lastBody, "No animation called &quot;NOPE&quot; was found"));
  server.page("POST", "/play", {{"random","1"}}); CHECK(player.active); stopAnimation();
  CHECK(g_rawWrites == 0);
  insertCard(nullptr); CHECK(!sdOk);
  server.page("GET", "/nope"); CHECK(server.lastCode == 404);
  exitNote(); showCurrent();
}

// ---------------- 2.3.0: run once as a new board and once with the settings 2.2.0 left behind ----------------
int bmpWidth(const std::string& b) { int32_t w = 0; if (b.size() > 22) memcpy(&w, b.data() + 18, 4); return w; }
void v23tests(bool upgraded) {
  std::cout << (upgraded ? "2.3.0 on a board upgraded from 2.2.0\n" : "2.3.0 on a new board\n");
  int before = fails;
  prefStrOverride().clear(); prefIntOverride().clear();
  if (upgraded) {     // what a 2.2.0 board with the Mintyserver feed, a large corner clock and a 12-hour clock has stored (nothing 2.3.0 adds)
    auto& n = prefIntOverride(); auto& t = prefStrOverride();
    n["holdmin"] = 20; n["bright"] = 51; n["rgain"] = 100; n["ggain"] = 60; n["clock24"] = 0; n["animevery"] = 0;
    n["fWx"] = 1; n["fFeed"] = 1; n["fMqtt"] = 1; n["useHa"] = 0; n["aClock"] = 1; n["cLarge"] = 1; n["icol"] = 1; n["ievery"] = 3; n["isecs"] = 12; n["mqPort"] = 1883;
    t["feedPfx"] = "mintyserver/feed/turbodmd"; t["mqHost"] = "192.168.1.103"; t["mqUser"] = "board"; t["fdGOff"] = "\nm:fiat\n"; t["fdIOff"] = "\nm:lexus.odometer\n";
    t["apass"] = "a-changed-password"; t["wxPlace"] = "LEEDS"; n["splOn"] = 0; n["splSecs"] = 8;
  }
  loadSettings(); loadFeatures(); loadWaiting();
  server.headers.clear(); server.authOk = true; apMode = false; displayPaused = false; applyBrightness(true);
  exitNote(); endInfo(); testActive = false; stopAnimation(); tick(100);
  // nothing 2.2.0 saved is lost, and everything new starts at its default
  CHECK(wmSetFont == 1 && wmSetSize == 1 && wmSetCol == 2 && wmHoldN == 30 && wmHoldUnit == 0 && wmWaiting.empty());
  if (upgraded) CHECK(holdMin == 20 && !clock24 && animEveryMin == 0 && featFeed && !useHa && clockLarge && wxPlace == "LEEDS" && feedListHas(feedItemsOff, "m:lexus.odometer") && feedListHas(feedGroupsOff, "m:fiat") && adminPass == "a-changed-password");
  else CHECK(holdMin == 10 && clock24 && !featFeed && adminPass == ADMIN_PASS);
  // --- the clock: Run 18, in the middle, and no date under it ---
  { featWeather = false; colourMode = 0; redGain = 100; greenGain = 0;
    drawClock();
    int top = 99, bottom = -1, left = 999, right = -1;
    for (int y = 0; y < 32; y++) for (int x = 0; x < 128; x++) if (dma->R[y][x] || dma->G[y][x]) { top = std::min(top, y); bottom = std::max(bottom, y); left = std::min(left, x); right = std::max(right, x); }
    CHECK(top == 7 && bottom == 24);                                     // 18 lights high, nothing below it where the date used to be
    time_t now = time(nullptr); struct tm t; localtime_r(&now, &t); char hm[10];
    snprintf(hm, sizeof(hm), clock24 ? "%02d:%02d" : "%d:%02d", clock24 ? t.tm_hour : (t.tm_hour + 11) % 12 + 1, t.tm_min); if (!clock24) strcat(hm, t.tm_hour < 12 ? "AM" : "PM");
    int w = run18Width(hm); CHECK(w <= 94 && left >= (128 - w) / 2 && right <= (128 - w) / 2 + w - 1 && right - left > w - 20);
    CHECK(run18Width("12:01AM") == 91 && run18Width("10:56AM") == 94 && run18Width("") == 0); }
  // --- every page answers, with the two tabs, and uses the "one screen" layout ---
  for (auto p : {"/", "/message", "/message/scheduled", "/settings", "/settings/tests", "/settings/system"}) {
    server.page("GET", p); const std::string& b = server.lastBody;
    CHECK(server.lastCode == 200 && has(b, "<body class=one>") && has(b, "<span>About</span></a></nav>") && has(b, "<div id=splash><img src='/logo.png") && has(b, "Version " FW_VERSION "</div>") && has(b, "},3000)"));
    server.page("GET", "/settings/password"); CHECK(server.lastCode == 200 && has(server.lastBody, "action=/logout") && has(server.lastBody, ">Sign out</button>"));   // 2.13.0: Sign out with the board password only
    for (const char* q : {"/", "/files", "/settings", "/feeds", "/wifi", "/diag", "/diag/report"}) { server.page("GET", q); CHECK(server.lastCode == 200 && !has(server.lastBody, "Sign out")); }
    if (server.lastCode != 200) std::cout << "  page " << p << "\n";
  }
  // --- Home: the panel's picture, two rows, no heading and no "Showing" line ---
  server.page("GET", "/"); { const std::string& b = server.lastBody;
    CHECK(has(b, "class=hpv") && has(b, "src=/preview.bmp") && has(b, "Display a message</b>") && has(b, "Display order") && has(b, "Feeds</b>") && !has(b, "Board setup") && !has(b, "What to display") && !has(b, "<div class=title>") && !has(b, "Showing") && !has(b, "Feeds and animations") && !has(b, "Colour test") && !has(b, "Restart") && !has(b, "Remove message now")); }
  { server.page("GET", "/preview.bmp"); std::string sign = server.sent["X-Picture"]; CHECK(sign.size() && server.lastCode == 200);      // sent again only when it has changed
    server.page("GET", ("/preview.bmp?seen=" + sign).c_str()); CHECK(server.lastCode == 204 && server.lastBody.empty() && server.sent["X-Picture"] == sign);
    shadow[4095] ^= 0x10; server.page("GET", ("/preview.bmp?seen=" + sign).c_str()); CHECK(server.lastCode == 200 && server.lastBody.size() == 54 + 1024 + 4096 && server.sent["X-Picture"] != sign); shadow[4095] ^= 0x10;
    server.page("GET", "/preview.bmp?seen="); CHECK(server.lastCode == 200);
    server.page("GET", "/"); CHECK(has(server.lastBody, "/preview.bmp?seen=")); server.page("GET", "/settings/system"); CHECK(has(server.lastBody, "data-whole")); }
  server.page("GET", "/preview.bmp"); CHECK(server.lastCode == 200 && server.lastBody.size() == 54 + 1024 + 4096 && server.lastBody.substr(0, 2) == "BM" && bmpWidth(server.lastBody) == 128);
  { brightness = 26; applyBrightness(true); drawClock(); server.page("GET", "/preview.bmp");            // a dim panel, a bright picture
    int lit = 0; for (size_t i = 54 + 1024; i < server.lastBody.size(); i++) if ((uint8_t)server.lastBody[i] == 0xF0) lit++; CHECK(lit > 150); brightness = 128; applyBrightness(true); }
  // --- splash: always, for three seconds, whatever an older version saved; its old page opens Settings ---
  server.page("GET", "/settings"); CHECK(has(server.lastBody, "},3000)") && !has(server.lastBody, "Splash screen"));
  server.page("GET", "/settings/splash"); CHECK(server.lastCode == 303 && server.sent["Location"] == "/settings");
  if (upgraded) CHECK(prefRemoved().count("splOn") && prefRemoved().count("splSecs"));
  server.page("GET", "/"); CHECK(has(server.lastBody, "<div id=splash>") && has(server.lastBody, "},3000)"));
  apMode = true; CHECK(splashHtml() == ""); apMode = false;      // not while the board runs its own set-up network
  // --- Settings: the tests and the system buttons moved here, and come back here ---
  server.page("POST", "/system", {{"a","resume"},{"back","http://evil.example/"}}); CHECK(server.sent["Location"] == "/");
  server.page("POST", "/system", {{"a","pause"},{"back","/settings/system"}}); CHECK(displayPaused && server.sent["Location"] == "/settings/system");
  server.page("GET", "/settings"); CHECK(has(server.lastBody, "Paused")); server.page("POST", "/system", {{"a","resume"},{"back","/settings/system"}}); CHECK(!displayPaused);
  // --- What to display is gone (2.8.0): its address leads to the Display order ---
  server.page("GET", "/what"); CHECK(server.lastCode == 303 && server.sent["Location"] == "/display/order");
  // --- how a message is laid out: wrapped when it fits, one scrolling line when it does not ---
  { WLayout a = wmLayout("Hi", 1, 1); CHECK(!a.scroll && a.lines.size() == 1 && a.lines[0] == "Hi");
    WLayout b = wmLayout("Dinner is ready in ten", 1, 0); CHECK(!b.scroll && b.lines.size() == 2 && b.lines[0] == "Dinner is ready" && b.lines[1] == "in ten");   // Arcade Small: 16 letters across, 3 lines down
    WLayout c = wmLayout("one|two|three", 2, 0); CHECK(!c.scroll && c.lines.size() == 3);
    WLayout d = wmLayout("Dinner is ready in ten minutes", 1, 2); CHECK(d.scroll && d.line == "Dinner is ready in ten minutes" && d.stripW == 30 * 24);
    WLayout e = wmLayout("Supercalifragilistic", 1, 0); CHECK(e.scroll);                                 // a single word wider than the panel
    WLayout f = wmLayout("hello", 0, 2); CHECK(!f.scroll && f.lines[0] == "HELLO" && wmTextW(wmFace(0, 2), "HELLO") == 5 * 18 - 3);   // Classic is capitals
    CHECK(wmLineH(wmFace(1, 0)) == 8 && wmLineH(wmFace(1, 2)) == 24 && wmLineH(wmFace(3, 0)) == 13 && wmLineH(wmFace(3, 1)) == 18 && wmLineH(wmFace(3, 2)) == 26);
    CHECK(wmPrepare("caf\xC3\xA9\nbar", false) == "caf|bar"); }
  // --- Send: shown at once in the chosen font and colour, for the time chosen, and the choices are remembered ---
  server.page("POST", "/message", {{"text","Hi"},{"font","arcade"},{"size","large"},{"colour","green"},{"hold_n","5"},{"hold_unit","minutes"},{"when","now"}});
  CHECK(server.lastCode == 303 && server.sent["Location"] == "/" && noteMode && wmOn && showingText() == "message" && boardText() == "Hi" && holdArmed && holdMs == 300000UL);
  { int lit = 0, other = 0, top = 99, bottom = -1; for (int y = 0; y < 32; y++) for (int x = 0; x < 128; x++) { if (dma->G[y][x] == 255 && dma->R[y][x] == 0) { lit++; top = std::min(top, y); bottom = std::max(bottom, y); } else if (dma->R[y][x] || dma->G[y][x]) other++; }
    CHECK(lit > 100 && other == 0 && top >= 4 && bottom <= 27 && bottom - top >= 18); }                  // green only, 24 high letters, in the middle
  CHECK(wmSetFont == 1 && wmSetSize == 2 && wmSetCol == 1 && wmHoldN == 5 && wmHoldUnit == 0);
  server.page("GET", "/message"); CHECK(has(server.lastBody, "value=large selected") && has(server.lastBody, "name=colour value=green") && has(server.lastBody, "<option selected>5</option>") && has(server.lastBody, ">Send now</button>") && has(server.lastBody, "id=sl>Schedule</button>"));
  server.page("GET", "/"); CHECK(has(server.lastBody, "Remove message now"));
  tick(299000); CHECK(noteMode); tick(1500); CHECK(!noteMode && showingText() == "clock");              // five minutes, then the clock
  // "Until I change it" stays; Remove message now ends it
  server.page("POST", "/message", {{"text","Stay"},{"font","classic"},{"size","medium"},{"colour","red"},{"hold_n","5"},{"hold_unit","forever"},{"when","now"}});
  CHECK(noteMode && !holdArmed && wmHoldUnit == 2); tick(3600000); CHECK(noteMode);
  { int red = 0, other = 0; for (int y = 0; y < 32; y++) for (int x = 0; x < 128; x++) { if (dma->R[y][x] == 255 && dma->G[y][x] == 0) red++; else if (dma->R[y][x] || dma->G[y][x]) other++; } CHECK(red > 60 && other == 0); }
  server.page("POST", "/mode", {{"m","dmd"}}); CHECK(!noteMode);
  // a message that does not fit scrolls: the lights move, from the right edge to the left
  server.page("POST", "/message", {{"text","The quick brown fox jumps over the lazy dog"},{"font","terminal"},{"size","large"},{"colour","amber"},{"hold_n","1"},{"hold_unit","hours"},{"when","now"}});
  CHECK(noteMode && wmLay.scroll && holdMs == 3600000UL);
  { auto leftmost = [] { for (int x = 0; x < 128; x++) for (int y = 0; y < 32; y++) if (dma->R[y][x]) return x; return 999; };
    tick(500); int a = leftmost(); tick(500); int b = leftmost(); CHECK(a > 60 && a < 128 && b < a && a - b >= 25 && a - b <= 35);     // 60 lights a second
    tick(20000); CHECK(litPixels() > 50); }
  // a message from Mintyserver (the Vestaboard way) replaces it and is drawn on tiles as before
  noteText("TILES"); CHECK(noteMode && !wmOn && boardText() == "TILES"); exitNote();
  server.page("POST", "/message", {{"text","   "},{"when","now"}}); CHECK(!noteMode && server.sent["Location"] == "/message");      // nothing to show
  // --- the pictures the page shows ---
  server.page("GET", "/message/preview.bmp", {{"t","Hi"},{"f","arcade"},{"z","medium"},{"c","orange"}});
  CHECK(server.lastCode == 200 && bmpWidth(server.lastBody) == 128 && server.lastBody.size() == 62 + 16 * 32 && (uint8_t)server.lastBody[60] == 255 && (uint8_t)server.lastBody[59] == 102);
  { int lit = 0; for (size_t i = 62; i < server.lastBody.size(); i++) lit += __builtin_popcount((uint8_t)server.lastBody[i]); CHECK(lit > 40); }
  server.page("GET", "/message/preview.bmp", {{"t","Dinner is ready in ten minutes"},{"f","arcade"},{"z","large"},{"c","red"}}); CHECK(bmpWidth(server.lastBody) == 720);
  server.page("GET", "/message/preview.bmp", {{"t","Dinner is ready in ten minutes"},{"f","arcade"},{"z","large"},{"c","red"},{"crop","1"}}); CHECK(bmpWidth(server.lastBody) == 128);
  { std::string longText(255, 'W'); server.page("GET", "/message/preview.bmp", {{"t",longText},{"f","arcade"},{"z","large"},{"c","red"}}); CHECK(bmpWidth(server.lastBody) == 1600); }   // never a huge picture
  // --- Schedule: up to five wait, each can be changed or cancelled, and they survive a restart ---
  prefPut().clear();
  for (int i = 0; i < 5; i++) { std::string n = std::to_string(10 * (i + 1));
    server.page("POST", "/message", {{"text","Later " + n},{"font","silkscreen"},{"size","small"},{"colour","amber"},{"hold_n","2"},{"hold_unit","hours"},{"when","in"},{"in_n",n},{"in_unit","minutes"}});
    CHECK(server.sent["Location"] == "/message/scheduled" && (int)wmWaiting.size() == i + 1 && !noteMode); }
  server.page("POST", "/message", {{"text","One too many"},{"when","in"},{"in_n","5"},{"in_unit","minutes"}}); CHECK(server.sent["Location"] == "/message?full=1" && wmWaiting.size() == 5);
  server.page("GET", "/message", {{"full","1"}}); CHECK(has(server.lastBody, "Five messages are already waiting") && has(server.lastBody, "5 of 5 waiting"));
  server.page("GET", "/"); CHECK(has(server.lastBody, "5 waiting"));
  server.page("GET", "/message/scheduled"); { const std::string& b = server.lastBody; int n = 0; for (size_t q = 0; (q = b.find(">Remove</button>", q)) != std::string::npos; q++) n++;
    CHECK(n == 5 && has(b, "Later 10") && has(b, "for 2 hours") && has(b, "Today ") + has(b, "Tomorrow ") >= 1 && has(b, "&crop=1") && has(b, ">Edit</a>")); }
  CHECK(wmWaiting[0].text == "Later 10" && wmWaiting[4].text == "Later 50" && wmWaiting[0].holdS == 7200 && wmWaiting[0].font == 2 && wmWaiting[0].size == 0 && wmWaiting[0].col == 2);
  { uint32_t id = wmWaiting[1].id; std::string ids = std::to_string(id);
    server.page("GET", "/message", {{"edit",ids}}); CHECK(has(server.lastBody, ">Later 20</textarea>") && has(server.lastBody, ("name=edit value='" + ids + "'").c_str()) && has(server.lastBody, "id=sl>Schedule</button>") && has(server.lastBody, "value=silkscreen selected") && has(server.lastBody, "value=hours selected"));
    server.page("POST", "/message", {{"edit",ids},{"text","Changed"},{"font","arcade"},{"size","small"},{"colour","red"},{"hold_n","10"},{"hold_unit","minutes"},{"when","in"},{"in_n","3"},{"in_unit","hours"}});
    CHECK(wmWaiting.size() == 5 && waitingIndex(id) < 0 && wmWaiting[4].text == "Changed" && wmWaiting[4].holdS == 600);          // took the old one's place, now the last to be shown
    server.page("POST", "/message/cancel", {{"id",std::to_string(wmWaiting[4].id)}}); CHECK(wmWaiting.size() == 4 && server.sent["Location"] == "/message/scheduled"); }
  { std::string saved = prefPut()["wmSched"]; CHECK(saved.find("Later 10") != std::string::npos && saved.find("Changed") == std::string::npos);
    prefStrOverride()["wmSched"] = saved; wmWaiting.clear(); loadWaiting(); CHECK(wmWaiting.size() == 4 && wmWaiting[0].text == "Later 10" && wmWaiting[0].font == 2 && wmWaiting[0].holdS == 7200);
    prefStrOverride()["wmSched"] = "not json"; loadWaiting(); CHECK(wmWaiting.empty()); prefStrOverride()["wmSched"] = saved; loadWaiting(); }
  // its time comes: shown by itself, and gone from the list (the later of two due together wins)
  wmWaiting[0].at = (uint32_t)time(nullptr) - 5; wmWaiting[1].at = (uint32_t)time(nullptr) - 1; tick(1200);
  CHECK(noteMode && wmOn && boardText() == "Later 30" && wmWaiting.size() == 2 && holdMs == 7200000UL && wmFont == 2);
  server.page("POST", "/message", {{"edit",std::to_string(wmWaiting[0].id)},{"text","Now instead"},{"when","now"}}); CHECK(wmWaiting.size() == 1 && boardText() == "Now instead");   // Send on a waiting message shows it now
  wmWaiting.clear(); saveWaiting(); exitNote();
  // --- the 24 squares: readings chosen, Mintyserver and Home Assistant together ---
  { std::string P = "mintyserver/feed/turbodmd/";
    featFeed = true; mqHost = "broker"; useHa = true; haUrl = "http://10.0.0.9:8123"; haToken = "tok"; haLinked = true; haOn = "\n"; mqHost = "broker"; feedPrefix = "mintyserver/feed/turbodmd"; feedGroupsOff = "\n"; feedItemsOff = "\n"; mqttReconnect = true; mqttRetryAt = 0; tick(200); feedClear();
    auto piece = [](int order) { return "{\"text\":\"X\",\"label\":\"R" + std::to_string(order) + "\",\"order\":" + std::to_string(order) + "}"; };
    for (int i = 0; i < 20; i++) mqtt.inject(P + "house.r" + std::to_string(100 + i), piece(100 + i));
    for (int i = 0; i < 3; i++) { HaItem it; it.id = ("sensor.r" + std::to_string(i)).c_str(); it.full = "Room"; it.text = "21"; it.kind = 0; feedListFlip(haOn, it.id); haPut(it, 1); }
    haCount[0] = 9; haListed = haConnected = true; haListAt = millis(); haError = "";
    CHECK(feedPieces.size() == 23 && feedShownCount() == 23);
    server.page("GET", "/feeds/readings", {{"src","m"},{"g","house"}}); { const std::string& b = server.lastBody; int f = 0; for (size_t q = 0; (q = b.find("<i class=f></i>", q)) != std::string::npos; q++) f++;
      CHECK(f == 23 && has(b, "<b>23 of 24</b> readings chosen") && has(b, "Page 1 of 5") && !has(b, "No more space")); }
    server.page("GET", "/feeds/source", {{"src","h"}}); CHECK(has(server.lastBody, "<b>23 of 24</b>"));
    mqtt.inject(P + "car.a", piece(300)); CHECK(feedShownCount() == 24 && !feedListHas(feedItemsOff, "m:car.a"));
    mqtt.inject(P + "car.b", piece(301));              // the squares are full: new readings start switched off
    CHECK(feedPieces.size() == 25 && feedShownCount() == 24 && feedListHas(feedItemsOff, "m:car.b"));
    server.page("POST", "/feeds/toggle", {{"k","i:m:car.b"},{"back","/feeds/readings?src=m&g=car"}});
    CHECK(server.sent["Location"] == "/feeds/readings?src=m&g=car&full=1" && feedListHas(feedItemsOff, "m:car.b"));
    server.page("GET", "/feeds/readings", {{"src","m"},{"g","car"},{"full","1"}});
    CHECK(has(server.lastBody, "No more space. Switch off one or more readings before trying to add more.") && has(server.lastBody, "<i class='f full'></i>") && has(server.lastBody, "<b>24 of 24</b>"));
    server.page("POST", "/feeds/toggle", {{"k","i:m:house.r100"},{"back","/feeds/readings?src=m&g=house"}}); CHECK(feedShownCount() == 23 && server.sent["Location"] == "/feeds/readings?src=m&g=house");
    server.page("POST", "/feeds/toggle", {{"k","i:m:car.b"},{"back","/feeds/readings?src=m&g=car"}}); CHECK(feedShownCount() == 24 && !feedListHas(feedItemsOff, "m:car.b"));
    // a whole group is refused the same way when it would not fit
    server.page("POST", "/feeds/toggle", {{"k","g:h:temperature"},{"back","/feeds/source?src=h"}}); CHECK(feedShownCount() == 21 && feedListHas(feedGroupsOff, "h:temperature"));
    server.page("POST", "/feeds/toggle", {{"k","i:m:house.r100"},{"back","/feeds"}}); CHECK(feedShownCount() == 22);
    for (int i = 0; i < 2; i++) mqtt.inject(P + "pool.p" + std::to_string(i), piece(400 + i)); CHECK(feedShownCount() == 24);
    server.page("POST", "/feeds/toggle", {{"k","g:h:temperature"},{"back","/feeds/source?src=h"}}); CHECK(server.sent["Location"] == "/feeds/source?src=h&full=1" && feedListHas(feedGroupsOff, "h:temperature"));
    // the list holds 48. When it is full, a switched-off reading with a higher order makes way; one that is switched on never does
    for (int i = 0; i < 30; i++) mqtt.inject(P + "extra.e" + std::to_string(i), piece(500 + i));
    CHECK(feedCount('m') == 48 && feedShownCount() == 24);
    { bool last = false, over = false; for (auto& q : feedPieces) { if (q.id == "extra.e23") last = true; if (q.id == "extra.e24") over = true; } CHECK(last && !over); }
    mqtt.inject(P + "early.one", piece(5));
    { bool early = false, last = false; int on = 0; for (auto& q : feedPieces) { if (q.id == "early.one") early = true; if (q.id == "extra.e23") last = true; if (feedIsOn(q)) on++; }
      CHECK(feedCount('m') == 48 && early && !last && on == 24 && feedPieces[0].id == "early.one" && !feedIsOn(feedPieces[0])); }
    CHECK(capabilitiesJson().indexOf("\"max_pieces\":48") > 0);
    // the panel shows only the 24 that are on
    CHECK(feedPages() == 8 && feedShownAt(23) && !feedShownAt(24));
    feedClear(); feedItemsOff = "\n"; feedGroupsOff = "\n"; useHa = false; haLinked = false; haUrl = haToken = ""; haOn = "\n"; featFeed = false; saveFeatures(); tick(200); }
  // --- wording: nothing sends people to a page that no longer exists, and no date is offered anywhere ---
  featFeed = true; mqHost = "broker"; mqtt.conn = false; mqttRetryAt = millis() + 600000; { bool old = false, found = false; for (auto& p : diagProblems()) { if (p.indexOf("Features page") >= 0) old = true; if (p.indexOf("Connection information") >= 0) found = true; } CHECK(!old && found); } featFeed = false;
  server.page("GET", "/display"); CHECK(!has(server.lastBody, " date") && !has(server.lastBody, ">Date") && !has(server.lastBody, "Date<"));
  prefStrOverride().clear(); prefIntOverride().clear(); loadSettings(); loadFeatures(); loadWaiting();
  server.authOk = true; exitNote(); tick(100);
  std::cout << (fails == before ? "  passed\n" : "  FAILED\n");
}
// 2.5.0: the Display page (brightness, dark period, Clock row), the Clock page, and readings that arrive switched off.
void v25tests(bool upgraded) {
  std::cout << (upgraded ? "2.5.0 on a board upgraded from 2.4.0\n" : "2.5.0 on a new board\n");
  int before = fails;
  prefStrOverride().clear(); prefIntOverride().clear();
  feedLearn = 0; feedLearnSet = false; feedSeen = "\n";
  if (upgraded) {     // what a 2.4.0 board has stored: 20 % brightness, a schedule that is dark overnight, a 12-hour clock, the feed in use
    auto& n = prefIntOverride(); auto& t = prefStrOverride();
    n["bright"] = 51; n["schedOn"] = 1; n["clock24"] = 0; n["rgain"] = 100; n["ggain"] = 60; n["cmode"] = 1; n["holdmin"] = 20;
    n["fFeed"] = 1; n["fMqtt"] = 1; n["useHa"] = 0; n["mqPort"] = 1883;
    t["sched"] = "480-1320=100@0;1320-1440=30@0;0-405=0@0;720-780=0@3;";
    t["feedPfx"] = "mintyserver/feed/turbodmd"; t["mqHost"] = "192.168.1.103"; t["fdIOff"] = "\nm:lexus.odometer\n";
  }
  loadSettings(); loadFeatures(); loadWaiting();
  server.headers.clear(); server.authOk = true; apMode = false; displayPaused = false; applyBrightness(true);
  exitNote(); endInfo(); testActive = false; stopAnimation(); tick(100);
  // brightness 80 %, the clock Run 18 in red, and the old schedule's every-day dark time kept as the dark period
  CHECK(brightnessPct() == 80 && clockFont == 0 && clockSize == 18 && clockCol == 0);
  CHECK(prefPutInt()["setv"] == 29);
  if (upgraded) CHECK(darkOn && darkFrom == 0 && darkTo == 420 && !clock24 && holdMin == 20 && feedLearn == -1 && colourMode == 1 && feedListHas(feedItemsOff, "m:lexus.odometer"));
  else CHECK(!darkOn && darkFrom == 0 && darkTo == 480 && clock24 && feedLearn == 0);
  // --- the Display page ---
  { server.page("GET", "/display"); const std::string& b = server.lastBody;
    CHECK(server.lastCode == 200 && has(b, "<div class=title>Board setup</div>") && !has(b, "class=hpv") && !has(b, "Showing") && !has(b, "Colours") && !has(b, "lights a dark"));
    CHECK(has(b, "<b>Display brightness</b><select name=bright form=bs>") && has(b, "<option value=80 selected>80%</option>") && has(b, "<option value=10>10%</option>") && has(b, "<option value=100>100%</option>"));
    CHECK(has(b, "<b>Dark period</b>") && b.find("<b>Display brightness</b>") < b.find("<b>Dark period</b>") && !has(b, "/display/"));       // 2.9.0: on this page, below the brightness
    CHECK(has(b, upgraded ? "class='oo on'>ON" : "class='oo off'>OFF") && has(b, "Screen stays on all the time") && has(b, "Turn off the screen between these times"));
    CHECK(has(b, "name=dark_from") && has(b, "name=dark_to") && has(b, upgraded ? "<option selected>07:00</option>" : "<option selected>08:00</option>"));
    { server.page("GET", "/settings"); const std::string d = server.lastBody; server.page("GET", "/display"); CHECK(has(d, "/display/clock") && has(d, std::string("Run 18 &middot; Red &middot; ") + (upgraded ? "12h" : "24h"))); }
    CHECK(!has(b, "What plays") && !has(b, "Display order") && !has(b, "Clock setup") && has(b, ">Save<"));          // 2.13.0: each choice is kept as it is made
    CHECK(!has(b, "name=clock24") && !has(b, "name=rgain") && !has(b, "name=sched")); }
  // --- the Clock page ---
  { server.page("GET", "/display/clock"); const std::string& b = server.lastBody;
    CHECK(server.lastCode == 200 && !has(b, "Show clock") && !has(b, "checkbox") && has(b, "12h clock") && has(b, "24h clock") && has(b, "Clock digits colour"));
    for (const char* x : {">Red</button>", ">Green</button>", ">Amber</button>", ">Fire</button>", ">Traffic lights</button>", ">Meadow</button>", "Run", "Bold", "Arcade", "Silkscreen", "Terminal"}) CHECK(has(b, x));
    CHECK(has(b, "run:[15,18],bold:[15,18],arcade:[8,16,24],silkscreen:[8,16,24],terminal:[16,32]") && has(b, "<option>15</option><option selected>18</option>") && has(b, "class=actbar><button class='send sv'>Save") && !has(b, "Smooth") && !has(b, "Background"));
    CHECK(has(b, std::string("name=h24 value=") + (upgraded ? "0" : "1") + " checked>")); }
  // the picture on the Clock page: every font, size and colour draws, stays inside the panel and differs from the others
  { std::string first, prev; int drawn = 0;
    for (int f = 0; f < CLOCK_FONT_N; f++) for (int i = 0; i < 3; i++) { int z = CLOCK_SIZES[f][i]; if (!z) continue;
      for (int c = 0; c < CLOCK_COL_N; c++) {
        server.page("GET", "/display/clock/preview.bmp", {{"h","0"},{"f",CLOCK_FONT_KEY[f]},{"z",std::to_string(z)},{"c",CLOCK_COL_KEY[c]}});
        CHECK(server.lastCode == 200 && server.lastBody.size() > 4096 && server.lastBody.compare(0, 2, "BM") == 0 && server.lastBody != prev);
        prev = server.lastBody; if (first.empty()) first = prev; drawn++; }
      for (const char* t : {"12:00PM", "10:56AM", "23:58"}) { clockMaskText(t, f, z, false); int x0 = 128, x1 = -1;
        for (int y = 0; y < 32; y++) for (int x = 0; x < 128; x++) if (clockMask[y][x >> 3] & (0x80 >> (x & 7))) { x0 = std::min(x0, x); x1 = std::max(x1, x); }
        CHECK(x1 >= 0 && x1 - x0 + 1 <= 128 && x1 - x0 + 1 >= 20); } }
    CHECK(drawn == 12 * CLOCK_COL_N);
    server.page("GET", "/display/clock/preview.bmp", {{"f","nonsense"},{"z","99"},{"c","pink"}}); CHECK(server.lastCode == 200 && server.lastBody.compare(0, 2, "BM") == 0); }
  // saving the Clock page
  server.page("POST", "/display/clock", {{"h24","1"},{"colour","fire"},{"font","bold"},{"size","15"}});
  CHECK(clock24 && clockCol == 3 && clockFont == 1 && clockSize == 15 && prefPutInt()["clkFont"] == 1 && prefPutInt()["clkSize"] == 15 && prefPutInt()["clkCol"] == 3);
  server.page("GET", "/settings"); CHECK(has(server.lastBody, "Bold 15 &middot; Fire &middot; 24h"));
  server.page("POST", "/display/clock", {{"h24","0"},{"colour","pink"},{"font","arcade"},{"size","15"}});
  CHECK(!clock24 && clockCol == 3 && clockFont == 2 && clockSize == 16);                    // a size the font has no clean drawing for: the nearest one
  server.page("POST", "/display/clock", {{"h24","0"},{"colour","meadow"},{"font","comic"},{"size","24"}}); CHECK(clockFont == 2 && clockSize == 16 && clockCol == 5);
  server.page("POST", "/display/clock", {}); CHECK(clockFont == 2 && clockSize == 16 && clockCol == 5 && !clock24 && !prefPutInt().count("clkOn"));     // nothing sent: nothing lost, and no switch
  exitNote(); endInfo(); stopAnimation(); drawClock(); CHECK(litPixels() > 20);
  server.page("POST", "/display/clock", {{"h24","1"},{"colour","red"},{"font","run"},{"size","18"}}); CHECK(clockFont == 0 && clockSize == 18 && clockCol == 0);
  // saving the Display page: brightness and the dark period, and nothing of the clock or the colours
  { int cm = colourMode;
    server.page("POST", "/display", {{"bright","50"},{"k","dark"},{"on","1"},{"dark_from","23:30"},{"dark_to","06:00"}}); CHECK(server.sent["Location"] == "/display");
    server.page("POST", "/display", {{"bright","60"},{"holdmin","10"},{"animevery","5"},{"animspeed","100"},{"flipms","60"},{"flipsteps","10"},{"clkmhz",std::to_string(clkMHz)},{"latblank",std::to_string(latBlank)},{"clock24","0"},{"cmode","2"}});
    CHECK(brightnessPct() == 60 && darkOn && darkFrom == 1410 && darkTo == 360 && clock24 && colourMode == cm && prefPutInt()["darkFrom"] == 1410);
    CHECK(scheduleStatus().startsWith("60%, screen off from 23:30 to 06:00"));
    server.page("POST", "/display", {{"bright","80"},{"k","dark"},{"on","0"},{"dark_from","00:00"},{"dark_to","08:00"}});
    server.page("POST", "/display", {{"bright","80"},{"holdmin","10"},{"animevery","5"},{"animspeed","100"},{"flipms","60"},{"flipsteps","10"},{"clkmhz",std::to_string(clkMHz)},{"latblank",std::to_string(latBlank)}});
    CHECK(brightnessPct() == 80 && !darkOn && scheduleStatus() == "80%, screen on all the time"); restartPending = false; }
  // --- readings: a new one arrives switched off; on an upgraded board the ones it already shows are learnt first ---
  { featFeed = true; mqHost = "broker"; mqttReconnect = true; tick(200); feedActive = "mintyserver/feed/turbodmd"; feedClear();
    auto on = [](const char* id) { for (auto& p : feedPieces) if (p.id == id) return feedIsOn(p); return false; };
    mqtt.inject("mintyserver/status", "online");
    mqtt.inject("mintyserver/feed/turbodmd/lexus.battery", "{\"label\":\"LEXUS\",\"text\":\"80%\",\"order\":100}");
    mqtt.inject("mintyserver/feed/turbodmd/lexus.odometer", "{\"label\":\"MILES\",\"text\":\"12000\",\"order\":200}");
    CHECK(feedPieces.size() == 2 && feedListHas(feedSeen, "m:lexus.battery"));
    if (upgraded) { CHECK(on("lexus.battery") && !on("lexus.odometer") && has(std::string(sourceStatus('m', srcCls).c_str()), "1 of 2 on"));   // as 2.4.0 left them
      feedLearnEnd = millis() - 1;                                                                                          // ten minutes later
      mqtt.inject("mintyserver/feed/turbodmd/lexus.range", "{\"label\":\"RANGE\",\"text\":\"210\",\"order\":300}");
      CHECK(feedPieces.size() == 3 && !on("lexus.range") && on("lexus.battery") && feedLearn == 0 && has(std::string(sourceStatus('m', srcCls).c_str()), "1 of 3 on")); }
    else { CHECK(!on("lexus.battery") && !on("lexus.odometer") && has(std::string(sourceStatus('m', srcCls).c_str()), "0 of 2 on"));
      server.page("GET", "/feeds"); CHECK(server.lastCode == 200 && has(server.lastBody, "0 of 2 on")); }
    // one the owner has switched on stays on when it comes again, and after a restart
    if (feedListHas(feedItemsOff, "m:lexus.odometer")) feedListFlip(feedItemsOff, "m:lexus.odometer");
    mqtt.inject("mintyserver/feed/turbodmd/lexus.odometer", "{\"label\":\"MILES\",\"text\":\"12001\",\"order\":200}"); CHECK(on("lexus.odometer"));
    feedClear(); mqtt.inject("mintyserver/feed/turbodmd/lexus.odometer", "{\"label\":\"MILES\",\"text\":\"12002\",\"order\":200}"); CHECK(on("lexus.odometer"));
    feedClear(); feedItemsOff = "\n"; feedGroupsOff = "\n"; feedSeen = "\n"; useHa = false; featFeed = false; saveFeatures(); tick(200); }
  // the cog is a toothed wheel, and every drop-down carries its arrow
  CHECK(String(IC_COG).indexOf("<path") >= 0 && String(IC_COG).length() > 200);
  CHECK(has(sourceFile("family.css"), "appearance:none") && has(sourceFile("family.css"), "--dd:"));
  prefStrOverride().clear(); prefIntOverride().clear(); loadSettings(); loadFeatures(); loadWaiting();
  feedLearn = -1; feedLearnSet = true; feedLearnEnd = 2000000000UL;
  if (fails != before) std::cout << "  FAILED\n";
}

// ---------------- 2.6.0: Updates page, Dark period page, Send as Vestaboard, no Local API ----------------
void v26tests(bool upgraded) {
  std::cout << (upgraded ? "2.6.0 on a board upgraded from 2.5.0\n" : "2.6.0 on a new board\n");
  int before = fails;
  prefStrOverride().clear(); prefIntOverride().clear(); prefRemoved().clear(); wmWaiting.clear();
  if (upgraded) {     // what a 2.5.0 board has stored: the Local API key, flap flips on, 20 minutes, a dark period, a message waiting
    auto& n = prefIntOverride(); auto& t = prefStrOverride();
    n["setv"] = 25; n["bright"] = 204; n["darkOn"] = 1; n["darkFrom"] = 1380; n["darkTo"] = 390; n["holdmin"] = 20; n["flip2"] = 1;
    n["wmFont"] = 3; n["wmSize"] = 1; n["wmCol"] = 0; n["wmHoldN"] = 2; n["wmHoldU"] = 1; n["clkCol"] = 1;
    t["key"] = "old-local-api-key"; t["fwPrev"] = "2.5.0";
    t["wmSched"] = "[{\"id\":7,\"at\":" + std::to_string((long)time(nullptr) + 3600) + ",\"hold\":600,\"t\":\"Bins out\",\"f\":1,\"z\":1,\"c\":2}]";
  }
  loadSettings(); loadFeatures(); loadWaiting();
  server.headers.clear(); server.authOk = true; apMode = false; displayPaused = false; applyBrightness(true);
  exitNote(); endInfo(); testActive = false; stopAnimation(); tick(100);
  // settings: the Local API key is deleted, everything else is as it was
  if (upgraded) CHECK(prefRemoved().count("key") && !prefStrOverride().count("key") && darkOn && darkFrom == 1380 && darkTo == 390 && holdMin == 20 && flipEffect && wmSetFont == 3 && wmHoldN == 2 && wmHoldUnit == 1 && clockCol == 1 && wmWaiting.size() == 1 && wmWaiting[0].as == 0 && wmWaiting[0].text == "Bins out");
  else CHECK(!prefRemoved().count("key") && !darkOn && holdMin == 10 && !flipEffect && wmWaiting.empty());
  CHECK(wmSetAs == 0 && vbSetStrat == 0 && vbSetCol == 0);
  // nothing answers at the old Local API addresses
  for (auto& r : server.routes) CHECK(!has(r.first, "local-api"));
  // --- the Updates page ---
  { Update.canRoll = true; updErr = ""; updAvail = true; updLatest = "9.6.0"; fwPrev = upgraded ? "2.5.0" : "";
    updNotes = "Changes to the clock\nChanges to colour picking\nChanges to feeds\nChanges to Wi-Fi\nand other changes";
    server.page("GET", "/updates"); std::string b = server.lastBody;
    CHECK(server.lastCode == 200 && has(b, "Firmware version <b>" FW_VERSION "</b> installed") && has(b, "Checking for updates... please wait") && has(b, "id=fwb hidden><button class=send name=a value=install>Update now</button>"));
    CHECK(!has(b, "Check for updates<") && !has(b, "Revert")); server.page("GET", "/revert"); CHECK(has(server.lastBody, upgraded ? ">Revert to version 2.5.0</button>" : ">Revert to the previous version</button>"));
    CHECK(!has(b, "Where updates come from") && !has(b, "Install a file by hand") && !has(b, "name=url") && !has(b, "Older") && !has(b, "trial") && !has(b, "by itself") && !has(b, "type=file"));
    // what the page asks for when it opens and every 30 seconds
    updAsked = true; updAskedAt = millis();
    auto fw = [&] { server.page("GET", "/api/firmware"); return server.lastBody; };
    CHECK(fw() == "{\"installed\":\"" FW_VERSION "\",\"available\":\"9.6.0\",\"lines\":[\"Changes to the clock\",\"Changes to colour picking\",\"Changes to feeds\",\"Changes to Wi-Fi\"],\"more\":true,\"earlier\":false,\"error\":\"\"}");
    // six changes: four shown, then "and other changes"; three: no such line
    updNotes = "One\nTwo\nThree\nFour\nFive\nSix"; b = fw(); CHECK(has(b, "\"Four\"]") && has(b, "\"more\":true"));
    updNotes = "- One\n- Two\n- Three"; b = fw(); CHECK(has(b, "[\"One\",\"Two\",\"Three\"]") && has(b, "\"more\":false"));
    // a feed written before 2.6.0: one long line with semicolons
    updNotes = "The Display tab has no heading and a larger picture; a new Clock page with fonts and colours; new readings arrive switched off; a toothed cog icon; drop-downs show an arrow; other small changes";
    b = fw(); CHECK(has(b, "\"The Display tab has no heading and a larger picture\"") && has(b, "\"a toothed cog icon\"]") && has(b, "\"more\":true"));
    // nothing newer
    updAvail = false; Update.canRoll = false; CHECK(has(fw(), "\"available\":\"\",\"lines\":[]") && has(server.lastBody, "\"error\":\"\""));
    // the old page's other actions do nothing now
    String urlWas = updateUrl; server.page("POST", "/updates", {{"a","save"},{"url","https://example.org/x.json"}}); CHECK(updateUrl == urlWas);
    installPending = false; server.page("POST", "/updates", {{"a","older"},{"v","2.4.0"}}); CHECK(!installPending);
    // Revert boots the other version
    Update.canRoll = true; int was = Update.rolled; restartPending = false; server.page("POST", "/updates", {{"a","rollback"}}); CHECK(Update.rolled == was && !restartPending);    // it moved to /revert in 2.9.0
    server.page("POST", "/revert", {{"a","rollback"}});
    CHECK(Update.rolled == was + 1 && restartPending && has(server.lastBody, "Going back to the previous version")); restartPending = false; setSkipVer("");
    updLatest = ""; updNotes = ""; }
  // --- Board setup: brightness, then the dark period; no Messages panel ---
  { server.page("GET", "/display"); const std::string d = server.lastBody;
    CHECK(!has(d, "Local API") && !has(d, "port 7000") && !has(d, "name=key") && !has(d, "Flap flips") && !has(d, "name=holdmin"));
    CHECK(server.lastCode == 200 && has(d, "name=k value=dark") && has(d, "name=dark_from") && has(d, "name=dark_to") && has(d, "Turn off the screen between these times") && has(d, ">Save</button>"));
    server.page("GET", "/display/dark"); CHECK(server.lastCode == 303 && server.sent["Location"] == "/display");       // its old address
    if (upgraded) CHECK(has(d, "<option selected>23:00</option>") && has(d, "<option selected>06:30</option>"));
    bool on = darkOn; int f = darkFrom, t = darkTo;
    server.page("POST", "/display", {{"bright","70"},{"k","dark"},{"on","1"},{"dark_from","22:00"},{"dark_to","07:00"}}); CHECK(darkOn && darkFrom == 1320 && darkTo == 420);
    server.page("POST", "/display", {{"bright","70"}}); CHECK(darkOn);         // from a page left open since 2.8.0
    server.page("POST", "/display", {{"bright","70"},{"k","dark"},{"on","0"},{"dark_from","22:00"},{"dark_to","07:00"}}); CHECK(!darkOn);
    darkOn = on; darkFrom = f; darkTo = t; saveSettings(); }
  // --- Send a message: Send as DMD or Vestaboard ---
  { server.page("GET", "/message"); std::string b = server.lastBody;
    size_t as = b.find("<span>Send as</span>"), fo = b.find("<span>Font</span>");
    CHECK(as != std::string::npos && fo != std::string::npos && as < fo && has(b, "name=as value=dmd checked> DMD") && has(b, "name=as value=vesta> Vestaboard"));
    CHECK(has(b, std::string("<b>Virtual flip flaps</b><input type=hidden name=flap value=") + (upgraded ? "1><button type=button class='oo on'>" : "0><button type=button class='oo off'>")));
    CHECK(has(b, "<span>Transition</span><select name=strategy>") && has(b, ">Column</option>") && has(b, ">Reverse column</option>") && has(b, ">Edges to centre</option>") && has(b, ">Row</option>") && has(b, ">Diagonal</option>") && has(b, ">Random</option>"));
    CHECK(has(b, "<span>Show a message for</span><select name=vmin>") && has(b, upgraded ? "<option value=20 selected>20 minutes</option>" : "<option value=10 selected>10 minutes</option>") && has(b, "<option value=1>1 minute</option>") && has(b, "<option value=45>45 minutes</option>"));
    CHECK(has(b, "<span>Text colour</span>") && has(b, "name=vcolour value=green") && has(b, "data-v=red") && has(b, "data-v=amber") && has(b, "<span>Display message for</span>"));
    // the limit: three rows of fifteen
    CHECK(vbFits("HELLO") && vbFits("123456789012345|123456789012345|123456789012345") && !vbFits("123456789012345|123456789012345|123456789012345|1"));
    CHECK(vbFits("one two three four five six seven eight") && !vbFits("one two three four five six seven eight nine ten eleven twelve") && !vbFits("1234567890123456789012345678901234567890123456"));
    // the picture: the tiles as the panel will show them, in the colour chosen
    auto count = [&](const char* col, int& red, int& green) { server.page("GET", "/message/preview.bmp", {{"as","vesta"},{"t","HI THERE"},{"c",col}}); red = green = 0;
      const std::string& p = server.lastBody; if (p.size() < 62) return; int lit = 0;      // one bit a light; colour 1 is stored blue, green, red
      for (size_t i = 62; i < p.size(); i++) lit += __builtin_popcount((unsigned char)p[i]);
      if ((unsigned char)p[60] > 100) red = lit; if ((unsigned char)p[59] > 100) green = lit; };
    int r, g; count("green", r, g); CHECK(server.lastCode == 200 && g > 20 && r == 0);
    count("red", r, g); CHECK(r > 20 && g == 0);
    count("amber", r, g); CHECK(r > 20 && g > 20);
    // too long: not sent
    exitNote(); server.page("POST", "/message", {{"text","one two three four five six seven eight nine ten eleven twelve"},{"as","vesta"},{"when","now"},{"vmin","5"}}); CHECK(!noteMode);
    // sent with flaps, row by row, in red, for 5 minutes
    server.page("POST", "/message", {{"text","HI THERE"},{"as","vesta"},{"flap","1"},{"strategy","row"},{"vcolour","red"},{"vmin","5"},{"when","now"}});
    CHECK(noteMode && !wmOn && flipping && noteTextPal == P_RED && holdArmed && holdMs == 300000UL && board[1][3] == 8 && board[1][4] == 9 && board[0][0] == 0);
    CHECK(wmSetAs == 1 && flipEffect && vbSetStrat == 3 && vbSetCol == 1 && holdMin == 5 && prefPutInt()["wmAs"] == 1 && prefPutInt()["vbStrat"] == 3 && prefPutInt()["vbCol"] == 1 && prefPutInt()["holdmin"] == 5);
    tick(6000); CHECK(!flipping && memcmp(shown, board, sizeof(board)) == 0);
    { int red = 0, green = 0; for (int y = 0; y < 32; y++) for (int x = 0; x < 128; x++) { if (dma->R[y][x]) red++; if (dma->G[y][x]) green++; } CHECK(red > 20 && green == 0); }
    tick(4 * 60000); CHECK(noteMode); tick(61000); CHECK(!noteMode);
    // the page remembers the choices
    server.page("GET", "/message"); b = server.lastBody;
    CHECK(has(b, "name=as value=vesta checked> Vestaboard") && has(b, "<option value=row selected>Row</option>") && has(b, "name=vcolour value=red") && has(b, "<option value=5 selected>5 minutes</option>") && has(b, "name=flap value=1><button type=button class='oo on'>"));
    // without flaps the letters arrive in the order of the transition; amber is red and green together
    server.page("POST", "/message", {{"text","HELLO"},{"as","vesta"},{"strategy","column"},{"vcolour","amber"},{"vmin","1"},{"when","now"}});
    CHECK(noteMode && revealing && !flipping && !flipEffect && noteTextPal == P_YELLOW); tick(3000); CHECK(!revealing && memcmp(shown, board, sizeof(board)) == 0);
    { int red = 0, green = 0; for (int y = 0; y < 32; y++) for (int x = 0; x < 128; x++) { if (dma->R[y][x]) red++; if (dma->G[y][x]) green++; } CHECK(red > 20 && green > 20); }
    exitNote();
    // an ordinary message afterwards is in the usual letters again, and the page goes back to DMD
    server.page("POST", "/message", {{"text","Plain"},{"as","dmd"},{"font","arcade"},{"size","medium"},{"colour","amber"},{"hold_n","1"},{"hold_unit","minutes"},{"when","now"}});
    CHECK(noteMode && wmOn && wmSetAs == 0); exitNote();
    // scheduled as a Vestaboard: kept through a restart with its choices, shown when its time comes
    size_t n0 = wmWaiting.size();
    server.page("POST", "/message", {{"text","TEA TIME"},{"as","vesta"},{"flap","1"},{"strategy","diagonal"},{"vcolour","green"},{"vmin","2"},{"when","in"},{"in_n","5"},{"in_unit","minutes"}});
    CHECK(wmWaiting.size() == n0 + 1 && !noteMode);
    prefStrOverride()["wmSched"] = prefPut()["wmSched"].c_str(); wmWaiting.clear(); loadWaiting();
    CHECK(wmWaiting.size() == n0 + 1);
    { int wi = 0; for (size_t k = 0; k < wmWaiting.size(); k++) if (wmWaiting[k].text == "TEA TIME") wi = (int)k;
      const WSched m = wmWaiting[wi]; CHECK(m.as == 1 && m.flap && m.strat == 4 && m.vcol == 0 && m.holdS == 120 && m.text == "TEA TIME");
      server.page("GET", "/message/scheduled"); CHECK(has(server.lastBody, "as=vesta") && has(server.lastBody, "TEA TIME"));
      server.page("GET", "/message", {{"edit", std::to_string(m.id)}}); CHECK(has(server.lastBody, "name=as value=vesta checked") && has(server.lastBody, "<option value=diagonal selected>") && has(server.lastBody, "<option value=2 selected>2 minutes</option>"));
      uint32_t id = m.id; wmWaiting[wi].at = (uint32_t)time(nullptr) - 1; wmSchedCheck = 0; tick(1500);
      CHECK(noteMode && !wmOn && noteTextPal == P_GREEN && holdMs == 120000UL && waitingIndex(id) < 0); }
    exitNote(); wmWaiting.clear(); saveWaiting(); }
  // a plain message still shows on the tiles in the usual letters
  { flipEffect = false; noteText("HELLO"); CHECK(noteMode && !wmOn && noteTextPal == P_TEXT && board[1][5] == 8); exitNote(); }
  std::cout << (fails == before ? "  passed\n" : "  FAILED\n");
}

// ---------------- 2.7.0: Display order, Show what's playing, Display panel hardware, the old names gone,
// urgent updates and the daily check-in. Run as a brand-new board and as a board that carries what 2.6.0 stored.
void v27tests(bool upgraded) {
  std::cout << (upgraded ? "2.7.0 on a board upgraded from 2.6.0\n" : "2.7.0 on a new board\n");
  int before = fails;
  prefStrOverride().clear(); prefIntOverride().clear(); prefRemoved().clear(); prefPut().clear(); prefPutInt().clear(); wmWaiting.clear();
  if (upgraded) {     // what a 2.6.0 board has stored: its own password, weather and the Mintyserver feed on, animations off, a feed schedule
    auto& n = prefIntOverride(); auto& t = prefStrOverride();
    n["setv"] = 25; n["bright"] = 178; n["darkOn"] = 1; n["darkFrom"] = 1380; n["darkTo"] = 420; n["clkCol"] = 1; n["clock24"] = 0;
    n["animevery"] = 0; n["animspeed"] = 150; n["ievery"] = 3; n["isecs"] = 12;
    n["fWx"] = 1; n["fFeed"] = 1; n["fMqtt"] = 1; n["useHa"] = 0;  t["mqHost"] = "192.168.1.103";
    t["apass"] = "pauls-own-pass"; t["wxPlace"] = "LEEDS";
  }
  loadSettings(); loadFeatures(); loadWaiting();
  server.headers.clear(); server.authOk = true; apMode = false; displayPaused = false; applyBrightness(true);
  exitNote(); endInfo(); testActive = false; stopAnimation(); stopPlaying(); feedClear(); orderChanged();
  auto page = [&](const char* p) { server.page("GET", p); return server.lastBody; };

  // ---- what an upgrade keeps, and the order a board starts with ----
  CHECK(prefPutInt()["setv"] == 29 && animSpeedPct == 100 && playFor == 0 && urgentDone == "");
  if (upgraded) {
    CHECK(ordText() == "c45,b45,m45" && prefPut()["order"] == "c45,b45,m45");        // Clock, then each feed in use; no Animations, because they were off
    CHECK(brightnessPct() == 70 && darkOn && darkFrom == 1380 && darkTo == 420 && clockCol == 1 && !clock24 && adminPass == "pauls-own-pass" && wxPlace == "LEEDS");
    CHECK(animEveryMin == 0 && featWeather && featFeed && !useHa);                // animations were switched off: they stay off
  } else {
    CHECK(ordText() == "c45,a45" && prefPut()["order"] == "c45,a45" && animEveryMin > 0 && adminPass == ADMIN_PASS && String(ADMIN_PASS) == "turbodmd");
  }
  // a board that already has 2.7.0's settings keeps its own order
  { prefIntOverride()["setv"] = 28; prefStrOverride()["order"] = "a120,c20"; loadSettings(); CHECK(ordText() == "a120,c20");
    prefStrOverride().erase("order"); if (upgraded) prefIntOverride()["setv"] = 25; else prefIntOverride().erase("setv"); loadSettings(); }

  // ---- the rules of the list ----
  { String keep = ordText();
    ordParse("c20,c30,a44,c300"); CHECK(ordText() == "c20,a45");                              // no neighbours the same, the last and the first too
    ordParse("c7,x20,a9999"); CHECK(ordText() == "c20,a300");                                 // known things, offered times
    ordParse("c45,a45,c45,a45,c45,a45,c45,a45"); CHECK(ordN == 8);
    ordParse(""); CHECK(ordText() == "c45"); ordParse("junk"); CHECK(ordText() == "c45");
    ordParse("c45,a45,b45,c45"); CHECK(ordText() == "c45,a45,b45");
    CHECK(ordSecsName(20) == "20 seconds" && ordSecsName(60) == "1 minute" && ordSecsName(300) == "5 minutes");
    ordParse(keep); }

  // ---- the Display tab: a Display order row, no What plays, no Panel ----
  { std::string b = page("/");
    CHECK(server.lastCode == 200 && has(b, "Display order") && has(b, "href=\"/display/order\"") && has(b, upgraded ? "Clock &middot; Built-in feeds &middot; Mintyserver feeds" : "Clock &middot; Animations"));
    for (auto gone : {"What plays", "Speed", "HUB08", "restarts the board", "animevery", "clkmhz"}) CHECK(!has(b, gone));
    CHECK(!has(page("/feeds"), "Feed display schedule") && !server.routes.count("GET /feeds/schedule")); }

  // ---- the Display order page ----
  { std::string b = page("/display/order");
    CHECK(server.lastCode == 200 && has(b, "<body class=one>") && has(b, "<div class=title>Display order</div>") && has(b, "+ Add another") && has(b, "Repeat</div>") && !has(b, "starts again"));
    CHECK(has(b, "name=k1") && has(b, "name=k8") && has(b, "name=t8") && !has(b, "name=k9") && has(b, "class=actbar><button class='send sv'>Save"));
    for (auto t : {">20 seconds<", ">30 seconds<", ">45 seconds<", ">1 minute<", ">2 minutes<", ">3 minutes<", ">5 minutes<"}) CHECK(has(b, t));
    CHECK(has(b, ">Clock</option>") && has(b, ">Animations</option>") && has(b, ">Built-in feeds</option>"));
    CHECK(has(b, ">Mintyserver feeds</option>") == upgraded && !has(b, "Home Assistant feeds"));          // a source not in use is not listed
    CHECK(has(b, "<option value=b data-off=1>Built-in feeds") == !upgraded);                             // greyed out while no built-in feed is on
    CHECK(has(b, "<option value=c selected>Clock") && has(b, "<option value=45 selected>"));
    CHECK(!has(b, "Transition") && !has(b, "Speed"));
    bool ha = useHa; useHa = true; CHECK(has(page("/display/order"), ">Home Assistant feeds</option>")); useHa = ha;
    // saving: the rules are kept whatever is sent
    server.page("POST", "/display/order", {{"k1","a"},{"t1","120"},{"k2","c"},{"t2","20"},{"k3","a"},{"t3","30"},{"k4","a"},{"t4","30"},{"k5",""},{"t5","45"}});
    CHECK(server.lastCode == 303 && server.sent["Location"] == "/display/order" && ordText() == "a120,c20" && prefPut()["order"] == "a120,c20");
    CHECK(has(page("/"), "Animations &middot; Clock"));
    server.page("POST", "/display/order", {{"k1","zz"},{"k2","q"}}); CHECK(ordText() == "c45");
    server.authOk = false; server.page("POST", "/display/order", {{"k1","a"},{"t1","20"}}); server.authOk = true; CHECK(ordText() == "c45"); }

  // ---- what the panel does: the steps in turn, a feeds step sharing its time, steps with nothing passed over ----
  { bool wasWx = featWeather, wasFeed = featFeed, wasCd = featCountdown; String wasDate = cdDate; int wasAnim = animEveryMin;
    featWeather = true; wx.ok = true; featCountdown = true; cdDate = "2099-01-01"; featNews = featFootball = false;
    bool card = sdOk && enabledAnims.size(); animEveryMin = 0; tick(100);
    ordParse("c20,a30,b30,m45"); orderChanged(); tick(100);
    CHECK(ordNow == 'c' && infoPage < 0 && showingText() == "clock");
    tick(20100); CHECK(ordNow == 'b' && infoPage == IP_WEATHER && infoOrdered && infoPageMs == 15000);     // animations are off: passed over; two screens share 30 s
    tick(15000); CHECK(infoPage == IP_COUNTDOWN && infoPageMs == 15000);
    featFeed = false;
    tick(15100); CHECK(ordNow == 'c' && infoPage < 0);                                                   // no Mintyserver readings: passed over, round to the clock
    // Mintyserver readings: every screen of them inside the step's time
    featFeed = true; mqHost = "broker"; mqttRetryAt = 0; tick(50); feedItemsOff = "\n"; feedGroupsOff = "\n"; feedLearn = -1; feedLearnSet = true; feedLearnEnd = 2000000000UL;
    for (int i = 0; i < 7; i++) { std::string p = "{\"label\":\"R" + std::to_string(i) + "\",\"text\":\"" + std::to_string(i) + "\",\"order\":" + std::to_string(i) + "}"; feedUpdate(("car.r" + std::to_string(i)).c_str(), (const uint8_t*)p.data(), p.size()); }
    { bool ha = useHa; useHa = true; HaItem it; it.id = "sensor.kitchen"; it.full = "Kitchen"; it.text = "21C"; it.kind = 0; haOn = "\nsensor.kitchen\n"; haPut(it, 1);
      feedOnly = 'm'; CHECK(feedDrawCount() == 7 && feedPages() == 3); feedOnly = 'h'; CHECK(feedDrawCount() == 1); feedOnly = 0; CHECK(feedDrawCount() == 8);
      ordParse("m45,h20,c20"); orderChanged(); tick(100);
      CHECK(ordNow == 'm' && infoPage == IP_FEED && feedOnly == 'm' && infoPageMs == 15000);            // three screens share 45 s
      tick(44000); CHECK(infoPage == IP_FEED && ordNow == 'm'); tick(1200); CHECK(ordNow == 'h' && infoPage == IP_FEED && feedOnly == 'h' && infoPageMs == 20000);
      tick(20100); CHECK(ordNow == 'c' && infoPage < 0 && feedOnly == 0);
      useHa = ha; haOn = "\n"; feedClearSrc('h'); }
    // nothing listed has anything to show: the clock, never a dark panel (2.9.0)
    ordParse("a20,h20"); orderChanged(); tick(1000); CHECK(ordNow == 0 && litPixels() > 20);
    ordParse("c20,a20"); orderChanged(); tick(1000); CHECK(ordNow == 'c' && litPixels() > 20);
    // a message interrupts, and the order carries on afterwards
    ordParse("c20,b20"); orderChanged(); tick(20200); CHECK(infoPage == IP_WEATHER);
    noteText("HELLO"); CHECK(noteMode); tick(500); exitNote(); tick(30000); CHECK(!noteMode && (ordNow == 'c' || ordNow == 'b'));
    // animations: one after another while the step has time left, and the one playing is never cut short
    makeSynthCard("/tmp/rb/synth.img"); insertCard("/tmp/rb/synth.img"); card = sdOk && enabledAnims.size(); CHECK(card);
    if (card) {
      animEveryMin = 0; ordParse("a20,c20"); orderChanged(); tick(300); CHECK(ordNow == 'c' && !player.active);       // Animations switched off on Home: the step is passed over
      animEveryMin = 5; ordParse("a20,c20"); orderChanged(); stopAnimation(); endInfo(); tick(100);
      CHECK(ordNow == 'a' && player.active);
      int guard = 0; while (millis() - ordStart < 19000 && guard++ < 4000) { tick(10); if (!player.active) { tick(20); CHECK(player.active || millis() - ordStart >= 20000); } }
      CHECK(ordNow == 'a'); tick(1100);
      if (player.active) { CHECK(ordNow == 'a'); guard = 0; while (player.active && guard++ < 6000) tick(10); }      // time is up: it finishes
      tick(100); CHECK(ordNow == 'c' && !player.active);
    }
    stopAnimation(); insertCard(nullptr); feedClear();
    feedLearn = 0; featWeather = wasWx; featFeed = wasFeed; featCountdown = wasCd; cdDate = wasDate; animEveryMin = wasAnim; ordParse(upgraded ? "c45,a45,b45,m45" : "c45,a45"); orderChanged(); endInfo(); tick(100); }

  // ---- Show what's playing ----
  { bool wasFeed = featFeed, wasHa = useHa; featFeed = true; mqHost = "broker"; useHa = false; tick(100); feedClear(); long now = (long)time(nullptr);
    auto send = [&](const char* id, const std::string& body) { std::string p = "{" + body + ",\"ts\":" + std::to_string(now) + ",\"stale_after_s\":120}"; feedUpdate(id, (const uint8_t*)p.data(), p.size()); };
    auto music = [&](int playing, int pos, char src = 'm') {
      if (src == 'h') { Spot& s = spot[1]; s.have = true; s.playing = playing; s.paused = !playing; s.track = "BLUE MONDAY"; s.artist = "NEW ORDER"; s.ts = s.pts = now; s.stale = 120; s.pos = pos; s.len = 449; s.pat = millis(); return; }      // read by the board itself: see v210tests
      send("spotify.track", "\"text\":\"BLUE MONDAY\",\"order\":900"); send("spotify.artist", "\"text\":\"NEW ORDER\",\"order\":901");
      send("spotify.playing", std::string("\"text\":\"") + (playing ? "PLAYING" : "PAUSED") + "\",\"value\":" + std::to_string(playing) + ",\"order\":902");
      send("spotify.progress", "\"text\":\"1:23/7:29\",\"value\":" + std::to_string(pos) + ",\"max\":449,\"order\":903");
      send("spotify.art", "\"text\":\"https://i.scdn.co/image/abc\",\"order\":904"); };
    CHECK(!spotAvailable() && !has(page("/"), "Show what's playing") && !showPlaying(0));
    music(1, 83);
    CHECK(spotAvailable() && spotPlaying() && spot[0].track == "BLUE MONDAY" && spot[0].artist == "NEW ORDER" && spot[0].len == 449);
    CHECK(spotPos(spot[0]) >= 83 && spotPos(spot[0]) < 86 && spotClock(449) == "7:29" && spotClock(59) == "0:59");
    { Spot s = spot[0]; s.pos = 448; s.pts = now - 60; CHECK(spotPos(s) == 449);                        // never past the end
      s = spot[0]; s.ts = now - 500; CHECK(spotStale(s)); }                                             // stale: the music has stopped
    send("spotify.track", "\"text\":\"A VERY LONG TRACK NAME THAT GOES ON AND ON AND ON AND ON AND ON AND ON\",\"order\":900"); CHECK(spot[0].track.length() == 60);
    music(1, 83);
    // the five pieces arrive as readings that are switched off: they take none of the 24 squares
    CHECK(feedShownCount() == 0 || !feedIsOn(*std::find_if(feedPieces.begin(), feedPieces.end(), [](const FeedPiece& p) { return p.id == "spotify.track"; })));
    // Home: a button, only now that a source sends it; the drop-down comes once Spotify shows (2.9.0)
    { std::string b = page("/");
      CHECK(has(b, "<button>Show Spotify &ldquo;Now Playing&rdquo;</button>") && has(b, "action=/playing") && !has(b, "Stop Spotify &ldquo;Now Playing&rdquo;") && !has(b, "Until the music stops") && page("/api/playing") == "{\"on\":false,\"can\":true,\"fb\":\"\",\"st\":\"\"}"); }
    server.page("POST", "/playing", {{"a","how"},{"how","2"}}); CHECK(playMode == 0);                    // a choice from an old page starts nothing
    playFor = 3; server.page("POST", "/playing", {{"a","show"}}); CHECK(playMode == 1 && playFor == 0 && page("/api/playing") == "{\"on\":true,\"can\":true,\"fb\":\"\",\"st\":\"\"}");
    { std::string b = page("/"); CHECK(has(b, "<option value=0 selected>Until the music stops") && !has(b, "Show what's playing"));
      for (auto n : {"30 minutes", "1 hour", "2 hours", "Until I stop it"}) CHECK(has(b, n)); }
    server.page("POST", "/playing", {{"a","how"},{"how","2"}});
    CHECK(server.lastCode == 303 && playMode == 2 && playFor == 2 && prefPutInt()["playFor"] == 2 && has(page("/"), "<button class=alt>Stop Spotify &ldquo;Now Playing&rdquo;</button>") && has(page("/"), "preview.bmp"));
    tick(600);
    { int green = 0, lit = 0; for (int y = 0; y < 32; y++) for (int x = 0; x < 128; x++) { if (dma->R[y][x] || dma->G[y][x]) lit++; if (y >= 26 && y <= 28 && dma->G[y][x] == 255 && dma->R[y][x] == 0) green++; }
      CHECK(lit > 150 && green >= 3 * 15 && green < 3 * 40);                                             // the bar, about a fifth of the way along
      CHECK(dma->R[27][127] || dma->G[27][127] || dma->R[27][126] || dma->G[27][126] || dma->R[26][127] || dma->G[30][127] || dma->R[30][127]); }   // the length at its right
    CHECK(infoPage < 0 && !player.active);
    tick(59UL * 60000UL); CHECK(playMode == 2); tick(61000UL); CHECK(playMode == 0 && !has(page("/"), "1 hour"));                     // one hour, then back to the Display order
    server.page("POST", "/playing", {{"a","show"}}); CHECK(playMode == 1);
    now = (long)time(nullptr); music(0, 100); tick(60000); CHECK(playMode == 1);                         // a pause does not end it
    tick(61000); CHECK(playMode == 0);                                                                   // two minutes of nothing does
    music(1, 10); showPlaying(4); music(0, 10); tick(600000); CHECK(playMode == 3);                      // until I stop it
    noteText("HELLO"); CHECK(noteMode && playMode == 3); exitNote(); tick(600); CHECK(playMode == 3);    // a message interrupts, then it is back
    server.page("POST", "/playing", {{"a","stop"}}); CHECK(playMode == 0 && !has(page("/"), "Stop Spotify &ldquo;Now Playing&rdquo;"));
    // Home Assistant can supply it when Mintyserver does not; Mintyserver comes first when both do
    feedClear(); useHa = haLinked = true; haUrl = "http://10.0.0.9:8123"; haToken = "t"; CHECK(!spotAvailable()); music(1, 5, 'h'); spotH = false; CHECK(!spotAvailable()); spotH = true; CHECK(spotSrc() == 1 && has(page("/"), "Show Spotify &ldquo;Now Playing&rdquo;"));
    music(1, 5, 'm'); CHECK(spotSrc() == 0);
    featFeed = false; CHECK(spotSrc() == 1); useHa = haLinked = false; haUrl = haToken = ""; CHECK(!spotAvailable() && !has(page("/"), "Show what's playing"));
    showPlaying(4); CHECK(playMode == 0);
    feedClear(); featFeed = wasFeed; useHa = wasHa; playFor = 0; saveSettings(); }

  // ---- Display panel hardware: a page under Settings ----
  { std::string b = page("/diag");
    CHECK(has(b, "Display panel hardware") && has(b, "href=\"/settings/panel\""));
    b = page("/settings/panel");
    CHECK(server.lastCode == 200 && has(b, "<body class=one>") && has(b, "<div class=title>Display panel hardware</div>") && has(b, "Only change these if you have fitted different panels."));
    for (auto n : {"Lit and unlit dots", "Left and right panels", "Signal speed", "Signal timing", "Stray dot guard", "class=actbar><button class='send sv'>Save"}) CHECK(has(b, n));
    CHECK(!has(b, "HUB08") && !has(b, "type=checkbox") && has(b, "<select name=clkmhz>"));
    restartPending = false; int mhz = clkMHz; bool ph = clkPhase; int lb = latBlank;
    server.page("POST", "/settings/panel", {{"invert","0"},{"swap","1"},{"clkmhz",std::to_string(mhz)},{"clkphase",ph ? "0" : "1"},{"latblank",std::to_string(lb)}});
    CHECK(server.lastCode == 303 && swapPanels && !invertData && !restartPending && clkMHz == mhz && clkPhase == ph);       // no timing change: no restart
    server.page("POST", "/settings/panel", {{"invert","0"},{"swap","0"},{"clkmhz",mhz == 16 ? "20" : "16"},{"clkphase",ph ? "0" : "1"},{"latblank",std::to_string(lb)}});
    CHECK(restartPending && has(server.lastBody, "Restarting") && !swapPanels);
    restartPending = false; clkMHz = mhz; saveSettings(); }

  // ---- the About page (2.16.0) ----
  { std::string b = page("/info"); auto at = b.find("<main>"), end = b.find("<footer>");
    for (auto w : {"<p class=n>TurboDMD</p>", "<a href=https://www.mintysoft.co.uk/turbodmd>www.mintysoft.co.uk/turbodmd</a>", "Paul Rubens (Mfresh)<br>with a little help from Claude", "/turbodmd/blob/main/LICENSE>GPL-3.0 licence</a>", "/turbodmd/blob/main/BRANDING.md>protected</a>", ">ACKNOWLEDGEMENTS<", "<b>CodeMan38</b> Press Start 2P", "<b>Jason Kottke</b> Silkscreen", "<b>Peter Hull</b> VT323",
      "<a href=https://open-meteo.com/>Open-Meteo.com</a> (<a href=https://creativecommons.org/licenses/by/4.0/>licence</a>)", "Football data provided by the Football-Data.org API", "<a href=mailto:support@mintysoft.co.uk>support@mintysoft.co.uk</a>", "<a class=mint href=https://www.mintysoft.co.uk>", "<p class=v>Version " FW_VERSION "</p><p class=m><a href=https://www.mintysoft.co.uk/turbodmd>", "<p class=q>For all enquiries and support contact<br><a href=mailto:", "<div class=ver>&copy; 2026 Paul Rubens (Mfresh). Names and logos are "}) CHECK(has(b, w));
    CHECK(!has(b, "Henner") && !has(b, "<div class=title>") && at != std::string::npos && !has(b.substr(at, end - at), boardId().c_str())); }          // that library is TurboDMD Colour's; no board ID

  { const char* c = "Weather data from <a href=https://open-meteo.com/>Open-Meteo.com</a> (<a href=https://creativecommons.org/licenses/by/4.0/>licence</a>)";
    server.page("GET", "/feeds/set", {{"f","0"}}); CHECK(has(server.lastBody, c)); server.page("GET", "/feeds/set", {{"f","1"}}); CHECK(!has(server.lastBody, c));
    // the position is no longer shown: Save keeps it, and a place that Find found still sets it
    String la = wxLat, lo = wxLon, pl = wxPlace; wxPlace = "LEEDS"; wxLat = "53.8"; wxLon = "-1.5";
    server.page("GET", "/feeds/set", {{"f","0"}}); CHECK(!has(server.lastBody, "atitude") && !has(server.lastBody, "ongitude") && !has(server.lastBody, "wxLat") && !has(server.lastBody, "53.8"));
    server.page("POST", "/feeds/set", {{"f","0"},{"wxPlace","My house"}}); CHECK(server.lastCode == 303 && wxPlace == "MY HOUSE" && wxLat == "53.8" && wxLon == "-1.5" && prefPut()["wxLat"] == "53.8" && prefPut()["wxLon"] == "-1.5");
    server.page("POST", "/feeds/set", {{"f","0"},{"wxPlace","NEWPORT"},{"wxLat","51.5877"},{"wxLon","-2.9984"}}); CHECK(wxPlace == "NEWPORT" && wxLat == "51.5877" && wxLon == "-2.9984");
    wxLat = la; wxLon = lo; wxPlace = pl; saveFeatures(); }

  // ---- the old names: on no page, and not in the topics ----
  { bool wasHa = useHa, wasFeed0 = featFeed; String wasHost = mqHost; featFeed = true; mqHost = "broker"; useHa = true;
    for (auto& r : server.routes) {
      if (r.first.rfind("GET /", 0) != 0 || r.first == "GET /info" || has(r.first, ".png") || has(r.first, ".bmp") || has(r.first, "/api/")) continue;
      server.page("GET", r.first.substr(4).c_str()); std::string b = server.lastBody; for (auto& ch : b) ch = tolower(ch);
      if (has(b, "runboard") || has(b, "rpi2dmd")) { fails++; std::cout << "FAIL: an old name on " << r.first << "\n"; }
    }
    CHECK(mqBase == "turbodmd/a3a4a5" && mqOldBase == "runboard/a3a4a5" && devId == "runboard_a3a4a5" && boardId() == "TD-A3A4A5");
    mqtt.disconnect(); mqtt.subs.clear(); mqtt.pub.clear(); mqttRetryAt = 0; tick(100);
    auto sub = [&](const char* t) { return std::count(mqtt.subs.begin(), mqtt.subs.end(), t) == 1; };
    CHECK(mqtt.connected() && mqtt.subs.size() == 2 && sub("mintyserver/feed/turbodmd/+") && sub("mintyserver/status"));
    CHECK(mqtt.pub["turbodmd/a3a4a5/status"] == "online" && has(mqtt.pub["turbodmd/a3a4a5/capabilities"], "\"product\":\"turbodmd\""));
    CHECK(mqtt.pub.count("runboard/a3a4a5/capabilities") && mqtt.pub["runboard/a3a4a5/capabilities"] == "" && mqtt.pub["runboard/a3a4a5/status"] == "");   // cleared
    for (auto e : {"text/runboard_a3a4a5/message", "switch/runboard_a3a4a5/f_news", "switch/runboard_a3a4a5/f_trains", "select/runboard_a3a4a5/colour"}) {     // the board leaves Home Assistant's own device list
      std::string p = std::string("homeassistant/") + e + "/config"; CHECK(mqtt.pub.count(p) && mqtt.pub[p] == ""); }
    CHECK(mqtt.pub.count("turbodmd/a3a4a5/state") && mqtt.pub["turbodmd/a3a4a5/state"] == "");
    for (auto x : {"runboard/a3a4a5/message/set", "turbodmd/a3a4a5/message/set"}) { mqtt.inject(x, "OLD"); CHECK(!noteMode); }              // and can't be controlled any more
    featFeed = wasFeed0; mqHost = wasHost;
    feedClear(); useHa = wasHa; mqtt.disconnect(); mqttRetryAt = 0; tick(100); }

  // ---- updates: looked for hourly, an urgent one installs at once and only once, the daily check-in ----
  { bool wasAuto = autoUpdate; String wasSkip = skipVer; autoUpdate = false; skipVer = "9.9.9"; int restarts = ESP.restarts; otaPending = false; installPending = false;
    g_web["https://example.org/u.bin"] = {200, "URGENT-BINARY"}; Update.got = "";
    g_web[updateUrl.s] = {200, "{\"product\":\"turbodmd\",\"version\":\"9.9.9\",\"bin\":\"https://example.org/u.bin\",\"auto_install_after\":\"2099-01-01\"}"};
    CHECK(checkForUpdate() && updAvail && !updUrgent && updCheckin == "" && !urgentDue() && !autoUpdateDue());
    nextUpdCheck = millis() + 3000; nextCheckin = millis() + 4000; g_lastPostUrl = "";
    tick(6000); CHECK(Update.got == "" && ESP.restarts == restarts && g_lastPostUrl == "");               // not urgent, no check-in address: nothing happens
    CHECK((long)(nextUpdCheck - millis()) > 3500000L && (long)(nextUpdCheck - millis()) <= 3600000L);     // the next look is an hour away
    g_web[updateUrl.s] = {200, "{\"product\":\"turbodmd\",\"version\":\"9.9.9\",\"bin\":\"https://example.org/u.bin\",\"auto_install_after\":\"2099-01-01\",\"urgent\":true,\"checkin\":\"https://checkin.example/checkin\"}"};
    g_web["https://checkin.example/checkin"] = {200, "ok"};
    nextUpdCheck = millis(); nextCheckin = millis();
    tick(200);
    CHECK(updUrgent && Update.got == "URGENT-BINARY" && ESP.restarts == restarts + 1 && urgentDone == "9.9.9" && prefPut()["urgDone"] == "9.9.9");   // any hour, automatic updates off, reverted from before
    CHECK(g_lastPostUrl == "https://checkin.example/checkin" && g_lastPostBody == "{\"id\":\"TD-A3A4A5\",\"product\":\"turbodmd\",\"version\":\"" FW_VERSION "\",\"ha\":false}");
    CHECK(g_lastHeaders["Content-Type"] == "application/json");
    Update.got = ""; installing = false; testActive = false; nextUpdCheck = millis(); g_lastPostUrl = "";
    tick(3000); CHECK(Update.got == "" && ESP.restarts == restarts + 1 && !urgentDue() && g_lastPostUrl == "");   // forced once: a Revert afterwards sticks; one check-in a day
    g_web[updateUrl.s] = {200, "{\"product\":\"turbodmd\",\"version\":\"9.9.10\",\"bin\":\"https://example.org/u.bin\",\"urgent\":\"yes\",\"checkin\":\"http://plain.example/checkin\"}"};
    checkForUpdate(); CHECK(!updUrgent && !urgentDue() && !checkIn());                                   // only a true mark, only an https address
    g_web.erase("https://checkin.example/checkin"); updCheckin = "https://checkin.example/checkin"; CHECK(!checkIn());     // a failure changes nothing
    g_web[updateUrl.s] = {200, "{\"version\":\"" FW_VERSION "\",\"bin\":\"x\",\"urgent\":true}"}; checkForUpdate(); CHECK(!urgentDue());
    urgentDone = ""; autoUpdate = wasAuto; skipVer = wasSkip; updAvail = false; updUrgent = false; updCheckin = ""; ESP.restarts = restarts; }
  exitNote(); endInfo(); stopAnimation(); tick(100);
  std::cout << (fails == before ? "  passed\n" : "  FAILED\n");
}
// ---------------- 2.8.0: two tabs, the Display order as the only switch for animations, short Wi-Fi and
// Diagnostics pages, and the Wi-Fi set-up on the panel. As a brand-new board and as one that carries what 2.7.0 stored.
std::string panelNow() { std::string s; for (int y = 0; y < 32; y++) for (int x = 0; x < 128; x++) { s += (char)dma->R[y][x]; s += (char)dma->G[y][x]; } return s; }
bool panelIs(std::function<void()> draw) {        // is this what the panel shows? (draws it again and compares)
  std::string was = panelNow(); draw(); return panelNow() == was; }
void v28tests(bool upgraded) {
  std::cout << (upgraded ? "2.8.0 on a board upgraded from 2.7.0\n" : "2.8.0 on a new board\n");
  int before = fails;
  auto& n = prefIntOverride(); auto& t = prefStrOverride();
  t.clear(); n.clear(); prefRemoved().clear(); prefPut().clear(); prefPutInt().clear(); wmWaiting.clear();
  if (upgraded) {     // what a 2.7.0 board has stored: animations switched off on the old What to display page, but still a step
    n["setv"] = 27; n["bright"] = 178; n["darkOn"] = 1; n["darkFrom"] = 1380; n["darkTo"] = 420; n["clkCol"] = 1; n["clock24"] = 0;
    n["animevery"] = 0; n["playFor"] = 2; n["fWx"] = 1; n["fFeed"] = 1; n["fMqtt"] = 1; n["useHa"] = 0;  t["mqHost"] = "192.168.1.103";
    t["order"] = "c60,a30,c20,m45"; t["apass"] = "pauls-own-pass"; t["wxPlace"] = "LEEDS"; t["host"] = "gamesroom"; t["wssid"] = "HomeNet"; t["wpass"] = "wifi-pass";
  }
  loadSettings(); loadFeatures(); loadWaiting();
  server.headers.clear(); server.authOk = true; apMode = false; displayPaused = false; applyBrightness(true); restartPending = false;
  exitNote(); endInfo(); testActive = false; stopAnimation(); stopPlaying(); feedClear(); orderChanged();
  auto page = [&](const char* p) { server.page("GET", p); return server.lastBody; };

  // ---- what an upgrade keeps, and animations that were off stay off ----
  CHECK(prefPutInt()["setv"] == 29 && !setupDone);
  if (upgraded) {
    CHECK(ordText() == "c60,m45" && prefPut()["order"] == "c60,m45" && animEveryMin == 0);      // the two clock steps on either side became one
    CHECK(brightnessPct() == 70 && darkOn && darkFrom == 1380 && darkTo == 420 && clockCol == 1 && !clock24 && playFor == 2);
    CHECK(adminPass == "pauls-own-pass" && wxPlace == "LEEDS" && hostName == "gamesroom" && wifiSsid == "HomeNet" && wifiPass == "wifi-pass" && featWeather && featFeed && !useHa);
  } else CHECK(ordText() == "c45,a45" && animEveryMin > 0 && brightnessPct() == 80 && adminPass == ADMIN_PASS);
  { auto n0 = n; auto t0 = t;                                                                    // other 2.7.0 boards
    n.clear(); t.clear(); n["setv"] = 27; n["animevery"] = 5; t["order"] = "c60,a30,m45"; loadSettings(); CHECK(ordText() == "c60,a30,m45" && animEveryMin == 5);   // on: nothing changes
    n["animevery"] = 0; t["order"] = "a120"; loadSettings(); CHECK(ordText() == "c45");          // nothing but animations, and those off: the clock
    n["setv"] = 28; t["order"] = "c60,a30"; loadSettings(); CHECK(ordText() == "c60,a30");       // done once only
    n = n0; t = t0; loadSettings(); }

  // ---- the Display order switches animations on ----
  { int a0 = animEveryMin; animEveryMin = 0;
    server.page("POST", "/display/order", {{"k1","c"},{"t1","45"},{"k2","b"},{"t2","30"}}); CHECK(animEveryMin == 0 && ordText() == "c45,b30" && server.sent["Location"] == "/display/order");
    server.page("POST", "/display/order", {{"k1","c"},{"t1","45"},{"k2","a"},{"t2","60"}}); CHECK(animEveryMin > 0 && prefPutInt()["animevery"] == animEveryMin && ordText() == "c45,a60" && prefPut()["order"] == "c45,a60");
    animEveryMin = a0; loadSettings(); }

  // ---- the menus ----
  { auto inOrder = [&](const std::string& b, std::vector<const char*> want) { size_t at = 0; for (auto w : want) { size_t f = b.find(std::string("<b>") + w, at); if (f == std::string::npos) { std::cout << "  missing or out of order: " << w << "\n"; return false; } at = f + 1; } return true; };
    CHECK(inOrder(page("/"), {"Display order", "Feeds", "Display a message"}) && !has(server.lastBody, "Board setup") && !has(server.lastBody, "href=\"/what\""));
    CHECK(inOrder(page("/display"), {"Display brightness", "Dark period"}) && !has(server.lastBody, "Display order"));
    CHECK(inOrder(page("/settings"), {"Clock setup", "Board setup", "Animation and font manager", "Wi-Fi settings", "Diagnostics", "Board password"}) && !has(server.lastBody, "Display panel hardware") && !has(server.lastBody, "<b>Updates") && !has(server.lastBody, "<b>About"));
    CHECK(has(server.lastBody, upgraded ? "Brightness 70% &middot; Dark period 23:00 to 07:00" : "Brightness 80% &middot; Dark period off"));
    CHECK(inOrder(page("/diag"), {"Display tests", "Status report", "Display panel hardware", "Pause, restart or shut down"}) && !has(server.lastBody, "Export all settings") && !has(server.lastBody, "Sign out") && !has(server.lastBody, "<textarea"));
    CHECK(inOrder(page("/files"), {"Installed animations", "Installed fonts"}) && !has(server.lastBody, "Add"));
    CHECK(inOrder(page("/wifi"), {"Network", "Name on the network"}) && !has(server.lastBody, "assword") && has(server.lastBody, upgraded ? "gamesroom.local" : "turbodmd.local") && has(page("/settings"), "Still the starting one") == !upgraded);
    CHECK(inOrder(page("/files/fonts"), {"Run", "Bold", "Classic", "Arcade", "Silkscreen", "Terminal"}));
    // the pictures on the fonts page are really there, and all different
    std::vector<std::string> seen; size_t at = 0; const std::string b = server.lastBody;
    while ((at = b.find("<img src=\"/", at)) != std::string::npos) { at += 10; std::string u = b.substr(at, b.find('"', at) - at); if (u.find('?') == std::string::npos) continue;
      std::map<std::string, std::string> a; std::string q = u.substr(u.find('?') + 1); size_t i = 0;
      while (i < q.size()) { size_t e = q.find("&amp;", i); if (e == std::string::npos) e = q.size(); std::string kv1 = q.substr(i, e - i); a[kv1.substr(0, kv1.find('='))] = kv1.substr(kv1.find('=') + 1); i = e + 5; }
      server.page("GET", u.substr(0, u.find('?')).c_str(), a); CHECK(server.lastCode == 200 && server.lastBody.compare(0, 2, "BM") == 0 && std::find(seen.begin(), seen.end(), server.lastBody) == seen.end()); seen.push_back(server.lastBody); }
    CHECK(seen.size() == 6); }
  // every way in leads somewhere: each link and form on every page has a handler
  { std::vector<std::string> todo = {"/"}, done; int links = 0;
    while (todo.size()) { std::string p = todo.back(); todo.pop_back(); done.push_back(p);
      std::map<std::string, std::string> a; if (p == "/feeds/set") a["f"] = "0"; if (p == "/feeds/source" || p == "/feeds/readings") a["src"] = "m";
      server.page("GET", p.c_str(), a); if (server.lastCode != 200 && server.lastCode != 303) { CHECK(false); std::cout << "  no page: " << p << "\n"; } const std::string b = server.lastBody;
      for (const char* key : {"href=", "action="}) { size_t at = 0;
        while ((at = b.find(key, at)) != std::string::npos) { at += strlen(key); if (b[at] == '"') at++; if (b[at] != '/') continue;
          std::string u = b.substr(at, b.find_first_of("\"> ?'", at) - at); links++;
          bool form = key[0] == 'a'; bool ok = server.routes.count("GET " + u) || (form && server.routes.count("POST " + u)); CHECK(ok); if (!ok) std::cout << "  dead link on " << p << ": " << u << "\n";
          if (!form && u.find('.') == std::string::npos && std::find(done.begin(), done.end(), u) == done.end() && std::find(todo.begin(), todo.end(), u) == todo.end()) todo.push_back(u); } } }
    CHECK(done.size() >= 26 && links > 100);
    for (auto w : {"/display/order", "/display/clock", "/display", "/settings/miniclock", "/files/animations", "/files/fonts", "/wifi/network", "/settings/password", "/wifi/name", "/updates", "/diag/report", "/settings/tests", "/settings/panel", "/settings/system", "/info"}) CHECK(std::find(done.begin(), done.end(), w) != done.end());
    for (auto& d : done) CHECK(d != "/mintyserver" && d != "/update" && d != "/revert"); }                         // the private pages stay unlinked

  // ---- Wi-Fi details on a card from the card maker (2.23.1) ----
  { String keepS = wifiSsid, keepP = wifiPass; auto keepT = t; bool keepD = setupDone;
    std::string before = upgraded ? "HomeNet" : "", beforeP = upgraded ? "wifi-pass" : ""; wifiSsid = before.c_str(); wifiPass = beforeP.c_str(); setupDone = false;
    for (auto bad : {"", "hello", "name=\npassword=12345678\n", "name=Shed\npassword=short\n", "name=123456789012345678901234567890123\n"}) { CHECK(!wifiFromCard(bad)); CHECK(wifiSsid == before.c_str() && !setupDone); }
    std::string card = "TurboDMD Wi-Fi details\r\nname=Paul's Shed = 2\r\npassword=  a=b c  \r\nmade=1\r\n";
    prefPut().clear(); CHECK(wifiFromCard(card.c_str()) && wifiSsid == "Paul's Shed = 2" && wifiPass == "  a=b c  " && setupDone);
    CHECK(prefPut()["wssid"] == "Paul's Shed = 2" && prefPut()["wpass"] == "  a=b c  ");
    t["cardWifi"] = prefPut()["cardWifi"];                                                        // the next start, with the same card
    wifiSsid = "Chosen on the web page"; CHECK(!wifiFromCard(card.c_str()) && wifiSsid == "Chosen on the web page");
    wifiSsid = ""; CHECK(!wifiFromCard(card.c_str()) && wifiSsid == "");                          // Wi-Fi reset: the hotspot, not the card again
    card.replace(card.find("made=1"), 6, "made=2"); CHECK(wifiFromCard(card.c_str()) && wifiSsid == "Paul's Shed = 2");      // made again
    CHECK(wifiFromCard("name=Open\npassword=\n") && wifiSsid == "Open" && wifiPass == "");        // typed by hand, a network with no password
    CHECK(diagReport().indexOf("  a=b c  ") < 0);
    { auto keepK = cardKind; t.erase("cardWifi"); wifiSsid = ""; cardKind = KIND_RUNDMD; g_wifiTxt = card; readCardWifi(); CHECK(wifiSsid == "");   // only a TurboDMD card has files
      cardKind = KIND_TURBO; readCardWifi(); CHECK(wifiSsid == "Paul's Shed = 2"); g_wifiTxt = ""; wifiSsid = "x"; readCardWifi(); CHECK(wifiSsid == "x"); cardKind = keepK; }
    t = keepT; wifiSsid = keepS; wifiPass = keepP; setupDone = keepD; }

  // ---- an animation with red and green of its own (RDA2, 2.23.1) ----
  { auto keepK = cardKind; bool keepOk = sdOk, keepC = alwaysClock; int keepSp = animSpeedPct; cardKind = KIND_TURBO; sdOk = true; alwaysClock = false; animSpeedPct = 100; testActive = false; exitNote();
    std::string a("RDA2\2\0\0\0", 8); a += std::string("\x2c\x01", 2) + std::string(4096, '\xf0'); a += std::string("\x32\0", 2); std::string second(4096, '\0'); second[0] = '\x8f'; second[4095] = '\x0f'; a += second;
    g_sdFiles()["/anim/5001.rda"] = a; g_sdFiles()["/anim/5002.rda"] = a.substr(0, 5000); g_sdFiles()["/anim/5003.rda"] = "RDA3....";
    bool inv = invertData, sw = swapPanels; int pp = panelPic; invertData = swapPanels = false; panelPic = 0;
    CHECK(startAnimation(5001) && player.rg && player.frames == 2); serviceAnimation(); CHECK(dma->R[0][0] == 255 && dma->G[0][0] == 0 && dma->R[31][127] == 255 && player.active);
    g_millis += 290; serviceAnimation(); CHECK(player.step == 1); g_millis += 20; serviceAnimation(); CHECK(player.step == 2 && dma->R[0][0] == 136 && dma->G[0][0] == 255 && dma->R[31][127] == 0 && dma->G[31][127] == 255 && dma->R[5][5] == 0);
    g_millis += 60; serviceAnimation(); CHECK(!player.active && !player.rg && !rgFrame);
    CHECK(startAnimation(5002)); serviceAnimation(); CHECK(player.active); g_millis += 400; serviceAnimation(); CHECK(!player.active);          // the file is cut short: back to the clock
    CHECK(!startAnimation(5003) && !player.active);
    g_sdFiles().clear(); invertData = inv; swapPanels = sw; panelPic = pp; cardKind = keepK; sdOk = keepOk; alwaysClock = keepC; animSpeedPct = keepSp; showCurrent(); }

  // ---- Wi-Fi set-up on the panel, one step at a time ----
  { WiFi.connected = false; wifiSsid = upgraded ? "HomeNet" : ""; exitNote(); testActive = false; startupInfoPending = false; setupStep = 0;
    startSetupAP(); CHECK(apMode && testActive && setupStep == 0);
    std::vector<std::string> seen;
    for (int i = 0; i < 4; i++) { CHECK(setupStep == i); seen.push_back(panelNow()); CHECK(litPixels() > 300); tick(5000); }
    for (int i = 0; i < 4; i++) for (int j = 0; j < i; j++) CHECK(seen[i] != seen[j]);
    CHECK(setupStep == 0 && panelNow() == seen[0]);                                               // round again
    // a panel test takes over, and the steps do not draw over it
    startDisplayTest(0); tick(6000); CHECK(dma->R[0][0] == 255 && dma->R[31][127] == 255);
    testActive = false; showCurrent(); tick(20); CHECK((testActive && testUntil == setupUntil) == !upgraded);     // with no Wi-Fi yet the steps come back
    if (upgraded) showSetupScreen();
    tick(601000); CHECK(testActive == !upgraded && apMode);                                       // a board that has a Wi-Fi goes back to its clock after ten minutes
    // picking the home Wi-Fi network: kept over the restart, and shown once
    prefPutInt().clear(); server.page("POST", "/setup", upgraded ? std::map<std::string, std::string>{{"ssid","HomeNet"},{"pass","pw"},{"cur","pauls-own-pass"}} : std::map<std::string, std::string>{{"ssid","HomeNet"},{"pass","pw"}});
    CHECK(restartPending && setupDone && prefPutInt()["wnew"] == 1 && has(server.lastBody, "home Wi-Fi network"));
    restartPending = false; stopSetupAP(); CHECK(!apMode);
    n["wnew"] = 1; setupDone = false; loadFeatures(); CHECK(setupDone);                           // the restart
    testActive = false; startupInfoPending = true; testActive = true; testUntil = millis() + 20000; logoShownAt = millis(); drawLogo();
    WiFi.connected = true; tick(4000); CHECK(setupDone);                                          // the logo first
    tick(1500); CHECK(!setupDone && testActive && prefPutInt()["wnew"] == 0);
    CHECK(panelIs([] { showConnected(); })); tick(59000); CHECK(testActive); tick(2000); CHECK(!testActive);
    n.erase("wnew");
    // joined while the hotspot is still open (or from the browser installer): straight away
    WiFi.connected = false; startSetupAP(); setSetupDone(true); tick(100); CHECK(setupDone); WiFi.connected = true; tick(20);
    CHECK(!setupDone && testActive && testUntil != setupUntil && panelIs([] { showConnected(); })); testActive = false; stopSetupAP();
    // a name too long for the panel: the IP address instead
    { String h0 = hostName; hostName = "a-very-long-name-for-a-board"; showConnected(); std::string a = panelNow(); hostName = "another-very-long-board-name"; showConnected(); CHECK(a == panelNow()); hostName = h0; showConnected(); CHECK(a != panelNow()); testActive = false; }
    // opened by hand from the Network page while the Wi-Fi works: ten minutes to join it, not one
    server.page("POST", "/wifi", {{"a","hotspot"}}); CHECK(apMode && setupByHand); tick(120000); CHECK(apMode); tick(500000); CHECK(!apMode && !setupByHand);
    WiFi.connected = false; g_millis += 1; startSetupAP(); WiFi.connected = true; tick(62000); CHECK(!apMode); }
  exitNote(); testActive = false; showCurrent();
  std::cout << (fails == before ? "  passed\n" : "  FAILED\n");
}

// ---------------- 2.9.0: four tabs, a clock with no off switch, eight steps, the hidden Revert page.
// On a new board and on one with what 2.8.0 stored: Show clock unticked, six steps ----------------
void v29tests(bool upgraded) {
  std::cout << (upgraded ? "2.9.0 on a board upgraded from 2.8.0\n" : "2.9.0 on a new board\n");
  int before = fails;
  auto& n = prefIntOverride(); auto& t = prefStrOverride();
  t.clear(); n.clear(); prefRemoved().clear(); prefPut().clear(); prefPutInt().clear(); wmWaiting.clear();
  if (upgraded) {
    n["setv"] = 28; n["bright"] = 178; n["darkOn"] = 1; n["darkFrom"] = 1380; n["darkTo"] = 420; n["clkOn"] = 0; n["clkCol"] = 1; n["clkFont"] = 1; n["clkSize"] = 15; n["clock24"] = 0;
    n["animevery"] = 5; n["playFor"] = 2; n["fWx"] = 1; n["fFeed"] = 1; n["fMqtt"] = 1; n["useHa"] = 0; n["splashOn"] = 0;  t["mqHost"] = "192.168.1.103";
    t["order"] = "c60,b30,c20,a45,c45,m120"; t["apass"] = "pauls-own-pass"; t["wxPlace"] = "LEEDS"; t["host"] = "gamesroom"; t["wssid"] = "HomeNet"; t["wpass"] = "wifi-pass";
  }
  loadSettings(); loadFeatures(); loadWaiting();
  server.headers.clear(); server.authOk = true; apMode = false; displayPaused = false; applyBrightness(true); restartPending = false;
  exitNote(); endInfo(); testActive = false; stopAnimation(); stopPlaying(); feedClear(); orderChanged();
  auto page = [&](const char* p) { server.page("GET", p); return server.lastBody; };
  // ---- what an upgrade keeps ----
  CHECK(prefPutInt()["setv"] == 29 && !prefPutInt().count("clkOn"));
  if (upgraded) {
    CHECK(ordText() == "c60,b30,c20,a45,c45,m120" && brightnessPct() == 70 && darkOn && darkFrom == 1380 && darkTo == 420 && clockCol == 1 && clockFont == 1 && clockSize == 15 && !clock24 && playFor == 2);
    CHECK(adminPass == "pauls-own-pass" && wxPlace == "LEEDS" && hostName == "gamesroom" && wifiSsid == "HomeNet" && wifiPass == "wifi-pass" && featWeather && featFeed && !useHa && animEveryMin == 5);
    CHECK(std::find(prefRemoved().begin(), prefRemoved().end(), "clkOn") != prefRemoved().end());
  } else CHECK(ordText() == "c45,a45" && brightnessPct() == 80);
  // ---- the clock shows whenever it is in the list, whatever the old switch said ----
  { bool q = darkOn; darkOn = false; applyBrightness(true); orderChanged(); tick(1000); CHECK(ordNow == 'c' && litPixels() > 20); darkOn = q; applyBrightness(true); }
  // ---- eight steps, kept over a restart; a ninth is not taken ----
  { std::string want = "c20,a30,c45,b60,c120,a180,c300,b45";
    server.page("POST", "/display/order", {{"k1","c"},{"t1","20"},{"k2","a"},{"t2","30"},{"k3","c"},{"t3","45"},{"k4","b"},{"t4","60"},{"k5","c"},{"t5","120"},{"k6","a"},{"t6","180"},{"k7","c"},{"t7","300"},{"k8","b"},{"t8","45"},{"k9","a"},{"t9","45"}});
    CHECK(ordN == 8 && ordText().s == want && prefPut()["order"] == want);
    auto t0 = t; auto n0 = n; t["order"] = want; n["setv"] = 29; ordParse(""); loadSettings(); CHECK(ordText().s == want);
    std::string b = page("/display/order"); int rows = 0; for (size_t at = 0; (at = b.find("class=ostp", at)) != std::string::npos; at++) rows++;
    CHECK(rows == 8 && has(b, "n>=8") && !has(b, "<option value=c data-off") && has(b, "n=8,add"));      // Clock is never greyed out for good
    ordParse("c20,c30,a45,c45"); CHECK(ordText() == "c20,a45");                                            // never beside itself, last and first included
    t = t0; n = n0; loadSettings(); }
  // ---- Firmware update: no claim before it has looked, or after a failed look ----
  { updErr = ""; updAvail = false; updLatest = ""; std::string b = page("/updates");
    CHECK(has(b, "<div class=title>Firmware update</div>") && has(b, "Firmware version <b>" FW_VERSION "</b> installed") && has(b, "<div id=fw><div class=ucheck>Checking for updates... please wait</div></div>"));
    updAsked = true; updAskedAt = millis(); updErr = "no answer"; CHECK(has(page("/api/firmware"), "\"error\":\"Could not check for updates\"")); updErr = ""; updLatest = ""; }
  // ---- /revert: hidden, behind the sign-in, and it does nothing it is not asked to ----
  { restartPending = false; Update.canRoll = false; std::string b = page("/revert");
    CHECK(server.lastCode == 200 && has(b, "There is no previous version on this board") && !has(b, "Revert to") && has(b, "href=/update>Choose an update file") && !has(b, "class=on>"));
    int was = Update.rolled; server.page("POST", "/revert", {{"a","rollback"}}); CHECK(Update.rolled == was && !restartPending && server.sent["Location"] == "/revert");
    Update.canRoll = true; fwPrev = "2.8.0"; CHECK(has(page("/revert"), ">Revert to version 2.8.0</button>") && has(server.lastBody, "confirm("));
    server.page("POST", "/revert", {}); CHECK(Update.rolled == was && !restartPending);
    server.authOk = false; server.page("GET", "/revert"); CHECK(server.lastCode != 200); server.page("POST", "/revert", {{"a","rollback"}}); CHECK(Update.rolled == was && !restartPending); server.authOk = true;
    server.page("POST", "/revert", {{"a","rollback"}}); CHECK(Update.rolled == was + 1 && restartPending && skipVer == FW_VERSION && has(server.lastBody, "Going back to the previous version"));
    restartPending = false; setSkipVer(""); fwPrev = ""; }
  // ---- Board setup keeps each choice as it is made ----
  { int b0 = brightness, f = darkFrom, to = darkTo; bool on = darkOn;
    server.page("POST", "/display", {{"bright","40"}}); server.page("POST", "/display", {{"k","dark"},{"on","1"}}); server.page("POST", "/display", {{"dark_from","21:00"}}); server.page("POST", "/display", {{"dark_to","05:30"}});
    CHECK(server.sent["Location"] == "/display" && brightnessPct() == 40 && darkOn && darkFrom == 1260 && darkTo == 330 && has(page("/settings"), "Brightness 40% &middot; Dark period 21:00 to 05:30"));
    brightness = b0; darkFrom = f; darkTo = to; darkOn = on; saveSettings(); }
  std::cout << (fails == before ? "  passed\n" : "  FAILED\n");
}

// ---------------- 2.9.1: the phone keeps the logo, the style and the tab script; nothing says "on trial".
// On a new board and on one with what 2.9.0 stored ----------------
void v291tests(bool upgraded) {
  std::cout << (upgraded ? "2.9.1 on a board upgraded from 2.9.0\n" : "2.9.1 on a new board\n");
  int before = fails;
  auto& n = prefIntOverride(); auto& t = prefStrOverride();
  t.clear(); n.clear(); prefRemoved().clear(); prefPut().clear(); prefPutInt().clear(); wmWaiting.clear();
  if (upgraded) {
    n["setv"] = 29; n["bright"] = 178; n["darkOn"] = 1; n["darkFrom"] = 1380; n["darkTo"] = 420; n["clkCol"] = 1; n["clkFont"] = 1; n["clkSize"] = 15; n["clock24"] = 0; n["fWx"] = 1;
    t["order"] = "c20,a30,c45,b60,c120,a180,c300,b45"; t["apass"] = "pauls-own-pass"; t["host"] = "gamesroom"; t["wssid"] = "HomeNet"; t["wpass"] = "wifi-pass";
  }
  loadSettings(); loadFeatures(); loadWaiting();
  server.headers.clear(); server.authOk = true; apMode = false; displayPaused = false; applyBrightness(true); updAvail = false; updLatest = "";
  auto page = [&](const char* p) { server.sent.clear(); server.page("GET", p); return server.lastBody; };
  if (upgraded) CHECK(ordText() == "c20,a30,c45,b60,c120,a180,c300,b45" && brightnessPct() == 70 && darkOn && darkFrom == 1380 && darkTo == 420 && clockFont == 1 && clockSize == 15 && !clock24 && featWeather && adminPass == "pauls-own-pass" && hostName == "gamesroom" && wifiSsid == "HomeNet" && wifiPass == "wifi-pass");
  else CHECK(ordText() == "c45,a45" && brightnessPct() == 80);
  // ---- kept on the phone until the next version; no password needed ----
  server.authOk = false;
  for (const char* p : {"/family.css", "/logo.png", "/tabs.js"}) {
    server.page("GET", p, {{"v", FW_VERSION}}); CHECK(server.lastCode == 200 && server.sent["Cache-Control"] == "max-age=31536000, immutable");
    server.args.clear(); page(p); CHECK(server.lastCode == 200 && server.sent["Cache-Control"] == "max-age=3600");
  }
  CHECK(has(sourceFile("tabs.js"), "pointerdown"));
  server.authOk = true;
  // ---- a version not yet confirmed: no message, and /revert says to wait ----
  otaPending = true; Update.canRoll = false; updAvail = true; updLatest = "9.9.9";
  for (const char* p : {"/", "/settings", "/updates", "/revert", "/info", "/diag"}) CHECK(!has(page(p), "on trial"));
  CHECK(has(page("/revert"), "Try again in a minute") && !has(page("/"), "is available"));
  otaPending = false; CHECK(has(page("/"), "Version 9.9.9 is available") && has(page("/revert"), "There is no previous version on this board"));
  updAvail = false; updLatest = "";
  std::cout << (fails == before ? "  passed\n" : "  FAILED\n");
}

// ---------------- 2.10.0: live football, Home Assistant read directly, the mini clock page and
// the update page that checks by itself. On a new board and on one with what 2.9.1 stored ----------------
std::string haState(const std::string& id, const std::string& state, const std::string& attrs) {
  return "{\"entity_id\":\"" + id + "\",\"state\":\"" + state + "\",\"attributes\":{\"junk\":[1,{\"a\":\"]}\"}]" + (attrs.size() ? "," + attrs : "") + "},\"last_changed\":\"2026-12-26T06:00:00+00:00\",\"context\":{\"id\":\"01\",\"parent_id\":null}}";
}
std::string matchJson(int id, const char* when, const char* status, const char* h, const char* a, int hs, int as, const char* more = "") {
  std::string sc = hs < 0 ? "{\"home\":null,\"away\":null}" : "{\"home\":" + std::to_string(hs) + ",\"away\":" + std::to_string(as) + "}";
  return "{\"area\":{\"id\":2072},\"competition\":{\"code\":\"PL\"},\"id\":" + std::to_string(id) + ",\"utcDate\":\"" + when + "\",\"status\":\"" + status + "\",\"homeTeam\":{\"id\":57,\"name\":\"Home\",\"tla\":\"" + h +
         "\"},\"awayTeam\":{\"id\":64,\"name\":\"Away\",\"tla\":\"" + a + "\"},\"score\":{\"winner\":null,\"fullTime\":" + sc + ",\"halfTime\":" + sc + "}" + more + "}";
}
void v210tests(bool upgraded) {
  std::cout << (upgraded ? "2.10.0 on a board upgraded from 2.9.1\n" : "2.10.0 on a new board\n");
  int before = fails;
  auto& n = prefIntOverride(); auto& t = prefStrOverride();
  t.clear(); n.clear(); prefRemoved().clear(); prefPut().clear(); prefPutInt().clear(); g_web.clear(); g_asked.clear();
  if (upgraded) {     // a 2.9.1 board: trains, one football team, one feed colour, Home Assistant sending readings, a changed password
    n["setv"] = 29; n["bright"] = 178; n["animevery"] = 5; n["fWx"] = 1; n["fTrain"] = 1; n["fFoot"] = 1; n["fFeed"] = 1; n["fMqtt"] = 1; n["useHa"] = 1; n["icol"] = 2; n["cLarge"] = 1; n["mqPort"] = 1884; n["fdLearn"] = 0;
    t["order"] = "c60,b30,m45,h20"; t["trKey"] = "rail"; t["trFrom"] = "KGX"; t["fbKey"] = "FB-KEY"; t["fbTeam"] = "57"; t["mqHost"] = "192.168.1.103"; t["mqUser"] = "board"; t["mqPass"] = "BROKER-PW"; t["cdDate"] = "2027-07-01"; t["cdName"] = "HOLIDAY";
    t["fdIOff"] = "\nm:lexus.odometer\nh:kitchen.temp\n"; t["fdGOff"] = "\nh:kitchen\nm:fiat\n"; t["fdSeen"] = "\nm:lexus.battery\nh:kitchen.temp\nm:lexus.odometer\nh:hall.temp\n";
    t["apass"] = "pauls-own-pass"; t["wxPlace"] = "LEEDS"; t["host"] = "gamesroom"; t["wssid"] = "HomeNet"; t["wpass"] = "wifi-pass";
  }
  loadSettings(); loadFeatures(); loadWaiting();
  server.headers.clear(); server.authOk = true; apMode = false; displayPaused = false; darkOn = false; applyBrightness(true); restartPending = false; WiFi.connected = true;
  exitNote(); endInfo(); testActive = false; stopAnimation(); stopPlaying(); feedClear(); matches.clear(); goals.clear(); haForget(); orderChanged();
  auto page = [&](const std::string& p) { server.page("GET", p.c_str()); return server.lastBody; };
  auto press = [&](const char* k, const char* back) { server.page("POST", "/feeds/toggle", {{"k",k},{"back",back}}); return server.sent["Location"]; };

  // ---- what an upgrade keeps, and what goes ----
  CHECK(!fbOn && !haLinked && haOn == "\n");
  if (upgraded) {
    CHECK(ordText() == "c60,b30,m45,h20" && brightnessPct() == 70 && adminPass == "pauls-own-pass" && wxPlace == "LEEDS" && hostName == "gamesroom" && wifiSsid == "HomeNet" && wifiPass == "wifi-pass" && clockLarge);
    CHECK(featWeather && featFootball && featFeed && useHa && mqHost == "192.168.1.103" && mqPort == 1884 && mqUser == "board" && mqPass == "BROKER-PW" && cdName == "HOLIDAY" && cdDate == "2027-07-01");
    CHECK(fbKey == "FB-KEY" && footReady() && !footOn() && !prefPut().count("fbTeams"));             // the key stays; the button starts at Show
    CHECK(feedItemsOff == "\nm:lexus.odometer\n" && feedGroupsOff == "\nm:fiat\n" && feedSeen == "\nm:lexus.battery\nm:lexus.odometer\n");
    for (auto k : {"fTrain", "trKey", "trFrom", "fbTeam", "icol", "fMqtt"}) CHECK(prefRemoved().count(k));
    CHECK(prefPutInt().count("bltOn"));
  } else CHECK(!featWeather && !featFootball && !featFeed && !useHa && mqHost == "" && alwaysClock && !clockLarge);
  { auto n0 = n; auto t0 = t; n["bltOn"] = 1; n["fbOn"] = 1; prefRemoved().clear(); loadFeatures(); CHECK(fbOn && prefRemoved().empty()); n = n0; t = t0; loadFeatures(); }     // once only
  { int a0 = animEveryMin; (void)a0; featWeather = false; wx.ok = false; featFootball = false; featFeed = false; tick(50); }

  // ---- helpers ----
  CHECK(isoTime("1970-01-01T00:00:00Z") == 0 && isoTime("2026-12-26T15:00:00Z") == 1798297200u && isoTime("2026-12-26T15:00:00+01:00") == 1798293600u && isoTime("2026-12-26T15:00:00.123456+00:00") == 1798297200u && isoTime("rubbish") == 0 && isoTime(nullptr) == 0);

  // ---- football: what is asked, and when ----
  { const uint32_t noon = isoTime("2026-12-26T12:00:00Z"); String key0 = fbKey; bool old = false;
    fbKey = "FB-KEY"; fbWide = ""; fbAt = 0; matches.clear(); goals.clear(); fbOn = featFootball = true;
    auto url = [](const char* a, const char* b) { return std::string("https://api.football-data.org/v4/matches?dateFrom=") + a + "&dateTo=" + b + "&competitions=PL"; };
    auto list = [](std::vector<std::string> v) { std::string o = "{\"filters\":{\"matches\":0},\"resultSet\":{\"count\":3},\"matches\":["; for (size_t i = 0; i < v.size(); i++) o += (i ? "," : "") + v[i]; return o + "]}"; };
    auto panel = [&](uint32_t t) { std::string o; for (auto* m : footPanel(t, old)) o += std::string(m->h) + " " + std::to_string(m->hs) + "-" + std::to_string(m->as) + " " + m->a + " " + m->state + ";"; return o; };
    g_web[url("2026-12-26", "2027-01-01")] = {200, list({matchJson(1, "2026-12-26T12:30:00Z", "TIMED", "MUN", "NEW", -1, 0), matchJson(2, "2026-12-26T15:00:00Z", "TIMED", "LIV", "ARS", -1, 0), matchJson(3, "2026-12-28T20:00:00Z", "SCHEDULED", "CHE", "TOT", -1, 0), matchJson(4, "2026-12-26T15:00:00Z", "POSTPONED", "EVE", "WHU", -1, 0)})};
    CHECK(fetchFootball(noon) && matches.size() == 3 && g_lastHeaders["X-Auth-Token"] == "FB-KEY" && errFoot.startsWith("ok") && panel(noon) == "");       // nothing is being played: the board carries on
    CHECK(footNextAsk(noon) == noon + 900);                                                         // a quarter of an hour before the first kick-off
    CHECK(footNextAsk(noon + 1000) == noon + 1860 && footNextAsk(noon + 2000) == noon + 2100);       // a minute after it, then every 100 seconds
    // the next look asks for today and tomorrow only, and keeps the days further on
    g_web[url("2026-12-26", "2026-12-27")] = {200, list({matchJson(1, "2026-12-26T12:30:00Z", "IN_PLAY", "MUN", "NEW", 0, 0), matchJson(2, "2026-12-26T15:00:00Z", "TIMED", "LIV", "ARS", -1, 0)})};
    CHECK(fetchFootball(noon + 2100) && matches.size() == 3 && panel(noon + 2100) == "MUN 0-0 NEW l;" && !old);
    CHECK(panel(noon + 2100 + 601) == "MUN 0-0 NEW l;" && old && panel(noon + 2100 + 1801) == "");       // no news for ten minutes: dimmer; for thirty: gone
    // a goal and a red card
    g_web[url("2026-12-26", "2026-12-27")] = {200, list({matchJson(1, "2026-12-26T12:30:00Z", "IN_PLAY", "MUN", "NEW", 0, 1, ",\"bookings\":[{\"minute\":9,\"team\":{\"id\":57},\"card\":\"RED_CARD\"},{\"team\":{\"id\":57},\"card\":\"YELLOW\"}]"), matchJson(2, "2026-12-26T15:00:00Z", "TIMED", "LIV", "ARS", -1, 0)})};
    CHECK(fetchFootball(noon + 2200) && goals.size() == 2 && !goals[0].red && !goals[0].home && goals[1].red && goals[1].home);
    // one ruled out is no goal; behind a message or Spotify they are dropped
    std::string one0 = list({matchJson(1, "2026-12-26T12:30:00Z", "IN_PLAY", "MUN", "NEW", 0, 0)}), one1 = list({matchJson(1, "2026-12-26T12:30:00Z", "IN_PLAY", "MUN", "NEW", 0, 1)});
    goals.clear(); g_web[url("2026-12-26", "2026-12-27")] = {200, one0}; fetchFootball(noon + 2300); CHECK(goals.empty());
    playMode = 1; g_web[url("2026-12-26", "2026-12-27")] = {200, one1}; fetchFootball(noon + 2400); CHECK(goals.empty()); playMode = 0;
    // half time, then the final score: half an hour from the moment it was seen to end
    g_web[url("2026-12-26", "2026-12-27")] = {200, list({matchJson(1, "2026-12-26T12:30:00Z", "PAUSED", "MUN", "NEW", 1, 1), matchJson(2, "2026-12-26T15:00:00Z", "TIMED", "LIV", "ARS", -1, 0)})};
    fetchFootball(noon + 5000); CHECK(goals.empty() && panel(noon + 5000) == "MUN 1-1 NEW h;");                  // too long ago for its goals to be news
    g_web[url("2026-12-26", "2026-12-27")] = {200, list({matchJson(1, "2026-12-26T12:30:00Z", "FINISHED", "MUN", "NEW", 2, 1), matchJson(2, "2026-12-26T15:00:00Z", "TIMED", "LIV", "ARS", -1, 0)})};
    fetchFootball(noon + 8700); fetchFootball(noon + 9000); CHECK(panel(noon + 8700) == "MUN 2-1 NEW f;" && panel(noon + 8700 + 1799) == "MUN 2-1 NEW f;" && panel(noon + 8700 + 1800) == "");
    for (auto c : {std::make_pair(429, "asked to wait"), {403, "key refused"}, {200, "unexpected reply"}}) { g_web[url("2026-12-26", "2026-12-27")] = {c.first, "{}"}; CHECK(!fetchFootball(noon + 9100) && has(errFoot.s, c.second) && matches.size() == 3); }
    // results that were final before the board looked are not brought up
    matches.clear(); g_web[url("2026-12-26", "2026-12-27")] = {200, list({matchJson(1, "2026-12-26T12:30:00Z", "FINISHED", "MUN", "NEW", 2, 1)})}; fetchFootball(noon + 9200); CHECK(matches.size() == 1 && panel(noon + 9200) == "");
    // a long reply is cut, so the memory stays small
    fbWide = ""; { std::vector<std::string> v; for (int i = 0; i < 150; i++) v.push_back(matchJson(100 + i, "2026-12-26T15:00:00Z", "TIMED", "AAA", "BBB", -1, 0)); g_web[url("2026-12-26", "2027-01-01")] = {200, list(v)}; }
    CHECK(fetchFootball(noon) && matches.size() == 64);
    // the settings page: the key and nothing else
    fbKey = ""; featFootball = false;
    server.page("POST", "/feeds/set", {{"f","2"},{"fbKey","NEW-KEY"}}); CHECK(fbKey == "NEW-KEY");
    CHECK(has(page("/feeds/set?f=2"), "placeholder='*****'") && has(server.lastBody, "name=fbKey__clear") && !has(server.lastBody, "NEW-KEY") && !has(server.lastBody, "<select") && !has(server.lastBody, "Teams to follow"));
    fbKey = key0; fbOn = false; matches.clear(); goals.clear(); fbAt = 0; }

  // ---- Home Assistant: linking ----
  useHa = false; haForget(); ordParse("c60"); orderChanged(); g_web.clear(); g_asked.clear();
  const std::string ha = "http://192.168.1.50:8123", S = "/feeds/source?src=h";
  { std::string b = page("/feeds"); CHECK(has(b, "<a class='srow grey' href=\"/feeds/source?src=h\">") && has(b, "<b>Home Assistant feeds</b><span class='st-bad'>Switched off"));
    b = page(S); CHECK(has(b, "Use Home Assistant") && has(b, "class='oo off'>OFF") && !has(b, "Access token"));
    CHECK(press("ha", S.c_str()) == S && useHa); b = page(S); CHECK(has(b, "value=\"http://homeassistant.local:8123\"") && has(b, "How to get an access token") && has(b, ">Link</button>") && has(b, "class='oo on'>ON"));
    tick(5000); CHECK(g_asked.empty());                                                              // not linked: asks nothing
    CHECK(haCleanUrl("192.168.1.50") == "http://192.168.1.50:8123" && haCleanUrl(" http://ha.local/lovelace/0 ") == "http://ha.local:8123" && haCleanUrl("https://my.example.org/") == "https://my.example.org" && haCleanUrl("ha:99999") == "" && haCleanUrl("ftp://x") == "" && haCleanUrl("a b") == "" && haCleanUrl("") == "");
    auto link = [&](const char* u, const char* k) { server.page("POST", "/feeds/source", {{"src","h"},{"haUrl",u},{"haToken",k}}); return server.lastBody; };
    CHECK(has(link("", "abc"), "Type the address of Home Assistant") && has(link("192.168.1.50", ""), "Paste an access token"));
    b = link("192.168.1.50", "TOKEN-1"); CHECK(has(b, "reach Home Assistant at that address") && has(b, "value=\"TOKEN-1\"") && !haLinked);
    g_web[ha + "/api/"] = {401, "401: Unauthorized"}; CHECK(has(link("192.168.1.50", "TOKEN-1"), "Home Assistant refused the access token"));
    g_web[ha + "/api/"] = {200, "<html>router</html>"}; CHECK(has(link("192.168.1.50", "TOKEN-1"), "but not as Home Assistant") && !haLinked);
    g_web[ha + "/api/"] = {200, "{\"message\":\"API running.\"}"};
    std::string all = "[" + haState("sensor.hall_temperature", "19.46", "\"friendly_name\":\"Hall temperature\",\"device_class\":\"temperature\",\"unit_of_measurement\":\"\xC2\xB0" "C\"") + "," +
      haState("sensor.phone_battery", "12", "\"friendly_name\":\"Phone\",\"device_class\":\"battery\",\"unit_of_measurement\":\"%\"") + ", \n" +
      haState("sensor.attic_temperature", "unavailable", "\"friendly_name\":\"Attic <b>\",\"device_class\":\"temperature\"") + "," +
      haState("binary_sensor.front_door", "on", "\"friendly_name\":\"Front door\",\"device_class\":\"door\"") + "," +
      haState("climate.lounge", "heat", "\"friendly_name\":\"Lounge\",\"current_temperature\":20.5") + "," + haState("weather.home", "partlycloudy", "\"temperature\":7,\"temperature_unit\":\"\xC2\xB0" "C\"") + "," +
      haState("sensor.next_bin", "2026-12-28T07:00:00+00:00", "\"device_class\":\"timestamp\"") + "," + haState("sensor.solar", "2351.8", "\"device_class\":\"power\",\"unit_of_measurement\":\"W\"") + "," +
      haState("automation.x", "on", "") + "," + haState("zone.home", "0", "") + "," + haState("media_player.spotify_paul", "playing", "\"friendly_name\":\"Spotify\"") + "]";
    g_web[ha + "/api/states"] = {200, all}; g_web[ha + "/api/states/media_player.spotify_paul"] = {200, haState("media_player.spotify_paul", "idle", "")};
    link("192.168.1.50", " TOKEN\n-1 "); CHECK(server.sent["Location"] == S && haLinked && haToken == "TOKEN-1" && g_lastHeaders["Authorization"] == "Bearer TOKEN-1" && prefPut()["haToken"] == "TOKEN-1" && haConnected && haMusic == "media_player.spotify_paul"); }
  // ---- everything starts off; groups, readings, values ----
  { CHECK(haCount[HK_TEMP] == 2 && haCount[HK_BATT] == 1 && haCount[HK_DOORS] == 1 && haCount[HK_HEAT] == 1 && haCount[HK_WX] == 1 && haCount[HK_ENERGY] == 1 && haCount[HK_OTHER] == 1 && haCount[HK_MUSIC] == 0 && feedPieces.empty() && feedShownCount() == 0);
    std::string b = page(S); CHECK(has(b, "<b>Temperatures</b>") && has(b, "0 of 2 shown") && has(b, "href=\"/feeds/connection?src=h\">Connection information") && has(b, "class='cogb binb'") && !has(b, "TOKEN-1"));
    CHECK(has(page("/feeds"), "Linked &middot; 0 of 8 on") && !has(server.lastBody, "srow grey"));
    const char* T = "/feeds/readings?src=h&g=temperature"; b = page(T);
    CHECK(has(b, "<b>Hall temperature</b>") && has(b, "19.5C") && has(b, "Attic &lt;b>") && b.find("Attic") < b.find("Hall") && has(b, "0 of 24") && has(b, "/feeds/reading?i=sensor.hall_temperature"));
    CHECK(press("g:h:temperature", S.c_str()) == std::string(T) + "&pick=1");                                                 // a group with nothing chosen opens its page
    press("i:h:sensor.hall_temperature", T); CHECK(haOn == "\nsensor.hall_temperature\n" && feedShownCount() == 1 && ordText() == "c60,h45" && prefPut()["haOn"] == "\nsensor.hall_temperature\n");       // and the panel gets a step for them
    press("i:h:sensor.made_up", T); CHECK(haOn == "\nsensor.hall_temperature\n");
    g_web[ha + "/api/states/sensor.hall_temperature"] = {200, haState("sensor.hall_temperature", "21.04", "\"friendly_name\":\"Hall temperature\",\"device_class\":\"temperature\",\"unit_of_measurement\":\"\xC2\xB0" "C\"")};
    tick(1000); CHECK(feedPieces.size() == 1 && feedPieces[0].text == "21.0C" && feedPieces[0].label == "HALL TEMPERATUR");
    { g_asked.clear(); tick(60000); int k = 0; for (auto& u : g_asked) if (has(u, "sensor.hall")) k++; CHECK(k == 2); }       // one reading: twice a minute
    page("/feeds/readings?src=h&g=battery"); press("i:h:sensor.phone_battery", T); CHECK(feedPieces.size() == 2 && feedPieces[1].text == "12%"); page("/feeds/readings?src=h&g=doors"); press("i:h:binary_sensor.front_door", T);
    haList(); CHECK(feedPieces.size() == 3 && feedPieces[1].level == 3 && feedPieces[1].bar == 12 && feedPieces[2].text == "OPEN" && feedPieces[0].text == "19.5C");
    { JsonDocument f, d; haFilter(f); HaItem it; auto val = [&](const char* id, const char* st, const char* at) { deserializeJson(d, haState(id, st, at).c_str()); return haItem(d, it) ? it.text.s : std::string("no"); };
      CHECK(val("climate.a", "heat", "\"current_temperature\":20.5") == "20.5C" && val("sensor.a", "2351.8", "\"unit_of_measurement\":\"W\"") == "2352 W" && val("sensor.a", "0.123", "\"unit_of_measurement\":\"kWh\"") == "0.12 KWH" && val("sensor.a", "2026-12-28T07:00:00+00:00", "") == "28 DEC 07:00");
      CHECK(val("sensor.a", "nan", "") == "NAN" && val("sensor.a", "5e", "") == "5E" && val("sensor.a", "unknown", "") == "--" && val("binary_sensor.a", "off", "\"device_class\":\"motion\"") == "NO" && val("person.a", "not_home", "") == "NOT HOME" && val("script.a", "on", "") == "no" && val("sensor.bad/../x", "1", "") == "no"); }
    // the name on the panel
    CHECK(has(page("/feeds/reading?i=sensor.hall_temperature"), "value=\"HALL TEMPERATUR\"")); server.page("POST", "/feeds/reading", {{"i","sensor.hall_temperature"},{"name","hall"}});
    CHECK(server.sent["Location"] == "/feeds/reading?i=sensor.hall_temperature" && feedPieces[0].label == "HALL" && haNames == "\nsensor.hall_temperature=HALL\n"); haList(); CHECK(feedPieces[0].label == "HALL");
    server.page("POST", "/feeds/reading", {{"i","sensor.hall_temperature"},{"name",""}}); CHECK(haNames == "\n" && feedPieces[0].label == "HALL TEMPERATUR");
    // a group off and on again
    press("g:h:temperature", S.c_str()); CHECK(feedShownCount() == 2); press("g:h:temperature", S.c_str()); CHECK(feedShownCount() == 3);
    // the bin, and bringing things back
    server.page("POST", "/feeds/remove", {{"k","g:h:battery"},{"back",S}}); CHECK(feedPieces.size() == 2 && !has(page(S), "<b>Batteries</b>") && has(prefPut()["haGGone"], "battery"));
    page(T); server.page("POST", "/feeds/remove", {{"k","i:h:sensor.hall_temperature"},{"back",T}}); CHECK(feedPieces.size() == 1 && !has(page(T), "<b>Hall temperature</b>") && haCount[HK_TEMP] == 1 && !feedListHas(haOn, "sensor.hall_temperature"));
    haList(); CHECK(haCount[HK_TEMP] == 1 && haCount[HK_BATT] == 0);
    b = page("/feeds/connection?src=h"); CHECK(has(b, "Bring back removed feeds (2)") && has(b, "placeholder='*****'") && has(b, "name=haToken__clear") && !has(b, "TOKEN-1") && has(b, "value=\"http://192.168.1.50:8123\""));
    server.page("POST", "/feeds/connection", {{"src","h"},{"a","restore"}}); CHECK(haCount[HK_TEMP] == 2 && haCount[HK_BATT] == 1 && !has(page("/feeds/connection?src=h"), "Bring back")); }
  // ---- the squares are shared, and a long list is searched ----
  { std::string all = "["; for (int i = 0; i < 100; i++) { char id[40], nm[120]; snprintf(id, sizeof(id), "sensor.r%03d", i); snprintf(nm, sizeof(nm), "\"friendly_name\":\"Room %03d\",\"device_class\":\"humidity\",\"unit_of_measurement\":\"%%\"", i); all += (i ? "," : "") + haState(id, std::to_string(i), nm); }
    auto was = g_web[ha + "/api/states"]; g_web[ha + "/api/states"] = {200, all + "]"}; haOn = "\n"; feedClearSrc('h'); haRowsKind = -1; haList();
    const char* H = "/feeds/readings?src=h&g=humidity"; std::string b = page(H); CHECK(haRows.size() == 80 && haRowsAll == 100 && has(b, "Search all 100") && has(b, "Page 1 of 20"));
    b = page(std::string(H) + "&q=room+09"); b = (server.page("GET", "/feeds/readings", {{"src","h"},{"g","humidity"},{"q","Room 09"}}), server.lastBody); CHECK(haRowsAll == 10 && has(b, "Room 095") == false && has(b, "Room 090"));
    page(H); for (int i = 0; i < 24; i++) { char k[30]; snprintf(k, sizeof(k), "i:h:sensor.r%03d", i); CHECK(press(k, H) == H); } CHECK(feedShownCount() == 24);
    CHECK(press("i:h:sensor.r040", H) == std::string(H) + "&full=1" && feedShownCount() == 24 && !feedListHas(haOn, "sensor.r040")); CHECK(has(page(std::string(H) + "&full=1"), "No more space."));
    g_web[ha + "/api/states"] = was; haOn = "\n"; haRowsKind = -1; haList(); CHECK(feedPieces.empty()); }
  // ---- it goes away and comes back; a cleared token; music ----
  { page("/feeds/readings?src=h&g=temperature"); press("i:h:sensor.hall_temperature", "/feeds"); tick(1000);
    auto keep = g_web; g_web.clear(); tick(40000); CHECK(!haConnected && haError.length() && feedPieces.size() == 1 && has(page("/feeds"), "<span class='st-bad'>Not connected"));      // the last value stays (and dims after five minutes)
    { bool found = false; for (auto& p : diagProblems()) if (has(p.s, "Home Assistant feeds:")) found = true; CHECK(found && !has(diagReport().s, "TOKEN-1")); }
    { g_asked.clear(); tick(300000); CHECK(g_asked.size() <= 6); }                                  // one try a minute
    g_web = keep; tick(61000); CHECK(haConnected && haError == "");
    g_web[ha + "/api/states/media_player.spotify_paul"] = {200, haState("media_player.spotify_paul", "playing", "\"media_title\":\"Blue Monday\",\"media_artist\":\"New Order\",\"media_duration\":449,\"media_position\":83,\"media_position_updated_at\":\"2026-12-26T06:00:00+00:00\"")};
    if (!spotH) { tick(11000); CHECK(spotSrc() == -1 && has(page(S), "No button on Home")); press("s:h", S.c_str()); }
    tick(11000); CHECK(spotSrc() == 1 && spot[1].track == "BLUE MONDAY" && spot[1].len == 449 && spot[1].pos == 83 && spot[1].pts == isoTime("2026-12-26T06:00:00Z") && has(page("/"), "Show Spotify &ldquo;Now Playing&rdquo;"));
    // the daily check-in says it is in use
    // another address that does not answer changes nothing
    server.page("POST", "/feeds/connection", {{"src","h"},{"haUrl","10.9.9.9"},{"haToken","*****"}}); CHECK(has(server.lastBody, "reach Home Assistant") && haUrl == ha.c_str() && haToken == "TOKEN-1");
    server.page("POST", "/feeds/connection", {{"src","h"},{"haUrl",ha},{"haToken","TOKEN-2"}}); CHECK(haToken == "TOKEN-2" && server.sent["Location"] == "/feeds/connection?src=h" && feedListHas(haOn, "sensor.hall_temperature"));
    // names ending in .local are looked up the way phones do it
    g_web["http://192.168.1.77:8123/api/"] = {200, "{\"message\":\"API running.\"}"}; g_web["http://192.168.1.77:8123/api/states"] = {200, "[]"}; MDNS.found = "192.168.1.77";
    CHECK(haLink("homeassistant.local", "TOKEN-3") == "" && MDNS.asked == "homeassistant" && haUrl == "http://homeassistant.local:8123" && haToken == "TOKEN-3"); MDNS.found = "0.0.0.0";
    server.page("POST", "/feeds/connection", {{"src","h"},{"haUrl",haUrl.s},{"haToken__clear","1"}}); CHECK(!haLinked && haToken == "" && has(page(S), ">Link</button>") && spotSrc() == -1);
    // switched off, everything typed is kept
    haUrl = ha.c_str(); haToken = "TOKEN-1"; haLinked = true; haList(); CHECK(feedPieces.size() == 1); press("ha", S.c_str()); CHECK(!useHa && feedPieces.empty() && haToken == "TOKEN-1" && haLinked); g_asked.clear(); tick(5000); CHECK(g_asked.empty());
    press("ha", S.c_str()); tick(100); CHECK(useHa && haConnected && feedPieces.size() == 1 && !has(page(S), "Access token")); press("ha", S.c_str());
    haUrl = haToken = ""; haLinked = false; haOn = "\n"; }

  // ---- the update page asks when it is opened, not more than every 20 seconds ----
  { g_web.clear(); g_asked.clear(); g_web[updateUrl.s] = {200, "{\"version\":\"9.9.0\",\"notes\":\"Stock market\\nand other changes\",\"bin\":\"https://example.org/r.bin\"}"}; g_millis += 21000;
    CHECK(has(page("/api/firmware"), "\"available\":\"9.9.0\",\"lines\":[\"Stock market\"],\"more\":true") && server.sent["Cache-Control"] == "no-store"); page("/api/firmware"); CHECK(g_asked.size() == 1);
    g_web[updateUrl.s] = {500, ""}; g_millis += 21000; CHECK(has(page("/api/firmware"), "\"error\":\"Could not check for updates\"") && g_asked.size() == 2);
    server.authOk = false; page("/api/firmware"); CHECK(server.lastCode != 200); server.authOk = true; updAvail = false; updLatest = ""; updErr = ""; g_web.clear(); }
  // ---- saved passwords: five asterisks and a clear box; the old addresses still lead somewhere ----
  { featFeed = true; mqHost = "broker"; mqPass = "SECRET-PW"; std::string b = page("/feeds/connection?src=m"); CHECK(has(b, "placeholder='*****'") && has(b, "name=mqPass__clear") && !has(b, "SECRET-PW"));
    server.page("POST", "/feeds/connection", {{"src","m"},{"mqPass","*****"}}); CHECK(mqPass == "SECRET-PW" && server.sent["Location"] == "/feeds/connection?src=m"); server.page("POST", "/feeds/connection", {{"src","m"},{"mqPass__clear","1"}}); CHECK(mqPass == "");
    featFeed = false; mqHost = ""; page("/feeds/group?g=sport"); CHECK(server.sent["Location"] == "/feeds/builtin"); page("/feeds/setup"); CHECK(server.sent["Location"] == "/settings/miniclock"); }
  tick(200); exitNote(); endInfo();
  std::cout << (fails == before ? "  passed\n" : "  FAILED\n");
}

// ---------------- 2.11.0: feeds join the Display order, Schedule has a button, Home says why the panel is dark,
// a bin can be undone. On a new board and on one with what 2.10.1 stored ----------------
void v211tests(bool upgraded) {
  std::cout << (upgraded ? "2.11.0 on a board upgraded from 2.10.1\n" : "2.11.0 on a new board\n");
  int before = fails;
  auto& n = prefIntOverride(); auto& t = prefStrOverride();
  t.clear(); n.clear(); prefRemoved().clear(); prefPut().clear(); prefPutInt().clear(); g_web.clear(); g_asked.clear();
  if (upgraded) {      // Weather has been on all along without a place in the order: nobody's order is changed for them
    n["setv"] = 29; n["bltOn"] = 1; n["fWx"] = 1; n["useHa"] = 1; n["haLinked"] = 1; t["wxPlace"] = "LEEDS"; t["order"] = "c45,a60"; t["haUrl"] = "http://192.168.1.50:8123"; t["haToken"] = "TOKEN-1"; t["haOn"] = "\nsensor.a\nsensor.b\n"; t["apass"] = "pauls-own-pass"; }
  loadSettings(); loadFeatures(); loadWaiting(); errWx = errNews = "";
  server.headers.clear(); server.authOk = true; apMode = false; displayPaused = false; darkOn = false; testActive = false; WiFi.connected = true; exitNote(); applyBrightness(true);
  auto page = [&](const std::string& p) { server.page("GET", p.c_str()); return server.lastBody; };
  auto press = [&](const char* k, const char* on) { server.page("POST", "/feeds/toggle", {{"k",k},{"back","/feeds/builtin"},{"on",on}}); return server.sent["Location"]; };
  if (upgraded) { CHECK(featWeather && wxPlace == "LEEDS" && haOn == "\nsensor.a\nsensor.b\n" && ordText() == "c45,a60" && adminPass == "pauls-own-pass"); CHECK(has(page("/feeds/builtin"), "Not in Display order"));
    press("b:0", "0"); CHECK(!has(page("/feeds/builtin"), "Not in Display order")); }
  // ---- 1: what is switched on shows ----
  ordParse("c45,a45");  featWeather = featNews = featFootball = featCountdown = featFeed = false; wxPlace = "LEEDS"; fbKey = "K"; prefPut().clear();
  press("b:2", "1"); CHECK(featFootball && ordText() == "c45,a45");                                    // football has its own button
  press("b:0", "1"); CHECK(featWeather && ordText() == "c45,a45,b45" && prefPut()["order"] == "c45,a45,b45" && !has(page("/feeds/builtin"), "Not in Display order") && has(page("/"), "Built-in feeds"));
  ordParse("c45,a45"); press("b:1", "1"); CHECK(featNews && ordText() == "c45,a45");                   // taken out on purpose: a second feed doesn't bring it back
  { std::string b = page("/feeds/builtin"); int k = 0; for (size_t q = 0; (q = b.find("Not in Display order", q)) != std::string::npos; q++) k++; CHECK(k == 2); }
  press("b:0", "0"); press("b:1", "0"); CHECK(ordText() == "c45,a45" && !has(page("/feeds/builtin"), "Not in Display order")); press("b:0", "1"); CHECK(ordText() == "c45,a45,b45");
  ordParse("c20,a20,c20,a20,c20,a20,c20,a20"); featWeather = featNews = false; press("b:0", "1"); CHECK(ordN == 8 && !orderHas('b') && has(page("/feeds/builtin"), "Not in Display order"));      // no room
  ordParse("c45,a45"); press("mintyserver", "1"); CHECK(featFeed && ordText() == "c45,a45,m45"); press("mintyserver", "0"); press("mintyserver", "1"); CHECK(ordText() == "c45,a45,m45"); press("mintyserver", "0");
  // ---- 3: Schedule ----
  { std::string b = page("/message"); CHECK(has(b, "id=sl>Schedule</button><button type=button class=send id=sb>Send now</button>") && has(b, "data-ask='Leave without sending?'") && has(b, "getElementById('sl').onclick=open") && !has(b, "edit=true")); }
  // ---- 4: Home says why the panel is dark ----
  { std::string b = page("/"); CHECK(!has(b, "id=hst") && has(b, "id=off hidden") && has(b, "||d.st!=''") && has(page("/api/playing"), "\"st\":\"\"}"));
    displayPaused = true; b = page("/"); CHECK(has(b, "The display is paused") && has(b, "action=/system><input type=hidden name=a value=resume>") && has(b, "||d.st!='paused'") && has(page("/api/playing"), "\"st\":\"paused\"}"));
    server.page("POST", "/system", {{"a","resume"}}); CHECK(!displayPaused && server.sent["Location"] == "/" && !has(page("/"), "id=hst"));
    time_t now = time(nullptr); struct tm lt; localtime_r(&now, &lt); int m = (lt.tm_hour * 60 + lt.tm_min) / 30 * 30; wakeSet = false;
    darkOn = true; darkFrom = m; darkTo = (m + 60) % 1440; b = page("/"); CHECK(has(b, ("Dark period until " + fmtHHMM(darkTo).s + "</b>").c_str()) && has(page("/api/playing"), "\"st\":\"dark\"}"));
    wakeScreen(); CHECK(!has(page("/"), "Dark period until")); wakeSet = false; darkOn = false; }          // a message lights the screen for a while
  // ---- 9: Undo ----
  { wmWaiting.clear(); auto add = [&](const char* x, uint32_t in) { addWaiting(x, 1, 1, 2, 600, (uint32_t)time(nullptr) + in); }; add("One", 600); add("Two", 1200); add("Three", 1800);
    uint32_t id = wmWaiting[1].id; CHECK(!has(page("/message/scheduled"), "class=undo"));
    auto bin = [&](uint32_t i) { server.page("POST", "/message/cancel", {{"id",std::to_string(i)}}); }; auto undoIt = [&] { server.page("POST", "/undo"); return server.sent["Location"]; };
    bin(id); CHECK(wmWaiting.size() == 2 && has(page("/message/scheduled"), "<b>Message removed</b>") && !has(page("/feeds"), "class=undo"));
    CHECK(undoIt() == "/message/scheduled" && wmWaiting.size() == 3 && wmWaiting[1].id == id && wmWaiting[1].text == "Two" && has(prefPut()["wmSched"], "Two") && !has(page("/message/scheduled"), "class=undo"));
    CHECK(undoIt() == "/" && wmWaiting.size() == 3);                                                    // once only
    bin(id); tick(10100); CHECK(!has(page("/message/scheduled"), "class=undo")); tick(60000); CHECK(!undo.kind && undoIt() == "/" && wmWaiting.size() == 2);      // too late
    bin(wmWaiting[0].id); add("a", 60000); add("b", 60000); add("c", 60000); add("d", 60000); CHECK(wmWaiting.size() == 5); undoIt(); CHECK(wmWaiting.size() == 5);      // five others by now
    bin(12345); CHECK(!undo.kind); wmWaiting.clear(); saveWaiting(); }
  { const std::string S = "/feeds/source?src=h", T = "/feeds/readings?src=h&g=temperature", ha = "http://192.168.1.50:8123"; std::string all = "[";
    for (auto x : {std::pair<const char*, const char*>{"sensor.a", "Attic"}, {"sensor.b", "Bath"}, {"sensor.c", "Cellar"}}) all += (all.size() > 1 ? "," : "") + haState(x.first, "20", std::string("\"friendly_name\":\"") + x.second + "\",\"device_class\":\"temperature\",\"unit_of_measurement\":\"C\"");
    g_web[ha + "/api/states"] = {200, all + "]"}; useHa = haLinked = true; haUrl = ha; haToken = "TOKEN-1"; haGone = haKindsGone = feedGroupsOff = "\n"; haOn = "\nsensor.a\nsensor.b\n"; haList(); CHECK(feedShownCount() == 2 && haCount[HK_TEMP] == 3);
    auto bin = [&](const char* k, const std::string& back) { server.page("POST", "/feeds/remove", {{"k",k},{"back",back}}); CHECK(server.sent["Location"] == back); };
    bin("g:h:temperature", S); CHECK(feedShownCount() == 0 && haOn == "\n" && has(page(S), "<b>Temperatures removed</b>")); server.page("POST", "/undo");
    CHECK(server.sent["Location"] == S && haKindsGone == "\n" && feedShownCount() == 2 && haCount[HK_TEMP] == 3 && feedListHas(haOn, "sensor.a") && feedListHas(haOn, "sensor.b") && !feedListHas(haOn, "sensor.c") && has(prefPut()["haOn"], "sensor.a") && prefPut()["haGGone"] == "\n" && has(page(S), "2 of 3 shown"));
    page(T); bin("i:h:sensor.b", T); CHECK(haCount[HK_TEMP] == 2 && !feedListHas(haOn, "sensor.b") && has(page(T), "<b>Bath removed</b>") && !has(page(T), "<b>Bath</b>")); server.page("POST", "/undo");
    CHECK(server.sent["Location"] == T && haGone == "\n" && feedListHas(haOn, "sensor.b") && haCount[HK_TEMP] == 3 && has(page(T), "<b>Bath</b>"));
    page(T); bin("i:h:sensor.c", T); server.page("POST", "/undo"); CHECK(!feedListHas(haOn, "sensor.c") && haCount[HK_TEMP] == 3 && has(page(T), "<b>Cellar</b>"));      // it was off, so it comes back off
    ordParse("c45,a45"); CHECK(has(page("/feeds"), "2 of 3 on &middot; Not in Display order")); ordParse("c45,h45"); CHECK(!has(page("/feeds"), "Not in Display order"));
    server.authOk = false; server.headers.clear(); server.page("POST", "/undo"); CHECK(server.lastCode == 401); server.authOk = true; }
  useHa = haLinked = false; haForget(); haOn = "\n"; featWeather = featFootball = false; fbKey = ""; ordParse("c45,a45"); t.clear(); n.clear(); g_web.clear();
  std::cout << (fails == before ? "  passed\n" : "  FAILED\n");
}
// ---------------- 2.10.1: the page says how an ON/OFF button should stand, so a press that arrives twice changes
// nothing. On a new board and on one with what 2.10.0 stored ----------------
void v2101tests(bool upgraded) {
  std::cout << (upgraded ? "2.10.1 on a board upgraded from 2.10.0\n" : "2.10.1 on a new board\n");
  int before = fails;
  auto& n = prefIntOverride(); auto& t = prefStrOverride();
  t.clear(); n.clear(); prefRemoved().clear(); prefPut().clear(); prefPutInt().clear(); g_web.clear(); g_asked.clear();
  if (upgraded) {
    n["setv"] = 29; n["bltOn"] = 1; n["fWx"] = 1; n["fFeed"] = 1; n["useHa"] = 1; n["haLinked"] = 1; n["cLarge"] = 1; n["aClock"] = 0; n["splOn"] = 0;
    t["haUrl"] = "http://192.168.1.50:8123"; t["haToken"] = "TOKEN-1"; t["haOn"] = "\nsensor.hall\n"; t["fdGOff"] = "\nm:fiat\n"; t["wxPlace"] = "LEEDS"; t["fbKey"] = "FB-KEY"; n["fFoot"] = 1; t["fbTeams"] = "LIV"; t["fbComps"] = "PL,CL"; n["fbOnly"] = 1; n["fbGoals"] = 0; t["mqHost"] = "192.168.1.103"; t["apass"] = "pauls-own-pass";
  }
  loadSettings(); loadFeatures(); loadWaiting();
  server.headers.clear(); server.authOk = true; apMode = false; WiFi.connected = true; feedClear();
  if (upgraded) CHECK(featWeather && featFeed && useHa && haLinked && haToken == "TOKEN-1" && haOn == "\nsensor.hall\n" && feedGroupsOff == "\nm:fiat\n" && wxPlace == "LEEDS" && fbKey == "FB-KEY" && footReady() && !footOn() && prefRemoved().count("fbTeams") && prefRemoved().count("fbComps") && prefRemoved().count("fbOnly") && prefRemoved().count("fbGoals") && !alwaysClock && prefRemoved().count("splOn") && clockLarge && adminPass == "pauls-own-pass");
  auto press = [&](const char* url, const char* k, const char* back, const char* on) {
    if (on) server.page("POST", url, {{"k",k},{"back",back},{"on",on}}); else server.page("POST", url, {{"k",k},{"back",back}});
    return server.sent["Location"]; };
  wxPlace = "LEEDS"; featFeed = true; useHa = true; haLinked = true; haUrl = "http://192.168.1.50:8123"; haToken = "TOKEN-1"; haOn = "\nsensor.hall\n"; feedGroupsOff = feedItemsOff = "\n";
  auto each = [&](const char* url, const char* k, std::function<bool()> now) {
    for (const char* on : {"1", "1", "0", "0", "1", "0", "1"}) { press(url, k, "/feeds", on); if (now() != (*on == '1')) std::cout << "  " << k << " " << on << "\n"; CHECK(now() == (*on == '1')); }
    press(url, k, "/feeds", nullptr); CHECK(!now()); press(url, k, "/feeds", nullptr); CHECK(now());      // a page from before 2.10.1 only says "change"
  };
  each("/feeds/toggle", "b:0", [] { return featWeather; });
  each("/feeds/toggle", "mintyserver", [] { return featFeed; });
  each("/feeds/toggle", "g:m:lexus", [] { return !feedListHas(feedGroupsOff, "m:lexus"); });
  each("/feeds/toggle", "i:m:lexus.odometer", [] { return !feedListHas(feedItemsOff, "m:lexus.odometer"); });
  each("/settings/miniclock", "clock", [] { return alwaysClock; });
  { HaItem it; it.id = "sensor.hall"; it.full = "Hall"; it.text = "20"; it.kind = 0; haPut(it, 0); String g = String("g:h:") + HA_KIND[0][0];
    each("/feeds/toggle", g.c_str(), [&] { return !feedListHas(feedGroupsOff, g.substring(2)); });
    press("/feeds/toggle", "i:h:sensor.hall", "/feeds", "0"); CHECK(haOn == "\n"); press("/feeds/toggle", "i:h:sensor.hall", "/feeds", "0"); CHECK(haOn == "\n");
    CHECK(press("/feeds/toggle", g.c_str(), "/feeds", "1").rfind("/feeds/readings?src=h&g=", 0) == 0 && press("/feeds/toggle", g.c_str(), "/feeds", "0") == "/feeds"); }      // nothing chosen: its own page opens
  each("/feeds/toggle", "ha", [] { return useHa; });
  CHECK(press("/feeds/toggle", "ha", "/feeds", "1") == "/feeds/source?src=h");
  CHECK(press("/settings/miniclock", "clock", "", "1") == "/settings/miniclock");
  // ---- the name beside the mini clock: LEXUS BATTERY was shown as LEXU ----
  CHECK(fitName("LEXUS BATTERY", "LEXU", 13) == "LEXUS BATTERY" && fitName("LEXUS ODOMETER", "LEXU", 11) == "LEXUS ODOME" && fitName("LEXUS BATTERY", "LEXU", 8) == "LEXUS");
  CHECK(fitName("LEXUS BATTERY", "LEX", 4) == "LEX" && fitName("POWERWALL", "POWE", 6) == "POWERW" && fitName("LEXUS", "LEXU", 0) == "" && fitName("LEXUS", "LEXU", -3) == "");
  // ---- the stock market feed is gone, with what 2.10.0 stored for it ----
  { auto& n = prefIntOverride(); auto& t = prefStrOverride(); auto n0 = n; auto t0 = t;
    n["bltOn"] = 1; n["fStock"] = 1; n["fWx"] = 1; t["stIdx"] = "^FTSE,^DJI"; t["stShr"] = "VOD.L"; t["fbKey"] = "FB-KEY"; prefRemoved().clear(); prefPutInt().clear(); prefPut().clear(); loadFeatures();
    for (auto k : {"fStock", "stIdx", "stShr"}) CHECK(prefRemoved().count(k));
    CHECK(featWeather && fbKey == "FB-KEY"); saveFeatures(); CHECK(!prefPutInt().count("fStock") && !prefPut().count("stIdx") && !prefPut().count("stShr"));
    server.page("GET", "/feeds/builtin"); std::string b = server.lastBody; CHECK(!has(b, "Stock market") && has(b, "Football") && has(b, "Countdown") && has(b, "b:3") && !has(b, "b:5"));
    server.page("GET", "/feeds/set", {{"f","2"}}); CHECK(has(server.lastBody, "name=fbKey")); server.page("GET", "/feeds/set", {{"f","3"}}); CHECK(has(server.lastBody, "name=cdDate"));
    server.page("GET", "/feeds/set", {{"f","5"}}); CHECK(server.sent["Location"] == "/feeds/builtin");
    for (const char* p : {"/", "/diag", "/diag/report", "/feeds"}) { server.page("GET", p); CHECK(!has(server.lastBody, "Stock market")); }
    n = n0; t = t0; loadFeatures(); }
  // ---- football: the button on Home, and what the panel does ----
  { featFootball = false; fbKey = "FB-KEY"; fbOn = false; errFoot = "";  featWeather = featNews = featCountdown = featFeed = useHa = false; exitNote(); endInfo(); testActive = false; stopAnimation(); stopPlaying(); matches.clear(); goals.clear(); bool clk = alwaysClock; alwaysClock = true;
    auto home = [&] { server.page("GET", "/"); return server.lastBody; }; auto foot = [&](const char* on) { server.page("POST", "/football", {{"on",on}}); };
    CHECK(!has(home(), "football scores")); foot("1"); CHECK(!fbOn);                                           // not switched on in Built-in feeds
    server.page("GET", "/feeds/builtin"); CHECK(has(server.lastBody, "No button on Home"));
    press("/feeds/toggle", "b:2", "/feeds/builtin", "1"); server.page("GET", "/feeds/builtin"); CHECK(featFootball && !has(server.lastBody, "No button on Home") && has(server.lastBody, "Button on Home"));
    CHECK(has(home(), "<button class=fb>Show football scores") && !has(home(), "Stop football")); server.page("GET", "/api/playing"); CHECK(has(server.lastBody, "\"fb\":\"off\""));
    prefPutInt().clear(); foot("1"); foot("1"); CHECK(fbOn && prefPutInt()["fbOn"] == 1 && has(home(), "<button class=alt>Stop football scores") && !footShow); tick(1000); CHECK(!footShow);       // no match on: the board carries on
    uint32_t now = time(nullptr); const char* T[][2] = {{"ARS","BOU"},{"BHA","EVE"},{"CHE","AVL"},{"LIV","NEW"},{"SUN","NOT"}};
    for (int i = 0; i < 5; i++) { Match m; m.id = i + 1; m.ko = now - 3000 + i; m.state = i == 1 ? 'h' : 'l'; strcpy(m.h, T[i][0]); strcpy(m.a, T[i][1]); m.hs = i; matches.push_back(m); }
    fbAt = now; fbNext = now + 90000; tick(1000); CHECK(footShow && showingText() == "football" && infoPage < 0);
    auto shot = [&] { std::vector<int> v; for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) if (!(y < 8 && x > W - 46)) v.push_back((dma->R[y][x] ? 1 : 0) + (dma->G[y][x] ? 2 : 0)); return v; };
    auto rows = [&](int y0, int y1) { int k = 0; for (int y = y0; y < y1; y++) for (int x = 0; x < 80; x++) k += dma->R[y][x] || dma->G[y][x]; return k; };
    footStart = millis(); footDraw = 0; tick(600); auto one = shot(); CHECK(rows(0, 9) && rows(11, 20) && rows(22, 31));
    { int red = 0, notRed = 0; for (int y = 22; y < 31; y++) for (int x = 0; x < 17; x++) if (dma->R[y][x] || dma->G[y][x]) (dma->R[y][x] && !dma->G[y][x] ? red : notRed)++; CHECK(red > 10 && !notRed); }       // the teams are red
    { int k = 0; for (int y = 0; y < 5; y++) for (int x = W - 30; x < W; x++) k += dma->R[y][x] > 0; CHECK(k > 5); }                // the mini clock
    tick(10000); auto two = shot(); CHECK(two != one && rows(0, 9) && rows(11, 20) && !rows(22, 31)); tick(10000); CHECK(shot() == one);
    CHECK(!ordNow || ordNow == 'c'); CHECK(!infoAvailable(IP_NEWS) && footShow);
    // goals: half a minute each, one after another, then the scores
    goals.push_back({false, matches[0], true}); goals.push_back({true, matches[1], false}); tick(100); CHECK(goalOn && showingText() == "goal" && goals.size() == 2); tick(29000); CHECK(goals.size() == 2); tick(1500); CHECK(goalOn && goals.size() == 1); tick(30500); CHECK(!goalOn && goals.empty() && footShow && showingText() == "football" && shot() != two);
    // a message is not interrupted and ends a goal; the scores come back after it
    goals.push_back({false, matches[0], true}); tick(100); CHECK(goalOn); noteText("HELLO"); tick(100); CHECK(noteMode && boardText() == "HELLO"); tick(1000); exitNote(); tick(600); CHECK(!goalOn && goals.empty() && footShow);
    // the last match ends: the results for half an hour, then the board as usual
    for (auto& m : matches) { m.state = 'f'; m.ended = time(nullptr); } tick(1000); CHECK(footShow); for (auto& m : matches) m.ended = time(nullptr) - 1801; tick(1000); CHECK(!footShow && showingText() == "clock");
    for (auto& m : matches) m.state = 'l'; fbAt = time(nullptr); tick(1000); CHECK(footShow); foot("0"); CHECK(!fbOn && !footShow && showingText() == "clock" && prefPutInt()["fbOn"] == 0);
    foot("1"); CHECK(footShow); press("/feeds/toggle", "b:2", "/feeds", "0"); CHECK(!footShow && !has(home(), "football scores")); featFootball = true;
    foot("0"); featFootball = false; fbKey = ""; matches.clear(); fbAt = fbNext = 0; alwaysClock = clk; }
  // ---- the news has no counter ----
  { bool clk = alwaysClock; alwaysClock = false; headlines.clear(); for (int i = 0; i < 8; i++) headlines.push_back("HEADLINE"); infoPage = IP_NEWS; infoStart = infoBegan = millis(); drawInfo();
    int word = 0, rest = 0; for (int y = 0; y < 10; y++) for (int x = 0; x < W; x++) if (canvas.getBuffer()[y * W + x]) (x < 24 ? word : rest)++;
    CHECK(word > 0 && rest == 0); endInfo(); headlines.clear(); alwaysClock = clk; }
  // ---- Spotify is never among the readings, playing or not: only its button shows it ----
  { feedClear(); featFeed = true; mqHost = "broker"; feedGroupsOff = feedItemsOff = "\n"; feedServer = 1; feedOnly = 0;
    auto put = [&](const char* id, const char* js) { feedUpdate(String(id), (const uint8_t*)js, strlen(js)); };
    put("spotify.playing", "{\"label\":\"PLAYING\",\"text\":\"PLAYING\",\"value\":1,\"order\":1}"); put("spotify.track", "{\"label\":\"TRACK\",\"text\":\"BLUE MONDAY\",\"order\":2}");
    CHECK(feedPieces.empty() && !infoAvailable(IP_FEED) && spotAvailable() && spot[0].track == "BLUE MONDAY");
    put("lexus.battery", "{\"label\":\"LEXUS BATTERY\",\"text\":\"96%\",\"value\":96,\"order\":1}"); feedItemsOff = "\n"; CHECK(feedShownCount() == 1 && feedDrawCount() == 1);
    server.page("GET", "/feeds/source", {{"src","m"}}); CHECK(has(server.lastBody, "Lexus") && has(server.lastBody, "<b>Spotify Now Playing</b><span class=''>Button on Home") && !has(server.lastBody, "g=spotify"));
    server.page("POST", "/feeds/toggle", {{"k","s:m"},{"back","/feeds"},{"on","0"}}); server.page("POST", "/feeds/toggle", {{"k","s:m"},{"back","/feeds"},{"on","0"}}); CHECK(!spotM && !spotAvailable() && prefPutInt()["spotM"] == 0);
    server.page("GET", "/"); CHECK(!has(server.lastBody, "Spotify &ldquo;Now Playing&rdquo;")); server.page("POST", "/feeds/toggle", {{"k","s:m"},{"back","/feeds"},{"on","1"}}); CHECK(spotM && spotAvailable());
    { auto& n = prefIntOverride(); auto n0 = n; n.erase("spotM"); n.erase("spotH"); n["haLinked"] = 1; loadFeatures(); CHECK(spotM && spotH); n["haLinked"] = 0; loadFeatures(); CHECK(spotM && !spotH); n = n0; loadFeatures(); featFeed = true; mqHost = "broker"; feedItemsOff = "\n"; }
    server.page("GET", "/"); CHECK(has(server.lastBody, "Show Spotify &ldquo;Now Playing&rdquo;")); server.page("POST", "/playing", {{"a","show"}}); CHECK(playMode); server.page("GET", "/"); CHECK(has(server.lastBody, "Stop Spotify &ldquo;Now Playing&rdquo;"));
    server.page("POST", "/playing", {{"a","stop"}}); CHECK(!playMode); feedServer = -1; mqHost = ""; }
  haForget(); feedClear();
  std::cout << (fails == before ? "  passed\n" : "  FAILED\n");
}

// ---------------- 2.12.0: larger Display order controls, plain errors, one kind of Save, icons of their own ----------------
void v212tests(bool upgraded) {
  std::cout << (upgraded ? "2.12.0 on a board upgraded from 2.11.0\n" : "2.12.0 on a new board\n");
  int before = fails;
  auto& n = prefIntOverride(); auto& t = prefStrOverride();
  t.clear(); n.clear(); prefRemoved().clear(); prefPut().clear(); prefPutInt().clear(); g_web.clear(); g_asked.clear();
  if (upgraded) { n["setv"] = 29; n["bltOn"] = 1; n["fWx"] = 1; n["useHa"] = 1; n["haLinked"] = 1; t["wxPlace"] = "LEEDS"; t["order"] = "c45,a60,b30,c20,a20,b45"; t["haUrl"] = "http://192.168.1.50:8123"; t["haToken"] = "TOKEN-1"; t["haOn"] = "\nsensor.a\nsensor.b\n"; t["apass"] = "pauls-own-pass"; }
  loadSettings(); loadFeatures(); loadWaiting();
  server.headers.clear(); server.authOk = true; apMode = false; displayPaused = false; darkOn = false; testActive = false; WiFi.connected = true; exitNote();
  auto page = [&](const std::string& p) { server.page("GET", p.c_str()); return server.lastBody; };
  if (upgraded) CHECK(featWeather && ordText() == "c45,a60,b30,c20,a20,b45" && haOn == "\nsensor.a\nsensor.b\n" && adminPass == "pauls-own-pass");
  CHECK(has(page("/display/order"), "c.toggle('roomy',n<=5)"));
  // ---- plain errors: no numbers on the page ----
  featNews = true; newsUrl = "https://feeds.bbci.co.uk/news/rss.xml"; headlines.clear();
  auto shows = [&](const char* e, const char* w) { errNews = e; std::string b = page("/feeds/builtin"); return has(b, w) && !has(b, "HTTP") && !has(b, "(-"); };
  CHECK(shows("no connection (-1)", ">No connection<") && shows("HTTP 502", ">Not working at the moment<") && shows("unexpected reply", ">Not working at the moment<") && shows("key refused (HTTP 401)", ">Key refused<") && shows("no headlines found", ">No headlines found<")); errNews = "";
  // ---- an update that is waiting is amber, up to date is green ----
  updAvail = true; updLatest = "99.0.0"; otaPending = false; CHECK(has(page("/"), "<div class='banner uup'><a href=/updates><b>Version 99.0.0 is available")); updAvail = false; updLatest = ""; CHECK(!has(page("/"), "uup"));
  CHECK(has(page("/updates"), "'uup','Firmware version '") && has(server.lastBody, "'uok','Your board is running the latest firmware version'") && has(sourceFile("family.css"), ".banner.uup{background:#ffb300"));
  // ---- Display a message: its name, and an i after Vestaboard that explains the two choices ----
  CHECK(has(page("/"), "Display a message</b>") && has(page("/message"), "<div class=title>Display a message</div>") && server.lastBody.find("> DMD</label>") < server.lastBody.find("> Vestaboard</label><button type=button class=ibtn id=hi"));
  CHECK(has(server.lastBody, "of up to 255 characters in the colour you choose") && has(server.lastBody, "shows a message on a virtual flip-flap board, up to 3 rows of 15 characters") && ROWS == 3 && COLS == 15 && WM_MAX_TEXT == 255);
  // ---- one kind of Save, and empty boxes for a new password ----
  for (const char* p : {"/display/clock", "/display/order", "/feeds/set?f=1"}) { std::string b = page(p); CHECK(!has(b, "savebar") && has(b, "<button class='send sv'>Save</button>")); }
  CHECK(!has(page("/settings/password"), "*****"));
  // ---- OFF on a group with nothing chosen says what to do ----
  useHa = true; haUrl = "http://192.168.1.50:8123"; haToken = "TOKEN-1"; haLinked = true; haOn = "\n"; haError = ""; haListed = true; haCount[0] = 3;
  server.page("POST", "/feeds/toggle", {{"k","g:h:temperature"},{"back","/feeds/source?src=h"},{"on","1"}}); CHECK(server.sent["Location"] == "/feeds/readings?src=h&g=temperature&pick=1");
  server.page("GET", "/feeds/readings", {{"src","h"},{"g","temperature"},{"pick","1"}}); haError = ""; server.page("GET", "/feeds/readings", {{"src","h"},{"g","temperature"},{"pick","1"}}); CHECK(has(server.lastBody, "Choose at least one reading") || haError.length());
  haForget();
  // ---- no icon stands for two things on one page ----
  for (const char* p : {"/settings", "/wifi", "/feeds"}) { std::string b = page(p); std::vector<std::string> seen; size_t q = 0; int same = 0;
    while ((q = b.find("<svg", q)) != std::string::npos) { size_t e = b.find("</svg>", q); std::string s = b.substr(q, e - q); if (std::find(seen.begin(), seen.end(), s) != seen.end()) same++; seen.push_back(s); q = e; }
    CHECK(!same && seen.size() >= 6); }
  featNews = featWeather = useHa = false; t.clear(); n.clear(); loadSettings(); loadFeatures();
  std::cout << (fails == before ? "  passed\n" : "  FAILED\n");
}

// 2.13.0: the rest of the usability review: an exact time, the weather's place by name, lists that keep still,
// a page for the board password and choices kept without a Save (the buttons themselves are tried in a browser)
void v213tests(bool upgraded) {
  std::cout << (upgraded ? "2.13.0 on a board upgraded from 2.12.0\n" : "2.13.0 on a new board\n");
  int before = fails;
  auto& n = prefIntOverride(); auto& t = prefStrOverride();
  t.clear(); n.clear(); prefRemoved().clear(); prefPut().clear(); prefPutInt().clear(); g_web.clear(); g_asked.clear();
  if (upgraded) { n["setv"] = 29; n["bltOn"] = 1; n["fWx"] = 1; n["useHa"] = 1; n["haLinked"] = 1; t["wxPlace"] = "LEEDS"; t["order"] = "c45,a60,b30,c20,a20,b45"; t["haUrl"] = "http://192.168.1.50:8123"; t["haToken"] = "TOKEN-1"; t["haOn"] = "\nsensor.a\nsensor.b\n"; t["apass"] = "pauls-own-pass"; t["tz"] = "Europe/Paris"; }
  loadSettings(); loadFeatures(); loadWaiting();
  server.headers.clear(); server.authOk = true; apMode = false; displayPaused = false; darkOn = false; testActive = false; WiFi.connected = true; restartPending = false; exitNote();
  auto page = [&](const std::string& p) { server.page("GET", p.c_str()); return server.lastBody; };
  if (upgraded) CHECK(featWeather && wxPlace == "LEEDS" && ordText() == "c45,a60,b30,c20,a20,b45" && haOn == "\nsensor.a\nsensor.b\n" && adminPass == "pauls-own-pass" && tzName == "Europe/Paris");
  // ---- a message for an exact time (the recent messages of 2.13.0 are gone, and what was kept of them) ----
  auto send = [&](const char* text, std::map<std::string, std::string> more) { std::map<std::string, std::string> a = {{"text",text},{"as","dmd"},{"font","classic"},{"size","small"},{"colour","green"},{"hold_n","5"},{"hold_unit","minutes"},{"when","now"}};
    for (auto& m : more) a[m.first] = m.second; server.page("POST", "/message", a); };
  t["wmRecent"] = "[{\"t\":\"Private\"}]"; prefRemoved().clear(); loadFeatures(); CHECK(prefRemoved().count("wmRecent")); t.erase("wmRecent");
  send("Dinner", {}); CHECK(!has(page("/message"), "Recent") && !has(server.lastBody, "Dinner") && has(server.lastBody, "<div class=title>Display a message</div>") && !server.routes.count("POST /message/forget") && !prefPut().count("wmRecent"));
  exitNote();
  // ---- a message for an exact time ----
  { wmWaiting.clear(); time_t now = time(nullptr); struct tm a, b; localtime_r(&now, &a);
    send("Tomorrow", {{"when","at"},{"at_t","18:30"},{"at_day","1"}}); CHECK(wmWaiting.size() == 1); time_t at = wmWaiting[0].at, day = at - 86400; localtime_r(&at, &b); CHECK(b.tm_hour == 18 && b.tm_min == 30); localtime_r(&day, &b); CHECK(b.tm_yday == a.tm_yday);
    server.page("GET", "/message", {{"edit",std::to_string(wmWaiting[0].id)}}); CHECK(has(server.lastBody, "value=\"18:30\"") || has(server.lastBody, "value=18:30") || has(server.lastBody, "value='18:30'")); CHECK(has(server.lastBody, "value=1 selected>Tomorrow") && has(server.lastBody, "value=at selected"));
    wmWaiting.clear(); time_t gone = now - 120; localtime_r(&gone, &b); char hm[8]; strftime(hm, sizeof(hm), "%H:%M", &b);
    send("Passed", {{"when","at"},{"at_t",hm},{"at_day","0"}}); CHECK(wmWaiting.size() == 1 && (long)wmWaiting[0].at - (long)now > 23 * 3600 - 300);      // passed today: tomorrow, never at once
    wmWaiting.clear(); send("No time", {{"when","at"},{"at_t","nonsense"},{"in_n","15"}}); CHECK(wmWaiting.size() == 1 && (long)wmWaiting[0].at - (long)now >= 890 && (long)wmWaiting[0].at - (long)now < 1000);
    wmWaiting.clear(); saveWaiting(); }
  // ---- the weather's place ----
  { const std::string G = "https://geocoding-api.open-meteo.com/v1/search?count=5&language=en&format=json&name="; std::vector<Place> p;
    g_web[G + urlEncode("Newport, GB").s] = {200, "{\"results\":[{\"name\":\"Newport\",\"latitude\":51.58774,\"longitude\":-2.99835,\"country\":\"United Kingdom\",\"admin1\":\"Wales\",\"admin2\":\"Newport\"},{\"name\":\"Stratford-upon-Avon\",\"latitude\":52.19,\"longitude\":-1.7,\"country\":\"United Kingdom\",\"admin1\":\"England\"}]}"};
    CHECK(findPlaces("Newport, UK", p) == 200 && p.size() == 2 && p[0].about == "Wales, United Kingdom" && p[0].lat == "51.5877" && p[0].lon == "-2.9983");
    server.page("GET", "/feeds/set", {{"f","0"},{"town","Newport, UK"}}); CHECK(has(server.lastBody, "<b>Newport</b><span>Wales, United Kingdom</span>") && has(server.lastBody, "name=wxPlace value=\"STRATFORD\""));
    server.page("POST", "/feeds/set", {{"f","0"},{"wxPlace","NEWPORT"},{"wxLat","51.5877"},{"wxLon","-2.9983"}}); CHECK(wxPlace == "NEWPORT" && wxLat == "51.5877" && wxLon == "-2.9983" && server.sent["Location"] == "/feeds/set?f=0");
    g_web[G + "Zzzz"] = {200, "{\"generationtime_ms\":0.5}"}; server.page("GET", "/feeds/set", {{"f","0"},{"town","Zzzz"}}); CHECK(has(server.lastBody, "Nothing found. Check the spelling."));
    server.page("GET", "/feeds/set", {{"f","0"},{"town","<b>"}}); CHECK(has(server.lastBody, "No connection") && !has(server.lastBody, "value=\"<b>"));
    g_web["https://api.postcodes.io/outcodes/RG9"] = {200, "{\"result\":{\"latitude\":51.5,\"longitude\":-0.9,\"admin_district\":[\"South Oxfordshire\"]}}"}; CHECK(findPlaces("rg9", p) == 200 && p.size() == 1 && p[0].name == "South Oxfordshire" && p[0].about == "RG9" && p[0].lat == "51.5000");
    g_web["https://api.postcodes.io/postcodes/RG91AA"] = {200, "{\"result\":{\"latitude\":51.5,\"longitude\":-0.9,\"admin_district\":\"South Oxfordshire\"}}"}; CHECK(findPlaces("RG9 1AA", p) == 200 && p.size() == 1 && p[0].about == "RG91AA"); }
  for (auto x : {std::pair<const char*, const char*>{"Leeds", "LEEDS"}, {"Z\xC3\xBCrich", "ZURICH"}, {"Stratford-upon-Avon", "STRATFORD"}, {"Newcastle upon Tyne", "NEWCASTLE"}, {"Llanfairpwllgwyngyll", "LLANFAIRPWLL"}, {"South Oxfordshire", "SOUTH"}}) CHECK(panelPlace(x.first) == x.second);
  // ---- lists: what is on first, and nothing moves while buttons are pressed ----
  { const std::string T = "/feeds/readings?src=h&g=temperature", ha = "http://192.168.1.50:8123"; std::string all = "[";
    for (int i = 0; i < 14; i++) { char id[24], nm[8]; snprintf(id, sizeof(id), "sensor.t%02d", i); snprintf(nm, sizeof(nm), "T%02d", i); all += (i ? "," : "") + haState(id, "20", std::string("\"friendly_name\":\"") + nm + "\",\"device_class\":\"temperature\",\"unit_of_measurement\":\"C\""); }
    g_web[ha + "/api/states"] = {200, all + "]"}; useHa = haLinked = true; haUrl = ha; haToken = "TOKEN-1"; haGone = haKindsGone = feedGroupsOff = "\n"; haOn = "\nsensor.t12\n"; haList();
    auto names = [&](std::map<std::string, std::string> a) { a["src"] = "h"; a["g"] = "temperature"; server.page("GET", "/feeds/readings", a); std::vector<std::string> v; size_t q = 0; const std::string& b = server.lastBody; while ((q = b.find("<b>T", q)) != std::string::npos) { v.push_back(b.substr(q + 3, 3)); q += 4; } return v; };
    auto one = names({}); CHECK(one.size() > 1 && one[0] == "T12" && one[1] == "T00" && has(server.lastBody, "Page 1 of ") && has(server.lastBody, ">Previous</span>") && has(server.lastBody, ">Next</a>"));
    auto two = names({{"p","1"}}); std::string last = two.back(); std::transform(last.begin(), last.end(), last.begin(), ::tolower);
    server.page("POST", "/feeds/toggle", {{"k","i:h:sensor." + last},{"back",T + "&keep=1&p=1"},{"on","1"}}); CHECK(feedListHas(haOn, ("sensor." + last).c_str()));
    CHECK(names({{"keep","1"},{"p","1"}}) == two && names({{"keep","1"}}) == one);                          // nothing moved
    auto again = names({}); CHECK((again[0] == two.back() || again[1] == two.back()) && again[2] == "T00"); }      // opened again: what is on is first
  haForget(); haOn = "\n"; useHa = haLinked = false;
  // ---- Mintyserver's groups: seven on one page ----
  { featFeed = true; mqHost = "broker"; mqttReconnect = true; tick(200); feedActive = "mintyserver/feed/turbodmd"; feedClear();
    auto rows = [&](const std::string& p) { const std::string b = page(p); int c = 0; size_t q = 0; while ((q = b.find("/feeds/readings?src=m&", q)) != std::string::npos) { c++; q += 5; } return c; };
    for (int i = 0; i < 8; i++) { if (i == 7) CHECK(rows("/feeds/source?src=m") == 7 && !has(server.lastBody, "class=pager") && has(server.lastBody, "class='stack tight'"));
      mqtt.inject("mintyserver/feed/turbodmd/g" + std::to_string(i) + ".a", "{\"label\":\"G\",\"text\":\"1\",\"order\":" + std::to_string(i) + "}"); }
    CHECK(rows("/feeds/source?src=m") == 6 && has(server.lastBody, "class=pager")); server.page("GET", "/feeds/source", {{"src","m"},{"p","1"}}); CHECK(has(server.lastBody, "Page 2 of 2"));
    feedClear(); featFeed = false; mqHost = ""; saveFeatures(); }
  // ---- the board password, Wi-Fi settings and the time zone ----
  CHECK(has(page("/settings/password"), ">Change board password</button>") && has(server.lastBody, ">Sign out</button>"));
  page("/wifi/password"); CHECK(server.sent["Location"] == "/settings/password"); page("/wifi/timezone"); CHECK(server.sent["Location"] == "/display/clock");
  { std::string was = adminPass.s; server.page("POST", "/settings/password", {{"p1","brand-new-1"},{"p2","brand-new-2"}}); CHECK(adminPass == was && has(server.lastBody, "NOT changed: the two board passwords") && !restartPending); }
  CHECK(!has(page("/wifi"), "assword") && has(page("/display/clock"), "name=tz"));
  server.page("POST", "/display/clock", {{"tz","America/New_York"}}); CHECK(tzName == "America/New_York" && has(page("/settings"), "New York")); server.page("POST", "/display/clock", {{"tz","Mars/Olympus"}}); CHECK(tzName == "America/New_York");
  tzName = "Europe/London"; saveFeatures();
  // ---- one choice leaves the others alone ----
  { int b0 = brightness; server.page("POST", "/display", {{"bright","40"}}); server.page("POST", "/display", {{"k","dark"},{"on","1"}}); server.page("POST", "/display", {{"dark_from","21:00"}}); server.page("POST", "/display", {{"dark_to","05:30"}}); server.page("POST", "/display", {{"bright","50"}});
    CHECK(brightnessPct() == 50 && darkOn && darkFrom == 1260 && darkTo == 330); server.page("POST", "/display", {{"k","dark"},{"on","0"}}); CHECK(!darkOn && darkFrom == 1260); brightness = b0; darkFrom = 0; darkTo = 480; saveSettings(); }
  t.clear(); n.clear(); g_web.clear(); loadSettings(); loadFeatures(); applyBrightness(true); exitNote();
  std::cout << (fails == before ? "  passed\n" : "  FAILED\n");
}

// 2.15.0: Save on every page that has choices (its colours are tried in a browser), the page staying where it is after
// Save, "by MintySoft" on the splash screen and an i for the mini clock
void v215tests(bool upgraded) {
  std::cout << (upgraded ? "2.15.0 on a board upgraded from 2.14.0\n" : "2.15.0 on a new board\n");
  int before = fails;
  auto& n = prefIntOverride(); auto& t = prefStrOverride();
  t.clear(); n.clear(); prefRemoved().clear(); prefPut().clear(); prefPutInt().clear(); g_web.clear();
  if (upgraded) { n["setv"] = 29; n["bltOn"] = 1; n["fWx"] = 1; n["splSecs"] = 4; t["wxPlace"] = "LEEDS"; t["order"] = "c45,a60,b30"; t["apass"] = "pauls-own-pass"; t["tz"] = "Europe/Paris"; t["wmRecent"] = "[]"; }
  loadSettings(); loadFeatures(); loadWaiting();
  server.headers.clear(); server.authOk = true; apMode = false; displayPaused = false; darkOn = false; testActive = false; WiFi.connected = true; restartPending = false; exitNote();
  auto page = [&](const std::string& p) { server.page("GET", p.c_str()); return server.lastBody; };
  if (upgraded) CHECK(featWeather && wxPlace == "LEEDS" && ordText() == "c45,a60,b30" && adminPass == "pauls-own-pass" && tzName == "Europe/Paris" && prefRemoved().count("splSecs") && prefRemoved().count("wmRecent"));
  const std::string save = "<button class='send sv'>Save</button>";
  // ---- every page with choices has one Save, and stays after it ----
  auto stays = [&](const char* p, std::map<std::string, std::string> a) { std::string b = page(p); size_t at = b.find(save); CHECK(at != std::string::npos && b.find(save, at + 1) == std::string::npos);
    std::string path = p; size_t q = path.find("?f="); if (q != std::string::npos) { a["f"] = path.substr(q + 3); path = path.substr(0, q); }
    server.page("POST", path.c_str(), a); CHECK(server.lastCode == 303 && server.sent["Location"] == p); };
  bool wasMini = alwaysClock;
  stays("/display", {{"bright","40"},{"dark_from","21:00"},{"dark_to","05:30"}}); CHECK(brightnessPct() == 40 && darkFrom == 1260 && darkTo == 330 && !darkOn);
  stays("/display/clock", {{"h24","1"},{"colour","green"}}); stays("/display/order", {{"k1","c"},{"t1","60"}});
  stays("/settings/miniclock", {{"size","1"}}); CHECK(clockLarge && alwaysClock == wasMini);
  stays("/feeds/set?f=1", {{"newsUrl","https://example.com/rss"}}); stays("/mintyserver", {{"feedPfx","x"}});
  { std::string b = page("/display"); size_t q = 0; int mine = 0; while ((q = b.find("<select form=bs name=dark_", q)) != std::string::npos) { mine++; q++; }
    CHECK(mine == 2 && has(b, "<select name=bright form=bs>") && has(b, "<form method=post action=/display id=bs>")); }
  CHECK(!has(sourceFile("tabs.js"), "form.now") && has(sourceFile("family.css"), ".js .sv:not(.chg)"));
  // ---- the i on Mini clock setup ----
  CHECK(has(page("/settings/miniclock"), "<p>The mini clock is a small clock in the top right corner of the display. It keeps the time in view while feeds and animations are showing.</p>") && has(server.lastBody, "aria-label='About the mini clock'"));
  // ---- the splash screen ----
  CHECK(has(page("/"), "<img class=by src='/by.png?v=" FW_VERSION "' width=480 "));
  server.authOk = false; server.page("GET", "/by.png"); CHECK(server.lastCode == 200 && server.lastBody.size() == BY_PNG_LEN && server.lastBody.compare(1, 3, "PNG") == 0); server.authOk = true;
  t.clear(); n.clear(); loadSettings(); loadFeatures(); applyBrightness(true); exitNote();
  std::cout << (fails == before ? "  passed\n" : "  FAILED\n");
}

// ---------------- 2.17.0: display tests, upside-down panels, What's new, no switch for all the built-in feeds.
// kind: 0 a brand-new board, 1 upgraded from 2.16.0, 2 the same with that switch OFF.
void v217tests(int kind) {
  static const char* const KIND[] = {"2.17.0 on a new board\n", "2.17.0 on a board upgraded from 2.16.0\n", "2.17.0 on an upgraded board that had the built-in feeds OFF\n"};
  std::cout << KIND[kind];
  int before = fails; auto& n = prefIntOverride(); auto& t = prefStrOverride();
  t.clear(); n.clear(); prefRemoved().clear(); prefPut().clear(); prefPutInt().clear(); g_web.clear(); g_asked.clear();
  if (kind) {
    n["setv"] = 29; n["bltOn"] = kind == 1; n["fWx"] = 1; n["fNews"] = 1; n["fFoot"] = 1; n["fbOn"] = 1; n["fFeed"] = 1; n["swap"] = 1; n["bright"] = 179; n["clkmhz"] = 10; n["clkphase"] = 0;
    t["wxPlace"] = "LEEDS"; t["fbKey"] = "FB-KEY"; t["mqHost"] = "192.168.1.103"; t["order"] = "c45,a60,b30"; t["apass"] = "pauls-own-pass"; t["newsUrl"] = "https://example.com/rss"; }
  loadSettings(); loadFeatures(); loadWaiting();
  server.headers.clear(); server.authOk = true; apMode = false; displayPaused = false; darkOn = false; testActive = false; diagTestKey = ""; startupInfoPending = false; restartPending = false; installing = false;
  WiFi.connected = true; exitNote(); applyBrightness(true); showCurrent();
  auto page = [&](const std::string& p) { std::string path = p; std::map<std::string, std::string> a; size_t q = p.find("?t="); if (q != std::string::npos) { path = p.substr(0, q); a["t"] = p.substr(q + 3); }
    server.page("GET", path.c_str(), a); CHECK(server.lastCode == 200); return server.lastBody; };
  auto inOrder = [&](const std::string& b, std::vector<const char*> w) { size_t at = 0; for (auto x : w) { at = b.find(x, at); if (at == std::string::npos) { std::cout << "  not in order: " << x << "\n"; return false; } } return true; };
  // ---- what an upgrade keeps ----
  if (kind) {
    CHECK(brightnessPct() == 70 && swapPanels && clkMHz == 10 && !clkPhase && ordText() == "c45,a60,b30" && wxPlace == "LEEDS" && fbKey == "FB-KEY" && adminPass == "pauls-own-pass" && featFeed && mqHost == "192.168.1.103" && newsUrl == "https://example.com/rss");
    bool on = kind == 1; CHECK(featWeather == on && featNews == on && featFootball == on && fbOn == on && footReady() == on);
    if (on) CHECK(!prefPutInt().count("bltOn"));                                              // nothing to change, nothing written
    else { CHECK(prefPutInt()["bltOn"] == 1 && prefPutInt()["fWx"] == 0 && prefPutInt()["fNews"] == 0 && prefPutInt()["fFoot"] == 0 && prefPutInt()["fbOn"] == 0 && prefPut()["fbKey"] == "FB-KEY");
      for (auto k : {"bltOn", "fWx", "fNews", "fFoot", "fbOn"}) n[k] = prefPutInt()[k];
      prefPutInt().clear(); loadFeatures(); CHECK(!featWeather && prefPutInt().empty() && prefRemoved().empty()); }      // once only
  } else CHECK(!swapPanels && !featWeather && !featNews && !featFootball && !featCountdown);
  CHECK(panelPic == 0);
  // ---- built-in feeds ----
  { std::string b = page("/feeds/builtin"); CHECK(!has(b, "All of the feeds below") && !has(b, "srow sup") && !has(b, "value=\"builtin\"") && has(b, "value=\"b:0\""));
    bool w = featWeather, m = featNews; server.page("POST", "/feeds/toggle", {{"k","builtin"},{"on","0"},{"back","/feeds/builtin"}}); CHECK(server.lastCode == 303 && featWeather == w && featNews == m);     // from a page left open
    featWeather = featNews = featFootball = featCountdown = false; CHECK(has(page("/feeds"), "0 of 5 switched on"));
    server.page("POST", "/feeds/toggle", {{"k","b:3"},{"on","1"},{"back","/feeds/builtin"}}); CHECK(featCountdown && has(page("/feeds"), "1 of 5 switched on")); featCountdown = false; }
  { server.page("GET", "/feeds/set", {{"f","0"}}); CHECK(has(server.lastBody, "Location displayed on panel") && !has(server.lastBody, "Place name on the panel")); }
  // ---- the four tests ----
  { CHECK(has(page("/diag"), "Display tests") && !has(server.lastBody, "Panel tests"));
    std::string b = page("/settings/tests");
    CHECK(inOrder(b, {"<div class=title>Display tests</div>", "<option value=colours selected>Colours", "<option value=slanted>Slanted lines", "<option value=vertical>Vertical lines", "<option value=shades>Shades"}));
    for (auto w : {"Detects dead pixels, a missing colour, or a weak power supply", "Detects missing, doubled, or muddled rows", "Detects a smeared or wobbly display", "Detects missing dim areas or flickering",
      "To fix: switch off, push the ribbon cables fully in at both ends, and check the power leads. Dead pixels can only be fixed by replacing the panel.",
      "To fix: switch off, then push the ribbon cables fully in at both ends. If that doesn't help, try a new ribbon cable.",
      "If that doesn't help, try the other Signal timing, then the lowest Signal speed.", "Save restarts the board (about 20 seconds).",
      "To fix missing dim areas: switch off, then push the ribbon cables fully in at both ends.<div class=tnx>To fix flickering: check the power leads and the power supply.", ">Start test</button>", "data-whole class=tset"}) CHECK(has(b, w));
    for (auto w : {"You should see", "If not", "Show logo", "Test pattern", "Row line", "Stop test</button>", "GPIO"}) CHECK(!has(b, w)); }
  bool sw = swapPanels; swapPanels = false; invertData = false;
  auto start = [&](const char* k) { server.page("POST", "/settings/tests", {{"t",k},{"a","start"}}); CHECK(testActive && server.sent["Location"] == (std::string("/settings/tests?t=") + k).c_str()); };
  auto same = [&](const char* k, const char* step) { server.page("GET", "/settings/tests/picture", {{"t",k},{"n",step}}); std::string a = server.lastBody; server.page("GET", "/preview.bmp"); return a == server.lastBody && a.size() == 54 + 1024 + 4096; };
  { start("colours"); CHECK(dma->R[9][9] == 255 && dma->G[9][9] == 0 && same("colours", "0")); std::string b = page("/settings/tests?t=colours"); CHECK(has(b, "class='send run' id=go name=a value=stop>Stop test</button>"));
    tick(10100); CHECK(dma->R[9][9] == 0 && dma->G[9][9] == 255 && same("colours", "1")); tick(10000); CHECK(dma->R[31][127] == 255 && dma->G[31][127] == 255 && same("colours", "2"));
    tick(9000); CHECK(testActive); tick(1500); CHECK(!testActive && displayTestLeft() == 0 && has(page("/settings/tests"), ">Start test</button>")); }
  { start("slanted"); bool ok = true; for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) ok &= dma->R[y][x] == (x / 8 == y % 16 ? 255 : 0) && dma->G[y][x] == 0; CHECK(ok && same("slanted", "0")); }
  { start("vertical"); bool ok = true; for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) ok &= dma->R[y][x] == (x % 8 ? 0 : 255) && dma->G[y][x] == 0; CHECK(ok && same("vertical", "0")); }
  { start("shades"); static const int L[8] = {8, 16, 32, 56, 90, 140, 200, 255}; bool ok = true;
    for (int i = 0; i < 8; i++) ok &= dma->R[3][i * 16 + 3] == L[i] && dma->G[3][i * 16 + 3] == 0 && dma->R[13][i * 16 + 3] == 0 && dma->G[13][i * 16 + 3] == L[i] && dma->R[23][i * 16 + 3] == L[i] && dma->G[23][i * 16 + 3] == L[i];
    CHECK(ok && dma->R[3][15] == 0 && same("shades", "0")); }
  server.page("POST", "/settings/tests", {{"t","shades"},{"a","stop"}}); CHECK(!testActive && server.sent["Location"] == "/settings/tests?t=shades");
  server.page("GET", "/settings/tests/picture", {{"t","rowA"}}); CHECK(server.lastCode == 404);
  { start("colours"); showConnected(); CHECK(testActive && displayTestLeft() == 0); tick(11000); std::string b = page("/settings/tests"); CHECK(has(b, ">Start test</button>") && has(b, "run='',")); testActive = false; showCurrent(); }      // another screen that uses the same flag is no test
  // ---- the timing on the page of its test ----
  { int mhz = clkMHz; bool ph = clkPhase; int lb = latBlank; restartPending = false; std::string b = page("/settings/tests?t=vertical"); CHECK(has(b, "<select name=clkphase>") && has(b, "<select name=clkmhz>") && has(b, "<option value=vertical selected>"));
    server.page("POST", "/settings/tests", {{"t","vertical"},{"a","set"},{"clkmhz",std::to_string(mhz)},{"clkphase",ph ? "0" : "1"}}); CHECK(!restartPending && server.lastCode == 303);
    prefPutInt().clear(); server.page("POST", "/settings/tests", {{"t","vertical"},{"a","set"},{"clkmhz",std::to_string(mhz)},{"clkphase",ph ? "1" : "0"}});
    CHECK(restartPending && clkPhase == !ph && clkMHz == mhz && latBlank == lb && prefPutInt()["clkphase"] == !ph && server.lastCode == 200);
    CHECK(has(server.lastBody, "<div class=title>Restarting</div><p>Restarting with the new setting(s)</p>") && has(server.lastBody, "content='20;url=/settings/tests?t=vertical'"));
    restartPending = false; clkPhase = ph; server.page("POST", "/settings/tests", {{"t","shades"},{"a","set"},{"clkmhz","20"}}); CHECK(!restartPending && clkMHz == mhz); saveSettings(); }
  // ---- panels fitted differently: only what goes to the panels is turned ----
  { auto at = [&](bool s, int pic, int x, int y) { swapPanels = s; panelPic = pic; putPixel(x, y, 255, 0); for (int j = 0; j < H; j++) for (int i = 0; i < W; i++) if (dma->R[j][i] == 255) { putPixel(x, y, 0, 0); return std::make_pair(i, j); } return std::make_pair(-1, -1); };
    for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) dma->R[y][x] = dma->G[y][x] = 0;
    using P = std::pair<int, int>;
    CHECK(at(false, 0, 5, 3) == P(5, 3) && at(true, 0, 5, 3) == P(69, 3) && at(true, 0, 70, 3) == P(6, 3));
    CHECK(at(false, 1, 0, 0) == P(127, 31) && at(true, 1, 0, 0) == P(63, 31));
    CHECK(at(false, 2, 0, 0) == P(63, 31) && at(false, 2, 64, 0) == P(64, 0) && at(false, 2, 127, 31) == P(127, 31));
    CHECK(at(false, 3, 0, 0) == P(0, 0) && at(false, 3, 64, 0) == P(127, 31) && at(false, 3, 127, 31) == P(64, 0));
    CHECK(at(true, 2, 0, 0) == P(127, 31));                                                        // the left one is the second on the cable
    swapPanels = false; panelPic = 0; showCurrent(); server.page("GET", "/preview.bmp"); std::string a = server.lastBody;
    panelPic = 1; swapPanels = true; showCurrent(); server.page("GET", "/preview.bmp"); CHECK(a == server.lastBody); panelPic = 0; }
  { std::map<std::string, std::string> a = {{"invert","0"},{"swap","1"},{"pic","2"},{"clkmhz",std::to_string(clkMHz)},{"clkphase",clkPhase ? "0" : "1"},{"latblank",std::to_string(latBlank)}};
    CHECK(inOrder(page("/settings/panel"), {"Left and right panels", "Picture", "<option value=0 selected>Normal", "Upside down", "Left panel upside down", "Right panel upside down", "Signal speed", "Signal timing"}));
    restartPending = false; prefPutInt().clear(); server.page("POST", "/settings/panel", a); CHECK(!restartPending && swapPanels && panelPic == 2 && prefPutInt()["panelPic"] == 2 && prefPutInt()["swap"] == 1 && has(diagReport().s, "Left panel upside down"));
    n["panelPic"] = 2; loadSettings(); CHECK(panelPic == 2); n["panelPic"] = 77; loadSettings(); CHECK(panelPic >= 0 && panelPic <= 3); n.erase("panelPic");
    a["pic"] = "0"; a["swap"] = sw ? "1" : "0"; server.page("POST", "/settings/panel", a); CHECK(panelPic == 0 && swapPanels == sw); }
  // ---- What's new: word for word the summary of the release notes ----
  { std::string b = page("/updates"), want; for (auto w : WHATS_NEW) { want += std::string("- ") + w + "\n"; CHECK(strlen(w) <= 48 && has(b, (std::string("<li>") + w + "</li>").c_str())); }
    CHECK(inOrder(b, {"</b> installed</div>", "What's new", "<div id=fw>"}));
    std::ifstream f("../../release-notes/v" FW_VERSION ".md"); std::string notes((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>()); CHECK(notes.find("## Summary\n" + want + "\n") != std::string::npos); }
  CHECK(has(page("/info"), "min(80vw,var(--lw))") && !has(page("/"), "--lw"));
  t.clear(); n.clear(); loadSettings(); loadFeatures();
  std::cout << (fails == before ? "  all passed\n" : "  FAILED\n");
}

// ---------------- 2.18.0: every setting in a list (from 2.23.0 at the end of the Status report), and the web address on the About page
void v218tests(bool upgraded) {
  std::cout << (upgraded ? "2.18.0 on a board upgraded from 2.17.0\n" : "2.18.0 on a new board\n");
  int before = fails; auto& n = prefIntOverride(); auto& t = prefStrOverride();
  t.clear(); n.clear(); prefRemoved().clear(); prefPut().clear(); prefPutInt().clear();
  if (upgraded) {
    n["setv"] = 29; n["bltOn"] = 1; n["fWx"] = 1; n["fbOn"] = 1; n["fFoot"] = 1; n["swap"] = 1; n["panelPic"] = 2; n["bright"] = 179; n["clkmhz"] = 10; n["darkOn"] = 1; n["darkFrom"] = 1380; n["darkTo"] = 420; n["clkFont"] = 1; n["useHa"] = 1; n["haLinked"] = 1; n["spotH"] = 0;
    t["wxPlace"] = "LEEDS"; t["order"] = "c45,a60,b30"; t["wssid"] = "HomeNet"; t["haOn"] = "\nsensor.hall\nsensor.loft\n"; t["haUrl"] = "http://192.168.1.50:8123"; t["mqHost"] = "192.168.1.103"; t["mqUser"] = "paul";
    t["fbKey"] = "SECRET-1"; t["mqPass"] = "SECRET-2"; t["haToken"] = "SECRET-3"; t["apass"] = "SECRET-4"; t["wpass"] = "SECRET-5"; t["newsUrl"] = "https://me:SECRET-6@example.com/rss?token=SECRET-7#SECRET-8"; }
  skipVer = ""; loadSettings(); loadFeatures(); loadWaiting(); prefPut().clear(); prefPutInt().clear();
  server.headers.clear(); server.authOk = true; apMode = false; testActive = false; displayPaused = false; WiFi.connected = true;
  auto line = [](const String& s, const std::string& w) { return s.s.find("\n" + w + "\n") != std::string::npos; };
  auto email = [] { return emailReport(diagProblems()); };
  String full = exportSettings(), mail = email();
  server.page("GET", "/diag/export"); CHECK(server.lastCode == 303 && server.sent["Location"] == "/diag/report");      // its own address before
  server.page("GET", "/diag.txt"); CHECK(has(server.lastBody, "\nRecent events") && has(server.lastBody, ("\n\n" + full.s).c_str()) && !has(server.lastBody, "SECRET"));
  server.page("GET", "/diag/report"); std::string b = server.lastBody; CHECK(server.lastCode == 200);
  for (auto w : {"<div class=title>Status report</div>", ">Send report by email</button>", ">Copy</button>", ">Download</a>", "mailto:support@mintysoft.co.uk?subject=", "Your Wi-Fi, board and broker passwords and your private keys are hidden. Your Wi-Fi name and location are included.", "\nRecent events", "\n\nAll settings:\n", "\nbrightness: "}) CHECK(has(b, w));
  CHECK(!has(b, "SECRET") && has(b, esc(full).c_str()));
  CHECK(prefPut().empty() && prefPutInt().empty());                       // looking changes nothing
  CHECK(line(mail, "Version: v" FW_VERSION) && line(mail, "Board ID: TD-A3A4A5") && has(mail.s, "\nWi-Fi: ") && has(mail.s, "\nMemory: ") && has(mail.s, "\nLast restart: ") && !has(mail.s, "Recent events") && has(mail.s, "Download on the Status report page has everything.)") && mail.length() <= 1700);
  { WiFi.connected = false; String m = email(); CHECK(has(m.s, "Problems found:\n- Not on Wi-Fi.") && m.s.find("Problems found") < m.s.find("Board ID")); WiFi.connected = true; }
  if (upgraded) {
    for (auto w : {"brightness: 70", "weather_place: LEEDS", "order: Clock 45, Animations 60, Built-in feeds 30", "dark_from: 23:00", "dark_to: 07:00", "dark_on: on", "clock_font: Bold", "panel_picture: Left panel upside down", "panel_swap: on", "panel_signal_speed_mhz: 10", "ha_on: sensor.hall sensor.loft",
      "ha_url: http://192.168.1.50:8123", "mqtt_host: 192.168.1.103", "mqtt_user: paul", "wifi_name: HomeNet", "football_key: (set, hidden)", "mqtt_password: (set, hidden)", "ha_token: (set, hidden)", "admin_password: (set, hidden)", "wifi_password: (set, hidden)", "news_url: https://(hidden)@example.com/rss?(hidden)"}) { bool ok = line(full, w) && line(exportSettings(1500), w); CHECK(ok); if (!ok) std::cout << "  missing: " << w << "\n"; }
    CHECK(line(full, "clock_size: 18") && !has(exportSettings(1500).s, "clock_size") && line(full, "spotify_h: off") && !has(exportSettings(1500).s, "spotify_h") && has(mail.s, "Settings that have been changed:\nadmin_password: (set, hidden)\n"));
    haOn = "\n"; for (int i = 0; i < 150; i++) haOn += "sensor.room_" + String(i) + "_temperature\n";      // the page shows them all, the email stays short
    CHECK(has(exportSettings().s, "sensor.room_149_temperature") && !has(email().s, "sensor.room_149_temperature") && has(exportSettings(1500).s, "... (shortened)") && email().length() <= 1700);
    String y; for (int i = 0; i < 140; i++) y += "y"; haNames = haGone = feedItemsOff = feedGroupsOff = cdName = mqUser = mqHost = wxPlace = feedPrefix = y;
    CHECK(email().length() <= 1700 && has(email().s, " more left out)"));
    wxPlace = "</textarea><script>alert(1)</script>"; server.page("GET", "/diag/report"); CHECK(!has(server.lastBody, "<script>alert(1)"));
  } else {
    CHECK(has(mail.s, "Settings that have been changed:\n(none)\n"));     // every "as it came" value in the list is the real one
    CHECK(line(full, "brightness: 80") && line(full, "admin_password: (set, hidden)") && line(full, "football_key: (not set)") && line(full, "order: Clock 45, Animations 45") && line(full, "weather_place: LONDON"));
  }
  CHECK(exportAddress("192.168.1.5:8123") == "192.168.1.5:8123" && exportAddress("https://a.b/c") == "https://a.b/c" && exportAddress("https://a.b/c/@me") == "https://a.b/c/@me" && exportAddress("https://u:p@a.b") == "https://(hidden)@a.b" && exportAddress("https://a.b?k=1") == "https://a.b?(hidden)");
  // ---- every setting the board stores is in the list ----
  { std::ifstream f("../TurboDMD/TurboDMD.ino"); std::string src((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    auto count = [&](const char* from) { size_t a = src.find(from), z = src.find("\n}\n", a); std::string c = src.substr(a, z - a); int k = 0; for (size_t p = 0; (p = c.find("prefs.put", p)) != std::string::npos; p++) k++; return k; };
    size_t a = src.find("String exportSettings(int room = -1)"); std::string c = src.substr(a, src.find("\n}\n", a) - a); int rows = 0;
    for (auto w : {" row(\"", " yes(\"", " num(\"", " secret(\""}) for (size_t p = 0; (p = c.find(w, p)) != std::string::npos; p++) rows++;
    // not in the list: setv, bltOn and fdLearn (twice), which the board keeps for itself, cAdapt (told by corner_clock_size). In the list but stored elsewhere: skip_version.
    int stored = count("\nvoid saveSettings() {") + count("\nvoid saveFeatures() {") + count("\nvoid saveCredentials() {");
    CHECK(rows - 1 == stored - 5); if (rows - 1 != stored - 5) std::cout << "  settings stored " << stored << ", rows " << rows << "\n"; }
  server.page("GET", "/info"); CHECK(has(server.lastBody, "<p class=m><a href=https://www.mintysoft.co.uk/turbodmd>www.mintysoft.co.uk/turbodmd</a></p>") && !has(server.lastBody, "by <a"));
  t.clear(); n.clear(); loadSettings(); loadFeatures();
  std::cout << (fails == before ? "  all passed\n" : "  FAILED\n");
}

// TD_PAGES: a page that needs a certain moment (see the end of main)
void keepPage(const char* name, const std::string& html) { if (const char* dir = getenv("TD_PAGES")) std::ofstream(std::string(dir) + "/" + name, std::ios::binary) << html; }

// ---------------- 2.19.0: Spotify asked directly, each owner with a Spotify app of their own
void v219tests(bool upgraded) {
  std::cout << (upgraded ? "2.19.0 on a board upgraded from 2.18.0\n" : "2.19.0 on a new board\n");
  int before = fails; auto& n = prefIntOverride(); auto& t = prefStrOverride();
  t.clear(); n.clear(); prefRemoved().clear(); prefPut().clear(); prefPutInt().clear(); feedClear(); spotEnd(); spotTryState = ""; spotTryId = ""; spotAt = 0;
  if (upgraded) { n["setv"] = 29; n["bltOn"] = 1; n["fWx"] = 1; n["useHa"] = 0; t["wxPlace"] = "LEEDS"; t["order"] = "c45,a60,b30"; t["wssid"] = "HomeNet"; t["fbKey"] = "K"; }
  skipVer = ""; loadSettings(); loadFeatures(); loadWaiting(); featFeed = useHa = false;
  server.headers.clear(); server.headers["Host"] = "192.168.1.60"; server.authOk = true; apMode = false; testActive = false; displayPaused = false; installing = false; WiFi.connected = true; exitNote(); stopPlaying();
  const std::string CID = "0123456789abcdef0123456789abcdef", S = "/feeds/set?f=4", TOK = SPOT_TOKEN_URL, NOW = SPOT_NOW_URL;
  auto page = [&](const char* a) { server.page("GET", a); return server.lastBody; };
  auto flat = [](std::string s) { std::string o; for (char c : s) if (c != '\n') o += c; return o; };
  auto param = [](const std::string& s, const std::string& k) { size_t a = s.find(k + "="); if (a == std::string::npos) return std::string(); a += k.size() + 1; std::string v = s.substr(a, s.find('&', a) - a), o;
    for (size_t i = 0; i < v.size(); i++) if (v[i] == '%') { o += (char)std::stoi(v.substr(i + 1, 2), nullptr, 16); i += 2; } else o += v[i]; return o; };
  auto song = [&](bool playing, int pos) { g_web[NOW] = {200, std::string("{\"is_playing\":") + (playing ? "true" : "false") + ",\"progress_ms\":" + std::to_string(pos * 1000) +
    ",\"item\":{\"name\":\"Blue Monday\",\"duration_ms\":449000,\"available_markets\":[\"GB\",\"US\"],\"artists\":[{\"name\":\"New Order\"},{\"name\":\"Someone\"}],\"album\":{\"images\":[{\"url\":\"https://x\"}]}}}"}; };
  auto pass = [&](int i) { g_web[TOK] = {200, "{\"access_token\":\"ACCESS-" + std::to_string(i) + "\",\"refresh_token\":\"REFRESH-" + std::to_string(i) + "\",\"expires_in\":3600}"}; };
  auto asks = [&] { return (int)std::count(g_asked.begin(), g_asked.end(), NOW); };
  auto signIn = [&](bool board = true) { server.page("POST", S.c_str(), {{"spotId", CID}}); std::string to = server.sent["Location"]; CHECK(server.lastCode == 303 && has(to, "https://accounts.spotify.com/authorize?"));
    sessions[0] = board ? "0123456789abcdef0123456789abcdef" : ""; server.headers["Cookie"] = "td=0123456789abcdef0123456789abcdef"; server.page("GET", "/spotify", {{"code", "C/1"}, {"state", param(to, "state")}}); sessions[0] = ""; server.headers.erase("Cookie"); return to; };
  // it starts off, with nothing to switch on
  CHECK(!featSpotify && !spotToken.length() && !spotAvailable() && (upgraded ? featWeather && wxPlace == "LEEDS" && fbKey == "K" : !featWeather));
  CHECK(has(page("/feeds/builtin"), "<b>Spotify Now Playing</b><span class=''>Needs signing in</span>") && !has(page("/"), "Now Playing"));
  server.page("POST", "/feeds/toggle", {{"k","b:4"},{"on","1"},{"back","/feeds/builtin"}}); CHECK(!featSpotify);
  { std::string b = page(S.c_str()); CHECK(has(b, "value='" SPOT_RETURN "'") && has(b, "name=spotId") && has(b, ">Sign in to Spotify</button>") && has(b, "data-whole"));
    // the steps are at the top until Spotify is set up, with no i
    for (auto s : {"How to set up Spotify Now Playing</b><br>You need Spotify Premium. You only do this once.", "1. Press <b>Copy</b> below.", ">developer.spotify.com/dashboard</a> and log in.", "3. Press <b>Create app</b>. Any name and description will do.",
                   "4. Paste into <b>Redirect URI</b>, tick <b>Web API</b> and save.", "5. Copy the app's <b>Client ID</b> and paste it in the box below.", "6. Press <b>Sign in to Spotify</b>."}) CHECK(has(b, s));
    CHECK(has(b, "<div class=title>Spotify Now Playing</div>") && b.find("class='ex b'") < b.find("How to set up Spotify Now Playing") && b.find("How to set up Spotify Now Playing") < b.find("Redirect URI</span>") && !has(b, "class=inf")); }
  // the sums behind the sign-in: the example in RFC 7636
  CHECK(spotChallenge("dBjftJeZ4CVP-mB92K27uhbUJU1p1r_wW1gFWFOEjXk") == "E9Melhoa2OwvFrEMTJguCHaoeK1t8URWbuGJSstw-cM");
  for (auto ok : {"192.168.1.20", "10.0.0.5:8080", "172.16.3.4", "100.101.5.6", "turbodmd.local", "turbodmd.local:80"}) CHECK(homeAddress(ok) == ok);
  for (auto no : {"", "evil.com", "8.8.8.8", "x.local.evil.com", "a@192.168.1.2", "192.168.1.2/x", "192.168.1.2:999999", "192.168.1.2:", "100.1.2.3", "172.32.0.1", ".local", "192.168.1.2.3"}) CHECK(homeAddress(no) == "");
  // mistakes, and nobody else can finish a sign-in
  server.page("POST", S.c_str(), {{"spotId", ""}}); CHECK(has(server.lastBody, "Type the Client ID"));
  server.page("POST", S.c_str(), {{"spotId", "\"><script>x"}}); CHECK(has(server.lastBody, "That is not a Client ID") && !has(server.lastBody, "\"><script>x"));
  pass(1); g_posts = 0;
  server.page("GET", "/spotify", {{"code", "C"}, {"state", ""}}); CHECK(has(server.lastBody, "too old"));
  server.page("POST", S.c_str(), {{"spotId", CID}}); std::string to = server.sent["Location"], st = param(to, "state");
  CHECK(param(to, "client_id") == CID && param(to, "redirect_uri") == SPOT_RETURN && param(to, "code_challenge") == spotChallenge(spotTryVerifier).s && has(st, "~192.168.1.60") && st.size() > 32 && spotTryVerifier.length() == 64);
  server.page("GET", "/spotify", {{"code", "C"}, {"state", "guess~192.168.1.60"}}); CHECK(has(server.lastBody, "too old") && g_posts == 0 && !spotToken.length());
  server.page("GET", "/spotify", {{"error", "access_denied"}, {"state", st}}); CHECK(has(server.lastBody, "You did not agree on Spotify's page") && has(page(S.c_str()), CID));
  server.page("GET", "/spotify", {{"code", "C"}, {"state", st}}); CHECK(has(server.lastBody, "too old") && g_posts == 0);       // one go only
  server.page("POST", S.c_str(), {{"spotId", CID}}); g_millis += 901000; server.page("GET", "/spotify", {{"code", "C"}, {"state", param(server.sent["Location"], "state")}}); CHECK(!spotToken.length());
  g_web[TOK] = {400, "{\"error\":\"invalid_grant\"}"}; signIn(); CHECK(has(server.lastBody, "Spotify did not accept the sign-in") && !spotToken.length());
  // signed in: still off until ON is pressed, and nothing is asked before the panel shows it
  pass(1); song(true, 83); g_asked.clear(); signIn();
  CHECK(server.sent["Location"] == "/feeds/builtin" && spotToken == "REFRESH-1" && spotId == CID.c_str() && !featSpotify && !spotAvailable() && prefPut()["spotTok"] == "REFRESH-1" && prefPutInt()["spotAt"] > 1700000000);
  CHECK(param(g_lastPostBody, "code") == "C/1" && param(g_lastPostBody, "code_verifier").size() == 64 && param(g_lastPostBody, "redirect_uri") == SPOT_RETURN && !has(g_lastPostBody, "secret"));
  CHECK(has(page("/feeds/builtin"), "No button on Home"));
  server.page("POST", "/feeds/toggle", {{"k","b:4"},{"on","1"},{"back","/feeds/builtin"}}); CHECK(featSpotify && prefPutInt()["fSpot"] == 1 && has(page("/feeds/builtin"), "Button on Home") && has(page("/"), "Show Spotify"));
  tick(30000); CHECK(asks() == 0);
  server.page("POST", "/playing", {{"a","show"}}); CHECK(playMode == 1 && litPixels() > 20); tick(50);
  CHECK(asks() == 1 && spotSrc() == 2 && spot[2].track == "BLUE MONDAY" && spot[2].artist == "NEW ORDER, SOMEONE" && spot[2].len == 449 && spotPlaying() && g_lastHeaders["Authorization"] == "Bearer ACCESS-1");
  tick(9000); CHECK(asks() == 1); tick(1100); CHECK(asks() == 2);
  // the panel keeps moving while Spotify is asked, and the other questions wait
  g_taskHeld = true; tick(10100); CHECK(spotBusy()); { int f = dma->flips; tick(3000); CHECK(dma->flips > f && spotBusy()); } g_task(); g_taskHeld = false; tick(20); CHECK(!spotBusy());
  // three seconds before the end of a song the next one is not missed
  song(true, 446); tick(10100); { int a = asks(); tick(4100); CHECK(asks() == a + 1); } song(true, 10); tick(10000);
  // a pass lasts an hour; the new sign-in that comes with the next one is kept
  pass(2); spotAccessUntil = millis(); tick(10100); CHECK(spotToken == "REFRESH-2" && spotAccess == "ACCESS-2" && prefPut()["spotTok"] == "REFRESH-2" && spot[2].track == "BLUE MONDAY");
  // nothing playing
  g_web[NOW] = {204, ""}; tick(10100); CHECK(!spotPlaying() && spot[2].track == "" && playMode == 1); tick(121000); CHECK(!playMode);
  { int a = asks(); tick(60000); CHECK(asks() == a); }
  // Spotify's own limit is obeyed, also by the button
  song(true, 5); g_web[NOW] = {429, ""}; g_retryAfter = "600"; showPlaying(4); tick(50); { int a = asks(); tick(300000); stopPlaying(); showPlaying(4); tick(1000); CHECK(asks() == a && spotError == "Spotify asked the board to wait"); }
  song(true, 5); tick(301000); CHECK(spotError == "" && spotPlaying()); g_retryAfter = "";
  g_web[NOW] = {403, "{}"}; tick(10100); CHECK(has(page("/feeds/builtin"), "Check that the account has Premium")); g_web[NOW] = {200, "{\"item\":"}; tick(30100); CHECK(spotError == "Spotify is not working at the moment");
  g_web.erase(NOW); tick(30100); CHECK(spotError == "No connection"); song(true, 5); tick(30100); CHECK(spotError == "");
  for (auto odd : {"{}", "{\"item\":null,\"is_playing\":true}", "{\"is_playing\":true,\"item\":{\"name\":null,\"artists\":null,\"duration_ms\":null}}", "[1]"}) { g_web[NOW] = {200, odd}; tick(10100); CHECK(spotError == "" && spot[2].track == ""); }
  g_web[NOW] = {200, "{\"is_playing\":false,\"progress_ms\":1000,\"item\":{\"name\":\"Episode 4\",\"duration_ms\":60000,\"show\":{\"name\":\"A Podcast\"}}}"}; tick(30100); CHECK(spot[2].artist == "A PODCAST" && spot[2].paused);
  // the time bar: on until the owner switches it off, kept through a restart; without it the names are in the middle
  { auto rows = [&] { int a = -1, z = -1; for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) if (shadow[y * W + x]) { if (a < 0) a = y; z = y; } return std::make_pair(a, z); };
    auto press = [&](const char* on) { server.page("POST", "/feeds/toggle", {{"k","o:bar"},{"on",on},{"back","/feeds/set?f=4"}}); CHECK(server.lastCode == 303 && server.sent["Location"] == "/feeds/set?f=4"); };
    CHECK(spotBar); song(true, 5); tick(30100); drawPlaying(); auto with = rows(); press("0"); CHECK(!spotBar && prefPutInt()["spotBar"] == 0 && has(exportSettings(1500).s, "spotify_bar: "));
    press("0"); CHECK(!spotBar); drawPlaying(); auto wo = rows(); CHECK(with.second > 24 && wo.first >= 6 && wo.second <= 25);
    { String tok = spotToken, id = spotId; uint32_t at = spotAt; bool f = featSpotify, m = spotM, h = spotH, ff = featFeed; n["spotBar"] = 0; spotBar = true; loadFeatures(); CHECK(!spotBar); n.erase("spotBar");
      spotToken = tok; spotId = id; spotAt = at; featSpotify = f; spotM = m; spotH = h; featFeed = ff; } press("1"); CHECK(spotBar); drawPlaying(); CHECK(rows() == with); }
  // Mintyserver sends it and the owner has no sign-in: the switch is behind the cog there too, and the steps are one press away
  { String tok = spotToken; uint32_t at = spotAt; bool f = featFeed, m = spotM; String mh = mqHost; spotToken = ""; spotAt = 0; featFeed = spotM = true; mqHost = "broker"; spot[0].have = true;
    CHECK(has(page("/feeds/source?src=m"), "/feeds/set?f=4&") || (server.page("GET", "/feeds/source", {{"src","m"}}), has(server.lastBody, "/feeds/set?f=4&from=m") || has(server.lastBody, "/feeds/set?f=4&amp;from=m")));
    server.page("GET", "/feeds/set", {{"f","4"},{"from","m"}}); std::string b = server.lastBody; if (!upgraded) keepPage("feeds-spotify-sent.html", b);
    CHECK(has(b, "Mintyserver sends what is playing") && has(b, "id=ob") && has(b, "/feeds/source?src=m") && has(b, "setup=1") && !has(b, "How to set up") && !has(b, "Disconnect") && !has(b, "name=spotId"));
    server.page("GET", "/feeds/set", {{"f","4"},{"from","m"},{"setup","1"}}); CHECK(has(server.lastBody, "How to set up Spotify Now Playing") && has(server.lastBody, "name=spotId") && !has(server.lastBody, "id=ob"));
    server.page("GET", "/feeds/set", {{"f","4"},{"from","'><x"}}); CHECK(!has(server.lastBody, "<x") && has(server.lastBody, "/feeds/builtin"));
    spot[0] = Spot(); spotToken = tok; spotAt = at; featFeed = f; spotM = m; mqHost = mh; if (!upgraded) keepPage("feeds-spotify-in.html", page(S.c_str())); }
  // Mintyserver comes first
  featFeed = spotM = true; spot[0].have = true; CHECK(spotSrc() == 0); spot[0] = Spot(); featFeed = false; CHECK(spotSrc() == 2);
  // nothing secret on any page
  spotToken = "SECRET-TOKEN"; for (auto a : {S.c_str(), "/diag/report", "/diag.txt", "/feeds/builtin"}) CHECK(!has(page(a), "SECRET-TOKEN")); CHECK(has(page("/diag/report"), "Spotify: on, signed in until "));
  // six months: a warning first, then the button goes until the owner signs in again
  stopPlaying(); spotAt = (uint32_t)time(nullptr) - 170 * 86400; CHECK(has(page("/feeds/builtin"), "Sign in again by ") && spotAvailable() && has(page(S.c_str()), ">Sign in again</button>") && !has(page(S.c_str()), "name=spotId"));
  spotAt = (uint32_t)time(nullptr) - 181 * 86400; CHECK(has(page("/feeds/builtin"), ">Sign in again<") && !spotAvailable() && has(page(S.c_str()), "every six months") && !has(page(S.c_str()), "name=spotId") && has(page(S.c_str()), ">Sign in again</button>") && has(page(S.c_str()), "id=ob"));
  CHECK(!has(page(S.c_str()), "How to set up Spotify Now Playing") && has(page(S.c_str()), "Disconnect Spotify?"));       // all done before: only the sign-in again
  pass(3); signIn(false); CHECK(server.lastCode == 200 && has(server.lastBody, "You are signed in. Now switch Spotify on") && !has(server.lastBody, "<nav>") && spotAvailable());        // another browser came back
  // Spotify ends the sign-in, for example because the owner removed the app
  g_web[TOK] = {400, "{\"error\":\"invalid_grant\"}"}; spotAccess = ""; showPlaying(0); tick(50); CHECK(!spotToken.length() && !playMode && has(page("/feeds/builtin"), ">Sign in again<") && prefPut()["spotTok"] == "");
  // signed out while a question was under way: its answer is dropped
  pass(4); song(true, 5); signIn(); g_taskHeld = true; showPlaying(0); tick(20); CHECK(spotBusy());
  { std::string b = page(S.c_str()); CHECK(has(b, "Disconnect Spotify?") && has(b, "id=dq hidden") && !has(b, "Sign out of"));
    CHECK(!has(b, "name=spotId") && !has(b, "Sign in again") && has(b, "<div class=drow id=ob><b>Time bar</b>") && has(b, "<img class=ex src=")); }        // months to go: nothing to sign in for
  server.page("POST", S.c_str(), {{"a","out"}}); CHECK(!featSpotify && !spotToken.length() && !spotAt); g_task(); g_taskHeld = false; tick(50); CHECK(!spot[2].have && !spotToken.length() && !playMode && has(page("/feeds/builtin"), "Needs signing in"));
  // as it was before it was set up, also in the memory that lasts, and another account's app can be connected
  { std::string b = page(S.c_str()); CHECK(!spotId.length() && prefPut().count("spotId") && prefPut()["spotId"] == "" && !has(b, CID) && has(b, "How to set up Spotify Now Playing") && !has(b, "Disconnect")); }
  server.page("POST", S.c_str(), {{"spotId", "ffffffffffffffffffffffffffffffff"}}); CHECK(has(server.sent["Location"], "client_id=ffffffffffffffffffffffffffffffff") && has(server.sent["Location"], "show_dialog=true"));
  { std::string old = param(server.sent["Location"], "state"); server.page("POST", S.c_str(), {{"a","out"}}); server.page("GET", "/spotify", {{"code", "C"}, {"state", old}}); CHECK(has(server.lastBody, "too old") && !spotToken.length()); }   // a sign-in under way is dropped too
  g_web.erase(NOW); g_web.erase(TOK); server.headers.clear(); t.clear(); n.clear(); loadSettings(); loadFeatures();
  std::cout << (fails == before ? "  all passed\n" : "  FAILED\n");
}

// Next release after 2.21.0: "Also includes all earlier updates", only when more than one release was missed.
// The newest version is the only one offered or installed.
void missedUpdatesTests() {
  auto feed = [](std::vector<std::string> before, const char* product = PRODUCT) {
    std::string j = "{\"product\":\"" PRODUCT "\",\"version\":\"9.9.0\",\"notes\":\"Changes to the clock\",\"bin\":\"https://example.org/9.9.0.bin\",\"previous\":[";
    for (size_t i = 0; i < before.size(); i++) j += std::string(i ? "," : "") + "{\"product\":\"" + product + "\",\"version\":\"" + before[i] + "\",\"bin\":\"https://example.org/" + before[i] + ".bin\"}";
    JsonDocument d; deserializeJson(d, j + "]}"); CHECK(parseManifest(d));
    updErr = ""; updAsked = true; updAskedAt = millis(); server.page("GET", "/api/firmware"); CHECK(has(server.lastBody, "\"available\":\"9.9.0\""));
    return has(server.lastBody, "\"earlier\":true"); };
  CHECK(!feed({FW_VERSION, "2.18.0"}));            // one release behind
  CHECK(feed({"9.8.0", FW_VERSION, "2.18.0"}));    // two behind
  // Update now: the newest, in one step
  installPending = false; server.page("POST", "/updates", {{"a","install"}}); CHECK(installPending && pendingBin == "https://example.org/9.9.0.bin"); installPending = false;
  CHECK(feed({"9.8.0", "9.7.0"}));                 // so far behind that its own version is no longer listed
  CHECK(!feed({"2.18.0", "2.17.0"}));              // numbers were skipped, but nothing came out in between
  CHECK(!feed({}));
  CHECK(!feed({"9.8.0"}, "turbodmd-colour"));      // another product's
  feed({"9.8.0"}); updAvail = false; server.page("GET", "/api/firmware"); CHECK(has(server.lastBody, "\"earlier\":false"));   // up to date
  server.page("GET", "/updates"); CHECK(has(server.lastBody, "if(d.earlier)box.appendChild(el('div','umore','Also includes all earlier updates'))"));
  updLatest = updNotes = updBin = pendingBin = ""; previousReleases.clear();
}
// ---------------- 2.20.0: Custom..., the last choice of each colour drop-down
void v220tests(bool upgraded) {
  std::cout << (upgraded ? "2.20.0 on a board upgraded from 2.18.0\n" : "2.20.0 on a new board\n");
  int before = fails; auto& n = prefIntOverride(); auto& t = prefStrOverride();
  t.clear(); n.clear(); prefRemoved().clear(); prefPut().clear(); prefPutInt().clear(); feedClear();
  if (upgraded) { n["setv"] = 29; n["clkCol"] = 3; n["wmCol"] = 1; n["vbCol"] = 2; t["order"] = "c45,a60,b30";
                  t["wmSched"] = "[{\"id\":77,\"at\":4000000000,\"hold\":600,\"t\":\"OLD\",\"f\":1,\"z\":1,\"c\":3}]"; }
  skipVer = ""; loadSettings(); loadFeatures(); loadWaiting(); featFeed = useHa = false;
  server.headers.clear(); server.authOk = true; apMode = false; testActive = false; displayPaused = false; installing = false; WiFi.connected = true; exitNote(); stopPlaying();
  auto page = [&](const char* a) { server.page("GET", a); return server.lastBody; };
  auto count = [](const std::string& s, const std::string& w) { int c = 0; for (size_t i = 0; (i = s.find(w, i)) != std::string::npos; i += w.size()) c++; return c; };
  auto lights = [&](int r, int g) { int c = 0; for (int i = 0; i < W * H; i++) c += shadow[i] == (uint8_t)((r & 0xF0) | g >> 4); return c; };
  // an upgrade changes nothing, and nothing is custom to begin with
  CHECK(clockCol == (upgraded ? 3 : 0) && wmSetCol == (upgraded ? 1 : 2) && vbSetCol == (upgraded ? 2 : 0));
  if (upgraded) CHECK(wmWaiting.size() == 1 && wmWaiting[0].col == 3);
  { std::string c = page("/display/clock"), m = page("/message");
    CHECK(count(c, "class=cust") == 1 && count(m, "class=cust") == 2 && has(c, "<i></i>Custom&hellip;</button></div>") && has(c, upgraded ? "<span>Fire</span>" : "<span>Red</span>"));
    CHECK(c.find("class=cust") > c.find("Meadow") && count(c, "data-rg") == 1 && count(m, "data-rg") == 2); }
  // the clock: saved, shown on the page and in Settings, in the picture, on the panel, and kept through a restart
  server.page("POST", "/display/clock", {{"h24","1"},{"colour","#c06400"},{"font","run"},{"size","18"},{"tz","Europe/London"}});
  CHECK(clockCol == (CUSTOM_COL | 0xc064) && prefPutInt()["clkCol"] == clockCol);
  { std::string c = page("/display/clock"); CHECK(has(c, "name=colour value=#c06400>") && has(c, "<i style='background:#c05000'></i><span>Custom&hellip;</span>") && has(c, "data-v='#c06400' data-c='#c05000'><i style='background:#c05000'></i>Custom&hellip;")); }
  CHECK(has(page("/settings"), "&middot; Custom &middot;") && has(exportSettings(1500).s, "clock_colour: Custom #c06400\n"));
  clockPaint(nullptr, "12:34", 0, 18, clockCol, false); CHECK(lights(0xc0, 0x64) > 100 && lights(255, 0) == 0);
  server.page("GET", "/display/clock/preview.bmp", {{"h","1"},{"f","run"},{"z","18"},{"c","#00ff00"}}); CHECK(server.lastBody.size() == 54 + 1024 + 4096 && (uint8_t)server.lastBody.find((char)0x0F, 1078) != std::string::npos);
  n["setv"] = 29; n["clkCol"] = clockCol; clockCol = 0; loadSettings(); CHECK(clockCol == (CUSTOM_COL | 0xc064));
  // nonsense is refused, whatever was chosen stays; numbers that make no sense in the chip's memory are made safe
  for (auto bad : {"#12", "#gggggg", "c06400", "#c064000", "", "purple", "#c0'40x"}) { server.page("POST", "/display/clock", {{"h24","1"},{"colour",bad}}); CHECK(clockCol == (CUSTOM_COL | 0xc064)); }
  CHECK(colSane(-4, 6) == 0 && colSane(99, 6) == 5 && colSane(0x7FFFFFFF, 6) == 0x1FFFF && colRead("#FF8011", WM_COL_KEY, WM_COLS, 0) == (CUSTOM_COL | 0xff80));
  // a DMD message
  server.page("POST", "/message", {{"text","HI"},{"as","dmd"},{"font","arcade"},{"size","medium"},{"colour","#30f000"},{"hold_n","5"},{"hold_unit","minutes"},{"when","now"}});
  CHECK(noteMode && wmOn && wmCol == (CUSTOM_COL | 0x30f0) && wmSetCol == wmCol && lights(0x30, 0xf0) > 20);
  CHECK(has(page("/message"), "id=cb aria-haspopup=listbox><i style='background:#30c000'></i><span>Custom&hellip;"));
  server.page("GET", "/message/preview.bmp", {{"t","HI"},{"f","arcade"},{"z","medium"},{"c","#30f000"}}); CHECK((uint8_t)server.lastBody[59] == 0xc0 && (uint8_t)server.lastBody[60] == 0x30);
  // as a Vestaboard, waiting its turn, edited, and through a restart
  server.page("POST", "/message", {{"text","LATER"},{"as","vesta"},{"flap","0"},{"strategy","column"},{"vmin","10"},{"vcolour","#ff4000"},{"when","in"},{"in_n","5"},{"in_unit","minutes"}});
  CHECK(wmWaiting.size() == (upgraded ? 2 : 1) && wmWaiting[0].as == 1 && wmWaiting[0].vcol == (CUSTOM_COL | 0xff40) && vbSetCol == wmWaiting[0].vcol);
  server.page("POST", "/message", {{"text","PLAIN"},{"as","dmd"},{"font","classic"},{"size","small"},{"colour","#808000"},{"hold_n","5"},{"hold_unit","minutes"},{"when","in"},{"in_n","9"},{"in_unit","minutes"}});
  { std::string s = page("/message/scheduled"); CHECK(has(s, "&c=%23ff4000") && has(s, "&c=%23999900&crop=1")); }
  t["wmSched"] = prefPut()["wmSched"]; loadWaiting(); CHECK(wmWaiting[0].vcol == (CUSTOM_COL | 0xff40) && wmWaiting[1].col == (CUSTOM_COL | 0x9999));
  server.page("GET", "/message", {{"edit", std::to_string(wmWaiting[0].id)}}); CHECK(has(server.lastBody, "name=vcolour value=#ff4000>"));
  showVestaMessage("HI", false, 0, wmWaiting[0].vcol, 60); tick(3000); CHECK(noteTextPal == P_CUSTOM && lights(0xff, 0x40) > 20);
  showVestaMessage("HI", false, 0, 0, 60); tick(3000); CHECK(noteTextPal == P_GREEN && lights(0xff, 0x40) == 0 && lights(0, 255) > 20);
  server.page("GET", "/message/preview.bmp", {{"as","vesta"},{"t","HI"},{"c","#ff4000"}}); CHECK((uint8_t)server.lastBody[59] == 0x33 && (uint8_t)server.lastBody[60] == 0xff);
  exitNote(); wmWaiting.clear(); clockCol = 0; wmSetCol = 2; vbSetCol = 0; wmSetAs = 0; t.clear(); n.clear();
  if (fails == before) std::cout << "  all right\n";
}

// 2.22.0: a text colour for the mini clock, News, Countdown and Spotify Now Playing, and no colour too dark to see
void v222tests(bool upgraded) {
  std::cout << (upgraded ? "2.22.0 on a board upgraded from 2.21.0\n" : "2.22.0 on a new board\n");
  int before = fails; auto& n = prefIntOverride(); auto& t = prefStrOverride();
  t.clear(); n.clear(); prefRemoved().clear(); prefPut().clear(); prefPutInt().clear(); feedClear();
  if (upgraded) { n["setv"] = 29; n["clkCol"] = CUSTOM_COL | 0x0500; n["wmCol"] = CUSTOM_COL | 0x1020; n["vbCol"] = CUSTOM_COL;      // three that 2.21.0 let through
                  t["wmSched"] = "[{\"id\":77,\"at\":4000000000,\"hold\":600,\"t\":\"OLD\",\"f\":1,\"z\":1,\"c\":65541}]"; }
  loadSettings(); loadFeatures(); loadWaiting(); featFeed = useHa = false;
  server.headers.clear(); server.authOk = true; apMode = false; testActive = false; displayPaused = false; installing = false; WiFi.connected = true; exitNote(); stopPlaying(); cornerOff();
  auto page = [&](const char* a) { server.page("GET", a); return server.lastBody; };
  auto at = [](const uint8_t* b, int r, int g) { int c = 0; for (int i = 0; i < W * H; i++) c += b[i] == (uint8_t)((r & 0xF0) | g >> 4); return c; };
  auto lights = [&](int r, int g) { return at(shadow, r, g); };
  auto pic = [&](int r, int g, std::map<std::string, std::string> a) { server.page("GET", "/feeds/preview.bmp", a); CHECK(server.lastBody.size() == 54 + 1024 + 4096); return at((const uint8_t*)server.lastBody.data() + 1078, r, g); };
  // colours too dark to see
  if (upgraded) { CHECK(clockCol == (CUSTOM_COL | 0x9900) && wmSetCol == (CUSTOM_COL | 0x4d99) && vbSetCol == (CUSTOM_COL | 0x9999)); CHECK(wmWaiting.size() == 1 && wmWaiting[0].col == (CUSTOM_COL | 0x0099)); }
  else CHECK(clockCol == 0 && wmSetCol == 2 && vbSetCol == 0);
  for (int r = 0; r < 256; r += 5) for (int g = 0; g < 256; g += 5) { int c = colSane(CUSTOM_COL | r << 8 | g, 4); if (max(c >> 8 & 255, c & 255) < 153 || colSane(c, 4) != c || (max(r, g) >= 153 && c != (CUSTOM_COL | r << 8 | g))) { CHECK(false); r = 999; break; } }
  server.page("POST", "/display/clock", {{"h24","1"},{"colour","#000000"},{"font","run"},{"size","18"}}); CHECK(clockCol == (CUSTOM_COL | 0x9999));
  server.page("GET", "/display/clock/preview.bmp", {{"h","1"},{"f","run"},{"z","18"},{"c","#010000"}}); CHECK(at((const uint8_t*)server.lastBody.data() + 1078, 0x99, 0) > 100);
  // today's colours until the owner changes them
  CHECK(miniCol == 0 && newsCol == 2 && cdCol == 2 && spotCol == 2);
  headlines.clear(); headlines.push_back("HELLO"); cdName = "HOLIDAY"; cdDate = "2099-01-01"; alwaysClock = true; clockLarge = false;
  infoStart = millis() - 2000; drawNews(); CHECK(lights(255, 255) > 50 && lights(255, 128) > 20);
  drawCountdown(); CHECK(lights(255, 255) > 50 && lights(255, 128) > 20);
  cornerPrepare(); canvas.fillScreen(0); present(false); CHECK(lights(255, 0) > 20); cornerOff();
  auto song = [&] { Spot& s = spot[0]; s = Spot(); s.have = s.playing = true; s.track = "TRACK"; s.artist = "ARTIST"; s.pos = 50; s.len = 100; s.pat = millis(); featFeed = spotM = true; drawPlaying(); };
  song(); CHECK(lights(255, 255) > 40 && lights(255, 128) > 40 && lights(0, 255) > 40);
  // the pages: a picture, the drop-down with Custom..., Save; looking at a colour changes neither the settings nor the panel
  std::vector<uint8_t> was(shadow, shadow + W * H);
  struct P { const char* page; const char* field; const char* k; int* c; int now; };
  for (P p : {P{"/settings/miniclock", "miniCol", "mini", &miniCol, 0}, P{"/feeds/set?f=1", "newsCol", "news", &newsCol, 2}, P{"/feeds/set?f=3", "cdCol", "countdown", &cdCol, 2}, P{"/feeds/set?f=4&from=m", "spotCol", "spotify", &spotCol, 2}}) {
    std::string b = page(p.page);
    CHECK(has(b, "class='mled pv'") && has(b, (std::string("/feeds/preview.bmp?k=") + p.k).c_str()) && has(b, (std::string("name=") + p.field + " value=" + WM_COL_KEY[p.now]).c_str()) && has(b, "class=cust data-rg") && has(b, ">Save</button>") && !has(b, "Sign in again"));
    CHECK(pic(0xc0, 0x40, {{"k", p.k}}) == 0 && pic(0xc0, 0x40, {{"k", p.k}, {"c", "#c04000"}}) > 10 && *p.c == p.now);
    CHECK(pic(0x99, 0, {{"k", p.k}, {"c", "#050000"}}) > 10);                                                // the picture shows what the panel will
    server.page("POST", p.page, {{p.field, "#c04000"}, {"a", "colour"}, {"size", "0"}});
    CHECK(*p.c == (CUSTOM_COL | 0xc040) && prefPutInt()[p.field] == *p.c && server.sent["Location"] == p.page && has(page(p.page), "<span>Custom&hellip;</span>"));
    for (auto bad : {"#12", "", "purple"}) { server.page("POST", p.page, {{p.field, bad}, {"a", "colour"}, {"size", "0"}}); CHECK(*p.c == (CUSTOM_COL | 0xc040)); }
  }
  CHECK(cdName == "HOLIDAY" && cdDate == "2099-01-01" && newsUrl.length());
  // the choices beside the colour are in the picture too
  CHECK(pic(0xc0, 0x40, {{"k","mini"},{"size","1"}}) > pic(0xc0, 0x40, {{"k","mini"},{"size","0"}}) && !clockLarge);
  CHECK(pic(255, 128, {{"k","countdown"},{"cdName",""}}) == 0 && cdName == "HOLIDAY"); pic(0, 0, {{"k","countdown"},{"cdDate","rubbish"}}); CHECK(cdDate == "2099-01-01");
  CHECK(pic(0, 255, {{"k","spotify"},{"v","b"}}) > 40 && pic(0, 255, {{"k","spotify"},{"v",""}}) == 0);
  alwaysClock = false; CHECK(pic(0xc0, 0x40, {{"k","mini"}}) > 10); alwaysClock = true;                      // also while the mini clock is off
  // on the panel; a message keeps its own colour
  customR = 11; customG = 22; infoStart = millis() - 2000; drawNews(); CHECK(lights(0xc0, 0x40) > 50 && lights(255, 128) > 20 && customR == 11 && customG == 22);
  drawCountdown(); CHECK(lights(0xc0, 0x40) > 50 && lights(255, 128) > 20);
  cornerPrepare(); canvas.fillScreen(0); present(false); CHECK(lights(0xc0, 0x40) > 20 && lights(255, 0) == 0); cornerOff();
  song(); CHECK(lights(0xc0, 0x40) > 40 && lights(0x99, 0x33) > 40 && lights(0, 255) > 40);                  // the artist darker, the time bar as it was
  was.assign(shadow, shadow + W * H); std::vector<uint8_t> dots(&dma->R[0][0], &dma->R[0][0] + W * H); pic(0, 0, {{"k","news"}}); CHECK(std::equal(was.begin(), was.end(), shadow) && std::equal(dots.begin(), dots.end(), &dma->R[0][0]) && !shot);
  // kept through a restart, and in the Status report
  { std::string s = exportSettings(1500).s; for (auto k : {"mini_clock_colour", "news_text_colour", "countdown_text_colour", "spotify_text_colour"}) CHECK(has(s, (std::string(k) + ": Custom #c04000").c_str())); }
  for (auto k : {"miniCol", "newsCol", "cdCol", "spotCol"}) n[k] = prefPutInt()[k];
  miniCol = newsCol = cdCol = spotCol = 1; loadFeatures(); CHECK(miniCol == (CUSTOM_COL | 0xc040) && newsCol == miniCol && cdCol == miniCol && spotCol == miniCol);
  spot[0] = Spot(); headlines.clear(); featFeed = false; t.clear(); n.clear(); prefPutInt().clear(); prefPut().clear(); loadSettings(); loadFeatures(); loadWaiting(); showCurrent();
  std::cout << (fails == before ? "PASS\n" : "FAIL\n");
}

// 2.22.0: the mini clock's Adaptive size, and one empty character between the top line and the large clock
void adaptiveTests(bool upgraded) {
  std::cout << (upgraded ? "Adaptive mini clock on a board upgraded from 2.21.0\n" : "Adaptive mini clock on a new board\n");
  int before = fails; auto& n = prefIntOverride(); auto& t = prefStrOverride();
  t.clear(); n.clear(); prefRemoved().clear(); prefPut().clear(); prefPutInt().clear(); feedClear();
  if (upgraded) { n["setv"] = 29; n["cLarge"] = 1; n["aClock"] = 1; }
  loadSettings(); loadFeatures(); CHECK(!clockAdapt && clockLarge == upgraded);                 // nobody's size changes by itself
  server.headers.clear(); server.authOk = true; apMode = false; testActive = false; displayPaused = false; installing = false; WiFi.connected = true; exitNote(); stopPlaying(); cornerOff();
  std::string tz0 = getenv("TZ") ? getenv("TZ") : "";
  bool was24 = clock24; alwaysClock = true; miniCol = CUSTOM_COL | 0xc040; const uint8_t MINE = 0xc4;
  // the time as text of 5 (15:54), 6 (9:05AM) or 7 (10:54PM) characters
  auto hours = [&](int len) { clock24 = len == 5; for (int k = 0; k < 24; k++) { setenv("TZ", ("XXX" + std::to_string(k - 12)).c_str(), 1); tzset(); if ((int)cornerText().length() == len) return; } CHECK(false); };
  // 'L' or 'S': the clock on the panel now; anything else = the top line is too near it
  auto seen = [&]() -> char {
    bool large = false; for (int x = 0; x < W; x++) if (shadow[6 * W + x] == MINE) large = true;
    int ink = 0; for (size_t i = 0; i < cornerText().length(); i++) ink += cornerText()[i] == ':' ? 2 : large ? 6 : 4;
    ink--; int from = W - ink - (large ? 7 : 1), lights = 0;
    for (int y = 0; y < (large ? 8 : 5); y++) for (int x = from; x < W; x++) { uint8_t v = shadow[y * W + x]; if (v == MINE) lights++; else if (v) return '!'; if (v && x < W - ink) return '!'; }
    return lights < 20 ? '?' : large ? 'L' : 'S';
  };
  auto each = [&](char want, std::function<void()> draw, int line) {      // Adaptive picks want, and the picture is the one that size chosen by hand gives
    clockLarge = clockAdapt = true; draw(); char got = seen(); std::vector<uint8_t> a(shadow, shadow + W * H);
    clockAdapt = false; clockLarge = want == 'L'; draw(); bool same = std::equal(a.begin(), a.end(), shadow);
    clockLarge = true; draw(); char big = seen(); clockLarge = false; draw(); char small = seen();
    bool ok = got == want && same && big == 'L' && small == 'S'; CHECK(ok); if (!ok) std::cout << "  line " << line << ": " << got << big << small << same << " for " << want << "\n";
  };
  #define EACH(want, draw) each(want, [&] { draw; }, __LINE__)
  // readings: 96 lights are left with 24 hours, so a name of 12 letters beside 67%
  auto feed = [&](const char* label, const char* text) { feedPieces.clear(); feedOnly = 0; featFeed = true; feedItemsOff = feedGroupsOff = "\n";
    for (int i = 0; i < 6; i++) { FeedPiece p; p.id = String("a.r") + String(i); p.src = 'm'; p.label = i ? "X" : label; p.shortName = i ? "X" : "SHRT"; p.text = i ? "1" : text; p.order = i; p.bar = -1; feedPieces.push_back(p); }
    infoPage = IP_FEED; infoPageMs = 10000; infoStart = infoBegan = millis(); };
  hours(5); CHECK(largeRoom() == 96);
  feed("LEXUS", "67%"); EACH('L', drawInfo()); feed("ABCDEFGHIJKL", "67%"); EACH('L', drawInfo()); feed("ABCDEFGHIJKLM", "67%"); EACH('S', drawInfo());
  infoStart = millis() - 10001; EACH('L', drawInfo());                                             // only that screen: the next one has short names
  feed("ABCDEFGHIJKL", "67%"); hours(7); CHECK(largeRoom() == 84); EACH('S', drawInfo()); feed("ABCDEFGHIJ", "67%"); EACH('L', drawInfo());
  // countdown, weather
  featCountdown = true; cdDate = "2099-01-01"; infoPage = IP_COUNTDOWN; hours(5);
  cdName = "HOLIDAY"; EACH('L', drawInfo()); cdName = "GRANDMAS PARTY X"; EACH('L', drawInfo()); cdName = "GRANDMAS PARTY XY"; EACH('S', drawInfo()); cdName = "GRANDMAS BIRTHDAY DAY"; EACH('S', drawInfo());
  cdName = "GRANDMAS PARTY!"; hours(7); EACH('S', drawInfo());
  infoPage = IP_WEATHER; wx.ok = true; hours(5); wxPlace = "LEEDS"; EACH('L', drawInfo()); wxPlace = "LONDON"; EACH('L', drawInfo()); wxPlace = "LIVERPOOL"; EACH('S', drawInfo()); wxPlace = "WOLVERHAMPTO"; EACH('S', drawInfo());
  infoPage = IP_NEWS; headlines.assign(1, "A HEADLINE THAT IS LONG"); infoStart = millis() - 2000; EACH('L', drawInfo()); headlines.clear(); endInfo();
  // football: with HT the top line is 83 lights; a goal and a red card
  auto was = matches; auto fbA = fbAt; String key = fbKey; fbKey = "K"; featFootball = fbOn = true; matches.clear(); fbAt = time(nullptr);
  for (int i = 0; i < 3; i++) { Match m; strcpy(m.h, "ARS"); strcpy(m.a, "CHE"); m.state = 'h'; m.ko = time(nullptr) - 3000; m.hs = 2; m.as = 1; matches.push_back(m); }
  footStart = millis(); hours(5); EACH('L', drawFootball()); hours(7); EACH('L', drawFootball()); for (auto& m : matches) m.hs = 10; EACH('S', drawFootball()); for (auto& m : matches) m.state = 'l'; EACH('L', drawFootball());
  goals.assign(1, Goal{false, matches[0], true}); goalStart = millis() - 5000; EACH('L', drawGoal()); goals[0].red = true; EACH('S', drawGoal()); hours(5); EACH('L', drawGoal());
  goals.clear(); goalOn = footShow = false; matches = was; fbAt = fbA; fbKey = key; featFootball = fbOn = false;
  // an animation has no top line: large, and only the clock itself covers it
  clockLarge = clockAdapt = true; memset(canvas.getBuffer(), 15, W * H); cornerPrepare(); present(false); cornerOff(); CHECK(shadow[W - 28] != 0 && shadow[W - 27] == 0);
  // the page: the third choice, kept through a restart, in the menu, the picture and the Status report
  prefPutInt().clear(); server.page("POST", "/settings/miniclock", {{"size","2"}}); CHECK(clockAdapt && clockLarge);
  server.page("GET", "/settings/miniclock"); CHECK(has(server.lastBody, "<option value=2 selected>Adaptive</option>") && !has(server.lastBody, "<option value=1 selected>") && has(server.lastBody, "Adaptive shows it large"));
  server.page("GET", "/settings"); CHECK(has(server.lastBody, "Adaptive")); CHECK(has(exportSettings(1500).s, "corner_clock_size: adaptive"));
  auto pic = [&](const char* s) { server.page("GET", "/feeds/preview.bmp", {{"k","mini"},{"size",s}}); return server.lastBody; };
cdName = "MINE"; cdDate = "2099-01-01"; CHECK(pic("1") != pic("0"));
  // Adaptive has two pictures: a short line beside the large clock, and a long one whole beside the small one. In the colour being picked
  server.page("GET", "/settings/miniclock"); CHECK(has(server.lastBody, "Short top line") && has(server.lastBody, "Long top line") && has(server.lastBody, "data-u='/feeds/preview.bmp?k=mini&amp;line=long'"));
  for (int len : {5, 6, 7}) { hours(len); for (bool lng : {false, true}) {
    server.page("GET", "/feeds/preview.bmp", {{"k","mini"},{"size","2"},{"c","#c04000"},{"line",lng ? "long" : ""}}); std::string got = server.lastBody;
    std::string nm = cdName.s, dt = cdDate.s; int c = miniCol; bool a = clockAdapt, l = clockLarge; miniCol = CUSTOM_COL | 0xc040; cdName = lng ? "GRANDMAS BIRTHDAY" : "BIRTHDAY"; { time_t z = time(nullptr) + 45 * 86400; struct tm q; localtime_r(&z, &q); char b[12]; strftime(b, sizeof(b), "%Y-%m-%d", &q); cdDate = b; }
    server.page("GET", "/feeds/preview.bmp", {{"k","mini"},{"size",lng ? "0" : "1"}}); CHECK(got == server.lastBody);
    CHECK((int)cdName.length() * 6 - 1 <= (lng ? W - ((len == 5 ? 17 : len == 6 ? 21 : 25) + 2) : largeRoom()));
    cdName = nm.c_str(); cdDate = dt.c_str(); miniCol = c; clockAdapt = a; clockLarge = l; } }
  CHECK(cdName == "MINE" && cdDate == "2099-01-01" && clockAdapt && clockLarge && !cornerW);
  n["cAdapt"] = n["cLarge"] = 1; clockAdapt = clockLarge = false; loadFeatures(); CHECK(clockAdapt && clockLarge);
  server.page("POST", "/settings/miniclock", {{"size","1"}}); CHECK(!clockAdapt && clockLarge); server.page("POST", "/settings/miniclock", {{"size","0"}}); CHECK(!clockAdapt && !clockLarge);
  if (tz0.size()) setenv("TZ", tz0.c_str(), 1); else unsetenv("TZ"); tzset(); clock24 = was24;
  feedClear(); featFeed = featCountdown = false; t.clear(); n.clear(); prefPutInt().clear(); prefPut().clear(); loadSettings(); loadFeatures(); showCurrent();
  std::cout << (fails == before ? "PASS\n" : "FAIL\n");
}

int main() {
  std::cout << std::unitbuf;
  setup();
  // Tests written before 2.5.0 feed readings in and expect them on the panel. They run as a board that is
  // learning the readings it already shows (new ones arrive on); v25tests checks the new rule.
  feedLearn = -1; feedLearnSet = true; feedLearnEnd = 2000000000UL;
  // start-up: the logo for 5 s, then version, IP address and name for 10 s
  CHECK(testActive && startupInfoPending && litPixels() > 500);
  { int same = 0; for (int i = 0; i < 4096; i++) { uint8_t v = LOGO_PANEL[i]; if (dma->R[i / 128][i % 128] == LEVEL[v >> 4] && dma->G[i / 128][i % 128] == LEVEL[v & 15]) same++; } CHECK(same == 4096); }
  tick(4000); CHECK(testActive && startupInfoPending);
  tick(2000); CHECK(testActive && !startupInfoPending);
  tick(8000); CHECK(testActive); tick(3000); CHECK(!testActive);
  CHECK(!noteMode);
  // nothing listens on port 7000 any more (2.6.0)
  CHECK(!server.routes.count("POST /local-api/message") && !server.routes.count("GET /local-api/message") && !server.routes.count("POST /local-api/text"));
  { uint8_t z[ROWS][COLS]; memset(z, 0, sizeof(z)); CHECK(memcmp(board, z, sizeof(z)) == 0); }
  // a message on the tiles
  msgCodes(0); CHECK(noteMode);
  tick(100);
  dump("/tmp/rb/out0.txt");
  CHECK(boardIs(0));
  msgCodes(45);
  tick(100); dump("/tmp/rb/out45.txt");
  // hold: 10 min default
  tick(9 * 60000); CHECK(noteMode);
  msgCodes(3);   // restarts timer
  tick(9 * 60000 + 30000); CHECK(noteMode);
  tick(31000); CHECK(!noteMode);
  CHECK(boardIs(3));   // last message kept
  // transition: column from the clock -> starts blank, builds left to right
  msgAll(1, "column", 100, 1);
  CHECK(revealing);
  CHECK(shown[0][0] == 0);
  g_millis += 1; loop();  CHECK(shown[0][0] == 1 && shown[0][1] == 0);
  g_millis += 100; loop(); CHECK(shown[0][1] == 1 && shown[0][2] == 0);
  tick(2000); CHECK(!revealing && shown[2][14] == 1);
  // reverse-column / edges / row / diagonal / random all finish with the full message
  const char* strats[] = {"reverse-column", "edges-to-center", "row", "diagonal", "random", "nonsense"};
  for (auto s : strats) {
    msgCodes(7, s, 60);
    tick(4000); CHECK(!revealing && memcmp(shown, board, sizeof(board)) == 0);
  }
  // edges-to-center order: column 0 then 14 then 1
  msgAll(1); tick(50);
  { msgAll(2, "edges-to-center");
    g_millis += 1; loop(); CHECK(shown[0][0] == 2 && shown[0][14] == 1);
    g_millis += 40; loop(); CHECK(shown[0][14] == 2 && shown[0][1] == 1);
    g_millis += 40; loop(); CHECK(shown[0][1] == 2 && shown[0][13] == 1); }
  // step_size 3 with row: done after one step
  msgCodes(9, "row", 0, 3);
  g_millis += 1; loop(); CHECK(!revealing && memcmp(shown, board, sizeof(board)) == 0);
  // hold 0 = permanent
  holdMin = 0; msgCodes(1); tick(100); g_millis += 3600000UL; loop(); CHECK(noteMode);
  // the last message again, and away (Home Assistant's "Last message" and the Remove message now button)
  holdMin = 10;
  exitNote(); CHECK(!noteMode);
  enterNote(); CHECK(noteMode && !holdArmed);
  toggleNote(); CHECK(!noteMode);
  toggleNote(); CHECK(noteMode && holdArmed);
  // flip option for plain messages
  flipEffect = true; msgCodes(20); CHECK(flipping); tick(5000); CHECK(!flipping && memcmp(shown, board, sizeof(board)) == 0);
  // text
  noteText("HELLO WORLD|HI"); CHECK(noteMode && boardText() == "HELLO WORLD / HI");
  // panel timing settings: defaults, page shows them, change -> restart, no change -> no restart
  CHECK(clkMHz == 8 && clkPhase && latBlank == 4);
  server.request("GET", "/settings/panel", "", ""); CHECK(server.lastBody.find("value=8 selected") != std::string::npos);
  auto post = [&](std::map<std::string, std::string> a) { server.args = a; server.routes["POST /settings/panel"](); };
  std::map<std::string, std::string> base = {{"invert","0"},{"swap","0"},{"clkmhz","8"},{"clkphase","0"},{"latblank","4"}};
  server.args = {{"bright","50"}}; server.routes["POST /display"]();
  post(base); tick(2000); CHECK(ESP.restarts == 0 && brightness == 128 && brightnessPct() == 50);
  auto b2 = base; b2["clkmhz"] = "10"; b2["clkphase"] = "1"; b2["latblank"] = "8";
  post(b2); CHECK(server.lastCode == 200 && clkMHz == 10 && !clkPhase && latBlank == 8);
  tick(500); CHECK(ESP.restarts == 0); tick(700); CHECK(ESP.restarts >= 1);
  auto b3 = base; b3["clkmhz"] = "3"; b3["latblank"] = "99"; post(b3); CHECK(clkMHz == 10 && latBlank == 8);
  // colour modes for clock/animations
  { uint8_t r, g;
    colourMode = 0; redGain = 100; greenGain = 50; shadeColour(15, r, g); CHECK(r == 255 && g == 127);
    colourMode = 1; shadeColour(15, r, g); CHECK(r == 255 && g == 255); shadeColour(4, r, g); CHECK(r == 11 && g == 0);
    colourMode = 2; shadeColour(15, r, g); CHECK(r == 0 && g == 255); shadeColour(1, r, g); CHECK(r == 2 && g == 0);
    shadeColour(8, r, g); CHECK(r == 40 && g == 43); }
  { auto bc = base; colourMode = 1; bc["cmode"] = "2"; post(bc); CHECK(colourMode == 1); }   // 2.5.0: the Colours panel is gone, saving Display leaves the colour alone
  invertData = false; swapPanels = false;
  server.request("GET", "/display", "", ""); CHECK(server.lastBody.find("Red to amber") == std::string::npos && server.lastBody.find("Colours") == std::string::npos);
  v12tests();
  rawtests();
  familytests();
  v23tests(false);     // a brand-new board
  v23tests(true);      // a board upgraded from 2.2.0, with the settings that version saved
  v25tests(false);     // a brand-new board
  v25tests(true);      // a board upgraded from 2.4.0, with the settings that version saved
  v26tests(false);     // a brand-new board
  v26tests(true);      // a board upgraded from 2.5.0, with the settings that version saved
  v27tests(false);     // a brand-new board
  v27tests(true);      // a board upgraded from 2.6.0, with the settings that version saved
  v28tests(false);     // a brand-new board
  v28tests(true);      // a board upgraded from 2.7.0, with the settings that version saved
  v29tests(false);     // a brand-new board
  v29tests(true);      // a board upgraded from 2.8.0, with the settings that version saved
  v291tests(false);    // a brand-new board
  v291tests(true);     // a board upgraded from 2.9.0, with the settings that version saved
  v210tests(false);    // a brand-new board
  v210tests(true);     // a board upgraded from 2.9.1, with the settings that version saved
  v2101tests(false);   // a brand-new board
  v2101tests(true);    // a board upgraded from 2.10.0, with the settings that version saved
  v211tests(false);    // a brand-new board
  v211tests(true);     // a board upgraded from 2.10.1, with the settings that version saved
  v212tests(false);    // a brand-new board
  v212tests(true);     // a board upgraded from 2.11.0
  v213tests(false);    // a brand-new board
  v213tests(true);     // a board upgraded from 2.12.0
  v215tests(false);    // a brand-new board
  v215tests(true);     // a board upgraded from 2.14.0
  v217tests(0);        // a brand-new board
  v217tests(1);        // a board upgraded from 2.16.0
  v217tests(2);        // the same with the switch for all the built-in feeds OFF
  v218tests(false);    // a brand-new board
  v218tests(true);     // a board upgraded from 2.17.0
  missedUpdatesTests();
  v219tests(false);    // a brand-new board
  v219tests(true);     // a board upgraded from 2.18.0
  v220tests(false);    // a brand-new board
  v220tests(true);     // a board upgraded from 2.18.0
  v222tests(false);    // a brand-new board
  v222tests(true);     // a board upgraded from 2.21.0
  adaptiveTests(false); adaptiveTests(true);
  CHECK(String(DEFAULT_UPDATE_URL) == "https://mintysoft2026.github.io/turbodmd/latest.json");
  prefStrOverride()["updUrl"] = OLD_UPDATE_URL; prefPut().clear(); loadFeatures(); CHECK(updateUrl == DEFAULT_UPDATE_URL);   // old address migrated
  CHECK(prefPut()["updUrl"] == DEFAULT_UPDATE_URL);   // ... and stored, not just changed in memory (1.2.4 bug)
  prefStrOverride()["updUrl"] = "https://example.org/x.json"; loadFeatures(); CHECK(updateUrl == "https://example.org/x.json");   // own address kept
  prefStrOverride().clear();
  // TD_PAGES=<folder>: write each web page there as HTML, for looking at in a browser (not a test)
  if (const char* dir = getenv("TD_PAGES")) {
    server.headers.clear(); server.authOk = true; apMode = false; adminPass = ADMIN_PASS; updAvail = true; updLatest = "9.9.0"; fwPrev = "2.8.0"; updNotes = "Stock market and live football feeds\nHome Assistant feeds are easier to set up\nFeeds and Settings menus are simpler\nand other changes"; updAsked = true; updAskedAt = millis();
    const char* pg[][2] = {{"/","home"},{"/display","display"},{"/revert","revert"},{"/display/clock","display-clock"},{"/feeds","feeds"},{"/feeds/builtin","feeds-builtin"},{"/feeds/set?f=4","feeds-spotify"},{"/display/order","display-order"},{"/settings","settings"},{"/settings/panel","settings-panel"},{"/settings/miniclock","miniclock"},{"/feeds/connection?src=m","m-connection"},{"/feeds/set?f=0","set-weather"},{"/feeds/set?f=1","set-news"},{"/feeds/set?f=2","set-football"},{"/feeds/set?f=3","set-countdown"},{"/mintyserver","mintyserver"},{"/files","files"},{"/files/animations","files-animations"},{"/files/fonts","files-fonts"},{"/wifi","wifi"},{"/wifi/network","wifi-network"},{"/wifi/password","wifi-password"},{"/wifi/name","wifi-name"},{"/wifi/timezone","wifi-timezone"},{"/diag/report","diag-report"},{"/diag/export","diag-export"},{"/updates","updates"},{"/diag","diag"},{"/info","info"},
      {"/message","message"},{"/message/scheduled","scheduled"},{"/settings","settings"},{"/settings/tests","settings-tests"},{"/settings/system","settings-system"}};
    auto put = [&](const std::string& name, const std::string& body) { FILE* f = fopen((std::string(dir) + "/" + name).c_str(), "wb"); if (f) { fwrite(body.data(), 1, body.size(), f); fclose(f); } };
    // some life for the pictures: a message on the panel, two waiting, and readings that fill the 24 squares
    wmWaiting.clear(); addWaiting("Dinner is ready", 1, 1, 2, 1800, (uint32_t)time(nullptr) + 900); addWaiting("Leave for the airport at 6", 3, 1, 0, 0, (uint32_t)time(nullptr) + 7200);
    if (const char* fn = getenv("TD_FONT")) { static uint8_t letters[1280]; int k = 0; if (FILE* f = fopen(fn, "r")) { char l[256]; bool in = false; while (fgets(l, sizeof(l), f)) { if (strstr(l, "font[]")) in = true; for (char* p = l; in && (p = strstr(p, "0x")) && k < 1280; p += 4) letters[k++] = strtol(p, nullptr, 16); } fclose(f); } if (k == 1280) canvas.font = letters; }
    fbKey = "KEY"; featFeed = true; mqHost = "broker"; mqttReconnect = true; tick(200); feedActive = "mintyserver/feed/turbodmd"; feedItemsOff = "\n"; feedGroupsOff = "\n"; feedClear();
    for (int i = 0; i < 26; i++) { char id[24], body[96]; snprintf(id, sizeof(id), "house.r%02d", i); snprintf(body, sizeof(body), "{\"label\":\"ROOM %d\",\"text\":\"%d C\",\"order\":%d}", i + 1, 18 + i % 5, i); mqtt.inject(std::string("mintyserver/feed/turbodmd/") + id, body); }
    server.page("GET", "/feeds/readings", {{"src","m"},{"g","house"},{"full","1"}}); { FILE* f = fopen((std::string(dir) + "/readings-full.html").c_str(), "wb"); if (f) { fwrite(server.lastBody.data(), 1, server.lastBody.size(), f); fclose(f); } }
    server.page("GET", "/feeds/source", {{"src","m"}}); { FILE* f = fopen((std::string(dir) + "/source.html").c_str(), "wb"); if (f) { fwrite(server.lastBody.data(), 1, server.lastBody.size(), f); fclose(f); } }
    { const char* pv[][5] = {{"msg-still.bmp","Hi Paul","arcade","medium","amber"},{"msg-scroll.bmp","Dinner is ready in ten minutes","terminal","large","green"},{"sched-0.bmp","Dinner is ready","arcade","medium","amber"},{"sched-1.bmp","Leave for the airport at 6","terminal","medium","red"}};
      for (auto& x : pv) { std::map<std::string, std::string> a = {{"t",x[1]},{"f",x[2]},{"z",x[3]},{"c",x[4]}}; if (std::string(x[0]).rfind("sched", 0) == 0) a["crop"] = "1"; server.page("GET", "/message/preview.bmp", a); put(x[0], server.lastBody); } }
    for (const char* c : {"green", "red", "amber"}) { server.page("GET", "/message/preview.bmp", {{"as","vesta"},{"t","DINNER IS READY|IN TEN MINUTES"},{"c",c}}); put(std::string("vesta-") + c + ".bmp", server.lastBody); }
    wmSetAs = 1; server.page("GET", "/message"); put("message-vesta.html", server.lastBody); wmSetAs = 0;
    showWebMessage("Hi Paul", 1, 1, 2, 0); server.page("GET", "/preview.bmp"); { FILE* f = fopen((std::string(dir) + "/preview.bmp").c_str(), "wb"); if (f) { fwrite(server.lastBody.data(), 1, server.lastBody.size(), f); fclose(f); } }
    for (const char* l : {"", "long"}) { server.page("GET", "/feeds/preview.bmp", {{"k","mini"},{"size","2"},{"c","#ff8000"},{"line",l}}); put(std::string("adaptive") + l + ".bmp", server.lastBody); }
    for (const char* k : {"mini", "news", "countdown", "spotify"}) for (const char* v : {"", "b"}) { server.page("GET", "/feeds/preview.bmp", {{"k",k},{"v",v}}); put(std::string("pv-") + k + v + ".bmp", server.lastBody); server.page("GET", "/feeds/preview.bmp", {{"k",k},{"v",v},{"c","#c04000"},{"size","1"}}); put(std::string("pv2-") + k + v + ".bmp", server.lastBody); }
    { bool f = featFeed; featFeed = true; spot[0].have = true; server.page("GET", "/feeds/set", {{"f","4"},{"from","m"}}); put("spotify-sent.html", server.lastBody); spot[0] = Spot(); featFeed = f; }
    for (auto& x : pg) { server.page("GET", x[0]); put(std::string(x[1]) + ".html", server.lastBody); }
    // Home Assistant feeds from switched off to a long list, and football on the panel
    { put("firmware.json", (server.page("GET", "/api/firmware"), server.lastBody)); updAvail = false; put("firmware-latest.json", (server.page("GET", "/api/firmware"), server.lastBody)); updAvail = true;
      auto keep = [&](const char* path, const char* name) { server.page("GET", path); put(name, server.lastBody); };
      const char* S = "/feeds/source?src=h"; haForget(); haLinked = false; haUrl = haToken = ""; haOn = "\n"; useHa = false; keep(S, "ha-off.html"); useHa = true; keep(S, "ha-link.html"); keep("/feeds", "feeds-ha-new.html");
      server.page("POST", "/feeds/source", {{"src","h"},{"haUrl","192.168.1.50"},{"haToken","x"}}); put("ha-refused.html", server.lastBody);
      std::string all = "["; auto st = [&](const char* id, const char* name, const char* cls, const char* val, const char* unit) { all += (all.size() > 1 ? "," : "") + haState(id, val, std::string("\"friendly_name\":\"") + name + "\",\"device_class\":\"" + cls + "\",\"unit_of_measurement\":\"" + unit + "\""); };
      for (int i = 0; i < 30; i++) st(("sensor.t" + std::to_string(i)).c_str(), ("Bedroom " + std::to_string(i + 1) + " temperature sensor").c_str(), "temperature", "20.5", "C");
      st("sensor.solar", "Solar power", "power", "2351", "W"); st("sensor.phone", "Phone battery", "battery", "80", "%"); st("sensor.gate", "Gate battery", "battery", "12", "%"); st("binary_sensor.door", "Front door", "door", "off", ""); st("binary_sensor.window", "Kitchen window", "door", "on", "");
      st("weather.home", "Home", "", "sunny", ""); st("climate.lounge", "Lounge", "", "heat", ""); st("binary_sensor.hall", "Hall", "motion", "off", ""); st("sensor.damp", "Cellar", "humidity", "61", "%"); st("light.lamp", "Lamp", "", "on", ""); st("person.a", "Someone", "", "home", "");
      g_web["http://homeassistant.local:8123/api/"] = {200, "{\"message\":\"API running.\"}"}; g_web["http://homeassistant.local:8123/api/states"] = {200, all + "]"};
      haFoundAt = ""; feedGroupsOff = feedItemsOff = "\n"; feedClearSrc('m'); { String why = haLink("homeassistant.local", "TOKEN"); if (why.length()) std::cout << "pages: " << why.s << "\n"; } haOn = "\nsensor.solar\nsensor.phone\nsensor.gate\nbinary_sensor.door\nsensor.t3\n"; haList();
      keep(S, "ha-groups.html"); keep("/feeds/source?src=h&full=1", "ha-groups-full.html"); keep("/feeds/readings?src=h&g=battery", "ha-short.html"); keep("/feeds/readings?src=h&g=temperature", "ha-long.html"); keep("/feeds/readings?src=h&g=temperature&full=1", "ha-long-full.html"); keep("/feeds/reading?i=sensor.t3", "ha-reading.html");
      haKindsGone = "\nair\n"; keep("/feeds/connection?src=h", "ha-connection.html"); server.page("POST", "/feeds/connection", {{"src","h"},{"haUrl","10.9.9.9"},{"haToken",""}}); put("ha-connection-wrong.html", server.lastBody); haKindsGone = "\n"; keep("/feeds", "feeds-ha.html");
      exitNote(); alwaysClock = true; infoPageMs = 10000;
      auto shot = [&](int p, const char* name) { infoPage = p; infoStart = infoBegan = millis(); drawInfo(); keep("/preview.bmp", name); };
      shot(IP_FEED, "panel-ha.bmp");
      for (auto x : {std::make_tuple("ARS", "CHE", 'l'), {"MUN", "NEW", 'h'}, {"LIV", "EVE", 'u'}}) { Match m; strcpy(m.h, std::get<0>(x)); strcpy(m.a, std::get<1>(x)); m.state = std::get<2>(x); m.ko = time(nullptr) - (m.state == 'u' ? -60 : 3000); m.hs = 2; m.as = 1; matches.push_back(m); }
      endInfo(); fbKey = "K"; featFootball = fbOn = true; matches.back().state = 'l'; matches.back().ko = time(nullptr) - 2000; fbAt = time(nullptr); footStart = millis(); drawFootball(); keep("/preview.bmp", "panel-football.bmp"); keep("/", "home-football.html"); goals.push_back({false, matches[0], true}); goalStart = millis(); drawGoal(); keep("/preview.bmp", "panel-goal.bmp"); goals[0].red = true; drawGoal(); keep("/preview.bmp", "panel-red-card.bmp"); goals.clear(); goalOn = false; matches.clear(); fbKey = ""; featFootball = fbOn = false; footShow = false;
      useHa = false; haLinked = false; haForget(); }
    // Show what's playing: the Home page with its button, and the panel
    { exitNote(); long now = (long)time(nullptr);
      auto sp = [&](const char* id, const std::string& b) { mqtt.inject(std::string("mintyserver/feed/turbodmd/") + id, "{" + b + ",\"ts\":" + std::to_string(now) + ",\"stale_after_s\":120}"); };
      sp("spotify.track", "\"text\":\"BLUE MONDAY\""); sp("spotify.artist", "\"text\":\"NEW ORDER\""); sp("spotify.playing", "\"text\":\"PLAYING\",\"value\":1"); sp("spotify.progress", "\"text\":\"3:03/7:29\",\"value\":183,\"max\":449");
      server.page("GET", "/"); put("home-playing.html", server.lastBody);
      server.page("POST", "/playing", {{"a","show"}}); tick(100); server.page("GET", "/preview.bmp"); put("playing.bmp", server.lastBody);
      server.page("GET", "/"); put("home-stop.html", server.lastBody); stopPlaying(); }
    { const char* cv[][5] = {{"clock-run.bmp","1","run","18","red"},{"clock-fire.bmp","0","bold","18","fire"},{"clock-traffic.bmp","1","arcade","16","traffic"},{"clock-meadow.bmp","0","terminal","32","meadow"}};
      for (auto& x : cv) { server.page("GET", "/display/clock/preview.bmp", {{"h",x[1]},{"f",x[2]},{"z",x[3]},{"c",x[4]}}); put(x[0], server.lastBody); } }
    exitNote(); clock24 = false; drawClock(); server.page("GET", "/preview.bmp"); put("clock-12h.bmp", server.lastBody); clock24 = true; drawClock(); server.page("GET", "/preview.bmp"); put("clock-24h.bmp", server.lastBody);
    insertCard("/tmp/rb/synth.img"); for (auto& x : {std::pair<const char*, const char*>{"/files", "files"}, {"/files/animations", "files-animations"}, {"/settings", "settings"}}) { server.page("GET", x.first); put(std::string(x.second) + ".html", server.lastBody); }
    // the fonts page's pictures, a panel test, and the panel while the Wi-Fi is set up (TD_FONT=glcdfont.c gives real letters)
    { const char* fp[][3] = {{"font-classic.bmp","CLASSIC","classic"},{"font-arcade.bmp","Arcade","arcade"},{"font-silkscreen.bmp","Silkscreen","silkscreen"},{"font-terminal.bmp","Terminal","terminal"}};
      for (auto& x : fp) { server.page("GET", "/message/preview.bmp", {{"t",x[1]},{"f",x[2]},{"z","medium"},{"c","amber"}}); put(x[0], server.lastBody); }
      for (const char* f : {"run", "bold"}) { server.page("GET", "/display/clock/preview.bmp", {{"h","1"},{"f",f},{"z","18"},{"c","amber"}}); put(std::string("font-") + f + ".bmp", server.lastBody); } }
    server.page("GET", "/settings/tests", {{"t","vertical"}}); put("settings-tests-vertical.html", server.lastBody);
    { static uint8_t letters[1280]; int k = 0;
      if (const char* fn = getenv("TD_FONT")) if (FILE* f = fopen(fn, "r")) { char l[256]; bool in = false; while (fgets(l, sizeof(l), f)) { if (strstr(l, "font[]")) in = true; for (char* p = l; in && (p = strstr(p, "0x")) && k < 1280; p += 4) letters[k++] = strtol(p, nullptr, 16); } fclose(f); }
      if (k == 1280) canvas.font = letters;
      hostName = "turbodmd"; for (int i = 0; i < 4; i++) { drawSetupStep(i); server.page("GET", "/preview.bmp"); put("setup-step-" + std::to_string(i + 1) + ".bmp", server.lastBody); }
      showConnected(); server.page("GET", "/preview.bmp"); put("setup-connected.bmp", server.lastBody); testActive = false; }
    server.authOk = false; server.page("GET", "/login"); put("login.html", server.lastBody);
    server.page("POST", "/login", {{"password","nope"}}); put("login-wrong.html", server.lastBody);
    apMode = true; server.page("GET", "/setup"); put("setup.html", server.lastBody); apMode = false; server.authOk = true;    sendInstalling("2.2.1"); put("installing.html", server.lastBody);
    server.page("GET", "/family.css"); put("family.css", server.lastBody); server.page("GET", "/tabs.js"); put("tabs.js", server.lastBody); server.page("GET", "/logo.png"); put("logo.png", server.lastBody); server.page("GET", "/by.png"); put("by.png", server.lastBody);
    server.page("GET", "/icon-192.png"); put("icon-192.png", server.lastBody);
  }
  std::cout << (fails ? "FAILURES: " : "ALL PASSED ") << fails << "\n";
  return fails != 0;
}
