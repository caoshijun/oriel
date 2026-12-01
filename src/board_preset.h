#pragma once
// The board, fixed when the firmware is built (one firmware per board and screen):
//   CYD      RGB LED red on GPIO4, light sensor (LDR) on ADC34, no amplifier switch
//   E32R28T  RGB LED red on GPIO22, amplifier enabled by GPIO4 low, ADC34 reads the battery
// Built with ORIEL_BOARD_E32R28T for the E32R28T; the CYD otherwise.
namespace boardPreset {
struct Profile { const char *id; const char *name; int redPin; int amplifierEnablePin; bool lightSensor; };
#ifdef ORIEL_BOARD_E32R28T
constexpr Profile board{"e32r28t", "E32R28T", 22, 4, false};
#else
constexpr Profile board{"cyd", "CYD", 4, -1, true};
#endif
inline const Profile &current() { return board; }
void begin();
void enableAudio();
}
