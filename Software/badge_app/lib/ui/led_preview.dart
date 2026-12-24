/// A deterministic preview of the badge's LED modes and idle animations (SPEC-APP L3..L7). Pure Dart.
///
/// It follows the firmware renderer's rules (SPEC.md R12..R16, SPEC-IDLE.md D8 with E3..E10, SPEC-V3.md H1..H10) closely enough to look
/// right, with simulated music in place of the badge's audio.
library;

import 'dart:math' as math;

import '../protocol.dart';
import 'led_frame.dart';

/// What the preview shows.
enum PreviewKind { music, idle }

/// The colour wheel of the badge (SPEC.md R7).
int wheel(int pos) {
  var p = 255 - (pos & 0xFF);
  if (p < 85) return _rgb(255 - p * 3, 0, p * 3);
  if (p < 170) {
    p -= 85;
    return _rgb(0, p * 3, 255 - p * 3);
  }
  p -= 170;
  return _rgb(p * 3, 255 - p * 3, 0);
}

int _rgb(int r, int g, int b) => r << 16 | g << 8 | b;

int _scale(int c, int a, int b) =>
    _rgb(MeterFrame.r(c) * a ~/ b, MeterFrame.g(c) * a ~/ b, MeterFrame.b(c) * a ~/ b);

int _max(int a, int b) => _rgb(math.max(MeterFrame.r(a), MeterFrame.r(b)), math.max(MeterFrame.g(a), MeterFrame.g(b)),
    math.max(MeterFrame.b(a), MeterFrame.b(b)));

/// The power cap: r + g + b <= 255 (SPEC.md R1, A5).
int _limit(int c) {
  final sum = MeterFrame.r(c) + MeterFrame.g(c) + MeterFrame.b(c);
  return sum > 255 ? _scale(c, 255, sum) : c;
}

/// The palette [stops] (one to four) along a line, first at 0 and last at 255 (SPEC-V3 H2).
int paletteLine(List<int> stops, int pos) {
  final x = (pos & 0xFF) * (stops.length - 1);
  final k = x ~/ 255, f = x % 255;
  return _blend(stops[k], stops[f == 0 ? k : k + 1], f, 255);
}

/// The same around a loop: the last stop blends back into the first.
int paletteLoop(List<int> stops, int pos) {
  final x = (pos & 0xFF) * stops.length;
  final k = x ~/ 256;
  return _blend(stops[k], stops[(k + 1) % stops.length], x % 256, 256);
}

int _blend(int a, int b, int f, int whole) {
  int mix(int x, int y) => (x * (whole - f) + y * f) ~/ whole;
  return _limit(_rgb(mix(MeterFrame.r(a), MeterFrame.r(b)), mix(MeterFrame.g(a), MeterFrame.g(b)),
      mix(MeterFrame.b(a), MeterFrame.b(b))));
}

/// Pretend music at 120 beats per minute (L5): a pure function of time.
abstract final class SimulatedMusic {
  static const int beatMs = 500;

  /// Kick strength of the eight beats of a phrase; the soft ones only count when the beat detector is sensitive.
  static const List<double> _kicks = <double>[1, .5, .85, .6, .95, .45, .8, .7];

  static double _kick(int ms) => _kicks[(ms ~/ beatMs) % _kicks.length] * math.exp(-(ms % beatMs) / 130);

  /// Loudness, 0..1 of the bar.
  static double level(int ms) {
    final t = ms / 1000;
    final body = 0.36 + 0.12 * math.sin(t * 1.9) + 0.07 * math.sin(t * 7.3);
    return (body + 0.5 * _kick(ms)).clamp(0.0, 1.0);
  }

  /// Bass peak, 0..1.
  static double bass(int ms) => 0.16 + 0.7 * _kick(ms);

  /// Loudness of spectrum band 0 (bass) to 7 (treble), 0..1: the kick below, a moving tune in the middle and a
  /// hi-hat between the beats on top.
  static double band(int i, int ms) {
    final t = ms / 1000;
    if (i < 3) return (0.2 + (0.8 - 0.2 * i) * _kick(ms)).clamp(0.0, 1.0);
    if (i < 6) return (0.45 + 0.35 * math.sin(t * (2.3 + 0.9 * i) + i)).clamp(0.0, 1.0);
    return (0.12 + 0.6 * math.exp(-((ms + beatMs ~/ 2) % beatMs) / 70)).clamp(0.0, 1.0);
  }
}

class _Comet {
  _Comet(this.hue);

  final int hue;
  double pos = 0;
}

