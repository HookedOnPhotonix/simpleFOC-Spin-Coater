// Motion engine: speed ramps, recipe sequencing and position trajectories.
//
// Pure C++ (no Arduino / SimpleFOC). It is fed the measured/estimated shaft
// angle every tick and produces a setpoint for the motor layer. Runs on the
// motor core at ~1 kHz.
#pragma once
#include "types.h"

struct MotionOutput {
  bool  enabled          = false;  // driver should be on
  bool  position_control = false;  // true: angle target, false: velocity target
  float velocity_rad_s   = 0;      // signed shaft velocity (velocity control)
  float angle_rad        = 0;      // absolute shaft angle target (position control)
  float profile_vel_rad_s = 0;     // trajectory velocity (position control, for limits)
  float volts            = 0;      // phase voltage amplitude to use (open loop)
};

class MotionEngine {
 public:
  void configure(const Settings& s, bool has_encoder);

  // ---- commands (all return false if rejected in the current state) ----
  void coast();                          // driver off immediately (E-stop)
  void stop();                           // controlled deceleration, then off
  bool setSpin(float rpm);               // constant velocity mode / new setpoint
  bool startRecipe(const Recipe& r);     // ramp to start_rpm and wait
  bool recipeGo();                       // CONFIRM pressed: begin the steps
  bool enterPosition();                  // hold at the current angle
  bool moveRelative(float deg);          // jog
  bool moveAbsolute(float deg);          // relative to home; needs homed()
  bool setHome();                        // current position becomes 0 deg

  // ---- periodic update ----
  // dt: seconds since last call. shaft_angle_rad: the motor's current shaft
  // angle (open-loop estimate or encoder reading).
  void update(float dt, float shaft_angle_rad);

  const MotionOutput& output() const { return out_; }
  MotionStatus status() const;
  bool homed() const { return homed_; }
  float homeRad() const { return home_rad_; }
  void restoreHome(float home_rad) { home_rad_ = home_rad; homed_ = true; }

  static float rpmToRad(float rpm) { return rpm * 0.10471975512f; }  // 2*pi/60
  static float radToRpm(float r)   { return r * 9.54929658551f; }

 private:
  void  rampTowards(float dt);
  float clampRpm(float rpm) const;
  float voltsFor(float rpm) const;
  void  beginRecipeStep(uint8_t idx);
  void  beginStop(float decel_rpm_s);
  float recipeRemaining() const;

  Settings s_;
  bool  has_encoder_ = false;
  MotionState state_ = MotionState::Disabled;

  // velocity ramp
  float rpm_        = 0;   // current commanded speed (magnitude, >=0)
  float rpm_target_ = 0;
  float accel_      = 400; // rpm/s used by the active ramp

  // recipe
  Recipe recipe_{};
  uint8_t step_ = 0;
  float phase_t_ = 0, phase_dur_ = 0;

  // position (shaft radians)
  float shaft_ = 0;        // last reported shaft angle
  float pos_ = 0;          // trajectory position
  float pos_vel_ = 0;      // trajectory velocity (rad/s, signed)
  float pos_target_ = 0;
  float home_rad_ = 0;
  bool  homed_ = false;

  MotionOutput out_;
};

// Total recipe time (s) from pressing CONFIRM to stopped, taking the
// acceleration limit into account.
float recipeDurationS(const Recipe& r, uint16_t accel_rpm_s, uint16_t max_rpm);
// Time a ramp of `delta_rpm` takes given requested time and accel limit.
float rampTimeS(float delta_rpm, float requested_s, float accel_rpm_s);
