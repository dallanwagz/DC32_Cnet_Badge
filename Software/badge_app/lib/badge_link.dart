/// Link layer between the app and the badge (A3).
///
/// [BadgeLink] is the abstract contract used by the UI and the tests.
/// [ReactiveBleBadgeLink] is the real implementation over
/// `flutter_reactive_ble`; [FakeBadgeLink] is an in-memory implementation for
/// tests that clamps through [BadgeSettings.decode] exactly like the badge.
library;

import 'dart:async';
import 'dart:typed_data';

import 'package:flutter_reactive_ble/flutter_reactive_ble.dart';

import 'protocol.dart';

// ---------------------------------------------------------------------------
// Badges found while scanning
// ---------------------------------------------------------------------------

/// A badge seen while scanning, advertising the P1 service.
class FoundBadge {
  /// BLE device id (a MAC address on Android, a uuid on iOS).
  final String id;

  /// Advertised name, normally [badgeAdvertisedName].
  final String name;

  /// Received signal strength in dBm.
  final int rssi;

  const FoundBadge({required this.id, required this.name, required this.rssi});

  @override
  String toString() => 'FoundBadge(id: $id, name: $name, rssi: $rssi)';
}

// ---------------------------------------------------------------------------
// Errors
// ---------------------------------------------------------------------------

/// Any failure of the link that is not a pairing refusal.
class BadgeLinkException implements Exception {
  final String message;

  const BadgeLinkException(this.message);

  @override
  String toString() => 'BadgeLinkException: $message';
}

/// The badge refused pairing: it is not bonded with this phone and its pairing
/// window is closed.
class PairingRefusedException extends BadgeLinkException {
  const PairingRefusedException(super.message);

  @override
  String toString() => 'PairingRefusedException: $message';
}

/// Bluetooth on the phone is off, not allowed for this app, or missing.
class BluetoothNotReadyException extends BadgeLinkException {
  const BluetoothNotReadyException(super.message);

  @override
  String toString() => message;
}

/// The key fragments of a platform error text that mean "pairing refused".
const List<String> pairingErrorKeywords = <String>[
  'auth',
  'encrypt',
  'pair',
  'insufficient',
];

/// True when [text] looks like an authentication / encryption / pairing
/// failure, matched case-insensitively.
bool isPairingErrorText(String text) {
  final lower = text.toLowerCase();
  for (final keyword in pairingErrorKeywords) {
    if (lower.contains(keyword)) return true;
  }
  return false;
}

// ---------------------------------------------------------------------------
// BadgeLink
// ---------------------------------------------------------------------------

/// The operations the badge offers, abstracted so tests can use a fake.
abstract class BadgeLink {
  /// Scans for badges advertising the P1 service. Each event is the list of
  /// badges found so far, in discovery order.
  Stream<List<FoundBadge>> scan();

  /// Connects to the badge with the given device [id].
  Future<void> connect(String id);

  /// Reads and decodes STATUS (P3).
  Future<BadgeStatus> readStatus();

  /// Reads and decodes SETTINGS (P4). Throws [PairingRefusedException] when the
  /// badge refuses pairing.
  Future<BadgeSettings> readSettings();

  /// Writes the whole 16-byte SETTINGS value, waits about 400 ms, re-reads and
  /// returns what the badge reports. Throws [PairingRefusedException] when the
  /// badge refuses pairing.
  Future<BadgeSettings> writeSettings(BadgeSettings settings);

  /// Writes one COMMAND byte (P6). Throws [PairingRefusedException] when the
  /// badge refuses pairing.
  Future<void> sendCommand(int command);

  /// STATUS notifications (P3).
  Stream<BadgeStatus> statusUpdates();

  /// PADS notifications (P5).
  Stream<PadReadings> padReadings();

  /// Drops the link.
  Future<void> disconnect();

  /// The connected device's id, or null.
  String? get deviceId;

