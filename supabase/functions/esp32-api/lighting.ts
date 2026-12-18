/**
 * Lighting schedule evaluation.
 *
 * Converts a stored `lighting_schedule` row into the brightness the shed
 * should be at right now, including eased fade-in / fade-out ramps. Pure and
 * time-dependent only through `new Date()`.
 */

import { farmTimeHHMM } from '../_shared/farm-time.ts';

export type LightingPhase = 'off' | 'on' | 'manual' | 'fade-in' | 'fade-out';

/** Ease-in-out quadratic — smooth ramp with no abrupt steps at the edges. */
const easeInOutQuad = (t: number): number =>
  (t < 0.5 ? 2 * t * t : 1 - Math.pow(-2 * t + 2, 2) / 2);

/**
 * Calculate current brightness (%) and phase from a lighting schedule row.
 * Evaluates against Bangladesh farm local time (Asia/Dhaka UTC+6) and handles
 * overnight schedules cleanly.
 * Returns `{ brightness: 0, phase: 'off' }` when no schedule is configured.
 */
// deno-lint-ignore no-explicit-any
export function calculateCurrentBrightness(schedule: any): { brightness: number; phase: LightingPhase } {
  if (!schedule) {
    return { brightness: 0, phase: 'off' };
  }

  const [nowH, nowM] = farmTimeHHMM(new Date()).split(':').map(Number);
  const currentMinutes = (nowH || 0) * 60 + (nowM || 0);

  // Times are stored as "HH:MM:SS" or "HH:MM".
  const startTime = schedule.start_time?.toString() || '05:00:00';
  const endTime = schedule.end_time?.toString() || '21:00:00';

  const [startH, startM] = startTime.split(':').map(Number);
  const [endH, endM] = endTime.split(':').map(Number);

  const startMinutes = startH * 60 + (startM || 0);
  const endMinutes = endH * 60 + (endM || 0);

  const fadeInMinutes = Math.max(1, schedule.fade_in_minutes || 30);
  const fadeOutMinutes = Math.max(1, schedule.fade_out_minutes || 30);
  const minBrightness = schedule.min_brightness || 0;
  const maxBrightness = schedule.max_brightness || 100;
  const gradualEnabled = schedule.gradual_enabled !== false;

  // Manual override wins over the schedule.
  if (schedule.manual_override) {
    return { brightness: maxBrightness, phase: 'manual' };
  }

  // Normalize relative to startMinutes so overnight windows (end < start) work cleanly.
  const totalWindow = endMinutes >= startMinutes
    ? endMinutes - startMinutes
    : (1440 - startMinutes) + endMinutes;
  const elapsed = (currentMinutes - startMinutes + 1440) % 1440;
  const isActive = totalWindow > 0 && elapsed < totalWindow;

  // Gradual disabled → simple ON/OFF.
  if (!gradualEnabled) {
    return {
      brightness: isActive ? maxBrightness : minBrightness,
      phase: isActive ? 'on' : 'off',
    };
  }

  if (!isActive) {
    return { brightness: minBrightness, phase: 'off' };
  }

  if (elapsed < fadeInMinutes) {
    const progress = elapsed / fadeInMinutes;
    const brightness = Math.round(minBrightness + (maxBrightness - minBrightness) * easeInOutQuad(progress));
    return { brightness, phase: 'fade-in' };
  }

  const fadeOutStartElapsed = Math.max(fadeInMinutes, totalWindow - fadeOutMinutes);
  if (elapsed < fadeOutStartElapsed) {
    return { brightness: maxBrightness, phase: 'on' };
  }

  const progress = (elapsed - fadeOutStartElapsed) / fadeOutMinutes;
  const brightness = Math.round(maxBrightness - (maxBrightness - minBrightness) * easeInOutQuad(progress));
  return { brightness, phase: 'fade-out' };
}
