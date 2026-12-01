#pragma once
#include "display_output.h"
#include "clock_effects.h"
#include "number_render.h"
#include "system_controls.h"

inline int clockDigitAdvance(const numbers::Strike &font, bool tight) {
  return font.digit - (tight ? font.left + font.right : 0);
}
inline int clockColonAdvance(const numbers::Strike &font, bool tight) {
  return font.punctuation - (tight ? font.colonLeft + font.colonRight : 0);
}
inline int clockTimeWidth(const numbers::Strike &font, bool seconds, bool tight) {
  return (seconds ? 6 : 4) * clockDigitAdvance(font,tight) +
         (seconds ? 2 : 1) * clockColonAdvance(font,tight);
}
inline const numbers::Strike *clockFit(int width, int height, bool regular, bool seconds, bool tight) {
  return numbers::fit(regular,width,height,[&](const numbers::Strike &font) {
    return clockTimeWidth(font,seconds,tight);
  });
}

inline void drawClockTransition(lgfx::LGFX_Sprite &buffer, const numbers::Strike &font,
                                const clockfx::Digit &digit, int x, int y, float progress,
                                uint32_t bg, uint32_t fg) {
  const uint8_t added = clockfx::mask(digit.current) & ~clockfx::mask(digit.previous);
  const int count = __builtin_popcount(added);
  int incoming[7];
  for (int segment = 0; segment < 7; ++segment) {
    const int rank = __builtin_popcount(added & ((1 << segment) - 1));
    incoming[segment] = added & (1 << segment)
      ? lround(16 * constrain(progress * count - rank,0.f,1.f)) : 16;
  }
  const int outgoing = lround(16 * max(0.f,1 - 3 * progress));
  numbers::GlyphRows before(font,digit.previous), after(font,digit.current);
  int row = -1;
  const uint8_t *oldBits = nullptr, *newBits = nullptr;
  numbers::drawRows(buffer,x,y,font.digit,font.height,fg,bg,[&](int px,int py) {
    if (py != row) { row = py; oldBits = before.at(py); newBits = after.at(py); }
    const bool old = numbers::GlyphRows::on(oldBits,px);
    const bool next = numbers::GlyphRows::on(newBits,px);
    if (digit.effect == clockfx::DISSOLVE) {
      uint32_t hash = uint32_t(px/2 + 37 * (py/2)) * 0x9e3779b1u;
      hash ^= hash >> 16;
      return ((hash & 255) < progress * 256 ? next : old) ? 16 : 0;
    }
    if (old) return next ? 16 : outgoing;
    if (!next) return 0;
    const bool upper = py * 2 < font.height;
    const int section = px * 37 / font.digit;
    const int segment = section < 10 ? (upper ? 5 : 4) : section >= 26 ? (upper ? 1 : 2)
                      : py * 52 < font.height * 17 ? 0 : py * 52 < font.height * 35 ? 6 : 3;
    return incoming[segment];
  });
}

// The colons on the panel, so that a breathing separator (Settings::separator == 2) can be
// redrawn on its own: a colon is a few pixels wide, the page around it several bands of
// text and digits. Before, every frame (15 a second) rebuilt and sent the whole page.
// Each colon is noted while a band is drawn and given its screen y when that band is shown
// (screenOutput::presentHook); main.cpp clears the list at every full redraw.
namespace colonCache {
struct Colon {
  const numbers::Strike *font;
  int16_t glyphX, x, width, top, height;  // top: in the band until stamped, then on the panel
  uint32_t bg, fg;
  uint8_t mode;
  bool stamped;
};
constexpr int MAX = 16;
static Colon list[MAX];
static int count = 0;
inline void clear() { count = 0; }
inline void note(const numbers::Strike &font, int glyphX, int x, int width, int top, uint32_t bg, uint32_t fg, int mode) {
  if (screenOutput::sink || screenOutput::suppress || count >= MAX) return;  // a preview capture is not the panel
  list[count++] = {&font, int16_t(glyphX), int16_t(x), int16_t(width), int16_t(top), int16_t(font.height), bg, fg, uint8_t(mode), false};
}
// A band went to the panel at y: its colons get their place there (one entry per colon).
inline void stamp(int y) {
  int kept = 0;
  for (int i = 0; i < count; ++i) {
    Colon c = list[i];
    if (!c.stamped) { c.top += y; c.stamped = true; }
    bool duplicate = false;
    for (int j = 0; j < kept && !duplicate; ++j) duplicate = list[j].x == c.x && list[j].top == c.top;
    if (!duplicate) list[kept++] = c;
  }
  count = kept;
}
inline bool breathing() {
  for (int i = 0; i < count; ++i)
    if (list[i].stamped && list[i].mode == 2) return true;
  return false;
}
// Only the breathing colons, through the band buffer: each is filled with its background,
// drawn at today's level and sent clipped to its own rectangle.
inline void redraw(lgfx::LGFX_Sprite &b, uint32_t now) {
  auto *display = b.getParent();
  const int bandHeight = b.height();
  for (int i = 0; i < count; ++i) {
    const Colon &c = list[i];
    if (!c.stamped || c.mode != 2) continue;
    const uint32_t ink = controls::mix(c.bg, c.fg, clockfx::separatorLevel(c.mode, now));
    for (int y = max(0, int(c.top)); y < min(int(display->height()), c.top + c.height); y += bandHeight) {
      const int rows = min(bandHeight, c.top + c.height - y);
      b.fillRect(c.x, 0, c.width, rows, c.bg);
      b.setClipRect(c.x, 0, c.width, rows);
      numbers::glyph(b, *c.font, ':', c.glyphX, c.top - y, ink);
      b.clearClipRect();
      display->setClipRect(c.x, y, c.width, rows);
      b.pushSprite(0, y);
      display->clearClipRect();
    }
  }
}
}  // namespace colonCache

