#include "motion.h"
#include <math.h>

namespace {
constexpr float kTwoPi = 6.28318530718f;
constexpr float kPi    = 3.14159265359f;

float wrapTwoPi(float a) {
  a = fmodf(a, kTwoPi);
  return a < 0 ? a + kTwoPi : a;
}
float wrapPi(float a) {  // -> (-pi, pi]
  a = wrapTwoPi(a);
  return a > kPi ? a - kTwoPi : a;
}
float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }
float degToRad(float d) { return d * (kPi / 180.0f); }
float radToDeg(float r) { return r * (180.0f / kPi); }
}  // namespace

// ---------------------------------------------------------------------------
float rampTimeS(float delta_rpm, float requested_s, float accel_rpm_s) {
  float min_s = accel_rpm_s > 0 ? fabsf(delta_rpm) / accel_rpm_s : 0;
  return requested_s > min_s ? requested_s : min_s;
}

float recipeDurationS(const Recipe& r, uint16_t accel_rpm_s, uint16_t max_rpm) {
  float t = 0;
  float prev = r.start_rpm > max_rpm ? max_rpm : r.start_rpm;
  for (int i = 0; i < r.n_steps && i < MAX_RECIPE_STEPS; i++) {
    float rpm = r.steps[i].rpm > max_rpm ? max_rpm : r.steps[i].rpm;
    t += rampTimeS(rpm - prev, r.steps[i].ramp_ds * 0.1f, accel_rpm_s);
    t += r.steps[i].hold_s;
    prev = rpm;
  }
  t += rampTimeS(prev, r.stop_ds * 0.1f, accel_rpm_s);
  return t;
}

// ---------------------------------------------------------------------------
void MotionEngine::configure(const Settings& s, bool has_encoder) {
  s_ = s;
  has_encoder_ = has_encoder;
  if (has_encoder_ && s_.home_valid) { home_rad_ = s_.home_rad; homed_ = true; }
  // New limits apply immediately to an active setpoint.
  rpm_target_ = clampRpm(rpm_target_);
}

float MotionEngine::clampRpm(float rpm) const {
  return clampf(rpm, 0.0f, (float)s_.max_rpm);
}

float MotionEngine::voltsFor(float rpm) const {
  return clampf(s_.v_spin_base + s_.v_per_krpm * rpm * 0.001f, 0.0f, s_.v_max);
}

void MotionEngine::coast() {
  state_ = MotionState::Disabled;
  rpm_ = rpm_target_ = 0;
  pos_vel_ = 0;
  // Without an encoder the rotor is free to turn while coasting, so the
  // open-loop angle estimate (and therefore home) is no longer trustworthy.
  if (!has_encoder_) homed_ = false;
}

void MotionEngine::beginStop(float decel_rpm_s) {
  if (state_ == MotionState::Disabled) return;
  if (isPositionMode(state_)) {   // nothing to decelerate: just release
    coast();
    return;
  }
  accel_ = decel_rpm_s > 1 ? decel_rpm_s : 1;
  rpm_target_ = 0;
  phase_t_ = 0;
  phase_dur_ = rpm_ / accel_;
  state_ = MotionState::Stopping;
}

void MotionEngine::stop() { beginStop(s_.accel_rpm_s); }

bool MotionEngine::setSpin(float rpm) {
  // Allowed from idle, from plain spinning, or to override a recipe.
  if (isPositionMode(state_) && fabsf(pos_vel_) > 0.01f) return false;  // mid-move
  rpm_target_ = clampRpm(rpm);
  accel_ = s_.accel_rpm_s;
  state_ = MotionState::SpinRamp;
  return true;
}

bool MotionEngine::startRecipe(const Recipe& r) {
  if (isPositionMode(state_) && fabsf(pos_vel_) > 0.01f) return false;
  recipe_ = r;
  if (recipe_.n_steps > MAX_RECIPE_STEPS) recipe_.n_steps = MAX_RECIPE_STEPS;
  step_ = 0;
  rpm_target_ = clampRpm(r.start_rpm);
  accel_ = s_.accel_rpm_s;
  state_ = MotionState::RecipeToStart;
  return true;
}

