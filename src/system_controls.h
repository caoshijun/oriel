#pragma once
#include <stdint.h>
#include <cmath>
#include <cstring>
#include <initializer_list>
namespace controls {
enum : uint8_t { IDLE_SAVER = 0, IDLE_OFF = 1 };
enum : uint8_t { BURN_AUTO = 0, BURN_DAILY = 1, BURN_OFF = 2 };
static const char *const idleActions[] = {"saver", "off"};
static const char *const antiBurnModes[] = {"auto", "daily", "off"};
inline int nameIndex(const char *const *names, int count, const char *value) {
  if (value) for (int i = 0; i < count; ++i) if (!strcmp(value, names[i])) return i;
  return -1;
}
// What the screen shows: off, the pages, the screensaver or the night clock.
enum class Mode : uint8_t { OFF, NORMAL, SAVER, NIGHT };
struct Settings {
  uint8_t brightness=78, autoMin=8, autoMax=100;
  bool automatic=false;
  uint16_t darkRaw=3500, brightRaw=400;
  uint16_t idleSeconds=0;
  bool schedule=false;
  uint16_t onMinute=420, offMinute=1380;
  bool ledEnabled=false, ledFollowScreen=true;
  uint8_t ledMode=2, ledBrightness=15; // solid, breathe, aurora
  uint32_t ledColor=0x33ccff;
  bool ledScale=false;            // the LED's level follows the screen's (x screen brightness)
  // Idle (idleSeconds without a touch): the screensaver (a drifting clock at saverLevel %),
  // then off after saverOffMinutes (0: stays on); or straight off.
  uint8_t idleAction=IDLE_SAVER, saverLevel=15;
  uint16_t saverOffMinutes=0;
  // The schedule's off window: the screen off, or the night clock at nightLevel %.
  bool nightClock=false;
  uint8_t nightLevel=5;
  // Daily anti burn-in refresh: auto (only when idle never turns the screen off), daily, off.
  uint8_t antiBurn=BURN_AUTO;
  uint16_t antiBurnMinute=180;    // 03:00 in the first clock's time zone
};
static const char *const ledModes[]={"solid","breathe","aurora","air"};
inline int ledIndex(const char *value){
  if(value)for(int i=0;i<4;++i)if(!strcmp(value,ledModes[i]))return i;
  return -1;
}
inline bool valid(const Settings &s){
  return (s.idleSeconds==0||(s.idleSeconds>=30&&s.idleSeconds<=3600)) && s.brightness>=1 && s.brightness<=100 && s.autoMin>=1 &&
         s.autoMax<=100 && s.autoMin<=s.autoMax && s.darkRaw<=4095 &&
         s.brightRaw<=4095 && std::abs(int(s.darkRaw)-int(s.brightRaw))>=100 &&
         s.onMinute<1440 && s.offMinute<1440 &&
         (!s.schedule||s.onMinute!=s.offMinute) &&
         s.ledMode<4 && s.ledBrightness<=100 && s.ledColor<=0xffffff &&
         s.idleAction<2 && s.saverLevel>=1 && s.saverLevel<=100 && s.saverOffMinutes<=240 &&
         s.nightLevel>=1 && s.nightLevel<=100 && s.antiBurn<3 && s.antiBurnMinute<1440;
}
inline bool inWindow(int minute,int on,int off){
  if(on==off)return true;
  return on<off ? minute>=on && minute<off : minute>=on || minute<off;
}
inline float ambientPercent(const Settings &s,float raw){
  float ratio=(raw-s.darkRaw)/float(int(s.brightRaw)-int(s.darkRaw));
  ratio=ratio<0?0:ratio>1?1:ratio;
  return s.autoMin+ratio*(s.autoMax-s.autoMin);
}
inline uint32_t mix(uint32_t a,uint32_t b,float p){
  p=p<0?0:p>1?1:p;
  uint32_t result=0;
  for(int shift:{16,8,0})
    result|=uint32_t(((a>>shift)&255)*(1-p)+((b>>shift)&255)*p)<<shift;
  return result;
}
inline float breath(uint32_t now,uint32_t period=3000){
  return .08f+.92f*(.5f-.5f*std::cos(6.2831853f*(now%period)/period));
}
inline uint32_t aurora(uint32_t now){
  const uint32_t colors[]={0x287bff,0x9e35ff,0x00ddcc};
  uint32_t phase=now%18000;
  float p=(phase%6000)/6000.0f;p=p*p*(3-2*p);
  return mix(colors[phase/6000],colors[(phase/6000+1)%3],p);
}
class Policy {
  bool preview_=false,wake_=false,asleep_=false;  // asleep_: screen turned off by hand until a touch
  uint32_t previewAt_=0,wakeAt_=0,activityAt_=0;
  uint8_t previewLevel_=78;
public:
  void preview(uint8_t value,uint32_t now){preview_=true;previewLevel_=value;previewAt_=now;}
  void cancelPreview(){preview_=false;}
  void wake(uint32_t now){wake_=true;wakeAt_=now;activityAt_=now;asleep_=false;}
  void sleep(){asleep_=true;wake_=false;preview_=false;}
  void activity(uint32_t now){activityAt_=now;}
  bool previewing(uint32_t now)const{return preview_&&uint32_t(now-previewAt_)<30000;}
  bool awake(uint32_t now)const{return wake_&&uint32_t(now-wakeAt_)<60000;}
  Mode mode(const Settings &s,bool timeValid,int minute,uint32_t now)const{
    if(asleep_)return Mode::OFF;
    if(previewing(now)||awake(now))return Mode::NORMAL;
    if(s.schedule&&timeValid&&!inWindow(minute,s.onMinute,s.offMinute))return s.nightClock?Mode::NIGHT:Mode::OFF;
    const uint32_t idleFor=uint32_t(now-activityAt_);
    if(!s.idleSeconds||idleFor<s.idleSeconds*1000UL)return Mode::NORMAL;
    if(s.idleAction==IDLE_OFF)return Mode::OFF;
    if(s.saverOffMinutes&&idleFor>=s.idleSeconds*1000UL+s.saverOffMinutes*60000UL)return Mode::OFF;
    return Mode::SAVER;
  }
  bool screenOn(const Settings &s,bool timeValid,int minute,uint32_t now)const{return mode(s,timeValid,minute,now)!=Mode::OFF;}
  float target(const Settings &s,float raw,bool timeValid,int minute,uint32_t now)const{
    const Mode m=mode(s,timeValid,minute,now);
    if(m==Mode::OFF)return 0;
    if(m==Mode::SAVER)return s.saverLevel;
    if(m==Mode::NIGHT)return s.nightLevel;
    if(previewing(now))return previewLevel_;
    return s.automatic?ambientPercent(s,raw):s.brightness;
  }
};
}
