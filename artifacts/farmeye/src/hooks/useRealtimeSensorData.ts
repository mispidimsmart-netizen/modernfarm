import { useState, useEffect, useCallback, useContext, useMemo, useRef } from 'react';
import { computeSensorStatusLevels } from '@/lib/sensorStatusLevels';
import { supabase } from '@/integrations/supabase/client';
import { useAuth } from '@/context/AuthContext';
import { SensorData, DeviceStatus, StatusLevel } from '@/lib/types';
import { useFarmSettings, useDeviceStatus } from './useFarmData';
import { useQueryClient } from '@tanstack/react-query';
import { useNotificationSound } from './useNotificationSound';
import { areSoundsEnabled } from '@/components/settings/NotificationSoundCard';
import {
  readCachedSensorData,
  writeCachedSensorData,
  useBrowserOnline,
} from './useOfflineSensorCache';
import { useFarmContext } from '@/context/FarmContext';
import { isDeviceStatusOnline } from '@/lib/deviceFreshness';
import { ShedContext } from './useSheds';

const EMPTY_SENSOR_DATA = (): SensorData => ({
  temperature: 0,
  humidity: 0,
  ammonia: 0,
  waterUsage: 0,
  timestamp: new Date(0),
});

// Selected shed, tolerating components rendered outside ShedProvider.
function useSafeSelectedShedId(): string | null {
  return useContext(ShedContext)?.selectedShedId ?? null;
}

// Helper: prefer farm-scoped realtime filter when a farm is selected, else
// fall back to user-scoped (legacy / no-farm-context callers).
function useSafeSelectedFarmId(): string | null {
  try { return useFarmContext().selectedFarmId; } catch { return null; }
}

