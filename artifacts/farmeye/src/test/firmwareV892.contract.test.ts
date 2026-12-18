/**
 * v8.9.2 firmware fixes — source-level contract on the shipped v8 sketch and
 * safety-engine header, plus the code generator's string escaping.
 */
import { describe, it, expect } from 'vitest';
import { readFileSync } from 'node:fs';
import { resolve } from 'node:path';
import { buildV8Firmware, type BuildOptions } from '@/components/device/codegen/firmwareBuilder';

const root = resolve(__dirname, '../..');
const ino = readFileSync(resolve(root, 'public/esp32-industrial.ino'), 'utf8');
const hdr = readFileSync(resolve(root, 'public/esp32-safety-engine.h'), 'utf8');
const repoIno = readFileSync(resolve(root, '../../public/esp32-industrial.ino'), 'utf8');
const repoHdr = readFileSync(resolve(root, '../../public/esp32-safety-engine.h'), 'utf8');

/** Body of a top-level function, from its definition to the next top-level `}`. */
function fnBody(src: string, signature: string): string {
  const norm = src.replace(/\r\n/g, '\n');
  const start = norm.lastIndexOf(signature);
  expect(start, signature).toBeGreaterThan(-1);
  const end = norm.indexOf('\n}\n', start);
  return norm.slice(start, end);
}

describe('v8.9.2 firmware — shipped copies', () => {
  it('both copies of the sketch and the header are byte-identical', () => {
    expect(repoIno).toBe(ino);
    expect(repoHdr).toBe(hdr);
  });

  it('reports version 8.9.3', () => {
    expect(ino.match(/FIRMWARE_VERSION\s*=\s*"([^"]+)"/)?.[1]).toBe('8.9.3-manual-absolute');
  });
});

describe('v8.9.2 firmware — thermal model timestamp', () => {
  it('keeps the model timestamp as an integer, not a float', () => {
    expect(hdr).toMatch(/unsigned long lastModelUpdate;/);
    expect(hdr).not.toMatch(/float\s+lastModelUpdate/);
    expect(hdr).not.toContain('(unsigned long)thermalModel.lastModelUpdate');
  });
});

describe('v8.9.2 firmware — per-relay protection', () => {
  const timers = [
    'lastFanChangeTime', 'lastHeaterChangeTime', 'lastFoggerChangeTime', 'lastAlarmChangeTime',
    'lastCircChangeTime', 'lastCeilingChangeTime', 'lastSprinklerChangeTime',
  ];

  it('has no shared relay timer left', () => {
    expect(ino).not.toContain('lastRelayChangeTime');
  });

  it('each relay is gated by, and stamps, its own timer', () => {
    const body = fnBody(ino, 'void relayManagerApply() {');
    for (const t of timers) {
      expect(body, t).toContain(`relayCooldownOver(now, ${t},`);
      expect(body, t).toContain(`${t} = now;`);
    }
  });

  it('lets a finished fogger spray or min-vent cycle switch off inside 60s', () => {
    const body = fnBody(ino, 'void relayManagerApply() {');
    expect(body).toContain('foggerSettings.onSeconds * 1000UL');
    expect(body).toContain('minVentSettings.cycleSeconds * 1000UL');
  });

  it('safety, emergency and manual states still bypass the cooldown', () => {
    const body = fnBody(ino, 'void relayManagerApply() {');
    expect(body).toContain('bool bypassAll = safetyBypass || manualCommandPending || localManualOverride;');
  });
});

describe('v8.9.2 firmware — offline buffer after reboot', () => {
  it('never restores a record count for records that were only in RAM', () => {
    const body = fnBody(ino, 'void offlineBufferRestore() {');
    expect(body).not.toMatch(/offlineBufCount\s*=\s*saved/);
    expect(body).toMatch(/offlineBufCount = 0;/);
    expect(body).toContain('preferences.putUInt("count", 0);');
  });

  it('does not save a count while buffering', () => {
    expect(fnBody(ino, 'void offlineBufferStore() {')).not.toContain('putUInt');
  });
});

