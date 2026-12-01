#pragma once
#include <stdint.h>
namespace modules {
// Bit i of a module mask enables order[i]. Page 4 is the menu, 8/9 are menu-only cells
// (timer, settings). Bit 6 is the web radio (page 6).
constexpr int COUNT=10;
constexpr int RADIO_BIT=6;
constexpr uint16_t ALL=uint16_t((1u<<COUNT)-1);
// Bits 10 and 11 are menu-only cells (timer, quick controls): they have no page of their
// own, so ALL, count() and enabled() leave them out. MENU_ITEMS is every bit a mask may hold.
constexpr int TIMER_BIT=10, QUICK_BIT=11;
constexpr uint16_t MENU_ONLY=uint16_t((1u<<TIMER_BIT)|(1u<<QUICK_BIT));
// Bit 12 is the SD card app: a page of its own (SDCARD_PAGE) that, like the calculator, is
// reached from the menu only. Its bit sits above the menu-only cells, so it is not in ALL.
constexpr int SD_BIT=12;
constexpr uint16_t MENU_ITEMS=uint16_t(ALL|MENU_ONLY|(1u<<SD_BIT));
constexpr int RADIO_PAGE=6;
constexpr int ALARM_PAGE=7;
constexpr int CALENDAR_PAGE=10;
constexpr int AIR_PAGE=11;
constexpr int CALCULATOR_PAGE=12;
constexpr int SDCARD_PAGE=14;
constexpr int order[COUNT]={0,3,1,2,5,ALARM_PAGE,RADIO_PAGE,CALENDAR_PAGE,AIR_PAGE,CALCULATOR_PAGE};
constexpr const char *keys[COUNT]={"clock","weather","bitcoin","stocks","mfa","alarm","radio","calendar","air","calculator"};
// Left/right paging order. Bits keep the order above so saved masks stay valid. The
// calculator is reached from the menu only, so it is not in this list.
constexpr int NAV=9;
constexpr int nav[NAV]={0,CALENDAR_PAGE,ALARM_PAGE,RADIO_PAGE,3,AIR_PAGE,1,2,5};
inline int index(int page){if(page<0)return -1;for(int i=0;i<COUNT;++i)if(order[i]==page)return i;return -1;}
inline bool enabled(uint16_t mask,int page){if(page==SDCARD_PAGE)return mask&(1u<<SD_BIT);int i=index(page);return i>=0&&(mask&ALL&(1u<<i));}
inline int count(uint16_t mask){int n=0;for(int i=0;i<COUNT;++i)n+=bool(mask&ALL&(1u<<i));return n;}
inline int first(uint16_t mask){for(int page:nav)if(enabled(mask,page))return page;return enabled(mask,CALCULATOR_PAGE)?CALCULATOR_PAGE:enabled(mask,SDCARD_PAGE)?SDCARD_PAGE:0;}
// True when at least one page can be reached by left/right paging.
inline bool pageable(uint16_t mask){for(int page:nav)if(enabled(mask,page))return true;return false;}
}
