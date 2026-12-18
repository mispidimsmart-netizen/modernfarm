import { describe, it, expect } from 'vitest';
import { runV8ZeroDefectGuard } from '../../../../scripts/v8-zero-defect-guard.mjs';

describe('V8 Zero-Defect structural & safety guard', () => {
  it('passes all firmware mirror, C++ struct parity, edge function, and frontend invariants', () => {
    const result = runV8ZeroDefectGuard();
    expect(result.failures).toEqual([]);
    expect(result.edgeFilesChecked).toBeGreaterThanOrEqual(27);
    expect(result.frontendFilesChecked).toBeGreaterThan(500);
  }, 30000);
});
