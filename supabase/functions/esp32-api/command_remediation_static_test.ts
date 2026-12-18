// Static guardrails for the V8 actuator RPC. These assertions intentionally
// avoid a live database so migration review cannot regress authorization or
// idempotency while the edge function tests are run in isolation.

const migrationPath = new URL(
  '../../migrations/20260912184000_v8_actuator_command_idempotency.sql',
  import.meta.url,
);

Deno.test('V8 actuator RPC requires hardware permission', async () => {
  const sql = await Deno.readTextFile(migrationPath);
  if (!sql.includes('public.can_change_hardware(auth.uid(), p_farm_id)')) {
    throw new Error('queue_v8_actuator_command must require can_change_hardware(auth.uid(), p_farm_id)');
  }
});

Deno.test('V8 binding rejects ambiguous legacy farm/shed calls', async () => {
  const sql = await Deno.readTextFile(migrationPath);
  for (const required of [
    'p_device_token_id uuid',
    'IF p_device_token_id IS NULL THEN',
    'SELECT count(*)',
    'IF v_candidate_count <> 1 THEN',
    "RAISE EXCEPTION 'DEVICE_BINDING_AMBIGUOUS'",
    'AND (p_device_token_id IS NULL OR dt.id = p_device_token_id)',
    'Preserve the legacy five-argument entry point',
    'NULL::uuid',
  ]) {
    if (!sql.includes(required)) {
      throw new Error(`Explicit/ambiguous binding guard missing: ${required}`);
    }
  }
  if (sql.includes('ORDER BY (dt.shed_id = p_shed_id) DESC')) {
    throw new Error('Ambiguous binding must not fall back to oldest-device ordering');
  }
});

Deno.test('V8 idempotency compares the full command target and intent', async () => {
  const sql = await Deno.readTextFile(migrationPath);
  const conflictBlock = sql.match(
    /IF v_existing AND \(([\s\S]*?)\) THEN\s+RAISE EXCEPTION 'CLIENT_REQUEST_ID_CONFLICT'/g,
  ) ?? [];
  if (conflictBlock.length < 2) {
    throw new Error('Both initial lookup and concurrent-conflict lookup must reject key reuse');
  }
  for (const block of conflictBlock) {
    for (const required of [
      'v_existing_farm_id IS DISTINCT FROM p_farm_id',
      'v_existing_shed_id IS DISTINCT FROM v_device_shed_id',
      'v_existing_device_name IS DISTINCT FROM v_device_name',
      'v_existing_command_type IS DISTINCT FROM p_command_type',
      'v_existing_command_value IS DISTINCT FROM p_command_value',
    ]) {
      if (!block.includes(required)) {
        throw new Error(`Idempotency conflict check missing: ${required}`);
      }
    }
  }
});
// ── Backend scoping / HSI / OTA guardrails (static, no live database) ──────
const read = (rel: string) => Deno.readTextFile(new URL(rel, import.meta.url));

Deno.test('GET /state classifies HSI with the shared farm bands', async () => {
  const src = await read('./index.ts');
  if (src.includes('hsi > 40')) throw new Error('legacy 30/35/40 HSI scale must not return');
  if (!src.includes('classifyHSI(hsi, resolveHSIBands(hsiSettings))')) {
    throw new Error('getDeviceState must use classifyHSI + resolveHSIBands');
  }
});

Deno.test('legacy OTA check never compares versions as strings', async () => {
  const src = await read('./index.ts');
  if (src.includes('firmware.version > currentVersion') || src.includes('currentVersion >= firmware.min_firmware_version')) {
    throw new Error('string version comparison is forbidden');
  }
  if (!src.includes('isVersionNewer(firmware.version, currentVersion)')) {
    throw new Error('checkOTAUpdate must use numeric version comparison');
  }
});

Deno.test('farm-scoped reads never filter farm_settings by user_id when a farm is known', async () => {
  const hsi = await read('./hsi.ts');
  if (!hsi.includes("farmId ? q.eq('farm_id', farmId) : q.eq('user_id', userId)")) {
    throw new Error('applyHSIAutomation must scope by farm_id first');
  }
  if (hsi.includes(".eq('user_id', userId)\n      .eq('farm_id', farmId)")) {
    throw new Error('desired_* write must be farm-scoped, not owner-scoped');
  }
  const engine = await read('../automation-engine/index.ts');
  if (engine.includes("from('farm_settings').select('*').eq('user_id', user_id)")) {
    throw new Error('executeAutomationForShed must scope farm_settings by farm_id');
  }
  if (!engine.includes('farm_id: shedFarmId,')) throw new Error('run-all must pass farm_id');
  if (!engine.includes(".order('last_seen_at', { ascending: false })")) {
    throw new Error('run-all device_health lookup must take the newest row');
  }
});

Deno.test('failsafe sync skips frozen readings and prefers the device shed', async () => {
  const src = await read('./failsafe.ts');
  if (!src.includes('if (!sensorFault && body.temperature !== undefined')) {
    throw new Error('sensor_error readings must not be stored');
  }
  if (!src.includes("q.eq('shed_id', device.shed_id)")) throw new Error('batches must be shed-first');
  if (/from\('broiler_batches'\)[\s\S]{0,260}\.single\(\)/.test(src)) {
    throw new Error('broiler batch lookup must not use .single()');
  }
});

Deno.test('rules, power alerts and brooding lookups carry the farm scope', async () => {
  const src = await read('./index.ts');
  for (const required of [
    'farm_id: farmId ?? null,',
    'shed_id: shedId ?? null,',
    'farm_id: ruleFarmId,',
    "code: 'DEVICE_UNBOUND'",
    "code: 'FARM_ACCESS_DENIED'",
  ]) {
    if (!src.includes(required)) throw new Error(`missing farm scope: ${required}`);
  }
  if (/from\('broiler_batches'\)\s*\.select\('start_date'\)\s*\.eq\('user_id'/.test(src)) {
    throw new Error('desired-state brooding lookup must not be user_id scoped');
  }
});
