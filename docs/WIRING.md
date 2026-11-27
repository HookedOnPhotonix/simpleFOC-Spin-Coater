# Wiring

Everything runs from one USB cable plugged into the Pico. The Pico's **VBUS** pin
(5 V straight from the USB connector) feeds the motor driver; the Pico's **3V3(OUT)**
regulator feeds the logic (OLED module, driver I/O, optional AS5600).

```
                USB 5 V
                   │
        ┌──────────┴──────────────────────────────────────┐
        │              Raspberry Pi Pico                   │
        │                                                  │
        │ VBUS(40) ────────────┬──────────────► TMC6300 J2-1 VIN
        │                      ═╪═ C1 220 µF / 10 V (+ at VIN)
        │ GND(38) ─────────────┴──────────────► TMC6300 J2-2 GND
        │                                                  │
        │ GP10(14) ───────────────────────────► J1-6 UH    │      ┌─────────┐
        │ GP11(15) ───────────────────────────► J1-7 UL    │ U ───┤         │
        │ GP12(16) ───────────────────────────► J1-4 VH    │ V ───┤ EM3215  │
        │ GP13(17) ───────────────────────────► J1-5 VL    │ W ───┤  motor  │
        │ GP14(19) ───────────────────────────► J1-2 WH    │      └─────────┘
        │ GP15(20) ───────────────────────────► J1-3 WL    │  (J2-3/4/5)
        │ GP9 (12) ───────────────────────────► J1-8 VIO/STDBY
        │ GP8 (11) ◄─────────────────────────── J2-7 DIAG  │
        │ GP28(34) ◄──[1 kΩ]──┬──────────────── J2-6 SENSE │
        │                    ═╪═ 1 µF                      │
        │ AGND(33) ───────────┘                            │
        │                                                  │
        │ 3V3(36) ────────────────────────────► OLED 3V3   │
        │ GND(23) ────────────────────────────► OLED GND   │
        │ GP4 (6) ◄──────────────────────────► OLED_SDA    │
        │ GP5 (7) ────────────────────────────► OLED_SCL   │
        │ GP16(21) ◄─────────────────────────── ENCODER_A  │
        │ GP17(22) ◄─────────────────────────── ENCODER_B  │
        │ GP18(24) ◄─────────────────────────── ENCODER_PUSH
        │ GP19(25) ◄─────────────────────────── BACK       │
        │ GP20(26) ◄─────────────────────────── CONFIRM    │
        │                                                  │
        │   (optional, closed loop)                        │
        │ 3V3(36) ────────────────────────────► AS5600 VCC │
        │ GND(28) ────────────────────────────► AS5600 GND + DIR
        │ GP26(31) ◄─────────────────────────► AS5600 SDA  │
        │ GP27(32) ────────────────────────────► AS5600 SCL │
        └──────────────────────────────────────────────────┘
```

## Connection tables

Numbers in parentheses are the physical Pico header pins.

### Pico → SparkFun TMC6300 (BOB-21867)

From the SparkFun schematic: J1 = `VCP, WH, WL, VH, VL, UH, UL, VIO/STDBY` (pins 1–8),
J2 = `VIN, GND, U, V, W, SENSE, DIAG, GND` (pins 1–8).

| Pico pin     | GPIO | TMC6300 pin      | Purpose |
|--------------|------|------------------|---------|
| 40 VBUS      | –    | J2-1 VIN         | Motor supply, 5 V from USB (driver accepts 2–11 V) |
| 38 GND       | –    | J2-2 GND         | Power ground (use a short, thick wire) |
| 14           | GP10 | J1-6 UH          | Phase U high side (PWM slice 5 A) |
| 15           | GP11 | J1-7 UL          | Phase U low side (PWM slice 5 B) |
| 16           | GP12 | J1-4 VH          | Phase V high side (PWM slice 6 A) |
| 17           | GP13 | J1-5 VL          | Phase V low side (PWM slice 6 B) |
| 19           | GP14 | J1-2 WH          | Phase W high side (PWM slice 7 A) |
| 20           | GP15 | J1-3 WL          | Phase W low side (PWM slice 7 B) |
| 12           | GP9  | J1-8 VIO/STDBY   | Driver enable: firmware drives it HIGH (3.3 V) to run, LOW = standby |
| 11           | GP8  | J2-7 DIAG        | Fault output (HIGH = fault) |
| 34           | GP28 | J2-6 SENSE       | Optional: low-side 0.12 Ω shunt, via 1 kΩ + 1 µF RC to ADC |
| –            | –    | J1-1 VCP         | Leave unconnected (charge-pump node) |
| –            | –    | J2-8 GND         | Second ground; optional |

Why these pins:
* SimpleFOC's RP2040 6-PWM driver runs every PWM slice phase-correct and in sync.
  Putting each phase's high/low pair on the A/B channels of one slice keeps the pair on a
  single counter, and GP10–GP15 are consecutive on the left-hand header.
* **VIO/STDBY** is only the driver's logic supply plus a blue status LED (2.2 kΩ). That's
  about 0.5 mA, well within a GPIO's drive, so a GPIO can serve as a true hardware enable.
  When the firmware coasts the motor or hits an E-stop, it pulls this LOW and the TMC6300
  goes into standby.
