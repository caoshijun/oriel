#pragma once
#include "native_number_data.h"
#include "edge_coverage.h"
#include <LovyanGFX.hpp>

namespace numbers {
inline int glyphIndex(char glyph) {
  if (glyph >= '0' && glyph <= '9') return glyph - '0';
  return glyph == ':' ? 10 : glyph == '.' ? 11 : glyph == '+' ? 13 : 12;
}
inline int advance(const Strike &font, char glyph) {
  return glyph == ':' || glyph == '.' ? font.punctuation : font.digit;
}
inline int textWidth(const Strike &font, const char *text) {
  int width = 0;
  for (const char *p = text; *p; ++p) width += advance(font,*p);
  return width;
}

struct GlyphRows {
  const uint8_t *cursor, *bits = nullptr;
  int stride, end = 0;
  GlyphRows(const Strike &font, char glyph)
    : cursor(nativePixels + font.offsets[glyphIndex(glyph)]), stride((advance(font,glyph)+7)/8) {}
  const uint8_t *at(int row) {
    while (end <= row) {
      end += *cursor++;
      bits = cursor;
      cursor += stride;
    }
    return bits;
  }
  static bool on(const uint8_t *row, int x) {
    return row[x / 8] & (0x80 >> (x % 8));
  }
};

template <typename Width>
inline const Strike *fit(bool regular, int available, int height, Width width) {
  const Strike *selected = nullptr;
  for (const auto &font : strikes[regular]) {
    if (font.height > height) break;
    if (width(font) <= available) selected = &font;
  }
  return selected;
}

template <typename Sample>
inline void drawRows(lgfx::LGFX_Sprite &b, int left, int top, int width, int height,
                     uint32_t foreground, uint32_t background, Sample sample) {
  uint32_t shades[17];
  for (int i = 1; i <= 16; ++i) shades[i] = edgeCoverage::blend(background,foreground,i);
  for (int y = max(0,-top); y < min(height,int(b.height())-top); ++y) {
    int run = 0, previous = 0;
    for (int x = 0; x <= width; ++x) {
      const int opacity = x < width ? sample(x,y) : 0;
      if (opacity == previous) continue;
      if (previous) b.fillRect(left+run,top+y,x-run,1,shades[previous]);
      run = x;
      previous = opacity;
    }
  }
}

inline void glyph(lgfx::LGFX_Sprite &b, const Strike &font, char ch, int left, int top, uint32_t color) {
  const int width = advance(font,ch);
  GlyphRows rows(font,ch);
  for (int y = max(0,-top); y < min(int(font.height),int(b.height())-top); ++y) {
    const auto *bits = rows.at(y);
    int start = -1;
    for (int x = 0; x <= width; ++x) {
      const bool on = x < width && GlyphRows::on(bits,x);
      if (on && start < 0) start = x;
      if (!on && start >= 0) {
        b.fillRect(left+start,top+y,x-start,1,color);
        start = -1;
      }
    }
  }
}

inline int valueHeight(int height, bool regular) { return regular ? height : height + height/5; }

inline void value(lgfx::LGFX_Sprite &b, const char *text, int left, int top, int width,
                  int height, bool regular, uint32_t color, uint32_t, bool center = false) {
  const int maximum = valueHeight(height,regular);
  if (!*text || top >= b.height() || top + maximum <= 0) return;
  const auto *font = fit(regular,width,maximum,[&](const Strike &s){return textWidth(s,text);});
  if (!font) return;
  int x = left + (center ? (width - textWidth(*font,text)) / 2 : 0);
  for (const char *p = text; *p; ++p) {
    glyph(b,*font,*p,x,top,color);
    x += advance(*font,*p);
  }
}
}
