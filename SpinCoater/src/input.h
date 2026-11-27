// EC11 encoder + three keys (encoder push, BACK, CONFIRM). Runs on core 1;
// the encoder interrupt is attached from core 1 so it never disturbs the
// motor loop on core 0.
#pragma once
#include <stdint.h>

enum KeyBits : uint8_t {
  KEY_PUSH    = 1 << 0,
  KEY_BACK    = 1 << 1,
  KEY_CONFIRM = 1 << 2,
};

struct InputEvents {
  int16_t detents = 0;     // + clockwise, - counter-clockwise
  bool    fast    = false; // knob being turned quickly (for value acceleration)
  uint8_t pressed = 0;     // short presses (fired on release)
  uint8_t held    = 0;     // long presses (fired once, while still held)
  bool any() const { return detents || pressed || held; }
};

void        inputBegin();
InputEvents inputPoll();   // call every loop; returns events since last call
