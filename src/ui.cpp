// OLED user interface (RP2040 core 1).
//
// Controls (everywhere):
//   turn knob      move cursor / change value / jog
//   PUSH (knob)    select, start editing a value, confirm a value
//   CONFIRM        start / apply / go (same as PUSH on run screens)
//   BACK           cancel edit, controlled stop, leave screen
//   hold BACK      EMERGENCY STOP - driver off immediately (rotor coasts)
#include "ui.h"
#include <Arduino.h>
#include <U8g2lib.h>
#include <Wire.h>
#include <math.h>
#include <stdio.h>
#include "config.h"
#include "input.h"
#include "motion.h"
#include "shared.h"

#if OLED_IS_SH1106
static U8G2_SH1106_128X64_NONAME_F_HW_I2C oled(U8G2_R0, U8X8_PIN_NONE);
#else
static U8G2_SSD1306_128X64_NONAME_F_HW_I2C oled(U8G2_R0, U8X8_PIN_NONE);
#endif

#define DEG "\xC2\xB0"   // UTF-8 degree sign

// ---------------------------------------------------------------------------
// State
static PersistentData data;          // UI's copy; written to flash on save
static SharedStatus   st;            // latest motor status
static bool           save_pending = false;

enum class Screen : uint8_t {
  Main, Spin, RecipeList, RecipeMenu, RecipeEdit, StepEdit, RecipeRun,
  Position, PosMenu, Settings, Info,
};
static Screen screen = Screen::Main;

// list navigation
static int  cursor = 0, scroll_top = 0;
static bool editing = false;
static int  saved_cursor[11] = {0};

// screen-specific
static uint16_t spin_set = 500;
static bool     spin_pending = false;
static int      sel_recipe = 0, sel_step = 0;
static Recipe   edit_recipe;
static bool     recipe_dirty = false;
static bool     run_started = false, run_seen_active = false;
static int      jog_idx = 3;            // 5 degrees
static float    goto_deg = 0;
static uint32_t home_save_at = 0;

static char     toast_msg[22] = "";
static uint32_t toast_until = 0;

// ---------------------------------------------------------------------------
// Helpers
static void toast(const char* msg) {
  strncpy(toast_msg, msg, sizeof(toast_msg) - 1);
  toast_msg[sizeof(toast_msg) - 1] = 0;
  toast_until = millis() + 1500;
}

static void fmtFixed(char* buf, size_t n, float v, int decimals) {
  long scale = decimals == 2 ? 100 : decimals == 1 ? 10 : 1;
  long x = lroundf(fabsf(v) * scale);
  const char* sign = v < 0 && x ? "-" : "";
  if (decimals == 0) snprintf(buf, n, "%s%ld", sign, x);
  else if (decimals == 1) snprintf(buf, n, "%s%ld.%01ld", sign, x / 10, x % 10);
  else snprintf(buf, n, "%s%ld.%02ld", sign, x / 100, x % 100);
}

static void fmtTime(char* buf, size_t n, float seconds) {
  long s = lroundf(seconds < 0 ? 0 : seconds);
  snprintf(buf, n, "%ld:%02ld", s / 60, s % 60);
}

static int clampi(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }
static float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }

static bool motorSpinning() { return isSpinning(st.m.state); }

static void requestSave() { save_pending = true; }

static void applySettings() {
  Command c;
  c.type = CmdType::ApplySettings;
  c.settings = data.settings;
  sendCommand(c);
  requestSave();
}

static void go(Screen s) {
  saved_cursor[(int)screen] = cursor;
  screen = s;
  cursor = saved_cursor[(int)s];
  scroll_top = 0;
  editing = false;
}

// ---------------------------------------------------------------------------
// Drawing primitives
static void drawHeader(const char* title) {
  oled.setFont(u8g2_font_6x10_tf);
  oled.drawStr(0, 8, title);
  char right[16];
  if (st.driver_fault) snprintf(right, sizeof right, "FAULT");
  else if (motorSpinning()) snprintf(right, sizeof right, "%ldrpm", lroundf(st.m.rpm_measured));
  else snprintf(right, sizeof right, "%s", motionStateName(st.m.state));
  oled.drawStr(128 - oled.getStrWidth(right), 8, right);
  oled.drawHLine(0, 10, 128);
}

