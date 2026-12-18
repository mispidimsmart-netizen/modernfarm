/// Exact Dart parity port of `artifacts/farmeye/src/lib/heatStressIndex.ts`.
library;

enum HeatStressLevel { normal, mild, moderate, severe, emergency }

class HsiThresholds {
  const HsiThresholds({
    required this.mild,
    required this.moderate,
    required this.severe,
    required this.emergency,
  });

  final double mild;
  final double moderate;
  final double severe;
  final double emergency;
}

const Map<String, HsiThresholds> hsiThresholdsByFlock = {
  'layer': HsiThresholds(mild: 75, moderate: 80, severe: 85, emergency: 90),
  'broiler': HsiThresholds(mild: 75, moderate: 78, severe: 82, emergency: 86),
};

class HeatStressResult {
  const HeatStressResult({
    required this.index,
    required this.level,
    required this.shouldActivateFan,
    required this.shouldAlert,
    required this.messageBn,
    required this.messageEn,
    this.alertSeverity,
  });

  final double index;
  final HeatStressLevel level;
  final bool shouldActivateFan;
  final bool shouldAlert;
  final String? alertSeverity;
  final String messageBn;
  final String messageEn;
}

HeatStressResult calculateHsi(
  double? temperature,
  double? humidity, {
  HsiThresholds thresholds = const HsiThresholds(mild: 75, moderate: 80, severe: 85, emergency: 90),
}) {
  if (temperature == null ||
      humidity == null ||
      !temperature.isFinite ||
      !humidity.isFinite) {
    return const HeatStressResult(
      index: 0,
      level: HeatStressLevel.normal,
      shouldActivateFan: false,
      shouldAlert: false,
      messageBn: 'সেন্সর ডেটা নেই',
      messageEn: 'No sensor data',
    );
  }

  final humClamped = humidity.clamp(0.0, 100.0);
  final rawHsi = 0.8 * temperature + (humClamped / 100.0) * (temperature - 14.4) + 46.4;
  final rounded = (rawHsi * 10).roundToDouble() / 10.0;

  if (rounded < thresholds.mild) {
    return HeatStressResult(
      index: rounded,
      level: HeatStressLevel.normal,
      shouldActivateFan: false,
      shouldAlert: false,
      messageBn: 'স্বাভাবিক অবস্থা',
      messageEn: 'Normal conditions',
    );
  }
  if (rounded < thresholds.moderate) {
    return HeatStressResult(
      index: rounded,
      level: HeatStressLevel.mild,
      shouldActivateFan: true,
      shouldAlert: false,
      messageBn: 'হালকা তাপ চাপ — লো ফ্যান সক্রিয়',
      messageEn: 'Mild Heat Stress — Low Fan Active',
    );
  }
  if (rounded < thresholds.severe) {
    return HeatStressResult(
      index: rounded,
      level: HeatStressLevel.moderate,
      shouldActivateFan: true,
      shouldAlert: true,
      alertSeverity: 'warning',
      messageBn: 'মাঝারি তাপ চাপ — মিডিয়াম ফ্যান চালু',
      messageEn: 'Moderate Heat Stress — Medium Fan Active',
    );
  }
  if (rounded < thresholds.emergency) {
    return HeatStressResult(
      index: rounded,
      level: HeatStressLevel.severe,
      shouldActivateFan: true,
      shouldAlert: true,
      alertSeverity: 'danger',
      messageBn: 'তীব্র তাপ চাপ — হাই ফ্যান + ফগার সক্রিয়',
      messageEn: 'Severe Heat Stress — High Fan + Fogger Active',
    );
  }
  return HeatStressResult(
    index: rounded,
    level: HeatStressLevel.emergency,
    shouldActivateFan: true,
    shouldAlert: true,
    alertSeverity: 'danger',
    messageBn: '🚨 জরুরি তাপ স্ট্রেস — সর্বোচ্চ কুলিং সক্রিয়',
    messageEn: '🚨 Heat Emergency — Maximum Cooling Active',
  );
}
