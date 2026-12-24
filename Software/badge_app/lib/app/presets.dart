/// Lighting presets, kept on the phone (SPEC-APP S1, S2, M9).
library;

import '../protocol.dart';

/// A named combination of the lighting settings. It never holds the volume step or the touch pad tuning.
class LightingPreset {
  const LightingPreset(this.name, this.values);

  final String name;

  /// Field name to value, for [fields] only.
  final Map<String, int> values;

  static final Map<String, (int Function(BadgeSettings), void Function(BadgeSettings, int))> fields =
      <String, (int Function(BadgeSettings), void Function(BadgeSettings, int))>{
    'mode': ((s) => s.mode, (s, v) => s.mode = v),
    'brightness': ((s) => s.brightness, (s, v) => s.brightness = v),
    'fallPxPerS': ((s) => s.fallPxPerS, (s, v) => s.fallPxPerS = v),
    'peakHold10ms': ((s) => s.peakHold10ms, (s, v) => s.peakHold10ms = v),
    'cometPxPerS': ((s) => s.cometPxPerS, (s, v) => s.cometPxPerS = v),
    'beatRatioX10': ((s) => s.beatRatioX10, (s, v) => s.beatRatioX10 = v),
    'classicColor100ms': ((s) => s.classicColor100ms, (s, v) => s.classicColor100ms = v),
    'idleAnim': ((s) => s.idleAnim, (s, v) => s.idleAnim = v),
    'idleSpeedX10': ((s) => s.idleSpeedX10, (s, v) => s.idleSpeedX10 = v),
    'idleCycleMin': ((s) => s.idleCycleMin, (s, v) => s.idleCycleMin = v),
    'idleBrightness': ((s) => s.idleBrightness, (s, v) => s.idleBrightness = v),
    'beatFlash': ((s) => s.beatFlash ? 1 : 0, (s, v) => s.beatFlash = v != 0),
    'paletteStops': ((s) => s.paletteStops, (s, v) => s.paletteStops = v),
    for (var i = 0; i < maxPaletteStops; i++)
      'palette$i': ((s) => s.palette[i], (s, v) => s.palette = <int>[...s.palette]..[i] = v),
  };

  /// Fields a badge without the feature does not have (SPEC-V3 VA3): neither saved from it nor applied to it.
  static bool _has(String field, {required bool palette, required bool beatFlash}) =>
      field.startsWith('palette') ? palette : field != 'beatFlash' || beatFlash;

  factory LightingPreset.capture(String name, BadgeSettings s, {required bool palette, required bool beatFlash}) {
    final unused = <String>{for (var i = s.paletteStops; i < maxPaletteStops; i++) 'palette$i'};
    return LightingPreset(name, <String, int>{
      for (final e in fields.entries)
        if (_has(e.key, palette: palette, beatFlash: beatFlash) && !unused.contains(e.key)) e.key: e.value.$1(s),
    });
  }

  void applyTo(BadgeSettings s, {required bool palette, required bool beatFlash}) {
    values.forEach((k, v) {
      if (_has(k, palette: palette, beatFlash: beatFlash)) fields[k]?.$2(s, v);
    });
  }

  bool matches(BadgeSettings s, {required bool palette, required bool beatFlash}) => values.entries.every(
      (e) => !_has(e.key, palette: palette, beatFlash: beatFlash) || fields[e.key]?.$1(s) == e.value);

  Map<String, dynamic> toJson() => <String, dynamic>{'name': name, 'values': values};

  /// Null when [json] is not a preset (S3). Unknown fields are dropped.
  static LightingPreset? fromJson(Object? json) {
    if (json is! Map) return null;
    final name = json['name'], values = json['values'];
    if (name is! String || name.trim().isEmpty || values is! Map) return null;
    final known = <String, int>{
      for (final e in values.entries)
        if (fields.containsKey(e.key) && e.value is int) e.key as String: e.value as int,
    };
    return known.isEmpty ? null : LightingPreset(name, known);
  }
}
