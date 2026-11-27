// Spin coater firmware - Raspberry Pi Pico (RP2040) + SparkFun TMC6300 +
// EM3215 gimbal motor + 1.3" OLED/EC11 module, using SimpleFOC.
//
//   core 0: setup()/loop()   -> SimpleFOC motor loop + motion engine (never blocks)
//   core 1: setup1()/loop1() -> OLED UI, encoder, buttons, flash saves
#include <Arduino.h>
#include "config.h"
#include "motor_core.h"
#include "shared.h"
#include "storage.h"
#include "ui.h"

static PersistentData boot_data;
static volatile bool  core0_ready = false;

void setup() {
  Serial.begin(115200);
  sharedInit();
  storageLoad(boot_data);
  core0_ready = true;          // UI may start drawing while the motor initialises
  motorSetup(boot_data.settings);
  Serial.println("spin coater ready");
}

void loop() { motorLoop(); }

void setup1() {
  while (!core0_ready) tight_loop_contents();
  uiSetup(boot_data);
}

void loop1() { uiLoop(); }
