#pragma once
#include "modules.h"
#include "menu_icons.h"
#include "menu_gear.h"
#include "display_output.h"

#include "menu_grid.h"

// One accent per menu item.
inline uint32_t menuColor(int page) {
  switch (page) {
    case 0: return 0x6ee7f9;
    case modules::CALENDAR_PAGE: return 0x93c5fd;
    case modules::ALARM_PAGE: return 0xff8a65;
    case modules::RADIO_PAGE: return 0x60a5fa;
    case 3: return 0xf5c451;
    case modules::AIR_PAGE: return 0x86efac;
    case 1: return 0xf7931a;
    case 2: return 0x6de0a5;
    case 5: return 0xd5b6ff;
    case modules::CALCULATOR_PAGE: return 0xfcd34d;
    case modules::SDCARD_PAGE: return 0xa5b4fc;
    case menuTimerPage: return 0xfda4af;
    case menuQuickPage: return 0x7dd3fc;
  }
  return 0x9cd5ff;  // gear
}

inline void drawMenu(lgfx::LGFX_Sprite &b, uint16_t mask, bool portrait) {
  const int width = portrait ? 240 : 320, height = portrait ? 320 : 240;
  const int columns = menuColumns(portrait), rows = MENU_CELLS / columns;
  for (int offset = 0; offset < height; offset += 74) {
    b.fillSprite(screenOutput::background());
    for (int i = 0; i < MENU_CELLS; ++i) {
      const int column = i % columns, row = i / columns;
      const int x = (column * width + columns - 1) / columns;
      const int y = (row * height + rows - 1) / rows - offset;
      const int w = ((column + 1) * width + columns - 1) / columns - x;
      const int h = ((row + 1) * height + rows - 1) / rows - offset - y;
      if (y >= 74 || y + h <= 0) continue;
      const int page = menuCell(mask, i);
      const uint32_t surface = page >= 0 ? screenOutput::surface(0x132032) : screenOutput::background();
      if (page < 0) continue;  // an empty cell: background only, no frame
      b.fillRoundRect(x + 4, y + 4, w - 8, h - 8, 9, surface);
      b.drawRoundRect(x + 4, y + 4, w - 8, h - 8, 9, screenOutput::surface(0x273950));
      {
        const uint8_t *icon = page == menuSettingsPage ? menuGear
                            : page == menuTimerPage ? menuTimer : menuIcons::get(page, 64);
        b.drawBitmap(x + (w - 64) / 2, y + (h - 64) / 2, icon, 64, 64,
                     screenOutput::ink(menuColor(page)));
        // A newer firmware is out (updateCheck): a red dot on the settings gear.
        if (page == menuSettingsPage && updateCheck::available()) {
          b.fillCircle(x + w - 18, y + 18, 6, 0xff4d4d);
          b.drawCircle(x + w - 18, y + 18, 6, screenOutput::background());
        }
      }
    }
    screenOutput::present(b, offset);
  }
}
