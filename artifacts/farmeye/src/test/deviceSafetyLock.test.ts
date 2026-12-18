import { describe, it, expect } from 'vitest';
import { evaluateSafetyLock, COOLING_DEVICES } from '@/lib/deviceSafetyLock';
import { getDeviceColors } from '@/data/deviceColors';

const base = { temperature: 25, ammonia: 10, tempMax: 32, ammoniaMax: 25 };

describe('evaluateSafetyLock in MANUAL mode (manual is absolute)', () => {
  it('never locks a device, however hot or gassy the shed is', () => {
    [...COOLING_DEVICES, 'heater', 'light'].forEach((key) => {
      const r = evaluateSafetyLock({ ...base, deviceKey: key, temperature: 45, ammonia: 80, mode: 'MANUAL' });
      expect(r.isSafetyLocked).toBe(false);
      expect(r.reason).toBeUndefined();
    });
  });

  it('warns that the board only sounds the siren instead of claiming protection', () => {
    const r = evaluateSafetyLock({ ...base, deviceKey: 'fan', temperature: 38, mode: 'MANUAL' });
    expect(r.advisory?.bn).toContain('শুধু সাইরেন বাজবে');
    expect(r.advisory?.bn).not.toContain('সুরক্ষা সক্রিয়');
    expect(r.advisory?.en).toContain('only sounds the siren');
  });

  it('warns even when the safety engine is switched off', () => {
    const r = evaluateSafetyLock({ ...base, deviceKey: 'fan', temperature: 38, engineEnabled: false, mode: 'MANUAL' });
    expect(r.advisory).toBeDefined();
  });

  it('gives no advisory in normal conditions or for unrelated devices', () => {
    expect(evaluateSafetyLock({ ...base, deviceKey: 'fan', mode: 'MANUAL' }).advisory).toBeUndefined();
    expect(evaluateSafetyLock({ ...base, deviceKey: 'light', temperature: 38, mode: 'MANUAL' }).advisory).toBeUndefined();
    expect(evaluateSafetyLock({ ...base, deviceKey: 'fogger', ammonia: 60, mode: 'MANUAL' }).advisory).toBeUndefined();
  });

  it('keeps AUTO behaviour unchanged (explicit or omitted mode)', () => {
    expect(evaluateSafetyLock({ ...base, deviceKey: 'fan', temperature: 38, mode: 'AUTO' }).isSafetyLocked).toBe(true);
    expect(evaluateSafetyLock({ ...base, deviceKey: 'fan', temperature: 38 }).advisory).toBeUndefined();
  });
});

describe('evaluateSafetyLock', () => {
  it('does not lock anything in normal conditions', () => {
    COOLING_DEVICES.forEach((key) => {
      expect(evaluateSafetyLock({ ...base, deviceKey: key }).isSafetyLocked).toBe(false);
    });
  });

  it('locks all cooling devices during heat stress', () => {
    COOLING_DEVICES.forEach((key) => {
      const r = evaluateSafetyLock({ ...base, deviceKey: key, temperature: 38 });
      expect(r.isSafetyLocked).toBe(true);
      expect(r.reason?.en).toContain('Heat stress');
    });
  });

  it('does not lock heater or light during heat stress', () => {
    expect(evaluateSafetyLock({ ...base, deviceKey: 'heater', temperature: 38 }).isSafetyLocked).toBe(false);
    expect(evaluateSafetyLock({ ...base, deviceKey: 'light', temperature: 38 }).isSafetyLocked).toBe(false);
  });

  it('locks only exhaust + circulation fan during gas purge', () => {
    const high = { ...base, ammonia: 40 };
    expect(evaluateSafetyLock({ ...high, deviceKey: 'fan' }).isSafetyLocked).toBe(true);
    expect(evaluateSafetyLock({ ...high, deviceKey: 'circulation_fan' }).isSafetyLocked).toBe(true);
    expect(evaluateSafetyLock({ ...high, deviceKey: 'fogger' }).isSafetyLocked).toBe(false);
    expect(evaluateSafetyLock({ ...high, deviceKey: 'fan' }).reason?.en).toContain('Gas purge');
  });

  it('never locks when the safety engine is disabled', () => {
    const r = evaluateSafetyLock({ ...base, deviceKey: 'fan', temperature: 40, ammonia: 60, engineEnabled: false });
    expect(r.isSafetyLocked).toBe(false);
  });

  it('treats undefined/null engine flag as enabled', () => {
    expect(evaluateSafetyLock({ ...base, deviceKey: 'fan', temperature: 40 }).isSafetyLocked).toBe(true);
    expect(evaluateSafetyLock({ ...base, deviceKey: 'fan', temperature: 40, engineEnabled: null }).isSafetyLocked).toBe(true);
  });

  it('uses strictly-greater-than threshold comparison', () => {
    expect(evaluateSafetyLock({ ...base, deviceKey: 'fan', temperature: 32 }).isSafetyLocked).toBe(false);
    expect(evaluateSafetyLock({ ...base, deviceKey: 'fan', temperature: 32.1 }).isSafetyLocked).toBe(true);
  });

  it('prefers the heat-stress message when both conditions trigger', () => {
    const r = evaluateSafetyLock({ ...base, deviceKey: 'fan', temperature: 40, ammonia: 60 });
    expect(r.reason?.en).toContain('Heat stress');
  });
});

describe('getDeviceColors', () => {
  it('returns a distinct scheme per known device', () => {
    expect(getDeviceColors('heater').activeBg).toBe('bg-orange-500');
    expect(getDeviceColors('circulation_fan').activeBg).toBe('bg-teal-500');
  });

  it('falls back for unknown devices', () => {
    expect(getDeviceColors('unknown').activeBg).toBe('bg-emerald-500');
  });
});
