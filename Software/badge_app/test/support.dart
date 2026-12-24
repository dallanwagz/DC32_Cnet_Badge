import 'dart:async';
import 'dart:io' show sleep;
import 'dart:typed_data';

import 'package:flutter_test/flutter_test.dart';
import 'package:material_ui/material_ui.dart';

import 'package:fony_bitman/app/firmware_bundle.dart';
import 'package:fony_bitman/app/phone_access.dart';
import 'package:fony_bitman/app/screen_awake.dart';
import 'package:fony_bitman/app/store.dart';
import 'package:fony_bitman/badge_link.dart';
import 'package:fony_bitman/main.dart';
import 'package:fony_bitman/protocol.dart';

const FoundBadge badgeA = FoundBadge(id: 'A', name: 'FONY BITMAN', rssi: -48);
const FoundBadge badgeB = FoundBadge(id: 'B', name: 'Fony Bitman 2', rssi: -71);

BadgeStatus status({
  int mode = 0,
  bool a2dp = true,
  bool playing = true,
  bool muted = false,
  int volume = 57,
  int pairing = 0,
  int modes = modeCount,
  int idleAnim = 0,
}) =>
    BadgeStatus(
      protoVersionValue: statusVersion,
      mode: mode,
      a2dpConnected: a2dp,
      playing: playing,
      muted: muted,
      volume: volume,
      pairingSecondsLeft: pairing,
      modes: modes,
      idleAnimations: 8,
      idleAnim: idleAnim,
    );

/// Firmware from before the player link.
FakeBadgeLink withoutPlayer(FakeBadgeLink link) => link..playerState = PlayerState.unsupported;

/// A phone that already knows badge A.
MemoryStore rememberedStore() => MemoryStore(<String, String>{'badge': '{"id":"A","name":"FONY BITMAN"}'});

BundledFirmware firmware({int build = 7, int size = 3000}) {
  final image = Uint8List.fromList(List<int>.generate(size, (i) => i & 0xFF));
  return BundledFirmware(
      image, FirmwareManifest(build: build, version: '$build-test', size: size, sha256: '00' * 32));
}

/// The LEDs never stop moving, so pumpAndSettle would never return: run time forward instead.
Future<void> settle(WidgetTester tester, [int ms = 600]) async {
  for (var t = 0; t < ms; t += 50) {
    await tester.pump(const Duration(milliseconds: 50));
  }
}

class FakeScreen implements ScreenAwake {
  final List<String> calls = <String>[];

  /// The phone refuses.
  bool broken = false;

  Future<void> _call(String name) async {
    calls.add(name);
    if (broken) throw StateError('no wakelock');
  }

  @override
  Future<void> hold() => _call('hold');

  @override
  Future<void> release() => _call('release');
}

/// A phone whose system questions the test answers.
class FakePhone implements PhonePort {
  FakePhone({this.isAndroid = true});

  @override
  bool isAndroid;

  AccessReport now = const AccessReport(granted: true, explain: false);

  /// What the next request answers; it becomes [now].
  AccessReport? answer;

  /// Everything the app asked for, in order.
  final List<String> calls = <String>[];

  @override
  Future<AccessReport> permission() async => now;

  @override
  Future<AccessReport> request() async {
    calls.add('request');
    return now = answer ?? now;
  }

  @override
  Future<void> openAppSettings() async => calls.add('app settings');

  @override
  Future<void> turnOnBluetooth() async => calls.add('bluetooth on');

  @override
  Future<void> openLocationSettings() async => calls.add('location settings');

  @override
  Future<void> openBluetoothSettings() async => calls.add('bluetooth settings');

  /// What [canConnectSound] and [connectSound] answer; the second waits for [soundQuestion].
  bool canSound = true;
  bool soundStarts = true;
  Completer<void>? soundQuestion;

  @override
  Future<bool> canConnectSound(String id) async => canSound;

  @override
  Future<bool> connectSound(String id, {required bool hasKey}) async {
    calls.add('connect sound $id${hasKey ? ' with key' : ''}');
    await soundQuestion?.future;
    return soundStarts;
  }

  @override
  Future<void> endSound() async => calls.add('end sound');

  @override
  Future<void> backgroundDone() async => calls.add('background done');
}

/// The app goes to the background, step by step as on a phone.
void leaveApp(WidgetTester tester) => <AppLifecycleState>[
      AppLifecycleState.inactive, AppLifecycleState.hidden, AppLifecycleState.paused,
    ].forEach(tester.binding.handleAppLifecycleStateChanged);

void returnToApp(WidgetTester tester) => <AppLifecycleState>[
      AppLifecycleState.hidden, AppLifecycleState.inactive, AppLifecycleState.resumed,
    ].forEach(tester.binding.handleAppLifecycleStateChanged);

/// Runs the whole app on an iPhone-sized screen.
Future<void> pumpApp(
  WidgetTester tester,
  FakeBadgeLink link, {
  MemoryStore? store,
  BundledFirmware? bundle,
  FakeScreen? screen,
  FakePhone? phone,
  double textScale = 1,
  Size size = const Size(390, 844),
}) async {
  tester.view.devicePixelRatio = 1;
  tester.view.physicalSize = size;
  tester.view.padding = const FakeViewPadding(top: 59, bottom: 34);
  tester.platformDispatcher.textScaleFactorTestValue = textScale;
  addTearDown(tester.view.reset);
  addTearDown(tester.platformDispatcher.clearTextScaleFactorTestValue);
  addTearDown(link.close);
  await tester.pumpWidget(FonyBitmanApp(
    link: link,
    store: store ?? rememberedStore(),
    firmwareLoader: () async => bundle,
    screenAwake: screen ?? FakeScreen(),
    phone: phone ?? FakePhone(),
    otaSleep: (_) async {},
  ));
  // Leave nothing running: the controller owns timers.
  addTearDown(() => tester.pumpWidget(const SizedBox()));
  await settle(tester);
}

Future<void> tapKey(WidgetTester tester, String key) async {
  final finder = find.byKey(Key(key));
  if (finder.evaluate().isEmpty) {
    await tester.scrollUntilVisible(finder, 100, scrollable: find.byType(Scrollable).first);
  }
  await tester.ensureVisible(finder);
  await tester.pump();
  await tester.tap(finder);
  await settle(tester);
}

/// Like [settle], but also lets futures of the real event loop finish: cancelling a broadcast stream, which the
/// updater does at the end of a transfer, completes outside the test's fake time.
Future<void> settleReal(WidgetTester tester, [int ms = 3000]) async {
  for (var t = 0; t < ms; t += 100) {
    await tester.runAsync(() => Future<void>.delayed(const Duration(milliseconds: 1)));
    await tester.pump(const Duration(milliseconds: 100));
  }
}

/// Stops taking data part of the way, so the progress screen can be seen.
class HalfwayLink extends FakeBadgeLink {
  HalfwayLink() : super(badges: const <FoundBadge>[badgeA], status: status());

  bool _open = false;
  int _sent = 0;

  void resume() => _open = true;

  @override
  Future<void> otaData(List<int> bytes) async {
    _sent += bytes.length;
    if (!_open && _sent > 24000) sleep(const Duration(milliseconds: 260)); // the updater reports every 250 ms
    while (!_open && _sent > 25000) {
      await Future<void>.delayed(const Duration(milliseconds: 100));
    }
    return super.otaData(bytes);
  }
}
