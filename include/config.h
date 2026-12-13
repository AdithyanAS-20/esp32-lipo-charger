#pragma once
// ═══════════════════════════════════════════════════════════════════════════
//  USER CONFIG — change CELL_COUNT to switch between 3S / 4S / 5S / 6S
// ═══════════════════════════════════════════════════════════════════════════
#define CELL_COUNT      6          // 3, 4, 5 or 6
#define PACK_LABEL      "15000mAh" // log text only
// ── WiFi and drone (EDIT THESE) ──
#define WIFI_SSID_VALUE "your-ssid"
#define WIFI_PASS_VALUE "your-password"
#define DRONE_MAC {0x00, 0x00, 0x00, 0x00, 0x00, 0x00}
// ── Pins ────────────────────────────────────────────────────────────────────
#define PIN_SSR         26         // SSR input (charger power)
#define PIN_OPTO        33         // optocoupler LED (iMAX START button)
#define PIN_SDA         21
#define PIN_SCL         22

// ── Per-cell thresholds (multiplied by CELL_COUNT below) ───────────────────
#define CELL_FULL_V        4.200f  // absolute max per cell -> hard stop
#define CELL_TARGET_V      4.166f  // normal stop (6S = 25.0 V)
#define CELL_MIN_V         3.300f  // below this = over-discharged, refuse to charge
#define CELL_CONNECTED_V   3.000f  // below this = "no battery"
#define CELL_FAULT_LOW_V   2.000f  // sensor plausibility window
#define CELL_FAULT_HIGH_V  4.500f

#define LIPO_CONNECTED  (CELL_COUNT * CELL_CONNECTED_V)
#define LIPO_MIN        (CELL_COUNT * CELL_MIN_V)
#define LIPO_MAX        (CELL_COUNT * CELL_FULL_V)
#define TARGET_VOLTAGE  (CELL_COUNT * CELL_TARGET_V)
#define SENSOR_MIN_V    (CELL_COUNT * CELL_FAULT_LOW_V)
#define SENSOR_MAX_V    (CELL_COUNT * CELL_FAULT_HIGH_V)

// ── Timing ──────────────────────────────────────────────────────────────────
#define START_PRESS_MS      3000
#define START_PRESS_GAP_MS  1000
#define MONITOR_INTERVAL   10000
#define DISPLAY_INTERVAL    2000

// ── Noise rejection ─────────────────────────────────────────────────────────
#define SAMPLE_COUNT    20
#define TRIM_COUNT       4
#define TARGET_CONFIRM   1         // consecutive averaged reads >= target to stop
#define MAX_CONFIRM      2         // consecutive reads >= LIPO_MAX to hard stop

// ── Sensor fault ────────────────────────────────────────────────────────────
#define VOLTAGE_SENSOR_FAULT  -1.0f
#define SENSOR_FAULT_LIMIT     3

// ── Logging ─────────────────────────────────────────────────────────────────
#define LOG_LINES       200
#define LOG_LINE_LEN    120
#define ENABLE_UDP_MIRROR  1       // broadcast each log line on UDP_PORT
#define UDP_PORT        12345

// ── Safety checks at compile time ───────────────────────────────────────────
#if CELL_COUNT < 3 || CELL_COUNT > 6
  #error "CELL_COUNT must be 3..6 (INA219 bus input is limited to 26 V)"
#endif
