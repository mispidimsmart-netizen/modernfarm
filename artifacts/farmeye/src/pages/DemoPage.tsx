// FarmEye Interactive Demo (/demo). Browser-memory only — no backend, no devices.
import { useMemo, useState, FormEvent } from 'react';
import { Link } from 'react-router-dom';
import { Home, Egg, Sliders, Bell, Settings, RotateCcw, ShieldCheck, Lock, Thermometer, Droplets, Wind, Sun } from 'lucide-react';
import { ResponsiveContainer, LineChart, Line, XAxis, YAxis, Tooltip, CartesianGrid, BarChart, Bar } from 'recharts';
import { Card, CardContent, CardHeader, CardTitle } from '@/components/ui/card';
import { Button } from '@/components/ui/button';
import { Badge } from '@/components/ui/badge';
import { Switch } from '@/components/ui/switch';
import { Input } from '@/components/ui/input';
import { Label } from '@/components/ui/label';
import { Tabs, TabsContent, TabsList, TabsTrigger } from '@/components/ui/tabs';
import { Select, SelectContent, SelectItem, SelectTrigger, SelectValue } from '@/components/ui/select';
import { toast } from 'sonner';
import { cn } from '@/lib/utils';
import { DemoProvider, useDemo, RELAYS, ROLE_LABEL, DemoRole, bn, taka, dhakaDate, Thresholds } from '@/demo/demoStore';

type Tab = 'home' | 'farm' | 'control' | 'alerts' | 'settings';
const NAV: { id: Tab; label: string; icon: typeof Home }[] = [
  { id: 'home', label: 'হোম', icon: Home },
  { id: 'farm', label: 'ফার্ম', icon: Egg },
  { id: 'control', label: 'নিয়ন্ত্রণ', icon: Sliders },
  { id: 'alerts', label: 'সতর্কতা', icon: Bell },
  { id: 'settings', label: 'সেটিংস', icon: Settings },
];

const hhmm = (t: number) => new Date(t).toLocaleTimeString('bn-BD', { hour: '2-digit', minute: '2-digit', timeZone: 'Asia/Dhaka' });

function hsi(t: number, h: number) { return +(t * 1.8 + 32 - (0.55 - 0.0055 * h) * (t * 1.8 - 26)).toFixed(1); }

function DemoShell() {
  const { s, d } = useDemo();
  const [tab, setTab] = useState<Tab>('home');
  const unack = s.alerts.filter((a) => !a.ack).length;

  return (
    <div className="min-h-[100dvh] bg-background pb-24">
      <div className="sticky top-0 z-40 border-b bg-card/95 backdrop-blur">
        <div className="bg-status-warning/15 text-center text-xs font-semibold py-1 text-foreground">
          ডেমো পরিবেশ — সব তথ্য নমুনা (DEMO DATA)। কোনো আসল ফার্ম বা কন্ট্রোলারে কিছু যায় না।
        </div>
        <div className="mx-auto max-w-3xl flex flex-wrap items-center gap-2 px-3 py-2">
          <div className="mr-auto">
            <div className="font-bold text-primary leading-tight">FarmEye</div>
            <div className="text-xs text-muted-foreground">{s.farmName}</div>
          </div>
          <Select value={s.shedId} onValueChange={(v) => d({ type: 'shed', id: v })}>
            <SelectTrigger className="h-8 w-[150px] text-xs"><SelectValue /></SelectTrigger>
            <SelectContent>{s.sheds.map((x) => <SelectItem key={x.id} value={x.id}>{x.name}</SelectItem>)}</SelectContent>
          </Select>
          <Select value={s.role} onValueChange={(v) => { d({ type: 'role', role: v as DemoRole }); toast.success(`রোল: ${ROLE_LABEL[v as DemoRole]}`); }}>
            <SelectTrigger className="h-8 w-[140px] text-xs" aria-label="ডেমো রোল"><SelectValue /></SelectTrigger>
            <SelectContent>{(Object.keys(ROLE_LABEL) as DemoRole[]).map((r) => <SelectItem key={r} value={r}>{ROLE_LABEL[r]}</SelectItem>)}</SelectContent>
          </Select>
          <Button size="sm" variant="outline" className="h-8" onClick={() => { d({ type: 'reset' }); toast.success('ডেমো ডেটা রিসেট হয়েছে'); }}>
            <RotateCcw className="h-3.5 w-3.5 mr-1" />রিসেট
          </Button>
        </div>
      </div>

      <main className="mx-auto max-w-3xl p-3 space-y-3">
        {tab === 'home' && <HomeTab />}
        {tab === 'farm' && <FarmTab />}
        {tab === 'control' && <ControlTab />}
        {tab === 'alerts' && <AlertsTab />}
        {tab === 'settings' && <SettingsTab />}
        <p className="text-center text-xs text-muted-foreground pt-4">
          <Link to="/login" className="underline">আসল অ্যাপে লগইন</Link> · Nexiot Labs © 2026
        </p>
      </main>

      <nav className="fixed bottom-0 inset-x-0 z-50 border-t bg-card/95 backdrop-blur">
        <div className="mx-auto flex max-w-md justify-around py-1">
          {NAV.map(({ id, label, icon: Icon }) => (
            <button key={id} onClick={() => setTab(id)} className={cn('relative flex flex-1 flex-col items-center py-2 rounded-2xl', tab === id && 'bg-primary/10')}>
              <Icon className={cn('h-5 w-5', tab === id ? 'text-primary' : 'text-muted-foreground')} />
              <span className={cn('text-[11px]', tab === id ? 'text-primary font-semibold' : 'text-muted-foreground')}>{label}</span>
              {id === 'alerts' && unack > 0 && <span className="absolute top-1 right-5 rounded-full bg-destructive text-destructive-foreground text-[10px] px-1.5">{bn(unack)}</span>}
            </button>
          ))}
        </div>
      </nav>
    </div>
  );
}

