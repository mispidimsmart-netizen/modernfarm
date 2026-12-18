import 'package:connectivity_plus/connectivity_plus.dart';
import 'package:supabase_flutter/supabase_flutter.dart';
import 'local_storage_service.dart';

class RecordsRepository {
  RecordsRepository(this._client, this._storage);

  final SupabaseClient _client;
  final LocalStorageService _storage;

  Future<List<Map<String, dynamic>>> fetchEggProduction(String farmId) async {
    final rows = await _client
        .from('egg_production')
        .select()
        .eq('farm_id', farmId)
        .order('production_date', ascending: false)
        .limit(30);
    return (rows as List).whereType<Map<String, dynamic>>().toList();
  }

  Future<List<Map<String, dynamic>>> fetchMortality(String farmId) async {
    final rows = await _client
        .from('mortality_records')
        .select()
        .eq('farm_id', farmId)
        .order('record_date', ascending: false)
        .limit(30);
    return (rows as List).whereType<Map<String, dynamic>>().toList();
  }

  Future<List<Map<String, dynamic>>> fetchFeedConsumption(String farmId) async {
    final rows = await _client
        .from('feed_consumption')
        .select()
        .eq('farm_id', farmId)
        .order('consumption_date', ascending: false)
        .limit(30);
    return (rows as List).whereType<Map<String, dynamic>>().toList();
  }

  Future<List<Map<String, dynamic>>> fetchExpenses(String farmId) async {
    final rows = await _client
        .from('expenses')
        .select()
        .eq('farm_id', farmId)
        .order('expense_date', ascending: false)
        .limit(30);
    return (rows as List).whereType<Map<String, dynamic>>().toList();
  }

  Future<bool> _isOnline() async {
    final res = await Connectivity().checkConnectivity();
    return res.any((r) => r != ConnectivityResult.none);
  }

  Future<bool> submitRecord({
    required String table,
    required Map<String, dynamic> payload,
    String? upsertOnConflict,
  }) async {
    if (!await _isOnline()) {
      final queue = _storage.loadRecordQueue();
      queue.add({
        'table': table,
        'payload': payload,
        'on_conflict': upsertOnConflict,
      });
      await _storage.saveRecordQueue(queue);
      return false; // queued offline
    }

    if (upsertOnConflict != null) {
      await _client.from(table).upsert(payload, onConflict: upsertOnConflict);
    } else {
      await _client.from(table).insert(payload);
    }
    return true;
  }

  Future<int> flushOfflineRecords() async {
    final queue = _storage.loadRecordQueue();
    if (queue.isEmpty || !await _isOnline()) return 0;

    final remaining = <Map<String, dynamic>>[];
    var flushed = 0;

    for (final entry in queue) {
      try {
        final table = entry['table']?.toString() ?? '';
        final payload = entry['payload'];
        final conflict = entry['on_conflict']?.toString();
        if (table.isEmpty || payload is! Map<String, dynamic>) continue;
        if (conflict != null && conflict.isNotEmpty) {
          await _client.from(table).upsert(payload, onConflict: conflict);
        } else {
          await _client.from(table).insert(payload);
        }
        flushed++;
      } catch (_) {
        remaining.add(entry);
      }
    }

    await _storage.saveRecordQueue(remaining);
    return flushed;
  }
}
