import 'package:flutter/material.dart';
import 'package:flutter_riverpod/flutter_riverpod.dart';
import 'package:go_router/go_router.dart';
import '../../core/theme/app_theme.dart';
import '../../domain/models/farm_models.dart';
import '../../providers/app_providers.dart';

class AppShell extends ConsumerWidget {
  const AppShell({
    required this.location,
    required this.child,
    super.key,
  });

  final String location;
  final Widget child;

  int _selectedIndex() {
    if (location.startsWith('/control')) return 1;
    if (location.startsWith('/alerts')) return 2;
    if (location.startsWith('/farm')) return 3;
    if (location.startsWith('/settings')) return 4;
    return 0;
  }

  Future<void> _syncQueues(BuildContext context, WidgetRef ref) async {
    final s = ref.read(stringsProvider);
    final health = ref.read(latestDeviceHealthProvider);
    final cmds = await ref
        .read(commandRepositoryProvider)
        .flushOfflineCommands(latestHealth: health);
    final recs = await ref.read(recordsRepositoryProvider).flushOfflineRecords();
    final remaining = ref.read(localStorageProvider).loadCommandQueue().length +
        ref.read(localStorageProvider).loadRecordQueue().length;
    ref.read(pendingQueueCountProvider.notifier).state = remaining;
    if (context.mounted) {
      ScaffoldMessenger.of(context).showSnackBar(
        SnackBar(
          content: Text(
            s.t(
              'সিংক সম্পন্ন: $cmds কমান্ড, $recs রেকর্ড পাঠানো হয়েছে',
              'Synced $cmds command(s) and $recs record(s)',
            ),
          ),
        ),
      );
    }
  }