function SensorTile({ icon: Icon, label, value, unit, tone }: { icon: typeof Home; label: string; value: string; unit: string; tone: string }) {
  return (
    <Card><CardContent className="p-3">
      <div className="flex items-center gap-1.5 text-xs text-muted-foreground"><Icon className={cn('h-4 w-4', tone)} />{label}</div>
      <div className="text-2xl font-bold mt-1">{value}<span className="text-sm font-normal text-muted-foreground ml-1">{unit}</span></div>
    </CardContent></Card>
  );
}

function HomeTab() {
  const { s } = useDemo();
  const r = s.readings[s.readings.length - 1];
  const shed = s.sheds.find((x) => x.id === s.shedId)!;
  const h = hsi(r.temp, r.hum);
  const chart = s.readings.slice(-60).map((x) => ({ t: hhmm(x.t), তাপমাত্রা: x.temp, আর্দ্রতা: x.hum }));
  return (
    <>
      <Card className="bg-primary text-primary-foreground">
        <CardContent className="p-4 flex items-center justify-between">
          <div>
            <div className="text-sm opacity-90">{shed.name}</div>
            <div className="text-xl font-bold">{bn(shed.birds.toLocaleString('en-IN'))} পাখি · বয়স {bn(shed.ageDays)} দিন</div>
            <div className="text-xs opacity-90 mt-1">মোড: {s.mode === 'AUTO' ? 'অটো' : 'ম্যানুয়াল'} · কন্ট্রোলার অনলাইন (সিমুলেটেড)</div>
          </div>
          <Badge variant="secondary">লাইভ ডেমো</Badge>
        </CardContent>
      </Card>
      <div className="grid grid-cols-2 sm:grid-cols-4 gap-2">
        <SensorTile icon={Thermometer} label="তাপমাত্রা" value={bn(r.temp)} unit="°C" tone="text-sensor-temperature" />
        <SensorTile icon={Droplets} label="আর্দ্রতা" value={bn(r.hum)} unit="%" tone="text-sensor-humidity" />
        <SensorTile icon={Wind} label="অ্যামোনিয়া" value={bn(r.nh3)} unit="ppm" tone="text-sensor-ammonia" />
        <SensorTile icon={Sun} label="আলো" value={bn(r.lux)} unit="lux" tone="text-status-warning" />
      </div>
      <Card><CardContent className="p-3 flex justify-between items-center">
        <span className="text-sm">হিট স্ট্রেস ইনডেক্স (HSI)</span>
        <Badge className={cn(h >= 85 ? 'bg-status-danger' : h >= 78 ? 'bg-status-warning' : 'bg-status-normal')}>{bn(h)}</Badge>
      </CardContent></Card>
      <Card>
        <CardHeader className="pb-2"><CardTitle className="text-base">পরিবেশ ট্রেন্ড (শেষ ১০ ঘণ্টা)</CardTitle></CardHeader>
        <CardContent className="h-56 p-2">
          <ResponsiveContainer><LineChart data={chart}>
            <CartesianGrid strokeDasharray="3 3" className="stroke-border" />
            <XAxis dataKey="t" tick={{ fontSize: 10 }} interval={11} /><YAxis tick={{ fontSize: 10 }} /><Tooltip />
            <Line dataKey="তাপমাত্রা" stroke="hsl(var(--sensor-temperature))" dot={false} />
            <Line dataKey="আর্দ্রতা" stroke="hsl(var(--sensor-humidity))" dot={false} />
          </LineChart></ResponsiveContainer>
        </CardContent>
      </Card>
      <Card>
        <CardHeader className="pb-2"><CardTitle className="text-base">আজকের কার্যক্রম</CardTitle></CardHeader>
        <CardContent className="grid grid-cols-2 gap-2 text-sm">
          {RELAYS.map((x) => (
            <div key={x.key} className="flex justify-between rounded-lg bg-muted/50 px-2 py-1.5">
              <span>{x.emoji} {x.label}</span>
              <span className="font-semibold">{bn(Math.floor(s.runtimeMin[x.key] / 60))}ঘ {bn(Math.floor(s.runtimeMin[x.key] % 60))}মি</span>
            </div>
          ))}
        </CardContent>
      </Card>
    </>
  );
}

