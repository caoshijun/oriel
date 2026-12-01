#pragma once
// Quick controls (menu tile): brightness -/+, automatic brightness, rear light, alarm
// volume -/+, hourly chime, screen off. Tiles 2 x 3 in landscape, 1 x 6 in portrait.
// Settings go through localSettings::set like the settings pages.

namespace quickPanel {
static bool open = false;
static uint32_t touchedAt = 0;
enum Tile : uint8_t { BRIGHTNESS, AUTOMATIC, LIGHT, VOLUME, CHIME, SLEEP, TILES };
constexpr int HEADER = 36;
struct Box { int x, y, w, h; };
inline Box box(int tile, bool v) {
  const int w = v ? 240 : 320, h = v ? 296 : 222;
  const int columns = v ? 1 : 2, rows = TILES / columns;
  const int r = tile / columns, c = tile % columns;
  const int cellH = (h - HEADER) / rows, cellW = w / columns;
  return {c * cellW + 4, HEADER + r * cellH + 3, cellW - 8, cellH - 6};
}
inline void show(uint32_t now) { open = true; touchedAt = now; }
inline void close() { open = false; }
inline bool tick(uint32_t now) {
  if (open && uint32_t(now - touchedAt) > 30000) { close(); return true; }
  return false;
}
inline bool stepper(int tile) { return tile == BRIGHTNESS || tile == VOLUME; }
inline void touch(int x, int y, bool v, uint32_t now) {
  touchedAt = now;
  if (y < HEADER) { if (x < 64) close(); return; }
  for (int t = 0; t < TILES; ++t) {
    const Box b = box(t, v);
    if (x < b.x || x >= b.x + b.w || y < b.y || y >= b.y + b.h) continue;
    const int direction = x < b.x + b.w / 3 ? -1 : x >= b.x + b.w * 2 / 3 ? 1 : 0;
    const auto config = tracker::config();
    using localSettings::Field;
    switch (t) {
      case BRIGHTNESS:
        if (direction) localSettings::set(Field::Brightness, constrain(int(displaySettings.system.brightness) + direction * 10, 5, 100));
        break;
      case AUTOMATIC: localSettings::set(Field::Automatic, !displaySettings.system.automatic); break;
      case LIGHT: localSettings::set(Field::Led, !displaySettings.system.ledEnabled); break;
      case VOLUME:
        if (direction) {
          const int volume = constrain(int(alarms::settings().volume) + direction * 10, 0, 100);
          localSettings::set(Field::AlarmVolume, volume);
          alarms::test(1, volume);  // hear the new level
        }
        break;
      case CHIME: localSettings::set(Field::Chime, !alarms::settings().chime); break;
      case SLEEP: close(); displayRuntime.sleep(); break;
    }
    (void)config;
    return;
  }
}
inline void draw(lgfx::LGFX_Sprite &b, bool v) {
  const int w = v ? 240 : 320, h = v ? 296 : 222;
  const uint32_t bg = screenOutput::background(), panel = screenOutput::surface(0x162235);
  const uint32_t ink = screenOutput::ink(), muted = screenOutput::ink(0x8fa3bb), accent = screenOutput::ink(0x7dd3fc);
  const uint32_t on = screenOutput::ink(0x34d399);
  for (int offset = 0; offset < h; offset += ROW_HEIGHT) {
    tracker::rowStart(b);
    if (offset < HEADER) {
      b.fillRoundRect(4, 3 - offset, 56, 30, 8, panel);
      b.fillTriangle(26, 18 - offset, 36, 11 - offset, 36, 25 - offset, accent);
      lcdText::draw(b, text("touch.quick"), 68, 10 - offset, w - 76, 14, ink, bg);
    }
    for (int t = 0; t < TILES; ++t) {
      const Box r = box(t, v);
      if (r.y - offset >= ROW_HEIGHT || r.y + r.h - offset <= 0) continue;
      bool enabled = false;
      String label, value;
      switch (t) {
        case BRIGHTNESS:
          label = text("touch.brightness");
          value = displaySettings.system.automatic ? String(text("display.automatic")) : String(displaySettings.system.brightness) + "%";
          break;
        case AUTOMATIC: label = text("touch.autoBrightness"); enabled = displaySettings.system.automatic; break;
        case LIGHT: label = text("touch.light"); enabled = displaySettings.system.ledEnabled; break;
        case VOLUME: label = text("alarm.volume"); value = String(alarms::settings().volume) + "%"; break;
        case CHIME: label = text("touch.chime"); enabled = alarms::settings().chime; break;
        case SLEEP: label = text("touch.screenOff"); break;
      }
      const bool toggle = t == AUTOMATIC || t == LIGHT || t == CHIME;
      const uint32_t fill = toggle && enabled ? on : panel;
      const uint32_t color = toggle && enabled ? 0x0b1220 : ink;
      b.fillRoundRect(r.x, r.y - offset, r.w, r.h, 8, fill);
      if (stepper(t)) {
        // "-" | label + value | "+"
        const int cy = r.y + r.h / 2 - offset;
        b.fillRect(r.x + 14, cy - 1, 14, 3, accent);
        b.fillRect(r.x + r.w - 28, cy - 1, 14, 3, accent);
        b.fillRect(r.x + r.w - 22, cy - 7, 3, 14, accent);
        const bool tall = r.h >= 50;
        lcdText::draw(b, label, r.x + 40, r.y + (tall ? 6 : (r.h - 12) / 2) - offset, tall ? r.w - 80 : (r.w - 80) / 2, 12, muted, fill, tall);
        lcdText::draw(b, value, tall ? r.x + 40 : r.x + r.w / 2, r.y + (tall ? 26 : (r.h - 14) / 2) - offset,
                      tall ? r.w - 80 : r.w / 2 - 40, 14, ink, fill, true);
      } else if (toggle && r.h >= 50) {  // label above, state below
        lcdText::draw(b, label, r.x + 6, r.y + 6 - offset, r.w - 12, 12, toggle && enabled ? 0x0b1220 : muted, fill, true);
        lcdText::draw(b, text(enabled ? "local.on" : "local.off"), r.x + 6, r.y + 26 - offset, r.w - 12, 14, color, fill, true);
      } else {
        lcdText::draw(b, label, r.x + 10, r.y + (r.h - 14) / 2 - offset, r.w - 20 - (toggle ? 56 : 0), 14, color, fill, !toggle);
        if (toggle)
          lcdText::draw(b, text(enabled ? "local.on" : "local.off"), r.x + r.w - 62, r.y + (r.h - 12) / 2 - offset, 56, 12, color, fill, true);
      }
    }
    screenOutput::present(b, offset);
  }
}
}  // namespace quickPanel
