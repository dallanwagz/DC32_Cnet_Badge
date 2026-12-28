/// Volume, transport, track, sleep timer and the badge's own LED frames (SPEC-APP P1..P9, PA1..PA9).
library;

import 'dart:async';
import 'dart:math' as math;

import '../badge_link.dart';
import '../protocol.dart';
import '../ui/led_frame.dart';

class PlayerSync {
  PlayerSync({required this.link, required this.onChanged, required this.onError,
      required this.onPadChange});

  static const Duration volumeGap = Duration(milliseconds: 100);
  static const Duration volumeHold = Duration(milliseconds: 1500);
  static const Duration callLimit = Duration(seconds: 8);
  static const Duration framesFreshFor = Duration(milliseconds: 2500);
  static const List<int> sleepChoices = <int>[15, 30, 45, 60, 90, 120];

  final BadgeLink link;
  final void Function() onChanged;
  final void Function(Object error) onError;

  /// The settings may have been changed with the pads (SPEC-PADS PA38).
  final void Function() onPadChange;

  /// Goes up on every attach and detach; results of older work are ignored.
  int _generation = 0;
  bool _attached = false;
  PlayerState _state = PlayerState.unsupported;
  NowPlaying _track = NowPlaying.empty;
  StreamSubscription<PlayerState>? _stateSub;
  StreamSubscription<NowPlaying>? _trackSub;

  bool get hasTransport => _state.hasTransport;
  bool get hasVolume => _state.hasVolume;
  bool get hasNowPlaying => _state.hasNowPlaying;
  bool get hasSleepTimer => _state.hasSleepTimer;
  bool get hasPalette => _state.hasPalette;
  bool get hasBeatFlash => _state.hasBeatFlash;
  bool get hasIdleDim => _state.hasIdleDim;
  bool get hasAudioLink => _state.hasAudioLink;
  bool get hasAudioPage => _state.hasAudioPage;
  bool get hasPadMap => _state.hasPadMap;
  NowPlaying get track => _track;
  SleepState get sleepState => _state.sleepState;
  bool get asleep => _state.sleepState == SleepState.asleep;
  int get sleepMinutesSet => _state.sleepMinutesSet;

  /// The idle lights are dimmed to off (SPEC-V3 VA12).
  bool get lightsOff => _state.lightsOff;

  /// A pad has switched the lights off (SPEC-PADS PM9).
  bool get switchedOff => _state.switchedOff;

  /// The count last seen on this link; null before the first one, which also leads to a read (PMA3).
  int? _padChanges;

  // --- Link ----------------------------------------------------------------------------------------------------

  /// The badge is connected and paired (P1).
  Future<void> attach() async {
    detach();
    final generation = _generation;
    _attached = true;
    _padChanges = null;
    await _readState(generation, orElse: PlayerState.unsupported);
    if (generation != _generation) return;
    if (_state.capabilities != 0) {
      _stateSub = link.playerStateUpdates().listen(_onState, onError: (Object _) {});
    }
    if (_state.hasNowPlaying) {
      _trackSub = link.nowPlayingUpdates().listen((t) {
        _track = t.withoutPlaceholder;
        onChanged();
      }, onError: (Object _) {});
    } else {
      _track = NowPlaying.empty;
    }
    _updateFrames();
    onChanged();
  }

  Future<void> _readState(int generation, {PlayerState? orElse}) async {
    PlayerState? state;
    try {
      state = await link.readPlayerState().timeout(callLimit);
    } catch (_) {
      state = orElse;
    }
    if (generation == _generation && state != null) _onState(state);
  }

  /// The app is in the foreground again (P9).
  void resumed() {
    if (_attached && _state.capabilities != 0) unawaited(_readState(_generation));
  }

