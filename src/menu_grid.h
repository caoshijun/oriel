#pragma once
#include "modules.h"

// Twelve cells: 4 x 3 in landscape, 3 x 4 in portrait. The last cell is always the gear
// (on-device settings); the other eleven show the enabled items, packed in reading order:
//   clock calendar alarm radio weather air BTC stocks MFA calculator timer quick.
// At most MENU_LIMIT items fit, so the module switches refuse a twelfth. The timer cell is a
// shortcut to the alarm module's timer page (shown only with the alarm module), the sliders
// cell opens the quick controls; neither they nor the gear is a page value.
constexpr int menuTimerPage = 8;
constexpr int menuSettingsPage = 9;
constexpr int menuQuickPage = 13;
constexpr int MENU_CELLS = 12;
constexpr int MENU_LIMIT = MENU_CELLS - 1;
constexpr int MENU_ITEM_COUNT = 13;
constexpr int menuItems[MENU_ITEM_COUNT] = {0, modules::CALENDAR_PAGE, modules::ALARM_PAGE, modules::RADIO_PAGE,
                                            3, modules::AIR_PAGE, 1, 2, 5, modules::CALCULATOR_PAGE,
                                            modules::SDCARD_PAGE, menuTimerPage, menuQuickPage};

inline int menuColumns(bool portrait) { return portrait ? 3 : 4; }
inline bool menuItemShown(uint16_t mask, int page) {
  if (page == menuTimerPage) return (mask & (1u << modules::TIMER_BIT)) && modules::enabled(mask, modules::ALARM_PAGE);
  if (page == menuQuickPage) return mask & (1u << modules::QUICK_BIT);
  return modules::enabled(mask, page);
}
// Cells the mask fills (without the gear).
inline int menuCount(uint16_t mask) {
  int n = 0;
  for (int page : menuItems) n += menuItemShown(mask, page);
  return n;
}
// A switch may always turn something off; turning something on must still fit the menu.
inline bool menuFits(uint16_t before, uint16_t after) {
  return menuCount(after) <= MENU_LIMIT || menuCount(after) <= menuCount(before);
}
// Page (or menu-only value) of cell `index`, or -1 for an empty cell.
inline int menuCell(uint16_t mask, int index) {
  if (index < 0 || index >= MENU_CELLS) return -1;
  if (index == MENU_CELLS - 1) return menuSettingsPage;
  int n = 0;
  for (int page : menuItems)
    if (menuItemShown(mask, page) && n++ == index) return page;
  return -1;
}

inline int menuHit(uint16_t mask, int x, int y, bool portrait) {
  const int width = portrait ? 240 : 320, height = portrait ? 320 : 240;
  if (x < 0 || x >= width || y < 0 || y >= height) return -1;
  const int columns = menuColumns(portrait), rows = MENU_CELLS / columns;
  return menuCell(mask, (y * rows / height) * columns + x * columns / width);
}
