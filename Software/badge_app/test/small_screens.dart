// Every screen on small phones, with normal and large text (SPEC-APP SR17). One file for each size, so that they run
// at the same time.
import 'package:flutter/rendering.dart';
import 'package:flutter_test/flutter_test.dart';
import 'package:material_ui/material_ui.dart';

import 'package:fony_bitman/app/phone_access.dart';
import 'package:fony_bitman/app/store.dart';
import 'package:fony_bitman/badge_link.dart';
import 'package:fony_bitman/protocol.dart';

import 'support.dart';

/// Text that people or music players write, which may be cut off.
const List<String> _free = <String>['A Song Title That Goes On And On', 'An Artist With A Long Name', 'Saturday Night'];

/// Overflow throws by itself. Words broken in the middle and cut-off text do not, so look for them.
void _check(WidgetTester tester, String where) {
  expect(tester.takeException(), isNull, reason: where);
  for (final element in find.byType(RichText).evaluate()) {
    final p = element.renderObject! as RenderParagraph;
    final text = p.text.toPlainText();
    if (_free.contains(text)) continue;
    expect(p.didExceedMaxLines, isFalse, reason: '$where: "$text" is cut off');
    expect(p.getMinIntrinsicWidth(double.infinity), lessThanOrEqualTo(p.size.width + 0.5),
        reason: '$where: a word of "$text" does not fit');
  }
}

/// Looks at the whole page, top to bottom.
Future<void> _lookThrough(WidgetTester tester, String where) async {
  _check(tester, where);
  for (var i = 0; i < 6; i++) {
    final list = find.byWidgetPredicate((w) => w is Scrollable && w.axis == Axis.vertical);
    if (list.evaluate().isEmpty) return;
    await tester.drag(list.last, const Offset(0, -250), warnIfMissed: false);
    await settle(tester, 100);
    _check(tester, where);
  }
}

FakeBadgeLink _badge() => FakeBadgeLink(badges: const <FoundBadge>[badgeA, badgeB], status: status(pairing: 54))
  ..infoBuild = 6
  ..infoVersion = '6-ab12cd3'
  ..nowPlaying = const NowPlaying(title: 'A Song Title That Goes On And On', artist: 'An Artist With A Long Name');

MemoryStore _store() => rememberedStore()
  ..values['presets'] = '[{"name":"Saturday Night","values":{"mode":2,"brightness":255}}]';

