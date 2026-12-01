#pragma once
// Streaming iCalendar (RFC 5545) reader for subscribed calendars. It keeps only what the
// screen needs: events in a day window, converted to the display zone, with SUMMARY. Lines
// arrive one at a time (already unfolded), so a 100 KB feed needs no buffer.
// Supported: VALUE=DATE and date-time starts (UTC "Z", TZID, floating), DTEND, VTIMEZONE
// (fixed offsets or yearly STANDARD / DAYLIGHT rules), RRULE (DAILY / WEEKLY / MONTHLY /
// YEARLY with INTERVAL, COUNT, UNTIL, weekly BYDAY) and EXDATE. Pure (host-testable).
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "lunar.h"

namespace ics {
constexpr int SUMMARY_BYTES = 44, MAX_ZONES = 3, MAX_EXDATES = 12;
struct Event {
  int32_t day = 0;      // local day (days since 1970-01-01) in the display zone
  uint16_t span = 1;    // days covered (multi-day all-day events)
  int16_t minute = -1;  // local start minute, -1 = all day
  uint8_t feed = 0;
  char summary[SUMMARY_BYTES] = "";
};
// Display zone offset (minutes east of UTC) at a UTC time.
using DisplayOffset = int (*)(int64_t utc);
// Offset of a named zone at a UTC time when the feed does not define it; false if unknown.
using ZoneOffset = bool (*)(const char *tzid, int64_t utc, int &minutes);

struct Rule {  // yearly transition: month, week (1..5, -1 = last), weekday (0 = Sunday), local minute
  int8_t month = 0, week = 0, weekday = 0;
  int16_t minute = 120;
};
struct Zone {
  char id[40] = "";
  int16_t standard = 0, daylight = 0;
  bool hasDst = false;
  Rule toDst, toStd;
};

inline int digits(const char *p, int n) {
  int v = 0;
  for (int i = 0; i < n; ++i) {
    if (p[i] < '0' || p[i] > '9') return -1;
    v = v * 10 + (p[i] - '0');
  }
  return v;
}
inline int parseOffset(const char *v) {  // "-0700" -> -420
  if (!v || (v[0] != '+' && v[0] != '-') || strlen(v) < 5) return 0;
  const int h = digits(v + 1, 2), m = digits(v + 3, 2);
  if (h < 0 || m < 0) return 0;
  return (v[0] == '-' ? -1 : 1) * (h * 60 + m);
}
struct Stamp {
  int y = 0, mo = 0, d = 0, minute = -1;  // minute -1: a date without time
  bool utc = false, ok = false;
};
inline Stamp parseStamp(const char *v) {
  Stamp s;
  if (!v || strlen(v) < 8) return s;
  s.y = digits(v, 4);
  s.mo = digits(v + 4, 2);
  s.d = digits(v + 6, 2);
  if (v[8] == 'T' && strlen(v) >= 13) {
    const int h = digits(v + 9, 2), m = digits(v + 11, 2);
    if (h < 0 || m < 0) return s;
    s.minute = h * 60 + m;
    s.utc = v[15] == 'Z';
  }
  s.ok = s.y > 1900 && s.mo >= 1 && s.mo <= 12 && s.d >= 1 && s.d <= 31;
  return s;
}
// Day of the month of the week-th weekday (week -1 = last).
inline int nthWeekday(int y, int month, int week, int weekday) {
  const int length = lunar::monthLength(y, month);
  if (week > 0) {
    const int first = lunar::weekday(y, month, 1);
    const int day = 1 + (weekday - first + 7) % 7 + (week - 1) * 7;
    return day <= length ? day : day - 7;
  }
  const int last = lunar::weekday(y, month, length);
  return length - (last - weekday + 7) % 7;
}
// UTC seconds of a wall-clock time in a feed zone.
inline int64_t zoneToUtc(const Zone &z, int y, int mo, int d, int minute) {
  const int64_t local = int64_t(lunar::daysFromCivil(y, mo, d)) * 86400 + minute * 60;
  if (!z.hasDst) return local - z.standard * 60;
  auto at = [&](const Rule &r) {
    return int64_t(lunar::daysFromCivil(y, r.month, nthWeekday(y, r.month, r.week, r.weekday))) * 86400 + r.minute * 60;
  };
  const int64_t toDst = at(z.toDst), toStd = at(z.toStd);
  const bool dst = z.toDst.month < z.toStd.month ? local >= toDst && local < toStd : local >= toDst || local < toStd;
  return local - (dst ? z.daylight : z.standard) * 60;
}

class Parser {
 public:
  // floating: wall-clock times with a TZID are shown as written (for feeds that label local
  // times with the wrong zone).
  Parser(Event *out, int capacity, long fromDay, long toDay, uint8_t feed, DisplayOffset display, ZoneOffset zones,
         bool floating = false)
      : out_(out), capacity_(capacity), from_(fromDay), to_(toDay), feed_(feed), display_(display), zones_(zones),
        floating_(floating) {}
  // TZID of the first time zone the feed defines ("" if none).
  const char *feedZone() const { return zoneCount_ ? zonesDefined_[0].id : ""; }
  // True when that zone's UTC offset differs from the display zone's at `utc`.
  bool zoneDiffers(int64_t utc) const {
    if (!zoneCount_) return false;
    const Zone &z = zonesDefined_[0];
    const int64_t local = utc + z.standard * 60;
    const long day = long(local / 86400);
    int y, m, d;
    lunar::civilFromDays(day, y, m, d);
    const int offset = int((local - zoneToUtc(z, y, m, d, int(local - int64_t(day) * 86400) / 60)) / 60);
    return offset != display_(utc);
  }
  int count() const { return count_; }
  int seen() const { return seen_; }
  bool sawCalendar() const { return calendar_; }

