#pragma once
#include "serial_log.h"
// On-screen Wi-Fi setup (setup mode): scan, pick a network, type the password on a touch
// keyboard and connect. The hotspot + QR page (web setup from a phone) is started only
// when the "phone" button is pressed. Header-only; included once by main.cpp.
#include <WiFi.h>
#include <esp_wifi.h>
#include "network_diagnostics.h"

namespace wifiSetup {
enum class Mode : uint8_t { Language, List, Keyboard, Connecting, Result, Qr };
enum class Field : uint8_t { Ssid, Password };
constexpr int MAX_NETWORKS = 24;
struct Network {
  char ssid[33];
  int8_t rssi;
  bool secure;
  uint8_t channel;
  uint8_t bssid[6];
};
static Mode mode = Mode::List;
static Network networks[MAX_NETWORKS];
static int networkCount = 0, listPage = 0;
static bool scanning = false, scanned = false;
static Field field = Field::Password;
static char ssid[33] = "", password[64] = "";
static bool secure = true, reveal = false;
static uint8_t layer = 0;  // 0 lower, 1 upper, 2 symbols, 3 more symbols
static uint32_t connectStarted = 0, resultAt = 0, touchedAt = 0;
static volatile uint8_t lastReason = 0;
static volatile uint8_t authFailures = 0;
static bool success = false, languageChosen = false;
static const char *resultKey = "";
// The network picked from the scan list: connecting straight to its channel and BSSID.
static uint8_t chosenChannel = 0, chosenBssid[6] = {};
static bool chosenFromScan = false;
static esp_err_t connectError = ESP_OK;
static uint32_t connectTriedAt = 0, statusLoggedAt = 0;
static bool hotspot = false;
static bool finished = false;  // joined on the screen: main.cpp switches to normal mode

// The Oriel-setup hotspot (phone setup) runs only while the QR page is shown.
inline bool hotspotOn() { return hotspot; }
inline void startHotspot() {
  if (hotspot) return;
  WiFi.mode(WIFI_AP_STA);
  const bool ok = WiFi.softAP("Oriel-setup");
  captiveDns.setErrorReplyCode(DNSReplyCode::NoError);
  captiveDns.start(53, "*", WiFi.softAPIP());
  hotspot = true;
  logOut.printf("WIFI_SETUP_HOTSPOT on ok=%d ip=%s\n", ok, WiFi.softAPIP().toString().c_str());
}
inline void stopHotspot() {
  if (!hotspot) return;
  captiveDns.stop();
  WiFi.softAPdisconnect(true);
  WiFi.mode(WIFI_STA);
  hotspot = false;
  logOut.println("WIFI_SETUP_HOTSPOT off");
}

// ---- Layout -----------------------------------------------------------------------
inline int width(bool vertical) { return vertical ? 240 : 320; }
inline int height(bool vertical) { return vertical ? 320 : 240; }
constexpr int HEADER = 36, BAR = 38, ROW = 32;
inline int listRows(bool vertical) { return (height(vertical) - HEADER - BAR) / ROW; }
inline int entries() { return networkCount + 1; }  // + "other network"
inline int pages(bool vertical) { return max(1, (entries() + listRows(vertical) - 1) / listRows(vertical)); }
constexpr int FIELD_BOTTOM = 56;
inline int keyRowHeight(bool vertical) { return (height(vertical) - FIELD_BOTTOM) / 4; }

// Key codes: printable ASCII, or one of these.
enum : char { BACKSPACE = 1, SHIFT = 2, LAYER = 3, SPACE = 4, REVEAL = 5, CANCEL = 6, OK = 7 };
static const char *const layers[4][3] = {
    {"qwertyuiop", "asdfghjkl\x01", "\x02zxcvbnm.-"},
    {"QWERTYUIOP", "ASDFGHJKL\x01", "\x02ZXCVBNM_@"},
    {"1234567890", "!@#$%^&*(\x01", "\x02)-_=+?/:;"},
    {"[]{}<>~`|\\", ",.'\"!@#$%\x01", "\x02;:?/_-+=*"}};
// Bottom row: layer switch, space (3 wide), reveal, cancel (2 wide), connect (2 wide).
static const char bottomKeys[] = {LAYER, SPACE, SPACE, SPACE, REVEAL, CANCEL, CANCEL, OK, OK, OK};

inline void onEvent(arduino_event_id_t event, arduino_event_info_t info) {
  if (event == ARDUINO_EVENT_WIFI_STA_CONNECTED || event == ARDUINO_EVENT_WIFI_STA_GOT_IP ||
      event == ARDUINO_EVENT_WIFI_STA_START || event == ARDUINO_EVENT_WIFI_STA_STOP)
    logOut.printf("WIFI_EVENT %s\n", WiFi.eventName(event));
  if (event == ARDUINO_EVENT_WIFI_STA_CONNECTED) networkDiagnostics::request(networkDiagnostics::NOTE_ASSOCIATED);
  if (event == ARDUINO_EVENT_WIFI_STA_GOT_IP) networkDiagnostics::request(networkDiagnostics::NOTE_GOT_IP);
  if (event != ARDUINO_EVENT_WIFI_STA_DISCONNECTED) return;
  lastReason = info.wifi_sta_disconnected.reason;
  logOut.printf("WIFI_EVENT STA_DISCONNECTED reason=%u (%s)\n", unsigned(lastReason),
                WiFi.disconnectReasonName(wifi_err_reason_t(lastReason)));
  if (lastReason == WIFI_REASON_AUTH_FAIL || lastReason == WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT ||
      lastReason == WIFI_REASON_HANDSHAKE_TIMEOUT || lastReason == WIFI_REASON_MIC_FAILURE)
    ++authFailures;
}

inline void startScan() {
  if (scanning) return;
  WiFi.scanDelete();
  scanning = WiFi.scanNetworks(true, false) == WIFI_SCAN_RUNNING;
  if (!scanning) scanned = true;
}
constexpr int LANGUAGES = sizeof(i18n::codes) / sizeof(i18n::codes[0]);
// Language grid: 2 x 4 in landscape, 1 x 7 in portrait, below the header.
inline int languageAt(int x, int y, bool vertical) {
  if (y < HEADER) return -1;
  const int columns = vertical ? 1 : 2, rows = (LANGUAGES + columns - 1) / columns;
  const int row = (y - HEADER) * rows / (height(vertical) - HEADER), column = x * columns / width(vertical);
  const int index = row * columns + column;
  return index < LANGUAGES ? index : -1;
}
// Called when setup mode starts: the language comes first (preselected: the saved one).
inline void hookEvents(){static bool hooked=false;if(!hooked){WiFi.onEvent(onEvent);hooked=true;}}
inline void begin() {
  hookEvents();
  const int saved = i18n::index(displaySettings.language);
  if (saved >= 0) setupLocale = saved;
  mode = Mode::Language;
  listPage = 0;
  finished = false;
  // Joined the saved network but still waiting for an address: a scan would take the radio
  // off the channel and lose DHCP replies. The list is scanned when the user asks for it.
  if (!networkDiagnostics::associated()) startScan();
}
// Joined on the screen and the result has been shown: time to leave setup mode.
inline bool done() { return finished; }
inline const char *joinedSsid() { return ssid; }
inline const char *joinedPassword() { return secure ? password : ""; }
// True while somebody is using the touch setup (the saved-network retry waits then).
inline bool busy(uint32_t now) {
  return mode == Mode::Connecting || (mode != Mode::Qr && touchedAt && uint32_t(now - touchedAt) < 180000UL);
}
inline bool qr() { return mode == Mode::Qr; }

inline void collect(int found) {
  networkCount = 0;
  for (int i = 0; i < found && networkCount < MAX_NETWORKS; ++i) {
    const String name = WiFi.SSID(i);
    if (name.isEmpty() || name.length() > 32) continue;
    bool duplicate = false;
    for (int j = 0; j < networkCount && !duplicate; ++j) duplicate = name == networks[j].ssid;
    if (duplicate) continue;  // results come strongest first
    Network &n = networks[networkCount++];
    strlcpy(n.ssid, name.c_str(), sizeof(n.ssid));
    n.rssi = constrain(WiFi.RSSI(i), -127, 0);
    n.secure = WiFi.encryptionType(i) != WIFI_AUTH_OPEN;
    n.channel = uint8_t(WiFi.channel(i));
    const uint8_t *bssid = WiFi.BSSID(i);
    if (bssid) memcpy(n.bssid, bssid, 6); else memset(n.bssid, 0, 6);
  }
  logOut.printf("WIFI_SETUP_SCAN found=%d listed=%d\n", found, networkCount);
  // Strongest first (scan results usually are, but not always).
  for (int i = 1; i < networkCount; ++i)
    for (int j = i; j > 0 && networks[j].rssi > networks[j - 1].rssi; --j) std::swap(networks[j], networks[j - 1]);
  WiFi.scanDelete();
}

inline void connect() {
  if (scanning) {  // a scan still running makes the connection attempt fail
    esp_wifi_scan_stop();
    WiFi.scanDelete();
    scanning = false;
  }
  if (!(WiFi.getMode() & WIFI_MODE_STA)) WiFi.mode(WIFI_STA);
  WiFi.disconnect(false, false);
  delay(50);
  lastReason = 0;
  authFailures = 0;
  networkDiagnostics::watchTraffic();
  networkDiagnostics::resetTraffic();
  const bool direct = chosenFromScan && chosenChannel;
  logOut.printf("WIFI_SETUP_CONNECT ssid=\"%s\" secure=%d pass_len=%u channel=%u mode=%d hotspot=%d\n", ssid,
                secure, unsigned(secure ? strlen(password) : 0), unsigned(direct ? chosenChannel : 0),
                int(WiFi.getMode()), hotspot);
  const wl_status_t begun = WiFi.begin(ssid, secure ? password : nullptr, direct ? chosenChannel : 0,
                                       direct ? chosenBssid : nullptr, false);
  connectError = esp_wifi_connect();
  logOut.printf("WIFI_SETUP_BEGIN status=%d esp_wifi_connect=%s\n", int(begun), esp_err_to_name(connectError));
  networkDiagnostics::report("setup-begin");
  connectStarted = connectTriedAt = statusLoggedAt = millis();
  mode = Mode::Connecting;
}
inline void fail(const char *key) {
  logOut.printf("WIFI_SETUP_FAILED %s status=%d reason=%u auth_failures=%u\n", key, int(WiFi.status()),
                unsigned(lastReason), unsigned(authFailures));
  networkDiagnostics::report("setup-failed");
  WiFi.disconnect(false, false);  // stop retrying
  success = false;
  resultKey = key;
  resultAt = millis();
  mode = Mode::Result;
}

// Once per loop in setup mode. Returns true when the screen should redraw.
inline bool tick(uint32_t now) {
  if (scanning) {
    const int found = WiFi.scanComplete();
    if (found == WIFI_SCAN_RUNNING) return false;
    scanning = false;
    scanned = true;
    if (found > 0) collect(found);
    else networkCount = 0;
    listPage = 0;
    return mode == Mode::List;
  }
  if (mode == Mode::Connecting) {
    if (WiFi.status() == WL_CONNECTED) {
      // Keep the network (and the language picked here); main.cpp then switches to normal mode.
      prefs.putString("ssid", ssid);
      prefs.putString("password", secure ? password : "");
      {  // the language picked before setup becomes the device language
        DisplaySettings next = displaySettings;
        strlcpy(next.language, i18n::codes[setupLocale], sizeof(next.language));
        persistDisplaySettings(next);
        displaySettings = next;  // no restart follows: the running settings change too
      }
      success = true;
      resultKey = "setup.connected";
      resultAt = now;
      mode = Mode::Result;
      logOut.printf("WIFI_SETUP_CONNECTED ssid=%s ip=%s\n", ssid, WiFi.localIP().toString().c_str());
      return true;
    }
    if (authFailures >= 2) { fail("setup.badPassword"); return true; }
    const uint32_t elapsed = now - connectStarted;
    if (uint32_t(now - statusLoggedAt) >= 2000) {
      statusLoggedAt = now;
      char radio[64], frames[96];
      networkDiagnostics::link(radio, sizeof(radio));
      networkDiagnostics::trafficText(frames, sizeof(frames));
      logOut.printf("WIFI_SETUP_WAIT %us status=%d reason=%u%s%s heap=%u\n", unsigned(elapsed / 1000),
                    int(WiFi.status()), unsigned(lastReason), radio, frames, unsigned(ESP.getFreeHeap()));
    }
    // The connect call was refused (e.g. the driver was busy): try again every 3 seconds.
    if (connectError != ESP_OK && uint32_t(now - connectTriedAt) >= 3000) {
      connectTriedAt = now;
      connectError = esp_wifi_connect();
      logOut.printf("WIFI_SETUP_RETRY esp_wifi_connect=%s\n", esp_err_to_name(connectError));
    }
    if (elapsed > 8000 && lastReason == WIFI_REASON_NO_AP_FOUND) { fail("setup.notFound"); return true; }
    if (elapsed > 60000) {
      fail(lastReason == WIFI_REASON_NO_AP_FOUND ? "setup.notFound" : authFailures ? "setup.badPassword" : "setup.timeout");
      return true;
    }
    static uint32_t phase = 0;
    if (phase != now / 400) { phase = now / 400; return true; }  // progress dots
  }
  // The connection (and its DHCP lease) is kept: main.cpp leaves setup mode without a restart.
  if (mode == Mode::Result && success && !finished && uint32_t(now - resultAt) > 1800) {
    finished = true;
    return true;
  }
  return false;
}

inline void openKeyboard(Field which) {
  field = which;
  layer = 0;
  reveal = which == Field::Ssid;
  mode = Mode::Keyboard;
}
inline char keyAt(int x, int y, bool vertical) {
  if (y < FIELD_BOTTOM) return 0;
  const int row = min(3, (y - FIELD_BOTTOM) / keyRowHeight(vertical));
  const int column = min(9, x * 10 / width(vertical));
  return row < 3 ? layers[layer][row][column] : bottomKeys[column];
}
inline void press(char key) {
  char *text = field == Field::Ssid ? ssid : password;
  const size_t limit = field == Field::Ssid ? 32 : 63, n = strlen(text);
  switch (key) {
    case BACKSPACE: if (n) text[n - 1] = 0; break;
    case SHIFT: layer = layer == 0 ? 1 : layer == 1 ? 0 : layer == 2 ? 3 : 2; break;
    case LAYER: layer = layer < 2 ? 2 : 0; break;
    case REVEAL: reveal = !reveal; break;
    case CANCEL: mode = Mode::List; break;
    case SPACE: if (n < limit) { text[n] = ' '; text[n + 1] = 0; } break;
    case OK:
      if (field == Field::Ssid) {
        if (!n) return;
        secure = true;
        password[0] = 0;
        openKeyboard(Field::Password);
      } else if (!secure || n >= 8) {
        connect();
      }
      break;
    default:
      if (key >= 32 && n < limit) { text[n] = key; text[n + 1] = 0; }
      if (layer == 1) layer = 0;  // one capital, as on phones
  }
}

// Touch in setup mode (screen coordinates of the current orientation).
inline void touch(int x, int y, bool vertical, uint32_t now) {
  touchedAt = now;
  const int w = width(vertical), h = height(vertical);
  if (mode == Mode::Qr) {
    if (y < 40 && x >= w - 96) { stopHotspot(); mode = Mode::List; startScan(); }
    else nextSetupLanguage();
    return;
  }
  if (mode == Mode::Language) {
    const int index = languageAt(x, y, vertical);
    if (index < 0) return;
    setupLocale = index;
    languageChosen = true;
    mode = Mode::List;
    if (!scanned && !scanning) startScan();  // skipped at start while waiting for an address
    return;
  }
  if (mode == Mode::List) {
    if (y < HEADER) {
      if (x >= w - 40) mode = Mode::Language;  // 文A: back to the language list
      else if (x >= w - 80) startScan();                                                 // refresh
      else if (x >= w - 136) { startHotspot(); mode = Mode::Qr; setupLanguageAt = now; }  // phone
      return;
    }
    if (y >= h - BAR) {
      if (x < w / 3) listPage = max(0, listPage - 1);
      else if (x >= w * 2 / 3) listPage = min(pages(vertical) - 1, listPage + 1);
      return;
    }
    if (scanning) return;
    const int index = listPage * listRows(vertical) + (y - HEADER) / ROW;
    if ((y - HEADER) / ROW >= listRows(vertical) || index >= entries()) return;
    if (index == networkCount) {  // hidden network: type its name first
      ssid[0] = 0;
      chosenFromScan = false;
      openKeyboard(Field::Ssid);
      return;
    }
    strlcpy(ssid, networks[index].ssid, sizeof(ssid));
    secure = networks[index].secure;
    chosenFromScan = true;
    chosenChannel = networks[index].channel;
    memcpy(chosenBssid, networks[index].bssid, 6);
    password[0] = 0;
    if (secure) openKeyboard(Field::Password);
    else connect();
    return;
  }
  if (mode == Mode::Keyboard) {
    const char key = keyAt(x, y, vertical);
    if (key) press(key);
    return;
  }
  if (mode == Mode::Result && !success) {
    if (y >= h - 70) {
      if (x < w / 2) mode = Mode::List;
      else openKeyboard(secure ? Field::Password : Field::Ssid);
    }
  }
}

// ---- Drawing ----------------------------------------------------------------------
// SSIDs and passwords can hold any character: draw them with efontCN (ASCII + CJK).
inline void raw(lgfx::LGFX_Sprite &b, const char *value, int x, int y, int w, int size, uint32_t ink, uint32_t bg,
                bool center = false, bool keepEnd = false) {
  // 16 px is drawn with the 14 px efont, centred in the same box: efontCN_16 alone costs
  // about 318 KB of flash, which the firmware does not have.
  if (size >= 16 && size < 24) { y += (size - 14) / 2; size = 14; }
  b.setFont(size >= 24 ? &fonts::efontCN_24 : size >= 14 ? &fonts::efontCN_14 : &fonts::efontCN_12);
  b.setTextSize(1);
  String text = value;
  if (keepEnd) {
    while (text.length() > 1 && b.textWidth(text) > w) text = text.substring(1);
  } else if (b.textWidth(text) > w) {
    while (text.length() > 1 && b.textWidth(text + "…") > w) {
      int cut = text.length() - 1;
      while (cut > 0 && (uint8_t(text[cut]) & 0xc0) == 0x80) --cut;
      text = text.substring(0, cut);
    }
    text += "…";
  }
  lcdText::paint(b, text, x, y, w, ink, bg, center);
}
inline void bars(lgfx::LGFX_Sprite &b, int x, int y, int rssi, uint32_t ink, uint32_t dim) {
  const int level = rssi >= -55 ? 4 : rssi >= -67 ? 3 : rssi >= -78 ? 2 : 1;
  for (int i = 0; i < 4; ++i) b.fillRect(x + i * 5, y + 12 - (i + 1) * 3, 3, (i + 1) * 3, i < level ? ink : dim);
}
inline void lock(lgfx::LGFX_Sprite &b, int x, int y, uint32_t ink) {
  b.drawRoundRect(x + 2, y, 7, 8, 3, ink);
  b.fillRect(x, y + 5, 11, 8, ink);
}
inline const char *keyLabel(char key) {
  static char single[2];
  switch (key) {
    case BACKSPACE: return "\xe2\x86\x90";  // ←
    case SHIFT: return layer == 2 ? "#+=" : "123";
    case LAYER: return layer >= 2 ? "ABC" : "123";
    case SPACE: return "";
    case REVEAL: return "";
    case CANCEL: return text("setup.cancel");
    case OK: return text(field == Field::Ssid ? "setup.next" : "setup.connect");
    default: single[0] = key; single[1] = 0; return single;
  }
}

inline void draw(lgfx::LGFX_Sprite &b, bool vertical) {
  const int w = width(vertical), h = height(vertical);
  const uint32_t bg = screenOutput::surface(0x090f18u), panel = screenOutput::surface(0x162235);
  const uint32_t ink = screenOutput::ink(), muted = screenOutput::ink(0x8fa3bb), accent = screenOutput::ink(0x7dd3fc);
  for (int offset = 0; offset < h; offset += ROW_HEIGHT) {
    b.fillSprite(bg);
    auto label = [&](const String &value, int x, int y, int width, int size, uint32_t color, bool center = false) {
      lcdText::draw(b, value, x, y - offset, width, size, color, bg, center);
    };
    auto button = [&](int x, int y, int bw, int bh, const String &value, uint32_t fill, uint32_t color, int size = 14,
                      bool symbol = false) {
      if (y - offset >= ROW_HEIGHT || y + bh - offset <= 0) return;
      b.fillRoundRect(x, y - offset, bw, bh, 7, fill);
      if (symbol) raw(b, value.c_str(), x + 2, y + (bh - size) / 2 - offset, bw - 4, size, color, fill, true);
      else lcdText::draw(b, value, x + 2, y + (bh - size) / 2 - offset, bw - 4, size, color, fill, true);
    };
    if (mode == Mode::Language) {
      label("Language / \xe8\xaf\xad\xe8\xa8\x80", 8, 10, w - 16, 14, ink);  // Language / 语言
      const int columns = vertical ? 1 : 2, rows = (LANGUAGES + columns - 1) / columns;
      for (int i = 0; i < LANGUAGES; ++i) {
        const int r = i / columns, c = i % columns;
        const int x = c * w / columns + 4, y = HEADER + r * (h - HEADER) / rows + 3;
        const int bw = w / columns - 8, bh = (h - HEADER) / rows - 6;
        if (y - offset >= ROW_HEIGHT || y + bh - offset <= 0) continue;
        const bool current = i == setupLocale;
        const uint32_t fill = current ? screenOutput::ink(0x7dd3fc) : panel;
        b.fillRoundRect(x, y - offset, bw, bh, 8, fill);
        lcdText::draw(b, i18n::names[i], x + 4, y + (bh - 14) / 2 - offset, bw - 8, 14, current ? 0x0b1220 : ink, fill, true);
      }
    } else if (mode == Mode::List) {
      label(text("setup.choose"), 8, 10, w - 146, 14, ink);
      button(w - 134, 3, 52, 30, text("setup.phone"), panel, ink, 12);
      button(w - 78, 3, 36, 30, "", panel, accent);  // refresh: drawn below
      if (3 - offset < ROW_HEIGHT && 33 - offset > 0) {
        const int cx = w - 60, cy = 18 - offset;
        b.drawArc(cx, cy, 8, 6, 40, 320, accent);
        b.fillTriangle(cx + 9, cy - 9, cx + 9, cy - 1, cx + 2, cy - 5, accent);
      }
      button(w - 38, 3, 36, 30, "\xe6\x96\x87" "A", panel, ink, 14, true);  // 文A
      const int rows = listRows(vertical);
      if (scanning) label(text("setup.scanning"), 8, HEADER + 14, w - 16, 14, muted, true);
      else {
        for (int r = 0; r < rows; ++r) {
          const int index = listPage * rows + r, y = HEADER + r * ROW;
          if (index >= entries()) break;
          if (y - offset >= ROW_HEIGHT || y + ROW - offset <= 0) continue;
          b.fillRoundRect(4, y + 2 - offset, w - 8, ROW - 4, 6, panel);
          if (index == networkCount) {
            lcdText::draw(b, text("setup.other"), 14, y + 9 - offset, w - 28, 14, accent, panel);
            continue;
          }
          const Network &n = networks[index];
          bars(b, 12, y + 10 - offset, n.rssi, accent, screenOutput::surface(0x2b3a50));
          raw(b, n.ssid, 38, y + 9 - offset, w - 74, 14, ink, panel);
          if (n.secure) lock(b, w - 26, y + 9 - offset, muted);
        }
        if (!networkCount && scanned) label(text("setup.noNetworks"), 8, HEADER + ROW + 10, w - 16, 12, muted, true);
      }
      const int barY = h - BAR + 4;
      button(4, barY, w / 3 - 8, BAR - 8, "", listPage ? panel : bg, ink);
      button(w * 2 / 3 + 4, barY, w / 3 - 8, BAR - 8, "", listPage + 1 < pages(vertical) ? panel : bg, ink);
      const int ay = barY + (BAR - 8) / 2 - offset;
      if (ay > -10 && ay < ROW_HEIGHT + 10) {
        const uint32_t up = listPage ? ink : screenOutput::surface(0x2b3a50);
        const uint32_t down = listPage + 1 < pages(vertical) ? ink : screenOutput::surface(0x2b3a50);
        b.fillTriangle(w / 6, ay - 6, w / 6 - 8, ay + 5, w / 6 + 8, ay + 5, up);
        b.fillTriangle(w * 5 / 6, ay + 6, w * 5 / 6 - 8, ay - 5, w * 5 / 6 + 8, ay - 5, down);
      }
      label(String(listPage + 1) + " / " + pages(vertical), w / 3, barY + 9, w / 3, 12, muted, true);
    } else if (mode == Mode::Keyboard) {
      const bool isSsid = field == Field::Ssid;
      String caption = isSsid ? String(text("setup.ssid")) : String(ssid);
      if (offset < FIELD_BOTTOM) {
        if (isSsid) label(caption, 8, 2, w - 16, 12, muted);
        else raw(b, caption.c_str(), 8, 2 - offset, w - 16, 14, muted, bg);
        b.fillRoundRect(4, 20 - offset, w - 8, 32, 6, panel);
        const char *value = isSsid ? ssid : password;
        String shown = value;
        if (!reveal) { shown = ""; for (size_t i = 0; i < strlen(value); ++i) shown += '*'; }
        shown += '_';
        if (!*value) shown = isSsid ? "_" : String(text("setup.password"));
        raw(b, shown.c_str(), 12, 27 - offset, w - 24, 16, *value ? ink : muted, panel, false, true);
      }
      const int keyH = keyRowHeight(vertical);
      for (int row = 0; row < 4; ++row) {
        const int y = FIELD_BOTTOM + row * keyH;
        if (y - offset >= ROW_HEIGHT || y + keyH - offset <= 0) continue;
        for (int c = 0; c < 10; ++c) {
          const char key = row < 3 ? layers[layer][row][c] : bottomKeys[c];
          if (row == 3 && c > 0 && bottomKeys[c - 1] == key) continue;  // part of a wide key
          int span = 1;
          if (row == 3) while (c + span < 10 && bottomKeys[c + span] == key) ++span;
          const bool special = key < 32;
          const bool okDisabled = key == OK && !isSsid && secure && strlen(password) < 8;
          const uint32_t fill = key == OK ? (okDisabled ? screenOutput::surface(0x2b3a50) : screenOutput::ink(0x34d399))
                              : special ? screenOutput::surface(0x26364b) : panel;
          const uint32_t color = key == OK ? (okDisabled ? muted : 0x0b1220) : ink;
          const int x = c * w / 10 + 2, kw = (c + span) * w / 10 - c * w / 10 - 4;
          b.fillRoundRect(x, y + 2 - offset, kw, keyH - 4, 6, fill);
          const int cx = x + kw / 2, cy = y + keyH / 2 - offset;
          if (key == BACKSPACE) {
            b.drawLine(cx - 8, cy, cx - 3, cy - 5, color); b.drawLine(cx - 8, cy, cx - 3, cy + 5, color);
            b.drawFastHLine(cx - 3, cy - 5, 11, color); b.drawFastHLine(cx - 3, cy + 5, 11, color);
            b.drawFastVLine(cx + 8, cy - 5, 11, color);
            b.drawLine(cx - 1, cy - 2, cx + 4, cy + 2, color); b.drawLine(cx - 1, cy + 2, cx + 4, cy - 2, color);
          } else if (key == SHIFT && layer < 2) {  // arrow; filled for capitals
            if (layer == 1) b.fillTriangle(cx, cy - 8, cx - 7, cy, cx + 7, cy, color);
            else b.drawTriangle(cx, cy - 8, cx - 7, cy, cx + 7, cy, color);
            b.drawRect(cx - 3, cy, 7, 6, color);
            if (layer == 1) b.fillRect(cx - 3, cy, 7, 6, color);
          } else if (key == REVEAL) {  // eye, crossed out while hidden
            b.drawEllipse(cx, cy, 8, 5, color);
            b.fillCircle(cx, cy, 2, color);
            if (!reveal) b.drawLine(cx - 8, cy + 6, cx + 8, cy - 6, color);
          } else if (key == SHIFT || key == LAYER) {
            raw(b, keyLabel(key), x, y + (keyH - 12) / 2 - offset, kw, 12, color, fill, true);
          } else if (special) {
            lcdText::draw(b, keyLabel(key), x + 1, y + (keyH - 14) / 2 - offset, kw - 2, 14, color, fill, true);
          } else {
            raw(b, keyLabel(key), x, y + (keyH - 16) / 2 - offset, kw, 16, color, fill, true);
          }
        }
      }
    } else if (mode == Mode::Connecting) {
      label(text("setup.connecting"), 8, h / 2 - 40, w - 16, 14, ink, true);
      if (offset <= h / 2 && h / 2 - offset < ROW_HEIGHT + 16) raw(b, ssid, 8, h / 2 - 10 - offset, w - 16, 16, accent, bg, true);
      const int dots = (millis() / 400) % 4;
      for (int i = 0; i < 3; ++i) {
        const int cy = h / 2 + 30 - offset;
        if (cy > -6 && cy < ROW_HEIGHT + 6) b.fillCircle(w / 2 - 16 + i * 16, cy, 4, i < dots ? accent : panel);
      }
    } else if (mode == Mode::Result) {
      label(text(success ? "setup.connected" : "setup.failed"), 8, h / 2 - 60, w - 16, 14,
            success ? screenOutput::ink(0x34d399) : screenOutput::warning(), true);
      if (h / 2 - 30 - offset < ROW_HEIGHT && h / 2 - 10 - offset > -20) raw(b, ssid, 8, h / 2 - 30 - offset, w - 16, 16, accent, bg, true);
      if (success) label(WiFi.localIP().toString(), 8, h / 2, w - 16, 14, muted, true);
      else {
        label(text(resultKey), 8, h / 2, w - 16, 14, ink, true);
        button(6, h - 64, w / 2 - 10, 56, text("setup.back"), panel, ink);
        button(w / 2 + 4, h - 64, w / 2 - 10, 56, text("setup.retry"), screenOutput::ink(0x7dd3fc), 0x0b1220);
      }
    }
    screenOutput::present(b, offset);
  }
}
}  // namespace wifiSetup
