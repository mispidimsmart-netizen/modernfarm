import { useQuery, useMutation, useQueryClient } from '@tanstack/react-query';
import { useEffect } from 'react';
import { supabase } from '@/integrations/supabase/client';
import { useAuth } from '@/context/AuthContext';
import { useFarmContext } from '@/context/FarmContext';
import { useRealtimeInstanceId } from '@/lib/realtimeChannel';

export interface DeviceHealth {
  id: string;
  device_token_id: string;
  user_id: string;
  shed_id: string | null;
  wifi_signal_strength: number | null;
  uptime_seconds: number | null;
  free_memory_bytes: number | null;
  cpu_temperature: number | null;
  power_source: string;
  battery_percentage: number | null;
  battery_capacity_wh: number | null;
  power_consumption_w: number | null;
  firmware_version: string | null;
  last_restart_at: string | null;
  error_count: number;
  last_error_message: string | null;
  is_online: boolean;
  last_seen_at: string;
  created_at: string;
  updated_at: string;
  // Fail-safe mode fields
  failsafe_mode: boolean;
  failsafe_activated_at: string | null;
  last_cloud_sync_at: string | null;
  cached_settings_version: number;
  // Production reliability fields v6.0
  restart_reason: string | null;
  restart_count: number | null;
  last_power_event_at: string | null;
  power_event_type: string | null;
  safe_mode_until: string | null;
  gas_sensor_warmup_done: boolean | null;
  gas_sensor_warmup_start: string | null;
  last_age_sync_at: string | null;
  offline_buffer_count: number | null;
  ota_status: string | null;
  ota_progress: number | null;
  ota_version_available: string | null;
  ota_last_check_at: string | null;
  online_duration_seconds: number | null;
  offline_duration_seconds: number | null;
  total_restarts: number | null;
  ammonia_avg_10: number | null;
  power_voltage_rms: number | null;
  consecutive_high_ammonia: number | null;
  // Broiler age source tracking
  broiler_age_source: string | null;
  last_server_age_sync_at: string | null;
  // Water monitoring fields
  water_anomaly_consecutive_count: number | null;
  water_last_2h_avg: number | null;
  water_24h_rolling_avg: number | null;
}

export interface DeviceToken {
  id: string;
  user_id: string;
  device_name: string;
  shed_id: string | null;
  is_active: boolean;
  last_seen_at: string | null;
  created_at: string;
  mqtt_enabled: boolean;
  secret_version: number;
}

type DeviceTokenUpdate = Partial<Pick<
  DeviceToken,
  'device_name' | 'shed_id' | 'is_active' | 'mqtt_enabled'
>>;

// Fetch all device tokens for the active farm (fallback to user if no farm selected)
export function useDeviceTokens() {
  const { user } = useAuth();
  const { selectedFarmId } = useFarmContext();
  
  return useQuery({
    queryKey: ['device_tokens', user?.id, selectedFarmId],
    queryFn: async () => {
      if (!user) return [];
      let q = supabase
        .from('device_tokens')
        .select('id, user_id, device_name, shed_id, is_active, last_seen_at, created_at, mqtt_enabled, secret_version');
      q = selectedFarmId ? q.eq('farm_id', selectedFarmId) : q.eq('user_id', user.id);
      const { data, error } = await q.order('created_at', { ascending: false });
      if (error) throw error;
      return data as DeviceToken[];
    },
    enabled: !!user,
  });
}

