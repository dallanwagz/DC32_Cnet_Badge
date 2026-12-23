/// Bringing the sound along after pairing (SPEC-PAIR K16..K22, K29, K30).
library;

import 'dart:async';

import '../badge_link.dart';
import '../protocol.dart';
import 'phone_access.dart';
import 'player.dart';

/// What the sound step and the prompt on Live show while there is no audio.
enum SoundPhase {
  /// The steps through the phone's Bluetooth settings (AC1, AC4).
  instructions,

  /// One tap can try it.
  offer,
  trying,
}

/// Who makes the connection in the running try (K29).
enum SoundWay {
  phone,
  badge,

  /// Neither: the badge would not call, because a sound connection is being made already.
  wait,
}

class SoundConnect {
  SoundConnect({
    required this.link,
    required this.player,
    required this.port,
    required this.onChanged,
    required this.say,
  });

  /// The longest wait for the phone to connect by itself or through the system (K16).
  static const Duration tryLimit = Duration(seconds: 12);

  /// Android connects to a new badge by itself or not at all (K19).
  static const Duration androidWait = Duration(seconds: 6);

  /// The badge gives a call 15 s (K10).
  static const Duration callLimit = Duration(seconds: 17);

  /// The badge runs a command from its main loop; its answer is there after this long.
  static const Duration answerAfter = Duration(milliseconds: 600);

  /// The phone's own questions wait for the person.
  static const Duration questionLimit = Duration(seconds: 90);

  final BadgeLink link;
  final PlayerSync player;
  final PhonePort port;
  final void Function() onChanged;
  final void Function(String text) say;

  SoundPhase _phase = SoundPhase.instructions;
  SoundPhase get phase => _phase;

  AudioLinkState? _state;

  /// The phone's own way can do something (K18, K19).
  bool _canAsk = false;

  /// The badge can call this phone (K10).
  bool get _canCall => _state?.key == AudioKey.stored && player.hasAudioPage;
  bool get _canTry => _state != null && (_canAsk || _canCall);
  bool _tried = false;

  /// Just paired, but the badge had no key yet when it was asked: the try by itself comes when it has one (K16).
  bool _tryWithKey = false;

  /// "Try again" has something to try.
  bool get canRetry => _phase == SoundPhase.instructions && _canTry;

  SoundWay _way = SoundWay.phone;
  SoundWay get way => _way;

  /// The badge is calling this phone by itself, as it does after a start (K25).
  bool get badgeCalling => _state?.reconnecting ?? false;

  /// A sound connection is being made, whoever began it.
  bool get connecting => _state?.audio == AudioConnection.connecting;

  /// How long the running wait can take; null while the phone asks the person something.
  Duration? get limit => _limit;
  Duration? _limit;

  /// Goes up with every try, and with everything that ends one: a late answer finds another number (K22).
  int _run = 0;
  int get run => _run;

  /// The same for the badge the link leads to.
  int _generation = 0;
  Timer? _timer;
  StreamSubscription<AudioLinkState>? _sub;

  /// The phone may hold something open for us (K18).
  bool _asked = false;
  String? _id;

  /// Just paired: not known yet whether this badge can do it. Shown as a try, so that nothing flashes by.
  void expect() {
    _tried = false;
    _start(null);
  }

  /// PLAYER was read. [pairedNow]: the person just paired this badge in the app, and it has no audio (K16, K17).
  Future<void> attach(String id, {required bool pairedNow}) async {
    _generation++;
    final generation = _generation;
    unawaited(_sub?.cancel());
    _sub = null;
    _id = id;
    _state = null;
    _canAsk = false;
    try {
      if (player.hasAudioLink) _state = await link.readAudioLink().timeout(PlayerSync.callLimit);
      if (generation != _generation) return;
      if (_state case final state?) {
        final can = port.isAndroid ? await port.canConnectSound(id) : state.key == AudioKey.stored;
        if (generation != _generation) return;
        _canAsk = can;
        _sub = link.audioLinkUpdates().listen(_onState, onError: (Object _) {});
      }
    } catch (_) {
      if (generation != _generation) return;
    }
    if (pairedNow && _state?.key == AudioKey.stored) {
      unawaited(_ask(byTap: false));
    } else {
      _stop(_canTry && (!_tried || badgeCalling) ? SoundPhase.offer : SoundPhase.instructions);
      _tryWithKey = pairedNow && _state != null;
    }
  }

