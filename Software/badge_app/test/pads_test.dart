// What the touch pads do: the editor, the fake badge's side, and what the app does when pads are used (SPEC-PADS PA).
import 'package:flutter_test/flutter_test.dart';
import 'package:material_ui/material_ui.dart';

import 'package:fony_bitman/badge_link.dart';
import 'package:fony_bitman/protocol.dart';
import 'package:fony_bitman/ui/badge_illustration.dart';
import 'package:fony_bitman/ui/catalog.dart';
import 'package:fony_bitman/ui/components.dart';
import 'package:fony_bitman/ui/led_frame.dart';
import 'package:fony_bitman/ui/sliders.dart';

import 'support.dart';

FakeBadgeLink _link({BadgeStatus? now, List<int>? map}) =>
    FakeBadgeLink(badges: const <FoundBadge>[badgeA], status: now ?? status())
      ..setStoredSettings(BadgeSettings(padMap: map ?? defaultPadMap));

/// Someone uses a pad after the app has read SETTINGS and before it reads PLAYER.
class _ChangedWhileConnecting extends FakeBadgeLink {
  _ChangedWhileConnecting() : super(badges: const <FoundBadge>[badgeA], status: status());

  @override
  Future<PlayerState> readPlayerState() async {
    setStoredSettings(storedSettings..brightness = 128);
    return playerState = playerState.copyWith(padChanges: 1);
  }
}

Future<void> _open(WidgetTester tester, FakeBadgeLink link) async {
  await pumpApp(tester, link);
  await tapKey(tester, 'tab-device');
  await tapKey(tester, 'row-pads');
}

AppRow _row(WidgetTester tester, String key) => tester.widget<AppRow>(find.byKey(Key(key)));
String _title(WidgetTester tester) => tester.widget<Text>(find.byKey(const Key('hero-title'))).data!;

int _brightness(WidgetTester tester) => tester.widget<FillSlider>(find.byKey(const Key('brightness-slider'))).value;

