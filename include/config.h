#pragma once
// -----------------------------------------------------------------------------
// TargetSweep - central configuration
//
// Everything board- or machine-specific lives here. Runtime tunables (sweep
// range, speeds, calibration) live in Settings and are persisted to NVS; the
// values below are the compile-time hardware contract.
// -----------------------------------------------------------------------------

#include <stdint.h>

#define TS_FW_VERSION "1.0.0"

// ------------------------------- Pin map ------------------------------------
// ESP32 DevKit / ESP32-WROOM-32. Avoid strapping pins (0, 2, 5, 12, 15) for
// anything driven at boot; GPIO2 is used only for the status LED.
#define PIN_STEP        26   // step/dir driver STEP
#define PIN_DIR         27   // step/dir driver DIR
#define PIN_EN          14   // step/dir driver EN (active low)
#define PIN_HOME        33   // home switch, to GND, internal pull-up
#define PIN_ESC         25   // BLDC ESC signal (50 Hz servo PWM)
#define PIN_LED          2   // onboard LED, status
#define PIN_RADAR_RX    16   // ESP32 RX  <- LD2450 TX
#define PIN_RADAR_TX    17   // ESP32 TX  -> LD2450 RX

#define RADAR_BAUD    256000  // HLK-LD2450 default data baud rate

// ------------------------------- Pan axis -----------------------------------
// Mechanical chain: motor -> (belt/gear) -> fan head.
#define MOTOR_STEPS_PER_REV   200.0f   // 1.8 deg stepper
#define MOTOR_MICROSTEPS        16     // driver DIP switches must match this
#define PAN_GEAR_RATIO         2.0f    // motor turns per head turn
#define STEPS_PER_DEG_DEFAULT                                       \
  (MOTOR_STEPS_PER_REV * MOTOR_MICROSTEPS * PAN_GEAR_RATIO / 360.0f)

// Step pulses are generated from a periodic esp_timer callback. At most one
// pulse is emitted per tick, so PAN_MAX_STEP_HZ must stay below PAN_TICK_HZ.
constexpr uint32_t PAN_TICK_HZ      = 10000;
constexpr float    PAN_MAX_STEP_HZ  = 2500.0f;
constexpr float    PAN_MAX_DPS      = 120.0f;   // head degrees / s
constexpr float    PAN_MAX_ACC_DPS2 = 800.0f;   // head degrees / s^2
constexpr float    PAN_ACC_DPS2     = 300.0f;   // acceleration used for moves

// The home switch sits at PAN_HOME_REF_DEG, at the *low* end of travel. After
// homing, step position 0 == PAN_HOME_REF_DEG. Keep limitMin >= this value.
constexpr float    PAN_HOME_REF_DEG = -80.0f;
constexpr int8_t   HOME_SEEK_DIR    = -1;       // seek towards low angles
constexpr float    HOME_SEEK_DPS    = 25.0f;
constexpr float    HOME_SLOW_DPS    = 4.0f;
constexpr float    HOME_BACKOFF_DEG = 4.0f;
constexpr uint32_t HOME_TIMEOUT_MS  = 30000;
constexpr uint32_t HOME_DEBOUNCE_MS = 8;
constexpr uint8_t  HOME_ACTIVE_LOW  = 1;        // switch to GND + pull-up
constexpr float    HOME_MAX_TRAVEL_DEG = 220.0f;

// ------------------------------- ESC / fan ----------------------------------
constexpr uint16_t ESC_PWM_HZ      = 50;      // standard RC servo frame
constexpr uint8_t  ESC_PWM_BITS    = 16;
constexpr uint16_t ESC_OFF_US      = 1000;    // "no throttle"
constexpr uint16_t ESC_MIN_US      = 1060;    // just above idle, motor spins
constexpr uint16_t ESC_MAX_US      = 1940;
constexpr uint32_t ESC_ARM_MS      = 3000;    // low throttle hold at boot
constexpr float    ESC_SLEW_UP_PCT_S   = 80.0f;   // soft start
constexpr float    ESC_SLEW_DOWN_PCT_S = 250.0f;

// ------------------------------- Radar tracking -----------------------------
constexpr uint16_t RADAR_MIN_FORWARD_MM = 400;   // ignore targets behind/too close
constexpr uint16_t RADAR_MAX_RANGE_MM   = 6000;
constexpr float    AUTO_FILTER_ALPHA    = 0.35f; // per radar frame (~10 Hz)
constexpr uint16_t AUTO_MIN_CMD_MS      = 120;   // don't re-command faster than this
constexpr uint32_t AUTO_LOST_MS         = 1500;  // hold last angle after loss
constexpr uint16_t LOCK_GATE_MM         = 900;   // association gate for "locked" policy

// ------------------------------- Defaults -----------------------------------
constexpr float    DEF_LIMIT_MIN_DEG = PAN_HOME_REF_DEG;
constexpr float    DEF_LIMIT_MAX_DEG = 80.0f;
constexpr float    DEF_SWEEP_MIN_DEG = -55.0f;
constexpr float    DEF_SWEEP_MAX_DEG = 55.0f;
constexpr float    DEF_SWEEP_DPS     = 35.0f;
constexpr uint16_t DEF_DWELL_MS      = 800;
constexpr float    DEF_STEP_DEG      = 20.0f;
constexpr uint8_t  DEF_FAN_PERCENT   = 60;
constexpr float    DEF_AUTO_DPS      = 60.0f;
constexpr float    DEF_DEADBAND_DEG  = 2.5f;

// ------------------------------- Housekeeping -------------------------------
constexpr uint32_t APP_TICK_MS   = 5;    // application loop period
constexpr uint32_t TELEMETRY_MS  = 200;  // JSON stream period
#define TS_NVS_NAMESPACE "tsweep"
#define TS_CFG_KEY       "cfg"
#define TS_CFG_VERSION    1
