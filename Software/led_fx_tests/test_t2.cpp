#include "led_fx.h"
#include <stdio.h>

using namespace ledfx;

static int gPassed = 0;
static int gFailed = 0;
static const char *gTest = "";

#define CHECK(cond, msg) do { \
  if (!(cond)) { printf("FAIL %s: %s (line %d)\n", gTest, msg, __LINE__); ++gFailed; } \
  else { ++gPassed; } \
} while (0)

static Inputs baseInputs() {
  Inputs in;
  in.nowMs = 0;
  in.peak = 0;
  in.bassPeak = 0;
  in.connected = true;
  in.playing = true;
  in.muted = false;
  in.volume = 64;
  return in;
}

static bool sameOut(const Rgb *a, const Rgb *b) {
  for (int i = 0; i < NUM_LEDS; ++i)
    if (a[i].r != b[i].r || a[i].g != b[i].g || a[i].b != b[i].b) return false;
  return true;
}

static bool isOff(Rgb c) { return c.r == 0 && c.g == 0 && c.b == 0; }
static int sumOf(Rgb c) { return (int)c.r + (int)c.g + (int)c.b; }
static bool sameRgb(Rgb a, Rgb b) { return a.r == b.r && a.g == b.g && a.b == b.b; }

// R14: full level lights all 8 pixels in one wheel colour.
static void testClassicBar() {
  gTest = "R14 bar";
  Renderer r(9u);
  r.setMode(MODE_CLASSIC);
  Inputs in = baseInputs();
  in.peak = 32767;
  Rgb out[NUM_LEDS];
  in.nowMs = 0;
  r.render(in, out);
  Rgb c = out[0];
  bool allSame = true;
  for (int i = 1; i < NUM_LEDS; ++i) if (!sameRgb(out[i], c)) allSame = false;
  CHECK(allSame, "full level: all 8 pixels one colour");
  CHECK(sumOf(c) == 255, "colour is a wheel colour (sum 255)");
  // level 1792 -> n = (1792 + 128) / 256 = 7 pixels
  in.nowMs = 1000;  // dt clamp 1000 -> L = max(0, 2048 - 6400) -> 0; use small steps instead
  Renderer q(9u);
  q.setMode(MODE_CLASSIC);
  Inputs qi = baseInputs();
  qi.nowMs = 0;
  qi.peak = 32767;
  q.render(qi, out);
  qi.peak = 0;
  qi.nowMs = 20;
  q.render(qi, out);  // L = 1920 -> n = 8
  qi.nowMs = 40;
  q.render(qi, out);  // L = 1792 -> n = 7
  CHECK(!isOff(out[6]) && isOff(out[7]), "L = 1792 lights 7 pixels");
}

// A3: the colour timer accumulates dt and repicks at CLASSIC_COLOR_MS.
static void testClassicColorTimer() {
  gTest = "A3 timer";
  Renderer r(9u);
  r.setMode(MODE_CLASSIC);
  Inputs in = baseInputs();
  in.peak = 32767;
  Rgb out[NUM_LEDS], before[NUM_LEDS], after[NUM_LEDS];
  in.nowMs = 0;
  r.render(in, out);
  Rgb c0 = out[0];
  for (uint32_t t = 20; t < 1500; t += 20) {
    in.nowMs = t;
    r.render(in, out);
  }
  CHECK(sameRgb(out[0], c0), "colour unchanged before 1500 ms");
  before[0] = out[0];
  in.nowMs = 1500;
  r.render(in, out);
  after[0] = out[0];
  CHECK(!sameRgb(before[0], after[0]), "new colour picked at exactly 1500 ms");
  // still the new colour 20 ms later (timer was reset)
  in.nowMs = 1520;
  r.render(in, out);
  CHECK(sameRgb(out[0], after[0]), "colour holds after the repick");
}

// A3/R5: picks happen in every state, so hidden rendering does not desync.
static void testClassicHiddenPicks() {
  gTest = "A3 hidden";
  Renderer a(21u), b(21u);
  a.setMode(MODE_CLASSIC);
  b.setMode(MODE_CLASSIC);
  Inputs ia = baseInputs(), ib = baseInputs();
  ia.connected = false;  // scanner shown, classic still ticks
  ia.peak = 32767;
  ib.peak = 32767;
  Rgb oa[NUM_LEDS], ob[NUM_LEDS];
  for (int i = 0; i < 100; ++i) {
    ia.nowMs = (uint32_t)(i * 20);
    ib.nowMs = (uint32_t)(i * 20);
    a.render(ia, oa);
    b.render(ib, ob);
  }
  // SPEC-IDLE D4: reconnecting shows a 1 s link flash on a, so drive both identically past it, then compare.
  ia.connected = true;
  for (uint32_t t = 2000; t <= 3100; t += 20) {
    ia.nowMs = t;
    ib.nowMs = t;
    a.render(ia, oa);
    b.render(ib, ob);
  }
  CHECK(sameOut(oa, ob), "classic colour timer and rng run while hidden");
}

