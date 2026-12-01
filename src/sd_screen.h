#pragma once
// SD card app (a menu tool like the calculator): three tabs over the card's /mp3, /txt and /pic
// folders, with their sub-folders. The list is read once per folder (names only, sorted:
// folders first, then by name with numbers compared by value) and freed when the app is left.
// Photos are drawn straight to the panel, full screen, decoded from the card.
// Header-only; included once by main.cpp.
#include <dirent.h>
#include <sys/stat.h>
#include <algorithm>
#include "sd_card.h"
#include "book_reader.h"
#include "music.h"

namespace sdScreen {
enum Tab : uint8_t { MUSIC, BOOKS, PHOTOS, TABS };
static const char *const roots[TABS] = {"/mp3", "/txt", "/pic"};
static const char *const tabKeys[TABS] = {"sd.music", "sd.books", "sd.photos"};
static uint8_t tab = MUSIC;
static String folder[TABS] = {"/mp3", "/txt", "/pic"};
static int listPage[TABS] = {0, 0, 0};

// The current folder's entries: names packed in one block, offsets with bit 15 = folder.
constexpr int MAX_ENTRIES = 400;
constexpr size_t NAME_BLOCK = 12288;
static char *names = nullptr;
static uint16_t *offsets = nullptr;
static int count = 0;
static bool listed = false, truncated = false;
enum class Problem : uint8_t { NONE, NO_CARD, NO_FOLDER };
static Problem problem = Problem::NONE;

// Photo viewer.
static bool viewing = false, toolbar = false, photoFailed = false;
static bool photoOnScreen = false;  // the panel still shows the current photo (main.cpp clears it)
static int photo = -1;              // entry index
static uint8_t slideshow = 0;       // index into SLIDES
static const uint16_t SLIDES[] = {0, 5, 10, 30};
static uint32_t shownAt = 0;
static const char *notice = nullptr;  // a message key shown over the list until the next tap
static bool nowPlaying = false;       // the music tab shows the player instead of its list
static uint32_t shownSecond = 0;
// Redrawing a page of names or text takes 100-200 ms, and a tap that starts and ends inside
// it is never seen. So the page is drawn again only when it changed: revision bumps on a tap
// or a change of the music state; main.cpp clears contentValid when something else drew on
// the panel; progressDirty asks for the player's progress band alone (once a second).
static uint32_t revision = 1, seenRadio = 0;
static bool contentValid = false, progressDirty = false;
inline void changed() { ++revision; }

constexpr int HEADER = 34, BAR = 36, ROW = 30;

inline void release() {
  bookReader::close();
  free(names);
  free(offsets);
  names = nullptr;
  offsets = nullptr;
  count = 0;
  listed = false;
  viewing = false;
  photoOnScreen = false;
}
inline const char *entryName(int i) { return names + (offsets[i] & 0x7fff); }
// The photo viewer and the reader use the whole screen (no footer).
inline bool fullScreen() { return viewing || bookReader::isOpen; }
inline bool entryDir(int i) { return offsets[i] & 0x8000; }
inline bool atRoot() { return folder[tab] == roots[tab]; }

inline bool hasExtension(const char *name, const char *ext) {
  const size_t n = strlen(name), e = strlen(ext);
  return n > e && !strcasecmp(name + n - e, ext);
}
inline bool wanted(const char *name) {
  if (tab == MUSIC) return hasExtension(name, ".mp3");
  if (tab == BOOKS) return hasExtension(name, ".txt");
  return hasExtension(name, ".jpg") || hasExtension(name, ".jpeg");
}
// Folders first; then names, with runs of digits compared as numbers ("2" before "10").
inline bool before(uint16_t a, uint16_t b) {
  if ((a & 0x8000) != (b & 0x8000)) return a & 0x8000;
  return sdcard::naturalCompare(names + (a & 0x7fff), names + (b & 0x7fff)) < 0;
}

// Reads the current tab's folder. A folder that is gone sends the tab back to its root.
inline void load() {
  release();
  listed = true;
  problem = Problem::NONE;
  truncated = false;
  sdcard::Lock lock;
  if (!sdcard::ready()) { problem = Problem::NO_CARD; return; }
  DIR *dir = opendir((String("/sd") + folder[tab]).c_str());
  if (!dir && !atRoot()) {
    folder[tab] = roots[tab];
    listPage[tab] = 0;
    dir = opendir((String("/sd") + folder[tab]).c_str());
  }
  if (!dir) { problem = Problem::NO_FOLDER; return; }
  // Two passes: count, then allocate exactly that (offsets first, names after). A large
  // block shrunk afterwards left a hole that kept the 29 KB MP3 decoder from finding room.
  auto keep = [](const struct dirent *e) {
    return e->d_name[0] != '.' && (e->d_type == DT_DIR || wanted(e->d_name));  // hidden files (macOS "._") too
  };
  size_t need = 0;
  int found = 0;
  for (struct dirent *e; (e = readdir(dir));) {
    if (!keep(e)) continue;
    const size_t n = strlen(e->d_name) + 1;
    if (found >= MAX_ENTRIES || need + n > NAME_BLOCK) { truncated = true; break; }
    need += n;
    ++found;
  }
  offsets = static_cast<uint16_t *>(malloc(max(found, 1) * sizeof(uint16_t)));
  names = static_cast<char *>(malloc(max<size_t>(need, 1)));
  if (!names || !offsets) { closedir(dir); release(); listed = true; return; }
  rewinddir(dir);
  size_t used = 0;
  for (struct dirent *e; (e = readdir(dir)) && count < found;) {
    if (!keep(e)) continue;
    const size_t n = strlen(e->d_name) + 1;
    if (used + n > need) break;  // the folder changed between the passes
    memcpy(names + used, e->d_name, n);
    offsets[count++] = uint16_t(used) | (e->d_type == DT_DIR ? 0x8000 : 0);
    used += n;
  }
  closedir(dir);
  std::sort(offsets, offsets + count, before);
}

// ---- List layout -------------------------------------------------------------------
inline int width(bool vertical) { return vertical ? 240 : 320; }
inline int height(bool vertical) { return vertical ? 296 : 222; }
inline int rows(bool vertical) { return (height(vertical) - HEADER - BAR) / ROW; }
// Rows before the entries: "now playing" (music tab, while a file is current), then "..".
inline bool playingRow() { return tab == MUSIC && music::on; }
inline int lead() { return (playingRow() ? 1 : 0) + (atRoot() ? 0 : 1); }
inline int lines() { return count + lead(); }
inline int pages(bool vertical) { return max(1, (lines() + rows(vertical) - 1) / rows(vertical)); }

// Photos of the folder in list order, for the viewer's previous / next.
inline int stepPhoto(int from, int direction) {
  for (int i = 1; i <= count; ++i) {
    const int j = ((from + direction * i) % count + count) % count;
    if (!entryDir(j)) return j;
  }
  return from;
}
inline void openPhoto(int index) {
  viewing = true;
  toolbar = false;
  photo = index;
  photoOnScreen = false;
  shownAt = millis();
}

// Draws a name (any script: efontCN) cut with an ellipsis to fit w.
inline void name(lgfx::LGFX_Sprite &b, const char *value, int x, int y, int w, uint32_t ink, uint32_t bg) {
  b.setFont(&fonts::efontCN_14);
  b.setTextSize(1);
  String s = value;
  if (b.textWidth(s) > w) {
    while (s.length() > 1 && b.textWidth(s + "\xe2\x80\xa6") > w) {
      int cut = s.length() - 1;
      while (cut > 0 && (uint8_t(s[cut]) & 0xc0) == 0x80) --cut;
      s = s.substring(0, cut);
    }
    s += "\xe2\x80\xa6";
  }
  lcdText::paint(b, s, x, y, w, ink, bg);
}

inline void drawList(lgfx::LGFX_Sprite &b, bool vertical) {
  if (!listed) load();
  const int w = width(vertical), h = height(vertical), r = rows(vertical);
  const uint32_t bg = screenOutput::background(), panel = screenOutput::surface(0x162235);
  const uint32_t ink = screenOutput::ink(), muted = screenOutput::ink(0x8fa3bb), accent = screenOutput::ink(0x7dd3fc);
  int &pageNo = listPage[tab];
  pageNo = min(pageNo, pages(vertical) - 1);
  for (int offset = 0; offset < h; offset += ROW_HEIGHT) {
    tracker::rowStart(b);
    if (offset < HEADER) {
      b.fillRoundRect(4, 4 - offset, 58, 26, 8, screenOutput::surface(0x1d2b40));
      lcdText::draw(b, text("footer.menu"), 6, 10 - offset, 54, 12, ink, screenOutput::surface(0x1d2b40), true);
      const int tabW = (w - 70) / TABS;
      for (int t = 0; t < TABS; ++t) {
        const int x = 68 + t * tabW;
        const bool on = t == tab;
        const uint32_t fill = on ? accent : panel;
        b.fillRoundRect(x, 4 - offset, tabW - 4, 26, 8, fill);
        lcdText::draw(b, text(tabKeys[t]), x + 2, 10 - offset, tabW - 8, 12, on ? 0x0b1220 : ink, fill, true);
      }
    }
    const char *message = notice ? text(notice) : problem == Problem::NO_CARD ? text("files.errNoCard") : nullptr;
    if (problem == Problem::NO_FOLDER && !notice) {
      String missing = text("sd.noFolder");
      missing.replace("{folder}", roots[tab]);
      lcdText::draw(b, missing, 8, HEADER + 30 - offset, w - 16, 14, muted, bg, true);
    } else if (message) {
      lcdText::draw(b, message, 8, HEADER + 30 - offset, w - 16, 14, notice ? ink : muted, bg, true);
    } else {
      if (!lines()) lcdText::draw(b, text("sd.empty"), 8, HEADER + 30 - offset, w - 16, 14, muted, bg, true);
      for (int i = 0; i < r; ++i) {
        const int line = pageNo * r + i, y = HEADER + i * ROW;
        if (line >= lines()) break;
        if (y - offset >= ROW_HEIGHT || y + ROW - offset <= 0) continue;
        b.fillRoundRect(4, y + 2 - offset, w - 8, ROW - 4, 6, panel);
        if (playingRow() && line == 0) {
          String row = "\xe2\x99\xaa ";
          row += text("sd.nowPlaying");
          row += ": ";
          row += music::file;
          name(b, row.c_str(), 12, y + 7 - offset, w - 24, accent, panel);
          continue;
        }
        if (!atRoot() && line == (playingRow() ? 1 : 0)) {  // ".." goes up: shows the folder it leaves
          String up = "\xe2\x80\xb9 ";
          up += folder[tab].substring(folder[tab].lastIndexOf('/') + 1);
          name(b, up.c_str(), 12, y + 7 - offset, w - 24, accent, panel);
          continue;
        }
        const int e = line - lead();
        const bool dir = entryDir(e);
        b.setFont(&fonts::efontCN_14);
        lcdText::paint(b, dir ? "\xe2\x96\xb8" : tab == MUSIC ? "\xe2\x99\xaa" : tab == BOOKS ? "\xe2\x89\xa1" : "\xe2\x96\xa3",
                       10, y + 7 - offset, 16, dir ? accent : muted, panel, true);
        int room = w - 42;
        if (tab == BOOKS && !dir) {  // how far the book has been read
          struct stat st;
          const String p = folder[tab] + "/" + entryName(e);
          const int done = stat((String("/sd") + p).c_str(), &st) == 0 ? bookReader::percentOf(p, st.st_size) : -1;
          if (done >= 0) {
            lcdText::draw(b, String(done) + "%", w - 52, y + 8 - offset, 42, 12, muted, panel, true);
            room -= 46;
          }
        }
        name(b, entryName(e), 30, y + 7 - offset, room, dir ? accent : ink, panel);
      }
    }
    // Paging bar: previous, page number, next.
    const int barY = h - BAR + 4;
    if (barY - offset < ROW_HEIGHT && barY + BAR - offset > 0) {
      const bool prev = pageNo > 0, next = pageNo + 1 < pages(vertical);
      b.fillRoundRect(4, barY - offset, w / 3 - 8, BAR - 8, 7, prev ? panel : bg);
      b.fillRoundRect(w * 2 / 3 + 4, barY - offset, w / 3 - 8, BAR - 8, 7, next ? panel : bg);
      const int ay = barY + (BAR - 8) / 2 - offset;
      const uint32_t off = screenOutput::surface(0x2b3a50);
      b.fillTriangle(w / 6 + 6, ay - 7, w / 6 + 6, ay + 7, w / 6 - 6, ay, prev ? ink : off);
      b.fillTriangle(w * 5 / 6 - 6, ay - 7, w * 5 / 6 - 6, ay + 7, w * 5 / 6 + 6, ay, next ? ink : off);
      String n = String(pageNo + 1) + " / " + pages(vertical);
      if (truncated) n += "+";
      lcdText::draw(b, n, w / 3, barY + 9 - offset, w / 3, 12, muted, bg, true);
    }
    screenOutput::present(b, offset);
  }
}

// ---- Photo viewer --------------------------------------------------------------------
struct FileSource : public lgfx::DataWrapper {
  File file;
  int read(uint8_t *buf, uint32_t len) override { return file.read(buf, len); }
  void skip(int32_t offset) override { file.seek(file.position() + offset); }
  bool seek(uint32_t offset) override { return file.seek(offset); }
  void close() override { file.close(); }
  int32_t tell() override { return file.position(); }
};
inline String photoPath() { return folder[tab] + "/" + entryName(photo); }
inline void drawToolbar(lgfx::LGFXBase &g) {
  const int w = g.width(), h = g.height();
  const uint32_t panel = screenOutput::surface(0x1d2b40), ink = screenOutput::ink();
  g.fillRect(0, 0, w, 36, panel);
  lcdText::draw(g, text("sd.back"), 8, 11, 70, 14, ink, panel);
  String slides = text("sd.slideshow");
  slides += ": ";
  slides += SLIDES[slideshow] ? String(SLIDES[slideshow]) + " s" : String(text("local.off"));
  lcdText::draw(g, slides, 84, 11, w - 160, 14, screenOutput::ink(0x7dd3fc), panel, true);
  int n = 0, at = 0;
  for (int i = 0; i < count; ++i) if (!entryDir(i)) { ++n; if (i == photo) at = n; }
  lcdText::draw(g, String(at) + "/" + n, w - 72, 11, 64, 12, ink, panel, true);
  g.fillRect(0, h - 26, w, 26, panel);
  lcdText::draw(g, entryName(photo), 8, h - 20, w - 16, 12, ink, panel, true);
}
// Decodes the photo onto the panel (only when it is not already there).
inline void drawPhoto(lgfx::LGFXBase &g) {
  if (photoOnScreen) return;
  const int w = g.width(), h = g.height();
  g.fillScreen(TFT_BLACK);
  {
    sdcard::Lock lock;
    sdcard::borrow();
    FileSource source;
    source.file = sdcard::fs().open(photoPath());
    photoFailed = !source.file || !g.drawJpg(&source, 0, 0, w, h, 0, 0, 0.0f, 0.0f, lgfx::datum_t::middle_center);
    source.file.close();
  }
  if (photoFailed) {
    lcdText::draw(g, text("sd.badPhoto"), 8, h / 2 - 20, w - 16, 14, screenOutput::warning(), TFT_BLACK, true);
    lcdText::draw(g, entryName(photo), 8, h / 2 + 4, w - 16, 12, screenOutput::ink(0x8fa3bb), TFT_BLACK, true);
  }
  if (toolbar) drawToolbar(g);
  photoOnScreen = true;
  shownAt = millis();
}

// Called by main.cpp: true when it drew the page (the footer is added by the caller in list mode).
// ---- Music player ----------------------------------------------------------------------
inline String playClock(uint32_t seconds) {
  char t[12];
  snprintf(t, sizeof(t), "%u:%02u", unsigned(seconds / 60), unsigned(seconds % 60));
  return t;
}
inline int volumeTrackLeft() { return 64; }
inline int controlWidth(bool vertical) { return vertical ? 48 : 58; }
inline int controlGap(bool vertical) { return vertical ? 10 : 14; }
inline void drawPlayer(lgfx::LGFX_Sprite &b, bool vertical, bool barOnly = false) {
  const int w = width(vertical), h = height(vertical);
  const uint32_t bg = screenOutput::background(), panel = screenOutput::surface(0x162235), button = screenOutput::surface(0x1d2b40);
  const uint32_t ink = screenOutput::ink(), muted = screenOutput::ink(0x8fa3bb), accent = screenOutput::ink(0x7dd3fc);
  const radio::Status s = radio::status();
  const bool active = music::on && s.file;
  const bool paused = music::paused(), running = active && s.state == radio::State::Playing && !paused;
  static const char *const modeKeys[] = {"sd.order", "sd.repeat", "sd.shuffle"};
  const char *state = paused ? text("timer.paused") : !active ? text("radio.stopped") : s.state == radio::State::Connecting ? text("radio.connecting")
                    : s.state == radio::State::Error ? text(radio::errorKey(s.error)) : paused ? text("timer.paused") : "";
  const int nameY = vertical ? 64 : 46, barY = vertical ? 150 : 104, controlsY = h - (vertical ? 110 : 84), volumeY = h - 30;
  const int trackL = 48, trackR = w - 48;
  for (int offset = 0; offset < h; offset += ROW_HEIGHT) {
    if (barOnly && !(barY - offset < ROW_HEIGHT && barY + 20 - offset > 0)) continue;
    tracker::rowStart(b);
    if (offset < 34) {
      b.fillRoundRect(4, 4 - offset, 58, 26, 8, button);
      lcdText::draw(b, text("sd.list"), 6, 10 - offset, 54, 12, ink, button, true);
      b.fillRoundRect(w - 104, 4 - offset, 100, 26, 8, button);
      lcdText::draw(b, text(modeKeys[music::mode]), w - 102, 10 - offset, 96, 12, accent, button, true);
    }
    if (nameY - offset < ROW_HEIGHT && nameY + 60 - offset > 0) {
      b.setFont(&fonts::efontCN_14);
      const int nw = min(int(b.textWidth(music::file)), w - 16);
      name(b, music::file.c_str(), (w - nw) / 2, nameY - offset, w - 16, ink, bg);
      String where = music::folder.substring(music::folder.lastIndexOf('/') + 1);
      lcdText::draw(b, where, 8, nameY + 24 - offset, w - 16, 12, muted, bg, true);
      if (*state) lcdText::draw(b, state, 8, nameY + 44 - offset, w - 16, 12, s.state == radio::State::Error ? screenOutput::warning() : muted, bg, true);
    }
    if (barY - offset < ROW_HEIGHT && barY + 20 - offset > 0) {
      const uint32_t done = music::parked ? music::parkedSecond : active ? s.elapsed : 0;
      const uint32_t total = active ? max(s.duration, done) : 0;
      b.fillRoundRect(trackL, barY + 6 - offset, trackR - trackL, 6, 3, screenOutput::surface(0x2b3a50));
      if (total) b.fillRoundRect(trackL, barY + 6 - offset, max(6, int((trackR - trackL) * uint64_t(done) / total)), 6, 3, accent);
      lcdText::draw(b, playClock(done), 0, barY + 2 - offset, trackL - 4, 12, muted, bg, true);
      lcdText::draw(b, total ? playClock(total) : String("--:--"), trackR + 4, barY + 2 - offset, w - trackR - 4, 12, muted, bg, true);
    }
    if (controlsY - offset < ROW_HEIGHT && controlsY + 48 - offset > 0) {
      // Previous, play / pause, next, stop (stop frees the player's memory at once).
      const int bw = controlWidth(vertical), gap = controlGap(vertical), x0 = (w - 4 * bw - 3 * gap) / 2, cy = controlsY + 24 - offset;
      for (int i = 0; i < 4; ++i) {
        const int x = x0 + i * (bw + gap), cx = x + bw / 2;
        b.fillRoundRect(x, controlsY - offset, bw, 48, 10, i == 1 ? accent : panel);
        const uint32_t c = i == 1 ? 0x0b1220 : ink;
        if (i == 0) { b.fillRect(cx - 12, cy - 9, 3, 18, c); b.fillTriangle(cx + 10, cy - 9, cx + 10, cy + 9, cx - 8, cy, c); }
        else if (i == 2) { b.fillRect(cx + 10, cy - 9, 3, 18, c); b.fillTriangle(cx - 10, cy - 9, cx - 10, cy + 9, cx + 8, cy, c); }
        else if (i == 3) b.fillRect(cx - 9, cy - 9, 18, 18, active || music::parked ? c : screenOutput::surface(0x2b3a50));
        else if (running) { b.fillRect(cx - 8, cy - 10, 6, 20, c); b.fillRect(cx + 3, cy - 10, 6, 20, c); }
        else b.fillTriangle(cx - 7, cy - 11, cx - 7, cy + 11, cx + 11, cy, c);
      }
    }
    if (volumeY - offset < ROW_HEIGHT && volumeY + 20 - offset > 0) {
      lcdText::draw(b, text("radio.volume"), 8, volumeY + 2 - offset, volumeTrackLeft() - 12, 12, muted, bg);
      const int left = volumeTrackLeft(), right = w - 16, at = left + (right - left) * radio::volume() / 100;
      b.fillRoundRect(left, volumeY + 6 - offset, right - left, 6, 3, screenOutput::surface(0x2b3a50));
      b.fillRoundRect(left, volumeY + 6 - offset, max(6, at - left), 6, 3, accent);
      b.fillCircle(at, volumeY + 9 - offset, 7, accent);
    }
    screenOutput::present(b, offset);
  }
}
// The band with the progress bar and times (the rest of the player is unchanged).
inline void drawProgress(lgfx::LGFX_Sprite &b, bool vertical) {
  drawPlayer(b, vertical, true);
  progressDirty = false;
}
inline void tapPlayer(int x, int y, bool vertical) {
  const int w = width(vertical), h = height(vertical);
  if (y < 34) {
    if (x < 66) nowPlaying = false;
    else if (x >= w - 108) music::nextMode();
    return;
  }
  const int controlsY = h - (vertical ? 110 : 84), volumeY = h - 30;
  if (y >= controlsY - 6 && y < controlsY + 54) {
    const int bw = controlWidth(vertical), gap = controlGap(vertical), x0 = (w - 4 * bw - 3 * gap) / 2;
    const int i = (x - x0 + gap / 2) / (bw + gap);
    if (i <= 0) music::skip(-1);
    else if (i == 1) music::togglePause();
    else if (i == 2) music::skip(1);
    else if (music::on) music::stop();
    return;
  }
  if (y >= volumeY - 10) {
    const int left = volumeTrackLeft(), right = w - 16;
    radio::setVolume(constrain((x - left) * 100 / (right - left), 0, 100));
  }
}

inline void draw(lgfx::LGFX_Sprite &b, lgfx::LGFXBase &panel, bool vertical) {
  if (bookReader::isOpen) { bookReader::draw(b, vertical); return; }
  if (tab == MUSIC && nowPlaying) { drawPlayer(b, vertical); return; }
  if (viewing && listed && photo >= 0 && photo < count) drawPhoto(panel);
  else { viewing = false; drawList(b, vertical); }
}
// Once per loop while the app is shown: the slideshow. True when the screen should redraw.
inline bool tick(uint32_t now) {
  if (tab == MUSIC && !fullScreen()) {
    const uint32_t rev = radio::revision();  // playing, paused, another file, an error...
    if (rev != seenRadio) { seenRadio = rev; changed(); return true; }
  }
  if (tab == MUSIC && nowPlaying) {  // the player's clock: its progress band only
    const uint32_t second = music::parked ? music::parkedSecond : radio::status().elapsed;
    if (second == shownSecond) return false;
    shownSecond = second;
    progressDirty = true;
    return true;
  }
  if (!viewing || !SLIDES[slideshow] || toolbar) return false;
  if (uint32_t(now - shownAt) < SLIDES[slideshow] * 1000UL) return false;
  photo = stepPhoto(photo, 1);
  photoOnScreen = false;
  shownAt = now;
  return true;
}

// A tap. Returns 'M' for the menu key, 1 when handled.
inline char tap(lgfx::LGFX_Sprite &b, int x, int y, bool vertical) {
  changed();
  if (bookReader::isOpen) { bookReader::tap(b, x, y, vertical); return 1; }
  if (tab == MUSIC && nowPlaying) { tapPlayer(x, y, vertical); return 1; }
  if (viewing) {
    const int w = vertical ? 240 : 320;
    if (toolbar) {
      if (y < 36 && x < 80) { viewing = false; toolbar = false; return 1; }          // back to the list
      if (y < 36 && x < w - 76) { slideshow = (slideshow + 1) % 4; toolbar = false; photoOnScreen = false; return 1; }
      toolbar = false;  // anywhere else: hide the bars (redraw the photo)
      photoOnScreen = false;
      return 1;
    }
    if (x < w / 3) photo = stepPhoto(photo, -1);
    else if (x >= w * 2 / 3) photo = stepPhoto(photo, 1);
    else toolbar = true;
    photoOnScreen = false;
    return 1;
  }
  notice = nullptr;
  const int w = width(vertical), h = height(vertical);
  if (y < HEADER) {
    if (x < 64) return 'M';
    const int t = (x - 68) * TABS / (w - 70);
    if (t >= 0 && t < TABS && t != tab) { tab = t; release(); }
    return 1;
  }
  if (y >= h - BAR) {
    if (x < w / 3) listPage[tab] = max(0, listPage[tab] - 1);
    else if (x >= w * 2 / 3) listPage[tab] = min(pages(vertical) - 1, listPage[tab] + 1);
    return 1;
  }
  if (problem != Problem::NONE) { release(); return 1; }  // tap to try again
  const int line = listPage[tab] * rows(vertical) + (y - HEADER) / ROW;
  if ((y - HEADER) / ROW >= rows(vertical) || line >= lines()) return 1;
  if (playingRow() && line == 0) { nowPlaying = true; return 1; }
  if (!atRoot() && line == (playingRow() ? 1 : 0)) {
    folder[tab] = folder[tab].substring(0, folder[tab].lastIndexOf('/'));
    listPage[tab] = 0;
    release();
    return 1;
  }
  const int e = line - lead();
  if (entryDir(e)) {
    const String next = folder[tab] + "/" + entryName(e);
    if (next.length() < sdcard::MAX_PATH) { folder[tab] = next; listPage[tab] = 0; release(); }
    return 1;
  }
  if (tab == PHOTOS) openPhoto(e);
  else if (tab == BOOKS) { if (!bookReader::open(folder[tab] + "/" + entryName(e), entryName(e))) notice = "sd.badText"; }
  else if (music::start(folder[tab], entryName(e))) nowPlaying = true;
  return 1;
}
}  // namespace sdScreen
