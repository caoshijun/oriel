#pragma once
#include <ArduinoJson.h>

namespace themes {
struct Palette { uint32_t background, surface, ink, accent, warning; };
constexpr Palette palettes[] = {
  {0x000000,0x111b2a,0xffffff,0x33ccff,0xffaa33},
  {0xd9efff,0xc0dff8,0x123352,0x005087,0x8a3000},
  {0xf5f1e5,0xe1ddce,0x20201c,0x3d4138,0x664225},
  {0xc7d6a2,0xafc48a,0x182a18,0x244924,0x6b3100},
  {0x251200,0x442500,0xffead0,0xffad49,0xffdb80},
  {0x0d071c,0x241437,0xe9dfff,0xb898ff,0xff9ec4},
  {0x190817,0x35142f,0xffd9f5,0xff85df,0xffb096},
  {0xffffff,0xe8e8e8,0x000000,0x003b80,0x8a2300},
  {0x000000,0x222222,0xffffff,0x67e8f9,0xffd449}
};
constexpr int count = sizeof(palettes)/sizeof(palettes[0]);
struct Settings {
  uint8_t manual=0, mode=0, size=0;
  uint8_t ids[count]={};
  uint16_t minutes[count]={};
};
inline bool read(JsonObjectConst object, Settings &out) {
  if (!object["manual"].is<int>() || !object["mode"].is<int>()) return false;
  const int manual=object["manual"], mode=object["mode"];
  if (manual<0 || manual>=count || mode<0 || mode>2) return false;
  auto entries=object["entries"].as<JsonArrayConst>();
  if (entries.size()>count || (mode && !entries.size())) return false;
  Settings next;
  next.manual=manual;
  next.mode=mode;
  for (JsonObjectConst entry : entries) {
    if (!entry["id"].is<int>() || !entry["minute"].is<int>()) return false;
    const int id=entry["id"], minute=entry["minute"];
    if (id<0 || id>=count || minute<0 || minute>=1440) return false;
    for (int i=0;i<next.size;++i)
      if ((mode==1 && next.minutes[i]==minute) || (mode==2 && next.ids[i]==id)) return false;
    next.ids[next.size]=id;
    next.minutes[next.size++]=minute;
  }
  out=next;
  return true;
}
inline void write(JsonObject object,const Settings &s) {
  object["manual"]=s.manual;
  object["mode"]=s.mode;
  auto entries=object.createNestedArray("entries");
  for (int i=0;i<s.size;++i) {
    auto entry=entries.createNestedObject();
    entry["id"]=s.ids[i];
    entry["minute"]=s.minutes[i];
  }
}
inline int select(const Settings &s,int minute) {
  if (!s.mode || !s.size || minute<0) return s.manual;
  if (s.mode==2) return s.ids[(minute/60)%s.size];
  int best=0, age=1440;
  for (int i=0;i<s.size;++i) {
    const int elapsed=(minute+1440-s.minutes[i])%1440;
    if (elapsed<age) {best=i;age=elapsed;}
  }
  return s.ids[best];
}
}
