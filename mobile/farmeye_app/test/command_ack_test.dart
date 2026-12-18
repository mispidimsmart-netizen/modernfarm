import 'package:flutter_test/flutter_test.dart';
import 'package:farmeye_app/domain/safety/command_ack.dart';

void main() {
  group('CommandAck classification parity', () {
    test('classifies executed, pending, and safety_arbiter_rejected rows', () {
      expect(classifyCommandRow(null).kind, CommandOutcomeKind.pending);
      expect(
        classifyCommandRow({'executed': true}).kind,
        CommandOutcomeKind.executed,
      );

      final rejected = classifyCommandRow({
        'executed': false,
        'failed_at': '2026-12-18T10:00:00Z',
        'failure_reason': 'safety_arbiter_rejected',
      });
      expect(rejected.kind, CommandOutcomeKind.rejected);
      expect(rejected.isSafetyArbiter, isTrue);

      final msg = formatCommandRejectionMessage(
        deviceLabelBn: 'ফ্যান',
        deviceLabelEn: 'Fan',
        reason: rejected.reason,
        language: 'bn',
      );
      expect(msg.allowRetry, isFalse);
      expect(msg.title, contains('সেফটি সুরক্ষা'));
    });
  });
}
