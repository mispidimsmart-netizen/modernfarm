import 'package:flutter/material.dart';
import 'package:flutter_riverpod/flutter_riverpod.dart';
import 'package:intl/intl.dart';
import '../../core/theme/app_theme.dart';
import '../../domain/models/farm_models.dart';
import '../../providers/app_providers.dart';

class AlertsScreen extends ConsumerStatefulWidget {
  const AlertsScreen({super.key});

  @override
  ConsumerState<AlertsScreen> createState() => _AlertsScreenState();
}

class _AlertsScreenState extends ConsumerState<AlertsScreen> {
  String _filter = 'all';

  Future<void> _acknowledge(String alertId) async {
    final farmId = ref.read(selectedFarmIdProvider);
    final userId = ref.read(currentUserProvider)?.id;
    if (farmId == null) return;
    try {
      await ref.read(alertsRepositoryProvider).acknowledgeAlert(
            farmId: farmId,
            alertId: alertId,
            userId: userId,
          );
      ref.invalidate(alertsProvider);
    } catch (e) {
      if (mounted) {
        ScaffoldMessenger.of(context).showSnackBar(SnackBar(content: Text('$e')));
      }
    }
  }

  @override
  Widget build(BuildContext context) {
    final s = ref.watch(stringsProvider);
    final alertsAsync = ref.watch(alertsProvider);
    final perms = ref.watch(permissionsProvider).valueOrNull ?? UserPermissionsModel.viewer;
    final items = alertsAsync.valueOrNull ?? const <FarmAlertModel>[];

    final filtered = items.where((a) {
      if (_filter == 'unread') return !a.acknowledged;
      if (_filter == 'danger') {
        return a.severity == 'danger' || a.severity == 'critical';
      }
      if (_filter == 'warning') return a.severity == 'warning';
      return true;
    }).toList();

    return RefreshIndicator(
      onRefresh: () async => ref.invalidate(alertsProvider),
      child: ListView(
        padding: const EdgeInsets.all(14),
        children: [
          Wrap(
            spacing: 8,
            children: [
              ChoiceChip(
                label: Text(s.t('সব', 'All')),
                selected: _filter == 'all',
                onSelected: (_) => setState(() => _filter = 'all'),
              ),
              ChoiceChip(
                label: Text(s.t('অপঠিত', 'Unread')),
                selected: _filter == 'unread',
                onSelected: (_) => setState(() => _filter = 'unread'),
              ),
              ChoiceChip(
                label: Text(s.t('জরুরি', 'Danger')),
                selected: _filter == 'danger',
                onSelected: (_) => setState(() => _filter = 'danger'),
              ),
              ChoiceChip(
                label: Text(s.t('সতর্কতা', 'Warning')),
                selected: _filter == 'warning',
                onSelected: (_) => setState(() => _filter = 'warning'),
              ),
            ],
          ),
          const SizedBox(height: 12),
          if (alertsAsync.isLoading && items.isEmpty)
            const Center(
              child: Padding(
                padding: EdgeInsets.all(32),
                child: CircularProgressIndicator(),
              ),
            )
          else if (filtered.isEmpty)
            Card(
              child: Padding(
                padding: const EdgeInsets.all(28),
                child: Column(
                  children: [
                    const Icon(Icons.notifications_none, size: 42, color: FarmColors.offlineSlate),
                    const SizedBox(height: 8),
                    Text(s.t('কোনো অ্যালার্ট নেই', 'No alerts found')),
                  ],
                ),
              ),
            )
          else
            ...filtered.map((a) {
              final color = (a.severity == 'danger' || a.severity == 'critical')
                  ? FarmColors.danger
                  : a.severity == 'warning'
                      ? FarmColors.amber
                      : FarmColors.info;
              final text = s.isBn && (a.messageBn?.isNotEmpty ?? false)
                  ? a.messageBn!
                  : a.message;
              final ts = a.createdAt != null
                  ? DateFormat('dd MMM, hh:mm a').format(a.createdAt!.toLocal())
                  : '';
              return Card(
                margin: const EdgeInsets.only(bottom: 10),
                child: Padding(
                  padding: const EdgeInsets.all(14),
                  child: Column(
                    crossAxisAlignment: CrossAxisAlignment.start,
                    children: [
                      Row(
                        children: [
                          Container(
                            padding: const EdgeInsets.symmetric(horizontal: 8, vertical: 3),
                            decoration: BoxDecoration(
                              color: color.withValues(alpha: 0.14),
                              borderRadius: BorderRadius.circular(8),
                            ),
                            child: Text(
                              a.severity.toUpperCase(),
                              style: TextStyle(
                                color: color,
                                fontSize: 11,
                                fontWeight: FontWeight.bold,
                              ),
                            ),
                          ),
                          const Spacer(),
                          Text(ts, style: Theme.of(context).textTheme.bodySmall),
                        ],
                      ),
                      const SizedBox(height: 8),
                      Text(text, style: const TextStyle(fontWeight: FontWeight.w500)),
                      if (perms.canChangeHardware && !a.acknowledged) ...[
                        const SizedBox(height: 10),
                        Row(
                          mainAxisAlignment: MainAxisAlignment.end,
                          children: [
                            FilledButton.tonalIcon(
                              onPressed: () => _acknowledge(a.id),
                              icon: const Icon(Icons.check, size: 16),
                              label: Text(s.acknowledge),
                            ),
                          ],
                        ),
                      ],
                    ],
                  ),
                ),
              );
            }),
        ],
      ),
    );
  }
}