static void drawBig(const char* text, int y) {   // centered large digits
  oled.setFont(u8g2_font_logisoso22_tn);
  oled.drawStr((128 - oled.getStrWidth(text)) / 2, y, text);
  oled.setFont(u8g2_font_6x10_tf);
}

static void drawCentered(const char* text, int y) {
  oled.setFont(u8g2_font_6x10_tf);
  oled.drawUTF8((128 - oled.getUTF8Width(text)) / 2, y, text);
}

static void drawProgress(float frac, int y) {
  frac = clampf(frac, 0, 1);
  oled.drawFrame(0, y, 128, 6);
  oled.drawBox(1, y + 1, (int)(126 * frac), 4);
}

// ---------------------------------------------------------------------------
// Generic list screens
struct ListDef {
  const char* (*title)();
  int  (*count)();
  void (*text)(int i, char* label, size_t ln, char* value, size_t vn);
  bool (*editable)(int i);
  void (*adjust)(int i, int d, bool fast);
  void (*activate)(int i);       // PUSH on a non-editable row
  void (*commit)(int i);         // finished editing a row
  void (*back)();
};

static constexpr int kRows = 5, kRowH = 10, kTop = 21;

static void drawList(const ListDef& L) {
  drawHeader(L.title());
  int n = L.count();
  cursor = clampi(cursor, 0, n - 1);
  if (cursor < scroll_top) scroll_top = cursor;
  if (cursor >= scroll_top + kRows) scroll_top = cursor - kRows + 1;
  for (int r = 0; r < kRows && scroll_top + r < n; r++) {
    int i = scroll_top + r;
    char label[24] = "", value[16] = "";
    L.text(i, label, sizeof label, value, sizeof value);
    int y = kTop + r * kRowH;
    bool sel = i == cursor;
    if (sel && !editing) { oled.drawBox(0, y - 8, 128, kRowH); oled.setDrawColor(0); }
    oled.drawUTF8(2, y, label);
    if (value[0]) {
      int w = oled.getUTF8Width(value);
      if (sel && editing) {             // editing: invert just the value
        oled.drawBox(126 - w - 2, y - 8, w + 4, kRowH);
        oled.setDrawColor(0);
      }
      oled.drawUTF8(126 - w, y, value);
    }
    oled.setDrawColor(1);
  }
  if (n > kRows) {                       // scroll bar
    int h = 50 * kRows / n, yb = 12 + (50 - h) * scroll_top / (n - kRows);
    oled.drawVLine(127, yb, h);
  }
}

static void handleList(const ListDef& L, const InputEvents& ev) {
  int n = L.count();
  if (editing) {
    if (ev.detents) L.adjust(cursor, ev.detents, ev.fast);
    if (ev.pressed & (KEY_PUSH | KEY_CONFIRM)) { editing = false; if (L.commit) L.commit(cursor); }
    if (ev.pressed & KEY_BACK) { editing = false; if (L.commit) L.commit(cursor); }
    return;
  }
  if (ev.detents) cursor = clampi(cursor + ev.detents, 0, n - 1);
  if (ev.pressed & (KEY_PUSH | KEY_CONFIRM)) {
    if (L.editable && L.editable(cursor)) editing = true;
    else if (L.activate) L.activate(cursor);
  }
  if ((ev.pressed & KEY_BACK) && L.back) L.back();
}

// ---------------------------------------------------------------------------
// Main menu
static const char* kMainItems[] = {"Spin (const RPM)", "Recipes", "Position", "Settings"};

static const ListDef MainList = {
  [] { return "SPIN COATER"; },
  [] { return 4; },
  [](int i, char* l, size_t ln, char*, size_t) { snprintf(l, ln, "%s", kMainItems[i]); },
  nullptr, nullptr,
  [](int i) {
    switch (i) {
      case 0: spin_pending = false; go(Screen::Spin); break;
      case 1: go(Screen::RecipeList); break;
      case 2:
        if (motorSpinning()) { toast("Stop spin first"); break; }
        sendSimple(CmdType::EnterPosition);
        go(Screen::Position);
        break;
      case 3: go(Screen::Settings); break;
    }
  },
  nullptr, nullptr,
};

