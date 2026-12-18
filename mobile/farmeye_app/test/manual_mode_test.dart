import 'package:flutter_test/flutter_test.dart';
import 'package:farmeye_app/domain/safety/manual_mode.dart';

void main() {
  group('ManualMode parity with web V8 manualMode.ts', () {
    test('any single MANUAL signal wins', () {
      expect(
        deriveManualMode(const ManualModeSources(automationMode: 'MANUAL')),
        isTrue,
      );
      expect(
        deriveManualMode(const ManualModeSources(desiredManualOverride: true)),
        isTrue,
      );
      expect(
        deriveManualMode(const ManualModeSources(manualOverride: true)),
        isTrue,
      );
      expect(
        deriveManualMode(const ManualModeSources(automationMode: 'AUTO')),
        isFalse,
      );
    });

    test('detects pending sync when cloud and hardware disagree', () {
      const pending = ManualModeSources(
        automationMode: 'MANUAL',
        manualOverride: false,
      );
      expect(isModeSyncPending(pending), isTrue);
      expect(isHardwareManualMode(pending), isFalse);

      const synced = ManualModeSources(
        automationMode: 'MANUAL',
        manualOverride: true,
      );
      expect(isModeSyncPending(synced), isFalse);
      expect(isHardwareManualMode(synced), isTrue);
    });

    test('timed overrides disabled in MANUAL', () {
      expect(canUseTimedOverride(true), isFalse);
      expect(canUseTimedOverride(false), isTrue);
      expect(manualOverrideKind(true), 'permanent');
      expect(manualOverrideKind(false), 'temporary');
    });
  });
}
