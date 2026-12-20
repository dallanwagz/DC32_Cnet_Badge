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

// Drive a renderer with 20 ms frames, returning the last output.
static void runFrames(Renderer &r, Inputs in, int frames, Rgb *out, uint32_t startMs) {
  for (int i = 0; i < frames; ++i) {
    in.nowMs = startMs + (uint32_t)(i * 20);
    r.render(in, out);
  }
}

static void testPeakToLevel() {
  gTest = "peakToLevel";
  CHECK(peakToLevel(0) == 0, "0 -> 0");
  CHECK(peakToLevel(32767) == LEVEL_MAX, "full scale -> LEVEL_MAX");
  int mid = peakToLevel(1000);  // -30.31 dBFS -> ~494
  CHECK(mid >= 492 && mid <= 496, "1000 -> ~494");
  CHECK(peakToLevel(1) == 0, "tiny peak clamps to 0");
}

static void testWheel() {
  gTest = "wheel";
  Rgb c = wheel(0);
  CHECK(c.r == 255 && c.g == 0 && c.b == 0, "wheel(0) red");
  c = wheel(85);
  CHECK(c.r == 0 && c.g == 255 && c.b == 0, "wheel(85) green");
  c = wheel(170);
  CHECK(c.r == 0 && c.g == 0 && c.b == 255, "wheel(170) blue");
  for (int p = 0; p < 256; ++p) {
    Rgb w = wheel((uint8_t)p);
    if (sumOf(w) != 255) { CHECK(false, "wheel sum is 255"); break; }
  }
  CHECK(true, "wheel sums");
}

static void testWritesAllPixels() {
  gTest = "R2";
  Renderer r(7);
  Inputs in = baseInputs();
  Rgb out[NUM_LEDS];
  for (int i = 0; i < NUM_LEDS; ++i) { out[i].r = 9; out[i].g = 9; out[i].b = 9; }
  r.render(in, out);
  Renderer r2(7);
  Rgb fresh[NUM_LEDS];
  r2.render(in, fresh);
  CHECK(sameOut(out, fresh), "render does not read out[] first");
}

static void testDeterminism() {
  gTest = "R3";
  Renderer a(123u), b(123u);
  Inputs in = baseInputs();
  Rgb oa[NUM_LEDS], ob[NUM_LEDS];
  bool ok = true;
  for (int i = 0; i < 60; ++i) {
    in.nowMs = (uint32_t)(i * 20);
    in.peak = (uint16_t)(i * 400);
    a.render(in, oa);
    b.render(in, ob);
    if (!sameOut(oa, ob)) ok = false;
  }
  CHECK(ok, "same seed same output");
  Renderer z(0), z1(1);
  Rgb oz[NUM_LEDS], oz1[NUM_LEDS];
  Inputs in2 = baseInputs();
  z.render(in2, oz);
  z1.render(in2, oz1);
  CHECK(sameOut(oz, oz1), "seed 0 behaves as seed 1");
}

static void testTimeShift() {
  gTest = "R4";
  const uint32_t shift = 0xFFFFF000u;  // wraps during the run
  Renderer a(5u), b(5u);
  Inputs inA = baseInputs(), inB = baseInputs();
  Rgb oa[NUM_LEDS], ob[NUM_LEDS];
  bool ok = true;
  for (int i = 0; i < 60; ++i) {
    uint32_t t = (uint32_t)(i * 20);
    inA.nowMs = t;
    inB.nowMs = t + shift;
    inA.peak = inB.peak = (uint16_t)(i * 300);
    a.render(inA, oa);
    b.render(inB, ob);
    if (!sameOut(oa, ob)) ok = false;
  }
  CHECK(ok, "constant time shift gives identical output");

  Renderer c(5u), d(5u);
  Inputs inC = baseInputs(), inD = baseInputs();
  inC.nowMs = 0; inC.muted = false;
  inD.nowMs = shift;
  c.notify(EVENT_VOLUME, 100);
  d.notify(EVENT_VOLUME, 100 + shift);
  Rgb oc[NUM_LEDS], od[NUM_LEDS];
  Inputs ic = baseInputs(), id = baseInputs();
  ic.nowMs = 200; id.nowMs = 200 + shift;
  c.render(ic, oc); d.render(id, od);
  CHECK(sameOut(oc, od), "overlay timing shifts with nowMs");
  (void)inC; (void)inD;
}

