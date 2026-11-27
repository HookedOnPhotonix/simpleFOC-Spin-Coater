// Plain data types shared by the motor core, the UI core and storage.
// No Arduino dependencies: this file is also compiled by the host unit tests.
#pragma once
#include <stdint.h>

constexpr int MAX_RECIPE_STEPS = 8;
constexpr int NUM_RECIPES      = 5;

// One stage of a spin recipe: ramp from the previous RPM to `rpm` over
// `ramp_ds` tenths of a second, then hold for `hold_s` seconds.
struct RecipeStep {
  uint16_t rpm;
  uint16_t ramp_ds;   // ramp time, 0.1 s units (0 = as fast as max accel allows)
  uint16_t hold_s;    // hold time, seconds
};

// Recipe: spin up to start_rpm and wait for the user to press CONFIRM,
// then run each step in order, then decelerate to 0 over stop_ds.
struct Recipe {
  uint16_t   start_rpm;
  uint8_t    n_steps;
  uint8_t    _pad;
  uint16_t   stop_ds;   // final deceleration time, 0.1 s units
  RecipeStep steps[MAX_RECIPE_STEPS];
};

struct Settings {
  // --- motion limits ---
  // Defaults below are derived from the OT-EM3215D2450Y1R datasheet:
  // 8 magnet poles (4 pole pairs), 2000 rpm no-load @ 7.4 V (~270 rpm/V),
  // 0.8 A stall @ 7.4 V (~9 ohm line-line, ~4.6 ohm per phase).
  uint16_t max_rpm       = 1200;  // hard cap; ~1350 rpm is the no-load ceiling on 5 V
  uint16_t accel_rpm_s   = 300;   // default / maximum acceleration
  uint16_t move_rpm      = 30;    // speed for position-mode moves
  int8_t   direction     = 1;     // +1 / -1: flips spin and position direction
  uint8_t  pole_pairs    = 4;     // 8 magnet poles

  // --- open-loop voltage schedule (volts, phase amplitude) ---
  // V = v_spin_base + v_per_krpm * rpm/1000, capped at v_max.
  // Back-EMF needs ~rpm/468 V of phase amplitude, i.e. ~2.1 V per 1000 rpm.
  float    v_hold        = 0.8f;  // holding still in position mode (~0.17 A phase)
  float    v_spin_base   = 0.9f;  // voltage at very low speed
  float    v_per_krpm    = 1.8f;  // extra volts per 1000 RPM (back-EMF compensation)
  float    v_max         = 2.8f;  // ceiling. 5 V supply / sqrt(3) = 2.88 V with SVPWM

  // --- UI ---
  uint16_t knob_rpm_step = 10;    // RPM per encoder detent (x10 when turned fast)

  // --- closed loop (only used when an encoder is compiled in) ---
  float    home_rad      = 0.0f;  // absolute encoder angle defined as "home"
  uint8_t  home_valid    = 0;
};

// Values a user can pick for the position-mode jog increment (degrees per detent).
constexpr float JOG_STEPS_DEG[] = {0.1f, 0.5f, 1.0f, 5.0f, 15.0f, 45.0f, 90.0f};
constexpr int   NUM_JOG_STEPS   = sizeof(JOG_STEPS_DEG) / sizeof(JOG_STEPS_DEG[0]);

// ---------------------------------------------------------------------------
// Motion engine state reported to the UI.
enum class MotionState : uint8_t {
  Disabled,        // driver off, rotor coasting
  SpinRamp,        // constant-velocity mode, ramping to setpoint
  SpinSteady,      // constant-velocity mode, at setpoint
  RecipeToStart,   // recipe: ramping to start_rpm
  RecipeWaiting,   // recipe: at start_rpm, waiting for CONFIRM
  RecipeRamp,      // recipe: ramping to step rpm
  RecipeHold,      // recipe: holding step rpm
  Stopping,        // controlled deceleration to 0 (recipe end or user stop)
  PosHold,         // position mode, holding
  PosMoving,       // position mode, moving to target
};

inline const char* motionStateName(MotionState s) {
  switch (s) {
    case MotionState::Disabled:      return "OFF";
    case MotionState::SpinRamp:      return "RAMP";
    case MotionState::SpinSteady:    return "SPIN";
    case MotionState::RecipeToStart: return "TO START";
    case MotionState::RecipeWaiting: return "READY";
    case MotionState::RecipeRamp:    return "RAMP";
    case MotionState::RecipeHold:    return "HOLD";
    case MotionState::Stopping:      return "STOP";
    case MotionState::PosHold:       return "HOLD";
    case MotionState::PosMoving:     return "MOVE";
  }
  return "?";
}

inline bool isSpinning(MotionState s) {
  return s == MotionState::SpinRamp || s == MotionState::SpinSteady ||
         s == MotionState::RecipeToStart || s == MotionState::RecipeWaiting ||
         s == MotionState::RecipeRamp || s == MotionState::RecipeHold ||
         s == MotionState::Stopping;
}
inline bool isPositionMode(MotionState s) {
  return s == MotionState::PosHold || s == MotionState::PosMoving;
}

struct MotionStatus {
  MotionState state      = MotionState::Disabled;
  float  rpm             = 0;    // commanded (open loop) speed magnitude
  float  rpm_target      = 0;    // where the ramp is heading
  float  rpm_measured    = 0;    // from encoder (closed loop), else = rpm
  float  angle_deg       = 0;    // position relative to home, 0..360
  float  target_deg      = 0;    // position-mode target relative to home, 0..360
  bool   homed           = false;
  bool   has_encoder     = false;
  uint8_t step           = 0;    // recipe step index (0-based)
  uint8_t n_steps        = 0;
  float  phase_elapsed   = 0;    // seconds into current ramp/hold
  float  phase_duration  = 0;    // seconds the current ramp/hold lasts
  float  recipe_remaining = 0;   // seconds left in recipe (after start)
  float  volts           = 0;    // phase voltage being applied
  uint32_t loop_hz       = 0;    // FOC loop rate (diagnostics)
};
