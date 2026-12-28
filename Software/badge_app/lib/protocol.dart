/// Pure-Dart implementation of the badge protocol (protocol P).
///
/// No Flutter imports: this file must stay usable from plain Dart tests.
library;

import 'dart:convert';
import 'dart:typed_data';

import 'android_no_title.dart';

// ---------------------------------------------------------------------------
// P1: UUIDs and advertised name
// ---------------------------------------------------------------------------

/// GATT service UUID advertised by the badge.
const String badgeServiceUuid = '3be38360-8c57-4f88-8836-1d8f82cade6e';

/// STATUS characteristic: read, notify, no encryption.
const String statusCharacteristicUuid = '3be38361-8c57-4f88-8836-1d8f82cade6e';

/// SETTINGS characteristic: read, write, encryption required.
const String settingsCharacteristicUuid = '3be38362-8c57-4f88-8836-1d8f82cade6e';

/// PADS characteristic: read, notify, encryption required.
const String padsCharacteristicUuid = '3be38363-8c57-4f88-8836-1d8f82cade6e';

/// COMMAND characteristic: write, encryption required.
const String commandCharacteristicUuid = '3be38364-8c57-4f88-8836-1d8f82cade6e';

/// Name the badge advertises.
const String badgeAdvertisedName = 'FONY BITMAN';

// ---------------------------------------------------------------------------
// P2: version and command bytes
// ---------------------------------------------------------------------------

/// Version byte of SETTINGS (SPEC-PADS PS1).
const int protoVersion = 4;
const int protoVersionV3 = 3;
const int protoVersionV2 = 2;
const int protoVersionV1 = 1;

/// Version byte of STATUS and INFO, which did not change with v3 (SPEC-V3 V7, VA10).
const int statusVersion = 2;

/// Command: reset settings to defaults (applied and saved).
const int commandResetSettings = 0x01;

/// Command: forget every bonded phone (the current link disconnects).
const int commandForgetAllPhones = 0x02;

/// Number of LED modes.
const int modeCount = 7;

/// Size of a SETTINGS value in bytes.
const int settingsLength = 48;
const int settingsLengthV3 = 36;
const int settingsLengthV2 = 20;
const int settingsLengthV1 = 16;

/// The palette's bytes in a SETTINGS value: how many stops are in use, then four times r, g, b (SPEC-V3 V1).
const int paletteOffset = 20;
const int maxPaletteStops = 4;
const int paletteEnd = paletteOffset + 1 + 3 * maxPaletteStops;

/// The colors of the stops when nothing was ever chosen; not in use until [BadgeSettings.paletteStops] says so.
const List<int> defaultPalette = <int>[0x3A1FFF, 0xC81FE0, 0xFF2E88, 0xFF9A2E];

/// Size of a STATUS value in bytes.
const int statusLength = 10;

/// Size of a PADS value in bytes.
const int padsLength = 13;

/// Number of pads, in pad order: Play, Rwd, Fwd, VDn, VUp, Mute.
const int padCount = 6;

/// The pad map's bytes in a SETTINGS value: for each pad its tap and its hold (SPEC-PADS PS1).
const int padMapOffset = 36;

/// What a touch pad can do (SPEC-PADS PM1). The index is the number on the wire: append only.
enum PadAction {
  none,
  playPause,
  nextTrack,
  previousTrack,
  volumeUp,
  volumeDown,
  mute,
  nextMode,
  previousMode,
  nextIdle,
  previousIdle,
  nextLook,
  previousLook,
  brighter,
  darker,
  lights,
  sleepTimer;

  /// As a tap it runs again and again while the pad is held, so that pad has no hold action (PM3, PM4).
  bool get repeats => this == volumeUp || this == volumeDown || this == brighter || this == darker;

  /// Null for a number from newer firmware, and for [padActionPair].
  static PadAction? of(int code) => code < values.length ? values[code] : null;
}

/// Opens the pairing window; always and only Play's hold (PM5).
const int padActionPair = 0xFF;

/// Tap and hold of each pad as the badge leaves the factory (PM2).
const List<int> defaultPadMap = <int>[0x01, padActionPair, 0x03, 0x0C, 0x02, 0x0B, 0x05, 0x00, 0x04, 0x00, 0x06, 0x00];

/// What the badge makes of a written map, given the one it has (PM6).
List<int> correctPadMap(List<int> map, List<int> base) {
  final out = List<int>.of(map);
  bool repeats(int code) => PadAction.of(code)?.repeats ?? false;
  for (var tap = 0; tap < out.length; tap += 2) {
    final hold = tap + 1;
    for (final i in <int>[tap, hold]) {
      if (PadAction.of(out[i]) == null) out[i] = base[i];
    }
    if (tap == 0) {
      if (repeats(out[tap])) out[tap] = base[tap];
      out[hold] = padActionPair;
    }
    if (repeats(out[tap])) out[hold] = 0;
  }
  return out;
}

/// Names of idle animations (P-IDLE).
const List<String> idleAnimationNames = [
  'Rainbow',
  'Theater chase',
  'Color wipe',
  'Scanner',
  'Twinkle',
  'Fire',
  'Breathe',
  'Comets',
];

