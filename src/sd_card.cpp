#include "sd_card.h"
#include "serial_log.h"
#include <SD.h>
#include <SPI.h>

namespace sdcard {
namespace {
SemaphoreHandle_t mutex = nullptr;
bool mounted = false;
uint32_t triedAt = 0;
bool tried = false;

SemaphoreHandle_t lockHandle() {
  if (!mutex) mutex = xSemaphoreCreateRecursiveMutex();
  return mutex;
}
const char *typeName(uint8_t type) {
  return type == CARD_MMC ? "MMC" : type == CARD_SD ? "SDSC" : type == CARD_SDHC ? "SDHC" : "none";
}
bool mount() {
  tried = true;
  triedAt = millis();
  // 20 MHz: well inside what SD cards accept over SPI; the bus belongs to the card alone.
  // MAX_OPEN files: each one keeps a 4 KB cache for as long as the card is mounted.
  if (!SD.begin(CS_PIN, SPI, 20000000, "/sd", MAX_OPEN)) {
    SD.end();
    return false;
  }
  if (SD.cardType() == CARD_NONE) {
    SD.end();
    return false;
  }
  return true;
}
}  // namespace

void (*release)() = nullptr;
void borrow() {
  Lock lock;
  if (release) release();
}
Lock::Lock() { xSemaphoreTakeRecursive(lockHandle(), portMAX_DELAY); }
Lock::~Lock() { xSemaphoreGiveRecursive(lockHandle()); }

bool begin() {
  Lock lock;
  mounted = mount();
  if (mounted)
    logOut.printf("SD_READY type=%s total=%uMB used=%uMB\n", typeName(SD.cardType()),
                  unsigned(SD.totalBytes() >> 20), unsigned(SD.usedBytes() >> 20));
  else
    logOut.println("SD_MISSING");
  return mounted;
}
bool ready() {
  Lock lock;
  if (mounted) return true;
  if (tried && uint32_t(millis() - triedAt) < 3000) return false;
  mounted = mount();
  if (mounted) logOut.printf("SD_READY type=%s (inserted)\n", typeName(SD.cardType()));
  return mounted;
}
void failed() {
  Lock lock;
  if (!mounted) return;
  SD.end();
  mounted = false;
  tried = true;
  triedAt = millis();
  logOut.println("SD_LOST");
}
fs::FS &fs() { return SD; }

Status status() {
  Lock lock;
  Status s;
  if (!ready()) return s;
  s.present = true;
  s.type = typeName(SD.cardType());
  s.total = SD.totalBytes();
  s.used = SD.usedBytes();
  return s;
}

}  // namespace sdcard
