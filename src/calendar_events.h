#pragma once
// Calendar events: occurrence rules (solar or lunar date, once / yearly / monthly) and the
// upcoming-events agenda. Pure functions (host-testable); storage lives in calendar_store.h.
#include <stdint.h>
#include <string.h>
#include "lunar.h"

namespace calendarEvents {
constexpr int MAX = 30, NAME_BYTES = 48;
enum Repeat : uint8_t { ONCE = 0, YEARLY = 1, MONTHLY = 2 };
struct Event {
  char name[NAME_BYTES] = "";
  int16_t year = 2026;      // solar or lunar year (used by ONCE)
  uint8_t month = 1, day = 1;
  uint8_t repeat = YEARLY;
  bool lunar = false, leap = false;  // leap: the lunar date is in the leap month
  int16_t remind = -1;               // minute of the day to ring, -1 = no reminder
};
struct Settings {
  Event list[MAX];
  uint8_t count = 0;
  uint8_t lunarMode = 0;  // 0 = automatic (Chinese only), 1 = always, 2 = never
  uint8_t weekStart = 0;  // 0 = automatic, 1 = Sunday, 2 = Monday
  uint8_t pageSeconds = 5;  // lists longer than one screen turn a page this often (2-30 s)
};
inline bool showLunar(const Settings &s, bool chinese) { return s.lunarMode == 1 || (s.lunarMode == 0 && chinese); }
// Monday-first for languages whose calendars usually start on Monday.
inline int firstWeekday(const Settings &s, const char *language) {
  if (s.weekStart) return s.weekStart == 2 ? 1 : 0;
  return !strcmp(language, "en") || !strcmp(language, "ja") || !strcmp(language, "ko") ? 0 : 1;
}

// A day beyond the end of a month (31 in a 30-day month, 30 in a 29-day lunar month, Feb 29)
// falls on the month's last day.
inline bool dayMatches(int wanted, int day, int length) { return day == wanted || (wanted > length && day == length); }

inline bool valid(const Event &e) {
  if (!e.name[0] || e.repeat > MONTHLY || e.day < 1 || e.month < 1 || e.month > 12) return false;
  if (e.remind < -1 || e.remind >= 1440) return false;
  if (e.lunar) {
    if (e.day > 30) return false;
    if (e.repeat == ONCE) {
      long day;
      return lunar::toDays(e.year, e.month, e.day, e.leap, day) &&
             e.day <= lunar::monthDays(e.year, e.month, e.leap);
    }
    return !e.leap || e.repeat == YEARLY;
  }
  if (e.leap) return false;
  if (e.repeat == ONCE) return e.year >= 1900 && e.year <= 2100 && e.day <= lunar::monthLength(e.year, e.month);
  if (e.repeat == YEARLY) return e.day <= (e.month == 2 ? 29 : lunar::monthLength(2001, e.month));
  return e.day <= 31;
}

inline bool occursOn(const Event &e, long day) {
  if (!e.lunar) {
    int y, m, d;
    lunar::civilFromDays(day, y, m, d);
    const int length = lunar::monthLength(y, m);
    if (e.repeat == MONTHLY) return dayMatches(e.day, d, length);
    if (m != e.month) return false;
    if (e.repeat == ONCE) return y == e.year && d == e.day;
    return dayMatches(e.day, d, length);
  }
  lunar::Date l;
  if (!lunar::fromDays(day, l)) return false;
  const int length = lunar::monthDays(l.year, l.month, l.leap);
  if (e.repeat == MONTHLY) return dayMatches(e.day, l.day, length);
  if (l.month != e.month) return false;
  if (e.repeat == ONCE) return l.year == e.year && l.leap == e.leap && l.day == e.day;
  // Yearly: a leap-month event falls in the ordinary month in years without that leap month.
  const bool monthOk = l.leap == e.leap || (e.leap && !l.leap && lunar::leapMonth(l.year) != e.month);
  return monthOk && dayMatches(e.day, l.day, length);
}

// First day >= from on which the event occurs, or -1 (none within the next 400 days, or past).
inline long next(const Event &e, long from) {
  if (e.repeat == ONCE) {
    long day;
    if (e.lunar) {
      if (!lunar::toDays(e.year, e.month, e.day, e.leap, day)) return -1;
    } else {
      day = lunar::daysFromCivil(e.year, e.month, e.day);
    }
    return day >= from ? day : -1;
  }
  for (long d = from; d < from + 400; ++d)
    if (occursOn(e, d)) return d;
  return -1;
}

struct Upcoming {
  int index;  // event index
  long day;
};
// Up to `limit` events by next occurrence (ties keep list order). Returns the count.
inline int agenda(const Settings &s, long today, Upcoming *out, int limit) {
  int n = 0;
  for (int i = 0; i < s.count; ++i) {
    const long day = next(s.list[i], today);
    if (day < 0) continue;
    int at = n;
    while (at > 0 && out[at - 1].day > day) --at;
    if (at >= limit) continue;
    for (int j = (n < limit ? n : limit - 1); j > at; --j) out[j] = out[j - 1];
    out[at] = {i, day};
    if (n < limit) ++n;
  }
  return n;
}
// Bit d (0-based day of month) set when any event falls on that day of the month.
inline uint32_t monthMask(const Settings &s, int year, int month) {
  uint32_t mask = 0;
  const long first = lunar::daysFromCivil(year, month, 1);
  const int length = lunar::monthLength(year, month);
  for (int i = 0; i < s.count; ++i)
    for (int d = 0; d < length; ++d)
      if (occursOn(s.list[i], first + d)) mask |= 1u << d;
  return mask;
}
}  // namespace calendarEvents
