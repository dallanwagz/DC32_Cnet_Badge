// Renders every screen from the real widgets. The pictures are written only when asked for:
//   SCREENSHOTS=../../Docs/app-design/screenshots flutter test test/screenshots_test.dart
import 'dart:io';
import 'dart:ui' as ui;

import 'package:flutter/rendering.dart';
import 'package:flutter_test/flutter_test.dart';
import 'package:material_ui/material_ui.dart';

import 'package:fony_bitman/app/phone_access.dart';
import 'package:fony_bitman/app/store.dart';
import 'package:fony_bitman/badge_link.dart';
import 'package:fony_bitman/protocol.dart';

import 'support.dart';

final String? _dir = Platform.environment['SCREENSHOTS'];

Future<void> _shot(WidgetTester tester, String name) async {
  expect(tester.takeException(), isNull);
  if (_dir == null) return;
  final layer = tester.binding.renderViews.first.debugLayer! as OffsetLayer;
  await tester.runAsync(() async {
    final image = await layer.toImage(const Rect.fromLTWH(0, 0, 390, 844), pixelRatio: 2);
    final bytes = await image.toByteData(format: ui.ImageByteFormat.png);
    File('$_dir/$name.png')
      ..createSync(recursive: true)
      ..writeAsBytesSync(bytes!.buffer.asUint8List());
  });
}

/// Tapping scrolls the tapped thing into view; show the screen from its top again.
Future<void> _toTop(WidgetTester tester) async {
  await tester.drag(find.byType(ListView).first, const Offset(0, 600));
  await settle(tester);
}

