#pragma once
#include "storage.h"

// Runs on core 1. `data` was loaded from flash by core 0 before start-up.
void uiSetup(const PersistentData& data);
void uiLoop();
