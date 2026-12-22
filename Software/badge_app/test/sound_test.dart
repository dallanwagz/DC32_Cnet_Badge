// The second connection, the one that carries the music (SPEC-APP AC1..AC8).
import 'package:flutter/services.dart';
import 'package:flutter_test/flutter_test.dart';
import 'package:material_ui/material_ui.dart';

import 'package:fony_bitman/app/phone_access.dart';
import 'package:fony_bitman/app/store.dart';
import 'package:fony_bitman/badge_link.dart';
import 'package:fony_bitman/screens/connect_screen.dart';
import 'package:fony_bitman/screens/home_shell.dart';
import 'package:fony_bitman/screens/sound_screen.dart';
import 'package:fony_bitman/ui/components.dart';
import 'package:fony_bitman/ui/badge_illustration.dart';

import 'support.dart';

final _silent = status(a2dp: false, playing: false);
const String _success = 'HapticFeedbackType.successNotification';

FakeBadgeLink _badge({bool audio = false}) =>
    FakeBadgeLink(badges: const <FoundBadge>[badgeA], status: audio ? status() : _silent);

final Finder _prompt = find.byType(SoundPrompt);
final Finder _step = find.byType(SoundStepScreen);
final Finder _button = find.byKey(const Key('bluetooth-settings-button'));

/// Collects the haptics from now on.
List<Object?> _haptics(WidgetTester tester) {
  final haptics = <Object?>[];
  tester.binding.defaultBinaryMessenger.setMockMethodCallHandler(SystemChannels.platform, (call) async {
    if (call.method == 'HapticFeedback.vibrate') haptics.add(call.arguments);
    return null;
  });
  addTearDown(() => tester.binding.defaultBinaryMessenger.setMockMethodCallHandler(SystemChannels.platform, null));
  return haptics;
}

Future<void> _pair(WidgetTester tester, FakeBadgeLink link, MemoryStore store, {FakePhone? phone}) async {
  await pumpApp(tester, link, store: store, phone: phone);
  await settle(tester, 1000);
  await tapKey(tester, 'pair-button');
}