// ---------------------------------------------------------------------------
// Constant-velocity screen
static bool spinActive() {
  return st.m.state == MotionState::SpinRamp || st.m.state == MotionState::SpinSteady ||
         st.m.state == MotionState::Stopping;
}

static void drawSpin() {
  drawHeader("CONSTANT RPM");
  char buf[24];
  bool active = spinActive();
  snprintf(buf, sizeof buf, "%ld", lroundf(active ? st.m.rpm_measured : spin_set));
  drawBig(buf, 38);
  if (active) {
    if (spin_pending) snprintf(buf, sizeof buf, "new set: %u ?", spin_set);
    else snprintf(buf, sizeof buf, "set: %ld rpm", lroundf(st.m.rpm_target));
    drawCentered(buf, 50);
    drawCentered(spin_pending ? "PUSH:apply BACK:stop" : "turn:new set BACK:stop", 62);
  } else {
    drawCentered("set rpm", 50);
    drawCentered("CONFIRM: start", 62);
  }
}

static void handleSpin(const InputEvents& ev) {
  bool active = spinActive() && st.m.state != MotionState::Stopping;
  if (ev.detents) {
    int step = data.settings.knob_rpm_step * (ev.fast ? 10 : 1);
    spin_set = clampi((int)spin_set + ev.detents * step, 0, data.settings.max_rpm);
    if (active) spin_pending = true;
  }
  if (ev.pressed & (KEY_PUSH | KEY_CONFIRM)) {
    if (st.driver_fault) { toast("Clear fault first"); return; }
    sendSimple(CmdType::Spin, spin_set);
    spin_pending = false;
  }
  if (ev.pressed & KEY_BACK) {
    if (active) { sendSimple(CmdType::Stop); spin_pending = false; }
    else go(Screen::Main);
  }
}

// ---------------------------------------------------------------------------
// Recipes
static float recipeTotal(const Recipe& r) {
  return recipeDurationS(r, data.settings.accel_rpm_s, data.settings.max_rpm);
}

static const ListDef RecipeListDef = {
  [] { return "RECIPES"; },
  [] { return NUM_RECIPES; },
  [](int i, char* l, size_t ln, char* v, size_t vn) {
    const Recipe& r = data.recipes[i];
    snprintf(l, ln, "R%d  %d step%s", i + 1, r.n_steps, r.n_steps == 1 ? "" : "s");
    fmtTime(v, vn, recipeTotal(r));
  },
  nullptr, nullptr,
  [](int i) { sel_recipe = i; go(Screen::RecipeMenu); },
  nullptr,
  [] { go(Screen::Main); },
};

static char title_buf[22];

static const ListDef RecipeMenuDef = {
  [] { snprintf(title_buf, sizeof title_buf, "RECIPE %d", sel_recipe + 1); return (const char*)title_buf; },
  [] { return 2; },
  [](int i, char* l, size_t ln, char*, size_t) { snprintf(l, ln, "%s", i == 0 ? "Run" : "Edit"); },
  nullptr, nullptr,
  [](int i) {
    if (i == 0) {
      run_started = run_seen_active = false;
      go(Screen::RecipeRun);
    } else {
      edit_recipe = data.recipes[sel_recipe];
      recipe_dirty = false;
      go(Screen::RecipeEdit);
      cursor = 0;
    }
  },
  nullptr,
  [] { go(Screen::RecipeList); },
};

// Recipe edit rows: 0 start rpm | 1..n steps | add step (if room) | stop ramp
static int  reStepRow(int i) { return (i >= 1 && i <= edit_recipe.n_steps) ? i - 1 : -1; }
static bool reHasAdd() { return edit_recipe.n_steps < MAX_RECIPE_STEPS; }
static int  reAddRow() { return reHasAdd() ? edit_recipe.n_steps + 1 : -1; }
static int  reStopRow() { return edit_recipe.n_steps + 1 + (reHasAdd() ? 1 : 0); }

static void openStep(int idx) { sel_step = idx; go(Screen::StepEdit); cursor = 0; }

