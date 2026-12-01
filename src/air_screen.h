#pragma once
// Air quality page, one per weather city: index gauge with level and primary pollutant,
// pollutant bars, UV, a 24 h forecast chart and the CAMS attribution. Included by main.cpp
// (the weather page chip is tracker::airChip, the morning brief line alarmScreen::airLine).
#include "air_quality.h"

namespace airScreen {
inline airQuality::Standard standard() {
  return airQuality::resolve(tracker::airSettings().standard, !strcmp(displaySettings.language, "zh"));
}
inline int slot(airQuality::Standard s) { return s == airQuality::US ? 0 : s == airQuality::EU ? 1 : 2; }
inline const char *standardLabel(airQuality::Standard s) {
  return s == airQuality::US ? "US AQI" : s == airQuality::EU ? "EU AQI" : text("air.cnLabel");
}
inline String levelText(airQuality::Standard s, int level) {
  if (level < 0) return "--";
  char key[16];
  snprintf(key, sizeof(key), "air.%s.%d", s == airQuality::US ? "us" : s == airQuality::EU ? "eu" : "cn", level);
  return text(key);
}
// Current index of city 0..2 in the display standard; false without data.
inline bool current(int city, int &aqi, int &level, uint32_t &color) {
  tracker::Air a;
  if (!tracker::air(city, a) || !a.valid) return false;
  const auto s = standard();
  aqi = a.aqi[slot(s)];
  if (aqi == airQuality::MISSING) return false;
  level = airQuality::level(s, aqi);
  color = airQuality::color(s, level);
  return true;
}
inline void drawPage(lgfx::LGFX_Sprite &b, int group, bool vertical) {
  const int width = vertical ? 240 : 320, height = vertical ? 296 : 222;
  const uint32_t bg = screenOutput::background();
  const auto config = tracker::config();
  const int city = config.cityCount ? group % config.cityCount : 0;
  static tracker::Air a;  // ~260 bytes, kept off the loop stack
  const bool have = tracker::air(city, a) && a.valid;
  const auto s = standard();
  const int k = slot(s);
  const int aqi = have ? a.aqi[k] : airQuality::MISSING;
  const int level = airQuality::level(s, aqi);
  const uint32_t accent = airQuality::color(s, level);
  const int alert = tracker::airSettings().alert;
  const bool warn = have && alert && level >= alert;
  const String primary = have && a.primary[k] < 6
                             ? String(text("air.primary")) + " " + airQuality::pollutantNames[a.primary[k]] : String();
  // Gauge geometry.
  const int cx = vertical ? 120 : 78, cy = vertical ? 96 : 82, radius = 60;
  const float fill = aqi == airQuality::MISSING ? 0 : min(1.0f, float(aqi) / airQuality::scaleMax(s));
  // Pollutant bars: value, WHO-like scale for the bar length.
  struct Bar { const char *name; float value, scale; };
  const Bar bars[] = {{"PM2.5", a.pm25, 75}, {"PM10", a.pm10, 150}, {"O3", a.o3, 240}, {"NO2", a.no2, 200}};
  int peak = 1;
  for (int h = 0; h < 24; ++h)
    if (have && a.forecast[k][h] != airQuality::MISSING) peak = max(peak, int(a.forecast[k][h]));
  peak = max(peak, s == airQuality::EU ? 40 : 100);
  for (int offset = 0; offset < height; offset += ROW_HEIGHT) {
    tracker::rowStart(b);
    auto line = [&](const String &value, int x, int y, int w, int size, uint32_t color, bool center = false) {
      lcdText::draw(b, value, x, y - offset, w, size, screenOutput::ink(color), bg, center);
    };
    line(standardLabel(s), cx - 54, cy - 38, 108, 12, 0x8fa3bb, true);
    numbers::value(b, aqi == airQuality::MISSING ? "--" : String(aqi).c_str(), cx - 46, cy - 22 - offset, 92, 38,
                   displaySettings.weatherRegular, screenOutput::ink(accent), bg, true);
    line(levelText(s, level), cx - 58, cy + 22, 116, 14, accent, true);
    if (primary.length()) line(primary, cx - 70, cy + 42, 140, 12, 0xcccccc, true);
    // Gauge (drawn after the labels so their backgrounds do not cut it): 270-degree track and the filled part in the level colour.
    if (cy - radius - offset < ROW_HEIGHT && cy + radius - offset > 0) {
      // fillArc wants angles within 0-360: split the arc at 0 degrees.
      auto arc = [&](float from, float to, uint32_t color) {
        if (to <= 360) { b.fillArc(cx, cy - offset, radius - 9, radius, from, to, color); return; }
        b.fillArc(cx, cy - offset, radius - 9, radius, from, 360, color);
        b.fillArc(cx, cy - offset, radius - 9, radius, 0, to - 360, color);
      };
      arc(135, 405, screenOutput::surface(0x1d2b40));
      if (fill > 0) arc(135, 135 + 270 * fill, screenOutput::ink(accent));
    }
    const int right = vertical ? 12 : 160, rightW = vertical ? 216 : 152;
    line(config.cityCount ? config.cities[city].city : "--", right, vertical ? 6 : 8, rightW, 14, 0xffffff, vertical);
    if (warn) line(text("air.warning"), right, vertical ? 154 : 26, rightW, 12, 0xff5050, vertical);
    const int barTop = vertical ? 170 : 44, barGap = 19;
    for (int i = 0; i < 4; ++i) {
      const int x = vertical ? 12 + (i % 2) * 112 : right, y = vertical ? barTop + (i / 2) * 18 : barTop + i * barGap;
      const int w = vertical ? 104 : rightW;
      line(bars[i].name, x, y, 40, 12, 0x8fa3bb);
      const int trackX = x + 40, trackW = w - 40 - 34;
      if (y + 3 - offset < ROW_HEIGHT && y + 9 - offset > 0) {
        b.fillRoundRect(trackX, y + 3 - offset, trackW, 6, 3, screenOutput::surface(0x1d2b40));
        if (have && bars[i].value > 0)
          b.fillRoundRect(trackX, y + 3 - offset, max(4, int(trackW * min(1.0f, bars[i].value / bars[i].scale))), 6, 3,
                          screenOutput::ink(0x7dd3fc));
      }
      line(have && bars[i].value >= 0 ? String(bars[i].value, 0) : String("--"), x + w - 32, y, 32, 12, 0xffffff);
    }
    const int uvY = vertical ? 206 : barTop + 4 * barGap;
    line(String("UV ") + (have && a.uv >= 0 ? String(a.uv, 1) : String("--")) + "   " + text("air.unit"), right, uvY,
         rightW, 12, 0xcccccc, vertical);
    // 24 h forecast bars, coloured by level.
    const int chartTop = vertical ? 240 : 160, chartH = vertical ? 38 : 40, chartX = 12;
    const int barW = (width - 24) / 24;
    line(text("air.forecast"), chartX, chartTop - 15, 150, 12, 0x8fa3bb);
    for (int h = 0; h < 24 && have; ++h) {
      const int v = a.forecast[k][h];
      if (v == airQuality::MISSING) continue;
      const int bh = max(2, chartH * min(v, peak) / peak);
      const int y = chartTop + chartH - bh;
      if (y - offset >= ROW_HEIGHT || chartTop + chartH - offset <= 0) continue;
      b.fillRect(chartX + h * barW + 1, y - offset, barW - 2, bh,
                 screenOutput::ink(airQuality::color(s, airQuality::level(s, v))));
    }
    if (!have) line(a.error[0] ? tracker::errorText(a.error, displaySettings.language) : String(text("status.waiting")),
                    chartX, chartTop + 12, width - 24, 12, screenOutput::warning(), true);
    const int footY = chartTop + chartH + 3;
    line(text("air.now"), chartX, footY, 60, 12, 0x8fa3bb);
    line("+24h", chartX + barW * 24 - 40, footY, 40, 12, 0x8fa3bb);
    line("CAMS · Open-Meteo", chartX + 60, footY, width - 24 - 100, 12, 0x52627a, true);
    screenOutput::present(b, offset);
  }
}
}  // namespace airScreen
