#pragma once
#include "types.h"

// Runs on core 0. motorSetup() must be called after sharedInit().
void motorSetup(const Settings& s);
void motorLoop();
