// FarmEye Interactive Demo — browser-memory only.
// SAFETY: this module must NEVER import the backend client. All state lives in
// React memory; nothing is sent to the cloud, devices or live farms.
import { createContext, useContext, useEffect, useMemo, useReducer, ReactNode } from 'react';

export type DemoRole = 'super_admin' | 'org_owner' | 'farm_owner' | 'worker';
export type Mode = 'AUTO' | 'MANUAL';
export type RelayKey = 'fan' | 'ceiling_fan' | 'light' | 'heater' | 'fogger' | 'alarm' | 'sprinkler' | 'circulation';

export const RELAYS: { key: RelayKey; label: string; gpio: number; emoji: string }[] = [
  { key: 'fan', label: 'এক্সহস্ট ফ্যান', gpio: 25, emoji: '🌀' },
  { key: 'ceiling_fan', label: 'সিলিং ফ্যান', gpio: 26, emoji: '💨' },
  { key: 'light', label: 'লাইট', gpio: 27, emoji: '💡' },
  { key: 'heater', label: 'হিটার', gpio: 14, emoji: '🔥' },
  { key: 'fogger', label: 'ফগার', gpio: 12, emoji: '🌫️' },
  { key: 'alarm', label: 'অ্যালার্ম/সাইরেন', gpio: 13, emoji: '🚨' },
  { key: 'sprinkler', label: 'স্প্রিংকলার', gpio: 15, emoji: '💧' },
  { key: 'circulation', label: 'সার্কুলেশন ফ্যান', gpio: 33, emoji: '🔄' },
];

export const ROLE_LABEL: Record<DemoRole, string> = {
  super_admin: 'সুপার অ্যাডমিন',
  org_owner: 'কোম্পানি মালিক',
  farm_owner: 'ফার্ম মালিক',
  worker: 'কর্মী',
};

export interface Reading { t: number; temp: number; hum: number; nh3: number; lux: number }
export interface DailyLog { id: string; date: string; feedKg: number; waterL: number; mortality: number; avgWeightG: number; by: string }
export interface Txn { id: string; date: string; kind: 'expense' | 'income'; category: string; amount: number; note: string }
export interface Alert { id: string; at: number; level: 'critical' | 'warning' | 'info'; title: string; ack: boolean }
export interface AuditEntry { id: string; at: number; who: string; action: string }
export interface Shed { id: string; name: string; birds: number; ageDays: number; type: 'broiler' | 'layer' }

export interface Thresholds { fanOnTemp: number; heaterOnTemp: number; foggerHum: number; nh3Alarm: number }

export interface DemoState {
  role: DemoRole;
  farmName: string;
  sheds: Shed[];
  shedId: string;
  mode: Mode;
  relays: Record<RelayKey, boolean>;
  readings: Reading[];
  logs: DailyLog[];
  txns: Txn[];
  alerts: Alert[];
  audit: AuditEntry[];
  thresholds: Thresholds;
  runtimeMin: Record<RelayKey, number>;
}

const DAY = 86400000;
const iso = (d: number) => new Date(d + 6 * 3600000).toISOString().slice(0, 10); // Asia/Dhaka
const uid = () => Math.random().toString(36).slice(2, 10);