  /// Reads INFO (SPEC-OTA T1). Throws [OtaUnavailableException] when the badge (or this phone's cached view of
  /// it) has no OTA characteristics (G10).
  Future<BadgeInfo> readInfo();

  /// Reads the OTA status (T4).
  Future<OtaStatus> readOtaStatus();

  /// OTA status notifications (T4/G3).
  Stream<OtaStatus> otaStatusUpdates();

  /// Writes an OTA_CONTROL command (T2), with response.
  Future<void> otaControl(List<int> bytes);

  /// Writes an OTA_DATA chunk (T3), without response (G2).
  Future<void> otaData(List<int> bytes);

  /// Asks for a large ATT MTU and returns the one in use (G9).
  Future<int> negotiateMtu();
}

/// The badge offers no firmware update characteristics, or this phone still has the badge's old Bluetooth
/// service list cached (SPEC-OTA G10).
class OtaUnavailableException implements Exception {
  const OtaUnavailableException();

  static const String help = 'This phone does not see the badge\'s firmware update service. In iPhone '
      'Settings > Bluetooth, tap the (i) next to FONY BITMAN and choose Forget This Device. Then hold Play on the '
      'badge for 3 seconds and connect again.';

  @override
  String toString() => help;
}

// ---------------------------------------------------------------------------
// ReactiveBleBadgeLink
// ---------------------------------------------------------------------------

/// [BadgeLink] over `flutter_reactive_ble`.
class ReactiveBleBadgeLink implements BadgeLink {
  /// Delay between a SETTINGS write and the re-read, per A4.
  static const Duration rereadDelay = Duration(milliseconds: 400);

  final FlutterReactiveBle _ble;

  ReactiveBleBadgeLink({FlutterReactiveBle? ble})
      : _ble = ble ?? FlutterReactiveBle();

  static final Uuid _serviceUuid = Uuid.parse(badgeServiceUuid);
  static final Uuid _statusUuid = Uuid.parse(statusCharacteristicUuid);
  static final Uuid _settingsUuid = Uuid.parse(settingsCharacteristicUuid);
  static final Uuid _padsUuid = Uuid.parse(padsCharacteristicUuid);
  static final Uuid _commandUuid = Uuid.parse(commandCharacteristicUuid);
  static final Uuid _infoUuid = Uuid.parse(infoCharacteristicUuid);
  static final Uuid _otaControlUuid = Uuid.parse(otaControlCharacteristicUuid);
  static final Uuid _otaDataUuid = Uuid.parse(otaDataCharacteristicUuid);

  String? _deviceId;
  StreamSubscription<ConnectionStateUpdate>? _connectionSub;

  String get _id {
    final id = _deviceId;
    if (id == null) throw const BadgeLinkException('Not connected');
    return id;
  }

  QualifiedCharacteristic _characteristic(Uuid characteristic, String device) =>
      QualifiedCharacteristic(
        characteristicId: characteristic,
        serviceId: _serviceUuid,
        deviceId: device,
      );

  QualifiedCharacteristic get _statusChar =>
      _characteristic(_statusUuid, _id);
  QualifiedCharacteristic get _settingsChar =>
      _characteristic(_settingsUuid, _id);
  QualifiedCharacteristic get _padsChar => _characteristic(_padsUuid, _id);
  QualifiedCharacteristic get _commandChar =>
      _characteristic(_commandUuid, _id);
  QualifiedCharacteristic get _infoChar => _characteristic(_infoUuid, _id);
  QualifiedCharacteristic get _otaControlChar => _characteristic(_otaControlUuid, _id);
  QualifiedCharacteristic get _otaDataChar => _characteristic(_otaDataUuid, _id);

  @override
  String? get deviceId => _deviceId;

  @override
  Future<BadgeInfo> readInfo() async {
    final List<int> bytes;
    try {
      bytes = await _ble.readCharacteristic(_infoChar);
    } catch (error) {
      final text = error.toString().toLowerCase();
      if (text.contains('not found') || text.contains('unknown') || text.contains('characteristic')) {
        throw const OtaUnavailableException();
      }
      rethrow;
    }
    final info = BadgeInfo.decode(bytes);
    if (info == null) throw BadgeLinkException('Bad INFO length ${bytes.length}');
    return info;
  }

