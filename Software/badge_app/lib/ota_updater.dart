/// Installs bundled firmware on the badge over BLE (SPEC-OTA V3, with amendments G2..G9 and G18).
library;

import 'dart:async';
import 'dart:typed_data';

import 'badge_link.dart';
import 'protocol.dart';

/// Where an update is, for the progress screen.
class OtaProgress {
  final String phase;
  final int acked;
  final int total;

  /// Bytes per second over the transfer so far (0 before data flows).
  final double rate;

  /// 1 for the first transfer, one more each time the update starts over (G18).
  final int attempt;

  const OtaProgress(this.phase, this.acked, this.total, this.rate, [this.attempt = 1]);

  double get fraction => total == 0 ? 0 : acked / total;

  Duration? get remaining =>
      rate <= 0 ? null : Duration(seconds: ((total - acked) / rate).ceil());
}

/// An update stopped; [message] is for people.
class OtaFailure implements Exception {
  final String message;
  final int? code;

  const OtaFailure(this.message, [this.code]);

  @override
  String toString() => message;
}

/// The link went away, or chunks stopped arriving over it, before the badge had the whole image (G18).
class _LinkLost implements Exception {
  const _LinkLost();
}

/// What follows once the badge answers again after a lost link (G18).
enum AfterDrop { startOver, confirm, waitForRestart, fail, giveUp }

/// [endSent]: END may have reached the badge, in this transfer or an earlier one. [restarts]: how often the update has
/// started over already. [error]: what the badge says ended this update's transfer, or 0.
AfterDrop afterDrop(
    {required bool endSent, required int restarts, required BadgeInfo info, required int build, int error = 0}) {
  if (endSent && info.otaState == otaStateDone) return AfterDrop.waitForRestart;
  // BEGIN needs a confirmed image (G7), so an unconfirmed one is the new one, even with the same build number
  if (endSent && info.build == build && info.imageState == 1) return AfterDrop.confirm;
  if (error != 0 && !otaTransferError(error)) return AfterDrop.fail;
  return restarts < OtaUpdater.maxRestarts ? AfterDrop.startOver : AfterDrop.giveUp;
}

/// Runs one update. Call [cancel] to stop it before END is sent.
class OtaUpdater {
  OtaUpdater({
    required this.link,
    required this.image,
    required this.manifest,
    Future<void> Function(Duration)? sleep,
    DateTime Function()? clock,
  })  : _sleep = sleep ?? ((d) => Future<void>.delayed(d)),
        _clock = clock ?? DateTime.now;

  final BadgeLink link;
  final Uint8List image;
  final FirmwareManifest manifest;
  final Future<void> Function(Duration) _sleep;
  final DateTime Function() _clock;

  final Completer<void> _cancel = Completer<void>();
  bool _committed = false;
  bool _gone = false; // the link was reported lost
  bool _endSent = false; // never cleared: from then on the badge may have committed the image
  int _restarts = 0;
  late void Function(OtaProgress) _onProgress;

  bool get _cancelled => _cancel.isCompleted;

  /// After END nobody can say which firmware the badge keeps, so Cancel waits until INFO has told (G18).
  bool get _stop => _cancelled && !_ending;

  bool _beginSent = false; // never cleared: an ERROR on the badge is no older than this update
  bool _ending = false; // END was sent in this transfer

  Future<void> get _stopped => _ending ? Completer<void>().future : _cancel.future;

  /// How often an update starts over by itself after a lost link (G18). Only a build for a series of short trials sets
  /// another number, with --dart-define=OTA_RESTARTS=80 (G21).
  static const int maxRestarts = int.fromEnvironment('OTA_RESTARTS', defaultValue: 3);

  /// Tries to reach the badge after a lost link, and the time limit of each (G18).
  static const int comeBackTries = 5;
  static const Duration comeBackLimit = Duration(seconds: 15);

  /// A transfer that gets no further for this long, with the link up, starts over (G18). Silences of 7 s have ended by
  /// themselves (H2).
  static const Duration stallLimit = Duration(seconds: 10);

  static const OtaFailure _cancelledFailure = OtaFailure('Update cancelled. The badge keeps its current firmware.');

  /// Every BLE call during an update gets a time limit, so a dropped link ends the update instead of hanging.
  static const Duration callLimit = Duration(seconds: 8);

