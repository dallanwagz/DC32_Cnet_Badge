// SPEC-OTA V3/V4: the update sequence against FakeBadgeLink's simulated badge.
import 'dart:async';
import 'dart:typed_data';

import 'package:flutter_test/flutter_test.dart';
import 'package:fony_bitman/badge_link.dart';
import 'package:fony_bitman/ota_updater.dart';
import 'package:fony_bitman/protocol.dart';

import 'support.dart' show settleReal;

Uint8List _image(int n) => Uint8List.fromList(List<int>.generate(n, (i) => (i * 31 + 7) & 0xFF));

FirmwareManifest _manifest(Uint8List image, int build) =>
    FirmwareManifest(build: build, version: '$build-test', size: image.length, sha256: 'ab' * 32);

Future<void> _noWait(Duration _) async {}

Future<FakeBadgeLink> _connected() async {
  final link = FakeBadgeLink();
  await link.connect('badge-1');
  return link;
}

/// Its SETTINGS answer only when the test says so.
class _SlowSettings extends FakeBadgeLink {
  final Completer<void> asked = Completer<void>();
  final Completer<void> answer = Completer<void>();
  int infoReads = 0;

  @override
  Future<BadgeSettings> readSettings() async {
    if (!asked.isCompleted) asked.complete();
    await answer.future;
    return super.readSettings();
  }

  @override
  Future<BadgeInfo> readInfo() {
    infoReads++;
    return super.readInfo();
  }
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

  testWidgets('a badge that stops answering ends the update with a message instead of hanging (G18)', (tester) async {
    final link = await _connected();
    link.otaHangReads = true;
    final image = _image(1000);
    final updater = OtaUpdater(link: link, image: image, manifest: _manifest(image, 2));
    Object? error;
    updater.run((_) {}).then<void>((_) {}, onError: (Object e) {
      error = e;
    });
    await settleReal(tester, 40000);
    expect(error, isA<OtaFailure>().having((f) => f.message, 'message', contains('interrupted 4 times')));
    expect(link.connectCount, 5);
  });

