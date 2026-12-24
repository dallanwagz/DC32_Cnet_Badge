/// The sliders of the design: the control-centre style [FillSlider], the thin [LineSlider], and [ColorSlider], which
/// shows the colors it chooses from.
library;

import 'dart:async';

import 'package:flutter/foundation.dart' show listEquals;
import 'package:flutter/gestures.dart';
import 'package:flutter/services.dart';
import 'package:material_ui/material_ui.dart';

import '../protocol.dart';
import 'tokens.dart';

/// Shared behaviour: a drag moves the value from where it was (it never jumps to the finger), a tap sets it, the ends
/// give a light impact, and screen readers can step it (SPEC-APP U10).
class _ValueDrag extends StatefulWidget {
  const _ValueDrag({
    required this.label,
    required this.value,
    required this.limits,
    required this.valueText,
    required this.onChanged,
    required this.onEnd,
    required this.child,
    this.inset = 0,
  });

  final String label;
  final int value;
  final FieldLimits limits;
  final String Function(int) valueText;
  final ValueChanged<int> onChanged;
  final ValueChanged<int> onEnd;
  final Widget child;

  /// Space at both ends that the value does not cover.
  final double inset;

  @override
  State<_ValueDrag> createState() => _ValueDragState();
}

class _ValueDragState extends State<_ValueDrag> {
  /// Unrounded position of the drag, 0..1.
  double _at = 0;
  late int _sent = widget.value;
  bool _dragging = false;

  /// Taken away under the finger (a second finger on a tab): the value still ends, once building is over. A cancelled
  /// touch needs nothing extra: after a drag has started, Flutter reports it as onHorizontalDragEnd.
  @override
  void dispose() {
    if (_dragging) {
      final (end, value) = (widget.onEnd, _sent);
      scheduleMicrotask(() => end(value));
    }
    super.dispose();
  }

  int get _min => widget.limits.min;
  int get _max => widget.limits.max;
  double _fraction(int v) => ((v - _min) / (_max - _min)).clamp(0.0, 1.0);

  void _move(double at) {
    _at = at.clamp(0.0, 1.0);
    final v = (_min + _at * (_max - _min)).round();
    if (v == _sent) return;
    _sent = v;
    if (v == _min || v == _max) HapticFeedback.lightImpact();
    widget.onChanged(v);
  }

  void _step(int direction) {
    final step = ((_max - _min) / 20).ceil();
    final v = (widget.value + direction * step).clamp(_min, _max);
    if (v == widget.value) return;
    widget.onChanged(v);
    widget.onEnd(v);
  }

  String _text(int v) => widget.valueText(v.clamp(_min, _max));

  @override
  Widget build(BuildContext context) => LayoutBuilder(builder: (context, box) {
        final width = box.maxWidth - 2 * widget.inset;
        final step = ((_max - _min) / 20).ceil();
        return Semantics(
          container: true,
          slider: true,
          label: widget.label,
          value: _text(widget.value),
          increasedValue: _text(widget.value + step),
          decreasedValue: _text(widget.value - step),
          onIncrease: () => _step(1),
          onDecrease: () => _step(-1),
          excludeSemantics: true,
          child: GestureDetector(
            behavior: HitTestBehavior.opaque,
            excludeFromSemantics: true,
            dragStartBehavior: DragStartBehavior.down,
            onHorizontalDragStart: (_) {
              _dragging = true;
              _sent = widget.value;
              _at = _fraction(widget.value);
            },
            onHorizontalDragUpdate: (d) => _move(_at + d.delta.dx / width),
            onHorizontalDragEnd: (_) {
              _dragging = false;
              widget.onEnd(_sent);
            },
            onTapUp: (d) {
              _sent = widget.value;
              _move((d.localPosition.dx - widget.inset) / width);
              if (_sent != widget.value) widget.onEnd(_sent);
            },
            child: widget.child,
          ),
        );
      });
}

double _fractionOf(int value, FieldLimits l) => ((value - l.min) / (l.max - l.min)).clamp(0.0, 1.0);

/// 64 high, the fill is the value.
class FillSlider extends StatelessWidget {
  const FillSlider({
    super.key,
    required this.label,
    required this.value,
    required this.limits,
    required this.valueText,
    required this.onChanged,
    required this.onEnd,
    this.fill = AppColors.text,
    this.onFill = AppColors.ink,
  });

  final String label;
  final int value;
  final FieldLimits limits;
  final String Function(int) valueText;
  final ValueChanged<int> onChanged;
  final ValueChanged<int> onEnd;
  final Color fill;

  /// Text colour where the fill is behind it.
  final Color onFill;

  Widget _content(Color color) => Padding(
        padding: const EdgeInsets.symmetric(horizontal: 20),
        child: Row(children: <Widget>[
          Expanded(
            child: Text(label,
                maxLines: 1,
                overflow: TextOverflow.ellipsis,
                style: AppText.label.copyWith(fontWeight: FontWeight.w600, color: color)),
          ),
          Text(valueText(value), style: AppText.readout.copyWith(color: color)),
        ]),
      );

  @override
  Widget build(BuildContext context) => _ValueDrag(
        label: label,
        value: value,
        limits: limits,
        valueText: valueText,
        onChanged: onChanged,
        onEnd: onEnd,
        child: ClipRRect(
          borderRadius: BorderRadius.circular(20),
          child: SizedBox(
            height: 64,
            child: ColoredBox(
              color: AppColors.surface,
              child: Stack(fit: StackFit.expand, children: <Widget>[
                _content(AppColors.text),
                ClipRect(
                  clipper: _LeftClip(_fractionOf(value, limits)),
                  child: ColoredBox(color: fill, child: _content(onFill)),
                ),
              ]),
            ),
          ),
        ),
      );
}