// Fetch device health for all devices in the active farm
export function useAllDeviceHealth() {
  const { user } = useAuth();
  const { selectedFarmId } = useFarmContext();
  const queryClient = useQueryClient();
  
  const query = useQuery({
    queryKey: ['device_health', user?.id, selectedFarmId],
    queryFn: async () => {
      if (!user) return [];
      let q = supabase
        .from('device_health')
        .select('*');
      q = selectedFarmId ? q.eq('farm_id', selectedFarmId) : q.eq('user_id', user.id);
      const { data, error } = await q.order('last_seen_at', { ascending: false });
      if (error) throw error;
      return data as DeviceHealth[];
    },
    enabled: !!user,
    refetchInterval: 30000, // Refetch every 30 seconds
  });

  const rtId = useRealtimeInstanceId();
  // Subscribe to realtime updates (throttled to prevent UI freezes on bursty updates)
  useEffect(() => {
    if (!user?.id) return;

    let timer: ReturnType<typeof setTimeout> | null = null;
    let lastRun = 0;
    const MIN_INTERVAL = 1500; // ms
    const TRAIL_DELAY = 400;   // ms

    const scheduleInvalidate = () => {
      const now = Date.now();
      const sinceLast = now - lastRun;
      const wait = Math.max(TRAIL_DELAY, MIN_INTERVAL - sinceLast);
      if (timer) return;
      timer = setTimeout(() => {
        timer = null;
        lastRun = Date.now();
        queryClient.invalidateQueries({
          queryKey: ['device_health'],
          refetchType: 'active',
        });
      }, wait);
    };

    const channelScope = selectedFarmId ?? user.id;
    const dhFilter = selectedFarmId ? `farm_id=eq.${selectedFarmId}` : `user_id=eq.${user.id}`;
    const channel = supabase
      .channel(`device_health_${channelScope}_${rtId}`)
      .on(
        'postgres_changes',
        {
          event: '*',
          schema: 'public',
          table: 'device_health',
          filter: dhFilter,
        },
        scheduleInvalidate,
      )
      .subscribe();

    return () => {
      if (timer) clearTimeout(timer);
      supabase.removeChannel(channel);
    };
  }, [user?.id, selectedFarmId, queryClient, rtId]);

  return query;
}

export function useAddDeviceToken() {
  const queryClient = useQueryClient();
  const { user } = useAuth();
  const { selectedFarmId } = useFarmContext();
  
  return useMutation({
    mutationFn: async (device: { device_name: string; shed_id?: string }) => {
      if (!user) throw new Error('Not authenticated');
      let targetFarmId = selectedFarmId;
      if (!targetFarmId) {
        const { data: farm, error: farmError } = await supabase
          .from('farms')
          .select('id')
          .eq('owner_id', user.id)
          .eq('is_active', true)
          .limit(1)
          .maybeSingle();
        if (farmError) throw farmError;
        targetFarmId = farm?.id ?? null;
      }
      if (!targetFarmId) throw new Error('No active farm found');

      const { data, error } = await supabase.rpc('create_legacy_device_token', {
        _farm_id: targetFarmId,
        _shed_id: device.shed_id || undefined,
        _device_name: device.device_name,
      });
      if (error) throw error;
      return data as { id: string; token: string };
    },
    onSuccess: () => {
      queryClient.invalidateQueries({ queryKey: ['device_tokens'] });
    },
  });
}

// Update device token (e.g., assign to shed)
export function useUpdateDeviceToken() {
  const queryClient = useQueryClient();
  
  return useMutation({
    mutationFn: async ({ id, ...updates }: DeviceTokenUpdate & { id: string }) => {
      const { error } = await supabase
        .from('device_tokens')
        .update(updates)
        .eq('id', id);
      if (error) throw error;
    },
    onSuccess: () => {
      queryClient.invalidateQueries({ queryKey: ['device_tokens'] });
    },
  });
}

// Delete device token
export function useDeleteDeviceToken() {
  const queryClient = useQueryClient();
  
  return useMutation({
    mutationFn: async (id: string) => {
      const { error } = await supabase
        .from('device_tokens')
        .delete()
        .eq('id', id);
      if (error) throw error;
    },
    onSuccess: () => {
      queryClient.invalidateQueries({ queryKey: ['device_tokens'] });
      queryClient.invalidateQueries({ queryKey: ['device_health'] });
    },
  });
}

// Pure helpers live in @/lib/deviceHealthStatus; re-exported for backward compatibility
export {
  getSignalStrengthLabel,
  formatUptime,
  formatDuration,
  getRestartReasonLabel,
  getOTAStatusLabel,
  isDeviceOffline,
} from '@/lib/deviceHealthStatus';
