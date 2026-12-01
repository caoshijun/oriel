#pragma once
// Log output: the serial port and a ring in RAM that the web page shows (System > Log).
// Every log line in src/ is printed through logOut (a Print); the USB setup / screen
// capture protocol replies ("ORIEL {...}", pixel data) stay on Serial only.
// Lines in the ring start with the uptime, [hh:mm:ss]. The ring size is a setting (NVS
// "cyd" "logBytes", 512 B - 16 KB, 1 KB by default); a new size starts an empty ring.
#include <Arduino.h>
namespace serialLog {
constexpr uint32_t DEFAULT_BYTES = 1024, MIN_BYTES = 512, MAX_BYTES = 16384;
void begin(uint32_t bytes);     // allocates the ring (bytes clamped to the range above)
bool resize(uint32_t bytes);    // a new, empty ring; false when the memory is not there
uint32_t size();
// Copies what was logged from sequence number `from` on (bytes since boot), at most `max`
// bytes. Returns the number copied; first = where the copy starts (later than `from` when
// that part was overwritten), next = the sequence number after the copy.
size_t read(uint64_t from, char *out, size_t max, uint64_t &first, uint64_t &next);
// While true (a USB screenshot streams), log lines go to the ring only, not to the port, so
// that none lands in the middle of a screen line.
extern volatile bool quiet;
class Tee : public Print {
 public:
  size_t write(uint8_t c) override;
  size_t write(const uint8_t *data, size_t length) override;
};
}  // namespace serialLog
extern serialLog::Tee logOut;
// Performance lines (RADIO_STAT, MUSIC_STAT, RADIO_SLOW_PASS, CPU_TASKS, LOOP_SLOW, HWFX,
// TLS_HEAP): off unless built with -DORIEL_PERF_LOG=1. Events (AUDIO_LATE, RADIO_REBUFFER,
// errors, ...) are always logged.
#ifndef ORIEL_PERF_LOG
#define ORIEL_PERF_LOG 0
#endif
#define PERF_LOG(...) do { if (ORIEL_PERF_LOG) logOut.printf(__VA_ARGS__); } while (0)
