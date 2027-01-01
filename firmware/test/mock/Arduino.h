#include <set>
#pragma once
#include <string>
#include <cstring>
#include <cstdio>
#include <cstdint>
#include <cstdlib>
#include <ctime>
#include <cctype>
#include <vector>
#include <functional>
#include <algorithm>
#include <cmath>
#include <map>
using std::min; using std::max;
class String {
 public:
  std::string s;
  String() {}
  String(const char* c) { if (c) s = c; }
  String(const std::string& x) : s(x) {}
  String(char c) : s(1, c) {}
  String(int v) : s(std::to_string(v)) {}
  String(unsigned int v) : s(std::to_string(v)) {}
  String(long v) : s(std::to_string(v)) {}
  String(unsigned long v) : s(std::to_string(v)) {}
  String(unsigned char v) : s(std::to_string((int)v)) {}
  String(long long v) : s(std::to_string(v)) {}
  void toLowerCase() { for (auto& c : s) c = tolower(c); }
  bool endsWith(const String& o) const { return s.size() >= o.s.size() && s.compare(s.size() - o.s.size(), o.s.size(), o.s) == 0; }
  void setCharAt(size_t i, char c) { if (i < s.size()) s[i] = c; }
  bool operator<(const String& o) const { return s < o.s; }
  size_t write(uint8_t c) { s += (char)c; return 1; }
  size_t write(const uint8_t* p, size_t n) { s.append((const char*)p, n); return n; }
  String& operator=(const char* c) { s = c ? c : ""; return *this; }
  const char* c_str() const { return s.c_str(); }
  unsigned length() const { return s.size(); }
  bool concat(const char* c) { s += c; return true; }
  String& operator+=(const String& o) { s += o.s; return *this; }
  String& operator+=(const char* o) { s += o; return *this; }
  String& operator+=(char o) { s += o; return *this; }
  String& operator+=(int o) { s += std::to_string(o); return *this; }
  String& operator+=(unsigned char o) { s += std::to_string((int)o); return *this; }
  bool operator==(const String& o) const { return s == o.s; }
  bool operator==(const char* o) const { return s == o; }
  bool operator!=(const String& o) const { return s != o.s; }
  char operator[](size_t i) const { return s[i]; }
  char& operator[](size_t i) { return s[i]; }
  int lastIndexOf(char c) const { auto p = s.rfind(c); return p == std::string::npos ? -1 : (int)p; }
  int indexOf(char c, int from = 0) const { auto p = s.find(c, from); return p == std::string::npos ? -1 : (int)p; }
  int indexOf(const char* c, int from = 0) const { auto p = s.find(c, from); return p == std::string::npos ? -1 : (int)p; }
  String substring(int a, int b = -1) const { if (b < 0) b = s.size(); return String(s.substr(a, b - a)); }
  long toInt() const { return atol(s.c_str()); }
  void trim() { while (s.size() && isspace(s.back())) s.pop_back(); size_t i = 0; while (i < s.size() && isspace(s[i])) i++; s = s.substr(i); }
  void toUpperCase() { for (auto& c : s) c = toupper(c); }
  bool startsWith(const String& o) const { return s.rfind(o.s, 0) == 0; }
  void replace(const char* a, const char* b) { std::string A(a), B(b); size_t p = 0; while ((p = s.find(A, p)) != std::string::npos) { s.replace(p, A.size(), B); p += B.size(); } }
};
inline String operator+(const String& a, const String& b) { return String(a.s + b.s); }
inline String operator+(const String& a, const char* b) { return String(a.s + b); }
inline String operator+(const char* a, const String& b) { return String(std::string(a) + b.s); }
inline String operator+(const String& a, int b) { return String(a.s + std::to_string(b)); }
#define F(x) (x)
#define PROGMEM
#define pgm_read_byte(p) (*(const uint8_t*)(p))
#define pgm_read_word(p) (*(const uint16_t*)(p))
#define pgm_read_dword(p) (*(const uint32_t*)(p))
extern unsigned long g_millis;
inline unsigned long millis() { return g_millis; }
inline void delay(unsigned long ms) { g_millis += ms; }
inline uint32_t esp_random() { return rand(); }
inline bool isDigit(char c) { return isdigit((unsigned char)c); }
template <class T, class A, class B> T constrain(T v, A lo, B hi) { return v < lo ? lo : v > hi ? hi : v; }
struct SerialT { std::string in, out; void begin(int) {} template <class... A> void printf(const char* f, A... a) {} void print(...) {} void println(...) {}
  int available() { return in.size(); } int read() { if (in.empty()) return -1; int c = (uint8_t)in[0]; in.erase(0, 1); return c; }
  size_t write(const uint8_t* p, size_t n) { out.append((const char*)p, n); return n; } };