void main() {
  group('Live', () {
    testWidgets('the prompt shows instead of volume, now playing and Sound, and goes by itself (AC1..AC3)',
        (tester) async {
      final haptics = _haptics(tester);
      final link = _badge();
      await pumpApp(tester, link);
      expect(_prompt, findsOneWidget);
      expect(find.text('Connect for sound'), findsOneWidget);
      expect(find.textContaining('Choose FONY BITMAN'), findsOneWidget);
      const controls = <String>['volume-slider', 'mute-button', 'play-button', 'track-title'];
      for (final key in controls) {
        expect(find.byKey(Key(key)), findsNothing, reason: key);
      }
      expect(find.text('Sound'), findsNothing);
      expect(haptics, isEmpty);

      link.pushStatus(status());
      await settle(tester);
      expect(_prompt, findsNothing);
      for (final key in controls) {
        expect(find.byKey(Key(key)), findsOneWidget, reason: key);
      }
      expect(haptics, <Object?>[_success]);
      link.pushStatus(status(volume: 60));
      await settle(tester);
      expect(haptics, hasLength(1));

      link.pushStatus(_silent);
      await settle(tester);
      expect(_prompt, findsOneWidget);
      expect(find.byKey(const Key('volume-slider')), findsNothing);
      expect(haptics, hasLength(1));
    });

    for (final (size, insets) in const <(Size, FakeViewPadding)>[
      (Size(390, 844), FakeViewPadding(top: 59, bottom: 34)),
      (Size(320, 568), FakeViewPadding(top: 20)),
      (Size(320, 640), FakeViewPadding(top: 24, bottom: 24)),
    ]) {
      for (final android in const <bool>[true, false]) {
        for (final scale in const <double>[1, 1.3]) {
          final on = '${size.width.toInt()}x${size.height.toInt()}, ${android ? 'Android' : 'iPhone'}, $scale';
          testWidgets('no scrolling needed to see all of it: $on (AC1)', (tester) async {
            await pumpApp(tester, _badge(), size: size, textScale: scale, phone: FakePhone(isAndroid: android));
            tester.view.padding = insets;
            await settle(tester);
            final fold = tester.getTopLeft(find.byType(AppTabBar)).dy;
            final prompt = tester.getRect(_prompt);
            final modes = tester.getRect(find.byKey(const Key('mode-card-0')));
            expect(prompt.top, greaterThan(tester.getBottomLeft(find.byType(BadgeIllustration)).dy));
            expect(prompt.bottom, lessThanOrEqualTo(fold));
            expect(modes.top, greaterThan(prompt.bottom));
            if (size.width == 390 && scale == 1) {
              expect(modes.bottom, lessThanOrEqualTo(fold));
              expect(tester.getBottomLeft(find.byKey(const Key('brightness-slider'))).dy, lessThanOrEqualTo(fold));
            }
          });
        }
      }
    }

    testWidgets('it blocks nothing: modes and brightness still work (AC1)', (tester) async {
      final link = _badge();
      await pumpApp(tester, link);
      await tapKey(tester, 'mode-card-1');
      await tester.drag(find.byKey(const Key('brightness-slider')), const Offset(-60, 0));
      await settle(tester);
      expect(link.settingsWrites.last[1], 1);
      expect(link.settingsWrites.last[2], isNot(link.settingsWrites.first[2]));
    });

    testWidgets('older firmware gets it too, and then the Sound row', (tester) async {
      final link = withoutPlayer(_badge());
      await pumpApp(tester, link);
      expect(_prompt, findsOneWidget);
      link.pushStatus(status());
      await settle(tester);
      expect(_prompt, findsNothing);
      expect(find.text('Sound'), findsOneWidget);
    });

    testWidgets('audio from the start: no prompt, no haptic (AC3)', (tester) async {
      final haptics = _haptics(tester);
      await pumpApp(tester, _badge(audio: true));
      expect(_prompt, findsNothing);
      expect(haptics, isEmpty);
    });

    testWidgets('connected in the phone’s settings, while the app was in the background (AC3)', (tester) async {
      final haptics = _haptics(tester);
      final link = _badge();
      await pumpApp(tester, link);
      leaveApp(tester);
      await settle(tester);
      expect(link.connectedId, isNull);
      link.pushStatus(status());
      returnToApp(tester);
      await settle(tester, 2000);
      expect(find.text('Connected'), findsOneWidget);
      expect(_prompt, findsNothing);
      expect(haptics, <Object?>[_success]);
    });

    testWidgets('reduce motion: it changes at once', (tester) async {
      tester.platformDispatcher.accessibilityFeaturesTestValue = const FakeAccessibilityFeatures(disableAnimations: true);
      addTearDown(tester.platformDispatcher.clearAccessibilityFeaturesTestValue);
      final link = _badge();
      await pumpApp(tester, link);
      link.pushStatus(status());
      await tester.pump();
      await tester.pump();
      await tester.pump();
      expect(_prompt, findsNothing);
      expect(tester.takeException(), isNull);
    });
  });

  group('The way to Bluetooth settings (AC4)', () {
    testWidgets('Android: a button', (tester) async {
      final phone = FakePhone();
      await pumpApp(tester, _badge(), phone: phone);
      expect(find.textContaining('in this phone’s Bluetooth settings'), findsOneWidget);
      await tapKey(tester, 'bluetooth-settings-button');
      expect(phone.calls, <String>['bluetooth settings']);
    });

    testWidgets('iPhone: the path as text and no button, on Live and in the first run', (tester) async {
      final path = find.textContaining('On this phone, go to Settings > Bluetooth');
      final link = _badge();
      final phone = FakePhone(isAndroid: false);
      await _pair(tester, link, MemoryStore(), phone: phone);
      expect(_step, findsOneWidget);
      expect(path, findsOneWidget);
      expect(_button, findsNothing);
      await tapKey(tester, 'skip-sound-button');
      expect(_prompt, findsOneWidget);
      expect(path, findsOneWidget);
      expect(_button, findsNothing);
      expect(phone.calls, isEmpty);
    });

    testWidgets('the channel call that MainActivity answers', (tester) async {
      const channel = MethodChannel('fony_bitman/phone');
      final calls = <String>[];
      tester.binding.defaultBinaryMessenger.setMockMethodCallHandler(channel, (call) async {
        calls.add(call.method);
        return null;
      });
      addTearDown(() => tester.binding.defaultBinaryMessenger.setMockMethodCallHandler(channel, null));
      await const ChannelPhonePort().openBluetoothSettings();
      expect(calls, <String>['openBluetoothSettings']);
    });
  });

  group('First run, step 2 (AC5..AC7)', () {
    testWidgets('comes after pairing, opens the settings, ends by itself and is remembered', (tester) async {
      final haptics = _haptics(tester);
      final phone = FakePhone();
      final store = MemoryStore();
      final link = _badge();
      await pumpApp(tester, link, store: store, phone: phone);
      expect(find.text('STEP 1 OF 2'), findsOneWidget);
      await settle(tester, 1000);
      await tapKey(tester, 'pair-button');
      expect(_step, findsOneWidget);
      expect(find.byType(HomeShell), findsNothing);
      expect(find.text('STEP 2 OF 2'), findsOneWidget);
      expect(find.text('Waiting for your phone'), findsOneWidget);
      expect(store.values, isNot(contains('sound')));
      await tapKey(tester, 'bluetooth-settings-button');
      expect(phone.calls, <String>['bluetooth settings']);

      haptics.clear();
      link.pushStatus(status());
      await settle(tester);
      expect(_step, findsNothing);
      expect(find.byType(HomeShell), findsOneWidget);
      expect(_prompt, findsNothing);
      expect(haptics, <Object?>[_success]);
      expect(store.values['sound'], 'true');
    });

    testWidgets('skipped: Live has the prompt, and pairing again never brings the step back (AC6)', (tester) async {
      final store = MemoryStore();
      final link = _badge();
      await _pair(tester, link, store);
      await tapKey(tester, 'skip-sound-button');
      expect(find.byType(HomeShell), findsOneWidget);
      expect(_prompt, findsOneWidget);
      expect(store.values['sound'], 'true');

      await tapKey(tester, 'tab-device');
      await tapKey(tester, 'row-phones');
      await tapKey(tester, 'forget-phones-button');
      await tapKey(tester, 'dialog-confirm');
      await settle(tester, 1500);
      expect(find.byType(ConnectScreen), findsOneWidget);
      expect(find.text('PAIR YOUR BADGE'), findsOneWidget);
      await tapKey(tester, 'pair-button');
      expect(_step, findsNothing);
      expect(find.byType(HomeShell), findsOneWidget);
    });

    testWidgets('a stored skip counts after a restart of the app', (tester) async {
      await _pair(tester, _badge(), MemoryStore(<String, String>{'sound': 'true'}));
      expect(_step, findsNothing);
      expect(_prompt, findsOneWidget);
    });

    testWidgets('audio that is already there when pairing: no step, and remembered', (tester) async {
      final store = MemoryStore();
      final link = _badge(audio: true);
      await pumpApp(tester, link, store: store);
      await settle(tester, 1000);
      expect(link.connectedId, 'A');
      expect(store.values, isNot(contains('sound'))); // not our badge yet
      await tapKey(tester, 'pair-button');
      expect(_step, findsNothing);
      expect(find.byType(HomeShell), findsOneWidget);
      expect(store.values['sound'], 'true');
    });

    testWidgets('a remembered badge never shows it; audio seen on Live is remembered', (tester) async {
      final store = rememberedStore();
      final link = _badge();
      await pumpApp(tester, link, store: store);
      expect(_step, findsNothing);
      expect(store.values, isNot(contains('sound')));
      link.pushStatus(status());
      await settle(tester);
      expect(store.values['sound'], 'true');
    });

    testWidgets('it survives the way to the phone’s settings and back, with and without audio (AC7)', (tester) async {
      final haptics = _haptics(tester);
      final link = _badge();
      await _pair(tester, link, MemoryStore());
      link
        ..connectError = const BadgeLinkException('gone')
        ..dropLink();
      await settle(tester);
      expect(find.text('Reconnecting to your badge…'), findsOneWidget);
      link.connectError = null;
      leaveApp(tester);
      await settle(tester);
      returnToApp(tester);
      await settle(tester, 2000);
      expect(_step, findsOneWidget);
      expect(find.text('Waiting for your phone'), findsOneWidget);

      haptics.clear();
      leaveApp(tester);
      await settle(tester);
      link.pushStatus(status());
      returnToApp(tester);
      await settle(tester, 2000);
      expect(find.byType(HomeShell), findsOneWidget);
      expect(haptics, <Object?>[_success]);
    });

    testWidgets('Bluetooth switched off opens Connect; then the step goes on (AC7, SR6)', (tester) async {
      final link = _badge();
      await _pair(tester, link, MemoryStore());
      link.bluetooth = PhoneBluetooth.off;
      await settle(tester);
      expect(find.byType(ConnectScreen), findsOneWidget);
      link.bluetooth = PhoneBluetooth.ready;
      await settle(tester, 3000);
      expect(_step, findsOneWidget);
    });
  });

  testWidgets('44 pt labelled targets, on Live and in the first run (U10)', (tester) async {
    final handle = tester.ensureSemantics();
    await _pair(tester, _badge(), MemoryStore());
    expect(_step, findsOneWidget);
    await expectLater(tester, meetsGuideline(iOSTapTargetGuideline));
    await expectLater(tester, meetsGuideline(labeledTapTargetGuideline));
    await tapKey(tester, 'skip-sound-button');
    await tester.ensureVisible(_button);
    await settle(tester);
    await expectLater(tester, meetsGuideline(iOSTapTargetGuideline));
    await expectLater(tester, meetsGuideline(labeledTapTargetGuideline));
    handle.dispose();
  });
}