  /// The link is gone. What was known stays on screen, dimmed (PA3).
  void detach() {
    _generation++;
    _attached = false;
    _stateSub?.cancel();
    _trackSub?.cancel();
    _stateSub = null;
    _trackSub = null;
    _queue.clear();
    _pump = null; // a command still being written belongs to the old link; the next one does not wait for it
    _gap?.cancel();
    _gap = null;
    _endVolumeHold();
    _dragging = false;
    _countdown?.cancel();
    _updateFrames();
  }

  /// Nothing is known about the next badge.
  void forget() {
    _state = PlayerState.unsupported;
    _track = NowPlaying.empty;
  }

  void dispose() => detach();

  // --- Commands (PA1) ------------------------------------------------------------------------------------------

  final List<List<int>> _queue = <List<int>>[];
  Completer<void>? _pump;

  /// Drops waiting commands and waits for the one being written.
  Future<void> quiesce() async {
    _queue.clear();
    _endVolumeHold();
    await _pump?.future;
  }

  /// Sends the waiting commands now, without the gap between volumes (SRA2). Completes when none is left.
  Future<void> flush() async {
    while (_pump != null || (_attached && _queue.isNotEmpty)) {
      _gap?.cancel();
      _gap = null;
      if (_pump == null) unawaited(_run());
      await _pump?.future;
    }
  }

  void _send(List<int> command) {
    if (!_attached) return;
    if (command[0] == commandSetVolume && _queue.isNotEmpty && _queue.last[0] == commandSetVolume) {
      _queue.removeLast();
    }
    _queue.add(command);
    if (_pump == null) unawaited(_run());
  }

  Future<void> _run() async {
    final pump = _pump = Completer<void>();
    while (_pump == pump && _queue.isNotEmpty) {
      if (_queue.first[0] == commandSetVolume && _gap != null) break; // the gap timer continues
      final command = _queue.removeAt(0);
      final generation = _generation;
      if (command[0] == commandSetVolume) _startGap();
      try {
        await link.writeCommand(command).timeout(callLimit);
      } catch (error) {
        if (generation == _generation) {
          _queue.clear();
          if (!_dragging) _endVolumeHold();
          onError(error);
          onChanged();
        }
      }
      if (command[0] == commandSetVolume && generation == _generation) _volumeWritten();
    }
    if (_pump == pump) _pump = null;
    pump.complete();
  }

  Timer? _gap;

  void _startGap() => _gap = Timer(volumeGap, () {
        _gap = null;
        if (_queue.isNotEmpty && _pump == null) unawaited(_run());
      });

  void playPause() => _send(const <int>[commandPlayPause]);
  void next() => _send(const <int>[commandNextTrack]);
  void previous() => _send(const <int>[commandPreviousTrack]);
  void toggleMute() => _send(const <int>[commandMuteToggle]);

  /// The badge calls this phone to connect the sound (SPEC-PAIR K29).
  void callPhone() => _send(const <int>[commandAudioPage]);

  /// Minutes, or 0 to switch the timer off or wake the badge.
  void setSleep(int minutes) => _send(minutes == 0 ? const <int>[commandSleepCancel] : sleepStartCommand(minutes));

  // --- Volume (P3, PA4) ----------------------------------------------------------------------------------------

  int? _volume;
  bool _dragging = false;
  Timer? _hold;

  /// The volume to show: the person's while it is on its way, otherwise the badge's.
  int volume(int reported) => _volume ?? reported.clamp(0, maxVolume);

  void setVolume(int value, {required bool done}) {
    if (!_attached) return;
    _dragging = !done;
    _hold?.cancel();
    _hold = null;
    _volume = value;
    _send(setVolumeCommand(value));
    onChanged();
  }

  bool get _volumeWaiting => _queue.any((c) => c[0] == commandSetVolume);

  void _volumeWritten() {
    if (_dragging || _volume == null || _volumeWaiting) return;
    _hold?.cancel();
    _hold = Timer(volumeHold, () {
      _endVolumeHold();
      onChanged();
    });
  }

