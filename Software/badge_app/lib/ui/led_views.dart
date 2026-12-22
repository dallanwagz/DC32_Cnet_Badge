/// The LED meter and the LED strip (DESIGN.md "Components"), painted at the display's frame rate.
library;

import 'dart:math' as math;

import 'package:flutter/scheduler.dart';
import 'package:material_ui/material_ui.dart';

import 'led_frame.dart';
import 'tokens.dart';

/// How a pixel looks on a phone screen (L9), the one place that decides it. LEDs are light sources: at a tenth of
/// their power they still look bright and saturated, while the same RGB on a screen is a muddy brown. So hue and
/// saturation are kept, the strongest channel is lifted to [_dimmest]..1 along a gamma curve, and `intensity`, the
/// perceived brightness 0..1, drives the glow. The last few steps before off fade into "unlit" so fades end softly.
({Color color, double intensity}) ledDisplayColor(int rgb) {
  final r = MeterFrame.r(rgb), g = MeterFrame.g(rgb), b = MeterFrame.b(rgb);
  final top = math.max(r, math.max(g, b));
  if (top == 0) return (color: AppColors.surface2, intensity: 0);
  final power = math.min(1.0, (r + g + b) / 255); // share of the badge's cap (R1)
  final intensity = math.pow(power, 1 / 2.2).toDouble();
  final value = _dimmest + (1 - _dimmest) * intensity;
  final lit = Color.from(alpha: 1, red: value * r / top, green: value * g / top, blue: value * b / top);
  return (color: Color.lerp(AppColors.surface2, lit, math.min(1, power / _fadeBelow))!, intensity: intensity);
}

const double _dimmest = 0.66;
const double _fadeBelow = 4 / 255;

/// Two mirrored vertical sticks, pixel 0 at the top.
class LedMeter extends StatelessWidget {
  const LedMeter({super.key, required this.source, this.semanticLabel = 'Preview of the badge lights'});

  final LedFrameSource source;
  final String semanticLabel;

  static const Size size = Size(94, 289);

  @override
  Widget build(BuildContext context) => _LedCanvas(
        source: source,
        size: size,
        semanticLabel: semanticLabel,
        radius: 22,
        rects: _rects,
        pixelRadius: 8,
        blurSigma: 9,
      );

  static final List<(int, Rect)> _rects = <(int, Rect)>[
    for (var stick = 0; stick < 2; stick++)
      for (var i = 0; i < ledCount; i++) (i, Rect.fromLTWH(14 + stick * 40.0, 16 + i * 33.0, 26, 26)),
  ];
}

/// The same eight pixels laid out horizontally; the bar grows to the right.
class LedStrip extends StatelessWidget {
  const LedStrip({super.key, required this.source, this.semanticLabel = 'Preview of the badge lights'});

  final LedFrameSource source;
  final String semanticLabel;

  @override
  Widget build(BuildContext context) => LayoutBuilder(builder: (context, box) {
        final w = (box.maxWidth - 28 - 7 * 8) / ledCount;
        return _LedCanvas(
          source: source,
          size: Size(box.maxWidth, 84),
          semanticLabel: semanticLabel,
          radius: 22,
          rects: <(int, Rect)>[
            for (var i = 0; i < ledCount; i++) (ledCount - 1 - i, Rect.fromLTWH(14 + i * (w + 8), 14, w, 56)),
          ],
          pixelRadius: 10,
          blurSigma: 8,
        );
      });
}

/// One slow clock for all the [LedDots] below it, so ten small previews do not run ten 60 fps tickers (L8).
class LedDotsClock extends StatefulWidget {
  const LedDotsClock({super.key, required this.child});

  static const int periodMs = 66;

  final Widget child;

  @override
  State<LedDotsClock> createState() => _LedDotsClockState();
}

class _LedDotsClockState extends State<LedDotsClock> with SingleTickerProviderStateMixin {
  final ValueNotifier<int> _ms = ValueNotifier<int>(_frameTime);
  late final Ticker _ticker = createTicker((_) {
    if (_frameTime - _ms.value >= LedDotsClock.periodMs) _ms.value = _frameTime;
  });

  @override
  void initState() {
    super.initState();
    _ticker.start();
  }

  @override
  void dispose() {
    _ticker.dispose();
    _ms.dispose();
    super.dispose();
  }

  @override
  Widget build(BuildContext context) => _DotsClockScope(ms: _ms, child: widget.child);
}

class _DotsClockScope extends InheritedWidget {
  const _DotsClockScope({required this.ms, required super.child});

  final ValueNotifier<int> ms;

  @override
  bool updateShouldNotify(_DotsClockScope old) => old.ms != ms;
}

/// Eight small dots, for the idle animation cards. Needs a [LedDotsClock] above it.
class LedDots extends StatelessWidget {
  const LedDots({super.key, required this.source});

  final LedFrameSource source;

