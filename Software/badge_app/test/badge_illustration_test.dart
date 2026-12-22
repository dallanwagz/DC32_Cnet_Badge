// The badge as a picture, and what it shows on each screen (SPEC-APP BI1..BI9).
import 'dart:ui' as ui;

import 'package:flutter/rendering.dart';
import 'package:flutter_test/flutter_test.dart';
import 'package:material_ui/material_ui.dart';

import 'package:fony_bitman/app/store.dart';
import 'package:fony_bitman/badge_link.dart';
import 'package:fony_bitman/protocol.dart';
import 'package:fony_bitman/ui/badge_illustration.dart';
import 'package:fony_bitman/ui/components.dart';
import 'package:fony_bitman/ui/led_frame.dart';
import 'package:fony_bitman/ui/led_views.dart';
import 'package:fony_bitman/ui/tokens.dart';

import 'support.dart';

FakeBadgeLink _link([BadgeStatus? now]) =>
    FakeBadgeLink(badges: const <FoundBadge>[badgeA], status: now ?? status());

BadgeIllustration _badge(WidgetTester tester) =>
    tester.widget<BadgeIllustration>(find.byType(BadgeIllustration));

PadReadings _pads(List<int> touched) => PadReadings(
      raw: List<int>.generate(padCount, (i) => touched.contains(i) ? 10 : 60),
      pressed: List<bool>.generate(padCount, touched.contains),
      mask: touched.fold(0, (m, i) => m | 1 << i),
    );

class _Frame implements LedFrameSource {
  const _Frame(this.frame);

  final MeterFrame frame;

  @override
  MeterFrame frameAt(int ms) => frame;
}

/// The picture at 4 pixels per board millimetre; returns the color at a board position.
Future<Color Function(double x, double y)> _paint(WidgetTester tester, BadgeIllustration badge) async {
  final key = GlobalKey();
  tester.view.devicePixelRatio = 1;
  tester.view.physicalSize = const Size(920, 560);
  addTearDown(tester.view.reset);
  await tester.pumpWidget(MediaQuery(
    data: const MediaQueryData(disableAnimations: true), // no glow: the exact colors
    child: Directionality(textDirection: TextDirection.ltr, child: RepaintBoundary(key: key, child: badge)),
  ));
  final bytes = await tester.runAsync(() async {
    final image = await (key.currentContext!.findRenderObject()! as RenderRepaintBoundary).toImage();
    return image.toByteData(format: ui.ImageByteFormat.rawStraightRgba);
  });
  return (x, y) {
    final at = ((y * 4).round() * 920 + (x * 4).round()) * 4;
    return Color.fromARGB(bytes!.getUint8(at + 3), bytes.getUint8(at), bytes.getUint8(at + 1), bytes.getUint8(at + 2));
  };
}

Matcher _near(Color c) => predicate<Color>(
    (x) => (x.r - c.r).abs() < 0.02 && (x.g - c.g).abs() < 0.02 && (x.b - c.b).abs() < 0.02, 'about $c');