static const ListDef RecipeEditDef = {
  [] {
    char t[8];
    fmtTime(t, sizeof t, recipeTotal(edit_recipe));
    snprintf(title_buf, sizeof title_buf, "EDIT R%d  %s", sel_recipe + 1, t);
    return (const char*)title_buf;
  },
  [] { return reStopRow() + 1; },
  [](int i, char* l, size_t ln, char* v, size_t vn) {
    if (i == 0) { snprintf(l, ln, "Start rpm"); snprintf(v, vn, "%u", edit_recipe.start_rpm); return; }
    int s = reStepRow(i);
    if (s >= 0) {
      const RecipeStep& st_ = edit_recipe.steps[s];
      char ramp[8], hold[8];
      fmtFixed(ramp, sizeof ramp, st_.ramp_ds * 0.1f, 1);
      fmtTime(hold, sizeof hold, st_.hold_s);
      snprintf(l, ln, "%d:%4u r%s h%s", s + 1, st_.rpm, ramp, hold);
      return;
    }
    if (i == reAddRow()) { snprintf(l, ln, "+ add step"); return; }
    snprintf(l, ln, "Stop ramp");
    fmtFixed(v, vn, edit_recipe.stop_ds * 0.1f, 1);
    strncat(v, "s", vn - strlen(v) - 1);
  },
  [](int i) { return i == 0 || i == reStopRow(); },
  [](int i, int d, bool fast) {
    if (i == 0) {
      int step = data.settings.knob_rpm_step * (fast ? 10 : 1);
      edit_recipe.start_rpm = clampi(edit_recipe.start_rpm + d * step, 0, data.settings.max_rpm);
    } else {
      edit_recipe.stop_ds = clampi(edit_recipe.stop_ds + d * (fast ? 10 : 1), 0, 6000);
    }
    recipe_dirty = true;
  },
  [](int i) {
    int s = reStepRow(i);
    if (s >= 0) { openStep(s); return; }
    if (i == reAddRow()) {
      int n = edit_recipe.n_steps;
      uint16_t prev = n ? edit_recipe.steps[n - 1].rpm : edit_recipe.start_rpm;
      edit_recipe.steps[n] = {prev, 20, 10};
      edit_recipe.n_steps++;
      recipe_dirty = true;
      openStep(n);
    }
  },
  nullptr,
  [] {
    if (recipe_dirty) {
      data.recipes[sel_recipe] = edit_recipe;
      requestSave();
      toast(motorSpinning() ? "Saves when stopped" : "Saved");
    }
    go(Screen::RecipeMenu);
  },
};

static const ListDef StepEditDef = {
  [] { snprintf(title_buf, sizeof title_buf, "R%d STEP %d", sel_recipe + 1, sel_step + 1); return (const char*)title_buf; },
  [] { return 4; },
  [](int i, char* l, size_t ln, char* v, size_t vn) {
    RecipeStep& s = edit_recipe.steps[sel_step];
    switch (i) {
      case 0: snprintf(l, ln, "Target rpm"); snprintf(v, vn, "%u", s.rpm); break;
      case 1: snprintf(l, ln, "Ramp time"); fmtFixed(v, vn, s.ramp_ds * 0.1f, 1); strncat(v, "s", vn - strlen(v) - 1); break;
      case 2: snprintf(l, ln, "Hold time"); fmtTime(v, vn, s.hold_s); break;
      case 3: snprintf(l, ln, "Delete step"); break;
    }
  },
  [](int i) { return i < 3; },
  [](int i, int d, bool fast) {
    RecipeStep& s = edit_recipe.steps[sel_step];
    if (i == 0) s.rpm = clampi(s.rpm + d * data.settings.knob_rpm_step * (fast ? 10 : 1), 0, data.settings.max_rpm);
    if (i == 1) s.ramp_ds = clampi(s.ramp_ds + d * (fast ? 10 : 1), 0, 6000);
    if (i == 2) s.hold_s = clampi(s.hold_s + d * (fast ? 10 : 1), 0, 5999);
    recipe_dirty = true;
  },
  [](int i) {
    if (i != 3) return;
    for (int k = sel_step; k < edit_recipe.n_steps - 1; k++) edit_recipe.steps[k] = edit_recipe.steps[k + 1];
    edit_recipe.n_steps--;
    recipe_dirty = true;
    go(Screen::RecipeEdit);
  },
  nullptr,
  [] { go(Screen::RecipeEdit); },
};

// Recipe run screen ----------------------------------------------------------
static bool recipeState(MotionState s) {
  return s == MotionState::RecipeToStart || s == MotionState::RecipeWaiting ||
         s == MotionState::RecipeRamp || s == MotionState::RecipeHold || s == MotionState::Stopping;
}

