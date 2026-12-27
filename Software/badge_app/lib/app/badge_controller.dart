/// The app's state: which badge, whether it can be reached, its settings and status (SPEC-APP N, W, S).
library;

import 'dart:async';

import 'package:flutter/foundation.dart';
import 'package:flutter/services.dart';

import '../badge_link.dart';
import '../ota_updater.dart';
import '../protocol.dart';
import 'firmware_bundle.dart';
import 'palettes.dart';
import 'phone_access.dart';
import 'player.dart';
import 'presets.dart';
import 'screen_awake.dart';
import 'settings_sync.dart';
import 'sound_connect.dart';
import 'store.dart';

/// Which part of the app is on screen.
enum AppPhase { loading, connect, home }

/// The link as the chip on Live shows it.
enum LinkState { connected, reconnecting, offline }

/// What the Connect screen is doing.
enum ConnectStage {
  /// Looking for badges, or waiting for "Pair this badge".
  ready,

  /// Reading the settings, which makes the phone pair.
  pairing,

  /// The badge said no: its pairing window is closed.
  refused,

  /// Pairing failed twice in a row with the window open (SPEC-PAIR K46).
  stuck,
}

/// The link of an operation went away before it finished.
class LinkLostException implements Exception {
  const LinkLostException();
}

/// A sentence for people about [error] (U9).
String plainError(Object error) => switch (error) {
      PairingRefusedException() => 'Your badge doesn’t know this phone. Hold Play for three seconds, then pair again.',
      LinkLostException() || SyncDetachedException() || TimeoutException() => 'Lost touch with your badge. Move closer and try again.',
      _ => 'That didn’t reach your badge. Please try again.',
    };

class BadgeController extends ChangeNotifier {
  BadgeController({
    required this.link,
    required KeyValueStore store,
    this.firmwareLoader = loadBundledFirmware,
    this.screenAwake = const PhoneScreenAwake(),
    PhonePort phone = const ChannelPhonePort(),
  })  : _store = AppStore(store),
        access = PhoneAccess(phone, store) {
    _sync = SettingsSync(
      read: () => _guard(link.readSettings()),
      send: (s) => _guard(link.sendSettings(s)),
      onChanged: _changed,
      onError: (e) {
        if (_link == LinkState.connected) _say(plainError(e));
      },
      onReported: _store.saveSettings,
    );
    player = PlayerSync(
      link: link,
      onChanged: _changed,
      onError: (e) {
        if (connected) _say(plainError(e));
      },
      onPadChange: () => _sync.markStale(),
    );
    sound = SoundConnect(link: link, player: player, port: access.port, onChanged: _changed, say: _say);
    _linkSub = link.connectionChanges().listen((up) {
      _linkUp = up;
      if (!up) _onLost();
    });
    _bluetoothSub = link.phoneBluetooth().listen(_onBluetooth, onError: (Object _) {});
  }

  // N2..N4, N6
  static const Duration offlineAfter = Duration(seconds: 20);
  static const Duration giveUpAfter = Duration(seconds: 60);
  static const Duration reprobeAfter = Duration(seconds: 2);
  static const Duration pickAfter = Duration(milliseconds: 800);
  static const Duration connectLimit = Duration(seconds: 20);
  static const Duration callLimit = Duration(seconds: 8);

  /// For what was already done in the app to reach the badge before it is let go (SR12).
  static const Duration restLimit = Duration(seconds: 2);

  /// The person may need to answer the phone's pairing question.
  static const Duration pairLimit = Duration(seconds: 60);

  /// With fewer seconds of the badge's pairing window left, a failure counts as a refusal (SPEC-PAIR K46).
  static const int pairingMargin = 3;

  final BadgeLink link;
  final BundledFirmwareLoader firmwareLoader;
  final ScreenAwake screenAwake;
  final AppStore _store;
  late final SettingsSync _sync;

  /// Volume, transport, sleep timer and live LED frames (section P).
  late final PlayerSync player;

  /// Connecting the sound without the phone's settings (SPEC-PAIR).
  late final SoundConnect sound;
  late final StreamSubscription<bool> _linkSub;
  late final StreamSubscription<PhoneBluetooth> _bluetoothSub;

