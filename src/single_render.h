#pragma once
// Single-screen view (single_screen.h): four cells chosen on the web page. Included by
// main.cpp after the page screens; draws in 74-line strips like every other page.

namespace singleCell {
// Small drawings for the cells, built from primitives (all clipped by the strip sprite).
// Weather symbol from the WMO code in a 32 x 32 box: sun, sun behind a cloud, cloud, fog,
// rain, snow, thunderstorm.
inline void weatherGlyph(lgfx::LGFX_Sprite &b, int code, int x, int y) {
  if (y >= b.height() || y + 32 <= 0) return;
  const uint32_t sun = screenOutput::ink(0xfacc15), grey = screenOutput::ink(0xcbd5e1);
  auto sunAt = [&](int cx, int cy, int r) {
    b.fillCircle(cx, cy, r, sun);
    for (int i = 0; i < 8; ++i) {
      const float a = i * 0.7853982f;
      b.drawLine(cx + int(cosf(a) * (r + 3)), cy + int(sinf(a) * (r + 3)), cx + int(cosf(a) * (r + 6)),
                 cy + int(sinf(a) * (r + 6)), sun);
    }
  };
  auto cloudAt = [&](int top) {
    b.fillCircle(x + 10, y + top + 11, 6, grey);
    b.fillCircle(x + 17, y + top + 7, 7, grey);
    b.fillCircle(x + 24, y + top + 11, 5, grey);
    b.fillRoundRect(x + 4, y + top + 9, 26, 9, 4, grey);
  };
  const bool fog = code == 45 || code == 48;
  const bool snow = (code >= 71 && code <= 77) || code == 85 || code == 86;
  const bool thunder = code >= 95;
  const bool rain = (code >= 51 && code <= 67) || (code >= 80 && code <= 82);
  if (code == 0) { sunAt(x + 16, y + 16, 8); return; }
  if (fog) {
    for (int i = 0; i < 4; ++i) b.fillRoundRect(x + (i % 2 ? 7 : 3), y + 6 + i * 6, 22, 3, 1, grey);
    return;
  }
  if (code <= 2) { sunAt(x + 11, y + 11, 5); cloudAt(10); return; }
  if (!rain && !snow && !thunder) { cloudAt(6); return; }
  cloudAt(2);
  if (thunder) {
    b.fillTriangle(x + 18, y + 19, x + 12, y + 26, x + 17, y + 26, sun);
    b.fillTriangle(x + 15, y + 25, x + 20, y + 25, x + 13, y + 32, sun);
  } else if (snow) {
    for (int i = 0; i < 3; ++i) {
      b.fillCircle(x + 9 + i * 8, y + 24 + (i % 2) * 4, 1, screenOutput::ink(0xffffff));
      b.drawPixel(x + 13 + i * 8, y + 29 - (i % 2) * 4, screenOutput::ink(0xffffff));
    }
  } else {
    for (int i = 0; i < 3; ++i)
      for (int k = 0; k < 2; ++k) b.drawLine(x + 11 + i * 7 + k, y + 22, x + 8 + i * 7 + k, y + 29, screenOutput::ink(0x38bdf8));
  }
}
// Bell, 12 x 12.
inline void bell(lgfx::LGFX_Sprite &b, int x, int y, uint32_t color) {
  if (y >= b.height() || y + 12 <= 0) return;
  b.fillCircle(x + 6, y + 5, 4, color);
  b.fillRect(x + 2, y + 5, 9, 4, color);
  b.fillRect(x + 1, y + 9, 11, 1, color);
  b.fillRect(x + 5, y, 3, 2, color);
  b.fillRect(x + 5, y + 11, 3, 1, color);
}
// Six level colours side by side with a marker over the current index.
inline void aqiBar(lgfx::LGFX_Sprite &b, airQuality::Standard s, int aqi, int level, int x, int y, int w) {
  if (y - 6 >= b.height() || y + 5 <= 0) return;
  const int part = w / 6;
  for (int i = 0; i < 6; ++i)
    b.fillRect(x + i * part, y, part - 1, 4, screenOutput::ink(airQuality::color(s, i)));
  if (level < 0) return;
  static const int common[] = {0, 50, 100, 150, 200, 300, 500}, europe[] = {0, 20, 40, 60, 80, 100, 150};
  const int *limits = s == airQuality::EU ? europe : common;
  float inside = float(aqi - limits[level]) / (limits[level + 1] - limits[level]);
  inside = inside < 0 ? 0 : inside > 1 ? 1 : inside;
  const int at = x + level * part + int(inside * (part - 1));
  b.fillTriangle(at - 4, y - 6, at + 4, y - 6, at, y - 1, screenOutput::ink(0xffffff));
}
inline void progress(lgfx::LGFX_Sprite &b, int x, int y, int w, float done, uint32_t color) {
  if (y >= b.height() || y + 4 <= 0) return;
  b.fillRoundRect(x, y, w, 4, 2, screenOutput::surface(0x26364b));
  const int filled = int(w * (done < 0 ? 0 : done > 1 ? 1 : done));
  if (filled >= 4) b.fillRoundRect(x, y, filled, 4, 2, color);
}
// Where `value` sits between the day's low and high.
inline void rangeBar(lgfx::LGFX_Sprite &b, int x, int y, int w, double low, double high, double value, uint32_t color) {
  if (y - 3 >= b.height() || y + 6 <= 0) return;
  b.fillRoundRect(x, y, w, 4, 2, screenOutput::surface(0x26364b));
  if (!(high > low)) return;
  double at = (value - low) / (high - low);
  at = at < 0 ? 0 : at > 1 ? 1 : at;
  const int px = x + 3 + int(at * (w - 6));
  b.fillRoundRect(x, y, px - x, 4, 2, color);
  b.fillCircle(px, y + 1, 4, screenOutput::ink(0xffffff));
}
// Up / down triangle, 9 x 8.
inline void trend(lgfx::LGFX_Sprite &b, int x, int y, bool up, uint32_t color) {
  if (y >= b.height() || y + 8 <= 0) return;
  if (up) b.fillTriangle(x, y + 7, x + 8, y + 7, x + 4, y, color);
  else b.fillTriangle(x, y, x + 8, y, x + 4, y + 7, color);
}
}  // namespace singleCell

