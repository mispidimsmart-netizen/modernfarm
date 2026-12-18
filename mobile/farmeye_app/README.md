# FarmEye Native Flutter App (`mobile/farmeye_app`)

Native Android & iOS companion app for the **FarmEye V8 Livestock IoT Platform**.

## Features & V8 Safety Parity
- **Multi-Farm & Multi-Shed Scoped Telemetry:** Live Temperature, Humidity, Ammonia (`ppm`), Water Flow (`L/h`), and 24-hour trend chart (`fl_chart`) synced in real time with Supabase Postgres Changes.
- **Exact Hardware Safety Parity:**
  - Ports `manualMode.ts`, `deviceFreshness.ts`, `heatStressIndex.ts`, `deviceSafetyLock.ts`, and `commandAck.ts` into pure Dart (`lib/domain/safety/`).
  - Atomic AUTO ↔ MANUAL mode switching via `set_farm_automation_mode` RPC, clearly displaying "Waiting for hardware" until the ESP32 confirms `manual_override`.
  - 8-channel relay control via `queue_v8_actuator_command` RPC with 12-second ACK polling and immediate `safety_arbiter_rejected` refusal feedback.
  - Offline command & farm-record queues (10-minute command TTL, scoped local sensor cache, full cache wipe on sign-out).
- **Daily Farm Operations & Worker Kiosk:** Eggs, Mortality, Feed, and Finance logging with RBAC gating (`can_log_daily_data`, `can_change_hardware`), plus a simplified Worker Kiosk mode.
- **Bilingual (বাংলা / English):** Zero network font dependencies for reliable offline farm operation.

## Build & Run Locally
Requires Flutter SDK `3.27.x` (Dart `>=3.5.0`) and Android SDK / Xcode.

```bash
cd mobile/farmeye_app
flutter pub get
flutter analyze --fatal-infos
flutter test

# Run on Android / Emulator
flutter run \
  --dart-define=SUPABASE_URL=https://YOUR_PROJECT.supabase.co \
  --dart-define=SUPABASE_ANON_KEY=YOUR_SUPABASE_ANON_KEY

# Build release APK
flutter build apk --release \
  --dart-define=SUPABASE_URL=https://YOUR_PROJECT.supabase.co \
  --dart-define=SUPABASE_ANON_KEY=YOUR_SUPABASE_ANON_KEY
```

## Pre-built APK via GitHub Actions
Every push touching `mobile/farmeye_app/**` automatically runs `.github/workflows/flutter-ci.yml` (`flutter analyze --fatal-infos`, `flutter test`, and `flutter build apk --debug`) and uploads `farmeye-flutter-debug-apk` under the workflow run's **Artifacts** tab.
