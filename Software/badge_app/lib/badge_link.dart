/// Link layer between the app and the badge (A3).
///
/// [BadgeLink] is the abstract contract used by the UI and the tests.
/// [ReactiveBleBadgeLink] is the real implementation over
/// `flutter_reactive_ble`; [FakeBadgeLink] is an in-memory implementation for
/// tests that clamps through [BadgeSettings.decode] exactly like the badge.
library;

import 'dart:async';

import 'package:flutter/foundation.dart';
import 'package:flutter/services.dart';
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

/// Bluetooth on this phone, as far as the app is concerned (SPEC-APP SR4).
enum PhoneBluetooth {
  /// Not known yet, or restarting.
  unknown,
  ready,
  off,

  /// The person has not allowed the app to use it.
  notAllowed,
  unsupported,

  /// Android 11 and older find no devices while location is switched off.
  locationOff,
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
  /// The state of the phone's Bluetooth, starting with the current one (SPEC-APP SR4).
  Stream<PhoneBluetooth> phoneBluetooth();

  /// Scans for badges advertising the P1 service, as soon as Bluetooth is ready.
  /// Each event is the list of badges found so far, in discovery order.
  Stream<List<FoundBadge>> scan();

  /// Connects to the badge with the given device [id]. [withSound]: an iPhone is asked to connect the badge's sound as
  /// well, as soon as it has a key for it (SPEC-PAIR K18). Android has nothing like it.
  Future<void> connect(String id, {bool withSound = false});

  /// Reads and decodes STATUS (P3).
  Future<BadgeStatus> readStatus();

  /// Reads and decodes SETTINGS (P4). Throws [PairingRefusedException] when the
  /// badge refuses pairing.
  Future<BadgeSettings> readSettings();

  /// Writes the whole 16-byte SETTINGS value, waits about 400 ms, re-reads and
  /// returns what the badge reports. Throws [PairingRefusedException] when the
  /// badge refuses pairing.
  Future<BadgeSettings> writeSettings(BadgeSettings settings);

  /// Writes the whole SETTINGS value and returns when the badge has it, without reading back (SPEC-APP N8).
  /// Throws [PairingRefusedException] when the badge refuses pairing.
  Future<void> sendSettings(BadgeSettings settings);

  /// True when a link comes up, false when it is lost without [disconnect] being called (SPEC-APP N8).
  Stream<bool> connectionChanges();

  /// Writes one COMMAND byte (P6). Throws [PairingRefusedException] when the
  /// badge refuses pairing.
  Future<void> sendCommand(int command);

  /// Writes a whole COMMAND value (SPEC-PLAYER N4). Prefer the named methods in [BadgePlayerCommands].
  Future<void> writeCommand(List<int> bytes);

  /// Reads PLAYER (N2). [PlayerState.unsupported] when the badge has no such characteristic; never pairs.
  Future<PlayerState> readPlayerState();

  /// PLAYER notifications (N17), starting with the current value. Only on a badge that has PLAYER.
  Stream<PlayerState> playerStateUpdates();

  /// Reads NOW_PLAYING (N5). Needs [PlayerState.hasNowPlaying].
  Future<NowPlaying> readNowPlaying();

  /// NOW_PLAYING notifications, starting with the current value. Needs [PlayerState.hasNowPlaying]. Emits a
  /// [PairingRefusedException] error when the badge refuses pairing.
  Stream<NowPlaying> nowPlayingUpdates();

  /// What the LEDs show, up to 10 per second (N13). Needs [PlayerState.hasLedFrames]. Listen only while a live
  /// meter is visible (N21). Silent during firmware updates. Emits a [PairingRefusedException] error when the badge
  /// refuses pairing.
  Stream<LedFrame> ledFrames();

  /// Reads AUDIO_LINK (SPEC-PAIR K8). Null when the badge, or this phone's cached view of it, has none.
  Future<AudioLinkState?> readAudioLink();

  /// AUDIO_LINK notifications, starting with the current value. Only when [readAudioLink] gave one.
  Stream<AudioLinkState> audioLinkUpdates();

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

/// The player commands (SPEC-PLAYER N4). They have no reply: watch STATUS and PLAYER for the effect.
extension BadgePlayerCommands on BadgeLink {
  Future<void> playPause() => writeCommand(const <int>[commandPlayPause]);
  Future<void> nextTrack() => writeCommand(const <int>[commandNextTrack]);
  Future<void> previousTrack() => writeCommand(const <int>[commandPreviousTrack]);
  Future<void> toggleMute() => writeCommand(const <int>[commandMuteToggle]);

