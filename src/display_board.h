#pragma once
#include "hardware_profile.h"
#include <LovyanGFX.hpp>
#include "touch_gpio.h"
class Display : public lgfx::LGFX_Device {
#ifdef ORIEL_PANEL_ST7789
  lgfx::Panel_ST7789 panel;
#else
  lgfx::Panel_ILI9341 panel;
#endif
  lgfx::Bus_SPI bus;
  lgfx::Light_PWM light;
  TouchXpt2046Gpio touch;  // GPIO touch: VSPI belongs to the SD card
public:
  Display(){
    auto b=bus.config();b.spi_host=SPI2_HOST;b.spi_mode=0;b.freq_write=hardware::displayHz;
    b.pin_sclk=14;b.pin_mosi=13;b.pin_miso=hardware::displayMiso;b.pin_dc=2;bus.config(b);panel.setBus(&bus);
    auto p=panel.config();p.pin_cs=15;p.pin_rst=-1;p.panel_width=p.memory_width=240;p.panel_height=p.memory_height=320;
    // LovyanGFX false selects the MADCTL BGR bit, matching the public CYD2USB board profile.
    p.rgb_order=false;p.invert=hardware::inverted;panel.config(p);
    auto l=light.config();l.pin_bl=21;l.freq=44100;l.pwm_channel=7;light.config(l);panel.setLight(&light);
    auto t=touch.config();t.spi_host=-1;t.pin_sclk=25;t.pin_mosi=32;t.pin_miso=39;t.pin_cs=33;t.pin_int=36;t.freq=500000;t.bus_shared=false;touch.config(t);panel.setTouch(&touch);setPanel(&panel);
  }
};
