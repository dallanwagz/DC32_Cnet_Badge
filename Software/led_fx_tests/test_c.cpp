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

static bool isOff(Rgb c) { return c.r == 0 && c.g == 0 && c.b == 0; }
static int sumOf(Rgb c) { return (int)c.r + (int)c.g + (int)c.b; }
static bool sameRgb(Rgb a, Rgb b) { return a.r == b.r && a.g == b.g && a.b == b.b; }
static bool sameOut(const Rgb *a, const Rgb *b) {
  for (int i = 0; i < NUM_LEDS; ++i)
    if (!sameRgb(a[i], b[i])) return false;
  return true;
}
static bool allSame(const Rgb *a, Rgb c) {
  for (int i = 0; i < NUM_LEDS; ++i)
    if (!sameRgb(a[i], c)) return false;
  return true;
}

// C1 + B5: defaultConfig values, and setConfig/config are verbatim.
static void testConfigAccessors() {
  gTest = "C1 config";
  Config d = defaultConfig();
  CHECK(d.brightness == 255, "brightness default 255");
  CHECK(d.fallPxPerS == 25, "fallPxPerS default 25");
  CHECK(d.peakHoldMs == 600, "peakHoldMs default 600");
  CHECK(d.cometPxPerS == 20, "cometPxPerS default 20");
  CHECK(d.beatRatioX10 == 15, "beatRatioX10 default 15");
  CHECK(d.classicColorMs == 1500, "classicColorMs default 1500");

  Renderer r(3u);
  Config c = r.config();
  CHECK(c.brightness == 255 && c.fallPxPerS == 25 && c.peakHoldMs == 600 &&
        c.cometPxPerS == 20 && c.beatRatioX10 == 15 && c.classicColorMs == 1500,
        "new Renderer uses defaultConfig");

  // B5: zeros are stored verbatim, not replaced.
  Config odd;
  odd.brightness = 0;
  odd.fallPxPerS = 0;
  odd.peakHoldMs = 0;
  odd.cometPxPerS = 0;
  odd.beatRatioX10 = 0;
  odd.classicColorMs = 0;
  r.setConfig(odd);
  Config got = r.config();
  CHECK(got.brightness == 0 && got.fallPxPerS == 0 && got.peakHoldMs == 0 &&
        got.cometPxPerS == 0 && got.beatRatioX10 == 0 && got.classicColorMs == 0,
        "setConfig stores the struct verbatim");
}

// C2: brightness scales the finished frame; 255 leaves it unchanged.
static void testBrightness() {
  gTest = "C2 brightness";
  Renderer a(7u), b(7u), c(7u);
  Inputs in = baseInputs();
  in.peak = 32767;
  Rgb oa[NUM_LEDS], ob[NUM_LEDS], oc[NUM_LEDS];

  Config dim = defaultConfig();
  dim.brightness = 128;
  b.setConfig(dim);
  Config half = defaultConfig();
  half.brightness = 100;
  c.setConfig(half);

  a.render(in, oa);
  b.render(in, ob);
  c.render(in, oc);

  CHECK(oa[0].r == 0 && oa[0].g == 255 && oa[0].b == 0, "brightness 255: bottom green");
  bool ok = true;
  for (int i = 0; i < NUM_LEDS; ++i) {
    if (ob[i].r != (int)oa[i].r * 128 / 255) ok = false;
    if (ob[i].g != (int)oa[i].g * 128 / 255) ok = false;
    if (ob[i].b != (int)oa[i].b * 128 / 255) ok = false;
  }
  CHECK(ok, "brightness 128 scales every channel by 128/255");
  CHECK(oc[0].g == (uint8_t)(255 * 100 / 255), "brightness 100 on green 255");
  bool limitOk = true;
  for (int i = 0; i < NUM_LEDS; ++i)
    if (sumOf(ob[i]) > MAX_PIXEL_SUM) limitOk = false;
  CHECK(limitOk, "R1 still holds with brightness");
}

