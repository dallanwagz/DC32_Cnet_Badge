/// The badge itself, drawn in code (DESIGN.md "Badge illustration", SPEC-APP BI1..BI8).
///
/// Every number is a position on the real board in millimetres, from the KiCad file, with the top left corner of the
/// board at 0,0. Where the photo and the file differ (the speakers and the add-on overlap the board) the photo wins.
library;

import 'dart:math' as math;

import 'package:material_ui/material_ui.dart';

import '../protocol.dart' show padCount;
import 'led_frame.dart';
import 'led_views.dart';
import 'tokens.dart';

class BadgeIllustration extends StatefulWidget {
  const BadgeIllustration({
    super.key,
    required this.semanticLabel,
    this.leds,
    this.touched = const <bool>[],
    this.highlight,
    this.playing = false,
    this.compact = false,
    this.selected,
    this.closeUp = false,
  });

  final String semanticLabel;

  /// Shown on both sticks (BI2); null leaves them off.
  final LedFrameSource? leds;

  /// Pads under a finger now, in pad order (P4).
  final List<bool> touched;

  /// The pad to use next; it pulses (BI4).
  final int? highlight;

  /// Music plays: the reels turn (BI3).
  final bool playing;

  /// Leaves out what is too fine to see when the picture is small.
  final bool compact;

  /// The pad being edited; it is lit and does not move (SPEC-PADS PA34).
  final int? selected;

  /// Shows only [padArea].
  final bool closeUp;

  /// In board millimetres.
  static const Size board = Size(230, 140);
  static const double aspect = 230 / 140;

  /// The part of the board with the pads, one sixth of the width for each.
  static const Rect padArea = Rect.fromLTRB(67, 30, 163, 66);

  /// Where a pad is, in board millimetres.
  static Offset padCenter(int pad) => Offset(75 + pad * 16, 46.3);

  @override
  State<BadgeIllustration> createState() => _BadgeIllustrationState();
}

class _BadgeIllustrationState extends State<BadgeIllustration> with TickerProviderStateMixin {
  late final AnimationController _reels = AnimationController(vsync: this, duration: const Duration(milliseconds: 3600));
  late final AnimationController _pulse = AnimationController(vsync: this, duration: const Duration(milliseconds: 1200));

  @override
  void didChangeDependencies() {
    super.didChangeDependencies();
    _sync();
  }

  @override
  void didUpdateWidget(BadgeIllustration old) {
    super.didUpdateWidget(old);
    _sync();
  }

  void _sync() {
    final still = reduceMotion(context);
    _run(_reels, widget.playing && !still);
    _run(_pulse, widget.highlight != null && !still);
  }

  /// Stopping keeps the position, as real reels do.
  static void _run(AnimationController c, bool on) {
    if (on == c.isAnimating) return;
    on ? c.repeat() : c.stop();
  }

  @override
  void dispose() {
    _reels.dispose();
    _pulse.dispose();
    super.dispose();
  }

  @override
  Widget build(BuildContext context) {
    const board = BadgeIllustration.board, area = BadgeIllustration.padArea;
    final picture = SizedBox.fromSize(
      size: board,
      child: Stack(clipBehavior: Clip.none, fit: StackFit.expand, children: <Widget>[
        RepaintBoundary(child: CustomPaint(painter: _BoardPainter(compact: widget.compact))),
        RepaintBoundary(
          child: CustomPaint(painter: _ReelsPainter(_reels, playing: widget.playing, compact: widget.compact)),
        ),
        RepaintBoundary(
          child: CustomPaint(
            painter: _PadsPainter(
              _pulse,
              touched: List<bool>.generate(padCount, (i) => i < widget.touched.length && widget.touched[i]),
              highlight: widget.highlight,
              selected: widget.selected,
              still: reduceMotion(context),
            ),
          ),
        ),
        if (widget.leds case final leds?)
          LedCanvas(source: leds, size: board, rects: _leds, pixelRadius: 1.5, blurSigma: 3.2),
      ]),
    );
    return Semantics(
      image: true,
      label: widget.semanticLabel,
      excludeSemantics: true,
      child: AspectRatio(
        aspectRatio: widget.closeUp ? area.width / area.height : BadgeIllustration.aspect,
        child: FittedBox(
          child: widget.closeUp
              ? ClipRRect(
                  borderRadius: BorderRadius.circular(4),
                  child: SizedBox.fromSize(
                    size: area.size,
                    child: OverflowBox(
                      alignment: Alignment.topLeft,
                      minWidth: board.width,
                      maxWidth: board.width,
                      minHeight: board.height,
                      maxHeight: board.height,
                      child: Transform.translate(offset: -area.topLeft, child: picture),
                    ),
                  ),
                )
              : picture,
        ),
      ),
    );
  }
}

