#include <memory>
#include "serial_log.h"
#include "ui_fonts.h"
#include "lcd_text.h"
#define LGFX_USE_V1
#include "controls.h"
#include "clock_render.h"
#include "display_runtime.h"
#include "display_board.h"
#include "st7789_touch.h"
#include <esp_sntp.h>
#include <esp_mac.h>
#include <esp_heap_caps.h>
#include "display_settings.h"
#include "update_check.h"
#include "menu_render.h"
#include "cpu_monitor.h"
#include "setup_screen.h"
#include <DNSServer.h>
#include "settings_api.h"
#include "tracker_ui.h"
#include "tracker_ui.h"
#include "mfa_routes.h"
#include "mfa_screen.h"
#include "zones.h"
#include <LovyanGFX.hpp>
#include <Preferences.h>
#include <nvs.h>

#include <WebServer.h>
#include <WiFi.h>
#include <HTTPClient.h>
#include <ESPmDNS.h>
#include <time.h>
#include <cmath>
#include <utility>
#include "alarms.h"
#include "config_backup.h"
#include "sd_card.h"
#include "sd_files.h"
#include "sd_backup.h"
#include "geo_locate.h"
#include "touch_calibration.h"

// JSON routing, tracker snapshots and the screen preview strip buffers need more than
// Arduino's default 8 KB. Measured peak use is about 4.4 KB plus ~4.5 KB while streaming a
// preview, so 12 KB keeps a margin (was 16 KB). /api/settings reports loopStackFree.
SET_LOOP_TASK_STACK_SIZE(12288);

Display lcd;
lgfx::LGFX_Sprite rowBuffer(&lcd);
WebServer web(80);
DNSServer captiveDns;
int pixelShift = 0;      // anti burn-in pixel shift: panel scroll offset (0, 1, 2 lines)
int saverDrawn = -1;     // the screensaver frame on the panel (minute and kind); -1: redraw
bool bootWaiting = false;  // setup(): waiting up to 30 s for the saved Wi-Fi
bool panelReset = false; // the screensaver / refresh colours were on the panel: redraw it all
bool capturingScreen=false;int setupStep=0;
uint8_t setupLocale=1;uint32_t setupLanguageAt=0;

Preferences prefs;
DisplaySettings displaySettings;
carousel::Runtime carouselRuntime;
DisplayRuntime displayRuntime;
Navigation navigation;
BootGesture bootButton;
int &page = navigation.page;
bool provisioning = false, dirty = true, wifiResetPending = false;
String savedSsid, savedPassword;
uint32_t provisioningRetryAt = 0;
// Single screen: a tapped cell shows its page until five seconds pass without a touch.
bool singleDetail = false;
uint32_t singleTouchedAt = 0;
bool singleShown() { return displaySettings.singleScreen && !singleDetail; }
void nextSetupLanguage(){setupLocale=(setupLocale+1)%7;setupLanguageAt=millis();setupStep^=1;dirty=true;}
int clockGroup = 0, stockGroup = 0, weatherGroup = 0, btcGroup = 0, mfaGroup = 0, alarmGroup = 0, radioGroup = 0, holdSeconds = 0;
int calendarGroup = 0, airGroup = 0;
constexpr int ALARM_PAGES = 2;     // alarm list, countdown / pomodoro
constexpr int CALENDAR_PAGES = 3;  // overview, month grid, upcoming events
uint32_t clockAt = 0, stockAt = 0, weatherAt = 0, btcAt = 0, animationAt = 0;
time_t lastSecond = -1;
char mfaPin[7]={};uint8_t mfaPinLength=0;bool mfaPinError=false;
void clearMfaPin(){memset(mfaPin,0,sizeof(mfaPin));mfaPinLength=0;mfaPinError=false;}
clockfx::Animation clockAnimations[MAX_CLOCK_ZONES];
volatile bool ntpEverSynced=false;
volatile uint32_t ntpSyncedAt=0;
void onTimeSync(struct timeval *) {ntpSyncedAt=millis();ntpEverSynced=true;}
// "Synced" while the last answer is younger than three intervals (at least 6 h).
uint32_t ntpWindowMs();
bool ntpSynced(){return ntpEverSynced && uint32_t(millis()-ntpSyncedAt)<ntpWindowMs();}
void resetClockAnimations(){for(auto &a:clockAnimations)a=clockfx::Animation();}
namespace hwfx { bool active(); void cancel(); }
bool portrait(){return displaySettings.angle % 180 != 0;}
// Clocks on one clock page: the setting for this orientation, or 3 (landscape) / 4 (portrait).
int clocksPerPage(){
  const int chosen = portrait() ? displaySettings.clocksPortrait : displaySettings.clocksLandscape;
  return chosen > 0 ? min(chosen, portrait() ? 6 : 4) : portrait() ? 4 : 3;
}
// The layout follows the page size (not the clocks left on the last page), so pages match.
int clockLayoutCount(){return max(1,min(clocksPerPage(),int(displaySettings.count)));}
int clockPages(){return max(1,(displaySettings.count + clocksPerPage()-1)/clocksPerPage());}
int contentHeight(){return portrait() ? 296 : 222;}
// Panel-relative rotations differ by 180° between the two board profiles.
int panelRotation(){return (1 + (hardware::st7789 ? 2 : 0) + displaySettings.angle / 90) % 4;}
void pageInfo(int &number,int &total){
  if(provisioning){number=setupStep+1;total=2;return;}
  if(singleShown()){number=total=1;return;}
  if(page==0){total=clockPages();number=1+clockGroup%total;return;}
  if(page==4){number=total=0;return;}
  if(page==5){total=max(1,mfa::count());number=1+mfaGroup%total;return;}
  if(page==modules::ALARM_PAGE){total=ALARM_PAGES;number=1+alarmGroup%total;return;}
  if(page==modules::CALENDAR_PAGE){total=CALENDAR_PAGES;number=1+calendarGroup%total;return;}
  if(page==modules::CALCULATOR_PAGE||page==modules::SDCARD_PAGE){number=total=0;return;}
  if(page==modules::AIR_PAGE){total=max(1,int(tracker::config().cityCount));number=1+airGroup%total;return;}
  if(page==modules::RADIO_PAGE){const radio::Status s=radio::status();total=s.total;number=s.position>=0?s.position+1:0;return;}
  auto config=tracker::config();
  total=page==0?clockPages():page==3?config.cityCount:
        page==1?config.currencyCount:page==2?tracker::stockPages(config):0;
  number=total?1+(page==0?clockGroup:page==3?weatherGroup:page==1?btcGroup:stockGroup)%total:0;
}
constexpr int ROW_HEIGHT = 74, CONTENT_HEIGHT = 222;
constexpr char FIRMWARE_VERSION[] = "v3.3.4";
const char *text(const char *key) {
  return i18n::text(provisioning?i18n::codes[setupLocale]:displaySettings.language, key);
}
int offsetAt(time_t now, int index) { return zoneState(now, index).offset; }
uint32_t ntpWindowMs(){return max(21600000UL,displaySettings.ntpMinutes*180000UL);}
// SNTP polls again every displaySettings.ntpMinutes (ESP-IDF default was 1 h).
void applyNtpInterval(bool restart){
  sntp_set_sync_interval(uint32_t(displaySettings.ntpMinutes)*60000UL);
  if(restart&&sntp_enabled())sntp_restart();
}
// Clock digits in the chosen hour format ("07:05:09"; 12-hour keeps the leading zero so
// every digit keeps its place) and the AM / PM word.
void clockDigits(const tm &date,char *out,size_t size){strftime(out,size,displaySettings.clock12?"%I:%M:%S":"%H:%M:%S",&date);}
const char *periodText(int hour){return text(hour<12?"clock.am":"clock.pm");}
void updateDisplay(){
  time_t utc=time(nullptr);bool valid=utc>1577836800;int minute=0;
  if(valid){time_t local=utc+offsetAt(utc,displaySettings.selected[0])*60;tm date;gmtime_r(&local,&date);minute=date.tm_hour*60+date.tm_min;}
  // Alarm overrides: ringing flashes backlight + LED; sunrise ramps both up in warm colours.
  const uint32_t ms=millis();
  const float rise=alarms::sunrise();
  if(alarms::ringing()){
    const bool phase=(ms/500)&1;
    displayRuntime.overrideLevel=phase?100:30;
    displayRuntime.overrideColor=phase?0xff2a00:0xffa000;displayRuntime.overrideStrength=1;
  }else if(rise>=0){
    const int peak=max(60,int(displaySettings.system.brightness));
    displayRuntime.overrideLevel=max(1,int(rise*rise*peak+.5f));
    // deep red -> orange -> warm white
    const float t=rise;auto mix=[](uint32_t a,uint32_t b,float f){uint32_t out=0;for(int shift:{16,8,0}){const int x=(a>>shift)&255,y=(b>>shift)&255;out|=uint32_t(x+(y-x)*f+.5f)<<shift;}return out;};
    displayRuntime.overrideColor=t<.5f?mix(0x300000,0xff4a00,t*2):mix(0xff4a00,0xffd08a,(t-.5f)*2);
    displayRuntime.overrideStrength=.06f+.94f*t;
  }else if(alarms::alerting(ms)){
    // Air quality warning: red LED pulse.
    displayRuntime.overrideLevel=-1;displayRuntime.overrideColor=0xff1a1a;
    displayRuntime.overrideStrength=controls::breath(ms,1000);
  }else if(alarms::chiming(ms)){
    displayRuntime.overrideLevel=-1;displayRuntime.overrideColor=0x7dd3fc;
    displayRuntime.overrideStrength=controls::breath(ms,1200);
  }else{displayRuntime.overrideLevel=-1;displayRuntime.overrideStrength=-1;}
  if(displayRuntime.tick(lcd,displaySettings.system,valid,minute,millis(),wifiResetPending||provisioning)){
    // Off, screensaver or night clock: MFA locks as when the screen went off.
    dirty=true;saverDrawn=-1;panelReset=true;if(displayRuntime.content())resetClockAnimations();else {mfa::lock();clearMfaPin();}
  }
}

String utcOffset(int minutes) {
  char buffer[20];
  snprintf(buffer, sizeof(buffer), "UTC%c%02d:%02d", minutes < 0 ? '-' : '+',
           abs(minutes) / 60, abs(minutes) % 60);
  return buffer;
}
void selectContent(int content, bool preserve = true) {
  if(page==5&&content!=5){mfa::lock();clearMfaPin();}
  if(!modules::enabled(displaySettings.enabledModules,content))return;
  navigation.select(content);
  if (!preserve) {
    if (content == 0)
      clockGroup = 0;
    if (content == 2)
      stockGroup = 0;
  }
  clockAt = stockAt = weatherAt = btcAt = millis();
  carouselRuntime.restart(millis());
  dirty = true;
}
bool rotateDisplay(int angle) {
  hwfx::cancel();  // scroll offset and band cache belong to the old orientation
  DisplaySettings next = displaySettings;
  next.angle = angle;
  next.rotated = angle == 180;
  if (!persistDisplaySettings(next))
    return false;
  displaySettings = next;
  lcd.setRotation(panelRotation());
  lcd.fillScreen(TFT_BLACK);
  clockGroup %= clockPages();
  carouselRuntime.restart(millis());
  dirty = true;
  if (page == 4)
    navigation.menuAt = millis();
  return true;
}
// An upload holds the main loop until the file is written (the web server reads the body in
// one go): the screen says so instead of showing a frozen page.
bool panelOverwritten = false;  // drawn over outside draw(): a photo on screen must be redrawn
void uploadProgress(const char *name, uint32_t done, uint32_t total, bool finished) {
  panelOverwritten = true;
  if (finished) { lcd.fillScreen(TFT_BLACK); dirty = true; return; }
  const auto bg = screenOutput::background(), ink = screenOutput::ink(0xffffff), dim = screenOutput::ink(0x8fa3bb);
  const int w = lcd.width(), y = lcd.height() / 2 - 40;
  if (!done) {
    hwfx::cancel();
    lcd.fillScreen(bg);
    lcdText::draw(lcd, text("files.receiving"), 8, y, w - 16, 14, ink, bg, true);
    lcdText::draw(lcd, name, 8, y + 24, w - 16, 12, dim, bg, true);
    lcd.drawRect(20, y + 52, w - 40, 12, dim);
  }
  if (total) {
    const int fill = int(uint64_t(w - 44) * min(done, total) / total);
    lcd.fillRect(22, y + 54, fill, 8, screenOutput::ink(0x7dd3fc));
  }
  char amount[32];
  snprintf(amount, sizeof(amount), total ? "%u / %u KB" : "%u KB", unsigned(done >> 10), unsigned(total >> 10));
  lcd.fillRect(8, y + 72, w - 16, 16, bg);
  lcdText::draw(lcd, amount, 8, y + 72, w - 16, 12, dim, bg, true);
}
void resetWifi() {
  lcd.fillScreen(TFT_BLACK);
  lcd.setTextColor(screenOutput::ink(0xffffff),screenOutput::background());
  lcd.setTextSize(1);
  lcdText::draw(lcd,text("hold.resetting"),8,85,lcd.width()-16,24,
                screenOutput::ink(0xffffff),screenOutput::background());
  prefs.remove("ssid");
  prefs.remove("password");
  WiFi.disconnect(true, true);
  delay(250);
  ESP.restart();
}
// ---- Touch calibration (touch_calibration.h) -------------------------------------------
// Five taps (the corners, 24 px in, and the centre) on the screen as it is turned; the fit is
// stored for frame 0, so it holds in every rotation. Blocks the loop while it runs (~15 s).
static volatile bool touchCalibrationPending = false;
void requestTouchCalibration() { touchCalibrationPending = true; }
static volatile bool antiBurnPending = false;  // System > Maintenance: refresh now
void requestAntiBurn() { antiBurnPending = true; }
bool antiBurnRunning();  // the daily refresh colours are on the panel
void requestAntiBurnStop();
void usbProvisioningTick(bool captureOnly = false);  // USB page: screenshots during the blocking steps too
namespace hwfx { void writeScrollOffset(int lines); }
// What the calibration shows, so that draw() (and with it a USB / web screenshot) can draw it
// again: the target and the message.
struct CalibrationView { bool shown = false; int x = -1, y = 0, step = 0; const char *key = "touch.calTap"; };
CalibrationView calibrationView;
void renderCalibration(lgfx::LGFX_Sprite &b) {
  const CalibrationView &v = calibrationView;
  const uint32_t bg = 0x0b1220, ink = 0xffffff, dim = 0x9fb3c8, accent = 0xff5a5a;
  const int w = lcd.width(), h = lcd.height();
  const char *primary = displaySettings.language, *second = strcmp(primary, "en") ? "en" : "zh";
  String line = i18n::text(primary, v.key), other = i18n::text(second, v.key);
  if (v.step > 0) {
    line.replace("{n}", String(v.step));
    other.replace("{n}", String(v.step));
  }
  // Text in the half away from the target.
  const int textY = v.y < h / 2 ? h / 2 + 18 : h / 2 - 58;
  const uint32_t fill = lcd.color888(bg >> 16, bg >> 8 & 255, bg & 255);
  for (int offset = 0; offset < h; offset += ROW_HEIGHT) {
    b.fillSprite(fill);
    lcdText::draw(b, i18n::text(primary, "touch.calTitle"), 8, textY - offset, w - 16, 14, ink, bg, true);
    lcdText::draw(b, line, 8, textY + 22 - offset, w - 16, 12, dim, bg, true);
    lcdText::draw(b, other, 8, textY + 40 - offset, w - 16, 12, dim, bg, true);
    if (v.x >= 0) {
      const uint32_t c = lcd.color888(accent >> 16, accent >> 8 & 255, accent & 255);
      b.drawFastHLine(v.x - 14, v.y - offset, 29, c);
      b.drawFastVLine(v.x, v.y - 14 - offset, 29, c);
      b.drawCircle(v.x, v.y - offset, 6, c);
    }
    screenOutput::present(b, offset);
  }
}
void drawCalibrationTarget(int x, int y, int step, const char *messageKey) {
  calibrationView.shown = true;
  calibrationView.x = x;
  calibrationView.y = y;
  calibrationView.step = step;
  calibrationView.key = messageKey;
  renderCalibration(rowBuffer);
}
// A pause in the calibration that still answers the USB page (screenshots).
void calibrationWait(uint32_t ms) {
  const uint32_t began = millis();
  while (uint32_t(millis() - began) < ms) { usbProvisioningTick(true); delay(10); }
}
// Waits for one tap; its average raw position. False on a timeout.
bool calibrationTap(uint32_t timeoutMs, float &rawX, float &rawY) {
  uint16_t x, y;
  const uint32_t began = millis();
  while (lcd.getTouchRaw(&x, &y)) {  // a finger still down from the last point
    if (millis() - began > timeoutMs) return false;
    usbProvisioningTick(true);
    delay(10);
  }
  delay(120);
  while (!lcd.getTouchRaw(&x, &y)) {
    if (millis() - began > timeoutMs) return false;
    usbProvisioningTick(true);
    delay(10);
  }
  long sumX = 0, sumY = 0;
  int n = 0, seen = 0;
  while (lcd.getTouchRaw(&x, &y)) {
    if (++seen > 3 && n < 40) { sumX += x; sumY += y; ++n; }  // skip the first, still settling
    delay(10);
  }
  delay(120);
  if (n < 4) return calibrationTap(timeoutMs - min(timeoutMs, uint32_t(millis() - began)), rawX, rawY);  // a brush: again
  rawX = float(sumX) / n;
  rawY = float(sumY) / n;
  return true;
}
bool runCalibrationRounds(uint32_t timeoutMs);
// The pixel shift (anti burn-in) is undone while the crosses show: they must be where drawn.
bool runTouchCalibration(uint32_t timeoutMs) {
  hwfx::writeScrollOffset(0);
  const bool ok = runCalibrationRounds(timeoutMs);
  calibrationView.shown = false;
  hwfx::writeScrollOffset(pixelShift);
  return ok;
}
bool runCalibrationRounds(uint32_t timeoutMs) {
  lcd.setBrightness(180);  // readable whatever the brightness settings (updateDisplay restores)
  const int angle = displaySettings.angle, w = lcd.width(), h = lcd.height(), inset = 24;
  const int sx[touchCal::POINTS] = {inset, w - 1 - inset, w - 1 - inset, inset, w / 2};
  const int sy[touchCal::POINTS] = {inset, inset, h - 1 - inset, h - 1 - inset, h / 2};
  for (int attempt = 0; attempt < 3; ++attempt) {
    float raw[touchCal::POINTS][2], target[touchCal::POINTS][2];
    for (int i = 0; i < touchCal::POINTS; ++i) {
      drawCalibrationTarget(sx[i], sy[i], i + 1, "touch.calTap");
      if (!calibrationTap(timeoutMs, raw[i][0], raw[i][1])) {
        logOut.println("TOUCH_CAL_TIMEOUT");
        return false;
      }
      const auto f0 = touchCal::toFrame0(sx[i], sy[i], angle);
      target[i][0] = f0.x;
      target[i][1] = f0.y;
    }
    touchCal::Fit fit = {0, 0, 0, 0, 0, 0};
    float rms = 1e9f;
    const bool solved = touchCal::solve(raw, target, touchCal::POINTS, fit, rms);
    logOut.printf("TOUCH_CAL attempt=%d solved=%d rms=%.1f px\n", attempt + 1, solved, rms);
    if (solved && rms < 10 && touchCal::save(prefs, fit)) {
      drawCalibrationTarget(-1, h / 2 - 60, 0, "touch.calDone");
      calibrationWait(1200);
      return true;
    }
    drawCalibrationTarget(-1, h / 2 - 60, 0, "touch.calRetry");
    calibrationWait(1800);
  }
  return false;
}
void requestWifiReset() {
  wifiResetPending = true;
  lcd.fillScreen(TFT_BLACK);
  dirty = true;
}
// One clock frame is reused across all display strips.
struct ClockCard {
  String zone, details, weekday;
  int x, y, width, height, slot;
  bool compact;
  int count;
  bool small, showSeconds;  // small grid cell: zone name and HH:MM only
};

ClockCard makeClockCard(int slot, int x, int y, int width, int height, bool compact, int count,
                        time_t now, uint32_t frame, bool small = false) {
  const bool showSeconds = displaySettings.clockShowSeconds && !small;
  const int index = displaySettings.selected[slot];
  time_t local = now + offsetAt(now, index) * 60;
  tm date;
  gmtime_r(&local, &date);
  char weekdayKey[20], dateLabel[16] = "--", digits[16] = "--:--:--";
  snprintf(weekdayKey, sizeof(weekdayKey), "weekday.%d", date.tm_wday);
  if (now > 1577836800) {
    strftime(dateLabel, sizeof(dateLabel), "%Y-%m-%d", &date);
    clockDigits(date, digits, sizeof(digits));
  }
  clockAnimations[slot].update(digits, frame, displaySettings.animation, esp_random(), showSeconds);
  const String abbreviation = zoneState(now,index).abbreviation;
  String details = dateLabel;
  String weekday = now > 1577836800 ? text(weekdayKey) : "";
  if (displaySettings.clock12 && now > 1577836800)
    weekday = weekday.isEmpty() ? String(periodText(date.tm_hour)) : weekday + " " + periodText(date.tm_hour);
  if (compact) {
    if (!weekday.isEmpty()) weekday += " ";
    weekday += abbreviation;
  } else {
    if (!weekday.isEmpty()) details += String("  ") + weekday;
    details += String("  ") + abbreviation;
  }
  String zone = zoneName(index, displaySettings.language);
  if (small) {
    details = "";
    // No date line here: keep AM / PM beside the name.
    if (displaySettings.clock12 && now > 1577836800) zone += String(" ") + periodText(date.tm_hour);
  }
  return {zone,details,weekday,x,y,width,height,slot,compact,count,small,showSeconds};
}

void drawClockCard(const ClockCard &card, int offset, uint32_t frame,
                   int &animatedTop, int &animatedBottom) {
  const bool showSeconds = card.showSeconds;
  const bool sideBySide = card.compact && (card.count == 2 || (portrait() && !showSeconds));
  const int nameSize = card.small ? (card.width >= 150 ? 14 : 12) : sideBySide ? (showSeconds ? 14 : 18) : card.compact || card.count >= 3 ? 14
                     : card.count == 1 && card.height > 150 ? 24 : 18;
  int dateSize = card.small ? 0 : sideBySide ? (showSeconds ? 12 : 14) : card.count == 1 && card.height > 150 ? 18
                     : card.count >= 3 && !card.compact ? 12 : 14;
  // The 18 px CJK subset lacks 午 / 전 (AM / PM words): keep that line at 14 px then.
  if (displaySettings.clock12 && dateSize > 14 && (!strcmp(displaySettings.language, "zh") ||
      !strcmp(displaySettings.language, "ko") || !strcmp(displaySettings.language, "ja"))) dateSize = 14;
  const int gap = card.small ? 4 : card.count == 1 && card.height > 150 ? 8 : card.count >= 3 ? 4 : 5;
  const uint32_t bg = screenOutput::background();
  const int x = card.x, y = card.y - offset;
  const bool regular = displaySettings.clockRegular;
  const int gutter = sideBySide ? (portrait() ? 82 : showSeconds ? 70 : 86) : card.compact ? 111 : 0;
  const int maxHeight = card.height - (card.compact ? 10 : nameSize + dateSize + gap * 2 + 10);
  const int available = card.width - gutter - (sideBySide ? 8 : 16);
  const auto *font = clockFit(available,maxHeight,regular,showSeconds,sideBySide);
  if (!font) return;
  const int digitWidth = clockTimeWidth(*font,showSeconds,sideBySide);
  const int digitHeight = font->height;
  const int blockHeight = card.compact ? digitHeight : nameSize + dateSize + gap * 2 + digitHeight;
  const int top = y + (card.height - blockHeight) / 2;
  const int digitTop = top + (card.compact ? 0 : nameSize + gap);
  const int digitLeft = x + gutter + (card.width - gutter - digitWidth) / 2;
  const uint32_t color = screenOutput::ink(displaySettings.colors[card.slot]);
  if (card.compact) {
    const int labelWidth = gutter - (sideBySide ? 10 : 13);
    const int dateOffset = nameSize + 4;
    const int weekdayOffset = dateOffset + dateSize + 3;
    const int labelTop = y + (card.height - weekdayOffset - dateSize) / 2;
    lcdText::draw(rowBuffer, card.zone, x+8, labelTop, labelWidth, nameSize, color, bg);
    lcdText::draw(rowBuffer, card.details, x+8, labelTop+dateOffset, labelWidth, dateSize, screenOutput::ink(0xcccccc), bg);
    lcdText::draw(rowBuffer, card.weekday, x+8, labelTop+weekdayOffset, labelWidth, dateSize, screenOutput::ink(0xcccccc), bg);
  } else {
    lcdText::draw(rowBuffer, card.zone, x+8, top, card.width-16, nameSize, color, bg, true);
    if (!card.small)
      lcdText::draw(rowBuffer, card.details, x+8, digitTop+digitHeight+gap, card.width-16,
                    dateSize, screenOutput::ink(0xcccccc), bg, true);
  }
  if (digitTop + digitHeight + 4 > 0 && digitTop - 4 < ROW_HEIGHT) {
    animatedTop = min(animatedTop, digitTop - 4);
    animatedBottom = max(animatedBottom, digitTop + digitHeight + 4);
  }
  largeClockDigits(rowBuffer, clockAnimations[card.slot], displaySettings.animation,
                   *font, color, frame, digitTop, digitLeft, bg, regular, showSeconds, sideBySide);
}