* Every UH…WL input has a 100 kΩ pull-down on the breakout, so all MOSFETs stay off while
  the Pico boots or is being flashed.

### Pico → EM3215 motor

The motor's 3-wire lead (1.25 mm pitch, Molex 51021-0300 style connector) goes to J2-3/4/5
(U, V, W). Order doesn't matter: swapping any two wires reverses the direction. You can
also flip direction in **Settings → Direction**.

### Pico → OLED / EC11 module

Module header from top to bottom: `CONFIRM, OLED_SDA, OLED_SCL, ENCODER_PUSH, ENCODER_A,
ENCODER_B, BACK, GND, 3V3`.

| Module pin    | Pico pin | GPIO | Notes |
|---------------|----------|------|-------|
| 3V3           | 36 3V3(OUT) | – | **3.3 V only.** Never 5 V: the module's pull-ups would put 5 V on RP2040 pins, which aren't 5 V tolerant |
| GND           | 23 GND   | –    | |
| OLED_SDA      | 6        | GP4  | I2C0 SDA (address 0x3C, SH1106 controller) |
| OLED_SCL      | 7        | GP5  | I2C0 SCL, 400 kHz |
| ENCODER_A     | 21       | GP16 | Internal pull-up enabled; interrupt on core 1 |
| ENCODER_B     | 22       | GP17 | |
| ENCODER_PUSH  | 24       | GP18 | Active low |
| BACK          | 25       | GP19 | Active low |
| CONFIRM       | 26       | GP20 | Active low |

If the knob runs backwards, set `ENC_REVERSE 1` in `SpinCoater/src/config.h`. If one click moves two
steps, set `ENC_STEPS_PER_DETENT 2`. If the screen stays blank or garbled, the module may
be an SSD1306: set `OLED_IS_SH1106 0`.

### Pico → AS5600 (optional, later)

| AS5600 pin | Pico pin | GPIO | Notes |
|------------|----------|------|-------|
| VCC        | 36 3V3   | –    | Set the board to 3.3 V operation if it has a jumper |
| GND        | 28 GND   | –    | |
| DIR        | GND      | –    | Fixes the count direction |
| SDA        | 31       | GP26 | **I2C1**, a separate bus from the OLED |
| SCL        | 32       | GP27 | I2C1 |
| OUT        | –        | –    | Unused (GP28 is taken by SENSE) |

The AS5600 gets its own I2C bus on purpose. A full OLED frame takes about 25 ms on I2C0.
Sharing one bus would stall sensor reads for that long and the FOC loop would stutter.
With a dedicated bus at 400 kHz you get a few kHz of angle updates, which is plenty at
spin-coater speeds. That bus contention is a big part of why the AS5600 has a bad
reputation in SimpleFOC; on its own bus it's workable.

## Power budget (5 V USB)

| Load | Typical | Worst case |
|------|---------|-----------|
| Pico (both cores, 133 MHz) | 25 mA | 40 mA |
| OLED module | 15 mA | 30 mA |
| TMC6300 logic + LEDs | 5 mA | 8 mA |
| Motor, spinning at 1000 rpm (no load) | ~100–150 mA | – |
| Motor, holding position (V hold = 0.8 V) | ~60 mA | – |
| Motor, stalled at V max = 2.8 V | – | ~500 mA |
| **Total** | **~200 mA** | **~580 mA** |

* Datasheet figures for the EM3215 (OT-EM3215D2450Y1R): 8 magnet poles (4 pole pairs),
  rated 7.4 V, 2000 rpm no-load, 0.11 A no-load current, 0.8 A stall current at 7.4 V.
  That works out to ~270 rpm/V and ~9 Ω line-to-line.
* Normal operation stays well under the 500 mA a USB 2.0 port provides. Only a stalled
  rotor at full voltage approaches the limit. Use a USB 3 port or a 5 V / 1 A+ phone
  charger for margin.
* **C1 (220–470 µF, ≥10 V electrolytic) across VIN/GND at the driver is strongly
  recommended.** The breakout has only 10 µF. Without the bulk cap, PWM current pulses
  sag VBUS and can brown out the Pico or make the OLED flicker.

## Physical notes

* **Chuck mounting:** on the EM3215 the top face rotates. It has a Ø11.5 mm boss and
  3 × M1.6 threaded holes on a Ø20.5 mm circle. Mount a 3D-printed or machined chuck
  there with M1.6 screws, and keep it light and balanced. The bottom (stator) face has
  3 × M1.6 on Ø21 mm for fixing the motor to the base.
* **AS5600 magnet:** the stator face has a Ø5.9 mm centre hole. If the rotor shaft end
  shows through it, glue a small diametrically magnetised magnet (≤ Ø5 mm, e.g. 4 × 2 mm)
  to the shaft end. Then mount the AS5600 0.5–3 mm below it, centred on the axis.
* **Solvent protection:** keep the electronics below a splash guard or bowl. Many coating
  solvents attack the OLED window and the ABS knob.
* Keep the six PWM wires and the motor leads short and away from the I2C wiring.