  @override
  Widget build(BuildContext context, WidgetRef ref) {
    final s = ref.watch(stringsProvider);
    final farms = ref.watch(farmsProvider).valueOrNull ?? const <Farm>[];
    final selectedFarmId = ref.watch(selectedFarmIdProvider);
    final sheds = ref.watch(shedsProvider).valueOrNull ?? const <Shed>[];
    final selectedShedId = ref.watch(selectedShedIdProvider);
    final hwOnline = ref.watch(isHardwareOnlineProvider);
    final phoneOnline = ref.watch(connectivityOnlineProvider).valueOrNull ?? true;
    final pendingCount = ref.watch(pendingQueueCountProvider);
    final unreadAlerts = (ref.watch(alertsProvider).valueOrNull ?? const <FarmAlertModel>[])
        .where((a) => !a.acknowledged)
        .length;

    return Scaffold(
      appBar: AppBar(
        titleSpacing: 12,
        title: Row(
          children: [
            const Icon(Icons.sensors, color: FarmColors.emerald, size: 22),
            const SizedBox(width: 8),
            Expanded(
              child: farms.isEmpty
                  ? Text(s.appTitle, overflow: TextOverflow.ellipsis)
                  : DropdownButtonHideUnderline(
                      child: DropdownButton<String>(
                        isExpanded: true,
                        value: farms.any((f) => f.id == selectedFarmId)
                            ? selectedFarmId
                            : farms.first.id,
                        items: farms
                            .map(
                              (f) => DropdownMenuItem(
                                value: f.id,
                                child: Text(
                                  s.isBn ? f.name : f.nameEn,
                                  overflow: TextOverflow.ellipsis,
                                ),
                              ),
                            )
                            .toList(),
                        onChanged: (id) {
                          if (id != null) {
                            ref.read(selectedFarmIdProvider.notifier).select(id);
                          }
                        },
                      ),
                    ),
            ),
            if (sheds.isNotEmpty) ...[
              const SizedBox(width: 6),
              DropdownButtonHideUnderline(
                child: DropdownButton<String>(
                  value: sheds.any((sh) => sh.id == selectedShedId)
                      ? selectedShedId
                      : sheds.first.id,
                  items: sheds
                      .map(
                        (sh) => DropdownMenuItem(
                          value: sh.id,
                          child: Text(
                            s.isBn ? sh.name : sh.nameEn,
                            style: const TextStyle(fontSize: 13),
                          ),
                        ),
                      )
                      .toList(),
                  onChanged: (id) {
                    if (id != null) {
                      ref.read(selectedShedIdProvider.notifier).select(id);
                    }
                  },
                ),
              ),
            ],
          ],
        ),
        actions: [
          Padding(
            padding: const EdgeInsets.only(right: 10),
            child: Chip(
              avatar: Icon(
                hwOnline ? Icons.wifi : Icons.wifi_off,
                size: 15,
                color: hwOnline ? FarmColors.emerald : FarmColors.danger,
              ),
              label: Text(
                hwOnline ? s.live : s.offline,
                style: TextStyle(
                  fontSize: 11,
                  fontWeight: FontWeight.w600,
                  color: hwOnline ? FarmColors.emerald : FarmColors.danger,
                ),
              ),
              visualDensity: VisualDensity.compact,
              side: BorderSide.none,
              backgroundColor: (hwOnline ? FarmColors.emerald : FarmColors.danger)
                  .withValues(alpha: 0.12),
            ),
          ),
        ],
      ),
      body: Column(
        children: [
          if (!phoneOnline || pendingCount > 0)
            Material(
              color: FarmColors.amber.withValues(alpha: 0.16),
              child: Padding(
                padding: const EdgeInsets.symmetric(horizontal: 14, vertical: 6),
                child: Row(
                  children: [
                    Icon(
                      phoneOnline ? Icons.cloud_upload_outlined : Icons.cloud_off,
                      size: 18,
                      color: FarmColors.amber,
                    ),
                    const SizedBox(width: 8),
                    Expanded(
                      child: Text(
                        !phoneOnline
                            ? s.t(
                                'ফোন অফলাইন — পরিবর্তন লোকাল কিউতে সংরক্ষিত হবে',
                                'Phone offline — changes queued locally',
                              )
                            : '${s.pendingSync}: $pendingCount',
                        style: const TextStyle(fontSize: 12, fontWeight: FontWeight.w600),
                      ),
                    ),
                    if (phoneOnline && pendingCount > 0)
                      TextButton(
                        onPressed: () => _syncQueues(context, ref),
                        child: Text(s.syncNow),
                      ),
                  ],
                ),
              ),
            ),
          Expanded(child: child),
        ],
      ),
      bottomNavigationBar: NavigationBar(
        selectedIndex: _selectedIndex(),
        onDestinationSelected: (idx) {
          switch (idx) {
            case 0:
              context.go('/dashboard');
              break;
            case 1:
              context.go('/control');
              break;
            case 2:
              context.go('/alerts');
              break;
            case 3:
              context.go('/farm');
              break;
            case 4:
              context.go('/settings');
              break;
          }
        },
        destinations: [
          NavigationDestination(
            icon: const Icon(Icons.dashboard_outlined),
            selectedIcon: const Icon(Icons.dashboard),
            label: s.navDashboard,
          ),
          NavigationDestination(
            icon: const Icon(Icons.tune_outlined),
            selectedIcon: const Icon(Icons.tune),
            label: s.navControl,
          ),
          NavigationDestination(
            icon: Badge(
              isLabelVisible: unreadAlerts > 0,
              label: Text('$unreadAlerts'),
              child: const Icon(Icons.notifications_outlined),
            ),
            selectedIcon: const Icon(Icons.notifications),
            label: s.navAlerts,
          ),
          NavigationDestination(
            icon: const Icon(Icons.egg_outlined),
            selectedIcon: const Icon(Icons.egg),
            label: s.navFarm,
          ),
          NavigationDestination(
            icon: const Icon(Icons.settings_outlined),
            selectedIcon: const Icon(Icons.settings),
            label: s.navSettings,
          ),
        ],
      ),
    );
  }
}
