import { useEffect } from 'react';
import { useQuery, useQueryClient } from '@tanstack/react-query';
import { supabase } from '@/integrations/supabase/client';
import { useRealtimeInstanceId } from '@/lib/realtimeChannel';

export type CommandLogStatus = 'pending' | 'sent' | 'acked' | 'failed' | 'expired';

export interface DeviceCommandLogFilters {
  farmId?: string;
  shedId?: string;
  deviceName?: string;
  status?: CommandLogStatus | 'all';
  searchQuery?: string;
  dateFrom?: string;
  dateTo?: string;
  allowAllFarms?: boolean;
}

export interface DeviceCommandLogEntry {
  id: string;
  command_id: string;
  client_request_id: string | null;
  command_type: string;
  command_value: boolean;
  device_name: string;
  status: string;
  source: string | null;
  retry_count: number;
  max_retries: number;
  error_message: string | null;
  user_id: string;
  farm_id: string | null;
  shed_id: string | null;
  created_at: string;
  sent_at: string | null;
  acked_at: string | null;
  expired_at: string | null;
}

const PAGE_SIZE = 200;

export function useDeviceCommandLog(filters: DeviceCommandLogFilters = {}) {
  const qc = useQueryClient();

  // Realtime: subscribe to device_command_log changes for the active farm
  // (or globally when no farm filter is set). Falls back gracefully via the
  // existing 5s polling if realtime drops.
  const isScopeAllowed = !!filters.farmId || !!filters.allowAllFarms;
  const rtId = useRealtimeInstanceId();
  useEffect(() => {
    if (!isScopeAllowed) return;
    const farmId = filters.farmId;
    const shedId = filters.shedId;
    const channelKey = shedId ? `shed_${shedId}` : (farmId ?? 'all');
    const filter = shedId
      ? `shed_id=eq.${shedId}`
      : farmId
        ? `farm_id=eq.${farmId}`
        : undefined;
    const ch = supabase
      .channel(`device_command_log_${channelKey}_${rtId}`)
      .on(
        'postgres_changes',
        {
          event: '*',
          schema: 'public',
          table: 'device_command_log',
          ...(filter ? { filter } : {}),
        },
        () => {
          qc.invalidateQueries({ queryKey: ['device-command-log'] });
        }
      )
      .subscribe();
    return () => {
      supabase.removeChannel(ch);
    };
  }, [filters.farmId, filters.shedId, isScopeAllowed, qc, rtId]);

  return useQuery({
    queryKey: ['device-command-log', filters],
    enabled: isScopeAllowed,
    queryFn: async (): Promise<DeviceCommandLogEntry[]> => {
      let query = supabase
        .from('device_command_log')
        .select('*')
        .order('created_at', { ascending: false })
        .limit(PAGE_SIZE);

      if (filters.farmId) query = query.eq('farm_id', filters.farmId);
      if (filters.shedId) query = query.eq('shed_id', filters.shedId);
      if (filters.deviceName) query = query.eq('device_name', filters.deviceName);
      if (filters.status && filters.status !== 'all') query = query.eq('status', filters.status);
      if (filters.dateFrom) query = query.gte('created_at', filters.dateFrom);
      if (filters.dateTo) query = query.lte('created_at', filters.dateTo);

      const { data, error } = await query;
      if (error) {
        console.error('[useDeviceCommandLog]', error);
        throw error;
      }

      const rows = (data || []) as DeviceCommandLogEntry[];

      if (filters.searchQuery) {
        const q = filters.searchQuery.toLowerCase().trim();
        return rows.filter(
          r =>
            r.command_type?.toLowerCase().includes(q) ||
            r.device_name?.toLowerCase().includes(q) ||
            r.command_id?.toLowerCase().includes(q),
        );
      }

      return rows;
    },
    // Realtime now drives freshness; keep a slow safety-net poll (30s)
    // instead of the previous 5s flood.
    staleTime: 10 * 1000,
    refetchInterval: 30_000,
    refetchIntervalInBackground: false,
  });
}

/** Returns the distinct device names from the command log for a farm (filter dropdown). */
export function useDeviceCommandDevices(farmId?: string, allowAllFarms?: boolean) {
  return useQuery({
    queryKey: ['device-command-log-devices', farmId, allowAllFarms],
    enabled: !!farmId || !!allowAllFarms,
    queryFn: async (): Promise<string[]> => {
      let query = supabase
        .from('device_command_log')
        .select('device_name')
        .order('created_at', { ascending: false })
        .limit(500);
      if (farmId) query = query.eq('farm_id', farmId);
      const { data, error } = await query;
      if (error) throw error;
      const set = new Set<string>();
      (data || []).forEach((r: any) => r.device_name && set.add(r.device_name));
      return Array.from(set).sort();
    },
    staleTime: 60 * 1000,
  });
}
