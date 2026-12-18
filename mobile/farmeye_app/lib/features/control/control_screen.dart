import 'package:flutter/material.dart';
import 'package:flutter/services.dart';
import 'package:flutter_riverpod/flutter_riverpod.dart';
import '../../core/i18n/app_strings.dart';
import '../../core/theme/app_theme.dart';
import '../../domain/models/farm_models.dart';
import '../../domain/safety/command_ack.dart';
import '../../domain/safety/device_safety_lock.dart';
import '../../domain/safety/manual_mode.dart';
import '../../providers/app_providers.dart';

class ControlScreen extends ConsumerStatefulWidget {
  const ControlScreen({super.key});

  @override
  ConsumerState<ControlScreen> createState() => _ControlScreenState();
}

class _ControlScreenState extends ConsumerState<ControlScreen> {
  final Set<String> _inFlightKeys = <String>{};
  bool _switchingMode = false;

  Future<void> _toggleMode(bool targetManual) async {
    final s = ref.read(stringsProvider);
    final farmId = ref.read(selectedFarmIdProvider);
    if (farmId == null) return;

    final confirmed = await showDialog<bool>(
      context: context,
      builder: (ctx) => AlertDialog(
        title: Text(targetManual ? s.switchToManualTitle : s.autoMode),
        content: Text(targetManual ? s.switchToManualDesc : s.switchToAutoDesc),
        actions: [
          TextButton(
            onPressed: () => Navigator.of(ctx).pop(false),
            child: Text(s.cancel),
          ),
          FilledButton(
            onPressed: () => Navigator.of(ctx).pop(true),
            child: Text(s.confirm),
          ),
        ],
      ),
    );

    if (confirmed != true || !mounted) return;
    setState(() => _switchingMode = true);
    try {
      await ref.read(farmRepositoryProvider).setAutomationMode(
            farmId: farmId,
            mode: targetManual ? 'MANUAL' : 'AUTO',
          );
      ref.invalidate(farmSettingsProvider);
      ref.invalidate(deviceStatusProvider);
    } catch (e) {
      if (mounted) {
        ScaffoldMessenger.of(context).showSnackBar(
          SnackBar(content: Text('$e')),
        );
      }
    } finally {
      if (mounted) setState(() => _switchingMode = false);
    }
  }

  Future<void> _toggleRelay(DeviceKey key, bool currentValue) async {
    final s = ref.read(stringsProvider);
    final farmId = ref.read(selectedFarmIdProvider);
    final shedId = ref.read(selectedShedIdProvider);
    if (farmId == null) {
      ScaffoldMessenger.of(context).showSnackBar(SnackBar(content: Text(s.noFarmSelected)));
      return;
    }

    final nextValue = !currentValue;
    final settings = ref.read(farmSettingsProvider).valueOrNull;
    final sensor = ref.read(latestSensorProvider).valueOrNull;
    final isManual = ref.read(isManualModeProvider);

    if (!nextValue && !isManual && sensor != null) {
      final lock = evaluateSafetyLock(
        deviceKey: key.commandType,
        temperature: sensor.temperature,
        ammonia: sensor.ammonia,
        tempMax: settings?.temperatureMax ?? 33.0,
        ammoniaMax: settings?.ammoniaMax ?? 25.0,
        engineEnabled: settings?.safetyEngineEnabled,
        mode: 'AUTO',
      );
      if (lock.isSafetyLocked) {
        HapticFeedback.heavyImpact();
        await showDialog<void>(
          context: context,
          builder: (ctx) => AlertDialog(
            title: Text(s.t('নিরাপত্তা লক সক্রিয়', 'Safety Protection Active')),
            content: Text(s.isBn ? (lock.reasonBn ?? '') : (lock.reasonEn ?? '')),
            actions: [
              FilledButton(
                onPressed: () => Navigator.of(ctx).pop(),
                child: Text(s.confirm),
              ),
            ],
          ),
        );
        return;
      }
    }

    setState(() => _inFlightKeys.add(key.commandType));
    HapticFeedback.selectionClick();
    try {
      final res = await ref.read(commandRepositoryProvider).sendActuatorCommand(
            farmId: farmId,
            shedId: shedId,
            commandType: key.commandType,
            commandValue: nextValue,
            latestHealth: ref.read(latestDeviceHealthProvider),
          );

      final remaining = ref.read(localStorageProvider).loadCommandQueue().length +
          ref.read(localStorageProvider).loadRecordQueue().length;
      ref.read(pendingQueueCountProvider.notifier).state = remaining;
      ref.invalidate(deviceStatusProvider);

      if (!mounted) return;
      if (res.queuedOffline) {
        ScaffoldMessenger.of(context).showSnackBar(
          SnackBar(
            content: Text(
              res.reason == 'device_offline'
                  ? s.t('ESP32 অফলাইন — কমান্ড কিউতে সংরক্ষিত', 'ESP32 offline — command queued')
                  : s.t('অফলাইনে সংরক্ষিত — নেট ফিরলে পাঠানো হবে', 'Queued offline — will send when online'),
            ),
          ),
        );
      } else if (res.outcome.kind == CommandOutcomeKind.rejected) {
        final msg = formatCommandRejectionMessage(
          deviceLabelBn: const S(AppLanguage.bn).relayLabel(key.commandType),
          deviceLabelEn: const S(AppLanguage.en).relayLabel(key.commandType),
          reason: res.outcome.reason,
          language: s.isBn ? 'bn' : 'en',
        );
        ScaffoldMessenger.of(context).showSnackBar(
          SnackBar(
            backgroundColor: FarmColors.danger,
            content: Text('${msg.title}\n${msg.description}'),
          ),
        );
      } else if (res.outcome.kind == CommandOutcomeKind.executed) {
        ScaffoldMessenger.of(context).showSnackBar(
          SnackBar(
            content: Text(
              s.t(
                '✅ ${s.relayLabel(key.commandType)} নিশ্চিত হয়েছে',
                '✅ ${s.relayLabel(key.commandType)} confirmed by hardware',
              ),
            ),
          ),
        );
      }
    } catch (e) {
      if (mounted) {
        ScaffoldMessenger.of(context).showSnackBar(SnackBar(content: Text('$e')));
      }
    } finally {
      if (mounted) setState(() => _inFlightKeys.remove(key.commandType));
    }
  }

