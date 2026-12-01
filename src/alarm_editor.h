#pragma once
// Alarms on the touch screen: the list page gains a "+" button, a switch per row (tap the
// dot) and a row tap that opens this editor: time (+/- hour, +/-5 and +/-1 minute), weekdays,
// sound (opens the picker below), sunrise light, on / off, delete (tap twice), cancel, save.
// The sound picker: a built-in tone (tap to hear it), a favourite station or an MP3 from the
// SD card (/mp3 and its folders); with a station or an MP3 a fallback tone can be chosen.
// Included by main.cpp after alarm_screen.h and sd_screen.h.

namespace alarmEditor {
static bool open = false;
static int index = -1;  // -1: new alarm
static alarms::Alarm draft;
static bool confirmDelete = false;
using alarmScreen::listOffset;
static uint32_t touchedAt = 0;

// ---- Sound picker --------------------------------------------------------------------
namespace picker {
enum Tab : uint8_t { TONES_TAB, STATIONS_TAB, CARD_TAB };
enum Problem : uint8_t { OK, NO_CARD, NO_FILES, NO_MEMORY, NO_FAVORITES };
// Hit ids (alarmEditor::hit adds PICKER).
enum : int { TAB0 = 0, TAB2 = 2, BACK, PREVIOUS, NEXT, FALLBACK, ROW0 = 10 };
constexpr int MAX_FAVORITES = 40, MAX_FILES = 48, NAME_BLOCK = 3072;
struct Favorite { uint8_t category; uint16_t id; char name[radio::NAME_BYTES]; };
static bool open = false;
static uint8_t tab = TONES_TAB;
static int page = 0;
static Favorite *favorites = nullptr;
static int favoriteCount = 0;
static char *names = nullptr;       // "/mp3/..." paths, NUL separated
static uint16_t *offsets = nullptr;
static int fileCount = 0;
static Problem problem = OK;
static bool loaded[3] = {};

inline void release() {
  free(favorites); favorites = nullptr; favoriteCount = 0;
  free(names); names = nullptr;
  free(offsets); offsets = nullptr; fileCount = 0;
  loaded[STATIONS_TAB] = loaded[CARD_TAB] = false;
}
inline const char *file(int i) { return names + offsets[i]; }
inline void loadFavorites() {
  loaded[STATIONS_TAB] = true;
  const int n = min(MAX_FAVORITES, radio::store::count(radio::FAVORITES));
  if (n <= 0) return;
  favorites = static_cast<Favorite *>(malloc(n * sizeof(Favorite)));
  if (!favorites) { problem = NO_MEMORY; return; }
  struct Fill { Favorite *out; int max, count; } fill{favorites, n, 0};
  radio::store::each(radio::FAVORITES, [](const radio::store::Station &st, int, void *c) {
    auto *f = static_cast<Fill *>(c);
    if (f->count >= f->max) return false;
    Favorite &to = f->out[f->count++];
    to.category = st.category;
    to.id = st.id;
    strlcpy(to.name, st.name, sizeof(to.name));
    return true;
  }, &fill);
  favoriteCount = fill.count;
}
// MP3s in /mp3 and in its folders (one level, as on the web page), in natural order.
inline void loadFiles() {
  loaded[CARD_TAB] = true;
  sdcard::Lock lock;
  if (!sdcard::ready()) { problem = NO_CARD; return; }
  names = static_cast<char *>(malloc(NAME_BLOCK));
  offsets = static_cast<uint16_t *>(malloc(MAX_FILES * sizeof(uint16_t)));
  if (!names || !offsets) { problem = NO_MEMORY; free(names); free(offsets); names = nullptr; offsets = nullptr; return; }
  size_t used = 0;
  auto add = [&](const String &path) {
    const size_t n = path.length() + 1;
    if (fileCount >= MAX_FILES || n > size_t(alarms::FILE_BYTES) || used + n > NAME_BLOCK) return;
    memcpy(names + used, path.c_str(), n);
    offsets[fileCount++] = uint16_t(used);
    used += n;
  };
  auto mp3 = [](const char *name) { return name[0] != '.' && sdScreen::hasExtension(name, ".mp3"); };
  if (DIR *root = opendir("/sd/mp3")) {
    for (struct dirent *e; (e = readdir(root));) {
      if (e->d_name[0] == '.') continue;
      if (e->d_type == DT_DIR) {
        const String folder = String("/mp3/") + e->d_name;
        if (DIR *sub = opendir((String("/sd") + folder).c_str())) {
          for (struct dirent *f; (f = readdir(sub));)
            if (f->d_type != DT_DIR && mp3(f->d_name)) add(folder + "/" + f->d_name);
          closedir(sub);
        }
      } else if (mp3(e->d_name)) add(String("/mp3/") + e->d_name);
    }
    closedir(root);
  }
  std::sort(offsets, offsets + fileCount, [](uint16_t a, uint16_t b) { return sdcard::naturalCompare(names + a, names + b) < 0; });
}
inline int items() {
  return tab == TONES_TAB ? alarms::TONES : tab == STATIONS_TAB ? favoriteCount : fileCount;
}
inline int rows(bool v) { return v ? 7 : 5; }
inline int pages(bool v) { return max(1, (items() + rows(v) - 1) / rows(v)); }
inline void show(uint8_t which) {
  tab = which;
  page = 0;
  problem = OK;
  if (which == STATIONS_TAB && !loaded[STATIONS_TAB]) loadFavorites();
  if (which == CARD_TAB && !loaded[CARD_TAB]) loadFiles();
  if (problem == OK && !items()) problem = which == STATIONS_TAB ? NO_FAVORITES : which == CARD_TAB ? NO_FILES : OK;
}
}  // namespace picker
inline bool pickedTone() { return !draft.stationId && !draft.file[0]; }
// The sound on the editor's button: tone, station name or file name.
inline String soundLabel() {
  if (draft.file[0]) {
    const char *name = strrchr(draft.file, '/');
    return String("MP3: ") + (name ? name + 1 : draft.file);
  }
  if (draft.stationId) {
    radio::store::Station st;
    return String(text("alarm.srcStation")) + ": " +
           (radio::store::find(draft.stationCategory, draft.stationId, st) ? String(st.name) : String("?"));
  }
  return String(text("alarm.tone")) + ": " + text(alarms::toneKeys[draft.tone % alarms::TONES]);
}

enum Button : uint8_t { HOUR_UP, HOUR_DOWN, MIN5_UP, MIN1_UP, MIN5_DOWN, MIN1_DOWN, DAY0, DAY6 = DAY0 + 6,
                        TONE, SUNRISE, ENABLE, REMOVE, CANCEL, SAVE, BUTTONS };
struct Box { int x, y, w, h; };
inline Box box(int id, bool v) {
  const int w = v ? 240 : 320;
  if (id >= DAY0 && id <= DAY6) {
    const int i = (id - DAY0 + 6) % 7, cw = (w - 8) / 7;  // Monday first
    return {4 + i * cw, v ? 160 : 136, cw - 3, v ? 32 : 28};
  }
  switch (id) {
    case ENABLE: return {w - 76, 3, 72, 26};
    case HOUR_UP: return v ? Box{10, 34, 100, 28} : Box{40, 32, 100, 24};
    case HOUR_DOWN: return v ? Box{10, 124, 100, 28} : Box{40, 106, 100, 24};
    case MIN5_UP: return v ? Box{124, 34, 54, 28} : Box{170, 32, 56, 24};
    case MIN1_UP: return v ? Box{182, 34, 54, 28} : Box{230, 32, 56, 24};
    case MIN5_DOWN: return v ? Box{124, 124, 54, 28} : Box{170, 106, 56, 24};
    case MIN1_DOWN: return v ? Box{182, 124, 54, 28} : Box{230, 106, 56, 24};
    case TONE: return v ? Box{4, 200, 232, 28} : Box{4, 168, 196, 24};
    case SUNRISE: return v ? Box{4, 234, 232, 28} : Box{204, 168, 112, 24};
    case REMOVE: return v ? Box{4, 266, 74, 28} : Box{4, 196, 100, 24};
    case CANCEL: return v ? Box{83, 266, 74, 28} : Box{110, 196, 100, 24};
    case SAVE: return v ? Box{162, 266, 74, 28} : Box{216, 196, 100, 24};
  }
  return {0, 0, 0, 0};
}
constexpr int PICKER = 100;  // hit ids of the sound picker start here
inline Box pickerBox(int id, bool v) {
  const int w = v ? 240 : 320;
  const int tabW = v ? 56 : 78, rowTop = v ? 40 : 36, row = v ? 30 : 28, barY = v ? 258 : 186;
  if (id >= picker::TAB0 && id <= picker::TAB2) return {4 + (id - picker::TAB0) * (tabW + 3), 4, tabW, 28};
  if (id == picker::BACK) return {w - (v ? 66 : 74), 4, v ? 62 : 70, 28};
  if (id == picker::PREVIOUS) return {4, barY, 44, 28};
  if (id == picker::NEXT) return {v ? 100 : 104, barY, 44, 28};
  if (id == picker::FALLBACK) return {v ? 150 : 154, barY, w - (v ? 154 : 158), 28};
  if (id >= picker::ROW0) return {4, rowTop + (id - picker::ROW0) * row, w - 8, row - 3};
  return {0, 0, 0, 0};
}
inline int pickerHit(int x, int y, bool v) {
  auto inside = [&](const Box &b) { return x >= b.x - 2 && x < b.x + b.w + 2 && y >= b.y - 2 && y < b.y + b.h + 2; };
  for (int id = picker::TAB0; id <= picker::FALLBACK; ++id) {
    if (id == picker::FALLBACK && pickedTone()) continue;
    if ((id == picker::PREVIOUS || id == picker::NEXT) && picker::pages(v) < 2) continue;
    if (inside(pickerBox(id, v))) return PICKER + id;
  }
  const int first = picker::page * picker::rows(v);
  for (int r = 0; r < picker::rows(v) && first + r < picker::items(); ++r)
    if (inside(pickerBox(picker::ROW0 + r, v))) return PICKER + picker::ROW0 + r;
  return -1;
}
inline int hit(int x, int y, bool v) {
  if (picker::open) return pickerHit(x, y, v);
  for (int id = 0; id < BUTTONS; ++id) {
    if (id == REMOVE && index < 0) continue;
    const Box b = box(id, v);
    if (x >= b.x - 2 && x < b.x + b.w + 2 && y >= b.y - 2 && y < b.y + b.h + 2) return id;
  }
  return -1;
}

inline void edit(int which, uint32_t now) {
  const auto &config = alarms::settings();
  index = which >= 0 && which < config.count ? which : -1;
  draft = index >= 0 ? config.list[index] : alarms::Alarm();
  confirmDelete = false;
  open = true;
  touchedAt = now;
}
inline void close() {
  open = false;
  confirmDelete = false;
  picker::open = false;
  picker::release();
}
// Leave the editor after a minute without touches (like the menu does after 5 s).
inline bool tick(uint32_t now) {
  if (open && uint32_t(now - touchedAt) > 60000) { close(); return true; }
  return false;
}
inline bool commit(bool remove) {
  alarms::Settings next = alarms::settings();
  if (remove) {
    if (index < 0) return false;
    for (int i = index; i + 1 < next.count; ++i) next.list[i] = next.list[i + 1];
    --next.count;
  } else if (index >= 0) {
    next.list[index] = draft;
  } else {
    if (next.count >= alarms::MAX) return false;
    next.list[next.count++] = draft;
  }
  return alarms::save(next);
}

// Taps on the alarm list page (group 0). True when the tap was used.
inline int listTop(bool v) { return v ? 170 : 104; }
inline int listRow(bool v) { return v ? 30 : 28; }
inline bool listHit(int x, int y, bool v) {
  const int w = v ? 240 : 320;
  const auto &config = alarms::settings();
  if (y < 32 && x >= w - (config.count > 4 ? 118 : 64)) return true;
  const int shown = max(0, min(4, int(config.count) - listOffset));
  return y >= listTop(v) && y < listTop(v) + shown * listRow(v);
}
inline bool listTap(int x, int y, bool v, uint32_t now) {
  const int w = v ? 240 : 320;
  const auto &config = alarms::settings();
  if (y < 32 && x >= w - 64) {  // "+"
    if (config.count < alarms::MAX) edit(-1, now);
    return true;
  }
  const int top = listTop(v), row = listRow(v);
  const int shown = min(4, int(config.count) - listOffset);
  if (config.count > 4 && y < 32 && x >= w - 118) {  // pager
    listOffset = listOffset + 4 < config.count ? listOffset + 4 : 0;
    return true;
  }
  if (y < top || y >= top + shown * row) return false;
  const int i = listOffset + (y - top) / row;
  if (x < 44) {  // the dot is a switch
    alarms::Settings next = config;
    next.list[i].enabled = !next.list[i].enabled;
    alarms::save(next);
  } else {
    edit(i, now);
  }
  return true;
}

inline void pickerPress(int id, bool v) {
  using namespace picker;
  const int volume = alarms::settings().volume;
  if (id >= TAB0 && id <= TAB2) { show(uint8_t(id - TAB0)); return; }
  if (id == BACK) { picker::open = false; release(); return; }
  if (id == PREVIOUS) { page = (page + pages(v) - 1) % pages(v); return; }
  if (id == NEXT) { page = (page + 1) % pages(v); return; }
  if (id == FALLBACK) {  // the tone played when the station or the MP3 cannot
    draft.tone = (draft.tone + 1) % alarms::TONES;
    alarms::test(draft.tone, volume);
    return;
  }
  const int i = page * rows(v) + id - ROW0;
  if (id < ROW0 || i >= items()) return;
  draft.stationCategory = 0;
  draft.stationId = 0;
  draft.legacyStation = -1;
  draft.file[0] = 0;
  if (tab == TONES_TAB) {
    draft.tone = i;
    alarms::test(i, volume);
  } else if (tab == STATIONS_TAB) {
    draft.stationCategory = favorites[i].category;
    draft.stationId = favorites[i].id;
  } else {
    strlcpy(draft.file, file(i), sizeof(draft.file));
  }
}
inline void press(int id, uint32_t now, bool v = false) {
  touchedAt = now;
  if (id >= PICKER) { pickerPress(id - PICKER, v); return; }
  if (id != REMOVE) confirmDelete = false;
  int minutes = draft.hour * 60 + draft.minute;
  switch (id) {
    case HOUR_UP: minutes += 60; break;
    case HOUR_DOWN: minutes -= 60; break;
    case MIN5_UP: minutes += 5; break;
    case MIN1_UP: minutes += 1; break;
    case MIN5_DOWN: minutes -= 5; break;
    case MIN1_DOWN: minutes -= 1; break;
    case TONE:  // open the sound picker on the kind of sound the alarm has now
      picker::open = true;
      picker::show(draft.file[0] ? picker::CARD_TAB : draft.stationId ? picker::STATIONS_TAB : picker::TONES_TAB);
      if (picker::tab == picker::TONES_TAB) picker::page = draft.tone / picker::rows(v);
      return;
    case SUNRISE: draft.sunrise = draft.sunrise >= 30 ? 0 : draft.sunrise + 10; return;
    case ENABLE: draft.enabled = !draft.enabled; return;
    case REMOVE:
      if (!confirmDelete) { confirmDelete = true; return; }
      commit(true);
      close();
      listOffset = 0;
      return;
    case CANCEL: close(); return;
    case SAVE: commit(false); close(); return;
    default:
      if (id >= DAY0 && id <= DAY6) draft.days ^= 1 << (id - DAY0);
      return;
  }
  minutes = (minutes % 1440 + 1440) % 1440;
  draft.hour = minutes / 60;
  draft.minute = minutes % 60;
}

inline void drawPicker(lgfx::LGFX_Sprite &b, bool v) {
  using namespace picker;
  const int w = v ? 240 : 320, h = v ? 296 : 222;
  const uint32_t bg = screenOutput::background(), panel = screenOutput::surface(0x162235);
  const uint32_t accent = screenOutput::ink(alarmScreen::ACCENT), ink = screenOutput::ink(), dim = screenOutput::ink(0x8fa3bb);
  const char *tabKeys[] = {"alarm.tone", "radio.favorites", "alarm.tabCard"};
  const int first = page * rows(v);
  const char *empty = problem == NO_CARD ? "files.errNoCard" : problem == NO_FILES ? "alarm.noCardMp3"
                    : problem == NO_FAVORITES ? "alarm.noFavorites" : problem == NO_MEMORY ? "radio.errMemory" : nullptr;
  for (int offset = 0; offset < h; offset += ROW_HEIGHT) {
    tracker::rowStart(b);
    auto button = [&](const Box &r, const String &label, uint32_t fill, uint32_t color, int size = 12, bool center = true) {
      if (r.y - offset >= ROW_HEIGHT || r.y + r.h - offset <= 0) return;
      b.fillRoundRect(r.x, r.y - offset, r.w, r.h, 7, fill);
      lcdText::draw(b, label, r.x + (center ? 3 : 8), r.y + (r.h - size) / 2 - offset, r.w - (center ? 6 : 12), size, color, fill, center);
    };
    for (int t = TAB0; t <= TAB2; ++t) {
      const bool on = tab == t - TAB0;
      button(pickerBox(t, v), text(tabKeys[t - TAB0]), on ? accent : panel, on ? 0x0b1220 : ink);
    }
    button(pickerBox(BACK, v), text("local.back"), screenOutput::ink(0x34d399), 0x0b1220);
    if (empty) {
      const Box r = pickerBox(ROW0, v);
      lcdText::draw(b, text(empty), r.x + 4, r.y + 8 - offset, r.w - 8, 14, dim, bg, true);
    }
    for (int r = 0; r < rows(v) && first + r < items() && !empty; ++r) {
      const int i = first + r;
      String label;
      bool chosen;
      if (tab == TONES_TAB) {
        label = text(alarms::toneKeys[i]);
        chosen = pickedTone() && draft.tone == i;
      } else if (tab == STATIONS_TAB) {
        label = favorites[i].name;
        chosen = draft.stationId == favorites[i].id && draft.stationCategory == favorites[i].category;
      } else {
        label = file(i) + 5;  // without "/mp3/"
        chosen = !strcmp(draft.file, file(i));
      }
      button(pickerBox(ROW0 + r, v), label, chosen ? accent : panel, chosen ? 0x0b1220 : ink, 14, false);
    }
    if (pages(v) > 1) {
      button(pickerBox(PREVIOUS, v), "<", panel, ink, 14);
      button(pickerBox(NEXT, v), ">", panel, ink, 14);
      const Box l = pickerBox(PREVIOUS, v);
      const int gapX = l.x + l.w, gapW = pickerBox(NEXT, v).x - gapX;
      if (l.y - offset < ROW_HEIGHT && l.y + l.h - offset > 0)
        lcdText::draw(b, String(page + 1) + "/" + pages(v), gapX, l.y + 7 - offset, gapW, 12, dim, bg, true);
    }
    if (!pickedTone())
      button(pickerBox(FALLBACK, v), String(text("alarm.fallbackShort")) + ": " + text(alarms::toneKeys[draft.tone % alarms::TONES]),
             panel, ink);
    screenOutput::present(b, offset);
  }
}
inline void draw(lgfx::LGFX_Sprite &b, bool v) {
  if (picker::open) { drawPicker(b, v); return; }
  const int w = v ? 240 : 320, h = v ? 296 : 222;
  const String sound = soundLabel();
  const uint32_t bg = screenOutput::background(), panel = screenOutput::surface(0x162235);
  const uint32_t accent = screenOutput::ink(alarmScreen::ACCENT), ink = screenOutput::ink();
  for (int offset = 0; offset < h; offset += ROW_HEIGHT) {
    tracker::rowStart(b);
    auto button = [&](int id, const String &label, uint32_t fill, uint32_t color, int size = 14) {
      const Box r = box(id, v);
      if (r.y - offset >= ROW_HEIGHT || r.y + r.h - offset <= 0) return;
      b.fillRoundRect(r.x, r.y - offset, r.w, r.h, 7, fill);
      lcdText::draw(b, label, r.x + 3, r.y + (r.h - size) / 2 - offset, r.w - 6, size, color, fill, true);
    };
    String title = text(index < 0 ? "alarm.new" : "alarm.edit");
    if (displaySettings.clock12) title += String("  ") + periodText(draft.hour);
    lcdText::draw(b, title, 8, 8 - offset, w - 92, 14, accent, bg);
    button(ENABLE, text(draft.enabled ? "local.on" : "local.off"),
           draft.enabled ? screenOutput::ink(0x34d399) : panel, draft.enabled ? 0x0b1220 : ink);
    button(HOUR_UP, "+1", panel, ink);
    button(HOUR_DOWN, "-1", panel, ink);
    button(MIN5_UP, "+5", panel, ink);
    button(MIN1_UP, "+1", panel, ink);
    button(MIN5_DOWN, "-5", panel, ink);
    button(MIN1_DOWN, "-1", panel, ink);
    const String digits = alarmScreen::hhmm(draft.hour, draft.minute);
    const int digitsTop = v ? 66 : 58, digitsH = v ? 54 : 46;
    numbers::value(b, digits.c_str(), v ? 10 : 40, digitsTop - offset, v ? 226 : 246, digitsH, displaySettings.clockRegular,
                   draft.enabled ? ink : screenOutput::ink(0x8fa3bb), bg, true);
    for (int day = 0; day < 7; ++day) {
      const bool on = draft.days & (1 << day);
      char key[8];
      snprintf(key, sizeof(key), "day.%d", day);
      button(DAY0 + day, text(key), on ? accent : panel, on ? 0x0b1220 : screenOutput::ink(0x8fa3bb), 12);
    }
    button(TONE, sound, panel, ink, 12);
    button(SUNRISE, String(text(v ? "alarm.sunrise" : "alarm.sunriseTag")) + ": " +
                        (draft.sunrise ? String(draft.sunrise) + " " + text("unit.min") : String(text("alarm.sunriseOff"))),
           draft.sunrise ? screenOutput::surface(0x3a3218) : panel, draft.sunrise ? screenOutput::ink(0xfcd34d) : ink, 12);
    if (index >= 0)
      button(REMOVE, text(confirmDelete ? "touch.confirmDelete" : "touch.delete"),
             confirmDelete ? screenOutput::ink(0xf87171) : panel, confirmDelete ? 0x0b1220 : screenOutput::ink(0xf87171), 12);
    button(CANCEL, text("button.cancel"), panel, ink, 12);
    button(SAVE, text("touch.save"), screenOutput::ink(0x34d399), 0x0b1220, 12);
    screenOutput::present(b, offset);
  }
}
}  // namespace alarmEditor