  /// The Bluetooth permission and the phone's settings pages.
  final PhoneAccess access;

  final StreamController<String> _messages = StreamController<String>.broadcast();

  /// Short sentences to show once.
  Stream<String> get messages => _messages.stream;

  bool _disposed = false;
  AppPhase _phase = AppPhase.loading;
  LinkState _link = LinkState.reconnecting;
  RememberedBadge? _badge;
  BadgeStatus? _status;
  BadgeInfo? _info;
  bool _updatesUnavailable = false;
  BundledFirmware? _bundle;
  List<LightingPreset> _presets = <LightingPreset>[];
  List<int> _ownPalette = <int>[];
  bool _updating = false;

  /// The link's own last word; matters after an update, which hides losses from [_onLost].
  bool _linkUp = false;

  /// Every new or lost link gets a new number; work of an older one is ignored (M5).
  int _generation = 0;
  Completer<Never> _lost = Completer<Never>()..future.ignore();
  StreamSubscription<BadgeStatus>? _statusSub;

  AppPhase get phase => _phase;
  LinkState get linkState => _link;
  bool get connected => _link == LinkState.connected;
  int get generation => _generation;
  RememberedBadge? get badge => _badge;
  BadgeSettings get settings => _sync.current;
  BadgeStatus? get status => _status;
  BadgeInfo? get info => _info;
  bool get updating => _updating;

  /// The badge has no update service, or the phone remembers an old view of the badge (SPEC-OTA G10).
  bool get updatesUnavailable => _updatesUnavailable;
  BundledFirmware? get bundle => _bundle;
  List<LightingPreset> get presets => List<LightingPreset>.unmodifiable(_presets);

  /// The person's own palette (SPEC-V3 A33, VA5): the one on the badge when that is not a preset, else the one kept on
  /// the phone. Empty when there is none.
  List<int> get ownPalette => _paletteIsOwn ? settings.activePalette : _ownPalette;
  bool get _paletteIsOwn => presetOf(settings.activePalette) == null;

  bool get updateAvailable =>
      _info != null && _bundle != null && _bundle!.manifest.build > _info!.build;

  /// The badge is showing its music mode now (L7).
  bool get musicShowing {
    final s = _status;
    return connected && !player.asleep && !player.switchedOff && s != null && s.a2dpConnected && s.playing && !s.muted;
  }

  /// The badge is showing an idle animation now (L7).
  bool get idleShowing {
    final s = _status;
    return connected && !player.asleep && !player.lightsOff && !player.switchedOff && s != null && _idlePicture(s);
  }

  /// The badge's lights are dark on purpose: asleep, or dimmed to off while idle (SPEC-V3 VA13).
  bool get lightsResting {
    final s = _status;
    return connected && s != null && (player.asleep || player.lightsOff && _idlePicture(s));
  }

  /// A pad has switched the lights off, music or not. Asleep comes before it (SPEC-PADS PA39).
  bool get lightsSwitchedOff => connected && !player.asleep && player.switchedOff;

  bool _soundKnown = false;
  bool _soundStep = false;

  /// Audio was seen before, or the person skipped its first-run step: it will not come again (AC6).
  bool get soundKnown => _soundKnown;

  /// The first-run step "Connect for sound" is due (AC5).
  bool get soundStep => _soundStep;

  void skipSoundStep() {
    sound.finished();
    _endSoundStep();
    _changed();
  }

  void _endSoundStep() {
    _soundStep = false;
    if (_soundKnown) return;
    _soundKnown = true;
    unawaited(_store.saveSoundKnown());
  }

  /// Only for a badge that is ours and ready: audio of an unpaired one says nothing about this phone (AC6).
  void _lookForSound() {
    if (!connected || !(_status?.a2dpConnected ?? false)) return;
    sound.finished();
    if (_soundStep && !_background) unawaited(HapticFeedback.successNotification());
    _endSoundStep();
  }

  static bool _idlePicture(BadgeStatus s) => !(s.a2dpConnected && (s.playing || s.muted));