// R15: rainbow scaling and the exact wheel offsets.
static void testRainbowScaling() {
  gTest = "R15";
  Renderer r(3u);
  r.setMode(MODE_RAINBOW);
  Inputs in = baseInputs();
  Rgb out[NUM_LEDS];
  in.nowMs = 0;
  r.render(in, out);  // L = 0 -> B = 0 -> all off
  bool allOff = true;
  for (int i = 0; i < NUM_LEDS; ++i) if (!isOff(out[i])) allOff = false;
  CHECK(allOff, "level 0 -> rainbow is dark");

  Renderer q(3u);
  q.setMode(MODE_RAINBOW);
  Inputs qi = baseInputs();
  qi.peak = 32767;
  qi.nowMs = 0;
  q.render(qi, out);  // L = 2048, hueBase = 0, B = 255
  Rgb w0 = wheel(0), w1 = wheel(32);
  CHECK(out[0].r == (uint8_t)(w0.r * 255 / 256) && out[0].g == 0 && out[0].b == 0,
        "pixel 0 is wheel(0) scaled by 255/256");
  CHECK(out[1].r == (uint8_t)(w1.r * 255 / 256) &&
        out[1].g == (uint8_t)(w1.g * 255 / 256) &&
        out[1].b == (uint8_t)(w1.b * 255 / 256), "pixel 1 is wheel(32) scaled");
}

// A4: hueBase advances by (64 + 192 * L / LEVEL_MAX) * dt / 1000, mod 256.
static void testRainbowHueAdvance() {
  gTest = "A4";
  Renderer r(3u);
  r.setMode(MODE_RAINBOW);
  Inputs in = baseInputs();
  in.peak = 32767;
  Rgb out[NUM_LEDS], first[NUM_LEDS];
  in.nowMs = 0;
  r.render(in, first);  // hueBase = 0
  in.nowMs = 1000;      // dt = 1000, rate 256 -> hueBase = 256 -> wraps to 0
  r.render(in, out);
  CHECK(sameOut(out, first), "1000 ms at full level wraps hueBase back to 0");
  in.nowMs = 1020;  // 20 ms more -> hueBase = 5.12 -> (int) 5
  r.render(in, out);
  Rgb w = wheel(5);
  CHECK(out[0].r == (uint8_t)(w.r * 255 / 256) &&
        out[0].g == (uint8_t)(w.g * 255 / 256) &&
        out[0].b == (uint8_t)(w.b * 255 / 256), "hueBase truncated to 5 after 20 ms");
}

// A4/R5: hueBase advances while the rainbow is hidden.
static void testRainbowHidden() {
  gTest = "A4 hidden";
  Renderer a(3u), b(3u);
  a.setMode(MODE_RAINBOW);
  b.setMode(MODE_RAINBOW);
  Inputs ia = baseInputs(), ib = baseInputs();
  ia.muted = true;  // muted shown, rainbow still advances
  ia.peak = 32767;
  ib.peak = 32767;
  Rgb oa[NUM_LEDS], ob[NUM_LEDS];
  for (int i = 0; i < 25; ++i) {
    ia.nowMs = (uint32_t)(i * 20);
    ib.nowMs = (uint32_t)(i * 20);
    a.render(ia, oa);
    b.render(ib, ob);
  }
  ia.muted = false;
  a.render(ia, oa);
  b.render(ib, ob);  // dt = 0 for both (same nowMs)
  CHECK(sameOut(oa, ob), "hueBase advanced while muted");
}

