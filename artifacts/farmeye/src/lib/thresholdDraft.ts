/**
 * Threshold form logic for the Automation page — PURE (no React).
 *
 * The inputs used to save on every keystroke, so typing "28" over "32"
 * briefly stored 3 (and 0 when the field was cleared) in farm_settings — and
 * the board acts on those values. Edits now live in a local draft that is
 * validated as a whole and saved only on an explicit Save.
 */

export type ThresholdField = 'temperature_max' | 'ammonia_max' | 'humidity_max';

export type ThresholdDraft = Record<ThresholdField, string>;

export interface ThresholdSource {
  temperature_max?: number | string | null;
  temperature_min?: number | string | null;
  ammonia_max?: number | string | null;
  humidity_max?: number | string | null;
  humidity_min?: number | string | null;
}

export const THRESHOLD_DEFAULTS: Record<ThresholdField, number> = {
  temperature_max: 32,
  ammonia_max: 25,
  humidity_max: 80,
};

/** Allowed range per field (inclusive). */
export const THRESHOLD_LIMITS: Record<ThresholdField, { min: number; max: number }> = {
  temperature_max: { min: 15, max: 45 },
  ammonia_max: { min: 5, max: 100 },
  humidity_max: { min: 30, max: 100 },
};

export type ThresholdErrorCode = 'required' | 'out_of_range' | 'not_above_min';

export interface ThresholdError {
  code: ThresholdErrorCode;
  bn: string;
  en: string;
}

const num = (v: unknown): number | null => {
  if (v === null || v === undefined || v === '') return null;
  const n = typeof v === 'number' ? v : Number(String(v).trim());
  return Number.isFinite(n) ? n : null;
};

export function draftFromSettings(settings: ThresholdSource | null | undefined): ThresholdDraft {
  const pick = (f: ThresholdField) => String(num(settings?.[f]) ?? THRESHOLD_DEFAULTS[f]);
  return {
    temperature_max: pick('temperature_max'),
    ammonia_max: pick('ammonia_max'),
    humidity_max: pick('humidity_max'),
  };
}

export function validateThresholdDraft(
  draft: ThresholdDraft,
  settings: ThresholdSource | null | undefined,
): Partial<Record<ThresholdField, ThresholdError>> {
  const errors: Partial<Record<ThresholdField, ThresholdError>> = {};
  (Object.keys(THRESHOLD_LIMITS) as ThresholdField[]).forEach((field) => {
    const value = num(draft[field]);
    const { min, max } = THRESHOLD_LIMITS[field];
    if (value === null) {
      errors[field] = { code: 'required', bn: 'একটি সংখ্যা লিখুন', en: 'Enter a number' };
    } else if (value < min || value > max) {
      errors[field] = {
        code: 'out_of_range',
        bn: `${min} থেকে ${max}-এর মধ্যে হতে হবে`,
        en: `Must be between ${min} and ${max}`,
      };
    }
  });

  // Cross-field: a maximum must stay above the farm's configured minimum.
  // The margins mirror the database rule (max ≥ min + 0.5 °C / + 1 %).
  const crossCheck = (field: ThresholdField, minValue: unknown, margin: number) => {
    const value = num(draft[field]);
    const lower = num(minValue);
    if (errors[field] || value === null || lower === null) return;
    if (value < lower + margin) {
      errors[field] = {
        code: 'not_above_min',
        bn: `কমপক্ষে ${lower + margin} হতে হবে (সর্বনিম্ন মান ${lower})`,
        en: `Must be at least ${lower + margin} (minimum is ${lower})`,
      };
    }
  };
  crossCheck('temperature_max', settings?.temperature_min, 0.5);
  crossCheck('humidity_max', settings?.humidity_min, 1);

  return errors;
}

/** Fields whose draft value differs from what is saved. */
export function changedThresholds(
  draft: ThresholdDraft,
  settings: ThresholdSource | null | undefined,
): Partial<Record<ThresholdField, number>> {
  const saved = draftFromSettings(settings);
  const out: Partial<Record<ThresholdField, number>> = {};
  (Object.keys(saved) as ThresholdField[]).forEach((field) => {
    const value = num(draft[field]);
    if (value !== null && value !== Number(saved[field])) out[field] = value;
    // An emptied/invalid field also counts as an unsaved edit.
    if (value === null && draft[field] !== saved[field]) out[field] = Number.NaN;
  });
  return out;
}

export function isThresholdDraftDirty(
  draft: ThresholdDraft,
  settings: ThresholdSource | null | undefined,
): boolean {
  return Object.keys(changedThresholds(draft, settings)).length > 0;
}
