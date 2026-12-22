import 'package:flutter/foundation.dart' show listEquals;
import 'package:flutter/services.dart';
import 'package:material_ui/material_ui.dart';

import '../app/badge_controller.dart';
import '../protocol.dart';
import '../ui/catalog.dart';
import '../ui/components.dart';
import '../ui/led_preview.dart';
import '../ui/led_views.dart';
import '../ui/sliders.dart';
import 'home_shell.dart';

/// What the swatch of "Original" shows.
const List<Color> originalColors = <Color>[
  Color(0xFFFF3B5C), Color(0xFFFFD21F), Color(0xFF5CE65C), Color(0xFF3D7BFF),
];

List<Color> paletteColors(List<int> stops) => <Color>[for (final s in stops) Color(0xFF000000 | s)];

/// The editor of the person's own palette (SPEC-V3 A34). Every change goes to the badge like any other setting.
class PalettePage extends StatefulWidget {
  const PalettePage({super.key, required this.controller, required this.kind});

  final BadgeController controller;

  /// What the strip shows: the tab the person came from.
  final PreviewKind kind;

  @override
  State<PalettePage> createState() => _PalettePageState();
}

class _PalettePageState extends State<PalettePage> {
  /// Kept as hue, saturation and brightness, so that a gray keeps the hue it had.
  List<HSVColor> _colors = <HSVColor>[];
  int _at = 0;
  late final PreviewLedSource _preview = PreviewLedSource(settings: _c.settings, kind: widget.kind);

  BadgeController get _c => widget.controller;

  @override
  void initState() {
    super.initState();
    if (_c.settings.paletteStops == 0) {
      // The editor and the badge must show the same thing, and "Original" has no stops to start from. After this
      // frame, because it notifies the screen below.
      _load(defaultPalette);
      WidgetsBinding.instance.addPostFrameCallback((_) => _c.choosePalette(defaultPalette));
    } else {
      _load(_c.settings.activePalette);
    }
  }

  void _load(List<int> stops) {
    _colors = <HSVColor>[for (final c in paletteColors(stops)) HSVColor.fromColor(c)];
    _at = _at.clamp(0, _colors.length - 1);
  }

  List<int> get _stops => <int>[for (final c in _colors) c.toColor().toARGB32() & 0xFFFFFF];

  void _write({bool done = true}) => _c.editPalette(_stops, done: done);

  void _set(HSVColor color, {required bool done}) {
    _colors[_at] = color;
    _write(done: done);
  }

  void _add() {
    final last = _colors.last;
    _colors.add(last.withHue((last.hue + 50) % 360));
    _at = _colors.length - 1;
    HapticFeedback.selectionClick();
    _write();
  }

  void _remove() {
    _colors.removeAt(_at);
    _at = _at.clamp(0, _colors.length - 1);
    _write();
  }

  Widget _slider(String name, FieldLimits limits, double value, double scale, String Function(int) text,
          HSVColor Function(double) apply, {int points = 2}) =>
      ColorSlider(
        key: Key('color-${name.toLowerCase()}-slider'),
        label: name,
        value: (value * scale).round(),
        limits: limits,
        valueText: text,
        track: <Color>[for (var i = 0; i < points; i++) apply(i / (points - 1) * limits.max / scale).toColor()],
        thumb: _colors[_at].toColor(),
        onChanged: (v) => _set(apply(v / scale), done: false),
        onEnd: (v) => _set(apply(v / scale), done: true),
      );

  @override
  Widget build(BuildContext context) => ListenableBuilder(
        listenable: _c,
        builder: (context, _) {
          final s = _c.settings;
          _preview.settings = s;
          // Changed by something else: another phone, or a write the badge refused
          if (s.paletteStops > 0 && !listEquals(s.activePalette, _stops)) _load(s.activePalette);
          final color = _colors[_at];
          return SubPage(title: 'Your palette', children: <Widget>[
            const SizedBox(height: 24),
            LedStrip(
              source: _preview,
              semanticLabel: '${widget.kind == PreviewKind.idle ? idleName(s.idleAnim) : modeInfo(s.mode).name} preview',
            ),
            LinkGate(
              controller: _c,
              child: Column(crossAxisAlignment: CrossAxisAlignment.stretch, children: <Widget>[
                const SizedBox(height: 28),
                const Eyebrow('Colors'),
                const SizedBox(height: 12),
                Row(spacing: 8, children: <Widget>[
                  for (final (i, c) in _colors.indexed)
                    Flexible(
                      child: FittedBox(
                        fit: BoxFit.scaleDown,
                        child: PaletteSwatch(
                          key: Key('color-$i'),
                          name: 'Color ${i + 1}',
                          colors: <Color>[c.toColor()],
                          selected: i == _at,
                          onTap: () => setState(() => _at = i),
                        ),
                      ),
                    ),
                  if (_colors.length < maxPaletteStops)
                    Flexible(
                      child: FittedBox(
                        fit: BoxFit.scaleDown,
                        child: AddSwatch(key: const Key('color-add'), label: 'Add a color', name: 'Add', onTap: _add),
                      ),
                    ),
                ]),
                const SizedBox(height: 14),
                _slider('Hue', const FieldLimits(0, 359, 0, 'Hue'), color.hue, 1, hueWord,
                    (v) => color.withHue(v.clamp(0, 359)), points: 13),
                _slider('Saturation', const FieldLimits(0, 100, 100, 'Saturation'), color.saturation, 100,
                    (v) => '$v%', (v) => color.withSaturation(v.clamp(0, 1))),
                _slider('Brightness', const FieldLimits(0, 100, 100, 'Brightness'), color.value, 100, (v) => '$v%',
                    (v) => color.withValue(v.clamp(0, 1))),
                const SizedBox(height: 14),
                if (_colors.length > 1)
                  QuietButton(key: const Key('color-remove'), label: 'Remove this color', onTap: _remove),
              ]),
            ),
            const SizedBox(height: 14),
            PrimaryButton(
                key: const Key('palette-done'), label: 'Done', onTap: () => Navigator.of(context).maybePop()),
          ]);
        },
      );
}
