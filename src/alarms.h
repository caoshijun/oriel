#pragma once
#include "serial_log.h"
// Alarms, countdown / pomodoro timer, market open/close chimes and the speaker player.
// Header-only on purpose: included once by main.cpp after zones.h and offsetAt().
//
// Speaker: the CYD "SPEAK" connector is driven by GPIO26 through an on-board amplifier.
// LEDC channel 4 (timer 2) produces square-wave notes; the RGB LED uses channels 0-2
// (timers 0/1) and the backlight channel 7 (timer 3), so nothing shares its timer.
// An esp_timer callback steps the melody every 10 ms, so notes stay on time while the
// main loop is busy drawing.
#include <Arduino.h>
#include "prefs_util.h"
#include <ArduinoJson.h>
#include <Preferences.h>
#include <esp_timer.h>
#include <math.h>
#include <time.h>
#include "radio.h"
#include "sd_card.h"
#include <sys/stat.h>
#include "sound_calibration.h"

int offsetAt(time_t now, int index);

namespace alarms {
constexpr int MAX = 8, TONES = 10, LABEL_BYTES = 32, FILE_BYTES = 96;
constexpr int SPEAKER_PIN = 26, SPEAKER_CHANNEL = 4;
enum Kind : uint8_t { NONE = 0, ALARM = 1, TIMER = 2, FOCUS_DONE = 3, REST_DONE = 4, EVENT = 5 };
enum class TimerMode : uint8_t { Idle = 0, Countdown = 1, Focus = 2, Rest = 3 };
constexpr const char *toneKeys[TONES] = {"tone.beep", "tone.chime", "tone.melody", "tone.gentle",
                                         "tone.birds", "tone.rising", "tone.digital", "tone.piano",
                                         "tone.windchime", "tone.reveille"};
constexpr const char *timerModes[] = {"idle", "countdown", "focus", "rest"};

struct Alarm {
  bool enabled = true;
  int16_t zone = -1;      // zones.h index; -1 follows the first clock's zone
  uint8_t hour = 7, minute = 0;
  uint8_t days = 0x3e;    // bit 0 = Sunday ... bit 6 = Saturday; 0 rings once
  uint8_t tone = 1, snooze = 9, sunrise = 0;  // minutes; sunrise 0 = off
  // Web radio station to ring with (the tone is the fallback): category and station id, 0 =
  // the tone. legacyStation: the v1.9 radio's list index, read from older settings and turned
  // into category + id once the station store is up (migrateStations).
  uint8_t stationCategory = 0;
  uint16_t stationId = 0;
  int8_t legacyStation = -1;
  char label[LABEL_BYTES] = "";
  // An MP3 on the SD card to ring with instead ("/mp3/..."; empty = none). The tone is the
  // fallback when the card or the file is missing or the file does not play.
  char file[FILE_BYTES] = "";
};
struct Settings {
  Alarm list[MAX];
  uint8_t count = 0;
  uint8_t volume = 70, ringMinutes = 5;
  bool brief = true, chime = false;
  uint8_t focus = 25, rest = 5;
};
struct TimerState {
  TimerMode mode = TimerMode::Idle;
  bool running = false;
  uint32_t remaining = 0, total = 0;  // seconds
  uint8_t round = 0;
};

// ---- Speaker -----------------------------------------------------------------------
struct Note { uint16_t hz, ms; };
// Short original patterns; a 0 Hz note is a rest. Each loops until the ring stops.
static const Note beepTone[] = {{2000,90},{0,70},{2000,90},{0,70},{2000,90},{0,70},{2000,90},{0,620}};
static const Note chimeTone[] = {{1047,170},{1319,170},{1568,170},{2093,380},{0,760}};
static const Note melodyTone[] = {{784,140},{988,140},{1175,140},{988,140},{1319,280},{1175,140},
                                  {988,140},{784,280},{880,140},{1047,140},{1175,420},{0,640}};
static const Note gentleTone[] = {{523,420},{659,420},{784,640},{0,1300}};
// v3.1.1. Birds: short high chirps. Rising: a climbing call. Digital: the four-beep bedside
// clock. Piano: a C major arpeggio up and down. Wind chime: high pentatonic notes left to
// ring out. Reveille: the traditional bugle call (public domain), on the bugle's G C E G.
static const Note birdsTone[] = {{2637,45},{3136,45},{2637,45},{0,140},{3520,40},{2960,40},{0,110},
                                 {2794,55},{3322,55},{2794,55},{0,1100}};
static const Note risingTone[] = {{523,130},{0,60},{659,130},{0,60},{784,130},{0,60},{1047,300},{0,700}};
static const Note digitalTone[] = {{2600,70},{0,60},{2600,70},{0,60},{2600,70},{0,60},{2600,70},{0,560}};
static const Note pianoTone[] = {{523,170},{659,170},{784,170},{1047,170},{1319,340},{1047,170},{784,170},
                                 {659,170},{523,340},{0,600}};
static const Note windchimeTone[] = {{1568,320},{1760,240},{2093,420},{1319,280},{1760,460},{2349,380},{0,1100}};
static const Note reveilleTone[] = {{392,120},{523,120},{659,240},{523,240},{392,120},{523,120},{659,240},{523,240},
                                    {392,120},{523,120},{659,240},{523,120},{659,120},{784,480},{0,700}};
static const Note openChime[] = {{880,150},{1319,320},{0,60}};
static const Note closeChime[] = {{1319,150},{880,320},{0,60}};
static const Note doneTone[] = {{1568,110},{0,80},{1568,110},{0,80},{2093,240},{0,700}};
struct Sequence { const Note *notes; uint8_t count; bool pluck; };
static const Sequence sequences[] = {
    {beepTone, sizeof(beepTone) / sizeof(Note), false},
    {chimeTone, sizeof(chimeTone) / sizeof(Note), true},
    {melodyTone, sizeof(melodyTone) / sizeof(Note), true},
    {gentleTone, sizeof(gentleTone) / sizeof(Note), true},
    {birdsTone, sizeof(birdsTone) / sizeof(Note), true},
    {risingTone, sizeof(risingTone) / sizeof(Note), false},
    {digitalTone, sizeof(digitalTone) / sizeof(Note), false},
    {pianoTone, sizeof(pianoTone) / sizeof(Note), true},
    {windchimeTone, sizeof(windchimeTone) / sizeof(Note), true},
    {reveilleTone, sizeof(reveilleTone) / sizeof(Note), false},
    {openChime, sizeof(openChime) / sizeof(Note), true},
    {closeChime, sizeof(closeChime) / sizeof(Note), true},
    {doneTone, sizeof(doneTone) / sizeof(Note), true},
};
// The ring tones come first (index = Alarm::tone), then the chimes.
enum : uint8_t { SEQ_OPEN = TONES, SEQ_CLOSE = TONES + 1, SEQ_DONE = TONES + 2 };

namespace player {
// play()/stop() run on the loop task; step() on the esp_timer task. A request is handed
// over through `pending*` + `generation` and step() owns the playback position.
static portMUX_TYPE lock = portMUX_INITIALIZER_UNLOCKED;
static esp_timer_handle_t timer = nullptr;
static volatile uint32_t generation = 0;
static volatile int8_t pendingSequence = -1;
static volatile bool pendingLoop = false;
static volatile uint8_t pendingVolume = 0;
static volatile uint32_t pendingRamp = 0, pendingLimit = 0;
static volatile bool active = false;
// Diagnostics for /api/alarms: notes started and the last duty written (0..512).
static volatile uint32_t notesPlayed = 0, lastDutyValue = 0, lastNoteHz = 0;
// Owned by step():
static uint32_t seen = 0, noteAt = 0, startedAt = 0, limit = 0, rampMs = 0;
static int8_t sequence = -1;
static bool looping = false;
static uint8_t volume = 0, index = 0;
static uint16_t lastHz = 0;
// Fundamental amplitude of a square wave is proportional to sin(pi * duty), so the duty
// that gives amplitude a is asin(a)/pi (10-bit; 512 = 50% = loudest).
inline uint32_t duty(float amplitude) {
  amplitude = constrain(amplitude, 0.0f, 1.0f);
  return uint32_t(asinf(amplitude) / float(M_PI) * 1024.0f + .5f);
}
inline void silence() {
  ledcWrite(SPEAKER_CHANNEL, 0);
  lastHz = 0;
}
static void finish() {
  sequence = -1;
  active = false;
  silence();
}
static void step(void *) {
  const uint32_t now = millis();
  portENTER_CRITICAL(&lock);
  const bool changed = generation != seen;
  if (changed) {
    seen = generation;
    sequence = pendingSequence;
    looping = pendingLoop;
    volume = pendingVolume;
    rampMs = pendingRamp;
    limit = pendingLimit;
  }
  portEXIT_CRITICAL(&lock);
  if (changed) {
    index = 0;
    noteAt = startedAt = now;
    if (sequence < 0) finish();
  }
  if (sequence < 0) return;
  if (limit && uint32_t(now - startedAt) >= limit) { finish(); return; }
  const Sequence &seq = sequences[sequence];
  while (uint32_t(now - noteAt) >= seq.notes[index].ms) {
    noteAt += seq.notes[index].ms;
    if (++index >= seq.count) {
      if (!looping) { finish(); return; }
      index = 0;
    }
  }
  const Note &note = seq.notes[index];
  if (!note.hz) {
    if (lastHz) silence();
    return;
  }
  if (note.hz != lastHz) {
    ledcWriteTone(SPEAKER_CHANNEL, note.hz);
    lastHz = note.hz;
    ++notesPlayed;
    lastNoteHz = note.hz;
  }
  // Loudness grows roughly with amplitude squared; the ramp starts at a quarter and the
  // pluck lets each note decay a little, which sounds far softer than a flat square wave.
  const float target = volume / 100.0f;
  // Linear in the slider: a small CYD speaker is quiet, so keep the top of the range loud.
  float amplitude = target;
  if (rampMs) amplitude *= .25f + .75f * min(1.0f, float(now - startedAt) / rampMs);
  if (seq.pluck) amplitude *= 1.0f - .55f * min(1.0f, float(now - noteAt) / max<uint16_t>(1, note.ms));
  lastDutyValue = duty(amplitude * soundCalibration::outputLimit() / 100.0f);
  ledcWrite(SPEAKER_CHANNEL, lastDutyValue);
}
inline void begin() {
  ledcSetup(SPEAKER_CHANNEL, 2000, 10);
  ledcAttachPin(SPEAKER_PIN, SPEAKER_CHANNEL);
  ledcWrite(SPEAKER_CHANNEL, 0);
  esp_timer_create_args_t args = {};
  args.callback = step;
  args.name = "speaker";
  if (esp_timer_create(&args, &timer) == ESP_OK) esp_timer_start_periodic(timer, 10000);
}
inline void request(int which, bool loop, int level, uint32_t ramp, uint32_t limitMs) {
  portENTER_CRITICAL(&lock);
  pendingSequence = which;
  pendingLoop = loop;
  pendingVolume = constrain(level, 0, 100);
  pendingRamp = ramp;
  pendingLimit = limitMs;
  active = which >= 0;
  ++generation;
  portEXIT_CRITICAL(&lock);
}
inline void play(int which, bool loop, int level, uint32_t ramp = 0, uint32_t limitMs = 0) {
  logOut.printf("SPEAKER_PLAY seq=%d loop=%d volume=%d limit=%lu timer=%d notes=%lu\n", which, loop, level,
                (unsigned long)limitMs, timer != nullptr, (unsigned long)notesPlayed);
  request(which, loop, level, ramp, limitMs);
}
inline void stop() { request(-1, false, 0, 0, 0); }
inline bool playing() { return active; }
}  // namespace player

// ---- State ---------------------------------------------------------------------------
static Settings current;
static Kind ringKind = NONE;
static int ringIndex = -1;
static uint32_t ringStarted = 0;
static int snoozeIndex = -1;
static time_t snoozeUntil = 0;
static time_t lastMinute = -1;
static float sunriseLevel = -1;
static uint32_t chimeUntil = 0;
// Alarm ringing through a web radio station: falls back to the tone if the stream is not
// playing within 12 s or fails later.
static bool ringRadio = false;
static uint32_t radioDeadline = 0;
// Alarm ringing with an MP3 from the SD card (played by the radio task, like the music app);
// it starts again when it ends and falls back to the tone when it fails.
static bool ringCard = false;
static bool cardPlayed = false;  // it has played (so a stop means the file ended)
// Set by main.cpp: run before an alarm takes the player for its MP3 (the music app lets go).
static void (*beforeCardRing)() = nullptr;
static bool chimePending = false;  // a new minute started; main loop calls chime()
static uint32_t alertUntil = 0;     // air quality warning: the LED pulses red
static char eventLabel[96] = "";    // calendar reminder shown on the ring screen
// Timer counts in milliseconds of millis(), so it works before NTP has synchronised.
static TimerMode timerMode = TimerMode::Idle;
static bool timerRunning = false;
static uint32_t timerTotal = 0, timerLeftMs = 0, timerEndMs = 0;
static uint8_t timerRound = 0;
static uint32_t revision = 0;  // bumped on every state change the screen shows

inline const Settings &settings() { return current; }
inline Kind ringing() { return ringKind; }
inline int ringingIndex() { return ringIndex; }
inline bool chiming(uint32_t now) { return chimeUntil && int32_t(chimeUntil - now) > 0; }
inline bool alerting(uint32_t now) { return alertUntil && int32_t(alertUntil - now) > 0; }
inline const char *eventText() { return eventLabel; }
inline int zoneOf(const Alarm &alarm, int fallback) {
  return alarm.zone >= 0 && alarm.zone < zoneCount ? alarm.zone : fallback;
}

// ---- Persistence ---------------------------------------------------------------------
inline void writeSettings(JsonObject out, const Settings &s) {
  out["volume"] = s.volume;
  out["ringMinutes"] = s.ringMinutes;
  out["brief"] = s.brief;
  out["chime"] = s.chime;
  out["focus"] = s.focus;
  out["rest"] = s.rest;
  JsonArray list = out.createNestedArray("alarms");
  for (int i = 0; i < s.count; ++i) {
    const Alarm &a = s.list[i];
    JsonObject row = list.createNestedObject();
    row["enabled"] = a.enabled;
    row["zone"] = a.zone >= 0 && a.zone < zoneCount ? zones[a.zone].id : "";
    row["hour"] = a.hour;
    row["minute"] = a.minute;
    row["days"] = a.days;
    row["tone"] = a.tone;
    row["snooze"] = a.snooze;
    row["sunrise"] = a.sunrise;
    if (a.stationId) {
      row["stationCat"] = a.stationCategory;
      row["stationId"] = a.stationId;
    } else if (a.legacyStation >= 0) row["station"] = a.legacyStation;
    if (a.file[0]) row["file"] = a.file;
    row["label"] = a.label;
  }
}
inline bool range(JsonVariantConst value, int low, int high, int &out) {
  if (!value.is<int>()) return false;
  out = value.as<int>();
  return out >= low && out <= high;
}
inline bool parse(JsonObjectConst in, Settings &out, String &error) {
  Settings next;
  int value;
  if (!range(in["volume"], 0, 100, value)) { error = "Invalid alarm volume"; return false; }
  next.volume = value;
  if (!range(in["ringMinutes"], 1, 30, value)) { error = "Invalid ring duration"; return false; }
  next.ringMinutes = value;
  if (!range(in["focus"], 1, 120, value)) { error = "Invalid focus minutes"; return false; }
  next.focus = value;
  if (!range(in["rest"], 1, 60, value)) { error = "Invalid break minutes"; return false; }
  next.rest = value;
  if (!in["brief"].is<bool>() || !in["chime"].is<bool>()) { error = "Invalid alarm settings"; return false; }
  next.brief = in["brief"].as<bool>();
  next.chime = in["chime"].as<bool>();
  JsonArrayConst list = in["alarms"].as<JsonArrayConst>();
  if (list.isNull() || list.size() > MAX) { error = "Maximum 8 alarms"; return false; }
  for (JsonObjectConst row : list) {
    Alarm a;
    if (!row["enabled"].is<bool>()) { error = "Invalid alarm"; return false; }
    a.enabled = row["enabled"].as<bool>();
    const char *zone = row["zone"] | "";
    a.zone = *zone ? zoneIndex(zone) : -1;
    if (*zone && a.zone < 0) { error = "Unknown zone ID"; return false; }
    if (!range(row["hour"], 0, 23, value)) { error = "Invalid alarm time"; return false; }
    a.hour = value;
    if (!range(row["minute"], 0, 59, value)) { error = "Invalid alarm time"; return false; }
    a.minute = value;
    if (!range(row["days"], 0, 127, value)) { error = "Invalid alarm repeat"; return false; }
    a.days = value;
    if (!range(row["tone"], 0, TONES - 1, value)) { error = "Invalid alarm tone"; return false; }
    a.tone = value;
    if (!range(row["snooze"], 1, 30, value)) { error = "Invalid snooze minutes"; return false; }
    a.snooze = value;
    if (!range(row["sunrise"], 0, 30, value)) { error = "Invalid sunrise minutes"; return false; }
    a.sunrise = value;
    if (row.containsKey("stationId")) {
      if (!range(row["stationId"], 0, 65535, value)) { error = "Invalid alarm station"; return false; }
      a.stationId = value;
      if (!range(row["stationCat"], a.stationId ? 1 : 0, 255, value)) { error = "Invalid alarm station"; return false; }
      a.stationCategory = a.stationId ? value : 0;
    } else if (row.containsKey("station")) {  // v1.9: an index into its 12-station list
      if (!range(row["station"], -1, 11, value)) { error = "Invalid alarm station"; return false; }
      a.legacyStation = value;
    }
    const char *file = row["file"] | "";
    if (*file) {
      const size_t n = strlen(file);
      if (n >= FILE_BYTES || file[0] != '/' || n < 6 || strcasecmp(file + n - 4, ".mp3") || strstr(file, "..")) {
        error = "Invalid alarm file";
        return false;
      }
      strlcpy(a.file, file, sizeof(a.file));
      a.stationId = 0;  // one source: the file
      a.stationCategory = 0;
      a.legacyStation = -1;
    }
    const char *label = row["label"] | "";
    if (strlen(label) >= LABEL_BYTES) { error = "Alarm label too long"; return false; }
    strlcpy(a.label, label, sizeof(a.label));
    next.list[next.count++] = a;
  }
  out = next;
  return true;
}
inline bool persist(const Settings &s) {
  DynamicJsonDocument doc(6144);
  writeSettings(doc.to<JsonObject>(), s);
  if (doc.overflowed()) return false;
  String raw;
  serializeJson(doc, raw);
  Preferences store;
  if (!store.begin("alarms", false)) return false;
  const bool ok = store.putString("cfg", raw) == raw.length();
  store.end();
  return ok;
}
inline bool save(const Settings &next) {
  if (!persist(next)) return false;
  current = next;
  if (snoozeIndex >= current.count) { snoozeIndex = -1; snoozeUntil = 0; }
  if (ringKind == ALARM && ringIndex >= current.count) ringIndex = -1;
  ++revision;
  return true;
}
// The station an alarm rings with, if it still exists.
inline bool stationOf(const Alarm &a, radio::Station &out) {
  return a.stationId && radio::store::find(a.stationCategory, a.stationId, out);
}
// After the station store is up: v1.9 alarms named a station by its place in the old list,
// which became the first category in the same order.
inline void migrateStations() {
  Settings next = current;
  bool changed = false;
  radio::Category cats[radio::store::MAX_CATEGORIES];
  const int n = radio::store::categories(cats);
  for (int i = 0; i < next.count; ++i) {
    Alarm &a = next.list[i];
    if (a.legacyStation < 0) continue;
    radio::Station st;
    if (n && radio::store::at(cats[0].id, a.legacyStation, st)) {
      a.stationCategory = st.category;
      a.stationId = st.id;
    }
    a.legacyStation = -1;
    changed = true;
  }
  if (changed && save(next)) logOut.println("ALARM_STATIONS_MIGRATED");
}
inline void load() {
  Preferences store;
  if (!openSaved(store, "alarms")) return;
  const String raw = store.getString("cfg", "");
  store.end();
  if (raw.isEmpty()) return;
  DynamicJsonDocument doc(6144);
  String error;
  Settings next;
  if (!deserializeJson(doc, raw) && parse(doc.as<JsonObjectConst>(), next, error)) current = next;
}

// ---- Time helpers --------------------------------------------------------------------
inline int weekday(time_t localSeconds) { return int(((localSeconds / 86400) + 4) % 7); }
// Next time (UTC) the alarm rings after `utc`, searching eight local days; 0 if none.
inline time_t nextRing(const Alarm &a, int zone, time_t utc) {
  if (!a.enabled || utc < 1577836800) return 0;
  const int offset = offsetAt(utc, zone) * 60;
  const time_t local = utc + offset;
  const time_t day = local - local % 86400;
  for (int d = 0; d < 8; ++d) {
    const time_t candidate = day + d * 86400 + a.hour * 3600 + a.minute * 60;
    if (candidate <= local) continue;
    if (a.days && !(a.days & (1 << weekday(candidate)))) continue;
    // Re-read the offset at that moment so DST changes in between are honoured.
    const time_t guess = candidate - offset;
    return candidate - offsetAt(guess, zone) * 60;
  }
  return 0;
}
// Soonest upcoming ring (snooze included); false when nothing is scheduled.
inline bool next(time_t utc, int fallbackZone, time_t &at, int &index) {
  at = 0;
  index = -1;
  if (snoozeIndex >= 0 && snoozeUntil > utc) { at = snoozeUntil; index = snoozeIndex; }
  for (int i = 0; i < current.count; ++i) {
    const time_t when = nextRing(current.list[i], zoneOf(current.list[i], fallbackZone), utc);
    if (when && (!at || when < at)) { at = when; index = i; }
  }
  return index >= 0;
}

// ---- Ringing -------------------------------------------------------------------------
// The alarm's MP3 is on a mounted card ("/mp3/x.mp3" lives at /sd/mp3/x.mp3).
inline bool cardFileReady(const char *file) {
  sdcard::Lock lock;
  if (!sdcard::ready()) return false;
  struct stat info;
  return stat((String("/sd") + file).c_str(), &info) == 0 && S_ISREG(info.st_mode) && info.st_size > 0;
}
inline void startCardFile(const char *file) {
  if (beforeCardRing) beforeCardRing();
  const char *name = strrchr(file, '/');
  radio::setVolume(current.volume / 4, false);
  radio::playFile(file, name ? name + 1 : file);  // a path on the card (SD.open)
}
inline void startRing(Kind kind, int index, uint32_t now) {
  ringKind = kind;
  ringIndex = index;
  ringStarted = now;
  ++revision;
  const bool alarm = kind == ALARM && index >= 0 && index < current.count;
  radio::Station station;
  ringCard = false;
  if (alarm && current.list[index].file[0]) {
    if (cardFileReady(current.list[index].file)) {
      player::stop();
      ringRadio = false;
      ringCard = true;
      cardPlayed = false;
      radioDeadline = now + 10000;
      startCardFile(current.list[index].file);
      return;
    }
    logOut.printf("ALARM_FILE_MISSING %s\n", current.list[index].file);  // the tone below
  } else if (alarm && stationOf(current.list[index], station)) {
    player::stop();
    ringRadio = true;
    radioDeadline = now + 12000;
    radio::play(station.category, station.category, station.id, true, current.volume / 4);
    return;
  }
  if (ringRadio || radio::active()) radio::stop();
  ringRadio = false;
  if (alarm)
    player::play(current.list[index].tone, true, current.volume, 30000);
  else if (kind == EVENT)
    player::play(3, true, max(20, current.volume * 3 / 4));  // gentle
  else
    player::play(kind == TIMER ? SEQ_DONE : 1, true, current.volume);
}
// The station did not come up (or dropped): ring with the alarm's own tone instead.
inline void radioFallback() {
  ringRadio = false;
  ringCard = false;
  radio::stop();
  if (ringKind == ALARM && ringIndex >= 0 && ringIndex < current.count)
    player::play(current.list[ringIndex].tone, true, current.volume, 30000);
}
inline void stopRing() {
  ringKind = NONE;
  ringIndex = -1;
  player::stop();
  if (ringRadio || ringCard) radio::stop();
  ringRadio = ringCard = false;
  ++revision;
}
inline void dismiss() {
  if (ringKind == ALARM && snoozeIndex == ringIndex) { snoozeIndex = -1; snoozeUntil = 0; }
  stopRing();
}
// ---- Timer ---------------------------------------------------------------------------
inline void startTimer(TimerMode mode, uint32_t seconds, uint32_t now) {
  timerMode = mode;
  timerTotal = seconds;
  timerLeftMs = seconds * 1000UL;
  timerEndMs = now + timerLeftMs;
  timerRunning = true;
  ++revision;
}
inline void startCountdown(uint32_t seconds, uint32_t now) {
  timerRound = 0;
  startTimer(TimerMode::Countdown, constrain(seconds, 1UL, 359999UL), now);
}
inline void startFocus(uint32_t now) {
  timerRound = timerMode == TimerMode::Rest ? timerRound + 1 : 1;
  startTimer(TimerMode::Focus, current.focus * 60UL, now);
}
inline void startRest(uint32_t now) { startTimer(TimerMode::Rest, current.rest * 60UL, now); }
inline void pauseTimer(uint32_t now) {
  if (!timerRunning) return;
  timerLeftMs = int32_t(timerEndMs - now) > 0 ? timerEndMs - now : 0;
  timerRunning = false;
  ++revision;
}
inline void resumeTimer(uint32_t now) {
  if (timerRunning || timerMode == TimerMode::Idle) return;
  timerEndMs = now + timerLeftMs;
  timerRunning = true;
  ++revision;
}
inline void resetTimer() {
  timerMode = TimerMode::Idle;
  timerRunning = false;
  timerTotal = timerLeftMs = 0;
  timerRound = 0;
  if (ringKind == TIMER || ringKind == FOCUS_DONE || ringKind == REST_DONE) stopRing();
  ++revision;
}
// +5 minutes: extends a running countdown, or starts one.
inline void addMinutes(int minutes, uint32_t now) {
  if (timerMode != TimerMode::Countdown) { startCountdown(minutes * 60UL, now); return; }
  timerTotal += minutes * 60UL;
  if (timerRunning) timerEndMs += minutes * 60000UL;
  else timerLeftMs += minutes * 60000UL;
  ++revision;
}
inline TimerState timer(uint32_t now) {
  TimerState state;
  state.mode = timerMode;
  state.running = timerRunning;
  state.total = timerTotal;
  const uint32_t left = timerRunning ? (int32_t(timerEndMs - now) > 0 ? timerEndMs - now : 0) : timerLeftMs;
  state.remaining = (left + 999) / 1000;
  state.round = timerRound;
  return state;
}
// Left / top button on the ring screen: snooze, +5 min, or stop the pomodoro.
inline void secondary(time_t utc, uint32_t now) {
  if (ringKind == ALARM && ringIndex >= 0) {
    snoozeIndex = ringIndex;
    snoozeUntil = utc + current.list[ringIndex].snooze * 60;
    stopRing();
  } else if (ringKind == TIMER) {
    stopRing();
    startCountdown(300, now);
  } else if (ringKind == FOCUS_DONE || ringKind == REST_DONE) {
    resetTimer();
  } else {
    stopRing();
  }
}
inline void test(int tone, int volume) {
  if (radio::active() && !ringRadio && !ringCard) radio::stop();
  if (ringKind != NONE) return;
  player::play(constrain(tone, 0, TONES - 1), true, constrain(volume, 0, 100), 0, 3500);
  chimeUntil = millis() + 3500;  // the rear LED pulses too, so a test is visible without a speaker
}
// Calendar reminder: the ring screen with the gentle tone; any tap dismisses it. An alarm
// that is already ringing wins.
inline void ringEvent(const char *label, uint32_t now) {
  if (ringKind == ALARM) return;
  strlcpy(eventLabel, label, sizeof(eventLabel));
  startRing(EVENT, -1, now);
}
// Air quality warning: one chime and a red LED pulse for 8 s (no ring screen).
inline void airAlert(uint32_t now, bool sound) {
  if (sound && ringKind == NONE && !radio::active())  // never talk over the radio
    player::play(1, false, max(20, current.volume * 2 / 3));
  alertUntil = now + 8000;
}
inline void ringNow(int index, uint32_t now) {
  if (index >= 0 && index < current.count) startRing(ALARM, index, now);
}

// ---- Sunrise -------------------------------------------------------------------------
inline float sunrise() { return ringKind == NONE ? sunriseLevel : -1; }
inline void updateSunrise(time_t utc, int fallbackZone) {
  float level = -1;
  for (int i = 0; i < current.count; ++i) {
    const Alarm &a = current.list[i];
    if (!a.enabled || !a.sunrise) continue;
    const time_t at = nextRing(a, zoneOf(a, fallbackZone), utc);
    const long left = at ? long(at - utc) : -1;
    const long span = a.sunrise * 60L;
    if (left > 0 && left <= span) level = max(level, 1.0f - float(left) / span);
  }
  sunriseLevel = level;
}

inline void begin() {
  load();
  player::begin();
}
// Once per loop. `quiet` is true inside the screen's scheduled-off window (no chimes).
// Returns true when the screen should redraw.
inline bool tick(time_t utc, uint32_t now, int fallbackZone, bool quiet) {
  const uint32_t before = revision;
  if (timerRunning && int32_t(timerEndMs - now) <= 0) {
    timerRunning = false;
    timerLeftMs = 0;
    const TimerMode finished = timerMode;
    if (finished == TimerMode::Focus) {
      startRest(now);
      startRing(FOCUS_DONE, -1, now);
    } else if (finished == TimerMode::Rest) {
      startFocus(now);
      startRing(REST_DONE, -1, now);
    } else {
      timerMode = TimerMode::Idle;
      startRing(TIMER, -1, now);
    }
  }
  if (ringKind == ALARM && ringCard) {
    const radio::Status s = radio::status();
    if (s.file && s.state == radio::State::Playing) {
      cardPlayed = true;
      radioDeadline = 0;
      const float ramp = .25f + .75f * min(1.0f, float(now - ringStarted) / 30000.0f);
      radio::setVolume(int(current.volume * ramp + .5f), false);
    } else if (cardPlayed && s.state == radio::State::Stopped && ringIndex >= 0 && ringIndex < current.count &&
               current.list[ringIndex].file[0]) {
      cardPlayed = false;  // the file ended: from the top while the alarm rings
      radioDeadline = now + 10000;
      startCardFile(current.list[ringIndex].file);
    } else if (s.state == radio::State::Error || !s.file ||
               (radioDeadline && int32_t(now - radioDeadline) >= 0)) {
      logOut.println("ALARM_FILE_FALLBACK");
      radioFallback();
    }
  }
  if (ringKind == ALARM && ringRadio) {
    const radio::Status s = radio::status();
    if (s.state == radio::State::Error || s.state == radio::State::Stopped ||
        (radioDeadline && int32_t(now - radioDeadline) >= 0 && s.state != radio::State::Playing)) {
      logOut.println("ALARM_RADIO_FALLBACK");
      radioFallback();
    } else {
      if (s.state == radio::State::Playing) radioDeadline = 0;
      // Same 30 s swell as the built-in tones, from a quarter of the alarm volume.
      const float ramp = .25f + .75f * min(1.0f, float(now - ringStarted) / 30000.0f);
      radio::setVolume(int(current.volume * ramp + .5f), false);
    }
  }
  if (ringKind != NONE) {
    const uint32_t limit = ringKind == ALARM ? current.ringMinutes * 60000UL
                         : ringKind == TIMER || ringKind == EVENT ? 60000UL : 15000UL;
    if (uint32_t(now - ringStarted) >= limit) stopRing();
  }
  if (utc > 1577836800) {
    const time_t minute = utc / 60;
    if (minute != lastMinute) {
      lastMinute = minute;
      for (int i = 0; i < current.count; ++i) {
        Alarm &a = current.list[i];
        if (!a.enabled) continue;
        const time_t local = utc + offsetAt(utc, zoneOf(a, fallbackZone)) * 60;
        const int minuteOfDay = int(local % 86400 / 60);
        if (minuteOfDay != a.hour * 60 + a.minute) continue;
        if (a.days && !(a.days & (1 << weekday(local)))) continue;
        if (!a.days) {
          a.enabled = false;  // one-shot alarms switch themselves off
          persist(current);
        }
        if (snoozeIndex == i) { snoozeIndex = -1; snoozeUntil = 0; }
        startRing(ALARM, i, now);
      }
      chimePending = current.chime && ringKind == NONE && !quiet;
    }
    if (snoozeIndex >= 0 && snoozeUntil && utc >= snoozeUntil) {
      const int index = snoozeIndex;
      snoozeIndex = -1;
      snoozeUntil = 0;
      if (index < current.count) startRing(ALARM, index, now);
    }
    static time_t sunriseAt = 0;
    if (utc != sunriseAt) {
      sunriseAt = utc;
      updateSunrise(utc, fallbackZone);
    }
  }
  return revision != before;
}

// Market open/close chime, called by the main loop only when tick() flagged a new minute
// (copying the tracker config every loop would be wasteful). Holidays are not known.
inline bool needsChime() { return chimePending; }
inline void chime(time_t utc, uint32_t now, const tracker::Config &markets) {
  chimePending = false;
  static int marketZones[stocks::MARKET_COUNT];
  static bool resolved = false;
  if (!resolved) {
    for (int m = 0; m < stocks::MARKET_COUNT; ++m) marketZones[m] = zoneIndex(stocks::markets[m].zone);
    resolved = true;
  }
  for (int m = 0; m < stocks::MARKET_COUNT; ++m) {
    if (!markets.markets[m].enabled || !markets.markets[m].count || marketZones[m] < 0) continue;
    const time_t local = utc + offsetAt(utc, marketZones[m]) * 60;
    const int day = weekday(local), minuteOfDay = int(local % 86400 / 60);
    if (day == 0 || day == 6) continue;
    const bool open = minuteOfDay == stocks::markets[m].open;
    if (!open && minuteOfDay != stocks::markets[m].close) continue;
    if (radio::active()) return;  // never talk over the radio
    player::play(open ? SEQ_OPEN : SEQ_CLOSE, false, max(20, current.volume * 2 / 3));
    chimeUntil = now + 2500;
    return;
  }
}

// ---- Web state -----------------------------------------------------------------------
inline void writeState(JsonObject out, time_t utc, uint32_t now, int fallbackZone) {
  out["ringing"] = ringKind == ALARM ? "alarm" : ringKind == TIMER ? "timer"
                 : ringKind == FOCUS_DONE ? "focusDone" : ringKind == REST_DONE ? "restDone"
                 : ringKind == EVENT ? "event" : "";
  out["ringIndex"] = ringIndex;
  out["snoozeIndex"] = snoozeIndex;
  out["snoozeUntil"] = snoozeIndex >= 0 ? snoozeUntil : 0;
  time_t at;
  int index;
  if (next(utc, fallbackZone, at, index)) {
    out["nextAt"] = at;
    out["nextIndex"] = index;
  }
  out["now"] = utc;
  out["sunrise"] = sunriseLevel;
  const TimerState state = timer(now);
  JsonObject t = out.createNestedObject("timer");
  t["mode"] = timerModes[int(state.mode)];
  t["running"] = state.running;
  t["remaining"] = state.remaining;
  t["total"] = state.total;
  t["round"] = state.round;
  JsonObject speaker = out.createNestedObject("speaker");
  speaker["pin"] = SPEAKER_PIN;
  speaker["playing"] = player::playing();
  speaker["notes"] = player::notesPlayed;
  speaker["hz"] = player::lastNoteHz;
  speaker["duty"] = player::lastDutyValue;
}
}  // namespace alarms
