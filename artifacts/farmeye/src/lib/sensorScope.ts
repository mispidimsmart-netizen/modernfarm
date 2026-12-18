/**
 * Scope for reading `sensor_readings` in the app.
 *
 * Readings belong to a FARM. Filtering by the viewer's user_id showed nothing
 * to org admins / workers and mixed every farm of a multi-farm owner, so the
 * selected farm is the filter whenever one is known (row-level security
 * enforces membership). user_id is only the legacy no-farm fallback.
 */
export function sensorScope(
  userId: string,
  farmId: string | null | undefined,
): Record<string, string> {
  return farmId ? { farm_id: farmId } : { user_id: userId };
}

/** Same scope as a Realtime `postgres_changes` filter string. */
export function sensorRealtimeFilter(userId: string, farmId: string | null | undefined): string {
  return farmId ? `farm_id=eq.${farmId}` : `user_id=eq.${userId}`;
}
