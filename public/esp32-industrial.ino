/*
 * ╔═══════════════════════════════════════════════════════════════════════╗
 * ║  SMART FARM - INDUSTRIAL CONTROLLER v8.9.3-manual-absolute            ║
 * ║  Single Authority State Machine Architecture                          ║
 * ╠═══════════════════════════════════════════════════════════════════════╣
 * ║  DESIGN PRINCIPLES:                                                    ║
 * ║    1. ONE automation decision engine (no parallel controllers)         ║
 * ║    2. State-machine architecture with deterministic transitions        ║
 * ║    3. Non-blocking: ZERO delay() in main loop                         ║
 * ║    4. Single relay authority: only RelayManager writes to pins         ║
 * ║    5. Sensor manager layer: read once, filter, then decide            ║
 * ║    6. GSM alerts as async background queue                            ║
 * ║    7. Failsafe is a STATE, not a separate system                      ║
 * ║    8. Cloud = config only, ESP32 = local guardian                      ║
 * ╠═══════════════════════════════════════════════════════════════════════╣
 * ║  STATE MACHINE:                                                        ║
 * ║    BOOT → NORMAL ↔ WARNING ↔ DANGER → EMERGENCY                      ║
 * ║                                    ↕                                  ║
 * ║                              SENSOR_FAIL                              ║
 * ║  Transitions require validated sensor data + time confirmation.        ║
 * ╠═══════════════════════════════════════════════════════════════════════╣
 * ║  MODULES (all inside single control loop):                             ║
 * ║    A: Minimum Ventilation Timer (cyclic exhaust)                       ║
 * ║    B: Heater Control (age-based curve for broiler)                     ║
 * ║    C: Fogger Cooling (temp+humidity trigger)                          ║
 * ║    D: Airflow Growth (broiler age-based fan)                          ║
 * ║    E: Lighting Soft Control (PWM fade)                                ║
 * ║    F: Offline Age Increment (24h local tick)                          ║
 * ║    G: Priority System (Safety > Heat > Cool > Vent > Light)           ║
 * ║    H: Emergency Survival (cyclic fan without sensors)                 ║
 * ║    I: Hysteresis Stabilization (anti-oscillation)                     ║
 * ║    J: Sensor Validation Layer (median filter + spike rejection)       ║
 * ║    K: Power Recovery Purge (5 min post-outage ventilation)            ║
 * ║    L: GSM Alert Queue (async SMS, non-blocking)                       ║
 * ╠═══════════════════════════════════════════════════════════════════════╣
 * ║  HARDWARE (Active LOW relays — 8-Channel):                             ║
 * ║    GPIO 25 (IN1): Exhaust Fan                                         ║
 * ║    GPIO 26 (IN2): Ceiling Fan                                         ║
 * ║    GPIO 27 (IN3): Light                                               ║
 * ║    GPIO 14 (IN4): Heater                                              ║
 * ║    GPIO 12 (IN5): Fogger Solenoid                                     ║
 * ║    GPIO 13 (IN6): Alarm                                               ║
 * ║    GPIO 15 (IN7): Roof Sprinkler                                      ║
 * ║    GPIO 33 (IN8): Circulation Fan                                     ║
 * ║    GPIO 4:  DHT22 #1     GPIO 16: DHT22 #2                           ║
 * ║    GPIO 34: MQ-137 NH3   GPIO 35: ZMPT101B Voltage                   ║
 * ║    GPIO 36: LDR (optional, ambient light sensor)                       ║
 * ║    GPIO 18: YF-S201 Water Flow                                        ║
 * ║    GPIO 19: GSM RX (SIM800L TX)                                       ║
 * ║    GPIO 23: GSM TX (SIM800L RX)                                       ║
 * ║    GPIO 5:  TFT DC  (SIM800L RST → 10k pull-up to 3V3, soft reset)    ║
 * ║    GPIO 21/22/17: TFT SCK / MOSI / CS (ILI9341 2.4"-2.8" SPI)         ║
 * ╚═══════════════════════════════════════════════════════════════════════╝

 */

#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <WebServer.h>
#include <DNSServer.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>
#include <Preferences.h>

#include <DHT.h>
#include <EEPROM.h>
#include <esp_task_wdt.h>
#include <esp_system.h>
#include <rom/rtc.h>
#include <Update.h>
#include <esp_ota_ops.h>
#include <HardwareSerial.h>
#include <time.h>
#include <string.h>
#define SAFETY_ENGINE_SKIP_WDT_INIT 1   // this sketch owns the one watchdog init (WDT_TIMEOUT)
#include "esp32-safety-engine.h"
#include "mbedtls/md.h"
#include "mbedtls/base64.h"
#include "mbedtls/sha256.h"
// ── Ed25519 (OTA স্বাক্ষর যাচাই) ────────────────────────────────────────
// rweather-এর "Crypto" লাইব্রেরি ইনস্টল থাকলে স্বাক্ষর যাচাই স্বয়ংক্রিয়ভাবে
// চালু হয়। না থাকলেও ফার্মওয়্যার কম্পাইল হবে — শুধু OTA আপডেট নিরাপদভাবে
// বন্ধ থাকবে (fail-closed), ফার্মের কোনো নিয়ন্ত্রণ/সেফটি প্রভাবিত হবে না।
#if defined(__has_include)
#  if __has_include(<Ed25519.h>)
#    include <Ed25519.h>
#    define FARMEYE_HAS_ED25519 1
#  endif
#endif
#ifndef FARMEYE_HAS_ED25519
#  define FARMEYE_HAS_ED25519 0
#endif

// SHA-256 স্ট্রিম হেল্পার — ESP32-এর নিজের mbedtls ব্যবহার করে, তাই কোনো
// বাইরের লাইব্রেরি (SHA256.h) ইনস্টল করার দরকার নেই।
class Sha256Stream {
public:
  Sha256Stream() {
    mbedtls_sha256_init(&ctx_);
    mbedtls_sha256_starts_ret(&ctx_, 0);
  }
  ~Sha256Stream() { mbedtls_sha256_free(&ctx_); }
  void update(const void* data, size_t len) {
    mbedtls_sha256_update_ret(&ctx_, (const unsigned char*)data, len);
  }
  void finalize(uint8_t* out, size_t outLen) {
    uint8_t full[32];
    mbedtls_sha256_finish_ret(&ctx_, full);
    memcpy(out, full, outLen > 32 ? 32 : outLen);
  }
private:
  mbedtls_sha256_context ctx_;
};

// ═══════════════════════════════════════════════════════════════════════
// ON-BOARD TFT DISPLAY (OPTIONAL, read-only status panel)
// ঐচ্ছিক: ডিসপ্লে না থাকলে কিছুই করতে হবে না — ডিফল্ট false।
// ডিসপ্লে (ILI9341) বসালে নিচের মানটি true করুন এবং Library Manager থেকে
// "Adafruit GFX Library" + "Adafruit ILI9341" ইনস্টল করুন।
// পিন: SCK=21, MOSI=22, CS=17, DC=5 (GPIO5 v8.3-এ GSM_RST থেকে মুক্ত)।
// প্যানেল LED (ULN2803A) সম্পূর্ণ প্যাসিভ — ফার্মওয়্যারে কোনো সেটিং লাগে না।
// Display code never touches relays / safety logic.
// ═══════════════════════════════════════════════════════════════════════
#define DISPLAY_ENABLED false

// IMPORTANT: ডিসপ্লে ON করে firmware বানালে লাইব্রেরি না থাকলে compile অবশ্যই
// fail করবে। আগে silently DISPLAY_ENABLED=false হয়ে যেত; ফলে upload সফল হলেও
// panel শুধু সাদা থাকত। এখন ভুলটি upload-এর আগেই স্পষ্টভাবে ধরা পড়বে।
#if DISPLAY_ENABLED
  #include <SPI.h>
  #include <Adafruit_GFX.h>
  #include <Adafruit_ILI9341.h>
#endif


// ╔═══════════════════════════════════════════════════════════════════════╗
// ║  SECTION 1: CONFIGURATION & CONSTANTS                                 ║
// ╚═══════════════════════════════════════════════════════════════════════╝

// --- Overflow-safe elapsed time helper ---
// Uses unsigned subtraction which is inherently overflow-safe on uint32.
// millis() wraps at ~49.7 days; (now - past) always gives correct elapsed
// as long as the interval is < 49.7 days (which all our intervals are).
inline unsigned long safeElapsed(unsigned long now, unsigned long since) {
  return now - since;  // unsigned subtraction handles overflow correctly
}
// Convenience: check if interval has passed (overflow-safe)
inline bool intervalPassed(unsigned long now, unsigned long since, unsigned long interval) {
  return safeElapsed(now, since) >= interval;
}

// --- Firmware ---
const char* FIRMWARE_VERSION = "8.9.3-manual-absolute";

// Production safety: never energize AC relays during boot.
// Use a separate bench-test sketch for relay/channel verification.
#define RELAY_BOOT_SELF_TEST_ENABLED false

// ═══════════════════════════════════════════════════════════════════════
// SAFETY ENGINE TOGGLE (runtime, controlled from cloud /config)
// When false: SVL filtering, Arbiter, Hysteresis emergency bypass,
//             HSI auto-trigger, ESM force-on, Heater interlock are SKIPPED.
// ALWAYS-ON HARD FLOOR (cannot be disabled): T > HARD_FLOOR_TEMP_C
//   → Fan HIGH + Alarm ON. This is firmware self-protection for livestock.
// ═══════════════════════════════════════════════════════════════════════
bool safetyEngineEnabled = true;            // AUTO OFF: only 42°C fan + alarm remains
#define HARD_FLOOR_TEMP_C   42.0f           // never disabled — protects livestock
#define HARD_FLOOR_HYST_C    2.0f           // turn off fan only after dropping 2°C below floor
#define LEGACY_HMAC_COMPATIBILITY_GATE true // v8 secret_version=0 devices remain online during rollout
bool hardFloorActive = false;
// AUTO + safety OFF: what the operator wants for fan/alarm while the 42°C
// floor holds them ON. Restored on release; updated by every accepted command
// so a newer operator choice is never replaced by a stale snapshot.
bool floorOwned = false, floorFanIntent = false, floorAlarmIntent = false;
String floorSpeedIntent = "OFF";
// MANUAL mode siren snapshot (module-level so mode switches reset cleanly)
bool sirenForced = false, snapAlarm = false;
// Cached config persistence — survives WiFi outage & reboot
#define NVS_SAFETY_NS         "safety_cfg"
#define NVS_SAFETY_KEY        "se_enabled"
#define NVS_SAFETY_TS_KEY     "se_synced_at" // unix-ish (millis-since-epoch unknown offline → use uptime sec)
// STICKY MANUAL MODE — mode + operator relay intent survive power loss, WiFi
// loss, sensor failure and reboots. MANUAL never silently reverts to AUTO.
#define NVS_MODE_NS           "mode_state"
unsigned long lastConfigSyncMs = 0;          // millis() of last successful /config 200
unsigned long lastConfigSyncEpoch = 0;       // saved alongside cached value (0 if never)
uint16_t configFetchFailStreak = 0;          // consecutive failures (HTTP error / no WiFi)
bool safetyCachedFromNvs = false;            // true if current value came from NVS, not live cloud

// --- Pin Definitions (8-Channel Relay v2.0) ---
#define DHT_PIN              4
#define DHT2_PIN             16     // Moved from 15 to avoid relay conflict
#define DHT_TYPE             DHT22
#define MQ135_PIN            34
#define POWER_SENSE_PIN      35
#define WATER_FLOW_PIN       18     // Moved to GPIO 18 (GPIO 17 unavailable on some boards)
#define FAN_RELAY_PIN        25     // IN1: Exhaust Fan
#define CEILING_FAN_RELAY_PIN 26    // IN2: Ceiling Fan (NEW)
#define LIGHT_RELAY_PIN      27     // IN3: Light
#define HEATER_RELAY_PIN     14     // IN4: Heater
#define FOGGER_RELAY_PIN     12     // IN5: Fogger Solenoid
#define ALARM_RELAY_PIN      13     // IN6: Alarm
#define SPRINKLER_RELAY_PIN  15     // IN7: Roof Sprinkler (NEW)
#define CIRCULATION_RELAY_PIN 33    // IN8: Circulation Fan
#define STATUS_LED_PIN       2
#define MANUAL_OVERRIDE_BTN  32
#define LDR_PIN              36     // VP — ADC1_CH0, input-only, optional ambient light sensor
// Note: GPIO 14 now used by Heater relay, manual fan button removed
// LDR (Light Dependent Resistor) on GPIO 36 is OPTIONAL — auto-detected at boot

// --- GSM Pins (moved from 16/17 due to sensor remapping) ---
#define GSM_TX_PIN           23
#define GSM_RX_PIN           19
// GSM_RST_PIN removed in v8.3 — GPIO5 is now TFT_DC.
// SIM800L RST must be tied to 3V3 through a 10k pull-up on the PCB;
// module reset is issued in software (AT+CFUN=1,1).
#define GSM_BAUD             9600

// --- TFT Display Pins (ILI9341, HSPI remap; RST tied to ESP32 EN) ---
#define TFT_SCK_PIN          21
#define TFT_MOSI_PIN         22
#define TFT_CS_PIN           17
#define TFT_DC_PIN           5
#define TFT_MISO_PIN         39     // SDO(MISO) — input-only pin, needed for panel ID self-check
#define DISPLAY_REFRESH_MS   1000UL   // redraw values once per second
#define DISPLAY_PAGE_MS      5000UL   // auto-rotate pages every 5 seconds


// --- Watchdog ---
#define WDT_TIMEOUT          20  // seconds — single watchdog init (matches SafetyEngine)

// --- Timing (all millis-based, no delay) ---
#define SENSOR_READ_INTERVAL     5000UL
#define CLOUD_SYNC_INTERVAL      30000UL
#define COMMAND_CHECK_INTERVAL   1000UL   // ⚡ Reduced 5s→1s for near-realtime manual control (works with Supabase Realtime publication on device_commands)
#define CONFIG_FETCH_INTERVAL    60000UL
#define WIFI_RECONNECT_INTERVAL  60000UL   // legacy constant (kept for compatibility)
// --- WiFi auto-reconnect with exponential backoff ---
#define WIFI_BACKOFF_MIN_MS      3000UL    // first retry ~3s after a drop (was 5s)
#define WIFI_BACKOFF_MAX_MS      300000UL  // cap at 5 min
#define WIFI_RADIO_RESET_STREAK  6         // full radio power-cycle after N failed attempts
#define CLOUD_TIMEOUT            300000UL
#define SAFE_MODE_DURATION       30000UL
#define GAS_WARMUP_DURATION      300000UL   // 5 min initial warmup (MQ-137 needs 24h for full accuracy)
#define GAS_FULL_WARMUP_MS       86400000UL // 24 hours full MQ-137 stabilization
#define SENSOR_TIMEOUT           90000UL    // 90 sec invalid → SENSOR_FAIL
#define WATER_TIMEOUT            21600000UL
#define OTA_CHECK_INTERVAL       3600000UL
#define AGE_TICK_INTERVAL        86400000UL
#define MANUAL_OVERRIDE_TIMEOUT  1200000UL  // 20 minutes (matched with docs & app)
#define OFFLINE_STORE_INTERVAL   60000UL
#define STATUS_LOG_INTERVAL      60000UL
#define GSM_QUEUE_INTERVAL       5000UL
#define GSM_COOLDOWN_DEFAULT     1800000UL
#define GSM_CRITICAL_COOLDOWN_MS 120000UL  // Critical alerts resend every 2 minutes

// --- OTA Environment Stability Gate ---
#define OTA_STABILITY_WINDOW_MS  600000UL  // 10 minutes stable required before OTA
#define OTA_STABLE_TEMP_MIN      18.0f     // Must be above this
#define OTA_STABLE_TEMP_MAX      36.0f     // Must be below this

// --- Legacy Manual Override Safety Band (disabled in full manual mode) ---
#define OVERRIDE_SAFE_TEMP_MIN   26.0f
#define OVERRIDE_SAFE_TEMP_MAX   35.0f

// --- Sensor Sanity ---
#define TEMP_SANITY_MIN      0.0f
#define TEMP_SANITY_MAX      60.0f
#define HUMIDITY_SANITY_MIN  10.0f
#define HUMIDITY_SANITY_MAX  100.0f

// --- Sensor Validation Layer (Module J) ---
// ALL automation uses SVL-validated values ONLY. Raw sensor data NEVER controls relays.
// Pipeline: Raw → Store in buffer → Compute median → Spike compare vs median → Accept/Reject → Use
// Spike rejection: upward impulse only; gradual NH3 changes are accepted so the median can follow.
// NH3 confirmation: must breach threshold for 45s continuously before ANY state escalation
// Sensor timeout: 90s invalid → SENSOR_FAIL; 3min no valid → lastStableValue expires
#define SVL_MEDIAN_SIZE          5
#define SVL_SPIKE_PERCENT        500.0f       // reject only extreme upward impulses vs median
#define SVL_SPIKE_ABS_DELTA      8.0f         // ppm/°C/% minimum delta before spike logic applies
#define SVL_GRADUAL_RATE_PER_SEC 5.0f         // changes at/below this rate are treated as real drift
#define SVL_NH3_SUSTAIN_MS       45000UL
#define SVL_SENSOR_OFFLINE_MS    90000UL     // 90 sec → SENSOR_FAIL
#define SVL_LAST_GOOD_EXPIRE_MS  180000UL    // 3 min → lastStableValue expires → SENSOR_FAIL

// --- Emergency Survival ---
#define ESM_FAN_ON_MS        120000UL    // 2 min ON (max continuous ON)
#define ESM_FAN_OFF_MS       120000UL    // 2 min OFF
#define ESM_ALARM_ON_MS      30000UL
#define ESM_ALARM_OFF_MS     30000UL
#define ESM_INVALID_TIMEOUT  180000UL
#define ESM_RECOVERY_VERIFY_MS 120000UL  // 2 min stable sensors required before exit

// --- Power Recovery Purge ---
#define PURGE_OUTAGE_THRESHOLD   180000UL   // 3 min outage required
#define PURGE_DURATION           300000UL   // 5 min purge
#define PURGE_COLD_TEMP          24.0f      // Below this → reduced purge (cold-shock protection)
#define NVS_HEARTBEAT_INTERVAL   30000UL    // Write alive timestamp every 30s
#define NVS_HEARTBEAT_NS         "pwrtrack" // NVS namespace for power tracking

// --- Hysteresis ---
#define MAX_HYST_STAGES      4
#define HYST_MIN_ON_MS       60000UL
#define HYST_MIN_OFF_MS      60000UL

// --- Per-Sensor Safety Zones ---
// Instead of averaging, each sensor has an independent safety zone.
// If ANY sensor exceeds the danger threshold, emergency activates.
// This prevents a cool sensor masking a hot sensor near birds.

// --- Relay Protection (per relay) ---
// A relay may not change again within this window after ITS OWN last change
#define RELAY_PROTECTION_MS  60000UL

// --- Buffers ---
#define GAS_AVG_SIZE         10
#define SENSOR_ROLLING_SIZE  5
#define OFFLINE_BUFFER_SIZE  360  // 6+ hours @ 60s intervals
#define WATER_HISTORY_SIZE   24
#define MAX_GSM_QUEUE        8
#define MAX_PHONE_NUMBERS    5

// --- Farm Profile ---
#define FARM_PROFILE_LAYER   0
#define FARM_PROFILE_BROILER 1

// --- EEPROM ---
#define EEPROM_SIZE          512
#define EEPROM_CONFIG_ADDR   0
#define EEPROM_MAGIC_ADDR    32
#define FARM_CONFIG_MAGIC    0x46524D43

// --- NVS ---
#define NVS_NAMESPACE        "credentials"
#define NVS_OTA_NAMESPACE    "ota_terminal"
#define NVS_PROVISIONED_MAGIC 0x50524F56
#define USE_HARDCODED_TOKEN  true

// --- Network (user must configure) ---
const char* WIFI_SSID     = "YOUR_WIFI_SSID";
const char* WIFI_PASSWORD  = "YOUR_WIFI_PASSWORD";
const char* API_URL        = "https://hbwfuvqrfgtefozajyfu.supabase.co/functions/v1/esp32-api";
const char* DEVICE_TOKEN   = "YOUR_DEVICE_TOKEN";
// Phase 1 Security: HMAC secret from /provision-device claim or /rotate-device-secret.
// Leave empty for legacy devices (secret_version=0) — signing skipped, server logs warning.
const char* DEVICE_SECRET  = "";
const int   SECRET_VERSION = 0;
const char* SHED_ID        = "YOUR_SHED_ID";
const char* SHED_NAME      = "Shed A";
const char* FARM_ID        = "YOUR_FARM_ID";

// --- Threshold Constants ---
const float LAYER_TEMP_HEATER     = 18.0f;
const float LAYER_TEMP_MAX        = 27.0f;
const float LAYER_TEMP_FAN_HIGH   = 30.0f;
const float LAYER_TEMP_ALARM      = 33.0f;
const float LAYER_HUMIDITY_LOW    = 40.0f;
const float LAYER_HUMIDITY_HIGH   = 75.0f;
const float LAYER_AMMONIA_FAN     = 15.0f;
const float LAYER_AMMONIA_ALARM   = 25.0f;
const float LAYER_HSI_FAN_LOW     = 75.0f;
const float LAYER_HSI_FAN_HIGH    = 80.0f;
const float LAYER_HSI_EMERGENCY   = 85.0f;
const float LAYER_HSI_CRITICAL    = 90.0f;

const float BROILER_AMMONIA_FAN   = 20.0f;
const float BROILER_AMMONIA_ALARM = 30.0f;
const float BROILER_HSI_FAN_LOW   = 75.0f;
const float BROILER_HSI_FAN_HIGH  = 78.0f;
const float BROILER_HSI_EMERGENCY = 82.0f;
const float BROILER_HSI_CRITICAL  = 86.0f;

// --- Ceiling Fan Thresholds ---
const float CEILING_FAN_ON_TEMP   = 25.0f;   // Ceiling fan ON when temp >= 25°C
const float CEILING_FAN_OFF_TEMP  = 22.0f;   // Ceiling fan OFF when temp <= 22°C

// --- Sprinkler (Roof) Thresholds — HSI-based ---
const float SPRINKLER_HSI_ON      = 80.0f;   // Sprinkler ON when HSI >= 80
const float SPRINKLER_HSI_OFF     = 75.0f;   // Sprinkler OFF when HSI <= 75
#define SPRINKLER_CYCLE_ON_SEC    60         // 60s spray
#define SPRINKLER_CYCLE_OFF_SEC   120        // 120s pause
#define SPRINKLER_MAX_DAILY_MIN   60         // Max 60 min/day

// ╔═══════════════════════════════════════════════════════════════════════╗
// ║  SECTION 2: DATA STRUCTURES                                           ║
// ╚═══════════════════════════════════════════════════════════════════════╝

// --- State Machine ---
enum SystemState {
  STATE_BOOT,
  STATE_NORMAL,
  STATE_WARNING,
  STATE_DANGER,
  STATE_EMERGENCY,
  STATE_SENSOR_FAIL
};
const char* stateNames[] = {"BOOT","NORMAL","WARNING","DANGER","EMERGENCY","SENSOR_FAIL"};
SystemState currentState = STATE_BOOT;
SystemState previousState = STATE_BOOT;
unsigned long stateEnteredAt = 0;

// --- Farm Config (EEPROM persisted) ---
struct FarmConfig {
  int farmType;
  int chickAgeDays;
  float tempOffset;
  float nh3Offset;
};
FarmConfig farmConfig = { FARM_PROFILE_LAYER, 1, 0.0f, 0.0f };

// --- Runtime Rules ---
struct RuntimeRules {
  float tempMin, tempMax, tempTarget, tempFanHigh, tempAlarm, tempHeaterOn;
  float hsiFanLow, hsiFanHigh, hsiEmergency, hsiCritical;
  float ammoniaFan, ammoniaAlarm;
  float humidityLow, humidityHigh;
  bool useAgeBasedTemp, lightingProtection;
};
RuntimeRules rules;

// --- Module Settings ---
struct MinVentSettings {
  bool enabled; float tempThreshold; int cycleSeconds, intervalMinutes; bool ceilingFanAlwaysOn;
};
MinVentSettings minVentSettings = { true, 26.0f, 40, 5, true };

struct HeaterSettings {
  bool enabled; float layerOnTemp, layerOffTemp, tolerance, safetyMaxTemp;
};
HeaterSettings heaterSettings = { true, 20.0f, 24.0f, 0.7f, 34.0f };

struct FoggerSettings {
  bool enabled; float startTemp, startHumidityMax, stopTemp, stopHumidity; int onSeconds, pauseSeconds;
};
FoggerSettings foggerSettings = { true, 31.0f, 80.0f, 29.5f, 85.0f, 40, 120 };

struct AirflowSettings {
  bool enabled; int earlyAgeDays, midAgeDays, midOnSeconds, midIntervalMinutes, nightOnSeconds, nightIntervalMinutes;
};
AirflowSettings airflowSettings = { true, 10, 20, 30, 3, 60, 5 };

struct LightSchedule {
  bool enabled, manualOverride;
  int startHour, startMinute, endHour, endMinute;
  int fadeInMinutes, fadeOutMinutes, minBrightness, maxBrightness;
  // LDR-based control:
  // ldrMode: 0=schedule_only, 1=hybrid (schedule AND dark), 2=sensor_only (dark only)
  bool ldrEnabled;
  int ldrMode;
  float ldrThresholdLux;       // turn ON below this
  float ldrHysteresisLux;      // turn OFF above (threshold + hysteresis)
  bool ldrLightActive;         // current LDR-driven state (for hysteresis)
  // Smart Lighting v2 (synced from cloud lighting_schedule):
  float ldrDaylightOffLux;     // power-save: force OFF when ambient >= this (hybrid mode)
  int   fadeCircuits;          // 1, 2, or 3 — number of staged light circuits
  int   fadeStepGapMinutes;    // minutes between successive circuits during fade
  bool  flockTypeBroiler;      // true=broiler, false=layer (mirrors cloud flock_type)
  int   layerDarkHours;        // layer mode: hours of full dark per day
  int   broilerDarkStartMin;   // broiler night-rest window start (minute-of-day)
  int   broilerDarkEndMin;     // broiler night-rest window end (minute-of-day)
  bool  broilerAgeAuto;        // true: brood phase 1-7d = 23h light
};
LightSchedule lightSchedule = {
  true, false, 5, 0, 21, 0, 30, 30, 0, 100,
  false, 1, 50.0f, 20.0f, false,
  300.0f, 2, 5, false, 9, 23*60, 5*60, true
};

// --- Broiler Temp Curve ---
struct BroilerCurveEntry { int minDays, maxDays; float minTemp, maxTemp; };
const BroilerCurveEntry BROILER_CURVE[] = {
  {1,3,33,34},{4,7,32,32},{8,14,30,30},{15,21,28,28},{22,28,26,26},{29,35,24,24},{36,999,22,23}
};
const int BROILER_CURVE_SIZE = 7;

const float HEATER_BROILER_CURVE[][2] = {
  {3,33.5},{7,32.0},{14,30.0},{21,28.0},{28,26.0},{35,24.0},{999,22.5}
};
#define HEATER_CURVE_SIZE 7

// --- Sensor Validation Channel (defined in esp32-safety-engine.h) ---
// SVLChannel, HystStage, HystChannel are now in the header file
// to prevent Arduino IDE auto-prototype ordering issues.

// --- Relay Command (single authority) ---
struct RelayState {
  bool fan, light, alarm, heater, fogger, circulationFan, ceilingFan, sprinkler;
  String fanSpeed;
};

// --- GSM Alert Queue ---
struct GsmAlert {
  String message;
  String alertType;
  bool pending;
};

// --- Offline Buffer ---
struct OfflineRecord {
  unsigned long timestamp;
  float temperature, humidity, ammonia, waterFlow, hsi;
  bool powerOn;
  String fanSpeed, systemState;
};

// ╔═══════════════════════════════════════════════════════════════════════╗
// ║  SECTION 3: GLOBAL STATE                                              ║
// ╚═══════════════════════════════════════════════════════════════════════╝

// --- Hardware Objects ---
DHT dht(DHT_PIN, DHT_TYPE);
DHT dht2(DHT2_PIN, DHT_TYPE);
Preferences preferences;
HardwareSerial gsmSerial(2);
SafetyEngine safetyEngine;

// --- Actuator Effect Tracking (firmware-level counters for backend) ---
float tempAtFanStart = NAN, tempAtHeaterStart = NAN;
unsigned long fanOnSince = 0, heaterOnSince = 0;
int fanEffectFailures = 0, heaterEffectFailures = 0;
bool fanEffectVerified = true, heaterEffectVerified = true;

// --- Thermal Model (firmware-level) ---
float thermalExpectedTemp = 25.0f;
unsigned long lastThermalModelUpdate = 0;
bool thermalModelPlausible = true;
float thermalModelDeviation = 0.0f;
String thermalModelReason = "";
int thermalImplausibleCount = 0;

// --- Worst-Case Sensor Values ---
float worstCaseMaxTemp = 25.0f;
float worstCaseMinTemp = 25.0f;
bool worstCaseTempFresh = false;

// --- Sensor State ---
float temperature = 25.0f, humidity = 60.0f, ammonia = 0.0f;
float temperature2 = NAN, humidity2 = NAN;
float waterFlow = 0.0f, currentHSI = 0.0f;
float powerVoltageRMS = 230.0f;
float lightLux = -1.0f;          // -1 = LDR not detected/disabled
bool ldrAvailable = false;       // auto-detected at boot
bool mq135Available = false;     // NH3 (MQ-137/MQ-135) auto-detected at boot on GPIO 34
bool powerSenseAvailable = false; // ZMPT101B AC voltage module auto-detected at boot on GPIO 35

bool powerOn = true, dht2Available = false;
bool sensorErrorMode = false;
unsigned long lastValidSensor = 0;
volatile unsigned long waterPulseCount = 0;
unsigned long lastWaterPulse = 0;
bool waterFailureMode = false;

// --- SVL Channels ---
SVLChannel svlTemp     = {{0},0,0,25.0f,25.0f,0,0,true,false};
SVLChannel svlHumidity = {{0},0,0,60.0f,60.0f,0,0,true,false};
SVLChannel svlAmmonia  = {{0},0,0,0.0f,0.0f,0,0,true,false};
bool nh3ThresholdBreached = false;
unsigned long nh3ThresholdBreachStart = 0;
bool nh3VentilationConfirmed = false;

// --- Rolling Averages ---
float tempRollingBuf[SENSOR_ROLLING_SIZE] = {0};
float humRollingBuf[SENSOR_ROLLING_SIZE]  = {0};
int tempRollingIdx = 0, tempRollingCount = 0;
int humRollingIdx = 0, humRollingCount = 0;
float gasReadings[GAS_AVG_SIZE] = {0};
int gasIndex = 0, gasCount = 0;
float gasAvg10 = 0.0f;
int consecutiveHighNH3 = 0;
float lastValidAmmonia = 0.0f;
unsigned long lastAmmoniaTime = 0;
float lastVoltageRMS = 230.0f;
unsigned long lastVoltageChangeTime = 0;

// --- Gas Warmup ---
bool gasWarmupDone = false;
bool gasFullWarmupDone = false;
unsigned long gasWarmupStart = 0;

// --- Relay State (single authority) ---
RelayState relayTarget = { false, false, false, false, false, false, false, false, "OFF" };
bool fanOn = false, lightOn = false, alarmOn = false, heaterOn = false;
bool foggerOn = false, circulationFanOn = false, ceilingFanOn = false, sprinklerOn = false;
String fanSpeed = "OFF";
int lightBrightness = 0;

// --- Per-Relay Protection Timers (v8.9.2) ---
// Each relay keeps its own anti-chatter cooldown, so switching one relay
// never holds back an unrelated one.
unsigned long lastFanChangeTime = 0, lastHeaterChangeTime = 0, lastFoggerChangeTime = 0;
unsigned long lastAlarmChangeTime = 0, lastCircChangeTime = 0, lastCeilingChangeTime = 0;
unsigned long lastSprinklerChangeTime = 0;
bool relayProtectionActive = false;     // True if a relay change is being held back by its own cooldown
bool manualCommandPending = false;      // Bypass relay protection for manual commands

// --- Manual Overrides ---
bool localManualOverride = false;
bool localModeChangePending = false;   // true when physical GPIO button toggled mode, awaiting cloud ACK
// v8.8.0: MANUAL mode is ALWAYS absolute — the safety engine has no role in
// manual. The board never touches relays in manual; only the siren reacts.
inline bool manualAbsolute() { return localManualOverride; }
bool fanManualOverride = false;     unsigned long fanManualTime = 0;
bool heaterManualOverride = false;  unsigned long heaterManualTime = 0;
bool foggerManualOverride = false;  unsigned long foggerManualTime = 0;
bool circulationFanManualOverride = false; unsigned long circulationFanManualTime = 0;
bool ceilingFanManualOverride = false; unsigned long ceilingFanManualTime = 0;
bool sprinklerManualOverride = false; unsigned long sprinklerManualTime = 0;
unsigned long lightManualOverrideTime = 0;

// --- Connection State ---
bool wifiConnected = false, cloudConnected = false, failsafeMode = false;
unsigned long lastCloudSync = 0, lastWifiAttempt = 0;
// WiFi reconnect backoff state (reset to MIN on every successful link-up)
unsigned long wifiBackoffMs = WIFI_BACKOFF_MIN_MS;
uint16_t wifiFailStreak = 0;
unsigned long wifiDownSince = 0;

// --- Phase 3: Reliability counters ---
uint16_t consecutiveFailedSyncs = 0;       // Increments on /sync failure, resets on success
uint16_t consecutiveSuccessfulSyncs = 0;   // Used for failsafe auto-recovery (need >=3)
unsigned long lastInvariantBreachAt = 0;   // millis() of last hardware safety breach (>38°C, NH3>50, etc.)

// --- Phase 3: Command idempotency cache (NVS-backed ring) ---
#define CMD_HISTORY_SIZE 50
String cmdHistory[CMD_HISTORY_SIZE];
int cmdHistoryHead = 0;
bool cmdHistoryLoaded = false;

// --- Boot/Safe Mode ---
bool stabilizingMode = true;
unsigned long stabilizingEndTime = 0;
bool safeModeActive = false;
unsigned long safeModeEndTime = 0;
String restartReason = "UNKNOWN";
int totalRestarts = 0;
bool wasWatchdogReset = false;

// --- Emergency Survival Mode ---
bool emergencySurvivalMode = false;
unsigned long emergencySurvivalStart = 0;
bool esmFanOn = false;
bool esmTriggeredByWatchdog = false, esmTriggeredByReboot = false;
String esmTriggerReason = "";
bool invalidReadingsActive = false;
unsigned long invalidReadingsStart = 0;

// ESM cycle timer (independent, never reset by state machine updates)
unsigned long esmCycleOrigin = 0;       // Fixed origin for fan cycle timing

// ESM recovery verification (2 min stable before exit)
bool esmRecoveryStarted = false;        // True when sensors first become valid
unsigned long esmRecoveryStartTime = 0; // When recovery verification began

// --- Power Recovery Purge ---
bool purgeActive = false;
unsigned long purgeStartTime = 0;
bool purgeColdMode = false;            // True if temp below brooding safety → reduced vent
unsigned long lastNvsHeartbeat = 0;    // Last NVS alive timestamp write
unsigned long measuredOutageDuration = 0; // Actual outage duration from NVS

// --- Hysteresis Channels ---
HystChannel hystFan = {"FAN", {
  {30,28,false,0,0,HYST_MIN_ON_MS,HYST_MIN_OFF_MS},
  {32,30,false,0,0,HYST_MIN_ON_MS,HYST_MIN_OFF_MS},
  {34,32,false,0,0,HYST_MIN_ON_MS,HYST_MIN_OFF_MS},
  {0,0,false,0,0,HYST_MIN_ON_MS,HYST_MIN_OFF_MS}
}, 3, 0};
HystChannel hystHeater = {"HEATER", {
  {20,22,false,0,0,HYST_MIN_ON_MS,HYST_MIN_OFF_MS},
  {0,0,false,0,0,HYST_MIN_ON_MS,HYST_MIN_OFF_MS},
  {0,0,false,0,0,HYST_MIN_ON_MS,HYST_MIN_OFF_MS},
  {0,0,false,0,0,HYST_MIN_ON_MS,HYST_MIN_OFF_MS}
}, 1, 0};
HystChannel hystFogger = {"FOGGER", {
  {32,30,false,0,0,HYST_MIN_ON_MS,HYST_MIN_OFF_MS},
  {0,0,false,0,0,HYST_MIN_ON_MS,HYST_MIN_OFF_MS},
  {0,0,false,0,0,HYST_MIN_ON_MS,HYST_MIN_OFF_MS},
  {0,0,false,0,0,HYST_MIN_ON_MS,HYST_MIN_OFF_MS}
}, 1, 0};
HystChannel hystAlarm = {"ALARM", {
  {35,33,false,0,0,HYST_MIN_ON_MS,HYST_MIN_OFF_MS},
  {0,0,false,0,0,HYST_MIN_ON_MS,HYST_MIN_OFF_MS},
  {0,0,false,0,0,HYST_MIN_ON_MS,HYST_MIN_OFF_MS},
  {0,0,false,0,0,HYST_MIN_ON_MS,HYST_MIN_OFF_MS}
}, 1, 0};

// --- Min Vent State ---
bool minVentActive = false, minVentInCycle = false;
unsigned long minVentCycleStart = 0, lastMinVentCycle = 0;

// --- Fogger State ---
bool foggerActive = false, foggerInSpray = false;
unsigned long foggerSprayStart = 0, foggerPauseStart = 0;
int foggerCycleCount = 0;

// --- Airflow State ---
bool airflowInCycle = false;
unsigned long airflowCycleStart = 0, lastAirflowCycle = 0;

// --- Lighting Fade State ---
int targetBrightness = 0, fadeStartBrightness = 0;
unsigned long fadeStartTime = 0;
bool fadeInProgress = false;
bool lightWasOn = false;
unsigned long lightOffStartTime = 0;
bool lightingAlertActive = false;
#define LIGHTING_ALERT_DELAY 600000UL

// --- Time ---
int currentHour = 12, currentMinute = 0;
int syncedBaseMinuteOfDay = -1;      // minute-of-day captured at last cloud time sync
unsigned long lastTimeSync = 0;
bool timeValid = false;

// --- Age Tracking ---
unsigned long lastAgeTickMillis = 0, lastAgeSyncMillis = 0;
unsigned long lastAgeIncreaseMillis = 0, lastServerAgeSyncTime = 0;
int lastServerSyncedAge = 0;
String ageSource = "LOCAL";
bool ageFromServer = false;
bool configLoaded = false;

// --- Credentials (NVS) ---
String activeDeviceToken = "", activeWifiSSID = "", activeWifiPassword = "";
String activeDeviceSecret = "";
int    activeSecretVersion = 0;
String activeShedId = "", activeShedName = "", activeFarmId = "";
bool nvsProvisioned = false;

// --- WiFi self-service (setup hotspot + cloud "set_wifi" command) ---------
// Goal: changing the router/password must NEVER require re-flashing.
//  * Credentials saved by the user (portal or cloud) win over the compiled-in
//    WIFI_SSID/WIFI_PASSWORD, so a re-flash does not silently undo them.
//  * The previous working network is kept as a backup: a wrong new password
//    reverts automatically instead of stranding the board.
//  * Relays, sensors and every hardcoded safety invariant keep running while
//    the setup hotspot is open — the portal only writes WiFi fields.
String backupWifiSSID = "", backupWifiPassword = "";
bool   wifiUserProvisioned = false;
bool   wifiPortalActive = false;
bool   wifiPortalUserRequested = false;   // opened on purpose (double reset) → never auto-closes on WiFi connect
bool   wifiPortalAutoOpened = false;
unsigned long wifiPortalStartMs = 0;
bool   wifiTrialPending = false;
unsigned long wifiTrialStartMs = 0;
WebServer* wifiPortalServer = nullptr;
#define WIFI_PORTAL_AP_PASSWORD   "farmeye2026"
#define WIFI_PORTAL_TIMEOUT_MS    (15UL * 60UL * 1000UL)   // auto-close after 15 min
#define WIFI_PORTAL_OFFLINE_MS    (2UL * 60UL * 1000UL)    // open after 2 min offline
#define WIFI_TRIAL_TIMEOUT_MS     (90UL * 1000UL)          // new creds must connect in 90s


// --- OTA ---
bool otaInProgress = false;
int otaProgress = 0;
String otaStatus = "idle", otaAvailableVersion = "", otaPendingUrl = "", otaPendingChecksum = "";
String otaPendingSha256 = "", otaPendingSignature = "", otaPendingSigningKey = "";
String otaPendingAssignmentId = "", otaPendingFirmwareId = "";
int otaPendingSize = 0;
unsigned long lastOTACheck = 0;
bool otaBootPendingHealthy = false;
unsigned long otaBootValidationStart = 0;
#define OTA_HEALTHY_BOOT_WINDOW_MS 60000UL    // earliest moment a new image may be confirmed
#define OTA_HEALTHY_BOOT_MAX_MS    300000UL   // still unhealthy after this → roll back
// This identity remains in NVS across restart/rollback. It is cleared only
// after ota-firmware-v8 acknowledges the terminal boot report.
String otaTerminalAssignmentId = "", otaTerminalFirmwareId = "", otaTerminalTargetVersion = "", otaTerminalError = "";
bool otaTerminalReportPending = false;
bool otaTerminalReportSuccess = false;
unsigned long lastOtaTerminalReportAttempt = 0;

// This key is intentionally provisioned at release time, never generated in a
// browser or stored in the OTA metadata. An all-zero key fails closed until the
// production Ed25519 public key is inserted by the release owner.
static const uint8_t OTA_TRUSTED_PUBLIC_KEY[32] = {
  0x37, 0x0B, 0x58, 0xEF, 0xEB, 0x2E, 0x18, 0x90,
  0xBD, 0xB1, 0x0F, 0x91, 0x3A, 0x80, 0x2F, 0x29,
  0xE3, 0x18, 0x40, 0xC9, 0x92, 0x8B, 0xDF, 0x23,
  0x5A, 0x25, 0xF1, 0x3D, 0x0A, 0x8D, 0x62, 0x6F
};
static_assert(sizeof(OTA_TRUSTED_PUBLIC_KEY) == 32, "V8 OTA key must be 32 raw bytes");

// --- OTA Environment Stability Tracking ---
bool otaEnvironmentStable = false;
unsigned long otaStableStartTime = 0;  // When environment first became stable

// --- Offline Buffer ---
OfflineRecord offlineBuffer[OFFLINE_BUFFER_SIZE];
int offlineBufHead = 0, offlineBufCount = 0;
unsigned long lastOfflineStore = 0;

// --- Water Analytics ---
float waterFlowHistory[WATER_HISTORY_SIZE] = {0};
int waterHistIndex = 0, waterHistCount = 0;
float waterRollingAvg = 0.0f, water2hAvg = 0.0f;
int waterAnomalyConsecutive = 0;
unsigned long lastWaterHistUpdate = 0;
bool waterAnomalyAlertSent = false;

// --- Timing Trackers ---
unsigned long lastSensorRead = 0, lastCloudSyncAttempt = 0;
// Instant relay-change push (manual + auto) — see loop()
#define RELAY_PUSH_MIN_INTERVAL 3000UL
uint8_t       lastPushedRelaySignature = 0xFF;   // 0xFF = unknown → first push always fires
unsigned long lastRelayPush = 0;
unsigned long lastCommandCheck = 0, lastConfigFetch = 0;
unsigned long lastStatusLog = 0, lastOnlineCheck = 0;
unsigned long lastGsmQueueCheck = 0;
unsigned long onlineDurationSec = 0, offlineDurationSec = 0;
bool configSynced = false;
int64_t cachedSettingsVersion = 0;

// --- GSM State ---
bool gsmInitialized = false, gsmNetworkReady = false;
bool smsEnabled = true;
bool smsAlertTemp = true, smsAlertHumidity = true, smsAlertAmmonia = true;
bool smsAlertPower = true, smsAlertWater = true;
String phoneNumbers[MAX_PHONE_NUMBERS];
int phoneNumberCount = 0;
unsigned long smsCooldownMs = GSM_COOLDOWN_DEFAULT;
unsigned long lastSmsSentTime = 0;
GsmAlert gsmQueue[MAX_GSM_QUEUE];
int gsmQueueHead = 0, gsmQueueTail = 0;

// ╔═══════════════════════════════════════════════════════════════════════╗
// ║  SECTION 4: FORWARD DECLARATIONS                                      ║
// ╚═══════════════════════════════════════════════════════════════════════╝

// Helpers
bool isLayer();
bool isBroiler();
String getFarmTypeStr();
float calculateHSI(float t, float h);
float getHeaterTargetTemp(int age);
void printFarmProfile();

// State Machine
void transitionTo(SystemState newState, String reason);
SystemState evaluateState();

// Sensor Manager
void sensorManagerTick();
float readTempFiltered();
float readHumidityFiltered();
float readGasFiltered();
float readPowerVoltageRMS();
bool checkPowerFailure();
bool detectPowerSensor();
void calculateWaterFlow();

// SVL
float svlProcessReading(SVLChannel &ch, float rawValue);
float svlGetMedian(SVLChannel &ch);
void svlCheckAmmoniaThreshold(float nh3, float threshold);
void svlCheckSensorOffline();

// Relay Manager (SINGLE AUTHORITY)
void relayManagerApply();
void requestFan(bool on, String speed);
void requestAlarm(bool on);
void requestHeater(bool on);
void requestFogger(bool on);
void requestCirculationFan(bool on);
void requestCeilingFan(bool on);
void requestSprinkler(bool on);
void requestLight(int brightness);
bool forceApplyManualRelay(String type, bool value);

// Automation Engine
void automationEngineTick();
void runControlLogic();
void advancedHeaterControl();
void foggerControl();
void checkMinimumVentilation();
void broilerAirflowControl();
void controlLighting();
void updateLightingWithFade();

// Hysteresis
int evaluateHysteresisChannel(HystChannel &ch, float val, bool inverted);
void updateHysteresisThresholds();

// Rules
void loadLayerRules();
void loadBroilerRules();

// Ceiling Fan & Sprinkler
void ceilingFanControl();
void sprinklerControl();

// Emergency / Purge
void checkEmergencyTriggers();
void checkEmergencyRecovery();
void runEmergencySurvivalCycles();
void enterESM(String reason);
void startPowerRecoveryPurge(unsigned long outageDuration);
void checkPowerRecoveryPurge();
void nvsWriteAliveTimestamp();
unsigned long nvsReadOutageDuration();

// Network
void connectWiFi();
// WiFi self-service
void saveWifiCredentialsToNVS(const String& ssid, const String& pass, bool userSet);
void applyNewWifiCredentials(const String& ssid, const String& pass, const char* source);
void checkWifiTrial();
void startWifiPortal(const char* reason);
void stopWifiPortal(const char* reason);
void wifiPortalTick();
void checkDoubleResetPortalRequest();
void clearDoubleResetFlag();

void syncWithCloud();
void fetchConfig();
void loadCachedSafetyEngine();
void saveCachedSafetyEngine(bool val);
void checkCommands();
void handleCloudResponse(String response);
bool validateCloudConfig(JsonDocument& doc);

// Farm Profile / EEPROM
void loadFarmProfile();
void saveFarmProfile();
void updateAge(int newAge);
void updateAgeFromServer(int newAge);
void checkOfflineAgeIncrement();
void loadAgeTickTime();
void saveAgeTickTime();

// NVS
bool isNVSProvisioned();
void loadCredentialsFromNVS();
void saveCredentialsToNVS();
void provisionFromHardcoded();

// OTA (Industrial Safe)
void validateBootPartition();
void checkOTAUpdate();
void performOTAUpdate();
void markHealthyBootIfReady();
void loadOtaTerminalState();
bool persistOtaAssignment();
bool persistOtaValidated();
bool persistOtaCancelled();
void flushOtaTerminalReport();
bool compareVersions(String current, String target);
uint32_t calculateCRC32(uint8_t* data, size_t length);
uint32_t calculateStreamCRC32(const esp_partition_t* partition, size_t size);

// GSM
void gsmInit();

// Display (read-only status panel)
void displayInit();
void displayManagerTick();

void gsmQueueAlert(String alertType, String message);
void gsmProcessQueue();
bool gsmSendSMS(String phone, String message);
void loadSmsSettings();
void saveSmsSettings();

// Offline Buffer
void offlineBufferStore();
void offlineBufferSync();

// Phase 3: Idempotency
void loadCmdHistory();
bool isCommandAlreadyApplied(const String &id);
void recordAppliedCommand(const String &id);

// Water
void waterFlowTick();
void checkWaterAnomaly();

// Misc
String detectRestartReason();
bool isPowerRelatedRestart();
void updateStatusLED();

// ISR
void IRAM_ATTR waterPulseISR();

// Backend Safety Engine Integration
void callBackendSafetyEngine();
void updateActuatorEffectTracking();
void updateThermalModel();
void updateWorstCaseSensors();

// Forensic Logging
void recordForensicEntry(String eventType, String eventDetail);
void recordRelayMismatch();

// ─── Forensic logging state ───
#define FORENSIC_LOG_INTERVAL_MS      60000UL   // Periodic log every 60s
#define FORENSIC_MISMATCH_INTERVAL_MS 10000UL   // Mismatch check every 10s
unsigned long lastForensicLog = 0;
unsigned long lastMismatchCheck = 0;

// Env response tracking (1min and 5min deltas)
float tempHistory1min[6] = {0};  // 6 slots × 10s = 60s history
float tempHistory5min[30] = {0}; // 30 slots × 10s = 300s history
float humHistory1min[6] = {0};
int tempHistIdx = 0;
int tempHist5Idx = 0;
unsigned long lastHistUpdate = 0;

void updateEnvironmentHistory() {
  unsigned long now = millis();
  if (!intervalPassed(now, lastHistUpdate, 10000UL)) return;
  lastHistUpdate = now;
  
  tempHistory1min[tempHistIdx % 6] = temperature;
  humHistory1min[tempHistIdx % 6] = humidity;
  tempHistIdx++;
  
  tempHistory5min[tempHist5Idx % 30] = temperature;
  tempHist5Idx++;
}

float getTempDelta1min() {
  if (tempHistIdx < 6) return 0;
  return temperature - tempHistory1min[(tempHistIdx - 6) % 6];
}

float getTempDelta5min() {
  if (tempHist5Idx < 30) return 0;
  return temperature - tempHistory5min[(tempHist5Idx - 30) % 30];
}

float getHumDelta1min() {
  if (tempHistIdx < 6) return 0;
  return humidity - humHistory1min[(tempHistIdx - 6) % 6];
}

// ╔═══════════════════════════════════════════════════════════════════════╗
// ║  SECTION 5: HELPER FUNCTIONS                                          ║
// ╚═══════════════════════════════════════════════════════════════════════╝

bool isLayer()  { return farmConfig.farmType == FARM_PROFILE_LAYER; }
bool isBroiler(){ return farmConfig.farmType == FARM_PROFILE_BROILER; }
String getFarmTypeStr() { return isLayer() ? "LAYER" : "BROILER"; }

float calculateHSI(float t, float h) {
  return 0.8f * t + (h / 100.0f) * (t - 14.4f) + 46.4f;
}

float getHeaterTargetTemp(int age) {
  for (int i = 0; i < HEATER_CURVE_SIZE; i++) {
    if (age <= (int)HEATER_BROILER_CURVE[i][0]) return HEATER_BROILER_CURVE[i][1];
  }
  return 22.5f;
}

float getBroilerTargetTemp(int age) {
  for (int i = 0; i < BROILER_CURVE_SIZE; i++) {
    if (age >= BROILER_CURVE[i].minDays && age <= BROILER_CURVE[i].maxDays) {
      return (BROILER_CURVE[i].minTemp + BROILER_CURVE[i].maxTemp) / 2.0f;
    }
  }
  return 22.5f;
}

String detectRestartReason() {
  esp_reset_reason_t r = esp_reset_reason();
  switch (r) {
    case ESP_RST_POWERON: case ESP_RST_EXT: return "POWER_EVENT";
    case ESP_RST_SW: return "SOFTWARE";
    case ESP_RST_PANIC: return "PANIC";
    case ESP_RST_INT_WDT: case ESP_RST_TASK_WDT: case ESP_RST_WDT: return "WATCHDOG";
    case ESP_RST_BROWNOUT: return "BROWNOUT";
    default: return "UNKNOWN";
  }
}

bool isPowerRelatedRestart() {
  return (restartReason == "POWER_EVENT" || restartReason == "BROWNOUT" || restartReason == "WATCHDOG");
}

portMUX_TYPE waterMux = portMUX_INITIALIZER_UNLOCKED;
void IRAM_ATTR waterPulseISR() {
  portENTER_CRITICAL_ISR(&waterMux);
  waterPulseCount++;
  portEXIT_CRITICAL_ISR(&waterMux);
}

void printFarmProfile() {
  Serial.printf("  Farm Type: %s\n", getFarmTypeStr().c_str());
  Serial.printf("  Bird Age: Day %d\n", farmConfig.chickAgeDays);
  Serial.printf("  Temp Offset: %.1f°C, NH3 Offset: %.1f ppm\n", farmConfig.tempOffset, farmConfig.nh3Offset);
}

void estimateLocalTime() {
  if (!timeValid) {
    unsigned long uptimeMin = millis() / 60000;
    int est = (12 * 60 + uptimeMin) % 1440;
    currentHour = est / 60;
    currentMinute = est % 60;
  } else {
    // Always project from the SYNCED base, never from the already-advanced
    // value — otherwise every tick re-adds the elapsed minutes and the clock
    // runs far too fast (broke layer light schedules).
    if (syncedBaseMinuteOfDay < 0) syncedBaseMinuteOfDay = currentHour * 60 + currentMinute;
    unsigned long sinceSyncMin = (millis() - lastTimeSync) / 60000UL;
    int total = (int)((syncedBaseMinuteOfDay + (long)sinceSyncMin) % 1440);
    currentHour = total / 60;
    currentMinute = total % 60;
  }
}

// ╔═══════════════════════════════════════════════════════════════════════╗
// ║  SECTION 6: STATE MACHINE                                             ║
// ╚═══════════════════════════════════════════════════════════════════════╝

// State transition with timer gating
// ⚠️ Downward transitions (e.g. DANGER→WARNING→NORMAL) are blocked until
//    minimumOnTime (60s) has elapsed in current state. This prevents oscillation.
//    Upward transitions (escalation to higher danger) are always allowed immediately.
//    Blocked transitions are SILENT — no log spam.
void transitionTo(SystemState newState, String reason) {
  if (newState == currentState) return;
  unsigned long now = millis();
  
  // Upward escalation is always immediate (safety first)
  bool isEscalation = (int)newState > (int)currentState;
  // SENSOR_FAIL is always immediate
  bool isSensorFail = (newState == STATE_SENSOR_FAIL);
  
  if (!isEscalation && !isSensorFail) {
    // Downward transition: gate by minimum dwell time in current state
    unsigned long dwellTime = now - stateEnteredAt;
    if (dwellTime < HYST_MIN_ON_MS) {
      // Blocked: not enough time in current state. SILENT — no log.
      return;
    }
  }
  
  previousState = currentState;
  currentState = newState;
  stateEnteredAt = now;
  Serial.printf("\n⚡ STATE: %s → %s [%s]\n", stateNames[previousState], stateNames[newState], reason.c_str());
}

// Evaluate current sensor data and determine correct state
// ⚠️ CRITICAL: Only SVL-validated values are used here. NH3 state transitions
//    require 45-second confirmation (nh3VentilationConfirmed) before ANY escalation.
SystemState evaluateState() {
  // SENSOR_FAIL takes priority if sensors offline or lastStableValue expired
  if (svlTemp.isOffline || svlHumidity.isOffline || sensorErrorMode) {
    return STATE_SENSOR_FAIL;
  }
  
  // Emergency Survival Mode active
  if (emergencySurvivalMode) return STATE_EMERGENCY;
  
  // Purge active
  if (purgeActive) return STATE_WARNING;
  
  // ═══════════════════════════════════════════════════════════════
  // PER-SENSOR SAFETY ZONES:
  // Use worstCaseMaxTemp (hottest sensor) for ALL heat danger decisions.
  // If ANY sensor shows danger, system responds — prevents masking.
  // ═══════════════════════════════════════════════════════════════
  float safetyTemp = dht2Available ? worstCaseMaxTemp : temperature;
  float safetyHSI = calculateHSI(safetyTemp, humidity);
  
  // HSI / Temperature based (using worst-case)
  if (safetyHSI > rules.hsiCritical || safetyTemp > rules.tempAlarm) return STATE_EMERGENCY;
  if (safetyHSI > rules.hsiEmergency || safetyTemp > rules.tempFanHigh) return STATE_DANGER;
  
  // NH3: ALL state escalation requires 45s confirmation
  if (ammonia > rules.ammoniaAlarm && nh3VentilationConfirmed) return STATE_DANGER;
  if (ammonia > rules.ammoniaFan && nh3VentilationConfirmed) return STATE_WARNING;
  
  if (safetyHSI > rules.hsiFanHigh) return STATE_WARNING;
  if (safetyHSI > rules.hsiFanLow) return STATE_WARNING;
  
  return STATE_NORMAL;
}

// ╔═══════════════════════════════════════════════════════════════════════╗
// ║  SECTION 7: SENSOR MANAGER (read once, filter, provide to engine)     ║
// ╚═══════════════════════════════════════════════════════════════════════╝

// v8.9.2: one read per sensor tick, no busy-wait. A DHT22 only refreshes every
// 2s, so repeating the read inside one tick returned the same sample and just
// stalled the loop (and the 500ms safety arbiter). Spike rejection is done by
// the SVL filter in sensorManagerTick().
float readSingleDHTTemp(DHT &sensor) {
  esp_task_wdt_reset();
  float t = sensor.readTemperature();
  if (!isnan(t) && t >= TEMP_SANITY_MIN && t <= TEMP_SANITY_MAX) return t;
  return NAN;
}

float readSingleDHTHum(DHT &sensor) {
  esp_task_wdt_reset();
  float h = sensor.readHumidity();
  if (!isnan(h) && h >= HUMIDITY_SANITY_MIN && h <= HUMIDITY_SANITY_MAX) return h;
  return NAN;
}

float readTempFiltered() {
  static uint8_t dht2FailCount = 0;
  float a1 = readSingleDHTTemp(dht);
  float a2 = NAN;
  if (dht2Available) {
    a2 = readSingleDHTTemp(dht2);
    if (!isnan(a2)) {
      temperature2 = a2;
      dht2FailCount = 0;
    } else if (++dht2FailCount >= 3) {
      temperature2 = NAN;
    }
  }
  
  // Update worst-case sensor values BEFORE averaging
  if (!isnan(a1) && !isnan(a2)) {
    worstCaseMaxTemp = max(a1, a2);  // Use MAX for cooling/overheat decisions
    worstCaseMinTemp = min(a1, a2);  // Use MIN for heating decisions
    worstCaseTempFresh = true;
    
    // ═══ FIX #4: DHT22 Cross-Validation Alert ═══
    // If two sensors differ by 3°C+, one may be faulty or misplaced
    float sensorDelta = abs(a1 - a2);
    if (sensorDelta >= 3.0f) {
      static unsigned long lastCrossValAlert = 0;
      if (millis() - lastCrossValAlert > 1800000UL) { // Alert max every 30 min
        lastCrossValAlert = millis();
        Serial.printf("⚠️ DHT22 CROSS-VALIDATION: Sensor1=%.1f°C Sensor2=%.1f°C (Δ=%.1f°C) — check placement!\n", a1, a2, sensorDelta);
        gsmQueueAlert("sensor", "⚠️ DHT22 সেন্সর পার্থক্য " + String(sensorDelta, 1) + "°C! S1=" + String(a1, 1) + " S2=" + String(a2, 1) + " — চেক করুন");
      }
    }
    
    return (a1 + a2) / 2.0f;
  }
  if (!isnan(a1)) { worstCaseMaxTemp = a1; worstCaseMinTemp = a1; worstCaseTempFresh = true; return a1; }
  if (!isnan(a2)) { worstCaseMaxTemp = a2; worstCaseMinTemp = a2; worstCaseTempFresh = true; return a2; }
  worstCaseTempFresh = false;
  return NAN;
}

float readHumidityFiltered() {
  float a1 = readSingleDHTHum(dht);
  float a2 = NAN;
  if (dht2Available) { a2 = readSingleDHTHum(dht2); if (!isnan(a2)) humidity2 = a2; }
  if (!isnan(a1) && !isnan(a2)) return (a1 + a2) / 2.0f;
  if (!isnan(a1)) return a1;
  if (!isnan(a2)) return a2;
  return NAN;
}

float readGasFiltered() {
  if (!mq135Available) return 0;   // sensor not connected → no fake ppm from floating ADC pin
  if (!gasWarmupDone) return 0;
  float total = 0;
  for (int i = 0; i < 10; i++) { total += analogRead(MQ135_PIN); esp_task_wdt_reset(); delayMicroseconds(500); }
  return total / 10.0f;
}

// Auto-detect NH3 gas sensor on GPIO 34.
// A connected MQ-137/MQ-135 always pulls the ADC to a mid-range value.
// A floating (disconnected) pin sits at rail (≈0 or ≈4095) or jitters randomly.
bool detectMQ135() {
  pinMode(MQ135_PIN, INPUT);
  int lo = 4095, hi = 0;
  for (int i = 0; i < 16; i++) {
    int r = analogRead(MQ135_PIN);
    if (r < lo) lo = r;
    if (r > hi) hi = r;
    delay(5);
  }
  int mid = (lo + hi) / 2;
  if (mid < 40 || mid > 4050) return false;     // stuck at a rail → nothing connected
  if ((hi - lo) > 800) return false;            // wild jitter → floating pin
  return true;
}



// --- LDR (Optional Ambient Light Sensor on GPIO 36) ---
// Wiring: 3.3V → LDR → GPIO 36 → 10kΩ → GND
// Higher light = lower LDR resistance = higher ADC voltage
// Approximate lux conversion (LDR is non-linear, this is rough estimate)
float readLightLux() {
  if (!ldrAvailable) return -1.0f;
  long total = 0;
  for (int i = 0; i < 8; i++) { total += analogRead(LDR_PIN); delayMicroseconds(200); }
  float adc = total / 8.0f;                    // 0-4095
  float voltage = (adc / 4095.0f) * 3.3f;      // 0-3.3V
  // Rough lux estimation (calibrate per LDR model):
  // Dark (~0.1V) = ~1 lux, Indoor (~1.5V) = ~100 lux, Bright (~3V) = ~1000+ lux
  float lux = pow(10.0f, voltage * 1.2f) - 1.0f;
  if (lux < 0) lux = 0;
  if (lux > 10000) lux = 10000;
  return lux;
}

// Auto-detect LDR at boot (read several times, check for variation)
bool detectLDR() {
  pinMode(LDR_PIN, INPUT);
  int reading1 = analogRead(LDR_PIN);
  // Non-blocking 50ms settle (boot-time, but keep pattern consistent)
  { unsigned long w = millis(); while (millis() - w < 50) { esp_task_wdt_reset(); yield(); } }
  int reading2 = analogRead(LDR_PIN);
  // If both readings are 0 or both are 4095, sensor likely not connected (floating or shorted)
  if ((reading1 < 10 && reading2 < 10) || (reading1 > 4080 && reading2 > 4080)) {
    return false;
  }
  return true;
}

bool isAmmoniaSpikeDetected(float v) {
  unsigned long now = millis();
  if (lastAmmoniaTime == 0) { lastValidAmmonia = v; lastAmmoniaTime = now; return false; }
  if (now - lastAmmoniaTime < 2000 && lastValidAmmonia > 0) {
    float pct = abs(v - lastValidAmmonia) / lastValidAmmonia;
    if (pct > 0.50f) return true;
  }
  lastValidAmmonia = v; lastAmmoniaTime = now;
  return false;
}

float calculateGasMovingAvg(float v) {
  if (isAmmoniaSpikeDetected(v)) return gasAvg10;
  gasReadings[gasIndex] = v;
  gasIndex = (gasIndex + 1) % GAS_AVG_SIZE;
  if (gasCount < GAS_AVG_SIZE) gasCount++;
  float sum = 0; for (int i = 0; i < gasCount; i++) sum += gasReadings[i];
  gasAvg10 = sum / gasCount;
  return gasAvg10;
}

float addToTempRolling(float v) {
  if (isnan(v) || v < TEMP_SANITY_MIN || v > TEMP_SANITY_MAX) {
    return NAN;
  }
  tempRollingBuf[tempRollingIdx] = v;
  tempRollingIdx = (tempRollingIdx + 1) % SENSOR_ROLLING_SIZE;
  if (tempRollingCount < SENSOR_ROLLING_SIZE) tempRollingCount++;
  float s=0; for(int i=0;i<tempRollingCount;i++) s+=tempRollingBuf[i]; return s/tempRollingCount;
}

float addToHumRolling(float v) {
  if (isnan(v) || v < HUMIDITY_SANITY_MIN || v > HUMIDITY_SANITY_MAX) {
    return NAN;
  }
  humRollingBuf[humRollingIdx] = v;
  humRollingIdx = (humRollingIdx + 1) % SENSOR_ROLLING_SIZE;
  if (humRollingCount < SENSOR_ROLLING_SIZE) humRollingCount++;
  float s=0; for(int i=0;i<humRollingCount;i++) s+=humRollingBuf[i]; return s/humRollingCount;
}

// Auto-detect ZMPT101B AC voltage module on GPIO 35.
// A powered ZMPT101B biases its output near Vcc/2 (~1600-2500 even during mains outage);
// a floating/missing/grounded pin sits at rails or swings widely without clean bias.
bool detectPowerSensor() {
  pinMode(POWER_SENSE_PIN, INPUT);
  long sum = 0;
  int lo = 4095, hi = 0;
  for (int i = 0; i < 50; i++) {
    int s = analogRead(POWER_SENSE_PIN);
    sum += s;
    if (s < lo) lo = s;
    if (s > hi) hi = s;
    delayMicroseconds(400);
  }
  int avg = (int)(sum / 50);
  return (avg >= 500 && avg <= 3600 && (hi - lo) <= 3200);
}

float readPowerVoltageRMS() {
  int samples[50];
  long sum = 0;
  for (int i = 0; i < 50; i++) {
    samples[i] = analogRead(POWER_SENSE_PIN);
    sum += samples[i];
    delayMicroseconds(400);
  }
  float dc = sum / 50.0f;
  float sumSq = 0.0f;
  for (int i = 0; i < 50; i++) {
    float v = samples[i] - dc;
    sumSq += v * v;
  }
  float rms = sqrt(sumSq / 50.0f);
  return (rms / 300.0f) * 230.0f;
}

bool isVoltageSpikeDetected(float v) {
  unsigned long now = millis();
  float change = abs(v - lastVoltageRMS);
  if (change > 20 && (now - lastVoltageChangeTime) < 1000) return true;
  if (change > 5) lastVoltageChangeTime = now;
  lastVoltageRMS = v;
  return false;
}

static unsigned long lowVoltageSince = 0;
static bool powerFailConfirmed = false;

bool checkPowerFailure() {
  if (!powerSenseAvailable) {
    powerVoltageRMS = 230.0f;
    lowVoltageSince = 0;
    powerFailConfirmed = false;
    return false;
  }
  float v = readPowerVoltageRMS();
  if (isVoltageSpikeDetected(v)) return powerFailConfirmed;
  powerVoltageRMS = v;
  bool low = v < 180.0f;
  if (low) {
    if (lowVoltageSince == 0) lowVoltageSince = millis();
    else if (millis() - lowVoltageSince > 5000) { powerFailConfirmed = true; return true; }
  } else { lowVoltageSince = 0; powerFailConfirmed = false; }
  return false;
}

// ╔═══════════════════════════════════════════════════════════════════════╗
// ║  MODULE J: SENSOR VALIDATION LAYER (SVL) v2.0                          ║
// ║  ⚠️ ALL state machine decisions use SVL output ONLY.                    ║
// ║  Raw sensor values NEVER reach automation or relay control.            ║
// ║                                                                        ║
// ║  Pipeline: Raw → Store in buffer → Median[5] → Spike compare vs       ║
// ║            median → Accept or Reject → lastStableValue updated         ║
// ║  Spike:    Compare new reading against MEDIAN, not previous raw        ║
// ║  Timeout:  90s invalid → SENSOR_FAIL state                             ║
// ║  Expiry:   3 min no valid → lastStableValue expires → SENSOR_FAIL     ║
// ║  Fallback: Invalid reading → lastStableValue (until expired)          ║
// ║  NH3:      Must exceed threshold 45s before ANY state escalation      ║
// ╚═══════════════════════════════════════════════════════════════════════╝

void svlSortArray(float a[], int n) {
  for (int i=1;i<n;i++) { float k=a[i]; int j=i-1; while(j>=0&&a[j]>k){a[j+1]=a[j];j--;} a[j+1]=k; }
}

float svlGetMedian(SVLChannel &ch) {
  if (ch.sampleCount == 0) return ch.lastStableValue;
  int c = min(ch.sampleCount, (int)SVL_MEDIAN_SIZE);
  float sorted[SVL_MEDIAN_SIZE]; for(int i=0;i<c;i++) sorted[i]=ch.medianBuffer[i];
  svlSortArray(sorted, c);
  return (c%2==0) ? (sorted[c/2-1]+sorted[c/2])/2.0f : sorted[c/2];
}

// Spike rejection: reject only sudden upward impulses.
// Downward changes and slow ramps are accepted so sensors can recover from a stale median.
bool svlIsSpikeRejected(SVLChannel &ch, float raw) {
  if (!safetyEngineEnabled) return false;
  if (ch.sampleCount < 2) return false;
  float currentMedian = svlGetMedian(ch);
  if (currentMedian <= 0) return false;
  float upwardDelta = raw - currentMedian;
  if (upwardDelta <= SVL_SPIKE_ABS_DELTA) return false;
  unsigned long now = millis();
  float elapsedSec = (ch.lastValidTime > 0) ? ((now - ch.lastValidTime) / 1000.0f) : 1.0f;
  if (elapsedSec < 1.0f) elapsedSec = 1.0f;
  float rate = (raw - ch.lastAcceptedRaw) / elapsedSec;
  float pct = upwardDelta / currentMedian * 100.0f;
  return (pct > SVL_SPIKE_PERCENT && rate > SVL_GRADUAL_RATE_PER_SEC);
}

// Correct pipeline: Raw → Spike compare vs previous accepted median → Store if accepted → Median → Use
float svlProcessReading(SVLChannel &ch, float raw) {
  unsigned long now = millis();
  
  // NAN handling: check both 90s offline and 3-min expiry
  if (isnan(raw)) {
    if (ch.lastValidTime > 0 && (now - ch.lastValidTime) > SVL_SENSOR_OFFLINE_MS) {
      ch.isOffline = true; ch.isValid = false;
    }
    // Last good value expiry: if no valid reading for 3 minutes, force SENSOR_FAIL
    if (ch.lastStableTime > 0 && (now - ch.lastStableTime) > SVL_LAST_GOOD_EXPIRE_MS) {
      ch.isOffline = true; ch.isValid = false;
      Serial.println("🔴 SVL: lastStableValue expired (3min) → SENSOR_FAIL");
    }
    return ch.lastStableValue;
  }
  
  // ── SEED PHASE: First valid reading fills the entire buffer ──
  // This prevents the 0-initialized buffer from rejecting real values as spikes.
  // Until seeded, no spike rejection is performed.
  if (ch.sampleCount == 0) {
    for (int i = 0; i < SVL_MEDIAN_SIZE; i++) {
      ch.medianBuffer[i] = raw;
    }
    ch.sampleCount = SVL_MEDIAN_SIZE;
    ch.bufferIndex = 0;
    ch.lastStableValue = raw;
    ch.lastAcceptedRaw = raw;
    ch.lastStableTime = now;
    ch.lastValidTime = now;
    ch.isValid = true;
    ch.isOffline = false;
    Serial.printf("✅ SVL: Buffer seeded with first valid reading: %.1f\n", raw);
    return raw;
  }
  
  if (svlIsSpikeRejected(ch, raw)) {
    float refMedian = svlGetMedian(ch);
    float pct = (refMedian > 0) ? (raw - refMedian) / refMedian * 100.0f : 0.0f;
    Serial.printf("⚠️ SVL: Spike rejected (%.1f vs median %.1f, %.0f%%)\n", raw, refMedian, pct);
    ch.lastValidTime = now; // sensor is alive; only this impulse is ignored
    return ch.lastStableValue;
  }

  // Step 1: Store accepted raw into median buffer
  ch.medianBuffer[ch.bufferIndex] = raw;
  ch.bufferIndex = (ch.bufferIndex + 1) % SVL_MEDIAN_SIZE;
  if (ch.sampleCount < SVL_MEDIAN_SIZE) ch.sampleCount++;
  
  // Step 2: Calculate median from buffer (includes new sample)
  float median = svlGetMedian(ch);
  
  // Step 3: Reading accepted → update stable value with timestamp
  ch.lastStableValue = median;
  ch.lastAcceptedRaw = raw;
  ch.lastStableTime = now;
  ch.lastValidTime = now;
  ch.isValid = true;
  ch.isOffline = false;
  return median;
}

void svlCheckAmmoniaThreshold(float v, float threshold) {
  unsigned long now = millis();
  
  // ═══ MQ-137 WARM-UP GUARD ═══
  // MQ-137 needs ~24 hours for full stabilization. During warm-up period,
  // NH3 readings fluctuate wildly and must NOT trigger automation actions.
  // We allow readings to pass through SVL for logging, but block state escalation.
  if (!gasFullWarmupDone) {
    if (safeElapsed(now, gasWarmupStart) >= GAS_FULL_WARMUP_MS) {
      gasFullWarmupDone = true;
    } else {
      nh3ThresholdBreached = false; nh3ThresholdBreachStart = 0; nh3VentilationConfirmed = false;
      return; // Skip NH3-based automation during 24h warm-up
    }
  }
  
  if (v > threshold) {
    if (!nh3ThresholdBreached) { nh3ThresholdBreached = true; nh3ThresholdBreachStart = now; }
    else if ((now - nh3ThresholdBreachStart) >= SVL_NH3_SUSTAIN_MS && !nh3VentilationConfirmed) {
      nh3VentilationConfirmed = true;
      Serial.println("✅ SVL: NH3 confirmed above threshold for 45s → state escalation allowed");
    }
  } else {
    nh3ThresholdBreached = false; nh3ThresholdBreachStart = 0; nh3VentilationConfirmed = false;
  }
}

void svlCheckSensorOffline() {
  unsigned long now = millis();
  
  // Check each channel for 90s timeout → SENSOR_FAIL
  if (svlTemp.lastValidTime > 0 && (now - svlTemp.lastValidTime > SVL_SENSOR_OFFLINE_MS)) {
    svlTemp.isOffline = true; svlTemp.isValid = false;
  }
  if (svlHumidity.lastValidTime > 0 && (now - svlHumidity.lastValidTime > SVL_SENSOR_OFFLINE_MS)) {
    svlHumidity.isOffline = true; svlHumidity.isValid = false;
  }
  if (svlAmmonia.lastValidTime > 0 && (now - svlAmmonia.lastValidTime > SVL_SENSOR_OFFLINE_MS)) {
    svlAmmonia.isOffline = true; svlAmmonia.isValid = false;
  }
  
  // Last good value expiry: 3 minutes with no valid reading → force offline
  if (svlTemp.lastStableTime > 0 && (now - svlTemp.lastStableTime > SVL_LAST_GOOD_EXPIRE_MS)) {
    svlTemp.isOffline = true; svlTemp.isValid = false;
  }
  if (svlHumidity.lastStableTime > 0 && (now - svlHumidity.lastStableTime > SVL_LAST_GOOD_EXPIRE_MS)) {
    svlHumidity.isOffline = true; svlHumidity.isValid = false;
  }
  
  // If any critical sensor offline → enter SENSOR_FAIL via sensorErrorMode
  if ((svlTemp.isOffline || svlHumidity.isOffline) && !sensorErrorMode) {
    sensorErrorMode = true;
    if (manualAbsolute()) {
      // MANUAL ABSOLUTE (engine OFF): no automatic relay action. Siren + status only.
      Serial.println("🔴 SVL: Sensor offline → SENSOR_FAIL (MANUAL ABSOLUTE: siren only, relays untouched)");
      requestAlarm(true);
    } else {
      Serial.println("🔴 SVL: Sensor offline/expired → SENSOR_FAIL (fan ON for safety)");
      requestFan(true, "HIGH");
    }
  }
  // Recovery: if sensors come back online, clear error
  if (!svlTemp.isOffline && !svlHumidity.isOffline && sensorErrorMode) {
    sensorErrorMode = false;
    Serial.println("🟢 SVL: Sensors recovered → clearing SENSOR_FAIL");
  }
}

// --- Sensor Manager Main Tick ---
// ⚠️ CRITICAL: Only SVL-validated values are written to global state.
//    Raw sensor data is NEVER used for automation decisions.
//    Pipeline: Raw → Rolling Avg → SVL (median+spike) → Global State
void sensorManagerTick() {
  // Step 1: Read raw sensors (may return NAN)
  float rawT = readTempFiltered();
  float rawH = readHumidityFiltered();
  
  // Step 2: Rolling average (smoothing, handles NAN gracefully)
  bool fullSensorSafety = safetyEngineEnabled || manualAbsolute();
  float tRoll = fullSensorSafety ? addToTempRolling(rawT) : rawT;
  float hRoll = fullSensorSafety ? addToHumRolling(rawH) : rawH;

  // Step 3: SVL validation (median filter + spike rejection)
  // Returns lastStableValue if reading is invalid or spike-rejected
  float tValidated = fullSensorSafety ? svlProcessReading(svlTemp, tRoll) : rawT;
  float hValidated = fullSensorSafety ? svlProcessReading(svlHumidity, hRoll) : rawH;

  // Step 4: Only validated values reach global state (automation inputs)
  if (!fullSensorSafety || (!svlTemp.isOffline && !svlHumidity.isOffline)) {
    if (!fullSensorSafety) sensorErrorMode = isnan(rawT) || isnan(rawH);
    temperature = tValidated + farmConfig.tempOffset;  // SVL-validated only
    humidity = hValidated;                              // SVL-validated only
    if (!isnan(tValidated) && !isnan(hValidated)) lastValidSensor = millis();
  }
  // If sensors offline >90s, sensorErrorMode set by svlCheckSensorOffline()

  // Step 5: Ammonia pipeline (raw → moving avg → SVL → global)
  if (!mq135Available) {
    ammonia = 0.0f;                 // sensor absent → report 0, never a fabricated value
    nh3ThresholdBreached = false; nh3ThresholdBreachStart = 0; nh3VentilationConfirmed = false;
  } else {
    float ammoniaRaw = readGasFiltered();
    float ammMapped = map((int)ammoniaRaw, 0, 4095, 0, 100);
    float ammOffset = ammMapped + farmConfig.nh3Offset;
    if (ammOffset < 0) ammOffset = 0;
    float ammAvg = fullSensorSafety ? calculateGasMovingAvg(ammOffset) : ammOffset;
    ammonia = fullSensorSafety ? svlProcessReading(svlAmmonia, ammAvg) : ammAvg;  // SVL-validated only

    // Step 6: NH3 45-second confirmation before state escalation
    svlCheckAmmoniaThreshold(ammonia, rules.ammoniaFan);
  }

  
  // Step 7: OFF still reports readings, but sensor loss does not drive relays.
  if (fullSensorSafety) svlCheckSensorOffline();

  powerOn = !checkPowerFailure();
  if (!gasWarmupDone && safeElapsed(millis(), gasWarmupStart) >= GAS_WARMUP_DURATION) gasWarmupDone = true;

  calculateWaterFlow();
  if (waterFlow > 0.0f) waterFailureMode = false;
  else if (millis() - lastWaterPulse > WATER_TIMEOUT) waterFailureMode = true;
  currentHSI = calculateHSI(temperature, humidity);
  // LDR: re-detect every 5 min while missing (boot in darkness reads ~0 and
  // looks "not connected"; also covers wiring fixed without a reboot).
  if (!ldrAvailable) {
    static unsigned long lastLdrProbe = 0;
    if (millis() - lastLdrProbe >= 300000UL) {
      lastLdrProbe = millis();
      if (detectLDR()) {
        ldrAvailable = true;
        Serial.println("💡 LDR Sensor: DETECTED on GPIO 36 (late detect)");
      }
    }
  }
  if (ldrAvailable) lightLux = readLightLux();
}

// ═══ FIX #6: User-configurable water flow pulse/liter calibration ═══
// Default YF-S201: 450 pulses/liter. Stored in NVS for per-sensor calibration.
float waterPulsesPerLiter = 450.0f;  // User-configurable via cloud settings

void calculateWaterFlow() {
  static unsigned long lastCalc = 0;
  unsigned long now = millis();
  unsigned long elapsedMs = now - lastCalc;
  if (lastCalc == 0) { lastCalc = now; return; }
  if (elapsedMs < 1000) return;

  unsigned long p = 0;
  portENTER_CRITICAL(&waterMux);
  p = waterPulseCount;
  waterPulseCount = 0;
  portEXIT_CRITICAL(&waterMux);

  if (p > 0) {
    lastWaterPulse = now;
    waterFailureMode = false;
  }
  waterFlow = (p / waterPulsesPerLiter) * (60000.0f / (float)elapsedMs);
  lastCalc = now;
}

// ╔═══════════════════════════════════════════════════════════════════════╗
// ║  SECTION 8: RELAY MANAGER (SINGLE AUTHORITY - only module that        ║
// ║  writes to hardware pins)                                             ║
// ╚═══════════════════════════════════════════════════════════════════════╝

// MANUAL ABSOLUTE choke point (v8.9.0+): every automation module expresses
// relay intent through these request*() setters. While the operator holds
// MANUAL, no automation intent is accepted — only the siren. Operator commands
// (forceApplyManualRelay) and the NVS restore write relayTarget directly, so
// they are unaffected by this guard.
void requestFan(bool on, String speed) { if (manualAbsolute()) return; relayTarget.fan = on; relayTarget.fanSpeed = speed; }
void requestAlarm(bool on)             { relayTarget.alarm = on; }   // siren always allowed
void requestHeater(bool on)            { if (manualAbsolute()) return; relayTarget.heater = on; }
void requestFogger(bool on)            { if (manualAbsolute()) return; relayTarget.fogger = on; }
void requestCirculationFan(bool on)    { if (manualAbsolute()) return; relayTarget.circulationFan = on; }
void requestCeilingFan(bool on)        { if (manualAbsolute()) return; relayTarget.ceilingFan = on; }
void requestSprinkler(bool on)         { if (manualAbsolute()) return; relayTarget.sprinkler = on; }
void requestLight(int brightness)      { if (manualAbsolute()) return; targetBrightness = constrain(brightness, 0, 100); }

// ╔═══════════════════════════════════════════════════════════════════════╗
// ║  STICKY MANUAL MODE PERSISTENCE (NVS)                                  ║
// ║  ম্যানুয়াল মোড সব পরিস্থিতিতে টেকে: কারেন্ট চলে গেলে, ওয়াইফাই/ইন্টারনেট      ║
// ║  বন্ধ হলে, সেন্সর নষ্ট হলে, রিবুট বা ওয়াচডগ রিসেটেও।                      ║
// ║  শুধু ক্লাউড/অ্যাপ/বাটন থেকে স্পষ্ট AUTO আদেশে মোড বদলায়।                  ║
// ╚═══════════════════════════════════════════════════════════════════════╝
void persistModeState() {
  preferences.begin(NVS_MODE_NS, false);
  preferences.putBool("manual",  localManualOverride);
  preferences.putBool("mode_dirty", localModeChangePending);
  preferences.putBool("r_fan",   relayTarget.fan);
  preferences.putString("r_fspd", relayTarget.fanSpeed);
  preferences.putBool("r_heat",  relayTarget.heater);
  preferences.putBool("r_alarm", relayTarget.alarm);
  preferences.putBool("r_fog",   relayTarget.fogger);
  preferences.putBool("r_circ",  relayTarget.circulationFan);
  preferences.putBool("r_ceil",  relayTarget.ceilingFan);
  preferences.putBool("r_spr",   relayTarget.sprinkler);
  preferences.putInt("r_light",  targetBrightness);
  preferences.end();
}

// Called from loop(): only writes when something actually changed (NVS wear).
// Only track relay targets in NVS when MANUAL mode is active so routine AUTO cycling never wears flash.
void persistModeStateIfChanged() {
  static bool  pManual = false, pModeDirty = false;
  static bool  pFan = false, pHeat = false, pAlarm = false;
  static bool  pFog = false, pCirc = false, pCeil = false, pSpr = false;
  static int   pLight = -1;
  static String pSpeed = "";
  static bool  primed = false;
  bool relayChanged = localManualOverride && (
       pFan != relayTarget.fan || pHeat != relayTarget.heater
    || pAlarm != relayTarget.alarm || pFog != relayTarget.fogger
    || pCirc != relayTarget.circulationFan || pCeil != relayTarget.ceilingFan
    || pSpr != relayTarget.sprinkler || pLight != targetBrightness
    || pSpeed != relayTarget.fanSpeed);
  bool changed = !primed
    || pManual != localManualOverride
    || pModeDirty != localModeChangePending
    || relayChanged;
  if (!changed) return;
  pManual = localManualOverride;
  pModeDirty = localModeChangePending;
  pFan = relayTarget.fan; pHeat = relayTarget.heater; pAlarm = relayTarget.alarm;
  pFog = relayTarget.fogger; pCirc = relayTarget.circulationFan;
  pCeil = relayTarget.ceilingFan; pSpr = relayTarget.sprinkler;
  pLight = targetBrightness; pSpeed = relayTarget.fanSpeed; primed = true;
  persistModeState();
}

void loadPersistedModeState() {
  preferences.begin(NVS_MODE_NS, true);
  bool hasKey = preferences.isKey("manual");
  bool manual = preferences.getBool("manual", false);
  bool modeDirty = preferences.getBool("mode_dirty", false);
  bool rFan   = preferences.getBool("r_fan", false);
  String rSpd = preferences.getString("r_fspd", "OFF");
  bool rHeat  = preferences.getBool("r_heat", false);
  bool rAlarm = preferences.getBool("r_alarm", false);
  bool rFog   = preferences.getBool("r_fog", false);
  bool rCirc  = preferences.getBool("r_circ", false);
  bool rCeil  = preferences.getBool("r_ceil", false);
  bool rSpr   = preferences.getBool("r_spr", false);
  int  rLight = preferences.getInt("r_light", 0);
  preferences.end();

  if (!hasKey) {
    Serial.println("🧭 [MODE] No stored mode — starting in AUTO (first boot)");
    return;
  }

  localManualOverride = manual;
  localModeChangePending = modeDirty;
  if (manual) {
    // Restore exactly what the operator left running before the outage.
    relayTarget.fan = rFan;  relayTarget.fanSpeed = rFan ? rSpd : "OFF";
    relayTarget.heater = rHeat; relayTarget.alarm = rAlarm;
    relayTarget.fogger = rFog;  relayTarget.circulationFan = rCirc;
    relayTarget.ceilingFan = rCeil; relayTarget.sprinkler = rSpr;
    targetBrightness = constrain(rLight, 0, 100);
    relayTarget.light = (targetBrightness > 0);
    lightBrightness = targetBrightness;
    lightOn = relayTarget.light;
    digitalWrite(LIGHT_RELAY_PIN, lightOn ? LOW : HIGH);
    Serial.printf("🟡 [MODE] MANUAL restored from NVS → Fan=%s(%s) Heater=%s Alarm=%s Fogger=%s Light=%d%%\n",
      rFan ? "ON" : "OFF", relayTarget.fanSpeed.c_str(), rHeat ? "ON" : "OFF",
      rAlarm ? "ON" : "OFF", rFog ? "ON" : "OFF", targetBrightness);
  } else {
    Serial.println("🟢 [MODE] AUTO restored from NVS");
  }
}



// Apply relay targets to hardware (called ONCE per loop iteration)
// ╔═══════════════════════════════════════════════════════════════════════╗
// ║  PER-RELAY PROTECTION WINDOW (60s, v8.9.2)                             ║
// ║  After a relay changes, THAT relay may not change again for 60s.       ║
// ║  Other relays are not affected. Fogger spray and minimum-ventilation   ║
// ║  cycles shorter than 60s may still switch OFF when their cycle ends.   ║
// ║  Exception: EMERGENCY, SENSOR_FAIL, safety and MANUAL bypass it.       ║
// ╚═══════════════════════════════════════════════════════════════════════╝
static bool relayCooldownOver(unsigned long now, unsigned long lastChange, unsigned long windowMs) {
  return lastChange == 0 || safeElapsed(now, lastChange) >= windowMs;
}

void relayManagerApply() {
  unsigned long now = millis();
  
  // ═══════════════════════════════════════════════════════════════════
  // EMERGENCY BYPASS: DANGER, EMERGENCY, SENSOR_FAIL, and active purge
  // bypass ALL relay protection timers. Life safety > hardware longevity.
  // ═══════════════════════════════════════════════════════════════════
  bool safetyBypass = hardFloorActive || safetyEngine.isSafetyActive() ||
    (safetyEngineEnabled && (currentState >= STATE_DANGER || currentState == STATE_SENSOR_FAIL ||
                            purgeActive || emergencySurvivalMode));
  
  // Check if ANY relay target differs from current state
  bool fanChange    = (relayTarget.fan != fanOn);
  bool alarmChange  = (relayTarget.alarm != alarmOn);
  bool heaterChange = (relayTarget.heater != heaterOn);
  bool foggerChange = (relayTarget.fogger != foggerOn);
  bool circChange   = (relayTarget.circulationFan != circulationFanOn);
  bool ceilingChange = (relayTarget.ceilingFan != ceilingFanOn);
  bool sprinklerChange = (relayTarget.sprinkler != sprinklerOn);
  bool anyChange    = fanChange || alarmChange || heaterChange || foggerChange || circChange || ceilingChange || sprinklerChange;
  
  // Manual commands from user must ALWAYS be honored — protection is only for
  // automation oscillation. Full manual mode (localManualOverride) and every
  // safety/emergency state bypass the cooldown as well.
  bool bypassAll = safetyBypass || manualCommandPending || localManualOverride;

  // A finished fogger spray or minimum-ventilation cycle may switch OFF even
  // when the configured cycle is shorter than the 60s window.
  unsigned long foggerOffWindow = min(RELAY_PROTECTION_MS, (unsigned long)foggerSettings.onSeconds * 1000UL);
  unsigned long fanOffWindow = RELAY_PROTECTION_MS;
  if (minVentActive && !minVentInCycle) {
    fanOffWindow = min(RELAY_PROTECTION_MS, (unsigned long)minVentSettings.cycleSeconds * 1000UL);
  }

  bool fanApply     = fanChange     && (bypassAll || relayCooldownOver(now, lastFanChangeTime, relayTarget.fan ? RELAY_PROTECTION_MS : fanOffWindow));
  bool alarmApply   = alarmChange   && (bypassAll || relayCooldownOver(now, lastAlarmChangeTime, RELAY_PROTECTION_MS));
  bool heaterApply  = heaterChange  && (bypassAll || relayCooldownOver(now, lastHeaterChangeTime, RELAY_PROTECTION_MS));
  bool foggerApply  = foggerChange  && (bypassAll || relayCooldownOver(now, lastFoggerChangeTime, relayTarget.fogger ? RELAY_PROTECTION_MS : foggerOffWindow));
  bool circApply    = circChange    && (bypassAll || relayCooldownOver(now, lastCircChangeTime, RELAY_PROTECTION_MS));
  bool ceilingApply = ceilingChange && (bypassAll || relayCooldownOver(now, lastCeilingChangeTime, RELAY_PROTECTION_MS));
  bool sprinklerApply = sprinklerChange && (bypassAll || relayCooldownOver(now, lastSprinklerChangeTime, RELAY_PROTECTION_MS));

  relayProtectionActive = (fanChange && !fanApply) || (alarmChange && !alarmApply) ||
                          (heaterChange && !heaterApply) || (foggerChange && !foggerApply) ||
                          (circChange && !circApply) || (ceilingChange && !ceilingApply) ||
                          (sprinklerChange && !sprinklerApply);

  // Clear manual command flag after processing
  if (manualCommandPending && anyChange) {
    manualCommandPending = false;
  }
  
  bool changed = false;
  
  // Fan
  if (fanApply) {
    fanOn = relayTarget.fan;
    digitalWrite(FAN_RELAY_PIN, fanOn ? LOW : HIGH);
    lastFanChangeTime = now;
    changed = true;
  }
  // Report the requested speed only once the relay really matches the target
  if (relayTarget.fan == fanOn) fanSpeed = relayTarget.fanSpeed;

  // Alarm
  if (alarmApply) {
    alarmOn = relayTarget.alarm;
    digitalWrite(ALARM_RELAY_PIN, alarmOn ? LOW : HIGH);
    lastAlarmChangeTime = now;
    changed = true;
  }

  // Heater
  if (heaterApply) {
    heaterOn = relayTarget.heater;
    digitalWrite(HEATER_RELAY_PIN, heaterOn ? LOW : HIGH);
    lastHeaterChangeTime = now;
    changed = true;
  }

  // Fogger
  if (foggerApply) {
    foggerOn = relayTarget.fogger;
    digitalWrite(FOGGER_RELAY_PIN, foggerOn ? LOW : HIGH);
    lastFoggerChangeTime = now;
    changed = true;
  }

  // Circulation Fan (IN8)
  if (circApply) {
    circulationFanOn = relayTarget.circulationFan;
    digitalWrite(CIRCULATION_RELAY_PIN, circulationFanOn ? LOW : HIGH);
    lastCircChangeTime = now;
    changed = true;
  }

  // Ceiling Fan (IN2) — temperature-based
  if (ceilingApply) {
    ceilingFanOn = relayTarget.ceilingFan;
    digitalWrite(CEILING_FAN_RELAY_PIN, ceilingFanOn ? LOW : HIGH);
    lastCeilingChangeTime = now;
    changed = true;
  }

  // Sprinkler (IN7) — HSI-based
  if (sprinklerApply) {
    sprinklerOn = relayTarget.sprinkler;
    digitalWrite(SPRINKLER_RELAY_PIN, sprinklerOn ? LOW : HIGH);
    lastSprinklerChangeTime = now;
    changed = true;
  }
  
  if (changed) {
    // ═══ FORENSIC: Log every relay state change with requested vs actual ═══
    String detail = "";
    if (fanApply) detail += "FAN:" + String(relayTarget.fan?"REQ_ON":"REQ_OFF") + "→" + String(fanOn?"ON":"OFF") + " ";
    if (heaterApply) detail += "HTR:" + String(relayTarget.heater?"REQ_ON":"REQ_OFF") + "→" + String(heaterOn?"ON":"OFF") + " ";
    if (foggerApply) detail += "FOG:" + String(relayTarget.fogger?"REQ_ON":"REQ_OFF") + "→" + String(foggerOn?"ON":"OFF") + " ";
    if (alarmApply) detail += "ALM:" + String(relayTarget.alarm?"REQ_ON":"REQ_OFF") + "→" + String(alarmOn?"ON":"OFF") + " ";
    if (circApply) detail += "CIRC:" + String(relayTarget.circulationFan?"REQ_ON":"REQ_OFF") + "→" + String(circulationFanOn?"ON":"OFF") + " ";
    if (ceilingApply) detail += "CEIL:" + String(relayTarget.ceilingFan?"REQ_ON":"REQ_OFF") + "→" + String(ceilingFanOn?"ON":"OFF") + " ";
    if (sprinklerApply) detail += "SPRK:" + String(relayTarget.sprinkler?"REQ_ON":"REQ_OFF") + "→" + String(sprinklerOn?"ON":"OFF");
    recordForensicEntry("relay_change", detail);
  }

  // Lighting PWM fade (not gated by relay protection — gradual, no chattering risk)
  updateLightingWithFade();
}

void updateLightingWithFade() {
  if (manualAbsolute()) {
    fadeInProgress = false;
    targetBrightness = lightOn ? 100 : 0;
    lightBrightness = targetBrightness;
    return;
  }
  if (fadeInProgress) {
    unsigned long elapsed = millis() - fadeStartTime;
    unsigned long fadeDuration = 10UL * 60000UL; // 10 min default
    if (elapsed >= fadeDuration) {
      lightBrightness = targetBrightness;
      fadeInProgress = false;
    } else {
      lightBrightness = fadeStartBrightness + (targetBrightness - fadeStartBrightness) * (int)elapsed / (int)fadeDuration;
    }
  } else if (lightBrightness != targetBrightness) {
    fadeStartBrightness = lightBrightness;
    fadeStartTime = millis();
    fadeInProgress = true;
  }

  // ═══════════════════════════════════════════════════════════════
  // LAYER MODE: Mechanical relay — only ON/OFF (no PWM capability)
  // Brightness > 0 = relay ON, brightness == 0 = relay OFF
  // Active LOW: LOW = ON, HIGH = OFF
  // ═══════════════════════════════════════════════════════════════
  bool newLightOn = (lightBrightness > 0);
  if (newLightOn != lightOn) {
    lightOn = newLightOn;
    // IN3 (GPIO 27) is Light relay in 8-channel config
    digitalWrite(LIGHT_RELAY_PIN, lightOn ? LOW : HIGH);
    Serial.println(lightOn ? "💡 Light relay ON" : "🌑 Light relay OFF");
  }
}

// Returns true when the command was applied, false when the AUTO-mode safety
// arbiter refused it (the caller must then report the command as failed).
bool forceApplyManualRelay(String type, bool value) {
  // MANUAL ABSOLUTE (v8.8.0+): in MANUAL mode the operator is the final
  // authority regardless of the safety-engine toggle — no safety veto at all,
  // the board only raises the siren. In AUTO the arbiter refuses commands that
  // would defeat an active hard safety output.
  if (!manualAbsolute()) {
    if ((type == "fan" || type == "exhaust_fan") && !value &&
        (hardFloorActive || safetyEngine.lastResult.forceFanOn ||
         (safetyEngineEnabled && (currentState >= STATE_DANGER ||
          currentState == STATE_SENSOR_FAIL || emergencySurvivalMode)))) {
      Serial.println("🛑 Manual fan-OFF rejected by safety arbiter");
      return false;
    }
    if (type == "heater" &&
        ((value && safetyEngine.lastResult.forceHeaterOff) ||
         (!value && safetyEngine.lastResult.forceHeaterOn) ||
         (value && safetyEngineEnabled && (currentState >= STATE_DANGER ||
                    currentState == STATE_SENSOR_FAIL || emergencySurvivalMode)))) {
      Serial.println("🛑 Manual heater command rejected by safety arbiter");
      return false;
    }
    if (type == "alarm" && !value &&
        (hardFloorActive || (safetyEngineEnabled && (currentState >= STATE_DANGER ||
         currentState == STATE_SENSOR_FAIL || emergencySurvivalMode)))) {
      Serial.println("🛑 Manual alarm-OFF rejected by hard floor");
      return false;
    }
  }
  if (type == "fan" || type == "exhaust_fan") {
    relayTarget.fan = value; relayTarget.fanSpeed = value ? "HIGH" : "OFF";
    fanOn = value; fanSpeed = relayTarget.fanSpeed;
    digitalWrite(FAN_RELAY_PIN, value ? LOW : HIGH);
    lastFanChangeTime = millis();
    if (floorOwned) { floorFanIntent = value; floorSpeedIntent = relayTarget.fanSpeed; }
  } else if (type == "light") {
    relayTarget.light = value;
    targetBrightness = value ? 100 : 0;
    lightBrightness = targetBrightness;
    lightOn = value;
    digitalWrite(LIGHT_RELAY_PIN, value ? LOW : HIGH);
  } else if (type == "heater") {
    relayTarget.heater = value; heaterOn = value;
    digitalWrite(HEATER_RELAY_PIN, value ? LOW : HIGH);
    lastHeaterChangeTime = millis();
  } else if (type == "fogger") {
    relayTarget.fogger = value; foggerOn = value;
    digitalWrite(FOGGER_RELAY_PIN, value ? LOW : HIGH);
    lastFoggerChangeTime = millis();
  } else if (type == "alarm") {
    relayTarget.alarm = value; alarmOn = value;
    digitalWrite(ALARM_RELAY_PIN, value ? LOW : HIGH);
    lastAlarmChangeTime = millis();
    if (floorOwned) floorAlarmIntent = value;
    if (sirenForced) snapAlarm = value;
  } else if (type == "circulation_fan") {
    relayTarget.circulationFan = value; circulationFanOn = value;
    digitalWrite(CIRCULATION_RELAY_PIN, value ? LOW : HIGH);
    lastCircChangeTime = millis();
  } else if (type == "ceiling_fan") {
    relayTarget.ceilingFan = value; ceilingFanOn = value;
    digitalWrite(CEILING_FAN_RELAY_PIN, value ? LOW : HIGH);
    lastCeilingChangeTime = millis();
  } else if (type == "sprinkler") {
    relayTarget.sprinkler = value; sprinklerOn = value;
    digitalWrite(SPRINKLER_RELAY_PIN, value ? LOW : HIGH);
    lastSprinklerChangeTime = millis();
  }
  manualCommandPending = false;
  return true;
}

// ╔═══════════════════════════════════════════════════════════════════════╗
// ║  SECTION 9: HYSTERESIS ENGINE                                         ║
// ╚═══════════════════════════════════════════════════════════════════════╝

// ╔═══════════════════════════════════════════════════════════════════════╗
// ║  MODULE I: INDUSTRIAL HYSTERESIS STABILIZATION                         ║
// ║                                                                        ║
// ║  Each stage has separate ON and OFF thresholds (deadband).             ║
// ║  Example: Stage1 ON at 30°C, OFF at 28°C (2°C deadband)              ║
// ║                                                                        ║
// ║  Timing protection enforced per stage:                                 ║
// ║    minimumOnTime  = 60 seconds (relay cannot turn OFF before this)     ║
// ║    minimumOffTime = 60 seconds (relay cannot turn ON before this)      ║
// ║  This PREVENTS relay chattering and rapid toggling.                    ║
// ║                                                                        ║
// ║  Result: activeStageLevel determines fan speed in runControlLogic():   ║
// ║    0 = OFF, 1 = LOW, 2 = MEDIUM, 3 = HIGH                            ║
// ║  Heater and fogger also gated by hysteresis timing.                    ║
// ╚═══════════════════════════════════════════════════════════════════════╝

int evaluateHysteresisChannel(HystChannel &ch, float val, bool inv) {
  unsigned long now = millis();
  int highest = 0;
  int previousLevel = ch.activeStageLevel;
  
  // ═══════════════════════════════════════════════════════════════
  // EMERGENCY BYPASS: In DANGER+ states, hysteresis timing protection
  // is SKIPPED. Relays respond instantly to save lives.
  // ═══════════════════════════════════════════════════════════════
  // Hard floor always counts as emergency. Other emergency bypass requires safety engine ON.
  // Critical arbiter paths are immutable. The cloud toggle only changes
  // comfort automation; it can never remove a danger/sensor-fail bypass.
  bool emergencyBypass = hardFloorActive ||
    (currentState >= STATE_DANGER || currentState == STATE_SENSOR_FAIL || emergencySurvivalMode);
  
  for (int i = 0; i < ch.stageCount; i++) {
    HystStage &s = ch.stages[i];
    bool goOn  = inv ? (val <= s.onThreshold)  : (val >= s.onThreshold);
    bool goOff = inv ? (val >= s.offThreshold) : (val <= s.offThreshold);
    if (s.isActive) {
      // In emergency: skip min-on-time, allow instant OFF
      if (goOff && (emergencyBypass || safeElapsed(now, s.lastOnTime) >= s.minOnTime)) {
        s.isActive = false;
        s.lastOffTime = now;
        Serial.printf("🔽 HYST %s Stage%d OFF (val=%.1f ≤ off=%.1f, was on %lus)%s\n",
          ch.name, i+1, val, s.offThreshold, safeElapsed(now, s.lastOnTime)/1000,
          emergencyBypass ? " [EMERGENCY BYPASS]" : "");
      }
    } else {
      // In emergency: skip min-off-time, allow instant ON
      unsigned long offDur = (s.lastOffTime == 0) ? s.minOffTime : safeElapsed(now, s.lastOffTime);
      if (goOn && (emergencyBypass || offDur >= s.minOffTime)) {
        s.isActive = true;
        s.lastOnTime = now;
        Serial.printf("🔼 HYST %s Stage%d ON (val=%.1f ≥ on=%.1f, was off %lus)%s\n",
          ch.name, i+1, val, s.onThreshold, offDur/1000,
          emergencyBypass ? " [EMERGENCY BYPASS]" : "");
      }
    }
    if (s.isActive) highest = i + 1;
  }
  
  // ═══════════════════════════════════════════════════════════════
  // STAGE DOWNGRADE PROTECTION (only in non-emergency):
  // When higher stage turns OFF, lower stages MUST remain ON.
  // In emergency: no downgrade protection (instant response needed)
  // ═══════════════════════════════════════════════════════════════
  if (!emergencyBypass) {
    if (highest < previousLevel && highest > 0) {
      Serial.printf("🔄 HYST %s: Downgrade %d→%d (lower stage maintains output)\n",
        ch.name, previousLevel, highest);
    }
    if (highest == 0 && previousLevel > 0) {
      HystStage &s0 = ch.stages[0];
      if (s0.lastOnTime > 0 && safeElapsed(now, s0.lastOnTime) < s0.minOnTime) {
        s0.isActive = true;
        highest = 1;
      }
    }
  }
  
  ch.activeStageLevel = highest;
  return highest;
}

void updateHysteresisThresholds() {
  auto setStageBounds = [](HystStage &s, float onT, float offT) {
    s.onThreshold = onT;
    s.offThreshold = offT;
    if (s.minOnTime == 0) s.minOnTime = HYST_MIN_ON_MS;
    if (s.minOffTime == 0) s.minOffTime = HYST_MIN_OFF_MS;
  };
  if (isLayer()) {
    setStageBounds(hystFan.stages[0], rules.tempMax, rules.tempMax - 2);
    setStageBounds(hystFan.stages[1], rules.tempFanHigh, rules.tempFanHigh - 2);
    setStageBounds(hystFan.stages[2], rules.tempAlarm, rules.tempAlarm - 2);
    hystFan.stageCount = 3;
    // Layer heater: use the cloud-configured ON/OFF temps (advanced_automation)
    // instead of the fixed LAYER_TEMP_HEATER constant. Sanity-clamped so a bad
    // config can never invert the deadband.
    {
      float hOn  = heaterSettings.layerOnTemp;
      float hOff = heaterSettings.layerOffTemp;
      if (!(hOn > 0) || hOn < 5 || hOn > 30) hOn = rules.tempHeaterOn;
      if (!(hOff > hOn + 0.5f) || hOff > 32) hOff = hOn + 2.0f;
      setStageBounds(hystHeater.stages[0], hOn, hOff);
    }
    hystHeater.stageCount = 1;
    setStageBounds(hystAlarm.stages[0], rules.tempAlarm, rules.tempAlarm - 2);
    hystAlarm.stageCount = 1;
  } else {
    float t = rules.tempTarget;
    setStageBounds(hystFan.stages[0], t + 2, t);
    setStageBounds(hystFan.stages[1], t + 4, t + 2);
    setStageBounds(hystFan.stages[2], t + 6, t + 4);
    hystFan.stageCount = 3;
    setStageBounds(hystHeater.stages[0], t - heaterSettings.tolerance, t + heaterSettings.tolerance);
    hystHeater.stageCount = 1;
    setStageBounds(hystAlarm.stages[0], rules.tempAlarm, rules.tempAlarm - 2);
    hystAlarm.stageCount = 1;
  }
  setStageBounds(hystFogger.stages[0], foggerSettings.startTemp, foggerSettings.stopTemp);
  hystFogger.stageCount = 1;
}

// ╔═══════════════════════════════════════════════════════════════════════╗
// ║  SECTION 10: RULES LOADER                                             ║
// ╚═══════════════════════════════════════════════════════════════════════╝

void loadLayerRules() {
  rules.tempMin = 18; rules.tempMax = 27; rules.tempTarget = 22.5f;
  rules.tempFanHigh = LAYER_TEMP_FAN_HIGH; rules.tempAlarm = LAYER_TEMP_ALARM;
  rules.tempHeaterOn = LAYER_TEMP_HEATER;
  rules.hsiFanLow = LAYER_HSI_FAN_LOW; rules.hsiFanHigh = LAYER_HSI_FAN_HIGH;
  rules.hsiEmergency = LAYER_HSI_EMERGENCY; rules.hsiCritical = LAYER_HSI_CRITICAL;
  rules.ammoniaFan = LAYER_AMMONIA_FAN; rules.ammoniaAlarm = LAYER_AMMONIA_ALARM;
  rules.humidityLow = LAYER_HUMIDITY_LOW; rules.humidityHigh = LAYER_HUMIDITY_HIGH;
  rules.useAgeBasedTemp = false; rules.lightingProtection = true;
  updateHysteresisThresholds();
  Serial.println("📋 Layer rules loaded");
}

void loadBroilerRules() {
  float target = getBroilerTargetTemp(farmConfig.chickAgeDays);
  rules.tempMin = target - 2; rules.tempMax = target + 2; rules.tempTarget = target;
  rules.tempFanHigh = target + 4; rules.tempAlarm = target + 6;
  rules.tempHeaterOn = target - heaterSettings.tolerance;
  rules.hsiFanLow = BROILER_HSI_FAN_LOW; rules.hsiFanHigh = BROILER_HSI_FAN_HIGH;
  rules.hsiEmergency = BROILER_HSI_EMERGENCY; rules.hsiCritical = BROILER_HSI_CRITICAL;
  rules.ammoniaFan = BROILER_AMMONIA_FAN; rules.ammoniaAlarm = BROILER_AMMONIA_ALARM;
  rules.humidityLow = 40; rules.humidityHigh = 75;
  rules.useAgeBasedTemp = true; rules.lightingProtection = false;
  updateHysteresisThresholds();
  Serial.printf("📋 Broiler rules loaded (Day %d, target %.1f°C)\n", farmConfig.chickAgeDays, target);
}

// ╔═══════════════════════════════════════════════════════════════════════╗
// ║  SECTION 11: AUTOMATION ENGINE (SINGLE DECISION LOOP)                 ║
// ╚═══════════════════════════════════════════════════════════════════════╝

void automationEngineTick() {
  if (stabilizingMode && safetyEngineEnabled) return;

  // ═══════════════════════════════════════════════════════════════
  // MANUAL MODE (v8.8.0) — অপারেটরের সিদ্ধান্তই চূড়ান্ত, কোনো অটোমেশন/সুরক্ষা নেই।
  // সেফটি ইঞ্জিন OFF (manual absolute): বোর্ড কোনো রিলে নিজে চালু/বন্ধ করে না —
  //   কারেন্ট, ওয়াইফাই, সেন্সর, তাপমাত্রা, গ্যাস যেকোনো অবস্থায়ই না।
  //   একমাত্র ব্যতিক্রম: সাইরেন — বিপদ হলে বাজে, রিলে অপারেটরের রাখা অবস্থাতেই।
  // সেফটি ইঞ্জিন ON: অপারেটরের কন্ট্রোল অক্ষত, কিন্তু জীবনরক্ষা সুরক্ষা
  //   (হার্ড ফ্লোর ফ্যান, ESM, হিটার ভেটো) বিপদ-অবস্থায় রিলেতে কাজ করে।
  // ═══════════════════════════════════════════════════════════════
  if (localManualOverride) {
    // Leaving AUTO + !safetyEngineEnabled clears any pending 42°C floor snapshot
    // and clears lingering ESM/purge flags so manual mode owns the shed immediately.
    floorOwned = false;
    emergencySurvivalMode = false;
    purgeActive = false;
    // Only expire per-device manual flags; no automation runs.
    if (fanManualOverride && fanManualTime > 0 && (millis() - fanManualTime >= MANUAL_OVERRIDE_TIMEOUT)) {
      fanManualOverride = false; fanManualTime = 0;
    }
    if (heaterManualOverride && heaterManualTime > 0 && (millis() - heaterManualTime >= MANUAL_OVERRIDE_TIMEOUT)) {
      heaterManualOverride = false; heaterManualTime = 0;
    }

    // Keep state evaluation alive (monitoring only) so siren clears once danger resolves.
    SystemState monitored = evaluateState();
    if (monitored != currentState) {
      transitionTo(monitored, "manual_monitor");
    }

    // Danger detection stays alive — for the siren, the display and the app.
    bool manFloorT2Ok = dht2Available && worstCaseTempFresh;
    float manFloorT2 = manFloorT2Ok ? (worstCaseMaxTemp + farmConfig.tempOffset) : NAN;
    hardFloorActive = safetyHardFloorNext(hardFloorActive, temperature, manFloorT2, manFloorT2Ok);

    bool dangerNow = hardFloorActive || sensorErrorMode || nh3ThresholdBreached ||
                     !powerOn ||
                     safetyEngine.lastResult.forceFanOn ||
                     safetyEngine.lastResult.forceAlarmOn ||
                     currentState >= STATE_DANGER;

    // Siren is the only automatic output in manual mode.
    if (dangerNow && !sirenForced) {
      snapAlarm = relayTarget.alarm;
      sirenForced = true;
      requestAlarm(true);
      Serial.println("🚨 [MANUAL] Siren ON — operator action required (no relay takeover)");
    } else if (dangerNow) {
      requestAlarm(true);
    } else if (sirenForced) {
      sirenForced = false;
      requestAlarm(snapAlarm);
      Serial.println("🔕 [MANUAL] Siren released — operator alarm intent restored");
    }

    return;  // ম্যানুয়াল — সাইরেন ছাড়া আর কোনো অটোমেশন/সুরক্ষা হস্তক্ষেপ নেই

  }
  if (sirenForced) {
    requestAlarm(snapAlarm);
    sirenForced = false;
  }



  // AUTO + safety OFF: operator intents and lighting schedule only.
  // Snapshot fan/alarm intent for release; never switch the heater here.
  if (!safetyEngineEnabled) {
    emergencySurvivalMode = false;
    purgeActive = false;
    bool floorT2Ok = dht2Available && worstCaseTempFresh;
    float floorT2 = floorT2Ok ? (worstCaseMaxTemp + farmConfig.tempOffset) : NAN;
    hardFloorActive = safetyHardFloorNext(hardFloorActive, temperature, floorT2, floorT2Ok);
    if (hardFloorActive) {
      if (!floorOwned) {
        floorFanIntent = relayTarget.fan;
        floorAlarmIntent = relayTarget.alarm;
        floorSpeedIntent = relayTarget.fanSpeed;
        floorOwned = true;
      }
      requestFan(true, "HIGH");
      requestAlarm(true);
    } else if (floorOwned) {
      requestFan(floorFanIntent, floorSpeedIntent);
      requestAlarm(floorAlarmIntent);
      floorOwned = false;
    }
    controlLighting();
    return;
  }
  floorOwned = false;

  // ════ ALWAYS-ON HARD FLOOR (works even when safety engine OFF) ════
  // If actual temperature exceeds HARD_FLOOR_TEMP_C, force fan + alarm ON.
  // This is the minimum livestock-protection guarantee in every firmware build.
  bool autoFloorT2Ok = dht2Available && worstCaseTempFresh;
  float autoFloorT2 = autoFloorT2Ok ? (worstCaseMaxTemp + farmConfig.tempOffset) : NAN;
  hardFloorActive = safetyHardFloorNext(hardFloorActive, temperature, autoFloorT2, autoFloorT2Ok);

  auto enforceAutoSafetyArbiter = [&]() {
    if (hardFloorActive) {
      requestFan(true, "HIGH");
      requestAlarm(true);
    }
    if (safetyEngine.lastResult.forceAlarmOn)   requestAlarm(true);
    if (safetyEngine.lastResult.forceFanOn)     requestFan(true, "HIGH");
    if (safetyEngine.lastResult.forceHeaterOff) requestHeater(false);
    if (safetyEngine.lastResult.forceHeaterOn && !safetyEngine.lastResult.forceHeaterOff) {
      requestHeater(true);
    }
  };

  // Emergency Survival overrides everything (only when safety engine enabled)
  if (emergencySurvivalMode) {
    runEmergencySurvivalCycles();
    enforceAutoSafetyArbiter();
    return;
  }


  // Power Recovery Purge overrides normal automation
  // During purge: ALL sensor readings are ignored, no state evaluation occurs
  if (purgeActive) {
    checkPowerRecoveryPurge();
    enforceAutoSafetyArbiter();
    return;  // Skip evaluateState(), checkEmergencyTriggers(), and all control logic
  }

  // Check emergency triggers
  checkEmergencyTriggers();
  if (emergencySurvivalMode) {
    enforceAutoSafetyArbiter();
    return;
  }

  // Evaluate state machine
  SystemState newState = evaluateState();
  if (newState != currentState) {
    transitionTo(newState, "sensor_eval");
  }

  // ═══════════════════════════════════════════════════════════════
  // AUTONOMOUS SURVIVAL VENTILATION
  // If SENSOR_FAIL or EMERGENCY: enter ESM for cyclic fan operation
  // Guarantees minimum breathable air with ZERO sensor dependency
  // ═══════════════════════════════════════════════════════════════
  if (currentState == STATE_SENSOR_FAIL && !emergencySurvivalMode) {
    enterESM("SENSOR_FAIL_AUTO");
    enforceAutoSafetyArbiter();
    return;
  }

  // ═══════════════════════════════════════════════════════════════
  // PER-SENSOR SAFETY ZONES:
  // Use worst-case temps for hysteresis instead of averaged temperature.
  // Fan/Alarm/Fogger use worstCaseMaxTemp (hottest sensor = cooling urgency)
  // Heater uses worstCaseMinTemp (coldest sensor = heating urgency)
  // ═══════════════════════════════════════════════════════════════
  float fanSafetyTemp = dht2Available ? worstCaseMaxTemp : temperature;
  float heaterSafetyTemp = dht2Available ? worstCaseMinTemp : temperature;
  
  evaluateHysteresisChannel(hystFan, fanSafetyTemp, false);
  evaluateHysteresisChannel(hystHeater, heaterSafetyTemp, true);
  evaluateHysteresisChannel(hystFogger, fanSafetyTemp, false);
  evaluateHysteresisChannel(hystAlarm, fanSafetyTemp, false);

  // Run control logic based on state
  runControlLogic();

  // Final authority: arbiter outputs and hard floor win over all comfort logic.
  enforceAutoSafetyArbiter();

  // Safety checks
  esp_task_wdt_reset();
}

void runControlLogic() {
  // Priority 1: Safety (already handled by state machine)
  
  // Priority 2: Heating
  advancedHeaterControl();

  // Priority 3: Cooling (Fogger + Sprinkler)
  foggerControl();
  sprinklerControl();

  // Ceiling Fan (temperature-based)
  ceilingFanControl();

  // Priority 4: Ventilation
  if (!foggerActive) {
    checkMinimumVentilation();
    broilerAirflowControl();
  }

  // ═══════════════════════════════════════════════════════════════
  // CHECK & EXPIRE MANUAL OVERRIDES (Fan, Light, Alarm)
  // Each manual override expires after MANUAL_OVERRIDE_TIMEOUT (15-20min)
  // During active override → automation SKIPS that device entirely
  // ═══════════════════════════════════════════════════════════════
  if (fanManualOverride) {
    if (fanManualTime > 0 && (millis() - fanManualTime >= MANUAL_OVERRIDE_TIMEOUT)) {
      fanManualOverride = false; fanManualTime = 0;
      Serial.println("⏱️ Fan manual override EXPIRED — returning to auto");
    }
    // Don't touch fan while manual override active (except safety states below)
  }

  // Priority 5: Main fan/alarm based on hysteresis + state
  // ⚠️ Fan speed is now driven by HYSTERESIS STAGE LEVEL, not raw state alone.
  // This ensures timing protection (60s min ON/OFF) prevents relay chattering.
  switch (currentState) {
    case STATE_EMERGENCY:
      requestFan(true, "HIGH");
      requestAlarm(true);
      gsmQueueAlert("temperature", "🚨 EMERGENCY! Temp=" + String(temperature,1) + "°C HSI=" + String(currentHSI,1));
      break;
    case STATE_DANGER:
      requestFan(true, "HIGH");
      requestAlarm(hystAlarm.activeStageLevel > 0 || (ammonia > rules.ammoniaAlarm && nh3VentilationConfirmed));
      break;
    case STATE_WARNING: {
      // WARNING: fan override respected only if NOT in danger zone
      if (!fanManualOverride) {
        int fanStage = hystFan.activeStageLevel;
        if (fanStage >= 3) requestFan(true, "HIGH");
        else if (fanStage == 2) requestFan(true, "MEDIUM");
        else if (fanStage == 1) requestFan(true, "LOW");
        else requestFan(true, "LOW"); // WARNING state = at least LOW
      }
      requestAlarm(false);
      break;
    }
    case STATE_NORMAL:
      // NORMAL: fully respect manual overrides
      if (!fanManualOverride) {
        if (!minVentActive && !foggerActive) {
          if (hystFan.activeStageLevel > 0) {
            String speed = hystFan.activeStageLevel >= 3 ? "HIGH" : hystFan.activeStageLevel == 2 ? "MEDIUM" : "LOW";
            requestFan(true, speed);
          } else {
            requestFan(false, "OFF");
          }
        }
      }
      requestAlarm(false);
      break;
    case STATE_SENSOR_FAIL:
      // SENSOR_FAIL: safety overrides everything
      { unsigned long elapsed = millis() - stateEnteredAt;
        unsigned long fanCycle = ESM_FAN_ON_MS + ESM_FAN_OFF_MS;
        bool shouldFan = (elapsed % fanCycle) < ESM_FAN_ON_MS;
        requestFan(shouldFan, shouldFan ? "HIGH" : "OFF");
        unsigned long alarmCycle = ESM_ALARM_ON_MS + ESM_ALARM_OFF_MS;
        requestAlarm((elapsed % alarmCycle) < ESM_ALARM_ON_MS);
        requestHeater(false); requestFogger(false);
      }
      gsmQueueAlert("temperature", "⚠️ SENSOR FAIL! Survival ventilation active.");
      break;
    default: break;
  }

  // Lighting (respect manual override)
  if (lightSchedule.manualOverride) {
    if (lightManualOverrideTime > 0 && (millis() - lightManualOverrideTime >= MANUAL_OVERRIDE_TIMEOUT)) {
      lightSchedule.manualOverride = false; lightManualOverrideTime = 0;
      Serial.println("⏱️ Light manual override EXPIRED — returning to auto");
    }
    // Skip auto lighting while manual override active
  } else {
    controlLighting();
  }
}

// --- Module B: Heater Control (gated by hysteresis timing) ---
void advancedHeaterControl() {
  if (!heaterSettings.enabled) {
    if (!heaterManualOverride && heaterOn) requestHeater(false);
    return;
  }
  if (heaterManualOverride && temperature <= heaterSettings.safetyMaxTemp) {
    if (heaterManualTime > 0 && (millis() - heaterManualTime >= MANUAL_OVERRIDE_TIMEOUT)) {
      heaterManualOverride = false; heaterManualTime = 0;
    } else return;
  }
  if (temperature > heaterSettings.safetyMaxTemp) { requestHeater(false); return; }
  
  // Use hysteresis result instead of raw threshold comparison
  // This enforces 60s min ON/OFF timing to prevent relay chattering
  if (hystHeater.activeStageLevel > 0 && !heaterOn && safetyEngine.isHeaterAllowed()) {
    requestHeater(true);
  } else if (hystHeater.activeStageLevel == 0 && heaterOn) {
    requestHeater(false);
  }
}

// --- Module C: Fogger ---
void foggerControl() {
  if (!foggerSettings.enabled) {
    if (!foggerManualOverride && (foggerActive || foggerOn)) requestFogger(false);
    foggerActive = false; foggerInSpray = false;
    return;
  }
  // ═══ FULL MANUAL MODE: skip automation entirely ═══
  if (localManualOverride) return;
  if (foggerManualOverride) {
    if (foggerManualTime > 0 && (millis() - foggerManualTime >= MANUAL_OVERRIDE_TIMEOUT)) {
      foggerManualOverride = false; foggerManualTime = 0;
    } else return;
  }
  if (sensorErrorMode || emergencySurvivalMode || currentState == STATE_SENSOR_FAIL) {
    if (foggerActive || foggerOn) { requestFogger(false); foggerActive = false; foggerInSpray = false; }
    return;
  }

  float foggerTemp = dht2Available ? worstCaseMaxTemp : temperature;
  float foggerHSI = dht2Available ? calculateHSI(worstCaseMaxTemp, humidity) : currentHSI;
  bool heatStressOn = (foggerHSI >= SPRINKLER_HSI_ON && humidity < foggerSettings.startHumidityMax);
  bool heatStressOff = (foggerHSI <= SPRINKLER_HSI_OFF || humidity >= foggerSettings.stopHumidity);

  if ((foggerTemp <= foggerSettings.stopTemp && heatStressOff) || humidity >= foggerSettings.stopHumidity) {
    if (foggerActive) { requestFogger(false); foggerActive = false; foggerInSpray = false; }
    return;
  }
  unsigned long now = millis();
  if (!foggerActive && ((foggerTemp >= foggerSettings.startTemp && humidity < foggerSettings.startHumidityMax) || heatStressOn)) {
    foggerActive = true; foggerCycleCount = 0;
    requestFogger(true); foggerInSpray = true; foggerSprayStart = now;
    requestFan(true, "HIGH"); // Exhaust MUST run during fogger
  }
  if (foggerActive) {
    if (foggerInSpray && (now - foggerSprayStart >= (unsigned long)foggerSettings.onSeconds * 1000UL)) {
      requestFogger(false); foggerInSpray = false; foggerPauseStart = now; foggerCycleCount++;
    }
    if (!foggerInSpray && (now - foggerPauseStart >= (unsigned long)foggerSettings.pauseSeconds * 1000UL)) {
      if ((foggerTemp >= foggerSettings.startTemp && humidity < foggerSettings.startHumidityMax) || heatStressOn) {
        requestFogger(true); foggerInSpray = true; foggerSprayStart = now;
      } else { requestFogger(false); foggerActive = false; }
    }
  }
}

// --- Module C2: Roof Sprinkler ---
void sprinklerControl() {
  static bool sprinklerCycleActive = false;
  static bool sprinklerSprayPhase = false;
  static unsigned long sprinklerPhaseStarted = 0;
  static unsigned long sprinklerWindowStart = 0;
  static unsigned long sprinklerDailyOnMs = 0;

  unsigned long now = millis();

  // ═══ FULL MANUAL MODE: skip automation entirely ═══
  if (localManualOverride) {
    sprinklerCycleActive = false;
    sprinklerSprayPhase = false;
    return;
  }

  if (sprinklerWindowStart == 0 || intervalPassed(now, sprinklerWindowStart, 24UL * 60UL * 60UL * 1000UL)) {
    sprinklerWindowStart = now;
    sprinklerDailyOnMs = 0;
  }

  if (sprinklerManualOverride) {
    if (sprinklerManualTime > 0 && safeElapsed(now, sprinklerManualTime) >= MANUAL_OVERRIDE_TIMEOUT) {
      sprinklerManualOverride = false;
      sprinklerManualTime = 0;
      Serial.println("⏱️ Sprinkler manual override EXPIRED — returning to auto");
    } else {
      return;
    }
  }

  if (sensorErrorMode || emergencySurvivalMode || currentState == STATE_SENSOR_FAIL) {
    sprinklerCycleActive = false;
    sprinklerSprayPhase = false;
    requestSprinkler(false);
    return;
  }

  // Fogger and roof sprinkler must never run together: both add moisture load.
  if (foggerActive || foggerOn) {
    sprinklerCycleActive = false;
    sprinklerSprayPhase = false;
    requestSprinkler(false);
    return;
  }

  float sprinklerHSI = dht2Available ? calculateHSI(worstCaseMaxTemp, humidity) : currentHSI;
  const unsigned long sprinklerMaxDailyMs = (unsigned long)SPRINKLER_MAX_DAILY_MIN * 60000UL;

  if (sprinklerDailyOnMs >= sprinklerMaxDailyMs) {
    sprinklerCycleActive = false;
    sprinklerSprayPhase = false;
    requestSprinkler(false);
    return;
  }

  if (!sprinklerCycleActive) {
    if (sprinklerHSI >= SPRINKLER_HSI_ON) {
      sprinklerCycleActive = true;
      sprinklerSprayPhase = true;
      sprinklerPhaseStarted = now;
      requestSprinkler(true);
    } else {
      requestSprinkler(false);
    }
    return;
  }

  if (sprinklerSprayPhase) {
    if (intervalPassed(now, sprinklerPhaseStarted, (unsigned long)SPRINKLER_CYCLE_ON_SEC * 1000UL)) {
      sprinklerDailyOnMs += safeElapsed(now, sprinklerPhaseStarted);
      sprinklerSprayPhase = false;
      sprinklerPhaseStarted = now;
      requestSprinkler(false);
    }
    return;
  }

  if (sprinklerHSI <= SPRINKLER_HSI_OFF) {
    sprinklerCycleActive = false;
    requestSprinkler(false);
    return;
  }

  if (intervalPassed(now, sprinklerPhaseStarted, (unsigned long)SPRINKLER_CYCLE_OFF_SEC * 1000UL)) {
    sprinklerSprayPhase = true;
    sprinklerPhaseStarted = now;
    requestSprinkler(true);
  }
}

// --- Module C3: Ceiling Fan ---
void ceilingFanControl() {
  unsigned long now = millis();

  // ═══ FULL MANUAL MODE: skip automation entirely ═══
  // When user enables "Stop Automation" (localManualOverride),
  // ceiling fan is fully under user control — no temp-based override.
  if (localManualOverride) {
    return;
  }

  if (ceilingFanManualOverride) {
    if (ceilingFanManualTime > 0 && safeElapsed(now, ceilingFanManualTime) >= MANUAL_OVERRIDE_TIMEOUT) {
      ceilingFanManualOverride = false;
      ceilingFanManualTime = 0;
      Serial.println("⏱️ Ceiling fan manual override EXPIRED — returning to auto");
    } else {
      return;
    }
  }

  if (sensorErrorMode || emergencySurvivalMode || currentState == STATE_SENSOR_FAIL) {
    requestCeilingFan(false);
    return;
  }

  float ceilingTemp = dht2Available ? worstCaseMaxTemp : temperature;

  if (ceilingTemp >= CEILING_FAN_ON_TEMP) {
    requestCeilingFan(true);
  } else if (ceilingTemp <= CEILING_FAN_OFF_TEMP) {
    requestCeilingFan(false);
  }
}

// --- Module A: Minimum Ventilation ---
void checkMinimumVentilation() {
  if (!minVentSettings.enabled) {
    if (minVentActive || minVentInCycle) {
      minVentActive = false; minVentInCycle = false;
      if (!fanManualOverride) requestFan(false, "OFF");
    }
    return;
  }
  if (temperature >= minVentSettings.tempThreshold) { minVentActive = false; return; }
  minVentActive = true;
  unsigned long now = millis();
  if (nh3VentilationConfirmed && (ammonia > rules.ammoniaAlarm || ammonia > rules.ammoniaFan)) {
    requestFan(true, "HIGH"); return;
  }
  if (minVentSettings.ceilingFanAlwaysOn && !circulationFanManualOverride) requestCirculationFan(true);
  unsigned long intervalMs = (unsigned long)minVentSettings.intervalMinutes * 60000UL;
  if (!minVentInCycle && (now - lastMinVentCycle >= intervalMs)) {
    minVentInCycle = true; minVentCycleStart = now; requestFan(true, "HIGH");
  }
  if (minVentInCycle && (now - minVentCycleStart >= (unsigned long)minVentSettings.cycleSeconds * 1000UL)) {
    minVentInCycle = false; lastMinVentCycle = now; requestFan(false, "OFF");
  }
}

// --- Module D: Broiler Airflow ---
void broilerAirflowControl() {
  if (!airflowSettings.enabled || isLayer()) return;
  if (circulationFanManualOverride) {
    if (circulationFanManualTime > 0 && (millis() - circulationFanManualTime >= MANUAL_OVERRIDE_TIMEOUT)) {
      circulationFanManualOverride = false; circulationFanManualTime = 0;
    } else return;
  }
  int age = farmConfig.chickAgeDays;
  if (age < airflowSettings.earlyAgeDays) { requestCirculationFan(false); return; }
  bool daytime = (currentHour >= 6 && currentHour < 20);
  unsigned long now = millis();
  auto runIntermittent = [&](int onSec, int intMin) {
    unsigned long intMs = (unsigned long)intMin * 60000UL;
    if (!airflowInCycle && (now - lastAirflowCycle >= intMs)) {
      airflowInCycle = true; airflowCycleStart = now; requestCirculationFan(true);
    }
    if (airflowInCycle && (now - airflowCycleStart >= (unsigned long)onSec * 1000UL)) {
      airflowInCycle = false; lastAirflowCycle = now; requestCirculationFan(false);
    }
  };
  if (age < airflowSettings.midAgeDays) {
    runIntermittent(airflowSettings.midOnSeconds, airflowSettings.midIntervalMinutes);
  } else if (daytime) {
    requestCirculationFan(true);
  } else {
    runIntermittent(airflowSettings.nightOnSeconds, airflowSettings.nightIntervalMinutes);
  }
}

// --- Module E: Lighting (Smart Lighting v2 — flock-aware + LDR + staged fade) ---
// Decision order: manual override → flock schedule → LDR override → staged fade.
// Hardware caveat: this board exposes ONE light relay (GPIO 27). Cloud may
// request fade_circuits = 2 or 3, but we only stage timing on the single
// circuit (full ON/OFF after fade gap). Multi-circuit fade requires extra
// relays wired to spare GPIOs (see docs/firmware/SMART_LIGHTING.md).
void controlLighting() {
  if (lightSchedule.manualOverride || localManualOverride) {
    if (lightSchedule.manualOverride && lightManualOverrideTime > 0 &&
        (millis() - lightManualOverrideTime >= MANUAL_OVERRIDE_TIMEOUT)) {
      lightSchedule.manualOverride = false; lightManualOverrideTime = 0;
    } else return;
  }
  if (!lightSchedule.enabled) return;
  estimateLocalTime();
  int curMin = currentHour * 60 + currentMinute;

  // ── Step 1: determine target ON window from flock_type ──
  bool shouldOn;
  int startMin, endMin;
  bool overnight;

  if (lightSchedule.flockTypeBroiler) {
    // Broiler: brood phase = 23h light, then night-rest window
    int age = farmConfig.chickAgeDays;
    if (lightSchedule.broilerAgeAuto && age > 0 && age <= 7) {
      shouldOn = true;                     // 23h+ light during brood
      startMin = 0; endMin = 1439; overnight = false;
    } else {
      // OFF inside [broilerDarkStart, broilerDarkEnd], ON otherwise
      startMin = lightSchedule.broilerDarkEndMin;     // light-on starts when dark ends
      endMin   = lightSchedule.broilerDarkStartMin;   // light-on ends when dark starts
      overnight = (endMin < startMin);
      shouldOn = overnight ? (curMin >= startMin || curMin <= endMin)
                           : (curMin >= startMin && curMin <= endMin);
    }
  } else {
    // Layer: light_hours = 24 - layer_dark_hours, anchored at start_time
    int lightHours = 24 - lightSchedule.layerDarkHours;
    if (lightHours < 1) lightHours = 1;
    startMin = lightSchedule.startHour * 60 + lightSchedule.startMinute;
    endMin   = (startMin + lightHours * 60) % 1440;
    overnight = (endMin < startMin);
    shouldOn = overnight ? (curMin >= startMin || curMin <= endMin)
                         : (curMin >= startMin && curMin <= endMin);
  }

  // ── Step 2: brightness with fade-in/out (gradual_enabled handled by min/max) ──
  int brightness = 0;
  if (shouldOn) {
    int fromStart, toEnd;
    if (overnight) {
      fromStart = (curMin >= startMin) ? curMin - startMin : (1440 - startMin) + curMin;
      toEnd = (curMin >= startMin) ? (1440 - curMin) + endMin : endMin - curMin;
    } else { fromStart = curMin - startMin; toEnd = endMin - curMin; }
    if (fromStart < lightSchedule.fadeInMinutes) {
      brightness = map(fromStart, 0, lightSchedule.fadeInMinutes, lightSchedule.minBrightness, lightSchedule.maxBrightness);
    } else if (toEnd < lightSchedule.fadeOutMinutes) {
      brightness = map(toEnd, 0, lightSchedule.fadeOutMinutes, lightSchedule.minBrightness, lightSchedule.maxBrightness);
    } else { brightness = lightSchedule.maxBrightness; }
  }

  // ── Step 3: LDR override (only if sensor present & mode != schedule_only) ──
  if (lightSchedule.ldrEnabled && ldrAvailable && lightLux >= 0.0f && lightSchedule.ldrMode != 0) {
    float onLux  = lightSchedule.ldrThresholdLux;
    float offLux = lightSchedule.ldrThresholdLux + lightSchedule.ldrHysteresisLux;
    if (lightSchedule.ldrLightActive) {
      if (lightLux > offLux) lightSchedule.ldrLightActive = false;
    } else {
      if (lightLux < onLux) lightSchedule.ldrLightActive = true;
    }
    bool isDark = lightSchedule.ldrLightActive;

    if (lightSchedule.ldrMode == 2) {
      // Sensor-only: dark drives the light, schedule ignored
      brightness = isDark ? lightSchedule.maxBrightness : 0;
    } else {
      // Hybrid: schedule AND dark required
      if (!isDark) brightness = 0;
      // Power-save: even inside light window, force OFF if it's bright outside
      if (brightness > 0 && lightLux >= lightSchedule.ldrDaylightOffLux) {
        brightness = 0;
      }
    }
  }

  // ── Step 4: staged transition (single-relay fallback) ──
  // On change, delay full ON/OFF by (fadeCircuits - 1) * fadeStepGapMinutes.
  // This is a placeholder that simulates "first circuit immediately" behavior:
  // since we have one relay, we just toggle it normally. The cloud-side fade
  // gap is honored when multiple circuits are physically wired (see docs).
  static int lastBrightness = -1;
  if (brightness != lastBrightness) {
    lastBrightness = brightness;
    Serial.printf("💡 Light → %d%% (flock=%s, lux=%.0f, mode=%d)\n",
      brightness,
      lightSchedule.flockTypeBroiler ? "broiler" : "layer",
      lightLux, lightSchedule.ldrMode);
  }

  requestLight(brightness);
}

// ╔═══════════════════════════════════════════════════════════════════════╗
// ║  SECTION 12: EMERGENCY SURVIVAL & POWER RECOVERY                      ║
// ╚═══════════════════════════════════════════════════════════════════════╝

void checkEmergencyTriggers() {
  unsigned long now = millis();
  if (sensorErrorMode && !cloudConnected && (now - lastCloudSync > CLOUD_TIMEOUT)) {
    enterESM("SENSOR_FAIL + CLOUD_TIMEOUT"); return;
  }
  if (sensorErrorMode && (now - lastValidSensor > ESM_INVALID_TIMEOUT)) {
    enterESM("SENSOR_FAIL >3 min"); return;
  }
  if (esmTriggeredByWatchdog) { esmTriggeredByWatchdog = false; enterESM("WATCHDOG_RESET"); return; }
  if (esmTriggeredByReboot)   { esmTriggeredByReboot = false; enterESM("ABNORMAL_REBOOT"); return; }
  
  bool invalid = isnan(temperature) || isnan(humidity) ||
    temperature < TEMP_SANITY_MIN || temperature > TEMP_SANITY_MAX ||
    humidity < HUMIDITY_SANITY_MIN || humidity > HUMIDITY_SANITY_MAX;
  if (invalid) {
    if (!invalidReadingsActive) { invalidReadingsActive = true; invalidReadingsStart = now; }
    else if (now - invalidReadingsStart >= ESM_INVALID_TIMEOUT) { enterESM("INVALID_READINGS >3 min"); return; }
  } else {
    invalidReadingsActive = false;
    // Recovery is now handled by checkEmergencyRecovery() with 2-min verification.
    // NO instant exit here — prevents mode flapping.
  }
}

void enterESM(String reason) {
  if (emergencySurvivalMode) return;
  if (!safetyEngineEnabled && !manualAbsolute()) return;
  // MANUAL ABSOLUTE (engine OFF): never take over relays — siren + alert only.
  // MANUAL + engine ON: ESM engages normally to protect the flock.
  if (manualAbsolute()) {
    static unsigned long lastManualEsmAlert = 0;
    requestAlarm(true);
    if (millis() - lastManualEsmAlert > 300000UL) {
      lastManualEsmAlert = millis();
      gsmQueueAlert("temperature", "🚨 MANUAL MODE: danger detected (" + reason + ") — board will NOT act. Operator must respond.");
      Serial.println("🚨 [MANUAL] ESM suppressed (manual absolute) — siren + alert only: " + reason);
    }
    return;
  }
  emergencySurvivalMode = true;
  emergencySurvivalStart = millis();
  esmCycleOrigin = millis();  // Lock cycle timer origin (never reset after this)
  esmFanOn = true;
  esmTriggerReason = reason;
  esmRecoveryStarted = false;  // Reset recovery verification
  esmRecoveryStartTime = 0;
  transitionTo(STATE_EMERGENCY, "ESM: " + reason);
  requestFan(true, "HIGH"); requestHeater(false); requestFogger(false);
  requestCirculationFan(false); requestAlarm(true);
  gsmQueueAlert("temperature", "🚨 EMERGENCY SURVIVAL! Reason: " + reason);
  Serial.println("🚨 EMERGENCY SURVIVAL MODE: " + reason);
}

// ═══════════════════════════════════════════════════════════════════════
// ESM CYCLIC VENTILATION
// Uses esmCycleOrigin as fixed timer (never reset by state machine updates)
// Max continuous ON = 2 minutes (ESM_FAN_ON_MS)
// Cycle: 2 min ON → 2 min OFF → repeat
// Alarm: 30s ON → 30s OFF (pulsing)
// All heating/fogger disabled
// ═══════════════════════════════════════════════════════════════════════
void runEmergencySurvivalCycles() {
  // ═══════════════════════════════════════════════════════════════
  // TEMPERATURE-AWARE SURVIVAL (replaces fixed 50% duty cycle)
  // 
  // Old: 2min ON / 2min OFF regardless of temperature → LETHAL.
  //      In 40°C ambient, 2min OFF = birds die.
  //
  // New: Uses actual temperature to decide ventilation intensity.
  //      No sensor → assume worst case → CONTINUOUS ventilation.
  //      INV-1 and INV-7 are enforced by the arbiter independently.
  // ═══════════════════════════════════════════════════════════════
  unsigned long now = millis();
  
  // Always check for recovery
  checkEmergencyRecovery();
  
  bool hasSomeTemp = !isnan(temperature) && !svlTemp.isOffline;
  
  if (hasSomeTemp) {
    if (temperature > SURVIVABLE_TEMP_HIGH) {
      // Hot: CONTINUOUS ventilation, alarm ON, heater OFF
      requestFan(true, "HIGH");
      requestAlarm(true);
      requestHeater(false);
    } else if (temperature < LETHAL_TEMP_LOW) {
      // Cold: reduced ventilation + heating allowed
      unsigned long cycle = ESM_FAN_ON_MS + ESM_FAN_OFF_MS;
      unsigned long elapsed = _safeElapsed(now, esmCycleOrigin) % cycle;
      bool shouldFan = elapsed < ESM_FAN_ON_MS;
      requestFan(shouldFan, shouldFan ? "LOW" : "OFF");
      if (safetyEngine.isHeaterAllowed()) requestHeater(true);
      requestAlarm(false);
    } else {
      // Moderate temp: 80% duty cycle (2min ON, 1min OFF)
      unsigned long cycle = ESM_FAN_ON_MS + (ESM_FAN_OFF_MS / 2);
      unsigned long elapsed = _safeElapsed(now, esmCycleOrigin) % cycle;
      bool shouldFan = elapsed < ESM_FAN_ON_MS;
      requestFan(shouldFan, shouldFan ? "HIGH" : "OFF");
      requestHeater(false);
      requestAlarm(false);
    }
  } else {
    // NO valid temperature: assume WORST CASE → CONTINUOUS
    requestFan(true, "HIGH");
    requestHeater(false);
    requestAlarm(true);
  }
  
  requestFogger(false);
}

// ═══════════════════════════════════════════════════════════════════════
// ESM RECOVERY VERIFICATION
// Sensors must be valid AND stable for 2 continuous minutes before exit.
// If sensors go invalid during verification → restart timer (no flapping).
// ═══════════════════════════════════════════════════════════════════════
void checkEmergencyRecovery() {
  if (!emergencySurvivalMode) return;
  
  bool sensorsValid = !sensorErrorMode && !svlTemp.isOffline && !svlHumidity.isOffline &&
    !isnan(temperature) && !isnan(humidity) &&
    temperature >= TEMP_SANITY_MIN && temperature <= TEMP_SANITY_MAX &&
    humidity >= HUMIDITY_SANITY_MIN && humidity <= HUMIDITY_SANITY_MAX;
  
  unsigned long now = millis();
  
  if (sensorsValid) {
    if (!esmRecoveryStarted) {
      // Start 2-minute verification window
      esmRecoveryStarted = true;
      esmRecoveryStartTime = now;
      Serial.println("🟡 ESM: Sensors valid — starting 2-min recovery verification...");
    } else if (now - esmRecoveryStartTime >= ESM_RECOVERY_VERIFY_MS) {
      // 2 minutes of stable sensors confirmed → exit ESM
      emergencySurvivalMode = false;
      esmRecoveryStarted = false;
      invalidReadingsActive = false;
      // Clear the thermal-plausibility strike counter so a stale count cannot
      // immediately push the controller back into ESM.
      thermalImplausibleCount = 0;
      thermalModelPlausible = true;
      thermalExpectedTemp = temperature;

      transitionTo(STATE_NORMAL, "ESM_RECOVERED_VERIFIED");
      gsmQueueAlert("temperature", "✅ Emergency survival ended - sensors stable for 2 min.");
      Serial.println("🟢 ESM: Recovery verified (2 min stable) → NORMAL");
    }
    // else: still within verification window, keep cycling
  } else {
    // Sensors went invalid again during verification → restart timer
    if (esmRecoveryStarted) {
      esmRecoveryStarted = false;
      esmRecoveryStartTime = 0;
      Serial.println("🔴 ESM: Sensors invalid during verification — timer reset");
    }
  }
}

void startPowerRecoveryPurge(unsigned long outageDuration) {
  if (purgeActive || emergencySurvivalMode || outageDuration < PURGE_OUTAGE_THRESHOLD) return;
  // MANUAL ABSOLUTE (engine OFF): power-recovery purge is automation — skipped.
  if (manualAbsolute()) {
    Serial.println("⏭️ [MANUAL] Power recovery purge skipped — operator keeps full control");
    return;
  }
  // AUTO + safety OFF: only the 42°C floor may move relays. The purge would
  // set fan/heater/fogger targets that nothing clears afterwards.
  if (!safetyEngineEnabled) {
    Serial.println("⏭️ [SAFETY OFF] Power recovery purge skipped — only 42°C protection active");
    return;
  }
  purgeActive = true;
  purgeStartTime = millis();
  measuredOutageDuration = outageDuration;
  
  // Thermal protection: check current temperature for cold-shock risk
  // Use raw DHT reading since SVL may not be populated yet at boot
  float bootTemp = dht.readTemperature();
  if (isnan(bootTemp)) bootTemp = temperature; // fallback to last known
  purgeColdMode = (bootTemp < PURGE_COLD_TEMP);
  
  if (purgeColdMode) {
    // Cold environment: minimum ventilation only (cyclic, not full blast)
    requestFan(true, "LOW");
    requestCirculationFan(false);
    Serial.printf("⚡ POWER RECOVERY PURGE (COLD MODE): T=%.1f°C < %.1f°C — minimum vent for 5 min\n", bootTemp, PURGE_COLD_TEMP);
    gsmQueueAlert("power", "⚡ Power restored after " + String(outageDuration/1000) + "s - cold-safe purge active (T=" + String(bootTemp,1) + "°C).");
  } else {
    // Normal purge: full ventilation
    requestFan(true, "HIGH");
    requestCirculationFan(true);
    Serial.printf("⚡ POWER RECOVERY PURGE: T=%.1f°C — full ventilation for 5 min\n", bootTemp);
    gsmQueueAlert("power", "⚡ Power restored after " + String(outageDuration/1000) + "s - ventilation purge active.");
  }
  requestHeater(false);
  requestFogger(false);
  requestAlarm(false);
}

void checkPowerRecoveryPurge() {
  if (!purgeActive) return;
  
  // ABSOLUTE PURGE AUTHORITY: only purge controls relays
  // State machine is paused (handled in automationEngineTick)
  if (purgeColdMode) {
    // Cold-shock protection: cyclic minimum ventilation (40s ON / 80s OFF)
    unsigned long cyclePos = (millis() - purgeStartTime) % 120000UL;
    if (cyclePos < 40000UL) {
      requestFan(true, "LOW");
    } else {
      requestFan(false, "OFF");
    }
    requestCirculationFan(false);
  } else {
    // Full purge: all fans HIGH continuously
    requestFan(true, "HIGH");
    requestCirculationFan(true);
  }
  requestHeater(false);
  requestFogger(false);
  requestAlarm(false);
  
  if (millis() - purgeStartTime >= PURGE_DURATION) {
    purgeActive = false;
    purgeColdMode = false;
    transitionTo(STATE_NORMAL, "PURGE_COMPLETE");
    Serial.println("✅ Ventilation purge complete → NORMAL state");
    gsmQueueAlert("power", "✅ Power recovery purge finished — normal automation resumed.");
  }
}

// --- NVS Power Tracking ---
// Writes boot alive marker once after stabilizing mode completes so outage
// detection still works across reboots without wearing out NVS flash.
void nvsWriteAliveTimestamp() {
  if (stabilizingMode) return;
  static bool nvsBootMarked = false;
  if (nvsBootMarked) return;
  nvsBootMarked = true;

  preferences.begin(NVS_HEARTBEAT_NS, false);
  preferences.putULong("alive_sec", 1);
  preferences.putBool("clean_flag", true); // Mark as running
  preferences.end();
}

unsigned long nvsReadOutageDuration() {
  preferences.begin(NVS_HEARTBEAT_NS, true);
  unsigned long lastAliveSec = preferences.getULong("alive_sec", 0);
  bool wasClean = preferences.getBool("clean_flag", false);
  preferences.end();
  
  // Clear the clean flag (will be set again by heartbeat)
  preferences.begin(NVS_HEARTBEAT_NS, false);
  preferences.putBool("clean_flag", false);
  preferences.putULong("alive_sec", 0);
  preferences.end();
  
  if (!wasClean || lastAliveSec == 0) {
    // No previous record or unclean shutdown — assume long outage
    Serial.println("⚡ NVS: No alive record found — assuming extended outage");
    return PURGE_OUTAGE_THRESHOLD + 1;
  }
  
  // lastAliveSec = seconds the ESP was alive before power loss
  // The actual outage duration is unknown from ESP perspective alone,
  // but we know power was lost because we rebooted.
  // Use uptime-at-death as minimum estimate: if ESP was running for 10min
  // and had a power restart, it was off for at least the reboot time.
  // For power-related restarts, we trust isPowerRelatedRestart() and
  // use a conservative estimate based on the restart reason.
  if (isPowerRelatedRestart()) {
    // Power event detected — outage was real, assume >3min for safety
    Serial.printf("⚡ NVS: Power restart detected, last alive at %lus uptime\n", lastAliveSec);
    return PURGE_OUTAGE_THRESHOLD + 1;
  }
  
  // Software/watchdog restart — not a power outage
  Serial.printf("⚡ NVS: Software restart (not power), last alive at %lus\n", lastAliveSec);
  return 0; // No purge needed
}

// ╔═══════════════════════════════════════════════════════════════════════╗
// ║  SECTION 13: GSM ALERT QUEUE (async, non-blocking)                    ║
// ╚═══════════════════════════════════════════════════════════════════════╝

void gsmInit() {
  Serial.println("📱 Initializing GSM module (SIM800L)...");
  // NOTE (v8 + TFT): GPIO5 is now the TFT DC line, so the SIM800L RST pin is
  // NOT driven by the MCU anymore. Tie SIM800L RST to 3V3 via a 10k pull-up on
  // the PCB; module reset is done in software with AT+CFUN=1,1 below.
  gsmSerial.begin(GSM_BAUD, SERIAL_8N1, GSM_RX_PIN, GSM_TX_PIN);
  gsmSerial.println("AT+CFUN=1,1");   // soft reset (replaces hardware RST pulse)
  { unsigned long w = millis(); while (millis() - w < 1500) { esp_task_wdt_reset(); while (gsmSerial.available()) gsmSerial.read(); yield(); } }

  
  // Quick AT test (with short timeout)
  gsmSerial.println("AT");
  unsigned long start = millis();
  String resp = "";
  while (millis() - start < 2000) {
    esp_task_wdt_reset();
    while (gsmSerial.available()) resp += (char)gsmSerial.read();
    if (resp.indexOf("OK") != -1) { gsmInitialized = true; break; }
    yield();
  }
  
  if (gsmInitialized) {
    gsmSerial.println("ATE0");
    unsigned long w2 = millis(); while(millis()-w2 < 500) { esp_task_wdt_reset(); while(gsmSerial.available()) gsmSerial.read(); yield(); }
    gsmSerial.println("AT+CMGF=1");
    unsigned long w3 = millis(); while(millis()-w3 < 500) { esp_task_wdt_reset(); while(gsmSerial.available()) gsmSerial.read(); yield(); }
    
    // Check network (non-blocking - will retry in queue processing)
    gsmSerial.println("AT+CREG?");
    unsigned long w4 = millis(); resp = "";
    while(millis()-w4 < 3000) {
      esp_task_wdt_reset();
      while(gsmSerial.available()) resp += (char)gsmSerial.read();
      if (resp.indexOf("+CREG: 0,1") != -1 || resp.indexOf("+CREG: 0,5") != -1) {
        gsmNetworkReady = true; break;
      }
      yield();
    }
    Serial.printf("   GSM: init=%s network=%s\n", gsmInitialized?"OK":"FAIL", gsmNetworkReady?"OK":"WAIT");
  } else {
    Serial.println("   GSM: module not detected (SMS disabled)");
  }
  
  loadSmsSettings();
  
  // ═══ Load water flow calibration from NVS ═══
  preferences.begin("water_cal", true);
  waterPulsesPerLiter = preferences.getFloat("ppl", 450.0f);
  preferences.end();
  Serial.printf("💧 Water calibration: %.1f pulses/liter\n", waterPulsesPerLiter);
}

void gsmQueueAlert(String alertType, String message) {
  // Check if this alert type is enabled
  if (!smsEnabled) return;
  if (alertType == "temperature" && !smsAlertTemp) return;
  if (alertType == "humidity" && !smsAlertHumidity) return;
  if (alertType == "ammonia" && !smsAlertAmmonia) return;
  if (alertType == "power" && !smsAlertPower) return;
  if (alertType == "water" && !smsAlertWater) return;
  
  // ═══════════════════════════════════════════════════════════════
  // CRITICAL ALERT SMS BYPASS:
  // EMERGENCY/SENSOR_FAIL/SURVIVAL states bypass normal SMS cooldown.
  // Critical alerts resend every 2 minutes instead of 30 minutes.
  // This ensures the farmer is ALWAYS notified of life-threatening conditions.
  // ═══════════════════════════════════════════════════════════════
  bool isCriticalState = (currentState == STATE_EMERGENCY || currentState == STATE_SENSOR_FAIL || 
                          emergencySurvivalMode || 
                          safetyEngine.isSafetyActive());
  
  unsigned long effectiveCooldown = isCriticalState ? GSM_CRITICAL_COOLDOWN_MS : smsCooldownMs;
  
  if (!intervalPassed(millis(), lastSmsSentTime, effectiveCooldown)) return;
  
  // For critical alerts, allow duplicate types in queue (resend same alert)
  if (!isCriticalState) {
    // Normal: check for duplicates in queue
    for (int i = 0; i < MAX_GSM_QUEUE; i++) {
      if (gsmQueue[i].pending && gsmQueue[i].alertType == alertType) return;
    }
  }
  
  // Find empty slot
  for (int i = 0; i < MAX_GSM_QUEUE; i++) {
    if (!gsmQueue[i].pending) {
      gsmQueue[i].message = "[Smart Farm" + String(isCriticalState ? " 🚨CRITICAL" : "") + "]\n" + message;
      gsmQueue[i].alertType = alertType;
      gsmQueue[i].pending = true;
      return;
    }
  }
}

void gsmProcessQueue() {
  if (!gsmInitialized || !gsmNetworkReady || phoneNumberCount == 0) return;
  // ═══ FIX #5: Send SMS for power outages even when WiFi is connected ═══
  // Power outage SMS is critical — WiFi may drop any moment during outage
  // Allow SMS for: offline mode, emergency states, AND power outage alerts
  bool hasUrgentPowerAlert = false;
  for (int i = 0; i < MAX_GSM_QUEUE; i++) {
    if (gsmQueue[i].pending && gsmQueue[i].alertType == "power") { hasUrgentPowerAlert = true; break; }
  }
  if (WiFi.status() == WL_CONNECTED && currentState != STATE_EMERGENCY && currentState != STATE_SENSOR_FAIL && !hasUrgentPowerAlert && !powerFailConfirmed) return;

  static int nextRecipient = 0;
  for (int i = 0; i < MAX_GSM_QUEUE; i++) {
    if (!gsmQueue[i].pending) continue;
    if (phoneNumberCount <= 0) {
      nextRecipient = 0;
      gsmQueue[i].pending = false;
      return;
    }
    while (nextRecipient < phoneNumberCount && phoneNumbers[nextRecipient].length() == 0) {
      nextRecipient++;
    }
    if (nextRecipient < phoneNumberCount) {
      if (gsmSendSMS(phoneNumbers[nextRecipient], gsmQueue[i].message)) {
        lastSmsSentTime = millis();
      }
      esp_task_wdt_reset();
      nextRecipient++;
    }
    if (nextRecipient >= phoneNumberCount) {
      nextRecipient = 0;
      gsmQueue[i].pending = false;
    }
    return; // Send at most one recipient per tick so loop() stays well below WDT timeout
  }
}

bool gsmSendSMS(String phone, String message) {
  gsmSerial.print("AT+CMGS=\""); gsmSerial.print(phone); gsmSerial.println("\"");
  unsigned long start = millis();
  bool prompt = false;
  while (millis() - start < 5000) {
    while (gsmSerial.available()) { if (gsmSerial.read() == '>') { prompt = true; break; } }
    if (prompt) break;
    yield(); esp_task_wdt_reset();
  }
  if (!prompt) { gsmSerial.write(27); return false; }
  gsmSerial.print(message);
  gsmSerial.write(26);
  start = millis();
  String resp = "";
  while (millis() - start < 15000) {
    while (gsmSerial.available()) resp += (char)gsmSerial.read();
    if (resp.indexOf("+CMGS:") != -1) return true;
    if (resp.indexOf("ERROR") != -1) return false;
    yield(); esp_task_wdt_reset();
  }
  return false;
}

void loadSmsSettings() {
  preferences.begin("sms_settings", true);
  smsEnabled = preferences.getBool("enabled", true);
  smsAlertTemp = preferences.getBool("temp_alerts", true);
  smsAlertHumidity = preferences.getBool("hum_alerts", true);
  smsAlertAmmonia = preferences.getBool("amm_alerts", true);
  smsAlertPower = preferences.getBool("pow_alerts", true);
  smsAlertWater = preferences.getBool("wat_alerts", true);
  smsCooldownMs = preferences.getULong("cooldown", GSM_COOLDOWN_DEFAULT);
  phoneNumberCount = preferences.getInt("phone_count", 0);
  for (int i = 0; i < phoneNumberCount && i < MAX_PHONE_NUMBERS; i++) {
    phoneNumbers[i] = preferences.getString(("phone_" + String(i)).c_str(), "");
  }
  preferences.end();
}

void saveSmsSettings() {
  preferences.begin("sms_settings", false);
  preferences.putBool("enabled", smsEnabled);
  preferences.putBool("temp_alerts", smsAlertTemp);
  preferences.putBool("hum_alerts", smsAlertHumidity);
  preferences.putBool("amm_alerts", smsAlertAmmonia);
  preferences.putBool("pow_alerts", smsAlertPower);
  preferences.putBool("wat_alerts", smsAlertWater);
  preferences.putULong("cooldown", smsCooldownMs);
  preferences.putInt("phone_count", phoneNumberCount);
  for (int i = 0; i < phoneNumberCount; i++) {
    preferences.putString(("phone_" + String(i)).c_str(), phoneNumbers[i]);
  }
  preferences.end();
}

// ╔═══════════════════════════════════════════════════════════════════════╗
// ║  SECTION 14: NETWORK (unchanged API protocol)                         ║
// ╚═══════════════════════════════════════════════════════════════════════╝

void connectWiFi() {
  Serial.printf("📡 WiFi: Connecting to SSID=[%s] len=%d\n", activeWifiSSID.c_str(), activeWifiSSID.length());
  
  if (activeWifiSSID.length() == 0 || activeWifiSSID == "YOUR_WIFI_SSID") {
    Serial.println("❌ WiFi BLOCKED: SSID is empty or placeholder!");
    Serial.printf("   Raw SSID bytes: ");
    for (int i = 0; i < activeWifiSSID.length(); i++) Serial.printf("%02X ", (uint8_t)activeWifiSSID[i]);
    Serial.println();
    failsafeMode = true; return;
  }
  
  if (WiFi.status() == WL_CONNECTED && WiFi.SSID() == activeWifiSSID) {
    wifiConnected = true;
    wifiFailStreak = 0; wifiBackoffMs = WIFI_BACKOFF_MIN_MS; wifiDownSince = 0;
    Serial.printf("✓ WiFi already connected (IP: %s, RSSI: %d)\n", WiFi.localIP().toString().c_str(), WiFi.RSSI());
    return;
  }

  WiFi.persistent(false);      // Do not erase/rewrite flash credentials on reconnect
  WiFi.setAutoReconnect(true);
  WiFi.setSleep(false);

  // After several failed attempts the radio/driver can get stuck — power-cycle it.
  // Skipped while the setup hotspot is open so the phone stays connected to it.
  if (!wifiPortalActive && wifiFailStreak > 0 && wifiFailStreak % WIFI_RADIO_RESET_STREAK == 0) {
    Serial.printf("♻️ WiFi radio reset (fail streak=%u)\n", wifiFailStreak);
    WiFi.disconnect(true, false);
    WiFi.mode(WIFI_OFF);
    { unsigned long w = millis(); while (millis() - w < 500) { esp_task_wdt_reset(); yield(); } }
  } else {
    WiFi.disconnect(false, false);  // Reconnect radio only; do NOT wipe stored WiFi state
    // Non-blocking wait (200ms) — honors "ZERO delay() in main loop" invariant
    { unsigned long w = millis(); while (millis() - w < 200) { esp_task_wdt_reset(); yield(); } }
  }
  WiFi.mode(wifiPortalActive ? WIFI_AP_STA : WIFI_STA);
  WiFi.begin(activeWifiSSID.c_str(), activeWifiPassword.c_str());
  Serial.printf("📡 WiFi: Attempting connection (max 10s)...\n");
  
  int attempts = 0;
  while (WiFi.status() != WL_CONNECTED && attempts < 20) {
    unsigned long w = millis(); while(millis()-w < 500) { esp_task_wdt_reset(); yield(); }
    attempts++;
    if (attempts % 5 == 0) Serial.printf("   ...attempt %d/20 (status=%d)\n", attempts, WiFi.status());
  }
  wifiConnected = (WiFi.status() == WL_CONNECTED);
  if (wifiConnected) {
    unsigned long downMs = wifiDownSince ? (millis() - wifiDownSince) : 0;
    wifiFailStreak = 0; wifiBackoffMs = WIFI_BACKOFF_MIN_MS; wifiDownSince = 0;
    Serial.printf("✓ WiFi Connected (IP: %s, RSSI: %d, offline %lus)\n",
                  WiFi.localIP().toString().c_str(), WiFi.RSSI(), downMs / 1000UL);
  } else {
    if (wifiFailStreak < 65000) wifiFailStreak++;
    // Exponential backoff with ±15% jitter, capped — avoids hammering the AP
    unsigned long next = wifiBackoffMs * 2UL;
    if (next > WIFI_BACKOFF_MAX_MS) next = WIFI_BACKOFF_MAX_MS;
    long jitter = (long)(next / 100UL) * (long)(random(-15, 16));
    long jittered = (long)next + jitter;
    if (jittered < (long)WIFI_BACKOFF_MIN_MS) jittered = (long)WIFI_BACKOFF_MIN_MS;
    wifiBackoffMs = (unsigned long)jittered;
    Serial.printf("✗ WiFi Failed (status=%d, streak=%u) - local automation active, retry in %lus\n",
                  WiFi.status(), wifiFailStreak, wifiBackoffMs / 1000UL);
    failsafeMode = true;
  }
}

// ╔═══════════════════════════════════════════════════════════════════════╗
// ║  Phase 1 Security: HMAC-SHA256 request signing                         ║
// ║  Signature = HMAC( secret, "<ts>.<nonce>.<rawBody>" )                  ║
// ║  Headers added: X-Timestamp, X-Nonce, X-Signature, X-Secret-Version    ║
// ║  Legacy compatibility is explicit; signed devices require NTP time.      ║
// ╚═══════════════════════════════════════════════════════════════════════╝
static String makeNonce() {
  // 16 hex chars: ts + counter + random — collision-safe per-device per-5min
  static uint32_t counter = 0;
  counter++;
  char buf[40];
  snprintf(buf, sizeof(buf), "%08lx%08lx%08lx",
           (unsigned long)(millis() & 0xFFFFFFFF),
           (unsigned long)counter,
           (unsigned long)esp_random());
  return String(buf);
}

static String hmacSha256Hex(const String& key, const String& msg) {
  uint8_t out[32];
  const mbedtls_md_info_t* info = mbedtls_md_info_from_type(MBEDTLS_MD_SHA256);
  mbedtls_md_context_t ctx;
  mbedtls_md_init(&ctx);
  mbedtls_md_setup(&ctx, info, 1);
  mbedtls_md_hmac_starts(&ctx, (const unsigned char*)key.c_str(), key.length());
  mbedtls_md_hmac_update(&ctx, (const unsigned char*)msg.c_str(), msg.length());
  mbedtls_md_hmac_finish(&ctx, out);
  mbedtls_md_free(&ctx);
  char hex[65];
  for (int i = 0; i < 32; i++) snprintf(hex + i*2, 3, "%02x", out[i]);
  hex[64] = 0;
  return String(hex);
}

// Attach signing headers. Call AFTER addHeader() but BEFORE http.POST/GET.
// `body` should be the exact payload string for POSTs, or "" for GETs.
static void attachSignature(HTTPClient& http, const String& body) {
  // Sign whenever a secret is provisioned. The cloud promotes the device to
  // signed mode (secret_version 1) on the first valid signature, so a freshly
  // flashed board enrols itself without any manual step.
  if (activeDeviceSecret.length() < 32) {
    if (!LEGACY_HMAC_COMPATIBILITY_GATE) {
      Serial.println("🛑 HMAC: legacy compatibility gate is disabled");
    }
    return; // explicitly gated legacy compatibility
  }
  time_t now = time(nullptr);
  if (now < 1700000000) {
    // Never substitute uptime for unix time: the server must be able to
    // enforce its ±300s replay window. The signed-device gate rejects this
    // unsigned request; the next retry occurs after NTP.
    Serial.println("⚠️ HMAC: NTP wall clock unavailable; request will be rejected");
    return;
  }
  String ts = String((unsigned long)now);
  String nonce = makeNonce();
  String msg = ts + "." + nonce + "." + body;
  String sig = hmacSha256Hex(activeDeviceSecret, msg);
  http.addHeader("X-Timestamp", ts);
  http.addHeader("X-Nonce", nonce);
  http.addHeader("X-Signature", sig);
  http.addHeader("X-Secret-Version", String(activeSecretVersion));
}

// ─── Shared cloud transport (v8.9.2) ─────────────────────────────────────
// /sync, /commands and /commands-ack share ONE TLS client and ONE HTTP client,
// so the connection stays open between calls instead of paying a fresh TLS
// handshake (1-2s of blocked loop) every few seconds.
// TLS handling: setInsecure() — the server certificate is NOT pinned. This is
// the same trust level as the previous http.begin(url) calls; request
// authenticity comes from the device token + HMAC signature. Connect,
// handshake and response time are bounded so one call stays under WDT_TIMEOUT.
WiFiClientSecure cloudTls;
HTTPClient cloudHttp;
bool cloudTlsReady = false;
#define CLOUD_CONNECT_TIMEOUT_MS   2500
#define CLOUD_TLS_HANDSHAKE_SEC    3
#define CLOUD_RESPONSE_TIMEOUT_MS  4000

bool cloudHttpBegin(const String &url, uint16_t responseTimeoutMs) {
  if (!cloudTlsReady) {
    cloudTls.setInsecure();
    cloudTls.setHandshakeTimeout(CLOUD_TLS_HANDSHAKE_SEC);
    cloudTlsReady = true;
  }
  cloudHttp.setReuse(true);
  bool ok = cloudHttp.begin(cloudTls, url);
  cloudHttp.setConnectTimeout(CLOUD_CONNECT_TIMEOUT_MS);
  cloudHttp.setTimeout(responseTimeoutMs);
  return ok;
}

// Drop the kept-alive connection (WiFi lost, or heap needed for OTA).
void cloudHttpClose() {
  cloudHttp.end();
  cloudTls.stop();
}

// Report one command result to the cloud. success=false is terminal there.
void sendCommandAck(const String &id, const String &lease, bool success, const char* error) {
  if (id.length() == 0) return;
  String ackUrl = String(API_URL) + "/commands-ack";
  cloudHttpBegin(ackUrl, 3000);
  cloudHttp.addHeader("Content-Type", "application/json");
  cloudHttp.addHeader("x-device-token", activeDeviceToken.c_str());
  StaticJsonDocument<384> adoc;
  adoc["command_ids"][0] = id;
  adoc["acks"][0]["command_id"] = id;
  if (lease.length() > 0) adoc["acks"][0]["lease_token"] = lease;
  adoc["acks"][0]["success"] = success;
  if (!success && error != nullptr && error[0] != '\0') adoc["acks"][0]["error"] = error;
  String ap; serializeJson(adoc, ap);
  attachSignature(cloudHttp, ap);
  esp_task_wdt_reset();
  cloudHttp.POST(ap);
  cloudHttp.end();
  esp_task_wdt_reset();
}

void syncWithCloud() {
  if (!wifiConnected) return;
  HTTPClient &http = cloudHttp;
  String url = String(API_URL) + "/sync";
  cloudHttpBegin(url, CLOUD_RESPONSE_TIMEOUT_MS);
  http.addHeader("Content-Type", "application/json");
  http.addHeader("x-device-token", activeDeviceToken.c_str());
  esp_task_wdt_reset();

  DynamicJsonDocument doc(3072);
  doc["temperature"] = temperature;
  doc["humidity"] = humidity;
  doc["ammonia"] = ammonia;
  doc["water_usage"] = waterFlow;
  if (ldrAvailable) doc["light_lux"] = lightLux;
  doc["nh3_sensor_present"] = mq135Available;
  doc["power_on"] = powerOn;
  doc["fan_on"] = fanOn;
  doc["fan_speed"] = fanSpeed;
  doc["heater_on"] = heaterOn;
  doc["alarm_on"] = alarmOn;
  doc["hsi"] = currentHSI;
  doc["failsafe_mode"] = failsafeMode;
  doc["manual_override"] = localManualOverride;   // hardware-confirmed Auto/Manual mode
  if (localModeChangePending) {
    doc["mode_change_source"] = "physical_button";
    doc["requested_automation_mode"] = localManualOverride ? "MANUAL" : "AUTO";
  }
  doc["sensor_error"] = sensorErrorMode;
  doc["farm_profile"] = farmConfig.farmType;
  doc["farm_type"] = getFarmTypeStr();
  doc["broiler_age_days"] = farmConfig.chickAgeDays;
  doc["wifi_rssi"] = WiFi.RSSI();
  doc["uptime_seconds"] = millis() / 1000;
  doc["broiler_age_source"] = ageSource;
  doc["water_last_2h_avg"] = water2hAvg;
  doc["water_24h_rolling_avg"] = waterRollingAvg;
  doc["water_anomaly_consecutive_count"] = waterAnomalyConsecutive;
  doc["firmware_version"] = FIRMWARE_VERSION;
  doc["restart_reason"] = restartReason;
  doc["total_restarts"] = totalRestarts;
  doc["safe_mode_active"] = safeModeActive;
  doc["purge_active"] = purgeActive;
  doc["purge_cold_mode"] = purgeColdMode;
  doc["measured_outage_ms"] = measuredOutageDuration;
  doc["power_event_type"] = isPowerRelatedRestart() ? "POWER_EVENT" : "NORMAL";
  doc["gas_warmup_done"] = gasWarmupDone;
  doc["ammonia_avg_10"] = gasAvg10;
  doc["consecutive_high_ammonia"] = consecutiveHighNH3;
  doc["power_voltage_rms"] = powerVoltageRMS;
  doc["offline_buffer_count"] = offlineBufCount;
  doc["ota_status"] = otaStatus;
  doc["ota_progress"] = otaProgress;
  doc["power_sensor_present"] = powerSenseAvailable;
  doc["online_duration_seconds"] = onlineDurationSec;
  doc["offline_duration_seconds"] = offlineDurationSec;
  doc["circulation_fan_on"] = circulationFanOn;
  doc["ceiling_fan_on"] = ceilingFanOn;
  doc["sprinkler_on"] = sprinklerOn;
  doc["fogger_on"] = foggerOn;
  doc["min_vent_active"] = minVentActive;
  doc["fogger_active"] = foggerActive;
  doc["light_brightness"] = lightBrightness;
  doc["cached_settings_version"] = cachedSettingsVersion;
  doc["system_state"] = stateNames[currentState];
  doc["dht2_available"] = dht2Available;
  doc["relay_count"] = 8;
  if (dht2Available) { doc["temperature2"] = temperature2; doc["humidity2"] = humidity2; }
  // Phase 3: reliability metrics
  doc["consecutive_failed_syncs"] = consecutiveFailedSyncs;
  {
    int rssi = WiFi.RSSI();
    int rssiScore = constrain(map(rssi, -90, -50, 0, 60), 0, 60);
    int failPenalty = min(40, (int)consecutiveFailedSyncs * 8);
    int qScore = constrain(40 + rssiScore - failPenalty, 0, 100);
    doc["connection_quality_score"] = qScore;
  }

  String payload;
  serializeJson(doc, payload);
  attachSignature(http, payload);
  int httpCode = http.POST(payload);
  esp_task_wdt_reset();

  if (httpCode == 200) {
    String response = http.getString();
    http.end();   // free shared client before handleCloudResponse / offlineBufferSync
    handleCloudResponse(response);
    cloudConnected = true;
    lastCloudSync = millis();
    consecutiveFailedSyncs = 0;
    if (consecutiveSuccessfulSyncs < 65535) consecutiveSuccessfulSyncs++;
    // Phase 3: Failsafe auto-recovery — exit after 3 successful syncs IF no recent invariant breach (last 5 min)
    if (failsafeMode && consecutiveSuccessfulSyncs >= 3 &&
        (lastInvariantBreachAt == 0 || millis() - lastInvariantBreachAt > 300000UL)) {
      failsafeMode = false;
      Serial.println("✅ [FAILSAFE] Auto-recovered after 3 successful syncs (no recent invariant breach)");
    }
    if (offlineBufCount > 0) offlineBufferSync();
  } else {
    http.end();
    consecutiveSuccessfulSyncs = 0;
    if (consecutiveFailedSyncs < 65535) consecutiveFailedSyncs++;
    if (millis() - lastCloudSync > CLOUD_TIMEOUT) {
      failsafeMode = true; cloudConnected = false;
    }
  }
}

// ─── Shared cloud-config appliers ───────────────────────────────────────
// The cloud speaks two shapes: /sync sends snake_case ("settings",
// "advanced_automation", "lighting"), /config sends camelCase ("thresholds",
// "heater", "lighting"). Both are accepted here so layer AUTO mode always
// receives the user's configured thresholds instead of silently falling back
// to the hardcoded LAYER_* constants.

void applyLightingObject(JsonObject ls) {
  if (ls.isNull()) return;
  lightSchedule.enabled = ls["enabled"] | true;
  lightSchedule.startHour = ls["start_hour"] | 5;
  lightSchedule.startMinute = ls["start_minute"] | 0;
  lightSchedule.endHour = ls["end_hour"] | 21;
  lightSchedule.endMinute = ls["end_minute"] | 0;
  lightSchedule.fadeInMinutes = ls["fade_in_minutes"] | 30;
  lightSchedule.fadeOutMinutes = ls["fade_out_minutes"] | 30;
  lightSchedule.minBrightness = ls["min_brightness"] | 0;
  lightSchedule.maxBrightness = ls["max_brightness"] | 100;
  // LDR settings
  lightSchedule.ldrEnabled = ls["ldr_enabled"] | false;
  lightSchedule.ldrThresholdLux = ls["ldr_threshold_lux"] | 50.0f;
  lightSchedule.ldrHysteresisLux = ls["ldr_hysteresis_lux"] | 20.0f;
  const char* mode = ls["ldr_mode"] | "hybrid";
  if (strcmp(mode, "schedule_only") == 0) lightSchedule.ldrMode = 0;
  else if (strcmp(mode, "sensor_only") == 0) lightSchedule.ldrMode = 2;
  else lightSchedule.ldrMode = 1; // hybrid
  // Smart Lighting v2 — flock-aware schedule + power-save
  lightSchedule.ldrDaylightOffLux = ls["ldr_daylight_off_lux"] | 300.0f;
  lightSchedule.fadeCircuits      = constrain((int)(ls["fade_circuits"] | 2), 1, 3);
  lightSchedule.fadeStepGapMinutes= constrain((int)(ls["fade_step_gap_minutes"] | 5), 1, 30);
  const char* flock = ls["flock_type"] | "layer";
  lightSchedule.flockTypeBroiler  = (strcmp(flock, "broiler") == 0);
  lightSchedule.layerDarkHours    = constrain((int)(ls["layer_dark_hours"] | 9), 4, 16);
  lightSchedule.broilerAgeAuto    = ls["broiler_age_auto"] | true;
  // Times come as "HH:MM:SS" strings — parse to minutes-of-day
  auto parseHHMM = [](const char* s, int fallback) -> int {
    if (!s) return fallback;
    int h = 0, m = 0;
    if (sscanf(s, "%d:%d", &h, &m) >= 1) return (h * 60 + m) % 1440;
    return fallback;
  };
  lightSchedule.broilerDarkStartMin = parseHHMM(ls["broiler_dark_start"] | (const char*)nullptr, 23 * 60);
  lightSchedule.broilerDarkEndMin   = parseHHMM(ls["broiler_dark_end"]   | (const char*)nullptr, 5 * 60);
  // Cloud also sends "start_time"/"end_time" ("HH:MM:SS") and "gradual_enabled"
  if (ls.containsKey("start_time")) {
    int m = parseHHMM(ls["start_time"] | (const char*)nullptr, lightSchedule.startHour * 60 + lightSchedule.startMinute);
    lightSchedule.startHour = m / 60; lightSchedule.startMinute = m % 60;
  }
  if (ls.containsKey("end_time")) {
    int m = parseHHMM(ls["end_time"] | (const char*)nullptr, lightSchedule.endHour * 60 + lightSchedule.endMinute);
    lightSchedule.endHour = m / 60; lightSchedule.endMinute = m % 60;
  }
  if (ls.containsKey("gradual_enabled")) lightSchedule.enabled = ls["gradual_enabled"] | true;
  if (ls.containsKey("startHour")) lightSchedule.startHour = ls["startHour"];
  if (ls.containsKey("startMinute")) lightSchedule.startMinute = ls["startMinute"];
  if (ls.containsKey("endHour")) lightSchedule.endHour = ls["endHour"];
  if (ls.containsKey("endMinute")) lightSchedule.endMinute = ls["endMinute"];
  if (ls.containsKey("fadeInMinutes")) lightSchedule.fadeInMinutes = ls["fadeInMinutes"];
  if (ls.containsKey("fadeOutMinutes")) lightSchedule.fadeOutMinutes = ls["fadeOutMinutes"];
  if (ls.containsKey("minBrightness")) lightSchedule.minBrightness = ls["minBrightness"];
  if (ls.containsKey("maxBrightness")) lightSchedule.maxBrightness = ls["maxBrightness"];
  // NOTE: Do NOT reset lightSchedule.manualOverride here
  // Manual override state is managed by commands only
}

void applyFarmSettingsObject(JsonObject st) {
  if (st.isNull()) return;
  if (st.containsKey("temperature_min")) rules.tempMin = st["temperature_min"];
  if (st.containsKey("temperature_max")) rules.tempMax = st["temperature_max"];
  if (st.containsKey("ammonia_max")) rules.ammoniaFan = st["ammonia_max"];
  if (st.containsKey("fan_high_temp_min")) rules.tempFanHigh = st["fan_high_temp_min"];
  if (st.containsKey("humidity_min")) rules.humidityLow = st["humidity_min"];
  if (st.containsKey("humidity_max")) rules.humidityHigh = st["humidity_max"];
  if (st.containsKey("hsi_mild_threshold")) rules.hsiFanLow = st["hsi_mild_threshold"];
  if (st.containsKey("hsi_moderate_threshold")) rules.hsiFanHigh = st["hsi_moderate_threshold"];
  if (st.containsKey("hsi_severe_threshold")) rules.hsiEmergency = st["hsi_severe_threshold"];
  if (st.containsKey("hsi_emergency_threshold")) rules.hsiCritical = st["hsi_emergency_threshold"];
  updateHysteresisThresholds();
}

void applyAdvancedAutomationObject(JsonObject adv) {
  if (adv.isNull()) return;
  if (adv.containsKey("min_vent")) {
    JsonObject mv = adv["min_vent"];
    minVentSettings.enabled = mv["enabled"] | minVentSettings.enabled;
    minVentSettings.tempThreshold = mv["temp_threshold"] | minVentSettings.tempThreshold;
    minVentSettings.cycleSeconds = mv["cycle_seconds"] | minVentSettings.cycleSeconds;
    minVentSettings.intervalMinutes = mv["interval_minutes"] | minVentSettings.intervalMinutes;
    minVentSettings.ceilingFanAlwaysOn = mv["ceiling_fan_always_on"] | minVentSettings.ceilingFanAlwaysOn;
  }
  if (adv.containsKey("heater")) {
    JsonObject ht = adv["heater"];
    heaterSettings.enabled = ht["enabled"] | heaterSettings.enabled;
    heaterSettings.layerOnTemp = ht["on_temp"] | heaterSettings.layerOnTemp;
    heaterSettings.layerOffTemp = ht["off_temp"] | heaterSettings.layerOffTemp;
    heaterSettings.tolerance = ht["tolerance"] | heaterSettings.tolerance;
  }
  if (adv.containsKey("fogger")) {
    JsonObject fg = adv["fogger"];
    foggerSettings.enabled = fg["enabled"] | foggerSettings.enabled;
    foggerSettings.startTemp = fg["start_temp"] | foggerSettings.startTemp;
    foggerSettings.startHumidityMax = fg["start_humidity_max"] | foggerSettings.startHumidityMax;
    foggerSettings.stopTemp = fg["stop_temp"] | foggerSettings.stopTemp;
    foggerSettings.stopHumidity = fg["stop_humidity"] | foggerSettings.stopHumidity;
    foggerSettings.onSeconds = fg["on_seconds"] | foggerSettings.onSeconds;
    foggerSettings.pauseSeconds = fg["pause_seconds"] | foggerSettings.pauseSeconds;
  }
  if (adv.containsKey("airflow")) {
    JsonObject af = adv["airflow"];
    airflowSettings.enabled = af["enabled"] | airflowSettings.enabled;
    airflowSettings.earlyAgeDays = af["early_age_days"] | airflowSettings.earlyAgeDays;
    airflowSettings.midAgeDays = af["mid_age_days"] | airflowSettings.midAgeDays;
    airflowSettings.midOnSeconds = af["mid_on_seconds"] | airflowSettings.midOnSeconds;
    airflowSettings.midIntervalMinutes = af["mid_interval_minutes"] | airflowSettings.midIntervalMinutes;
    airflowSettings.nightOnSeconds = af["night_on_seconds"] | airflowSettings.nightOnSeconds;
    airflowSettings.nightIntervalMinutes = af["night_interval_minutes"] | airflowSettings.nightIntervalMinutes;
  }
  updateHysteresisThresholds();
}

void applyCloudFarmType(const String& ft) {
  int newType = (ft == "BROILER" || ft == "broiler") ? FARM_PROFILE_BROILER : FARM_PROFILE_LAYER;
  if (newType != farmConfig.farmType) {
    farmConfig.farmType = newType; saveFarmProfile();
    if (isLayer()) loadLayerRules(); else loadBroilerRules();
    Serial.printf("🐔 Farm profile switched from cloud → %s\n", getFarmTypeStr().c_str());
  }
  safetyEngine.setBroilerMode(isBroiler());
}

static bool configNumberIn(JsonObject obj, const char* key, float lo, float hi) {
  if (!obj.containsKey(key)) return true;
  float value = obj[key].as<float>();
  return isfinite(value) && value >= lo && value <= hi;
}

static bool configPairOrdered(JsonObject obj, const char* lowKey, const char* highKey,
                             float lo, float hi, float minimumGap) {
  // A partial update of an ordered pair is unsafe: validating only the field
  // present in the payload against hard bounds can leave it on the wrong side
  // of the retained field. Reject it atomically instead of applying a
  // relationship that was never checked.
  if (obj.containsKey(lowKey) != obj.containsKey(highKey)) return false;
  if (!obj.containsKey(lowKey)) return true;
  float low = obj[lowKey].as<float>();
  float high = obj[highKey].as<float>();
  return isfinite(low) && isfinite(high) && low >= lo && high <= hi && high >= low + minimumGap;
}

// Validate the complete candidate before applying any field. This is
// intentionally fail-closed: a malformed or cross-field-unsafe response
// leaves the last known-good configuration untouched.
bool validateCloudConfig(JsonDocument& doc) {
  // /sync and older /config responses may expose farm thresholds at the
  // document root instead of under `settings`/`thresholds`. Validate that
  // representation before handleCloudResponse mutates any runtime rule.
  JsonObject root = doc.as<JsonObject>();
  if (root.containsKey("temperature_min") ||
      root.containsKey("temperature_max") ||
      root.containsKey("ammonia_max") ||
      root.containsKey("hsi_mild_threshold") ||
      root.containsKey("hsi_moderate_threshold") ||
      root.containsKey("hsi_severe_threshold") ||
      root.containsKey("hsi_emergency_threshold") ||
      root.containsKey("fan_low_temp_min") ||
      root.containsKey("fan_low_temp_max") ||
      root.containsKey("fan_medium_temp_min") ||
      root.containsKey("fan_medium_temp_max") ||
      root.containsKey("fan_high_temp_min")) {
    if (!configNumberIn(root, "temperature_min", 0, 60) ||
        !configNumberIn(root, "temperature_max", 0, 60) ||
        !configNumberIn(root, "fan_low_temp_min", 0, 60) ||
        !configNumberIn(root, "fan_low_temp_max", 0, 60) ||
        !configNumberIn(root, "fan_medium_temp_min", 0, 60) ||
        !configNumberIn(root, "fan_medium_temp_max", 0, 60) ||
        !configNumberIn(root, "fan_high_temp_min", 0, 60) ||
        !configNumberIn(root, "ammonia_max", 0, 200) ||
        !configNumberIn(root, "hsi_mild_threshold", 50, 100) ||
        !configNumberIn(root, "hsi_moderate_threshold", 50, 100) ||
        !configNumberIn(root, "hsi_severe_threshold", 50, 110) ||
        !configNumberIn(root, "hsi_emergency_threshold", 50, 120) ||
        !configPairOrdered(root, "temperature_min", "temperature_max", 0, 60, 0.5f) ||
        !configPairOrdered(root, "fan_low_temp_min", "fan_low_temp_max", 0, 60, 0.1f) ||
        !configPairOrdered(root, "fan_medium_temp_min", "fan_medium_temp_max", 0, 60, 0.1f) ||
        !configPairOrdered(root, "hsi_mild_threshold", "hsi_moderate_threshold", 50, 120, 0.1f) ||
        !configPairOrdered(root, "hsi_moderate_threshold", "hsi_severe_threshold", 50, 120, 0.1f) ||
        !configPairOrdered(root, "hsi_severe_threshold", "hsi_emergency_threshold", 50, 120, 0.1f)) return false;
  }
  if (doc.containsKey("thresholds")) {
    JsonObject th = doc["thresholds"];
    if (!configNumberIn(th, "tempMin", 0, 60) ||
        !configNumberIn(th, "tempMax", 0, 60) ||
        !configNumberIn(th, "tempFanHigh", 0, 60) ||
        !configNumberIn(th, "humidityMin", 10, 100) ||
        !configNumberIn(th, "humidityMax", 10, 100) ||
        !configNumberIn(th, "ammoniaMax", 0, 200) ||
        !configNumberIn(th, "ammoniaAlarm", 0, 200) ||
        !configPairOrdered(th, "tempMin", "tempMax", 0, 60, 0.5f) ||
        !configPairOrdered(th, "humidityMin", "humidityMax", 10, 100, 1.0f) ||
        !configPairOrdered(th, "ammoniaMax", "ammoniaAlarm", 0, 200, 0.1f)) return false;
  }
  if (doc.containsKey("hsi")) {
    JsonObject h = doc["hsi"];
    if (!configNumberIn(h, "mild", 50, 100) ||
        !configNumberIn(h, "moderate", 50, 100) ||
        !configNumberIn(h, "severe", 50, 110) ||
        !configNumberIn(h, "emergency", 50, 120) ||
        !configPairOrdered(h, "mild", "moderate", 50, 120, 0.1f) ||
        !configPairOrdered(h, "moderate", "severe", 50, 120, 0.1f) ||
        !configPairOrdered(h, "severe", "emergency", 50, 120, 0.1f)) return false;
  }
  if (doc.containsKey("heater")) {
    JsonObject ht = doc["heater"];
    if (!configNumberIn(ht, "onTemp", 0, 35) ||
        !configNumberIn(ht, "offTemp", 0, 40) ||
        !configNumberIn(ht, "tolerance", 0.1f, 5) ||
        !configPairOrdered(ht, "onTemp", "offTemp", 0, 40, 0.5f)) return false;
  }
  if (doc.containsKey("minVent")) {
    JsonObject mv = doc["minVent"];
    if (!configNumberIn(mv, "tempThreshold", 0, 60) ||
        !configNumberIn(mv, "cycleSeconds", 1, 900) ||
        !configNumberIn(mv, "intervalMinutes", 1, 1440)) return false;
  }
  if (doc.containsKey("fogger")) {
    JsonObject fg = doc["fogger"];
    if (!configNumberIn(fg, "startTemp", 0, 60) ||
        !configNumberIn(fg, "stopTemp", 0, 60) ||
        !configNumberIn(fg, "startHumidityMax", 10, 100) ||
        !configNumberIn(fg, "stopHumidity", 10, 100) ||
        !configNumberIn(fg, "onSeconds", 1, 900) ||
        !configNumberIn(fg, "pauseSeconds", 1, 3600) ||
        !configPairOrdered(fg, "stopTemp", "startTemp", 0, 60, 0.5f)) return false;
  }
  if (doc.containsKey("settings")) {
    JsonObject st = doc["settings"];
    if (!configNumberIn(st, "temperature_min", 0, 60) ||
        !configNumberIn(st, "temperature_max", 0, 60) ||
        !configNumberIn(st, "fan_low_temp_min", 0, 60) ||
        !configNumberIn(st, "fan_low_temp_max", 0, 60) ||
        !configNumberIn(st, "fan_medium_temp_min", 0, 60) ||
        !configNumberIn(st, "fan_medium_temp_max", 0, 60) ||
        !configNumberIn(st, "fan_high_temp_min", 0, 60) ||
        !configNumberIn(st, "humidity_min", 10, 100) ||
        !configNumberIn(st, "humidity_max", 10, 100) ||
        !configNumberIn(st, "ammonia_max", 0, 200) ||
        !configNumberIn(st, "hsi_mild_threshold", 50, 100) ||
        !configNumberIn(st, "hsi_moderate_threshold", 50, 100) ||
        !configNumberIn(st, "hsi_severe_threshold", 50, 110) ||
        !configNumberIn(st, "hsi_emergency_threshold", 50, 120) ||
        !configPairOrdered(st, "temperature_min", "temperature_max", 0, 60, 0.5f) ||
        !configPairOrdered(st, "fan_low_temp_min", "fan_low_temp_max", 0, 60, 0.1f) ||
        !configPairOrdered(st, "fan_medium_temp_min", "fan_medium_temp_max", 0, 60, 0.1f) ||
        !configPairOrdered(st, "humidity_min", "humidity_max", 10, 100, 1.0f) ||
        !configPairOrdered(st, "hsi_mild_threshold", "hsi_moderate_threshold", 50, 120, 0.1f) ||
        !configPairOrdered(st, "hsi_moderate_threshold", "hsi_severe_threshold", 50, 120, 0.1f) ||
        !configPairOrdered(st, "hsi_severe_threshold", "hsi_emergency_threshold", 50, 120, 0.1f)) return false;
  }
  if (doc.containsKey("advanced_automation")) {
    JsonObject adv = doc["advanced_automation"];
    if (adv.containsKey("min_vent")) {
      JsonObject mv = adv["min_vent"];
      if (!configNumberIn(mv, "temp_threshold", 0, 60) ||
          !configNumberIn(mv, "cycle_seconds", 1, 900) ||
          !configNumberIn(mv, "interval_minutes", 1, 1440)) return false;
    }
    if (adv.containsKey("heater")) {
      JsonObject ht = adv["heater"];
      if (!configNumberIn(ht, "on_temp", 0, 35) ||
          !configNumberIn(ht, "off_temp", 0, 40) ||
          !configNumberIn(ht, "tolerance", 0.1f, 5) ||
          !configPairOrdered(ht, "on_temp", "off_temp", 0, 40, 0.5f)) return false;
    }
    if (adv.containsKey("fogger")) {
      JsonObject fg = adv["fogger"];
      if (!configNumberIn(fg, "start_temp", 0, 60) ||
          !configNumberIn(fg, "stop_temp", 0, 60) ||
          !configNumberIn(fg, "start_humidity_max", 10, 100) ||
          !configNumberIn(fg, "stop_humidity", 10, 100) ||
          !configNumberIn(fg, "on_seconds", 1, 900) ||
          !configNumberIn(fg, "pause_seconds", 1, 3600) ||
          !configPairOrdered(fg, "stop_temp", "start_temp", 0, 60, 0.5f)) return false;
    }
    if (adv.containsKey("airflow")) {
      JsonObject af = adv["airflow"];
      if (!configNumberIn(af, "early_age_days", 0, 999) ||
          !configNumberIn(af, "mid_age_days", 0, 999) ||
          !configNumberIn(af, "mid_on_seconds", 1, 900) ||
          !configNumberIn(af, "mid_interval_minutes", 1, 1440) ||
          !configNumberIn(af, "night_on_seconds", 1, 900) ||
          !configNumberIn(af, "night_interval_minutes", 1, 1440) ||
          !configPairOrdered(af, "early_age_days", "mid_age_days", 0, 999, 1)) return false;
    }
  }
  // Lighting is comfort-only, but malformed values can still create an
  // uncontrolled relay schedule. Validate every numeric field before any
  // lighting object is applied.
  JsonObject lighting;
  if (doc.containsKey("lighting_schedule")) {
    lighting = doc["lighting_schedule"].as<JsonObject>();
  } else if (doc.containsKey("lighting")) {
    lighting = doc["lighting"].as<JsonObject>();
  }
  if (!lighting.isNull() &&
      (!configNumberIn(lighting, "startHour", 0, 23) ||
       !configNumberIn(lighting, "startMinute", 0, 59) ||
       !configNumberIn(lighting, "endHour", 0, 23) ||
       !configNumberIn(lighting, "endMinute", 0, 59) ||
       !configNumberIn(lighting, "fadeInMinutes", 0, 1440) ||
       !configNumberIn(lighting, "fadeOutMinutes", 0, 1440) ||
       !configNumberIn(lighting, "minBrightness", 0, 100) ||
       !configNumberIn(lighting, "maxBrightness", 0, 100) ||
       !configNumberIn(lighting, "fade_circuits", 1, 3) ||
       !configNumberIn(lighting, "fade_step_gap_minutes", 1, 30) ||
       !configNumberIn(lighting, "layer_dark_hours", 4, 16) ||
       !configNumberIn(lighting, "ldr_threshold_lux", 0, 200000) ||
       !configNumberIn(lighting, "ldr_hysteresis_lux", 0, 200000) ||
       !configNumberIn(lighting, "ldr_daylight_off_lux", 0, 200000))) return false;
  if (doc.containsKey("currentHour") && ((int)doc["currentHour"] < 0 || (int)doc["currentHour"] > 23)) return false;
  if (doc.containsKey("currentMinute") && ((int)doc["currentMinute"] < 0 || (int)doc["currentMinute"] > 59)) return false;
  return true;
}

void handleCloudResponse(String response) {
  // 8 KB: /sync may include settings + advanced_automation + lighting blocks
  DynamicJsonDocument doc(8192);
  if (deserializeJson(doc, response) != DeserializationError::Ok) return;
  if (!validateCloudConfig(doc)) {
    Serial.println("🛑 [CONFIG] Unsafe cloud config rejected atomically; last-known-good retained");
    return;
  }
  
  // ═══════════════════════════════════════════════════════════════
  // AUTHORITATIVE MODE SYNC FROM CLOUD
  // The cloud's automation_mode (from farm_settings) is the single
  // source of truth for MANUAL vs AUTO mode. ESP32 MUST respect it.
  // ═══════════════════════════════════════════════════════════════
  if (doc.containsKey("automation_mode")) {
    String cloudMode = doc["automation_mode"] | "AUTO";
    bool shouldBeManual = (cloudMode == "MANUAL");
    if (localModeChangePending) {
      if (shouldBeManual == localManualOverride) {
        localModeChangePending = false;
        persistModeState();
        Serial.printf("🔘☁️ [SYNC] Physical button mode (%s) confirmed by cloud\n", cloudMode.c_str());
      } else {
        Serial.printf("⏳ [SYNC] Waiting for cloud to adopt physical button mode (%s; cloud=%s)\n",
          localManualOverride ? "MANUAL" : "AUTO", cloudMode.c_str());
      }
    } else if (shouldBeManual != localManualOverride) {
      bool wasManual = localManualOverride;
      localManualOverride = shouldBeManual;
      if (localManualOverride) {
        Serial.println("☁️ [SYNC] Cloud automation_mode=MANUAL → local MANUAL enforced");
      } else {
        Serial.println("☁️ [SYNC] Cloud automation_mode=AUTO → local AUTO restored");
        if (wasManual) {
          fanManualOverride = false; fanManualTime = 0;
          heaterManualOverride = false; heaterManualTime = 0;
          foggerManualOverride = false; foggerManualTime = 0;
          circulationFanManualOverride = false; circulationFanManualTime = 0;
          ceilingFanManualOverride = false; ceilingFanManualTime = 0;
          sprinklerManualOverride = false; sprinklerManualTime = 0;
          lightSchedule.manualOverride = false; lightManualOverrideTime = 0;
          fadeInProgress = false;
        }
      }
      persistModeState();   // sticky: survives power/WiFi/sensor loss
    }
  }

  if (doc.containsKey("current_hour")) {
    currentHour = ((int)doc["current_hour"] % 24 + 24) % 24;
    currentMinute = constrain((int)(doc["current_minute"] | 0), 0, 59);
    syncedBaseMinuteOfDay = currentHour * 60 + currentMinute;
    lastTimeSync = millis(); timeValid = true;
  }
  if (doc.containsKey("lighting_schedule")) applyLightingObject(doc["lighting_schedule"]);
  if (doc.containsKey("lighting")) applyLightingObject(doc["lighting"]);
  if (doc.containsKey("settings_version")) {
    cachedSettingsVersion = doc["settings_version"].as<int64_t>();
  }
  if (doc.containsKey("farm_type")) applyCloudFarmType(doc["farm_type"].as<String>());
  // Bird age MUST be resolved before settings/thresholds so loadBroilerRules() never overwrites cloud rules.
  if (doc.containsKey("bird_age_days")) {
    updateAgeFromServer(doc["bird_age_days"]);
  } else if (doc.containsKey("broiler_age_days") && isBroiler()) {
    updateAgeFromServer(doc["broiler_age_days"]);
  }
  if (doc.containsKey("settings")) applyFarmSettingsObject(doc["settings"]);
  if (doc.containsKey("advanced_automation")) applyAdvancedAutomationObject(doc["advanced_automation"]);
  // ═══ Water flow sensor calibration from cloud (diff-checked to save NVS wear) ═══
  if (doc.containsKey("water_pulses_per_liter")) {
    float newCal = doc["water_pulses_per_liter"].as<float>();
    if (newCal >= 100.0f && newCal <= 2000.0f && fabs(newCal - waterPulsesPerLiter) > 0.01f) {
      waterPulsesPerLiter = newCal;
      preferences.begin("water_cal", false);
      preferences.putFloat("ppl", waterPulsesPerLiter);
      preferences.end();
      Serial.printf("💧 Water calibration updated: %.1f pulses/liter\n", waterPulsesPerLiter);
    }
  }
  if (doc.containsKey("sms_settings")) {
    JsonObject sms = doc["sms_settings"];
    bool nextEnabled = sms["enabled"] | true;
    unsigned long nextCooldown = (sms["cooldown_minutes"] | 30) * 60000UL;
    bool smsChanged = (nextEnabled != smsEnabled) || (nextCooldown != smsCooldownMs);
    smsEnabled = nextEnabled;
    smsCooldownMs = nextCooldown;
    if (sms.containsKey("phone_numbers")) {
      JsonArray phones = sms["phone_numbers"];
      int nextCount = min((int)phones.size(), MAX_PHONE_NUMBERS);
      if (nextCount != phoneNumberCount) smsChanged = true;
      for (int i = 0; i < nextCount; i++) {
        String ph = phones[i].as<String>();
        if (i >= phoneNumberCount || phoneNumbers[i] != ph) smsChanged = true;
        phoneNumbers[i] = ph;
      }
      phoneNumberCount = nextCount;
    }
    if (smsChanged) saveSmsSettings();
  }
}

// ─── Cached safety toggle helpers ───
// Goal: even if WiFi/cloud is unreachable for hours, ESP32 keeps using the
// last-known safety_engine_enabled value (loaded at boot from NVS). The
// HARD FLOOR (>42°C → fan+alarm) is hard-coded in firmware and runs
// regardless of cache, cloud, or WiFi state.
void loadCachedSafetyEngine() {
  preferences.begin(NVS_SAFETY_NS, true);
  bool hasKey = preferences.isKey(NVS_SAFETY_KEY);
  bool cached = preferences.getBool(NVS_SAFETY_KEY, true);
  unsigned long syncedAt = preferences.getULong(NVS_SAFETY_TS_KEY, 0);
  preferences.end();
  if (hasKey) {
    safetyEngineEnabled = cached;
    safetyCachedFromNvs = true;
    lastConfigSyncEpoch = syncedAt;
    Serial.printf("🛡️ Safety Engine restored from NVS cache: %s (last sync uptime=%lus ago)\n",
      safetyEngineEnabled ? "ENABLED" : "DISABLED",
      syncedAt);
  } else {
    Serial.println("🛡️ Safety Engine: no NVS cache, defaulting to ENABLED until /config reachable");
  }
}

void saveCachedSafetyEngine(bool val) {
  preferences.begin(NVS_SAFETY_NS, false);
  preferences.putBool(NVS_SAFETY_KEY, val);
  preferences.putULong(NVS_SAFETY_TS_KEY, (unsigned long)(millis() / 1000UL));
  preferences.end();
}

void fetchConfig() {
  // Offline path: keep using cached safetyEngineEnabled. Hard Floor stays armed.
  if (!wifiConnected) {
    configFetchFailStreak++;
    if (configFetchFailStreak == 1 || (configFetchFailStreak % 30) == 0) {
      Serial.printf("⚠️ /config skipped: WiFi down (streak=%u). "
                    "Using cached safety=%s. Hard Floor (>42°C) remains active.\n",
        configFetchFailStreak, safetyEngineEnabled ? "ON" : "OFF");
    }
    return;
  }

  HTTPClient &http = cloudHttp;
  String url = String(API_URL) + "/config";
  if (!cloudHttpBegin(url, CLOUD_RESPONSE_TIMEOUT_MS)) {
    configFetchFailStreak++;
    Serial.println("⚠️ /config: cloudHttpBegin() failed — keeping cached safety state");
    return;
  }
  http.addHeader("x-device-token", activeDeviceToken.c_str());
  esp_task_wdt_reset();
  attachSignature(http, "");
  int code = http.GET();
  esp_task_wdt_reset();

  if (code != 200) {
    configFetchFailStreak++;
    if (configFetchFailStreak == 1 || (configFetchFailStreak % 10) == 0) {
      Serial.printf("⚠️ /config HTTP %d (streak=%u) — keeping cached safety=%s, Hard Floor active\n",
        code, configFetchFailStreak, safetyEngineEnabled ? "ON" : "OFF");
    }
    http.end();
    return;
  }

  String resp = http.getString();
  http.end();
  // 8 KB: /config payload carries thresholds + all module configs
  DynamicJsonDocument doc(8192);
  DeserializationError jerr = deserializeJson(doc, resp);
  if (jerr) {
    configFetchFailStreak++;
    Serial.printf("⚠️ /config JSON parse failed (%s) — keeping cached safety state\n", jerr.c_str());
    return;
  }
  if (!validateCloudConfig(doc)) {
    configFetchFailStreak++;
    Serial.println("🛑 /config rejected: unsafe threshold/timer cross-field combination; cache retained");
    return;
  }

  // ── SUCCESS: reset failure streak, mark live ──
  configFetchFailStreak = 0;
  lastConfigSyncMs = millis();

  // Mode from /config is a secondary source — /sync automation_mode is primary
  if (!localModeChangePending && doc.containsKey("mode")) {
    String cloudMode = doc["mode"] | "AUTO";
    bool shouldBeManual = (cloudMode == "MANUAL");
    if (shouldBeManual != localManualOverride) {
      bool wasManual = localManualOverride;
      localManualOverride = shouldBeManual;
      if (localManualOverride) {
        Serial.println("☁️ [CONFIG] Cloud mode=MANUAL → local MANUAL enforced");
      } else {
        Serial.println("☁️ [CONFIG] Cloud mode=AUTO → local AUTO restored");
        if (wasManual) {
          fanManualOverride = false; fanManualTime = 0;
          heaterManualOverride = false; heaterManualTime = 0;
          foggerManualOverride = false; foggerManualTime = 0;
          circulationFanManualOverride = false; circulationFanManualTime = 0;
          ceilingFanManualOverride = false; ceilingFanManualTime = 0;
          sprinklerManualOverride = false; sprinklerManualTime = 0;
          lightSchedule.manualOverride = false; lightManualOverrideTime = 0;
          fadeInProgress = false;
        }
      }
      persistModeState();   // sticky: survives power/WiFi/sensor loss
    }
  }
  // /config sends camelCase "farmType"; /sync sends "farm_type" — accept both
  if (doc.containsKey("farm_type")) applyCloudFarmType(doc["farm_type"].as<String>());
  else if (doc.containsKey("farmType")) applyCloudFarmType(doc["farmType"].as<String>());
  // Apply bird age BEFORE thresholds/hsi so loadBroilerRules() never clobbers cloud thresholds.
  if (doc.containsKey("bird_age_days")) updateAgeFromServer(doc["bird_age_days"]);
  else if (doc.containsKey("broiler_age_days") && isBroiler()) updateAgeFromServer(doc["broiler_age_days"]);

  // Nested camelCase blocks from /config
  if (doc.containsKey("thresholds")) {
    JsonObject th = doc["thresholds"];
    if (th.containsKey("tempMin")) rules.tempMin = th["tempMin"];
    if (th.containsKey("tempMax")) rules.tempMax = th["tempMax"];
    if (th.containsKey("tempFanHigh")) rules.tempFanHigh = th["tempFanHigh"];
    if (th.containsKey("humidityMin")) rules.humidityLow = th["humidityMin"];
    if (th.containsKey("humidityMax")) rules.humidityHigh = th["humidityMax"];
    if (th.containsKey("ammoniaMax")) rules.ammoniaFan = th["ammoniaMax"];
    if (th.containsKey("ammoniaAlarm")) rules.ammoniaAlarm = th["ammoniaAlarm"];
  }
  if (doc.containsKey("hsi")) {
    JsonObject h = doc["hsi"];
    if (h.containsKey("mild")) rules.hsiFanLow = h["mild"];
    if (h.containsKey("moderate")) rules.hsiFanHigh = h["moderate"];
    if (h.containsKey("severe")) rules.hsiEmergency = h["severe"];
    if (h.containsKey("emergency")) rules.hsiCritical = h["emergency"];
  }
  if (doc.containsKey("heater")) {
    JsonObject ht = doc["heater"];
    heaterSettings.enabled = ht["enabled"] | heaterSettings.enabled;
    heaterSettings.layerOnTemp = ht["onTemp"] | heaterSettings.layerOnTemp;
    heaterSettings.layerOffTemp = ht["offTemp"] | heaterSettings.layerOffTemp;
    heaterSettings.tolerance = ht["tolerance"] | heaterSettings.tolerance;
  }
  if (doc.containsKey("minVent")) {
    JsonObject mv = doc["minVent"];
    minVentSettings.enabled = mv["enabled"] | minVentSettings.enabled;
    minVentSettings.tempThreshold = mv["tempThreshold"] | minVentSettings.tempThreshold;
    minVentSettings.cycleSeconds = mv["cycleSeconds"] | minVentSettings.cycleSeconds;
    minVentSettings.intervalMinutes = mv["intervalMinutes"] | minVentSettings.intervalMinutes;
    minVentSettings.ceilingFanAlwaysOn = mv["ceilingFanAlwaysOn"] | minVentSettings.ceilingFanAlwaysOn;
  }
  if (doc.containsKey("fogger")) {
    JsonObject fg = doc["fogger"];
    foggerSettings.enabled = fg["enabled"] | foggerSettings.enabled;
    foggerSettings.startTemp = fg["startTemp"] | foggerSettings.startTemp;
    foggerSettings.startHumidityMax = fg["startHumidityMax"] | foggerSettings.startHumidityMax;
    foggerSettings.stopTemp = fg["stopTemp"] | foggerSettings.stopTemp;
    foggerSettings.stopHumidity = fg["stopHumidity"] | foggerSettings.stopHumidity;
    foggerSettings.onSeconds = fg["onSeconds"] | foggerSettings.onSeconds;
    foggerSettings.pauseSeconds = fg["pauseSeconds"] | foggerSettings.pauseSeconds;
  }
  if (doc.containsKey("lighting")) applyLightingObject(doc["lighting"]);
  if (doc.containsKey("currentHour")) {
    currentHour = ((int)doc["currentHour"] % 24 + 24) % 24;
    currentMinute = constrain((int)(doc["currentMinute"] | 0), 0, 59);
    syncedBaseMinuteOfDay = currentHour * 60 + currentMinute;
    lastTimeSync = millis(); timeValid = true;
  }

  // ═══ Per-device override release (AUTO mode only) ═══
  // The cloud reports which timed overrides are still active. When the operator
  // cancels one (or it expires) the board MUST drop its own 20-minute manual
  // lock, otherwise automation stays locked out while the app says AUTO.
  // Safety paths (hard floor, arbiter, ESM) are unaffected.
  if (doc.containsKey("overrides") && !localManualOverride) {
    JsonObject ov = doc["overrides"];
    if (ov.containsKey("fan") && ov["fan"] == false && fanManualOverride) {
      fanManualOverride = false; fanManualTime = 0;
      Serial.println("☁️ [OVERRIDE] Fan override released by cloud → AUTO");
    }
    if (ov.containsKey("heater") && ov["heater"] == false && heaterManualOverride) {
      heaterManualOverride = false; heaterManualTime = 0;
      Serial.println("☁️ [OVERRIDE] Heater override released by cloud → AUTO");
    }
    if (ov.containsKey("fogger") && ov["fogger"] == false && foggerManualOverride) {
      foggerManualOverride = false; foggerManualTime = 0;
      Serial.println("☁️ [OVERRIDE] Fogger override released by cloud → AUTO");
    }
    if (ov.containsKey("circulation_fan") && ov["circulation_fan"] == false && circulationFanManualOverride) {
      circulationFanManualOverride = false; circulationFanManualTime = 0;
      Serial.println("☁️ [OVERRIDE] Circulation fan override released by cloud → AUTO");
    }
    if (ov.containsKey("ceiling_fan") && ov["ceiling_fan"] == false && ceilingFanManualOverride) {
      ceilingFanManualOverride = false; ceilingFanManualTime = 0;
      Serial.println("☁️ [OVERRIDE] Ceiling fan override released by cloud → AUTO");
    }
    if (ov.containsKey("sprinkler") && ov["sprinkler"] == false && sprinklerManualOverride) {
      sprinklerManualOverride = false; sprinklerManualTime = 0;
      Serial.println("☁️ [OVERRIDE] Sprinkler override released by cloud → AUTO");
    }
    if (ov.containsKey("light") && ov["light"] == false && lightSchedule.manualOverride) {
      lightSchedule.manualOverride = false; lightManualOverrideTime = 0;
      fadeInProgress = false;
      Serial.println("☁️ [OVERRIDE] Light override released by cloud → schedule resumes");
    }
  }

  if (doc.containsKey("temperature_min")) rules.tempMin = doc["temperature_min"];
  if (doc.containsKey("temperature_max")) rules.tempMax = doc["temperature_max"];
  // ammonia_max is the fan threshold (same meaning as in /sync). The alarm
  // threshold only changes when the cloud sends an explicit ammoniaAlarm key.
  if (doc.containsKey("ammonia_max")) rules.ammoniaFan = doc["ammonia_max"];
  if (doc.containsKey("hsi_mild_threshold")) rules.hsiFanLow = doc["hsi_mild_threshold"];
  if (doc.containsKey("hsi_moderate_threshold")) rules.hsiFanHigh = doc["hsi_moderate_threshold"];
  if (doc.containsKey("hsi_severe_threshold")) rules.hsiEmergency = doc["hsi_severe_threshold"];
  if (doc.containsKey("hsi_emergency_threshold")) rules.hsiCritical = doc["hsi_emergency_threshold"];
  updateHysteresisThresholds();

  if (doc.containsKey("safety_engine_enabled")) {
    bool newVal = doc["safety_engine_enabled"] | true;
    if (newVal != safetyEngineEnabled || safetyCachedFromNvs) {
      safetyEngineEnabled = newVal;
      safetyEngine.setFullSafetyEnabled(newVal);
      if (!newVal) { emergencySurvivalMode = false; purgeActive = false; }
      safetyCachedFromNvs = false;
      saveCachedSafetyEngine(newVal);
      Serial.printf("🛡️ Safety Engine %s (live from cloud, cached to NVS). "
                    "Hard Floor (>%.0f°C) ALWAYS active.\n",
        safetyEngineEnabled ? "ENABLED" : "DISABLED — only Hard Floor active",
        HARD_FLOOR_TEMP_C);
    }
  }
  configSynced = true;
}

void checkCommands() {
  if (!wifiConnected || (emergencySurvivalMode && !localManualOverride)) return;
  HTTPClient &http = cloudHttp;
  String url = String(API_URL) + "/commands";
  if (!cloudHttpBegin(url, CLOUD_RESPONSE_TIMEOUT_MS)) return;
  http.addHeader("x-device-token", activeDeviceToken.c_str());
  esp_task_wdt_reset();
  attachSignature(http, "");
  int code = http.GET();
  esp_task_wdt_reset();
  if (code == 200) {
    String resp = http.getString();
    http.end();   // response fully read — the shared client is free for the ACKs below
    DynamicJsonDocument doc(4096);  // payload (e.g. set_wifi) needs extra room
    if (deserializeJson(doc, resp) == DeserializationError::Ok && doc.containsKey("commands")) {
      JsonArray cmds = doc["commands"];
      for (JsonObject cmd : cmds) {
        String type = cmd["command_type"] | "";
        bool value = cmd["command_value"] | false;
        String id = cmd["id"] | "";
        String cri = cmd["client_request_id"] | "";
        // Lease token proves this ACK belongs to the dispatch we just received.
        String lease = cmd["lease_token"] | "";

        // A refusal is terminal: if its failure ACK was lost and the cloud
        // re-delivers the command, repeat the refusal — never execute it later
        // just because conditions changed in the meantime.
        if (cri.length() > 0 && isCommandAlreadyApplied(String("!") + cri)) {
          Serial.printf("⏭️  [IDEMPOTENT] Repeat refusal for cmd %s\n", cri.c_str());
          sendCommandAck(id, lease, false, "safety_arbiter_rejected");
          continue;
        }

        // Phase 3: idempotency — if already applied, skip execution but still ACK
        if (cri.length() > 0 && isCommandAlreadyApplied(cri)) {
          Serial.printf("⏭️  [IDEMPOTENT] Skip already-applied cmd %s\n", cri.c_str());
          sendCommandAck(id, lease, true, "");
          continue;
        }

        // ═══ All manual commands set bypass flag ═══
        manualCommandPending = true;
        // v8.9.2: a relay command counts as applied (per-device override flag
        // + ACK success) only AFTER forceApplyManualRelay() accepted it. If the
        // AUTO-mode safety arbiter refuses it, no override is set and the cloud
        // receives success=false with the reason.
        bool cmdApplied = true;

        if (type == "exhaust_fan" || type == "fan") {
          cmdApplied = forceApplyManualRelay("fan", value);
          if (cmdApplied) {
            fanManualOverride = true; fanManualTime = millis();
            Serial.println(value ? "🌀 Fan relay ON (manual immediate)" : "⏹️ Fan relay OFF (manual immediate)");
          }
        } else if (type == "heater") {
          cmdApplied = forceApplyManualRelay("heater", value);
          if (cmdApplied) {
            heaterManualOverride = true; heaterManualTime = millis();
            Serial.println(value ? "🔥 Heater relay ON (manual immediate)" : "❄️ Heater relay OFF (manual immediate)");
          }
        } else if (type == "light") {
          cmdApplied = forceApplyManualRelay("light", value);
          if (cmdApplied) {
            lightSchedule.manualOverride = true;
            lightManualOverrideTime = millis();
            fadeInProgress = false;
            Serial.println(lightOn ? "💡 Light relay ON (manual immediate)" : "🌑 Light relay OFF (manual immediate)");
          }
        } else if (type == "alarm") {
          cmdApplied = forceApplyManualRelay("alarm", value);
          if (cmdApplied) {
            Serial.println(value ? "🚨 Alarm relay ON (manual immediate)" : "🔕 Alarm relay OFF (manual immediate)");
          }
        } else if (type == "fogger") {
          cmdApplied = forceApplyManualRelay("fogger", value);
          if (cmdApplied) {
            foggerManualOverride = true; foggerManualTime = millis();
            Serial.println(value ? "💧 Fogger relay ON (manual immediate)" : "⏹️ Fogger relay OFF (manual immediate)");
          }
        } else if (type == "circulation_fan") {
          cmdApplied = forceApplyManualRelay("circulation_fan", value);
          if (cmdApplied) {
            circulationFanManualOverride = true; circulationFanManualTime = millis();
            Serial.println(value ? "🔄 Circulation Fan relay ON (manual immediate)" : "⏹️ Circulation Fan relay OFF (manual immediate)");
          }
        } else if (type == "ceiling_fan") {
          cmdApplied = forceApplyManualRelay("ceiling_fan", value);
          if (cmdApplied) {
            ceilingFanManualOverride = true; ceilingFanManualTime = millis();
            Serial.println(value ? "🌬️ Ceiling Fan relay ON (manual immediate)" : "⏹️ Ceiling Fan relay OFF (manual immediate)");
          }
        } else if (type == "sprinkler") {
          cmdApplied = forceApplyManualRelay("sprinkler", value);
          if (cmdApplied) {
            sprinklerManualOverride = true; sprinklerManualTime = millis();
            Serial.println(value ? "🚿 Sprinkler relay ON (manual immediate)" : "⏹️ Sprinkler relay OFF (manual immediate)");
          }
        } else if (type == "restart" || type == "reboot") {
          // Admin remote restart — ACK first, then reboot after a short delay
          // so the ACK HTTP call below has time to complete.
          manualCommandPending = false;
          Serial.println("🔄 REMOTE RESTART command received — will reboot in ~2s");
          if (id.length() > 0) {
            sendCommandAck(id, lease, true, "");
            if (cri.length() > 0) recordAppliedCommand(cri);
          }
          cloudHttpClose();
          // Non-blocking wait so watchdog stays happy
          { unsigned long w = millis(); while (millis() - w < 1500) { esp_task_wdt_reset(); yield(); } }
          ESP.restart();
          return; // unreachable but keeps compiler happy
        } else if (type == "stop_automation" || type == "manual_override") {
          // Full manual mode stops comfort automation only. The hard floor,
          // arbiter and emergency survival paths remain active.
          localManualOverride = value;
          localModeChangePending = false;
          manualCommandPending = false;
          if (value) {
            floorOwned = false;
            Serial.println("✅ MANUAL OVERRIDE ACTIVATED (full manual control enabled)");
          } else {
            if (sirenForced) {
              requestAlarm(snapAlarm);
              sirenForced = false;
            }
            fanManualOverride = false; fanManualTime = 0;
            heaterManualOverride = false; heaterManualTime = 0;
            foggerManualOverride = false; foggerManualTime = 0;
            circulationFanManualOverride = false; circulationFanManualTime = 0;
            ceilingFanManualOverride = false; ceilingFanManualTime = 0;
            sprinklerManualOverride = false; sprinklerManualTime = 0;
            lightSchedule.manualOverride = false; lightManualOverrideTime = 0;
            fadeInProgress = false;
            Serial.println("✅ MANUAL OVERRIDE DEACTIVATED → returning to AUTO mode");
          }
          persistModeState();   // sticky across reboot / outage
        } else if (type == "set_wifi") {
          // WiFi change pushed from the app while the board is still online.
          // ACK first — the reconnect below drops the current link. If the new
          // network does not come up, checkWifiTrial() reverts automatically.
          manualCommandPending = false;
          String newSsid = cmd["payload"]["ssid"] | "";
          String newPass = cmd["payload"]["password"] | "";
          newSsid.trim();
          if (newSsid.length() == 0) {
            Serial.println("⚠️ set_wifi received without SSID — ignored");
            if (id.length() > 0) {
              sendCommandAck(id, lease, false, "missing_ssid");
            }
            continue;
          } else {
            if (id.length() > 0) {
              sendCommandAck(id, lease, true, "");
              if (cri.length() > 0) recordAppliedCommand(cri);
            }
            cloudHttpClose();   // the link is about to change
            applyNewWifiCredentials(newSsid, newPass, "cloud_command");
            continue;
          }
        } else if (type == "ota_check") {
          manualCommandPending = false;
          Serial.println("🔄 Remote ota_check command received");
          if (id.length() > 0) {
            sendCommandAck(id, lease, true, "");
            if (cri.length() > 0) recordAppliedCommand(cri);
          }
          checkOTAUpdate();
          continue;
        } else {
          manualCommandPending = false; // Unknown command type
          Serial.printf("⚠️ Unknown command type '%s' → ACK success=false\n", type.c_str());
          if (id.length() > 0) {
            sendCommandAck(id, lease, false, "unknown_command");
          }
          continue;
        }
        if (!cmdApplied) {
          manualCommandPending = false;
          Serial.printf("🛑 Command %s rejected by safety arbiter → ACK success=false\n", type.c_str());
        }
        // Acknowledge
        if (id.length() > 0) {
          sendCommandAck(id, lease, cmdApplied, cmdApplied ? "" : "safety_arbiter_rejected");
          // Only applied commands may be replayed as successful.
          if (cmdApplied) recordAppliedCommand(cri);
          // Refusals are stored under a "!" marker and replayed as failures.
          else if (cri.length() > 0) recordAppliedCommand(String("!") + cri);
        }
      }
    }
  }
  http.end();
}

// ╔═══════════════════════════════════════════════════════════════════════╗
// ║  SECTION 15: FARM PROFILE / EEPROM / NVS / OTA                       ║
// ╚═══════════════════════════════════════════════════════════════════════╝

void loadFarmProfile() {
  uint32_t magic = 0;
  EEPROM.get(EEPROM_MAGIC_ADDR, magic);
  if (magic == FARM_CONFIG_MAGIC) {
    EEPROM.get(EEPROM_CONFIG_ADDR, farmConfig);
    if (farmConfig.farmType < 0 || farmConfig.farmType > 1) farmConfig.farmType = FARM_PROFILE_LAYER;
    if (farmConfig.chickAgeDays < 1 || farmConfig.chickAgeDays > 999) farmConfig.chickAgeDays = 1;
    if (farmConfig.tempOffset < -10 || farmConfig.tempOffset > 10) farmConfig.tempOffset = 0;
    if (farmConfig.nh3Offset < -20 || farmConfig.nh3Offset > 20) farmConfig.nh3Offset = 0;
    configLoaded = true;
  } else {
    farmConfig = { FARM_PROFILE_LAYER, 1, 0.0f, 0.0f };
    configLoaded = false;
  }
  printFarmProfile();
}

void saveFarmProfile() {
  EEPROM.put(EEPROM_CONFIG_ADDR, farmConfig);
  uint32_t magic = FARM_CONFIG_MAGIC;
  EEPROM.put(EEPROM_MAGIC_ADDR, magic);
  EEPROM.commit();
  configLoaded = true;
}

void updateAge(int newAge) {
  if (newAge < 1 || newAge > 999 || newAge == farmConfig.chickAgeDays) return;
  // Validate age change through safety engine
  if (!safetyEngine.validateAgeChange(newAge, farmConfig.chickAgeDays)) {
    Serial.printf("⚠️ AGE REJECTED: %d → %d (safety validation failed)\n", farmConfig.chickAgeDays, newAge);
    return;
  }
  farmConfig.chickAgeDays = newAge;
  saveFarmProfile();
  if (isBroiler()) loadBroilerRules();
}

void updateAgeFromServer(int newAge) {
  // Layer farms also need cloud age (weeks*7) for the display and lighting logic.
  if (newAge <= 0) return;

  // Unchanged age: update RAM sync state only — never erase/write EEPROM flash or reset 24h jump gate.
  if (newAge == farmConfig.chickAgeDays) {
    ageFromServer = true; ageSource = "SERVER";
    lastAgeSyncMillis = millis(); lastAgeIncreaseMillis = millis();
    return;
  }

  // Bird age validation: reject if outside range or jump too large in 24h
  if (!safetyEngine.validateAgeChange(newAge, farmConfig.chickAgeDays)) {
    Serial.printf("⚠️ AGE REJECTED by safety engine: %d → %d\n", farmConfig.chickAgeDays, newAge);
    return; // Keep current age
  }

  farmConfig.chickAgeDays = newAge;
  if (isBroiler()) loadBroilerRules();
  ageFromServer = true; ageSource = "SERVER";
  lastAgeSyncMillis = millis(); lastAgeIncreaseMillis = millis();
  saveFarmProfile();
}


void checkOfflineAgeIncrement() {
  if (!isBroiler()) return;
  if (millis() - lastAgeIncreaseMillis >= AGE_TICK_INTERVAL) {
    int newAge = farmConfig.chickAgeDays + 1;
    // ═══════════════════════════════════════════════════════════
    // Offline age increment MUST go through safety validation.
    // Previously bypassed validateAgeChange() — LETHAL BUG.
    // Wrong age → wrong temp curve → birds freeze or overheat.
    // ═══════════════════════════════════════════════════════════
    if (safetyEngine.validateAgeChange(newAge, farmConfig.chickAgeDays)) {
      farmConfig.chickAgeDays = newAge;
      lastAgeIncreaseMillis = millis();
      ageSource = "LOCAL";
      saveFarmProfile();
      loadBroilerRules();
      saveAgeTickTime();
    } else {
      Serial.printf("⚠️ OFFLINE AGE INCREMENT REJECTED: %d → %d\n", farmConfig.chickAgeDays, newAge);
      lastAgeIncreaseMillis = millis(); // Prevent retry spam
    }
  }
}

void loadAgeTickTime() {
  preferences.begin("age_track", true);
  lastAgeIncreaseMillis = millis(); // Reset relative to boot
  preferences.end();
}

void saveAgeTickTime() {
  preferences.begin("age_track", false);
  preferences.putULong("last_tick", millis());
  preferences.end();
}

bool isNVSProvisioned() {
  preferences.begin(NVS_NAMESPACE, true);
  uint32_t m = preferences.getUInt("magic", 0);
  preferences.end();
  return m == NVS_PROVISIONED_MAGIC;
}

void loadCredentialsFromNVS() {
  preferences.begin(NVS_NAMESPACE, true);
  activeDeviceToken = preferences.getString("device_token", "");
  activeDeviceSecret = preferences.getString("device_secret", "");
  activeSecretVersion = preferences.getInt("secret_ver", 0);
  if (activeDeviceSecret.length() >= 32 && activeSecretVersion < 1) activeSecretVersion = 1;
  activeWifiSSID = preferences.getString("wifi_ssid", "");
  activeWifiPassword = preferences.getString("wifi_pass", "");
  backupWifiSSID = preferences.getString("wifi_ssid2", "");
  backupWifiPassword = preferences.getString("wifi_pass2", "");
  wifiUserProvisioned = preferences.getBool("wifi_user", false);
  activeShedId = preferences.getString("shed_id", "");
  activeShedName = preferences.getString("shed_name", "");
  activeFarmId = preferences.getString("farm_id", "");
  nvsProvisioned = true;
  preferences.end();
}

void saveCredentialsToNVS() {
  preferences.begin(NVS_NAMESPACE, false);
  preferences.putString("device_token", activeDeviceToken);
  preferences.putString("device_secret", activeDeviceSecret);
  preferences.putInt("secret_ver", activeSecretVersion);
  preferences.putString("wifi_ssid", activeWifiSSID);
  preferences.putString("wifi_pass", activeWifiPassword);
  preferences.putString("wifi_ssid2", backupWifiSSID);
  preferences.putString("wifi_pass2", backupWifiPassword);
  preferences.putBool("wifi_user", wifiUserProvisioned);
  preferences.putString("shed_id", activeShedId);
  preferences.putString("shed_name", activeShedName);
  preferences.putString("farm_id", activeFarmId);
  preferences.putUInt("magic", NVS_PROVISIONED_MAGIC);
  preferences.end();
  nvsProvisioned = true;
}

/**
 * Persist WiFi credentials only (token/secret/farm/shed untouched).
 * `userSet=true` marks them as user-provisioned so a later re-flash of the
 * same firmware does not overwrite them with the compiled-in defaults.
 */
void saveWifiCredentialsToNVS(const String& ssid, const String& pass, bool userSet) {
  preferences.begin(NVS_NAMESPACE, false);
  preferences.putString("wifi_ssid", ssid);
  preferences.putString("wifi_pass", pass);
  preferences.putString("wifi_ssid2", backupWifiSSID);
  preferences.putString("wifi_pass2", backupWifiPassword);
  preferences.putBool("wifi_user", userSet);
  preferences.putUInt("magic", NVS_PROVISIONED_MAGIC);
  preferences.end();
}

void provisionFromHardcoded() {
  // WiFi saved by the user (setup hotspot or app) is loaded first so it always
  // wins over the compiled-in SSID/password. Device identity (token/secret/
  // farm/shed) still comes from the flashed firmware.
  String savedSsid = "", savedPass = "";
  bool userWifi = false;
  preferences.begin(NVS_NAMESPACE, true);
  userWifi = preferences.getBool("wifi_user", false);
  savedSsid = preferences.getString("wifi_ssid", "");
  savedPass = preferences.getString("wifi_pass", "");
  backupWifiSSID = preferences.getString("wifi_ssid2", "");
  backupWifiPassword = preferences.getString("wifi_pass2", "");
  preferences.end();

  activeDeviceToken = String(DEVICE_TOKEN);
  activeDeviceSecret = String(DEVICE_SECRET);
  activeSecretVersion = (activeDeviceSecret.length() >= 32 && SECRET_VERSION < 1) ? 1 : SECRET_VERSION;
  if (userWifi && savedSsid.length() > 0 && savedSsid != "YOUR_WIFI_SSID") {
    wifiUserProvisioned = true;
    activeWifiSSID = savedSsid;
    activeWifiPassword = savedPass;
    Serial.printf("📶 WiFi from saved settings (no re-flash needed): [%s]\n", activeWifiSSID.c_str());
  } else {
    wifiUserProvisioned = false;
    activeWifiSSID = String(WIFI_SSID);
    activeWifiPassword = String(WIFI_PASSWORD);
  }
  activeShedId = String(SHED_ID);
  activeShedName = String(SHED_NAME);
  activeFarmId = String(FARM_ID);
  saveCredentialsToNVS();
}

// ╔═══════════════════════════════════════════════════════════════════════╗
// ║  WIFI SELF-SERVICE: setup hotspot + cloud "set_wifi" + safe revert     ║
// ║  Safety: this code touches WiFi fields only. Relay authority, the      ║
// ║  arbiter and all 8 hardcoded invariants are untouched.                 ║
// ╚═══════════════════════════════════════════════════════════════════════╝

/** Switch to new credentials, keeping the current ones as automatic fallback. */
void applyNewWifiCredentials(const String& ssid, const String& pass, const char* source) {
  if (ssid.length() == 0) return;
  if (ssid == activeWifiSSID && pass == activeWifiPassword) {
    Serial.printf("📶 WiFi change ignored (identical to active SSID) [%s]\n", source);
    return;
  }
  if (activeWifiSSID.length() > 0 && activeWifiSSID != "YOUR_WIFI_SSID") {
    backupWifiSSID = activeWifiSSID;
    backupWifiPassword = activeWifiPassword;
  }
  activeWifiSSID = ssid;
  activeWifiPassword = pass;
  wifiUserProvisioned = true;
  saveWifiCredentialsToNVS(activeWifiSSID, activeWifiPassword, true);
  wifiTrialPending = true;
  wifiTrialStartMs = millis();
  wifiFailStreak = 0;
  wifiBackoffMs = WIFI_BACKOFF_MIN_MS;
  Serial.printf("📶 New WiFi accepted from %s → SSID=[%s] (backup=[%s])\n",
                source, activeWifiSSID.c_str(), backupWifiSSID.c_str());
  connectWiFi();
}

/** If the new network does not come up in time, silently return to the old one. */
void checkWifiTrial() {
  if (!wifiTrialPending) return;
  if (wifiConnected) {
    wifiTrialPending = false;
    Serial.printf("✅ New WiFi confirmed working: [%s]\n", activeWifiSSID.c_str());
    if (wifiPortalActive) stopWifiPortal("new_wifi_confirmed");
    return;
  }
  if (millis() - wifiTrialStartMs < WIFI_TRIAL_TIMEOUT_MS) return;

  wifiTrialPending = false;
  if (backupWifiSSID.length() == 0) {
    Serial.println("⚠️ New WiFi failed and no backup network stored → opening setup hotspot");
    startWifiPortal("new_wifi_failed_no_backup");
    return;
  }
  String failedSsid = activeWifiSSID;
  activeWifiSSID = backupWifiSSID;
  activeWifiPassword = backupWifiPassword;
  backupWifiSSID = ""; backupWifiPassword = "";
  saveWifiCredentialsToNVS(activeWifiSSID, activeWifiPassword, wifiUserProvisioned);
  Serial.printf("↩️ WiFi [%s] did not connect in %lus → reverted to [%s]\n",
                failedSsid.c_str(), WIFI_TRIAL_TIMEOUT_MS / 1000UL, activeWifiSSID.c_str());
  connectWiFi();
}

static String wifiPortalApSsid() {
  uint8_t mac[6];
  WiFi.macAddress(mac);
  char buf[32];
  snprintf(buf, sizeof(buf), "FarmEye-Setup-%02X%02X", mac[4], mac[5]);
  return String(buf);
}

// Escape text that came from outside (nearby network names, form input)
// before it is placed into the setup page.
static String htmlEscape(const String& in) {
  String out;
  out.reserve(in.length() + 16);
  for (size_t i = 0; i < in.length(); i++) {
    char c = in[i];
    if (c == '&') out += F("&amp;");
    else if (c == '<') out += F("&lt;");
    else if (c == '>') out += F("&gt;");
    else if (c == '"') out += F("&quot;");
    else if (c == '\'') out += F("&#39;");
    else out += c;
  }
  return out;
}

// `message` is firmware-authored markup; callers must htmlEscape() any
// user/network supplied value they put inside it.
static String wifiPortalPage(const String& message) {
  String html = F("<!DOCTYPE html><html lang='bn'><head><meta charset='utf-8'>"
                  "<meta name='viewport' content='width=device-width,initial-scale=1'>"
                  "<title>FarmEye WiFi</title><style>"
                  "body{font-family:system-ui,sans-serif;background:#0f1a14;color:#e8f5ec;margin:0;padding:18px}"
                  "h1{font-size:18px;color:#7fe0a5}label{display:block;margin:12px 0 4px;font-size:14px}"
                  "input,select{width:100%;padding:10px;border-radius:8px;border:1px solid #2d5c43;"
                  "background:#14261c;color:#e8f5ec;font-size:15px}"
                  "button{margin-top:16px;width:100%;padding:12px;border:0;border-radius:8px;"
                  "background:#1F7A3E;color:#fff;font-size:16px}"
                  ".m{margin:10px 0;padding:10px;border-radius:8px;background:#1d3a29;font-size:14px}"
                  ".s{font-size:12px;color:#9ec2ac;margin-top:14px}"
                  "</style></head><body><h1>FarmEye — ওয়াইফাই সেটআপ</h1>");
  if (message.length() > 0) html += "<div class='m'>" + message + "</div>";
  html += F("<form method='POST' action='/save'><label>ওয়াইফাই নাম (SSID)</label>"
            "<input list='nets' name='ssid' required maxlength='32'><datalist id='nets'>");
  // Async scan results only — a blocking scan here could starve the watchdog.
  int n = WiFi.scanComplete();
  if (n < 0) { WiFi.scanNetworks(true); n = 0; }
  for (int i = 0; i < n && i < 15; i++) {
    html += "<option value='" + htmlEscape(WiFi.SSID(i)) + "'>";
  }
  html += F("</datalist><label>পাসওয়ার্ড</label>"
            "<input name='pass' type='text' maxlength='63' placeholder='খোলা নেটওয়ার্ক হলে ফাঁকা রাখুন'>"
            "<button type='submit'>সেভ করুন ও সংযুক্ত হন</button></form>"
            "<p class='s'>সেভ করলে কন্ট্রোলার রিস্টার্ট হয়ে নতুন ওয়াইফাইতে যুক্ত হবে। "
            "ভুল পাসওয়ার্ড দিলে আগের ওয়াইফাইতে নিজেই ফিরে যাবে। "
            "এই সময়েও ফ্যান/হিটার ও সব নিরাপত্তা নিয়ম চালু থাকে।</p></body></html>");
  return html;
}

void startWifiPortal(const char* reason) {
  if (wifiPortalActive) return;
  wifiPortalActive = true;
  wifiPortalUserRequested = (strcmp(reason, "double_reset") == 0);
  wifiPortalStartMs = millis();
  WiFi.mode(WIFI_AP_STA);
  String ap = wifiPortalApSsid();
  WiFi.softAP(ap.c_str(), WIFI_PORTAL_AP_PASSWORD);
  WiFi.scanNetworks(true);   // async scan so the portal can list nearby networks
  if (wifiPortalServer == nullptr) {
    wifiPortalServer = new WebServer(80);
    wifiPortalServer->on("/", HTTP_GET, []() {
      wifiPortalServer->send(200, "text/html; charset=utf-8", wifiPortalPage(""));
    });
    wifiPortalServer->on("/save", HTTP_POST, []() {
      String ssid = wifiPortalServer->arg("ssid");
      String pass = wifiPortalServer->arg("pass");
      ssid.trim();
      if (ssid.length() == 0) {
        wifiPortalServer->send(200, "text/html; charset=utf-8",
          wifiPortalPage("ওয়াইফাই নাম দিতে হবে।"));
        return;
      }
      wifiPortalServer->send(200, "text/html; charset=utf-8",
        wifiPortalPage("সেভ হয়েছে — কন্ট্রোলার এখন <b>" + htmlEscape(ssid) + "</b> এ যুক্ত হচ্ছে।"));
      applyNewWifiCredentials(ssid, pass, "setup_portal");
    });
    wifiPortalServer->onNotFound([]() {
      wifiPortalServer->send(200, "text/html; charset=utf-8", wifiPortalPage(""));
    });
  }
  wifiPortalServer->begin();
  Serial.printf("🛠️ WiFi setup hotspot OPEN: SSID=[%s] pass=[%s] → http://192.168.4.1 (reason=%s)\n",
                ap.c_str(), WIFI_PORTAL_AP_PASSWORD, reason);
}

void stopWifiPortal(const char* reason) {
  if (!wifiPortalActive) return;
  if (wifiPortalServer != nullptr) wifiPortalServer->stop();
  WiFi.softAPdisconnect(true);
  WiFi.mode(WIFI_STA);
  wifiPortalActive = false;
  wifiPortalUserRequested = false;
  Serial.printf("🛠️ WiFi setup hotspot closed (%s)\n", reason);
}

void wifiPortalTick() {
  if (!wifiPortalActive) return;
  wifiPortalServer->handleClient();
  // A hotspot the operator opened on purpose (double reset) stays open until
  // new WiFi is saved or the 15-minute timeout — the old WiFi still being
  // connected is exactly why they opened it.
  if (!wifiPortalUserRequested && wifiConnected && (millis() - wifiPortalStartMs > 30000UL)) {
    stopWifiPortal("wifi_connected");
    return;
  }
  if (millis() - wifiPortalStartMs > WIFI_PORTAL_TIMEOUT_MS) {
    stopWifiPortal("timeout");
  }
}

/**
 * Double-press of the RESET button (two boots within ~8s) opens the setup
 * hotspot on demand — useful when the old WiFi still exists but is wrong.
 */
void checkDoubleResetPortalRequest() {
  preferences.begin("wifi_portal", false);
  bool armed = preferences.getBool("armed", false);
  preferences.putBool("armed", true);
  preferences.end();
  if (armed) {
    Serial.println("🔁 Double reset detected → WiFi setup hotspot will open");
    startWifiPortal("double_reset");
  }
}

void clearDoubleResetFlag() {
  preferences.begin("wifi_portal", false);
  if (preferences.getBool("armed", false)) preferences.putBool("armed", false);
  preferences.end();
}


// ╔═══════════════════════════════════════════════════════════════════════╗
// ║  OTA: INDUSTRIAL SAFE UPDATE SYSTEM                                    ║
// ║  Rules:                                                                ║
// ║    1. Never update if version is same or older (semver compare)        ║
// ║    2. Verify CRC32 checksum of written partition BEFORE boot           ║
// ║    3. Use dual-partition rollback (esp_ota)                            ║
// ║    4. If new firmware fails boot validation → auto-revert              ║
// ║    5. Controller ALWAYS has working firmware                           ║
// ╚═══════════════════════════════════════════════════════════════════════╝

bool compareVersions(String current, String target) {
  int cM=0,cN=0,cP=0, tM=0,tN=0,tP=0;
  sscanf(current.c_str(), "%d.%d.%d", &cM,&cN,&cP);
  sscanf(target.c_str(), "%d.%d.%d", &tM,&tN,&tP);
  if (tM!=cM) return tM>cM;
  if (tN!=cN) return tN>cN;
  if (tP!=cP) return tP>cP;
  // Same X.Y.Z: a prerelease current (e.g. 8.9.3-manual-absolute) is older than final 8.9.3.
  int cDash = current.indexOf('-');
  int tDash = target.indexOf('-');
  if (cDash >= 0 && tDash < 0) return true;
  if (cDash >= 0 && tDash >= 0) return target.substring(tDash + 1) > current.substring(cDash + 1);
  return false;
}

uint32_t calculateCRC32(uint8_t* data, size_t len) {
  uint32_t crc = 0xFFFFFFFF;
  for (size_t i=0;i<len;i++) { crc ^= data[i]; for(int j=0;j<8;j++) crc = (crc>>1)^(0xEDB88320&-(crc&1)); }
  return ~crc;
}

// Calculate CRC32 of data already written to a partition (streaming read)
uint32_t calculateStreamCRC32(const esp_partition_t* partition, size_t size) {
  uint32_t crc = 0xFFFFFFFF;
  uint8_t buf[256];
  size_t offset = 0;
  while (offset < size) {
    size_t toRead = min((size_t)256, size - offset);
    if (esp_partition_read(partition, offset, buf, toRead) != ESP_OK) {
      Serial.println("❌ OTA: Partition read failed during CRC verify");
      return 0;
    }
    for (size_t i = 0; i < toRead; i++) {
      crc ^= buf[i];
      for (int j = 0; j < 8; j++) crc = (crc >> 1) ^ (0xEDB88320 & -(crc & 1));
    }
    offset += toRead;
    esp_task_wdt_reset();
  }
  return ~crc;
}

static bool trustedOtaKeyProvisioned() {
  for (size_t i = 0; i < sizeof(OTA_TRUSTED_PUBLIC_KEY); i++) {
    if (OTA_TRUSTED_PUBLIC_KEY[i] != 0) return true;
  }
  return false;
}

static size_t decodeBase64(const String& input, uint8_t* output, size_t outputSize) {
  size_t decoded = 0;
  if (mbedtls_base64_decode(output, outputSize, &decoded,
      (const unsigned char*)input.c_str(), input.length()) != 0) return 0;
  return decoded;
}

static bool verifyOtaSignature(const uint8_t* digest, const String& signatureB64) {
  if (!trustedOtaKeyProvisioned() || signatureB64.length() == 0) return false;
  uint8_t signature[64];
  if (decodeBase64(signatureB64, signature, sizeof(signature)) != sizeof(signature)) return false;
  // The signing contract signs the 32 raw SHA-256 digest bytes (not the
  // firmware, hex text, or a JSON envelope).  Keep this exact contract in
  // firmware so a valid signature can never be accidentally verified over a
  // different representation.
#if FARMEYE_HAS_ED25519
  return Ed25519::verify(signature, OTA_TRUSTED_PUBLIC_KEY, digest, 32);
#else
  // "Crypto" লাইব্রেরি ইনস্টল নেই — স্বাক্ষর যাচাই সম্ভব নয়, তাই OTA
  // প্রত্যাখ্যাত (fail-closed)। চলমান ফার্মওয়্যার নিরাপদে চলতে থাকবে।
  Serial.println("⚠️ OTA: Ed25519 library missing — signature check unavailable, OTA rejected");
  return false;
#endif
}

static bool metadataUsesTrustedKey(const String& publicKeyB64) {
  if (publicKeyB64.length() == 0) return false;
  uint8_t metadataKey[32];
  return decodeBase64(publicKeyB64, metadataKey, sizeof(metadataKey)) == sizeof(metadataKey) &&
         memcmp(metadataKey, OTA_TRUSTED_PUBLIC_KEY, sizeof(metadataKey)) == 0;
}

void loadOtaTerminalState() {
  Preferences otaPrefs;
  otaPrefs.begin(NVS_OTA_NAMESPACE, true);
  String phase = otaPrefs.getString("phase", "");
  otaTerminalAssignmentId = otaPrefs.getString("assignment_id", "");
  otaTerminalFirmwareId = otaPrefs.getString("firmware_id", "");
  otaTerminalTargetVersion = otaPrefs.getString("target_version", "");
  otaPrefs.end();

  if (otaTerminalAssignmentId.length() != 36 ||
      otaTerminalFirmwareId.length() == 0 || otaTerminalTargetVersion.length() == 0) {
    otaTerminalAssignmentId = "";
    otaTerminalFirmwareId = "";
    otaTerminalTargetVersion = "";
    return;
  }

  const esp_partition_t* running = esp_ota_get_running_partition();
  esp_ota_img_states_t imageState;
  bool provisional = esp_ota_get_state_partition(running, &imageState) == ESP_OK &&
                     imageState == ESP_OTA_IMG_PENDING_VERIFY;
  if (phase == "validated") {
    // The healthy gate completed before a previous report attempt failed or
    // the device restarted. Retry the success report; do not clear NVS yet.
    otaTerminalReportSuccess = true;
    otaTerminalReportPending = true;
    otaTerminalError = "";
  } else if (phase == "pending" &&
             otaTerminalTargetVersion == String(FIRMWARE_VERSION) && !provisional) {
    // The image was marked valid but the phase update itself was interrupted.
    otaTerminalReportSuccess = true;
    otaTerminalReportPending = true;
    otaTerminalError = "";
  } else if (phase == "pending" &&
             otaTerminalTargetVersion != String(FIRMWARE_VERSION)) {
    // Running the previous image after a pending assignment is the
    // detectable rollback path. Leave the exact identity intact for retry.
    otaTerminalReportSuccess = false;
    otaTerminalReportPending = true;
    otaTerminalError = "ota_image_rolled_back_or_boot_failed";
    otaStatus = "rollback";
  }
}

bool persistOtaAssignment() {
  if (otaPendingAssignmentId.length() != 36 ||
      otaPendingFirmwareId.length() == 0 || otaAvailableVersion.length() == 0) return false;
  Preferences otaPrefs;
  if (!otaPrefs.begin(NVS_OTA_NAMESPACE, false)) return false;
  size_t assignmentWritten = otaPrefs.putString("assignment_id", otaPendingAssignmentId);
  size_t idWritten = otaPrefs.putString("firmware_id", otaPendingFirmwareId);
  size_t versionWritten = otaPrefs.putString("target_version", otaAvailableVersion);
  size_t phaseWritten = otaPrefs.putString("phase", "pending");
  otaPrefs.end();
  return assignmentWritten > 0 && idWritten > 0 && versionWritten > 0 && phaseWritten > 0;
}

bool persistOtaValidated() {
  if (otaTerminalAssignmentId.length() != 36 ||
      otaTerminalFirmwareId.length() == 0 || otaTerminalTargetVersion.length() == 0) return false;
  Preferences otaPrefs;
  if (!otaPrefs.begin(NVS_OTA_NAMESPACE, false)) return false;
  size_t phaseWritten = otaPrefs.putString("phase", "validated");
  otaPrefs.end();
  return phaseWritten > 0;
}

bool persistOtaCancelled() {
  Preferences otaPrefs;
  if (!otaPrefs.begin(NVS_OTA_NAMESPACE, false)) return false;
  size_t phaseWritten = otaPrefs.putString("phase", "cancelled");
  otaPrefs.end();
  return phaseWritten > 0;
}

static void clearOtaTerminalState() {
  Preferences otaPrefs;
  if (!otaPrefs.begin(NVS_OTA_NAMESPACE, false)) return;
  bool cleared = otaPrefs.clear();
  otaPrefs.end();
  if (cleared) {
    otaTerminalFirmwareId = "";
    otaTerminalAssignmentId = "";
    otaTerminalTargetVersion = "";
    otaTerminalError = "";
    otaTerminalReportPending = false;
    otaTerminalReportSuccess = false;
  }
}

void flushOtaTerminalReport() {
  if (!otaTerminalReportPending || !wifiConnected ||
      otaTerminalAssignmentId.length() != 36 || otaTerminalFirmwareId.length() == 0) return;
  unsigned long now = millis();
  if (lastOtaTerminalReportAttempt != 0 &&
      !intervalPassed(now, lastOtaTerminalReportAttempt, 30000UL)) return;
  lastOtaTerminalReportAttempt = now;

  HTTPClient &http = cloudHttp;
  String url = "https://hbwfuvqrfgtefozajyfu.supabase.co/functions/v1/ota-firmware-v8?action=boot-report";
  cloudHttpBegin(url, CLOUD_RESPONSE_TIMEOUT_MS);
  http.addHeader("Content-Type", "application/json");
  http.addHeader("x-device-token", activeDeviceToken.c_str());

  StaticJsonDocument<512> report;
  report["assignment_id"] = otaTerminalAssignmentId;
  report["firmware_id"] = otaTerminalFirmwareId;
  report["boot_success"] = otaTerminalReportSuccess;
  report["version"] = FIRMWARE_VERSION;
  report["from_version"] = otaTerminalTargetVersion;
  report["signature_validated"] = otaTerminalReportSuccess;
  if (!otaTerminalReportSuccess) report["error_message"] = otaTerminalError;
  String payload;
  serializeJson(report, payload);
  esp_task_wdt_reset();
  attachSignature(http, payload);
  int code = http.POST(payload);
  esp_task_wdt_reset();
  String response = http.getString();
  http.end();

  StaticJsonDocument<256> acknowledgement;
  bool acknowledged = code >= 200 && code < 300 &&
    deserializeJson(acknowledgement, response) == DeserializationError::Ok &&
    acknowledgement["success"] == true;
  if (acknowledged) {
    bool reportedSuccess = otaTerminalReportSuccess;
    clearOtaTerminalState();
    otaStatus = reportedSuccess ? "validated_reported" : "rollback_reported";
    Serial.printf("✅ OTA terminal report acknowledged (%s)\n",
      reportedSuccess ? "boot_success" : "rollback");
  } else {
    Serial.printf("⚠️ OTA terminal report pending (HTTP %d); retaining NVS identity\n", code);
  }
}

void validateBootPartition() {
  const esp_partition_t* running = esp_ota_get_running_partition();
  esp_ota_img_states_t state;
  if (esp_ota_get_state_partition(running, &state) == ESP_OK) {
    if (state == ESP_OTA_IMG_PENDING_VERIFY) {
      Serial.println("🔍 OTA: New firmware pending verification...");
      
      // Multi-point validation:
      // 1. Credentials loaded (NVS intact)
      // 2. Sufficient free heap (no memory corruption)
      // 3. Sensors respond (hardware compatibility)
      bool credOk = (activeDeviceToken.length() >= 10 && activeDeviceToken != "YOUR_DEVICE_TOKEN");
      bool heapOk = (ESP.getFreeHeap() >= 20000);
      bool sensorOk = !isnan(dht.readTemperature());
      
      Serial.printf("  Credentials: %s | Heap: %s (%lu) | Sensor: %s\n",
        credOk ? "OK" : "FAIL", heapOk ? "OK" : "LOW", ESP.getFreeHeap(),
        sensorOk ? "OK" : "FAIL");
      
      // Sensor startup can transiently return NaN; the normal sensor manager
      // has retries. Credentials/heap gate the boot, while the healthy-boot
      // window below evaluates sustained sensor and safety health.
      if (credOk && heapOk) {
        // Do not mark valid from setup: a booting image must survive a
        // healthy-boot window first so dual-partition rollback remains useful.
        otaBootPendingHealthy = true;
        otaBootValidationStart = millis();
        otaStatus = "pending_health";
        Serial.println("🟡 OTA image passed boot probes; awaiting healthy-boot mark-valid");
      } else {
        Serial.println("❌ Firmware validation FAILED — initiating rollback");
        otaStatus = "rollback";
        gsmQueueAlert("ota", "❌ OTA rollback: new firmware failed validation, reverting to previous.");
        unsigned long w = millis(); while(millis()-w < 2000) { esp_task_wdt_reset(); yield(); }
        esp_ota_mark_app_invalid_rollback_and_reboot();
        // Never reaches here — device reboots into previous partition
      }
    }
  }
}

void markHealthyBootIfReady() {
  if (!otaBootPendingHealthy) return;
  unsigned long bootElapsed = safeElapsed(millis(), otaBootValidationStart);
  if (bootElapsed < OTA_HEALTHY_BOOT_WINDOW_MS) return;
  bool localHealthy = currentState != STATE_EMERGENCY &&
                      currentState != STATE_SENSOR_FAIL &&
                      !sensorErrorMode &&
                      lastValidSensor != 0 &&
                      safeElapsed(millis(), lastValidSensor) < SVL_LAST_GOOD_EXPIRE_MS &&
                      !svlTemp.isOffline && !svlHumidity.isOffline &&
                      ESP.getFreeHeap() >= 20000;
  // v8.9.2: after a boot-time WiFi retry, failsafeMode needs 3 clean /sync
  // cycles (~90s) to clear — longer than the 60s window. A reachable cloud
  // (WiFi up + at least one successful sync) is proof enough of a healthy link.
  bool linkHealthy = !failsafeMode ||
                     (wifiConnected && cloudConnected && consecutiveSuccessfulSyncs >= 1);
  bool healthy = localHealthy && linkHealthy;
  if (!healthy) {
    // Normal recovery can take longer than the minimum window: keep waiting,
    // and roll back only if the image is still unhealthy at the hard deadline.
    if (bootElapsed < OTA_HEALTHY_BOOT_MAX_MS) return;
    Serial.println("❌ OTA healthy-boot gate failed — rolling back");
    otaStatus = "rollback";
    otaBootPendingHealthy = false;
    esp_ota_mark_app_invalid_rollback_and_reboot();
    return;
  }
  esp_ota_mark_app_valid_cancel_rollback();
  otaBootPendingHealthy = false;
  otaStatus = "validated";
  // Record that the sustained healthy gate completed before attempting the
  // network report. A restart after this point must still report success.
  if (persistOtaValidated()) {
    otaTerminalReportSuccess = true;
    otaTerminalReportPending = true;
  } else {
    Serial.println("⚠️ OTA: healthy gate passed but terminal state NVS write failed");
  }
  Serial.printf("✅ Firmware v%s healthy for %lus; rollback cancelled\n",
    FIRMWARE_VERSION, bootElapsed / 1000UL);
}

void checkOTAUpdate() {
  if (otaInProgress || otaBootPendingHealthy || otaTerminalReportPending || !wifiConnected) return;
  // Don't check during critical states
  if (currentState == STATE_EMERGENCY || currentState == STATE_SENSOR_FAIL || purgeActive || emergencySurvivalMode) return;
  // Don't check during any active manual override
  if (localManualOverride || fanManualOverride || heaterManualOverride || foggerManualOverride) return;
  
  // ═══════════════════════════════════════════════════════════════
  // OTA ENVIRONMENT STABILITY GATE:
  // OTA only allowed when environment has been stable for 10 minutes.
  // "Stable" = NORMAL state + temp within safe range + no sensor issues
  // This prevents OTA during thermal events (main loop freezes during download)
  // ═══════════════════════════════════════════════════════════════
  unsigned long now = millis();
  bool envStable = (currentState == STATE_NORMAL && 
                    temperature >= OTA_STABLE_TEMP_MIN && temperature <= OTA_STABLE_TEMP_MAX &&
                    !sensorErrorMode && !svlTemp.isOffline && !svlHumidity.isOffline &&
                    thermalModelPlausible);
  
  if (envStable) {
    if (!otaEnvironmentStable) {
      otaEnvironmentStable = true;
      otaStableStartTime = now;
      Serial.println("📋 OTA: Environment stable — starting 10-min stability window");
    }
    // Must be stable for full window before OTA allowed
    if (!intervalPassed(now, otaStableStartTime, OTA_STABILITY_WINDOW_MS)) {
      return; // Not stable long enough yet
    }
  } else {
    if (otaEnvironmentStable) {
      otaEnvironmentStable = false;
      Serial.printf("⚠️ OTA: Environment unstable (state=%s, T=%.1f°C) — stability window reset\n",
        stateNames[currentState], temperature);
    }
    return; // Environment not stable
  }
  
  HTTPClient &http = cloudHttp;
  String url = "https://hbwfuvqrfgtefozajyfu.supabase.co/functions/v1/ota-firmware-v8?action=check&current_version=" + String(FIRMWARE_VERSION);
  cloudHttpBegin(url, CLOUD_RESPONSE_TIMEOUT_MS);
  http.addHeader("x-device-token", activeDeviceToken.c_str());
  esp_task_wdt_reset();
  attachSignature(http, "");
  int code = http.GET();
  esp_task_wdt_reset();
  if (code == 200) {
    String resp = http.getString();
    http.end();   // free shared client before any OTA download or return
    DynamicJsonDocument doc(2048);
    if (deserializeJson(doc, resp) == DeserializationError::Ok) {
      if (doc["update_available"] | false) {
        String newVer = doc["version"] | "";
        
        // RULE 1: Never update to same or older version
        if (newVer == String(FIRMWARE_VERSION)) {
          Serial.printf("⚠️ OTA: Target v%s is same as current — skipping\n", newVer.c_str());
          return;
        }
        if (newVer.length() > 0 && compareVersions(FIRMWARE_VERSION, newVer)) {
          otaPendingUrl = doc["url"] | "";
          otaPendingSize = doc["size"] | 0;
          otaPendingChecksum = doc["checksum"] | "";
          otaPendingSha256 = doc["sha256"] | "";
          otaPendingSignature = doc["signature"] | "";
          otaPendingSigningKey = doc["signing_key"]["public_key"] | "";
          otaPendingAssignmentId = doc["assignment_id"] | "";
          otaPendingFirmwareId = doc["firmware_id"] | "";
          otaAvailableVersion = newVer;
          // V8 production OTA is never allowed to fall back to unsigned or
          // digest-less metadata. The trusted key is compiled into firmware;
          // server metadata is only accepted when it identifies that key.
          if (otaPendingSha256.length() != 64 ||
              otaPendingSize <= 0 ||
              otaPendingUrl.length() < 8 ||
              otaPendingUrl.substring(0, 8) != "https://" ||
              otaPendingSignature.length() == 0 ||
              otaPendingAssignmentId.length() != 36 ||
              otaPendingFirmwareId.length() == 0 ||
              !trustedOtaKeyProvisioned() ||
              !metadataUsesTrustedKey(otaPendingSigningKey)) {
            Serial.println("🛑 OTA: missing digest/signature or trusted key — refusing update");
            otaStatus = "signature_required";
            return;
          }
          Serial.printf("🔄 OTA: Update available v%s → v%s (size=%d)\n", FIRMWARE_VERSION, newVer.c_str(), otaPendingSize);
          
          if (otaPendingUrl.length() > 0 && otaPendingSize > 0) {
            performOTAUpdate();
          }
        } else {
          Serial.printf("⚠️ OTA: v%s is not newer than v%s — skipping\n", newVer.c_str(), FIRMWARE_VERSION);
        }
      }
    }
  } else {
    http.end();
  }
}

void performOTAUpdate() {
  cloudHttpClose();   // free the kept-alive TLS session's heap for the download
  Serial.println("╔═══════════════════════════════════════════════════════════╗");
  Serial.println("║  OTA: INDUSTRIAL SAFE UPDATE STARTING                     ║");
  Serial.println("╚═══════════════════════════════════════════════════════════╝");
  
  otaInProgress = true;
  otaStatus = "downloading";
  otaProgress = 0;
  if (otaPendingSha256.length() != 64 || otaPendingSize <= 0 ||
      otaPendingUrl.length() < 8 || otaPendingUrl.substring(0, 8) != "https://" ||
      otaPendingSignature.length() == 0 || !trustedOtaKeyProvisioned() ||
      otaPendingAssignmentId.length() != 36 || otaPendingFirmwareId.length() == 0 ||
      !metadataUsesTrustedKey(otaPendingSigningKey)) {
    Serial.println("🛑 OTA: signature and SHA-256 metadata are mandatory");
    otaInProgress = false; otaStatus = "signature_required";
    return;
  }
  
  // RULE 3: Get the next OTA partition (dual-partition scheme)
  const esp_partition_t* updatePartition = esp_ota_get_next_update_partition(NULL);
  if (!updatePartition) {
    Serial.println("❌ OTA: No update partition available");
    otaInProgress = false; otaStatus = "error";
    return;
  }
  Serial.printf("  Target partition: %s (offset 0x%08x, size %d)\n",
    updatePartition->label, updatePartition->address, updatePartition->size);
  
  // Check partition has enough space
  if (otaPendingSize > 0 && (size_t)otaPendingSize > updatePartition->size) {
    Serial.println("❌ OTA: Firmware too large for partition");
    otaInProgress = false; otaStatus = "error";
    return;
  }
  
  // Begin OTA write handle
  esp_ota_handle_t otaHandle;
  esp_err_t err = esp_ota_begin(updatePartition, otaPendingSize > 0 ? otaPendingSize : OTA_SIZE_UNKNOWN, &otaHandle);
  if (err != ESP_OK) {
    Serial.printf("❌ OTA: esp_ota_begin failed (0x%x)\n", err);
    otaInProgress = false; otaStatus = "error";
    return;
  }
  
  // Download firmware with bounded TLS handshake + timeout (separate TLS client for storage host)
  WiFiClientSecure otaTls;
  otaTls.setInsecure();
  otaTls.setHandshakeTimeout(CLOUD_TLS_HANDSHAKE_SEC);
  HTTPClient http;
  http.begin(otaTls, otaPendingUrl);
  http.setConnectTimeout(CLOUD_CONNECT_TIMEOUT_MS);
  http.setTimeout(5000);
  esp_task_wdt_reset();
  int code = http.GET();
  
  if (code != 200) {
    Serial.printf("❌ OTA: Download failed (HTTP %d)\n", code);
    esp_ota_abort(otaHandle);
    otaInProgress = false; otaStatus = "error";
    http.end();
    return;
  }
  
  int contentLen = http.getSize();
  if (contentLen <= 0 || contentLen != otaPendingSize) {
    Serial.printf("❌ OTA: Content length mismatch (received=%d, metadata=%d)\n",
      contentLen, otaPendingSize);
    esp_ota_abort(otaHandle);
    otaInProgress = false; otaStatus = "error";
    http.end();
    return;
  }
  
  Serial.printf("  Downloading %d bytes...\n", contentLen);
  WiFiClient* stream = http.getStreamPtr();
  
  size_t written = 0;
  uint8_t buf[1024];
  int lastPercent = 0;
  Sha256Stream digest;
  
  while (written < (size_t)contentLen) {
    esp_task_wdt_reset();
    
    // ═══════════════════════════════════════════════════════════
    // INV-5: OTA CANNOT PAUSE SAFETY LOOP
    // Read a fresh sensor value (throttled to DHT22 2s cadence) and run
    // safety arbiter check. If lethal condition detected → ABORT OTA.
    // ═══════════════════════════════════════════════════════════
    static float otaCachedHot = NAN, otaCachedCold = NAN;
    static bool otaCachedOk = false;
    static unsigned long lastOtaSensorRead = 0;
    if (lastOtaSensorRead == 0 || safeElapsed(millis(), lastOtaSensorRead) >= 2000UL) {
      lastOtaSensorRead = millis();
      float otaTemp = dht.readTemperature();
      float otaTemp2 = dht2Available ? dht2.readTemperature() : NAN;
      otaCachedOk = !isnan(otaTemp) || !isnan(otaTemp2);
      otaCachedHot = !isnan(otaTemp) && !isnan(otaTemp2) ? max(otaTemp, otaTemp2)
                   : (!isnan(otaTemp) ? otaTemp : otaTemp2);
      otaCachedCold = !isnan(otaTemp) && !isnan(otaTemp2) ? min(otaTemp, otaTemp2)
                    : (!isnan(otaTemp) ? otaTemp : otaTemp2);
      if (!isnan(otaCachedHot)) otaCachedHot += farmConfig.tempOffset;
      if (!isnan(otaCachedCold)) otaCachedCold += farmConfig.tempOffset;
    }
    if (safetyEngine.otaSafetyCheck(otaCachedHot, otaCachedOk, otaCachedCold)) {
      Serial.println("🔴 OTA ABORTED: Safety invariant violated during download");
      esp_ota_abort(otaHandle);
      otaInProgress = false; otaStatus = "safety_abort";
      http.end();
      gsmQueueAlert("ota", "🔴 OTA aborted — safety violation during update!");
      return;
    }
    size_t available = stream->available();
    if (available == 0) {
      // Wait for data with timeout
      unsigned long waitStart = millis();
      while (stream->available() == 0 && millis() - waitStart < 10000) {
        esp_task_wdt_reset();
        yield();
      }
      if (stream->available() == 0) {
        Serial.println("❌ OTA: Download timeout");
        esp_ota_abort(otaHandle);
        otaInProgress = false; otaStatus = "error";
        http.end();
        return;
      }
    }
    
    size_t toRead = min((size_t)1024, (size_t)contentLen - written);
    int bytesRead = stream->readBytes(buf, toRead);
    if (bytesRead <= 0) break;
    
    err = esp_ota_write(otaHandle, buf, bytesRead);
    if (err != ESP_OK) {
      Serial.printf("❌ OTA: Write failed at offset %d (0x%x)\n", written, err);
      esp_ota_abort(otaHandle);
      otaInProgress = false; otaStatus = "error";
      http.end();
      return;
    }
    digest.update(buf, bytesRead);
    
    written += bytesRead;
    int percent = (written * 100) / contentLen;
    if (percent >= lastPercent + 10) {
      lastPercent = percent;
      otaProgress = percent;
      Serial.printf("  OTA progress: %d%% (%d/%d)\n", percent, written, contentLen);
    }
  }
  
  http.end();
  
  if (written != (size_t)contentLen) {
    Serial.printf("❌ OTA: Size mismatch (wrote %d, expected %d)\n", written, contentLen);
    esp_ota_abort(otaHandle);
    otaInProgress = false; otaStatus = "error";
    return;
  }
  
  Serial.printf("  Download complete: %d bytes written\n", written);

  uint8_t computedDigest[32];
  digest.finalize(computedDigest, sizeof(computedDigest));
  char computedSha256[65];
  for (int i = 0; i < 32; i++) snprintf(computedSha256 + i * 2, 3, "%02x", computedDigest[i]);
  computedSha256[64] = 0;
  if (strcasecmp(computedSha256, otaPendingSha256.c_str()) != 0) {
    Serial.println("❌ OTA: SHA-256 digest mismatch — aborting");
    esp_ota_abort(otaHandle);
    otaInProgress = false; otaStatus = "digest_fail";
    return;
  }
  if (!verifyOtaSignature(computedDigest, otaPendingSignature)) {
    Serial.println("❌ OTA: Ed25519 signature invalid — aborting before activation");
    esp_ota_abort(otaHandle);
    otaInProgress = false; otaStatus = "signature_fail";
    gsmQueueAlert("ota", "❌ OTA rejected: cryptographic signature verification failed");
    return;
  }
  Serial.println("✅ OTA: SHA-256 and embedded-key signature verified");
  
  // RULE 2: Verify CRC32 checksum BEFORE finalizing
  if (otaPendingChecksum.length() > 0) {
    otaStatus = "verifying";
    Serial.println("  Verifying CRC32 checksum...");
    
    uint32_t computedCRC = calculateStreamCRC32(updatePartition, written);
    uint32_t expectedCRC = (uint32_t)strtoul(otaPendingChecksum.c_str(), NULL, 16);
    
    if (computedCRC != expectedCRC) {
      Serial.printf("❌ OTA: CRC32 MISMATCH (computed=0x%08X, expected=0x%08X)\n", computedCRC, expectedCRC);
      Serial.println("  Aborting — partition NOT activated, current firmware safe");
      esp_ota_abort(otaHandle);
      otaInProgress = false; otaStatus = "checksum_fail";
      gsmQueueAlert("ota", "❌ OTA aborted: checksum verification failed for v" + otaAvailableVersion);
      return;
    }
    Serial.printf("  ✅ CRC32 verified: 0x%08X\n", computedCRC);
  }
  
  // Finalize OTA write
  err = esp_ota_end(otaHandle);
  if (err != ESP_OK) {
    Serial.printf("❌ OTA: esp_ota_end failed (0x%x) — firmware image invalid\n", err);
    otaInProgress = false; otaStatus = "error";
    return;
  }
  
  // Persist the exact server assignment before changing partitions. If the
  // new image fails to boot and ESP-IDF rolls back, the previous image uses
  // this identity to report the terminal failure to V8 OTA.
  if (!persistOtaAssignment()) {
    Serial.println("❌ OTA: Could not persist assignment identity; refusing reboot");
    otaInProgress = false; otaStatus = "nvs_error";
    return;
  }
  otaTerminalFirmwareId = otaPendingFirmwareId;
  otaTerminalAssignmentId = otaPendingAssignmentId;
  otaTerminalTargetVersion = otaAvailableVersion;

  // RULE 3+4: Set boot partition (pending verify — rollback if validation fails)
  err = esp_ota_set_boot_partition(updatePartition);
  if (err != ESP_OK) {
    Serial.printf("❌ OTA: Failed to set boot partition (0x%x)\n", err);
    persistOtaCancelled();
    otaInProgress = false; otaStatus = "error";
    return;
  }

  otaStatus = "rebooting";
  otaProgress = 100;
  Serial.println("╔═══════════════════════════════════════════════════════════╗");
  Serial.printf("║  ✅ OTA READY: v%s → v%s                  \n", FIRMWARE_VERSION, otaAvailableVersion.c_str());
  Serial.println("║  Rebooting into new firmware (pending validation)...     ║");
  Serial.println("║  If validation fails → automatic rollback to current     ║");
  Serial.println("╚═══════════════════════════════════════════════════════════╝");
  
  gsmQueueAlert("ota", "🔄 OTA: Installing v" + otaAvailableVersion + " — rebooting. Auto-rollback if fail.");
  
  // Give GSM time to send alert
  unsigned long w = millis(); while(millis()-w < 3000) { esp_task_wdt_reset(); yield(); }
  
  // RULE 5: Reboot — new firmware boots in PENDING_VERIFY state
  // validateBootPartition() will run on next boot and either confirm or rollback
  esp_restart();
}

// --- Offline Buffer ---
void offlineBufferStore() {
  if (cloudConnected) return;
  offlineBuffer[offlineBufHead] = {
    millis(), temperature, humidity, ammonia, waterFlow, currentHSI, powerOn, fanSpeed, stateNames[currentState]
  };
  offlineBufHead = (offlineBufHead + 1) % OFFLINE_BUFFER_SIZE;
  if (offlineBufCount < OFFLINE_BUFFER_SIZE) offlineBufCount++;
  // v8.9.2: count/head are no longer written to NVS. The records themselves
  // live only in RAM, so a saved count would describe data that no longer
  // exists after a reboot.
}

void offlineBufferRestore() {
  // v8.9.2: offlineBuffer[] is RAM-only, so nothing survives a reboot. Older
  // firmware saved count/head to NVS and "restored" them here, which made the
  // next flush upload zeroed records with broken timestamps to /sensor-batch.
  // Always start empty and wipe any stale metadata left by older firmware.
  preferences.begin("offline_buf", false);
  uint32_t staleCount = preferences.getUInt("count", 0);
  if (staleCount > 0 || preferences.getUInt("head", 0) > 0) {
    preferences.putUInt("count", 0);
    preferences.putUInt("head", 0);
    Serial.printf("[OFFLINE] Discarded %u unsaved buffer entries from before reboot\n", staleCount);
  }
  preferences.end();
  offlineBufCount = 0;
  offlineBufHead = 0;
}

void offlineBufferSync() {
  // Phase 3: Flush one bounded batch (max 20) per sync cycle so JSON fits in 8KB
  // and the 500ms safety arbiter is never stalled back-to-back.
  if (!wifiConnected || offlineBufCount == 0) {
    offlineBufCount = 0; offlineBufHead = 0;
    preferences.begin("offline_buf", false);
    preferences.putUInt("count", 0);
    preferences.putUInt("head", 0);
    preferences.end();
    return;
  }

  int start = (offlineBufHead - offlineBufCount + OFFLINE_BUFFER_SIZE) % OFFLINE_BUFFER_SIZE;
  int batch = min(20, offlineBufCount);

  HTTPClient &http = cloudHttp;
  String url = String(API_URL) + "/sensor-batch";
  cloudHttpBegin(url, CLOUD_RESPONSE_TIMEOUT_MS);
  http.addHeader("Content-Type", "application/json");
  http.addHeader("x-device-token", activeDeviceToken.c_str());
  esp_task_wdt_reset();

  DynamicJsonDocument doc(8192);
  JsonArray arr = doc.createNestedArray("readings");
  for (int i = 0; i < batch; i++) {
    int idx = (start + i) % OFFLINE_BUFFER_SIZE;
    OfflineRecord &r = offlineBuffer[idx];
    JsonObject o = arr.createNestedObject();
    o["t_offset_ms"] = (long)(millis() - r.timestamp);
    o["temperature"] = r.temperature;
    o["humidity"] = r.humidity;
    o["ammonia"] = r.ammonia;
    o["water_usage"] = r.waterFlow;
    o["hsi"] = r.hsi;
    o["power_on"] = r.powerOn;
    o["fan_speed"] = r.fanSpeed;
    o["state"] = r.systemState;
  }
  String payload; serializeJson(doc, payload);
  attachSignature(http, payload);
  int code = http.POST(payload);
  http.end();
  esp_task_wdt_reset();

  if (code != 200) {
    Serial.printf("[OFFLINE] batch flush failed code=%d, will retry later\n", code);
    return;
  }
  offlineBufCount -= batch;
  Serial.printf("[OFFLINE] flushed %d readings (%d remaining)\n", batch, offlineBufCount);
  if (offlineBufCount <= 0) {
    offlineBufCount = 0;
    offlineBufHead = 0;
  }
}

// --- Phase 3: Command idempotency cache ---
void loadCmdHistory() {
  if (cmdHistoryLoaded) return;
  preferences.begin("cmd_hist", true);
  cmdHistoryHead = preferences.getInt("head", 0);
  for (int i = 0; i < CMD_HISTORY_SIZE; i++) {
    char k[8]; snprintf(k, sizeof(k), "c%d", i);
    cmdHistory[i] = preferences.getString(k, "");
  }
  preferences.end();
  cmdHistoryLoaded = true;
}

bool isCommandAlreadyApplied(const String &id) {
  if (id.length() == 0) return false;
  loadCmdHistory();
  for (int i = 0; i < CMD_HISTORY_SIZE; i++) {
    if (cmdHistory[i] == id) return true;
  }
  return false;
}

void recordAppliedCommand(const String &id) {
  if (id.length() == 0) return;
  loadCmdHistory();
  cmdHistory[cmdHistoryHead] = id;
  preferences.begin("cmd_hist", false);
  char k[8]; snprintf(k, sizeof(k), "c%d", cmdHistoryHead);
  preferences.putString(k, id);
  cmdHistoryHead = (cmdHistoryHead + 1) % CMD_HISTORY_SIZE;
  preferences.putInt("head", cmdHistoryHead);
  preferences.end();
}

// --- Water Analytics ---
void waterFlowTick() {
  unsigned long now = millis();
  if (now - lastWaterHistUpdate >= 3600000UL) {
    waterFlowHistory[waterHistIndex] = waterFlow;
    waterHistIndex = (waterHistIndex + 1) % WATER_HISTORY_SIZE;
    if (waterHistCount < WATER_HISTORY_SIZE) waterHistCount++;
    // Recalculate averages
    float sum = 0; for (int i=0;i<waterHistCount;i++) sum += waterFlowHistory[i];
    waterRollingAvg = waterHistCount > 0 ? sum / waterHistCount : 0;
    float sum2 = 0; int c2 = min(2, waterHistCount);
    for (int i=0;i<c2;i++) { int idx = (waterHistIndex-1-i+WATER_HISTORY_SIZE)%WATER_HISTORY_SIZE; sum2 += waterFlowHistory[idx]; }
    water2hAvg = c2 > 0 ? sum2 / c2 : 0;
    lastWaterHistUpdate = now;
  }
  checkWaterAnomaly();
}

void checkWaterAnomaly() {
  if (currentHour < 5 || currentHour >= 22 || waterHistCount < 6) return;
  float threshold = waterRollingAvg * 0.70f;
  if (waterRollingAvg > 0 && water2hAvg < threshold) {
    waterAnomalyConsecutive++;
    if (waterAnomalyConsecutive >= 2 && !waterAnomalyAlertSent) {
      waterAnomalyAlertSent = true;
      gsmQueueAlert("water", "💧 Water anomaly: " + String(((waterRollingAvg-water2hAvg)/waterRollingAvg)*100, 0) + "% drop!");
    }
  } else { waterAnomalyConsecutive = 0; waterAnomalyAlertSent = false; }
}

// --- Status LED ---
void updateStatusLED() {
  static unsigned long lastBlink = 0;
  static bool ledState = false;
  unsigned long interval = 2000;
  if (currentState == STATE_EMERGENCY || currentState == STATE_SENSOR_FAIL) interval = 100;
  else if (currentState == STATE_DANGER) interval = 250;
  else if (currentState == STATE_WARNING || failsafeMode) interval = 500;
  else if (!wifiConnected) interval = 1000;
  
  if (millis() - lastBlink >= interval) { ledState = !ledState; digitalWrite(STATUS_LED_PIN, ledState); lastBlink = millis(); }
}

// ╔═══════════════════════════════════════════════════════════════════════╗
// ║  SECTION 16: SETUP                                                    ║
// ╚═══════════════════════════════════════════════════════════════════════╝

void setup() {
  Serial.begin(115200);
  Serial.println("\n╔═══════════════════════════════════════════════════════════════╗");
  Serial.printf("║    Smart Farm - Industrial Controller v%s                   ║\n", FIRMWARE_VERSION);
  Serial.println("║    PATCH: SVL downward-safe + manual GPIO direct apply        ║");
  Serial.println("║    State Machine Architecture | Single Authority Relays        ║");
  Serial.println("╚═══════════════════════════════════════════════════════════════╝\n");
  Serial.printf("🖥️  Display: %s | Panel LEDs: passive (no firmware setting)\n",
                DISPLAY_ENABLED ? "ENABLED (ILI9341 on 21/22/17/5)" : "DISABLED (optional — safe)");
#if !DISPLAY_ENABLED
  Serial.println("ℹ️  TFT screen will stay BLANK/WHITE: DISPLAY_ENABLED is false.");
  Serial.println("    Fix: Settings -> firmware generator -> turn ON 'TFT display', re-flash;");
  Serial.println("    also install 'Adafruit GFX Library' + 'Adafruit ILI9341' in Arduino IDE.");
#endif



  // --- Credentials ---
#if USE_HARDCODED_TOKEN
  provisionFromHardcoded();
#else
  if (isNVSProvisioned()) {
    loadCredentialsFromNVS();
  } else {
    provisionFromHardcoded();
  }
#endif
  // Double RESET press within ~8s opens the WiFi setup hotspot on demand.
  checkDoubleResetPortalRequest();
  loadOtaTerminalState();
  Serial.printf("🔑 Credentials loaded:\n");
  Serial.printf("   SSID: [%s] (len=%d)\n", activeWifiSSID.c_str(), activeWifiSSID.length());
  Serial.printf("   Pass: [%s] (len=%d)\n", activeWifiPassword.length() > 0 ? "****" : "EMPTY", activeWifiPassword.length());
  Serial.printf("   Token: [%s]\n", activeDeviceToken.substring(0, 8).c_str());
  Serial.printf("   Farm: [%s] Shed: [%s]\n", activeFarmId.c_str(), activeShedId.c_str());
  // Signed requests use only an NTP-derived unix timestamp. This is
  // non-blocking; legacy secret_version=0 devices remain compatible while
  // upgraded devices retry cloud authentication after time synchronization.
  configTime(0, 0, "pool.ntp.org", "time.nist.gov");

  // --- Restart Reason ---
  restartReason = detectRestartReason();
  wasWatchdogReset = (restartReason == "WATCHDOG" || restartReason == "PANIC");
  Serial.printf("📋 Restart: %s\n", restartReason.c_str());
  if (wasWatchdogReset) esmTriggeredByWatchdog = true;
  else if (restartReason != "POWER_EVENT" && restartReason != "SOFTWARE") esmTriggeredByReboot = true;

  // --- Restart Count ---
  preferences.begin("device", false);
  totalRestarts = preferences.getInt("restarts", 0) + 1;
  preferences.putInt("restarts", totalRestarts);
  preferences.end();

  // --- Relay Init (ALL OFF - Active LOW: HIGH=OFF) — 8 Channel ---
  pinMode(FAN_RELAY_PIN, OUTPUT);          digitalWrite(FAN_RELAY_PIN, HIGH);      // IN1
  pinMode(CEILING_FAN_RELAY_PIN, OUTPUT);  digitalWrite(CEILING_FAN_RELAY_PIN, HIGH); // IN2
  pinMode(LIGHT_RELAY_PIN, OUTPUT);        digitalWrite(LIGHT_RELAY_PIN, HIGH);    // IN3
  pinMode(HEATER_RELAY_PIN, OUTPUT);       digitalWrite(HEATER_RELAY_PIN, HIGH);   // IN4
  pinMode(FOGGER_RELAY_PIN, OUTPUT);       digitalWrite(FOGGER_RELAY_PIN, HIGH);   // IN5
  pinMode(ALARM_RELAY_PIN, OUTPUT);        digitalWrite(ALARM_RELAY_PIN, HIGH);    // IN6
  pinMode(SPRINKLER_RELAY_PIN, OUTPUT);    digitalWrite(SPRINKLER_RELAY_PIN, HIGH); // IN7
  pinMode(CIRCULATION_RELAY_PIN, OUTPUT);  digitalWrite(CIRCULATION_RELAY_PIN, HIGH); // IN8
  pinMode(STATUS_LED_PIN, OUTPUT);

  // ═══════════════════════════════════════════════════════════════
  // INV-6: GPIO CONFLICT VALIDATION AT BOOT
  // Verifies no two logical devices share the same physical GPIO.
  // If conflict detected → HALT (prevents lethal pin collision).
  // ═══════════════════════════════════════════════════════════════
  GpioAssignment gpioMap[] = {
    {FAN_RELAY_PIN,          "ExhaustFan"},       // IN1 GPIO 25
    {CEILING_FAN_RELAY_PIN,  "CeilingFan"},       // IN2 GPIO 26
    {LIGHT_RELAY_PIN,        "Light"},             // IN3 GPIO 27
    {HEATER_RELAY_PIN,       "Heater"},            // IN4 GPIO 14
    {FOGGER_RELAY_PIN,       "Fogger"},            // IN5 GPIO 12
    {ALARM_RELAY_PIN,        "Alarm"},             // IN6 GPIO 13
    {SPRINKLER_RELAY_PIN,    "Sprinkler"},         // IN7 GPIO 15
    {CIRCULATION_RELAY_PIN,  "CirculationFan"},    // IN8 GPIO 33
    {DHT_PIN,                "DHT22_1"},
    {DHT2_PIN,               "DHT22_2"},
    {MQ135_PIN,              "MQ137_NH3"},
    {POWER_SENSE_PIN,        "ZMPT101B"},
    {WATER_FLOW_PIN,         "YFS201"}
  };
  if (!safetyEngine.validateGpioAssignments(gpioMap, 13)) {
    // FATAL: GPIO conflict detected — HALT with alarm
    Serial.println("🔴 FATAL: GPIO CONFLICT — SYSTEM HALTED");
    Serial.println("🔴 " + safetyEngine.gpioConflictDetail);
    digitalWrite(ALARM_RELAY_PIN, LOW); // Alarm ON to alert farmer
    while (true) {
      digitalWrite(STATUS_LED_PIN, !digitalRead(STATUS_LED_PIN));
      unsigned long w = millis(); while(millis()-w < 200) yield();
    }
  }

  // --- Safety Engine Init (must have GPIO pins for direct relay control) ---
  // --- Watchdog: configured exactly once, before the safety engine starts ---
  esp_task_wdt_init(WDT_TIMEOUT, true);
  esp_task_wdt_add(NULL);
  safetyEngine.begin(FAN_RELAY_PIN, HEATER_RELAY_PIN, ALARM_RELAY_PIN);

  // --- Relay boot self-test disabled in production ---
  // AC loads must stay OFF at boot; never pulse fan/light/heater on live farm wiring.
  if (RELAY_BOOT_SELF_TEST_ENABLED) {
    Serial.println("🔌 Relay test sequence (8-ch)...");
    const int relayPins[] = {FAN_RELAY_PIN, CEILING_FAN_RELAY_PIN, LIGHT_RELAY_PIN, HEATER_RELAY_PIN, FOGGER_RELAY_PIN, ALARM_RELAY_PIN, SPRINKLER_RELAY_PIN, CIRCULATION_RELAY_PIN};
    for (int i = 0; i < 8; i++) {
      digitalWrite(relayPins[i], LOW);   // ON
      unsigned long w = millis(); while(millis()-w < 800) { esp_task_wdt_reset(); yield(); }
      digitalWrite(relayPins[i], HIGH);  // OFF
      w = millis(); while(millis()-w < 400) yield();
    }
  } else {
    Serial.println("🔌 Relay boot self-test skipped — all AC relays held OFF");
  }

  // --- Input Pins ---
  pinMode(MANUAL_OVERRIDE_BTN, INPUT_PULLUP);
  pinMode(POWER_SENSE_PIN, INPUT);
  pinMode(WATER_FLOW_PIN, INPUT_PULLUP);
  attachInterrupt(digitalPinToInterrupt(WATER_FLOW_PIN), waterPulseISR, FALLING);
  lastWaterPulse = millis();

  // --- LDR Auto-Detection (optional sensor on GPIO 36) ---
  mq135Available = detectMQ135();
  Serial.printf("🧪 NH3 Sensor: %s\n", mq135Available ? "DETECTED on GPIO 34" : "Not connected (ammonia reported as 0)");
  ldrAvailable = detectLDR();
  Serial.printf("💡 LDR Sensor: %s\n", ldrAvailable ? "DETECTED on GPIO 36" : "Not connected (optional)");
  powerSenseAvailable = detectPowerSensor();
  Serial.printf("⚡ ZMPT101B Power Sensor: %s\n", powerSenseAvailable ? "DETECTED on GPIO 35" : "Not connected (power assumed ON)");


  // --- Persisted safety-engine + sticky mode (MUST precede any relay action) ---
  // Restored from NVS before the boot-ventilation burst so a MANUAL farm keeps
  // the operator's relay intent from the very first millisecond after a reboot.
  loadCachedSafetyEngine();
  loadPersistedModeState();

  // --- Stabilizing Mode ---
  stabilizingMode = true;
  stabilizingEndTime = millis() + SAFE_MODE_DURATION;
  safeModeActive = true;
  safeModeEndTime = stabilizingEndTime;
  transitionTo(STATE_BOOT, "POWER_ON");
  if (!manualAbsolute() && safetyEngineEnabled) {
    requestFan(true, "HIGH"); // Ventilation during boot (AUTO only)
  } else {
    Serial.println("🟡 [MANUAL] Boot ventilation skipped — operator relay state restored");
  }
  relayManagerApply();

  // --- Sensors ---
  dht.begin(); dht2.begin();
  unsigned long w = millis(); while(millis()-w < 2000) { esp_task_wdt_reset(); yield(); }

  // --- OTA Validation ---
  validateBootPartition();

  // --- Test Sensors (retry: DHT22 often NaNs on the first reads after power-up) ---
  float testT = NAN, testH = NAN;
  bool sensorOK = false;
  for (uint8_t attempt = 1; attempt <= 5 && !sensorOK; attempt++) {
    testT = dht.readTemperature();
    testH = dht.readHumidity();
    sensorOK = !isnan(testT) && !isnan(testH);
    if (!sensorOK) {
      Serial.printf("  DHT#1 read attempt %u/5 failed — retrying...\n", attempt);
      unsigned long rw = millis();
      while (millis() - rw < 2500) { esp_task_wdt_reset(); yield(); }
    }
  }
  if (sensorOK) {
    temperature = testT + farmConfig.tempOffset;
    humidity = testH;
    lastValidSensor = millis();
  }

  float testT2 = dht2.readTemperature();
  if (isnan(testT2)) {
    unsigned long rw = millis();
    while (millis() - rw < 2500) { esp_task_wdt_reset(); yield(); }
    testT2 = dht2.readTemperature();
  }
  dht2Available = !isnan(testT2);
  if (dht2Available) temperature2 = testT2;
  Serial.printf("  DHT#1: %s  DHT#2: %s\n", sensorOK ? "OK" : "FAIL", dht2Available ? "OK" : "N/A");

  if (!sensorOK) {
    sensorErrorMode = true; failsafeMode = true;
    if (!manualAbsolute() && safetyEngineEnabled) requestFan(true, "HIGH");
    else Serial.println("🟡 [MANUAL] Boot sensor-fail fan skipped (manual absolute)");
  }



  // --- Gas Warmup ---
  gasWarmupStart = millis();

  // --- Farm Profile ---
  EEPROM.begin(EEPROM_SIZE);
  loadFarmProfile();
  safetyEngine.setBroilerMode(isBroiler());
  if (farmConfig.chickAgeDays > 0) safetyEngine.ageValidation.lastAcceptedAge = farmConfig.chickAgeDays;
  if (sensorOK) temperature = testT + farmConfig.tempOffset;
  if (isBroiler()) { loadAgeTickTime(); lastAgeIncreaseMillis = millis(); }
  if (isLayer()) loadLayerRules(); else loadBroilerRules();

  // --- NOTE ---
  // Safety-engine cache + sticky Auto/Manual mode are restored EARLIER in
  // setup() (before the stabilizing/boot-ventilation block), so a MANUAL farm
  // never sees a transient automation-driven fan burst after a reboot.



  // --- WiFi ---
  connectWiFi();
  if (wifiConnected) {
    syncWithCloud();
    fetchConfig();
    flushOtaTerminalReport();
  }
  else {
    Serial.printf("📴 Boot offline — safety=%s (cached), Hard Floor (>%.0f°C) armed\n",
      safetyEngineEnabled ? "ON" : "OFF", HARD_FLOOR_TEMP_C);
  }

  // --- GSM ---
  gsmInit();

  // --- On-board TFT display (optional, read-only) ---
  displayInit();


  // --- Initial relay apply ---
  relayManagerApply();
  lastOnlineCheck = millis();

  Serial.println("\n╔═══════════════════════════════════════════════════════════════╗");
  Serial.printf("║  ✅ BOOT COMPLETE | State: %s | %s          \n", stateNames[currentState], getFarmTypeStr().c_str());
  Serial.printf("║  Firmware: v%s | WiFi: %s | GSM: %s       \n", FIRMWARE_VERSION, wifiConnected?"OK":"FAIL", gsmInitialized?"OK":"N/A");
  Serial.println("╚═══════════════════════════════════════════════════════════════╝\n");
}

// ╔═══════════════════════════════════════════════════════════════════════╗
// ║  SECTION 16.5: BACKEND SAFETY ENGINE INTEGRATION                      ║
// ╚═══════════════════════════════════════════════════════════════════════╝

void updateActuatorEffectTracking() {
  if (!safetyEngineEnabled && !manualAbsolute()) return;
  unsigned long now = millis();
  // Fan effect tracking
  if (fanOn && fanOnSince == 0) { tempAtFanStart = temperature; fanOnSince = now; }
  if (!fanOn) { fanOnSince = 0; }
  if (fanOn && fanOnSince > 0 && (now - fanOnSince >= 360000UL)) {
    float drop = tempAtFanStart - temperature;
    if (drop < 0.5f) { fanEffectFailures++; fanEffectVerified = false; }
    else { fanEffectFailures = 0; fanEffectVerified = true; }
    tempAtFanStart = temperature; fanOnSince = now;
    if (fanEffectFailures >= 2) enterESM("FAN_NO_COOLING_EFFECT");
  }
  // Heater effect tracking
  if (heaterOn && heaterOnSince == 0) { tempAtHeaterStart = temperature; heaterOnSince = now; }
  if (!heaterOn) { heaterOnSince = 0; }
  if (heaterOn && heaterOnSince > 0 && (now - heaterOnSince >= 360000UL)) {
    float rise = temperature - tempAtHeaterStart;
    if (rise < 1.0f) { heaterEffectFailures++; heaterEffectVerified = false; }
    else { heaterEffectFailures = 0; heaterEffectVerified = true; }
    tempAtHeaterStart = temperature; heaterOnSince = now;
    if (heaterEffectFailures >= 2) enterESM("HEATER_NO_HEATING_EFFECT");
  }
}

void updateThermalModel() {
  if (!safetyEngineEnabled && !manualAbsolute()) return;
  unsigned long now = millis();
  if (lastThermalModelUpdate == 0) {
    thermalExpectedTemp = temperature;
    lastThermalModelUpdate = now;
    return;
  }
  float elapsedMin = (now - lastThermalModelUpdate) / 60000.0f;
  if (elapsedMin < 1.0f) return;

  // --- Actual slew rate (°C per minute) ---------------------------------
  // A real poultry shed cannot change faster than a few °C per minute.
  // Only a physically impossible slew (or an out-of-range reading) means the
  // sensor itself is lying. Weather, doors opening, sun and birds can easily
  // move the room several degrees away from an open-loop model, so model
  // deviation alone must NEVER trigger Emergency Survival Mode.
  float actualRate = (temperature - thermalExpectedTemp) / elapsedMin;

  // Open-loop prediction, then blend the model toward reality so it can never
  // drift permanently away from the true room temperature.
  float rate = 0.0f;
  if (heaterOn) rate = 0.06f;
  else if (fanOn) rate = -0.04f;
  float predicted = constrain(thermalExpectedTemp + rate * elapsedMin, 0.0f, 55.0f);
  thermalModelDeviation = fabs(temperature - predicted);

  bool impossibleSlew = fabs(actualRate) > 6.0f;                 // >6°C/min
  bool impossibleValue = (temperature < -10.0f || temperature > 60.0f);

  if (impossibleSlew || impossibleValue) {
    thermalImplausibleCount++;
    thermalModelPlausible = false;
    thermalModelReason = impossibleValue
      ? "Out of range " + String(temperature, 1) + "C"
      : "Slew " + String(actualRate, 1) + "C/min";
    if (thermalImplausibleCount >= 3) enterESM("SENSOR_THERMAL_IMPLAUSIBLE");
  } else {
    thermalImplausibleCount = 0;
    thermalModelPlausible = true;
    thermalModelReason = "";
  }

  // Complementary filter: follow the sensor, keep a little model inertia.
  thermalExpectedTemp = constrain(0.7f * temperature + 0.3f * predicted, 0.0f, 55.0f);
  lastThermalModelUpdate = now;
}


void callBackendSafetyEngine() {
  if (!safetyEngineEnabled || manualAbsolute() || !wifiConnected || emergencySurvivalMode) return;
  unsigned long now = millis();
  if (now - safetyEngine.lastSafetyEngineCall < 60000UL) return;
  safetyEngine.markSafetyEngineCalled(now);

  HTTPClient &http = cloudHttp;
  String url = String(API_URL) + "/safety-evaluate";
  cloudHttpBegin(url, CLOUD_RESPONSE_TIMEOUT_MS);
  http.addHeader("Content-Type", "application/json");
  http.addHeader("x-device-token", activeDeviceToken.c_str());
  esp_task_wdt_reset();

  DynamicJsonDocument doc(2048);
  doc["farm_id"] = activeFarmId;
  doc["shed_id"] = activeShedId;
  doc["system_state"] = stateNames[currentState];
  doc["temperature"] = temperature;
  doc["humidity"] = humidity;
  doc["ammonia"] = ammonia;
  doc["water_usage"] = waterFlow;
  if (ldrAvailable) doc["light_lux"] = lightLux;
  doc["nh3_sensor_present"] = mq135Available;
  if (dht2Available && !isnan(temperature2)) {
    doc["temperature_sensor2"] = temperature2;
  } else {
    doc["temperature_sensor2"] = nullptr;
  }
  doc["worst_case_max_temp"] = worstCaseMaxTemp;
  doc["worst_case_min_temp"] = worstCaseMinTemp;
  doc["fan_on"] = fanOn;
  doc["heater_on"] = heaterOn;
  doc["fogger_on"] = foggerOn;
  doc["circulation_fan_on"] = circulationFanOn;
  doc["ceiling_fan_on"] = ceilingFanOn;
  doc["sprinkler_on"] = sprinklerOn;
  doc["fan_available"] = true;
  doc["heater_on_ms_15min"] = 0;
  doc["fan_on_ms_15min"] = 0;
  doc["fan_on_ms_10min"] = 0;
  doc["heater_continuous_ms"] = heaterOn ? (int)safeElapsed(now, heaterOnSince) : 0;
  doc["fan_effect_verified"] = fanEffectVerified;
  doc["fan_effect_failures"] = fanEffectFailures;
  doc["heater_effect_verified"] = heaterEffectVerified;
  doc["heater_effect_failures"] = heaterEffectFailures;
  doc["thermal_model_plausible"] = thermalModelPlausible;
  doc["thermal_model_deviation"] = thermalModelDeviation;
  doc["uptime_ms"] = (uint64_t)now;
  doc["reboot_heater_locked"] = safetyEngine.isHeaterLocked();
  doc["reboot_vent_purge_active"] = safetyEngine.isVentPurgeActive();
  doc["reboot_nh3_muted"] = safetyEngine.isNH3AlertMuted();
  doc["bird_age_days"] = farmConfig.chickAgeDays;
  doc["hsi_value"] = currentHSI;
  doc["override_active"] = localManualOverride;

  String payload;
  serializeJson(doc, payload);
  attachSignature(http, payload);
  int code = http.POST(payload);
  esp_task_wdt_reset();

  if (code == 200) {
    safetyEngine.backendSafetyActive = true;
    Serial.println("✅ Backend safety-engine: evaluated");
  } else {
    Serial.printf("⚠️ Backend safety-engine: HTTP %d\n", code);
  }
  http.end();
}

// ╔═══════════════════════════════════════════════════════════════════════╗
// ║  SECTION 16.6: FORENSIC LOGGING                                        ║
// ║  Records: requested relay state, actual relay state, environment       ║
// ║  response. Sent to backend for 24h safety timeline storage.            ║
// ╚═══════════════════════════════════════════════════════════════════════╝

void recordForensicEntry(String eventType, String eventDetail) {
  if (!wifiConnected) return; // Only log when online (offline entries handled by offline buffer)
  
  HTTPClient &http = cloudHttp;
  String url = String(API_URL) + "/forensic-log";
  if (!cloudHttpBegin(url, 3000)) return;
  http.addHeader("Content-Type", "application/json");
  http.addHeader("x-device-token", activeDeviceToken.c_str());
  esp_task_wdt_reset();

  DynamicJsonDocument doc(2048);
  doc["farm_id"] = activeFarmId;
  doc["shed_id"] = activeShedId;
  doc["system_state"] = stateNames[currentState];
  doc["uptime_ms"] = (uint64_t)millis();
  
  // Requested relay state (what software wanted)
  doc["requested_fan"] = relayTarget.fan;
  doc["requested_fan_speed"] = relayTarget.fanSpeed;
  doc["requested_heater"] = relayTarget.heater;
  doc["requested_fogger"] = relayTarget.fogger;
  doc["requested_alarm"] = relayTarget.alarm;
  doc["requested_circulation_fan"] = relayTarget.circulationFan;
  doc["requested_ceiling_fan"] = relayTarget.ceilingFan;
  doc["requested_sprinkler"] = relayTarget.sprinkler;
  
  // Actual relay state (what hardware reports)
  doc["actual_fan"] = fanOn;
  doc["actual_fan_speed"] = fanSpeed;
  doc["actual_heater"] = heaterOn;
  doc["actual_fogger"] = foggerOn;
  doc["actual_alarm"] = alarmOn;
  doc["actual_circulation_fan"] = circulationFanOn;
  doc["actual_ceiling_fan"] = ceilingFanOn;
  doc["actual_sprinkler"] = sprinklerOn;
  
  // Relay mismatch detection
  bool mismatch = (relayTarget.fan != fanOn) || (relayTarget.heater != heaterOn) ||
                  (relayTarget.fogger != foggerOn) || (relayTarget.alarm != alarmOn) ||
                  (relayTarget.circulationFan != circulationFanOn) ||
                  (relayTarget.ceilingFan != ceilingFanOn) || (relayTarget.sprinkler != sprinklerOn);
  doc["relay_mismatch"] = mismatch;
  if (mismatch) {
    String details = "";
    if (relayTarget.fan != fanOn) details += "FAN(req=" + String(relayTarget.fan) + " act=" + String(fanOn) + ") ";
    if (relayTarget.heater != heaterOn) details += "HTR(req=" + String(relayTarget.heater) + " act=" + String(heaterOn) + ") ";
    if (relayTarget.fogger != foggerOn) details += "FOG(req=" + String(relayTarget.fogger) + " act=" + String(foggerOn) + ") ";
    if (relayTarget.alarm != alarmOn) details += "ALM(req=" + String(relayTarget.alarm) + " act=" + String(alarmOn) + ") ";
    doc["mismatch_details"] = details;
  }
  
  // Environment snapshot
  doc["temperature"] = temperature;
  if (dht2Available && !isnan(temperature2)) {
    doc["temperature2"] = temperature2;
  } else {
    doc["temperature2"] = nullptr;
  }
  doc["worst_case_max_temp"] = worstCaseMaxTemp;
  doc["worst_case_min_temp"] = worstCaseMinTemp;
  doc["humidity"] = humidity;
  doc["ammonia"] = ammonia;
  doc["water_usage"] = waterFlow;
  doc["hsi_value"] = currentHSI;
  if (ldrAvailable) doc["light_lux"] = lightLux;
  doc["nh3_sensor_present"] = mq135Available;
  
  // Environment response deltas
  doc["temp_delta_1min"] = getTempDelta1min();
  doc["temp_delta_5min"] = getTempDelta5min();
  doc["humidity_delta_1min"] = getHumDelta1min();
  
  // Safety state
  doc["safety_override_active"] = safetyEngine.isSafetyActive();
  doc["heater_allowed"] = !safetyEngine.isHeaterLocked();
  doc["force_ventilation"] = safetyEngine.isVentPurgeActive() || emergencySurvivalMode;
  doc["fan_effect_verified"] = fanEffectVerified;
  doc["fan_effect_failures"] = fanEffectFailures;
  doc["heater_effect_verified"] = heaterEffectVerified;
  doc["heater_effect_failures"] = heaterEffectFailures;
  doc["thermal_model_plausible"] = thermalModelPlausible;
  doc["thermal_model_deviation"] = thermalModelDeviation;
  
  // Manual override
  doc["manual_override_active"] = localManualOverride;
  
  // Reboot safety
  doc["reboot_heater_locked"] = safetyEngine.isHeaterLocked();
  doc["reboot_vent_purge"] = safetyEngine.isVentPurgeActive();
  doc["reboot_nh3_muted"] = safetyEngine.isNH3AlertMuted();
  
  // Event type
  doc["event_type"] = eventType;
  doc["event_detail"] = eventDetail;
  doc["source"] = "firmware";

  String payload;
  serializeJson(doc, payload);
  attachSignature(http, payload);
  int code = http.POST(payload);
  esp_task_wdt_reset();

  if (code != 200) {
    Serial.printf("⚠️ Forensic log: HTTP %d\n", code);
  }
  http.end();
}

void recordRelayMismatch() {
  // Detect if actual GPIO state differs from what we think it is
  bool gpioFan = (digitalRead(FAN_RELAY_PIN) == LOW);
  bool gpioHeater = (digitalRead(HEATER_RELAY_PIN) == LOW);
  bool gpioAlarm = (digitalRead(ALARM_RELAY_PIN) == LOW);
  
  bool hardwareMismatch = (gpioFan != fanOn) || (gpioHeater != heaterOn) || (gpioAlarm != alarmOn);
  bool softwareMismatch = (relayTarget.fan != fanOn) || (relayTarget.heater != heaterOn);
  
  if (hardwareMismatch || softwareMismatch) {
    String detail = "HW_MISMATCH:";
    if (gpioFan != fanOn) detail += " FAN(gpio=" + String(gpioFan) + " sw=" + String(fanOn) + ")";
    if (gpioHeater != heaterOn) detail += " HTR(gpio=" + String(gpioHeater) + " sw=" + String(heaterOn) + ")";
    if (gpioAlarm != alarmOn) detail += " ALM(gpio=" + String(gpioAlarm) + " sw=" + String(alarmOn) + ")";
    if (softwareMismatch) detail += " SW_MISMATCH";
    
    Serial.println("🔴 FORENSIC: " + detail);
    recordForensicEntry("relay_mismatch", detail);
  }
}

// ╔═══════════════════════════════════════════════════════════════════════╗
// ║  SECTION 16.9: ON-BOARD TFT DISPLAY (read-only status panel)          ║
// ║  Non-blocking. Never writes relays, never changes automation state.   ║
// ╚═══════════════════════════════════════════════════════════════════════╝

#if DISPLAY_ENABLED
// Use explicit-pin software SPI for the optional panel. Adafruit_SPITFT calls
// SPIClass::begin() internally; on ESP32 that can silently restore the HSPI
// default pins after a custom begin(21,39,22,17), leaving this panel white.
// Explicit pins are slower but deterministic and do not affect safety logic.
Adafruit_ILI9341 tft = Adafruit_ILI9341(
  TFT_CS_PIN, TFT_DC_PIN, TFT_MOSI_PIN, TFT_SCK_PIN, -1, TFT_MISO_PIN
);
bool displayReady = false;
uint8_t displayPage = 0;                 // 0 = sensors, 1 = devices, 2 = system
unsigned long lastDisplayRefresh = 0;
unsigned long lastDisplayPageSwap = 0;
int lastHeaderState = -1;
bool displayPageDirty = true;
unsigned long displayWelcomeUntil = 0;   // welcome screen shown until this millis()
#define DISPLAY_WELCOME_MS 3000UL        // welcome splash duration on boot

static uint16_t displayHeaderColor() {
  if (currentState >= STATE_DANGER || emergencySurvivalMode) return ILI9341_RED;
  if (currentState == STATE_WARNING || currentState == STATE_SENSOR_FAIL) return ILI9341_YELLOW;
  return ILI9341_DARKGREEN;
}

static void displayDrawHeader() {
  uint16_t bg = displayHeaderColor();
  tft.fillRect(0, 0, 320, 26, bg);
  tft.setTextColor(bg == ILI9341_YELLOW ? ILI9341_BLACK : ILI9341_WHITE, bg);
  tft.setTextSize(2);
  tft.setCursor(4, 5);
  tft.print("FarmEye ");
  tft.print(stateNames[currentState]);
  tft.setTextSize(1);
  tft.setCursor(250, 10);
  tft.print(wifiConnected ? "WiFi OK" : "WiFi --");
}

static void displayDrawRow(int y, const char* label, const String& value) {
  tft.setTextSize(2);
  tft.setTextColor(ILI9341_CYAN, ILI9341_BLACK);
  tft.setCursor(8, y);
  tft.print(label);
  tft.setTextColor(ILI9341_WHITE, ILI9341_BLACK);
  tft.fillRect(170, y, 145, 18, ILI9341_BLACK);
  tft.setCursor(174, y);
  tft.print(value);
}

static void displayDrawChip(int x, int y, const char* label, bool on) {
  uint16_t c = on ? ILI9341_GREEN : 0x2104;   // green when running, dark grey when off
  tft.fillRoundRect(x, y, 150, 30, 5, c);
  tft.setTextColor(on ? ILI9341_BLACK : ILI9341_LIGHTGREY, c);
  tft.setTextSize(1);
  tft.setCursor(x + 8, y + 7);
  tft.print(label);
  tft.setCursor(x + 8, y + 18);
  tft.print(on ? "ON" : "OFF");
}

static void displayPageSensors() {
  displayDrawRow(40,  "Temp",   String(temperature, 1) + " C");
  displayDrawRow(66,  "Humidity", String(humidity, 0) + " %");
  displayDrawRow(92,  "Ammonia", String(ammonia, 1) + " ppm");
  displayDrawRow(118, "HSI",    String(currentHSI, 1));
  displayDrawRow(144, "Water",  String(waterFlow, 1) + " L/m");
  displayDrawRow(170, "Temp 2", dht2Available ? String(temperature2, 1) + " C" : String("--"));
  displayDrawRow(196, "Sensors", sensorErrorMode ? String("FAULT") : String("OK"));
}

static void displayPageDevices() {
  displayDrawChip(6,   38, "EXHAUST FAN",  fanOn);
  displayDrawChip(164, 38, "CEILING FAN",  ceilingFanOn);
  displayDrawChip(6,   74, "CIRCULATION",  circulationFanOn);
  displayDrawChip(164, 74, "LIGHT",        lightOn);
  displayDrawChip(6,  110, "HEATER",       heaterOn);
  displayDrawChip(164,110, "FOGGER",       foggerOn);
  displayDrawChip(6,  146, "SPRINKLER",    sprinklerOn);
  displayDrawChip(164,146, "ALARM",        alarmOn);
  displayDrawRow(190, "Fan speed", fanSpeed);
}

static void displayPageSystem() {
  displayDrawRow(40,  "Mode",    localManualOverride ? String("MANUAL") : String("AUTO"));
  displayDrawRow(66,  "Safety",  safetyEngineEnabled ? String("ON") : String("OFF"));
  displayDrawRow(92,  "Farm",    getFarmTypeStr());
  // Layer flocks are managed in weeks; broiler in days.
  String ageTxt = isBroiler()
      ? (String(farmConfig.chickAgeDays) + " d")
      : (String(farmConfig.chickAgeDays / 7) + " wk");
  displayDrawRow(118, "Age",     ageTxt);
  displayDrawRow(144, "Cloud",   cloudConnected ? String("ONLINE") : String("OFFLINE"));
  displayDrawRow(170, "GSM",     gsmInitialized ? (gsmNetworkReady ? String("READY") : String("NO NET")) : String("N/A"));
  displayDrawRow(196, "Uptime",  String(millis() / 60000UL) + " min");
}

// Welcome splash shown at power-on before normal pages take over.
static void displayShowWelcome() {
  tft.fillScreen(ILI9341_BLACK);

  // Brand title
  tft.setTextSize(3);
  tft.setTextColor(ILI9341_GREEN);
  tft.setCursor(58, 64);
  tft.print("FarmEye");

  // Subtitle
  tft.setTextSize(2);
  tft.setTextColor(ILI9341_CYAN);
  tft.setCursor(55, 104);
  tft.print("Smart Poultry");
  tft.setCursor(72, 126);
  tft.print("Controller");

  // Firmware version
  tft.setTextSize(1);
  tft.setTextColor(ILI9341_WHITE);
  tft.setCursor(88, 168);
  tft.print("Firmware v");
  tft.print(FIRMWARE_VERSION);

  // Boot tagline
  tft.setTextColor(ILI9341_YELLOW);
  tft.setCursor(110, 188);
  tft.print("Starting...");

  // Branding / copyright (always English, per project rules)
  tft.setTextColor(ILI9341_LIGHTGREY);
  tft.setCursor(95, 212);
  tft.print("Nexiot Labs 2026");
}

void displayInit() {
  pinMode(TFT_CS_PIN, OUTPUT);
  digitalWrite(TFT_CS_PIN, HIGH);
  pinMode(TFT_DC_PIN, OUTPUT);
  // Software SPI preserves the exact v8 pin map; frequency is ignored here.
  tft.begin();

  tft.setRotation(1);                 // landscape 320x240

  // --- Panel self-test: non-blocking (no delay). Each fill is a real SPI write,
  // so wiring faults still show up; boot is not slowed by 360 ms of waiting. ---
  tft.fillScreen(ILI9341_RED);
  tft.fillScreen(ILI9341_GREEN);
  tft.fillScreen(ILI9341_BLUE);
  // --- Panel presence check over MISO (SDO) ---
  uint8_t panelId   = tft.readcommand8(ILI9341_RDDID);      // expect 0x00 then mfg bytes
  uint8_t panelDiag = tft.readcommand8(ILI9341_RDSELFDIAG); // expect 0xC0 on a healthy ILI9341
  uint8_t panelPwr  = tft.readcommand8(ILI9341_RDMODE);
  Serial.printf("🖥️  TFT self-test done (explicit-pin SPI) | CS=%d DC=%d SCK=%d MOSI=%d MISO=%d | ID=0x%02X DIAG=0x%02X MODE=0x%02X\n",
                TFT_CS_PIN, TFT_DC_PIN, TFT_SCK_PIN, TFT_MOSI_PIN, TFT_MISO_PIN,
                panelId, panelDiag, panelPwr);
  if (panelDiag == 0x00 || panelDiag == 0xFF) {
    Serial.println("⚠️  TFT: panel did not answer over SDO(MISO).");
    Serial.println("    → SDO(MISO) কি GPIO39-এ যুক্ত? না থাকলে এই চেকটি উপেক্ষা করুন।");
    Serial.println("    → লাল 9-pin module: VCC=5V, LED=3.3V, RESET=EN/3.3V (floating নয়),");
    Serial.println("      CS=17, DC=5, SCK=21, SDI(MOSI)=22, GND কমন।");
  }

  displayShowWelcome();                // welcome splash on power-on
  displayWelcomeUntil = millis() + DISPLAY_WELCOME_MS;

  displayReady = true;
  displayPageDirty = true;
  lastHeaderState = -1;               // forces header redraw after welcome
  Serial.println("🖥️  TFT display initialized (ILI9341 320x240) — welcome splash shown");
}


void displayManagerTick() {
  if (!displayReady) return;
  unsigned long now = millis();

  // Hold the welcome splash for DISPLAY_WELCOME_MS after boot, then switch
  // to the normal sensor/device/system pages.
  if (displayWelcomeUntil) {
    if (now < displayWelcomeUntil) return;          // still showing welcome
    displayWelcomeUntil = 0;                        // welcome finished
    tft.fillScreen(ILI9341_BLACK);                  // clear splash
    displayPageDirty = true;
    lastHeaderState = -1;                           // force header redraw
  }

  if (intervalPassed(now, lastDisplayPageSwap, DISPLAY_PAGE_MS)) {
    lastDisplayPageSwap = now;
    displayPage = (displayPage + 1) % 3;
    displayPageDirty = true;
  }

  if (!displayPageDirty && !intervalPassed(now, lastDisplayRefresh, DISPLAY_REFRESH_MS)) return;
  lastDisplayRefresh = now;

  if (lastHeaderState != (int)currentState) {
    lastHeaderState = (int)currentState;
    displayDrawHeader();
  }

  if (displayPageDirty) {
    displayPageDirty = false;
    tft.fillRect(0, 27, 320, 213, ILI9341_BLACK);   // clear body only, header stays
    displayDrawHeader();
  }

  switch (displayPage) {
    case 0: displayPageSensors(); break;
    case 1: displayPageDevices(); break;
    default: displayPageSystem(); break;
  }
}
#else
void displayInit() {}
void displayManagerTick() {}
#endif

// ╔═══════════════════════════════════════════════════════════════════════╗

// ║  SECTION 17: MAIN LOOP (non-blocking, millis-based)                   ║
// ╚═══════════════════════════════════════════════════════════════════════╝

void loop() {
  unsigned long now = millis();
  esp_task_wdt_reset();
  markHealthyBootIfReady();
  flushOtaTerminalReport();

  // --- WiFi self-service: portal clients, trial revert, offline fallback ----
  // Non-blocking. Never touches relays or safety state.
  static bool doubleResetCleared = false;
  if (!doubleResetCleared && now > 8000UL) { clearDoubleResetFlag(); doubleResetCleared = true; }
  wifiPortalTick();
  checkWifiTrial();
  if (!wifiPortalAutoOpened && !wifiPortalActive && !wifiConnected && wifiDownSince != 0 &&
      (now - wifiDownSince) > WIFI_PORTAL_OFFLINE_MS) {
    wifiPortalAutoOpened = true;
    startWifiPortal("offline_2min");
  }



  // --- NVS Heartbeat (alive timestamp for outage detection) ---
  nvsWriteAliveTimestamp();
  
  // --- Check stabilizing mode exit ---
  if (stabilizingMode && now >= stabilizingEndTime) {
    stabilizingMode = false; safeModeActive = false;
    transitionTo(STATE_NORMAL, "BOOT_COMPLETE");
    Serial.println("✅ Stabilizing complete → Normal operation");
    // Power recovery purge: use real outage duration from NVS
    unsigned long outageDur = nvsReadOutageDuration();
    if (outageDur >= PURGE_OUTAGE_THRESHOLD) {
      startPowerRecoveryPurge(outageDur);
    } else {
      Serial.println("⚡ No extended outage detected — skipping purge");
    }
  }

  // --- WiFi auto-reconnect with exponential backoff (overflow-safe) ---
  if (WiFi.status() != WL_CONNECTED) {
    if (wifiConnected) {
      // Fresh drop → retry quickly, then back off progressively
      Serial.println("📴 WiFi link lost → fast reconnect scheduled");
      cloudHttpClose();   // the kept-alive cloud connection died with the link
      wifiBackoffMs = WIFI_BACKOFF_MIN_MS;
      wifiFailStreak = 0;
      wifiDownSince = now;
      lastWifiAttempt = now - WIFI_BACKOFF_MIN_MS;  // attempt on the next tick
    }
    wifiConnected = false;
    if (wifiDownSince == 0) wifiDownSince = now;
    if (intervalPassed(now, lastWifiAttempt, wifiBackoffMs)) {
      lastWifiAttempt = now; connectWiFi();
      // On successful (re)connect, force an immediate /config fetch so the
      // latest safety_engine_enabled from cloud overrides the NVS cache —
      // do NOT wait the full CONFIG_FETCH_INTERVAL (up to 60s of stale state).
      if (wifiConnected) {
        wifiPortalAutoOpened = false;
        Serial.println("🔄 WiFi reconnected → forcing immediate /config sync (safety_engine_enabled)");
        fetchConfig();
        lastConfigFetch = millis();
      }
    }
  } else if (!wifiConnected) {
    // Edge: link came back without our reconnect attempt (autoReconnect)
    wifiConnected = true;
    wifiPortalAutoOpened = false;
    wifiFailStreak = 0; wifiBackoffMs = WIFI_BACKOFF_MIN_MS; wifiDownSince = 0;
    Serial.println("🔄 WiFi link restored (auto) → forcing immediate /config sync");
    fetchConfig();
    lastConfigFetch = millis();
  }

  // ═══════════════════════════════════════════════════════════════
  // SAFETY ARBITER: Runs every 500ms in BOTH Auto and Manual mode.
  // In MANUAL mode it still evaluates INV-1..INV-8 and raises the siren
  // + cloud alerts, but it NEVER drives a relay — manual is absolute.
  // Pass calibrated single-sensor extremes so dual-sensor averaging never masks
  // localized overheat or lethal cold.
  // ═══════════════════════════════════════════════════════════════
  float arbiterAltTemp = NAN;
  bool arbiterAltOk = dht2Available && worstCaseTempFresh;
  if (arbiterAltOk) {
    float calMax = worstCaseMaxTemp + farmConfig.tempOffset;
    float calMin = worstCaseMinTemp + farmConfig.tempOffset;
    arbiterAltTemp = (calMax > LETHAL_TEMP_HIGH || calMin >= LETHAL_TEMP_LOW) ? calMax : calMin;
  }
  safetyEngine.setFullSafetyEnabled(safetyEngineEnabled);
  safetyEngine.setManualAbsolute(manualAbsolute());
  safetyEngine.arbiterTick(temperature, humidity, gasFullWarmupDone ? ammonia : 0.0f,
    !sensorErrorMode, fanOn, heaterOn, arbiterAltTemp, arbiterAltOk);

  // --- Sensor Manager (read all sensors, filter, validate) ---
  if (intervalPassed(now, lastSensorRead, SENSOR_READ_INTERVAL)) {
    lastSensorRead = now;
    sensorManagerTick();
  }

  // --- Automation Engine (single decision loop) ---
  automationEngineTick();

  // --- Water flow & power monitoring (always active in MANUAL, ESM, or !safetyEngineEnabled) ---
  waterFlowTick();
  if (waterFailureMode) {
    gsmQueueAlert("water", "💧 No water flow for 6+ hours!");
  }
  if (!powerOn) {
    gsmQueueAlert("power", "🔌 Power outage detected! Voltage=" + String(powerVoltageRMS, 0) + "V");
  }

  // --- Environment history for forensic deltas ---
  updateEnvironmentHistory();

  // --- Actuator Effect Validation + Thermal Model ---
  updateActuatorEffectTracking();
  updateThermalModel();

  // --- Safety Arbiter AGAIN after all processing ---
  // The arbiter is the final authority in AUTO. In MANUAL it only detects and
  // alarms (siren + cloud alert) — relay actuation stays with the operator.
  float postArbiterAltTemp = NAN;
  bool postArbiterAltOk = dht2Available && worstCaseTempFresh;
  if (postArbiterAltOk) {
    float calMax = worstCaseMaxTemp + farmConfig.tempOffset;
    float calMin = worstCaseMinTemp + farmConfig.tempOffset;
    postArbiterAltTemp = (calMax > LETHAL_TEMP_HIGH || calMin >= LETHAL_TEMP_LOW) ? calMax : calMin;
  }
  safetyEngine.setFullSafetyEnabled(safetyEngineEnabled);
  safetyEngine.setManualAbsolute(manualAbsolute());
  safetyEngine.arbiterTick(temperature, humidity, gasFullWarmupDone ? ammonia : 0.0f,
    !sensorErrorMode, fanOn, heaterOn, postArbiterAltTemp, postArbiterAltOk);

  // --- Relay Manager (single hardware write point) ---
  relayManagerApply();

  // --- Forensic logging (periodic + mismatch detection) ---
  if (intervalPassed(now, lastForensicLog, FORENSIC_LOG_INTERVAL_MS)) {
    lastForensicLog = now;
    recordForensicEntry("periodic", stateNames[currentState]);
  }
  if (intervalPassed(now, lastMismatchCheck, FORENSIC_MISMATCH_INTERVAL_MS)) {
    lastMismatchCheck = now;
    recordRelayMismatch();
  }

  // --- Cloud Sync (overflow-safe) ---
  if (wifiConnected && intervalPassed(now, lastCloudSyncAttempt, CLOUD_SYNC_INTERVAL)) {
    lastCloudSyncAttempt = now;
    syncWithCloud();
  }

  // --- Command Check (overflow-safe) ---
  if (wifiConnected && intervalPassed(now, lastCommandCheck, COMMAND_CHECK_INTERVAL)) {
    lastCommandCheck = now;
    checkCommands();
    // ═══ CRITICAL: Apply relay states IMMEDIATELY after manual commands ═══
    // Without this, automationEngineTick() in the next loop iteration
    // overwrites relayTarget before relayManagerApply() can act on manual commands.
    if (manualCommandPending) {
      relayManagerApply();
    }
  }

  // --- Instant status push on ANY relay change (manual OR auto) ---
  // Without this the cloud only learns the new relay states at the next
  // CLOUD_SYNC_INTERVAL (30s), so the app's "Device Status" card lagged up to
  // half a minute behind the real hardware. Throttled to 3s so a rapid burst
  // of toggles cannot flood the backend.
  if (wifiConnected) {
    uint8_t relaySignature =
      (fanOn             ? 1   : 0) |
      (lightOn           ? 2   : 0) |
      (alarmOn           ? 4   : 0) |
      (heaterOn          ? 8   : 0) |
      (foggerOn          ? 16  : 0) |
      (circulationFanOn  ? 32  : 0) |
      (ceilingFanOn      ? 64  : 0) |
      (sprinklerOn       ? 128 : 0);
    if (relaySignature != lastPushedRelaySignature &&
        intervalPassed(now, lastRelayPush, RELAY_PUSH_MIN_INTERVAL)) {
      lastPushedRelaySignature = relaySignature;
      lastRelayPush = now;
      lastCloudSyncAttempt = now;   // keep the periodic sync cadence aligned
      Serial.println("⚡ Relay state changed → instant cloud status push");
      syncWithCloud();
    }
  }


  // --- Config Fetch (overflow-safe) ---
  if (wifiConnected && intervalPassed(now, lastConfigFetch, CONFIG_FETCH_INTERVAL)) {
    lastConfigFetch = now;
    fetchConfig();
  }

  // --- Backend Safety Engine (every 60s) ---
  callBackendSafetyEngine();

  // --- OTA Check (overflow-safe) ---
  if (wifiConnected && intervalPassed(now, lastOTACheck, OTA_CHECK_INTERVAL)) {
    lastOTACheck = now;
    checkOTAUpdate();
  }

  // --- Offline Age Tracking ---
  checkOfflineAgeIncrement();

  // --- Offline Buffer (overflow-safe) ---
  if (!cloudConnected && intervalPassed(now, lastOfflineStore, OFFLINE_STORE_INTERVAL)) {
    lastOfflineStore = now;
    offlineBufferStore();
  }

  // --- GSM Queue Processing (overflow-safe) ---
  if (intervalPassed(now, lastGsmQueueCheck, GSM_QUEUE_INTERVAL)) {
    lastGsmQueueCheck = now;
    gsmProcessQueue();
  }

  // --- Online/Offline Duration Tracking (overflow-safe) ---
  if (intervalPassed(now, lastOnlineCheck, 10000)) {
    unsigned long elapsed = safeElapsed(now, lastOnlineCheck) / 1000;
    if (cloudConnected) onlineDurationSec += elapsed; else offlineDurationSec += elapsed;
    lastOnlineCheck = now;
  }

  // --- Status LED ---
  updateStatusLED();

  // --- On-board TFT display (read-only, non-blocking) ---
  displayManagerTick();


  // --- Manual Override Button Check (overflow-safe, single toggle per press) ---
  static unsigned long btnPressStart = 0;
  static bool btnWasPressed = false;
  static bool btnHandled = false;
  bool btnPressed = (digitalRead(MANUAL_OVERRIDE_BTN) == LOW);
  if (!btnPressed) {
    btnWasPressed = false;
    btnHandled = false;
  } else if (!btnWasPressed && !btnHandled) {
    btnPressStart = now;
    btnWasPressed = true;
  } else if (btnWasPressed && !btnHandled && safeElapsed(now, btnPressStart) >= 3000) {
    localManualOverride = !localManualOverride;
    if (localManualOverride) {
      floorOwned = false;
    } else {
      if (sirenForced) {
        requestAlarm(snapAlarm);
        sirenForced = false;
      }
      fanManualOverride = false; fanManualTime = 0;
      heaterManualOverride = false; heaterManualTime = 0;
      foggerManualOverride = false; foggerManualTime = 0;
      circulationFanManualOverride = false; circulationFanManualTime = 0;
      ceilingFanManualOverride = false; ceilingFanManualTime = 0;
      sprinklerManualOverride = false; sprinklerManualTime = 0;
      lightSchedule.manualOverride = false; lightManualOverrideTime = 0;
      fadeInProgress = false;
    }
    localModeChangePending = true;
    Serial.printf("🔘 Manual Override: %s (queued for cloud sync)\n", localManualOverride ? "ON" : "OFF");
    persistModeState();   // sticky across reboot / outage
    lastCloudSyncAttempt = now - CLOUD_SYNC_INTERVAL; // trigger immediate syncWithCloud() even early after boot
    btnHandled = true;
  }

  // --- Sticky mode: persist mode + operator relay intent when it changes ---
  persistModeStateIfChanged();



  // --- Periodic Status Log (overflow-safe) ---
  if (intervalPassed(now, lastStatusLog, STATUS_LOG_INTERVAL)) {
    lastStatusLog = now;
    Serial.printf("📊 [%s] T=%.1f°C(max=%.1f min=%.1f) H=%.1f%% NH3=%.1f HSI=%.1f | Fan=%s Heater=%s Alarm=%s Fogger=%s | WiFi=%s\n",
      stateNames[currentState], temperature, worstCaseMaxTemp, worstCaseMinTemp, humidity, ammonia, currentHSI,
      fanSpeed.c_str(), heaterOn?"ON":"OFF", alarmOn?"ON":"OFF", foggerOn?"ON":"OFF",
      wifiConnected?"OK":"FAIL");
  }

  // NO delay() - pure millis-based loop
  yield();
}