function ControlTab() {
  const { s, d, caps } = useDemo();
  const manual = s.mode === 'MANUAL';
  return (
    <>
      <Card>
        <CardHeader className="pb-2"><CardTitle className="text-base">অটোমেশন মোড</CardTitle></CardHeader>
        <CardContent className="space-y-2">
          <div className="grid grid-cols-2 gap-2">
            {(['AUTO', 'MANUAL'] as const).map((m) => (
              <Button key={m} variant={s.mode === m ? 'default' : 'outline'} disabled={!caps.canControlHardware}
                onClick={() => { d({ type: 'mode', mode: m }); toast.success(m === 'AUTO' ? 'অটো মোড চালু' : 'ম্যানুয়াল মোড চালু'); }}>
                {m === 'AUTO' ? 'অটো' : 'ম্যানুয়াল'}
              </Button>
            ))}
          </div>
          <p className="text-xs text-muted-foreground">
            {manual ? 'ম্যানুয়াল মোডে অটোমেশন ইঞ্জিন বন্ধ। আপনি নিজে ফ্যান, লাইট, ফগার ইত্যাদি চালু/বন্ধ করবেন।'
              : 'অটো মোডে কন্ট্রোলার সেন্সর দেখে নিজেই সিদ্ধান্ত নেয়। ৩৮°C-এর বেশি হলে ফ্যান জোর করে চালু থাকে।'}
          </p>
          {!caps.canControlHardware && <p className="text-xs text-destructive flex items-center gap-1"><Lock className="h-3 w-3" />কর্মী রোলে হার্ডওয়্যার নিয়ন্ত্রণ নেই</p>}
        </CardContent>
      </Card>
      <Card>
        <CardHeader className="pb-2"><CardTitle className="text-base">ডিভাইস (৮-চ্যানেল রিলে)</CardTitle></CardHeader>
        <CardContent className="space-y-1.5">
          {RELAYS.map((x) => (
            <div key={x.key} className="flex items-center justify-between rounded-lg border px-3 py-2">
              <div>
                <div className="text-sm font-medium">{x.emoji} {x.label}</div>
                <div className="text-[11px] text-muted-foreground">GPIO {bn(x.gpio)} · {s.relays[x.key] ? 'চালু' : 'বন্ধ'}{!manual && ' · অটো নিয়ন্ত্রিত'}</div>
              </div>
              <Switch checked={s.relays[x.key]} disabled={!manual || !caps.canControlHardware} aria-label={x.label}
                onCheckedChange={() => { d({ type: 'toggle', key: x.key }); toast.success(`${x.label} ${s.relays[x.key] ? 'বন্ধ' : 'চালু'} — কমান্ড নিশ্চিত (সিমুলেটেড)`); }} />
            </div>
          ))}
          {!manual && <p className="text-xs text-muted-foreground pt-1">নিজে চালাতে ম্যানুয়াল মোডে যান।</p>}
        </CardContent>
      </Card>
    </>
  );
}

