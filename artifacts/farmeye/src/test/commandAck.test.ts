import { describe, it, expect } from 'vitest';
import { readFileSync } from 'node:fs';
import { resolve } from 'node:path';
import { classifyCommandRow, formatCommandRejectionMessage } from '@/lib/commandAck';

const root = resolve(__dirname, '../..');
const repoRoot = resolve(root, '../..');

describe('commandAck classification & feedback', () => {
  it('classifies null/unprocessed rows as pending', () => {
    expect(classifyCommandRow(null)).toEqual({ kind: 'pending' });
    expect(classifyCommandRow({ executed: false, failed_at: null })).toEqual({ kind: 'pending' });
  });

  it('classifies executed rows as executed', () => {
    expect(classifyCommandRow({ executed: true })).toEqual({ kind: 'executed' });
  });

  it('classifies failed_at rows with safety_arbiter_rejected cleanly', () => {
    expect(
      classifyCommandRow({
        executed: false,
        failed_at: '2026-12-18T10:00:00Z',
        failure_reason: 'safety_arbiter_rejected',
      }),
    ).toEqual({
      kind: 'rejected',
      reason: 'safety_arbiter_rejected',
      isSafetyArbiter: true,
    });
  });

  it('formats safety_arbiter_rejected without retry in bn and en', () => {
    const bn = formatCommandRejectionMessage({ bn: 'ফ্যান', en: 'Fan' }, 'safety_arbiter_rejected', 'bn');
    expect(bn.allowRetry).toBe(false);
    expect(bn.title).toContain('ফ্যান');
    expect(bn.title).toContain('সেফটি সুরক্ষা');

    const en = formatCommandRejectionMessage({ bn: 'ফ্যান', en: 'Fan' }, 'safety_arbiter_rejected', 'en');
    expect(en.allowRetry).toBe(false);
    expect(en.title).toContain('Fan');
    expect(en.title).toContain('safety protection');
  });

  it('formats other board rejection reasons with retry enabled', () => {
    const bn = formatCommandRejectionMessage({ bn: 'হিটার', en: 'Heater' }, 'lease_expired', 'bn');
    expect(bn.allowRetry).toBe(true);
    expect(bn.title).toContain('lease_expired');

    const en = formatCommandRejectionMessage({ bn: 'হিটার', en: 'Heater' }, null, 'en');
    expect(en.allowRetry).toBe(true);
    expect(en.title).toContain('Heater');
  });
});

describe('command rejection + backend multi-shed/farm contracts', () => {
  it('useDeviceCommands polls failed_at and failure_reason immediately', () => {
    const src = readFileSync(resolve(root, 'src/hooks/useDeviceCommands.ts'), 'utf8');
    expect(src).toContain(".select('executed, failed_at, failure_reason')");
    expect(src).toContain("outcome.kind === 'rejected'");
  });

  it('failsafe.ts syncs physical_button mode to farm_settings and restricts shedFirst fallback to shed_id IS NULL', () => {
    const src = readFileSync(resolve(repoRoot, 'supabase/functions/esp32-api/failsafe.ts'), 'utf8');
    expect(src).toContain("body.mode_change_source === 'physical_button'");
    expect(src).toContain("automation_mode: physicalButtonMode");
    expect(src).toContain("q.is('shed_id', null)");
  });

  it('reads.ts does not filter farm-level lighting_schedule by shed_id or farm-scoped reads by user_id', () => {
    const src = readFileSync(resolve(repoRoot, 'supabase/functions/esp32-api/reads.ts'), 'utf8');
    const getConfigStart = src.indexOf('export async function getDeviceConfig(');
    const getConfigBody = src.slice(getConfigStart, src.indexOf('\nexport ', getConfigStart + 1));
    expect(getConfigBody).not.toMatch(/lighting_schedule[\s\S]{0,120}\.eq\('shed_id'/);
    expect(getConfigBody).toContain("q.is('shed_id', null)");

    const getRulesStart = src.indexOf('export async function getAutomationRules(');
    const getRulesBody = src.slice(getRulesStart, src.indexOf('\nexport ', getRulesStart + 1));
    expect(getRulesBody).not.toContain(".eq('user_id',");
  });

  it('useAutomationMode subscribes to realtime farm_settings changes', () => {
    const src = readFileSync(resolve(root, 'src/hooks/useAutomationMode.ts'), 'utf8');
    expect(src).toContain("table: 'farm_settings'");
    expect(src).toContain('postgres_changes');
  });

  it('ControlPage passes shedId into useCommandProgress', () => {
    const src = readFileSync(resolve(root, 'src/pages/ControlPage.tsx'), 'utf8');
    expect(src).toContain('shedId: selectedShedId ?? undefined');
  });

  it('useMultiShedData uses deriveManualMode and canonical calculateHSI', () => {
    const src = readFileSync(resolve(root, 'src/hooks/useMultiShedData.ts'), 'utf8');
    expect(src).toContain('deriveManualMode(');
    expect(src).toContain('calculateHSI(');
    expect(src).not.toContain('humidity) * 0.1');
    expect(src).not.toContain("// Could check manual_override");
  });

  it('enforces HMAC on GET routes and restores hardened send-push-notification + alert escalation', () => {
    const apiIdx = readFileSync(resolve(repoRoot, 'supabase/functions/esp32-api/index.ts'), 'utf8');
    expect(apiIdx).not.toContain("if (req.method === 'POST') {\n      const sigCheck = await verifyDeviceSignature");
    expect(apiIdx).toContain("user_can_access_farm");

    const dispatcher = readFileSync(resolve(repoRoot, 'supabase/functions/alert-dispatcher/index.ts'), 'utf8');
    expect(dispatcher).toContain('claim_v8_alert_delivery');
    expect(dispatcher).toContain('p_is_escalation: true');
    expect(dispatcher).toContain('notification_preferences');

    const pushFn = readFileSync(resolve(repoRoot, 'supabase/functions/send-push-notification/index.ts'), 'utf8');
    expect(pushFn).toContain('Authorization required');
    expect(pushFn).toContain('buildCorsHeaders');
  });

  it('uses fresh client_request_id on explicit retry and resolves group_ alerts via child UUIDs', () => {
    const cmdHook = readFileSync(resolve(root, 'src/hooks/useDeviceCommands.ts'), 'utf8');
    expect(cmdHook).toContain('clientRequestId: createClientRequestId()');

    const banner = readFileSync(resolve(root, 'src/components/control/FailedCommandsBanner.tsx'), 'utf8');
    expect(banner).not.toContain('clientRequestId: latest.client_request_id');

    const alertsPage = readFileSync(resolve(root, 'src/pages/AlertsPage.tsx'), 'utf8');
    expect(alertsPage).toContain('grouped?.childAlerts');
  });
});