  @override
  Future<OtaStatus> readOtaStatus() => _guard(() async {
        final bytes = await _ble.readCharacteristic(_otaControlChar);
        final status = OtaStatus.decode(bytes);
        if (status == null) throw BadgeLinkException('Bad OTA status length ${bytes.length}');
        return status;
      });

  @override
  Stream<OtaStatus> otaStatusUpdates() =>
      _ble.subscribeToCharacteristic(_otaControlChar).map(OtaStatus.decode).where((s) => s != null).cast<OtaStatus>();

  @override
  Future<void> otaControl(List<int> bytes) => _guard(() async {
        await _ble.writeCharacteristicWithResponse(_otaControlChar, value: bytes);
      });

  @override
  Future<void> otaData(List<int> bytes) => _guard(() async {
        await _ble.writeCharacteristicWithoutResponse(_otaDataChar, value: bytes);
      });

  @override
  Future<int> negotiateMtu() async {
    try {
      return await _ble.requestMtu(deviceId: _id, mtu: 517);
    } catch (_) {
      return 23;
    }
  }

  @override
  Stream<List<FoundBadge>> scan() async* {
    final found = <String, FoundBadge>{};
    // A scan started before Bluetooth is ready (on iOS, while the permission
    // prompt is still up) never reports anything, so wait for ready first.
    // Off or not allowed is reported, and the wait goes on: the scan starts
    // as soon as the person fixes it.
    BleStatus? reported;
    await for (final status in _ble.statusStream) {
      if (status == BleStatus.ready) break;
      final problem = switch (status) {
        BleStatus.poweredOff => 'Bluetooth is off. Turn it on to find your badge.',
        BleStatus.unauthorized =>
          'This app is not allowed to use Bluetooth. Allow it in Settings.',
        BleStatus.unsupported => 'This phone does not support Bluetooth LE.',
        BleStatus.locationServicesDisabled =>
          'Location services are off; Android needs them to scan.',
        _ => null,
      };
      if (problem != null && status != reported) {
        reported = status;
        yield* Stream<List<FoundBadge>>.error(BluetoothNotReadyException(problem));
      }
    }
    yield* _ble
        .scanForDevices(withServices: <Uuid>[_serviceUuid])
        .map((device) {
      found[device.id] = FoundBadge(
        id: device.id,
        name: device.name.isEmpty ? badgeAdvertisedName : device.name,
        rssi: device.rssi,
      );
      return List<FoundBadge>.unmodifiable(found.values);
    });
  }

  @override
  Future<void> connect(String id) async {
    await disconnect();
    final completer = Completer<void>();
    _connectionSub = _ble
        .connectToDevice(
          id: id,
          servicesWithCharacteristicsToDiscover: <Uuid, List<Uuid>>{
            // Every characteristic the app uses must be listed, or iOS never discovers it (SPEC-OTA T1)
            _serviceUuid: <Uuid>[
              _statusUuid,
              _settingsUuid,
              _padsUuid,
              _commandUuid,
              _infoUuid,
              _otaControlUuid,
              _otaDataUuid,
            ],
          },
          connectionTimeout: const Duration(seconds: 15),
        )
        .listen(
      (update) {
        if (update.connectionState == DeviceConnectionState.connected &&
            !completer.isCompleted) {
          completer.complete();
        } else if (update.connectionState ==
                DeviceConnectionState.disconnected &&
            !completer.isCompleted) {
          completer.completeError(
              const BadgeLinkException('Connection to the badge failed'));
        }
      },
      onError: (Object error) {
        if (!completer.isCompleted) {
          completer.completeError(BadgeLinkException('Connection failed: $error'));
        }
      },
    );
    _deviceId = id;
    try {
      await completer.future;
    } catch (_) {
      await disconnect();
      rethrow;
    }
  }

