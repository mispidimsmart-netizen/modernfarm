import 'package:fl_chart/fl_chart.dart';
import 'package:flutter/material.dart';
import 'package:flutter_riverpod/flutter_riverpod.dart';
import 'package:intl/intl.dart';
import '../../core/i18n/app_strings.dart';
import '../../core/theme/app_theme.dart';
import '../../domain/models/farm_models.dart';
import '../../domain/safety/device_freshness.dart';
import '../../domain/safety/heat_stress_index.dart';
import '../../domain/safety/manual_mode.dart';
import '../../providers/app_providers.dart';

class DashboardScreen extends ConsumerWidget {
  const DashboardScreen({super.key});

  Future<void> _refresh(WidgetRef ref) async {
    ref.invalidate(latestSensorProvider);
    ref.invalidate(recentSensorsProvider);
    ref.invalidate(deviceStatusProvider);
    ref.invalidate(deviceHealthListProvider);
    ref.invalidate(farmSettingsProvider);
    ref.invalidate(alertsProvider);
  }

  @override
  Widget build(BuildContext context, WidgetRef ref) {
    final s = ref.watch(stringsProvider);
    final sensorAsync = ref.watch(latestSensorProvider);
    final historyAsync = ref.watch(recentSensorsProvider);
    final settings = ref.watch(farmSettingsProvider).valueOrNull;
    final status = ref.watch(deviceStatusProvider).valueOrNull;
    final health = ref.watch(latestDeviceHealthProvider);
    final shed = ref.watch(currentShedProvider);
    final hwOnline = ref.watch(isHardwareOnlineProvider);
    final isManual = ref.watch(isManualModeProvider);

    final reading = sensorAsync.valueOrNull;
    final thresholds = settings != null
        ? HsiThresholds(
            mild: settings.hsiMildThreshold,
            moderate: settings.hsiModerateThreshold,
            severe: settings.hsiSevereThreshold,
            emergency: settings.hsiEmergencyThreshold,
          )
        : (hsiThresholdsByFlock[shed?.farmType] ?? hsiThresholdsByFlock['layer']!);
    final hsi = calculateHsi(
      reading?.temperature,
      reading?.humidity,
      thresholds: thresholds,
    );

    final recordedAt = reading?.recordedAt;
    final sensorStale = recordedAt == null ||
        !isFresh(recordedAt.toUtc().toIso8601String(), sensorFreshnessThreshold);

    return RefreshIndicator(
      onRefresh: () => _refresh(ref),
      child: ListView(
        padding: const EdgeInsets.all(14),
        children: [
          _ConditionHeroCard(
            s: s,
            reading: reading,
            status: status,
            settings: settings,
            hsi: hsi,
            hwOnline: hwOnline,
            isManual: isManual,
            sensorStale: sensorStale,
          ),
          const SizedBox(height: 12),
          GridView.count(
            crossAxisCount: 2,
            shrinkWrap: true,
            physics: const NeverScrollableScrollPhysics(),
            mainAxisSpacing: 10,
            crossAxisSpacing: 10,
            childAspectRatio: 1.45,
            children: [
              _SensorTile(
                icon: Icons.thermostat,
                label: s.temperature,
                value: reading != null ? '${reading.temperature.toStringAsFixed(1)} °C' : '—',
                accent: (reading != null &&
                        reading.temperature > (settings?.temperatureMax ?? 33))
                    ? FarmColors.danger
                    : FarmColors.orange,
              ),
              _SensorTile(
                icon: Icons.water_drop_outlined,
                label: s.humidity,
                value: reading != null ? '${reading.humidity.toStringAsFixed(0)} %' : '—',
                accent: FarmColors.info,
              ),
              _SensorTile(
                icon: Icons.air,
                label: s.ammonia,
                value: reading != null ? '${reading.ammonia.toStringAsFixed(1)} ppm' : '—',
                accent: (reading != null &&
                        reading.ammonia > (settings?.ammoniaMax ?? 25))
                    ? FarmColors.danger
                    : FarmColors.emerald,
              ),
              _SensorTile(
                icon: Icons.waves,
                label: s.waterFlow,
                value: reading != null ? '${reading.waterUsage.toStringAsFixed(1)} L/h' : '—',
                accent: FarmColors.info,
              ),
            ],
          ),
          const SizedBox(height: 12),
          Card(
            child: Padding(
              padding: const EdgeInsets.all(14),
              child: Row(
                children: [
                  CircleAvatar(
                    radius: 24,
                    backgroundColor: _hsiColor(hsi.level).withValues(alpha: 0.15),
                    child: Text(
                      hsi.index.toStringAsFixed(0),
                      style: TextStyle(
                        fontWeight: FontWeight.bold,
                        color: _hsiColor(hsi.level),
                      ),
                    ),
                  ),
                  const SizedBox(width: 12),
                  Expanded(
                    child: Column(
                      crossAxisAlignment: CrossAxisAlignment.start,
                      children: [
                        Text(
                          s.hsiTitle,
                          style: const TextStyle(fontWeight: FontWeight.w600),
                        ),
                        const SizedBox(height: 2),
                        Text(
                          s.isBn ? hsi.messageBn : hsi.messageEn,
                          style: TextStyle(
                            fontSize: 13,
                            color: _hsiColor(hsi.level),
                            fontWeight: FontWeight.w500,
                          ),
                        ),
                      ],
                    ),
                  ),
                ],
              ),
            ),
          ),
          if (shouldShowSafetyTiles(isManual)) ...[
            const SizedBox(height: 12),
            _SafetySummaryCard(
              s: s,
              isManual: isManual,
              safetyEnabled: settings?.safetyEngineEnabled ?? true,
              health: health,
              hwOnline: hwOnline,
            ),
          ],
          const SizedBox(height: 12),
          _TrendChartCard(
            title: s.chart24h,
            readings: historyAsync.valueOrNull ?? const <SensorReading>[],
            emptyLabel: s.t('গত ২৪ ঘণ্টার কোনো চার্ট ডেটা নেই', 'No 24h sensor trend data yet'),
          ),
        ],
      ),
    );
  }

