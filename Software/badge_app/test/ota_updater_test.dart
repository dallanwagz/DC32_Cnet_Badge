// SPEC-OTA V3/V4: the update sequence against FakeBadgeLink's simulated badge.
import 'dart:typed_data';

import 'package:flutter_test/flutter_test.dart';
import 'package:fony_bitman/badge_link.dart';
import 'package:fony_bitman/ota_updater.dart';
import 'package:fony_bitman/protocol.dart';
import 'package:fony_bitman/screens/firmware_section.dart';
import 'package:material_ui/material_ui.dart';

Uint8List _image(int n) => Uint8List.fromList(List<int>.generate(n, (i) => (i * 31 + 7) & 0xFF));

FirmwareManifest _manifest(Uint8List image, int build) =>
    FirmwareManifest(build: build, version: '$build-test', size: image.length, sha256: 'ab' * 32);

Future<void> _noWait(Duration _) async {}

Future<FakeBadgeLink> _connected() async {
  final link = FakeBadgeLink();
  await link.connect('badge-1');
  return link;
}

void main() {
  test('a full update installs the image, reconnects and confirms (G5, G8)', () async {
    final link = await _connected();
    addTearDown(link.close);
    final image = _image(5000);
    link.otaExpectedImage = image;
    final phases = <String>[];
    final updater = OtaUpdater(link: link, image: image, manifest: _manifest(image, 2), sleep: _noWait);

    final info = await updater.run((p) => phases.add(p.phase));

    expect(info.build, 2);
    expect(info.imageState, 0);
    expect(updater.committed, isTrue);
    expect(link.otaControlWrites.first.first, otaCommandBegin);
    expect(link.otaControlWrites.map((w) => w.first), containsAllInOrder(<int>[otaCommandBegin, otaCommandEnd,
      otaCommandConfirm]));
    expect(link.connectCount, greaterThanOrEqualTo(2)); // reconnected after the restart
    expect(phases, containsAllInOrder(<String>['Preparing the badge', 'Sending', 'Verifying on the badge',
      'Restarting the badge', 'Confirming the new firmware']));
  });

  test('BEGIN while music plays fails with the stop-the-music error (G6)', () async {
    final link = await _connected();
    addTearDown(link.close);
    link.otaPlaying = true;
    final image = _image(1000);
    final updater = OtaUpdater(link: link, image: image, manifest: _manifest(image, 2), sleep: _noWait);
    await expectLater(updater.run((_) {}),
        throwsA(isA<OtaFailure>().having((f) => f.code, 'code', otaErrorPlaying)));
    expect(updater.committed, isFalse);
  });

  test('a lost chunk aborts with the out-of-order error (T3/G4)', () async {
    final link = await _connected();
    addTearDown(link.close);
    link.otaDropChunk = 3;
    final image = _image(4000);
    final updater = OtaUpdater(link: link, image: image, manifest: _manifest(image, 2), sleep: _noWait);
    await expectLater(updater.run((_) {}), throwsA(isA<OtaFailure>().having((f) => f.code, 'code', 5)));
    expect(link.infoBuild, 1); // still the old firmware
  });

  test('Cancel sends ABORT and keeps the old firmware (G5)', () async {
    final link = await _connected();
    addTearDown(link.close);
    final image = _image(4000);
    final updater = OtaUpdater(link: link, image: image, manifest: _manifest(image, 2), sleep: _noWait);
    updater.cancel();
    await expectLater(updater.run((_) {}), throwsA(isA<OtaFailure>()));
    expect(link.otaControlWrites.last, <int>[otaCommandAbort]);
    expect(link.otaStatus.state, otaStateIdle);
    expect(link.infoBuild, 1);
  });

  test('a link that stops answering ends the update with a message instead of hanging', () async {
    final link = await _connected();
    addTearDown(link.close);
    link.otaHangReads = true;
    final image = _image(1000);
    final updater = OtaUpdater(link: link, image: image, manifest: _manifest(image, 2), sleep: _noWait);
    await expectLater(updater.run((_) {}),
        throwsA(isA<OtaFailure>().having((f) => f.message, 'message', contains('Lost the connection'))));
  }, timeout: const Timeout(Duration(seconds: 30)));

  test('an image that does not match its manifest is refused before anything is sent', () async {
    final link = await _connected();
    addTearDown(link.close);
    final image = _image(100);
    final wrong = FirmwareManifest(build: 2, version: '2', size: 99, sha256: 'ab' * 32);
    final updater = OtaUpdater(link: link, image: image, manifest: wrong, sleep: _noWait);
    await expectLater(updater.run((_) {}), throwsA(isA<OtaFailure>()));
    expect(link.otaControlWrites, isEmpty);
  });

  test('protocol: INFO and status decode, BEGIN and DATA packets (T1..T4)', () {
    final info = BadgeInfo.decode(<int>[2, 0x12, 0x34, 0, 0, 1, 0, 0, ...'7-abc'.codeUnits,
      ...List<int>.filled(27, 0)]);
    expect(info!.build, 0x3412);
    expect(info.slot, 1);
    expect(info.version, '7-abc');
    expect(BadgeInfo.decode(<int>[1, 2, 3]), isNull);
    final st = OtaStatus.decode(<int>[1, 0, 0x10, 0x27, 0, 0]);
    expect(st!.state, otaStateReceiving);
    expect(st.received, 10000);
    final begin = otaBeginPacket(0x01020304, List<int>.filled(32, 0xAB), 9);
    expect(begin.length, 41);
    expect(begin.sublist(0, 5), <int>[0x10, 4, 3, 2, 1]);
    expect(begin.sublist(37), <int>[9, 0, 0, 0]);
    expect(otaDataPacket(258, <int>[7, 8]), <int>[2, 1, 0, 0, 7, 8]);
  });

  testWidgets('the firmware section offers an update only when the bundled build is newer (V2)', (tester) async {
    final link = await _connected();
    addTearDown(link.close);
    final image = _image(3000);
    link.otaExpectedImage = image;
    final bundle = BundledFirmware(image, _manifest(image, 2));
    await tester.pumpWidget(MaterialApp(
      home: Scaffold(body: SingleChildScrollView(
        child: FirmwareSection(link: link, loader: () async => bundle, sleep: _noWait),
      )),
    ));
    await tester.pumpAndSettle();
    expect(find.textContaining('On the badge: 1-test (build 1)'), findsOneWidget);
    expect(find.byKey(const Key('ota-update-button')), findsOneWidget);

    await tester.tap(find.byKey(const Key('ota-update-button')));
    await tester.pumpAndSettle();
    expect(find.textContaining('Keep the phone near the powered badge'), findsOneWidget); // G9 wording
    await tester.tap(find.byKey(const Key('ota-confirm-button')));
    await tester.pump();
    await tester.pump(const Duration(milliseconds: 50));
    // The progress screen is up; the whole sequence itself is covered by the OtaUpdater tests above.
    expect(find.text('Firmware update'), findsOneWidget);
    expect(find.byKey(const Key('ota-phase')), findsOneWidget);
  });

  testWidgets('no update button when the badge already runs the bundled build (V2)', (tester) async {
    final link = await _connected();
    addTearDown(link.close);
    final image = _image(3000);
    final bundle = BundledFirmware(image, _manifest(image, 1));
    await tester.pumpWidget(MaterialApp(
      home: Scaffold(body: SingleChildScrollView(
        child: FirmwareSection(link: link, loader: () async => bundle, sleep: _noWait),
      )),
    ));
    await tester.pumpAndSettle();
    expect(find.byKey(const Key('ota-update-button')), findsNothing);
    expect(find.byKey(const Key('ota-advanced')), findsOneWidget);
  });
}
