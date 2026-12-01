#pragma once
// Alarm module page (group 0: next alarm + list, group 1: countdown / pomodoro) and the
// full-screen ring overlay. Included by main.cpp after portrait.h; draws in 74-line strips
// like every other page, so it needs no extra RAM.
#include "alarms.h"

namespace alarmScreen {
constexpr uint32_t ACCENT = 0xff8a65, TIMER_ACCENT = 0xfda4af;
static int listOffset = 0;  // first alarm row on the list page (4 rows at a time)

// Big digits in the clock's hour format (12-hour keeps "07:05"; the AM / PM word is shown
// beside them by the caller).
inline String hhmm(int hour, int minute) {
  char value[8];
  snprintf(value, sizeof(value), "%02d:%02d", displaySettings.clock12 ? (hour + 11) % 12 + 1 : hour, minute);
  return value;
}
// Compact list time: "07:00" or "7:00a" / "7:00p".
inline String listTime(int hour, int minute) {
  if (!displaySettings.clock12) return hhmm(hour, minute);
  char value[10];
  snprintf(value, sizeof(value), "%d:%02d%c", (hour + 11) % 12 + 1, minute, hour < 12 ? 'a' : 'p');
  return value;
}
inline String withPeriod(const String &value, int hour) {
  if (!displaySettings.clock12) return value;
  return value.length() ? String(periodText(hour)) + "  " + value : String(periodText(hour));
}
inline String clockOf(uint32_t seconds) {
  char value[12];
  if (seconds >= 3600) snprintf(value, sizeof(value), "%02lu:%02lu:%02lu", (unsigned long)(seconds / 3600 % 100),
                                (unsigned long)(seconds / 60 % 60), (unsigned long)(seconds % 60));
  else snprintf(value, sizeof(value), "%02lu:%02lu", (unsigned long)(seconds / 60), (unsigned long)(seconds % 60));
  return value;
}
// ---- Big digits ---------------------------------------------------------------------
// The clock's font, animation and first colour, or the alarm module's own (web page).
struct DigitStyle {
  bool regular;
  const clockfx::Settings *animation;
  uint32_t color;
};
inline DigitStyle digitStyle() {
  const auto &a = displaySettings.alarmDigits;
  if (a.follow) return {displaySettings.clockRegular, &displaySettings.animation, displaySettings.colors[0]};
  return {a.regular, &a.animation, a.color};
}
// One animation per place: next alarm, timer, ring screen.
static clockfx::Animation nextDigits, timerDigits, ringDigits;
// The digits of the group on screen (0: next alarm, 1: timers). The other group's flag is
// only updated while that group is drawn: once its digits had moved it stayed true and
// kept the main loop redrawing an unchanged page.
inline bool animating(int group) { return group % 2 == 0 ? nextDigits.animating : timerDigits.animating; }
inline int separator() { return digitStyle().animation->separator; }
// "HH:MM", "HH:MM:SS" or (minutesFirst) "MM:SS", centred in the box. Each pair animates
// with its own part of the style: hours, minutes, seconds (MM:SS uses minutes, seconds).
inline void digits(lgfx::LGFX_Sprite &b, clockfx::Animation &animation, const String &value, bool minutesFirst,
                   int x, int y, int w, int h, uint32_t bg, uint32_t color = 0, bool animate = true) {
  const DigitStyle style = digitStyle();
  const bool seconds = value.length() == 8;
  if (value.length() != 5 && !seconds) {  // not a time: plain digits
    numbers::value(b, value.c_str(), x, y, w, h, style.regular, color ? color : screenOutput::ink(style.color), bg, true);
    return;
  }
  clockfx::Settings fx = *style.animation;
  if (minutesFirst) {
    for (int i = 0; i < 2; ++i) { fx.effects[i] = style.animation->effects[i + 1]; fx.durations[i] = style.animation->durations[i + 1]; }
  }
  if (!animate) for (auto &effect : fx.effects) effect = 0;
  const numbers::Strike *font = clockFit(w, h, style.regular, seconds, false);
  if (!font) return;
  const uint32_t now = millis();
  animation.update(value.c_str(), now, fx, esp_random(), seconds);
  const int left = x + (w - clockTimeWidth(*font, seconds, false)) / 2;
  const int top = y + (h - font->height) / 2;
  largeClockDigits(b, animation, fx, *font, color ? color : screenOutput::ink(style.color), now, top, left, bg,
                   style.regular, seconds, false);
}
inline String daysText(uint8_t days) {
  if (!days) return text("alarm.once");
  if (days == 127) return text("alarm.everyday");
  if (days == 0x3e) return text("alarm.weekdays");
  if (days == 0x41) return text("alarm.weekend");
  const bool joined = !strcmp(displaySettings.language, "zh") || !strcmp(displaySettings.language, "ja");
  String result;
  for (int i = 1; i <= 7; ++i) {  // Monday first
    const int day = i % 7;
    if (!(days & (1 << day))) continue;
    if (result.length() && !joined) result += ' ';
    char key[8];
    snprintf(key, sizeof(key), "day.%d", day);
    result += text(key);
  }
  return result;
}
inline String untilText(long seconds) {
  const long minutes = max(1L, (seconds + 59) / 60);
  String value = text(minutes >= 60 ? "alarm.inHours" : "alarm.inMinutes");
  value.replace("{h}", String(minutes / 60));
  value.replace("{m}", String(minutes >= 60 ? minutes % 60 : minutes));
  return value;
}
inline String snoozeText(int minutes) {
  String value = text("alarm.snooze");
  value.replace("{m}", String(minutes));
  return value;
}
inline String alarmTitle(const alarms::Alarm &alarm) {
  return alarm.label[0] ? String(alarm.label) : String(text("nav.alarm"));
}
// Button row of the timer page (y range in content coordinates).
inline int buttonTop(bool vertical) { return vertical ? 210 : 152; }
inline int buttonHeight(bool vertical) { return vertical ? 72 : 60; }
inline int timerButton(int x, int y, bool vertical) {
  const int width = vertical ? 240 : 320, top = buttonTop(vertical);
  if (y < top || y >= top + buttonHeight(vertical) || x < 4 || x >= width - 4) return -1;
  return min(2, (x - 4) * 3 / (width - 8));
}
// Countdown presets under the progress bar while the timer is idle.
constexpr int PRESETS = 6;
static const uint8_t presetMinutes[PRESETS] = {1, 3, 5, 10, 15, 30};
struct Rect { int x, y, w, h; };
inline Rect presetBox(int i, bool vertical) {
  const int width = vertical ? 240 : 320, cw = (width - 8) / PRESETS;
  return {4 + i * cw + 2, vertical ? 148 : 120, cw - 4, vertical ? 40 : 28};
}
inline int timerPreset(int x, int y, bool vertical) {
  for (int i = 0; i < PRESETS; ++i) {
    const Rect r = presetBox(i, vertical);
    if (x >= r.x - 2 && x < r.x + r.w + 2 && y >= r.y && y < r.y + r.h) return i;
  }
  return -1;
}
inline void timerPress(int button, uint32_t now) {
  const auto state = alarms::timer(now);
  if (button == 0) alarms::addMinutes(5, now);
  else if (button == 1) {
    if (state.mode == alarms::TimerMode::Idle) alarms::startFocus(now);
    else if (state.running) alarms::pauseTimer(now);
    else alarms::resumeTimer(now);
  } else if (button == 2) alarms::resetTimer();
}

inline void drawPage(lgfx::LGFX_Sprite &b, int group, bool vertical) {
  const int width = vertical ? 240 : 320, height = vertical ? 296 : 222;
  const uint32_t bg = screenOutput::background();
  const time_t utc = time(nullptr);
  const uint32_t now = millis();
  const int fallback = displaySettings.selected[0];
  const auto &config = alarms::settings();
  time_t at = 0;
  int nextIndex = -1;
  const bool upcoming = alarms::next(utc, fallback, at, nextIndex);
  const auto state = alarms::timer(now);
  for (int offset = 0; offset < height; offset += ROW_HEIGHT) {
    tracker::rowStart(b);
    auto line = [&](const String &value, int x, int y, int w, int size, uint32_t color, bool center = false,
                    uint32_t fill = 0xffffffff) {
      lcdText::draw(b, value, x, y - offset, w, size, screenOutput::ink(color), fill == 0xffffffff ? bg : fill, center);
    };
    const uint32_t card = screenOutput::surface(0x132032);
    auto box = [&](int x, int y, int w, int h, uint32_t fill) {
      if (y - offset >= ROW_HEIGHT || y + h - offset <= 0) return;
      b.fillRoundRect(x, y - offset, w, h, 8, screenOutput::surface(fill));
    };
    if (group % 2 == 0) {
      line(text("nav.alarm"), 10, 8, width - 136, 18, ACCENT);
      if (config.count < alarms::MAX && 3 - offset < ROW_HEIGHT) {  // "+": new alarm (alarmEditor::listTap)
        b.fillRoundRect(width - 60, 3 - offset, 56, 26, 8, screenOutput::ink(ACCENT));
        b.fillRect(width - 39, 15 - offset, 14, 3, 0x0b1220);
        b.fillRect(width - 33, 9 - offset, 3, 14, 0x0b1220);
      }
      if (upcoming) {
        const auto &alarm = config.list[nextIndex];
        const int zone = alarms::zoneOf(alarm, fallback);
        const time_t local = at + offsetAt(at, zone) * 60;
        const String digits = hhmm(int(local % 86400 / 3600), int(local % 3600 / 60));
        char weekdayKey[12];
        snprintf(weekdayKey, sizeof(weekdayKey), "weekday.%d", alarms::weekday(local));
        const bool snoozed = nextIndex == alarms::snoozeIndex && at == alarms::snoozeUntil;
        const String when = withPeriod(String(text(weekdayKey)) + "  " + untilText(long(at - utc)),
                                       int(local % 86400 / 3600));
        const String detail = snoozed ? String(text("alarm.snoozed")) : alarmTitle(alarm);
        if (vertical) {
          alarmScreen::digits(b, nextDigits, digits, false, 10, 36 - offset, 220, 56, bg);
          line(when, 8, 108, 224, 14, 0x7dd3fc, true);
          line(detail, 8, 128, 224, 14, 0xcccccc, true);
          line(zoneName(zone, displaySettings.language), 8, 148, 224, 12, 0x8fa3bb, true);
        } else {
          alarmScreen::digits(b, nextDigits, digits, false, 10, 34 - offset, 150, 52, bg);
          line(when, 170, 36, 142, 14, 0x7dd3fc);
          line(detail, 170, 56, 142, 14, 0xcccccc);
          line(zoneName(zone, displaySettings.language), 170, 76, 142, 12, 0x8fa3bb);
        }
      } else {
        line(text("alarm.none"), 10, vertical ? 60 : 44, width - 20, 14, 0xcccccc, vertical);
        line(text("alarm.addHint"), 10, vertical ? 84 : 66, width - 20, 12, 0x8fa3bb, vertical);
      }
      const int top = vertical ? 170 : 104, rowHeight = vertical ? 30 : 28;
      if (listOffset >= config.count) listOffset = 0;
      const int shown = min(int(config.count) - listOffset, 4);
      for (int r = 0; r < shown; ++r) {
        const auto &alarm = config.list[listOffset + r];
        const int y = top + r * rowHeight;
        box(4, y, width - 8, rowHeight - 3, 0x132032);
        const int dotY = y + (rowHeight - 3) / 2 - offset;
        if (dotY > -6 && dotY < ROW_HEIGHT + 6)
          b.fillCircle(15, dotY, 4, screenOutput::ink(alarm.enabled ? 0x6de0a5 : 0x52627a));
        const uint32_t ink = alarm.enabled ? 0xffffff : 0x8fa3bb;
        const int textY = y + (rowHeight - 3 - 14) / 2;
        line(listTime(alarm.hour, alarm.minute), 26, textY, 48, 14, ink, false, card);
        line(daysText(alarm.days), 78, textY, vertical ? 64 : 90, 14, alarm.enabled ? 0xcccccc : 0x8fa3bb, false, card);
        const int labelX = vertical ? 146 : 172;
        String label = alarmTitle(alarm);
        if (alarm.sunrise) label = String(text("alarm.sunriseTag")) + " " + label;
        line(label, labelX, textY, width - labelX - 10, 14, ink, false, card);
      }
      if (config.count > 4 && 3 - offset < ROW_HEIGHT) {  // "1 / 2" pager left of "+"; tap for the other alarms
        b.fillRoundRect(width - 116, 3 - offset, 52, 26, 8, screenOutput::surface(0x26364b));
        lcdText::draw(b, String(listOffset / 4 + 1) + "/" + String((config.count + 3) / 4), width - 114, 10 - offset, 48, 12,
                      screenOutput::ink(), screenOutput::surface(0x26364b), true);
      }
    } else {
      const uint32_t accent = state.mode == alarms::TimerMode::Focus ? 0xf87171
                            : state.mode == alarms::TimerMode::Rest ? 0x6de0a5
                            : state.mode == alarms::TimerMode::Countdown ? 0x7dd3fc : TIMER_ACCENT;
      String title = text(state.mode == alarms::TimerMode::Focus ? "timer.focus"
                        : state.mode == alarms::TimerMode::Rest ? "timer.rest"
                        : state.mode == alarms::TimerMode::Countdown ? "timer.countdown" : "timer.title");
      if (state.round && state.mode != alarms::TimerMode::Countdown) {
        String round = text("timer.round");
        round.replace("{n}", String(state.round));
        title += "  " + round;
      }
      line(title, 10, 8, width - 20, 18, accent);
      const String digits = clockOf(state.mode == alarms::TimerMode::Idle ? config.focus * 60UL : state.remaining);
      // Idle: the focus length in grey; running: the remaining time in the digit colour.
      alarmScreen::digits(b, timerDigits, digits, digits.length() == 5, 10, (vertical ? 44 : 34) - offset, width - 20,
                          vertical ? 64 : 58, bg, state.mode == alarms::TimerMode::Idle ? screenOutput::ink(0x8fa3bb) : 0);
      const int barY = vertical ? 128 : 108;
      box(10, barY, width - 20, 8, 0x1d2b40);
      if (state.total && barY - offset < ROW_HEIGHT && barY + 8 - offset > 0) {
        const int filled = int((width - 20) * uint64_t(state.total - min(state.total, state.remaining)) / state.total);
        if (filled > 0) b.fillRoundRect(10, barY - offset, max(8, filled), 8, 4, screenOutput::ink(accent));
      }
      if (state.mode == alarms::TimerMode::Idle) {
        // Countdown presets: tap one to start (timerPreset()).
        for (int i = 0; i < PRESETS; ++i) {
          const Rect r = presetBox(i, vertical);
          box(r.x, r.y, r.w, r.h, 0x1d2b40);
          line(String(presetMinutes[i]) + "'", r.x + 2, r.y + (r.h - 14) / 2, r.w - 4, 14, 0x7dd3fc, true,
               screenOutput::surface(0x1d2b40));
        }
      } else {
        line(text(state.running ? "timer.running" : "timer.paused"), 10, barY + 16, width - 20, 12, 0x8fa3bb, true);
      }
      const char *labels[] = {"timer.plus5",
                              state.mode == alarms::TimerMode::Idle ? "timer.pomodoro"
                              : state.running ? "timer.pause" : "timer.resume",
                              "timer.reset"};
      const int top = buttonTop(vertical), h = buttonHeight(vertical), w = (width - 8) / 3;
      for (int i = 0; i < 3; ++i) {
        const int x = 4 + i * w;
        box(x + 2, top, w - 4, h, i == 1 ? 0x24324a : 0x132032);
        if (i == 1 && top - offset < ROW_HEIGHT && top + h - offset > 0)
          b.drawRoundRect(x + 2, top - offset, w - 4, h, 8, screenOutput::ink(accent));
        line(text(labels[i]), x + 6, top + (h - 14) / 2, w - 12, 14,
             i == 2 && state.mode == alarms::TimerMode::Idle ? 0x52627a : 0xffffff, true,
             screenOutput::surface(i == 1 ? 0x24324a : 0x132032));
      }
    }
    screenOutput::present(b, offset);
  }
}

// "AQI 42 良" for the morning brief (standard as on the air page).
inline String airLine(int city) {
  tracker::Air a;
  if (!tracker::air(city, a) || !a.valid) return "";
  const auto s = airQuality::resolve(tracker::airSettings().standard, !strcmp(displaySettings.language, "zh"));
  const int slot = s == airQuality::US ? 0 : s == airQuality::EU ? 1 : 2;
  if (a.aqi[slot] == airQuality::MISSING) return "";
  char key[16];
  snprintf(key, sizeof(key), "air.%s.%d", s == airQuality::US ? "us" : s == airQuality::EU ? "eu" : "cn",
           airQuality::level(s, a.aqi[slot]));
  return String("AQI ") + a.aqi[slot] + " " + text(key);
}
// Full-screen ring overlay. The backlight and the rear LED flash (display runtime
// override); the background tint alternates every 500 ms as well.
inline void drawRing(lgfx::LGFX_Sprite &b, bool vertical) {
  const int width = vertical ? 240 : 320, height = vertical ? 320 : 240;
  const uint32_t now = millis();
  const bool phase = (now / 500) & 1;
  const auto kind = alarms::ringing();
  const auto &config = alarms::settings();
  const int index = alarms::ringingIndex();
  const bool isAlarm = kind == alarms::ALARM && index >= 0 && index < config.count;
  const bool isEvent = kind == alarms::EVENT;
  const uint32_t accent = kind == alarms::ALARM ? ACCENT : kind == alarms::TIMER ? 0x7dd3fc
                        : kind == alarms::FOCUS_DONE ? 0x6de0a5 : isEvent ? 0x93c5fd : 0xf87171;
  const uint32_t bg = phase ? screenOutput::surface(0x2a160f) : screenOutput::background();
  const int zone = isAlarm ? alarms::zoneOf(config.list[index], displaySettings.selected[0]) : displaySettings.selected[0];
  const time_t utc = time(nullptr);
  const time_t local = utc + offsetAt(utc, zone) * 60;
  const String digits = utc > 1577836800 ? hhmm(int(local % 86400 / 3600), int(local % 3600 / 60)) : String("--:--");
  String title = isAlarm ? alarmTitle(config.list[index])
               : isEvent ? String(alarms::eventText())
               : String(text(kind == alarms::TIMER ? "timer.done" : kind == alarms::FOCUS_DONE ? "timer.focusDone" : "timer.restDone"));
  String subtitle = isAlarm ? String(zoneName(zone, displaySettings.language)) : isEvent ? String(text("calendar.reminder")) : "";
  if (isAlarm && alarms::ringCard) {
    const radio::Status status = radio::status();
    if (status.track[0]) subtitle = status.track;
  } else if (isAlarm && alarms::ringRadio) {
    radio::Station station;
    const radio::Status status = radio::status();
    if (alarms::stationOf(config.list[index], station)) {
      subtitle = station.name;
      subtitle += status.title[0] ? String("  ·  ") + status.title
                : String("  ·  ") + text(status.state == radio::State::Playing ? "radio.live" : "radio.connecting");
    }
  }
  if (utc > 1577836800 && (isAlarm || isEvent)) subtitle = withPeriod(subtitle, int(local % 86400 / 3600));
  if (kind == alarms::FOCUS_DONE || kind == alarms::REST_DONE) {
    const auto state = alarms::timer(now);
    subtitle = clockOf(state.remaining);
  }
  // Morning brief: first weather city, BTC and the first stock market's first quote.
  String brief[3];
  int briefLines = 0;
  if (isAlarm && config.brief) {
    const auto data = tracker::snapshot();
    const auto &weather = data.weather[0];
    if (data.config.cityCount && weather.valid) {
      brief[briefLines] = String(data.config.cities[0].city) + " " +
                          String(tracker::displayTemperature(weather.temperature, data.config.fahrenheit), 1) +
                          (data.config.fahrenheit ? "°F " : "°C ") + tracker::weatherLabel(weather.code, displaySettings.language);
      // Air quality joins the weather line (module on and data present).
      if (modules::enabled(displaySettings.enabledModules, modules::AIR_PAGE)) {
        const String air = airLine(0);
        if (air.length()) brief[briefLines] += "  " + air;
      }
      ++briefLines;
    }
    const int currency = data.config.currencies[0];
    const auto btc = tracker::converted(data, currency);
    if (btc.valid)
      brief[briefLines++] = String("BTC ") + String(btc.price, 0) + " " + market::currencyCodes[currency] + "  " +
                            (btc.percent >= 0 ? "+" : "") + String(btc.percent, 2) + "%";
    tracker::MarketView view;
    if (tracker::firstMarket(view) && view.config.count && view.state.quotes[0].valid) {
      const auto &info = stocks::markets[view.market];
      const auto &quote = view.state.quotes[0];
      brief[briefLines++] = String(view.names.names[0][0] ? view.names.names[0] : view.config.symbols[0]) + " " +
                            String(quote.price, int(info.decimals)) + "  " + (quote.percent >= 0 ? "+" : "") +
                            String(quote.percent, 2) + "%";
    }
  }
  const char *rightKey = kind == alarms::FOCUS_DONE || kind == alarms::REST_DONE ? "timer.ok" : "alarm.dismiss";
  const String left = isAlarm ? snoozeText(config.list[index].snooze)
                    : String(text(kind == alarms::TIMER ? "timer.plus5" : "timer.stop"));
  const uint8_t *icon = kind == alarms::ALARM ? menuIcons::get(7, 64) : isEvent ? menuIcons::get(10, 64) : menuTimer;
  const int buttonY = vertical ? 262 : 192, buttonH = vertical ? 52 : 42;
  for (int offset = 0; offset < height; offset += ROW_HEIGHT) {
    b.fillSprite(bg);
    auto line = [&](const String &value, int x, int y, int w, int size, uint32_t color, bool center = true) {
      lcdText::draw(b, value, x, y - offset, w, size, screenOutput::ink(color), bg, center);
    };
    const int iconY = vertical ? 14 : 6;
    if (iconY - offset < ROW_HEIGHT && iconY + 64 - offset > 0)
      b.drawBitmap((width - 64) / 2, iconY - offset, icon, 64, 64, screenOutput::ink(phase ? 0xffffff : accent));
    // The ring screen flashes its background twice a second: digits without animation.
    alarmScreen::digits(b, ringDigits, digits, false, 10, (vertical ? 88 : 72) - offset, width - 20, vertical ? 60 : 54,
                        bg, 0, false);
    // Reminder titles are the user's own text: 24 px uses efontCN first in every language.
    if (isEvent) line(title, 8, vertical ? 158 : 130, width - 16, 24, accent);
    else line(title, 8, vertical ? 164 : 136, width - 16, 18, accent);
    if (subtitle.length()) line(subtitle, 8, vertical ? 188 : 160, width - 16, 12, 0xcccccc);
    if (vertical) {
      for (int i = 0; i < briefLines; ++i) line(brief[i], 8, 206 + i * 17, width - 16, 12, 0xffffff);
    } else if (briefLines) {
      String joined = brief[0];
      for (int i = 1; i < briefLines; ++i) joined += "  ·  " + brief[i];
      line(joined, 8, 174, width - 16, 12, 0xffffff);
    }
    const int half = width / 2;
    if (isEvent) {  // one full-width button: any tap dismisses a reminder
      if (buttonY - offset < ROW_HEIGHT && buttonY + buttonH - offset > 0)
        b.fillRoundRect(6, buttonY - offset, width - 12, buttonH, 10, screenOutput::ink(accent));
      lcdText::draw(b, text("alarm.dismiss"), 12, buttonY + (buttonH - 14) / 2 - offset, width - 24, 14, 0x0b1220,
                    screenOutput::ink(accent), true);
      screenOutput::present(b, offset);
      continue;
    }
    if (buttonY - offset < ROW_HEIGHT && buttonY + buttonH - offset > 0) {
      b.fillRoundRect(6, buttonY - offset, half - 10, buttonH, 10, screenOutput::surface(0x1d2b40));
      b.fillRoundRect(half + 4, buttonY - offset, half - 10, buttonH, 10, screenOutput::ink(accent));
    }
    lcdText::draw(b, left, 12, buttonY + (buttonH - 14) / 2 - offset, half - 22, 14, screenOutput::ink(),
                  screenOutput::surface(0x1d2b40), true);
    lcdText::draw(b, text(rightKey), half + 10, buttonY + (buttonH - 14) / 2 - offset, half - 22, 14,
                  0x0b1220, screenOutput::ink(accent), true);
    screenOutput::present(b, offset);
  }
}
}  // namespace alarmScreen
