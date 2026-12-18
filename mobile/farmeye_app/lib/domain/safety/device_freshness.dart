/// Exact Dart parity port of `artifacts/farmeye/src/lib/deviceFreshness.ts`.
library;

const Duration deviceOnlineThreshold = Duration(minutes: 2);
const Duration cloudSyncStaleThreshold = Duration(minutes: 5);
const Duration sensorFreshnessThreshold = Duration(minutes: 5);

bool isFresh(String? isoTimestamp, Duration threshold, {DateTime? now}) {
  if (isoTimestamp == null || isoTimestamp.isEmpty) return false;
  final parsed = DateTime.tryParse(isoTimestamp);
  if (parsed == null) return false;
  final current = (now ?? DateTime.now().toUtc());
  return current.difference(parsed.toUtc()) < threshold;
}

bool isDeviceOnline({
  bool? isOnline,
  String? lastSeenAt,
  DateTime? now,
}) {
  if (isOnline != true) return false;
  return isFresh(lastSeenAt, deviceOnlineThreshold, now: now);
}

bool isDeviceStatusOnline({
  String? lastDeviceAckAt,
  DateTime? now,
}) {
  return isFresh(lastDeviceAckAt, deviceOnlineThreshold, now: now);
}

bool isCloudSyncStale(String? lastCloudSyncAt, {DateTime? now}) {
  return !isFresh(lastCloudSyncAt, cloudSyncStaleThreshold, now: now);
}