  Future<T> _ble<T>(Future<T> call, String what) async {
    try {
      return await call.timeout(callLimit, onTimeout: () {
        if (!_committed) throw const _LinkLost();
        throw OtaFailure('Lost the connection to the badge while $what.');
      });
    } on OtaFailure {
      rethrow;
    } on _LinkLost {
      rethrow;
    } catch (e) {
      // A platform error (for example the link dropped mid-write)
      if (!_committed && e is! PairingRefusedException) throw const _LinkLost();
      throw OtaFailure('The Bluetooth link failed while $what'
          '${_committed || _ending ? '' : '; the badge keeps its current firmware'} ($e).');
    }
  }

  void _say(String phase, [int acked = 0, double rate = 0]) =>
      _onProgress(OtaProgress(phase, acked, image.length, rate, _restarts + 1));

  /// Ends the transfer when its link is gone or the badge has dropped it.
  void _check(OtaStatus s, String where) {
    if (_gone || s.state == otaStateIdle) throw const _LinkLost();
    if (s.state == otaStateError && otaTransferError(s.error)) throw const _LinkLost();
    if (s.state == otaStateError) _fail(s, where);
  }

  /// False from END on: the badge may have committed the new image before the app hears of it (G18).
  bool get canCancel => !_ending && !_committed;

  /// Asks the update to stop. While [canCancel] is false it goes on, and stops only if the transfer would start over.
  void cancel() {
    if (!_cancelled) _cancel.complete();
  }

  /// True once the badge has accepted and committed the new image (it restarts into it).
  bool get committed => _committed;

  /// Runs the update; returns the badge's INFO after it came back and confirmed the new image.
  Future<BadgeInfo> run(void Function(OtaProgress) onProgress) async {
    if (image.length != manifest.size || image.isEmpty || image.length > otaSlotSize) {
      throw const OtaFailure('The bundled firmware does not match its manifest.');
    }
    final id = link.deviceId;
    if (id == null) throw const OtaFailure('Not connected to the badge.');
    _onProgress = onProgress;

    var restarted = false; // the badge already runs the new image, on the link we have
    final watch = link.connectionChanges().listen((up) => _gone = _gone || !up);
    try {
      while (!_committed) {
        try {
          await _transfer();
        } on _LinkLost {
          restarted = await _recover(id);
        }
      }
    } finally {
      await watch.cancel();
    }
    if (!restarted) await _waitForRestart(id);
    return _confirm();
  }

  /// After a lost link: starts over by returning, unless the badge had the whole image already. True when it runs it.
  Future<bool> _recover(String id, [int tries = 1]) async {
    if (tries > comeBackTries) {
      throw const OtaFailure('The connection to the badge keeps dropping. Connect again to see which firmware it runs.');
    }
    if (_stop) throw _cancelledFailure;
    _say('Trying again');
    var info = await _comeBack(id);
    for (var n = 0; _ending && otaRunning(info.otaState) && n < 60; n++) { // END may still wait in the badge's queue
      await _sleep(const Duration(milliseconds: 500));
      try {
        info = await link.readInfo().timeout(callLimit);
      } catch (_) {
        info = await _comeBack(id);
      }
    }
    if (_ending && otaRunning(info.otaState)) {
      throw const OtaFailure('The badge is still busy with the new firmware. Connect again later to see which firmware '
          'it runs.');
    }
    var status = OtaStatus(info.otaState, 0, 0);
    if (_beginSent && info.otaState == otaStateError) {
      try {
        status = await link.readOtaStatus().timeout(callLimit); // INFO does not say which error
      } catch (_) {
        return _recover(id, tries + 1);
      }
    }
    final error = status.state == otaStateError ? status.error : 0;
    switch (afterDrop(
        endSent: _endSent, restarts: _restarts, info: info, build: manifest.build, error: error)) {
      case AfterDrop.fail:
        _fail(status, _ending ? 'verifying' : 'sending');
      case AfterDrop.waitForRestart:
        _committed = true;
        return false;
      case AfterDrop.confirm:
        _committed = true;
        return true;
      case AfterDrop.giveUp:
        throw const OtaFailure('The connection to the badge was interrupted ${maxRestarts + 1} times. The badge keeps its '
            'current firmware. Keep your phone next to it and try again.');
      case AfterDrop.startOver:
        if (_cancelled) throw _cancelledFailure;
        _restarts++;
        _ending = false;
        return false;
    }
  }