/// The pads close up; tapping one selects it (SPEC-PADS PA34).
class PadPicker extends StatelessWidget {
  const PadPicker({
    super.key,
    required this.selected,
    required this.touched,
    required this.labelOf,
    required this.onSelect,
  });

  final int selected;
  final List<bool> touched;

  /// What a screen reader says for a pad.
  final String Function(int pad) labelOf;
  final void Function(int pad) onSelect;

  @override
  Widget build(BuildContext context) => Stack(children: <Widget>[
        ExcludeSemantics(
          child: BadgeIllustration(semanticLabel: '', closeUp: true, touched: touched, selected: selected),
        ),
        Positioned.fill(
          child: Row(crossAxisAlignment: CrossAxisAlignment.stretch, children: <Widget>[
            for (var i = 0; i < padCount; i++)
              Expanded(
                child: Semantics(
                  key: Key('pad-target-$i'),
                  container: true,
                  button: true,
                  selected: i == selected,
                  label: labelOf(i),
                  onTap: () => onSelect(i),
                  child: GestureDetector(
                      behavior: HitTestBehavior.opaque, excludeFromSemantics: true, onTap: () => onSelect(i)),
                ),
              ),
          ]),
        ),
      ]);
}

/// Pixel 0 at the top of both sticks (BI2).
final List<(int, Rect)> _leds = <(int, Rect)>[
  for (final x in const <double>[5.2, 224.8])
    for (var i = 0; i < ledCount; i++) (i, Rect.fromCenter(center: Offset(x, 60 + i * 7.0), width: 5.6, height: 5.6)),
];

abstract final class _Ink {
  static const Color pcb = Color(0xFF23683B);
  static const Color band = Color(0xFF1D5731);
  static const Color trace = Color(0xFF37804F);
  static const Color print = Color(0xFF9AD7AE);
  static const Color silver = Color(0xFFC9CCD1);
  static const Color speaker = Color(0xFF111214);
  static const Color rim = Color(0xFF050505);
  static const Color cone = Color(0xFF1D1D1F);
  static const Color shine = Color(0xFF34353A);
  static const Color cassette = Color(0xFFD7B539);
  static const Color cassetteLine = Color(0xFF9C7F1D);
  static const Color lamp = Color(0xFFB08F22);
  static const Color lampOn = Color(0xFFFFE75A);
  static const Color wire = Color(0xFFA3202C);
}

Paint _fill(Color c) => Paint()..color = c;

Paint _line(Color c, double width, {StrokeCap cap = StrokeCap.butt, StrokeJoin join = StrokeJoin.miter}) => Paint()
  ..color = c
  ..style = PaintingStyle.stroke
  ..strokeWidth = width
  ..strokeCap = cap
  ..strokeJoin = join;

RRect _box(double l, double t, double r, double b, double radius) => RRect.fromLTRBR(l, t, r, b, Radius.circular(radius));

/// Everything that never changes. The shapes are made once for the whole app (L8).
class _BoardPainter extends CustomPainter {
  const _BoardPainter({required this.compact});

  final bool compact;