  Color _hsiColor(HeatStressLevel level) {
    switch (level) {
      case HeatStressLevel.normal:
        return FarmColors.emerald;
      case HeatStressLevel.mild:
        return FarmColors.amber;
      case HeatStressLevel.moderate:
      case HeatStressLevel.severe:
        return FarmColors.orange;
      case HeatStressLevel.emergency:
        return FarmColors.danger;
    }
  }
}

class _ConditionHeroCard extends StatelessWidget {
  const _ConditionHeroCard({
    required this.s,
    required this.reading,
    required this.status,
    required this.settings,
    required this.hsi,
    required this.hwOnline,
    required this.isManual,
    required this.sensorStale,
  });

  final S s;
  final SensorReading? reading;
  final DeviceStatusModel? status;
  final FarmSettings? settings;
  final HeatStressResult hsi;
  final bool hwOnline;
  final bool isManual;
  final bool sensorStale;

  @override
  Widget build(BuildContext context) {
    final r = reading;
    final st = status;
    var bg = FarmColors.emerald;
    var title = s.t('খামার স্বাভাবিক আছে', 'Farm is running normally');
    var subtitle = s.t('সব প্যারামিটার নিরাপদ সীমার মধ্যে', 'All metrics within safe limits');
    var icon = Icons.check_circle_outline;

    if (!hwOnline && r == null) {
      bg = FarmColors.offlineSlate;
      title = s.t('সেন্সর ডেটা নেই — ESP32 সংযুক্ত নয়', 'No sensor data — connect ESP32');
      subtitle = s.offline;
      icon = Icons.sensors_off;
    } else if (r != null &&
        (r.temperature > 38 ||
            r.ammonia > (settings?.ammoniaMax ?? 25) ||
            hsi.level == HeatStressLevel.emergency)) {
      bg = FarmColors.danger;
      if (isManual) {
        title = s.t(
          'জরুরি অবস্থা — ম্যানুয়াল মোড চালু, নিজে ফ্যান চালু করুন',
          'Emergency — MANUAL mode active, toggle fan now',
        );
      } else {
        title = s.t(
          'জরুরি সুরক্ষা সক্রিয় — সর্বোচ্চ ভেন্টিলেশন চলছে',
          'Emergency protection active — maximum ventilation',
        );
      }
      icon = Icons.warning_amber_rounded;
    } else if (r != null &&
        (r.temperature > (settings?.temperatureMax ?? 33) ||
            hsi.level == HeatStressLevel.severe ||
            hsi.level == HeatStressLevel.moderate)) {
      bg = FarmColors.orange;
      title = isManual
          ? s.t('গরম বেশি — ম্যানুয়াল মোডে ফ্যান/ফগার দেখুন', 'Too hot — check fan/fogger in MANUAL mode')
          : s.t('গরম বেশি — ঠান্ডা করা হচ্ছে', 'Too hot — cooling in progress');
      icon = Icons.ac_unit;
    } else if (st != null && !st.powerOn) {
      bg = FarmColors.danger;
      title = s.t('বিদ্যুৎ বিচ্ছিন্ন (ব্যাটারি ব্যাকআপ)', 'AC Power Outage Detected');
      icon = Icons.power_off;
    }

    final recordedAt = r?.recordedAt;
    if (recordedAt != null) {
      final ts = DateFormat('dd MMM, hh:mm a').format(recordedAt.toLocal());
      subtitle = sensorStale
          ? s.t('সর্বশেষ আপডেট (পুরনো): $ts', 'Last updated (stale): $ts')
          : s.t('সর্বশেষ আপডেট: $ts', 'Updated: $ts');
    }

    return Container(
      padding: const EdgeInsets.all(18),
      decoration: BoxDecoration(
        gradient: LinearGradient(
          colors: [bg, bg.withValues(alpha: 0.82)],
          begin: Alignment.topLeft,
          end: Alignment.bottomRight,
        ),
        borderRadius: BorderRadius.circular(20),
      ),
      child: Row(
        children: [
          Container(
            padding: const EdgeInsets.all(12),
            decoration: BoxDecoration(
              color: Colors.white.withValues(alpha: 0.2),
              borderRadius: BorderRadius.circular(14),
            ),
            child: Icon(icon, color: Colors.white, size: 32),
          ),
          const SizedBox(width: 14),
          Expanded(
            child: Column(
              crossAxisAlignment: CrossAxisAlignment.start,
              children: [
                Text(
                  title,
                  style: const TextStyle(
                    color: Colors.white,
                    fontSize: 16,
                    fontWeight: FontWeight.bold,
                  ),
                ),
                const SizedBox(height: 4),
                Text(
                  subtitle,
                  style: TextStyle(
                    color: Colors.white.withValues(alpha: 0.9),
                    fontSize: 12,
                  ),
                ),
              ],
            ),
          ),
        ],
      ),
    );
  }
}

