#pragma once
// Calendar module: group 0 = today overview, 1 = month grid, 2 = upcoming events. Included by main.cpp after alarm_screen.h; draws in 74-line strips.
#include "calendar_store.h"

namespace calendarScreen {
constexpr uint32_t ACCENT = 0x93c5fd, FESTIVAL = 0xfbbf24, TERM = 0x6de0a5, WEEKEND = 0xf87171;
static int monthOffset = 0;      // months away from the current one (header arrows)
static uint32_t browsedAt = 0;   // last arrow tap; the grid returns to today after 30 s
static long detailDay = -1;      // day opened from the month grid (-1: the grid shows)

// Local day (days since 1970-01-01) in the first clock's zone; -1 before NTP.
inline long today() {
  const time_t utc = time(nullptr);
  if (utc < 1577836800) return -1;
  return long((utc + offsetAt(utc, displaySettings.selected[0]) * 60) / 86400);
}
inline bool lunarShown() {
  return calendarEvents::showLunar(calendarStore::settings(), !strcmp(displaySettings.language, "zh"));
}
inline int firstWeekday() { return calendarEvents::firstWeekday(calendarStore::settings(), displaySettings.language); }

// Lunar / term / festival names come from efontCN, which every UI language has.
inline void cjk(lgfx::LGFXBase &b, const char *value, int x, int y, int w, int size, uint32_t ink, uint32_t bg,
                bool center = true) {
  b.setFont(size >= 24 ? &fonts::efontCN_24 : size >= 14 ? &fonts::efontCN_14 : &fonts::efontCN_12);
  b.setTextSize(1);
  lcdText::paint(b, value, x, y, w, ink, bg, center);
}
inline String monthTitle(int year, int month) {
  char key[12];
  snprintf(key, sizeof(key), "month.%d", month);
  String title = text("calendar.monthTitle");
  title.replace("{month}", text(key));
  title.replace("{year}", String(year));
  return title;
}
// Text under a date: festival > solar term > lunar day (month name on the 1st).
inline String subline(long day, uint32_t &color) {
  const auto festival = lunar::festival(day);
  if (festival != lunar::NONE) { color = FESTIVAL; return lunar::festivalNames[festival]; }
  int y, m, d;
  lunar::civilFromDays(day, y, m, d);
  const int term = lunar::solarTerm(y, m, d);
  if (term >= 0) { color = TERM; return lunar::termNames[term]; }
  lunar::Date l;
  if (!lunar::fromDays(day, l)) return "";
  color = 0x8fa3bb;
  char name[16];
  if (l.day == 1) {
    if (l.leap) {  // "闰六": two characters fit every cell
      snprintf(name, sizeof(name), "闰%.3s", lunar::monthNames[l.month - 1]);
    } else {
      snprintf(name, sizeof(name), "%s", lunar::monthNames[l.month - 1]);
    }
    color = ACCENT;
  } else {
    lunar::dayName(l.day, name);
  }
  return name;
}
inline String countdown(long days) {
  if (days == 0) return text("calendar.today");
  if (days == 1) return text("calendar.tomorrow");
  String value = text("calendar.inDays");
  value.replace("{n}", String(days));
  return value;
}
inline String shortDate(long day) {
  int y, m, d;
  lunar::civilFromDays(day, y, m, d);
  char value[24], key[12];
  snprintf(key, sizeof(key), "weekday.%d", lunar::weekday(y, m, d));
  snprintf(value, sizeof(value), "%02d-%02d ", m, d);
  return String(value) + text(key);
}

// Header buttons: -1 previous month, 1 next, 2 back to the current month, 0 elsewhere.
inline int headerHit(int x, int y, bool vertical) {
  const int width = vertical ? 240 : 320, height = vertical ? 36 : 30;
  if (y < 0 || y >= height) return 0;
  if (x < 64) return -1;
  if (x >= width - 64) return 1;
  return 2;
}
inline void browse(int direction, uint32_t now) {
  monthOffset = direction == 2 ? 0 : constrain(monthOffset + direction, -1200, 1200);
  browsedAt = now;
}
// Called every loop: returns true when the grid jumped back to the current month.
inline bool tick(uint32_t now, bool visible) {
  if (detailDay >= 0 && (!visible || uint32_t(now - browsedAt) >= 60000)) {
    detailDay = -1;
    if (visible) return true;
  }
  if (monthOffset && (!visible || uint32_t(now - browsedAt) >= 30000)) {
    monthOffset = 0;
    return visible;
  }
  return false;
}

// Lists longer than one screen show page after page (calendarStore pageSeconds); the main
// loop redraws when pageTick() says the page moved. Long lines scroll sideways (lcdText).
static bool paged = false;  // something on screen is paged (reset before every draw)
static uint32_t pageSlot = 0;
inline uint32_t pageMillis() { return uint32_t(max(2, int(calendarStore::settings().pageSeconds))) * 1000UL; }
inline int pageOf(int count, int rows, uint32_t now) {
  const int pages = rows > 0 ? (count + rows - 1) / rows : 1;
  if (pages <= 1) return 0;
  paged = true;
  return int(now / pageMillis() % uint32_t(pages));
}
inline bool pageTick(uint32_t now) {
  if (!paged || now / pageMillis() == pageSlot) return false;
  pageSlot = now / pageMillis();
  lcdText::restart();  // the new page's long lines start scrolling from the left
  return true;
}

constexpr int AGENDA_MAX = 12, AGENDA_DAYS = 14;
struct Agenda {
  int count = 0;
  String name[AGENDA_MAX];
  long day[AGENDA_MAX];
  int minute[AGENDA_MAX];        // -1 all day
  uint32_t color[AGENDA_MAX];
  bool festival[AGENDA_MAX];
  // Ordered by day and minute; the latest entry drops out when full.
  void add(const String &title, long d, int m, uint32_t c, bool isFestival) {
    int at = count;
    while (at > 0 && (day[at - 1] > d || (day[at - 1] == d && minute[at - 1] > m))) --at;
    if (at >= AGENDA_MAX) return;
    for (int j = (count < AGENDA_MAX ? count : AGENDA_MAX - 1); j > at; --j) {
      name[j] = name[j - 1]; day[j] = day[j - 1]; minute[j] = minute[j - 1];
      color[j] = color[j - 1]; festival[j] = festival[j - 1];
    }
    name[at] = title; day[at] = d; minute[at] = m; color[at] = c; festival[at] = isFestival;
    if (count < AGENDA_MAX) ++count;
  }
};
constexpr uint32_t FEED_COLOR = 0x7dd3fc;
// Own events, subscribed calendars and (with the lunar calendar) traditional festivals:
// up to 12 in the next 14 days. With nothing in that window, the first one after it.
inline Agenda agenda(long from) {
  Agenda out, later;
  const auto &s = calendarStore::settings();
  auto add = [&](const String &title, long d, int m, uint32_t c, bool isFestival) {
    if (d - from < AGENDA_DAYS) out.add(title, d, m, c, isFestival);
    else later.add(title, d, m, c, isFestival);
  };
  static calendarEvents::Upcoming up[AGENDA_MAX];
  const int n = calendarEvents::agenda(s, from, up, AGENDA_MAX);
  for (int i = 0; i < n; ++i) add(s.list[up[i].index].name, up[i].day, s.list[up[i].index].remind, 0xffffff, false);
  static ics::Event feeds[AGENDA_MAX];
  const int m = tracker::feedUpcoming(from, feeds, AGENDA_MAX);
  for (int i = 0; i < m; ++i) add(feeds[i].summary, feeds[i].day, feeds[i].minute, FEED_COLOR, false);
  if (lunarShown()) {
    for (long d = from; d < from + 400 && (d < from + AGENDA_DAYS || (!out.count && !later.count)); ++d) {
      const auto f = lunar::festival(d);
      if (f != lunar::NONE) add(lunar::festivalNames[f], d, -1, FESTIVAL, true);
    }
  }
  if (!out.count && later.count)
    out.add(later.name[0], later.day[0], later.minute[0], later.color[0], later.festival[0]);
  return out;
}
inline String timeText(int minute) {
  if (minute < 0) return "";
  char value[10];
  const int h = minute / 60;
  if (displaySettings.clock12) snprintf(value, sizeof(value), "%d:%02d%c", (h + 11) % 12 + 1, minute % 60, h < 12 ? 'a' : 'p');
  else snprintf(value, sizeof(value), "%02d:%02d", h, minute % 60);
  return value;
}

// Month grid geometry shared by drawing and taps.
struct Grid {
  int year, month, length, start, lead, rows, gridTop, rowH, cellW, left;
  long first;
};
inline Grid grid(bool vertical) {
  Grid g;
  const int width = vertical ? 240 : 320, height = vertical ? 296 : 222;
  const int headerH = vertical ? 36 : 30, weekH = vertical ? 18 : 16;
  const long now = today();
  int ty = 2026, tm = 1, td = 1;
  if (now >= 0) lunar::civilFromDays(now, ty, tm, td);
  const int month0 = ty * 12 + tm - 1 + monthOffset;
  g.year = month0 / 12;
  g.month = month0 % 12 + 1;
  g.first = lunar::daysFromCivil(g.year, g.month, 1);
  g.length = lunar::monthLength(g.year, g.month);
  g.start = firstWeekday();
  g.lead = (lunar::weekday(g.year, g.month, 1) - g.start + 7) % 7;
  g.rows = (g.lead + g.length + 6) / 7;
  g.gridTop = headerH + weekH;
  g.rowH = (height - g.gridTop) / g.rows;
  g.cellW = width / 7;
  g.left = (width - g.cellW * 7) / 2;
  return g;
}
// Day under a tap on the month grid, or -1.
inline long cellDay(int x, int y, bool vertical) {
  const Grid g = grid(vertical);
  if (y < g.gridTop || x < g.left) return -1;
  const int r = (y - g.gridTop) / g.rowH, c = (x - g.left) / g.cellW;
  if (r >= g.rows || c >= 7) return -1;
  return g.first - g.lead + r * 7 + c;
}
inline void openDay(long day, uint32_t now) {
  detailDay = day;
  browsedAt = now;
}
// Day view: swipes move a day, the header's back button returns to the grid.
inline void stepDay(int direction, uint32_t now) {
  detailDay += direction;
  browsedAt = now;
}
inline bool dayBack(int x, int y, bool vertical) { return y < (vertical ? 36 : 30) && x < 64; }
// "+" in the day view header: a new own event on that day.
inline bool dayAdd(int x, int y, bool vertical) { return y < (vertical ? 36 : 30) && x >= (vertical ? 240 : 320) - 60; }
// Own event under a tap in the day view (index into calendarStore), or -1.
static int shownEvents[12], shownCount = 0, shownTop = 0, shownRow = 30;
inline int dayEventAt(int y) {
  if (y < shownTop) return -1;
  const int i = (y - shownTop) / shownRow;
  return i < shownCount ? shownEvents[i] : -1;
}

// What happens on a day: festival / term, own events, subscribed events; all-day ones
// first, then by time.
struct DayItem { String name; int minute; uint32_t color; String note; int event; };
constexpr int DAY_ITEMS = 12;
inline int dayItems(long day, DayItem *items) {
  int count = 0;
  int y, m, d;
  lunar::civilFromDays(day, y, m, d);
  if (lunarShown()) {
    const auto f = lunar::festival(day);
    if (f != lunar::NONE) items[count++] = {lunar::festivalNames[f], -1, FESTIVAL, "", -1};
    const int term = lunar::solarTerm(y, m, d);
    if (term >= 0 && count < DAY_ITEMS) items[count++] = {lunar::termNames[term], -1, TERM, "", -1};
  }
  const auto &s = calendarStore::settings();
  for (int i = 0; i < s.count && count < DAY_ITEMS; ++i)
    if (calendarEvents::occursOn(s.list[i], day)) items[count++] = {s.list[i].name, s.list[i].remind, 0xffffff, ">", i};
  static ics::Event feeds[10];
  const int n = tracker::feedDay(day, feeds, 10);
  for (int i = 0; i < n && count < DAY_ITEMS; ++i) {
    const auto &e = feeds[i];
    String note;
    if (e.span > 1) note = String(day - e.day + 1) + "/" + String(e.span);
    items[count++] = {e.summary, e.day == day ? e.minute : -1, FEED_COLOR, note, -1};
  }
  for (int i = 1; i < count; ++i)
    for (int j = i; j > 0 && items[j].minute < items[j - 1].minute; --j) std::swap(items[j], items[j - 1]);
  return count;
}
inline void drawDay(lgfx::LGFX_Sprite &b, bool vertical) {
  const int width = vertical ? 240 : 320, height = vertical ? 296 : 222;
  const uint32_t bg = screenOutput::background(), card = screenOutput::surface(0x132032);
  const long day = detailDay;
  int y, m, d;
  lunar::civilFromDays(day, y, m, d);
  char key[16];
  snprintf(key, sizeof(key), "weekday.%d", lunar::weekday(y, m, d));
  char numbers[24];
  snprintf(numbers, sizeof(numbers), "%04d-%02d-%02d", y, m, d);
  const String title = String(numbers) + "  " + text(key);
  static DayItem items[DAY_ITEMS];
  const int count = dayItems(day, items);
  String lunarLine;
  if (lunarShown()) {
    lunar::Date l;
    if (lunar::fromDays(day, l)) {
      char month[16], dayName[8];
      lunar::monthName(l.month, l.leap, month);
      lunar::dayName(l.day, dayName);
      lunarLine = String(month) + dayName;
    }
  }
  const int top = vertical ? 64 : 56, rowH = vertical ? 32 : 30;
  const int rows = (height - top - 14) / rowH;  // room for the page number
  const int pages = (count + rows - 1) / max(1, rows);
  const int first = pageOf(count, rows, millis()) * rows;
  shownTop = top;
  shownRow = rowH;
  shownCount = max(0, min(count - first, rows));
  for (int i = 0; i < shownCount; ++i) shownEvents[i] = items[first + i].event;
  for (int offset = 0; offset < height; offset += ROW_HEIGHT) {
    tracker::rowStart(b);
    auto line = [&](const String &value, int x, int top, int w, int size, uint32_t color, uint32_t fill) {
      lcdText::draw(b, value, x, top - offset, w, size, screenOutput::ink(color), fill, false);
    };
    const uint32_t button = screenOutput::surface(0x132032);
    if (offset < 40) {
      b.fillRoundRect(4, 3 - offset, 56, (vertical ? 36 : 30) - 6, 8, button);
      const int cy = (vertical ? 18 : 15) - offset;
      b.fillTriangle(26, cy, 36, cy - 7, 36, cy + 7, screenOutput::ink(ACCENT));
    }
    line(title, 68, vertical ? 11 : 8, width - 136, 14, 0xffffff, bg);
    if (offset < 40) {  // "+": new event on this day
      b.fillRoundRect(width - 60, 3 - offset, 56, (vertical ? 36 : 30) - 6, 8, screenOutput::ink(ACCENT));
      const int cy = (vertical ? 18 : 15) - offset, cx = width - 32;
      b.fillRect(cx - 7, cy - 1, 15, 3, 0x0b1220);
      b.fillRect(cx - 1, cy - 7, 3, 15, 0x0b1220);
    }
    if (lunarLine.length()) cjk(b, lunarLine.c_str(), 8, (vertical ? 40 : 34) - offset, width - 16, 14, screenOutput::ink(FESTIVAL), bg, false);
    if (!count) line(text("calendar.dayEmpty"), 8, top + 8, width - 16, 14, 0x8fa3bb, bg);
    for (int r = 0; r < shownCount; ++r) {
      const int i = first + r, rowY = top + r * rowH;
      if (rowY - offset >= ROW_HEIGHT || rowY + rowH - offset <= 0) continue;
      b.fillRoundRect(4, rowY - offset, width - 8, rowH - 4, 6, card);
      const String when = items[i].minute >= 0 ? timeText(items[i].minute) : String(text("calendar.allDay"));
      const int whenW = vertical ? 56 : 62;
      line(when, 10, rowY + (rowH - 4 - 12) / 2, whenW, 12, items[i].minute >= 0 ? 0x7dd3fc : 0x8fa3bb, card);
      const int noteW = items[i].note.length() ? lcdText::width(b, items[i].note, 12) + 6 : 0;
      const int nameW = width - 22 - whenW - noteW;
      line(items[i].name, 12 + whenW, rowY + (rowH - 4 - 14) / 2, nameW, 14, items[i].color, card);  // scrolls when long
      if (noteW) line(items[i].note, width - 8 - noteW, rowY + (rowH - 4 - 12) / 2, noteW, 12, 0x8fa3bb, card);
    }
    // Page number in the corner while the list pages.
    if (pages > 1) line(String(first / rows + 1) + "/" + String(pages), width - 40, height - 14, 36, 12, 0x8fa3bb, bg);
    screenOutput::present(b, offset);
  }
}

inline void drawMonth(lgfx::LGFX_Sprite &b, bool vertical) {
  const int width = vertical ? 240 : 320, height = vertical ? 296 : 222;
  const int headerH = vertical ? 36 : 30, weekH = vertical ? 18 : 16;
  const uint32_t bg = screenOutput::background();
  const long now = today();
  int ty = 2026, tm = 1, td = 1;
  if (now >= 0) lunar::civilFromDays(now, ty, tm, td);
  int month0 = ty * 12 + tm - 1 + monthOffset;
  const int year = month0 / 12, month = month0 % 12 + 1;
  const long first = lunar::daysFromCivil(year, month, 1);
  const int length = lunar::monthLength(year, month);
  const int start = firstWeekday();
  const int lead = (lunar::weekday(year, month, 1) - start + 7) % 7;
  const int rows = (lead + length + 6) / 7;
  const int gridTop = headerH + weekH, rowH = (height - gridTop) / rows, cellW = width / 7;
  const bool showLunar = lunarShown();
  static uint32_t maskRevision = 0;
  static int maskMonth = -1;
  static uint32_t mask = 0, feedMask = 0, maskFeeds = 0;
  if (maskRevision != calendarStore::revision || maskMonth != month0 || maskFeeds != tracker::feedVersion()) {
    mask = calendarEvents::monthMask(calendarStore::settings(), year, month);
    feedMask = tracker::feedMonthMask(first, length);
    maskFeeds = tracker::feedVersion();
    maskRevision = calendarStore::revision;
    maskMonth = month0;
  }
  const String title = monthTitle(year, month);
  for (int offset = 0; offset < height; offset += ROW_HEIGHT) {
    tracker::rowStart(b);
    if (offset < headerH) {
      // Arrow buttons and the month title (tap it to return to the current month).
      const uint32_t button = screenOutput::surface(0x132032);
      b.fillRoundRect(4, 3 - offset, 56, headerH - 6, 8, button);
      b.fillRoundRect(width - 60, 3 - offset, 56, headerH - 6, 8, button);
      const int cy = headerH / 2 - offset;
      const uint32_t arrow = screenOutput::ink(ACCENT);
      b.fillTriangle(26, cy, 36, cy - 7, 36, cy + 7, arrow);
      b.fillTriangle(width - 26, cy, width - 36, cy - 7, width - 36, cy + 7, arrow);
      // CJK titles at 14 px (the 18 px subset lacks 年 / Hangul); Latin ones at 18 px.
      const bool cjkTitle = !strcmp(displaySettings.language, "zh") || !strcmp(displaySettings.language, "ja") ||
                            !strcmp(displaySettings.language, "ko");
      const int titleSize = cjkTitle || vertical ? 14 : 18;
      lcdText::draw(b, title, 64, (headerH - titleSize) / 2 - offset, width - 128, titleSize,
                    screenOutput::ink(monthOffset ? 0xfbbf24 : 0xffffff), bg, true);
    }
    for (int c = 0; c < 7; ++c) {
      const int wd = (start + c) % 7;
      char key[8];
      snprintf(key, sizeof(key), "day.%d", wd);
      lcdText::draw(b, text(key), c * cellW, headerH + (weekH - 12) / 2 - offset, cellW, 12,
                    screenOutput::ink(wd == 0 || wd == 6 ? WEEKEND : 0x8fa3bb), bg, true);
    }
    for (int cell = 0; cell < rows * 7; ++cell) {
      const int r = cell / 7, c = cell % 7;
      const int x = c * cellW + (width - cellW * 7) / 2, y = gridTop + r * rowH;
      if (y - offset >= ROW_HEIGHT || y + rowH - offset <= 0) continue;
      const long day = first - lead + cell;
      int dy, dm, dd;
      lunar::civilFromDays(day, dy, dm, dd);
      const bool inMonth = dm == month;
      const bool isToday = day == now;
      const int wd = (start + c) % 7;
      uint32_t cellBg = bg;
      if (isToday) {
        cellBg = screenOutput::ink(ACCENT);
        b.fillRoundRect(x + 1, y + 1 - offset, cellW - 2, rowH - 2, 6, cellBg);
      }
      const uint32_t numberInk = isToday ? 0x0b1220
                               : !inMonth ? screenOutput::ink(0x3d4b5f)
                               : screenOutput::ink(wd == 0 || wd == 6 ? WEEKEND : 0xffffff);
      const int numberSize = showLunar ? 14 : (vertical ? 18 : 14);
      const int lineH = showLunar ? 14 + 12 + 2 : numberSize;
      const int top = y + (rowH - lineH) / 2;
      lcdText::draw(b, String(dd), x, top - offset, cellW, numberSize, numberInk, cellBg, true);
      if (showLunar && inMonth) {
        uint32_t color;
        const String sub = subline(day, color);
        cjk(b, sub.c_str(), x, top + 16 - offset, cellW, 12, isToday ? 0x0b1220 : screenOutput::ink(color), cellBg);
      }
      if (inMonth && (feedMask & (1u << (dd - 1)))) {  // subscribed calendar: dot left of the own-event dot
        const int dotY = showLunar ? top + 2 : top + numberSize + 4;
        b.fillCircle(x + cellW - 12, dotY - offset, 2, isToday ? 0x0b1220 : screenOutput::ink(FEED_COLOR));
      }
      if (inMonth && (mask & (1u << (dd - 1)))) {
        const int dotY = showLunar ? top + 2 : top + numberSize + 4;
        b.fillCircle(x + cellW - 6, dotY - offset, 2, isToday ? 0x0b1220 : screenOutput::ink(FESTIVAL));
      }
    }
    screenOutput::present(b, offset);
  }
}

inline void drawToday(lgfx::LGFX_Sprite &b, bool vertical) {
  const int height = vertical ? 296 : 222;
  const uint32_t bg = screenOutput::background();
  const long now = today();
  const bool showLunar = lunarShown();
  int y = 2026, m = 1, d = 1;
  if (now >= 0) lunar::civilFromDays(now, y, m, d);
  char weekdayKey[12];
  snprintf(weekdayKey, sizeof(weekdayKey), "weekday.%d", lunar::weekday(y, m, d));
  const String title = monthTitle(y, m);
  String dayOfYear = text("calendar.dayOfYear"), week = text("calendar.week");
  dayOfYear.replace("{n}", String(lunar::dayOfYear(y, m, d)));
  week.replace("{n}", String(lunar::isoWeek(y, m, d)));
  char lunarText[32] = "", yearText[32] = "", special[16] = "";
  lunar::Date l;
  if (showLunar && now >= 0 && lunar::fromDays(now, l)) {
    char month[16], day[8], stemBranch[8];
    lunar::monthName(l.month, l.leap, month);
    lunar::dayName(l.day, day);
    lunar::yearName(l.year, stemBranch);
    snprintf(lunarText, sizeof(lunarText), "%s%s", month, day);
    snprintf(yearText, sizeof(yearText), "%s年 · %s", stemBranch, lunar::animal(l.year));
    const auto f = lunar::festival(now);
    const int term = lunar::solarTerm(y, m, d);
    if (f != lunar::NONE) snprintf(special, sizeof(special), "%s", lunar::festivalNames[f]);
    else if (term >= 0) snprintf(special, sizeof(special), "%s", lunar::termNames[term]);
  }
  // Rebuilt only when the day, the events, the feeds or the lunar setting change.
  static Agenda list;
  static long listDay = -2;
  static uint32_t listRevision = 0, listFeeds = 0;
  static bool listLunar = false;
  if (listDay != now || listRevision != calendarStore::revision || listFeeds != tracker::feedVersion() ||
      listLunar != showLunar) {
    list = agenda(now >= 0 ? now : 0);
    listDay = now;
    listRevision = calendarStore::revision;
    listFeeds = tracker::feedVersion();
    listLunar = showLunar;
  }
  const String empty = text("calendar.empty");
  constexpr int ROWS = 4;  // events per page in both orientations
  const int first = 0;  // overview always stays on the first set of upcoming events
  for (int offset = 0; offset < height; offset += ROW_HEIGHT) {
    tracker::rowStart(b);
    auto line = [&](const String &value, int x, int top, int w, int size, uint32_t color, bool center = false,
                    uint32_t fill = 0xffffffff) {
      lcdText::draw(b, value, x, top - offset, w, size, screenOutput::ink(color), fill == 0xffffffff ? bg : fill, center);
    };
    const uint32_t card = screenOutput::surface(0x132032);
    auto box = [&](int x, int top, int w, int h) {
      if (top - offset >= ROW_HEIGHT || top + h - offset <= 0) return;
      b.fillRoundRect(x, top - offset, w, h, 8, screenOutput::surface(0x132032));
    };
    const String digits = now >= 0 ? String(d) : String("--");
    if (vertical) {
      line(title, 8, 6, 224, 14, ACCENT, true);
      numbers::value(b, digits.c_str(), 10, 26 - offset, 220, 56, displaySettings.clockRegular, screenOutput::ink(), bg, true);
      line(text(weekdayKey), 8, 96, 224, 18, 0xffffff, true);
      if (lunarText[0]) {
        cjk(b, lunarText, 8, 120 - offset, 224, 24, screenOutput::ink(FESTIVAL), bg);
        cjk(b, (String(yearText) + (special[0] ? String("  ") + special : String())).c_str(), 8, 148 - offset, 224, 14,
            screenOutput::ink(0xcccccc), bg);
        line(dayOfYear + "  " + week, 8, 166, 224, 12, 0x8fa3bb, true);
      } else {
        line(dayOfYear + "  " + week, 8, 126, 224, 14, 0x8fa3bb, true);
      }
      line(text("calendar.upcoming"), 8, 186, 180, 14, ACCENT);

      if (!list.count) line(empty, 8, 208, 224, 12, 0x8fa3bb);
      for (int r = 0; r < ROWS && first + r < list.count; ++r) {
        const int i = first + r, top = 204 + r * 23;
        box(4, top, 232, 21);
        String when = countdown(list.day[i] - now);
        if (list.minute[i] >= 0 && list.day[i] - now <= 1) when += " " + timeText(list.minute[i]);
        const int whenW = lcdText::width(b, when, 12) + 4;
        line(list.name[i], 10, top + 3, 220 - whenW, 14, list.color[i], false, card);  // scrolls when long
        line(when, 232 - whenW, top + 4, whenW, 12, 0x7dd3fc, false, card);
      }
    } else {
      line(title, 8, 8, 140, 14, ACCENT, true);
      numbers::value(b, digits.c_str(), 8, 28 - offset, 140, 60, displaySettings.clockRegular, screenOutput::ink(), bg, true);
      line(text(weekdayKey), 8, 104, 140, 18, 0xffffff, true);
      if (lunarText[0]) {
        cjk(b, lunarText, 4, 130 - offset, 148, 24, screenOutput::ink(FESTIVAL), bg);
        cjk(b, yearText, 4, 158 - offset, 148, 14, screenOutput::ink(0xcccccc), bg);
        if (special[0]) cjk(b, special, 4, 176 - offset, 148, 14, screenOutput::ink(TERM), bg);
        line(dayOfYear + "  " + week, 4, 198, 148, 12, 0x8fa3bb, true);
      } else {
        line(dayOfYear, 4, 136, 148, 14, 0x8fa3bb, true);
        line(week, 4, 158, 148, 14, 0x8fa3bb, true);
      }
      if (offset < height) b.drawFastVLine(155, max(0, 8 - offset), ROW_HEIGHT, screenOutput::surface(0x26364b));
      line(text("calendar.upcoming"), 164, 8, 150, 14, ACCENT);

      if (!list.count) line(empty, 164, 34, 150, 12, 0x8fa3bb);
      for (int r = 0; r < ROWS && first + r < list.count; ++r) {
        const int i = first + r, top = 30 + r * 47;
        box(160, top, 156, 43);
        // Long names and date lines scroll sideways.
        line(list.name[i], 168, top + 5, 142, 14, list.color[i], false, card);
        const String when = shortDate(list.day[i]) + "  " + (list.minute[i] >= 0 ? timeText(list.minute[i]) + "  " : String()) +
                            countdown(list.day[i] - now);
        line(when, 168, top + 25, 142, 12, 0x8fa3bb, false, card);
      }
    }
    screenOutput::present(b, offset);
  }
}

// Full upcoming-event view. Unlike the fixed overview, long lists page automatically.
inline void drawAgenda(lgfx::LGFX_Sprite &b, bool vertical) {
  const int width = vertical ? 240 : 320, height = vertical ? 296 : 222;
  const long now = today();
  const Agenda list = agenda(now >= 0 ? now : 0);
  const int top = 34, rowH = 37, rows = max(1, (height - top - 16) / rowH);
  const int pages = (list.count + rows - 1) / rows;
  const int first = pageOf(list.count, rows, millis()) * rows;
  const uint32_t bg = screenOutput::background(), card = screenOutput::surface(0x132032);
  for (int offset = 0; offset < height; offset += ROW_HEIGHT) {
    tracker::rowStart(b);
    lcdText::draw(b, text("calendar.upcoming"), 8, 8-offset, width-16, 14, screenOutput::ink(ACCENT), bg);
    if (!list.count) lcdText::draw(b, text("calendar.empty"), 8, top-offset, width-16, 12, screenOutput::ink(0x8fa3bb), bg);
    for (int row = 0; row < rows && first + row < list.count; ++row) {
      const int i = first + row, y = top + row * rowH;
      if (y-offset >= ROW_HEIGHT || y+rowH-offset <= 0) continue;
      b.fillRoundRect(4, y-offset, width-8, rowH-3, 6, card);
      lcdText::draw(b, list.name[i], 10, y+2-offset, width-20, 14, screenOutput::ink(list.color[i]), card);
      const String when = shortDate(list.day[i]) + "  " + (list.minute[i] >= 0 ? timeText(list.minute[i]) + "  " : String()) + countdown(list.day[i]-now);
      lcdText::draw(b, when, 10, y+19-offset, width-20, 12, screenOutput::ink(0x7dd3fc), card);
    }
    if (pages > 1) lcdText::draw(b, String(first/rows+1)+"/"+String(pages), width-40, height-14-offset, 36, 12, screenOutput::ink(0x8fa3bb), bg);
    screenOutput::present(b, offset);
  }
}
inline void drawPage(lgfx::LGFX_Sprite &b, int group, bool vertical) {
  if (group % 3 == 0) drawToday(b, vertical);
  else if (group % 3 == 1 && detailDay >= 0) drawDay(b, vertical);
  else if (group % 3 == 1) drawMonth(b, vertical);
  else drawAgenda(b, vertical);
}
}  // namespace calendarScreen
