/// The app's icons, drawn from the paths of the design file (24 x 24 grid).
library;

import 'package:material_ui/material_ui.dart';

import 'tokens.dart';

enum AppIcon {
  rewind, play, pause, forward, minus, plus, volume, muted, live, studio, device, chevron, back, close, more, check, lock
}

class AppIconView extends StatelessWidget {
  const AppIconView(this.icon, {super.key, this.size = 24, this.color = AppColors.text, this.stroke = 2});

  final AppIcon icon;
  final double size;
  final Color color;
  final double stroke;

  @override
  Widget build(BuildContext context) => ExcludeSemantics(
        child: CustomPaint(size: Size.square(size), painter: _IconPainter(icon, color, stroke)),
      );
}

class _IconPainter extends CustomPainter {
  const _IconPainter(this.icon, this.color, this.stroke);

  final AppIcon icon;
  final Color color;
  final double stroke;

  @override
  void paint(Canvas canvas, Size size) {
    canvas.scale(size.width / 24, size.height / 24);
    final fill = Paint()..color = color;
    final line = Paint()
      ..color = color
      ..style = PaintingStyle.stroke
      ..strokeWidth = stroke
      ..strokeCap = StrokeCap.round
      ..strokeJoin = StrokeJoin.round;
    void seg(double x1, double y1, double x2, double y2) => canvas.drawLine(Offset(x1, y1), Offset(x2, y2), line);
    void poly(List<double> p, {bool filled = false, bool close = false}) {
      final path = Path()..moveTo(p[0], p[1]);
      for (var i = 2; i < p.length; i += 2) {
        path.lineTo(p[i], p[i + 1]);
      }
      if (close || filled) path.close();
      canvas.drawPath(path, filled ? fill : line);
    }

    switch (icon) {
      case AppIcon.rewind:
        poly(const [11, 6, 11, 18, 3, 12], filled: true);
        poly(const [21, 6, 21, 18, 13, 12], filled: true);
      case AppIcon.play:
        poly(const [7, 4, 7, 20, 20, 12], filled: true);
      case AppIcon.pause:
        canvas.drawRRect(RRect.fromLTRBR(6, 4, 10, 20, const Radius.circular(1)), fill);
        canvas.drawRRect(RRect.fromLTRBR(14, 4, 18, 20, const Radius.circular(1)), fill);
      case AppIcon.forward:
        poly(const [13, 6, 13, 18, 21, 12], filled: true);
        poly(const [3, 6, 3, 18, 11, 12], filled: true);
      case AppIcon.minus:
        seg(5, 12, 19, 12);
      case AppIcon.plus:
        seg(5, 12, 19, 12);
        seg(12, 5, 12, 19);
      case AppIcon.volume || AppIcon.muted:
        poly(const [11, 5, 6, 9, 3, 9, 3, 15, 6, 15, 11, 19], close: true);
        if (icon == AppIcon.muted) {
          seg(16, 9.5, 21, 14.5);
          seg(21, 9.5, 16, 14.5);
        } else {
          canvas.drawPath(
              Path()..moveTo(16, 9)..arcToPoint(const Offset(16, 15), radius: const Radius.circular(4)), line);
          canvas.drawPath(
              Path()..moveTo(19, 6)..arcToPoint(const Offset(19, 18), radius: const Radius.circular(8)), line);
        }
      case AppIcon.live:
        seg(5, 20, 5, 14);
        seg(10, 20, 10, 9);
        seg(15, 20, 15, 4);
        seg(20, 20, 20, 11);
      case AppIcon.studio:
        canvas.drawCircle(const Offset(12, 12), 4, line);
        seg(12, 3, 12, 5);
        seg(12, 19, 12, 21);
        seg(3, 12, 5, 12);
        seg(19, 12, 21, 12);
        seg(5.6, 5.6, 7, 7);
        seg(17, 17, 18.4, 18.4);
        seg(5.6, 18.4, 7, 17);
        seg(17, 7, 18.4, 5.6);
      case AppIcon.device:
        canvas.drawRRect(RRect.fromLTRBR(6, 3, 18, 21, const Radius.circular(3)), line);
        canvas.drawCircle(const Offset(12, 14), 2.5, line);
        seg(12, 7, 12.01, 7);
      case AppIcon.chevron:
        poly(const [9, 6, 15, 12, 9, 18]);
      case AppIcon.back:
        poly(const [15, 6, 9, 12, 15, 18]);
      case AppIcon.close:
        seg(6, 6, 18, 18);
        seg(18, 6, 6, 18);
      case AppIcon.more:
        for (final x in const [5.0, 12.0, 19.0]) {
          canvas.drawCircle(Offset(x, 12), 1.8, fill);
        }
      case AppIcon.check:
        poly(const [5, 12.5, 10, 17.5, 19, 7]);
      case AppIcon.lock:
        canvas.drawRRect(RRect.fromLTRBR(5, 11, 19, 20, const Radius.circular(2)), line);
        canvas.drawPath(
            Path()
              ..moveTo(8, 11)
              ..lineTo(8, 8)
              ..arcToPoint(const Offset(16, 8), radius: const Radius.circular(4))
              ..lineTo(16, 11),
            line);
    }
  }

  @override
  bool shouldRepaint(_IconPainter old) => old.icon != icon || old.color != color || old.stroke != stroke;
}