  /// Sets the volume, 0..127. During a drag the badge keeps only the newest value it has not applied yet.
  Future<void> setVolume(int volume) => writeCommand(setVolumeCommand(volume));

  /// Starts (or restarts) the sleep timer, 1..240 minutes.
  Future<void> startSleepTimer(int minutes) => writeCommand(sleepStartCommand(minutes));
  Future<void> cancelSleepTimer() => writeCommand(const <int>[commandSleepCancel]);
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
  /// The app's own native side (phone_access.dart)
  static const MethodChannel _phone = MethodChannel('fony_bitman/phone');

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
  static final Uuid _playerUuid = Uuid.parse(playerCharacteristicUuid);
  static final Uuid _nowPlayingUuid = Uuid.parse(nowPlayingCharacteristicUuid);
  static final Uuid _ledFrameUuid = Uuid.parse(ledFrameCharacteristicUuid);
  static final Uuid _audioLinkUuid = Uuid.parse(audioLinkCharacteristicUuid);

  String? _deviceId;
  StreamSubscription<ConnectionStateUpdate>? _connectionSub;
  final StreamController<bool> _connectionChanges = StreamController<bool>.broadcast();

  @override
  Stream<bool> connectionChanges() => _connectionChanges.stream;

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
  Stream<PhoneBluetooth> phoneBluetooth() => _ble.statusStream.map((status) => switch (status) {
        BleStatus.unknown => PhoneBluetooth.unknown,
        BleStatus.ready => PhoneBluetooth.ready,
        BleStatus.poweredOff => PhoneBluetooth.off,
        BleStatus.unauthorized => PhoneBluetooth.notAllowed,
        BleStatus.unsupported => PhoneBluetooth.unsupported,
        BleStatus.locationServicesDisabled => PhoneBluetooth.locationOff,
      });