/// Value for "Cycle all" idle animation.
const int idleCycleAll = 8;

// ---------------------------------------------------------------------------
// P4: limits table
// ---------------------------------------------------------------------------

/// Limits of one settings field, as used by the UI sliders.
class FieldLimits {
  /// Smallest valid value.
  final int min;

  /// Largest valid value.
  final int max;

  /// Value used by [BadgeSettings.defaults].
  final int defaultValue;

  /// Human readable label for the UI.
  final String label;

  const FieldLimits(this.min, this.max, this.defaultValue, this.label);
}

/// The limits table for every field of the SETTINGS value (P4).
class SettingsLimits {
  const SettingsLimits._();

  static const FieldLimits mode =
      FieldLimits(0, modeCount - 1, 0, 'Mode');
  static const FieldLimits brightness =
      FieldLimits(8, 255, 255, 'Brightness');
  static const FieldLimits fallPxPerS =
      FieldLimits(5, 100, 25, 'Fall speed');
  static const FieldLimits peakHold10ms =
      FieldLimits(0, 200, 60, 'Peak hold');
  static const FieldLimits cometPxPerS =
      FieldLimits(5, 60, 20, 'Comet speed');
  static const FieldLimits beatRatioX10 =
      FieldLimits(11, 40, 15, 'Beat sensitivity');
  static const FieldLimits classicColor100ms =
      FieldLimits(3, 100, 15, 'Classic colour period');
  static const FieldLimits volStep =
      FieldLimits(1, 32, 10, 'Volume step');
  static const FieldLimits touchThreshold =
      FieldLimits(5, 120, 20, 'Touch threshold');
  static const FieldLimits touchHysteresis =
      FieldLimits(1, 20, 3, 'Touch hysteresis');
  static const FieldLimits idleAnim =
      FieldLimits(0, 8, 8, 'Idle animation');
  static const FieldLimits idleSpeedX10 =
      FieldLimits(2, 40, 10, 'Idle speed');
  static const FieldLimits idleCycleMin =
      FieldLimits(1, 60, 2, 'Minutes per animation');
  static const FieldLimits idleBrightness =
      FieldLimits(8, 255, 255, 'Idle brightness');
  static const FieldLimits paletteStops =
      FieldLimits(0, maxPaletteStops, 0, 'Palette colors');
  static const FieldLimits beatFlash = FieldLimits(0, 1, 0, 'Beat flash');
  static const FieldLimits dimAfterMin =
      FieldLimits(0, 240, 0, 'Dim lights when idle');
  static const FieldLimits dimLevel = FieldLimits(0, 255, 32, 'Dim to');

  /// Every settings field, keyed by the P4 field name.
  static const Map<String, FieldLimits> all = <String, FieldLimits>{
    'mode': mode,
    'brightness': brightness,
    'fallPxPerS': fallPxPerS,
    'peakHold10ms': peakHold10ms,
    'cometPxPerS': cometPxPerS,
    'beatRatioX10': beatRatioX10,
    'classicColor100ms': classicColor100ms,
    'volStep': volStep,
    'touchThreshold': touchThreshold,
    'touchHysteresis': touchHysteresis,
    'idleAnim': idleAnim,
    'idleSpeedX10': idleSpeedX10,
    'idleCycleMin': idleCycleMin,
    'idleBrightness': idleBrightness,
    'paletteStops': paletteStops,
    'beatFlash': beatFlash,
    'dimAfterMin': dimAfterMin,
    'dimLevel': dimLevel,
  };
}

// ---------------------------------------------------------------------------
// P4: BadgeSettings
// ---------------------------------------------------------------------------

/// Result of decoding a SETTINGS value.
enum DecodeStatus {
  /// The bytes were valid.
  ok,

  /// The byte count was not 16, 20, 36 or 48.
  badLength,

  /// Byte 0 was not the version that has this length.
  badVersion,
}

/// Outcome of [BadgeSettings.decode]: a status plus, when ok, the settings.
class DecodeResult {
  final DecodeStatus status;

  /// Decoded settings, non-null only when [status] is [DecodeStatus.ok].
  final BadgeSettings? settings;

  const DecodeResult._(this.status, this.settings);

  const DecodeResult.ok(BadgeSettings value) : this._(DecodeStatus.ok, value);
  const DecodeResult.badLength() : this._(DecodeStatus.badLength, null);
  const DecodeResult.badVersion() : this._(DecodeStatus.badVersion, null);

  bool get isOk => status == DecodeStatus.ok;
}

/// The SETTINGS value of the badge (P4, SPEC-IDLE Q1, SPEC-V3 V1, SPEC-PADS PS1).
class BadgeSettings {
  int mode;
  int brightness;
  int fallPxPerS;
  int peakHold10ms;
  int cometPxPerS;
  int beatRatioX10;
  int classicColor100ms;
  int volStep;

  /// Six thresholds, in pad order: Play, Rwd, Fwd, VDn, VUp, Mute.
  List<int> touchThreshold;
  int touchHysteresis;
  int idleAnim;
  int idleSpeedX10;
  int idleCycleMin;
  int idleBrightness;