  static final Path _pcb = Path()
    ..fillType = PathFillType.evenOdd
    ..addPath(
        Path.combine(
          PathOperation.union,
          Path()..addRRect(_box(0, 38, 230, 138, 3)),
          Path()..addRRect(_box(60, 0, 170, 60, 3)),
        ),
        Offset.zero)
    ..addRect(const Rect.fromLTRB(73, 13, 157, 38)) // the grip
    ..addOval(Rect.fromCircle(center: const Offset(67, 7), radius: 3))
    ..addOval(Rect.fromCircle(center: const Offset(163, 7), radius: 3));

  static const Rect _band = Rect.fromLTRB(60, 38, 170, 55);

  static final Path _hatch = () {
    final p = Path();
    for (var x = 40.0; x < 172; x += 2.6) {
      p
        ..moveTo(x, 55)
        ..lineTo(x + 17, 38)
        ..moveTo(x, 38)
        ..lineTo(x + 17, 55);
    }
    return p;
  }();

  static final Path _traces = Path()
    ..addPolygon(const <Offset>[Offset(64, 57), Offset(68, 61), Offset(130, 61), Offset(135, 66), Offset(163, 66), Offset(168, 71), Offset(168, 77)], false)
    ..addPolygon(const <Offset>[Offset(168, 92.5), Offset(70, 92.5), Offset(66, 96)], false)
    ..addPolygon(const <Offset>[Offset(64, 57), Offset(64, 134)], false)
    ..addPolygon(const <Offset>[Offset(168, 77), Offset(168, 104), Offset(153, 119), Offset(153, 134)], false)
    ..addPolygon(const <Offset>[Offset(168, 120), Offset(160, 120), Offset(156, 128)], false);

  /// "FONY": thin serifs and thick stems, cap height 5.6.
  static final Path _fonyThick = Path()
    ..addPolygon(const <Offset>[Offset(105, 69.5), Offset(105, 75.1)], false)
    ..addPolygon(const <Offset>[Offset(116.4, 69.8), Offset(120.6, 74.8)], false)
    ..addPolygon(const <Offset>[Offset(122.9, 69.8), Offset(125.3, 72.8), Offset(125.3, 75.1)], false);
  static final Path _fonyThin = Path()
    ..addPolygon(const <Offset>[Offset(103.6, 69.8), Offset(108.2, 69.8), Offset(108.2, 71.2)], false)
    ..addPolygon(const <Offset>[Offset(105, 72.3), Offset(107.4, 72.3)], false)
    ..addPolygon(const <Offset>[Offset(103.6, 74.8), Offset(106.6, 74.8)], false)
    ..addPolygon(const <Offset>[Offset(115.2, 69.8), Offset(117.2, 69.8)], false)
    ..addPolygon(const <Offset>[Offset(116.5, 69.8), Offset(116.5, 74.8)], false)
    ..addPolygon(const <Offset>[Offset(115.4, 74.8), Offset(117.6, 74.8)], false)
    ..addPolygon(const <Offset>[Offset(120.6, 74.9), Offset(120.6, 69.8)], false)
    ..addPolygon(const <Offset>[Offset(119.5, 69.8), Offset(121.7, 69.8)], false)
    ..addPolygon(const <Offset>[Offset(122, 69.8), Offset(124.2, 69.8)], false)
    ..addPolygon(const <Offset>[Offset(125.3, 72.9), Offset(127.6, 69.8)], false)
    ..addPolygon(const <Offset>[Offset(126.6, 69.8), Offset(128.6, 69.8)], false)
    ..addPolygon(const <Offset>[Offset(124, 74.8), Offset(126.6, 74.8)], false);
  static final Path _fonyO = Path()
    ..fillType = PathFillType.evenOdd
    ..addOval(Rect.fromCenter(center: const Offset(111.7, 72.3), width: 5.8, height: 5.8))
    ..addOval(Rect.fromCenter(center: const Offset(111.7, 72.3), width: 3.2, height: 5));

