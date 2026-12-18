import 'package:flutter_test/flutter_test.dart';
import 'package:farmeye_app/domain/safety/heat_stress_index.dart';

void main() {
  group('HSI parity with heatStressIndex.ts', () {
    test('returns normal 0 on invalid/NaN readings', () {
      final res = calculateHsi(double.nan, 70);
      expect(res.level, HeatStressLevel.normal);
      expect(res.shouldActivateFan, isFalse);
      expect(res.index, 0);
    });

    test('classifies layer vs broiler emergency thresholds accurately', () {
      final resLayer = calculateHsi(
        35,
        80,
        thresholds: hsiThresholdsByFlock['layer']!,
      );
      final resBroiler = calculateHsi(
        35,
        80,
        thresholds: hsiThresholdsByFlock['broiler']!,
      );
      // 0.8 * 35 + 0.8 * (35 - 14.4) + 46.4 = 28 + 16.48 + 46.4 = 90.88 -> 90.9
      expect(resLayer.index, 90.9);
      expect(resLayer.level, HeatStressLevel.emergency);
      expect(resBroiler.level, HeatStressLevel.emergency);
      expect(resBroiler.shouldAlert, isTrue);
    });
  });
}
