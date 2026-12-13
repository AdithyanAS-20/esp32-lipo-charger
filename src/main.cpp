#include <Arduino.h>
#include <WiFi.h>
#include <WebServer.h>
#include <WiFiUdp.h>
#include <esp_now.h>
#include <Wire.h>
#include <Adafruit_INA219.h>

#include "config.h"
#include "secrets.h"      // copy include/secrets.example.h -> include/secrets.h
#include "dashboard.h"

const char* WIFI_SSID = WIFI_SSID_VALUE;
const char* WIFI_PASS = WIFI_PASS_VALUE;

// ── Log buffer ──────────────────────────────────────────────────────────────
char     logBuf[LOG_LINES][LOG_LINE_LEN];
uint16_t logHead  = 0;
uint16_t logCount = 0;
portMUX_TYPE logMux = portMUX_INITIALIZER_UNLOCKED;

Adafruit_INA219 ina219;
WebServer server(80);

// ── UDP mirror ──────────────────────────────────────────────────────────────
WiFiUDP udp;
const IPAddress udpTargetIp(255, 255, 255, 255);

// ── ESP-NOW ─────────────────────────────────────────────────────────────────
uint8_t droneMacAddress[] = DRONE_MAC;
typedef struct struct_message { char msg[32]; } struct_message;
struct_message myData;

// ── State ───────────────────────────────────────────────────────────────────
float    startVoltage     = 0.0f;
bool     charging         = false;
uint8_t  targetHits       = 0;
uint8_t  maxHits          = 0;
uint8_t  sensorFaultCount = 0;
unsigned long lastMonitor = 0;
unsigned long lastDisplay = 0;

// ═══════════════════════════════════════════════════════════════════════════
// Logging: Serial + ring buffer (web page) + optional UDP broadcast per line
// ═══════════════════════════════════════════════════════════════════════════
void tLog(const char* msg) {
  Serial.println(msg);
  portENTER_CRITICAL(&logMux);
  strncpy(logBuf[logHead], msg, LOG_LINE_LEN - 1);
  logBuf[logHead][LOG_LINE_LEN - 1] = '\0';
  logHead = (logHead + 1) % LOG_LINES;
  if (logCount < LOG_LINES) logCount++;
  portEXIT_CRITICAL(&logMux);
#if ENABLE_UDP_MIRROR
  if (WiFi.status() == WL_CONNECTED) {
    udp.beginPacket(udpTargetIp, UDP_PORT);
    udp.print(msg);
    udp.endPacket();
  }
#endif
}

void tLogf(const char* fmt, ...) {
  char tmp[LOG_LINE_LEN];
  va_list args;
  va_start(args, fmt);
  vsnprintf(tmp, sizeof(tmp), fmt, args);
  va_end(args);
  tLog(tmp);
}

// ═══════════════════════════════════════════════════════════════════════════
// Web handlers
// ═══════════════════════════════════════════════════════════════════════════
void handleLogs() {
  String out;
  out.reserve(LOG_LINES * 60);
  portENTER_CRITICAL(&logMux);
  uint16_t start = (logCount < LOG_LINES) ? 0 : logHead;
  uint16_t total = (logCount < LOG_LINES) ? logCount : LOG_LINES;
  for (uint16_t i = 0; i < total; i++) {
    out += logBuf[(start + i) % LOG_LINES];
    out += '\n';
  }
  portEXIT_CRITICAL(&logMux);
  server.send(200, "text/plain", out);
}

void handleRoot() {
  server.send_P(200, "text/html", DASHBOARD_HTML);
}

// ═══════════════════════════════════════════════════════════════════════════
// ESP-NOW
// ═══════════════════════════════════════════════════════════════════════════
void onDataSent(const wifi_tx_info_t *info, esp_now_send_status_t status) {
  tLogf("ESP-NOW send: %s", status == ESP_NOW_SEND_SUCCESS ? "OK" : "FAILED");
}

void sendEspNow(const char* message) {
  strncpy(myData.msg, message, sizeof(myData.msg) - 1);
  myData.msg[sizeof(myData.msg) - 1] = '\0';
  esp_now_send(droneMacAddress, (uint8_t *)&myData, sizeof(myData));
  tLogf("ESP-NOW sent: %s", message);
}

// ═══════════════════════════════════════════════════════════════════════════
// Voltage reads
// ═══════════════════════════════════════════════════════════════════════════
float quickRead() {
  return ina219.getBusVoltage_V() + (ina219.getShuntVoltage_mV() / 1000.0f);
}

