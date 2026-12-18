import 'dart:async';
import 'package:connectivity_plus/connectivity_plus.dart';
import 'package:flutter_riverpod/flutter_riverpod.dart';
import 'package:shared_preferences/shared_preferences.dart';
import 'package:supabase_flutter/supabase_flutter.dart';
import '../core/i18n/app_strings.dart';
import '../data/alerts_repository.dart';
import '../data/auth_repository.dart';
import '../data/command_repository.dart';
import '../data/farm_repository.dart';
import '../data/local_storage_service.dart';
import '../data/records_repository.dart';
import '../data/telemetry_repository.dart';
import '../domain/models/farm_models.dart';
import '../domain/safety/device_freshness.dart';
import '../domain/safety/manual_mode.dart';

final sharedPrefsProvider = Provider<SharedPreferences>(
  (_) => throw UnimplementedError('sharedPrefsProvider must be overridden at startup'),
);

final localStorageProvider = Provider<LocalStorageService>(
  (ref) => LocalStorageService(ref.watch(sharedPrefsProvider)),
);

final supabaseClientProvider = Provider<SupabaseClient>(
  (_) => Supabase.instance.client,
);

final authRepositoryProvider = Provider<AuthRepository>(
  (ref) => AuthRepository(ref.watch(supabaseClientProvider), ref.watch(localStorageProvider)),
);

final farmRepositoryProvider = Provider<FarmRepository>(
  (ref) => FarmRepository(ref.watch(supabaseClientProvider)),
);

final telemetryRepositoryProvider = Provider<TelemetryRepository>(
  (ref) => TelemetryRepository(ref.watch(supabaseClientProvider)),
);

final commandRepositoryProvider = Provider<CommandRepository>(
  (ref) => CommandRepository(ref.watch(supabaseClientProvider), ref.watch(localStorageProvider)),
);

final alertsRepositoryProvider = Provider<AlertsRepository>(
  (ref) => AlertsRepository(ref.watch(supabaseClientProvider)),
);

final recordsRepositoryProvider = Provider<RecordsRepository>(
  (ref) => RecordsRepository(ref.watch(supabaseClientProvider), ref.watch(localStorageProvider)),
);

class LanguageNotifier extends Notifier<AppLanguage> {
  @override
  AppLanguage build() => ref.watch(localStorageProvider).loadLanguage();

  Future<void> setLanguage(AppLanguage lang) async {
    state = lang;
    await ref.read(localStorageProvider).saveLanguage(lang);
  }
}

final languageProvider = NotifierProvider<LanguageNotifier, AppLanguage>(LanguageNotifier.new);

final stringsProvider = Provider<S>((ref) => S(ref.watch(languageProvider)));

final authStateStreamProvider = StreamProvider<Session?>((ref) {
  final repo = ref.watch(authRepositoryProvider);
  final ctrl = StreamController<Session?>();
  ctrl.add(repo.currentSession);
  final sub = repo.onAuthStateChange.listen((state) {
    ctrl.add(state.session);
  });
  ref.onDispose(() {
    sub.cancel();
    ctrl.close();
  });
  return ctrl.stream;
});

final currentUserProvider = Provider<User?>((ref) {
  final sessionAsync = ref.watch(authStateStreamProvider);
  return sessionAsync.valueOrNull?.user ?? ref.watch(authRepositoryProvider).currentUser;
});

final connectivityOnlineProvider = StreamProvider<bool>((ref) async* {
  final conn = Connectivity();
  final initial = await conn.checkConnectivity();
  yield initial.any((r) => r != ConnectivityResult.none);
  await for (final list in conn.onConnectivityChanged) {
    yield list.any((r) => r != ConnectivityResult.none);
  }
});

final farmsProvider = FutureProvider<List<Farm>>((ref) async {
  final user = ref.watch(currentUserProvider);
  if (user == null) return [];
  return ref.watch(farmRepositoryProvider).fetchFarms();
});