  void _onState(AudioLinkState now) {
    _state = now;
    if (!port.isAndroid) _canAsk = now.key == AudioKey.stored;
    if (_phase == SoundPhase.trying && _way != SoundWay.phone && now.page == AudioPage.failed) return _callFailed(now);
    if (_tryWithKey && now.key == AudioKey.stored) {
      _tryWithKey = false;
      if (_phase != SoundPhase.trying && now.audio == AudioConnection.none) {
        _canAsk = true;
        unawaited(_ask(byTap: false));
        return;
      }
    }
    onChanged();
  }

  /// "Connect sound" and "Try again": every way there is, one after the other (K29).
  void tryNow() {
    if (_phase == SoundPhase.trying || !_canTry) return;
    unawaited(_canCall ? _callPhone() : _ask(byTap: true));
  }

  /// The phone's own way: iOS or Android makes the connection (K18, K19).
  Future<void> _ask({required bool byTap}) async {
    final id = _id!;
    final waiting = port.isAndroid && !byTap;
    // Android asks the person first, so its wait starts later
    final run = _start(waiting ? androidWait : (port.isAndroid ? null : tryLimit));
    if (!waiting) {
      var started = false;
      _asked = true;
      try {
        started = await port.connectSound(id, hasKey: _state?.key == AudioKey.stored).timeout(questionLimit);
      } catch (_) {
        // the same as "no"
      }
      if (run != _run) return;
      if (!started) return _failed();
      if (port.isAndroid) _wait(tryLimit);
    }
  }

  int _start(Duration? limit, [SoundWay way = SoundWay.phone]) {
    _tryWithKey = false;
    _end();
    _way = way;
    _phase = SoundPhase.trying;
    _wait(limit);
    return _run;
  }

  void _wait(Duration? limit) {
    _timer?.cancel();
    _limit = limit;
    if (limit != null) _timer = Timer(limit, _way == SoundWay.badge ? _askOrFail : _failed);
    onChanged();
  }

  void _failed() {
    _tried = true;
    // Android: the phone did not come by itself, and a tap can do more than wait (K19)
    final more = port.isAndroid && _canTry && _limit == androidWait;
    _stop(more ? SoundPhase.offer : SoundPhase.instructions);
  }

  /// The badge calls this phone (K29). Only for a tap.
  Future<void> _callPhone() async {
    final run = _start(callLimit, SoundWay.badge);
    player.callPhone();
    // A refusal can leave the value as it was, and then nothing is notified: look.
    await Future<void>.delayed(answerAfter);
    if (run != _run) return;
    try {
      final now = await link.readAudioLink().timeout(PlayerSync.callLimit);
      if (run != _run || now == null) return;
      _onState(now);
    } catch (_) {
      // the time limit ends it
    }
  }

  void _callFailed(AudioLinkState now) {
    switch (now.result) {
      case AudioPageResult.updating:
        say('The badge is updating. Try again afterwards.');
        _failed();
      case AudioPageResult.audioBusy when now.audio != AudioConnection.none:
        _way = SoundWay.wait;
        onChanged(); // somebody is connecting: that, or the time limit, ends the wait
      default:
        _askOrFail();
    }
  }

  /// The badge's call came to nothing: the phone's own way is next, for the same tap.
  void _askOrFail() {
    if (_canAsk) {
      unawaited(_ask(byTap: true));
    } else {
      _failed();
    }
  }

  /// Audio is there, or the person skipped the step.
  void finished() {
    final next = _canTry ? SoundPhase.offer : SoundPhase.instructions; // for when the audio goes again
    _tried = _tryWithKey = false;
    if (_phase != next) _stop(next);
  }

  void _stop(SoundPhase next) {
    _tryWithKey = false;
    _end();
    _phase = next;
    onChanged();
  }

  /// Ends the try and gives the phone's own connection back (K18).
  void _end() {
    if (_asked) unawaited(port.endSound().catchError((Object _) {}));
    _asked = false;
    _run++;
    _timer?.cancel();
    _timer = null;
    _limit = null;
  }

  /// The link is gone (K22).
  void detach() {
    _generation++;
    _tryWithKey = false;
    unawaited(_sub?.cancel());
    _sub = null;
    if (_phase == SoundPhase.trying) {
      _tried = true;
      _end();
      _phase = SoundPhase.instructions;
    }
    _state = null;
    _canAsk = false;
  }

  /// Nothing is known about the next badge.
  void forget() {
    detach();
    _phase = SoundPhase.instructions;
    _tried = false;
  }
}