extern SerialT Serial;
struct IPAddress { std::string s = "1.2.3.4"; String toString() const { return s; } };
struct WiFiT { bool connected = true; std::string lastSsid; int apOn = 0;
  void mode(int) {} void setHostname(const char*) {} void begin(const char* a, const char*) { lastSsid = a; } void begin() {}
  bool isConnected() { return connected; } IPAddress localIP() { return {}; } void reconnect() {}
  String SSID() { return String("HomeNet"); } String psk() { return String("pw"); } int RSSI() { return -50; }
  String SSID(int i) { return String(i ? "Other" : "HomeNet"); } int RSSI(int) { return -60; } int encryptionType(int) { return 3; } int scanNetworks() { return 2; }
  void macAddress(uint8_t* m) { for (int i = 0; i < 6; i++) m[i] = 0xA0 + i; }
  bool softAP(const char*) { apOn = 1; return true; } bool softAPdisconnect(bool) { apOn = 0; return true; } IPAddress softAPIP() { return {}; } int softAPgetStationNum() { return 0; }
  bool disconnect(bool, bool) { return true; } bool disconnect(bool off) { if (off) connected = false; return true; } };
#define WIFI_AP_STA 3
#define WIFI_AUTH_OPEN 0
#define LOW 0
#define HIGH 1
#define INPUT_PULLUP 2
inline int g_pin0 = HIGH; inline void pinMode(int, int) {} inline int digitalRead(int) { return g_pin0; }
extern WiFiT WiFi;
#define WIFI_STA 1
inline void configTzTime(const char*, const char*, const char*) {}
enum HTTPMethod { HTTP_GET, HTTP_POST };
#include <map>
struct WebServer {
  WebServer(int) {}
  std::map<std::string, std::string> args, headers; int lastCode = 0; std::string lastBody;
  std::map<std::string, std::function<void()>> routes; std::function<void()> nf;
  void on(const char* p, HTTPMethod m, std::function<void()> f) { routes[std::string(m == HTTP_GET ? "GET " : "POST ") + p] = f; }
  void onNotFound(std::function<void()> f) { nf = f; }
  void send(int c, const char*, const String& b) { lastCode = c; lastBody = b.s; }
  void send(int c) { lastCode = c; lastBody = ""; }
  // one page request, as a browser makes it: clears the last reply first
  HTTPMethod curMethod = HTTP_GET; HTTPMethod method() { return curMethod; }
  void page(const char* method, const char* address, std::map<std::string, std::string> a = {}) {      // "/feeds/set?f=2" fills in the arguments too
    std::string path = address; size_t qm = path.find('?');
    if (qm != std::string::npos) { std::string q = path.substr(qm + 1); path = path.substr(0, qm);
      for (size_t i = 0; i < q.size();) { size_t e = q.find('&', i); if (e == std::string::npos) e = q.size(); std::string kv = q.substr(i, e - i); size_t eq = kv.find('='); a[kv.substr(0, eq)] = eq == std::string::npos ? "" : kv.substr(eq + 1); i = e + 1; } }
    curMethod = std::string(method) == "GET" ? HTTP_GET : HTTP_POST; args = a; sent.clear(); lastCode = 0; lastBody = ""; auto it = routes.find(std::string(method) + " " + path); if (it != routes.end()) it->second(); else nf(); }
  String arg(const char* n) { auto it = args.find(n); return it == args.end() ? String("") : String(it->second); }
  bool hasArg(const char* n) { return args.count(n); }
  String header(const char* n) { return String(headers[n]); }
  String hostHeader() { return String(headers["Host"]); }
  void onNotFound_dummy() {}
  bool authOk = true;   // test hook: false = no HTTP Basic sign-in sent
  bool authenticate(const char*, const char*) { return authOk; }
  void requestAuthentication() {}
  std::map<std::string, std::string> sent;   // headers of the last reply
  void sendHeader(const char* n, const char* v) { sent[n] = v; }
  void send_P(int c, const char*, const char* b) { lastCode = c; lastBody = b; }
  void send_P(int c, const char*, const char* b, size_t n) { lastCode = c; lastBody.assign(b, n); }
  void collectHeaders(const char**, int) {}
  std::function<void()> onHandle;   // test hook: stands in for a browser asking for something while the board is busy
  void begin() {} void handleClient() { if (onHandle) { auto f = onHandle; f(); } }
  void request(const char* method, const char* path, const std::string& body, const std::string& key) {
    args.clear(); headers.clear(); args["plain"] = body; if (key.size()) headers["X-Vestaboard-Local-Api-Key"] = key;
    auto it = routes.find(std::string(method) + " " + path); if (it != routes.end()) it->second(); else nf();
  }
};
struct HTTPUpdateServer { void setup(WebServer*, const char*, const char*, const char*) {} };
struct MDNST { std::string found = "0.0.0.0", asked; IPAddress queryHost(const char* h, uint32_t = 2000) { asked = h; return {found}; } void begin(const char*) {} void addService(const char*, const char*, int) {} };
extern MDNST MDNS;
inline std::map<std::string, std::string>& prefStrOverride() { static std::map<std::string, std::string> m; return m; }   // test hook: stored strings
inline std::map<std::string, int>& prefIntOverride() { static std::map<std::string, int> m; return m; }   // test hook: stored numbers and switches (as an older version left them)
inline std::map<std::string, int>& prefPutInt() { static std::map<std::string, int> m; return m; }   // test hook: numbers and switches the firmware saved
inline std::set<std::string>& prefRemoved() { static std::set<std::string> s; return s; }   // test hook: settings the firmware deleted
inline std::map<std::string, std::string>& prefPut() { static std::map<std::string, std::string> m; return m; }   // test hook: strings the firmware saved
struct Preferences {
  void begin(const char*, bool) {} void end() {}
  bool isKey(const char* k) { return prefStrOverride().count(k) || prefIntOverride().count(k); }
  String getString(const char* k, const char* d) { auto& m = prefStrOverride(); auto it = m.find(k); return it != m.end() ? String(it->second.c_str()) : String(d); } int getInt(const char* k, int d) { auto& m = prefIntOverride(); auto it = m.find(k); return it != m.end() ? it->second : d; } bool getBool(const char* k, bool d) { return getInt(k, d ? 1 : 0) != 0; }
  void putString(const char* k, const String& v) { prefPut()[k] = v.s; } void putInt(const char* k, int v) { prefPutInt()[k] = v; } void putBool(const char* k, bool v) { prefPutInt()[k] = v ? 1 : 0; }
  size_t getBytesLength(const char*) { return 0; } size_t getBytes(const char*, void*, size_t) { return 0; } size_t putBytes(const char*, const void*, size_t n) { return n; } bool remove(const char* k) { prefRemoved().insert(k); prefStrOverride().erase(k); prefIntOverride().erase(k); return true; }
};
// ---- networking mocks for v1.2 ----
typedef uint8_t byte;
struct Print { virtual size_t write(uint8_t) = 0; virtual size_t write(const uint8_t* b, size_t n) { for (size_t i = 0; i < n; i++) write(b[i]); return n; } virtual ~Print() {} };
struct Printable { virtual size_t printTo(Print&) const = 0; virtual ~Printable() {} };
struct Stream {
  std::string data; size_t pos = 0;
  void setTimeout(unsigned long) {}
  int read() { return pos < data.size() ? (uint8_t)data[pos++] : -1; }
  int available() { return (int)(data.size() - pos); }
  size_t readBytes(char* b, size_t n) { size_t k = 0; while (k < n && pos < data.size()) b[k++] = data[pos++]; return k; }
  size_t readBytes(uint8_t* b, size_t n) { return readBytes((char*)b, n); }
};
struct WiFiClient {};
struct WiFiClientSecure { void setInsecure() {} void setCACert(const char*) {} };
inline std::map<std::string, std::pair<int, std::string>> g_web;   // url -> (code, body)
inline std::map<std::string, std::string> g_lastHeaders;
#define HTTPC_STRICT_FOLLOW_REDIRECTS 1
#define HTTPC_DISABLE_FOLLOW_REDIRECTS 0
inline std::vector<std::string> g_asked;   // test hook: every address asked for
inline std::string g_lastPostUrl, g_lastPostBody;   // test hook: the last POST (the daily check-in)
inline int g_posts = 0; inline std::string g_retryAfter;
// a task runs at once on the PC, or (g_taskHeld) when the test says so
inline bool g_taskHeld = false; inline std::function<void()> g_task;
#define pdPASS 1
inline int xTaskCreatePinnedToCore(void (*f)(void*), const char*, int, void* p, int, void*, int) { if (g_taskHeld) g_task = [=] { f(p); }; else f(p); return pdPASS; }
inline void vTaskDelete(void*) {}
inline bool g_httpNoSize = false;   // test hook: the server did not say how big the file is
struct HTTPClient {
  std::string url; Stream st;
  void setTimeout(int) {} void setConnectTimeout(int) {} void useHTTP10(bool) {} void setFollowRedirects(int) {} void setUserAgent(const char*) {}
  bool begin(WiFiClient&, const String& u) { url = u.s; return true; } bool begin(WiFiClientSecure&, const String& u) { url = u.s; return true; }
  void addHeader(const char* n, const String& v) { g_lastHeaders[n] = v.s; }
  int POST(const String& body) { g_lastPostUrl = url; g_lastPostBody = body.s; g_posts++; auto it = g_web.find(url); if (it == g_web.end()) return -1; st.data = it->second.second; st.pos = 0; return it->second.first; }
  void collectHeaders(const char**, size_t) {} String header(const char*) { return String(g_retryAfter); } String getString() { return String(st.data); }
  int GET() { g_asked.push_back(url); auto it = g_web.find(url); if (it == g_web.end()) return -1; st.data = it->second.second; st.pos = 0; return it->second.first; }
  Stream& getStream() { return st; } int getSize() { return g_httpNoSize ? -1 : (int)st.data.size(); } void end() {}
  bool connected() { return st.pos < st.data.size(); }
};
struct DNSServer { void start(int, const char*, IPAddress) {} void stop() {} void processNextRequest() {} };
#define UPDATE_SIZE_UNKNOWN 0xFFFFFFFF
struct UpdateT { std::string got; int aborted = 0, ended = 0; bool begin(size_t) { got.clear(); return true; }
  size_t write(uint8_t* b, size_t n) { got.append((const char*)b, n); return n; } void abort() { aborted++; got.clear(); } bool setMD5(const char*) { return true; }
  void onProgress(std::function<void(size_t, size_t)>) {} bool canRoll = true; int rolled = 0; bool canRollBack() { return canRoll; } bool rollBack() { if (!canRoll) return false; rolled++; return true; } size_t writeStream(Stream& s) { got = s.data; return got.size(); } bool end(bool) { ended++; return true; } const char* errorString() { return ""; } };