  // One unfolded content line, without CR / LF.
  void line(const char *text) {
    char name[24];
    const char *params, *value;
    if (!split(text, name, sizeof(name), params, value)) return;
    if (!strcmp(name, "BEGIN")) { begin(value); return; }
    if (!strcmp(name, "END")) { end(value); return; }
    if (state_ == TZ || state_ == TZ_PART) { zoneLine(name, params, value); return; }
    if (state_ != EVENT) return;
    if (!strcmp(name, "SUMMARY")) unescape(value, event_.summary, sizeof(event_.summary));
    else if (!strcmp(name, "DTSTART")) { start_ = parseStamp(value); param(params, "TZID", startZone_, sizeof(startZone_)); }
    else if (!strcmp(name, "DTEND")) { end_ = parseStamp(value); param(params, "TZID", endZone_, sizeof(endZone_)); }
    else if (!strcmp(name, "RRULE")) rrule(value);
    else if (!strcmp(name, "EXDATE")) exdates(value);
    else if (!strcmp(name, "STATUS") && !strcmp(value, "CANCELLED")) cancelled_ = true;
  }

 private:
  enum State : uint8_t { OUTSIDE, EVENT, TZ, TZ_PART, OTHER };
  Event *out_;
  int capacity_, count_ = 0, seen_ = 0;
  long from_, to_;
  uint8_t feed_;
  DisplayOffset display_;
  ZoneOffset zones_;
  bool floating_;
  State state_ = OUTSIDE;
  int depth_ = 0;  // nested unknown components (VALARM)
  bool calendar_ = false;
  // Current event.
  Event event_;
  Stamp start_, end_;
  char startZone_[40] = "", endZone_[40] = "";
  bool cancelled_ = false;
  char freq_ = 0;  // D W M Y
  int interval_ = 1, countLimit_ = 0;
  long until_ = 0;
  uint8_t byDay_ = 0;  // weekly BYDAY bits, bit 0 = Sunday
  long exdate_[MAX_EXDATES];
  int exCount_ = 0;
  // Time zones defined by the feed.
  Zone zonesDefined_[MAX_ZONES];
  int zoneCount_ = 0;
  Zone zone_;
  bool partDaylight_ = false, partRule_ = false;
  int partOffset_ = 0, partYear_ = 0;
  Rule partTransition_;
  int stdYear_ = -1, dstYear_ = -1, latestYear_ = -1;
  bool latestRule_ = false;
  int latestOffset_ = 0;