  /// Stops of [palette] in use; 0 = every mode keeps its built-in colors.
  int paletteStops;

  /// Four 0xRRGGBB stops, also the ones not in use.
  List<int> palette;
  bool beatFlash;

  /// Minutes until the idle lights dim; 0 = never.
  int dimAfterMin;

  /// How bright they stay, of 255.
  int dimLevel;

  /// For each pad its tap and its hold, as on the wire: numbers this app does not know stay as they are (PA32).
  List<int> padMap;

  int padTap(int pad) => padMap[2 * pad];
  int padHold(int pad) => padMap[2 * pad + 1];

  /// Chooses a pad's action. A tap that repeats takes the hold away (PM4).
  void setPad(int pad, {PadAction? tap, PadAction? hold}) {
    final map = List<int>.of(padMap);
    if (tap != null) map[2 * pad] = tap.index;
    if (hold != null) map[2 * pad + 1] = hold.index;
    if (tap != null && tap.repeats) map[2 * pad + 1] = PadAction.none.index;
    padMap = map;
  }

  /// The stops in use. Setting them leaves the others alone (SPEC-V3 VA4).
  List<int> get activePalette => palette.sublist(0, paletteStops.clamp(0, maxPaletteStops));
  set activePalette(List<int> stops) {
    paletteStops = stops.length;
    palette = <int>[...stops, ...palette.skip(stops.length)];
  }

  BadgeSettings({
    this.mode = 0,
    this.brightness = 255,
    this.fallPxPerS = 25,
    this.peakHold10ms = 60,
    this.cometPxPerS = 20,
    this.beatRatioX10 = 15,
    this.classicColor100ms = 15,
    this.volStep = 10,
    List<int>? touchThreshold,
    this.touchHysteresis = 3,
    this.idleAnim = 8,
    this.idleSpeedX10 = 10,
    this.idleCycleMin = 2,
    this.idleBrightness = 255,
    this.paletteStops = 0,
    this.palette = defaultPalette,
    this.beatFlash = false,
    this.dimAfterMin = 0,
    this.dimLevel = 32,
    this.padMap = defaultPadMap,
  }) : touchThreshold =
            touchThreshold ?? List<int>.filled(padCount, 20, growable: false);

  /// The default settings (SPEC-PADS PV1).
  static BadgeSettings defaults() => BadgeSettings();

  /// A copy of this settings object.
  BadgeSettings copy() => BadgeSettings(
        mode: mode,
        brightness: brightness,
        fallPxPerS: fallPxPerS,
        peakHold10ms: peakHold10ms,
        cometPxPerS: cometPxPerS,
        beatRatioX10: beatRatioX10,
        classicColor100ms: classicColor100ms,
        volStep: volStep,
        touchThreshold: List<int>.from(touchThreshold, growable: false),
        touchHysteresis: touchHysteresis,
        idleAnim: idleAnim,
        idleSpeedX10: idleSpeedX10,
        idleCycleMin: idleCycleMin,
        idleBrightness: idleBrightness,
        paletteStops: paletteStops,
        palette: palette,
        beatFlash: beatFlash,
        dimAfterMin: dimAfterMin,
        dimLevel: dimLevel,
        padMap: padMap,
      );

  /// The length of a SETTINGS value by version (SPEC-V3 V2).
  static const Map<int, int> lengths = <int, int>{
    protoVersionV1: settingsLengthV1,
    protoVersionV2: settingsLengthV2,
    protoVersionV3: settingsLengthV3,
    protoVersion: settingsLength,
  };

  /// The wire value. A badge takes only versions it knows, so write the one it was read in (SPEC-V3 V4).
  /// Every field is clamped to its limits first; mode out of range -> 0.
  Uint8List encode([int version = protoVersion]) =>
      Uint8List.sublistView(_encodeAll(), 0, lengths[version])..[0] = version;

  Uint8List _encodeAll() {
    final out = Uint8List(settingsLength);
    out[0] = protoVersion;
    out[1] = _clampMode(mode);
    out[2] = _clamp(brightness, SettingsLimits.brightness);
    out[3] = _clamp(fallPxPerS, SettingsLimits.fallPxPerS);
    out[4] = _clamp(peakHold10ms, SettingsLimits.peakHold10ms);
    out[5] = _clamp(cometPxPerS, SettingsLimits.cometPxPerS);
    out[6] = _clamp(beatRatioX10, SettingsLimits.beatRatioX10);
    out[7] = _clamp(classicColor100ms, SettingsLimits.classicColor100ms);
    out[8] = _clamp(volStep, SettingsLimits.volStep);
    for (var i = 0; i < padCount; i++) {
      final value = i < touchThreshold.length
          ? touchThreshold[i]
          : SettingsLimits.touchThreshold.defaultValue;
      out[9 + i] = _clamp(value, SettingsLimits.touchThreshold);
    }
    out[15] = _clamp(touchHysteresis, SettingsLimits.touchHysteresis);
    out[16] = _clampIdleAnim(idleAnim);
    out[17] = _clamp(idleSpeedX10, SettingsLimits.idleSpeedX10);
    out[18] = _clamp(idleCycleMin, SettingsLimits.idleCycleMin);
    out[19] = _clamp(idleBrightness, SettingsLimits.idleBrightness);
    out[paletteOffset] = _clamp(paletteStops, SettingsLimits.paletteStops);
    for (var i = 0; i < maxPaletteStops; i++) {
      final at = paletteOffset + 1 + 3 * i;
      out[at] = palette[i] >> 16; // Uint8List keeps the low 8 bits
      out[at + 1] = palette[i] >> 8;
      out[at + 2] = palette[i];
    }
    out[33] = beatFlash ? 1 : 0;
    out[34] = _clamp(dimAfterMin, SettingsLimits.dimAfterMin);
    out[35] = _clamp(dimLevel, SettingsLimits.dimLevel);
    out.setAll(padMapOffset, padMap);
    return out;
  }