// Realtime sensor data with Supabase subscriptions + offline cache fallback
export function useRealtimeSensorData() {
  const { user } = useAuth();
  const queryClient = useQueryClient();
  const browserOnline = useBrowserOnline();
  const selectedFarmId = useSafeSelectedFarmId();
  const selectedShedId = useSafeSelectedShedId();
  // Unique per hook instance so two components mounting this hook never try to
  // reuse (and re-bind callbacks on) the same already-subscribed realtime topic.
  const instanceIdRef = useRef(Math.random().toString(36).slice(2));

  const readScopedCache = useCallback((): SensorData | null => {
    const cached = user?.id ? readCachedSensorData(user.id, selectedFarmId, selectedShedId) : null;
    if (!cached) return null;
    return {
      temperature: cached.temperature,
      humidity: cached.humidity,
      ammonia: cached.ammonia,
      waterUsage: cached.waterUsage,
      timestamp: cached.timestamp,
    };
  }, [user?.id, selectedFarmId, selectedShedId]);

  // Seed initial state from localStorage so the UI shows the last known values
  // immediately on mount — even before the first network round-trip succeeds,
  // and even if the browser is currently offline.
  const [sensorData, setSensorData] = useState<SensorData>(() => readScopedCache() ?? EMPTY_SENSOR_DATA());
  const [isConnected, setIsConnected] = useState(false);

  // Helper: update state AND persist to cache so reloads / offline tabs survive.
  const applyReading = useCallback(
    (data: SensorData) => {
      setSensorData(data);
      if (user?.id) writeCachedSensorData(user.id, data, selectedFarmId, selectedShedId);
    },
    [user?.id, selectedFarmId, selectedShedId]
  );

  // When the browser goes offline, re-hydrate from this scope's cache once
  // (cheap) — the realtime subscription / next fetch overwrites it on return.
  useEffect(() => {
    if (!user?.id) return;
    if (browserOnline) return;
    const cached = readScopedCache();
    if (cached) setSensorData(cached);
  }, [user?.id, browserOnline, readScopedCache]);

  useEffect(() => {
    if (!user?.id) return;

    // Farm or shed changed: never keep showing the previous scope's reading.
    // Show this scope's cached value (or "no data") until the fetch returns.
    setSensorData(readScopedCache() ?? EMPTY_SENSOR_DATA());
    let cancelled = false;

    // Fetch initial latest sensor reading (farm- and shed-scoped if available)
    const fetchLatest = async () => {
      let q = supabase
        .from('sensor_readings')
        .select('*')
        .order('recorded_at', { ascending: false })
        .limit(1);
      if (selectedFarmId) q = q.eq('farm_id', selectedFarmId);
      else q = q.eq('user_id', user.id);
      if (selectedShedId) q = q.eq('shed_id', selectedShedId);
      const { data } = await q.maybeSingle();

      if (data && !cancelled) {
        applyReading({
          temperature: Number(data.temperature),
          humidity: Number(data.humidity),
          ammonia: Number(data.ammonia),
          waterUsage: Number(data.water_usage),
          timestamp: new Date(data.recorded_at),
        });
      }
    };

    fetchLatest();

    // Realtime: a subscription takes ONE server-side filter. With a shed
    // selected we filter by shed_id (the narrowest scope) and re-check the
    // farm on the client; otherwise by farm (or user for legacy callers).
    const channelKey = `${selectedFarmId ?? user.id}_${selectedShedId ?? 'all'}`;
    const filter = selectedShedId
      ? `shed_id=eq.${selectedShedId}`
      : selectedFarmId
        ? `farm_id=eq.${selectedFarmId}`
        : `user_id=eq.${user.id}`;
    const channel = supabase
      .channel(`sensor_readings_${channelKey}_${instanceIdRef.current}`)
      .on(
        'postgres_changes',
        {
          event: 'INSERT',
          schema: 'public',
          table: 'sensor_readings',
          filter,
        },
        (payload) => {
          const data = payload.new;
          if (selectedFarmId && data.farm_id && data.farm_id !== selectedFarmId) return;
          if (selectedShedId && data.shed_id !== selectedShedId) return;
          applyReading({
            temperature: Number(data.temperature),
            humidity: Number(data.humidity),
            ammonia: Number(data.ammonia),
            waterUsage: Number(data.water_usage),
            timestamp: new Date(data.recorded_at),
          });
        }
      )
      .subscribe((status) => {
        setIsConnected(status === 'SUBSCRIBED');
      });

    return () => {
      cancelled = true;
      supabase.removeChannel(channel);
    };
  }, [user?.id, selectedFarmId, selectedShedId, applyReading, readScopedCache]);

  // hasRealData = a real reading exists AND it is fresh (within last 1 hour).
  // Stale readings (e.g. ESP32 offline for days) must NOT drive UI values or
  // advisories — otherwise farmers see weeks-old "25°C" as if it were live.
  // hasAnyData = ever received a real reading (used to distinguish "never
  // connected" vs "device offline").
  const FRESH_WINDOW_MS = 60 * 60 * 1000; // 1 hour
  const ageMs = Date.now() - sensorData.timestamp.getTime();
  const hasAnyData = sensorData.timestamp.getTime() > 0;
  const hasRealData = hasAnyData && ageMs < FRESH_WINDOW_MS;

  return {
    sensorData,
    isConnected,
    hasRealData,
    hasAnyData,
    lastSeenAt: hasAnyData ? sensorData.timestamp : null,
    ageMs: hasAnyData ? ageMs : null,
    browserOnline,
  };
}

