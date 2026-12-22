import 'dart:async';

import 'package:flutter/semantics.dart';
import 'package:flutter/services.dart';
import 'package:flutter_test/flutter_test.dart';
import 'package:material_ui/material_ui.dart';

import 'package:fony_bitman/app/extras.dart';
import 'package:fony_bitman/app/store.dart';
import 'package:fony_bitman/badge_link.dart';
import 'package:fony_bitman/protocol.dart';
import 'package:fony_bitman/screens/connect_screen.dart';
import 'package:fony_bitman/screens/device_screen.dart';
import 'package:fony_bitman/screens/home_shell.dart';
import 'package:fony_bitman/ui/catalog.dart';
import 'package:fony_bitman/ui/components.dart';
import 'package:fony_bitman/ui/led_views.dart';
import 'package:fony_bitman/ui/sliders.dart';

import 'support.dart';

FakeBadgeLink _badge({BadgeStatus? now}) =>
    FakeBadgeLink(badges: const <FoundBadge>[badgeA], status: now ?? status());

class _Volume implements VolumeControl {
  final List<(int, bool)> volumes = <(int, bool)>[];
  final List<bool> mutes = <bool>[];

  @override
  void setMuted(bool muted) => mutes.add(muted);

  @override
  void setVolume(int volume, {required bool done}) => volumes.add((volume, done));
}

/// Counts open PADS subscriptions.
class _PadsLink extends FakeBadgeLink {
  _PadsLink() : super(badges: const <FoundBadge>[badgeA], status: status());

  int open = 0;

  @override
  Stream<PadReadings> padReadings() {
    late StreamController<PadReadings> c;
    StreamSubscription<PadReadings>? sub;
    c = StreamController<PadReadings>(
      onListen: () {
        open++;
        sub = super.padReadings().listen(c.add);
      },
      onCancel: () {
        open--;
        return sub?.cancel();
      },
    );
    return c.stream;
  }
}

PadReadings _pads(int raw, {bool pressed = false}) => PadReadings(
    raw: List<int>.filled(padCount, raw), pressed: List<bool>.filled(padCount, pressed), mask: pressed ? 0x3F : 0);