class _SensorTile extends StatelessWidget {
  const _SensorTile({
    required this.icon,
    required this.label,
    required this.value,
    required this.accent,
  });

  final IconData icon;
  final String label;
  final String value;
  final Color accent;

  @override
  Widget build(BuildContext context) {
    return Card(
      child: Padding(
        padding: const EdgeInsets.all(12),
        child: Column(
          crossAxisAlignment: CrossAxisAlignment.start,
          mainAxisAlignment: MainAxisAlignment.spaceBetween,
          children: [
            Row(
              children: [
                Icon(icon, color: accent, size: 20),
                const SizedBox(width: 6),
                Expanded(
                  child: Text(
                    label,
                    overflow: TextOverflow.ellipsis,
                    style: Theme.of(context).textTheme.bodySmall,
                  ),
                ),
              ],
            ),
            Text(
              value,
              style: Theme.of(context).textTheme.titleLarge?.copyWith(
                    fontWeight: FontWeight.bold,
                  ),
            ),
          ],
        ),
      ),
    );
  }
}

class _SafetySummaryCard extends StatelessWidget {
  const _SafetySummaryCard({
    required this.s,
    required this.isManual,
    required this.safetyEnabled,
    required this.health,
    required this.hwOnline,
  });

  final S s;
  final bool isManual;
  final bool safetyEnabled;
  final DeviceHealthModel? health;
  final bool hwOnline;

