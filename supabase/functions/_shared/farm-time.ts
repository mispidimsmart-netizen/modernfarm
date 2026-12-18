/** Farm wall-clock helpers. Every FarmEye farm runs on Asia/Dhaka (UTC+6). */
export const FARM_TIME_ZONE = 'Asia/Dhaka';

/** Current farm time as "HH:MM" (24h), independent of the server's timezone. */
export function farmTimeHHMM(now: Date = new Date()): string {
  const parts = new Intl.DateTimeFormat('en-GB', {
    timeZone: FARM_TIME_ZONE,
    hour: '2-digit',
    minute: '2-digit',
    hourCycle: 'h23',
  }).formatToParts(now);
  const hh = parts.find((p) => p.type === 'hour')?.value ?? '00';
  const mm = parts.find((p) => p.type === 'minute')?.value ?? '00';
  return `${hh}:${mm}`;
}

/**
 * Quiet-hours window check in farm time. `start`/`end` are "HH:MM" or
 * "HH:MM:SS"; a window whose start is after its end wraps past midnight.
 */
export function isInQuietHours(
  start?: string | null,
  end?: string | null,
  now: Date = new Date(),
): boolean {
  if (!start || !end) return false;
  const s = start.slice(0, 5);
  const e = end.slice(0, 5);
  const cur = farmTimeHHMM(now);
  if (s <= e) return cur >= s && cur <= e;
  return cur >= s || cur <= e;
}
