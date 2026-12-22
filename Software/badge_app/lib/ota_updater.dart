/// Installs bundled firmware on the badge over BLE (SPEC-OTA V3, with amendments G2..G9).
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

  const OtaProgress(this.phase, this.acked, this.total, this.rate);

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

/// Runs one update. Call [cancel] to stop it before the badge commits the new image.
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

  bool _cancelled = false;
  bool _committed = false;

  /// Every BLE call during an update gets a time limit, so a dropped link ends the update instead of hanging.
  static const Duration callLimit = Duration(seconds: 8);

  Future<T> _ble<T>(Future<T> call, String what) async {
    try {
      return await call.timeout(callLimit, onTimeout: () {
        throw OtaFailure(_committed
            ? 'Lost the connection to the badge while $what.'
            : 'Lost the connection to the badge while $what. The badge keeps its current firmware.');
      });
    } on OtaFailure {
      rethrow;
    } catch (e) {
      // A platform error (for example the link dropped mid-write): say where it happened.
      throw OtaFailure('The Bluetooth link failed while $what'
          '${_committed ? '' : '; the badge keeps its current firmware'} ($e).');
    }
  }

  /// Asks the update to stop. Has no effect once the badge has committed the new image (G5).
  void cancel() => _cancelled = true;

  /// True once the badge has accepted and committed the new image (it restarts into it).
  bool get committed => _committed;

  /// Runs the update; returns the badge's INFO after it came back and confirmed the new image.
  Future<BadgeInfo> run(void Function(OtaProgress) onProgress) async {
    if (image.length != manifest.size || image.isEmpty || image.length > otaSlotSize) {
      throw const OtaFailure('The bundled firmware does not match its manifest.');
    }
    final id = link.deviceId;
    if (id == null) throw const OtaFailure('Not connected to the badge.');

    var latest = await _ble(link.readOtaStatus(), 'starting');
    if (latest.state == otaStateError) {
      await _ble(link.otaControl(<int>[otaCommandAbort]), 'starting');  // clear an old error (G3)
    }
    final sub = link.otaStatusUpdates().listen((s) => latest = s);
    try {
      // BEGIN, then wait for the erase (PREPARING -> RECEIVING, G3)
      onProgress(OtaProgress('Preparing the badge', 0, image.length, 0));
      await _ble(link.otaControl(otaBeginPacket(image.length, manifest.sha256Bytes, manifest.build)), 'starting');
      latest = await _waitFor(<int>{otaStateReceiving}, const Duration(seconds: 60), 'preparing');

      // DATA, at most otaWindowChunks ahead of the acknowledged bytes (G2)
      final mtu = await _ble(link.negotiateMtu(), 'starting');
      var chunk = mtu - 7;
      if (chunk > otaMaxPayload) chunk = otaMaxPayload;
      if (chunk < 1) chunk = 1;
      final window = chunk * otaWindowChunks;
      final start = _clock();
      var sent = 0;
      var lastAck = 0;
      var lastAckAt = _clock();
      var lastReport = start;
      while (sent < image.length) {
        if (_cancelled) await _abort();
        if (latest.state == otaStateError) _fail(latest, 'sending');
        if (latest.received != lastAck) {
          lastAck = latest.received;
          lastAckAt = _clock();
        }
        if (sent - latest.received >= window) {
          if (_clock().difference(lastAckAt) > const Duration(seconds: 3)) {
            latest = await _ble(link.readOtaStatus(), 'sending');
            if (latest.state == otaStateError) _fail(latest, 'sending');
            lastAckAt = _clock();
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
          onProgress(OtaProgress('Sending', latest.received, image.length, secs > 0 ? latest.received / secs : 0));
        }
      }

      // Everything acknowledged, then END and the badge's verification (G5)
      final ackBy = _clock().add(const Duration(seconds: 20));
      while (latest.received < image.length) {
        if (_cancelled) await _abort();
        latest = await _ble(link.readOtaStatus(), 'finishing the transfer');
        if (latest.state == otaStateError) _fail(latest, 'finishing the transfer');
        if (_clock().isAfter(ackBy)) _fail(latest, 'finishing the transfer', timeout: true);
        if (latest.received < image.length) await _sleep(const Duration(milliseconds: 200));
      }
      if (_cancelled) await _abort();
      onProgress(OtaProgress('Verifying on the badge', image.length, image.length, 0));
      await _ble(link.otaControl(<int>[otaCommandEnd]), 'verifying');
      latest = await _waitFor(<int>{otaStateDone}, const Duration(seconds: 60), 'verifying');
      _committed = true;
    } finally {
      await sub.cancel();
    }

    // The badge restarts into the new image: reconnect, check it, confirm it (G8)
    onProgress(OtaProgress('Restarting the badge', image.length, image.length, 0));
    try {
      await link.disconnect();
    } catch (_) {}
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
    var info = await _ble(link.readInfo(), 'checking the new firmware');
    if (info.build != manifest.build) {
      throw OtaFailure('The badge runs build ${info.build}, not ${manifest.build}: it went back to the previous '
          'firmware.');
    }
    onProgress(OtaProgress('Confirming the new firmware', image.length, image.length, 0));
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

  Future<OtaStatus> _waitFor(Set<int> states, Duration limit, String where) async {
    final by = _clock().add(limit);
    while (true) {
      if (_cancelled && !_committed) await _abort();
      final s = await _ble(link.readOtaStatus(), where);
      if (states.contains(s.state)) return s;
      if (s.state == otaStateError) _fail(s, where);
      if (_clock().isAfter(by)) _fail(s, where, timeout: true);
      await _sleep(const Duration(milliseconds: 300));
    }
  }

  Future<Never> _abort() async {
    try {
      await link.otaControl(<int>[otaCommandAbort]).timeout(const Duration(seconds: 3));
    } catch (_) {}
    throw const OtaFailure('Update cancelled. The badge keeps its current firmware.');
  }

  Never _fail(OtaStatus s, String where, {bool timeout = false}) {
    if (timeout) throw OtaFailure('The update timed out while $where.');
    throw OtaFailure('The update failed while $where: ${otaErrorMessage(s.error)}.', s.error);
  }
}
