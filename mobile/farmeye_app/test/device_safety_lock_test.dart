import 'package:flutter_test/flutter_test.dart';
import 'package:farmeye_app/domain/safety/device_safety_lock.dart';

void main() {
  group('SafetyLock parity with V8 deviceSafetyLock.ts', () {
    test('locks cooling fan in AUTO when temperature exceeds temperature_max', () {
      final res = evaluateSafetyLock(
        deviceKey: 'fan',
        temperature: 35.0,
        ammonia: 10.0,
        tempMax: 33.0,
        ammoniaMax: 25.0,
        engineEnabled: true,
        mode: 'AUTO',
      );
      expect(res.isSafetyLocked, isTrue);
      expect(res.reasonBn, isNotEmpty);
    });

    test('never locks relays in MANUAL mode — issues non-blocking advisory instead', () {
      final res = evaluateSafetyLock(
        deviceKey: 'fan',
        temperature: 36.0,
        ammonia: 30.0,
        tempMax: 33.0,
        ammoniaMax: 25.0,
        engineEnabled: true,
        mode: 'MANUAL',
      );
      expect(res.isSafetyLocked, isFalse);
      expect(res.advisoryBn, isNotEmpty);
    });
  });
}
