import 'package:supabase_flutter/supabase_flutter.dart';
import '../domain/models/farm_models.dart';

class FarmRepository {
  FarmRepository(this._client);

  final SupabaseClient _client;

  Future<List<Farm>> fetchFarms() async {
    final rows = await _client
        .from('farms')
        .select('id, name, name_en, location')
        .eq('is_active', true)
        .isFilter('deleted_at', null)
        .order('created_at');
    return (rows as List)
        .whereType<Map<String, dynamic>>()
        .map(Farm.fromJson)
        .toList();
  }

  Future<List<Shed>> fetchSheds(String farmId) async {
    final rows = await _client
        .from('sheds')
        .select('id, farm_id, name, name_en, farm_type, bird_capacity, is_active')
        .eq('farm_id', farmId)
        .order('created_at');
    return (rows as List)
        .whereType<Map<String, dynamic>>()
        .map(Shed.fromJson)
        .toList();
  }

  Future<FarmSettings?> fetchFarmSettings(String farmId) async {
    final row = await _client
        .from('farm_settings')
        .select()
        .eq('farm_id', farmId)
        .limit(1)
        .maybeSingle();
    if (row == null) return null;
    return FarmSettings.fromJson(row);
  }

  Future<UserPermissionsModel> fetchPermissions({
    required String userId,
    required String farmId,
  }) async {
    final results = await Future.wait([
      _client.rpc('can_manage_farm', params: {'_user_id': userId, '_farm_id': farmId}),
      _client.rpc('can_change_hardware', params: {'_user_id': userId, '_farm_id': farmId}),
      _client.rpc('can_log_daily_data', params: {'_user_id': userId, '_farm_id': farmId}),
      _client.rpc('is_super_admin', params: {'_user_id': userId}),
    ]);
    return UserPermissionsModel(
      canManageFarm: results[0] == true,
      canChangeHardware: results[1] == true,
      canLogDailyData: results[2] == true,
      isSuperAdmin: results[3] == true,
    );
  }

  Future<void> setAutomationMode({
    required String farmId,
    required String mode,
  }) async {
    await _client.rpc(
      'set_farm_automation_mode',
      params: {'_farm_id': farmId, '_mode': mode},
    );
  }

  Future<void> updateThresholds({
    required String farmId,
    required double temperatureMax,
    required double temperatureMin,
    required double ammoniaMax,
    required bool safetyEngineEnabled,
  }) async {
    await _client
        .from('farm_settings')
        .update({
          'temperature_max': temperatureMax,
          'temperature_min': temperatureMin,
          'ammonia_max': ammoniaMax,
          'safety_engine_enabled': safetyEngineEnabled,
          'updated_at': DateTime.now().toUtc().toIso8601String(),
        })
        .eq('farm_id', farmId);
  }
}
