/// Exact Dart parity port of `artifacts/farmeye/src/lib/deviceSafetyLock.ts`.
library;

const Set<String> coolingDevices = {
  'fan',
  'circulation_fan',
  'ceiling_fan',
  'fogger',
  'sprinkler',
};

class SafetyLockResult {
  const SafetyLockResult({
    required this.isSafetyLocked,
    this.reasonBn,
    this.reasonEn,
    this.advisoryBn,
    this.advisoryEn,
  });

  final bool isSafetyLocked;
  final String? reasonBn;
  final String? reasonEn;
  final String? advisoryBn;
  final String? advisoryEn;
}

SafetyLockResult evaluateSafetyLock({
  required String deviceKey,
  required double temperature,
  required double ammonia,
  required double tempMax,
  required double ammoniaMax,
  bool? engineEnabled,
  String mode = 'AUTO',
}) {
  final isCooling = coolingDevices.contains(deviceKey);
  final isVentFan = deviceKey == 'fan' || deviceKey == 'circulation_fan';

  if (mode == 'MANUAL') {
    final heatRisk = temperature > tempMax && isCooling;
    final gasRisk = ammonia > ammoniaMax && isVentFan;
    if (!heatRisk && !gasRisk) {
      return const SafetyLockResult(isSafetyLocked: false);
    }
    return SafetyLockResult(
      isSafetyLocked: false,
      advisoryBn: heatRisk
          ? '⚠️ ঝুঁকিপূর্ণ পরিবেশ: ম্যানুয়াল মোডে বোর্ড স্বয়ংক্রিয়ভাবে ফ্যান চালাবে না — শুধু সাইরেন বাজবে।'
          : '⚠️ অ্যামোনিয়া বেশি: ম্যানুয়াল মোডে বোর্ড স্বয়ংক্রিয়ভাবে ফ্যান চালাবে না — শুধু সাইরেন বাজবে।',
      advisoryEn: heatRisk
          ? '⚠️ Risky conditions: in manual mode the board will not run fans on its own — it only sounds the siren.'
          : '⚠️ High ammonia: in manual mode the board will not run fans on its own — it only sounds the siren.',
    );
  }

  final enabled = engineEnabled ?? true;
  final heatActive = enabled && temperature > tempMax;
  final gasActive = enabled && ammonia > ammoniaMax;

  final heatLock = heatActive && isCooling;
  final gasLock = gasActive && isVentFan;

  if (!heatLock && !gasLock) {
    return const SafetyLockResult(isSafetyLocked: false);
  }

  return SafetyLockResult(
    isSafetyLocked: true,
    reasonBn: heatActive
        ? '🔥 হিট স্ট্রেস সুরক্ষা সক্রিয় — ঠান্ডা রাখতে চালু থাকবে'
        : '💨 গ্যাস পার্জ সক্রিয় — অ্যামোনিয়া দূর করতে চালু থাকবে',
    reasonEn: heatActive
        ? '🔥 Heat stress protection active — must stay ON to cool'
        : '💨 Gas purge active — must stay ON to clear ammonia',
  );
}
