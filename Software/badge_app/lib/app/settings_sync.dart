/// Optimistic settings with coalesced writes (SPEC-APP W1..W6, M2, M4, M6). Pure Dart: no Flutter, no BLE.
library;

import 'dart:async';
import 'dart:typed_data';

import '../protocol.dart';

/// Keeps the app's settings and the badge's in step.
///
/// Edits mark the bytes they change. A write sends the newest value known from the badge with only the marked bytes
/// replaced, so a change made on the badge itself is not undone by an unrelated edit in the app.
/// The link went away while [SettingsSync.exclusive] was waiting.
class SyncDetachedException implements Exception {
  const SyncDetachedException();
}

class SettingsSync {
  SettingsSync({
    required this.read,
    required this.send,
    required this.onChanged,
    required this.onError,
    this.onReported,
  });

  final Future<BadgeSettings> Function() read;
  final Future<void> Function(BadgeSettings) send;

  /// The value to show changed (an edit, or news from the badge).
  final void Function() onChanged;

  /// An operation failed; the edits it tried to send are gone.
  final void Function(Object error) onError;

  /// The badge reported this value.
  final void Function(BadgeSettings)? onReported;

  /// Least time between two write starts while dragging (W2).
  static const Duration writeGap = Duration(milliseconds: 100);

  /// From the last write to its read-back (W4).
  static const Duration readBackDelay = Duration(milliseconds: 400);

  /// Without SETTINGS traffic for this long, the next write reads first (M2).
  static const Duration freshFor = Duration(seconds: 2);

  Uint8List _base = BadgeSettings.defaults().encode();
  final Map<int, int> _dirty = <int, int>{};
  BadgeSettings _current = BadgeSettings.defaults();

  bool _attached = false;
  bool _paused = false;
  bool _stale = false;
  bool _final = false;
  bool _readBackDue = false;

  /// Identity of the running pump; null when none runs. A detached pump finds it replaced and stops.
  Object? _pump;
  Completer<void>? _pumpDone;

  Timer? _gapTimer;
  Timer? _freshTimer;
  Timer? _readBackTimer;

  /// What the app shows: the badge's value with the unsent edits on top. Do not modify; use [edit].
  BadgeSettings get current => _current;

  bool get attached => _attached;

  /// Shows [settings] without a badge, for example the last known ones at launch.
  void show(BadgeSettings settings) {
    _base = settings.encode();
    _dirty.clear();
    _recompute();
  }

  /// The link is ready and the badge reported [settings].
  void attach(BadgeSettings settings) {
    detach();
    _attached = true;
    _reported(settings);
  }

  /// The link is gone: forget unsent edits and ignore whatever still runs.
  void detach() {
    _attached = false;
    _paused = false;
    _stale = _final = _readBackDue = false;
    _pump = null;
    _finishPump();
    _cancelTimers();
    if (_dirty.isNotEmpty) {
      _dirty.clear();
      _recompute();
    }
  }

  void dispose() => detach();

  /// Changes settings at once and writes them soon. [done] marks a final write: a tap, or the end of a drag (W3).
  /// Ignored while no badge is attached.
  void edit(void Function(BadgeSettings s) change, {bool done = true}) {
    if (!_attached || _paused) return;
    final before = _current.encode();
    final next = _current.copy();
    change(next);
    final after = next.encode();
    for (var i = 1; i < settingsLength; i++) {
      if (after[i] == before[i]) continue;
      for (final k in _valueOf(i)) {
        _dirty[k] = after[k];
      }
    }
    _readBackTimer?.cancel();
    _readBackTimer = null;
    if (done) _final = true;
    _recompute();
    _run();
  }

  /// The badge may have changed its settings by itself (W6, M7).
  void markStale() {
    if (!_attached || _paused) return;
    _stale = true; // an edit made before the read-back below reads first
    if (_dirty.isEmpty && _pump == null) _scheduleReadBack();
  }

  /// Runs [action] with no SETTINGS operation before or during it still open (M4). Unsent edits are dropped.
  /// Afterwards the settings are read again.
  Future<void> exclusive(Future<void> Function() action) async {
    await quiesce();
    if (!_attached) throw const SyncDetachedException();
    try {
      await action();
    } finally {
      if (_attached) {
        _paused = false;
        _stale = true; // an edit made before the read-back must not bring old values back
        _scheduleReadBack();
      }
    }
  }