  @override
  Future<BadgeStatus> readStatus() => _guard(() async {
        final bytes = await _ble.readCharacteristic(_statusChar);
        final status = BadgeStatus.decode(bytes);
        if (status == null) {
          throw BadgeLinkException(
              'Bad STATUS length ${bytes.length}, expected $statusLength');
        }
        return status;
      });

  @override
  Future<BadgeSettings> readSettings() => _guard(_readSettings);

  Future<BadgeSettings> _readSettings() async {
    final bytes = await _ble.readCharacteristic(_settingsChar);
    final result = BadgeSettings.decode(bytes);
    final settings = result.settings;
    if (!result.isOk || settings == null) {
      throw BadgeLinkException('Bad SETTINGS value: ${result.status}');
    }
    return settings;
  }

  @override
  Future<BadgeSettings> writeSettings(BadgeSettings settings) => _guard(() async {
        await _ble.writeCharacteristicWithResponse(
          _settingsChar,
          value: settings.encode(),
        );
        await Future<void>.delayed(rereadDelay);
        return _readSettings();
      });

  @override
  Future<void> sendCommand(int command) => _guard(() async {
        await _ble.writeCharacteristicWithResponse(
          _commandChar,
          value: Uint8List.fromList(<int>[command & 0xFF]),
        );
      });

  @override
  Stream<BadgeStatus> statusUpdates() =>
      _ble.subscribeToCharacteristic(_statusChar).map(BadgeStatus.decode).where(
            (status) => status != null,
          ).cast<BadgeStatus>();

  @override
  Stream<PadReadings> padReadings() =>
      _ble.subscribeToCharacteristic(_padsChar).map(PadReadings.decode).where(
            (pads) => pads != null,
          ).cast<PadReadings>();

  @override
  Future<void> disconnect() async {
    await _connectionSub?.cancel();
    _connectionSub = null;
    _deviceId = null;
  }

  /// Runs [action], turning platform pairing/encryption failures into
  /// [PairingRefusedException].
  Future<T> _guard<T>(Future<T> Function() action) async {
    try {
      return await action();
    } on PairingRefusedException {
      rethrow;
    } catch (error) {
      final text = error.toString();
      if (isPairingErrorText(text)) throw PairingRefusedException(text);
      rethrow;
    }
  }

}

// ---------------------------------------------------------------------------
// FakeBadgeLink
// ---------------------------------------------------------------------------

/// In-memory [BadgeLink] for tests.
///
/// Holds the badge's SETTINGS blob and applies writes through
/// [BadgeSettings.decode], so clamping is real. Tests can refuse pairing,
/// inspect the recorded commands and writes, and push status and pad readings
/// into the streams.
class FakeBadgeLink implements BadgeLink {
  /// Settings blob currently stored "in the badge", always a valid SETTINGS
  /// value (20 bytes).
  Uint8List _blob;

  /// When true, [readSettings], [writeSettings] and [sendCommand] throw
  /// [PairingRefusedException].
  bool refusePairing = false;

  /// Every COMMAND byte written, in order.
  final List<int> commands = <int>[];

  /// Every SETTINGS value written by the app, as sent, in order.
  final List<Uint8List> settingsWrites = <Uint8List>[];

  /// Badges [scan] reports.
  List<FoundBadge> badges = <FoundBadge>[];

  /// The status the badge currently reports (read by [readStatus]).
  BadgeStatus currentStatus;

  /// The last id passed to [connect].
  String? connectedId;

  /// Number of times [connect] was called.
  int connectCount = 0;

  /// Number of times [disconnect] was called.
  int disconnectCount = 0;

  /// When true, [writeSettings] waits [rereadDelay] before re-reading, like
  /// the real badge. Off by default so tests stay fast.
  bool simulatedWriteDelay = false;

