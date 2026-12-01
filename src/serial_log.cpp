#include "serial_log.h"
#include <freertos/FreeRTOS.h>

serialLog::Tee logOut;

namespace serialLog {
volatile bool quiet = false;
namespace {
portMUX_TYPE lock = portMUX_INITIALIZER_UNLOCKED;
char *ring = nullptr;
uint32_t capacity = 0;
uint64_t written = 0;  // bytes ever put into the ring (its head is written % capacity)
bool lineStart = true;

void put(const char *data, size_t length) {  // under the lock
  for (size_t i = 0; i < length; ++i) {
    ring[written % capacity] = data[i];
    ++written;
  }
}
void append(const uint8_t *data, size_t length) {
  if (!ring || !length) return;
  char stamp[16];
  int stampLength = 0;
  const uint32_t seconds = millis() / 1000;
  stampLength = snprintf(stamp, sizeof(stamp), "[%02lu:%02lu:%02lu] ", (unsigned long)(seconds / 3600),
                         (unsigned long)(seconds / 60 % 60), (unsigned long)(seconds % 60));
  portENTER_CRITICAL(&lock);
  if (ring) {
    size_t start = 0;
    for (size_t i = 0; i < length; ++i) {
      if (lineStart && data[i] != '\n' && data[i] != '\r') {
        put(reinterpret_cast<const char *>(data) + start, i - start);
        put(stamp, stampLength);
        start = i;
        lineStart = false;
      }
      if (data[i] == '\n') lineStart = true;
    }
    put(reinterpret_cast<const char *>(data) + start, length - start);
  }
  portEXIT_CRITICAL(&lock);
}
}  // namespace

void begin(uint32_t bytes) { resize(bytes); }
bool resize(uint32_t bytes) {
  bytes = constrain(bytes, MIN_BYTES, MAX_BYTES);
  char *next = static_cast<char *>(malloc(bytes));
  if (!next) return false;
  portENTER_CRITICAL(&lock);
  char *old = ring;
  ring = next;
  capacity = bytes;
  written = 0;
  lineStart = true;
  portEXIT_CRITICAL(&lock);
  free(old);
  return true;
}
uint32_t size() { return capacity; }
size_t read(uint64_t from, char *out, size_t max, uint64_t &first, uint64_t &next) {
  portENTER_CRITICAL(&lock);
  const uint64_t oldest = written > capacity ? written - capacity : 0;
  if (from < oldest || from > written) from = oldest;
  size_t n = size_t(min<uint64_t>(written - from, max));
  for (size_t i = 0; i < n; ++i) out[i] = ring[(from + i) % capacity];
  first = from;
  next = from + n;
  portEXIT_CRITICAL(&lock);
  return n;
}
size_t Tee::write(uint8_t c) {
  append(&c, 1);
  return quiet ? 1 : Serial.write(c);
}
size_t Tee::write(const uint8_t *data, size_t length) {
  append(data, length);
  return quiet ? length : Serial.write(data, length);
}
}  // namespace serialLog