  /// Sends the unsent edits now, without the gap between writes (SRA2). Completes when none is left.
  Future<void> flush() async {
    if (_dirty.isNotEmpty) {
      _final = true;
      _run();
    }
    await _pumpDone?.future;
  }

  /// Drops unsent edits, waits for the running operation and stops until [attach] or the end of [exclusive].
  Future<void> quiesce() async {
    _paused = true;
    _cancelTimers();
    _dirty.clear();
    _final = _stale = _readBackDue = false;
    _recompute();
    await _pumpDone?.future;
  }

  void _cancelTimers() {
    for (final t in <Timer?>[_gapTimer, _freshTimer, _readBackTimer]) {
      t?.cancel();
    }
    _gapTimer = _freshTimer = _readBackTimer = null;
  }

  void _scheduleReadBack() {
    _readBackTimer?.cancel();
    _readBackTimer = Timer(readBackDelay, () {
      _readBackTimer = null;
      _stale = true;
      _run();
    });
  }

  void _touch() {
    _freshTimer?.cancel();
    _freshTimer = Timer(freshFor, () => _freshTimer = null);
  }

  static BadgeSettings _decode(Uint8List bytes) => BadgeSettings.decode(bytes).settings!;

  Uint8List _merged() {
    final out = Uint8List.fromList(_base);
    _dirty.forEach((i, v) => out[i] = v);
    return out;
  }

  void _recompute() {
    _current = _decode(_merged());
    onChanged();
  }

  void _reported(BadgeSettings settings) {
    _base = settings.encode();
    _touch();
    _recompute();
    onReported?.call(settings);
  }

  void _finishPump() {
    _pumpDone?.complete();
    _pumpDone = null;
  }

  /// Sends and reads one thing at a time until there is nothing left to do now.
  Future<void> _run() async {
    if (_pump != null || !_attached || _paused) return;
    final me = _pump = Object();
    _pumpDone = Completer<void>();
    var recovering = false;
    while (true) {
      if (_paused) break;
      final wanted = Map<int, int>.of(_dirty);
      if (wanted.isEmpty && (!_stale || _readBackTimer != null)) {
        if (_final || _readBackDue) {
          _final = _readBackDue = false;
          _scheduleReadBack();
        }
        break;
      }
      if (wanted.isNotEmpty && !_final && _gapTimer != null) break; // the gap timer runs us again
      try {
        if (_stale || _freshTimer == null) {
          _stale = false;
          final reported = await read();
          if (_pump != me) return;
          if (_paused) break;
          _reported(reported);
          recovering = false;
          if (_dirty.isEmpty) continue;
        }
        final bytes = _merged();
        if (_final) _readBackDue = true;
        _final = false;
        wanted
          ..clear()
          ..addAll(_dirty);
        _gapTimer?.cancel();
        _gapTimer = Timer(writeGap, () {
          _gapTimer = null;
          _run();
        });
        recovering = false; // a new write gets its own recovery read
        await send(_decode(bytes));
        if (_pump != me) return;
        _base = bytes;
        _touch();
        _forget(wanted);
      } catch (error) {
        if (_pump != me) return;
        final hadEdits = wanted.isNotEmpty;
        _forget(wanted);
        if (_dirty.isEmpty) _final = _readBackDue = false;
        _recompute();
        if (!_paused && (hadEdits || !recovering)) onError(error);
        // One recovery read, then wait for the next edit (M6).
        _stale = hadEdits && !recovering;
        recovering = true;
      }
    }
    _pump = null;
    _finishPump();
  }

  /// The bytes that make one value with byte [i]. A palette and a pad's tap and hold are never mixed with bytes from
  /// another phone (SPEC-V3 A35, SPEC-PADS PA33).
  static Iterable<int> _valueOf(int i) {
    final (from, to) = switch (i) {
      >= paletteOffset && < paletteEnd => (paletteOffset, paletteEnd),
      >= padMapOffset => (i & ~1, (i & ~1) + 2),
      _ => (i, i + 1),
    };
    return Iterable<int>.generate(to - from, (k) => from + k);
  }

  /// Removes sent edits, except values of which any byte was changed again since (PMA2).
  void _forget(Map<int, int> sent) => <int>[
        for (final i in sent.keys)
          if (_valueOf(i).every((k) => _dirty[k] == sent[k])) i,
      ].forEach(_dirty.remove);
}