class _LeftClip extends CustomClipper<Rect> {
  const _LeftClip(this.fraction);

  final double fraction;

  @override
  Rect getClip(Size size) => Rect.fromLTWH(0, 0, size.width * fraction, size.height);

  @override
  bool shouldReclip(_LeftClip old) => old.fraction != fraction;
}

/// 6 px track, 22 px thumb, the label and a human-readable value above.
class LineSlider extends StatelessWidget {
  const LineSlider({
    super.key,
    required this.label,
    required this.value,
    required this.limits,
    required this.valueText,
    required this.onChanged,
    required this.onEnd,
    this.description,
    this.divider = true,
  });

  final String label;
  final String? description;
  final int value;
  final FieldLimits limits;
  final String Function(int) valueText;
  final ValueChanged<int> onChanged;
  final ValueChanged<int> onEnd;
  final bool divider;

  @override
  Widget build(BuildContext context) => DecoratedBox(
        decoration: BoxDecoration(
          border: divider ? const Border(bottom: BorderSide(color: AppColors.line)) : null,
        ),
        child: _ValueDrag(
          label: label,
          value: value,
          limits: limits,
          valueText: valueText,
          onChanged: onChanged,
          onEnd: onEnd,
          inset: 11,
          child: Padding(
            padding: const EdgeInsets.only(top: 14, bottom: 6),
            child: Column(crossAxisAlignment: CrossAxisAlignment.stretch, children: <Widget>[
              Row(crossAxisAlignment: CrossAxisAlignment.start, children: <Widget>[
                Expanded(child: Text(label, style: AppText.label)),
                const SizedBox(width: 12),
                Text(valueText(value),
                    style: AppText.label.copyWith(fontWeight: FontWeight.w400, color: AppColors.muted)),
              ]),
              if (description != null)
                Padding(
                  padding: const EdgeInsets.only(top: 3),
                  child: Text(description!, style: AppText.secondary.copyWith(height: 18 / 14)),
                ),
              CustomPaint(size: const Size.fromHeight(38), painter: _LinePainter(_fractionOf(value, limits))),
            ]),
          ),
        ),
      );
}

class _LinePainter extends CustomPainter {
  const _LinePainter(this.fraction);

  final double fraction;

  @override
  void paint(Canvas canvas, Size size) {
    final y = size.height / 2;
    final x = 11 + (size.width - 22) * fraction;
    RRect bar(double to) => RRect.fromLTRBR(0, y - 3, to, y + 3, const Radius.circular(3));
    canvas.drawRRect(bar(size.width), Paint()..color = AppColors.surface2);
    canvas.drawRRect(bar(x), Paint()..color = AppColors.text);
    canvas.drawCircle(Offset(x, y), 11, Paint()..color = AppColors.text);
  }

  @override
  bool shouldRepaint(_LinePainter old) => old.fraction != fraction;
}

/// A [LineSlider] whose 24 px track shows the colors along it, with a thumb of the chosen one.
class ColorSlider extends StatelessWidget {
  const ColorSlider({
    super.key,
    required this.label,
    required this.value,
    required this.limits,
    required this.valueText,
    required this.track,
    required this.thumb,
    required this.onChanged,
    required this.onEnd,
  });

  final String label;
  final int value;
  final FieldLimits limits;
  final String Function(int) valueText;
  final List<Color> track;
  final Color thumb;
  final ValueChanged<int> onChanged;
  final ValueChanged<int> onEnd;

  @override
  Widget build(BuildContext context) => _ValueDrag(
        label: label,
        value: value,
        limits: limits,
        valueText: valueText,
        onChanged: onChanged,
        onEnd: onEnd,
        inset: 14,
        child: Padding(
          padding: const EdgeInsets.only(top: 14),
          child: Column(crossAxisAlignment: CrossAxisAlignment.stretch, children: <Widget>[
            Row(children: <Widget>[
              Expanded(child: Text(label, style: AppText.label)),
              const SizedBox(width: 12),
              Text(valueText(value),
                  style: AppText.label.copyWith(fontWeight: FontWeight.w400, color: AppColors.muted)),
            ]),
            CustomPaint(
                size: const Size.fromHeight(44), painter: _ColorPainter(_fractionOf(value, limits), track, thumb)),
          ]),
        ),
      );
}

class _ColorPainter extends CustomPainter {
  const _ColorPainter(this.fraction, this.track, this.thumb);

  final double fraction;
  final List<Color> track;
  final Color thumb;

  @override
  void paint(Canvas canvas, Size size) {
    final y = size.height / 2;
    final bar = RRect.fromLTRBR(0, y - 12, size.width, y + 12, const Radius.circular(12));
    canvas.drawRRect(
        bar,
        Paint()
          ..shader = LinearGradient(colors: track).createShader(Rect.fromLTRB(14, 0, size.width - 14, size.height)));
    // The dark end of a track stays visible on black
    canvas.drawRRect(
        bar,
        Paint()
          ..style = PaintingStyle.stroke
          ..color = AppColors.line);
    final at = Offset(14 + (size.width - 28) * fraction, y);
    canvas.drawCircle(at, 14, Paint()..color = AppColors.ink);
    canvas.drawCircle(at, 13, Paint()..color = AppColors.text);
    canvas.drawCircle(at, 10, Paint()..color = thumb);
  }

  @override
  bool shouldRepaint(_ColorPainter old) =>
      old.fraction != fraction || old.thumb != thumb || !listEquals(old.track, track);
}