  /// A new, encrypted link to the badge, and its INFO.
  Future<BadgeInfo> _comeBack(String id) async {
    for (var n = 1;; n++) {
      await _hangUp(); // G9
      await Future.any<void>(<Future<void>>[_sleep(const Duration(seconds: 1)), _stopped]);
      if (_stop) throw _cancelledFailure;
      _gone = false;
      try {
        final info = await Future.any<BadgeInfo?>(<Future<BadgeInfo?>>[_open(id), _stopped.then((_) => null)]);
        if (info != null) return info;
      } on PairingRefusedException catch (e) {
        throw OtaFailure('The badge no longer knows this phone ($e).');
      } catch (_) {
        if (n < comeBackTries) continue;
        throw OtaFailure(_ending
            ? 'The connection dropped while the badge was checking the new firmware, and it did not come back. '
                'Connect again to see which firmware it runs.'
            : 'The connection to the badge dropped and it did not come back. The badge keeps its current firmware.');
      }
      await _hangUp(); // ends the connecting that was cancelled
      throw _cancelledFailure;
    }
  }

  /// Never waits long for a link that may be dead.
  Future<void> _hangUp() async {
    try {
      await link.disconnect().timeout(const Duration(seconds: 3));
    } catch (_) {}
  }

  Future<BadgeInfo> _open(String id) async {
    await link.connect(id).timeout(comeBackLimit);
    if (_stop) throw _cancelledFailure; // nothing more on a link that somebody else may use by now
    await link.readSettings().timeout(callLimit); // encrypts the link again
    if (_stop) throw _cancelledFailure;
    return link.readInfo().timeout(callLimit);
  }

  /// One transfer from the first byte to the commit (G2..G5).
  Future<void> _transfer() async {
    var latest = await _ble(link.readOtaStatus(), 'starting');
    if (_endSent && latest.state == otaStateDone) {
      _committed = true;
      return;
    }
    // A transfer still runs. ABORT ends it if it is an older one of this link; another link's stays (G4), and the
    // badge drops it when it notices the end of that link.
    for (var n = 0; otaRunning(latest.state); n++) {
      if (_cancelled) throw _cancelledFailure;
      if (n == 0) await _ble(link.otaControl(<int>[otaCommandAbort]), 'starting');
      if (n == 20) throw OtaFailure('The update could not start: ${otaErrorMessage(otaErrorBusy)}.', otaErrorBusy);
      await _sleep(const Duration(milliseconds: 500));
      latest = await _ble(link.readOtaStatus(), 'starting');
    }
    if (latest.state == otaStateError) {
      await _ble(link.otaControl(<int>[otaCommandAbort]), 'starting');  // clear an old error (G3)
    }
    final sub = link.otaStatusUpdates().listen((s) => latest = s, onError: (Object _) {}); // a lost link: _check()
    try {
      // BEGIN, then wait for the erase (PREPARING -> RECEIVING, G3)
      _say('Preparing the badge');
      _beginSent = true;
      await _ble(link.otaControl(otaBeginPacket(image.length, manifest.sha256Bytes, manifest.build)), 'starting');
      latest = await _waitFor(<int>{otaStateReceiving}, const Duration(seconds: 60), 'preparing', canAbort: true);

      // DATA, at most otaWindowChunks ahead of the acknowledged bytes (G2)
      final mtu = await _ble(link.negotiateMtu(), 'starting');
      var chunk = mtu - 7;
      if (chunk > otaMaxPayload) chunk = otaMaxPayload;
      if (chunk < 1) chunk = 1;
      final window = chunk * otaWindowChunks;
      final start = _clock();
      var sent = 0;
      var lastAck = 0;
      var lastAckAt = _clock(); // or the last status read
      var progressAt = _clock();
      var lastReport = start;
      while (sent < image.length) {
        if (_cancelled) await _abort();
        _check(latest, 'sending');
        if (latest.received != lastAck) {
          lastAck = latest.received;
          lastAckAt = progressAt = _clock();
        }
        if (sent - latest.received >= window) {
          if (_clock().difference(lastAckAt) > const Duration(seconds: 3)) {
            latest = await _ble(link.readOtaStatus(), 'sending');
            _check(latest, 'sending');
            lastAckAt = _clock();
            if (latest.received == lastAck && lastAckAt.difference(progressAt) >= stallLimit) throw const _LinkLost();
          }
          await _sleep(const Duration(milliseconds: 5));
          continue;
        }
        final end = sent + chunk > image.length ? image.length : sent + chunk;
        await _ble(link.otaData(otaDataPacket(sent, image.sublist(sent, end))), 'sending byte $sent of ${image.length}');
        sent = end;
        final now = _clock();
        if (now.difference(lastReport) > const Duration(milliseconds: 250) || sent == image.length) {
          lastReport = now;
          final secs = now.difference(start).inMilliseconds / 1000.0;
          _say('Sending', latest.received, secs > 0 ? latest.received / secs : 0);
        }
      }

      // Everything acknowledged, then END and the badge's verification (G5)
      final ackBy = _clock().add(stallLimit);
      while (latest.received < image.length) {
        if (_cancelled) await _abort();
        latest = await _ble(link.readOtaStatus(), 'finishing the transfer');
        _check(latest, 'finishing the transfer');
        if (_clock().isAfter(ackBy)) throw const _LinkLost();
        if (latest.received < image.length) await _sleep(const Duration(milliseconds: 200));
      }
      if (_cancelled) await _abort();
      _endSent = _ending = true; // from here on Cancel neither aborts nor claims anything
      _say('Verifying on the badge', image.length);
      await _ble(link.otaControl(<int>[otaCommandEnd]), 'verifying');
      latest = await _waitFor(<int>{otaStateDone}, const Duration(seconds: 60), 'verifying');
      _committed = true;
    } finally {
      await sub.cancel();
    }
  }

