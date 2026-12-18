import 'dart:convert';
import 'package:shared_preferences/shared_preferences.dart';
import '../../core/i18n/app_strings.dart';
import '../../domain/models/farm_models.dart';

class LocalStorageService {
  LocalStorageService(this._prefs);

  final SharedPreferences _prefs;

  static const String _langKey = 'farmeye_language';
  static const String _selectedFarmKey = 'farmeye_selected_farm';
  static const String _cmdQueueKey = 'farmeye_device_command_queue';
  static const String _recordQueueKey = 'farmeye_offline_record_queue';
  static const String _workerPinKey = 'farmeye_worker_pin_hash';

  AppLanguage loadLanguage() {
    final v = _prefs.getString(_langKey);
    return v == 'en' ? AppLanguage.en : AppLanguage.bn;
  }

  Future<void> saveLanguage(AppLanguage lang) =>
      _prefs.setString(_langKey, lang == AppLanguage.en ? 'en' : 'bn');

  String? loadSelectedFarmId() => _prefs.getString(_selectedFarmKey);

  Future<void> saveSelectedFarmId(String? farmId) async {
    if (farmId == null || farmId.isEmpty) {
      await _prefs.remove(_selectedFarmKey);
    } else {
      await _prefs.setString(_selectedFarmKey, farmId);
    }
  }

  String? loadSelectedShedId(String farmId) =>
      _prefs.getString('farmeye_selected_shed_$farmId');

  Future<void> saveSelectedShedId(String farmId, String? shedId) async {
    final k = 'farmeye_selected_shed_$farmId';
    if (shedId == null || shedId.isEmpty) {
      await _prefs.remove(k);
    } else {
      await _prefs.setString(k, shedId);
    }
  }

  String _sensorCacheKey(String userId, String? farmId, String? shedId) =>
      'farmeye_sensor_cache_${userId}_${farmId ?? 'none'}_${shedId ?? 'all'}';

  SensorReading? loadCachedSensor(String userId, String? farmId, String? shedId) {
    final raw = _prefs.getString(_sensorCacheKey(userId, farmId, shedId));
    if (raw == null || raw.isEmpty) return null;
    try {
      final decoded = jsonDecode(raw);
      if (decoded is Map<String, dynamic>) {
        return SensorReading.fromJson(decoded);
      }
    } catch (_) {}
    return null;
  }

  Future<void> saveCachedSensor(
    String userId,
    String? farmId,
    String? shedId,
    SensorReading reading,
  ) =>
      _prefs.setString(
        _sensorCacheKey(userId, farmId, shedId),
        jsonEncode(reading.toJson()),
      );

  List<QueuedCommand> loadCommandQueue() {
    final raw = _prefs.getString(_cmdQueueKey);
    if (raw == null || raw.isEmpty) return [];
    try {
      final decoded = jsonDecode(raw);
      if (decoded is List) {
        return decoded
            .whereType<Map<String, dynamic>>()
            .map(QueuedCommand.fromJson)
            .where((c) => !c.isExpired)
            .toList();
      }
    } catch (_) {}
    return [];
  }

  Future<void> saveCommandQueue(List<QueuedCommand> items) async {
    final trimmed = items.where((c) => !c.isExpired).take(50).toList();
    await _prefs.setString(
      _cmdQueueKey,
      jsonEncode(trimmed.map((e) => e.toJson()).toList()),
    );
  }

  List<Map<String, dynamic>> loadRecordQueue() {
    final raw = _prefs.getString(_recordQueueKey);
    if (raw == null || raw.isEmpty) return [];
    try {
      final decoded = jsonDecode(raw);
      if (decoded is List) {
        return decoded.whereType<Map<String, dynamic>>().toList();
      }
    } catch (_) {}
    return [];
  }

  Future<void> saveRecordQueue(List<Map<String, dynamic>> items) =>
      _prefs.setString(_recordQueueKey, jsonEncode(items.take(100).toList()));

  String? loadWorkerPin() => _prefs.getString(_workerPinKey);

  Future<void> saveWorkerPin(String pin) => _prefs.setString(_workerPinKey, pin);

  /// Clears all user-scoped caches and queues on sign-out so a subsequent login
  /// on the same device never inherits another tenant's cached data or commands.
  Future<void> clearSessionData() async {
    final keys = _prefs.getKeys().where((k) => k != _langKey).toList();
    for (final k in keys) {
      await _prefs.remove(k);
    }
  }
}
