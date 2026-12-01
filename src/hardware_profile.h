#pragma once
#include <Arduino.h>
#include "board_preset.h"
#include <ArduinoJson.h>
namespace hardware {
// The firmware's board and screen: cyd_ili9341, cyd_st7789, e32r28t_ili9341, e32r28t_st7789.
#ifdef ORIEL_PANEL_ST7789
static constexpr const char *controller="ST7789";
static constexpr int displayMiso=12;
static constexpr bool st7789=true;
#else
static constexpr const char *controller="ILI9341";
static constexpr int displayMiso=-1;
static constexpr bool st7789=false;
#endif
#ifdef ORIEL_BOARD_E32R28T
static constexpr const char *profile=st7789?"e32r28t_st7789":"e32r28t_ili9341";
#else
static constexpr const char *profile=st7789?"cyd_st7789":"cyd_ili9341";
#endif
static constexpr uint32_t displayHz=40000000;
static constexpr bool inverted=false;
inline void describe(JsonObject object){const auto &b=boardPreset::current();object["board"]=b.id;object["boardName"]=b.name;object["hasLightSensor"]=b.lightSensor;object["redPin"]=b.redPin;object["amplifierEnablePin"]=b.amplifierEnablePin;object["audioPin"]=26;object["profile"]=profile;object["controller"]=controller;object["width"]=320;object["height"]=240;object["spiHz"]=displayHz;object["inverted"]=inverted;object["colorOrder"]="BGR";object["touch"]="XPT2046";object["touchCalibration"]=st7789?"CYD public ranges; ST7789 orientation":"CYD affine default";}
}
