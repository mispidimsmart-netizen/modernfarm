enum DeviceKey {
  fan('fan', 'fan_on', 'desired_fan_on', 'desired_fan_expires_at'),
  ceilingFan('ceiling_fan', 'ceiling_fan_on', 'desired_ceiling_fan_on', 'desired_ceiling_fan_expires_at'),
  light('light', 'light_on', 'desired_light_on', 'desired_light_expires_at'),
  heater('heater', 'heater_on', 'desired_heater_on', 'desired_heater_expires_at'),
  fogger('fogger', 'fogger_on', 'desired_fogger_on', 'desired_fogger_expires_at'),
  alarm('alarm', 'alarm_on', 'desired_alarm_on', 'desired_alarm_expires_at'),
  sprinkler('sprinkler', 'sprinkler_on', 'desired_sprinkler_on', 'desired_sprinkler_expires_at'),
  circulationFan('circulation_fan', 'circulation_fan_on', 'desired_circulation_fan_on', 'desired_circulation_fan_expires_at');

  const DeviceKey(this.commandType, this.actualColumn, this.desiredColumn, this.expiresColumn);

  final String commandType;
  final String actualColumn;
  final String desiredColumn;
  final String expiresColumn;
}

double? _toDouble(dynamic v) {
  if (v == null) return null;
  if (v is num) return v.toDouble();
  return double.tryParse(v.toString());
}

int? _toInt(dynamic v) {
  if (v == null) return null;
  if (v is int) return v;
  if (v is num) return v.toInt();
  return int.tryParse(v.toString());
}

class Farm {
  const Farm({
    required this.id,
    required this.name,
    required this.nameEn,
    this.location,
  });

  final String id;
  final String name;
  final String nameEn;
  final String? location;

  factory Farm.fromJson(Map<String, dynamic> json) => Farm(
        id: json['id'].toString(),
        name: (json['name'] ?? json['name_en'] ?? 'Farm').toString(),
        nameEn: (json['name_en'] ?? json['name'] ?? 'Farm').toString(),
        location: json['location']?.toString(),
      );
}

class Shed {
  const Shed({
    required this.id,
    required this.farmId,
    required this.name,
    required this.nameEn,
    required this.farmType,
    this.birdCapacity,
    this.isActive = true,
  });

  final String id;
  final String farmId;
  final String name;
  final String nameEn;
  final String farmType;
  final int? birdCapacity;
  final bool isActive;

  factory Shed.fromJson(Map<String, dynamic> json) => Shed(
        id: json['id'].toString(),
        farmId: (json['farm_id'] ?? '').toString(),
        name: (json['name'] ?? json['name_en'] ?? 'Shed').toString(),
        nameEn: (json['name_en'] ?? json['name'] ?? 'Shed').toString(),
        farmType: (json['farm_type'] ?? 'layer').toString(),
        birdCapacity: _toInt(json['bird_capacity']),
        isActive: json['is_active'] != false,
      );
}

class FarmSettings {
  const FarmSettings({
    required this.farmId,
    required this.automationMode,
    required this.temperatureMax,
    required this.temperatureMin,
    required this.ammoniaMax,
    required this.humidityMin,
    required this.humidityMax,
    required this.safetyEngineEnabled,
    required this.hsiAutomationEnabled,
    required this.hsiMildThreshold,
    required this.hsiModerateThreshold,
    required this.hsiSevereThreshold,
    required this.hsiEmergencyThreshold,
  });

  final String farmId;
  final String automationMode;
  final double temperatureMax;
  final double temperatureMin;
  final double ammoniaMax;
  final double humidityMin;
  final double humidityMax;
  final bool safetyEngineEnabled;
  final bool hsiAutomationEnabled;
  final double hsiMildThreshold;
  final double hsiModerateThreshold;
  final double hsiSevereThreshold;
  final double hsiEmergencyThreshold;

