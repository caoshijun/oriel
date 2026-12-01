#pragma once
#include "display_output.h"
#include "lcd_text.h"
#include "i18n.h"
inline void drawSetup(lgfx::LGFX_Sprite &b,const char *lang,int step,const String &address){
 for(int row=0;row<3;++row){b.fillSprite(screenOutput::surface(0x090f18u));ui::setFont(b,14);b.setTextDatum(top_left);b.setTextColor(screenOutput::ink(),screenOutput::surface(0x090f18u));
  lcdText::draw(b,i18n::text(lang,"setup.title"),8,5-row*74,212,14,screenOutput::ink(),screenOutput::surface(0x090f18u));ui::setFont(b,14);b.setTextColor(screenOutput::ink(0x33ccff),screenOutput::surface(0x090f18u));b.drawString("Oriel-setup",8,30-row*74);
  // Back to the on-screen setup (wifiSetup::touch: top-right corner).
  b.fillRoundRect(226,3-row*74,90,30,7,screenOutput::surface(0x26364b));
  lcdText::draw(b,i18n::text(lang,"setup.touchSetup"),230,11-row*74,82,12,screenOutput::ink(0x7dd3fc),screenOutput::surface(0x26364b),true);
  b.qrcode(step?address.c_str():"WIFI:T:nopass;S:Oriel-setup;;",180,43-row*74,132,1,true);
  const auto bg = screenOutput::surface(0x090f18u);
  lcdText::draw(b,i18n::text(lang,step?"setup.open":"setup.join"),8,64-row*74,164,14,screenOutput::ink(),bg);
  lcdText::draw(b,i18n::text(lang,"setup.auto"),8,90-row*74,164,12,screenOutput::ink(),bg);
  lcdText::draw(b,step?address:"Wi-Fi: Oriel-setup",8,122-row*74,164,12,screenOutput::ink(),bg);
  lcdText::draw(b,i18n::text(lang,"setup.touch"),8,193-row*74,304,12,screenOutput::ink(0xcccccc),bg);
  screenOutput::present(b,row*74);
 }
}
