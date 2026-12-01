#pragma once
#include <stdint.h>
#include <cstring>
#include <cmath>
namespace clockfx {
static const char *const names[]={"none","fade","slide","flip","invert","segments","random","drop","dissolve","pulse"};
static const char *const separators[]={"steady","blink","breathe"};
constexpr int RANDOM = 6, DROP = 7, DISSOLVE = 8, PULSE = 9;
constexpr int EFFECT_COUNT=sizeof(names)/sizeof(names[0]);
struct Settings {
  uint8_t effects[3]={0,0,0};
  uint16_t durations[3]={320,320,320};
  uint8_t separator=0;
};
inline int index(const char *name){
  if(name)for(int i=0;i<EFFECT_COUNT;++i)if(!strcmp(names[i],name))return i;
  return -1;
}
inline int separatorIndex(const char *name){
  if(name)for(int i=0;i<3;++i)if(!strcmp(separators[i],name))return i;
  return -1;
}
inline bool valid(const Settings &s){
  for(int i=0;i<3;++i)if(s.effects[i]>=EFFECT_COUNT||s.durations[i]<100||s.durations[i]>2000)return false;
  return s.separator<3;
}
inline uint32_t defaultColor(int position){
  const uint32_t colors[]={0x00ff88,0x33ccff,0xffaa33};return colors[position%3];
}
inline bool parseColor(const char *value,uint32_t &color){
  if(!value||strlen(value)!=7||value[0]!='#')return false;
  color=0;
  for(int i=1;i<7;++i){
    char c=value[i];int digit=c>='0'&&c<='9'?c-'0':c>='a'&&c<='f'?c-'a'+10:c>='A'&&c<='F'?c-'A'+10:-1;
    if(digit<0)return false;
    color=(color<<4)|digit;
  }
  return true;
}
inline uint8_t mask(char digit){
  const uint8_t masks[]={0x3f,0x06,0x5b,0x4f,0x66,0x6d,0x7d,0x07,0x7f,0x6f};
  return digit>='0'&&digit<='9'?masks[digit-'0']:digit=='-'?0x40:0;
}
inline float separatorLevel(int mode,uint32_t now){
  if(mode==1)return now%1000<500?1:0;
  if(mode==2)return .08f+.92f*(.5f-.5f*std::cos(6.2831853f*(now%2000)/2000));
  return 1;
}
// Easing keeps the motion of each effect natural; progress itself stays linear so
// animation timing and completion are unchanged.
inline float easeInOutSine(float t){return .5f-.5f*std::cos(3.14159265f*t);}
inline float easeInOutCubic(float t){return t<.5f?4*t*t*t:1-std::pow(-2*t+2,3)/2;}
inline float easeOutBack(float t){const float c1=1.2f,c3=c1+1;const float u=t-1;return 1+c3*u*u*u+c1*u*u;}
inline float eased(int effect,float t){
  if(t<=0)return 0;
  if(t>=1)return 1;
  switch(effect){
    case 2: case DROP: return easeOutBack(t);      // slide / drop: settle with a small overshoot
    case 3: return easeInOutCubic(t);              // flip: slow at both ends like a real card
    case 1: case PULSE: case DISSOLVE: case 5: return easeInOutSine(t);
    default: return t;
  }
}
struct Digit {
  char previous=0,current=0;
  uint32_t started=0;
  uint16_t duration=320;
  uint8_t effect=0;
  bool animating=false;
  void update(char value,uint32_t now,int selected,int milliseconds,uint32_t random){
    if(!current){previous=current=value;return;}
    if(current==value)return;
    previous=current;current=value;started=now;duration=milliseconds;
    const int randomEffect = 1 + random % (EFFECT_COUNT - 2);
    effect = selected == RANDOM ? randomEffect + (randomEffect >= RANDOM) : selected;
    animating = effect != 0;
  }
  float progress(uint32_t now)const{
    uint32_t age=now-started;return !effect||age>=duration?1:float(age)/duration;
  }
};
struct Animation {
  Digit digits[6];
  bool animating=false;
  void update(const char *text,uint32_t now,const Settings &s,uint32_t random,bool showSeconds=true){
    const int positions[]={0,1,3,4,6,7};
    for (int i = 0; i < (showSeconds ? 6 : 4); ++i) {
      auto &digit = digits[i];
      const bool changed = digit.current && digit.current != text[positions[i]];
      digit.update(text[positions[i]], now, s.effects[i/2], s.durations[i/2], random+i*17);
      if (changed && i >= 4 && (digit.effect == 2 || digit.effect == DROP) && digit.duration > 900) digit.duration = 900;
    }
  }
};
}
