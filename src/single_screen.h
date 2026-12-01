#pragma once
// Single-screen view: four cells, each showing one thing. Landscape 2 x 2 (160 x 111),
// portrait four rows (240 x 74). Tapping a cell opens that page full size; five seconds
// after the last touch the single screen returns.
#include <stdint.h>
#include <string.h>

namespace singleView {
enum Kind : uint8_t { CLOCK, WEATHER, CALENDAR, ALARM, AIR, DATE, TIMER, BITCOIN, STOCKS, KINDS };
static const char *const kinds[KINDS] = {"clock", "weather", "calendar", "alarm", "air", "date", "timer", "bitcoin", "stocks"};
constexpr int CELLS = 4;
constexpr uint32_t RETURN_MS = 5000;
struct Cell {
  uint8_t kind, index;  // index: time zone (clock), city (weather, air), currency (bitcoin), stock page
  Cell(int k = CLOCK, int i = 0) : kind(k), index(i) {}
};
struct Settings {
  Cell cells[CELLS];
  // Top left time zone and clock, top right weather, bottom left calendar, bottom right alarm.
  Settings() { cells[0] = Cell(CLOCK); cells[1] = Cell(WEATHER); cells[2] = Cell(CALENDAR); cells[3] = Cell(ALARM); }
};
inline int kindIndex(const char *name) {
  for (int i = 0; name && i < KINDS; ++i)
    if (!strcmp(name, kinds[i])) return i;
  return -1;
}
// Kinds with a choice of zone / city / currency / stock page.
inline bool indexed(int kind) { return kind == CLOCK || kind == WEATHER || kind == AIR || kind == BITCOIN || kind == STOCKS; }

struct Rect { int x, y, w, h; };
inline Rect cell(int i, bool portrait) {
  if (portrait) return {0, i * 74, 240, 74};
  return {(i % 2) * 160, (i / 2) * 111, 160, 111};
}
inline int hit(int x, int y, bool portrait) {
  for (int i = 0; i < CELLS; ++i) {
    const Rect r = cell(i, portrait);
    if (x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h) return i;
  }
  return -1;
}
// The full page a cell opens: page number and group (clock page of the zone, weather /
// air city, calendar today, next alarm, timer, calendar month for the date).
struct Target { int page, group; };
inline Target target(const Cell &c, int clocksPerPage) {
  switch (c.kind) {
    case CLOCK: return {0, c.index / (clocksPerPage > 0 ? clocksPerPage : 3)};
    case WEATHER: return {3, c.index};
    case CALENDAR: return {10, 0};
    case ALARM: return {7, 0};
    case AIR: return {11, c.index};
    case DATE: return {10, 1};
    case BITCOIN: return {1, c.index};
    case STOCKS: return {2, c.index};
    default: return {7, 1};
  }
}

#ifdef ARDUINOJSON_VERSION
inline bool read(JsonVariantConst value, Settings &out) {
  if (!value.is<JsonArrayConst>() || value.size() != CELLS) return false;
  Settings next;
  int i = 0;
  for (JsonObjectConst entry : value.as<JsonArrayConst>()) {
    const int kind = kindIndex(entry["kind"] | "");
    const int index = entry["index"] | 0;
    if (kind < 0 || index < 0 || index >= 12) return false;
    next.cells[i++] = Cell(kind, indexed(kind) ? index : 0);
  }
  out = next;
  return true;
}
inline void write(JsonArray out, const Settings &s) {
  for (const auto &c : s.cells) {
    JsonObject entry = out.createNestedObject();
    entry["kind"] = kinds[c.kind % KINDS];
    entry["index"] = c.index;
  }
}
#endif
}  // namespace singleView
