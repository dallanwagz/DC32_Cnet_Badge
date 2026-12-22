import 'package:flutter_test/flutter_test.dart';

import 'package:fony_bitman/protocol.dart';
import 'package:fony_bitman/ui/led_frame.dart';
import 'package:fony_bitman/ui/led_preview.dart';
import 'package:fony_bitman/ui/led_views.dart';
import 'package:fony_bitman/ui/tokens.dart';
import 'package:material_ui/material_ui.dart';

int _sum(int c) => MeterFrame.r(c) + MeterFrame.g(c) + MeterFrame.b(c);

/// Frames every [every] ms for [ms].
List<MeterFrame> _play(PreviewLedSource p, {int ms = 8000, int every = 20}) =>
    <MeterFrame>[for (var t = 0; t <= ms; t += every) p.frameAt(t)];

/// Lit pixels counted from the bottom of the meter, which is index 7.
int _bar(MeterFrame f) {
  var n = 0;
  while (n < ledCount && f.pixels[ledCount - 1 - n] != 0) {
    n++;
  }
  return n;
}

void main() {
  final looks = <String, PreviewLedSource Function()>{
    for (var m = 0; m < modeCount; m++) 'mode $m': () => PreviewLedSource(settings: BadgeSettings(mode: m)),
    for (var a = 0; a <= idleCycleAll; a++)
      'idle $a': () => PreviewLedSource(settings: BadgeSettings(idleAnim: a), kind: PreviewKind.idle),
  };

  looks.forEach((name, make) {
    test('$name: within the power cap (L4), moving, and the same at any frame rate (L3, M10)', () {
      final slow = _play(make());
      final fast = make();
      final at20 = <MeterFrame>[];
      for (var t = 0; t <= 8000; t += 4) {
        final f = fast.frameAt(t);
        if (t % 20 == 0) at20.add(f);
      }
      expect(at20, slow);
      expect(slow.toSet().length, greaterThan(5));
      for (final f in slow) {
        expect(f.pixels.every((p) => _sum(p) <= 255), isTrue);
      }
    });

    test('$name: brightness scales every channel (M11)', () {
      final full = _play(make());
      final p = make()..settings = (make().settings..brightness = 51);
      final dim = _play(p);
      for (var i = 0; i < full.length; i++) {
        for (var px = 0; px < ledCount; px++) {
          expect(MeterFrame.r(dim[i].pixels[px]), MeterFrame.r(full[i].pixels[px]) * 51 ~/ 255);
        }
      }
    });
  });

  test('gradient grows from the bottom, green to red, without gaps except the peak dot (L1, M11)', () {
    var sawPeak = false;
    for (final f in _play(PreviewLedSource(settings: BadgeSettings()))) {
      final n = _bar(f);
      final above = <int>[for (var i = 0; i < ledCount - n; i++) if (f.pixels[i] != 0) f.pixels[i]];
      expect(above.length, lessThanOrEqualTo(1));
      if (above.isNotEmpty) {
        sawPeak = true;
        expect(above.single, 0x555555);
      }
      if (n > 1) expect(f.pixels[ledCount - 1], 0x00FF00);
    }
    expect(sawPeak, isTrue);
  });

  test('a slower fall never shows a lower bar (M11)', () {
    final slow = _play(PreviewLedSource(settings: BadgeSettings(mode: 1, fallPxPerS: 5)));
    final fast = _play(PreviewLedSource(settings: BadgeSettings(mode: 1, fallPxPerS: 100)));
    var higher = 0;
    for (var i = 0; i < slow.length; i++) {
      expect(_bar(slow[i]), greaterThanOrEqualTo(_bar(fast[i])));
      if (_bar(slow[i]) > _bar(fast[i])) higher++;
    }
    expect(higher, greaterThan(20));
  });

  test('classic uses one color per frame', () {
    for (final f in _play(PreviewLedSource(settings: BadgeSettings(mode: 1)))) {
      expect(f.pixels.where((p) => p != 0).toSet().length, lessThanOrEqualTo(1));
    }
  });

  test('a higher beat ratio never gives more comets', () {
    int launches(int ratio) {
      final frames = _play(PreviewLedSource(settings: BadgeSettings(mode: 3, beatRatioX10: ratio)), ms: 16000);
      var n = 0;
      for (var i = 1; i < frames.length; i++) {
        // A new comet is a pixel of full strength arriving at the bottom.
        if (_sum(frames[i].pixels[7]) >= 250 && _sum(frames[i - 1].pixels[7]) < 250) n++;
      }
      return n;
    }

    final counts = <int>[for (final r in const <int>[11, 15, 25, 40]) launches(r)];
    expect(counts.first, greaterThan(10));
    for (var i = 1; i < counts.length; i++) {
      expect(counts[i], lessThanOrEqualTo(counts[i - 1]));
    }
    expect(counts.last, lessThan(counts.first));
  });

  test('bass pulse is one color per frame; mirror is symmetric and reaches both ends (M13)', () {
    for (final f in _play(PreviewLedSource(settings: BadgeSettings(mode: 5)))) {
      expect(f.pixels.toSet(), hasLength(1));
    }
    var full = false;
    for (final f in _play(PreviewLedSource(settings: BadgeSettings(mode: 6)))) {
      expect(f.pixels.reversed, f.pixels);
      full = full || _sum(f.pixels[0]) > 100;
    }
    expect(full, isTrue);
  });

  test('the scanner visits both ends', () {
    final heads = <int>{
      for (final f in _play(PreviewLedSource(settings: BadgeSettings(idleAnim: 3), kind: PreviewKind.idle)))
        List<int>.generate(ledCount, (i) => i).reduce((a, b) => _sum(f.pixels[b]) > _sum(f.pixels[a]) ? b : a),
    };
    expect(heads, containsAll(<int>[0, 7]));
  });

  test('Cycle all moves on after the chosen minutes, only while idle is shown', () {
    final p = PreviewLedSource(settings: BadgeSettings(idleCycleMin: 1), kind: PreviewKind.idle, warmUpMs: 0);
    p.frameAt(0);
    for (var t = 0; t <= 59000; t += 1000) {
      p.frameAt(t);
    }
    expect(p.shownIdle, 0);
    p.frameAt(60000);
    expect(p.shownIdle, 1);
    p.kind = PreviewKind.music;
    for (var t = 61000; t <= 200000; t += 1000) {
      p.frameAt(t);
    }
    expect(p.shownIdle, 1);
  });

  test('time never runs backwards, and a long gap is skipped cheaply (L3)', () {
    final p = PreviewLedSource(settings: BadgeSettings());
    final now = p.frameAt(5000);
    expect(p.frameAt(1000), now);
    final a = PreviewLedSource(settings: BadgeSettings())..frameAt(0);
    final b = PreviewLedSource(settings: BadgeSettings())..frameAt(0);
    expect(a.frameAt(3600000), b.frameAt(1000));
  });

  test('an unchanged picture is the same frame object (L8)', () {
    final p = PreviewLedSource(settings: BadgeSettings(mode: 1, fallPxPerS: 5));
    final frames = _play(p, every: 10);
    for (var i = 1; i < frames.length; i++) {
      expect(identical(frames[i], frames[i - 1]), frames[i] == frames[i - 1]);
    }
  });

  group('screen color (L9)', () {
    int scale(int c, int k) =>
        (MeterFrame.r(c) * k ~/ 255) << 16 | (MeterFrame.g(c) * k ~/ 255) << 8 | MeterFrame.b(c) * k ~/ 255;

    test('unlit is exactly surface2', () => expect(ledDisplayColor(0), (color: AppColors.surface2, intensity: 0)));

    test('hue and saturation are kept, and a lit pixel is never dark', () {
      for (final full in const <int>[0xFF0000, 0x00FF00, 0x0000FF, 0xB64900, 0x6D9200, 0x555555, 0x800080]) {
        for (final k in const <int>[255, 128, 64, 32]) {
          final rgb = scale(full, k);
          final led = HSVColor.fromColor(Color(0xFF000000 | rgb));
          final shown = HSVColor.fromColor(ledDisplayColor(rgb).color);
          expect(shown.saturation, closeTo(led.saturation, 0.01));
          if (led.saturation > 0) expect(shown.hue, closeTo(led.hue, 1));
          expect(shown.value, greaterThan(0.7), reason: '$k of ${full.toRadixString(16)}');
        }
      }
    });

    test('more power never looks dimmer, and halving it can be seen', () {
      double value(int k) => HSVColor.fromColor(ledDisplayColor(k << 8).color).value;
      for (var k = 1; k <= 255; k++) {
        expect(value(k), greaterThanOrEqualTo(value(k - 1)));
      }
      expect(value(255), 1);
      expect(value(255) - value(128), greaterThan(0.08));
      expect(value(128) - value(32), greaterThan(0.1));
    });
  });
}