float readVoltage() {
  float buf[SAMPLE_COUNT];
  for (int i = 0; i < SAMPLE_COUNT; i++) {
    buf[i] = quickRead();
    delay(5);
  }
  for (int i = 1; i < SAMPLE_COUNT; i++) {          // insertion sort
    float key = buf[i]; int j = i - 1;
    while (j >= 0 && buf[j] > key) { buf[j + 1] = buf[j]; j--; }
    buf[j + 1] = key;
  }
  float total = 0.0f;                                // trimmed mean
  for (int i = TRIM_COUNT; i < SAMPLE_COUNT - TRIM_COUNT; i++) total += buf[i];
  float batt_v = total / (float)(SAMPLE_COUNT - 2 * TRIM_COUNT);

  if (batt_v < SENSOR_MIN_V || batt_v > SENSOR_MAX_V) {
    sensorFaultCount++;
    tLogf("  [SENSOR FAULT %d/%d - implausible reading: %.3fV]",
          sensorFaultCount, SENSOR_FAULT_LIMIT, batt_v);
    return VOLTAGE_SENSOR_FAULT;
  }
  sensorFaultCount = 0;
  return batt_v;
}

// ═══════════════════════════════════════════════════════════════════════════
// Charge control
// ═══════════════════════════════════════════════════════════════════════════
void emergencyStop(const char* reason) {
  tLog("========================================");
  tLogf("EMERGENCY STOP: %s", reason);
  tLog("========================================");
  digitalWrite(PIN_SSR,  LOW);
  digitalWrite(PIN_OPTO, LOW);
  sendEspNow("CHARGING_FAULT");
  charging = false; targetHits = 0; maxHits = 0; sensorFaultCount = 0;
  tLog("SSR cut. Reset ESP32 to retry.");
  while (true) { server.handleClient(); delay(100); }
}

void pressStart() {
  tLog("  Pressing START...");
  digitalWrite(PIN_OPTO, HIGH);
  delay(START_PRESS_MS);
  digitalWrite(PIN_OPTO, LOW);
  tLog("  START released.");
}

void startCharging() {
  tLog("========================================");
  tLog("STARTING CHARGE SEQUENCE");
  tLog("========================================");
  tLog("[1/4] Notifying drone...");
  sendEspNow("CHARGING_START");
  tLog("[2/4] SSR ON");
  digitalWrite(PIN_SSR, HIGH);
  tLog("[3/4] Waiting for iMAX boot...");
  for (int i = 5; i > 0; i--) {
    tLogf("  %ds...", i);
    server.handleClient();
    delay(1000);
  }
  tLog("[4/4] START presses...");
  pressStart();
  delay(START_PRESS_GAP_MS);
  pressStart();
  targetHits = 0; maxHits = 0;
  charging = true;
  lastMonitor = millis();
  lastDisplay = millis();
  tLog("========================================");
  tLogf("Charging started | Start: %.3fV | Target: %.3fV | Confirm: %d consecutive",
        startVoltage, TARGET_VOLTAGE, TARGET_CONFIRM);
  tLog("========================================");
}

void stopCharging() {
  tLog("========================================");
  tLog("STOPPING CHARGE");
  tLog("========================================");
  pressStart();
  delay(1000);
  tLog("SSR OFF");
  digitalWrite(PIN_SSR, LOW);
  sendEspNow("CHARGING_STOP");
  charging = false; targetHits = 0; maxHits = 0;
  float finalVoltage = readVoltage();
  tLog("========================================");
  tLogf("Started : %.3fV", startVoltage);
  tLogf("Finished: %.3fV", finalVoltage);
  tLogf("Target  : %.3fV", TARGET_VOLTAGE);
  tLog("========================================");
}