static void testPrecedence() {
  gTest = "R8";
  Renderer r(1u);
  Inputs in = baseInputs();
  Rgb out[NUM_LEDS];
  // !connected beats everything
  in.connected = false;
  in.muted = true;
  r.notify(EVENT_MODE, 0);
  in.nowMs = 20;
  r.render(in, out);
  bool foundHead = false;
  for (int i = 0; i < NUM_LEDS; ++i)
    if (out[i].r == 0 && out[i].g == 0 && out[i].b == 120) foundHead = true;
  CHECK(foundHead, "disconnected shows scanner even with overlay and mute");

  // overlay beats muted
  Renderer r2(1u);
  Inputs in2 = baseInputs();
  in2.muted = true;
  r2.notify(EVENT_MODE, 0);
  in2.nowMs = 20;
  r2.render(in2, out);
  CHECK(out[0].r == 120 && out[0].g == 0 && out[0].b == 120, "overlay beats muted");

  // muted beats !playing
  Renderer r3(1u);
  Inputs in3 = baseInputs();
  in3.muted = true;
  in3.playing = false;
  in3.nowMs = 0;
  r3.render(in3, out);
  CHECK(out[0].r == 40 && isOff(out[1]), "muted shown even when not playing");

  // !playing -> breathe
  Renderer r4(1u);
  Inputs in4 = baseInputs();
  in4.playing = false;
  in4.nowMs = 0;
  r4.render(in4, out);
  CHECK(out[0].g == out[0].b && out[0].r == 0, "not playing shows breathe");
}

static void testScanner() {
  gTest = "R9";
  Renderer r(1u);
  Inputs in = baseInputs();
  in.connected = false;
  Rgb out[NUM_LEDS];
  r.render(in, out);  // dt = 0, phase 0 -> head 0
  CHECK(out[0].r == 0 && out[0].g == 0 && out[0].b == 120, "head at pixel 0");
  CHECK(out[1].b == 20 && out[2].b == 0, "tail at pixel 1");
  // advance to phase 500 -> x = 0.5 -> pos 3.5 -> head 4
  int frames = 25;  // 25 * 20 ms = 500 ms
  runFrames(r, in, frames, out, 20);
  CHECK(out[4].b == 120, "head at pixel 4 at 500 ms");
  CHECK(out[3].b == 20 && out[5].b == 20 && out[6].b == 0, "tails around head 4");
  // at phase 1000 -> x = 1 -> pos 7 -> head 7
  runFrames(r, in, 25, out, 520);
  CHECK(out[7].b == 120 && out[6].b == 20, "head at top at 1000 ms");
  // wrap: phase mod 2000
  runFrames(r, in, 50, out, 1020);  // 1000 more ms -> phase 0
  CHECK(out[0].b == 120, "phase wraps after SCAN_PERIOD_MS");
}

static void testBreathe() {
  gTest = "R10";
  Renderer r(1u);
  Inputs in = baseInputs();
  in.playing = false;
  Rgb out[NUM_LEDS];
  r.render(in, out);
  CHECK(out[0].g == 0 && out[0].b == 0 && out[0].r == 0, "breathe starts dark");
  runFrames(r, in, 100, out, 20);  // 2000 ms -> tri = 1
  CHECK(out[0].g == 60 && out[0].b == 60 && out[0].r == 0, "peak of breathe is 60");
  CHECK(out[7].g == 60 && out[7].b == 60, "all pixels equal");
  runFrames(r, in, 100, out, 2020);  // 4000 ms -> back to 0
  CHECK(out[0].g == 0 && out[0].b == 0, "phase wraps to 0 after period");
}

