import { useMemo } from 'react';
import { useRealtimeSensorData, useRealtimeDeviceStatus } from '@/hooks/useRealtimeSensorData';
import { useSensorValidation } from '@/hooks/useSensorValidation';

/** Single shared farm health score — used by the top strip AND the dashboard card. */
export function useFarmHealthScore() {
  const { sensorData, isConnected, hasRealData } = useRealtimeSensorData();
  const { status: deviceStatus, isDeviceOnline } = useRealtimeDeviceStatus();
  const { issues: sensorIssues } = useSensorValidation(sensorData);

  const result = useMemo(() => {
    if (!hasRealData) {
      return {
        score: 0,
        breakdown: { temperature: 0, humidity: 0, ammonia: 0, sensors: 0, devices: 0 },
        trend: 'stable' as const,
        label: { bn: 'সেন্সর ডেটা নেই 📡', en: 'No sensor data 📡' },
      };
    }
    const temp = sensorData.temperature, hum = sensorData.humidity, ammonia = sensorData.ammonia;
    const tempScore = temp < 18 || temp > 35 ? 20 : temp < 20 || temp > 32 ? 50 : temp < 22 || temp > 30 ? 75 : 100;
    const humScore = hum < 30 || hum > 90 ? 20 : hum < 40 || hum > 80 ? 50 : hum < 50 || hum > 70 ? 75 : 100;
    const ammoniaScore = ammonia > 25 ? 10 : ammonia > 20 ? 30 : ammonia > 15 ? 60 : ammonia > 10 ? 80 : 100;
    const sensorScore = sensorIssues.length > 2 ? 30 : sensorIssues.length > 0 ? 70 : 100;
    let deviceScore = 20;
    if (isConnected) {
      const active = [deviceStatus.power, deviceStatus.fan, deviceStatus.light].filter(Boolean).length;
      deviceScore = active > 0 ? 100 : 70;
    }
    const score = Math.round(tempScore * 0.3 + humScore * 0.2 + ammoniaScore * 0.25 + sensorScore * 0.15 + deviceScore * 0.1);
    const trend: 'up' | 'down' | 'stable' = score > 80 ? 'up' : score < 50 ? 'down' : 'stable';
    const label = score >= 90 ? { bn: 'চমৎকার! 🌟', en: 'Excellent! 🌟' }
      : score >= 75 ? { bn: 'ভালো 👍', en: 'Good 👍' }
      : score >= 50 ? { bn: 'মোটামুটি ⚠️', en: 'Fair ⚠️' }
      : { bn: 'সমস্যা আছে 🚨', en: 'Needs Attention 🚨' };
    return { score, breakdown: { temperature: tempScore, humidity: humScore, ammonia: ammoniaScore, sensors: sensorScore, devices: deviceScore }, trend, label };
  }, [sensorData, deviceStatus, sensorIssues, isConnected, hasRealData]);

  return { ...result, hasRealData, isDeviceOnline: !!isDeviceOnline };
}