/// The preview (L3). Change [settings] and [kind] at any time; the next frame shows it.
class PreviewLedSource implements LedFrameSource {
  PreviewLedSource({required this.settings, this.kind = PreviewKind.music, int warmUpMs = 1500}) {
    for (var i = 0; i < warmUpMs ~/ stepMs; i++) {
      _step();
    }
  }

  static const int stepMs = 10;
  static const int maxCatchUpMs = 1000;
  static const int _pulseMs = 350;
  static const int _flashMs = 150;

  BadgeSettings settings;
  PreviewKind kind;

  int? _last;

  // Shared music state (R12..R16)
  int _now = 0;
  double _level = 0; // pixels, 0..8
  int _peak = -1;
  int _peakFrom = -1;
  int _held = 0;
  int _classicTimer = 0;
  double _hue = 0;
  double _beatAvg = 0;
  final List<double> _bands = List<double>.filled(ledCount, 0); // SPEC.md M2, 0..1
  double _pulse = 0; // M4, 0..1
  int _hueStep = 0;
  int _sinceBeat = 1 << 20;
  int _flash = 0; // SPEC-V3 H9, ms left
  final List<_Comet> _comets = <_Comet>[];
  int _rng = 0x2F6E2B1;
  late int _classicHue = _byte();

  // Idle state (E1..E10)
  int _idleMs = 0;
  int _idleRem = 0;
  int _cycleMs = 0;
  int _idleRng = 0x9E3779B;
  final List<int> _twinkleStart = List<int>.filled(ledCount, -1 << 30);
  final List<int> _twinkleHue = List<int>.filled(ledCount, 0);
  final List<int> _heat = List<int>.filled(ledCount, 64);
  final List<(int, int)> _idleComets = <(int, int)>[]; // born, hue

  static int _xorshift(int x) {
    x ^= (x << 13) & 0xFFFFFFFF;
    x ^= x >> 17;
    x ^= (x << 5) & 0xFFFFFFFF;
    return x;
  }

  int _byte() => (_rng = _xorshift(_rng)) & 0xFF;
  int _idleByte() => (_idleRng = _xorshift(_idleRng)) & 0xFF;

  /// The idle animation shown now, 0..7, also while cycling.
  int get shownIdle => settings.idleAnim >= idleCycleAll
      ? (_cycleMs ~/ (math.max(1, settings.idleCycleMin) * 60000)) % idleAnimationNames.length
      : math.max(0, settings.idleAnim);

  @override
  MeterFrame frameAt(int ms) {
    var last = _last ?? ms;
    if (ms - last > maxCatchUpMs) last = ms - maxCatchUpMs;
    while (last + stepMs <= ms) {
      _step();
      last += stepMs;
    }
    _last = last;
    return _draw();
  }

  void _step() {
    const dt = stepMs;
    _now += dt;
    final s = settings;

    // R12, A2: the bar jumps up and falls back; the peak dot waits, then drops
    final target = SimulatedMusic.level(_now) * ledCount;
    _level = target >= _level ? target : math.max(target, _level - s.fallPxPerS * dt / 1000);
    final top = _level > 0 ? (_level - 1 / 256).floor() : -1;
    if (top >= _peak) {
      _peak = _peakFrom = top;
      _held = 0;
    } else {
      _held += dt;
      final hold = s.peakHold10ms * 10;
      if (_held >= hold) _peak = math.min(_peak, math.max(-1, _peakFrom - 1 - (_held - hold) ~/ 80));
    }

    // R14, R15
    _classicTimer += dt;
    final period = math.max(1, s.classicColor100ms * 100);
    if (_classicTimer >= period) {
      _classicTimer %= period;
      _classicHue = _byte();
    }
    _hue = (_hue + (64 + 192 * _level / ledCount) * dt / 1000) % 256;

    // R16: a beat is a bass peak well above its average
    final bass = SimulatedMusic.bass(_now);
    _sinceBeat += dt;
    final beat = bass > _beatAvg * s.beatRatioX10 / 10 && _sinceBeat >= 150;
    _beatAvg += (bass - _beatAvg) * dt / 1000;
    for (final c in _comets) {
      c.pos += s.cometPxPerS * dt / 1000;
    }
    _comets.removeWhere((c) => c.pos - 3 > ledCount - 1);
    // SPEC.md M2, M4: the bands rise at once and fall like the bar; the pulse fades after each beat
    for (var i = 0; i < ledCount; i++) {
      _bands[i] = math.max(SimulatedMusic.band(i, _now), _bands[i] - s.fallPxPerS / ledCount * dt / 1000);
    }
    _flash = beat ? _flashMs : math.max(0, _flash - dt);
    _pulse = beat ? 1 : math.max(0, _pulse - dt / _pulseMs);
    if (beat) {
      _hueStep = (_hueStep + 43) & 0xFF;
      _sinceBeat = 0;
      if (_comets.length >= 4) _comets.removeAt(0);
      _comets.add(_Comet(_byte()));
    }

    // E2: the speed-scaled idle clock and its events, in time order
    final u = _idleRem + dt * math.max<int>(1, s.idleSpeedX10);
    final from = _idleMs;
    _idleMs += u ~/ 10;
    _idleRem = u % 10;
    for (var t = from + 1; t <= _idleMs; t++) {
      if (t % 120 == 0) {
        final px = _idleByte() % ledCount;
        _twinkleHue[px] = _idleByte();
        _twinkleStart[px] = t;
      }
      if (t % 60 == 0) {
        for (var i = 0; i < ledCount; i++) {
          _heat[i] = (_heat[i] + 64 + _idleByte() % 192) ~/ 2;
        }
      }
      if (t % 700 == 0) {
        _idleComets.removeWhere((c) => t - c.$1 >= 1100);
        if (_idleComets.length >= 4) _idleComets.removeAt(0);
        _idleComets.add((t, _idleByte()));
      }
    }
    if (s.idleAnim >= idleCycleAll) {
      if (kind == PreviewKind.idle) _cycleMs += dt;
    } else {
      _cycleMs = 0;
    }
  }