static void testOverlayTiming() {
  gTest = "R11";
  Renderer r(1u);
  Inputs in = baseInputs();
  in.volume = 64;
  Rgb out[NUM_LEDS];
  // no overlay before the first event, whatever nowMs is
  in.nowMs = 5000;
  r.render(in, out);
  CHECK(!(out[0].r == 120 && out[0].b == 120), "no overlay before first event");

  Renderer r2(1u);
  r2.notify(EVENT_VOLUME, 1000);
  Inputs i2 = baseInputs();
  i2.nowMs = 1000;
  r2.render(i2, out);
  CHECK(out[0].r == 70 && out[0].g == 70, "volume bar visible at start");
  i2.nowMs = 2199;
  r2.render(i2, out);
  CHECK(out[0].r == 70 && out[0].g == 70, "still visible at 1199 ms");
  i2.nowMs = 2200;
  r2.render(i2, out);
  CHECK(out[0].r != 70 || out[0].b != 70, "overlay expired at 1200 ms");
}

static void testOverlayContent() {
  gTest = "R11 content";
  Renderer r(1u);
  r.notify(EVENT_VOLUME, 0);
  Inputs in = baseInputs();
  in.nowMs = 0;
  Rgb out[NUM_LEDS];
  in.volume = 127;  // V = 2048 -> n = 8, f = 0 -> all 8 lit
  r.render(in, out);
  bool allBar = true;
  for (int i = 0; i < NUM_LEDS; ++i)
    if (!(out[i].r == 70 && out[i].g == 70 && out[i].b == 70)) allBar = false;
  CHECK(allBar, "full volume fills the bar");
  in.volume = 0;
  r.render(in, out);
  CHECK(isOff(out[0]) && isOff(out[7]), "zero volume is dark");
  in.volume = 64;
  r.render(in, out);
  int v = 64 * LEVEL_MAX / 127;
  int n = v / 256, f = v % 256;
  CHECK(out[0].r == 70, "bar lit up to n");
  CHECK(out[n].r == (70 * f / 256), "partial pixel scaled by f/256");
  CHECK(isOff(out[n + 1]), "pixels above n off");
  // muted volume overlay
  in.muted = true;
  r.render(in, out);
  CHECK(out[0].r == 120 && out[0].g == 0 && out[0].b == 0, "muted overlay red pixel 0");
  CHECK(isOff(out[1]), "muted overlay others off");

  // EVENT_MODE overlay
  Renderer r2(1u);
  r2.setMode(MODE_RAINBOW);
  r2.notify(EVENT_MODE, 0);
  Inputs i2 = baseInputs();
  i2.nowMs = 0;
  r2.render(i2, out);
  bool modeBar = true;
  for (int i = 0; i <= MODE_RAINBOW; ++i)
    if (!(out[i].r == 120 && out[i].g == 0 && out[i].b == 120)) modeBar = false;
  CHECK(modeBar, "mode overlay lights 0..mode()");
  CHECK(isOff(out[MODE_RAINBOW + 1]), "mode overlay others off");
}

static void testModeChanges() {
  gTest = "mode";
  Renderer r(1u);
  CHECK(r.mode() == MODE_GRADIENT, "default mode gradient");
  r.setMode(99);
  CHECK(r.mode() == MODE_GRADIENT, "out of range -> gradient");
  r.setMode(-1);
  CHECK(r.mode() == MODE_GRADIENT, "negative -> gradient");
  r.setMode(MODE_COMET);
  CHECK(r.mode() == MODE_COMET, "set valid mode");
  // setMode starts no overlay
  Inputs in = baseInputs();
  in.nowMs = 0;
  Rgb out[NUM_LEDS];
  r.setMode(MODE_GRADIENT);
  r.render(in, out);
  CHECK(!(out[0].r == 120 && out[0].b == 120), "setMode starts no overlay");
  // nextMode wraps and starts overlay
  r.setMode(MODE_COMET);
  r.nextMode(0);
  CHECK(r.mode() == MODE_GRADIENT, "nextMode wraps to gradient");
  r.prevMode(0);
  CHECK(r.mode() == MODE_COMET, "prevMode wraps back to comet");
  r.render(in, out);
  bool lit = true;
  for (int i = 0; i <= MODE_COMET; ++i)
    if (!(out[i].r == 120 && out[i].b == 120)) lit = false;
  CHECK(lit, "nextMode/prevMode show EVENT_MODE overlay");
}