function seed(): DemoState {
  const now = Date.now();
  const readings: Reading[] = [];
  for (let i = 144; i >= 0; i--) {
    const t = now - i * 10 * 60000;
    const h = new Date(t + 6 * 3600000).getUTCHours() + new Date(t).getUTCMinutes() / 60;
    const temp = 27 + 4.5 * Math.sin(((h - 9) / 24) * 2 * Math.PI) + (Math.random() - 0.5);
    readings.push({
      t,
      temp: +temp.toFixed(1),
      hum: +(72 - (temp - 27) * 2.2 + (Math.random() - 0.5) * 3).toFixed(1),
      nh3: +(9 + Math.random() * 6).toFixed(1),
      lux: h > 6 && h < 18 ? Math.round(180 + 120 * Math.sin(((h - 6) / 12) * Math.PI)) : 15,
    });
  }
  const logs: DailyLog[] = Array.from({ length: 14 }, (_, i) => {
    const age = 28 - (13 - i);
    return {
      id: uid(), date: iso(now - (13 - i) * DAY),
      feedKg: Math.round(3000 * (0.04 + age * 0.0045)),
      waterL: Math.round(3000 * (0.08 + age * 0.009)),
      mortality: Math.floor(Math.random() * 4),
      avgWeightG: Math.round(45 + age * age * 1.45 + age * 18),
      by: i % 3 === 0 ? 'রহিম (কর্মী)' : 'করিম (ফার্ম মালিক)',
    };
  });
  const txns: Txn[] = [
    { id: uid(), date: iso(now - 28 * DAY), kind: 'expense', category: 'বাচ্চা (DOC)', amount: 165000, note: '৩,০০০ ব্রয়লার বাচ্চা × ৫৫ ৳' },
    { id: uid(), date: iso(now - 27 * DAY), kind: 'expense', category: 'খাদ্য', amount: 98000, note: 'স্টার্টার ফিড ২৮ বস্তা' },
    { id: uid(), date: iso(now - 15 * DAY), kind: 'expense', category: 'খাদ্য', amount: 142000, note: 'গ্রোয়ার ফিড ৪০ বস্তা' },
    { id: uid(), date: iso(now - 20 * DAY), kind: 'expense', category: 'ওষুধ ও ভ্যাকসিন', amount: 12500, note: 'ND + IBD ভ্যাকসিন' },
    { id: uid(), date: iso(now - 7 * DAY), kind: 'expense', category: 'বিদ্যুৎ', amount: 8400, note: 'মাসিক বিল' },
    { id: uid(), date: iso(now - 5 * DAY), kind: 'expense', category: 'শ্রমিক', amount: 15000, note: '২ জন কর্মী' },
    { id: uid(), date: iso(now - 2 * DAY), kind: 'income', category: 'লিটার বিক্রি', amount: 6000, note: 'জৈব সার' },
  ];
  const alerts: Alert[] = [
    { id: uid(), at: now - 3 * 3600000, level: 'warning', title: 'তাপমাত্রা ৩১.৫°C ছাড়িয়েছে — শেড ১', ack: false },
    { id: uid(), at: now - 9 * 3600000, level: 'critical', title: 'অ্যামোনিয়া ২৬ ppm — বায়ুচলাচল বাড়ান', ack: true },
    { id: uid(), at: now - 26 * 3600000, level: 'info', title: 'কন্ট্রোলার আবার অনলাইন', ack: true },
  ];
  const audit: AuditEntry[] = [
    { id: uid(), at: now - 2 * 3600000, who: 'করিম (ফার্ম মালিক)', action: 'মোড পরিবর্তন: MANUAL → AUTO' },
    { id: uid(), at: now - 5 * 3600000, who: 'রহিম (কর্মী)', action: 'দৈনিক লগ যোগ: খাদ্য ও মৃত্যু' },
  ];
  return {
    role: 'farm_owner',
    farmName: 'ডেমো পোল্ট্রি ফার্ম',
    sheds: [
      { id: 's1', name: 'শেড ১ (ব্রয়লার)', birds: 3000, ageDays: 28, type: 'broiler' },
      { id: 's2', name: 'শেড ২ (লেয়ার)', birds: 2000, ageDays: 196, type: 'layer' },
    ],
    shedId: 's1',
    mode: 'AUTO',
    relays: { fan: true, ceiling_fan: true, light: true, heater: false, fogger: false, alarm: false, sprinkler: false, circulation: true },
    readings, logs, txns, alerts, audit,
    thresholds: { fanOnTemp: 30, heaterOnTemp: 24, foggerHum: 50, nh3Alarm: 25 },
    runtimeMin: { fan: 612, ceiling_fan: 540, light: 720, heater: 0, fogger: 35, alarm: 2, sprinkler: 18, circulation: 480 },
  };
}

type Action =
  | { type: 'role'; role: DemoRole }
  | { type: 'shed'; id: string }
  | { type: 'mode'; mode: Mode }
  | { type: 'toggle'; key: RelayKey }
  | { type: 'tick' }
  | { type: 'log'; log: Omit<DailyLog, 'id' | 'by'> }
  | { type: 'txn'; txn: Omit<Txn, 'id'> }
  | { type: 'ack'; id: string }
  | { type: 'thresholds'; t: Thresholds }
  | { type: 'reset' };

const who = (r: DemoRole) => ({ super_admin: 'সাদিয়া (সুপার অ্যাডমিন)', org_owner: 'জামান (কোম্পানি)', farm_owner: 'করিম (ফার্ম মালিক)', worker: 'রহিম (কর্মী)' }[r]);

// AUTO-mode decision mirrors the board's priority rules (invariant >38°C forces fans).
export function autoDecide(r: Reading, th: Thresholds): Partial<Record<RelayKey, boolean>> {
  const hot = r.temp >= th.fanOnTemp || r.temp > 38;
  return {
    fan: hot || r.nh3 >= th.nh3Alarm,
    circulation: hot,
    heater: r.temp <= th.heaterOnTemp,
    fogger: r.temp >= th.fanOnTemp + 2 && r.hum < 80,
    alarm: r.temp > 38 || r.nh3 >= th.nh3Alarm + 5,
  };
}

