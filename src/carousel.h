#pragma once
#include <stdint.h>

// Global carousel: plays the pages ticked on the web page, each for its own time, in the
// fixed navigation order. A page is (page number, group): clock page n, calendar overview (0), month (1) or events (2), next alarm (0) or timer (1), weather city n, air quality city n, Bitcoin
// currency n, stock market page n. (MFA is never played.)
// Ticked pages that do not exist at the moment (a removed city, a module switched off)
// are skipped.
namespace carousel {
constexpr int MAX_PAGES = 32, MIN_SECONDS = 3, MAX_SECONDS = 300, DEFAULT_SECONDS = 10;
struct Entry {
  uint8_t page, group;
  uint16_t seconds;
  Entry(int p = 0, int g = 0, int s = DEFAULT_SECONDS) : page(p), group(g), seconds(s) {}
};
struct Spot {
  int page, group;
  Spot(int p = -1, int g = 0) : page(p), group(g) {}
};
struct Settings {
  bool enabled = false;
  uint8_t count = 0;
  Entry pages[MAX_PAGES];
  // Defaults (and settings saved before pages could be chosen): every clock page, the
  // calendar month, every weather and air quality city, every Bitcoin and stock page.
  Settings() { defaults(DEFAULT_SECONDS, DEFAULT_SECONDS, DEFAULT_SECONDS, DEFAULT_SECONDS); }
  void defaults(uint16_t clockSeconds, uint16_t weatherSeconds, uint16_t bitcoinSeconds, uint16_t stockSeconds) {
    count = 0;
    for (int g = 0; g < 4; ++g) add(0, g, clockSeconds);
    add(10, 0, clockSeconds);
    for (int g = 0; g < 3; ++g) add(3, g, weatherSeconds);
    for (int g = 0; g < 3; ++g) add(11, g, weatherSeconds);
    for (int g = 0; g < 3; ++g) add(1, g, bitcoinSeconds);
    for (int g = 0; g < 8; ++g) add(2, g, stockSeconds);
  }
  bool add(int page, int group, int seconds) {
    if (count >= MAX_PAGES || find(page, group) >= 0) return false;
    pages[count++] = Entry(page, group, seconds);
    return true;
  }
  int find(int page, int group) const {
    for (int i = 0; i < count; ++i)
      if (pages[i].page == page && pages[i].group == group) return i;
    return -1;
  }
};
// Pages that may be played: display pages, the calendar's three views and the alarm's two
// views. (Menu, settings, MFA and calculator never are.)
inline bool playable(int page) {
  return page == 0 || page == 1 || page == 2 || page == 3 || page == 7 || page == 10 || page == 11;
}
inline bool valid(const Settings &s) {
  if (s.count > MAX_PAGES) return false;
  for (int i = 0; i < s.count; ++i) {
    const auto &e = s.pages[i];
    if (!playable(e.page) || e.group >= 16 || e.seconds < MIN_SECONDS || e.seconds > MAX_SECONDS) return false;
    for (int j = 0; j < i; ++j)
      if (s.pages[j].page == e.page && s.pages[j].group == e.group) return false;
  }
  return true;
}
// Seconds on a page, 0 when the page is not ticked.
inline int dwell(const Settings &s, int page, int group) {
  const int i = s.find(page, group);
  return i < 0 ? 0 : s.pages[i].seconds;
}
// The ticked pages that exist now, in `order` (page numbers) and group order.
// groups(page) says how many sub-pages a page has now (0: module off).
template <class Groups>
int playlist(const Settings &s, const int *order, int orderCount, Groups groups, Spot *out, int max) {
  int n = 0;
  for (int k = 0; k < orderCount; ++k) {
    const int page = order[k], count = groups(page);
    for (int g = 0; g < count && n < max; ++g)
      if (s.find(page, g) >= 0) out[n++] = Spot(page, g);
  }
  return n;
}
// The page after (page, group): the next ticked one in the fixed order, wrapping. From a
// page that is not ticked, the first ticked page after it. False when nothing is ticked.
template <class Groups>
bool next(const Settings &s, const int *order, int orderCount, Groups groups, int page, int group, Spot &out) {
  Spot list[MAX_PAGES];
  const int n = playlist(s, order, orderCount, groups, list, MAX_PAGES);
  if (!n) return false;
  int position = -1;  // position of the current page in the fixed order
  for (int k = 0; k < orderCount; ++k)
    if (order[k] == page) position = k;
  for (int i = 0; i < n; ++i) {
    int at = -1;
    for (int k = 0; k < orderCount; ++k)
      if (order[k] == list[i].page) at = k;
    if (at > position || (at == position && list[i].group > group)) { out = list[i]; return true; }
  }
  out = list[0];
  return true;
}
inline int nextAngle(int angle) { return (angle+90)%360; }
class Runtime {
  uint32_t started_ = 0;
public:
  void restart(uint32_t now) { started_ = now; }
  // `seconds` 0 pauses (and restarts the wait).
  bool due(bool enabled, int seconds, bool paused, uint32_t now) {
    if (!enabled || paused || seconds <= 0) {
      restart(now);
      return false;
    }
    if (uint32_t(now-started_) < uint32_t(seconds)*1000UL) return false;
    restart(now);
    return true;
  }
};
}