// One cell. `offset` is the strip's first screen row.
void drawSingleCell(lgfx::LGFX_Sprite &b, const singleView::Cell &cell, const singleView::Rect &r, bool vertical,
                    int offset, const tracker::Snapshot &data, time_t now, uint32_t frame,
                    int &animatedTop, int &animatedBottom) {
  if (r.y - offset >= ROW_HEIGHT || r.y + r.h - offset <= 0) return;
  const uint32_t bg = screenOutput::background();
  const char *language = displaySettings.language;
  auto line = [&](const String &value, int x, int y, int w, int size, uint32_t color, bool center = false) {
    lcdText::draw(b, value, x, y - offset, w, size, screenOutput::ink(color), bg, center);
  };
  // Every cell: a title with a coloured tick, a big value, one or two lines of detail.
  // Landscape stacks them; portrait puts the details to the right of the value.
  const int titleY = r.y + (vertical ? 4 : 6);
  const int valueX = r.x + 8, valueY = r.y + (vertical ? 22 : 26);
  const int valueW = vertical ? 128 : r.w - 16, valueH = vertical ? 34 : 36;
  const int detailX = vertical ? r.x + 142 : r.x + 8, detailW = vertical ? 92 : r.w - 16;
  auto detailY = [&](int i) { return vertical ? r.y + 24 + i * 17 : r.y + 72 + i * 18; };
  // `rightW` pixels at the right of the title row stay free (page number, AM / PM).
  auto title = [&](const String &value, uint32_t accent, int rightW = 0) {
    b.fillRect(r.x + 8, titleY + 1 - offset, 3, 13, screenOutput::ink(accent));
    line(value, r.x + 16, titleY, r.w - 24 - rightW, 14, 0xdbe4f0);
  };
  const uint32_t MUTED = 0x8fa3bb, SOFT = 0xcccccc;
  const auto &config = data.config;
  switch (cell.kind) {
    case singleView::CLOCK: {
      const int slot = cell.index < displaySettings.count ? cell.index : 0;
      // The clock page's own card: zone, animated digits, date (portrait: side by side).
      ClockCard card = makeClockCard(slot, r.x, r.y, r.w, r.h, vertical, vertical ? 2 : 3, now, frame);
      if (displaySettings.clock12) {
        // No room for AM / PM and the zone abbreviation here: the zone name is in the title.
        const String tail = String(" ") + zoneState(now, displaySettings.selected[slot]).abbreviation;
        String &text = vertical ? card.weekday : card.details;
        if (text.endsWith(tail)) text.remove(text.length() - tail.length());
        text.trim();
      }
      drawClockCard(card, offset, frame, animatedTop, animatedBottom);
      break;
    }
    case singleView::WEATHER: {
      // Symbol and temperature, then the condition, humidity and today's high / low.
      const int city = cell.index < config.cityCount ? cell.index : 0;
      const auto &w = data.weather[city];
      title(config.cities[city].city, 0x7dd3fc);
      if (w.valid) singleCell::weatherGlyph(b, w.code, valueX, valueY + (valueH - 32) / 2 - offset);
      tracker::drawTemperature(b, w, config.fahrenheit, displaySettings.weatherRegular, valueX + 38, valueY - offset,
                               valueW - 38, valueH, screenOutput::ink(w.ok ? 0x7dd3fc : SOFT));
      const String condition = w.valid ? String(tracker::weatherLabel(w.code, language)) : String("--");
      const String humidity = String(text("status.humidity")) + " " + (w.valid ? String(w.humidity) + "%" : "--");
      const String range = w.valid ? String(int(lroundf(tracker::displayTemperature(w.high, config.fahrenheit)))) + "° / " +
                                         String(int(lroundf(tracker::displayTemperature(w.low, config.fahrenheit)))) + "°"
                                   : String();
      line(condition, detailX, detailY(0), detailW, 14, 0xffffff);
      if (vertical) {
        line(humidity, detailX, detailY(1) + 1, detailW, 12, SOFT);
        line(range, detailX, detailY(2) + 1, detailW, 12, MUTED);
      } else {
        line(humidity, detailX, detailY(1), 84, 12, SOFT);
        line(range, detailX + 86, detailY(1), detailW - 86, 12, MUTED);
      }
      break;
    }
    case singleView::AIR: {
      // Index in its level colour, the six levels with a marker, level and main pollutant.
      const int city = cell.index < config.cityCount ? cell.index : 0;
      const auto standard = airScreen::standard();
      int aqi = 0, level = -1;
      uint32_t color = SOFT;
      const bool ok = airScreen::current(city, aqi, level, color);
      static tracker::Air air;
      String primary;
      const int k = airScreen::slot(standard);
      if (ok && tracker::air(city, air) && air.primary[k] < 6) primary = airQuality::pollutantNames[air.primary[k]];
      title(String(config.cities[city].city) + " · " + airScreen::standardLabel(standard), ok ? color : MUTED);
      numbers::value(b, ok ? String(aqi).c_str() : "--", valueX, valueY - offset, valueW, vertical ? 26 : 30,
                     displaySettings.weatherRegular, screenOutput::ink(ok ? color : SOFT), bg, false);
      singleCell::aqiBar(b, standard, aqi, ok ? level : -1, valueX, (vertical ? r.y + 62 : r.y + 70) - offset, valueW);
      const String levelName = ok ? airScreen::levelText(standard, level) : String("--");
      if (vertical) {
        line(levelName, detailX, detailY(0), detailW, 14, ok ? color : MUTED);
        if (primary.length()) line(String(text("air.primary")) + " " + primary, detailX, detailY(1) + 3, detailW, 12, SOFT);
      } else {
        line(primary.length() ? levelName + " · " + primary : levelName, detailX, r.y + 84, detailW, 14, ok ? color : MUTED);
      }
      break;
    }
    case singleView::CALENDAR: {
      // Today's items, paged and scrolled like the calendar's own lists. Timed items that
      // have passed are dimmed, the next one is highlighted.
      const long day = calendarScreen::today();
      String heading = text("calendar.today");
      if (day >= 0) {
        int y, m, d;
        lunar::civilFromDays(day, y, m, d);
        char key[16], date[8];
        snprintf(key, sizeof(key), "weekday.%d", lunar::weekday(y, m, d));
        snprintf(date, sizeof(date), "%02d-%02d", m, d);
        heading += String(" · ") + date + " " + text(key);
      }
      static calendarScreen::DayItem items[calendarScreen::DAY_ITEMS];
      static long itemsDay = -2;
      static uint32_t itemsRevision = 0, itemsFeeds = 0;
      static int count = 0;
      static String laterName, laterWhen;  // with nothing today: the next event
      if (itemsDay != day || itemsRevision != calendarStore::revision || itemsFeeds != tracker::feedVersion()) {
        count = day >= 0 ? calendarScreen::dayItems(day, items) : 0;
        laterName = laterWhen = "";
        if (!count && day >= 0) {
          const auto upcoming = calendarScreen::agenda(day + 1);
          if (upcoming.count) {
            int y, m, d;
            lunar::civilFromDays(upcoming.day[0], y, m, d);
            char date[8];
            snprintf(date, sizeof(date), "%02d-%02d", m, d);
            laterWhen = date;
            laterName = upcoming.name[0];
          }
        }
        itemsDay = day;
        itemsRevision = calendarStore::revision;
        itemsFeeds = tracker::feedVersion();
      }
      const int rows = vertical ? 3 : 4, rowH = vertical ? 16 : 20, top = r.y + (vertical ? 23 : 27);
      const int pages = (count + rows - 1) / rows;
      title(heading, calendarScreen::ACCENT, pages > 1 ? 30 : 0);
      if (!count) {
        line(text("single.todayEmpty"), r.x + 8, top + (vertical ? 4 : 12), r.w - 16, 14, MUTED, true);
        if (laterName.length()) {
          const int y = top + (vertical ? 26 : 40);
          line(laterWhen, r.x + 12, y + 1, 36, 12, 0x7dd3fc);
          line(laterName, r.x + 50, y, r.w - 62, 14, SOFT);
        }
        break;
      }
      const int first = calendarScreen::pageOf(count, rows, millis()) * rows;
      if (pages > 1) line(String(first / rows + 1) + "/" + String(pages), r.x + r.w - 36, titleY + 1, 30, 12, MUTED, true);
      const time_t local = now + offsetAt(now, displaySettings.selected[0]) * 60;
      const int minuteNow = int(local % 86400 / 60);
      int upNext = -1;
      for (int i = 0; i < count && upNext < 0; ++i)
        if (items[i].minute >= minuteNow) upNext = i;
      for (int i = 0; i < rows && first + i < count; ++i) {
        const auto &item = items[first + i];
        const bool timed = item.minute >= 0, past = timed && item.minute < minuteNow, next = first + i == upNext;
        const int y = top + i * rowH;
        const uint32_t fill = next ? screenOutput::surface(0x18304a) : bg;
        if (next) b.fillRoundRect(r.x + 4, y - 2 - offset, r.w - 8, rowH - 1 + (vertical ? 1 : 0), 4, fill);
        b.fillCircle(r.x + 11, y + 7 - offset, 2, screenOutput::ink(past ? 0x4b5a70 : item.color));
        const String when = timed ? calendarScreen::timeText(item.minute) : String(text("calendar.allDay"));
        const int whenW = 44;
        lcdText::draw(b, when, r.x + 18, y + 1 - offset, whenW, 12,
                      screenOutput::ink(past ? 0x5c6b80 : timed ? 0x7dd3fc : MUTED), fill, false);
        lcdText::draw(b, item.name, r.x + 20 + whenW, y - offset, r.w - 28 - whenW, 14,  // scrolls when long
                      screenOutput::ink(past ? 0x6b7a90 : item.color), fill, false);
      }
      break;
    }
    case singleView::ALARM: {
      // Next alarm: its time in the alarm digit style, how long until it rings (scrolls).
      time_t at;
      int index;
      const auto &alarmConfig = alarms::settings();
      const bool upcoming = now > 1577836800 && alarms::next(now, displaySettings.selected[0], at, index);
      String heading = text("nav.alarm");
      String digits = "--:--", until = text("alarm.none"), weekday, period;
      if (upcoming) {
        const auto &alarm = alarmConfig.list[index];
        const time_t local = at + offsetAt(at, alarms::zoneOf(alarm, displaySettings.selected[0])) * 60;
        const int hour = int(local % 86400 / 3600);
        digits = alarmScreen::hhmm(hour, int(local % 3600 / 60));
        if (displaySettings.clock12) period = periodText(hour);
        if (alarm.label[0]) heading = alarm.label;
        char key[12];
        snprintf(key, sizeof(key), "weekday.%d", alarms::weekday(local));
        weekday = text(key);
        until = alarmScreen::untilText(long(at - now));
      }
      const int periodW = period.length() ? 40 : 0;
      singleCell::bell(b, r.x + 8, titleY + 1 - offset, screenOutput::ink(upcoming ? alarmScreen::ACCENT : MUTED));
      line(heading, r.x + 25, titleY, r.w - 33 - periodW, 14, upcoming ? alarmScreen::ACCENT : MUTED);
      if (periodW) line(period, r.x + r.w - 8 - periodW, titleY + 1, periodW, 12, SOFT, true);
      alarmScreen::digits(b, alarmScreen::nextDigits, digits, false, valueX, valueY - offset, valueW, valueH, bg,
                          upcoming ? 0 : screenOutput::ink(0x4b5a70), false);
      if (!upcoming) {
        line(until, detailX, vertical ? detailY(0) + 8 : detailY(0) + 4, detailW, vertical ? 12 : 14, MUTED, !vertical);
      } else if (vertical) {
        line(weekday, detailX, detailY(0), detailW, 14, 0xffffff);
        line(until, detailX, detailY(1) + 3, detailW, 12, 0x7dd3fc);
      } else {
        line(weekday, detailX, detailY(0) - 2, detailW, 14, 0xffffff, true);
        line(until, detailX, detailY(1) - 1, detailW, 12, 0x7dd3fc, true);
      }
      break;
    }
    case singleView::DATE: {
      // Day of the month, big; month and weekday beside it; the lunar date and today's
      // festival or solar term below (to the right in portrait).
      const long day = calendarScreen::today();
      int y = 0, m = 0, d = 0;
      if (day >= 0) lunar::civilFromDays(day, y, m, d);
      char key[16], monthKey[12];
      snprintf(key, sizeof(key), "weekday.%d", day >= 0 ? lunar::weekday(y, m, d) : 0);
      snprintf(monthKey, sizeof(monthKey), "month.%d", m ? m : 1);
      title(day >= 0 ? String(y) : String("--"), 0x93c5fd);
      const int dayW = vertical ? 54 : 62;
      numbers::value(b, day >= 0 ? String(d).c_str() : "--", valueX, valueY - offset, dayW, valueH,
                     displaySettings.clockRegular, screenOutput::ink(0xffffff), bg, true);
      if (day < 0) break;
      const int sideX = valueX + dayW + 8, sideW = (vertical ? 134 : r.w - 8) - dayW - 16;
      line(text(monthKey), sideX, valueY + 1, sideW, 14, 0xffffff);
      line(text(key), sideX, valueY + 19, sideW, 14, 0x7dd3fc);
      String special;
      uint32_t specialColor = calendarScreen::FESTIVAL;
      String lunarLine;
      if (calendarScreen::lunarShown()) {
        lunar::Date l;
        if (lunar::fromDays(day, l)) {
          char month[16], dayName[8];
          lunar::monthName(l.month, l.leap, month);
          lunar::dayName(l.day, dayName);
          lunarLine = String(month) + dayName;
        }
        const auto f = lunar::festival(day);
        const int term = lunar::solarTerm(y, m, d);
        if (f != lunar::NONE) special = lunar::festivalNames[f];
        else if (term >= 0) { special = lunar::termNames[term]; specialColor = calendarScreen::TERM; }
      }
      if (vertical) {
        if (lunarLine.length())
          calendarScreen::cjk(b, lunarLine.c_str(), detailX, detailY(0) - offset, detailW, 14, screenOutput::ink(SOFT), bg, false);
        if (special.length())
          calendarScreen::cjk(b, special.c_str(), detailX, detailY(1) + 3 - offset, detailW, 14, screenOutput::ink(specialColor), bg, false);
      } else if (lunarLine.length() || special.length()) {
        const String both = lunarLine + (lunarLine.length() && special.length() ? "  " : "") + special;
        calendarScreen::cjk(b, both.c_str(), detailX, detailY(0) + 4 - offset, detailW, 14,
                            screenOutput::ink(special.length() ? specialColor : SOFT), bg, false);
      }
      break;
    }
    case singleView::BITCOIN: {
      // BTC in one of the chosen quote currencies: price, where it sits in the 24 h
      // range, 24 h change.
      const int currency = config.currencies[(cell.index < config.currencyCount ? cell.index : 0) % max(1, int(config.currencyCount))];
      const auto btc = tracker::converted(data, currency);
      const bool up = btc.percent >= 0;
      const uint32_t trendColor = !btc.valid ? MUTED : up ? 0x4ade80 : 0xf87171;
      title(String("BTC / ") + market::currencyCodes[currency], 0xf7931a);
      numbers::value(b, btc.valid ? String(btc.price, currency == 3 ? 0 : 2).c_str() : "--", valueX, valueY - offset, valueW,
                     vertical ? 28 : 32, displaySettings.bitcoinRegular, screenOutput::ink(btc.ok ? 0xffffff : SOFT), bg, false);
      singleCell::rangeBar(b, valueX, (vertical ? r.y + 62 : r.y + 69) - offset, valueW, btc.low, btc.valid ? btc.high : btc.low,
                           btc.price, screenOutput::ink(0xf7931a));
      const String change = btc.valid ? (up ? "+" : "") + String(btc.percent, 2) + "%" : String("--");
      const int changeY = vertical ? detailY(0) : r.y + 84;
      if (btc.valid) singleCell::trend(b, detailX, changeY + 3 - offset, up, screenOutput::ink(trendColor));
      line(change, detailX + 13, changeY, 70, 14, trendColor);
      if (!btc.valid) break;
      const int digits = currency == 3 ? 0 : btc.high >= 10000 ? 0 : 2;
      if (vertical) {
        line(String("H ") + String(btc.high, digits), detailX, detailY(1) + 1, detailW, 12, SOFT);
        line(String("L ") + String(btc.low, digits), detailX, detailY(2), detailW, 12, MUTED);
      } else {
        line("24h", detailX + detailW - 30, changeY + 1, 30, 12, MUTED, true);
      }
      break;
    }
    case singleView::STOCKS: {
      // One stock page (market): name, price and change per line, paged like the
      // calendar; a dot shows whether the regular session is open (holidays unknown).
      static tracker::MarketView view;
      if (!tracker::marketView(cell.index, view) && !tracker::marketView(0, view)) {
        title(text("market.none"), MUTED);
        break;
      }
      const auto &info = stocks::markets[view.market];
      const int zone = zoneIndex(info.zone);
      bool open = false;
      if (zone >= 0 && now > 1577836800) {
        const time_t local = now + offsetAt(now, zone) * 60;
        const int day = alarms::weekday(local), minute = int(local % 86400 / 60);
        open = day != 0 && day != 6 && minute >= info.open && minute < info.close;
      }
      const int count = view.config.count;
      const int rows = vertical ? 3 : 4, rowH = vertical ? 16 : 20, top = r.y + (vertical ? 23 : 27);
      const int pages = (count + rows - 1) / rows;
      title(String(text(info.label)) + " · " + info.currency, 0xa78bfa, pages > 1 ? 44 : 16);
      b.fillCircle(r.x + r.w - 12, titleY + 7 - offset, 3, screenOutput::ink(open ? 0x4ade80 : 0x4b5a70));
      if (!count) { line(text("status.addStock"), r.x + 8, top + 8, r.w - 16, 12, MUTED, true); break; }
      const int first = calendarScreen::pageOf(count, rows, millis()) * rows;
      if (pages > 1) line(String(first / rows + 1) + "/" + String(pages), r.x + r.w - 48, titleY + 1, 28, 12, MUTED, true);
      for (int i = 0; i < rows && first + i < count; ++i) {
        const auto &q = view.state.quotes[first + i];
        const char *name = view.names.names[first + i];
        const int y = top + i * rowH;
        const int percentW = 52, priceW = vertical ? 70 : 50, nameW = r.w - 16 - percentW - priceW - 4;
        const uint32_t color = !q.valid ? MUTED : q.percent >= 0 ? 0x4ade80 : 0xf87171;
        line(name[0] ? name : view.config.symbols[first + i], r.x + 8, y, nameW, 12, 0xffffff);
        line(q.valid ? String(q.price, int(info.decimals)) : String("--"), r.x + 10 + nameW, y, priceW, 12, SOFT);
        line(q.valid ? (q.percent >= 0 ? "+" : "") + String(q.percent, 2) + "%" : String("--"), r.x + r.w - 8 - percentW, y,
             percentW, 12, color);
      }
      break;
    }
    default: {  // timer
      // Remaining time with a bar for how much has passed; idle: the focus length, greyed.
      const auto state = alarms::timer(frame);
      const auto &alarmConfig = alarms::settings();
      const bool idle = state.mode == alarms::TimerMode::Idle;
      const uint32_t accent = state.mode == alarms::TimerMode::Rest ? 0x6de0a5
                            : state.mode == alarms::TimerMode::Countdown ? 0x7dd3fc : alarmScreen::TIMER_ACCENT;
      title(text(state.mode == alarms::TimerMode::Focus ? "timer.focus"
                : state.mode == alarms::TimerMode::Rest ? "timer.rest"
                : state.mode == alarms::TimerMode::Countdown ? "timer.countdown" : "timer.title"), accent);
      const String digits = alarmScreen::clockOf(idle ? alarmConfig.focus * 60UL : state.remaining);
      alarmScreen::digits(b, alarmScreen::timerDigits, digits, digits.length() == 5, valueX, valueY - offset, valueW,
                          vertical ? 30 : 34, bg, idle ? screenOutput::ink(0x4b5a70) : 0, false);
      const float done = idle || !state.total ? 0 : 1.0f - float(state.remaining) / state.total;
      singleCell::progress(b, valueX, (vertical ? r.y + 60 : r.y + 68) - offset, valueW, done, screenOutput::ink(accent));
      String status = idle ? String(text("single.tapStart")) : String(text(state.running ? "timer.running" : "timer.paused"));
      String round;
      if (state.round && state.mode != alarms::TimerMode::Countdown) {
        round = text("timer.round");
        round.replace("{n}", String(state.round));
      }
      if (vertical) {
        line(status, detailX, detailY(0), detailW, 14, idle ? MUTED : 0xffffff);
        if (round.length()) line(round, detailX, detailY(1) + 3, detailW, 12, SOFT);
      } else {
        line(round.length() ? status + " · " + round : status, detailX, r.y + 82, detailW, 14, idle ? MUTED : SOFT, true);
      }
      break;
    }
  }
}

