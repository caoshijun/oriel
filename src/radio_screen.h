#pragma once
// The radio page's two views, drawn in 74-line strips into the row buffer above the status
// bar (320 x 222 landscape, 240 x 296 portrait):
//   Playing: station tile, live badge, name, stream title, buffer, level meter, volume and
//            five buttons (list, previous, play / stop, next, favourite).
//   Browse:  category chips (favourites first) and a page of stations; a tap plays one.
// Swipes on the radio page do not navigate away. Colours follow the theme; the default (black) theme uses
// the radio's own dark palette. Needs text() and ROW_HEIGHT.
#include <initializer_list>
#include <math.h>
#include "radio.h"

namespace radioScreen {
// Palette (24-bit, converted by LovyanGFX), set from the theme by palette() before drawing.
static uint32_t BG, SURFACE, RAISED, TRACK, DIM, INK, SOFT, MUTED, ACCENT, ON_ACCENT, LIVE, LIVE_BG, GOOD, WARN;
constexpr uint32_t TILES[] = {0x2F6F9F, 0xB3533D, 0xA0782C, 0x2E8B6F, 0x8A4FB8, 0x4F5FC7, 0x9C4668, 0x3F7F8F};

enum View : uint8_t { PLAYING, BROWSE };
static View view = PLAYING;
static uint32_t touchedAt = 0;  // browse returns to playing after a while without touches

struct Rect {
  int x, y, w, h;
  bool hit(int px, int py) const { return px >= x && px < x + w && py >= y && py < y + h; }
};

// ---- Helpers ---------------------------------------------------------------------------
inline uint32_t mix(uint32_t a, uint32_t b, float t) {
  uint32_t out = 0;
  for (int shift : {16, 8, 0}) {
    const int x = (a >> shift) & 255, y = (b >> shift) & 255;
    out |= uint32_t(constrain(int(x + (y - x) * t + .5f), 0, 255)) << shift;
  }
  return out;
}
inline void palette() {
  const int theme = screenOutput::theme;
  if (!theme) {  // default black theme: the radio's own dark palette
    BG = screenOutput::background(); SURFACE = 0x121922; RAISED = 0x16202B; TRACK = 0x1C2633; DIM = 0x2A3442;
    INK = 0xF1F4F8; SOFT = 0xC9D2DD; MUTED = 0x8D9AAB; ACCENT = 0xF4B740; ON_ACCENT = 0x1A1206;
    LIVE = 0xFF6B5B; LIVE_BG = 0x2A1512; GOOD = 0x6FD3A0; WARN = 0xF5C451;
    return;
  }
  const themes::Palette &p = themes::palettes[theme];
  BG = p.background; SURFACE = p.surface; RAISED = mix(p.surface, p.ink, .08f); TRACK = mix(p.surface, p.ink, .12f);
  DIM = mix(p.background, p.ink, .25f); INK = p.ink; SOFT = mix(p.ink, p.background, .18f);
  MUTED = mix(p.ink, p.background, .42f); ACCENT = p.accent; ON_ACCENT = p.background;
  LIVE = p.warning; LIVE_BG = mix(p.warning, p.background, .82f); GOOD = p.accent; WARN = p.warning;
}
inline uint32_t tileColor(const char *name) {
  uint32_t h = 2166136261u;  // FNV-1a: the same station always gets the same colour
  for (const char *p = name; *p; ++p) h = (h ^ uint8_t(*p)) * 16777619u;
  return TILES[h % (sizeof(TILES) / sizeof(TILES[0]))];
}
// A short mark for the tile: an all-caps first word ("BBC"), else the initials of up to
// three words, else (CJK and the like) the first characters.
inline String mark(const char *name, int maxLatin, int maxChars) {
  String first;
  const char *p = name;
  while (*p == ' ') ++p;
  while (*p && *p != ' ') first += *p++;
  bool caps = first.length() >= 2 && first.length() <= size_t(maxLatin);
  for (size_t i = 0; i < first.length() && caps; ++i) caps = isupper(uint8_t(first[i])) || isdigit(uint8_t(first[i]));
  if (caps) return first;
  if (uint8_t(name[0]) < 0x80) {
    String initials;
    bool start = true;
    for (const char *q = name; *q && int(initials.length()) < maxLatin; ++q) {
      if (*q == ' ') { start = true; continue; }
      if (start && isalnum(uint8_t(*q))) initials += char(toupper(uint8_t(*q)));
      start = false;
    }
    if (initials.length()) return initials;
  }
  String out;
  int chars = 0;
  for (const char *q = name; *q && chars < maxChars; ++chars) {
    const uint8_t lead = *q;
    const int bytes = lead < 0x80 ? 1 : lead < 0xe0 ? 2 : lead < 0xf0 ? 3 : 4;
    for (int i = 0; i < bytes && *q; ++i) out += *q++;
  }
  return out;
}
inline void hostOf(const char *url, char *out, size_t size) {
  const char *p = strstr(url, "://");
  p = p ? p + 3 : url;
  size_t n = 0;
  while (p[n] && p[n] != '/' && p[n] != ':' && n + 1 < size) ++n;
  memcpy(out, p, n);
  out[n] = 0;
}
// Rounded tile with a vertical gradient and the station's mark; offset is the strip's top.
inline void tile(lgfx::LGFX_Sprite &b, int x, int y, int size, const char *name, int offset, int fontSize) {
  if (y - offset >= ROW_HEIGHT || y + size - offset <= 0) return;
  const uint32_t base = tileColor(name), top = mix(base, 0xFFFFFF, .14f), bottom = mix(base, 0x000000, .38f);
  const int r = max(4, size / 7);
  for (int row = 0; row < size; ++row) {
    const int yy = y + row - offset;
    if (yy < 0 || yy >= ROW_HEIGHT) continue;
    const int edge = row < r ? r - 1 - row : row >= size - r ? row - (size - r) : -1;
    const int inset = edge < 0 ? 0 : r - int(sqrtf(float(r * r - (edge + .5f) * (edge + .5f))) + .5f);
    b.drawFastHLine(x + inset, yy, size - 2 * inset, mix(top, bottom, float(row) / size));
  }
  lcdText::fit(b, mark(name, size >= 60 ? 4 : 3, size >= 60 ? 2 : 1), x + 2, y + (size - fontSize) / 2 - offset, size - 4, fontSize, 0xFFFFFF,
               mix(top, bottom, .5f), true);
}
inline void star(lgfx::LGFX_Sprite &b, int cx, int cy, int radius, uint32_t color, bool filled) {
  int px[10], py[10];
  for (int i = 0; i < 10; ++i) {
    const float a = -1.5707963f + i * 0.6283185f, r = i % 2 ? radius * .45f : radius;
    px[i] = cx + int(lroundf(cosf(a) * r));
    py[i] = cy + int(lroundf(sinf(a) * r));
  }
  for (int i = 0; i < 10; ++i) {
    const int j = (i + 1) % 10;
    if (filled) b.fillTriangle(cx, cy, px[i], py[i], px[j], py[j], color);
    else b.drawLine(px[i], py[i], px[j], py[j], color);
  }
}
inline void bars(lgfx::LGFX_Sprite &b, int x, int bottom, int level, uint32_t on, uint32_t off) {  // Wi-Fi
  for (int i = 0; i < 4; ++i) b.fillRect(x + i * 5, bottom - 3 - i * 3, 3, 3 + i * 3, i < level ? on : off);
}
inline void equalizer(lgfx::LGFX_Sprite &b, int x, int bottom, uint32_t color) {
  const int h[] = {7, 14, 10};
  for (int i = 0; i < 3; ++i) b.fillRect(x + i * 5, bottom - h[i], 3, h[i], color);
}
// Button glyphs, centred on (cx, cy).
enum Glyph : uint8_t { LIST, PREV, PLAY, STOP, NEXT, STAR, STAR_ON, BACK, LEFT, RIGHT };
inline void glyph(lgfx::LGFX_Sprite &b, Glyph g, int cx, int cy, uint32_t color) {
  switch (g) {
    case LIST:
      for (int i = -1; i <= 1; ++i) {
        b.fillCircle(cx - 9, cy + i * 6, 1, color);
        b.fillRect(cx - 5, cy + i * 6 - 1, 15, 2, color);
      }
      break;
    case PREV:
      b.fillRect(cx - 9, cy - 7, 3, 15, color);
      b.fillTriangle(cx - 6, cy, cx + 8, cy - 8, cx + 8, cy + 8, color);
      break;
    case NEXT:
      b.fillRect(cx + 7, cy - 7, 3, 15, color);
      b.fillTriangle(cx + 6, cy, cx - 8, cy - 8, cx - 8, cy + 8, color);
      break;
    case PLAY: b.fillTriangle(cx - 6, cy - 9, cx - 6, cy + 9, cx + 9, cy, color); break;
    case STOP: b.fillRoundRect(cx - 7, cy - 7, 14, 14, 3, color); break;
    case STAR: star(b, cx, cy, 10, color, false); break;
    case STAR_ON: star(b, cx, cy, 10, color, true); break;
    case BACK:
    case LEFT:
      for (int t = 0; t < 2; ++t) {
        b.drawLine(cx + 4, cy - 7 + t, cx - 3, cy + t, color);
        b.drawLine(cx - 3, cy + t, cx + 4, cy + 7 + t, color);
      }
      break;
    case RIGHT:
      for (int t = 0; t < 2; ++t) {
        b.drawLine(cx - 4, cy - 7 + t, cx + 3, cy + t, color);
        b.drawLine(cx + 3, cy + t, cx - 4, cy + 7 + t, color);
      }
      break;
  }
}
// A text line inside the strip at offset (fit: cut with an ellipsis, else scroll).
inline void line(lgfx::LGFX_Sprite &b, const String &value, int x, int y, int w, int size, uint32_t ink, uint32_t bg,
                 int offset, bool center = false, bool fit = false) {
  if (y - offset >= ROW_HEIGHT || y + size + 2 - offset <= 0) return;
  if (fit) lcdText::fit(b, value, x, y - offset, w, size, ink, bg, center);
  else lcdText::draw(b, value, x, y - offset, w, size, ink, bg, center);
}
inline bool inStrip(int y, int h, int offset) { return y - offset < ROW_HEIGHT && y + h - offset > 0; }

// ---- Playing -----------------------------------------------------------------------------
struct PlayingLayout {
  int width, height;
  Rect tile, name, title, badge, buffer, meter, volume, track;
  Rect buttons[5];
  int nameSize;
  bool center;
  int animTop, animBottom;  // rows where something moves (drawPlayingFrame redraws its parts only)
};
inline PlayingLayout playingLayout(bool vertical) {
  PlayingLayout l;
  if (!vertical) {
    l.width = 320; l.height = 222; l.center = false; l.nameSize = 24;
    l.tile = {12, 22, 86, 86};
    l.badge = {110, 22, 198, 16};
    l.name = {110, 42, 198, 26};
    l.title = {110, 72, 198, 16};
    l.buffer = {110, 94, 198, 12};
    l.meter = {12, 114, 296, 16};
    l.volume = {12, 134, 296, 22};
    l.track = {34, 143, 238, 4};
    const int xs[] = {12, 71, 130, 201, 260}, ws[] = {48, 48, 60, 48, 48};
    for (int i = 0; i < 5; ++i) l.buttons[i] = {xs[i], i == 2 ? 162 : 166, ws[i], i == 2 ? 54 : 46};
    l.animTop = 40; l.animBottom = 132;
  } else {
    l.width = 240; l.height = 296; l.center = true; l.nameSize = 24;
    l.tile = {78, 20, 84, 84};
    l.badge = {12, 110, 216, 16};
    l.name = {12, 130, 216, 26};
    l.title = {12, 160, 216, 16};
    l.buffer = {28, 182, 184, 12};
    l.meter = {12, 200, 216, 18};
    l.volume = {12, 222, 216, 22};
    l.track = {34, 231, 158, 4};
    const int xs[] = {8, 54, 100, 150, 196}, ws[] = {38, 42, 46, 42, 38};
    for (int i = 0; i < 5; ++i) l.buttons[i] = {xs[i], i == 2 ? 248 : 250, ws[i], i == 2 ? 44 : 40};
    l.animTop = 128; l.animBottom = 220;
  }
  return l;
}
inline String stateLabel(const radio::Status &s) {
  if (s.state == radio::State::Error) return text(radio::errorKey(s.error));
  if (s.state == radio::State::Connecting) return text("radio.connecting");
  if (s.state == radio::State::Playing) return text("radio.live");
  return text("radio.stopped");
}
inline String formatLabel(const radio::Status &s) {
  if (s.state != radio::State::Playing) return "";
  String v = s.hls ? "HLS " : "";
  v += s.codec == radio::AAC ? "AAC" : "MP3";
  if (s.rate) v += String(" \xC2\xB7 ") + String(s.rate / 1000) + " kHz";
  return v;
}
inline String listName(uint8_t list) {
  if (list == radio::FAVORITES) return text("radio.favorites");
  radio::Category c;
  return radio::store::categoryInfo(list, c) ? String(c.name) : String("");
}
// Top line: the list and the station's place in it (the status bar below has the rest).
inline void statusLine(lgfx::LGFX_Sprite &b, int width, int offset, const radio::Status &s) {
  if (!inStrip(2, 16, offset)) return;
  String left = listName(s.context);
  if (s.total) left += "  " + String(s.position >= 0 ? s.position + 1 : 0) + " / " + String(s.total);
  line(b, left, 12, 3, width - 24, 12, MUTED, BG, offset, false, true);
}
// The level meter: the last few seconds of output peaks, newest on the right.
inline void drawMeter(lgfx::LGFX_Sprite &b, const PlayingLayout &l, const uint8_t *level, int columns, bool active, int offset) {
  const int step = l.meter.w / columns, bw = max(2, step - 2);
  const int x0 = l.meter.x + (l.meter.w - step * columns + 2) / 2;
  for (int i = 0; i < columns; ++i) {
    const int h = active ? max(2, level[i] * l.meter.h / 255) : 2;
    b.fillRoundRect(x0 + i * step, l.meter.y + l.meter.h - h - offset, bw, h, 1, active && h > 2 ? ACCENT : DIM);
  }
}
// An animation frame: only what moves, each in its own rectangle (the meter; the name and
// the title while one of them scrolls). The rest changes with the status, once a second.
inline void drawPlayingFrame(lgfx::LGFX_Sprite &b, const PlayingLayout &l, const radio::Status &s, bool active,
                             const uint8_t *level, int columns, const String &title) {
  if (screenOutput::suppress || screenOutput::sink || !s.id) return;
  auto *display = b.getParent();
  const Rect name = {l.name.x, l.name.y, l.name.w, l.nameSize + 2}, line2 = {l.title.x, l.title.y, l.title.w, 16};
  const Rect parts[] = {l.meter, name, line2};
  const int shown = lcdText::scrolling ? 3 : 1;
  for (int p = 0; p < shown; ++p) {
    const Rect &r = parts[p];
    for (int offset = r.y / ROW_HEIGHT * ROW_HEIGHT; offset < r.y + r.h; offset += ROW_HEIGHT) {
      const int top = max(r.y, offset), bottom = min(r.y + r.h, offset + ROW_HEIGHT);
      b.fillRect(r.x, top - offset, r.w, bottom - top, BG);
      if (p == 0) drawMeter(b, l, level, columns, active, offset);
      else if (p == 1) line(b, s.name, l.name.x, l.name.y, l.name.w, l.nameSize, INK, BG, offset, l.center);
      else line(b, title, l.title.x, l.title.y, l.title.w, 14, SOFT, BG, offset, l.center);
      display->setClipRect(r.x, top, r.w, bottom - top);
      b.pushSprite(0, offset);
      display->clearClipRect();
    }
  }
}
inline void drawPlaying(lgfx::LGFX_Sprite &b, bool vertical, bool animationOnly) {
  const PlayingLayout l = playingLayout(vertical);
  const radio::Status s = radio::status();
  const bool active = radio::active();
  const int volume = radio::volume();
  uint8_t level[48];
  const int columns = vertical ? 36 : 48;
  radio::levels(level, columns);
  const String title = s.title[0] ? String(s.title) : String(s.host);
  if (animationOnly) { drawPlayingFrame(b, l, s, active, level, columns, title); return; }
  for (int offset = 0; offset < l.height; offset += ROW_HEIGHT) {
    b.fillSprite(BG);
    b.setTextDatum(top_left);
    b.setTextSize(1);
    statusLine(b, l.width, offset, s);
    if (!s.id) {
      line(b, text("radio.emptyCategory"), 12, l.height / 2 - 20, l.width - 24, 14, SOFT, BG, offset, true, true);
      line(b, text("radio.addHint"), 12, l.height / 2 + 4, l.width - 24, 12, MUTED, BG, offset, true, true);
      screenOutput::present(b, offset);
      continue;
    }
    tile(b, l.tile.x, l.tile.y, l.tile.w, s.name, offset, 24);
    // Badge: live / connecting / stopped / error, then the format.
    if (inStrip(l.badge.y, l.badge.h, offset)) {
      const String label = stateLabel(s), format = formatLabel(s);
      const bool live = s.state == radio::State::Playing, error = s.state == radio::State::Error;
      const int lw = min(l.badge.w, lcdText::width(b, label, 12) + (live ? 22 : 14));
      const int fw = format.length() ? lcdText::width(b, format, 12) : 0;
      int x = l.center ? l.badge.x + (l.badge.w - lw - (fw ? fw + 10 : 0)) / 2 : l.badge.x;
      const uint32_t fill = live ? LIVE_BG : error ? LIVE_BG : SURFACE, ink = live || error ? LIVE : SOFT;
      b.fillRoundRect(x, l.badge.y - offset, lw, l.badge.h, 8, fill);
      if (live) b.fillCircle(x + 9, l.badge.y + 8 - offset, 3, LIVE);
      line(b, label, x + (live ? 16 : 7), l.badge.y + 2, lw - (live ? 20 : 12), 12, ink, fill, offset, false, true);
      if (fw) line(b, format, x + lw + 10, l.badge.y + 2, fw + 2, 12, MUTED, BG, offset);
    }
    line(b, s.name, l.name.x, l.name.y, l.name.w, l.nameSize, INK, BG, offset, l.center);
    line(b, title, l.title.x, l.title.y, l.title.w, 14, SOFT, BG, offset, l.center);
    // Buffer: how many seconds of audio wait in the stream ring.
    if (inStrip(l.buffer.y, l.buffer.h, offset) && active) {
      const String label = text("radio.buffer");
      const int lw = lcdText::width(b, label, 12);
      line(b, label, l.buffer.x, l.buffer.y, lw + 2, 12, MUTED, BG, offset);
      const uint32_t ms = s.bytesPerSecond ? uint32_t(uint64_t(s.buffered) * 1000 / s.bytesPerSecond) : 0;
      const String secs = s.bytesPerSecond ? String(ms / 1000.0f, 1) + " s" : String("--");
      const int sw = 40, bx = l.buffer.x + lw + 8, bw = l.buffer.w - lw - 8 - sw - 6;
      b.fillRoundRect(bx, l.buffer.y + 4 - offset, bw, 4, 2, TRACK);
      const int fill = s.capacity ? int(int64_t(bw) * s.buffered / s.capacity) : 0;
      if (fill > 0) b.fillRoundRect(bx, l.buffer.y + 4 - offset, max(4, fill), 4, 2, fill * 4 < bw ? WARN : GOOD);
      line(b, secs, bx + bw + 6, l.buffer.y, sw, 12, MUTED, BG, offset);
    }
    // Level meter: the last few seconds of output peaks, newest on the right.
    if (inStrip(l.meter.y, l.meter.h, offset)) drawMeter(b, l, level, columns, active, offset);
    // Volume: speaker, track, value.
    if (inStrip(l.volume.y, l.volume.h, offset)) {
      const int cy = l.track.y + 2 - offset;
      b.fillRect(l.volume.x, cy - 3, 4, 7, MUTED);
      b.fillTriangle(l.volume.x + 2, cy, l.volume.x + 10, cy - 7, l.volume.x + 10, cy + 7, MUTED);
      b.fillRoundRect(l.track.x, l.track.y - offset, l.track.w, l.track.h, 2, TRACK);
      const int fill = l.track.w * volume / 100;
      if (fill > 0) b.fillRoundRect(l.track.x, l.track.y - offset, max(4, fill), l.track.h, 2, ACCENT);
      b.fillCircle(l.track.x + fill, cy, 6, INK);
      line(b, String(volume), l.track.x + l.track.w + 8, l.track.y - 5, 28, 12, SOFT, BG, offset, false);
    }
    // Buttons.
    for (int i = 0; i < 5; ++i) {
      const Rect &r = l.buttons[i];
      if (!inStrip(r.y, r.h, offset)) continue;
      const bool main = i == 2;
      b.fillRoundRect(r.x, r.y - offset, r.w, r.h, main ? r.h / 2 : 12, main ? ACCENT : SURFACE);
      const Glyph g = i == 0 ? LIST : i == 1 ? PREV : i == 2 ? (active ? STOP : PLAY) : i == 3 ? NEXT
                    : s.favorite ? STAR_ON : STAR;
      glyph(b, g, r.x + r.w / 2, r.y + r.h / 2 - offset, main ? ON_ACCENT : i == 4 && s.favorite ? ACCENT : INK);
    }
    screenOutput::present(b, offset);
  }
}

// ---- Browse ------------------------------------------------------------------------------
constexpr int MAX_ROWS = 6;
struct Row {
  uint8_t category, flags, codec;
  uint16_t id;
  char name[radio::NAME_BYTES];
  char meta[48];
};
static uint8_t list = radio::FAVORITES;  // the chip shown
static int page = 0, chipFirst = 0;
static Row rows[MAX_ROWS];
static int rowCount = 0, listTotal = 0;
static uint32_t rowsRevision = 0;
static uint8_t rowsList = 255;
static int rowsPage = -1, rowsPer = 0;

struct BrowseLayout {
  int width, height, rows, rowHeight, listTop;
  Rect back, chips, prev, next;
};
inline BrowseLayout browseLayout(bool vertical) {
  BrowseLayout l;
  l.width = vertical ? 240 : 320;
  l.height = vertical ? 296 : 222;
  l.rows = vertical ? 6 : 4;
  l.rowHeight = 32;
  l.listTop = 68;
  l.back = {4, 0, 40, 34};
  l.chips = {12, 36, l.width - 24, 26};
  l.prev = {8, l.height - 24, 64, 22};
  l.next = {l.width - 72, l.height - 24, 64, 22};
  return l;
}
// Chips: favourites, then the categories, from chipFirst; arrows when they do not all fit.
struct Chip { Rect r; int kind; uint8_t list; String label; };  // kind 0 list, -1 / 1 scroll
inline int chips(lgfx::LGFX_Sprite &b, const BrowseLayout &l, Chip *out, int max) {
  radio::Category cats[radio::store::MAX_CATEGORIES];
  const int n = radio::store::categories(cats);
  const int total = n + 1;
  chipFirst = constrain(chipFirst, 0, total - 1);
  int count = 0, x = l.chips.x;
  const int right = l.chips.x + l.chips.w;
  if (chipFirst > 0) {
    out[count++] = {{x, l.chips.y, 26, l.chips.h}, -1, 0, ""};
    x += 32;
  }
  for (int i = chipFirst; i < total && count < max - 1; ++i) {
    const uint8_t id = i == 0 ? radio::FAVORITES : cats[i - 1].id;
    const int c = i == 0 ? radio::store::count(radio::FAVORITES) : cats[i - 1].count;
    const String label = (i == 0 ? String(text("radio.favorites")) : String(cats[i - 1].name)) + "  " + c;
    const int w = min(l.chips.w, lcdText::width(b, label, 12) + 22 + (i == 0 ? 18 : 0));
    const bool more = i + 1 < total;
    if (x + w > right - (more ? 32 : 0) && count > (chipFirst > 0 ? 1 : 0)) {
      out[count++] = {{right - 26, l.chips.y, 26, l.chips.h}, 1, 0, ""};
      return count;
    }
    out[count++] = {{x, l.chips.y, w, l.chips.h}, 0, id, label};
    x += w + 6;
  }
  return count;
}
struct Collect { int first, n; Row *rows; int *count; };
inline void loadRows(const BrowseLayout &l) {
  const uint32_t rev = radio::revision();
  if (rowsList == list && rowsPage == page && rowsPer == l.rows && rowsRevision == rev) return;
  listTotal = radio::store::count(list);
  const int pages = max(1, (listTotal + l.rows - 1) / l.rows);
  page = constrain(page, 0, pages - 1);
  rowCount = 0;
  Collect c{page * l.rows, l.rows, rows, &rowCount};
  radio::store::each(list, [](const radio::Station &st, int position, void *context) {
    auto *c = static_cast<Collect *>(context);
    if (position < c->first) return true;
    if (*c->count >= c->n) return false;
    Row &r = c->rows[(*c->count)++];
    r.category = st.category;
    r.flags = st.flags;
    r.codec = st.codec;
    r.id = st.id;
    strlcpy(r.name, st.name, sizeof(r.name));
    hostOf(st.url, r.meta, sizeof(r.meta));
    return true;
  }, &c);
  if (list == radio::FAVORITES)  // favourites show the category instead of the host
    for (int i = 0; i < rowCount; ++i) {
      radio::Category cat;
      if (radio::store::categoryInfo(rows[i].category, cat)) strlcpy(rows[i].meta, cat.name, sizeof(rows[i].meta));
    }
  rowsList = list;
  rowsPage = page;
  rowsPer = l.rows;
  rowsRevision = rev;
}
inline void drawBrowse(lgfx::LGFX_Sprite &b, bool vertical) {
  const BrowseLayout l = browseLayout(vertical);
  loadRows(l);
  const radio::Status s = radio::status();
  const bool active = radio::active();
  const int pages = max(1, (listTotal + l.rows - 1) / l.rows);
  Chip chipList[12];
  const int chipCount = chips(b, l, chipList, 12);
  for (int offset = 0; offset < l.height; offset += ROW_HEIGHT) {
    b.fillSprite(BG);
    b.setTextDatum(top_left);
    b.setTextSize(1);
    if (inStrip(0, 34, offset)) {
      glyph(b, BACK, l.back.x + l.back.w / 2, l.back.y + l.back.h / 2 - offset, INK);
      line(b, text("radio.browse"), 48, 9, l.width - 120, 14, INK, BG, offset, false, true);
      const String count = String(page + 1) + " / " + pages;
      const int w = lcdText::width(b, count, 12);
      line(b, count, l.width - 12 - w, 10, w, 12, MUTED, BG, offset);
    }
    for (int i = 0; i < chipCount; ++i) {
      const Chip &c = chipList[i];
      if (!inStrip(c.r.y, c.r.h, offset)) continue;
      const bool on = c.kind == 0 && c.list == list;
      const uint32_t fill = on ? ACCENT : SURFACE;
      b.fillRoundRect(c.r.x, c.r.y - offset, c.r.w, c.r.h, c.r.h / 2, fill);
      if (c.kind) glyph(b, c.kind < 0 ? LEFT : RIGHT, c.r.x + c.r.w / 2, c.r.y + c.r.h / 2 - offset, SOFT);
      else {
        const int star = c.list == radio::FAVORITES ? 18 : 0;  // the favourites chip leads with a star
        if (star) radioScreen::star(b, c.r.x + 18, c.r.y + c.r.h / 2 - offset, 6, on ? ON_ACCENT : ACCENT, true);
        line(b, c.label, c.r.x + 11 + star, c.r.y + 7, c.r.w - 22 - star, 12, on ? ON_ACCENT : SOFT, fill, offset, false, true);
      }
    }
    if (!rowCount && inStrip(l.listTop, 60, offset)) {
      line(b, text(list == radio::FAVORITES ? "radio.emptyFavorites" : "radio.emptyCategory"), 12, l.listTop + 24,
           l.width - 24, 14, MUTED, BG, offset, true, true);
    }
    for (int i = 0; i < rowCount; ++i) {
      const Row &r = rows[i];
      const int y = l.listTop + i * l.rowHeight;
      if (!inStrip(y, l.rowHeight, offset)) continue;
      const bool current = r.category == s.category && r.id == s.id;
      const uint32_t fill = current ? RAISED : BG;
      if (current) b.fillRoundRect(6, y + 1 - offset, l.width - 12, l.rowHeight - 2, 9, RAISED);
      tile(b, 12, y + 4, 26, r.name, offset, 12);
      const int textW = l.width - 50 - 34;
      line(b, r.name, 46, y + 3, textW, 14, current ? ACCENT : INK, fill, offset, false, true);
      line(b, r.meta, 46, y + 19, textW, 12, MUTED, fill, offset, false, true);
      if (current && active) equalizer(b, l.width - 30, y + 24 - offset, ACCENT);
      else if (list != radio::FAVORITES && (r.flags & radio::store::FAVORITE))
        star(b, l.width - 24, y + l.rowHeight / 2 - offset, 6, MUTED, true);
    }
    if (inStrip(l.prev.y, l.prev.h, offset) && pages > 1) {
      for (const Rect &r : {l.prev, l.next}) b.fillRoundRect(r.x, r.y - offset, r.w, r.h, 8, SURFACE);
      glyph(b, LEFT, l.prev.x + l.prev.w / 2, l.prev.y + l.prev.h / 2 - offset, page > 0 ? INK : DIM);
      glyph(b, RIGHT, l.next.x + l.next.w / 2, l.next.y + l.next.h / 2 - offset, page + 1 < pages ? INK : DIM);
      // Page dots between the arrows (up to 10).
      const int dots = min(pages, 10), span = dots * 10;
      for (int d = 0; d < dots; ++d)
        b.fillCircle(l.width / 2 - span / 2 + d * 10 + 5, l.prev.y + l.prev.h / 2 - offset, d == min(page, 9) ? 3 : 2,
                     d == min(page, 9) ? INK : DIM);
    }
    screenOutput::present(b, offset);
  }
}

// ---- Input -------------------------------------------------------------------------------
inline void draw(lgfx::LGFX_Sprite &b, bool vertical, bool animationOnly) {
  palette();
  if (view == BROWSE) {
    if (!animationOnly) drawBrowse(b, vertical);
  } else drawPlaying(b, vertical, animationOnly);
}
// Animation frames are worth drawing: the meter moves or a line scrolls.
inline bool animating() { return view == PLAYING && (radio::active() || lcdText::scrolling); }
inline void openBrowse(bool vertical) {
  const radio::Status s = radio::status();
  list = s.id ? s.context : radio::FAVORITES;
  if (list != radio::FAVORITES) {
    radio::Category c;
    if (!radio::store::categoryInfo(list, c)) list = radio::FAVORITES;
  }
  if (list == radio::FAVORITES && !radio::store::count(radio::FAVORITES)) {
    radio::Category cats[radio::store::MAX_CATEGORIES];
    if (radio::store::categories(cats)) list = cats[0].id;
  }
  const int rowsPerPage = browseLayout(vertical).rows;
  page = s.position >= 0 && list == s.context ? s.position / rowsPerPage : 0;
  rowsPage = -1;
  // Scroll the chips so the selected one shows.
  radio::Category cats[radio::store::MAX_CATEGORIES];
  const int n = radio::store::categories(cats);
  chipFirst = 0;
  for (int i = 0; i < n; ++i)
    if (cats[i].id == list && i + 1 > 2) chipFirst = i - 1;
  view = BROWSE;
  touchedAt = millis();
}
// The volume track's touch area on the playing screen, and the value at x.
inline bool volumeZone(int x, int y, bool vertical) {
  if (view != PLAYING) return false;
  const PlayingLayout l = playingLayout(vertical);
  return y >= l.volume.y - 8 && y < l.volume.y + l.volume.h + 6 && x >= l.track.x - 12 && x < l.track.x + l.track.w + 12;
}
inline int volumeAt(int x, bool vertical) {
  const PlayingLayout l = playingLayout(vertical);
  return constrain((x - l.track.x) * 100 / l.track.w, 0, 100);
}
inline void toggleFavorite() {
  const radio::Status s = radio::status();
  if (!s.id) return;
  String error;
  if (radio::store::setFavorite(s.category, s.id, !s.favorite, error)) radio::listChanged();
}
// A tap; true when it changed something (redraw).
inline bool tap(int x, int y, bool vertical, lgfx::LGFX_Sprite &b) {
  touchedAt = millis();
  if (view == PLAYING) {
    const PlayingLayout l = playingLayout(vertical);
    for (int i = 0; i < 5; ++i) {
      const Rect r = {l.buttons[i].x - 3, l.buttons[i].y - 4, l.buttons[i].w + 6, l.buttons[i].h + 8};
      if (!r.hit(x, y)) continue;
      switch (i) {
        case 0: openBrowse(vertical); break;
        case 1: radio::step(-1); break;
        case 2: radio::toggle(); break;
        case 3: radio::step(1); break;
        case 4: toggleFavorite(); break;
      }
      return true;
    }
    if (l.tile.hit(x, y) || l.name.hit(x, y)) { openBrowse(vertical); return true; }
    if (volumeZone(x, y, vertical)) { radio::setVolume(volumeAt(x, vertical)); return true; }
    return false;
  }
  const BrowseLayout l = browseLayout(vertical);
  if (Rect{0, 0, 72, 34}.hit(x, y)) { view = PLAYING; return true; }
  Chip chipList[12];
  const int chipCount = chips(b, l, chipList, 12);
  for (int i = 0; i < chipCount; ++i) {
    const Chip &c = chipList[i];
    if (!Rect{c.r.x - 2, c.r.y - 5, c.r.w + 4, c.r.h + 10}.hit(x, y)) continue;
    if (c.kind) chipFirst += c.kind;
    else if (c.list != list) {
      list = c.list;
      page = 0;
    }
    return true;
  }
  loadRows(l);
  const int pages = max(1, (listTotal + l.rows - 1) / l.rows);
  if (pages > 1 && Rect{0, l.prev.y - 6, l.width / 3, l.height - l.prev.y + 6}.hit(x, y)) {
    page = max(0, page - 1);
    return true;
  }
  if (pages > 1 && Rect{l.width * 2 / 3, l.prev.y - 6, l.width / 3, l.height - l.prev.y + 6}.hit(x, y)) {
    page = min(pages - 1, page + 1);
    return true;
  }
  if (y >= l.listTop && y < l.listTop + l.rows * l.rowHeight) {
    const int i = (y - l.listTop) / l.rowHeight;
    if (i >= rowCount) return false;
    radio::play(list, rows[i].category, rows[i].id);
    view = PLAYING;
    return true;
  }
  return false;
}
// Back to the playing screen after 20 s without a touch on the browse screen.
inline bool tick(uint32_t now) {
  if (view == BROWSE && uint32_t(now - touchedAt) >= 20000) {
    view = PLAYING;
    return true;
  }
  return false;
}
}  // namespace radioScreen
