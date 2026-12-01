#pragma once
#include "serial_log.h"
// Calendar events and settings in NVS, the /api/calendar JSON and the reminder check.
// Header-only; included once by main.cpp after alarms.h.
#include <Arduino.h>
#include "prefs_util.h"
#include <ArduinoJson.h>
#include <Preferences.h>
#include "calendar_events.h"

namespace calendarStore {
using calendarEvents::Event;
using calendarEvents::Settings;
static Settings current;
static uint32_t revision = 1;  // bumped on every save (the screen caches its month mask)
static const char *const repeatKeys[] = {"once", "yearly", "monthly"};
static const char *const lunarKeys[] = {"auto", "on", "off"};
static const char *const weekKeys[] = {"auto", "sunday", "monday"};

inline const Settings &settings() { return current; }

inline int keyIndex(const char *value, const char *const *keys, int count) {
  for (int i = 0; i < count; ++i)
    if (value && !strcmp(value, keys[i])) return i;
  return -1;
}
inline void write(JsonObject out, const Settings &s, bool withNext, long today) {
  out["lunar"] = lunarKeys[s.lunarMode % 3];
  out["weekStart"] = weekKeys[s.weekStart % 3];
  out["pageSeconds"] = s.pageSeconds;
  out["max"] = calendarEvents::MAX;
  JsonArray list = out.createNestedArray("events");
  for (int i = 0; i < s.count; ++i) {
    const Event &e = s.list[i];
    JsonObject row = list.createNestedObject();
    row["name"] = e.name;
    row["year"] = e.year;
    row["month"] = e.month;
    row["day"] = e.day;
    row["repeat"] = repeatKeys[e.repeat % 3];
    row["lunar"] = e.lunar;
    row["leap"] = e.leap;
    row["remind"] = e.remind;
    if (withNext) {
      const long day = calendarEvents::next(e, today);
      if (day >= 0) {
        int y, m, d;
        lunar::civilFromDays(day, y, m, d);
        char date[12];
        snprintf(date, sizeof(date), "%04d-%02d-%02d", y, m, d);
        row["next"] = date;
        row["inDays"] = day - today;
      }
    }
  }
}
inline bool parse(JsonObjectConst in, Settings &out, String &error) {
  Settings next;
  const int lunarMode = keyIndex(in["lunar"] | "auto", lunarKeys, 3);
  const int weekStart = keyIndex(in["weekStart"] | "auto", weekKeys, 3);
  if (lunarMode < 0 || weekStart < 0) { error = "Invalid calendar settings"; return false; }
  next.lunarMode = lunarMode;
  next.weekStart = weekStart;
  // Older saved settings have no page time: 5 s.
  const JsonVariantConst pageSeconds = in["pageSeconds"];
  if (!pageSeconds.isNull() && (!pageSeconds.is<int>() || pageSeconds.as<int>() < 2 || pageSeconds.as<int>() > 30)) {
    error = "Invalid calendar settings"; return false;
  }
  next.pageSeconds = pageSeconds | 5;
  JsonArrayConst list = in["events"];
  if (list.isNull()) { error = "Missing events"; return false; }
  if (list.size() > calendarEvents::MAX) { error = "Too many events"; return false; }
  for (JsonObjectConst row : list) {
    Event e;
    const char *name = row["name"] | "";
    if (!*name || strlen(name) >= calendarEvents::NAME_BYTES) { error = "Invalid event name"; return false; }
    strlcpy(e.name, name, sizeof(e.name));
    const int repeat = keyIndex(row["repeat"] | "", repeatKeys, 3);
    if (repeat < 0 || !row["year"].is<int>() || !row["month"].is<int>() || !row["day"].is<int>() ||
        !row["lunar"].is<bool>()) { error = "Invalid event"; return false; }
    e.repeat = repeat;
    e.year = constrain(row["year"].as<int>(), 1900, 2100);
    const int month = row["month"].as<int>(), day = row["day"].as<int>();
    if (month < 1 || month > 12 || day < 1 || day > 31) { error = "Invalid event date"; return false; }
    e.month = month;
    e.day = day;
    e.lunar = row["lunar"].as<bool>();
    e.leap = row["leap"] | false;
    e.remind = row["remind"] | -1;
    if (!calendarEvents::valid(e)) { error = "Invalid event date"; return false; }
    next.list[next.count++] = e;
  }
  out = next;
  return true;
}
inline bool persist(const Settings &s) {
  DynamicJsonDocument doc(8192);
  write(doc.to<JsonObject>(), s, false, 0);
  String json;
  serializeJson(doc, json);
  Preferences p;
  if (!p.begin("calendar", false)) return false;
  const bool ok = p.putString("data", json) == json.length();
  p.end();
  return ok;
}
inline bool save(const Settings &s) {
  if (!persist(s)) return false;
  current = s;
  ++revision;
  return true;
}
inline void begin() {
  Preferences p;
  if (!openSaved(p, "calendar")) return;
  const String json = p.getString("data", "");
  p.end();
  if (json.isEmpty()) return;
  DynamicJsonDocument doc(12288);
  if (deserializeJson(doc, json)) return;
  String error;
  Settings loaded;
  if (parse(doc.as<JsonObjectConst>(), loaded, error)) current = loaded;
  else logOut.printf("CALENDAR_LOAD_FAILED %s\n", error.c_str());
}

// Reminders: called by the main loop once per new local minute of the first clock's zone.
// Events due at the same minute ring together ("A · B").
inline void remind(long today, int minuteOfDay, uint32_t now) {
  char label[96] = "";
  for (int i = 0; i < current.count; ++i) {
    const Event &e = current.list[i];
    if (e.remind != minuteOfDay || !calendarEvents::occursOn(e, today)) continue;
    if (label[0]) strlcat(label, " · ", sizeof(label));
    strlcat(label, e.name, sizeof(label));
  }
  if (label[0]) alarms::ringEvent(label, now);
}
}  // namespace calendarStore
