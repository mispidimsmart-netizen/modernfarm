import { useQuery } from '@tanstack/react-query';
import { sensorScope } from '@/lib/sensorScope';
import { useSensorScopeFarmId } from '@/hooks/useSensorScope';
import { supabase } from '@/integrations/supabase/client';
import { useAuth } from '@/context/AuthContext';
import { useEggProduction, useFeedConsumption, useFeedInventory, useExpenses } from './useFarmManagement';
import { buildCostAnalytics, DEFAULT_RATES, type CostAnalytics } from '@/lib/costAnalytics';

// Pure maths live in src/lib/costAnalytics.ts (SSOT). Re-exported for compatibility.
export type { CostAnalytics };

/**
 * Layer cost analytics — data fetching only; all calculations are delegated
 * to the pure helpers in `@/lib/costAnalytics`.
 */
export function useCostAnalytics(days: number = 30): CostAnalytics {
  const { user } = useAuth();
  const scopeFarmId = useSensorScopeFarmId();
  const { data: eggProduction } = useEggProduction(days);
  const { data: feedConsumption } = useFeedConsumption(days);
  const { data: feedInventory } = useFeedInventory();
  const { data: expenses } = useExpenses(days);

  // Sensor readings power both water usage and fan runtime estimates
  const { data: sensorLogs } = useQuery({
    queryKey: ['sensor-logs-analytics', user?.id, scopeFarmId, days],
    queryFn: async () => {
      const startDate = new Date();
      startDate.setDate(startDate.getDate() - days);

      const { data, error } = await supabase
        .from('sensor_readings')
        .select('recorded_at, water_usage')
        .match(sensorScope(user!.id, scopeFarmId))
        .gte('recorded_at', startDate.toISOString())
        .order('recorded_at', { ascending: true });

      if (error) throw error;
      return data;
    },
    enabled: !!user && !!scopeFarmId,
  });

  // Current device status for fan speed (farm-scoped)
  const { data: deviceStatus } = useQuery({
    queryKey: ['device-status-current', user?.id, scopeFarmId],
    queryFn: async () => {
      if (!user || !scopeFarmId) return null;

      const { data, error } = await supabase
        .from('device_status')
        .select('fan_on, fan_speed, updated_at')
        .eq('farm_id', scopeFarmId)
        .order('updated_at', { ascending: false })
        .limit(1)
        .maybeSingle();

      if (error) throw error;
      return data;
    },
    enabled: !!user && !!scopeFarmId,
  });

  return buildCostAnalytics({
    sensorLogs: sensorLogs ?? undefined,
    deviceStatus,
    eggProduction,
    feedConsumption,
    feedInventory,
    expenses,
    days,
  });
}