function reducer(s: DemoState, a: Action): DemoState {
  const log = (action: string): AuditEntry[] => [{ id: uid(), at: Date.now(), who: who(s.role), action }, ...s.audit].slice(0, 100);
  switch (a.type) {
    case 'role': return { ...s, role: a.role };
    case 'shed': return { ...s, shedId: a.id };
    case 'mode': return { ...s, mode: a.mode, audit: log(`মোড পরিবর্তন: ${s.mode} → ${a.mode}`) };
    case 'toggle': {
      if (s.mode !== 'MANUAL') return s;
      const on = !s.relays[a.key];
      const label = RELAYS.find((x) => x.key === a.key)!.label;
      return { ...s, relays: { ...s.relays, [a.key]: on }, audit: log(`${label} ${on ? 'চালু' : 'বন্ধ'} (ম্যানুয়াল)`) };
    }
    case 'tick': {
      const last = s.readings[s.readings.length - 1];
      const coolFx = s.relays.fan ? -0.15 : 0.12;
      const heatFx = s.relays.heater ? 0.2 : 0;
      const temp = +Math.min(41, Math.max(18, last.temp + coolFx + heatFx + (Math.random() - 0.45) * 0.4)).toFixed(1);
      const r: Reading = {
        t: Date.now(), temp,
        hum: +Math.min(95, Math.max(35, last.hum + (s.relays.fogger ? 0.6 : -0.1) + (Math.random() - 0.5))).toFixed(1),
        nh3: +Math.max(3, last.nh3 + (s.relays.fan ? -0.3 : 0.25) + (Math.random() - 0.5) * 0.4).toFixed(1),
        lux: last.lux,
      };
      let relays = s.relays;
      if (s.mode === 'AUTO') relays = { ...s.relays, ...autoDecide(r, s.thresholds) };
      const runtimeMin = { ...s.runtimeMin };
      (Object.keys(relays) as RelayKey[]).forEach((k) => { if (relays[k]) runtimeMin[k] += 0.08; });
      let alerts = s.alerts;
      if (r.temp > s.thresholds.fanOnTemp + 3 && last.temp <= s.thresholds.fanOnTemp + 3)
        alerts = [{ id: uid(), at: Date.now(), level: 'warning', title: `তাপমাত্রা ${r.temp}°C — ${s.sheds.find((x) => x.id === s.shedId)?.name}`, ack: false }, ...alerts];
      return { ...s, readings: [...s.readings.slice(-200), r], relays, runtimeMin, alerts };
    }
    case 'log': return { ...s, logs: [...s.logs, { ...a.log, id: uid(), by: who(s.role) }], audit: log(`দৈনিক লগ যোগ (${a.log.date})`) };
    case 'txn': return { ...s, txns: [{ ...a.txn, id: uid() }, ...s.txns], audit: log(`${a.txn.kind === 'expense' ? 'খরচ' : 'আয়'} যোগ: ${a.txn.category} ৳${a.txn.amount}`) };
    case 'ack': return { ...s, alerts: s.alerts.map((x) => (x.id === a.id ? { ...x, ack: true } : x)) };
    case 'thresholds': return { ...s, thresholds: a.t, audit: log('অটোমেশন থ্রেশহোল্ড আপডেট') };
    case 'reset': return { ...seed(), role: s.role };
  }
}

export interface Caps { canControlHardware: boolean; canEditThresholds: boolean; canLog: boolean; canFinance: boolean; canAdmin: boolean }
export function capsFor(role: DemoRole): Caps {
  const owner = role !== 'worker';
  return { canControlHardware: owner, canEditThresholds: owner, canLog: true, canFinance: true, canAdmin: role === 'super_admin' || role === 'org_owner' };
}

const Ctx = createContext<{ s: DemoState; d: (a: Action) => void; caps: Caps } | null>(null);

export function DemoProvider({ children }: { children: ReactNode }) {
  const [s, d] = useReducer(reducer, undefined, seed);
  useEffect(() => { const id = setInterval(() => d({ type: 'tick' }), 3000); return () => clearInterval(id); }, []);
  const caps = useMemo(() => capsFor(s.role), [s.role]);
  return <Ctx.Provider value={{ s, d, caps }}>{children}</Ctx.Provider>;
}

export function useDemo() {
  const c = useContext(Ctx);
  if (!c) throw new Error('useDemo outside DemoProvider');
  return c;
}

export const bn = (n: number | string) => String(n).replace(/\d/g, (x) => '০১২৩৪৫৬৭৮৯'[+x]);
export const taka = (n: number) => '৳' + bn(Math.round(n).toLocaleString('en-IN'));
export { iso as dhakaDate };