// ═══════════════════════════════════════════════════════════════════════════
// Setup
// ═══════════════════════════════════════════════════════════════════════════
void setup() {
  Serial.begin(115200);
  unsigned long _t = millis();
  while (!Serial && millis() - _t < 5000);
  delay(2000);

  pinMode(PIN_SSR,  OUTPUT); digitalWrite(PIN_SSR,  LOW);
  pinMode(PIN_OPTO, OUTPUT); digitalWrite(PIN_OPTO, LOW);

  Wire.begin(PIN_SDA, PIN_SCL);
  if (!ina219.begin()) {
    Serial.println("FATAL: INA219 not found - check wiring.");
    while (true) delay(500);
  }
  tLog("INA219 OK.");

  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASS);
  Serial.print("Connecting to WiFi");
  unsigned long wStart = millis();
  while (WiFi.status() != WL_CONNECTED) {
    delay(500);
    Serial.print(".");
    if (millis() - wStart > 15000) {
      Serial.println("\nWiFi timeout - continuing without web log.");
      break;
    }
  }
  if (WiFi.status() == WL_CONNECTED) {
    server.on("/",     handleRoot);
    server.on("/logs", handleLogs);
    server.begin();
    tLog("Web log server started.");
    tLogf("WiFi connected. Open browser: http://%s", WiFi.localIP().toString().c_str());
  } else {
    tLog("WiFi FAILED - check SSID/password.");
  }

  if (esp_now_init() != ESP_OK) {
    tLog("ESP-NOW init failed - continuing without it.");
  } else {
    esp_now_register_send_cb(onDataSent);
    esp_now_peer_info_t peerInfo = {};
    memcpy(peerInfo.peer_addr, droneMacAddress, 6);
    peerInfo.channel = 0;
    peerInfo.encrypt = false;
    if (esp_now_add_peer(&peerInfo) != ESP_OK) tLog("ESP-NOW add peer failed.");
  }

  tLog("========================================");
  tLogf("LiPo Charging Controller | %dS %s | Target: %.2fV | Max: %.2fV",
        CELL_COUNT, PACK_LABEL, TARGET_VOLTAGE, LIPO_MAX);
  tLog("========================================");

  tLog("Waiting for battery...");
  while (true) {
    startVoltage = quickRead();
    tLogf("[LIVE] %.3fV", startVoltage);
    server.handleClient();
    if (startVoltage >= LIPO_CONNECTED) {
      tLog("Battery connected.");
      break;
    }
    delay(2000);
  }

  tLog("Taking averaged reading...");
  startVoltage = readVoltage();
  if (startVoltage == VOLTAGE_SENSOR_FAULT) {
    tLog("FATAL: INA219 returned bad reading at startup.");
    while (true) { server.handleClient(); delay(100); }
  }
  tLogf("Battery voltage: %.3fV", startVoltage);

  if (startVoltage < LIPO_MIN) {
    tLog("ERROR: Voltage too low - over-discharged or wrong cell count. Check battery, then reset.");
    return;
  }
  if (startVoltage >= LIPO_MAX) {
    tLog("Battery already fully charged - no action.");
    return;
  }
  if (startVoltage >= TARGET_VOLTAGE) {
    tLog("Already at target voltage - no action.");
    return;
  }
  startCharging();
}

// ═══════════════════════════════════════════════════════════════════════════
// Loop
// ═══════════════════════════════════════════════════════════════════════════
void loop() {
  server.handleClient();
  if (!charging) return;

  unsigned long now = millis();

  if (now - lastDisplay >= DISPLAY_INTERVAL) {
    lastDisplay = now;
    float live = quickRead();
    tLogf("[LIVE] %.3fV | Target: %.3fV | Rise: +%.3fV | tHits: %d/%d | Time: %lum %lus",
          live, TARGET_VOLTAGE, live - startVoltage, targetHits, TARGET_CONFIRM,
          (now / 1000) / 60, (now / 1000) % 60);
  }

  if (now - lastMonitor >= MONITOR_INTERVAL) {
    lastMonitor = now;
    float v = readVoltage();

    if (v == VOLTAGE_SENSOR_FAULT) {
      if (sensorFaultCount >= SENSOR_FAULT_LIMIT)
        emergencyStop("INA219 unresponsive - 3 consecutive bad reads");
      return;
    }

    tLog("----------------------------------------");
    tLogf("[AVG] %.3fV | Rise: +%.3fV | tHits: %d/%d",
          v, v - startVoltage, targetHits, TARGET_CONFIRM);

    if (v >= LIPO_MAX) {
      maxHits++;
      tLogf("  SAFETY WARNING: %d/%d", maxHits, MAX_CONFIRM);
      if (maxHits >= MAX_CONFIRM) {
        tLog("SAFETY STOP - max voltage exceeded!");
        targetHits = 0;
        stopCharging();
        return;
      }
    } else {
      maxHits = 0;
    }

    if (v >= TARGET_VOLTAGE) {
      targetHits++;
      tLogf("  At/above target: %d/%d", targetHits, TARGET_CONFIRM);
      if (targetHits >= TARGET_CONFIRM) {
        tLog("Target confirmed - stopping charge.");
        stopCharging();
      }
    } else {
      targetHits = 0;
    }
    tLog("----------------------------------------");
  }
}
