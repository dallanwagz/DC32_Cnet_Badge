/// Pure-Dart implementation of the badge protocol (protocol P).
///
/// No Flutter imports: this file must stay usable from plain Dart tests.
library;

import 'dart:typed_data';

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

/// Protocol version byte.
const int protoVersion = 2;
const int protoVersionV1 = 1;

/// Command: reset settings to defaults (applied and saved).
const int commandResetSettings = 0x01;

/// Command: forget every bonded phone (the current link disconnects).
const int commandForgetAllPhones = 0x02;

/// Number of LED modes.
const int modeCount = 4;

/// Size of a SETTINGS value in bytes.
const int settingsLength = 20;
const int settingsLengthV1 = 16;

/// Size of a STATUS value in bytes.
const int statusLength = 10;

/// Size of a PADS value in bytes.
const int padsLength = 13;

/// Number of pads, in pad order: Play, Rwd, Fwd, VDn, VUp, Mute.
const int padCount = 6;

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
      FieldLimits(0, 3, 0, 'Mode');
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
  };
}

// ---------------------------------------------------------------------------
// P4: BadgeSettings
// ---------------------------------------------------------------------------

/// Result of decoding a SETTINGS value.
enum DecodeStatus {
  /// The bytes were valid.
  ok,

  /// The byte count was not 16 or 20.
  badLength,

  /// Byte 0 was not [protoVersion] or [protoVersionV1].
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

/// The 20-byte SETTINGS value of the badge (P4).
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
  }) : touchThreshold =
            touchThreshold ?? List<int>.filled(padCount, 20, growable: false);

  /// The P4 default settings (V1 encodes to
  /// `01 00 FF 19 3C 14 0F 0F 0A 14 14 14 14 14 14 03`).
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
      );

  /// Encodes to 20 bytes with little-endian multi-byte integers (P2).
  /// Every field is clamped to its limits first; mode out of range -> 0.
  Uint8List encode() {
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
    return out;
  }

  /// Decodes 16 or 20 bytes per P4: length != 16/20 -> badLength,
  /// byte 0 != protoVersion/protoVersionV1 -> badVersion, otherwise
  /// every field is clamped to its limits, except mode which becomes 0 when > 3.
  static DecodeResult decode(List<int> bytes) {
    if (bytes.length != settingsLength && bytes.length != settingsLengthV1) {
      return const DecodeResult.badLength();
    }
    if (bytes.length == settingsLength) {
      if (bytes[0] != protoVersion) {
        return const DecodeResult.badVersion();
      }
    } else {
      if (bytes[0] != protoVersionV1) {
        return const DecodeResult.badVersion();
      }
    }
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
      idleAnim: bytes.length == settingsLength
          ? _clampIdleAnim(bytes[16] & 0xFF)
          : SettingsLimits.idleAnim.defaultValue,
      idleSpeedX10: bytes.length == settingsLength
          ? _clamp(bytes[17] & 0xFF, SettingsLimits.idleSpeedX10)
          : SettingsLimits.idleSpeedX10.defaultValue,
      idleCycleMin: bytes.length == settingsLength
          ? _clamp(bytes[18] & 0xFF, SettingsLimits.idleCycleMin)
          : SettingsLimits.idleCycleMin.defaultValue,
      idleBrightness: bytes.length == settingsLength
          ? _clamp(bytes[19] & 0xFF, SettingsLimits.idleBrightness)
          : SettingsLimits.idleBrightness.defaultValue,
    );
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