// C3/C4/B8: EVENT_BONDED overlay wins, and uses the single overlay slot.
static void testBondedOverlay() {
  gTest = "C4 bonded";
  Renderer r(11u);
  r.setPairing(true);
  r.notify(EVENT_BONDED, 1000u);
  Inputs in = baseInputs();
  in.nowMs = 1000u;
  Rgb out[NUM_LEDS];
  r.render(in, out);
  Rgb green = { 0, 120, 0 };
  CHECK(allSame(out, green), "bonded overlay beats pairing: all (0,120,0)");

  in.nowMs = 2199u;
  r.render(in, out);
  CHECK(allSame(out, green), "bonded overlay still active at 1199 ms");

  in.nowMs = 2200u;
  r.render(in, out);
  CHECK(!sameRgb(out[0], green), "bonded overlay gone at 1200 ms");

  // B8: a later notify replaces the bonded overlay.
  Renderer q(11u);
  q.notify(EVENT_BONDED, 500u);
  q.notify(EVENT_MODE, 500u);
  Inputs qi = baseInputs();
  qi.nowMs = 500u;
  Rgb qo[NUM_LEDS];
  q.render(qi, qo);
  CHECK(sameRgb(qo[0], (Rgb){120, 0, 120}) && isOff(qo[1]),
        "notify(EVENT_MODE) replaces the bonded overlay");
  // And the reverse order: bonded replaces an earlier overlay.
  Renderer p(11u);
  p.notify(EVENT_MODE, 500u);
  p.notify(EVENT_BONDED, 500u);
  Rgb po[NUM_LEDS];
  p.render(qi, po);
  CHECK(allSame(po, green), "notify(EVENT_BONDED) replaces an earlier overlay");
}

// C4: the PAIRING picture and its precedence.
static void testPairingPicture() {
  gTest = "C4 pairing";
  Renderer r(5u);
  r.setPairing(true);
  Inputs in = baseInputs();
  in.connected = false;  // pairing beats the scanner
  Rgb out[NUM_LEDS];
  in.nowMs = 0u;
  r.render(in, out);
  CHECK(allSame(out, (Rgb){0, 0, 10}), "phase 0 -> k = 10");
  in.nowMs = 250u;
  r.render(in, out);
  CHECK(allSame(out, (Rgb){0, 0, 65}), "phase 250 -> k = 65");
  in.nowMs = 500u;
  r.render(in, out);
  CHECK(allSame(out, (Rgb){0, 0, 120}), "phase 500 -> k = 120");
  in.nowMs = 750u;
  r.render(in, out);
  CHECK(allSame(out, (Rgb){0, 0, 65}), "phase 750 -> k = 65 again");

  // Closed again: back to IDLE when disconnected (SPEC-IDLE D5). Idle time 750, RAINBOW:
  // pixel i = wheel((750 / 16 + i * 32) & 255)
  r.setPairing(false);
  in.nowMs = 750u;
  r.render(in, out);
  CHECK(sameRgb(out[0], wheel(46)), "pairing closed: idle rainbow pixel 0");
  CHECK(sameRgb(out[7], wheel((uint8_t)((46 + 7 * 32) & 255))), "idle rainbow pixel 7");
}

// B6: CLASSIC picks at most one colour per render, timer %= period.
static void testClassicOnePickPerRender() {
  gTest = "B6 classic";
  Config c = defaultConfig();
  c.classicColorMs = 100;

  // Reference: 100 ms steps, one pick each render.
  Renderer ref(21u);
  ref.setConfig(c);
  ref.setMode(MODE_CLASSIC);
  Inputs in = baseInputs();
  in.peak = 32767;
  Rgb o[NUM_LEDS];
  in.nowMs = 0u;
  ref.render(in, o);
  Rgb c1 = o[0];
  in.nowMs = 100u;
  ref.render(in, o);
  Rgb c2 = o[0];
  in.nowMs = 200u;
  ref.render(in, o);
  Rgb c3 = o[0];

  // Big dt: must pick exactly one new colour and keep timer = 1000 % 100 = 0.
  Renderer big(21u);
  big.setConfig(c);
  big.setMode(MODE_CLASSIC);
  Inputs bi = baseInputs();
  bi.peak = 32767;
  bi.nowMs = 0u;
  big.render(bi, o);
  CHECK(sameRgb(o[0], c1), "first colour matches reference");
  bi.nowMs = 1000u;
  big.render(bi, o);
  CHECK(sameRgb(o[0], c2), "dt 1000 with period 100 picks exactly one colour");
  bi.nowMs = 1100u;
  big.render(bi, o);
  CHECK(sameRgb(o[0], c3), "timer wrapped to 0, next pick matches reference");
}

