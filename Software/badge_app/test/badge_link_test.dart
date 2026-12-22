import 'package:flutter_test/flutter_test.dart';
import 'package:fony_bitman/badge_link.dart';
import 'package:fony_bitman/protocol.dart';

const BadgeStatus _sampleStatus = BadgeStatus(
  protoVersionValue: protoVersion,
  mode: 2,
  a2dpConnected: true,
  playing: false,
  muted: true,
  volume: 127,
  pairingSecondsLeft: 60,
  modes: modeCount,
  idleAnimations: 8,
  idleAnim: 0,
);

void main() {
  group('isPairingErrorText', () {
    test('matches auth, encrypt, pair and insufficient case-insensitively',
        () {
      expect(isPairingErrorText('Authentication failed'), isTrue);
      expect(isPairingErrorText('AUTHORIZATION required'), isTrue);
      expect(isPairingErrorText('GATT_INSUFFICIENT_ENCRYPTION'), isTrue);
      expect(isPairingErrorText('Insufficient Authentication'), isTrue);
      expect(isPairingErrorText('Device is not paired'), isTrue);
      expect(isPairingErrorText('PAIRING rejected'), isTrue);
      expect(isPairingErrorText('encryption key missing'), isTrue);
    });

    test('does not match unrelated errors', () {
      expect(isPairingErrorText('Device not found'), isFalse);
      expect(isPairingErrorText('Connection timed out'), isFalse);
      expect(isPairingErrorText(''), isFalse);
      expect(isPairingErrorText('write not permitted'), isFalse);
    });
  });

  group('FakeBadgeLink', () {
    late FakeBadgeLink link;

    setUp(() {
      link = FakeBadgeLink(
        badges: const <FoundBadge>[
          FoundBadge(id: 'AA:BB:CC:DD:EE:FF', name: badgeAdvertisedName, rssi: -55),
        ],
        status: _sampleStatus,
      );
    });

    tearDown(() async {
      await link.close();
    });

    test('starts with the P4 default settings', () async {
      final settings = await link.readSettings();
      expect(settings.encode(),
          BadgeSettings.defaults().encode());
    });

    test('scan reports the configured badges', () async {
      final lists = await link.scan().toList();
      expect(lists, hasLength(1));
      expect(lists.single, hasLength(1));
      expect(lists.single.first.id, 'AA:BB:CC:DD:EE:FF');
      expect(lists.single.first.name, badgeAdvertisedName);
      expect(lists.single.first.rssi, -55);
    });

    test('connect and disconnect track the device id', () async {
      await link.connect('AA:BB:CC:DD:EE:FF');
      expect(link.connectedId, 'AA:BB:CC:DD:EE:FF');
      expect(link.connectCount, 1);
      await link.disconnect();
      expect(link.connectedId, isNull);
      expect(link.disconnectCount, 1);
    });

    test('readStatus returns the current status', () async {
      final status = await link.readStatus();
      expect(status.mode, 2);
      expect(status.volume, 127);
      expect(status.pairingSecondsLeft, 60);
      expect(status.muted, isTrue);
    });

    test('writeSettings clamps and re-read returns the clamped values',
        () async {
      final wild = BadgeSettings(
        mode: 9,
        brightness: 1000,
        fallPxPerS: 1,
        peakHold10ms: 250,
        cometPxPerS: 90,
        beatRatioX10: 4,
        classicColor100ms: 200,
        volStep: 99,
        touchThreshold: const <int>[-3, 0, 121, 500, 5, 120],
        touchHysteresis: 0,
      );

      final returned = await link.writeSettings(wild);

      // P4 clamping: mode out of range -> 0, everything else to its limit.
      expect(returned.mode, 0);
      expect(returned.brightness, 255);
      expect(returned.fallPxPerS, 5);
      expect(returned.peakHold10ms, 200);
      expect(returned.cometPxPerS, 60);
      expect(returned.beatRatioX10, 11);
      expect(returned.classicColor100ms, 100);
      expect(returned.volStep, 32);
      expect(returned.touchThreshold, <int>[5, 5, 120, 120, 5, 120]);
      expect(returned.touchHysteresis, 1);

      // A separate read sees the same clamped values.
      final reread = await link.readSettings();
      expect(reread.encode(), returned.encode());

      // The write was recorded once, as sent by the app.
      expect(link.settingsWrites, hasLength(1));
      expect(link.settingsWrites.single, wild.encode());
    });

    test('in-range settings round-trip unchanged', () async {
      final settings = BadgeSettings(
        mode: 3,
        brightness: 128,
        fallPxPerS: 42,
        peakHold10ms: 100,
        cometPxPerS: 33,
        beatRatioX10: 22,
        classicColor100ms: 50,
        volStep: 16,
        touchThreshold: const <int>[10, 20, 30, 40, 50, 60],
        touchHysteresis: 7,
      );

      final returned = await link.writeSettings(settings);
      expect(returned.encode(), settings.encode());
      expect(link.settingsWrites, hasLength(1));
    });

    test('refused pairing throws PairingRefusedException', () async {
      link.refusePairing = true;

      await expectLater(
          link.readSettings(), throwsA(isA<PairingRefusedException>()));
      await expectLater(link.writeSettings(BadgeSettings.defaults()),
          throwsA(isA<PairingRefusedException>()));
      await expectLater(link.sendCommand(commandResetSettings),
          throwsA(isA<PairingRefusedException>()));

      expect(link.settingsWrites, isEmpty);
      expect(link.commands, isEmpty);
    });

    test('readStatus still works while pairing is refused', () async {
      link.refusePairing = true;
      expect((await link.readStatus()).mode, 2);
    });

    test('commands are recorded in order', () async {
      await link.sendCommand(commandResetSettings);
      await link.sendCommand(commandForgetAllPhones);
      await link.sendCommand(0x7F);
      expect(link.commands,
          <int>[commandResetSettings, commandForgetAllPhones, 0x7F]);
    });

    test('pushed status arrives on the status stream', () async {
      final received = <BadgeStatus>[];
      final sub = link.statusUpdates().listen(received.add);
      await Future<void>.delayed(Duration.zero);

      link.pushStatus(_sampleStatus);
      const second = BadgeStatus(
        protoVersionValue: protoVersion,
        mode: 1,
        a2dpConnected: false,
        playing: true,
        muted: false,
        volume: 40,
        pairingSecondsLeft: 0,
        modes: modeCount,
  idleAnimations: 8,
  idleAnim: 0,
      );
      link.pushStatus(second);
      await Future<void>.delayed(Duration.zero);

      expect(received, hasLength(2));
      expect(received.first.mode, 2);
      expect(received.last.volume, 40);
      expect(received.last.playing, isTrue);
      expect((await link.readStatus()).mode, 1);

      await sub.cancel();
    });

    test('pushed pad readings arrive on the pads stream', () async {
      final received = <PadReadings>[];
      final sub = link.padReadings().listen(received.add);
      await Future<void>.delayed(Duration.zero);

      link.pushPads(PadReadings.decode(<int>[
        0x3D, 0x00, 0x4B, 0x00, 0x39, 0x00, 0xE8, 0x03, //
        0xFF, 0xFF, 0x00, 0x00, 0x21,
      ])!);
      await Future<void>.delayed(Duration.zero);

      expect(received, hasLength(1));
      final pads = received.single;
      expect(pads.raw, <int>[61, 75, 57, 1000, 65535, 0]);
      expect(pads.mask, 0x21);
      expect(pads.pressed,
          <bool>[true, false, false, false, false, true]);

      await sub.cancel();
    });

    test('setStoredSettings prepares state without recording a write',
        () async {
      final custom = BadgeSettings.defaults()..volStep = 7;
      link.setStoredSettings(custom);
      expect((await link.readSettings()).volStep, 7);
      expect(link.settingsWrites, isEmpty);
    });

    test('simulated write delay is optional', () async {
      link.simulatedWriteDelay = true;
      final stopwatch = Stopwatch()..start();
      await link.writeSettings(BadgeSettings.defaults());
      stopwatch.stop();
      expect(stopwatch.elapsedMilliseconds, greaterThanOrEqualTo(350));
    });
  });

  group('ReactiveBleBadgeLink', () {
    test('exposes the P1 UUIDs and reread delay without needing a radio', () {
      expect(FakeBadgeLink.rereadDelay, const Duration(milliseconds: 400));
      expect(ReactiveBleBadgeLink.rereadDelay,
          const Duration(milliseconds: 400));
      // The class is part of badge_link.dart and must compile.
      expect(ReactiveBleBadgeLink, isNotNull);
    });

    test('BadgeLinkException types', () {
      const refused = PairingRefusedException('not bonded');
      expect(refused, isA<BadgeLinkException>());
      expect(refused, isA<Exception>());
      expect(refused.toString(), contains('not bonded'));
    });
  });
}
