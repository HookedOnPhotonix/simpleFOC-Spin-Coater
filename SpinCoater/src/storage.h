// Settings + recipes persisted to flash through the arduino-pico EEPROM
// emulation. Saving erases a flash sector, which pauses the *other* core for a
// few tens of ms - so the UI only saves while the motor is not spinning.
#pragma once
#include "types.h"

struct PersistentData {
  Settings settings;
  Recipe   recipes[NUM_RECIPES];
};

void storageLoad(PersistentData& d);         // falls back to defaults if invalid
bool storageSave(const PersistentData& d);
void storageDefaults(PersistentData& d);