// B7: K never rises except on a new top.
static void testPeakNeverRises() {
  gTest = "B7 peak hold";
  Renderer r(4u);
  Inputs in = baseInputs();
  Rgb out[NUM_LEDS];
  in.nowMs = 0u;
  in.peak = 32767;
  r.render(in, out);          // L = 2048, top = 7, K = 7, held = 0
  in.nowMs = 1000u;
  in.peak = 0;
  r.render(in, out);          // L = 0, top = -1, held = 1000 -> K = 1
  CHECK(sameRgb(out[1], (Rgb){85, 85, 85}), "peak dot at 1 after one fall step");
  CHECK(isOff(out[5]), "no dot at 5 yet");

  // Raising peakHoldMs so the formula would give a higher K must not raise it.
  Config c = defaultConfig();
  c.peakHoldMs = 900;
  r.setConfig(c);
  in.nowMs = 1000u;           // dt = 0, held stays 1000
  r.render(in, out);
  CHECK(sameRgb(out[1], (Rgb){85, 85, 85}), "dot stays at 1 when peakHoldMs rises");
  CHECK(isOff(out[5]), "dot does not jump up to 5");
}

// B9: the expiry test runs on every render, so a cleared overlay stays cleared.
static void testOverlayClearedWhileDisconnected() {
  gTest = "B9 overlay expiry";
  Renderer r(6u);
  r.setMode(MODE_GRADIENT);
  r.notify(EVENT_MODE, 1000u);
  Inputs in = baseInputs();
  in.connected = false;
  in.nowMs = 4294967291u;     // hugely expired, but disconnected: scanner shown
  Rgb out[NUM_LEDS];
  r.render(in, out);
  // Now nowMs wraps back to just after overlayStart_: the overlay must not return.
  in.connected = true;
  in.nowMs = 1100u;
  r.render(in, out);   // SPEC-IDLE D4: reconnecting starts a link flash until 2100
  // At 2150 the flash is over; a wrongly revived overlay (started at 1000) would still be active.
  in.nowMs = 2150u;
  r.render(in, out);
  CHECK(!(out[0].r == 120 && out[0].g == 0 && out[0].b == 120), "expired overlay does not reappear after wrap");
}

// C5: wrap invariance and determinism with setConfig and setPairing.
static void testWrapInvariance() {
  gTest = "C5 wrap invariance";
  const uint32_t OFF = 4294960000u;
  Renderer a(13u), b(13u);
  Config c = defaultConfig();
  c.brightness = 200;
  c.fallPxPerS = 40;
  c.cometPxPerS = 30;
  a.setConfig(c);
  b.setConfig(c);
  a.setPairing(true);
  b.setPairing(true);
  a.setMode(MODE_COMET);
  b.setMode(MODE_COMET);

  const uint32_t times[6] = { 0u, 400u, 900u, 1500u, 2600u, 4000u };
  bool same = true;
  for (int i = 0; i < 6; ++i) {
    Inputs ia = baseInputs();
    ia.nowMs = times[i];
    ia.bassPeak = (i % 2) ? 4000u : 0u;
    ia.peak = (i == 1) ? 32767u : 0u;
    Inputs ib = ia;
    ib.nowMs = times[i] + OFF;
    if (i == 3) { a.setPairing(false); b.setPairing(false); }
    if (i == 4) { a.notify(EVENT_VOLUME, times[i]); b.notify(EVENT_VOLUME, times[i] + OFF); }
    Rgb oa[NUM_LEDS], ob[NUM_LEDS];
    a.render(ia, oa);
    b.render(ib, ob);
    if (!sameOut(oa, ob)) same = false;
  }
  CHECK(same, "same calls with nowMs shifted by a constant give identical output");
}

