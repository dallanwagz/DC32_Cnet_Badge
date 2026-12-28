/// The palettes the app offers (SPEC-V3 A32). The badge only knows stops; the names live here.
library;

import 'package:flutter/foundation.dart' show listEquals;

class PalettePreset {
  const PalettePreset(this.name, this.stops);

  final String name;

  /// One to four 0xRRGGBB colors, bottom to top; none = every mode keeps its own colors.
  final List<int> stops;
}

const List<PalettePreset> palettePresets = <PalettePreset>[
  PalettePreset('Original', <int>[]),
  PalettePreset('Sunset', <int>[0x3A1FFF, 0xC81FE0, 0xFF2E88, 0xFF9A2E]),
  PalettePreset('Classic', <int>[0x00FF00, 0xFFFF00, 0xFF0000]),
  PalettePreset('Ocean', <int>[0x0018FF, 0x0080FF, 0x00E0C0]),
  PalettePreset('Ember', <int>[0xFF0000, 0xFF4000, 0xFFA000]),
  PalettePreset('Forest', <int>[0x006020, 0x20D000, 0xC0E000]),
  PalettePreset('Candy', <int>[0xFF1060, 0xB020FF, 0x20C0FF]),
  PalettePreset('Ice', <int>[0x0040FF, 0x60C0FF, 0xE0F0FF]),
  PalettePreset('Gold', <int>[0xFF5000, 0xFFB000, 0xFFE080]),
];

/// The preset with exactly these stops, or null: then it is the person's own.
PalettePreset? presetOf(List<int> stops) => palettePresets.where((p) => listEquals(p.stops, stops)).firstOrNull;