function FarmTab() {
  const { s, d } = useDemo();
  const shed = s.sheds.find((x) => x.id === s.shedId)!;
  const [f, setF] = useState({ date: dhakaDate(Date.now()), feedKg: '', waterL: '', mortality: '', avgWeightG: '' });
  const totalMort = s.logs.reduce((a, l) => a + l.mortality, 0);
  const totalFeed = s.logs.reduce((a, l) => a + l.feedKg, 0);
  const lastW = s.logs[s.logs.length - 1]?.avgWeightG ?? 0;
  const alive = shed.birds - totalMort;
  const fcr = lastW ? totalFeed / ((alive * lastW) / 1000) : 0;

  const submit = (e: FormEvent) => {
    e.preventDefault();
    const n = { feedKg: +f.feedKg, waterL: +f.waterL, mortality: +f.mortality, avgWeightG: +f.avgWeightG };
    if (!f.feedKg || !f.waterL || f.mortality === '' || !f.avgWeightG) return toast.error('সব ঘর পূরণ করুন');
    if (Object.values(n).some((v) => isNaN(v) || v < 0)) return toast.error('ঋণাত্মক বা ভুল সংখ্যা দেওয়া যাবে না');
    if (n.mortality > alive) return toast.error('মৃত্যু জীবিত পাখির চেয়ে বেশি হতে পারে না');
    d({ type: 'log', log: { date: f.date, ...n } });
    toast.success('দৈনিক লগ সংরক্ষিত');
    setF({ ...f, feedKg: '', waterL: '', mortality: '', avgWeightG: '' });
  };
  const chart = s.logs.map((l) => ({ d: bn(l.date.slice(5)), ওজন: l.avgWeightG }));
  return (
    <>
      <div className="grid grid-cols-2 sm:grid-cols-4 gap-2">
        <SensorTile icon={Egg} label="জীবিত পাখি" value={bn(alive.toLocaleString('en-IN'))} unit="" tone="text-primary" />
        <SensorTile icon={Egg} label="মোট মৃত্যু" value={bn(totalMort)} unit={`(${bn(((totalMort / shed.birds) * 100).toFixed(1))}%)`} tone="text-destructive" />
        <SensorTile icon={Egg} label="গড় ওজন" value={bn(lastW)} unit="গ্রাম" tone="text-primary" />
        <SensorTile icon={Egg} label="FCR (১৪ দিন)" value={bn(fcr.toFixed(2))} unit="" tone="text-primary" />
      </div>
      <Card>
        <CardHeader className="pb-2"><CardTitle className="text-base">ওজন বৃদ্ধি</CardTitle></CardHeader>
        <CardContent className="h-48 p-2"><ResponsiveContainer><BarChart data={chart}>
          <XAxis dataKey="d" tick={{ fontSize: 10 }} /><YAxis tick={{ fontSize: 10 }} /><Tooltip />
          <Bar dataKey="ওজন" fill="hsl(var(--primary))" radius={[4, 4, 0, 0]} />
        </BarChart></ResponsiveContainer></CardContent>
      </Card>
      <Card>
        <CardHeader className="pb-2"><CardTitle className="text-base">দৈনিক লগ যোগ করুন</CardTitle></CardHeader>
        <CardContent>
          <form onSubmit={submit} className="grid grid-cols-2 gap-2">
            <div className="col-span-2"><Label>তারিখ</Label><Input type="date" value={f.date} onChange={(e) => setF({ ...f, date: e.target.value })} /></div>
            <div><Label>খাদ্য (কেজি)</Label><Input inputMode="decimal" value={f.feedKg} onChange={(e) => setF({ ...f, feedKg: e.target.value })} /></div>
            <div><Label>পানি (লিটার)</Label><Input inputMode="decimal" value={f.waterL} onChange={(e) => setF({ ...f, waterL: e.target.value })} /></div>
            <div><Label>মৃত্যু</Label><Input inputMode="numeric" value={f.mortality} onChange={(e) => setF({ ...f, mortality: e.target.value })} /></div>
            <div><Label>গড় ওজন (গ্রাম)</Label><Input inputMode="numeric" value={f.avgWeightG} onChange={(e) => setF({ ...f, avgWeightG: e.target.value })} /></div>
            <Button type="submit" className="col-span-2">সংরক্ষণ করুন</Button>
          </form>
        </CardContent>
      </Card>
      <Card>
        <CardHeader className="pb-2"><CardTitle className="text-base">সাম্প্রতিক লগ</CardTitle></CardHeader>
        <CardContent className="space-y-1 text-sm">
          {[...s.logs].reverse().slice(0, 7).map((l) => (
            <div key={l.id} className="flex justify-between border-b py-1 last:border-0">
              <span>{bn(l.date)}</span><span>খাদ্য {bn(l.feedKg)}কেজি · মৃত্যু {bn(l.mortality)} · {bn(l.avgWeightG)}গ্রা</span>
            </div>
          ))}
        </CardContent>
      </Card>
    </>
  );
}

