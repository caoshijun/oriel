#pragma once
#include <SD.h>
#include <LittleFS.h>
#include <Preferences.h>
#include <sys/stat.h>

namespace backup {
constexpr size_t maxBytes=24576;
// An imported configuration waits for the next start in the internal file system: in NVS
// (20 KB, mostly taken by the settings themselves) a 10-16 KB backup did not fit
// (nvs_set_str NOT_ENOUGH_SPACE).
constexpr const char *PENDING="/pending-config.json";
inline bool stagePending(const String &raw) {
  if (!LittleFS.begin(true)) return false;
  File file=LittleFS.open(PENDING,"w");
  if (!file) return false;
  const bool ok=file.print(raw)==raw.length();
  file.close();
  if (!ok) LittleFS.remove(PENDING);
  return ok;
}
// The staged configuration, or empty; also takes the old NVS copy (and frees its space).
inline String takePending(Preferences &prefs) {
  String raw;
  if (prefs.isKey("pendingConfig")) {
    raw=prefs.getString("pendingConfig");
    prefs.remove("pendingConfig");
  }
  if (raw.isEmpty() && LittleFS.begin(true)) {
    struct stat info;  // LittleFS.open() of a missing file logs an error
    if (stat("/littlefs/pending-config.json",&info)==0) {
      File file=LittleFS.open(PENDING,"r");
      if (file && file.size()<=maxBytes) raw=file.readString();
      if (file) file.close();
      LittleFS.remove(PENDING);
    }
  }
  return raw;
}
inline String readFile(const char *path) {
  File file=SD.open(path);
  if (!file || file.isDirectory() || file.size()>maxBytes) return {};
  String contents;
  if (!contents.reserve(file.size())) return {};
  while (file.available()) contents+=(char)file.read();
  return contents;
}
inline String exportConfig(const DisplaySettings &display) {
  DynamicJsonDocument doc(maxBytes);
  doc["format"]="oriel-config";
  doc["schema"]=1;
  writeDisplaySettings(doc.createNestedObject("display"),display);
  // ArduinoJson may retain pointers to const character arrays. Keep snapshots
  // alive until serialization has finished, rather than passing temporaries.
  const auto trackerConfig=tracker::config();
  const auto alarmSettings=alarms::settings();
  tracker::serializeConfig(doc.createNestedObject("tracker"),trackerConfig);
  alarms::writeSettings(doc.createNestedObject("alarms"),alarmSettings);
  String result;
  if (!doc.overflowed()) serializeJson(doc,result);
  return result;
}
inline bool valid(JsonObjectConst doc) {
  if (strcmp(doc["format"]|"","oriel-config") || (doc["schema"]|0)!=1) return false;
  if (!doc["display"].is<JsonObjectConst>() && !doc["tracker"].is<JsonObjectConst>()) return false;
  if (doc.containsKey("alarms")) {
    alarms::Settings parsed;
    String error;
    if (!doc["alarms"].is<JsonObjectConst>() || measureJson(doc["alarms"])>4000 ||
        !alarms::parse(doc["alarms"].as<JsonObjectConst>(),parsed,error)) return false;
  }
  for (const char *key : {"display","tracker"})
    if (doc.containsKey(key) && (!doc[key].is<JsonObjectConst>() || measureJson(doc[key])>6000))
      return false;
  if (doc.containsKey("tracker")) {
    tracker::Config config;
    bool migrated;
    if (!tracker::parseConfig(doc["tracker"],config,migrated) || migrated) return false;
  }
  if (doc.containsKey("display")) {
    const auto display=doc["display"].as<JsonObjectConst>();
    const auto zones=display["zones"].as<JsonArrayConst>();
    if ((display["layoutVersion"]|0)!=2 || zones.size()<1 || zones.size()>MAX_CLOCK_ZONES ||
        i18n::index(display["language"]|"")<0) return false;
    for (const char *zone:zones) if (!zone || zoneIndex(zone)<0) return false;
    pageTransition::Settings transition;if(display.containsKey("transition")&&!pageTransition::read(display["transition"],transition))return false;
    themes::Settings theme;
    footerConfig::Settings footer;
    carousel::Settings carousel;
    if (display.containsKey("carousel") &&
        (!readCarousel(display["carousel"],carousel) ||
         (carousel.enabled && (display["singleScreen"]|false)))) return false;
    if (display.containsKey("theme") && !themes::read(display["theme"],theme)) return false;
    if (display.containsKey("footer") && !footerConfig::read(display["footer"],footer)) return false;
    singleView::Settings single;
    AlarmDigits alarmDigits;
    if (display.containsKey("single") && !singleView::read(display["single"],single)) return false;
    if (display.containsKey("alarmDigits") && !readAlarmDigits(display["alarmDigits"],alarmDigits)) return false;
  }
  return true;
}
// Keep the staged file until both writes succeed, so interrupted imports retry on boot.
inline bool apply(Preferences &store,JsonObjectConst doc) {
  if (!valid(doc)) return false;
  if (doc.containsKey("tracker")) {
    Preferences tracker;
    if (!tracker.begin("tracker",false)) return false;
    String raw;
    serializeJson(doc["tracker"],raw);
    if (tracker.putString("config",raw)!=raw.length()) return false;
  }
  if (doc.containsKey("alarms")) {
    Preferences alarmStore;
    if (!alarmStore.begin("alarms",false)) return false;
    String raw;
    serializeJson(doc["alarms"],raw);
    const bool ok=alarmStore.putString("cfg",raw)==raw.length();
    alarmStore.end();
    if (!ok) return false;
  }
  if (doc.containsKey("display")) {
    String raw;
    serializeJson(doc["display"],raw);
    if (!uiStore::write(store,raw)) return false;
  }
  return true;
}
}
