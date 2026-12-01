#pragma once
// Find and add clocks (time zones), weather cities and stocks on the touch screen: type
// with the touch keyboard, then pick a result. Opened from the on-device settings lists
// (localSettings Action::Search); when it closes the settings list shows again.
#include "touch_keyboard.h"

namespace touchSearch {
enum class Mode : uint8_t { Closed, Keyboard, Results, Message };
static Mode mode = Mode::Closed;
static int module = 0;  // 0 clock zones, 1 weather cities, 3 stocks
constexpr int MAX_RESULTS = 24;
struct Result {
  String title, detail;
  int zone = -1;
  tracker::City city;
};
// The result list exists only while the search is open (24 entries, ~3 KB).
static Result *results = nullptr;
static int count = 0, page = 0;
static String message;
static bool messageOk = false, drawPending = false;

inline bool active() { return mode != Mode::Closed; }
inline void close() {
  mode = Mode::Closed;
  count = 0;
  delete[] results;
  results = nullptr;
  localSettings::redraw();
}
inline const char *captionKey() { return module == 0 ? "touch.searchZone" : module == 1 ? "touch.searchCity" : "touch.stockCode"; }
inline void open(int which) {
  module = which;
  touchKeyboard::open(text(captionKey()), "", module == 3 ? 11 : 40, text(module == 3 ? "touch.add" : "touch.search"));
  mode = Mode::Keyboard;
}
inline void show(const String &text, bool ok) {
  message = text;
  messageOk = ok;
  mode = Mode::Message;
}
inline bool contains(const char *haystack, const char *needle) {
  if (!haystack) return false;
  const size_t n = strlen(needle);
  for (const char *p = haystack; *p; ++p)
    if (!strncasecmp(p, needle, n)) return true;
  return false;
}

// ---- Actions ------------------------------------------------------------------------
inline void addZone(int zone) {
  auto next = displaySettings;
  for (int i = 0; i < next.count; ++i)
    if (next.selected[i] == zone) { show(text("touch.exists"), false); return; }
  if (next.count >= MAX_CLOCK_ZONES) { show(text("clock.limit"), false); return; }
  next.selected[next.count] = zone;
  next.colors[next.count] = clockfx::defaultColor(next.count);
  ++next.count;
  if (!localSettings::save(next)) { show(text("err.save"), false); return; }
  resetClockAnimations();
  show(String(text("touch.added")) + " " + zoneName(zone, displaySettings.language), true);
}
inline void addCity(const tracker::City &city) {
  auto config = tracker::config();
  if (config.cityCount >= tracker::MAX_CITIES) { show(text("weather.limit"), false); return; }
  config.cities[config.cityCount++] = city;
  if (!tracker::save(config)) { show(text("err.save"), false); return; }
  show(String(text("touch.added")) + " " + city.city, true);
}
// Stock symbols are checked with the quote source before they are added.
inline void addStock(const char *typed) {
  String code = typed;
  code.trim();
  code.toUpperCase();
  auto config = tracker::config();
  const int market = localSettings::localMarket(config);
  auto &list = config.markets[market];
  if (list.count >= tracker::MAX_STOCKS) { show(text("stocks.limit"), false); return; }
  for (int i = 0; i < list.count; ++i)
    if (code == list.symbols[i]) { show(text("touch.exists"), false); return; }
  String body, error;
  if (!tracker::lookup(market, code.c_str(), body, error)) { show(tracker::errorText(error.c_str(), displaySettings.language), false); return; }
  // Yahoo: JSON with a "meta" object; Tencent: v_xxx="1~name~...". Empty means unknown.
  String name;
  bool found = false;
  const int meta = body.indexOf("\"meta\"");
  if (meta >= 0) {
    found = true;
    const int key = body.indexOf("\"shortName\":\"", meta);
    if (key >= 0) {
      const int start = key + 13, end = body.indexOf('"', start);
      if (end > start) name = body.substring(start, end);
    }
  } else {
    const int quote = body.indexOf("=\"");
    found = quote >= 0 && quote + 2 < int(body.length()) && body[quote + 2] != '"';
  }
  if (!found) { show(text("stocks.lookupFailed"), false); return; }
  std::unique_ptr<tracker::MarketNames[]> held(new (std::nothrow) tracker::MarketNames[stocks::MARKET_COUNT]);
  if (!held) { show(text("status.errMemory"), false); return; }
  tracker::MarketNames *names = held.get();
  tracker::allNames(names);
  strlcpy(list.symbols[list.count], code.c_str(), sizeof(list.symbols[0]));
  tracker::copyName(names[market].names[list.count], name.c_str());  // CJK names come from the web page
  ++list.count;
  list.enabled = true;
  if (!tracker::save(config, names)) { show(text("err.save"), false); return; }
  show(String(text("touch.added")) + " " + code, true);
}
inline void search() {
  const char *query = touchKeyboard::value;
  count = page = 0;
  if (module == 3) { addStock(query); return; }
  if (!results) results = new (std::nothrow) Result[MAX_RESULTS];
  if (!results) { show(text("status.errMemory"), false); return; }
  if (module == 0) {
    for (int i = 0; i < zoneCount && count < MAX_RESULTS; ++i) {
      if (!contains(zones[i].en, query) && !contains(zones[i].id, query)) continue;
      results[count].title = zoneName(i, displaySettings.language);
      results[count].detail = zones[i].id;
      results[count].zone = i;
      ++count;
    }
  } else {
    std::unique_ptr<tracker::Place[]> held(new (std::nothrow) tracker::Place[8]);  // only while searching
    if (!held) { show(text("status.errMemory"), false); return; }
    tracker::Place *places = held.get();
    String error;
    const int found = tracker::searchCities(query, displaySettings.language, places, 8, error);
    if (found < 0) { show(tracker::errorText(error.c_str(), displaySettings.language), false); return; }
    for (int i = 0; i < found; ++i) {
      results[count].title = places[i].city.city;
      results[count].detail = places[i].detail;
      results[count].city = places[i].city;
      ++count;
    }
  }
  if (!count) { show(text("button.noResults"), false); return; }
  mode = Mode::Results;
}

// ---- Layout -------------------------------------------------------------------------
constexpr int HEADER = 36, BAR = 38, ROW = 40;
inline int rows(bool v) { return ((v ? 296 : 222) - HEADER - BAR) / ROW; }
inline int pages(bool v) { return max(1, (count + rows(v) - 1) / rows(v)); }

inline void touch(int x, int y, bool v) {
  const int w = v ? 240 : 320, h = v ? 296 : 222;
  if (mode == Mode::Keyboard) {
    const auto result = touchKeyboard::touch(x, y, v);
    if (result == touchKeyboard::CANCELLED) close();
    else if (result == touchKeyboard::DONE) {
      if (module == 1 || module == 3) {  // network lookups block for a moment: say so first
        message = text("touch.searching");
        messageOk = true;
        mode = Mode::Message;
        drawPending = true;
        return;
      }
      search();
    }
    return;
  }
  if (mode == Mode::Message) {
    if (messageOk && message != text("touch.searching")) close();
    else if (!messageOk) mode = Mode::Keyboard;
    return;
  }
  if (mode == Mode::Results) {
    if (y < HEADER) {
      if (x < 64) mode = Mode::Keyboard;
      return;
    }
    if (y >= h - BAR) {
      if (x < w / 3) page = max(0, page - 1);
      else if (x >= w * 2 / 3) page = min(pages(v) - 1, page + 1);
      return;
    }
    const int i = page * rows(v) + (y - HEADER) / ROW;
    if ((y - HEADER) / ROW >= rows(v) || i >= count) return;
    if (module == 0) addZone(results[i].zone);
    else addCity(results[i].city);
  }
}
// The "searching" message is drawn first; the blocking lookup runs on the next loop.
inline bool tick() {
  if (!drawPending) return false;
  drawPending = false;
  search();
  return true;
}

inline void draw(lgfx::LGFX_Sprite &b, bool v) {
  if (mode == Mode::Keyboard) { touchKeyboard::draw(b, v); return; }
  const int w = v ? 240 : 320, h = v ? 296 : 222;
  const uint32_t bg = screenOutput::background(), panel = screenOutput::surface(0x162235);
  const uint32_t ink = screenOutput::ink(), muted = screenOutput::ink(0x8fa3bb), accent = screenOutput::ink(0x7dd3fc);
  for (int offset = 0; offset < h; offset += ROW_HEIGHT) {
    tracker::rowStart(b);
    if (mode == Mode::Message) {
      lcdText::draw(b, message, 12, h / 2 - 20 - offset, w - 24, 14,
                    messageOk ? screenOutput::ink(0x34d399) : screenOutput::warning(), bg, true);
      if (message != text("touch.searching"))
        lcdText::draw(b, text("touch.tapToContinue"), 12, h / 2 + 10 - offset, w - 24, 12, muted, bg, true);
    } else {
      if (offset < HEADER) {
        b.fillRoundRect(4, 3 - offset, 56, 30, 8, panel);
        b.fillTriangle(26, 18 - offset, 36, 11 - offset, 36, 25 - offset, accent);
        touchKeyboard::raw(b, touchKeyboard::value, 68, 10 - offset, w - 76, 14, ink, bg);
      }
      for (int r = 0; r < rows(v); ++r) {
        const int i = page * rows(v) + r, y = HEADER + r * ROW;
        if (i >= count) break;
        if (y - offset >= ROW_HEIGHT || y + ROW - offset <= 0) continue;
        b.fillRoundRect(4, y + 2 - offset, w - 8, ROW - 4, 6, panel);
        touchKeyboard::raw(b, results[i].title.c_str(), 12, y + 5 - offset, w - 24, 14, ink, panel);
        touchKeyboard::raw(b, results[i].detail.c_str(), 12, y + 22 - offset, w - 24, 12, muted, panel);
      }
      const int barY = h - BAR + 4, ay = barY + (BAR - 8) / 2 - offset;
      if (ay > -12 && ay < ROW_HEIGHT + 12) {
        b.fillRoundRect(4, barY - offset, w / 3 - 8, BAR - 8, 7, page ? panel : bg);
        b.fillRoundRect(w * 2 / 3 + 4, barY - offset, w / 3 - 8, BAR - 8, 7, page + 1 < pages(v) ? panel : bg);
        b.fillTriangle(w / 6, ay - 6, w / 6 - 8, ay + 5, w / 6 + 8, ay + 5, page ? ink : panel);
        b.fillTriangle(w * 5 / 6, ay + 6, w * 5 / 6 - 8, ay - 5, w * 5 / 6 + 8, ay - 5, page + 1 < pages(v) ? ink : panel);
        lcdText::draw(b, String(page + 1) + " / " + pages(v), w / 3, barY + 9 - offset, w / 3, 12, muted, bg, true);
      }
    }
    screenOutput::present(b, offset);
  }
}
}  // namespace touchSearch
void openSearch(int which) { touchSearch::open(which); }
