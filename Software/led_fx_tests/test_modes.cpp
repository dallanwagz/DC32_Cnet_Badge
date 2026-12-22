// Host tests for the band modes (SPEC.md M1..M9).
#include "led_fx.h"
#include <stdio.h>
#include <string.h>

using namespace ledfx;

static int gPass = 0, gFail = 0;
static const char *gTest = "";
#define CHECK(c, msg) \
  do { if (c) ++gPass; else { ++gFail; printf("FAIL %s line %d: %s\n", gTest, __LINE__, msg); } } while (0)

static Inputs playing(uint32_t t) {
  Inputs in;
  in.nowMs = t;
  in.peak = 0;
  in.bassPeak = 0;
  in.connected = true;
  in.playing = true;
  in.muted = false;
  in.volume = 64;
  return in;
}
static bool is(Rgb c, int r, int g, int b) { return c.r == r && c.g == g && c.b == b; }
static bool same(const Rgb *a, const Rgb *b) { return memcmp(a, b, sizeof(Rgb) * NUM_LEDS) == 0; }

static void testInterface() {
  gTest = "M1";
  CHECK(MODE_SPECTRUM == 4 && MODE_PULSE == 5 && MODE_MIRROR == 6 && MODE_COUNT == 7, "mode numbers");
  CHECK(MODE_GRADIENT == 0 && MODE_CLASSIC == 1 && MODE_RAINBOW == 2 && MODE_COMET == 3, "old numbers kept");
  for (int m = -1; m <= 8; ++m) CHECK(modeUsesBands(m) == (m >= 4 && m <= 6), "modeUsesBands");
  Inputs in;
  bool zero = true;
  for (int i = 0; i < NUM_LEDS; ++i) if (in.bands[i] != 0) zero = false;
  CHECK(zero, "bands default to 0");
}

static void testSpectrum() {
  gTest = "M2 M3 SPECTRUM";
  Renderer r(1);
  r.setMode(MODE_SPECTRUM);
  Rgb out[NUM_LEDS];
  Inputs in = playing(0);
  r.render(in, out);
  for (int i = 0; i < NUM_LEDS; ++i) CHECK(is(out[i], 0, 0, 0), "no bands, dark");
  // One band at a time lights only its own pixel
  for (int b = 0; b < NUM_LEDS; ++b) {
    Renderer q(1);
    q.setMode(MODE_SPECTRUM);
    Inputs one = playing(0);
    one.bands[b] = 255;
    q.render(one, out);
    for (int i = 0; i < NUM_LEDS; ++i) CHECK((out[i].r + out[i].g + out[i].b > 0) == (i == b), "pixel i is band i");
  }
  // Full: f = 256, w = 64: half way to (85,85,85). wheel(0) = red
  in.bands[0] = 255;
  in.bands[7] = 128;    // T = 128 * 2048 / 255 = 1028, f = 128, no white, g = 64; wheel(168) = (0,6,249)
  r.render(in, out);
  CHECK(is(out[0], 170, 42, 42), "full bass is hot red");
  CHECK(is(wheel(168), 0, 6, 249), "wheel(168)");
  CHECK(is(out[7], 0, 1, 62), "half treble is blue at a quarter");
  // Fall: 25 px/s = 6400/s; 100 ms -> 2048 - 640 = 1408, f = 176, g = 121: 255 * 121 / 256 = 120
  in.nowMs = 100;
  in.bands[0] = 0;
  in.bands[7] = 0;
  r.render(in, out);
  CHECK(is(out[0], 120, 0, 0), "falls at fallPxPerS");
  Config c = defaultConfig();
  c.fallPxPerS = 100;
  r.setConfig(c);
  in.nowMs = 200;       // 1408 - 2560 < 0
  r.render(in, out);
  CHECK(is(out[0], 0, 0, 0), "the fall-speed setting applies");
}

