#include "storage.h"
#include <EEPROM.h>
#include <string.h>

namespace {
constexpr uint32_t kMagic   = 0x53504E43;  // "SPNC"
constexpr uint16_t kVersion = 1;

struct Blob {
  uint32_t magic;
  uint16_t version;
  uint16_t size;
  PersistentData data;
  uint32_t crc;
};
static_assert(sizeof(Blob) <= 4096, "EEPROM emulation is limited to 4 KB");

uint32_t crc32(const uint8_t* p, size_t n) {
  uint32_t c = 0xFFFFFFFF;
  while (n--) {
    c ^= *p++;
    for (int k = 0; k < 8; k++) c = (c >> 1) ^ (0xEDB88320 & (0u - (c & 1)));
  }
  return ~c;
}

bool begun = false;
void begin() {
  if (!begun) { EEPROM.begin(sizeof(Blob)); begun = true; }
}
}  // namespace

void storageDefaults(PersistentData& d) {
  d.settings = Settings{};
  memset(d.recipes, 0, sizeof(d.recipes));
  // Example recipes - edit on the device.
  // R1: classic two-stage coat: spread at 500, spin at 1000 for 30 s.
  d.recipes[0].start_rpm = 0;
  d.recipes[0].n_steps = 2;
  d.recipes[0].stop_ds = 30;
  d.recipes[0].steps[0] = {500, 20, 10};
  d.recipes[0].steps[1] = {1000, 30, 30};
  // R2: dispense at 300 rpm, then 800 for 45 s, 1100 for 15 s.
  d.recipes[1].start_rpm = 300;
  d.recipes[1].n_steps = 2;
  d.recipes[1].stop_ds = 40;
  d.recipes[1].steps[0] = {800, 20, 45};
  d.recipes[1].steps[1] = {1100, 15, 15};
  for (int i = 2; i < NUM_RECIPES; i++) {
    d.recipes[i].start_rpm = 0;
    d.recipes[i].n_steps = 1;
    d.recipes[i].stop_ds = 30;
    d.recipes[i].steps[0] = {500, 20, 30};
  }
}

void storageLoad(PersistentData& d) {
  begin();
  Blob b;
  EEPROM.get(0, b);
  if (b.magic == kMagic && b.version == kVersion && b.size == sizeof(PersistentData) &&
      b.crc == crc32(reinterpret_cast<const uint8_t*>(&b.data), sizeof(b.data))) {
    d = b.data;
    // sanitize
    for (auto& r : d.recipes)
      if (r.n_steps > MAX_RECIPE_STEPS) r.n_steps = MAX_RECIPE_STEPS;
    if (d.settings.pole_pairs == 0) d.settings.pole_pairs = 4;
    return;
  }
  storageDefaults(d);
}

bool storageSave(const PersistentData& d) {
  begin();
  Blob b;
  b.magic = kMagic;
  b.version = kVersion;
  b.size = sizeof(PersistentData);
  b.data = d;
  b.crc = crc32(reinterpret_cast<const uint8_t*>(&b.data), sizeof(b.data));
  EEPROM.put(0, b);
  return EEPROM.commit();
}