void smallScreenTests(Size size) {
  for (final scale in const <double>[1, 1.3]) {
    final on = '${size.width.toInt()}x${size.height.toInt()} at ${(scale * 100).round()} %';

    for (final (name, steps) in const <(String, List<String>)>[
      ('Live', <String>[]),
      ('Studio music', <String>['tab-studio']),
      ('Studio idle', <String>['tab-studio', 'segment-idle']),
      ('Studio, name a preset', <String>['tab-studio', 'preset-save']),
      ('Device', <String>['tab-device']),
      ('Touch pads', <String>['tab-device', 'row-pads']),
      ('Pad, another', <String>['tab-device', 'row-pads', 'pad-target-2']),
      ('Pad, its tap', <String>['tab-device', 'row-pads', 'pad-target-2', 'pad-tap']),
      ('Pad, its hold', <String>['tab-device', 'row-pads', 'pad-target-2', 'pad-hold']),
      ('Pad that repeats', <String>['tab-device', 'row-pads', 'pad-target-2', 'pad-tap', 'action-brighter']),
      ('Pads, restore', <String>[
        'tab-device', 'row-pads', 'pad-target-2', 'pad-hold', 'action-previousIdle', 'pads-restore',
      ]),
      ('Calibration', <String>['tab-device', 'row-pads', 'calibrate-button']),
      ('Volume step', <String>['tab-device', 'row-volume-step']),
      ('Sleep timer', <String>['tab-device', 'row-sleep']),
      ('Dim when idle, never', <String>['tab-device', 'row-dim']),
      ('Dim when idle, chosen', <String>['tab-device', 'row-dim', 'dim-after-60']),
      ('Palette editor, from Original', <String>['tab-studio', 'palette-own']),
      ('Palette editor, color removed', <String>['tab-studio', 'palette-own', 'color-remove']),
      ('Paired phones', <String>['tab-device', 'row-phones']),
      ('Forget', <String>['tab-device', 'row-phones', 'forget-phones-button']),
      ('Firmware', <String>['tab-device', 'row-firmware']),
      ('About', <String>['tab-device', 'row-about']),
      ('Reset', <String>['tab-device', 'row-reset']),
      ('Update question', <String>['tab-device', 'ota-update-button']),
    ]) {
      testWidgets('$name, $on', (tester) async {
        await pumpApp(tester, _badge(), store: _store(), bundle: firmware(), size: size, textScale: scale);
        for (final key in steps) {
          await tapKey(tester, key);
        }
        await _lookThrough(tester, name);
      });
    }

    testWidgets('Live while reconnecting and offline, and with older firmware, $on', (tester) async {
      final link = withoutPlayer(_badge());
      await pumpApp(tester, link, size: size, textScale: scale);
      await _lookThrough(tester, 'older firmware');
      link
        ..connectError = const BadgeLinkException('gone')
        ..dropLink();
      await settle(tester);
      _check(tester, 'reconnecting');
      await settle(tester, 21000);
      _check(tester, 'offline');
    });

    for (final stops in <int>[1, maxPaletteStops]) {
      testWidgets('Own palette of $stops: Studio, editor and presets, $on', (tester) async {
        final link = _badge()
          ..setStoredSettings(BadgeSettings(beatFlash: true)
            ..activePalette = <int>[0x20C0FF, 0xB020FF, 0xFF6020, 0x30FF40].take(stops).toList());
        await pumpApp(tester, link, store: _store(), size: size, textScale: scale);
        await tapKey(tester, 'tab-studio');
        await _lookThrough(tester, 'Studio');
        await tapKey(tester, 'palette-edit');
        expect(find.byKey(Key('color-${stops - 1}')), findsOneWidget);
        await _lookThrough(tester, 'editor');
      });
    }

    testWidgets('Live, lights resting, $on', (tester) async {
      final link = FakeBadgeLink(badges: const <FoundBadge>[badgeA], status: status(playing: false));
      await pumpApp(tester, link, size: size, textScale: scale);
      link.pushPlayerState(const PlayerState(capabilities: PlayerState.allCapabilities, lightsOff: true));
      await settle(tester);
      expect(find.text('Lights resting'), findsOneWidget);
      await _lookThrough(tester, 'resting');
    });

    testWidgets('Live, lights switched off, $on', (tester) async {
      final link = FakeBadgeLink(badges: const <FoundBadge>[badgeA], status: status());
      await pumpApp(tester, link, size: size, textScale: scale);
      link.pushPlayerState(const PlayerState(capabilities: PlayerState.allCapabilities, switchedOff: true));
      await settle(tester);
      expect(find.text('Lights off'), findsOneWidget);
      await _lookThrough(tester, 'switched off');
    });

    testWidgets('Pads are big enough to tap, $on', (tester) async {
      await pumpApp(tester, _badge(), store: _store(), size: size, textScale: scale);
      await tapKey(tester, 'tab-device');
      await tapKey(tester, 'row-pads');
      for (var i = 0; i < padCount; i++) {
        final target = tester.getSize(find.byKey(Key('pad-target-$i')));
        expect(target.shortestSide, greaterThanOrEqualTo(44), reason: 'pad $i: $target');
      }
    });

    for (final android in const <bool>[true, false]) {
      testWidgets('Connect for sound, first run and Live, ${android ? 'Android' : 'iPhone'}, $on', (tester) async {
        final link = FakeBadgeLink(badges: const <FoundBadge>[badgeA], status: status(a2dp: false, playing: false));
        await pumpApp(tester, link,
            store: MemoryStore(), phone: FakePhone(isAndroid: android), size: size, textScale: scale);
        await settle(tester, 1000);
        await tapKey(tester, 'pair-button');
        expect(find.text('STEP 2 OF 2'), findsOneWidget);
        await _lookThrough(tester, 'first run');
        await tapKey(tester, 'skip-sound-button');
        await _lookThrough(tester, 'Live');
        expect(find.text('Connect for sound'), findsOneWidget);
      });
    }

    for (final android in const <bool>[true, false]) {
      testWidgets('One-step sound: trying, failed, offered, ${android ? 'Android' : 'iPhone'}, $on', (tester) async {
        final link = FakeBadgeLink(badges: const <FoundBadge>[badgeA], status: status(a2dp: false, playing: false))
          ..audioLink = const AudioLinkState(key: AudioKey.stored);
        await pumpApp(tester, link,
            store: MemoryStore(), phone: FakePhone(isAndroid: android), size: size, textScale: scale);
        await settle(tester, 1000);
        await tapKey(tester, 'pair-button');
        expect(find.text('Connecting sound…'), findsOneWidget);
        await _lookThrough(tester, 'step, trying');
        if (android) {
          await settle(tester, 6000);
          await _lookThrough(tester, 'step, offered');
          await tapKey(tester, 'connect-sound-button');
          await settle(tester, 18000); // the badge calls first
        }
        await settle(tester, 13000);
        expect(find.byKey(const Key('sound-retry-button')), findsOneWidget);
        await _lookThrough(tester, 'step, failed');
        await tapKey(tester, 'skip-sound-button');
        await _lookThrough(tester, 'Live, offered');
        expect(find.byKey(const Key('connect-sound-button')).hitTestable(), findsOneWidget);
        await tapKey(tester, 'connect-sound-button');
        await _lookThrough(tester, 'Live, trying');
        await settle(tester, 31000);
        await _lookThrough(tester, 'Live, failed');
        expect(find.byKey(const Key('sound-retry-button')).hitTestable(), findsOneWidget);
      });
    }

    testWidgets('Update, running and done, $on', (tester) async {
      final link = HalfwayLink()..infoBuild = 6;
      await pumpApp(tester, link, bundle: firmware(size: 40000), size: size, textScale: scale);
      await tapKey(tester, 'tab-device');
      await tapKey(tester, 'ota-update-button');
      await tapKey(tester, 'dialog-confirm');
      await settleReal(tester, 1500);
      await _lookThrough(tester, 'updating');
      link.resume();
      await settleReal(tester);
      expect(find.text('All done'), findsOneWidget);
      await _lookThrough(tester, 'updated');
    });

    testWidgets('Connect: searching, found, refused, help, $on', (tester) async {
      final link = _badge()..badges = <FoundBadge>[];
      await pumpApp(tester, link, store: MemoryStore(), size: size, textScale: scale);
      await _lookThrough(tester, 'searching');
      link
        ..badges = const <FoundBadge>[badgeA, badgeB]
        ..refusePairing = true;
      await settle(tester, 4000);
      await _lookThrough(tester, 'found');
      await tapKey(tester, 'pair-button');
      await _lookThrough(tester, 'refused');
      await tapKey(tester, 'help-button');
      await _lookThrough(tester, 'help');
    });

    testWidgets('Connect: pairing failed twice, $on', (tester) async {
      final link = _badge()..refusePairing = true;
      link.pushStatus(status(pairing: 50));
      await pumpApp(tester, link, store: MemoryStore(), size: size, textScale: scale);
      await settle(tester, 1000);
      for (var i = 0; i < 2; i++) {
        await tapKey(tester, 'pair-button');
      }
      expect(find.textContaining('didn’t finish pairing'), findsOneWidget);
      await _lookThrough(tester, 'stuck');
    });

    for (final (name, problem, android, report) in const <(String, PhoneBluetooth, bool, AccessReport?)>[
      ('off', PhoneBluetooth.off, true, null),
      ('off on iPhone', PhoneBluetooth.off, false, null),
      ('location off', PhoneBluetooth.locationOff, true, null),
      ('unsupported', PhoneBluetooth.unsupported, true, null),
      ('not allowed on iPhone', PhoneBluetooth.notAllowed, false, null),
      ('not asked', PhoneBluetooth.notAllowed, true, AccessReport(granted: false, explain: false)),
      ('not asked, Android 11', PhoneBluetooth.notAllowed, true,
          AccessReport(granted: false, explain: false, legacy: true)),
      ('refused', PhoneBluetooth.notAllowed, true, AccessReport(granted: false, explain: true)),
      ('refused, Android 11', PhoneBluetooth.notAllowed, true,
          AccessReport(granted: false, explain: true, legacy: true)),
    ]) {
      testWidgets('Connect, Bluetooth $name, $on', (tester) async {
        final phone = FakePhone(isAndroid: android);
        if (report != null) phone.now = report;
        await pumpApp(tester, _badge()..bluetooth = problem,
            store: MemoryStore(), phone: phone, size: size, textScale: scale);
        await _lookThrough(tester, name);
      });
    }

    testWidgets('Connect, refused for good on Android, $on', (tester) async {
      final phone = FakePhone()..now = const AccessReport(granted: false, explain: false);
      await pumpApp(tester, _badge()..bluetooth = PhoneBluetooth.notAllowed,
          store: MemoryStore(<String, String>{'access-refused': '1'}), phone: phone, size: size, textScale: scale);
      expect(find.text('Open Settings'), findsOneWidget);
      await _lookThrough(tester, 'settings');
    });
  }
}
