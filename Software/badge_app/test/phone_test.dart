// The phone's side: Bluetooth states, the Android permission and the background (SPEC-APP SR4..SR14).
import 'dart:async';

import 'package:flutter_reactive_ble/flutter_reactive_ble.dart';
import 'package:flutter_test/flutter_test.dart';
import 'package:material_ui/material_ui.dart';

import 'package:fony_bitman/app/phone_access.dart';
import 'package:fony_bitman/app/store.dart';
import 'package:fony_bitman/badge_link.dart';
import 'package:fony_bitman/protocol.dart';
import 'package:fony_bitman/screens/connect_screen.dart';
import 'package:fony_bitman/screens/home_shell.dart';
import 'package:fony_bitman/ui/badge_illustration.dart';

import 'support.dart';

const AccessReport _granted = AccessReport(granted: true, explain: false);
const AccessReport _explain = AccessReport(granted: false, explain: true, elapsed: Duration(seconds: 2));
const AccessReport _unasked = AccessReport(granted: false, explain: false);

AccessReport _silent(int ms) => AccessReport(granted: false, explain: false, elapsed: Duration(milliseconds: ms));

FakeBadgeLink _badge() => FakeBadgeLink(badges: const <FoundBadge>[badgeA], status: status());

final Finder _button = find.byKey(const Key('bluetooth-button'));

Future<void> _tapButton(WidgetTester tester) async {
  await tester.ensureVisible(_button);
  await tester.tap(_button);
  await settle(tester);
}