  /// Draws bottom-up like the renderer, then flips to hardware order and applies the brightness.
  /// Works in two reused buffers; a new frame is made only when the picture changed (L8).
  MeterFrame _draw() {
    final out = _logical..fillRange(0, ledCount, 0);
    _stops = settings.activePalette;
    if (kind == PreviewKind.music) {
      _drawMusic(out);
      _drawFlash(out);
    } else {
      _drawIdle(out);
      for (var i = 0; i < ledCount; i++) {
        out[i] = _scale(out[i], settings.idleBrightness.clamp(0, 255), 255);
      }
    }
    final bright = settings.brightness.clamp(0, 255);
    for (var i = 0; i < ledCount; i++) {
      _hardware[ledCount - 1 - i] = _scale(_limit(out[i]), bright, 255);
    }
    return _shown.shows(_hardware) ? _shown : _shown = MeterFrame(_hardware);
  }

  final List<int> _logical = List<int>.filled(ledCount, 0);
  final List<int> _hardware = List<int>.filled(ledCount, 0);
  MeterFrame _shown = MeterFrame.off;

  /// The palette in use; empty = the badge's own colours.
  List<int> _stops = const <int>[];

  /// Any colour that goes round: the wheel, or the palette as a loop (SPEC-V3 H4).
  int _hueColor(int pos) => _stops.isEmpty ? wheel(pos) : paletteLoop(_stops, pos);

  /// Color wipe: the k-th colour. One colour alternates with black.
  int _wipeColor(int k) {
    if (_stops.isEmpty) return wheel(85 * k + 21);
    return _stops.length == 1 && k.isOdd ? 0 : _limit(_stops[k % _stops.length]);
  }

  /// SPEC-V3 H9, H10: white on the beat at the top, at both ends for Mirror; not in Comets and Bass pulse.
  void _drawFlash(List<int> out) {
    if (!settings.beatFlash || _flash == 0 || settings.mode == 3 || settings.mode == 5) return;
    int mix(int c) => (c * (_flashMs - _flash) + 85 * _flash) ~/ _flashMs;
    for (final i in <int>[ledCount - 1, if (settings.mode == 6) 0]) {
      out[i] = _rgb(mix(MeterFrame.r(out[i])), mix(MeterFrame.g(out[i])), mix(MeterFrame.b(out[i])));
    }
  }

