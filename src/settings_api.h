#pragma once
#include "display_settings.h"
#include "tracker.h"
#include "web_assets.h"
#include <WebServer.h>

inline bool controlOriginAllowed(const String &origin, const String &host) {
  return origin.isEmpty() || origin == String("http://") + host || origin == "https://caoshijun.github.io";
}

inline bool integerField(JsonVariantConst value, int low, int high,
                         int &result) {
  if (!value.is<int>())
    return false;
  result = value.as<int>();
  return result >= low && result <= high;
}
inline bool jsonRequest(WebServer &web, DynamicJsonDocument &doc, size_t limit = 4096) {
  if(!web.header("Content-Type").startsWith("application/json")){web.send(415,"application/json","{\"error\":\"JSON required\"}");return false;}
  String origin=web.header("Origin");if(!controlOriginAllowed(origin, web.hostHeader())){web.send(403,"application/json","{\"error\":\"Origin rejected\"}");return false;}
  String raw = web.arg("plain");
  if (raw.length() > limit || deserializeJson(doc, raw) ||
      !doc.is<JsonObject>()) {
    web.send(400, "application/json", "{\"error\":\"Invalid JSON request\"}");
    return false;
  }
  return true;
}
inline void apiError(WebServer &web, int code, const String &message) {
  DynamicJsonDocument d(512);
  d["error"] = message;
  String result;
  serializeJson(d, result);
  web.send(code, "application/json; charset=utf-8", result);
}
// The settings page is ~150 KB; sending it again on each visit holds the loop (and the clock)
// for seconds. The browser keeps a copy and asks with If-None-Match; an unchanged asset is
// answered with an empty 304. The tag changes with each build and with the asset's size.
inline String assetTag(const WebAsset &asset) {
  static uint32_t build = 0;
  if (!build) {
    const char *stamp = __DATE__ " " __TIME__;
    build = 2166136261u;
    for (const char *p = stamp; *p; ++p) build = (build ^ uint8_t(*p)) * 16777619u;
  }
  char tag[32];
  snprintf(tag, sizeof(tag), "\"%08lx-%x\"", (unsigned long)build, unsigned(asset.length));
  return tag;
}
inline void staticAssets(WebServer &web) {
  for (const auto &asset : webAssets) {
    const WebAsset *selected = &asset;
    web.on(asset.path, HTTP_GET, [&web, selected]() {
      const String tag = assetTag(*selected);
      web.sendHeader("Cache-Control", "no-cache");
      web.sendHeader("ETag", tag);
      if (web.header("If-None-Match") == tag) {
        web.send(304);
        return;
      }
      web.sendHeader("Content-Encoding", "gzip");
      web.send_P(200, selected->type,
                 reinterpret_cast<const char *>(selected->data),
                 selected->length);
    });
  }
}

inline bool parseDisplayRequest(JsonObject doc,controls::Settings &s){
  int brightness,minimum,maximum,dark,bright,on,off,led,idle=0;
  if(!integerField(doc["brightness"],1,100,brightness)||
     !integerField(doc["autoMin"],1,100,minimum)||!integerField(doc["autoMax"],1,100,maximum)||
     !integerField(doc["darkRaw"],0,4095,dark)||!integerField(doc["brightRaw"],0,4095,bright)||
     !integerField(doc["onMinute"],0,1439,on)||!integerField(doc["offMinute"],0,1439,off)||
     !integerField(doc["ledBrightness"],0,100,led)||
     !doc["automatic"].is<bool>()||!doc["schedule"].is<bool>()||
     !doc["ledEnabled"].is<bool>()||!doc["ledFollowScreen"].is<bool>())return false;
  if(doc.containsKey("idleSeconds")&&!integerField(doc["idleSeconds"],0,3600,idle))return false;
  int mode=controls::ledIndex(doc["ledMode"]|"");uint32_t color;
  if(mode<0||!clockfx::parseColor(doc["ledColor"]|"",color))return false;
  s.idleSeconds=idle;
  s.brightness=brightness;s.autoMin=minimum;s.autoMax=maximum;s.darkRaw=dark;s.brightRaw=bright;
  s.onMinute=on;s.offMinute=off;s.ledBrightness=led;s.ledMode=mode;s.ledColor=color;
  s.automatic=doc["automatic"];s.schedule=doc["schedule"];s.ledEnabled=doc["ledEnabled"];s.ledFollowScreen=doc["ledFollowScreen"];
  // Optional (older pages leave them as they are).
  int value;
  if(doc.containsKey("ledScale")){if(!doc["ledScale"].is<bool>())return false;s.ledScale=doc["ledScale"];}
  if(doc.containsKey("nightClock")){if(!doc["nightClock"].is<bool>())return false;s.nightClock=doc["nightClock"];}
  if(doc.containsKey("idleAction")){value=controls::nameIndex(controls::idleActions,2,doc["idleAction"]|"");if(value<0)return false;s.idleAction=value;}
  if(doc.containsKey("antiBurn")){value=controls::nameIndex(controls::antiBurnModes,3,doc["antiBurn"]|"");if(value<0)return false;s.antiBurn=value;}
  if(doc.containsKey("saverLevel")){if(!integerField(doc["saverLevel"],1,100,value))return false;s.saverLevel=value;}
  if(doc.containsKey("nightLevel")){if(!integerField(doc["nightLevel"],1,100,value))return false;s.nightLevel=value;}
  if(doc.containsKey("saverOffMinutes")){if(!integerField(doc["saverOffMinutes"],0,240,value))return false;s.saverOffMinutes=value;}
  if(doc.containsKey("antiBurnMinute")){if(!integerField(doc["antiBurnMinute"],0,1439,value))return false;s.antiBurnMinute=value;}
  return controls::valid(s);
}