  void _changed() {
    if (!_disposed) notifyListeners();
  }

  void _say(String text) {
    if (!_disposed) _messages.add(text);
  }

  // ---------------------------------------------------------------------------
  // Start, resume, end
  // ---------------------------------------------------------------------------

  Future<void> start() async {
    _badge = await _store.loadBadge();
    _presets = await _store.loadPresets();
    _ownPalette = await _store.loadPalette();
    _soundKnown = await _store.loadSoundKnown();
    final last = await _store.loadSettings();
    if (_disposed) return;
    if (last != null) _sync.show(last);
    if (_badge == null) {
      _showConnect();
    } else {
      _phase = AppPhase.home;
      _reconnect();
    }
    _bundle = await firmwareLoader();
    _changed();
  }

  bool _background = false;

  /// Every pause has a number; coming back ends it (SRA2).
  int _pause = 0;

  /// A reset or forget the person confirmed, while it runs.
  Future<void>? _command;

  /// The app went to the background: sends what was already done, then lets the badge go (SR12).
  Future<void> paused() async {
    if (_background || _disposed) return;
    _background = true;
    final pause = ++_pause;
    if (_updating || _stage == ConnectStage.pairing) return; // they let go themselves when they end (SR14)
    if (connected || _command != null) {
      await _flush().timeout(restLimit, onTimeout: () {});
      if (_disposed || pause != _pause) return;
    }
    _letGo();
  }

  Future<void> _flush() async {
    await Future.wait(<Future<void>>[_sync.flush(), player.flush()]);
    await _command;
  }

  /// Ends the link and everything that would start another one, until [resumed].
  void _letGo() {
    _stopReconnect();
    _stopConnectScreen();
    _newGeneration();
    _sync.detach();
    if (_phase == AppPhase.home) _link = LinkState.reconnecting;
    _pairingSeconds = 0;
    _probed = false;
    unawaited(link.disconnect().whenComplete(access.port.backgroundDone).catchError((Object _) {}));
    _changed();
  }

  /// The app came back to the foreground.
  void resumed() {
    final wasAway = _background;
    _background = false;
    _pause++;
    if (_bluetooth == PhoneBluetooth.notAllowed) unawaited(_lookAtAccess()); // SR10
    if (_updating || _phase == AppPhase.loading || _stage == ConnectStage.pairing) return;
    if (_phase == AppPhase.connect) {
      if (!wasAway) return;
      _startConnectScreen();
      if (_selected != null) unawaited(_probe());
      return;
    }
    if (connected) {
      refresh();
      player.resumed();
    } else {
      _reconnect();
    }
  }

  /// Looks whether the badge changed by itself (M7).
  void refresh() => _sync.markStale();

  @override
  void dispose() {
    _disposed = true;
    _generation++;
    _sync.dispose();
    sound.detach();
    player.dispose();
    _statusSub?.cancel();
    _linkSub.cancel();
    _bluetoothSub.cancel();
    _stopConnectScreen();
    _stopReconnect();
    _messages.close();
    link.disconnect();
    super.dispose();
  }

  // ---------------------------------------------------------------------------
  // The phone's Bluetooth (SR4..SR10)
  // ---------------------------------------------------------------------------

  PhoneBluetooth _bluetooth = PhoneBluetooth.unknown;
  AccessStep? _access;

  /// Why the phone cannot find badges, or null.
  PhoneBluetooth? get bluetoothProblem => switch (_bluetooth) {
        PhoneBluetooth.unknown || PhoneBluetooth.ready => null,
        // Just allowed: the phone reports it within a second.
        PhoneBluetooth.notAllowed when _access == AccessStep.granted => null,
        final problem => problem,
      };

  /// What to do about [PhoneBluetooth.notAllowed]; null while that is being looked up.
  AccessStep? get accessStep => access.port.isAndroid ? _access : AccessStep.settings;

  /// No link is possible.
  bool get _blocked => switch (_bluetooth) {
        PhoneBluetooth.off || PhoneBluetooth.notAllowed || PhoneBluetooth.unsupported => true,
        _ => false,
      };