function AlertsTab() {
  const { s, d } = useDemo();
  const [filter, setFilter] = useState<'all' | 'open'>('all');
  const list = s.alerts.filter((a) => filter === 'all' || !a.ack);
  return (
    <Card>
      <CardHeader className="pb-2 flex-row items-center justify-between">
        <CardTitle className="text-base">সতর্কতা</CardTitle>
        <div className="flex gap-1">
          <Button size="sm" variant={filter === 'all' ? 'default' : 'outline'} onClick={() => setFilter('all')}>সব</Button>
          <Button size="sm" variant={filter === 'open' ? 'default' : 'outline'} onClick={() => setFilter('open')}>অমীমাংসিত</Button>
        </div>
      </CardHeader>
      <CardContent className="space-y-2">
        {list.length === 0 && <p className="text-sm text-muted-foreground text-center py-6">কোনো সতর্কতা নেই</p>}
        {list.map((a) => (
          <div key={a.id} className={cn('rounded-lg border-l-4 border p-3 flex justify-between gap-2', a.level === 'critical' ? 'border-l-status-danger' : a.level === 'warning' ? 'border-l-status-warning' : 'border-l-status-normal')}>
            <div><div className="text-sm font-medium">{a.title}</div><div className="text-xs text-muted-foreground">{hhmm(a.at)}</div></div>
            {a.ack ? <Badge variant="outline">দেখা হয়েছে</Badge> : <Button size="sm" variant="outline" onClick={() => d({ type: 'ack', id: a.id })}>স্বীকার</Button>}
          </div>
        ))}
      </CardContent>
    </Card>
  );
}

function SettingsTab() {
  const { caps } = useDemo();
  return (
    <Tabs defaultValue="report">
      <TabsList className="w-full grid grid-cols-4">
        <TabsTrigger value="report">রিপোর্ট</TabsTrigger>
        <TabsTrigger value="auto">অটোমেশন</TabsTrigger>
        <TabsTrigger value="team">সদস্য</TabsTrigger>
        <TabsTrigger value="audit">অডিট</TabsTrigger>
      </TabsList>
      <TabsContent value="report"><FinancePanel /></TabsContent>
      <TabsContent value="auto">{caps.canEditThresholds ? <ThresholdPanel /> : <Locked text="থ্রেশহোল্ড পরিবর্তন শুধু ফার্ম মালিক করতে পারেন" />}</TabsContent>
      <TabsContent value="team"><TeamPanel /></TabsContent>
      <TabsContent value="audit"><AuditPanel /></TabsContent>
    </Tabs>
  );
}

function Locked({ text }: { text: string }) {
  return <Card><CardContent className="p-6 text-center text-sm text-muted-foreground"><Lock className="h-5 w-5 mx-auto mb-2" />{text}</CardContent></Card>;
}

