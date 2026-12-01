#pragma once
// XPT2046 touch read over plain GPIOs (software SPI), so the touch controller no longer needs
// the VSPI peripheral: the SD card slot (GPIO18/19/23, CS 5) uses it instead, with no switching.
// LovyanGFX's own software path toggles the clock as fast as the GPIOs allow, beyond the
// XPT2046's 2.5 MHz limit; this one runs at about 500 kHz (one read is ~1 ms, and only while
// the screen is touched: the IRQ pin is checked first). Data parsing is LovyanGFX's.
#include <LovyanGFX.hpp>
#include <algorithm>

class TouchXpt2046Gpio : public lgfx::Touch_XPT2046 {
 public:
  uint_fast8_t getTouchRaw(lgfx::touch_point_t *tp, uint_fast8_t count) override {
    if (!_inited || count == 0) return 0;
    tp->size = 0;
    if (_cfg.pin_int >= 0 && lgfx::gpio_in(_cfg.pin_int)) return 0;  // not touched
    uint8_t data[57];
    memset(data, 0, 8);
    data[0] = 0x91; data[2] = 0xB1; data[4] = 0xD1; data[6] = 0xC1;
    memcpy(&data[8], data, 8);
    memcpy(&data[16], data, 16);
    memcpy(&data[32], data, 24);
    data[56] = 0x80;  // last: power off
    lgfx::gpio_lo(_cfg.pin_cs);
    transfer(data, sizeof(data));
    lgfx::gpio_hi(_cfg.pin_cs);
    size_t ix = 0, iy = 0, iz = 0;
    uint_fast16_t xt[7], yt[7], zt[7];
    for (size_t j = 0; j < 7; ++j) {
      const uint8_t *d = &data[j * 8];
      const int x = (d[5] << 8 | d[6]) >> 3, y = (d[1] << 8 | d[2]) >> 3;
      const int z = 0x3200 + y - x + (((d[3] << 8 | d[4]) - (d[7] << 8 | d[8])) >> 1);
      if (x > 128 && x <= 3968) xt[ix++] = x;
      if (y > 128 && y <= 3968) yt[iy++] = y;
      if (z > 0) zt[iz++] = z;
    }
    if (ix < 3 || iy < 3 || iz < 3) return 0;
    std::sort(xt, xt + ix); std::sort(yt, yt + iy); std::sort(zt, zt + iz);
    tp->x = xt[ix >> 1];
    tp->y = yt[iy >> 1];
    tp->size = zt[iz >> 1] >> 8;
    return tp->size ? 1 : 0;
  }

 private:
  void transfer(uint8_t *data, size_t len) {
    const int sclk = _cfg.pin_sclk, miso = _cfg.pin_miso, mosi = _cfg.pin_mosi;
    for (size_t i = 0; i < len; ++i) {
      uint8_t out = data[i], in = 0;
      for (uint8_t mask = 0x80; mask; mask >>= 1) {
        lgfx::gpio_lo(sclk);  // the XPT2046 shifts its output on this edge
        if (out & mask) lgfx::gpio_hi(mosi); else lgfx::gpio_lo(mosi);
        delayMicroseconds(1);
        lgfx::gpio_hi(sclk);  // it samples DIN here; DOUT has been stable for 1 us
        if (lgfx::gpio_in(miso)) in |= mask;
        delayMicroseconds(1);
      }
      data[i] = in;
    }
    lgfx::gpio_lo(sclk);
  }
};
