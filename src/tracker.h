#pragma once
#include <Arduino.h>
#include <ArduinoJson.h>
#include <time.h>
#include "currency.h"
#include "stock_markets.h"
#include "ics.h"
namespace tracker {
// Per market; every enabled market is one stock page.
constexpr int MAX_STOCKS = stocks::MAX_PER_MARKET;
constexpr int STOCKS_PER_PAGE = stocks::MAX_PER_MARKET;
constexpr int MAX_CITIES = 3;
constexpr int MAX_BTC_PAGES = 3;
struct City {
  char city[64] = "Vancouver";
  double latitude = 49.24966, longitude = -123.11934;
};
struct MarketConfig {
  bool enabled = false;
  uint8_t count = 0;
  char symbols[MAX_STOCKS][12] = {};
};
// Display names per market, kept apart from Config (which is copied often) and saved with it.
constexpr int NAME_BYTES = 32;  // UTF-8 incl. terminator: ~10 CJK characters
struct MarketNames {
  char names[MAX_STOCKS][NAME_BYTES] = {};
};
struct Config {
  City cities[MAX_CITIES];
  uint8_t cityCount = 3;
  bool fahrenheit = false;
  uint16_t weatherMinutes = 15, btcSeconds = 30, stockSeconds = 120;
  MarketConfig markets[stocks::MARKET_COUNT];
  uint8_t currencyCount = 3, currencies[MAX_BTC_PAGES] = {1,6,2};
};
void factory(Config &c);
// Names default to the saved table; parseConfig fills `names` when given.
void serializeConfig(JsonObject root,const Config &c,const MarketNames *names=nullptr);
bool parseConfig(JsonObjectConst root,Config &c,bool &migrated,MarketNames *names=nullptr);
// Copies a name, cutting at a UTF-8 character boundary.
void copyName(char *out, const char *name);
struct Health {
  bool valid = false, ok = false;
  time_t fetched = 0;
  char error[48] = {};
};
struct Weather : Health {
  float temperature = 0, feels = 0, high = 0, low = 0, wind = 0;
  int humidity = 0, code = 0, utcOffset = 0;
  time_t observed = 0;
};
inline float displayTemperature(float celsius, bool fahrenheit) {
  return fahrenheit ? celsius * 1.8f + 32.0f : celsius;
}
inline const char *temperatureUnit(bool fahrenheit) {
  return fahrenheit ? "°F" : "°C";
}
struct Bitcoin : Health {
  double price = 0, percent = 0, high = 0, low = 0;
  time_t observed = 0;
};
struct Quote {
  float price = 0, change = 0, percent = 0;
  char time[20] = {};
  bool valid = false, ok = false;
};
// Market data lives outside Snapshot so drawing copies only the market on screen.
struct MarketState : Health {
  Quote quotes[MAX_STOCKS];
};
struct MarketView {
  int market = -1;
  MarketConfig config;
  MarketState state;
  MarketNames names;
};
struct Exchange : Health {
  double usdtUsd = 0;
  double rates[market::CURRENCY_COUNT] = {1,1};
  char date[11] = {};
};
// Air quality per weather city (Open-Meteo Air Quality API, CAMS). Kept outside Snapshot
// (copied often) and read with air().
struct Air : Health {
  float pm25 = 0, pm10 = 0, o3 = 0, no2 = 0, so2 = 0, co = 0, uv = 0;  // current, ug/m3
  uint16_t aqi[3] = {0xffff, 0xffff, 0xffff};                          // US, EU, CN
  uint8_t primary[3] = {255, 255, 255};
  uint16_t forecast[3][24] = {};  // per standard, hour 0 = the current hour
  time_t observed = 0;
};
struct AirSettings {
  uint8_t standard = 0;  // airQuality::Standard; 0 = CN for Chinese, US otherwise
  uint8_t alert = 0;     // 0 off, else warn when the first city reaches this level (1-5)
};
// Subscribed calendars (iCalendar / webcal URLs), fetched by the worker and kept in RAM.
constexpr int MAX_FEEDS = 3, FEED_EVENTS = 32, FEED_URL_BYTES = 400;
struct Feed {
  char name[32] = "";
  char url[FEED_URL_BYTES] = "";
  bool enabled = true;
  bool floating = false;  // show TZID times as written (feeds that label local times wrongly)
};
struct FeedConfig {
  Feed feeds[MAX_FEEDS];
  uint8_t count = 0;
  uint8_t hours = 6;  // refresh interval
};
struct FeedState : Health {
  uint16_t count = 0, seen = 0;  // kept / in the window
  char zone[40] = "";            // first TZID the feed defines
  bool zoneDiffers = false;      // its offset differs from the display zone now or in 6 months
  bool truncated = false;        // cut at 2 MB before the event list was full
};
struct Snapshot {
  Config config;
  Weather weather[MAX_CITIES];
  Bitcoin btc;
  Exchange bridge, fx;
  uint32_t version = 0;
  bool pageLimitMigrated = false;
};
void begin();
void setModules(uint16_t mask);
uint16_t moduleMask();
// True while an HTTPS request is in flight; the UI defers heavy work meanwhile.
bool busy();
// False until the data mutex exists; startup rendering must not query tracker state.
bool ready();
// The loop wraps the web server in these: beginWeb() is false while a fetch runs (the
// request then waits in the socket backlog), and a fetch waits for a request already
// being served. They never allocate at the same time.
bool beginWeb();
void endWeb();
// While true (a page transition holds transient buffers), new requests wait up to 2.5 s.
void holdFetches(bool hold);
// Stops all data fetching until released (web radio page shown).
void pauseFetches(bool pause);
// Lowest free stack (bytes) seen in the network task; 0 before it starts.
uint32_t stackFree();
Snapshot snapshot();
Config config();
// `names` (all markets) replaces the saved names; nullptr keeps them, re-matched by symbol.
bool save(const Config &config, const MarketNames *names = nullptr);
// Snapshot of every market's names (for edits that keep most of them).
void allNames(MarketNames out[stocks::MARKET_COUNT]);
// Asks the market's provider about one code; the raw answer goes to the web UI, which
// reads the name (Tencent answers in GBK, which the browser decodes).
bool lookup(int market, const char *symbol, String &body, String &error);
// Open-Meteo geocoding for the on-screen city search; `detail` gets "admin1, country".
struct Place {
  City city;
  char detail[64] = "";
};
int searchCities(const char *query, const char *language, Place *out, int max, String &error);
bool validate(const Config &config, String &error);
String statusJson();
Bitcoin converted(const Snapshot &s, int currency);
int enabledMarkets(const Config &c);
// Market id of stock page `group` (enabled markets in table order), or -1.
int marketAt(const Config &c, int group);
inline int stockPages(const Config &c) { const int n = enabledMarkets(c); return n > 0 ? n : 1; }
bool marketView(int group, MarketView &out);
// First enabled market that has symbols (single-screen dashboard).
bool firstMarket(MarketView &out);
const char *weatherLabel(int code, const char *language);
// Air quality of weather city `city`; false when it has never been fetched.
bool air(int city, Air &out);
// Bumped whenever any city's air data changes.
uint32_t airVersion();
AirSettings airSettings();
bool saveAirSettings(const AirSettings &settings);
FeedConfig feedConfig();
bool saveFeeds(const FeedConfig &config);
bool parseFeeds(JsonObjectConst in, FeedConfig &out, String &error);
void refreshFeeds();
FeedState feedState(int feed);
uint32_t feedVersion();
// Display zone (zones.h index) used to place feed events on local days.
void setDisplayZone(int index);
// Days of the month (bit 0 = firstDay) with a subscribed event.
uint32_t feedMonthMask(long firstDay, int length);
// Next events (ongoing ones first) from `today`, ordered by day and minute. Returns the count.
int feedUpcoming(long today, ics::Event *out, int max);
// Subscribed events covering `day` (starting that day or running through it).
int feedDay(long day, ics::Event *out, int max);
String feedsJson();
// /api/air: settings plus every city's values (`chinese` resolves the automatic standard).
String airJson(bool chinese);
} // namespace tracker