  factory FarmSettings.fromJson(Map<String, dynamic> json) => FarmSettings(
        farmId: (json['farm_id'] ?? '').toString(),
        automationMode: (json['automation_mode'] ?? 'AUTO').toString(),
        temperatureMax: _toDouble(json['temperature_max']) ?? 33.0,
        temperatureMin: _toDouble(json['temperature_min']) ?? 18.0,
        ammoniaMax: _toDouble(json['ammonia_max']) ?? 25.0,
        humidityMin: _toDouble(json['humidity_min']) ?? 40.0,
        humidityMax: _toDouble(json['humidity_max']) ?? 80.0,
        safetyEngineEnabled: json['safety_engine_enabled'] != false,
        hsiAutomationEnabled: json['hsi_automation_enabled'] != false,
        hsiMildThreshold: _toDouble(json['hsi_mild_threshold']) ?? 75.0,
        hsiModerateThreshold: _toDouble(json['hsi_moderate_threshold']) ?? 80.0,
        hsiSevereThreshold: _toDouble(json['hsi_severe_threshold']) ?? 85.0,
        hsiEmergencyThreshold: _toDouble(json['hsi_emergency_threshold']) ?? 90.0,
      );
}

class SensorReading {
  const SensorReading({
    required this.temperature,
    required this.humidity,
    required this.ammonia,
    required this.waterUsage,
    this.temperature2,
    this.recordedAt,
  });

  final double temperature;
  final double humidity;
  final double ammonia;
  final double waterUsage;
  final double? temperature2;
  final DateTime? recordedAt;

  factory SensorReading.fromJson(Map<String, dynamic> json) => SensorReading(
        temperature: _toDouble(json['temperature']) ?? 0.0,
        humidity: _toDouble(json['humidity']) ?? 0.0,
        ammonia: _toDouble(json['ammonia']) ?? 0.0,
        waterUsage: _toDouble(json['water_usage']) ?? 0.0,
        temperature2: _toDouble(json['temperature2']),
        recordedAt: json['recorded_at'] != null
            ? DateTime.tryParse(json['recorded_at'].toString())
            : null,
      );

  Map<String, dynamic> toJson() => {
        'temperature': temperature,
        'humidity': humidity,
        'ammonia': ammonia,
        'water_usage': waterUsage,
        'temperature2': temperature2,
        'recorded_at': recordedAt?.toUtc().toIso8601String(),
      };
}

class DeviceStatusModel {
  const DeviceStatusModel({
    required this.raw,
    this.manualOverride,
    this.desiredManualOverride,
    this.powerOn = true,
    this.lastDeviceAckAt,
    this.automationState,
  });

  final Map<String, dynamic> raw;
  final bool? manualOverride;
  final bool? desiredManualOverride;
  final bool powerOn;
  final String? lastDeviceAckAt;
  final String? automationState;

  bool actualFor(DeviceKey key) => raw[key.actualColumn] == true;

  bool desiredFor(DeviceKey key) => raw[key.desiredColumn] == true;

  DateTime? expiresAtFor(DeviceKey key) {
    final v = raw[key.expiresColumn];
    return v == null ? null : DateTime.tryParse(v.toString());
  }

  factory DeviceStatusModel.fromJson(Map<String, dynamic> json) => DeviceStatusModel(
        raw: Map<String, dynamic>.from(json),
        manualOverride: json['manual_override'] as bool?,
        desiredManualOverride: json['desired_manual_override'] as bool?,
        powerOn: json['power_on'] != false,
        lastDeviceAckAt: json['last_device_ack_at']?.toString(),
        automationState: json['automation_state']?.toString(),
      );
}

class DeviceHealthModel {
  const DeviceHealthModel({
    required this.id,
    required this.deviceTokenId,
    required this.isOnline,
    this.shedId,
    this.lastSeenAt,
    this.lastCloudSyncAt,
    this.firmwareVersion,
    this.wifiSignalStrength,
    this.uptimeSeconds,
    this.failsafeMode = false,
    this.errorCount = 0,
  });

