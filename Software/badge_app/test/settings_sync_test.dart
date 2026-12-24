
import 'package:fake_async/fake_async.dart';
import 'package:flutter_test/flutter_test.dart';

import 'package:fony_bitman/app/settings_sync.dart';
import 'package:fony_bitman/protocol.dart';

/// A badge whose SETTINGS take [latency] to write or read.
class _Radio {
  _Radio(this.time);

  final FakeAsync time;
  BadgeSettings badge = BadgeSettings.defaults();
  Duration latency = const Duration(milliseconds: 20);
  final List<(int, BadgeSettings)> writes = <(int, BadgeSettings)>[];
  int reads = 0;
  int inFlight = 0;
  int maxInFlight = 0;
  Object? writeError;
  Object? readError;
  final List<Object> errors = <Object>[];

  Future<T> _call<T>(T Function() body) async {
    inFlight++;
    if (inFlight > maxInFlight) maxInFlight = inFlight;
    await Future<void>.delayed(latency);
    inFlight--;
    return body();
  }

  late final SettingsSync sync = SettingsSync(
    read: () {
      reads++;
      return _call(() => readError == null ? badge.copy() : throw readError!);
    },
    send: (s) {
      writes.add((time.elapsed.inMilliseconds, s.copy()));
      return _call(() {
        if (writeError case final e?) throw e;
        badge = s.copy();
      });
    },
    onChanged: () {},
    onError: errors.add,
  );
}

void _run(void Function(FakeAsync time, _Radio r) body) => fakeAsync((time) {
      final r = _Radio(time);
      r.sync.attach(r.badge);
      body(time, r);
      r.sync.dispose();
      time.elapse(const Duration(milliseconds: 100)); // the fake radio's own delay
      expect(time.pendingTimers, isEmpty, reason: 'dispose leaves no timers');
    });

