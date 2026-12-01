#pragma once
#include <LovyanGFX.hpp>
#include "theme.h"

namespace screenOutput {
using Sink=void(*)(lgfx::LGFX_Sprite&,int);
static Sink sink=nullptr;
static int theme=0;
// Called with the screen y of each band shown on the panel (clock_large.h: colonCache).
using PresentHook=void(*)(int);
static PresentHook presentHook=nullptr;
static uint8_t *frame=nullptr;static int frameWidth=160,frameHeight=120;static bool suppress=false;
inline uint8_t rgb332(uint16_t c){return ((c>>8)&224)|((c>>6)&28)|((c>>3)&3);}
inline uint16_t rgb565(uint8_t c){return (((c>>5)*31/7)<<11)|((((c>>2)&7)*63/7)<<5)|((c&3)*31/3);}
inline void track(lgfx::LGFX_Sprite &b,int y,int top,int bottom){if(!frame)return;frameWidth=b.getParent()->width()/2;frameHeight=b.getParent()->height()/2;lgfx::rgb565_t row[320];for(int dy=top;dy<bottom&&y+dy<frameHeight*2;dy++){if((y+dy)&1)continue;b.readRect(0,dy,frameWidth*2,1,row);for(int x=0;x<frameWidth;x++)frame[((y+dy)/2)*frameWidth+x]=rgb332(reinterpret_cast<uint16_t*>(row)[x*2]);}}

inline uint32_t background(){return themes::palettes[theme].background;}
inline uint32_t surface(uint32_t fallback){return theme?themes::palettes[theme].surface:fallback;}
inline uint32_t ink(uint32_t fallback=0xffffff){return theme?themes::palettes[theme].ink:fallback;}
inline uint32_t warning(uint32_t fallback=0xffaa33){return theme?themes::palettes[theme].warning:fallback;}
inline void present(lgfx::LGFX_Sprite &buffer,int y,int top=0,int bottom=74) {
  top=max(0,top);
  bottom=min(int(buffer.height()),bottom);
  if (bottom<=top) return;
  if(sink) sink(buffer,y);
  else {
    track(buffer,y,top,bottom);if(suppress)return;
    if(presentHook)presentHook(y);
    auto *display=buffer.getParent();
    if (top || bottom<buffer.height())
      display->setClipRect(0,y+top,display->width(),bottom-top);
    buffer.pushSprite(0,y);
    if (top || bottom<buffer.height()) display->clearClipRect();
  }
}
}
