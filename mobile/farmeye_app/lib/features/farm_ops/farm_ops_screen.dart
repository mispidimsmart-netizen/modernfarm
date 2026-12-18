import 'package:flutter/material.dart';
import 'package:flutter_riverpod/flutter_riverpod.dart';
import 'package:intl/intl.dart';
import '../../core/theme/app_theme.dart';
import '../../domain/models/farm_models.dart';
import '../../providers/app_providers.dart';

class FarmOpsScreen extends ConsumerStatefulWidget {
  const FarmOpsScreen({super.key});

  @override
  ConsumerState<FarmOpsScreen> createState() => _FarmOpsScreenState();
}

class _FarmOpsScreenState extends ConsumerState<FarmOpsScreen>
    with SingleTickerProviderStateMixin {
  late final TabController _tabs = TabController(length: 4, vsync: this);
  List<Map<String, dynamic>> _eggs = const [];
  List<Map<String, dynamic>> _mortality = const [];
  List<Map<String, dynamic>> _feed = const [];
  List<Map<String, dynamic>> _expenses = const [];
  bool _loading = false;

  @override
  void initState() {
    super.initState();
    WidgetsBinding.instance.addPostFrameCallback((_) => _load());
  }

  @override
  void dispose() {
    _tabs.dispose();
    super.dispose();
  }

  Future<void> _load() async {
    final farmId = ref.read(selectedFarmIdProvider);
    if (farmId == null) return;
    setState(() => _loading = true);
    try {
      final repo = ref.read(recordsRepositoryProvider);
      final res = await Future.wait([
        repo.fetchEggProduction(farmId),
        repo.fetchMortality(farmId),
        repo.fetchFeedConsumption(farmId),
        repo.fetchExpenses(farmId),
      ]);
      if (!mounted) return;
      setState(() {
        _eggs = res[0];
        _mortality = res[1];
        _feed = res[2];
        _expenses = res[3];
      });
    } catch (_) {} finally {
      if (mounted) setState(() => _loading = false);
    }
  }

  Future<void> _addQuickRecord() async {
    final idx = _tabs.index;
    final s = ref.read(stringsProvider);
    final user = ref.read(currentUserProvider);
    final farmId = ref.read(selectedFarmIdProvider);
    final shedId = ref.read(selectedShedIdProvider);
    final shed = ref.read(currentShedProvider);
    if (user == null || farmId == null) return;

    final numCtrl = TextEditingController();
    final noteCtrl = TextEditingController();

    try {
      final ok = await showDialog<bool>(
        context: context,
        builder: (ctx) => AlertDialog(
          title: Text(
            idx == 0
                ? s.eggs
                : idx == 1
                    ? s.mortality
                    : idx == 2
                        ? s.feed
                        : s.finance,
          ),
          content: Column(
            mainAxisSize: MainAxisSize.min,
            children: [
              TextField(
                controller: numCtrl,
                keyboardType: const TextInputType.numberWithOptions(decimal: true),
                decoration: InputDecoration(
                  labelText: idx == 0
                      ? s.t('মোট ডিম (সংখ্যা)', 'Total eggs')
                      : idx == 1
                          ? s.t('মৃত্যুর সংখ্যা', 'Mortality count')
                          : idx == 2
                              ? s.t('পরিমাণ (কেজি)', 'Quantity (kg)')
                              : s.t('খরচের পরিমাণ (৳)', 'Expense amount (BDT)'),
                ),
              ),
              const SizedBox(height: 10),
              TextField(
                controller: noteCtrl,
                decoration: InputDecoration(
                  labelText: idx == 1
                      ? s.t('কারণ (যেমন: গরম)', 'Cause')
                      : idx == 2
                          ? s.t('ফিডের ধরণ', 'Feed type')
                          : idx == 3
                              ? s.t('বিবরণ', 'Description')
                              : s.t('মন্তব্য', 'Notes'),
                ),
              ),
            ],
          ),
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

      if (ok != true) return;
      final val = double.tryParse(numCtrl.text.trim()) ?? 0;
      if (val <= 0) return;

      final today = DateFormat('yyyy-MM-dd').format(DateTime.now());
      final repo = ref.read(recordsRepositoryProvider);
      var savedLive = true;

      if (idx == 0) {
        savedLive = await repo.submitRecord(
          table: 'egg_production',
          upsertOnConflict: 'user_id,farm_id,production_date',
          payload: {
            'user_id': user.id,
            'farm_id': farmId,
            'shed_id': shedId,
            'production_date': today,
            'total_eggs': val.toInt(),
            'notes': noteCtrl.text.trim().isEmpty ? null : noteCtrl.text.trim(),
          },
        );
      } else if (idx == 1) {
        savedLive = await repo.submitRecord(
          table: 'mortality_records',
          payload: {
            'user_id': user.id,
            'farm_id': farmId,
            'shed_id': shedId,
            'farm_mode': shed?.farmType ?? 'layer',
            'record_date': today,
            'count': val.toInt(),
            'cause': noteCtrl.text.trim().isEmpty ? 'unknown' : noteCtrl.text.trim(),
          },
        );
      } else if (idx == 2) {
        savedLive = await repo.submitRecord(
          table: 'feed_consumption',
          payload: {
            'user_id': user.id,
            'farm_id': farmId,
            'consumption_date': today,
            'quantity_kg': val,
            'feed_type': noteCtrl.text.trim().isEmpty ? 'Layer Mash' : noteCtrl.text.trim(),
          },
        );
      } else {
        savedLive = await repo.submitRecord(
          table: 'expenses',
          payload: {
            'user_id': user.id,
            'farm_id': farmId,
            'farm_mode': shed?.farmType ?? 'layer',
            'expense_date': today,
            'amount': val,
            'category': 'other',
            'description': noteCtrl.text.trim().isEmpty ? 'Farm expense' : noteCtrl.text.trim(),
          },
        );
      }

      final remaining = ref.read(localStorageProvider).loadCommandQueue().length +
          ref.read(localStorageProvider).loadRecordQueue().length;
      ref.read(pendingQueueCountProvider.notifier).state = remaining;

      if (mounted) {
        ScaffoldMessenger.of(context).showSnackBar(
          SnackBar(
            content: Text(
              savedLive
                  ? s.t('✅ সংরক্ষণ হয়েছে', '✅ Saved to farm records')
                  : s.t('📴 অফলাইন কিউতে সংরক্ষিত হয়েছে', '📴 Queued offline'),
            ),
          ),
        );
        if (savedLive) await _load();
      }
    } catch (e) {
      if (mounted) {
        ScaffoldMessenger.of(context).showSnackBar(
          SnackBar(content: Text('$e')),
        );
      }
    } finally {
      numCtrl.dispose();
      noteCtrl.dispose();
    }
  }

  @override
  Widget build(BuildContext context) {
    final s = ref.watch(stringsProvider);
    final perms = ref.watch(permissionsProvider).valueOrNull ?? UserPermissionsModel.viewer;

    return Scaffold(
      body: Column(
        children: [
          TabBar(
            controller: _tabs,
            tabs: [
              Tab(text: s.eggs),
              Tab(text: s.mortality),
              Tab(text: s.feed),
              Tab(text: s.finance),
            ],
          ),
          if (_loading) const LinearProgressIndicator(minHeight: 2),
          Expanded(
            child: TabBarView(
              controller: _tabs,
              children: [
                _RecordList(
                  rows: _eggs,
                  titleBuilder: (r) => '${r['total_eggs'] ?? 0} ${s.eggs}',
                  subtitleBuilder: (r) => '${r['production_date'] ?? ''}',
                  onRefresh: _load,
                ),
                _RecordList(
                  rows: _mortality,
                  titleBuilder: (r) => '${r['count'] ?? 0} (${r['cause'] ?? ''})',
                  subtitleBuilder: (r) => '${r['record_date'] ?? ''}',
                  onRefresh: _load,
                ),
                _RecordList(
                  rows: _feed,
                  titleBuilder: (r) => '${r['quantity_kg'] ?? 0} kg — ${r['feed_type'] ?? ''}',
                  subtitleBuilder: (r) => '${r['consumption_date'] ?? ''}',
                  onRefresh: _load,
                ),
                _RecordList(
                  rows: _expenses,
                  titleBuilder: (r) => '৳ ${r['amount'] ?? 0} — ${r['description'] ?? r['category'] ?? ''}',
                  subtitleBuilder: (r) => '${r['expense_date'] ?? ''}',
                  onRefresh: _load,
                ),
              ],
            ),
          ),
        ],
      ),
      floatingActionButton: perms.canLogDailyData
          ? FloatingActionButton.extended(
              onPressed: _addQuickRecord,
              backgroundColor: FarmColors.emerald,
              foregroundColor: Colors.white,
              icon: const Icon(Icons.add),
              label: Text(s.t('যোগ করুন', 'Add Entry')),
            )
          : null,
    );
  }
}

class _RecordList extends StatelessWidget {
  const _RecordList({
    required this.rows,
    required this.titleBuilder,
    required this.subtitleBuilder,
    required this.onRefresh,
  });

  final List<Map<String, dynamic>> rows;
  final String Function(Map<String, dynamic>) titleBuilder;
  final String Function(Map<String, dynamic>) subtitleBuilder;
  final Future<void> Function() onRefresh;

  @override
  Widget build(BuildContext context) {
    return RefreshIndicator(
      onRefresh: onRefresh,
      child: ListView.builder(
        padding: const EdgeInsets.all(14),
        itemCount: rows.isEmpty ? 1 : rows.length,
        itemBuilder: (_, i) {
          if (rows.isEmpty) {
            return const Card(
              child: Padding(
                padding: EdgeInsets.all(24),
                child: Center(child: Text('—')),
              ),
            );
          }
          final r = rows[i];
          return Card(
            margin: const EdgeInsets.only(bottom: 8),
            child: ListTile(
              title: Text(titleBuilder(r)),
              subtitle: Text(subtitleBuilder(r)),
            ),
          );
        },
      ),
    );
  }
}
