#pragma once
// Web radio: HTTP MP3 / AAC streams, HLS (.m3u8) and .m3u / .pls playlists, decoded by the
// bundled CydAudio library (ESP8266Audio subset) and played through the ESP32's built-in DAC
// on GPIO26 (the CYD "SPEAK" amplifier). Stations are kept by station_store.h.
#include <Arduino.h>
#include <ArduinoJson.h>
#include "station_store.h"

namespace radio {
using store::Station;
using store::Category;
using store::FAVORITES;
constexpr int NAME_BYTES = store::NAME_BYTES, URL_BYTES = store::URL_BYTES;
enum Codec : uint8_t { AUTO = 0, MP3 = 1, AAC = 2 };
enum class State : uint8_t { Stopped = 0, Connecting = 1, Playing = 2, Error = 3 };
enum Error : uint8_t { NONE = 0, CONNECT = 1, MEMORY = 2, ENDED = 3, FORMAT = 4, MISSING = 5, HTTPS = 6, PLAYLIST = 7 };
struct Status {
  State state = State::Stopped;
  Error error = NONE;
  // The station playing or last played, and the list it was picked from (a category or
  // FAVORITES); position / total within that list (-1 / 0 when it is no longer in it).
  uint8_t context = 0, category = 0;
  uint16_t id = 0;
  int position = -1, total = 0;
  bool favorite = false;
  bool alarm = false;      // started by an alarm (its volume ramp; not remembered)
  char name[NAME_BYTES] = "";
  char host[48] = "";      // the URL's host, shown when the stream sends no title
  bool hls = false;        // playing an HLS (.m3u8) stream
  uint8_t codec = AUTO;    // codec in use
  uint32_t rate = 0;       // sample rate while playing
  char title[96] = "";     // ICY StreamTitle
  uint32_t buffered = 0, capacity = 0, bytesPerSecond = 0;  // stream ring, updated twice a second
  // An MP3 file from the SD card (music.h) instead of a station.
  bool file = false, paused = false;
  char track[96] = "";               // its display name
  uint32_t elapsed = 0, duration = 0;  // seconds (duration estimated from the bytes used)
  uint32_t filePosition = 0;         // bytes of the file read so far (to resume there)
  uint32_t ended = 0;                // counts files played to their end
};
using Hook = void (*)();

// releaseSpeaker runs before the DAC takes GPIO26, restoreSpeaker after it gives it back.
// keep: hold the ~30 KB decoder block from boot. defaultCategory names the first category
// created on the first run.
void begin(Hook releaseSpeaker, Hook restoreSpeaker, bool keep, const char *defaultCategory,
           const char *englishCategory, const char *chineseCategory);
void reserve(bool keep);
bool reserved();        // the decoder block is held
uint32_t stackFree();   // least free stack of the playing task in bytes, 0 when it is not running
int volume();
// 0..100. persist=false changes only the live level (a volume slider being dragged).
void setVolume(int value, bool persist = true);
// alarm: started by an alarm (not remembered as the last station); level >= 0 sets the live
// volume without saving it.
void play(uint8_t context, uint8_t category, uint16_t id, bool alarm = false, int level = -1);
bool playAt(uint8_t context, int position);  // the station at that place in a list
void stop();
// Plays an MP3 file from the SD card (path under the card, e.g. "/mp3/a.mp3") on the same
// decoder and output as the stations: a station stops it and it stops a station.
// startAt / startSecond: resume at that byte (and count the time from that second).
void playFile(const char *path, const char *display, uint32_t startAt = 0, uint32_t startSecond = 0);
void pause(bool on);  // a playing file only
void service();       // main loop: starts a worker for a command handed over between cores
void toggle();             // stop, or play the current / last station
void step(int direction);  // previous / next station of the current list, starts playing
bool active();             // connecting or playing
Status status();
uint32_t revision();       // bumps on every status, title or list change
// After an edit to the stored stations: position, name and favourite flag of the current
// station are looked up again, and the revision bumps.
void listChanged();
const char *errorKey(Error error);
// Recent output levels for a meter, oldest first, 0..255; returns how many (<= max).
int levels(uint8_t *out, int max);
void writeJson(JsonObject out);
void factoryReset();  // stops and deletes the stored stations (the device restarts after)
// For playback in a browser: the stream a .m3u / .pls playlist points to (any scheme), or the
// URL itself. hls is set for HLS. False with an error message when the playlist cannot be read.
bool streamFor(const String &url, String &stream, bool &hls, String &error);
}  // namespace radio