static void drawRecipeRun() {
  const Recipe& r = data.recipes[sel_recipe];
  char buf[24], t[10];
  snprintf(title_buf, sizeof title_buf, "RUN R%d", sel_recipe + 1);
  drawHeader(title_buf);
  MotionState s = st.m.state;
  bool active = run_started && recipeState(s);

  if (!run_started || (!active && !run_seen_active)) {
    fmtTime(t, sizeof t, recipeTotal(r));
    snprintf(buf, sizeof buf, "%d steps, %s", r.n_steps, t);
    drawCentered(buf, 24);
    snprintf(buf, sizeof buf, "start @ %u rpm", r.start_rpm);
    drawCentered(buf, 36);
    drawCentered("CONFIRM: spin up", 50);
    drawCentered("BACK: exit", 62);
    return;
  }
  if (!active) {                      // finished or aborted
    drawCentered("Recipe ended", 32);
    drawCentered("CONFIRM: run again", 50);
    drawCentered("BACK: exit", 62);
    return;
  }
  snprintf(buf, sizeof buf, "%ld", lroundf(st.m.rpm_measured));
  drawBig(buf, 36);
  switch (s) {
    case MotionState::RecipeToStart:
      snprintf(buf, sizeof buf, "to start %u rpm", r.start_rpm);
      drawCentered(buf, 48);
      drawCentered("CONFIRM: begin now", 62);
      break;
    case MotionState::RecipeWaiting:
      if ((millis() / 500) % 2) drawCentered(">> CONFIRM to begin <<", 50);
      fmtTime(t, sizeof t, recipeTotal(r));
      snprintf(buf, sizeof buf, "run time %s", t);
      drawCentered(buf, 62);
      break;
    default: {
      const char* phase = s == MotionState::RecipeRamp ? "RAMP" : s == MotionState::RecipeHold ? "HOLD" : "STOP";
      if (s == MotionState::Stopping) snprintf(buf, sizeof buf, "STOP -> 0");
      else snprintf(buf, sizeof buf, "%d/%d %s %ld", st.m.step + 1, st.m.n_steps, phase, lroundf(st.m.rpm_target));
      fmtTime(t, sizeof t, st.m.recipe_remaining);
      oled.drawStr(0, 47, buf);
      oled.drawStr(128 - oled.getStrWidth(t), 47, t);
      float frac = st.m.phase_duration > 0 ? st.m.phase_elapsed / st.m.phase_duration : 1;
      drawProgress(frac, 51);
      drawCentered("BACK:stop  hold:E-stop", 64);
      break;
    }
  }
}

static void handleRecipeRun(const InputEvents& ev) {
  MotionState s = st.m.state;
  bool active = run_started && recipeState(s);
  if (active) run_seen_active = true;

  if (ev.pressed & (KEY_PUSH | KEY_CONFIRM)) {
    if (!active) {
      if (st.driver_fault) { toast("Clear fault first"); return; }
      Command c;
      c.type = CmdType::StartRecipe;
      c.recipe = data.recipes[sel_recipe];
      sendCommand(c);
      run_started = true;
      run_seen_active = false;
    } else if (s == MotionState::RecipeWaiting || s == MotionState::RecipeToStart) {
      sendSimple(CmdType::RecipeGo);
    }
  }
  if (ev.pressed & KEY_BACK) {
    if (active && s != MotionState::Stopping) sendSimple(CmdType::Stop);
    else if (!active) go(Screen::RecipeMenu);
  }
}

// ---------------------------------------------------------------------------
// Position screen
static bool homeAvailable() { return st.m.homed; }

static void drawPosition() {
  drawHeader("POSITION");
  char buf[24], a[12];
  bool pos_mode = isPositionMode(st.m.state);
  if (pos_mode && homeAvailable()) {
    fmtFixed(a, sizeof a, st.m.angle_deg >= 359.95f ? 0 : st.m.angle_deg, 1);
    drawBig(a, 38);
    oled.drawUTF8(116, 20, DEG);
  } else if (pos_mode) {
    drawCentered("-- not homed --", 30);
    drawCentered("jog, then Set home", 42);
  } else {
    drawCentered("motor released", 30);
    drawCentered("turn knob to engage", 42);
  }
  fmtFixed(a, sizeof a, JOG_STEPS_DEG[jog_idx], 1);
  snprintf(buf, sizeof buf, "step %s" DEG, a);
  oled.drawUTF8(0, 52, buf);
  const char* h = st.encoder_ok ? "ENC" : (st.m.homed ? "HOME ok" : "NO HOME");
  oled.drawStr(128 - oled.getStrWidth(h), 52, h);
  drawCentered("turn:jog  PUSH:menu", 63);
}

