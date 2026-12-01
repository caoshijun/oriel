#pragma once
// Plain-text reader for the SD card app (UTF-8 files; the web upload converts GBK and the
// rest). A page is laid out from its first byte: up to 3 KB are read and broken into lines
// that fit the screen (CJK by character, Latin text at spaces when it can). Going back uses
// the pages seen since the book was opened, else lays out again from an earlier line start.
// The position of the last 8 books is kept in NVS ("books"). Header-only; included by sd_screen.h.
#include <Preferences.h>
#include "prefs_util.h"
#include "sd_card.h"

namespace bookReader {
constexpr size_t WINDOW = 3072;   // bytes read for one page (a full page needs well under this)
constexpr int MAX_LINES = 32, HISTORY = 32, RECENT = 8;
static const uint8_t SIZES[] = {12, 14, 24};

struct Line { uint16_t from, length; };
static String path, title;
static uint32_t fileSize = 0, start = 0, next = 0;
static uint32_t history[HISTORY];
static int historyCount = 0, lineCount = 0, turns = 0;
static uint8_t sizeIndex = 1;
static char *window = nullptr;
static size_t windowLength = 0;
static Line lines[MAX_LINES];
static bool isOpen = false, laidOut = false, toolbar = false;

inline const lgfx::IFont *font() {
  const uint8_t s = SIZES[sizeIndex];
  return s >= 24 ? &fonts::efontCN_24 : s >= 14 ? &fonts::efontCN_14 : &fonts::efontCN_12;
}
inline int lineHeight() { return SIZES[sizeIndex] + (SIZES[sizeIndex] >= 24 ? 6 : 5); }
constexpr int TOP = 6, STATUS = 18, MARGIN = 8;
inline int lineRoom(int screenHeight) { return min(MAX_LINES, (screenHeight - TOP - STATUS) / lineHeight()); }

// ---- Saved positions --------------------------------------------------------------------
inline String keyOf(const String &p) {
  uint32_t h = 2166136261u;
  for (size_t i = 0; i < p.length(); ++i) h = (h ^ uint8_t(p[i])) * 16777619u;
  char key[12];
  snprintf(key, sizeof(key), "b%08x", unsigned(h));
  return key;
}
inline uint32_t savedPosition(const String &p) {
  Preferences store;
  if (!openSaved(store, "books")) return 0;
  const uint32_t at = store.getUInt(keyOf(p).c_str(), 0);
  store.end();
  return at;
}
inline void savePosition() {
  if (!isOpen) return;
  Preferences store;
  if (!store.begin("books", false)) return;
  const String key = keyOf(path);
  store.putUInt(key.c_str(), start);
  store.putUChar("size", sizeIndex);
  // Most recent first; the ninth book's position is forgotten.
  String order = store.getString("order", ""), kept = key;
  int n = 1;
  for (int from = 0; from < int(order.length());) {
    int comma = order.indexOf(',', from);
    if (comma < 0) comma = order.length();
    const String item = order.substring(from, comma);
    from = comma + 1;
    if (item.isEmpty() || item == key) continue;
    if (n++ < RECENT) { kept += ','; kept += item; }
    else store.remove(item.c_str());
  }
  store.putString("order", kept);
  store.end();
  turns = 0;
}
inline uint8_t savedSize() {
  Preferences store;
  if (!openSaved(store, "books")) return 1;
  const uint8_t s = store.getUChar("size", 1);
  store.end();
  return s < sizeof(SIZES) ? s : 1;
}
// Percent read for the list, -1 when never opened.
inline int percentOf(const String &p, uint32_t size) {
  Preferences store;
  if (!openSaved(store, "books")) return -1;
  const String key = keyOf(p);
  const bool known = store.isKey(key.c_str());
  const uint32_t at = known ? store.getUInt(key.c_str(), 0) : 0;
  store.end();
  return !known ? -1 : size ? int(uint64_t(at) * 100 / size) : 0;
}

// ---- File access -------------------------------------------------------------------------
inline bool readAt(uint32_t at) {
  windowLength = 0;
  sdcard::Lock lock;
  sdcard::borrow();
  File file = sdcard::fs().open(path);
  if (!file) { sdcard::failed(); return false; }
  file.seek(at);
  windowLength = file.read(reinterpret_cast<uint8_t *>(window), WINDOW);
  file.close();
  return true;
}
// Moves an offset forward to the start of a UTF-8 character.
inline uint32_t boundary(uint32_t at) {
  if (at >= fileSize || !readAt(at)) return min(at, fileSize);
  size_t i = 0;
  while (i < windowLength && i < 4 && (uint8_t(window[i]) & 0xc0) == 0x80) ++i;
  return at + i;
}
// True when the bytes are UTF-8 (a character cut at the end is fine).
inline bool utf8(const char *s, size_t n) {
  for (size_t i = 0; i < n;) {
    const uint8_t c = s[i];
    const size_t k = c < 0x80 ? 1 : (c & 0xe0) == 0xc0 ? 2 : (c & 0xf0) == 0xe0 ? 3 : (c & 0xf8) == 0xf0 ? 4 : 0;
    if (!k || (k == 2 && c < 0xc2)) return false;
    if (i + k > n) return true;
    for (size_t j = 1; j < k; ++j) if ((uint8_t(s[i + j]) & 0xc0) != 0x80) return false;
    i += k;
  }
  return true;
}

// ---- Layout ------------------------------------------------------------------------------
inline int charWidth(lgfx::LGFX_Sprite &b, const char *s, size_t n) {
  static uint8_t ascii[3][96];  // per font size, 0 = not measured yet
  if (n == 1) {
    const uint8_t c = s[0];
    if (c < 32 || c > 126) return c == '\t' ? charWidth(b, " ", 1) : 0;
    uint8_t &w = ascii[sizeIndex][c - 32];
    if (!w) { char t[2] = {char(c), 0}; w = max(1, int(b.textWidth(t))); }
    return w;
  }
  char t[5] = {};
  memcpy(t, s, n);
  const int w = b.textWidth(t);
  return w > 0 ? w : SIZES[sizeIndex];
}
// Lays out the page starting at `from` (window read already); fills lines and returns its end.
inline uint32_t layout(lgfx::LGFX_Sprite &b, uint32_t from, int maxWidth, int room, Line *out, int &count) {
  b.setFont(font());
  b.setTextSize(1);
  count = 0;
  size_t pos = 0;
  const bool lastWindow = from + windowLength >= fileSize;
  while (count < room && pos < windowLength) {
    const size_t lineStart = pos;
    int width = 0;
    long space = -1;
    bool ended = false;
    long lineEnd = -1;  // set when a line break ends the line (the break is not drawn)
    while (pos < windowLength) {
      const uint8_t c = window[pos];
      if (c == '\n') { lineEnd = pos; ++pos; ended = true; break; }
      const size_t n = c < 0x80 ? 1 : (c & 0xe0) == 0xc0 ? 2 : (c & 0xf0) == 0xe0 ? 3 : (c & 0xf8) == 0xf0 ? 4 : 1;
      if (pos + n > windowLength) break;  // a character cut by the window: next page
      const int w = charWidth(b, window + pos, n);
      if (width + w > maxWidth && pos > lineStart) {
        // Latin words wrap at the last space of the line when that leaves half the line.
        if (space > long(lineStart) && c != ' ' && c < 0x80 && width > maxWidth / 2) pos = space + 1;
        ended = true;
        break;
      }
      if (c == ' ') space = pos;
      width += w;
      pos += n;
    }
    if (!ended && pos >= windowLength && !lastWindow && count) { pos = lineStart; break; }  // finish on the next page
    out[count++] = {uint16_t(lineStart), uint16_t((lineEnd >= 0 ? size_t(lineEnd) : pos) - lineStart)};
    if (!ended && pos >= windowLength) break;
  }
  return from + pos;
}
inline bool prepare(lgfx::LGFX_Sprite &b, int screenWidth, int screenHeight) {
  if (laidOut) return true;
  if (!readAt(start)) return false;
  next = layout(b, start, screenWidth - 2 * MARGIN, lineRoom(screenHeight), lines, lineCount);
  if (next <= start && start < fileSize) next = min(fileSize, start + 1);
  laidOut = true;
  return true;
}

// ---- Opening and paging ----------------------------------------------------------------
// False when the file cannot be read or is not UTF-8 (key: "sd.badText").
inline bool open(const String &file, const char *name) {
  if (!window) window = static_cast<char *>(malloc(WINDOW));
  if (!window) return false;
  path = file;
  title = name;
  {
    sdcard::Lock lock;
    sdcard::borrow();
    File f = sdcard::fs().open(path);
    if (!f) return false;
    fileSize = f.size();
    f.close();
  }
  isOpen = true;
  sizeIndex = savedSize();
  start = 0;
  if (!readAt(0) || !utf8(window, windowLength)) { isOpen = false; return false; }
  const uint32_t at = savedPosition(path);
  start = at < fileSize ? boundary(at) : 0;
  if (start == 0 && windowLength >= 3 && !memcmp(window, "\xEF\xBB\xBF", 3)) start = 3;  // BOM
  historyCount = 0;
  laidOut = false;
  toolbar = false;
  turns = 0;
  return true;
}
inline void close() {
  if (isOpen) savePosition();
  isOpen = false;
  free(window);
  window = nullptr;
  windowLength = 0;
}
inline void turned() { laidOut = false; if (++turns >= 20) savePosition(); }
inline void forward() {
  if (next >= fileSize) return;
  if (historyCount == HISTORY) { memmove(history, history + 1, sizeof(history) - sizeof(history[0])); --historyCount; }
  history[historyCount++] = start;
  start = next;
  turned();
}
inline void backward(lgfx::LGFX_Sprite &b, int screenWidth, int screenHeight) {
  if (historyCount) { start = history[--historyCount]; turned(); return; }
  if (!start) return;
  // Lay out again from a line start up to ~4 KB earlier until the page that reaches here.
  uint32_t anchor = start > 4096 ? start - 4096 : 0;
  if (anchor && readAt(anchor)) {
    for (size_t i = 0; i < windowLength && anchor + i < start; ++i)
      if (window[i] == '\n') { anchor += i + 1; break; }
  }
  anchor = boundary(anchor);
  uint32_t page = anchor;
  Line scratch[MAX_LINES];
  int n;
  for (int guard = 0; guard < 64; ++guard) {
    if (!readAt(page)) break;
    const uint32_t end = layout(b, page, screenWidth - 2 * MARGIN, lineRoom(screenHeight), scratch, n);
    if (end >= start || end <= page) break;
    page = end;
  }
  start = page < start ? page : 0;
  turned();
}
inline void jump(int percent) {
  history[0] = 0;
  historyCount = 0;
  start = boundary(uint32_t(uint64_t(fileSize) * constrain(percent, 0, 99) / 100));
  turned();
}
inline void resize() { sizeIndex = (sizeIndex + 1) % sizeof(SIZES); historyCount = 0; turned(); }
inline int percent() { return fileSize ? int(uint64_t(start) * 1000 / fileSize) : 0; }  // tenths

// ---- Drawing -----------------------------------------------------------------------------
// The whole screen (no footer): text, a status line, and the toolbar when it is open.
inline void draw(lgfx::LGFX_Sprite &b, bool vertical) {
  const int w = vertical ? 240 : 320, h = vertical ? 320 : 240;
  const bool ok = prepare(b, w, h);
  const uint32_t bg = screenOutput::background(), ink = screenOutput::ink(), muted = screenOutput::ink(0x8fa3bb);
  const uint32_t panel = screenOutput::surface(0x1d2b40), accent = screenOutput::ink(0x7dd3fc);
  const int lh = lineHeight(), tenths = percent();
  char progress[16];
  snprintf(progress, sizeof(progress), "%d.%d%%", tenths / 10, tenths % 10);
  for (int offset = 0; offset < h; offset += ROW_HEIGHT) {
    tracker::rowStart(b);
    b.setFont(font());
    b.setTextColor(ink, bg);
    for (int i = 0; ok && i < lineCount; ++i) {
      const int y = TOP + i * lh - offset;
      if (y >= ROW_HEIGHT || y + lh <= 0) continue;
      String shown;
      shown.reserve(lines[i].length);
      for (int k = 0; k < lines[i].length; ++k) {
        const char c = window[lines[i].from + k];
        if (c != '\r') shown += c == '\t' ? ' ' : c;
      }
      b.drawString(shown, MARGIN, y);
    }
    if (!ok) lcdText::draw(b, text("files.errNoCard"), 8, h / 2 - 10 - offset, w - 16, 14, screenOutput::warning(), bg, true);
    // Status line: title and progress.
    const int sy = h - STATUS + 3 - offset;
    if (sy < ROW_HEIGHT && sy + 14 > 0) {
      lcdText::draw(b, title, MARGIN, sy, w - 2 * MARGIN - 60, 12, muted, bg);
      lcdText::draw(b, progress, w - 64, sy, 56, 12, muted, bg, true);
    }
    if (toolbar) {
      if (offset < 36) {
        b.fillRect(0, -offset, w, 36, panel);
        lcdText::draw(b, text("sd.list"), 8, 11 - offset, 70, 14, ink, panel);
        String size = text("sd.textSize");
        size += ": ";
        size += SIZES[sizeIndex];
        lcdText::draw(b, size, 84, 11 - offset, w - 168, 14, accent, panel, true);
        lcdText::draw(b, progress, w - 76, 11 - offset, 68, 14, ink, panel, true);
      }
      const int ty = h - 44;
      if (ty - offset < ROW_HEIGHT && h - offset > 0) {
        b.fillRect(0, ty - offset, w, 44, panel);
        b.fillRoundRect(16, ty + 19 - offset, w - 32, 6, 3, screenOutput::surface(0x2b3a50));
        const int knob = 16 + (w - 32) * tenths / 1000;
        b.fillRoundRect(16, ty + 19 - offset, max(6, knob - 16), 6, 3, accent);
        b.fillCircle(knob, ty + 22 - offset, 8, accent);
      }
    }
    screenOutput::present(b, offset);
  }
}
// A tap; returns false when the reader closed (back to the list).
inline bool tap(lgfx::LGFX_Sprite &b, int x, int y, bool vertical) {
  const int w = vertical ? 240 : 320, h = vertical ? 320 : 240;
  if (toolbar) {
    if (y < 36 && x < 80) { close(); return false; }
    if (y < 36 && x < w - 80) { resize(); return true; }
    if (y >= h - 44) { jump((x - 16) * 100 / max(1, w - 32)); return true; }
    toolbar = false;
    return true;
  }
  if (x < w / 3) backward(b, w, h);
  else if (x >= w * 2 / 3) forward();
  else toolbar = true;
  return true;
}
}  // namespace bookReader