function FinancePanel() {
  const { s, d } = useDemo();
  const shed = s.sheds.find((x) => x.id === s.shedId)!;
  const [f, setF] = useState({ kind: 'expense' as 'expense' | 'income', category: 'খাদ্য', amount: '', note: '' });
  const exp = s.txns.filter((t) => t.kind === 'expense').reduce((a, t) => a + t.amount, 0);
  const inc = s.txns.filter((t) => t.kind === 'income').reduce((a, t) => a + t.amount, 0);
  const mort = s.logs.reduce((a, l) => a + l.mortality, 0);
  const lastW = s.logs[s.logs.length - 1]?.avgWeightG ?? 0;
  const liveKg = ((shed.birds - mort) * lastW) / 1000;
  const byCat = useMemo(() => {
    const m: Record<string, number> = {};
    s.txns.filter((t) => t.kind === 'expense').forEach((t) => (m[t.category] = (m[t.category] ?? 0) + t.amount));
    return Object.entries(m).map(([k, v]) => ({ k, v }));
  }, [s.txns]);
  const submit = (e: FormEvent) => {
    e.preventDefault();
    const amt = +f.amount;
    if (!amt || amt <= 0) return toast.error('সঠিক টাকার পরিমাণ দিন');
    d({ type: 'txn', txn: { date: dhakaDate(Date.now()), kind: f.kind, category: f.category, amount: amt, note: f.note } });
    toast.success('হিসাব সংরক্ষিত'); setF({ ...f, amount: '', note: '' });
  };
  const exportCsv = () => {
    const rows = [['তারিখ', 'ধরন', 'খাত', 'টাকা', 'নোট'], ...s.txns.map((t) => [t.date, t.kind === 'expense' ? 'খরচ' : 'আয়', t.category, t.amount, t.note])];
    const blob = new Blob(['\ufeff' + rows.map((r) => r.join(',')).join('\n')], { type: 'text/csv' });
    const a = document.createElement('a'); a.href = URL.createObjectURL(blob); a.download = 'farmeye-demo-finance.csv'; a.click();
  };
  return (
    <div className="space-y-3 mt-2">
      <div className="grid grid-cols-3 gap-2">
        <SensorTile icon={Egg} label="মোট খরচ" value={taka(exp)} unit="" tone="text-destructive" />
        <SensorTile icon={Egg} label="মোট আয়" value={taka(inc)} unit="" tone="text-primary" />
        <SensorTile icon={Egg} label="খরচ/কেজি" value={liveKg ? taka((exp - inc) / liveKg) : '--'} unit="" tone="text-primary" />
      </div>
      <Card>
        <CardHeader className="pb-2 flex-row justify-between items-center"><CardTitle className="text-base">খাতভিত্তিক খরচ (চলমান ব্যাচ)</CardTitle>
          <Button size="sm" variant="outline" onClick={exportCsv}>CSV ডাউনলোড</Button></CardHeader>
        <CardContent className="h-48 p-2"><ResponsiveContainer><BarChart data={byCat} layout="vertical">
          <XAxis type="number" tick={{ fontSize: 10 }} /><YAxis type="category" dataKey="k" width={90} tick={{ fontSize: 10 }} /><Tooltip />
          <Bar dataKey="v" name="টাকা" fill="hsl(var(--primary))" radius={[0, 4, 4, 0]} />
        </BarChart></ResponsiveContainer></CardContent>
      </Card>
      <Card>
        <CardHeader className="pb-2"><CardTitle className="text-base">খরচ / আয় যোগ</CardTitle></CardHeader>
        <CardContent><form onSubmit={submit} className="grid grid-cols-2 gap-2">
          <Select value={f.kind} onValueChange={(v) => setF({ ...f, kind: v as 'expense' | 'income', category: v === 'income' ? 'মুরগি বিক্রি' : 'খাদ্য' })}>
            <SelectTrigger><SelectValue /></SelectTrigger>
            <SelectContent><SelectItem value="expense">খরচ</SelectItem><SelectItem value="income">আয়</SelectItem></SelectContent>
          </Select>
          <Select value={f.category} onValueChange={(v) => setF({ ...f, category: v })}>
            <SelectTrigger><SelectValue /></SelectTrigger>
            <SelectContent>{(f.kind === 'expense' ? ['খাদ্য', 'বাচ্চা (DOC)', 'ওষুধ ও ভ্যাকসিন', 'বিদ্যুৎ', 'শ্রমিক', 'অন্যান্য'] : ['মুরগি বিক্রি', 'ডিম বিক্রি', 'লিটার বিক্রি']).map((c) => <SelectItem key={c} value={c}>{c}</SelectItem>)}</SelectContent>
          </Select>
          <Input placeholder="টাকা" inputMode="numeric" value={f.amount} onChange={(e) => setF({ ...f, amount: e.target.value })} />
          <Input placeholder="নোট" value={f.note} onChange={(e) => setF({ ...f, note: e.target.value })} />
          <Button type="submit" className="col-span-2">সংরক্ষণ করুন</Button>
        </form></CardContent>
      </Card>
      <Card><CardContent className="p-3 space-y-1 text-sm">
        {s.txns.slice(0, 8).map((t) => (
          <div key={t.id} className="flex justify-between border-b py-1 last:border-0">
            <span>{bn(t.date)} · {t.category}</span>
            <span className={t.kind === 'expense' ? 'text-destructive' : 'text-primary'}>{t.kind === 'expense' ? '−' : '+'}{taka(t.amount)}</span>
          </div>
        ))}
      </CardContent></Card>
    </div>
  );
}

