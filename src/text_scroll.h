#pragma once
#include <stdint.h>
#include <algorithm>

namespace textScroll {
inline int offset(int overflow, uint32_t elapsed) {
  if (overflow <= 0) return 0;
  constexpr uint32_t pause = 1000, speed = 24;
  const uint32_t travel = (uint32_t(overflow)*1000+speed-1)/speed;
  const uint32_t phase = elapsed % (2*(pause+travel));
  if (phase < pause) return 0;
  if (phase < pause+travel) return std::min(overflow,int((phase-pause)*speed/1000));
  if (phase < 2*pause+travel) return overflow;
  return std::max(0,overflow-int((phase-2*pause-travel)*speed/1000));
}
}