void drawLargeClocks(bool animationOnly) {
  const int perPage = clocksPerPage();
  const int first = clockGroup % clockPages() * perPage;
  const int count = min(perPage, int(displaySettings.count) - first);
  const bool grid = clockLayoutCount() == 4;  // 2 x 2 cells of 160 x 111
  const time_t now = time(nullptr);
  const uint32_t frame = millis();
  ClockCard cards[4];
  for (int i = 0; i < count; ++i) {
    if (grid) {
      const int top = i / 2 * CONTENT_HEIGHT / 2;
      cards[i] = makeClockCard(first+i, i % 2 * 160, top, 160, (i/2+1)*CONTENT_HEIGHT/2-top, false, 4, now, frame, true);
      continue;
    }
    const int top = i * CONTENT_HEIGHT / count;
    cards[i] = makeClockCard(first+i, 0, top, 320, (i+1)*CONTENT_HEIGHT/count-top, count>=2, count, now, frame);
  }
  for (int offset = 0; offset < CONTENT_HEIGHT; offset += ROW_HEIGHT) {
    tracker::rowStart(rowBuffer);
    int animatedTop = ROW_HEIGHT, animatedBottom = 0;
    for (int i = 0; i < count; ++i) {
      drawClockCard(cards[i], offset, frame, animatedTop, animatedBottom);
      if (!grid && i > 0) rowBuffer.drawFastHLine(8, cards[i].y-offset, 304, screenOutput::surface(0x26364b));
    }
    if (grid) {
      const uint32_t line = screenOutput::surface(0x26364b);
      rowBuffer.drawFastHLine(8, CONTENT_HEIGHT/2-offset, 304, line);
      rowBuffer.drawFastVLine(160, 8-offset, CONTENT_HEIGHT-16, line);
    }
    screenOutput::present(rowBuffer, offset, animationOnly ? animatedTop : 0,
                           animationOnly ? animatedBottom : ROW_HEIGHT);
  }
}
bool footerNav();  // page buttons are live (defined after the screens)
static int wifiHitX = -1, wifiHitY = -1, footerTitleX = -1, footerTitleY = -1, footerTitleWidth = 0;
static bool touchInProgress = false;
static bool wifiDetailsOpen = false;
static uint32_t wifiDetailsAt = 0;
void drawFooter(lgfx::LGFX_Sprite &b) {
  if (!capturingScreen) { wifiHitX = wifiHitY = footerTitleX = footerTitleY = -1; footerTitleWidth = 0; }
  tracker::rowStart(b);
  ui::setFont(b,12);
  const bool vertical=portrait();
  const auto &layout=vertical?displaySettings.footer.portrait:displaySettings.footer.landscape;
  const int width=lcd.width();
  if (holdSeconds>0) {
    lcdText::draw(b,String(text("hold.wifi"))+" "+holdSeconds+"s",4,1,width-8,12,
                  screenOutput::ink(),screenOutput::background());
    return;
  }
  int number,total;
  pageInfo(number,total);
  const char *keys[]={"footer.clock","footer.bitcoin","footer.stocks","footer.weather","footer.menu","footer.mfa","footer.radio","footer.alarm",
                      "footer.menu","footer.menu","footer.calendar","footer.air","footer.calculator","footer.menu","footer.sd"};
  const int cpu=cpuMonitor::percent();
  const bool wifi=WiFi.status()==WL_CONNECTED;
  const int rssi=wifi ? WiFi.RSSI() : 0;
  const String labels[]={
    "",
    (provisioning?WiFi.softAPIP():WiFi.localIP()).toString(),
    "NTP",
    String(vertical?"RAM ":"")+String(ESP.getFreeHeap()/1024)+"K",
    String(vertical?"CPU ":"")+(cpu<0?"--":String(cpu)+"%"),
    String(text(provisioning?"footer.setup":singleShown()?"footer.singleScreen":keys[page]))+
      (total?" "+String(number)+"/"+total:""),
    FIRMWARE_VERSION
  };
  // The arrows always denote left/right page navigation in either orientation.
  const bool nav=footerNav();
  const int inset=nav?12:0;
  if (nav) {
    const uint32_t arrow=screenOutput::ink(0x7dd3fc);
    b.fillTriangle(3,9,10,4,10,14,arrow);
    b.fillTriangle(width-11,4,width-11,14,width-4,9,arrow);
  }
  for (int row=0;row<(vertical?2:1);++row) {
    const int y=vertical?row*12:2;
    int left=3+inset,right=width-3-inset;
    int fields=0,textWidth=0;
    bool hasWifi=false;
    for (int id:layout.order) {
      if (layout.position[id]!=row*2+1 && layout.position[id]!=row*2+2) continue;
      ++fields;
      textWidth+=b.textWidth(labels[id]);
      if (!id) hasWifi=true;
    }
    const int textBudget=max(0,width-6-2*inset-fields*5-(hasWifi?15:0));
    auto drawItem=[&](int id,int x,int available) {
      b.setTextColor(id==2?(ntpSynced()?TFT_GREEN:TFT_RED):screenOutput::ink(0xcccccc),screenOutput::background());
      if (id) {
        lcdText::draw(b,labels[id],x,y,available,12,
                      id==2?(ntpSynced()?TFT_GREEN:TFT_RED):screenOutput::ink(0xcccccc),
                      screenOutput::background());
        if (id==5 && !capturingScreen) {
          footerTitleX=x; footerTitleY=(vertical?296:CONTENT_HEIGHT)+y; footerTitleWidth=available;
        }
      } else {
        if (wifi) {
          const int level = rssi >= -55 ? 4 : rssi >= -67 ? 3 : rssi >= -78 ? 2 : 1;
          for (int i=0;i<4;++i) {
            const int height=3+i*3;
            if (i<level) b.fillRect(x+i*3,y+12-height,2,height,screenOutput::ink(0x49d17c));
          }
        } else b.drawBitmap(x,y,lcdIcons::disconnected,15,12,TFT_RED);
        if (!capturingScreen) { wifiHitX=x; wifiHitY=(vertical?296:CONTENT_HEIGHT)+y; }
      }
    };
    auto itemWidth=[&](int id) {
      if (!id) return 15;
      const int natural=b.textWidth(labels[id]);
      return textWidth<=textBudget ? natural : max(1,natural*textBudget/max(1,textWidth));
    };
    for (int i=6;i>=0;--i) {
      const int id=layout.order[i];
      if (layout.position[id]!=row*2+2) continue;
      const int size=itemWidth(id);
      if (right-size<left) continue;
      right-=size;
      drawItem(id,right,size);
      right-=5;
    }
    for (int id:layout.order) {
      if (layout.position[id]!=row*2+1) continue;
      const int size=itemWidth(id);
      if (left+size>right) continue;
      drawItem(id,left,size);
      left+=size+5;
    }
  }
}
String stationMac() {
  uint8_t bytes[6];
  if (esp_read_mac(bytes, ESP_MAC_WIFI_STA) != ESP_OK) return "--";
  char result[18];
  snprintf(result, sizeof(result), "%02X:%02X:%02X:%02X:%02X:%02X",
           bytes[0], bytes[1], bytes[2], bytes[3], bytes[4], bytes[5]);
  return result;
}
void drawWifiDetails(lgfx::LGFX_Sprite &b) {
  const int width=lcd.width(), height=portrait()?296:CONTENT_HEIGHT;
  const uint32_t bg=screenOutput::background(), ink=screenOutput::ink();
  const bool connected=WiFi.status()==WL_CONNECTED;
  const String lines[]={"Wi-Fi", connected ? "Connected" : "Disconnected",
    String("SSID: ")+(connected ? WiFi.SSID() : String("--")),
    String("Signal: ")+(connected ? String(WiFi.RSSI())+" dBm" : String("--")),
    String("IP: ")+(connected ? WiFi.localIP().toString() : String("--")),
    String("MAC: ")+stationMac()};
  for(int offset=0;offset<height;offset+=ROW_HEIGHT){
    tracker::rowStart(b);
    for(int i=0;i<6;++i) lcdText::draw(b,lines[i],10,12+i*31-offset,width-20,i?14:18,ink,bg);
    screenOutput::present(b,offset);
  }
  drawFooter(b);
  screenOutput::present(b,height);
}
#include "calendar_store.h"
// Search / pick tools on the touch screen (touch_search.h, included below).
void openSearch(int module);
#include "local_settings.h"
#include "portrait.h"
#include "alarm_screen.h"
#include "radio_screen.h"
#include "calendar_screen.h"
#include "calendar_navigation.h"
#include "manual_navigation.h"
#include "air_screen.h"
#include "calculator_screen.h"
#include "sd_screen.h"
#include "alarm_editor.h"
#include "event_editor.h"
#include "quick_panel.h"
#include "touch_search.h"
#include "wifi_setup.h"
#include "single_render.h"
// Calendar, air quality, calculator and radio pages draw the whole screen like the alarm page.
bool alarmDigitsMoving(){
  // A breathing colon only counts while one is on the screen (colonCache): no next alarm, no
  // running timer, nothing to redraw.
  return page==modules::ALARM_PAGE&&!alarmEditor::open&&
         (alarmScreen::animating(alarmGroup)||(alarmScreen::separator()==2&&colonCache::breathing()));
}
bool drawToolPage(bool animationOnly){
  if(provisioning||singleShown())return false;
  if(page!=modules::ALARM_PAGE&&page!=modules::RADIO_PAGE&&page!=modules::CALENDAR_PAGE&&page!=modules::AIR_PAGE&&page!=modules::CALCULATOR_PAGE&&page!=modules::SDCARD_PAGE)return false;
  // Animation frames redraw the alarm page while its digits move (or the colon breathes), and
  // the radio page's middle band (name, title, level meter) while it plays or text scrolls.
  if(animationOnly&&page==modules::RADIO_PAGE){if(radioScreen::animating())radioScreen::draw(rowBuffer,portrait(),true);return true;}
  if(animationOnly&&!(page==modules::ALARM_PAGE&&alarmDigitsMoving()))return true;
  if(page==modules::ALARM_PAGE&&alarmEditor::open&&alarmGroup%ALARM_PAGES==0)alarmEditor::draw(rowBuffer,portrait());
  else if(page==modules::ALARM_PAGE)alarmScreen::drawPage(rowBuffer,alarmGroup,portrait());
  else if(page==modules::RADIO_PAGE)radioScreen::draw(rowBuffer,portrait(),false);
  else if(page==modules::CALENDAR_PAGE&&eventEditor::open)eventEditor::draw(rowBuffer,portrait());
  else if(page==modules::CALENDAR_PAGE)calendarScreen::drawPage(rowBuffer,calendarGroup,portrait());
  else if(page==modules::AIR_PAGE)airScreen::drawPage(rowBuffer,airGroup,portrait());
  else if(page==modules::SDCARD_PAGE){
    // A photo fills the panel (no footer) and is decoded straight onto it; a screen capture
    // keeps the last frame rather than decoding the photo again.
    if(sdScreen::viewing){if(!capturingScreen)sdScreen::draw(rowBuffer,lcd,portrait());dirty=false;return true;}
    // Otherwise the page is drawn again only when it changed (see sdScreen::revision); a
    // redraw for the status bar alone keeps the page and draws the footer below.
    static uint32_t sdShown=0;static int sdTheme=-1;
    const bool fresh=capturingScreen||!sdScreen::contentValid||sdScreen::revision!=sdShown||screenOutput::theme!=sdTheme;
    const auto shown=[&]{if(!capturingScreen){sdShown=sdScreen::revision;sdTheme=screenOutput::theme;sdScreen::contentValid=true;sdScreen::progressDirty=false;}};
    if(sdScreen::fullScreen()){if(fresh){sdScreen::draw(rowBuffer,lcd,portrait());shown();}dirty=false;return true;}
    if(fresh){sdScreen::draw(rowBuffer,lcd,portrait());shown();}
    else if(sdScreen::progressDirty)sdScreen::drawProgress(rowBuffer,portrait());
  }
  else calculatorScreen::drawPage(rowBuffer,portrait());
  drawFooter(rowBuffer);
  screenOutput::present(rowBuffer,portrait()?296:CONTENT_HEIGHT);
  dirty=false;
  return true;
}
// Screensaver / night clock: only the time, small and dim, in a new place every minute so
// that nothing stands still on the panel. Screensaver: the first clock's colour; night clock:
// dark red-orange. Drawn once a minute (and for the web preview).
void drawSaver() {
  const bool night = displayRuntime.mode == controls::Mode::NIGHT;
  const time_t utc = time(nullptr);
  const bool valid = ntpSynced();
  int hour = 0, minute = 0;
  long stamp = long(millis() / 60000);
  if (valid) {
    const time_t local = utc + offsetAt(utc, displaySettings.selected[0]) * 60;
    tm date;
    gmtime_r(&local, &date);
    hour = date.tm_hour;
    minute = date.tm_min;
    stamp = long(local / 60);
  }
  const int key = int(stamp % 1000000) * 2 + night;
  if (!capturingScreen && key == saverDrawn) return;
  if (!capturingScreen) saverDrawn = key;
  const int w = lcd.width(), h = lcd.height(), boxW = w >= 320 ? 196 : 180, boxH = 70;
  uint32_t mixed = uint32_t(stamp) * 2654435761u;
  mixed ^= mixed >> 15;
  const int x = int(mixed % uint32_t(w - boxW)), y = int((mixed >> 11) % uint32_t(h - boxH));
  const uint32_t color = night ? 0xc8461eu : displaySettings.colors[0];
  const String value = valid ? alarmScreen::hhmm(hour, minute) : String("--:--");
  for (int offset = 0; offset < h; offset += ROW_HEIGHT) {
    rowBuffer.fillSprite(TFT_BLACK);
    if (y + boxH > offset && y < offset + ROW_HEIGHT)
      numbers::value(rowBuffer, value.c_str(), x, y - offset, boxW, boxH, displaySettings.clockRegular, color, TFT_BLACK, true);
    screenOutput::present(rowBuffer, offset);
  }
}
void draw(bool animationOnly=false) {
  ui::setLanguage(provisioning?i18n::codes[setupLocale]:displaySettings.language);
  if(!displayRuntime.screenOn&&!wifiResetPending)return;
  if (calibrationView.shown) { if (!animationOnly) renderCalibration(rowBuffer); dirty = false; return; }
  if (animationOnly) lcdText::frameTime = millis();
  else { lcdText::beginFrame(millis()); calendarScreen::paged = false; if (!capturingScreen) colonCache::clear(); }
  if (wifiResetPending) {
    lcdText::draw(lcd,text("hold.release"),8,90,lcd.width()-16,24,
                  TFT_ORANGE,screenOutput::background());
    dirty = false;
    return;
  }
  static int drawnPage = -1;
  static int drawnAngle = -1;
  static int drawnGroup = -1;
  static char drawnLanguage[16] = {};
  static bool drawnRing = false;
  const bool ringing = !provisioning && alarms::ringing() != alarms::NONE;
  if (ringing && animationOnly) return;  // the overlay redraws on its own 500 ms phase
  const bool layoutChanged = panelReset || drawnPage != page ||
                             drawnAngle != displaySettings.angle ||
                             drawnRing != ringing ||
                             strcmp(drawnLanguage, displaySettings.language);
  const int group = page == 0 ? clockGroup : page == 1 ? btcGroup : page == 3 ? weatherGroup
                  : page == modules::ALARM_PAGE ? alarmGroup : page == modules::RADIO_PAGE ? radioGroup : page == modules::CALENDAR_PAGE ? calendarGroup
                  : page == modules::AIR_PAGE ? airGroup : mfaGroup;
  if (!capturingScreen && (layoutChanged || drawnGroup != group)) {
    lcdText::restart();
    drawnGroup = group;
  }
  // Anything else on the panel means a photo must be decoded again when it is shown next.
  if(!capturingScreen&&(panelOverwritten||ringing||wifiDetailsOpen||touchSearch::active()||quickPanel::open||localSettings::active||page!=modules::SDCARD_PAGE)){
    sdScreen::photoOnScreen=false;sdScreen::contentValid=false;panelOverwritten=false;
  }
  if (layoutChanged&&!capturingScreen){
    sdScreen::photoOnScreen=false;sdScreen::contentValid=false;
    if(!screenOutput::suppress)lcd.fillScreen(TFT_BLACK);
    resetClockAnimations();
  }
  if(!capturingScreen){panelReset=false;drawnPage=page;drawnAngle=displaySettings.angle;drawnRing=ringing;strlcpy(drawnLanguage,displaySettings.language,sizeof(drawnLanguage));}
  if (ringing) {alarmScreen::drawRing(rowBuffer,portrait());dirty=false;return;}
  if (antiBurnRunning()) {dirty=false;return;}  // its colours own the panel
  if (displayRuntime.mode==controls::Mode::SAVER||displayRuntime.mode==controls::Mode::NIGHT) {
    if(!animationOnly||capturingScreen)drawSaver();
    dirty=false;return;
  }
  if (wifiDetailsOpen) { if (!animationOnly) drawWifiDetails(rowBuffer); dirty=false; return; }
  // Touch tools draw over everything below the ring screen (footer kept).
  if (touchSearch::active() || quickPanel::open) {
    if (animationOnly) return;
    if (touchSearch::active()) touchSearch::draw(rowBuffer, portrait());
    else quickPanel::draw(rowBuffer, portrait());
    drawFooter(rowBuffer);
    screenOutput::present(rowBuffer, portrait() ? 296 : CONTENT_HEIGHT);
    dirty = false;
    return;
  }
  if (localSettings::active) {localSettings::draw(rowBuffer);dirty=false;return;}
  if (provisioning && !wifiSetup::qr()) {wifiSetup::draw(rowBuffer,portrait());dirty=false;return;}
  if (!provisioning && page == 4) {drawMenu(rowBuffer,displaySettings.enabledModules,portrait());dirty=false;return;}
  if (!provisioning && singleShown()) {drawSingle(animationOnly);dirty=false;return;}
  if (drawToolPage(animationOnly)) return;
  if (portrait()) {drawPortrait(animationOnly);dirty=false;return;}
  if(provisioning)drawSetup(rowBuffer,i18n::codes[setupLocale],setupStep,String("http://")+WiFi.softAPIP().toString()+"/");
  else if (page == 0) drawLargeClocks(animationOnly);
  else if(page==5){
    if (capturingScreen) {
      for (int row=0;row<3;++row) {
        tracker::rowStart(rowBuffer);
        lcdText::draw(rowBuffer,"MFA",12,12-row*74,220,24,screenOutput::ink(),screenOutput::background());
        lcdText::draw(rowBuffer,text("footer.menu"),250,8-row*74,62,14,screenOutput::ink(),screenOutput::background());
        lcdText::draw(rowBuffer,"******",12,88-row*74,296,24,screenOutput::ink(),screenOutput::background());
        lcdText::draw(rowBuffer,text("preview.protected"),12,158-row*74,296,14,screenOutput::ink(),screenOutput::background());
        screenOutput::present(rowBuffer,row*74);
      }
    }
    else drawMfa(rowBuffer,displaySettings.language,mfaGroup,mfaPin,mfaPinError,ntpSynced());
  }
  else
    tracker::drawPages(page, displaySettings.language, rowBuffer,
                       page == 3 ? weatherGroup : page==1?btcGroup:stockGroup,
                       page == 3 ? displaySettings.weatherRegular : displaySettings.bitcoinRegular);
  if (animationOnly) return;
  drawFooter(rowBuffer);
  screenOutput::present(rowBuffer,CONTENT_HEIGHT);
  dirty = false;
}
void beginPageTransition(int effect);
void handleBoot(bool ready = true) {
  uint32_t now = millis();
  BootAction action = bootButton.poll(digitalRead(0), now);
  uint32_t held = bootButton.held(now);
  int countdown =
      held >= 1000 ? int((5000 - min(held, uint32_t(5000)) + 999) / 1000) : 0;
  if (countdown != holdSeconds) {
    holdSeconds = countdown;
    dirty = true;
  }
  if (held && page == 4)
    navigation.menuAt = now;
  if (action == BootAction::Long)
    requestWifiReset();
  if (!ready)
    return;
  if ((action == BootAction::Single || action == BootAction::Double) && hwfx::active())
    hwfx::cancel();  // never change page or rotation halfway through a push
  if ((action == BootAction::Single || action == BootAction::Double) && alarms::ringing()) {
    // BOOT while ringing: single = snooze (or +5 min / stop pomodoro), double = dismiss.
    if (action == BootAction::Single) alarms::secondary(time(nullptr), now);
    else alarms::dismiss();
    displayRuntime.activity(now);
    dirty = true;
    return;
  }
  if (action == BootAction::Single) {
    if(!displayRuntime.content())displayRuntime.wake(now);
    displayRuntime.activity(now);
    if(page==5){mfa::lock();clearMfaPin();}
    if(provisioning){if(wifiSetup::qr())nextSetupLanguage();else{setupLocale=(setupLocale+1)%7;wifiSetup::languageChosen=true;dirty=true;}return;}
    if (localSettings::active) {localSettings::close();return;}
    if (singleShown()) return;
    // Compute the next app first; the outgoing screen is still visible for the transition.
    Navigation next=navigation;
    next.cycle();
    if (next.page!=page) {
      const int chosen=displaySettings.transition.boot;
      // Do not hold a large transition sprite while the radio acquires its decoder.
      beginPageTransition((chosen && (next.page==modules::RADIO_PAGE || page==modules::RADIO_PAGE)) ? pageTransition::DIP : chosen);
    }
    navigation.cycle();
    selectContent(navigation.page);
  }
  if (action == BootAction::Double) {
    if(!displayRuntime.content())displayRuntime.wake(now);
    displayRuntime.activity(now);
    if (!rotateDisplay(carousel::nextAngle(displaySettings.angle)))
      logOut.println("ROTATION_SAVE_FAILED");
  }
}
// ---- Hardware page transitions (no full-frame buffers) --------------------------
// 11/12: the panel's own vertical-scroll registers (VSCRDEF 0x33 / VSCRSADD 0x37) slide
// the old page out at full resolution. The panel scrolls along its native 320-line axis,
// so landscape pages move left/right and portrait pages move up/down. Display memory is a
// ring: lines that just scrolled off are overwritten with the new page and come back in
// from the other side. Rendering a page is the slow part, so each render caches the next
// band (up to 80 lines) of the new page in a small sprite; frames in between only push a
// few lines from that cache and move the scroll offset, which keeps the motion on time.
// 13: dims the backlight to black, draws the new page and fades back in.
namespace hwfx {
constexpr int SCROLL = 11, SCROLL_BACK = 12, DIP = 13, AXIS = 320, ACROSS = 240;

int effect = 0, direction = 1, sign = 1, done = 0, cacheFrom = 0, cacheTo = 0, bandWidth = 0;
int renders = 0;
uint32_t started = 0, renderMs = 0;
uint8_t brightness = 0;
bool drewNewPage = false;
lgfx::LGFX_Sprite cache(&lcd);
bool active() { return effect != 0; }
void writeScrollOffset(int lines) {
  lcd.startWrite();
  lcd.writeCommand(0x37);
  lcd.writeData16(uint16_t(((lines % AXIS) + AXIS) % AXIS));
  lcd.endWrite();
}
void defineScrollArea() {
  lcd.startWrite();
  lcd.writeCommand(0x33);
  lcd.writeData16(0);
  lcd.writeData16(AXIS);
  lcd.writeData16(0);
  lcd.endWrite();
}
// Direction of the scroll offset in logical coordinates. LovyanGFX sets the MADCTL ML
// (refresh order) bit in exactly the rotations whose scroll axis is mirrored in frame memory,
// and ML reverses the scroll as well, so the two cancel: a growing offset moves the image
// towards lower x (landscape) or y (portrait) in every rotation, on both controllers.
// Verified on ILI9341 rotation 1 and ST7789 rotations 1 and 3.
int scrollSign() { return 1; }
// Progress [from,to) along the scroll axis -> panel lines in drawing coordinates.
int lineStart(int from, int to) { return direction > 0 ? from : AXIS - to; }
int cacheLine = 0;  // drawing coordinate of the cache's first line
// Sink for draw(): copy the overlap of each rendered strip into the cache sprite.
void cacheSink(lgfx::LGFX_Sprite &strip, int y) {
  if (!portrait()) strip.pushSprite(&cache, -cacheLine, y);
  else strip.pushSprite(&cache, 0, y - cacheLine);
}
void renderCache(int from) {
  cacheFrom = from;
  cacheTo = min(AXIS, from + bandWidth);
  cacheLine = lineStart(cacheFrom, cacheTo);
  const uint32_t at = millis();
  screenOutput::sink = cacheSink;
  screenOutput::suppress = true;  // keeps draw() from clearing the panel
  draw();
  screenOutput::suppress = false;
  screenOutput::sink = nullptr;
  renderMs += millis() - at;
  ++renders;
}
void finish() {
  if (effect == SCROLL || effect == SCROLL_BACK) {
    writeScrollOffset(pixelShift);  // back to the anti burn-in shift (0 when off)
    PERF_LOG("HWFX effect=%d renders=%d renderMs=%lu avg=%lu total=%lu duration=%d band=%d\n",
                  effect, renders, (unsigned long)renderMs,
                  (unsigned long)(renders ? renderMs / renders : 0),
                  (unsigned long)(millis() - started), int(displaySettings.transition.duration),
                  bandWidth);
  }
  if (effect == DIP) lcd.setBrightness(brightness);
  cache.deleteSprite();
  effect = 0;
  dirty = true;
  carouselRuntime.restart(millis());
}
bool start(int chosen) {
  if (chosen == DIP) {
    effect = DIP;
    brightness = lcd.getBrightness();
    drewNewPage = false;
    started = millis();
    return true;
  }
  if (tracker::busy()) return false;
  cache.setColorDepth(16);
  bandWidth = 0;
  // LovyanGFX also allocates DMA descriptors while it pushes the band and does not check the
  // result (a failed allocation crashes in Bus_SPI::addDMAQueue), so a band is only used when
  // enough DMA memory stays free next to it; otherwise the zero-memory dip runs instead.
  for (int width : {80, 48, 32}) {  // 37.5 KB, 22.5 KB, 15 KB; freed when done
    if (!(portrait() ? cache.createSprite(ACROSS, width) : cache.createSprite(width, ACROSS))) continue;
    if (heap_caps_get_largest_free_block(MALLOC_CAP_DMA) >= 12288 && heap_caps_get_free_size(MALLOC_CAP_DMA) >= 24576) {
      bandWidth = width;
      break;
    }
    cache.deleteSprite();
  }
  if (!bandWidth) return start(DIP);
  effect = chosen;
  direction = chosen == SCROLL ? 1 : -1;
  sign = scrollSign();
  done = cacheFrom = cacheTo = renders = 0;
  renderMs = 0;
  started = millis();
  defineScrollArea();
  return true;
}
float timeline() {
  return min(1.0f, float(millis() - started) / max(100, int(displaySettings.transition.duration)));
}
void step() {
  const float t = timeline();
  if (effect == DIP) {
    // Perceived brightness is roughly quadratic in PWM duty.
    float level = 0;
    if (t < .42f) level = 1 - clockfx::easeInOutSine(t / .42f);
    else if (t > .58f) level = clockfx::easeInOutSine((t - .58f) / .42f);
    if (t >= .42f && !drewNewPage) {
      lcd.setBrightness(0);
      draw();
      drewNewPage = true;
    }
    lcd.setBrightness(uint8_t(brightness * level * level + .5f));
    if (t >= 1) finish();
    return;
  }
  int next = t >= 1 ? AXIS : min(AXIS - 1, int(clockfx::easeInOutCubic(t) * AXIS));
  if (next <= done) return;
  if (done >= cacheTo) renderCache(done);  // slow path: one render per band
  next = min(next, cacheTo);
  // Push lines [done,next) of the new page from the cache, then move the scroll offset.
  const int line = lineStart(done, next), count = next - done;
  if (!portrait()) lcd.setClipRect(line, 0, count, ACROSS);
  else lcd.setClipRect(0, line, ACROSS, count);
  if (!portrait()) cache.pushSprite(cacheLine, 0);
  else cache.pushSprite(0, cacheLine);
  lcd.clearClipRect();
  done = next;
  writeScrollOffset(sign * direction * done);
  if (done >= AXIS) finish();
}
void cancel() { if (active()) finish(); }
}
// ---- Anti burn-in --------------------------------------------------------------------
// IPS panels keep a faint image of what stands still for days. Two remedies:
// - Pixel shift: every 4 minutes the panel's scroll offset (the hwfx registers) moves the
//   whole picture 0 -> 1 -> 2 -> 1 lines along its native axis (landscape: left / right,
//   portrait: up / down). Nothing is redrawn; the 1-2 lines leaving one edge come back at
//   the other (usually background).
// - Daily refresh: at antiBurnMinute (first clock's zone), 30 s of black, white, red, green,
//   blue, black over the whole screen. Mode auto skips it only when idle really turns the
//   screen off (idle "off", or the screensaver followed by off); daily always runs; a dark
//   screen or a ringing alarm skips it (ANTI_BURN skipped (...)). A touch ends it early.
namespace antiBurn {
constexpr uint32_t SHIFT_MS = 240000, STEP_MS = 5000;
constexpr int8_t SHIFTS[] = {0, 1, 2, 1};
constexpr uint32_t COLORS[] = {0x000000, 0xffffff, 0xff0000, 0x00ff00, 0x0000ff, 0x000000};
bool running = false, areaDefined = false;
int step = -1, shiftStep = 0, checkedMinute = -1, lastDay = -1;
uint32_t startedAt = 0, shiftAt = 0;
void start(uint32_t now) {
  hwfx::cancel();
  running = true;
  step = -1;
  startedAt = now;
}
void stop() {
  if (!running) return;
  running = false;
  saverDrawn = -1;
  panelOverwritten = true;
  panelReset = true;
  dirty = true;
  logOut.println("ANTI_BURN done");
}
void startNow(uint32_t now) {  // System > Maintenance: whatever the settings say
  if (!displayRuntime.screenOn) displayRuntime.wake(now);
  logOut.println("ANTI_BURN start (manual)");
  start(now);
}
void tick(uint32_t now) {
  if (running) {
    if (alarms::ringing() || provisioning) { stop(); return; }
    const int s = int(uint32_t(now - startedAt) / STEP_MS);
    if (s >= int(sizeof(COLORS) / sizeof(COLORS[0]))) { stop(); return; }
    if (s != step && displayRuntime.screenOn) {
      step = s;
      lcd.fillScreen(lcd.color888(COLORS[s] >> 16, COLORS[s] >> 8 & 255, COLORS[s] & 255));
    }
  }
  // Pixel shift: never in the middle of a page transition or while the colours run.
  if (!running && !hwfx::active() && displayRuntime.screenOn && uint32_t(now - shiftAt) >= SHIFT_MS) {
    shiftAt = now;
    shiftStep = (shiftStep + 1) % 4;
    pixelShift = SHIFTS[shiftStep];
    if (!areaDefined) { hwfx::defineScrollArea(); areaDefined = true; }
    hwfx::writeScrollOffset(pixelShift);
  }
  // The daily refresh, once a day at its minute.
  if (!ntpSynced()) return;
  const time_t utc = time(nullptr), local = utc + offsetAt(utc, displaySettings.selected[0]) * 60;
  tm date;
  gmtime_r(&local, &date);
  const int minute = date.tm_hour * 60 + date.tm_min, day = date.tm_year * 400 + date.tm_yday;
  if (minute == checkedMinute) return;
  checkedMinute = minute;
  const auto &c = displaySettings.system;
  if (minute != c.antiBurnMinute || day == lastDay || c.antiBurn == controls::BURN_OFF || running) return;
  lastDay = day;
  const char *reason = nullptr;
  if (c.antiBurn == controls::BURN_AUTO && c.idleSeconds && (c.idleAction == controls::IDLE_OFF || c.saverOffMinutes))
    reason = "auto: idle turns the screen off";
  else if (!displayRuntime.screenOn) reason = "screen off";
  else if (alarms::ringing()) reason = "alarm ringing";
  else if (provisioning) reason = "Wi-Fi setup";
  if (reason) { logOut.printf("ANTI_BURN skipped (%s)\n", reason); return; }
  logOut.println("ANTI_BURN start");
  start(now);
}
}  // namespace antiBurn
bool antiBurnRunning() { return antiBurn::running; }
void requestAntiBurnStop() { antiBurn::stop(); }
// Page transitions are hardware-only now (panel scroll or backlight); see hwfx above.
void beginPageTransition(int effect){
  effect=pageTransition::migrate(effect);
  if(!effect||page==5||hwfx::active()||alarms::ringing())return;
  if(effect!=hwfx::DIP&&tracker::busy())effect=hwfx::DIP;  // fetch running: zero-memory effect
  hwfx::start(effect);
}
// Manual paging is local to the currently visible app. Automatic carousel remains separate.
int manualPageCount() {
  // The first clock frame can be drawn while Wi-Fi connects, before tracker::begin().
  if (!tracker::ready()) return page == 0 ? clockPages() : 1;
  const auto config=tracker::config();
  switch (page) {
    case 0: return clockPages();
    case 3: case modules::AIR_PAGE: return max(1, int(config.cityCount));
    case 1: return max(1, int(config.currencyCount));
    case 2: return max(1, tracker::stockPages(config));
    case 5: return mfa::configured() && !mfa::unlocked() ? 1 : max(1, mfa::count());
    case modules::ALARM_PAGE: return ALARM_PAGES;
    case modules::CALENDAR_PAGE: return CALENDAR_PAGES;
    default: return 1;
  }
}
void stepPages(int direction) {
  const int count=manualPageCount();
  int *group=nullptr;
  switch (page) {
    case 0: group=&clockGroup; break;
    case 3: group=&weatherGroup; break;
    case 1: group=&btcGroup; break;
    case 2: group=&stockGroup; break;
    case 5: group=&mfaGroup; break;
    case modules::ALARM_PAGE: group=&alarmGroup; break;
    case modules::CALENDAR_PAGE: group=&calendarGroup; break;
    case modules::AIR_PAGE: group=&airGroup; break;
  }
  if (group && count>1) *group=manualNavigation::next(*group,count,direction);
}
// ---- Carousel (carousel.h) -----------------------------------------------------------
// Sub-pages a page has now; 0 when its module is off.
int carouselGroups(int p){
  if(!modules::enabled(displaySettings.enabledModules,p))return 0;
  switch(p){
    case 0:return clockPages();
    case 3:case modules::AIR_PAGE:return tracker::config().cityCount;
    case modules::CALENDAR_PAGE:return CALENDAR_PAGES;
    case modules::ALARM_PAGE:return ALARM_PAGES;
    case 1:return tracker::config().currencyCount;
    case 2:return tracker::stockPages(tracker::config());
  }
  return 0;  // MFA is never played
}
int currentGroup(){
  switch(page){
    case 0:return clockGroup%max(1,clockPages());
    case 3:return weatherGroup;
    case modules::AIR_PAGE:return airGroup;
    case modules::CALENDAR_PAGE:return calendarGroup%CALENDAR_PAGES;
    case modules::ALARM_PAGE:return alarmGroup%ALARM_PAGES;
    case 1:return btcGroup;
    case 2:return stockGroup;
  }
  return 0;
}
bool displayPage();
// Seconds on the page shown: its own time when ticked; 10 s on another display page;
// unticked calendar / alarm pages (someone may be using them) wait.
int carouselDwell(){
  const int seconds=carousel::dwell(displaySettings.carousel,page,currentGroup());
  return seconds?seconds:displayPage()?carousel::DEFAULT_SECONDS:0;
}
void carouselStep(){
  carousel::Spot next;
  if(!carousel::next(displaySettings.carousel,modules::nav,modules::NAV,carouselGroups,page,currentGroup(),next))return;
  if(next.page==page&&next.group==currentGroup())return;
  if(displaySettings.transition.enabled)beginPageTransition(displaySettings.transition.carousel);
  switch(next.page){
    case 0:clockGroup=next.group;break;
    case 3:weatherGroup=next.group;break;
    case modules::AIR_PAGE:airGroup=next.group;break;
    case modules::CALENDAR_PAGE:calendarGroup=next.group;calendarScreen::monthOffset=0;calendarScreen::detailDay=-1;break;
    case modules::ALARM_PAGE:alarmGroup=next.group;break;
    case 1:btcGroup=next.group;break;
    case 2:stockGroup=next.group;break;
  }
  if(page==5){mfa::lock();clearMfaPin();}
  navigation.select(next.page);
}
// Single screen: show the page of cell `i` until five seconds pass without a touch.
void openSingleCell(int i){
  if(i<0||i>=singleView::CELLS)return;
  const auto t=singleView::target(displaySettings.single.cells[i],clocksPerPage());
  switch(t.page){
    case 0:clockGroup=t.group%clockPages();break;
    case 3:weatherGroup=t.group%max(1,int(tracker::config().cityCount));break;
    case modules::AIR_PAGE:airGroup=t.group%max(1,int(tracker::config().cityCount));break;
    case modules::CALENDAR_PAGE:calendarGroup=t.group;calendarScreen::monthOffset=0;calendarScreen::detailDay=-1;break;
    case modules::ALARM_PAGE:alarmGroup=t.group;break;
    case 1:btcGroup=t.group%max(1,int(tracker::config().currencyCount));break;
    case 2:stockGroup=t.group%tracker::stockPages(tracker::config());break;
  }
  singleDetail=true;
  singleTouchedAt=millis();
  if(page==5){mfa::lock();clearMfaPin();}
  navigation.select(t.page);
  clockAt=weatherAt=millis();
  dirty=true;
}
// Back to the single screen five seconds after the last touch, unless something is open.
void singleTick(uint32_t now){
  if(!singleDetail)return;
  if(!displaySettings.singleScreen){singleDetail=false;return;}
  if(page==4||localSettings::active||quickPanel::open||touchSearch::active()||alarmEditor::open||eventEditor::open||
     alarms::ringing()!=alarms::NONE){singleTouchedAt=now;return;}
  if(uint32_t(now-singleTouchedAt)<singleView::RETURN_MS)return;
  singleDetail=false;
  calendarScreen::detailDay=-1;
  dirty=true;
}
// Holding a finger still opens the menu wherever a page is shown (also closes the alarm
// editor and the calendar day view).
// Display pages have nothing to tap: thirds of the screen page and open the menu.
// (MFA, calendar, alarm and calculator pages are operation pages.)
bool displayPage(){return page==0||page==1||page==2||page==3||page==modules::AIR_PAGE;}
bool footerNav(){
  const auto &layout=portrait()?displaySettings.footer.portrait:displaySettings.footer.landscape;
  return layout.nav && !provisioning && !displaySettings.singleScreen && page!=4 && holdSeconds<=0 &&
         !wifiDetailsOpen && !localSettings::active && !touchSearch::active() && !quickPanel::open &&
         !alarmEditor::open && !eventEditor::open && calendarScreen::detailDay<0 && manualPageCount()>1;
}
bool longPressAllowed(){
  return !provisioning && !alarms::ringing() && displayRuntime.screenOn &&
         (page!=4 || wifiDetailsOpen || localSettings::active || touchSearch::active() || quickPanel::open);
}
void longPress(){
  if(!longPressAllowed())return;
  carouselRuntime.restart(millis());
  displayRuntime.activity(millis());
  hwfx::cancel();
  wifiDetailsOpen=false;
  alarmEditor::close();
  eventEditor::close();
  if (touchSearch::active()) touchSearch::close();
  if (localSettings::active) localSettings::close();
  quickPanel::close();
  calendarScreen::detailDay=-1;
  if(page==5){mfa::lock();clearMfaPin();}
  navigation.menu(millis());
  dirty=true;
}
// A finished touch: taps act where the finger landed; swipes change page (see
// Navigation::gesture). A tap on an ordinary page opens the menu.
// One page back or forward with the configured transition (swipes, taps, status bar).
void stepPage(int direction){
  if(manualPageCount()<=1)return;
  if(page==5)mfa::activity(millis());
  hwfx::cancel();  // a page change during a push jumps to its end before the next page
  calendarScreen::detailDay=-1;
  if(page==modules::CALENDAR_PAGE)calendarScreen::monthOffset=0;
  beginPageTransition(direction<0?displaySettings.transition.left:displaySettings.transition.right);
  stepPages(direction);
  clockAt = stockAt = weatherAt = btcAt = millis();
  dirty = true;
}
void touchRelease(int tx,int ty,int endX,int endY,bool remote){
  singleTouchedAt=millis();  // the single screen's detail page stays while it is used
  carouselRuntime.restart(millis());
  clockAt = stockAt = weatherAt = btcAt = millis();
  // Horizontal swipes select pages in both orientations.
  const auto gesture=Navigation::gesture(tx,ty,endX,endY,false);
  const bool tap=gesture==Navigation::TAP;
  if(!provisioning&&alarms::ringing()){
    if(!tap){displayRuntime.activity(millis());return;}
    // Ring overlay: left half = snooze / +5 min / stop pomodoro, right half = dismiss.
    // A calendar reminder is dismissed by any tap.
    if(alarms::ringing()==alarms::EVENT)alarms::dismiss();
    else if(tx<(portrait()?120:160))alarms::secondary(time(nullptr),millis());
    else alarms::dismiss();
    displayRuntime.activity(millis());dirty=true;return;
  }
  if(!displayRuntime.content()){displayRuntime.wake(millis());dirty=true;return;}
  displayRuntime.activity(millis());
  if (wifiDetailsOpen) { if (tap) { wifiDetailsOpen=false; dirty=true; } return; }
  if (tap && !provisioning && !localSettings::active && !quickPanel::open && !touchSearch::active() &&
      !alarmEditor::open && !eventEditor::open && page != 4 && !(page == modules::SDCARD_PAGE && sdScreen::fullScreen()) && wifiHitX >= 0 && tx >= wifiHitX-2 && tx < wifiHitX+17 && ty >= wifiHitY-2 && ty < wifiHitY+14) {
    hwfx::cancel(); wifiDetailsOpen=true; wifiDetailsAt=millis(); dirty=true; return;
  }
  if(provisioning){if(tap){wifiSetup::touch(tx,ty,portrait(),millis());dirty=true;}return;}
  if (touchSearch::active()) {if(tap)touchSearch::touch(tx, ty, portrait());dirty=true;return;}
  if (quickPanel::open) {if(tap)quickPanel::touch(tx, ty, portrait(), millis());dirty=true;return;}
  if (localSettings::active) {if(tap)localSettings::touch(tx, ty);return;}
  if (page == 4) {
    if(!tap)return;
    const int target = menuHit(displaySettings.enabledModules, tx, ty, portrait());
    if (target == menuSettingsPage) localSettings::open();
    else if (target == menuQuickPage) {quickPanel::show(millis()); dirty = true;}
    else if (target == menuTimerPage) {alarmGroup = 1; selectContent(modules::ALARM_PAGE);}
    else if (target == modules::ALARM_PAGE) {alarmGroup = 0; selectContent(target);}
    else if (target == modules::CALENDAR_PAGE) {calendarGroup = 0; calendarScreen::monthOffset = 0; selectContent(target);}
    else if (target >= 0) selectContent(target);
    return;
  }
  hwfx::cancel();  // menus and settings draw over the screen; finish any push first
  if (gesture == Navigation::NONE) return;
  // Hit only actual footer controls; empty status-bar areas do nothing.
  if (ty >= contentHeight()) {
    if (tap && !alarmEditor::open && !eventEditor::open && calendarScreen::detailDay<0) {
      const int width=lcd.width();
      if (footerNav() && ty < contentHeight()+18 && tx < 12) stepPage(-1);
      else if (footerNav() && ty < contentHeight()+18 && tx >= width-12) stepPage(1);
      else if (manualNavigation::hit(tx,ty,footerTitleX,footerTitleY,footerTitleWidth,12)) longPress();
    }
    return;
  }
  // Single screen: a tap opens the touched cell's page (swipes do nothing here).
  if (singleShown()) { if (tap) openSingleCell(singleView::hit(tx, ty, portrait())); return; }
  const bool mfaLocked = page == 5 && mfa::configured() && !mfa::unlocked();
  if (tap && mfaLocked) {
    if (ty < 38 && tx > (portrait() ? 165 : 245)) navigation.menu(millis());
    else if (!remote && ty >= (portrait() ? 64 : 44) && ty < (portrait() ? 284 : 220) && !mfa::retrySeconds()) {
      int key=portrait()?((ty-64)/55)*3+tx/80:((ty-44)/44)*3+min(2,tx/107);
      if(key==9){if(mfaPinLength)mfaPin[--mfaPinLength]=0;}
      else if(key==11){
        if(mfaPinLength==6){bool ok=mfa::unlockPin(mfaPin);clearMfaPin();mfaPinError=!ok;mfaGroup=0;}
      }else if(mfaPinLength<6){mfaPinError=false;mfaPin[mfaPinLength++]=key==10?'0':'1'+key;mfaPin[mfaPinLength]=0;}
    }
    dirty=true;
    return;
  }
  // A drag started on an alarm control belongs to that control, not page navigation.
  if (!tap && page==modules::ALARM_PAGE && !alarmEditor::open) {
    if (alarmGroup%ALARM_PAGES==0 && alarmEditor::listHit(tx,ty,portrait())) return;
    if (alarmGroup%ALARM_PAGES==1 &&
        (alarmScreen::timerButton(tx,ty,portrait())>=0 || alarmScreen::timerPreset(tx,ty,portrait())>=0)) return;
  }
  // Alarm list: "+", switches and rows; the editor takes every tap while open.
  if (page == modules::ALARM_PAGE && alarmGroup % ALARM_PAGES == 0 && alarmEditor::open) {
    if (tap) {
      const int button = alarmEditor::hit(tx, ty, portrait());
      if (button >= 0) alarmEditor::press(button, millis(), portrait());
      dirty = true;
    }
    return;
  }
  if (tap && page == modules::ALARM_PAGE && alarmGroup % ALARM_PAGES == 0 &&
      alarmEditor::listTap(tx, ty, portrait(), millis())) {
    dirty = true;
    return;
  }
  // Calendar event editor (from the day view) takes every tap while open.
  if (page == modules::CALENDAR_PAGE && eventEditor::open) {
    if (tap) eventEditor::touch(tx, ty, portrait(), millis());
    dirty = true;
    return;
  }
  // Calendar day view: swipes move a day, the back button returns to the month, "+" adds
  // an event, tapping one of your events edits it.
  if (page == modules::CALENDAR_PAGE && calendarGroup % CALENDAR_PAGES == 1 && calendarScreen::detailDay >= 0) {
    calendarScreen::browsedAt = millis();
    if (tap && calendarScreen::dayBack(tx, ty, portrait())) calendarScreen::detailDay = -1;
    else if (tap && calendarScreen::dayAdd(tx, ty, portrait())) eventEditor::edit(-1, calendarScreen::detailDay, millis());
    else if (tap && calendarScreen::dayEventAt(ty) >= 0) eventEditor::edit(calendarScreen::dayEventAt(ty), calendarScreen::detailDay, millis());
    else if (!tap) calendarScreen::stepDay(gesture == Navigation::PREVIOUS ? -1 : 1, millis());
    dirty = true;
    return;
  }
  if (tap && page == modules::ALARM_PAGE && alarmGroup % ALARM_PAGES == 1 &&
      alarms::timer(millis()).mode == alarms::TimerMode::Idle && alarmScreen::timerPreset(tx, ty, portrait()) >= 0) {
    alarms::startCountdown(alarmScreen::presetMinutes[alarmScreen::timerPreset(tx, ty, portrait())] * 60UL, millis());
    dirty = true;
    return;
  }
  if (tap && page == modules::ALARM_PAGE && alarmGroup % ALARM_PAGES == 1 &&
      alarmScreen::timerButton(tx, ty, portrait()) >= 0) {
    alarmScreen::timerPress(alarmScreen::timerButton(tx, ty, portrait()), millis());
    dirty = true;
    return;
  }
  // Radio drags never navigate away, including in portrait and remote preview.
  if (page == modules::RADIO_PAGE && !tap) {
    if (radioScreen::volumeZone(tx, ty, portrait())) {
      radio::setVolume(radioScreen::volumeAt(endX, portrait()));
      dirty = true;
    }
    return;
  }
  // Radio page: buttons, volume track and station browser.
  if (tap && page == modules::RADIO_PAGE && radioScreen::tap(tx, ty, portrait(), rowBuffer)) {
    lcdText::restart();
    dirty = true;
    return;
  }
  if (page == modules::SDCARD_PAGE) {
    // The SD card app is reached from the menu only; its menu key returns there.
    if (!tap) return;
    if (sdScreen::tap(rowBuffer, tx, ty, portrait()) == 'M') { sdScreen::release(); navigation.menu(millis()); }
    lcdText::restart();
    dirty = true;
    return;
  }
  if (page == modules::CALCULATOR_PAGE) {
    // The calculator is not part of paging: its menu key returns to the menu.
    if (!tap) return;
    const char key = calculatorScreen::hit(tx, ty, portrait());
    if (key == 'M') navigation.menu(millis());
    else if (key) calculatorScreen::press(key);
    dirty = true;
    return;
  }
  if (page == modules::CALENDAR_PAGE && !eventEditor::open) {
    if (!tap) {
      stepPage(gesture == Navigation::PREVIOUS ? -1 : 1); return;
    }
    if (calendarGroup % CALENDAR_PAGES == 0 && ty < contentHeight()) {
      calendarGroup = calendarNavigation::overviewTarget(tx, ty, portrait());
      calendarScreen::detailDay=-1; calendarScreen::monthOffset=0; dirty=true; return;
    }
  }
  if (tap && page == modules::CALENDAR_PAGE && calendarGroup % CALENDAR_PAGES == 1) {
    if (calendarScreen::headerHit(tx, ty, portrait())) calendarScreen::browse(calendarScreen::headerHit(tx, ty, portrait()), millis());
    else if (calendarScreen::cellDay(tx, ty, portrait()) >= 0) calendarScreen::openDay(calendarScreen::cellDay(tx, ty, portrait()), millis());
    dirty = true;
    return;
  }
  if (tap && !displayPage()) return;  // operation pages: only their own elements take taps
  if (tap) { longPress(); return; }
  stepPage(gesture == Navigation::PREVIOUS ? -1 : 1);
}
void inputs() {
  handleBoot();
  static bool held = false,wakeTouch=false,sliderGesture=false,radioVolumeGesture=false,pressed=false,moved=false;
  static int lastX = 0, lastY = 0;
  static uint32_t downAt = 0;
  static int tx = 0, ty = 0, startX = 0, startY = 0, endX = 0, endY = 0;
  uint16_t x, y;
  bool down = lcd.getTouchRaw(&x, &y);
  touchInProgress = down;
  if (down) {
    const uint32_t now=millis();
    carouselRuntime.restart(now);
    clockAt = stockAt = weatherAt = btcAt = now;
  }
  // The first touch on a dark screen, the screensaver, the night clock or the anti burn-in
  // colours only brings the page back: nothing on it is pressed.
  if(down&&!held&&antiBurnRunning()){requestAntiBurnStop();wakeTouch=true;}
  else if(down&&!held&&!displayRuntime.content()){
    displayRuntime.wake(millis());wakeTouch=true;dirty=true;
  }
  if (down) {
    if (touchCal::valid) {  // measured on this panel
      const auto point = touchCal::screen(x, y, displaySettings.angle);
      tx = point.x; ty = point.y;
    } else {
    #ifdef ORIEL_PANEL_ST7789
    auto point = st7789touch::screenPoint(x,y,displaySettings.angle);
    tx=point.x;ty=point.y;
    #else
    float a = (int(x) - 10) * 320.0f / 4080, b = (int(y) - 10) * 240.0f / 4080;
    tx = constrain(lround(-.0073192 * a + 1.5663091 * b - 15.013089), 0L, 319L);
    ty = constrain(lround(.8411452 * a - .0050671 * b - 16.957182), 0L, 239L);
    if (!displaySettings.rotated) {
      tx = 319 - tx;
      ty = 239 - ty;
    }
    if (portrait()) {
      const int landscapeX = tx;
      tx = displaySettings.angle == 90 ? ty : 239 - ty;
      ty = displaySettings.angle == 90 ? 319 - landscapeX : landscapeX;
    }
    #endif
    }
    // Resistive panels report a stray point as the finger lifts: the swipe ends at the
    // sample before the last one.
    if (!held) {
      startX = endX = tx; startY = endY = ty; downAt = millis(); pressed = moved = false;
      radioVolumeGesture = !wakeTouch && !provisioning && !alarms::ringing() &&
          !localSettings::active && !quickPanel::open && !touchSearch::active() &&
          !singleShown() && page == modules::RADIO_PAGE && radioScreen::volumeZone(tx, ty, portrait());
    }
    else { endX = lastX; endY = lastY; }
    if (abs(tx - startX) > Navigation::TAP_SLOP || abs(ty - startY) > Navigation::TAP_SLOP) moved = true;
    // Long press: 0.6 s without moving opens the menu while the finger is still down.
    if (held && !moved && !pressed && !wakeTouch && uint32_t(millis() - downAt) >= 600 && longPressAllowed()) {
      pressed = true;
      if (radioVolumeGesture) radio::setVolume(radio::volume());
      radioVolumeGesture=false;
      sliderGesture=false;
      longPress();
    }
    lastX = tx; lastY = ty;
    if (!pressed && radioVolumeGesture) { radio::setVolume(radioScreen::volumeAt(tx, portrait()), false); dirty=true; }
    else if (!pressed && !wakeTouch && localSettings::drag(tx, ty, !held)) sliderGesture = true;
    const uint32_t touchedNow=millis();
    displayRuntime.activity(touchedNow);
    if (page == modules::CALENDAR_PAGE && (calendarScreen::detailDay>=0 || calendarScreen::monthOffset)) calendarScreen::browsedAt=touchedNow;
    if (page == modules::RADIO_PAGE && radioScreen::view==radioScreen::BROWSE) radioScreen::touchedAt=touchedNow;
    if (alarmEditor::open) alarmEditor::touchedAt=touchedNow;
    if (eventEditor::open) eventEditor::touchedAt=touchedNow;
    if (quickPanel::open) quickPanel::touchedAt=touchedNow;
    if (page == 4)
      navigation.menuAt = touchedNow;
  }
  if (held && !down && radioVolumeGesture) radio::setVolume(radioScreen::volumeAt(lastX, portrait()));
  else if(held&&!down&&!wakeTouch&&!sliderGesture&&!pressed&&displayRuntime.screenOn)touchRelease(startX,startY,endX,endY,false);
  if(!down){wakeTouch=false;sliderGesture=false;radioVolumeGesture=false;pressed=false;}
  held = down;
}
void writeDevice(JsonObject device) {
  cpuMonitor::write(device);
  // heapFree counts every internal heap, also the IRAM remainder that only holds code. These
  // are the bytes malloc can hand out, the largest single block and the lowest level seen.
  device["heapUsable"] = heap_caps_get_free_size(MALLOC_CAP_8BIT);
  device["heapUsableLargest"] = heap_caps_get_largest_free_block(MALLOC_CAP_8BIT);
  device["heapUsableMinimum"] = heap_caps_get_minimum_free_size(MALLOC_CAP_8BIT);
  // Least free stack ever seen per task, in bytes; 0 = the task is not running.
  device["stackLoop"] = uxTaskGetStackHighWaterMark(nullptr);
  device["stackData"] = tracker::stackFree();
  device["stackRadio"] = radio::stackFree();
  device["radioReserved"] = radio::reserved();
}
void writeLive(JsonObject live) {
  live["screenOn"]=displayRuntime.screenOn;live["scheduledOn"]=displayRuntime.scheduledOn;
  live["brightness"]=displayRuntime.brightness;live["ambientRaw"]=displayRuntime.ambientRaw;
  live["preview"]=displayRuntime.previewing(millis());
  live["backlightLevel"]=lcd.getBrightness();
  JsonArray ledDuty=live.createNestedArray("ledDuty");
  for(int i=0;i<3;++i)ledDuty.add(ledcRead(i));
  live["scheduleZone"]=zones[displaySettings.selected[0]].id;live["ledHardware"]="RGB";
}
// What the settings page polls every 4 s: the live parts only (~1 KB instead of the
// full settings, whose 12 KB document a playing station cannot spare).
String statusJson() {
  // 2 KB was enough at boot, but the CPU history fills up to 30 samples over the first
  // minutes and the carousel list can be long: the document overflowed and silently lost the
  // fields written last (ip, mac, ssid ...), so the page showed them only at first.
  DynamicJsonDocument doc(6656);  // + the busiest tasks (cpuMonitor)
  doc["ip"] = (provisioning ? WiFi.softAPIP() : WiFi.localIP()).toString();
  doc["mac"] = stationMac();
  doc["ssid"] = provisioning ? "Oriel-setup" : WiFi.SSID();
  doc["singleScreen"]=displaySettings.singleScreen;
  writeCarousel(doc.createNestedObject("carousel"),displaySettings.carousel);
  doc["enabledModules"]=displaySettings.enabledModules;
  writeDevice(doc.createNestedObject("device"));
  doc["rotated"] = displaySettings.rotated;
  doc["angle"] = displaySettings.angle;
  doc["heap"] = ESP.getFreeHeap();
  doc["provisioning"] = provisioning;
  doc["page"] = page;
  int number,total;pageInfo(number,total);doc["pageNumber"]=number;doc["pageTotal"]=total;
  writeLive(doc.createNestedObject("displayState"));
  if (doc.overflowed()) logOut.printf("STATUS_JSON_OVERFLOW capacity=%u\n", unsigned(doc.capacity()));
  String json;
  serializeJson(doc, json);
  return json;
}
String settingsJson() {
  DynamicJsonDocument doc(12288);
  doc["language"] = displaySettings.language;
  footerConfig::write(doc.createNestedObject("footer"),displaySettings.footer);
  themes::write(doc.createNestedObject("theme"),displaySettings.theme);
  doc["activeTheme"]=screenOutput::theme;
  doc["singleScreen"]=displaySettings.singleScreen;
  singleView::write(doc.createNestedArray("single"),displaySettings.single);
  writeAlarmDigits(doc.createNestedObject("alarmDigits"),displaySettings.alarmDigits);
  writeCarousel(doc.createNestedObject("carousel"),displaySettings.carousel);
  writeNumberFonts(doc.createNestedObject("fonts"), displaySettings);
  doc["enabledModules"]=displaySettings.enabledModules;
  writeDevice(doc.createNestedObject("device"));
  doc["screenMode"]=provisioning?"setup":displayRuntime.screenOn?"content":"sleep";
  doc["rotated"] = displaySettings.rotated;
  doc["angle"] = displaySettings.angle;
  doc["clockSeconds"] = displaySettings.clockSeconds;
  doc["clockShowSeconds"] = displaySettings.clockShowSeconds;
  {JsonObject perPage = doc.createNestedObject("clocksPerPage");
   perPage["landscape"] = displaySettings.clocksLandscape; perPage["portrait"] = displaySettings.clocksPortrait;}
  doc["stockPageSeconds"] = displaySettings.stockSeconds;
  doc["weatherPageSeconds"] = displaySettings.weatherSeconds;
  doc["btcPageSeconds"] = displaySettings.btcSeconds;
  doc["ip"] = (provisioning ? WiFi.softAPIP() : WiFi.localIP()).toString();
  doc["mac"] = stationMac();
  doc["ssid"] = provisioning ? "Oriel-setup" : WiFi.SSID();
  doc["heap"] = ESP.getFreeHeap();
  doc["loopStackFree"] = uxTaskGetStackHighWaterMark(nullptr);
  doc["networkStackFree"] = tracker::stackFree();
  doc["provisioning"] = provisioning;
  doc["timezoneVersion"] = "2026f";
  doc["menuTimeoutSeconds"] = 5;
  doc["page"] = page;
  doc["clockGroup"] = clockGroup;
  doc["stockGroup"] = stockGroup;
  doc["weatherGroup"] = weatherGroup;
  doc["btcGroup"] = btcGroup;
  doc["ntpSynced"]=ntpSynced();
  doc["ntpLastSync"]=ntpEverSynced?long((millis()-ntpSyncedAt)/1000):-1;
  doc["clock12"]=displaySettings.clock12;
  doc["ntpMinutes"]=displaySettings.ntpMinutes;
  int number,total;pageInfo(number,total);doc["pageNumber"]=number;doc["pageTotal"]=total;
  JsonArray currencies=doc.createNestedArray("availableCurrencies");
  for(auto code:market::currencyCodes)currencies.add(code);
  JsonArray effects=doc.createNestedArray("clockEffects");
  for(auto effect:clockfx::names)effects.add(effect);
  JsonArray styles=doc.createNestedArray("clockStyles");
  for(int i=0;i<displaySettings.count;++i){
    JsonObject style=styles.createNestedObject();
    style["id"]=zones[displaySettings.selected[i]].id;
    char color[8];snprintf(color,sizeof(color),"#%06lx",(unsigned long)displaySettings.colors[i]);
    style["color"]=color;
  }
  JsonObject animation=doc.createNestedObject("clockAnimation");
  JsonArray partEffects=animation.createNestedArray("effects"),durations=animation.createNestedArray("durations");
  for(int i=0;i<3;++i){partEffects.add(clockfx::names[displaySettings.animation.effects[i]]);durations.add(displaySettings.animation.durations[i]);}
  animation["separator"]=clockfx::separators[displaySettings.animation.separator];
  JsonObject system=doc.createNestedObject("display");const auto &c=displaySettings.system;
  system["idleSeconds"]=c.idleSeconds;system["brightness"]=c.brightness;system["automatic"]=c.automatic;
  system["autoMin"]=c.autoMin;system["autoMax"]=c.autoMax;system["darkRaw"]=c.darkRaw;system["brightRaw"]=c.brightRaw;
  system["schedule"]=c.schedule;system["onMinute"]=c.onMinute;system["offMinute"]=c.offMinute;
  system["ledEnabled"]=c.ledEnabled;system["ledMode"]=controls::ledModes[c.ledMode];
  system["ledBrightness"]=c.ledBrightness;system["ledFollowScreen"]=c.ledFollowScreen;
  writeScreenExtras(system,c);
  char ledColor[8];snprintf(ledColor,sizeof(ledColor),"#%06lx",(unsigned long)c.ledColor);system["ledColor"]=ledColor;
  writeLive(doc.createNestedObject("displayState"));
  updateCheck::write(doc.createNestedObject("update"));
  doc["maxWeatherPages"]=tracker::MAX_CITIES;doc["maxBtcPages"]=tracker::MAX_BTC_PAGES;
  doc["mfaConfigured"]=mfa::configured();
  doc["mfaUnlocked"]=mfa::unlocked();
  doc["brand"]="Oriel";
  hardware::describe(doc.createNestedObject("hardware"));
  doc["version"] = FIRMWARE_VERSION;
  doc["stocksPerPage"] = tracker::STOCKS_PER_PAGE;
  JsonArray stockMarkets = doc.createNestedArray("stockMarkets");
  for (const auto &info : stocks::markets) {
    JsonObject entry = stockMarkets.createNestedObject();
    entry["id"] = info.id;
    entry["currency"] = info.currency;
    entry["source"] = info.source == stocks::YAHOO ? "Yahoo" : "Tencent";
    entry["example"] = info.example;
  }
  JsonArray selected = doc.createNestedArray("zones");
  for (int i = 0; i < displaySettings.count; i++)
    selected.add(zones[displaySettings.selected[i]].id);
  JsonArray locales = doc.createNestedArray("locales");
  for (unsigned i = 0; i < sizeof(i18n::codes) / sizeof(i18n::codes[0]); i++) {
    JsonObject locale = locales.createNestedObject();
    locale["code"] = i18n::codes[i];
    locale["name"] = i18n::names[i];
  }
  if (doc.overflowed()) logOut.printf("SETTINGS_JSON_OVERFLOW capacity=%u\n", unsigned(doc.capacity()));
  String json;
  serializeJson(doc, json);
  return json;
}
void sendSettings() {
  web.sendHeader("Cache-Control", "no-store");
  web.send(200, "application/json; charset=utf-8", settingsJson());
}
void captiveRedirect(){
 if(!provisioning){web.send(404,"text/plain","Not in setup mode");return;}
 web.sendHeader("Cache-Control","no-store");web.sendHeader("Location",String("http://")+WiFi.softAPIP().toString()+"/");web.send(302,"text/plain","");
}
// Top-down RGB565 BMP is streamed strip by strip. No persistent framebuffer or MFA pixels.
// Packs everything that changes what a remote tap would hit. Page 3 bits, module mask 6 bits.
// Identifies what the screen shows (remote taps carry it back). Bits 0-3 page, 4-7 group,
// then orientation / mode flags and a 9-bit hash of the module mask and clock count.
uint32_t screenToken(){
  const int group=page==0?clockGroup:page==1?btcGroup:page==2?stockGroup:page==3?weatherGroup:page==5?mfaGroup
                 :page==modules::ALARM_PAGE?alarmGroup:page==modules::CALENDAR_PAGE?calendarGroup:page==modules::AIR_PAGE?airGroup:0;
  const uint32_t hash=(uint32_t(displaySettings.enabledModules)*31u+displaySettings.count)%509u;
  return uint32_t(page&15)|(uint32_t(group&15)<<4)|(uint32_t(displaySettings.rotated)<<8)|(uint32_t(provisioning)<<9)|
         (uint32_t(setupStep&1)<<10)|(uint32_t(displayRuntime.screenOn)<<11)|(uint32_t(singleShown())<<12)|
         (uint32_t(displaySettings.angle/90&3)<<13)|(uint32_t(localSettings::active)<<15)|(uint32_t(localSettings::revision&63)<<16)|
         (uint32_t(alarms::ringing()!=alarms::NONE)<<22)|(hash<<23);
}
void previewRleStrip(lgfx::LGFX_Sprite &b,int y){
 lgfx::rgb565_t pixels[320*4];uint8_t encoded[2048];size_t used=0;int width=lcd.width(),height=min(74,lcd.height()-y);uint16_t color=0,run=0;
 auto emit=[&]{if(!run)return;if(used+4>sizeof(encoded)){web.sendContent(reinterpret_cast<const char*>(encoded),used);used=0;}encoded[used++]=run&255;encoded[used++]=run>>8;encoded[used++]=color&255;encoded[used++]=color>>8;run=0;};
 for(int dy=0;dy<height;dy+=4){int h=min(4,height-dy);b.readRect(0,dy,width,h,pixels);const uint16_t *data=reinterpret_cast<const uint16_t*>(pixels);for(int i=0;i<h*width;++i){if(run&&data[i]!=color)emit();color=data[i];++run;}delay(0);}emit();if(used)web.sendContent(reinterpret_cast<const char*>(encoded),used);
}
void renderPreview(screenOutput::Sink sink){capturingScreen=true;screenOutput::sink=sink;if(displayRuntime.screenOn||provisioning)draw();else for(int row=0;row*74<lcd.height();++row){rowBuffer.fillSprite(TFT_BLACK);sink(rowBuffer,row*74);}screenOutput::sink=nullptr;capturingScreen=false;dirty=true;}
void sendRleScreen(){
 static uint32_t last=0;if(wifiResetPending){apiError(web,503,"Wi-Fi reset pending");return;}if(hwfx::active()){apiError(web,503,"Transition running");return;}if(last&&uint32_t(millis()-last)<600){apiError(web,429,"Preview rate limited");return;}last=millis();
 web.sendHeader("Cache-Control","no-store");web.sendHeader("X-Screen-Token",String(screenToken()));web.setContentLength(CONTENT_LENGTH_UNKNOWN);web.client().setNoDelay(true);web.send(200,"application/octet-stream","");const uint8_t header[]={'C','W','B','1',uint8_t(lcd.width()),uint8_t(lcd.width()>>8),uint8_t(lcd.height()),uint8_t(lcd.height()>>8)};web.sendContent(reinterpret_cast<const char*>(header),sizeof(header));renderPreview(previewRleStrip);web.sendContent("");
}
void previewStrip(lgfx::LGFX_Sprite &b,int y){
 lgfx::rgb565_t pixels[320*4];int width=lcd.width(),height=min(74,lcd.height()-y);
 for(int dy=0;dy<height;dy+=4){int h=min(4,height-dy);b.readRect(0,dy,width,h,pixels);web.client().write(reinterpret_cast<uint8_t*>(pixels),h*width*2);delay(0);}
}
void sendScreen(){
 if(wifiResetPending){apiError(web,503,"Wi-Fi reset pending");return;}
 static uint32_t last=0;if(last&&uint32_t(millis()-last)<800){apiError(web,429,"Preview is limited to one frame per second");return;}last=millis();
 uint8_t header[66]={};header[0]='B';header[1]='M';auto put=[&](int p,uint32_t value){for(int i=0;i<4;++i)header[p+i]=(value>>(i*8))&255;};
 const int bytes=lcd.width()*lcd.height()*2;
 put(2,66+bytes);put(10,66);put(14,40);put(18,lcd.width());put(22,uint32_t(-lcd.height()));header[26]=1;header[28]=16;put(30,3);put(34,bytes);put(54,0xf800);put(58,0x07e0);put(62,0x001f);
 web.sendHeader("Cache-Control","no-store");web.setContentLength(66+bytes);web.send(200,"image/bmp","");web.client().setNoDelay(true);web.client().write(header,sizeof(header));
 capturingScreen=true;screenOutput::sink=previewStrip;
 if(displayRuntime.screenOn||provisioning)draw();else for(int row=0;row*74<lcd.height();++row){rowBuffer.fillSprite(TFT_BLACK);previewStrip(rowBuffer,row*74);}
 screenOutput::sink=nullptr;capturingScreen=false;dirty=true;
}
// Reject API requests whose Host is not this device (blocks DNS-rebinding attacks).
bool trustedHost(WebServer &server) {
  String host = server.hostHeader();
  const int colon = host.indexOf(':');
  if (colon >= 0) host = host.substring(0, colon);
  host.toLowerCase();
  if (host.endsWith(".")) host.remove(host.length() - 1);
  if (host.isEmpty()) return false;
  if (WiFi.status() == WL_CONNECTED && host == WiFi.localIP().toString()) return true;
  if (provisioning && host == WiFi.softAPIP().toString()) return true;
  String name = displaySettings.hostname;
  name.toLowerCase();
  if (host == name) return true;
  for (const char *suffix : {".local", ".lan", ".home", ".home.arpa", ".localdomain"})
    if (host == name + suffix) return true;
  return false;
}
// WebServer picks a handler before it parses the headers, so the Host check runs in
// handle(); trusted requests are passed on to the next handler registered for the URI.
String lastRequestUri;
class HostGuard : public RequestHandler {
public:
  // First handler asked about every request: note its URI for LOOP_SLOW (WebServer
  // clears its own copy once the request is answered).
  bool canHandle(HTTPMethod, String uri) override { lastRequestUri = uri; return uri.startsWith("/api/"); }
  // A raw request body (the SD card upload) goes to the handler registered for its URI;
  // that handler repeats the Host check itself, since handle() below runs after the body.
  bool canRaw(String uri) override {
    for (RequestHandler *handler = next(); handler; handler = handler->next())
      if (handler->canRaw(uri)) return true;
    return false;
  }
  void raw(WebServer &server, String uri, HTTPRaw &raw) override {
    for (RequestHandler *handler = next(); handler; handler = handler->next())
      if (handler->canRaw(uri)) { handler->raw(server, uri, raw); return; }
  }
  bool handle(WebServer &server, HTTPMethod method, String uri) override {
    if (!trustedHost(server)) {
      apiError(server, 403, "Host rejected");
      return true;
    }
    const String origin = server.header("Origin");
    if (!controlOriginAllowed(origin, server.hostHeader())) {
      apiError(server, 403, "Origin rejected");
      return true;
    }
    if (origin == "https://caoshijun.github.io") {
      server.sendHeader("Access-Control-Allow-Origin", origin);
      server.sendHeader("Vary", "Origin");
      server.sendHeader("Access-Control-Allow-Methods", "GET, POST, OPTIONS");
      server.sendHeader("Access-Control-Allow-Headers", "Content-Type, X-MFA-Session");
      server.sendHeader("Access-Control-Expose-Headers", "X-Screen-Token, X-Stock-Source, Retry-After, X-Log-First, X-Log-Next, X-Log-Size, X-Log-More");
      server.sendHeader("Access-Control-Allow-Private-Network", "true");
      if (method == HTTP_OPTIONS) { server.send(204); return true; }
    }
    // Keep radio controls reachable, but do not let large settings/preview requests
    // compete with a stream once the byte-addressable heap becomes tight.
    if (radio::active() && uri != "/api/radio" && uri != "/api/radio/control" && uri != "/api/music" && uri != "/api/sound" && uri != "/api/sound/test" &&
        (heap_caps_get_free_size(MALLOC_CAP_8BIT) < 20000 ||
         heap_caps_get_largest_free_block(MALLOC_CAP_8BIT) < 13000)) {
      server.sendHeader("Retry-After", "5");
      server.send(503, "text/plain", "Device busy: radio is playing");
      return true;
    }
    for (RequestHandler *handler = next(); handler; handler = handler->next())
      if (handler->canHandle(method, uri)) return handler->handle(server, method, uri);
    return false;  // falls through to onNotFound
  }
};
// A ring just started: finish any push, wake the panel and keep it awake afterwards.
void alarmStarted(uint32_t now) {
  hwfx::cancel();
  displayRuntime.wake(now);
  displayRuntime.activity(now);
  dirty = true;
}
// Device-wide actions require an unlocked MFA management session once MFA is configured.
bool mfaAdminAllowed() {
  if (!mfa::configured() || mfa::authorized(web.header("X-MFA-Session"))) return true;
  apiError(web, 401, "Unlock MFA management first");
  return false;
}
// The tone player (LEDC) and the radio (I2S DAC) share GPIO26; the radio task hands it over.
void speakerRelease() { ledcDetachPin(alarms::SPEAKER_PIN); }
void speakerRestore() {
  ledcAttachPin(alarms::SPEAKER_PIN, alarms::SPEAKER_CHANNEL);
  ledcWrite(alarms::SPEAKER_CHANNEL, 0);
}
void sendRadio() {
  DynamicJsonDocument doc(3072);
  radio::writeJson(doc.to<JsonObject>());
  String json;
  serializeJson(doc, json);
  // Compact JSON has control bytes only inside strings, where ArduinoJson leaves all but
  // \b \f \n \r \t raw (invalid JSON): stream titles and names come from outside.
  for (unsigned i = 0; i < json.length(); ++i)
    if (uint8_t(json[i]) < 0x20) json.setCharAt(i, ' ');
  web.sendHeader("Cache-Control", "no-store");
  web.send(200, "application/json; charset=utf-8", json);
}
void sendCalendar() {
  DynamicJsonDocument doc(12288);
  JsonObject root = doc.to<JsonObject>();
  const long today = calendarScreen::today();
  calendarStore::write(root, calendarStore::settings(), today >= 0, today);
  if (today >= 0) {
    int y, m, d;
    lunar::civilFromDays(today, y, m, d);
    char date[12];
    snprintf(date, sizeof(date), "%04d-%02d-%02d", y, m, d);
    root["today"] = date;
    lunar::Date l;
    if (lunar::fromDays(today, l)) {
      JsonObject lunarToday = root.createNestedObject("lunarToday");
      lunarToday["year"] = l.year;
      lunarToday["month"] = l.month;
      lunarToday["day"] = l.day;
      lunarToday["leap"] = l.leap;
    }
  }
  root["showLunar"] = calendarScreen::lunarShown();
  String json;
  serializeJson(doc, json);
  web.sendHeader("Cache-Control", "no-store");
  web.send(200, "application/json; charset=utf-8", json);
}
void sendAlarms() {
  DynamicJsonDocument doc(6144);
  JsonObject root = doc.to<JsonObject>();
  alarms::writeSettings(root, alarms::settings());
  alarms::writeState(root.createNestedObject("state"), time(nullptr), millis(), displaySettings.selected[0]);
  root["primaryZone"] = zones[displaySettings.selected[0]].id;
  root["max"] = alarms::MAX;
  String json;
  serializeJson(doc, json);
  web.sendHeader("Cache-Control", "no-store");
  web.send(200, "application/json; charset=utf-8", json);
}
void routes() {
  web.addHandler(new HostGuard());
  const char *headers[]={"X-MFA-Session","Origin","Content-Type","Content-Length","X-File-Path","X-Overwrite","If-None-Match"};web.collectHeaders(headers,7);
  staticAssets(web);mfaRoutes(web);sdfiles::routes(web);
  const char *probes[]={"/generate_204","/gen_204","/hotspot-detect.html","/library/test/success.html","/connecttest.txt","/ncsi.txt","/redirect","/canonical.html","/success.txt","/fwlink"};
  for(auto probe:probes)web.on(probe,HTTP_GET,[]{captiveRedirect();});
  web.onNotFound([]{if(provisioning&&!web.uri().startsWith("/api/")){captiveRedirect();return;}logOut.printf("HTTP_404 method=%d uri=%s\n",int(web.method()),web.uri().c_str());apiError(web,404,"Not found; reload the settings page");});
  web.on("/api/settings", HTTP_GET, sendSettings);
  // "Use my location": look the IP address up now; the first clock and weather city follow.
  web.on("/api/locate", HTTP_POST, [] {
    if (provisioning || WiFi.status() != WL_CONNECTED) { apiError(web, 409, "Not connected"); return; }
    if (!geoLocate::start(displaySettings.language, true)) { apiError(web, 409, "Location lookup running"); return; }
    web.send(200, "application/json", "{\"started\":true}");
  });
  web.on("/api/status", HTTP_GET, [] {
    web.sendHeader("Cache-Control", "no-store");
    web.send(200, "application/json; charset=utf-8", statusJson());
  });
  web.on("/api/hardware",HTTP_GET,[]{
    StaticJsonDocument<512> doc;hardware::describe(doc.to<JsonObject>());
    String json;serializeJson(doc,json);web.sendHeader("Cache-Control","no-store");web.send(200,"application/json",json);
  });
  const auto sendSound=[] {
    const uint32_t value=soundCalibration::snapshot();
    StaticJsonDocument<128> doc;
    doc["gainPercent"]=value&65535; doc["outputLimit"]=(value>>16)&255;
    String json;serializeJson(doc,json);web.sendHeader("Cache-Control","no-store");web.send(200,"application/json",json);
  };
  web.on("/api/sound",HTTP_GET,sendSound);
  web.on("/api/sound",HTTP_POST,[sendSound]{
    DynamicJsonDocument doc(256);if(!jsonRequest(web,doc,256))return;
    int gain,limit;
    if(!integerField(doc["gainPercent"],25,300,gain)||!integerField(doc["outputLimit"],10,100,limit)||!soundCalibration::valid(gain,limit)){
      apiError(web,400,"Invalid sound calibration");return;
    }
    if(!soundCalibration::save(gain,limit)){apiError(web,500,"Save failed");return;}
    sendSound();
  });
  web.on("/api/sound/test",HTTP_POST,[]{
    DynamicJsonDocument doc(128);if(!jsonRequest(web,doc,128))return;
    const char *action=doc["action"]|"";
    if(strcmp(action,"play")&&strcmp(action,"stop")){apiError(web,400,"Invalid sound action");return;}
    if(alarms::ringing()!=alarms::NONE||radio::active()){apiError(web,409,"Stop playback or alarm before testing");return;}
    if(!strcmp(action,"play"))alarms::test(0,100);
    else alarms::player::stop();
    web.send(200,"application/json","{\"ok\":true}");
  });

  web.on("/api/weather-unit", HTTP_POST, [] {
    DynamicJsonDocument doc(256);
    if (!jsonRequest(web, doc)) return;
    if (!doc["fahrenheit"].is<bool>()) {
      apiError(web, 400, "Invalid temperature unit");
      return;
    }
    auto config = tracker::config();
    config.fahrenheit = doc["fahrenheit"].as<bool>();
    if (!tracker::save(config)) {
      apiError(web, 500, "Save failed");
      return;
    }
    dirty = true;
    web.send(200, "application/json; charset=utf-8", tracker::statusJson());
  });
  web.on("/api/fonts", HTTP_POST, [] {
    DynamicJsonDocument doc(256);
    if (!jsonRequest(web, doc)) return;
    const char *section = doc["section"] | "";
    DisplaySettings next = displaySettings;
    bool *regular = !strcmp(section, "clock") ? &next.clockRegular :
                    !strcmp(section, "weather") ? &next.weatherRegular :
                    !strcmp(section, "bitcoin") ? &next.bitcoinRegular : nullptr;
    if (!regular || !doc["regular"].is<bool>()) {
      apiError(web, 400, "Invalid font selection");
      return;
    }
    *regular = doc["regular"].as<bool>();
    if (!persistDisplaySettings(next)) {
      apiError(web, 500, "Save failed");
      return;
    }
    displaySettings = next;
    dirty = true;
    sendSettings();
  });
  web.on("/api/modules",HTTP_POST,[]{
    DynamicJsonDocument doc(256);if(!jsonRequest(web,doc))return;int mask;
    if(!integerField(doc["enabledModules"],1,modules::MENU_ITEMS,mask)||(mask&~int(modules::MENU_ITEMS))||!(mask&modules::ALL)){apiError(web,400,"Enable at least one module");return;}
    if(!menuFits(displaySettings.enabledModules,mask)){apiError(web,400,"Menu full: at most 11 items");return;}
    DisplaySettings next=displaySettings;next.enabledModules=mask;
    if(!persistDisplaySettings(next)){apiError(web,500,"Save failed");return;}
    if(!modules::enabled(mask,5)){mfa::lock();clearMfaPin();}
    displaySettings=next;navigation.configure(mask);tracker::setModules(displaySettings.singleScreen ? modules::ALL : mask);
    carouselRuntime.restart(millis());resetClockAnimations();dirty=true;sendSettings();
  });
  web.on("/api/screen.bmp",HTTP_GET,sendScreen);
  web.on("/api/screen.bin",HTTP_GET,sendRleScreen);
  web.on("/api/touch",HTTP_POST,[]{
    DynamicJsonDocument doc(256);if(!jsonRequest(web,doc))return;int x,y;
    if(!integerField(doc["x"],0,lcd.width()-1,x)||!integerField(doc["y"],0,lcd.height()-1,y)){apiError(web,400,"Invalid screen position");return;}
    if(doc.containsKey("expectedToken")&&(!doc["expectedToken"].is<uint32_t>()||doc["expectedToken"].as<uint32_t>()!=screenToken())){apiError(web,409,"Screen changed; refresh preview");return;}
    if(doc["hold"]|false){longPress();sendSettings();return;}  // web preview: press and hold
    // Optional end point: a drag on the web preview is a swipe.
    int toX=x,toY=y;
    if(doc.containsKey("toX")&&(!integerField(doc["toX"],0,lcd.width()-1,toX)||!integerField(doc["toY"],0,lcd.height()-1,toY))){apiError(web,400,"Invalid screen position");return;}
    touchRelease(x,y,toX,toY,true);sendSettings();
  });
  web.on("/api/zones", HTTP_GET, [] {
    // ~28 KB in all: sent in ~1.4 KB chunks, not built as one 28 KB string first.
    web.sendHeader("Cache-Control", "no-store");
    web.setContentLength(CONTENT_LENGTH_UNKNOWN);
    web.send(200, "application/json", "");
    String out;
    out.reserve(1600);
    out = "{\"offsets\":{";
    time_t now = time(nullptr);
    for (int i = 0; i < zoneCount; i++) {
      if (i)
        out += ',';
      const auto &state = zoneState(now, i);
      out += '"';
      out += zones[i].id;
      out += "\":[";
      out += state.offset;
      out += ",\"";
      out += state.abbreviation;
      out += "\"]";
      if (out.length() >= 1400) {
        web.sendContent(out);
        out = "";
      }
    }
    out += "}}";
    web.sendContent(out);
    web.sendContent("");
  });
  // Name lookup for the stock form: the provider's raw answer is passed through (Tencent's
  // is GBK, decoded by the browser). One request per second.
  web.on("/api/stock/lookup", HTTP_GET, [] {
    static uint32_t last = 0;
    if (last && uint32_t(millis() - last) < 1000) { apiError(web, 429, "Lookup rate limited"); return; }
    last = millis();
    const int market = stocks::index(web.arg("market").c_str());
    String code = web.arg("code");
    code.trim();
    code.toUpperCase();
    String body, error;
    if (!tracker::lookup(market, code.c_str(), body, error)) { apiError(web, 502, error); return; }
    web.sendHeader("Cache-Control", "no-store");
    web.sendHeader("X-Stock-Source", market >= 0 && stocks::markets[market].source == stocks::YAHOO ? "yahoo" : "tencent");
    web.send(200, "application/octet-stream", body);
  });
  web.on("/api/data", HTTP_GET, [] {
    web.sendHeader("Cache-Control", "no-store");
    web.send(200, "application/json; charset=utf-8", tracker::statusJson());
  });
  web.on("/api/config/export", HTTP_GET, [] {
    const String json=backup::exportConfig(displaySettings);
    if (json.isEmpty()) {apiError(web,500,"Export failed");return;}
    web.sendHeader("Content-Disposition","attachment; filename=oriel-config.json");
    web.send(200,"application/json",json);
  });
  web.on("/api/config/import", HTTP_POST, [] {
    DynamicJsonDocument doc(backup::maxBytes);
    if (!jsonRequest(web,doc) || !mfaAdminAllowed()) return;
    if (!backup::valid(doc.as<JsonObjectConst>())) {
      apiError(web,400,"Invalid Oriel configuration");
      return;
    }
    String raw;
    serializeJson(doc,raw);
    if (!backup::stagePending(raw)) {
      apiError(web,500,"Configuration could not be staged");
      return;
    }
    web.send(200,"application/json","{\"rebooting\":true}");
    delay(250);
    ESP.restart();
  });
  web.on("/api/footer", HTTP_POST, [] {
    DynamicJsonDocument doc(2048);
    if (!jsonRequest(web,doc)) return;
    DisplaySettings next=displaySettings;
    if (!footerConfig::read(doc.as<JsonObjectConst>(),next.footer)) {
      apiError(web,400,"Invalid footer layout");
      return;
    }
    if (!persistDisplaySettings(next)) {
      apiError(web,500,"Save failed");
      return;
    }
    displaySettings=next;
    dirty=true;
    sendSettings();
  });
  web.on("/api/theme", HTTP_POST, [] {
    DynamicJsonDocument doc(1024);
    if (!jsonRequest(web, doc)) return;
    DisplaySettings next=displaySettings;
    if (!themes::read(doc.as<JsonObjectConst>(),next.theme)) {
      apiError(web,400,"Invalid theme settings");
      return;
    }
    if (!persistDisplaySettings(next)) {
      apiError(web,500,"Save failed");
      return;
    }
    displaySettings=next;
    dirty=true;
    sendSettings();
  });
  web.on("/api/single-screen", HTTP_POST, [] {
    DynamicJsonDocument doc(1024);
    if (!jsonRequest(web, doc)) return;
    // {"enabled":true} and / or {"cells":[{"kind":"clock","index":0},...]} (four cells).
    if (!doc["enabled"].isNull() && !doc["enabled"].is<bool>()) {
      apiError(web, 400, "Invalid single screen setting");
      return;
    }
    DisplaySettings next = displaySettings;
    if (doc.containsKey("cells") && !singleView::read(doc["cells"], next.single)) {
      apiError(web, 400, "Invalid single screen setting");
      return;
    }
    next.singleScreen = doc["enabled"] | next.singleScreen;
    if (next.singleScreen) next.carousel.enabled = false;
    if (!persistDisplaySettings(next)) {
      apiError(web, 500, "Save failed");
      return;
    }
    displaySettings = next;
    singleDetail = false;
    tracker::setModules(next.singleScreen ? modules::ALL : next.enabledModules);
    carouselRuntime.restart(millis());
    mfa::lock();
    clearMfaPin();
    resetClockAnimations();
    dirty = true;
    sendSettings();
  });
  // Big digits of the alarm module (display_settings.h AlarmDigits).
  web.on("/api/alarm-digits", HTTP_POST, [] {
    DynamicJsonDocument doc(768);
    if (!jsonRequest(web, doc)) return;
    DisplaySettings next = displaySettings;
    if (!readAlarmDigits(doc.as<JsonVariantConst>(), next.alarmDigits)) {
      apiError(web, 400, "Invalid alarm digit settings");
      return;
    }
    if (!persistDisplaySettings(next)) {
      apiError(web, 500, "Save failed");
      return;
    }
    displaySettings = next;
    dirty = true;
    sendSettings();
  });
  web.on("/api/carousel", HTTP_POST, [] {
    DynamicJsonDocument doc(4096);
    if (!jsonRequest(web,doc)) return;
    auto next = displaySettings;
    if (!readCarousel(doc.as<JsonVariantConst>(),next.carousel)) {
      apiError(web,400,"Invalid carousel settings");
      return;
    }
    if (next.carousel.enabled) next.singleScreen = false;
    if (!persistDisplaySettings(next)) {
      apiError(web,500,"Save failed");
      return;
    }
    displaySettings = next;
    tracker::setModules(next.singleScreen ? modules::ALL : next.enabledModules);
    carouselRuntime.restart(millis());
    clockAt = stockAt = weatherAt = btcAt = millis();
    dirty = true;
    sendSettings();
  });
  web.on("/api/system", HTTP_POST, [] {
    DynamicJsonDocument doc(512);
    if (!jsonRequest(web, doc))
      return;
    const char *language = doc["language"] | "";
    if (i18n::index(language) < 0) {
      apiError(web, 400, "Invalid language");
      return;
    }
    DisplaySettings next = displaySettings;
    strlcpy(next.language, language, sizeof(next.language));
    if (!persistDisplaySettings(next)) {
      apiError(web, 500, "Save failed");
      return;
    }
    displaySettings = next;
    dirty = true;
    sendSettings();
  });
  web.on("/api/display",HTTP_POST,[]{
    DynamicJsonDocument doc(2048);if(!jsonRequest(web,doc))return;
    DisplaySettings next=displaySettings;
    if(!parseDisplayRequest(doc.as<JsonObject>(),next.system)){apiError(web,400,"Invalid display settings");return;}
    if(!persistDisplaySettings(next)){apiError(web,500,"Save failed");return;}
    displaySettings=next;displayRuntime.saved();dirty=true;sendSettings();
  });
  web.on("/api/display/preview",HTTP_POST,[]{
    DynamicJsonDocument doc(256);if(!jsonRequest(web,doc))return;int brightness;
    if(!integerField(doc["brightness"],1,100,brightness)){apiError(web,400,"Invalid brightness");return;}
    displayRuntime.preview(brightness,millis());dirty=true;sendSettings();
  });
  web.on("/api/display/wake",HTTP_POST,[]{
    displayRuntime.wake(millis());dirty=true;sendSettings();
  });
  web.on("/api/rotation", HTTP_POST, [] {
    DynamicJsonDocument doc(256);
    if (!jsonRequest(web, doc))
      return;
    int angle;
    if (doc["rotated"].is<bool>() && !doc.containsKey("angle")) {
      angle = doc["rotated"].as<bool>() ? 180 : 0;
    } else if (!integerField(doc["angle"],0,270,angle) || angle % 90) {
      apiError(web, 400, "Invalid rotation");
      return;
    }
    if (!rotateDisplay(angle)) {
      apiError(web, 500, "Save failed");
      return;
    }
    sendSettings();
  });
  web.on("/api/clock", HTTP_POST, [] {
    DynamicJsonDocument doc(6144);
    if (!jsonRequest(web, doc))
      return;
    JsonArray a = doc["zones"].as<JsonArray>();
    int seconds;
    if (a.size() < 1 || a.size() > MAX_CLOCK_ZONES ||
        !integerField(doc["clockSeconds"], 3, 120, seconds)) {
      apiError(web, 400, "Invalid clock settings");
      return;
    }
    DisplaySettings next = displaySettings;
    next.count = 0;
    next.clockSeconds = seconds;
    if (doc.containsKey("clockShowSeconds")) {
      if (!doc["clockShowSeconds"].is<bool>()) {
        apiError(web, 400, "Invalid clock seconds visibility");
        return;
      }
      next.clockShowSeconds = doc["clockShowSeconds"].as<bool>();
    }
    if (doc.containsKey("clocksPerPage")) {
      int landscape, portraitCount;
      if (!doc["clocksPerPage"].is<JsonObject>() ||
          !integerField(doc["clocksPerPage"]["landscape"], 0, 4, landscape) ||
          !integerField(doc["clocksPerPage"]["portrait"], 0, 6, portraitCount)) {
        apiError(web, 400, "Invalid clocks per page");
        return;
      }
      next.clocksLandscape = landscape;
      next.clocksPortrait = portraitCount;
    }
    if (doc.containsKey("clock12")) {
      if (!doc["clock12"].is<bool>()) { apiError(web, 400, "Invalid clock hour format"); return; }
      next.clock12 = doc["clock12"].as<bool>();
    }
    if (doc.containsKey("ntpMinutes")) {
      int minutes;
      if (!integerField(doc["ntpMinutes"], 15, 1440, minutes)) { apiError(web, 400, "Invalid NTP interval"); return; }
      next.ntpMinutes = minutes;
    }
    for (JsonVariant value : a) {
      if (!value.is<const char *>()) {
        apiError(web, 400, "Invalid zone ID");
        return;
      }
      int index = zoneIndex(value.as<const char *>());
      if (index < 0) {
        apiError(web, 400, "Unknown zone ID");
        return;
      }
      for (int j = 0; j < next.count; j++)
        if (next.selected[j] == index) {
          apiError(web, 400, "Duplicate zone");
          return;
        }
      int position=next.count++;
      next.selected[position]=index;
      next.colors[position]=clockfx::defaultColor(position);
      for(int j=0;j<displaySettings.count;++j)
        if(displaySettings.selected[j]==index){
          next.colors[position]=displaySettings.colors[j];
        }
    }
    if(doc.containsKey("styles")){
      JsonArray styles=doc["styles"].as<JsonArray>();
      if(styles.isNull() || styles.size()!=next.count){apiError(web,400,"Invalid clock styles");return;}
      bool seen[MAX_CLOCK_ZONES]={};
      for(JsonObject style:styles){
        int index=zoneIndex(style["id"]|""),position=-1;
        for(int i=0;i<next.count;++i)if(next.selected[i]==index)position=i;
        uint32_t color;
        if(position<0 || seen[position] ||
           !clockfx::parseColor(style["color"]|"",color)){
          apiError(web,400,"Invalid clock style");return;
        }
        seen[position]=true;next.colors[position]=color;
      }
      for(int i=0;i<next.count;++i)if(!seen[i]){apiError(web,400,"Missing clock style");return;}
    }
    if(doc.containsKey("animation")){
      JsonObject animation=doc["animation"];
      JsonArray effects=animation["effects"].as<JsonArray>(),durations=animation["durations"].as<JsonArray>();
      int separator=clockfx::separatorIndex(animation["separator"]|"");
      if(effects.size()!=3||durations.size()!=3||separator<0){apiError(web,400,"Invalid clock animation");return;}
      for(int i=0;i<3;++i){
        int effect=clockfx::index(effects[i].as<const char*>()),duration;
        if(effect<0||!integerField(durations[i],100,2000,duration)){apiError(web,400,"Invalid clock animation");return;}
        next.animation.effects[i]=effect;next.animation.durations[i]=duration;
      }
      next.animation.separator=separator;
    }
    if (!persistDisplaySettings(next)) {
      apiError(web, 500, "Save failed");
      return;
    }
    const bool ntpChanged = next.ntpMinutes != displaySettings.ntpMinutes;
    displaySettings = next;
    if (ntpChanged && !provisioning) applyNtpInterval(true);
    clockGroup = 0;
    resetClockAnimations();
    clockAt = millis();
    dirty = true;
    sendSettings();
  });
  web.on("/api/tracker", HTTP_POST, [] {
    DynamicJsonDocument doc(6144);
    if (!jsonRequest(web, doc))
      return;
    tracker::Config config = tracker::config();
    DisplaySettings next = displaySettings;
    const char *section = doc["section"] | "";
    const tracker::MarketNames *stockNames = nullptr;  // set when the stock form sends names
    std::unique_ptr<tracker::MarketNames[]> heldNames;  // 1.5 KB, only during this request
    int interval;
    if (!strcmp(section, "weather")) {
      JsonArray cities = doc["cities"].as<JsonArray>();
      int flip;
      if (cities.isNull() || cities.size() < 1 ||
          cities.size() > tracker::MAX_CITIES || !doc["fahrenheit"].is<bool>() ||
          !integerField(doc["weatherMinutes"], 5, 180, interval) ||
          !integerField(doc["weatherPageSeconds"], 3, 120, flip)) {
        apiError(web, 400, "Invalid weather settings");
        return;
      }
      config.cityCount = 0;
      for (JsonVariant value : cities) {
        const char *city = value["city"] | "";
        if (!*city || strlen(city) >= sizeof(config.cities[0].city) ||
            !value["latitude"].is<double>() || !value["longitude"].is<double>()) {
          apiError(web, 400, "Invalid weather location");
          return;
        }
        auto &location = config.cities[config.cityCount++];
        strlcpy(location.city, city, sizeof(location.city));
        location.latitude = value["latitude"];
        location.longitude = value["longitude"];
      }
      config.fahrenheit = doc["fahrenheit"];
      config.weatherMinutes = interval;
      next.weatherSeconds = flip;
    } else if (!strcmp(section, "bitcoin")) {
      int flip;
      JsonArray currencies=doc["currencies"].as<JsonArray>();
      if (!integerField(doc["btcSeconds"], 30, 3600, interval) ||
          !integerField(doc["btcPageSeconds"],3,120,flip) ||
          currencies.isNull() || currencies.size()<1 || currencies.size()>tracker::MAX_BTC_PAGES) {
        apiError(web, 400, "Invalid BTC interval");
        return;
      }
      config.btcSeconds = interval;next.btcSeconds=flip;
      config.currencyCount=0;
      for(JsonVariant value:currencies){
        int currency=market::currencyIndex(value.as<const char*>());
        if(currency<0){apiError(web,400,"Unknown currency");return;}
        config.currencies[config.currencyCount++]=currency;
      }
    } else if (!strcmp(section, "stocks")) {
      // {"markets":[{"id":"us","enabled":true,"symbols":["TSLA"]},...]}; markets left out keep
      // their settings. The older {"symbols":[...]} form edits the US list.
      int flip;
      JsonArray markets = doc["markets"].as<JsonArray>();
      JsonArray legacy = doc["symbols"].as<JsonArray>();
      if ((markets.isNull() && legacy.isNull()) ||
          !integerField(doc["stockSeconds"], 60, 3600, interval) ||
          !integerField(doc["stockPageSeconds"], 3, 120, flip)) {
        apiError(web, 400, "Invalid stock settings");
        return;
      }
      config.stockSeconds = interval;
      next.stockSeconds = flip;
      auto readSymbols = [&](JsonArray list, tracker::MarketConfig &market) {
        if (list.size() > tracker::MAX_STOCKS) return false;
        market.count = 0;
        memset(market.symbols, 0, sizeof(market.symbols));
        for (JsonVariant value : list) {
          if (!value.is<const char *>() || strlen(value.as<const char *>()) >= sizeof(market.symbols[0]))
            return false;
          String symbol = value.as<String>();
          symbol.trim();
          symbol.toUpperCase();
          strlcpy(market.symbols[market.count++], symbol.c_str(), sizeof(market.symbols[0]));
        }
        return true;
      };
      if (!markets.isNull()) {
        // Optional "names" run parallel to "symbols"; a missing name keeps the saved one.
        heldNames.reset(new (std::nothrow) tracker::MarketNames[stocks::MARKET_COUNT]);
        if (!heldNames) { apiError(web, 503, "Insufficient memory"); return; }
        tracker::MarketNames *names = heldNames.get();
        tracker::allNames(names);
        const tracker::Config before = config;
        for (JsonObject entry : markets) {
          const int m = stocks::index(entry["id"] | "");
          if (m < 0 || !entry["enabled"].is<bool>() ||
              !readSymbols(entry["symbols"].as<JsonArray>(), config.markets[m])) {
            apiError(web, 400, "Invalid stock market");
            return;
          }
          config.markets[m].enabled = entry["enabled"].as<bool>();
          JsonArray labels = entry["names"].as<JsonArray>();
          tracker::MarketNames next;
          for (int i = 0; i < config.markets[m].count; ++i) {
            if (i < int(labels.size()) && labels[i].is<const char *>()) {
              String name = labels[i].as<String>();
              name.trim();
              tracker::copyName(next.names[i], name.c_str());
              continue;
            }
            for (int j = 0; j < before.markets[m].count; ++j)
              if (!strcmp(config.markets[m].symbols[i], before.markets[m].symbols[j]))
                memcpy(next.names[i], names[m].names[j], tracker::NAME_BYTES);
          }
          names[m] = next;
        }
        stockNames = names;
      } else if (!readSymbols(legacy, config.markets[0])) {
        apiError(web, 400, "Invalid symbol");
        return;
      }
    } else {
      apiError(web, 400, "Invalid section");
      return;
    }
    String error;
    if (!tracker::validate(config, error)) {
      apiError(web, 400, error);
      return;
    }
    if (!persistDisplaySettings(next)) {
      apiError(web, 500, "Save failed");
      return;
    }
    if (!tracker::save(config, stockNames)) {
      persistDisplaySettings(displaySettings);
      apiError(web, 500, "Save failed");
      return;
    }
    displaySettings = next;
    if (!strcmp(section, "weather")) weatherGroup = 0;
    if (!strcmp(section, "stocks")) stockGroup = 0;
    if(!strcmp(section,"bitcoin"))btcGroup=0;
    stockAt = weatherAt = btcAt = millis();
    dirty = true;
    web.send(200, "application/json; charset=utf-8", tracker::statusJson());
  });
  // ---- Calendar ----------------------------------------------------------------------
  web.on("/api/calendar", HTTP_GET, sendCalendar);
  web.on("/api/calendar", HTTP_POST, [] {
    DynamicJsonDocument doc(12288);
    if (!jsonRequest(web, doc)) return;
    calendarEvents::Settings next;
    String error;
    if (!calendarStore::parse(doc.as<JsonObjectConst>(), next, error)) { apiError(web, 400, error); return; }
    if (!calendarStore::save(next)) { apiError(web, 500, "Save failed"); return; }
    dirty = true;
    sendCalendar();
  });
  // Subscribed calendars (iCalendar / webcal).
  web.on("/api/calendar/feeds", HTTP_GET, [] {
    web.sendHeader("Cache-Control", "no-store");
    web.send(200, "application/json; charset=utf-8", tracker::feedsJson());
  });
  web.on("/api/calendar/feeds", HTTP_POST, [] {
    DynamicJsonDocument doc(4096);
    if (!jsonRequest(web, doc)) return;
    tracker::FeedConfig next;
    String error;
    if (!tracker::parseFeeds(doc.as<JsonObjectConst>(), next, error)) { apiError(web, 400, error); return; }
    if (!tracker::saveFeeds(next)) { apiError(web, 500, "Save failed"); return; }
    dirty = true;
    web.sendHeader("Cache-Control", "no-store");
    web.send(200, "application/json; charset=utf-8", tracker::feedsJson());
  });
  web.on("/api/calendar/feeds/refresh", HTTP_POST, [] {
    tracker::refreshFeeds();
    web.sendHeader("Cache-Control", "no-store");
    web.send(200, "application/json; charset=utf-8", tracker::feedsJson());
  });
  // ---- Air quality -------------------------------------------------------------------
  web.on("/api/air", HTTP_GET, [] {
    web.sendHeader("Cache-Control", "no-store");
    web.send(200, "application/json; charset=utf-8", tracker::airJson(!strcmp(displaySettings.language, "zh")));
  });
  web.on("/api/air", HTTP_POST, [] {
    DynamicJsonDocument doc(256);
    if (!jsonRequest(web, doc)) return;
    tracker::AirSettings next;
    int alert = -1, standard = calendarStore::keyIndex(doc["standard"] | "", airQuality::standardKeys, 4);
    if (standard < 0 || !integerField(doc["alert"], 0, 5, alert)) { apiError(web, 400, "Invalid air settings"); return; }
    next.standard = standard;
    next.alert = alert;
    if (!tracker::saveAirSettings(next)) { apiError(web, 500, "Save failed"); return; }
    dirty = true;
    web.sendHeader("Cache-Control", "no-store");
    web.send(200, "application/json; charset=utf-8", tracker::airJson(!strcmp(displaySettings.language, "zh")));
  });
  // ---- Alarms, timer ------------------------------------------------------------
  web.on("/api/alarms", HTTP_GET, sendAlarms);
  web.on("/api/alarms", HTTP_POST, [] {
    DynamicJsonDocument doc(8192);  // 8 alarms, each with a label and an SD card path
    if (!jsonRequest(web, doc, 6144)) return;
    alarms::Settings next;
    String error;
    if (!alarms::parse(doc.as<JsonObjectConst>(), next, error)) { apiError(web, 400, error); return; }
    if (!alarms::save(next)) { apiError(web, 500, "Save failed"); return; }
    dirty = true;
    sendAlarms();
  });
  // {"action":"snooze"|"dismiss"|"test"|"stopTest"|"ring", "tone":n, "volume":n, "index":n}
  web.on("/api/alarms/action", HTTP_POST, [] {
    DynamicJsonDocument doc(256);
    if (!jsonRequest(web, doc)) return;
    const char *action = doc["action"] | "";
    const uint32_t now = millis();
    if (!strcmp(action, "snooze")) alarms::secondary(time(nullptr), now);
    else if (!strcmp(action, "dismiss")) alarms::dismiss();
    else if (!strcmp(action, "stopTest")) { if (!alarms::ringing()) alarms::player::stop(); }
    else if (!strcmp(action, "test")) {
      int tone, volume;
      if (!integerField(doc["tone"], 0, alarms::TONES - 1, tone) || !integerField(doc["volume"], 0, 100, volume)) {
        apiError(web, 400, "Invalid alarm tone"); return;
      }
      alarms::test(tone, volume);
    } else if (!strcmp(action, "ring")) {
      int index;
      if (!integerField(doc["index"], 0, alarms::settings().count - 1, index)) { apiError(web, 400, "Invalid alarm"); return; }
      alarms::ringNow(index, now);
      alarmStarted(now);
    } else { apiError(web, 400, "Invalid alarm action"); return; }
    displayRuntime.activity(now);
    dirty = true;
    sendAlarms();
  });
  // {"action":"countdown","seconds":n} | pomodoro | pause | resume | reset | {"action":"add","minutes":n}
  web.on("/api/timer", HTTP_POST, [] {
    DynamicJsonDocument doc(256);
    if (!jsonRequest(web, doc)) return;
    const char *action = doc["action"] | "";
    const uint32_t now = millis();
    int value;
    if (!strcmp(action, "countdown")) {
      if (!integerField(doc["seconds"], 1, 359999, value)) { apiError(web, 400, "Invalid timer"); return; }
      alarms::startCountdown(value, now);
    } else if (!strcmp(action, "add")) {
      if (!integerField(doc["minutes"], 1, 600, value)) { apiError(web, 400, "Invalid timer"); return; }
      alarms::addMinutes(value, now);
    } else if (!strcmp(action, "pomodoro")) alarms::startFocus(now);
    else if (!strcmp(action, "pause")) alarms::pauseTimer(now);
    else if (!strcmp(action, "resume")) alarms::resumeTimer(now);
    else if (!strcmp(action, "reset")) alarms::resetTimer();
    else { apiError(web, 400, "Invalid timer"); return; }
    dirty = true;
    sendAlarms();
  });
  // ---- Web radio ------------------------------------------------------------------
  web.on("/api/radio", HTTP_GET, sendRadio);
  // One list as tab-separated lines: category, id, flags, codec, name, url. cat=0 is the
  // favourites. Streamed in chunks: a full category is about 15 KB.
  web.on("/api/radio/list", HTTP_GET, [] {
    const int list = web.hasArg("cat") ? web.arg("cat").toInt() : -1;
    radio::Category info;
    if (list < 0 || list > 255 || (list != radio::FAVORITES && !radio::store::categoryInfo(list, info))) {
      apiError(web, 404, "Category not found");
      return;
    }
    web.sendHeader("Cache-Control", "no-store");
    web.setContentLength(CONTENT_LENGTH_UNKNOWN);
    web.send(200, "text/tab-separated-values; charset=utf-8", "");
    String chunk;
    chunk.reserve(1600);
    radio::store::each(uint8_t(list), [](const radio::Station &st, int, void *context) {
      String &chunk = *static_cast<String *>(context);
      char head[24];
      snprintf(head, sizeof(head), "%u\t%u\t%u\t%u\t", st.category, st.id, st.flags, st.codec);
      chunk += head;
      chunk += st.name;
      chunk += '\t';
      chunk += st.url;
      chunk += '\n';
      if (chunk.length() >= 1200) {
        web.sendContent(chunk);
        chunk = "";
      }
      return true;
    }, &chunk);
    if (chunk.length()) web.sendContent(chunk);
    web.sendContent("");
  });
  // {"action":"add","name"} | {"action":"rename","id","name"} | {"action":"delete","id"} |
  // {"action":"move","id","to"}
  web.on("/api/radio/category", HTTP_POST, [] {
    DynamicJsonDocument doc(512);
    if (!jsonRequest(web, doc)) return;
    const char *action = doc["action"] | "";
    const int id = doc["id"] | -1;
    String error;
    bool ok = false;
    uint8_t created = 0;
    if (!strcmp(action, "add")) ok = radio::store::addCategory(doc["name"] | "", created, error);
    else if (id < 1 || id > 255) error = "Category not found";
    else if (!strcmp(action, "rename")) ok = radio::store::renameCategory(id, doc["name"] | "", error);
    else if (!strcmp(action, "delete")) ok = radio::store::deleteCategory(id, error);
    else if (!strcmp(action, "move")) ok = radio::store::moveCategory(id, doc["to"] | 0, error);
    else error = "Invalid radio action";
    if (!ok) {
      apiError(web, 400, error);
      return;
    }
    radio::listChanged();
    dirty = true;
    if (created) web.sendHeader("X-Category", String(created));
    sendRadio();
  });
  // {"action":"save","cat","id"(0 = new),"to"(category, default cat),"name","url","codec"} |
  // {"action":"delete","cat","id"} | {"action":"move","cat","id","to"(position)} |
  // {"action":"favorite","cat","id","on"}
  web.on("/api/radio/station", HTTP_POST, [] {
    DynamicJsonDocument doc(1024);
    if (!jsonRequest(web, doc)) return;
    const char *action = doc["action"] | "";
    const int cat = doc["cat"] | -1, id = doc["id"] | 0;
    String error;
    bool ok = false;
    if (cat < 1 || cat > 255 || id < 0 || id > 65535) error = "Station not found";
    else if (!strcmp(action, "save")) {
      radio::Station st{};
      if (id) {
        if (!radio::store::find(cat, id, st)) {
          apiError(web, 400, "Station not found");
          return;
        }
      } else st.category = cat;
      strlcpy(st.name, doc["name"] | "", sizeof(st.name));
      const char *url = doc["url"] | "";
      if (strlen(url) >= sizeof(st.url)) {
        apiError(web, 400, "URL too long");
        return;
      }
      strlcpy(st.url, url, sizeof(st.url));
      const int codec = doc["codec"] | int(st.codec);
      st.codec = codec >= 0 && codec <= 2 ? codec : 0;
      if (doc.containsKey("fav")) st.flags = (st.flags & ~radio::store::FAVORITE) | (doc["fav"] ? radio::store::FAVORITE : 0);
      const int to = doc["to"] | cat;
      ok = radio::store::saveStation(st, uint8_t(to), error);
      if (ok) web.sendHeader("X-Station", String(st.category) + "," + String(st.id));
    } else if (!strcmp(action, "delete")) ok = radio::store::deleteStation(cat, id, error);
    else if (!strcmp(action, "move")) ok = radio::store::moveStation(cat, id, doc["to"] | 0, error);
    else if (!strcmp(action, "favorite")) ok = radio::store::setFavorite(cat, id, doc["on"] | false, error);
    else error = "Invalid radio action";
    if (!ok) {
      apiError(web, 400, error);
      return;
    }
    radio::listChanged();
    dirty = true;
    sendRadio();
  });
  // Replace a category's stations, in parts so no request is large:
  // {"cat","part":"begin"} {"part":"add","stations":[[name,url,fav?,codec?],...]} {"part":"commit"}.
  web.on("/api/radio/import", HTTP_POST, [] {
    DynamicJsonDocument doc(3072);  // the page sends about 2 KB per part
    if (!jsonRequest(web, doc, 2600)) return;
    const char *part = doc["part"] | "";
    String error;
    bool ok = false;
    if (!strcmp(part, "begin")) {
      const int cat = doc["cat"] | -1;
      ok = cat >= 1 && cat <= 255 ? radio::store::importBegin(cat, error) : (error = "Category not found", false);
    } else if (!strcmp(part, "add")) {
      ok = true;
      for (JsonArrayConst item : doc["stations"].as<JsonArrayConst>()) {
        radio::Station st{};
        const char *url = item[1] | "";
        if (strlen(url) >= sizeof(st.url)) {
          error = "URL too long";
          ok = false;
          break;
        }
        strlcpy(st.name, item[0] | "", sizeof(st.name));
        strlcpy(st.url, url, sizeof(st.url));
        st.flags = (item[2] | false) ? radio::store::FAVORITE : 0;
        const int codec = item[3] | 0;
        st.codec = codec >= 0 && codec <= 2 ? codec : 0;
        if (!radio::store::importAdd(st, error)) {
          ok = false;
          break;
        }
      }
      if (!ok) radio::store::importAbort();
    } else if (!strcmp(part, "commit")) {
      ok = radio::store::importCommit(error);
      if (ok) radio::listChanged();
    } else if (!strcmp(part, "abort")) {
      radio::store::importAbort();
      ok = true;
    } else error = "Invalid radio action";
    if (!ok) {
      apiError(web, 400, error);
      return;
    }
    dirty = true;
    sendRadio();
  });
  // The stream a station's playlist points to, for playing it in the browser:
  // {"url","hls"}. GET ?cat=&id=.
  web.on("/api/radio/stream", HTTP_GET, [] {
    radio::Station st;
    const int cat = web.arg("cat").toInt(), id = web.arg("id").toInt();
    if (cat < 1 || cat > 255 || id < 1 || id > 65535 || !radio::store::find(cat, id, st)) {
      apiError(web, 404, "Station not found");
      return;
    }
    String stream, error;
    bool hls = false;
    if (!radio::streamFor(st.url, stream, hls, error)) {
      apiError(web, 502, "Playlist unavailable: " + error);
      return;
    }
    DynamicJsonDocument doc(768);
    doc["url"] = stream;
    doc["hls"] = hls;
    String json;
    serializeJson(doc, json);
    web.sendHeader("Cache-Control", "no-store");
    web.send(200, "application/json; charset=utf-8", json);
  });
  // Relays one http:// file (an HLS playlist or segment) for the browser: most stream servers
  // send no CORS headers, so the page cannot fetch them itself. Only while the device is not
  // playing (memory); the screen pauses while a file passes through.
  web.on("/api/radio/proxy", HTTP_GET, [] {
    const String url = web.arg("url");
    if (!url.startsWith("http://") || url.length() > 1024) {
      apiError(web, 400, "Invalid stream URL");
      return;
    }
    if (radio::active()) {
      apiError(web, 409, "Device busy");
      return;
    }
    WiFiClient client;
    HTTPClient http;
    http.setTimeout(8000);
    http.setFollowRedirects(HTTPC_FORCE_FOLLOW_REDIRECTS);
    const char *keep[] = {"Content-Type"};
    http.collectHeaders(keep, 1);
    if (!http.begin(client, url)) {
      apiError(web, 502, "Invalid stream URL");
      return;
    }
    const int code = http.GET();
    if (code != HTTP_CODE_OK) {
      http.end();
      apiError(web, 502, "Upstream HTTP " + String(code));
      return;
    }
    int remaining = http.getSize();
    String type = http.header("Content-Type");
    if (type.isEmpty()) type = "application/octet-stream";
    web.sendHeader("Cache-Control", "no-store");
    web.setContentLength(remaining >= 0 ? size_t(remaining) : CONTENT_LENGTH_UNKNOWN);
    web.send(200, type.c_str(), "");
    WiFiClient *stream = http.getStreamPtr();
    uint8_t buffer[1436];
    uint32_t lastData = millis();
    while (remaining != 0 && (http.connected() || stream->available()) && web.client().connected()) {
      const size_t ready = stream->available();
      if (!ready) {
        if (millis() - lastData > 8000) break;
        delay(2);
        continue;
      }
      size_t want = min(ready, sizeof(buffer));
      if (remaining > 0) want = min(want, size_t(remaining));
      const int got = stream->read(buffer, want);
      if (got <= 0) continue;
      web.sendContent(reinterpret_cast<const char *>(buffer), got);
      if (remaining > 0) remaining -= got;
      lastData = millis();
    }
    if (http.getSize() < 0) web.sendContent("");  // last chunk
    http.end();
  });
  // {"action":"play","cat","id","context"?} | stop | toggle | next | prev |
  // {"action":"volume","value"}
  web.on("/api/radio/control", HTTP_POST, [] {
    DynamicJsonDocument doc(256);
    if (!jsonRequest(web, doc)) return;
    const char *action = doc["action"] | "";
    int value;
    // Playing is tied to the radio page: starting from the web brings the device there.
    const bool starts = !strcmp(action, "play") || !strcmp(action, "next") || !strcmp(action, "prev") ||
                        (!strcmp(action, "toggle") && !radio::active());
    if (starts) {
      if (!modules::enabled(displaySettings.enabledModules, modules::RADIO_PAGE)) {
        apiError(web, 409, "Radio module disabled");
        return;
      }
      if (alarms::ringing()) alarms::dismiss();
      if (localSettings::active) localSettings::close();
      if (page != modules::RADIO_PAGE) selectContent(modules::RADIO_PAGE);
    }
    if (!strcmp(action, "play")) {
      const int cat = doc["cat"] | -1, id = doc["id"] | 0, context = doc["context"] | cat;
      radio::Station st;
      if (cat < 1 || cat > 255 || id < 1 || id > 65535 || !radio::store::find(cat, id, st)) {
        apiError(web, 400, "Station not found");
        return;
      }
      radio::play(context >= 0 && context <= 255 ? context : cat, cat, id);
    } else if (!strcmp(action, "stop")) radio::stop();
    else if (!strcmp(action, "toggle")) radio::toggle();
    else if (!strcmp(action, "next")) radio::step(1);
    else if (!strcmp(action, "prev")) radio::step(-1);
    else if (!strcmp(action, "volume")) {
      if (!integerField(doc["value"], 0, 100, value)) { apiError(web, 400, "Invalid volume"); return; }
      radio::setVolume(value);
    } else { apiError(web, 400, "Invalid radio action"); return; }
    dirty = true;
    sendRadio();
  });
  // Touch calibration on the device's screen (the next loop pass).
  // The log ring (System > Log): GET ?from=<sequence> returns what was logged since then
  // (at most 4 KB a request; X-Log-More: 1 when there is more), POST {"bytes":n} resizes it.
  web.on("/api/log",HTTP_GET,[]{
    if(!mfaAdminAllowed())return;
    const uint64_t from=strtoull(web.arg("from").c_str(),nullptr,10);
    static char chunk[4096];
    uint64_t first=0,next=0;
    const size_t n=serialLog::read(from,chunk,sizeof(chunk),first,next);
    uint64_t probeFirst=0,probeNext=0;char probe;
    const bool more=serialLog::read(next,&probe,1,probeFirst,probeNext)>0&&probeFirst==next;
    char value[24];
    snprintf(value,sizeof(value),"%llu",(unsigned long long)first);web.sendHeader("X-Log-First",value);
    snprintf(value,sizeof(value),"%llu",(unsigned long long)next);web.sendHeader("X-Log-Next",value);
    web.sendHeader("X-Log-Size",String(serialLog::size()));
    web.sendHeader("X-Log-More",more?"1":"0");
    web.sendHeader("Cache-Control","no-store");
    web.setContentLength(n);
    web.send(200,"text/plain; charset=utf-8","");
    if(n)web.sendContent(chunk,n);
  });
  web.on("/api/log",HTTP_POST,[]{
    DynamicJsonDocument doc(256);
    if(!jsonRequest(web,doc,128)||!mfaAdminAllowed())return;
    const uint32_t bytes=constrain(uint32_t(doc["bytes"]|serialLog::DEFAULT_BYTES),serialLog::MIN_BYTES,serialLog::MAX_BYTES);
    if(!serialLog::resize(bytes)){apiError(web,507,"Not enough memory");return;}
    prefs.putUInt("logBytes",bytes);
    web.send(200,"application/json",String("{\"bytes\":")+bytes+"}");
  });
  // Firmware update check: state; on / off; check now (the answer: poll GET).
  web.on("/api/update",HTTP_GET,[]{
    DynamicJsonDocument doc(1024);
    updateCheck::write(doc.to<JsonObject>());
    String json;serializeJson(doc,json);web.send(200,"application/json",json);
  });
  web.on("/api/update",HTTP_POST,[]{
    DynamicJsonDocument doc(256);
    if(!jsonRequest(web,doc,128)||!mfaAdminAllowed())return;
    if(!doc["enabled"].is<bool>()){apiError(web,400,"enabled: true or false");return;}
    updateCheck::setEnabled(prefs,doc["enabled"]);
    DynamicJsonDocument out(1024);updateCheck::write(out.to<JsonObject>());
    String json;serializeJson(out,json);web.send(200,"application/json",json);
  });
  web.on("/api/update/check",HTTP_POST,[]{
    DynamicJsonDocument doc(128);
    if(!jsonRequest(web,doc,64)||!mfaAdminAllowed())return;
    if(WiFi.status()!=WL_CONNECTED||provisioning){apiError(web,409,"No internet connection");return;}
    if(!updateCheck::running&&!updateCheck::start(hardware::profile,displaySettings.language)){apiError(web,503,updateCheck::lastError[0]?updateCheck::lastError:"Check could not start");return;}
    web.send(200,"application/json","{\"checking\":true}");
  });
  web.on("/api/touch/calibrate",HTTP_POST,[]{
    if(!mfaAdminAllowed())return;
    requestTouchCalibration();
    web.send(200,"application/json","{\"started\":true}");
  });
  web.on("/api/reboot",HTTP_POST,[]{
    DynamicJsonDocument doc(128);if(!jsonRequest(web,doc)||!mfaAdminAllowed())return;
    web.send(200,"application/json","{\"rebooting\":true}");delay(250);ESP.restart();
  });
  web.on("/api/reset",HTTP_POST,[]{
    DynamicJsonDocument doc(256);if(!jsonRequest(web,doc))return;
    if(strcmp(doc["confirm"]|"","ORIEL")){apiError(web,400,"Type ORIEL to reset");return;}
    if(mfa::configured()&&!mfa::authorized(web.header("X-MFA-Session"))){apiError(web,401,"Unlock MFA management first");return;}
    web.send(200,"application/json","{\"resetting\":true}");delay(250);
    mfa::reset();prefs.clear();Preferences trackerPrefs;if(trackerPrefs.begin("tracker",false)){trackerPrefs.clear();trackerPrefs.end();}if(trackerPrefs.begin("alarms",false)){trackerPrefs.clear();trackerPrefs.end();}radio::factoryReset();
    WiFi.disconnect(true,true);delay(100);ESP.restart();
  });
  web.on("/api/transition",HTTP_GET,[]{DynamicJsonDocument d(256);pageTransition::write(d.to<JsonObject>(),displaySettings.transition);String out;serializeJson(d,out);web.send(200,"application/json",out);});
  web.on("/api/transition",HTTP_POST,[]{DynamicJsonDocument d(512);if(!jsonRequest(web,d))return;auto next=displaySettings;if(!pageTransition::read(d.as<JsonVariantConst>(),next.transition)){apiError(web,400,"Invalid transition");return;}if(!persistDisplaySettings(next)){apiError(web,500,"Save failed");return;}displaySettings=next;web.send(200,"application/json","{}");});
  // MP3 playback from the SD card. GET: the state; POST {"action"}: play {"path"}, toggle,
  // pause, resume, next, prev, stop, mode {"value": order|repeat|shuffle}, volume {"value"}.
  web.on("/api/music",HTTP_GET,[]{DynamicJsonDocument d(768);music::writeJson(d.to<JsonObject>());String out;serializeJson(d,out);web.sendHeader("Cache-Control","no-store");web.send(200,"application/json",out);});
  web.on("/api/music",HTTP_POST,[]{
    DynamicJsonDocument doc(768);if(!jsonRequest(web,doc))return;
    const String action=doc["action"]|"";
    if(action=="play"){
      String path;
      if(!sdcard::cleanPath(doc["path"]|"",path)||!music::isMp3(sdfiles::baseName(path).c_str())){apiError(web,400,"Invalid path");return;}
      if(!sdcard::ready()){apiError(web,503,"No SD card");return;}
      if(!sdfiles::exists(path)){apiError(web,404,"File not found");return;}
      music::start(sdfiles::parentOf(path),sdfiles::baseName(path));
    }
    else if(action=="toggle")music::togglePause();
    else if(action=="pause"){if(music::on&&!music::parked)radio::pause(true);}
    else if(action=="resume"){if(music::paused())music::togglePause();}
    else if(action=="next")music::skip(1);
    else if(action=="prev")music::skip(-1);
    else if(action=="stop")music::stop();
    else if(action=="mode"){const String v=doc["value"]|"";music::mode=v=="repeat"?music::REPEAT:v=="shuffle"?music::SHUFFLE:music::ORDER;}
    else if(action=="volume"){int v;if(!integerField(doc["value"],0,100,v)){apiError(web,400,"Invalid volume");return;}radio::setVolume(v);}
    else{apiError(web,400,"Invalid action");return;}
    dirty=true;
    delay(30);  // let the worker take the command before the state is read
    DynamicJsonDocument d(768);music::writeJson(d.to<JsonObject>());String out;serializeJson(d,out);web.send(200,"application/json",out);
  });
  // Backups on the SD card. what: "config", "radio" or "all".
  web.on("/api/sd/export",HTTP_POST,[]{
    DynamicJsonDocument doc(256);if(!jsonRequest(web,doc)||!mfaAdminAllowed())return;
    const String what=doc["what"]|"all";String error;DynamicJsonDocument out(256);
    if(what!="config"&&what!="radio"&&what!="all"){apiError(web,400,"Invalid backup");return;}
    if(what!="radio"){if(!sdbackup::exportConfig(displaySettings,error)){apiError(web,500,error);return;}out["config"]=true;}
    if(what!="config"){sdbackup::Counts counts;if(!sdbackup::exportRadio(FIRMWARE_VERSION,counts,error)){apiError(web,500,error);return;}out["categories"]=counts.categories;out["stations"]=counts.stations;}
    String json;serializeJson(out,json);web.send(200,"application/json",json);
  });
  web.on("/api/sd/import",HTTP_POST,[]{
    DynamicJsonDocument doc(256);if(!jsonRequest(web,doc)||!mfaAdminAllowed())return;
    const String what=doc["what"]|"all";String error;DynamicJsonDocument out(256);
    if(what!="config"&&what!="radio"&&what!="all"){apiError(web,400,"Invalid backup");return;}
    if(what!="config"){sdbackup::Counts counts;if(!sdbackup::importRadio(counts,error)){apiError(web,400,error);return;}dirty=true;out["categories"]=counts.categories;out["stations"]=counts.stations;out["skipped"]=counts.skipped;}
    if(what!="radio"){if(!sdbackup::stageConfig(prefs,error)){apiError(web,400,error);return;}out["rebooting"]=true;}
    String json;serializeJson(out,json);web.send(200,"application/json",json);
    if(what!="radio"){delay(250);ESP.restart();}
  });
  web.on("/api/sd",HTTP_GET,[]{
    const sdcard::Status s=sdcard::status();
    DynamicJsonDocument d(256);d["present"]=s.present;d["type"]=s.type;d["total"]=s.total;d["used"]=s.used;
    String out;serializeJson(d,out);web.sendHeader("Cache-Control","no-store");web.send(200,"application/json",out);
  });
  web.on("/api/network",HTTP_GET,[]{DynamicJsonDocument d(1024);d["defaultHostname"]=defaultHostname();d["hostname"]=displaySettings.hostname;d["dhcp"]=displaySettings.dhcp;d["staticIp"]=displaySettings.staticIp;d["subnet"]=displaySettings.subnet;d["gateway"]=displaySettings.gateway;d["dns1"]=displaySettings.dns1;d["dns2"]=displaySettings.dns2;String out;serializeJson(d,out);web.send(200,"application/json",out);});
  web.on("/api/network",HTTP_POST,[]{
    DynamicJsonDocument d(2048);if(!jsonRequest(web,d)||!mfaAdminAllowed())return;
    String host=d["hostname"]|"";bool valid=networkPolicy::validHostname(host.c_str());
    bool dhcp=d["dhcp"]|true;IPAddress ip,mask,gw,dns,alt;
    if(!dhcp){valid=valid&&ip.fromString(d["staticIp"]|"")&&mask.fromString(d["subnet"]|"")&&gw.fromString(d["gateway"]|"")&&dns.fromString(d["dns1"]|"");String secondary=d["dns2"]|"";if(secondary.length()&&!alt.fromString(secondary))valid=false;uint32_t m=(uint32_t(mask[0])<<24)|(uint32_t(mask[1])<<16)|(uint32_t(mask[2])<<8)|mask[3];uint32_t inv=~m;auto host32=[](const IPAddress &a){return (uint32_t(a[0])<<24)|(uint32_t(a[1])<<16)|(uint32_t(a[2])<<8)|uint32_t(a[3]);};valid=valid&&m&&((inv&(inv+1))==0)&&((host32(ip)&m)==(host32(gw)&m));}
    if(!valid){apiError(web,400,"Invalid hostname or network addresses");return;}
    auto next=displaySettings;next.hostname=host;next.dhcp=dhcp;next.staticIp=d["staticIp"]|"";next.subnet=d["subnet"]|"";next.gateway=d["gateway"]|"";next.dns1=d["dns1"]|"";next.dns2=d["dns2"]|"";
    if(!persistDisplaySettings(next)){apiError(web,500,"Save failed");return;}displaySettings=next;web.send(200,"application/json","{\"saved\":true}");delay(300);ESP.restart();
  });
  web.on("/api/wifi", HTTP_POST, [] {
    DynamicJsonDocument doc(1024);
    if (!jsonRequest(web, doc))
      return;
    const char *ssid = doc["ssid"] | "", *password = doc["password"] | "";
    if (!*ssid || strlen(ssid) > 32 || strlen(password) > 63) {
      apiError(web, 400, "Invalid Wi-Fi settings");
      return;
    }
    prefs.putString("ssid", ssid);
    prefs.putString("password", password);
    if (provisioning) {  // keep the language picked on the setup screen
      DisplaySettings next = displaySettings;
      strlcpy(next.language, i18n::codes[setupLocale], sizeof(next.language));
      persistDisplaySettings(next);
    }
    web.send(200, "application/json", "{\"saved\":true}");
    delay(300);
    ESP.restart();
  });
  web.on("/api/wifi/reset", HTTP_POST, [] {
    DynamicJsonDocument doc(128);
    if (!jsonRequest(web, doc) || !mfaAdminAllowed())
      return;
    web.send(200, "application/json", "{\"saved\":true}");
    delay(300);
    requestWifiReset();
  });
}
void setup() {
  Serial.begin(115200);
  serialLog::begin(serialLog::DEFAULT_BYTES);  // the web log viewer (size from NVS below)
  sntp_set_time_sync_notification_cb(onTimeSync);
  pinMode(0, INPUT_PULLUP);
  prefs.begin("cyd", false);
  if (prefs.isKey("logBytes")) serialLog::resize(prefs.getUInt("logBytes", serialLog::DEFAULT_BYTES));
  boardPreset::begin();
  // v3.0 kept a board choice from the web page; the board is part of the firmware now.
  if (prefs.isKey("boardPreset")) prefs.remove("boardPreset");
  touchCal::load(prefs);
  updateCheck::begin(prefs, FIRMWARE_VERSION);
  {
    // NVS fill level (20 KB partition, 32-byte entries): saves fail once it is full.
    nvs_stats_t stats;
    if (nvs_get_stats("nvs", &stats) == ESP_OK)
      logOut.printf("NVS_STATS used=%u free=%u total=%u namespaces=%u\n", unsigned(stats.used_entries),
                    unsigned(stats.free_entries), unsigned(stats.total_entries), unsigned(stats.namespace_count));
  }
  {
    const String pending=backup::takePending(prefs);
    if (!pending.isEmpty()) {
      DynamicJsonDocument doc(backup::maxBytes);
      const bool ok=!deserializeJson(doc,pending) && backup::apply(prefs,doc.as<JsonObjectConst>());
      logOut.printf("CONFIG_IMPORT applied=%d bytes=%u\n", ok, unsigned(pending.length()));
    }
  }
  String ssid=prefs.getString("ssid","");
  String password=prefs.getString("password","");
  bool networkFromSd=false;
  // The card stays mounted: the SD card app and the web file manager use it later.
  const bool cardReady=sdcard::begin();
  if (ssid.isEmpty() && cardReady) {
    sdcard::Lock cardLock;
    DynamicJsonDocument doc(backup::maxBytes);
    const String config=backup::readFile("/oriel-config.json");
    if (!config.isEmpty() && !deserializeJson(doc,config))
      backup::apply(prefs,doc.as<JsonObjectConst>());
    const String wifi=backup::readFile("/wifi.json");
    if (!wifi.isEmpty() && !deserializeJson(doc,wifi)) {
      const String candidate=doc["ssid"]|"";
      const String key=doc["password"]|"";
      if (candidate.length()>0 && candidate.length()<=32 && key.length()<=64) {
        ssid=candidate;
        password=key;
        networkFromSd=true;
      }
    }
  }
  displaySettings = loadDisplaySettings();
  navigation.configure(displaySettings.enabledModules);screenOutput::presentHook=colonCache::stamp;cpuMonitor::begin();
  bootButton = BootGesture(digitalRead(0), millis());
  lcd.init();
  lcd.setRotation(panelRotation());
  lcd.setBrightness((displaySettings.system.brightness*255+50)/100);
  displayRuntime.begin();
  updateDisplay();
  rowBuffer.setColorDepth(16);
  if (!rowBuffer.createSprite(320, ROW_HEIGHT)) {
    logOut.println("ROW_BUFFER_ALLOCATION_FAILED");
    while (true)
      delay(1000);
  }
  logOut.printf("CYD_DISPLAY_READY profile=%s controller=%s spi=%u invert=%d\n",hardware::profile,hardware::controller,unsigned(hardware::displayHz),hardware::inverted);
  // First start (a new or reset device: no saved settings yet): calibrate the touch panel
  // before the setup screens. Skipped after 2 min without a tap; asked again next start.
  if (!touchCal::stored(prefs) && !uiStore::exists(prefs)) {
    runTouchCalibration(120000);
    lcd.fillScreen(TFT_BLACK);
    lcd.setBrightness((displayRuntime.brightness * 255 + 50) / 100);
  }
  wifiSetup::hookEvents();
  WiFi.setHostname(displaySettings.hostname.c_str());
  // Several access points with one name (mesh, repeaters): join the strongest, not the first found.
  WiFi.setScanMethod(WIFI_ALL_CHANNEL_SCAN);
  WiFi.setSortMethod(WIFI_CONNECT_AP_BY_SIGNAL);
  WiFi.mode(WIFI_STA);
  // No modem sleep until an address has been obtained (restored in normal mode).
  WiFi.setSleep(false);
  if (!ssid.isEmpty()) {
    if(!displaySettings.dhcp){IPAddress ip,mask,gw,d1,d2;if(ip.fromString(displaySettings.staticIp)&&mask.fromString(displaySettings.subnet)&&gw.fromString(displaySettings.gateway)){d1.fromString(displaySettings.dns1);d2.fromString(displaySettings.dns2);WiFi.config(ip,gw,mask,d1,d2);}}
    WiFi.begin(ssid.c_str(),password.c_str());
    networkDiagnostics::report("boot-begin");
    uint32_t started = millis();
    bootWaiting = true;
    while (WiFi.status() != WL_CONNECTED && millis() - started < 30000) {
      usbProvisioningTick(true);
      handleBoot(false);
      updateDisplay();
      if (wifiResetPending && bootButton.released())
        resetWifi();
      if (dirty && !singleShown() && !portrait())
        draw();
      networkDiagnostics::poll();
      delay(20);
    }
  }
  bootWaiting = false;
  networkDiagnostics::poll();
  networkDiagnostics::report("boot-wait-end");
  if (networkFromSd && WiFi.status()==WL_CONNECTED) {
    if (prefs.putString("password",password)==password.length()) prefs.putString("ssid",ssid);
  }
  savedSsid = ssid;
  savedPassword = password;
  tracker::begin();tracker::setModules(displaySettings.singleScreen ? modules::ALL : displaySettings.enabledModules);
  mfa::begin();
  soundCalibration::begin();
  alarms::begin();
  alarms::beforeCardRing = [] { music::on = false; music::parked = false; };  // the alarm takes the player
  calendarStore::begin();
  radio::begin(speakerRelease, speakerRestore, false, text("radio.defaultCategory"), text("radio.presetEnglish"),
               text("radio.presetChinese"));
  boardPreset::enableAudio();
  sdfiles::busy = [] { return radio::active(); };
  sdfiles::progress = uploadProgress;
  alarms::migrateStations();  // v1.9 alarms named stations by list index
  routes();
  if (WiFi.status() != WL_CONNECTED) {
    provisioning = true;
    // Station only: the Oriel-setup hotspot starts when "phone setup" is chosen on the screen.
    WiFi.mode(WIFI_STA);
    provisioningRetryAt = millis();
    wifiSetup::begin();
  } else
  {
    WiFi.setSleep(true);
    applyNtpInterval(false);
    configTime(0, 0, "ntp.aliyun.com", "pool.ntp.org");
  }
  if(!provisioning){MDNS.begin(displaySettings.hostname.c_str());MDNS.addService("http","tcp",80);}
  web.begin();
  clockAt = stockAt = weatherAt = btcAt = millis();
  carouselRuntime.restart(millis());
  screenOutput::theme=displaySettings.theme.manual;
  draw();
  logOut.printf(
      "CYD_ARDUINO_READY mode=%s ip=%s heap=%u usable=%u largest=%u zones=%d\n",
      provisioning ? "setup" : "clock",
      (provisioning ? WiFi.softAPIP() : WiFi.localIP()).toString().c_str(),
      ESP.getFreeHeap(), unsigned(heap_caps_get_free_size(MALLOC_CAP_8BIT)),
      unsigned(heap_caps_get_largest_free_block(MALLOC_CAP_8BIT)), displaySettings.count);
}
// RLE runs are emitted in bounded chunks; no full-screen buffer is allocated.
// Each chunk names the pixel it starts at ("at") and the sum of its 16-bit values ("sum",
// mod 65536): the page sees a chunk that lost or changed bytes on the way and asks again.
uint32_t usbPixelAt = 0;
void usbPreviewStrip(lgfx::LGFX_Sprite &buffer, int y) {
  lgfx::rgb565_t pixels[320];
  char encoded[769]; size_t used = 0;
  const char hex[] = "0123456789abcdef";
  uint16_t color = 0, count = 0, sum = 0;
  uint32_t chunkAt = 0;
  auto flush = [&] {
    if (!used) return;
    encoded[used] = 0;
    Serial.printf("ORIEL {\"op\":\"pixels\",\"at\":%lu,\"sum\":%u,\"data\":\"", (unsigned long)chunkAt, unsigned(sum));
    Serial.print(encoded); Serial.println("\"}");
    used = 0; sum = 0; delay(0);
  };
  auto emit = [&] {
    if (!count) return;
    if (used + 8 > sizeof(encoded)-1) flush();
    if (!used) chunkAt = usbPixelAt;
    for (uint16_t value : {count, color})
      for (int shift = 12; shift >= 0; shift -= 4) encoded[used++] = hex[(value >> shift)&15];
    sum = uint16_t(sum + count + color);
    usbPixelAt += count;
    count = 0;
  };
  for (int row = 0; row < min(74,lcd.height()-y); ++row) {
    buffer.readRect(0,row,lcd.width(),1,pixels);
    const uint16_t *raw = reinterpret_cast<const uint16_t *>(pixels);
    for (int x=0;x<lcd.width();++x) {
      if (count && (raw[x]!=color || count==65535)) emit();
      color=raw[x]; ++count;
    }
    delay(0);
  }
  emit(); flush();
}
// Line-framed USB provisioning. Only accept credentials while the device is in
// setup mode; regular configuration remains protected by its existing API.
// The screen shown, for the USB page's screenshot names.
String usbViewName() {
  if (calibrationView.shown) return "touch-calibration";
  if (antiBurnRunning()) return "anti-burn";
  if (bootWaiting) return "boot-connecting";
  if (provisioning) {
    if (wifiSetup::qr()) return "setup-qr";
    switch (wifiSetup::mode) {
      case wifiSetup::Mode::Language: return "setup-language";
      case wifiSetup::Mode::List: return "setup-wifi-list";
      case wifiSetup::Mode::Keyboard: return wifiSetup::field == wifiSetup::Field::Ssid ? "setup-ssid" : "setup-password";
      case wifiSetup::Mode::Connecting: return "setup-connecting";
      case wifiSetup::Mode::Result: return "setup-result";
      default: return "setup";
    }
  }
  if (!displayRuntime.screenOn) return "screen-off";
  if (displayRuntime.mode == controls::Mode::SAVER) return "screensaver";
  if (displayRuntime.mode == controls::Mode::NIGHT) return "night-clock";
  if (alarms::ringing()) return "alarm-ringing";
  if (localSettings::active) return "settings";
  if (page == 4) return "menu";
  return String("page-") + page;
}
// Line-framed USB requests. captureOnly: called from a step that blocks the loop (the touch
// calibration, the boot connection wait): only info and screen are answered then.
// The USB page may raise the serial rate for screenshots ({"op":"baud"}); 2 minutes without
// a request from it bring the port back to 115200 (serial monitors, the boot log).
uint32_t usbBaud = 115200, usbLastAt = 0;
void usbProvisioningTick(bool captureOnly) {
  static char line[512];
  static size_t used = 0;
  static bool overflow = false;
  if (usbBaud != 115200 && uint32_t(millis() - usbLastAt) > 120000) {
    Serial.flush();
    Serial.updateBaudRate(115200);
    usbBaud = 115200;
  }
  while (Serial.available()) {
    const char c = char(Serial.read());
    if (c == '\r') continue;
    if (c != '\n') {
      if (used + 1 < sizeof(line) && !overflow) line[used++] = c;
      else overflow = true;
      continue;
    }
    line[used] = 0;
    if (!overflow && !strncmp(line, "ORIEL ", 6)) {
      usbLastAt = millis();
      StaticJsonDocument<512> request;
      if (!deserializeJson(request, line + 6)) {
        const char *op = request["op"] | "";
        if (captureOnly && strcmp(op, "info") && strcmp(op, "screen") && strcmp(op, "baud")) {
          Serial.println("ORIEL {\"error\":\"device busy (calibrating or connecting); screenshots only\"}");
        } else if (!strcmp(op, "baud")) {  // answered at the old rate, then switched
          const uint32_t rate = request["rate"] | 0;
          if (rate != 115200 && rate != 460800 && rate != 921600 && rate != 2000000)
            Serial.println("ORIEL {\"error\":\"invalid rate\"}");
          else {
            Serial.printf("ORIEL {\"op\":\"baud\",\"rate\":%lu}\n", (unsigned long)rate);
            Serial.flush();
            delay(30);
            Serial.updateBaudRate(rate);
            usbBaud = rate;
          }
        } else if (!strcmp(op, "info")) {
          StaticJsonDocument<256> result;
          result["op"] = "info"; result["version"] = FIRMWARE_VERSION;
          result["setup"] = provisioning;
          result["ip"] = WiFi.status() == WL_CONNECTED ? WiFi.localIP().toString() : "";
          result["protocol"] = 1;
          result["board"] = boardPreset::current().name;
          result["controller"] = hardware::controller;
          result["view"] = usbViewName();
          Serial.print("ORIEL "); serializeJson(result, Serial); Serial.println();
        } else if (!strcmp(op, "screen")) {
          if (radio::active() || hwfx::active() || wifiResetPending)
            Serial.println("ORIEL {\"error\":\"device busy\"}");
          else {
            Serial.printf("ORIEL {\"op\":\"screen\",\"width\":%d,\"height\":%d,\"token\":%u,\"view\":\"%s\"}\n",lcd.width(),lcd.height(),
                          unsigned(screenToken()),usbViewName().c_str());
            usbPixelAt = 0;
            serialLog::quiet = true;  // no log line between the screen lines
            renderPreview(usbPreviewStrip);
            Serial.println("ORIEL {\"op\":\"screen-end\"}");
            serialLog::quiet = false;
          }
        } else if (!strcmp(op, "touch")) {
          int x,y;
          if (!request["token"].is<uint32_t>() || request["token"].as<uint32_t>() != screenToken())
            Serial.println("ORIEL {\"error\":\"screen changed; refresh first\"}");
          else if (!integerField(request["x"],0,lcd.width()-1,x) || !integerField(request["y"],0,lcd.height()-1,y))
            Serial.println("ORIEL {\"error\":\"invalid position\"}");
          else {
            int toX=x,toY=y;
            if ((request.containsKey("toX") || request.containsKey("toY")) &&
                (!integerField(request["toX"],0,lcd.width()-1,toX) || !integerField(request["toY"],0,lcd.height()-1,toY))) {
              Serial.println("ORIEL {\"error\":\"invalid position\"}");
              memset(line,0,used); used=0; overflow=false; continue;
            }
            if(request["hold"]|false) longPress(); else touchRelease(x,y,toX,toY,true);
            Serial.println("ORIEL {\"op\":\"touch\",\"ok\":true}");
          }
        } else if (!strcmp(op, "wifi")) {
          const char *ssid = request["ssid"] | "";
          const char *password = request["password"] | "";
          if (!provisioning) Serial.println("ORIEL {\"error\":\"setup mode required\"}");
          else if (!*ssid || strlen(ssid) > 32 || strlen(password) > 63)
            Serial.println("ORIEL {\"error\":\"invalid wifi settings\"}");
          else if (!prefs.putString("ssid", ssid) || (!prefs.putString("password", password) && *password))
            Serial.println("ORIEL {\"error\":\"save failed\"}");
          else {
            DisplaySettings next = displaySettings;
            strlcpy(next.language, i18n::codes[setupLocale], sizeof(next.language));
            persistDisplaySettings(next);
            Serial.println("ORIEL {\"op\":\"wifi\",\"saved\":true}");
            Serial.flush(); delay(300); ESP.restart();
          }
        } else Serial.println("ORIEL {\"error\":\"unknown operation\"}");
      } else Serial.println("ORIEL {\"error\":\"invalid request\"}");
    } else if (overflow) Serial.println("ORIEL {\"error\":\"request too large\"}");
    memset(line, 0, used); used = 0; overflow = false;
  }
}
// Setup mode ends with the connection (and its DHCP lease) kept: no restart.
void finishProvisioning(const char *tag) {
  logOut.printf("%s ip=%s\n", tag, WiFi.localIP().toString().c_str());
  networkDiagnostics::report("online");
  wifiSetup::stopHotspot();
  provisioning = false;
  WiFi.setSleep(true);
  applyNtpInterval(false);
  configTime(0, 0, "ntp.aliyun.com", "pool.ntp.org");
  MDNS.begin(displaySettings.hostname.c_str());
  MDNS.addService("http", "tcp", 80);
  clockAt = stockAt = weatherAt = btcAt = millis();
  carouselRuntime.restart(millis());
  lcd.fillScreen(TFT_BLACK);
  dirty = true;
}
// ---- Location from the IP address (geo_locate.h) ----------------------------------------
// Still the placeholders a new device starts with: one UTC clock, one placeholder city.
bool geoPlaceholders() {
  const auto cfg = tracker::config();
  return displaySettings.count == 1 && displaySettings.selected[0] == zoneIndex(geoLocate::PLACEHOLDER_ZONE) &&
         cfg.cityCount == 1 && !strcmp(cfg.cities[0].city, geoLocate::PLACEHOLDER_CITY) &&
         fabs(cfg.cities[0].latitude - geoLocate::PLACEHOLDER_LATITUDE) < 0.001;
}
// The zone for an IANA id from the lookup; one with the same current offset if the catalogue
// does not have it. Shanghai shows as Beijing (the name China's time goes by).
int geoZone(const geoLocate::Result &r) {
  int index = zoneIndex(!strcmp(r.zone, "Asia/Shanghai") ? "Asia/Beijing" : r.zone);
  if (index < 0 && r.haveOffset) {
    const time_t now = time(nullptr);
    for (int i = 0; i < zoneCount && index < 0; ++i)
      if (zoneState(now, i).offset == r.offsetMinutes) index = i;
  }
  return index;
}
void geoApply(const geoLocate::Result &r, bool replaceFirst) {
  const int zone = geoZone(r);
  DisplaySettings next = displaySettings;
  next.autoLocate = false;
  if (zone >= 0) {
    if (replaceFirst) {
      int at = -1;
      for (int i = 0; i < next.count; ++i) if (next.selected[i] == zone) at = i;
      if (at > 0) std::swap(next.selected[0], next.selected[at]);  // already listed: to the front
      else if (at < 0) next.selected[0] = zone;
    } else {
      next.count = 1;
      next.selected[0] = zone;
    }
  }
  if (persistDisplaySettings(next)) {
    displaySettings = next;
    resetClockAnimations();
    clockGroup = 0;
  }
  if (r.city[0] && std::isfinite(r.latitude) && std::isfinite(r.longitude) && (r.latitude || r.longitude)) {
    auto cfg = tracker::config();
    if (!replaceFirst) cfg.cityCount = 1;
    strlcpy(cfg.cities[0].city, r.city, sizeof(cfg.cities[0].city));
    cfg.cities[0].latitude = r.latitude;
    cfg.cities[0].longitude = r.longitude;
    tracker::save(cfg);
  }
  dirty = true;
}
// Once per loop: start a lookup while the placeholders stand, apply what it found.
void geoTick(uint32_t now) {
  if (geoLocate::done) {
    geoLocate::done = false;
    const geoLocate::Result r = geoLocate::result;
    const bool replaceFirst = geoLocate::manual;
    if (r.ok && (replaceFirst || (displaySettings.autoLocate && geoPlaceholders()))) {
      geoApply(r, replaceFirst);
      geoLocate::failures = 0;
    } else if (!r.ok) {
      ++geoLocate::failures;
      geoLocate::nextTry = now + (geoLocate::failures < 3 ? 60000UL : 600000UL);
    }
  }
  if (!displaySettings.autoLocate || geoLocate::busy || provisioning || WiFi.status() != WL_CONNECTED) return;
  if (geoLocate::nextTry && int32_t(now - geoLocate::nextTry) < 0) return;
  geoLocate::nextTry = now + 60000UL;  // also spaces out starts the lookup did not report
  if (!geoPlaceholders()) {  // changed by hand before the lookup was done: leave them
    DisplaySettings next = displaySettings;
    next.autoLocate = false;
    if (persistDisplaySettings(next)) displaySettings = next;
    return;
  }
  geoLocate::start(displaySettings.language, false);
}
// Where a loop pass spends its time. A pass over 200 ms (the clock stands still meanwhile)
// prints LOOP_SLOW with each part in ms, and the web request that took long, if any.
namespace loopProfile {
enum Part : uint8_t { INPUT_PART, PLAYBACK, WEB, ALARMS, DATA, PAGING, DRAW, EFFECT, PARTS };
static const char *const names[PARTS] = {"input", "playback", "web", "alarms", "anim", "feeds_paging", "draw", "effect"};
static uint32_t startedAt = 0, markAt = 0, parts[PARTS];
static String slowUri;
inline void begin() { startedAt = markAt = millis(); memset(parts, 0, sizeof(parts)); slowUri = ""; }
inline void step(Part part) {
  const uint32_t now = millis();
  parts[part] += now - markAt;
  markAt = now;
}
inline void end() {
  const uint32_t total = millis() - startedAt;
  if (!ORIEL_PERF_LOG || total < 200) return;
  char line[200];
  int n = snprintf(line, sizeof(line), "LOOP_SLOW total=%u page=%d", unsigned(total), page);
  for (int i = 0; i < PARTS && n < int(sizeof(line)); ++i)
    if (parts[i]) n += snprintf(line + n, sizeof(line) - n, " %s=%u", names[i], unsigned(parts[i]));
  logOut.print(line);
  if (slowUri.length()) { logOut.print(" uri="); logOut.print(slowUri); }
  logOut.printf(" heap=%u largest=%u\n", unsigned(heap_caps_get_free_size(MALLOC_CAP_8BIT)),
                unsigned(heap_caps_get_largest_free_block(MALLOC_CAP_8BIT)));
}
}  // namespace loopProfile
void loop() {
  if (antiBurnPending) { antiBurnPending = false; antiBurn::startNow(millis()); }
  antiBurn::tick(millis());
  if (touchCalibrationPending) {  // asked from the settings menu or the web page
    touchCalibrationPending = false;
    runTouchCalibration(30000);
    lcd.fillScreen(TFT_BLACK);
    lcd.setBrightness((displayRuntime.brightness * 255 + 50) / 100);
    dirty = true;
  }
  loopProfile::begin();
  usbProvisioningTick();
  networkDiagnostics::poll();
  bool mfaWasOpen=mfa::unlocked();mfa::tick(millis());if(mfaWasOpen&&!mfa::unlocked()){clearMfaPin();dirty=true;}
  if (cpuMonitor::tick(millis())) dirty = true;
  localSettings::keepPreview(millis());
  updateDisplay();
  inputs();
  loopProfile::step(loopProfile::INPUT_PART);
  if (wifiResetPending) {
    if (bootButton.released())
      resetWifi();
    if (dirty || (lcdText::scrolling && uint32_t(millis()-animationAt)>=50)) {
      animationAt=millis();
      draw();
    }
    delay(10);
    return;
  }
  if(provisioning&&wifiSetup::hotspotOn())captiveDns.processNextRequest();
  // SD card app: the photo slideshow (it keeps the screen awake); its folder list is freed
  // once another page is shown.
  radio::service();
  if (music::tick()) dirty = true;  // the next MP3 when one ends
  if (!provisioning && page == modules::SDCARD_PAGE) {
    if (sdScreen::tick(millis())) { displayRuntime.activity(millis()); dirty = true; }
  } else {
    if (sdScreen::listed) sdScreen::release();
    music::park();  // paused music left behind: give its memory back, keep the place
  }
  // Router may boot slower than the board after a power cut: retry the saved network
  // once a minute, but only while nobody is on the setup hotspot (a scan moves its channel).
  if (provisioning && wifiSetup::tick(millis())) dirty = true;
  // Joined on the screen: the network is saved; carry on with this connection.
  if (provisioning && wifiSetup::done()) {
    savedSsid = wifiSetup::joinedSsid();
    savedPassword = wifiSetup::joinedPassword();
    finishProvisioning("WIFI_SETUP_ONLINE");
  }
  // (not while someone is setting up Wi-Fi on the screen: that has its own connection)
  if (provisioning && !savedSsid.isEmpty() && !wifiSetup::busy(millis())) {
    // DHCP has already succeeded. Do not discard the lease and repeat boot.
    if (WiFi.status() == WL_CONNECTED) finishProvisioning("PROVISIONING_RECONNECTED_ONLINE");
    const uint32_t nowRetry = millis();
    if (provisioning && uint32_t(nowRetry - provisioningRetryAt) >= 60000UL) {
      provisioningRetryAt = nowRetry;
      static uint8_t addressWaits = 0;
      if (wifiSetup::scanning) {
        provisioningRetryAt = nowRetry - 55000UL;  // a connection cannot start during a scan: 5 s later
      } else if (WiFi.softAPgetStationNum() != 0) {
        // somebody is on the setup hotspot: connecting would move its channel
      } else if (networkDiagnostics::associated() && ++addressWaits < 3) {
        // Joined and waiting for an address: starting again would restart DHCP.
        networkDiagnostics::report("waiting-ip");
      } else {
        // Not joined, or three minutes without an address: join again from the start.
        if (networkDiagnostics::associated()) { WiFi.disconnect(false, false); delay(100); }
        addressWaits = 0;
        const wl_status_t begun = WiFi.begin(savedSsid.c_str(), savedPassword.c_str());
        logOut.printf("PROVISIONING_RETRY_STA status=%d\n", int(begun));
      }
    }
  }
  // Serving the web UI allocates JSON documents and TCP buffers; hold requests in the
  // socket backlog while a fetch needs the heap (a TLS handshake: usually 1-3 s).
  loopProfile::step(loopProfile::PLAYBACK);
  // With under 6 KB of heap left (a station downloading a segment), a reply cannot be
  // buffered: WebServer waits seconds on the socket and the station's download starves. Then
  // one request is taken every 3 s (so the page can still stop the station), not each pass.
  static uint32_t webLowAt = 0;
  const bool heapLow = heap_caps_get_free_size(MALLOC_CAP_8BIT) < 6144;
  bool webTurn = true;
  if (heapLow) {
    webTurn = millis() - webLowAt >= 3000;
    if (webTurn) {
      webLowAt = millis();
      logOut.printf("WEB_LOW_MEMORY usable=%u largest=%u\n", unsigned(heap_caps_get_free_size(MALLOC_CAP_8BIT)),
                    unsigned(heap_caps_get_largest_free_block(MALLOC_CAP_8BIT)));
    }
  }
  if (webTurn && tracker::beginWeb()) {
    const uint32_t webAt = millis();
    lastRequestUri = "";
    web.handleClient();
    if (millis() - webAt >= 150)
      loopProfile::slowUri = lastRequestUri.length() ? lastRequestUri : String("(no request read)");
    tracker::endWeb();
  }
  loopProfile::step(loopProfile::WEB);
  uint32_t now = millis();
  geoTick(now);
  // Weekly firmware update check (not during setup or playback; needs the clock for "a week").
  if (updateCheck::tick(prefs, !provisioning && WiFi.status() == WL_CONNECTED, ntpSynced() ? uint32_t(time(nullptr)) : 0,
                        radio::active() || provisioning, hardware::profile, displaySettings.language))
    dirty = true;
  if (wifiDetailsOpen && (uint32_t(now - wifiDetailsAt) >= 5000 || alarms::ringing())) { wifiDetailsOpen=false; dirty=true; }
  if(provisioning && wifiSetup::qr() && now-setupLanguageAt>=10000)nextSetupLanguage();
  {
    const bool wasRinging = alarms::ringing() != alarms::NONE;
    const time_t utcNow = ntpEverSynced ? time(nullptr) : 0;
    if (alarms::tick(utcNow, now, displaySettings.selected[0], !displayRuntime.scheduledOn)) dirty = true;
    if (alarms::needsChime()) alarms::chime(utcNow, now, tracker::config());
    // Calendar reminders, once per local minute of the first clock's zone.
    static long reminderMinute = -1;
    if (utcNow > 1577836800 && modules::enabled(displaySettings.enabledModules, modules::CALENDAR_PAGE)) {
      const long local = long((utcNow + offsetAt(utcNow, displaySettings.selected[0]) * 60) / 60);
      if (local != reminderMinute) {
        if (reminderMinute >= 0) calendarStore::remind(local / 1440, int(local % 1440), now);
        reminderMinute = local;
      }
    }
    if (!wasRinging && alarms::ringing()) alarmStarted(now);
    // The radio lives on its page: the menu and the settings overlay keep it, any other
    // content page stops it. While the page shows (or an alarm rings with a station) all data
    // fetching pauses so the stream has the network and the heap to itself.
    const bool radioPage = page == modules::RADIO_PAGE ||
                           (page == 4 && navigation.previous == modules::RADIO_PAGE);
    // An MP3 from the SD card (music.h) is not a station: it keeps playing on every page.
    if (!radioPage && !alarms::ringRadio && radio::active() && !radio::status().file) radio::stop();
    // The SD card app pauses them too: its MP3 player needs the same 29 KB block as a station,
    // and the data worker's stack and TLS buffers are what keep the heap in pieces.
    tracker::pauseFetches(radioPage || radio::active() || page == modules::SDCARD_PAGE);
    // The ~30 KB decoder block is not held in advance (radio::begin keep=false): the worker
    // takes it when a station starts and frees it when it stops. Held from boot (or while the
    // radio page merely showed) it left too little memory for page transitions, fetches and the
    // web page.
    static uint32_t radioSeen = 0, radioShown = 0;
    if (page == modules::RADIO_PAGE && radio::revision() != radioSeen) {
      radioSeen = radio::revision();
      const radio::Status s = radio::status();
      const uint32_t station = uint32_t(s.category) << 16 | s.id;
      if (station != radioShown) { radioShown = station; lcdText::restart(); }  // new station: titles from the left
      dirty = true;
    }
    if (!radioPage) radioScreen::view = radioScreen::PLAYING;
    if (page == modules::RADIO_PAGE && radioScreen::tick(now)) dirty = true;  // the browser times out
    static uint32_t ringPhase = 0;
    if (alarms::ringing() && ringPhase != now / 500) { ringPhase = now / 500; dirty = true; }
  }
  // Air quality warning: the first city reaching the alert level (rising edge, at most once
  // per 6 h) pulses the LED red and chimes; the air page shows the warning while it lasts.
  {
    static uint32_t seenAir = 0, alertedAt = 0;
    static bool above = false, alerted = false;
    if (tracker::airVersion() != seenAir) {
      seenAir = tracker::airVersion();
      const int alert = tracker::airSettings().alert;
      int aqi, level;
      uint32_t color;
      const bool known = modules::enabled(displaySettings.enabledModules, modules::AIR_PAGE) &&
                         airScreen::current(0, aqi, level, color);
      displayRuntime.airColor = known ? color : 0x6de0a5;
      const bool nowAbove = known && alert && level >= alert;
      if (nowAbove && !above && (!alerted || uint32_t(now - alertedAt) >= 6UL * 3600000UL)) {
        alarms::airAlert(now, displayRuntime.scheduledOn);
        alertedAt = now;
        alerted = true;
        logOut.printf("AIR_ALERT aqi=%d level=%d\n", aqi, level);
      }
      if (known) above = nowAbove;
      if (page == modules::AIR_PAGE || page == 3) dirty = true;
    }
  }
  loopProfile::step(loopProfile::ALARMS);
  if (calendarScreen::tick(now, page == modules::CALENDAR_PAGE && !localSettings::active)) dirty = true;
  if (alarmEditor::open && (page != modules::ALARM_PAGE || alarmGroup % ALARM_PAGES != 0)) alarmEditor::close();
  if (alarmEditor::tick(now)) dirty = true;
  if (eventEditor::open && page != modules::CALENDAR_PAGE) eventEditor::close();
  if (eventEditor::tick(now) || quickPanel::tick(now) || touchSearch::tick()) dirty = true;
  tracker::setDisplayZone(displaySettings.selected[0]);
  {
    static uint32_t seenFeeds = 0;
    if (tracker::feedVersion() != seenFeeds) {
      seenFeeds = tracker::feedVersion();
      if (page == modules::CALENDAR_PAGE) dirty = true;
    }
  }
  if(hwfx::active() && (!displayRuntime.content()||localSettings::active||page==5||alarms::ringing()))hwfx::cancel();
  tracker::holdFetches(hwfx::active());
  singleTick(now);
  if (!localSettings::active && navigation.tick(now)) {
    clockAt = stockAt = weatherAt = btcAt = now;
    carouselRuntime.restart(now);
    dirty = true;
  }
  const bool carouselPaused = touchInProgress || wifiDetailsOpen || radio::active() || provisioning || localSettings::active || !displayRuntime.content() || antiBurn::running ||
                              displaySettings.singleScreen || page == 4 || page == 5 ||
                              page == modules::CALCULATOR_PAGE || page == modules::SDCARD_PAGE || alarms::ringing() != alarms::NONE ||
                              alarmEditor::open || eventEditor::open || quickPanel::open || touchSearch::active() ||
                              calendarScreen::detailDay >= 0;
  if (!hwfx::active() && carouselRuntime.due(displaySettings.carousel.enabled,carouselDwell(),carouselPaused,now)) {
    carouselStep();
    clockAt = stockAt = weatherAt = btcAt = now;
    dirty = true;
  }
  const bool independentPaging = !displaySettings.carousel.enabled && !carouselPaused && !hwfx::active();
  if (independentPaging && page == 0 && clockPages() > 1 &&
      uint32_t(now - clockAt) >= displaySettings.clockSeconds * 1000UL) {
    clockGroup = (clockGroup + 1) % clockPages();
    clockAt = now;
    dirty = true;
  }
  if (independentPaging && page == 3 &&
      uint32_t(now - weatherAt) >= displaySettings.weatherSeconds * 1000UL) {
    weatherGroup = (weatherGroup + 1) % tracker::config().cityCount;
    weatherAt = now;
    dirty = true;
  }
  if (independentPaging && page == 2 &&
      uint32_t(now - stockAt) >= displaySettings.stockSeconds * 1000UL) {
    const int markets = tracker::stockPages(tracker::config());
    if (markets > 1) {
      stockGroup = (stockGroup + 1) % markets;
      dirty = true;
    }
    stockAt = now;
  }
  if (independentPaging && page == modules::AIR_PAGE && tracker::config().cityCount > 1 &&
      uint32_t(now - weatherAt) >= displaySettings.weatherSeconds * 1000UL) {
    airGroup = (airGroup + 1) % tracker::config().cityCount;
    weatherAt = now;
    dirty = true;
  }
  if(independentPaging && page==1 && uint32_t(now-btcAt)>=displaySettings.btcSeconds*1000UL){
    btcGroup=(btcGroup+1)%tracker::config().currencyCount;btcAt=now;dirty=true;
  }
  loopProfile::step(loopProfile::PAGING);
  bool animate=false;
  // Clocks shown: the clock page's, or the single screen's clock cells.
  bool clocksShown = !singleShown() && page == 0;
  if (singleShown()) {
    for (const auto &cell : displaySettings.single.cells)
      if (cell.kind == singleView::CLOCK) {
        clocksShown = true;
        animate |= clockAnimations[cell.index < displaySettings.count ? cell.index : 0].animating;
      }
  } else if (page == 0) {
    const int first = clockGroup * clocksPerPage();
    for (int i = first; i < min(int(displaySettings.count),first + clocksPerPage()); ++i)
      animate |= clockAnimations[i].animating;
  }
  static uint32_t colonPhase=0;
  if(!localSettings::active && clocksShown && displaySettings.animation.separator==1 && colonPhase!=now/500){
    colonPhase=now/500;dirty=true;
  }
  if(!localSettings::active && page==modules::ALARM_PAGE && !singleShown() && alarmScreen::separator()==1 && colonPhase!=now/500){
    colonPhase=now/500;dirty=true;
  }
  // Digits changing (an effect is running): those frames redraw the page. A colon that only
  // breathes is redrawn on its own (colonCache).
  const bool digitsMoving = animate || (!localSettings::active && !singleShown() && page == modules::ALARM_PAGE &&
                                        !alarmEditor::open && alarmScreen::animating(alarmGroup));
  if(!localSettings::active && !singleShown() && alarmDigitsMoving())animate=true;
  if(clocksShown && displaySettings.animation.separator==2)animate=true;
  time_t second = time(nullptr);
  int localMinute=-1;
  if (displaySettings.theme.mode && ntpSynced()) {
    const time_t local=second+60*offsetAt(second,displaySettings.selected[0]);
    localMinute=(local%86400)/60;
  }
  const int theme=themes::select(displaySettings.theme,localMinute);
  if (screenOutput::theme!=theme) {
    screenOutput::theme=theme;
    dirty=true;
  }
  if (displayRuntime.content() && calendarScreen::pageTick(now)) dirty = true;  // long lists turn a page
  static uint32_t scrollAt=0;
  // The radio page scrolls its titles in its own animation frames (only the middle band).
  const bool radioFrames=displayRuntime.content() && !localSettings::active && !singleShown() && page==modules::RADIO_PAGE &&
                         alarms::ringing()==alarms::NONE && !touchSearch::active() && !quickPanel::open && radioScreen::animating();
  const bool scrollRefresh=displayRuntime.content() && lcdText::scrolling && !radioFrames && uint32_t(now-scrollAt)>=50;
  if (scrollRefresh) scrollAt=now;
  const bool fullRefresh=dirty || scrollRefresh || (!localSettings::active && second != lastSecond);
  loopProfile::step(loopProfile::DATA);
  if (fullRefresh || (animate && uint32_t(now-animationAt)>= (displaySettings.animation.separator==2 ? 65 : 40)) ||
      (radioFrames && uint32_t(now-animationAt)>=100)) {
    animationAt=now;
    lastSecond = second;
    if(displayRuntime.screenOn){
      if(hwfx::active()||antiBurn::running){}
      else if(!fullRefresh && !radioFrames && !digitsMoving){  // only a separator breathes
        if(colonCache::breathing())colonCache::redraw(rowBuffer, now);  // nothing when a menu covers it
      }
      else draw(!fullRefresh);
    }
    else dirty=false;
  }
  loopProfile::step(loopProfile::DRAW);
  if(hwfx::active()&&displayRuntime.screenOn)hwfx::step();
  loopProfile::step(loopProfile::EFFECT);
  loopProfile::end();
  delay(10);
}