  void _drawMusic(List<int> out) {
    switch (settings.mode) {
      case 1: // Classic
        final n = _level.round();
        for (var i = 0; i < n && i < ledCount; i++) {
          out[i] = _hueColor(_classicHue);
        }
      case 2: // Rainbow
        final b = (_level * 255 / ledCount).round();
        for (var i = 0; i < ledCount; i++) {
          out[i] = _scale(_hueColor(_hue.floor() + i * 32), b, 255);
        }
      case 3: // Comets
        for (final c in _comets) {
          _comet(out, c.pos.floor(), _hueColor(c.hue));
        }
      case 4: // Spectrum (M3)
        for (var i = 0; i < ledCount; i++) {
          final f = (_bands[i] * 256).floor();
          final w = math.max(0, f - 192);
          final c = _stops.isEmpty ? wheel(24 * i) : paletteLine(_stops, i * 255 ~/ 7);
          int mix(int ch) => (ch * (128 - w) + 85 * w) ~/ 128;
          out[i] = _scale(_rgb(mix(MeterFrame.r(c)), mix(MeterFrame.g(c)), mix(MeterFrame.b(c))), f * f, 65536);
        }
      case 5: // Bass pulse (M5)
        final e = math.max(_pulse, math.max(_bands[0], _bands[1]) / 2);
        final treble = math.max(_bands[5], math.max(_bands[6], _bands[7]));
        out.fillRange(0, ledCount,
            _scale(_hueColor(_hueStep + (treble * 32).floor()), 12 + (244 * e * e).floor(), 256));
      case 6: // Mirror (M6)
        final h = math.max(_bands[0], math.max(_bands[1], _bands[2])) * 1024;
        final tint = (math.max(_bands[3], _bands[4]) * 40).floor();
        final sparkle = math.max(_bands[6], _bands[7]);
        for (var j = 0; j < ledCount ~/ 2; j++) {
          final cover = math.min(256, h.floor() - 256 * j);
          final c = cover > 0
              ? _scale(_hueColor(_now ~/ 50 + j * 20 + tint), cover, 256)
              : _rgb((32 * sparkle).floor(), (32 * sparkle).floor(), (48 * sparkle).floor());
          out[ledCount ~/ 2 - 1 - j] = c;
          out[ledCount ~/ 2 + j] = c;
        }
      default: // Gradient
        final n = _level.floor();
        for (var i = 0; i < ledCount && i <= n; i++) {
          final r = i * 255 ~/ 7;
          final c = _stops.isEmpty ? _rgb(r, 255 - r, 0) : paletteLine(_stops, r);
          out[i] = i < n ? c : _scale(c, ((_level - n) * 255).floor(), 255);
        }
        final top = _level > 0 ? (_level - 1 / 256).floor() : -1;
        if (_peak > top && _peak < ledCount) out[_peak] = _rgb(85, 85, 85);
    }
  }

  static void _comet(List<int> out, int head, int color) {
    for (var j = 0; j < 4; j++) {
      final i = head - j;
      if (i >= 0 && i < ledCount) out[i] = _max(out[i], _scale(color, 1, 1 << j));
    }
  }

  void _drawIdle(List<int> out) {
    final t = _idleMs;
    switch (shownIdle) {
      case 0: // Rainbow
        for (var i = 0; i < ledCount; i++) {
          out[i] = _hueColor(t ~/ 16 + i * 32);
        }
      case 1: // Theater chase
        final step = (t ~/ 150) % 3;
        for (var i = 0; i < ledCount; i++) {
          if ((i + step) % 3 == 0) out[i] = _hueColor(t ~/ 64);
        }
      case 2: // Color wipe
        final q = t ~/ 150;
        final k = q ~/ 8;
        for (var i = 0; i < ledCount; i++) {
          if (i <= q % 8) {
            out[i] = _wipeColor(k);
          } else if (k > 0) {
            out[i] = _wipeColor(k - 1);
          }
        }
      case 3: // Scanner
        final p = t % 1600;
        final head = (7 * math.min(p, 1600 - p) + 400) ~/ 800;
        final dir = p <= 800 ? 1 : -1;
        final c = _hueColor(t ~/ 40);
        out[head] = c;
        for (final (back, div) in const <(int, int)>[(1, 4), (2, 16)]) {
          final i = head - back * dir;
          if (i >= 0 && i < ledCount) out[i] = _scale(c, 1, div);
        }
      case 4: // Twinkle
        for (var i = 0; i < ledCount; i++) {
          final age = t - _twinkleStart[i];
          if (age < 300) {
            out[i] = _scale(_hueColor(_twinkleHue[i]), age, 300);
          } else if (age < 900) {
            out[i] = _scale(_hueColor(_twinkleHue[i]), 900 - age, 600);
          }
        }
      case 5: // Fire
        for (var i = 0; i < ledCount; i++) {
          final h = _heat[i];
          out[i] = _stops.isEmpty
              ? _limit(_rgb(h, h * h ~/ 512, 0))
              : _scale(paletteLine(_stops, (h - 64) * 255 ~/ 191), h, 255);
        }
      case 6: // Breathe
        final p = t % 3000;
        final k = 16 + (239 * math.min(p, 3000 - p) + 750) ~/ 1500;
        for (var i = 0; i < ledCount; i++) {
          out[i] = _scale(_hueColor(t ~/ 64), k, 255);
        }
      default: // Comets
        for (final (born, hue) in _idleComets) {
          _comet(out, (t - born) ~/ 100, _hueColor(hue));
        }
    }
  }
}