void main() {
  FakeBadgeLink link({BadgeStatus? now, BadgeSettings? settings}) =>
      FakeBadgeLink(badges: const <FoundBadge>[badgeA], status: now ?? status(idleAnim: 5))
        ..infoBuild = 6
        ..infoVersion = '6-ab12cd3'
        ..nowPlaying = const NowPlaying(title: 'Night Drive', artist: 'The Capacitors')
        ..setStoredSettings(settings ?? BadgeSettings(brightness: 158, fallPxPerS: 50));

  testWidgets('connect', (tester) async {
    await pumpApp(tester, link(now: status(pairing: 54)), store: MemoryStore());
    await settle(tester, 2200);
    await _shot(tester, '01-connect');
  });

  testWidgets('connect: hold Play', (tester) async {
    await pumpApp(tester, link(), store: MemoryStore());
    await settle(tester, 1450);
    await _shot(tester, '01m-connect-hold-play');
  });

  testWidgets('connect: pairing failed twice', (tester) async {
    await pumpApp(tester, link(now: status(pairing: 40))..refusePairing = true,
        store: MemoryStore(), phone: FakePhone(isAndroid: false));
    await settle(tester, 1000);
    await tapKey(tester, 'pair-button');
    await tapKey(tester, 'pair-button');
    await _shot(tester, '01n-connect-stuck');
  });

  testWidgets('connect: pairing refused', (tester) async {
    await pumpApp(tester, link()..refusePairing = true, store: MemoryStore());
    await settle(tester, 1000);
    await tapKey(tester, 'pair-button');
    await _shot(tester, '01b-connect-refused');
    await tapKey(tester, 'help-button');
    await _shot(tester, '01c-connect-help');
  });

  for (final (name, problem, android, report) in const <(String, PhoneBluetooth, bool, AccessReport?)>[
    ('01d-connect-bluetooth-off', PhoneBluetooth.off, true, null),
    ('01e-connect-bluetooth-off-iphone', PhoneBluetooth.off, false, null),
    ('01f-connect-permission', PhoneBluetooth.notAllowed, true, AccessReport(granted: false, explain: false)),
    ('01g-connect-permission-refused', PhoneBluetooth.notAllowed, true, AccessReport(granted: false, explain: true)),
    ('01h-connect-permission-settings', PhoneBluetooth.notAllowed, false, null),
    ('01i-connect-location-off', PhoneBluetooth.locationOff, true, null),
    ('01j-connect-unsupported', PhoneBluetooth.unsupported, true, null),
  ]) {
    testWidgets(name, (tester) async {
      final phone = FakePhone(isAndroid: android);
      if (report != null) phone.now = report;
      await pumpApp(tester, link()..bluetooth = problem, store: MemoryStore(), phone: phone);
      await _shot(tester, name);
    });
  }

  testWidgets('live', (tester) async {
    await pumpApp(tester, link());
    await _shot(tester, '02-live');
    await tapKey(tester, 'mode-card-2');
    await settle(tester, 100);
    await _toTop(tester);
    await _shot(tester, '02b-live-rainbow');
    await tester.drag(find.byKey(const Key('mode-card-2')), const Offset(-900, 0));
    await settle(tester);
    await tapKey(tester, 'mode-card-4');
    await _toTop(tester);
    await _shot(tester, '02d-live-spectrum');
  });

  testWidgets('live: firmware without the player link', (tester) async {
    await pumpApp(tester, withoutPlayer(link()));
    await _shot(tester, '02e-live-older-firmware');
  });

  testWidgets('live: lights switched off with a pad', (tester) async {
    final l = link(settings: BadgeSettings(brightness: 158)..setPad(5, tap: PadAction.lights));
    await pumpApp(tester, l);
    l.usePad(5);
    await settle(tester);
    await _shot(tester, '02l-live-lights-off');
  });

  testWidgets('pad map', (tester) async {
    await pumpApp(tester, link());
    await tapKey(tester, 'tab-device');
    await tapKey(tester, 'row-pads');
    await tapKey(tester, 'pad-target-2');
    await _toTop(tester);
    await _shot(tester, '04h-pad-forward');
    await tapKey(tester, 'pad-tap');
    await _shot(tester, '04i-pad-tap-choices');
    await tapKey(tester, 'action-brighter');
    await _toTop(tester);
    await _shot(tester, '04j-pad-changed');
    await tapKey(tester, 'pads-restore');
    await _shot(tester, '04k-pads-restore');
  });

  testWidgets('live: lights resting', (tester) async {
    final l = link(now: status(playing: false, idleAnim: 5));
    await pumpApp(tester, l);
    l.pushPlayerState(const PlayerState(capabilities: PlayerState.allCapabilities, lightsOff: true));
    await settle(tester);
    await _shot(tester, '02f-live-resting');
  });

  for (final (android, a, b) in const <(bool, String, String)>[(true, 'k', 'g'), (false, 'l', 'h')]) {
    final suffix = android ? '' : '-iphone';
    testWidgets('no music source$suffix', (tester) async {
      final l = link(now: status(a2dp: false, playing: false, idleAnim: 5));
      await pumpApp(tester, l, store: MemoryStore(), phone: FakePhone(isAndroid: android));
      await settle(tester, 1000);
      await tapKey(tester, 'pair-button');
      await _shot(tester, '01$a-connect-sound$suffix');
      await tapKey(tester, 'skip-sound-button');
      await _shot(tester, '02$b-live-no-music$suffix');
    });
  }

  testWidgets('one-step sound', (tester) async {
    final l = link(now: status(a2dp: false, playing: false, idleAnim: 5))
      ..audioLink = const AudioLinkState(key: AudioKey.stored);
    await pumpApp(tester, l, store: MemoryStore(), phone: FakePhone(isAndroid: false));
    await settle(tester, 1000);
    await tapKey(tester, 'pair-button');
    await settle(tester, 4000);
    await _shot(tester, '01m-sound-trying');
    await settle(tester, 9000);
    await _shot(tester, '01n-sound-failed');
    await tapKey(tester, 'skip-sound-button');
    await _shot(tester, '02i-live-sound-offer');
    await tapKey(tester, 'connect-sound-button');
    await settle(tester, 4000);
    await _shot(tester, '02j-live-sound-trying');
    await settle(tester, 27000);
    await _shot(tester, '02k-live-sound-failed');
  });

  testWidgets('sleep timer', (tester) async {
    await pumpApp(tester, link());
    await tapKey(tester, 'tab-device');
    await tapKey(tester, 'row-sleep');
    await tester.tap(find.text('30 min'));
    await settle(tester);
    await tapKey(tester, 'row-sleep');
    await _shot(tester, '04f-sleep-timer');
  });

  testWidgets('live: reconnecting', (tester) async {
    final l = link();
    await pumpApp(tester, l);
    l
      ..connectError = const BadgeLinkException('gone')
      ..dropLink();
    await settle(tester);
    await _shot(tester, '02c-live-reconnecting');
  });

  testWidgets('studio', (tester) async {
    final store = rememberedStore();
    store.values['presets'] = '[{"name":"Party","values":{"mode":2,"brightness":255}},'
        '{"name":"Bedroom","values":{"mode":0,"brightness":30}}]';
    await pumpApp(tester, link(), store: store);
    await tapKey(tester, 'tab-studio');
    await _shot(tester, '03-studio-music');
    await tester.drag(find.byType(ListView), const Offset(0, -900));
    await settle(tester);
    await _shot(tester, '03b-studio-presets');
    await tester.drag(find.byType(ListView), const Offset(0, 1500));
    await settle(tester);
    await tapKey(tester, 'segment-idle');
    await _shot(tester, '03c-studio-idle');
  });

  testWidgets('palette and dimming', (tester) async {
    final l = link(settings: BadgeSettings(mode: 0, brightness: 158, fallPxPerS: 50, beatFlash: true, dimAfterMin: 10)
      ..activePalette = <int>[0x20C0FF, 0xB020FF, 0xFF6020]);
    await pumpApp(tester, l);
    await tapKey(tester, 'tab-studio');
    await _shot(tester, '03d-studio-palette');
    await tester.drag(find.byKey(const Key('palette-Ocean')), const Offset(-800, 0));
    await settle(tester);
    await _shot(tester, '03e-studio-palette-yours');
    await tapKey(tester, 'palette-edit');
    await tapKey(tester, 'color-1');
    await _shot(tester, '03f-palette-editor');
    await tapKey(tester, 'palette-done');
    await tapKey(tester, 'tab-device');
    await tapKey(tester, 'row-dim');
    await _shot(tester, '04g-dim-when-idle');
  });

  testWidgets('device', (tester) async {
    final l = link();
    await pumpApp(tester, l, bundle: firmware());
    await tapKey(tester, 'tab-device');
    await _shot(tester, '04-device');
    await tapKey(tester, 'row-pads');
    l.pushPads(const PadReadings(
        raw: <int>[12, 58, 61, 55, 63, 60], pressed: <bool>[true, false, false, false, false, false], mask: 1));
    await settle(tester, 100);
    await _shot(tester, '04b-touch-pads');
    await tapKey(tester, 'calibrate-button');
    for (var i = 0; i < 10; i++) {
      l.pushPads(PadReadings(
          raw: List<int>.filled(padCount, 58), pressed: List<bool>.filled(padCount, false), mask: 0));
      await tester.pump(const Duration(milliseconds: 100));
    }
    await settle(tester, 100);
    await _shot(tester, '04c-calibrate');
  });

  testWidgets('phones and firmware', (tester) async {
    await pumpApp(tester, link(), bundle: firmware());
    await tapKey(tester, 'tab-device');
    await tapKey(tester, 'row-phones');
    await _shot(tester, '04d-paired-phones');
    await tapKey(tester, 'back-button');
    await tapKey(tester, 'row-firmware');
    await _shot(tester, '04e-firmware');
  });

  testWidgets('update', (tester) async {
    final l = HalfwayLink()
      ..infoBuild = 6
      ..infoVersion = '6-ab12cd3';
    await pumpApp(tester, l, bundle: firmware(size: 40000));
    await tapKey(tester, 'tab-device');
    await tapKey(tester, 'ota-update-button');
    await _shot(tester, '05-update-confirm');
    await tapKey(tester, 'dialog-confirm');
    await settleReal(tester, 1500);
    await _shot(tester, '05b-update-progress');
    l.resume();
    await settleReal(tester);
    await _shot(tester, '05c-update-done');
  });

  testWidgets('update, after a lost link', (tester) async {
    final l = HalfwayLink()
      ..infoBuild = 6
      ..otaDropAt.add(10000);
    await pumpApp(tester, l, bundle: firmware(size: 40000));
    await tapKey(tester, 'tab-device');
    await tapKey(tester, 'ota-update-button');
    await tapKey(tester, 'dialog-confirm');
    await settleReal(tester, 4000);
    await _shot(tester, '05d-update-again');
    l.resume();
    await settleReal(tester);
  });
}
