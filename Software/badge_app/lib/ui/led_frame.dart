/// One picture of the badge's LEDs, and where pictures come from (SPEC-APP L1, L2). Pure Dart.
library;

/// Number of logical pixels; both sticks on the badge show the same eight.
const int ledCount = 8;

/// Eight pixels in hardware order: index 0 is the top one (L1).
class MeterFrame {
  /// 0xRRGGBB values.
  final List<int> pixels;

  MeterFrame(List<int> pixels)
      : assert(pixels.length == ledCount),
        pixels = List<int>.unmodifiable(pixels);

  /// True when [other] holds the same pixels.
  bool shows(List<int> other) {
    for (var i = 0; i < ledCount; i++) {
      if (pixels[i] != other[i]) return false;
    }
    return true;
  }

  static final MeterFrame off = MeterFrame(List<int>.filled(ledCount, 0));

  static int r(int c) => (c >> 16) & 0xFF;
  static int g(int c) => (c >> 8) & 0xFF;
  static int b(int c) => c & 0xFF;

  @override
  bool operator ==(Object other) => other is MeterFrame && shows(other.pixels);

  @override
  int get hashCode => Object.hashAll(pixels);

  @override
  String toString() => pixels.map((p) => p.toRadixString(16).padLeft(6, '0')).join(' ');
}

/// Where the LED meter gets its frames: the Dart preview today, the badge's own frames later (L2).
abstract interface class LedFrameSource {
  /// The frame at [ms] on the caller's clock.
  MeterFrame frameAt(int ms);
}