  /// "BITMAN": one thick line with round shoulders, cap height 10.4.
  static final Path _bitman = () {
    const t = 80.6, b = 88.6, r = Radius.circular(2.6);
    // Two stems joined at the top; the right shoulder is round, the left one too in the A.
    void arch(Path p, double left, double right, {bool roundLeft = false}) {
      p.moveTo(left, b + 1.2);
      if (roundLeft) {
        p
          ..lineTo(left, t + 2.6)
          ..arcToPoint(Offset(left + 2.6, t), radius: r);
      } else {
        p.lineTo(left, t);
      }
      p
        ..lineTo(right - 2.6, t)
        ..arcToPoint(Offset(right, t + 2.6), radius: r)
        ..lineTo(right, b + 1.2);
    }

    final p = Path()
      // B
      ..moveTo(93.6, b)
      ..lineTo(93.6, t)
      ..lineTo(97.2, t)
      ..arcToPoint(const Offset(97.2, 84.5), radius: const Radius.circular(1.95))
      ..arcToPoint(const Offset(97.2, b), radius: const Radius.circular(2.05))
      ..close()
      ..moveTo(93.6, 84.5)
      ..lineTo(97.2, 84.5)
      // I
      ..moveTo(102.2, t - 1.2)
      ..lineTo(102.2, b + 1.2)
      // T
      ..moveTo(104.6, t)
      ..lineTo(112.2, t)
      ..moveTo(108.4, t)
      ..lineTo(108.4, b + 1.2);
    arch(p, 114.7, 122.7);
    p
      ..moveTo(118.7, t)
      ..lineTo(118.7, b + 1.2);
    arch(p, 126.2, 131.8, roundLeft: true);
    p
      ..moveTo(126.2, 85.6)
      ..lineTo(131.8, 85.6);
    arch(p, 135.3, 141.3);
    return p.shift(const Offset(-2.4, 0));
  }();

  static final Paint _pcbPaint = _fill(_Ink.pcb), _bandPaint = _fill(_Ink.band);
  static final Paint _tracePaint = _line(_Ink.trace, 0.45);
  static final Paint _hatchPaint = _line(_Ink.trace.withValues(alpha: 0.55), 0.3);
  static final Paint _silver = _fill(_Ink.silver);
  static final Paint _silverBold = _line(_Ink.silver, 2.4);
  static final Paint _silverThick = _line(_Ink.silver, 1.3);
  static final Paint _silverThin = _line(_Ink.silver, 0.6);
  static final Paint _knobRing = _line(_Ink.silver, 1.7);
  static final Paint _knobMark = _line(_Ink.pcb, 0.7);
  static final Paint _case = _fill(_Ink.speaker), _cone = _fill(_Ink.cone), _dome = _fill(const Color(0xFF0A0A0A));
  static final Paint _rim = _line(_Ink.rim, 2.6), _edge = _line(_Ink.shine, 0.5);
  static final Paint _gloss = _fill(_Ink.shine);
  static final Paint _hole = _fill(_Ink.band);
  static final Paint _wire = _line(_Ink.wire, 1, cap: StrokeCap.round);
  static final Paint _unlit = _fill(AppColors.surface2), _strip = _fill(const Color(0xFF14261B));
  static final Paint _cassette = _fill(_Ink.cassette), _cassetteLine = _line(_Ink.cassetteLine, 0.6);
  static final Paint _window = _fill(_Ink.speaker), _label = _fill(AppColors.text);
  static final Paint _writing = _line(const Color(0xFFB9B5AA), 0.5);

  static TextPainter _word(String text) => TextPainter(
        text: TextSpan(
            text: text,
            style: const TextStyle(fontFamily: 'JetBrains Mono', fontSize: 3.6, height: 1, color: _Ink.silver)),
        textDirection: TextDirection.ltr,
      )..layout();
  static final TextPainter _pwn = _word('PWN'), _leet = _word('L33T');

