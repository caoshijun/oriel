#pragma once
#include "serial_log.h"
// Byte stream stored in executable-only IRAM when available. Never pass its address to
// byte-oriented libraries: all IRAM accesses below are aligned 32-bit loads and stores.
#include <Arduino.h>
#include <esp_heap_caps.h>
#include <soc/soc_memory_types.h>

namespace radio {
class RingStorage {
  uint8_t *memory_ = nullptr;
  size_t size_ = 0;
  bool iram_ = false;
  portMUX_TYPE lock_ = portMUX_INITIALIZER_UNLOCKED;
 public:
  ~RingStorage() { free(memory_); }
  bool begin() {
    // 48 KB when IRAM has it (the IDF build leaves ~80 KB of it free, largest block ~50 KB):
    // 3 s of a 128 kbit/s stream, 6 s at 64 kbit/s. That memory serves nothing else.
    for (size_t n : {size_t(49152), size_t(40960), size_t(32768), size_t(24576), size_t(16384), size_t(8192)}) {
      void *p = heap_caps_malloc(n, MALLOC_CAP_EXEC | MALLOC_CAP_32BIT | MALLOC_CAP_INTERNAL);
      // Avoid consuming D/IRAM, which can also serve ordinary allocations.
      if (p && esp_ptr_in_iram(p)) { memory_ = static_cast<uint8_t *>(p); size_ = n; iram_ = true; break; }
      free(p);
    }
    if (!memory_) for (size_t n : {size_t(16384), size_t(12288), size_t(8192)}) {
      memory_ = static_cast<uint8_t *>(malloc(n));
      if (memory_) { size_ = n; break; }
    }
    logOut.printf("RADIO_RING region=%s size=%u iram_free=%u iram_largest=%u\n", iram_ ? "iram" : "dram",
                  unsigned(size_), unsigned(heap_caps_get_free_size(MALLOC_CAP_EXEC | MALLOC_CAP_32BIT)),
                  unsigned(heap_caps_get_largest_free_block(MALLOC_CAP_EXEC | MALLOC_CAP_32BIT)));
    return memory_ != nullptr;
  }
  size_t size() const { return size_; }
  void write(size_t offset, const uint8_t *source, size_t length) {
    if (!iram_) { memcpy(memory_ + offset, source, length); return; }
    // Producer and consumer can touch different bytes in the same word at once.
    // Lock only small batches, so neither core is held off for a long copy.
    while (length) {
      const size_t batch = min(length, size_t(128));
      portENTER_CRITICAL(&lock_);
      size_t end = offset + batch;
      while (offset < end) {
        const size_t index = offset / 4, shift = (offset & 3) * 8;
        volatile uint32_t *word = reinterpret_cast<volatile uint32_t *>(memory_) + index;
        uint32_t value = *word;
        value = (value & ~(uint32_t(255) << shift)) | (uint32_t(*source++) << shift);
        *word = value;
        ++offset;
      }
      portEXIT_CRITICAL(&lock_);
      length -= batch;
    }
  }
  void read(size_t offset, uint8_t *destination, size_t length) {
    if (!iram_) { memcpy(destination, memory_ + offset, length); return; }
    while (length) {
      const size_t batch = min(length, size_t(128));
      portENTER_CRITICAL(&lock_);
      for (size_t i = 0; i < batch; ++i, ++offset) {
        const volatile uint32_t *word = reinterpret_cast<const volatile uint32_t *>(memory_) + offset / 4;
        *destination++ = uint8_t(*word >> ((offset & 3) * 8));
      }
      portEXIT_CRITICAL(&lock_);
      length -= batch;
    }
  }
};
}
