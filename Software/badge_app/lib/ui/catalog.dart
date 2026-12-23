/// Names, one-line descriptions and card colours of the music modes and idle animations.
library;

import 'dart:math' as math;

import 'package:material_ui/material_ui.dart';

import '../protocol.dart';

class ModeInfo {
  const ModeInfo(this.name, this.description, this.dots);

  final String name;
  final String description;

  /// The four dots of the mode card.
  final List<Color> dots;
}

const Color _red = Color(0xFFFF3B5C);
const Color _orange = Color(0xFFFF7A1A);
const Color _yellow = Color(0xFFFFD21F);
const Color _green = Color(0xFF5CE65C);
const Color _teal = Color(0xFF1FD1C1);
const Color _blue = Color(0xFF3D7BFF);
const Color _violet = Color(0xFF8A5CFF);

/// The music modes in settings order (P4 byte 1). Add a mode here when the firmware gains one.
const List<ModeInfo> musicModes = <ModeInfo>[
  ModeInfo('Gradient', 'A green to red meter. The highest light lingers.',
      <Color>[_green, _yellow, _orange, _red]),
  ModeInfo('Classic', 'The original look: one color at a time, changing as it goes.',
      <Color>[_teal, _teal, _teal, Color(0x401FD1C1)]),
  ModeInfo('Rainbow', 'All eight lights drift through the rainbow, brighter when it gets loud.',
      <Color>[_red, _yellow, _teal, _violet]),
  ModeInfo('Comets', 'Every beat launches a comet up the meter.',
      <Color>[Color(0x403D7BFF), Color(0x903D7BFF), _blue, Color(0xFF242424)]),
  ModeInfo('Spectrum', 'Bass at the bottom, treble at the top, each light with its own color.',
      <Color>[_red, _yellow, _green, _blue]),
  ModeInfo('Bass pulse', 'Every light jumps together on the beat.',
      <Color>[_violet, _violet, _violet, _violet]),
  ModeInfo('Mirror', 'Bass pushes out from the middle, treble sparkles at the ends.',
      <Color>[Color(0x40FF7A1A), _orange, _orange, Color(0x40FF7A1A)]),
];

/// Every firmware has at least the first four modes (SPEC.md Y12).
const int _oldestModeCount = 4;

/// How many modes the rail shows (SPEC-APP U6).
int visibleModeCount(BadgeStatus? status) =>
    math.min(status == null || status.modes == 0 ? _oldestModeCount : status.modes, musicModes.length);

/// The mode's info; a mode this app does not know still gets a name (U6).
ModeInfo modeInfo(int mode) => mode >= 0 && mode < musicModes.length
    ? musicModes[mode]
    : ModeInfo('Mode ${mode + 1}', 'A newer mode on your badge.', const <Color>[_teal, _teal, _teal, _teal]);

/// Idle animation name for a settings value, including Cycle all.
String idleName(int anim) =>
    anim >= 0 && anim < idleAnimationNames.length ? idleAnimationNames[anim] : 'Cycle all';

/// The animation STATUS says is showing, which is never "Cycle all" (PA6).
String shownIdleName(int anim) =>
    anim >= 0 && anim < idleAnimationNames.length ? idleAnimationNames[anim] : 'Animation ${anim + 1}';

/// The six touch pads, in pad order (P4).
const List<String> padLabels = <String>['Play', 'Rewind', 'Forward', 'Volume down', 'Volume up', 'Mute'];

/// What a pad can do (SPEC-PADS PM1), in the order of the choices.
const List<(PadAction, String, String?)> padActions = <(PadAction, String, String?)>[
  (PadAction.none, 'Nothing', null),
  (PadAction.playPause, 'Play or pause', null),
  (PadAction.nextTrack, 'Next song', null),
  (PadAction.previousTrack, 'Previous song', null),
  (PadAction.volumeUp, 'Volume up', null),
  (PadAction.volumeDown, 'Volume down', null),
  (PadAction.mute, 'Mute', 'And again for sound'),
  (PadAction.nextLook, 'Next look', 'Music mode while music plays, else idle animation'),
  (PadAction.previousLook, 'Previous look', 'Music mode while music plays, else idle animation'),
  (PadAction.nextMode, 'Next music mode', null),
  (PadAction.previousMode, 'Previous music mode', null),
  (PadAction.nextIdle, 'Next idle animation', null),
  (PadAction.previousIdle, 'Previous idle animation', null),
  (PadAction.brighter, 'Brighter', null),
  (PadAction.darker, 'Dimmer', null),
  (PadAction.lights, 'Lights off or on', null),
  (PadAction.sleepTimer, 'Sleep timer', '30 minutes, and again to cancel'),
];

/// A number of the pad map in words; newer firmware may have more of them (PA32).
String padActionName(int code) {
  if (code == padActionPair) return 'Open pairing';
  for (final (action, name, _) in padActions) {
    if (action.index == code) return name;
  }
  return 'Another action';
}

// Human-readable slider values.

/// 8-bit scale as a percentage, never 0 % (the badge's floor is 8 of 255).
String percentOf255(int v) => '${math.max(1, (v * 100 / 255).round())}%';

/// Volume 0..127 as a percentage.
String volumePercent(int v) => '${(v.clamp(0, 127) * 100 / 127).round()}%';

String fallWord(int pxPerS) => switch (pxPerS) {
      < 12 => 'Lazy',
      < 22 => 'Smooth',
      < 40 => 'Balanced',
      < 70 => 'Snappy',
      _ => 'Instant',
    };

String cometWord(int pxPerS) => switch (pxPerS) {
      < 12 => 'Drifting',
      < 26 => 'Steady',
      < 42 => 'Fast',
      _ => 'Warp',
    };

/// A low ratio reacts to more beats.
String beatWord(int ratioX10) => switch (ratioX10) {
      < 14 => 'Every tap',
      < 19 => 'Most beats',
      < 27 => 'Strong beats',
      _ => 'Big drops only',
    };

String seconds(double s) => '${s.toStringAsFixed(1)} s';

String holdText(int hold10ms) => hold10ms == 0 ? 'Off' : seconds(hold10ms / 100);

String speedText(int x10) => '${(x10 / 10).toStringAsFixed(1)}×';

String minutesText(int m) => '$m min';

String dimLevelText(int v) => v == 0 ? 'Off' : percentOf255(v);

/// A word for a hue in degrees, which says more than a number, also to a screen reader.
String hueWord(int degrees) => const <String>[
      'Red', 'Orange', 'Yellow', 'Lime', 'Green', 'Mint', 'Cyan', 'Azure', 'Blue', 'Violet', 'Magenta', 'Pink',
    ][((degrees + 15) ~/ 30) % 12];
