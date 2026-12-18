/**
 * Numeric firmware version comparison for the legacy `/ota-check` path.
 *
 * Plain string comparison ranks "8.9.10" below "8.9.2". Only the numeric
 * `major.minor.patch` core is ordered here; a suffix such as
 * "-manual-absolute" is ignored on purpose so a build label alone can never
 * make a live board look outdated and trigger an update.
 */
export function parseVersionCore(value: unknown): [number, number, number] | null {
  const m = String(value ?? '').trim().match(/^v?(\d+)\.(\d+)(?:\.(\d+))?(?:[-+].*)?$/i);
  if (!m) return null;
  return [Number(m[1]), Number(m[2]), Number(m[3] ?? 0)];
}

/** -1 / 0 / 1, or null when either side is not a recognisable version. */
export function compareVersionCore(a: unknown, b: unknown): number | null {
  const pa = parseVersionCore(a);
  const pb = parseVersionCore(b);
  if (!pa || !pb) return null;
  for (let i = 0; i < 3; i++) {
    if (pa[i] !== pb[i]) return pa[i] > pb[i] ? 1 : -1;
  }
  return 0;
}

/** True only when both versions parse and `candidate` is numerically newer. */
export function isVersionNewer(candidate: unknown, current: unknown): boolean {
  return compareVersionCore(candidate, current) === 1;
}

/** True when `current` parses and is at least `minimum` (unparseable = not met). */
export function meetsMinimumVersion(current: unknown, minimum: unknown): boolean {
  const c = compareVersionCore(current, minimum);
  return c !== null && c >= 0;
}
