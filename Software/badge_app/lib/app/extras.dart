/// Features that need newer badge firmware (SPEC-APP U5).
///
/// A screen shows such a control only when the matching port exists, so there is never a dead control. Nothing
/// provides a port yet; when the firmware and `BadgeLink` support a feature, implement its port and return it from
/// [BadgeExtrasBuilder].
library;

import 'package:flutter/painting.dart' show Color;

import '../badge_link.dart';
import '../protocol.dart';
import '../ui/led_frame.dart';

/// Volume and mute set from the app. The current values come from STATUS.
abstract interface class VolumeControl {
  void setVolume(int volume, {required bool done});
  void setMuted(bool muted);
}

/// The track on the phone that plays, and its transport buttons.
abstract interface class Transport {
  String get title;
  String get artist;
  void playPause();
  void next();
  void previous();
}

abstract interface class PaletteControl {
  List<({String name, List<Color> colors})> get palettes;
  int get selected;
  void select(int index);
}

/// A switch in Studio / Music, for example "Beat flash".
class SwitchSetting {
  const SwitchSetting({required this.label, this.description, required this.on, required this.onChanged});

  final String label;
  final String? description;
  final bool on;
  final void Function(bool) onChanged;
}

/// A row in Device with a list of choices, for example "Sleep timer" or "Dim lights when idle".
class ChoiceSetting {
  const ChoiceSetting({required this.label, required this.options, required this.selected, required this.onSelect});

  final String label;
  final List<String> options;
  final int selected;
  final void Function(int) onSelect;
}

class BadgeExtras {
  const BadgeExtras({
    this.volume,
    this.transport,
    this.palettes,
    this.studioSwitches = const <SwitchSetting>[],
    this.deviceChoices = const <ChoiceSetting>[],
    this.liveFrames,
  });

  static const BadgeExtras none = BadgeExtras();

  final VolumeControl? volume;
  final Transport? transport;
  final PaletteControl? palettes;
  final List<SwitchSetting> studioSwitches;
  final List<ChoiceSetting> deviceChoices;

  /// The badge's own LED frames; replaces the preview on Live (L2).
  final LedFrameSource? liveFrames;
}

typedef BadgeExtrasBuilder = BadgeExtras Function(BadgeLink link, BadgeStatus? status, BadgeInfo? info);

BadgeExtras noExtras(BadgeLink link, BadgeStatus? status, BadgeInfo? info) => BadgeExtras.none;
