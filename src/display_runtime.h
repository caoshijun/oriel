#pragma once
#include "system_controls.h"
#include "board_preset.h"
#include <Arduino.h>
#include <LovyanGFX.hpp>
class DisplayRuntime {
  controls::Policy policy_;
  uint32_t sampleAt_=0,tickAt_=0;
  float smoothed_=2000,level_=78;
  bool initialized_=false;
public:
  int ambientRaw=0,brightness=78;
  // Alarm overrides: overrideLevel >= 0 keeps the screen on at that brightness (sunrise ramp,
  // ring flashing); overrideStrength >= 0 drives the rear LED with overrideColor.
  int overrideLevel=-1;uint32_t overrideColor=0;float overrideStrength=-1;
  bool screenOn=true,scheduledOn=true;
  controls::Mode mode=controls::Mode::NORMAL;
  // The pages are on the screen (not off, the screensaver or the night clock).
  bool content()const{return screenOn&&mode==controls::Mode::NORMAL;}
  uint32_t airColor=0x6de0a5;  // LED mode "air"; set by the main loop from the air data
  void begin(){
    if(boardPreset::current().lightSensor){pinMode(34,INPUT);analogReadResolution(12);analogSetPinAttenuation(34,ADC_11db);}else ambientRaw=-1;
    const int pins[]={boardPreset::current().redPin,16,17};
    for(int i=0;i<3;++i){pinMode(pins[i],OUTPUT);digitalWrite(pins[i],HIGH);ledcSetup(i,5000,8);ledcAttachPin(pins[i],i);ledcWrite(i,255);}
  }
  void activity(uint32_t now){policy_.activity(now);}
  void preview(int value,uint32_t now){policy_.preview(value,now);}
  void saved(){policy_.cancelPreview();}
  void wake(uint32_t now){policy_.wake(now);}
  void sleep(){policy_.sleep();}
  bool previewing(uint32_t now)const{return policy_.previewing(now);}
  bool tick(lgfx::LGFX_Device &lcd,const controls::Settings &requested,bool timeValid,int minute,uint32_t now,bool force=false){
    controls::Settings s=requested;
    if(!boardPreset::current().lightSensor)s.automatic=false;
    if(boardPreset::current().lightSensor&&(!initialized_||uint32_t(now-sampleAt_)>=100)){
      sampleAt_=now;int raw=0;for(int i=0;i<4;++i)raw+=analogRead(34);
      ambientRaw=raw/4;smoothed_=initialized_?smoothed_*.9f+ambientRaw*.1f:ambientRaw;
    }
    if(initialized_&&uint32_t(now-tickAt_)<40)return false;
    tickAt_=now;
    const bool overridden=overrideLevel>=0;
    const controls::Mode nextMode=force||overridden?controls::Mode::NORMAL:policy_.mode(s,timeValid,minute,now);
    bool next=nextMode!=controls::Mode::OFF,changed=next!=screenOn||nextMode!=mode;
    scheduledOn=!s.schedule||!timeValid||controls::inWindow(minute,s.onMinute,s.offMinute);
    // Forced on (Wi-Fi setup, Wi-Fi reset): readable whatever the settings say. A new CYD has
    // automatic brightness with the manual level at 1 %, which left the setup screen almost black.
    float target=force?max(40.f,s.automatic?controls::ambientPercent(s,smoothed_):float(s.brightness))
                      :policy_.target(s,smoothed_,timeValid,minute,now);
    const bool dimmed=nextMode==controls::Mode::SAVER||nextMode==controls::Mode::NIGHT;
    if(overridden)level_=overrideLevel;
    else if(!initialized_||!s.automatic||!next||changed||dimmed||policy_.previewing(now))level_=target;
    else if(std::abs(target-level_)>=1)level_+=target>level_?min(1.5f,target-level_):max(-1.5f,target-level_);
    else level_=target;
    int output=next?constrain(int(level_+.5f),1,100):0;
    if(next&&s.automatic&&!dimmed&&!policy_.previewing(now)&&!force&&!overridden)output=constrain(output,int(s.autoMin),int(s.autoMax));
    // Off: the panel sleeps (SLPIN) rather than only losing its backlight; it keeps its frame
    // memory and wakes with SLPOUT.
    if(initialized_&&next!=screenOn&&!next){lcd.setBrightness(0);lcd.sleep();}
    if(initialized_&&next!=screenOn&&next){lcd.wakeup();delay(10);}  // SLPOUT: 5 ms before the next command
    if(!initialized_||brightness!=output)lcd.setBrightness((output*255+50)/100);
    brightness=output;screenOn=next;mode=nextMode;
    // Mode 3 ("air"): steady colour of the first city's air quality level.
    uint32_t color=s.ledMode==2?controls::aurora(now):s.ledMode==3?airColor:s.ledColor;
    float strength=s.ledBrightness/100.0f;
    if(s.ledMode==1||s.ledMode==2)strength*=controls::breath(now,s.ledMode==2?4000:3000);
    if(s.ledScale)strength*=brightness/100.0f;  // 0 when the screen is off
    if(!s.ledEnabled||(s.ledFollowScreen&&!screenOn))strength=0;
    if(overrideStrength>=0){color=overrideColor;strength=overrideStrength;}
    for(int i=0;i<3;++i){int channel=(color>>(16-8*i))&255;ledcWrite(i,255-int(channel*strength));}
    initialized_=true;return changed;
  }
};