  void _onBluetooth(PhoneBluetooth now) {
    if (now == _bluetooth || now == PhoneBluetooth.unknown) return; // SRA10
    final hadProblem = _bluetooth != PhoneBluetooth.unknown && _bluetooth != PhoneBluetooth.ready;
    _bluetooth = now;
    if (now == PhoneBluetooth.off) {
      _failedPairings = 0; // what the screen asked for (K46)
      if (_stage == ConnectStage.stuck) _stage = ConnectStage.ready;
    }
    if (now == PhoneBluetooth.notAllowed) {
      _access = null;
      unawaited(_lookAtAccess());
    }
    if (_updating) return; // looked at when the update has ended
    if (_phase == AppPhase.home && _blocked) {
      _showConnect(outOfReach: _badge != null);
    } else if (_phase == AppPhase.connect) {
      final keep = _personActed || _stage == ConnectStage.refused;
      if (_blocked) {
        _probeTimer?.cancel();
        _pickTimer?.cancel();
        _pickTimer = null;
        _newGeneration(); // whatever was running cannot succeed
        _probed = false;
        _pairingSeconds = 0;
        if (!keep) {
          _found = <FoundBadge>[];
          _selected = null;
        }
      } else if (hadProblem && now == PhoneBluetooth.ready) {
        if (!keep) _autoPaired = false; // SRA8
        _scan();
        if (_selected != null) unawaited(_probe());
      }
    }
    _changed();
  }

  Future<void> _lookAtAccess() async {
    final step = await access.step();
    if (_disposed) return;
    _access = step;
    _changed();
  }

  /// Opens the phone's permission question (SR8: only for a tap).
  Future<void> askForAccess() async {
    final step = await access.ask();
    if (_disposed) return;
    _access = step;
    _changed();
  }

  // ---------------------------------------------------------------------------
  // The link
  // ---------------------------------------------------------------------------

  /// Ends [call] when the link it uses is lost or [limit] passes.
  Future<T> _guard<T>(Future<T> call, [Duration limit = callLimit]) =>
      Future.any<T>(<Future<T>>[call.timeout(limit), _lost.future]);

  /// A new link generation; whatever ran on the old one fails with [LinkLostException].
  int _newGeneration() {
    if (!_lost.isCompleted) _lost.completeError(const LinkLostException());
    _lost = Completer<Never>()..future.ignore();
    _statusSub?.cancel();
    _statusSub = null;
    sound.detach();
    player.detach();
    return ++_generation;
  }

  void _onLost() {
    if (_updating || _disposed) return;
    final wasPairing = _stage == ConnectStage.pairing;
    _newGeneration();
    _sync.detach();
    if (_phase == AppPhase.home) {
      if (connected) _reconnect();
    } else if (_phase == AppPhase.connect && !wasPairing) {
      _probeLost();
    }
  }

  /// Connects and reads STATUS, which needs no pairing. Returns false when another generation took over.
  Future<bool> _open(String id, int generation, {bool withSound = false}) async {
    await _guard(link.connect(id, withSound: withSound), connectLimit);
    final status = await _guard(link.readStatus());
    if (generation != _generation) return false;
    _status = status;
    _listenToStatus(generation);
    return true;
  }

  void _listenToStatus(int generation) {
    _statusSub?.cancel();
    _statusSub = link.statusUpdates().listen(
          (s) {
            if (generation == _generation) _onStatus(s);
          },
          onError: (Object _) {}, // a lost link is reported by connectionChanges()
        );
  }

  void _onStatus(BadgeStatus s) {
    final before = _status;
    _status = s;
    player.reported(s);
    if (_phase == AppPhase.connect) _pairingSeconds = s.pairingSecondsLeft;
    if (connected && before != null) {
      // M7: a change that is not an echo of our own setting means the pads were used.
      final mode = s.mode != before.mode && s.mode != settings.mode;
      final idle = s.idleAnim != before.idleAnim && s.idleAnim != settings.idleAnim;
      if (mode || idle) _sync.markStale();
    }
    _lookForSound();
    _changed();
  }