  /// Decodes a v1, v2, v3 or v4 value (SPEC-V3 V2): another length -> badLength, a version that does not have this
  /// length -> badVersion, otherwise every field is clamped to its limits, except mode which becomes 0 when out of
  /// range. Fields the value does not carry get their defaults.
  static DecodeResult decode(List<int> bytes) {
    if (!lengths.containsValue(bytes.length)) return const DecodeResult.badLength();
    if (lengths[bytes[0]] != bytes.length) return const DecodeResult.badVersion();
    final v2 = bytes.length >= settingsLengthV2, v3 = bytes.length >= settingsLengthV3;
    final thresholds = <int>[
      for (var i = 0; i < padCount; i++)
        _clamp(bytes[9 + i] & 0xFF, SettingsLimits.touchThreshold),
    ];
    final settings = BadgeSettings(
      mode: _clampMode(bytes[1] & 0xFF),
      brightness: _clamp(bytes[2] & 0xFF, SettingsLimits.brightness),
      fallPxPerS: _clamp(bytes[3] & 0xFF, SettingsLimits.fallPxPerS),
      peakHold10ms: _clamp(bytes[4] & 0xFF, SettingsLimits.peakHold10ms),
      cometPxPerS: _clamp(bytes[5] & 0xFF, SettingsLimits.cometPxPerS),
      beatRatioX10: _clamp(bytes[6] & 0xFF, SettingsLimits.beatRatioX10),
      classicColor100ms:
          _clamp(bytes[7] & 0xFF, SettingsLimits.classicColor100ms),
      volStep: _clamp(bytes[8] & 0xFF, SettingsLimits.volStep),
      touchThreshold: thresholds,
      touchHysteresis: _clamp(bytes[15] & 0xFF, SettingsLimits.touchHysteresis),
      idleAnim: v2
          ? _clampIdleAnim(bytes[16] & 0xFF)
          : SettingsLimits.idleAnim.defaultValue,
      idleSpeedX10: v2
          ? _clamp(bytes[17] & 0xFF, SettingsLimits.idleSpeedX10)
          : SettingsLimits.idleSpeedX10.defaultValue,
      idleCycleMin: v2
          ? _clamp(bytes[18] & 0xFF, SettingsLimits.idleCycleMin)
          : SettingsLimits.idleCycleMin.defaultValue,
      idleBrightness: v2
          ? _clamp(bytes[19] & 0xFF, SettingsLimits.idleBrightness)
          : SettingsLimits.idleBrightness.defaultValue,
    );
    if (v3) {
      settings
        ..paletteStops = _clamp(bytes[paletteOffset], SettingsLimits.paletteStops)
        ..palette = List<int>.unmodifiable(<int>[
          for (var i = paletteOffset + 1; i < paletteEnd; i += 3) bytes[i] << 16 | bytes[i + 1] << 8 | bytes[i + 2],
        ])
        ..beatFlash = bytes[33] != 0
        ..dimAfterMin = _clamp(bytes[34], SettingsLimits.dimAfterMin)
        ..dimLevel = _clamp(bytes[35], SettingsLimits.dimLevel);
    }
    if (bytes.length >= settingsLength) settings.padMap = List<int>.unmodifiable(bytes.sublist(padMapOffset));
    return DecodeResult.ok(settings);
  }

  static int _clamp(int value, FieldLimits limits) {
    if (value < limits.min) return limits.min;
    if (value > limits.max) return limits.max;
    return value;
  }

  static int _clampMode(int value) {
    if (value < 0 || value > SettingsLimits.mode.max) return 0;
    return value;
  }

  static int _clampIdleAnim(int value) {
    if (value < 0) return 0;
    if (value > SettingsLimits.idleAnim.max) return SettingsLimits.idleAnim.max;
    return value;
  }
}

// ---------------------------------------------------------------------------
// P3: BadgeStatus
// ---------------------------------------------------------------------------

/// The 10-byte STATUS value of the badge (P3).
class BadgeStatus {
  final int protoVersionValue;
  final int mode;
  final bool a2dpConnected;
  final bool playing;
  final bool muted;
  final int volume;

  /// Pairing window seconds left, 0..60 (0 = closed).
  final int pairingSecondsLeft;

  /// Number of LED modes the firmware supports.
  final int modes;

