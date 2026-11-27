# USB Spin Coater: RP2040 + SimpleFOC

A small spin coater that runs off a single 5 V USB cable:

| Part | Role |
|------|------|
| Raspberry Pi Pico (RP2040) | Controller: core 0 runs the motor, core 1 runs the UI |
| SparkFun TMC6300 breakout (BOB-21867) | 3-phase driver, 6-PWM |
| EM3215 gimbal motor (OT-EM3215D2450Y1R) | 4 pole pairs, outer rotor, ~270 rpm/V |
| 1.3" OLED (SH1106, I2C) + EC11 module | UI: knob with push, plus BACK and CONFIRM keys |
| AS5600 (optional, later) | Closed loop and true absolute position |

Wiring is in **[docs/WIRING.md](docs/WIRING.md)**.

## Features

* **Constant RPM:** set a speed, CONFIRM to start. It ramps at the configured acceleration
  and holds until stopped. Turning the knob while running stages a new setpoint, and PUSH
  applies it. The motor then ramps to the new value.
* **Recipes** (5 slots, up to 8 steps each):
  1. Spin up to a *start RPM* (can be 0) and **wait** for CONFIRM (e.g. while you dispense).
  2. For each step: ramp to its RPM over its *ramp time*, then hold for its *hold time*.
  3. Decelerate to a stop over the *stop ramp* time, then release the motor.

  The run screen shows step, phase, a progress bar and the total time remaining.
  Recipes are saved to flash.
* **Position mode:**
  * *Jog:* each knob click moves the stage by the selected step (0.1°, 0.5°, 1°, 5°, 15°,
    45° or 90°).
  * *Go to angle:* absolute moves relative to *Home* take the shortest way round.
    Moves follow a smooth trapezoidal (accelerate, cruise, decelerate) profile at
    *Move speed*.
  * *Set home here:* defines 0°. Without an encoder, Home is lost whenever the motor is
    released, because the rotor can turn freely. With an AS5600, Home is saved to flash
    and survives power cycles.
* **Safety:** hold **BACK** anywhere for an **E-stop**, which turns the driver off
  immediately and lets the rotor coast. A TMC6300 DIAG fault also cuts the driver and
  shows `FAULT` until you clear it.

## Controls

| Input | Lists | Run screens |
|-------|-------|-------------|
| Turn | move cursor / change value while editing | change RPM setpoint / jog |
| PUSH | select row, start/finish editing a value | start / apply / begin recipe |
| CONFIRM | same as PUSH | start / apply / begin recipe; clears a fault |
| BACK | leave screen / finish editing | controlled stop, then leave |
| **Hold BACK** | **E-stop** | **E-stop** |

Turning the knob quickly multiplies the step by 10.

### Menu map

```
SPIN COATER
├─ Spin (const RPM)      big RPM readout, CONFIRM start, BACK stop
├─ Recipes
│   └─ R1..R5 ─┬─ Run    CONFIRM spin-up → wait → CONFIRM begin → steps → stop
│              └─ Edit   Start rpm | 1: rpm r<ramp> h<hold> … | + add step | Stop ramp
│                          └─ step: Target rpm | Ramp time | Hold time | Delete step
├─ Position              big angle readout, turn = jog, PUSH = menu
│   └─ Jog step | Go to | Go home (0°) | Set home here | Move speed | Release motor
└─ Settings
    Max rpm | Accel rpm/s | Move rpm | Direction | Pole pairs | V hold | V spin base |
    V per krpm | V max | Knob rpm step | Test: turn 1 rev | Info | Factory defaults (hold PUSH)
```

## Building and uploading

**Step-by-step instructions: [docs/FLASHING.md](docs/FLASHING.md).**

The `SpinCoater/` folder is a ready-made Arduino sketch: open `SpinCoater/SpinCoater.ino`
in the Arduino IDE. The code lives in `SpinCoater/src/`. PlatformIO builds the same files
(`src_dir = SpinCoater/src` in `platformio.ini`).

Either way you need Earle Philhower's `arduino-pico` board package (not the Arduino Mbed
one). It provides `setup1()`/`loop1()`, which this firmware uses for the second core.

### Unit tests (host)

The motion engine (ramps, recipe sequencing, position trajectories) is plain C++ and is
tested on a PC:

```bash
cd test && g++ -std=c++17 -Wall -I../SpinCoater/src test_motion.cpp ../SpinCoater/src/motion.cpp -o test_motion && ./test_motion
```

## Architecture

