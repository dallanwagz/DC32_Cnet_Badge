/// The LED meter and the LED strip (DESIGN.md "Components"), painted at the display's frame rate.
library;

import 'dart:math' as math;

import 'package:flutter/scheduler.dart';
import 'package:material_ui/material_ui.dart';

import 'led_frame.dart';
import 'tokens.dart';

/// How a pixel looks on a phone screen. The badge caps r + g + b at 255, which is bright on an LED but dull on a
/// screen, so the hue is stretched to full and the pixel's share of the cap becomes its opacity over "unlit".
({Color color, double intensity}) ledDisplayColor(int rgb) {
  final r = MeterFrame.r(rgb), g = MeterFrame.g(rgb), b = MeterFrame.b(rgb);
  final top = math.max(r, math.max(g, b));
  if (top == 0) return (color: AppColors.surface2, intensity: 0);
  final intensity = math.sqrt(math.min(1, (r + g + b) / 255));
  int lift(int c) => (255 * (0.15 + 0.85 * c / top)).round();
  final hue = Color.fromARGB(255, lift(r), lift(g), lift(b));
  return (color: Color.lerp(AppColors.surface2, hue, intensity)!, intensity: intensity);
}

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

/// Eight small dots, for the idle animation cards.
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
  });

  final LedFrameSource source;
  final Size size;
  final List<(int, Rect)> rects;
  final double pixelRadius;
  final String semanticLabel;

  /// Corner radius of the capsule behind the pixels; null draws none.
  final double? radius;
  final double blurSigma;

  @override
  State<_LedCanvas> createState() => _LedCanvasState();
}

class _LedCanvasState extends State<_LedCanvas> with SingleTickerProviderStateMixin {
  late final ValueNotifier<MeterFrame> _frame = ValueNotifier<MeterFrame>(widget.source.frameAt(_now));
  late final Ticker _ticker = createTicker((_) => _frame.value = widget.source.frameAt(_now));

  /// One clock for every view, so a source can move from one view to another.
  int get _now => SchedulerBinding.instance.currentSystemFrameTimeStamp.inMilliseconds;

  @override
  void initState() {
    super.initState();
    _ticker.start();
  }

  @override
  void dispose() {
    _ticker.dispose();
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

class _LedPainter extends CustomPainter {
  _LedPainter(this.frame, this.view, {required this.glow}) : super(repaint: frame);

  final ValueNotifier<MeterFrame> frame;
  final _LedCanvas view;
  final bool glow;

  @override
  void paint(Canvas canvas, Size size) {
    if (view.radius case final radius?) {
      final capsule = RRect.fromRectAndRadius(Offset.zero & size, Radius.circular(radius));
      canvas.drawRRect(capsule, Paint()..color = AppColors.surface);
    }
    final looks = [for (final p in frame.value.pixels) ledDisplayColor(p)];
    final corner = Radius.circular(view.pixelRadius);
    if (glow) {
      for (final (i, rect) in view.rects) {
        final (:color, :intensity) = looks[i];
        if (intensity < 0.15) continue;
        canvas.drawRRect(
            RRect.fromRectAndRadius(rect, corner),
            Paint()
              ..color = color.withValues(alpha: 0.6 * intensity)
              ..maskFilter = MaskFilter.blur(BlurStyle.normal, view.blurSigma));
      }
    }
    for (final (i, rect) in view.rects) {
      canvas.drawRRect(RRect.fromRectAndRadius(rect, corner), Paint()..color = looks[i].color);
    }
  }

  @override
  bool shouldRepaint(_LedPainter old) => old.frame != frame || old.view != view || old.glow != glow;
}