inline UpdateT Update;
struct PubSubClient {
  bool conn = false; std::map<std::string, std::string> pub; std::function<void(char*, uint8_t*, unsigned)> cb;
  PubSubClient(WiFiClient&) {}
  void setServer(const char*, int) {} bool setBufferSize(int) { return true; } void setSocketTimeout(int) {}
  void setCallback(std::function<void(char*, uint8_t*, unsigned)> f) { cb = f; }
  bool connect(const char*, const char*, int, bool, const char*) { conn = true; return true; }
  bool connect(const char*, const char*, const char*, const char*, int, bool, const char*) { conn = true; return true; }
  bool connected() { return conn; } void disconnect() { conn = false; } bool loop() { return true; } int state() { return 0; }
  std::vector<std::string> subs; bool subscribe(const char* t) { subs.push_back(t); return true; }
  bool publish(const char* t, const char* p, bool = false) { pub[t] = p; return true; }
  void inject(const std::string& t, const std::string& p) { if (!cb) return; std::string tt = t; cb((char*)tt.c_str(), (uint8_t*)p.data(), p.size()); }
};
struct SPIT { void begin(int, int, int, int) {} }; extern SPIT SPI;
inline std::map<std::string, std::string>& g_sdFiles() { static std::map<std::string, std::string> m; return m; }   // test hook: other files on a TurboDMD card
inline std::string g_wifiTxt;   // test hook: what /wifi.txt on the card holds ("" = no such file)
struct File { std::string d; size_t p = 0; explicit operator bool() const { return d.size(); } void close() {} bool available() { return p < d.size(); } int read() { return p < d.size() ? (uint8_t)d[p++] : -1; } String readStringUntil(char) { return ""; }
  int read(uint8_t* b, int n) { int k = 0; while (k < n && p < d.size()) b[k++] = (uint8_t)d[p++]; return k; } uint32_t size() { return d.size(); } void seek(uint32_t) {} };