  void _speaker(Canvas canvas, double left) {
    final x = left + 23.5;
    canvas.drawRRect(_box(left, 36, left + 47, 139.5, 5), _case);
    if (!compact) {
      canvas.drawRRect(_box(left, 36, left + 47, 139.5, 5).deflate(0.25), _edge);
      for (final corner in <Offset>[
        Offset(left + 4, 40), Offset(left + 43, 40), Offset(left + 4, 135.5), Offset(left + 43, 135.5),
      ]) {
        canvas.drawCircle(corner, 1.9, _hole);
      }
    }
    for (final (y, dome) in const <(double, bool)>[(65.5, true), (111, false)]) {
      final center = Offset(x, y);
      canvas
        ..drawCircle(center, 18, _cone)
        ..drawCircle(center, 18, _rim)
        ..drawCircle(center, dome ? 9.6 : 13, dome ? _dome : _edge);
      if (dome && !compact) {
        canvas.drawOval(Rect.fromCenter(center: center.translate(-2.4, -3.2), width: 4.4, height: 2.6), _gloss);
      }
    }
  }

  void _knob(Canvas canvas, Offset center, double mark, TextPainter word) {
    canvas
      ..drawCircle(center, 5, _silver)
      ..drawLine(center + Offset.fromDirection(mark, 2.2), center + Offset.fromDirection(mark, 4.8), _knobMark);
    if (compact) return;
    canvas.drawArc(Rect.fromCircle(center: center, radius: 9), math.pi * 0.78, math.pi * 1.44, false, _knobRing);
    word.paint(canvas, center + Offset(-word.width / 2, 6.6));
  }

  @override
  void paint(Canvas canvas, Size size) {
    canvas
      ..drawPath(_pcb, _pcbPaint)
      ..drawRect(_band, _bandPaint);
    if (!compact) {
      canvas
        ..save()
        ..clipRect(_band)
        ..drawPath(_hatch, _hatchPaint)
        ..restore()
        ..drawPath(_traces, _tracePaint);
    }
    // The sticks' own boards, and the pixels while they are off
    for (final x in const <double>[1.4, 221]) {
      canvas.drawRRect(_box(x, 55.5, x + 7.6, 113.5, 1.5), _strip);
    }
    for (final (_, rect) in _leds) {
      canvas.drawRRect(RRect.fromRectAndRadius(rect, const Radius.circular(1.5)), _unlit);
    }
    if (!compact) {
      canvas
        ..drawArc(const Rect.fromLTRB(5, 31, 23, 47), math.pi * 1.02, math.pi * 0.96, false, _wire)
        ..drawArc(const Rect.fromLTRB(207, 31, 225, 47), math.pi * 1.02, math.pi * 0.96, false, _wire);
    }
    _speaker(canvas, 10.5);
    _speaker(canvas, 172.5);

    canvas
      ..save()
      ..translate(-1, 0)
      ..drawPath(_fonyThick, _silverThick)
      ..drawPath(_fonyThin, _silverThin)
      ..drawPath(_fonyO, _silver)
      ..restore()
      ..drawPath(_bitman, _silverBold);
    _knob(canvas, const Offset(75.5, 81), -math.pi * 0.52, _pwn);
    _knob(canvas, const Offset(154.5, 81), math.pi * 0.17, _leet);

    // The cassette, a board of its own
    canvas.drawRRect(_box(83, 93.8, 147, 135, 2.4), _cassette);
    if (!compact) {
      canvas.drawPath(
          Path()..addPolygon(const <Offset>[Offset(93, 93.8), Offset(96, 101.6), Offset(134, 101.6), Offset(137, 93.8)], false),
          _cassetteLine);
      for (final x in const <double>[99.5, 130.5]) {
        canvas.drawCircle(Offset(x, 97.4), 1.3, _bandPaint);
      }
    }
    canvas
      ..drawRRect(_box(86, 104.4, 144, 124.4, 1.5), _window)
      ..drawRRect(_box(86, 126.6, 144, 132.8, 0.8), _label);
    if (!compact) {
      canvas
        ..drawLine(const Offset(89, 128.7), const Offset(141, 128.7), _writing)
        ..drawLine(const Offset(89, 130.8), const Offset(141, 130.8), _writing);
    }
  }

