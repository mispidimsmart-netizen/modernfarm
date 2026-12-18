import 'package:flutter/material.dart';
import 'package:flutter_riverpod/flutter_riverpod.dart';
import 'package:go_router/go_router.dart';
import '../../core/i18n/app_strings.dart';
import '../../core/theme/app_theme.dart';
import '../../domain/models/farm_models.dart';
import '../../domain/safety/device_freshness.dart';
import '../../providers/app_providers.dart';

class SettingsScreen extends ConsumerStatefulWidget {
  const SettingsScreen({super.key});

  @override
  ConsumerState<SettingsScreen> createState() => _SettingsScreenState();
}

class _SettingsScreenState extends ConsumerState<SettingsScreen> {
  final _tempMaxCtrl = TextEditingController();
  final _tempMinCtrl = TextEditingController();
  final _nh3MaxCtrl = TextEditingController();
  bool? _safetyEnabled;
  String? _loadedFarmId;
  bool _saving = false;

  @override
  void dispose() {
    _tempMaxCtrl.dispose();
    _tempMinCtrl.dispose();
    _nh3MaxCtrl.dispose();
    super.dispose();
  }

  void _syncDraft(FarmSettings? settings) {
    if (settings == null || _loadedFarmId == settings.farmId) return;
    _loadedFarmId = settings.farmId;
    _tempMaxCtrl.text = settings.temperatureMax.toStringAsFixed(1);
    _tempMinCtrl.text = settings.temperatureMin.toStringAsFixed(1);
    _nh3MaxCtrl.text = settings.ammoniaMax.toStringAsFixed(0);
    _safetyEnabled = settings.safetyEngineEnabled;
  }

  Future<void> _saveThresholds() async {
    final s = ref.read(stringsProvider);
    final farmId = ref.read(selectedFarmIdProvider);
    if (farmId == null) return;
    final tMax = double.tryParse(_tempMaxCtrl.text.trim());
    final tMin = double.tryParse(_tempMinCtrl.text.trim());
    final nh3 = double.tryParse(_nh3MaxCtrl.text.trim());
    if (tMax == null || tMin == null || nh3 == null || tMin >= tMax) {
      ScaffoldMessenger.of(context).showSnackBar(
        SnackBar(content: Text(s.t('বৈধ তাপমাত্রা ও অ্যামোনিয়া সীমা দিন', 'Enter valid threshold values'))),
      );
      return;
    }

    setState(() => _saving = true);
    try {
      await ref.read(farmRepositoryProvider).updateThresholds(
            farmId: farmId,
            temperatureMax: tMax,
            temperatureMin: tMin,
            ammoniaMax: nh3,
            safetyEngineEnabled: _safetyEnabled ?? true,
          );
      _loadedFarmId = null;
      ref.invalidate(farmSettingsProvider);
      if (mounted) {
        ScaffoldMessenger.of(context).showSnackBar(
          SnackBar(content: Text(s.t('✅ থ্রেশহোল্ড সংরক্ষিত হয়েছে', '✅ Thresholds saved'))),
        );
      }
    } catch (e) {
      if (mounted) {
        ScaffoldMessenger.of(context).showSnackBar(SnackBar(content: Text('$e')));
      }
    } finally {
      if (mounted) setState(() => _saving = false);
    }
  }

