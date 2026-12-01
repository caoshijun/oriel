#pragma once
// Air quality indices: levels and colours for US AQI, the European AQI (both supplied by
// Open-Meteo / CAMS) and the Chinese AQI (HJ 633-2012), which is estimated here from CAMS
// concentrations. Pure functions (host-testable).
#include <stdint.h>

namespace airQuality {
enum Standard : uint8_t { AUTO = 0, US = 1, EU = 2, CN = 3 };
enum Pollutant : uint8_t { PM25 = 0, PM10 = 1, O3 = 2, NO2 = 3, SO2 = 4, CO = 5, NO_POLLUTANT = 255 };
constexpr uint16_t MISSING = 0xffff;
static const char *const pollutantNames[] = {"PM2.5", "PM10", "O3", "NO2", "SO2", "CO"};
static const char *const standardKeys[] = {"auto", "us", "eu", "cn"};

inline Standard resolve(uint8_t standard, bool chinese) {
  return standard == US || standard == EU || standard == CN ? Standard(standard) : chinese ? CN : US;
}
// Level 0 (good) ... 5 (hazardous / extremely poor).
inline int level(Standard standard, int aqi) {
  if (aqi < 0 || aqi == MISSING) return -1;
  if (standard == EU) {
    static const int limits[] = {20, 40, 60, 80, 100};
    for (int i = 0; i < 5; ++i) if (aqi <= limits[i]) return i;
    return 5;
  }
  static const int limits[] = {50, 100, 150, 200, 300};
  for (int i = 0; i < 5; ++i) if (aqi <= limits[i]) return i;
  return 5;
}
// Screen colours (the official palettes, the darkest two lifted for a dark background).
inline uint32_t color(Standard standard, int lv) {
  static const uint32_t usColors[] = {0x00e400, 0xffff00, 0xff7e00, 0xff2a2a, 0xa855c8, 0xc0284e};
  static const uint32_t euColors[] = {0x50f0e6, 0x50ccaa, 0xf0e641, 0xff5050, 0xd0305a, 0xa346b0};
  if (lv < 0) return 0x8090a0;
  return standard == EU ? euColors[lv > 5 ? 5 : lv] : usColors[lv > 5 ? 5 : lv];
}
// Upper end of the gauge scale.
inline int scaleMax(Standard standard) { return standard == EU ? 100 : 300; }

// HJ 633-2012 individual index. Concentrations in ug/m3 except CO in mg/m3.
inline int iaqi(const float *limits, float value) {
  static const int index[] = {0, 50, 100, 150, 200, 300, 400, 500};
  if (!(value >= 0)) return -1;
  for (int i = 1; i < 8; ++i)
    if (value <= limits[i])
      return int(index[i - 1] + (index[i] - index[i - 1]) * (value - limits[i - 1]) / (limits[i] - limits[i - 1]) + 0.999f);
  return 500;
}
struct Concentrations {
  float pm25Day = -1, pm10Day = -1, so2Day = -1;  // 24 h means
  float no2 = -1, o3 = -1, co = -1;               // 1 h; CO in ug/m3 as Open-Meteo gives it
};
// Chinese AQI and its primary pollutant (only named above 50, as the standard says).
inline int chinaAqi(const Concentrations &c, uint8_t *primary = nullptr) {
  static const float pm25[] = {0, 35, 75, 115, 150, 250, 350, 500};
  static const float pm10[] = {0, 50, 150, 250, 350, 420, 500, 600};
  static const float so2[] = {0, 50, 150, 475, 800, 1600, 2100, 2620};
  static const float no2[] = {0, 100, 200, 700, 1200, 2340, 3090, 3840};
  static const float o3[] = {0, 160, 200, 300, 400, 800, 1000, 1200};
  static const float co[] = {0, 5, 10, 35, 60, 90, 120, 150};
  const int values[] = {iaqi(pm25, c.pm25Day), iaqi(pm10, c.pm10Day), iaqi(o3, c.o3),
                        iaqi(no2, c.no2), iaqi(so2, c.so2Day), iaqi(co, c.co >= 0 ? c.co / 1000 : -1)};
  int best = -1, which = NO_POLLUTANT;
  for (int i = 0; i < 6; ++i)
    if (values[i] > best) { best = values[i]; which = i; }
  if (primary) *primary = best > 50 ? uint8_t(which) : uint8_t(NO_POLLUTANT);
  return best;
}
}  // namespace airQuality
