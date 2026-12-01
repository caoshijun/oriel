#pragma once
#include <Arduino.h>
namespace pageTransition {
// Effects: 0 none, 11 hardware push left/up, 12 hardware push right/down, 13 backlight dip.
// The software frame-buffer effects (1-10) were removed; saved values map to the closest one.
constexpr int NONE = 0, PUSH_FORWARD = 11, PUSH_BACK = 12, DIP = 13;
inline int migrate(int effect) {
  if (effect == NONE || effect == PUSH_FORWARD || effect == PUSH_BACK || effect == DIP) return effect;
  if (effect == 1 || effect == 3 || effect == 5 || effect == 7) return PUSH_FORWARD;  // left / up
  if (effect == 2 || effect == 4 || effect == 6 || effect == 8) return PUSH_BACK;     // right / down
  return DIP;  // expand center, random
}
struct Settings {int duration=400,carousel=PUSH_FORWARD,left=PUSH_BACK,right=PUSH_FORWARD,boot=NONE;bool enabled=false;};
inline bool read(JsonVariantConst v,Settings &s){if(!v.is<JsonObjectConst>())return false;int d=v["duration"]|-1,c=v["carousel"]|-1,l=v["left"]|-1,r=v["right"]|-1,b=v["boot"]|NONE;if(d<100||d>2000||c<0||c>13||l<0||l>13||r<0||r>13||b<0||b>13||!v["enabled"].is<bool>())return false;s.duration=d;s.carousel=migrate(c);s.left=migrate(l);s.right=migrate(r);s.boot=migrate(b);s.enabled=v["enabled"].as<bool>();return true;}
inline void write(JsonObject o,const Settings&s){o["duration"]=s.duration;o["carousel"]=s.carousel;o["left"]=s.left;o["right"]=s.right;o["boot"]=s.boot;o["enabled"]=s.enabled;}
}
