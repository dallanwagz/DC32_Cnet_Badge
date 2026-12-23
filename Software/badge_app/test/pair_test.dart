// One-step audio pairing (SPEC-PAIR.md): vectors, and the app's flow K16..K22.
import 'dart:async';

import 'package:flutter/services.dart';
import 'package:flutter/widgets.dart';
import 'package:flutter_test/flutter_test.dart';

import 'package:fony_bitman/app/phone_access.dart';
import 'package:fony_bitman/app/store.dart';
import 'package:fony_bitman/badge_link.dart';
import 'package:fony_bitman/protocol.dart';
import 'package:fony_bitman/screens/home_shell.dart';
import 'package:fony_bitman/screens/sound_screen.dart';
import 'package:fony_bitman/ui/components.dart';

import 'support.dart';

List<int> hex(String s) => s.split(' ').map((p) => int.parse(p, radix: 16)).toList();

const _withKey = AudioLinkState(key: AudioKey.stored);
const _noKey = AudioLinkState(key: AudioKey.none);
final _silent = status(a2dp: false, playing: false);

FakeBadgeLink _badge([AudioLinkState? audio = _withKey]) =>
    FakeBadgeLink(badges: const <FoundBadge>[badgeA], status: _silent)..audioLink = audio;

FakePhone _iPhone() => FakePhone(isAndroid: false);

final Finder _step = find.byType(SoundStepScreen);
final Finder _prompt = find.byType(SoundPrompt);
final Finder _waiting = find.text('Connecting sound…');
final Finder _instructions = find.textContaining('Bluetooth settings');
final Finder _path = find.textContaining('Settings > Bluetooth');
final Finder _offer = find.byKey(const Key('connect-sound-button'));
final Finder _retry = find.byKey(const Key('sound-retry-button'));
final Finder _call = find.byKey(const Key('sound-call-button'));

Future<void> _pairNew(WidgetTester tester, FakeBadgeLink link, FakePhone phone, {MemoryStore? store}) async {
  await pumpApp(tester, link, store: store ?? MemoryStore(), phone: phone);
  await settle(tester, 1000);
  await tapKey(tester, 'pair-button');
}

