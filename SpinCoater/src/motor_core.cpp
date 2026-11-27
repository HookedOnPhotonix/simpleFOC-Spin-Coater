// Motor core (RP2040 core 0): SimpleFOC loop + motion engine.
//
// Nothing here may block: open-loop FOC only works if loopFOC()/move() run
// thousands of times per second. All UI work (I2C display, flash) lives on
// core 1.
#include <Arduino.h>
#include <SimpleFOC.h>
#include "config.h"
#include "motion.h"
#include "motor_core.h"
#include "shared.h"

static BLDCDriver6PWM driver(PIN_UH, PIN_UL, PIN_VH, PIN_VL, PIN_WH, PIN_WL, PIN_DRV_STBY);
static BLDCMotor      motor(4);
#if USE_AS5600
static MagneticSensorI2C sensor(AS5600_I2C);
#endif

static MotionEngine engine;
static Settings     settings;
static bool         encoder_ok   = false;
static bool         hw_enabled   = false;
static bool         driver_fault = false;
static float        target       = 0;
static uint32_t     last_ctrl_us = 0;
static uint32_t     loop_count   = 0, loop_hz = 0, last_rate_us = 0;
static float        shunt_ma_filt = 0;

static void applySettings(const Settings& s) {
  settings = s;
  if (!hw_enabled) motor.pole_pairs = s.pole_pairs;   // never change mid-spin
  motor.velocity_limit = MotionEngine::rpmToRad(s.max_rpm) * 1.2f;
  engine.configure(s, encoder_ok);
}

static void handleCommand(const Command& c) {
  switch (c.type) {
    case CmdType::Coast:         engine.coast(); break;
    case CmdType::Stop:          engine.stop(); break;
    case CmdType::Spin:          if (!driver_fault) engine.setSpin(c.value); break;
    case CmdType::StartRecipe:   if (!driver_fault) engine.startRecipe(c.recipe); break;
    case CmdType::RecipeGo:      engine.recipeGo(); break;
    case CmdType::EnterPosition: if (!driver_fault) engine.enterPosition(); break;
    case CmdType::MoveRel:       if (!driver_fault) engine.moveRelative(c.value); break;
    case CmdType::MoveAbs:       if (!driver_fault) engine.moveAbsolute(c.value); break;
    case CmdType::SetHome:       engine.setHome(); break;
    case CmdType::ApplySettings: applySettings(c.settings); break;
    case CmdType::ClearFault:    driver_fault = false; break;
  }
}

// Translate the engine's request into SimpleFOC settings.
static void applyOutput(const MotionOutput& o) {
  if (!o.enabled) {
    if (hw_enabled) { motor.disable(); hw_enabled = false; }   // also pulls VIO/STDBY low
    motor.pole_pairs = settings.pole_pairs;
    return;
  }
  if (!hw_enabled) { motor.enable(); hw_enabled = true; }

  if (encoder_ok) {
#if USE_AS5600
    motor.voltage_limit = settings.v_max;
    motor.controller = o.position_control ? MotionControlType::angle : MotionControlType::velocity;
    target = o.position_control ? o.angle_rad : o.velocity_rad_s;
#endif
  } else {
    motor.voltage_limit = o.volts;
    motor.controller = o.position_control ? MotionControlType::angle_openloop
                                          : MotionControlType::velocity_openloop;
    target = o.position_control ? o.angle_rad : o.velocity_rad_s;
  }
}

void motorSetup(const Settings& s) {
  settings = s;

  driver.voltage_power_supply = SUPPLY_VOLTAGE;
  driver.voltage_limit = SUPPLY_VOLTAGE;
  driver.pwm_frequency = PWM_FREQ_HZ;
  driver.dead_zone = 0.02f;   // TMC6300 also has internal break-before-make
  driver.init();

  motor.linkDriver(&driver);
  motor.pole_pairs = s.pole_pairs;
  motor.foc_modulation = FOCModulationType::SpaceVectorPWM;
  motor.torque_controller = TorqueControlType::voltage;
  motor.voltage_limit = s.v_spin_base;
  motor.velocity_limit = MotionEngine::rpmToRad(s.max_rpm) * 1.2f;

#if USE_AS5600
  Wire1.setSDA(PIN_AS5600_SDA);
  Wire1.setSCL(PIN_AS5600_SCL);
  Wire1.begin();
  Wire1.setClock(AS5600_I2C_HZ);
  sensor.init(&Wire1);
  motor.linkSensor(&sensor);
  motor.controller = MotionControlType::velocity;
  motor.PID_velocity.P = CL_VEL_P;
  motor.PID_velocity.I = CL_VEL_I;
  motor.PID_velocity.D = CL_VEL_D;
  motor.PID_velocity.output_ramp = 1000;
  motor.LPF_velocity.Tf = CL_VEL_LPF;
  motor.P_angle.P = CL_ANGLE_P;
  motor.voltage_sensor_align = 1.5f;   // keep USB current low during alignment
#else
  motor.controller = MotionControlType::velocity_openloop;
#endif

  motor.init();
#if USE_AS5600
  // Alignment: the rotor will twitch back and forth once at power-up.
  encoder_ok = motor.initFOC() == 1;
  if (!encoder_ok) {
    // Fall back to open loop so the machine is still usable.
    motor.sensor = nullptr;
    motor.controller = MotionControlType::velocity_openloop;
    Serial.println("AS5600 alignment failed - running open loop");
  }
#else
  motor.initFOC();
#endif
  motor.disable();
  hw_enabled = false;

  pinMode(PIN_DRV_DIAG, INPUT);
  analogReadResolution(12);

  engine.configure(s, encoder_ok);
  last_ctrl_us = last_rate_us = micros();
}

void motorLoop() {
  Command c;
  while (receiveCommand(c)) handleCommand(c);

  const uint32_t now = micros();
  if (now - last_ctrl_us >= 1000) {          // 1 kHz motion/control tick
    const float dt = (now - last_ctrl_us) * 1e-6f;
    last_ctrl_us = now;

    if (digitalRead(PIN_DRV_DIAG) == HIGH && hw_enabled) {
      // TMC6300 reports short / overtemperature / undervoltage.
      driver_fault = true;
      engine.coast();
    }

    engine.update(dt, motor.shaft_angle);
    applyOutput(engine.output());

    // Shunt: 0.12 ohm low-side, ~0.8 mV per ADC count. Heavily filtered; a
    // rough load indicator, not a calibrated current measurement.
    float ma = analogRead(PIN_DRV_SENSE) * (3300.0f / 4095.0f) / SENSE_SHUNT_OHM;
    shunt_ma_filt += 0.01f * (ma - shunt_ma_filt);

    if (now - last_rate_us >= 1000000) {
      loop_hz = loop_count;
      loop_count = 0;
      last_rate_us = now;
    }

    static uint8_t publish_div = 0;
    if (++publish_div >= 20) {               // 50 Hz status to the UI
      publish_div = 0;
      SharedStatus st;
      st.m = engine.status();
      if (encoder_ok) st.m.rpm_measured = fabsf(MotionEngine::radToRpm(motor.shaft_velocity));
      st.m.loop_hz = loop_hz;
      st.driver_fault = driver_fault;
      st.encoder_ok = encoder_ok;
      st.home_rad = engine.homeRad();
      st.shunt_ma = shunt_ma_filt;
      publishStatus(st);
    }
  }

  motor.loopFOC();
  motor.move(target);
  loop_count++;
}
