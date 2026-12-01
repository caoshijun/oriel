#pragma once
#include "number_render.h"
#include "lcd_text.h"
#include "lcd_icons.h"
#include "ui_fonts.h"
#include "display_output.h"
#include "i18n.h"
#include "quote_parser.h"
#include "tracker.h"
#include "air_quality.h"
#include "modules.h"
#include <LovyanGFX.hpp>

namespace tracker {
// Fetch errors are stored in English; the screen shows a translated reason and keeps the
// technical detail (status code, mbedTLS code, free/largest heap) in parentheses.
inline String errorText(const char *error, const char *language) {
  struct Rule { const char *prefix, *key; bool detail; };
  static const Rule rules[] = {
      {"Read timeout", "status.errTimeout", false}, {"Connect failed", "status.errConnect", true},
      {"TLS -0x", "status.errSecure", true},        {"Low memory", "status.errMemory", true},
      {"HTTP 429", "status.errRate", false},         {"HTTP -", "status.errConnect", true},
      {"HTTP ", "status.errServer", true},           {"Waiting for", "status.waitRate", false},
      {"Insufficient", "status.errMemory", false}};
  for (const auto &rule : rules) {
    const size_t n = strlen(rule.prefix);
    if (strncmp(error, rule.prefix, n)) continue;
    String text = i18n::text(language, rule.key);
    if (rule.detail) {
      const char *detail = error + n;
      while (*detail == ' ') ++detail;
      text += String(" (") + (strncmp(rule.prefix, "HTTP", 4) ? detail : error + 5) + ")";
    }
    return text;
  }
  return String(i18n::text(language, "status.errData")) + " (" + error + ")";
}
// "AQI 42" pill in the level colour for the weather page (air quality module only).
inline void airChip(lgfx::LGFX_Sprite &b, int city, const char *language, int x, int y, int w, int h) {
  if (!modules::enabled(moduleMask(), modules::AIR_PAGE) || y >= b.height() || y + h <= 0) return;
  static Air a;
  if (!air(city, a) || !a.valid) return;
  const auto standard = airQuality::resolve(airSettings().standard, !strcmp(language, "zh"));
  const int slot = standard == airQuality::US ? 0 : standard == airQuality::EU ? 1 : 2;
  if (a.aqi[slot] == airQuality::MISSING) return;
  const int level = airQuality::level(standard, a.aqi[slot]);
  const uint32_t color = screenOutput::ink(airQuality::color(standard, level));
  b.fillRoundRect(x, y, w, h, h / 2, color);
  lcdText::draw(b, String("AQI ") + a.aqi[slot], x + 4, y + (h - 12) / 2, w - 8, 12,
                level >= 3 ? 0xffffff : 0x0b1220, color, true);
}
inline String status(const Health &h, const char *language,
                     const char *source) {
  if (!h.valid)
    return String(i18n::text(language, "status.waiting")) +
           (h.error[0] ? errorText(h.error, language) : String(source));
  String text = String(source) + "  " +
                (h.ok ? (i18n::text(language, "status.ok"))
                      : (i18n::text(language, "status.stale")));
  long age = max(0L, long(time(nullptr) - h.fetched));
  text += String(age < 60 ? age : age / 60) +
          i18n::text(language, age < 60 ? "status.seconds" : "status.minutes");
  if (!h.ok && h.error[0]) text += " · " + errorText(h.error, language);
  return text;
}
inline void rowStart(lgfx::LGFX_Sprite &b) {
  b.fillSprite(screenOutput::background());
  b.setTextDatum(top_left);
  b.setTextSize(1);
  b.setTextColor(screenOutput::ink(0xffffff),screenOutput::background());
  ui::setFont(b,14);
}
inline void drawTemperature(lgfx::LGFX_Sprite &b, const Weather &weather, bool fahrenheit,
                            bool regular, int left, int top, int width, int height,
                            uint32_t color, bool centered = false) {
  const int maximum = numbers::valueHeight(height,regular);
  if (top >= b.height() || top + maximum <= 0) return;
  const String value = weather.valid ? String(displayTemperature(weather.temperature, fahrenheit), 1) : "--";
  const char *unit = temperatureUnit(fahrenheit);
  const int unitSize = height >= 40 ? 28 : 18;
  const int unitWidth = lcdText::width(b,unit,unitSize);
  constexpr int gap = 5;
  const auto *font = numbers::fit(regular,width-unitWidth-gap,maximum,[&](const numbers::Strike &s) {
    return numbers::textWidth(s,value.c_str());
  });
  if (!font) return;
  int inkStart = -1, inkEnd = 0, advance = 0;
  for (const char *ch = value.c_str(); *ch; ++ch) {
    const int glyphWidth = numbers::advance(*font,*ch);
    numbers::GlyphRows rows(*font,*ch);
    int first = glyphWidth, last = -1;
    for (int y = 0; y < font->height; ++y) {
      const auto *bits = rows.at(y);
      for (int x = 0; x < glyphWidth; ++x) {
        if (!numbers::GlyphRows::on(bits,x)) continue;
        first = min(first,x);
        last = max(last,x);
      }
    }
    if (last >= 0) {
      if (inkStart < 0) inkStart = advance + first;
      inkEnd = advance + last + 1;
    }
    advance += glyphWidth;
  }
  if (inkStart < 0) return;
  const int digitsWidth = inkEnd - inkStart;
  const int start = left + (centered ? (width-digitsWidth-gap-unitWidth)/2 : 0);
  int x = start - inkStart;
  for (const char *ch = value.c_str(); *ch; ++ch) {
    numbers::glyph(b,*font,*ch,x,top,color);
    x += numbers::advance(*font,*ch);
  }
  lcdText::draw(b,unit,start+digitsWidth+gap,top+max(0,int(font->height)-unitSize),
                unitWidth+2,unitSize,color,screenOutput::background());
}

inline void drawPages(int page, const char *language, lgfx::LGFX_Sprite &b,
                      int group = 0, bool regular = true) {
  Snapshot s = snapshot();
  int currency=s.config.currencies[group % s.config.currencyCount];
  MarketView view;
  const bool hasMarket = page == 2 && marketView(group, view);
  Bitcoin btc=converted(s,currency);
  for (int row = 0; row < 3; row++) {
    rowStart(b);
    const auto label = [&](const String &value,int x,int y,int width,int size = 14) {
      lcdText::draw(b,value,x,y,width,size,screenOutput::ink(),screenOutput::background());
    };
    if (page == 1) {
      if (row == 0) {
        lcdText::draw(b,String("BTC / ")+market::currencyCodes[currency],8,6,304,24,screenOutput::ink(),screenOutput::background());
        lcdText::draw(b,i18n::text(language,currency?"bitcoin.converted24":"status.market24"),
                      4,40,312,14,screenOutput::ink(),screenOutput::background());
      } else if (row == 1) {
        const String price = btc.valid ? String(btc.price, currency == 3 ? 0 : 2) : "--";
        numbers::value(b, price.c_str(), 4, 0, 312, 42, regular,
                       screenOutput::ink(0xffffff), screenOutput::background());
        ui::setFont(b,14);
        b.setTextColor(btc.percent >= 0 ? 0x168a47u : 0xc72d42u,screenOutput::background());
        b.drawString(btc.valid ? (String(btc.percent >= 0 ? "+" : "") +
                                    String(btc.percent, 2) + "%")
                                 : "--",
                     4, 54);
      } else {
        label(String(i18n::text(language, "status.high")) + " " +
                (btc.valid ? String(btc.high, currency==3?0:2) : "--"),4,0,312);
        label(String(i18n::text(language, "status.low")) + " " +
                (btc.valid ? String(btc.low, currency==3?0:2) : "--"),4,20,312);
        ui::setFont(b,12);
        if(currency){
          char timestamp[24]="--";
          if(s.bridge.valid){tm date;gmtime_r(&s.bridge.fetched,&date);strftime(timestamp,sizeof(timestamp),"%m-%d %H:%M UTC",&date);}
          label(String(i18n::text(language,"bitcoin.rateTime"))+" "+
                  (currency>1?String(s.fx.date):String(timestamp)),4,39,312,12);
        }
        lcdText::draw(b,status(btc,language,currency?"Binance / FX":"Binance"),4,57,312,12,
                      btc.ok ? screenOutput::ink(0xcccccc) : screenOutput::warning(),screenOutput::background());
      }
    } else if (page == 3) {
      group %= s.config.cityCount;
      const auto &w = s.weather[group];
      if (row == 0) {
        const char *city = s.config.cities[group].city;
        lcdText::draw(b,city,8,4,304,24,screenOutput::ink(),screenOutput::background());
        lcdText::draw(b,w.valid ? weatherLabel(w.code,language) : i18n::text(language,"status.weatherLoading"),
                         8,40,244,18,screenOutput::ink(),screenOutput::background());
        if (w.valid) {
          if (w.code == 0) {
            b.drawBitmap(259,30,lcdIcons::sun,39,39,TFT_YELLOW);
          } else {
            b.drawBitmap(261,30,lcdIcons::cloud,40,30,TFT_LIGHTGREY);
            if ((w.code >= 51 && w.code <= 67) || w.code >= 80)
              b.drawBitmap(261,63,lcdIcons::rain,32,8,TFT_CYAN);
          }
        }
      } else if (row == 1) {
        drawTemperature(b, w, s.config.fahrenheit, regular, 4, 3, 312, 43,
                        screenOutput::ink(0xffffff));
        lcdText::draw(b,String(i18n::text(language, "status.feels")) + " " +
                        (w.valid ? String(displayTemperature(w.feels, s.config.fahrenheit), 1) : "--"),
                      4,56,160,14,screenOutput::ink(),screenOutput::background());
        lcdText::draw(b,String(i18n::text(language, "status.humidity")) + " " +
                        (w.valid ? String(w.humidity) + "%" : "--"),
                      170,56,146,14,screenOutput::ink(),screenOutput::background());
      } else {
        label(String(i18n::text(language, "status.highLow")) + " " +
                (w.valid ? String(displayTemperature(w.high, s.config.fahrenheit), 1) + " / " + String(displayTemperature(w.low, s.config.fahrenheit), 1) : "--"),4,0,312);
        label(String(i18n::text(language, "status.wind")) + " " +
                (w.valid ? String(w.wind, 1) + " km/h" : "--"),4,23,226);
        airChip(b,group,language,236,23,76,20);
        lcdText::draw(b,status(w,language,"Open-Meteo"),4,49,312,14,
                      w.ok ? screenOutput::ink(0xcccccc) : screenOutput::warning(),screenOutput::background());
      }
    } else if (page == 2) {
      // One market per page: title with currency, up to six quotes, source status.
      if (!hasMarket) {
        if (row == 0) label(i18n::text(language,"market.none"),4,26,312);
      } else {
        const auto &info = stocks::markets[view.market];
        if (row == 0) {
          label(String(i18n::text(language,info.label)) + " · " + info.currency,4,0,312);
          if (!view.config.count)
            label(i18n::text(language,"status.addStock"),4,36,312);
        }
        for (int item = 0; item < view.config.count; item++) {
          int y = 26 + item * 28 - row * 74;
          if (y >= 74 || y + 21 < 0)
            continue;
          const auto &q = view.state.quotes[item];
          const uint32_t trend = q.ok ? (q.percent >= 0 ? 0x168a47u : 0xc72d42u) : screenOutput::warning();
          // Name when known (scrolls if long), otherwise the code.
          const char *name = view.names.names[item];
          label(name[0] ? name : view.config.symbols[item],4,y,104);
          label(q.valid ? String(q.price,int(info.decimals)) : "--",112,y,98);
          lcdText::draw(b,q.valid ? String(q.percent >= 0 ? "+" : "") + String(q.percent,2) + "%" : "--",
                        218,y,98,14,trend,screenOutput::background());
        }
        if (row == 2) {
          const bool yahoo = info.source == stocks::YAHOO;
          lcdText::draw(b,status(view.state,language,yahoo ? "Yahoo" : "Tencent"),4,58,312,14,
                        view.state.ok ? screenOutput::ink(0xcccccc) : screenOutput::warning(),
                        screenOutput::background());
        }
      }
    }
    screenOutput::present(b,row*74);
  }
}
} // namespace tracker
