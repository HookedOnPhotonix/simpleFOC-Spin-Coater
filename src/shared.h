// Communication between the UI core (core 1) and the motor core (core 0).
//   UI -> motor : Command queue (pico-sdk queue_t, multicore safe, non-blocking)
//   motor -> UI : SharedStatus snapshot guarded by a critical section
#pragma once
#include "types.h"

enum class CmdType : uint8_t {
  Coast,          // driver off now (E-stop)
  Stop,           // controlled decel then off
  Spin,           // value = rpm
  StartRecipe,    // recipe
  RecipeGo,       // CONFIRM pressed in recipe wait
  EnterPosition,
  MoveRel,        // value = degrees
  MoveAbs,        // value = degrees from home
  SetHome,
  ApplySettings,  // settings
  ClearFault,
};

struct Command {
  CmdType  type  = CmdType::Coast;
  float    value = 0;
  Recipe   recipe{};
  Settings settings{};
};

struct SharedStatus {
  MotionStatus m;
  bool     driver_fault = false;   // TMC6300 DIAG went high
  bool     encoder_ok   = false;   // closed loop calibrated and in use
  float    home_rad     = 0;       // for persisting home with an encoder
  float    shunt_ma     = 0;       // rough low-side shunt current
  uint32_t seq          = 0;       // increments every publish
};

void sharedInit();
bool sendCommand(const Command& c);          // UI core; false if queue full
bool sendSimple(CmdType t, float value = 0); // UI core
bool receiveCommand(Command& c);             // motor core; non-blocking
void publishStatus(const SharedStatus& s);   // motor core
SharedStatus readStatus();                   // UI core