// R16: a beat spawns a comet at pos 0, it moves and then dies.
static void testCometSpawnAndMove() {
  gTest = "R16";
  Renderer r(11u);
  r.setMode(MODE_COMET);
  Inputs in = baseInputs();
  Rgb out[NUM_LEDS];
  in.nowMs = 0;
  r.render(in, out);
  bool allOff = true;
  for (int i = 0; i < NUM_LEDS; ++i) if (!isOff(out[i])) allOff = false;
  CHECK(allOff, "no bass -> no comet -> dark");

  in.nowMs = 20;
  in.bassPeak = 3000;
  r.render(in, out);  // beat: comet at pos 0
  CHECK(sumOf(out[0]) == 255, "comet head at pixel 0 with a full wheel colour");
  bool restOff = true;
  for (int i = 1; i < NUM_LEDS; ++i) if (!isOff(out[i])) restOff = false;
  CHECK(restOff, "only pixel 0 lit right after spawn");

  in.bassPeak = 0;
  in.nowMs = 80;  // dt = 60 -> pos = 1.2 -> head 1
  r.render(in, out);
  CHECK(sumOf(out[1]) == 255, "comet head moved to pixel 1");
  CHECK(out[0].r == (uint8_t)(out[1].r * 128 / 256) &&
        out[0].g == (uint8_t)(out[1].g * 128 / 256) &&
        out[0].b == (uint8_t)(out[1].b * 128 / 256), "trail pixel scaled by 128/256");
  CHECK(isOff(out[2]) && isOff(out[7]), "no pixels ahead of the head");

  in.nowMs = 1080;  // dt clamped to 1000 -> pos 21.2 -> removed
  r.render(in, out);
  bool dead = true;
  for (int i = 0; i < NUM_LEDS; ++i) if (!isOff(out[i])) dead = false;
  CHECK(dead, "comet removed after leaving the strip");
}

// A6/R16: BEAT_GAP_MS blocks beats; avg keeps the detector from retriggering.
static void testCometBeatGap() {
  gTest = "R16 gap";
  Renderer r(11u);
  r.setMode(MODE_COMET);
  Inputs in = baseInputs();
  Rgb out[NUM_LEDS];
  in.nowMs = 0;
  r.render(in, out);  // avg stays 0 (dt = 0)
  in.nowMs = 20;
  in.bassPeak = 3000;
  r.render(in, out);  // beat, comet at pos 0
  for (uint32_t t = 40; t <= 100; t += 20) {
    in.nowMs = t;
    r.render(in, out);
  }
  // 80 ms since the last beat: no new beat, so pixel 0 is only the trail.
  CHECK(sumOf(out[1]) == 255, "comet head at pixel 1 at t = 100");
  CHECK(out[0].r == (uint8_t)(out[1].r * 128 / 256) &&
        out[0].g == (uint8_t)(out[1].g * 128 / 256) &&
        out[0].b == (uint8_t)(out[1].b * 128 / 256),
        "no new beat inside BEAT_GAP_MS");
  for (uint32_t t = 120; t <= 160; t += 20) {
    in.nowMs = t;
    r.render(in, out);
  }
  in.nowMs = 170;  // 150 ms since the last beat -> beat allowed again
  r.render(in, out);
  // A fresh comet at pos 0 brightens pixel 0 well above the dim (32/256) trail.
  CHECK(sumOf(out[0]) > 100, "new comet at pixel 0 once the gap has passed");
}

// R1 and R3 for the three new modes.
static void testR1AndDeterminism() {
  gTest = "R1/R3 new modes";
  Inputs in = baseInputs();
  Rgb oa[NUM_LEDS], ob[NUM_LEDS];
  bool r1ok = true, det = true;
  for (int m = MODE_CLASSIC; m <= MODE_COMET; ++m) {
    Renderer a(77u), b(77u);
    a.setMode(m);
    b.setMode(m);
    for (int i = 0; i < 200; ++i) {
      in.nowMs = 5000u + (uint32_t)(i * 20);
      in.peak = (uint16_t)((i * 977) % 32768);
      in.bassPeak = (uint16_t)((i * 613) % 32768);
      in.connected = (i % 41) != 0;
      in.playing = (i % 13) != 0;
      in.muted = (i % 29) == 0;
      a.render(in, oa);
      b.render(in, ob);
      if (!sameOut(oa, ob)) det = false;
      for (int p = 0; p < NUM_LEDS; ++p)
        if (sumOf(oa[p]) > MAX_PIXEL_SUM) r1ok = false;
    }
  }
  CHECK(r1ok, "r + g + b <= 255 in classic/rainbow/comet");
  CHECK(det, "same seed, same output in classic/rainbow/comet");
}