struct SDT { bool begin(int, SPIT&, int) { return false; } File open(const char* n) { File f; if (!strcmp(n, "/wifi.txt")) f.d = g_wifiTxt; else if (g_sdFiles().count(n)) f.d = g_sdFiles()[n]; return f; } }; extern SDT SD;
struct GFXcanvas8 {
  int w, h; std::vector<uint8_t> b;
  GFXcanvas8(int W, int H) : w(W), h(H), b(W * H) {}
  uint8_t* getBuffer() { return b.data(); }
  void fillScreen(uint8_t c) { std::fill(b.begin(), b.end(), c); }
  void drawPixel(int x, int y, uint8_t c) { if (x >= 0 && y >= 0 && x < w && y < h) b[y * w + x] = c; }
  void drawFastHLine(int x, int y, int l, uint8_t c) { for (int i = 0; i < l; i++) drawPixel(x + i, y, c); }
  void drawRect(int, int, int, int, uint8_t) {}
  void fillRect(int x, int y, int w, int h, uint8_t c) { for (int j = 0; j < h; j++) for (int i = 0; i < w; i++) drawPixel(x + i, y + j, c); }
  int cx = 0, cy = 0, ts = 1, th = 1, tc = 1;
  void setTextSize(int s) { ts = th = s; } void setTextSize(int sx, int sy) { ts = sx; th = sy; }
  void setCursor(int x, int y) { cx = x; cy = y; } void setTextColor(int c) { tc = c; }
  void print(const char* p) {                                        // a block per character, or real letters when a font is given (for pictures)
    for (; *p; p++, cx += 6 * ts) {
      if (*p == ' ') continue;
      if (!font) { fillRect(cx, cy, 5 * ts, 7 * th, tc); continue; }
      for (int c = 0; c < 5; c++) for (int r = 0; r < 8; r++) if (font[(uint8_t)*p * 5 + c] >> r & 1) fillRect(cx + c * ts, cy + r * th, ts, th, tc);
    }
  }
  const uint8_t* font = nullptr;                                     // Adafruit GFX's 5 x 7 letters, five columns each
  void print(const String& s) { print(s.c_str()); } void cp437(bool) {} void setTextWrap(bool) {}
};
struct EspT { int restarts = 0; void restart() { restarts++; } uint32_t getFreeHeap() { return 150000; } uint32_t getMinFreeHeap() { return 120000; } uint32_t getMaxAllocHeap() { return 90000; } }; inline EspT ESP;
enum esp_reset_reason_t { ESP_RST_UNKNOWN, ESP_RST_POWERON, ESP_RST_EXT, ESP_RST_SW, ESP_RST_PANIC, ESP_RST_INT_WDT, ESP_RST_TASK_WDT, ESP_RST_WDT, ESP_RST_DEEPSLEEP, ESP_RST_BROWNOUT };
inline esp_reset_reason_t g_resetReason = ESP_RST_POWERON; inline esp_reset_reason_t esp_reset_reason() { return g_resetReason; }
struct HUB75_I2S_CFG {
  struct i2s_pins { int r1, g1, b1, r2, g2, b2, a, b, c, d, e, lat, oe, clk; };
  enum clk_speed { HZ_8M = 8000000, HZ_10M = 10000000, HZ_16M = 16000000, HZ_20M = 20000000 };
  HUB75_I2S_CFG(int, int, int, i2s_pins) {}
  bool double_buff; clk_speed i2sspeed; bool clkphase; uint8_t latch_blanking;
};
struct MatrixPanel_I2S_DMA {
  uint8_t R[32][128], G[32][128];
  MatrixPanel_I2S_DMA(HUB75_I2S_CFG) {}
  bool begin() { return true; } int bright = -1; void setBrightness8(int b) { bright = b; }
  void drawPixelRGB888(int x, int y, uint8_t r, uint8_t g, uint8_t) { R[y][x] = r; G[y][x] = g; }
  int flips = 0; void flipDMABuffer() { flips++; }
};