function ThresholdPanel() {
  const { s, d } = useDemo();
  const [t, setT] = useState<Thresholds>(s.thresholds);
  const fields: [keyof Thresholds, string, number, number][] = [
    ['fanOnTemp', 'ফ্যান চালু তাপমাত্রা (°C)', 25, 37],
    ['heaterOnTemp', 'হিটার চালু তাপমাত্রা (°C)', 15, 30],
    ['foggerHum', 'ফগার: আর্দ্রতা সীমা (%)', 30, 80],
    ['nh3Alarm', 'অ্যামোনিয়া অ্যালার্ম (ppm)', 10, 50],
  ];
  const save = () => {
    if (t.heaterOnTemp >= t.fanOnTemp) return toast.error('হিটার তাপমাত্রা ফ্যান তাপমাত্রার চেয়ে কম হতে হবে');
    for (const [k, , min, max] of fields) if (t[k] < min || t[k] > max || isNaN(t[k])) return toast.error(`মান ${bn(min)}–${bn(max)} এর মধ্যে দিন`);
    d({ type: 'thresholds', t }); toast.success('থ্রেশহোল্ড সংরক্ষিত — অটো মোডে প্রযোজ্য');
  };
  return (
    <Card className="mt-2"><CardContent className="p-4 space-y-3">
      {fields.map(([k, label]) => (
        <div key={k}><Label>{label}</Label><Input type="number" value={t[k]} onChange={(e) => setT({ ...t, [k]: +e.target.value })} /></div>
      ))}
      <div className="rounded-lg bg-muted p-2 text-xs flex gap-1.5"><ShieldCheck className="h-4 w-4 text-primary shrink-0" />৩৮°C-এর বেশি হলে আপনার সেটিং যাই হোক, অটো মোডে ফ্যান জোর করে চালু থাকবে।</div>
      <Button onClick={save} className="w-full">সংরক্ষণ করুন</Button>
    </CardContent></Card>
  );
}

function TeamPanel() {
  const { s } = useDemo();
  const members = [
    { name: 'জামান', role: 'org_owner' }, { name: 'করিম', role: 'farm_owner' }, { name: 'রহিম', role: 'worker' }, { name: 'সেলিম', role: 'worker' },
  ] as const;
  const rows = ['দৈনিক লগ ও হিসাব', 'সতর্কতা দেখা ও স্বীকার', 'মোড ও ডিভাইস নিয়ন্ত্রণ', 'অটোমেশন থ্রেশহোল্ড', 'কোম্পানি/অ্যাডমিন প্যানেল'];
  const allowed = (r: string, i: number) => i < 2 || (i < 4 ? r !== 'worker' : r === 'super_admin' || r === 'org_owner');
  return (
    <div className="space-y-3 mt-2">
      <Card><CardContent className="p-3 space-y-1.5">
        {members.map((m) => <div key={m.name} className="flex justify-between text-sm"><span>{m.name}</span><Badge variant="outline">{ROLE_LABEL[m.role]}</Badge></div>)}
      </CardContent></Card>
      <Card>
        <CardHeader className="pb-2"><CardTitle className="text-base">আপনার রোলের ক্ষমতা: {ROLE_LABEL[s.role]}</CardTitle></CardHeader>
        <CardContent className="space-y-1 text-sm">
          {rows.map((r, i) => <div key={r} className="flex justify-between"><span>{r}</span><span>{allowed(s.role, i) ? '✅' : '🔒'}</span></div>)}
        </CardContent>
      </Card>
    </div>
  );
}

function AuditPanel() {
  const { s } = useDemo();
  return (
    <Card className="mt-2"><CardContent className="p-3 space-y-1 text-sm">
      {s.audit.map((a) => (
        <div key={a.id} className="border-b py-1.5 last:border-0">
          <div>{a.action}</div><div className="text-xs text-muted-foreground">{a.who} · {hhmm(a.at)}</div>
        </div>
      ))}
    </CardContent></Card>
  );
}

export default function DemoPage() {
  return <DemoProvider><DemoShell /></DemoProvider>;
}
