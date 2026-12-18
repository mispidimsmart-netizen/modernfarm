/// Exact Dart parity port of `artifacts/farmeye/src/lib/manualMode.ts`.
///
/// MANUAL is absolute everywhere: the board never drives a relay on its own
/// (siren only), the cloud never writes `desired_*`, and the app never blocks
/// the operator.
library;

enum UiAutomationMode { auto, manual }

class ManualModeSources {
  const ManualModeSources({
    this.automationMode,
    this.desiredManualOverride,
    this.manualOverride,
  });

  final String? automationMode;
  final bool? desiredManualOverride;
  final bool? manualOverride;
}

bool deriveManualMode(ManualModeSources src) {
  return (src.automationMode ?? '').toUpperCase() == 'MANUAL' ||
      src.desiredManualOverride == true ||
      src.manualOverride == true;
}

bool isHardwareManualMode(ManualModeSources src) => src.manualOverride == true;

bool isModeSyncPending(ManualModeSources src) =>
    deriveManualMode(src) != isHardwareManualMode(src);

bool canUseTimedOverride(bool isManual) => !isManual;

bool shouldShowSafetyTiles(bool isManual) => !isManual;

String manualOverrideKind(bool isManual) => isManual ? 'permanent' : 'temporary';
