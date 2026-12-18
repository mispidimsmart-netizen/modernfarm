import 'package:connectivity_plus/connectivity_plus.dart';
import 'package:supabase_flutter/supabase_flutter.dart';
import 'package:uuid/uuid.dart';
import '../domain/models/farm_models.dart';
import '../domain/safety/command_ack.dart';
import '../domain/safety/device_freshness.dart';
import 'local_storage_service.dart';

class CommandSendResult {
  const CommandSendResult({
    required this.outcome,
    this.queuedOffline = false,
    this.reason,
  });

  final CommandOutcome outcome;
  final bool queuedOffline;
  final String? reason;
}

class CommandRepository {
  CommandRepository(this._client, this._storage);

  final SupabaseClient _client;
  final LocalStorageService _storage;
  static const Uuid _uuid = Uuid();

  Future<String?> _resolveSingleDeviceTokenId({
    required String farmId,
    String? shedId,
  }) async {
    var q = _client
        .from('device_tokens')
        .select('id')
        .eq('farm_id', farmId)
        .eq('is_active', true);
    if (shedId != null && shedId.isNotEmpty) {
      q = q.eq('shed_id', shedId);
    }
    final rows = await q.limit(2);
    final list = (rows as List).whereType<Map<String, dynamic>>().toList();
    if (list.length != 1) return null;
    return list.first['id']?.toString();
  }

  Future<CommandSendResult> sendActuatorCommand({
    required String farmId,
    required String? shedId,
    required String commandType,
    required bool commandValue,
    required DeviceHealthModel? latestHealth,
    String? clientRequestId,
  }) async {
    final reqId = clientRequestId ?? _uuid.v4();
    final connectivity = await Connectivity().checkConnectivity();
    final phoneOnline = connectivity.any((r) => r != ConnectivityResult.none);

    if (!phoneOnline) {
      await _enqueue(
        QueuedCommand(
          clientRequestId: reqId,
          farmId: farmId,
          shedId: shedId,
          deviceTokenId: latestHealth?.deviceTokenId,
          commandType: commandType,
          commandValue: commandValue,
          queuedAtIso: DateTime.now().toUtc().toIso8601String(),
        ),
      );
      return const CommandSendResult(
        outcome: CommandOutcome(kind: CommandOutcomeKind.pending),
        queuedOffline: true,
        reason: 'phone_offline',
      );
    }

    final tokenId = await _resolveSingleDeviceTokenId(farmId: farmId, shedId: shedId);
    if (tokenId == null) {
      return const CommandSendResult(
        outcome: CommandOutcome(
          kind: CommandOutcomeKind.rejected,
          reason: 'device_binding_required',
        ),
        reason: 'device_binding_required',
      );
    }

    final hardwareOnline = isDeviceOnline(
      isOnline: latestHealth?.isOnline,
      lastSeenAt: latestHealth?.lastSeenAt,
    );

    if (!hardwareOnline) {
      await _enqueue(
        QueuedCommand(
          clientRequestId: reqId,
          farmId: farmId,
          shedId: shedId,
          deviceTokenId: tokenId,
          commandType: commandType,
          commandValue: commandValue,
          queuedAtIso: DateTime.now().toUtc().toIso8601String(),
        ),
      );
      return const CommandSendResult(
        outcome: CommandOutcome(kind: CommandOutcomeKind.pending),
        queuedOffline: true,
        reason: 'device_offline',
      );
    }

    final res = await _client.rpc(
      'queue_v8_actuator_command',
      params: {
        'p_farm_id': farmId,
        'p_shed_id': shedId,
        'p_device_token_id': tokenId,
        'p_command_type': commandType,
        'p_command_value': commandValue,
        'p_client_request_id': reqId,
      },
    );

    final cmdId = res is Map ? res['command_id']?.toString() : null;
    if (cmdId == null || cmdId.isEmpty) {
      return const CommandSendResult(
        outcome: CommandOutcome(
          kind: CommandOutcomeKind.rejected,
          reason: 'command_queue_failed',
        ),
      );
    }

    // Poll up to 12 seconds for real ESP32 hardware confirmation or arbiter refusal
    for (var i = 0; i < 12; i++) {
      await Future<void>.delayed(const Duration(seconds: 1));
      final row = await _client
          .from('device_commands')
          .select('executed, failed_at, failure_reason')
          .eq('id', cmdId)
          .maybeSingle();
      final outcome = classifyCommandRow(row);
      if (outcome.kind != CommandOutcomeKind.pending) {
        return CommandSendResult(outcome: outcome, reason: outcome.reason);
      }
    }

    return const CommandSendResult(
      outcome: CommandOutcome(kind: CommandOutcomeKind.pending),
    );
  }

  Future<void> _enqueue(QueuedCommand cmd) async {
    final items = _storage.loadCommandQueue();
    items.add(cmd);
    await _storage.saveCommandQueue(items);
  }

  Future<int> flushOfflineCommands({required DeviceHealthModel? latestHealth}) async {
    final items = _storage.loadCommandQueue();
    if (items.isEmpty) return 0;

    final connectivity = await Connectivity().checkConnectivity();
    if (!connectivity.any((r) => r != ConnectivityResult.none)) return 0;

    final remaining = <QueuedCommand>[];
    var flushed = 0;

    for (final item in items) {
      if (item.isExpired) continue;
      final hardwareOnline = isDeviceOnline(
        isOnline: latestHealth?.isOnline,
        lastSeenAt: latestHealth?.lastSeenAt,
      );
      if (!hardwareOnline) {
        remaining.add(item);
        continue;
      }

      try {
        final tokenId = item.deviceTokenId ??
            await _resolveSingleDeviceTokenId(farmId: item.farmId, shedId: item.shedId);
        if (tokenId == null) continue;
        await _client.rpc(
          'queue_v8_actuator_command',
          params: {
            'p_farm_id': item.farmId,
            'p_shed_id': item.shedId,
            'p_device_token_id': tokenId,
            'p_command_type': item.commandType,
            'p_command_value': item.commandValue,
            'p_client_request_id': item.clientRequestId,
          },
        );
        flushed++;
      } catch (_) {
        remaining.add(item);
      }
    }

    await _storage.saveCommandQueue(remaining);
    return flushed;
  }
}