  @override
  Stream<List<FoundBadge>> scan() async* {
    final found = <String, FoundBadge>{};
    // A scan started before Bluetooth is ready (on iOS, while the permission
    // prompt is still up) never reports anything, so wait for ready first.
    await for (final status in _ble.statusStream) {
      if (status == BleStatus.ready) break;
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
  Future<void> connect(String id, {bool withSound = false}) async {
    final call = ++_calls;
    await _drop();
    if (defaultTargetPlatform == TargetPlatform.iOS && call == _calls) {
      try {
        await _phone.invokeMethod<void>('bridgeSound', <String, Object?>{'id': withSound ? id : null});
      } catch (_) {
        // the badge matters more than its sound
      }
    }
    if (call != _calls) throw const BadgeLinkException('Not wanted any more');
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
              _playerUuid,
              _nowPlayingUuid,
              _ledFrameUuid,
              _audioLinkUuid,
            ],
          },
          connectionTimeout: const Duration(seconds: 15),
        )
        .listen(
      (update) {
        if (update.connectionState == DeviceConnectionState.connected &&
            !completer.isCompleted) {
          completer.complete();
          _connectionChanges.add(true);
        } else if (update.connectionState ==
                DeviceConnectionState.disconnected &&
            !completer.isCompleted) {
          completer.completeError(
              const BadgeLinkException('Connection to the badge failed'));
        } else if (update.connectionState == DeviceConnectionState.disconnected) {
          _connectionChanges.add(false);
        }
      },
      onError: (Object error) {
        if (!completer.isCompleted) {
          completer.completeError(BadgeLinkException('Connection failed: $error'));
        } else {
          _connectionChanges.add(false);
        }
      },
    );
    _deviceId = id;
    try {
      await completer.future;
    } catch (_) {
      if (call == _calls) await _drop();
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

  /// The version this badge's SETTINGS had when last read; it ignores a write in one it does not know (SPEC-V3 V4).
  int _settingsVersion = protoVersion;

  Future<BadgeSettings> _readSettings() async {
    final bytes = await _ble.readCharacteristic(_settingsChar);
    final result = BadgeSettings.decode(bytes);
    final settings = result.settings;
    if (!result.isOk || settings == null) {
      throw BadgeLinkException('Bad SETTINGS value: ${result.status}');
    }
    _settingsVersion = bytes[0];
    return settings;
  }

  @override
  Future<BadgeSettings> writeSettings(BadgeSettings settings) => _guard(() async {
        await _ble.writeCharacteristicWithResponse(
          _settingsChar,
          value: settings.encode(_settingsVersion),
        );
        await Future<void>.delayed(rereadDelay);
        return _readSettings();
      });

  @override
  Future<void> sendSettings(BadgeSettings settings) => _guard(() async {
        await _ble.writeCharacteristicWithResponse(_settingsChar, value: settings.encode(_settingsVersion));
      });

  @override
  Future<void> sendCommand(int command) => writeCommand(<int>[command & 0xFF]);

  @override
  Future<void> writeCommand(List<int> bytes) => _guard(() async {
        await _ble.writeCharacteristicWithResponse(_commandChar, value: bytes);
      });

  @override
  Future<PlayerState> readPlayerState() async {
    // The service table decides, not the wording of a read error (N19)
    if (!await _has(_playerUuid)) return PlayerState.unsupported;
    final bytes = await _ble.readCharacteristic(_characteristic(_playerUuid, _id));
    final state = PlayerState.decode(bytes);
    if (state == null) throw BadgeLinkException('Bad PLAYER value, ${bytes.length} bytes');
    return state;
  }

  @override
  Stream<PlayerState> playerStateUpdates() => _ble
      .subscribeToCharacteristic(_characteristic(_playerUuid, _id))
      .map(PlayerState.decode)
      .where((s) => s != null)
      .cast<PlayerState>();

  Future<bool> _has(Uuid characteristic) async {
    final services = await _ble.getDiscoveredServices(_id);
    return services.any((service) =>
        service.id == _serviceUuid && service.characteristics.any((c) => c.id == characteristic));
  }

  @override
  Future<AudioLinkState?> readAudioLink() => _guard(() async {
        if (!await _has(_audioLinkUuid)) return null;
        final bytes = await _ble.readCharacteristic(_characteristic(_audioLinkUuid, _id));
        return AudioLinkState.decode(bytes);
      });

  @override
  Stream<AudioLinkState> audioLinkUpdates() => _ble
      .subscribeToCharacteristic(_characteristic(_audioLinkUuid, _id))
      .map(AudioLinkState.decode)
      .where((s) => s != null)
      .cast<AudioLinkState>();

  @override
  Future<NowPlaying> readNowPlaying() => _guard(() async {
        final bytes = await _ble.readCharacteristic(_characteristic(_nowPlayingUuid, _id));
        final now = NowPlaying.decode(bytes);
        if (now == null) throw BadgeLinkException('Bad NOW_PLAYING value, ${bytes.length} bytes');
        return now;
      });

  @override
  Stream<NowPlaying> nowPlayingUpdates() async* {
    final characteristic = _characteristic(_nowPlayingUuid, _id);
    await negotiateMtu();  // N20
    // A value cut short by a small MTU does not decode: read the whole one instead (N5)
    yield* _ble
        .subscribeToCharacteristic(characteristic)
        .handleError(_throwPairingRefused)
        .asyncMap((bytes) async => NowPlaying.decode(bytes) ?? await readNowPlaying());
  }

  @override
  Stream<LedFrame> ledFrames() async* {
    final characteristic = _characteristic(_ledFrameUuid, _id);
    await negotiateMtu();  // N20: below 28 the badge sends no frames
    yield* _ble
        .subscribeToCharacteristic(characteristic)
        .handleError(_throwPairingRefused)
        .map(LedFrame.decode)
        .where((f) => f != null)
        .cast<LedFrame>();
  }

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
  Future<void> disconnect() {
    _calls++;
    return _drop();
  }

  /// Goes up with every [connect] and [disconnect]; an older [connect] gives up (SPEC-APP SRA3).
  int _calls = 0;

  /// Forgets the link before waiting for its end, so that a newer one is never touched.
  Future<void> _drop() async {
    final link = _connectionSub;
    _connectionSub = null;
    _deviceId = null;
    await link?.cancel();
  }

  /// The stream counterpart of [_guard].
  static void _throwPairingRefused(Object error, StackTrace stack) {
    final text = error.toString();
    if (error is! PairingRefusedException && isPairingErrorText(text)) throw PairingRefusedException(text);
    Error.throwWithStackTrace(error, stack);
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
  /// value in [settingsVersion].
  Uint8List _blob;

  /// The SETTINGS version of the firmware: 2 plays a badge from before SPEC-V3, which has none of its fields.
  int get settingsVersion => _blob[0];
  set settingsVersion(int version) => _blob = storedSettings.encode(version);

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

  /// The id of every [connect].
  final List<String> connectIds = <String>[];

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
              protoVersionValue: statusVersion,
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

  /// The badge takes a write: it corrects the pad map and switches the lights on again (SPEC-PADS PM6, PM9).
  void _store(BadgeSettings settings) {
    settings.padMap = correctPadMap(settings.padMap, storedSettings.padMap);
    _blob = settings.encode(settingsVersion);
    _lightsOn();
    _wake();
  }

  void _lightsOn() {
    if (playerState.switchedOff) pushPlayerState(playerState.copyWith(switchedOff: false));
  }

  /// Someone uses a pad of the badge: the action of the stored map runs. Track changes and pairing are not simulated.
  void usePad(int pad, {bool hold = false}) {
    final settings = storedSettings, s = currentStatus, p = playerState;
    final action = PadAction.of(hold ? settings.padHold(pad) : settings.padTap(pad));
    final wasDark = p.switchedOff || p.lightsOff || p.sleepState == SleepState.fading || p.sleepState == SleepState.asleep;
    final wasTimed = p.sleepState != SleepState.off;
    _wake();
    final music = s.a2dpConnected && s.playing;
    int volume(int step) => (s.volume + step).clamp(0, maxVolume);
    int light(int step) =>
        (settings.brightness + step).clamp(SettingsLimits.brightness.min, SettingsLimits.brightness.max);
    int mode(int step) => (settings.mode + step) % modeCount;
    int idle(int step) => (settings.idleAnim + step) % (idleCycleAll + 1);
    final change = switch (action) {
      PadAction.nextMode => () => settings.mode = mode(1),
      PadAction.previousMode => () => settings.mode = mode(-1),
      PadAction.nextIdle => () => settings.idleAnim = idle(1),
      PadAction.previousIdle => () => settings.idleAnim = idle(-1),
      PadAction.nextLook => () => music ? settings.mode = mode(1) : settings.idleAnim = idle(1),
      PadAction.previousLook => () => music ? settings.mode = mode(-1) : settings.idleAnim = idle(-1),
      PadAction.brighter => () => settings.brightness = light(25),
      PadAction.darker => () => settings.brightness = light(-25),
      _ => null,
    };
    if (change != null) {
      final brightness = settings.brightness;
      change();
      final steps = action == PadAction.brighter || action == PadAction.darker;
      if (steps && settings.brightness == brightness) return; // PMA7
      _blob = settings.encode(settingsVersion);
      pushPlayerState(playerState.copyWith(padChanges: (playerState.padChanges + 1) & 0xFF));
      return;
    }
    switch (action) {
      case PadAction.playPause:
        if (s.a2dpConnected) _pushPlayback(playing: !s.playing);
      case PadAction.volumeUp:
        _pushPlayback(muted: false, volume: volume(settings.volStep));
      case PadAction.volumeDown:
        _pushPlayback(muted: false, volume: volume(-settings.volStep));
      case PadAction.mute:
        _toggleMute();
      case PadAction.lights:
        pushPlayerState(playerState.copyWith(switchedOff: !wasDark));
      case PadAction.sleepTimer:
        wasTimed ? _setSleep(SleepState.off, 0) : _setSleep(SleepState.running, 30);
      default:
    }
  }

  /// The settings currently stored in the fake badge.
  BadgeSettings get storedSettings => BadgeSettings.decode(_blob).settings!;

  /// Replaces the stored settings without recording a write (e.g. to set up a
  /// test).
  void setStoredSettings(BadgeSettings settings) {
    _blob = settings.encode(settingsVersion);
  }

  PhoneBluetooth _bluetooth = PhoneBluetooth.ready;
  final StreamController<PhoneBluetooth> _bluetoothController = StreamController<PhoneBluetooth>.broadcast();

  /// The phone's Bluetooth changes. Like a phone, anything but ready ends the link.
  set bluetooth(PhoneBluetooth now) {
    _bluetooth = now;
    if (now != PhoneBluetooth.ready && now != PhoneBluetooth.locationOff && connectedId != null) dropLink();
    _bluetoothController.add(now);
  }

  @override
  Stream<PhoneBluetooth> phoneBluetooth() => _startingWith(() => _bluetooth, _bluetoothController);

  /// Number of times [scan] was listened to.
  int scanCount = 0;

  @override
  Stream<List<FoundBadge>> scan() => Stream<List<FoundBadge>>.multi((out) {
        scanCount++;
        late final StreamSubscription<PhoneBluetooth> waiting;
        waiting = phoneBluetooth().listen((now) {
          if (now != PhoneBluetooth.ready || out.isClosed) return;
          out
            ..add(List<FoundBadge>.unmodifiable(badges))
            ..close();
        });
        out.onCancel = () => unawaited(waiting.cancel());
      });

  /// Whether each connection asked for the sound too.
  final List<bool> connectedWithSound = <bool>[];

  @override
  Future<void> connect(String id, {bool withSound = false}) async {
    connectCount++;
    connectIds.add(id);
    connectedWithSound.add(withSound);
    if (connectError case final error?) throw error;
    connectedId = id;
    _connectionController.add(true);
    _stalled = false;
    if (otaStatus.state == otaStateReceiving && _verifyingReads == 0) otaStatus = const OtaStatus(otaStateIdle, 0, 0); // it went with its link
    if (!refusePairing) _wake(sleepTimer: false);
    if (_stillDone) {
      _stillDone = false;
    } else if (_restartPending) {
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
    final encoded = settings.encode(settingsVersion);
    settingsWrites.add(encoded);
    final decoded = BadgeSettings.decode(encoded);
    final stored = decoded.settings;
    if (!decoded.isOk || stored == null) {
      throw BadgeLinkException('Bad SETTINGS value: ${decoded.status}');
    }
    _store(stored);
    if (simulatedWriteDelay) {
      await Future<void>.delayed(rereadDelay);
    }
    return storedSettings;
  }

  /// When set, [sendSettings] waits for it, to simulate a slow radio.
  Future<void> Function()? sendDelay;

  /// Thrown by the next [connect] calls while set.
  Object? connectError;

  final StreamController<bool> _connectionController = StreamController<bool>.broadcast();

  @override
  Stream<bool> connectionChanges() => _connectionController.stream;

  /// Loses the link, as when the badge is switched off or out of range.
  void dropLink() {
    connectedId = null;
    _connectionController.add(false);
  }

  @override
  Future<void> sendSettings(BadgeSettings settings) async {
    _throwIfRefusing();
    await sendDelay?.call();
    final encoded = settings.encode(settingsVersion);
    settingsWrites.add(encoded);
    _store(BadgeSettings.decode(encoded).settings!);
  }

  /// Like the badge: reset restores the defaults, forget drops the link (P6).
  @override
  Future<void> sendCommand(int command) => writeCommand(<int>[command & 0xFF]);

  @override
  Future<void> writeCommand(List<int> bytes) async {
    _throwIfRefusing();
    commandWrites.add(List<int>.unmodifiable(bytes));
    if (bytes.isEmpty) return;
    commands.add(bytes[0]);
    if (bytes.length == 1 && bytes[0] == commandResetSettings) {
      _blob = BadgeSettings.defaults().encode(settingsVersion);
      _lightsOn();
    }
    if (bytes.length == 1 && bytes[0] == commandForgetAllPhones) dropLink();
    if (playerState.capabilities != 0) _runPlayerCommand(bytes);
  }

  // --- Player simulation (SPEC-PLAYER) -------------------------------------------------------------------------

  /// Every COMMAND value written, whole, in order.
  final List<List<int>> commandWrites = <List<int>>[];

  /// What PLAYER reports. Set to [PlayerState.unsupported] to play an older badge, which ignores the new commands.
  PlayerState playerState = const PlayerState(capabilities: PlayerState.allCapabilities);

  /// What NOW_PLAYING reports.
  NowPlaying nowPlaying = NowPlaying.empty;

  /// What AUDIO_LINK reports to this phone; null plays a badge without that characteristic (SPEC-PAIR K9).
  AudioLinkState? audioLink;
  final StreamController<AudioLinkState> _audioLinkController = StreamController<AudioLinkState>.broadcast();

  /// Changes AUDIO_LINK and notifies.
  void pushAudioLink(AudioLinkState now) {
    audioLink = now;
    _audioLinkController.add(now);
  }

  @override
  Future<AudioLinkState?> readAudioLink() async {
    _throwIfRefusing();
    return audioLink;
  }

  @override
  Stream<AudioLinkState> audioLinkUpdates() =>
      _startingWith(() => audioLink ?? const AudioLinkState(), _audioLinkController);

  int _volumeBeforeMute = maxVolume ~/ 2;
  final StreamController<PlayerState> _playerController = StreamController<PlayerState>.broadcast();
  final StreamController<NowPlaying> _nowPlayingController = StreamController<NowPlaying>.broadcast();
  final StreamController<LedFrame> _framesController = StreamController<LedFrame>.broadcast();

  /// True while something listens to [ledFrames] (N21).
  bool get ledFramesSubscribed => _framesController.hasListener;

  /// Changes the player state and notifies (e.g. the sleep timer running down).
  void pushPlayerState(PlayerState state) {
    playerState = state;
    _playerController.add(state);
  }

  /// Changes the track and notifies.
  void pushNowPlaying(NowPlaying now) {
    nowPlaying = now;
    _nowPlayingController.add(now);
  }

  /// Sends one LED frame.
  void pushFrame(LedFrame frame) => _framesController.add(frame);

  /// The badge's side of the commands, with its length and range rules (N4, N10, N15).
  void _runPlayerCommand(List<int> bytes) {
    final op = bytes[0];
    final takesArgument = op == commandSetVolume || op == commandSleepStart;
    final known = op == commandResetSettings || op == commandForgetAllPhones ||
        (op >= commandPlayPause && op <= commandAudioPage);
    if (!known || bytes.length != (takesArgument ? 2 : 1)) return;
    if (op == commandSleepStart && bytes[1] == 0) return;
    final s = currentStatus;
    _wake();
    switch (op) {
      case commandPlayPause:
        if (s.a2dpConnected) _pushPlayback(playing: !s.playing);
      case commandMuteToggle:
        _toggleMute();
      case commandSetVolume:
        _pushPlayback(muted: false, volume: bytes[1].clamp(0, maxVolume));
      case commandSleepStart:
        _setSleep(SleepState.running, bytes[1].clamp(1, maxSleepMinutes));
      case commandSleepCancel:
        _setSleep(SleepState.off, 0);
    }
  }

  void _toggleMute() {
    final s = currentStatus;
    if (s.muted) {
      _pushPlayback(muted: false, volume: _volumeBeforeMute);
    } else {
      _volumeBeforeMute = s.volume;
      _pushPlayback(muted: true, volume: 0);
    }
  }

  /// Ends the idle dimming and, unless only a phone connected, a fading or asleep timer (N15, SPEC-V3 VA11).
  void _wake({bool sleepTimer = true}) {
    final p = playerState;
    final asleep = p.sleepState == SleepState.fading || p.sleepState == SleepState.asleep;
    if (sleepTimer && asleep) {
      _setSleep(SleepState.off, 0);
    } else if (p.lightsOff) {
      pushPlayerState(p.copyWith(lightsOff: false));
    }
  }

  void _setSleep(SleepState state, int minutes) => pushPlayerState(playerState.copyWith(
        sleepState: state,
        sleepSecondsLeft: minutes * 60,
        sleepMinutesSet: minutes,
        lightsOff: false,
      ));

  void _pushPlayback({bool? playing, bool? muted, int? volume}) {
    final s = currentStatus;
    pushStatus(BadgeStatus(
      protoVersionValue: s.protoVersionValue,
      mode: s.mode,
      a2dpConnected: s.a2dpConnected,
      playing: playing ?? s.playing,
      muted: muted ?? s.muted,
      volume: volume ?? s.volume,
      pairingSecondsLeft: s.pairingSecondsLeft,
      modes: s.modes,
      idleAnimations: s.idleAnimations,
      idleAnim: s.idleAnim,
    ));
  }

  @override
  Future<PlayerState> readPlayerState() async => playerState;

  @override
  Stream<PlayerState> playerStateUpdates() => _startingWith(() => playerState, _playerController);

  @override
  Future<NowPlaying> readNowPlaying() async {
    _throwIfRefusing();
    return nowPlaying;
  }

  @override
  Stream<NowPlaying> nowPlayingUpdates() => _startingWith(() {
        _throwIfRefusing();
        return nowPlaying;
      }, _nowPlayingController);

  @override
  Stream<LedFrame> ledFrames() => Stream<LedFrame>.multi((out) {
        try {
          _throwIfRefusing();
        } on PairingRefusedException catch (error) {
          out.addError(error);
          out.close();
          return;
        }
        _forward(_framesController, out);
      });

  /// A new subscriber gets the current value first (NA2). [current] may throw: the listener gets the error.
  static Stream<T> _startingWith<T>(T Function() current, StreamController<T> updates) => Stream<T>.multi((out) {
        try {
          out.add(current());
        } on PairingRefusedException catch (error) {
          out.addError(error);
          out.close();
          return;
        }
        _forward(updates, out);
      });

  static void _forward<T>(StreamController<T> from, MultiStreamController<T> to) {
    final subscription = from.stream.listen(to.add, onDone: to.close);
    to.onCancel = subscription.cancel;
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
  int? otaDropChunk; // once

  /// From this chunk on (of a transfer; once) none arrives until the link is a new one.
  int? otaStallChunk;
  bool _stalled = false;

  /// Loses the link once for each entry, when that many bytes of a transfer have arrived; the badge drops the image.
  final List<int> otaDropAt = <int>[];

  /// Loses the link once at END: 'before' the commit, 'after' the restart into the new image, or in between ('done').
  /// 'verifying': the badge still checks the image during the next three reads of INFO; 'late': it has not even begun; 'stuck': nor ever will.
  String? otaDropAtEnd;

  /// At END, once: this error ends the transfer, and the link drops before the app can read it.
  int? otaErrorAtEnd;
  bool _stillDone = false;
  int _verifyingReads = 0;

  /// The next connections find the transfer of the old link still running, for this many status reads (G4).
  int otaStaleReads = 0;

  void _loseTransfer() {
    _otaBuffer.clear();
    otaStatus = const OtaStatus(otaStateIdle, 0, 0);
    dropLink();
  }

  void _needLink() {
    if (connectedId == null) throw const BadgeLinkException('The badge is not connected');
  }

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
  Future<BadgeInfo> readInfo() async {
    final info = BadgeInfo(
        build: infoBuild, slot: 0, imageState: infoImageState, otaState: otaStatus.state, version: infoVersion);
    if (_verifyingReads > 0 && --_verifyingReads == 0) otaStatus = OtaStatus(otaStateDone, 0, _otaBuffer.length);
    return info;
  }

  @override
  Future<OtaStatus> readOtaStatus() async {
    if (otaHangReads) return Completer<OtaStatus>().future;
    _needLink();
    if (otaStaleReads > 0) {
      otaStaleReads--;
      return const OtaStatus(otaStateReceiving, 0, 100);
    }
    return otaStatus;
  }

  @override
  Stream<OtaStatus> otaStatusUpdates() => _otaController.stream;

  @override
  Future<void> otaControl(List<int> bytes) async {
    _needLink();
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
      if (otaErrorAtEnd case final error?) {
        otaErrorAtEnd = null;
        otaStatus = OtaStatus(otaStateError, error, _otaBuffer.length);
        return dropLink();
      }
      final drop = otaDropAtEnd;
      otaDropAtEnd = null;
      if (drop == 'before') return _loseTransfer();
      if (drop != null) {
        _restartPending = true;
        _stillDone = drop != 'after';
        _verifyingReads = switch (drop) { 'verifying' || 'late' => 3, 'stuck' => 1000, _ => 0 };
        otaStatus = OtaStatus(
            drop == 'late' || drop == 'stuck' ? otaStateReceiving : (_verifyingReads > 0 ? otaStateVerifying : otaStateDone),
            0,
            _otaBuffer.length);
        return dropLink();
      }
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
    if (index == otaDropChunk) {
      otaDropChunk = null;
      return;
    }
    if (index == otaStallChunk) {
      otaStallChunk = null;
      _stalled = true;
    }
    if (_stalled) return;
    final offset = bytes[0] | bytes[1] << 8 | bytes[2] << 16 | bytes[3] << 24;
    if (offset != _otaBuffer.length) {
      _setOta(otaStateError, 5, _otaBuffer.length);
      return;
    }
    _otaBuffer.addAll(bytes.sublist(4));
    final received = _otaBuffer.length;
    if (otaDropAt.isNotEmpty && received >= otaDropAt.first) {
      otaDropAt.removeAt(0);
      return _loseTransfer();
    }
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
    await _connectionController.close();
    await _bluetoothController.close();
    await _statusController.close();
    await _padsController.close();
    await _playerController.close();
    await _nowPlayingController.close();
    await _framesController.close();
  }

  void _throwIfRefusing() {
    if (refusePairing) {
      throw const PairingRefusedException('Pairing refused: not bonded');
    }
  }
}
