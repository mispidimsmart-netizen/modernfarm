import { useContext } from 'react';
import { useQuery } from '@tanstack/react-query';
import { supabase } from '@/integrations/supabase/client';
import { useAuth } from '@/context/AuthContext';
import { useFarmContextSafe } from '@/context/FarmContext';
import { ShedContext } from '@/hooks/useSheds';
import { toSensorHistoryPoints, type SensorHistoryPoint } from '@/lib/sensorHistory';

export type { SensorHistoryPoint };

/**
 * Chart history for the SELECTED farm (and shed, when one is picked).
 * Readings are farm-scoped: filtering by the viewer's user_id mixed farms for
 * an owner and returned nothing for org admins / workers. Access is enforced
 * by row-level security on farm membership.
 */
export function useSensorHistory(hours: number = 24) {
  const { user } = useAuth();
  const selectedFarmId = useFarmContextSafe()?.selectedFarmId ?? null;
  const selectedShedId = useContext(ShedContext)?.selectedShedId ?? null;

  return useQuery({
    queryKey: ['sensor_history', user?.id, selectedFarmId, selectedShedId, hours],
    queryFn: async (): Promise<SensorHistoryPoint[]> => {
      if (!user || !selectedFarmId) return [];

      const startTime = new Date();
      startTime.setHours(startTime.getHours() - hours);

      // Most recent 100 records (DESC); the transform reverses for chart display
      let query = supabase
        .from('sensor_readings')
        .select('temperature, humidity, ammonia, water_usage, recorded_at')
        .eq('farm_id', selectedFarmId)
        .gte('recorded_at', startTime.toISOString());
      if (selectedShedId) query = query.eq('shed_id', selectedShedId);

      const { data, error } = await query
        .order('recorded_at', { ascending: false })
        .limit(100);

      if (error) throw error;

      return toSensorHistoryPoints(data);
    },
    enabled: !!user && !!selectedFarmId,
    refetchInterval: 60000, // Refresh every minute
  });
}