// Realtime device status with Supabase subscriptions
// Adds an `isDeviceOnline` flag derived from `updated_at` freshness so that
// UI consumers can show a single, consistent "অফলাইন" fallback for ALL relays
// when the ESP32 hasn't reported in (Hardware-as-Source-of-Truth: if the
// device is silent, cloud-side relay flags cannot be trusted).
export function useRealtimeDeviceStatus() {
  const instanceIdRef = useRef(Math.random().toString(36).slice(2));
  const { user } = useAuth();
  const selectedFarmId = useSafeSelectedFarmId();
  const selectedShedId = useSafeSelectedShedId();
  const { data: initialStatus, isLoading } = useDeviceStatus(selectedShedId);
  const queryClient = useQueryClient();
  const browserOnline = useBrowserOnline();

  // Tick every 15s so `ageMs`/`isDeviceOnline` recompute and the UI flips
  // from "অফলাইন" → "লাইভ" (or vice-versa) automatically as time passes,
  // even without any new realtime event.
  const [, setTick] = useState(0);
  useEffect(() => {
    const t = setInterval(() => setTick((n) => (n + 1) % 1_000_000), 15_000);
    return () => clearInterval(t);
  }, []);

  // Helper: force a fresh fetch of device_status (used on reconnect / focus)
  const refreshDeviceStatus = useCallback(() => {
    queryClient.invalidateQueries({ queryKey: ['device_status'] });
  }, [queryClient]);

  useEffect(() => {
    if (!user?.id) return;

    // Subscribe to device_status changes (ESP32 heartbeat / relay updates)
    // AND to sensor_readings INSERTs — when the device wakes up the FIRST
    // signal is usually a new sensor row, which should immediately re-pull
    // device_status so the UI flips back to live.
    const channelKey = `${selectedFarmId ?? user.id}_${selectedShedId ?? 'all'}`;
    const dsFilter = selectedShedId
      ? `shed_id=eq.${selectedShedId}`
      : selectedFarmId
        ? `farm_id=eq.${selectedFarmId}`
        : `user_id=eq.${user.id}`;
    const channel = supabase
      .channel(`device_status_${channelKey}_${instanceIdRef.current}`)
      .on(
        'postgres_changes',
        {
          event: '*',
          schema: 'public',
          table: 'device_status',
          filter: dsFilter,
        },
        () => refreshDeviceStatus()
      )
      .on(
        'postgres_changes',
        {
          event: 'INSERT',
          schema: 'public',
          table: 'sensor_readings',
          filter: dsFilter,
        },
        () => refreshDeviceStatus()
      )
      .subscribe((status) => {
        // When realtime (re)connects after a drop, refetch immediately so
        // we don't keep showing stale "offline" data.
        if (status === 'SUBSCRIBED') {
          refreshDeviceStatus();
        }
      });

    // Browser-level recovery: tab regains focus, network comes back, or
    // the page becomes visible → re-poll once. Cheap and catches every
    // case Supabase realtime might miss (laptop wake, mobile resume, etc.)
    const onFocus = () => refreshDeviceStatus();
    const onVisible = () => {
      if (document.visibilityState === 'visible') refreshDeviceStatus();
    };
    const onOnline = () => refreshDeviceStatus();

    window.addEventListener('focus', onFocus);
    window.addEventListener('online', onOnline);
    document.addEventListener('visibilitychange', onVisible);

    return () => {
      supabase.removeChannel(channel);
      window.removeEventListener('focus', onFocus);
      window.removeEventListener('online', onOnline);
      document.removeEventListener('visibilitychange', onVisible);
    };
  }, [user?.id, selectedFarmId, selectedShedId, refreshDeviceStatus]);

  // When the browser flips back to "online", also force a refetch (covers
  // the case where the listener above mounted while already offline).
  useEffect(() => {
    if (browserOnline) refreshDeviceStatus();
  }, [browserOnline, refreshDeviceStatus]);

  // ── Online/offline detection ──
  // ONLY `last_device_ack_at` (written by the ESP32 heartbeat) proves a board
  // is alive. `updated_at` must NEVER be used as a fallback: cloud-side writes
  // (and the signup trigger that seeds a device_status row) bump it, which made
  // brand-new accounts with no controller at all appear "লাইভ সংযুক্ত".
  const ackRaw = (initialStatus as any)?.last_device_ack_at ?? null;
  const lastAckAt = ackRaw ? new Date(ackRaw) : null;
  const ageMs = lastAckAt ? Date.now() - lastAckAt.getTime() : null;
  const isDeviceOnline = isDeviceStatusOnline(initialStatus as any);

  // Hardware-as-Source-of-Truth: relay state is ALWAYS the actual column the
  // ESP32 reports — in MANUAL and AUTO alike. (Previously MANUAL substituted
  // `desired_*`, which made the Control page show OFF while the Dashboard
  // device summary — reading actual — showed ON for the same relay.)
  const resolveState = (actual: boolean, _desired?: boolean | null): boolean => {
    // Device offline → cannot trust ANY relay state. Force OFF/false so UI
    // never shows misleading "চালু" while ESP32 is silent.
    if (!isDeviceOnline) return false;
    return actual;
  };

  const status: DeviceStatus = initialStatus ? {
    power: isDeviceOnline ? initialStatus.power_on : false,
    fan: resolveState(initialStatus.fan_on, initialStatus.desired_fan_on),
    light: resolveState(initialStatus.light_on, initialStatus.desired_light_on),
    alarm: resolveState(initialStatus.alarm_on, initialStatus.desired_alarm_on),
    heater: resolveState(initialStatus.heater_on ?? false, initialStatus.desired_heater_on),
    circulation_fan: resolveState(initialStatus.circulation_fan_on ?? false, initialStatus.desired_circulation_fan_on),
    fogger: resolveState(initialStatus.fogger_on ?? false, initialStatus.desired_fogger_on),
    ceilingFan: resolveState(initialStatus.ceiling_fan_on ?? false, initialStatus.desired_ceiling_fan_on),
    sprinkler: resolveState(initialStatus.sprinkler_on ?? false, initialStatus.desired_sprinkler_on),
  } : {
    power: false,
    fan: false,
    light: false,
    alarm: false,
    heater: false,
    circulation_fan: false,
    fogger: false,
    ceilingFan: false,
    sprinkler: false,
  };

  const manualOverride = initialStatus?.manual_override || initialStatus?.desired_manual_override || false;

  return {
    status,
    manualOverride,
    isLoading,
    isDeviceOnline,
    lastAckAt,
    ageMs,
    refreshDeviceStatus,
  };
}

