#pragma once
// Chinese lunisolar calendar, the 24 solar terms and traditional festivals, 1900-2100.
// Pure functions over the generated tables in lunar_data.h (host-testable).
#include <stdint.h>
#include "lunar_data.h"

namespace lunar {
struct Date {
  int year = 0, month = 0, day = 0;  // lunar year (Gregorian number of its new year), 1-12, 1-30
  bool leap = false;
};

// Days since 1970-01-01 of a Gregorian date (Howard Hinnant's algorithm).
inline long daysFromCivil(int y, int m, int d) {
  y -= m <= 2;
  const long era = (y >= 0 ? y : y - 399) / 400;
  const unsigned yoe = unsigned(y - era * 400);
  const unsigned doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
  const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  return era * 146097 + long(doe) - 719468;
}
inline void civilFromDays(long z, int &y, int &m, int &d) {
  z += 719468;
  const long era = (z >= 0 ? z : z - 146096) / 146097;
  const unsigned doe = unsigned(z - era * 146097);
  const unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
  const unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
  const unsigned mp = (5 * doy + 2) / 153;
  d = int(doy - (153 * mp + 2) / 5 + 1);
  m = int(mp < 10 ? mp + 3 : mp - 9);
  y = int(yoe) + int(era * 400) + (m <= 2);
}
inline bool leapYear(int y) { return (y % 4 == 0 && y % 100 != 0) || y % 400 == 0; }
inline int monthLength(int y, int m) {
  static const uint8_t days[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
  return m == 2 && leapYear(y) ? 29 : days[(m - 1) % 12];
}
// 0 = Sunday.
inline int weekday(int y, int m, int d) { return int(((daysFromCivil(y, m, d) % 7) + 11) % 7); }
inline int dayOfYear(int y, int m, int d) { return int(daysFromCivil(y, m, d) - daysFromCivil(y, 1, 1)) + 1; }
// ISO 8601 week number.
inline int isoWeek(int y, int m, int d) {
  const long day = daysFromCivil(y, m, d);
  const int wd = (weekday(y, m, d) + 6) % 7;  // Monday = 0
  const long thursday = day - wd + 3;
  int ty, tm, td;
  civilFromDays(thursday, ty, tm, td);
  return int((thursday - daysFromCivil(ty, 1, 1)) / 7) + 1;
}

inline bool inRange(int lunarYear) {
  return lunarYear >= lunarData::FIRST_YEAR && lunarYear <= lunarData::LAST_YEAR;
}
inline uint32_t info(int lunarYear) { return lunarData::years[lunarYear - lunarData::FIRST_YEAR]; }
inline int leapMonth(int lunarYear) { return inRange(lunarYear) ? int((info(lunarYear) >> 13) & 15) : 0; }
inline long newYear(int lunarYear) {
  return daysFromCivil(lunarYear, 1, 1) + long((info(lunarYear) >> 17) & 63) + 18;
}
inline int monthsIn(int lunarYear) { return leapMonth(lunarYear) ? 13 : 12; }
// Position (0-based, leap month counted) of a month within its year, or -1.
inline int slot(int lunarYear, int month, bool leap) {
  if (!inRange(lunarYear) || month < 1 || month > 12) return -1;
  const int lm = leapMonth(lunarYear);
  if (leap && lm != month) return -1;
  return month - 1 + ((lm && (month > lm || (leap && month == lm))) ? 1 : 0);
}
inline int slotDays(int lunarYear, int position) { return (info(lunarYear) >> position) & 1 ? 30 : 29; }
// Days in a lunar month (0 when it does not exist).
inline int monthDays(int lunarYear, int month, bool leap) {
  const int position = slot(lunarYear, month, leap);
  return position < 0 ? 0 : slotDays(lunarYear, position);
}

// Gregorian -> lunar. Valid from 1900-01-31 (lunar 1900-01-01) to 2100-12-31.
inline bool fromDays(long day, Date &out) {
  int y, m, d;
  civilFromDays(day, y, m, d);
  int ly = y;
  if (!inRange(ly)) return false;
  if (day < newYear(ly)) --ly;
  if (!inRange(ly)) return false;
  long start = newYear(ly);
  const int lm = leapMonth(ly);
  for (int position = 0; position < monthsIn(ly); ++position) {
    const int length = slotDays(ly, position);
    if (day < start + length) {
      out.year = ly;
      out.leap = lm && position == lm;
      out.month = lm && position >= lm ? position : position + 1;
      out.day = int(day - start) + 1;
      return true;
    }
    start += length;
  }
  return false;
}
inline bool fromSolar(int y, int m, int d, Date &out) { return fromDays(daysFromCivil(y, m, d), out); }

// Lunar -> days since epoch. A day past the month's end (30 in a 29-day month) clamps to its
// last day, so yearly lunar events still occur. Returns false when the month does not exist.
inline bool toDays(int lunarYear, int month, int day, bool leap, long &out) {
  const int position = slot(lunarYear, month, leap);
  if (position < 0 || day < 1 || day > 30) return false;
  long start = newYear(lunarYear);
  for (int i = 0; i < position; ++i) start += slotDays(lunarYear, i);
  const int length = slotDays(lunarYear, position);
  out = start + (day > length ? length : day) - 1;
  return true;
}

// Solar term on a Gregorian date: 0 = Xiaohan ... 23 = Dongzhi, or -1.
inline int termDay(int y, int k) {
  const uint8_t *p = lunarData::terms + (y - lunarData::FIRST_YEAR) * 9;
  const int bit = 3 * k;
  const int value = ((p[bit / 8] | (bit / 8 + 1 < 9 ? p[bit / 8 + 1] << 8 : 0)) >> (bit % 8)) & 7;
  return value + (k % 2 == 0 ? 2 : 17);
}
inline int solarTerm(int y, int m, int d) {
  if (y < lunarData::FIRST_YEAR || y > lunarData::LAST_YEAR || m < 1 || m > 12) return -1;
  for (int k = (m - 1) * 2; k < m * 2; ++k)
    if (termDay(y, k) == d) return k;
  return -1;
}

// Traditional festivals (lunar), shown in the month grid and on the day page.
enum Festival : int8_t { NONE = -1, SPRING = 0, LANTERN, DRAGON_BOAT, QIXI, MID_AUTUMN, DOUBLE_NINTH,
                         LABA, NEW_YEARS_EVE };
inline Festival festival(long day) {
  Date l;
  if (!fromDays(day, l) || l.leap) return NONE;
  if (l.month == 1 && l.day == 1) return SPRING;
  if (l.month == 1 && l.day == 15) return LANTERN;
  if (l.month == 5 && l.day == 5) return DRAGON_BOAT;
  if (l.month == 7 && l.day == 7) return QIXI;
  if (l.month == 8 && l.day == 15) return MID_AUTUMN;
  if (l.month == 9 && l.day == 9) return DOUBLE_NINTH;
  if (l.month == 12 && l.day == 8) return LABA;
  if (l.month == 12) {
    Date next;
    if (fromDays(day + 1, next) && next.month == 1 && next.day == 1 && !next.leap) return NEW_YEARS_EVE;
  }
  return NONE;
}

// Chinese names (efontCN covers them in every UI language).
static const char *const festivalNames[] = {"春节", "元宵", "端午", "七夕", "中秋", "重阳", "腊八", "除夕"};
static const char *const termNames[] = {"小寒", "大寒", "立春", "雨水", "惊蛰", "春分", "清明", "谷雨",
                                        "立夏", "小满", "芒种", "夏至", "小暑", "大暑", "立秋", "处暑",
                                        "白露", "秋分", "寒露", "霜降", "立冬", "小雪", "大雪", "冬至"};
static const char *const monthNames[] = {"正月", "二月", "三月", "四月", "五月", "六月",
                                         "七月", "八月", "九月", "十月", "冬月", "腊月"};
static const char *const stems[] = {"甲", "乙", "丙", "丁", "戊", "己", "庚", "辛", "壬", "癸"};
static const char *const branches[] = {"子", "丑", "寅", "卯", "辰", "巳", "午", "未", "申", "酉", "戌", "亥"};
static const char *const zodiac[] = {"鼠", "牛", "虎", "兔", "龙", "蛇", "马", "羊", "猴", "鸡", "狗", "猪"};

// "初八", "十五", "廿三", "三十" into out (at least 7 bytes).
inline void dayName(int day, char *out) {
  static const char *const digits[] = {"十", "一", "二", "三", "四", "五", "六", "七", "八", "九"};
  const char *head = day <= 10 ? "初" : day < 20 ? "十" : day == 20 ? "二" : day < 30 ? "廿" : "三";
  const char *tail = digits[day % 10];
  int n = 0;
  for (const char *p = head; *p; ++p) out[n++] = *p;
  for (const char *p = tail; *p; ++p) out[n++] = *p;
  out[n] = 0;
}
// "闰六月" / "九月" into out (at least 10 bytes).
inline void monthName(int month, bool leap, char *out) {
  int n = 0;
  if (leap) for (const char *p = "闰"; *p; ++p) out[n++] = *p;
  for (const char *p = monthNames[(month - 1) % 12]; *p; ++p) out[n++] = *p;
  out[n] = 0;
}
// Sexagenary year, e.g. "乙巳" (at least 7 bytes).
inline void yearName(int lunarYear, char *out) {
  const int s = ((lunarYear - 4) % 10 + 10) % 10, b = ((lunarYear - 4) % 12 + 12) % 12;
  int n = 0;
  for (const char *p = stems[s]; *p; ++p) out[n++] = *p;
  for (const char *p = branches[b]; *p; ++p) out[n++] = *p;
  out[n] = 0;
}
inline const char *animal(int lunarYear) { return zodiac[((lunarYear - 4) % 12 + 12) % 12]; }
}  // namespace lunar
