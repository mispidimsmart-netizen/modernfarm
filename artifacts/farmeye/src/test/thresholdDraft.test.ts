import { describe, it, expect } from 'vitest';
import {
  changedThresholds,
  draftFromSettings,
  isThresholdDraftDirty,
  validateThresholdDraft,
} from '@/lib/thresholdDraft';

const saved = { temperature_max: 32, temperature_min: 18, ammonia_max: 25, humidity_max: 80, humidity_min: 40 };

describe('threshold draft', () => {
  it('starts clean from the saved settings', () => {
    const draft = draftFromSettings(saved);
    expect(draft).toEqual({ temperature_max: '32', ammonia_max: '25', humidity_max: '80' });
    expect(isThresholdDraftDirty(draft, saved)).toBe(false);
    expect(changedThresholds(draft, saved)).toEqual({});
  });

  it('half-typed values are dirty but invalid, so they can never be saved', () => {
    // Typing "28" over "32": the field passes through "" and "2".
    for (const partial of ['', '2']) {
      const draft = { ...draftFromSettings(saved), temperature_max: partial };
      expect(isThresholdDraftDirty(draft, saved)).toBe(true);
      expect(validateThresholdDraft(draft, saved).temperature_max).toBeDefined();
    }
    const done = { ...draftFromSettings(saved), temperature_max: '28' };
    expect(validateThresholdDraft(done, saved)).toEqual({});
    expect(changedThresholds(done, saved)).toEqual({ temperature_max: 28 });
  });

  it('rejects values outside the allowed range', () => {
    const draft = { temperature_max: '60', ammonia_max: '0', humidity_max: '120' };
    const errors = validateThresholdDraft(draft, saved);
    expect(errors.temperature_max?.code).toBe('out_of_range');
    expect(errors.ammonia_max?.code).toBe('out_of_range');
    expect(errors.humidity_max?.code).toBe('out_of_range');
  });

  it('requires the maximum to stay above the configured minimum', () => {
    const draft = { ...draftFromSettings(saved), temperature_max: '18', humidity_max: '35' };
    const errors = validateThresholdDraft(draft, saved);
    expect(errors.temperature_max?.code).toBe('not_above_min');
    expect(errors.humidity_max?.code).toBe('not_above_min');
    expect(validateThresholdDraft({ ...draft, temperature_max: '19', humidity_max: '41' }, saved)).toEqual({});
    // Same margins as the database rule: +0.5 °C and +1 %.
    const near = validateThresholdDraft({ ...draft, temperature_max: '18.3', humidity_max: '40.5' }, saved);
    expect(near.temperature_max?.code).toBe('not_above_min');
    expect(near.humidity_max?.code).toBe('not_above_min');
    expect(validateThresholdDraft({ ...draft, temperature_max: '18.5', humidity_max: '41' }, saved)).toEqual({});
  });

  it('only sends the fields that changed', () => {
    const draft = { ...draftFromSettings(saved), ammonia_max: '20' };
    expect(changedThresholds(draft, saved)).toEqual({ ammonia_max: 20 });
  });
});