  static bool split(const char *text, char *name, size_t size, const char *&params, const char *&value) {
    size_t n = 0;
    while (text[n] && text[n] != ';' && text[n] != ':') ++n;
    if (!text[n] || n == 0 || n >= size) return false;
    memcpy(name, text, n);
    name[n] = 0;
    params = text + n;
    bool quoted = false;
    const char *p = params;
    for (; *p; ++p) {
      if (*p == '"') quoted = !quoted;
      else if (*p == ':' && !quoted) break;
    }
    if (!*p) return false;
    value = p + 1;
    return true;
  }
  // First value of a parameter (TZID=...), between params start and the value colon.
  static bool param(const char *params, const char *key, char *out, size_t size) {
    out[0] = 0;
    const size_t k = strlen(key);
    for (const char *p = params; *p && *p != ':'; ++p) {
      if (*p != ';' || strncmp(p + 1, key, k) || p[1 + k] != '=') continue;
      const char *v = p + 2 + k;
      if (*v == '"') ++v;
      size_t n = 0;
      while (v[n] && v[n] != ';' && v[n] != ':' && v[n] != '"' && n + 1 < size) ++n;
      memcpy(out, v, n);
      out[n] = 0;
      return true;
    }
    return false;
  }
  static void unescape(const char *in, char *out, size_t size) {
    size_t n = 0;
    for (const char *p = in; *p && n + 1 < size; ++p) {
      char c = *p;
      if (c == '\\' && p[1]) {
        ++p;
        c = *p == 'n' || *p == 'N' ? ' ' : *p;
      }
      out[n++] = c;
    }
    // Do not end inside a UTF-8 sequence.
    while (n && (uint8_t(out[n - 1]) & 0xc0) == 0x80) {
      size_t lead = n - 1;
      while (lead && (uint8_t(out[lead]) & 0xc0) == 0x80) --lead;
      const uint8_t b = out[lead];
      const size_t need = b >= 0xf0 ? 4 : b >= 0xe0 ? 3 : b >= 0xc0 ? 2 : 1;
      if (n - lead >= need) break;
      n = lead;
    }
    if (n && (uint8_t(out[n - 1]) & 0xc0) == 0xc0) --n;
    out[n] = 0;
  }

  void begin(const char *what) {
    if (state_ == OTHER || (state_ == EVENT && strcmp(what, "VEVENT"))) { ++depth_; if (state_ == EVENT) state_ = OTHER; return; }
    if (!strcmp(what, "VCALENDAR")) { calendar_ = true; return; }
    if (!strcmp(what, "VEVENT")) {
      state_ = EVENT;
      event_ = Event();
      event_.feed = feed_;
      start_ = end_ = Stamp();
      startZone_[0] = endZone_[0] = 0;
      cancelled_ = false;
      freq_ = 0;
      interval_ = 1;
      countLimit_ = 0;
      until_ = 0;
      byDay_ = 0;
      exCount_ = 0;
    } else if (!strcmp(what, "VTIMEZONE")) {
      state_ = TZ;
      zone_ = Zone();
      stdYear_ = dstYear_ = latestYear_ = -1;
    } else if (state_ == TZ && (!strcmp(what, "STANDARD") || !strcmp(what, "DAYLIGHT"))) {
      state_ = TZ_PART;
      partDaylight_ = !strcmp(what, "DAYLIGHT");
      partRule_ = false;
      partOffset_ = 0;
      partYear_ = 0;
      partTransition_ = Rule();
    } else if (state_ != OUTSIDE) {
      ++depth_;
    }
  }
  void end(const char *what) {
    if (depth_) {
      --depth_;
      if (!depth_ && state_ == OTHER) state_ = EVENT;
      return;
    }
    if (state_ == EVENT && !strcmp(what, "VEVENT")) { finishEvent(); state_ = OUTSIDE; }
    else if (state_ == TZ_PART) { finishPart(); state_ = TZ; }
    else if (state_ == TZ && !strcmp(what, "VTIMEZONE")) { finishZone(); state_ = OUTSIDE; }
  }

