#include "input.h"
#include <Arduino.h>
#include "config.h"

namespace {
volatile int32_t enc_count = 0;
volatile uint8_t enc_state = 0;

// Quadrature transition table: index = (prev<<2)|curr, value = -1/0/+1.
const int8_t kQuad[16] = {0, -1, 1, 0, 1, 0, 0, -1, -1, 0, 0, 1, 0, 1, -1, 0};

void encoderIsr() {
  uint8_t s = (digitalRead(PIN_ENC_A) << 1) | digitalRead(PIN_ENC_B);
  enc_count += kQuad[(enc_state << 2) | s];
  enc_state = s;
}

struct Key {
  uint8_t  pin;
  uint8_t  bit;
  bool     stable = false;    // debounced "pressed"
  bool     raw = false;
  uint32_t changed_ms = 0;
  uint32_t down_ms = 0;
  bool     long_fired = false;
};

Key keys[] = {{PIN_ENC_PUSH, KEY_PUSH}, {PIN_KEY_BACK, KEY_BACK}, {PIN_KEY_CONFIRM, KEY_CONFIRM}};

constexpr uint32_t kDebounceMs = 20;
constexpr uint32_t kLongMs     = 800;

int32_t  last_detent_count = 0;
uint32_t last_detent_ms = 0;
}  // namespace

void inputBegin() {
  pinMode(PIN_ENC_A, INPUT_PULLUP);
  pinMode(PIN_ENC_B, INPUT_PULLUP);
  for (auto& k : keys) pinMode(k.pin, INPUT_PULLUP);
  enc_state = (digitalRead(PIN_ENC_A) << 1) | digitalRead(PIN_ENC_B);
  attachInterrupt(digitalPinToInterrupt(PIN_ENC_A), encoderIsr, CHANGE);
  attachInterrupt(digitalPinToInterrupt(PIN_ENC_B), encoderIsr, CHANGE);
}

InputEvents inputPoll() {
  InputEvents ev;
  const uint32_t now = millis();

  // --- encoder ---
  noInterrupts();
  int32_t count = enc_count;
  interrupts();
  int32_t detents = (count - last_detent_count) / ENC_STEPS_PER_DETENT;
  if (detents) {
    last_detent_count += detents * ENC_STEPS_PER_DETENT;
    ev.fast = (now - last_detent_ms) < 40;
    last_detent_ms = now;
    ev.detents = ENC_REVERSE ? -detents : detents;
  }

  // --- keys (active low) ---
  for (auto& k : keys) {
    bool r = digitalRead(k.pin) == LOW;
    if (r != k.raw) { k.raw = r; k.changed_ms = now; }
    if (k.raw != k.stable && now - k.changed_ms >= kDebounceMs) {
      k.stable = k.raw;
      if (k.stable) {
        k.down_ms = now;
        k.long_fired = false;
      } else if (!k.long_fired) {
        ev.pressed |= k.bit;
      }
    }
    if (k.stable && !k.long_fired && now - k.down_ms >= kLongMs) {
      k.long_fired = true;
      ev.held |= k.bit;
    }
  }
  return ev;
}