  /// Delay used when [simulatedWriteDelay] is on.
  static const Duration rereadDelay = Duration(milliseconds: 400);

  final StreamController<BadgeStatus> _statusController =
      StreamController<BadgeStatus>.broadcast();
  final StreamController<PadReadings> _padsController =
      StreamController<PadReadings>.broadcast();

  FakeBadgeLink({List<FoundBadge>? badges, BadgeStatus? status})
      : _blob = BadgeSettings.defaults().encode(),
        badges = badges ?? <FoundBadge>[],
        currentStatus = status ??
            const BadgeStatus(
              protoVersionValue: protoVersion,
              mode: 0,
              a2dpConnected: false,
              playing: false,
              muted: false,
              volume: 0,
              pairingSecondsLeft: 0,
              modes: modeCount,
              idleAnimations: 8,
              idleAnim: 0,
            );

  /// The settings currently stored in the fake badge.
  BadgeSettings get storedSettings => BadgeSettings.decode(_blob).settings!;

  /// Replaces the stored settings without recording a write (e.g. to set up a
  /// test).
  void setStoredSettings(BadgeSettings settings) {
    _blob = settings.encode();
  }

  @override
  Stream<List<FoundBadge>> scan() =>
      Stream<List<FoundBadge>>.value(List<FoundBadge>.unmodifiable(badges));

  @override
  Future<void> connect(String id) async {
    connectedId = id;
    connectCount++;
    if (_restartPending) {
      // The fake badge "restarted" into the new image, which waits for CONFIRM (SPEC-OTA G8)
      _restartPending = false;
      infoBuild = _otaNewBuild;
      infoImageState = 1;
      otaStatus = const OtaStatus(otaStateIdle, 0, 0);
    }
  }

  @override
  Future<BadgeStatus> readStatus() async => currentStatus;

  @override
  Future<BadgeSettings> readSettings() async {
    _throwIfRefusing();
    return storedSettings;
  }

  @override
  Future<BadgeSettings> writeSettings(BadgeSettings settings) async {
    _throwIfRefusing();
    final encoded = settings.encode();
    settingsWrites.add(encoded);
    final decoded = BadgeSettings.decode(encoded);
    final stored = decoded.settings;
    if (!decoded.isOk || stored == null) {
      throw BadgeLinkException('Bad SETTINGS value: ${decoded.status}');
    }
    _blob = stored.encode();
    if (simulatedWriteDelay) {
      await Future<void>.delayed(rereadDelay);
    }
    return storedSettings;
  }

  @override
  Future<void> sendCommand(int command) async {
    _throwIfRefusing();
    commands.add(command);
  }

  @override
  Stream<BadgeStatus> statusUpdates() => _statusController.stream;

  @override
  Stream<PadReadings> padReadings() => _padsController.stream;

  @override
  Future<void> disconnect() async {
    disconnectCount++;
    connectedId = null;
  }

  /// Pushes a status into the [statusUpdates] stream.
  void pushStatus(BadgeStatus status) {
    currentStatus = status;
    _statusController.add(status);
  }

  /// Pushes pad readings into the [padReadings] stream.
  void pushPads(PadReadings pads) {
    _padsController.add(pads);
  }

  /// Closes the stream controllers; call at the end of a test.
  // --- OTA simulation (SPEC-OTA) -------------------------------------------------------------------------------

  /// Build and version the fake badge runs; image state 0 valid, 1 pending confirmation.
  int infoBuild = 1;
  String infoVersion = '1-test';
  int infoImageState = 0;

  /// The image the fake badge expects (null: accept anything of the announced size).
  List<int>? otaExpectedImage;

  /// Report music playing: BEGIN is refused with E_PLAYING (G6).
  bool otaPlaying = false;

  /// Drop this chunk index on the floor (to test offset errors).
  int? otaDropChunk;

  /// Simulate a dropped link: OTA status reads never complete.
  bool otaHangReads = false;

  /// Every OTA_CONTROL write, in order.
  final List<List<int>> otaControlWrites = <List<int>>[];

