#pragma once

namespace localSettings {
enum class Page {
  Root, System, Network, Clock, Weather, Bitcoin, Stocks, Mfa, Maintenance, About,
  Language, Brightness, Automatic, Power, Lighting, Modules, Effects, Items, Item,
  Choices, Slider, Confirm, Web, Display, Carousel, Alarm, Calendar, Air, Update
};
enum class Field {
  Brightness, AutoMin, AutoMax, Idle, OnTime, OffTime, LedLevel, ClockPage, WeatherPage,
  BitcoinPage, WeatherFetch, BitcoinFetch, StockFetch, HoursDuration, MinutesDuration,
  SecondsDuration, ShowSeconds, Automatic, Single, Schedule, Led, LedFollow, LedMode, Rotation,
  Theme, ClockFont, WeatherFont, BitcoinFont, Unit, Separator, HoursEffect,
  MinutesEffect, SecondsEffect, LedColor, ZoneColor,
  Carousel, AlarmFollow, AlarmFont, Hour12,
  AlarmVolume, RingMinutes, Brief, Chime, FocusMinutes, RestMinutes, LunarMode, WeekStart, CalendarPage,
  AirStandard, AirAlert, ClocksPerPage
};
enum class Action { None, Enter, Choose, Edit, Set, Web, Ask, Item, Move, Remove, Add, Sample, Module,
                    Search, Feed, FeedRefresh, Update };
enum class Confirmation { Language, Reboot, WifiReset, Lock, SdExport, SdImport, TouchCalibration, AntiBurn };

struct Row {
  String label, value;
  Action action;
  int arg, valueId;
};
struct List {
  Row rows[16];
  int size = 0;
  void add(const String &label, const String &value = "", Action action = Action::None,
           int arg = 0, int valueId = 0) {
    if (size < 16) rows[size++] = {label, value, action, arg, valueId};
  }
};
struct View {
  Page page;
  int index, scroll;
  View(Page page = Page::Root, int index = 0, int scroll = 0)
    : page(page), index(index), scroll(scroll) {}
};
static bool active = false;
static uint8_t revision = 0;
constexpr int maxMenuLevels = 5;
static View current, history[maxMenuLevels - 1];
static int depth = 0, draft = 0, pendingLanguage = 0;
static Confirmation confirmation;
static const char *webTarget = "system";
static bool failed = false;
static String sdNotice;  // the result of the last SD card backup, shown in Maintenance

constexpr uint32_t colors[] = {0x00ff88, 0x33ccff, 0xffaa33, 0xffffff, 0x000000, 0xff66cc, 0xb58cff,
                               0xff766d, 0xf5dc70, 0x70e1c1, 0x709bff, 0xff9ec4, 0xc2d5e6};
const char *const languageCodes[] = {"en","zh","de","fr","ja","ko","es"};
const char *const languageNames[] = {"English","中文","Deutsch","Français","日本語","한국어","Español"};

inline void redraw() { ++revision; lcdText::restart(); dirty = true; }

inline void close() {
  active = false;
  if (current.page == Page::Slider && current.index == int(Field::Brightness)) displayRuntime.saved();
  selectContent(navigation.previous);
  redraw();
}

inline void open() {
  active = true;
  current = {};
  depth = 0;
  failed = false;
  redraw();
}

inline void enter(Page page, int index = 0) {
  if (depth >= int(sizeof(history) / sizeof(history[0]))) return;
  history[depth++] = current;
  current = {page, index, 0};
}

inline void back() {
  if (current.page == Page::Slider && current.index == int(Field::Brightness)) displayRuntime.saved();
  if (!depth) close();
  else current = history[--depth];
}

inline bool save(const DisplaySettings &next) {
  if (!persistDisplaySettings(next)) return false;
  displaySettings = next;
  carouselRuntime.restart(millis());
  return true;
}

inline const char *onOff(bool value) { return text(value ? "local.on" : "local.off"); }
inline const char *fontName(bool regular) { return text(regular ? "font.regular" : "font.digital"); }

inline const char *moduleName(int index) {
  constexpr const char *keys[] = {"nav.clock","nav.weather","nav.bitcoin","nav.stocks","nav.mfa","nav.alarm",
                                  "nav.radio","nav.calendar","nav.air","nav.calculator","nav.timer","nav.quick","nav.sd"};
  return text(keys[index]);
}

inline const char *fieldLabel(Field field) {
  switch (field) {
    case Field::Brightness: return text("display.manual");
    case Field::AutoMin: return text("display.minimum");
    case Field::AutoMax: return text("display.maximum");
    case Field::Idle: return text("display.idle");
    case Field::OnTime: return text("display.onTime");
    case Field::OffTime: return text("display.offTime");
    case Field::LedLevel: return text("led.brightness");
    case Field::ClockPage: return text("clock.interval");
    case Field::WeatherPage: return text("weather.pageInterval");
    case Field::BitcoinPage: return text("bitcoin.pageInterval");
    case Field::WeatherFetch: return text("weather.interval");
    case Field::BitcoinFetch: return text("bitcoin.interval");
    case Field::StockFetch: return text("stocks.interval");
    case Field::HoursDuration: case Field::MinutesDuration: case Field::SecondsDuration: return text("clock.duration");
    case Field::ShowSeconds: return text("clock.showSeconds");
    case Field::Hour12: return text("clock.hour12");
    case Field::ClocksPerPage: return text(portrait() ? "clock.perPagePortrait" : "clock.perPageLandscape");
    case Field::AlarmVolume: return text("alarm.volume");
    case Field::RingMinutes: return text("alarm.ringMinutes");
    case Field::Brief: return text("alarm.brief");
    case Field::Chime: return text("alarm.chime");
    case Field::FocusMinutes: return text("timer.focusMinutes");
    case Field::RestMinutes: return text("timer.restMinutes");
    case Field::LunarMode: return text("calendar.lunar");
    case Field::WeekStart: return text("calendar.weekStart");
    case Field::CalendarPage: return text("calendar.pageSeconds");
    case Field::AirStandard: return text("air.standard");
    case Field::AirAlert: return text("air.alert");
    case Field::Automatic: return text("display.automatic");
    case Field::Single: return text("footer.singleScreen");
    case Field::Schedule: return text("display.scheduleTitle");
    case Field::Led: return text("led.enabled");
    case Field::LedFollow: return text("led.follow");
    case Field::LedMode: return text("led.mode");
    case Field::Rotation: return text("system.rotation");
    case Field::Theme: return text("theme.title");
    case Field::ClockFont: case Field::WeatherFont: case Field::BitcoinFont: return text("font.label");
    case Field::Unit: return text("weather.unit");
    case Field::Separator: return text("clock.separator");
    case Field::HoursEffect: return text("clock.hour");
    case Field::MinutesEffect: return text("clock.minute");
    case Field::SecondsEffect: return text("clock.second");
    case Field::LedColor: return text("led.color");
    case Field::ZoneColor: return text("clock.color");
    case Field::Carousel: return text("carousel.enabled");
    case Field::AlarmFollow: return text("alarm.digitsFollow");
    case Field::AlarmFont: return text("font.label");
  }
  return "";
}

struct Range { int low, high, step; };
inline Range limits(Field field) {
  switch (field) {
    case Field::Brightness: return {1,100,1};
    case Field::AutoMin: return {1,displaySettings.system.autoMax,1};
    case Field::AutoMax: return {displaySettings.system.autoMin,100,1};
    case Field::Idle: return {0,3600,30};
    case Field::OnTime: case Field::OffTime: return {0,1439,1};
    case Field::LedLevel: return {0,100,1};
    case Field::ClockPage: case Field::WeatherPage: case Field::BitcoinPage: return {3,120,1};
    case Field::CalendarPage: return {2,30,1};
    case Field::WeatherFetch: return {5,180,1};
    case Field::BitcoinFetch: return {30,3600,30};
    case Field::StockFetch: return {60,3600,30};
    case Field::AlarmVolume: return {0,100,5};
    case Field::RingMinutes: return {1,30,1};
    case Field::FocusMinutes: return {1,90,1};
    case Field::RestMinutes: return {1,30,1};
    default: return {100,2000,50};
  }
}

inline int get(Field field, const tracker::Config &config) {
  const auto &system = displaySettings.system;
  switch (field) {
    case Field::Brightness: return system.brightness;
    case Field::AutoMin: return system.autoMin;
    case Field::AutoMax: return system.autoMax;
    case Field::Idle: return system.idleSeconds;
    case Field::OnTime: return system.onMinute;
    case Field::OffTime: return system.offMinute;
    case Field::LedLevel: return system.ledBrightness;
    case Field::ClockPage: return displaySettings.clockSeconds;
    case Field::WeatherPage: return displaySettings.weatherSeconds;
    case Field::BitcoinPage: return displaySettings.btcSeconds;
    case Field::WeatherFetch: return config.weatherMinutes;
    case Field::BitcoinFetch: return config.btcSeconds;
    case Field::StockFetch: return config.stockSeconds;
    case Field::HoursDuration: case Field::MinutesDuration: case Field::SecondsDuration:
      return displaySettings.animation.durations[int(field)-int(Field::HoursDuration)];
    case Field::ShowSeconds: return displaySettings.clockShowSeconds;
    case Field::Hour12: return displaySettings.clock12;
    case Field::ClocksPerPage: return portrait() ? displaySettings.clocksPortrait : displaySettings.clocksLandscape;
    case Field::AlarmVolume: return alarms::settings().volume;
    case Field::RingMinutes: return alarms::settings().ringMinutes;
    case Field::Brief: return alarms::settings().brief;
    case Field::Chime: return alarms::settings().chime;
    case Field::FocusMinutes: return alarms::settings().focus;
    case Field::RestMinutes: return alarms::settings().rest;
    case Field::LunarMode: return calendarStore::settings().lunarMode;
    case Field::WeekStart: return calendarStore::settings().weekStart;
    case Field::CalendarPage: return calendarStore::settings().pageSeconds;
    case Field::AirStandard: return tracker::airSettings().standard;
    case Field::AirAlert: return tracker::airSettings().alert;
    case Field::Automatic: return boardPreset::current().lightSensor&&system.automatic;
    case Field::Single: return displaySettings.singleScreen;
    case Field::Schedule: return system.schedule;
    case Field::Led: return system.ledEnabled;
    case Field::LedFollow: return system.ledFollowScreen;
    case Field::LedMode: return system.ledMode;
    case Field::Rotation: return displaySettings.angle;
    case Field::Theme: return displaySettings.theme.manual;
    case Field::ClockFont: return displaySettings.clockRegular;
    case Field::WeatherFont: return displaySettings.weatherRegular;
    case Field::BitcoinFont: return displaySettings.bitcoinRegular;
    case Field::Unit: return config.fahrenheit;
    case Field::Separator: return displaySettings.animation.separator;
    case Field::HoursEffect: case Field::MinutesEffect: case Field::SecondsEffect:
      return displaySettings.animation.effects[int(field)-int(Field::HoursEffect)];
    case Field::LedColor: return system.ledColor;
    case Field::ZoneColor: return 0;
    case Field::Carousel: return displaySettings.carousel.enabled;
    case Field::AlarmFollow: return displaySettings.alarmDigits.follow;
    case Field::AlarmFont: return displaySettings.alarmDigits.regular;
  }
  return 0;
}

inline bool set(Field field, int value, int item = 0) {
  if (field == Field::Rotation) return rotateDisplay(value);
  if (field >= Field::AlarmVolume && field <= Field::RestMinutes) {
    auto next = alarms::settings();
    if (field == Field::AlarmVolume) next.volume = value;
    if (field == Field::RingMinutes) next.ringMinutes = value;
    if (field == Field::Brief) next.brief = value;
    if (field == Field::Chime) next.chime = value;
    if (field == Field::FocusMinutes) next.focus = value;
    if (field == Field::RestMinutes) next.rest = value;
    return alarms::save(next);
  }
  if (field == Field::LunarMode || field == Field::WeekStart || field == Field::CalendarPage) {
    auto next = calendarStore::settings();
    if (field == Field::LunarMode) next.lunarMode = value;
    else if (field == Field::WeekStart) next.weekStart = value;
    else next.pageSeconds = value;
    return calendarStore::save(next);
  }
  if (field == Field::AirStandard || field == Field::AirAlert) {
    auto next = tracker::airSettings();
    if (field == Field::AirStandard) next.standard = value;
    else next.alert = value;
    return tracker::saveAirSettings(next);
  }
  if (field == Field::WeatherFetch || field == Field::BitcoinFetch ||
      field == Field::StockFetch || field == Field::Unit) {
    auto config = tracker::config();
    if (field == Field::WeatherFetch) config.weatherMinutes = value;
    if (field == Field::BitcoinFetch) config.btcSeconds = value;
    if (field == Field::StockFetch) config.stockSeconds = value;
    if (field == Field::Unit) config.fahrenheit = value;
    return tracker::save(config);
  }
  DisplaySettings next = displaySettings;
  auto &s = next.system;
  switch (field) {
    case Field::Brightness: s.brightness = value; s.automatic = false; break;
    case Field::AutoMin: s.autoMin = value; break;
    case Field::AutoMax: s.autoMax = value; break;
    case Field::Idle: s.idleSeconds = value; break;
    case Field::OnTime: s.onMinute = value; break;
    case Field::OffTime: s.offMinute = value; break;
    case Field::LedLevel: s.ledBrightness = value; break;
    case Field::ClockPage: next.clockSeconds = value; break;
    case Field::WeatherPage: next.weatherSeconds = value; break;
    case Field::BitcoinPage: next.btcSeconds = value; break;
    case Field::HoursDuration: case Field::MinutesDuration: case Field::SecondsDuration:
      next.animation.durations[int(field)-int(Field::HoursDuration)] = value; break;
    case Field::ShowSeconds: next.clockShowSeconds = value; break;
    case Field::Hour12: next.clock12 = value; break;
    case Field::ClocksPerPage: (portrait() ? next.clocksPortrait : next.clocksLandscape) = value; break;
    case Field::Automatic: s.automatic = boardPreset::current().lightSensor&&value; break;
    case Field::Single:
      next.singleScreen = value;
      if (value) next.carousel.enabled = false;
      break;
    case Field::Carousel:
      next.carousel.enabled = value;
      if (value) next.singleScreen = false;
      break;
    case Field::AlarmFollow: next.alarmDigits.follow = value; break;
    case Field::AlarmFont: next.alarmDigits.regular = value; next.alarmDigits.follow = false; break;
    case Field::Schedule: s.schedule = value; break;
    case Field::Led: s.ledEnabled = value; break;
    case Field::LedFollow: s.ledFollowScreen = value; break;
    case Field::LedMode: s.ledMode = value; break;
    case Field::Theme: next.theme.manual = value; next.theme.mode = 0; break;
    case Field::ClockFont: next.clockRegular = value; break;
    case Field::WeatherFont: next.weatherRegular = value; break;
    case Field::BitcoinFont: next.bitcoinRegular = value; break;
    case Field::Separator: next.animation.separator = value; break;
    case Field::HoursEffect: case Field::MinutesEffect: case Field::SecondsEffect:
      next.animation.effects[int(field)-int(Field::HoursEffect)] = value; break;
    case Field::LedColor: s.ledColor = value; break;
    case Field::ZoneColor:
      if (item < 0 || item >= next.count) return false;
      next.colors[item] = value; break;
    default: return false;
  }
  if (!controls::valid(s) || !carousel::valid(next.carousel) || !save(next)) return false;
  if (field == Field::ShowSeconds || field == Field::Hour12) resetClockAnimations();
  if (field == Field::ClocksPerPage) { clockGroup = 0; resetClockAnimations(); }
  if (field == Field::Single || field == Field::Carousel)
    tracker::setModules(next.singleScreen ? modules::ALL : next.enabledModules);
  if (field == Field::Brightness || field == Field::Automatic) displayRuntime.saved();
  return true;
}

inline String valueLabel(Field field, int value) {
  char key[28];
  switch (field) {
    case Field::OnTime: case Field::OffTime:
      snprintf(key, sizeof(key), "%02d:%02d", value / 60, value % 60); return key;
    case Field::Idle: return value ? String(value) + " s" : String(text("display.idleOff"));
    case Field::Brightness: case Field::AutoMin: case Field::AutoMax: case Field::LedLevel:
      return String(value) + "%";
    case Field::WeatherFetch: return String(value) + " min";
    case Field::HoursDuration: case Field::MinutesDuration: case Field::SecondsDuration: return String(value) + " ms";
    case Field::ClockPage: case Field::WeatherPage: case Field::BitcoinPage: case Field::CalendarPage:
    case Field::BitcoinFetch: case Field::StockFetch: return String(value) + " s";
    case Field::Rotation: return String(value) + "°";
    case Field::ClocksPerPage: return value ? String(value) : String(text("clock.perPageAuto"));
    case Field::ClockFont: case Field::WeatherFont: case Field::BitcoinFont: case Field::AlarmFont: return fontName(value);
    case Field::Unit: return tracker::temperatureUnit(value);
    case Field::Theme:
      snprintf(key, sizeof(key), "theme.color%d", value); return text(key);
    case Field::LedMode:
      snprintf(key, sizeof(key), "led.%s", controls::ledModes[value]); return text(key);
    case Field::Separator:
      snprintf(key, sizeof(key), "separator.%s", clockfx::separators[value]); return text(key);
    case Field::HoursEffect: case Field::MinutesEffect: case Field::SecondsEffect:
      snprintf(key, sizeof(key), "effect.%s", clockfx::names[value]); return text(key);
    case Field::LedColor: case Field::ZoneColor:
      snprintf(key, sizeof(key), "#%06X", unsigned(value)); return key;
    case Field::AlarmVolume: return String(value) + "%";
    case Field::RingMinutes: case Field::FocusMinutes: case Field::RestMinutes:
      return String(value) + " " + text("unit.min");
    case Field::LunarMode:
      snprintf(key, sizeof(key), "calendar.lunar.%s", calendarStore::lunarKeys[value % 3]); return text(key);
    case Field::WeekStart:
      snprintf(key, sizeof(key), "calendar.week.%s", calendarStore::weekKeys[value % 3]); return text(key);
    case Field::AirStandard:
      return value == 1 ? String("US AQI") : value == 2 ? String("EU AQI") : value == 3 ? String(text("air.cnLabel"))
                                                                                  : String(text("calendar.week.auto"));
    case Field::AirAlert: {
      if (!value) return text("air.alertOff");
      const auto standard = airQuality::resolve(tracker::airSettings().standard, !strcmp(displaySettings.language, "zh"));
      snprintf(key, sizeof(key), "air.%s.%d", standard == airQuality::US ? "us" : standard == airQuality::EU ? "eu" : "cn", value);
      return String(">= ") + text(key);
    }
    default: return onOff(value);
  }
}

inline int listModule() {
  if (current.page == Page::Items) return current.index;
  for (int i = depth - 1; i >= 0; --i)
    if (history[i].page == Page::Items) return history[i].index;
  return 0;
}
// The on-device stock list edits the market whose page was shown last.
inline int localMarket(const tracker::Config &config) {
  const int market = tracker::marketAt(config, stockGroup);
  return market < 0 ? 0 : market;
}
inline int itemCount(int module, const tracker::Config &config) {
  switch (module) {
    case 0: return displaySettings.count;
    case 1: return config.cityCount;
    case 2: return config.currencyCount;
    default: return config.markets[localMarket(config)].count;
  }
}
inline String itemLabel(int module, int item, const tracker::Config &config) {
  if (item < 0 || item >= itemCount(module, config)) return "--";
  switch (module) {
    case 0: return zoneName(displaySettings.selected[item], displaySettings.language);
    case 1: return config.cities[item].city;
    case 2: return market::currencyCodes[config.currencies[item]];
    default: return config.markets[localMarket(config)].symbols[item];
  }
}
template <typename T> inline void exchange(T &a, T &b) {
  unsigned char temp[sizeof(T)];
  memcpy(temp, &a, sizeof(T));
  memcpy(&a, &b, sizeof(T));
  memcpy(&b, temp, sizeof(T));
}
inline bool move(int step) {
  const int module = listModule(), from = current.index, to = from + step;
  auto config = tracker::config();
  if (from < 0 || from >= itemCount(module, config) || to < 0 || to >= itemCount(module, config)) return false;
  bool ok;
  if (module == 0) {
    auto next = displaySettings;
    exchange(next.selected[from], next.selected[to]);
    exchange(next.colors[from], next.colors[to]);
    ok = save(next);
    if (ok) resetClockAnimations();
  } else {
    if (module == 1) exchange(config.cities[from], config.cities[to]);
    if (module == 2) exchange(config.currencies[from], config.currencies[to]);
    if (module == 3) {
      auto &symbols = config.markets[localMarket(config)].symbols;
      exchange(symbols[from], symbols[to]);
    }
    ok = tracker::save(config);  // names follow their symbols
  }
  if (ok) current.index = to;
  return ok;
}

inline const char *title(Page page) {
  switch (page) {
    case Page::System: return text("nav.system");
    case Page::Network: return text("nav.network");
    case Page::Clock: return text("nav.clock");
    case Page::Weather: return text("nav.weather");
    case Page::Bitcoin: return text("nav.bitcoin");
    case Page::Stocks: return text("nav.stocks");
    case Page::Mfa: return text("nav.mfa");
    case Page::Alarm: return text("nav.alarm");
    case Page::Calendar: return text("nav.calendar");
    case Page::Air: return text("nav.air");
    case Page::Maintenance: return text("system.maintenance");
    case Page::About: return text("nav.about");
    case Page::Language: return text("system.language");
    case Page::Display: return text("local.display");
    case Page::Carousel: return text("carousel.title");
    case Page::Brightness: return text("display.title");
    case Page::Automatic: return text("display.automatic");
    case Page::Power: return text("local.power");
    case Page::Lighting: return text("led.title");
    case Page::Modules: return text("system.modules");
    case Page::Effects: return text("clock.animation");
    case Page::Items: case Page::Item: return moduleName(listModule());
    case Page::Choices: return current.index < 0 ? text("bitcoin.add") : fieldLabel(Field(current.index));
    case Page::Slider: return fieldLabel(Field(current.index));
    case Page::Confirm: return text("local.confirm");
    case Page::Web: return text("local.web");
    case Page::Update: return text("update.title");
    default: return text("local.settings");
  }
}

inline List list() {
  List result;
  const auto config = tracker::config();
  const auto link = [&](const char *key, Page page, const String &value = "", int index = 0) {
    result.add(text(key), value, Action::Enter, int(page), index);
  };
  const auto field = [&](Field f, Action action) {
    const int value = get(f, config);
    result.add(fieldLabel(f), valueLabel(f, value), action, int(f), !value);
  };
  const auto web = [&](const char *key, int target) { result.add(text(key), "", Action::Web, target); };
  switch (current.page) {
    case Page::Root:
      link("nav.system",Page::System); link("nav.network",Page::Network);
      link("nav.clock",Page::Clock); link("nav.weather",Page::Weather);
      link("nav.bitcoin",Page::Bitcoin); link("nav.stocks",Page::Stocks);
      link("nav.alarm",Page::Alarm); link("nav.calendar",Page::Calendar); link("nav.air",Page::Air);
      link("nav.mfa",Page::Mfa); link("system.maintenance",Page::Maintenance);
      link("nav.about",Page::About); break;
    case Page::System:
      link("system.language", Page::Language, displaySettings.language);
      link("display.title", Page::Brightness, valueLabel(Field::Brightness, displayRuntime.brightness));
      link("local.display", Page::Display);
      link("local.power", Page::Power); link("led.title", Page::Lighting);
      field(Field::Theme, Action::Choose); web("local.themeSchedule", 7);
      web("footer.config", 8); link("system.modules", Page::Modules); break;
    case Page::Display:
      field(Field::Rotation,Action::Choose); field(Field::Single,Action::Set);
      result.add(text("touch.calibrate"), touchCal::valid ? "" : text("touch.calDefault"), Action::Ask,
                 int(Confirmation::TouchCalibration));
      link("carousel.title",Page::Carousel,onOff(displaySettings.carousel.enabled)); break;
    case Page::Carousel:
      // Which pages and how long: on the web page (System → Pages).
      field(Field::Carousel,Action::Set); web("local.web",0); break;
    case Page::Network: {
      const bool connected = WiFi.status() == WL_CONNECTED;
      result.add("MAC", stationMac());
      result.add("SSID", connected ? WiFi.SSID() : "--");
      result.add("IP", connected ? WiFi.localIP().toString() : "--");
      web("local.changeNetwork", 1);
      result.add(text("system.reset"), "", Action::Ask, int(Confirmation::WifiReset)); break;
    }
    case Page::Clock:
      field(Field::ClockFont, Action::Choose);
      field(Field::ShowSeconds, Action::Set);
      field(Field::Hour12, Action::Set);
      field(Field::ClocksPerPage, Action::Choose);
      link("clock.selected",Page::Items,String(displaySettings.count),0);
      link("clock.animation",Page::Effects);
      field(Field::Separator,Action::Choose); field(Field::ClockPage,Action::Edit);
      web("local.web",2); break;
    case Page::Weather:
      field(Field::Unit,Action::Choose); field(Field::WeatherFont,Action::Choose);
      link("weather.cities",Page::Items,String(config.cityCount),1);
      field(Field::WeatherFetch,Action::Edit); field(Field::WeatherPage,Action::Edit);
      web("local.web",3); break;
    case Page::Bitcoin:
      field(Field::BitcoinFont,Action::Choose);
      link("bitcoin.currency",Page::Items,String(config.currencyCount),2);
      field(Field::BitcoinFetch,Action::Edit); field(Field::BitcoinPage,Action::Edit);
      web("local.web",4); break;
    case Page::Stocks:
      link("stocks.list",Page::Items,String(config.markets[localMarket(config)].count),3);
      field(Field::StockFetch,Action::Edit); web("local.web",5); break;
    case Page::Alarm:
      field(Field::AlarmVolume, Action::Edit); field(Field::RingMinutes, Action::Edit);
      field(Field::Brief, Action::Set); field(Field::Chime, Action::Set);
      field(Field::FocusMinutes, Action::Edit); field(Field::RestMinutes, Action::Edit);
      // Digits: like the clock, or their own font (animation and colour on the web page).
      field(Field::AlarmFollow, Action::Set);
      if (!displaySettings.alarmDigits.follow) field(Field::AlarmFont, Action::Choose);
      break;
    case Page::Calendar: {
      field(Field::LunarMode, Action::Choose); field(Field::WeekStart, Action::Choose);
      field(Field::CalendarPage, Action::Edit);
      const auto feeds = tracker::feedConfig();
      for (int i = 0; i < feeds.count; ++i) {
        const auto state = tracker::feedState(i);
        String value = onOff(feeds.feeds[i].enabled);
        if (feeds.feeds[i].enabled && state.valid) value += " · " + String(state.count);
        result.add(feeds.feeds[i].name, value, Action::Feed, i, !feeds.feeds[i].enabled);
      }
      if (feeds.count) result.add(text("feed.refresh"), "", Action::FeedRefresh);
      break;
    }
    case Page::Air:
      field(Field::AirStandard, Action::Choose); field(Field::AirAlert, Action::Choose); break;
    case Page::Mfa:
      result.add(text("nav.mfa"), text(!mfa::configured() ? "local.off" : mfa::unlocked() ? "local.unlocked" : "local.locked"));
      if (mfa::unlocked()) result.add(text("mfa.lock"), "", Action::Ask, int(Confirmation::Lock));
      web("local.web",6); break;
    case Page::Maintenance:
      result.add(text("footer.item.version"), String(FIRMWARE_VERSION) + " · " + hardware::controller);
      result.add("MAC", stationMac());
      result.add("RAM", String(ESP.getFreeHeap() / 1024) + " KB");
      result.add("CPU", cpuMonitor::percent() < 0 ? String("--") : String(cpuMonitor::percent()) + "%");
      result.add(text("device.uptime"), String(millis() / 1000) + " s");
      result.add(text("system.reboot"), "", Action::Ask, int(Confirmation::Reboot));
      result.add(text("burn.now"), "", Action::Ask, int(Confirmation::AntiBurn));
      if (sdcard::ready()) {
        result.add(text("sdbackup.export"), "", Action::Ask, int(Confirmation::SdExport));
        result.add(text("sdbackup.import"), "", Action::Ask, int(Confirmation::SdImport));
      } else result.add(text("files.root"), text("files.errNoCard"));
      if (sdNotice.length()) result.add(sdNotice);
      web("backup.title",9); web("system.factoryReset",10); web("preview.title",11); break;
    case Page::About:
      result.add("Oriel", String(FIRMWARE_VERSION) + " · " + boardPreset::current().name + " · " + hardware::controller);
      if (updateCheck::available()) result.add(text("update.newVersion"), updateCheck::latest, Action::Update);
      result.add("caoshijun");
      result.add(text("local.bootShort"));
      result.add(text("local.bootDouble"));
      result.add(text("local.bootHold"));
      web("local.web",12); break;
    case Page::Brightness:
      if(boardPreset::current().lightSensor)link("display.automatic",Page::Automatic,onOff(displaySettings.system.automatic));
      field(Field::Brightness,Action::Edit); break;
    case Page::Automatic:
      field(Field::Automatic,Action::Set); field(Field::AutoMin,Action::Edit); field(Field::AutoMax,Action::Edit);
      result.add(text("display.sensor"), String(displayRuntime.ambientRaw));
      result.add(text("display.sampleDark"), String(displaySettings.system.darkRaw), Action::Sample, 0);
      result.add(text("display.sampleBright"), String(displaySettings.system.brightRaw), Action::Sample, 1); break;
    case Page::Power:
      field(Field::Idle,Action::Edit); field(Field::Schedule,Action::Set);
      field(Field::OnTime,Action::Edit); field(Field::OffTime,Action::Edit); break;
    case Page::Lighting:
      field(Field::Led,Action::Set); field(Field::LedMode,Action::Choose);
      field(Field::LedLevel,Action::Edit); field(Field::LedColor,Action::Choose);
      field(Field::LedFollow,Action::Set); break;
    case Page::Modules:
      for (int page : modules::nav) {
        const int i = modules::index(page);
        result.add(moduleName(i), onOff(displaySettings.enabledModules & (1u << i)), Action::Module, i);
      }
      for (int i : {modules::index(modules::CALCULATOR_PAGE), modules::SD_BIT, modules::TIMER_BIT, modules::QUICK_BIT})
        result.add(moduleName(i), onOff(displaySettings.enabledModules & (1u << i)), Action::Module, i);
      break;
    case Page::Effects:
      field(Field::HoursEffect,Action::Choose); field(Field::HoursDuration,Action::Edit);
      field(Field::MinutesEffect,Action::Choose); field(Field::MinutesDuration,Action::Edit);
      if (displaySettings.clockShowSeconds) {
        field(Field::SecondsEffect,Action::Choose); field(Field::SecondsDuration,Action::Edit);
      }
      break;
    case Page::Items: {
      const int module = current.index;
      for (int i = 0; i < itemCount(module, config); ++i)
        result.add(itemLabel(module,i,config), String(i+1), Action::Item, i);
      if (module == 2 && config.currencyCount < tracker::MAX_BTC_PAGES)
        result.add(text("bitcoin.add"), "", Action::Add);
      // Clocks, cities and stocks are found with the touch keyboard (touch_search.h).
      if (module == 0 && displaySettings.count < MAX_CLOCK_ZONES) result.add(text("clock.add"), "", Action::Search, 0);
      if (module == 1 && config.cityCount < tracker::MAX_CITIES) result.add(text("touch.addCity"), "", Action::Search, 1);
      if (module == 3 && config.markets[localMarket(config)].count < tracker::MAX_STOCKS)
        result.add(text("stocks.add"), "", Action::Search, 3);
      web("local.web",module+2); break;
    }
    case Page::Item: {
      const int module = listModule(), item = current.index;
      result.add(itemLabel(module,item,config));
      if (item > 0) result.add(text("button.up"), "", Action::Move, -1);
      if (item + 1 < itemCount(module,config)) result.add(text("button.down"), "", Action::Move, 1);
      if (module == 0) field(Field::ZoneColor, Action::Choose);
      if ((module == 2 && config.currencyCount > 1) || (module == 0 && displaySettings.count > 1) ||
          (module == 1 && config.cityCount > 1) || module == 3)
        result.add(text("button.remove"), "", Action::Remove);
      break;
    }
    case Page::Choices: {
      if (current.index < 0) {
        for (int i = 0; i < market::CURRENCY_COUNT; ++i) {
          bool included = false;
          for (int j = 0; j < config.currencyCount; ++j) included |= config.currencies[j] == i;
          if (!included) result.add(market::currencyCodes[i], "", Action::Add, i);
        }
        break;
      }
      const Field f = Field(current.index);
      int selected = get(f, config);
      if (f == Field::ZoneColor && depth && history[depth-1].index < displaySettings.count)
        selected = displaySettings.colors[history[depth-1].index];
      int size = 2;
      if (f == Field::Rotation) size = 4;
      if (f == Field::Theme) size = themes::count;
      if (f == Field::Separator) size = 3;
      if (f == Field::LedMode) size = 4;
      if (f == Field::LunarMode || f == Field::WeekStart) size = 3;
      if (f == Field::AirStandard) size = 4;
      if (f == Field::AirAlert) size = 6;
      if (f == Field::ClocksPerPage) size = portrait() ? 7 : 5;
      if (f >= Field::HoursEffect && f <= Field::SecondsEffect) size = clockfx::EFFECT_COUNT;
      if (f == Field::LedColor || f == Field::ZoneColor) size = sizeof(colors) / sizeof(colors[0]);
      for (int i = 0; i < size; ++i) {
        const int value = f == Field::Rotation ? i*90 : f == Field::LedColor || f == Field::ZoneColor ? colors[i] : i;
        result.add(valueLabel(f,value), selected == value ? "*" : "", Action::Set, int(f), value);
      }
      break;
    }
    default: break;
  }
  return result;
}

inline void action(const Row &row) {
  bool ok = true;
  switch (row.action) {
    case Action::None: return;
    case Action::Enter: enter(Page(row.arg), row.valueId); break;
    case Action::Choose: enter(Page::Choices, row.arg); break;
    case Action::Edit:
      draft = get(Field(row.arg), tracker::config());
      enter(Page::Slider, row.arg);
      if (Field(row.arg) == Field::Brightness) displayRuntime.preview(draft, millis());
      break;
    case Action::Set: {
      const bool choosing = current.page == Page::Choices;
      const int item = choosing && depth && history[depth-1].page == Page::Item ? history[depth-1].index : 0;
      ok = set(Field(row.arg), row.valueId, item);
      if (ok && choosing) back();
      break;
    }
    case Action::Web: {
      const char *targets[] = {"system","network","clock","weather","bitcoin","stocks","mfa",
                              "theme","footer","backup","maintenance","screen","about"};
      webTarget = targets[row.arg];
      enter(Page::Web);
      break;
    }
    case Action::Ask: confirmation = Confirmation(row.arg); enter(Page::Confirm); break;
    case Action::Update: enter(Page::Update); break;
    case Action::Item: enter(Page::Item, row.arg); break;
    case Action::Move: ok = move(row.arg); break;
    case Action::Remove: {
      auto config = tracker::config();
      const int module = listModule(), item = current.index;
      if (module == 0) {  // clock zone
        auto next = displaySettings;
        if (next.count <= 1 || item >= next.count) { ok = false; break; }
        for (int i = item; i + 1 < next.count; ++i) { next.selected[i] = next.selected[i+1]; next.colors[i] = next.colors[i+1]; }
        --next.count;
        ok = save(next);
        if (ok) { resetClockAnimations(); clockGroup = 0; back(); }
        break;
      }
      if (module == 1 || module == 3) {
        if (module == 1) {
          if (config.cityCount <= 1 || item >= config.cityCount) { ok = false; break; }
          for (int i = item; i + 1 < config.cityCount; ++i) config.cities[i] = config.cities[i+1];
          --config.cityCount;
        } else {
          auto &market = config.markets[localMarket(config)];
          if (item >= market.count) { ok = false; break; }
          for (int i = item; i + 1 < market.count; ++i) memcpy(market.symbols[i], market.symbols[i+1], sizeof(market.symbols[i]));
          --market.count;
          market.symbols[market.count][0] = 0;
        }
        ok = tracker::save(config);  // names follow their symbols
        if (ok) back();
        break;
      }
      if (config.currencyCount <= 1 || current.index >= config.currencyCount) { ok = false; break; }
      for (int i = current.index; i + 1 < config.currencyCount; ++i) config.currencies[i] = config.currencies[i+1];
      --config.currencyCount;
      ok = tracker::save(config);
      if (ok) back();
      break;
    }
    case Action::Add: {
      if (current.page != Page::Choices) { enter(Page::Choices, -1); break; }
      auto config = tracker::config();
      if (config.currencyCount >= tracker::MAX_BTC_PAGES) { ok = false; break; }
      bool exists = false;
      for (int i = 0; i < config.currencyCount; ++i) exists |= config.currencies[i] == row.arg;
      if (exists) { ok = false; break; }
      config.currencies[config.currencyCount++] = row.arg;
      ok = tracker::save(config);
      if (ok) back();
      break;
    }
    case Action::Sample: {
      auto next = displaySettings;
      if (row.arg) next.system.brightRaw = displayRuntime.ambientRaw;
      else next.system.darkRaw = displayRuntime.ambientRaw;
      ok = controls::valid(next.system) && save(next);
      break;
    }
    case Action::Search: openSearch(row.arg); return;
    case Action::Feed: {
      auto feeds = tracker::feedConfig();
      if (row.arg >= feeds.count) { ok = false; break; }
      feeds.feeds[row.arg].enabled = !feeds.feeds[row.arg].enabled;
      ok = tracker::saveFeeds(feeds);
      break;
    }
    case Action::FeedRefresh: tracker::refreshFeeds(); break;
    case Action::Module: {
      auto next = displaySettings;
      next.enabledModules ^= 1u << row.arg;
      // Keep a page module, and refuse a switch that would not fit the 12-cell menu.
      ok = (next.enabledModules & modules::ALL) && menuFits(displaySettings.enabledModules, next.enabledModules) &&
           save(next);
      if (ok) {
        navigation.configure(next.enabledModules);
        tracker::setModules(next.singleScreen ? modules::ALL : next.enabledModules);
        if (!modules::enabled(next.enabledModules,5)) {
          mfa::lock();
          clearMfaPin();
        }
      }
      break;
    }
  }
  failed = !ok;
  redraw();
}

inline int rowCapacity() { return portrait() ? 6 : 4; }
constexpr int headerHeight = 40, rowHeight = 36, trackMargin = 24;
inline int trackY() { return portrait() ? 137 : 109; }

inline void setDraft(int value) {
  const auto field = Field(current.index);
  const auto range = limits(field);
  value = constrain(value, range.low, range.high);
  if (draft == value) return;
  draft = value;
  if (field == Field::Brightness) displayRuntime.preview(draft,millis());
  redraw();
}

inline void track(int x) {
  const auto range = limits(Field(current.index));
  const int width = lcd.width() - 2 * trackMargin;
  const int offset = constrain(x - trackMargin,0,width);
  if (offset == width) { setDraft(range.high); return; }
  const int step = lround(float(offset) * (range.high-range.low) / (width * range.step));
  setDraft(range.low + step * range.step);
}

inline void keepPreview(uint32_t now) {
  if (active && current.page == Page::Slider && current.index == int(Field::Brightness))
    displayRuntime.preview(draft, now);
}

inline bool drag(int x, int y, bool started) {
  static bool tracking = false;
  if (!active || current.page != Page::Slider) { tracking = false; return false; }
  if (started)
    tracking = x >= trackMargin-10 && x <= lcd.width()-trackMargin+10 && abs(y-trackY()) <= 19;
  if (tracking) track(x);
  return tracking;
}

inline String confirmText() {
  switch (confirmation) {
    case Confirmation::Language: {
      String message = text("local.languageConfirm");
      message.replace("{language}",languageNames[pendingLanguage]);
      return message;
    }
    case Confirmation::Reboot: return text("system.rebootConfirm");
    case Confirmation::WifiReset: return text("system.resetConfirm");
    case Confirmation::SdExport: return text("sdbackup.confirmExport");
    case Confirmation::SdImport: return text("sdbackup.confirm.all");
    case Confirmation::TouchCalibration: return text("touch.calConfirm");
    case Confirmation::AntiBurn: return text("burn.confirm");
    default: return text("mfa.lock");
  }
}

inline void touch(int x, int y) {
  const int width = lcd.width(), height = contentHeight(), bottom = height-36;
  if (y < headerHeight && x < 48) {
    failed = false;
    back();
    redraw();
    return;
  }
  if (current.page == Page::Language) {
    const int col = x * 2 / width, row = (y-headerHeight) / 42;
    const int index = row*2+col;
    if (y >= headerHeight && index >= 0 && index < 7 && y < headerHeight+4*42) {
      pendingLanguage = index;
      confirmation = Confirmation::Language;
      enter(Page::Confirm);
      redraw();
    }
    return;
  }
  if (current.page == Page::Slider) {
    const auto field = Field(current.index);
    if (y >= bottom && y < height) {
      if (x < width/2) { failed = false; back(); }
      else if (set(field,draft)) { failed = false; back(); }
      else failed = true;
      redraw();
    } else if (abs(y-trackY()) <= 19) track(x);
    else if (y >= trackY()+24 && y < trackY()+60)
      setDraft(draft + (x < width/2 ? -1 : 1) * limits(field).step);
    return;
  }
  if (current.page == Page::Confirm) {
    if (y < bottom || y >= height) return;
    if (x < width/2) { back(); redraw(); return; }
    if (confirmation == Confirmation::Reboot) ESP.restart();
    else if (confirmation == Confirmation::WifiReset) resetWifi();
    else if (confirmation == Confirmation::Lock) { mfa::lock(); clearMfaPin(); back(); }
    else if (confirmation == Confirmation::TouchCalibration) { back(); close(); requestTouchCalibration(); return; }
    else if (confirmation == Confirmation::AntiBurn) { back(); close(); requestAntiBurn(); return; }
    else if (confirmation == Confirmation::SdExport) {
      // Settings and stations to /oriel-config.json and /oriel-radio.json on the card.
      String error;
      sdbackup::Counts counts;
      const bool ok = sdbackup::exportConfig(displaySettings, error) && sdbackup::exportRadio(FIRMWARE_VERSION, counts, error);
      if (ok) sdNotice = text("sdbackup.exported");
      else { sdNotice = text("app.error"); sdNotice += ": "; sdNotice += error; }
      back();
      failed = !ok;
      redraw();
      return;
    }
    else if (confirmation == Confirmation::SdImport) {
      // Stations now, settings staged for the next start; then restart.
      String error;
      sdbackup::Counts counts;
      if (sdbackup::importRadio(counts, error) && sdbackup::stageConfig(prefs, error)) { delay(200); ESP.restart(); }
      sdNotice = text("app.error"); sdNotice += ": "; sdNotice += error;
      back();
      failed = true;
      redraw();
      return;
    }
    else {
      auto next = displaySettings;
      strlcpy(next.language,languageCodes[pendingLanguage],sizeof(next.language));
      if (save(next)) { back(); back(); }
      else { failed = true; redraw(); return; }
    }
    failed = false;
    redraw();
    return;
  }
  if (current.page == Page::Web || current.page == Page::Update) return;
  const List items = list();
  const int capacity = rowCapacity();
  if (y >= bottom && y < height) {
    if (x < width/2 && current.scroll >= capacity) current.scroll -= capacity;
    else if (x >= width/2 && current.scroll+capacity < items.size) current.scroll += capacity;
    redraw();
    return;
  }
  if (y < headerHeight || y >= headerHeight+rowHeight*capacity) return;
  const int index = current.scroll+(y-headerHeight)/rowHeight;
  if (index >= 0 && index < items.size) action(items.rows[index]);
}

inline void draw(lgfx::LGFX_Sprite &b) {
  const int width = lcd.width(), height = contentHeight(), bottom = height-36;
  const int capacity = rowCapacity();
  const List items = list();
  if (items.size && current.scroll >= items.size)
    current.scroll = ((items.size-1)/capacity)*capacity;
  const uint32_t surface = screenOutput::surface(0x152338);
  const uint32_t border = screenOutput::surface(0x293e57);
  const uint32_t primary = screenOutput::ink(0xffffff);
  const uint32_t accent = themes::palettes[screenOutput::theme].accent;
  const uint32_t background = screenOutput::background();
  for (int offset = 0; offset < height; offset += ROW_HEIGHT) {
    tracker::rowStart(b);
    const auto label = [&](const String &value,int x,int y,int available,uint32_t ink,
                           uint32_t bg,bool center=false) {
      if (value.isEmpty() || y-offset >= ROW_HEIGHT || y+18-offset <= 0) return;
      ui::setMenuFont(b);
      b.setTextSize(1);
      lcdText::paint(b,value,center ? x-available/2 : x,y-offset,available,ink,bg,center);
    };
    const auto rowLabel = [&](const String &value, int x, int y, int width, uint32_t ink) {
      if (width < 12 || value.isEmpty()) return;
      ui::setMenuFont(b);
      b.setTextSize(1);
      label(value,x,y+9,width,ink,surface);
    };
    const auto button = [&](int x,int y,int w,int h,const String &caption,bool selected=false) {
      if (y-offset >= ROW_HEIGHT || y+h-offset <= 0) return;
      b.fillRoundRect(x,y-offset,w,h,6,surface);
      b.drawRoundRect(x,y-offset,w,h,6,selected ? accent : border);
      label(caption,x+w/2,y+(h-14)/2,w-8,selected ? accent : primary,surface,true);
    };
    b.fillRect(0,-offset,width,38,surface);
    b.drawFastHLine(0,37-offset,width,border);
    button(4,3,42,31,depth ? "<" : "×");
    label(title(current.page),55,10,width-61,primary,surface);
    switch (current.page) {
      case Page::Language:
        for (int i=0; i<7; ++i)
          button(i%2*(width/2)+4,headerHeight+i/2*42,width/2-8,37,languageNames[i],
                 !strcmp(displaySettings.language,languageCodes[i]));
        break;
      case Page::Slider: {
        const auto field = Field(current.index);
        const auto range = limits(field);
        const int y = trackY(), w = width-2*trackMargin;
        const int knob = trackMargin + lround(float(draft-range.low)*w/max(1,range.high-range.low));
        label(valueLabel(field,draft),width/2,y-37,width-16,accent,background,true);
        b.fillRoundRect(trackMargin,y-3-offset,w,7,3,border);
        if (knob > trackMargin) b.fillRoundRect(trackMargin,y-3-offset,knob-trackMargin,7,3,accent);
        b.fillCircle(knob,y-offset,8,accent);
        button(4,y+24,width/2-8,33,"−");
        button(width/2+4,y+24,width/2-8,33,"+");
        button(4,bottom,width/2-8,33,text("button.cancel"));
        button(width/2+4,bottom,width/2-8,33,text("button.save"),true);
        break;
      }
      case Page::Confirm: {
        String message = confirmText(), line;
        ui::setMenuFont(b);
        b.setTextSize(1);
        int y = height/2-24;
        for (const char *p = message.c_str(); *p;) {
          const unsigned char lead = *p;
          const int size = lead < 0x80 ? 1 : lead < 0xe0 ? 2 : lead < 0xf0 ? 3 : 4;
          char glyph[5] = {};
          memcpy(glyph,p,size);
          p += size;
          if (line.length() && b.textWidth(line+glyph)>width-24) {
            label(line,width/2,y,width-24,primary,background,true);
            y += 20;
            line = "";
          }
          line += glyph;
        }
        label(line,width/2,y,width-24,primary,background,true);
        button(4,bottom,width/2-8,33,text("button.cancel"));
        button(width/2+4,bottom,width/2-8,33,text("local.confirm"),true);
        break;
      }
      case Page::Update: {  // the installer's address as a QR code: updates go over USB from a computer
        const int top = (height-120)/2-14;
        label(String(FIRMWARE_VERSION)+"  >  "+updateCheck::latest,width/2,top-24,width-14,primary,background,true);
        if (top-offset < ROW_HEIGHT && top+120-offset > 0)
          b.qrcode(updateCheck::INSTALLER,(width-120)/2,top-offset,120,1,true);
        label(text("update.howTo"),width/2,top+128,width-14,primary,background,true);
        label("caoshijun.github.io/oriel/install",width/2,top+150,width-14,primary,background,true);
        break;
      }
      case Page::Web:
        if (WiFi.status() == WL_CONNECTED) {
          const String address = String("http://")+WiFi.localIP().toString()+"/#"+webTarget;
          const int top = (height-130)/2;
          if (top-offset < ROW_HEIGHT && top+130-offset > 0)
            b.qrcode(address.c_str(),(width-130)/2,top-offset,130,1,true);
          label(address,width/2,top+140,width-14,primary,background,true);
        } else {
          label(text("system.connection"),width/2,height/2,width-14,primary,background,true);
        }
        break;
      default:
        for (int i=0; i<capacity && current.scroll+i<items.size; ++i) {
          const Row &row = items.rows[current.scroll+i];
          const int y = headerHeight+i*rowHeight;
          if (y-offset >= ROW_HEIGHT || y+33-offset <= 0) continue;
          b.fillRoundRect(4,y-offset,width-8,33,6,surface);
          int labelX = 30;
          const int middle = y+16-offset;
          if (current.page == Page::Root && current.scroll+i < 7)
            b.drawBitmap(10, middle-8, settingsIcons[current.scroll+i], 16, 16, accent);
          else if (row.action == Action::Edit) {
            b.drawFastHLine(10, middle, 12, accent);
            b.fillCircle(16, middle, 3, accent);
          } else if (row.action == Action::None) {
            b.drawCircle(16, middle, 3, border);
          } else {
            b.drawRoundRect(11, middle-5, 11, 11, 2, accent);
            if (row.value == "*") b.fillCircle(16, middle, 2, accent);
          }
          const bool clickable = row.action != Action::None;
          const int right = width-(clickable?26:9);
          ui::setMenuFont(b);
          b.setTextSize(1);
          const int measured = b.textWidth(row.value);
          const bool splitLine = measured && b.textWidth(row.label) + measured + 12 > right-labelX;
          if (splitLine) {
            label(row.label,labelX,y+1,right-labelX,primary,surface);
            label(row.value,labelX,y+17,right-labelX,accent,surface);
          } else {
            rowLabel(row.label,labelX,y,right-labelX-(measured ? measured+12 : 0),primary);
            if (measured) label(row.value,right-measured,y+9,measured,accent,surface);
          }
          if (clickable) label(">",width-19,y+9,10,accent,surface);
        }
        if (items.size>capacity) {
          if (current.scroll>0) button(4,bottom,width/3-8,33,"<");
          if (current.scroll+capacity<items.size) button(width*2/3+4,bottom,width/3-8,33,">");
          label(String(current.scroll/capacity+1)+"/"+((items.size+capacity-1)/capacity),
                width/2,bottom+9,width/3,primary,background,true);
        }
        break;
    }
    if (failed) {
      b.fillRect(49,2-offset,width-51,34,surface);
      label(text("app.error"),55,10,width-61,screenOutput::warning(),surface);
    }
    screenOutput::present(b,offset);
  }
  tracker::rowStart(b);
  drawFooter(b);
  screenOutput::present(b,height);
}
}
