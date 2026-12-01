#pragma once
#include "serial_log.h"
// Device and radio backups on the SD card, in the formats of the web page's own backups, so a
// file can go either way:
//   /oriel-config.json  settings (backup::exportConfig: no Wi-Fi, MFA, sound or board preset)
//   /oriel-radio.json   every category and station, favourites and the volume
// Writing goes to "<file>.part" first; an older file is kept as "<file>.bak".
// Radio import reads the file twice: once to check it all, then to replace the stations, so
// a broken file leaves the stations as they were. Header-only; included once by main.cpp.
#include <Preferences.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#include <time.h>
#include "sd_card.h"
#include "config_backup.h"
#include "radio.h"
#include "station_store.h"
#include "radio_backup_reader.h"

namespace sdbackup {
constexpr const char *CONFIG = "/oriel-config.json";
constexpr const char *RADIO = "/oriel-radio.json";

inline String onCard(const String &path) { return String("/sd") + path; }
// Puts a finished "<path>.part" in place, keeping the previous file as "<path>.bak".
inline bool install(const char *path) {
  const String target = onCard(path), part = target + ".part", old = target + ".bak";
  struct stat st;
  if (stat(target.c_str(), &st) == 0) {
    ::unlink(old.c_str());
    if (::rename(target.c_str(), old.c_str()) != 0) return false;
  }
  return ::rename(part.c_str(), target.c_str()) == 0;
}

inline bool exportConfig(const DisplaySettings &display, String &error) {
  sdcard::Lock lock;
  if (!sdcard::ready()) { error = "No SD card"; return false; }
  const String json = backup::exportConfig(display);
  if (json.isEmpty()) { error = "Export failed"; return false; }
  const String part = onCard(CONFIG) + ".part";
  sdcard::borrow();
  const int fd = ::open(part.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
  if (fd < 0) { sdcard::failed(); error = "Cannot write to the SD card"; return false; }
  const bool written = ::write(fd, json.c_str(), json.length()) == ssize_t(json.length());
  if (::close(fd) != 0 || !written || !install(CONFIG)) {
    ::unlink(part.c_str());
    error = "Cannot write to the SD card";
    return false;
  }
  logOut.printf("SD_EXPORT config bytes=%u\n", unsigned(json.length()));
  return true;
}

// Reads /oriel-config.json and stages it like the web import (main.cpp applies it on the
// next start). The caller restarts.
inline bool stageConfig(Preferences &prefs, String &error) {
  sdcard::Lock lock;
  if (!sdcard::ready()) { error = "No SD card"; return false; }
  sdcard::borrow();
  const String text = backup::readFile(CONFIG);
  if (text.isEmpty()) { error = "No backup on the SD card"; return false; }
  DynamicJsonDocument doc(backup::maxBytes);
  if (deserializeJson(doc, text) || !backup::valid(doc.as<JsonObjectConst>())) { error = "Invalid Oriel configuration"; return false; }
  String raw;
  serializeJson(doc, raw);
  if (!backup::stagePending(raw)) { error = "Configuration could not be staged"; return false; }
  return true;
}

struct Counts { int categories = 0, stations = 0, skipped = 0; };

namespace detail {
struct ExportState { File *file; int count; bool ok; };
inline bool writeStation(const radio::store::Station &s, int, void *context) {
  ExportState &state = *static_cast<ExportState *>(context);
  StaticJsonDocument<512> row;
  row["name"] = s.name;
  row["url"] = s.url;
  row["codec"] = s.codec == 1 ? "mp3" : s.codec == 2 ? "aac" : "auto";
  row["favorite"] = bool(s.flags & radio::store::FAVORITE);
  if (state.count++) state.file->print(",\n");
  state.file->print("    ");
  state.ok = state.ok && serializeJson(row, *state.file) > 0;
  return state.ok;
}
}  // namespace detail

inline bool exportRadio(const char *firmware, Counts &counts, String &error) {
  sdcard::Lock lock;
  if (!sdcard::ready()) { error = "No SD card"; return false; }
  const String part = String(RADIO) + ".part";
  sdcard::borrow();
  File file = sdcard::fs().open(part, FILE_WRITE);
  if (!file) { sdcard::failed(); error = "Cannot write to the SD card"; return false; }
  StaticJsonDocument<192> head;
  head["format"] = "oriel-radio-backup";
  head["version"] = 1;
  const time_t now = time(nullptr);
  char created[24];
  if (now > 1577836800) { strftime(created, sizeof(created), "%Y-%m-%dT%H:%M:%SZ", gmtime(&now)); head["created"] = created; }
  head["firmware"] = firmware;
  head["volume"] = radio::store::volume();
  String text;
  serializeJson(head, text);
  text.remove(text.length() - 1);  // reopen the object for the categories
  file.print(text);
  file.print(",\"categories\":[\n");
  radio::store::Category cats[radio::store::MAX_CATEGORIES];
  const int n = radio::store::categories(cats);
  bool ok = true;
  for (int i = 0; i < n && ok; ++i) {
    StaticJsonDocument<96> name;
    name.set(cats[i].name);
    file.print(i ? ",\n  {\"name\":" : "  {\"name\":");
    serializeJson(name, file);
    file.print(",\"stations\":[\n");
    detail::ExportState state{&file, 0, true};
    radio::store::each(cats[i].id, detail::writeStation, &state);
    ok = state.ok;
    file.print("\n  ]}");
    counts.categories++;
    counts.stations += state.count;
  }
  file.print("\n]}\n");
  ok = ok && !file.getWriteError();
  file.close();
  if (!ok || !install(RADIO)) {
    ::unlink(onCard(part).c_str());
    error = "Cannot write to the SD card";
    return false;
  }
  logOut.printf("SD_EXPORT radio categories=%d stations=%d\n", counts.categories, counts.stations);
  return true;
}

namespace detail {
// Receives the backup from radiobackup::read: counts it (check) or stores it (apply).
struct StoreSink {
  bool apply = false;
  uint8_t existing[radio::store::MAX_CATEGORIES] = {};
  int existingCount = 0, volume = -1, inCategory = 0;
  uint8_t current = 0;
  bool open = false;
  Counts counts;
  String error;

  void beginCategory(int index) {
    inCategory = 0;
    open = false;
    if (index >= radio::store::MAX_CATEGORIES) return;
    if (apply) {
      uint8_t id = index < existingCount ? existing[index] : 0;
      char temp[8];
      snprintf(temp, sizeof(temp), "#%d", index + 1);
      if (!id && !radio::store::addCategory(temp, id, error)) return;
      if (!radio::store::importBegin(id, error)) return;
      current = id;
    }
    open = true;
  }
  void station(int, const radiobackup::BackupStation &s) {
    radio::store::Station st;
    strlcpy(st.name, s.name, sizeof(st.name));
    strlcpy(st.url, s.url, sizeof(st.url));
    st.codec = s.codec;
    st.flags = s.favorite ? radio::store::FAVORITE : 0;
    String why;
    if (!open || inCategory >= radio::store::MAX_PER_CATEGORY || s.tooLong || !radio::store::cleanStation(st, why)) {
      counts.skipped++;
      return;
    }
    if (apply && !radio::store::importAdd(st, error)) return;
    inCategory++;
    counts.stations++;
  }
  void endCategory(int index, const char *name) {
    if (index >= radio::store::MAX_CATEGORIES) return;
    counts.categories++;
    if (!apply || !open) return;
    open = false;
    if (!radio::store::importCommit(error)) return;
    char clean[radio::store::NAME_BYTES];
    if (*name) strlcpy(clean, name, sizeof(clean));
    else snprintf(clean, sizeof(clean), "#%d", index + 1);
    String ignored;  // the stations are in: a name the store refuses keeps the old one
    radio::store::renameCategory(current, clean, ignored);
  }
  void setVolume(int value) { volume = value; }
  bool failed() { return error.length() > 0; }
};
// radiobackup calls sink.volume(); StoreSink keeps the value under a different name.
struct SinkAdapter {
  StoreSink &s;
  void beginCategory(int i) { s.beginCategory(i); }
  void station(int i, const radiobackup::BackupStation &st) { s.station(i, st); }
  void endCategory(int i, const char *name) { s.endCategory(i, name); }
  void volume(int v) { s.setVolume(v); }
  bool failed() { return s.failed(); }
};
inline radiobackup::Result readRadio(StoreSink &sink) {
  sdcard::borrow();
  File file = sdcard::fs().open(RADIO);
  if (!file || file.isDirectory()) return radiobackup::Result::NOT_BACKUP;
  SinkAdapter adapter{sink};
  const radiobackup::Result result = radiobackup::read(file, adapter);
  file.close();
  return result;
}
}  // namespace detail

inline bool importRadio(Counts &counts, String &error) {
  sdcard::Lock lock;
  if (!sdcard::ready()) { error = "No SD card"; return false; }
  if (!sdcard::fs().exists(RADIO)) { error = "No backup on the SD card"; return false; }
  detail::StoreSink check;
  const radiobackup::Result checked = detail::readRadio(check);
  if (checked == radiobackup::Result::NOT_BACKUP) { error = "This is not a Oriel radio backup file"; return false; }
  if (checked != radiobackup::Result::OK) { error = "The radio backup is damaged"; return false; }
  if (!check.counts.categories) { error = "The radio backup has no categories"; return false; }
  radio::stop();
  detail::StoreSink sink;
  sink.apply = true;
  radio::store::Category cats[radio::store::MAX_CATEGORIES];
  sink.existingCount = radio::store::categories(cats);
  for (int i = 0; i < sink.existingCount; ++i) sink.existing[i] = cats[i].id;
  const radiobackup::Result applied = detail::readRadio(sink);
  if (applied != radiobackup::Result::OK || sink.failed()) {
    radio::store::importAbort();
    radio::listChanged();
    error = sink.failed() ? sink.error : String("The radio backup is damaged");
    logOut.printf("SD_IMPORT radio failed: %s\n", error.c_str());
    return false;
  }
  // Categories the backup does not have go (the device keeps at least the first one).
  for (int i = sink.counts.categories; i < sink.existingCount; ++i) {
    String ignored;
    radio::store::deleteCategory(sink.existing[i], ignored);
  }
  if (sink.volume >= 0) radio::setVolume(sink.volume);
  radio::listChanged();
  counts = sink.counts;
  logOut.printf("SD_IMPORT radio categories=%d stations=%d skipped=%d\n", counts.categories, counts.stations, counts.skipped);
  return true;
}
}  // namespace sdbackup
