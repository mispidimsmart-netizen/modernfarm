/**
 * Pure safety-lock evaluation for the Control page.
 *
 * AUTO: mirrors the ESP32 hardcoded invariants on the client so the UI never
 * offers a "stop" action the hardware would immediately override.
 * MANUAL (V8.8+): manual is absolute — the board never forces a relay, it only
 * sounds the siren — so nothing is ever "locked". Risky conditions produce an
 * `advisory` instead, which must never block a toggle.
 * Hardware remains the source of truth — this only shapes the UI.
 */

export const COOLING_DEVICES = ['fan', 'circulation_fan', 'ceiling_fan', 'fogger', 'sprinkler'] as const;

export interface SafetyLockInput {
  deviceKey: string;
  temperature: number;
  ammonia: number;
  tempMax: number;
  ammoniaMax: number;
  /** farm_settings.safety_engine_enabled — undefined/null treated as enabled. */
  engineEnabled?: boolean | null;
  /** Control mode. Omitted = AUTO (legacy callers). */
  mode?: 'AUTO' | 'MANUAL';
}

export interface SafetyLockResult {
  isSafetyLocked: boolean;
  reason?: { bn: string; en: string };
  /** MANUAL only: risk warning shown next to the switch; never blocks it. */
  advisory?: { bn: string; en: string };
}

export const MANUAL_RISK_ADVISORY = {
  heat: {
    bn: '⚠️ ঝুঁকিপূর্ণ পরিবেশ: ম্যানুয়াল মোডে বোর্ড স্বয়ংক্রিয়ভাবে ফ্যান চালাবে না — শুধু সাইরেন বাজবে।',
    en: '⚠️ Risky conditions: in manual mode the board will not run fans on its own — it only sounds the siren.',
  },
  gas: {
    bn: '⚠️ অ্যামোনিয়া বেশি: ম্যানুয়াল মোডে বোর্ড স্বয়ংক্রিয়ভাবে ফ্যান চালাবে না — শুধু সাইরেন বাজবে।',
    en: '⚠️ High ammonia: in manual mode the board will not run fans on its own — it only sounds the siren.',
  },
} as const;

export function evaluateSafetyLock({
  deviceKey,
  temperature,
  ammonia,
  tempMax,
  ammoniaMax,
  engineEnabled,
  mode,
}: SafetyLockInput): SafetyLockResult {
  const isCooling = (COOLING_DEVICES as readonly string[]).includes(deviceKey);
  const isVentFan = deviceKey === 'fan' || deviceKey === 'circulation_fan';

  if (mode === 'MANUAL') {
    // The environment is risky whether or not the safety engine is switched
    // on — in MANUAL the operator is the only one who can act on it.
    const heatRisk = temperature > tempMax && isCooling;
    const gasRisk = ammonia > ammoniaMax && isVentFan;
    if (!heatRisk && !gasRisk) return { isSafetyLocked: false };
    return {
      isSafetyLocked: false,
      advisory: heatRisk ? MANUAL_RISK_ADVISORY.heat : MANUAL_RISK_ADVISORY.gas,
    };
  }

  const enabled = engineEnabled !== false;
  const heatActive = enabled && temperature > tempMax;
  const gasActive = enabled && ammonia > ammoniaMax;

  const heatLock = heatActive && isCooling;
  const gasLock = gasActive && isVentFan;

  if (!heatLock && !gasLock) return { isSafetyLocked: false };

  return {
    isSafetyLocked: true,
    reason: heatActive
      ? { bn: '🔥 হিট স্ট্রেস সুরক্ষা সক্রিয় — ঠান্ডা রাখতে চালু থাকবে', en: '🔥 Heat stress protection active — must stay ON to cool' }
      : { bn: '💨 গ্যাস পার্জ সক্রিয় — অ্যামোনিয়া দূর করতে চালু থাকবে', en: '💨 Gas purge active — must stay ON to clear ammonia' },
  };
}
