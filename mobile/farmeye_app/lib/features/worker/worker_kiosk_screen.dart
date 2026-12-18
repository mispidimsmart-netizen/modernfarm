import 'package:flutter/material.dart';
import 'package:flutter_riverpod/flutter_riverpod.dart';
import 'package:go_router/go_router.dart';
import '../../core/theme/app_theme.dart';
import '../../providers/app_providers.dart';

/// Simplified worker-friendly kiosk view. Entering owner login from kiosk
/// cleanly signs out first so a worker device never retains owner privileges.
class WorkerKioskScreen extends ConsumerWidget {
  const WorkerKioskScreen({super.key});

  @override
  Widget build(BuildContext context, WidgetRef ref) {
    final s = ref.watch(stringsProvider);
    final sensor = ref.watch(latestSensorProvider).valueOrNull;
    final hwOnline = ref.watch(isHardwareOnlineProvider);
    final isManual = ref.watch(isManualModeProvider);

    return Scaffold(
      appBar: AppBar(
        title: Text(s.workerKiosk),
        actions: [
          TextButton.icon(
            onPressed: () async {
              await signOutAndResetApp(ref);
              if (context.mounted) context.go('/login');
            },
            icon: const Icon(Icons.switch_account),
            label: Text(s.t('মালিক লগইন', 'Owner Login')),
          ),
        ],
      ),
      body: Padding(
        padding: const EdgeInsets.all(16),
        child: Column(
          crossAxisAlignment: CrossAxisAlignment.stretch,
          children: [
            Card(
              color: (hwOnline ? FarmColors.emerald : FarmColors.danger)
                  .withValues(alpha: 0.12),
              child: Padding(
                padding: const EdgeInsets.all(18),
                child: Column(
                  children: [
                    Text(
                      hwOnline ? '🟢 ${s.online}' : '🔴 ${s.offline}',
                      style: const TextStyle(fontSize: 20, fontWeight: FontWeight.bold),
                    ),
                    const SizedBox(height: 6),
                    Text(isManual ? s.manualMode : s.autoMode),
                  ],
                ),
              ),
            ),
            const SizedBox(height: 16),
            Card(
              child: Padding(
                padding: const EdgeInsets.all(20),
                child: Row(
                  mainAxisAlignment: MainAxisAlignment.spaceAround,
                  children: [
                    _BigMetric(
                      label: s.temperature,
                      value: sensor != null
                          ? '${sensor.temperature.toStringAsFixed(1)}°C'
                          : '—',
                    ),
                    _BigMetric(
                      label: s.humidity,
                      value: sensor != null
                          ? '${sensor.humidity.toStringAsFixed(0)}%'
                          : '—',
                    ),
                    _BigMetric(
                      label: s.ammonia,
                      value: sensor != null
                          ? '${sensor.ammonia.toStringAsFixed(1)} ppm'
                          : '—',
                    ),
                  ],
                ),
              ),
            ),
            const Spacer(),
            FilledButton.icon(
              onPressed: () => context.go('/dashboard'),
              icon: const Icon(Icons.arrow_back),
              label: Text(s.t('মূল ড্যাশবোর্ডে ফিরুন', 'Back to Dashboard')),
            ),
          ],
        ),
      ),
    );
  }
}

class _BigMetric extends StatelessWidget {
  const _BigMetric({required this.label, required this.value});

  final String label;
  final String value;

  @override
  Widget build(BuildContext context) {
    return Column(
      children: [
        Text(label, style: Theme.of(context).textTheme.bodySmall),
        const SizedBox(height: 4),
        Text(
          value,
          style: Theme.of(context).textTheme.titleLarge?.copyWith(fontWeight: FontWeight.bold),
        ),
      ],
    );
  }
}