  @override
  bool shouldRepaint(_BoardPainter old) => old.compact != compact;
}

/// The two reels, and the lamps around them that the badge lights in three groups, one after another (BI3).
class _ReelsPainter extends CustomPainter {
  _ReelsPainter(this.turn, {required this.playing, required this.compact}) : super(repaint: turn);

  final Animation<double> turn;
  final bool playing;
  final bool compact;

  static const List<Offset> _centers = <Offset>[Offset(101, 114.4), Offset(129, 114.4)];
  static final Path _hub = () {
    final p = Path()..addOval(Rect.fromCircle(center: Offset.zero, radius: 1.3));
    for (var i = 0; i < 6; i++) {
      final a = i * math.pi / 3;
      p
        ..moveTo(2.2 * math.cos(a), 2.2 * math.sin(a))
        ..lineTo(4 * math.cos(a), 4 * math.sin(a));
    }
    return p;
  }();
  static final RRect _lamp = RRect.fromRectAndRadius(
      Rect.fromCenter(center: const Offset(0, -8.3), width: 4.6, height: 2.2), const Radius.circular(0.5));

  static final Paint _ring = _line(_Ink.cassette, 1.3);
  static final Paint _teeth = _line(_Ink.silver, 1, cap: StrokeCap.round);
  static final Paint _off = _fill(_Ink.lamp), _on = _fill(_Ink.lampOn);

  @override
  void paint(Canvas canvas, Size size) {
    // The firmware steps every 150 ms: 24 steps in one turn of the controller.
    final step = (turn.value * 24).floor() % 3;
    for (final center in _centers) {
      canvas
        ..save()
        ..translate(center.dx, center.dy)
        ..drawCircle(Offset.zero, 5.6, _ring);
      if (!compact) {
        for (var i = 0; i < 6; i++) {
          canvas
            ..save()
            ..rotate(i * math.pi / 3 + math.pi / 6)
            ..drawRRect(_lamp, playing && i % 3 == step ? _on : _off)
            ..restore();
        }
      }
      canvas
        ..rotate(turn.value * 2 * math.pi)
        ..drawPath(_hub, _teeth)
        ..restore();
    }
  }

  @override
  bool shouldRepaint(_ReelsPainter old) => old.turn != turn || old.playing != playing || old.compact != compact;
}

/// The six touch pads in their real order: Play, Rwd, Fwd, Vol-, Vol+, Mute (BI4).
class _PadsPainter extends CustomPainter {
  _PadsPainter(this.pulse,
      {required this.touched, required this.highlight, required this.selected, required this.still})
      : super(repaint: pulse);

  final Animation<double> pulse;
  final List<bool> touched;
  final int? highlight;
  final int? selected;
  final bool still;

  static const double _radius = 5.6;