static void testPulse() {
  gTest = "M4 M5 PULSE";
  Renderer r(1);
  r.setMode(MODE_PULSE);
  Rgb out[NUM_LEDS];
  Inputs in = playing(0);
  r.render(in, out);
  CHECK(is(out[0], 255 * 12 / 256, 0, 0), "resting glow, k = 12, red");
  in.nowMs = 20;
  in.bassPeak = 20000;  // a beat: P = 2048, k = 256, hueStep = 43
  r.render(in, out);
  Rgb w = wheel(43);
  CHECK(is(out[0], w.r, w.g, w.b), "beat: full brightness, next hue");
  bool all = true;
  for (int i = 1; i < NUM_LEDS; ++i) if (!is(out[i], out[0].r, out[0].g, out[0].b)) all = false;
  CHECK(all, "all pixels the same");
  in.bassPeak = 0;
  in.nowMs = 195;       // 175 ms: P = 2048 - 1024 = 1024; e*e/2048 = 512; k = 12 + 61 = 73
  r.render(in, out);
  CHECK(is(out[3], w.r * 73 / 256, w.g * 73 / 256, w.b * 73 / 256), "half way down the pulse");
  in.nowMs = 400;
  r.render(in, out);
  CHECK(is(out[3], w.r * 12 / 256, w.g * 12 / 256, w.b * 12 / 256), "back to the glow after 350 ms");
  in.bands[1] = 255;    // bass 2048 / 2 = 1024: k = 73 without a beat; treble 2048 adds 32 to the hue
  in.bands[6] = 255;
  r.render(in, out);
  w = wheel(43 + 32);
  CHECK(is(out[5], w.r * 73 / 256, w.g * 73 / 256, w.b * 73 / 256), "band bass glows, treble shifts the hue");
}

static void testMirror() {
  gTest = "M6 MIRROR";
  Renderer r(1);
  r.setMode(MODE_MIRROR);
  Rgb out[NUM_LEDS];
  Inputs in = playing(0);
  in.bands[7] = 255;
  r.render(in, out);
  for (int i = 0; i < NUM_LEDS; ++i) CHECK(is(out[i], 32, 32, 48), "treble alone glitters everywhere");
  in.bands[2] = 160;    // B = 160 * 2048 / 255 = 1285, H = 642: covers 256, 256, 130, none
  r.render(in, out);
  Rgb a = wheel(0), b = wheel(20), c = wheel(40);
  CHECK(is(out[3], a.r, a.g, a.b) && is(out[4], a.r, a.g, a.b), "centre pair full");
  CHECK(is(out[2], b.r, b.g, b.b) && is(out[5], b.r, b.g, b.b), "second pair full");
  CHECK(is(out[1], c.r * 130 / 256, c.g * 130 / 256, c.b * 130 / 256) && is(out[6], out[1].r, out[1].g, out[1].b),
        "third pair partial");
  CHECK(is(out[0], 32, 32, 48) && is(out[7], 32, 32, 48), "outer pair is glitter");
  in.bands[2] = 255;
  in.bands[3] = 255;    // + 40 hue
  in.nowMs = 500;       // drift 10
  r.render(in, out);
  a = wheel(50);
  b = wheel(110);
  CHECK(is(out[3], a.r, a.g, a.b) && is(out[0], b.r, b.g, b.b), "drift and mid-band tint, full height");
}

static void testHiddenState() {
  gTest = "M4 hidden state";
  // The state advances in every mode, so switching modes shows the same as having been there all along (R5)
  for (int m = MODE_SPECTRUM; m <= MODE_MIRROR; ++m) {
    Renderer a(9), b(9);
    a.setMode(m);
    b.setMode(MODE_CLASSIC);
    Rgb oa[NUM_LEDS], ob[NUM_LEDS];
    for (uint32_t t = 0; t < 900; t += 20) {
      Inputs in = playing(t);
      in.bassPeak = (t / 200) % 2 ? 15000 : 0;
      for (int i = 0; i < NUM_LEDS; ++i) in.bands[i] = (uint8_t)(t * (uint32_t)(i + 3));
      if (t == 880) b.setMode(m);
      a.render(in, oa);
      b.render(in, ob);
    }
    CHECK(same(oa, ob), "hidden state advances");
  }
}

