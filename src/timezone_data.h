#pragma once
#include "zones.h"
#include <cstring>
#include <time.h>
inline int zoneIndex(const char *id) {
  for (int i = 0; i < zoneCount; i++)
    if (!strcmp(zones[i].id, id))
      return i;
  return -1;
}
inline const Transition &zoneState(time_t now, int index) {
  const Zone &z = zones[index];
  uint32_t second = now < 1577836800 ? 0 : uint32_t(int64_t(now) - 1577836800);
  unsigned lo = 0, hi = z.count;
  while (lo + 1 < hi) {
    unsigned middle = (lo + hi) / 2;
    if (transitions[z.start + middle].second <= second)
      lo = middle;
    else
      hi = middle;
  }
  return transitions[z.start + lo];
}
