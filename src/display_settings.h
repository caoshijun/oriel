#pragma once
#include "serial_log.h"
#include <nvs.h>
#include "theme.h"
#include "network_policy.h"
#include "carousel.h"
#include "footer_config.h"
#include "i18n.h"
#include "modules.h"
#include "menu_grid.h"
// Switches items off until the menu has room: the web radio first, then from the end.
inline void fitMenu(uint16_t &mask) {
  if (menuCount(mask) > MENU_LIMIT) mask &= ~(1u << modules::RADIO_BIT);
  for (int i = MENU_ITEM_COUNT - 1; i >= 0 && menuCount(mask) > MENU_LIMIT; --i) {
    const int page = menuItems[i];
    const int bit = page == menuTimerPage ? modules::TIMER_BIT : page == menuQuickPage ? modules::QUICK_BIT
                  : page == modules::SDCARD_PAGE ? modules::SD_BIT : modules::index(page);
    const uint16_t next = mask & ~(1u << bit);
    if (next & modules::ALL) mask = next;
  }
}
#include "clock_effects.h"
#include "system_controls.h"
#include "timezone_data.h"
#include <ArduinoJson.h>
#include "single_screen.h"
#include <Preferences.h>
#include <esp_mac.h>
inline String defaultHostname(){uint8_t mac[6]={};esp_read_mac(mac,ESP_MAC_WIFI_STA);char name[16];snprintf(name,sizeof(name),"oriel-%02x%02x%02x",mac[3],mac[4],mac[5]);return String(name);}
constexpr int MAX_CLOCK_ZONES = 12;
#include "page_transition.h"
// Big digits of the alarm module (next alarm, timer, ring screen): the clock's font,
// animation and first clock colour, or their own.
struct AlarmDigits {
  bool follow = true, regular = false;
  clockfx::Settings animation;
  uint32_t color = 0xffffff;
};
struct DisplaySettings {
  pageTransition::Settings transition;
  String hostname=defaultHostname(), staticIp="", subnet="255.255.255.0", gateway="", dns1="", dns2="";
  bool dhcp=true;
  char language[16] = "en";
  bool rotated = false;
  uint16_t angle = 0;
  bool singleScreen = false;
  singleView::Settings single;
  carousel::Settings carousel;
  AlarmDigits alarmDigits;
  bool clockShowSeconds = true;
  // Set the clock and the weather city from the public IP address (a new or reset device,
  // until it is done or the user changes them).
  bool autoLocate = false;
  // Clocks per clock page, per orientation; 0 = automatic (3 landscape, 4 portrait).
  uint8_t clocksLandscape = 0, clocksPortrait = 0;
  bool clock12 = false;       // 12-hour clock with AM / PM
  uint16_t ntpMinutes = 60;   // SNTP re-sync interval
  bool clockRegular = false, weatherRegular = true, bitcoinRegular = true;
  themes::Settings theme;
  footerConfig::Settings footer;
  uint16_t enabledModules=modules::MENU_ITEMS & ~(1u << 4);  // MFA off; 11 menu items
  uint8_t count = 3;
  int selected[MAX_CLOCK_ZONES] = {};
  uint32_t colors[MAX_CLOCK_ZONES] = {};
  clockfx::Settings animation;
  controls::Settings system;
  uint16_t clockSeconds = 8, stockSeconds = 8, weatherSeconds = 8, btcSeconds = 8;
};
#include "factory_display.h"
// {"follow":false,"font":"regular","color":"#ffffff","effects":[...],"durations":[...],"separator":"blink"}
inline bool readAlarmDigits(JsonVariantConst value, AlarmDigits &out) {
  if (!value.is<JsonObjectConst>() || !value["follow"].is<bool>()) return false;
  AlarmDigits next;
  next.follow = value["follow"].as<bool>();
  const char *font = value["font"] | "digital";
  if (strcmp(font, "digital") && strcmp(font, "regular")) return false;
  next.regular = !strcmp(font, "regular");
  if (!clockfx::parseColor(value["color"] | "#ffffff", next.color)) return false;
  for (int i = 0; i < 3; ++i) {
    const int effect = clockfx::index(value["effects"][i] | "none");
    if (effect < 0) return false;
    next.animation.effects[i] = effect;
    next.animation.durations[i] = value["durations"][i] | 320;
  }
  const int separator = clockfx::separatorIndex(value["separator"] | "steady");
  if (separator < 0) return false;
  next.animation.separator = separator;
  if (!clockfx::valid(next.animation)) return false;
  out = next;
  return true;
}
inline void writeAlarmDigits(JsonObject object, const AlarmDigits &a) {
  object["follow"] = a.follow;
  object["font"] = a.regular ? "regular" : "digital";
  char color[8];
  snprintf(color, sizeof(color), "#%06lx", (unsigned long)a.color);
  object["color"] = color;
  JsonArray effects = object.createNestedArray("effects"), durations = object.createNestedArray("durations");
  for (int i = 0; i < 3; ++i) { effects.add(clockfx::names[a.animation.effects[i]]); durations.add(a.animation.durations[i]); }
  object["separator"] = clockfx::separators[a.animation.separator];
}
// {"enabled":true,"pages":[{"page":0,"group":0,"seconds":10},...]}. Settings saved before
// pages could be chosen ({"seconds":{"clock":10,"weather":10,"bitcoin":10,"stocks":10}}) become the default pages
// with those times.
inline bool readCarousel(JsonVariantConst value, carousel::Settings &settings) {
  if (!value.is<JsonObjectConst>() || !value["enabled"].is<bool>()) return false;
  carousel::Settings next;
  next.enabled = value["enabled"].as<bool>();
  if (value["pages"].is<JsonArrayConst>()) {
    JsonArrayConst pages = value["pages"];
    if (pages.size() > carousel::MAX_PAGES) return false;
    next.count = 0;
    for (JsonObjectConst entry : pages) {
      if (!entry["page"].is<int>() || !entry["group"].is<int>() || !entry["seconds"].is<int>()) return false;
      const int page = entry["page"], group = entry["group"], seconds = entry["seconds"];
      if (!carousel::playable(page) || group < 0 || group >= 16 ||
          seconds < carousel::MIN_SECONDS || seconds > carousel::MAX_SECONDS || !next.add(page, group, seconds)) return false;
    }
  } else if (value["seconds"].is<JsonObjectConst>()) {
    auto seconds = [&](const char *key) {
      return constrain(int(value["seconds"][key] | carousel::DEFAULT_SECONDS), carousel::MIN_SECONDS, carousel::MAX_SECONDS);
    };
    next.defaults(seconds("clock"), seconds("weather"), seconds("bitcoin"), seconds("stocks"));
  } else return false;
  if (!carousel::valid(next)) return false;
  settings = next;
  return true;
}
inline void writeCarousel(JsonObject object, const carousel::Settings &settings) {
  object["enabled"] = settings.enabled;
  JsonArray pages = object.createNestedArray("pages");
  for (int i = 0; i < settings.count; ++i) {
    JsonObject entry = pages.createNestedObject();
    entry["page"] = settings.pages[i].page;
    entry["group"] = settings.pages[i].group;
    entry["seconds"] = settings.pages[i].seconds;
  }
}
// The display settings as JSON in NVS "cyd". Up to v3.2 a string "ui2"; an NVS string must
// fit one 4 KB page (at most 4000 bytes), which many clocks and single-screen cells can pass:
// every save then failed. Now a blob "ui3" (blobs span pages); "ui2" is still read when there
// is no "ui3" and is removed once "ui3" has been written.
namespace uiStore {
inline bool exists(Preferences &p) { return p.isKey("ui3") || p.isKey("ui2"); }
inline String read(Preferences &p) {
  if (!p.isKey("ui3")) return p.getString("ui2", "");
  const size_t n = p.getBytesLength("ui3");
  String raw;
  if (!n || !raw.reserve(n)) return raw;
  char *block = static_cast<char *>(malloc(n + 1));
  if (!block) return raw;
  p.getBytes("ui3", block, n);
  block[n] = 0;
  raw = block;
  free(block);
  return raw;
}
inline bool write(Preferences &p, const String &raw) {
  const bool ok = p.putBytes("ui3", raw.c_str(), raw.length()) == raw.length();
  if (ok) {
    if (p.isKey("ui2")) p.remove("ui2");
  } else {
    nvs_stats_t stats = {};
    nvs_get_stats(nullptr, &stats);
    logOut.printf("DISPLAY_SAVE_FAILED bytes=%u free_entries=%u used_entries=%u total_entries=%u\n", unsigned(raw.length()),
                  unsigned(stats.free_entries), unsigned(stats.used_entries), unsigned(stats.total_entries));
  }
  return ok;
}
}  // namespace uiStore
inline DisplaySettings loadDisplaySettings() {
  Preferences p;
  p.begin("cyd", false);
  DisplaySettings s;
  applyFactoryDisplay(s);
  for(int i=0;i<MAX_CLOCK_ZONES;++i)s.colors[i]=clockfx::defaultColor(i);
  // Before v1.x the three zones were saved as indexes z0..z2.
  if (p.isKey("z0")) {
    const char *defaults[] = {"America/Vancouver", "Asia/Beijing", "America/New_York"};
    s.count = 3;
    for (int i = 0; i < 3; i++) {
      int old = p.getInt((String("z") + i).c_str(), -1);
      s.selected[i] = zoneIndex(
          old >= 0 && old < legacyZoneCount ? legacyZoneIds[old] : defaults[i]);
      if (s.selected[i] < 0)
        s.selected[i] = 0;
    }
    s.autoLocate = false;
  }
  if(p.isKey("en"))strlcpy(s.language,p.getBool("en",true)?"en":"zh",sizeof(s.language));
  String raw = uiStore::read(p);
  p.end();
  if (raw.isEmpty())
    return s;
  DynamicJsonDocument doc(10240);
  if (deserializeJson(doc, raw))
    return s;
  pageTransition::read(doc["transition"],s.transition);
  s.hostname=doc["hostname"]|defaultHostname();if(!networkPolicy::validHostname(s.hostname.c_str())||s.hostname=="Oriel")s.hostname=defaultHostname();s.dhcp=doc["dhcp"]|true;s.staticIp=doc["staticIp"]|"";s.subnet=doc["subnet"]|"255.255.255.0";s.gateway=doc["gateway"]|"";s.dns1=doc["dns1"]|"";s.dns2=doc["dns2"]|"";
  const char *language = doc["language"] | "en";
  if (i18n::index(language) >= 0)
    strlcpy(s.language, language, sizeof(s.language));
  int mask=doc["enabledModules"]|int(s.enabledModules);if((mask&modules::ALL)&&!(mask&~int(modules::MENU_ITEMS)))s.enabledModules=mask;
  // Masks saved before the alarm module existed (v1.6) gain it switched on.
  if(!(doc["modules6"]|false))s.enabledModules|=1u<<5;
  // Masks saved before v1.8 gain the calendar, air quality and calculator switched on.
  if(!(doc["modules10"]|false))s.enabledModules|=(1u<<7)|(1u<<8)|(1u<<9);
  // Timer and quick-control cells were always in the menu before they got switches. The web
  // radio is not added to older masks: it would not fit the menu next to everything else.
  if(!(doc["modules12"]|false))s.enabledModules|=modules::MENU_ONLY;
  fitMenu(s.enabledModules);
  // v2.3: the SD card app joins the menu when there is a free cell (nothing is switched off for it).
  if(!(doc["modules13"]|false)&&menuCount(s.enabledModules)<MENU_LIMIT)s.enabledModules|=1u<<modules::SD_BIT;
  footerConfig::read(doc["footer"],s.footer);
  themes::read(doc["theme"].as<JsonObjectConst>(),s.theme);
  s.singleScreen = doc["singleScreen"] | false;
  if (doc.containsKey("single")) singleView::read(doc["single"],s.single);
  if (doc.containsKey("alarmDigits")) readAlarmDigits(doc["alarmDigits"],s.alarmDigits);
  if (doc.containsKey("carousel") && readCarousel(doc["carousel"],s.carousel) && !(doc["calendarViews21"] | false)) {
    // Before v2.1 group 0 was month and group 1 was today.
    for (int i=0; i<s.carousel.count; ++i) {
      auto &entry=s.carousel.pages[i];
      if (entry.page==10 && entry.group<2) entry.group=1-entry.group;
    }
  }
  if (s.singleScreen) s.carousel.enabled = false;
  s.clockRegular = doc["fonts"]["clock"] | false;
  s.weatherRegular = doc["fonts"]["weather"] | true;
  s.bitcoinRegular = doc["fonts"]["bitcoin"] | true;
  s.rotated = doc["rotated"] | false;
  if((doc["layoutVersion"]|0)<2)s.rotated=!s.rotated;
  const int angle = doc["angle"] | (s.rotated ? 180 : 0);
  s.angle = angle >= 0 && angle < 360 && angle % 90 == 0 ? angle : 0;
  s.rotated = s.angle == 180;

  s.clockShowSeconds = doc["clockShowSeconds"] | true;
  s.autoLocate = doc["autoLocate"] | false;  // saved settings from before v3.1.1: never
  {const int l = doc["clocksPerPage"]["landscape"] | 0, q = doc["clocksPerPage"]["portrait"] | 0;
   s.clocksLandscape = l >= 0 && l <= 4 ? l : 0; s.clocksPortrait = q >= 0 && q <= 6 ? q : 0;}
  s.clock12 = doc["clock12"] | false;
  {const int minutes = doc["ntpMinutes"] | 60; s.ntpMinutes = minutes >= 15 && minutes <= 1440 ? minutes : 60;}
  s.clockSeconds = constrain(doc["clockSeconds"] | 8, 3, 120);
  s.stockSeconds = constrain(doc["stockSeconds"] | 8, 3, 120);
  s.weatherSeconds = constrain(doc["weatherSeconds"] | 8, 3, 120);
  s.btcSeconds = constrain(doc["btcSeconds"] | 8, 3, 120);
  JsonArray a = doc["zones"].as<JsonArray>();
  if (a.size() && a.size() <= MAX_CLOCK_ZONES) {
    DisplaySettings next = s;
    next.count = 0;
    bool valid = true;
    for (const char *id : a) {
      int index = id ? zoneIndex(id) : -1;
      if (index < 0) {
        valid = false;
        break;
      }
      next.selected[next.count++] = index;
    }
    if (valid)
      s = next;
  }
  JsonArray styles=doc["styles"].as<JsonArray>();
  for(int i=0;i<s.count;++i)
    for(JsonObject style:styles)
      if(!strcmp(style["id"]|"",zones[s.selected[i]].id)){
        uint32_t color;
        if(clockfx::parseColor(style["color"]|"",color))s.colors[i]=color;
        // Migrate the first clock's effect to the new shared controls.
        if(i==0){int effect=clockfx::index(style["effect"]|"none");
          if(effect>=0)for(auto &part:s.animation.effects)part=effect;
        }
      }
  JsonObject animation=doc["animation"];
  if(!animation.isNull()){
    clockfx::Settings next=s.animation;
    for(int i=0;i<3;++i){
      int effect=clockfx::index(animation["effects"][i]|"none");
      next.effects[i]=effect<0?0:effect;next.durations[i]=animation["durations"][i]|320;
    }
    int separator=clockfx::separatorIndex(animation["separator"]|"steady");
    next.separator=separator<0?0:separator;
    if(clockfx::valid(next))s.animation=next;
  }
  JsonObject system=doc["system"];
  if(!system.isNull()){
    controls::Settings next;
    next.brightness=system["brightness"]|78;next.automatic=system["automatic"]|false;
    next.autoMin=system["autoMin"]|8;next.autoMax=system["autoMax"]|100;
    next.darkRaw=system["darkRaw"]|3500;next.brightRaw=system["brightRaw"]|400;
    next.idleSeconds=system["idleSeconds"]|0;
    next.schedule=system["schedule"]|false;next.onMinute=system["onMinute"]|420;
    next.offMinute=system["offMinute"]|1380;next.ledEnabled=system["ledEnabled"]|false;
    int mode=controls::ledIndex(system["ledMode"]|"aurora");next.ledMode=mode<0?2:mode;
    next.ledBrightness=system["ledBrightness"]|15;next.ledFollowScreen=system["ledFollowScreen"]|true;
    uint32_t color;if(clockfx::parseColor(system["ledColor"]|"#33ccff",color))next.ledColor=color;
    next.ledScale=system["ledScale"]|false;
    const int idle=controls::nameIndex(controls::idleActions,2,system["idleAction"]|"saver");next.idleAction=idle<0?0:idle;
    next.saverLevel=system["saverLevel"]|15;next.saverOffMinutes=system["saverOffMinutes"]|0;
    next.nightClock=system["nightClock"]|false;next.nightLevel=system["nightLevel"]|5;
    const int burn=controls::nameIndex(controls::antiBurnModes,3,system["antiBurn"]|"auto");next.antiBurn=burn<0?0:burn;
    next.antiBurnMinute=system["antiBurnMinute"]|180;
    if(controls::valid(next))s.system=next;
  }
  return s;
}
inline void writeNumberFonts(JsonObject fonts, const DisplaySettings &s) {
  fonts["clock"] = s.clockRegular;
  fonts["weather"] = s.weatherRegular;
  fonts["bitcoin"] = s.bitcoinRegular;
}
// The screensaver, night clock, LED scaling and anti burn-in fields (settings file and
// /api/settings alike).
inline void writeScreenExtras(JsonObject system, const controls::Settings &c) {
  system["ledScale"]=c.ledScale;system["idleAction"]=controls::idleActions[c.idleAction];
  system["saverLevel"]=c.saverLevel;system["saverOffMinutes"]=c.saverOffMinutes;
  system["nightClock"]=c.nightClock;system["nightLevel"]=c.nightLevel;
  system["antiBurn"]=controls::antiBurnModes[c.antiBurn];system["antiBurnMinute"]=c.antiBurnMinute;
}
inline void writeDisplaySettings(JsonObject doc,const DisplaySettings &s) {
  pageTransition::write(doc.createNestedObject("transition"),s.transition);
  doc["hostname"]=s.hostname;doc["dhcp"]=s.dhcp;doc["staticIp"]=s.staticIp;doc["subnet"]=s.subnet;doc["gateway"]=s.gateway;doc["dns1"]=s.dns1;doc["dns2"]=s.dns2;
  doc["layoutVersion"]=2;
  doc["calendarViews21"]=true;
  doc["enabledModules"]=s.enabledModules;
  doc["modules6"]=true;
  doc["modules10"]=true;
  doc["modules12"]=true;
  doc["modules13"]=true;
  doc["language"] = s.language;
  footerConfig::write(doc.createNestedObject("footer"),s.footer);
  themes::write(doc.createNestedObject("theme"),s.theme);
  doc["singleScreen"] = s.singleScreen;
  singleView::write(doc.createNestedArray("single"),s.single);
  writeAlarmDigits(doc.createNestedObject("alarmDigits"),s.alarmDigits);
  writeCarousel(doc.createNestedObject("carousel"),s.carousel);
  writeNumberFonts(doc.createNestedObject("fonts"), s);
  doc["rotated"] = s.rotated;
  doc["angle"] = s.angle;
  doc["clockSeconds"] = s.clockSeconds;
  doc["clockShowSeconds"] = s.clockShowSeconds;
  doc["autoLocate"] = s.autoLocate;
  {JsonObject perPage = doc.createNestedObject("clocksPerPage");
   perPage["landscape"] = s.clocksLandscape; perPage["portrait"] = s.clocksPortrait;}
  doc["clock12"] = s.clock12;
  doc["ntpMinutes"] = s.ntpMinutes;
  doc["stockSeconds"] = s.stockSeconds;
  doc["weatherSeconds"] = s.weatherSeconds;
  doc["btcSeconds"] = s.btcSeconds;
  JsonArray a = doc.createNestedArray("zones");
  for (int i = 0; i < s.count; i++)
    a.add(zones[s.selected[i]].id);
  JsonArray styles=doc.createNestedArray("styles");
  for(int i=0;i<s.count;++i){
    JsonObject style=styles.createNestedObject();
    style["id"]=zones[s.selected[i]].id;
    char color[8];snprintf(color,sizeof(color),"#%06lx",(unsigned long)s.colors[i]);
    style["color"]=color;
  }
  JsonObject animation=doc.createNestedObject("animation");
  JsonArray effects=animation.createNestedArray("effects"),durations=animation.createNestedArray("durations");
  for(int i=0;i<3;++i){effects.add(clockfx::names[s.animation.effects[i]]);durations.add(s.animation.durations[i]);}
  animation["separator"]=clockfx::separators[s.animation.separator];
  JsonObject system=doc.createNestedObject("system");const auto &c=s.system;
  system["idleSeconds"]=c.idleSeconds;system["brightness"]=c.brightness;system["automatic"]=c.automatic;
  system["autoMin"]=c.autoMin;system["autoMax"]=c.autoMax;system["darkRaw"]=c.darkRaw;system["brightRaw"]=c.brightRaw;
  system["schedule"]=c.schedule;system["onMinute"]=c.onMinute;system["offMinute"]=c.offMinute;
  system["ledEnabled"]=c.ledEnabled;system["ledMode"]=controls::ledModes[c.ledMode];
  system["ledBrightness"]=c.ledBrightness;system["ledFollowScreen"]=c.ledFollowScreen;
  writeScreenExtras(system,c);
  char ledColor[8];snprintf(ledColor,sizeof(ledColor),"#%06lx",(unsigned long)c.ledColor);system["ledColor"]=ledColor;
}
inline bool persistDisplaySettings(const DisplaySettings &s) {
  DynamicJsonDocument doc(10240);
  writeDisplaySettings(doc.to<JsonObject>(),s);
  if (doc.overflowed()) return false;
  String raw;
  serializeJson(doc, raw);
  Preferences p;
  if (!p.begin("cyd", false))
    return false;
  bool ok = uiStore::write(p, raw);
  if (ok)
    p.putBool("en", !strcmp(s.language, "en"));
  p.end();
  return ok;
}
