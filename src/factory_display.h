#pragma once
#include "geo_defaults.h"
inline void applyFactoryDisplay(DisplaySettings &s){
  strlcpy(s.language,"en",sizeof(s.language));
  s.rotated=false;
  // One UTC clock until the device knows where it is: geo_locate.h sets the clock and the
  // weather city from the public IP address once Wi-Fi is up (autoLocate).
  s.count=1;s.selected[0]=zoneIndex(geoLocate::PLACEHOLDER_ZONE);s.colors[0]=clockfx::defaultColor(0);
  s.autoLocate=true;
  s.clockSeconds=5;
  s.weatherSeconds=8;
  s.btcSeconds=8;
  s.stockSeconds=8;
  s.system.brightness=70;  // the manual level (used when automatic is off)
  s.system.automatic=true;
  s.system.autoMin=1;
  s.system.autoMax=80;
  s.system.darkRaw=1824;
  s.system.brightRaw=0;
  s.system.schedule=false;  // the screen stays on; the schedule is opt-in
  s.system.onMinute=420;
  s.system.offMinute=1320;
  s.system.ledEnabled=true;
  s.system.ledMode=2;
  s.system.ledBrightness=30;
  s.system.ledFollowScreen=true;
  s.system.ledColor=16724875;
  s.animation.effects[0]=clockfx::index("invert");s.animation.durations[0]=600;
  s.animation.effects[1]=clockfx::index("flip");s.animation.durations[1]=600;
  s.animation.effects[2]=clockfx::index("slide");s.animation.durations[2]=300;
  s.animation.separator=clockfx::separatorIndex("breathe");
#ifdef ORIEL_BOARD_E32R28T
  // No light sensor (ADC34 reads the battery): manual brightness.
  s.system.brightness=70;s.system.automatic=false;
#endif
  // The CYD follows the ambient light from the first start (the calibration above is from a
  // CYD; another board's sensor may need its dark / bright samples taken again).
}