  @override
  Widget build(BuildContext context) => ExcludeSemantics(
        child: _LedCanvas(
          source: source,
          size: const Size(85, 8),
          rects: _rects,
          pixelRadius: 3,
          semanticLabel: '',
          clock: context.dependOnInheritedWidgetOfExactType<_DotsClockScope>()!.ms,
        ),
      );

  static final List<(int, Rect)> _rects = <(int, Rect)>[
    for (var i = 0; i < ledCount; i++) (ledCount - 1 - i, Rect.fromLTWH(i * 11.0, 0, 8, 8)),
  ];
}

class _LedCanvas extends StatefulWidget {
  const _LedCanvas({
    required this.source,
    required this.size,
    required this.rects,
    required this.pixelRadius,
    required this.semanticLabel,
    this.radius,
    this.blurSigma = 0,
    this.clock,
  });

  final LedFrameSource source;
  final Size size;
  final List<(int, Rect)> rects;
  final double pixelRadius;
  final String semanticLabel;

  /// Corner radius of the capsule behind the pixels; null draws none.
  final double? radius;
  final double blurSigma;

  /// When to draw; null draws at the display's rate.
  final ValueNotifier<int>? clock;

  @override
  State<_LedCanvas> createState() => _LedCanvasState();
}

/// One clock for every view, so a source can move from one view to another.
int get _frameTime => SchedulerBinding.instance.currentSystemFrameTimeStamp.inMilliseconds;

class _LedCanvasState extends State<_LedCanvas> with SingleTickerProviderStateMixin {
  late final ValueNotifier<MeterFrame> _frame = ValueNotifier<MeterFrame>(widget.source.frameAt(_frameTime));
  Ticker? _ticker;

  void _advance() => _frame.value = widget.source.frameAt(_frameTime);

  @override
  void initState() {
    super.initState();
    if (widget.clock case final clock?) {
      clock.addListener(_advance);
    } else {
      _ticker = createTicker((_) => _advance())..start();
    }
  }

  @override
  void didUpdateWidget(_LedCanvas old) {
    super.didUpdateWidget(old);
    assert((old.clock == null) == (widget.clock == null));
    if (old.clock != widget.clock) {
      old.clock?.removeListener(_advance);
      widget.clock?.addListener(_advance);
    }
  }

  @override
  void dispose() {
    widget.clock?.removeListener(_advance);
    _ticker?.dispose();
    _frame.dispose();
    super.dispose();
  }

  @override
  Widget build(BuildContext context) => Semantics(
        image: true,
        label: widget.semanticLabel,
        child: RepaintBoundary(
          child: CustomPaint(
            size: widget.size,
            painter: _LedPainter(_frame, widget, glow: widget.blurSigma > 0 && !reduceMotion(context)),
          ),
        ),
      );
}

/// Shapes and paints are made once per painter, and a pixel's color only when the pixel changed (L8).
class _LedPainter extends CustomPainter {
  _LedPainter(this.frame, this.view, {required this.glow})
      : _shapes = <RRect>[
          for (final (_, rect) in view.rects) RRect.fromRectAndRadius(rect, Radius.circular(view.pixelRadius)),
        ],
        super(repaint: frame);

  final ValueNotifier<MeterFrame> frame;
  final _LedCanvas view;
  final bool glow;

  final List<RRect> _shapes;
  final Paint _capsule = Paint()..color = AppColors.surface;
  final Paint _light = Paint();
  late final Paint _halo = Paint()..maskFilter = MaskFilter.blur(BlurStyle.normal, view.blurSigma);
  final List<int> _seen = List<int>.filled(ledCount, 0);
  final List<({Color color, double intensity})> _looks =
      List<({Color color, double intensity})>.filled(ledCount, ledDisplayColor(0));

  @override
  void paint(Canvas canvas, Size size) {
    if (view.radius case final radius?) {
      canvas.drawRRect(RRect.fromLTRBR(0, 0, size.width, size.height, Radius.circular(radius)), _capsule);
    }
    final pixels = frame.value.pixels;
    for (var i = 0; i < ledCount; i++) {
      if (pixels[i] == _seen[i]) continue;
      _seen[i] = pixels[i];
      _looks[i] = ledDisplayColor(pixels[i]);
    }
    if (glow) {
      for (var n = 0; n < _shapes.length; n++) {
        final (:color, :intensity) = _looks[view.rects[n].$1];
        if (intensity < 0.15) continue;
        canvas.drawRRect(_shapes[n], _halo..color = color.withValues(alpha: 0.6 * intensity));
      }
    }
    for (var n = 0; n < _shapes.length; n++) {
      canvas.drawRRect(_shapes[n], _light..color = _looks[view.rects[n].$1].color);
    }
  }

  @override
  bool shouldRepaint(_LedPainter old) => old.frame != frame || old.view != view || old.glow != glow;
}