  /// Number of idle animations the firmware supports (P-IDLE).
  final int idleAnimations;

  /// Current idle animation (P-IDLE).
  final int idleAnim;

  const BadgeStatus({
    required this.protoVersionValue,
    required this.mode,
    required this.a2dpConnected,
    required this.playing,
    required this.muted,
    required this.volume,
    required this.pairingSecondsLeft,
    required this.modes,
    required this.idleAnimations,
    required this.idleAnim,
  });

  /// Decodes 10 bytes, or returns null for any other length.
  static BadgeStatus? decode(List<int> bytes) {
    if (bytes.length != statusLength) return null;
    return BadgeStatus(
      protoVersionValue: bytes[0] & 0xFF,
      mode: bytes[1] & 0xFF,
      a2dpConnected: (bytes[2] & 0xFF) != 0,
      playing: (bytes[3] & 0xFF) != 0,
      muted: (bytes[4] & 0xFF) != 0,
      volume: bytes[5] & 0xFF,
      pairingSecondsLeft: bytes[6] & 0xFF,
      modes: bytes[7] & 0xFF,
      idleAnimations: bytes[8] & 0xFF,
      idleAnim: bytes[9] & 0xFF,
    );
  }

  @override
  String toString() => 'BadgeStatus(mode: $mode, a2dp: $a2dpConnected, '
      'playing: $playing, muted: $muted, volume: $volume, '
      'pairing: $pairingSecondsLeft, modes: $modes, '
      'idleAnimations: $idleAnimations, idleAnim: $idleAnim)';
}

// ---------------------------------------------------------------------------
// P5: PadReadings
// ---------------------------------------------------------------------------

/// The 13-byte PADS value of the badge (P5): six uint16 raw touch readings in
/// pad order, then a uint8 mask where bit i set = pad i counts as pressed.
class PadReadings {
  /// Raw touch readings, pad order: Play, Rwd, Fwd, VDn, VUp, Mute.
  final List<int> raw;

  /// Per-pad pressed flags decoded from the mask.
  final List<bool> pressed;

  /// The raw 8-bit mask.
  final int mask;

  const PadReadings({
    required this.raw,
    required this.pressed,
    required this.mask,
  });

  /// Decodes 13 bytes, or returns null for any other length.
  static PadReadings? decode(List<int> bytes) {
    if (bytes.length != padsLength) return null;
    final raw = <int>[
      for (var i = 0; i < padCount; i++)
        (bytes[2 * i] & 0xFF) | ((bytes[2 * i + 1] & 0xFF) << 8),
    ];
    final mask = bytes[12] & 0xFF;
    final pressed = <bool>[
      for (var i = 0; i < padCount; i++) (mask & (1 << i)) != 0,
    ];
    return PadReadings(raw: raw, pressed: pressed, mask: mask);
  }

  @override
  String toString() => 'PadReadings(raw: $raw, pressed: $pressed, mask: $mask)';
}

// ---------------------------------------------------------------------------
// SPEC-OTA: firmware updates over BLE
// ---------------------------------------------------------------------------

/// INFO characteristic (T1): firmware build and version, image and update state. No encryption needed.
const String infoCharacteristicUuid = '3be38365-8c57-4f88-8836-1d8f82cade6e';

/// OTA_CONTROL characteristic (T2, T4): commands in, status out (read and notify).
const String otaControlCharacteristicUuid = '3be38366-8c57-4f88-8836-1d8f82cade6e';

/// OTA_DATA characteristic (T3): offset + chunk, write without response (G2).
const String otaDataCharacteristicUuid = '3be38367-8c57-4f88-8836-1d8f82cade6e';

/// The app slot size (F1): images must not be larger.
const int otaSlotSize = 0x1E0000;

/// Largest DATA payload (T3/G9).
const int otaMaxPayload = 508;

/// At most this many chunks may be sent ahead of the badge's acknowledgement (G2).
const int otaWindowChunks = 8;

/// Errors that say chunks got lost or late on the way (G18): out of order, no data for a minute, queue full.
bool otaTransferError(int error) => error == 5 || error == 12 || error == 14;

const int otaCommandBegin = 0x10;
const int otaCommandEnd = 0x11;
const int otaCommandAbort = 0x12;
const int otaCommandConfirm = 0x13;

/// OTA states (T4/G3).
const int otaStateIdle = 0;
const int otaStateReceiving = 1;
const int otaStateVerifying = 2;
const int otaStateDone = 3;
const int otaStateError = 4;
const int otaStatePreparing = 5;

/// A transfer is under way (G4).
bool otaRunning(int state) =>
    state == otaStatePreparing || state == otaStateReceiving || state == otaStateVerifying;

/// Error code 2: music must be stopped before an update (G6).
const int otaErrorBusy = 1;
const int otaErrorPlaying = 2;

