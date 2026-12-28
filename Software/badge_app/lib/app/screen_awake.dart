/// Keeps the phone's screen on during a firmware update (SPEC-APP N9).
library;

import 'package:wakelock_plus/wakelock_plus.dart';

abstract interface class ScreenAwake {
  Future<void> hold();
  Future<void> release();
}

class PhoneScreenAwake implements ScreenAwake {
  const PhoneScreenAwake();

  @override
  Future<void> hold() => WakelockPlus.enable();

  @override
  Future<void> release() => WakelockPlus.disable();
}