void main() {
  group('vectors', () {
    test('KV3..KV6 AUDIO_LINK', () {
      expect(_withKey.encode(), hex('01 02 00 00 00 00'));
      expect(
          const AudioLinkState(
                  key: AudioKey.stored, audio: AudioConnection.connecting, page: AudioPage.calling, waitSeconds: 30)
              .encode(),
          hex('01 02 01 01 00 1E'));
      expect(const AudioLinkState(key: AudioKey.none, page: AudioPage.failed, result: AudioPageResult.noKey).encode(),
          hex('01 01 00 03 06 00'));
      final a = AudioLinkState.decode(hex('01 02 00 03 05 0F AA'))!;
      expect((a.key, a.page, a.result, a.waitSeconds),
          (AudioKey.stored, AudioPage.failed, AudioPageResult.noAnswer, 15));
      expect(AudioLinkState.decode(hex('01 09 09 09 09 00'))!.encode(), hex('01 00 00 00 00 00'));
      expect(AudioLinkState.decode(hex('00 02 00 00 00 00')), isNull);
      expect(AudioLinkState.decode(hex('01 02 00 00 00')), isNull);
    });

    test('KV7 capabilities, KV8 command', () {
      final p = PlayerState.decode(hex('01 FF 07 00 00 00 00 00 00 00 00'))!;
      expect(p.capabilities, PlayerState.allCapabilities);
      expect((p.hasAudioLink, p.hasAudioPage), (true, true));
      expect(const PlayerState(capabilities: 0xFF).hasAudioLink, isFalse);
      expect(commandAudioPage, 0x27);
    });

    test('the channel calls the native side answers', () async {
      TestWidgetsFlutterBinding.ensureInitialized();
      const channel = MethodChannel('fony_bitman/phone');
      final messenger = TestDefaultBinaryMessengerBinding.instance.defaultBinaryMessenger;
      final calls = <(String, Object?)>[];
      messenger.setMockMethodCallHandler(channel, (call) async {
        calls.add((call.method, call.arguments));
        return call.method == 'endSound' ? null : true;
      });
      addTearDown(() => messenger.setMockMethodCallHandler(channel, null));
      const port = ChannelPhonePort();
      expect(await port.canConnectSound('X'), isTrue);
      expect(await port.connectSound('X', hasKey: true), isTrue);
      await port.endSound();
      expect(calls.map((c) => c.$1), <String>['canConnectSound', 'connectSound', 'endSound']);
      expect(calls[1].$2, <String, Object>{'id': 'X', 'hasKey': true});
    });
  });

  group('right after pairing (K16)', () {
    testWidgets('iPhone: tries by itself, and audio ends the step', (tester) async {
      final link = _badge();
      final phone = _iPhone();
      await _pairNew(tester, link, phone);
      expect(_step, findsOneWidget);
      expect(_waiting, findsOneWidget);
      expect(_path, findsNothing);
      expect(phone.calls, <String>['connect sound A with key']);
      link.pushStatus(status());
      await settle(tester);
      expect(find.byType(HomeShell), findsOneWidget);
      expect(_prompt, findsNothing);
      expect(phone.calls.last, 'end sound'); // K18
    });

    testWidgets('iPhone: after 12 s the known steps, and another try', (tester) async {
      final phone = _iPhone();
      await _pairNew(tester, _badge(), phone);
      await settle(tester, 10500);
      expect(_waiting, findsOneWidget);
      await settle(tester, 2000);
      expect(_waiting, findsNothing);
      expect(_path, findsOneWidget);
      expect(phone.calls, <String>['connect sound A with key', 'end sound']);
      await tapKey(tester, 'sound-retry-button');
      expect(_waiting, findsOneWidget);
      expect(phone.calls.last, 'connect sound A with key');
    });

    testWidgets('iPhone without a key: the steps at once, and nothing to try', (tester) async {
      for (final audio in <AudioLinkState>[_noKey, const AudioLinkState()]) {
        final phone = _iPhone();
        await _pairNew(tester, _badge(audio), phone);
        expect(_path, findsOneWidget);
        expect(_waiting, findsNothing);
        expect(_retry, findsNothing);
        expect(_call, findsNothing);
        expect(phone.calls, isEmpty);
        await tester.pumpWidget(const SizedBox());
      }
    });

    testWidgets('iPhone: the key comes a moment later: it tries then, once', (tester) async {
      for (final first in <AudioLinkState>[_noKey, const AudioLinkState()]) {
        final link = _badge(first);
        final phone = _iPhone();
        await _pairNew(tester, link, phone);
        expect(_path, findsOneWidget);
        link.pushAudioLink(_withKey);
        await settle(tester);
        expect(_waiting, findsOneWidget);
        expect(phone.calls, <String>['connect sound A with key']);
        await settle(tester, 13000);
        expect(_path, findsOneWidget);
        link
          ..pushAudioLink(first)
          ..pushAudioLink(_withKey);
        await settle(tester);
        expect(_waiting, findsNothing);
        expect(phone.calls, <String>['connect sound A with key', 'end sound']);
        await tester.pumpWidget(const SizedBox());
      }
    });

    testWidgets('iPhone: a key that comes with the sound, or after skipping, starts nothing', (tester) async {
      final link = _badge(_noKey);
      final phone = _iPhone();
      await _pairNew(tester, link, phone);
      link.pushAudioLink(const AudioLinkState(key: AudioKey.stored, audio: AudioConnection.connecting));
      await settle(tester);
      expect(_waiting, findsNothing);
      expect(phone.calls, isEmpty);
      await tester.pumpWidget(const SizedBox());

      final other = _badge(_noKey);
      await _pairNew(tester, other, phone);
      await tapKey(tester, 'skip-sound-button');
      other.pushAudioLink(_withKey);
      await settle(tester);
      expect(phone.calls, isEmpty);
    });

    testWidgets('the connection that pairs asks for the sound, later ones do not (K17, K18)', (tester) async {
      final link = _badge();
      final store = MemoryStore();
      await _pairNew(tester, link, _iPhone(), store: store);
      expect(link.connectCount, 1); // the look at the badge is the connection that pairs
      expect(link.connectedWithSound, <bool>[true]);
      await tester.pumpWidget(const SizedBox());
      final again = _badge();
      await pumpApp(tester, again, store: store, phone: _iPhone());
      await settle(tester, 1000);
      expect(find.byType(HomeShell), findsOneWidget);
      expect(again.connectedWithSound, isNotEmpty);
      expect(again.connectedWithSound, everyElement(isFalse));
    });

    testWidgets('iPhone: iOS says no: the steps at once', (tester) async {
      await _pairNew(tester, _badge(), _iPhone()..soundStarts = false);
      expect(_path, findsOneWidget);
    });

    testWidgets('Android with a key: 6 s for the phone itself, then only a tap goes on (K19)', (tester) async {
      final phone = FakePhone();
      await _pairNew(tester, _badge(), phone);
      expect(_waiting, findsOneWidget);
      await settle(tester, 6000);
      expect(_offer, findsOneWidget);
      expect(phone.calls, isEmpty);
      phone.soundQuestion = Completer<void>();
      await tapKey(tester, 'connect-sound-button');
      expect(phone.calls, <String>['connect sound A with key']);
      await settle(tester, 20000); // the person reads the system's question
      expect(_waiting, findsOneWidget);
      phone.soundQuestion!.complete();
      await settle(tester, 11000);
      expect(_waiting, findsOneWidget);
      await settle(tester, 1500);
      expect(find.byKey(const Key('bluetooth-settings-button')), findsOneWidget);
    });

    testWidgets('Android without a key: the button at once', (tester) async {
      await _pairNew(tester, _badge(_noKey), FakePhone());
      expect(_offer, findsOneWidget);
    });

    testWidgets('Android that cannot: the wait, then the steps; without a key the steps at once', (tester) async {
      await _pairNew(tester, _badge(), FakePhone()..canSound = false);
      expect(_waiting, findsOneWidget);
      await settle(tester, 6000);
      expect(_instructions, findsWidgets);
      expect(_offer, findsNothing);
      expect(_retry, findsNothing);
      await tester.pumpWidget(const SizedBox());
      await _pairNew(tester, _badge(_noKey), FakePhone()..canSound = false);
      expect(_instructions, findsWidgets);
      expect(_offer, findsNothing);
    });

    testWidgets('no step, because it was seen before: Live tries just the same', (tester) async {
      final phone = _iPhone();
      await _pairNew(tester, _badge(), phone, store: MemoryStore(<String, String>{'sound': 'true'}));
      expect(_step, findsNothing);
      expect(_prompt, findsOneWidget);
      expect(_waiting, findsOneWidget);
      expect(phone.calls, <String>['connect sound A with key']);
    });

    testWidgets('audio that is there already: nothing is tried', (tester) async {
      final phone = _iPhone();
      await _pairNew(tester, _badge()..currentStatus = status(), phone);
      expect(phone.calls, isEmpty);
    });
  });

  group('a known badge (K17)', () {
    testWidgets('never by itself; a tap tries', (tester) async {
      final phone = _iPhone();
      final link = _badge();
      await pumpApp(tester, link, phone: phone);
      await settle(tester, 15000);
      expect(phone.calls, isEmpty);
      expect(_offer, findsOneWidget);
      await tapKey(tester, 'connect-sound-button');
      expect(phone.calls, <String>['connect sound A with key']);
      link.pushStatus(status());
      await settle(tester);
      expect(_prompt, findsNothing);
      link.pushStatus(_silent);
      await settle(tester);
      expect(_offer, findsOneWidget);
    });

    testWidgets('older firmware, and a service table from before the update: as it was (K21, K9)', (tester) async {
      for (final link in <FakeBadgeLink>[
        _badge()..playerState = const PlayerState(capabilities: 0xFF),
        withoutPlayer(_badge()),
        _badge(null),
      ]) {
        final phone = _iPhone();
        await pumpApp(tester, link, phone: phone);
        expect(_path, findsOneWidget);
        expect(_offer, findsNothing);
        expect(_retry, findsNothing);
        expect(phone.calls, isEmpty);
        await tester.pumpWidget(const SizedBox());
      }
    });
  });

  group('what ends a try (K22)', () {
    testWidgets('losing the link; a late answer changes nothing', (tester) async {
      final link = _badge();
      final phone = _iPhone()..soundQuestion = Completer<void>();
      await _pairNew(tester, link, phone);
      expect(_waiting, findsOneWidget);
      link.dropLink();
      await settle(tester, 200);
      expect(phone.calls.last, 'end sound');
      expect(_waiting, findsNothing);
      phone.soundQuestion!.complete();
      await settle(tester, 3000);
      expect(_waiting, findsNothing);
      expect(phone.calls.where((c) => c.startsWith('connect')), hasLength(1));
      expect(_retry, findsOneWidget);
    });

    testWidgets('leaving the app', (tester) async {
      final phone = _iPhone();
      await _pairNew(tester, _badge(), phone);
      leaveApp(tester);
      await settle(tester);
      expect(phone.calls, containsAllInOrder(<String>['connect sound A with key', 'end sound', 'background done']));
      returnToApp(tester);
      await settle(tester, 2000);
      expect(phone.calls.where((c) => c.startsWith('connect')), hasLength(1));
    });

    testWidgets('skipping', (tester) async {
      final phone = _iPhone();
      await _pairNew(tester, _badge(), phone);
      await tapKey(tester, 'skip-sound-button');
      expect(phone.calls.last, 'end sound');
      expect(_waiting, findsNothing);
      expect(_offer, findsOneWidget);
    });

    testWidgets('forgetting all phones', (tester) async {
      final phone = _iPhone();
      final link = _badge();
      await pumpApp(tester, link, phone: phone);
      await tapKey(tester, 'connect-sound-button');
      await tapKey(tester, 'tab-device');
      await tapKey(tester, 'row-phones');
      await tapKey(tester, 'forget-phones-button');
      await tapKey(tester, 'dialog-confirm');
      expect(phone.calls.last, 'end sound');
    });
  });

  group('the badge calls the phone (K20)', () {
    Future<FakeBadgeLink> failed(WidgetTester tester, {int caps = PlayerState.allCapabilities}) async {
      final link = _badge()..playerState = PlayerState(capabilities: caps);
      await pumpApp(tester, link, phone: _iPhone());
      expect(_call, findsNothing); // not before the other way was tried
      await tapKey(tester, 'connect-sound-button');
      await settle(tester, 13000);
      return link;
    }

    testWidgets('only after a failed try, only by a tap; it works', (tester) async {
      final link = await failed(tester);
      expect(link.commands, isEmpty);
      await tapKey(tester, 'sound-call-button');
      expect(link.commandWrites, <List<int>>[<int>[0x27]]);
      link.pushAudioLink(const AudioLinkState(key: AudioKey.stored, page: AudioPage.calling, waitSeconds: 30));
      await settle(tester);
      expect(_waiting, findsOneWidget);
      link.pushStatus(status());
      await settle(tester);
      expect(_prompt, findsNothing);
    });

    testWidgets('the prompt leaves the modes and brightness in view (AC1)', (tester) async {
      await failed(tester);
      await tester.drag(find.byType(Scrollable).first, const Offset(0, 600)); // tapping may have scrolled
      await settle(tester);
      expect(tester.getRect(_retry).top, tester.getRect(_call).top);
      expect(tester.getBottomLeft(find.byKey(const Key('brightness-slider'))).dy,
          lessThanOrEqualTo(tester.getTopLeft(find.byType(AppTabBar)).dy));
    });

    testWidgets('the phone does not answer', (tester) async {
      final link = await failed(tester);
      await tapKey(tester, 'sound-call-button');
      link.pushAudioLink(const AudioLinkState(
          key: AudioKey.stored, page: AudioPage.failed, result: AudioPageResult.noAnswer, waitSeconds: 15));
      await settle(tester);
      expect(find.text('This phone did not take the call from your badge.'), findsOneWidget);
      expect(_path, findsOneWidget);
    });

    testWidgets('refused twice with the same value: read, not waited for', (tester) async {
      final link = await failed(tester);
      link.audioLink = const AudioLinkState(
          key: AudioKey.stored, page: AudioPage.failed, result: AudioPageResult.tooSoon, waitSeconds: 9);
      await tapKey(tester, 'sound-call-button');
      await settle(tester, 700);
      expect(find.textContaining('Wait 9 seconds'), findsOneWidget);
      expect(_waiting, findsNothing);
    });

    testWidgets('no word at all: 17 s', (tester) async {
      await failed(tester);
      await tapKey(tester, 'sound-call-button');
      await settle(tester, 15500);
      expect(_waiting, findsOneWidget);
      await settle(tester, 2000);
      expect(_waiting, findsNothing);
    });

    testWidgets('not without its capability bit', (tester) async {
      await failed(tester, caps: 0x1FF);
      expect(_retry, findsOneWidget);
      expect(_call, findsNothing);
    });
  });
}
