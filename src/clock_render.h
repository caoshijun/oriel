#pragma once
#include "clock_large.h"

inline void drawClockDigits(lgfx::LGFX_Sprite &buffer, clockfx::Animation &animation,
                            const clockfx::Settings &settings, uint32_t color, uint32_t now,
                            uint32_t background = TFT_BLACK, bool regular = false) {
  const auto *font = clockFit(225,64,regular,true,false);
  if (!font) return;
  largeClockDigits(buffer,animation,settings,*font,color,now,
                   (74-font->height)/2,87,background,regular);
}
