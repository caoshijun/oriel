#pragma once
#include "ui_fonts.h"
#include "text_scroll.h"

namespace lcdText {
static uint32_t frameTime = 0, scrollStart = 0;
static bool scrolling = false;
inline void restart() { scrollStart = frameTime; }
inline void beginFrame(uint32_t now) { frameTime = now; scrolling = false; }
inline void paint(lgfx::LGFXBase &b, const String &value, int x, int top, int available,
                  uint32_t ink, uint32_t bg, bool center = false) {
  if (value.isEmpty() || available <= 0 || top >= b.height() || top+b.fontHeight()+1 <= 0) return;
  const int measured = b.textWidth(value);
  const int overflow = max(0,measured-available);
  scrolling |= overflow > 0;
  const int origin = x + (overflow ? -textScroll::offset(overflow,uint32_t(frameTime-scrollStart))
                                 : center ? (available-measured)/2 : 0);
  int32_t oldX,oldY,oldW,oldH;
  b.getClipRect(&oldX,&oldY,&oldW,&oldH);
  const int left = max(int(oldX),x), right = min(int(oldX+oldW),x+available);
  const int start = max(int(oldY),top), bottom = min(int(oldY+oldH),top+b.fontHeight()+1);
  if (right <= left || bottom <= start) return;
  b.setClipRect(left,start,right-left,bottom-start);
  b.fillRect(left,start,right-left,bottom-start,bg);
  b.setTextColor(ink,bg);
  b.setTextDatum(top_left);
  b.drawString(value,origin,top);
  b.setClipRect(oldX,oldY,oldW,oldH);
}
// True when the font has every glyph of the text (missing glyphs would draw as gaps).
inline bool covers(const lgfx::IFont *font, const String &value) {
  lgfx::FontMetrics metrics;
  for (const char *p = value.c_str(); *p;) {
    const uint8_t lead = *p;
    uint32_t code = lead;
    int extra = lead < 0x80 ? 0 : lead < 0xe0 ? 1 : lead < 0xf0 ? 2 : 3;
    if (extra) code = lead & (0x3f >> extra);
    ++p;
    for (; extra && *p; --extra, ++p) code = (code << 6) | (uint8_t(*p) & 0x3f);
    if (code >= 0x80 && (code > 0xffff || !font->updateFontMetric(&metrics, uint16_t(code)))) return false;
  }
  return true;
}
// The 18 / 24 px fonts are subsets: text they cannot show (CJK titles, user text) drops to
// 18 or 14 px, whose fonts carry efontCN (Chinese, English) or every locale string.
inline int fitSize(int size, const String &value) {
  if (size < 18 || size >= 28 || covers(ui::fontFor(size), value)) return size;
  if (size >= 24 && covers(ui::fontFor(18), value)) return 18;
  return 14;
}
inline int width(lgfx::LGFX_Sprite &b, const String &value, int size) {
  ui::setFont(b,fitSize(size,value));
  return b.textWidth(value);
}
// Like draw(), but text wider than the box is cut with an ellipsis instead of scrolling
// (lists, where a dozen scrolling lines would keep the whole screen redrawing).
inline void fit(lgfx::LGFXBase &b, const String &value, int x, int top, int available,
                int size, uint32_t ink, uint32_t bg, bool center = false) {
  const int used = fitSize(size, value);
  ui::setFont(b, used);
  String shown = value;
  if (b.textWidth(shown) > available) {
    while (shown.length() > 1 && b.textWidth(shown + "\xE2\x80\xA6") > available) {
      int cut = shown.length() - 1;
      while (cut > 0 && (uint8_t(shown[cut]) & 0xc0) == 0x80) --cut;  // whole UTF-8 characters
      shown = shown.substring(0, cut);
    }
    shown += "\xE2\x80\xA6";  // …
  }
  paint(b, shown, x, top + (size - used) / 2, available, ink, bg, center);
}
inline void draw(lgfx::LGFXBase &b, const String &value, int x, int top, int available,
                 int size, uint32_t ink, uint32_t bg, bool center = false) {
  const int used = fitSize(size,value);
  ui::setFont(b,used);
  paint(b,value,x,top+(size-used)/2,available,ink,bg,center);
}
}