static void handlePosition(const InputEvents& ev) {
  if (ev.detents) {
    if (motorSpinning()) { toast("Stop spin first"); return; }
    sendSimple(CmdType::MoveRel, ev.detents * JOG_STEPS_DEG[jog_idx]);
  }
  if (ev.pressed & (KEY_PUSH | KEY_CONFIRM)) {
    goto_deg = st.m.homed ? st.m.target_deg : 0;
    go(Screen::PosMenu);
  }
  if (ev.pressed & KEY_BACK) go(Screen::Main);   // motor keeps holding
}

static const char* kPosItems[] = {"Jog step", "Go to", "Go home (0" DEG ")", "Set home here",
                                  "Move speed", "Release motor"};

static const ListDef PosMenuDef = {
  [] { return "POSITION MENU"; },
  [] { return 6; },
  [](int i, char* l, size_t ln, char* v, size_t vn) {
    snprintf(l, ln, "%s", kPosItems[i]);
    char a[12];
    if (i == 0) { fmtFixed(a, sizeof a, JOG_STEPS_DEG[jog_idx], 1); snprintf(v, vn, "%s" DEG, a); }
    if (i == 1) {
      if (homeAvailable()) { fmtFixed(a, sizeof a, goto_deg, 1); snprintf(v, vn, "%s" DEG, a); }
      else snprintf(v, vn, "no home");
    }
    if (i == 4) snprintf(v, vn, "%u rpm", data.settings.move_rpm);
  },
  [](int i) { return i == 0 || i == 4 || (i == 1 && homeAvailable()); },
  [](int i, int d, bool fast) {
    if (i == 0) jog_idx = clampi(jog_idx + d, 0, NUM_JOG_STEPS - 1);
    if (i == 1) {
      float step = fast ? 10.0f : JOG_STEPS_DEG[jog_idx] < 1.0f ? JOG_STEPS_DEG[jog_idx] : 1.0f;
      goto_deg = fmodf(goto_deg + d * step + 3600.0f, 360.0f);
    }
    if (i == 4) data.settings.move_rpm = clampi(data.settings.move_rpm + d * (fast ? 10 : 1), 1, 300);
  },
  [](int i) {
    switch (i) {
      case 1: toast("Set home first"); break;
      case 2:
        if (!homeAvailable()) { toast("Set home first"); break; }
        sendSimple(CmdType::MoveAbs, 0);
        go(Screen::Position);
        break;
      case 3:
        sendSimple(CmdType::SetHome);
        if (st.encoder_ok) home_save_at = millis() + 150;   // persist after status updates
        toast("Home set");
        break;
      case 5:
        sendSimple(CmdType::Coast);
        toast("Motor released");
        go(Screen::Position);
        break;
    }
  },
  [](int i) {
    if (i == 1) { sendSimple(CmdType::MoveAbs, goto_deg); go(Screen::Position); }
    if (i == 4) applySettings();
  },
  [] { go(Screen::Position); },
};

// ---------------------------------------------------------------------------
// Settings
enum SetRow { S_MAXRPM, S_ACCEL, S_MOVERPM, S_DIR, S_POLES, S_VHOLD, S_VBASE, S_VKRPM, S_VMAX,
              S_KNOB, S_TEST, S_INFO, S_DEFAULTS, S_COUNT };