// The whole single screen (footer included). Animation frames only send the rows of a
// moving clock.
void drawSingle(bool animationOnly) {
  const bool vertical = portrait();
  const int height = vertical ? 296 : CONTENT_HEIGHT;
  const auto data = tracker::snapshot();
  const time_t now = time(nullptr);
  const uint32_t frame = millis();
  const auto &cells = displaySettings.single.cells;
  for (int offset = 0; offset < height; offset += ROW_HEIGHT) {
    auto &b = rowBuffer;
    tracker::rowStart(b);
    int animatedTop = ROW_HEIGHT, animatedBottom = 0;
    for (int i = 0; i < singleView::CELLS; ++i)
      drawSingleCell(b, cells[i], singleView::cell(i, vertical), vertical, offset, data, now, frame, animatedTop, animatedBottom);
    // Dividers between the cells.
    const uint32_t divider = screenOutput::surface(0x26364b);
    if (vertical) {
      for (int i = 1; i < singleView::CELLS; ++i) b.drawFastHLine(8, i * 74 - offset, 224, divider);
    } else {
      b.drawFastVLine(160, 4 - offset, height - 8, divider);
      b.drawFastHLine(8, 111 - offset, 304, divider);
    }
    screenOutput::present(b, offset, animationOnly ? animatedTop : 0, animationOnly ? animatedBottom : ROW_HEIGHT);
  }
  if (animationOnly) return;
  drawFooter(rowBuffer);
  screenOutput::present(rowBuffer, height);
}
