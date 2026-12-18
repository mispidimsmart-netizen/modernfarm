import { useQuery } from '@tanstack/react-query';
import { sensorScope } from '@/lib/sensorScope';
import { useSensorScopeFarmId } from '@/hooks/useSensorScope';
import { supabase } from '@/integrations/supabase/client';
import { useAuth } from '@/context/AuthContext';
import { useSheds } from './useSheds';
import { DeviceHealth } from './useDeviceHealth';
import { isDeviceOnline } from '@/lib/deviceFreshness';
import { deriveManualMode } from '@/lib/manualMode';
import { calculateHSI, HSI_THRESHOLDS_BY_FLOCK, DEFAULT_HSI_THRESHOLDS } from '@/lib/heatStressIndex';


export interface ShedOverview {
  id: string;
  name: string;
  name_en: string;
  is_active: boolean;
  // Latest sensor readings
  temperature: number | null;
  humidity: number | null;
  ammonia: number | null;
  waterUsage: number | null;
  lastReading: string | null;
  // Calculated HSI (Heat Stress Index)
  hsi: number | null;
  hsiLevel: 'normal' | 'mild' | 'moderate' | 'severe' | 'emergency';
  // Device status
  isOnline: boolean;
  mode: 'AUTO' | 'MANUAL' | 'FAIL_SAFE' | 'OFFLINE';
  failsafeMode: boolean;
  lastSyncAt: string | null;
}

// Get the primary device for a shed (most recently seen)
function getPrimaryDeviceForShed(devices: DeviceHealth[], shedId: string): DeviceHealth | null {
  const shedDevices = devices.filter(d => d.shed_id === shedId);
  if (shedDevices.length === 0) return null;
  
  return shedDevices.reduce((latest, device) => {
    if (!latest.last_seen_at) return device;
    if (!device.last_seen_at) return latest;
    return new Date(device.last_seen_at) > new Date(latest.last_seen_at) ? device : latest;
  });
}

// Fetch latest sensor readings per shed
export function useMultiShedData() {
  const { user } = useAuth();
  const scopeFarmId = useSensorScopeFarmId();
  const { data: sheds } = useSheds();
  const shedIdKey = (sheds ?? []).map(s => s.id).join(',');

  return useQuery({
    queryKey: ['multi-shed-overview', user?.id, scopeFarmId, shedIdKey],
    queryFn: async (): Promise<ShedOverview[]> => {
      if (!user || !sheds || sheds.length === 0) return [];
      
      const shedIds = sheds.map(s => s.id);
      
      // Fetch latest reading per shed (avoids noisy sheds starving quiet ones),
      // device_status, device_health, and farm automation mode in parallel
      const [perShedReadings, statusRes, healthRes, settingsRes] = await Promise.all([
        Promise.all(
          shedIds.map((id) =>
            supabase
              .from('sensor_readings')
              .select('*')
              .match(sensorScope(user.id, scopeFarmId))
              .eq('shed_id', id)
              .order('recorded_at', { ascending: false })
              .limit(1)
              .maybeSingle()
          )
        ),
        supabase
          .from('device_status')
          .select('shed_id, manual_override, desired_manual_override')
          .match(sensorScope(user.id, scopeFarmId))
          .in('shed_id', shedIds),
        supabase
          .from('device_health')
          .select('*')
          .match(scopeFarmId ? { farm_id: scopeFarmId } : { user_id: user.id })
          .order('last_seen_at', { ascending: false }),
        supabase
          .from('farm_settings')
          .select('automation_mode')
          .match(scopeFarmId ? { farm_id: scopeFarmId } : { user_id: user.id })
          .limit(1)
          .maybeSingle(),
      ]);

      const firstErr = perShedReadings.find((r) => r.error)?.error;
      if (firstErr) throw firstErr;
      const statusRows = statusRes.error ? [] : (statusRes.data || []);
      const allDeviceHealth = (healthRes.error ? [] : (healthRes.data || [])) as DeviceHealth[];
      const farmSettings = settingsRes.error ? null : settingsRes.data;

      const statusByShed: Record<string, { manual_override?: boolean | null; desired_manual_override?: boolean | null }> = {};
      for (const row of statusRows) {
        if (row.shed_id) statusByShed[row.shed_id] = row;
      }

      const latestByShed: Record<string, NonNullable<(typeof perShedReadings)[0]['data']>> = {};
      shedIds.forEach((id, idx) => {
        const row = perShedReadings[idx]?.data;
        if (row) latestByShed[id] = row;
      });
      
      // Build shed overviews
      return sheds.map(shed => {
        const reading = latestByShed[shed.id];
        const device = allDeviceHealth ? getPrimaryDeviceForShed(allDeviceHealth, shed.id) : null;
        
        // Canonical HSI calculation & thresholds matching firmware
        const flockType = (shed as { farm_type?: string | null }).farm_type === 'broiler' ? 'broiler' : 'layer';
        const thresholds = HSI_THRESHOLDS_BY_FLOCK[flockType] ?? DEFAULT_HSI_THRESHOLDS;
        const hsiResult = reading
          ? calculateHSI(Number(reading.temperature), Number(reading.humidity), thresholds)
          : null;
        const hsi = hsiResult ? hsiResult.index : null;
        const hsiLevel: ShedOverview['hsiLevel'] = hsiResult ? hsiResult.level : 'normal';
        
        // Determine mode from health + device_status + farm_settings
        const shedStatus = statusByShed[shed.id];
        const isManual = deriveManualMode({
          automationMode: farmSettings?.automation_mode,
          desiredManualOverride: !!shedStatus?.desired_manual_override,
          manualOverride: !!shedStatus?.manual_override,
        });
        let mode: ShedOverview['mode'] = 'OFFLINE';
        if (device) {
          if (!isDeviceOnline(device as any)) {
            mode = 'OFFLINE';
          } else if (device.failsafe_mode) {
            mode = 'FAIL_SAFE';
          } else {
            mode = isManual ? 'MANUAL' : 'AUTO';
          }
        }
        
        return {
          id: shed.id,
          name: shed.name,
          name_en: shed.name_en,
          is_active: shed.is_active,
          temperature: reading ? Number(reading.temperature) : null,
          humidity: reading ? Number(reading.humidity) : null,
          ammonia: reading ? Number(reading.ammonia) : null,
          waterUsage: reading ? Number(reading.water_usage) : null,
          lastReading: reading?.recorded_at || null,
          hsi,
          hsiLevel,
          // Shared freshness rule: a stale board is offline everywhere in the UI.
          isOnline: isDeviceOnline(device ?? null),

          mode,
          failsafeMode: device?.failsafe_mode ?? false,
          lastSyncAt: device?.last_cloud_sync_at || null,
        };
      });
    },
    enabled: !!user && !!sheds && sheds.length > 0,
    refetchInterval: 15000, // Refresh every 15 seconds
  });
}

export function getHSIEmoji(level: ShedOverview['hsiLevel']): string {
  switch (level) {
    case 'emergency':
    case 'severe':
      return '🔴';
    case 'moderate':
    case 'mild':
      return '🟡';
    default:
      return '🟢';
  }
}

// Get mode badge color
export function getModeColorClass(mode: ShedOverview['mode']): string {
  switch (mode) {
    case 'AUTO':
      return 'bg-primary/10 text-primary';
    case 'MANUAL':
      return 'bg-secondary/10 text-secondary';
    case 'FAIL_SAFE':
      return 'bg-amber-500/10 text-amber-600';
    case 'OFFLINE':
      return 'bg-muted text-muted-foreground';
  }
}