  OtaStatus otaStatus = const OtaStatus(otaStateIdle, 0, 0);
  final List<int> _otaBuffer = <int>[];
  int _otaSize = 0;
  int _otaNewBuild = 0;
  int _otaChunks = 0;
  bool _restartPending = false;
  final StreamController<OtaStatus> _otaController = StreamController<OtaStatus>.broadcast();

  void _setOta(int state, int error, int received) {
    otaStatus = OtaStatus(state, error, received);
    _otaController.add(otaStatus);
  }

  @override
  String? get deviceId => connectedId;

  @override
  Future<BadgeInfo> readInfo() async =>
      BadgeInfo(build: infoBuild, slot: 0, imageState: infoImageState, otaState: otaStatus.state, version: infoVersion);

  @override
  Future<OtaStatus> readOtaStatus() => otaHangReads ? Completer<OtaStatus>().future : Future.value(otaStatus);

  @override
  Stream<OtaStatus> otaStatusUpdates() => _otaController.stream;

  @override
  Future<void> otaControl(List<int> bytes) async {
    otaControlWrites.add(List<int>.from(bytes));
    final cmd = bytes.isEmpty ? 0 : bytes[0];
    if (cmd == otaCommandConfirm) {
      if (infoImageState == 1) infoImageState = 0;
      return;
    }
    if (cmd == otaCommandAbort) {
      _setOta(otaStateIdle, 0, 0);
      return;
    }
    if (cmd == otaCommandBegin && bytes.length == 41) {
      if (otaPlaying) {
        _setOta(otaStateError, otaErrorPlaying, 0);
        return;
      }
      _otaSize = bytes[1] | bytes[2] << 8 | bytes[3] << 16 | bytes[4] << 24;
      _otaNewBuild = bytes[37] | bytes[38] << 8 | bytes[39] << 16 | bytes[40] << 24;
      _otaBuffer.clear();
      _otaChunks = 0;
      _setOta(otaStatePreparing, 0, 0);
      scheduleMicrotask(() => _setOta(otaStateReceiving, 0, 0));
      return;
    }
    if (cmd == otaCommandEnd) {
      if (otaStatus.state != otaStateReceiving || _otaBuffer.length != _otaSize) {
        _setOta(otaStateError, 3, _otaBuffer.length);
        return;
      }
      final expected = otaExpectedImage;
      if (expected != null && !_sameBytes(expected, _otaBuffer)) {
        _setOta(otaStateError, 7, _otaBuffer.length);
        return;
      }
      _setOta(otaStateDone, 0, _otaBuffer.length);
      _restartPending = true;
    }
  }

  @override
  Future<void> otaData(List<int> bytes) async {
    if (otaStatus.state != otaStateReceiving) return;
    final index = _otaChunks++;
    if (index == otaDropChunk) return;
    final offset = bytes[0] | bytes[1] << 8 | bytes[2] << 16 | bytes[3] << 24;
    if (offset != _otaBuffer.length) {
      _setOta(otaStateError, 5, _otaBuffer.length);
      return;
    }
    _otaBuffer.addAll(bytes.sublist(4));
    final received = _otaBuffer.length;
    if (_otaChunks % 4 == 0 || received == _otaSize) {
      _setOta(otaStateReceiving, 0, received);
    } else {
      otaStatus = OtaStatus(otaStateReceiving, 0, received);
    }
  }

  @override
  Future<int> negotiateMtu() async => 185;

  static bool _sameBytes(List<int> a, List<int> b) {
    if (a.length != b.length) return false;
    for (var i = 0; i < a.length; i++) {
      if (a[i] != b[i]) return false;
    }
    return true;
  }

  Future<void> close() async {
    await _otaController.close();
    await _statusController.close();
    await _padsController.close();
  }

  void _throwIfRefusing() {
    if (refusePairing) {
      throw const PairingRefusedException('Pairing refused: not bonded');
    }
  }
}