  @override
  Widget build(BuildContext context) {
    final s = ref.watch(stringsProvider);
    final lang = ref.watch(languageProvider);
    final user = ref.watch(currentUserProvider);
    final settings = ref.watch(farmSettingsProvider).valueOrNull;
    final perms = ref.watch(permissionsProvider).valueOrNull ?? UserPermissionsModel.viewer;
    final healthList = ref.watch(deviceHealthListProvider).valueOrNull ?? const <DeviceHealthModel>[];

    _syncDraft(settings);

    return ListView(
      padding: const EdgeInsets.all(14),
      children: [
        Card(
          child: Padding(
            padding: const EdgeInsets.all(14),
            child: Row(
              children: [
                const CircleAvatar(child: Icon(Icons.person)),
                const SizedBox(width: 12),
                Expanded(
                  child: Column(
                    crossAxisAlignment: CrossAxisAlignment.start,
                    children: [
                      Text(
                        user?.email ?? 'FarmEye User',
                        style: const TextStyle(fontWeight: FontWeight.w600),
                      ),
                      Text(
                        perms.isSuperAdmin
                            ? 'Super Admin'
                            : perms.canChangeHardware
                                ? s.t('ফার্ম ম্যানেজার / মালিক', 'Farm Owner / Admin')
                                : s.t('ওয়ার্কার (রিড-অনলি হার্ডওয়্যার)', 'Worker'),
                        style: Theme.of(context).textTheme.bodySmall,
                      ),
                    ],
                  ),
                ),
              ],
            ),
          ),
        ),
        const SizedBox(height: 12),
        Card(
          child: Padding(
            padding: const EdgeInsets.all(14),
            child: Row(
              mainAxisAlignment: MainAxisAlignment.spaceBetween,
              children: [
                Text(s.t('ভাষা / Language', 'Language'),
                    style: const TextStyle(fontWeight: FontWeight.w600)),
                SegmentedButton<AppLanguage>(
                  segments: const [
                    ButtonSegment(value: AppLanguage.bn, label: Text('বাংলা')),
                    ButtonSegment(value: AppLanguage.en, label: Text('English')),
                  ],
                  selected: {lang},
                  onSelectionChanged: (v) {
                    ref.read(languageProvider.notifier).setLanguage(v.first);
                  },
                ),
              ],
            ),
          ),
        ),
        const SizedBox(height: 12),
        Card(
          child: Padding(
            padding: const EdgeInsets.all(14),
            child: Column(
              crossAxisAlignment: CrossAxisAlignment.start,
              children: [
                Text(
                  s.t('অটোমেশন থ্রেশহোল্ড (V8)', 'Automation Thresholds (V8)'),
                  style: const TextStyle(fontWeight: FontWeight.w600, fontSize: 15),
                ),
                const SizedBox(height: 12),
                Row(
                  children: [
                    Expanded(
                      child: TextField(
                        controller: _tempMinCtrl,
                        enabled: perms.canChangeHardware,
                        keyboardType: const TextInputType.numberWithOptions(decimal: true),
                        decoration: InputDecoration(
                          labelText: s.t('সর্বনিম্ন তাপ (°C)', 'Min Temp (°C)'),
                        ),
                      ),
                    ),
                    const SizedBox(width: 10),
                    Expanded(
                      child: TextField(
                        controller: _tempMaxCtrl,
                        enabled: perms.canChangeHardware,
                        keyboardType: const TextInputType.numberWithOptions(decimal: true),
                        decoration: InputDecoration(
                          labelText: s.t('সর্বোচ্চ তাপ (°C)', 'Max Temp (°C)'),
                        ),
                      ),
                    ),
                  ],
                ),
                const SizedBox(height: 10),
                TextField(
                  controller: _nh3MaxCtrl,
                  enabled: perms.canChangeHardware,
                  keyboardType: const TextInputType.numberWithOptions(decimal: true),
                  decoration: InputDecoration(
                    labelText: s.t('সর্বোচ্চ অ্যামোনিয়া (ppm)', 'Max Ammonia (ppm)'),
                  ),
                ),
                const SizedBox(height: 8),
                SwitchListTile(
                  contentPadding: EdgeInsets.zero,
                  title: Text(s.safetyEngine),
                  value: _safetyEnabled ?? settings?.safetyEngineEnabled ?? true,
                  onChanged: perms.canChangeHardware
                      ? (v) => setState(() => _safetyEnabled = v)
                      : null,
                ),
                const SizedBox(height: 8),
                FilledButton(
                  onPressed: (!perms.canChangeHardware || _saving) ? null : _saveThresholds,
                  child: _saving
                      ? const SizedBox(
                          width: 20,
                          height: 20,
                          child: CircularProgressIndicator(strokeWidth: 2),
                        )
                      : Text(s.saveSettings),
                ),
              ],
            ),
          ),
        ),
        const SizedBox(height: 12),
        Card(
          child: Padding(
            padding: const EdgeInsets.all(14),
            child: Column(
              crossAxisAlignment: CrossAxisAlignment.start,
              children: [
                Text(
                  s.t('ডিভাইস স্বাস্থ্য (ESP32 V8)', 'ESP32 V8 Device Health'),
                  style: const TextStyle(fontWeight: FontWeight.w600, fontSize: 15),
                ),
                const SizedBox(height: 8),
                if (healthList.isEmpty)
                  Text(s.t('কোনো ডিভাইস ডেটা নেই', 'No device telemetry yet'))
                else
                  ...healthList.map((d) {
                    final online = isDeviceOnline(
                      isOnline: d.isOnline,
                      lastSeenAt: d.lastSeenAt,
                    );
                    return ListTile(
                      contentPadding: EdgeInsets.zero,
                      leading: Icon(
                        online ? Icons.memory : Icons.portable_wifi_off,
                        color: online ? FarmColors.emerald : FarmColors.danger,
                      ),
                      title: Text(
                        '${online ? s.online : s.offline} • v${d.firmwareVersion ?? 'unknown'}',
                      ),
                      subtitle: Text(
                        'WiFi: ${d.wifiSignalStrength != null ? '${d.wifiSignalStrength} dBm' : '—'} • ${d.failsafeMode ? 'FAIL-SAFE' : 'Cloud'}',
                      ),
                    );
                  }),
              ],
            ),
          ),
        ),
        const SizedBox(height: 12),
        OutlinedButton.icon(
          onPressed: () => context.go('/worker'),
          icon: const Icon(Icons.badge_outlined),
          label: Text(s.workerKiosk),
        ),
        const SizedBox(height: 10),
        OutlinedButton.icon(
          style: OutlinedButton.styleFrom(foregroundColor: FarmColors.danger),
          onPressed: () async {
            await signOutAndResetApp(ref);
            if (context.mounted) context.go('/login');
          },
          icon: const Icon(Icons.logout),
          label: Text(s.signOut),
        ),
      ],
    );
  }
}