/// What each OTA error code means, for the UI (T4/G3).
const List<String> otaErrorMessages = <String>[
  'no error',
  'another phone is updating the badge',
  'stop the music on the badge first',
  'the firmware file has the wrong size',
  'the badge did not understand a command',
  'a chunk arrived out of order',
  'writing to the badge\'s flash failed',
  'the firmware did not arrive intact (checksum mismatch)',
  'the badge rejected the firmware image',
  'the Bluetooth link is not encrypted',
  'the badge\'s current firmware is not confirmed yet; wait a minute and retry',
  'the update was in the wrong state',
  'the update timed out',
  'this phone is not paired with the badge',
  'data was sent too fast',
];

String otaErrorMessage(int code) =>
    code >= 0 && code < otaErrorMessages.length ? otaErrorMessages[code] : 'error $code';

/// INFO (T1), 40 bytes.
class BadgeInfo {
  final int build;
  final int slot;

  /// 0 valid, 1 pending confirmation, 2 unknown (G12).
  final int imageState;
  final int otaState;
  final String version;

  const BadgeInfo({
    required this.build,
    required this.slot,
    required this.imageState,
    required this.otaState,
    required this.version,
  });

  /// Decodes 40 bytes, or returns null for any other length.
  static BadgeInfo? decode(List<int> bytes) {
    if (bytes.length != 40) return null;
    final name = <int>[];
    for (var i = 8; i < 40 && bytes[i] != 0; i++) {
      name.add(bytes[i] & 0xFF);
    }
    return BadgeInfo(
      build: (bytes[1] & 0xFF) | (bytes[2] & 0xFF) << 8 | (bytes[3] & 0xFF) << 16 | (bytes[4] & 0xFF) << 24,
      slot: bytes[5] & 0xFF,
      imageState: bytes[6] & 0xFF,
      otaState: bytes[7] & 0xFF,
      version: String.fromCharCodes(name),
    );
  }
}

/// OTA status (T4), 6 bytes: state, error, bytes received.
class OtaStatus {
  final int state;
  final int error;
  final int received;

  const OtaStatus(this.state, this.error, this.received);

  static OtaStatus? decode(List<int> bytes) {
    if (bytes.length != 6) return null;
    return OtaStatus(
      bytes[0] & 0xFF,
      bytes[1] & 0xFF,
      (bytes[2] & 0xFF) | (bytes[3] & 0xFF) << 8 | (bytes[4] & 0xFF) << 16 | (bytes[5] & 0xFF) << 24,
    );
  }

  @override
  String toString() => 'OtaStatus(state: $state, error: $error, received: $received)';
}

void _putU32(Uint8List out, int at, int v) {
  out[at] = v & 0xFF;
  out[at + 1] = (v >> 8) & 0xFF;
  out[at + 2] = (v >> 16) & 0xFF;
  out[at + 3] = (v >> 24) & 0xFF;
}

/// BEGIN (T2): 0x10, size, SHA-256, build.
Uint8List otaBeginPacket(int size, List<int> sha256, int build) {
  final out = Uint8List(41);
  out[0] = otaCommandBegin;
  _putU32(out, 1, size);
  out.setRange(5, 37, sha256);
  _putU32(out, 37, build);
  return out;
}

/// DATA (T3): offset, payload.
Uint8List otaDataPacket(int offset, List<int> payload) {
  final out = Uint8List(4 + payload.length);
  _putU32(out, 0, offset);
  out.setRange(4, out.length, payload);
  return out;
}

/// The bundled firmware's manifest (V1): `{build, version, size, sha256}`.
class FirmwareManifest {
  final int build;
  final String version;
  final int size;
  final String sha256;

  const FirmwareManifest({required this.build, required this.version, required this.size, required this.sha256});

  factory FirmwareManifest.fromJson(Map<String, dynamic> j) => FirmwareManifest(
        build: j['build'] as int,
        version: j['version'] as String,
        size: j['size'] as int,
        sha256: j['sha256'] as String,
      );

  List<int> get sha256Bytes => <int>[
        for (var i = 0; i < 64; i += 2) int.parse(sha256.substring(i, i + 2), radix: 16),
      ];
}

// ---------------------------------------------------------------------------
// SPEC-PLAYER: transport, now playing, live LED frames, sleep timer
// ---------------------------------------------------------------------------

/// PLAYER characteristic (N2): capabilities and the sleep timer. No encryption needed.
const String playerCharacteristicUuid = '3be38368-8c57-4f88-8836-1d8f82cade6e';

/// NOW_PLAYING characteristic (N5): track text, read and notify, encryption required.
const String nowPlayingCharacteristicUuid = '3be38369-8c57-4f88-8836-1d8f82cade6e';

/// LED_FRAME characteristic (N7): what the LEDs show, notify only, encryption required.
const String ledFrameCharacteristicUuid = '3be3836a-8c57-4f88-8836-1d8f82cade6e';

const int commandPlayPause = 0x20;
const int commandNextTrack = 0x21;
const int commandPreviousTrack = 0x22;
const int commandMuteToggle = 0x23;
const int commandSetVolume = 0x24;
const int commandSleepStart = 0x25;
const int commandSleepCancel = 0x26;

/// The badge calls the phone that writes this, to connect the sound (SPEC-PAIR K10).
const int commandAudioPage = 0x27;

const int maxVolume = 127;
const int maxSleepMinutes = 240;