static void testDtRules() {
  gTest = "R5";
  // first render has dt = 0 whatever nowMs is
  Renderer r(1u);
  Inputs in = baseInputs();
  in.connected = false;
  in.nowMs = 7777;
  Rgb out[NUM_LEDS];
  r.render(in, out);
  CHECK(out[0].b == 120, "first render dt = 0 (scanner phase 0)");
  // a 5000 ms gap clamps dt to 1000 ms: phase 0 + 1000 = 1000 -> head 7
  in.nowMs = 7777 + 5000;
  r.render(in, out);
  CHECK(out[7].b == 120, "dt clamped to 1000 ms");

  // level falls at 25 px/s = 6400 per second, so 1000 ms -> 6400 units
  Renderer g(1u);
  Inputs gin = baseInputs();
  gin.nowMs = 0;
  gin.peak = 32767;
  g.render(gin, out);
  CHECK(out[7].r == 255 && out[7].g == 0, "full level lights the top pixel");
  gin.nowMs = 5000;
  gin.peak = 0;
  g.render(gin, out);
  // L = 2048 - 6400 -> clamped by T = 0 -> 0
  CHECK(isOff(out[7]) || out[7].r == 85, "level clamps at 0 after a long gap");
}

static void testLevelRiseFall() {
  gTest = "R12";
  Renderer r(1u);
  Inputs in = baseInputs();
  in.nowMs = 0;
  in.peak = 32767;
  Rgb out[NUM_LEDS];
  r.render(in, out);
  CHECK(out[0].r == 0 && out[0].g == 255, "level full: pixel 0 is green");
  CHECK(out[7].r == 255 && out[7].g == 0, "level full: pixel 7 is red");
  // one 20 ms frame at 0 peak: L = 2048 - 128 = 1920 -> n = 7, f = 128
  in.nowMs = 20;
  in.peak = 0;
  r.render(in, out);
  CHECK(out[6].r == 6 * 255 / 7 && out[6].g == 255 - 6 * 255 / 7, "pixel 6 full palette");
  CHECK(out[7].r == 255 * 128 / 256 && out[7].g == 0, "pixel 7 scaled by f/256");
  // keep falling: 16 frames of 20 ms -> 2048 - 16*128 = 0
  runFrames(r, in, 16, out, 40);
  bool belowOff = true;
  for (int i = 0; i < 7; ++i) if (!isOff(out[i])) belowOff = false;
  CHECK(belowOff, "level reaches 0: bar pixels off");
  CHECK(out[7].r == 85, "peak index still held at 7");

  // level rises on a later frame (updates every render, even while hidden)
  Renderer h(1u);
  Inputs hin = baseInputs();
  hin.muted = true;
  hin.nowMs = 0;
  hin.peak = 32767;
  h.render(hin, out);  // shows muted, but level updates
  hin.muted = false;
  hin.peak = 0;
  hin.nowMs = 20;
  h.render(hin, out);
  CHECK(out[6].r == 6 * 255 / 7, "level advanced while muted");
}