void main() {
  group('Permission steps (SR9)', () {
    late FakePhone phone;
    late MemoryStore store;
    late PhoneAccess access;
    setUp(() {
      phone = FakePhone()..now = _unasked;
      store = MemoryStore();
      access = PhoneAccess(phone, store);
    });

    Future<AccessStep> ask(AccessReport answer) {
      phone.answer = answer;
      return access.ask();
    }

    test('never asked, refused once, refused for good', () async {
      expect(await access.step(), AccessStep.ask);
      expect(await ask(_explain), AccessStep.askAgain);
      expect(await ask(_silent(3000)), AccessStep.settings);
      expect(await access.step(), AccessStep.settings);
      // Remembered after a restart of the app
      expect(await PhoneAccess(phone, store).step(), AccessStep.settings);
    });

    test('dismissing the question once is not a refusal; twice in a row is (c)', () async {
      expect(await ask(_silent(2500)), AccessStep.ask);
      expect(await access.step(), AccessStep.ask);
      expect(await ask(_silent(2500)), AccessStep.settings);
    });

    test('an answer within 400 ms means that no question was shown (b)', () async {
      expect(await ask(_silent(399)), AccessStep.settings);
    });

    test('400 ms or more is a question', () async => expect(await ask(_silent(400)), AccessStep.ask));

    test('a grant forgets old refusals', () async {
      await ask(_explain);
      expect(await ask(_granted), AccessStep.granted);
      phone.now = _unasked; // Android takes permissions back from apps that are not used
      expect(await access.step(), AccessStep.ask);
    });

    test('an iPhone never asks through the app', () async {
      phone.isAndroid = false;
      expect(await access.step(), AccessStep.settings);
      expect(await access.ask(), AccessStep.settings);
      expect(phone.calls, isEmpty);
    });

    test('one question at a time (SRA7)', () async {
      final slow = _SlowPhone()..now = _unasked;
      final two = PhoneAccess(slow, store);
      final first = two.ask();
      expect(await two.ask(), AccessStep.ask);
      slow.done.complete(_granted);
      expect(await first, AccessStep.granted);
      expect(slow.calls, <String>['request']);
    });
  });

  group('Connect shows what is wrong with Bluetooth (SR5)', () {
    for (final (problem, android, title, button, call) in const <(PhoneBluetooth, bool, String, String?, String?)>[
      (PhoneBluetooth.off, true, 'Bluetooth\nis off.', 'Turn on Bluetooth', 'bluetooth on'),
      (PhoneBluetooth.off, false, 'Bluetooth\nis off.', null, null),
      (PhoneBluetooth.locationOff, true, 'Turn on\nlocation.', 'Open location settings', 'location settings'),
      (PhoneBluetooth.unsupported, true, 'This phone\ncan’t do it.', null, null),
      (PhoneBluetooth.notAllowed, false, 'Allow it in\nSettings.', 'Open Settings', 'app settings'),
    ]) {
      testWidgets('${problem.name} on ${android ? 'Android' : 'iPhone'}', (tester) async {
        final phone = FakePhone(isAndroid: android);
        final link = _badge()..bluetooth = problem;
        await pumpApp(tester, link, store: MemoryStore(), phone: phone);
        expect(find.text(title), findsOneWidget);
        expect(find.byType(BadgeIllustration), findsNothing);
        expect(find.byKey(const Key('pair-button')), findsNothing);
        expect(find.byKey(const Key('help-button')), findsOneWidget);
        expect(find.text('Waiting for Bluetooth'),
            problem == PhoneBluetooth.off && !android ? findsOneWidget : findsNothing);
        expect(phone.calls, isEmpty);
        if (button == null) {
          expect(_button, findsNothing);
        } else {
          expect(find.text(button), findsOneWidget);
          await _tapButton(tester);
          expect(phone.calls, <String>[call!]);
        }
        // Solved: the screen goes on by itself
        link.bluetooth = PhoneBluetooth.ready;
        await settle(tester, 1500);
        expect(find.text('Hold Play\nfor three\nseconds.'), findsOneWidget);
        expect(find.byKey(const Key('badge-A')), findsOneWidget);
      });
    }

    testWidgets('Android: asks only for a tap, again after a refusal, then sends to Settings (SR7..SR10)',
        (tester) async {
      final phone = FakePhone()..now = _unasked;
      final link = _badge()..bluetooth = PhoneBluetooth.notAllowed;
      await pumpApp(tester, link, store: MemoryStore(), phone: phone);
      expect(find.text('Let’s find\nyour badge.'), findsOneWidget);
      expect(find.textContaining('nearby devices'), findsOneWidget);
      expect(phone.calls, isEmpty);
      phone.answer = _explain;
      await _tapButton(tester);
      expect(phone.calls, <String>['request']);
      expect(find.text('It needs\nyour OK.'), findsOneWidget);
      phone.answer = _silent(2000);
      await _tapButton(tester);
      expect(find.text('Allow it in\nSettings.'), findsOneWidget);
      await _tapButton(tester);
      expect(phone.calls, <String>['request', 'request', 'app settings']);
      leaveApp(tester);
      await settle(tester);
      phone.now = _granted;
      returnToApp(tester);
      await settle(tester, 200);
      expect(_button, findsNothing);
      link.bluetooth = PhoneBluetooth.ready;
      await settle(tester, 1500);
      expect(find.byKey(const Key('badge-A')), findsOneWidget);
    });

    testWidgets('Android 11: says why it asks for location', (tester) async {
      final phone = FakePhone()..now = const AccessReport(granted: false, explain: false, legacy: true);
      await pumpApp(tester, _badge()..bluetooth = PhoneBluetooth.notAllowed, store: MemoryStore(), phone: phone);
      expect(find.textContaining('never looks at where you are'), findsOneWidget);
      expect(find.textContaining('nearby devices'), findsNothing);
    });
  });

  group('Bluetooth trouble elsewhere (SR6)', () {
    for (final problem in const <PhoneBluetooth>[
      PhoneBluetooth.off, PhoneBluetooth.notAllowed, PhoneBluetooth.unsupported,
    ]) {
      testWidgets('${problem.name} opens Connect at once; the badge comes back by itself', (tester) async {
        final link = _badge();
        await pumpApp(tester, link, phone: FakePhone()..now = _unasked);
        expect(find.byType(HomeShell), findsOneWidget);
        link.bluetooth = problem;
        await settle(tester);
        expect(find.byType(ConnectScreen), findsOneWidget);
        expect(find.byType(BadgeIllustration), findsNothing);
        final connects = link.connectCount;
        await settle(tester, 5000);
        expect(link.connectCount, connects);
        link.bluetooth = PhoneBluetooth.ready;
        await settle(tester, 1500);
        expect(find.byType(HomeShell), findsOneWidget);
        expect(find.text('Connected'), findsOneWidget);
      });
    }

    testWidgets('at launch too', (tester) async {
      await pumpApp(tester, _badge()..bluetooth = PhoneBluetooth.off);
      expect(find.text('Bluetooth\nis off.'), findsOneWidget);
    });

    testWidgets('location off and "unknown" change nothing (SRA10)', (tester) async {
      final link = _badge();
      await pumpApp(tester, link);
      link.bluetooth = PhoneBluetooth.locationOff;
      await settle(tester);
      expect(find.text('Connected'), findsOneWidget);
      link.bluetooth = PhoneBluetooth.off;
      await settle(tester);
      link.bluetooth = PhoneBluetooth.unknown;
      await settle(tester);
      expect(find.text('Bluetooth\nis off.'), findsOneWidget);
    });

    for (final refused in const <bool>[true, false]) {
      testWidgets('it connects by itself after every outage, ${refused ? 'but not when it refused' : 'twice'} (SRA8)',
          (tester) async {
        final link = _badge()..refusePairing = refused;
        await pumpApp(tester, link);
        for (var i = 0; i < 2; i++) {
          link.bluetooth = PhoneBluetooth.off;
          await settle(tester);
          link.bluetooth = PhoneBluetooth.ready;
          await settle(tester, 1500);
          expect(find.byType(refused ? ConnectScreen : HomeShell), findsOneWidget);
        }
        if (refused) expect(find.text('Hold Play,\nthen try\nagain.'), findsOneWidget);
      });
    }
  });

  group('Background (SR12..SR14)', () {
    testWidgets('lets the badge go, stays quiet, and is back on return', (tester) async {
      final link = _badge();
      final phone = FakePhone();
      await pumpApp(tester, link, phone: phone);
      final drops = link.disconnectCount;
      leaveApp(tester);
      await settle(tester, 100);
      expect(link.disconnectCount, drops + 1);
      expect(phone.calls, <String>['background done']);
      final connects = link.connectCount;
      await settle(tester, 90000);
      expect(link.connectCount, connects);
      returnToApp(tester);
      await settle(tester);
      expect(link.connectCount, connects + 1);
      expect(find.text('Connected'), findsOneWidget);
    });

    testWidgets('a system question over the app does not count', (tester) async {
      final link = _badge();
      await pumpApp(tester, link);
      final drops = link.disconnectCount;
      tester.binding.handleAppLifecycleStateChanged(AppLifecycleState.inactive);
      await settle(tester, 3000);
      expect(link.disconnectCount, drops);
      tester.binding.handleAppLifecycleStateChanged(AppLifecycleState.resumed);
    });

    testWidgets('what was already done is sent first (SRA2)', (tester) async {
      final link = _badge();
      await pumpApp(tester, link);
      link.sendDelay = () => Future<void>.delayed(const Duration(milliseconds: 300));
      await tester.tap(find.byKey(const Key('mode-card-1')));
      final drops = link.disconnectCount;
      leaveApp(tester);
      await settle(tester, 200);
      expect(link.disconnectCount, drops);
      await settle(tester, 1000);
      expect(link.storedSettings.mode, 1);
      expect(link.disconnectCount, drops + 1);
    });

    testWidgets('a palette still being dragged is sent whole before the badge is let go (SRA2, SPEC-V3 A35)',
        (tester) async {
      final link = _badge()..setStoredSettings(BadgeSettings()..activePalette = <int>[0xFF0000, 0x00FF00]);
      await pumpApp(tester, link);
      await tapKey(tester, 'tab-studio');
      await tapKey(tester, 'palette-edit');
      final slider = find.byKey(const Key('color-hue-slider'));
      await tester.ensureVisible(slider);
      await tester.pump();
      final finger = await tester.startGesture(tester.getCenter(slider));
      for (var i = 0; i < 4; i++) {
        await finger.moveBy(const Offset(15, 0));
        await tester.pump(const Duration(milliseconds: 10));
      }
      leaveApp(tester);
      await settle(tester, 300);
      final sent = link.storedSettings.activePalette;
      expect(sent, hasLength(2));
      expect(sent.first, isNot(0xFF0000));
      expect(sent.last, 0x00FF00);
      await finger.up();
      returnToApp(tester);
      await settle(tester);
      expect(link.storedSettings.activePalette, sent);
    });

    testWidgets('resting lights wake when the person comes back (SPEC-V3 VA11)', (tester) async {
      final link = FakeBadgeLink(badges: const <FoundBadge>[badgeA], status: status(playing: false));
      await pumpApp(tester, link);
      link.pushPlayerState(const PlayerState(capabilities: PlayerState.allCapabilities, lightsOff: true));
      await settle(tester);
      expect(find.text('Lights resting'), findsOneWidget);
      leaveApp(tester);
      await settle(tester, 5000);
      expect(link.playerState.lightsOff, isTrue);
      returnToApp(tester);
      await settle(tester);
      expect(find.text('Lights resting'), findsNothing);
      expect(find.text('Connected'), findsOneWidget);
    });

    testWidgets('a badge that does not answer is let go after 2 s; coming back sooner keeps the link',
        (tester) async {
      final link = _badge();
      await pumpApp(tester, link);
      final never = Completer<void>();
      link.sendDelay = () => never.future;
      await tester.tap(find.byKey(const Key('mode-card-1')));
      await settle(tester);
      final drops = link.disconnectCount;
      leaveApp(tester);
      await settle(tester, 1000);
      returnToApp(tester);
      await settle(tester, 1500); // the first pause's limit has passed
      expect(link.disconnectCount, drops);
      leaveApp(tester);
      await settle(tester, 2100);
      expect(link.disconnectCount, drops + 1);
      never.complete();
      link.sendDelay = null;
      returnToApp(tester);
      await settle(tester);
      expect(find.text('Connected'), findsOneWidget);
    });

    testWidgets('no attempts in the background while reconnecting', (tester) async {
      final link = _badge();
      await pumpApp(tester, link);
      link
        ..connectError = const BadgeLinkException('gone')
        ..dropLink();
      await settle(tester, 1500);
      leaveApp(tester);
      await settle(tester, 100);
      final connects = link.connectCount;
      await settle(tester, 90000);
      expect(link.connectCount, connects);
      expect(find.byType(HomeShell), findsOneWidget);
      link.connectError = null;
      returnToApp(tester);
      await settle(tester);
      expect(find.text('Connected'), findsOneWidget);
    });

    testWidgets('Connect: no scans while away; the refusal is still there on return (SRA4)', (tester) async {
      final link = _badge()..refusePairing = true;
      await pumpApp(tester, link, store: MemoryStore());
      await settle(tester, 1000);
      await tapKey(tester, 'pair-button');
      leaveApp(tester);
      await settle(tester, 100);
      final (scans, connects) = (link.scanCount, link.connectCount);
      await settle(tester, 10000);
      expect((link.scanCount, link.connectCount), (scans, connects));
      returnToApp(tester);
      await settle(tester);
      expect(link.scanCount, scans + 1);
      expect(link.connectCount, connects + 1);
      expect(find.text('Hold Play,\nthen try\nagain.'), findsOneWidget);
    });

    testWidgets('pairing goes on in the background, then the badge is let go (SR14)', (tester) async {
      final link = _SlowPairing();
      final store = MemoryStore();
      await pumpApp(tester, link, store: store);
      await settle(tester, 1000);
      await tapKey(tester, 'pair-button');
      final drops = link.disconnectCount;
      leaveApp(tester);
      await settle(tester, 5000);
      expect(link.disconnectCount, drops);
      link.answer.complete();
      await settle(tester, 100);
      expect(link.disconnectCount, drops + 1);
      expect(store.values['badge'], contains('"A"'));
      returnToApp(tester);
      await settle(tester);
      expect(find.text('Connected'), findsOneWidget);
    });

    testWidgets('an update keeps its link; the badge is let go when it has ended (SR14)', (tester) async {
      final link = HalfwayLink()..infoBuild = 6;
      await pumpApp(tester, link, bundle: firmware(size: 40000));
      await tapKey(tester, 'tab-device');
      await tapKey(tester, 'ota-update-button');
      await tapKey(tester, 'dialog-confirm');
      await settleReal(tester, 1500);
      final drops = link.disconnectCount;
      leaveApp(tester);
      await settleReal(tester, 1000);
      expect(link.disconnectCount, drops);
      link.resume();
      await settleReal(tester);
      expect(link.infoBuild, 7);
      final connects = link.connectCount;
      await settle(tester, 20000);
      expect(link.connectCount, connects);
      returnToApp(tester);
      await settle(tester);
      expect(find.text('All done'), findsOneWidget);
      expect(link.connectCount, connects + 1);
    });

    testWidgets('a confirmed "forget" still reaches the badge (SRA2)', (tester) async {
      final link = _SlowCommands();
      await pumpApp(tester, link);
      await tapKey(tester, 'tab-device');
      await tapKey(tester, 'row-phones');
      await tapKey(tester, 'forget-phones-button');
      await tester.tap(find.byKey(const Key('dialog-confirm')));
      await tester.pump(const Duration(milliseconds: 50));
      leaveApp(tester);
      await settle(tester, 1500);
      expect(link.commands, <int>[commandForgetAllPhones]);
      returnToApp(tester);
      await settle(tester);
      expect(find.byType(ConnectScreen), findsOneWidget);
    });
  });

  group('The real link', () {
    test('Bluetooth states (SR4)', () async {
      final ble = _Ble();
      final seen = ReactiveBleBadgeLink(ble: ble).phoneBluetooth().toList();
      await pumpEventQueue();
      BleStatus.values.forEach(ble.statuses.add);
      await ble.statuses.close();
      expect(await seen, <PhoneBluetooth>[
        for (final s in BleStatus.values)
          switch (s) {
            BleStatus.unknown => PhoneBluetooth.unknown,
            BleStatus.unsupported => PhoneBluetooth.unsupported,
            BleStatus.unauthorized => PhoneBluetooth.notAllowed,
            BleStatus.poweredOff => PhoneBluetooth.off,
            BleStatus.locationServicesDisabled => PhoneBluetooth.locationOff,
            BleStatus.ready => PhoneBluetooth.ready,
          },
      ]);
    });

    test('an unfinished disconnect never touches the next link; a disconnect ends a waiting connect (SRA3)', () async {
      final ble = _Ble();
      final link = ReactiveBleBadgeLink(ble: ble);
      final first = link.connect('A');
      await pumpEventQueue();
      ble.links.last.add(_up('A'));
      await first;

      ble.slowCancel = Completer<void>();
      final bye = link.disconnect();
      expect(link.deviceId, isNull);
      final second = link.connect('A');
      await pumpEventQueue();
      ble.links.last.add(_up('A'));
      await second;
      ble.slowCancel!.complete();
      await bye;
      expect(link.deviceId, 'A');

      ble.slowCancel = Completer<void>();
      final count = ble.links.length;
      final third = expectLater(link.connect('B'), throwsA(isA<BadgeLinkException>()));
      unawaited(link.disconnect());
      ble.slowCancel!.complete();
      await third;
      expect(ble.links, hasLength(count));
      expect(link.deviceId, isNull);
    });
  });
}

