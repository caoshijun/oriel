#include "ui_fonts.h"
#pragma once
#include "display_output.h"
#include "mfa.h"
#include "tracker_ui.h"
inline void drawMfa(lgfx::LGFX_Sprite &buffer,const char *language,int group,const char *pin,bool error,bool synced){
 auto text=[language](const char *key){return i18n::text(language,key);};
 bool locked=mfa::configured()&&!mfa::unlocked();
 int size=mfa::count();if(size)group%=size;
 for(int row=0;row<3;++row){
  tracker::rowStart(buffer);
  const auto label = [&](const String &value,int x,int top,int width,int font = 14) {
    lcdText::draw(buffer,value,x,top,width,font,screenOutput::ink(),screenOutput::background());
  };
  if(locked){
   lcdText::draw(buffer,text(error?"mfa.wrongPin":"mfa.enterPin"),4,5-row*74,137,14,
                 screenOutput::ink(),screenOutput::background());
   buffer.drawString(([](const char *p){String s;while(*p++){s+='*';}return s;})(pin),145,5-row*74);
   lcdText::draw(buffer,text("footer.menu"),254,5-row*74,62,14,
                 screenOutput::ink(),screenOutput::background());
   if(mfa::retrySeconds())label(String(text("mfa.retry"))+" "+mfa::retrySeconds()+"s",4,25-row*74,312);
   const char *keys[]={"1","2","3","4","5","6","7","8","9","<","0","OK"};
   for(int i=0;i<12;++i){int x=i%3*107+3,y=44+(i/3)*44-row*74;
    if(y>=74||y+42<0)continue;
    buffer.fillRoundRect(x,y,100,40,5,0x172538u);
    buffer.setTextDatum(middle_center);ui::setFont(buffer,24);
    buffer.drawString(keys[i],x+50,y+20);buffer.setTextDatum(top_left);
   }
  }else if(!size){
   ui::setFont(buffer,24);buffer.drawString("MFA",8,8-row*74);
   ui::setFont(buffer,14);
   label(text("mfa.emptyScreen"),8,48-row*74,304);
   label(text("mfa.setupScreen"),8,80-row*74,304);
  }else{
   const auto &account=mfa::account(group);
   if(row==0){
    lcdText::draw(buffer,account.issuer[0]?account.issuer:"MFA",4,5,312,24,screenOutput::ink(),screenOutput::background());
    lcdText::draw(buffer,account.name,4,42,312,14,screenOutput::ink(),screenOutput::background());
   }else if(row==1){
    char code[9]="";bool valid=synced&&mfa::otp(group,time(nullptr),code);
    if(valid){
     String formatted=String(code).substring(0,strlen(code)/2)+" "+String(code).substring(strlen(code)/2);
     lcdText::draw(buffer,formatted,4,6,308,24,screenOutput::ink(),screenOutput::background());
    }else label(text("mfa.waitTime"),4,20,312);
   }else{
    int remaining=account.period-int(time(nullptr)%account.period);
    buffer.setTextColor(remaining<=5?TFT_ORANGE:TFT_CYAN,screenOutput::background());
    lcdText::draw(buffer,String(text("mfa.remaining"))+" "+remaining+"s",4,2,312,14,
                  remaining<=5?TFT_ORANGE:TFT_CYAN,screenOutput::background());
    buffer.fillRoundRect(4,30,312,8,3,0x172538u);buffer.fillRoundRect(4,30,312*remaining/account.period,8,3,TFT_CYAN);
    lcdText::draw(buffer,text("mfa.screenHelp"),4,50,312,14,screenOutput::ink(0xcccccc),screenOutput::background());
   }
  }
  screenOutput::present(buffer,row*74);
 }
}