void main() {
  void ms(FakeAsync t, int n) => t.elapse(Duration(milliseconds: n));

  test('W1 an edit shows at once, before any radio work', () => _run((t, r) {
        r.sync.edit((s) => s.brightness = 100, done: false);
        expect(r.sync.current.brightness, 100);
        expect(r.badge.brightness, 255);
      }));

  test('W2 dragging writes at most every 100 ms, one at a time, latest wins; W3 the release is always written', () {
    _run((t, r) {
      for (var i = 0; i < 60; i++) {
        r.sync.edit((s) => s.brightness = 200 - i, done: false);
        ms(t, 16);
      }
      final starts = <int>[for (final w in r.writes) w.$1];
      expect(starts.length, inInclusiveRange(8, 11));
      for (var i = 1; i < starts.length; i++) {
        expect(starts[i] - starts[i - 1], greaterThanOrEqualTo(100));
      }
      r.sync.edit((s) => s.brightness = 42);
      ms(t, 30);
      expect(r.writes.last.$2.brightness, 42);
      expect(r.maxInFlight, 1);
    });
  });

  test('W3 a final write waits only for the write in progress', () => _run((t, r) {
        r.latency = const Duration(milliseconds: 60);
        r.sync.edit((s) => s.brightness = 100, done: false);
        ms(t, 10);
        r.sync.edit((s) => s.brightness = 50);
        ms(t, 55);
        expect(r.writes.map((w) => w.$2.brightness), <int>[100, 50]);
        expect(r.writes[1].$1, 60);
      }));

  test('W4 one read-back, 400 ms after the last final write', () => _run((t, r) {
        r.sync.edit((s) => s.mode = 1);
        ms(t, 200);
        r.sync.edit((s) => s.mode = 2);
        ms(t, 419);
        expect(r.reads, 0);
        ms(t, 2);
        expect(r.reads, 1);
        ms(t, 5000);
        expect(r.reads, 1);
      }));

  test('W4 a release that changes nothing new is still read back', () => _run((t, r) {
        r.sync.edit((s) => s.brightness = 90, done: false);
        ms(t, 50);
        r.sync.edit((s) => s.brightness = 90);
        ms(t, 500);
        expect(r.writes, hasLength(1));
        expect(r.reads, 1);
      }));

  test('M6 a read that finishes after a newer edit does not undo it', () => _run((t, r) {
        r.sync.markStale();
        ms(t, 410); // the read is on its way
        expect(r.reads, 1);
        r.sync.edit((s) => s.brightness = 77, done: false);
        ms(t, 15);
        expect(r.sync.current.brightness, 77);
        ms(t, 200);
        expect(r.badge.brightness, 77);
      }));

  test('M2 a change made on the badge survives an edit of another field', () => _run((t, r) {
        r.sync.edit((s) => s.brightness = 100, done: false);
        ms(t, 30);
        r.badge.mode = 3; // the pads
        r.sync.markStale();
        r.sync.edit((s) => s.brightness = 90, done: false);
        ms(t, 200);
        expect(r.badge.mode, 3);
        expect(r.badge.brightness, 90);
        expect(r.sync.current.mode, 3);
      }));

  test('A35 a palette is one value: two phones never mix their colors', () => _run((t, r) {
        r.badge.activePalette = <int>[1, 2, 3, 4]; // another phone
        r.sync.markStale();
        r.sync.edit((s) => s.activePalette = <int>[0xFF0000]);
        ms(t, 1000);
        expect(r.badge.palette, <int>[0xFF0000, ...defaultPalette.skip(1)]);
        expect(r.badge.paletteStops, 1);
      }));

  test('A35 another edit leaves a palette from elsewhere alone', () => _run((t, r) {
        r.badge.activePalette = <int>[1, 2, 3, 4];
        r.sync.markStale();
        r.sync.edit((s) => s.brightness = 90);
        ms(t, 1000);
        expect(r.badge.activePalette, <int>[1, 2, 3, 4]);
        expect(r.badge.brightness, 90);
      }));

  test('PA33, PMA2 the tap and hold of a pad are one value, also when one is chosen again during the write', () => _run((t, r) {
        r.latency = const Duration(milliseconds: 50);
        r.sync.edit((s) => s.setPad(1, tap: PadAction.playPause, hold: PadAction.mute));
        ms(t, 20);
        r.sync.edit((s) => s.setPad(1, tap: PadAction.nextTrack));
        r.sync.edit((s) => s.brightness = 100);
        r.sync.markStale(); // so the badge is read before the second write
        ms(t, 40); // the first write is done
        r.badge = r.badge.copy()
          ..setPad(1, hold: PadAction.none) // another phone
          ..setPad(2, hold: PadAction.lights);
        ms(t, 2000);
        expect(r.badge.padMap.sublist(0, 6), <int>[0x01, 0xFF, 0x02, 0x06, 0x02, 0x0F]);
        expect(r.badge.brightness, 100);
      }));

  test('M2 after 2 s of silence the next write reads first', () => _run((t, r) {
        ms(t, 2100);
        r.badge.volStep = 5; // another phone
        r.sync.edit((s) => s.mode = 1);
        ms(t, 100);
        expect(r.badge.volStep, 5);
        expect(r.badge.mode, 1);
      }));

  test('W5, M6 a failed write reverts to what the badge has and says so once', () => _run((t, r) {
        r.writeError = StateError('radio');
        r.sync.edit((s) => s.brightness = 10);
        ms(t, 200);
        expect(r.errors, hasLength(1));
        expect(r.sync.current.brightness, 255);
        expect(r.reads, 1);
      }));

  test('M6 when the recovery read fails too, it stops until the next edit', () => _run((t, r) {
        r.writeError = r.readError = StateError('radio');
        r.sync.edit((s) => s.brightness = 10);
        ms(t, 10000);
        expect(r.reads, 1);
        expect(r.errors, hasLength(1));
        r.writeError = r.readError = null;
        r.sync.edit((s) => s.brightness = 20);
        ms(t, 100);
        expect(r.badge.brightness, 20);
      }));

  test('M4 an exclusive command waits for the running write, drops queued edits and reads afterwards', () {
    _run((t, r) {
      r.sync.edit((s) => s.brightness = 100, done: false);
      ms(t, 5);
      r.sync.edit((s) => s.brightness = 50, done: false);
      var resetAt = -1;
      r.sync.exclusive(() async {
        expect(r.inFlight, 0);
        resetAt = t.elapsed.inMilliseconds;
        r.badge = BadgeSettings.defaults();
      });
      ms(t, 1000);
      expect(resetAt, 20);
      expect(r.writes, hasLength(1));
      expect(r.sync.current.brightness, 255);
      expect(r.reads, 1);
    });
  });

  test('PA10 an edit right after a reset does not bring the old values back', () => _run((t, r) {
        r.sync.edit((s) => s.mode = 3);
        ms(t, 50);
        r.sync.exclusive(() async => r.badge = BadgeSettings.defaults());
        ms(t, 50);
        r.sync.edit((s) => s.brightness = 90);
        ms(t, 1000);
        expect(r.badge.mode, 0);
        expect(r.badge.brightness, 90);
      }));

  test('PA10 no exclusive command after the link was lost', () => _run((t, r) {
        r.sync.edit((s) => s.mode = 3);
        var ran = false;
        Object? error;
        r.sync.exclusive(() async => ran = true).catchError((Object e) {
          error = e;
        });
        r.sync.detach();
        ms(t, 100);
        expect(ran, isFalse);
        expect(error, isA<SyncDetachedException>());
      }));

  test('M5 after a detach nothing is written and old results are ignored', () => _run((t, r) {
        r.sync.edit((s) => s.brightness = 100);
        ms(t, 5);
        r.sync.detach();
        r.sync.edit((s) => s.brightness = 60);
        expect(r.sync.current.brightness, 255);
        r.sync.attach(BadgeSettings(brightness: 200));
        ms(t, 1000);
        expect(r.writes, hasLength(1));
        expect(r.sync.current.brightness, 200);
      }));
}
