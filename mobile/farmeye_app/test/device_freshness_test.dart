import 'package:flutter_test/flutter_test.dart';
import 'package:farmeye_app/domain/safety/device_freshness.dart';

void main() {
  group('DeviceFreshness parity with V8 deviceFreshness.ts', () {
    final now = DateTime.utc(2026, 12, 18, 12, 0, 0);

    test('isDeviceOnline requires BOTH isOnline == true and fresh lastSeenAt (<2m)', () {
      expect(
        isDeviceOnline(
          isOnline: true,
          lastSeenAt: now.subtract(const Duration(seconds: 60)).toIso8601String(),
          now: now,
        ),
        isTrue,
      );
      expect(
        isDeviceOnline(
          isOnline: false,
          lastSeenAt: now.subtract(const Duration(seconds: 10)).toIso8601String(),
          now: now,
        ),
        isFalse,
      );
      expect(
        isDeviceOnline(
          isOnline: true,
          lastSeenAt: now.subtract(const Duration(minutes: 3)).toIso8601String(),
          now: now,
        ),
        isFalse,
      );
    });

    test('isDeviceStatusOnline relies solely on last_device_ack_at', () {
      expect(
        isDeviceStatusOnline(
          lastDeviceAckAt: now.subtract(const Duration(seconds: 45)).toIso8601String(),
          now: now,
        ),
        isTrue,
      );
      expect(
        isDeviceStatusOnline(lastDeviceAckAt: null, now: now),
        isFalse,
      );
    });
  });
}