  /// Symbols around 0,0, filled and drawn ones.
  static final List<(Path, Path)> _symbols = () {
    Path fill(List<List<Offset>> polygons) {
      final p = Path();
      for (final polygon in polygons) {
        p.addPolygon(polygon, true);
      }
      return p;
    }

    Path lines(List<(Offset, Offset)> segments) {
      final p = Path();
      for (final (a, b) in segments) {
        p
          ..moveTo(a.dx, a.dy)
          ..lineTo(b.dx, b.dy);
      }
      return p;
    }

    List<Offset> right(double x) => <Offset>[Offset(x, -2), Offset(x, 2), Offset(x + 2.6, 0)];
    List<Offset> left(double x) => <Offset>[Offset(x, -2), Offset(x, 2), Offset(x - 2.6, 0)];
    const speaker = <Offset>[
      Offset(-3.2, -0.9), Offset(-2.1, -0.9), Offset(-0.4, -2.3), Offset(-0.4, 2.3), Offset(-2.1, 0.9), Offset(-3.2, 0.9),
    ];
    return <(Path, Path)>[
      (fill(const <List<Offset>>[<Offset>[Offset(-2, -2.5), Offset(-2, 2.5), Offset(1.6, 0)]]),
          lines(const <(Offset, Offset)>[(Offset(2.2, -2.4), Offset(2.2, 2.4))])),
      (fill(<List<Offset>>[left(-0.2), left(2.6)]), Path()),
      (fill(<List<Offset>>[right(-2.6), right(0.2)]), Path()),
      (fill(const <List<Offset>>[speaker]), lines(const <(Offset, Offset)>[(Offset(1, 0), Offset(3.4, 0))])),
      (fill(const <List<Offset>>[speaker]),
          lines(const <(Offset, Offset)>[(Offset(1, 0), Offset(3.4, 0)), (Offset(2.2, -1.2), Offset(2.2, 1.2))])),
      (fill(const <List<Offset>>[speaker]),
          lines(const <(Offset, Offset)>[(Offset(1, -1.2), Offset(3.4, 1.2)), (Offset(3.4, -1.2), Offset(1, 1.2))])),
    ];
  }();

  static final Paint _base = _fill(_Ink.band), _ring = _line(_Ink.print, 0.7);
  static final Paint _symbolFill = _fill(_Ink.print), _symbolLine = _line(_Ink.print, 0.8);
  static final Paint _lit = _fill(AppColors.accent), _litRing = _line(AppColors.accent, 1);
  static final Paint _inkFill = _fill(AppColors.ink), _inkLine = _line(AppColors.ink, 0.8);
  static final Paint _touch = _fill(AppColors.text), _touchGlow = _fill(AppColors.text.withValues(alpha: 0.3));
  final Paint _halo = Paint();

  @override
  void paint(Canvas canvas, Size size) {
    for (var i = 0; i < padCount; i++) {
      final center = BadgeIllustration.padCenter(i);
      final active = touched[i], next = highlight == i, chosen = selected == i, lit = next || chosen;
      if (next) {
        // A ring runs outward and fades; without motion it stands still.
        final t = still ? 0.45 : pulse.value;
        canvas.drawCircle(
            center, _radius + 1 + 8 * t, _halo..color = AppColors.accent.withValues(alpha: 0.5 * (1 - t)));
      }
      if (active) canvas.drawCircle(center, _radius + 3, _touchGlow);
      if (chosen) canvas.drawCircle(center, _radius + 1.9, _litRing);
      canvas
        ..drawCircle(center, _radius, active ? _touch : (lit ? _lit : _base))
        ..drawCircle(center, _radius, lit ? _litRing : _ring)
        ..save()
        ..translate(center.dx, center.dy)
        ..drawPath(_symbols[i].$1, active || lit ? _inkFill : _symbolFill)
        ..drawPath(_symbols[i].$2, active || lit ? _inkLine : _symbolLine)
        ..restore();
    }
  }

  @override
  bool shouldRepaint(_PadsPainter old) {
    if (old.pulse != pulse || old.highlight != highlight || old.selected != selected || old.still != still) return true;
    for (var i = 0; i < padCount; i++) {
      if (old.touched[i] != touched[i]) return true;
    }
    return false;
  }
}

/// All lights pulse blue, as on the badge while its pairing window is open (SPEC.md, `drawPairing`).
class PairingLedSource implements LedFrameSource {
  const PairingLedSource({this.still = false});

  /// Reduce motion: evenly lit.
  final bool still;

  static final List<MeterFrame> _frames = <MeterFrame>[
    for (var k = 0; k <= 120; k++) MeterFrame(List<int>.filled(ledCount, k)),
  ];

  @override
  MeterFrame frameAt(int ms) {
    if (still) return _frames[120];
    final phase = ms % 1000;
    final d = phase <= 500 ? phase : 1000 - phase;
    return _frames[10 + d * 110 ~/ 500];
  }
}
