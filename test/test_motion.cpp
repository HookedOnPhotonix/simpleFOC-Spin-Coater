// Host-side tests for the motion engine (no hardware needed).
//   g++ -std=c++17 -Wall -Wextra -I../SpinCoater/src test_motion.cpp ../SpinCoater/src/motion.cpp -o test_motion && ./test_motion
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include "motion.h"

static int failures = 0;
#define CHECK(cond, ...) do { if (!(cond)) { failures++; std::printf("FAIL %s:%d: ", __FILE__, __LINE__); \
  std::printf(__VA_ARGS__); std::printf("\n"); } } while (0)

// Simulates an ideal open-loop motor: the shaft follows the engine exactly.
struct Sim {
  MotionEngine e;
  float shaft = 0, t = 0;
  void step(float dt = 0.001f) {
    e.update(dt, shaft);
    const MotionOutput& o = e.output();
    if (o.enabled) shaft = o.position_control ? o.angle_rad : shaft + o.velocity_rad_s * dt;
    t += dt;
  }
  void run(float seconds) { for (int i = 0, n = (int)std::lround(seconds / 0.001f); i < n; i++) step(); }
  template <class F> float runUntil(F pred, float timeout) {
    float start = t;
    while (!pred() && t - start < timeout) step();
    return t - start;
  }
};

static Settings defaults() { Settings s; s.max_rpm = 1200; s.accel_rpm_s = 300; return s; }

void testSpinRamp() {
  Sim s; s.e.configure(defaults(), false);
  s.e.setSpin(600);
  float t = s.runUntil([&] { return s.e.status().state == MotionState::SpinSteady; }, 10);
  CHECK(std::fabs(t - 2.0f) < 0.01f, "600 rpm at 300 rpm/s should take 2 s, took %.3f", t);
  CHECK(std::fabs(s.e.output().velocity_rad_s - 62.83f) < 0.1f, "rad/s %.2f", s.e.output().velocity_rad_s);
  s.e.setSpin(5000);  // clamped to max
  s.run(5);
  CHECK(s.e.status().rpm == 1200, "max rpm clamp: %.1f", s.e.status().rpm);
  s.e.stop();
  t = s.runUntil([&] { return s.e.status().state == MotionState::Disabled; }, 10);
  CHECK(std::fabs(t - 4.0f) < 0.01f, "stop from 1200 should take 4 s, took %.3f", t);
  CHECK(!s.e.output().enabled, "driver off after stop");
}

void testRecipe() {
  Sim s; s.e.configure(defaults(), false);
  Recipe r{};
  r.start_rpm = 300; r.n_steps = 2; r.stop_ds = 20;   // 2.0 s stop
  r.steps[0] = {900, 30, 5};   // 300->900 over 3 s (needs 2 s at max accel: OK), hold 5 s
  r.steps[1] = {600, 0, 2};    // 900->600 "instantly" -> limited to 1 s, hold 2 s
  float expected = recipeDurationS(r, 300, 1200);
  CHECK(std::fabs(expected - (3 + 5 + 1 + 2 + 2)) < 0.01f, "recipe duration %.2f", expected);

  s.e.startRecipe(r);
  s.run(3);
  CHECK(s.e.status().state == MotionState::RecipeWaiting, "waiting at start speed");
  CHECK(s.e.status().rpm == 300, "start rpm %.1f", s.e.status().rpm);
  s.run(10);  // waits indefinitely for the button
  CHECK(s.e.status().state == MotionState::RecipeWaiting, "still waiting");

  CHECK(s.e.recipeGo(), "go accepted");
  CHECK(std::fabs(s.e.status().recipe_remaining - expected) < 0.01f, "remaining at go %.2f vs %.2f",
        s.e.status().recipe_remaining, expected);
  s.run(1.5f);
  CHECK(std::fabs(s.e.status().rpm - 600) < 1, "mid-ramp rpm %.1f (expect 600)", s.e.status().rpm);
  float t = s.runUntil([&] { return s.e.status().state == MotionState::Disabled; }, 60) + 1.5f;
  CHECK(std::fabs(t - expected) < 0.02f, "recipe took %.3f s, expected %.3f", t, expected);
}

void testRecipeStepToZeroAndSameSpeed() {
  Sim s; s.e.configure(defaults(), false);
  Recipe r{};
  r.start_rpm = 0; r.n_steps = 2; r.stop_ds = 0;
  r.steps[0] = {0, 10, 1};     // zero-delta step from 0 -> 0
  r.steps[1] = {300, 10, 1};
  s.e.startRecipe(r);
  s.run(0.01f);
  CHECK(s.e.status().state == MotionState::RecipeWaiting, "start_rpm 0 waits immediately");
  s.e.recipeGo();
  float t = s.runUntil([&] { return s.e.status().state == MotionState::Disabled; }, 30);
  CHECK(std::fabs(t - recipeDurationS(r, 300, 1200)) < 0.02f, "zero-delta recipe %.3f vs %.3f",
        t, recipeDurationS(r, 300, 1200));
}

