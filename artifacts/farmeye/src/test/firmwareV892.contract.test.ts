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
  const start = src.lastIndexOf(signature);
  expect(start, signature).toBeGreaterThan(-1);
  const end = src.indexOf('\n}\n', start);
  return src.slice(start, end);
}

describe('v8.9.2 firmware — shipped copies', () => {
  it('both copies of the sketch and the header are byte-identical', () => {
    expect(repoIno).toBe(ino);
    expect(repoHdr).toBe(hdr);
  });

  it('reports version 8.9.2', () => {
    expect(ino.match(/FIRMWARE_VERSION\s*=\s*"([^"]+)"/)?.[1]).toBe('8.9.2-manual-absolute');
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