  // ---- VTIMEZONE ----
  void zoneLine(const char *name, const char *, const char *value) {
    if (state_ == TZ) {
      if (!strcmp(name, "TZID")) strlcpyCompat(zone_.id, value, sizeof(zone_.id));
      return;
    }
    if (!strcmp(name, "TZOFFSETTO")) partOffset_ = parseOffset(value);
    else if (!strcmp(name, "DTSTART")) {
      const Stamp s = parseStamp(value);
      partYear_ = s.y;
      if (s.minute >= 0) partTransition_.minute = s.minute;
    } else if (!strcmp(name, "RRULE")) {
      char v[16];
      if (!ruleValue(value, "FREQ", v, sizeof(v)) || strcmp(v, "YEARLY")) return;
      if (ruleValue(value, "BYMONTH", v, sizeof(v))) partTransition_.month = atoi(v);
      if (ruleValue(value, "BYDAY", v, sizeof(v))) {
        const size_t n = strlen(v);
        if (n >= 3) {
          partTransition_.weekday = weekdayIndex(v + n - 2);
          v[n - 2] = 0;
          partTransition_.week = atoi(v);
        }
      }
      char until[20];
      // A rule that already ended does not describe today.
      if (ruleValue(value, "UNTIL", until, sizeof(until))) {
        int y, m, d;
        lunar::civilFromDays(from_, y, m, d);
        if (parseStamp(until).y < y) return;
      }
      partRule_ = partTransition_.month && partTransition_.week && partTransition_.weekday >= 0;
    }
  }
  void finishPart() {
    const int year = partRule_ ? 9999 : partYear_;  // an open-ended rule is the newest
    if (year >= latestYear_) { latestYear_ = year; latestRule_ = partRule_; latestOffset_ = partOffset_; }
    if (!partRule_) return;
    if (partDaylight_ && partYear_ >= dstYear_) { dstYear_ = partYear_; zone_.daylight = partOffset_; zone_.toDst = partTransition_; }
    if (!partDaylight_ && partYear_ >= stdYear_) { stdYear_ = partYear_; zone_.standard = partOffset_; zone_.toStd = partTransition_; }
  }
  void finishZone() {
    if (!zone_.id[0] || zoneCount_ >= MAX_ZONES) return;
    zone_.hasDst = latestRule_ && stdYear_ >= 0 && dstYear_ >= 0;
    if (!zone_.hasDst) zone_.standard = latestOffset_;
    zonesDefined_[zoneCount_++] = zone_;
  }
  static void strlcpyCompat(char *out, const char *in, size_t size) {
    size_t n = strlen(in);
    if (n >= size) n = size - 1;
    memcpy(out, in, n);
    out[n] = 0;
  }
  static int weekdayIndex(const char *two) {
    static const char *const names[] = {"SU", "MO", "TU", "WE", "TH", "FR", "SA"};
    for (int i = 0; i < 7; ++i) if (!strncmp(two, names[i], 2)) return i;
    return -1;
  }
  static bool ruleValue(const char *rule, const char *key, char *out, size_t size) {
    const size_t k = strlen(key);
    for (const char *p = rule; *p;) {
      if (!strncmp(p, key, k) && p[k] == '=') {
        const char *v = p + k + 1;
        size_t n = 0;
        while (v[n] && v[n] != ';' && n + 1 < size) ++n;
        memcpy(out, v, n);
        out[n] = 0;
        return true;
      }
      const char *next = strchr(p, ';');
      if (!next) break;
      p = next + 1;
    }
    return false;
  }