void main() {
  test('every action has a name; a newer one too', () {
    expect(padActions.map((a) => a.$1).toSet(), PadAction.values.toSet());
    expect(padActions, hasLength(PadAction.values.length));
    expect(<String>[for (final c in <int>[0x00, 0x10, 0xFF, 0x11]) padActionName(c)],
        <String>['Nothing', 'Sleep timer', 'Open pairing', 'Another action']);
  });

  group('Editor', () {
    testWidgets('pick a pad, choose its tap and its hold; one write each (PA34)', (tester) async {
      final link = _link();
      await _open(tester, link);
      expect(tester.widget<BadgeIllustration>(find.byType(BadgeIllustration)).selected, 0);
      await tapKey(tester, 'pad-target-2');
      expect(tester.widget<BadgeIllustration>(find.byType(BadgeIllustration)).selected, 2);
      expect((_row(tester, 'pad-tap').value, _row(tester, 'pad-hold').value), ('Next song', 'Next look'));
      expect(link.settingsWrites, isEmpty);

      await tapKey(tester, 'pad-hold');
      await tapKey(tester, 'action-sleepTimer');
      expect(link.settingsWrites, hasLength(1));
      await tapKey(tester, 'pad-tap');
      await tapKey(tester, 'action-lights');
      expect(link.settingsWrites, hasLength(2));
      expect(link.storedSettings.padMap, <int>[1, 0xFF, 3, 12, 0x0F, 0x10, 5, 0, 4, 0, 6, 0]);
      expect((_row(tester, 'pad-tap').value, _row(tester, 'pad-hold').value), ('Lights off or on', 'Sleep timer'));
    });

    testWidgets('a tap that repeats takes the hold away, and says why (PM4, PA35)', (tester) async {
      final link = _link();
      await _open(tester, link);
      await tapKey(tester, 'pad-target-1');
      await tapKey(tester, 'pad-tap');
      await tapKey(tester, 'action-darker');
      expect(link.storedSettings.padMap.sublist(2, 4), <int>[0x0E, 0]);
      expect(find.byKey(const Key('pad-hold')), findsNothing);
      expect(_row(tester, 'pad-hold-repeats').onTap, isNull);
      await tapKey(tester, 'pad-tap');
      await tapKey(tester, 'action-mute');
      expect(_row(tester, 'pad-hold').value, 'Nothing');
    });

    testWidgets('Play: the hold is locked with its reason, and no tap that repeats is offered (PM5, PA35)', (tester) async {
      final link = _link();
      await _open(tester, link);
      expect(find.byKey(const Key('pad-hold')), findsNothing);
      final locked = _row(tester, 'pad-hold-locked');
      expect((locked.value, locked.onTap), ('Open pairing', null));
      expect(locked.description, contains('only way to pair'));
      await tapKey(tester, 'pad-tap');
      for (final a in PadAction.values) {
        expect(find.byKey(Key('action-${a.name}')), a.repeats ? findsNothing : findsOneWidget, reason: a.name);
      }
      await tapKey(tester, 'action-mute');
      expect(link.storedSettings.padMap.sublist(0, 2), <int>[6, 0xFF]);
    });

    testWidgets('an action this app does not know is shown and written back (PA32)', (tester) async {
      final link = _link(map: <int>[...defaultPadMap.take(10), 0x06, 0x42]);
      await _open(tester, link);
      await tapKey(tester, 'pad-target-5');
      expect(_row(tester, 'pad-hold').value, 'Another action');
      await tapKey(tester, 'pad-tap');
      await tapKey(tester, 'action-playPause');
      expect(link.settingsWrites.single.sublist(46), <int>[1, 0x42]);
    });

    testWidgets('restore is offered for a changed map only, asks, and writes only the map (PA36)', (tester) async {
      final link = _link(map: <int>[2, 0xFF, 0x0F, 9, 0x10, 0x0F, 1, 6, 7, 8, 0x0B, 0x0E]);
      link.setStoredSettings(link.storedSettings
        ..brightness = 90
        ..touchThreshold = List<int>.filled(padCount, 33));
      await _open(tester, link);
      await tapKey(tester, 'pads-restore');
      await tapKey(tester, 'dialog-cancel');
      expect(link.settingsWrites, isEmpty);
      await tapKey(tester, 'pads-restore');
      await tapKey(tester, 'dialog-confirm');
      expect(link.storedSettings.padMap, defaultPadMap);
      expect((link.storedSettings.brightness, link.storedSettings.touchThreshold.first), (90, 33));
      expect(find.byKey(const Key('pads-restore')), findsNothing);
    });

    testWidgets('screen readers get a button for each pad with what it does', (tester) async {
      final handle = tester.ensureSemantics();
      await _open(tester, _link());
      expect(
          tester.getSemantics(find.byKey(const Key('pad-target-1'))),
          matchesSemantics(
              label: 'Rewind pad. Tap: Previous song. Hold: Previous look',
              isButton: true, hasSelectedState: true, hasTapAction: true));
      expect(find.bySemanticsLabel('Volume up pad. Tap or hold: Volume up'), findsOneWidget);
      handle.dispose();
    });

    testWidgets('older firmware: the page as it was, and writes in its version (PA31)', (tester) async {
      final link = _link()
        ..settingsVersion = protoVersionV3
        ..playerState = const PlayerState(capabilities: 0x3FF);
      await _open(tester, link);
      expect(find.byType(PadPicker), findsNothing);
      expect(find.byKey(const Key('pad-tap')), findsNothing);
      expect(find.byKey(const Key('calibrate-button')), findsOneWidget);
      expect(tester.widget<BadgeIllustration>(find.byType(BadgeIllustration)).closeUp, isFalse);
    });
  });

  group('Pads used on the badge', () {
    testWidgets('a brightness changed with a pad is shown and not undone by the next edit (PA38)', (tester) async {
      final link = _link(map: <int>[1, 0xFF, 0x0E, 0, ...defaultPadMap.skip(4)]);
      await pumpApp(tester, link);
      await settle(tester, 1000);
      link
        ..usePad(1)
        ..usePad(1);
      expect(link.storedSettings.brightness, 205);
      await tapKey(tester, 'mode-card-2');
      await settle(tester, 1000);
      expect((link.storedSettings.brightness, link.storedSettings.mode), (205, 2));
      expect(_brightness(tester), 205);
    });

    testWidgets('a change between reading SETTINGS and PLAYER is not missed (PMA3)', (tester) async {
      await pumpApp(tester, _ChangedWhileConnecting());
      await settle(tester, 1000);
      expect(_brightness(tester), 128);
    });

    testWidgets('lights off: Live says so, music or not; a setting brings them back (PA39)', (tester) async {
      final link = _link(map: <int>[...defaultPadMap.take(10), 0x0F, 0]);
      await pumpApp(tester, link);
      await settle(tester, 1000);
      link.usePad(5);
      await settle(tester);
      expect(_title(tester), 'Lights off');
      final badge = tester.widget<BadgeIllustration>(find.byType(BadgeIllustration));
      expect(badge.leds!.frameAt(0).pixels, everyElement(0));
      expect(badge.leds, isA<LedFrameSource>());
      await tapKey(tester, 'tab-studio');
      expect(find.text('Live on badge'), findsNothing);
      await tapKey(tester, 'tab-live');
      link.pushStatus(status(playing: false));
      await settle(tester);
      expect(_title(tester), 'Lights off');

      await tapKey(tester, 'mode-card-1');
      await settle(tester);
      expect(link.playerState.switchedOff, isFalse);
      expect(_title(tester), isNot('Lights off'));
    });

    testWidgets('asleep comes before switched off (PA39)', (tester) async {
      final link = _link(now: status(playing: false));
      await pumpApp(tester, link);
      link.pushPlayerState(const PlayerState(
          capabilities: PlayerState.allCapabilities, sleepState: SleepState.asleep, switchedOff: true));
      await settle(tester);
      expect(_title(tester), 'Lights resting');
    });
  });

  group('The fake badge', () {
    test('corrects a written map against its own, and reset restores the default (PM6, PS6)', () async {
      final link = _link(map: <int>[2, 0xFF, 0x0F, 9, 0x10, 0x0F, 1, 6, 7, 8, 0x0B, 0x0E]);
      await link.sendSettings(BadgeSettings(padMap: <int>[4, 0, 0x63, 0x10, 0x0D, 7, 5, 1, 0, 0, 0xFF, 0x63]));
      expect(link.storedSettings.padMap, <int>[2, 0xFF, 0x0F, 0x10, 0x0D, 0, 5, 0, 0, 0, 0x0B, 0x0E]);
      link.pushPlayerState(link.playerState.copyWith(switchedOff: true));
      await link.sendCommand(commandResetSettings);
      expect(link.storedSettings.padMap, defaultPadMap);
      expect(link.playerState.switchedOff, isFalse);
    });

    test('pads act as on the badge: lights, sleep timer, look by context (PM9, PM10)', () {
      final link = _link(map: <int>[1, 0xFF, 0x0F, 0x10, 0x0B, 0x0C, ...defaultPadMap.skip(6)]);
      link.usePad(1);
      expect(link.playerState.switchedOff, isTrue);
      link.usePad(1);
      expect(link.playerState.switchedOff, isFalse);
      link.usePad(1, hold: true);
      expect((link.playerState.sleepState, link.playerState.sleepMinutesSet), (SleepState.running, 30));
      link.usePad(1, hold: true);
      expect(link.playerState.sleepState, SleepState.off);
      link.pushPlayerState(link.playerState.copyWith(lightsOff: true));
      link.usePad(1); // they were dark: this turns them on
      expect((link.playerState.lightsOff, link.playerState.switchedOff), (false, false));

      link.usePad(2, hold: true);
      expect((link.storedSettings.mode, link.storedSettings.idleAnim), (6, 8));
      link
        ..pushStatus(status(playing: false))
        ..usePad(2);
      expect((link.storedSettings.mode, link.storedSettings.idleAnim), (6, 0));
      expect(link.playerState.padChanges, 2);
    });

    test('a brightness step at the limit is no change (PMA7)', () {
      final link = _link(map: <int>[1, 0xFF, 0x0D, 0, 0x0E, 0, ...defaultPadMap.skip(6)]);
      link.usePad(1);
      expect((link.storedSettings.brightness, link.playerState.padChanges), (255, 0));
      link.usePad(2);
      expect((link.storedSettings.brightness, link.playerState.padChanges), (230, 1));
    });
  });
}
