import crypto from 'node:crypto';
import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';
import ts from 'typescript';

const __filename = fileURLToPath(import.meta.url);
const __dirname = path.dirname(__filename);
const REPO_ROOT = path.resolve(__dirname, '..');

function sha256(filePath) {
  return crypto.createHash('sha256').update(fs.readFileSync(filePath)).digest('hex');
}

function readUtf8(relPath) {
  return fs.readFileSync(path.join(REPO_ROOT, relPath), 'utf8');
}

function walkFiles(dir, extFilter) {
  const out = [];
  for (const entry of fs.readdirSync(dir, { withFileTypes: true })) {
    const full = path.join(dir, entry.name);
    if (entry.isDirectory()) {
      out.push(...walkFiles(full, extFilter));
    } else if (extFilter(entry.name)) {
      out.push(full);
    }
  }
  return out;
}

export function runV8ZeroDefectGuard() {
  const failures = [];
  const fail = (msg) => failures.push(msg);

  // 1. Firmware mirror SHA-256 identity
  const pairs = [
    ['public/esp32-industrial.ino', 'artifacts/farmeye/public/esp32-industrial.ino'],
    ['public/esp32-safety-engine.h', 'artifacts/farmeye/public/esp32-safety-engine.h'],
  ];
  for (const [a, b] of pairs) {
    const ha = sha256(path.join(REPO_ROOT, a));
    const hb = sha256(path.join(REPO_ROOT, b));
    if (ha !== hb) {
      fail(`Mirror mismatch: ${a} (${ha}) !== ${b} (${hb})`);
    }
  }

  // 2. C++ SafetyArbiterResult initializer field-count parity
  const hdr = readUtf8('public/esp32-safety-engine.h').replace(/\r\n/g, '\n');
  const ino = readUtf8('public/esp32-industrial.ino').replace(/\r\n/g, '\n');
  const structMatch = hdr.match(/struct\s+SafetyArbiterResult\s*\{([\s\S]*?)\};/);
  if (!structMatch) {
    fail('Could not locate struct SafetyArbiterResult in public/esp32-safety-engine.h');
  } else {
    const fieldLines = structMatch[1]
      .split('\n')
      .map((l) => l.replace(/\/\/.*$/, '').trim())
      .filter((l) => l.length > 0 && l.endsWith(';'));
    const expectedFieldCount = fieldLines.length;
    const initMatches = [...hdr.matchAll(/\{([^{}]*"(?:INIT|NORMAL)"\s*)\}/g)];
    if (initMatches.length === 0) {
      fail('No SafetyArbiterResult "INIT"/"NORMAL" initializers found in public/esp32-safety-engine.h');
    }
    for (const m of initMatches) {
      const count = m[1].split(',').length;
      if (count !== expectedFieldCount) {
        fail(
          `SafetyArbiterResult initializer "${m[0]}" has ${count} fields, expected ${expectedFieldCount}`,
        );
      }
    }
  }

  // 3. Critical V8 firmware invariants
  if (!/#define\s+WDT_TIMEOUT_SEC\s+20\b/.test(hdr)) {
    fail('esp32-safety-engine.h must define WDT_TIMEOUT_SEC 20');
  }
  const arbiterIdx = hdr.indexOf('SafetyArbiterResult arbiterTick(');
  const arbiterSlice = arbiterIdx >= 0 ? hdr.slice(arbiterIdx, hdr.indexOf('\n  void ', arbiterIdx)) : '';
  if (!arbiterSlice.includes('HEATER_COOLDOWN_SEC * 1000UL')) {
    fail('esp32-safety-engine.h arbiterTick() must enforce HEATER_COOLDOWN_SEC');
  }
  if (!ino.includes('safetyEngine.setBroilerMode(isBroiler());')) {
    fail('esp32-industrial.ino must sync safetyEngine.setBroilerMode(isBroiler())');
  }
  if (!ino.includes('int tempRollingIdx = 0, tempRollingCount = 0;')) {
    fail('esp32-industrial.ino missing independent tempRollingIdx/tempRollingCount');
  }
  if (!ino.includes('int humRollingIdx = 0, humRollingCount = 0;')) {
    fail('esp32-industrial.ino missing independent humRollingIdx/humRollingCount');
  }
  if (!ino.includes('int64_t cachedSettingsVersion = 0;')) {
    fail('esp32-industrial.ino must use int64_t cachedSettingsVersion');
  }
  if (!ino.includes('activeDeviceToken != "YOUR_DEVICE_TOKEN"')) {
    fail('esp32-industrial.ino validateBootPartition() must reject YOUR_DEVICE_TOKEN');
  }
  if (!ino.includes('type == "ota_check"')) {
    fail('esp32-industrial.ino checkCommands() must handle ota_check');
  }
  if (ino.includes('(float)NAN')) {
    fail('esp32-industrial.ino must not pass (float)NAN to JSON fields');
  }

  // 4. Backend Edge Function checks
  const edgeDir = path.join(REPO_ROOT, 'supabase/functions');
  const edgeFiles = walkFiles(edgeDir, (n) => n.endsWith('.ts'));
  for (const f of edgeFiles) {
    const res = ts.transpileModule(fs.readFileSync(f, 'utf8'), {
      reportDiagnostics: true,
      compilerOptions: { target: ts.ScriptTarget.ES2022, module: ts.ModuleKind.ESNext },
    });
    if (res.diagnostics?.length) {
      for (const d of res.diagnostics) {
        fail(`Edge TS syntax error in ${path.relative(REPO_ROOT, f)}: ${d.messageText}`);
      }
    }
  }

  const sensorsSrc = readUtf8('supabase/functions/esp32-api/sensors.ts');
  const shedBindIdx = sensorsSrc.indexOf('INVALID_SHED_BINDING');
  const errIdx = sensorsSrc.indexOf('if (body.sensor_error === true)');
  const numIdx = sensorsSrc.indexOf("typeof body.temperature !== 'number'");
  if (shedBindIdx < 0 || errIdx < 0 || numIdx < 0 || !(shedBindIdx < errIdx && errIdx < numIdx)) {
    fail('sensors.ts must validate binding before short-circuiting body.sensor_error === true BEFORE rejecting non-numeric readings');
  }
  const toUpperMatches = [...sensorsSrc.matchAll(/body\.power_status[^\n;]*\.toUpperCase\(/g)];
  for (const m of toUpperMatches) {
    const lineStart = sensorsSrc.lastIndexOf('\n', m.index);
    const prevBlock = sensorsSrc.slice(Math.max(0, lineStart - 160), m.index);
    if (!prevBlock.includes("typeof body.power_status === 'string'")) {
      fail('sensors.ts calls .toUpperCase() on body.power_status without typeof string guard');
    }
  }

  for (const fnRel of [
    'supabase/functions/alert-dispatcher/index.ts',
    'supabase/functions/automation-engine/index.ts',
    'supabase/functions/ota-firmware-v8/index.ts',
    'supabase/functions/ota-signing-contract-v8/index.ts',
    'supabase/functions/send-push-notification/index.ts',
  ]) {
    const src = readUtf8(fnRel);
    if (!src.includes('buildCorsHeaders')) {
      fail(`${fnRel} must import and use buildCorsHeaders from _shared/cors.ts`);
    }
    if (/'Access-Control-Allow-Origin'\s*:\s*'\*'/.test(src)) {
      fail(`${fnRel} must not hardcode wildcard Access-Control-Allow-Origin: '*'`);
    }
  }

  const pushSrc = readUtf8('supabase/functions/send-push-notification/index.ts');
  if (!pushSrc.includes('isAllowedPushEndpoint') || !pushSrc.includes('AbortSignal.timeout')) {
    fail('send-push-notification/index.ts must enforce isAllowedPushEndpoint and AbortSignal.timeout');
  }

  const cmdSrc = readUtf8('supabase/functions/esp32-api/commands.ts');
  if (!cmdSrc.includes('executed_at: null') || !cmdSrc.includes('device_command_log')) {
    fail('esp32-api/commands.ts must reset executed_at: null on failure and update device_command_log');
  }

  // 5. Frontend structural checks
  const feSrcDir = path.join(REPO_ROOT, 'artifacts/farmeye/src');
  const feFiles = walkFiles(feSrcDir, (n) => n.endsWith('.ts') || n.endsWith('.tsx'));
  for (const f of feFiles) {
    const rel = path.relative(REPO_ROOT, f).replace(/\\/g, '/');
    if (rel.includes('/test/') || rel.endsWith('.test.ts') || rel.endsWith('.test.tsx')) continue;
    const src = fs.readFileSync(f, 'utf8');
    if (/farmSettings\??\.temp_max\b/.test(src) || /settings\??\.temp_max\b/.test(src)) {
      fail(`${rel} references nonexistent farm_settings field .temp_max (use .temperature_max)`);
    }
    if (/\{\s*isSuperAdmin\s*\}\s*=\s*usePlatformRole\(/.test(src)) {
      fail(`${rel} destructures isSuperAdmin directly from usePlatformRole() instead of data?.isSuperAdmin`);
    }
  }

  const fwModeSrc = readUtf8('artifacts/farmeye/src/components/device/codegen/FirmwareModeSection.tsx');
  if (!fwModeSrc.includes('<TooltipTrigger asChild>')) {
    fail('FirmwareModeSection.tsx must use <TooltipTrigger asChild> to prevent nested button hydration errors');
  }

  const credSrc = readUtf8('artifacts/farmeye/src/components/device/codegen/useFirmwareCredentials.ts');
  if (credSrc.includes('useFarmContext(') || !credSrc.includes('useContext(FarmContext)')) {
    fail('useFirmwareCredentials.ts must read FarmContext safely via useContext(FarmContext)');
  }

  return { failures, edgeFilesChecked: edgeFiles.length, frontendFilesChecked: feFiles.length };
}

if (path.resolve(process.argv[1] || '') === __filename) {
  const { failures, edgeFilesChecked, frontendFilesChecked } = runV8ZeroDefectGuard();
  if (failures.length > 0) {
    console.error(`V8 Zero-Defect Guard FAILED (${failures.length} issue(s)):`);
    for (const f of failures) console.error(' -', f);
    process.exit(1);
  }
  console.log(
    `V8 Zero-Defect Guard PASSED (2 firmware mirror pairs, ${edgeFilesChecked} edge files, ${frontendFilesChecked} frontend files verified).`,
  );
}
