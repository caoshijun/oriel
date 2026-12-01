#pragma once
#include <stdint.h>
#include "modules.h"

enum class BootAction { None, Single, Double, Long };
class BootGesture {
  bool raw_, stable_, armed_, second_ = false, pending_ = false, long_ = false;
  uint32_t changed_, pressed_, released_ = 0;

public:
  explicit BootGesture(bool value = true, uint32_t now = 0)
      : raw_(value), stable_(value), armed_(!value), changed_(now),
        pressed_(now) {}
  bool released() const { return raw_ && stable_; }
  uint32_t held(uint32_t now) const {
    return !raw_ && !stable_ && armed_ ? now - pressed_ : 0;
  }
  BootAction poll(bool value, uint32_t now) {
    BootAction event = BootAction::None;
    if (value != raw_) {
      raw_ = value;
      changed_ = now;
    }
    if (value != stable_ && uint32_t(now - changed_) >= 40) {
      stable_ = value;
      if (!value) {
        pressed_ = changed_;
        armed_ = true;
        long_ = false;
        second_ = pending_ && uint32_t(changed_ - released_) <= 300;
        if (pending_ && !second_) {
          pending_ = false;
          event = BootAction::Single;
        }
      } else if (armed_) {
        armed_ = false;
        if (!long_ && uint32_t(changed_ - pressed_) < 500) {
          if (second_) {
            pending_ = false;
            second_ = false;
            return BootAction::Double;
          }
          pending_ = true;
          released_ = changed_;
        }
        second_ = false;
      }
    }
    if (!raw_ && !stable_ && armed_ && !long_ &&
        uint32_t(now - pressed_) >= 5000) {
      long_ = true;
      pending_ = false;
      second_ = false;
      return BootAction::Long;
    }
    if (pending_ && !second_ && raw_ && stable_ &&
        uint32_t(now - released_) > 340) {
      pending_ = false;
      return BootAction::Single;
    }
    return event;
  }
};
class Navigation {
public:
  // Screen thirds include the footer. Integer boundaries cover all 320 pixels.
  static int touchDirection(int x) { return x < 107 ? -1 : x < 214 ? 0 : 1; }
  // A tap on a display page (clock, weather, air quality): landscape left / middle / right
  // third, portrait top / middle / bottom third of the 296-pixel content.
  // -1 previous page, 0 menu, 1 next page.
  static int tapZone(int x, int y, bool portrait) {
    if (!portrait) return touchDirection(x);
    return y < 99 ? -1 : y < 197 ? 0 : 1;
  }
  // Status bar page buttons: left / middle / right third in both orientations.
  static int footerZone(int x, bool portrait) {
    const int width = portrait ? 240 : 320;
    return x < width / 3 ? -1 : x < width * 2 / 3 ? 0 : 1;
  }
  // A finished touch from (x0, y0) to (x1, y1): a tap (little movement), or a swipe along
  // the long axis. Landscape: left -> right = previous page, right -> left = next.
  // Portrait: top -> bottom = previous, bottom -> top = next. Anything else is ignored.
  enum Gesture { NONE = 0, TAP = 1, PREVIOUS = 2, NEXT = 3 };
  static constexpr int TAP_SLOP = 24, SWIPE_MIN = 40;
  static Gesture gesture(int x0, int y0, int x1, int y1, bool portrait) {
    const int dx = x1 - x0, dy = y1 - y0;
    const int ax = dx < 0 ? -dx : dx, ay = dy < 0 ? -dy : dy;
    if (ax <= TAP_SLOP && ay <= TAP_SLOP) return TAP;
    const int along = portrait ? dy : dx, across = portrait ? ax : ay;
    const int length = along < 0 ? -along : along;
    if (length < SWIPE_MIN || length * 2 < across * 3) return NONE;
    return along > 0 ? PREVIOUS : NEXT;
  }
  uint16_t enabledMask=modules::ALL;
  int page = 0, previous = 0;
  void configure(uint16_t mask){enabledMask=mask?mask:modules::ALL;if(!modules::enabled(enabledMask,previous))previous=modules::first(enabledMask);if(page!=4&&!modules::enabled(enabledMask,page))page=previous;}
  uint32_t menuAt = 0;
  void menu(uint32_t now) {
    if (page != 4)
      previous = page;
    page = 4;
    menuAt = now;
  }
  void select(int content) { page = previous = content; }
  void cycle() {
    int current = page == 4 ? previous : page;
    int i=0;
    for(int k=0;k<modules::NAV;++k)if(modules::nav[k]==current)i=k;
    for(int step=1;step<=modules::NAV;++step){
      int next=modules::nav[(i+step)%modules::NAV];
      if(modules::enabled(enabledMask,next)){select(next);return;}
    }
  }
  // Moves one sub-page through all enabled modules in modules::nav order. counts[] and
  // groups[] are indexed by module bit (modules::order); a count of 0 skips that module (the
  // carousel passes 0 for MFA and the alarm module). groups[] entries may be null for 0.
  void step(int direction, const int counts_[modules::COUNT], int *const groups_[modules::COUNT]) {
    constexpr int N = modules::NAV;
    int counts[N], *groups[N];
    for(int k=0;k<N;++k){
      const int bit=modules::index(modules::nav[k]);
      counts[k]=modules::enabled(enabledMask,modules::nav[k])&&groups_[bit]?counts_[bit]:0;
      groups[k]=groups_[bit];
    }
    int total=0,position=0;for(int c:counts)total+=c;
    if(!total)return;
    int current = page == 4 ? previous : page;
    for (int i = 0; i < N; ++i) {
      if (current == modules::nav[i] && counts[i]) {
        position += *groups[i] % counts[i];
        break;
      }
      position += counts[i];
    }
    position = (position + direction + total) % total;
    for (int i = 0; i < N; ++i) {
      if (position < counts[i]) {
        select(modules::nav[i]);
        *groups[i] = position;
        return;
      }
      position -= counts[i];
    }
  }
  // The six original modules; calendar and air are skipped.
  void step(int direction, int clocks, int cities, int bitcoins, int stocks, int mfas, int alarms,
            int &clock, int &weather, int &bitcoin, int &stock, int &mfa, int &alarm) {
    const int counts[modules::COUNT]={clocks,cities,bitcoins,stocks,mfas,alarms,0,0,0,0};
    int *const groups[modules::COUNT]={&clock,&weather,&bitcoin,&stock,&mfa,&alarm,nullptr,nullptr,nullptr,nullptr};
    step(direction,counts,groups);
  }
  bool tick(uint32_t now) {
    if (page == 4 && uint32_t(now - menuAt) >= 5000) {
      page = previous;
      return true;
    }
    return false;
  }
};
