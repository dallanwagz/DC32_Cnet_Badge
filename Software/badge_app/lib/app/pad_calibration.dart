/// Guided touch pad calibration for one pad (SPEC-APP U8, M3). Pure Dart.
library;

import 'dart:math' as math;

import '../protocol.dart';

enum CalibrationStep { rest, touch, done, unclear }

/// Feed it raw readings; it walks from "hands off" through "touch the pad" to a threshold.
class PadCalibration {
  PadCalibration({required this.hysteresis});

  final int hysteresis;

  static const int restReadings = 10;
  static const int touchReadings = 3;

  final List<int> _window = <int>[];
  CalibrationStep _step = CalibrationStep.rest;
  int _resting = 0;
  int _threshold = 0;

  CalibrationStep get step => _step;
  int get resting => _resting;

  /// Valid when [step] is [CalibrationStep.done].
  int get threshold => _threshold;

  static int _median(List<int> v) => (List<int>.of(v)..sort())[(v.length - 1) ~/ 2];

  void add(int raw) {
    switch (_step) {
      case CalibrationStep.rest:
        _window.add(raw);
        if (_window.length < restReadings) return;
        _resting = _median(_window);
        _window.clear();
        _step = CalibrationStep.touch;
      case CalibrationStep.touch:
        if (raw > _resting - math.max(4, _resting ~/ 5)) {
          _window.clear();
          return;
        }
        _window.add(raw);
        if (_window.length < touchReadings) return;
        final touched = _median(_window);
        const limits = SettingsLimits.touchThreshold;
        _threshold = ((_resting + touched) ~/ 2).clamp(limits.min, limits.max);
        _step = touched < _threshold && _resting > _threshold + hysteresis
            ? CalibrationStep.done
            : CalibrationStep.unclear;
      case CalibrationStep.done || CalibrationStep.unclear:
        break;
    }
  }
}
