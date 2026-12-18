import 'package:supabase_flutter/supabase_flutter.dart';
import '../domain/models/farm_models.dart';

class AlertsRepository {
  AlertsRepository(this._client);

  final SupabaseClient _client;

  Future<List<FarmAlertModel>> fetchAlerts(String farmId) async {
    final rows = await _client
        .from('alerts')
        .select('id, alert_type, severity, message, message_bn, acknowledged, acknowledged_at, created_at')
        .eq('farm_id', farmId)
        .order('created_at', ascending: false)
        .limit(60);
    return (rows as List)
        .whereType<Map<String, dynamic>>()
        .map(FarmAlertModel.fromJson)
        .toList();
  }

  Future<void> acknowledgeAlert({
    required String farmId,
    required String alertId,
    String? userId,
  }) async {
    await _client
        .from('alerts')
        .update({
          'acknowledged': true,
          'acknowledged_at': DateTime.now().toUtc().toIso8601String(),
          if (userId != null) 'acknowledged_by': userId,
        })
        .eq('id', alertId)
        .eq('farm_id', farmId);
  }
}