  Future<void> _waitForRestart(String id) async {
    // The badge restarts into the new image: reconnect, check it, confirm it (G8)
    _say('Restarting the badge', image.length);
    await _hangUp();
    await _sleep(const Duration(seconds: 6));
    final by = _clock().add(const Duration(minutes: 2));
    while (true) {
      try {
        await link.connect(id).timeout(const Duration(seconds: 20));
        await link.readSettings().timeout(callLimit);   // encrypts the link again
        break;
      } catch (_) {
        if (_clock().isAfter(by)) {
          throw const OtaFailure('The badge did not come back. If the new firmware does not work it returns to '
              'the previous one by itself within 10 minutes.');
        }
        await _sleep(const Duration(seconds: 3));
      }
    }
  }

  Future<BadgeInfo> _confirm() async {
    var info = await _ble(link.readInfo(), 'checking the new firmware');
    if (info.build != manifest.build) {
      throw OtaFailure('The badge runs build ${info.build}, not ${manifest.build}: it went back to the previous '
          'firmware.');
    }
    _say('Confirming the new firmware', image.length);
    await _ble(link.otaControl(<int>[otaCommandConfirm]), 'confirming the new firmware');
    final validBy = _clock().add(const Duration(seconds: 90));
    while (info.imageState != 0) {
      if (_clock().isAfter(validBy)) {
        throw const OtaFailure('The badge did not accept the new firmware in time.');
      }
      await _sleep(const Duration(seconds: 2));
      info = await _ble(link.readInfo(), 'confirming the new firmware');
    }
    return info;
  }

  Future<OtaStatus> _waitFor(Set<int> states, Duration limit, String where, {bool canAbort = false}) async {
    final by = _clock().add(limit);
    while (true) {
      if (_cancelled && canAbort) await _abort();
      final s = await _ble(link.readOtaStatus(), where);
      if (states.contains(s.state)) return s;
      if (_gone) throw const _LinkLost();
      if (s.state == otaStateError) _fail(s, where);
      if (_clock().isAfter(by)) _fail(s, where, timeout: true);
      await _sleep(const Duration(milliseconds: 300));
    }
  }

  Future<Never> _abort() async {
    try {
      await link.otaControl(<int>[otaCommandAbort]).timeout(const Duration(seconds: 3));
    } catch (_) {}
    throw _cancelledFailure;
  }

  Never _fail(OtaStatus s, String where, {bool timeout = false}) {
    if (timeout) throw OtaFailure('The update timed out while $where.');
    throw OtaFailure('The update failed while $where: ${otaErrorMessage(s.error)}.', s.error);
  }
}
