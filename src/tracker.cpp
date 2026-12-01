#include <atomic>
#include "serial_log.h"
#include "prefs_util.h"
#include "geo_defaults.h"
#include <memory>
#include "tracker.h"
#include "modules.h"
#include "i18n.h"
#include "quote_parser.h"
#include "air_quality.h"
#include "zones.h"
#include "timezone_data.h"
#include <HTTPClient.h>
#include <Preferences.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <memory>
#include <new>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <limits>

#include "cert_bundle.h"
extern int offsetAt(time_t now, int index);
namespace tracker {
static Snapshot state;
static MarketState marketState[stocks::MARKET_COUNT];
static MarketNames marketNames[stocks::MARKET_COUNT];
static SemaphoreHandle_t mutex;
static uint32_t generation = 1;
static volatile uint16_t activeModules=modules::ALL;
void setModules(uint16_t mask){activeModules=mask;}
uint16_t moduleMask(){return activeModules;}
// Fetch kinds (slots). Weather cities 2/3 keep their historical slots 5/6.
enum Kind { WEATHER0 = 0, BTC = 1, TENCENT = 2, YAHOO_DE = 3, FX = 4, WEATHER1 = 5, WEATHER2 = 6,
            YAHOO_FR = 7, YAHOO_ES = 8, AIR0 = 9, AIR1 = 10, AIR2 = 11, CAL0 = 12, CAL1 = 13, CAL2 = 14,
            FETCH_SLOTS = 15 };
static FeedConfig feedConfigState;
static FeedState feedStates[MAX_FEEDS];
// One block of FEED_EVENTS per feed (1.8 KB), taken over from the worker's parse buffer after
// the feed's first good fetch; null until then, so devices without feeds hold nothing. Guarded
// by the mutex. feedStates[f].count > 0 implies feedEvents[f] is set.
static ics::Event *feedEvents[MAX_FEEDS] = {};
static uint32_t feedRevision = 1;
static volatile bool feedRefresh = false;
static volatile int displayZone = 0;
static Air airState[MAX_CITIES];
static uint32_t airRevision = 1;
static AirSettings airConfig;
static uint32_t nextFetch[FETCH_SLOTS] = {};
static uint8_t failures[FETCH_SLOTS] = {};
static uint8_t memoryRetries[FETCH_SLOTS] = {};  // quick retries left after running out of memory
// Network work and web requests take turns: both allocate large buffers (a TLS handshake
// ~45 KB, a settings page JSON 10-30 KB), and running them together on the two cores is
// what left a handshake without memory. `fetching` counts nested guards (the worker holds
// one for a whole slot, fetch() another); `serving` is set by the loop around the web
// server. Each side sets its own flag first, then looks at the other's.
static std::atomic<int> fetching(0);
static std::atomic<bool> serving(false);
bool busy() { return fetching.load() > 0; }
bool beginWeb() {
  serving.store(true);
  if (fetching.load() > 0) { serving.store(false); return false; }
  return true;
}
void endWeb() { serving.store(false); }
// Worker: wait for a web request that started first (it may itself fetch, e.g. a city
// search). False when it is still running after `ms`.
static bool waitForWeb(uint32_t ms) {
  for (uint32_t waited = 0; serving.load(); waited += 20) {
    if (waited >= ms) return false;
    vTaskDelay(pdMS_TO_TICKS(20));
  }
  return true;
}
static volatile bool uiHold = false, paused = false;
void holdFetches(bool hold) { uiHold = hold; }
static TaskHandle_t workerTask = nullptr;
static void worker(void *);
static void startWorker() {
  // Share CPU 0 with its idle task during expensive TLS certificate work.
  // This keeps the idle watchdog active without changing its protections.
  if (xTaskCreatePinnedToCore(worker, "market-data", 16384, nullptr, 0, &workerTask, 0) != pdPASS) {
    workerTask = nullptr;
    logOut.println("TRACKER_TASK_FAILED");
  }
}
// While paused (the radio plays or its page shows) the worker ends itself between fetches, so
// its 16 KB stack goes to the stream; it starts again, schedule intact, when the pause ends.
void pauseFetches(bool pause) {
  paused = pause;
  if (!pause && !workerTask && mutex) startWorker();
}
// One network transfer at a time: the worker holds this for a slot, and a fetch started
// elsewhere (touch-screen city search, web stock lookup) takes it for its request.
static SemaphoreHandle_t netLock = nullptr;
struct NetLock {
  bool held = false;
  NetLock() {
    if (netLock && xTaskGetCurrentTaskHandle() != workerTask) held = xSemaphoreTake(netLock, pdMS_TO_TICKS(8000)) == pdTRUE;  // then go ahead as before
  }
  ~NetLock() { if (held) xSemaphoreGive(netLock); }
};
uint32_t stackFree() { return workerTask ? uxTaskGetStackHighWaterMark(workerTask) : 0; }
// A TLS handshake peaks at roughly 45 KB, with two ~16.7 KB record buffers; starting one
// with less only fails midway with an mbedTLS allocation error. Below these the fetch
// reports "Low memory" and is retried soon.
constexpr uint32_t MIN_TLS_FREE = 65000, MIN_TLS_BLOCK = 24000;
constexpr uint32_t MIN_HTTP_FREE = 30000, MIN_HTTP_BLOCK = 8000;
struct FetchGuard {
  bool held = true;
  FetchGuard() { ++fetching; }
  ~FetchGuard() { release(); }
  void release() { if (held) { held = false; --fetching; } }
};
// mbedTLS codes that mean an allocation failed (SSL, PK, X509, MPI, ECP, cipher, MD).
static bool memoryError(const String &error) {
  if (error.startsWith("Low memory") || error.startsWith("Insufficient")) return true;
  static const char *const codes[] = {"TLS -0x7F00", "TLS -0x3F80", "TLS -0x2880", "TLS -0x0010",
                                      "TLS -0x4D80", "TLS -0x6180", "TLS -0x5180"};
  for (const char *code : codes)
    if (error.startsWith(code)) return true;
  return false;
}

bool ready() { return mutex != nullptr; }
Config config() {
  xSemaphoreTake(mutex, portMAX_DELAY);
  Config result = state.config;
  xSemaphoreGive(mutex);
  return result;
}
Snapshot snapshot() {
  xSemaphoreTake(mutex, portMAX_DELAY);
  Snapshot result = state;
  xSemaphoreGive(mutex);
  return result;
}
void copyName(char *out, const char *name) {
  size_t n = strlen(name);
  if (n >= NAME_BYTES) {
    n = NAME_BYTES - 1;
    while (n && (uint8_t(name[n]) & 0xC0) == 0x80) --n;  // don't split a character
  }
  memcpy(out, name, n);
  out[n] = 0;
}
void allNames(MarketNames out[stocks::MARKET_COUNT]) {
  memcpy(out, marketNames, sizeof(marketNames));
}
void serializeConfig(JsonObject root, const Config &c, const MarketNames *names) {
  if (!names) names = marketNames;
  root["city"] = c.cities[0].city;
  root["latitude"] = c.cities[0].latitude;
  root["longitude"] = c.cities[0].longitude;
  JsonArray cities = root.createNestedArray("cities");
  for (int i = 0; i < c.cityCount; ++i) {
    JsonObject city = cities.createNestedObject();
    city["city"] = c.cities[i].city;
    city["latitude"] = c.cities[i].latitude;
    city["longitude"] = c.cities[i].longitude;
  }
  root["fahrenheit"] = c.fahrenheit;
  root["weatherMinutes"] = c.weatherMinutes;
  root["btcSeconds"] = c.btcSeconds;
  root["stockSeconds"] = c.stockSeconds;
  JsonArray currencies=root.createNestedArray("currencies");
  for(int i=0;i<c.currencyCount;++i)currencies.add(market::currencyCodes[c.currencies[i]]);
  JsonArray markets = root.createNestedArray("markets");
  for (int m = 0; m < stocks::MARKET_COUNT; ++m) {
    JsonObject entry = markets.createNestedObject();
    entry["id"] = stocks::markets[m].id;
    entry["enabled"] = c.markets[m].enabled;
    JsonArray symbols = entry.createNestedArray("symbols");
    JsonArray labels = entry.createNestedArray("names");
    for (int i = 0; i < c.markets[m].count; ++i) {
      symbols.add(c.markets[m].symbols[i]);
      labels.add(names[m].names[i]);
    }
  }
  // Older firmware and configuration files only know the US list.
  JsonArray legacy = root.createNestedArray("symbols");
  for (int i = 0; i < c.markets[0].count; i++) legacy.add(c.markets[0].symbols[i]);
}
bool validate(const Config &c, String &error) {
  if (c.cityCount < 1 || c.cityCount > MAX_CITIES) {
    error = "Select 1 to 3 cities";
    return false;
  }
  for (int i = 0; i < c.cityCount; ++i) {
    const City &city = c.cities[i];
    if (!city.city[0] || !std::isfinite(city.latitude) ||
        !std::isfinite(city.longitude) || city.latitude < -90 ||
        city.latitude > 90 || city.longitude < -180 || city.longitude > 180) {
      error = "Invalid weather location";
      return false;
    }
    for (int j = 0; j < i; ++j)
      if (fabs(city.latitude - c.cities[j].latitude) < 0.00001 &&
          fabs(city.longitude - c.cities[j].longitude) < 0.00001) {
        error = "Duplicate weather location";
        return false;
      }
  }
  if (c.weatherMinutes < 5 || c.weatherMinutes > 180 || c.btcSeconds < 30 ||
      c.btcSeconds > 3600 || c.stockSeconds < 60 || c.stockSeconds > 3600) {
    error = "Invalid refresh interval";
    return false;
  }
  if(c.currencyCount<1 || c.currencyCount>MAX_BTC_PAGES){
    error="Select 1 to 3 currencies";return false;
  }
  for(int i=0;i<c.currencyCount;++i){
    if(c.currencies[i]>=market::CURRENCY_COUNT){error="Invalid currency";return false;}
    for(int j=0;j<i;++j)if(c.currencies[j]==c.currencies[i]){
      error="Duplicate currency";return false;
    }
  }
  for (int m = 0; m < stocks::MARKET_COUNT; ++m) {
    const MarketConfig &market = c.markets[m];
    if (market.count > MAX_STOCKS) {
      error = String("Maximum 6 stocks per market: ") + stocks::markets[m].id;
      return false;
    }
    for (int i = 0; i < market.count; i++) {
      if (!stocks::valid(m, market.symbols[i])) {
        error = String("Invalid stock symbol: ") + stocks::markets[m].id + " " + market.symbols[i];
        return false;
      }
      for (int j = 0; j < i; j++)
        if (!strcmp(market.symbols[i], market.symbols[j])) {
          error = String("Duplicate stock symbol: ") + market.symbols[i];
          return false;
        }
    }
  }
  return true;
}
static bool sameMarket(const MarketConfig &a, const MarketConfig &b) {
  if (a.enabled != b.enabled || a.count != b.count) return false;
  for (int i = 0; i < a.count; ++i)
    if (strcmp(a.symbols[i], b.symbols[i])) return false;
  return true;
}
bool save(const Config &c, const MarketNames *names) {
  String error;
  if (!validate(c, error))
    return false;
  // Without new names, keep each saved name with its symbol (lists may be reordered).
  // Heap, not static: 1.5 KB needed only while saving.
  std::unique_ptr<MarketNames[]> nextNames(new (std::nothrow) MarketNames[stocks::MARKET_COUNT]);
  std::unique_ptr<Air[]> preservedAirs(new (std::nothrow) Air[MAX_CITIES]);
  if (!nextNames || !preservedAirs) return false;
  MarketNames *next = nextNames.get();
  if (names) memcpy(next, names, sizeof(MarketNames) * stocks::MARKET_COUNT);
  else {
    for (int m = 0; m < stocks::MARKET_COUNT; ++m) {
      next[m] = MarketNames();
      for (int i = 0; i < c.markets[m].count; ++i)
        for (int j = 0; j < state.config.markets[m].count; ++j)
          if (!strcmp(c.markets[m].symbols[i], state.config.markets[m].symbols[j])) {
            memcpy(next[m].names[i], marketNames[m].names[j], NAME_BYTES);
            break;
          }
    }
  }
  DynamicJsonDocument doc(8192);
  serializeConfig(doc.to<JsonObject>(), c, next);
  if (doc.overflowed()) return false;
  String json;
  serializeJson(doc, json);
  if (json.length() > 3900) return false;  // NVS string limit
  Preferences prefs;
  if (!prefs.begin("tracker", false))
    return false;
  bool stored = prefs.putString("config", json) == json.length();
  prefs.end();
  if (!stored)
    return false;
  xSemaphoreTake(mutex, portMAX_DELAY);
  Weather preserved[MAX_CITIES];
  Air *preservedAir = preservedAirs.get();  // heap: 3 x ~260 bytes off the caller's stack
  for (int i = 0; i < c.cityCount; ++i) {
    for (int j = 0; j < state.config.cityCount; ++j) {
      if (fabs(c.cities[i].latitude - state.config.cities[j].latitude) < 0.00001 &&
          fabs(c.cities[i].longitude - state.config.cities[j].longitude) < 0.00001) {
        preserved[i] = state.weather[j];
        preservedAir[i] = airState[j];
        break;
      }
    }
  }
  const Config &old = state.config;
  bool reschedule = old.cityCount != c.cityCount || old.weatherMinutes != c.weatherMinutes ||
                    old.btcSeconds != c.btcSeconds || old.stockSeconds != c.stockSeconds ||
                    old.currencyCount != c.currencyCount;
  for (int i = 0; i < c.cityCount && !reschedule; ++i)
    reschedule = c.cities[i].latitude != old.cities[i].latitude ||
                 c.cities[i].longitude != old.cities[i].longitude;
  for (int i = 0; i < c.currencyCount && !reschedule; ++i)
    reschedule = c.currencies[i] != old.currencies[i];
  // Keep quotes of symbols that stay in the same market.
  for (int m = 0; m < stocks::MARKET_COUNT; ++m) {
    if (sameMarket(old.markets[m], c.markets[m])) continue;
    reschedule = true;
    MarketState next;
    for (int i = 0; i < c.markets[m].count; ++i)
      for (int j = 0; j < old.markets[m].count; ++j)
        if (!strcmp(c.markets[m].symbols[i], old.markets[m].symbols[j])) {
          next.quotes[i] = marketState[m].quotes[j];
          break;
        }
    static_cast<Health &>(next) = static_cast<const Health &>(marketState[m]);
    marketState[m] = next;
  }
  state.config = c;
  memcpy(marketNames, next, sizeof(marketNames));
  memcpy(state.weather, preserved, sizeof(preserved));
  for (int i = 0; i < MAX_CITIES; ++i) airState[i] = preservedAir[i];
  ++airRevision;
  if (reschedule) ++generation;
  ++state.version;
  xSemaphoreGive(mutex);
  return true;
}
static void setSymbols(MarketConfig &market, const char *list) {
  market.count = 0;
  memset(market.symbols, 0, sizeof(market.symbols));
  while (*list && market.count < MAX_STOCKS) {
    const char *end = strchr(list, ',');
    const size_t n = end ? size_t(end - list) : strlen(list);
    if (n && n < sizeof(market.symbols[0])) {
      memcpy(market.symbols[market.count], list, n);
      market.symbols[market.count++][n] = 0;
    }
    if (!end) break;
    list = end + 1;
  }
}
void factory(Config &c){
 c=Config();
 // One city until geo_locate.h replaces it with the one the public IP address points to.
 c.cityCount=1;strlcpy(c.cities[0].city,geoLocate::PLACEHOLDER_CITY,sizeof(c.cities[0].city));
 c.cities[0].latitude=geoLocate::PLACEHOLDER_LATITUDE;c.cities[0].longitude=geoLocate::PLACEHOLDER_LONGITUDE;
 c.weatherMinutes=15;c.btcSeconds=30;c.stockSeconds=120;
 // Only the US market is on by default; the others are pre-filled for one-tap enabling.
 for (int m = 0; m < stocks::MARKET_COUNT; ++m) {
   setSymbols(c.markets[m], stocks::markets[m].defaults);
   c.markets[m].enabled = m == 0;
 }
}
static void parseNames(JsonArrayConst list, int count, MarketNames &names) {
  names = MarketNames();
  for (int i = 0; i < count && i < int(list.size()); i++) copyName(names.names[i], list[i] | "");
}
static void parseSymbols(JsonArrayConst list, MarketConfig &market, bool &migrated) {
  migrated |= list.size() > MAX_STOCKS;
  market.count = min(int(list.size()), MAX_STOCKS);
  memset(market.symbols, 0, sizeof(market.symbols));
  for (int i = 0; i < market.count; i++)
    strlcpy(market.symbols[i], list[i] | "", sizeof(market.symbols[i]));
}
bool parseConfig(JsonObjectConst doc,Config &c,bool &migrated,MarketNames *names) {
  migrated=false;
  factory(c);
  if (names) for (int m = 0; m < stocks::MARKET_COUNT; ++m) names[m] = MarketNames();
  JsonArrayConst cities = doc["cities"].as<JsonArrayConst>();
  if (!cities.isNull()) {
    if (cities.size() < 1) return false;
    migrated = cities.size()>MAX_CITIES;
    c.cityCount = min(int(cities.size()),MAX_CITIES);
    for (int i = 0; i < c.cityCount; ++i) {
      strlcpy(c.cities[i].city, cities[i]["city"] | "", sizeof(c.cities[i].city));
      c.cities[i].latitude = cities[i]["latitude"] | 999.0;
      c.cities[i].longitude = cities[i]["longitude"] | 999.0;
    }
  } else {
    // Migrate existing single-city settings.
    c.cityCount=1;
    strlcpy(c.cities[0].city, doc["city"] | "White Rock, BC", sizeof(c.cities[0].city));
    c.cities[0].latitude = doc["latitude"] | 49.02049;
    c.cities[0].longitude = doc["longitude"] | -122.79507;
  }
  c.fahrenheit = doc["fahrenheit"] | false;
  c.weatherMinutes = doc["weatherMinutes"] | 15;
  c.btcSeconds = doc["btcSeconds"] | 30;
  c.stockSeconds = doc["stockSeconds"] | 120;
  if(!doc.containsKey("currencies")){c.currencyCount=1;c.currencies[0]=0;}
  JsonArrayConst currencies=doc["currencies"].as<JsonArrayConst>();
  if(!currencies.isNull()){
    if(currencies.size()<1)return false;
    migrated |= currencies.size()>MAX_BTC_PAGES;
    c.currencyCount=min(int(currencies.size()),MAX_BTC_PAGES);
    for(int i=0;i<c.currencyCount;++i){
      int value=market::currencyIndex(currencies[i].as<const char*>());
      if(value<0)return false;
      c.currencies[i]=value;
    }
  }
  JsonArrayConst markets = doc["markets"].as<JsonArrayConst>();
  if (!markets.isNull()) {
    for (JsonObjectConst entry : markets) {
      const int m = stocks::index(entry["id"] | "");
      if (m < 0) continue;  // a market from newer firmware
      c.markets[m].enabled = entry["enabled"] | false;
      JsonArrayConst symbols = entry["symbols"].as<JsonArrayConst>();
      if (!symbols.isNull()) parseSymbols(symbols, c.markets[m], migrated);
      if (names) parseNames(entry["names"].as<JsonArrayConst>(), c.markets[m].count, names[m]);
    }
  } else {
    // Settings from before markets existed: the stock list was US only.
    JsonArrayConst legacy = doc["symbols"].as<JsonArrayConst>();
    if (!legacy.isNull()) parseSymbols(legacy, c.markets[0], migrated);
    c.markets[0].enabled = true;
  }
  String error;
  return validate(c,error);
}
int enabledMarkets(const Config &c) {
  int n = 0;
  for (int m = 0; m < stocks::MARKET_COUNT; ++m) n += c.markets[m].enabled;
  return n;
}
int marketAt(const Config &c, int group) {
  const int n = enabledMarkets(c);
  if (!n) return -1;
  group = ((group % n) + n) % n;
  for (int m = 0; m < stocks::MARKET_COUNT; ++m)
    if (c.markets[m].enabled && !group--) return m;
  return -1;
}
bool marketView(int group, MarketView &out) {
  xSemaphoreTake(mutex, portMAX_DELAY);
  const int m = marketAt(state.config, group);
  if (m >= 0) {
    out.market = m;
    out.config = state.config.markets[m];
    out.state = marketState[m];
    out.names = marketNames[m];
  }
  xSemaphoreGive(mutex);
  return m >= 0;
}
bool firstMarket(MarketView &out) {
  xSemaphoreTake(mutex, portMAX_DELAY);
  int found = -1;
  for (int m = 0; m < stocks::MARKET_COUNT && found < 0; ++m)
    if (state.config.markets[m].enabled && state.config.markets[m].count) found = m;
  if (found >= 0) {
    out.market = found;
    out.config = state.config.markets[found];
    out.state = marketState[found];
    out.names = marketNames[found];
  }
  xSemaphoreGive(mutex);
  return found >= 0;
}
static void load() {
  factory(state.config);
  Preferences p;
  if (!openSaved(p, "tracker"))
    return;
  // isKey first: getString() logs an error for a key never saved (defaults in use).
  String json = p.isKey("config") ? p.getString("config", "") : String();
  const String feedsText = p.isKey("feeds") ? p.getString("feeds", "") : String();
  airConfig.standard = p.getUChar("airStd", 0);
  airConfig.alert = p.getUChar("airAlert", 0);
  if (airConfig.standard > 3) airConfig.standard = 0;
  if (airConfig.alert > 5) airConfig.alert = 0;
  p.end();
  if (!feedsText.isEmpty()) {
    DynamicJsonDocument feedsDoc(3072);
    String feedError;
    if (!deserializeJson(feedsDoc, feedsText)) parseFeeds(feedsDoc.as<JsonObjectConst>(), feedConfigState, feedError);
  }
  if (json.isEmpty())
    return;
  DynamicJsonDocument doc(8192);
  if (deserializeJson(doc, json))
    return;
  Config config;
  bool migrated;
  if (parseConfig(doc.as<JsonObjectConst>(),config,migrated,marketNames)) {
    state.config=config;
    state.pageLimitMigrated=migrated;
    if (migrated) save(config);
  }
}
static bool fetch(const String &url, String &body, String &error) {
  const bool secure = url.startsWith("https://");
  NetLock lock;      // waits for a worker transfer when called from the loop
  FetchGuard guard;  // before measuring: no new web request may start from here on
  const uint32_t freeBefore = ESP.getFreeHeap(), largestBefore = ESP.getMaxAllocHeap();
  if (freeBefore < (secure ? MIN_TLS_FREE : MIN_HTTP_FREE) ||
      largestBefore < (secure ? MIN_TLS_BLOCK : MIN_HTTP_BLOCK)) {
    char message[48];
    snprintf(message, sizeof(message), "Low memory %uK/%uK", unsigned(freeBefore / 1024),
             unsigned(largestBefore / 1024));
    error = message;
    return false;
  }
  // Plain HTTP where the provider allows it: no TLS handshake, about 40 KB less heap.
  std::unique_ptr<WiFiClient> client;
  WiFiClientSecure *tls = nullptr;
  const bool weatherRequest = url.indexOf("api.open-meteo.com/") > 0;
  if (secure) {
    tls = new (std::nothrow) WiFiClientSecure;
    if (tls) {
      tls->setCACertBundle(certBundle);
      tls->setHandshakeTimeout(weatherRequest ? 18 : 12);
    }
    client.reset(tls);
  } else {
    client.reset(new (std::nothrow) WiFiClient);
  }
  if (!client) {
    error = "Insufficient client memory";
    return false;
  }
  client->setTimeout(5);
  HTTPClient http;
  http.useHTTP10(true);
  http.setConnectTimeout(weatherRequest ? 9000 : 5000);
  http.setTimeout(5000);
  // Yahoo rejects unknown agents; a browser-style agent is accepted by every provider here.
  http.setUserAgent("Mozilla/5.0 (compatible; Oriel/1.6)");
  if (!http.begin(*client, url)) {
    error = "HTTP initialization failed";
    return false;
  }
  const uint32_t started = millis();
  int status = http.GET();
  if (secure)
    PERF_LOG("TLS_HEAP host=%s before=%u/%u after=%u/%u status=%d\n", url.substring(8, url.indexOf('/', 8)).c_str(),
                  unsigned(freeBefore), unsigned(largestBefore), unsigned(ESP.getFreeHeap()),
                  unsigned(ESP.getMaxAllocHeap()), status);
  if (status != 200) {
    error = "HTTP " + String(status);
    if(status<0){
      char detail[128]={};
      const int code=tls?tls->lastError(detail,sizeof(detail)):0;
      // Keep the mbedTLS code and the memory seen before the handshake for the web UI.
      char message[48];
      if(code)snprintf(message,sizeof(message),"TLS -0x%04X %uK/%uK",unsigned(-code),
                       unsigned(freeBefore/1024),unsigned(largestBefore/1024));
      else snprintf(message,sizeof(message),"Connect failed %uK/%uK",
                    unsigned(freeBefore/1024),unsigned(largestBefore/1024));
      error=message;
      const int hostEnd = url.indexOf('/', 8);
      logOut.printf("TRACKER_TLS host=%s code=%d elapsed=%lu ms detail=%s RSSI=%ld heap=%u largest=%u\n",
                    url.substring(8, hostEnd).c_str(), status, millis()-started, detail,
                    long(WiFi.RSSI()), ESP.getFreeHeap(), ESP.getMaxAllocHeap());
    }
    http.end();
    return false;
  }
  int remaining = http.getSize();
  if (remaining > 16384) {
    error = "Response too large";
    http.end();
    return false;
  }
  if (!body.reserve(remaining > 0 ? remaining : 2048)) {
    error = "Insufficient response memory";
    http.end();
    return false;
  }
  WiFiClient *stream = http.getStreamPtr();
  uint32_t lastRead = millis();
  char buffer[256];
  while ((http.connected() || stream->available()) && remaining != 0) {
    int available = stream->available();
    if (available < 0) {
      error = "TLS read failed";
      http.end();
      return false;
    }
    if (available > 0) {
      size_t count = min(available, int(sizeof(buffer)));
      if (remaining > 0)
        count = min(count, size_t(remaining));
      int n = stream->readBytes(buffer, count);
      if (n > 0) {
        if (body.length() + n > 16384) {
          error = "Response too large";
          http.end();
          return false;
        }
        if (!body.concat(buffer, n)) {
          error = "Insufficient response memory";
          http.end();
          return false;
        }
        if (remaining > 0)
          remaining -= n;
        lastRead = millis();
      }
    }
    if (millis() - lastRead > 5000 || millis() - started > 30000) {
        error = "Read timeout";
        http.end();
        return false;
    }
    if (available == 0) vTaskDelay(1);
    else taskYIELD();
  }
  bool complete = remaining <= 0 && !body.isEmpty();
  http.end();
  if (!complete)
    error = "Incomplete response";
  return complete;
}
static bool number(JsonVariantConst v, double &out) {
  if (v.isNull())
    return false;
  if (v.is<const char *>())
    return numeric(v.as<const char *>(), out);
  if (!v.is<double>()) return false;
  out = v.as<double>();
  return std::isfinite(out);
}
static bool weather(const City &c, Weather &out, String &error) {
  String body;
  String url =
      "http://api.open-meteo.com/v1/forecast?latitude=" +
      String(c.latitude, 5) + "&longitude=" + String(c.longitude, 5) +
      "&current=temperature_2m,apparent_temperature,relative_humidity_2m,"
      "weather_code,wind_speed_10m&daily=temperature_2m_max,temperature_2m_min&"
      "forecast_days=1&timeformat=unixtime&timezone=auto&temperature_unit=celsius";
  if (!fetch(url, body, error))
    return false;
  DynamicJsonDocument doc(4096);
  if (deserializeJson(doc, body)) {
    error = "Invalid weather response";
    return false;
  }
  JsonObject current = doc["current"];
  JsonObject daily = doc["daily"];
  double t, feels, high, low, wind, humidity, code;
  if (!number(current["temperature_2m"], t) ||
      !number(current["apparent_temperature"], feels) ||
      !number(daily["temperature_2m_max"][0], high) ||
      !number(daily["temperature_2m_min"][0], low) ||
      !number(current["wind_speed_10m"], wind) ||
      !number(current["relative_humidity_2m"], humidity) ||
      !number(current["weather_code"], code) || !current["time"].is<long>()) {
    error = "Weather fields missing";
    return false;
  }
  out.temperature = t;
  out.feels = feels;
  out.high = high;
  out.low = low;
  out.wind = wind;
  out.humidity = humidity;
  out.code = code;
  out.observed = current["time"].as<time_t>();
  out.utcOffset = doc["utc_offset_seconds"] | 0;
  return true;
}
// Open-Meteo Air Quality (CAMS): current values plus 24 h of history and 24 h of forecast,
// so the Chinese index can use 24 h means and its forecast can roll them forward.
static bool airHttps = false;  // set once plain HTTP has failed and HTTPS worked
static bool airQualityFetch(const City &c, Air &out, String &error) {
  String body;
  const String query =
      "air-quality-api.open-meteo.com/v1/air-quality?latitude=" + String(c.latitude, 4) +
      "&longitude=" + String(c.longitude, 4) +
      "&current=us_aqi,european_aqi,pm2_5,pm10,nitrogen_dioxide,ozone,carbon_monoxide,"
      "sulphur_dioxide,uv_index,us_aqi_pm2_5,us_aqi_pm10,us_aqi_nitrogen_dioxide,us_aqi_ozone,"
      "us_aqi_sulphur_dioxide,us_aqi_carbon_monoxide,european_aqi_pm2_5,european_aqi_pm10,"
      "european_aqi_nitrogen_dioxide,european_aqi_ozone,european_aqi_sulphur_dioxide"
      "&hourly=us_aqi,european_aqi,pm2_5,pm10,nitrogen_dioxide,ozone,carbon_monoxide,sulphur_dioxide"
      "&past_hours=24&forecast_hours=24&timeformat=unixtime&timezone=GMT";
  bool ok = false;
  if (!airHttps) ok = fetch("http://" + query, body, error);
  if (!ok) {
    String secureError;
    body = "";
    if (fetch("https://" + query, body, secureError)) {
      ok = true;
      if (!airHttps) logOut.printf("AIR_HTTPS fallback after: %s\n", error.c_str());
      airHttps = true;
    } else if (airHttps || error.isEmpty()) {
      error = secureError;
    }
  }
  if (!ok) return false;
  StaticJsonDocument<256> filter;
  filter["current"] = true;
  filter["hourly"] = true;
  DynamicJsonDocument doc(12288);
  if (deserializeJson(doc, body, DeserializationOption::Filter(filter))) {
    error = "Invalid air response";
    return false;
  }
  body = String();
  JsonObjectConst current = doc["current"], hourly = doc["hourly"];
  JsonArrayConst times = hourly["time"];
  if (current.isNull() || times.isNull() || !current["time"].is<long>()) {
    error = "Air fields missing";
    return false;
  }
  const time_t now = current["time"].as<time_t>();
  const int n = times.size();
  int at = -1;
  for (int i = 0; i < n; ++i) {
    const time_t t = times[i].as<time_t>();
    if (t <= now && now < t + 3600) { at = i; break; }
  }
  if (at < 0) {
    error = "Air hours missing";
    return false;
  }
  auto value = [](JsonVariantConst v, float fallback = -1) {
    double out;
    return number(v, out) ? float(out) : fallback;
  };
  out.pm25 = value(current["pm2_5"]);
  out.pm10 = value(current["pm10"]);
  out.o3 = value(current["ozone"]);
  out.no2 = value(current["nitrogen_dioxide"]);
  out.so2 = value(current["sulphur_dioxide"]);
  out.co = value(current["carbon_monoxide"]);
  out.uv = value(current["uv_index"]);
  out.observed = now;
  auto index = [](float v) { return v >= 0 ? uint16_t(v + 0.5f) : airQuality::MISSING; };
  out.aqi[0] = index(value(current["us_aqi"]));
  out.aqi[1] = index(value(current["european_aqi"]));
  // Primary pollutant: the highest sub-index, named only when the index is above "good".
  auto primary = [&](const char *const *keys, int count, int good) {
    float best = -1;
    uint8_t which = airQuality::NO_POLLUTANT;
    static const uint8_t ids[] = {airQuality::PM25, airQuality::PM10, airQuality::NO2,
                                  airQuality::O3, airQuality::SO2, airQuality::CO};
    for (int i = 0; i < count; ++i) {
      const float v = value(current[keys[i]]);
      if (v > best) { best = v; which = ids[i]; }
    }
    return best > good ? which : uint8_t(airQuality::NO_POLLUTANT);
  };
  static const char *const usKeys[] = {"us_aqi_pm2_5", "us_aqi_pm10", "us_aqi_nitrogen_dioxide",
                                       "us_aqi_ozone", "us_aqi_sulphur_dioxide", "us_aqi_carbon_monoxide"};
  static const char *const euKeys[] = {"european_aqi_pm2_5", "european_aqi_pm10", "european_aqi_nitrogen_dioxide",
                                       "european_aqi_ozone", "european_aqi_sulphur_dioxide"};
  out.primary[0] = primary(usKeys, 6, 50);
  out.primary[1] = primary(euKeys, 5, 20);
  // Chinese index (estimated): 24 h means of PM2.5 / PM10 / SO2 ending at hour i.
  JsonArrayConst pm25 = hourly["pm2_5"], pm10 = hourly["pm10"], so2 = hourly["sulphur_dioxide"];
  JsonArrayConst no2 = hourly["nitrogen_dioxide"], o3 = hourly["ozone"], co = hourly["carbon_monoxide"];
  auto mean = [&](JsonArrayConst list, int end) {
    float sum = 0;
    int count = 0;
    for (int i = max(0, end - 23); i <= end && i < n; ++i) {
      const float v = value(list[i]);
      if (v >= 0) { sum += v; ++count; }
    }
    return count >= 12 ? sum / count : -1.0f;
  };
  auto china = [&](int i, bool live, uint8_t *main) {
    airQuality::Concentrations c;
    c.pm25Day = mean(pm25, i);
    c.pm10Day = mean(pm10, i);
    c.so2Day = mean(so2, i);
    c.no2 = live ? out.no2 : value(no2[i]);
    c.o3 = live ? out.o3 : value(o3[i]);
    c.co = live ? out.co : value(co[i]);
    const int aqi = airQuality::chinaAqi(c, main);
    return aqi >= 0 ? uint16_t(aqi) : airQuality::MISSING;
  };
  out.aqi[2] = china(at, true, &out.primary[2]);
  JsonArrayConst us = hourly["us_aqi"], eu = hourly["european_aqi"];
  for (int h = 0; h < 24; ++h) {
    const int i = at + h;
    if (i >= n) {
      for (int s = 0; s < 3; ++s) out.forecast[s][h] = airQuality::MISSING;
      continue;
    }
    out.forecast[0][h] = h ? index(value(us[i])) : out.aqi[0];
    out.forecast[1][h] = h ? index(value(eu[i])) : out.aqi[1];
    out.forecast[2][h] = h ? china(i, false, nullptr) : out.aqi[2];
  }
  if (out.aqi[0] == airQuality::MISSING && out.aqi[1] == airQuality::MISSING && out.aqi[2] == airQuality::MISSING) {
    error = "Air fields missing";
    return false;
  }
  return true;
}
// ---- Subscribed calendars ------------------------------------------------------------
static void healthJson(JsonObject obj, const Health &h);
static ics::Event *calendarParsed = nullptr;  // the worker's parse buffer, only while fetching a feed
static int displayOffsetAt(int64_t utc) { return offsetAt(time_t(utc), displayZone); }
static bool namedZoneOffset(const char *tzid, int64_t utc, int &minutes) {
  const int index = zoneIndex(tzid);
  if (index < 0) return false;
  minutes = offsetAt(time_t(utc), index);
  return true;
}
static long localToday() {
  const time_t now = time(nullptr);
  const int64_t local = int64_t(now) + int64_t(offsetAt(now, displayZone)) * 60;
  return long(local / 86400);
}
bool parseFeeds(JsonObjectConst in, FeedConfig &out, String &error) {
  FeedConfig next;
  const int hours = in["hours"] | 6;
  if (hours < 1 || hours > 48) { error = "Invalid feed interval"; return false; }
  next.hours = hours;
  JsonArrayConst list = in["feeds"];
  if (list.size() > MAX_FEEDS) { error = "Too many calendar feeds"; return false; }
  for (JsonObjectConst row : list) {
    Feed &f = next.feeds[next.count];
    const char *name = row["name"] | "", *url = row["url"] | "";
    String link = url;
    link.trim();
    if (link.startsWith("webcal://")) link = "https://" + link.substring(9);
    else if (link.startsWith("webcals://")) link = "https://" + link.substring(10);
    if (!(link.startsWith("https://") || link.startsWith("http://")) || link.length() < 12 ||
        link.length() >= FEED_URL_BYTES) { error = "Invalid calendar feed URL"; return false; }
    if (strlen(name) >= sizeof(f.name)) { error = "Calendar feed name too long"; return false; }
    copyName(f.name, *name ? name : "Calendar");
    strlcpy(f.url, link.c_str(), sizeof(f.url));
    f.enabled = row["enabled"] | true;
    f.floating = row["floating"] | false;
    ++next.count;
  }
  out = next;
  return true;
}
static void writeFeeds(JsonObject out, const FeedConfig &c) {
  out["hours"] = c.hours;
  JsonArray list = out.createNestedArray("feeds");
  for (int i = 0; i < c.count; ++i) {
    JsonObject row = list.createNestedObject();
    row["name"] = c.feeds[i].name;
    row["url"] = c.feeds[i].url;
    row["enabled"] = c.feeds[i].enabled;
    row["floating"] = c.feeds[i].floating;
  }
}
FeedConfig feedConfig() {
  xSemaphoreTake(mutex, portMAX_DELAY);
  FeedConfig out = feedConfigState;
  xSemaphoreGive(mutex);
  return out;
}
bool saveFeeds(const FeedConfig &c) {
  DynamicJsonDocument doc(3072);
  writeFeeds(doc.to<JsonObject>(), c);
  String json;
  serializeJson(doc, json);
  Preferences p;
  if (!p.begin("tracker", false)) return false;
  const bool ok = p.putString("feeds", json) == json.length();
  p.end();
  if (!ok) return false;
  // Keep the events of feeds whose URL and options did not change: their blocks move to
  // the feed's new position.
  std::unique_ptr<FeedState[]> states(new (std::nothrow) FeedState[MAX_FEEDS]);
  ics::Event *moved[MAX_FEEDS] = {};
  xSemaphoreTake(mutex, portMAX_DELAY);
  if (!states) {  // settings are stored; drop the old events instead
    for (int i = 0; i < MAX_FEEDS; ++i) {
      feedStates[i] = FeedState();
      delete[] feedEvents[i];
      feedEvents[i] = nullptr;
    }
    feedConfigState = c;
    ++feedRevision;
    feedRefresh = true;
    xSemaphoreGive(mutex);
    return true;
  }
  for (int i = 0; i < c.count; ++i)
    for (int j = 0; j < feedConfigState.count; ++j)
      if (!strcmp(c.feeds[i].url, feedConfigState.feeds[j].url) && c.feeds[i].floating == feedConfigState.feeds[j].floating) {
        // A block moves once; a second feed with the same URL starts empty and refetches.
        if (!feedEvents[j] && feedStates[j].count) continue;
        states[i] = feedStates[j];
        moved[i] = feedEvents[j];
        feedEvents[j] = nullptr;
        if (moved[i]) for (int k = 0; k < FEED_EVENTS; ++k) moved[i][k].feed = i;
        break;
      }
  for (int i = 0; i < MAX_FEEDS; ++i) {
    feedStates[i] = states[i];
    delete[] feedEvents[i];  // feeds that were removed or changed
    feedEvents[i] = moved[i];
  }
  feedConfigState = c;
  ++feedRevision;
  feedRefresh = true;
  xSemaphoreGive(mutex);
  return true;
}
void refreshFeeds() { feedRefresh = true; }
FeedState feedState(int feed) {
  xSemaphoreTake(mutex, portMAX_DELAY);
  FeedState out = feed >= 0 && feed < MAX_FEEDS ? feedStates[feed] : FeedState();
  xSemaphoreGive(mutex);
  return out;
}
uint32_t feedVersion() { return feedRevision; }
void setDisplayZone(int index) {
  if (index == displayZone) return;
  displayZone = index;
  feedRefresh = true;  // events were placed on days of the old zone
}
uint32_t feedMonthMask(long firstDay, int length) {
  uint32_t mask = 0;
  xSemaphoreTake(mutex, portMAX_DELAY);
  for (int f = 0; f < feedConfigState.count; ++f) {
    if (!feedConfigState.feeds[f].enabled) continue;
    for (int i = 0; feedEvents[f] && i < feedStates[f].count; ++i) {
      const ics::Event &e = feedEvents[f][i];
      for (int d = 0; d < e.span; ++d) {
        const long day = e.day + d - firstDay;
        if (day >= 0 && day < length) mask |= 1u << day;
      }
    }
  }
  xSemaphoreGive(mutex);
  return mask;
}
int feedUpcoming(long today, ics::Event *out, int max) {
  int n = 0;
  xSemaphoreTake(mutex, portMAX_DELAY);
  for (int f = 0; f < feedConfigState.count; ++f) {
    if (!feedConfigState.feeds[f].enabled) continue;
    for (int i = 0; feedEvents[f] && i < feedStates[f].count; ++i) {
      ics::Event e = feedEvents[f][i];
      if (e.day + e.span - 1 < today) continue;
      if (e.day < today) { e.span -= today - e.day; e.day = today; e.minute = -1; }  // ongoing
      int at = n;
      while (at > 0 && (out[at - 1].day > e.day || (out[at - 1].day == e.day && out[at - 1].minute > e.minute))) --at;
      if (at >= max) continue;
      for (int j = (n < max ? n : max - 1); j > at; --j) out[j] = out[j - 1];
      out[at] = e;
      if (n < max) ++n;
    }
  }
  xSemaphoreGive(mutex);
  return n;
}
int feedDay(long day, ics::Event *out, int max) {
  int n = 0;
  xSemaphoreTake(mutex, portMAX_DELAY);
  for (int f = 0; f < feedConfigState.count && n < max; ++f) {
    if (!feedConfigState.feeds[f].enabled) continue;
    for (int i = 0; feedEvents[f] && i < feedStates[f].count && n < max; ++i) {
      const ics::Event &e = feedEvents[f][i];
      if (day < e.day || day > e.day + e.span - 1) continue;
      int at = n;
      while (at > 0 && out[at - 1].minute > e.minute) --at;
      for (int j = n; j > at; --j) out[j] = out[j - 1];
      out[at] = e;
      ++n;
    }
  }
  xSemaphoreGive(mutex);
  return n;
}
int searchCities(const char *query, const char *language, Place *out, int max, String &error) {
  String encoded;
  for (const char *p = query; *p; ++p) {
    const uint8_t c = *p;
    if (isalnum(c) || c == '-' || c == '.' || c == '_') encoded += char(c);
    else { char hex[4]; snprintf(hex, sizeof(hex), "%%%02X", c); encoded += hex; }
  }
  const String path = "geocoding-api.open-meteo.com/v1/search?count=" + String(max) + "&format=json&language=" +
                      String(language) + "&name=" + encoded;
  String body;
  if (!fetch("http://" + path, body, error)) {
    body = "";
    String secure;
    if (!fetch("https://" + path, body, secure)) return -1;
  }
  StaticJsonDocument<256> filter;
  JsonObject item = filter["results"].createNestedObject();
  for (const char *key : {"name", "admin1", "country", "latitude", "longitude"}) item[key] = true;
  DynamicJsonDocument doc(6144);
  if (deserializeJson(doc, body, DeserializationOption::Filter(filter))) { error = "Invalid geocoding response"; return -1; }
  int n = 0;
  for (JsonObjectConst r : doc["results"].as<JsonArrayConst>()) {
    if (n >= max) break;
    Place &p = out[n];
    p = Place();
    copyName(p.city.city, r["name"] | "");
    p.city.latitude = r["latitude"] | 0.0;
    p.city.longitude = r["longitude"] | 0.0;
    String detail = r["admin1"] | "";
    const char *country = r["country"] | "";
    if (*country) detail += detail.length() ? String(", ") + country : String(country);
    copyName(p.detail, detail.c_str());
    if (p.city.city[0]) ++n;
  }
  return n;
}
String feedsJson() {
  const FeedConfig c = feedConfig();
  DynamicJsonDocument doc(12288);
  writeFeeds(doc.to<JsonObject>(), c);
  JsonArray rows = doc["feeds"];
  for (int i = 0; i < c.count; ++i) {
    const FeedState s = feedState(i);
    JsonObject row = rows[i];
    healthJson(row, s);
    row["count"] = s.count;
    row["seen"] = s.seen;
    row["zone"] = s.zone;
    row["zoneDiffers"] = s.zoneDiffers;
    row["truncated"] = s.truncated;
  }
  doc["max"] = MAX_FEEDS;
  doc["displayZone"] = zones[displayZone].id;
  std::unique_ptr<ics::Event[]> upcoming(new (std::nothrow) ics::Event[20]);
  const long today = localToday();
  const int n = upcoming ? feedUpcoming(today, upcoming.get(), 20) : 0;
  JsonArray events = doc.createNestedArray("events");
  for (int i = 0; i < n; ++i) {
    JsonObject e = events.createNestedObject();
    int y, m, d;
    lunar::civilFromDays(upcoming[i].day, y, m, d);
    char date[12];
    snprintf(date, sizeof(date), "%04d-%02d-%02d", y, m, d);
    e["feed"] = upcoming[i].feed;
    e["date"] = date;
    e["minute"] = upcoming[i].minute;
    e["span"] = upcoming[i].span;
    e["summary"] = upcoming[i].summary;
  }
  String out;
  serializeJson(doc, out);
  return out;
}
// Streams the feed through the iCalendar reader line by line (feeds are often 100 KB+).
static bool calendarFetch(int index, const Feed &feed, String &error, FeedState &state) {
  ics::Event *parsed = calendarParsed;
  String url = feed.url;
  const long today = localToday();
  ics::Parser parser(parsed, FEED_EVENTS, today - 1, today + 120, index, displayOffsetAt, namedZoneOffset, feed.floating);
  for (int hop = 0; hop < 5; ++hop) {
    const bool secure = url.startsWith("https://");
    FetchGuard guard;
    const uint32_t freeBefore = ESP.getFreeHeap(), largestBefore = ESP.getMaxAllocHeap();
    if (freeBefore < (secure ? MIN_TLS_FREE : MIN_HTTP_FREE) || largestBefore < (secure ? MIN_TLS_BLOCK : MIN_HTTP_BLOCK)) {
      char message[48];
      snprintf(message, sizeof(message), "Low memory %uK/%uK", unsigned(freeBefore / 1024), unsigned(largestBefore / 1024));
      error = message;
      return false;
    }
    std::unique_ptr<WiFiClient> client;
    WiFiClientSecure *tls = nullptr;
    if (secure) {
      tls = new (std::nothrow) WiFiClientSecure;
      if (tls) { tls->setCACertBundle(certBundle); tls->setHandshakeTimeout(15); }
      client.reset(tls);
    } else {
      client.reset(new (std::nothrow) WiFiClient);
    }
    if (!client) { error = "Insufficient client memory"; return false; }
    client->setTimeout(8);
    HTTPClient http;
    http.useHTTP10(true);
    http.setConnectTimeout(8000);
    http.setTimeout(8000);
    http.setUserAgent("Mozilla/5.0 (compatible; Oriel/1.8)");
    const char *headers[] = {"Location"};
    http.collectHeaders(headers, 1);
    if (!http.begin(*client, url)) { error = "HTTP initialization failed"; return false; }
    const int status = http.GET();
    if (secure)
      PERF_LOG("TLS_HEAP feed=%d before=%u/%u after=%u/%u status=%d\n", index, unsigned(freeBefore),
                    unsigned(largestBefore), unsigned(ESP.getFreeHeap()), unsigned(ESP.getMaxAllocHeap()), status);
    if (status == 301 || status == 302 || status == 303 || status == 307 || status == 308) {
      String next = http.header("Location");
      http.end();
      if (next.startsWith("/")) {
        const int host = url.indexOf('/', url.indexOf("//") + 2);
        next = (host > 0 ? url.substring(0, host) : url) + next;
      }
      if (next.startsWith("webcal://")) next = "https://" + next.substring(9);
      if (!next.startsWith("http")) { error = "Bad redirect"; return false; }
      url = next;
      continue;
    }
    if (status != 200) {
      error = "HTTP " + String(status);
      if (status < 0 && tls) {
        char detail[96] = {};
        const int code = tls->lastError(detail, sizeof(detail));
        char m[48];
        if (code) snprintf(m, sizeof(m), "TLS -0x%04X %uK/%uK", unsigned(-code), unsigned(freeBefore / 1024), unsigned(largestBefore / 1024));
        else snprintf(m, sizeof(m), "Connect failed %uK/%uK", unsigned(freeBefore / 1024), unsigned(largestBefore / 1024));
        error = m;
      }
      http.end();
      return false;
    }
    WiFiClient *stream = http.getStreamPtr();
    static char line[320], pending[320];
    size_t lineLength = 0, pendingLength = 0;
    bool havePending = false;
    auto flushPending = [&]() {
      if (havePending) { pending[pendingLength] = 0; parser.line(pending); }
      havePending = false;
      pendingLength = 0;
    };
    auto endLine = [&]() {
      line[lineLength] = 0;
      if (lineLength && line[lineLength - 1] == '\r') line[--lineLength] = 0;
      if ((line[0] == ' ' || line[0] == '\t') && havePending) {  // folded continuation
        const size_t add = min(lineLength - 1, sizeof(pending) - 1 - pendingLength);
        memcpy(pending + pendingLength, line + 1, add);
        pendingLength += add;
      } else {
        flushPending();
        memcpy(pending, line, lineLength);
        pendingLength = lineLength;
        havePending = true;
      }
      lineLength = 0;
    };
    const uint32_t started = millis();
    uint32_t lastRead = started;
    size_t total = 0;
    uint8_t buffer[512];
    while (http.connected() || stream->available()) {
      const int available = stream->available();
      if (available < 0) { error = "TLS read failed"; http.end(); return false; }
      if (available > 0) {
        const int n = stream->readBytes(buffer, min(available, int(sizeof(buffer))));
        for (int i = 0; i < n; ++i) {
          const char c = char(buffer[i]);
          if (c == '\n') endLine();
          else if (lineLength + 1 < sizeof(line)) line[lineLength++] = c;
        }
        total += n;
        lastRead = millis();
        if (total > 2 * 1024 * 1024) { state.truncated = true; break; }  // keep what was read
      } else {
        if (millis() - lastRead > 10000) { error = "Read timeout"; http.end(); return false; }
        vTaskDelay(1);
      }
      if (millis() - started > 90000) { error = "Read timeout"; http.end(); return false; }
    }
    if (lineLength) endLine();
    flushPending();
    http.end();
    if (!parser.sawCalendar()) { error = "Not an iCalendar feed"; return false; }
    // Cut at 2 MB with room left: events later in the file (often the newest) are missing.
    state.truncated = state.truncated && parser.count() < FEED_EVENTS;
    state.count = parser.count();
    state.seen = parser.seen();
    strlcpy(state.zone, parser.feedZone(), sizeof(state.zone));
    const int64_t now = time(nullptr);
    state.zoneDiffers = parser.zoneDiffers(now) || parser.zoneDiffers(now + 182LL * 86400);
    logOut.printf("CALENDAR_FEED %d bytes=%u kept=%d seen=%d zone=%s heap=%u\n", index, unsigned(total), parser.count(),
                  parser.seen(), parser.feedZone(), ESP.getFreeHeap());
    return true;
  }
  error = "Too many redirects";
  return false;
}
// BTC/USDT and USDC/USDT from Binance in one plain-HTTP request. USDC is fully reserved in
// US dollars, so 1/(USDC/USDT) stands in for USDT/USD (previously Kraken over HTTPS).
static bool bitcoin(Bitcoin &out, Exchange &bridge, String &error) {
  String body;
  if (!fetch("http://data-api.binance.vision/api/v3/ticker/24hr?symbols="
             "%5B%22BTCUSDT%22,%22USDCUSDT%22%5D&type=MINI",
             body, error))
    return false;
  DynamicJsonDocument doc(3072);
  if (deserializeJson(doc, body) || !doc.is<JsonArray>()) {
    error = "Invalid BTC response";
    return false;
  }
  bool haveBtc = false, haveUsdc = false;
  for (JsonObject row : doc.as<JsonArray>()) {
    const char *symbol = row["symbol"] | "";
    if (!strcmp(symbol, "BTCUSDT")) {
      double open;
      if (!number(row["lastPrice"], out.price) || !number(row["openPrice"], open) ||
          !number(row["highPrice"], out.high) || !number(row["lowPrice"], out.low) ||
          open <= 0 || out.price <= 0) {
        error = "BTC fields missing";
        return false;
      }
      out.percent = (out.price - open) * 100 / open;
      out.observed = row["closeTime"].as<int64_t>() / 1000;
      haveBtc = true;
    } else if (!strcmp(symbol, "USDCUSDT")) {
      double usdc;
      if (number(row["lastPrice"], usdc) && usdc > 0.5 && usdc < 2) {
        bridge.usdtUsd = 1 / usdc;
        haveUsdc = true;
      }
    }
  }
  if (!haveBtc) {
    error = "BTC fields missing";
    return false;
  }
  bridge.valid = bridge.ok = haveUsdc;
  if (!haveUsdc) strlcpy(bridge.error, "USDC/USDT missing", sizeof(bridge.error));
  return true;
}
// US-dollar rates from Tencent's forex quotes (plain HTTP); EUR, GBP and AUD are quoted the
// other way round. Previously Frankfurter/ECB over HTTPS.
static bool exchangeRates(Exchange &out,String &error){
  struct Pair { const char *code, *currency; bool inverse; };
  static const Pair pairs[] = {{"whUSDCNY","CNY",false},{"whUSDJPY","JPY",false},
                               {"whEURUSD","EUR",true},{"whGBPUSD","GBP",true},
                               {"whUSDCAD","CAD",false},{"whAUDUSD","AUD",true},
                               {"whUSDHKD","HKD",false},{"whUSDCHF","CHF",false}};
  String url = "http://qt.gtimg.cn/q=";
  for (unsigned i = 0; i < sizeof(pairs) / sizeof(pairs[0]); ++i) {
    if (i) url += ',';
    url += pairs[i].code;
  }
  String body;
  if (!fetch(url, body, error)) return false;
  for (const auto &pair : pairs) {
    char prefix[24];
    snprintf(prefix, sizeof(prefix), "v_%s=\"", pair.code);
    const char *begin = strstr(body.c_str(), prefix);
    const char *end = begin ? strchr(begin + strlen(prefix), '"') : nullptr;
    char value[32], stamp[32];
    double rate;
    if (!end || !field(begin + strlen(prefix), end, 3, value, sizeof(value)) ||
        !numeric(value, rate) || rate <= 0 ||
        !field(begin + strlen(prefix), end, 5, stamp, sizeof(stamp)) || strlen(stamp) < 8) {
      error = String("FX missing ") + pair.currency;
      return false;
    }
    out.rates[market::currencyIndex(pair.currency)] = pair.inverse ? 1 / rate : rate;
    snprintf(out.date, sizeof(out.date), "%.4s-%.2s-%.2s", stamp, stamp + 4, stamp + 6);
  }
  return true;
}
Bitcoin converted(const Snapshot &s,int currency){
  Bitcoin result=s.btc;
  double factor;
  if(!market::multiplier(currency,s.bridge.valid,s.bridge.usdtUsd,
                         s.fx.valid,s.fx.rates,factor)){
    result.valid=result.ok=false;
    strlcpy(result.error,currency==1||!s.bridge.valid?"Waiting for USDT/USD":"Waiting for FX",sizeof(result.error));
    return result;
  }
  result.price*=factor;result.high*=factor;result.low*=factor;
  if(currency){
    result.ok=result.ok&&s.bridge.ok;
    if(!s.bridge.ok)strlcpy(result.error,s.bridge.error,sizeof(result.error));
    if(currency>1){
      result.ok=result.ok&&s.fx.ok;
      if(!s.fx.ok)strlcpy(result.error,s.fx.error,sizeof(result.error));
    }
  }
  return result;
}
static void setQuote(Quote &q, double price, double change, double percent, const char *when) {
  q.price = price;
  q.change = change;
  q.percent = percent;
  strlcpy(q.time, when, sizeof(q.time));
  q.valid = q.ok = true;
}
// All enabled Tencent markets (US, A-share, HK, Japan, Korea) in one plain-HTTP request.
static bool tencentQuotes(const Config &c, MarketState out[stocks::MARKET_COUNT], String &error) {
  String url = "http://qt.gtimg.cn/q=";
  bool first = true;
  char code[24];
  for (int m = 0; m < stocks::MARKET_COUNT; ++m) {
    if (stocks::markets[m].source != stocks::TENCENT || !c.markets[m].enabled) continue;
    for (int i = 0; i < c.markets[m].count; ++i) {
      stocks::requestCode(m, c.markets[m].symbols[i], code, sizeof(code));
      if (!first) url += ',';
      url += code;
      first = false;
    }
  }
  if (first) return true;
  String body;
  if (!fetch(url, body, error))
    return false;
  for (int m = 0; m < stocks::MARKET_COUNT; ++m) {
    if (stocks::markets[m].source != stocks::TENCENT || !c.markets[m].enabled) continue;
    for (int i = 0; i < c.markets[m].count; ++i) {
      stocks::requestCode(m, c.markets[m].symbols[i], code, sizeof(code));
      QuoteValues q;
      if (parseQuoteCode(body.c_str(), code, q)) setQuote(out[m].quotes[i], q.price, q.change, q.percent, q.time);
      else out[m].quotes[i].ok = false;
    }
  }
  return true;
}
// One Yahoo Finance market (up to six symbols) per HTTPS request; no HTTP endpoint exists.
static bool yahooQuotes(const MarketConfig &c, int m, MarketState &out, String &error) {
  if (!c.count) return true;
  String url = "https://query1.finance.yahoo.com/v7/finance/spark?range=1d&interval=1d&symbols=";
  char code[24];
  for (int i = 0; i < c.count; ++i) {
    stocks::requestCode(m, c.symbols[i], code, sizeof(code));
    if (i) url += ',';
    url += code;
  }
  String body;
  if (!fetch(url, body, error)) return false;
  // Keep only the three fields used; the full answer is about 1.2 KB per symbol.
  StaticJsonDocument<384> filter;
  filter["spark"]["result"][0]["symbol"] = true;
  JsonObject fields = filter["spark"]["result"][0]["response"][0].createNestedObject("meta");
  fields["regularMarketPrice"] = true;
  fields["chartPreviousClose"] = true;
  fields["regularMarketTime"] = true;
  DynamicJsonDocument doc(3072);
  if (deserializeJson(doc, body, DeserializationOption::Filter(filter))) {
    error = "Invalid Yahoo response";
    return false;
  }
  JsonArray results = doc["spark"]["result"].as<JsonArray>();
  if (results.isNull()) {
    error = "Yahoo fields missing";
    return false;
  }
  for (int i = 0; i < c.count; ++i) {
    stocks::requestCode(m, c.symbols[i], code, sizeof(code));
    bool found = false;
    for (JsonObject row : results) {
      if (strcmp(row["symbol"] | "", code)) continue;
      JsonObject data = row["response"][0]["meta"];
      double price, previous;
      if (number(data["regularMarketPrice"], price) && price > 0 &&
          number(data["chartPreviousClose"], previous) && previous > 0) {
        char when[20] = "--";
        const time_t at = data["regularMarketTime"] | 0L;
        if (at > 0) { tm date; gmtime_r(&at, &date); strftime(when, sizeof(when), "%Y-%m-%d %H:%M:%S", &date); }
        setQuote(out.quotes[i], price, price - previous, (price - previous) * 100 / previous, when);
        found = true;
      }
      break;
    }
    if (!found) out.quotes[i].ok = false;
  }
  return true;
}
bool lookup(int market, const char *symbol, String &body, String &error) {
  if (market < 0 || market >= stocks::MARKET_COUNT || !stocks::valid(market, symbol)) {
    error = "Invalid stock code";
    return false;
  }
  char code[24];
  stocks::requestCode(market, symbol, code, sizeof(code));
  const String url = stocks::markets[market].source == stocks::YAHOO
      ? String("https://query1.finance.yahoo.com/v7/finance/spark?range=1d&interval=1d&symbols=") + code
      : String("http://qt.gtimg.cn/q=") + code;
  return fetch(url, body, error);
}
// Regular session of one market (exchange-local time, Mon-Fri, holidays ignored).
static bool marketOpen(int m, time_t now) {
  if (now < 1577836800 || now >= 2145916800) return true;
  int zone = -1;
  for (unsigned i = 0; i < sizeof(zones) / sizeof(zones[0]); i++)
    if (!strcmp(zones[i].id, stocks::markets[m].zone)) { zone = i; break; }
  if (zone < 0) return true;
  now += offsetAt(now, zone) * 60;
  tm local;
  gmtime_r(&now, &local);
  const int minute = local.tm_hour * 60 + local.tm_min;
  return local.tm_wday > 0 && local.tm_wday < 6 && minute >= stocks::markets[m].open &&
         minute < stocks::markets[m].close;
}
static int yahooMarket(int kind) {
  return kind == YAHOO_DE ? 5 : kind == YAHOO_FR ? 6 : kind == YAHOO_ES ? 7 : -1;
}
static bool tencentWanted(const Config &c) {
  for (int m = 0; m < stocks::MARKET_COUNT; ++m)
    if (stocks::markets[m].source == stocks::TENCENT && c.markets[m].enabled && c.markets[m].count)
      return true;
  return false;
}
static int weatherCity(int kind) { return kind == WEATHER0 ? 0 : kind == WEATHER1 ? 1 : kind == WEATHER2 ? 2 : -1; }
static int airCity(int kind) { return kind >= AIR0 && kind <= AIR2 ? kind - AIR0 : -1; }
static int feedIndex(int kind) { return kind >= CAL0 && kind <= CAL2 ? kind - CAL0 : -1; }
static bool wanted(int kind, const Config &c, uint16_t mask, bool needsFx) {
  const int city = weatherCity(kind), yahoo = yahooMarket(kind), air = airCity(kind);
  if (air >= 0) return modules::enabled(mask, modules::AIR_PAGE) && air < c.cityCount;
  const int feed = feedIndex(kind);
  if (feed >= 0) {
    const FeedConfig &f = feedConfigState;  // read without the lock: a stale answer only delays
    return modules::enabled(mask, modules::CALENDAR_PAGE) && feed < f.count && f.feeds[feed].enabled && f.feeds[feed].url[0];
  }
  if (city >= 0) return modules::enabled(mask, 3) && city < c.cityCount;
  if (kind == BTC) return modules::enabled(mask, 1);
  if (kind == FX) return modules::enabled(mask, 1) && needsFx;
  if (kind == TENCENT) return modules::enabled(mask, 2) && tencentWanted(c);
  if (yahoo >= 0) return modules::enabled(mask, 2) && c.markets[yahoo].enabled && c.markets[yahoo].count;
  return false;
}
static uint32_t known = 0;  // file scope: the schedule survives the worker restarting
static int nextSlot = 0;
static void worker(void *) {
  for (;;) {
    // The web radio page (or an alarm ringing with a station) owns the network and heap:
    // end the task (pauseFetches(false) starts it again). Nothing is held between fetches.
    if (paused) {
      logOut.println("TRACKER_WORKER_PAUSED");
      workerTask = nullptr;
      vTaskDelete(nullptr);
    }
    if (WiFi.status() != WL_CONNECTED || time(nullptr) < 1577836800) {
      vTaskDelay(pdMS_TO_TICKS(1000));
      continue;
    }
    xSemaphoreTake(mutex, portMAX_DELAY);
    Config c = state.config;
    uint32_t gen = generation;
    xSemaphoreGive(mutex);
    if (gen != known) {
      known = gen;
      nextSlot = 0;
      for (int i = 0; i < FETCH_SLOTS; i++) {
        nextFetch[i] = 0;
        failures[i] = 0;
      }
    }
    if (feedRefresh) {
      feedRefresh = false;
      for (int i = CAL0; i <= CAL2; ++i) { nextFetch[i] = 0; failures[i] = 0; }
    }
    int kind = -1;
    uint32_t now = millis();
    bool needsFx=false;
    for(int i=0;i<c.currencyCount;++i) needsFx|=c.currencies[i]>1;
    const uint16_t mask=activeModules;
    for (int step = 0; step < FETCH_SLOTS; ++step) {
      const int i = (nextSlot + step) % FETCH_SLOTS;
      if (wanted(i, c, mask, needsFx) && (!nextFetch[i] || int32_t(now - nextFetch[i]) >= 0)) {
        kind = i;
        nextSlot = (i + 1) % FETCH_SLOTS;
        break;
      }
    }
    if (kind < 0) {
      vTaskDelay(pdMS_TO_TICKS(200));
      continue;
    }
    // Let a running page transition finish first; it holds transient buffers.
    for (int waited = 0; uiHold && waited < 2500; waited += 50) vTaskDelay(pdMS_TO_TICKS(50));
    // From here the loop serves no new web request; let one already running finish.
    FetchGuard slotGuard;
    if (!waitForWeb(20000)) continue;  // try again on the next pass
    if (netLock && xSemaphoreTake(netLock, pdMS_TO_TICKS(30000)) != pdTRUE) continue;
    struct Release { ~Release() { if (netLock) xSemaphoreGive(netLock); } } releaseNet;
    String error;
    Weather w;
    Bitcoin b;
    Exchange bridgeRate, fx;
    const int city = weatherCity(kind), yahoo = yahooMarket(kind), airIndex = airCity(kind);
    static Air air;  // static: keeps ~260 bytes off the network task's stack
    const bool isStock = kind == TENCENT || yahoo >= 0;
    // Stock fetches update a copy so symbols that fail keep their last price.
    MarketState markets[stocks::MARKET_COUNT];
    if (isStock) {
      xSemaphoreTake(mutex, portMAX_DELAY);
      memcpy(markets, marketState, sizeof(markets));
      xSemaphoreGive(mutex);
    }
    if (airIndex >= 0) air = Air();
    const int feed = feedIndex(kind);
    static Feed feedCopy;
    static FeedState feedResult;
    uint32_t feedGeneration = 0;
    std::unique_ptr<ics::Event[]> parsedEvents;
    if (feed >= 0) {
      parsedEvents.reset(new (std::nothrow) ics::Event[FEED_EVENTS]);
      calendarParsed = parsedEvents.get();
      xSemaphoreTake(mutex, portMAX_DELAY);
      feedCopy = feedConfigState.feeds[feed];
      feedGeneration = feedRevision;
      xSemaphoreGive(mutex);
      feedResult = FeedState();
    }
    if (feed >= 0 && !calendarParsed) error = "Insufficient memory";
    bool ok = feed >= 0         ? calendarParsed && calendarFetch(feed, feedCopy, error, feedResult)
              : airIndex >= 0   ? airQualityFetch(c.cities[airIndex], air, error)
              : city >= 0       ? weather(c.cities[city], w, error)
              : kind == BTC     ? bitcoin(b, bridgeRate, error)
              : kind == FX      ? exchangeRates(fx, error)
              : kind == TENCENT ? tencentQuotes(c, markets, error)
                                : yahooQuotes(c.markets[yahoo], yahoo, markets[yahoo], error);
    xSemaphoreTake(mutex, portMAX_DELAY);
    if (gen == generation) {
      if (city >= 0 && ok) state.weather[city] = w;
      if (feed >= 0 && feedGeneration == feedRevision) {
        // feedRevision changes when the list is edited; then this result belongs to nobody.
        FeedState &target = feedStates[feed];
        if (ok) {
          target = feedResult;
          target.valid = target.ok = true;
          target.fetched = time(nullptr);
          delete[] feedEvents[feed];  // the parse buffer becomes the feed's block
          feedEvents[feed] = parsedEvents.release();
        } else {
          target.ok = false;
          strlcpy(target.error, error.c_str(), sizeof(target.error));
        }
        ++feedRevision;
      }
      if (airIndex >= 0) {
        Air &target = airState[airIndex];
        if (ok) target = air;
        target.ok = ok;
        if (ok) {
          target.valid = true;
          target.fetched = time(nullptr);
          target.error[0] = 0;
        } else {
          strlcpy(target.error, error.c_str(), sizeof(target.error));
        }
        ++airRevision;
      }
      if (kind == BTC && ok) {
        state.btc = b;
        if (bridgeRate.valid) {
          bridgeRate.fetched = time(nullptr);
          state.bridge = bridgeRate;
        } else {
          state.bridge.ok = false;
          strlcpy(state.bridge.error, bridgeRate.error, sizeof(state.bridge.error));
        }
      }
      if (kind == FX && ok) state.fx = fx;
      if (airIndex >= 0 || feed >= 0) {
      } else if (!isStock) {
        Health &h = city >= 0  ? static_cast<Health &>(state.weather[city])
                    : kind == FX ? static_cast<Health &>(state.fx)
                                 : static_cast<Health &>(state.btc);
        h.ok = ok;
        if (ok) {
          h.valid = true;
          h.fetched = time(nullptr);
          h.error[0] = 0;
        } else
          strlcpy(h.error, error.c_str(), sizeof(h.error));
        if (!ok && kind == BTC) state.bridge.ok = false;
      } else {
        for (int m = 0; m < stocks::MARKET_COUNT; ++m) {
          const bool mine = kind == TENCENT ? stocks::markets[m].source == stocks::TENCENT : m == yahoo;
          if (!mine || !c.markets[m].enabled) continue;
          MarketState &target = marketState[m];
          if (ok) {
            target = markets[m];
            target.valid = true;
            target.ok = true;
            target.fetched = time(nullptr);
            target.error[0] = 0;
          } else {
            target.ok = false;
            strlcpy(target.error, error.c_str(), sizeof(target.error));
            for (auto &q : target.quotes) q.ok = false;
          }
        }
      }
      ++state.version;
    }
    xSemaphoreGive(mutex);
    calendarParsed = nullptr;
    parsedEvents.reset();
    bool open = false;
    if (kind == TENCENT) {
      for (int m = 0; m < stocks::MARKET_COUNT; ++m)
        if (stocks::markets[m].source == stocks::TENCENT && c.markets[m].enabled && c.markets[m].count)
          open |= marketOpen(m, time(nullptr));
    } else if (yahoo >= 0) {
      open = marketOpen(yahoo, time(nullptr));
    }
    uint32_t normal = feed >= 0 ? feedConfigState.hours * 3600UL
                      : airIndex >= 0 ? 3600UL
                      : city >= 0   ? c.weatherMinutes * 60UL
                      : kind == BTC ? c.btcSeconds
                      : kind == FX  ? 1800UL
                      : open        ? c.stockSeconds
                                    : max(uint32_t(c.stockSeconds), uint32_t(900));
    if (ok) {
      failures[kind] = 0;
      memoryRetries[kind] = 0;
      nextFetch[kind] = millis() + normal * 1000UL;
    } else {
      const uint32_t firstRetry = city >= 0 ? 10 : airIndex >= 0 ? 30 : feed >= 0 ? 60 : 20;
      const uint32_t backoffLimit = 300;
      uint32_t backoff = min(backoffLimit, firstRetry << failures[kind]);
      failures[kind] = min(int(failures[kind]) + 1, 5);
      if (error == "HTTP 429")
        backoff = 300;
      // Out of memory is about this moment, not the server: try again soon, a few times,
      // before the normal back-off applies.
      if (memoryError(error) && memoryRetries[kind] < 6) {
        ++memoryRetries[kind];
        failures[kind] = failures[kind] ? failures[kind] - 1 : 0;
        backoff = 30 + (esp_random() % 30);
      } else if (!memoryError(error)) {
        memoryRetries[kind] = 0;
      }
      nextFetch[kind] = millis() + backoff * 1000UL;
    }
    logOut.printf("TRACKER_FETCH kind=%d ok=%d error=%s heap=%u largest=%u\n", kind, ok,
                  error.c_str(), ESP.getFreeHeap(), ESP.getMaxAllocHeap());
    slotGuard.release();  // the web UI may run during the pause
    // Space out the burst of first requests after boot so the UI gets quiet gaps.
    vTaskDelay(pdMS_TO_TICKS(millis() < 90000 ? 1500 : 300));
  }
}
void begin() {
  netLock = xSemaphoreCreateMutex();
  mutex = xSemaphoreCreateMutex();
  if (!mutex) {
    logOut.println("TRACKER_MUTEX_FAILED");
    return;
  }
  load();
  startWorker();
}
static void healthJson(JsonObject obj, const Health &h) {
  obj["valid"] = h.valid;
  obj["ok"] = h.ok;
  obj["fetched"] = h.fetched;
  obj["error"] = h.error;
}
String statusJson() {
  Snapshot s = snapshot();
  DynamicJsonDocument doc(16384);
  doc["version"] = s.version;
  doc["pageLimitMigrated"] = s.pageLimitMigrated;
  serializeConfig(doc.createNestedObject("config"), s.config);
  JsonArray weatherList = doc.createNestedArray("weathers");
  for (int i = 0; i < s.config.cityCount; ++i) {
    JsonObject w = weatherList.createNestedObject();
    const Weather &value = s.weather[i];
    healthJson(w, value);
    w["city"] = s.config.cities[i].city;
    w["temperature"] = displayTemperature(value.temperature, s.config.fahrenheit);
    w["feels"] = displayTemperature(value.feels, s.config.fahrenheit);
    w["high"] = displayTemperature(value.high, s.config.fahrenheit);
    w["low"] = displayTemperature(value.low, s.config.fahrenheit);
    w["humidity"] = value.humidity;
    w["wind"] = value.wind;
    w["code"] = value.code;
    w["observed"] = value.observed;
  }
  doc["weather"] = weatherList[0];
  JsonObject b = doc.createNestedObject("btc");
  healthJson(b, s.btc);
  b["pair"] = "BTC/USDT";
  b["price"] = s.btc.price;
  b["percent"] = s.btc.percent;
  b["high"] = s.btc.high;
  b["low"] = s.btc.low;
  b["observed"] = s.btc.observed;
  JsonObject bridgeJson=doc.createNestedObject("bridge");
  healthJson(bridgeJson,s.bridge);bridgeJson["usdtUsd"]=s.bridge.usdtUsd;
  JsonObject fx=doc.createNestedObject("fx");
  healthJson(fx,s.fx);fx["date"]=s.fx.date;fx["base"]="USD";
  JsonObject rates=fx.createNestedObject("rates");
  for(int i=1;i<market::CURRENCY_COUNT;++i)rates[market::currencyCodes[i]]=s.fx.rates[i];
  JsonArray pages=doc.createNestedArray("btcPages");
  for(int i=0;i<s.config.currencyCount;++i){
    int currency=s.config.currencies[i];Bitcoin value=converted(s,currency);
    JsonObject page=pages.createNestedObject();healthJson(page,value);
    page["currency"]=market::currencyCodes[currency];page["price"]=value.price;
    page["high"]=value.high;page["low"]=value.low;page["percent"]=value.percent;
    page["converted"]=currency!=0;page["fxDate"]=currency>1?s.fx.date:"";
    page["bridgeFetched"]=currency?s.bridge.fetched:0;
    page["fxFetched"]=currency>1?s.fx.fetched:0;
  }
  // Health per market plus a flat quote list (each quote names its market).
  JsonArray marketsJson = doc.createNestedArray("markets");
  JsonArray a = doc.createNestedArray("stocks");
  for (int m = 0; m < stocks::MARKET_COUNT; m++) {
    if (!s.config.markets[m].enabled) continue;
    MarketView view;
    xSemaphoreTake(mutex, portMAX_DELAY);
    view.config = state.config.markets[m];
    view.state = marketState[m];
    xSemaphoreGive(mutex);
    JsonObject marketJson = marketsJson.createNestedObject();
    healthJson(marketJson, view.state);
    marketJson["id"] = stocks::markets[m].id;
    marketJson["currency"] = stocks::markets[m].currency;
    marketJson["source"] = stocks::markets[m].source == stocks::YAHOO ? "Yahoo" : "Tencent";
    for (int i = 0; i < view.config.count; i++) {
      const Quote &quote = view.state.quotes[i];
      JsonObject q = a.createNestedObject();
      q["market"] = stocks::markets[m].id;
      q["symbol"] = String(view.config.symbols[i]);
      q["name"] = (const char *)marketNames[m].names[i];
      q["valid"] = quote.valid;
      q["ok"] = quote.ok;
      q["fetched"] = view.state.fetched;
      q["error"] = quote.ok ? "" : String(view.state.error);
      q["price"] = quote.price;
      q["change"] = quote.change;
      q["percent"] = quote.percent;
      q["quoteTime"] = String(quote.time);
    }
  }
  String result;
  serializeJson(doc, result);
  return result;
}
bool air(int city, Air &out) {
  if (city < 0 || city >= MAX_CITIES) return false;
  xSemaphoreTake(mutex, portMAX_DELAY);
  out = airState[city];
  xSemaphoreGive(mutex);
  return out.valid || out.error[0];
}
uint32_t airVersion() { return airRevision; }
AirSettings airSettings() {
  xSemaphoreTake(mutex, portMAX_DELAY);
  AirSettings out = airConfig;
  xSemaphoreGive(mutex);
  return out;
}
bool saveAirSettings(const AirSettings &settings) {
  if (settings.standard > 3 || settings.alert > 5) return false;
  Preferences p;
  if (!p.begin("tracker", false)) return false;
  const bool ok = p.putUChar("airStd", settings.standard) && p.putUChar("airAlert", settings.alert);
  p.end();
  if (!ok) return false;
  xSemaphoreTake(mutex, portMAX_DELAY);
  airConfig = settings;
  ++airRevision;
  xSemaphoreGive(mutex);
  return true;
}
String airJson(bool chinese) {
  const AirSettings settings = airSettings();
  const Config c = config();
  DynamicJsonDocument doc(12288);
  doc["standard"] = airQuality::standardKeys[settings.standard];
  doc["resolved"] = airQuality::standardKeys[airQuality::resolve(settings.standard, chinese)];
  doc["alert"] = settings.alert;
  doc["https"] = airHttps;
  JsonArray list = doc.createNestedArray("cities");
  static Air a;  // one at a time, off the stack
  for (int i = 0; i < c.cityCount; ++i) {
    air(i, a);
    JsonObject o = list.createNestedObject();
    healthJson(o, a);
    o["city"] = c.cities[i].city;
    o["observed"] = a.observed;
    if (!a.valid) continue;
    o["pm25"] = a.pm25; o["pm10"] = a.pm10; o["o3"] = a.o3; o["no2"] = a.no2;
    o["so2"] = a.so2; o["co"] = a.co; o["uv"] = a.uv;
    for (int s = 0; s < 3; ++s) {
      JsonObject index = o.createNestedObject(airQuality::standardKeys[s + 1]);
      if (a.aqi[s] != airQuality::MISSING) index["aqi"] = a.aqi[s];
      index["level"] = airQuality::level(airQuality::Standard(s + 1), a.aqi[s]);
      index["primary"] = a.primary[s] < 6 ? airQuality::pollutantNames[a.primary[s]] : "";
      JsonArray f = index.createNestedArray("forecast");
      for (int h = 0; h < 24; ++h) {
        if (a.forecast[s][h] == airQuality::MISSING) f.add(nullptr);
        else f.add(a.forecast[s][h]);
      }
    }
  }
  String out;
  serializeJson(doc, out);
  return out;
}
const char *weatherLabel(int code, const char *language) {
  const char *key = "weather.unknown";
  if (code == 0)
    key = "weather.clear";
  else if (code <= 3)
    key = "weather.cloudy";
  else if (code == 45 || code == 48)
    key = "weather.fog";
  else if ((code >= 51 && code <= 67) || (code >= 80 && code <= 82))
    key = "weather.rain";
  else if ((code >= 71 && code <= 77) || code == 85 || code == 86)
    key = "weather.snow";
  else if (code >= 95)
    key = "weather.thunder";
  return i18n::text(language, key);
}
} // namespace tracker