  /// SETTINGS was read: the badge is ours and ready (M5).
  void _ready(RememberedBadge badge, BadgeSettings settings, {bool pairedNow = false}) {
    _stopConnectScreen();
    _stopReconnect();
    if (badge.id != _badge?.id) {
      player.forget();
      sound.forget();
      _info = null;
      _updatesUnavailable = false;
      _soundStep = !_soundKnown && !(_status?.a2dpConnected ?? false);
    }
    _badge = badge;
    _store.saveBadge(badge);
    _phase = AppPhase.home;
    _link = LinkState.connected;
    _lookForSound();
    _sync.attach(settings);
    if (_background) {
      _letGo();
      return;
    }
    final trySound = pairedNow && !(_status?.a2dpConnected ?? false);
    if (trySound) sound.expect();
    _changed();
    unawaited(_readInfo(_generation));
    unawaited(_attachPlayer(badge.id, _generation, trySound: trySound));
  }

  Future<void> _attachPlayer(String id, int generation, {required bool trySound}) async {
    await player.attach();
    if (_disposed || generation != _generation) return;
    // It may have come by itself meanwhile
    await sound.attach(id, pairedNow: trySound && !(_status?.a2dpConnected ?? false));
  }

  Future<void> _readInfo(int generation) async {
    BadgeInfo? info;
    var unavailable = false;
    try {
      info = await _guard(link.readInfo());
    } on OtaUnavailableException {
      unavailable = true;
    } catch (_) {
      // Keep what is known; the firmware page offers to look again.
      return;
    }
    if (generation != _generation) return;
    _info = info;
    _updatesUnavailable = unavailable;
    _changed();
  }

  Future<void> refreshInfo() => _readInfo(_generation);

  // ---------------------------------------------------------------------------
  // Reconnecting (N2..N5)
  // ---------------------------------------------------------------------------

  Timer? _offlineTimer;
  Timer? _giveUpTimer;
  Timer? _retryTimer;

  /// Goes up with every start and stop, so that a superseded attempt does not schedule another one.
  int _reconnectSession = 0;

  void _stopReconnect() {
    _reconnectSession++;
    _offlineTimer?.cancel();
    _giveUpTimer?.cancel();
    _retryTimer?.cancel();
  }

  void _reconnect() {
    _stopReconnect();
    _link = LinkState.reconnecting;
    if (_background) return _changed(); // resumed() starts again
    if (_blocked) return _showConnect(outOfReach: true);
    _offlineTimer = Timer(offlineAfter, () {
      _link = LinkState.offline;
      _changed();
    });
    _giveUpTimer = Timer(giveUpAfter, () => _showConnect(outOfReach: true));
    _changed();
    _attempt(0);
  }

  Future<void> _attempt(int n) async {
    final badge = _badge;
    if (badge == null) return;
    final generation = _newGeneration();
    final session = _reconnectSession;
    try {
      if (!await _open(badge.id, generation)) throw const LinkLostException();
      final settings = await _guard(link.readSettings(), const Duration(seconds: 15));
      if (generation != _generation) throw const LinkLostException();
      _ready(badge, settings);
    } on PairingRefusedException {
      if (generation != _generation) return;
      _showConnect(refused: FoundBadge(id: badge.id, name: badge.name, rssi: 0));
    } catch (_) {
      if (_disposed || session != _reconnectSession || _phase != AppPhase.home || connected || _updating) return;
      // A loss during the attempt bumps the generation too; both ways lead to the next attempt.
      _retryTimer?.cancel();
      _retryTimer = Timer(Duration(seconds: const <int>[1, 2, 4, 5][n.clamp(0, 3)]), () => _attempt(n + 1));
    }
  }

  /// The link chip was tapped while not connected.
  void lookForBadges() {
    if (!connected && !_updating) _showConnect(outOfReach: true);
  }

  // ---------------------------------------------------------------------------
  // The Connect screen (N4..N6, M8)
  // ---------------------------------------------------------------------------

  StreamSubscription<List<FoundBadge>>? _scanSub;
  Timer? _scanTimer;
  Timer? _pickTimer;
  Timer? _probeTimer;
  Timer? _countdown;
  List<FoundBadge> _found = <FoundBadge>[];
  FoundBadge? _selected;
  ConnectStage _stage = ConnectStage.ready;
  bool _outOfReach = false;
  bool _autoPaired = false;