/// The set-volume COMMAND (N4); [volume] is clamped to 0..127.
Uint8List setVolumeCommand(int volume) =>
    Uint8List.fromList(<int>[commandSetVolume, volume.clamp(0, maxVolume)]);

/// The start-sleep-timer COMMAND (N4); [minutes] is clamped to 1..240.
Uint8List sleepStartCommand(int minutes) =>
    Uint8List.fromList(<int>[commandSleepStart, minutes.clamp(1, maxSleepMinutes)]);

/// Sleep timer states (N14).
enum SleepState { off, running, fading, asleep }

/// The PLAYER value (N2): what this badge supports, and its sleep timer.
class PlayerState {
  /// Capability bits (N3). Use the getters.
  final int capabilities;
  final SleepState sleepState;

  /// Seconds until the badge goes to sleep; 0 unless running. Notified about once a minute: count down locally.
  final int sleepSecondsLeft;

  /// The minutes the timer was set to; 0 when off.
  final int sleepMinutesSet;

  /// "Dim lights when idle" has faded the idle lights to off (SPEC-V3 VA12). Older firmware does not say.
  final bool lightsOff;

  /// A pad has switched the lights off (SPEC-PADS PS5).
  final bool switchedOff;

  /// How often a pad changed a setting since the badge started, modulo 256 (PS5).
  final int padChanges;

  const PlayerState({
    required this.capabilities,
    this.sleepState = SleepState.off,
    this.sleepSecondsLeft = 0,
    this.sleepMinutesSet = 0,
    this.lightsOff = false,
    this.switchedOff = false,
    this.padChanges = 0,
  });

  PlayerState copyWith({
    SleepState? sleepState,
    int? sleepSecondsLeft,
    int? sleepMinutesSet,
    bool? lightsOff,
    bool? switchedOff,
    int? padChanges,
  }) =>
      PlayerState(
        capabilities: capabilities,
        sleepState: sleepState ?? this.sleepState,
        sleepSecondsLeft: sleepSecondsLeft ?? this.sleepSecondsLeft,
        sleepMinutesSet: sleepMinutesSet ?? this.sleepMinutesSet,
        lightsOff: lightsOff ?? this.lightsOff,
        switchedOff: switchedOff ?? this.switchedOff,
        padChanges: padChanges ?? this.padChanges,
      );

  /// A badge without the PLAYER characteristic: none of these features (N3).
  static const PlayerState unsupported = PlayerState(capabilities: 0);

  /// Every capability this app knows.
  static const int allCapabilities = 0x7FF;

  bool get hasTransport => capabilities & 0x01 != 0;
  bool get hasVolume => capabilities & 0x02 != 0;
  bool get hasNowPlaying => capabilities & 0x04 != 0;
  bool get hasLedFrames => capabilities & 0x08 != 0;
  bool get hasSleepTimer => capabilities & 0x10 != 0;

  // SPEC-V3 V8
  bool get hasPalette => capabilities & 0x20 != 0;
  bool get hasBeatFlash => capabilities & 0x40 != 0;
  bool get hasIdleDim => capabilities & 0x80 != 0;

  // SPEC-PAIR K9
  bool get hasAudioLink => capabilities & 0x100 != 0;
  bool get hasAudioPage => capabilities & 0x200 != 0;

  // SPEC-PADS PS4
  bool get hasPadMap => capabilities & 0x400 != 0;

  Uint8List encode() {
    final out = Uint8List(11);
    out[0] = 1;
    _putU32(out, 1, capabilities);
    out[5] = sleepState.index;
    out[6] = sleepSecondsLeft & 0xFF;
    out[7] = (sleepSecondsLeft >> 8) & 0xFF;
    out[8] = sleepMinutesSet;
    out[9] = (lightsOff ? 1 : 0) | (switchedOff ? 2 : 0);
    out[10] = padChanges;
    return out;
  }

  /// Null when shorter than 9 bytes or version 0. Later layouts only append, so extra bytes are ignored.
  static PlayerState? decode(List<int> bytes) {
    if (bytes.length < 9 || bytes[0] == 0) return null;
    return PlayerState(
      capabilities: _getU32(bytes, 1),
      sleepState: bytes[5] < SleepState.values.length ? SleepState.values[bytes[5]] : SleepState.off,
      sleepSecondsLeft: bytes[6] | bytes[7] << 8,
      sleepMinutesSet: bytes[8],
      lightsOff: bytes.length > 9 && bytes[9] & 1 != 0,
      switchedOff: bytes.length > 9 && bytes[9] & 2 != 0,
      padChanges: bytes.length > 10 ? bytes[10] : 0,
    );
  }

  @override
  String toString() => 'PlayerState(capabilities: $capabilities, sleep: ${sleepState.name}, '
      'left: $sleepSecondsLeft s, set: $sleepMinutesSet min)';
}

/// AUDIO_LINK characteristic (SPEC-PAIR K8): the sound connection as seen from this phone. Encryption required.
const String audioLinkCharacteristicUuid = '3be3836b-8c57-4f88-8836-1d8f82cade6e';

/// Whether the badge holds a key for this phone's sound connection.
enum AudioKey { unknown, none, stored }

