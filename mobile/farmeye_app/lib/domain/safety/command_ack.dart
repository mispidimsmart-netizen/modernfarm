/// Exact Dart parity port of `artifacts/farmeye/src/lib/commandAck.ts`.
library;

enum CommandOutcomeKind { pending, executed, rejected }

class CommandOutcome {
  const CommandOutcome({
    required this.kind,
    this.reason,
    this.isSafetyArbiter = false,
  });

  final CommandOutcomeKind kind;
  final String? reason;
  final bool isSafetyArbiter;
}

class RejectionMessage {
  const RejectionMessage({
    required this.title,
    required this.description,
    required this.allowRetry,
  });

  final String title;
  final String description;
  final bool allowRetry;
}

CommandOutcome classifyCommandRow(Map<String, dynamic>? row) {
  if (row == null) return const CommandOutcome(kind: CommandOutcomeKind.pending);
  if (row['executed'] == true) {
    return const CommandOutcome(kind: CommandOutcomeKind.executed);
  }
  final failedAt = row['failed_at'];
  if (failedAt != null && failedAt.toString().isNotEmpty) {
    final reason = row['failure_reason']?.toString();
    return CommandOutcome(
      kind: CommandOutcomeKind.rejected,
      reason: reason,
      isSafetyArbiter: reason == 'safety_arbiter_rejected',
    );
  }
  return const CommandOutcome(kind: CommandOutcomeKind.pending);
}

RejectionMessage formatCommandRejectionMessage({
  required String deviceLabelBn,
  required String deviceLabelEn,
  required String? reason,
  required String language,
}) {
  final isBn = language == 'bn';
  if (reason == 'safety_arbiter_rejected') {
    return RejectionMessage(
      title: isBn
          ? '🛡️ সেফটি সুরক্ষা $deviceLabelBn-এর কমান্ড বাতিল করেছে'
          : '🛡️ $deviceLabelEn command blocked by safety protection',
      description: isBn
          ? 'বোর্ডের সেফটি ইঞ্জিন খামারের তাপমাত্রা/গ্যাস সুরক্ষার কারণে এই মুহূর্তে পরিবর্তনের অনুমতি দেয়নি।'
          : 'The controller safety arbiter kept the current state to protect the birds.',
      allowRetry: false,
    );
  }
  final detail = (reason == null || reason.isEmpty) ? '' : ' ($reason)';
  return RejectionMessage(
    title: isBn ? '❌ $deviceLabelBn কমান্ড ব্যর্থ হয়েছে' : '❌ $deviceLabelEn command failed',
    description: isBn
        ? 'ডিভাইস থেকে প্রত্যাখ্যাত$detail'
        : 'Rejected by device$detail',
    allowRetry: true,
  );
}
