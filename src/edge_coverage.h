#pragma once
#include <stdint.h>

namespace edgeCoverage {
// Straight strokes stay opaque. Only corners receive fractional coverage.
inline uint8_t corner(bool center, bool left, bool right, bool top, bool bottom) {
  if (center) return ((!left || !right) && (!top || !bottom)) ? 12 : 16;
  return ((left || right) && (top || bottom)) ? 4 : 0;
}

inline uint32_t blend(uint32_t bg, uint32_t fg, unsigned coverage) {
  const unsigned inverse = 16 - coverage;
  const uint32_t rb = (((bg & 0xff00ff) * inverse + (fg & 0xff00ff) * coverage) >> 4) & 0xff00ff;
  const uint32_t g = (((bg & 0x00ff00) * inverse + (fg & 0x00ff00) * coverage) >> 4) & 0x00ff00;
  return rb | g;
}
}