describe('v8.9.2 firmware — OTA health gate and loop blocking', () => {
  it('does not roll back just because failsafe has not cleared at 60s', () => {
    const body = fnBody(ino, 'void markHealthyBootIfReady() {');
    expect(body).toContain('consecutiveSuccessfulSyncs >= 1');
    expect(body).toContain('if (bootElapsed < OTA_HEALTHY_BOOT_MAX_MS) return;');
    expect(body.indexOf('OTA_HEALTHY_BOOT_MAX_MS')).toBeLessThan(
      body.indexOf('esp_ota_mark_app_invalid_rollback_and_reboot'),
    );
  });

  it('reads each DHT once without a busy-wait', () => {
    for (const sig of ['float readSingleDHTTemp(DHT &sensor) {', 'float readSingleDHTHum(DHT &sensor) {']) {
      const body = fnBody(ino, sig);
      expect(body).not.toContain('while');
      expect(body).not.toContain('for (');
    }
  });

  it('configures the watchdog exactly once', () => {
    expect(ino.match(/esp_task_wdt_init\(/g)?.length).toBe(1);
    expect(ino).toContain('#define SAFETY_ENGINE_SKIP_WDT_INIT 1');
    expect(ino.indexOf('#define SAFETY_ENGINE_SKIP_WDT_INIT')).toBeLessThan(
      ino.indexOf('#include "esp32-safety-engine.h"'),
    );
    expect(hdr).toContain('#ifndef SAFETY_ENGINE_SKIP_WDT_INIT');
  });

  it('sync and command polling share one bounded TLS connection', () => {
    for (const sig of ['void syncWithCloud() {', 'void checkCommands() {']) {
      const body = fnBody(ino, sig);
      expect(body).toContain('cloudHttpBegin(url, CLOUD_RESPONSE_TIMEOUT_MS)');
      expect(body).not.toMatch(/^\s*HTTPClient \w+;/m);
    }
    const begin = fnBody(ino, 'bool cloudHttpBegin(');
    expect(begin).toContain('setHandshakeTimeout');
    expect(begin).toContain('setConnectTimeout');
  });
});

describe('v8.9.2 firmware — command result reporting', () => {
  const body = fnBody(ino, 'void checkCommands() {');

  it('sets a per-device override only after the relay command was accepted', () => {
    const flags = [
      ['"fan"', 'fanManualOverride = true'],
      ['"heater"', 'heaterManualOverride = true'],
      ['"fogger"', 'foggerManualOverride = true'],
      ['"circulation_fan"', 'circulationFanManualOverride = true'],
      ['"ceiling_fan"', 'ceilingFanManualOverride = true'],
      ['"sprinkler"', 'sprinklerManualOverride = true'],
    ];
    for (const [type, flag] of flags) {
      const apply = body.indexOf(`cmdApplied = forceApplyManualRelay(${type}, value);`);
      expect(apply, type).toBeGreaterThan(-1);
      expect(body.indexOf(flag), flag).toBeGreaterThan(apply);
    }
  });

  it('reports a refused command as failed with the reason', () => {
    expect(body).toContain(
      'sendCommandAck(id, lease, cmdApplied, cmdApplied ? "" : "safety_arbiter_rejected");',
    );
    const refuse = fnBody(ino, 'bool forceApplyManualRelay(String type, bool value) {');
    expect(refuse.match(/return false;/g)?.length).toBe(3);
  });
});

describe('v8.9.2 firmware — /config ammonia and WiFi setup page', () => {
  it('maps ammonia_max to the fan threshold everywhere', () => {
    expect(ino).not.toMatch(/rules\.ammoniaAlarm\s*=\s*\w+\["ammonia_max"\]/);
    expect(ino.match(/rules\.ammoniaFan = \w+\["ammonia_max"\];/g)?.length).toBe(2);
  });

  it('escapes network names before putting them in the setup page', () => {
    expect(ino).toContain('htmlEscape(WiFi.SSID(i))');
    expect(ino).toContain('htmlEscape(ssid)');
  });

  it('keeps a hotspot opened by double reset open while WiFi is connected', () => {
    expect(fnBody(ino, 'void wifiPortalTick() {')).toContain(
      'if (!wifiPortalUserRequested && wifiConnected &&',
    );
  });
});

describe('v8 code generator — C++ string escaping', () => {
  const template = `
const char* WIFI_SSID     = "YOUR_WIFI_SSID";
const char* WIFI_PASSWORD  = "YOUR_WIFI_PASSWORD";
const char* DEVICE_TOKEN   = "YOUR_DEVICE_TOKEN";
const char* SHED_ID        = "YOUR_SHED_ID";
const char* SHED_NAME      = "Shed";
const char* FARM_ID        = "YOUR_FARM_ID";
`;
  const opts: BuildOptions = {
    ssid: 'Farm "A" \\ net',
    password: 'p"a\\ss$&$1',
    deviceToken: 'tok',
    shedId: 'shed_1',
    shedName: 'শেড "১"',
    farmId: 'farm_1',
    farmType: 'layer',
    firmwareMode: 'hardcoded',
    includeSafetyEngine: true,
    generatedAt: '2026-01-01T00:00:00.000Z',
  };

  it('escapes quotes and backslashes in WiFi name, password and shed name', () => {
    const out = buildV8Firmware(template, opts);
    expect(out).toContain('const char* WIFI_SSID     = "Farm \\"A\\" \\\\ net";');
    expect(out).toContain('const char* WIFI_PASSWORD  = "p\\"a\\\\ss$&$1";');
    expect(out).toContain('const char* SHED_NAME      = "শেড \\"১\\"";');
  });
});

describe('v8.9.3 firmware — mode leaks, dual-NAN floor, forensic TLS, physical button sync', () => {
  const inoLf = ino.replace(/\r\n/g, '\n');
  const tickBody = fnBody(ino, 'void automationEngineTick() {');

  it('resets floorOwned inside MANUAL and keeps sirenForced at module scope', () => {
    expect(inoLf).toContain('bool sirenForced = false, snapAlarm = false;');
    const manualBranch = tickBody.slice(
      tickBody.indexOf('if (localManualOverride) {'),
      tickBody.indexOf('if (!safetyEngineEnabled) {'),
    );
    expect(manualBranch).toContain('floorOwned = false;');
    expect(manualBranch).not.toContain('static bool sirenForced');
    expect(tickBody).toContain('if (sirenForced) {\n    requestAlarm(snapAlarm);\n    sirenForced = false;\n  }');
  });

  it('clears worstCaseTempFresh when both DHT reads return NAN and gates hard floor / arbiter', () => {
    const readTempBody = fnBody(ino, 'float readTempFiltered() {');
    expect(readTempBody).toContain('worstCaseTempFresh = false;\n  return NAN;');
    expect(tickBody).toContain('bool floorT2Ok = dht2Available && worstCaseTempFresh;');
    expect(inoLf).toContain('bool arbiterAltOk = dht2Available && worstCaseTempFresh;');
    expect(inoLf).toContain('bool postArbiterAltOk = dht2Available && worstCaseTempFresh;');
  });

  it('syncs physical button (GPIO 32) mode toggles to the cloud and protects against premature overwrite', () => {
    expect(inoLf).toContain('bool localModeChangePending = false;');
    expect(inoLf).toContain('preferences.putBool("mode_dirty", localModeChangePending);');
    expect(inoLf).toContain('doc["mode_change_source"] = "physical_button";');
    expect(inoLf).toContain('doc["requested_automation_mode"] = localManualOverride ? "MANUAL" : "AUTO";');
    expect(inoLf).toContain('if (!localModeChangePending && doc.containsKey("mode"))');

    const cloudRespBody = fnBody(ino, 'void handleCloudResponse(String response) {');
    expect(cloudRespBody).toContain('if (localModeChangePending)');
    expect(cloudRespBody).toContain('localModeChangePending = false;');
  });

  it('routes recordForensicEntry through shared bounded cloudHttpBegin', () => {
    const body = fnBody(ino, 'void recordForensicEntry(String eventType, String eventDetail) {');
    expect(body).toContain('if (!cloudHttpBegin(url, 3000)) return;');
    expect(body).not.toMatch(/^\s*HTTPClient http;/m);
  });

  it('routes remaining cloud endpoints through cloudHttpBegin and signs OTA boot reports', () => {
    for (const sig of [
      'void fetchConfig() {',
      'void flushOtaTerminalReport() {',
      'void checkOTAUpdate() {',
      'void offlineBufferSync() {',
      'void callBackendSafetyEngine() {',
    ]) {
      const body = fnBody(ino, sig);
      expect(body, sig).toContain('cloudHttpBegin(url, CLOUD_RESPONSE_TIMEOUT_MS)');
      expect(body, sig).not.toMatch(/^\s*HTTPClient http;/m);
    }
    const bootReport = fnBody(ino, 'void flushOtaTerminalReport() {');
    expect(bootReport).toContain('attachSignature(http, payload);');
  });

  it('handles manual_override commands and rejects unknown commands with unknown_command', () => {
    const body = fnBody(ino, 'void checkCommands() {');
    expect(body).toContain('type == "stop_automation" || type == "manual_override"');
    expect(body).toContain('sendCommandAck(id, lease, false, "unknown_command");');
  });

  it('auto-detects the ZMPT101B power sensor before raising power failure alerts', () => {
    expect(inoLf).toContain('bool detectPowerSensor() {');
    const checkPower = fnBody(ino, 'bool checkPowerFailure() {');
    expect(checkPower).toContain('if (!powerSenseAvailable)');
    const setupBody = fnBody(ino, 'void setup() {');
    expect(setupBody).toContain('powerSenseAvailable = detectPowerSensor();');
  });

  it('hardens ISR concurrency, DHT2 disconnect expiry, button debounce, and bounded OTA TLS', () => {
    expect(inoLf).toContain('portMUX_TYPE waterMux = portMUX_INITIALIZER_UNLOCKED;');
    expect(inoLf).toContain('dht2FailCount');
    expect(inoLf).toContain('btnHandled');
    expect(inoLf).toContain('WiFiClientSecure otaTls;');
    expect(inoLf).toContain('safetyHardFloorNext(');
    expect(hdr).toContain('6.0f');
  });
});

describe('v8.9.3 zero-defect hardening contracts', () => {
  const inoLf = ino.replace(/\r\n/g, '\n');

  it('enforces 20s WDT, forceAlarmOn, HEATER_COOLDOWN_SEC in arbiterTick, and broiler gating', () => {
    expect(hdr).toContain('#define WDT_TIMEOUT_SEC              20');
    expect(hdr).toContain('bool forceAlarmOn;');
    expect(hdr).toContain('void setBroilerMode(bool isBroiler)');
    const setFullSafetyBody = fnBody(hdr, 'void setFullSafetyEnabled(bool enabled) {');
    expect(setFullSafetyBody).toContain(
      'lastResult = {false, false, false, false, false, false, false, false, "NORMAL"};',
    );
    const arbiterBody = fnBody(hdr, 'SafetyArbiterResult arbiterTick(');
    expect(arbiterBody).toContain('HEATER_COOLDOWN_SEC * 1000UL');
    expect(arbiterBody).toContain('result.forceAlarmOn = true;');
  });

  it('wires independent rolling sensor indices, 64-bit settingsVersion, and placeholder/OTA/broiler guards', () => {
    expect(inoLf).toContain('int tempRollingIdx = 0, tempRollingCount = 0;');
    expect(inoLf).toContain('int humRollingIdx = 0, humRollingCount = 0;');
    expect(inoLf).toContain('int64_t cachedSettingsVersion = 0;');
    expect(inoLf).toContain('safetyEngine.setBroilerMode(isBroiler());');
    expect(inoLf).toContain('safetyEngine.otaSafetyCheck(otaCachedHot, otaCachedOk, otaCachedCold)');
    expect(hdr).toContain('float coldTemp = NAN');
    const bootValBody = fnBody(ino, 'void validateBootPartition() {');
    expect(bootValBody).toContain('activeDeviceToken != "YOUR_DEVICE_TOKEN"');
  });

  it('handles ota_check commands and avoids (float)NAN JSON serialization', () => {
    const checkBody = fnBody(ino, 'void checkCommands() {');
    expect(checkBody).toContain('type == "ota_check"');
    expect(inoLf).not.toContain('(float)NAN');
  });
});
