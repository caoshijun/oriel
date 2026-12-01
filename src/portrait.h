#pragma once

// Render in strips so the portrait UI uses the same RAM as landscape. (The single screen
// is drawn by single_render.h.)
void drawPortrait(bool animationOnly) {
  const bool usesMarket = !provisioning && (page >= 1 && page <= 3);
  const auto data = usesMarket ? tracker::snapshot() : tracker::Snapshot{};
  const auto &config = data.config;
  // Only the market on screen is copied (or the first one for the single-screen view).
  tracker::MarketView stockView;
  const bool hasStock = usesMarket && page == 2 && tracker::marketView(stockGroup, stockView);
  const time_t now = time(nullptr);
  const uint32_t frame = millis();
  ClockCard clocks[6];
  int clockCount = 0;
  if (!provisioning && page == 0) {
    const int perPage = clocksPerPage(), layout = clockLayoutCount();
    const int first = clockGroup % clockPages() * perPage;
    clockCount = min(perPage, int(displaySettings.count)-first);
    // 4: 2 x 2 cells of 120 x 148. 5-6: 2 x 3 cells of 120 x 98, name and HH:MM only.
    const int rows = layout >= 5 ? 3 : layout == 4 ? 2 : 0;
    for (int i = 0; i < clockCount; ++i) {
      if (rows) {
        const int y = i / 2 * 296 / rows;
        const int h = (i / 2 + 1) * 296 / rows - y;
        clocks[i] = makeClockCard(first+i,i%2*120,y,120,h,false,4,now,frame,rows == 3);
        continue;
      }
      const int y = i * 296 / clockCount;
      const int h = (i+1)*296/clockCount-y;
      const bool compact = clockCount == 3 && !displaySettings.clockShowSeconds;
      clocks[i] = makeClockCard(first+i,0,y,240,h,compact,clockCount,now,frame);
    }
  }
  const int currency = config.currencies[btcGroup % config.currencyCount];
  const auto btc = usesMarket ? tracker::converted(data, currency) : tracker::Bitcoin{};
  const auto &weather = data.weather[weatherGroup % config.cityCount];
  for (int strip = 0; strip <= (animationOnly ? 3 : 4); ++strip) {
    auto &b = rowBuffer;
    tracker::rowStart(b);
    const int offset = strip * ROW_HEIGHT;
    int animatedTop=ROW_HEIGHT, animatedBottom=0;
    auto line = [&](const String &value, int x, int y, int width, int size, uint32_t color, bool centered = false) {
      lcdText::draw(b,value,x,y-offset,width,size,screenOutput::ink(color),screenOutput::background(),centered);
    };
    auto card = [&](int x, int y, int w, int h) {
      b.drawRoundRect(x + 3, y + 3 - offset, w - 6, h - 6, 7, 0x26364Bu);
    };
    auto clock = [&](int item) {
      const auto &zone = clocks[item];
      card(zone.x,zone.y,zone.width,zone.height);
      drawClockCard(zone,offset,frame,animatedTop,animatedBottom);
    };
    if (strip == 4) {
      drawFooter(b);
    } else if (provisioning) {
      line(text("setup.title"), 8, 12, 136, 14, 0xFFFFFFu);
      if (offset < 40) {
        b.fillRoundRect(146, 3 - offset, 90, 32, 7, screenOutput::surface(0x26364b));
        lcdText::draw(b, text("setup.touchSetup"), 150, 13 - offset, 82, 12, screenOutput::ink(0x7dd3fc),
                      screenOutput::surface(0x26364b), true);
      }
      const String address = String("http://") + WiFi.softAPIP().toString() + "/";
      b.qrcode(setupStep ? address.c_str() : "WIFI:T:nopass;S:Oriel-setup;;", 44, 55-offset, 152, 1, true);
      line(setupStep ? address : "Oriel-setup", 8, 221, 224, 14, 0x7DD3FCu, true);
      line(text("setup.touch"), 8, 255, 224, 14, 0xFFFFFFu, true);
    } else if (page == 0) {
      for (int i = 0; i < clockCount; ++i) clock(i);
    } else if (page == 3) {
      lcdText::draw(b,config.cities[weatherGroup % config.cityCount].city,8,18-offset,224,24,screenOutput::ink(),screenOutput::background(),true);
      tracker::drawTemperature(b, weather, config.fahrenheit, displaySettings.weatherRegular,
                               8, 66-offset, 224, 44, screenOutput::ink(0x7DD3FCu), true);
      lcdText::draw(b,weather.valid ? tracker::weatherLabel(weather.code,displaySettings.language) : text("status.weatherLoading"),8,124-offset,224,18,screenOutput::ink(),screenOutput::background(),true);
      line(String(text("status.feels"))+" "+(weather.valid?String(tracker::displayTemperature(weather.feels,config.fahrenheit),1):"--"),12,159,216,14,0xFFFFFFu);
      line(String(text("status.highLow"))+" "+(weather.valid?String(tracker::displayTemperature(weather.high,config.fahrenheit),1)+" / "+String(tracker::displayTemperature(weather.low,config.fahrenheit),1):"--"),12,191,216,14,0xFFFFFFu);
      line(String(text("status.humidity"))+" "+(weather.valid?String(weather.humidity)+"%":"--"),12,223,216,14,0xFFFFFFu);
      tracker::airChip(b,weatherGroup % config.cityCount,displaySettings.language,82,244-offset,76,20);
      line(tracker::status(weather,displaySettings.language,"Open-Meteo"),12,270,216,12,0xCCCCCCu);
    } else if (page == 1) {
      lcdText::draw(b,String("BTC / ")+market::currencyCodes[currency],8,24-offset,224,24,screenOutput::ink(),screenOutput::background(),true);
      const String price = btc.valid ? String(btc.price, currency == 3 ? 0 : 2) : "--";
      numbers::value(b, price.c_str(), 8, 82-offset, 224, 42, displaySettings.bitcoinRegular,
                     screenOutput::ink(0xFFB454u), screenOutput::background(), true);
      line(btc.valid?String(btc.percent,2)+"%":"--",8,138,224,24,btc.percent>=0?0x86EFACu:0xF87171u,true);
      line(String(text("status.highLow"))+" "+(btc.valid?String(btc.high,2)+" / "+String(btc.low,2):"--"),12,197,216,14,0xFFFFFFu);
      line(tracker::status(btc,displaySettings.language,"BTC"),12,270,216,12,0xCCCCCCu);
    } else if (page == 2) {
      if (!hasStock) {
        line(text("market.none"),8,55,224,14,0xFFFFFFu);
      } else {
      const auto &info = stocks::markets[stockView.market];
      line(String(text(info.label)) + " · " + info.currency,8,9,224,14,0xFFFFFFu);
      if (!stockView.config.count) line(text("status.addStock"),8,55,224,14,0xFFFFFFu);
      for (int i = 0; i < stockView.config.count; ++i) {
        const int y = 33 + i * 42;
        const auto &stock = stockView.state.quotes[i];
        card(0, y, 240, 42);
        line(stockView.names.names[i][0] ? stockView.names.names[i] : stockView.config.symbols[i], 10, y + 14, 65, 14, 0xFFFFFFu);
        line(stock.valid ? String(stock.price, int(info.decimals)) : "--", 77, y + 14, 83, 14, 0xFFFFFFu);
        line(stock.valid ? String(stock.percent, 2) + "%" : "--", 164, y + 14, 66, 14,
             stock.ok ? (stock.percent >= 0 ? 0x86EFACu : 0xF87171u) : 0xCCCCCCu);
      }
      }
    } else {
      line("MFA",8,10,145,24,0xFFFFFFu);
      line(text("footer.menu"),170,10,62,14,0xFFFFFFu,true);
      if (capturingScreen) {
        line(text("preview.protected"),8,138,224,24,0xFFFFFFu,true);
      } else if (mfa::configured() && !mfa::unlocked()) {
        String masked;
        for (const char *p=mfaPin; *p; ++p) masked += '*';
        line(String(text(mfaPinError?"mfa.wrongPin":"mfa.enterPin"))+" "+masked,8,38,224,14,0xFFFFFFu);
        const char *keys[]={"1","2","3","4","5","6","7","8","9","<","0","OK"};
        for (int i=0; i<12; ++i) {
          const int x=i%3*80,y=64+i/3*55;
          card(x,y,80,55);
          line(keys[i],x+4,y+12,72,24,0xFFFFFFu,true);
        }
      } else if (mfa::count()) {
        const auto &account=mfa::account(mfaGroup);
        line(account.issuer,8,54,224,24,0xFFFFFFu,true);
        line(account.name,8,93,224,14,0xCCCCCCu,true);
        char code[9]="";
        const bool ready=ntpSynced() && mfa::otp(mfaGroup,now,code);
        line(ready?code:text("mfa.waitTime"),8,145,224,24,0x7DD3FCu,true);
        line(String(text("mfa.remaining"))+" "+(account.period-now%account.period)+"s",8,215,224,14,0xFFFFFFu,true);
      } else {
        line(text("mfa.emptyScreen"),8,100,224,24,0xFFFFFFu,true);
        line(text("mfa.setupScreen"),8,152,224,14,0xFFFFFFu,true);
      }
    }
    screenOutput::present(b,offset,animationOnly?animatedTop:0,animationOnly?animatedBottom:ROW_HEIGHT);
  }
}
