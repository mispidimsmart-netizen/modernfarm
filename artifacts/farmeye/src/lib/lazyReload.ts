/**
 * What to do when a lazily-loaded page fails to download after its retries.
 * PURE — unit tested in src/test/lazyReload.test.ts.
 *
 *  - offline            → never reload (it would loop forever); show a retry screen
 *  - online, first time → reload once to pick up fresh assets after a deploy
 *  - online, reloaded   → the reload did not help; show the retry screen
 */
export type LazyFailureAction = 'offline' | 'reload' | 'retry';

export const LAZY_RELOAD_GUARD_KEY = 'farmeye_lazy_reload_once';

export function decideLazyFailure(input: { online: boolean; alreadyReloaded: boolean }): LazyFailureAction {
  if (!input.online) return 'offline';
  return input.alreadyReloaded ? 'retry' : 'reload';
}

export function hasReloadedOnce(): boolean {
  try {
    return window.sessionStorage.getItem(LAZY_RELOAD_GUARD_KEY) === '1';
  } catch {
    // Storage unavailable: assume we already reloaded so we can never loop.
    return true;
  }
}

export function markReloaded(): void {
  try { window.sessionStorage.setItem(LAZY_RELOAD_GUARD_KEY, '1'); } catch { /* ignore */ }
}

export function clearReloadGuard(): void {
  try { window.sessionStorage.removeItem(LAZY_RELOAD_GUARD_KEY); } catch { /* ignore */ }
}
