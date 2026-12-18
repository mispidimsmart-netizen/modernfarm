/// Matches `artifacts/farmeye/src/context/AuthContext.tsx` phone/email logic.
library;

bool isPhoneIdentifier(String identifier) {
  final cleaned = identifier.replaceAll(RegExp(r'\D'), '');
  return cleaned.length >= 6 && RegExp(r'^0?1\d+$').hasMatch(cleaned) && !identifier.contains('@');
}

String formatBdPhoneNumber(String phone) {
  var cleaned = phone.replaceAll(RegExp(r'\D'), '');
  if (cleaned.startsWith('0')) {
    cleaned = '880${cleaned.substring(1)}';
  }
  if (!cleaned.startsWith('880')) {
    cleaned = '880$cleaned';
  }
  return '+$cleaned';
}

String phoneToSyntheticEmail(String phone) {
  var normalized = phone.replaceAll(RegExp(r'\D'), '');
  if (normalized.startsWith('880')) {
    normalized = normalized.substring(3);
  }
  if (normalized.startsWith('0')) {
    normalized = normalized.substring(1);
  }
  return '$normalized@phone.layerfarm.app';
}
