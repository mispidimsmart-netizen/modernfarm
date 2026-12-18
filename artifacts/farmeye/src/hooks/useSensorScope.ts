import { useFarmContextSafe } from '@/context/FarmContext';

/** Selected farm for sensor reads, tolerating components outside FarmProvider. */
export function useSensorScopeFarmId(): string | null {
  return useFarmContextSafe()?.selectedFarmId ?? null;
}
