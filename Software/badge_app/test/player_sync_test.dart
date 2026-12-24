// SPEC-APP P2, P3, PA1, PA16: the player command queue across links.
import 'dart:async';

import 'package:fake_async/fake_async.dart';
import 'package:flutter_test/flutter_test.dart';

import 'package:fony_bitman/app/player.dart';
import 'package:fony_bitman/badge_link.dart';

/// Writes take [latency]; null never finishes.
class _SlowLink extends FakeBadgeLink {
  _SlowLink(this.time);

  final FakeAsync time;
  Duration? latency = Duration.zero;
  final List<(int, List<int>)> writes = <(int, List<int>)>[];

  @override
  Future<void> writeCommand(List<int> bytes) {
    writes.add((time.elapsed.inMilliseconds, bytes));
    return latency == null ? Completer<void>().future : Future<void>.delayed(latency!);
  }
}

void _run(void Function(FakeAsync time, _SlowLink link, PlayerSync player) body) => fakeAsync((time) {
      final link = _SlowLink(time);
      final player = PlayerSync(link: link, onChanged: () {}, onError: (_) {}, onPadChange: () {});
      player.attach();
      time.flushMicrotasks();
      body(time, link, player);
    });

void main() {
  test('PA16 ending within 100 ms of a volume write leaves no timer', () => _run((time, link, player) {
        player.setVolume(40, done: false);
        time.elapse(const Duration(milliseconds: 10));
        player.dispose();
        expect(time.pendingTimers, isEmpty);
      }));

  test('PA16 the first volume write on the next link goes out at once', () => _run((time, link, player) {
        player.setVolume(40, done: false);
        time.elapse(const Duration(milliseconds: 10));
        player.attach();
        time.flushMicrotasks();
        player.setVolume(50, done: true);
        expect(link.writes.last.$1, 10);
        expect(link.writes.last.$2, <int>[0x24, 50]);
        player.dispose();
      }));

  test('PA16 a write that hangs on the old link does not hold up the next one', () => _run((time, link, player) {
        link.latency = null;
        player.playPause();
        time.elapse(const Duration(milliseconds: 10));
        link.latency = Duration.zero;
        player.attach();
        time.flushMicrotasks();
        player.next();
        expect(link.writes.last.$1, 10);
        expect(link.writes.last.$2, <int>[0x21]);
        time.elapse(const Duration(seconds: 10)); // the old write times out
        player.previous();
        time.elapse(const Duration(milliseconds: 10));
        expect(link.writes.map((w) => w.$2.single), <int>[0x20, 0x21, 0x22]);
        player.dispose();
      }));
}
