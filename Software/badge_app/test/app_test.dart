import 'dart:async';

import 'package:flutter/semantics.dart';
import 'package:flutter/services.dart';
import 'package:flutter_test/flutter_test.dart';
import 'package:material_ui/material_ui.dart';

import 'package:fony_bitman/app/player.dart';
import 'package:fony_bitman/app/store.dart';
import 'package:fony_bitman/badge_link.dart';
import 'package:fony_bitman/protocol.dart';
import 'package:fony_bitman/screens/connect_screen.dart';
import 'package:fony_bitman/screens/device_screen.dart';
import 'package:fony_bitman/screens/home_shell.dart';
import 'package:fony_bitman/ui/catalog.dart';
import 'package:fony_bitman/ui/components.dart';
import 'package:fony_bitman/ui/led_preview.dart';
import 'package:fony_bitman/ui/badge_illustration.dart';
import 'package:fony_bitman/ui/sliders.dart';

import 'support.dart';

FakeBadgeLink _badge({BadgeStatus? now}) =>
    FakeBadgeLink(badges: const <FoundBadge>[badgeA], status: now ?? status());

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

    group('two failed pairings in a row (SPEC-PAIR K46)', () {
      const advice = 'Turn\nBluetooth\noff and on.', window = 'Hold Play,\nthen try\nagain.';

      /// Connect with the badge's window open and pairings that fail.
      Future<FakeBadgeLink> failing(WidgetTester tester, {int pairing = 50, FakePhone? phone}) async {
        final link = FakeBadgeLink(badges: const <FoundBadge>[badgeA, badgeB], status: status(pairing: pairing))
          ..refusePairing = true;
        await pumpApp(tester, link, store: MemoryStore(), phone: phone);
        await settle(tester, 1000);
        return link;
      }

      testWidgets('suggest turning Bluetooth off and on, and a pairing that works ends it', (tester) async {
        final link = await failing(tester);
        await tapKey(tester, 'pair-button');
        expect(find.text(advice), findsNothing);
        await tapKey(tester, 'pair-button');
        expect(find.text(advice), findsOneWidget);
        expect(find.text('Try again'), findsOneWidget);
        expect(find.textContaining('off and on, hold Play'), findsOneWidget);

        link.pushStatus(status()); // the window closes: the advice stays, it says to hold Play again
        await settle(tester);
        expect(find.text(advice), findsOneWidget);
        link
          ..refusePairing = false
          ..pushStatus(status(pairing: 50));
        await tapKey(tester, 'pair-button');
        expect(find.byType(HomeShell), findsOneWidget);

        link
          ..refusePairing = true
          ..dropLink();
        await settle(tester, 3000);
        expect(find.byType(ConnectScreen), findsOneWidget);
        await tapKey(tester, 'pair-button');
        expect(find.text(advice), findsNothing, reason: 'the first failure since');
      });

      testWidgets('an iPhone is sent to Settings', (tester) async {
        await failing(tester, phone: FakePhone(isAndroid: false));
        await tapKey(tester, 'pair-button');
        await tapKey(tester, 'pair-button');
        expect(find.textContaining('off and on in Settings'), findsOneWidget);
      });

      for (final pairing in const <int>[0, 1, 2]) {
        testWidgets('refusals never do, $pairing s of the window left', (tester) async {
          final link = await failing(tester, pairing: pairing);
          for (var i = 0; i < 3; i++) {
            link.pushStatus(status(pairing: pairing));
            await tapKey(tester, 'pair-button');
            expect(find.text(window), findsOneWidget);
          }
          await settle(tester, 3000);
          expect(find.text(advice), findsNothing);
          expect(find.text(window), findsOneWidget);
        });
      }

      testWidgets('three seconds left count', (tester) async {
        final link = await failing(tester, pairing: 3);
        for (var i = 0; i < 2; i++) {
          link.pushStatus(status(pairing: 3));
          await tapKey(tester, 'pair-button');
        }
        expect(find.text(advice), findsOneWidget);
      });

      testWidgets('a window that closed while STATUS was silent is a refusal', (tester) async {
        final link = await failing(tester);
        await tapKey(tester, 'pair-button');
        await settle(tester, 3000); // connected again, 50 s left
        link.currentStatus = status(); // no notification tells
        await tapKey(tester, 'pair-button');
        expect(find.text(advice), findsNothing);
        expect(find.text(window), findsOneWidget);

        await settle(tester, 3000);
        link.currentStatus = status(pairing: 50); // opened again, as silently
        await tapKey(tester, 'pair-button');
        expect(find.text(advice), findsOneWidget, reason: 'the second real failure');
      });

      testWidgets('nothing counts when STATUS cannot be read', (tester) async {
        final link = _StatusFails();
        await pumpApp(tester, link, store: MemoryStore());
        await settle(tester, 1000);
        for (var i = 0; i < 3; i++) {
          link.fails = true;
          await tapKey(tester, 'pair-button');
          link.fails = false;
          await settle(tester, 3000);
        }
        expect(link.failed, 3);
        expect(find.text(advice), findsNothing);
        await tapKey(tester, 'pair-button');
        expect(find.text(advice), findsNothing, reason: 'the first that counts');
      });

      testWidgets('a refusal in between shows its own words and does not start the count again', (tester) async {
        final link = await failing(tester);
        await tapKey(tester, 'pair-button');
        await tapKey(tester, 'pair-button');
        link.pushStatus(status());
        await tapKey(tester, 'pair-button');
        expect(find.text(window), findsOneWidget);
        expect(find.text(advice), findsNothing);
        link.pushStatus(status(pairing: 50));
        await tapKey(tester, 'pair-button');
        expect(find.text(advice), findsOneWidget);
      });

      testWidgets('a link lost while pairing counts', (tester) async {
        final link = _PairingHangs();
        await pumpApp(tester, link, store: MemoryStore());
        await settle(tester, 1000);
        for (var i = 0; i < 2; i++) {
          await tapKey(tester, 'pair-button');
          expect(find.text('Pairing…'), findsOneWidget);
          link.dropLink();
          await settle(tester, 3000);
        }
        expect(find.text(advice), findsOneWidget);
        link.finish();
      });

      testWidgets('switching Bluetooth off starts the count again', (tester) async {
        final link = await failing(tester);
        await tapKey(tester, 'pair-button');
        await tapKey(tester, 'pair-button');
        link.bluetooth = PhoneBluetooth.off;
        await settle(tester);
        expect(find.text('Bluetooth\nis off.'), findsOneWidget);
        link.bluetooth = PhoneBluetooth.ready;
        await settle(tester, 3000);
        expect(find.text(advice), findsNothing);
        link.pushStatus(status(pairing: 50));
        await tapKey(tester, 'pair-button');
        expect(find.text(advice), findsNothing);
      });

      testWidgets('so does picking another badge', (tester) async {
        await failing(tester);
        await tapKey(tester, 'pair-button');
        await tapKey(tester, 'badge-B');
        await settle(tester);
        await tapKey(tester, 'pair-button');
        expect(find.text(advice), findsNothing);
        await tapKey(tester, 'pair-button');
        expect(find.text(advice), findsOneWidget);
      });

      testWidgets('help keeps its sentence and tells the way out on the badge', (tester) async {
        await failing(tester);
        await tapKey(tester, 'help-button');
        expect(find.textContaining('turn your phone’s Bluetooth off and on'), findsOneWidget);
        expect(find.textContaining('hold Rewind and Mute together for ten seconds'), findsOneWidget);
      });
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
      await pumpApp(tester, _badge()..bluetooth = PhoneBluetooth.off, store: MemoryStore());
      expect(find.text('Bluetooth\nis off.'), findsOneWidget);
      expect(find.byKey(const Key('pair-button')), findsNothing);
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

    for (final picked in const <bool>[true, false]) {
      testWidgets('Connect, remembered badge seen late: ${picked ? 'the badge the person picked wins' : 'it connects'} '
          '(N4, N10)', (tester) async {
        final link = _ScanLink();
        addTearDown(link.seen.close);
        await pumpApp(tester, link);
        link
          ..connectError = const BadgeLinkException('gone')
          ..dropLink();
        await settle(tester);
        await tester.tap(find.byType(LinkChip));
        link.connectError = null;
        await settle(tester, 100);
        link.seen.add(const <FoundBadge>[badgeB]);
        await settle(tester, 1000);
        expect(link.connectedId, 'B'); // picked for them, to show the countdown
        if (picked) await tapKey(tester, 'badge-B');
        link.seen.add(const <FoundBadge>[badgeB, badgeA]);
        await settle(tester, 1000);
        expect(link.connectedId, picked ? 'B' : 'A');
        expect(find.byType(picked ? ConnectScreen : HomeShell), findsOneWidget);
      });
    }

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
      expect(find.byType(BadgeIllustration), findsOneWidget);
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
      final link = withoutPlayer(_badge());
      await pumpApp(tester, link);
      expect(find.text('LIVE · MUSIC'), findsOneWidget);
      expect(find.text('Playing · Volume 45%'), findsOneWidget);
      link.pushStatus(status(playing: false, muted: true, idleAnim: 5));
      await settle(tester);
      expect(find.text('Paused · Muted'), findsOneWidget);
      expect(find.text('Fire'), findsOneWidget);
      link.pushStatus(status(a2dp: false, playing: false));
      await settle(tester);
      expect(find.text('Connect for sound'), findsOneWidget); // AC1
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
  });

  group('Player (section P)', () {
    testWidgets('old firmware: no volume, transport, card or sleep timer (P1)', (tester) async {
      await pumpApp(tester, withoutPlayer(_badge()));
      for (final key in const <String>['volume-slider', 'mute-button', 'play-button', 'track-title']) {
        expect(find.byKey(Key(key)), findsNothing, reason: key);
      }
      expect(find.text('Sound'), findsOneWidget);
      await tapKey(tester, 'tab-device');
      expect(find.byKey(const Key('row-sleep')), findsNothing);
    });

    testWidgets('each control needs its own bit (P1, PA7)', (tester) async {
      final link = _badge()..playerState = const PlayerState(capabilities: 0x04);
      link.nowPlaying = const NowPlaying(title: 'Song');
      await pumpApp(tester, link);
      expect(find.text('Song'), findsOneWidget);
      expect(find.byKey(const Key('play-button')), findsNothing);
      expect(find.byKey(const Key('volume-slider')), findsNothing);
      expect(find.text('Sound'), findsOneWidget);
    });

    testWidgets('track, transport and mute (P4, P5)', (tester) async {
      final link = _badge();
      await pumpApp(tester, link);
      expect(find.text('Playing'), findsOneWidget); // no metadata
      link.pushNowPlaying(const NowPlaying(duration: Duration(minutes: 3)));
      await settle(tester, 100);
      expect(find.text('Playing'), findsOneWidget);
      link.pushNowPlaying(const NowPlaying(title: 'Not Provided')); // Android without a track (PA17)
      await settle(tester, 100);
      expect(find.text('Not Provided'), findsNothing);
      expect(find.text('Playing'), findsOneWidget);
      link.pushNowPlaying(const NowPlaying(title: 'Déjà Vu', artist: 'CSNY'));
      await settle(tester, 100);
      expect(find.text('Déjà Vu'), findsOneWidget);
      expect(find.text('CSNY'), findsOneWidget);
      expect(find.text('Sound'), findsNothing);
      for (final key in const <String>['play-button', 'next-button', 'previous-button', 'mute-button']) {
        await tapKey(tester, key);
      }
      expect(link.commandWrites, <List<int>>[[0x20], [0x21], [0x22], [0x23]]);
      expect(find.text('MUTED'), findsOneWidget);
      link.pushStatus(status(a2dp: false, playing: false));
      await settle(tester);
      expect(find.byKey(const Key('play-button')), findsNothing); // the badge would ignore it
      expect(find.text('Connect for sound'), findsOneWidget); // AC1
    });

    testWidgets('dragging the volume writes ten times a second at most and ends on the released value (P3)',
        (tester) async {
      final link = _badge();
      await pumpApp(tester, link);
      final slider = find.byKey(const Key('volume-slider'));
      await tester.ensureVisible(slider);
      await tester.pump();
      final finger = await tester.startGesture(tester.getCenter(slider));
      for (var i = 0; i < 50; i++) {
        await finger.moveBy(const Offset(1.5, 0));
        await tester.pump(const Duration(milliseconds: 16));
      }
      expect(link.commandWrites.length, inInclusiveRange(6, 10));
      final shown = tester.widget<FillSlider>(slider).value;
      await finger.up();
      await settle(tester);
      expect(link.commandWrites.last, <int>[0x24, shown]);
      expect(tester.widget<FillSlider>(slider).value, shown);
      await settle(tester, 1500); // the hold after a release
      link.pushStatus(status(volume: 20)); // the phone's own volume keys
      await settle(tester, 100);
      expect(tester.widget<FillSlider>(slider).value, 20);
    });

    testWidgets('a volume the badge never reports is given up after 1.5 s (P3)', (tester) async {
      final link = _DeafLink();
      await pumpApp(tester, link);
      await tester.drag(find.byKey(const Key('volume-slider')), const Offset(60, 0));
      await settle(tester, 1000);
      expect(tester.widget<FillSlider>(find.byKey(const Key('volume-slider'))).value, greaterThan(57));
      await settle(tester, 1000);
      expect(tester.widget<FillSlider>(find.byKey(const Key('volume-slider'))).value, 57);
    });

    testWidgets('a failed command is explained once (PA9)', (tester) async {
      final link = _badge();
      await pumpApp(tester, link);
      link.refusePairing = true;
      await tapKey(tester, 'play-button');
      expect(find.textContaining('doesn’t know this phone'), findsOneWidget);
    });

    testWidgets('live frames: only while Live shows, flipped, preview when they stop (P6, PA8)', (tester) async {
      final link = _badge();
      await pumpApp(tester, link);
      BadgeIllustration badge() => tester.widget<BadgeIllustration>(find.byType(BadgeIllustration));
      expect(link.ledFramesSubscribed, isTrue);
      expect(badge().leds, isA<PreviewLedSource>());
      link.pushFrame(const LedFrame(<int>[1, 2, 3])); // not eight pixels
      await settle(tester, 100);
      expect(badge().leds, isA<PreviewLedSource>());
      link.pushFrame(const LedFrame(<int>[0xFF0000, 0, 0, 0, 0, 0, 0, 0x0000FF]));
      await settle(tester, 300);
      expect(badge().leds, isA<BadgeFrameSource>());
      final frame = badge().leds!.frameAt(1 << 50);
      expect((frame.pixels.first, frame.pixels.last), (0x0000FF, 0xFF0000)); // top, bottom
      await settle(tester, 2600);
      expect(badge().leds, isA<PreviewLedSource>());

      tester.binding.handleAppLifecycleStateChanged(AppLifecycleState.inactive);
      tester.binding.handleAppLifecycleStateChanged(AppLifecycleState.hidden);
      await tester.pump();
      expect(link.ledFramesSubscribed, isFalse);
      tester.binding.handleAppLifecycleStateChanged(AppLifecycleState.inactive);
      tester.binding.handleAppLifecycleStateChanged(AppLifecycleState.resumed);
      await settle(tester, 100);
      expect(link.ledFramesSubscribed, isTrue);
      await tapKey(tester, 'tab-device');
      expect(link.ledFramesSubscribed, isFalse);
      await tapKey(tester, 'tab-live');
      expect(link.ledFramesSubscribed, isTrue);
    });

    testWidgets('with live frames the title follows the idle animation (P7, PA6)', (tester) async {
      final link = _badge(now: status(a2dp: false, playing: false, idleAnim: 5));
      await pumpApp(tester, link);
      String title() => tester.widget<Text>(find.byKey(const Key('hero-title'))).data!;
      expect(title(), 'Gradient');
      link.pushFrame(LedFrame(List<int>.filled(8, 0x401000)));
      await settle(tester, 300);
      expect(title(), 'Fire');
      expect(find.text('LIVE · IDLE'), findsOneWidget);
      link.pushStatus(status(a2dp: false, playing: false, idleAnim: 11));
      await settle(tester, 300);
      expect(title(), 'Animation 12');
    });

    testWidgets('dimmed to off: Live says the lights are resting; dimmed keeps the name (SPEC-V3 VA13)', (tester) async {
      final link = _badge(now: status(playing: false, idleAnim: 5));
      await pumpApp(tester, link);
      String title() => tester.widget<Text>(find.byKey(const Key('hero-title'))).data!;
      link.pushFrame(LedFrame(List<int>.filled(8, 0x080200)));
      await settle(tester, 300);
      expect(title(), 'Fire', reason: 'dimmed, not off');

      const off = PlayerState(capabilities: PlayerState.allCapabilities, lightsOff: true);
      link
        ..pushPlayerState(off)
        ..pushFrame(LedFrame(List<int>.filled(8, 0)));
      await settle(tester, 300);
      expect(title(), 'Lights resting');
      expect(find.text('RESTING'), findsOneWidget);
      expect(find.bySemanticsLabel(RegExp('The badge lights are off')), findsOneWidget);
      await tapKey(tester, 'tab-studio');
      await tapKey(tester, 'segment-idle');
      expect(find.text('LIVE ON BADGE'), findsNothing);
      await tapKey(tester, 'tab-live');

      // Music shows its mode at once, whichever of STATUS and PLAYER comes first
      link.pushStatus(status());
      await settle(tester, 300);
      expect(title(), 'Gradient');
      link.pushStatus(status(playing: false, muted: true));
      await settle(tester, 300);
      expect(find.text('RESTING'), findsNothing, reason: 'the muted picture is not dimmed');

      // Any change from the app wakes them
      link
        ..pushStatus(status(playing: false, idleAnim: 5))
        ..pushPlayerState(off);
      await settle(tester, 300);
      expect(title(), 'Lights resting');
      await tapKey(tester, 'mode-card-2');
      expect(link.playerState.lightsOff, isFalse);
      expect(find.text('RESTING'), findsNothing);
    });

    testWidgets('connecting wakes dimmed lights, but not a badge asleep by its timer (SPEC-V3 VA11)', (tester) async {
      final link = _badge(now: status(playing: false))
        ..playerState = const PlayerState(
            capabilities: PlayerState.allCapabilities, sleepState: SleepState.asleep, sleepMinutesSet: 30, lightsOff: true);
      await pumpApp(tester, link);
      expect(link.playerState.lightsOff, isFalse);
      expect(link.playerState.sleepState, SleepState.asleep);
      expect(find.text('Lights resting'), findsOneWidget);
    });

    testWidgets('sleep timer: set, count down, asleep, wake (P8, PA5)', (tester) async {
      final link = _badge();
      await pumpApp(tester, link);
      await tapKey(tester, 'tab-device');
      await tapKey(tester, 'row-sleep');
      await tester.tap(find.text('30 min'));
      await settle(tester);
      expect(link.commandWrites.last, <int>[0x25, 30]);
      expect(find.text('30 min left'), findsOneWidget);
      await settle(tester, 61000);
      expect(find.text('29 min left'), findsOneWidget);
      link.pushPlayerState(const PlayerState(capabilities: 0x1F, sleepState: SleepState.asleep, sleepMinutesSet: 30));
      link.pushStatus(status(playing: false));
      await settle(tester, 100);
      expect(find.text('Asleep'), findsOneWidget);
      await tapKey(tester, 'tab-live');
      expect(find.text('RESTING'), findsOneWidget); // SPEC-V3 VA13, was ASLEEP
      expect(find.text('Lights resting'), findsOneWidget);
      expect(find.textContaining('Touch a pad'), findsOneWidget);
      await tapKey(tester, 'tab-device');
      await tapKey(tester, 'row-sleep');
      await tester.tap(find.text('Wake the lights'));
      await settle(tester);
      expect(link.commandWrites.last, <int>[0x26]);
      expect(find.text('Off'), findsOneWidget);
    });

    testWidgets('while reconnecting the controls stay, dimmed; an older badge then removes them (PA3)', (tester) async {
      final link = _badge();
      await pumpApp(tester, link);
      link
        ..connectError = const BadgeLinkException('gone')
        ..dropLink();
      await settle(tester);
      expect(link.ledFramesSubscribed, isFalse);
      expect(find.byKey(const Key('volume-slider')), findsOneWidget);
      link
        ..connectError = null
        ..playerState = PlayerState.unsupported;
      await settle(tester, 5000);
      expect(find.text('Connected'), findsOneWidget);
      expect(find.byKey(const Key('volume-slider')), findsNothing);
    });
  });

  group('Drags that do not end normally (U13)', () {
    testWidgets('cancelled by the system: final write, and the badge’s volume shows again', (tester) async {
      final link = _badge();
      await pumpApp(tester, link);
      for (final key in const <String>['brightness-slider', 'volume-slider']) {
        final slider = find.byKey(Key(key));
        await tester.ensureVisible(slider);
        await tester.pump();
        final finger = await tester.startGesture(tester.getCenter(slider));
        await finger.moveBy(const Offset(-30, 0));
        await tester.pump();
        await finger.moveBy(const Offset(-30, 0));
        await finger.cancel();
        await settle(tester, 2100);
      }
      expect(link.settingsWrites.last[2], tester.widget<FillSlider>(find.byKey(const Key('brightness-slider'))).value);
      link.pushStatus(status(volume: 20));
      await settle(tester, 100);
      expect(tester.widget<FillSlider>(find.byKey(const Key('volume-slider'))).value, 20);
    });

    testWidgets('slider removed under the finger', (tester) async {
      final ends = <int>[];
      final slider = FillSlider(
          label: 'x', value: 100, limits: SettingsLimits.brightness, valueText: (v) => '$v',
          onChanged: (_) {}, onEnd: ends.add);
      await tester.pumpWidget(MaterialApp(home: Center(child: slider)));
      final finger = await tester.startGesture(tester.getCenter(find.byType(FillSlider)));
      await finger.moveBy(const Offset(60, 0));
      await tester.pump();
      await tester.pumpWidget(const SizedBox());
      expect(ends, hasLength(1));
      expect(ends.single, greaterThan(100));
      await finger.up();
      expect(ends, hasLength(1));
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
      expect(link.settingsWrites.last.length, settingsLength);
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

      final map = <int>[0x02, 0xFF, 0x0F, 0x09, ...defaultPadMap.skip(4)];
      link.setStoredSettings(BadgeSettings(mode: 1, volStep: 3, touchHysteresis: 9, padMap: map));
      link.pushStatus(status(mode: 1));
      await settle(tester, 1000);
      await tapKey(tester, 'preset-Party');
      expect(link.storedSettings.mode, 2);
      expect(link.storedSettings.brightness, 80);
      expect(link.storedSettings.volStep, 3);
      expect(link.storedSettings.touchHysteresis, 9);
      expect(link.storedSettings.padMap, map); // SPEC-PADS PA37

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
        await tester.ensureVisible(find.byKey(Key(key)));
        await tester.pump();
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
      expect(link.ledFramesSubscribed, isFalse);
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

    testWidgets('Cancel stops the transfer, the badge keeps its firmware and the app is connected again (V3, N9)',
        (tester) async {
      final link = HalfwayLink();
      final screen = FakeScreen();
      await pumpApp(tester, link, bundle: firmware(size: 40000), screen: screen);
      expect(screen.calls, isEmpty);
      await tapKey(tester, 'tab-device');
      await tapKey(tester, 'ota-update-button');
      await tapKey(tester, 'dialog-confirm');
      await settleReal(tester, 1500);
      expect(find.text('Sending'), findsOneWidget);
      expect(screen.calls, <String>['hold']);
      await tapKey(tester, 'ota-cancel-button');
      expect(find.text('Stopping…'), findsOneWidget);
      link.resume();
      await settleReal(tester, 1500);
      expect(find.text('Update stopped'), findsOneWidget);
      expect(find.text('Update cancelled. The badge keeps its current firmware.'), findsOneWidget);
      expect(link.otaControlWrites.last, <int>[otaCommandAbort]);
      expect(link.infoBuild, 1);
      expect(screen.calls, <String>['hold', 'release']);
      await tapKey(tester, 'ota-done-button');
      await tapKey(tester, 'tab-live');
      expect(find.text('Connected'), findsOneWidget);
    });

    testWidgets('the link drops in the transfer: the update starts over by itself and says so (G18)', (tester) async {
      final link = HalfwayLink()..otaDropAt.add(10000);
      await pumpApp(tester, link, bundle: firmware(size: 40000));
      await tapKey(tester, 'tab-device');
      await tapKey(tester, 'ota-update-button');
      await tapKey(tester, 'dialog-confirm');
      expect(tester.widget<Text>(find.byKey(const Key('ota-hint'))).data, startsWith('Keep your phone'));
      await settleReal(tester, 4000);
      expect(find.text('Sending'), findsOneWidget);
      expect(find.text('Update stopped'), findsNothing);
      expect(tester.widget<Text>(find.byKey(const Key('ota-hint'))).data,
          startsWith('The connection was interrupted, so the update started over. This is try 2 of 4.'));
      link.resume();
      await settleReal(tester, 12000);
      expect(find.text('All done'), findsOneWidget);
      expect(link.infoBuild, 7);
      await tapKey(tester, 'ota-done-button');
      await tapKey(tester, 'tab-live');
      expect(find.text('Connected'), findsOneWidget);
    });

    testWidgets('a phone that cannot keep its screen on still updates (N9)', (tester) async {
      final screen = FakeScreen()..broken = true;
      await pumpApp(tester, _badge(), bundle: firmware(), screen: screen);
      await tapKey(tester, 'tab-device');
      await tapKey(tester, 'ota-update-button');
      await tapKey(tester, 'dialog-confirm');
      await settleReal(tester);
      expect(find.text('All done'), findsOneWidget);
      expect(screen.calls, <String>['hold', 'release']);
    });

    testWidgets('no update service: says how to fix it and offers no update (G10)', (tester) async {
      await pumpApp(tester, _NoUpdatesLink(), bundle: firmware());
      await tapKey(tester, 'tab-device');
      expect(find.byType(UpdateCard), findsNothing);
      await tapKey(tester, 'row-firmware');
      expect(tester.widget<Text>(find.byKey(const Key('firmware-problem'))).data, OtaUnavailableException.help);
      expect(find.byKey(const Key('firmware-update-button')), findsNothing);
      expect(find.byKey(const Key('ota-reinstall-button')), findsNothing);
      expect(find.text('Look again'), findsOneWidget);
    });

    testWidgets('a running update cannot be left, starts over when the link is lost, and ends when the badge stays away (M1, N9, G18)', (tester) async {
      final link = _badge()..otaHangReads = true;
      final screen = FakeScreen();
      await pumpApp(tester, link, bundle: firmware(), screen: screen);
      await tapKey(tester, 'tab-device');
      await tapKey(tester, 'ota-update-button');
      await tapKey(tester, 'dialog-confirm');
      expect(find.text('Getting ready'), findsOneWidget);
      await tester.binding.handlePopRoute();
      await settle(tester);
      expect(find.text('Getting ready'), findsOneWidget);
      link.dropLink(); // the updater owns the link: no reconnect behind its back
      link.connectError = const BadgeLinkException('gone');
      await settle(tester, 9000);
      expect(link.connectCount, lessThanOrEqualTo(6)); // the updater's 5 tries; the app has none of its own
      expect(find.text('Trying again'), findsOneWidget);
      expect(find.text('Connecting to your badge again'), findsOneWidget);
      expect(screen.calls, <String>['hold']);
      await settleReal(tester, 9000);
      expect(find.text('Update stopped'), findsOneWidget);
      expect(screen.calls, <String>['hold', 'release']);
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

    testWidgets('while reconnecting screen readers can read the controls but not use them, and hear why (U12)',
        (tester) async {
      final handle = tester.ensureSemantics();
      final link = _badge();
      await pumpApp(tester, link);
      bool can(String label, SemanticsAction action) =>
          tester.getSemantics(find.bySemanticsLabel(label)).getSemanticsData().hasAction(action);
      final why = find.bySemanticsLabel('Unavailable until your badge is connected');
      expect(why, findsNothing);
      expect(can('Brightness', SemanticsAction.increase), isTrue);
      expect(can('Classic', SemanticsAction.tap), isTrue);
      link
        ..connectError = const BadgeLinkException('gone')
        ..dropLink();
      await settle(tester);
      expect(why, findsOneWidget);
      expect(can('Brightness', SemanticsAction.increase), isFalse);
      expect(can('Classic', SemanticsAction.tap), isFalse);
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

/// The phone does not see the badge's update service.
class _NoUpdatesLink extends FakeBadgeLink {
  _NoUpdatesLink() : super(badges: const <FoundBadge>[badgeA], status: status());

  @override
  Future<BadgeInfo> readInfo() async => throw const OtaUnavailableException();
}

/// Reports badges when told to.
class _ScanLink extends FakeBadgeLink {
  _ScanLink() : super(status: status());

  final StreamController<List<FoundBadge>> seen = StreamController<List<FoundBadge>>.broadcast();

  @override
  Stream<List<FoundBadge>> scan() => seen.stream;
}

/// Takes commands but never changes its volume.
class _DeafLink extends FakeBadgeLink {
  _DeafLink() : super(badges: const <FoundBadge>[badgeA], status: status());

  @override
  Future<void> writeCommand(List<int> bytes) async => commandWrites.add(bytes);
}

/// A phone that never finishes pairing.
class _PairingHangs extends FakeBadgeLink {
  _PairingHangs() : super(badges: const <FoundBadge>[badgeA], status: status(pairing: 50));

  @override
  Future<BadgeSettings> readSettings() => (_reads..add(Completer<BadgeSettings>())).last.future;

  final List<Completer<BadgeSettings>> _reads = <Completer<BadgeSettings>>[];

  /// Answers, far too late, so that no time limit is left running.
  void finish() {
    for (final read in _reads) {
      read.complete(storedSettings);
    }
  }
}

/// Refuses to pair, and STATUS can fail to be read.
class _StatusFails extends FakeBadgeLink {
  _StatusFails() : super(badges: const <FoundBadge>[badgeA], status: status(pairing: 50)) {
    refusePairing = true;
  }

  bool fails = false;
  int failed = 0;

  @override
  Future<BadgeStatus> readStatus() async {
    if (!fails) return super.readStatus();
    failed++;
    throw const BadgeLinkException('no answer');
  }
}
