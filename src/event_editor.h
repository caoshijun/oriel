#pragma once
// Own calendar events on the touch screen, opened from the calendar day view: "+" adds an
// event on that day, tapping one of your events edits it. Name with the touch keyboard;
// once / yearly / monthly; Gregorian or lunar date; optional reminder time; delete twice.
#include "touch_keyboard.h"

namespace eventEditor {
static bool open = false, typing = false, confirmDelete = false;
static int index = -1;  // -1: new event
static long day = 0;    // the day the editor was opened on
static calendarEvents::Event draft;
static uint32_t touchedAt = 0;

enum Button : uint8_t { NAME, ONCE, YEARLY, MONTHLY, KIND, REMIND, HOUR_DOWN, HOUR_UP, MIN_DOWN, MIN_UP,
                        REMOVE, CANCEL, SAVE, BUTTONS };
struct Box { int x, y, w, h; };
inline Box box(int id, bool v) {
  const int w = v ? 240 : 320;
  const int q = (w - 8) / 4;
  switch (id) {
    case NAME: return v ? Box{4, 34, 232, 34} : Box{4, 34, 312, 30};
    case ONCE: case YEARLY: case MONTHLY: case KIND: {
      const int i = id - ONCE;
      return v ? Box{4 + (i % 2) * 118, 76 + (i / 2) * 36, 114, 32} : Box{4 + i * q, 70, q - 4, 28};
    }
    case REMIND: return v ? Box{4, 152, 232, 32} : Box{4, 104, 312, 28};
    case HOUR_DOWN: case HOUR_UP: case MIN_DOWN: case MIN_UP: {
      const int i = id - HOUR_DOWN;
      return v ? Box{4 + i * 58, 190, 54, 32} : Box{4 + i * q, 138, q - 4, 28};
    }
    case REMOVE: return v ? Box{4, 262, 74, 30} : Box{4, 192, 100, 26};
    case CANCEL: return v ? Box{83, 262, 74, 30} : Box{110, 192, 100, 26};
    case SAVE: return v ? Box{162, 262, 74, 30} : Box{216, 192, 100, 26};
  }
  return {0, 0, 0, 0};
}
inline int hit(int x, int y, bool v) {
  for (int id = 0; id < BUTTONS; ++id) {
    if (id == REMOVE && index < 0) continue;
    if (id >= HOUR_DOWN && id <= MIN_UP && draft.remind < 0) continue;
    const Box b = box(id, v);
    if (x >= b.x - 2 && x < b.x + b.w + 2 && y >= b.y - 2 && y < b.y + b.h + 2) return id;
  }
  return -1;
}
// Date fields from the opened day in the chosen calendar (lunar when the event is lunar).
inline void placeOnDay() {
  int y, m, d;
  lunar::civilFromDays(day, y, m, d);
  draft.leap = false;
  if (draft.lunar) {
    lunar::Date l;
    if (lunar::fromDays(day, l)) { y = l.year; m = l.month; d = l.day; draft.leap = l.leap && draft.repeat != calendarEvents::MONTHLY; }
  }
  draft.year = y;
  draft.month = m;
  draft.day = d;
}
inline void edit(int which, long onDay, uint32_t now) {
  const auto &s = calendarStore::settings();
  index = which >= 0 && which < s.count ? which : -1;
  day = onDay;
  if (index >= 0) draft = s.list[index];
  else {
    draft = calendarEvents::Event();
    draft.repeat = calendarEvents::ONCE;
    placeOnDay();
  }
  open = true;
  typing = index < 0;  // a new event starts with its name
  confirmDelete = false;
  if (typing) touchKeyboard::open(text("calendar.name"), draft.name, calendarEvents::NAME_BYTES - 1, text("touch.ok"));
  touchedAt = now;
}
inline void close() { open = typing = false; }
inline bool tick(uint32_t now) {
  if (open && uint32_t(now - touchedAt) > 90000) { close(); return true; }
  return false;
}
inline bool commit(bool remove) {
  auto next = calendarStore::settings();
  if (remove) {
    if (index < 0) return false;
    for (int i = index; i + 1 < next.count; ++i) next.list[i] = next.list[i + 1];
    --next.count;
  } else {
    if (!calendarEvents::valid(draft)) return false;
    if (index >= 0) next.list[index] = draft;
    else if (next.count < calendarEvents::MAX) next.list[next.count++] = draft;
    else return false;
  }
  return calendarStore::save(next);
}
static bool failed = false;
inline void touch(int x, int y, bool v, uint32_t now) {
  touchedAt = now;
  if (typing) {
    const auto result = touchKeyboard::touch(x, y, v);
    if (result == touchKeyboard::DONE) {
      strlcpy(draft.name, touchKeyboard::value, sizeof(draft.name));
      typing = false;
    } else if (result == touchKeyboard::CANCELLED) {
      typing = false;
      if (!draft.name[0]) close();  // a new event without a name
    }
    return;
  }
  const int id = hit(x, y, v);
  if (id != REMOVE) confirmDelete = false;
  failed = false;
  switch (id) {
    case NAME:
      typing = true;
      touchKeyboard::open(text("calendar.name"), draft.name, calendarEvents::NAME_BYTES - 1, text("touch.ok"));
      break;
    case ONCE: case YEARLY: case MONTHLY:
      draft.repeat = id - ONCE;
      if (index < 0 || draft.lunar) placeOnDay();
      break;
    case KIND: draft.lunar = !draft.lunar; placeOnDay(); break;
    case REMIND: draft.remind = draft.remind < 0 ? 8 * 60 : -1; break;
    case HOUR_DOWN: draft.remind = (draft.remind + 1440 - 60) % 1440; break;
    case HOUR_UP: draft.remind = (draft.remind + 60) % 1440; break;
    case MIN_DOWN: draft.remind = (draft.remind + 1440 - 15) % 1440; break;
    case MIN_UP: draft.remind = (draft.remind + 15) % 1440; break;
    case REMOVE:
      if (!confirmDelete) { confirmDelete = true; break; }
      commit(true);
      close();
      break;
    case CANCEL: close(); break;
    case SAVE:
      if (!draft.name[0]) { typing = true; touchKeyboard::open(text("calendar.name"), "", calendarEvents::NAME_BYTES - 1, text("touch.ok")); break; }
      if (commit(false)) close();
      else failed = true;
      break;
  }
}
inline String dateText() {
  char value[40];
  if (draft.lunar) {
    char month[16], dayName[8];
    lunar::monthName(draft.month, draft.leap, month);
    lunar::dayName(draft.day, dayName);
    if (draft.repeat == calendarEvents::MONTHLY) snprintf(value, sizeof(value), "%s", dayName);
    else if (draft.repeat == calendarEvents::YEARLY) snprintf(value, sizeof(value), "%s%s", month, dayName);
    else snprintf(value, sizeof(value), "%d %s%s", draft.year, month, dayName);
  } else if (draft.repeat == calendarEvents::MONTHLY) snprintf(value, sizeof(value), "%d", draft.day);
  else if (draft.repeat == calendarEvents::YEARLY) snprintf(value, sizeof(value), "%02d-%02d", draft.month, draft.day);
  else snprintf(value, sizeof(value), "%04d-%02d-%02d", draft.year, draft.month, draft.day);
  return value;
}
inline void draw(lgfx::LGFX_Sprite &b, bool v) {
  if (typing) { touchKeyboard::draw(b, v); return; }
  const int w = v ? 240 : 320, h = v ? 296 : 222;
  const uint32_t bg = screenOutput::background(), panel = screenOutput::surface(0x162235);
  const uint32_t ink = screenOutput::ink(), muted = screenOutput::ink(0x8fa3bb), accent = screenOutput::ink(0x93c5fd);
  const String date = dateText();
  for (int offset = 0; offset < h; offset += ROW_HEIGHT) {
    tracker::rowStart(b);
    auto button = [&](int id, const String &label, uint32_t fill, uint32_t color, int size = 12) {
      const Box r = box(id, v);
      if (r.y - offset >= ROW_HEIGHT || r.y + r.h - offset <= 0) return;
      b.fillRoundRect(r.x, r.y - offset, r.w, r.h, 7, fill);
      lcdText::draw(b, label, r.x + 3, r.y + (r.h - size) / 2 - offset, r.w - 6, size, color, fill, true);
    };
    lcdText::draw(b, text(index < 0 ? "touch.newEvent" : "touch.editEvent"), 8, 9 - offset, w / 2, 14, accent, bg);
    // The date may be lunar (Chinese) text: efont covers it in every language.
    touchKeyboard::raw(b, date.c_str(), w / 2, 9 - offset, w / 2 - 8, 14, ink, bg);
    {
      const Box r = box(NAME, v);
      if (r.y - offset < ROW_HEIGHT && r.y + r.h - offset > 0) {
        b.fillRoundRect(r.x, r.y - offset, r.w, r.h, 7, panel);
        touchKeyboard::raw(b, draft.name[0] ? draft.name : text("calendar.name"), r.x + 10, r.y + (r.h - 16) / 2 - offset,
                           r.w - 20, 16, draft.name[0] ? ink : muted, panel);
      }
    }
    const char *repeats[] = {"calendar.repeat.once", "calendar.repeat.yearly", "calendar.repeat.monthly"};
    for (int i = 0; i < 3; ++i) {
      const bool on = draft.repeat == i;
      button(ONCE + i, text(repeats[i]), on ? accent : panel, on ? 0x0b1220 : ink);
    }
    button(KIND, text(draft.lunar ? "calendar.kind.lunar" : "calendar.kind.solar"),
           draft.lunar ? screenOutput::surface(0x3a3218) : panel, draft.lunar ? screenOutput::ink(0xfbbf24) : ink);
    char remind[48];
    if (draft.remind >= 0) snprintf(remind, sizeof(remind), "%s  %02d:%02d", text("calendar.remind"), draft.remind / 60, draft.remind % 60);
    else snprintf(remind, sizeof(remind), "%s  %s", text("calendar.remind"), text("local.off"));
    button(REMIND, remind, draft.remind >= 0 ? screenOutput::ink(0x34d399) : panel, draft.remind >= 0 ? 0x0b1220 : ink);
    if (draft.remind >= 0) {
      button(HOUR_DOWN, "-1h", panel, ink);
      button(HOUR_UP, "+1h", panel, ink);
      button(MIN_DOWN, "-15", panel, ink);
      button(MIN_UP, "+15", panel, ink);
    }
    if (failed) lcdText::draw(b, text("err.calendar"), 8, (v ? 236 : 170) - offset, w - 16, 12, screenOutput::warning(), bg, true);
    if (index >= 0)
      button(REMOVE, text(confirmDelete ? "touch.confirmDelete" : "touch.delete"),
             confirmDelete ? screenOutput::ink(0xf87171) : panel, confirmDelete ? 0x0b1220 : screenOutput::ink(0xf87171));
    button(CANCEL, text("button.cancel"), panel, ink);
    button(SAVE, text("touch.save"), screenOutput::ink(0x34d399), 0x0b1220);
    screenOutput::present(b, offset);
  }
}
}  // namespace eventEditor
