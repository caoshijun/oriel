#include "board_preset.h"
#include <Arduino.h>
namespace boardPreset {
void begin() {
  // Hold the active-low amplifier off until audio initialization completes.
  if (board.amplifierEnablePin >= 0) {
    digitalWrite(board.amplifierEnablePin, HIGH);
    pinMode(board.amplifierEnablePin, OUTPUT);
  }
}
void enableAudio() {
  if (board.amplifierEnablePin >= 0) digitalWrite(board.amplifierEnablePin, LOW);
}
}