void main() {
  group('Connect', () {
    testWidgets('first run: picks the strongest badge, shows the pairing countdown, pairs and remembers it',
        (tester) async {
      final store = MemoryStore();
      final link = FakeBadgeLink(badges: const <FoundBadge>[badgeB, badgeA], status: status(pairing: 52));
      await pumpApp(tester, link, store: store);
      expect(find.byType(ConnectScreen), findsOneWidget);
      expect(find.text('Hold Play\nfor three\nseconds.'), findsOneWidget);
      await settle(tester, 1000);
      expect(link.connectedId, 'A');
      expect(find.textContaining('Ready to pair · 5'), findsOneWidget);
      expect(link.settingsWrites, isEmpty);

      await tapKey(tester, 'pair-button');
      expect(find.byType(HomeShell), findsOneWidget);
      expect(find.text('Connected'), findsOneWidget);
      expect(store.values['badge'], contains('"A"'));
    });

    testWidgets('the countdown runs down between notifications (M8)', (tester) async {
      await pumpApp(tester, _badge(now: status(pairing: 30)), store: MemoryStore());
      await settle(tester, 1000);
      final before = tester.widget<Text>(find.textContaining('Ready to pair')).data!;
      await settle(tester, 3000);
      final after = tester.widget<Text>(find.textContaining('Ready to pair')).data!;
      int secs(String s) => int.parse(RegExp(r'(\d+) s').firstMatch(s)!.group(1)!);
      expect(secs(before) - secs(after), 3);
    });

    testWidgets('another badge can be picked', (tester) async {
      final link = FakeBadgeLink(badges: const <FoundBadge>[badgeA, badgeB], status: status());
      await pumpApp(tester, link, store: MemoryStore());
      await settle(tester, 1000);
      await tapKey(tester, 'badge-B');
      await tapKey(tester, 'pair-button');
      expect(link.connectedId, 'B');
      expect(find.byType(HomeShell), findsOneWidget);
    });

    testWidgets('a refusal explains what to do; trying again works', (tester) async {
      final link = _badge()..refusePairing = true;
      await pumpApp(tester, link, store: MemoryStore());
      await settle(tester, 1000);
      await tapKey(tester, 'pair-button');
      expect(find.text('Hold Play,\nthen try\nagain.'), findsOneWidget);
      expect(find.text('Try again'), findsOneWidget);
      link.refusePairing = false;
      await tapKey(tester, 'pair-button');
      expect(find.byType(HomeShell), findsOneWidget);
    });

    testWidgets('an unpaired link that drops is opened again, without leaving Connect (M8)', (tester) async {
      final link = _badge(now: status(pairing: 40));
      await pumpApp(tester, link, store: MemoryStore());
      await settle(tester, 1000);
      expect(link.connectCount, 1);
      link.dropLink();
      await settle(tester, 2500);
      expect(link.connectCount, 2);
      expect(find.byType(ConnectScreen), findsOneWidget);
      await tapKey(tester, 'pair-button');
      expect(find.byType(HomeShell), findsOneWidget);
    });

    testWidgets('Bluetooth off is said in plain words, and help opens', (tester) async {
      await pumpApp(tester, _NoBluetooth(), store: MemoryStore());
      expect(find.text('Bluetooth is off. Turn it on to find your badge.'), findsOneWidget);
      expect(tester.widget<PrimaryButton>(find.byKey(const Key('pair-button'))).onTap, isNull);
      await tapKey(tester, 'help-button');
      expect(find.text('Finding your badge'), findsOneWidget);
    });
  });

  group('Connection', () {
    testWidgets('a remembered badge reconnects at launch without Connect (N1)', (tester) async {
      final link = _badge();
      await pumpApp(tester, link);
      expect(link.connectedId, 'A');
      expect(find.byType(HomeShell), findsOneWidget);
      expect(find.text('Connected'), findsOneWidget);
    });

    testWidgets('a lost link dims the controls, goes Offline, then Connect; a badge that returns connects by itself '
        '(N2..N4)', (tester) async {
      final link = _badge();
      await pumpApp(tester, link);
      link
        ..connectError = const BadgeLinkException('gone')
        ..badges = <FoundBadge>[]
        ..dropLink();
      await settle(tester);
      expect(find.text('Reconnecting…'), findsOneWidget);
      await tester.tap(find.byKey(const Key('mode-card-2')), warnIfMissed: false);
      await settle(tester);
      expect(link.settingsWrites, isEmpty);
      await settle(tester, 20000);
      expect(find.text('Offline'), findsOneWidget);
      expect(link.connectCount, inInclusiveRange(5, 9));
      await settle(tester, 40000);
      expect(find.byType(ConnectScreen), findsOneWidget);
      expect(find.text('Can’t find\nyour badge.'), findsOneWidget);
    });

    testWidgets('it comes back when the link returns, with the badge’s settings (N3)', (tester) async {
      final link = _badge();
      await pumpApp(tester, link);
      link.dropLink();
      link.setStoredSettings(BadgeSettings(mode: 3));
      await settle(tester, 1500);
      expect(find.text('Connected'), findsOneWidget);
      expect(tester.widget<Text>(find.byKey(const Key('hero-title'))).data, 'Comets');
    });

    testWidgets('tapping the chip while offline finds the badge again by itself (N4)', (tester) async {
      final link = _badge();
      await pumpApp(tester, link);
      link.connectError = const BadgeLinkException('gone');
      link.dropLink();
      await settle(tester);
      link.connectError = null;
      await tester.tap(find.byType(LinkChip));
      await settle(tester, 1000);
      expect(find.byType(HomeShell), findsOneWidget);
      expect(find.text('Connected'), findsOneWidget);
    });

    testWidgets('a badge that forgot this phone leads to Connect (N5)', (tester) async {
      final link = _badge()..refusePairing = true;
      await pumpApp(tester, link);
      expect(find.text('Hold Play,\nthen try\nagain.'), findsOneWidget);
    });
  });

  group('Live', () {
    testWidgets('choosing a mode changes the title at once and writes it', (tester) async {
      final link = _badge();
      link.pushStatus(status(idleAnim: 4));
      await pumpApp(tester, link);
      await tester.tap(find.byKey(const Key('mode-card-2')));
      await tester.pump();
      expect(find.text('Rainbow'), findsNWidgets(2));
      await settle(tester);
      expect(link.storedSettings.mode, 2);
      expect(find.byType(LedMeter), findsOneWidget);
    });

    testWidgets('dragging brightness coalesces writes and ends on the released value (W2, W3)', (tester) async {
      final link = _badge();
      await pumpApp(tester, link);
      final slider = find.byKey(const Key('brightness-slider'));
      final finger = await tester.startGesture(tester.getCenter(slider));
      for (var i = 0; i < 50; i++) {
        await finger.moveBy(const Offset(-3, 0));
        await tester.pump(const Duration(milliseconds: 16));
      }
      expect(link.settingsWrites.length, inInclusiveRange(6, 10));
      final shown = tester.widget<FillSlider>(slider).value;
      await finger.up();
      await settle(tester);
      expect(link.settingsWrites.last[2], shown);
      expect(shown, closeTo(255 - 247 * 150 / 342, 3));
    });

    testWidgets('dragging far left stops at the badge’s minimum', (tester) async {
      final link = _badge();
      await pumpApp(tester, link);
      await tester.drag(find.byKey(const Key('brightness-slider')), const Offset(-2000, 0));
      await settle(tester);
      expect(link.storedSettings.brightness, 8);
    });

    testWidgets('shows everything STATUS reports (U3)', (tester) async {
      final link = _badge();
      await pumpApp(tester, link);
      expect(find.text('LIVE · MUSIC'), findsOneWidget);
      expect(find.text('Playing · Volume 45%'), findsOneWidget);
      link.pushStatus(status(playing: false, muted: true, idleAnim: 5));
      await settle(tester);
      expect(find.text('Paused · Muted'), findsOneWidget);
      expect(find.text('Fire'), findsOneWidget);
      link.pushStatus(status(a2dp: false, playing: false));
      await settle(tester);
      expect(find.text('No phone playing'), findsOneWidget);
    });

    testWidgets('a mode chosen with the pads is shown (W6)', (tester) async {
      final link = _badge();
      await pumpApp(tester, link);
      link.setStoredSettings(BadgeSettings(mode: 1));
      link.pushStatus(status(mode: 1));
      await settle(tester, 1000);
      expect(tester.widget<Text>(find.byKey(const Key('hero-title'))).data, 'Classic');
      expect(link.settingsWrites, isEmpty);
    });

    testWidgets('the rail shows only the modes the badge has (U6)', (tester) async {
      await pumpApp(tester, _badge(now: status(modes: 2)));
      expect(find.byKey(const Key('mode-card-1')), findsOneWidget);
      expect(find.byKey(const Key('mode-card-2')), findsNothing);
    });

    testWidgets('the band modes can be chosen; modes this app has no name for are not offered (U6, Y12)',
        (tester) async {
      final link = _badge(now: status(modes: 9));
      await pumpApp(tester, link);
      expect(find.byKey(const Key('mode-card-7')), findsNothing);
      await tester.drag(find.byKey(const Key('mode-card-0')), const Offset(-900, 0));
      await settle(tester);
      await tapKey(tester, 'mode-card-6');
      expect(link.storedSettings.mode, 6);
      expect(tester.widget<Text>(find.byKey(const Key('hero-title'))).data, 'Mirror');
    });

    test('before STATUS is read only the four oldest modes are offered', () => expect(visibleModeCount(null), 4));

    testWidgets('a refused write is explained and undone', (tester) async {
      final link = _badge();
      await pumpApp(tester, link);
      link.refusePairing = true;
      await tapKey(tester, 'mode-card-2');
      expect(find.textContaining('doesn’t know this phone'), findsOneWidget);
      expect(tester.widget<Text>(find.byKey(const Key('hero-title'))).data, 'Gradient');
    });

    testWidgets('volume, mute and transport appear only with a port (U5)', (tester) async {
      await pumpApp(tester, _badge());
      expect(find.byKey(const Key('volume-slider')), findsNothing);
      expect(find.byKey(const Key('mute-button')), findsNothing);
      await tester.pumpWidget(const SizedBox());

      final volume = _Volume();
      await pumpApp(tester, _badge(), extras: (_, _, _) => BadgeExtras(volume: volume));
      await tester.drag(find.byKey(const Key('volume-slider')), const Offset(60, 0));
      await tapKey(tester, 'mute-button');
      expect(volume.volumes.last.$2, isTrue);
      expect(volume.volumes.last.$1, greaterThan(57));
      expect(volume.mutes, <bool>[true]);
    });
  });

  group('Studio', () {
    testWidgets('every music slider writes its field', (tester) async {
      final link = _badge();
      await pumpApp(tester, link);
      await tapKey(tester, 'tab-studio');
      for (final (key, byte) in const <(String, int)>[
        ('fall-speed-slider', 3), ('peak-hold-slider', 4), ('comet-speed-slider', 5),
        ('beat-sensitivity-slider', 6), ('classic-period-slider', 7),
      ]) {
        final before = link.storedSettings.encode()[byte];
        final slider = find.byKey(Key(key));
        await tester.ensureVisible(slider);
        await tester.pump();
        await tester.drag(slider, const Offset(70, 0));
        await settle(tester);
        expect(link.storedSettings.encode()[byte], greaterThan(before), reason: key);
      }
    });

    testWidgets('idle: pick an animation; minutes only for Cycle all (U4)', (tester) async {
      final link = _badge(now: status(a2dp: false, playing: false));
      await pumpApp(tester, link);
      await tapKey(tester, 'tab-studio');
      await tapKey(tester, 'segment-idle');
      expect(find.text('LIVE ON BADGE'), findsOneWidget);
      expect(find.byKey(const Key('idle-cycle-min-slider')), findsOneWidget);
      await tapKey(tester, 'idle-mode-card-5');
      expect(link.settingsWrites.last.length, 20);
      expect(link.storedSettings.idleAnim, 5);
      expect(find.byKey(const Key('idle-cycle-min-slider')), findsNothing);
      expect(find.byKey(const Key('idle-speed-slider')), findsOneWidget);
      expect(find.byKey(const Key('idle-brightness-slider')), findsOneWidget);
      await tapKey(tester, 'idle-mode-card-cycle');
      expect(link.storedSettings.idleAnim, idleCycleAll);
    });

    testWidgets('presets: save, change, apply, delete; pads and volume step are left alone (S2)', (tester) async {
      final link = _badge()..setStoredSettings(BadgeSettings(mode: 2, brightness: 80));
      final store = rememberedStore();
      await pumpApp(tester, link, store: store);
      await tapKey(tester, 'tab-studio');
      await tapKey(tester, 'preset-save');
      await tester.enterText(find.byKey(const Key('preset-name')), 'Party');
      await tester.pump();
      await tapKey(tester, 'preset-name-save');
      expect(store.values['presets'], contains('Party'));

      link.setStoredSettings(BadgeSettings(mode: 1, volStep: 3, touchHysteresis: 9));
      link.pushStatus(status(mode: 1));
      await settle(tester, 1000);
      await tapKey(tester, 'preset-Party');
      expect(link.storedSettings.mode, 2);
      expect(link.storedSettings.brightness, 80);
      expect(link.storedSettings.volStep, 3);
      expect(link.storedSettings.touchHysteresis, 9);

      await tapKey(tester, 'presets-edit');
      await tapKey(tester, 'preset-delete-Party');
      expect(store.values['presets'], '[]');
    });
  });

  group('Device', () {
    testWidgets('reset asks first, then sends 0x01 and shows the defaults', (tester) async {
      final link = _badge()..setStoredSettings(BadgeSettings(mode: 3));
      await pumpApp(tester, link);
      await tapKey(tester, 'tab-device');
      await tapKey(tester, 'row-reset');
      await tapKey(tester, 'dialog-cancel');
      expect(link.commands, isEmpty);
      await tapKey(tester, 'row-reset');
      await tapKey(tester, 'dialog-confirm');
      await settle(tester, 1000);
      expect(link.commands, <int>[commandResetSettings]);
      await tapKey(tester, 'tab-live');
      expect(tester.widget<Text>(find.byKey(const Key('hero-title'))).data, 'Gradient');
    });

    testWidgets('forget asks first, sends 0x02, forgets the badge and opens Connect, without reconnecting (M4)',
        (tester) async {
      final store = rememberedStore();
      final link = _badge()..badges = <FoundBadge>[];
      await pumpApp(tester, link, store: store);
      await tapKey(tester, 'tab-device');
      await tapKey(tester, 'row-phones');
      await tapKey(tester, 'forget-phones-button');
      await tapKey(tester, 'dialog-cancel');
      expect(link.commands, isEmpty);
      await tapKey(tester, 'forget-phones-button');
      await tapKey(tester, 'dialog-confirm');
      expect(link.commands, <int>[commandForgetAllPhones]);
      expect(find.byType(ConnectScreen), findsOneWidget);
      expect(find.byType(PhonesPage), findsNothing);
      expect(store.values.containsKey('badge'), isFalse);
      await settle(tester, 5000);
      expect(link.connectCount, 1);
    });

    testWidgets('the volume pad step', (tester) async {
      final link = _badge();
      await pumpApp(tester, link);
      await tapKey(tester, 'tab-device');
      await tapKey(tester, 'row-volume-step');
      await tester.drag(find.byKey(const Key('volume-step-slider')), const Offset(400, 0));
      await settle(tester);
      expect(link.storedSettings.volStep, 32);
    });

    testWidgets('pads: live readings only while open (U7), thresholds and the margin', (tester) async {
      final link = _PadsLink();
      await pumpApp(tester, link);
      await tapKey(tester, 'tab-device');
      expect(link.open, 0);
      await tapKey(tester, 'row-pads');
      expect(link.open, 1);
      link.pushPads(_pads(61, pressed: true));
      await settle(tester, 100);
      expect(tester.widget<Text>(find.byKey(const Key('pad-raw-0'))).data, '61');
      expect(find.byKey(const Key('pad-pressed-0')), findsOneWidget);
      for (final (key, byte) in <(String, int)>[
        for (var i = 0; i < padCount; i++) ('pad-threshold-slider-$i', 9 + i),
        ('hysteresis-slider', 15),
      ]) {
        final before = link.storedSettings.encode()[byte];
        await tester.scrollUntilVisible(find.byKey(Key(key)), 100, scrollable: find.byType(Scrollable).last);
        await tester.drag(find.byKey(Key(key)), const Offset(60, 0));
        await settle(tester);
        expect(link.storedSettings.encode()[byte], greaterThan(before), reason: key);
      }
      await tester.scrollUntilVisible(find.byKey(const Key('back-button')), -200,
          scrollable: find.byType(Scrollable).last);
      await tapKey(tester, 'back-button');
      expect(link.open, 0);
    });

    testWidgets('guided calibration writes the threshold and moves on; no touch can be retried (U8)', (tester) async {
      final link = _PadsLink();
      await pumpApp(tester, link);
      await tapKey(tester, 'tab-device');
      await tapKey(tester, 'row-pads');
      await tapKey(tester, 'calibrate-button');
      expect(find.text('Hands off.'), findsOneWidget);
      Future<void> feed(int raw, int n) async {
        for (var i = 0; i < n; i++) {
          link.pushPads(_pads(raw));
          await tester.pump(const Duration(milliseconds: 200));
        }
      }

      await feed(60, 10);
      expect(find.text('Touch\nPlay.'), findsOneWidget);
      await feed(20, 3);
      expect(find.text('Got it.'), findsOneWidget);
      await settle(tester, 1500);
      expect(link.storedSettings.touchThreshold, <int>[40, 20, 20, 20, 20, 20]);
      expect(find.text('Hands off.'), findsOneWidget);
      await feed(60, 10);
      await settle(tester, 10500);
      expect(find.text('No touch\nfelt.'), findsOneWidget);
      await tapKey(tester, 'calibrate-stop');
      expect(find.byKey(const Key('calibrate-button')), findsOneWidget);
    });
  });

  group('Firmware', () {
    testWidgets('no update card when up to date; reinstall is on the firmware page', (tester) async {
      final link = _badge()..infoBuild = 7;
      await pumpApp(tester, link, bundle: firmware());
      await tapKey(tester, 'tab-device');
      expect(find.byType(UpdateCard), findsNothing);
      await tapKey(tester, 'row-firmware');
      expect(find.text('Your badge is up to date.'), findsOneWidget);
      expect(find.byKey(const Key('ota-reinstall-button')), findsOneWidget);
    });

    testWidgets('an update runs to the end, confirms the new firmware and the app is connected again', (tester) async {
      final link = _badge();
      await pumpApp(tester, link, bundle: firmware());
      await tapKey(tester, 'tab-device');
      await tapKey(tester, 'ota-update-button');
      expect(find.textContaining('Stop the music'), findsOneWidget);
      await tapKey(tester, 'dialog-confirm');
      await settleReal(tester);
      expect(find.text('All done'), findsOneWidget);
      expect(link.otaControlWrites.last, <int>[otaCommandConfirm]);
      expect(link.infoBuild, 7);
      await tapKey(tester, 'ota-done-button');
      expect(find.byType(UpdateCard), findsNothing);
      await tapKey(tester, 'tab-live');
      await tapKey(tester, 'mode-card-1');
      expect(link.storedSettings.mode, 1);
    });

    testWidgets('music playing on the badge: says so and offers to try again', (tester) async {
      final link = _badge()..otaPlaying = true;
      await pumpApp(tester, link, bundle: firmware());
      await tapKey(tester, 'tab-device');
      await tapKey(tester, 'ota-update-button');
      await tapKey(tester, 'dialog-confirm');
      await settleReal(tester, 500);
      expect(find.text('Stop the music on the badge first.'), findsOneWidget);
      link.otaPlaying = false;
      await tapKey(tester, 'ota-retry-button');
      await settleReal(tester);
      expect(find.text('All done'), findsOneWidget);
    });

    testWidgets('a running update cannot be left, only cancelled (M1)', (tester) async {
      final link = _badge()..otaHangReads = true;
      await pumpApp(tester, link, bundle: firmware());
      await tapKey(tester, 'tab-device');
      await tapKey(tester, 'ota-update-button');
      await tapKey(tester, 'dialog-confirm');
      expect(find.text('Getting ready'), findsOneWidget);
      await tester.binding.handlePopRoute();
      await settle(tester);
      expect(find.text('Getting ready'), findsOneWidget);
      link.dropLink(); // the updater owns the link: no reconnect behind its back
      await settle(tester, 3000);
      expect(link.connectCount, 1);
      await settleReal(tester, 9000);
      expect(find.text('Update stopped'), findsOneWidget);
    });
  });

  group('Accessibility (U10, U11)', () {
    testWidgets('sliders can be read and adjusted', (tester) async {
      final handle = tester.ensureSemantics();
      final link = _badge();
      await pumpApp(tester, link);
      final node = tester.getSemantics(find.bySemanticsLabel('Brightness'));
      expect(node.value, '100%');
      node.owner!.performAction(node.id, SemanticsAction.decrease);
      await settle(tester);
      expect(link.storedSettings.brightness, 242);
      handle.dispose();
    });

    for (final (tab, extra) in const <(String, String?)>[
      ('live', null), ('studio', null), ('studio', 'segment-idle'), ('device', null), ('device', 'row-pads'),
      ('device', 'row-phones'), ('device', 'row-firmware'), ('device', 'row-about'),
    ]) {
      testWidgets('$tab ${extra ?? ''}: 44 pt labelled targets; 130 % text does not overflow', (tester) async {
        final handle = tester.ensureSemantics();
        await pumpApp(tester, _badge(), bundle: firmware(), textScale: 1.3);
        if (tab != 'live') await tapKey(tester, 'tab-$tab');
        if (extra != null) await tapKey(tester, extra);
        expect(tester.takeException(), isNull);
        await expectLater(tester, meetsGuideline(iOSTapTargetGuideline));
        await expectLater(tester, meetsGuideline(labeledTapTargetGuideline));
        handle.dispose();
      });
    }

    testWidgets('Connect: 44 pt labelled targets; 130 % text does not overflow', (tester) async {
      final handle = tester.ensureSemantics();
      await pumpApp(tester, _badge(), store: MemoryStore(), textScale: 1.3);
      expect(tester.takeException(), isNull);
      await expectLater(tester, meetsGuideline(iOSTapTargetGuideline));
      await expectLater(tester, meetsGuideline(labeledTapTargetGuideline));
      handle.dispose();
    });

    testWidgets('mode changes give a selection click', (tester) async {
      final haptics = <Object?>[];
      tester.binding.defaultBinaryMessenger.setMockMethodCallHandler(SystemChannels.platform, (call) async {
        if (call.method == 'HapticFeedback.vibrate') haptics.add(call.arguments);
        return null;
      });
      await pumpApp(tester, _badge());
      await tapKey(tester, 'mode-card-1');
      expect(haptics, <Object?>['HapticFeedbackType.selectionClick']);
    });
  });
}

class _NoBluetooth extends FakeBadgeLink {
  @override
  Stream<List<FoundBadge>> scan() =>
      Stream<List<FoundBadge>>.error(const BluetoothNotReadyException('Bluetooth is off. Turn it on to find your badge.'));
}