void testPosition() {
  Sim s; Settings st = defaults(); st.move_rpm = 30; s.e.configure(st, false);
  s.shaft = 1.0f;                                   // arbitrary start angle
  s.step();                                         // engine sees the shaft angle
  CHECK(!s.e.moveAbsolute(90), "absolute move refused before homing");
  CHECK(s.e.enterPosition(), "enter position");
  CHECK(s.e.setHome(), "set home");
  s.step();
  CHECK(std::fabs(s.e.status().angle_deg) < 0.01f || std::fabs(s.e.status().angle_deg - 360) < 0.01f,
        "angle at home %.3f", s.e.status().angle_deg);

  s.e.moveRelative(15);
  s.runUntil([&] { return s.e.status().state == MotionState::PosHold; }, 5);
  CHECK(std::fabs(s.e.status().angle_deg - 15) < 0.01f, "jog +15 -> %.3f", s.e.status().angle_deg);

  for (int i = 0; i < 20; i++) s.e.moveRelative(-1);   // queued jogs accumulate
  s.runUntil([&] { return s.e.status().state == MotionState::PosHold; }, 5);
  CHECK(std::fabs(s.e.status().angle_deg - 355) < 0.01f, "jog to -5 deg -> %.3f", s.e.status().angle_deg);

  s.e.moveAbsolute(10);    // shortest path: +15 deg, not -345
  float travel_start = s.shaft;
  s.runUntil([&] { return s.e.status().state == MotionState::PosHold; }, 10);
  CHECK(std::fabs(s.e.status().angle_deg - 10) < 0.01f, "abs 10 -> %.3f", s.e.status().angle_deg);
  CHECK(std::fabs((s.shaft - travel_start) * 57.2958f - 15) < 0.01f, "shortest path travel %.3f",
        (s.shaft - travel_start) * 57.2958f);

  s.e.moveAbsolute(180);   // 170 deg at 30 rpm (180 deg/s) ~ 1 s + accel
  float t = s.runUntil([&] { return s.e.status().state == MotionState::PosHold; }, 10);
  s.step();
  CHECK(t > 0.9f && t < 1.3f, "180 deg move time %.3f", t);
  CHECK(std::fabs(s.e.status().angle_deg - 180) < 0.01f, "abs 180 -> %.3f", s.e.status().angle_deg);

  // spin then come back: angle tracking survives (open-loop, no slip)
  CHECK(s.e.setSpin(300), "spin from hold");
  s.run(3);
  s.e.stop();
  s.runUntil([&] { return s.e.status().state == MotionState::Disabled; }, 5);
  CHECK(!s.e.homed(), "coasting without encoder clears home");

  // with encoder: home survives coasting
  Sim s2; s2.e.configure(st, true);
  s2.e.enterPosition(); s2.e.setHome(); s2.e.coast();
  CHECK(s2.e.homed(), "encoder keeps home");
}

void testDirection() {
  Sim s; Settings st = defaults(); st.direction = -1; s.e.configure(st, false);
  s.e.setSpin(300); s.run(2);
  CHECK(s.e.output().velocity_rad_s < 0, "reversed spin");
  s.e.stop(); s.runUntil([&] { return s.e.status().state == MotionState::Disabled; }, 5);
  s.e.enterPosition(); s.e.setHome();
  s.e.moveRelative(30); s.runUntil([&] { return s.e.status().state == MotionState::PosHold; }, 5);
  s.step();  // status angle is the measured shaft angle, one tick behind the command
  CHECK(std::fabs(s.e.status().angle_deg - 30) < 0.01f, "user angle %.3f", s.e.status().angle_deg);
}

void testVoltageSchedule() {
  Sim s; s.e.configure(defaults(), false);
  s.e.setSpin(1000); s.run(5);
  CHECK(std::fabs(s.e.output().volts - 2.7f) < 0.01f, "volts at 1000 rpm %.2f", s.e.output().volts);
  s.e.setSpin(1200); s.run(2);
  CHECK(s.e.output().volts <= 2.8f + 1e-4f, "volts capped %.2f", s.e.output().volts);
  s.e.stop(); s.run(10);
  CHECK(s.e.output().volts == 0, "0 V when off");
}

int main() {
  testSpinRamp();
  testRecipe();
  testRecipeStepToZeroAndSameSpeed();
  testPosition();
  testDirection();
  testVoltageSchedule();
  if (failures) { std::printf("%d failure(s)\n", failures); return 1; }
  std::printf("all motion tests passed\n");
  return 0;
}
