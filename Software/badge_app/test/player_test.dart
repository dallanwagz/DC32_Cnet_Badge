// SPEC-PLAYER.md: vectors NV1..NV7, NV9 and the fake badge's player behaviour.
import 'dart:convert';

import 'package:flutter_test/flutter_test.dart';
import 'package:fony_bitman/android_no_title.dart';
import 'package:fony_bitman/badge_link.dart';
import 'package:fony_bitman/protocol.dart';

List<int> hex(String s) => s.split(' ').map((p) => int.parse(p, radix: 16)).toList();

const String nv1 = '01 1F 00 00 00 00 00 00 00';
const String nv2 = '01 1F 00 00 00 01 08 07 1E';
const String nv5 = '01 60 D8 03 00 09 04 00 44 C3 A9 6A C3 A0 20 56 75 43 53 4E 59';
const String nv6 = '08 00 00 00 01 02 03 02 04 06 03 06 09 04 08 0C 05 0A 0F 06 0C 12 07 0E 15';

void main() {
  group('vectors', () {
    test('NV1..NV3 PLAYER', () {
      expect(const PlayerState(capabilities: 0x1F).encode(), <int>[...hex(nv1), 0, 0]);
      for (final input in <List<int>>[hex(nv2), <int>[...hex(nv2), 0xA8]]) {
        final s = PlayerState.decode(input)!;
        expect((s.capabilities, s.sleepState, s.sleepSecondsLeft, s.sleepMinutesSet),
            (0x1F, SleepState.running, 1800, 30));
        expect(s.encode(), <int>[...hex(nv2), 0, 0]); // SPEC-V3 VA12, SPEC-PADS PS5
      }
      expect(PlayerState.decode(hex(nv1).sublist(0, 8)), isNull);
      expect(PlayerState.decode(<int>[0, ...hex(nv1).sublist(1)]), isNull);
      final future = PlayerState.decode(hex('01 1F 00 00 80 00 00 00 00'))!;
      expect(future.capabilities, 0x8000001F);
      expect(future.hasSleepTimer, isTrue);
    });

    test('capability bits', () {
      const one = PlayerState(capabilities: 0x08);
      expect(<bool>[one.hasTransport, one.hasVolume, one.hasNowPlaying, one.hasLedFrames, one.hasSleepTimer],
          <bool>[false, false, false, true, false]);
      expect(PlayerState.unsupported.capabilities, 0);
    });

    test('NV4, NV5 NOW_PLAYING', () {
      expect(NowPlaying.empty.encode(), hex('01 00 00 00 00 00 00 00'));
      expect(NowPlaying.decode(hex('01 00 00 00 00 00 00 00'))!.isEmpty, isTrue);
      final n = NowPlaying.decode(hex(nv5))!;
      expect((n.title, n.artist, n.album, n.duration), ('Déjà Vu', 'CSNY', '', const Duration(seconds: 252)));
      expect(n.encode(), hex(nv5));
      final cut = hex(nv5)..removeLast();
      expect(NowPlaying.decode(cut), isNull);
      expect(NowPlaying.decode(<int>[...hex(nv5), 0, 0])!.artist, 'CSNY', reason: 'reads are zero padded (NA3)');
    });

    test("NV9 Android's text for a missing title is no title (NA19)", () {
      final n = NowPlaying.decode(hex('01 00 00 00 00 0C 00 00 4E 6F 74 20 50 72 6F 76 69 64 65 64'))!;
      expect(n.title, 'Not Provided');
      expect(n.withoutPlaceholder.isEmpty, isTrue);
      for (final title in const <String>['Not provided', 'Keine Angabe', 'Non fourni', '未提供', '제공되지 않음']) {
        expect(NowPlaying(title: title).withoutPlaceholder.isEmpty, isTrue, reason: title);
      }
      const minute = Duration(minutes: 1);
      final timed = const NowPlaying(title: 'Not Provided', duration: minute).withoutPlaceholder;
      expect((timed.title, timed.duration), ('', minute));
      expect(androidNoTitle, hasLength(75));
      expect(androidNoTitle.every((t) => t.trim() == t && utf8.encode(t).length <= 60), isTrue);
    });

    test('a real track keeps its title (NA19)', () {
      for (final track in const <NowPlaying>[
        NowPlaying(title: 'Not Provided', artist: 'CSNY'),
        NowPlaying(title: 'Not Provided', album: 'Live'),
        NowPlaying(title: 'Not Provided (Remix)'),
        NowPlaying(title: 'NOT PROVIDED'),
        NowPlaying(title: 'Song'),
        NowPlaying(artist: 'CSNY'),
      ]) {
        expect(track.withoutPlaceholder, same(track), reason: '$track');
      }
    });

    test('NV6 LED_FRAME', () {
      final f = LedFrame.decode(hex(nv6))!;
      expect(f.pixels, <int>[for (var i = 0; i < 8; i++) i << 16 | (2 * i) << 8 | 3 * i]);
      expect(f.encode(), hex(nv6));
      expect(LedFrame.decode(hex(nv6).sublist(0, 24)), isNull);
      expect(LedFrame.decode(<int>[]), isNull);
    });
  });

  group('FakeBadgeLink', () {
    late FakeBadgeLink link;
    setUp(() => link = FakeBadgeLink(
          status: const BadgeStatus(
            protoVersionValue: protoVersion,
            mode: 0,
            a2dpConnected: true,
            playing: false,
            muted: false,
            volume: 40,
            pairingSecondsLeft: 0,
            modes: modeCount,
            idleAnimations: 8,
            idleAnim: 0,
          ),
        ));
    tearDown(() => link.close());

    test('NV7 whole command payloads', () async {
      await link.playPause();
      await link.nextTrack();
      await link.previousTrack();
      await link.toggleMute();
      await link.setVolume(64);
      await link.setVolume(200);
      await link.startSleepTimer(30);
      await link.startSleepTimer(999);
      await link.cancelSleepTimer();
      expect(link.commandWrites, <List<int>>[
        [0x20], [0x21], [0x22], [0x23], [0x24, 0x40], [0x24, 0x7F], [0x25, 0x1E], [0x25, 0xF0], [0x26],
      ]);
    });

    test('transport, volume and mute show in STATUS', () async {
      final seen = <BadgeStatus>[];
      link.statusUpdates().listen(seen.add);
      await link.playPause();
      expect(link.currentStatus.playing, isTrue);
      await link.toggleMute();
      expect((link.currentStatus.muted, link.currentStatus.volume), (true, 0));
      await link.toggleMute();
      expect((link.currentStatus.muted, link.currentStatus.volume), (false, 40));
      await link.toggleMute();
      await link.setVolume(90);
      expect((link.currentStatus.muted, link.currentStatus.volume), (false, 90));
      await pumpEventQueue();
      expect(seen, hasLength(5));
    });

    test('sleep timer: start, cancel, wake', () async {
      await link.startSleepTimer(30);
      expect((link.playerState.sleepState, link.playerState.sleepSecondsLeft), (SleepState.running, 1800));
      await link.setVolume(10);
      expect(link.playerState.sleepState, SleepState.running);
      await link.cancelSleepTimer();
      expect(link.playerState.sleepState, SleepState.off);
      link.pushPlayerState(const PlayerState(capabilities: 0x1F, sleepState: SleepState.asleep, sleepMinutesSet: 30));
      await link.writeCommand(<int>[commandSleepStart, 0]);
      expect(link.playerState.sleepState, SleepState.asleep, reason: 'an ignored command does not wake (NA9)');
      await link.setVolume(20);
      expect(link.playerState.sleepState, SleepState.off);
    });

    test('streams, and an older badge', () async {
      final now = expectLater(link.nowPlayingUpdates().map((n) => n.title), emitsInOrder(<String>['', 'Song']));
      final frame = expectLater(link.ledFrames().map((f) => f.pixels.first), emits(0x010203));
      expect(link.ledFramesSubscribed, isTrue);
      link.pushNowPlaying(const NowPlaying(title: 'Song'));
      link.pushFrame(const LedFrame(<int>[0x010203]));
      await now;
      await frame;
      expect((await link.readNowPlaying()).title, 'Song');

      link.playerState = PlayerState.unsupported;
      expect((await link.readPlayerState()).hasTransport, isFalse);
      await link.playPause();
      expect(link.currentStatus.playing, isFalse);
    });

    test('a refused pairing', () async {
      link.refusePairing = true;
      expect(link.playPause(), throwsA(isA<PairingRefusedException>()));
      expect(link.readNowPlaying(), throwsA(isA<PairingRefusedException>()));
      expect((await link.readPlayerState()).hasTransport, isTrue, reason: 'PLAYER is open (N2)');
      await expectLater(link.nowPlayingUpdates(), emitsInOrder(<Object>[emitsError(isA<PairingRefusedException>()), emitsDone]));
      await expectLater(link.ledFrames(), emitsInOrder(<Object>[emitsError(isA<PairingRefusedException>()), emitsDone]));
      expect(link.ledFramesSubscribed, isFalse);
      await expectLater(link.playerStateUpdates(), emits(isA<PlayerState>()));
    });

    test('every new subscriber starts with the current value (NA2)', () async {
      link.pushNowPlaying(const NowPlaying(title: 'Before'));
      await link.startSleepTimer(30);
      final titles = <String>[];
      final sleeps = <SleepState>[];
      final a = link.nowPlayingUpdates().listen((n) => titles.add(n.title));
      final b = link.playerStateUpdates().listen((s) => sleeps.add(s.sleepState));
      await pumpEventQueue();
      expect(titles, <String>['Before']);
      expect(sleeps, <SleepState>[SleepState.running]);
      link.pushNowPlaying(const NowPlaying(title: 'After'));
      await link.cancelSleepTimer();
      await pumpEventQueue();
      expect(titles, <String>['Before', 'After']);
      expect(sleeps, <SleepState>[SleepState.running, SleepState.off]);
      expect(await link.nowPlayingUpdates().first.then((n) => n.title), 'After');
      await a.cancel();
      await b.cancel();
      link.pushNowPlaying(const NowPlaying(title: 'Unheard'));
      await pumpEventQueue();
      expect(titles, hasLength(2));
    });

    test('ledFramesSubscribed follows the listener (N21)', () async {
      final sub = link.ledFrames().listen((_) {});
      expect(link.ledFramesSubscribed, isTrue);
      await sub.cancel();
      expect(link.ledFramesSubscribed, isFalse);
    });
  });
}