  /// The person picked a badge or tapped Pair since the screen opened (N10).
  bool _personActed = false;
  /// Pairings in a row that failed with the badge's window open (SPEC-PAIR K46).
  int _failedPairings = 0;
  bool _probed = false;
  bool _probedWithSound = false;
  int _pairingSeconds = 0;

  /// Badges nearby, strongest first.
  List<FoundBadge> get found => _found;
  FoundBadge? get selected => _selected;
  ConnectStage get stage => _stage;

  /// The remembered badge could not be reached.
  bool get outOfReach => _outOfReach;

  /// Seconds left in which the selected badge accepts new phones; 0 when closed or not known.
  int get pairingSeconds => _pairingSeconds;

  /// The badge said no, and its window is closed or about to close (SPEC-PAIR K46).
  bool get windowClosed => _stage == ConnectStage.refused && _pairingSeconds < pairingMargin;

  void _showConnect({bool outOfReach = false, FoundBadge? refused}) {
    _stopReconnect();
    _stopConnectScreen();
    _newGeneration();
    _sync.detach();
    player.forget();
    sound.forget();
    unawaited(link.disconnect());
    _phase = AppPhase.connect;
    _link = LinkState.offline;
    _status = null;
    _stage = refused == null ? ConnectStage.ready : ConnectStage.refused;
    _found = refused == null ? <FoundBadge>[] : <FoundBadge>[refused];
    _selected = refused;
    _outOfReach = outOfReach;
    _autoPaired = refused != null;
    _personActed = false;
    _probed = false;
    _pairingSeconds = 0;
    if (!_background) _startConnectScreen();
    _changed();
  }

  void _startConnectScreen() {
    _countdown?.cancel();
    _countdown = Timer.periodic(const Duration(seconds: 1), (_) {
      if (_pairingSeconds == 0) return;
      _pairingSeconds--;
      _changed();
    });
    _scan();
  }

  void _scan() {
    _scanTimer?.cancel();
    _scanSub?.cancel();
    _scanSub = link.scan().listen(_onFound, onError: (Object _) {}, onDone: () {
      // A scan ends when Bluetooth is switched off; the next one waits until it is back.
      _scanTimer = Timer(reprobeAfter, _scan);
    });
  }

  void _stopConnectScreen() {
    _scanSub?.cancel();
    _scanSub = null;
    _scanTimer?.cancel();
    _pickTimer?.cancel();
    _pickTimer = null;
    _probeTimer?.cancel();
    _countdown?.cancel();
  }

  void _onFound(List<FoundBadge> badges) {
    final all = <String, FoundBadge>{
      ...?_selectedById,
      for (final b in badges) b.id: b,
    };
    _found = all.values.toList()..sort((a, b) => b.rssi.compareTo(a.rssi));
    if (_selected case final s?) _selected = all[s.id];
    _changed();

    final remembered = badges.where((b) => b.id == _badge?.id).firstOrNull;
    if (remembered != null && !_autoPaired && _stage == ConnectStage.ready) {
      _autoPaired = true;
      _pickTimer?.cancel();
      _selected = remembered;
      unawaited(_pair());
      return;
    }
    if (_selected == null) {
      _pickTimer ??= Timer(pickAfter, () {
        _pickTimer = null;
        if (_selected == null && _found.isNotEmpty) _select(_found.first);
      });
    }
  }

  Map<String, FoundBadge>? get _selectedById =>
      _selected == null ? null : <String, FoundBadge>{_selected!.id: _selected!};

  /// The person picked [badge]: from now on the remembered one no longer connects by itself (N10).
  void select(FoundBadge badge) {
    if (_stage == ConnectStage.pairing) return;
    _autoPaired = _personActed = true;
    _select(badge);
  }

  void _select(FoundBadge badge) {
    if (_selected?.id != badge.id) _pairingSeconds = _failedPairings = 0;
    _selected = badge;
    _stage = ConnectStage.ready;
    _changed();
    unawaited(_probe());
  }

