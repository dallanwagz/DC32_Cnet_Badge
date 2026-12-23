/// Bringing the sound along after pairing (SPEC-PAIR K16..K22).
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
  bool _canTry = false;
  bool _tried = false;

  /// Just paired, but the badge had no key yet when it was asked: the try by itself comes when it has one (K16).
  bool _tryWithKey = false;

  /// "Try again" has something to try.
  bool get canRetry => _phase == SoundPhase.instructions && _canTry;

  /// "Let the badge call this phone" (K20).
  bool get canCall =>
      _phase == SoundPhase.instructions && _tried && player.hasAudioPage && _state?.key == AudioKey.stored;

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
  bool _calling = false;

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
    _canTry = false;
    try {
      if (player.hasAudioLink) _state = await link.readAudioLink().timeout(PlayerSync.callLimit);
      if (generation != _generation) return;
      if (_state case final state?) {
        final can = port.isAndroid ? await port.canConnectSound(id) : state.key == AudioKey.stored;
        if (generation != _generation) return;
        _canTry = can;
        _sub = link.audioLinkUpdates().listen(_onState, onError: (Object _) {});
      }
    } catch (_) {
      if (generation != _generation) return;
    }
    if (pairedNow && _state?.key == AudioKey.stored) {
      unawaited(_try(byTap: false));
    } else {
      _stop(_canTry && !_tried ? SoundPhase.offer : SoundPhase.instructions);
      _tryWithKey = pairedNow && _state != null;
    }
  }

  void _onState(AudioLinkState now) {
    _state = now;
    if (!port.isAndroid) _canTry = now.key == AudioKey.stored;
    if (_calling && now.page == AudioPage.failed) return _callFailed(now);
    if (_tryWithKey && now.key == AudioKey.stored) {
      _tryWithKey = false;
      if (_phase != SoundPhase.trying && now.audio == AudioConnection.none) {
        _canTry = true;
        unawaited(_try(byTap: false));
        return;
      }
    }
    onChanged();
  }

  /// "Connect sound" and "Try again".
  void tryNow() {
    if (_phase != SoundPhase.trying && _canTry) unawaited(_try(byTap: true));
  }

  Future<void> _try({required bool byTap}) async {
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

  int _start(Duration? limit) {
    _tryWithKey = false;
    _end();
    _phase = SoundPhase.trying;
    _wait(limit);
    return _run;
  }

  void _wait(Duration? limit) {
    _timer?.cancel();
    _limit = limit;
    if (limit != null) _timer = Timer(limit, _failed);
    onChanged();
  }

  void _failed() {
    _tried = true;
    // Android: the phone did not come by itself, and a tap can do more than wait (K19)
    final more = port.isAndroid && _canTry && _limit == androidWait;
    _stop(more ? SoundPhase.offer : SoundPhase.instructions);
  }

  /// The badge calls this phone (K20). Only for a tap.
  Future<void> callPhone() async {
    if (!canCall) return;
    final run = _start(callLimit);
    _calling = true;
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
    say(switch (now.result) {
      AudioPageResult.tooSoon => 'The badge just tried. Wait ${now.waitSeconds} seconds, then try again.',
      AudioPageResult.audioBusy => 'The badge is already connected for sound.',
      AudioPageResult.updating => 'The badge is updating. Try again afterwards.',
      _ => 'This phone did not take the call from your badge.',
    });
    _stop(SoundPhase.instructions);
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
    _calling = false;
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
    _canTry = false;
  }

  /// Nothing is known about the next badge.
  void forget() {
    detach();
    _phase = SoundPhase.instructions;
    _state = null;
    _tried = false;
  }
}