// C1: the four fields where zero is treated as one.
static void testZeroAsOne() {
  gTest = "C1 zero as one";
  // fallPxPerS 0 == 1: one pixel per second of fall.
  Renderer a(31u), b(31u);
  Config ca = defaultConfig();
  ca.fallPxPerS = 0;
  Config cb = defaultConfig();
  cb.fallPxPerS = 1;
  a.setConfig(ca);
  b.setConfig(cb);
  Inputs in = baseInputs();
  Rgb oa[NUM_LEDS], ob[NUM_LEDS];
  in.nowMs = 0u;
  in.peak = 32767;
  a.render(in, oa);
  b.render(in, ob);
  in.nowMs = 1000u;
  in.peak = 0;
  a.render(in, oa);
  b.render(in, ob);
  CHECK(sameOut(oa, ob), "fallPxPerS 0 behaves like 1");
  CHECK(sameRgb(oa[6], (Rgb){218, 37, 0}),
        "L = 1792: pixel 6 fully lit at its palette colour");
  CHECK(isOff(oa[7]), "L = 1792: pixel 7 off");

  // cometPxPerS 0 == 1.
  Renderer p(33u), q(33u);
  Config cp = defaultConfig();
  cp.cometPxPerS = 0;
  Config cq = defaultConfig();
  cq.cometPxPerS = 1;
  p.setConfig(cp);
  q.setConfig(cq);
  p.setMode(MODE_COMET);
  q.setMode(MODE_COMET);
  Inputs ci = baseInputs();
  ci.nowMs = 0u;
  ci.bassPeak = 3000u;
  p.render(ci, oa);
  q.render(ci, ob);
  ci.bassPeak = 0;
  ci.nowMs = 500u;
  p.render(ci, oa);
  q.render(ci, ob);
  CHECK(sameOut(oa, ob), "cometPxPerS 0 behaves like 1");
  CHECK(sumOf(oa[0]) == 255, "comet still at pixel 0 after 0.5 px");

  // classicColorMs 0 == 1.
  Renderer m(35u), n(35u);
  Config cm = defaultConfig();
  cm.classicColorMs = 0;
  Config cn = defaultConfig();
  cn.classicColorMs = 1;
  m.setConfig(cm);
  n.setConfig(cn);
  m.setMode(MODE_CLASSIC);
  n.setMode(MODE_CLASSIC);
  Inputs ki = baseInputs();
  ki.peak = 32767;
  bool same = true;
  for (uint32_t t = 0; t <= 3; ++t) {
    ki.nowMs = t;
    m.render(ki, oa);
    n.render(ki, ob);
    if (!sameOut(oa, ob)) same = false;
  }
  CHECK(same, "classicColorMs 0 behaves like 1");

  // beatRatioX10 0 == 1 (ratio 0.1).
  Renderer u(37u), v(37u);
  Config cu = defaultConfig();
  cu.beatRatioX10 = 0;
  Config cv = defaultConfig();
  cv.beatRatioX10 = 1;
  u.setConfig(cu);
  v.setConfig(cv);
  u.setMode(MODE_COMET);
  v.setMode(MODE_COMET);
  Inputs bi = baseInputs();
  bi.nowMs = 0u;
  u.render(bi, oa);
  v.render(bi, ob);
  bi.nowMs = 1000u;
  bi.bassPeak = 2000u;
  u.render(bi, oa);
  v.render(bi, ob);
  bi.nowMs = 2000u;
  bi.bassPeak = 2600u;
  u.render(bi, oa);
  v.render(bi, ob);
  CHECK(sameOut(oa, ob), "beatRatioX10 0 behaves like 1");
  CHECK(sumOf(oa[0]) == 255, "ratio 0.1 detects the beat and spawns a comet");
}

// C1: classicColorMs is used as the colour period.
static void testClassicColorConfig() {
  gTest = "C1 classicColorMs";
  Config slow = defaultConfig();
  slow.classicColorMs = 1000;
  Config fast = defaultConfig();
  fast.classicColorMs = 50;
  Renderer s(41u), f(41u);
  s.setConfig(slow);
  f.setConfig(fast);
  s.setMode(MODE_CLASSIC);
  f.setMode(MODE_CLASSIC);
  Inputs in = baseInputs();
  in.peak = 32767;
  Rgb o[NUM_LEDS];
  in.nowMs = 0u;
  s.render(in, o);
  Rgb sFirst = o[0];
  f.render(in, o);
  Rgb fFirst = o[0];
  in.nowMs = 50u;
  s.render(in, o);
  CHECK(sameRgb(o[0], sFirst), "slow period: no pick before the period");
  f.render(in, o);
  CHECK(!sameRgb(o[0], fFirst), "fast period: colour picked after 50 ms");
}

// C1: peakHoldMs is used as the hold time.
static void testPeakHoldConfig() {
  gTest = "C1 peakHoldMs";
  Renderer r(43u);
  Config c = defaultConfig();
  c.peakHoldMs = 2000;
  r.setConfig(c);
  Inputs in = baseInputs();
  in.nowMs = 0u;
  in.peak = 32767;
  Rgb out[NUM_LEDS];
  r.render(in, out);           // K = 7
  in.nowMs = 1000u;
  in.peak = 0;
  r.render(in, out);           // held = 1000 < 2000: no drop yet
  CHECK(sameRgb(out[7], (Rgb){85, 85, 85}), "peak dot still at 7 with 2 s hold");
  in.nowMs = 2000u;
  r.render(in, out);           // held = 2000 -> one drop, K = 6
  CHECK(sameRgb(out[6], (Rgb){85, 85, 85}), "dot drops to 6 at exactly the hold time");
  CHECK(isOff(out[7]), "dot gone from 7");
}