enum AudioConnection { none, connecting, thisPhone, other }

/// The badge calling this phone.
enum AudioPage { none, calling, connected, failed }

/// Why a call failed or was refused.
enum AudioPageResult { none, noAddress, audioBusy, tooSoon, updating, noAnswer, noKey }

/// The AUDIO_LINK value (SPEC-PAIR K8).
class AudioLinkState {
  const AudioLinkState({
    this.key = AudioKey.unknown,
    this.audio = AudioConnection.none,
    this.page = AudioPage.none,
    this.result = AudioPageResult.none,
    this.waitSeconds = 0,
    this.reconnecting = false,
  });

  final AudioKey key;
  final AudioConnection audio;
  final AudioPage page;
  final AudioPageResult result;

  /// Until the badge may call again. Changes of this alone are not notified.
  final int waitSeconds;

  /// After a start the badge calls this phone by itself, or will again in a moment (K25). Older firmware never says so.
  final bool reconnecting;

  Uint8List encode() => Uint8List.fromList(
      <int>[1, key.index, audio.index, page.index, result.index, waitSeconds, reconnecting ? 1 : 0]);

  /// Null when shorter than 6 bytes or version 0. Unknown values count as the first one, extra bytes are ignored.
  static AudioLinkState? decode(List<int> bytes) {
    if (bytes.length < 6 || bytes[0] == 0) return null;
    T at<T>(List<T> values, int i) => i < values.length ? values[i] : values.first;
    return AudioLinkState(
      key: at(AudioKey.values, bytes[1]),
      audio: at(AudioConnection.values, bytes[2]),
      page: at(AudioPage.values, bytes[3]),
      result: at(AudioPageResult.values, bytes[4]),
      waitSeconds: bytes[5],
      reconnecting: bytes.length > 6 && bytes[6] == 1,
    );
  }
}

/// The NOW_PLAYING value (N5). Empty texts and no duration mean the source has told the badge nothing.
class NowPlaying {
  final String title;
  final String artist;
  final String album;

  /// Null when unknown.
  final Duration? duration;

  const NowPlaying({this.title = '', this.artist = '', this.album = '', this.duration});

  static const NowPlaying empty = NowPlaying();

  bool get isEmpty => title.isEmpty && artist.isEmpty && album.isEmpty && duration == null;

  /// Without the text that Android sends in place of a missing title (NA19). With an artist or album it is kept.
  NowPlaying get withoutPlaceholder => artist.isEmpty && album.isEmpty && androidNoTitle.contains(title)
      ? NowPlaying(duration: duration)
      : this;

  /// The wire value. The badge cuts the texts to its limits; this does not.
  Uint8List encode() {
    final texts = <List<int>>[utf8.encode(title), utf8.encode(artist), utf8.encode(album)];
    final head = Uint8List(8);
    head[0] = 1;
    _putU32(head, 1, duration?.inMilliseconds ?? 0);
    for (var i = 0; i < 3; i++) {
      head[5 + i] = texts[i].length;
    }
    return Uint8List.fromList(<int>[...head, for (final t in texts) ...t]);
  }

  /// Null when the value is malformed or was cut short by a small MTU (then read the characteristic).
  static NowPlaying? decode(List<int> bytes) {
    if (bytes.length < 8 || bytes[0] == 0) return null;
    final titleEnd = 8 + bytes[5];
    final artistEnd = titleEnd + bytes[6];
    final albumEnd = artistEnd + bytes[7];
    if (bytes.length < albumEnd) return null;
    String text(int from, int to) => utf8.decode(bytes.sublist(from, to), allowMalformed: true);
    final ms = _getU32(bytes, 1);
    return NowPlaying(
      title: text(8, titleEnd),
      artist: text(titleEnd, artistEnd),
      album: text(artistEnd, albumEnd),
      duration: ms == 0 ? null : Duration(milliseconds: ms),
    );
  }

  @override
  String toString() => 'NowPlaying($title, $artist, $album, $duration)';
}

/// The LED_FRAME value (N7): the pixels as sent to the LEDs, pixel 0 (the bottom of the meter) first.
class LedFrame {
  /// 0xRRGGBB per pixel. Dim by design (r+g+b <= 255); brighten for a screen.
  final List<int> pixels;

  const LedFrame(this.pixels);

  Uint8List encode() => Uint8List.fromList(<int>[
        pixels.length,
        for (final p in pixels) ...<int>[(p >> 16) & 0xFF, (p >> 8) & 0xFF, p & 0xFF],
      ]);

  /// Null unless the length matches the pixel count.
  static LedFrame? decode(List<int> bytes) {
    if (bytes.isEmpty || bytes[0] == 0 || bytes.length != 1 + 3 * bytes[0]) return null;
    return LedFrame(List<int>.unmodifiable(<int>[
      for (var i = 1; i < bytes.length; i += 3) bytes[i] << 16 | bytes[i + 1] << 8 | bytes[i + 2],
    ]));
  }
}

int _getU32(List<int> b, int at) => b[at] | b[at + 1] << 8 | b[at + 2] << 16 | b[at + 3] << 24;
