import { describe, it, expect } from 'vitest';
import { decideLazyFailure } from '@/lib/lazyReload';

describe('lazy page load failure', () => {
  it('never reloads while offline', () => {
    expect(decideLazyFailure({ online: false, alreadyReloaded: false })).toBe('offline');
    expect(decideLazyFailure({ online: false, alreadyReloaded: true })).toBe('offline');
  });

  it('reloads once when online, then shows the retry screen', () => {
    expect(decideLazyFailure({ online: true, alreadyReloaded: false })).toBe('reload');
    expect(decideLazyFailure({ online: true, alreadyReloaded: true })).toBe('retry');
  });
});