  /// STATUS arrived.
  void reported(BadgeStatus status) {
    if (_hold != null && status.volume == _volume) _endVolumeHold();
  }

  void _endVolumeHold() {
    _hold?.cancel();
    _hold = null;
    _volume = null;
  }

  // --- Sleep timer (P8) ----------------------------------------------------------------------------------------

  static const int _tick = 5;
  Timer? _countdown;
  int _sleepSeconds = 0;

  /// Rounded up; 0 when the timer is not running.
  int get sleepMinutesLeft => sleepState == SleepState.running ? math.max(1, (_sleepSeconds / 60).ceil()) : 0;

  void _onState(PlayerState state) {
    _state = state;
    if (state.hasPadMap && state.padChanges != _padChanges) {
      _padChanges = state.padChanges;
      onPadChange();
    }
    _sleepSeconds = state.sleepSecondsLeft;
    _countdown?.cancel();
    _countdown = null;
    if (state.sleepState == SleepState.running) {
      _countdown = Timer.periodic(const Duration(seconds: _tick), (_) {
        final before = sleepMinutesLeft;
        _sleepSeconds = math.max(0, _sleepSeconds - _tick);
        if (sleepMinutesLeft != before) onChanged();
      });
    }
    onChanged();
  }

  // --- LED frames (P6, PA8) ------------------------------------------------------------------------------------

  /// The badge's own picture; use it while [framesLive].
  final BadgeFrameSource frames = BadgeFrameSource();
  int _watchers = 0;
  StreamSubscription<LedFrame>? _frameSub;
  Timer? _stale;
  bool _framesLive = false;

  bool get framesLive => _framesLive;

  /// A live meter came on screen (N21). Every call needs a matching [unwatchFrames].
  void watchFrames() {
    _watchers++;
    _updateFrames();
  }

  void unwatchFrames() {
    _watchers--;
    _updateFrames();
  }

  void _updateFrames() {
    final wanted = _attached && _watchers > 0 && _state.hasLedFrames;
    if (wanted && _frameSub == null) {
      _frameSub = link.ledFrames().listen(_onFrame, onError: (Object _) => _framesStopped());
    } else if (!wanted) {
      _frameSub?.cancel();
      _frameSub = null;
      _stale?.cancel();
      _framesLive = false;
    }
  }

  void _onFrame(LedFrame frame) {
    if (frame.pixels.length != ledCount) return;
    frames.push(MeterFrame(frame.pixels.reversed.toList()));
    _stale?.cancel();
    _stale = Timer(framesFreshFor, _framesStopped);
    if (!_framesLive) {
      _framesLive = true;
      onChanged();
    }
  }

  void _framesStopped() {
    _stale?.cancel();
    if (!_framesLive) return;
    _framesLive = false;
    onChanged();
  }
}

/// Blends from picture to picture, so ten frames a second look smooth (P6).
class BadgeFrameSource implements LedFrameSource {
  static const int blendMs = 100;

  MeterFrame _from = MeterFrame.off;
  MeterFrame _to = MeterFrame.off;
  MeterFrame _shown = MeterFrame.off;
  int? _start;

  void push(MeterFrame frame) {
    _from = _shown;
    _to = frame;
    _start = null;
  }

  @override
  MeterFrame frameAt(int ms) {
    final t = (ms - (_start ??= ms)).clamp(0, blendMs);
    if (t == blendMs) return _shown = _to;
    int mix(int a, int b) => a + (b - a) * t ~/ blendMs;
    return _shown = MeterFrame(<int>[
      for (var i = 0; i < ledCount; i++)
        mix(MeterFrame.r(_from.pixels[i]), MeterFrame.r(_to.pixels[i])) << 16 |
            mix(MeterFrame.g(_from.pixels[i]), MeterFrame.g(_to.pixels[i])) << 8 |
            mix(MeterFrame.b(_from.pixels[i]), MeterFrame.b(_to.pixels[i])),
    ]);
  }
}