inline void largeClockDigits(lgfx::LGFX_Sprite &buffer, clockfx::Animation &animation,
                             const clockfx::Settings &settings, const numbers::Strike &font,
                             uint32_t color, uint32_t now, int top, int left,
                             uint32_t background = TFT_BLACK, bool regular = false,
                             bool showSeconds = true, bool tight = false) {
  const int height = font.height;
  if (top - 4 >= buffer.height() || top + height + 4 <= 0) return;
  const int width = clockTimeWidth(font,showSeconds,tight);
  const int advance = clockDigitAdvance(font,tight);
  const int count = showSeconds ? 6 : 4;
  const int clipTop = max(0,top), clipBottom = min(int(buffer.height()),top+height);
  bool inverted = false;
  animation.animating = false;
  for (int i = 0; i < count; ++i) {
    const auto &digit = animation.digits[i];
    if (digit.effect == 4 && digit.progress(now) < .8f) inverted = true;
  }
  const uint32_t bg = inverted ? color : background;
  const uint32_t fg = inverted ? background : color;
  if (inverted) buffer.fillRect(left-4,top-4,width+8,height+8,bg);
  int x = left;
  for (int i = 0; i < count; ++i) {
    auto &digit = animation.digits[i];
    const float linear = digit.progress(now);
    digit.animating = linear < 1;
    const float progress = linear >= 1 ? 1 : clockfx::eased(digit.effect, linear);
    animation.animating |= digit.animating;
    if (clipBottom > clipTop) {
      const int glyphX = x - (tight ? font.left : 0);
      buffer.setClipRect(x,clipTop,advance,clipBottom-clipTop);
      const auto draw = [&](char ch,int y,uint32_t ink) { numbers::glyph(buffer,font,ch,glyphX,y,ink); };
      const char visible = progress < .5f ? digit.previous : digit.current;  // eased midpoint
      if (linear >= 1 || digit.effect == 4) draw(digit.current,top,fg);
      else if (digit.effect == 1 || (regular && digit.effect == 5)) {
        draw(visible,top,controls::mix(bg,fg,std::abs(1-2*constrain(progress,0.f,1.f))));
      } else if (digit.effect == 2 || digit.effect == clockfx::DROP) {
        const int direction = digit.effect == 2 ? -1 : 1;
        const int travel = lround(height * progress);
        draw(digit.previous,top+direction*travel,fg);
        draw(digit.current,top+direction*(travel-height),fg);
      } else if (digit.effect == 3) {
        // Fold by changing the visible window of a native glyph.
        const int visibleHeight = max(1,int(lround(height * std::abs(1-2*constrain(progress,0.f,1.f)))));
        const int fold = top + (height-visibleHeight)/2;
        const int lo = max(clipTop,fold), hi = min(clipBottom,fold+visibleHeight);
        if (hi > lo) {
          buffer.setClipRect(x,lo,advance,hi-lo);
          draw(visible,top,fg);
        }
      } else if (digit.effect == clockfx::PULSE) {
        const float phase = max(0.f,(progress-.5f)*2);
        const float level = progress < .5f ? 1-progress*1.5f : .25f+.75f*min(1.f,phase*3);
        draw(visible,top,controls::mix(controls::mix(bg,fg,level),0xffffff,.3f*sinf(phase*3.14159265f)));
      } else {
        drawClockTransition(buffer,font,digit,glyphX,top,constrain(progress,0.f,1.f),bg,fg);
      }
      buffer.clearClipRect();
    }
    x += advance;
    if (i + 1 < count && i % 2 == 1) {
      const int glyphX = x-(tight ? font.colonLeft : 0), colonWidth = clockColonAdvance(font,tight);
      numbers::glyph(buffer,font,':',glyphX,top,
                     controls::mix(bg,fg,clockfx::separatorLevel(settings.separator,now)));
      if (!inverted) colonCache::note(font, glyphX, x, colonWidth, top, bg, fg, settings.separator);
      x += colonWidth;
    }
  }
}
