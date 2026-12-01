#pragma once
namespace calendarNavigation {
constexpr int OVERVIEW = 0, MONTH = 1, EVENTS = 2, COUNT = 3;
inline int overviewTarget(int x, int y, bool portrait) {
  return portrait ? (y < 180 ? MONTH : EVENTS) : (x < 155 ? MONTH : EVENTS);
}
inline int swipe(int group, bool previous) {
  return (group + (previous ? COUNT - 1 : 1)) % COUNT;
}
}