class SelectedFarmNotifier extends Notifier<String?> {
  @override
  String? build() {
    final user = ref.watch(currentUserProvider);
    if (user == null) return null;
    final stored = ref.watch(localStorageProvider).loadSelectedFarmId();
    final farms = ref.watch(farmsProvider).valueOrNull;
    if (farms == null || farms.isEmpty) return stored;
    if (stored != null && farms.any((f) => f.id == stored)) return stored;
    return farms.first.id;
  }

  Future<void> select(String farmId) async {
    state = farmId;
    await ref.read(localStorageProvider).saveSelectedFarmId(farmId);
  }
}

final selectedFarmIdProvider = NotifierProvider<SelectedFarmNotifier, String?>(
  SelectedFarmNotifier.new,
);

final shedsProvider = FutureProvider<List<Shed>>((ref) async {
  final farmId = ref.watch(selectedFarmIdProvider);
  if (farmId == null) return [];
  return ref.watch(farmRepositoryProvider).fetchSheds(farmId);
});

class SelectedShedNotifier extends Notifier<String?> {
  @override
  String? build() {
    final farmId = ref.watch(selectedFarmIdProvider);
    if (farmId == null) return null;
    final stored = ref.watch(localStorageProvider).loadSelectedShedId(farmId);
    final sheds = ref.watch(shedsProvider).valueOrNull;
    if (sheds == null || sheds.isEmpty) return stored;
    if (stored != null && sheds.any((s) => s.id == stored)) return stored;
    return sheds.first.id;
  }

  Future<void> select(String shedId) async {
    final farmId = ref.read(selectedFarmIdProvider);
    state = shedId;
    if (farmId != null) {
      await ref.read(localStorageProvider).saveSelectedShedId(farmId, shedId);
    }
  }
}

final selectedShedIdProvider = NotifierProvider<SelectedShedNotifier, String?>(
  SelectedShedNotifier.new,
);

final currentShedProvider = Provider<Shed?>((ref) {
  final shedId = ref.watch(selectedShedIdProvider);
  final sheds = ref.watch(shedsProvider).valueOrNull;
  if (sheds == null || sheds.isEmpty) return null;
  if (shedId == null) return sheds.first;
  return sheds.cast<Shed?>().firstWhere((s) => s?.id == shedId, orElse: () => sheds.first);
});

final farmSettingsProvider = FutureProvider<FarmSettings?>((ref) async {
  final farmId = ref.watch(selectedFarmIdProvider);
  if (farmId == null) return null;
  return ref.watch(farmRepositoryProvider).fetchFarmSettings(farmId);
});

final permissionsProvider = FutureProvider<UserPermissionsModel>((ref) async {
  final user = ref.watch(currentUserProvider);
  final farmId = ref.watch(selectedFarmIdProvider);
  if (user == null || farmId == null) return UserPermissionsModel.viewer;
  return ref.watch(farmRepositoryProvider).fetchPermissions(userId: user.id, farmId: farmId);
});

final latestSensorProvider = FutureProvider<SensorReading?>((ref) async {
  final user = ref.watch(currentUserProvider);
  final farmId = ref.watch(selectedFarmIdProvider);
  final shedId = ref.watch(selectedShedIdProvider);
  if (user == null || farmId == null) return null;

  final storage = ref.watch(localStorageProvider);
  try {
    final fresh = await ref
        .watch(telemetryRepositoryProvider)
        .fetchLatestReading(farmId: farmId, shedId: shedId);
    if (fresh != null) {
      await storage.saveCachedSensor(user.id, farmId, shedId, fresh);
      return fresh;
    }
  } catch (_) {}
  return storage.loadCachedSensor(user.id, farmId, shedId);
});

final recentSensorsProvider = FutureProvider<List<SensorReading>>((ref) async {
  final farmId = ref.watch(selectedFarmIdProvider);
  final shedId = ref.watch(selectedShedIdProvider);
  if (farmId == null) return [];
  return ref.watch(telemetryRepositoryProvider).fetchRecentReadings(farmId: farmId, shedId: shedId);
});