static const ListDef SettingsDef = {
  [] { return "SETTINGS"; },
  [] { return (int)S_COUNT; },
  [](int i, char* l, size_t ln, char* v, size_t vn) {
    Settings& s = data.settings;
    char f[10];
    switch (i) {
      case S_MAXRPM:  snprintf(l, ln, "Max rpm");     snprintf(v, vn, "%u", s.max_rpm); break;
      case S_ACCEL:   snprintf(l, ln, "Accel rpm/s"); snprintf(v, vn, "%u", s.accel_rpm_s); break;
      case S_MOVERPM: snprintf(l, ln, "Move rpm");    snprintf(v, vn, "%u", s.move_rpm); break;
      case S_DIR:     snprintf(l, ln, "Direction");   snprintf(v, vn, "%s", s.direction > 0 ? "normal" : "reversed"); break;
      case S_POLES:   snprintf(l, ln, "Pole pairs");  snprintf(v, vn, "%u", s.pole_pairs); break;
      case S_VHOLD:   snprintf(l, ln, "V hold");      fmtFixed(f, sizeof f, s.v_hold, 2); snprintf(v, vn, "%sV", f); break;
      case S_VBASE:   snprintf(l, ln, "V spin base"); fmtFixed(f, sizeof f, s.v_spin_base, 2); snprintf(v, vn, "%sV", f); break;
      case S_VKRPM:   snprintf(l, ln, "V per krpm");  fmtFixed(f, sizeof f, s.v_per_krpm, 2); snprintf(v, vn, "%sV", f); break;
      case S_VMAX:    snprintf(l, ln, "V max");       fmtFixed(f, sizeof f, s.v_max, 2); snprintf(v, vn, "%sV", f); break;
      case S_KNOB:    snprintf(l, ln, "Knob rpm step"); snprintf(v, vn, "%u", s.knob_rpm_step); break;
      case S_TEST:    snprintf(l, ln, "Test: turn 1 rev"); break;
      case S_INFO:    snprintf(l, ln, "Info"); break;
      case S_DEFAULTS: snprintf(l, ln, "Factory defaults"); break;
    }
  },
  [](int i) { return i < S_TEST; },
  [](int i, int d, bool fast) {
    Settings& s = data.settings;
    const float vcap = SUPPLY_VOLTAGE * 0.577f;   // SVPWM limit
    int m = fast ? 10 : 1;
    switch (i) {
      case S_MAXRPM:  s.max_rpm = clampi(s.max_rpm + d * 50 * m, 50, 6000); break;
      case S_ACCEL:   s.accel_rpm_s = clampi(s.accel_rpm_s + d * 10 * m, 10, 5000); break;
      case S_MOVERPM: s.move_rpm = clampi(s.move_rpm + d * m, 1, 300); break;
      case S_DIR:     if (d) s.direction = -s.direction; break;
      case S_POLES:   s.pole_pairs = clampi(s.pole_pairs + d, 1, 30); break;
      case S_VHOLD:   s.v_hold = clampf(s.v_hold + d * 0.05f * m, 0, s.v_max); break;
      case S_VBASE:   s.v_spin_base = clampf(s.v_spin_base + d * 0.05f * m, 0, s.v_max); break;
      case S_VKRPM:   s.v_per_krpm = clampf(s.v_per_krpm + d * 0.05f * m, 0, 10); break;
      case S_VMAX:    s.v_max = clampf(s.v_max + d * 0.05f * m, 0.2f, vcap); break;
      case S_KNOB:    s.knob_rpm_step = clampi(s.knob_rpm_step + d, 1, 500); break;
    }
  },
  [](int i) {
    if (i == S_TEST) {
      if (motorSpinning()) { toast("Stop spin first"); return; }
      sendSimple(CmdType::MoveRel, 360);
      toast("Mark shaft: 1 rev?");
    }
    if (i == S_INFO) go(Screen::Info);
    if (i == S_DEFAULTS) toast("Hold PUSH to reset");
  },
  [](int i) {
    if (i == S_POLES && st.m.state != MotionState::Disabled) toast("Applies when off");
    applySettings();
  },
  [] { go(Screen::Main); },
};

static void drawInfo() {
  drawHeader("INFO");
  char buf[24], f[10];
  snprintf(buf, sizeof buf, "fw %s  %s", FW_VERSION, st.encoder_ok ? "closed" : "open loop");
  oled.drawStr(0, 21, buf);
  snprintf(buf, sizeof buf, "FOC loop %lu Hz", (unsigned long)st.m.loop_hz);
  oled.drawStr(0, 31, buf);
  fmtFixed(f, sizeof f, st.m.volts, 2);
  snprintf(buf, sizeof buf, "phase V %s", f);
  oled.drawStr(0, 41, buf);
  snprintf(buf, sizeof buf, "shunt ~%ld mA", lroundf(st.shunt_ma));
  oled.drawStr(0, 51, buf);
  snprintf(buf, sizeof buf, "up %lus", (unsigned long)(millis() / 1000));
  oled.drawStr(0, 61, buf);
}