  @override
  Widget build(BuildContext context) {
    final s = ref.watch(stringsProvider);
    final perms = ref.watch(permissionsProvider).valueOrNull ?? UserPermissionsModel.viewer;
    final settings = ref.watch(farmSettingsProvider).valueOrNull;
    final status = ref.watch(deviceStatusProvider).valueOrNull;
    final sensor = ref.watch(latestSensorProvider).valueOrNull;
    final modeSources = ref.watch(manualModeSourcesProvider);
    final isManual = deriveManualMode(modeSources);
    final syncPending = isModeSyncPending(modeSources);
    final hwOnline = ref.watch(isHardwareOnlineProvider);

    return ListView(
      padding: const EdgeInsets.all(14),
      children: [
        Card(
          color: (isManual ? FarmColors.amber : FarmColors.emerald).withValues(alpha: 0.1),
          child: Padding(
            padding: const EdgeInsets.all(14),
            child: Column(
              crossAxisAlignment: CrossAxisAlignment.start,
              children: [
                Row(
                  children: [
                    Icon(
                      isManual ? Icons.pan_tool : Icons.smart_toy_outlined,
                      color: isManual ? FarmColors.amber : FarmColors.emerald,
                    ),
                    const SizedBox(width: 10),
                    Expanded(
                      child: Column(
                        crossAxisAlignment: CrossAxisAlignment.start,
                        children: [
                          Text(
                            isManual ? s.manualMode : s.autoMode,
                            style: const TextStyle(fontWeight: FontWeight.bold, fontSize: 16),
                          ),
                          Text(
                            syncPending ? s.waitingHardware : s.hardwareConfirmed,
                            style: Theme.of(context).textTheme.bodySmall,
                          ),
                        ],
                      ),
                    ),
                    Switch(
                      value: isManual,
                      onChanged: (!perms.canChangeHardware || _switchingMode)
                          ? null
                          : _toggleMode,
                    ),
                  ],
                ),
                const SizedBox(height: 8),
                Text(
                  isManual
                      ? s.t(
                          'ম্যানুয়াল মোডে বোর্ড স্বয়ংক্রিয়ভাবে রিলে চালায় না — শুধু বিপদে সাইরেন বাজে।',
                          'In MANUAL mode the controller never overrides your switches — siren alerts remain active.',
                        )
                      : s.t(
                          'অটো মোড সক্রিয় — জরুরি তাপ/অ্যামোনিয়া সুরক্ষা ফ্যান চালু রাখে।',
                          'AUTO mode active — safety engine guards cooling & gas purge.',
                        ),
                  style: const TextStyle(fontSize: 12),
                ),
                if (!hwOnline) ...[
                  const SizedBox(height: 8),
                  Text(
                    s.t(
                      '⚠️ ডিভাইস অফলাইন — প্রদর্শিত অন/অফ অবস্থা সর্বশেষ জানা মান।',
                      '⚠️ Controller offline — states shown reflect last known ack.',
                    ),
                    style: const TextStyle(fontSize: 12, color: FarmColors.danger),
                  ),
                ],
              ],
            ),
          ),
        ),
        if (!perms.canChangeHardware)
          Padding(
            padding: const EdgeInsets.only(top: 10),
            child: Card(
              color: FarmColors.amber.withValues(alpha: 0.12),
              child: Padding(
                padding: const EdgeInsets.all(12),
                child: Row(
                  children: [
                    const Icon(Icons.lock_outline, color: FarmColors.amber),
                    const SizedBox(width: 8),
                    Expanded(child: Text(s.workerReadOnly)),
                  ],
                ),
              ),
            ),
          ),
        const SizedBox(height: 12),
        GridView.builder(
          shrinkWrap: true,
          physics: const NeverScrollableScrollPhysics(),
          itemCount: DeviceKey.values.length,
          gridDelegate: const SliverGridDelegateWithFixedCrossAxisCount(
            crossAxisCount: 2,
            mainAxisSpacing: 10,
            crossAxisSpacing: 10,
            childAspectRatio: 1.25,
          ),
          itemBuilder: (context, index) {
            final dev = DeviceKey.values[index];
            final isOn = status?.actualFor(dev) ?? false;
            final busy = _inFlightKeys.contains(dev.commandType);
            final lock = evaluateSafetyLock(
              deviceKey: dev.commandType,
              temperature: sensor?.temperature ?? 0,
              ammonia: sensor?.ammonia ?? 0,
              tempMax: settings?.temperatureMax ?? 33.0,
              ammoniaMax: settings?.ammoniaMax ?? 25.0,
              engineEnabled: settings?.safetyEngineEnabled,
              mode: isManual ? 'MANUAL' : 'AUTO',
            );

            return Card(
              shape: RoundedRectangleBorder(
                borderRadius: BorderRadius.circular(16),
                side: BorderSide(
                  color: isOn
                      ? FarmColors.emerald
                      : Theme.of(context).colorScheme.outlineVariant,
                  width: isOn ? 1.8 : 1,
                ),
              ),
              child: InkWell(
                borderRadius: BorderRadius.circular(16),
                onTap: (!perms.canChangeHardware || busy)
                    ? null
                    : () => _toggleRelay(dev, isOn),
                child: Padding(
                  padding: const EdgeInsets.all(12),
                  child: Column(
                    crossAxisAlignment: CrossAxisAlignment.start,
                    mainAxisAlignment: MainAxisAlignment.spaceBetween,
                    children: [
                      Row(
                        mainAxisAlignment: MainAxisAlignment.spaceBetween,
                        children: [
                          Icon(
                            _iconForRelay(dev),
                            color: isOn ? FarmColors.emerald : FarmColors.offlineSlate,
                          ),
                          if (busy)
                            const SizedBox(
                              width: 18,
                              height: 18,
                              child: CircularProgressIndicator(strokeWidth: 2),
                            )
                          else if (lock.isSafetyLocked && isOn)
                            const Icon(Icons.shield, size: 18, color: FarmColors.orange),
                        ],
                      ),
                      Text(
                        s.relayLabel(dev.commandType),
                        maxLines: 1,
                        overflow: TextOverflow.ellipsis,
                        style: const TextStyle(fontWeight: FontWeight.w600),
                      ),
                      Row(
                        mainAxisAlignment: MainAxisAlignment.spaceBetween,
                        children: [
                          Text(
                            isOn ? s.active : s.inactive,
                            style: TextStyle(
                              fontWeight: FontWeight.bold,
                              color: isOn ? FarmColors.emerald : FarmColors.offlineSlate,
                            ),
                          ),
                          if (lock.advisoryBn != null)
                            const Icon(Icons.warning_amber, size: 16, color: FarmColors.amber),
                        ],
                      ),
                    ],
                  ),
                ),
              ),
            );
          },
        ),
      ],
    );
  }

  IconData _iconForRelay(DeviceKey k) {
    switch (k) {
      case DeviceKey.fan:
      case DeviceKey.ceilingFan:
      case DeviceKey.circulationFan:
        return Icons.wind_power;
      case DeviceKey.light:
        return Icons.lightbulb_outline;
      case DeviceKey.heater:
        return Icons.local_fire_department_outlined;
      case DeviceKey.fogger:
      case DeviceKey.sprinkler:
        return Icons.water_drop_outlined;
      case DeviceKey.alarm:
        return Icons.notifications_active_outlined;
    }
  }
}