```
 core 1 (UI)                                   core 0 (motor, never blocks)
 ┌─────────────────────────┐   Command queue  ┌──────────────────────────────────┐
 │ ui.cpp   menus, OLED    │ ───────────────► │ motor_core.cpp                   │
 │ input.cpp encoder ISR,  │                  │   1 kHz: MotionEngine.update()   │
 │           debounced keys│ ◄─────────────── │   every pass: loopFOC() + move() │
 │ storage.cpp flash saves │   SharedStatus   │ motion.cpp  ramps / recipes /    │
 └─────────────────────────┘   (50 Hz)        │             position trajectory  │
                                              └──────────────────────────────────┘
```

Open-loop FOC only works if the electrical angle advances smoothly. That means
`loopFOC()`/`move()` must run thousands of times per second. A single OLED frame over
I2C takes ~25 ms, which is long enough to stall the rotor at speed. So every slow task
(display, I2C, flash writes) runs on core 1. Flash writes briefly pause core 0, so
settings and recipes are only written while the rotor isn't spinning.

## First power-up and tuning

1. **Check the pole pairs.** Go to Settings → *Test: turn 1 rev*, with a mark on the rotor.
   It should turn exactly once. The datasheet says 8 magnet poles, i.e. 4 pole pairs.
   If it turns some other amount, the true pole-pair count is
   `Pole pairs ÷ revolutions turned`. For example, ~0.57 rev (4/7) means 7 pole pairs.
2. **Holding voltage.** Raise *V hold* only until jogs stop skipping. Gimbal motors heat
   up while holding, and the motor datasheet warns against leaving the rotor locked under
   power.
3. **Spin voltage.** Open loop applies `V = V spin base + V per krpm × rpm/1000`, capped at
   *V max*. Back-EMF needs about 2.1 V of phase voltage per 1000 rpm for this motor.
   * Motor stalls or buzzes while ramping up: raise *V per krpm* or *V spin base*,
     or lower *Accel*.
   * Motor runs hot or the USB current is high: lower them.
4. **Top speed.** On 5 V, SVPWM can apply at most ~2.88 V per phase. That caps this motor
   at roughly **1300 rpm no-load**, and less with a heavy chuck. *Max rpm* defaults to
   1200. Raise it carefully and watch for stalls.

### What open loop can and can't do

* The commanded RPM *is* the actual RPM, as long as the rotor keeps up. Open-loop
  speed is exact, with no drift.
* Nothing detects a **slip or stall**, though. If the rotor falls out of step (too much
  acceleration, too little voltage, the substrate catches), the display keeps showing
  the commanded RPM. Keep the acceleration modest and the voltage schedule sensible.
* Position mode counts commanded steps, so it's accurate only while nothing slips.
  Absolute positions are relative to a Home you set by eye.

## Adding the AS5600 later

1. Mount the magnet and sensor (see [WIRING.md](docs/WIRING.md#pico--as5600-optional-later)).
   Wire it to GP26/GP27, which is I2C1, separate from the OLED.
2. Set `#define USE_AS5600 1` in `SpinCoater/src/config.h` (or, in PlatformIO, uncomment
   `-DUSE_AS5600=1` in `platformio.ini`) and re-upload.
3. At power-up the motor does a short alignment wiggle. If alignment fails, the firmware
   falls back to open loop (Settings → Info shows `open loop`).
4. Closed loop gives measured RPM, stall-proof velocity control, and true absolute position.
   Home is saved to flash. Starting PID gains are in `SpinCoater/src/config.h` (`CL_VEL_*`,
   `CL_ANGLE_P`) and will need tuning on your rig.

## More speed (optional)

The TMC6300 accepts up to 11 V and the motor is rated 6–8 V. A USB-C PD "trigger" board
set to 9 V roughly doubles the available speed. If you add one:
* Set `SUPPLY_VOLTAGE 9.0f` in `config.h`.
* Keep *V max* at or below about 4.3 V (7.4 V ÷ √3) so the motor stays within its rating.
* Power the Pico from a small 5 V buck regulator into **VSYS** (pin 39) through a Schottky
  diode (e.g. 1N5817). The OLED and AS5600 stay on the Pico's 3V3(OUT) as before.
* Never put 9 V on the Pico's VBUS or VSYS pins.

## Files

```
platformio.ini    PlatformIO build (uses SpinCoater/src)
SpinCoater/
 SpinCoater.ino   Arduino IDE entry file (open this)
 src/
  config.h        pin map, hardware constants, closed-loop gains
  types.h         Settings, Recipe, MotionStatus (plain data)
  motion.h/.cpp   motion engine: ramps, recipes, position trajectory (host-testable)
  motor_core.*    SimpleFOC setup and loop (core 0)
  shared.*        inter-core command queue and status snapshot
  ui.*            OLED menus (core 1)
  input.*         encoder and keys
  storage.*       flash persistence (EEPROM emulation, CRC-checked)
  main.cpp        core 0 / core 1 entry points
test/test_motion.cpp
docs/WIRING.md
docs/FLASHING.md  how to build and upload
```
