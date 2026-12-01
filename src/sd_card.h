#pragma once
// The SD card slot (VSPI: SCK 18, MISO 19, MOSI 23, CS 5). It stays mounted once found; when
// it is missing or an access fails, the next use tries again (at most every 3 seconds), so a
// card inserted later is picked up without a restart. Every user takes the lock: web
// handlers run on the main loop, the music player in its own task.
#include <Arduino.h>
#include <FS.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include "sd_path.h"

namespace sdcard {
constexpr int CS_PIN = 5;
// Files open at the same time. Each keeps a 4 KB cache for as long as the card is mounted, and a
// station needs that memory, so there is one. The MP3 player keeps its file open while it
// plays; anything else that opens a file calls borrow() first (under Lock), which has the
// player close it (it opens it again at its next read). Directories do not count.
constexpr uint8_t MAX_OPEN = 1;

class Lock {
 public:
  Lock();
  ~Lock();
  Lock(const Lock &) = delete;
  Lock &operator=(const Lock &) = delete;
};

// Mounts the card at boot (and logs SD_READY / SD_MISSING).
bool begin();
// Frees the open-file slot (the MP3 player's file). Call under Lock, before opening a file.
void borrow();
// Set by the MP3 player while it holds the slot: closes its file.
extern void (*release)();
// True when the card is mounted, trying to mount it again if it was not.
bool ready();
// An access failed (card removed?): unmount, so the next ready() mounts it again.
void failed();
fs::FS &fs();

struct Status {
  bool present = false;
  const char *type = "none";
  uint64_t total = 0, used = 0;
};
Status status();

}  // namespace sdcard
