import 'package:supabase_flutter/supabase_flutter.dart';
import '../domain/models/farm_models.dart';

class TelemetryRepository {
  TelemetryRepository(this._client);

  final SupabaseClient _client;

  Future<SensorReading?> fetchLatestReading({
    required String farmId,
    String? shedId,
  }) async {
    var q = _client.from('sensor_readings').select().eq('farm_id', farmId);
    if (shedId != null && shedId.isNotEmpty) {
      q = q.eq('shed_id', shedId);
    }
    final row = await q.order('recorded_at', ascending: false).limit(1).maybeSingle();
    if (row == null) return null;
    return SensorReading.fromJson(row);
  }

  Future<List<SensorReading>> fetchRecentReadings({
    required String farmId,
    String? shedId,
    Duration window = const Duration(hours: 24),
  }) async {
    final since = DateTime.now().toUtc().subtract(window).toIso8601String();
    var q = _client
        .from('sensor_readings')
        .select('temperature, humidity, ammonia, water_usage, recorded_at')
        .eq('farm_id', farmId)
        .gte('recorded_at', since);
    if (shedId != null && shedId.isNotEmpty) {
      q = q.eq('shed_id', shedId);
    }
    final rows = await q.order('recorded_at', ascending: true).limit(120);
    return (rows as List)
        .whereType<Map<String, dynamic>>()
        .map(SensorReading.fromJson)
        .toList();
  }

  Future<DeviceStatusModel?> fetchDeviceStatus({
    required String farmId,
    String? shedId,
  }) async {
    var q = _client.from('device_status').select().eq('farm_id', farmId);
    if (shedId != null && shedId.isNotEmpty) {
      q = q.eq('shed_id', shedId);
    }
    final row = await q.order('updated_at', ascending: false).limit(1).maybeSingle();
    if (row == null) return null;
    return DeviceStatusModel.fromJson(row);
  }

  Future<List<DeviceHealthModel>> fetchDeviceHealth({
    required String farmId,
    String? shedId,
  }) async {
    var q = _client.from('device_health').select().eq('farm_id', farmId);
    if (shedId != null && shedId.isNotEmpty) {
      q = q.eq('shed_id', shedId);
    }
    final rows = await q.order('last_seen_at', ascending: false);
    return (rows as List)
        .whereType<Map<String, dynamic>>()
        .map(DeviceHealthModel.fromJson)
        .toList();
  }

  RealtimeChannel subscribeFarmUpdates({
    required String farmId,
    required void Function() onUpdate,
  }) {
    final channel = _client.channel('flutter-farm-$farmId');
    channel
        .onPostgresChanges(
          event: PostgresChangeEvent.all,
          schema: 'public',
          table: 'sensor_readings',
          filter: PostgresChangeFilter(
            type: PostgresChangeFilterType.eq,
            column: 'farm_id',
            value: farmId,
          ),
          callback: (_) => onUpdate(),
        )
        .onPostgresChanges(
          event: PostgresChangeEvent.all,
          schema: 'public',
          table: 'device_status',
          filter: PostgresChangeFilter(
            type: PostgresChangeFilterType.eq,
            column: 'farm_id',
            value: farmId,
          ),
          callback: (_) => onUpdate(),
        )
        .onPostgresChanges(
          event: PostgresChangeEvent.all,
          schema: 'public',
          table: 'farm_settings',
          filter: PostgresChangeFilter(
            type: PostgresChangeFilterType.eq,
            column: 'farm_id',
            value: farmId,
          ),
          callback: (_) => onUpdate(),
        )
        .onPostgresChanges(
          event: PostgresChangeEvent.all,
          schema: 'public',
          table: 'device_health',
          filter: PostgresChangeFilter(
            type: PostgresChangeFilterType.eq,
            column: 'farm_id',
            value: farmId,
          ),
          callback: (_) => onUpdate(),
        )
        .subscribe();
    return channel;
  }

  Future<void> unsubscribe(RealtimeChannel? channel) async {
    if (channel != null) {
      await _client.removeChannel(channel);
    }
  }
}