static void testPowerCapAndDeterminism() {
  gTest = "M7 R1 R3 R4";
  uint32_t rng = 77;
#define NEXT() (rng ^= rng << 13, rng ^= rng >> 17, rng ^= rng << 5, rng)
  bool cap = true, det = true, wrap = true;
  for (int m = 0; m < MODE_COUNT; ++m) {
    Renderer a(5), b(5), w(5);
    a.setMode(m); b.setMode(m); w.setMode(m);
    uint32_t t = 0;
    const uint32_t shift = 0xFFFFF000u;   // wraps after 4 s
    for (int s = 0; s < 6000; ++s) {
      uint32_t x = NEXT();
      t += x % 41;
      if (s % 500 == 499) t += 3000;
      if (s % 211 == 0) { a.notify((Event)(x % 4), t); b.notify((Event)(x % 4), t); w.notify((Event)(x % 4), t + shift); }
      if (s % 300 == 0) {
        Config c = defaultConfig();
        c.fallPxPerS = (uint8_t)(x >> 8);
        c.brightness = (uint8_t)(x >> 16 | 128);
        a.setConfig(c); b.setConfig(c); w.setConfig(c);
        a.setPairing(s == 900); b.setPairing(s == 900); w.setPairing(s == 900);
      }
      Inputs in;
      in.nowMs = t;
      in.peak = (uint16_t)(NEXT() & 0x7FFF);
      in.bassPeak = (uint16_t)(NEXT() & 0x7FFF);
      in.connected = NEXT() % 97 != 0;
      in.playing = s % 1000 < 900;
      in.muted = s % 1000 > 850 && s % 1000 < 880;
      in.volume = (uint8_t)NEXT();
      for (int i = 0; i < NUM_LEDS; ++i) in.bands[i] = NEXT() % 4 == 0 ? 255 : (uint8_t)NEXT();
      Rgb oa[NUM_LEDS], ob[NUM_LEDS], ow[NUM_LEDS];
      memset(oa, 0xAA, sizeof(oa));
      memset(ob, 0x55, sizeof(ob));
      a.render(in, oa);
      b.render(in, ob);
      in.nowMs = t + shift;
      w.render(in, ow);
      for (int i = 0; i < NUM_LEDS; ++i) if (oa[i].r + oa[i].g + oa[i].b > MAX_PIXEL_SUM) cap = false;
      if (!same(oa, ob)) det = false;
      if (!same(oa, ow)) wrap = false;
    }
  }
  CHECK(cap, "r + g + b <= 255 in every mode and state");
  CHECK(det, "same calls, same output; every pixel written");
  CHECK(wrap, "same output across the 2^32 wrap");

  // Exhaustive for one band: every level of every pixel in SPECTRUM, and every PULSE and MIRROR height
  bool ok = true;
  for (int m = MODE_SPECTRUM; m <= MODE_MIRROR; ++m) for (int v = 0; v < 256; ++v) for (int d = 0; d < 13; ++d) {
    Renderer r(1);
    r.setMode(m);
    Inputs in = playing(0);
    Rgb o[NUM_LEDS];
    r.render(in, o);
    in.nowMs = (uint32_t)d * 77;
    for (int i = 0; i < NUM_LEDS; ++i) in.bands[i] = (uint8_t)v;
    r.render(in, o);
    for (int i = 0; i < NUM_LEDS; ++i) if (o[i].r + o[i].g + o[i].b > MAX_PIXEL_SUM) ok = false;
  }
  CHECK(ok, "R1 at every band level");
}

static void testDistinct() {
  gTest = "modes differ";
  Rgb o[MODE_COUNT][NUM_LEDS];
  for (int m = 0; m < MODE_COUNT; ++m) {
    Renderer r(3);
    r.setMode(m);
    for (uint32_t t = 0; t <= 60; t += 20) {
      Inputs in = playing(t);
      in.peak = 9000;
      in.bassPeak = 6000;
      const uint8_t b[NUM_LEDS] = { 255, 200, 150, 120, 100, 90, 60, 40 };
      memcpy(in.bands, b, sizeof(b));
      r.render(in, o[m]);
    }
  }
  for (int a = 0; a < MODE_COUNT; ++a) for (int b = a + 1; b < MODE_COUNT; ++b)
    CHECK(!same(o[a], o[b]), "two modes draw the same frame");
}

int main() {
  testInterface();
  testSpectrum();
  testPulse();
  testMirror();
  testHiddenState();
  testPowerCapAndDeterminism();
  testDistinct();
  printf("%d passed, %d failed\n", gPass, gFail);
  return gFail ? 1 : 0;
}