  // ---- VEVENT ----
  void rrule(const char *value) {
    char v[64];
    if (ruleValue(value, "FREQ", v, sizeof(v))) freq_ = !strcmp(v, "DAILY") ? 'D' : !strcmp(v, "WEEKLY") ? 'W' : !strcmp(v, "MONTHLY") ? 'M' : !strcmp(v, "YEARLY") ? 'Y' : 0;
    if (ruleValue(value, "INTERVAL", v, sizeof(v))) interval_ = atoi(v) > 0 ? atoi(v) : 1;
    if (ruleValue(value, "COUNT", v, sizeof(v))) countLimit_ = atoi(v);
    if (ruleValue(value, "UNTIL", v, sizeof(v))) {
      const Stamp s = parseStamp(v);
      if (s.ok) until_ = lunar::daysFromCivil(s.y, s.mo, s.d);
    }
    if (ruleValue(value, "BYDAY", v, sizeof(v))) {
      for (char *p = v; *p;) {
        const int day = weekdayIndex(p + strspn(p, "+-0123456789"));
        if (day >= 0) byDay_ |= 1 << day;
        char *comma = strchr(p, ',');
        if (!comma) break;
        p = comma + 1;
      }
    }
  }
  void exdates(const char *value) {
    for (const char *p = value; *p && exCount_ < MAX_EXDATES;) {
      const Stamp s = parseStamp(p);
      if (s.ok) exdate_[exCount_++] = lunar::daysFromCivil(s.y, s.mo, s.d);
      const char *comma = strchr(p, ',');
      if (!comma) break;
      p = comma + 1;
    }
  }
  const Zone *zone(const char *id) const {
    for (int i = 0; i < zoneCount_; ++i) if (!strcmp(zonesDefined_[i].id, id)) return &zonesDefined_[i];
    return nullptr;
  }
  // Display-zone day and minute of a feed timestamp on the given (wall-clock) date.
  void localize(const Stamp &s, const char *tzid, long wallDay, long &day, int &minute) const {
    if (s.minute < 0) { day = wallDay; minute = -1; return; }
    int y, mo, d;
    lunar::civilFromDays(wallDay, y, mo, d);
    int64_t utc;
    const int64_t wall = int64_t(wallDay) * 86400 + s.minute * 60;
    if (s.utc) utc = wall;
    else if (floating_ || !tzid[0]) {  // as written, in the display zone
      utc = wall - display_(wall) * 60;
      utc = wall - display_(utc) * 60;
    } else if (zone(tzid)) utc = zoneToUtc(*zone(tzid), y, mo, d, s.minute);
    else {
      int offset;
      if (zones_ && zones_(tzid, wall, offset)) {
        utc = wall - offset * 60;
        int again;  // second pass near a DST change
        if (zones_(tzid, utc, again)) utc = wall - again * 60;
      } else {
        utc = wall - display_(wall) * 60;  // floating time: as written, in the display zone
        utc = wall - display_(utc) * 60;
      }
    }
    const int64_t local = utc + int64_t(display_(utc)) * 60;
    day = long(local >= 0 ? local / 86400 : (local - 86399) / 86400);
    minute = int(local - int64_t(day) * 86400) / 60;
  }
  bool excluded(long wallDay) const {
    for (int i = 0; i < exCount_; ++i) if (exdate_[i] == wallDay) return true;
    return false;
  }
  void add(long wallDay, long wallSpan) {
    Event e = event_;
    long day;
    int minute;
    localize(start_, startZone_, wallDay, day, minute);
    e.day = int32_t(day);
    e.minute = int16_t(minute);
    long span = 1;
    if (start_.minute < 0) span = wallSpan > 0 ? wallSpan : 1;
    else if (end_.ok && end_.minute >= 0) {
      long endDay;
      int endMinute;
      localize(end_, endZone_[0] ? endZone_ : startZone_, wallDay + wallSpan, endDay, endMinute);
      span = endDay - day + (endMinute > 0 ? 1 : 0);
      if (span < 1) span = 1;
    }
    e.span = uint16_t(span > 400 ? 400 : span);
    if (e.day + e.span - 1 < from_ || e.day > to_) return;
    ++seen_;
    // Keep the earliest `capacity_` events, ordered by start.
    int at = count_;
    while (at > 0 && (out_[at - 1].day > e.day || (out_[at - 1].day == e.day && out_[at - 1].minute > e.minute))) --at;
    if (at >= capacity_) return;
    for (int j = (count_ < capacity_ ? count_ : capacity_ - 1); j > at; --j) out_[j] = out_[j - 1];
    out_[at] = e;
    if (count_ < capacity_) ++count_;
  }
  void finishEvent() {
    if (!start_.ok || cancelled_) return;
    if (!event_.summary[0]) strlcpyCompat(event_.summary, "-", sizeof(event_.summary));
    const long first = lunar::daysFromCivil(start_.y, start_.mo, start_.d);
    long span = 0;  // wall-clock days between start and end dates
    if (end_.ok) span = lunar::daysFromCivil(end_.y, end_.mo, end_.d) - first;
    if (!freq_) {
      if (!excluded(first)) add(first, span);
      return;
    }
    int y = start_.y, mo = start_.mo;
    long day = first;
    int produced = 0;
    for (int step = 0; step < 2000; ++step) {
      long candidate;
      if (freq_ == 'W' && byDay_) {
        // Week by week from the start's week; each listed weekday in turn.
        const long weekStart = first - lunar::weekday(start_.y, start_.mo, start_.d) + long(step / 7) * 7 * interval_;
        const int weekday = step % 7;
        if (!(byDay_ & (1 << weekday))) continue;
        candidate = weekStart + weekday;
        if (candidate < first) continue;
      } else if (freq_ == 'D' || freq_ == 'W') {
        candidate = first + long(step) * interval_ * (freq_ == 'W' ? 7 : 1);
      } else {
        const int months = step * interval_ * (freq_ == 'Y' ? 12 : 1);
        const int total = (start_.y * 12 + start_.mo - 1) + months;
        y = total / 12;
        mo = total % 12 + 1;
        if (start_.d > lunar::monthLength(y, mo)) continue;  // no Feb 30
        candidate = lunar::daysFromCivil(y, mo, start_.d);
      }
      day = candidate;
      if (until_ && day > until_) break;
      if (countLimit_ && produced >= countLimit_) break;
      if (day > to_ + 1) break;
      ++produced;
      if (!excluded(day)) add(day, span);
    }
  }
};
}  // namespace ics