// R16: the four trail pixels use scales 256, 128, 64, 32.
static void testCometTrailScales() {
  gTest = "R16 trail";
  Renderer r(11u);
  r.setMode(MODE_COMET);
  Inputs in = baseInputs();
  Rgb out[NUM_LEDS];
  in.nowMs = 0;
  r.render(in, out);
  in.nowMs = 20;
  in.bassPeak = 3000;
  r.render(in, out);  // comet at pos 0
  in.bassPeak = 0;
  in.nowMs = 170;  // dt 150 -> pos 3.0
  r.render(in, out);
  Rgb c = out[3];
  CHECK(sumOf(c) == 255, "head at pixel 3 with a full colour");
  bool ok = true;
  for (int k = 1; k <= 3; ++k) {
    int f = 256 >> k;
    Rgb e;
    e.r = (uint8_t)((int)c.r * f / 256);
    e.g = (uint8_t)((int)c.g * f / 256);
    e.b = (uint8_t)((int)c.b * f / 256);
    if (!sameRgb(out[3 - k], e)) ok = false;
  }
  CHECK(ok, "trail pixels scaled by 128, 64 and 32 over 256");
  CHECK(isOff(out[4]) && isOff(out[7]), "pixels ahead of the head stay off");
}

// A6/R16: BEAT_MIN and the BEAT_RATIO check against the running average.
static void testBeatMinAndRatio() {
  gTest = "R16 avg";
  Renderer r(11u);
  r.setMode(MODE_COMET);
  Inputs in = baseInputs();
  Rgb out[NUM_LEDS];
  in.nowMs = 0;
  in.bassPeak = 900;  // below BEAT_MIN
  r.render(in, out);
  in.nowMs = 20;
  r.render(in, out);
  bool off = true;
  for (int i = 0; i < NUM_LEDS; ++i) if (!isOff(out[i])) off = false;
  CHECK(off, "bassPeak below BEAT_MIN never spawns a comet");

  // avg jumps to 3000 on a dt = 1000 ms frame (A6).
  Renderer q(11u);
  q.setMode(MODE_COMET);
  Inputs qi = baseInputs();
  qi.nowMs = 0;
  q.render(qi, out);
  qi.nowMs = 1000;
  qi.bassPeak = 3000;
  q.render(qi, out);
  CHECK(sumOf(out[0]) == 255, "first beat spawns at pixel 0");
  qi.nowMs = 1060;  // dt 60, avg now 3000: 4000 is not > 4500
  qi.bassPeak = 4000;
  q.render(qi, out);
  CHECK(sumOf(out[1]) == 255, "comet advanced to pixel 1");
  CHECK(out[0].r == (uint8_t)(out[1].r * 128 / 256) &&
        out[0].g == (uint8_t)(out[1].g * 128 / 256) &&
        out[0].b == (uint8_t)(out[1].b * 128 / 256),
        "4000 is not above 1.5 * avg -> no beat");
  for (uint32_t t = 1080; t <= 1160; t += 20) {
    qi.nowMs = t;
    q.render(qi, out);
  }
  CHECK(sumOf(out[0]) < 100, "still no beat while bassPeak stays below 1.5 * avg");
  qi.nowMs = 1180;  // gap 180 ms passed, 5000 > 1.5 * avg
  qi.bassPeak = 5000;
  q.render(qi, out);
  CHECK(sumOf(out[0]) > 100, "a much larger bassPeak beats again");
}

// R4 for the new modes: a constant time shift changes nothing.
static void testTimeShiftNewModes() {
  gTest = "R4 new modes";
  const uint32_t shift = 0xFFFFF000u;
  Inputs in = baseInputs();
  Rgb oa[NUM_LEDS], ob[NUM_LEDS];
  bool ok = true;
  for (int m = MODE_CLASSIC; m <= MODE_COMET; ++m) {
    Renderer a(5u), b(5u);
    a.setMode(m);
    b.setMode(m);
    for (int i = 0; i < 80; ++i) {
      uint32_t t = (uint32_t)(i * 20);
      in.nowMs = t;
      in.peak = (uint16_t)(i * 400);
      in.bassPeak = (uint16_t)((i % 9 == 0) ? 4000 : 300);
      a.render(in, oa);
      in.nowMs = t + shift;
      b.render(in, ob);
      if (!sameOut(oa, ob)) ok = false;
    }
  }
  CHECK(ok, "time shift gives identical output in the new modes");
}

int main() {
  testCometTrailScales();
  testBeatMinAndRatio();
  testTimeShiftNewModes();
  testClassicBar();
  testClassicColorTimer();
  testClassicHiddenPicks();
  testRainbowScaling();
  testRainbowHueAdvance();
  testRainbowHidden();
  testCometSpawnAndMove();
  testCometBeatGap();
  testR1AndDeterminism();
  printf("%d passed, %d failed\n", gPassed, gFailed);
  return gFailed ? 1 : 0;
}
