#pragma once
#include "serial_log.h"
// MP3 playback from the SD card: what plays next. The radio module decodes; this keeps the
// folder, the file and the mode, and moves on when a file ends. No list is held in memory:
// the neighbour of a file is found by reading its folder again (names in natural order).
// Header-only; included once by main.cpp.
#include <dirent.h>
#include "sd_card.h"
#include "radio.h"

namespace music {
enum Mode : uint8_t { ORDER, REPEAT, SHUFFLE, MODES };
static String folder, file;  // folder ("/mp3/x") and file name of the current track
static uint8_t mode = ORDER;
static uint32_t seenEnds = 0;
static bool on = false;  // a file is current (playing, paused, or between two files)
// Paused and put away (the SD card app was left): the decoder's memory is free again; play
// resumes at this byte / second.
static bool parked = false;
static uint32_t parkedAt = 0, parkedSecond = 0;

inline bool isMp3(const char *name) {
  const size_t n = strlen(name);
  return name[0] != '.' && n > 4 && !strcasecmp(name + n - 4, ".mp3");
}
inline bool start(const String &dir, const String &name, uint32_t at = 0, uint32_t second = 0) {
  if (!sdcard::ready()) return false;
  folder = dir;
  file = name;
  on = true;
  parked = false;
  seenEnds = radio::status().ended;
  radio::playFile((dir + "/" + name).c_str(), name.c_str(), at, second);
  logOut.printf("MUSIC_START %s/%s mode=%u\n", dir.c_str(), name.c_str(), unsigned(mode));
  return true;
}
// The next (direction 1) or previous (-1) MP3 of the folder; wrap: from the other end when
// there is none. False when the folder has no other file to play.
inline bool neighbour(int direction, bool wrap, String &out) {
  sdcard::Lock lock;
  DIR *dir = opendir((String("/sd") + folder).c_str());
  if (!dir) return false;
  String best, edge;  // edge: the first (direction 1) or last file, for wrapping
  for (struct dirent *e; (e = readdir(dir));) {
    if (e->d_type == DT_DIR || !isMp3(e->d_name)) continue;
    const int vsCurrent = sdcard::naturalCompare(e->d_name, file.c_str()) * direction;
    if (vsCurrent > 0 && (best.isEmpty() || sdcard::naturalCompare(e->d_name, best.c_str()) * direction < 0)) best = e->d_name;
    if (edge.isEmpty() || sdcard::naturalCompare(e->d_name, edge.c_str()) * direction < 0) edge = e->d_name;
  }
  closedir(dir);
  out = best.length() ? best : wrap ? edge : String();
  return out.length() && out != file;
}
inline bool pickRandom(String &out) {
  sdcard::Lock lock;
  DIR *dir = opendir((String("/sd") + folder).c_str());
  if (!dir) return false;
  int n = 0;
  for (struct dirent *e; (e = readdir(dir));) n += e->d_type != DT_DIR && isMp3(e->d_name);
  if (n < 2) { closedir(dir); return false; }
  int pick = esp_random() % (n - 1);  // any file but the current one
  rewinddir(dir);
  for (struct dirent *e; (e = readdir(dir));) {
    if (e->d_type == DT_DIR || !isMp3(e->d_name) || file == e->d_name) continue;
    if (pick-- == 0) { out = e->d_name; break; }
  }
  closedir(dir);
  return out.length();
}
// Buttons: next / previous always wrap (shuffle picks at random for next).
inline void skip(int direction) {
  if (!on) return;
  String to;
  if (mode == SHUFFLE && direction > 0 ? pickRandom(to) : neighbour(direction, true, to)) start(folder, to);
}
inline void stop() { on = false; parked = false; radio::stop(); }
inline bool paused() {
  const radio::Status s = radio::status();
  return on && (parked || (s.file && s.state == radio::State::Playing && s.paused));
}
// Paused while the SD card app is left: stop, keeping the place (main.cpp).
inline void park() {
  const radio::Status s = radio::status();
  if (!on || parked || !s.file || s.state != radio::State::Playing || !s.paused) return;
  parkedAt = s.filePosition;
  parkedSecond = s.elapsed;
  parked = true;
  radio::stop();
  logOut.printf("MUSIC_PARKED at=%u second=%u\n", unsigned(parkedAt), unsigned(parkedSecond));
}
inline void togglePause() {
  const radio::Status s = radio::status();
  if (!on) { if (file.length()) start(folder, file); return; }  // stopped: the same file again
  if (parked) start(folder, file, parkedAt, parkedSecond);
  else if (s.file && s.state == radio::State::Playing) radio::pause(!s.paused);
  else start(folder, file);  // stopped or failed: play it again
}
inline void nextMode() { mode = (mode + 1) % MODES; }
// Once per loop: follow the end of a file. True when the screen should redraw.
inline bool tick() {
  if (!on) return false;
  const radio::Status s = radio::status();
  if (!s.file) { on = false; parked = false; return true; }  // a station took over
  if (s.ended == seenEnds) return false;
  seenEnds = s.ended;
  String to;
  if (mode == REPEAT) start(folder, file);
  else if (mode == SHUFFLE ? pickRandom(to) : neighbour(1, false, to)) start(folder, to);
  else on = false;  // the end of the folder
  return true;
}
inline bool playing() { const radio::Status s = radio::status(); return on && s.file && radio::active(); }
inline void writeJson(JsonObject out) {
  const radio::Status s = radio::status();
  out["on"] = on && s.file;
  out["state"] = !on || !s.file ? "stopped" : parked ? "paused" : s.state == radio::State::Playing ? (s.paused ? "paused" : "playing")
               : s.state == radio::State::Connecting ? "connecting" : s.state == radio::State::Error ? "error" : "stopped";
  out["folder"] = folder;
  out["file"] = file;
  out["elapsed"] = parked ? parkedSecond : s.file ? s.elapsed : 0;
  out["duration"] = s.file ? s.duration : 0;
  out["volume"] = radio::volume();
  out["mode"] = mode == REPEAT ? "repeat" : mode == SHUFFLE ? "shuffle" : "order";
  if (s.file && s.state == radio::State::Error) out["error"] = radio::errorKey(s.error);
}
}  // namespace music