void main() {
  group('The picture', () {
    testWidgets('both sticks show the same pixels, pixel 0 at the top; the handle is open (BI1, BI2)', (tester) async {
      final frame = MeterFrame(<int>[0xFF0000, 0x00FF00, 0x0000FF, 0x808000, 0x008080, 0x800080, 0x101010, 0]);
      final at = await _paint(tester, BadgeIllustration(semanticLabel: 'x', leds: _Frame(frame)));
      for (var i = 0; i < ledCount; i++) {
        for (final x in const <double>[5.2, 224.8]) {
          expect(at(x, 60 + i * 7.0), _near(ledDisplayColor(frame.pixels[i]).color), reason: 'pixel $i at $x');
        }
      }
      expect(at(115, 25).a, 0, reason: 'through the grip');
      expect(at(115, 6), _near(const Color(0xFF23683B)));
      expect(at(20, 20).a, 0, reason: 'beside the handle');
    });

    testWidgets('without a source the pixels are unlit', (tester) async {
      final at = await _paint(tester, const BadgeIllustration(semanticLabel: 'x'));
      expect(at(5.2, 60), _near(AppColors.surface2));
    });

    testWidgets('touched pads and the one to use next, from left to right (BI4)', (tester) async {
      final at = await _paint(
          tester,
          const BadgeIllustration(
              semanticLabel: 'x', touched: <bool>[false, true, false, false, false, true], highlight: 3));
      for (var i = 0; i < padCount; i++) {
        final p = BadgeIllustration.padCenter(i).translate(0, 4.2); // below the symbol
        expect(
            at(p.dx, p.dy),
            _near(switch (i) {
              1 || 5 => AppColors.text,
              3 => AppColors.accent,
              _ => const Color(0xFF1D5731),
            }),
            reason: 'pad $i');
        if (i > 0) expect(p.dx, greaterThan(BadgeIllustration.padCenter(i - 1).dx));
      }
    });

    testWidgets('moves only when there is something to move, and never with reduce motion (BI3, BI8)', (tester) async {
      Future<bool> moves(BadgeIllustration badge, {bool still = false}) async {
        await tester.pumpWidget(MediaQuery(
            data: MediaQueryData(disableAnimations: still),
            child: Directionality(textDirection: TextDirection.ltr, child: badge)));
        await tester.pump();
        return tester.binding.hasScheduledFrame;
      }

      expect(await moves(const BadgeIllustration(semanticLabel: 'x')), isFalse);
      expect(await moves(const BadgeIllustration(semanticLabel: 'x', playing: true)), isTrue);
      expect(await moves(const BadgeIllustration(semanticLabel: 'x')), isFalse);
      expect(await moves(const BadgeIllustration(semanticLabel: 'x', highlight: 0)), isTrue);
      expect(await moves(const BadgeIllustration(semanticLabel: 'x', highlight: 0, playing: true), still: true), isFalse);
    });

    test('the pairing pulse is the firmware’s: blue 10..120 in one second (BI5)', () {
      const pulse = PairingLedSource();
      int blue(int ms) => pulse.frameAt(ms).pixels.first;
      expect(<int>[blue(0), blue(250), blue(500), blue(750), blue(1000)], <int>[10, 65, 120, 65, 10]);
      expect(pulse.frameAt(300).pixels.toSet(), hasLength(1));
      expect(const PairingLedSource(still: true).frameAt(0).pixels.first, 120);
    });
  });

  group('Live (BI3, BI7)', () {
    testWidgets('the reels turn while music plays on a connected badge', (tester) async {
      final link = _link();
      await pumpApp(tester, link);
      expect(_badge(tester).playing, isTrue);
      link.pushStatus(status(playing: false));
      await settle(tester, 100);
      expect(_badge(tester).playing, isFalse);
      link.pushStatus(status(muted: true));
      await settle(tester, 100);
      expect(_badge(tester).playing, isTrue);
      link
        ..connectError = const BadgeLinkException('gone')
        ..dropLink();
      await settle(tester);
      expect(_badge(tester).playing, isFalse);
    });

    for (final (name, now, prepare) in <(String, BadgeStatus, void Function(FakeBadgeLink)?)>[
      ('music', status(), null),
      ('older firmware', status(), withoutPlayer),
      ('no music source', status(a2dp: false, playing: false), null),
      ('idle frames', status(playing: false), (l) => l.pushFrame(LedFrame(List<int>.filled(8, 0x401000)))),
      ('resting', status(playing: false),
          (l) => l.pushPlayerState(const PlayerState(capabilities: PlayerState.allCapabilities, lightsOff: true))),
      ('reconnecting', status(), (l) => l
        ..connectError = const BadgeLinkException('gone')
        ..dropLink()),
    ]) {
      testWidgets('$name: badge, title, modes and brightness are on screen at 390 x 844', (tester) async {
        final link = _link(now);
        if (name == 'older firmware') prepare!(link);
        await pumpApp(tester, link);
        if (name != 'older firmware') prepare?.call(link);
        await settle(tester);
        final fold = tester.getTopLeft(find.byType(AppTabBar)).dy;
        final badge = tester.getRect(find.byType(BadgeIllustration));
        expect(badge.width / badge.height, closeTo(BadgeIllustration.aspect, 0.01));
        expect(badge.width, name == 'no music source' ? 256 : 342);
        expect(tester.getTopLeft(find.byKey(const Key('hero-title'))).dy, greaterThan(badge.bottom));
        for (final key in const <String>['mode-card-0', 'brightness-slider']) {
          expect(tester.getBottomLeft(find.byKey(Key(key))).dy, lessThanOrEqualTo(fold), reason: key);
        }
      });
    }
  });

  testWidgets('Connect: Play is highlighted until the pairing window opens, then the lights pulse (BI5)', (tester) async {
    final link = _link();
    await pumpApp(tester, link, store: MemoryStore());
    await settle(tester, 1000);
    expect((_badge(tester).highlight, _badge(tester).leds), (0, null));
    link.pushStatus(status(pairing: 60));
    await settle(tester, 100);
    expect(_badge(tester).highlight, isNull);
    expect(_badge(tester).leds, isA<PairingLedSource>());
  });

  testWidgets('Touch pads and calibration light the pads as they are touched (BI6)', (tester) async {
    final link = _link();
    await pumpApp(tester, link);
    await tapKey(tester, 'tab-device');
    await tapKey(tester, 'row-pads');
    expect(_badge(tester).touched, isEmpty);
    link.pushPads(_pads(<int>[1, 4]));
    await settle(tester, 100);
    expect(_badge(tester).touched, <bool>[false, true, false, false, true, false]);
    expect(_badge(tester).highlight, isNull);

    await tapKey(tester, 'calibrate-button');
    expect(_badge(tester).highlight, 0);
    for (var i = 0; i < 10; i++) {
      link.pushPads(_pads(const <int>[]));
      await tester.pump(const Duration(milliseconds: 100));
    }
    for (var i = 0; i < 3; i++) {
      link.pushPads(_pads(<int>[0]));
      await tester.pump(const Duration(milliseconds: 100));
    }
    expect(find.text('Got it.'), findsOneWidget);
    expect((_badge(tester).highlight, _badge(tester).touched.first), (null, true));
    await settle(tester, 1500);
    expect(_badge(tester).highlight, 1);
  });

  testWidgets('one image with one label for screen readers (BI8)', (tester) async {
    final handle = tester.ensureSemantics();
    await pumpApp(tester, _link());
    expect(find.bySemanticsLabel(RegExp('^Your badge. Gradient on its lights. A green to red meter')), findsOneWidget);
    handle.dispose();
  });
}