  /// Pairing this badge brings its sound along, so its connection asks for that from the start (SPEC-PAIR K18). Not for
  /// the remembered badge coming back by itself: that would pull the sound from headphones in use (K17).
  bool _isNew(FoundBadge badge) => _personActed || badge.id != _badge?.id;

  /// Connects to the selected badge to show whether it is ready to pair.
  Future<void> _probe() async {
    final badge = _selected;
    if (badge == null || _phase != AppPhase.connect || _stage == ConnectStage.pairing) return;
    if (_background || _blocked) return;
    _probeTimer?.cancel();
    _probed = false;
    final generation = _newGeneration();
    try {
      final withSound = _isNew(badge);
      if (!await _open(badge.id, generation, withSound: withSound)) return;
      _probed = true;
      _probedWithSound = withSound;
      _pairingSeconds = _status!.pairingSecondsLeft;
      _changed();
    } catch (_) {
      if (generation == _generation) _probeLost();
    }
  }

  void _probeLost() {
    _probed = false;
    _probeTimer?.cancel();
    if (!_background) _probeTimer = Timer(reprobeAfter, _probe);
  }

  /// "Pair this badge": reads SETTINGS, which makes the phone pair.
  Future<void> pair() {
    _personActed = true;
    return _pair();
  }

  Future<void> _pair() async {
    final badge = _selected;
    if (badge == null || _stage == ConnectStage.pairing || _phase != AppPhase.connect || _blocked) return;
    _probeTimer?.cancel();
    _autoPaired = true;
    _stage = ConnectStage.pairing;
    _changed();
    final withSound = _isNew(badge);
    final reuse = _probed && link.deviceId == badge.id && _probedWithSound == withSound;
    final generation = reuse ? _generation : _newGeneration();
    _probed = false;
    var windowOpen = false;
    try {
      if (!reuse && !await _open(badge.id, generation, withSound: withSound)) throw const LinkLostException();
      if (reuse) {
        // Read again: notifications may have stopped, and then the last one says nothing about now (K46)
        final now = await _guard(link.readStatus());
        if (generation != _generation) throw const LinkLostException();
        _status = now;
      }
      _pairingSeconds = _status!.pairingSecondsLeft;
      windowOpen = _pairingSeconds >= pairingMargin;
      final settings = await _guard(link.readSettings(), pairLimit);
      if (generation != _generation) throw const LinkLostException();
      unawaited(HapticFeedback.successNotification());
      _ready(RememberedBadge(badge.id, badge.name), settings, pairedNow: withSound);
      _stage = ConnectStage.ready;
      _failedPairings = 0;
    } catch (error) {
      if (_disposed || _phase != AppPhase.connect) return;
      unawaited(HapticFeedback.errorNotification());
      if (windowOpen && !_blocked) _failedPairings++;
      _stage = windowOpen && _failedPairings >= 2
          ? ConnectStage.stuck
          : (error is PairingRefusedException ? ConnectStage.refused : ConnectStage.ready);
      if (_stage == ConnectStage.ready && !_blocked) _say(plainError(error)); // the screen says it already
      _changed();
      _background ? _letGo() : _probeLost();
    }
  }

  // ---------------------------------------------------------------------------
  // Settings, presets, commands
  // ---------------------------------------------------------------------------

  /// Changes settings: on screen now, on the badge soon (W1..W3).
  void edit(void Function(BadgeSettings s) change, {bool done = true}) => _sync.edit(change, done: done);

  void savePreset(String name) {
    _presets = <LightingPreset>[
      for (final p in _presets)
        if (p.name != name) p,
      LightingPreset.capture(name, settings, palette: player.hasPalette, beatFlash: player.hasBeatFlash),
    ];
    _presetsChanged();
  }

  void deletePreset(LightingPreset preset) {
    _presets = <LightingPreset>[
      for (final p in _presets)
        if (!identical(p, preset)) p,
    ];
    _presetsChanged();
  }

  void applyPreset(LightingPreset preset) {
    _keepOwnPalette();
    edit((s) => preset.applyTo(s, palette: player.hasPalette, beatFlash: player.hasBeatFlash));
  }