bool MotionEngine::recipeGo() {
  // Allow pressing GO while still ramping to the start speed.
  if (state_ != MotionState::RecipeWaiting && state_ != MotionState::RecipeToStart) return false;
  if (recipe_.n_steps == 0) {          // no steps: go straight to the stop ramp
    float t = rampTimeS(rpm_, recipe_.stop_ds * 0.1f, s_.accel_rpm_s);
    beginStop(t > 0 ? rpm_ / t : s_.accel_rpm_s);
    return true;
  }
  beginRecipeStep(0);
  return true;
}

void MotionEngine::beginRecipeStep(uint8_t idx) {
  step_ = idx;
  const RecipeStep& st = recipe_.steps[idx];
  rpm_target_ = clampRpm(st.rpm);
  float dur = rampTimeS(rpm_target_ - rpm_, st.ramp_ds * 0.1f, s_.accel_rpm_s);
  accel_ = dur > 0 ? fabsf(rpm_target_ - rpm_) / dur : s_.accel_rpm_s;
  if (accel_ < 0.01f) accel_ = 0.01f;   // zero-delta step: avoid divide-by-zero later
  phase_t_ = 0;
  phase_dur_ = dur;
  state_ = MotionState::RecipeRamp;
}

bool MotionEngine::enterPosition() {
  if (isPositionMode(state_)) return true;
  if (rpm_ > 1.0f) return false;      // must be stopped first
  rpm_ = rpm_target_ = 0;
  pos_ = pos_target_ = shaft_;
  pos_vel_ = 0;
  state_ = MotionState::PosHold;
  return true;
}

bool MotionEngine::moveRelative(float deg) {
  if (!isPositionMode(state_) && !enterPosition()) return false;
  pos_target_ += s_.direction * degToRad(deg);
  state_ = MotionState::PosMoving;
  return true;
}

bool MotionEngine::moveAbsolute(float deg) {
  if (!homed_) return false;
  if (!isPositionMode(state_) && !enterPosition()) return false;
  // Desired shaft angle (mod 2pi); take the shortest way round from the
  // current target.
  float desired = home_rad_ + s_.direction * degToRad(deg);
  pos_target_ += wrapPi(desired - pos_target_);
  state_ = MotionState::PosMoving;
  return true;
}

bool MotionEngine::setHome() {
  if (!isPositionMode(state_) && !enterPosition()) return false;
  home_rad_ = wrapTwoPi(pos_target_);
  homed_ = true;
  return true;
}

// ---------------------------------------------------------------------------
void MotionEngine::rampTowards(float dt) {
  float step = accel_ * dt;
  if (rpm_ < rpm_target_) rpm_ = (rpm_ + step > rpm_target_) ? rpm_target_ : rpm_ + step;
  else if (rpm_ > rpm_target_) rpm_ = (rpm_ - step < rpm_target_) ? rpm_target_ : rpm_ - step;
}