final deviceStatusProvider = FutureProvider<DeviceStatusModel?>((ref) async {
  final farmId = ref.watch(selectedFarmIdProvider);
  final shedId = ref.watch(selectedShedIdProvider);
  if (farmId == null) return null;
  return ref.watch(telemetryRepositoryProvider).fetchDeviceStatus(farmId: farmId, shedId: shedId);
});

final deviceHealthListProvider = FutureProvider<List<DeviceHealthModel>>((ref) async {
  final farmId = ref.watch(selectedFarmIdProvider);
  final shedId = ref.watch(selectedShedIdProvider);
  if (farmId == null) return [];
  return ref.watch(telemetryRepositoryProvider).fetchDeviceHealth(farmId: farmId, shedId: shedId);
});

final latestDeviceHealthProvider = Provider<DeviceHealthModel?>((ref) {
  final list = ref.watch(deviceHealthListProvider).valueOrNull;
  if (list == null || list.isEmpty) return null;
  return list.first;
});

final alertsProvider = FutureProvider<List<FarmAlertModel>>((ref) async {
  final farmId = ref.watch(selectedFarmIdProvider);
  if (farmId == null) return [];
  return ref.watch(alertsRepositoryProvider).fetchAlerts(farmId);
});

final manualModeSourcesProvider = Provider<ManualModeSources>((ref) {
  final settings = ref.watch(farmSettingsProvider).valueOrNull;
  final status = ref.watch(deviceStatusProvider).valueOrNull;
  return ManualModeSources(
    automationMode: settings?.automationMode,
    desiredManualOverride: status?.desiredManualOverride,
    manualOverride: status?.manualOverride,
  );
});

final isManualModeProvider = Provider<bool>(
  (ref) => deriveManualMode(ref.watch(manualModeSourcesProvider)),
);

final isHardwareOnlineProvider = Provider<bool>((ref) {
  final health = ref.watch(latestDeviceHealthProvider);
  final status = ref.watch(deviceStatusProvider).valueOrNull;
  return isDeviceOnline(isOnline: health?.isOnline, lastSeenAt: health?.lastSeenAt) ||
      isDeviceStatusOnline(lastDeviceAckAt: status?.lastDeviceAckAt);
});

final pendingQueueCountProvider = StateProvider<int>((ref) {
  final storage = ref.watch(localStorageProvider);
  return storage.loadCommandQueue().length + storage.loadRecordQueue().length;
});

/// Keeps Realtime Postgres subscriptions alive for the active farm and
/// invalidates telemetry/settings providers immediately when updates arrive.
final realtimeSyncCoordinatorProvider = Provider<void>((ref) {
  final farmId = ref.watch(selectedFarmIdProvider);
  if (farmId == null) return;
  final repo = ref.watch(telemetryRepositoryProvider);
  final channel = repo.subscribeFarmUpdates(
    farmId: farmId,
    onUpdate: () {
      ref.invalidate(latestSensorProvider);
      ref.invalidate(recentSensorsProvider);
      ref.invalidate(deviceStatusProvider);
      ref.invalidate(deviceHealthListProvider);
      ref.invalidate(farmSettingsProvider);
      ref.invalidate(alertsProvider);
    },
  );
  ref.onDispose(() {
    repo.unsubscribe(channel);
  });
});

Future<void> signOutAndResetApp(WidgetRef ref) async {
  await ref.read(authRepositoryProvider).signOut();
  ref.invalidate(farmsProvider);
  ref.invalidate(selectedFarmIdProvider);
  ref.invalidate(shedsProvider);
  ref.invalidate(selectedShedIdProvider);
  ref.invalidate(farmSettingsProvider);
  ref.invalidate(permissionsProvider);
  ref.invalidate(latestSensorProvider);
  ref.invalidate(deviceStatusProvider);
  ref.invalidate(deviceHealthListProvider);
  ref.invalidate(alertsProvider);
  ref.invalidate(pendingQueueCountProvider);
}