  final String id;
  final String deviceTokenId;
  final String? shedId;
  final bool isOnline;
  final String? lastSeenAt;
  final String? lastCloudSyncAt;
  final String? firmwareVersion;
  final int? wifiSignalStrength;
  final int? uptimeSeconds;
  final bool failsafeMode;
  final int errorCount;

  factory DeviceHealthModel.fromJson(Map<String, dynamic> json) => DeviceHealthModel(
        id: (json['id'] ?? '').toString(),
        deviceTokenId: (json['device_token_id'] ?? '').toString(),
        shedId: json['shed_id']?.toString(),
        isOnline: json['is_online'] == true,
        lastSeenAt: json['last_seen_at']?.toString(),
        lastCloudSyncAt: json['last_cloud_sync_at']?.toString(),
        firmwareVersion: json['firmware_version']?.toString(),
        wifiSignalStrength: _toInt(json['wifi_signal_strength']),
        uptimeSeconds: _toInt(json['uptime_seconds']),
        failsafeMode: json['failsafe_mode'] == true,
        errorCount: _toInt(json['error_count']) ?? 0,
      );
}

class FarmAlertModel {
  const FarmAlertModel({
    required this.id,
    required this.alertType,
    required this.severity,
    required this.message,
    this.messageBn,
    this.acknowledged = false,
    this.acknowledgedAt,
    this.createdAt,
  });

  final String id;
  final String alertType;
  final String severity;
  final String message;
  final String? messageBn;
  final bool acknowledged;
  final String? acknowledgedAt;
  final DateTime? createdAt;

  factory FarmAlertModel.fromJson(Map<String, dynamic> json) => FarmAlertModel(
        id: json['id'].toString(),
        alertType: (json['alert_type'] ?? 'system').toString(),
        severity: (json['severity'] ?? 'info').toString(),
        message: (json['message'] ?? '').toString(),
        messageBn: json['message_bn']?.toString(),
        acknowledged: json['acknowledged'] == true,
        acknowledgedAt: json['acknowledged_at']?.toString(),
        createdAt: json['created_at'] != null
            ? DateTime.tryParse(json['created_at'].toString())
            : null,
      );
}

class UserPermissionsModel {
  const UserPermissionsModel({
    required this.canManageFarm,
    required this.canChangeHardware,
    required this.canLogDailyData,
    required this.isSuperAdmin,
  });

  final bool canManageFarm;
  final bool canChangeHardware;
  final bool canLogDailyData;
  final bool isSuperAdmin;

  static const UserPermissionsModel viewer = UserPermissionsModel(
    canManageFarm: false,
    canChangeHardware: false,
    canLogDailyData: false,
    isSuperAdmin: false,
  );
}

class QueuedCommand {
  const QueuedCommand({
    required this.clientRequestId,
    required this.farmId,
    required this.shedId,
    required this.deviceTokenId,
    required this.commandType,
    required this.commandValue,
    required this.queuedAtIso,
  });

  final String clientRequestId;
  final String farmId;
  final String? shedId;
  final String? deviceTokenId;
  final String commandType;
  final bool commandValue;
  final String queuedAtIso;

  bool get isExpired {
    final queued = DateTime.tryParse(queuedAtIso);
    if (queued == null) return true;
    return DateTime.now().toUtc().difference(queued.toUtc()) > const Duration(minutes: 10);
  }

  Map<String, dynamic> toJson() => {
        'client_request_id': clientRequestId,
        'farm_id': farmId,
        'shed_id': shedId,
        'device_token_id': deviceTokenId,
        'command_type': commandType,
        'command_value': commandValue,
        'queued_at_iso': queuedAtIso,
      };

  factory QueuedCommand.fromJson(Map<String, dynamic> json) => QueuedCommand(
        clientRequestId: json['client_request_id'].toString(),
        farmId: json['farm_id'].toString(),
        shedId: json['shed_id']?.toString(),
        deviceTokenId: json['device_token_id']?.toString(),
        commandType: json['command_type'].toString(),
        commandValue: json['command_value'] == true,
        queuedAtIso: json['queued_at_iso'].toString(),
      );
}