  @override
  Widget build(BuildContext context) {
    final desc = isManual
        ? s.t(
            'ম্যানুয়াল মোড — শুধু সাইরেন সতর্কতা সক্রিয় (রিলে অপারেটর নিয়ন্ত্রণ করেন)',
            'Manual mode — siren alerts only (operator controls relays)',
          )
        : safetyEnabled
            ? s.t('স্বয়ংক্রিয় সুরক্ষা সক্রিয়', 'Automatic protections active')
            : s.t('শুধু ৪২°C হার্ড-ফ্লোর ও টাইম শিডিউল সক্রিয়', '42°C hard-floor & schedules only');

    final fw = health?.firmwareVersion;
    return Card(
      child: ListTile(
        leading: Icon(
          isManual ? Icons.pan_tool_outlined : Icons.verified_user_outlined,
          color: isManual ? FarmColors.amber : FarmColors.emerald,
        ),
        title: Text('${s.safetyEngine}: ${safetyEnabled ? s.active : s.inactive}'),
        subtitle: Text(
          '$desc${fw != null ? ' • v$fw' : ''} (${hwOnline ? s.online : s.offline})',
          style: const TextStyle(fontSize: 12),
        ),
      ),
    );
  }
}

class _TrendChartCard extends StatelessWidget {
  const _TrendChartCard({
    required this.title,
    required this.readings,
    required this.emptyLabel,
  });

  final String title;
  final List<SensorReading> readings;
  final String emptyLabel;

  @override
  Widget build(BuildContext context) {
    return Card(
      child: Padding(
        padding: const EdgeInsets.all(14),
        child: Column(
          crossAxisAlignment: CrossAxisAlignment.start,
          children: [
            Text(title, style: const TextStyle(fontWeight: FontWeight.w600)),
            const SizedBox(height: 12),
            if (readings.length < 2)
              SizedBox(
                height: 120,
                child: Center(child: Text(emptyLabel)),
              )
            else
              SizedBox(
                height: 170,
                child: LineChart(
                  LineChartData(
                    gridData: const FlGridData(show: true, drawVerticalLine: false),
                    titlesData: const FlTitlesData(
                      topTitles: AxisTitles(sideTitles: SideTitles(showTitles: false)),
                      rightTitles: AxisTitles(sideTitles: SideTitles(showTitles: false)),
                      bottomTitles: AxisTitles(sideTitles: SideTitles(showTitles: false)),
                    ),
                    borderData: FlBorderData(show: false),
                    lineBarsData: [
                      LineChartBarData(
                        spots: [
                          for (var i = 0; i < readings.length; i++)
                            FlSpot(i.toDouble(), readings[i].temperature),
                        ],
                        isCurved: true,
                        color: FarmColors.orange,
                        barWidth: 2.5,
                        dotData: const FlDotData(show: false),
                      ),
                      LineChartBarData(
                        spots: [
                          for (var i = 0; i < readings.length; i++)
                            FlSpot(i.toDouble(), readings[i].ammonia),
                        ],
                        isCurved: true,
                        color: FarmColors.emerald,
                        barWidth: 2,
                        dotData: const FlDotData(show: false),
                      ),
                    ],
                  ),
                ),
              ),
          ],
        ),
      ),
    );
  }
}