void MotionEngine::update(float dt, float shaft_angle_rad) {
  shaft_ = shaft_angle_rad;
  if (dt <= 0) dt = 0;
  if (dt > 0.1f) dt = 0.1f;   // guard against a stalled caller

  switch (state_) {
    case MotionState::Disabled:
      break;

    case MotionState::SpinRamp:
    case MotionState::SpinSteady:
      rampTowards(dt);
      state_ = (rpm_ == rpm_target_) ? MotionState::SpinSteady : MotionState::SpinRamp;
      break;

    case MotionState::RecipeToStart:
      rampTowards(dt);
      if (rpm_ == rpm_target_) state_ = MotionState::RecipeWaiting;
      break;

    case MotionState::RecipeWaiting:
      break;

    case MotionState::RecipeRamp:
      rampTowards(dt);
      phase_t_ += dt;
      // Honour the requested ramp time even when the speed doesn't change
      // (e.g. a step at the same RPM as the previous one).
      if (rpm_ == rpm_target_ && phase_t_ + 1e-3f >= phase_dur_) {
        phase_t_ = 0;
        phase_dur_ = recipe_.steps[step_].hold_s;
        state_ = MotionState::RecipeHold;
      }
      break;

    case MotionState::RecipeHold:
      phase_t_ += dt;
      if (phase_t_ >= phase_dur_) {
        if (step_ + 1 < recipe_.n_steps) {
          beginRecipeStep(step_ + 1);
        } else {
          float t = rampTimeS(rpm_, recipe_.stop_ds * 0.1f, s_.accel_rpm_s);
          beginStop(t > 0 ? rpm_ / t : s_.accel_rpm_s);
        }
      }
      break;

    case MotionState::Stopping:
      rampTowards(dt);
      phase_t_ += dt;
      if (rpm_ <= 0.0f) coast();
      break;

    case MotionState::PosHold:
    case MotionState::PosMoving: {
      // Trapezoidal trajectory from pos_ to pos_target_.
      const float vmax = rpmToRad(s_.move_rpm);
      const float amax = rpmToRad(s_.accel_rpm_s);
      float err = pos_target_ - pos_;
      float dir = err >= 0 ? 1.0f : -1.0f;
      float stop_dist = pos_vel_ * pos_vel_ / (2.0f * amax);
      bool moving_toward = pos_vel_ * dir > 0;
      if (moving_toward && fabsf(err) <= stop_dist) {
        pos_vel_ -= dir * amax * dt;                       // decelerate
        if (pos_vel_ * dir < 0) pos_vel_ = 0;
      } else {
        pos_vel_ += dir * amax * dt;                       // accelerate
        pos_vel_ = clampf(pos_vel_, -vmax, vmax);
      }
      float next = pos_ + pos_vel_ * dt;
      // Snap when we would pass the target or are crawling right next to it.
      if ((pos_target_ - next) * dir <= 0 ||
          (fabsf(err) < amax * dt * dt && fabsf(pos_vel_) < amax * dt * 2)) {
        pos_ = pos_target_;
        pos_vel_ = 0;
        state_ = MotionState::PosHold;
      } else {
        pos_ = next;
        state_ = MotionState::PosMoving;
      }
      break;
    }
  }

  // ---- output ----
  out_.enabled = state_ != MotionState::Disabled;
  out_.position_control = isPositionMode(state_);
  out_.velocity_rad_s = s_.direction * rpmToRad(rpm_);
  out_.angle_rad = pos_;
  out_.profile_vel_rad_s = pos_vel_;
  if (!out_.enabled) out_.volts = 0;
  else if (out_.position_control)
    out_.volts = (state_ == MotionState::PosMoving) ? voltsFor(radToRpm(fabsf(pos_vel_)))
                                                   : clampf(s_.v_hold, 0, s_.v_max);
  else out_.volts = voltsFor(rpm_);
}

float MotionEngine::recipeRemaining() const {
  float t = 0;
  if (state_ == MotionState::RecipeRamp) {
    t += phase_dur_ - phase_t_;
    t += recipe_.steps[step_].hold_s;
  } else if (state_ == MotionState::RecipeHold) {
    t += phase_dur_ - phase_t_;
  } else if (state_ == MotionState::Stopping) {
    return phase_dur_ - phase_t_ > 0 ? phase_dur_ - phase_t_ : 0;
  } else {
    return 0;
  }
  float prev = clampRpm(recipe_.steps[step_].rpm);
  for (int i = step_ + 1; i < recipe_.n_steps; i++) {
    float rpm = clampRpm(recipe_.steps[i].rpm);
    t += rampTimeS(rpm - prev, recipe_.steps[i].ramp_ds * 0.1f, s_.accel_rpm_s);
    t += recipe_.steps[i].hold_s;
    prev = rpm;
  }
  t += rampTimeS(prev, recipe_.stop_ds * 0.1f, s_.accel_rpm_s);
  return t > 0 ? t : 0;
}

MotionStatus MotionEngine::status() const {
  MotionStatus st;
  st.state = state_;
  st.rpm = rpm_;
  st.rpm_target = rpm_target_;
  st.rpm_measured = rpm_;
  float rel = s_.direction * (shaft_ - home_rad_);
  st.angle_deg = radToDeg(wrapTwoPi(rel));
  st.target_deg = radToDeg(wrapTwoPi(s_.direction * (pos_target_ - home_rad_)));
  st.homed = homed_;
  st.has_encoder = has_encoder_;
  st.step = step_;
  st.n_steps = recipe_.n_steps;
  st.phase_elapsed = phase_t_;
  st.phase_duration = phase_dur_;
  st.recipe_remaining = recipeRemaining();
  st.volts = out_.volts;
  return st;
}