ConnectionStateUpdate _up(String id) =>
    ConnectionStateUpdate(deviceId: id, connectionState: DeviceConnectionState.connected, failure: null);

/// Just enough of the BLE library.
class _Ble implements FlutterReactiveBle {
  final StreamController<BleStatus> statuses = StreamController<BleStatus>();
  final List<StreamController<ConnectionStateUpdate>> links = <StreamController<ConnectionStateUpdate>>[];
  Completer<void>? slowCancel;

  @override
  Stream<BleStatus> get statusStream => statuses.stream;

  @override
  Stream<ConnectionStateUpdate> connectToDevice({
    required String id,
    Map<Uuid, List<Uuid>>? servicesWithCharacteristicsToDiscover,
    Duration? connectionTimeout,
  }) {
    links.add(StreamController<ConnectionStateUpdate>(onCancel: () => slowCancel?.future));
    return links.last.stream;
  }

  @override
  dynamic noSuchMethod(Invocation invocation) => super.noSuchMethod(invocation);
}

class _SlowPhone extends FakePhone {
  final Completer<AccessReport> done = Completer<AccessReport>();

  @override
  Future<AccessReport> request() {
    calls.add('request');
    return done.future;
  }
}

/// The person takes their time with the phone's pairing question.
class _SlowPairing extends FakeBadgeLink {
  _SlowPairing() : super(badges: const <FoundBadge>[badgeA], status: status());

  final Completer<void> answer = Completer<void>();

  @override
  Future<BadgeSettings> readSettings() async {
    await answer.future;
    return super.readSettings();
  }
}

class _SlowCommands extends FakeBadgeLink {
  _SlowCommands() : super(badges: const <FoundBadge>[badgeA], status: status());

  @override
  Future<void> writeCommand(List<int> bytes) async {
    await Future<void>.delayed(const Duration(milliseconds: 500));
    // Too late once the link is gone
    if (connectedId != null) await super.writeCommand(bytes);
  }

  @override
  Future<void> disconnect() {
    connectedId = null;
    return super.disconnect();
  }
}