// C1: cometPxPerS is used as the comet speed.
static void testCometSpeedConfig() {
  gTest = "C1 cometPxPerS";
  Renderer slow(47u), fast(47u);
  Config cs = defaultConfig();
  cs.cometPxPerS = 20;
  Config cf = defaultConfig();
  cf.cometPxPerS = 60;
  slow.setConfig(cs);
  fast.setConfig(cf);
  slow.setMode(MODE_COMET);
  fast.setMode(MODE_COMET);
  Inputs in = baseInputs();
  in.nowMs = 0u;
  in.bassPeak = 3000u;
  Rgb os[NUM_LEDS], of[NUM_LEDS];
  slow.render(in, os);
  fast.render(in, of);
  Rgb col = os[0];
  CHECK(sumOf(col) == 255, "comet colour is a wheel colour");
  in.bassPeak = 0;
  in.nowMs = 200u;
  slow.render(in, os);
  fast.render(in, of);
  // 20 px/s for 200 ms -> pos 4.0
  CHECK(sameRgb(os[4], col), "slow comet head at pixel 4");
  CHECK(os[3].r == (uint8_t)((int)col.r * 128 / 256) &&
        os[3].g == (uint8_t)((int)col.g * 128 / 256) &&
        os[3].b == (uint8_t)((int)col.b * 128 / 256), "tail pixel 3 at half");
  // 60 px/s for 200 ms -> pos 12, pos - 3 > 7 -> removed
  bool allOff = true;
  for (int i = 0; i < NUM_LEDS; ++i) if (!isOff(of[i])) allOff = false;
  CHECK(allOff, "fast comet left the strip");
}

// C1: setConfig does not reset animation state, and applies from the next frame.
static void testConfigKeepsState() {
  gTest = "C1 setConfig state";
  Renderer ref(53u), sub(53u);
  Inputs in = baseInputs();
  Rgb oref[NUM_LEDS], osub[NUM_LEDS];
  in.nowMs = 0u;
  in.peak = 32767;
  ref.render(in, oref);
  sub.render(in, osub);
  CHECK(sameOut(oref, osub), "identical before any setConfig");

  Config dim = defaultConfig();
  dim.brightness = 128;
  sub.setConfig(dim);
  in.nowMs = 200u;
  in.peak = 100;
  ref.render(in, oref);
  sub.render(in, osub);
  bool scaled = true;
  for (int i = 0; i < NUM_LEDS; ++i) {
    if (osub[i].r != (int)oref[i].r * 128 / 255) scaled = false;
    if (osub[i].g != (int)oref[i].g * 128 / 255) scaled = false;
    if (osub[i].b != (int)oref[i].b * 128 / 255) scaled = false;
  }
  CHECK(scaled, "new brightness applies to the following frame");

  sub.setConfig(defaultConfig());
  in.nowMs = 400u;
  in.peak = 0;
  ref.render(in, oref);
  sub.render(in, osub);
  CHECK(sameOut(oref, osub), "animation state survived the config changes");
}

// C3/C4: pairing starts closed, and the scanner is not replaced by it.
static void testPairingStartsClosed() {
  gTest = "C3 pairing closed";
  Renderer r(59u);
  Inputs in = baseInputs();
  in.connected = false;
  in.nowMs = 0u;
  Rgb out[NUM_LEDS];
  r.render(in, out);
  // SPEC-IDLE D5: a new Renderer shows IDLE (rainbow at idle time 0), not PAIRING
  CHECK(sameRgb(out[0], wheel(0)), "new Renderer: idle rainbow, not pairing");
  CHECK(sameRgb(out[3], wheel(96)), "idle rainbow pixel 3");
}

int main() {
  testConfigAccessors();
  testBrightness();
  testBondedOverlay();
  testPairingPicture();
  testClassicOnePickPerRender();
  testPeakNeverRises();
  testOverlayClearedWhileDisconnected();
  testWrapInvariance();
  testZeroAsOne();
  testClassicColorConfig();
  testPeakHoldConfig();
  testCometSpeedConfig();
  testConfigKeepsState();
  testPairingStartsClosed();
  printf("%d passed, %d failed\n", gPassed, gFailed);
  return gFailed == 0 ? 0 : 1;
}