  group('A lost link (G18)', () {
    Future<(FakeBadgeLink, OtaUpdater, Uint8List)> start() async {
      final link = await _connected();
      addTearDown(link.close);
      final image = _image(20000);
      link.otaExpectedImage = image;
      return (link, OtaUpdater(link: link, image: image, manifest: _manifest(image, 2), sleep: _noWait), image);
    }

    int begins(FakeBadgeLink link) => link.otaControlWrites.where((w) => w.first == otaCommandBegin).length;

    test('OV1: the update starts over from 0 by itself and says so', () async {
      final (link, updater, _) = await start();
      link.otaDropAt.addAll(<int>[12000, 5000, 19999]);
      final seen = <OtaProgress>[];
      final info = await updater.run(seen.add);
      expect(info.build, 2);
      expect(begins(link), 4);
      final again = seen.indexWhere((p) => p.phase == 'Trying again');
      expect(seen[again].acked, 0);
      expect(seen[again].attempt, 1);
      expect(seen[again + 1].phase, 'Preparing the badge');
      expect(seen[again + 1].attempt, 2);
      expect(seen.last.attempt, 4);
    });

    test('OV1: the fourth drop ends it, with the old firmware', () async {
      final (link, updater, _) = await start();
      link.otaDropAt.addAll(<int>[1000, 1000, 1000, 1000]);
      await expectLater(updater.run((_) {}),
          throwsA(isA<OtaFailure>().having((f) => f.message, 'message', contains('interrupted 4 times'))));
      expect(begins(link), 4);
      expect(link.infoBuild, 1);
      expect(updater.committed, isFalse);
    });

    test('OV5: a lost chunk (error 5) starts over on a new link', () async {
      final (link, updater, _) = await start();
      link.otaDropChunk = 3;
      expect((await updater.run((_) {})).build, 2);
      expect(begins(link), 2);
      expect(link.connectCount, 3); // first, after the error, after the restart
    });

    test('OV5: which errors start over', () {
      expect(<int>[for (var e = 0; e <= 14; e++) if (otaTransferError(e)) e], <int>[5, 12, 14]);
    });

    for (final stallAt in <int>[60, 112]) {
      test('OV6: no progress with the link up starts over after 10 s, stalled at chunk $stallAt', () async {
        final (link, _, image) = await start();
        link.otaStallChunk = stallAt; // 112 is the last one
        var now = DateTime(2026);
        final updater = OtaUpdater(link: link, image: image, manifest: _manifest(image, 2), clock: () => now,
            sleep: (d) async => now = now.add(d));
        DateTime? again;
        final info = await updater.run((p) {
          if (p.phase == 'Trying again') again ??= now;
        });
        expect(info.build, 2);
        expect(begins(link), 2);
        final took = again!.difference(DateTime(2026));
        expect(took, greaterThanOrEqualTo(OtaUpdater.stallLimit));
        expect(took, lessThan(const Duration(seconds: 14)));
      });
    }

    test('OV7: an older transfer of this link is ended with ABORT, not taken for the new one', () async {
      final (link, updater, _) = await start();
      link.otaStatus = const OtaStatus(otaStateReceiving, 0, 10100);
      expect((await updater.run((_) {})).build, 2);
      expect(link.otaControlWrites.map((w) => w.first).take(2), <int>[otaCommandAbort, otaCommandBegin]);
      expect(begins(link), 1);
    });

    for (final (error, sent) in <(int, int)>[(5, 2), (12, 2), (14, 2), (3, 1), (6, 1), (7, 1), (8, 1)]) {
      test('OV8: the badge failed with error $error at END and the link dropped', () async {
        final (link, updater, _) = await start();
        link.otaErrorAtEnd = error;
        final run = updater.run((_) {});
        if (sent == 2) {
          expect((await run).build, 2);
        } else {
          await expectLater(run, throwsA(isA<OtaFailure>()
              .having((f) => f.code, 'code', error)
              .having((f) => f.message, 'message', contains(otaErrorMessage(error)))));
          expect(link.infoBuild, 1);
        }
        expect(begins(link), sent);
      });
    }

    test('OV8: an error left from before this update does not end it', () async {
      final (link, updater, _) = await start();
      link.otaStatus = const OtaStatus(otaStateError, 7, 0);
      link.dropLink(); // before BEGIN
      await expectLater(updater.run((_) {}), throwsA(isA<OtaFailure>())); // not connected at all
      await link.connect('badge-1');
      link.otaDropAt.add(1000);
      expect((await updater.run((_) {})).build, 2);
      expect(begins(link), 2);
    });

    test('OV9: Cancel after END sends no ABORT and the update runs on to CONFIRM', () async {
      final (link, updater, _) = await start();
      final could = <String, bool>{};
      final info = await updater.run((p) {
        could[p.phase] = updater.canCancel;
        if (p.phase == 'Verifying on the badge') updater.cancel();
      });
      expect(info.build, 2);
      expect(info.imageState, 0);
      expect(link.otaControlWrites.map((w) => w.first), <int>[otaCommandBegin, otaCommandEnd, otaCommandConfirm]);
      expect(could['Sending'], isTrue);
      expect(could['Verifying on the badge'], isFalse);
      expect(could['Restarting the badge'], isFalse);
    });

    test('OV9: Cancel after END, and the image is bad: the real error, not "cancelled"', () async {
      final (link, updater, _) = await start();
      link.otaExpectedImage = _image(19999);
      await expectLater(
          updater.run((p) {
            if (p.phase == 'Verifying on the badge') updater.cancel();
          }),
          throwsA(isA<OtaFailure>().having((f) => f.code, 'code', 7)));
      expect(link.otaControlWrites.map((w) => w.first), isNot(contains(otaCommandAbort)));
    });

    test('OV9: Cancel works again once the update has started over', () async {
      final (link, updater, _) = await start();
      link.otaDropAtEnd = 'before';
      await expectLater(
          updater.run((p) {
            if (p.attempt == 2 && p.phase == 'Sending') {
              expect(updater.canCancel, isTrue);
              updater.cancel();
            }
          }),
          throwsA(isA<OtaFailure>().having((f) => f.message, 'message', contains('cancelled'))));
      expect(link.otaControlWrites.last, <int>[otaCommandAbort]);
      expect(link.infoBuild, 1);
    });

    test('OV9: Cancel, and the badge never says what became of END: no claim about its firmware', () async {
      final (link, updater, _) = await start();
      link.otaDropAtEnd = 'stuck';
      await expectLater(
          updater.run((p) {
            if (p.phase == 'Trying again') updater.cancel();
          }),
          throwsA(isA<OtaFailure>().having((f) => f.message, 'message', contains('still busy with the new firmware'))));
      expect(begins(link), 1);
    });

    test('OV9: Cancel while the second transfer connects again, with the badge out of reach', () async {
      final (link, updater, _) = await start();
      link.otaDropAtEnd = 'before';
      await expectLater(
          updater.run((p) {
            if (p.attempt == 2 && p.phase == 'Preparing the badge') link.otaDropAt.add(15000);
            if (p.attempt == 2 && p.phase == 'Trying again') {
              expect(updater.canCancel, isTrue);
              link.connectError = const BadgeLinkException('gone');
              updater.cancel();
            }
          }),
          throwsA(isA<OtaFailure>().having((f) => f.message, 'message', contains('cancelled'))));
      expect(link.connectCount, 2); // no further tries
    });

    test('OV10: every connection of an update goes to the badge it began with', () async {
      final (link, updater, _) = await start();
      link.otaDropAt.addAll(<int>[12000, 5000]);
      link.otaDropAtEnd = 'done';
      await updater.run((_) {});
      expect(link.connectIds.length, greaterThan(3));
      expect(link.connectIds.toSet(), <String>{'badge-1'});
    });

    for (final (drop, commits) in <(String, bool)>[('before', false), ('verifying', true)]) {
      test('Cancel after a drop at END waits for what the badge did: $drop', () async {
        final (link, updater, _) = await start();
        link.otaDropAtEnd = drop;
        final run = updater.run((p) {
          if (p.phase == 'Trying again') updater.cancel();
        });
        if (commits) {
          expect((await run).imageState, 0);
        } else {
          await expectLater(run, throwsA(isA<OtaFailure>().having((f) => f.message, 'message', contains('cancelled'))));
          expect(link.infoBuild, 1);
        }
        expect(begins(link), 1);
      });
    }

    test('Cancel while the new link is being encrypted leaves nothing running', () async {
      final slow = _SlowSettings();
      addTearDown(slow.close);
      await slow.connect('badge-1');
      slow.otaDropAt.add(1000);
      final image = _image(20000);
      final running = OtaUpdater(link: slow, image: image, manifest: _manifest(image, 2), sleep: _noWait);
      final ends = expectLater(running.run((_) {}),
          throwsA(isA<OtaFailure>().having((f) => f.message, 'message', contains('cancelled'))));
      await slow.asked.future;
      running.cancel();
      await ends;
      slow.answer.complete();
      await Future<void>.delayed(const Duration(milliseconds: 20));
      expect(slow.infoReads, 0);
    });

    test('OV2: what follows a drop', () {
      for (final (end, restarts, build, image, ota, want) in <(bool, int, int, int, int, AfterDrop)>[
        (false, 0, 15, 0, 0, AfterDrop.startOver),
        (false, 2, 15, 0, 0, AfterDrop.startOver),
        (false, 3, 15, 0, 0, AfterDrop.giveUp),
        (true, 0, 15, 0, 0, AfterDrop.startOver),
        (true, 3, 15, 0, 0, AfterDrop.giveUp),
        (true, 0, 16, 0, 0, AfterDrop.startOver), // the same build again: still the old image
        (true, 3, 16, 1, 0, AfterDrop.confirm),
        (true, 3, 15, 0, 3, AfterDrop.waitForRestart),
        (false, 0, 15, 0, 3, AfterDrop.startOver),
      ]) {
        final info = BadgeInfo(build: build, slot: 0, imageState: image, otaState: ota, version: '');
        expect(afterDrop(endSent: end, restarts: restarts, info: info, build: 16), want,
            reason: '$end $restarts $build $image $ota');
      }
    });

    for (final (drop, sent) in <(String, int)>[('before', 2), ('after', 1), ('done', 1), ('verifying', 1), ('late', 1)]) {
      test('OV3: a drop at END, $drop', () async {
        final (link, updater, _) = await start();
        link.otaDropAtEnd = drop;
        final info = await updater.run((_) {});
        expect(info.build, 2);
        expect(info.imageState, 0);
        expect(begins(link), sent);
        expect(link.otaControlWrites.last, <int>[otaCommandConfirm]);
      });
    }

    test('waits while the badge still holds the transfer of the old link (G4)', () async {
      final (link, updater, _) = await start();
      link.otaStaleReads = 8;
      expect((await updater.run((_) {})).build, 2);
      expect(begins(link), 1);
      link.otaStaleReads = 100;
      final other = OtaUpdater(link: link, image: updater.image, manifest: updater.manifest, sleep: _noWait);
      await expectLater(other.run((_) {}), throwsA(isA<OtaFailure>().having((f) => f.code, 'code', otaErrorBusy)));
      expect(begins(link), 1);
    });

    test('a badge that stays away ends it after 5 tries', () async {
      final (link, updater, _) = await start();
      link.otaDropAt.add(1000);
      await expectLater(
          updater.run((p) {
            if (p.phase == 'Trying again') link.connectError = const BadgeLinkException('gone');
          }),
          throwsA(isA<OtaFailure>().having((f) => f.message, 'message', contains('did not come back'))));
      expect(link.connectCount, 6);
    });

    test('Cancel while it connects again', () async {
      final (link, updater, _) = await start();
      link.otaDropAt.add(1000);
      await expectLater(
          updater.run((p) {
            if (p.phase == 'Trying again') updater.cancel();
          }),
          throwsA(isA<OtaFailure>().having((f) => f.message, 'message', contains('cancelled'))));
      expect(link.connectCount, 1);
      expect(begins(link), 1);
    });

    test('an error of the badge is no lost link: it does not start over', () async {
      final (link, updater, _) = await start();
      link.otaDropAt.add(1000);
      await expectLater(
          updater.run((p) {
            if (p.phase == 'Trying again') link.otaPlaying = true;
          }),
          throwsA(isA<OtaFailure>().having((f) => f.code, 'code', otaErrorPlaying)));
      expect(begins(link), 2);
    });
  });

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
}
