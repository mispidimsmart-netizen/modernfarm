/**
 * Command ACK & rejection classification — PURE (no React / network).
 *
 * The ESP32 acknowledges commands with either `executed = true` or
 * `failed_at != null` + `failure_reason` (e.g. `safety_arbiter_rejected`).
 * Detecting rejection during polling lets the UI inform the farmer immediately
 * instead of spinning for 30 seconds and claiming a generic timeout.
 */

export type CommandPollOutcome =
  | { kind: 'pending' }
  | { kind: 'executed' }
  | { kind: 'rejected'; reason: string | null; isSafetyArbiter: boolean };

export interface CommandRowSnapshot {
  executed?: boolean | null;
  failed_at?: string | null;
  failure_reason?: string | null;
}

export function classifyCommandRow(
  row: CommandRowSnapshot | null | undefined,
): CommandPollOutcome {
  if (row?.executed) return { kind: 'executed' };
  if (row?.failed_at) {
    const reason = row.failure_reason ?? null;
    return {
      kind: 'rejected',
      reason,
      isSafetyArbiter: reason === 'safety_arbiter_rejected',
    };
  }
  return { kind: 'pending' };
}

export function formatCommandRejectionMessage(
  deviceName: { bn: string; en: string },
  reason: string | null,
  language: string,
): { title: string; allowRetry: boolean } {
  const isBn = language === 'bn';
  if (reason === 'safety_arbiter_rejected') {
    return {
      title: isBn
        ? `🛡️ ${deviceName.bn}: বোর্ডের সেফটি সুরক্ষা কমান্ডটি বাতিল করেছে (অতিরিক্ত তাপমাত্রা/বিপদ সক্রিয়)।`
        : `🛡️ ${deviceName.en}: rejected by board safety protection (danger or 42°C hard floor active).`,
      allowRetry: false,
    };
  }
  return {
    title: isBn
      ? `⚠️ ${deviceName.bn}: বোর্ড কমান্ডটি গ্রহণ করেনি${reason ? ` (${reason})` : ''}।`
      : `⚠️ ${deviceName.en}: command rejected by board${reason ? ` (${reason})` : ''}.`,
    allowRetry: true,
  };
}
