import { afterAll, beforeAll, describe, expect, it } from 'vitest';
import { mkdtempSync, readFileSync, rmSync, writeFileSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { resolve } from 'node:path';
import { execFileSync } from 'node:child_process';

// Execute the shipped C++ arbiter with fake GPIO/time, not a JS reimplementation.
const firmwareDir = resolve(__dirname, '../../public');
const ino = readFileSync(resolve(firmwareDir, 'esp32-industrial.ino'), 'utf8');
let dir: string;
beforeAll(() => {
  dir = mkdtempSync(resolve(tmpdir(), 'farmeye-safety-'));
  writeFileSync(resolve(dir, 'Preferences.h'), `
class Preferences { public:
  void begin(const char*, bool) {} void end() {}
  int getInt(const char*, int value) { return value; }
  void putInt(const char*, int) {}
};
`);
  writeFileSync(resolve(dir, 'test.cpp'), `
#include <cmath>
#include <string>
#include <algorithm>
#include <cassert>
using std::isnan; using std::max; using std::min;
class String : public std::string { public:
  using std::string::string;
  String(const std::string &s): std::string(s) {}
  String(int v): std::string(std::to_string(v)) {}
  String(float v, int): std::string(std::to_string(v)) {}
};
struct SerialStub {
  template<class T> void println(T) {}
  template<class... T> void printf(const char*, T...) {}
} Serial;
unsigned long clockMs = 1000;
unsigned long millis() { return clockMs; }
void esp_task_wdt_reset() {}
int pins[40];
void digitalWrite(int pin, int value) { pins[pin] = value; }
float constrain(float v, float lo, float hi) { return max(lo, min(v, hi)); }
#define F(s) s
#define LOW 0
#define HIGH 1
#define SAFETY_ENGINE_SKIP_WDT_INIT 1
#include "esp32-safety-engine.h"
int main(int argc, char **argv) {
  std::fill(pins, pins + 40, HIGH);
  SafetyEngine engine;
  engine.begin(25, 14, 13);
  engine.setFullSafetyEnabled(false);
  clockMs += 600;
  std::string test = argv[1];
  if (test == "below") {
    auto r = engine.arbiterTick(39, 99, 100, true, false, true, NAN, false);
    assert(!r.safetyActive && !r.forceHeaterOff && !r.forceHeaterOn);
    assert(pins[25] == HIGH && pins[14] == HIGH && pins[13] == HIGH);
    assert(engine.isHeaterAllowed());
  } else if (test == "floor") {
    auto r = engine.arbiterTick(42, 70, 0, true, false, true, NAN, false);
    assert(r.forceFanOn && !r.forceHeaterOff && !r.forceHeaterOn);
    assert(pins[25] == LOW && pins[13] == LOW && pins[14] == HIGH);
  } else if (test == "cold_missing") {
    auto r = engine.arbiterTick(10, 70, 100, false, false, true, NAN, false);
    assert(!r.safetyActive && pins[25] == HIGH && pins[14] == HIGH);
  } else if (test == "dual") {
    auto r = engine.arbiterTick(NAN, 70, 0, false, false, false, 43, true);
    assert(r.forceFanOn && pins[25] == LOW && pins[13] == LOW);
  } else if (test == "hysteresis") {
    assert(safetyHardFloorNext(false, 42, NAN, false));
    assert(safetyHardFloorNext(true, 41, NAN, false));
    assert(!safetyHardFloorNext(true, 40, NAN, false));
    assert(safetyHardFloorNext(true, NAN, NAN, false));
  } else if (test == "manual") {
    engine.setManualAbsolute(true);
    engine.arbiterTick(43, 70, 0, true, false, false, NAN, false);
    assert(pins[25] == HIGH && pins[14] == HIGH);
  } else if (test == "reenable") {
    engine.setFullSafetyEnabled(true);
    auto r = engine.arbiterTick(39, 70, 0, true, false, true, NAN, false);
    assert(r.forceFanOn && r.forceHeaterOff);
    assert(pins[25] == LOW && pins[14] == HIGH);
  } else if (test == "ota") {
    assert(!engine.otaSafetyCheck(39, false));
    assert(pins[25] == HIGH && pins[14] == HIGH);
    assert(engine.otaSafetyCheck(42, true));
    assert(pins[25] == LOW && pins[13] == LOW && pins[14] == HIGH);
  } else { return 2; }
}
`);
  execFileSync('g++', ['-std=c++17', '-I', dir, '-I', firmwareDir,
    resolve(dir, 'test.cpp'), '-o', resolve(dir, 'test')]);
});
afterAll(() => { if (dir) rmSync(dir, { recursive: true, force: true }); });

describe('AUTO safety OFF — only 42°C fan + alarm', () => {
  for (const [scenario, rule] of [
    ['below', 'ignores 39°C, high humidity, NH3 and boot heater lockout'],
    ['floor', 'at 42°C forces fan and alarm without changing heater'],
    ['cold_missing', 'does not force relays for cold or missing sensors'],
    ['dual', 'uses a valid hot secondary even with a missing primary'],
    ['hysteresis', 'holds protection until 40°C and during missing readings'],
    ['manual', 'never takes over operator relays in MANUAL'],
    ['reenable', 'restores full AUTO invariants when re-enabled'],
    ['ota', 'uses the same 42°C policy during OTA'],
  ]) {
    it(rule, () => {
      expect(() => execFileSync(resolve(dir, 'test'), [scenario])).not.toThrow();
    });
  }

  it('skips sensor automation but retains lighting schedules in the OFF branch', () => {
    const start = ino.indexOf('  if (!safetyEngineEnabled) {', ino.indexOf('void automationEngineTick() {'));
    const branch = ino.slice(start, ino.indexOf('\n  floorOwned = false;', start));
    expect(branch).toContain('controlLighting();');
    expect(branch).toContain('return;');
    expect(branch).not.toContain('requestHeater(');
    expect(ino).toContain('if (!safetyEngineEnabled && !manualAbsolute()) return;');
  });

  it('does not store refused commands as applied', () => {
    expect(ino).toContain('if (cmdApplied) recordAppliedCommand(cri);');
  });

  it('keeps a refusal terminal when its failure ACK was lost', () => {
    expect(ino).toContain('else if (cri.length() > 0) recordAppliedCommand(String("!") + cri);');
    const replay = ino.indexOf('isCommandAlreadyApplied(String("!") + cri)');
    expect(replay).toBeGreaterThan(-1);
    expect(ino.slice(replay, replay + 260)).toContain('sendCommandAck(id, lease, false, "safety_arbiter_rejected");');
    // The refusal check runs before the "already applied" success replay.
    expect(replay).toBeLessThan(ino.indexOf('if (cri.length() > 0 && isCommandAlreadyApplied(cri))'));
  });

  it('skips the power-recovery purge while the safety engine is OFF', () => {
    const start = ino.indexOf('void startPowerRecoveryPurge(unsigned long outageDuration) {');
    const body = ino.slice(start, ino.indexOf('purgeActive = true;', start));
    expect(body).toContain('if (!safetyEngineEnabled) {');
    expect(body).toContain('return;');
  });

  it('restores the latest accepted operator choice when the 42°C floor releases', () => {
    expect(ino).toContain('if (floorOwned) { floorFanIntent = value; floorSpeedIntent = relayTarget.fanSpeed; }');
    expect(ino).toContain('if (floorOwned) floorAlarmIntent = value;');
    expect(ino).not.toContain('static bool floorOwned');
  });

  it('closes the setup hotspot only once the new WiFi is confirmed', () => {
    expect(ino).toContain('if (wifiPortalActive) stopWifiPortal("new_wifi_confirmed");');
  });
});