static void testPeakHold() {
  gTest = "R13 peak hold";
  Renderer r(1u);
  Inputs in = baseInputs();
  in.nowMs = 0;
  in.peak = 32767;
  Rgb out[NUM_LEDS];
  r.render(in, out);  // L = 2048, top = 7, K = 7, holdStart = 0
  in.peak = 0;
  // fall to L = 0 by t = 340 ms
  runFrames(r, in, 16, out, 20);
  // t = 340: still inside the 600 ms hold
  CHECK(out[7].r == 85 && out[7].g == 85 && out[7].b == 85, "peak held at 7 during hold");
  // advance to t = 600: held = 580 < PEAK_HOLD_MS, so still no drop
  uint32_t t = 340;
  while (t + 20 <= 600) { t += 20; in.nowMs = t; r.render(in, out); }
  CHECK(out[7].r == 85, "peak 7 still held at 600 ms");
  // A2: the first drop is at exactly PEAK_HOLD_MS (held = 600 -> K = 6)
  in.nowMs = 620;
  r.render(in, out);
  CHECK(out[6].r == 85 && out[6].g == 85, "peak dropped to 6 at 620 ms");
  CHECK(isOff(out[7]), "pixel 7 off after drop");
  // t = 700: held = 680 -> one further drop -> K = 5
  in.nowMs = 700;
  r.render(in, out);
  CHECK(out[5].r == 85 && isOff(out[6]), "peak dropped to 5 at 700 ms");
  // t = 780: held = 760 -> two further drops -> K = 4
  in.nowMs = 780;
  r.render(in, out);
  CHECK(out[4].r == 85 && isOff(out[5]), "peak dropped to 4 at 780 ms");
  // after enough time everything is off
  in.nowMs = 780 + 2000;
  r.render(in, out);
  bool allOff = true;
  for (int i = 0; i < NUM_LEDS; ++i) if (!isOff(out[i])) allOff = false;
  CHECK(allOff, "peak falls to -1 eventually");
}

static void testR1AndPlaceholders() {
  gTest = "R1";
  Inputs in = baseInputs();
  Rgb out[NUM_LEDS];
  bool ok = true;
  for (int m = 0; m < MODE_COUNT; ++m) {
    Renderer r(3u);
    r.setMode(m);
    for (int i = 0; i < 300 && ok; ++i) {
      in.nowMs = 1000u + (uint32_t)(i * 20);
      in.peak = (uint16_t)((i * 971) % 32768);
      in.bassPeak = (uint16_t)((i * 533) % 32768);
      in.connected = (i % 37) != 0;
      in.playing = (i % 11) != 0;
      in.muted = (i % 23) == 0;
      in.volume = (uint8_t)((i * 7) % 128);
      if (i % 50 == 0) r.notify((Event)(i % 3), in.nowMs);
      r.render(in, out);
      for (int p = 0; p < NUM_LEDS; ++p)
        if (sumOf(out[p]) > MAX_PIXEL_SUM) ok = false;
    }
  }
  CHECK(ok, "r + g + b <= 255 in every state");
}

static void testAmendA2() {
  gTest = "A2";
  // The first drop happens at exactly PEAK_HOLD_MS of accumulated dt.
  Renderer r(1u);
  Inputs in = baseInputs();
  in.nowMs = 0;
  in.peak = 32767;
  Rgb out[NUM_LEDS];
  r.render(in, out);  // L = 2048, top = 7, K = 7, held = 0
  in.peak = 0;
  uint32_t t = 0;
  for (int i = 0; i < 30; ++i) { t += 20; in.nowMs = t; r.render(in, out); }  // t = 600
  // held = 580 at t = 600 (the hold restarted at t = 20, where top was still 7)
  CHECK(out[7].r == 85 && out[7].g == 85 && out[7].b == 85, "peak 7 held at held = 580");
  in.nowMs = 620;  // held = 600
  r.render(in, out);
  CHECK(out[6].r == 85 && isOff(out[7]), "first drop at exactly held = PEAK_HOLD_MS");

  // A large dt can drop several steps in one call.
  Renderer q(1u);
  Inputs qi = baseInputs();
  qi.nowMs = 0;
  qi.peak = 32767;
  q.render(qi, out);  // K = 7, held = 0
  qi.nowMs = 1000;  // dt = 1000 (the clamp), peak 0 -> L = 0, top = -1
  qi.peak = 0;
  q.render(qi, out);
  // K = 7 - 1 - (1000 - 600) / 80 = 1
  CHECK(out[1].r == 85 && out[1].g == 85 && out[1].b == 85, "K = 1 after one 1000 ms dt");
  CHECK(isOff(out[0]) && isOff(out[2]) && isOff(out[7]), "no other held peak pixel");
}

