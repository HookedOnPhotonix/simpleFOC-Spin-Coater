// Hardware configuration: pin map and fixed constants.
// Board: Raspberry Pi Pico (RP2040), Earle Philhower arduino-pico core.
// See docs/WIRING.md for the full wiring table.
#pragma once

// ---------------------------------------------------------------------------
// Optional closed loop. Set to 1 once an AS5600 is mounted under the motor
// (Arduino IDE: edit here; PlatformIO: here or -DUSE_AS5600=1 in platformio.ini).
#ifndef USE_AS5600
#define USE_AS5600 0
#endif

// ---------------------------------------------------------------------------
// TMC6300 (SparkFun BOB-21867) - 6-PWM. Each phase's high/low inputs sit on the
// A/B channels of one PWM slice (GP10/11 = slice 5, GP12/13 = slice 6,
// GP14/15 = slice 7) so they share a counter.
#define PIN_UH          10   // Pico pin 14 -> TMC6300 J1 "UH"
#define PIN_UL          11   // Pico pin 15 -> TMC6300 J1 "UL"
#define PIN_VH          12   // Pico pin 16 -> TMC6300 J1 "VH"
#define PIN_VL          13   // Pico pin 17 -> TMC6300 J1 "VL"
#define PIN_WH          14   // Pico pin 19 -> TMC6300 J1 "WH"
#define PIN_WL          15   // Pico pin 20 -> TMC6300 J1 "WL"
#define PIN_DRV_STBY     9   // Pico pin 12 -> TMC6300 J1 "VIO/STDBY" (HIGH = run, LOW = standby)
#define PIN_DRV_DIAG     8   // Pico pin 11 <- TMC6300 J2 "DIAG" (HIGH = fault)
#define PIN_DRV_SENSE   28   // Pico pin 34 (ADC2) <- TMC6300 J2 "SENSE" via 1k/1uF RC
#define SENSE_SHUNT_OHM  0.12f

// ---------------------------------------------------------------------------
// OLED + EC11 encoder module (header: CONFIRM, OLED_SDA, OLED_SCL,
// ENCODER_PUSH, ENCODER_A, ENCODER_B, BACK, GND, 3V3).
#define PIN_OLED_SDA     4   // Pico pin 6  (I2C0 SDA)
#define PIN_OLED_SCL     5   // Pico pin 7  (I2C0 SCL)
#define PIN_ENC_A       16   // Pico pin 21
#define PIN_ENC_B       17   // Pico pin 22
#define PIN_ENC_PUSH    18   // Pico pin 24
#define PIN_KEY_BACK    19   // Pico pin 25
#define PIN_KEY_CONFIRM 20   // Pico pin 26
#define OLED_I2C_HZ     400000

// 1.3" modules almost always use SH1106; 0.96" modules use SSD1306.
#define OLED_IS_SH1106   1

#define ENC_STEPS_PER_DETENT 4   // EC11: 4 quadrature edges per click (set 2 if one click = 2 counts)
#define ENC_REVERSE          0   // set 1 if clockwise turns the value down

// ---------------------------------------------------------------------------
// AS5600 on its own I2C bus so OLED traffic never delays sensor reads.
#define PIN_AS5600_SDA  26   // Pico pin 31 (I2C1 SDA)
#define PIN_AS5600_SCL  27   // Pico pin 32 (I2C1 SCL)
#define AS5600_I2C_HZ   400000   // AS5600 supports 1 MHz fast-mode plus if wiring is short

// ---------------------------------------------------------------------------
// Power
#define SUPPLY_VOLTAGE   5.0f    // USB VBUS
#define PWM_FREQ_HZ      25000   // above audible range; TMC6300 handles up to ~100 kHz

// Closed-loop starting gains (only used with USE_AS5600). Tune on your rig.
#define CL_VEL_P   0.05f
#define CL_VEL_I   1.0f
#define CL_VEL_D   0.0f
#define CL_VEL_LPF 0.02f
#define CL_ANGLE_P 10.0f

#define FW_VERSION "1.0.0"