// Realtime alerts subscription with sound support
export function useRealtimeAlerts() {
  const instanceIdRef = useRef(Math.random().toString(36).slice(2));
  const { user } = useAuth();
  const queryClient = useQueryClient();
  const { playSound } = useNotificationSound();
  const lastAlertIdRef = useRef<string | null>(null);
  const selectedFarmId = useSafeSelectedFarmId();

  useEffect(() => {
    if (!user?.id) return;

    const channelKey = selectedFarmId ?? user.id;
    const aFilter = selectedFarmId
      ? `farm_id=eq.${selectedFarmId}`
      : `user_id=eq.${user.id}`;
    const channel = supabase
      .channel(`alerts_${channelKey}_${instanceIdRef.current}`)
      .on(
        'postgres_changes',
        { event: 'INSERT', schema: 'public', table: 'alerts', filter: aFilter },
        (payload) => {
          const newAlert = payload.new as { id: string; severity: string };
          if (newAlert.id !== lastAlertIdRef.current && areSoundsEnabled()) {
            lastAlertIdRef.current = newAlert.id;
            if (newAlert.severity === 'danger') playSound('danger');
            else playSound('warning');
          }
          queryClient.invalidateQueries({ queryKey: ['alerts'] });
        }
      )
      .on(
        'postgres_changes',
        { event: 'UPDATE', schema: 'public', table: 'alerts', filter: aFilter },
        () => { queryClient.invalidateQueries({ queryKey: ['alerts'] }); }
      )
      .on(
        'postgres_changes',
        { event: 'DELETE', schema: 'public', table: 'alerts', filter: aFilter },
        () => { queryClient.invalidateQueries({ queryKey: ['alerts'] }); }
      )
      .subscribe();

    return () => {
      supabase.removeChannel(channel);
    };
  }, [user?.id, selectedFarmId, queryClient, playSound]);
}

// Get status levels based on farm settings (shared pure logic — see
// src/lib/sensorStatusLevels.ts). Behaviour unchanged.
export function useRealtimeStatusLevels(sensorData: SensorData) {
  const { data: settings } = useFarmSettings();
  return useMemo(
    () => computeSensorStatusLevels(sensorData, settings),
    [sensorData.temperature, sensorData.humidity, sensorData.ammonia, sensorData.waterUsage, settings]
  );
}