// ---------------------------------------------------------------------------
static const ListDef* listFor(Screen s) {
  switch (s) {
    case Screen::Main:       return &MainList;
    case Screen::RecipeList: return &RecipeListDef;
    case Screen::RecipeMenu: return &RecipeMenuDef;
    case Screen::RecipeEdit: return &RecipeEditDef;
    case Screen::StepEdit:   return &StepEditDef;
    case Screen::PosMenu:    return &PosMenuDef;
    case Screen::Settings:   return &SettingsDef;
    default:                 return nullptr;
  }
}

static void render() {
  oled.clearBuffer();
  oled.setFont(u8g2_font_6x10_tf);
  oled.setDrawColor(1);
  if (const ListDef* L = listFor(screen)) drawList(*L);
  else switch (screen) {
    case Screen::Spin:      drawSpin(); break;
    case Screen::RecipeRun: drawRecipeRun(); break;
    case Screen::Position:  drawPosition(); break;
    case Screen::Info:      drawInfo(); break;
    default: break;
  }

  // overlays
  const char* overlay = nullptr;
  if (st.driver_fault) overlay = "FAULT: CONFIRM=clear";
  else if (millis() < toast_until) overlay = toast_msg;
  if (overlay) {
    int w = oled.getUTF8Width(overlay) + 6;
    int x = (128 - w) / 2;
    oled.setDrawColor(0);
    oled.drawBox(x - 1, 52, w + 2, 12);
    oled.setDrawColor(1);
    oled.drawFrame(x - 1, 52, w + 2, 12);
    oled.drawUTF8(x + 3, 61, overlay);
  }
  oled.sendBuffer();
}

static void handle(const InputEvents& ev) {
  // Global: hold BACK = emergency stop.
  if (ev.held & KEY_BACK) {
    sendSimple(CmdType::Coast);
    spin_pending = false;
    toast("E-STOP: motor off");
    return;
  }
  if (st.driver_fault && (ev.pressed & KEY_CONFIRM)) {
    sendSimple(CmdType::ClearFault);
    return;
  }
  if (screen == Screen::Settings && cursor == S_DEFAULTS && (ev.held & KEY_PUSH)) {
    data.settings = Settings{};       // recipes are kept
    applySettings();
    toast("Settings reset");
    return;
  }

  if (const ListDef* L = listFor(screen)) { handleList(*L, ev); return; }
  switch (screen) {
    case Screen::Spin:      handleSpin(ev); break;
    case Screen::RecipeRun: handleRecipeRun(ev); break;
    case Screen::Position:  handlePosition(ev); break;
    case Screen::Info:      if (ev.pressed) go(Screen::Settings); break;
    default: break;
  }
}

// ---------------------------------------------------------------------------
void uiSetup(const PersistentData& d) {
  data = d;
  spin_set = data.recipes[0].n_steps ? data.recipes[0].steps[0].rpm : 500;
  Wire.setSDA(PIN_OLED_SDA);
  Wire.setSCL(PIN_OLED_SCL);
  oled.setBusClock(OLED_I2C_HZ);
  oled.begin();
  oled.enableUTF8Print();
  inputBegin();
}

void uiLoop() {
  st = readStatus();

  InputEvents ev = inputPoll();
  if (ev.any()) handle(ev);

  // Persist home angle when an absolute encoder is fitted.
  if (home_save_at && (int32_t)(millis() - home_save_at) >= 0) {
    home_save_at = 0;
    data.settings.home_rad = st.home_rad;
    data.settings.home_valid = 1;
    applySettings();
  }

  // Flash writes stall core 0 briefly: only while the rotor isn't spinning.
  if (save_pending && !motorSpinning()) {
    save_pending = false;
    if (!storageSave(data)) toast("Save failed");
  }

  static uint32_t last_draw = 0;
  if (millis() - last_draw >= 40) {     // ~25 fps
    last_draw = millis();
    render();
  }
}