  bool presetMatches(LightingPreset preset) =>
      preset.matches(settings, palette: player.hasPalette, beatFlash: player.hasBeatFlash);

  /// Uses [stops], which may be none; the person's own palette stays available (SPEC-V3 A32, A33).
  void choosePalette(List<int> stops) {
    _keepOwnPalette();
    edit((s) => s.activePalette = stops);
  }

  /// A change in the editor: it is the person's own palette now (A34).
  void editPalette(List<int> stops, {bool done = true}) {
    if (done) _saveOwnPalette(stops);
    edit((s) => s.activePalette = stops, done: done);
  }

  /// Before another one replaces it: a palette that came from elsewhere is kept if the phone has none (VA5).
  void _keepOwnPalette() {
    if (_paletteIsOwn && _ownPalette.isEmpty) _saveOwnPalette(settings.activePalette);
  }

  void _saveOwnPalette(List<int> stops) {
    _ownPalette = <int>[...stops];
    unawaited(_store.savePalette(_ownPalette));
  }

  void _presetsChanged() {
    unawaited(_store.savePresets(_presets));
    _changed();
  }

  /// Every setting back to its default, on the badge (P6, M4).
  Future<void> resetSettings() => _run(_reset);

  /// Lets [paused] wait for a command the person confirmed.
  Future<void> _run(Future<void> Function() command) =>
      _command = command().whenComplete(() => _command = null);

  Future<void> _reset() async {
    if (!connected) return;
    try {
      await player.quiesce();
      await _sync.exclusive(() => _guard(link.sendCommand(commandResetSettings)));
      _say('Your badge is back to its factory settings.');
    } catch (error) {
      _say(plainError(error));
    }
  }

  /// Removes every phone from the badge, this one too (P6, M4).
  Future<void> forgetPhones() => _run(_forget);

  Future<void> _forget() async {
    if (!connected) return;
    await player.quiesce();
    await _sync.quiesce();
    if (!connected || _disposed) return; // lost meanwhile: reconnecting has started
    _newGeneration(); // the badge drops the link; that is not a loss to recover from
    _link = LinkState.offline;
    _changed();
    try {
      await link.sendCommand(commandForgetAllPhones).timeout(callLimit);
    } catch (error) {
      if (_disposed) return;
      _say(plainError(error));
      if (_phase == AppPhase.home) _reconnect();
      return;
    }
    _badge = null;
    _info = null;
    _updatesUnavailable = false;
    unawaited(_store.saveBadge(null));
    unawaited(_store.saveSettings(null));
    _showConnect();
  }

  // ---------------------------------------------------------------------------
  // Firmware update (N7, M1)
  // ---------------------------------------------------------------------------

  /// Runs [updater] with the link to itself, then takes the link back.
  Future<BadgeInfo> runUpdate(OtaUpdater updater, void Function(OtaProgress) onProgress) async {
    _updating = true;
    _link = LinkState.reconnecting; // until _takeBack() has read the badge again
    _stopReconnect();
    try {
      _screen(screenAwake.hold);
      await player.quiesce();
      await _sync.quiesce();
      _newGeneration();
      _sync.detach();
      _changed();
      final info = await updater.run(onProgress);
      _info = info;
      return info;
    } finally {
      _screen(screenAwake.release);
      _updating = false;
      if (!_disposed) unawaited(_takeBack());
    }
  }

  /// The update goes on without it when the phone refuses.
  static void _screen(Future<void> Function() call) => unawaited(Future<void>.sync(call).catchError((Object _) {}));

  Future<void> _takeBack() async {
    final badge = _badge;
    if (_background) return _letGo();
    final generation = _newGeneration();
    if (badge == null) return;
    try {
      if (_blocked || !_linkUp || link.deviceId != badge.id) throw const LinkLostException();
      _status = await _guard(link.readStatus());
      final settings = await _guard(link.readSettings());
      if (generation != _generation) return;
      _listenToStatus(generation);
      _ready(badge, settings);
    } catch (_) {
      if (!_disposed && generation == _generation) _reconnect();
    }
  }
}
