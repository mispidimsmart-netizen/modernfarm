import 'package:flutter_test/flutter_test.dart';
import 'package:farmeye_app/domain/auth/phone_identifier.dart';

void main() {
  group('BD Phone / Synthetic email auth normalization', () {
    test('detects local BD phone identifiers and builds synthetic emails identically to web', () {
      expect(isPhoneIdentifier('01711223344'), isTrue);
      expect(isPhoneIdentifier('farmer@example.com'), isFalse);
      expect(formatBdPhoneNumber('01711223344'), '+8801711223344');
      expect(phoneToSyntheticEmail('01711223344'), '1711223344@phone.layerfarm.app');
      expect(phoneToSyntheticEmail('+8801711223344'), '1711223344@phone.layerfarm.app');
    });
  });
}
