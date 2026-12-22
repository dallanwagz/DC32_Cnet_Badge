/// The phone's Bluetooth permission and system pages (SPEC-APP SR5, SR7..SR10).
library;

import 'package:flutter/foundation.dart';
import 'package:flutter/services.dart';

import 'store.dart';

/// What the person can do about a missing permission.
enum AccessStep {
  /// The system's question has not been answered yet.
  ask,

  /// Refused once; the system lets the app ask again.
  askAgain,

  /// Refused for good, or an iPhone: only the phone's settings can change it.
  settings,

  granted,
}

/// The phone's answer about the permission.
class AccessReport {
  const AccessReport({required this.granted, required this.explain, this.legacy = false, this.elapsed = Duration.zero});

  final bool granted;

  /// The system wants the app to explain itself before asking again: the person refused once.
  final bool explain;

  /// Android 11 or older, which calls Bluetooth scanning "location".
  final bool legacy;

  /// How long a request took to answer.
  final Duration elapsed;
}

/// The platform's side, so that tests need no phone.
abstract interface class PhonePort {
  /// Android asks through the app and can switch Bluetooth on; an iPhone does neither.
  bool get isAndroid;

  Future<AccessReport> permission();

  /// Opens the system's question and answers when it is closed.
  Future<AccessReport> request();
  Future<void> openAppSettings();
  Future<void> turnOnBluetooth();
  Future<void> openLocationSettings();

  /// Where the phone connects to the badge for music. Android only: iOS has no public way to open that page (AC4).
  Future<void> openBluetoothSettings();

  /// The app let the badge go and may be stopped (SRA1).
  Future<void> backgroundDone();
}

class ChannelPhonePort implements PhonePort {
  const ChannelPhonePort();

  static const MethodChannel _channel = MethodChannel('fony_bitman/phone');

  @override
  bool get isAndroid => defaultTargetPlatform == TargetPlatform.android;

  Future<AccessReport> _report(String method) async {
    final r = (await _channel.invokeMapMethod<String, Object?>(method))!;
    return AccessReport(
      granted: r['granted']! as bool,
      explain: r['explain']! as bool,
      legacy: r['legacy']! as bool,
      elapsed: Duration(milliseconds: r['elapsedMs']! as int),
    );
  }

  @override
  Future<AccessReport> permission() => _report('permission');

  @override
  Future<AccessReport> request() => _report('request');

  @override
  Future<void> openAppSettings() => _channel.invokeMethod<void>('openAppSettings');

  @override
  Future<void> turnOnBluetooth() => _channel.invokeMethod<void>('turnOnBluetooth');

  @override
  Future<void> openLocationSettings() => _channel.invokeMethod<void>('openLocationSettings');

  @override
  Future<void> openBluetoothSettings() => _channel.invokeMethod<void>('openBluetoothSettings');

  @override
  Future<void> backgroundDone() async {
    if (!isAndroid) await _channel.invokeMethod<void>('backgroundDone');
  }
}

/// Turns the phone's answers into the next step (SR9).
class PhoneAccess {
  PhoneAccess(this.port, this._store);

  final PhonePort port;
  final KeyValueStore _store;

  static const String _refusedKey = 'access-refused';

  /// A request answered faster than this showed no question.
  static const Duration instant = Duration(milliseconds: 400);

  int _silent = 0;
  bool _asking = false;
  bool _legacy = false;

  /// Android 11 or older: the permission is called location.
  bool get legacy => _legacy;

  Future<AccessStep> step() async {
    if (!port.isAndroid) return AccessStep.settings;
    try {
      return await _judge(await port.permission(), asked: false);
    } catch (_) {
      return AccessStep.settings;
    }
  }

  /// Asks the person. One question at a time (SRA7).
  Future<AccessStep> ask() async {
    if (_asking || !port.isAndroid) return step();
    _asking = true;
    try {
      return await _judge(await port.request(), asked: true);
    } catch (_) {
      return step();
    } finally {
      _asking = false;
    }
  }

  Future<AccessStep> _judge(AccessReport r, {required bool asked}) async {
    _legacy = r.legacy;
    if (r.granted) {
      _silent = 0;
      await _store.write(_refusedKey, null);
      return AccessStep.granted;
    }
    if (r.explain) {
      _silent = 0;
      await _store.write(_refusedKey, '1');
      return AccessStep.askAgain;
    }
    if (asked) {
      _silent++;
      if (r.elapsed < instant || _silent >= 2) await _store.write(_refusedKey, '1');
    }
    return await _store.read(_refusedKey) == null ? AccessStep.ask : AccessStep.settings;
  }
}