static void testAmendA9() {
  gTest = "A9";
  Renderer r(1u);
  Inputs in = baseInputs();
  in.playing = false;
  in.nowMs = 0;
  Rgb out[NUM_LEDS];
  r.render(in, out);
  CHECK(out[0].g == 0 && out[0].b == 0, "phase 0 -> k = 0");
  uint32_t t = 0;
  bool ok = true;
  for (int i = 1; i <= 200; ++i) {
    t += 20;
    in.nowMs = t;
    r.render(in, out);
    int phase = (int)(((uint32_t)(i * 20)) % BREATHE_PERIOD_MS);
    int d = phase <= 2000 ? phase : 4000 - phase;
    int k = (d * 60 + 1000) / 2000;
    if (out[0].g != (uint8_t)k || out[0].b != (uint8_t)k) ok = false;
    if (out[7].g != out[0].g || out[7].b != out[0].b) ok = false;
  }
  CHECK(ok, "breathe follows the integer formula on every frame");
}

static void testAmendA11() {
  gTest = "A11";
  Renderer r(1u);
  r.notify(EVENT_VOLUME, 0);
  Inputs in = baseInputs();
  in.nowMs = 0;
  in.volume = 255;
  Rgb out[NUM_LEDS];
  r.render(in, out);
  bool allBar = true;
  for (int i = 0; i < NUM_LEDS; ++i)
    if (!(out[i].r == 70 && out[i].g == 70 && out[i].b == 70)) allBar = false;
  CHECK(allBar, "volume 255 is treated as 127 (bar fills all 8)");
  in.volume = 200;
  r.render(in, out);
  CHECK(out[7].r == 70 && out[7].g == 70 && out[7].b == 70, "volume 200 clamps to 127 too");
  in.volume = 254;
  r.render(in, out);
  CHECK(out[0].r == 70 && out[7].r == 70, "still no write past out[NUM_LEDS - 1]");
}

static void testAmendA12() {
  gTest = "A12";
  Renderer r(1u);
  Inputs in = baseInputs();
  in.volume = 64;
  const uint32_t t0 = 0xFFFFFF00u;
  r.notify(EVENT_VOLUME, t0);
  Rgb out[NUM_LEDS];
  in.nowMs = t0 + 100;
  r.render(in, out);
  CHECK(out[0].r == 70 && out[0].g == 70 && out[0].b == 70, "overlay visible before expiry");
  in.nowMs = t0 + OVERLAY_MS;  // wraps around 2^32, overlay expires
  r.render(in, out);
  CHECK(!(out[0].r == 70 && out[0].g == 70 && out[0].b == 70), "overlay expired after 1200 ms");
  in.nowMs = t0 + 100;  // time appears to go back, as it would after a wrap
  r.render(in, out);
  CHECK(!(out[0].r == 70 && out[0].g == 70 && out[0].b == 70),
        "cleared overlay does not reappear");
}

int main() {
  testPeakToLevel();
  testWheel();
  testWritesAllPixels();
  testDeterminism();
  testTimeShift();
  testPrecedence();
  testScanner();
  testBreathe();
  testOverlayTiming();
  testOverlayContent();
  testModeChanges();
  testDtRules();
  testLevelRiseFall();
  testPeakHold();
  testR1AndPlaceholders();
  testAmendA2();
  testAmendA9();
  testAmendA11();
  testAmendA12();
  printf("%d passed, %d failed\n", gPassed, gFailed);
  return gFailed ? 1 : 0;
}
